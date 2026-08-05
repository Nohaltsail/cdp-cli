// commands.cpp — high-level command implementations
#include "commands.hpp"

#include "discovery.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstring>
#include <future>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

namespace cdpcli {

// ---------------------------------------------------------------------------

void print(const Context& ctx, const nlohmann::json& data) {
    OutputFormatter of(ctx.format, ctx.pretty);
    of.print(data);
}

void print_table(const Context& ctx,
                 const std::vector<std::string>& headers,
                 const std::vector<std::vector<std::string>>& rows) {
    OutputFormatter of(ctx.format, ctx.pretty);
    of.print_table(headers, rows);
}

// ---------------------------------------------------------------------------

std::unique_ptr<CdpClient> connect_to_page_target(const Context& ctx,
                                                  bool enable_page_domain) {
    auto target = find_target(ctx.host, ctx.port, ctx.target_spec);
    if (target.ws_url.empty()) {
        throw CdpError("no CDP page target found" +
                       (ctx.target_spec.empty() ? "" :
                        " matching: " + ctx.target_spec));
    }
    // Recent Chromium/Edge rejects WS upgrades whose Host header uses a raw
    // IP (127.0.0.1); rewrite to "localhost" which the check accepts.
    std::string ws_url = target.ws_url;
    if (ws_url.rfind("ws://127.0.0.1", 0) == 0) {
        ws_url.replace(0, strlen("ws://127.0.0.1"), "ws://localhost");
    }
    if (ctx.verbose) {
        std::cerr << "[cdp-cli] connecting to page target: " << target.url
                  << " (" << target.id << ") ws=" << ws_url << "\n";
    }
    auto client = std::make_unique<CdpClient>(ws_url);
    ConnectOptions co;
    co.timeout = std::chrono::seconds(5);
    if (!client->connect(co)) {
        throw CdpError("cannot connect to WebSocket: " + ws_url);
    }
    if (enable_page_domain) {
        client->send("Page.enable");
    }
    return client;
}

std::unique_ptr<CdpClient> connect_to_browser(const Context& ctx) {
    auto url = browser_ws_url(ctx.host, ctx.port);
    if (url.empty()) {
        throw CdpError("browser endpoint not reachable at " + ctx.host + ":" +
                       std::to_string(ctx.port));
    }
    std::string url_local = url;
    if (url_local.rfind("ws://127.0.0.1", 0) == 0) {
        url_local.replace(0, strlen("ws://127.0.0.1"), "ws://localhost");
    }
    if (ctx.verbose) {
        std::cerr << "[cdp-cli] connecting to browser endpoint: " << url_local << "\n";
    }
    auto client = std::make_unique<CdpClient>(url_local);
    ConnectOptions co;
    co.timeout = std::chrono::seconds(5);
    if (!client->connect(co)) {
        throw CdpError("cannot connect to browser WebSocket: " + url_local);
    }
    return client;
}

// ---------------------------------------------------------------------------
// version
// ---------------------------------------------------------------------------

int cmd_version(const Context& ctx) {
    try {
        auto client = connect_to_browser(ctx);
        auto result = client->send("Browser.getVersion");
        if (ctx.format == Format::Table) {
            std::vector<std::vector<std::string>> rows;
            rows.push_back({result.value("product", ""),
                            result.value("protocolVersion", ""),
                            result.value("userAgent", ""),
                            result.value("jsVersion", ""),
                            result.value("revision", "")});
            print_table(ctx,
                        {"product", "protocol", "userAgent", "jsVersion", "revision"},
                        rows);
        } else {
            print(ctx, result);
        }
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

// ---------------------------------------------------------------------------
// tabs list / new / close / activate
// ---------------------------------------------------------------------------

int cmd_tabs_list(const Context& ctx) {
    auto targets = list_targets(ctx.host, ctx.port);
    if (ctx.format != Format::Table) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& t : targets) {
            arr.push_back({
                {"id", t.id},
                {"type", t.type},
                {"title", t.title},
                {"url", t.url},
                {"webSocketDebuggerUrl", t.ws_url},
            });
        }
        print(ctx, arr);
        return static_cast<int>(ExitCode::OK);
    }
    std::vector<std::vector<std::string>> rows;
    for (const auto& t : targets) {
        rows.push_back({t.id, t.type, t.title, t.url});
    }
    print_table(ctx, {"id", "type", "title", "url"}, rows);
    return static_cast<int>(ExitCode::OK);
}

int cmd_tabs_new(const Context& ctx, const std::string& url) {
    try {
        auto client = connect_to_browser(ctx);
        auto result = client->send("Target.createTarget", {{"url", url}});
        if (ctx.format == Format::Table) {
            std::vector<std::vector<std::string>> rows;
            rows.push_back({result.value("targetId", "")});
            print_table(ctx, {"targetId"}, rows);
        } else {
            print(ctx, result);
        }
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Target.createTarget failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

int cmd_tabs_close(const Context& ctx, const std::string& target_id) {
    try {
        auto client = connect_to_browser(ctx);
        auto result = client->send("Target.closeTarget",
                                   {{"targetId", target_id}});
        print(ctx, result);
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Target.closeTarget failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

int cmd_tabs_activate(const Context& ctx, const std::string& target_id) {
    try {
        auto client = connect_to_browser(ctx);
        auto result = client->send("Target.activateTarget",
                                   {{"targetId", target_id}});
        print(ctx, result);
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Target.activateTarget failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

// ---------------------------------------------------------------------------
// navigate / reload
// ---------------------------------------------------------------------------

int cmd_navigate(const Context& ctx, const std::string& url,
                 std::chrono::seconds timeout) {
    try {
        auto client = connect_to_page_target(ctx, /*enable_page=*/true);
        // Kick off navigation in a thread so we can wait for the load event.
        auto nav_future = std::async(std::launch::async, [&]() {
            return client->send("Page.navigate", {{"url", url}});
        });
        try {
            auto ev = client->wait_for_event("Page.loadEventFired", timeout);
            (void)ev;
        } catch (const CdpError&) {
            // Fall back to checking the navigate result for the frame info;
            // the load event may have already fired before we subscribed.
        }
        auto nav = nav_future.get();
        if (ctx.format == Format::Table) {
            std::vector<std::vector<std::string>> rows;
            rows.push_back({nav.value("frameId", ""), nav.value("loaderId", "")});
            print_table(ctx, {"frameId", "loaderId"}, rows);
        } else {
            print(ctx, nav);
        }
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Page.navigate failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

int cmd_reload(const Context& ctx, bool ignore_cache) {
    try {
        auto client = connect_to_page_target(ctx, /*enable_page=*/true);
        nlohmann::json params;
        if (ignore_cache) params["ignoreCache"] = true;
        auto result = client->send("Page.reload", params);
        print(ctx, result);
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Page.reload failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

// ---------------------------------------------------------------------------
// eval
// ---------------------------------------------------------------------------

int cmd_eval(const Context& ctx, const std::string& expression) {
    try {
        auto client = connect_to_page_target(ctx);
        nlohmann::json params = {
            {"expression", expression},
            {"returnByValue", true},
            {"awaitPromise", true},
            {"userGesture", true},
        };
        auto result = client->send("Runtime.evaluate", params);
        if (result.contains("exceptionDetails") && !result["exceptionDetails"].is_null()) {
            // Surface the exception details separately.
            if (ctx.format == Format::Table) {
                auto d = result["exceptionDetails"];
                std::vector<std::vector<std::string>> rows;
                rows.push_back({d.value("text", ""),
                                d.value("exceptionId", 0) ? std::to_string(d["exceptionId"].get<int>()) : "",
                                d.contains("exception") ? d["exception"].value("description", "") : ""});
                print_table(ctx, {"text", "exceptionId", "description"}, rows);
            } else {
                print(ctx, result);
            }
            return static_cast<int>(ExitCode::CdpMethodError);
        }
        if (ctx.format == Format::Table) {
            auto r = result.value("result", nlohmann::json::object());
            std::vector<std::vector<std::string>> rows;
            rows.push_back({r.value("type", ""),
                            r.value("value", nlohmann::json{}).dump()});
            print_table(ctx, {"type", "value"}, rows);
        } else {
            print(ctx, result);
        }
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Runtime.evaluate failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

// ---------------------------------------------------------------------------
// screenshot
// ---------------------------------------------------------------------------

int cmd_screenshot(const Context& ctx,
                   const std::string& out_path,
                   const std::string& format,
                   int quality,
                   bool fullpage) {
    try {
        auto client = connect_to_page_target(ctx);
        nlohmann::json params = {{"format", format}};
        if (format == "jpeg") {
            params["quality"] = quality;
        }
        if (fullpage) {
            params["captureBeyondViewport"] = true;
            params["fromSurface"] = true;
        }
        auto result = client->send("Page.captureScreenshot", params);
        std::string data_b64 = result.value("data", "");
        if (data_b64.empty()) {
            std::cerr << "cdp-cli: screenshot returned no data\n";
            return static_cast<int>(ExitCode::CdpMethodError);
        }
        auto bytes = base64_decode(data_b64);
        if (!out_path.empty()) {
            write_binary_file(std::filesystem::path(out_path), bytes.data(), bytes.size());
            if (ctx.verbose) {
                std::cerr << "[cdp-cli] wrote " << bytes.size()
                          << " bytes to " << out_path << "\n";
            }
        } else {
            OutputFormatter of(ctx.format, ctx.pretty);
            of.print_raw_bytes(bytes.data(), bytes.size());
        }
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Page.captureScreenshot failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

// ---------------------------------------------------------------------------
// pdf
// ---------------------------------------------------------------------------

int cmd_pdf(const Context& ctx,
            const std::string& out_path,
            bool landscape,
            const std::string& paper_format) {
    try {
        auto client = connect_to_page_target(ctx);
        nlohmann::json params;
        if (landscape) params["landscape"] = true;
        if (!paper_format.empty()) params["paperFormat"] = paper_format;
        params["printBackground"] = true;
        auto result = client->send("Page.printToPDF", params);
        std::string data_b64 = result.value("data", "");
        if (data_b64.empty()) {
            std::cerr << "cdp-cli: printToPDF returned no data\n";
            return static_cast<int>(ExitCode::CdpMethodError);
        }
        auto bytes = base64_decode(data_b64);
        if (!out_path.empty()) {
            write_binary_file(std::filesystem::path(out_path), bytes.data(), bytes.size());
            if (ctx.verbose) {
                std::cerr << "[cdp-cli] wrote " << bytes.size()
                          << " bytes to " << out_path << "\n";
            }
        } else {
            OutputFormatter of(ctx.format, ctx.pretty);
            of.print_raw_bytes(bytes.data(), bytes.size());
        }
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Page.printToPDF failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

// ---------------------------------------------------------------------------
// cookies
// ---------------------------------------------------------------------------

int cmd_cookies_get(const Context& ctx, const std::string& domain) {
    try {
        auto client = connect_to_page_target(ctx);
        // Network.getAllCookies returns ALL cookies; we filter by domain locally.
        auto result = client->send("Network.getAllCookies");
        auto cookies = result.value("cookies", nlohmann::json::array());
        if (!domain.empty()) {
            nlohmann::json filtered = nlohmann::json::array();
            for (const auto& c : cookies) {
                if (c.value("domain", "").find(domain) != std::string::npos) {
                    filtered.push_back(c);
                }
            }
            cookies = filtered;
        }
        if (ctx.format == Format::Table) {
            std::vector<std::vector<std::string>> rows;
            for (const auto& c : cookies) {
                rows.push_back({
                    c.value("name", ""),
                    c.value("value", ""),
                    c.value("domain", ""),
                    c.value("path", ""),
                    c.contains("expires") ? std::to_string(c["expires"].get<double>()) : "",
                    c.value("secure", false) ? "true" : "false",
                    c.value("httpOnly", false) ? "true" : "false",
                });
            }
            print_table(ctx,
                       {"name", "value", "domain", "path", "expires", "secure", "httpOnly"},
                       rows);
        } else {
            print(ctx, cookies);
        }
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Network.getAllCookies failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

int cmd_cookies_set(const Context& ctx, const std::string& name,
                    const std::string& value, const std::string& domain,
                    const std::string& path) {
    try {
        auto client = connect_to_page_target(ctx);
        nlohmann::json params = {
            {"name", name},
            {"value", value},
        };
        if (!domain.empty()) params["domain"] = domain;
        if (!path.empty()) params["path"] = path;
        params["httpOnly"] = false;
        params["secure"] = false;
        auto result = client->send("Network.setCookie", params);
        print(ctx, result);
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Network.setCookie failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

int cmd_cookies_clear(const Context& ctx) {
    try {
        auto client = connect_to_page_target(ctx);
        auto result = client->send("Network.clearBrowserCookies");
        print(ctx, result);
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: Network.clearBrowserCookies failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

// ---------------------------------------------------------------------------
// click
// ---------------------------------------------------------------------------

int cmd_click(const Context& ctx, const std::string& selector) {
    try {
        auto client = connect_to_page_target(ctx);
        auto doc = client->send("DOM.getDocument", {{"depth", 0}});
        auto root = doc.value("root", nlohmann::json::object());
        auto node_id = root.value("nodeId", 0);
        auto q = client->send("DOM.querySelector",
                              {{"nodeId", node_id}, {"selector", selector}});
        int target_id = q.value("nodeId", 0);
        if (target_id == 0) {
            std::cerr << "cdp-cli: selector matched no node: " << selector << "\n";
            return static_cast<int>(ExitCode::NotFound);
        }
        auto box = client->send("DOM.getBoxModel", {{"nodeId", target_id}});
        auto content = box.value("model", nlohmann::json::object()).value("content", nlohmann::json::array());
        if (content.empty() || content.size() < 8) {
            std::cerr << "cdp-cli: could not determine click coordinates\n";
            return static_cast<int>(ExitCode::CdpMethodError);
        }
        double x = (content[0].get<double>() + content[4].get<double>()) / 2.0;
        double y = (content[1].get<double>() + content[5].get<double>()) / 2.0;
        nlohmann::json press = {
            {"type", "mousePressed"},
            {"x", x}, {"y", y},
            {"button", "left"}, {"clickCount", 1},
        };
        nlohmann::json release = {
            {"type", "mouseReleased"},
            {"x", x}, {"y", y},
            {"button", "left"}, {"clickCount", 1},
        };
        client->send("Input.dispatchMouseEvent", press);
        client->send("Input.dispatchMouseEvent", release);
        nlohmann::json result = {
            {"selector", selector},
            {"x", x}, {"y", y},
            {"clicked", true},
        };
        print(ctx, result);
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: click failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    }
}

// ---------------------------------------------------------------------------
// wait
// ---------------------------------------------------------------------------

int cmd_wait(const Context& ctx, const std::string& event_name,
              std::chrono::seconds timeout) {
    try {
        auto client = connect_to_page_target(ctx);
        // Auto-enable the domain hinted by the event name.
        auto dot = event_name.find('.');
        if (dot != std::string::npos) {
            std::string domain = event_name.substr(0, dot);
            try {
                client->send(domain + ".enable");
            } catch (...) {
                // Some domains don't have .enable — that's fine, ignore.
            }
        }
        auto result = client->wait_for_event(event_name, timeout);
        print(ctx, result);
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: wait failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::Timeout);
    }
}

// ---------------------------------------------------------------------------
// send (raw passthrough)
// ---------------------------------------------------------------------------

namespace {

nlohmann::json load_params_input(const std::string& input) {
    if (input.empty()) return nlohmann::json::object();
    if (input == "-") {
        std::stringstream ss;
        ss << std::cin.rdbuf();
        std::string s = ss.str();
        if (s.empty()) return nlohmann::json::object();
        return nlohmann::json::parse(s);
    }
    if (input.size() >= 1 && input[0] == '@') {
        std::string path = input.substr(1);
        std::string content = read_file(path);
        return nlohmann::json::parse(content);
    }
    return nlohmann::json::parse(input);
}

} // namespace

int cmd_send(const Context& ctx, const std::string& method,
             const std::string& params_input) {
    try {
        nlohmann::json params;
        try {
            params = load_params_input(params_input);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: failed to parse params: " << e.what() << "\n";
            return static_cast<int>(ExitCode::BadArgs);
        }

        // Decide which endpoint to connect to. Browser.* / Target.* go to the
        // browser-level WS; everything else goes to a page-level WS.
        bool is_browser_method = method.rfind("Browser.", 0) == 0 ||
                                 method.rfind("Target.", 0) == 0;
        std::unique_ptr<CdpClient> client;
        if (is_browser_method) {
            client = connect_to_browser(ctx);
        } else {
            client = connect_to_page_target(ctx);
        }
        auto result = client->send(method, params);
        print(ctx, result);
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: " << method << " failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    } catch (const nlohmann::json::parse_error& e) {
        std::cerr << "cdp-cli: JSON parse error: " << e.what() << "\n";
        return static_cast<int>(ExitCode::BadArgs);
    }
}

// ---------------------------------------------------------------------------
// launch / shutdown
// ---------------------------------------------------------------------------

int cmd_launch(const Context& ctx, BrowserType type, int port,
               bool headless, const std::filesystem::path& user_data_dir,
               const std::vector<std::string>& extra_args) {
    try {
        LaunchOptions opts;
        opts.type = type;
        opts.port = port;
        opts.headless = headless;
        opts.user_data_dir = user_data_dir;
        opts.extra_args = extra_args;
        auto b = launch_browser(opts);
        nlohmann::json result = {
            {"exe", b.exe_path},
            {"port", b.port},
            {"pid", b.pid.to_string()},
            {"user_data_dir", b.user_data_dir.string()},
        };
        if (ctx.format == Format::Table) {
            std::vector<std::vector<std::string>> rows;
            rows.push_back({b.exe_path, std::to_string(b.port), b.pid.to_string(),
                            b.user_data_dir.string()});
            print_table(ctx, {"exe", "port", "pid", "user_data_dir"}, rows);
        } else {
            print(ctx, result);
        }
        return static_cast<int>(ExitCode::OK);
    } catch (const PlatformError& e) {
        std::cerr << "cdp-cli: launch failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::ConnectionError);
    }
}

int cmd_shutdown(const Context& ctx) {
    LastLaunchState state;
    if (!read_last_launch(state)) {
        std::cerr << "cdp-cli: no prior launch recorded in "
                  << launch_state_file_path().string() << "\n";
        return static_cast<int>(ExitCode::NotFound);
    }
    bool ok = shutdown_browser(state.pid);
    nlohmann::json result = {
        {"pid", state.pid.to_string()},
        {"ok", ok},
    };
    if (ctx.format == Format::Table) {
        std::vector<std::vector<std::string>> rows;
        rows.push_back({state.pid.to_string(), ok ? "true" : "false"});
        print_table(ctx, {"pid", "ok"}, rows);
    } else {
        print(ctx, result);
    }
    return static_cast<int>(ExitCode::OK);
}

} // namespace cdpcli
