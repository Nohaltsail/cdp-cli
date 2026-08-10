// main.cpp — cdp-cli entry point: global options + domain registration.
//
// Each CDP domain (Browser, Target, Page, Runtime, Network, DOM) is
// registered via register_X_commands() in src/domains/. CLI lifecycle
// commands (send, wait, launch, shutdown) are registered via src/cli/.
// main.cpp itself only wires up global options and delegates to those
// registration functions — no command logic lives here.
#include "cli/lifecycle.hpp"
#include "cli/interaction.hpp"
#include "cli/passthrough.hpp"
#include "context.hpp"
#include "domains/browser.hpp"
#include "domains/dom.hpp"
#include "domains/emulation.hpp"
#include "domains/fetch.hpp"
#include "domains/log.hpp"
#include "domains/network.hpp"
#include "domains/page.hpp"
#include "domains/runtime.hpp"
#include "domains/target.hpp"
#include "output.hpp"

#include <CLI/CLI.hpp>

#include <iostream>
#include <memory>
#include <string>

int main(int argc, char** argv) {
    CLI::App app{"cdp-cli — Chrome DevTools Protocol CLI for Chrome/Edge"};
    app.set_version_flag("--version", "cdp-cli 0.1.0\n");
    app.require_subcommand(0, 1);

    auto ctx = std::make_shared<cdpcli::Context>();
    auto result = std::make_shared<cdpcli::CommandResult>();

    // --- Connection options ---
    app.add_option("--host", ctx->host, "CDP endpoint host")
        ->capture_default_str()->group("Connection");
    app.add_option("--port", ctx->port, "CDP endpoint port")
        ->capture_default_str()->group("Connection");
    app.add_option("-t,--target", ctx->target_spec,
                   "Target id or URL substring (default: first page target)")
        ->group("Connection");

    // --- Output options ---
    // --format is validated and applied to ctx->format DURING parse via
    // each(), so subcommand callbacks (which fire during parse) see the
    // user's chosen format rather than the default.
    std::string fmt = "table";
    app.add_option("-f,--format", fmt, "Output format: table|json|yaml")
        ->capture_default_str()->group("Output")
        ->check(CLI::IsMember({"table", "json", "yaml"}))
        ->each([&ctx](std::string val) -> std::string {
            ctx->format = cdpcli::parse_format(val, nullptr);
            return {};
        });
    app.add_flag("--pretty", ctx->pretty, "Pretty-print JSON/YAML output")
        ->group("Output");
    app.add_flag("-v,--verbose", ctx->verbose, "Verbose logging on stderr")
        ->group("Output");

    // --- Domain command registration ---
    // To add a new CDP domain: create src/domains/<name>.{hpp,cpp}, add the
    // .cpp to CMakeLists.txt, and add one register_<name>_commands() call
    // here. See README "Adding a new CDP domain" for details.
    cdpcli::domains::register_browser_commands(app, ctx, result);
    cdpcli::domains::register_target_commands(app, ctx, result);
    cdpcli::domains::register_page_commands(app, ctx, result);
    cdpcli::domains::register_runtime_commands(app, ctx, result);
    cdpcli::domains::register_network_commands(app, ctx, result);
    cdpcli::domains::register_dom_commands(app, ctx, result);
    cdpcli::domains::register_log_commands(app, ctx, result);
    cdpcli::domains::register_emulation_commands(app, ctx, result);
    cdpcli::domains::register_fetch_commands(app, ctx, result);

    // --- CLI lifecycle command registration ---
    cdpcli::cli::register_passthrough_commands(app, ctx, result);
    cdpcli::cli::register_lifecycle_commands(app, ctx, result);
    cdpcli::cli::register_interaction_commands(app, ctx, result);

    // --- Parse + dispatch ---
    try {
        CLI11_PARSE(app, argc, argv);
    } catch (const CLI::ParseError& e) {
        return app.exit(e);
    }

    // A registered subcommand callback ran and wrote its exit code to
    // result->code; return it directly.
    if (result->ran) {
        return result->code;
    }

    // No subcommand selected — print help and exit 0.
    std::cout << app.help("", CLI::AppFormatMode::Normal);
    return static_cast<int>(cdpcli::ExitCode::OK);
}
