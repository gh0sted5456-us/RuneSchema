#pragma once
#include <filesystem>

namespace PS::HostServices {
    std::filesystem::path WorkingDirectory();
    std::filesystem::path ModDirectory();
    // Helpy-owned writable state. Game save/loader paths remain host-owned.
    std::filesystem::path StateDirectory();
    std::filesystem::path ProfileDirectory();
    std::filesystem::path SavedDirectory();
    std::filesystem::path CacheDirectory();
    std::filesystem::path ExportsDirectory();
    std::filesystem::path JobsDirectory();
    std::filesystem::path RuntimeDirectory();
}
