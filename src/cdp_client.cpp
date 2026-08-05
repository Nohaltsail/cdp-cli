// cdp_client.cpp — CdpClient implementation using IXWebSocket
#include "cdp_client.hpp"

#include <ixwebsocket/IXWebSocket.h>
#include <ixwebsocket/IXWebSocketMessage.h>
#include <ixwebsocket/IXCancellationRequest.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>

namespace cdpcli {

struct CdpClient::Impl {
    ix::WebSocket ws;
    std::mutex ws_mu;
    std::atomic<bool> open{false};
    std::atomic<bool> closed_by_user{false};

    // Synchronize connect waiting for Open frame.
    std::mutex open_mu;
    std::condition_variable open_cv;
    std::atomic<bool> open_signaled{false};

    Impl() = default;
};

CdpClient::CdpClient(std::string ws_url)
    : ws_url_(std::move(ws_url)), impl_(std::make_unique<Impl>()) {
    // Recent Chromium/Edge (v124+) only accept WS upgrade requests whose
    // Origin header is absent OR matches a loaded chrome-extension://.
    // IXWebSocket auto-adds "Origin: ws://host:port" if not explicitly set,
    // which Edge refuses with HTTP 403. We override it with an empty value
    // so the Origin header is sent but treated as "absent" by Edge's check.
    impl_->ws.setExtraHeaders({{"Origin", ""}});
}

CdpClient::~CdpClient() {
    try {
        close();
    } catch (...) {}
}

bool CdpClient::connect(const ConnectOptions& opts) {
    impl_->ws.setUrl(ws_url_);
    impl_->ws.setOnMessageCallback(
        [this](const ix::WebSocketMessagePtr& msg) {
            if (const char* dbg = std::getenv("CDP_CLI_DEBUG")) {
                (void)dbg;
                const char* type_name = "Unknown";
                switch (msg->type) {
                    case ix::WebSocketMessageType::Open: type_name = "Open"; break;
                    case ix::WebSocketMessageType::Message: type_name = "Message"; break;
                    case ix::WebSocketMessageType::Close: type_name = "Close"; break;
                    case ix::WebSocketMessageType::Error: type_name = "Error"; break;
                    case ix::WebSocketMessageType::Ping: type_name = "Ping"; break;
                    case ix::WebSocketMessageType::Pong: type_name = "Pong"; break;
                }
                std::fprintf(stderr, "[cdp-cli DEBUG ws] msg type=%s", type_name);
                if (msg->type == ix::WebSocketMessageType::Error) {
                    std::fprintf(stderr, " reason='%s' retries=%d",
                                 msg->errorInfo.reason.c_str(),
                                 msg->errorInfo.retries);
                }
                if (msg->type == ix::WebSocketMessageType::Close) {
                    std::fprintf(stderr, " code=%d reason='%s'",
                                 msg->closeInfo.code,
                                 msg->closeInfo.reason.c_str());
                }
                std::fprintf(stderr, "\n");
            }
            if (msg->type == ix::WebSocketMessageType::Open) {
                {
                    std::lock_guard<std::mutex> lk(impl_->open_mu);
                    impl_->open_signaled = true;
                impl_->open = true;
                }
                impl_->open_cv.notify_all();
            } else if (msg->type == ix::WebSocketMessageType::Message) {
                if (std::getenv("CDP_CLI_DEBUG") != nullptr) {
                    std::fprintf(stderr, "[cdp-cli DEBUG ws] msg text='%.500s'\n",
                                 msg->str.c_str());
                }
                dispatch_message(msg->str);
            } else if (msg->type == ix::WebSocketMessageType::Close) {
                std::lock_guard<std::mutex> lk(impl_->open_mu);
                impl_->open = false;
                impl_->open_signaled = true;
                impl_->open_cv.notify_all();
                // Wake up any pending sends.
                {
                    std::lock_guard<std::mutex> plk(pending_mu_);
                    for (auto& kv : pending_) {
                        std::lock_guard<std::mutex> pvlk(kv.second->mu);
                        kv.second->error = true;
                        kv.second->error_msg = "connection closed";
                        kv.second->fulfilled = true;
                        kv.second->cv.notify_all();
                    }
                }
                // Wake up wait_for_event.
                wait_cv_.notify_all();
            } else if (msg->type == ix::WebSocketMessageType::Error) {
                if (!impl_->open.load()) {
                    std::lock_guard<std::mutex> lk(impl_->open_mu);
                    impl_->open_signaled = true;
                    impl_->open_cv.notify_all();
                }
            }
        });

    impl_->open_signaled = false;
    impl_->closed_by_user = false;

    // IXWebSocket::start() is non-blocking; it spawns its own thread.
    impl_->ws.start();

    if (opts.wait_for_open) {
        std::unique_lock<std::mutex> lk(impl_->open_mu);
        bool ok = impl_->open_cv.wait_for(lk, opts.timeout, [this] {
            return impl_->open_signaled.load();
        });
        if (!ok) {
            impl_->ws.stop();
            return false;
        }
        return impl_->open.load();
    }
    return true;
}

bool CdpClient::is_connected() const noexcept {
    return impl_->open.load();
}

nlohmann::json CdpClient::send(const std::string& method,
                                const nlohmann::json& params,
                                std::chrono::milliseconds timeout) {
    if (!is_connected()) {
        throw CdpError("not connected");
    }
    auto id = next_id_.fetch_add(1);
    auto pend = std::make_shared<Pending>();

    {
        std::lock_guard<std::mutex> lk(pending_mu_);
        pending_[id] = pend;
    }

    nlohmann::json req = {
        {"id", id},
        {"method", method},
    };
    if (!params.is_null()) {
        req["params"] = params;
    }
    std::string text = req.dump();

    bool sent;
    {
        std::lock_guard<std::mutex> lk(impl_->ws_mu);
        auto info = impl_->ws.sendText(text);
        sent = info.success;
    }

    if (!sent) {
        std::lock_guard<std::mutex> lk(pending_mu_);
        pending_.erase(id);
        throw CdpError("failed to send WebSocket frame: " + method);
    }

    // Wait for response.
    std::unique_lock<std::mutex> lk(pend->mu);
    bool got = pend->cv.wait_for(lk, timeout, [&] {
        return pend->fulfilled;
    });

    {
        std::lock_guard<std::mutex> plk(pending_mu_);
        pending_.erase(id);
    }

    if (!got) {
        throw CdpError("timeout waiting for response to " + method);
    }
    if (pend->error) {
        throw CdpError(pend->error_msg);
    }
    return pend->result;
}

EventToken CdpClient::on_event(const std::string& name, EventHandler handler) {
    auto token = next_token_.fetch_add(1);
    std::lock_guard<std::mutex> lk(handlers_mu_);
    handlers_[name].emplace_back(token, std::move(handler));
    return token;
}

void CdpClient::off_event(EventToken token) {
    std::lock_guard<std::mutex> lk(handlers_mu_);
    for (auto& kv : handlers_) {
        auto& vec = kv.second;
        for (auto it = vec.begin(); it != vec.end(); ++it) {
            if (it->first == token) {
                vec.erase(it);
                return;
            }
        }
    }
}

nlohmann::json CdpClient::wait_for_event(const std::string& name,
                                          std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lk(wait_mu_);
    auto it = wait_queues_.find(name);
    if (it == wait_queues_.end()) {
        // Pre-create empty queue.
        wait_queues_[name] = std::queue<nlohmann::json>{};
        it = wait_queues_.find(name);
    }
    bool got = wait_cv_.wait_for(lk, timeout, [this, name] {
        if (stopped_.load()) return true;
        auto qit = wait_queues_.find(name);
        return qit != wait_queues_.end() && !qit->second.empty();
    });
    if (stopped_.load()) {
        throw CdpError("connection closed while waiting for event " + name);
    }
    if (!got || it->second.empty()) {
        throw CdpError("timeout waiting for event " + name);
    }
    auto result = std::move(it->second.front());
    it->second.pop();
    return result;
}

void CdpClient::close() {
    if (stopped_.exchange(true)) return;
    impl_->closed_by_user = true;
    impl_->ws.stop();
    impl_->open = false;
    // Wake up pending requests.
    {
        std::lock_guard<std::mutex> lk(pending_mu_);
        for (auto& kv : pending_) {
            std::lock_guard<std::mutex> pvlk(kv.second->mu);
            kv.second->error = true;
            kv.second->error_msg = "connection closed";
            kv.second->fulfilled = true;
            kv.second->cv.notify_all();
        }
        pending_.clear();
    }
    wait_cv_.notify_all();
}

void CdpClient::dispatch_message(const std::string& text) {
    nlohmann::json msg;
    try {
        msg = nlohmann::json::parse(text);
    } catch (const std::exception& e) {
        // Malformed JSON; ignore.
        return;
    }
    if (!msg.is_object()) return;

    // Response to a request?
    if (msg.contains("id")) {
        std::int64_t id = 0;
        try {
            id = msg["id"].get<std::int64_t>();
        } catch (...) {
            return;
        }
        std::shared_ptr<Pending> pend;
        {
            std::lock_guard<std::mutex> lk(pending_mu_);
            auto it = pending_.find(id);
            if (it == pending_.end()) return;  // unknown id — drop
            pend = it->second;
        }
        std::lock_guard<std::mutex> lk(pend->mu);
        if (msg.contains("error")) {
            // CDP error: {"id":..,"error":{"code":..,"message":..}}
            std::string err_msg;
            try {
                err_msg = msg["error"].dump();
            } catch (...) {
                err_msg = "unknown error";
            }
            pend->error = true;
            pend->error_msg = err_msg;
        } else if (msg.contains("result")) {
            pend->result = msg["result"];
        } else {
            pend->result = nlohmann::json::object();
        }
        pend->fulfilled = true;
        pend->cv.notify_all();
        return;
    }

    // Otherwise it's an event: {"method":"Domain.event","params":{...}}
    if (!msg.contains("method")) return;
    std::string name;
    try {
        name = msg["method"].get<std::string>();
    } catch (...) {
        return;
    }
    nlohmann::json params = msg.value("params", nlohmann::json::object());

    // Push to wait_for_event queues.
    {
        std::lock_guard<std::mutex> lk(wait_mu_);
        wait_queues_[name].push(params);
    }
    wait_cv_.notify_all();

    // Fan out to registered handlers (call copy of handlers under lock,
    // then invoke without the lock held).
    std::vector<EventHandler> to_call;
    {
        std::lock_guard<std::mutex> lk(handlers_mu_);
        auto it = handlers_.find(name);
        if (it != handlers_.end()) {
            for (const auto& kv : it->second) {
                to_call.push_back(kv.second);
            }
        }
    }
    for (const auto& h : to_call) {
        try { h(params); } catch (...) {}
    }
}

} // namespace cdpcli
