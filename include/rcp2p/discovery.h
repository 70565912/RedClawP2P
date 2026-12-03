#ifndef RCP2P_DISCOVERY_H
#define RCP2P_DISCOVERY_H
#include "peer.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct rcp2p_dht rcp2p_dht;
typedef struct {
    uint32_t struct_size;
    const char *const *bootstrap;
    size_t bootstrap_count;
    const char *ipv4, *ipv6;
    int32_t port, publish_timeout_ms, fetch_timeout_ms, enable_ipv6;
} rcp2p_dht_options;
typedef struct {
    const char *topic, *lane;
    const uint8_t *blob;
    size_t size;
    uint64_t revision, expires;
} rcp2p_record;
typedef struct { int32_t state, failure; uint64_t expires; } rcp2p_publication;
typedef void (RCP2P_CALL *rcp2p_record_visitor)(void *, const rcp2p_record *);
typedef struct {
    size_t publish_records;
    size_t publish_in_flight;
    size_t publish_records_peak;
    uint64_t publish_late_events;
    uint64_t publish_backpressure;
    int32_t listen_port;
    int32_t listen_port_auto_selected;
    int32_t listen_ready;
    int32_t listen_startup_failed;
    uint32_t listen_port_probe_attempts;
    int32_t listen_succeeded_count;
    int32_t listen_failed_count;
    int32_t bootstrap_count;
    int32_t dht_error_count;
    int32_t external_ip_count;
    int32_t dht_log_count;
    int32_t put_alert_count;
    int32_t last_put_num_success;
    uint64_t mutable_get_started_count;
    uint64_t mutable_get_response_count;
    uint64_t mutable_get_authoritative_count;
    uint64_t mutable_get_non_authoritative_count;
    uint64_t mutable_get_pending_poll_count;
    uint64_t mutable_get_cache_hit_count;
    int32_t mutable_get_pending_count;
    int64_t last_mutable_get_elapsed_ms;
    int64_t max_mutable_get_elapsed_ms;
    int64_t last_mutable_get_sequence;
    int32_t dht_nodes;
    int32_t dht_node_cache;
    int32_t bootstrap_seen;
    const char *listen_port_selection_error;
    const char *listen_address;
    const char *listen_interfaces;
    const char *last_listen_success;
    const char *last_listen_failure;
    const char *last_dht_error;
    const char *last_external_ip;
    const char *const *recent_dht_logs;
    size_t recent_dht_logs_count;
    const char *const *bootstrap_nodes;
    size_t bootstrap_nodes_count;
} rcp2p_dht_status;
typedef void (RCP2P_CALL *rcp2p_status_visitor)(void *, const rcp2p_dht_status *);
typedef struct {
    int32_t attempted, mapped, internal_port, external_port;
    const char *internal_ip, *external_ip, *status, *detail;
} rcp2p_mapping;
typedef void (RCP2P_CALL *rcp2p_mapping_visitor)(void *, const rcp2p_mapping *);
/* Record and diagnostic views are valid only during the synchronous visitor. */
RCP2P_API rcp2p_dht *rcp2p_dht_create(const rcp2p_dht_options *, rcp2p_error *);
RCP2P_API void rcp2p_dht_destroy(rcp2p_dht *);
RCP2P_API void rcp2p_dht_advance(rcp2p_dht *);
RCP2P_API int32_t rcp2p_dht_select_port(int32_t requested, const char *ipv4, const char *ipv6, int32_t enable_ipv6,
                                        uint32_t *attempts, rcp2p_error *);
RCP2P_API void rcp2p_dht_pump(rcp2p_dht *, int32_t timeout_ms);
RCP2P_API int32_t rcp2p_dht_port(rcp2p_dht *);
RCP2P_API rcp2p_publication rcp2p_dht_publish(rcp2p_dht *, const rcp2p_record *, const char *token, rcp2p_error *);
RCP2P_API int32_t rcp2p_dht_fetch(rcp2p_dht *, const char *topic, const char *lane, uint64_t after, const char *token,
                                    rcp2p_record_visitor, void *, rcp2p_error *);
RCP2P_API int32_t rcp2p_dht_inspect(rcp2p_dht *, rcp2p_status_visitor, void *);
RCP2P_API int32_t rcp2p_map_udp(int32_t port, const char *description, const char *interface_address, rcp2p_mapping_visitor, void *);
#ifdef __cplusplus
}
#endif
#endif
