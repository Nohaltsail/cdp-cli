// cli/passthrough.hpp — raw CDP passthrough commands (send, wait).
//
// These commands don't map to a single CDP domain — `send` reaches any
// Domain.method, and `wait` subscribes to any Domain.event. They live
// in cli/ (not domains/) because they're CLI conveniences, not domain
// wrappers.
#pragma once

#include "../context.hpp"

#include <CLI/CLI.hpp>
#include <memory>

namespace cdpcli::cli {

void register_passthrough_commands(CLI::App& app,
                                   std::shared_ptr<Context> ctx,
                                   std::shared_ptr<CommandResult> result);

} // namespace cdpcli::cli
