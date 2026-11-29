#pragma once

// Internal TOML helpers shared by config.cpp and sessions.cpp.

#include "simcore/config.h"

#include <toml++/toml.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace simcore::config::detail {

inline Result<std::string> readFile(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return ConfigError{"cannot open " + file.string()};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

inline Result<toml::table> parseToml(std::string_view text) {
    try {
        return toml::parse(text);
    } catch (const toml::parse_error& e) {
        std::ostringstream ss;
        ss << e.description() << " (line " << e.source().begin.line << ")";
        return ConfigError{ss.str()};
    }
}

template <typename Node>
std::vector<std::string> stringArray(const Node& node) {
    std::vector<std::string> out;
    if (const auto* arr = node.as_array()) {
        for (const auto& el : *arr) {
            if (auto s = el.template value<std::string>())
                out.push_back(*s);
        }
    }
    return out;
}

} // namespace simcore::config::detail
