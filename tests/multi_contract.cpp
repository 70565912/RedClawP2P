#include "multi_listener.hpp"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <stdexcept>
#include <vector>

namespace {
using namespace std::chrono_literals;
using Client = std::unique_ptr<rcp2p_client, decltype(&rcp2p_client_release)>;
using Server = std::unique_ptr<rcp2p_server, decltype(&rcp2p_server_release)>;
using Session = std::shared_ptr<rcp2p_session>;
using Event = std::unique_ptr<rcp2p_event, decltype(&rcp2p_event_release)>;

void require(bool condition, const char *detail) {
    if (!condition) {
        throw std::runtime_error(detail);
    }
}

Session retain(rcp2p_session *session) {
    rcp2p_session_retain(session);
    return Session(session, rcp2p_session_release);
}

struct Participant {
    Client handle{nullptr, rcp2p_client_release};
    Session session;
    std::array<uint8_t, 5> token{};
    bool replied = false;
    int failure = -1;
};

struct Fixture {
    // Model two writers racing for a slot: the first published request is
    // overwritten before the reader sees it. All later records behave normally.
    class SlotCollision final : public sdk::svc::IDhtRendezvousStore {
    public:
        sdk::svc::DhtPublishResult publish(
            const sdk::svc::DhtEncryptedRecord& record,
            std::string_view token,
            std::string *error) override {
            if (!overwritten && record.lane == "controller") {
                overwritten = true;
                return true;
            }
            return store.publish(record, token, error);
        }
        std::optional<sdk::svc::DhtEncryptedRecord> fetch(
            std::string_view topic,
            std::string_view lane,
            uint64_t revision,
            std::string_view token,
            std::string *error) override {
            return store.fetch(topic, lane, revision, token, error);
        }
        bool overwritten = false;
    private:
        sdk::svc::InMemoryDhtRendezvousStore store;
    };
    sdk::admission::Key public_key{};
    sdk::admission::Secret seed;
    std::shared_ptr<sdk::DiscoveryBackend> discovery = std::make_shared<sdk::DiscoveryBackend>(
        std::make_shared<sdk::svc::InMemoryDhtRendezvousStore>());
    Server server{nullptr, rcp2p_server_release};
    rcp2p_options_t options{};
    char verifier[1024]{};
    unsigned accepted = 0;
    unsigned closed = 0;

    explicit Fixture(uint16_t port, uint32_t limit = 2) {
        if (limit) {
            discovery = std::make_shared<sdk::DiscoveryBackend>(std::make_shared<SlotCollision>());
        }
        require(rcp2p_generate_service_identity(seed.bytes.data(), public_key.data()) == RCP2P_OK,
                "identity");
        require(rcp2p_make_verifier("local-test", verifier, sizeof(verifier)) == RCP2P_OK,
                "verifier");
        options.struct_size = sizeof(options);
        options.service_id = "multi-contract";
        options.pairing_secret = "test-discovery-only";
        options.credential = verifier;
        options.ice_udp_port = port;
        options.stun_or_turn_uri = "";
        options.connect_timeout_ms = 75000;
        rcp2p_multi_server_options_t config{sizeof(config), options, seed.bytes.data(), limit};
        rcp2p_server *raw = nullptr;
        require(sdk::start_multi_server(&config, &raw, discovery) == RCP2P_OK, "server start");
        server.reset(raw);
        rcp2p_event *event = nullptr;
        require(rcp2p_server_wait_event(raw, 8000, &event) == RCP2P_OK, "ready deadline");
        Event owner(event, rcp2p_event_release);
        rcp2p_event_view_t view{sizeof(view)};
        require(rcp2p_event_read(event, &view) == RCP2P_OK && view.kind == RCP2P_READY,
                "socket bind");
    }

    Participant dial(unsigned id, const char *password = "local-test") {
        auto common = options;
        common.ice_udp_port = 0;
        common.credential = password;
        rcp2p_multi_client_options_t config{sizeof(config), common, public_key.data()};
        rcp2p_client *raw = nullptr;
        require(sdk::start_multi_client(&config, &raw, discovery) == RCP2P_OK, "client start");
        Participant result;
        result.handle.reset(raw);
        result.token = {0, static_cast<uint8_t>(id), 255, 0, 7};
        return result;
    }

    void send(Participant &client) {
        client.replied = false;
        require(rcp2p_session_send(client.session.get(),
                                   RCP2P_DATA,
                                   RCP2P_BINARY,
                                   client.token.data(),
                                   client.token.size()) == RCP2P_OK,
                "session send");
    }

    void pump_server() {
        rcp2p_event *raw = nullptr;
        while (rcp2p_server_wait_event(server.get(), 0, &raw) == RCP2P_OK) {
            Event event(raw, rcp2p_event_release);
            rcp2p_event_view_t view{sizeof(view)};
            require(rcp2p_event_read(raw, &view) == RCP2P_OK, "server event");
            if (view.kind == RCP2P_ACCEPTED) {
                ++accepted;
            } else if (view.kind == RCP2P_CLOSED) {
                ++closed;
            } else if (view.kind == RCP2P_MESSAGE) {
                require(rcp2p_session_send(view.session,
                                           view.channel_id,
                                           view.message_type,
                                           view.data,
                                           view.size) == RCP2P_OK,
                        "echo");
            }
        }
    }

    void pump_client(Participant &client) {
        rcp2p_event *raw = nullptr;
        while (rcp2p_client_wait_event(client.handle.get(), 0, &raw) == RCP2P_OK) {
            Event event(raw, rcp2p_event_release);
            rcp2p_event_view_t view{sizeof(view)};
            require(rcp2p_event_read(raw, &view) == RCP2P_OK, "client event");
            if (view.kind == RCP2P_CONNECTED) {
                client.session = retain(view.session);
                uint16_t local_port = 0;
                uint16_t remote_port = 0;
                require(rcp2p_session_get_udp_ports(view.session, &local_port, &remote_port) ==
                                RCP2P_OK &&
                            remote_port == options.ice_udp_port,
                        "one server UDP port");
                rcp2p_transport_stats_t stats{sizeof(stats)};
                require(rcp2p_session_get_stats(view.session, RCP2P_DATA, &stats) == RCP2P_OK &&
                            stats.selected_path == RCP2P_PATH_DIRECT,
                        "selected ICE pair");
                send(client);
            } else if (view.kind == RCP2P_MESSAGE) {
                require(view.size == client.token.size() &&
                            std::memcmp(view.data, client.token.data(), view.size) == 0,
                        "crossed echo");
                client.replied = true;
            } else if (view.kind == RCP2P_CONNECT_FAILED || view.kind == RCP2P_CLOSED) {
                client.failure = view.reason;
            }
        }
    }

    template <class Predicate>
    void
    until(std::initializer_list<Participant *> clients, Predicate predicate, const char *stage) {
        const auto deadline = sdk::Clock::now() + 85s;
        while (sdk::Clock::now() < deadline) {
            pump_server();
            for (auto *client : clients) {
                pump_client(*client);
            }
            if (predicate()) {
                return;
            }
            std::this_thread::sleep_for(5ms);
        }
        for (auto *client : clients) {
            std::fprintf(stderr,
                         "progress=%x reason=%d\n",
                         rcp2p_client_progress(client->handle.get()),
                         client->failure);
        }
        throw std::runtime_error(stage);
    }
};
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 2) {
            const int count = std::atoi(argv[1]);
            require(count >= 2 && count <= 128, "load-test client count");
            Fixture service(46188, 0);
            std::vector<Participant> clients;
            clients.reserve(static_cast<size_t>(count));
            for (int index = 0; index < count; ++index) {
                clients.push_back(service.dial(static_cast<unsigned>(index)));
                auto &client = clients.back();
                service.until({&client}, [&] { return client.replied; }, "load-test admission");
            }
            constexpr unsigned samples = 40;
            std::vector<double> latency;
            size_t total_bytes = 0;
            const auto start = sdk::Clock::now();
            for (unsigned round = 0; round < samples; ++round) {
                auto sent = sdk::Clock::now();
                for (auto &client : clients) {
                    service.send(client);
                }
                size_t pending = clients.size();
                while (pending && sdk::Clock::now() - sent < 5s) {
                    service.pump_server();
                    for (auto &client : clients) {
                        if (!client.replied) {
                            service.pump_client(client);
                            if (client.replied) {
                                total_bytes += 2 * client.token.size();
                                latency.push_back(std::chrono::duration<double, std::milli>(
                                                      sdk::Clock::now() - sent)
                                                      .count());
                                --pending;
                            }
                        }
                    }
                    std::this_thread::yield();
                }
                require(!pending, "load-test message timeout");
            }
            auto seconds = std::chrono::duration<double>(sdk::Clock::now() - start).count();
            std::sort(latency.begin(), latency.end());
            std::printf("clients=%d payload_bytes=5 echoed=%zu bytes_per_second=%.0f p95_ms=%.2f\n",
                        count,
                        latency.size(),
                        total_bytes / seconds,
                        latency[latency.size() * 95 / 100]);
            return 0;
        }
        Fixture service(46187);
        const auto signature = sdk::admission::sign(service.seed.bytes, "test-service-manifest");
        require(sdk::admission::verify(service.public_key, "test-service-manifest", signature) &&
            !sdk::admission::verify(service.public_key, "modified-manifest", signature), "signed manifest");
        auto a = service.dial(1);
        auto b = service.dial(2);
        service.until(
            {&a, &b},
            [&] { return a.replied && b.replied; },
            "two simultaneous direct echoes");
        require(service.accepted == 2, "accepted count");
        auto full = service.dial(3);
        service.until({&full}, [&] { return full.failure >= 0; }, "signed capacity response");
        require(full.failure == RCP2P_LIMIT, "capacity reason");
        // Leave A's message unconsumed while B advances. The retained bytes
        // and session must also remain valid after A closes.
        service.send(a);
        Event held(nullptr, rcp2p_event_release);
        rcp2p_event_view_t held_view{sizeof(held_view)};
        for (int attempt = 0; attempt < 20 && !held; ++attempt) {
            rcp2p_event *raw = nullptr;
            if (rcp2p_server_wait_event(service.server.get(), 250, &raw) != RCP2P_OK) {
                continue;
            }
            Event next(raw, rcp2p_event_release);
            require(rcp2p_event_read(raw, &held_view) == RCP2P_OK, "borrow event");
            if (held_view.kind == RCP2P_MESSAGE) {
                held = std::move(next);
            }
        }
        require(held && held_view.size == a.token.size(), "held A message");
        rcp2p_client_close(a.handle.get());
        service.send(b);
        service.until(
            {&a, &b},
            [&] { return service.closed == 1 && b.replied; },
            "disconnect isolation");
        auto wrong = service.dial(4, "wrong");
        require(std::memcmp(held_view.data, a.token.data(), held_view.size) == 0, "event bytes after close");
        require(rcp2p_session_send(held_view.session, RCP2P_DATA, RCP2P_BINARY,
            a.token.data(), a.token.size()) == RCP2P_END, "retired session send");
        held.reset();
        service.until({&wrong}, [&] { return wrong.failure >= 0; }, "incorrect credential");
        require(service.accepted == 2 && !wrong.session, "authentication before admission");
        auto reconnected = service.dial(1);
        service.until({&reconnected}, [&] { return reconnected.replied; }, "reconnect");
        rcp2p_client_close(b.handle.get());
        rcp2p_client_close(reconnected.handle.get());
        service.until({}, [&] { return service.closed == 3; }, "return to zero clients");
        auto last = service.dial(5);
        service.until({&last}, [&] { return last.replied; }, "reuse idle listener");
        rcp2p_server_close(service.server.get());
        rcp2p_event *event = nullptr;
        int status;
        unsigned terminals = 0;
        while ((status = rcp2p_server_wait_event(service.server.get(), 10000, &event)) ==
               RCP2P_OK) {
            rcp2p_event_view_t view{sizeof(view)};
            rcp2p_event_read(event, &view);
            terminals += view.kind == RCP2P_CLOSED;
            rcp2p_event_release(event);
        }
        require(status == RCP2P_END && terminals == 1, "server drain");
        std::puts("multi_contract=passed transport=direct discovery=in_memory");
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "multi_contract=failed stage=%s\n", error.what());
        return 1;
    }
}
