#include "redclaw/service/upnp_port_mapping.h"

#include <charconv>
#include <cstdint>
#include <string>

#if defined(REDCLAW_ENABLE_DHT_BACKENDS)
#include <miniupnpc/miniupnpc.h>
#include <miniupnpc/upnpcommands.h>
#include <miniupnpc/upnperrors.h>
#endif

namespace redclaw::service {
namespace {

#if defined(REDCLAW_ENABLE_DHT_BACKENDS)
constexpr int kDefaultUpnpDiscoverDelayMilliseconds = 2000;

int parse_reserved_port(const char* reserved_port) {
    if (reserved_port == nullptr || reserved_port[0] == '\0') {
        return 0;
    }
    std::uint64_t parsed = 0;
    const char* begin = reserved_port;
    const char* end = reserved_port + std::char_traits<char>::length(reserved_port);
    const auto result = std::from_chars(begin, end, parsed);
    if (result.ec != std::errc{} || result.ptr != end || parsed == 0 || parsed > 65535) {
        return 0;
    }
    return static_cast<int>(parsed);
}
#endif

#if defined(REDCLAW_ENABLE_DHT_BACKENDS)
int read_mapping(const UpnpMappingLease& lease, bool& same_address, bool& same_owner) {
    char client[64]{};
    char port[16]{};
    char description[128]{};
    char enabled[8]{};
    char duration[32]{};
    const int code = UPNP_GetSpecificPortMappingEntry(
        lease.control_url.c_str(), lease.service_type.c_str(), lease.port.c_str(), "UDP",
        nullptr, client, port, description, enabled, duration);
    same_address = code == UPNPCOMMAND_SUCCESS && lease.address == client && lease.port == port;
    same_owner = same_address && lease.owner == description;
    return code;
}

int add_mapping(const UpnpMappingLease& lease, const char *duration) {
    return UPNP_AddPortMapping(
        lease.control_url.c_str(), lease.service_type.c_str(), lease.port.c_str(),
        lease.port.c_str(), lease.address.c_str(), lease.owner.c_str(), "UDP", nullptr, duration);
}
#endif
}  // namespace

UpnpMappingLease::~UpnpMappingLease() {
#if defined(REDCLAW_ENABLE_DHT_BACKENDS)
    bool same_address = false;
    bool same_owner = false;
    if (owned && read_mapping(*this, same_address, same_owner) == UPNPCOMMAND_SUCCESS && same_owner) {
        UPNP_DeletePortMapping(control_url.c_str(), service_type.c_str(), port.c_str(), "UDP", nullptr);
    }
#endif
}

bool UpnpMappingLease::refresh() const {
#if defined(REDCLAW_ENABLE_DHT_BACKENDS)
    bool same_address = false;
    bool same_owner = false;
    const auto code = read_mapping(*this, same_address, same_owner);
    if (!owned) {
        return same_address;
    }
    if (code == 714) {
        return add_mapping(*this, permanent ? "0" : "3600") == UPNPCOMMAND_SUCCESS;
    }
    return same_owner && (permanent || add_mapping(*this, "3600") == UPNPCOMMAND_SUCCESS);
#else
    return false;
#endif
}

UpnpPortMappingResult attempt_upnp_udp_port_mapping(
    int local_port,
    std::string_view description,
    std::string_view multicast_interface) {
    return attempt_upnp_udp_port_mapping(local_port, description, multicast_interface, nullptr);
}

UpnpPortMappingResult attempt_upnp_udp_port_mapping(
    int local_port,
    std::string_view description,
    std::string_view multicast_interface,
    UpnpMappingLease *lease) {
    UpnpPortMappingResult result;
    result.attempted = true;
    result.internal_port = local_port;
    if (local_port <= 0 || local_port > 65535) {
        result.status = "invalid_port";
        result.detail = "ICE UDP port is outside 1..65535";
        return result;
    }

#if !defined(REDCLAW_ENABLE_DHT_BACKENDS)
    result.status = "unsupported";
    result.detail = "miniupnpc support is not built";
    return result;
#else
    int discover_error = 0;
    const std::string multicast_interface_string(multicast_interface);
    const char* multicast_interface_ptr = multicast_interface_string.empty()
        ? nullptr
        : multicast_interface_string.c_str();
    UPNPDev* devlist = upnpDiscover(
        kDefaultUpnpDiscoverDelayMilliseconds,
        multicast_interface_ptr,
        nullptr,
        UPNP_LOCAL_PORT_ANY,
        0,
        2,
        &discover_error);
    if (devlist == nullptr) {
        result.status = "no_igd";
        result.detail = discover_error == UPNPDISCOVER_SUCCESS
            ? "no UPnP IGD discovered"
            : (std::string("UPnP discovery failed with code ") + std::to_string(discover_error));
        return result;
    }

    UPNPUrls urls{};
    IGDdatas data{};
    char lan_address[64] = {};
#if defined(MINIUPNPC_API_VERSION) && MINIUPNPC_API_VERSION >= 18
    char wan_address[64] = {};
    const int igd_result = UPNP_GetValidIGD(
        devlist,
        &urls,
        &data,
        lan_address,
        static_cast<int>(sizeof(lan_address)),
        wan_address,
        static_cast<int>(sizeof(wan_address)));
#else
    const int igd_result = UPNP_GetValidIGD(
        devlist,
        &urls,
        &data,
        lan_address,
        static_cast<int>(sizeof(lan_address)));
#endif
    if (igd_result != 1 && igd_result != 2) {
        result.status = "no_igd";
        result.detail = igd_result == 0
            ? "no valid UPnP IGD was found"
            : "UPnP device was discovered but was not a connected IGD";
        freeUPNPDevlist(devlist);
        return result;
    }

    char external_ip[40] = {};
    if (UPNP_GetExternalIPAddress(
            urls.controlURL,
            data.first.servicetype,
            external_ip) == UPNPCOMMAND_SUCCESS) {
        result.external_ip = external_ip;
    }

    const std::string description_string(description);
    const char* description_ptr = description_string.empty() ? nullptr : description_string.c_str();
    const std::string port_text = std::to_string(local_port);
    char reserved_port[6] = {};
    int mapping_error;
    if (lease) {
        lease->control_url = urls.controlURL;
        lease->service_type = data.first.servicetype;
        lease->port = port_text;
        lease->address = lan_address;
        lease->owner = description_string;
        bool same_address = false;
        bool same_owner = false;
        mapping_error = read_mapping(*lease, same_address, same_owner);
        if (mapping_error == 714) {
            mapping_error = add_mapping(*lease, "3600");
            if (mapping_error == 725) {
                lease->permanent = true;
                mapping_error = add_mapping(*lease, "0");
            }
            lease->owned = mapping_error == UPNPCOMMAND_SUCCESS;
        } else if (mapping_error == UPNPCOMMAND_SUCCESS && !same_address) {
            mapping_error = 718;
        }
    } else {
        mapping_error = UPNP_AddAnyPortMapping(
        urls.controlURL,
        data.first.servicetype,
        port_text.c_str(),
        port_text.c_str(),
        lan_address,
        description_ptr,
        "UDP",
        nullptr,
        "0",
        reserved_port);
    }
    if (!lease && mapping_error != UPNPCOMMAND_SUCCESS) {
        mapping_error = UPNP_AddPortMapping(
            urls.controlURL,
            data.first.servicetype,
            port_text.c_str(),
            port_text.c_str(),
            lan_address,
            description_ptr,
            "UDP",
            nullptr,
            "0");
    }

    if (mapping_error == UPNPCOMMAND_SUCCESS) {
        result.mapped = true;
        result.internal_ip = lan_address;
        result.status = "mapped";
        result.external_port = parse_reserved_port(reserved_port);
        if (result.external_port == 0) {
            result.external_port = local_port;
        }
        result.detail = result.external_ip.empty()
            ? "miniupnpc mapped ICE UDP port"
            : (std::string("miniupnpc mapped ICE UDP port with external IP ") + result.external_ip);
    } else {
        result.status = "mapping_failed";
        result.detail = strupnperror(mapping_error) != nullptr
            ? strupnperror(mapping_error)
            : (std::string("UPnP mapping failed with code ") + std::to_string(mapping_error));
    }

    FreeUPNPUrls(&urls);
    freeUPNPDevlist(devlist);
    return result;
#endif
}

}  // namespace redclaw::service
