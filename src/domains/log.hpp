// domains/log.hpp — CDP Log domain wrapper + CLI registration (console).
//
// The `console` command group subscribes to BOTH Runtime.consoleAPICalled
// (console.log/warn/error/info from page JS) AND Log.entryAdded (browser-
// level messages). The Log domain itself only covers enable/disable/clear.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>
#include <string>

namespace cdpcli::domains {

class LogDomain : public BaseDomain {
public:
    explicit LogDomain(CdpClient& client)
        : BaseDomain(client, "Log") {}

    void enable()  { send("enable"); }
    void disable() { send("disable"); }
    void clear()   { send("clear"); }
};

void register_log_commands(CLI::App& app,
                           std::shared_ptr<Context> ctx,
                           std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
