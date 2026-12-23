# RedClawP2P

面向自建主机的 Windows x64 点对点通信 SDK。主机可以位于 NAT 后，客户端通过服务 ID 发现主机；两端通过加密的 Mainline DHT 记录交换信令，通过经过认证的 WebRTC DataChannel 收发二进制消息。库内部使用 C++20，对外提供纯 C ABI，可供 C、C++ 及支持 C FFI 的语言调用。RedClawDesktop 的 Host 和 Controller 使用同一 SDK 安装包。

**[0.3.1 Windows x64 开发包](https://github.com/70565912/RedClawP2P/releases/tag/v0.3.1)** 提供 Debug、Release 和 C ABI 1。外部信令 Peer 新增 H.264 和 HEVC 原生 SRTP 视频轨道，见 [Peer API](include/rcp2p/peer.h)。控制通道保持可靠传输。

**从 0.3.0 起，一个服务端可以通过一个固定 UDP 端口同时接待多个客户端。** 服务端每次认证成功获得独立的会话句柄，应用用它回复对应客户端。部署者通过 `max_sessions` 设置上限，零表示按主机资源接纳。旧的一对一入口及其 ABI 1 继续供现有程序使用。

## 用安装包运行多客户端服务

将 0.3.1 Windows x64 开发包解压到一个目录。在 VS 2022 x64 开发者终端中，用该目录作为 `CMAKE_PREFIX_PATH`，编译包内 `share/RedClawP2P/examples` 的纯 C 示例，并将对应配置的 DLL 放到可执行文件旁。构建命令见下节。为服务端选择可由路由器转发的固定 UDP 端口，以下示例使用 45000。

1. 在服务端的私有目录运行 `service_identity host.key host.pub`，将 `host.key` 保存在服务端。重启时沿用它。通过可信配对通道把 `host.pub` 给各客户端。两端另行设置相同的 `RCP2P_PAIRING_SECRET` 和 `RCP2P_PASSWORD`，两项使用不同的值。
2. 手工将公网 UDP 45000 转发到主机 UDP 45000，或在服务端设置 `RCP2P_UPNP=1` 由 SDK 管理映射。手工映射公网端口与内网端口不同或 STUN 无法发现映射时，设置 `RCP2P_BIND_IPV4`、`RCP2P_MAPPED_PUBLIC_IPV4` 和 `RCP2P_MAPPED_PUBLIC_PORT`。DHT 通过普通出站 UDP 查询。
3. 运行 `multi_echo_server my-service host.key 45000`。两个客户端分别运行 `multi_echo_client my-service host.pub client-A` 和 `multi_echo_client my-service host.pub client-B`。要保持连接用于并发验证，在客户端设置 `RCP2P_ECHO_INTERACTIVE=1`，收到回显后输入 `next` 再发一次，输入 `quit` 退出。服务端持续接待其他客户端，通过 Ctrl+C 结束监听。
4. 验收时核对各客户端的 `binary_echo=passed`、`selected_path` 和 `server_candidate_port`。两个异网客户端的直连记录应指向同一个服务端公网端口。

一个进程可运行一个多客户端监听器。当前服务端使用 libjuice 的 UDP 复用模式，支持手工映射和 UPnP 直连。该后端的服务端侧 TURN 配置会返回 `RCP2P_INVALID`；NAT 穿透依赖 ICE，DHT 使用独立的出站 UDP。发现加入使用四个 DHT 槽位。已配置在线人数上限时，已接纳和正在握手的会话共同占用名额，额满回执对应 `RCP2P_LIMIT`。并行握手、短期发现记录和每个客户端的收发队列各有资源预算。客户端在发现截止时间内未收到有效回执会得到 `RCP2P_TIMEOUT`。

在自己的应用中，用 `rcp2p_server_listen_multi` 创建监听器。用一个线程调用 `rcp2p_server_wait_event`，在 `RCP2P_MESSAGE` 上向 `view.session` 发送回复，在 `RCP2P_CLOSED` 上释放应用保留的该会话引用。客户端使用 `rcp2p_client_connect_multi`，其余事件读取、发送和关闭操作与原来相同。[公开 C 接口](include/rcp2p/rcp2p.h) · [纯 C 回显示例](examples/multi_echo.c)

## 使用 0.2.1 安装包运行一对一回显

1. 下载 [Windows x64 开发包（Debug 和 Release）](https://github.com/70565912/RedClawP2P/releases/download/v0.2.1/RedClawP2P-0.2.1-win-x64-devel.zip)，解压到本机目录。SHA-256 为 `7242348f6d959e18baffd33227bc75606e3d11152c43c58e7cce1a242e53a324`。
2. 在 VS 2022 x64 开发者 PowerShell 中，将下方的 `out/install` 换为解压目录，编译安装包自带的纯 C 服务端和客户端。
3. 把对应配置的运行库放在 EXE 旁。两台机器通过私密方式分别设置相同的 `RCP2P_PAIRING_SECRET` 和 `RCP2P_PASSWORD`。前者用于发现，后者用于连接认证，为两者选择不同的值。
4. 在主机运行 `echo_server my-service` 并等待 `SDK_SERVER_READY`，在另一台机器运行 `echo_client my-service`。两端的 `binary_echo=passed` 表示二进制消息、回显和应用层确认均已完成。

```powershell
$prefix = (Resolve-Path out/install).Path
cmake -S "$prefix/share/RedClawP2P/examples" -B build/echo -G Ninja "-DCMAKE_PREFIX_PATH=$prefix" -DCMAKE_BUILD_TYPE=Release
cmake --build build/echo
Copy-Item "$prefix/bin/*.dll" build/echo
```

### 集成到自己的项目

```cmake
find_package(RedClawP2P 0.3.1 CONFIG REQUIRED)
target_link_libraries(my_service PRIVATE RedClawP2P::p2p)
```

配置时将 `CMAKE_PREFIX_PATH` 指向安装前缀。Release 使用 `bin`，Debug 使用 `bin/Debug`。FFI 绑定采用 C 调用约定和原生结构体对齐，`size_t` 按目标平台指针宽度声明。三个头文件覆盖不同的接入方式。

| 接入场景 | 入口与参考 |
| --- | --- |
| 自建服务、客户端、可靠有序的二进制消息 | [端点与会话 API](include/rcp2p/rcp2p.h) · [完整 C 回显示例](examples/echo.c) |
| 应用已自行管理信令，需要多个通道及背压通知 | [外部信令 Peer API](include/rcp2p/peer.h) · [纯 C 生命周期示例](tests/installed-peer-contract.c) |
| 应用自行发布、查询加密 DHT 记录或请求 UDP 映射 | [发现与端口映射 API](include/rcp2p/discovery.h) |

SDK 采用 [Apache License 2.0](LICENSE)。第三方库的许可说明随开发包分发。[第三方组件](THIRD_PARTY_NOTICES.md)

Windows x64 SDK with a C ABI and a C++20 implementation. A multi-client listener shares one UDP port across authenticated WebRTC sessions. Versioned, signed service announcements and per-request signaling use the public Mainline DHT. The original one-to-one entry points remain available.

## Build and install

The 0.2.1 archive uses the public vcpkg ports tree at `c27eeddba73f608f10605d80bc0144c1166f8fb7` and the dynamic x64-windows CRT. Its native dependencies were built with the v142 platform toolset. Use the same port versions and configuration when your process also links to Protobuf, Abseil or OpenSSL.

Use a VS 2022 x64 developer shell, CMake 3.24 or newer, Ninja, and vcpkg. Configure the SDK with its manifest and both included overlay ports. The overlays provide the patched ICE APIs used by the transport. Install Release into a fresh prefix.

```powershell
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build/release
cmake --install build/release --prefix out/install
```

## Build an application using only the installed SDK

Windows applications that also load the native dependencies from their own vcpkg installation must match SDK and application configurations. For a multi-configuration development package, install both the Release and Debug SDK builds into the same fresh prefix. The imported target selects the corresponding import library and DLL. Release runtime files live in `bin`, Debug files in `bin/Debug`. Deploy the contents of the matching directory together. This keeps same-named third-party DLLs from different configurations apart.

In a separate C project, use `find_package(RedClawP2P CONFIG REQUIRED)`, link `RedClawP2P::p2p` and include `<rcp2p/rcp2p.h>`. The Windows package includes the public header, import library, CMake config, runtime DLLs and echo source. The C compiler and the appropriate Microsoft C runtime must be available on the developer and target machines respectively.

```powershell
$prefix = (Resolve-Path out/install).Path
cmake -S "$prefix/share/RedClawP2P/examples" -B build/echo -G Ninja "-DCMAKE_PREFIX_PATH=$prefix" -DCMAKE_BUILD_TYPE=Release
cmake --build build/echo
```

For deployment put all DLLs from the installed `bin` beside the application. Start `echo_server SERVICE_ID` on the server and `echo_client SERVICE_ID` on the client. Set two independent random secrets privately on both machines using `RCP2P_PAIRING_SECRET` (discovery) and `RCP2P_PASSWORD` (connection authentication). The examples read them from the environment. Use a unique service ID per acceptance run. Configure an explicit UDP port with `RCP2P_ICE_PORT` when using a manual router mapping; map the same external port. Use `RCP2P_ICE_URI` to override the default STUN server with a STUN or user-supplied TURN URI. The API also supports opt-in UPnP with a fixed port. WAN reachability depends on actual NAT and firewall policy. The SDK does not provision hosted relays.

## Lifecycle

The listener advertises a standby offer through the public DHT and also responds to request-driven clients. The first description prioritizes candidates that fit one DHT record; subsequent publications carry the full set. The default ICE configuration uses the Desktop STUN selection policy (Douyu, Google, Cloudflare) and a 120-second initial connectivity-check window. An explicit URI overrides this preset. The echo programs accept `RCP2P_TIMEOUT_SECONDS` (1–1800, default 180) for the handshake, with another 30 seconds in the process watchdog. Progress bits 7 and 8 indicate a nonempty native DHT routing table and a native lookup response respectively.

For the echo programs, set `RCP2P_BIND_IPV4` to the chosen local IPv4 interface on a multihomed machine. Set `RCP2P_UPNP=1` together with `RCP2P_ICE_PORT` to request UPnP. The server prints `SDK_SERVER_READY` after the native DHT UDP listener is ready. Both programs print a progress bitmask on exit. Bits 0 through 6 indicate UDP listening, successful DHT publication, a readable remote snapshot, ICE gathering started, remote SDP applied, a remote candidate applied, and the authenticated data channel opened. An address, password or peer payload is never needed to interpret this mask.

Initialize options and views to zero and set `struct_size`. On the server, use `rcp2p_make_verifier` to provision a verifier for `server_listen`; the client supplies its password. Both copy options before returning. `READY` means the local listener is available to poll DHT requests. `ACCEPTED` and `CONNECTED` require mutual authentication and an open application channel. Per-endpoint deadlines bound unsuccessful handshakes. An application chooses when to open another endpoint after a terminal outcome.

One consuming thread waits for events. Payload and session are borrowed until event release. Retain the session when storing it, and release it afterwards. Sends may come from other threads. Sending 1–65536 bytes returns `OK` on local acceptance, `WOULD_BLOCK` when the byte limit is reached, or a typed error. Retry on `WRITABLE`. Backpressure and delivery receipts have separate meanings. Graceful application delivery requires its own acknowledgement, as in the binary echo example. A receiver may hold at most 512 messages and 4 MiB before the SDK terminates that session with a resource error. Close wakes waiters; after the final event wait returns `END`. Join application callers before releasing the last endpoint. Use `session_get_stats` to inspect the actual selected ICE route without exposing addresses.

## Externally signaled peers

Version 0.3.1 adds `RCP2P_VIDEO_TRACK_V1` without changing existing C structs.
Both roles call `rcp2p_peer_enable_video_v1(peer, 1)` before starting the peer.
After authentication, check `rcp2p_peer_video_active_v1`. Video mode is bound
into SCRAM so both peers agree before the MEDIA path switches to SRTP. When
active, the offerer sends individual H.264 or HEVC RTP packets (12..1200 bytes,
PT 96/98, SSRC `0x52435631`) on MEDIA. Larger NALUs must be fragmented by the
application. Peers that omit the option keep DataChannel media. The reliable
CONTROL channel remains available in either case. Do not combine
`diagnostic_mode=1` with video.

Desktop applications with an existing signaling state machine can include
`rcp2p/peer.h` and `rcp2p/discovery.h`. A peer owns the native connection and
authentication state. Create it with diagnostic mode zero, configure the Host
verifier or Controller password, subscribe to local SDP and ICE, then start
gathering. Remote descriptions and trickle candidates are applied to that peer.
The eight channel IDs retain their original labels and delivery policies.
Binary callback buffers are borrowed for the duration of the callback. Binding
a sender pins its channel generation. Retire and drain the peer before clearing
application state on reconnect. The DHT handle owns its native listener and
supports asynchronous record publication, fetch, progress and status visitors.

Windows Desktop consumers use the configuration-matched import library and
deploy the DLLs next to the executable. The dual-configuration development ZIP
places Release DLLs in `bin` and Debug DLLs in `bin/Debug`. CMake consumers
link `RedClawP2P::p2p`; all backend headers and link dependencies are private.
`tests/installed-peer-contract.c` exercises the installed headers and library
using a C compiler, including the mandatory credential gate.

## Provenance

The transport, authentication proof, encrypted DHT record handling, negotiation and patched ports were extracted from RedClawDesktop revision `73385caff3d2bb79a75e7f5a9fe5a2b966c3617b`. The SDK's protobuf descriptor names are private to the SDK; field numbers and the compressed wire envelope are preserved. Desktop and SDK releases are independently versioned. Baseline receipts are under `tests/baselines`.
