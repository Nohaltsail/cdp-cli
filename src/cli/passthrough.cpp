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

} // namespace

void register_passthrough_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                                   std::shared_ptr<CommandResult> result) {
    // wait <Domain.event> [--timeout <sec>]
    // Special: auto-enables the domain hinted by the event name (e.g. "Page"
    // for "Page.loadEventFired") before subscribing. Some domains have no
    // .enable method — the catch suppresses those.
    auto wait_event = std::make_shared<std::string>();
    auto wait_timeout = std::make_shared<int>(60);
    auto* wait = app.add_subcommand("wait", "Block until a CDP event fires");
    wait->add_option("event", *wait_event, "Event name (Domain.event)")->required();
    wait->add_option("--timeout", *wait_timeout, "Timeout in seconds")->capture_default_str();
    wait->callback([ctx, result, wait_event, wait_timeout]() {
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
}

} // namespace cdpcli::cli
