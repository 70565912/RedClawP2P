#ifndef RCP2P_DISCOVERY_H
#define RCP2P_DISCOVERY_H

/**
 * @file discovery.h
 * Mainline DHT record transport for applications providing their own
 * signaling. server_listen/client_connect already handle discovery.
 * External callers own the topic, lane, shared token, encrypted payload,
 * revision sequence, and record expiry policy.
 *
 * Zero-initialize the options, set struct_size, and supply bootstrap nodes,
 * listen addresses and deadlines in milliseconds. Check create for NULL.
 * Drive the handle with advance/pump; inspect listen_ready before advertising
 * listener readiness. Stop application calls and destroy the handle on exit.
 */

#include "peer.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rcp2p_dht rcp2p_dht;

typedef struct {
    uint32_t struct_size;
    const char *const *bootstrap;
    size_t bootstrap_count;
    const char *ipv4;
    const char *ipv6;
    int32_t port;
    int32_t publish_timeout_ms;
    int32_t fetch_timeout_ms;
    int32_t enable_ipv6;
} rcp2p_dht_options;

/*
 * Publish inputs belong to the caller. topic and lane identify a stream;
 * blob holds size bytes of already encrypted payload. revision orders its
 * updates. expires is an absolute Unix timestamp in seconds.
 */
typedef struct {
    const char *topic;
    const char *lane;
    const uint8_t *blob;
    size_t size;
    uint64_t revision;
    uint64_t expires;
} rcp2p_record;

/*
 * state: 0 pending, 1 succeeded, 2 retryable failure, 3 permanent failure.
 * failure value 1 denotes expiry. Drive the store and recheck pending
 * publications; succeeded confirms publication.
 */
typedef struct {
    int32_t state;
    int32_t failure;
    uint64_t expires;
} rcp2p_publication;

typedef void (RCP2P_CALL *rcp2p_record_visitor)(
    void *context,
    const rcp2p_record *record);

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

typedef void (RCP2P_CALL *rcp2p_status_visitor)(
    void *context,
    const rcp2p_dht_status *status);

typedef struct {
    int32_t attempted;
    int32_t mapped;
    int32_t internal_port;
    int32_t external_port;
    const char *internal_ip;
    const char *external_ip;
    const char *status;
    const char *detail;
} rcp2p_mapping;

typedef void (RCP2P_CALL *rcp2p_mapping_visitor)(
    void *context,
    const rcp2p_mapping *mapping);

/* Record and diagnostic views are valid only during the synchronous visitor. */
RCP2P_API rcp2p_dht *rcp2p_dht_create(
    const rcp2p_dht_options *options,
    rcp2p_error *error);

RCP2P_API void rcp2p_dht_destroy(rcp2p_dht *dht);

RCP2P_API void rcp2p_dht_advance(rcp2p_dht *dht);

/*
 * Probe a listener port (0 selects automatically). Success returns a candidate
 * port and failure returns 0. Actual listener readiness comes from inspect.
 * pump accepts a bounded wait in milliseconds; advance processes ready work.
 */
RCP2P_API int32_t rcp2p_dht_select_port(
    int32_t requested,
    const char *ipv4,
    const char *ipv6,
    int32_t enable_ipv6,
    uint32_t *attempts,
    rcp2p_error *error);

RCP2P_API void rcp2p_dht_pump(rcp2p_dht *dht, int32_t timeout_ms);

RCP2P_API int32_t rcp2p_dht_port(rcp2p_dht *dht);

RCP2P_API rcp2p_publication rcp2p_dht_publish(
    rcp2p_dht *dht,
    const rcp2p_record *record,
    const char *token,
    rcp2p_error *error);

/*
 * Request a revision newer than after, using the matching topic, lane and
 * token. A return of 1 means the visitor received a record synchronously.
 * Zero can mean a pending lookup, no record or an error. Inspect error.detail
 * where available. Copy any fields needed beyond the visit.
 */
RCP2P_API int32_t rcp2p_dht_fetch(
    rcp2p_dht *dht,
    const char *topic,
    const char *lane,
    uint64_t after,
    const char *token,
    rcp2p_record_visitor visitor,
    void *context,
    rcp2p_error *error);

/*
 * inspect provides listener and routing status. Its addresses and log entries
 * can identify network details. map_udp returns 1 when the visitor ran:
 * check mapping.mapped and the returned ports for actual mapping success.
 */
RCP2P_API int32_t rcp2p_dht_inspect(
    rcp2p_dht *dht,
    rcp2p_status_visitor visitor,
    void *context);

RCP2P_API int32_t rcp2p_map_udp(
    int32_t port,
    const char *description,
    const char *interface_address,
    rcp2p_mapping_visitor visitor,
    void *context);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* RCP2P_DISCOVERY_H */
