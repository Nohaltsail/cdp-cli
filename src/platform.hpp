// platform.hpp — cross-platform helpers (process spawn, path lookup, browser finding)
// All platform-specific #ifdefs are confined here. Other headers must NOT use #ifdef _WIN32.
#pragma once

#include "errors.hpp"

#include <string>
#include <vector>
#include <filesystem>
#include <stdexcept>
#include <cstdint>

namespace cdpcli {

// Which browser to look for. Auto picks whichever is installed.
enum class BrowserType { Chrome, Edge, Auto };

// Platform-agnostic process id. Internally:
//   Windows = DWORD (uint32_t)
//   Unix    = int (pid_t)
// Exposed as a struct so users don't accidentally compare with raw ints.
struct Pid {
#if defined(_WIN32)
    std::uint32_t value = 0;  // DWORD
#else
    int value = 0;            // pid_t
#endif
    bool valid() const noexcept { return value != 0; }
    std::string to_string() const;
    bool operator==(Pid other) const noexcept { return value == other.value; }
};

// Find the browser executable path for the given type. Throws PlatformError if not found.
// On Auto, returns the first available of [chrome, edge].
std::string find_browser(BrowserType type);

// Spawn a detached process. Returns the child pid. Throws PlatformError on failure.
// `args` does NOT include the executable path (argv[0] will be derived from `exe_path`).
Pid launch_process_detached(const std::string& exe_path,
                            const std::vector<std::string>& args,
                            bool hide_window = true);

// Terminate a process by pid. Returns true on success, false if the process
// does not exist or cannot be terminated.
bool kill_process(Pid pid);

// Wait briefly for a process to exit (returns immediately). Mostly used to
// reap children on Unix after kill. Returns true if the process is gone.
bool process_gone(Pid pid);

// Expand "~" to the user's home directory. Returns the input unchanged if it
// does not start with "~".
std::filesystem::path expand_home(const std::string& path);

// Read the entire content of a file. Throws on failure.
std::string read_file(const std::filesystem::path& path);

// Write the entire content of a file (overwrite). Throws on failure.
void write_file(const std::filesystem::path& path, const std::string& content);

// Write raw bytes to a file (binary mode). Creates parent directories.
// Throws PlatformError on failure.
void write_binary_file(const std::filesystem::path& path,
                       const unsigned char* data, size_t size);

// Decode a base64 string into raw bytes. Throws on invalid input.
std::vector<unsigned char> base64_decode(const std::string& s);

// Encode raw bytes to a base64 string.
std::string base64_encode(const unsigned char* data, size_t size);
std::string base64_encode(const std::string& s);

} // namespace cdpcli
