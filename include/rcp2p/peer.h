#ifndef RCP2P_PEER_H
#define RCP2P_PEER_H
#include "rcp2p.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Externally signaled WebRTC peer. All views are borrowed for the call.
   Channels have stable IDs and use RedClaw's existing v1 wire labels. */
typedef struct rcp2p_peer rcp2p_peer;
typedef struct rcp2p_sender rcp2p_sender;
enum { RCP2P_MEDIA, RCP2P_CONTROL, RCP2P_AGENT, RCP2P_NAVIGATION, RCP2P_DEBUG, RCP2P_TERMINAL, RCP2P_TRANSFER, RCP2P_AUDIO };
enum { RCP2P_PEER_STATE, RCP2P_PEER_GATHERING, RCP2P_PEER_CANDIDATE, RCP2P_PEER_DESCRIPTION, RCP2P_PEER_OPEN, RCP2P_PEER_CLOSED, RCP2P_PEER_TEXT, RCP2P_PEER_BINARY, RCP2P_PEER_WRITABLE };
typedef struct { char detail[512]; } rcp2p_error;
typedef struct {
    uint32_t struct_size;
    const char *const *servers;
    size_t server_count;
    const char *bind_address, *internal_address, *external_address;
    uint16_t internal_port, external_port, port_begin, port_end;
    uint32_t initial_check_ms;
    int32_t enable_tcp, offer;
    const int32_t *channels;
    size_t channel_count;
} rcp2p_peer_config;
typedef struct {
    int32_t kind;
    const char *text, *mid;
    const uint8_t *bytes;
    size_t size;
} rcp2p_peer_event;
typedef void (RCP2P_CALL *rcp2p_peer_callback)(void *, const rcp2p_peer_event *);
typedef void (RCP2P_CALL *rcp2p_dispose)(void *);
typedef struct { int32_t queued; size_t buffered; } rcp2p_send_info;
typedef struct {
    int32_t available, open, blocked;
    size_t buffered, available_bytes, max_message, low_threshold;
} rcp2p_channel_stats;
typedef struct {
    uint64_t sequence, steady_ms, peer_generation, channel_generation;
    int32_t layer, channel, native_state, failure;
    const char *reason;
    int32_t pair_id, local_type, remote_type;
    uint64_t occurrences;
} rcp2p_diag_event;
typedef void (RCP2P_CALL *rcp2p_diag_visitor)(void *, int32_t group, const rcp2p_diag_event *);
typedef struct {
    uint64_t sequence, stale, failures, generation, totals[64];
} rcp2p_diag_counts;
/* In production use 0 and configure credentials before gathering.
   diagnostic_mode=1 explicitly permits unauthenticated diagnostic peer pairs. */
RCP2P_API rcp2p_peer *rcp2p_peer_create(int32_t diagnostic_mode);
RCP2P_API void rcp2p_peer_destroy(rcp2p_peer *);
RCP2P_API int32_t rcp2p_peer_auth(rcp2p_peer *, int32_t host, const char *credential);
RCP2P_API int32_t rcp2p_peer_auth_state(rcp2p_peer *, rcp2p_error *);
RCP2P_API int32_t rcp2p_peer_reserve(rcp2p_peer *, uint16_t, const char *, rcp2p_error *);
RCP2P_API int32_t rcp2p_peer_start(rcp2p_peer *, const rcp2p_peer_config *, rcp2p_error *);
RCP2P_API int32_t rcp2p_peer_candidate(rcp2p_peer *, const char *, const char *, rcp2p_error *);
RCP2P_API int32_t rcp2p_peer_description(rcp2p_peer *, const char *, int32_t offer, int32_t answer, rcp2p_error *);
RCP2P_API int32_t rcp2p_peer_emit_description(rcp2p_peer *, rcp2p_error *);
/* Takes ownership of context (also on failure). dispose runs after the last in-flight callback. */
RCP2P_API int32_t rcp2p_peer_subscribe(rcp2p_peer *, int32_t type, rcp2p_peer_callback, void *, rcp2p_dispose);
RCP2P_API int32_t rcp2p_peer_send(rcp2p_peer *, int32_t channel, int32_t binary, const uint8_t *, size_t, rcp2p_send_info *, rcp2p_error *);
RCP2P_API int32_t rcp2p_peer_threshold(rcp2p_peer *, int32_t, size_t, rcp2p_error *);
RCP2P_API int32_t rcp2p_peer_channel_stats(rcp2p_peer *, int32_t, rcp2p_channel_stats *, rcp2p_error *);
RCP2P_API int32_t rcp2p_peer_channel_open(rcp2p_peer *, int32_t, rcp2p_error *);
RCP2P_API int32_t rcp2p_peer_channel_close(rcp2p_peer *, int32_t, rcp2p_error *);
RCP2P_API rcp2p_sender *rcp2p_peer_bind_sender(rcp2p_peer *, int32_t);
RCP2P_API int32_t rcp2p_sender_send(rcp2p_sender *, const uint8_t *, size_t);
RCP2P_API void rcp2p_sender_destroy(rcp2p_sender *);
RCP2P_API int32_t rcp2p_peer_state(rcp2p_peer *);
RCP2P_API void rcp2p_peer_close(rcp2p_peer *);
RCP2P_API int32_t rcp2p_peer_retire(rcp2p_peer *);
RCP2P_API int32_t rcp2p_peer_shutdown(rcp2p_peer *);
RCP2P_API int32_t rcp2p_peer_diagnostics(rcp2p_peer *, rcp2p_diag_counts *, rcp2p_diag_visitor, void *);
#ifdef __cplusplus
}
#endif
#endif
