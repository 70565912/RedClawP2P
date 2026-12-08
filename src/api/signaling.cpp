#include "endpoint.hpp"
#include "multi_discovery.hpp"
#include "redclaw/service/connection_negotiation.h"
#include "redclaw/service/upnp_port_mapping.h"
#include <algorithm>
#include <ctime>
#include <set>
#include <stdexcept>
namespace sdk {
using namespace std::chrono_literals;
namespace {
struct LocalSignals {
    std::mutex lock;
    std::string sdp;
    std::vector<std::string> candidates;
    bool complete=false;
};
}
void Endpoint::signal() {
    auto state=std::make_shared<LocalSignals>();
    ice.onLocalDescription([state](const std::string& s,bool) {
        std::lock_guard guard(state->lock);
        state->sdp=s;
    });
    ice.onLocalCandidate([state](const std::string& s,const std::string& mid) {
        std::lock_guard guard(state->lock);
        auto row=mid+"\t"+s;
        if (state->candidates.size()<64 && std::find(state->candidates.begin(),state->candidates.end(),row)==state->candidates.end())
            state->candidates.push_back(std::move(row));
    });
    ice.onGatheringStateChanged([state](auto status) {
        if (status==net::IceGatheringState::kComplete) {std::lock_guard guard(state->lock); state->complete=true;}
    });
    ice.onDataChannelOpen([this](auto channel) {
        if (channel==data_channel) {
            ice.setDataChannelBufferedAmountLowThreshold(channel,max_bytes/2);
            on_open();
        }
    });
    ice.onDataChannelBinaryMessage([this](auto ch,auto bytes){if (ch==data_channel) on_bytes(bytes);});
    ice.onDataChannelWritable([this](auto ch){if (ch==data_channel) on_writable();});
    ice.onDataChannelClosed([this](auto ch){if(ch==data_channel) stop(RCP2P_NETWORK);});
    ice.onConnectionStateChanged([this](auto status) {
        if (status==net::IceConnectionState::kFailed || status==net::IceConnectionState::kDisconnected)
            stop(RCP2P_NETWORK);
    });
    if (!ice.requireConnectionAuthentication({host,credential})) {stop(RCP2P_AUTH);return;}
    net::IceGatheringConfig gathering;
    gathering.initiate_offer=host;
    gathering.data_channels={net::DataChannelKind::kControl,data_channel};
    gathering.bind_address=bind;
    gathering.ice_servers=ice_servers;
    gathering.share_listener_udp_socket = host && listener_wake;
    gathering.udp_port_mapping = mapping;
    // Peer descriptions and candidates can arrive many seconds apart over the public DHT.
    gathering.initial_check_window_ms=120000;
    if (port) gathering.port_range_begin=gathering.port_range_end=port;
    if (upnp) {
        auto m=svc::attempt_upnp_udp_port_mapping(port,"RedClawP2P",bind);
        if (m.mapped) gathering.udp_port_mapping=net::IceUdpPortMapping{
            m.internal_ip,port,m.external_ip,static_cast<uint16_t>(m.external_port)};
    }
    try {
        if (!discovery) {
            discovery = std::make_shared<DiscoveryBackend>(bind);
        }
    } catch (const std::runtime_error&) {
        stop(RCP2P_DHT_STARTUP);
        return;
    }
    for (;;) {
        discovery->advance();
        const auto status = discovery->status();
        if (status.listen_ready) break;
        if (status.listen_startup_failed) { stop(RCP2P_DHT_STARTUP); return; }
        std::unique_lock lock(mutex);
        if (cv.wait_for(lock,50ms,[&]{return ending;})) return;
    }
    progress.fetch_or(RCP2P_UDP_READY);
    auto lane = discovery->make_lane();
    auto& store = *lane;
    svc::DhtRendezvousClient signals(store);
    svc::DhtRendezvousConfig config{service,pairing};
    svc::ConnectionNegotiationCoordinator negotiation(host ? svc::ConnectionNegotiationRole::kHost : svc::ConnectionNegotiationRole::kController);
    const auto instance=svc::make_dht_publisher_instance_id();
    if (!instance) {stop(RCP2P_INTERNAL);return;}
    svc::DhtSignalSnapshot local;
    local.publisher_instance_id=*instance;
    local.role=host ? "host" : "controller";
    uint64_t revision=static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
    uint64_t seen=0;
    Clock::time_point deadline = host && !listener_wake ? Clock::time_point::max() : Clock::now() + timeout;
    auto next_fetch=Clock::now(), next_put=next_fetch;
    auto next_refresh=Clock::time_point::max(), next_stats=next_fetch;
    bool publishing=false, started=false, remote_applied=false;
    bool first_description_published=false;
    std::string remote_instance;
    std::set<std::string> remote_candidates;
    const auto standby_tag=svc::derive_dht_description_tag(*instance);
    auto select_offer_lease=[&](const std::string& request_tag) {
        if (!negotiation.observe_controller_request(request_tag).accepted()) return false;
        if (!local.description_sdp.empty() &&
            !negotiation.begin_host_generation(local.generation,
                svc::derive_dht_description_tag(local.description_sdp)).accepted()) return false;
        local.connection_request_tag=request_tag;
        return true;
    };
    if (!host) {
        local.description_type="request";
        local.description_sdp=*instance;
        local.connection_request_tag=svc::derive_dht_description_tag(*instance);
        if (!negotiation.begin_controller_request(local.connection_request_tag).accepted()) {stop(RCP2P_INTERNAL);return;}
        local.revision=++revision;
        publishing=true;
    } else {
        local.description_type="offer";
        local.generation=revision;
        if (!select_offer_lease(standby_tag)) {stop(RCP2P_INTERNAL);return;}
        std::string error;
        if (!ice.startGathering(gathering,&error)) {stop(RCP2P_NETWORK);return;}
        progress.fetch_or(RCP2P_ICE_STARTED);
        started=true;
        std::lock_guard lock(mutex);
        if (!listener_wake) {
            events.push_back({RCP2P_READY, {}});
            notify();
        }
    }
    for (;;) {
        bool ready;
        {
            std::unique_lock lock(mutex);
            if (cv.wait_for(lock,50ms,[&]{return ending;})) break;
            ready=connected;
        }
        auto now=Clock::now();
        if (!ready && now>=deadline) {stop(RCP2P_TIMEOUT);break;}
        std::string error;
        if (ice.authenticationState(&error)==redclaw::security::ConnectionAuthState::kRejected) {
            stop(error=="protocol_version_incompatible" ? RCP2P_INCOMPATIBLE : RCP2P_AUTH);break;
        }
        if (ready && !publishing) {
            std::unique_lock lock(mutex);
            if (listener_wake) {
                detached_transport = !ending;
                break;
            }
            cv.wait(lock,[&]{return ending;});
            break;
        }
        store.advance();
        if (now>=next_stats) {
            auto stats = discovery->status();
            if (stats.dht_nodes>0) progress.fetch_or(RCP2P_DHT_ROUTED);
            if (stats.mutable_get_response_count>0) progress.fetch_or(RCP2P_DHT_LOOKUP_RESPONSE);
            next_stats=now+5s;
        }
        config.now_unix=static_cast<uint64_t>(std::time(nullptr));
        // Serialize immutable cumulative snapshots. Pending puts must reuse their ciphertext.
        if (started && !publishing) {
            std::lock_guard lock(state->lock);
            if (!state->sdp.empty() && (local.description_sdp!=state->sdp || local.candidate_lines!=state->candidates ||
                 local.candidates_complete!=state->complete || local.acknowledged_answer_tag!=negotiation.outbound_answer_acknowledgement() ||
                 now>=next_refresh)) {
                local.description_sdp=state->sdp;
                local.candidate_lines=state->candidates;
                local.candidates_complete=state->complete;
                const auto tag=svc::derive_dht_description_tag(state->sdp);
                if (host) {
                    if (!negotiation.begin_host_generation(local.generation,tag).accepted()) {stop(RCP2P_NETWORK);break;}
                } else {
                    if (!negotiation.mark_local_answer_ready(tag)) {stop(RCP2P_NETWORK);break;}
                }
                local.acknowledged_answer_tag=negotiation.outbound_answer_acknowledgement();
                local.revision=++revision;
                if (!first_description_published) {
                    auto description=local;
                    description.candidate_lines.clear();
                    auto plan=svc::plan_dht_initial_snapshot(description,state->candidates,&error);
                    if (!plan) {stop(RCP2P_NETWORK);break;}
                    local.candidate_lines=std::move(plan->candidate_lines);
                    if (local.candidate_lines.size()<state->candidates.size()) local.candidates_complete=false;
                }
                publishing=true;
                next_put=now;
            }
        }
        if (publishing && now>=next_put) {
            const auto result=signals.publish_signal_snapshot(config,local,&error);
            if (result.state==svc::DhtPublishState::kSucceeded) {
                progress.fetch_or(RCP2P_DHT_PUBLISHED);
                publishing=false;
                if (local.description_type!="request") first_description_published=true;
                next_refresh=now+90s;
                if (local.description_type=="request") (void)negotiation.mark_controller_request_published();
                if (local.description_type=="answer") (void)negotiation.mark_local_answer_published();
            } else if (result.state==svc::DhtPublishState::kPermanentFailure) {
                if (result.failure==svc::DhtPublishFailure::kExpired && host && !remote_applied) {
                    local.revision=++revision;
                    next_put=now;
                    continue;
                }
                stop(RCP2P_NETWORK);break;
            }
            next_put=now+(result.state==svc::DhtPublishState::kRetryableFailure ? 1500ms : 100ms);
        }
        if (now<next_fetch) continue;
        next_fetch=now+400ms;
        auto remote=signals.fetch_signal_snapshot(config,host?"controller":"host",seen,&error);
        if (!remote) continue;
        progress.fetch_or(RCP2P_PEER_OBSERVED);
        seen=remote->revision;
        if (host && remote->description_type=="request" && !remote_applied) {
            // Request-driven clients require their own tag on the same ICE offer.
            if (remote->connection_request_tag!=local.connection_request_tag &&
                remote->connection_request_tag==svc::derive_dht_description_tag(remote->description_sdp) &&
                select_offer_lease(remote->connection_request_tag) && !local.description_sdp.empty()) {
                local.revision=++revision;
                publishing=true;
                next_put=now;
            }
            continue;
        }
        if (!remote_instance.empty() && remote_instance!=remote->publisher_instance_id) continue;
        const auto remote_tag=svc::derive_dht_description_tag(remote->description_sdp);
        if (!host && remote->description_type=="offer" && !started) {
            const bool completed=svc::should_skip_completed_dht_host_offer_on_fresh_controller(0,remote->acknowledged_answer_tag);
            if (completed) continue;
            const auto adoption=svc::decide_persistent_host_offer_adoption({
                .offered_host_instance_id=remote->publisher_instance_id, .offered_generation=remote->generation});
            if (!negotiation.observe_host_offer(remote->generation,remote->connection_request_tag,remote_tag,adoption).accepted()) continue;
            local.connection_request_tag=remote->connection_request_tag;
            local.description_type="answer";
            local.answered_description_tag=remote_tag;
            local.generation=remote->generation;
            remote_instance=remote->publisher_instance_id;
            publishing=false;
            if (!ice.startGathering(gathering,&error)) {stop(RCP2P_NETWORK);break;}
            progress.fetch_or(RCP2P_ICE_STARTED);
            if (!ice.applyRemoteDescription(remote->description_sdp,true,&error)) {stop(RCP2P_NETWORK);break;}
            progress.fetch_or(RCP2P_REMOTE_SDP);
            (void)negotiation.mark_remote_offer_applied();
            started=remote_applied=true;
        } else if (host && started && remote->description_type=="answer" && !remote_applied) {
            // An answer to the standby offer may cross a request-tag update in the DHT.
            if (remote->connection_request_tag!=local.connection_request_tag &&
                (remote->connection_request_tag!=standby_tag || remote->generation!=local.generation ||
                 local.description_sdp.empty() || remote->answered_description_tag!=svc::derive_dht_description_tag(local.description_sdp) ||
                 !select_offer_lease(standby_tag))) continue;
            if (!negotiation.observe_controller_answer(remote->generation,remote->connection_request_tag,remote->answered_description_tag,remote_tag).accepted()) continue;
            if (!ice.applyRemoteDescription(remote->description_sdp,false,&error)) {stop(RCP2P_NETWORK);break;}
            progress.fetch_or(RCP2P_REMOTE_SDP);
            (void)negotiation.mark_remote_answer_applied(remote_tag);
            remote_applied=true;
            remote_instance=remote->publisher_instance_id;
            if (!listener_wake) {
                deadline = now + timeout;
            }
        }
        if (!remote_applied || remote->connection_request_tag!=local.connection_request_tag || remote->generation!=local.generation ||
            remote_tag!=(host ? negotiation.answer_description_tag() : negotiation.offer_description_tag())) continue;
        for (const auto& line:remote->candidate_lines) {
            auto split=line.find('\t');
            if (split!=std::string::npos && !remote_candidates.contains(line) &&
                ice.applyRemoteCandidate(line.substr(split+1),line.substr(0,split),&error)) {
                remote_candidates.insert(line);
                progress.fetch_or(RCP2P_REMOTE_CANDIDATE);
            }
        }
    }
}
}
