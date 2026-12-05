#include "Core/MountDefinitions.h"
#include "Core/SaveCleanup.h"
#include <cassert>
#include <iostream>
#include <map>
#include <stdexcept>
#undef assert
#define assert(expr) do { if (!(expr)) throw std::runtime_error("Assertion failed at line " + std::to_string(__LINE__) + ": " #expr); } while (false)

using namespace PS::MountDefinitions;
using nlohmann::json;

template <class F>
void Rejects(F fn, const char* label) {
    try {
        fn();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(std::string("Expected rejection: ") + label);
}

int main() {
    try {
        ClearAllRegistries();

        // 1. Full mounts document covering NewMounts, Mounts, Categories, PlayerComponents, UnlockerItem, and tags
        const json doc = {
            {"$schema", "../../docs/schemas/mounts.schema.json"},
            {"NewMounts", {
                {"ShadowTerrorbird", {
                    {"Name", "Shadow Terrorbird"},
                    {"Description", "Nocturnal terrorbird of the Umbral Sands."},
                    {"Template", "TerrorBird"},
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
                {"SkyProxy", {
                    {"Name", "Sky Proxy"},
                    {"Template", "MagicCarpet"},
                    {"ProxyVisuals", true},
                    {"UnlockByDefault", true}
                }}
            }},
            {"Mounts", {
                {"/DragonMounts/DA_Mount_GreenDragon.DA_Mount_GreenDragon", {
                    {"MountType", "Mount.Type.GreenDragon"},
                    {"CategoryHeader", "Green Dragon"},
                    {"LockedIcon", "/DragonMounts/T_Mount_GreenDragon_Locked.T_Mount_GreenDragon_Locked"},
                    {"UnlockOnQuest", "Quest_Hannibus_Promise"}
                }},
                {"/DragonMounts/DA_Mount_BlueDragon.DA_Mount_BlueDragon", {
                    {"UnlockerItem", "/DragonMounts/Items/ITEM_MountUnlock_BlueDragon.ITEM_MountUnlock_BlueDragon"},
                    {"RuntimeComponents", json::array({
                        "/DragonMountRuntime/BP_DragonMountRuntime.BP_DragonMountRuntime_C"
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
                {{"Class", "/DragonMountRuntime/BP_DragonMountRuntime.BP_DragonMountRuntime_C"}, {"Client", true}, {"Server", true}},
                {{"Class", "/DragonMountRuntime/BP_DragonFlightWind.BP_DragonFlightWind_C"}, {"Client", true}, {"Server", false}}
            })},
            {"GameplayTags", json::array({"Mount.Custom.ExtraTag"})}
        };

        const auto parsed = ParseDocument(doc, "MyMod", "mounts/10-mounts.jsonc");
        assert(parsed.NewMounts.size() == 2);
        const auto& shadow = parsed.NewMounts[0].Id == "ShadowTerrorbird" ? parsed.NewMounts[0] : parsed.NewMounts[1];
        const auto& proxy = parsed.NewMounts[0].Id == "SkyProxy" ? parsed.NewMounts[0] : parsed.NewMounts[1];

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

        // ProxyVisuals populates stock dummy saddle mesh, AnimBP, Root socket, immediate attach, and SilentFX
        assert(proxy.Template == DefaultMagicCarpetTemplate);
        assert(proxy.Config.SkeletalMesh && *proxy.Config.SkeletalMesh == ProxySkeletalMesh);
        assert(proxy.Config.AnimBP && *proxy.Config.AnimBP == ProxyAnimBP);
        assert(proxy.Config.AttachSocketName && *proxy.Config.AttachSocketName == "Root");
        assert(proxy.Config.AttachImmediately && *proxy.Config.AttachImmediately);
        assert(proxy.Config.SilentFX);
        assert(proxy.Config.UnlockByDefault);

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

        // Registries deduplicate PlayerComponents and reject duplicate NewMounts
        NewMountRegistry::Get().Add(parsed.NewMounts);
        CookedMountRegistry::Get().Add(parsed.CookedMounts);
        MountCategoryRegistry::Get().Add(parsed.Categories);
        MountPlayerComponentRegistry::Get().Add(parsed.PlayerComponents);
        assert(MountPlayerComponentRegistry::Get().Snapshot().size() == 2);
        Rejects([&] { NewMountRegistry::Get().Add(parsed.NewMounts); }, "duplicate NewMount path");

        // 2. GameplayTag harvesting from mounts JSON
        std::map<std::string, std::string> harvestedTags;
        CollectMountGameplayTagsFromJson(doc, "MyMod", harvestedTags);
        assert(harvestedTags.contains("Mount.Type.ShadowBird"));
        assert(harvestedTags.contains("Mount.Type.GreenDragon"));
        assert(harvestedTags.contains("State.Mounted.ShadowBird"));
        assert(harvestedTags.contains("State.Mounted.Custom"));
        assert(harvestedTags.contains("State.Mounted.Fast"));
        assert(harvestedTags.contains("Mount.Custom.ExtraTag"));

        // 3. Validation rejections
        Rejects([&] { ParseDocument(json::object(), "MyMod", "m"); }, "empty document");
        Rejects([&] { ParseDocument(json{{"UnknownTop", 1}}, "MyMod", "m"); }, "unknown top-level key");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"Bad-Name", {{"Name", "X"}}}}}}, "MyMod", "m"); }, "hyphen in NewMounts Id");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"X", {{"Description", "NoName"}}}}}}, "MyMod", "m"); }, "missing Name on NewMount");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"X", {{"Name", "X"}, {"Template", shadow.Path}}}}}}, "MyMod", "m"); }, "NewMount as Template");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"X", {{"Name", "X"}, {"AnimBP", "/MyMod/ABP_Test.ABP_Test"}}}}}}, "MyMod", "m"); }, "AnimBP missing _C");
        Rejects([&] { ParseDocument(json{{"NewMounts", {{"X", {{"Name", "X"}, {"MountType", "Bad..Tag"}}}}}}, "MyMod", "m"); }, "bad MountType tag");
        Rejects([&] { ParseDocument(json{{"PlayerComponents", json::array({{{"Class", "/MyMod/BP_Comp.BP_Comp_C"}, {"Client", false}, {"Server", false}}})}}, "MyMod", "m"); }, "Client=false and Server=false");

        // 3b. Shared RuneSchema.RegistryBridge VisualRig + Flight single-dragon template contract
        const json dragonDoc = {
            {"NewMounts", {
                {"SkyscaleDragon", {
                    {"Name", "Skyscale Dragon"},
                    {"MountType", "Mount.Type.Dragon"},
                    {"CategoryHeader", "Dragons"},
                    {"VisualRig", {
                        {"SkeletalMesh", "/ForgottenSkills/Mounts/Dragon/SK_Dragon.SK_Dragon"},
                        {"AnimBP", "/ForgottenSkills/Mounts/Dragon/ABP_DragonFlight.ABP_DragonFlight_C"},
                        {"RiderSocket", "Socket_Rider"},
                        {"Scale", 1.15}
                    }},
                    {"Flight", {
                        {"Enabled", true},
                        {"MaxFlySpeed", 1950.0},
                        {"BoostMultiplier", 1.5},
                        {"MaxBankRoll", 38.0}
                    }}
                }}
            }}
        };
        const auto dragonParsed = ParseDocument(dragonDoc, "ForgottenSkills", "mounts/dragon.jsonc");
        assert(dragonParsed.NewMounts.size() == 1);
        assert(dragonParsed.BridgeProfiles.size() == 1);
        assert(dragonParsed.PlayerComponents.size() == 1);
        assert(dragonParsed.PlayerComponents[0].ClassPath == SharedMountBridgeComponentClassPath);
        assert(dragonParsed.NewMounts[0].Config.ProxyVisuals);
        assert(dragonParsed.NewMounts[0].Config.SilentFX);
        assert(dragonParsed.BridgeProfiles[0].VisualRig && dragonParsed.BridgeProfiles[0].VisualRig->RiderSocket == "Socket_Rider");
        assert(dragonParsed.BridgeProfiles[0].Flight && dragonParsed.BridgeProfiles[0].Flight->MaxFlySpeed == 1950.0);
        MountBridgeProfileRegistry::Get().Add(dragonParsed.BridgeProfiles);
        assert(MountBridgeProfileRegistry::Get().Lookup("MountDataAsset:DA_Mount_SkyscaleDragon").has_value());

        // 4. SaveCleanup + RSSaves kept-progress roundtrip for GameProgress.Character.Mount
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
                        {"MountEquipped", "MountDataAsset:DA_Mount_GreenDragon"},
                        {"MountsUnlockedList", json::array({
                            "MountDataAsset:DA_Mount_Terrorbird_00_00",
                            "MountDataAsset:DA_Mount_GreenDragon",
                            "MountDataAsset:DA_Mount_ShadowTerrorbird"
                        })}
                    }}
                }}
            }}
        };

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
        assert(keptProgress["MountEquipped"] == json::array({"MountDataAsset:DA_Mount_GreenDragon"}));

        // Re-enable DragonMounts only (ShadowTerrorbird still uninstalled -> stays in Remaining!)
        reg.Mounts.insert("MountDataAsset:DA_Mount_GreenDragon");
        const auto restored = PS::SaveCleanup::RestoreKeptProgress(pruned.Save, keptProgress, reg);
        const auto& restoredMount = restored.Save["GameProgress"]["Character"]["Mount"];
        assert(restoredMount["MountEquipped"] == "MountDataAsset:DA_Mount_GreenDragon");
        assert(restoredMount["MountsUnlockedList"] == json::array({
            "MountDataAsset:DA_Mount_Terrorbird_00_00",
            "MountDataAsset:DA_Mount_GreenDragon"
        }));
        assert(restored.Remaining["MountsUnlockedList"] == json::array({"MountDataAsset:DA_Mount_ShadowTerrorbird"}));
        assert(!restored.Remaining.contains("MountEquipped"));

        ClearAllRegistries();
        std::cout << "mounts-loader: all checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "mounts-loader failed: " << error.what() << "\n";
        return 1;
    }
}
