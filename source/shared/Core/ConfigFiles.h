#pragma once
#include <filesystem>
#include <string>
#include <string_view>

namespace PS::ConfigFiles {
    std::string Read(const std::filesystem::path& path);
    std::string Read(const std::filesystem::path& path, size_t maximumBytes);
    // Line-oriented lists such as UE4SS mods.txt: blank and whitespace-only lines are
    // dropped while streaming, so a file bloated by an external writer still reads.
    // maximumBytes bounds the retained text; the raw file is bounded separately.
    std::string ReadLineList(const std::filesystem::path& path, size_t maximumBytes);
    std::filesystem::path Backup(const std::filesystem::path& path);
    void Write(const std::filesystem::path& path, std::string_view contents);
}
