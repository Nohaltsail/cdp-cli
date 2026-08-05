// domains/dom.cpp — DOM domain CLI registration (click).
//
// Composite: DOM.getDocument → DOM.querySelector → DOM.getBoxModel
//           → Input.dispatchMouseEvent × 2 (press + release at element center).
#include "dom.hpp"

#include "../output.hpp"
#include "../session.hpp"

#include <iostream>
#include <memory>
#include <string>

namespace cdpcli::domains {

void register_dom_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                           std::shared_ptr<CommandResult> result) {
    auto click_selector = std::make_shared<std::string>();
    auto* click = app.add_subcommand("click",
        "Click the first element matching a CSS selector");
    click->add_option("selector", *click_selector, "CSS selector")->required();
    click->callback([ctx, result, click_selector]() {
        try {
            auto client = connect_to_page(*ctx);
            DomDomain dom(*client);
            InputDomain input(*client);

            auto doc = dom.get_document(0);
            int node_id = doc.value("root", nlohmann::json::object()).value("nodeId", 0);
            auto q = dom.query_selector(node_id, *click_selector);
            int target_id = q.value("nodeId", 0);
            if (target_id == 0) {
                std::cerr << "cdp-cli: selector matched no node: " << *click_selector << "\n";
                result->code = static_cast<int>(ExitCode::NotFound);
                result->ran = true;
                return;
            }
            auto box = dom.get_box_model(target_id);
            auto content = box.value("model", nlohmann::json::object())
                                 .value("content", nlohmann::json::array());
            if (content.empty() || content.size() < 8) {
                std::cerr << "cdp-cli: could not determine click coordinates\n";
                result->code = static_cast<int>(ExitCode::CdpMethodError);
                result->ran = true;
                return;
            }
            double x = (content[0].get<double>() + content[4].get<double>()) / 2.0;
            double y = (content[1].get<double>() + content[5].get<double>()) / 2.0;
            input.dispatch_mouse(x, y, "mousePressed");
            input.dispatch_mouse(x, y, "mouseReleased");

            nlohmann::json r = {
                {"selector", *click_selector},
                {"x", x}, {"y", y},
                {"clicked", true},
            };
            print(*ctx, r);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: click failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: click failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::domains
