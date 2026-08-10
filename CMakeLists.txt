cmake_minimum_required(VERSION 3.15)
project(cdp-cli VERSION 0.1.0 LANGUAGES CXX)

# ---- C++ standard ----
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---- Warning flags ----
if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8)
    add_compile_options(/wd4459 /wd4458)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Wno-unused-parameter)
endif()

# ---- Position-independent code (useful on Unix) ----
if(UNIX)
    add_compile_options(-fvisibility=hidden)
endif()

# ---- Dependencies via FetchContent ----
include(FetchContent)

# nlohmann/json — single-header JSON
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

# IXWebSocket — lightweight WebSocket + HTTP client
set(USE_TLS OFF CACHE INTERNAL "")
set(USE_OPEN_SSL OFF CACHE INTERNAL "")
set(USE_ZLIB OFF CACHE INTERNAL "")
set(BUILD_TESTING OFF CACHE INTERNAL "")
set(IX_WEBSOCKET_INSTALL OFF CACHE INTERNAL "")
FetchContent_Declare(
    ixwebsocket
    GIT_REPOSITORY https://github.com/machinezone/IXWebSocket.git
    GIT_TAG v11.4.6
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(ixwebsocket)

# Patch IXWebSocket's handshake to allow suppressing the Origin header.
# Recent Chrome/Edge (v124+) CDP rejects WebSocket upgrade requests whose
# Origin header is non-empty AND not from a loaded chrome-extension://. The
# IXWebSocket default behavior auto-adds an Origin like "ws://host:port"
# which gets 403'd. Our CdpClient sets extraHeaders["Origin"]="" to suppress
# Origin entirely, which requires this small source patch.
set(IXWS_HANDSHAKE "${ixwebsocket_SOURCE_DIR}/ixwebsocket/IXWebSocketHandshake.cpp")
if(EXISTS "${IXWS_HANDSHAKE}")
    file(READ "${IXWS_HANDSHAKE}" IXWS_CONTENT)
    string(FIND "${IXWS_CONTENT}" "if (it.second.empty()) continue;" IXWS_PATCHED_POS)
    if(IXWS_PATCHED_POS EQUAL -1)
        string(REPLACE
            "        for (auto& it : extraHeaders)\n        {\n            ss << it.first"
            "        for (auto& it : extraHeaders)\n        {\n            if (it.second.empty()) continue;\n            ss << it.first"
            IXWS_CONTENT_NEW
            "${IXWS_CONTENT}")
        if(NOT IXWS_CONTENT_NEW STREQUAL IXWS_CONTENT)
            file(WRITE "${IXWS_HANDSHAKE}" "${IXWS_CONTENT_NEW}")
            message(STATUS "cdp-cli: patched IXWebSocket handshake to support Origin suppression")
        else()
            message(WARNING "cdp-cli: IXWebSocket patch pattern not found — file changed upstream?")
        endif()
    endif()
endif()

# CLI11 — header-only CLI parser
set(CLI11_BUILD_TESTS OFF CACHE INTERNAL "")
set(CLI11_BUILD_DOCS OFF CACHE INTERNAL "")
set(CLI11_BUILD_EXAMPLES OFF CACHE INTERNAL "")
set(CLI11_INSTALL OFF CACHE INTERNAL "")
FetchContent_Declare(
    cli11
    GIT_REPOSITORY https://github.com/CLIUtils/CLI11.git
    GIT_TAG v2.4.2
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(cli11)

# ---- The executable ----
add_executable(cdp-cli
    src/main.cpp
    src/platform.cpp
    src/discovery.cpp
    src/cdp_client.cpp
    src/browser_launcher.cpp
    src/output.cpp
    src/session.cpp
    src/cmd_runner.cpp
    src/domains/browser.cpp
    src/domains/target.cpp
    src/domains/page.cpp
    src/domains/runtime.cpp
    src/domains/network.cpp
    src/domains/dom.cpp
    src/domains/log.cpp
    src/domains/emulation.cpp
    src/domains/fetch.cpp
    src/cli/passthrough.cpp
    src/cli/lifecycle.cpp
    src/cli/interaction.cpp
)

target_include_directories(cdp-cli PRIVATE src)

target_link_libraries(cdp-cli PRIVATE
    nlohmann_json::nlohmann_json
    ixwebsocket
    CLI11::CLI11
)

# WinSock link library (IXWebSocket needs ws2_32 on Windows)
if(WIN32)
    target_link_libraries(cdp-cli PRIVATE ws2_32)
endif()

# Install (optional)
install(TARGETS cdp-cli RUNTIME DESTINATION bin)
