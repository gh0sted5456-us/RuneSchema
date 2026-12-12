#pragma once
// Read-only decoder for Xbox / PC Game Pass Dragonwilds world (.xav) and container index files.
// - Game Pass world blobs (.xav) have a 12-byte header:
//     uint32_le HeaderSize = 12 (0x0000000C)
//     uint32_le Version    = 0x00010000
//     uint32_le UncompressedSize
//   followed by an RFC-1950 zlib stream (2-byte header + RFC-1951 DEFLATE + 4-byte big-endian Adler-32)
//   that decompresses to a standard SPUD "SAVE" world archive identical to Steam/Epic .sav files.
// - Never writes to SystemAppData\wgs; opens WGS files strictly read-only with full share flags.

#include "RSSavesWorldStore.h"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace PS::GamePassXavCodec {
namespace fs = std::filesystem;

inline constexpr std::uint32_t XavHeaderSize = 12u;
inline constexpr std::uint32_t XavVersion = 0x00010000u;

namespace detail {

inline std::uint32_t ReadLe32(const std::uint8_t* p) noexcept {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8)
        | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}

inline std::uint16_t ReadLe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(std::uint16_t(p[0]) | (std::uint16_t(p[1]) << 8));
}

inline std::uint32_t ReadBe32(const std::uint8_t* p) noexcept {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16)
        | (std::uint32_t(p[2]) << 8) | std::uint32_t(p[3]);
}

inline std::uint32_t ComputeAdler32(const std::uint8_t* data, std::size_t len) noexcept {
    constexpr std::uint32_t ModAdler = 65521u;
    std::uint32_t a = 1u;
    std::uint32_t b = 0u;
    std::size_t i = 0;
    while (i < len) {
        const std::size_t chunk = std::min<std::size_t>(len - i, 5552u);
        for (std::size_t k = 0; k < chunk; ++k) {
            a += data[i + k];
            b += a;
        }
        a %= ModAdler;
        b %= ModAdler;
        i += chunk;
    }
    return (b << 16) | a;
}

struct BitReader {
    const std::uint8_t* Data = nullptr;
    std::size_t Size = 0;
    std::size_t Pos = 0;
    std::uint64_t BitBuf = 0;
    int BitCount = 0;

    void Fill(int need) {
        while (BitCount < need && Pos < Size) {
            BitBuf |= static_cast<std::uint64_t>(Data[Pos++]) << BitCount;
            BitCount += 8;
        }
    }

    void Drop(int count) {
        BitBuf >>= count;
        BitCount -= count;
    }

    std::uint32_t ReadBits(int count) {
        if (count == 0) return 0;
        Fill(count);
        if (BitCount < count) throw std::runtime_error("Truncated DEFLATE bit stream");
        const auto v = static_cast<std::uint32_t>(BitBuf & ((1ULL << count) - 1ULL));
        Drop(count);
        return v;
    }

    void AlignToByte() {
        const int rem = BitCount & 7;
        if (rem > 0) Drop(rem);
    }

    std::uint8_t ReadAlignedByte() {
        if (BitCount >= 8) {
            const auto b = static_cast<std::uint8_t>(BitBuf & 0xFFu);
            Drop(8);
            return b;
        }
        if (Pos >= Size) throw std::runtime_error("Truncated DEFLATE stored block");
        return Data[Pos++];
    }
};

struct HuffmanTable {
    static constexpr int MaxBits = 15;
    std::array<int, MaxBits + 1> Counts{};
    std::array<int, MaxBits + 1> Offsets{};
    std::vector<std::uint16_t> Symbols;

    void Build(const std::uint8_t* lengths, std::size_t numSymbols) {
        Counts.fill(0);
        for (std::size_t i = 0; i < numSymbols; ++i) {
            const int len = lengths[i];
            if (len < 0 || len > MaxBits) throw std::runtime_error("Invalid Huffman code length");
            if (len > 0) ++Counts[static_cast<std::size_t>(len)];
        }
        int total = 0;
        for (int bits = 1; bits <= MaxBits; ++bits) {
            Offsets[static_cast<std::size_t>(bits)] = total;
            total += Counts[static_cast<std::size_t>(bits)];
        }
        Symbols.assign(static_cast<std::size_t>(std::max(1, total)), 0);
        std::array<int, MaxBits + 1> nextOffset = Offsets;
        for (std::size_t sym = 0; sym < numSymbols; ++sym) {
            const int len = lengths[sym];
            if (len > 0) {
                Symbols[static_cast<std::size_t>(nextOffset[static_cast<std::size_t>(len)]++)] = static_cast<std::uint16_t>(sym);
            }
        }
    }

    std::uint16_t Decode(BitReader& br) const {
        int code = 0;
        int first = 0;
        for (int bits = 1; bits <= MaxBits; ++bits) {
            code |= static_cast<int>(br.ReadBits(1));
            const int count = Counts[static_cast<std::size_t>(bits)];
            if (code - count < first) {
                const int idx = Offsets[static_cast<std::size_t>(bits)] + (code - first);
                return Symbols[static_cast<std::size_t>(idx)];
            }
            first += count;
            first <<= 1;
            code <<= 1;
        }
        throw std::runtime_error("Invalid Huffman code in DEFLATE stream");
    }
};

inline void InflateZlibStream(const std::uint8_t* zData, std::size_t zLen, std::string& out, std::size_t expectedSize) {
    if (zLen < 6) throw std::runtime_error("Zlib stream is too short");
    const std::uint8_t cmf = zData[0];
    const std::uint8_t flg = zData[1];
    if ((cmf & 0x0Fu) != 8u || ((cmf >> 4) > 7u) || (((std::uint32_t(cmf) << 8) + flg) % 31u != 0u) || (flg & 0x20u) != 0u)
        throw std::runtime_error("Invalid RFC-1950 zlib header");

    out.clear();
    out.reserve(expectedSize);

    static constexpr std::array<std::uint16_t, 29> LenBase{{
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
    }};
    static constexpr std::array<std::uint8_t, 29> LenExtra{{
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
    }};
    static constexpr std::array<std::uint16_t, 30> DistBase{{
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    }};
    static constexpr std::array<std::uint8_t, 30> DistExtra{{
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
    }};
    static constexpr std::array<std::uint8_t, 19> CodeLenOrder{{
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    }};

    BitReader br{zData + 2, zLen - 6, 0, 0, 0};
    HuffmanTable litLenTable, distTable, codeLenTable;
    std::array<std::uint8_t, 320> lengths{};

    bool finalBlock = false;
    while (!finalBlock) {
        finalBlock = (br.ReadBits(1) != 0);
        const std::uint32_t btype = br.ReadBits(2);
        if (btype == 0u) {
            br.AlignToByte();
            const std::uint16_t len = static_cast<std::uint16_t>(br.ReadAlignedByte() | (std::uint16_t(br.ReadAlignedByte()) << 8));
            const std::uint16_t nlen = static_cast<std::uint16_t>(br.ReadAlignedByte() | (std::uint16_t(br.ReadAlignedByte()) << 8));
            if (static_cast<std::uint16_t>(~nlen) != len)
                throw std::runtime_error("DEFLATE stored block length complement mismatch");
            if (out.size() + len > expectedSize)
                throw std::runtime_error("DEFLATE stored block exceeds expected uncompressed size");
            for (std::uint16_t i = 0; i < len; ++i)
                out.push_back(static_cast<char>(br.ReadAlignedByte()));
            continue;
        }
        if (btype == 1u) {
            lengths.fill(0);
            for (int i = 0; i <= 143; ++i) lengths[static_cast<std::size_t>(i)] = 8;
            for (int i = 144; i <= 255; ++i) lengths[static_cast<std::size_t>(i)] = 9;
            for (int i = 256; i <= 279; ++i) lengths[static_cast<std::size_t>(i)] = 7;
            for (int i = 280; i <= 287; ++i) lengths[static_cast<std::size_t>(i)] = 8;
            litLenTable.Build(lengths.data(), 288);
            std::array<std::uint8_t, 32> fixedDist{};
            fixedDist.fill(5);
            distTable.Build(fixedDist.data(), 32);
        } else if (btype == 2u) {
            const std::size_t hlit = br.ReadBits(5) + 257u;
            const std::size_t hdist = br.ReadBits(5) + 1u;
            const std::size_t hclen = br.ReadBits(4) + 4u;
            if (hlit > 286u || hdist > 30u)
                throw std::runtime_error("DEFLATE dynamic table counts out of range");
            std::array<std::uint8_t, 19> clens{};
            for (std::size_t i = 0; i < hclen; ++i)
                clens[CodeLenOrder[i]] = static_cast<std::uint8_t>(br.ReadBits(3));
            codeLenTable.Build(clens.data(), 19);

            lengths.fill(0);
            const std::size_t totalCodes = hlit + hdist;
            std::size_t idx = 0;
            while (idx < totalCodes) {
                const std::uint16_t sym = codeLenTable.Decode(br);
                if (sym < 16u) {
                    lengths[idx++] = static_cast<std::uint8_t>(sym);
                } else if (sym == 16u) {
                    if (idx == 0) throw std::runtime_error("DEFLATE repeat length with no prior symbol");
                    const std::size_t rep = br.ReadBits(2) + 3u;
                    if (idx + rep > totalCodes) throw std::runtime_error("DEFLATE repeat length overflow");
                    const std::uint8_t prev = lengths[idx - 1];
                    for (std::size_t r = 0; r < rep; ++r) lengths[idx++] = prev;
                } else if (sym == 17u) {
                    const std::size_t rep = br.ReadBits(3) + 3u;
                    if (idx + rep > totalCodes) throw std::runtime_error("DEFLATE zero run overflow");
                    for (std::size_t r = 0; r < rep; ++r) lengths[idx++] = 0;
                } else if (sym == 18u) {
                    const std::size_t rep = br.ReadBits(7) + 11u;
                    if (idx + rep > totalCodes) throw std::runtime_error("DEFLATE long zero run overflow");
                    for (std::size_t r = 0; r < rep; ++r) lengths[idx++] = 0;
                } else {
                    throw std::runtime_error("Invalid code-length symbol");
                }
            }
            litLenTable.Build(lengths.data(), hlit);
            distTable.Build(lengths.data() + hlit, hdist);
        } else {
            throw std::runtime_error("Invalid reserved DEFLATE block type 3");
        }

        for (;;) {
            const std::uint16_t sym = litLenTable.Decode(br);
            if (sym < 256u) {
                if (out.size() >= expectedSize)
                    throw std::runtime_error("DEFLATE literal output exceeds expected size");
                out.push_back(static_cast<char>(sym));
            } else if (sym == 256u) {
                break;
            } else {
                const std::size_t lenIdx = sym - 257u;
                if (lenIdx >= LenBase.size()) throw std::runtime_error("Invalid DEFLATE length symbol");
                const std::size_t length = LenBase[lenIdx] + br.ReadBits(LenExtra[lenIdx]);
                const std::uint16_t distSym = distTable.Decode(br);
                if (distSym >= DistBase.size()) throw std::runtime_error("Invalid DEFLATE distance symbol");
                const std::size_t dist = DistBase[distSym] + br.ReadBits(DistExtra[distSym]);
                if (dist == 0 || dist > out.size())
                    throw std::runtime_error("DEFLATE back-reference distance out of bounds");
                if (out.size() + length > expectedSize)
                    throw std::runtime_error("DEFLATE match output exceeds expected size");
                std::size_t src = out.size() - dist;
                for (std::size_t k = 0; k < length; ++k) {
                    out.push_back(out[src++]);
                }
            }
        }
    }

    if (out.size() != expectedSize)
        throw std::runtime_error("Decompressed XAV world size mismatch");
    const std::uint32_t expectedAdler = ReadBe32(zData + zLen - 4);
    const std::uint32_t actualAdler = ComputeAdler32(reinterpret_cast<const std::uint8_t*>(out.data()), out.size());
    if (actualAdler != expectedAdler)
        throw std::runtime_error("Decompressed XAV world Adler-32 checksum mismatch");
}

inline std::string ReadSharedFile(const fs::path& path, std::size_t maxBytes) {
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not open file for shared read");
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || static_cast<std::uint64_t>(sz.QuadPart) > maxBytes) {
        CloseHandle(h);
        throw std::runtime_error("File size invalid or exceeds limit");
    }
    std::string buf(static_cast<std::size_t>(sz.QuadPart), '\0');
    std::size_t offset = 0;
    while (offset < buf.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(buf.size() - offset, 16u * 1024u * 1024u));
        DWORD got = 0;
        if (!ReadFile(h, buf.data() + offset, chunk, &got, nullptr) || got == 0) {
            CloseHandle(h);
            throw std::runtime_error("Short read on shared file");
        }
        offset += got;
    }
    CloseHandle(h);
    return buf;
}

inline std::string GuidBytesToUpperHex(const std::uint8_t g[16]) {
    const std::uint32_t d1 = ReadLe32(g);
    const std::uint16_t d2 = ReadLe16(g + 4);
    const std::uint16_t d3 = ReadLe16(g + 6);
    char text[33]{};
    std::snprintf(text, sizeof(text),
        "%08X%04X%04X%02X%02X%02X%02X%02X%02X%02X%02X",
        d1, d2, d3, g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
    return text;
}

inline std::string DecodeUtf16Ascii(const std::uint8_t* bytes, std::uint32_t charCount) {
    if (charCount == 0) return {};
    const auto* wide = reinterpret_cast<const wchar_t*>(bytes);
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide, static_cast<int>(charCount), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, static_cast<int>(charCount), out.data(), needed, nullptr, nullptr);
    return out;
}

} // namespace detail

inline bool IsXavWorldBlob(const void* data, std::size_t size) noexcept {
    if (!data || size < XavHeaderSize + 6u) return false;
    const auto* p = static_cast<const std::uint8_t*>(data);
    if (detail::ReadLe32(p) != XavHeaderSize) return false;
    if (detail::ReadLe32(p + 4) != XavVersion) return false;
    const std::uint32_t uncomp = detail::ReadLe32(p + 8);
    if (uncomp < 16u || uncomp > RSSavesWorldStore::MaximumWorldBytes) return false;
    return (p[12] & 0x0Fu) == 8u;
}

inline std::string DecompressXavToSpud(const void* data, std::size_t size) {
    if (!IsXavWorldBlob(data, size))
        throw std::runtime_error("Payload is not a valid Game Pass .xav world blob");
    const auto* p = static_cast<const std::uint8_t*>(data);
    const std::uint32_t uncomp = detail::ReadLe32(p + 8);
    std::string spud;
    detail::InflateZlibStream(p + XavHeaderSize, size - XavHeaderSize, spud, uncomp);
    RSSavesWorldStore::ValidateSpudArchive(spud);
    return spud;
}

inline std::string DecompressXavToSpud(std::string_view bytes) {
    return DecompressXavToSpud(bytes.data(), bytes.size());
}

struct WgsContainerEntry {
    std::string RawName;        // e.g. "ueru90ui42o1fQxav" or "3enss0adbhlrbQjson"
    std::string DecodedSlot;    // e.g. "ueru90ui42o1f" or "3enss0adbhlrb"
    bool IsWorldXav = false;
    bool IsCharacterJson = false;
    bool IsBackup = false;
    std::string FolderHex;      // 32-char uppercase folder GUID
    fs::path BlobPath;          // Newest regular payload blob inside FolderHex
    std::uint64_t FileTime = 0;
};

// Locates %LOCALAPPDATA%\Packages\JagexLimited.Dominion_*\SystemAppData\wgs if installed on this PC.
inline fs::path DefaultXboxWgsRoot() {
    if (!PS::ServerPaths::Runtime().empty()) return {};
    wchar_t local[MAX_PATH]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    const fs::path packages = fs::path(local) / L"Packages";
    std::error_code ec;
    if (!fs::is_directory(packages, ec)) return {};
    const fs::path exact = packages / L"JagexLimited.Dominion_srxstwq7wczqa" / L"SystemAppData" / L"wgs";
    if (fs::is_directory(exact, ec)) return exact;
    for (const auto& entry : fs::directory_iterator(packages, ec)) {
        if (!entry.is_directory(ec)) continue;
        const auto folderName = entry.path().filename().wstring();
        if (folderName.starts_with(L"JagexLimited.Dominion_")) {
            const auto candidate = entry.path() / L"SystemAppData" / L"wgs";
            if (fs::is_directory(candidate, ec)) return candidate;
        }
    }
    return {};
}

// Parses SystemAppData\wgs\<user>_<title>\containers.index strictly read-only.
inline std::vector<WgsContainerEntry> ListWgsContainers(const fs::path& wgsRoot = DefaultXboxWgsRoot()) {
    std::vector<WgsContainerEntry> results;
    std::error_code ec;
    if (wgsRoot.empty() || !fs::is_directory(wgsRoot, ec)) return results;

    for (const auto& userDir : fs::directory_iterator(wgsRoot, ec)) {
        if (!userDir.is_directory(ec) || userDir.path().filename() == L"t") continue;
        const fs::path indexFile = userDir.path() / L"containers.index";
        if (!fs::is_regular_file(indexFile, ec)) continue;

        std::string raw;
        try { raw = detail::ReadSharedFile(indexFile, 8 * 1024 * 1024); }
        catch (...) { continue; }
        if (raw.size() < 28) continue;

        const auto* b = reinterpret_cast<const std::uint8_t*>(raw.data());
        const std::size_t end = raw.size();
        std::size_t pos = 0;
        const auto need = [&](std::size_t bytes) { return pos + bytes <= end; };

        const std::uint32_t version = detail::ReadLe32(b + pos); pos += 4;
        const std::uint32_t count = detail::ReadLe32(b + pos); pos += 4;
        if (version == 0 || version > 32 || count > 4096 || !need(8)) continue;
        pos += 4; // reserved
        const std::uint32_t appLen = detail::ReadLe32(b + pos); pos += 4;
        if (appLen > 512 || !need(std::size_t(appLen) * 2u + 16u)) continue;
        pos += std::size_t(appLen) * 2u;
        pos += 8; // FILETIME
        pos += 4; // flags
        const std::uint32_t scidLen = detail::ReadLe32(b + pos); pos += 4;
        if (scidLen > 256 || !need(std::size_t(scidLen) * 2u + 8u)) continue;
        pos += std::size_t(scidLen) * 2u;
        pos += 8; // quota/unknown

        for (std::uint32_t i = 0; i < count && need(4); ++i) {
            const std::uint32_t n1 = detail::ReadLe32(b + pos); pos += 4;
            if (n1 > 512 || !need(std::size_t(n1) * 2u + 4u)) break;
            const std::string name1 = detail::DecodeUtf16Ascii(b + pos, n1);
            pos += std::size_t(n1) * 2u;

            const std::uint32_t n2 = detail::ReadLe32(b + pos); pos += 4;
            if (n2 > 512 || !need(std::size_t(n2) * 2u + 4u)) break;
            pos += std::size_t(n2) * 2u;

            const std::uint32_t n3 = detail::ReadLe32(b + pos); pos += 4;
            if (n3 > 512 || !need(std::size_t(n3) * 2u + 1u + 4u + 16u + 24u)) break;
            pos += std::size_t(n3) * 2u;

            pos += 1; // container index byte
            pos += 4; // state
            const std::string folderHex = detail::GuidBytesToUpperHex(b + pos);
            pos += 16;
            std::uint64_t ft = 0;
            std::memcpy(&ft, b + pos, sizeof(ft));
            pos += 24; // FILETIME + reserved + totalSize

            if (name1.empty() || name1 == "EnhancedInputUserSettings" || name1.starts_with("JBBM_") || name1.starts_with("SM_"))
                continue;

            WgsContainerEntry entry;
            entry.RawName = name1;
            entry.FolderHex = folderHex;
            entry.FileTime = ft;
            entry.IsBackup = name1.ends_with("Qbak") || name1.ends_with(".bak");
            if (entry.IsBackup) continue;

            if (name1.ends_with("Qxav")) {
                entry.IsWorldXav = true;
                entry.DecodedSlot = RSSavesWorldStore::SanitizeSlot(name1.substr(0, name1.size() - 4));
            } else if (name1.ends_with(".xav") || name1.ends_with(".sav")) {
                entry.IsWorldXav = true;
                entry.DecodedSlot = RSSavesWorldStore::SanitizeSlot(name1.substr(0, name1.size() - 4));
            } else if (name1.ends_with("Qjson")) {
                entry.IsCharacterJson = true;
                entry.DecodedSlot = name1.substr(0, name1.size() - 5);
            } else if (name1.ends_with(".json")) {
                entry.IsCharacterJson = true;
                entry.DecodedSlot = name1.substr(0, name1.size() - 5);
            } else {
                continue;
            }

            const fs::path cdir = userDir.path() / RSSavesWorldStore::Utf8ToWide(folderHex);
            if (!fs::is_directory(cdir, ec)) continue;

            fs::path bestBlob;
            fs::file_time_type bestTime{};
            bool hasBest = false;
            for (const auto& f : fs::directory_iterator(cdir, ec)) {
                if (!f.is_regular_file(ec)) continue;
                const auto fn = f.path().filename().wstring();
                if (fn.starts_with(L"container.") || f.path().has_extension()) continue;
                if (f.file_size(ec) == 0) continue;
                const auto t = f.last_write_time(ec);
                if (!hasBest || t > bestTime) {
                    bestTime = t;
                    bestBlob = f.path();
                    hasBest = true;
                }
            }
            if (!bestBlob.empty()) {
                entry.BlobPath = std::move(bestBlob);
                results.push_back(std::move(entry));
            }
        }
    }
    return results;
}

inline std::string ReadWgsBlobShared(const fs::path& blobPath, std::size_t maxBytes = RSSavesWorldStore::MaximumWorldBytes) {
    return detail::ReadSharedFile(blobPath, maxBytes);
}

inline bool HasWgsWorldContainer(const std::string& slot, const fs::path& wgsRoot = DefaultXboxWgsRoot()) {
    if (slot.empty()) return false;
    const auto wanted = RSSavesWorldStore::SanitizeSlot(slot);
    for (const auto& c : ListWgsContainers(wgsRoot)) {
        if (c.IsWorldXav && c.DecodedSlot == wanted) return true;
    }
    return false;
}

// Safely deletes matching local Game Pass WGS container(s) by blob path or decoded slot name.
// Atomically updates containers.index (decrementing count and removing matching records verbatim),
// saves a safety backup under RSSaves/vault-backups/deleted-wgs/, and removes the <FolderHex> dir(s).
// Caller MUST ensure Dragonwilds is closed before calling.
inline std::size_t DeleteWgsContainerByBlobOrSlot(
    const fs::path& targetBlobPath,
    const std::string& slotMatch,
    bool isWorld,
    std::string* statusOut = nullptr,
    const fs::path& wgsRoot = DefaultXboxWgsRoot())
{
    std::error_code ec;
    if (wgsRoot.empty() || !fs::is_directory(wgsRoot, ec)) {
        if (statusOut) *statusOut = "Xbox WGS directory not found.";
        return 0;
    }

    const std::string targetFolderHex = (!targetBlobPath.empty() && targetBlobPath.has_parent_path())
        ? targetBlobPath.parent_path().filename().string() : std::string{};
    const std::string cleanSlot = isWorld ? RSSavesWorldStore::SanitizeSlot(slotMatch) : slotMatch;

    auto upperAscii = [](std::string s) {
        for (auto& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return s;
    };
    const std::string targetFolderHexUpper = upperAscii(targetFolderHex);

    auto matchesName = [&](const std::string& name1) -> bool {
        if (cleanSlot.empty()) return false;
        std::string stem = name1;
        if (stem.ends_with("Qbak") || stem.ends_with(".bak")) stem = stem.substr(0, stem.size() - 4);
        if (isWorld) {
            if (stem.ends_with("Qxav") || stem.ends_with(".xav") || stem.ends_with(".sav")) {
                return RSSavesWorldStore::SanitizeSlot(stem.substr(0, stem.size() - 4)) == cleanSlot;
            }
        } else {
            if (stem.ends_with("Qjson") || stem.ends_with(".json")) {
                return stem.substr(0, stem.size() - 5) == cleanSlot;
            }
        }
        return false;
    };

    const auto stamp = std::to_string(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
    fs::path backupBase;
    try {
        const auto rsRoot = RSSavesRoot::Root(true);
        if (!rsRoot.empty()) {
            backupBase = rsRoot / L"vault-backups" / L"deleted-wgs" / RSSavesWorldStore::Utf8ToWide(stamp);
        }
    } catch (...) {}

    std::size_t removedContainers = 0;
    for (const auto& userDir : fs::directory_iterator(wgsRoot, ec)) {
        if (!userDir.is_directory(ec) || userDir.path().filename() == L"t") continue;
        const fs::path indexFile = userDir.path() / L"containers.index";
        if (!fs::is_regular_file(indexFile, ec)) continue;

        std::string raw;
        try { raw = detail::ReadSharedFile(indexFile, 8 * 1024 * 1024); }
        catch (...) { continue; }
        if (raw.size() < 28) continue;

        const auto* b = reinterpret_cast<const std::uint8_t*>(raw.data());
        const std::size_t end = raw.size();
        std::size_t pos = 0;
        const auto need = [&](std::size_t bytes) { return pos + bytes <= end; };

        const std::uint32_t version = detail::ReadLe32(b + pos); pos += 4;
        const std::uint32_t count = detail::ReadLe32(b + pos); pos += 4;
        if (version == 0 || version > 32 || count > 4096 || !need(8)) continue;
        pos += 4; // reserved
        const std::uint32_t appLen = detail::ReadLe32(b + pos); pos += 4;
        if (appLen > 512 || !need(std::size_t(appLen) * 2u + 16u)) continue;
        pos += std::size_t(appLen) * 2u + 8u + 4u;
        const std::uint32_t scidLen = detail::ReadLe32(b + pos); pos += 4;
        if (scidLen > 256 || !need(std::size_t(scidLen) * 2u + 8u)) continue;
        pos += std::size_t(scidLen) * 2u + 8u;
        const std::size_t headerEnd = pos;

        struct RecSpan { std::size_t Start = 0, End = 0; std::string FolderHex; bool Remove = false; };
        std::vector<RecSpan> spans;
        spans.reserve(count);
        bool parseOk = true;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (!need(4)) { parseOk = false; break; }
            const std::size_t recStart = pos;
            const std::uint32_t n1 = detail::ReadLe32(b + pos); pos += 4;
            if (n1 > 512 || !need(std::size_t(n1) * 2u + 4u)) { parseOk = false; break; }
            const std::string name1 = detail::DecodeUtf16Ascii(b + pos, n1);
            pos += std::size_t(n1) * 2u;
            const std::uint32_t n2 = detail::ReadLe32(b + pos); pos += 4;
            if (n2 > 512 || !need(std::size_t(n2) * 2u + 4u)) { parseOk = false; break; }
            pos += std::size_t(n2) * 2u;
            const std::uint32_t n3 = detail::ReadLe32(b + pos); pos += 4;
            if (n3 > 512 || !need(std::size_t(n3) * 2u + 1u + 4u + 16u + 24u)) { parseOk = false; break; }
            pos += std::size_t(n3) * 2u + 1u + 4u;
            const std::string folderHex = detail::GuidBytesToUpperHex(b + pos);
            pos += 16u + 24u;

            const bool match = (!targetFolderHexUpper.empty() && upperAscii(folderHex) == targetFolderHexUpper)
                || matchesName(name1);
            spans.push_back(RecSpan{recStart, pos, folderHex, match});
        }
        if (!parseOk) continue;

        std::uint32_t removeHere = 0;
        for (const auto& s : spans) if (s.Remove) ++removeHere;
        if (removeHere == 0) continue;

        // Backup original containers.index + matched container folders
        if (!backupBase.empty()) {
            fs::create_directories(backupBase, ec);
            fs::copy_file(indexFile, backupBase / L"containers.index", fs::copy_options::overwrite_existing, ec);
            for (const auto& s : spans) {
                if (!s.Remove) continue;
                const fs::path cdir = userDir.path() / RSSavesWorldStore::Utf8ToWide(s.FolderHex);
                if (fs::is_directory(cdir, ec)) {
                    fs::copy(cdir, backupBase / RSSavesWorldStore::Utf8ToWide(s.FolderHex),
                        fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
                }
            }
        }

        // Rebuild containers.index with updated count
        std::string rebuilt;
        rebuilt.reserve(raw.size());
        rebuilt.append(raw.data(), headerEnd);
        const std::uint32_t newCount = count - removeHere;
        rebuilt[4] = static_cast<char>(newCount & 0xFFu);
        rebuilt[5] = static_cast<char>((newCount >> 8) & 0xFFu);
        rebuilt[6] = static_cast<char>((newCount >> 16) & 0xFFu);
        rebuilt[7] = static_cast<char>((newCount >> 24) & 0xFFu);
        for (const auto& s : spans) {
            if (!s.Remove) rebuilt.append(raw.data() + s.Start, s.End - s.Start);
        }
        if (pos < end) rebuilt.append(raw.data() + pos, end - pos);

        const fs::path tmpIndex = userDir.path() / L"containers.index.rstmp";
        {
            std::ofstream out(tmpIndex, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                if (statusOut) *statusOut = "Could not open temporary containers.index for writing.";
                return removedContainers;
            }
            out.write(rebuilt.data(), static_cast<std::streamsize>(rebuilt.size()));
            out.flush();
            if (!out.good()) {
                if (statusOut) *statusOut = "Failed writing updated containers.index.";
                return removedContainers;
            }
        }
        if (!MoveFileExW(tmpIndex.c_str(), indexFile.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            fs::remove(tmpIndex, ec);
            if (statusOut) *statusOut = "Could not replace containers.index (is Gaming Services or Dragonwilds locking it?).";
            return removedContainers;
        }

        for (const auto& s : spans) {
            if (!s.Remove) continue;
            const fs::path cdir = userDir.path() / RSSavesWorldStore::Utf8ToWide(s.FolderHex);
            if (fs::is_directory(cdir, ec)) {
                fs::remove_all(cdir, ec);
            }
            ++removedContainers;
        }
    }

    // Fallback: handle unindexed WGS blob discovered by depth-2 walk
    if (removedContainers == 0 && !targetBlobPath.empty() && fs::is_regular_file(targetBlobPath, ec)) {
        const auto normRoot = wgsRoot.lexically_normal().wstring();
        const auto normTarget = targetBlobPath.lexically_normal().wstring();
        if (normTarget.size() > normRoot.size() && _wcsnicmp(normTarget.c_str(), normRoot.c_str(), normRoot.size()) == 0) {
            if (!backupBase.empty()) {
                fs::create_directories(backupBase, ec);
                fs::copy_file(targetBlobPath, backupBase / targetBlobPath.filename(), fs::copy_options::overwrite_existing, ec);
            }
            if (fs::remove(targetBlobPath, ec) && !ec) ++removedContainers;
        }
    }

    if (statusOut) {
        *statusOut = removedContainers > 0
            ? ("Deleted " + std::to_string(removedContainers) + " local Game Pass WGS container(s).")
            : "No matching Game Pass WGS container found.";
    }
    return removedContainers;
}

} // namespace PS::GamePassXavCodec
