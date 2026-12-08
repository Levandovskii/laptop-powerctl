#include "laptop-powerctl/json.hpp"

#include <format>

namespace laptop_powerctl {

std::string jsonEscape(std::string_view text) {
    std::string escaped;
    escaped.reserve(text.size() + 8);
    for (const char symbol : text) {
        switch (symbol) {
        case '"':
            escaped += "\\\"";
            break;
        case '\\':
            escaped += "\\\\";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(symbol) < 0x20) {
                constexpr std::string_view HEX{"0123456789abcdef"};
                const auto byte = static_cast<unsigned>(static_cast<unsigned char>(symbol));
                escaped += "\\u00";
                escaped.push_back(HEX[(byte >> 4U) & 0x0FU]);
                escaped.push_back(HEX[byte & 0x0FU]);
            } else {
                escaped.push_back(symbol);
            }
            break;
        }
    }
    return escaped;
}

}
