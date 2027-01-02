#pragma once

#include "Core/ConfigFiles.h"
#include "Runtime/Storefront.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace PS::GarbageCollectionTuning {
    struct Entry {
        std::string_view Key;
        std::string_view Value;
    };

    inline constexpr std::string_view SectionName = "/Script/Engine.GarbageCollectionSettings";
    inline constexpr std::string_view SectionHeader = "[/Script/Engine.GarbageCollectionSettings]";
    inline constexpr size_t MaximumEngineIniBytes = 2u * 1024u * 1024u;

    // Universally safe UE5 GC efficiency flags. Intentionally omits
    // gc.TimeBetweenPurgingPendingKillObjects because longer purge intervals
    // trade higher RAM usage for fewer GC sweeps and vary by machine RAM.
    inline constexpr std::array<Entry, 4> SafeEntries{{
        {"gc.AllowParallelGC", "1"},
        {"gc.CreateGCClusters", "1"},
        {"gc.ActorClusteringEnabled", "1"},
        {"gc.IncrementalBeginDestroyEnabled", "1"},
    }};

    struct MergeResult {
        bool Changed = false;
        size_t AddedCount = 0;
        std::string Contents;
        std::vector<std::string> AddedKeys;
    };

    struct ApplyResult {
        enum class Status { Skipped, AlreadyConfigured, Updated, Failed };
        Status Outcome = Status::Skipped;
        size_t AddedCount = 0;
        std::filesystem::path Path;
        std::string Detail;
    };

    namespace Detail {
        inline std::string_view Trim(std::string_view text) noexcept {
            const auto first = text.find_first_not_of(" \t\r\n");
            if (first == std::string_view::npos) return {};
            const auto last = text.find_last_not_of(" \t\r\n");
            return text.substr(first, last - first + 1);
        }

        inline bool EqualsInsensitive(std::string_view a, std::string_view b) noexcept {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(a[i]))
                    != std::tolower(static_cast<unsigned char>(b[i]))) {
                    return false;
                }
            }
            return true;
        }

        inline std::string_view StripInlineComment(std::string_view line) noexcept {
            const auto trimmed = Trim(line);
            if (trimmed.empty() || trimmed.front() == ';' || trimmed.front() == '#') return {};
            return trimmed;
        }

        inline bool IsSectionLine(std::string_view trimmed, std::string_view& outName) noexcept {
            if (trimmed.size() < 2 || trimmed.front() != '[') return false;
            const auto close = trimmed.find(']');
            if (close == std::string_view::npos) return false;
            const auto trailing = Trim(trimmed.substr(close + 1));
            if (!trailing.empty() && trailing.front() != ';' && trailing.front() != '#') return false;
            outName = Trim(trimmed.substr(1, close - 1));
            return true;
        }

        inline std::string_view DetectLineEnding(std::string_view text) noexcept {
            const auto lf = text.find('\n');
            if (lf == std::string_view::npos) return "\r\n";
            return (lf > 0 && text[lf - 1] == '\r') ? "\r\n" : "\n";
        }
    }

    inline MergeResult MergeEngineIni(std::string_view original) {
        const auto nl = Detail::DetectLineEnding(original);
        std::array<bool, SafeEntries.size()> present{};
        bool foundSection = false;
        bool inTargetSection = false;
        size_t insertPos = original.size();
        bool insertNeedsLeadingNewline = false;

        size_t pos = 0;
        while (pos < original.size()) {
            const size_t lineStart = pos;
            const size_t lf = original.find('\n', pos);
            const size_t lineEnd = (lf == std::string_view::npos) ? original.size() : lf + 1;
            std::string_view line = original.substr(lineStart, lineEnd - lineStart);
            if (lineStart == 0 && line.starts_with("\xEF\xBB\xBF")) {
                line.remove_prefix(3);
            }

            const auto active = Detail::StripInlineComment(line);
            std::string_view sectionName;
            if (!active.empty() && Detail::IsSectionLine(active, sectionName)) {
                inTargetSection = Detail::EqualsInsensitive(sectionName, SectionName);
                if (inTargetSection) {
                    foundSection = true;
                    insertPos = lineEnd;
                    insertNeedsLeadingNewline = (lf == std::string_view::npos);
                }
            } else if (inTargetSection && !active.empty()) {
                insertPos = lineEnd;
                insertNeedsLeadingNewline = (lf == std::string_view::npos);
                const auto eq = active.find('=');
                if (eq != std::string_view::npos) {
                    const auto key = Detail::Trim(active.substr(0, eq));
                    for (size_t i = 0; i < SafeEntries.size(); ++i) {
                        if (Detail::EqualsInsensitive(key, SafeEntries[i].Key)) {
                            present[i] = true;
                        }
                    }
                }
            }

            pos = lineEnd;
        }

        MergeResult result;
        std::string addition;
        for (size_t i = 0; i < SafeEntries.size(); ++i) {
            if (!present[i]) {
                result.AddedKeys.emplace_back(SafeEntries[i].Key);
                addition.append(SafeEntries[i].Key);
                addition.push_back('=');
                addition.append(SafeEntries[i].Value);
                addition.append(nl);
            }
        }

        if (result.AddedKeys.empty()) {
            return result;
        }

        result.Changed = true;
        result.AddedCount = result.AddedKeys.size();

        if (foundSection) {
            result.Contents.reserve(original.size() + addition.size() + nl.size());
            result.Contents.append(original.substr(0, insertPos));
            if (insertNeedsLeadingNewline) {
                result.Contents.append(nl);
            }
            result.Contents.append(addition);
            result.Contents.append(original.substr(insertPos));
        } else {
            result.Contents.reserve(original.size() + SectionHeader.size() + addition.size() + nl.size() * 3);
            result.Contents.append(original);
            if (!original.empty()) {
                if (original.back() != '\n') {
                    result.Contents.append(nl);
                }
                const auto trimmedEnd = original.find_last_not_of(" \t\r\n");
                if (trimmedEnd != std::string_view::npos) {
                    const auto trailingNewlines = std::count(
                        original.begin() + static_cast<std::ptrdiff_t>(trimmedEnd + 1),
                        original.end(), '\n');
                    if (trailingNewlines < 2) {
                        result.Contents.append(nl);
                    }
                }
            }
            result.Contents.append(SectionHeader);
            result.Contents.append(nl);
            result.Contents.append(addition);
        }

        return result;
    }

    inline std::filesystem::path ResolveEngineIniPath(
        const PS::Storefront::Detection& detection,
        const std::filesystem::path& localAppData,
        std::string_view serverSavedDirectoryOverride = {})
    {
        namespace fs = std::filesystem;
        if (detection.DedicatedServer) {
            if (detection.Executable.empty()) return {};
            const auto binPlatform = detection.Executable.parent_path();
            const auto binaries = binPlatform.parent_path();
            const auto projectRoot = binaries.parent_path();
            if (projectRoot.empty() || projectRoot == binaries) return {};
            fs::path savedRoot;
            const auto trimmed = Detail::Trim(serverSavedDirectoryOverride);
            if (!trimmed.empty()) {
                const fs::path candidate = fs::u8path(std::string(trimmed));
                savedRoot = candidate.is_absolute() ? candidate : (projectRoot / candidate);
            } else {
                savedRoot = projectRoot / L"Saved";
            }
            return savedRoot / L"Config" / L"WindowsServer" / L"Engine.ini";
        }
        if (localAppData.empty()) return {};
        if (detection.Value == PS::Storefront::Kind::GamePass) {
            return localAppData / L"RSDragonwilds" / L"Saved" / L"Config" / L"WinGDK" / L"Engine.ini";
        }
        if (detection.Value == PS::Storefront::Kind::SteamEpic) {
            return localAppData / L"RSDragonwilds" / L"Saved" / L"Config" / L"Windows" / L"Engine.ini";
        }
        return {};
    }

    inline std::filesystem::path LocalAppDataPath() noexcept {
        try {
            wchar_t buffer[32768]{};
            const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, _countof(buffer));
            if (length == 0 || length >= _countof(buffer)) return {};
            return std::filesystem::path(std::wstring(buffer, length));
        } catch (...) {
            return {};
        }
    }

    inline ApplyResult EnsureApplied(const std::filesystem::path& engineIniPath) noexcept {
        namespace fs = std::filesystem;
        ApplyResult result;
        result.Path = engineIniPath;
        if (engineIniPath.empty()) {
            result.Outcome = ApplyResult::Status::Skipped;
            result.Detail = "Engine.ini path could not be resolved for this runtime";
            return result;
        }
        try {
            const auto parent = engineIniPath.parent_path();
            std::error_code ec;
            const auto parentStatus = fs::symlink_status(parent, ec);
            if (ec || !fs::exists(parentStatus) || !fs::is_directory(parentStatus) || fs::is_symlink(parentStatus)) {
                result.Outcome = ApplyResult::Status::Skipped;
                result.Detail = "config directory does not exist yet";
                return result;
            }

            std::string existing;
            const auto fileStatus = fs::symlink_status(engineIniPath, ec);
            if (!ec && fs::exists(fileStatus)) {
                if (fs::is_symlink(fileStatus) || !fs::is_regular_file(fileStatus)) {
                    result.Outcome = ApplyResult::Status::Failed;
                    result.Detail = "Engine.ini is not a regular file";
                    return result;
                }
                existing = PS::ConfigFiles::Read(engineIniPath, MaximumEngineIniBytes);
            }

            const auto merged = MergeEngineIni(existing);
            if (!merged.Changed) {
                result.Outcome = ApplyResult::Status::AlreadyConfigured;
                result.Detail = "all safe GC flags already present";
                return result;
            }

            PS::ConfigFiles::Write(engineIniPath, merged.Contents);
            result.Outcome = ApplyResult::Status::Updated;
            result.AddedCount = merged.AddedCount;
            for (size_t i = 0; i < merged.AddedKeys.size(); ++i) {
                if (i > 0) result.Detail += ", ";
                result.Detail += merged.AddedKeys[i];
            }
            return result;
        } catch (const std::exception& error) {
            result.Outcome = ApplyResult::Status::Failed;
            result.Detail = error.what();
            return result;
        } catch (...) {
            result.Outcome = ApplyResult::Status::Failed;
            result.Detail = "unexpected error updating Engine.ini";
            return result;
        }
    }

    inline ApplyResult ApplyForCurrentStorefront(std::string_view serverSavedDirectoryOverride = {}) noexcept {
        try {
            const auto path = ResolveEngineIniPath(
                PS::Storefront::CurrentDetection(),
                LocalAppDataPath(),
                serverSavedDirectoryOverride);
            return EnsureApplied(path);
        } catch (const std::exception& error) {
            return {ApplyResult::Status::Failed, 0, {}, error.what()};
        } catch (...) {
            return {ApplyResult::Status::Failed, 0, {}, "unexpected error resolving Engine.ini"};
        }
    }
}
