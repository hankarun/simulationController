# simcore: code shared by client and orchestrator.

configure_file(include/simcore/version.h.in
               ${CMAKE_CURRENT_BINARY_DIR}/include/simcore/version.h @ONLY)

add_library(simcore STATIC
    src/logging.cpp
    src/config.cpp
    src/shutdown.cpp
    src/discovery.cpp
    src/netinfo.cpp
    src/protocol.cpp
    src/release.cpp
    src/sha256.cpp
    src/sessions.cpp
    src/toml_util.h
    include/simcore/discovery.h
    include/simcore/netinfo.h
    include/simcore/protocol.h
    include/simcore/release.h
    include/simcore/sha256.h
    include/simcore/sessions.h
    include/simcore/shutdown.h
    include/simcore/logging.h
    include/simcore/config.h
    include/simcore/json.h)
add_library(SimControl::simcore ALIAS simcore)

target_include_directories(simcore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}/include)

target_link_libraries(simcore
    PUBLIC  spdlog::spdlog ixwebsocket nlohmann_json::nlohmann_json
    PRIVATE tomlplusplus::tomlplusplus)

if(WIN32)
    # Keep <windows.h> from defining min/max and pulling in rarely used headers.
    target_compile_definitions(simcore PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(simcore PRIVATE ws2_32 iphlpapi)  # discovery sockets + interface list
endif()
