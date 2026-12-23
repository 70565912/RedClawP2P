#ifndef RCP2P_PEER_H
#define RCP2P_PEER_H

/**
 * @file peer.h
 * WebRTC peer for callers with an existing signaling channel. Configure
 * credentials and subscribe to local SDP/ICE before starting the peer.
 * Forward those events through your signaling layer and apply the remote
 * records to the corresponding peer. Use an accepted authentication state
 * and an open channel for application data.
 * Boolean operations return 1 on success and 0 on failure. State queries
 * and peer_candidate return the individual status values described below.
 */

#include "rcp2p.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Externally signaled WebRTC peer. All views are borrowed for the call.
 * Channels have stable IDs and use RedClaw's existing v1 wire labels.
 */
typedef struct rcp2p_peer rcp2p_peer;
typedef struct rcp2p_sender rcp2p_sender;

enum {
    RCP2P_MEDIA,
    RCP2P_CONTROL,
    RCP2P_AGENT,
    RCP2P_NAVIGATION,
    RCP2P_DEBUG,
    RCP2P_TERMINAL,
    RCP2P_TRANSFER,
    RCP2P_AUDIO
};

enum {
    RCP2P_PEER_STATE,
    RCP2P_PEER_GATHERING,
    RCP2P_PEER_CANDIDATE,
    RCP2P_PEER_DESCRIPTION,
    RCP2P_PEER_OPEN,
    RCP2P_PEER_CLOSED,
    RCP2P_PEER_TEXT,
    RCP2P_PEER_BINARY,
    RCP2P_PEER_WRITABLE
};

typedef struct {
    char detail[512];
} rcp2p_error;

/*
 * Zero-initialize and set struct_size. Supply server_count URI strings and
 * up to eight channel IDs. offer chooses the initiating side. For an explicit
 * UDP mapping, supply both address/port pairs. The config arrays and strings
 * are copied on start.
 */
typedef struct {
    uint32_t struct_size;
    const char *const *servers;
    size_t server_count;

    const char *bind_address;
    const char *internal_address;
    const char *external_address;
    uint16_t internal_port;
    uint16_t external_port;
    uint16_t port_begin;
    uint16_t port_end;
    uint32_t initial_check_ms;
    int32_t enable_tcp;
    int32_t offer;

    const int32_t *channels;
    size_t channel_count;
} rcp2p_peer_config;

/*
 * Interpret kind according to the subscription. STATE and GATHERING carry
 * state numbers. DESCRIPTION has the offer flag in kind and SDP in text.
 * CANDIDATE supplies SDP in text and the media ID in mid. OPEN, CLOSED,
 * WRITABLE, TEXT and BINARY carry the channel ID in kind. TEXT and BINARY
 * both use bytes plus size. Copy payloads needed after the callback returns.
 */
typedef struct {
    int32_t kind;
    const char *text;
    const char *mid;
    const uint8_t *bytes;
    size_t size;
} rcp2p_peer_event;

typedef void (RCP2P_CALL *rcp2p_peer_callback)(
    void *context,
    const rcp2p_peer_event *event);

typedef void (RCP2P_CALL *rcp2p_dispose)(void *context);

typedef struct {
    int32_t queued;
    size_t buffered;
} rcp2p_send_info;

typedef struct {
    int32_t available;
    int32_t open;
    int32_t blocked;
    size_t buffered;
    size_t available_bytes;
    size_t max_message;
    size_t low_threshold;
} rcp2p_channel_stats;

typedef struct {
    uint64_t sequence;
    uint64_t steady_ms;
    uint64_t peer_generation;
    uint64_t channel_generation;

    int32_t layer;
    int32_t channel;
    int32_t native_state;
    int32_t failure;
    const char *reason;

    int32_t pair_id;
    int32_t local_type;
    int32_t remote_type;
    uint64_t occurrences;
} rcp2p_diag_event;

typedef void (RCP2P_CALL *rcp2p_diag_visitor)(
    void *context,
    int32_t group,
    const rcp2p_diag_event *event);

typedef struct {
    uint64_t sequence;
    uint64_t stale;
    uint64_t failures;
    uint64_t generation;
    uint64_t totals[64];
} rcp2p_diag_counts;

/*
 * In production use 0 and configure credentials before gathering.
 * diagnostic_mode=1 explicitly permits unauthenticated diagnostic peer pairs.
 * Combining diagnostic_mode=1 with rcp2p_peer_enable_video_v1 is unsafe: the
 * MEDIA path is not SCRAM-bound. Prefer credentials for any video session.
 */
RCP2P_API rcp2p_peer *rcp2p_peer_create(int32_t diagnostic_mode);

RCP2P_API void rcp2p_peer_destroy(rcp2p_peer *peer);

#define RCP2P_VIDEO_TRACK_V1 1
/* Before peer_start on both roles, pass 1 to offer or accept a native video
 * track for MEDIA. Disabled by default. CONTROL stays on its data channel.
 * Video mode is confirmed inside SCRAM channel binding after both SDPs
 * advertise the track token; mixed-version peers stay on the MEDIA
 * DataChannel. When active the offerer sends one RTP packet per binary send
 * (12..1200 bytes, H.264 PT 96 or HEVC PT 98, SSRC 0x52435631). Packets
 * larger than 1200 bytes must be fragmented by the application (for example
 * FU-A). The receiving transport thread lends the decrypted packet to the
 * MEDIA binary callback until it returns. Track sends report immediate
 * acceptance with no SCTP bufferedAmount; pace to the single-packet MTU and
 * recover loss on CONTROL. bind_sender for MEDIA follows the same track path
 * once video is active. */
RCP2P_API void rcp2p_peer_enable_video_v1(rcp2p_peer *peer, int32_t enabled);

/* Query after authentication and before choosing the media packet format.
 * Returns 1 for negotiated RTP, 0 while pending or on a legacy session. */
RCP2P_API int32_t rcp2p_peer_video_active_v1(rcp2p_peer *peer);

/*
 * host != 0 uses a server verifier; zero uses the client password.
 * auth_state returns 0 pending, 1 verifying, 2 accepted or 3 rejected.
 */
RCP2P_API int32_t rcp2p_peer_auth(
    rcp2p_peer *peer,
    int32_t host,
    const char *credential);

RCP2P_API int32_t rcp2p_peer_auth_state(rcp2p_peer *peer, rcp2p_error *error);

RCP2P_API int32_t rcp2p_peer_reserve(
    rcp2p_peer *peer,
    uint16_t port,
    const char *bind_address,
    rcp2p_error *error);

RCP2P_API int32_t rcp2p_peer_start(
    rcp2p_peer *peer,
    const rcp2p_peer_config *config,
    rcp2p_error *error);

/*
 * Candidate arguments are (peer, SDP, mid, error). Result codes: 0 applied,
 * 1 not ready, 2 closed, 3 superseded, 4 invalid, 5 native failure. Keep a
 * not-ready candidate until remote signaling can be applied. For description,
 * pass SDP, the remote offer flag and whether to emit a local answer.
 */
RCP2P_API int32_t rcp2p_peer_candidate(
    rcp2p_peer *peer,
    const char *sdp,
    const char *mid,
    rcp2p_error *error);

RCP2P_API int32_t rcp2p_peer_description(
    rcp2p_peer *peer,
    const char *sdp,
    int32_t offer,
    int32_t answer,
    rcp2p_error *error);

RCP2P_API int32_t rcp2p_peer_emit_description(rcp2p_peer *peer, rcp2p_error *error);

/*
 * One callback per subscription type. Replace it or pass a null callback
 * to unsubscribe. Callbacks can run on SDK threads. Queue long-running work
 * and teardown on the owning thread. With a disposer, the SDK owns context
 * when subscribe is called, including failure paths. dispose runs after the
 * last in-flight callback.
 */
RCP2P_API int32_t rcp2p_peer_subscribe(
    rcp2p_peer *peer,
    int32_t type,
    rcp2p_peer_callback callback,
    void *context,
    rcp2p_dispose dispose);

/*
 * Set binary to send raw bytes; zero selects text. For a successful binary
 * send, send_info.queued distinguishes immediate (0) from queued (1).
 * threshold sets the buffered-low threshold in bytes; subscribe to WRITABLE
 * and inspect channel_stats when applying backpressure. On an active video
 * track, MEDIA binary sends use RTP and report disposition immediate with
 * buffered_amount 0; DataChannel WOULD_BLOCK semantics do not apply. Pace
 * MEDIA to at most one 12..1200 byte packet per send.
 */
RCP2P_API int32_t rcp2p_peer_send(
    rcp2p_peer *peer,
    int32_t channel,
    int32_t binary,
    const uint8_t *data,
    size_t size,
    rcp2p_send_info *out_info,
    rcp2p_error *error);

RCP2P_API int32_t rcp2p_peer_threshold(
    rcp2p_peer *peer,
    int32_t channel,
    size_t threshold_bytes,
    rcp2p_error *error);

RCP2P_API int32_t rcp2p_peer_channel_stats(
    rcp2p_peer *peer,
    int32_t channel,
    rcp2p_channel_stats *out_stats,
    rcp2p_error *error);

RCP2P_API int32_t rcp2p_peer_channel_open(
    rcp2p_peer *peer,
    int32_t channel,
    rcp2p_error *error);

RCP2P_API int32_t rcp2p_peer_channel_close(
    rcp2p_peer *peer,
    int32_t channel,
    rcp2p_error *error);

/*
 * The caller owns the returned sender, bound to one channel generation.
 * Destroy it and bind a new one when the channel or peer is replaced.
 */
RCP2P_API rcp2p_sender *rcp2p_peer_bind_sender(rcp2p_peer *peer, int32_t channel);

RCP2P_API int32_t rcp2p_sender_send(
    rcp2p_sender *sender,
    const uint8_t *data,
    size_t size);

RCP2P_API void rcp2p_sender_destroy(rcp2p_sender *sender);

/*
 * Connection states: 0 new, 1 gathering, 2 connecting, 3 connected,
 * 4 disconnected, 5 failed, 6 closed. Gathering states: 0 new,
 * 1 in progress, 2 complete.
 */
RCP2P_API int32_t rcp2p_peer_state(rcp2p_peer *peer);

/*
 * Stop application callers, retire and drain the old generation, and shut
 * down the peer before destroying its callback-owned application state.
 * diagnostics supplies a snapshot: group 0 first failure, 1 recent events,
 * 2 candidate events. Its event fields are borrowed for that visit.
 */
RCP2P_API void rcp2p_peer_close(rcp2p_peer *peer);
RCP2P_API int32_t rcp2p_peer_retire(rcp2p_peer *peer);
RCP2P_API int32_t rcp2p_peer_shutdown(rcp2p_peer *peer);

RCP2P_API int32_t rcp2p_peer_diagnostics(
    rcp2p_peer *peer,
    rcp2p_diag_counts *out_counts,
    rcp2p_diag_visitor visitor,
    void *context);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* RCP2P_PEER_H */
