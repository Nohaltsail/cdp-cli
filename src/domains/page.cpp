// domains/page.cpp — Page domain CLI registration.
// navigate / reload use run_cmd; screenshot / pdf write raw bytes (binary
// output bypasses run_cmd's JSON formatter).
#include "page.hpp"

#include "../output.hpp"
#include "../platform.hpp"
#include "../session.hpp"

#include <chrono>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <string>

namespace cdpcli::domains {

void register_page_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                            std::shared_ptr<CommandResult> result) {
    // navigate <url> [--timeout <sec>]
    // Special: kicks off Page.navigate in a thread, then waits for
    // Page.loadEventFired (the event may already have fired by the time we
    // subscribe, hence the try/catch around wait_for_event).
    auto nav_url = std::make_shared<std::string>();
    auto nav_timeout = std::make_shared<int>(30);
    auto* nav = app.add_subcommand("navigate", "Navigate the active target to a URL");
    nav->add_option("url", *nav_url, "Destination URL")->required();
    nav->add_option("--timeout", *nav_timeout, "Load timeout (seconds)")->capture_default_str();
    nav->callback([ctx, result, nav_url, nav_timeout]() {
        try {
            auto client = connect_to_page(*ctx, /*enable_page=*/true);
            PageDomain d(*client);
            auto nav_future = std::async(std::launch::async, [&]() {
                return d.navigate(*nav_url);
            });
            try {
                (void)d.client().wait_for_event("Page.loadEventFired",
                                                 std::chrono::seconds(*nav_timeout));
            } catch (const CdpError&) { /* may have already fired */ }
            auto nav = nav_future.get();
            if (ctx->format == Format::Table) {
                std::vector<std::vector<std::string>> rows;
                rows.push_back({nav.value("frameId",""), nav.value("loaderId","")});
                print_table(*ctx, {"frameId", "loaderId"}, rows);
            } else {
                print(*ctx, nav);
            }
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: Page.navigate failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: navigate failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // reload [--ignore-cache]
    auto reload_ignore_cache = std::make_shared<bool>(false);
    auto* reload_cmd = app.add_subcommand("reload", "Reload the active page");
    reload_cmd->add_flag("--ignore-cache", *reload_ignore_cache, "Bypass the cache on reload");
    reload_cmd->callback([ctx, result, reload_ignore_cache]() {
        result->code = run_cmd(*ctx, "Page.reload", [&]() {
            auto client = connect_to_page(*ctx, /*enable_page=*/true);
            PageDomain d(*client);
            return d.reload(*reload_ignore_cache);
        });
        result->ran = true;
    });

    // screenshot [options] — writes raw bytes, bypasses run_cmd's formatter.
    auto shot_out = std::make_shared<std::string>();
    auto shot_format = std::make_shared<std::string>("png");
    auto shot_quality = std::make_shared<int>(80);
    auto shot_fullpage = std::make_shared<bool>(false);
    auto* shot = app.add_subcommand("screenshot", "Capture a screenshot of the page");
    shot->add_option("--out,-o", *shot_out, "Output file path (omit for stdout)");
    shot->add_option("--format", *shot_format, "Image format: png|jpeg")->capture_default_str();
    shot->add_option("--quality", *shot_quality, "JPEG quality 1-100 (jpeg only)")->capture_default_str();
    shot->add_flag("--fullpage", *shot_fullpage, "Capture beyond the viewport (whole page)");
    shot->callback([ctx, result, shot_out, shot_format, shot_quality, shot_fullpage]() {
        try {
            auto client = connect_to_page(*ctx);
            PageDomain d(*client);
            auto r = d.capture_screenshot(*shot_format, *shot_quality, *shot_fullpage);
            std::string data_b64 = r.value("data", "");
            if (data_b64.empty()) {
                std::cerr << "cdp-cli: screenshot returned no data\n";
                result->code = static_cast<int>(ExitCode::CdpMethodError);
            } else {
                auto bytes = base64_decode(data_b64);
                if (!shot_out->empty()) {
                    write_binary_file(std::filesystem::path(*shot_out),
                                      bytes.data(), bytes.size());
                    if (ctx->verbose) std::cerr << "[cdp-cli] wrote " << bytes.size()
                                                << " bytes to " << *shot_out << "\n";
                } else {
                    OutputFormatter(ctx->format, ctx->pretty).print_raw_bytes(bytes.data(), bytes.size());
                }
                result->code = static_cast<int>(ExitCode::OK);
            }
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: Page.captureScreenshot failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: screenshot failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // pdf [options] — same binary-output pattern as screenshot.
    auto pdf_out = std::make_shared<std::string>();
    auto pdf_landscape = std::make_shared<bool>(false);
    auto pdf_format = std::make_shared<std::string>("A4");
    auto* pdf_cmd = app.add_subcommand("pdf", "Print the page to PDF");
    pdf_cmd->add_option("--out,-o", *pdf_out, "Output file path (omit for stdout)");
    pdf_cmd->add_flag("--landscape", *pdf_landscape, "Landscape orientation");
    pdf_cmd->add_option("--paper-format", *pdf_format, "Paper format: A4|Letter|...")->capture_default_str();
    pdf_cmd->callback([ctx, result, pdf_out, pdf_landscape, pdf_format]() {
        try {
            auto client = connect_to_page(*ctx);
            PageDomain d(*client);
            auto r = d.print_to_pdf(*pdf_landscape, *pdf_format);
            std::string data_b64 = r.value("data", "");
            if (data_b64.empty()) {
                std::cerr << "cdp-cli: printToPDF returned no data\n";
                result->code = static_cast<int>(ExitCode::CdpMethodError);
            } else {
                auto bytes = base64_decode(data_b64);
                if (!pdf_out->empty()) {
                    write_binary_file(std::filesystem::path(*pdf_out),
                                      bytes.data(), bytes.size());
                    if (ctx->verbose) std::cerr << "[cdp-cli] wrote " << bytes.size()
                                                << " bytes to " << *pdf_out << "\n";
                } else {
                    OutputFormatter(ctx->format, ctx->pretty).print_raw_bytes(bytes.data(), bytes.size());
                }
                result->code = static_cast<int>(ExitCode::OK);
            }
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: Page.printToPDF failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: pdf failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    auto nav_back_timeout = std::make_shared<int>(5);
    auto* back_cmd = app.add_subcommand("back",
        "Navigate browser history backward");
    back_cmd->add_option("--timeout", *nav_back_timeout,
                          "Load timeout (seconds)")->capture_default_str();
    back_cmd->callback([ctx, result, nav_back_timeout]() {
        try {
            auto client = connect_to_page(*ctx, /*enable_page=*/true);
            PageDomain d(*client);
            d.client().send("Runtime.evaluate", {
                {"expression", "history.back()"},
                {"returnByValue", true},
                {"awaitPromise", true},
                {"userGesture", true},
            });
            try {
                (void)d.client().wait_for_event("Page.loadEventFired",
                                                 std::chrono::seconds(*nav_back_timeout));
            } catch (const CdpError&) { /* no history / no navigation */ }
            nlohmann::json r = {{"back", true}};
            print(*ctx, r);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: back failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: back failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    auto nav_fwd_timeout = std::make_shared<int>(5);
    auto* fwd_cmd = app.add_subcommand("forward",
        "Navigate browser history forward");
    fwd_cmd->add_option("--timeout", *nav_fwd_timeout,
                        "Load timeout (seconds)")->capture_default_str();
    fwd_cmd->callback([ctx, result, nav_fwd_timeout]() {
        try {
            auto client = connect_to_page(*ctx, /*enable_page=*/true);
            PageDomain d(*client);
            d.client().send("Runtime.evaluate", {
                {"expression", "history.forward()"},
                {"returnByValue", true},
                {"awaitPromise", true},
                {"userGesture", true},
            });
            try {
                (void)d.client().wait_for_event("Page.loadEventFired",
                                                 std::chrono::seconds(*nav_fwd_timeout));
            } catch (const CdpError&) { /* no forward history */ }
            nlohmann::json r = {{"forward", true}};
            print(*ctx, r);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: forward failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: forward failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::domains
