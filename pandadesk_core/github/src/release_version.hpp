#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace pandacore::releases::detail {
inline std::string_view without_v(std::string_view text) {
    if (!text.empty() && text.front() == 'v') text.remove_prefix(1);
    return text;
}

inline bool parse(std::string_view text, std::array<uint32_t, 3>& version) {
    text = without_v(text);
    for (std::size_t i = 0; i < version.size(); ++i) {
        const auto separator = text.find('.');
        if ((i + 1 == version.size()) != (separator == text.npos)) return false;
        const auto number = text.substr(0, separator);
        if (number.empty() || (number.size() > 1 && number.front() == '0')) return false;
        uint32_t part = 0;
        for (auto c : number) {
            if (c < '0' || c > '9') return false;
            const auto digit = static_cast<uint32_t>(c - '0');
            if (part > (UINT32_MAX - digit) / 10) return false;
            part = 10 * part + digit;
        }
        version[i] = part;
        if (separator != text.npos) text.remove_prefix(separator + 1);
    }
    return true;
}
}  // namespace pandacore::releases::detail
