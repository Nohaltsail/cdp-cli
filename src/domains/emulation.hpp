// domains/emulation.hpp — CDP Emulation domain + Network UA/throttling wrappers.
//
// The `emulate` command group spans Emulation.* (device metrics, geolocation,
// timezone) and Network.* (user-agent, network conditions). Grouped under
// `emulate` because they all set up an emulated environment for testing.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>
#include <string>

namespace cdpcli::domains {

class EmulationDomain : public BaseDomain {
public:
    explicit EmulationDomain(CdpClient& client)
        : BaseDomain(client, "Emulation") {}

    nlohmann::json set_device_metrics(int width, int height) {
        return send("setDeviceMetricsOverride", {
            {"width", width}, {"height", height},
            {"deviceScaleFactor", 1.0}, {"mobile", false},
        });
    }
    nlohmann::json clear_device_metrics() {
        return send("clearDeviceMetricsOverride");
    }
    nlohmann::json set_geolocation(double lat, double lng) {
        return send("setGeolocationOverride", {{"latitude", lat}, {"longitude", lng}});
    }
    nlohmann::json clear_geolocation() {
        return send("clearGeolocationOverride");
    }
    nlohmann::json set_timezone(const std::string& tz) {
        return send("setTimezoneOverride", {{"timezoneId", tz}});
    }
    nlohmann::json clear_timezone() {
        return send("clearTimezoneOverride");
    }
};

void register_emulation_commands(CLI::App& app,
                                 std::shared_ptr<Context> ctx,
                                 std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
