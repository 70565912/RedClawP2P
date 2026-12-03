# RedClawP2P

Windows x64 one-to-one SDK, implemented in C++20 and exported as a C ABI. Discovery uses encrypted records in the public Mainline DHT. Data travels on an authenticated WebRTC DataChannel. The server/client API supplies one application channel with reliable ordered binary messages. Each endpoint supports one authenticated connection in this milestone.

## Build and install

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

For the 0.1.1 echo programs, set `RCP2P_BIND_IPV4` to the chosen local IPv4 interface on a multihomed machine. Set `RCP2P_UPNP=1` together with `RCP2P_ICE_PORT` to request UPnP. The server prints `SDK_SERVER_READY` after the native DHT UDP listener is ready. Both programs print a progress bitmask on exit. Bits 0 through 6 indicate UDP listening, successful DHT publication, a readable remote snapshot, ICE gathering started, remote SDP applied, a remote candidate applied, and the authenticated data channel opened. An address, password or peer payload is never needed to interpret this mask.

Initialize options and views to zero and set `struct_size`. On the server, use `rcp2p_make_verifier` to provision a verifier for `server_listen`; the client supplies its password. Both copy options before returning. `READY` means the local listener is available to poll DHT requests. `ACCEPTED` and `CONNECTED` require mutual authentication and an open application channel. Per-endpoint deadlines bound unsuccessful handshakes. An application chooses when to open another endpoint after a terminal outcome.

One consuming thread waits for events. Payload and session are borrowed until event release. Retain the session when storing it, and release it afterwards. Sends may come from other threads. Sending 1–65536 bytes returns `OK` on local acceptance, `WOULD_BLOCK` when the byte limit is reached, or a typed error. Retry on `WRITABLE`. Backpressure and delivery receipts have separate meanings. Graceful application delivery requires its own acknowledgement, as in the binary echo example. A receiver may hold at most 512 messages and 4 MiB before the SDK terminates that session with a resource error. Close wakes waiters; after the final event wait returns `END`. Join application callers before releasing the last endpoint. Use `session_get_stats` to inspect the actual selected ICE route without exposing addresses.

## Externally signaled peers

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
