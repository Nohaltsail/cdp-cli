// domains/page.hpp — CDP Page domain wrapper + CLI registration.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>
#include <string>

namespace cdpcli::domains {

class PageDomain : public BaseDomain {
public:
    explicit PageDomain(CdpClient& client)
        : BaseDomain(client, "Page") {}

    nlohmann::json navigate(const std::string& url) {
        return send("navigate", {{"url", url}});
    }
    nlohmann::json reload(bool ignore_cache = false) {
        nlohmann::json params;
        if (ignore_cache) params["ignoreCache"] = true;
        return send("reload", params);
    }
    nlohmann::json capture_screenshot(const std::string& format, int quality, bool fullpage) {
        nlohmann::json params = {{"format", format}};
        if (format == "jpeg") params["quality"] = quality;
        if (fullpage) {
            params["captureBeyondViewport"] = true;
            params["fromSurface"] = true;
        }
        return send("captureScreenshot", params);
    }
    nlohmann::json print_to_pdf(bool landscape, const std::string& paper_format) {
        nlohmann::json params;
        if (landscape) params["landscape"] = true;
        if (!paper_format.empty()) params["paperFormat"] = paper_format;
        params["printBackground"] = true;
        return send("printToPDF", params);
    }
};

void register_page_commands(CLI::App& app,
                            std::shared_ptr<Context> ctx,
                            std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
