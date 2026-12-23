#include "multi_listener.hpp"
#include "redclaw/service/upnp_port_mapping.h"
#include <juice/juice.h>
#include <algorithm>
#include <array>
#include <unordered_map>
#include <vector>

namespace sdk {
namespace {
using namespace std::chrono_literals;
using namespace admission;
std::atomic_flag active_mux_listener = ATOMIC_FLAG_INIT;

bool stopped(Endpoint &endpoint) {
    std::lock_guard lock(endpoint.mutex);
    return endpoint.ending;
}

struct Reply {
    uint64_t expires;
    Publication record;
};

std::string signed_packet(const Directory &directory, const Key &key, std::string body) {
    return body + "|" + sign(key, directory.scope + "|" + body);
}

bool turn_uri(const char *uri) {
    if (!uri) {
        return false;
    }
    std::string scheme(uri);
    scheme = scheme.substr(0, scheme.find(':'));
    std::transform(scheme.begin(), scheme.end(), scheme.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return scheme == "turn" || scheme == "turns";
}
} // namespace

MultiListener::MultiListener(std::shared_ptr<Endpoint> control, const uint8_t *seed, uint32_t limit)
    : control_(std::move(control)), limit_(limit), wake_(std::make_shared<EventWake>()) {
    std::copy_n(seed, seed_.bytes.size(), seed_.bytes.begin());
    control_->listener_wake = wake_;
}

MultiListener::~MultiListener() {
    close();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void MultiListener::start() {
    worker_ = std::jthread([this] { run(); });
}

void MultiListener::close() {
    control_->stop(RCP2P_OK);
}

bool MultiListener::admit(const std::string &request, std::string name, std::string secret) {
    rcp2p_options_t options{};
    options.service_id = name.c_str();
    options.pairing_secret = secret.c_str();
    options.credential = control_->credential.c_str();
    options.bind_ipv4 = control_->bind.c_str();
    options.ice_udp_port = control_->port;
    options.connect_timeout_ms = static_cast<uint32_t>(control_->timeout.count());
    std::lock_guard lock(sessions_mutex_);
    size_t active = 0;
    size_t pending = 0;
    size_t retired = 0;
    for (const auto &[raw, entry] : sessions_) {
        auto &endpoint = *entry.session->endpoint;
        std::lock_guard state(endpoint.mutex);
        if (entry.request == request) {
            return !endpoint.ending;
        }
        if (endpoint.ending) {
            ++retired;
        } else {
            ++active;
            if (!endpoint.connected) {
                ++pending;
            }
        }
    }
    if (stopped(*control_) || (limit_ && active >= limit_) ||
        pending >= admission::max_handshakes || retired >= max_retired_sessions) {
        return false;
    }
    auto endpoint = std::make_shared<Endpoint>(options, true);
    redclaw::security::erase_secret(secret);
    endpoint->ice_servers = control_->ice_servers;
    endpoint->mapping = control_->mapping;
    endpoint->listener_wake = wake_;
    endpoint->discovery = control_->discovery;
    std::shared_ptr<rcp2p_session> session(new rcp2p_session(endpoint), rcp2p_session_release);
    wake_->monitor(*endpoint);
    sessions_.emplace(endpoint.get(), Entry{request, std::move(session)});
    try {
        endpoint->worker = std::jthread([raw = endpoint.get()] { raw->run(); });
    } catch (...) {
        sessions_.erase(endpoint.get());
        throw;
    }
    return true;
}

void MultiListener::reap() {
    std::lock_guard lock(sessions_mutex_);
    std::vector<Endpoint *> drop;
    size_t retired = 0;
    for (auto &[raw, entry] : sessions_) {
        auto &endpoint = *entry.session->endpoint;
        bool detached;
        bool ending;
        bool finished;
        bool terminal_delivered;
        {
            std::lock_guard state(endpoint.mutex);
            detached = endpoint.detached_transport;
            ending = endpoint.ending;
            finished = endpoint.finished;
            terminal_delivered = endpoint.terminal_delivered;
        }
        if ((detached || finished) && endpoint.worker.joinable()) {
            endpoint.worker.join();
        }
        if (detached && ending && !finished) {
            endpoint.finish();
            finished = true;
        }
        if (ending) {
            ++retired;
            // Prefer normal CLOSED delivery; only force-drop after the
            // consumer already observed the terminal event, or when the
            // retired backlog would otherwise starve new admissions.
            if (finished && terminal_delivered) {
                drop.push_back(raw);
            }
        }
    }
    if (retired > max_retired_sessions) {
        for (auto &[raw, entry] : sessions_) {
            auto &endpoint = *entry.session->endpoint;
            bool ending;
            bool finished;
            {
                std::lock_guard state(endpoint.mutex);
                ending = endpoint.ending;
                finished = endpoint.finished;
            }
            if (ending && finished) {
                drop.push_back(raw);
            }
            if (drop.size() >= retired - max_retired_sessions) {
                break;
            }
        }
    }
    for (auto *raw : drop) {
        auto it = sessions_.find(raw);
        if (it == sessions_.end()) {
            continue;
        }
        wake_->forget(*raw);
        sessions_.erase(it);
    }
}

void MultiListener::listen() {
    using namespace admission;
    // libjuice 1.3 has one MUX registry per process. The anchor pins its
    // socket even when there are zero clients and has no application channel.
    juice_config_t config{};
    config.concurrency_mode = JUICE_CONCURRENCY_MODE_MUX;
    config.bind_address = control_->bind.empty() ? nullptr : control_->bind.c_str();
    config.local_port_range_begin = control_->port;
    config.local_port_range_end = control_->port;
    std::unique_ptr<juice_agent_t, decltype(&juice_destroy)> anchor(juice_create(&config),
                                                                    juice_destroy);
    if (!anchor || juice_gather_candidates(anchor.get()) != JUICE_ERR_SUCCESS) {
        control_->stop(RCP2P_NETWORK);
        return;
    }
    if (!control_->discovery) {
        try {
            control_->discovery = std::make_shared<DiscoveryBackend>(control_->bind);
        } catch (const std::runtime_error &) {
            control_->stop(RCP2P_DHT_STARTUP);
            return;
        }
    }
    const auto epoch = svc::make_dht_publisher_instance_id().value();
    svc::UpnpMappingLease lease;
    auto next_renew = Clock::now() + 10min;
    if (control_->upnp) {
        auto mapping = svc::attempt_upnp_udp_port_mapping(control_->port,
                                                          "RCP2P-" + epoch.substr(0, 20),
                                                          control_->bind,
                                                          &lease);
        if (!mapping.mapped) {
            control_->stop(RCP2P_NETWORK);
            return;
        }
        control_->mapping = net::IceUdpPortMapping{mapping.internal_ip,
                                                   control_->port,
                                                   mapping.external_ip,
                                                   static_cast<uint16_t>(mapping.external_port)};
    }
    Directory directory(*control_, public_key(seed_.bytes, true));
    Secret exchange;
    random_key(exchange.bytes);
    const auto public_exchange = hex(public_key(exchange.bytes, false));
    auto lane = control_->discovery->make_lane();
    svc::DhtRendezvousClient reader(*lane);
    std::optional<Publication> announcement;
    std::array<uint64_t, slot_count> seen{};
    std::unordered_map<std::string, Reply> replies;
    auto next_refresh = Clock::time_point::min();
    bool ready = false;
    while (!stopped(*control_)) {
        if (control_->upnp && Clock::now() >= next_renew) {
            if (!lease.refresh()) {
                control_->stop(RCP2P_NETWORK);
                return;
            }
            next_renew = Clock::now() + 10min;
        }
        lane->advance();
        reap();
        if (!ready) {
            const auto status = control_->discovery->status();
            if (status.listen_startup_failed) {
                control_->stop(RCP2P_DHT_STARTUP);
                return;
            }
            if (status.listen_ready) {
                std::lock_guard state(control_->mutex);
                ready = true;
                control_->events.push_back({RCP2P_READY, {}});
                control_->progress.fetch_or(RCP2P_UDP_READY);
                control_->notify();
            }
        }
        if (ready) {
            const uint64_t time = now();
            const std::string expiry = std::to_string(time + record_ttl);
            if (Clock::now() >= next_refresh) {
                auto body = "S1|" + epoch + "|" + public_exchange + "|" + expiry;
                announcement.emplace(*lane,
                                     "service",
                                     true,
                                     epoch,
                                     signed_packet(directory, seed_.bytes, body));
                next_refresh = Clock::now() + 150s;
            }
            announcement->advance(directory);
            if (announcement->published) {
                control_->progress.fetch_or(RCP2P_DHT_PUBLISHED);
            }
            for (unsigned slot = 0; slot < slot_count; ++slot) {
                auto request = read(reader,
                                    directory,
                                    "slot/" + epoch + "/" + std::to_string(slot),
                                    false,
                                    seen[slot]);
                auto parts = fields(request);
                Key client_public{};
                if (parts.size() != 5 || parts[0] != "J1" || parts[1] != epoch ||
                    !fresh(parts[3]) || !parse_key(parts[2], client_public) ||
                    replies.contains(parts[2])) {
                    continue;
                }
                const auto signed_body =
                    parts[0] + "|" + parts[1] + "|" + parts[2] + "|" + parts[3];
                if (!verify_join_mac(directory.pairing, signed_body, parts[4])) {
                    continue;
                }
                // Bound unpublished replies and replay state independently of online sessions.
                if (replies.size() >= max_events) {
                    continue;
                }
                const auto context = epoch + "/" + parts[2];
                auto secret =
                    session_secret(exchange.bytes, client_public, directory.scope + context);
                if (secret.empty()) {
                    continue;
                }
                bool accepted =
                    admit(parts[2], directory.scope + "/session/" + context, std::move(secret));
                auto body =
                    "A1|" + epoch + "|" + parts[2] + (accepted ? "|ok|" : "|full|") + expiry;
                replies.emplace(parts[2],
                                Reply{time + record_ttl + 16,
                                      Publication(*lane,
                                                  "reply/" + context,
                                                  true,
                                                  epoch,
                                                  signed_packet(directory, seed_.bytes, body))});
            }
            for (auto it = replies.begin(); it != replies.end();) {
                if (it->second.expires < time) {
                    it = replies.erase(it);
                } else {
                    it->second.record.advance(directory);
                    ++it;
                }
            }
        }
        std::unique_lock state(control_->mutex);
        control_->cv.wait_for(state, 200ms, [&] { return control_->ending; });
    }
}

void MultiListener::run() noexcept {
    // Reject a second listener instead of silently giving it the first listener's socket.
    const bool owns_mux = !active_mux_listener.test_and_set();
    if (owns_mux) {
        try {
            listen();
        } catch (...) {
            control_->stop(RCP2P_INTERNAL);
        }
    } else {
        control_->stop(RCP2P_LIMIT);
    }
    {
        std::lock_guard lock(sessions_mutex_);
        for (auto &[raw, entry] : sessions_) {
            entry.session->endpoint->stop(RCP2P_OK);
        }
        for (auto &[raw, entry] : sessions_) {
            auto &endpoint = *entry.session->endpoint;
            if (endpoint.worker.joinable()) {
                endpoint.worker.join();
            }
            if (endpoint.detached_transport && !endpoint.finished) {
                endpoint.finish();
            }
        }
    }
    if (owns_mux) {
        active_mux_listener.clear();
    }
    control_->discovery.reset();
    std::lock_guard state(control_->mutex);
    control_->finished = true;
    control_->notify();
}

int MultiListener::wait(uint32_t timeout_ms, rcp2p_event **out) noexcept {
    if (!out) {
        return RCP2P_INVALID;
    }
    *out = nullptr;
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
    try {
        for (;;) {
            std::unique_lock ticket(wake_->mutex);
            auto version = wake_->generation;
            ticket.unlock();
            bool done;
            {
                std::lock_guard state(control_->mutex);
                done = control_->finished;
                const bool failed =
                    done && control_->reason != RCP2P_OK && !control_->terminal_delivered;
                if (!control_->events.empty() || failed) {
                    auto event = std::make_unique<rcp2p_event>();
                    if (!control_->events.empty()) {
                        event->item = std::move(control_->events.front());
                        control_->events.pop_front();
                    } else {
                        event->item.kind = RCP2P_CONNECT_FAILED;
                        event->reason = control_->reason;
                        control_->terminal_delivered = true;
                    }
                    *out = event.release();
                    return RCP2P_OK;
                }
            }
            {
                std::lock_guard lock(sessions_mutex_);
                for (;;) {
                    Endpoint *source;
                    {
                        std::lock_guard ready(wake_->mutex);
                        if (wake_->ready.empty()) {
                            break;
                        }
                        source = wake_->ready.front();
                        wake_->idle.splice(wake_->idle.end(), wake_->ready, source->wake_position);
                        source->queued = false;
                    }
                    auto it = sessions_.find(source);
                    if (it == sessions_.end()) {
                        continue;
                    }
                    auto &session = it->second.session;
                    int result = wait_session(session->endpoint, session.get(), 0, out);
                    if (result == RCP2P_TIMEOUT) {
                        continue;
                    }
                    if (result != RCP2P_OK) {
                        return result;
                    }
                    auto kind = (*out)->item.kind;
                    if (kind == RCP2P_CLOSED || kind == RCP2P_CONNECT_FAILED) {
                        wake_->forget(*source);
                        sessions_.erase(it);
                    } else {
                        std::lock_guard state(source->mutex);
                        if (!source->events.empty() || source->finished) {
                            wake_->notify(*source);
                        }
                    }
                    return RCP2P_OK;
                }
            }
            if (done) {
                return RCP2P_END;
            }
            ticket.lock();
            if (!wake_->changed.wait_until(ticket, deadline, [&] {
                    return version != wake_->generation;
                })) {
                return RCP2P_TIMEOUT;
            }
        }
    } catch (...) {
        return RCP2P_INTERNAL;
    }
}

int start_multi_server(const rcp2p_multi_server_options_t *options,
                       rcp2p_server **out,
                       std::shared_ptr<DiscoveryBackend> discovery) {
    if (!out) {
        return RCP2P_INVALID;
    }
    *out = nullptr;
    try {
        if (!options || options->struct_size < sizeof(*options) || !options->private_seed ||
            !valid_options(&options->endpoint, true) || !options->endpoint.ice_udp_port ||
            turn_uri(options->endpoint.stun_or_turn_uri)) {
            return RCP2P_INVALID;
        }
        auto server = std::make_unique<rcp2p_server>();
        auto endpoint = std::make_shared<Endpoint>(options->endpoint, true);
        if (options->mapped_public_ipv4) {
            if (options->endpoint.enable_upnp || !net::valid_mapping_ipv4(endpoint->bind) ||
                !net::valid_mapping_ipv4(options->mapped_public_ipv4)) {
                return RCP2P_INVALID;
            }
            endpoint->mapping = net::IceUdpPortMapping{
                endpoint->bind,
                endpoint->port,
                options->mapped_public_ipv4,
                options->mapped_public_port ? options->mapped_public_port : endpoint->port};
        } else if (options->mapped_public_port) {
            return RCP2P_INVALID;
        }
        endpoint->discovery = std::move(discovery);
        auto listener = std::make_shared<MultiListener>(endpoint,
                                                        options->private_seed,
                                                        options->max_sessions);
        listener->start();
        server->state->endpoint = std::move(endpoint);
        server->state->listener = std::move(listener);
        *out = server.release();
        return RCP2P_OK;
    } catch (...) {
        return RCP2P_INTERNAL;
    }
}

int start_multi_client(const rcp2p_multi_client_options_t *options,
                       rcp2p_client **out,
                       std::shared_ptr<DiscoveryBackend> discovery) {
    if (!out) {
        return RCP2P_INVALID;
    }
    *out = nullptr;
    try {
        if (!options || options->struct_size < sizeof(*options) || !options->public_key ||
            !valid_options(&options->endpoint, false)) {
            return RCP2P_INVALID;
        }
        auto client = std::make_unique<rcp2p_client>();
        auto endpoint = std::make_shared<Endpoint>(options->endpoint, false);
        endpoint->discovery = std::move(discovery);
        admission::Key key{};
        std::copy_n(options->public_key, key.size(), key.begin());
        auto session = std::make_unique<rcp2p_session>(endpoint);
        client->state->endpoint = endpoint;
        endpoint->worker = std::jthread([raw = endpoint.get(), key] {
            try {
                if (!raw->discovery) {
                    raw->discovery = std::make_shared<DiscoveryBackend>(raw->bind);
                }
                auto result = admission::join(*raw, key);
                if (result == RCP2P_OK) {
                    raw->run();
                    return;
                }
                raw->stop(result);
            } catch (...) {
                raw->stop(RCP2P_INTERNAL);
            }
            raw->finish();
        });
        client->state->session = session.release();
        *out = client.release();
        return RCP2P_OK;
    } catch (...) {
        return RCP2P_INTERNAL;
    }
}
} // namespace sdk

int32_t rcp2p_server_listen_multi(const rcp2p_multi_server_options_t *options,
                                  rcp2p_server_t **out_server) {
    return sdk::start_multi_server(options, out_server);
}

int32_t rcp2p_client_connect_multi(const rcp2p_multi_client_options_t *options,
                                   rcp2p_client_t **out_client) {
    return sdk::start_multi_client(options, out_client);
}
