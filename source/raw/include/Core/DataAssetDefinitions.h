#pragma once
// Shared pure C++ validation, deterministic identity generation, and thread-safe
// definition registries used across RuneSchema's extended native DataAsset loaders.
// Zero Unreal Engine dependencies so every loader parser is 100% unit-testable.
#include "Core/CookedPakRegistryManifest.h"
#include "Loader/DialogueSaveIdentity.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>

namespace PS::DataAssetDefinitions {

inline constexpr const char* GeneratedRoot = "/Game/RuneSchema/";
inline constexpr std::size_t MaxEntriesPerSection = 128;
inline constexpr std::size_t MaxPropertiesPerEntry = 64;
inline constexpr std::size_t MaxListItems = 128;
inline constexpr std::size_t MaxTextLength = 2048;

inline bool Token(const std::string& value, std::size_t limit = 48) {
    if (value.empty() || value.size() > limit) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_';
    });
}

inline bool RowToken(const std::string& value, std::size_t limit = 128) {
    if (value.empty() || value.size() > limit) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return c >= 33 && c <= 126 && c != '\\';
    });
}

inline bool Identity(const std::string& value) {
    if (value.empty() || value.size() > 128) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return c >= 33 && c <= 126;
    });
}

inline bool ObjectPath(const std::string& path) {
    if (path.size() < 4 || path.size() > 1024 || path.front() != '/' || path.find("..") != std::string::npos) return false;
    const auto slash = path.find_last_of('/');
    const auto dot = path.find('.', slash + 1);
    if (dot == std::string::npos || dot == path.size() - 1 || path.find('.', dot + 1) != std::string::npos) return false;
    return std::all_of(path.begin(), path.end(), [](unsigned char c) {
        return c >= 33 && c <= 126 && c != '\\' && c != ':';
    });
}

inline bool ClassPath(const std::string& path) {
    return ObjectPath(path) && (path.ends_with("_C") || path.starts_with("/Script/"));
}

inline bool GameplayTag(const std::string& value) {
    if (value.empty() || value.size() > 160) return false;
    if (value.front() == '.' || value.back() == '.') return false;
    bool prevDot = false;
    for (unsigned char c : value) {
        if (c == '.') {
            if (prevDot) return false;
            prevDot = true;
            continue;
        }
        prevDot = false;
        if (!std::isalnum(c) && c != '_' && c != '-') return false;
    }
    return true;
}

inline std::string GeneratedAssetPath(const std::string& owner, const std::string& domainFolder,
                                      const std::string& prefix, const std::string& id) {
    const auto leaf = prefix + id;
    return std::string(GeneratedRoot) + owner + "/" + domainFolder + "/" + leaf + "." + leaf;
}

inline std::string DeterministicPersistenceId(const std::string& owner, const std::string& kind, const std::string& id) {
    return DragonWilds::DialogueSave::PersistenceIdForSeed(owner + "/" + kind + "/" + id);
}

inline std::string DeterministicInternalName(const std::string& owner, const std::string& prefix, const std::string& id) {
    return "RS_" + prefix + "_" + owner + "_" + id;
}

inline void Keys(const nlohmann::json& object, std::initializer_list<const char*> allowed, const std::string& label) {
    for (const auto& [key, unused] : object.items()) {
        (void)unused;
        if (key == "$Comment" || key == "$schema") continue;
        bool ok = false;
        for (const auto* candidate : allowed) {
            if (key == candidate) { ok = true; break; }
        }
        if (!ok) throw std::runtime_error(label + ": unknown field '" + key + "'");
    }
}

inline std::string RequireText(const nlohmann::json& body, const char* field, const std::string& label, std::size_t maxLen = MaxTextLength) {
    const auto it = body.find(field);
    if (it == body.end() || !it->is_string())
        throw std::runtime_error(label + ": '" + field + "' must be a non-empty string");
    const auto& value = it->get_ref<const std::string&>();
    if (value.empty() || value.size() > maxLen)
        throw std::runtime_error(label + ": '" + field + "' must be 1.." + std::to_string(maxLen) + " characters");
    return value;
}

inline std::optional<std::string> OptionalText(const nlohmann::json& body, const char* field, const std::string& label,
                                               std::size_t maxLen = MaxTextLength, bool allowEmpty = false) {
    const auto it = body.find(field);
    if (it == body.end()) return std::nullopt;
    if (!it->is_string()) throw std::runtime_error(label + ": '" + field + "' must be a string");
    const auto& value = it->get_ref<const std::string&>();
    if ((!allowEmpty && value.empty()) || value.size() > maxLen)
        throw std::runtime_error(label + ": '" + field + "' length is out of bounds");
    return value;
}

inline std::optional<std::string> OptionalObjectPath(const nlohmann::json& body, const char* field, const std::string& label, bool allowEmpty = false) {
    const auto it = body.find(field);
    if (it == body.end()) return std::nullopt;
    if (!it->is_string()) throw std::runtime_error(label + ": '" + field + "' must be an asset path string");
    const auto& value = it->get_ref<const std::string&>();
    if (allowEmpty && value.empty()) return value;
    if (!ObjectPath(value)) throw std::runtime_error(label + ": '" + field + "' must be a valid Unreal object path");
    return value;
}

inline std::string RequireObjectPath(const nlohmann::json& body, const char* field, const std::string& label) {
    auto value = OptionalObjectPath(body, field, label, false);
    if (!value) throw std::runtime_error(label + ": '" + field + "' is required");
    return *value;
}

inline std::optional<std::string> OptionalGameplayTag(const nlohmann::json& body, const char* field, const std::string& label, bool allowEmpty = false) {
    const auto it = body.find(field);
    if (it == body.end()) return std::nullopt;
    if (!it->is_string()) throw std::runtime_error(label + ": '" + field + "' must be a GameplayTag string");
    const auto& value = it->get_ref<const std::string&>();
    if (allowEmpty && value.empty()) return value;
    if (!GameplayTag(value)) throw std::runtime_error(label + ": '" + field + "' is not a valid GameplayTag");
    return value;
}

inline std::optional<std::vector<std::string>> OptionalTagList(const nlohmann::json& body, const char* field, const std::string& label, std::size_t maxItems = MaxListItems) {
    const auto it = body.find(field);
    if (it == body.end()) return std::nullopt;
    if (!it->is_array() || it->size() > maxItems)
        throw std::runtime_error(label + ": '" + field + "' must be an array of at most " + std::to_string(maxItems) + " tags");
    std::vector<std::string> out;
    out.reserve(it->size());
    for (const auto& elem : *it) {
        if (!elem.is_string() || !GameplayTag(elem.get_ref<const std::string&>()))
            throw std::runtime_error(label + ": '" + field + "' contains an invalid GameplayTag");
        out.push_back(elem.get<std::string>());
    }
    return out;
}

inline std::optional<std::vector<std::string>> OptionalPathList(const nlohmann::json& body, const char* field, const std::string& label, std::size_t maxItems = MaxListItems) {
    const auto it = body.find(field);
    if (it == body.end()) return std::nullopt;
    if (!it->is_array() || it->size() > maxItems)
        throw std::runtime_error(label + ": '" + field + "' must be an array of at most " + std::to_string(maxItems) + " asset paths");
    std::vector<std::string> out;
    out.reserve(it->size());
    for (const auto& elem : *it) {
        if (!elem.is_string() || !ObjectPath(elem.get_ref<const std::string&>()))
            throw std::runtime_error(label + ": '" + field + "' contains an invalid object path");
        out.push_back(elem.get<std::string>());
    }
    return out;
}

inline std::optional<int> OptionalInt(const nlohmann::json& body, const char* field, int low, int high, const std::string& label) {
    const auto it = body.find(field);
    if (it == body.end()) return std::nullopt;
    if (!it->is_number_integer()) throw std::runtime_error(label + ": '" + field + "' must be an integer");
    const auto v = it->get<std::int64_t>();
    if (v < low || v > high)
        throw std::runtime_error(label + ": '" + field + "' must be between " + std::to_string(low) + " and " + std::to_string(high));
    return static_cast<int>(v);
}

inline std::optional<double> OptionalNumber(const nlohmann::json& body, const char* field, double low, double high, const std::string& label) {
    const auto it = body.find(field);
    if (it == body.end()) return std::nullopt;
    if (!it->is_number()) throw std::runtime_error(label + ": '" + field + "' must be a number");
    const double v = it->get<double>();
    if (!std::isfinite(v) || v < low || v > high)
        throw std::runtime_error(label + ": '" + field + "' is out of range");
    return v;
}

inline std::optional<bool> OptionalBool(const nlohmann::json& body, const char* field, const std::string& label) {
    const auto it = body.find(field);
    if (it == body.end()) return std::nullopt;
    if (!it->is_boolean()) throw std::runtime_error(label + ": '" + field + "' must be a boolean");
    return it->get<bool>();
}

inline std::optional<std::array<double, 4>> OptionalColor(const nlohmann::json& body, const char* field, const std::string& label, bool byteRange = false) {
    const auto it = body.find(field);
    if (it == body.end()) return std::nullopt;
    const double maxVal = byteRange ? 255.0 : 100.0;
    const double defaultAlpha = byteRange ? 255.0 : 1.0;
    std::array<double, 4> rgba{0.0, 0.0, 0.0, defaultAlpha};
    if (it->is_array()) {
        if (it->size() != 3 && it->size() != 4)
            throw std::runtime_error(label + ": '" + field + "' array must have 3 or 4 numbers");
        for (std::size_t i = 0; i < it->size(); ++i) {
            if (!(*it)[i].is_number()) throw std::runtime_error(label + ": '" + field + "' components must be numbers");
            const double v = (*it)[i].get<double>();
            if (!std::isfinite(v) || v < 0.0 || v > maxVal)
                throw std::runtime_error(label + ": '" + field + "' component out of range");
            rgba[i] = v;
        }
        return rgba;
    }
    if (it->is_object()) {
        Keys(*it, {"R", "G", "B", "A"}, label + "." + field);
        auto r = OptionalNumber(*it, "R", 0.0, maxVal, label + "." + field);
        auto g = OptionalNumber(*it, "G", 0.0, maxVal, label + "." + field);
        auto b = OptionalNumber(*it, "B", 0.0, maxVal, label + "." + field);
        auto a = OptionalNumber(*it, "A", 0.0, maxVal, label + "." + field);
        if (!r || !g || !b) throw std::runtime_error(label + "." + field + " requires R, G, and B");
        rgba[0] = *r; rgba[1] = *g; rgba[2] = *b;
        if (a) rgba[3] = *a;
        return rgba;
    }
    throw std::runtime_error(label + ": '" + field + "' must be [R,G,B(,A)] or {R,G,B(,A)}");
}

inline nlohmann::json OptionalProperties(const nlohmann::json& body, const std::string& label,
                                         std::initializer_list<const char*> forbidden = {"PersistenceID", "InternalName"}) {
    const auto it = body.find("Properties");
    if (it == body.end()) return nlohmann::json::object();
    if (!it->is_object() || it->size() > MaxPropertiesPerEntry)
        throw std::runtime_error(label + ": Properties must be an object with at most " + std::to_string(MaxPropertiesPerEntry) + " fields");
    for (const auto& [k, unused] : it->items()) {
        (void)unused;
        if (!Token(k, 128)) throw std::runtime_error(label + ": Properties key '" + k + "' is not a valid field name");
        for (const auto* bad : forbidden) {
            if (k == bad) throw std::runtime_error(label + ": Properties must not override managed field '" + k + "'");
        }
    }
    return *it;
}

inline void ParseIdentityOverrides(const nlohmann::json& body, const std::string& owner,
                                   const std::string& kind, const std::string& prefix, const std::string& id,
                                   std::string& outPersistenceId, std::string& outInternalName,
                                   const std::string& label) {
    if (const auto pid = OptionalText(body, "PersistenceID", label, 128)) {
        if (!Identity(*pid)) throw std::runtime_error(label + ": PersistenceID contains invalid characters");
        outPersistenceId = *pid;
    } else {
        outPersistenceId = DeterministicPersistenceId(owner, kind, id);
    }
    if (const auto iname = OptionalText(body, "InternalName", label, 128)) {
        if (!Identity(*iname)) throw std::runtime_error(label + ": InternalName contains invalid characters");
        outInternalName = *iname;
    } else {
        outInternalName = DeterministicInternalName(owner, prefix, id);
    }
}

template<typename T>
class Registry {
public:
    void Add(std::vector<T> entries) {
        std::scoped_lock lock(m_mutex);
        for (auto& entry : entries) m_entries.push_back(std::move(entry));
    }
    std::vector<T> Snapshot() const {
        std::scoped_lock lock(m_mutex);
        return m_entries;
    }
    std::size_t Size() const {
        std::scoped_lock lock(m_mutex);
        return m_entries.size();
    }
    void Clear() {
        std::scoped_lock lock(m_mutex);
        m_entries.clear();
    }
private:
    mutable std::mutex m_mutex;
    std::vector<T> m_entries;
};

} // namespace PS::DataAssetDefinitions
