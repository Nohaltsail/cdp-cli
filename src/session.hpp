// session.hpp — connection lifecycle for a single CDP command.
//
// Hides three concerns that previously leaked into commands.cpp:
//   1. HTTP discovery (find_target / browser_ws_url)
//   2. ws://127.0.0.1 → ws://localhost rewrite (Chrome v124+ rejects raw-IP Host)
//   3. Page.enable side-effect when subscribing to Page events
#pragma once

#include "cdp_client.hpp"
#include "context.hpp"

#include <memory>
#include <string>

namespace cdpcli {

// Rewrite ws://127.0.0.1:PORT/... → ws://localhost:PORT/...
// Recent Chrome/Edge rejects raw-IP Host header on WS upgrade. Returns the
// input unchanged for any other URL.
std::string normalize_ws_url(const std::string& url);

// Connect to a page-level target. Resolves ctx.target_spec via /json/list,
// connects to its webSocketDebuggerUrl. When enable_page_domain is true, calls
// Page.enable after connecting so Page.* events start flowing.
// Throws CdpError on failure (no target, WS connect failed).
std::unique_ptr<CdpClient> connect_to_page(const Context& ctx,
                                           bool enable_page_domain = false);

// Connect to the browser-level endpoint (/devtools/browser). Used for
// Browser.* and Target.* commands. Throws CdpError on failure.
std::unique_ptr<CdpClient> connect_to_browser(const Context& ctx);

} // namespace cdpcli
