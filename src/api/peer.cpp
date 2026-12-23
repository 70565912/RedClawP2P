#include "c_error.hpp"
#include "redclaw/net/net_module.h"
#include <cstdio>
#include <memory>
using namespace redclaw::net;
using rcp2p_internal::guarded;
struct rcp2p_peer {
    IceConnectivityWrapper native;
    bool diagnostic = false, authenticated_config = false;
    bool video_track = false;
};
struct rcp2p_sender { std::function<bool(std::span<const uint8_t>)> send; };
namespace {
bool channel(int32_t k) { return k >= RCP2P_MEDIA && k <= RCP2P_AUDIO; }
}
rcp2p_peer *rcp2p_peer_create(int32_t diagnostic_mode) {
    try {
        auto p = std::make_unique<rcp2p_peer>();
        p->diagnostic = diagnostic_mode == 1;
        return p.release();
    } catch (...) { return nullptr; }
}
void rcp2p_peer_destroy(rcp2p_peer *p) { delete p; }
void rcp2p_peer_enable_video_v1(rcp2p_peer *peer, int32_t enabled) {
    if (peer) {
        peer->video_track = enabled == 1;
        if (peer->diagnostic && peer->video_track) {
            std::fputs(
                "rcp2p: diagnostic_mode=1 with video track skips SCRAM; "
                "MEDIA is not cryptographically bound. Use production credentials.\n",
                stderr);
        }
    }
}
int32_t rcp2p_peer_video_active_v1(rcp2p_peer *peer) {
    return peer && peer->native.videoTrackActive();
}
int32_t rcp2p_peer_auth(rcp2p_peer *p, int32_t host, const char *secret) {
    if (!p || !secret) return 0;
    try {
        if (!p->native.requireConnectionAuthentication({host != 0, secret})) return 0;
        p->authenticated_config = true;
        return 1;
    } catch (...) { return 0; }
}
int32_t rcp2p_peer_start(rcp2p_peer *p, const rcp2p_peer_config *c, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& error) -> int32_t {
        if (!p || !c || c->struct_size < sizeof(*c) || (c->server_count && !c->servers)
            || (c->channel_count && !c->channels) || c->channel_count > 8) return 0;
        if (!p->diagnostic && !p->authenticated_config) {
            error = "connection_credentials_unavailable";
            return 0;
        }
        if (p->diagnostic && p->video_track) {
            std::fputs(
                "rcp2p: refusing silent diagnostic video gather; MEDIA path is unauthenticated.\n",
                stderr);
        }
        IceGatheringConfig cfg;
        cfg.data_channels.clear();
        for (size_t i=0; i<c->channel_count; ++i) {
            if (!channel(c->channels[i])) return 0;
            cfg.data_channels.push_back(DataChannelKind(c->channels[i]));
        }
        for (size_t i=0; i<c->server_count; ++i) {
            if (!c->servers[i]) return 0;
            cfg.ice_servers.emplace_back(c->servers[i]);
        }
        if (c->bind_address) cfg.bind_address = c->bind_address;
        if (c->internal_address && c->external_address)
            cfg.udp_port_mapping = IceUdpPortMapping{c->internal_address, c->internal_port, c->external_address, c->external_port};
        cfg.initiate_offer = c->offer != 0;
        cfg.video_track = p->video_track;
        cfg.enable_ice_tcp = c->enable_tcp != 0;
        cfg.initial_check_window_ms = c->initial_check_ms;
        cfg.port_range_begin = c->port_begin;
        cfg.port_range_end = c->port_end;
        return p->native.startGathering(cfg, &error);
    });
}
int32_t rcp2p_peer_reserve(rcp2p_peer *p, uint16_t port, const char *address, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& error) {
        if (!p) return int32_t(0);
        return int32_t(p->native.reserveFixedUdpPort(port, address ? address : "", &error));
    });
}
int32_t rcp2p_peer_candidate(rcp2p_peer *p, const char *sdp, const char *mid, rcp2p_error *out) {
    return guarded(out, 5, [&](std::string& error) {
        if (!p || !(sdp && mid)) return int32_t(5);
        return int32_t(p->native.tryApplyRemoteCandidate(sdp, mid, &error));
    });
}
int32_t rcp2p_peer_description(rcp2p_peer *p, const char *sdp, int32_t offer, int32_t answer, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& error) {
        if (!p || !(sdp)) return int32_t(0);
        return int32_t(p->native.applyRemoteDescription(sdp, offer != 0, &error, answer != 0));
    });
}
int32_t rcp2p_peer_emit_description(rcp2p_peer *p, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& error) {
        if (!p) return int32_t(0);
        return int32_t(p->native.emitLocalDescription(&error));
    });
}
int32_t rcp2p_peer_threshold(rcp2p_peer *p, int32_t k, size_t bytes, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& error) {
        if (!p || !(channel(k))) return int32_t(0);
        return int32_t(p->native.setDataChannelBufferedAmountLowThreshold(DataChannelKind(k), bytes, &error));
    });
}
int32_t rcp2p_peer_channel_open(rcp2p_peer *p, int32_t k, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& error) {
        if (!p || !(channel(k))) return int32_t(0);
        return int32_t(p->native.ensureDataChannel(DataChannelKind(k), &error));
    });
}
int32_t rcp2p_peer_channel_close(rcp2p_peer *p, int32_t k, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& error) {
        if (!p || !(channel(k))) return int32_t(0);
        return int32_t(p->native.closeDataChannel(DataChannelKind(k), &error));
    });
}
int32_t rcp2p_peer_auth_state(rcp2p_peer *p, rcp2p_error *out) {
    return guarded(out, 3, [&](std::string& error) {
        if (!p) return int32_t(3);
        return int32_t(p->native.authenticationState(&error));
    });
}
int32_t rcp2p_peer_subscribe(rcp2p_peer *p, int32_t type, rcp2p_peer_callback cb, void *ctx, rcp2p_dispose dispose) {
    try {
        auto owner = std::shared_ptr<void>(ctx, [dispose](void *x) { if (dispose) dispose(x); });
        if (!p) return 0;
        auto notify = [owner, cb](int32_t kind, const char *s=nullptr, const char *mid=nullptr,
                                   const uint8_t *bytes=nullptr, size_t size=0) {
            const rcp2p_peer_event event{kind, s, mid, bytes, size};
            cb(owner.get(), &event);
        };
        switch (type) {
        case RCP2P_PEER_STATE:
            p->native.onConnectionStateChanged(cb ? ConnectionStateChangedCallback([notify](IceConnectionState value) { notify(int(value)); }) : ConnectionStateChangedCallback{});
            break;
        case RCP2P_PEER_GATHERING:
            p->native.onGatheringStateChanged(cb ? GatheringStateChangedCallback([notify](IceGatheringState value) { notify(int(value)); }) : GatheringStateChangedCallback{});
            break;
        case RCP2P_PEER_CANDIDATE:
            p->native.onLocalCandidate(cb ? LocalCandidateCallback([notify](const std::string& s, const std::string& mid) { notify(0, s.c_str(), mid.c_str()); }) : LocalCandidateCallback{});
            break;
        case RCP2P_PEER_DESCRIPTION:
            p->native.onLocalDescription(cb ? LocalDescriptionCallback([notify](const std::string& s, bool offer) { notify(int(offer), s.c_str()); }) : LocalDescriptionCallback{});
            break;
        case RCP2P_PEER_OPEN:
            p->native.onDataChannelOpen(cb ? DataChannelOpenCallback([notify](DataChannelKind k) { notify(int(k)); }) : DataChannelOpenCallback{});
            break;
        case RCP2P_PEER_CLOSED:
            p->native.onDataChannelClosed(cb ? DataChannelClosedCallback([notify](DataChannelKind k) { notify(int(k)); }) : DataChannelClosedCallback{});
            break;
        case RCP2P_PEER_TEXT:
            p->native.onDataChannelMessage(cb ? DataChannelMessageCallback([notify](DataChannelKind k, const std::string& s) { notify(int(k), nullptr, nullptr, reinterpret_cast<const uint8_t*>(s.data()), s.size()); }) : DataChannelMessageCallback{});
            break;
        case RCP2P_PEER_BINARY:
            p->native.onDataChannelBinaryMessage(cb ? DataChannelBinaryMessageCallback([notify](DataChannelKind k, std::span<const uint8_t> bytes) { notify(int(k), nullptr, nullptr, bytes.data(), bytes.size()); }) : DataChannelBinaryMessageCallback{});
            break;
        case RCP2P_PEER_WRITABLE:
            p->native.onDataChannelWritable(cb ? DataChannelWritableCallback([notify](DataChannelKind k) { notify(int(k)); }) : DataChannelWritableCallback{});
            break;
        default: return 0;
        }
        return 1;
    } catch (...) { return 0; }
}
int32_t rcp2p_peer_send(rcp2p_peer *p, int32_t k, int32_t binary, const uint8_t *bytes, size_t size,
                        rcp2p_send_info *outcome, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& error) {
        if (!p || !channel(k) || (!bytes && size)) return false;
        if (!binary) return p->native.sendDataChannelMessage(DataChannelKind(k),
            size ? std::string(reinterpret_cast<const char*>(bytes), size) : std::string(), &error);
        DataChannelSendOutcome result;
        const bool ok = p->native.sendDataChannelBinaryMessage(DataChannelKind(k), {bytes, size}, &error, &result);
        if (outcome) *outcome = {int32_t(result.disposition), result.buffered_amount};
        return ok;
    });
}
int32_t rcp2p_peer_channel_stats(rcp2p_peer *p, int32_t k, rcp2p_channel_stats *s, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& error) {
        DataChannelTransportStats stats;
        if (!p || !s || !channel(k) || !p->native.getDataChannelTransportStats(DataChannelKind(k), &stats, &error)) return false;
        *s = {stats.available, stats.open, stats.send_blocked, stats.buffered_amount, stats.available_amount,
              stats.max_message_size, stats.buffered_amount_low_threshold};
        return true;
    });
}
rcp2p_sender *rcp2p_peer_bind_sender(rcp2p_peer *p, int32_t k) {
    try {
        if (!p || !channel(k)) return nullptr;
        auto send = p->native.bindDataChannelBinarySender(DataChannelKind(k));
        return send ? new rcp2p_sender{std::move(send)} : nullptr;
    } catch (...) { return nullptr; }
}
int32_t rcp2p_sender_send(rcp2p_sender *s, const uint8_t *p, size_t n) {
    try { return s && (p || !n) && s->send({p,n}); } catch (...) { return 0; }
}
void rcp2p_sender_destroy(rcp2p_sender *s) { delete s; }
int32_t rcp2p_peer_state(rcp2p_peer *p) {
    try { if (p) return int32_t(p->native.connection_state()); } catch (...) {}
    return int32_t(IceConnectionState::kFailed);
}
void rcp2p_peer_close(rcp2p_peer *p) { try { if (p) p->native.close(); } catch (...) {} }
int32_t rcp2p_peer_retire(rcp2p_peer *p) { try { return p && p->native.retireAndDrain(); } catch (...) { return 0; } }
int32_t rcp2p_peer_shutdown(rcp2p_peer *p) { try { return p && p->native.shutdown(); } catch (...) { return 0; } }
int32_t rcp2p_peer_diagnostics(rcp2p_peer *p, rcp2p_diag_counts *counts, rcp2p_diag_visitor visit, void *ctx) {
    if (!p || !counts) return 0;
    try {
        auto s = p->native.diagnostics();
        *counts = {s.event_sequence, s.ignored_stale_callbacks, s.callback_failures, s.ice_check_generation, {}};
        static_assert(kIceCheckKindCount <= 64);
        std::copy(s.ice_check_totals.begin(), s.ice_check_totals.end(), counts->totals);
        auto emit = [&](int32_t group, const TransportDiagnosticEvent& e) {
            rcp2p_diag_event v{e.sequence, e.steady_ms, e.peer_generation, e.channel_generation, int32_t(e.layer),
                e.channel ? int32_t(*e.channel) : -1, e.native_state, e.failure, e.reason.c_str(), e.pair_id,
                e.local_candidate_type, e.remote_candidate_type, e.occurrences};
            if (visit) visit(ctx, group, &v);
        };
        if (s.first_failure) emit(0, *s.first_failure);
        for (const auto& e : s.recent_events) emit(1, e);
        for (const auto& e : s.candidate_events) emit(2, e);
        return 1;
    } catch (...) { return 0; }
}
