// domains/runtime.hpp — CDP Runtime domain wrapper + CLI registration.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>
#include <string>

namespace cdpcli::domains {

class RuntimeDomain : public BaseDomain {
public:
    explicit RuntimeDomain(CdpClient& client)
        : BaseDomain(client, "Runtime") {}

    nlohmann::json evaluate(const std::string& expression) {
        return send("evaluate", {
            {"expression", expression},
            {"returnByValue", true},
            {"awaitPromise", true},
            {"userGesture", true},
        });
    }
};

void register_runtime_commands(CLI::App& app,
                               std::shared_ptr<Context> ctx,
                               std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
