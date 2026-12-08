#include <rcp2p/rcp2p.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static volatile sig_atomic_t stopping;

static void stop_service(int signal_number) {
    (void)signal_number;
    stopping = 1;
}

static int read_key(const char *path, uint8_t key[32]) {
    FILE *file = fopen(path, "rb");
    if (!file) {
        return 0;
    }
    size_t count = fread(key, 1, 32, file);
    int exact = count == 32 && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    return exact;
}

static int parse_port(const char *text, uint16_t *port) {
    char *end = NULL;
    errno = 0;
    unsigned long value = strtoul(text, &end, 10);
    if (errno || *text == '\0' || *end || !value || value > 65535) {
        return 0;
    }
    *port = (uint16_t)value;
    return 1;
}

static const char *path_name(rcp2p_session_t *session) {
    rcp2p_transport_stats_t stats = {0};
    stats.struct_size = sizeof(stats);
    if (rcp2p_session_get_stats(session, RCP2P_DATA, &stats) == RCP2P_OK) {
        if (stats.selected_path == RCP2P_PATH_DIRECT) {
            return "direct";
        }
        if (stats.selected_path == RCP2P_PATH_RELAY) {
            return "relay";
        }
    }
    return "unknown";
}

int main(int argc, char **argv) {
    rcp2p_options_t common = {0};
    uint8_t key[32] = {0};
    uint8_t payload[258] = {0};
    size_t length = 0;
    rcp2p_server_t *server = NULL;
    rcp2p_client_t *client = NULL;
    int result = RCP2P_INVALID;
    int success = 0;
    int shutting_down = 0;
    int echoed = 0;
    unsigned rounds = 1;
    int interactive =
        getenv("RCP2P_ECHO_INTERACTIVE") && strcmp(getenv("RCP2P_ECHO_INTERACTIVE"), "1") == 0;
    if (argc != 4 || !read_key(argv[2], key)) {
#ifdef MULTI_SERVER
        fputs("Usage: multi_echo_server SERVICE PRIVATE_KEY_FILE UDP_PORT\n", stderr);
#else
        fputs("Usage: multi_echo_client SERVICE PUBLIC_KEY_FILE UNIQUE_TEXT\n", stderr);
#endif
        return 2;
    }
    common.struct_size = sizeof(common);
    common.service_id = argv[1];
    common.pairing_secret = getenv("RCP2P_PAIRING_SECRET");
    common.credential = getenv("RCP2P_PASSWORD");
    common.bind_ipv4 = getenv("RCP2P_BIND_IPV4");
    common.stun_or_turn_uri = getenv("RCP2P_ICE_URI");
    if (!common.pairing_secret || !common.credential) {
        fputs("Set RCP2P_PAIRING_SECRET and RCP2P_PASSWORD.\n", stderr);
        return 2;
    }
#ifdef MULTI_SERVER
    rcp2p_multi_server_options_t config = {0};
    char verifier[1024] = {0};
    if (!parse_port(argv[3], &common.ice_udp_port) ||
        rcp2p_make_verifier(common.credential, verifier, sizeof(verifier)) != RCP2P_OK) {
        return 2;
    }
    common.credential = verifier;
    common.enable_upnp = getenv("RCP2P_UPNP") && strcmp(getenv("RCP2P_UPNP"), "1") == 0;
    config.struct_size = sizeof(config);
    config.endpoint = common;
    config.private_seed = key;
    config.mapped_public_ipv4 = getenv("RCP2P_MAPPED_PUBLIC_IPV4");
    if (getenv("RCP2P_MAPPED_PUBLIC_PORT") &&
        !parse_port(getenv("RCP2P_MAPPED_PUBLIC_PORT"), &config.mapped_public_port)) {
        return 2;
    }
    result = rcp2p_server_listen_multi(&config, &server);
    signal(SIGINT, stop_service);
    signal(SIGTERM, stop_service);
#else
    rcp2p_multi_client_options_t config = {0};
    length = strlen(argv[3]);
    if (!length || length > sizeof(payload) - 2) {
        return 2;
    }
    memcpy(payload + 1, argv[3], length);
    payload[length + 1] = 255;
    length += 2;
    if (getenv("RCP2P_ECHO_ROUNDS")) {
        char *end = NULL;
        unsigned long count = strtoul(getenv("RCP2P_ECHO_ROUNDS"), &end, 10);
        if (*end || !count || count > 1000000) {
            return 2;
        }
        rounds = (unsigned)count;
    }
    config.struct_size = sizeof(config);
    config.endpoint = common;
    config.public_key = key;
    result = rcp2p_client_connect_multi(&config, &client);
#endif
    time_t deadline = time(NULL) + 210;
    while (result == RCP2P_OK && (server || time(NULL) < deadline)) {
        rcp2p_event_t *event = NULL;
        rcp2p_event_view_t view = {0};
        view.struct_size = sizeof(view);
        if (server && stopping && !shutting_down) {
            rcp2p_server_close(server);
            shutting_down = 1;
        }
        result = server ? rcp2p_server_wait_event(server, 250, &event)
                        : rcp2p_client_wait_event(client, 250, &event);
        if (result == RCP2P_TIMEOUT) {
            result = RCP2P_OK;
            continue;
        }
        if (result != RCP2P_OK) {
            success = server && shutting_down && result == RCP2P_END;
            break;
        }
        result = rcp2p_event_read(event, &view);
        if (result == RCP2P_OK) {
            if (view.kind == RCP2P_READY) {
                puts("SDK_SERVER_READY");
            } else if (view.kind == RCP2P_ACCEPTED || view.kind == RCP2P_CONNECTED) {
                printf("selected_path=%s\n", path_name(view.session));
                uint16_t local_port = 0;
                uint16_t remote_port = 0;
                if (rcp2p_session_get_udp_ports(view.session, &local_port, &remote_port) ==
                    RCP2P_OK) {
                    printf("server_candidate_port=%u\n",
                           (unsigned)(server ? local_port : remote_port));
                }
                if (client) {
                    result =
                        rcp2p_session_send(view.session, RCP2P_DATA, RCP2P_BINARY, payload, length);
                }
            } else if (view.kind == RCP2P_MESSAGE && server) {
                int sent = rcp2p_session_send(view.session,
                                              view.channel_id,
                                              view.message_type,
                                              view.data,
                                              view.size);
                if (sent != RCP2P_OK) {
                    rcp2p_session_close(view.session);
                }
            } else if (view.kind == RCP2P_MESSAGE && client) {
                if (view.size != length || memcmp(view.data, payload, length) != 0) {
                    result = RCP2P_INVALID;
                } else {
                    ++echoed;
                    if (interactive) {
                        char line[32];
                        printf("echo_round=%d\n", echoed);
                        fflush(stdout);
                        success = !fgets(line, sizeof(line), stdin) || strcmp(line, "next\n") != 0;
                    } else {
                        success = echoed == (int)rounds;
                    }
                    if (!success) {
                        deadline = time(NULL) + 30;
                        result = rcp2p_session_send(view.session,
                                                    RCP2P_DATA,
                                                    RCP2P_BINARY,
                                                    payload,
                                                    length);
                    }
                }
            } else if (view.kind == RCP2P_CONNECT_FAILED || view.kind == RCP2P_CLOSED) {
                printf("terminal_reason=%d\n", view.reason);
                if (client) {
                    result = RCP2P_END;
                }
            }
        }
        rcp2p_event_release(event);
        fflush(stdout);
        if (success) {
            break;
        }
    }
    if (client) {
        printf("binary_echo=%s rounds=%d progress=%x\n",
               success ? "passed" : "failed",
               echoed,
               (unsigned)rcp2p_client_progress(client));
    }
    rcp2p_client_release(client);
    rcp2p_server_release(server);
    return success ? 0 : 1;
}
