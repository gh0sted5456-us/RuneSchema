#pragma once
#include <string>
#include <string_view>

namespace saves::native {
// The native writer always owns the current character fields. Only the namespace is carried.
std::string CarryGamePassSection(const char* database, std::string_view document, const char* modDatabase = nullptr,
                                 bool companion = false);
void RememberGamePassSection(const char* database, std::string_view document, const char* modDatabase = nullptr);
}
