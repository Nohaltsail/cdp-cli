// domains/browser.cpp — Browser domain CLI registration.
#include "browser.hpp"

#include "../session.hpp"

namespace cdpcli::domains {

void register_browser_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                               std::shared_ptr<CommandResult> result) {
    app.add_subcommand("version",
        "Show browser version (calls Browser.getVersion)")
        ->callback([ctx, result]() {
            result->code = run_cmd(*ctx, "Browser.getVersion", [&]() {
                auto client = connect_to_browser(*ctx);
                BrowserDomain d(*client);
                return d.get_version();
            }, TableSpec{
                {"product", "protocol", "userAgent", "jsVersion", "revision"},
                {
                    [](const nlohmann::json& r){ return r.value("product", ""); },
                    [](const nlohmann::json& r){ return r.value("protocolVersion", ""); },
                    [](const nlohmann::json& r){ return r.value("userAgent", ""); },
                    [](const nlohmann::json& r){ return r.value("jsVersion", ""); },
                    [](const nlohmann::json& r){ return r.value("revision", ""); },
                },
            });
            result->ran = true;
        });
}

} // namespace cdpcli::domains
