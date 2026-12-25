#pragma once

#include <cstddef>
#include <string>

namespace RC::Unreal {
class FString;
class UObject;
class UFunction;
}

namespace PS {
namespace SaveCleanup { struct LoadFrame; }
class PersistencePruner {
public:
    void PrepareForStartup() noexcept;
    static void RestoreCharacterLoad(const void* context, const void* function, const void* parameters) noexcept;
    bool PruneBeforeCharacterLoad(RC::Unreal::UObject* context,
        RC::Unreal::UFunction* function, void* parameters);

private:
    std::size_t PruneCharacterJson(RC::Unreal::FString& characterJson, SaveCleanup::LoadFrame frame, bool* prepared);
    bool m_cleanupDeferredReported = false;
};
}
