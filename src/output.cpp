// output.cpp — output formatting implementation
#include "output.hpp"

#include "platform.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <ostream>
#include <sstream>

namespace cdpcli {

namespace {

std::string yaml_escape_string(const std::string& s) {
    // Quote if: empty, leading/trailing whitespace, contains special chars,
    // looks like a number/bool/null (YAML would otherwise auto-convert).
    auto needs_quote = [](const std::string& v) {
        if (v.empty()) return true;
        if (v.front() == ' ' || v.back() == ' ') return true;
        for (char c : v) {
            if (c == ':' || c == '#' || c == '\n' || c == '\r' || c == '\t' ||
                c == '"' || c == '\'' || c == '{' || c == '}' ||
                c == '[' || c == ']' || c == ',' || c == '&' || c == '*' ||
                c == '!' || c == '|' || c == '>' || c == '%' || c == '@' ||
                c == '`') {
                return true;
            }
        }
        // Reserved YAML words that would be parsed as non-string.
        if (v == "true" || v == "false" || v == "null" || v == "~" ||
            v == "yes" || v == "no" || v == "on" || v == "off" ||
            v == "True" || v == "False" || v == "Null" || v == "Yes" ||
            v == "No" || v == "On" || v == "Off" ||
            v == "TRUE" || v == "FALSE" || v == "NULL" || v == "YES" ||
            v == "NO" || v == "ON" || v == "OFF") {
            return true;
        }
        // Numeric-looking?
        if (!v.empty() && (std::isdigit(static_cast<unsigned char>(v.front())) ||
                           v.front() == '-' || v.front() == '+' || v.front() == '.')) {
            // Try to parse as double.
            try {
                std::size_t pos = 0;
                std::stod(v, &pos);
                if (pos == v.size()) return true;  // fully numeric
            } catch (...) {}
        }
        return false;
    };

    if (!needs_quote(s)) return s;
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

void yaml_emit(std::ostream& os, const nlohmann::json& v, int indent) {
    std::string pad(static_cast<size_t>(indent) * 2, ' ');
    switch (v.type()) {
        case nlohmann::json::value_t::null:
            os << "null";
            break;
        case nlohmann::json::value_t::boolean:
            os << (v.get<bool>() ? "true" : "false");
            break;
        case nlohmann::json::value_t::number_integer:
            os << v.get<nlohmann::json::number_integer_t>();
            break;
        case nlohmann::json::value_t::number_unsigned:
            os << v.get<nlohmann::json::number_unsigned_t>();
            break;
        case nlohmann::json::value_t::number_float: {
            // Use nlohmann's default float serialization.
            std::ostringstream tmp;
            tmp << v.get<nlohmann::json::number_float_t>();
            os << tmp.str();
            break;
        }
        case nlohmann::json::value_t::string:
            os << yaml_escape_string(v.get<std::string>());
            break;
        case nlohmann::json::value_t::array: {
            if (v.empty()) { os << "[]"; break; }
            os << '\n';
            bool first = true;
            for (const auto& el : v) {
                if (!first) os << '\n';
                first = false;
                os << pad << "- ";
                if (el.is_object() || el.is_array()) {
                    yaml_emit(os, el, indent + 1);
                } else {
                    yaml_emit(os, el, 0);
                }
            }
            break;
        }
        case nlohmann::json::value_t::object: {
            if (v.empty()) { os << "{}"; break; }
            if (indent > 0) os << '\n';
            bool first = true;
            for (auto it = v.begin(); it != v.end(); ++it) {
                if (!first) os << '\n';
                first = false;
                os << pad << yaml_escape_string(it.key()) << ":";
                const auto& el = it.value();
                if (el.is_object()) {
                    if (el.empty()) {
                        os << " {}";
                    } else {
                        os << '\n';
                        yaml_emit(os, el, indent + 1);
                    }
                } else if (el.is_array()) {
                    if (el.empty()) {
                        os << " []";
                    } else {
                        os << '\n';
                        yaml_emit(os, el, indent + 1);
                    }
                } else {
                    os << ' ';
                    yaml_emit(os, el, 0);
                }
            }
            break;
        }
        default:
            os << v.dump();
            break;
    }
}

} // namespace

Format parse_format(const std::string& s, bool* ok) {
    if (ok) *ok = true;
    if (s == "table") return Format::Table;
    if (s == "json") return Format::Json;
    if (s == "yaml") return Format::Yaml;
    if (ok) *ok = false;
    return Format::Table;
}

void OutputFormatter::print(const nlohmann::json& data) const {
    switch (fmt_) {
        case Format::Json: {
            int indent = pretty_ ? 2 : -1;
            std::cout << data.dump(indent) << '\n';
            break;
        }
        case Format::Yaml: {
            std::ostringstream os;
            yaml_emit(os, data, 0);
            std::cout << os.str() << '\n';
            break;
        }
        case Format::Table: {
            if (data.is_array()) {
                print_table_from_records(data);
            } else if (data.is_object()) {
                // Render an object as a 2-column key/value table.
                std::vector<std::vector<std::string>> rows;
                rows.reserve(data.size());
                for (auto it = data.begin(); it != data.end(); ++it) {
                    std::string v;
                    if (it.value().is_string()) {
                        v = it.value().get<std::string>();
                    } else {
                        v = it.value().dump();
                    }
                    rows.push_back({it.key(), v});
                }
                print_table({"key", "value"}, rows);
            } else {
                std::cout << data.dump(2) << '\n';
            }
            break;
        }
    }
}

void OutputFormatter::print_table(const std::vector<std::string>& headers,
                                  const std::vector<std::vector<std::string>>& rows) const {
    if (headers.empty()) return;
    std::vector<size_t> widths(headers.size(), 0);
    for (size_t c = 0; c < headers.size(); ++c) {
        widths[c] = std::max(widths[c], headers[c].size());
    }
    for (const auto& row : rows) {
        size_t n = std::min(row.size(), headers.size());
        for (size_t c = 0; c < n; ++c) {
            widths[c] = std::max(widths[c], row[c].size());
        }
    }
    auto print_row = [&](const std::vector<std::string>& cells) {
        for (size_t c = 0; c < headers.size(); ++c) {
            const std::string& cell = c < cells.size() ? cells[c] : std::string();
            std::cout << cell;
            std::cout << std::string(widths[c] - cell.size(), ' ');
            if (c + 1 < headers.size()) std::cout << "  ";
        }
        std::cout << '\n';
    };
    print_row(headers);
    std::string sep_line;
    for (size_t c = 0; c < headers.size(); ++c) {
        sep_line.append(widths[c], '-');
        if (c + 1 < headers.size()) sep_line.append("  ");
    }
    std::cout << sep_line << '\n';
    for (const auto& row : rows) print_row(row);
}

void OutputFormatter::print_table_from_records(const nlohmann::json& array_of_objects) const {
    if (!array_of_objects.is_array()) {
        std::cout << array_of_objects.dump(2) << '\n';
        return;
    }
    if (array_of_objects.empty()) {
        std::cout << "(no records)\n";
        return;
    }
    // Collect the union of keys, preserving first-seen order.
    std::vector<std::string> headers;
    std::map<std::string, size_t> seen;
    for (const auto& obj : array_of_objects) {
        if (!obj.is_object()) continue;
        for (auto it = obj.begin(); it != obj.end(); ++it) {
            if (seen.find(it.key()) == seen.end()) {
                seen[it.key()] = headers.size();
                headers.push_back(it.key());
            }
        }
    }
    if (headers.empty()) {
        // Array of non-objects — print one column "value".
        headers.push_back("value");
        std::vector<std::vector<std::string>> rows;
        for (const auto& el : array_of_objects) {
            std::string s = el.is_string() ? el.get<std::string>() : el.dump();
            rows.push_back({s});
        }
        print_table(headers, rows);
        return;
    }
    std::vector<std::vector<std::string>> rows;
    for (const auto& obj : array_of_objects) {
        std::vector<std::string> row(headers.size());
        if (obj.is_object()) {
            for (auto it = obj.begin(); it != obj.end(); ++it) {
                auto found = seen.find(it.key());
                if (found == seen.end()) continue;
                std::string s;
                if (it.value().is_string()) {
                    s = it.value().get<std::string>();
                } else {
                    s = it.value().dump();
                }
                row[found->second] = s;
            }
        }
        rows.push_back(row);
    }
    print_table(headers, rows);
}

void OutputFormatter::print_raw_bytes(const unsigned char* data, size_t size) const {
    if (data && size > 0) {
        std::cout.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
        std::cout.flush();
    }
}

void write_binary_file(const std::string& path, const unsigned char* data, size_t size) {
    std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) throw PlatformError("cannot open file for writing: " + path);
    if (size > 0) {
        out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
    if (!out) throw PlatformError("write failed: " + path);
}

} // namespace cdpcli
