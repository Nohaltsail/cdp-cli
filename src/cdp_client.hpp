// cdp_client.hpp — WebSocket JSON-RPC client for Chrome DevTools Protocol
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <queue>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace cdpcli {

// Thrown when CDP returns an error response, or when the WebSocket is
// disconnected during a blocking call.
class CdpError : public std::runtime_error {
public:
    explicit CdpError(const std::string& msg) : std::runtime_error(msg) {}
};

// Connection options used by CdpClient::connect.
struct ConnectOptions {
    std::chrono::milliseconds timeout = std::chrono::seconds(10);
    // If false, fall back to "open" detection but don't fail on no-Open frame.
    bool wait_for_open = true;
};

// A subscription token returned by on_event(); pass to off_event() to remove.
using EventToken = std::size_t;

// CDP event handler signature. Receives the event `params` object.
using EventHandler = std::function<void(const nlohmann::json&)>;

// CdpClient is a thin synchronous wrapper over ix::WebSocket. It exposes
// a request/response API (send) and a fan-out event API (on_event /
// wait_for_event). All public methods are thread-safe.
class CdpClient {
public:
    explicit CdpClient(std::string ws_url);
    ~CdpClient();

    CdpClient(const CdpClient&) = delete;
    CdpClient& operator=(const CdpClient&) = delete;

    // Connect to the WebSocket endpoint. Returns true on success.
    bool connect(const ConnectOptions& opts = {});

    // True if currently connected.
    bool is_connected() const noexcept;

    // Send a CDP command, block for the response. Throws CdpError on error
    // response or timeout. `method` is e.g. "Page.navigate"; `params` may be
    // {} for a parameterless command.
    nlohmann::json send(const std::string& method,
                        const nlohmann::json& params = nlohmann::json::object(),
                        std::chrono::milliseconds timeout = std::chrono::seconds(30));

    // Register a handler for an event name (e.g. "Page.loadEventFired").
    // Returns a token usable with off_event().
    EventToken on_event(const std::string& name, EventHandler handler);

    // Remove a previously registered event handler.
    void off_event(EventToken token);

    // Block until the next event with the given name arrives, or timeout.
    // Returns the event params, or throws CdpError on timeout/disconnect.
    nlohmann::json wait_for_event(const std::string& name,
                                  std::chrono::milliseconds timeout =
                                      std::chrono::seconds(60));

    // Close the WebSocket and join the receive thread. Idempotent.
    void close();

private:
    // Internal dispatch for a received text frame.
    void dispatch_message(const std::string& text);

    // Configuration
    std::string ws_url_;

    // WebSocket implementation detail (defined in the .cpp) — opaque pointer
    // to avoid leaking ix::WebSocket header into this header.
    struct Impl;
    std::unique_ptr<Impl> impl_;

    // Id counter for outgoing requests.
    std::atomic<std::int64_t> next_id_{1};

    // Pending requests: id → shared state for the response.
    struct Pending {
        std::mutex mu;
        std::condition_variable cv;
        bool fulfilled = false;
        bool error = false;
        nlohmann::json result;       // when fulfilled and !error
        std::string error_msg;
    };
    std::mutex pending_mu_;
    std::unordered_map<std::int64_t, std::shared_ptr<Pending>> pending_;

    // Event handlers
    std::mutex handlers_mu_;
    std::unordered_map<std::string, std::vector<std::pair<EventToken, EventHandler>>> handlers_;
    std::atomic<EventToken> next_token_{1};

    // wait_for_event state
    std::mutex wait_mu_;
    std::condition_variable wait_cv_;
    std::unordered_map<std::string, std::queue<nlohmann::json>> wait_queues_;
    std::atomic<bool> stopped_{false};
};

} // namespace cdpcli
