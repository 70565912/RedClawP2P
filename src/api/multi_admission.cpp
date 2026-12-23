#include "multi_admission.hpp"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <charconv>
#include <ctime>
#include <stdexcept>

namespace sdk::admission {
namespace {
using Pkey = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using Digest = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;
using Derive = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;

Pkey private_key(const Key &key, int algorithm) {
    return {EVP_PKEY_new_raw_private_key(algorithm, nullptr, key.data(), key.size()),
            EVP_PKEY_free};
}

int nibble(char value) {
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    return -1;
}

bool decode(std::string_view value, std::span<uint8_t> out) {
    if (value.size() != out.size() * 2) {
        return false;
    }
    for (size_t index = 0; index < out.size(); ++index) {
        const int high = nibble(value[index * 2]);
        const int low = nibble(value[index * 2 + 1]);
        if (high < 0 || low < 0) {
            return false;
        }
        out[index] = static_cast<uint8_t>((high << 4) | low);
    }
    return true;
}
} // namespace

Secret::~Secret() {
    OPENSSL_cleanse(bytes.data(), bytes.size());
}

uint64_t now() {
    return static_cast<uint64_t>(std::time(nullptr));
}

uint64_t revision() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string hex(std::span<const uint8_t> bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result(bytes.size() * 2, '0');
    for (size_t index = 0; index < bytes.size(); ++index) {
        result[index * 2] = digits[bytes[index] >> 4];
        result[index * 2 + 1] = digits[bytes[index] & 15];
    }
    return result;
}

bool parse_key(std::string_view text, Key &key) {
    return decode(text, key);
}

Key public_key(const Key &secret, bool signing) {
    auto key = private_key(secret, signing ? EVP_PKEY_ED25519 : EVP_PKEY_X25519);
    Key result{};
    size_t size = result.size();
    if (!key || EVP_PKEY_get_raw_public_key(key.get(), result.data(), &size) != 1) {
        throw std::runtime_error("service key derivation failed");
    }
    return result;
}

void random_key(Key &out) {
    if (RAND_priv_bytes(out.data(), static_cast<int>(out.size())) != 1) {
        throw std::runtime_error("random key generation failed");
    }
}

std::string sign(const Key &seed, std::string_view message) {
    auto key = private_key(seed, EVP_PKEY_ED25519);
    Digest ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    std::array<uint8_t, 64> signature{};
    size_t size = signature.size();
    if (!ctx || !key || EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, key.get()) != 1 ||
        EVP_DigestSign(ctx.get(),
                       signature.data(),
                       &size,
                       reinterpret_cast<const uint8_t *>(message.data()),
                       message.size()) != 1) {
        throw std::runtime_error("service signature failed");
    }
    return hex(signature);
}

bool verify(const Key &pub, std::string_view message, std::string_view signature) {
    std::array<uint8_t, 64> raw{};
    if (!decode(signature, raw)) {
        return false;
    }
    Pkey key(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, pub.data(), pub.size()),
             EVP_PKEY_free);
    Digest ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    return ctx && key &&
           EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, key.get()) == 1 &&
           EVP_DigestVerify(ctx.get(),
                            raw.data(),
                            raw.size(),
                            reinterpret_cast<const uint8_t *>(message.data()),
                            message.size()) == 1;
}

std::string join_mac(std::string_view pairing_secret, std::string_view body) {
    std::array<uint8_t, 32> digest{};
    unsigned length = 0;
    if (pairing_secret.empty() || body.empty() ||
        !HMAC(EVP_sha256(),
              pairing_secret.data(),
              static_cast<int>(pairing_secret.size()),
              reinterpret_cast<const unsigned char *>(body.data()),
              body.size(),
              digest.data(),
              &length) ||
        length != digest.size()) {
        return {};
    }
    return hex(digest);
}

bool verify_join_mac(
    std::string_view pairing_secret,
    std::string_view body,
    std::string_view mac_hex) {
    const auto expected = join_mac(pairing_secret, body);
    return !expected.empty() && expected.size() == mac_hex.size() &&
           CRYPTO_memcmp(expected.data(), mac_hex.data(), expected.size()) == 0;
}

std::string session_secret(const Key &secret, const Key &peer, const std::string &context) {
    auto key = private_key(secret, EVP_PKEY_X25519);
    Pkey remote(EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, peer.data(), peer.size()),
                EVP_PKEY_free);
    Derive ctx(key ? EVP_PKEY_CTX_new(key.get(), nullptr) : nullptr, EVP_PKEY_CTX_free);
    Secret shared;
    size_t size = shared.bytes.size();
    if (!ctx || !remote || EVP_PKEY_derive_init(ctx.get()) != 1 ||
        EVP_PKEY_derive_set_peer(ctx.get(), remote.get()) != 1 ||
        EVP_PKEY_derive(ctx.get(), shared.bytes.data(), &size) != 1) {
        return {};
    }
    auto material = hex(shared.bytes);
    auto derived = svc::derive_dht_rendezvous_topic_hex(context, material);
    redclaw::security::erase_secret(material);
    return derived;
}

Directory::Directory(const Endpoint &endpoint, const Key &key)
    : scope(svc::derive_dht_rendezvous_topic_hex("rcp2p-multi-v1/" + endpoint.service, hex(key))),
      pairing(endpoint.pairing) {}

Directory::~Directory() {
    redclaw::security::erase_secret(pairing);
}

svc::DhtRendezvousConfig Directory::config(const std::string &suffix) const {
    return {scope + "/" + suffix, pairing, now()};
}

Publication::Publication(svc::IDhtRendezvousStore &lane,
                         std::string destination,
                         bool host,
                         const std::string &instance,
                         std::string payload)
    : writer(std::make_unique<svc::DhtRendezvousClient>(lane)), suffix(std::move(destination)) {
    snapshot.role = host ? "host" : "controller";
    snapshot.description_type = host ? "offer" : "request";
    snapshot.generation = host ? 1 : 0;
    snapshot.publisher_instance_id = instance;
    snapshot.description_sdp = std::move(payload);
    snapshot.connection_request_tag = svc::derive_dht_description_tag(snapshot.description_sdp);
    snapshot.revision = revision();
}

void Publication::advance(const Directory &directory) {
    if (!published) {
        published = writer->publish_signal_snapshot(directory.config(suffix), snapshot).state ==
                    svc::DhtPublishState::kSucceeded;
    }
}

std::string read(svc::DhtRendezvousClient &reader,
                 const Directory &directory,
                 const std::string &suffix,
                 bool from_host,
                 uint64_t &seen) {
    auto record = reader.fetch_signal_snapshot(directory.config(suffix),
                                               from_host ? "host" : "controller",
                                               seen);
    if (!record || record->description_sdp.size() > 600) {
        return {};
    }
    seen = record->revision;
    return record->description_sdp;
}

std::vector<std::string> fields(const std::string &packet) {
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        auto end = packet.find('|', start);
        parts.push_back(packet.substr(start, end - start));
        if (end == std::string::npos || parts.size() > 7) {
            return parts;
        }
        start = end + 1;
    }
}

bool fresh(const std::string &expiry) {
    uint64_t value = 0;
    const auto result = std::from_chars(expiry.data(), expiry.data() + expiry.size(), value);
    const auto time = now();
    return result.ec == std::errc{} && result.ptr == expiry.data() + expiry.size() &&
           value >= time && value <= time + record_ttl + 15;
}

int join(Endpoint &endpoint, const Key &trusted_key) {
    using namespace std::chrono_literals;
    const auto deadline = Clock::now() + endpoint.timeout;
    Directory directory(endpoint, trusted_key);
    auto lane = endpoint.discovery->make_lane();
    svc::DhtRendezvousClient reader(*lane);
    Secret client_secret;
    random_key(client_secret.bytes);
    const auto client_public = public_key(client_secret.bytes, false);
    const auto request = hex(client_public);
    unsigned slot = client_public.front() % slot_count;
    const auto instance = svc::make_dht_publisher_instance_id().value();
    std::string epoch;
    Key server_public{};
    std::optional<Publication> put;
    auto next_slot = Clock::time_point::min();
    uint64_t announcement_seen = 0;
    uint64_t reply_seen = 0;
    while (Clock::now() < deadline) {
        {
            std::unique_lock lock(endpoint.mutex);
            if (endpoint.cv.wait_for(lock, 200ms, [&] { return endpoint.ending; })) {
                return RCP2P_END;
            }
        }
        lane->advance();
        auto advert = read(reader, directory, "service", true, announcement_seen);
        auto parts = fields(advert);
        if (parts.size() == 5 && parts[0] == "S1" && fresh(parts[3]) &&
            svc::is_valid_dht_publisher_instance_id(parts[1]) &&
            verify(trusted_key,
                   directory.scope + "|" + advert.substr(0, advert.rfind('|')),
                   parts[4]) &&
            parse_key(parts[2], server_public) && epoch != parts[1]) {
            epoch = parts[1];
            put.reset();
            next_slot = Clock::time_point::min();
            reply_seen = 0;
            endpoint.progress.fetch_or(RCP2P_PEER_OBSERVED);
        }
        if (epoch.empty()) {
            continue;
        }
        const std::string context = epoch + "/" + request;
        auto reply = read(reader, directory, "reply/" + context, true, reply_seen);
        parts = fields(reply);
        if (parts.size() == 6 && parts[0] == "A1" && parts[1] == epoch && parts[2] == request &&
            fresh(parts[4]) &&
            verify(trusted_key,
                   directory.scope + "|" + reply.substr(0, reply.rfind('|')),
                   parts[5])) {
            if (parts[3] == "full") {
                return RCP2P_LIMIT;
            }
            if (parts[3] == "ok") {
                auto secret =
                    session_secret(client_secret.bytes, server_public, directory.scope + context);
                if (secret.empty()) {
                    return RCP2P_AUTH;
                }
                endpoint.service = directory.scope + "/session/" + context;
                redclaw::security::erase_secret(endpoint.pairing);
                endpoint.pairing = std::move(secret);
                endpoint.timeout =
                    std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
                return RCP2P_OK;
            }
        }
        if (Clock::now() >= next_slot) {
            const auto expiry = std::to_string(now() + record_ttl);
            auto body = "J1|" + epoch + "|" + request + "|" + expiry;
            auto mac = join_mac(directory.pairing, body);
            if (mac.empty()) {
                return RCP2P_INTERNAL;
            }
            put.emplace(*lane,
                        "slot/" + epoch + "/" + std::to_string(slot),
                        false,
                        instance,
                        body + "|" + mac);
            slot = (slot + 1) % slot_count;
            next_slot = Clock::now() + 28s + std::chrono::milliseconds(client_public[slot] * 13);
        }
        put->advance(directory);
    }
    return RCP2P_TIMEOUT;
}
} // namespace sdk::admission

int32_t rcp2p_generate_service_identity(uint8_t private_seed[32], uint8_t public_bytes[32]) {
    if (!private_seed || !public_bytes || private_seed == public_bytes) {
        return RCP2P_INVALID;
    }
    try {
        sdk::admission::Secret seed;
        sdk::admission::random_key(seed.bytes);
        auto key = sdk::admission::public_key(seed.bytes, true);
        std::copy(seed.bytes.begin(), seed.bytes.end(), private_seed);
        std::copy(key.begin(), key.end(), public_bytes);
        return RCP2P_OK;
    } catch (...) {
        return RCP2P_INTERNAL;
    }
}
