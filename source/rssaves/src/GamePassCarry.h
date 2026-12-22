#pragma once
#include <string>
#include "NativeCommit.h"
#include <string_view>

namespace saves::native {
// The native writer always owns the current character fields. Only the namespace is carried.
NativeCommit StageGamePassSection(const char* database, std::string_view document, const char* modDatabase = nullptr,
                                 bool companion = false);
void RememberGamePassSection(const char* database, std::string_view document, const char* modDatabase = nullptr);
}
