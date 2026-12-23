#pragma once
#include <rcp2p/rcp2p.h>
#include "redclaw/net/net_module.h"
#include "redclaw/service/dht_rendezvous.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <list>
#include <mutex>
#include <thread>
namespace sdk {
namespace net = redclaw::net;
namespace svc = redclaw::service;
using Clock = std::chrono::steady_clock;
inline constexpr auto data_channel = net::DataChannelKind::kTransfer;
inline constexpr size_t max_bytes = 4*1024*1024;
inline constexpr size_t max_events = 512;
/* Ending sessions awaiting CLOSED delivery. Independent of the message queue. */
inline constexpr size_t max_retired_sessions = 64;
inline constexpr size_t max_message = 64*1024;
struct Item { uint32_t kind; std::vector<uint8_t> data; };
class DiscoveryBackend;
class MultiListener;
struct Endpoint;
struct EventWake {
    std::mutex mutex;
    std::condition_variable changed;
    uint64_t generation = 0;
    std::list<Endpoint*> ready;
    std::list<Endpoint*> idle;
    void monitor(Endpoint& endpoint);
    void forget(Endpoint& endpoint);
    void notify(Endpoint& endpoint);
};
struct Endpoint {
    const bool host;
    std::string service, pairing, credential, bind;
    std::vector<std::string> ice_servers;
    uint16_t port;
    bool upnp;
    std::chrono::milliseconds timeout;
    net::IceConnectivityWrapper ice;
    std::mutex mutex, send_mutex;
    std::condition_variable cv;
    std::atomic<uint32_t> progress{0};
    std::deque<Item> events;
    size_t held_bytes=0, held_events=0;
    bool connected=false, ending=false, finished=false, terminal_delivered=false, writable_pending=false;
    int reason=RCP2P_OK;
    std::jthread worker;
    std::shared_ptr<DiscoveryBackend> discovery;
    std::shared_ptr<EventWake> listener_wake;
    // Protected by EventWake::mutex; the listener owns one node per session.
    std::list<Endpoint*>::iterator wake_position;
    bool monitored = false;
    bool queued = false;
    std::optional<net::IceUdpPortMapping> mapping;
    bool detached_transport = false;
    void notify();
    void finish();
    Endpoint(const rcp2p_options_t&, bool);
    ~Endpoint();
    void stop(int error) noexcept;
    void on_open();
    void on_bytes(std::span<const uint8_t>);
    void on_writable();
    void run();
    void signal();
};
}
struct rcp2p_session {
    std::atomic_uint32_t references{1};
    std::shared_ptr<sdk::Endpoint> endpoint;
    explicit rcp2p_session(std::shared_ptr<sdk::Endpoint> e) : endpoint(std::move(e)) {}
};
/* Shared lifetime so wait_event can outlive a concurrent release of the
 * thin C handle without UAF. release marks closed, then drains workers. */
struct rcp2p_endpoint_state {
    std::mutex mutex;
    bool closed = false;
    std::shared_ptr<sdk::Endpoint> endpoint;
    rcp2p_session *session = nullptr;
    std::shared_ptr<sdk::MultiListener> listener;
};
struct rcp2p_server {
    std::shared_ptr<rcp2p_endpoint_state> state = std::make_shared<rcp2p_endpoint_state>();
};
struct rcp2p_client {
    std::shared_ptr<rcp2p_endpoint_state> state = std::make_shared<rcp2p_endpoint_state>();
};
struct rcp2p_event {
    std::shared_ptr<sdk::Endpoint> owner;
    rcp2p_session* session=nullptr;
    sdk::Item item{};
    int reason=RCP2P_OK;
    ~rcp2p_event();
};

namespace sdk {
bool valid_options(const rcp2p_options_t *options, bool host);
int wait_session(
    const std::shared_ptr<Endpoint>& endpoint,
    rcp2p_session *session,
    uint32_t timeout_ms,
    rcp2p_event **out_event) noexcept;
}
