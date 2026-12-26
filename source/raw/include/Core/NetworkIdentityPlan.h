#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>
#include "Core/RegistrationDiagnostics.h"

namespace PS::NetworkIdentityPlan {
    inline constexpr std::size_t Capacity =
        std::numeric_limits<std::uint16_t>::max();

    // A top-level item usually repeats the package basename after the dot.
    // The FName pool may display that object name with a peer-specific case.
    // Keep the package bytes and the existing wire hash for canonical peers.
    inline void NormalizeItemPath(std::string& path, std::string_view subsystem)
    {
        if (subsystem != "/Script/Dominion.ItemSubsystem" || !path.starts_with('/')) return;
        const auto slash = path.rfind('/');
        const auto dot = path.find('.', slash + 1);
        if (dot == std::string::npos || dot == slash + 1) return;
        const std::string_view view(path);
        const auto name = view.substr(slash + 1, dot - slash - 1);
        const auto object = view.substr(dot + 1);
        if (name.size() != object.size() || name == object) return;
        const auto fold = [](unsigned char c) {
            return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : static_cast<int>(c);
        };
        for (std::size_t i = 0; i < name.size(); ++i)
            if (fold(name[i]) != fold(object[i])) return;
        std::copy(name.begin(), name.end(), path.begin() + dot + 1);
    }

    struct Candidate {
        std::string Identity;
        std::string AssetPath;
        std::size_t SourceIndex = 0;
        // Supplied from the audited network object's membership, not merely
        // its presence in the persistence-ID map. Both registries can need repair.
        bool NetworkRegistered = false;
    };

    inline std::vector<Candidate> Canonicalize(
        std::span<const Candidate> candidates, std::size_t preservedPrefix)
    {
        if (preservedPrefix > Capacity)
            throw std::runtime_error("Network identity registry exceeds uint16 capacity");

        std::vector<Candidate> ordered(candidates.begin(), candidates.end());
        std::ranges::sort(ordered, {}, [](const Candidate& value) {
            return std::tie(value.Identity, value.AssetPath);
        });
        std::string_view previousIdentity;
        std::string_view previousAssetPath;
        std::size_t additions = 0;
        std::size_t reused = 0;
        for (const auto& candidate : ordered)
        {
            if (candidate.Identity.empty() || candidate.AssetPath.empty())
                throw std::runtime_error("Network identity candidate is incomplete");
            if (candidate.Identity == previousIdentity)
                throw std::runtime_error(
                    "Duplicate persistence identity in network registration plan: "
                    + candidate.Identity + " (owner='"
                    + PS::RegistrationDiagnostics::Source(previousAssetPath)
                    + "' asset='" + std::string(previousAssetPath)
                    + "' vs owner='"
                    + PS::RegistrationDiagnostics::Source(candidate.AssetPath)
                    + "' asset='" + candidate.AssetPath + "')");
            previousIdentity = candidate.Identity;
            previousAssetPath = candidate.AssetPath;
            if (candidate.NetworkRegistered) ++reused;
            else ++additions;
        }
        if (reused > preservedPrefix)
            throw std::runtime_error(
                "Reused network identity count exceeds the audited registry prefix");
        // Discovery includes already registered assets on every pass. Keep them
        // in the plan for validation/repair, but never reserve another ID for them.
        if (additions > Capacity - preservedPrefix)
            throw std::runtime_error(
                "Network identity registry exceeds uint16 capacity (existing="
                + std::to_string(preservedPrefix) + ", new="
                + std::to_string(additions) + ", maximum="
                + std::to_string(Capacity) + ")");
        return ordered;
    }

    struct FingerprintHasher {
        std::uint64_t Hash = 14695981039346656037ULL;
        std::size_t Index = 0;

        void AppendBytes(std::string_view bytes) noexcept
        {
            for (const unsigned char byte : bytes)
            {
                Hash ^= byte;
                Hash *= 1099511628211ULL;
            }
        }

        void Add(std::string_view path) noexcept
        {
            char indexText[std::numeric_limits<std::size_t>::digits10 + 1];
            const auto end = std::to_chars(indexText, indexText + sizeof(indexText), Index++).ptr;
            AppendBytes(std::string_view(indexText, end));
            AppendBytes("=");
            AppendBytes(path);
            AppendBytes("\n");
        }

        std::string Finalize() const
        {
            constexpr char Hex[] = "0123456789abcdef";
            std::string result(16, '0');
            std::uint64_t h = Hash;
            for (int offset = 15; offset >= 0; --offset)
            {
                result[static_cast<std::size_t>(offset)] = Hex[h & 0xf];
                h >>= 4;
            }
            return result;
        }
    };

    inline std::string Fingerprint(std::span<const std::string> orderedPaths)
    {
        FingerprintHasher hasher;
        for (const auto& path : orderedPaths) hasher.Add(path);
        return hasher.Finalize();
    }
}
