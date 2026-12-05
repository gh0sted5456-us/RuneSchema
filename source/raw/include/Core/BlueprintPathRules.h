#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace PS::BlueprintPathRules {

inline bool IsAsciiIgnoreCasePrefix(std::string_view text, std::string_view prefix) noexcept {
    if (text.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        const auto a = static_cast<unsigned char>(text[i]);
        const auto b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b)) return false;
    }
    return true;
}

inline bool IsMountedBlueprintPath(std::string_view identity) noexcept {
    if (identity.size() <= 3 || identity.front() != '/' || identity[1] == '/') return false;
    if (IsAsciiIgnoreCasePrefix(identity, "/Script/")) return false;
    if (identity.find("..") != std::string_view::npos) return false;
    if (identity.find('\\') != std::string_view::npos) return false;
    for (unsigned char ch : identity) {
        if (ch <= 32 || ch == 127) return false;
    }
    const auto secondSlash = identity.find('/', 1);
    if (secondSlash == std::string_view::npos || secondSlash + 1 >= identity.size()) return false;
    const auto lastSlash = identity.rfind('/');
    if (lastSlash == std::string_view::npos || lastSlash + 1 >= identity.size()) return false;
    const auto tail = identity.substr(lastSlash + 1);
    if (tail.front() == '.') return false;
    return true;
}

inline std::string NormalizeBlueprintClassPath(std::string_view identity) {
    if (!IsMountedBlueprintPath(identity)) return {};
    std::string path(identity);
    const auto slash = path.find_last_of('/');
    const auto dot = path.find('.', slash == std::string::npos ? 0 : slash + 1);
    if (dot == std::string::npos) {
        const auto name = path.substr(slash + 1);
        if (name.empty()) return {};
        path += "." + name + "_C";
        return path;
    }

    const auto obj = std::string_view(path).substr(dot + 1);
    if (obj.empty() || obj.find('/') != std::string_view::npos || obj.find(':') != std::string_view::npos) {
        return {};
    }
    constexpr std::string_view kDefaultPrefix = "Default__";
    if (obj.starts_with(kDefaultPrefix)) {
        auto cls = std::string(obj.substr(kDefaultPrefix.size()));
        if (cls.empty()) return {};
        if (!cls.ends_with("_C")) cls += "_C";
        return path.substr(0, dot + 1) + cls;
    }
    if (!obj.ends_with("_C")) {
        path += "_C";
    }
    return path;
}

} // namespace PS::BlueprintPathRules
