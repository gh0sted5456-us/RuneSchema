#include "Core/MountDefinitions.h"
#include "Core/MountUnlock.h"
#include "Core/SaveCleanup.h"
#include "../../shared/SaveCleanupAttribution.h"
#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#undef assert
#define assert(expr) do { if (!(expr)) throw std::runtime_error("Assertion failed at line " + std::to_string(__LINE__) + ": " #expr); } while (false)

using namespace PS::MountDefinitions;
using nlohmann::json;

namespace {
template <class F>
void Rejects(F fn, const char* label) {
    try {
        fn();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(std::string("Expected rejection: ") + label);
}

std::string ReadFileText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    assert(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

struct Quat4 {
    double X = 0.0, Y = 0.0, Z = 0.0, W = 1.0;
};

Quat4 EulerToQuat(double pitchDeg, double yawDeg, double rollDeg) {
    constexpr double kDegToHalfRad = 3.14159265358979323846 / 360.0;
    const double p = std::fmod(pitchDeg, 360.0) * kDegToHalfRad;
    const double y = std::fmod(yawDeg, 360.0) * kDegToHalfRad;
    const double r = std::fmod(rollDeg, 360.0) * kDegToHalfRad;
    const double sp = std::sin(p), cp = std::cos(p);
    const double sy = std::sin(y), cy = std::cos(y);
    const double sr = std::sin(r), cr = std::cos(r);
    return Quat4{
        cr * sp * sy - sr * cp * cy,
        -cr * sp * cy - sr * cp * sy,
        cr * cp * sy - sr * sp * cy,
        cr * cp * cy + sr * sp * sy
    };
}

Quat4 MulQuat(const Quat4& a, const Quat4& b) {
    return Quat4{
        a.W * b.X + a.X * b.W + a.Y * b.Z - a.Z * b.Y,
        a.W * b.Y - a.X * b.Z + a.Y * b.W + a.Z * b.X,
        a.W * b.Z + a.X * b.Y - a.Y * b.X + a.Z * b.W,
        a.W * b.W - a.X * b.X - a.Y * b.Y - a.Z * b.Z
    };
}

std::array<double, 3> RotateVecByQuat(const Quat4& q, std::array<double, 3> v) {
    // v' = q * v * q^-1
    const double tx = 2.0 * (q.Y * v[2] - q.Z * v[1]);
    const double ty = 2.0 * (q.Z * v[0] - q.X * v[2]);
    const double tz = 2.0 * (q.X * v[1] - q.Y * v[0]);
    return {
        v[0] + q.W * tx + (q.Y * tz - q.Z * ty),
        v[1] + q.W * ty + (q.Z * tx - q.X * tz),
        v[2] + q.W * tz + (q.X * ty - q.Y * tx)
    };
}
} // namespace

int main() {
    try {
        ClearAllRegistries();
        PS::RegistryEnrollment::Reset();

        // 1. Full mounts document covering NewMounts, Mounts, Categories, PlayerComponents, UnlockerItem, and tags
        const json doc = {
            {"$schema", "../../docs/schemas/mounts.schema.json"},
            {"NewMounts", {
                {"ShadowTerrorbird", {
                    {"Name", "Shadow Terrorbird"},
                    {"Description", "Nocturnal terrorbird of the Umbral Sands."},
                    {"Template", "terrorbird"},
                    {"Icon", "/MyMod/UI/T_Mount_ShadowBird.T_Mount_ShadowBird"},
                    {"MountType", "Mount.Type.ShadowBird"},
                    {"CategoryHeader", "Shadow Bird"},
                    {"LockedIcon", "/MyMod/UI/T_Mount_ShadowBird_Locked.T_Mount_ShadowBird_Locked"},
                    {"MountedTag", "State.Mounted.ShadowBird"},
                    {"MountedTags", json::array({"State.Mounted.Custom", "State.Mounted.Fast"})},
                    {"CarryWeight", 45.0},
                    {"MaterialOverrides", json::array({"/MyMod/Materials/MI_ShadowBird_0.MI_ShadowBird_0", nullptr, ""})},
                    {"Camera", {
                        {"ArmLength", 650.0},
                        {"SocketOffset", json::array({0.0, 25.0, 80.0})},
                        {"TransitionSpeed", 4.0}
                    }},
                    {"JumpZVelocity", 950.0},
                    {"RotationRate", 360.0},
                    {"CanWalkOnWater", true},
                    {"AppliedEffects", json::array({"/MyMod/GE/GE_MountSpeed.GE_MountSpeed_C"})},
                    {"UnlockerItem", {
                        {"Name", "Shadow Terrorbird Whistle"},
                        {"Description", "Unlocks the Shadow Terrorbird."}
                    }},
                    {"UnlockOnSkill", {
                        {"Skill", "/Game/Gameplay/Character/Player/Skills/SKILL_Runecrafting.SKILL_Runecrafting"},
                        {"Level", 20}
                    }}
                }},
                {"SkyCarpet", {
                    {"Name", "Sky Carpet"},
                    {"Template", "MagicCarpet"},
                    {"SkeletalMesh", "/MyMod/Mounts/SK_Carpet.SK_Carpet"},
                    {"AnimBP", "/MyMod/Mounts/ABP_Carpet.ABP_Carpet_C"},
                    {"AttachSocketName", "Root"},
                    {"AttachImmediately", true},
                    {"FXData", "Silent"},
                    {"UnlockByDefault", true}
                }}
            }},
            {"Mounts", {
                {"/ExampleMounts/DA_Mount_EmeraldDrake.DA_Mount_EmeraldDrake", {
                    {"MountType", "Mount.Type.EmeraldDrake"},
                    {"CategoryHeader", "Emerald Drake"},
                    {"LockedIcon", "/ExampleMounts/T_Mount_EmeraldDrake_Locked.T_Mount_EmeraldDrake_Locked"},
                    {"UnlockOnQuest", "Quest_SkyDrake_Trial"}
                }},
                {"/ExampleMounts/DA_Mount_AzureDrake.DA_Mount_AzureDrake", {
                    {"UnlockerItem", "/ExampleMounts/Items/ITEM_MountUnlock_AzureDrake.ITEM_MountUnlock_AzureDrake"},
                    {"RuntimeComponents", json::array({
                        "/ExampleMountRuntime/BP_ExampleMountRuntime.BP_ExampleMountRuntime_C"
                    })}
                }}
            }},
            {"Categories", {
                {"Mount.Type.ShadowBird", {
                    {"HeaderText", "Shadow Terrorbird"},
                    {"DefaultMount", "ShadowTerrorbird"},
                    {"LockedIcon", "/MyMod/UI/T_Mount_ShadowBird_Locked.T_Mount_ShadowBird_Locked"}
                }}
            }},
            {"PlayerComponents", json::array({
                {{"Class", "/ExampleMountRuntime/BP_ExampleMountRuntime.BP_ExampleMountRuntime_C"}, {"Client", true}, {"Server", true}},
                {{"Class", "/ExampleMountRuntime/BP_ExampleFlightFX.BP_ExampleFlightFX_C"}, {"Client", true}, {"Server", false}}
            })},
            {"GameplayTags", json::array({"Mount.Custom.ExtraTag"})}
        };

        const auto parsed = ParseDocument(doc, "MyMod", "mounts/10-mounts.jsonc");
        assert(parsed.NewMounts.size() == 2);
        const auto& shadow = parsed.NewMounts[0].Id == "ShadowTerrorbird" ? parsed.NewMounts[0] : parsed.NewMounts[1];
        const auto& carpet = parsed.NewMounts[0].Id == "SkyCarpet" ? parsed.NewMounts[0] : parsed.NewMounts[1];

        assert(shadow.Path == "/Game/RuneSchema/MyMod/Mounts/DA_Mount_ShadowTerrorbird.DA_Mount_ShadowTerrorbird");
        assert(shadow.PrimaryAssetId == "MountDataAsset:DA_Mount_ShadowTerrorbird");
        assert(IsNewMountPath(shadow.Path));
        assert(shadow.Template == DefaultTerrorbirdTemplate);
        assert(shadow.Config.MaterialOverrides && shadow.Config.MaterialOverrides->size() == 3);
        assert((*shadow.Config.MaterialOverrides)[1].empty() && (*shadow.Config.MaterialOverrides)[2].empty());
        assert(shadow.Config.Camera && shadow.Config.Camera->ArmLength && *shadow.Config.Camera->ArmLength == 650.0);
        assert(shadow.Config.UnlockerItem && shadow.Config.UnlockerItem->BuildGenerated);
        assert(shadow.Config.UnlockerItem->PersistenceID.size() == 22);
        assert(shadow.Config.UnlockerItem->GeneratedPath == "/Game/RuneSchema/MyMod/Mounts/ITEM_MountUnlock_ShadowTerrorbird.ITEM_MountUnlock_ShadowTerrorbird");
        assert(shadow.Config.UnlockOnSkill && shadow.Config.UnlockOnSkill->Level == 20);

        // Cooked appearance/mesh overrides and SilentFX
        assert(carpet.Template == DefaultMagicCarpetTemplate);
        assert(carpet.Config.SkeletalMesh && *carpet.Config.SkeletalMesh == "/MyMod/Mounts/SK_Carpet.SK_Carpet");
        assert(carpet.Config.AnimBP && *carpet.Config.AnimBP == "/MyMod/Mounts/ABP_Carpet.ABP_Carpet_C");
        assert(carpet.Config.AttachSocketName && *carpet.Config.AttachSocketName == "Root");
        assert(carpet.Config.AttachImmediately && *carpet.Config.AttachImmediately);
        assert(carpet.Config.SilentFX);
        assert(carpet.Config.UnlockByDefault);

        assert(parsed.CookedMounts.size() == 2);
        assert(parsed.Categories.size() == 2);
        bool foundOverriddenShadowCat = false;
        for (const auto& cat : parsed.Categories) {
            if (cat.Tag == "Mount.Type.ShadowBird") {
                assert(cat.HeaderText == "Shadow Terrorbird");
                assert(cat.DefaultMount == shadow.Path);
                foundOverriddenShadowCat = true;
            }
        }
        assert(foundOverriddenShadowCat);

        // Registries deduplicate PlayerComponents and reject duplicate NewMounts & CookedMounts (including PrimaryAssetId collisions)
        NewMountRegistry::Get().Add(parsed.NewMounts);
        CookedMountRegistry::Get().Add(parsed.CookedMounts);
        MountCategoryRegistry::Get().Add(parsed.Categories);
        MountPlayerComponentRegistry::Get().Add(parsed.PlayerComponents);
        assert(MountPlayerComponentRegistry::Get().Snapshot().size() == 2);
        Rejects([&] { NewMountRegistry::Get().Add(parsed.NewMounts); }, "duplicate NewMount path");
        Rejects([&] { CookedMountRegistry::Get().Add(parsed.CookedMounts); }, "duplicate CookedMount path");

        // Declare applies a file all-or-nothing: a fresh NewMount and category in the same file as a duplicate
        // CookedMount are not registered either.
        {
            ParsedMountDocument atomic;
            auto fresh = parsed.NewMounts.front();
            fresh.Path = "/Game/Mods/MyMod/Mounts/DA_Mount_AtomicFresh.DA_Mount_AtomicFresh";
            fresh.PrimaryAssetId = "MountDataAsset:DA_Mount_AtomicFresh";
            if (fresh.Config.UnlockerItem) {
                fresh.Config.UnlockerItem->PersistenceID = "atomic-fresh-unlocker";
                fresh.Config.UnlockerItem->InternalName = "ITEM_MountUnlock_AtomicFresh";
            }
            atomic.NewMounts = {fresh};
            atomic.CookedMounts = {parsed.CookedMounts.front()}; // already declared above
            MountCategorySpec freshCategory = parsed.Categories.front();
            freshCategory.Tag = "Mount.Type.AtomicFresh";
            atomic.Categories = {freshCategory};
            const auto newBefore = NewMountRegistry::Get().Snapshot().size();
            const auto categoriesBefore = MountCategoryRegistry::Get().Snapshot().size();
            Rejects([&] { Declare(atomic); }, "file with a duplicate CookedMount");
            assert(NewMountRegistry::Get().Snapshot().size() == newBefore);
            assert(MountCategoryRegistry::Get().Snapshot().size() == categoriesBefore);
            atomic.CookedMounts.clear();
            Declare(atomic); // the same file without the duplicate is accepted whole
            assert(NewMountRegistry::Get().Snapshot().size() == newBefore + 1);
            assert(MountCategoryRegistry::Get().Snapshot().size() == categoriesBefore + 1);
            Rejects([&] { Declare(atomic); }, "the same file declared twice");
        }

        // Cross-file DefaultMount resolution for a NewMounts key declared in an earlier file of the same mod
        const auto crossFileCat = ParseDocument(json{
            {"Categories", {{"Mount.Type.CrossFile", {{"HeaderText", "Cross File"}, {"DefaultMount", "ShadowTerrorbird"}}}}}
        }, "MyMod", "mounts/20-categories.jsonc");
        assert(crossFileCat.Categories.size() == 1 && crossFileCat.Categories[0].DefaultMount == shadow.Path);

        // ...and for one declared in a LATER file: kept pending, resolved once every file is declared.
        {
            const auto early = ParseDocument(json{
                {"Categories", {{"Mount.Type.LateDrake", {{"HeaderText", "Late Drake"}, {"DefaultMount", "LateDrake"}}}}}
            }, "MyMod", "mounts/05-categories.jsonc");
            assert(early.Categories.size() == 1 && early.Categories[0].DefaultMount.empty()
                   && early.Categories[0].PendingDefaultMount == "LateDrake");
            Declare(early);
            const auto later = ParseDocument(json{{"NewMounts", {{"LateDrake", {{"Name", "Late Drake"}, {"Template", "terrorbird"}}}}}},
                                             "MyMod", "mounts/90-late.jsonc");
            Declare(later);
            const auto lostKey = ParseDocument(json{
                {"Categories", {{"Mount.Type.Lost", {{"HeaderText", "Lost"}, {"DefaultMount", "NoSuchMount"}}}}}
            }, "MyMod", "mounts/06-lost.jsonc");
            Declare(lostKey);
            const auto unresolved = MountCategoryRegistry::Get().ResolvePendingDefaultMounts();
            assert(unresolved.size() == 1 && unresolved[0].Tag == "Mount.Type.Lost");
            bool resolved = false;
            for (const auto& cat : MountCategoryRegistry::Get().Snapshot())
                if (cat.Tag == "Mount.Type.LateDrake") resolved = cat.DefaultMount == later.NewMounts.front().Path && cat.PendingDefaultMount.empty();
            assert(resolved);
            Rejects([&] { ParseDocument(json{{"Categories", {{"Mount.Type.Bad", {{"HeaderText", "Bad"}, {"DefaultMount", "has space"}}}}}}, "MyMod", "m"); },
                    "DefaultMount that is neither a path nor a key");
        }

        // UnlockByDefault cannot be combined with quest/skill rules (they are AND-combined and it would be ignored).
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"BothWays", {{"Name", "Both"}, {"Template", "terrorbird"},
                                                                            {"UnlockByDefault", true}, {"UnlockOnQuest", "Quest_X"}}}}}}, "MyMod", "m"); },
                "UnlockByDefault with UnlockOnQuest");

        // 2. GameplayTag harvesting from mounts JSON
        std::map<std::string, std::string> harvestedTags;
        CollectMountGameplayTagsFromJson(doc, "MyMod", harvestedTags);
        assert(harvestedTags.contains("Mount.Type.ShadowBird"));
        assert(harvestedTags.contains("Mount.Type.EmeraldDrake"));
        assert(harvestedTags.contains("State.Mounted.ShadowBird"));
        assert(harvestedTags.contains("State.Mounted.Custom"));
        assert(harvestedTags.contains("State.Mounted.Fast"));
        assert(harvestedTags.contains("Mount.Custom.ExtraTag"));

        // 3. Validation rejections
        Rejects([&] { ParseDocument(json::object(), "MyMod", "m"); }, "empty document");
        Rejects([&] { ParseDocument(json{{"UnknownTop", 1}}, "MyMod", "m"); }, "unknown top-level key");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"Bad-Name", {{"Name", "X"}}}}}}, "MyMod", "m"); }, "hyphen in NewMounts Id");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"X", {{"Description", "NoName"}}}}}}, "MyMod", "m"); }, "missing Name on NewMount");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"Wolf", {{"Name", "W"}}}, {"da_mount_wolf", {{"Name", "W2"}}}}}}, "MyMod", "m"); }, "case-folded DA_Mount_ collision");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"X", {{"Name", "X"}, {"Camera", {{"SocketOffset", {{"X", 1.0}, {"Yaw", 2.0}}}}}}}}}}, "MyMod", "m"); }, "mixed XYZ and PYR vec3 keys");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"X", {{"Name", "X"}, {"Template", shadow.Path}}}}}}, "MyMod", "m"); }, "NewMount as Template");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"X", {{"Name", "X"}, {"AnimBP", "/MyMod/ABP_Test.ABP_Test"}}}}}}, "MyMod", "m"); }, "AnimBP missing _C");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"X", {{"Name", "X"}, {"MountType", "Bad..Tag"}}}}}}, "MyMod", "m"); }, "bad MountType tag");
        Rejects([&] { ParseDocument(json{{"PlayerComponents", json::array({{{"Class", "/MyMod/BP_Comp.BP_Comp_C"}, {"Client", false}, {"Server", false}}})}}, "MyMod", "m"); }, "Client=false and Server=false");

        // 3b. Static source contract checks on DragonWildsMountLoader.cpp (lean cooked-pak glue, no MountBridgeRuntime)
        {
            const std::filesystem::path thisFile(__FILE__);
            const auto rawRoot = thisFile.parent_path().parent_path();
            const std::string loaderCpp = ReadFileText(rawRoot / "src" / "Loader" / "DragonWildsMountLoader.cpp");

            // Lean mount glue: no MountBridgeRuntime emulation or idle polling timers
            assert(loaderCpp.find("MountBridgeRuntime") == std::string::npos);
            assert(loaderCpp.find("RS_OnMountWatchTimer") == std::string::npos);

            // WinGDK + Steam + Co-op player lifecycle & persistence hydration hooks
            assert(loaderCpp.find("ReceiveBeginPlay") != std::string::npos);
            assert(loaderCpp.find("ClientRestart") != std::string::npos);
            assert(loaderCpp.find("HandlePossessedPawnChanged") != std::string::npos);
            assert(loaderCpp.find("ProcessPlayerStateLoad") != std::string::npos);
            assert(loaderCpp.find("InitializePlayerSubject") != std::string::npos);

            // Files apply all-or-nothing; unreadable files reject the Mount lane; finishing is recorded for cleanup.
            assert(loaderCpp.find("PS::MountDefinitions::Declare(parsed);") != std::string::npos);
            assert(loaderCpp.find("PS::RegistryEnrollment::Reject(mod + \"/mounts\"") != std::string::npos);
            assert(loaderCpp.find("PS::MountDefinitions::DeclarationsFinalized = true") != std::string::npos);
        }

        // 4. SaveCleanup + Attribution + Health Gate + RSSaves kept-progress roundtrip for GameProgress.Character.Mount
        assert(PS::SaveCleanupAttribution::InferModFromPathOrId("MountDataAsset:DA_Mount_EmeraldDrake").empty());
        assert(PS::SaveCleanupAttribution::InferModFromPathOrId("/ExampleMounts/DA_Mount_EmeraldDrake.DA_Mount_EmeraldDrake") == "ExampleMounts");

        PS::SaveCleanup::RegistrySnapshot reg;
        reg.ItemsComplete = false;
        reg.RecipesComplete = false;
        reg.MountsComplete = true;
        reg.Mounts = {
            "MountDataAsset:DA_Mount_Terrorbird_00_00",
            "MountDataAsset:DA_Mount_Terrorbird_01_01",
            "MountDataAsset:DA_Mount_Terrorbird_02_01",
            "MountDataAsset:DA_Mount_FlyingCarpet_01_01",
            "MountDataAsset:DA_Mount_FlyingCarpet_02_01"
        };
        assert(reg.AnyCleanable());

        const json charSave = {
            {"meta_data", {{"char_guid", "0123456789abcdef0123456789abcdef"}, {"char_name", "Rider"}}},
            {"GameProgress", {
                {"Character", {
                    {"Attributes", {{"Health", 100}}},
                    {"Mount", {
                        {"MountEquipped", "MountDataAsset:DA_Mount_EmeraldDrake"},
                        {"MountsUnlockedList", json::array({
                            "MountDataAsset:DA_Mount_Terrorbird_00_00",
                            "MountDataAsset:DA_Mount_EmeraldDrake",
                            "MountDataAsset:DA_Mount_ShadowTerrorbird"
                        })}
                    }}
                }}
            }}
        };

        // Native saves use "None" when no mount is equipped; it is not a missing asset.
        for (const auto* empty : {"", "None"}) {
            auto noMount = charSave;
            noMount["GameProgress"]["Character"]["Mount"] = {
                {"MountEquipped", empty}, {"MountsUnlockedList", json::array()}};
            const auto unchanged = PS::SaveCleanup::PlanAvailable(noMount, reg);
            assert(unchanged.Removed.empty() && unchanged.Save == noMount);
            auto incomplete = reg; incomplete.MountsComplete = false;
            assert(PS::SaveCleanup::PlanAvailable(charSave, incomplete).Save == charSave);
            const auto retired = PS::SaveCleanup::RestoreKeptProgress(noMount,
                {{"MountEquipped", json::array({"None"})}}, reg);
            assert(retired.Save == noMount && retired.Remaining.empty());
            const auto recovered = PS::SaveCleanup::RestoreKeptProgress(noMount,
                {{"MountEquipped", json::array({"MountDataAsset:DA_Mount_FlyingCarpet_01_01"})}}, reg);
            assert(recovered.Save["GameProgress"]["Character"]["Mount"]["MountEquipped"] ==
                "MountDataAsset:DA_Mount_FlyingCarpet_01_01");
        }

        // When a mount declaration fails enrollment, CanClean(Mount) MUST block pruning to protect character saves!
        PS::RegistryEnrollment::Reject("BrokenMod/mounts/10-bad.jsonc", "syntax error", PS::RegistryEnrollment::IdentityKind::Mount);
        assert(!reg.CanClean(PS::RegistryEnrollment::IdentityKind::Mount));
        const auto protectedSave = PS::SaveCleanup::PlanAvailable(charSave, reg);
        assert(protectedSave.Removed.empty());
        PS::RegistryEnrollment::Reset();
        assert(reg.CanClean(PS::RegistryEnrollment::IdentityKind::Mount));

        const auto pruned = PS::SaveCleanup::PlanAvailable(charSave, reg);
        assert(pruned.Removed.size() == 3);
        const auto& cleanedMount = pruned.Save["GameProgress"]["Character"]["Mount"];
        assert(cleanedMount["MountEquipped"] == "MountDataAsset:DA_Mount_Terrorbird_00_00");
        assert(cleanedMount["MountsUnlockedList"] == json::array({"MountDataAsset:DA_Mount_Terrorbird_00_00"}));
        // Sibling Character.Attributes is untouched
        assert(pruned.Save["GameProgress"]["Character"]["Attributes"]["Health"] == 100);

        const auto keptProgress = PS::SaveCleanup::MergeKeptProgress(
            json::object(), PS::SaveCleanup::KeptProgressFrom(pruned.Removed));
        assert(keptProgress["MountsUnlockedList"].size() == 2);
        assert(keptProgress["MountEquipped"] == json::array({"MountDataAsset:DA_Mount_EmeraldDrake"}));

        // Re-enable ExampleMounts only (ShadowTerrorbird still uninstalled -> stays in Remaining!)
        reg.Mounts.insert("MountDataAsset:DA_Mount_EmeraldDrake");
        const auto restored = PS::SaveCleanup::RestoreKeptProgress(pruned.Save, keptProgress, reg);
        const auto& restoredMount = restored.Save["GameProgress"]["Character"]["Mount"];
        assert(restoredMount["MountEquipped"] == "MountDataAsset:DA_Mount_EmeraldDrake");
        assert(restoredMount["MountsUnlockedList"] == json::array({
            "MountDataAsset:DA_Mount_Terrorbird_00_00",
            "MountDataAsset:DA_Mount_EmeraldDrake"
        }));
        assert(restored.Remaining["MountsUnlockedList"] == json::array({"MountDataAsset:DA_Mount_ShadowTerrorbird"}));
        assert(!restored.Remaining.contains("MountEquipped"));

        // Generated unlocker items have hashed ids, so items are only pruned when mount unlockers are known.
        {
            PS::SaveCleanup::RegistrySnapshot items;
            items.ItemsComplete = true;
            for (int i = 0; i < 500; ++i) items.Items.insert("item-" + std::to_string(i));
            assert(items.CanClean(PS::RegistryEnrollment::IdentityKind::Item));
            items.MountUnlockersKnown = false;
            assert(!items.CanClean(PS::RegistryEnrollment::IdentityKind::Item));
            // The mounts loader is finished only after OnFinalizeLoad, and clearing the registries resets it.
            DeclarationsFinalized = true;
            ClearAllRegistries();
            assert(!DeclarationsFinalized.load());
        }

        ClearAllRegistries();
        PS::RegistryEnrollment::Reset();
        {
            std::optional<bool> owned=false;unsigned queries=0,grants=0;
            const auto read=[&]{++queries;return owned;};
            const auto grant=[&]{++grants;owned=true;return true;};
            assert(PS::MountUnlock::Ensure(read,grant)&&grants==1&&queries==2);
            for(int event=0;event<100;++event)assert(PS::MountUnlock::Ensure(read,grant));
            assert(grants==1); // repeated XP, quest and load callbacks must not emit a second unlock
            owned=std::nullopt;assert(!PS::MountUnlock::Ensure(read,grant)&&grants==1);
            owned=false;assert(!PS::MountUnlock::Ensure(read,[]{return false;})&&grants==1);
            assert(!PS::MountUnlock::Ensure(read,[]{return true;})); // a native grant needs ownership confirmation
        }
        std::cout << "mounts-loader: all checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "mounts-loader failed: " << error.what() << "\n";
        return 1;
    }
}
