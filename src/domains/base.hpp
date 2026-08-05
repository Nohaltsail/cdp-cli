// domains/base.hpp — base class for all CDP domain wrappers.
//
// Subclassing pattern (every domain file follows this):
//   - Subclass sets domain_ to the CDP domain name (e.g. "Page")
//   - Each method mirrors one CDP command (camelCase), e.g. navigate()
//     corresponds to "Page.navigate"
//   - send() prepends "<domain>." automatically; pass only the command part
//
// Return values are raw nlohmann::json — the CLI layer formats output. We
// deliberately do NOT introduce typed result structs (YAGNI): the CLI's only
// consumer is print/table/json/yaml formatting, which works on raw JSON fine.
#pragma once

#include "../cdp_client.hpp"
#include "../errors.hpp"

#include <nlohmann/json.hpp>
#include <string>

namespace cdpcli::domains {

class BaseDomain {
public:
    BaseDomain(CdpClient& client, std::string domain_name)
        : client_(client), domain_(std::move(domain_name)) {}

    // Send a CDP command. `method` is the command part (e.g. "navigate");
    // the domain prefix is applied automatically.
    nlohmann::json send(const std::string& method,
                        const nlohmann::json& params = nlohmann::json::object()) {
        std::string full = domain_.empty() ? method : (domain_ + "." + method);
        return client_.send(full, params);
    }

    // Access the underlying client (for wait_for_event, on_event, etc.).
    CdpClient& client() noexcept { return client_; }

protected:
    CdpClient& client_;
    std::string domain_;
};

} // namespace cdpcli::domains
