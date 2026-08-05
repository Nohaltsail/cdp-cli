// domains/network.cpp — Network domain CLI registration (cookies get/set/clear).
#include "network.hpp"

#include "../output.hpp"
#include "../session.hpp"

#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace cdpcli::domains {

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
}

} // namespace cdpcli::domains
