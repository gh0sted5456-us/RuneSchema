#pragma once

#include "Core/CacheBundleIO.h"
#include "Core/CookedPakRegistryManifest.h"
#include "Core/PakDiscovery.h"
#include "Runtime/NativeExecutableDiscovery.h"
#include "Runtime/Storefront.h"
#include "Utility/BuildInfo.h"
#include "Helpers/String.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <windows.h>

namespace PS::CookedRegistryCache {
    struct Payload {
        std::vector<PS::CookedPakRegistryManifest::Manifest> Manifests;
        std::vector<nlohmann::json> ModEntries;
        std::vector<nlohmann::json> Audit;
        std::vector<std::string> Keys;
        std::vector<std::pair<std::string, std::string>> Declarations;
    };

    inline std::filesystem::path CachePath(const std::string& fingerprint) {
        if (fingerprint.empty()) return {};
        const auto tag = RC::to_generic_string(fingerprint.substr(0, std::min<std::size_t>(16, fingerprint.size())));
        if (PS::Storefront::IsDedicatedServer()) {
            wchar_t exeBuf[MAX_PATH * 2]{};
            const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf)));
            if (exeLen == 0 || exeLen >= std::size(exeBuf)) return {};
            const auto cacheDir = std::filesystem::path(std::wstring(exeBuf, exeLen)).parent_path().parent_path().parent_path()
                / L"Saved" / L"RuneSchema" / L"cache";
            return cacheDir / (L"server_cooked-registry-v1-" + tag + L".bin");
        }
        wchar_t buf[MAX_PATH * 2]{};
        const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, static_cast<DWORD>(std::size(buf)));
        if (n == 0 || n >= std::size(buf)) return {};
        return std::filesystem::path(buf) / L"RSDragonwilds" / L"RuneSchema" / L"cache" / (L"cooked-registry-v1-" + tag + L".bin");
    }

    inline std::string ComputeFingerprint(const std::vector<PS::PakDiscovery::Root>& roots,
                                          const std::vector<std::string>& owners) {
        try {
            const auto* base = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
            std::uint32_t stamp = 0, imageSize = 0;
            if (!PS::NativeExecutableDiscovery::Detail::ReadMainImageStamp(base, stamp, imageSize)) return {};
            std::vector<std::filesystem::path> scanDirs;
            scanDirs.reserve(roots.size() + 2);
            for (const auto& root : roots) scanDirs.push_back(root.Path);
            wchar_t exeBuf[MAX_PATH * 2]{};
            if (const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf)));
                exeLen > 0 && exeLen < std::size(exeBuf)) {
                scanDirs.push_back(std::filesystem::path(exeBuf).parent_path().parent_path().parent_path() / L"Content" / L"Paks");
            }
            std::vector<std::string> entries;
            std::error_code ec;
            for (const auto& dir : scanDirs) {
                if (!std::filesystem::is_directory(dir, ec)) { ec.clear(); continue; }
                for (std::filesystem::recursive_directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec), end;
                    !ec && it != end; it.increment(ec)) {
                    if (!it->is_regular_file(ec)) continue;
                    auto ext = it->path().extension().string();
                    for (auto& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (ext != ".pak" && ext != ".utoc") continue;
                    const auto canonical = std::filesystem::weakly_canonical(it->path(), ec);
                    const auto size = std::filesystem::file_size(it->path(), ec);
                    const auto mtime = std::filesystem::last_write_time(it->path(), ec).time_since_epoch().count();
                    if (ec) { ec.clear(); continue; }
                    entries.push_back(canonical.generic_string() + "|" + std::to_string(size) + "|" + std::to_string(mtime));
                }
                ec.clear();
            }
            if (entries.empty()) return {};
            std::sort(entries.begin(), entries.end());
            entries.erase(std::unique(entries.begin(), entries.end()), entries.end());
            std::vector<std::string> sortedOwners = owners;
            std::sort(sortedOwners.begin(), sortedOwners.end());
            std::string payload = "rscr1|" + std::string(PS::BuildInfo::Version) + "|"
                + std::to_string(stamp) + "|" + std::to_string(imageSize);
            for (const auto& o : sortedOwners) { payload.push_back('\n'); payload.append("O:"); payload.append(o); }
            for (const auto& e : entries) { payload.push_back('\n'); payload.append("P:"); payload.append(e); }
            return PS::CacheBundleIO::Hash(payload);
        } catch (...) {
            return {};
        }
    }

    namespace Detail {
        struct Writer {
            std::string Buf;
            void U8(std::uint8_t v) { Buf.push_back(static_cast<char>(v)); }
            void U32(std::uint32_t v) { Buf.append(reinterpret_cast<const char*>(&v), sizeof(v)); }
            void U64(std::uint64_t v) { Buf.append(reinterpret_cast<const char*>(&v), sizeof(v)); }
            void Str(const std::string& s) {
                U32(static_cast<std::uint32_t>(s.size()));
                Buf.append(s.data(), s.size());
            }
            void Bytes(const std::vector<std::uint8_t>& b) {
                U32(static_cast<std::uint32_t>(b.size()));
                Buf.append(reinterpret_cast<const char*>(b.data()), b.size());
            }
            void StrVec(const std::vector<std::string>& v) {
                U32(static_cast<std::uint32_t>(v.size()));
                for (const auto& s : v) Str(s);
            }
        };

        struct Reader {
            const char* Data = nullptr;
            std::size_t Size = 0;
            std::size_t Pos = 0;
            bool U8(std::uint8_t& out) {
                if (Pos + 1 > Size) return false;
                out = static_cast<std::uint8_t>(Data[Pos++]);
                return true;
            }
            bool U32(std::uint32_t& out) {
                if (Pos + 4 > Size) return false;
                std::memcpy(&out, Data + Pos, 4);
                Pos += 4;
                return true;
            }
            bool U64(std::uint64_t& out) {
                if (Pos + 8 > Size) return false;
                std::memcpy(&out, Data + Pos, 8);
                Pos += 8;
                return true;
            }
            bool Str(std::string& out, std::size_t maxLen = 16 * 1024 * 1024) {
                std::uint32_t len = 0;
                if (!U32(len) || len > maxLen || Pos + len > Size) return false;
                out.assign(Data + Pos, len);
                Pos += len;
                return true;
            }
            bool Bytes(std::vector<std::uint8_t>& out, std::size_t maxLen = 32 * 1024 * 1024) {
                std::uint32_t len = 0;
                if (!U32(len) || len > maxLen || Pos + len > Size) return false;
                out.resize(len);
                if (len) std::memcpy(out.data(), Data + Pos, len);
                Pos += len;
                return true;
            }
            bool StrVec(std::vector<std::string>& out, std::size_t maxCount = 262144) {
                std::uint32_t n = 0;
                if (!U32(n) || n > maxCount) return false;
                out.clear();
                out.reserve(n);
                for (std::uint32_t i = 0; i < n; ++i) {
                    std::string s;
                    if (!Str(s)) return false;
                    out.push_back(std::move(s));
                }
                return true;
            }
        };
        inline std::string FastPayloadChecksum(std::string_view data) noexcept {
            std::uint64_t h1 = 14695981039346656037ULL;
            std::uint64_t h2 = 0x9e3779b97f4a7c15ULL;
            const std::size_t n = data.size();
            const std::size_t blocks = n / 8;
            for (std::size_t i = 0; i < blocks; ++i) {
                std::uint64_t word = 0;
                std::memcpy(&word, data.data() + i * 8, 8);
                h1 ^= word;
                h1 *= 0x100000001b3ULL;
                h2 ^= word + 0x517cc1b727220a95ULL + (h2 << 6) + (h2 >> 2);
            }
            for (std::size_t i = blocks * 8; i < n; ++i) {
                const auto b = static_cast<unsigned char>(data[i]);
                h1 ^= b;
                h1 *= 0x100000001b3ULL;
                h2 ^= static_cast<std::uint64_t>(b) + (h2 << 6) + (h2 >> 2);
            }
            constexpr char Hex[] = "0123456789abcdef";
            std::string out(32, '0');
            for (int i = 15; i >= 0; --i) { out[static_cast<std::size_t>(i)] = Hex[h1 & 0xf]; h1 >>= 4; }
            for (int i = 31; i >= 16; --i) { out[static_cast<std::size_t>(i)] = Hex[h2 & 0xf]; h2 >>= 4; }
            return out;
        }

        inline void PruneStaleCacheFiles(const std::filesystem::path& currentPath,
                                         std::wstring_view prefix,
                                         std::wstring_view suffix,
                                         std::size_t keepCount = 3) noexcept {
            try {
                const auto dir = currentPath.parent_path();
                if (dir.empty()) return;
                std::error_code ec;
                const auto currentName = currentPath.filename().wstring();
                struct Candidate {
                    std::filesystem::path Path;
                    std::filesystem::file_time_type Stamp{};
                };
                std::vector<Candidate> stale;
                const auto now = std::filesystem::file_time_type::clock::now();
                for (std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec), end;
                     !ec && it != end; it.increment(ec)) {
                    if (!it->is_regular_file(ec)) { ec.clear(); continue; }
                    const auto name = it->path().filename().wstring();
                    if (!name.starts_with(prefix)) continue;
                    if (name == currentName) continue;
                    if (name.find(L".tmp.") != std::wstring::npos) {
                        const auto mtime = it->last_write_time(ec);
                        if (!ec && (now - mtime) > std::chrono::hours(1)) {
                            std::filesystem::remove(it->path(), ec);
                        }
                        ec.clear();
                        continue;
                    }
                    if (!name.ends_with(suffix)) continue;
                    const auto mtime = it->last_write_time(ec);
                    if (ec) { ec.clear(); continue; }
                    stale.push_back({it->path(), mtime});
                }
                const std::size_t keepOthers = keepCount > 0 ? keepCount - 1 : 0;
                if (stale.size() <= keepOthers) return;
                std::sort(stale.begin(), stale.end(), [](const Candidate& a, const Candidate& b) {
                    return a.Stamp > b.Stamp;
                });
                for (std::size_t i = keepOthers; i < stale.size(); ++i) {
                    std::filesystem::remove(stale[i].Path, ec);
                    ec.clear();
                }
            } catch (...) {}
        }
    }

    inline bool Write(const std::filesystem::path& path,
                      const std::string& fingerprint,
                      const Payload& data) {
        try {
            Detail::Writer w;
            w.Buf.reserve(256 * 1024);
            w.U32(static_cast<std::uint32_t>(data.Manifests.size()));
            for (const auto& m : data.Manifests) {
                w.Str(m.Owner);
                w.Str(m.Source);
                w.U32(static_cast<std::uint32_t>(m.AssetLanes.size()));
                for (const auto& lane : m.AssetLanes) {
                    w.Str(lane.Name);
                    w.StrVec(lane.Paths);
                }
                w.U32(static_cast<std::uint32_t>(m.SchemaPaths.size()));
                for (const auto& sp : m.SchemaPaths) w.Str(sp);
                w.Bytes(nlohmann::json::to_msgpack(m.LoaderDefinitions));
                w.StrVec(m.WearableMeshData);
                w.StrVec(m.MeleeAttackClasses);
                w.StrVec(m.RangedAttackClasses);
                w.StrVec(m.WorldComponents);
                w.U32(static_cast<std::uint32_t>(m.ConsoleCommands.size()));
                for (const auto& c : m.ConsoleCommands) { w.Str(c.Owner); w.Str(c.Id); w.Str(c.Class); }
                w.U32(static_cast<std::uint32_t>(m.LocalServices.size()));
                for (const auto& s : m.LocalServices) {
                    w.Str(s.Owner); w.Str(s.Id); w.Str(s.Class); w.U8(s.Templates ? 1 : 0); w.StrVec(s.ComputeProviders);
                }
                w.StrVec(m.CacheAssets);
                w.U64(m.Fingerprint);
            }
            w.Bytes(nlohmann::json::to_msgpack(nlohmann::json(data.ModEntries)));
            w.Bytes(nlohmann::json::to_msgpack(nlohmann::json(data.Audit)));
            w.StrVec(data.Keys);
            w.U32(static_cast<std::uint32_t>(data.Declarations.size()));
            for (const auto& [o, s] : data.Declarations) { w.Str(o); w.Str(s); }

            const auto payloadHash = Detail::FastPayloadChecksum(w.Buf);
            Detail::Writer file;
            file.Buf.reserve(w.Buf.size() + 256);
            file.Buf.append("RSCR0002", 8);
            file.Str(fingerprint);
            file.Str(payloadHash);
            file.U32(static_cast<std::uint32_t>(w.Buf.size()));
            file.Buf.append(w.Buf);

            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
            auto tmp = path;
            tmp += L".tmp." + std::to_wstring(GetCurrentProcessId());
            {
                std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                if (!out) return false;
                out.write(file.Buf.data(), static_cast<std::streamsize>(file.Buf.size()));
                if (!out.good()) { std::filesystem::remove(tmp, ec); return false; }
            }
            if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                std::filesystem::remove(tmp, ec);
                return false;
            }
            const std::wstring_view prefix = PS::Storefront::IsDedicatedServer()
                ? std::wstring_view(L"server_cooked-registry-v1-")
                : std::wstring_view(L"cooked-registry-v1-");
            Detail::PruneStaleCacheFiles(path, prefix, L".bin", 3);
            return true;
        } catch (...) {
            return false;
        }
    }

    inline bool Read(const std::filesystem::path& path,
                     const std::string& expectedFingerprint,
                     Payload& out) {
        try {
            std::error_code ec;
            const auto fileSize = std::filesystem::file_size(path, ec);
            if (ec || fileSize < 32 || fileSize > 64 * 1024 * 1024) return false;
            std::ifstream in(path, std::ios::binary);
            if (!in) return false;
            std::string raw(static_cast<std::size_t>(fileSize), '\0');
            in.read(raw.data(), static_cast<std::streamsize>(fileSize));
            if (!in) return false;
            if (std::memcmp(raw.data(), "RSCR0002", 8) != 0) return false;
            Detail::Reader hdr{raw.data() + 8, raw.size() - 8, 0};
            std::string fp, payloadHash;
            std::uint32_t payloadLen = 0;
            if (!hdr.Str(fp, 256) || fp != expectedFingerprint) return false;
            if (!hdr.Str(payloadHash, 256)) return false;
            if (!hdr.U32(payloadLen) || hdr.Pos + payloadLen != hdr.Size) return false;
            const std::string_view payloadView(hdr.Data + hdr.Pos, payloadLen);
            if (Detail::FastPayloadChecksum(payloadView) != payloadHash) return false;

            Detail::Reader r{payloadView.data(), payloadView.size(), 0};
            std::uint32_t mCount = 0;
            if (!r.U32(mCount) || mCount > 8192) return false;
            out.Manifests.clear();
            out.Manifests.reserve(mCount);
            for (std::uint32_t i = 0; i < mCount; ++i) {
                PS::CookedPakRegistryManifest::Manifest m;
                if (!r.Str(m.Owner) || !r.Str(m.Source)) return false;
                std::uint32_t laneCount = 0;
                if (!r.U32(laneCount) || laneCount > 256) return false;
                m.AssetLanes.reserve(laneCount);
                for (std::uint32_t l = 0; l < laneCount; ++l) {
                    PS::CookedPakRegistryManifest::Lane lane;
                    if (!r.Str(lane.Name) || !r.StrVec(lane.Paths)) return false;
                    m.AssetLanes.push_back(std::move(lane));
                }
                std::uint32_t spCount = 0;
                if (!r.U32(spCount) || spCount > 65536) return false;
                for (std::uint32_t s = 0; s < spCount; ++s) {
                    std::string sp;
                    if (!r.Str(sp)) return false;
                    m.SchemaPaths.insert(std::move(sp));
                }
                std::vector<std::uint8_t> loaderDefBytes;
                if (!r.Bytes(loaderDefBytes)) return false;
                m.LoaderDefinitions = nlohmann::json::from_msgpack(loaderDefBytes);
                if (!m.LoaderDefinitions.is_object()) return false;
                if (!r.StrVec(m.WearableMeshData) || !r.StrVec(m.MeleeAttackClasses)
                    || !r.StrVec(m.RangedAttackClasses) || !r.StrVec(m.WorldComponents)) return false;
                std::uint32_t cmdCount = 0;
                if (!r.U32(cmdCount) || cmdCount > 1024) return false;
                m.ConsoleCommands.reserve(cmdCount);
                for (std::uint32_t c = 0; c < cmdCount; ++c) {
                    PS::CookedPakRegistryManifest::Manifest::ConsoleCommand cmd;
                    if (!r.Str(cmd.Owner) || !r.Str(cmd.Id) || !r.Str(cmd.Class)) return false;
                    m.ConsoleCommands.push_back(std::move(cmd));
                }
                std::uint32_t svcCount = 0;
                if (!r.U32(svcCount) || svcCount > 1024) return false;
                m.LocalServices.reserve(svcCount);
                for (std::uint32_t s = 0; s < svcCount; ++s) {
                    PS::CookedPakRegistryManifest::Manifest::LocalService svc;
                    std::uint8_t tmpl = 0;
                    if (!r.Str(svc.Owner) || !r.Str(svc.Id) || !r.Str(svc.Class) || !r.U8(tmpl)
                        || !r.StrVec(svc.ComputeProviders)) return false;
                    svc.Templates = tmpl != 0;
                    m.LocalServices.push_back(std::move(svc));
                }
                if (!r.StrVec(m.CacheAssets) || !r.U64(m.Fingerprint)) return false;
                out.Manifests.push_back(std::move(m));
            }
            std::vector<std::uint8_t> entriesBytes, auditBytes;
            if (!r.Bytes(entriesBytes) || !r.Bytes(auditBytes)) return false;
            const auto parsedEntries = nlohmann::json::from_msgpack(entriesBytes);
            const auto parsedAudit = nlohmann::json::from_msgpack(auditBytes);
            if (!parsedEntries.is_array() || !parsedAudit.is_array()) return false;
            out.ModEntries.assign(parsedEntries.begin(), parsedEntries.end());
            out.Audit.assign(parsedAudit.begin(), parsedAudit.end());
            if (!r.StrVec(out.Keys)) return false;
            std::uint32_t declCount = 0;
            if (!r.U32(declCount) || declCount > 8192) return false;
            out.Declarations.reserve(declCount);
            for (std::uint32_t d = 0; d < declCount; ++d) {
                std::string o, s;
                if (!r.Str(o) || !r.Str(s)) return false;
                out.Declarations.emplace_back(std::move(o), std::move(s));
            }
            return r.Pos == r.Size;
        } catch (...) {
            return false;
        }
    }
}
