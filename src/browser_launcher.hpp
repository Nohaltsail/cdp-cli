// browser_launcher.hpp — find and launch Chrome/Edge with --remote-debugging-port
#pragma once

#include "platform.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace cdpcli {

// Configuration for launching a browser instance for CDP.
struct LaunchOptions {
    BrowserType type = BrowserType::Auto;
    int port = 9222;
    bool headless = false;
    // Optional user data dir. If empty, a temp dir is used.
    std::filesystem::path user_data_dir;
    // Extra command-line args appended to the browser invocation.
    std::vector<std::string> extra_args;
};

// Result of a successful launch.
struct LaunchedBrowser {
    std::string exe_path;
    int port = 0;
    Pid pid{};
    std::filesystem::path user_data_dir;
    // True if we created the user_data_dir (should be cleaned up).
    bool owns_user_data_dir = false;
};

// Find + spawn a browser configured for CDP. Polls /json/version until ready.
// Throws PlatformError on any failure. On success, returns the launch info
// and writes a launch state file to ~/.cdp-cli/last-launch.json.
LaunchedBrowser launch_browser(const LaunchOptions& opts);

// Read the persisted last-launch state file. Returns false if no file exists.
struct LastLaunchState {
    std::string exe_path;
    int port = 0;
    Pid pid{};
    std::string user_data_dir;
};
bool read_last_launch(LastLaunchState& out);
bool write_last_launch(const LaunchedBrowser& b);
bool clear_last_launch();

// Shutdown a previously launched browser. Reads state file if pid is not
// passed directly. Returns true on success.
bool shutdown_browser(Pid pid);

// Path to the launch state file: ~/.cdp-cli/last-launch.json
std::filesystem::path launch_state_file_path();

} // namespace cdpcli
