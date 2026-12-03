#ifndef RCP2P_H
#define RCP2P_H
#include <stdint.h>
#include <stddef.h>
#ifdef _WIN32
# ifdef RCP2P_BUILD
#  define RCP2P_API __declspec(dllexport)
# else
#  define RCP2P_API __declspec(dllimport)
# endif
# define RCP2P_CALL __cdecl
#else
# define RCP2P_API __attribute__((visibility("default")))
# define RCP2P_CALL
#endif
#ifdef __cplusplus
extern "C" {
#endif
/**
 * @file rcp2p.h
 * Authenticated, message-oriented endpoints for Windows x64 (ABI 1).
 * One endpoint owns one connection. Use a fresh endpoint for the next peer.
 * A C caller includes this header and links RedClawP2P::p2p. Foreign-language
 * bindings use the C calling convention and native alignment shown below.
 *
 * Workflow: zero the options and set struct_size = sizeof(options). Start a
 * server with its verifier, or a client with its password. Poll the matching
 * wait_event function from a single consumer. Read each event into a sized
 * view and release it exactly once, including on error. Use an ACCEPTED or
 * CONNECTED session to send. The installed examples/echo.c demonstrates both
 * roles and an application acknowledgement using the same service ID.
 */
typedef struct rcp2p_server rcp2p_server_t;
typedef struct rcp2p_client rcp2p_client_t;
typedef struct rcp2p_event rcp2p_event_t;
typedef struct rcp2p_session rcp2p_session_t;
typedef int32_t rcp2p_result_t;
enum { RCP2P_OK, RCP2P_TIMEOUT, RCP2P_END, RCP2P_INVALID, RCP2P_INTERNAL,
       RCP2P_NETWORK, RCP2P_AUTH, RCP2P_WOULD_BLOCK, RCP2P_LIMIT, RCP2P_INCOMPATIBLE,
       RCP2P_DHT_STARTUP };
/* Monotonic milestones for this endpoint. No peer addresses or credentials are exposed. */
enum { RCP2P_UDP_READY=1u, RCP2P_DHT_PUBLISHED=2u, RCP2P_PEER_OBSERVED=4u,
       RCP2P_ICE_STARTED=8u, RCP2P_REMOTE_SDP=16u, RCP2P_REMOTE_CANDIDATE=32u,
       RCP2P_DATA_OPEN=64u, RCP2P_DHT_ROUTED=128u, RCP2P_DHT_LOOKUP_RESPONSE=256u };
enum { RCP2P_READY=1, RCP2P_ACCEPTED, RCP2P_CONNECTED, RCP2P_MESSAGE,
       RCP2P_WRITABLE, RCP2P_CLOSED, RCP2P_CONNECT_FAILED };
enum { RCP2P_DATA=1, RCP2P_BINARY=1 };
enum { RCP2P_PATH_UNKNOWN, RCP2P_PATH_DIRECT, RCP2P_PATH_RELAY };
typedef struct rcp2p_transport_stats {
    uint32_t struct_size, selected_path;
    uint64_t buffered_bytes;
} rcp2p_transport_stats_t;
/* Both roles must use matching service_id (1..128 UTF-8 bytes) and
 * pairing_secret (1..1024 bytes). credential is the verifier on the server
 * and its corresponding password on the client (nonempty, at most 4096 bytes).
 * Use independent discovery and login secrets. Null optional address/URI
 * fields select the defaults. bind_ipv4 selects a local interface. A fixed
 * ice_udp_port permits manual forwarding of that UDP port or opt-in UPnP.
 * connect_timeout_ms is a handshake deadline, independent of each event wait.
 */
/* Zero initialize, then set struct_size. All strings are copied UTF-8. */
typedef struct rcp2p_options {
    uint32_t struct_size;
    const char *service_id;
    const char *pairing_secret;
    const char *credential; /* server verifier or client password */
    const char *stun_or_turn_uri;
    const char *bind_ipv4;
    uint16_t ice_udp_port; /* 0 selects an ephemeral port */
    uint16_t enable_upnp; /* requires explicit port */
    uint32_t connect_timeout_ms; /* 0 selects 180000; server begins timeout at peer negotiation */
} rcp2p_options_t;
typedef struct rcp2p_event_view {
    uint32_t struct_size, kind;
    int32_t reason;
    rcp2p_session_t *session; /* borrowed from event */
    uint32_t channel_id, message_type;
    const uint8_t *data; /* borrowed until event release */
    size_t size;
} rcp2p_event_view_t;
/* ABI generation, currently 1; the SDK release version is tracked separately. */
RCP2P_API uint32_t RCP2P_CALL rcp2p_abi_version(void);
/* Provision the server once. Supply a writable buffer including space for
 * the trailing NUL (the C example uses 1024 bytes). LIMIT means it was too
 * small. Store the verifier privately and pass it to server_listen. */
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_make_verifier(const char *password, char *out, size_t capacity);
/* Start an asynchronous worker and return an owned handle on OK. READY on the
 * server means local DHT listening has started. ACCEPTED on the server or
 * CONNECTED on the client signals an authenticated open application channel. */
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_server_listen(const rcp2p_options_t *, rcp2p_server_t **);
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_client_connect(const rcp2p_options_t *, rcp2p_client_t **);
/* Snapshot of the RCP2P_* progress bitmask. Test bits independently. */
RCP2P_API uint32_t RCP2P_CALL rcp2p_server_progress(const rcp2p_server_t *);
RCP2P_API uint32_t RCP2P_CALL rcp2p_client_progress(const rcp2p_client_t *);
/* OK transfers one event to the caller. TIMEOUT means no event in this
 * interval (0 polls). After CLOSED or CONNECT_FAILED, another wait returns END.
 * Read view.reason on terminal events. Release MESSAGE events promptly: the
 * receive budget includes messages still held by callers. The session and
 * data in a view remain borrowed until event_release. Copy data if needed
 * later, or retain the session before releasing the event. */
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_server_wait_event(rcp2p_server_t *, uint32_t, rcp2p_event_t **);
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_client_wait_event(rcp2p_client_t *, uint32_t, rcp2p_event_t **);
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_event_read(const rcp2p_event_t *, rcp2p_event_view_t *);
RCP2P_API void RCP2P_CALL rcp2p_event_release(rcp2p_event_t *);
/* Use RCP2P_DATA, RCP2P_BINARY, and 1..65536 bytes; embedded zeros are valid.
 * OK means local transport acceptance. If the application needs delivery
 * confirmation, have the peer acknowledge the message. On WOULD_BLOCK, keep
 * the payload and retry on WRITABLE. Sending is serialized inside the SDK. */
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_session_send(rcp2p_session_t *, uint32_t channel_id, uint32_t message_type, const void *, size_t);
/* Initialize out.struct_size. Read selected_path and buffered_bytes on OK.
 * selected_path may be UNKNOWN when the transport cannot identify a pair. */
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_session_get_stats(rcp2p_session_t *, uint32_t channel_id, rcp2p_transport_stats_t *);
/* Each retained reference requires one session_release. Closing ends the
 * connection; releasing drops ownership. To tear down an endpoint, call
 * close, stop/join application callers including its event consumer, then
 * release the endpoint. Its release joins the SDK worker. */
RCP2P_API void RCP2P_CALL rcp2p_session_retain(rcp2p_session_t *);
RCP2P_API void RCP2P_CALL rcp2p_session_release(rcp2p_session_t *);
RCP2P_API void RCP2P_CALL rcp2p_session_close(rcp2p_session_t *);
RCP2P_API void RCP2P_CALL rcp2p_server_close(rcp2p_server_t *);
RCP2P_API void RCP2P_CALL rcp2p_server_release(rcp2p_server_t *);
RCP2P_API void RCP2P_CALL rcp2p_client_close(rcp2p_client_t *);
RCP2P_API void RCP2P_CALL rcp2p_client_release(rcp2p_client_t *);
#ifdef __cplusplus
}
#endif
#endif
