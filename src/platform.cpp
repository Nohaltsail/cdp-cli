// platform.cpp — cross-platform process / path helpers implementation
#include "platform.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#  include <process.h>
#  include <shlobj.h>
#else
#  include <sys/types.h>
#  include <sys/wait.h>
#  include <unistd.h>
#  include <signal.h>
#  include <stdlib.h>
#endif

namespace cdpcli {

std::string Pid::to_string() const {
    std::ostringstream oss;
    oss << value;
    return oss.str();
}

// ---------------------------------------------------------------------------
// find_browser
// ---------------------------------------------------------------------------

namespace {

bool file_executable(const std::filesystem::path& p) {
    std::error_code ec;
    if (!std::filesystem::exists(p, ec)) return false;
#if defined(_WIN32)
    // On Windows, just checking existence is enough; extensions imply executability.
    return true;
#else
    auto perms = std::filesystem::status(p, ec).permissions();
    return (perms & (std::filesystem::perms::owner_exec |
                     std::filesystem::perms::group_exec |
                     std::filesystem::perms::others_exec)) != std::filesystem::perms::none;
#endif
}

std::string find_chrome_platform() {
#if defined(_WIN32)
    const char* candidates[] = {
        "C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe",
        "C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe"
    };
    for (auto* c : candidates) {
        std::filesystem::path p(c);
        if (file_executable(p)) return p.string();
    }
    return {};
#elif defined(__APPLE__)
    const char* candidates[] = {
        "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
    };
    for (auto* c : candidates) {
        std::filesystem::path p(c);
        if (file_executable(p)) return p.string();
    }
    return {};
#else
    const char* names[] = {
        "google-chrome-stable",
        "google-chrome",
        "chromium-browser",
        "chromium"
    };
    for (auto* n : names) {
        // Use shell `which` since /usr/bin/which is portable enough.
        std::string cmd = "which ";
        cmd += n;
        cmd += " 2>/dev/null";
        std::unique_ptr<FILE, decltype(&pclose)> pipe(popen(cmd.c_str(), "r"), &pclose);
        if (!pipe) continue;
        std::array<char, 4096> buf{};
        if (fgets(buf.data(), static_cast<int>(buf.size()), pipe.get()) != nullptr) {
            std::string out(buf.data());
            // strip trailing newline
            while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
            if (!out.empty() && file_executable(out)) return out;
        }
    }
    return {};
#endif
}

std::string find_edge_platform() {
#if defined(_WIN32)
    const char* candidates[] = {
        "C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
        "C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe"
    };
    for (auto* c : candidates) {
        std::filesystem::path p(c);
        if (file_executable(p)) return p.string();
    }
    return {};
#elif defined(__APPLE__)
    const char* candidates[] = {
        "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge"
    };
    for (auto* c : candidates) {
        std::filesystem::path p(c);
        if (file_executable(p)) return p.string();
    }
    return {};
#else
    const char* names[] = { "microsoft-edge", "microsoft-edge-stable" };
    for (auto* n : names) {
        std::string cmd = "which ";
        cmd += n;
        cmd += " 2>/dev/null";
        std::unique_ptr<FILE, decltype(&pclose)> pipe(popen(cmd.c_str(), "r"), &pclose);
        if (!pipe) continue;
        std::array<char, 4096> buf{};
        if (fgets(buf.data(), static_cast<int>(buf.size()), pipe.get()) != nullptr) {
            std::string out(buf.data());
            while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
            if (!out.empty() && file_executable(out)) return out;
        }
    }
    return {};
#endif
}

} // namespace

std::string find_browser(BrowserType type) {
    switch (type) {
        case BrowserType::Chrome: {
            auto p = find_chrome_platform();
            if (p.empty()) throw PlatformError("Google Chrome not found on this system");
            return p;
        }
        case BrowserType::Edge: {
            auto p = find_edge_platform();
            if (p.empty()) throw PlatformError("Microsoft Edge not found on this system");
            return p;
        }
        case BrowserType::Auto: {
            auto chrome = find_chrome_platform();
            if (!chrome.empty()) return chrome;
            auto edge = find_edge_platform();
            if (!edge.empty()) return edge;
            throw PlatformError("Neither Google Chrome nor Microsoft Edge was found");
        }
    }
    throw PlatformError("Invalid BrowserType");
}

// ---------------------------------------------------------------------------
// launch_process_detached
// ---------------------------------------------------------------------------

Pid launch_process_detached(const std::string& exe_path,
                            const std::vector<std::string>& args,
                            bool hide_window) {
#if defined(_WIN32)
    // Build a Windows command line: exe + " " + quoted-args.
    auto quote_arg = [](const std::string& s) {
        std::string out = "\"";
        for (char c : s) {
            if (c == '"' || c == '\\') out.push_back('\\');
            out.push_back(c);
        }
        out.push_back('"');
        return out;
    };
    std::string cmd_line = quote_arg(exe_path);
    for (const auto& a : args) {
        cmd_line.push_back(' ');
        cmd_line += quote_arg(a);
    }

    // Convert UTF-8 command line to UTF-16.
    int wlen = MultiByteToWideChar(CP_UTF8, 0, cmd_line.c_str(),
                                   static_cast<int>(cmd_line.size()),
                                   nullptr, 0);
    std::wstring wcmd(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, cmd_line.c_str(),
                        static_cast<int>(cmd_line.size()),
                        wcmd.data(), wlen);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    if (hide_window) {
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
    }
    PROCESS_INFORMATION pi{};

    DWORD creation_flags = CREATE_NEW_PROCESS_GROUP | DETACHED_PROCESS;
    if (!CreateProcessW(nullptr,
                        wcmd.data(),
                        nullptr, nullptr, FALSE,
                        creation_flags,
                        nullptr, nullptr,
                        &si, &pi)) {
        DWORD err = GetLastError();
        std::ostringstream oss;
        oss << "CreateProcessW failed (code " << err << "): " << exe_path;
        throw PlatformError(oss.str());
    }
    // Close the thread handle; we don't need it.
    CloseHandle(pi.hThread);
    // NOTE: We intentionally leak pi.hProcess here. The process is detached
    // and outlives our handle. Callers that need to kill the process use
    // kill_process(pid) which opens a fresh handle by pid. This is simpler
    // than tracking handle lifetimes across threads.
    Pid pid;
    pid.value = static_cast<std::uint32_t>(pi.dwProcessId);
    return pid;
#else
    pid_t pid = fork();
    if (pid < 0) {
        throw PlatformError(std::string("fork failed: ") + std::strerror(errno));
    }
    if (pid == 0) {
        // Child: detach from controlling terminal and exec.
        setsid();
        // Build argv: argv[0] = exe_path, then args...
        std::vector<std::string> argv_str;
        argv_str.push_back(exe_path);
        for (const auto& a : args) argv_str.push_back(a);

        std::vector<char*> argv;
        argv.reserve(argv_str.size() + 1);
        for (auto& s : argv_str) argv.push_back(s.data());
        argv.push_back(nullptr);

        execv(exe_path.c_str(), argv.data());
        // If execv returns, it failed.
        std::fprintf(stderr, "execv failed: %s\n", std::strerror(errno));
        std::_Exit(127);
    }
    Pid result;
    result.value = pid;
    return result;
#endif
}

// ---------------------------------------------------------------------------
// kill_process
// ---------------------------------------------------------------------------

bool kill_process(Pid pid) {
    if (!pid.valid()) return false;
#if defined(_WIN32)
    HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE,
                           static_cast<DWORD>(pid.value));
    if (h == nullptr) return false;
    BOOL ok = TerminateProcess(h, 1);
    DWORD err = GetLastError();
    CloseHandle(h);
    // ERROR_INVALID_PARAMETER / ERROR_ACCESS_DENIED typically mean "process gone".
    if (!ok && (err == ERROR_INVALID_PARAMETER)) return true;
    return ok != 0;
#else
    if (::kill(pid.value, SIGTERM) != 0) {
        if (errno == ESRCH) return true;  // already gone
        return false;
    }
    return true;
#endif
}

bool process_gone(Pid pid) {
    if (!pid.valid()) return true;
#if defined(_WIN32)
    HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                           FALSE, static_cast<DWORD>(pid.value));
    if (h == nullptr) return true;  // process doesn't exist or no access
    DWORD code = 0;
    BOOL ok = GetExitCodeProcess(h, &code);
    CloseHandle(h);
    return ok && code != STILL_ACTIVE;
#else
    int status = 0;
    pid_t r = ::waitpid(pid.value, &status, WNOHANG);
    if (r == pid.value) return true;
    if (r == -1 && errno == ECHILD) return true;
    if (r == 0) {
        // Still running. Try a no-op signal.
        if (::kill(pid.value, 0) != 0 && errno == ESRCH) return true;
        return false;
    }
    return false;
#endif
}

// ---------------------------------------------------------------------------
// expand_home / read_file / write_file
// ---------------------------------------------------------------------------

std::filesystem::path expand_home(const std::string& path) {
    if (path.empty() || path[0] != '~') {
        return std::filesystem::path(path);
    }
    // ~/ or ~ alone
    if (path.size() == 1 || path[1] == '/' || path[1] == '\\') {
#if defined(_WIN32)
        const char* userprofile = std::getenv("USERPROFILE");
        if (!userprofile) userprofile = std::getenv("HOME");
        if (!userprofile) return std::filesystem::path(path);
        std::string base = userprofile;
        std::string rest = path.substr(1);
        if (!rest.empty() && (rest.front() == '/' || rest.front() == '\\')) {
            rest = rest.substr(1);
        }
        std::filesystem::path result(base);
        if (!rest.empty()) result /= rest;
        return result;
#else
        const char* home = std::getenv("HOME");
        if (!home) return std::filesystem::path(path);
        std::filesystem::path result(home);
        std::string rest = path.substr(1);
        if (!rest.empty() && rest.front() == '/') rest = rest.substr(1);
        if (!rest.empty()) result /= rest;
        return result;
#endif
    }
    // ~user form: not supported, return as-is.
    return std::filesystem::path(path);
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw PlatformError("cannot open file for reading: " + path.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void write_file(const std::filesystem::path& path, const std::string& content) {
    // Ensure parent dir exists.
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw PlatformError("cannot open file for writing: " + path.string());
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!out) throw PlatformError("write failed: " + path.string());
}

void write_binary_file(const std::filesystem::path& path,
                       const unsigned char* data, size_t size) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw PlatformError("cannot open file for writing: " + path.string());
    if (size > 0) {
        out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
    if (!out) throw PlatformError("write failed: " + path.string());
}

// ---------------------------------------------------------------------------
// base64_decode
// ---------------------------------------------------------------------------

namespace {

constexpr int kBase64Inv = -1;

int b64_char_index(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return kBase64Inv;
}

} // namespace

std::vector<unsigned char> base64_decode(const std::string& s) {
    std::vector<unsigned char> out;
    out.reserve((s.size() / 4) * 3 + 2);
    int bits = 0;
    int accum = 0;
    int pad = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == '\n' || c == '\r' || c == ' ' || c == '\t') continue;
        if (c == '=') {
            pad++;
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                // No output for padding.
            }
            continue;
        }
        if (pad > 0) {
            throw PlatformError("base64: data after padding");
        }
        int v = b64_char_index(c);
        if (v < 0) throw PlatformError("base64: invalid character");
        accum = (accum << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<unsigned char>((accum >> bits) & 0xFF));
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// base64_encode
// ---------------------------------------------------------------------------

namespace {

constexpr const char* kBase64Chars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

} // namespace

std::string base64_encode(const unsigned char* data, size_t size) {
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    for (size_t i = 0; i < size; i += 3) {
        unsigned int b0 = data[i] << 16;
        unsigned int b1 = (i + 1 < size) ? (data[i + 1] << 8) : 0;
        unsigned int b2 = (i + 2 < size) ? data[i + 2] : 0;
        unsigned int triple = b0 | b1 | b2;
        out.push_back(kBase64Chars[(triple >> 18) & 0x3F]);
        out.push_back(kBase64Chars[(triple >> 12) & 0x3F]);
        out.push_back((i + 1 < size) ? kBase64Chars[(triple >> 6) & 0x3F] : '=');
        out.push_back((i + 2 < size) ? kBase64Chars[triple & 0x3F] : '=');
    }
    return out;
}

std::string base64_encode(const std::string& s) {
    return base64_encode(reinterpret_cast<const unsigned char*>(s.data()),
                         s.size());
}

} // namespace cdpcli
