// domains/fetch.hpp — CDP Fetch domain wrapper (request interception).
//
// Fetch.requestPaused events arrive on the WS receive thread. A handler
// can't call CdpClient::send() (it would deadlock waiting for a response
// that can't be dispatched — the receive thread is busy running the handler).
// So fetch.cpp uses a worker thread to drain a queue of paused requests and
// respond to them (failRequest / fulfillRequest / continueRequest) from a
// separate thread.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>
#include <string>

namespace cdpcli::domains {

class FetchDomain : public BaseDomain {
public:
    explicit FetchDomain(CdpClient& client)
        : BaseDomain(client, "Fetch") {}

    void enable(const nlohmann::json& patterns) {
        send("enable", {{"patterns", patterns}});
    }
    void disable() { send("disable"); }
};

void register_fetch_commands(CLI::App& app,
                             std::shared_ptr<Context> ctx,
                             std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
