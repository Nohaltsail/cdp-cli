// session.cpp — connection lifecycle implementation
#include "session.hpp"

#include "discovery.hpp"

#include <chrono>
#include <cstring>
#include <iostream>
#include <string>

namespace cdpcli {

std::string normalize_ws_url(const std::string& url) {
    static const char* kRawLocal = "ws://127.0.0.1";
    static const size_t kRawLocalLen = std::strlen(kRawLocal);
    if (url.rfind(kRawLocal, 0) == 0) {
        std::string out = url;
        out.replace(0, kRawLocalLen, "ws://localhost");
        return out;
    }
    return url;
}

std::unique_ptr<CdpClient> connect_to_page(const Context& ctx,
                                           bool enable_page_domain) {
    auto target = find_target(ctx.host, ctx.port, ctx.target_spec);
    if (target.ws_url.empty()) {
        throw CdpError("no CDP page target found" +
                       (ctx.target_spec.empty() ? "" :
                        " matching: " + ctx.target_spec));
    }
    std::string ws_url = normalize_ws_url(target.ws_url);
    if (ctx.verbose) {
        std::cerr << "[cdp-cli] connecting to page target: " << target.url
                  << " (" << target.id << ") ws=" << ws_url << "\n";
    }
    auto client = std::make_unique<CdpClient>(ws_url);
    ConnectOptions co;
    co.timeout = std::chrono::seconds(5);
    if (!client->connect(co)) {
        throw CdpError("cannot connect to WebSocket: " + ws_url);
    }
    if (enable_page_domain) {
        client->send("Page.enable");
    }
    return client;
}

std::unique_ptr<CdpClient> connect_to_browser(const Context& ctx) {
    auto url = browser_ws_url(ctx.host, ctx.port);
    if (url.empty()) {
        throw CdpError("browser endpoint not reachable at " + ctx.host + ":" +
                       std::to_string(ctx.port));
    }
    std::string url_local = normalize_ws_url(url);
    if (ctx.verbose) {
        std::cerr << "[cdp-cli] connecting to browser endpoint: " << url_local << "\n";
    }
    auto client = std::make_unique<CdpClient>(url_local);
    ConnectOptions co;
    co.timeout = std::chrono::seconds(5);
    if (!client->connect(co)) {
        throw CdpError("cannot connect to browser WebSocket: " + url_local);
    }
    return client;
}

} // namespace cdpcli
