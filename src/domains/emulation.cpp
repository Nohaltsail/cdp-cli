// domains/emulation.cpp — emulate device/ua/geo/network/timezone/reset
#include "emulation.hpp"

#include "../output.hpp"
#include "../session.hpp"

#include <iostream>
#include <memory>
#include <string>

namespace cdpcli::domains {

void register_emulation_commands(CLI::App& app,
                                 std::shared_ptr<Context> ctx,
                                 std::shared_ptr<CommandResult> result) {
    auto* emulate = app.add_subcommand("emulate",
        "Emulate device metrics, UA, geolocation, network, timezone");
    emulate->require_subcommand(0, 1);

    // emulate device [--width] [--height]
    auto dev_w = std::make_shared<int>(390);
    auto dev_h = std::make_shared<int>(844);
    auto* dev = emulate->add_subcommand("device",
        "Set device metrics (viewport size)");
    dev->add_option("--width", *dev_w, "Viewport width")->capture_default_str();
    dev->add_option("--height", *dev_h, "Viewport height")->capture_default_str();
    dev->callback([ctx, result, dev_w, dev_h]() {
        result->code = run_cmd(*ctx, "Emulation.setDeviceMetricsOverride", [&]() {
            auto client = connect_to_page(*ctx);
            EmulationDomain d(*client);
            return d.set_device_metrics(*dev_w, *dev_h);
        });
        result->ran = true;
    });

    // emulate ua <user-agent>
    auto ua_str = std::make_shared<std::string>();
    auto* ua = emulate->add_subcommand("ua", "Set User-Agent override");
    ua->add_option("user-agent", *ua_str, "User-Agent string")->required();
    ua->callback([ctx, result, ua_str]() {
        result->code = run_cmd(*ctx, "Network.setUserAgentOverride", [&]() {
            auto client = connect_to_page(*ctx);
            return client->send("Network.setUserAgentOverride",
                                {{"userAgent", *ua_str}});
        });
        result->ran = true;
    });

    // emulate geo --lat --lng
    auto geo_lat = std::make_shared<double>(0);
    auto geo_lng = std::make_shared<double>(0);
    auto* geo = emulate->add_subcommand("geo", "Set geolocation override");
    geo->add_option("--lat", *geo_lat, "Latitude")->required()->capture_default_str();
    geo->add_option("--lng", *geo_lng, "Longitude")->required()->capture_default_str();
    geo->callback([ctx, result, geo_lat, geo_lng]() {
        result->code = run_cmd(*ctx, "Emulation.setGeolocationOverride", [&]() {
            auto client = connect_to_page(*ctx);
            EmulationDomain d(*client);
            return d.set_geolocation(*geo_lat, *geo_lng);
        });
        result->ran = true;
    });

    // emulate network <offline|slow-3g|4g|none>
    auto net_mode = std::make_shared<std::string>();
    auto* net = emulate->add_subcommand("network",
        "Emulate network conditions");
    net->add_option("mode", *net_mode,
                    "offline|slow-3g|4g|none")->required()
       ->check(CLI::IsMember({"offline", "slow-3g", "4g", "none"}));
    net->callback([ctx, result, net_mode]() {
        result->code = run_cmd(*ctx, "Network.emulateNetworkConditions", [&]() {
            auto client = connect_to_page(*ctx);
            if (*net_mode == "offline") {
                return client->send("Network.setOfflineMode",
                                    {{"offline", true}});
            }
            if (*net_mode == "none") {
                client->send("Network.setOfflineMode", {{"offline", false}});
                return client->send("Network.emulateNetworkConditions", {
                    {"offline", false},
                    {"latency", 0},
                    {"downloadThroughput", -1},
                    {"uploadThroughput", -1},
                });
            }
            // slow-3g: ~50KB/s down, ~10KB/s up, 2s latency
            // 4g:     ~4MB/s down, ~1MB/s up, 20ms latency
            int latency = (*net_mode == "slow-3g") ? 2000 : 20;
            double dl = (*net_mode == "slow-3g") ? 51200.0 : 4096000.0;
            double ul = (*net_mode == "slow-3g") ? 10240.0 : 1024000.0;
            return client->send("Network.emulateNetworkConditions", {
                {"offline", false},
                {"latency", latency},
                {"downloadThroughput", dl},
                {"uploadThroughput", ul},
            });
        });
        result->ran = true;
    });

    // emulate timezone <tz>
    auto tz_str = std::make_shared<std::string>();
    auto* tz = emulate->add_subcommand("timezone",
        "Set timezone override (e.g. America/New_York)");
    tz->add_option("timezone", *tz_str, "IANA timezone ID")->required();
    tz->callback([ctx, result, tz_str]() {
        result->code = run_cmd(*ctx, "Emulation.setTimezoneOverride", [&]() {
            auto client = connect_to_page(*ctx);
            EmulationDomain d(*client);
            return d.set_timezone(*tz_str);
        });
        result->ran = true;
    });

    // emulate reset — clear all overrides
    emulate->add_subcommand("reset", "Clear all emulation overrides")
        ->callback([ctx, result]() {
            try {
                auto client = connect_to_page(*ctx);
                EmulationDomain d(*client);
                try { d.clear_device_metrics(); } catch (...) {}
                try { d.clear_geolocation(); } catch (...) {}
                try { d.clear_timezone(); } catch (...) {}
                try { client->send("Network.setOfflineMode",
                                    {{"offline", false}}); } catch (...) {}
                try { client->send("Network.emulateNetworkConditions", {
                    {"offline", false}, {"latency", 0},
                    {"downloadThroughput", -1}, {"uploadThroughput", -1},
                }); } catch (...) {}
                nlohmann::json r = {{"reset", true}};
                print(*ctx, r);
                result->code = static_cast<int>(ExitCode::OK);
            } catch (const CdpError& e) {
                std::cerr << "cdp-cli: emulate reset failed: " << e.what() << "\n";
                result->code = static_cast<int>(ExitCode::CdpMethodError);
            } catch (const std::exception& e) {
                std::cerr << "cdp-cli: emulate reset failed: " << e.what() << "\n";
                result->code = static_cast<int>(ExitCode::IOError);
            }
            result->ran = true;
        });
}

} // namespace cdpcli::domains
