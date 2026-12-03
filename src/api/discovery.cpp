#include "rcp2p/discovery.h"
#include "c_error.hpp"
#include "redclaw/service/dht_rendezvous.h"
#include "redclaw/service/upnp_port_mapping.h"
#include "../service/src/dht_listen_port_selection.h"
using namespace redclaw::service;
using rcp2p_internal::guarded;
struct rcp2p_dht { LibtorrentDhtRendezvousStore store; };
rcp2p_dht *rcp2p_dht_create(const rcp2p_dht_options *o, rcp2p_error *out) {
    rcp2p_dht *result = nullptr;
    guarded(out, 0, [&](std::string&) {
        if (!o || o->struct_size < sizeof(*o) || (!o->bootstrap && o->bootstrap_count)) return false;
        LibtorrentDhtRendezvousStoreOptions opts;
        for (size_t i=0; i<o->bootstrap_count; ++i) {
            if (!o->bootstrap[i]) return false;
            opts.bootstrap_nodes.emplace_back(o->bootstrap[i]);
        }
        if (o->ipv4) opts.listen_address = o->ipv4;
        if (o->ipv6) opts.listen_ipv6_address = o->ipv6;
        opts.listen_port = o->port;
        opts.enable_ipv6 = o->enable_ipv6 != 0;
        opts.publish_timeout_milliseconds = o->publish_timeout_ms;
        opts.fetch_timeout_milliseconds = o->fetch_timeout_ms;
        result = new rcp2p_dht{LibtorrentDhtRendezvousStore(std::move(opts))};
        return true;
    });
    return result;
}
void rcp2p_dht_destroy(rcp2p_dht *d) { delete d; }
void rcp2p_dht_advance(rcp2p_dht *d) { try { if (d) d->store.advance(); } catch (...) {} }
int32_t rcp2p_dht_select_port(int32_t port, const char *v4, const char *v6, int32_t enable_ipv6,
                              uint32_t *attempts, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& err) {
        const auto result = detail::select_dht_listen_port(port, v4 ? v4 : "", v6 ? v6 : "", enable_ipv6 != 0);
        if (attempts) *attempts = result.probe_attempts;
        err = result.error_detail;
        return result.selected_port;
    });
}
void rcp2p_dht_pump(rcp2p_dht *d, int32_t ms) { try { if (d) d->store.pump_alerts(std::chrono::milliseconds(ms)); } catch (...) {} }
int32_t rcp2p_dht_port(rcp2p_dht *d) { try { return d ? d->store.listen_port() : 0; } catch (...) { return 0; } }
rcp2p_publication rcp2p_dht_publish(rcp2p_dht *d, const rcp2p_record *r, const char *token, rcp2p_error *out) {
    rcp2p_publication result{int32_t(DhtPublishState::kPermanentFailure),0,0};
    guarded(out, 0, [&](std::string& err) {
        if (!d || !r || !r->topic || !r->lane || !r->blob || !token) return false;
        DhtEncryptedRecord record{r->topic, r->lane, std::string(reinterpret_cast<const char*>(r->blob), r->size), r->revision, r->expires};
        auto p = d->store.publish(record, token, &err);
        result = {int32_t(p.state), int32_t(p.failure), p.expires_at_unix};
        return true;
    });
    return result;
}
int32_t rcp2p_dht_fetch(rcp2p_dht *d, const char *topic, const char *lane, uint64_t after, const char *token,
                        rcp2p_record_visitor visit, void *ctx, rcp2p_error *out) {
    return guarded(out, 0, [&](std::string& err) {
        if (!d || !topic || !lane || !token || !visit) return false;
        auto r = d->store.fetch(topic, lane, after, token, &err);
        if (!r) return false;
        const rcp2p_record v{r->topic_hex.c_str(), r->lane.c_str(), reinterpret_cast<const uint8_t*>(r->encrypted_blob.data()),
                              r->encrypted_blob.size(), r->revision, r->expires_at_unix};
        visit(ctx, &v);
        return true;
    });
}
int32_t rcp2p_dht_inspect(rcp2p_dht *d, rcp2p_status_visitor visit, void *ctx) {
    if (!d || !visit) return 0;
    try {
        auto s = d->store.diagnostics_snapshot();
        rcp2p_dht_status v{};
        v.publish_records = s.publish_records;
        v.publish_in_flight = s.publish_in_flight;
        v.publish_records_peak = s.publish_records_peak;
        v.publish_late_events = s.publish_late_events;
        v.publish_backpressure = s.publish_backpressure;
        v.listen_port = s.listen_port;
        v.listen_port_auto_selected = s.listen_port_auto_selected;
        v.listen_ready = s.listen_ready;
        v.listen_startup_failed = s.listen_startup_failed;
        v.listen_port_probe_attempts = s.listen_port_probe_attempts;
        v.listen_succeeded_count = s.listen_succeeded_count;
        v.listen_failed_count = s.listen_failed_count;
        v.bootstrap_count = s.bootstrap_count;
        v.dht_error_count = s.dht_error_count;
        v.external_ip_count = s.external_ip_count;
        v.dht_log_count = s.dht_log_count;
        v.put_alert_count = s.put_alert_count;
        v.last_put_num_success = s.last_put_num_success;
        v.mutable_get_started_count = s.mutable_get_started_count;
        v.mutable_get_response_count = s.mutable_get_response_count;
        v.mutable_get_authoritative_count = s.mutable_get_authoritative_count;
        v.mutable_get_non_authoritative_count = s.mutable_get_non_authoritative_count;
        v.mutable_get_pending_poll_count = s.mutable_get_pending_poll_count;
        v.mutable_get_cache_hit_count = s.mutable_get_cache_hit_count;
        v.mutable_get_pending_count = s.mutable_get_pending_count;
        v.last_mutable_get_elapsed_ms = s.last_mutable_get_elapsed_ms;
        v.max_mutable_get_elapsed_ms = s.max_mutable_get_elapsed_ms;
        v.last_mutable_get_sequence = s.last_mutable_get_sequence;
        v.dht_nodes = s.dht_nodes;
        v.dht_node_cache = s.dht_node_cache;
        v.bootstrap_seen = s.bootstrap_seen;
        v.listen_port_selection_error = s.listen_port_selection_error.c_str();
        v.listen_address = s.listen_address.c_str();
        v.listen_interfaces = s.listen_interfaces.c_str();
        v.last_listen_success = s.last_listen_success.c_str();
        v.last_listen_failure = s.last_listen_failure.c_str();
        v.last_dht_error = s.last_dht_error.c_str();
        v.last_external_ip = s.last_external_ip.c_str();
        std::vector<const char*> recent_dht_logs;
        for (const auto& x : s.recent_dht_logs) recent_dht_logs.push_back(x.c_str());
        v.recent_dht_logs = recent_dht_logs.data();
        v.recent_dht_logs_count = recent_dht_logs.size();
        std::vector<const char*> bootstrap_nodes;
        for (const auto& x : s.bootstrap_nodes) bootstrap_nodes.push_back(x.c_str());
        v.bootstrap_nodes = bootstrap_nodes.data();
        v.bootstrap_nodes_count = bootstrap_nodes.size();
        visit(ctx, &v);
        return 1;
    } catch (...) { return 0; }
}
int32_t rcp2p_map_udp(int32_t port, const char *desc, const char *interface_address, rcp2p_mapping_visitor visit, void *ctx) {
    if (!desc || !interface_address || !visit) return 0;
    try {
        auto m = attempt_upnp_udp_port_mapping(port, desc, interface_address);
        rcp2p_mapping v{m.attempted, m.mapped, m.internal_port, m.external_port, m.internal_ip.c_str(),
                        m.external_ip.c_str(), m.status.c_str(), m.detail.c_str()};
        visit(ctx, &v);
        return 1;
    } catch (...) { return 0; }
}
