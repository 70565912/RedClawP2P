#include "endpoint.hpp"
#include <cstring>
#include <algorithm>
#include <new>
namespace sdk {
Endpoint::Endpoint(const rcp2p_options_t& o, bool server)
    : host(server), service(o.service_id), pairing(o.pairing_secret), credential(o.credential),
      bind(o.bind_ipv4 ? o.bind_ipv4 : ""), port(o.ice_udp_port), upnp(o.enable_upnp!=0),
      timeout(o.connect_timeout_ms ? o.connect_timeout_ms : 180000) {
    if (!o.stun_or_turn_uri) {
        ice_servers={"stun:stun.douyucdn.cn:18000","stun:stun.l.google.com:19302","stun:stun.cloudflare.com:3478"};
    } else if (*o.stun_or_turn_uri) {
        ice_servers.emplace_back(o.stun_or_turn_uri);
    }
}
Endpoint::~Endpoint() {
    stop(RCP2P_OK);
    if (worker.joinable()) worker.join();
    redclaw::security::erase_secret(credential);
    redclaw::security::erase_secret(pairing);
}
void Endpoint::stop(int error) noexcept {
    std::lock_guard lock(mutex);
    if (!ending) { ending=true; reason=error; }
    cv.notify_all();
}
void Endpoint::on_open() {
    std::lock_guard lock(mutex);
    if (ending || connected) return;
    events.push_back({static_cast<uint32_t>(host ? RCP2P_ACCEPTED : RCP2P_CONNECTED), {}});
    connected=true;
    progress.fetch_or(RCP2P_DATA_OPEN);
    cv.notify_all();
}
void Endpoint::on_writable() {
    std::lock_guard lock(mutex);
    if (!connected || ending || writable_pending) return;
    events.push_back({RCP2P_WRITABLE,{}});
    writable_pending=true;
    cv.notify_all();
}
void Endpoint::on_bytes(std::span<const uint8_t> bytes) {
    std::lock_guard lock(mutex);
    if (ending || !connected) return;
    if (bytes.size()>max_message || held_bytes+bytes.size()>max_bytes || held_events>=max_events) {
        ending=true;
        reason=RCP2P_LIMIT;
    } else {
        events.push_back({RCP2P_MESSAGE, {bytes.begin(), bytes.end()}});
        held_bytes+=bytes.size();
        ++held_events;
    }
    cv.notify_all();
}
void Endpoint::run() {
    try { signal(); } catch (...) { stop(RCP2P_INTERNAL); }
    ice.shutdown();
    std::lock_guard lock(mutex);
    finished=true;
    cv.notify_all();
}
}
namespace {
template<class T> int start(const rcp2p_options_t* o, T** out, bool host) noexcept {
    if (!out) return RCP2P_INVALID;
    *out=nullptr;
    if (!o || o->struct_size<sizeof(*o) || !o->service_id || !*o->service_id ||
        !o->pairing_secret || !*o->pairing_secret || !o->credential || !*o->credential ||
        std::strlen(o->service_id)>128 || std::strlen(o->pairing_secret)>1024 ||
        std::strlen(o->credential)>4096 || (o->enable_upnp && !o->ice_udp_port)) return RCP2P_INVALID;
    try {
        if (host && !redclaw::security::valid_connection_verifier(o->credential)) return RCP2P_INVALID;
        auto handle=std::make_unique<T>();
        auto ctx=std::make_shared<sdk::Endpoint>(*o,host);
        auto session=std::make_unique<rcp2p_session>(ctx);
        handle->endpoint=ctx;
        ctx->worker=std::jthread([ptr=ctx.get()] {ptr->run();});
        handle->session=session.release();
        *out=handle.release();
        return RCP2P_OK;
    } catch (...) { return RCP2P_INTERNAL; }
}
template<class T> int wait(T* handle, uint32_t ms, rcp2p_event_t** out) noexcept {
    if (!out) return RCP2P_INVALID;
    *out=nullptr;
    if (!handle) return RCP2P_INVALID;
    try {
        auto e=handle->endpoint;
        std::unique_lock lock(e->mutex);
        if (!e->cv.wait_for(lock,std::chrono::milliseconds(ms),[&]{return !e->events.empty() || e->finished;})) return RCP2P_TIMEOUT;
        const bool terminal=e->events.empty();
        if (terminal && e->terminal_delivered) return RCP2P_END;
        auto event=std::make_unique<rcp2p_event>();
        uint32_t kind=terminal ? static_cast<uint32_t>(e->connected ? RCP2P_CLOSED : RCP2P_CONNECT_FAILED) : e->events.front().kind;
        if (kind!=RCP2P_READY && kind!=RCP2P_CONNECT_FAILED) {
            event->session=handle->session;
            rcp2p_session_retain(event->session);
        }
        if (terminal) {
            event->item.kind=kind;
            event->reason=e->reason;
            e->terminal_delivered=true;
        } else {
            event->item=std::move(e->events.front());
            e->events.pop_front();
            if (kind==RCP2P_WRITABLE) e->writable_pending=false;
        }
        event->owner=e;
        *out=event.release();
        return RCP2P_OK;
    } catch (...) { return RCP2P_INTERNAL; }
}
template<class T> void close(T* h) { if (h) h->endpoint->stop(RCP2P_OK); }
template<class T> void release(T* h) {
    if (!h) return;
    close(h);
    if (h->endpoint->worker.joinable()) h->endpoint->worker.join();
    rcp2p_session_release(h->session);
    delete h;
}
}
rcp2p_event::~rcp2p_event() {
    if (owner && item.kind==RCP2P_MESSAGE) {
        std::lock_guard lock(owner->mutex);
        owner->held_bytes-=item.data.size();
        --owner->held_events;
    }
    rcp2p_session_release(session);
}
uint32_t rcp2p_abi_version() { return 1; }
int32_t rcp2p_make_verifier(const char* pw,char* out,size_t capacity) {
    if (!pw || !out || !capacity) return RCP2P_INVALID;
    out[0]=0;
    try {
        std::string v;
        if (!redclaw::security::make_connection_verifier(pw,&v)) return RCP2P_INVALID;
        if (capacity<=v.size()) return RCP2P_LIMIT;
        std::memcpy(out,v.c_str(),v.size()+1);
        redclaw::security::erase_secret(v);
        return RCP2P_OK;
    } catch (...) { return RCP2P_INTERNAL; }
}
int32_t rcp2p_server_listen(const rcp2p_options_t* o,rcp2p_server_t** h) { return start(o,h,true); }
int32_t rcp2p_client_connect(const rcp2p_options_t* o,rcp2p_client_t** h) { return start(o,h,false); }
uint32_t rcp2p_server_progress(const rcp2p_server_t* h) { return h ? h->endpoint->progress.load() : 0; }
uint32_t rcp2p_client_progress(const rcp2p_client_t* h) { return h ? h->endpoint->progress.load() : 0; }
int32_t rcp2p_server_wait_event(rcp2p_server_t* h,uint32_t ms,rcp2p_event_t** out) {return wait(h,ms,out);}
int32_t rcp2p_client_wait_event(rcp2p_client_t* h,uint32_t ms,rcp2p_event_t** out) {return wait(h,ms,out);}
int32_t rcp2p_event_read(const rcp2p_event_t* ev,rcp2p_event_view_t* v) {
    if (!ev || !v || v->struct_size<sizeof(*v)) return RCP2P_INVALID;
    *v={sizeof(*v),ev->item.kind,ev->reason,ev->session,RCP2P_DATA,RCP2P_BINARY,ev->item.data.data(),ev->item.data.size()};
    return RCP2P_OK;
}
void rcp2p_event_release(rcp2p_event_t* e) {delete e;}
void rcp2p_session_retain(rcp2p_session_t* s) {if(s) ++s->references;}
void rcp2p_session_release(rcp2p_session_t* s) {if(s && --s->references==0) delete s;}
void rcp2p_session_close(rcp2p_session_t* s) { if(s) s->endpoint->stop(RCP2P_OK); }
int32_t rcp2p_session_get_stats(rcp2p_session_t* s,uint32_t ch,rcp2p_transport_stats_t* out) {
    if (!s || ch!=RCP2P_DATA || !out || out->struct_size<sizeof(*out)) return RCP2P_INVALID;
    try {
        sdk::net::DataChannelTransportStats stats{};
        if (!s->endpoint->ice.getDataChannelTransportStats(sdk::data_channel,&stats) || !stats.open) return RCP2P_END;
        const auto path=s->endpoint->ice.selectedPath();
        out->selected_path=path==sdk::net::SelectedPath::kRelay ? RCP2P_PATH_RELAY :
            (path==sdk::net::SelectedPath::kDirect ? RCP2P_PATH_DIRECT : RCP2P_PATH_UNKNOWN);
        out->buffered_bytes=stats.buffered_amount;
        return RCP2P_OK;
    } catch (...) {return RCP2P_INTERNAL;}
}
int32_t rcp2p_session_send(rcp2p_session_t* s,uint32_t ch,uint32_t type,const void* data,size_t size) {
    if (!s || ch!=RCP2P_DATA || type!=RCP2P_BINARY || !data || size==0 || size>sdk::max_message) return RCP2P_INVALID;
    try {
        auto e=s->endpoint;
        std::lock_guard sender(e->send_mutex);
        { std::lock_guard state(e->mutex); if (e->ending || !e->connected) return RCP2P_END; }
        sdk::net::DataChannelTransportStats stats{};
        if (!e->ice.getDataChannelTransportStats(sdk::data_channel,&stats) || !stats.open) return RCP2P_END;
        if (stats.buffered_amount+size>sdk::max_bytes) return RCP2P_WOULD_BLOCK;
        return e->ice.sendDataChannelBinaryMessage(sdk::data_channel,{static_cast<const uint8_t*>(data),size}) ? RCP2P_OK : RCP2P_NETWORK;
    } catch (...) {return RCP2P_INTERNAL;}
}
void rcp2p_server_close(rcp2p_server_t* h) {close(h);}
void rcp2p_client_close(rcp2p_client_t* h) {close(h);}
void rcp2p_server_release(rcp2p_server_t* h) {release(h);}
void rcp2p_client_release(rcp2p_client_t* h) {release(h);}
