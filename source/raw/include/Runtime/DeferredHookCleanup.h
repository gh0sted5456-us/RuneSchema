#pragma once
// Deferred Hook::UnregisterCallback helper to work around UE4SS v4's RemoveSelf()
// not setting DetourInstance::bDirty (which leaves RemoveSelf'd callbacks uncollected
// by FCallbackGarbageCollector).
//
// Usage inside an EngineTick callback:
//   PS::DeferredHookCleanup::Scope guard;
//   ...
//   // When retiring: clear the owner's handle and pass the old ID to Retire(oldId).
//   // Do NOT call iteration.RemoveSelf() first, so UnregisterCallback() observes
//   // Invalidate() == true and marks DetourInstance::bDirty = true for GC.
//
// Drain() runs on the game thread from ProcessEventDispatch (outside EngineTick)
// whenever HasPending is true (1 relaxed atomic load when idle).
#include "Unreal/Hooks.hpp"
#include "Unreal/UnrealInitializer.hpp"
#include <atomic>
#include <mutex>
#include <vector>

namespace PS::DeferredHookCleanup {
namespace Detail {
inline std::mutex Mutex;
inline std::vector<RC::Unreal::Hook::GlobalCallbackId> Pending;
inline std::atomic<bool> HasPending{false};
inline thread_local int ActiveDepth = 0;
}

struct Scope {
    Scope() noexcept { ++Detail::ActiveDepth; }
    ~Scope() noexcept { --Detail::ActiveDepth; }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};

inline void Retire(RC::Unreal::Hook::GlobalCallbackId id) noexcept {
    if (id == RC::Unreal::Hook::ERROR_ID) return;
    try {
        std::lock_guard lock(Detail::Mutex);
        Detail::Pending.push_back(id);
        Detail::HasPending.store(true, std::memory_order_release);
    } catch (...) {}
}

inline void Drain() noexcept {
    if (!Detail::HasPending.load(std::memory_order_acquire)) return;
    if (Detail::ActiveDepth > 0 || !RC::Unreal::IsInGameThreadRaw()) return;
    std::vector<RC::Unreal::Hook::GlobalCallbackId> batch;
    {
        std::lock_guard lock(Detail::Mutex);
        if (Detail::Pending.empty()) {
            Detail::HasPending.store(false, std::memory_order_release);
            return;
        }
        batch.swap(Detail::Pending);
        Detail::HasPending.store(false, std::memory_order_release);
    }
    for (const auto id : batch) {
        if (id != RC::Unreal::Hook::ERROR_ID) {
            try { RC::Unreal::Hook::UnregisterCallback(id); } catch (...) {}
        }
    }
}

inline void Shutdown() noexcept {
    std::lock_guard lock(Detail::Mutex);
    Detail::Pending.clear();
    Detail::HasPending.store(false, std::memory_order_release);
}
}
