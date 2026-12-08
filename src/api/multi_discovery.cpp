#include "multi_discovery.hpp"

namespace sdk {
namespace {
class Lane final : public svc::IDhtRendezvousStore {
  public:
    explicit Lane(std::shared_ptr<DiscoveryBackend> backend) : backend_(std::move(backend)) {}

    void advance() override {
        backend_->advance();
    }

    svc::DhtPublishResult publish(const svc::DhtEncryptedRecord &record,
                                  std::string_view token,
                                  std::string *error) override {
        std::lock_guard lock(backend_->mutex);
        return backend_->store->publish(record, token, error);
    }

    std::optional<svc::DhtEncryptedRecord> fetch(std::string_view topic,
                                                 std::string_view lane,
                                                 uint64_t after,
                                                 std::string_view token,
                                                 std::string *error) override {
        std::lock_guard lock(backend_->mutex);
        return backend_->store->fetch(topic, lane, after, token, error);
    }

  private:
    std::shared_ptr<DiscoveryBackend> backend_;
};
} // namespace

DiscoveryBackend::DiscoveryBackend(const std::string &bind) {
    svc::LibtorrentDhtRendezvousStoreOptions options;
    options.listen_address = bind;
    native_ = std::make_shared<svc::LibtorrentDhtRendezvousStore>(options);
    store = native_;
}

DiscoveryBackend::DiscoveryBackend(std::shared_ptr<svc::IDhtRendezvousStore> local_store)
    : store(std::move(local_store)) {}

void DiscoveryBackend::advance() {
    std::lock_guard lock(mutex);
    store->advance();
}

svc::LibtorrentDhtDiagnosticsSnapshot DiscoveryBackend::status() {
    std::lock_guard lock(mutex);
    if (native_) {
        return native_->diagnostics_snapshot();
    }
    svc::LibtorrentDhtDiagnosticsSnapshot status;
    status.listen_ready = true;
    return status;
}

std::unique_ptr<svc::IDhtRendezvousStore> DiscoveryBackend::make_lane() {
    return std::make_unique<svc::IndirectDhtRendezvousStore>(
        std::make_unique<Lane>(shared_from_this()),
        nullptr);
}
} // namespace sdk
