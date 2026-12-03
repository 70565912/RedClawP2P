cmake_minimum_required(VERSION 3.24)
project(RedClawP2P VERSION 0.2.1 LANGUAGES C CXX)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
find_package(LibDataChannel CONFIG REQUIRED)
find_package(LibtorrentRasterbar CONFIG REQUIRED)
find_package(miniupnpc CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(Boost REQUIRED COMPONENTS json)
find_package(Protobuf REQUIRED)
find_package(zstd CONFIG REQUIRED)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/sdk_wire.pb.cc ${CMAKE_CURRENT_BINARY_DIR}/sdk_wire.pb.h
  COMMAND protobuf::protoc --cpp_out=${CMAKE_CURRENT_BINARY_DIR} -I ${CMAKE_CURRENT_SOURCE_DIR}/src/wire ${CMAKE_CURRENT_SOURCE_DIR}/src/wire/sdk_wire.proto
  DEPENDS src/wire/sdk_wire.proto protobuf::protoc VERBATIM)
add_library(p2p SHARED src/api/peer.cpp src/api/discovery.cpp src/api/endpoint.cpp src/api/signaling.cpp src/wire/auth_wire.cpp
  src/net/src/net_module.cpp src/net/src/stun_server_probe.cpp src/net/src/ice_candidate_diagnostics.cpp src/net/src/ice_udp_mapping.cpp
  src/security/src/connection_auth.cpp src/protocol/src/compressed_protobuf.cpp
  src/service/src/connection_negotiation.cpp src/service/src/dht_rendezvous.cpp src/service/src/dht_rendezvous_libtorrent.cpp
  src/service/src/dht_listen_port_selection.cpp src/service/src/upnp_port_mapping.cpp ${CMAKE_CURRENT_BINARY_DIR}/sdk_wire.pb.cc)
set_target_properties(p2p PROPERTIES OUTPUT_NAME redclaw_p2p-1 DEBUG_POSTFIX d CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
target_compile_features(p2p PRIVATE cxx_std_20)
target_compile_definitions(p2p PRIVATE RCP2P_BUILD REDCLAW_ENABLE_DHT_BACKENDS NOMINMAX)
target_include_directories(p2p PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>
  PRIVATE src/net/include src/service/include src/security/include src/protocol/include src/wire ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(p2p PRIVATE LibDataChannel::LibDataChannel LibtorrentRasterbar::torrent-rasterbar miniupnpc::miniupnpc
  OpenSSL::Crypto Boost::json protobuf::libprotobuf $<IF:$<TARGET_EXISTS:zstd::libzstd_shared>,zstd::libzstd_shared,zstd::libzstd_static>)
if(WIN32)
  target_link_libraries(p2p PRIVATE ws2_32)
endif()
if(MSVC)
  target_compile_options(p2p PRIVATE /utf-8 /bigobj)
endif()
# Several vcpkg Debug and Release dependencies share a DLL basename on Windows.
install(TARGETS p2p EXPORT RedClawP2PTargets
  RUNTIME DESTINATION "bin$<$<CONFIG:Debug>:/Debug>" LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
install(FILES LICENSE THIRD_PARTY_NOTICES.md README.md DESTINATION share/RedClawP2P)
foreach(port IN ITEMS abseil boost-json libdatachannel libjuice libsrtp libtorrent miniupnpc openssl protobuf zstd)
  if(EXISTS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${port}/copyright")
    install(FILES "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${port}/copyright"
            DESTINATION share/RedClawP2P/licenses/${port})
  endif()
endforeach()
install(DIRECTORY examples/ DESTINATION share/RedClawP2P/examples)
set(pkgdir lib/cmake/RedClawP2P)
install(EXPORT RedClawP2PTargets NAMESPACE RedClawP2P:: DESTINATION ${pkgdir})
configure_package_config_file(cmake/RedClawP2PConfig.cmake.in RedClawP2PConfig.cmake INSTALL_DESTINATION ${pkgdir})
write_basic_package_version_file(RedClawP2PConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/RedClawP2PConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/RedClawP2PConfigVersion.cmake DESTINATION ${pkgdir})
if(WIN32)
  configure_file(cmake/install-runtime.cmake.in install-runtime.cmake @ONLY)
  install(SCRIPT ${CMAKE_CURRENT_BINARY_DIR}/install-runtime.cmake)
endif()
