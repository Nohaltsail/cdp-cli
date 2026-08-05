// cmd_runner.hpp — eliminates per-command try/catch + print boilerplate.
//
// Every domain command previously repeated this 12-line template:
//   try { connect → send → if(table) print_table else print; return OK }
//   catch (CdpError) { cerr; return CdpMethodError; }
//   catch (PlatformError) { cerr; return ConnectionError; }
//   catch (std::exception) { cerr; return IOError; }
// run_cmd centralizes it. Callers pass a lambda that builds the client and
// calls the domain method; run_cmd handles errors + output + exit codes.
//
// TableSpec makes table layouts declarative — headers + per-row extractors,
// with optional array_field for results that are arrays of homogeneous objs.
#pragma once

#include "context.hpp"
#include "errors.hpp"

#include <nlohmann/json.hpp>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cdpcli {

// Describes how to render a JSON result as a table.
// `headers` and `extractors` must have the same length.
// `array_field`:
//   - "" (default): single row; each extractor receives the result object
//   - otherwise: iterate result[array_field]; each extractor receives one element
struct TableSpec {
    std::vector<std::string> headers;
    std::vector<std::function<std::string(const nlohmann::json&)>> extractors;
    std::string array_field = {};
};

// Run a command implementation. Calls fn() to produce the CDP result, then:
//   - on CdpError → stderr + CdpMethodError
//   - on PlatformError → stderr + ConnectionError
//   - on std::exception → stderr + IOError
//   - on success: if format==Table && table.has_value() render table; else print JSON.
// `method_name` is used in error messages (e.g. "Page.navigate").
int run_cmd(const Context& ctx,
            const std::string& method_name,
            std::function<nlohmann::json()> fn,
            std::optional<TableSpec> table = std::nullopt);

} // namespace cdpcli
