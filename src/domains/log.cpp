// domains/log.cpp — Log domain CLI registration (console log/clear).
#include "log.hpp"

#include "../output.hpp"
#include "../session.hpp"

#include <chrono>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace cdpcli::domains {

namespace {

struct ConsoleEntry {
    std::string source;
    std::string level;
    std::string text;
};

struct ConsoleCapture {
    std::mutex mu;
    std::vector<ConsoleEntry> entries;
};

// Render a consoleAPICalled arg to a readable string.
std::string format_arg(const nlohmann::json& arg) {
    if (arg.is_object()) {
        if (arg.contains("value")) {
            const auto& v = arg["value"];
            if (v.is_string()) return v.get<std::string>();
            return v.dump();
        }
        if (arg.contains("description")) return arg["description"].get<std::string>();
        if (arg.contains("type"))       return std::string("[") + arg["type"].get<std::string>() + "]";
    }
    return arg.dump();
}

} // namespace

void register_log_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                           std::shared_ptr<CommandResult> result) {
    auto* console = app.add_subcommand("console",
        "Capture / clear console output");
    console->require_subcommand(0, 1);

    auto con_timeout = std::make_shared<int>(10);
    auto* con_log = console->add_subcommand("log",
        "Capture console output for N seconds, then print");
    con_log->add_option("--timeout", *con_timeout,
                        "Capture duration in seconds")->capture_default_str();
    con_log->callback([ctx, result, con_timeout]() {
        try {
            auto client = connect_to_page(*ctx);
            auto cap = std::make_shared<ConsoleCapture>();

            auto t_console = client->on_event("Runtime.consoleAPICalled",
                [cap](const nlohmann::json& p) {
                    ConsoleEntry e;
                    e.source = "console";
                    e.level = p.value("type", "log");
                    std::string text;
                    for (const auto& arg : p.value("args", nlohmann::json::array())) {
                        if (!text.empty()) text += " ";
                        text += format_arg(arg);
                    }
                    e.text = text;
                    std::lock_guard<std::mutex> lk(cap->mu);
                    cap->entries.push_back(std::move(e));
                });
            auto t_entry = client->on_event("Log.entryAdded",
                [cap](const nlohmann::json& p) {
                    auto entry = p.value("entry", nlohmann::json::object());
                    ConsoleEntry e;
                    e.source = "browser";
                    e.level = entry.value("level", "info");
                    e.text = entry.value("text", "");
                    std::lock_guard<std::mutex> lk(cap->mu);
                    cap->entries.push_back(std::move(e));
                });

            client->send("Runtime.enable");
            LogDomain d(*client);
            d.enable();
            std::this_thread::sleep_for(std::chrono::seconds(*con_timeout));
            client->off_event(t_console);
            client->off_event(t_entry);
            try { d.disable(); } catch (...) {}
            try { client->send("Runtime.disable"); } catch (...) {}

            nlohmann::json arr = nlohmann::json::array();
            {
                std::lock_guard<std::mutex> lk(cap->mu);
                for (const auto& e : cap->entries) {
                    arr.push_back({
                        {"source", e.source},
                        {"level", e.level},
                        {"text", e.text},
                    });
                }
            }
            if (ctx->format == Format::Table) {
                std::vector<std::vector<std::string>> rows;
                for (const auto& el : arr) {
                    rows.push_back({
                        el.value("level", ""),
                        el.value("source", ""),
                        el.value("text", ""),
                    });
                }
                print_table(*ctx, {"level", "source", "text"}, rows);
            } else {
                print(*ctx, arr);
            }
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: console log failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: console log failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    auto* con_clear = console->add_subcommand("clear",
        "Clear the browser console");
    con_clear->callback([ctx, result]() {
        try {
            auto client = connect_to_page(*ctx);
            client->send("Runtime.discardConsoleEntries");
            LogDomain d(*client);
            d.clear();
            nlohmann::json r = {{"cleared", true}};
            print(*ctx, r);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: console clear failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: console clear failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::domains
