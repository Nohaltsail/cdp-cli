// cli/lifecycle.hpp — browser launch/shutdown commands (no CDP).
//
// These commands don't talk to the CDP WebSocket at all — launch spawns a
// local browser process, shutdown kills the previously-launched one. They
// live in cli/ (not domains/) because there's no CDP domain involved.
#pragma once

#include "../context.hpp"
#include "../platform.hpp"

#include <CLI/CLI.hpp>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace cdpcli::cli {

void register_lifecycle_commands(CLI::App& app,
                                  std::shared_ptr<Context> ctx,
                                  std::shared_ptr<CommandResult> result);

} // namespace cdpcli::cli
