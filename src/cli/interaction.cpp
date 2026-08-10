// cli/interaction.cpp — scroll, hover, title, url, html
#include "interaction.hpp"

#include "../context.hpp"
#include "../domains/dom.hpp"
#include "../output.hpp"
#include "../session.hpp"

#include <nlohmann/json.hpp>

#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace cdpcli::cli {

namespace {

std::string js_string_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '\\')      out += "\\\\";
        else if (c == '\'') out += "\\'";
        else                out += c;
    }
    return out;
}

// Evaluate a JS expression that returns a string; print it.
int eval_string(const Context& ctx, const std::string& expr,
                const std::string& label) {
    try {
        auto client = connect_to_page(ctx);
        auto r = client->send("Runtime.evaluate", {
            {"expression", expr},
            {"returnByValue", true},
            {"awaitPromise", true},
        });
        auto res = r.value("result", nlohmann::json::object());
        std::string value = res.value("value", "");
        nlohmann::json out = {{label, value}};
        print(ctx, out);
        return static_cast<int>(ExitCode::OK);
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: " << label << " failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    } catch (const std::exception& e) {
        std::cerr << "cdp-cli: " << label << " failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::IOError);
    }
}

} // namespace

void register_interaction_commands(CLI::App& app,
                                   std::shared_ptr<Context> ctx,
                                   std::shared_ptr<CommandResult> result) {
    // --- title ---
    app.add_subcommand("title", "Print the page title (document.title)")
        ->callback([ctx, result]() {
            result->code = eval_string(*ctx, "document.title", "title");
            result->ran = true;
        });

    // --- url ---
    app.add_subcommand("url", "Print the page URL (location.href)")
        ->callback([ctx, result]() {
            result->code = eval_string(*ctx, "location.href", "url");
            result->ran = true;
        });

    // --- html [--selector <css>] ---
    auto html_selector = std::make_shared<std::string>();
    auto* html_cmd = app.add_subcommand("html",
        "Print the page HTML (outerHTML)");
    html_cmd->add_option("--selector,-s", *html_selector,
                         "CSS selector (default: whole document)");
    html_cmd->callback([ctx, result, html_selector]() {
        std::string expr;
        if (html_selector->empty()) {
            expr = "document.documentElement.outerHTML";
        } else {
            expr = "document.querySelector('" + js_string_escape(*html_selector)
                   + "').outerHTML";
        }
        result->code = eval_string(*ctx, expr, "html");
        result->ran = true;
    });

    // --- scroll (group) ---
    auto* scroll = app.add_subcommand("scroll", "Scroll the page");
    scroll->require_subcommand(0, 1);

    auto sc_by_x = std::make_shared<int>(0);
    auto sc_by_y = std::make_shared<int>(0);
    auto* sc_by = scroll->add_subcommand("by", "Scroll by delta x/y");
    sc_by->add_option("--x", *sc_by_x, "Horizontal pixels")->capture_default_str();
    sc_by->add_option("--y", *sc_by_y, "Vertical pixels")->capture_default_str();
    sc_by->callback([ctx, result, sc_by_x, sc_by_y]() {
        std::string expr = "window.scrollBy(" + std::to_string(*sc_by_x)
                         + "," + std::to_string(*sc_by_y) + ")";
        result->code = eval_string(*ctx, expr, "scrolled");
        result->ran = true;
    });

    scroll->add_subcommand("bottom", "Scroll to the bottom of the page")
        ->callback([ctx, result]() {
            result->code = eval_string(*ctx,
                "window.scrollTo(0, document.body.scrollHeight)", "scrolled");
            result->ran = true;
        });

    scroll->add_subcommand("top", "Scroll to the top of the page")
        ->callback([ctx, result]() {
            result->code = eval_string(*ctx, "window.scrollTo(0, 0)", "scrolled");
            result->ran = true;
        });

    auto sc_sel = std::make_shared<std::string>();
    auto* sc_sel_cmd = scroll->add_subcommand("selector",
        "Scroll an element into view");
    sc_sel_cmd->add_option("selector", *sc_sel, "CSS selector")->required();
    sc_sel_cmd->callback([ctx, result, sc_sel]() {
        std::string expr = "document.querySelector('"
                         + js_string_escape(*sc_sel) + "').scrollIntoView()";
        result->code = eval_string(*ctx, expr, "scrolled");
        result->ran = true;
    });

    // --- hover <selector> ---
    // Composite: DOM.querySelector → DOM.getBoxModel → Input.dispatchMouseEvent("mouseMoved")
    auto hover_sel = std::make_shared<std::string>();
    auto* hover_cmd = app.add_subcommand("hover",
        "Hover the element matching a CSS selector");
    hover_cmd->add_option("selector", *hover_sel, "CSS selector")->required();
    hover_cmd->callback([ctx, result, hover_sel]() {
        try {
            auto client = connect_to_page(*ctx);
            cdpcli::domains::DomDomain dom(*client);
            cdpcli::domains::InputDomain input(*client);

            auto doc = dom.get_document(0);
            int node_id = doc.value("root", nlohmann::json::object())
                              .value("nodeId", 0);
            auto q = dom.query_selector(node_id, *hover_sel);
            int target_id = q.value("nodeId", 0);
            if (target_id == 0) {
                std::cerr << "cdp-cli: selector matched no node: "
                          << *hover_sel << "\n";
                result->code = static_cast<int>(ExitCode::NotFound);
                result->ran = true;
                return;
            }
            auto box = dom.get_box_model(target_id);
            auto content = box.value("model", nlohmann::json::object())
                                 .value("content", nlohmann::json::array());
            if (content.empty() || content.size() < 8) {
                std::cerr << "cdp-cli: could not determine hover coordinates\n";
                result->code = static_cast<int>(ExitCode::CdpMethodError);
                result->ran = true;
                return;
            }
            double x = (content[0].get<double>() + content[4].get<double>()) / 2.0;
            double y = (content[1].get<double>() + content[5].get<double>()) / 2.0;
            input.dispatch_mouse(x, y, "mouseMoved");

            nlohmann::json r = {
                {"selector", *hover_sel},
                {"x", x}, {"y", y},
                {"hovered", true},
            };
            print(*ctx, r);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: hover failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: hover failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::cli
