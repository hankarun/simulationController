# Third-party dependencies, all pulled with FetchContent and pinned to release tarballs.
# Qt is found separately in libs/simtray (tray icon only); set CMAKE_PREFIX_PATH / QTDIR.

include(FetchContent)

# Some older deps declare cmake_minimum_required < 3.5, which newer CMake rejects.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

# ---------------------------------------------------------------- toml++ (config, header-only)
FetchContent_Declare(tomlplusplus
    URL https://github.com/marzer/tomlplusplus/archive/refs/tags/v3.4.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)

# ---------------------------------------------------------------- spdlog (logging)
set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_TESTS   OFF CACHE BOOL "" FORCE)
set(SPDLOG_INSTALL       OFF CACHE BOOL "" FORCE)
FetchContent_Declare(spdlog
    URL https://github.com/gabime/spdlog/archive/refs/tags/v1.15.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)

# ---------------------------------------------------------------- CLI11 (command line, header-only)
set(CLI11_PRECOMPILED OFF CACHE BOOL "" FORCE)
set(CLI11_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CLI11_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CLI11_BUILD_DOCS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(CLI11
    URL https://github.com/CLIUtils/CLI11/archive/refs/tags/v2.4.2.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)

# ---------------------------------------------------------------- IXWebSocket (WebSocket client + server)
option(SIMCONTROL_WITH_TLS "Build IXWebSocket with TLS (wss://)" OFF)
set(USE_TLS  ${SIMCONTROL_WITH_TLS} CACHE BOOL "" FORCE)
set(USE_ZLIB OFF CACHE BOOL "" FORCE)   # per-message deflate not needed
set(USE_WS   OFF CACHE BOOL "" FORCE)   # don't build the 'ws' CLI tool
set(USE_TEST OFF CACHE BOOL "" FORCE)
set(IXWEBSOCKET_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(ixwebsocket
    URL https://github.com/machinezone/IXWebSocket/archive/refs/tags/v11.4.5.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)

# ---------------------------------------------------------------- cpp-httplib (orchestrator web page, header-only)
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE    OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE  OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZSTD_IF_AVAILABLE    OFF CACHE BOOL "" FORCE)
set(HTTPLIB_INSTALL                  OFF CACHE BOOL "" FORCE)
FetchContent_Declare(httplib
    URL https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.18.3.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)

# ---------------------------------------------------------------- nlohmann/json (wire messages, web API)
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install    OFF CACHE INTERNAL "")
FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)

FetchContent_MakeAvailable(tomlplusplus spdlog CLI11 ixwebsocket httplib nlohmann_json)

# ---------------------------------------------------------------- Bootstrap + icons (controller web app)
# Embedded into simorchestrator, so the controller works on networks without internet access.
FetchContent_Declare(bootstrap
    URL https://registry.npmjs.org/bootstrap/-/bootstrap-5.3.3.tgz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(bootstrap_icons
    URL https://registry.npmjs.org/bootstrap-icons/-/bootstrap-icons-1.11.3.tgz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(bootstrap bootstrap_icons)  # no CMake project inside: download only

# ---------------------------------------------------------------- GoogleTest
if(SIMCONTROL_BUILD_TESTS)
    set(gtest_force_shared_crt ON  CACHE BOOL "" FORCE)  # match MSVC runtime
    set(INSTALL_GTEST          OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SYSTEM)
    FetchContent_MakeAvailable(googletest)
endif()
