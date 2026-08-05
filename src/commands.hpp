// commands.hpp — high-level command implementations for cdp-cli
#pragma once

#include "browser_launcher.hpp"
#include "cdp_client.hpp"
#include "http_client.hpp"
#include "output.hpp"

#include <nlohmann/json.hpp>
#include <filesystem>
#include <string>
#include <vector>

namespace cdpcli {

// Global connection / formatting context for a single invocation.
struct Context {
    std::string host = "127.0.0.1";
    int port = 9222;
    std::string target_spec;   // "" = first page; otherwise id or url-pattern
    Format format = Format::Table;
    bool pretty = true;
    bool verbose = false;
};

// Connect to a page-level target. Resolves `ctx.target_spec` to a target
// via /json/list, then connects to its webSocketDebuggerUrl. Throws on error.
// `enable_page_domain` automatically enables Page events when true.
class CdpClient;
std::unique_ptr<CdpClient> connect_to_page_target(const Context& ctx,
                                                  bool enable_page_domain = false);

// Connect to the browser-level endpoint (/devtools/browser). Used for
// Browser.* and Target.* commands that operate at the browser level.
std::unique_ptr<CdpClient> connect_to_browser(const Context& ctx);

// Print a value via the formatter configured in ctx.
void print(const Context& ctx, const nlohmann::json& data);
void print_table(const Context& ctx,
                 const std::vector<std::string>& headers,
                 const std::vector<std::vector<std::string>>& rows);

// Exit codes used by main.cpp.
enum class ExitCode : int {
    OK = 0,
    BadArgs = 1,
    ConnectionError = 2,
    CdpMethodError = 3,
    Timeout = 4,
    NotFound = 5,
    IOError = 6,
};

// Command implementations. Each returns an int (exit code) and writes its
// output to stdout via the formatter from `ctx`.
int cmd_version(const Context& ctx);
int cmd_tabs_list(const Context& ctx);
int cmd_tabs_new(const Context& ctx, const std::string& url);
int cmd_tabs_close(const Context& ctx, const std::string& target_id);
int cmd_tabs_activate(const Context& ctx, const std::string& target_id);

int cmd_navigate(const Context& ctx, const std::string& url,
                 std::chrono::seconds timeout);
int cmd_reload(const Context& ctx, bool ignore_cache);
int cmd_eval(const Context& ctx, const std::string& expression);

int cmd_screenshot(const Context& ctx,
                   const std::string& out_path,
                   const std::string& format,   // "png" or "jpeg"
                   int quality,                // jpeg only, 1-100
                   bool fullpage);
int cmd_pdf(const Context& ctx,
            const std::string& out_path,
            bool landscape,
            const std::string& paper_format);  // "A4", "Letter"

int cmd_cookies_get(const Context& ctx, const std::string& domain);
int cmd_cookies_set(const Context& ctx, const std::string& name,
                    const std::string& value, const std::string& domain,
                    const std::string& path);
int cmd_cookies_clear(const Context& ctx);

int cmd_click(const Context& ctx, const std::string& selector);

int cmd_wait(const Context& ctx, const std::string& event_name,
              std::chrono::seconds timeout);

// `params_input` may be: a JSON literal, "@file.json" to read from file,
// or "-" to read from stdin. Empty means {}.
int cmd_send(const Context& ctx, const std::string& method,
             const std::string& params_input);

int cmd_launch(const Context& ctx, BrowserType type, int port,
               bool headless, const std::filesystem::path& user_data_dir,
               const std::vector<std::string>& extra_args);
int cmd_shutdown(const Context& ctx);

} // namespace cdpcli
