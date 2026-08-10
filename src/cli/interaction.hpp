// cli/interaction.hpp — high-level interaction composites (scroll, hover, getters).
//
// These compose DOM + Input + Runtime calls into user-facing shortcuts.
// They live in cli/ (not domains/) because they span multiple CDP domains.
#pragma once

#include "../context.hpp"

#include <CLI/CLI.hpp>
#include <memory>

namespace cdpcli::cli {

void register_interaction_commands(CLI::App& app,
                                   std::shared_ptr<Context> ctx,
                                   std::shared_ptr<CommandResult> result);

} // namespace cdpcli::cli
