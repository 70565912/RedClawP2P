#include <rcp2p/rcp2p.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int main(int argc, char **argv) {
    static const uint8_t binary[] = {0, 72, 0, 105, 255, 3};
    static const uint8_t receipt[] = {0, 65, 67, 75, 255};
    rcp2p_options_t options = {0};
    rcp2p_server_t *server = NULL;
    rcp2p_client_t *client = NULL;
    char verifier[1024] = {0};
    int received = 0, confirmed = 0, success = 0, status;
    if (argc != 2 || !getenv("RCP2P_PASSWORD") || !getenv("RCP2P_PAIRING_SECRET")) {
        fputs("Usage: echo_server|echo_client SERVICE_ID (set RCP2P_PASSWORD and RCP2P_PAIRING_SECRET)\n", stderr);
        return 2;
    }
    options.struct_size = sizeof(options);
    options.service_id = argv[1];
    options.pairing_secret = getenv("RCP2P_PAIRING_SECRET");
    options.credential = getenv("RCP2P_PASSWORD");
    options.stun_or_turn_uri = getenv("RCP2P_ICE_URI");
    if (getenv("RCP2P_TIMEOUT_SECONDS")) {
        char *end = NULL;
        long seconds = strtol(getenv("RCP2P_TIMEOUT_SECONDS"), &end, 10);
        if (!end || *end || seconds < 1 || seconds > 1800) return 2;
        options.connect_timeout_ms = (uint32_t)seconds * 1000;
    }
    options.bind_ipv4 = getenv("RCP2P_BIND_IPV4");
    if (getenv("RCP2P_ICE_PORT")) {
        char *end = NULL;
        long port = strtol(getenv("RCP2P_ICE_PORT"), &end, 10);
        if (!end || *end || port < 1 || port > 65535) return 2;
        options.ice_udp_port = (uint16_t)port;
    }
    if (getenv("RCP2P_UPNP") && strcmp(getenv("RCP2P_UPNP"), "1") == 0)
        options.enable_upnp = 1;
#ifdef ECHO_SERVER
    if (rcp2p_make_verifier(options.credential, verifier, sizeof(verifier)) != RCP2P_OK) return 2;
    options.credential = verifier;
    status = rcp2p_server_listen(&options, &server);
#else
    status = rcp2p_client_connect(&options, &client);
#endif
    if (status != RCP2P_OK) {
        fprintf(stderr, "endpoint_start reason=%d\n", status);
        return 2;
    }
    time_t end_time = time(NULL) + (options.connect_timeout_ms ? options.connect_timeout_ms / 1000 : 180) + 30;
    while (time(NULL) < end_time && !success) {
        rcp2p_event_t *event = NULL;
        rcp2p_event_view_t view = {0};
        view.struct_size = sizeof(view);
        status = server ? rcp2p_server_wait_event(server, 1000, &event) : rcp2p_client_wait_event(client, 1000, &event);
        if (status == RCP2P_TIMEOUT) continue;
        if (status != RCP2P_OK) break;
        if (rcp2p_event_read(event, &view) != RCP2P_OK) { rcp2p_event_release(event); break; }
        if (view.kind == RCP2P_READY) {
            puts("SDK_SERVER_READY");
            fflush(stdout);
        }
        if (view.kind == RCP2P_CONNECTED || view.kind == RCP2P_ACCEPTED) {
            rcp2p_transport_stats_t stats = {0};
            stats.struct_size = sizeof(stats);
            if (rcp2p_session_get_stats(view.session, RCP2P_DATA, &stats) == RCP2P_OK)
                printf("selected_path=%s\n", stats.selected_path == RCP2P_PATH_RELAY ? "relay" :
                    (stats.selected_path == RCP2P_PATH_DIRECT ? "direct" : "unknown"));
        }
        if (view.kind == RCP2P_CONNECTED) {
            status = rcp2p_session_send(view.session, RCP2P_DATA, RCP2P_BINARY, binary, sizeof(binary));
        } else if (view.kind == RCP2P_MESSAGE) {
            if (view.size == sizeof(binary) && !memcmp(view.data, binary, sizeof(binary)) && !received) {
                received = 1;
                status = rcp2p_session_send(view.session, RCP2P_DATA, RCP2P_BINARY,
                    server ? binary : receipt, server ? sizeof(binary) : sizeof(receipt));
            } else if (view.size == sizeof(receipt) && !memcmp(view.data, receipt, sizeof(receipt)) && received) {
                if (server) {
                    status = rcp2p_session_send(view.session, RCP2P_DATA, RCP2P_BINARY, receipt, sizeof(receipt));
                    confirmed = status == RCP2P_OK;
                }
                else success = 1;
            } else status = RCP2P_INVALID;
        } else if (view.kind == RCP2P_CLOSED && server && confirmed) {
            success = 1;
        } else if (view.kind == RCP2P_CONNECT_FAILED || view.kind == RCP2P_CLOSED) {
            fprintf(stderr, "closed reason=%d\n", view.reason);
            status = RCP2P_END;
        }
        rcp2p_event_release(event);
        if (status != RCP2P_OK) break;
    }
    printf("progress=0x%02x\n", (unsigned)(server ? rcp2p_server_progress(server) : rcp2p_client_progress(client)));
    rcp2p_server_release(server);
    rcp2p_client_release(client);
    puts(success ? "binary_echo=passed" : "binary_echo=failed");
    return success ? 0 : 1;
}
