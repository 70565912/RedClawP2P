#pragma once

#include <string>
#include <string_view>

namespace redclaw::service {

struct UpnpPortMappingResult {
    bool attempted = false;
    bool mapped = false;
    int internal_port = 0;
    int external_port = 0;
    std::string internal_ip;
    std::string external_ip;
    std::string status = "disabled";
    std::string detail;
};

class UpnpMappingLease {
public:
    UpnpMappingLease() = default;
    UpnpMappingLease(const UpnpMappingLease&) = delete;
    UpnpMappingLease& operator=(const UpnpMappingLease&) = delete;
    ~UpnpMappingLease();
    bool refresh() const;
    std::string control_url;
    std::string service_type;
    std::string port;
    std::string address;
    std::string owner;
    bool owned = false;
    bool permanent = false;
};

[[nodiscard]] UpnpPortMappingResult attempt_upnp_udp_port_mapping(
    int local_port,
    std::string_view description = "RedClawDesktop ICE",
    std::string_view multicast_interface = {});

[[nodiscard]] UpnpPortMappingResult attempt_upnp_udp_port_mapping(
    int local_port,
    std::string_view description,
    std::string_view multicast_interface,
    UpnpMappingLease *lease);

}  // namespace redclaw::service
