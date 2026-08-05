// cmd_runner.cpp — run_cmd implementation
#include "cmd_runner.hpp"

#include "output.hpp"

#include <iostream>
#include <vector>

namespace cdpcli {

int run_cmd(const Context& ctx,
            const std::string& method_name,
            std::function<nlohmann::json()> fn,
            std::optional<TableSpec> table) {
    nlohmann::json result;
    try {
        result = fn();
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: " << method_name << " failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    } catch (const PlatformError& e) {
        std::cerr << "cdp-cli: " << e.what() << "\n";
        return static_cast<int>(ExitCode::ConnectionError);
    } catch (const std::exception& e) {
        std::cerr << "cdp-cli: " << method_name << " failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::IOError);
    }

    if (ctx.format == Format::Table && table.has_value()) {
        const auto& spec = *table;
        std::vector<std::vector<std::string>> rows;
        if (spec.array_field.empty()) {
            std::vector<std::string> row;
            row.reserve(spec.extractors.size());
            for (const auto& ex : spec.extractors) row.push_back(ex(result));
            rows.push_back(std::move(row));
        } else {
            auto arr = result.value(spec.array_field, nlohmann::json::array());
            for (const auto& el : arr) {
                std::vector<std::string> row;
                row.reserve(spec.extractors.size());
                for (const auto& ex : spec.extractors) row.push_back(ex(el));
                rows.push_back(std::move(row));
            }
        }
        print_table(ctx, spec.headers, rows);
    } else {
        print(ctx, result);
    }
    return static_cast<int>(ExitCode::OK);
}

} // namespace cdpcli
