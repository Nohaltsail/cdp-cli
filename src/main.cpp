// main.cpp — cdp-cli CLI11 entry point, command dispatch.
//
// Hybrid state during Batch 2 migration: the `version` subcommand uses the
// new registration pattern (register_browser_commands), all other commands
// still use the legacy inline dispatch below. Each subsequent migration task
// converts one more command group to the registration pattern and removes
// its legacy dispatch block.
#include "browser_launcher.hpp"
#include "commands.hpp"
#include "context.hpp"
#include "domains/browser.hpp"
#include "output.hpp"
#include "platform.hpp"

#include <CLI/CLI.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <exception>
#include <iostream>
#include <memory>
#include <string>

namespace {

using cdpcli::BrowserType;
using cdpcli::Context;
using cdpcli::ExitCode;
using cdpcli::parse_format;

// Legacy run_command: try/catch wrapper for inline-dispatch commands still
// living in commands.cpp. New domain commands use run_cmd (in cmd_runner.hpp)
// and don't go through this path.
int run_command(const Context& ctx,
                const std::function<int(const Context&)>& fn) {
    try {
        return fn(ctx);
    } catch (const cdpcli::CdpError& e) {
        std::cerr << "cdp-cli: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    } catch (const cdpcli::PlatformError& e) {
        std::cerr << "cdp-cli: " << e.what() << "\n";
        return static_cast<int>(ExitCode::ConnectionError);
    } catch (const std::exception& e) {
        std::cerr << "cdp-cli: " << e.what() << "\n";
        return static_cast<int>(ExitCode::IOError);
    }
}

} // namespace

int main(int argc, char** argv) {
    CLI::App app{"cdp-cli — Chrome DevTools Protocol CLI for Chrome/Edge"};
    app.set_version_flag("--version", "cdp-cli 0.1.0\n");
    app.require_subcommand(0, 1);

    auto ctx = std::make_shared<Context>();
    auto result = std::make_shared<cdpcli::CommandResult>();

    app.add_option("--host", ctx->host, "CDP endpoint host")
        ->capture_default_str()->group("Connection");
    app.add_option("--port", ctx->port, "CDP endpoint port")
        ->capture_default_str()->group("Connection");
    app.add_option("-t,--target", ctx->target_spec,
                   "Target id or URL substring (default: first page target)")
        ->group("Connection");

    // --format: validated and applied to ctx->format DURING parse via each(),
    // so subcommand callbacks (which fire during parse) see the correct value.
    std::string fmt = "table";
    app.add_option("-f,--format", fmt, "Output format: table|json|yaml")
        ->capture_default_str()->group("Output")
        ->check(CLI::IsMember({"table", "json", "yaml"}))
        ->each([&ctx](std::string val) -> std::string {
            // check() already rejected invalid values; safe to parse unconditionally.
            ctx->format = parse_format(val, nullptr);
            return {};
        });
    app.add_flag("--pretty", ctx->pretty, "Pretty-print JSON/YAML output")
        ->group("Output");
    app.add_flag("-v,--verbose", ctx->verbose, "Verbose logging on stderr")
        ->group("Output");

    // ----------------------------------------------------------------------
    // New pattern: domain registration (version subcommand via browser domain)
    // ----------------------------------------------------------------------
    cdpcli::domains::register_browser_commands(app, ctx, result);

    // ----------------------------------------------------------------------
    // tabs (group) — legacy dispatch, still in commands.cpp
    // ----------------------------------------------------------------------
    auto* tabs = app.add_subcommand("tabs", "List and operate on browser targets");
    auto* tabs_list = tabs->add_subcommand("list", "List all targets");
    tabs_list->alias("ls");
    std::string new_url;
    auto* tabs_new = tabs->add_subcommand("new", "Open a new tab/window");
    tabs_new->add_option("url", new_url, "Initial URL")->required();
    std::string close_id;
    auto* tabs_close = tabs->add_subcommand("close", "Close a target by id");
    tabs_close->add_option("targetId", close_id, "Target id")->required();
    std::string activate_id;
    auto* tabs_activate = tabs->add_subcommand("activate",
                                                "Activate (focus) a target");
    tabs_activate->add_option("targetId", activate_id, "Target id")->required();
    tabs->require_subcommand(0, 1);

    // navigate
    std::string nav_url; int nav_timeout = 30;
    auto* nav = app.add_subcommand("navigate", "Navigate the active target to a URL");
    nav->add_option("url", nav_url, "Destination URL")->required();
    nav->add_option("--timeout", nav_timeout, "Load timeout (seconds)")->capture_default_str();

    // reload
    bool reload_ignore_cache = false;
    auto* reload = app.add_subcommand("reload", "Reload the active page");
    reload->add_flag("--ignore-cache", reload_ignore_cache, "Bypass the cache on reload");

    // eval
    std::string eval_expr;
    auto* ev = app.add_subcommand("eval", "Evaluate a JavaScript expression");
    ev->add_option("expression", eval_expr, "JavaScript to evaluate")->required();

    // screenshot
    std::string shot_out, shot_format = "png"; int shot_quality = 80; bool shot_fullpage = false;
    auto* shot = app.add_subcommand("screenshot", "Capture a screenshot of the page");
    shot->add_option("--out,-o", shot_out, "Output file path (omit for stdout)");
    shot->add_option("--format", shot_format, "Image format: png|jpeg")->capture_default_str();
    shot->add_option("--quality", shot_quality, "JPEG quality 1-100 (jpeg only)")->capture_default_str();
    shot->add_flag("--fullpage", shot_fullpage, "Capture beyond the viewport (whole page)");

    // pdf
    std::string pdf_out, pdf_format = "A4"; bool pdf_landscape = false;
    auto* pdf_cmd = app.add_subcommand("pdf", "Print the page to PDF");
    pdf_cmd->add_option("--out,-o", pdf_out, "Output file path (omit for stdout)");
    pdf_cmd->add_flag("--landscape", pdf_landscape, "Landscape orientation");
    pdf_cmd->add_option("--paper-format", pdf_format, "Paper format: A4|Letter|...")->capture_default_str();

    // cookies (group)
    auto* cookies = app.add_subcommand("cookies", "Get/set/clear cookies");
    std::string cookies_domain;
    auto* cookies_get = cookies->add_subcommand("get", "List cookies");
    cookies_get->add_option("--domain,-d", cookies_domain, "Filter cookies by domain substring");
    std::string set_name, set_value, set_domain, set_path;
    auto* cookies_set = cookies->add_subcommand("set", "Set a cookie");
    cookies_set->add_option("name", set_name, "Cookie name")->required();
    cookies_set->add_option("value", set_value, "Cookie value")->required();
    cookies_set->add_option("--domain,-d", set_domain, "Cookie domain");
    cookies_set->add_option("--path", set_path, "Cookie path");
    cookies->add_subcommand("clear", "Delete all cookies");
    cookies->require_subcommand(0, 1);

    // click
    std::string click_selector;
    auto* click = app.add_subcommand("click",
        "Click the first element matching a CSS selector");
    click->add_option("selector", click_selector, "CSS selector")->required();

    // wait
    std::string wait_event; int wait_timeout = 60;
    auto* wait = app.add_subcommand("wait", "Block until a CDP event fires");
    wait->add_option("event", wait_event, "Event name (Domain.event)")->required();
    wait->add_option("--timeout", wait_timeout, "Timeout in seconds")->capture_default_str();

    // send (raw passthrough)
    std::string send_method, send_params;
    auto* send_cmd = app.add_subcommand("send",
        "Send an arbitrary CDP method (raw passthrough)");
    send_cmd->add_option("method", send_method, "Domain.method")->required();
    send_cmd->add_option("params", send_params, "JSON literal, @file.json or - for stdin");

    // launch
    std::string launch_browser = "auto"; bool launch_headless = false;
    int launch_port = 9222; std::string launch_profile;
    std::vector<std::string> launch_extra;
    auto* launch = app.add_subcommand("launch",
        "Launch Chrome/Edge with --remote-debugging-port");
    launch->add_option("--browser,-b", launch_browser,
                       "Browser: chrome|edge|auto")->capture_default_str();
    launch->add_flag("--headless", launch_headless, "Run headless");
    launch->add_option("--port", launch_port, "Debug port")->capture_default_str();
    launch->add_option("--profile", launch_profile, "User data dir (default: temp dir)");
    launch->add_option("--extra", launch_extra,
                       "Extra args appended to browser invocation")
        ->allow_extra_args(false);

    // shutdown
    app.add_subcommand("shutdown", "Shut down the last launched browser");

    // ----------------------------------------------------------------------
    // Parse
    // ----------------------------------------------------------------------
    try {
        CLI11_PARSE(app, argc, argv);
    } catch (const CLI::ParseError& e) {
        return app.exit(e);
    }

    // If a registered-domain subcommand fired, its callback already wrote
    // exit code to result; return it without running legacy dispatch.
    if (result->ran) {
        return result->code;
    }

    // Legacy inline dispatch for commands still in commands.cpp.
    auto got = [&](CLI::App* sub) -> bool { return sub->parsed(); };

    if (got(tabs_list)) {
        return run_command(*ctx, [](const Context& c) { return cmd_tabs_list(c); });
    }
    if (got(tabs_new)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_tabs_new(c, new_url);
        });
    }
    if (got(tabs_close)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_tabs_close(c, close_id);
        });
    }
    if (got(tabs_activate)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_tabs_activate(c, activate_id);
        });
    }
    if (got(nav)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_navigate(c, nav_url, std::chrono::seconds(nav_timeout));
        });
    }
    if (got(reload)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_reload(c, reload_ignore_cache);
        });
    }
    if (got(ev)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_eval(c, eval_expr);
        });
    }
    if (got(shot)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_screenshot(c, shot_out, shot_format, shot_quality,
                                  shot_fullpage);
        });
    }
    if (got(pdf_cmd)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_pdf(c, pdf_out, pdf_landscape, pdf_format);
        });
    }
    if (got(cookies_get)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_cookies_get(c, cookies_domain);
        });
    }
    if (got(cookies_set)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_cookies_set(c, set_name, set_value, set_domain, set_path);
        });
    }
    if (got(cookies->get_subcommand("clear"))) {
        return run_command(*ctx, [](const Context& c) { return cmd_cookies_clear(c); });
    }
    if (got(click)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_click(c, click_selector);
        });
    }
    if (got(wait)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_wait(c, wait_event, std::chrono::seconds(wait_timeout));
        });
    }
    if (got(send_cmd)) {
        return run_command(*ctx, [&](const Context& c) {
            return cmd_send(c, send_method, send_params);
        });
    }
    if (got(launch)) {
        BrowserType bt = BrowserType::Auto;
        if (launch_browser == "chrome") bt = BrowserType::Chrome;
        else if (launch_browser == "edge") bt = BrowserType::Edge;
        else if (launch_browser == "auto") bt = BrowserType::Auto;
        else {
            std::cerr << "cdp-cli: invalid --browser '" << launch_browser
                      << "'. Valid: chrome|edge|auto\n";
            return static_cast<int>(ExitCode::BadArgs);
        }
        return run_command(*ctx, [&](const Context& c) {
            std::filesystem::path profile = launch_profile.empty()
                                             ? std::filesystem::path()
                                             : std::filesystem::path(launch_profile);
            return cmd_launch(c, bt, launch_port, launch_headless, profile,
                              launch_extra);
        });
    }
    if (got(app.get_subcommand("shutdown"))) {
        return run_command(*ctx, [](const Context& c) { return cmd_shutdown(c); });
    }

    // No subcommand selected — print help and exit 0.
    std::cout << app.help("", CLI::AppFormatMode::Normal);
    return static_cast<int>(ExitCode::OK);
}
