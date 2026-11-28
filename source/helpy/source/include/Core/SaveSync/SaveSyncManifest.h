#pragma once
#include "Core/SaveSync/SaveSyncCrypto.h"
#include <nlohmann/json.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// What a device holds for one save collection: relative path -> size, SHA-256 and time.
namespace PS::SaveSync {
using Json = nlohmann::json;
namespace fs = std::filesystem;

inline constexpr size_t MaxFiles = 4096;               // Per collection.
inline constexpr uint64_t MaxFileBytes = 64ull << 20;  // 64 MiB per save file.
inline constexpr size_t MaxPath = 240;

// A collection is a folder of save files an app owns. Apps (Helpy itself, AFK, Grand Exchange, ...)
// register theirs; every device syncs a collection under the same Id.
struct Collection {
    std::string Id;        // "helpy.characters", "afk.ledger": lowercase [a-z0-9._-], owner prefix.
    std::string Owner;     // App that registered it: "helpy", "afk", "grandexchange".
    std::string Title;     // Shown to the user.
    fs::path Root;         // Local folder on this device.
    std::vector<std::string> Patterns{"*"}; // File-name globs ("*.json"); no folders.
    bool Recursive = false;
    bool JsonMerge = false; // Files are JSON documents: merge non-overlapping edits field by field.
};
inline bool Token(std::string_view value, size_t max = 64) {
    if (value.empty() || value.size() > max || value.front() == '.' || value.back() == '.') return false;
    for (unsigned char c : value) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
    return value.find("..") == value.npos;
}
// A safe relative path: forward slashes, no drive, no "..", no control characters, no ADS.
inline bool SafeRelative(std::string_view path) {
    if (path.empty() || path.size() > MaxPath || path.front() == '/' || path.back() == '/' || path.find(':') != path.npos || path.find('\\') != path.npos) return false;
    size_t begin = 0;
    while (begin <= path.size()) {
        const auto end = path.find('/', begin);
        const auto part = path.substr(begin, end == path.npos ? path.npos : end - begin);
        if (part.empty() || part == "." || part == ".." || part.back() == ' ' || part.back() == '.') return false;
        for (unsigned char c : part) if (c < 32 || c == 127 || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*') return false;
        if (end == path.npos) break; begin = end + 1;
    }
    return true;
}
inline bool Glob(std::string_view pattern, std::string_view name) {
    const auto lower = [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); };
    size_t p = 0, n = 0, star = std::string_view::npos, mark = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || lower(pattern[p]) == lower(name[n]))) { ++p; ++n; }
        else if (p < pattern.size() && pattern[p] == '*') { star = p++; mark = n; }
        else if (star != std::string_view::npos) { p = star + 1; n = ++mark; }
        else return false;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}
inline void Validate(const Collection& c) {
    if (!Token(c.Id) || !Token(c.Owner, 32) || c.Title.empty() || c.Title.size() > 96 || c.Root.empty() || c.Patterns.empty() || c.Patterns.size() > 16)
        throw std::runtime_error("Invalid save sync collection");
    for (const auto& p : c.Patterns) if (p.empty() || p.size() > 64 || p.find_first_of("/\\:") != p.npos) throw std::runtime_error("Invalid save sync pattern");
}

struct Entry {
    uint64_t Size = 0;
    std::string Sha256;     // Hex.
    int64_t Modified = 0;   // Unix milliseconds, informational only (never decides a merge).
    bool operator==(const Entry& o) const { return Sha256 == o.Sha256 && Size == o.Size; }
};
using Manifest = std::map<std::string, Entry>; // Relative path -> entry.

inline Json ToJson(const Manifest& m) {
    Json out = Json::object();
    for (const auto& [path, e] : m) out[path] = {{"Size", e.Size}, {"Sha256", e.Sha256}, {"Modified", e.Modified}};
    return out;
}
inline Manifest FromJson(const Json& j) {
    if (!j.is_object() || j.size() > MaxFiles) throw std::runtime_error("Invalid save sync manifest");
    Manifest m;
    for (const auto& [path, e] : j.items()) {
        if (!SafeRelative(path) || !e.is_object() || !e.at("Size").is_number_unsigned() || !e.at("Sha256").is_string() || e.at("Sha256").get_ref<const std::string&>().size() != 64)
            throw std::runtime_error("Invalid save sync manifest entry");
        const auto size = e.at("Size").get<uint64_t>(); if (size > MaxFileBytes) throw std::runtime_error("A save file exceeds the sync size limit");
        (void)Crypto::Unhex(e.at("Sha256").get<std::string>());
        m[path] = {size, e.at("Sha256").get<std::string>(), e.value("Modified", int64_t{})};
    }
    return m;
}

inline std::string ReadFile(const fs::path& file, uint64_t limit = MaxFileBytes) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read a save file");
    in.seekg(0, std::ios::end); const auto size = static_cast<uint64_t>(in.tellg()); in.seekg(0);
    if (size > limit) throw std::runtime_error("A save file exceeds the sync size limit");
    std::string data(static_cast<size_t>(size), '\0'); in.read(data.data(), static_cast<std::streamsize>(size));
    if (!in) throw std::runtime_error("Cannot read a save file");
    return data;
}
inline bool Linked(const fs::path& path) {
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}
inline int64_t UnixMillis(fs::file_time_type time) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::clock_cast<std::chrono::system_clock>(time).time_since_epoch()).count();
}
// Scans a collection's folder. Links are refused; files that change mid-read are skipped this round.
inline Manifest Scan(const Collection& c) {
    Validate(c);
    Manifest out;
    if (!fs::is_directory(c.Root)) return out;
    if (Linked(c.Root)) throw std::runtime_error("A save sync folder is a link; refusing it");
    const auto add = [&](const fs::directory_entry& entry) {
        if (!entry.is_regular_file() || Linked(entry.path())) return;
        const auto name = entry.path().filename().u8string();
        bool match = false; for (const auto& p : c.Patterns) match = match || Glob(p, std::string(name.begin(), name.end()));
        if (!match) return;
        const auto relative = entry.path().lexically_relative(c.Root).generic_u8string();
        const std::string rel(relative.begin(), relative.end());
        if (!SafeRelative(rel)) return;
        if (out.size() >= MaxFiles) throw std::runtime_error("A save sync collection has too many files");
        const auto before = entry.last_write_time();
        const auto data = ReadFile(entry.path());
        if (fs::last_write_time(entry.path()) != before) return; // Being written; next round.
        out[rel] = {data.size(), Crypto::Hex(Crypto::Sha256(data)), UnixMillis(before)};
    };
    if (c.Recursive) {
        for (auto it = fs::recursive_directory_iterator(c.Root); it != fs::recursive_directory_iterator{}; ++it) {
            if (it->is_directory() && (Linked(it->path()) || it->path().filename() == ".helpy-sync")) { it.disable_recursion_pending(); continue; }
            add(*it);
        }
    } else for (const auto& entry : fs::directory_iterator(c.Root)) add(entry);
    return out;
}
}
