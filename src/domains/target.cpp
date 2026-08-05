// domains/target.cpp — Target domain CLI registration (tabs list/new/close/activate).
#include "target.hpp"

#include "../discovery.hpp"
#include "../output.hpp"
#include "../session.hpp"

#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace cdpcli::domains {

void register_target_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                              std::shared_ptr<CommandResult> result) {
    auto* tabs = app.add_subcommand("tabs", "List and operate on browser targets");
    tabs->require_subcommand(0, 1);

    // tabs list (alias: ls) — HTTP /json/list, not a CDP method.
    auto* tabs_list = tabs->add_subcommand("list", "List all targets");
    tabs_list->alias("ls");
    tabs_list->callback([ctx, result]() {
        try {
            auto targets = list_targets(ctx->host, ctx->port);
            if (ctx->format != Format::Table) {
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& t : targets) {
                    arr.push_back({
                        {"id", t.id}, {"type", t.type}, {"title", t.title},
                        {"url", t.url}, {"webSocketDebuggerUrl", t.ws_url},
                    });
                }
                print(*ctx, arr);
            } else {
                std::vector<std::vector<std::string>> rows;
                for (const auto& t : targets) {
                    rows.push_back({t.id, t.type, t.title, t.url});
                }
                print_table(*ctx, {"id", "type", "title", "url"}, rows);
            }
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: tabs list failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // tabs new <url> — Target.createTarget. Option var heap-allocated so
    // the callback (which fires during app.parse, after this function has
    // returned) captures a live shared_ptr, not a dangling stack reference.
    auto new_url = std::make_shared<std::string>();
    auto* tabs_new = tabs->add_subcommand("new", "Open a new tab/window");
    tabs_new->add_option("url", *new_url, "Initial URL")->required();
    tabs_new->callback([ctx, result, new_url]() {
        result->code = run_cmd(*ctx, "Target.createTarget", [&]() {
            auto client = connect_to_browser(*ctx);
            TargetDomain d(*client);
            return d.create_target(*new_url);
        }, TableSpec{
            {"targetId"},
            { [](const nlohmann::json& r){ return r.value("targetId", ""); } },
        });
        result->ran = true;
    });

    // tabs close <targetId>
    auto close_id = std::make_shared<std::string>();
    auto* tabs_close = tabs->add_subcommand("close", "Close a target by id");
    tabs_close->add_option("targetId", *close_id, "Target id")->required();
    tabs_close->callback([ctx, result, close_id]() {
        result->code = run_cmd(*ctx, "Target.closeTarget", [&]() {
            auto client = connect_to_browser(*ctx);
            TargetDomain d(*client);
            return d.close_target(*close_id);
        });
        result->ran = true;
    });

    // tabs activate <targetId>
    auto activate_id = std::make_shared<std::string>();
    auto* tabs_activate = tabs->add_subcommand("activate", "Activate (focus) a target");
    tabs_activate->add_option("targetId", *activate_id, "Target id")->required();
    tabs_activate->callback([ctx, result, activate_id]() {
        result->code = run_cmd(*ctx, "Target.activateTarget", [&]() {
            auto client = connect_to_browser(*ctx);
            TargetDomain d(*client);
            return d.activate_target(*activate_id);
        });
        result->ran = true;
    });
}

} // namespace cdpcli::domains
