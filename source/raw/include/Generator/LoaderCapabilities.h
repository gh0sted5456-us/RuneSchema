#pragma once
#include <array>
#include <string_view>
#include <stdexcept>

namespace PS {
struct LoaderCapability {
    const char* Name;
    const char* DisplayName;
    bool AuthoredSearch, StarterPatch, Clone, Append;
    const char* Purpose;
};
inline constexpr std::array<LoaderCapability,43> LoaderCapabilities{{
    {"abilities","Abilities",false,false,true,false,"Create or patch ModularAbilityData combat spells, specials, and AbilityModule_Static subobjects. Restart to apply."},
    {"ai","AI",false,false,true,false,"Create or patch AIDataAsset enemy/boss archetypes, combat styles, tags, and scaling. Restart to apply."},
    {"assets","Assets",false,true,true,true,"Edit or clone item data, icons, stats and supported appearance metadata."},
    {"blueprints","Blueprints",false,true,false,true,"Edit reflected class/component defaults and supported appearance rules; no Blueprint class cloning."},
    {"buildings","Buildings",false,false,true,false,"Register or clone BuildingPieceData and patch authored definitions; not a workstation Blueprint compiler."},
    {"containers","Containers",false,false,true,false,"Create or patch ContainerContentDataAsset liquid/fill definitions (colors, icons, gauges). Restart to apply."},
    {"courses","Courses",true,false,false,false,"Register courses and patch existing authored course IDs."},
    {"dialogue","Dialogue",false,false,false,false,"Native conversations, story rewards, bound shops, quest/event choices, replicated animation cues and action-driven Niagara. Requires npc; restart to apply."},
    {"difficulty","Difficulty",false,false,true,false,"Create or patch DifficultySettingData world sliders, toggles, and Normal/Hard/Creative/Custom preset defaults. Restart to apply."},
    {"effects","Effects",true,false,false,false,"Reusable aliases for cooked GameplayEffect Blueprint classes referenced by compatible asset fields."},
    {"emotes","Emotes",false,false,true,false,"Create or patch EmoteData player emotes, icons, and montages. Restart to apply."},
    {"enums","Enums",true,false,false,false,"Extend supported loaded enums with names; no patch or clone directives."},
    {"equipment","Equipment",true,false,false,false,"Validated Surge and Shadowveil runtime behavior; no generic patch or clone directives."},
    {"events","Events",false,false,false,false,"Server-authoritative temporary AI waves using EventOnly /spawns templates. Dialogue starts or cancels; event identity supports quest kill credit. Requires npc, dialogue and spawns. Restart to apply."},
    {"farming","Farming",false,false,true,false,"Create or patch FarmPlantDataAsset crops, growth stages, compost, water, and seed bindings. Restart to apply."},
    {"followers","Followers",false,false,true,false,"Create or patch FollowerDataAsset pets, summons, and familiars. Restart to apply."},
    {"hooks","Hooks",false,false,true,false,"Create or patch PlayerHook and WorldHook progression and onboarding triggers. Restart to apply."},
    {"journal","Journal",true,false,false,false,"Add or patch journal definitions and discovery pages."},
    {"loot","Loot",false,false,false,true,"Conflict-free additive merges for native LootDropTableRow, LootDropEnemyTableRow, LootItemSet, and LootItemSetRoll DataTables. Restart to apply."},
    {"lore","Lore",true,false,false,false,"Create or edit native lore entries, text pages and images using the shared journal registry."},
    {"mounts","Mounts",false,false,false,false,"Create or enroll MountDataAsset variants, Spellbook mount categories, unlocker items and player runtime components. Restart to apply."},
    {"nameplates","Nameplates",true,false,false,false,"Reusable player nameplate definitions, icons, states and activity events referenced by /players."},
    {"niagara","Niagara",true,false,false,false,"Reusable cooked Niagara attachments and user parameters referenced by visual effects. Restart to apply changes."},
    {"notifications","Notifications",false,false,true,true,"Create or patch FTUENotificationData tutorial hints/videos and FixedTextNotificationData tag text maps. Restart to apply."},
    {"npc","NPCs",true,false,false,false,"Persistent AI, Human or Resource visuals. DialogueID starts Talk; an optional VendorID binds the shop its dialogue can open. VendorID alone opens Trade. Restart to apply."},
    {"perks","Perks",false,false,true,true,"Create or patch standalone SkillPerkData entries for any vanilla or mod skill across all 9 SkillPerkModule types. Restart to apply."},
    {"players","Players",false,false,false,false,"Player profiles, archetypes, nameplates and activity rules; patch existing authored rule IDs."},
    {"prayers","Prayers",false,false,false,false,"Create or patch PrayerDataAsset and GodDataAsset definitions and auto-generated SkillPerkModule_Prayer unlock perks. Restart to apply."},
    {"quests","Quests",false,false,false,false,"Per-character native fetch quests; local save/reload tested. Requires npc and dialogue for interaction. Optional objective locations are experimental. Restart to apply."},
    {"raw","Raw",false,true,false,true,"Add or patch DataTable rows, including loot and stat data."},
    {"recipes","Recipes",true,false,false,false,"Station recipes and patches; VendorID offers feed shared stores with verified purchase/reload support."},
    {"regions","Regions",false,false,false,false,"Declare custom world regions, map bounds, landing points, markers and cross-loader region references. Supports live reload."},
    {"registry","Registry",false,false,false,true,"Merge JSON/JSONC and mounted cooked registry entries into the authority-validated action bridge."},
    {"runecrafting","Runecrafting",false,false,false,true,"Patch RunecraftingData, RunecraftingDifficultyData, and RunecraftingColorData altar tuning and bonus maps. Restart to apply."},
    {"skills","Skills",false,false,false,false,"Enroll a mod's cooked SkillData into the game's skill registry and award XP from game events. Restart to apply."},
    {"spawns","Spawns",true,false,false,false,"World actors and AI, resources, respawn and supported visuals; patch existing definitions."},
    {"spells","Spells",false,false,false,false,"Create or patch UtilitySpellData assets, spell combinations, detection FX tags and special-requirement text. Restart to apply."},
    {"statuseffects","Status Effects",false,false,true,false,"Create or patch StatusEffectData HUD icons, progress bars, colors, and idle pose animations. Restart to apply."},
    {"strings","Strings",false,false,false,false,"Replace source text globally or by table; last loaded wins within a scope."},
    {"trees","Trees",false,false,true,false,"Create or patch TreeData, TreeGrowStagesDataAsset saplings, and HeldTreeSeedData planting bindings. Restart to apply."},
    {"vendors","Vendors",true,false,false,false,"Shared stores referenced by NPC VendorID. Supports recipe contributions and banner override. Requires npc and recipes; restart to apply."},
    {"weaponeffects","Weapon Effects",false,false,true,false,"Create or patch HeldEquipmentEffectData weapon oils, imbues, enchants, and on-hit/crit/equip effects. Restart to apply."},
    {"weather","Weather",false,false,true,true,"Create or patch DynamicWeatherProfile simulation entries and regional DynamicRegionalWeather/StaticRegionalWeather assets. Restart to apply."}
}};
inline const LoaderCapability& Capability(std::string_view name) {
    for (const auto& entry:LoaderCapabilities) if(name==entry.Name)return entry;
    throw std::runtime_error("Unknown loader");
}
}
