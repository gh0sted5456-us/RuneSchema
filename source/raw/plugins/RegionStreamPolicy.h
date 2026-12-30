#pragma once
#include "MapAreas.h"
#include "DedicatedAdmission.h"
#include "Core/CustomZoneEntry.h"
#include <algorithm>
#include <span>
#include <cmath>
#include <optional>

namespace RuneSchema::RegionBridge::Streaming {
// Unreal centimetres. A broad apron starts a normal-priority load on approach.
// Bounds are intentionally 2D so aircraft and high travel anchors also count.
inline constexpr double Approach = 30000.0;

// UE 5.6 FTimerManager::Tick passes an inline storage pointer into Timers[idx] when executing
// TFunction timers (such as USpudSubsystem::PostLoadStreamLevel's 0.01s restore lambda). If
// restored actors register enough timers in a single tick to reallocate Timers (TSparseArray),
// the lambda's saved inline capture pointer becomes dangling (0xC0000005 at 0x3F8). Because
// FTimerManager::Timers never shrinks until world teardown, allocating and immediately clearing
// simultaneous timers outside TFunction execution reserves >= TimerPoolHeadroom free-list slots.
inline constexpr size_t TimerPoolHeadroom = 2048;
inline constexpr float TimerPoolPrewarmDelaySeconds = 0.0001f;

inline size_t TimerPoolObjectCount(size_t targetSlots, size_t functionsPerObject) noexcept {
    if (targetSlots == 0 || functionsPerObject == 0) return 0;
    return 1 + (targetSlots - 1) / functionsPerObject;
}
struct Window {
    double x, y, halfX, halfY;
    bool Near(double px, double py) const noexcept {
        return std::abs(px-x) <= halfX && std::abs(py-y) <= halfY;
    }
    bool operator==(const Window&) const = default;
};

inline std::optional<Window> DistantWindow(const PS::MapAreas::Area& a,
                                           std::span<const PS::MapAreas::Area> areas={}) {
    if (!a.Mainland || (a.Mainland->Level.empty() && a.Mainland->Levels.empty())) return {};
    const auto width=a.Max.X-a.Min.X, height=a.Max.Y-a.Min.Y;
    if (!(width>0 && height>0 && width<=500000 && height<=500000 && a.MinZ>=-200000 && a.MaxZ<=200000)) return {};
    // Preserve mainland edits and mixed packages. Only a wholly detached footprint qualifies.
    if (!(a.Max.X+Approach < -450000 || a.Min.X-Approach > 408000 ||
          a.Max.Y+Approach < -250000 || a.Min.Y-Approach > 301450)) return {};
    Window w{a.Min.X+width/2, a.Min.Y+height/2, width/2+Approach, height/2+Approach};
    const auto& att=*a.Mainland;
    if (!att.Level.empty() && !w.Near(att.Origin[0],att.Origin[1])) return {};
    for (const auto& level:att.Levels)
        if (!w.Near(level.Origin[0],level.Origin[1])) return {};
    // One approach trigger per cooked attachment, including visits to its
    // satellite islands. Avoid treating blank atlas margins as terrain.
    if (att.Layer && !a.Group.empty()) {
        auto lo=a.Min,hi=a.Max;
        for (const auto& member:areas) {
            if (!PS::CustomEntry::SharesFloor(a,member,areas)) continue;
            lo.X=std::min(lo.X,member.Min.X);
            lo.Y=std::min(lo.Y,member.Min.Y);
            hi.X=std::max(hi.X,member.Max.X);
            hi.Y=std::max(hi.Y,member.Max.Y);
            if (member.MinZ < -200000 || member.MaxZ > 200000) return {};
        }
        if (!(hi.X+Approach < -450000 || lo.X-Approach > 408000 ||
              hi.Y+Approach < -250000 || lo.Y-Approach > 301450)) return {};
        w={(lo.X+hi.X)/2,(lo.Y+hi.Y)/2,(hi.X-lo.X)/2+Approach,(hi.Y-lo.Y)/2+Approach};
    }
    return w;
}

// Helpy's travel anchor belongs to the authority. A replicated relocation
// can skip every client overlap. Only solo play has both local signals.
inline bool WaitForVisit(const Window& w, bool standalone, bool requested,
                         double playerX, double playerY) noexcept {
    return standalone && !requested && std::isfinite(playerX) && std::isfinite(playerY)
        && !w.Near(playerX,playerY);
}

// Only registered terrain has a streaming handle. Reuse the same layer,
// group and owner boundaries as character recovery for satellite landings.
struct LandingPlan {
    std::vector<AdmissionGate::Site> sites;
    std::string error;
};
inline LandingPlan PlanLandings(std::span<const PS::MapAreas::Area> areas, std::string_view world) {
    LandingPlan plan;
    for (const auto& area:areas) {
        if (!area.LandingLocation || !PS::MapAreas::SameWorld(area.World,world)) continue;
        const auto* root=PS::CustomEntry::HasTerrain(area) ? &area : nullptr;
        if (!root && !area.Group.empty()) {
            for (const auto& candidate:areas) {
                if (!PS::CustomEntry::SharedMember(candidate,area)) continue;
                if (root) return {{}, "ambiguous terrain for "+area.Key()};
                root=&candidate;
            }
        }
        if (!root) continue;
        const auto& at=*area.LandingLocation;
        if (!AdmissionGate::Valid(at) || !area.Contains({at[0],at[1]}) ||
            at[2]<area.MinZ || at[2]>area.MaxZ)
            return {{}, "invalid landing for "+area.Key()};
        AdmissionGate::Site site{area.Key(),at,{}};
        auto add=[&](const auto& level){
            auto pkg=PS::MapAreas::NormalizeMainlandLevelPackage(level);
            if (!PS::MapAreas::OwnedMainlandPackage(pkg,area.Owner)) return false;
            for (auto& c:pkg) if (c>='A' && c<='Z') c=static_cast<char>(c-'A'+'a');
            site.packages.push_back(std::move(pkg));
            return true;
        };
        const auto& att=*root->Mainland;
        if ((!att.Level.empty() && !add(att.Level)) ||
            !std::all_of(att.Levels.begin(),att.Levels.end(),[&](const auto& e){return add(e.Level);}))
            return {{}, "invalid terrain package for "+area.Key()};
        std::sort(site.packages.begin(),site.packages.end());
        site.packages.erase(std::unique(site.packages.begin(),site.packages.end()),site.packages.end());
        plan.sites.push_back(std::move(site));
    }
    std::sort(plan.sites.begin(),plan.sites.end(),[](const auto& a,const auto& b){return a.key<b.key;});
    for (size_t i=1;i<plan.sites.size();++i)
        if (plan.sites[i-1].key==plan.sites[i].key) return {{}, "duplicate landing "+plan.sites[i].key};
    return plan;
}

// Only actual failures get follow-up passes. Waiting for possession never
// accrues a retry budget, and a successful sync schedules no further work.
struct Retry {
    unsigned failures = 0;
    float Next(bool complete) noexcept {
        if (complete) { failures=0; return 0; }
        if (failures>=3) return 0;
        return static_cast<float>(1u << failures++);
    }
};
} // namespace RuneSchema::RegionBridge::Streaming
