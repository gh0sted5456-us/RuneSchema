#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Pure schema/validation contract for UBinkMediaPlayer video references across
// Skills (USkillPerkData::PerkUsageVideo), Quests, and Events/Movies.
// Accepts EITHER:
//   1. A cooked /Script/BinkMediaPlayer.BinkMediaPlayer Unreal object path
//      (e.g. "/MyMod/Videos/BM_Spell.BM_Spell" or a vanilla "/Game/..." asset), OR
//   2. A mod-relative .bk2 file path (e.g. "videos/spell.bk2"), resolved at runtime
//      inside the owning mod folder (no UE cooking required; optional _<lang>.srt
//      subtitles beside the .bk2 are loaded automatically by Bink).
namespace PS::VideoReference {
using Json = nlohmann::json;

enum class SoundMode { None, Simple };

struct Spec {
    std::string Path;
    std::string Text;
    std::string On;
    bool Looping = false;
    SoundMode Sound = SoundMode::Simple;
    bool operator==(const Spec&) const = default;
};

inline bool IsCookedAssetPath(std::string_view path) {
    if (path.empty() || path.size() > 1024 || path.front() != '/') return false;
    const auto dot = path.rfind('.');
    const auto slash = path.rfind('/');
    if (slash == 0 || dot == path.npos || dot <= slash + 1 || dot + 1 == path.size()) return false;
    if (path.find('.') != dot || path.find("//") != path.npos || path.find("..") != path.npos) return false;
    for (unsigned char c : path) {
        if (c <= 32 || c == 127 || c == '\\' || c == ':') return false;
    }
    return true;
}

inline bool IsModBk2Path(std::string_view path) {
    if (path.size() < 5 || path.size() > 260) return false;
    if (path.front() == '/' || path.front() == '\\' || path.find(':') != path.npos) return false;
    size_t start = 0;
    while (start <= path.size()) {
        const auto end = path.find_first_of("/\\", start);
        const auto part = path.substr(start, end == path.npos ? path.npos : end - start);
        if (part.empty() || part == "." || part == ".." || part.back() == ' ' || part.back() == '.') return false;
        for (unsigned char c : part) {
            if (c < 32 || c == 127 || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*') return false;
        }
        if (end == path.npos) break;
        start = end + 1;
    }
    std::string ext(path.substr(path.size() - 4));
    for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".bk2";
}

inline bool ValidPath(std::string_view path) {
    return IsCookedAssetPath(path) || IsModBk2Path(path);
}

inline std::optional<std::filesystem::path> ResolveModBk2Path(const std::filesystem::path& modRoot, std::string_view relativePath) {
    if (modRoot.empty() || !IsModBk2Path(relativePath)) return std::nullopt;
    std::error_code ec;
    const auto base = std::filesystem::weakly_canonical(modRoot, ec);
    if (ec || base.empty()) return std::nullopt;
    const std::u8string relU8(reinterpret_cast<const char8_t*>(relativePath.data()), relativePath.size());
    const auto candidate = std::filesystem::weakly_canonical(base / std::filesystem::path(relU8), ec);
    if (ec || candidate.empty()) return std::nullopt;
    // Verify resolved path stays strictly inside modRoot.
    auto bIt = base.begin(), cIt = candidate.begin();
    for (; bIt != base.end(); ++bIt, ++cIt) {
        if (cIt == candidate.end() || *bIt != *cIt) return std::nullopt;
    }
    if (cIt == candidate.end()) return std::nullopt;
    return candidate;
}

inline std::string SoundName(SoundMode mode) {
    return mode == SoundMode::None ? "None" : "Simple";
}

inline Spec Parse(const Json& value,
                  bool defaultLooping,
                  SoundMode defaultSound,
                  const std::vector<std::string>& allowedTriggers,
                  const std::string& defaultTrigger,
                  const std::string& label) {
    Spec spec;
    spec.Looping = defaultLooping;
    spec.Sound = defaultSound;
    spec.On = defaultTrigger;

    if (value.is_string()) {
        spec.Path = value.get<std::string>();
        if (!ValidPath(spec.Path)) {
            throw std::runtime_error(label + ": Video must be a cooked UBinkMediaPlayer object path (/Mount/Path/Asset.Asset) or a mod-relative .bk2 path (e.g. videos/clip.bk2)");
        }
        return spec;
    }
    if (!value.is_object()) {
        throw std::runtime_error(label + ": Video must be a path string or an object { Path, Text, Looping, Sound, On }");
    }
    for (const auto& [key, entry] : value.items()) {
        if (key == "$Comment") continue;
        if (key != "Path" && key != "Text" && key != "Looping" && key != "Sound" && key != "On") {
            throw std::runtime_error(label + ": unknown Video field '" + key + "'");
        }
    }
    if (!value.contains("Path") || !value["Path"].is_string()) {
        throw std::runtime_error(label + ": Video.Path is required and must be a string");
    }
    spec.Path = value["Path"].get<std::string>();
    if (!ValidPath(spec.Path)) {
        throw std::runtime_error(label + ": Video.Path must be a cooked UBinkMediaPlayer object path (/Mount/Path/Asset.Asset) or a mod-relative .bk2 path (e.g. videos/clip.bk2)");
    }
    if (value.contains("Text")) {
        if (!value["Text"].is_string()) throw std::runtime_error(label + ": Video.Text must be a string");
        spec.Text = value["Text"].get<std::string>();
        if (spec.Text.size() > 512) throw std::runtime_error(label + ": Video.Text must be at most 512 characters");
        for (unsigned char c : spec.Text) {
            if (c < 32 && c != '\n') throw std::runtime_error(label + ": Video.Text contains unsupported control characters");
        }
    }
    if (value.contains("Looping")) {
        if (!value["Looping"].is_boolean()) throw std::runtime_error(label + ": Video.Looping must be boolean");
        spec.Looping = value["Looping"].get<bool>();
    }
    if (value.contains("Sound")) {
        if (!value["Sound"].is_string()) throw std::runtime_error(label + ": Video.Sound must be \"None\" or \"Simple\"");
        const auto s = value["Sound"].get<std::string>();
        if (s == "None") spec.Sound = SoundMode::None;
        else if (s == "Simple") spec.Sound = SoundMode::Simple;
        else throw std::runtime_error(label + ": Video.Sound must be \"None\" or \"Simple\"");
    }
    if (value.contains("On")) {
        if (allowedTriggers.empty()) {
            throw std::runtime_error(label + ": Video.On is not used here");
        }
        if (!value["On"].is_string()) throw std::runtime_error(label + ": Video.On must be a string");
        spec.On = value["On"].get<std::string>();
        if (std::find(allowedTriggers.begin(), allowedTriggers.end(), spec.On) == allowedTriggers.end()) {
            std::string list;
            for (const auto& t : allowedTriggers) list += (list.empty() ? "" : ", ") + t;
            throw std::runtime_error(label + ": Video.On must be one of: " + list);
        }
    }
    return spec;
}

inline Json ToJson(const Spec& spec) {
    Json out = {
        {"Path", spec.Path},
        {"Looping", spec.Looping},
        {"Sound", SoundName(spec.Sound)}
    };
    if (!spec.Text.empty()) out["Text"] = spec.Text;
    if (!spec.On.empty()) out["On"] = spec.On;
    return out;
}
} // namespace PS::VideoReference
