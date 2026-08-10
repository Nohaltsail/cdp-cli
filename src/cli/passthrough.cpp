// cli/passthrough.cpp — send + wait command implementations.
#include "passthrough.hpp"

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "../errors.hpp"
#include "../output.hpp"
#include "../platform.hpp"  // read_file
#include "../session.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>

namespace cdpcli::cli {

namespace {

// Parse params input: JSON literal, "@file.json" for file, "-" for stdin,
// empty for {}. Throws on parse failure.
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
        std::string content = read_file(std::filesystem::path(path));
        return nlohmann::json::parse(content);
    }
    return nlohmann::json::parse(input);
}

std::string js_string_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '\\')      out += "\\\\";
        else if (c == '\'') out += "\\'";
        else                out += c;
    }
    return out;
}

// Poll Runtime.evaluate(expr) every 100ms; prints + returns exit code.
int poll_predicate(const Context& ctx, int timeout_sec,
                   const std::string& expr,
                   const std::string& label,
                   const std::string& target) {
    try {
        auto client = connect_to_page(ctx);
        auto deadline = std::chrono::steady_clock::now()
                       + std::chrono::seconds(timeout_sec);
        while (true) {
            nlohmann::json r = client->send("Runtime.evaluate", {
                {"expression", expr},
                {"returnByValue", true},
                {"awaitPromise", false},
            });
            bool matched = false;
            try {
                matched = r.value("result", nlohmann::json::object())
                           .value("value", false);
            } catch (...) {}
            if (matched) {
                nlohmann::json out = {
                    {"matched", true},
                    {"label", label},
                    {"target", target},
                };
                print(ctx, out);
                return static_cast<int>(ExitCode::OK);
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                std::cerr << "cdp-cli: " << label
                          << " timed out after " << timeout_sec << "s\n";
                return static_cast<int>(ExitCode::Timeout);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: " << label << " failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    } catch (const std::exception& e) {
        std::cerr << "cdp-cli: " << label << " failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::IOError);
    }
}

} // namespace

void register_passthrough_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                                   std::shared_ptr<CommandResult> result) {
    // wait — parent group for "block until <condition>".
    //   wait event <Domain.event>   block until a CDP event fires (the
    //                               original behavior, now under a subcommand)
    //   wait selector <css>         block until document.querySelector(css)
    //   wait visible <css>          block until the element exists AND is
    //                               non-zero-sized AND not hidden by CSS
    //   wait text <substr>          block until document.body.innerText
    //                               contains the substring
    // selector/visible/text poll Runtime.evaluate every 100ms.
    auto* wait = app.add_subcommand("wait", "Block until a condition is met");
    wait->require_subcommand(0, 1);

    auto wait_event = std::make_shared<std::string>();
    auto wait_timeout = std::make_shared<int>(60);
    auto* wait_event_cmd = wait->add_subcommand("event",
        "Block until a CDP event fires");
    wait_event_cmd->add_option("event", *wait_event, "Event name (Domain.event)")->required();
    wait_event_cmd->add_option("--timeout", *wait_timeout, "Timeout in seconds")->capture_default_str();
    wait_event_cmd->callback([ctx, result, wait_event, wait_timeout]() {
        try {
            auto client = connect_to_page(*ctx);
            auto dot = wait_event->find('.');
            if (dot != std::string::npos) {
                std::string domain = wait_event->substr(0, dot);
                try { client->send(domain + ".enable"); }
                catch (...) { /* some domains have no .enable */ }
            }
            auto ev = client->wait_for_event(*wait_event,
                                              std::chrono::seconds(*wait_timeout));
            print(*ctx, ev);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: wait failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::Timeout);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: wait failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    auto wait_selector = std::make_shared<std::string>();
    auto wait_sel_timeout = std::make_shared<int>(60);
    auto* wait_sel_cmd = wait->add_subcommand("selector",
        "Block until a CSS selector matches an element");
    wait_sel_cmd->add_option("selector", *wait_selector, "CSS selector")->required();
    wait_sel_cmd->add_option("--timeout", *wait_sel_timeout, "Timeout in seconds")->capture_default_str();
    wait_sel_cmd->callback([ctx, result, wait_selector, wait_sel_timeout]() {
        std::string escaped = js_string_escape(*wait_selector);
        std::string expr = "(function(){return !!document.querySelector('" + escaped + "');})()";
        result->code = poll_predicate(*ctx, *wait_sel_timeout, expr,
                                      "wait selector", *wait_selector);
        result->ran = true;
    });

    auto wait_vis_timeout = std::make_shared<int>(60);
    auto* wait_vis_cmd = wait->add_subcommand("visible",
        "Block until the element matching a CSS selector is visible");
    wait_vis_cmd->add_option("selector", *wait_selector, "CSS selector")->required();
    wait_vis_cmd->add_option("--timeout", *wait_vis_timeout, "Timeout in seconds")->capture_default_str();
    wait_vis_cmd->callback([ctx, result, wait_selector, wait_vis_timeout]() {
        std::string escaped = js_string_escape(*wait_selector);
        std::string expr =
            "(function(){var e=document.querySelector('" + escaped + "');"
            "if(!e)return false;"
            "var r=e.getBoundingClientRect();"
            "var s=getComputedStyle(e);"
            "return r.width>0&&r.height>0&&s.visibility!=='hidden'&&s.display!=='none';})()";
        result->code = poll_predicate(*ctx, *wait_vis_timeout, expr,
                                      "wait visible", *wait_selector);
        result->ran = true;
    });

    auto wait_text = std::make_shared<std::string>();
    auto wait_text_timeout = std::make_shared<int>(60);
    auto* wait_text_cmd = wait->add_subcommand("text",
        "Block until the page body text contains a substring");
    wait_text_cmd->add_option("text", *wait_text, "Substring to find")->required();
    wait_text_cmd->add_option("--timeout", *wait_text_timeout, "Timeout in seconds")->capture_default_str();
    wait_text_cmd->callback([ctx, result, wait_text, wait_text_timeout]() {
        std::string escaped = js_string_escape(*wait_text);
        std::string expr = "document.body.innerText.indexOf('" + escaped + "')!==-1";
        result->code = poll_predicate(*ctx, *wait_text_timeout, expr,
                                      "wait text", *wait_text);
        result->ran = true;
    });

    // send <Domain.method> [params] — raw passthrough.
    // `params` may be a JSON literal, "@file.json", or "-" for stdin.
    // Browser.* / Target.* methods route to the browser-level WS; everything
    // else routes to the page-level WS.
    auto send_method = std::make_shared<std::string>();
    auto send_params = std::make_shared<std::string>();
    auto* send_cmd = app.add_subcommand("send",
        "Send an arbitrary CDP method (raw passthrough)");
    send_cmd->add_option("method", *send_method, "Domain.method")->required();
    send_cmd->add_option("params", *send_params,
                         "JSON literal, @file.json or - for stdin");
    send_cmd->callback([ctx, result, send_method, send_params]() {
        nlohmann::json params;
        try {
            params = load_params_input(*send_params);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: failed to parse params: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::BadArgs);
            result->ran = true;
            return;
        }
        try {
            bool is_browser_method = send_method->rfind("Browser.", 0) == 0 ||
                                     send_method->rfind("Target.", 0) == 0;
            std::unique_ptr<CdpClient> client = is_browser_method
                ? connect_to_browser(*ctx)
                : connect_to_page(*ctx);
            auto r = client->send(*send_method, params);
            print(*ctx, r);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: " << *send_method << " failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const nlohmann::json::parse_error& e) {
            std::cerr << "cdp-cli: JSON parse error: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::BadArgs);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: " << *send_method << " failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // watch <events> [--timeout N] — stream events in real-time.
    // Each handler prints the event params as they arrive (the WS receive
    // thread runs handlers one at a time, so output is naturally serialized).
    auto watch_events = std::make_shared<std::string>();
    auto watch_timeout = std::make_shared<int>(60);
    auto* watch_cmd = app.add_subcommand("watch",
        "Stream CDP events in real-time until timeout or Ctrl-C");
    watch_cmd->add_option("events", *watch_events,
        "Comma-separated event names (Domain.event)")->required();
    watch_cmd->add_option("--timeout", *watch_timeout,
        "Duration in seconds")->capture_default_str();
    watch_cmd->callback([ctx, result, watch_events, watch_timeout]() {
        try {
            auto client = connect_to_page(*ctx);
            std::vector<std::string> events;
            std::string s = *watch_events;
            size_t start = 0;
            while (start <= s.size()) {
                size_t comma = s.find(',', start);
                if (comma == std::string::npos) {
                    events.push_back(s.substr(start));
                    break;
                }
                events.push_back(s.substr(start, comma - start));
                start = comma + 1;
            }
            std::vector<EventToken> tokens;
            for (const auto& ev : events) {
                auto dot = ev.find('.');
                if (dot != std::string::npos) {
                    std::string domain = ev.substr(0, dot);
                    try { client->send(domain + ".enable"); }
                    catch (...) {}
                }
                tokens.push_back(client->on_event(ev,
                    [ctx](const nlohmann::json& p) { print(*ctx, p); }));
            }
            std::this_thread::sleep_for(
                std::chrono::seconds(*watch_timeout));
            for (auto t : tokens) client->off_event(t);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: watch failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: watch failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // repl — persistent connection, read <method> [params] from stdin.
    // Each line is sent on the SAME WebSocket (no per-command reconnect).
    // Browser.*/Target.* methods need the browser endpoint — use `send` for those.
    auto* repl_cmd = app.add_subcommand("repl",
        "Interactive REPL on a persistent CDP connection");
    repl_cmd->callback([ctx, result]() {
        try {
            auto client = connect_to_page(*ctx);
            std::cerr << "cdp-cli repl — connected. Type 'quit' to exit.\ncdp-cli> ";
            std::string line;
            while (std::getline(std::cin, line)) {
                while (!line.empty() && (line.front()==' '||line.front()=='\t'))
                    line.erase(line.begin());
                while (!line.empty() && (line.back()==' '||line.back()=='\t'
                       || line.back()=='\r'||line.back()=='\n'))
                    line.pop_back();
                if (line.empty()) { std::cerr << "cdp-cli> "; continue; }
                if (line == "quit" || line == "exit") break;

                std::string method, params;
                auto sp = line.find(' ');
                if (sp == std::string::npos) {
                    method = line;
                } else {
                    method = line.substr(0, sp);
                    params = line.substr(sp + 1);
                }
                try {
                    nlohmann::json p = load_params_input(params);
                    auto r = client->send(method, p);
                    print(*ctx, r);
                } catch (const CdpError& e) {
                    std::cerr << "cdp-cli: " << method
                              << " failed: " << e.what() << "\n";
                } catch (const std::exception& e) {
                    std::cerr << "cdp-cli: " << method
                              << " failed: " << e.what() << "\n";
                }
                std::cerr << "cdp-cli> ";
            }
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: repl failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: repl failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::cli
