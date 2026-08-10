// domains/network.cpp — Network domain CLI registration.
//   cookies get/set/clear — cookie management (Network.getAllCookies etc.)
//   network log           — capture Network.* events for N seconds, print
//   network get           — fetch a response body by requestId
#include "network.hpp"

#include "../output.hpp"
#include "../session.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace cdpcli::domains {

namespace {

struct RequestRecord {
    std::string request_id;
    std::string method;
    std::string url;
    std::string type;
    int status = 0;
    std::string mime_type;
    bool finished = false;
    bool failed = false;
    std::string error;
};

struct NetworkCapture {
    std::mutex mu;
    std::map<std::string, RequestRecord> requests;
};

} // namespace

void register_network_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                               std::shared_ptr<CommandResult> result) {
    auto* cookies = app.add_subcommand("cookies", "Get/set/clear cookies");
    cookies->require_subcommand(0, 1);

    // cookies get [--domain <substring>]
    // Special: filters cookies locally by domain substring + custom table.
    auto cookies_domain = std::make_shared<std::string>();
    auto* cookies_get = cookies->add_subcommand("get", "List cookies");
    cookies_get->add_option("--domain,-d", *cookies_domain, "Filter cookies by domain substring");
    cookies_get->callback([ctx, result, cookies_domain]() {
        try {
            auto client = connect_to_page(*ctx);
            NetworkDomain d(*client);
            auto r = d.get_all_cookies();
            auto cs = r.value("cookies", nlohmann::json::array());
            if (!cookies_domain->empty()) {
                nlohmann::json filtered = nlohmann::json::array();
                for (const auto& c : cs) {
                    if (c.value("domain", "").find(*cookies_domain) != std::string::npos) {
                        filtered.push_back(c);
                    }
                }
                cs = filtered;
            }
            if (ctx->format == Format::Table) {
                std::vector<std::vector<std::string>> rows;
                for (const auto& c : cs) {
                    rows.push_back({
                        c.value("name", ""), c.value("value", ""),
                        c.value("domain", ""), c.value("path", ""),
                        c.contains("expires") ? std::to_string(c["expires"].get<double>()) : "",
                        c.value("secure", false) ? "true" : "false",
                        c.value("httpOnly", false) ? "true" : "false",
                    });
                }
                print_table(*ctx, {"name","value","domain","path","expires","secure","httpOnly"}, rows);
            } else {
                print(*ctx, cs);
            }
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: Network.getAllCookies failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: cookies get failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // cookies set <name> <value> [--domain] [--path]
    auto set_name = std::make_shared<std::string>();
    auto set_value = std::make_shared<std::string>();
    auto set_domain = std::make_shared<std::string>();
    auto set_path = std::make_shared<std::string>();
    auto* cookies_set = cookies->add_subcommand("set", "Set a cookie");
    cookies_set->add_option("name", *set_name, "Cookie name")->required();
    cookies_set->add_option("value", *set_value, "Cookie value")->required();
    cookies_set->add_option("--domain,-d", *set_domain, "Cookie domain");
    cookies_set->add_option("--path", *set_path, "Cookie path");
    cookies_set->callback([ctx, result, set_name, set_value, set_domain, set_path]() {
        result->code = run_cmd(*ctx, "Network.setCookie", [&]() {
            auto client = connect_to_page(*ctx);
            NetworkDomain d(*client);
            return d.set_cookie(*set_name, *set_value, *set_domain, *set_path);
        });
        result->ran = true;
    });

    // cookies clear
    cookies->add_subcommand("clear", "Delete all cookies")
        ->callback([ctx, result]() {
            result->code = run_cmd(*ctx, "Network.clearBrowserCookies", [&]() {
                auto client = connect_to_page(*ctx);
                NetworkDomain d(*client);
                return d.clear_browser_cookies();
            });
            result->ran = true;
        });

    auto* network = app.add_subcommand("network",
        "Capture network requests / fetch response bodies");
    network->require_subcommand(0, 1);

    auto net_timeout = std::make_shared<int>(10);
    auto net_filter = std::make_shared<std::string>();
    auto* net_log = network->add_subcommand("log",
        "Capture network activity for N seconds, then print");
    net_log->add_option("--timeout", *net_timeout,
                        "Capture duration in seconds")->capture_default_str();
    net_log->add_option("--url-filter", *net_filter,
                        "Only show requests whose URL contains this substring");
    net_log->callback([ctx, result, net_timeout, net_filter]() {
        try {
            auto client = connect_to_page(*ctx);
            NetworkDomain d(*client);
            auto cap = std::make_shared<NetworkCapture>();

            auto t_req = client->on_event("Network.requestWillBeSent",
                [cap](const nlohmann::json& p) {
                    std::lock_guard<std::mutex> lk(cap->mu);
                    std::string id = p.value("requestId", "");
                    auto& r = cap->requests[id];
                    r.request_id = id;
                    auto req = p.value("request", nlohmann::json::object());
                    r.method = req.value("method", "");
                    r.url = req.value("url", "");
                    r.type = p.value("type", "");
                });
            auto t_resp = client->on_event("Network.responseReceived",
                [cap](const nlohmann::json& p) {
                    std::lock_guard<std::mutex> lk(cap->mu);
                    std::string id = p.value("requestId", "");
                    auto& r = cap->requests[id];
                    r.request_id = id;
                    auto resp = p.value("response", nlohmann::json::object());
                    r.status = resp.value("status", 0);
                    r.mime_type = resp.value("mimeType", "");
                });
            auto t_fin = client->on_event("Network.loadingFinished",
                [cap](const nlohmann::json& p) {
                    std::lock_guard<std::mutex> lk(cap->mu);
                    auto it = cap->requests.find(p.value("requestId", ""));
                    if (it != cap->requests.end()) it->second.finished = true;
                });
            auto t_fail = client->on_event("Network.loadingFailed",
                [cap](const nlohmann::json& p) {
                    std::lock_guard<std::mutex> lk(cap->mu);
                    auto it = cap->requests.find(p.value("requestId", ""));
                    if (it != cap->requests.end()) {
                        it->second.failed = true;
                        it->second.error = p.value("errorText", "");
                    }
                });

            d.enable();
            std::this_thread::sleep_for(
                std::chrono::seconds(*net_timeout));
            client->off_event(t_req);
            client->off_event(t_resp);
            client->off_event(t_fin);
            client->off_event(t_fail);
            try { d.disable(); } catch (...) {}

            nlohmann::json arr = nlohmann::json::array();
            {
                std::lock_guard<std::mutex> lk(cap->mu);
                for (const auto& kv : cap->requests) {
                    const auto& r = kv.second;
                    if (!net_filter->empty() &&
                        r.url.find(*net_filter) == std::string::npos) continue;
                    arr.push_back({
                        {"requestId", r.request_id},
                        {"method", r.method},
                        {"url", r.url},
                        {"type", r.type},
                        {"status", r.status},
                        {"mimeType", r.mime_type},
                        {"finished", r.finished},
                        {"failed", r.failed},
                        {"error", r.error},
                    });
                }
            }
            if (ctx->format == Format::Table) {
                std::vector<std::vector<std::string>> rows;
                for (const auto& el : arr) {
                    rows.push_back({
                        el.value("method", ""),
                        el.value("url", ""),
                        el.value("status", 0) ? std::to_string(el["status"].get<int>()) : "",
                        el.value("type", ""),
                        el.value("mimeType", ""),
                    });
                }
                print_table(*ctx, {"method","url","status","type","mimeType"}, rows);
            } else {
                print(*ctx, arr);
            }
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: network log failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: network log failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    auto net_get_id = std::make_shared<std::string>();
    auto* net_get = network->add_subcommand("get",
        "Get the response body for a requestId (from network log)");
    net_get->add_option("requestId", *net_get_id, "Network request ID")->required();
    net_get->callback([ctx, result, net_get_id]() {
        result->code = run_cmd(*ctx, "Network.getResponseBody", [&]() {
            auto client = connect_to_page(*ctx);
            NetworkDomain d(*client);
            return d.get_response_body(*net_get_id);
        });
        result->ran = true;
    });
}

} // namespace cdpcli::domains
