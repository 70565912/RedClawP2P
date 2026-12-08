#pragma once
#include "endpoint.hpp"

namespace sdk {
// Distinct indirect stores preserve each publisher's chunk cursor. Their
// native lookups and puts all go through the listener's one DHT socket.
class DiscoveryBackend : public std::enable_shared_from_this<DiscoveryBackend> {
  public:
    explicit DiscoveryBackend(const std::string &bind);
    explicit DiscoveryBackend(std::shared_ptr<svc::IDhtRendezvousStore> local_store);
    std::unique_ptr<svc::IDhtRendezvousStore> make_lane();
    svc::LibtorrentDhtDiagnosticsSnapshot status();
    void advance();
    std::mutex mutex;
    std::shared_ptr<svc::IDhtRendezvousStore> store;

  private:
    std::shared_ptr<svc::LibtorrentDhtRendezvousStore> native_;
};
} // namespace sdk
