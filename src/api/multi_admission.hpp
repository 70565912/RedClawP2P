#pragma once
#include "multi_discovery.hpp"
#include <array>
#include <string_view>

namespace sdk::admission {
using Key = std::array<uint8_t, 32>;
struct Secret {
    Key bytes{};
    ~Secret();
};
constexpr unsigned slot_count = 4;
constexpr size_t max_handshakes = 32;
constexpr uint64_t record_ttl = 300;

uint64_t now();
uint64_t revision();
std::string hex(std::span<const uint8_t> bytes);
bool parse_key(std::string_view text, Key &key);
Key public_key(const Key &private_key, bool signing);
void random_key(Key &out);
std::string sign(const Key &seed, std::string_view message);
bool verify(const Key &pub, std::string_view message, std::string_view signature);
std::string session_secret(const Key &secret, const Key &peer, const std::string &context);
/* HMAC-SHA256 hex over the J1 body, keyed by the discovery pairing secret. */
std::string join_mac(std::string_view pairing_secret, std::string_view body);
bool verify_join_mac(
    std::string_view pairing_secret,
    std::string_view body,
    std::string_view mac_hex);

struct Directory {
    std::string scope;
    std::string pairing;
    Directory(const Endpoint &endpoint, const Key &trusted_key);
    ~Directory();
    svc::DhtRendezvousConfig config(const std::string &suffix) const;
};
struct Publication {
    std::unique_ptr<svc::DhtRendezvousClient> writer;
    svc::DhtSignalSnapshot snapshot;
    std::string suffix;
    bool published = false;
    Publication(svc::IDhtRendezvousStore &lane,
                std::string destination,
                bool host,
                const std::string &instance,
                std::string payload);
    void advance(const Directory &directory);
};
std::string read(svc::DhtRendezvousClient &reader,
                 const Directory &directory,
                 const std::string &suffix,
                 bool from_host,
                 uint64_t &seen);
std::vector<std::string> fields(const std::string &packet);
bool fresh(const std::string &expiry);
int join(Endpoint &endpoint, const Key &trusted_key);
} // namespace sdk::admission
