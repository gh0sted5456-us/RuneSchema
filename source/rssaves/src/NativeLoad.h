#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
namespace saves::native {
struct NativeLoad {
    std::string document;
    bool replaced = false;
    bool recovered = false;
    std::string character;
    std::int64_t generation = -1;
};
// The provider's full character document and J4SSaves' complete local copy share one GUID.
// Does not write a native slot or make a native save receipt.
NativeLoad LoadPrimary(const char* journal, const char* sections, std::string_view document,
                       bool providerSucceeded, bool companion = false, std::string_view onlyCharacter = {});
// Only the engine adapter records a document actually supplied at a native load boundary.
void RememberPrimaryLoad(std::string_view character, std::int64_t generation);
std::optional<std::int64_t> PrimaryLoadGeneration(std::string_view character);
void ClearPrimaryLoads();
}
