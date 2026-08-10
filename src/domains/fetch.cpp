// domains/fetch.cpp — fetch block / fetch mock
#include "fetch.hpp"

#include "../output.hpp"
#include "../platform.hpp"
#include "../session.hpp"

#include <chrono>
#include <condition_variable>
#include <iostream>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <thread>

namespace cdpcli::domains {

namespace {

struct FetchPaused {
    std::string request_id;
    std::string url;
};

struct FetchCapture {
    std::mutex mu;
    std::condition_variable cv;
    std::queue<FetchPaused> paused;
    bool done = false;
};

} // namespace

void register_fetch_commands(CLI::App& app,
                              std::shared_ptr<Context> ctx,
                              std::shared_ptr<CommandResult> result) {
    auto* fetch = app.add_subcommand("fetch",
        "Intercept / block / mock network requests");
    fetch->require_subcommand(0, 1);

    // fetch block --url-pattern <substr> [--timeout N]
    auto block_pattern = std::make_shared<std::string>();
    auto block_timeout = std::make_shared<int>(10);
    auto* block = fetch->add_subcommand("block",
        "Block requests whose URL contains a substring");
    block->add_option("--url-pattern", *block_pattern,
                      "URL substring to match")->required();
    block->add_option("--timeout", *block_timeout,
                     "Duration in seconds")->capture_default_str();
    block->callback([ctx, result, block_pattern, block_timeout]() {
        try {
            auto client = connect_to_page(*ctx);
            FetchDomain d(*client);
            auto cap = std::make_shared<FetchCapture>();
            CdpClient* raw = client.get();

            auto token = client->on_event("Fetch.requestPaused",
                [cap](const nlohmann::json& p) {
                    FetchPaused item;
                    item.request_id = p.value("requestId", "");
                    auto req = p.value("request", nlohmann::json::object());
                    item.url = req.value("url", "");
                    {
                        std::lock_guard<std::mutex> lk(cap->mu);
                        cap->paused.push(std::move(item));
                    }
                    cap->cv.notify_one();
                });

            std::thread worker([raw, cap, block_pattern]() {
                while (true) {
                    FetchPaused item;
                    {
                        std::unique_lock<std::mutex> lk(cap->mu);
                        cap->cv.wait(lk, [&] {
                            return cap->done || !cap->paused.empty();
                        });
                        if (cap->done && cap->paused.empty()) break;
                        if (cap->paused.empty()) continue;
                        item = std::move(cap->paused.front());
                        cap->paused.pop();
                    }
                    try {
                        if (item.url.find(*block_pattern) != std::string::npos) {
                            raw->send("Fetch.failRequest", {
                                {"requestId", item.request_id},
                                {"errorReason", "BlockedByClient"},
                            });
                        } else {
                            raw->send("Fetch.continueRequest", {
                                {"requestId", item.request_id},
                            });
                        }
                    } catch (...) {}
                }
            });

            d.enable({{{"requestStage", "Request"}}});
            std::this_thread::sleep_for(
                std::chrono::seconds(*block_timeout));
            {
                std::lock_guard<std::mutex> lk(cap->mu);
                cap->done = true;
            }
            cap->cv.notify_all();
            client->off_event(token);
            try { d.disable(); } catch (...) {}
            worker.join();
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: fetch block failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: fetch block failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // fetch mock --url-pattern <substr> --status <N> --body <text> [--timeout N]
    auto mock_pattern = std::make_shared<std::string>();
    auto mock_status = std::make_shared<int>(200);
    auto mock_body = std::make_shared<std::string>();
    auto mock_ct = std::make_shared<std::string>("application/json");
    auto mock_timeout = std::make_shared<int>(10);
    auto* mock = fetch->add_subcommand("mock",
        "Mock responses for requests matching a URL pattern");
    mock->add_option("--url-pattern", *mock_pattern,
                     "URL substring to match")->required();
    mock->add_option("--status", *mock_status,
                     "HTTP status code")->capture_default_str();
    mock->add_option("--body", *mock_body, "Response body (plain text)")->required();
    mock->add_option("--content-type", *mock_ct,
                     "Content-Type header")->capture_default_str();
    mock->add_option("--timeout", *mock_timeout,
                     "Duration in seconds")->capture_default_str();
    mock->callback([ctx, result, mock_pattern, mock_status, mock_body,
                    mock_ct, mock_timeout]() {
        try {
            auto client = connect_to_page(*ctx);
            FetchDomain d(*client);
            auto cap = std::make_shared<FetchCapture>();
            CdpClient* raw = client.get();
            std::string body_b64 = base64_encode(*mock_body);

            auto token = client->on_event("Fetch.requestPaused",
                [cap](const nlohmann::json& p) {
                    FetchPaused item;
                    item.request_id = p.value("requestId", "");
                    auto req = p.value("request", nlohmann::json::object());
                    item.url = req.value("url", "");
                    {
                        std::lock_guard<std::mutex> lk(cap->mu);
                        cap->paused.push(std::move(item));
                    }
                    cap->cv.notify_one();
                });

            std::thread worker([raw, cap, mock_pattern, mock_status, body_b64,
                                 mock_ct]() {
                while (true) {
                    FetchPaused item;
                    {
                        std::unique_lock<std::mutex> lk(cap->mu);
                        cap->cv.wait(lk, [&] {
                            return cap->done || !cap->paused.empty();
                        });
                        if (cap->done && cap->paused.empty()) break;
                        if (cap->paused.empty()) continue;
                        item = std::move(cap->paused.front());
                        cap->paused.pop();
                    }
                    try {
                        if (item.url.find(*mock_pattern) != std::string::npos) {
                            raw->send("Fetch.fulfillRequest", {
                                {"requestId", item.request_id},
                                {"responseCode", *mock_status},
                                {"body", body_b64},
                                {"responseHeaders", nlohmann::json::array({
                                    {{"name", "Content-Type"},
                                     {"value", *mock_ct}},
                                })},
                            });
                        } else {
                            raw->send("Fetch.continueRequest", {
                                {"requestId", item.request_id},
                            });
                        }
                    } catch (...) {}
                }
            });

            d.enable({{{"requestStage", "Request"}}});
            std::this_thread::sleep_for(
                std::chrono::seconds(*mock_timeout));
            {
                std::lock_guard<std::mutex> lk(cap->mu);
                cap->done = true;
            }
            cap->cv.notify_all();
            client->off_event(token);
            try { d.disable(); } catch (...) {}
            worker.join();
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: fetch mock failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: fetch mock failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::domains
