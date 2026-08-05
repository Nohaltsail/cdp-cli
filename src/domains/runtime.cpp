// domains/runtime.cpp — Runtime domain CLI registration (eval).
// Special: surfaces exceptionDetails separately in table mode (so callers
// can read exception text/id/description without parsing JSON).
#include "runtime.hpp"

#include "../output.hpp"
#include "../session.hpp"

#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace cdpcli::domains {

void register_runtime_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                               std::shared_ptr<CommandResult> result) {
    auto eval_expr = std::make_shared<std::string>();
    auto* ev = app.add_subcommand("eval", "Evaluate a JavaScript expression");
    ev->add_option("expression", *eval_expr, "JavaScript to evaluate")->required();
    ev->callback([ctx, result, eval_expr]() {
        try {
            auto client = connect_to_page(*ctx);
            RuntimeDomain d(*client);
            auto r = d.evaluate(*eval_expr);

            if (r.contains("exceptionDetails") && !r["exceptionDetails"].is_null()) {
                if (ctx->format == Format::Table) {
                    auto exc = r["exceptionDetails"];
                    std::vector<std::vector<std::string>> rows;
                    rows.push_back({
                        exc.value("text", ""),
                        exc.value("exceptionId", 0) ? std::to_string(exc["exceptionId"].get<int>()) : "",
                        exc.contains("exception") ? exc["exception"].value("description", "") : "",
                    });
                    print_table(*ctx, {"text", "exceptionId", "description"}, rows);
                } else {
                    print(*ctx, r);
                }
                result->code = static_cast<int>(ExitCode::CdpMethodError);
            } else if (ctx->format == Format::Table) {
                auto res = r.value("result", nlohmann::json::object());
                std::vector<std::vector<std::string>> rows;
                rows.push_back({res.value("type", ""),
                                res.value("value", nlohmann::json{}).dump()});
                print_table(*ctx, {"type", "value"}, rows);
                result->code = static_cast<int>(ExitCode::OK);
            } else {
                print(*ctx, r);
                result->code = static_cast<int>(ExitCode::OK);
            }
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: Runtime.evaluate failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: eval failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::domains
