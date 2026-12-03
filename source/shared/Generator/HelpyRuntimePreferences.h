#pragma once
#include <atomic>
#include <cstdint>

namespace PS::HelpyRuntimePreferences {
inline std::atomic<bool> CacheFirst{true},PassiveRefresh{true},AutoPurgeStaleCache{true};
// One card per base item in cached item pages (dye/trim variants counted on it). Item Bay setting "Show dye and trim variants" turns it off.
inline std::atomic<bool> CollapseVariants{true};
inline std::atomic<int> IconCacheLimitMB{200};
inline std::atomic<std::uint64_t> IconCacheEpoch{0};
}
