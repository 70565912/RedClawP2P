#pragma once
#include "rcp2p/peer.h"
#include <algorithm>
#include <cstring>
#include <string>
namespace rcp2p_internal {
inline void set_error(rcp2p_error *out, const std::string& message) noexcept {
    if (!out) return;
    const size_t n = std::min(message.size(), sizeof(out->detail)-1);
    std::memcpy(out->detail, message.data(), n);
    out->detail[n] = 0;
}
template<class Fn>
int32_t guarded(rcp2p_error *out, int32_t failure, Fn&& fn) noexcept {
    try {
        std::string message;
        const int32_t result = fn(message);
        set_error(out, message);
        return result;
    } catch (...) {
        if (out) std::strcpy(out->detail, "sdk_operation_failed");
        return failure;
    }
}
}
