// output.hpp — output formatting (table / json / yaml)
//
// Format enum is defined in context.hpp (see comment there for why).
#pragma once

#include "context.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace cdpcli {

class OutputFormatter {
public:
    explicit OutputFormatter(Format fmt = Format::Table, bool pretty = true)
        : fmt_(fmt), pretty_(pretty) {}

    Format format() const { return fmt_; }
    bool pretty() const { return pretty_; }

    // Print arbitrary JSON value according to the selected format.
    void print(const nlohmann::json& data) const;

    // Print a table from explicit headers + rows. Used for tailored layouts
    // (e.g. only the most important fields of a Target).
    void print_table(const std::vector<std::string>& headers,
                     const std::vector<std::vector<std::string>>& rows) const;

    // Print a table auto-derived from a JSON array of homogeneous objects.
    void print_table_from_records(const nlohmann::json& array_of_objects) const;

    // Print raw bytes (e.g. screenshot binary) — bypasses the formatter.
    // Used when --out writes to a file or stdout for piping.
    void print_raw_bytes(const unsigned char* data, size_t size) const;

private:
    Format fmt_;
    bool pretty_;
};

// Convenience: print using a Context's format/pretty settings.
void print(const Context& ctx, const nlohmann::json& data);
void print_table(const Context& ctx,
                 const std::vector<std::string>& headers,
                 const std::vector<std::vector<std::string>>& rows);

// Convert "table" | "json" | "yaml" string to Format enum. Returns
// Format::Table if the string is not recognized. Sets *ok to false on miss.
Format parse_format(const std::string& s, bool* ok = nullptr);

} // namespace cdpcli
