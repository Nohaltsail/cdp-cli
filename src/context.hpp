// context.hpp — global CLI context shared across all subcommand callbacks.
#pragma once

#include <string>

namespace cdpcli {

// Output format selection. Lives here (not in output.hpp) to avoid a
// circular include: output.hpp needs Format for OutputFormatter, and
// Context below needs Format too — so defining it here breaks the cycle.
enum class Format { Table, Json, Yaml };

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

// Exit codes used by all command implementations and main.cpp.
enum class ExitCode : int {
    OK = 0,
    BadArgs = 1,
    ConnectionError = 2,
    CdpMethodError = 3,
    Timeout = 4,
    NotFound = 5,
    IOError = 6,
};

// Shared state between main.cpp and subcommand callbacks. Each subcommand
// callback writes its exit code here; main reads it after CLI11_PARSE.
struct CommandResult {
    int code = 0;
    bool ran = false;
};

} // namespace cdpcli
