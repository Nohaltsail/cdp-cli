// http_client.cpp — minimal blocking HTTP/1.0 GET for localhost CDP discovery.
#include "http_client.hpp"

#include <nlohmann/json.hpp>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>

#if defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <winsock2.h>
#  include <ws2tcpip.h>
using socket_t = SOCKET;
static constexpr socket_t kInvalidSocket = INVALID_SOCKET;
static int close_socket(socket_t s) { return ::closesocket(s); }
static int socket_error() { return static_cast<int>(::WSAGetLastError()); }
#else
#  include <sys/socket.h>
#  include <sys/types.h>
#  include <netinet/in.h>
#  include <arpa/inet.h>
#  include <netdb.h>
#  include <unistd.h>
#  include <errno.h>
using socket_t = int;
static constexpr socket_t kInvalidSocket = -1;
static int close_socket(socket_t s) { return ::close(s); }
static int socket_error() { return errno; }
#endif

namespace cdpcli {

namespace {

struct WinSockLifecycle {
#if defined(_WIN32)
    bool initialized = false;
    WinSockLifecycle() {
        WSADATA data{};
        if (::WSAStartup(MAKEWORD(2, 2), &data) == 0) initialized = true;
    }
    ~WinSockLifecycle() {
        if (initialized) ::WSACleanup();
    }
#else
    WinSockLifecycle() = default;
    ~WinSockLifecycle() = default;
#endif
};

// Per-process winsock init guard.
WinSockLifecycle& lifecycle() {
    static WinSockLifecycle s;
    return s;
}

// Set a socket receive timeout in seconds.
void set_recv_timeout(socket_t s, int seconds) {
#if defined(_WIN32)
    DWORD ms = static_cast<DWORD>(seconds) * 1000;
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof(ms));
#else
    struct timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
}

} // namespace

HttpResponse http_get(const std::string& host, int port,
                      const std::string& path, int timeout_seconds) {
    HttpResponse out;
    lifecycle();

    struct in_addr addr;
    socket_t sock = kInvalidSocket;

    sock = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == kInvalidSocket) {
        out.error = std::string("socket() failed: ") + std::to_string(socket_error());
        return out;
    }
    set_recv_timeout(sock, timeout_seconds);

    unsigned long target_ip = static_cast<unsigned long>(INADDR_NONE);
    if (::inet_pton(AF_INET, host.c_str(), &addr) == 1) {
        target_ip = addr.s_addr;
    } else {
        struct addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        struct addrinfo* result = nullptr;
        if (::getaddrinfo(host.c_str(), nullptr, &hints, &result) == 0) {
            for (struct addrinfo* p = result; p != nullptr; p = p->ai_next) {
                if (p->ai_family == AF_INET) {
                    auto* sa = reinterpret_cast<struct sockaddr_in*>(p->ai_addr);
                    target_ip = sa->sin_addr.s_addr;
                    break;
                }
            }
            ::freeaddrinfo(result);
        }
    }
    if (target_ip == static_cast<unsigned long>(INADDR_NONE)) {
        out.error = "cannot resolve host: " + host;
        close_socket(sock);
        return out;
    }

    struct sockaddr_in server{};
    server.sin_family = AF_INET;
    server.sin_port = htons(static_cast<uint16_t>(port));
    server.sin_addr.s_addr = target_ip;

    if (::connect(sock, reinterpret_cast<struct sockaddr*>(&server), sizeof(server)) != 0) {
        int err = socket_error();
        out.error = "connect(" + host + ":" + std::to_string(port) +
                    ") failed: " + std::to_string(err);
        close_socket(sock);
        return out;
    }

    std::string request = "GET " + path + " HTTP/1.1\r\n"
                          "Host: " + host + ":" + std::to_string(port) + "\r\n"
                          "Accept: application/json\r\n"
                          "Connection: close\r\n"
                          "User-Agent: cdp-cli/0.1\r\n"
                          "\r\n";

    const char* p = request.c_str();
    size_t remaining = request.size();
    while (remaining > 0) {
#if defined(_WIN32)
        int sent = ::send(sock, p, static_cast<int>(remaining), 0);
        if (sent == SOCKET_ERROR) {
            out.error = "send() failed: " + std::to_string(socket_error());
            close_socket(sock);
            return out;
        }
#else
        ssize_t sent = ::send(sock, p, remaining, 0);
        if (sent < 0) {
            out.error = std::string("send() failed: ") + std::to_string(socket_error());
            close_socket(sock);
            return out;
        }
#endif
        p += sent;
        remaining -= static_cast<size_t>(sent);
    }

    std::string response;
    char buf[8192];
    for (;;) {
#if defined(_WIN32)
        int r = ::recv(sock, buf, sizeof(buf), 0);
        if (r == 0) break;
        if (r == SOCKET_ERROR) break;
        response.append(buf, static_cast<size_t>(r));
#else
        ssize_t r = ::recv(sock, buf, sizeof(buf), 0);
        if (r == 0) break;
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        response.append(buf, static_cast<size_t>(r));
#endif
    }
    close_socket(sock);

    if (std::getenv("CDP_CLI_DEBUG") != nullptr) {
        std::fprintf(stderr,
                     "[cdp-cli DEBUG] http_get(%s:%d%s) → resp_len=%zu error='%s'\n",
                     host.c_str(), port, path.c_str(), response.size(),
                     out.error.c_str());
        if (!response.empty()) {
            std::fprintf(stderr, "[cdp-cli DEBUG] response (first 500): %.500s\n",
                         response.c_str());
        }
    }

    auto first_eol = response.find("\r\n");
    if (first_eol == std::string::npos) {
        first_eol = response.find('\n');
    }
    if (first_eol == std::string::npos) {
        out.error = "invalid HTTP response: no status line";
        return out;
    }
    std::string status_line = response.substr(0, first_eol);
    auto sp1 = status_line.find(' ');
    if (sp1 == std::string::npos) {
        out.error = "invalid status line: " + status_line;
        return out;
    }
    auto sp2 = status_line.find(' ', sp1 + 1);
    std::string code_str = (sp2 == std::string::npos)
                           ? status_line.substr(sp1 + 1)
                           : status_line.substr(sp1 + 1, sp2 - sp1 - 1);
    try {
        out.status = std::stoi(code_str);
    } catch (...) {
        out.error = "invalid status code: " + code_str;
        return out;
    }

    std::size_t header_end = std::string::npos;
    std::size_t body_skip = 0;
    auto p1 = response.find("\r\n\r\n");
    if (p1 != std::string::npos) {
        header_end = p1;
        body_skip = 4;
    } else {
        auto p2 = response.find("\n\n");
        if (p2 != std::string::npos) {
            header_end = p2;
            body_skip = 2;
        }
    }
    if (header_end == std::string::npos) {
        out.error = "no body separator";
        return out;
    }
    out.body = response.substr(header_end + body_skip);
    return out;
}

// ---------------------------------------------------------------------------

std::string browser_ws_url(const std::string& host, int port) {
    auto r = http_get(host, port, "/json/version");
    if (!r.ok()) return {};
    try {
        auto j = nlohmann::json::parse(r.body);
        return j.value("webSocketDebuggerUrl", std::string{});
    } catch (...) {
        return {};
    }
}

std::vector<TargetInfo> list_targets(const std::string& host, int port) {
    std::vector<TargetInfo> out;
    auto r = http_get(host, port, "/json/list");
    if (!r.ok()) return out;
    try {
        auto j = nlohmann::json::parse(r.body);
        if (!j.is_array()) return out;
        for (const auto& el : j) {
            TargetInfo t;
            t.id = el.value("id", "");
            t.type = el.value("type", "");
            t.title = el.value("title", "");
            t.url = el.value("url", "");
            t.ws_url = el.value("webSocketDebuggerUrl", "");
            out.push_back(std::move(t));
        }
    } catch (...) {
        // malformed JSON — return whatever we have.
    }
    return out;
}

TargetInfo find_target(const std::string& host, int port,
                       const std::string& id_or_pattern) {
    auto targets = list_targets(host, port);
    if (id_or_pattern.empty()) {
        for (const auto& t : targets) {
            if (t.type == "page") return t;
        }
        if (!targets.empty()) return targets.front();
        return {};
    }
    for (const auto& t : targets) {
        if (t.id == id_or_pattern) return t;
    }
    for (const auto& t : targets) {
        if (t.url.find(id_or_pattern) != std::string::npos) {
            return t;
        }
    }
    return {};
}

} // namespace cdpcli
