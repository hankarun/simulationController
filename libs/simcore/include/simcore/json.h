#pragma once

#include "simcore/logging.h"

#include <cstdio>
#include <string>
#include <string_view>

namespace simcore::json {

// Quoted, escaped JSON string literal. Enough for the small hand-built status documents.
inline std::string str(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out += '"';
    for (char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out += c;
            }
        }
    }
    out += '"';
    return out;
}

// [{"t":ms,"level":"info","text":"..."}, ...] from the in-memory log ring.
inline std::string recentLogs() {
    std::string out = "[";
    bool first = true;
    for (const auto& l : logging::recent()) {
        if (!first)
            out += ',';
        first = false;
        out += "{\"t\":" + std::to_string(l.timeMs) + ",\"level\":" + str(l.level) + ",\"text\":" + str(l.text) + "}";
    }
    return out + "]";
}

} // namespace simcore::json
