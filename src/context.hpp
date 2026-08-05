// context.hpp — global CLI context shared across all subcommand callbacks.
#pragma once

#include "output.hpp"

#include <string>

namespace cdpcli {

// Per-invocation configuration. Filled by main.cpp from CLI11 global
// options before any subcommand callback runs; subcommands read but do
// not mutate it.
struct Context {
    std::string host = "127.0.0.1";
    int port = 9222;
    std::string target_spec;   // "" = first page; otherwise id or url-substring
    Format format = Format::Table;
    bool pretty = true;
    bool verbose = false;
};

} // namespace cdpcli
