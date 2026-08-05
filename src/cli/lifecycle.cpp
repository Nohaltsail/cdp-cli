// cli/lifecycle.cpp — launch + shutdown command implementations.
#include "lifecycle.hpp"

#include "../browser_launcher.hpp"
#include "../output.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace cdpcli::cli {

void register_lifecycle_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                                 std::shared_ptr<CommandResult> result) {
    // launch [options] — finds + spawns a Chrome/Edge with CDP enabled.
    // Local shared_ptr named launch_browser_* to avoid shadowing the
    // cdpcli::launch_browser() function (called via fully-qualified name).
    auto launch_browser_arg = std::make_shared<std::string>("auto");
    auto launch_headless = std::make_shared<bool>(false);
    auto launch_port = std::make_shared<int>(9222);
    auto launch_profile = std::make_shared<std::string>();
    auto launch_extra = std::make_shared<std::vector<std::string>>();
    auto* launch = app.add_subcommand("launch",
        "Launch Chrome/Edge with --remote-debugging-port");
    launch->add_option("--browser,-b", *launch_browser_arg,
                       "Browser: chrome|edge|auto")->capture_default_str();
    launch->add_flag("--headless", *launch_headless, "Run headless");
    launch->add_option("--port", *launch_port, "Debug port")->capture_default_str();
    launch->add_option("--profile", *launch_profile, "User data dir (default: temp dir)");
    launch->add_option("--extra", *launch_extra,
                       "Extra args appended to browser invocation")
        ->allow_extra_args(false);
    launch->callback([ctx, result, launch_browser_arg, launch_headless, launch_port,
                      launch_profile, launch_extra]() {
        BrowserType bt = BrowserType::Auto;
        if (*launch_browser_arg == "chrome") bt = BrowserType::Chrome;
        else if (*launch_browser_arg == "edge") bt = BrowserType::Edge;
        else if (*launch_browser_arg == "auto") bt = BrowserType::Auto;
        else {
            std::cerr << "cdp-cli: invalid --browser '" << *launch_browser_arg
                      << "'. Valid: chrome|edge|auto\n";
            result->code = static_cast<int>(ExitCode::BadArgs);
            result->ran = true;
            return;
        }
        try {
            LaunchOptions opts;
            opts.type = bt;
            opts.port = *launch_port;
            opts.headless = *launch_headless;
            opts.user_data_dir = launch_profile->empty()
                ? std::filesystem::path()
                : std::filesystem::path(*launch_profile);
            opts.extra_args = *launch_extra;
            auto b = cdpcli::launch_browser(opts);
            if (ctx->format == Format::Table) {
                std::vector<std::vector<std::string>> rows;
                rows.push_back({b.exe_path, std::to_string(b.port), b.pid.to_string(),
                                b.user_data_dir.string()});
                print_table(*ctx, {"exe","port","pid","user_data_dir"}, rows);
            } else {
                nlohmann::json r = {
                    {"exe", b.exe_path},
                    {"port", b.port},
                    {"pid", b.pid.to_string()},
                    {"user_data_dir", b.user_data_dir.string()},
                };
                print(*ctx, r);
            }
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const PlatformError& e) {
            std::cerr << "cdp-cli: launch failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::ConnectionError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: launch failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // shutdown — reads last-launch.json and kills the recorded pid.
    app.add_subcommand("shutdown", "Shut down the last launched browser")
        ->callback([ctx, result]() {
            LastLaunchState state;
            if (!read_last_launch(state)) {
                std::cerr << "cdp-cli: no prior launch recorded in "
                          << launch_state_file_path().string() << "\n";
                result->code = static_cast<int>(ExitCode::NotFound);
                result->ran = true;
                return;
            }
            bool ok = shutdown_browser(state.pid);
            if (ctx->format == Format::Table) {
                std::vector<std::vector<std::string>> rows;
                rows.push_back({state.pid.to_string(), ok ? "true" : "false"});
                print_table(*ctx, {"pid","ok"}, rows);
            } else {
                nlohmann::json r = {{"pid", state.pid.to_string()}, {"ok", ok}};
                print(*ctx, r);
            }
            result->code = static_cast<int>(ExitCode::OK);
            result->ran = true;
        });
}

} // namespace cdpcli::cli
