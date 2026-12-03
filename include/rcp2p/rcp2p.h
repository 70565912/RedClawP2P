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
RCP2P_API uint32_t RCP2P_CALL rcp2p_abi_version(void);
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_make_verifier(const char *password, char *out, size_t capacity);
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_server_listen(const rcp2p_options_t *, rcp2p_server_t **);
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_client_connect(const rcp2p_options_t *, rcp2p_client_t **);
RCP2P_API uint32_t RCP2P_CALL rcp2p_server_progress(const rcp2p_server_t *);
RCP2P_API uint32_t RCP2P_CALL rcp2p_client_progress(const rcp2p_client_t *);
/* One event consumer per endpoint. Timeout is in milliseconds. */
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_server_wait_event(rcp2p_server_t *, uint32_t, rcp2p_event_t **);
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_client_wait_event(rcp2p_client_t *, uint32_t, rcp2p_event_t **);
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_event_read(const rcp2p_event_t *, rcp2p_event_view_t *);
RCP2P_API void RCP2P_CALL rcp2p_event_release(rcp2p_event_t *);
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_session_send(rcp2p_session_t *, uint32_t channel_id, uint32_t message_type, const void *, size_t);
RCP2P_API rcp2p_result_t RCP2P_CALL rcp2p_session_get_stats(rcp2p_session_t *, uint32_t channel_id, rcp2p_transport_stats_t *);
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
