/* Dual-process authenticated peer MEDIA echo over a TCP signaling pipe.
 * Usage:
 *   dual_peer_echo offer 127.0.0.1 17999
 *   dual_peer_echo answer 127.0.0.1 17999
 */
#include "redclaw/net/net_module.h"
#include "redclaw/security/connection_auth.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <condition_variable>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace redclaw::net;
using namespace redclaw::security;

namespace {
std::string encode_field(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        if (ch == '\n') {
            out += "\\n";
        } else if (ch == '\r') {
            out += "\\r";
        } else if (ch == '\\') {
            out += "\\\\";
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string decode_field(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            const char next = text[++i];
            if (next == 'n') {
                out.push_back('\n');
            } else if (next == 'r') {
                out.push_back('\r');
            } else {
                out.push_back(next);
            }
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

bool write_line(int fd, const std::string &line) {
    const auto payload = line + "\n";
    size_t off = 0;
    while (off < payload.size()) {
        const auto n = ::write(fd, payload.data() + off, payload.size() - off);
        if (n <= 0) {
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return true;
}

bool read_line(int fd, std::string &out) {
    out.clear();
    char ch = 0;
    while (true) {
        const auto n = ::read(fd, &ch, 1);
        if (n <= 0) {
            return false;
        }
        if (ch == '\n') {
            return true;
        }
        out.push_back(ch);
        if (out.size() > 1 << 20) {
            return false;
        }
    }
}

int listen_tcp(uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 || listen(fd, 1) != 0) {
        ::close(fd);
        return -1;
    }
    const int client = ::accept(fd, nullptr, nullptr);
    ::close(fd);
    return client;
}

int connect_tcp(const char *host, uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, host, &addr.sin_addr);
    for (int i = 0; i < 100; ++i) {
        if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0) {
            return fd;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    ::close(fd);
    return -1;
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 4) {
        std::fputs("usage: dual_peer_echo offer|answer HOST PORT\n", stderr);
        return 2;
    }
    const bool is_offer = std::strcmp(argv[1], "offer") == 0;
    const uint16_t port = static_cast<uint16_t>(std::atoi(argv[3]));
    const int fd = is_offer ? listen_tcp(port) : connect_tcp(argv[2], port);
    if (fd < 0) {
        std::fputs("signaling connect failed\n", stderr);
        return 1;
    }

    std::string verifier;
    if (!make_connection_verifier("dual-peer-password", &verifier)) {
        return 1;
    }
    IceConnectivityWrapper peer;
    if (!peer.requireConnectionAuthentication(
            {is_offer, is_offer ? verifier : std::string("dual-peer-password")})) {
        return 1;
    }

    std::mutex mutex;
    std::condition_variable cv;
    bool local_description_ready = false;
    bool remote_description_ready = false;
    bool got_payload = false;
    bool stop_reader = false;
    std::string local_sdp;
    std::vector<std::pair<std::string, std::string>> pending;
    std::vector<std::uint8_t> received;

    auto flush = [&] {
        for (const auto &item : pending) {
            peer.applyRemoteCandidate(item.first, item.second);
        }
        pending.clear();
    };

    peer.onLocalDescription([&](const std::string &sdp, bool offer_flag) {
        std::fprintf(stderr, "local-description offer=%d bytes=%zu\n", offer_flag ? 1 : 0, sdp.size());
        std::fflush(stderr);
        std::lock_guard lock(mutex);
        local_sdp = sdp;
        local_description_ready = true;
        cv.notify_all();
    });
    peer.onConnectionStateChanged([&](IceConnectionState state) {
        std::fprintf(stderr, "conn-state=%d\n", static_cast<int>(state));
        std::fflush(stderr);
    });
    peer.onLocalCandidate([&](const std::string &candidate, const std::string &mid) {
        write_line(fd, std::string("C|") + encode_field(mid) + "|" + encode_field(candidate));
    });
    peer.onDataChannelBinaryMessage([&](DataChannelKind kind, std::span<const std::uint8_t> bytes) {
        if (kind != DataChannelKind::kMedia) {
            return;
        }
        std::lock_guard lock(mutex);
        received.assign(bytes.begin(), bytes.end());
        got_payload = true;
        cv.notify_all();
    });

    IceGatheringConfig cfg;
    cfg.initiate_offer = is_offer;
    cfg.video_track = true;
    cfg.ice_servers = {};
    cfg.data_channels = {DataChannelKind::kMedia, DataChannelKind::kControl};
    std::fprintf(stderr, "role=%s starting gather\n", is_offer ? "offer" : "answer");
    std::fflush(stderr);
    if (!peer.startGathering(cfg)) {
        std::fputs("gather failed\n", stderr);
        return 1;
    }
    std::fprintf(stderr, "role=%s gather started state=%d\n",
                 is_offer ? "offer" : "answer",
                 static_cast<int>(peer.connection_state()));
    std::fflush(stderr);

    std::thread reader([&] {
        std::string line;
        while (!stop_reader && read_line(fd, line)) {
            if (line.rfind("D|", 0) == 0 && line.size() > 4) {
                const bool remote_offer = line[2] == '1';
                const auto sdp = decode_field(line.substr(4));
                peer.applyRemoteDescription(sdp, remote_offer);
                std::lock_guard lock(mutex);
                remote_description_ready = true;
                flush();
                cv.notify_all();
            } else if (line.rfind("C|", 0) == 0) {
                const auto mid_end = line.find('|', 2);
                if (mid_end == std::string::npos) {
                    continue;
                }
                const auto mid = decode_field(line.substr(2, mid_end - 2));
                const auto candidate = decode_field(line.substr(mid_end + 1));
                std::lock_guard lock(mutex);
                if (remote_description_ready) {
                    peer.applyRemoteCandidate(candidate, mid);
                } else {
                    pending.emplace_back(candidate, mid);
                }
            }
        }
    });

    if (is_offer) {
        std::unique_lock lock(mutex);
        if (!cv.wait_for(lock, std::chrono::seconds(15), [&] { return local_description_ready; })) {
            std::fputs("offer local sdp timeout\n", stderr);
            return 1;
        }
        const auto sdp = local_sdp;
        lock.unlock();
        write_line(fd, std::string("D|1|") + encode_field(sdp));
    } else {
        std::unique_lock lock(mutex);
        if (!cv.wait_for(lock, std::chrono::seconds(20), [&] {
                return remote_description_ready && local_description_ready;
            })) {
            std::fputs("answer sdp exchange timeout\n", stderr);
            return 1;
        }
        const auto sdp = local_sdp;
        lock.unlock();
        write_line(fd, std::string("D|0|") + encode_field(sdp));
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (std::chrono::steady_clock::now() < deadline) {
        if (peer.authenticationState() == ConnectionAuthState::kAccepted && peer.videoTrackActive()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (!peer.videoTrackActive()) {
        std::fprintf(stderr,
                     "auth/video failed conn=%d auth=%d\n",
                     static_cast<int>(peer.connection_state()),
                     static_cast<int>(peer.authenticationState()));
        stop_reader = true;
        ::shutdown(fd, SHUT_RDWR);
        reader.join();
        ::close(fd);
        return 1;
    }

    std::array<std::uint8_t, 64> packet{};
    packet[0] = 0x80;
    packet[1] = 96;
    packet[8] = 0x52;
    packet[9] = 0x43;
    packet[10] = 0x56;
    packet[11] = 0x31;
    packet[12] = 0xA5;

    int result = 0;
    if (is_offer) {
        auto sender = peer.bindDataChannelBinarySender(DataChannelKind::kMedia);
        if (!sender || !sender(packet)) {
            std::fputs("bind/send failed\n", stderr);
            result = 1;
        } else {
            std::puts("dual_peer_echo=passed role=offer video=1 bind_sender=1");
        }
        // Give the answerer time to receive before tearing down.
        std::this_thread::sleep_for(std::chrono::seconds(2));
    } else {
        std::unique_lock lock(mutex);
        if (!cv.wait_for(lock, std::chrono::seconds(15), [&] { return got_payload; })) {
            std::fputs("answer did not receive media\n", stderr);
            result = 1;
        } else if (received.size() < 12 || received[1] != 96) {
            std::fputs("bad media packet\n", stderr);
            result = 1;
        } else {
            std::puts("dual_peer_echo=passed role=answer video=1 media_rx=1");
        }
    }

    stop_reader = true;
    peer.close();
    ::shutdown(fd, SHUT_RDWR);
    if (reader.joinable()) {
        reader.join();
    }
    ::close(fd);
    return result;
}
