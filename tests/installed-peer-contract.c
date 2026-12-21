#include <rcp2p/discovery.h>
#include <stdio.h>
#include <string.h>

static void RCP2P_CALL observe(void *ctx, const rcp2p_peer_event *event) {
    (void)ctx;
    (void)event;
}
static void RCP2P_CALL release_subscription(void *ctx) {
    ++*(int *)ctx;
}
int main(void) {
    int disposed = 0;
    rcp2p_peer_config config = {0};
    rcp2p_error error = {{0}};
    rcp2p_peer *peer = rcp2p_peer_create(0);
    if (!peer) return 1;
    if (rcp2p_abi_version() != 1 || RCP2P_VIDEO_TRACK_V1 != 1) return 6;
    if (rcp2p_peer_video_active_v1(peer)) return 7;
    rcp2p_peer_enable_video_v1(peer, 1);
    if (rcp2p_peer_video_active_v1(peer)) return 8;
    config.struct_size = sizeof(config);
    if (rcp2p_peer_start(peer, &config, &error) ||
        strcmp(error.detail, "connection_credentials_unavailable") != 0) return 2;
    if (!rcp2p_peer_subscribe(peer, RCP2P_PEER_BINARY, observe, &disposed, release_subscription)) return 3;
    if (!rcp2p_peer_subscribe(peer, RCP2P_PEER_BINARY, NULL, NULL, NULL) || disposed != 1) return 4;
    if (!rcp2p_peer_retire(peer) || !rcp2p_peer_shutdown(peer)) return 5;
    rcp2p_peer_destroy(peer);
    puts("C ABI 1: video opt-in, authentication gate, subscription release and peer drain passed");
    return 0;
}
