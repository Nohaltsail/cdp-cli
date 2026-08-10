// domains/network.hpp — CDP Network domain wrapper + CLI registration.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>
#include <string>

namespace cdpcli::domains {

class NetworkDomain : public BaseDomain {
public:
    explicit NetworkDomain(CdpClient& client)
        : BaseDomain(client, "Network") {}

    nlohmann::json get_all_cookies() { return send("getAllCookies"); }
    nlohmann::json set_cookie(const std::string& name, const std::string& value,
                              const std::string& domain, const std::string& path) {
        nlohmann::json params = {{"name", name}, {"value", value}};
        if (!domain.empty()) params["domain"] = domain;
        if (!path.empty())   params["path"] = path;
        params["httpOnly"] = false;
        params["secure"] = false;
        return send("setCookie", params);
    }
    nlohmann::json clear_browser_cookies() { return send("clearBrowserCookies"); }
    void enable() { send("enable"); }
    void disable() { send("disable"); }
    nlohmann::json get_response_body(const std::string& request_id) {
        return send("getResponseBody", {{"requestId", request_id}});
    }
};

void register_network_commands(CLI::App& app,
                               std::shared_ptr<Context> ctx,
                               std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
