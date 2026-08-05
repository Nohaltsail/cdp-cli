// discovery.hpp — CDP HTTP discovery: /json/version and /json/list,
//   plus a minimal HTTP/1.1 GET client for localhost.
// Only meant for localhost plain HTTP. For real-world HTTP use a real library.
#pragma once

#include <string>
#include <vector>

namespace cdpcli {

struct HttpResponse {
    int status = 0;          // 0 if no response / network error
    std::string body;
    std::string error;       // empty on success
    bool ok() const { return status >= 200 && status < 300; }
};

// Issue a blocking HTTP/1.0 GET to http://host:port/path.
HttpResponse http_get(const std::string& host, int port,
                      const std::string& path,
                      int timeout_seconds = 5);

struct TargetInfo {
    std::string id;
    std::string type;        // "page", "background_page", "browser", etc.
    std::string title;
    std::string url;
    std::string ws_url;      // webSocketDebuggerUrl
};

// GET /json/version → returns the browser-level webSocketDebuggerUrl.
// Returns empty string on error.
std::string browser_ws_url(const std::string& host, int port);

// GET /json/list → list of page/background targets.
std::vector<TargetInfo> list_targets(const std::string& host, int port);

// Find a single target by exact id match, or by substring match on URL.
// If id_or_pattern is empty, returns the first type=="page" target.
// Returns nullptr-equivalent (empty TargetInfo) if not found.
TargetInfo find_target(const std::string& host, int port,
                       const std::string& id_or_pattern);

} // namespace cdpcli
