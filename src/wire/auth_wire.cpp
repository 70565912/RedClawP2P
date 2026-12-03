#include "redclaw/protocol/stream_control_protocol.h"
#include "redclaw/protocol/compressed_protobuf.h"
#include "sdk_wire.pb.h"
namespace redclaw::protocol {
std::string serialize_stream_control_message_v1(const StreamControlMessageV1& m) {
    rcp2p::wire::AuthControl w;
    w.set_schema_version(m.schema_version);
    w.set_type(static_cast<int>(m.type));
    w.set_session_epoch(m.session_epoch);
    w.set_message_id(m.message_id);
    w.set_sent_at_ms(m.sent_at_ms);
    w.set_connection_auth_version(m.connection_auth_version);
    w.set_auth_step(m.auth_step);
    w.set_auth_data(m.auth_data);
    return compress_protobuf(w, ProtobufWireKind::kControl);
}
AuthParseResult parse_stream_control_message_v1(std::string_view bytes) {
    AuthParseResult result;
    rcp2p::wire::AuthControl w;
    if (!decompress_protobuf(bytes, ProtobufWireKind::kControl, w, &result.error) ||
        w.schema_version() != 1 || (w.type()!=0 && w.type()!=1 && w.type()!=26) ||
        w.session_epoch().empty() || !w.message_id()) return result;
    result.value = {w.schema_version(), static_cast<StreamControlMessageTypeV1>(w.type()),
        w.session_epoch(), w.message_id(), w.sent_at_ms(), w.connection_auth_version(), w.auth_step(), w.auth_data()};
    result.ok = true;
    return result;
}
}
