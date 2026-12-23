#include "multi_admission.hpp"
#include "redclaw/net/net_module.h"
#include "redclaw/security/connection_auth.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
using namespace redclaw::net;
using namespace redclaw::security;
namespace protocol = redclaw::protocol;

void require(bool condition, const char *detail) {
    if (!condition) {
        throw std::runtime_error(detail);
    }
}

std::array<std::uint8_t, 12> rtp_header(std::uint8_t pt, std::uint32_t ssrc) {
    std::array<std::uint8_t, 12> packet{};
    packet[0] = 0x80;
    packet[1] = pt;
    packet[8] = static_cast<std::uint8_t>((ssrc >> 24) & 0xff);
    packet[9] = static_cast<std::uint8_t>((ssrc >> 16) & 0xff);
    packet[10] = static_cast<std::uint8_t>((ssrc >> 8) & 0xff);
    packet[11] = static_cast<std::uint8_t>(ssrc & 0xff);
    return packet;
}

void test_sdp_and_rtp() {
    const char *crlf =
        "v=0\r\n"
        "a=fingerprint:sha-256 AA:BB\r\n"
        "a=x-rcv:1s\r\n"
        "a=mid:v\r\n"
        "a=rtpmap:96 H264/90000\r\n"
        "a=rtpmap:98 H265/90000\r\n"
        "m=video 9 UDP/TLS/RTP/SAVPF 96 98\r\n";
    const char *lf =
        "v=0\n"
        "a=fingerprint:sha-256 AA:BB\n"
        "a=x-rcv:1r\n"
        "a=mid:v\n"
        "a=rtpmap:96 H264/90000\n"
        "a=rtpmap:98 H265/90000\n"
        "m=video 9 UDP/TLS/RTP/SAVPF 96 98\n";
    require(sdp_advertises_video_track_v1(crlf, true), "crlf offer video");
    require(sdp_advertises_video_track_v1(lf, false), "lf answer video");
    require(!sdp_advertises_video_track_v1(crlf, false), "token role mismatch");
    require(sdp_has_attribute_line(lf, "mid:v"), "lf mid");
    require(!sdp_has_attribute_line(lf, "mid:audio"), "missing mid");

    auto good = rtp_header(96, kVideoTrackSsrc);
    auto bad_pt = rtp_header(97, kVideoTrackSsrc);
    auto bad_ssrc = rtp_header(98, 0x11111111);
    require(video_rtp_header_valid_tx(good), "tx good");
    require(!video_rtp_header_valid_tx(bad_pt), "tx bad pt");
    require(video_rtp_header_valid_rx(good), "rx good");
    require(!video_rtp_header_valid_rx(bad_ssrc), "rx bad ssrc");
    require(!video_rtp_header_valid_tx({}), "tx empty");
}

bool drive_auth(ConnectionAuthenticator &host,
                ConnectionAuthenticator &client,
                std::uint64_t &now,
                std::string_view host_video,
                std::string_view client_video) {
    // open() returns messages that peer intends to send.
    auto to_client = host.open("fp-host", "fp-client", now, host_video);
    auto to_host = client.open("fp-client", "fp-host", now, client_video);
    if (to_client.empty() || to_host.empty()) {
        return false;
    }
    for (int round = 0; round < 24; ++round) {
        if (host.state() == ConnectionAuthState::kAccepted
            && client.state() == ConnectionAuthState::kAccepted) {
            return true;
        }
        if (host.state() == ConnectionAuthState::kRejected
            || client.state() == ConnectionAuthState::kRejected) {
            return false;
        }
        std::vector<protocol::StreamControlMessageV1> next_to_host;
        std::vector<protocol::StreamControlMessageV1> next_to_client;
        for (const auto &message : to_client) {
            auto reply = client.receive(message, now);
            next_to_host.insert(next_to_host.end(), reply.begin(), reply.end());
        }
        for (const auto &message : to_host) {
            auto reply = host.receive(message, now);
            next_to_client.insert(next_to_client.end(), reply.begin(), reply.end());
        }
        to_host = std::move(next_to_host);
        to_client = std::move(next_to_client);
        now += 10;
        if (to_host.empty() && to_client.empty()) {
            break;
        }
    }
    return host.state() == ConnectionAuthState::kAccepted
        && client.state() == ConnectionAuthState::kAccepted;
}

void test_scram_video_binding() {
    std::string verifier;
    require(make_connection_verifier("audit-password", &verifier), "verifier");
    std::uint64_t now = 1'000'000;

    ConnectionAuthenticator host({true, verifier});
    ConnectionAuthenticator client({false, "audit-password"});
    require(drive_auth(host, client, now, kVideoTrackBindingMode, kVideoTrackBindingMode),
            "matching video binding");
    require(host.video_mode() == kVideoTrackBindingMode, "host video mode");

    ConnectionAuthenticator host_mismatch({true, verifier});
    ConnectionAuthenticator client_mismatch({false, "audit-password"});
    require(!drive_auth(
                host_mismatch, client_mismatch, now, kVideoTrackBindingMode, {}),
            "video binding mismatch rejected");
}

void test_join_mac() {
    const auto body = "J1|epoch|abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789|123";
    const auto mac = sdk::admission::join_mac("pairing-secret", body);
    require(!mac.empty() && mac.size() == 64, "mac length");
    require(sdk::admission::verify_join_mac("pairing-secret", body, mac), "verify ok");
    require(!sdk::admission::verify_join_mac("other-secret", body, mac), "wrong key");
    require(!sdk::admission::verify_join_mac("pairing-secret", body, std::string(64, '0')), "wrong mac");
}

void test_peer_video_path() {
    std::string verifier;
    require(make_connection_verifier("peer-video", &verifier), "peer verifier");

    IceConnectivityWrapper offer;
    IceConnectivityWrapper answer;
    require(offer.requireConnectionAuthentication({true, verifier}), "offer auth");
    require(answer.requireConnectionAuthentication({false, "peer-video"}), "answer auth");

    std::string offer_sdp;
    std::string answer_sdp;
    std::mutex mutex;
    std::condition_variable cv;
    bool offer_ready = false;
    bool answer_ready = false;
    bool media_closed = false;
    bool answer_has_remote = false;
    bool offer_has_remote = false;
    std::vector<std::pair<std::string, std::string>> offer_pending;
    std::vector<std::pair<std::string, std::string>> answer_pending;

    auto flush = [](IceConnectivityWrapper &peer,
                    std::vector<std::pair<std::string, std::string>> &pending) {
        for (const auto &item : pending) {
            peer.applyRemoteCandidate(item.first, item.second);
        }
        pending.clear();
    };

    offer.onLocalDescription([&](const std::string &sdp, bool is_offer) {
        std::lock_guard lock(mutex);
        if (is_offer) {
            offer_sdp = sdp;
            offer_ready = true;
            cv.notify_all();
        }
    });
    answer.onLocalDescription([&](const std::string &sdp, bool is_offer) {
        std::lock_guard lock(mutex);
        if (!is_offer) {
            answer_sdp = sdp;
            answer_ready = true;
            cv.notify_all();
        }
    });
    offer.onLocalCandidate([&](const std::string &candidate, const std::string &mid) {
        std::lock_guard lock(mutex);
        if (answer_has_remote) {
            answer.applyRemoteCandidate(candidate, mid);
        } else {
            answer_pending.emplace_back(candidate, mid);
        }
    });
    answer.onLocalCandidate([&](const std::string &candidate, const std::string &mid) {
        std::lock_guard lock(mutex);
        if (offer_has_remote) {
            offer.applyRemoteCandidate(candidate, mid);
        } else {
            offer_pending.emplace_back(candidate, mid);
        }
    });
    offer.onDataChannelClosed([&](DataChannelKind kind) {
        if (kind == DataChannelKind::kMedia) {
            std::lock_guard lock(mutex);
            media_closed = true;
            cv.notify_all();
        }
    });

    IceGatheringConfig offer_cfg;
    offer_cfg.initiate_offer = true;
    offer_cfg.video_track = true;
    offer_cfg.ice_servers = {};
    offer_cfg.data_channels = {DataChannelKind::kMedia, DataChannelKind::kControl};
    IceGatheringConfig answer_cfg = offer_cfg;
    answer_cfg.initiate_offer = false;

    std::string gather_error;
    require(offer.startGathering(offer_cfg, &gather_error), "offer gather");
    require(answer.startGathering(answer_cfg, &gather_error), "answer gather");

    {
        std::unique_lock lock(mutex);
        require(cv.wait_for(lock, std::chrono::seconds(10), [&] { return offer_ready; }),
                "offer sdp");
    }
    require(sdp_advertises_video_track_v1(offer_sdp, true), "offer advertises video");
    require(answer.applyRemoteDescription(offer_sdp, true, &gather_error), "set offer");
    {
        std::lock_guard lock(mutex);
        answer_has_remote = true;
        flush(answer, answer_pending);
    }
    {
        std::unique_lock lock(mutex);
        require(cv.wait_for(lock, std::chrono::seconds(10), [&] { return answer_ready; }),
                "answer sdp");
    }
    require(sdp_advertises_video_track_v1(answer_sdp, false), "answer advertises video");
    require(offer.applyRemoteDescription(answer_sdp, false, &gather_error), "set answer");
    {
        std::lock_guard lock(mutex);
        offer_has_remote = true;
        flush(offer, offer_pending);
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
    while (std::chrono::steady_clock::now() < deadline) {
        if (offer.authenticationState() == ConnectionAuthState::kAccepted
            && answer.authenticationState() == ConnectionAuthState::kAccepted
            && offer.videoTrackActive() && answer.videoTrackActive()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (!offer.videoTrackActive() || !answer.videoTrackActive()) {
        std::fprintf(stderr,
                     "offer_auth=%d answer_auth=%d offer_video=%d answer_video=%d "
                     "offer_state=%d answer_state=%d\n",
                     static_cast<int>(offer.authenticationState()),
                     static_cast<int>(answer.authenticationState()),
                     offer.videoTrackActive() ? 1 : 0,
                     answer.videoTrackActive() ? 1 : 0,
                     static_cast<int>(offer.connection_state()),
                     static_cast<int>(answer.connection_state()));
    }
    require(offer.videoTrackActive() && answer.videoTrackActive(), "video active after auth");

    auto packet = rtp_header(96, kVideoTrackSsrc);
    std::vector<std::uint8_t> payload(packet.begin(), packet.end());
    payload.resize(64, 0xab);
    DataChannelSendOutcome outcome{};
    std::string error;
    require(offer.sendDataChannelBinaryMessage(
                DataChannelKind::kMedia, payload, &error, &outcome),
            "track send");
    require(outcome.disposition == DataChannelSendDisposition::kImmediate, "send disposition");

    auto sender = offer.bindDataChannelBinarySender(DataChannelKind::kMedia);
    require(static_cast<bool>(sender), "bind media sender");
    require(sender(payload), "bound sender track path");

    auto bad = payload;
    bad[1] = 97;
    require(!offer.sendDataChannelBinaryMessage(DataChannelKind::kMedia, bad, &error, &outcome),
            "reject bad pt");

    require(offer.closeDataChannel(DataChannelKind::kMedia), "close media dc");
    {
        std::unique_lock lock(mutex);
        cv.wait_for(lock, std::chrono::seconds(5), [&] { return media_closed; });
    }
    require(offer.authenticationState() == ConnectionAuthState::kAccepted,
            "auth survives media dc close");
    require(offer.videoTrackActive(), "video remains active");

    offer.close();
    answer.close();
}
} // namespace

int main() {
    try {
        test_sdp_and_rtp();
        test_join_mac();
        test_scram_video_binding();
        test_peer_video_path();
        std::puts("audit_regression=passed");
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "audit_regression=failed stage=%s\n", error.what());
        return 1;
    }
}
