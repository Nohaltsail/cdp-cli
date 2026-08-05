// domains/target.hpp — CDP Target domain wrapper + CLI registration.
// Also handles `tabs list` which is HTTP /json/list (not a CDP method).
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>

namespace cdpcli::domains {

class TargetDomain : public BaseDomain {
public:
    explicit TargetDomain(CdpClient& client)
        : BaseDomain(client, "Target") {}

    nlohmann::json create_target(const std::string& url) {
        return send("createTarget", {{"url", url}});
    }
    nlohmann::json close_target(const std::string& target_id) {
        return send("closeTarget", {{"targetId", target_id}});
    }
    nlohmann::json activate_target(const std::string& target_id) {
        return send("activateTarget", {{"targetId", target_id}});
    }
};

void register_target_commands(CLI::App& app,
                              std::shared_ptr<Context> ctx,
                              std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
