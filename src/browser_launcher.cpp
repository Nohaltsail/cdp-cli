// browser_launcher.cpp — find + spawn a Chrome/Edge with CDP enabled
#include "browser_launcher.hpp"

#include "http_client.hpp"

#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <random>
#include <sstream>
#include <thread>

namespace cdpcli {

namespace {

std::filesystem::path home_state_dir() {
    return expand_home("~/.cdp-cli");
}

std::filesystem::path make_temp_user_data_dir() {
    std::random_device rd;
    std::mt19937_64 gen(rd() ^ static_cast<uint64_t>(std::time(nullptr)));
    std::ostringstream oss;
    oss << "cdp-cli-profile-" << std::hex << gen() << "-" << std::this_thread::get_id();
    auto temp_dir = std::filesystem::temp_directory_path();
    auto p = temp_dir / oss.str();
    std::filesystem::create_directories(p);
    return p;
}

std::string launch_state_file_relative() {
    return "last-launch.json";
}

} // namespace

std::filesystem::path launch_state_file_path() {
    return home_state_dir() / launch_state_file_relative();
}

bool write_last_launch(const LaunchedBrowser& b) {
    try {
        auto p = launch_state_file_path();
        std::filesystem::create_directories(p.parent_path());
        nlohmann::json j = {
            {"exe_path", b.exe_path},
            {"port", b.port},
            {"pid", b.pid.to_string()},
            {"user_data_dir", b.user_data_dir.string()},
        };
        write_file(p, j.dump(2));
        return true;
    } catch (...) {
        return false;
    }
}

bool read_last_launch(LastLaunchState& out) {
    auto p = launch_state_file_path();
    if (!std::filesystem::exists(p)) return false;
    try {
        auto content = read_file(p);
        auto j = nlohmann::json::parse(content);
        out.exe_path = j.value("exe_path", "");
        out.port = j.value("port", 0);
        auto pid_str = j.value("pid", "");
        if (!pid_str.empty()) {
            try { out.pid.value = static_cast<std::remove_cv_t<decltype(out.pid.value)>>(std::stoll(pid_str)); }
            catch (...) { out.pid.value = 0; }
        }
        out.user_data_dir = j.value("user_data_dir", "");
        return true;
    } catch (...) {
        return false;
    }
}

bool clear_last_launch() {
    try {
        auto p = launch_state_file_path();
        if (std::filesystem::exists(p)) {
            std::filesystem::remove(p);
        }
        return true;
    } catch (...) {
        return false;
    }
}

LaunchedBrowser launch_browser(const LaunchOptions& opts) {
    LaunchedBrowser out;
    out.exe_path = find_browser(opts.type);
    out.port = opts.port;

    // Pick user data dir.
    if (opts.user_data_dir.empty()) {
        out.user_data_dir = make_temp_user_data_dir();
        out.owns_user_data_dir = true;
    } else {
        out.user_data_dir = opts.user_data_dir;
        std::error_code ec;
        std::filesystem::create_directories(out.user_data_dir, ec);
        out.owns_user_data_dir = false;
    }

    // Build args.
    std::vector<std::string> args;
    args.push_back("--remote-debugging-port=" + std::to_string(opts.port));
    args.push_back("--user-data-dir=" + out.user_data_dir.string());
    args.push_back("--no-first-run");
    args.push_back("--no-default-browser-check");
    args.push_back("--disable-extensions");
    args.push_back("--disable-popup-blocking");
    args.push_back("--disable-features=Translate");
    if (opts.headless) {
#if defined(_WIN32)
        // On Windows, the new headless mode may need "--headless=new".
        args.push_back("--headless=new");
#else
        args.push_back("--headless");
#endif
    }
    for (const auto& a : opts.extra_args) args.push_back(a);

    out.pid = launch_process_detached(out.exe_path, args, opts.headless);

    if (getenv("CDP_CLI_DEBUG")) {
        std::cerr << "[cdp-cli DEBUG] exe: " << out.exe_path << "\n";
        std::cerr << "[cdp-cli DEBUG] user_data_dir: " << out.user_data_dir.string() << "\n";
        std::cerr << "[cdp-cli DEBUG] args:";
        for (const auto& a : args) std::cerr << " " << a;
        std::cerr << "\n";
        std::cerr << "[cdp-cli DEBUG] pid: " << out.pid.to_string() << "\n";
    }

    // Poll the HTTP /json/version endpoint until ready or timeout.
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (std::chrono::steady_clock::now() < deadline) {
        auto r = http_get("127.0.0.1", opts.port, "/json/version", 2);
        if (r.ok()) {
            write_last_launch(out);
            return out;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    // Failed to start in time. Try to kill the process so we don't leave
    // a zombie.
    kill_process(out.pid);
    throw PlatformError("browser did not expose CDP at port " +
                        std::to_string(opts.port) +
                        " within 10 seconds (started: " + out.exe_path + ")");
}

bool shutdown_browser(Pid pid) {
    if (!pid.valid()) {
        LastLaunchState state;
        if (!read_last_launch(state) || !state.pid.valid()) {
            return false;
        }
        pid = state.pid;
    }
    bool killed = kill_process(pid);
    // Wait up to 3 seconds for the process to be gone.
    for (int i = 0; i < 30; ++i) {
        if (process_gone(pid)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    clear_last_launch();
    return killed;
}

} // namespace cdpcli
