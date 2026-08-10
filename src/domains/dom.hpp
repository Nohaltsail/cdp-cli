// domains/dom.hpp — CDP DOM + Input domain wrappers + CLI registration.
//
// cmd_click is a composite high-level command: it orchestrates DOM.getDocument
// → DOM.querySelector → DOM.getBoxModel → Input.dispatchMouseEvent × 2.
// Placing it in the DOM domain file (rather than Input) because the lead
// operations are DOM.* and click is conceptually "find an element + act on it".
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>
#include <string>

namespace cdpcli::domains {

class DomDomain : public BaseDomain {
public:
    explicit DomDomain(CdpClient& client)
        : BaseDomain(client, "DOM") {}

    nlohmann::json get_document(int depth = 0) {
        return send("getDocument", {{"depth", depth}});
    }
    nlohmann::json query_selector(int node_id, const std::string& selector) {
        return send("querySelector", {
            {"nodeId", node_id}, {"selector", selector},
        });
    }
    nlohmann::json get_box_model(int node_id) {
        return send("getBoxModel", {{"nodeId", node_id}});
    }
    nlohmann::json focus(int node_id) {
        return send("focus", {{"nodeId", node_id}});
    }
};

class InputDomain : public BaseDomain {
public:
    explicit InputDomain(CdpClient& client)
        : BaseDomain(client, "Input") {}

    void dispatch_mouse(double x, double y, const std::string& type) {
        send("dispatchMouseEvent", {
            {"type", type},
            {"x", x}, {"y", y},
            {"button", "left"}, {"clickCount", 1},
        });
    }
    // type "char" per-character is sufficient for form typing; use
    // keyDown/keyUp explicitly if you need to trigger JS keydown listeners.
    void dispatch_key_event(const std::string& type, const std::string& text) {
        nlohmann::json params = {{"type", type}};
        if (!text.empty()) params["text"] = text;
        send("dispatchKeyEvent", params);
    }
};

void register_dom_commands(CLI::App& app,
                           std::shared_ptr<Context> ctx,
                           std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
