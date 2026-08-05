// domains/browser.hpp — CDP Browser domain wrapper + CLI registration.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>

namespace cdpcli::domains {

class BrowserDomain : public BaseDomain {
public:
    explicit BrowserDomain(CdpClient& client)
        : BaseDomain(client, "Browser") {}

    nlohmann::json get_version() { return send("getVersion"); }
    nlohmann::json close()       { return send("close"); }
    nlohmann::json crash()       { return send("crash"); }
};

// Register the `version` subcommand (Browser.getVersion).
void register_browser_commands(CLI::App& app,
                               std::shared_ptr<Context> ctx,
                               std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
