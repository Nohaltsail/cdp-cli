// commands.hpp — high-level command implementations for cdp-cli
#pragma once

#include "browser_launcher.hpp"
#include "cdp_client.hpp"
#include "context.hpp"
#include "discovery.hpp"
#include "output.hpp"

#include <nlohmann/json.hpp>
#include <filesystem>
#include <string>
#include <vector>

namespace cdpcli {

// Command implementations. Each returns an int (exit code) and writes its
// output to stdout via the formatter from `ctx`.
} // namespace cdpcli
