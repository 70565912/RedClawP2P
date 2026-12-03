#pragma once
#include <cstdint>
#include <string>
#include <string_view>
namespace redclaw::protocol {
enum class StreamControlMessageTypeV1 { kHello = 0, kCapabilities = 1, kConnectionAuth = 26 };
struct StreamControlMessageV1 {
    int schema_version = 1;
    StreamControlMessageTypeV1 type{};
    std::string session_epoch;
    uint64_t message_id = 0, sent_at_ms = 0;
    uint32_t connection_auth_version = 0;
    std::string auth_step, auth_data;
};
struct AuthParseResult { bool ok = false; StreamControlMessageV1 value; std::string error; };
std::string serialize_stream_control_message_v1(const StreamControlMessageV1&);
AuthParseResult parse_stream_control_message_v1(std::string_view);
}
