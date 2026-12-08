#pragma once
#include "multi_admission.hpp"
#include <unordered_map>

namespace sdk {
class MultiListener {
  public:
    MultiListener(std::shared_ptr<Endpoint> control, const uint8_t *seed, uint32_t limit);
    ~MultiListener();
    void start();
    void close();
    int wait(uint32_t timeout_ms, rcp2p_event **out) noexcept;

  private:
    struct Entry {
        std::string request;
        std::shared_ptr<rcp2p_session> session;
    };
    void listen();
    void run() noexcept;
    void reap();
    bool admit(const std::string &request, std::string name, std::string secret);
    std::shared_ptr<Endpoint> control_;
    admission::Secret seed_;
    uint32_t limit_;
    std::shared_ptr<EventWake> wake_;
    std::mutex sessions_mutex_;
    std::unordered_map<Endpoint *, Entry> sessions_;
    std::jthread worker_;
};

int start_multi_client(const rcp2p_multi_client_options_t *options,
                       rcp2p_client **out,
                       std::shared_ptr<DiscoveryBackend> discovery = {});
int start_multi_server(const rcp2p_multi_server_options_t *options,
                       rcp2p_server **out,
                       std::shared_ptr<DiscoveryBackend> discovery = {});
} // namespace sdk
