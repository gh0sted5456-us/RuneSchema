#pragma once
#include "Generator/AssetTemplate.h"
#include "Generator/AuthoredStarters.h"
#include "Generator/ReferenceExport.h"
#include "Loader/VirtualDefinitionId.h"
namespace PS::LoaderTemplate {
inline bool Clone(const std::string& loader){return Capability(loader).Clone;}
inline bool Patch(const std::string& loader){return Capability(loader).StarterPatch;}
inline bool Append(const std::string& loader){return Capability(loader).Append;}
inline std::string Help(const std::string& loader) {
    if(loader=="events")return "Experimental temporary AI waves. EventOnly /spawns templates do not place permanent actors. Dialogue Event actions Start/Cancel; no quest rewards or persistence yet. Restart required.";
    if(loader=="quests")return "Native quests: FetchQuest example. Optional Icon is a texture object path exposed to quest-board plugins; existing game artwork needs no quest PAK. Optional Objective.Location [X,Y,Z]: QuestMarker example. Keep quest IDs and persistence IDs unique. Dialogue Quest actions accept or turn in. Restart required.";
    if(loader=="dialogue")return "Experimental native dialogue. Nodes contain text and up to four Next/End choices. Completion grants one item reward per character; RequiresFlag gates stores. Restart to apply. Review the JonesyStory JSONC example.";
    if(loader=="recipes")return "Unlock defaults to false: adding a recipe to a station/category does not grant it. Unlock:true opts into automatic grants. False does not revoke already learned recipes.";
    if(loader=="effects")return "Alias a verified cooked GameplayEffect Blueprint class to a reusable ModName:Id. Definitions do not clone or patch class defaults. Restart to apply.";
    if(loader=="niagara")return "Cooked system, socket, offsets, emitter toggles, and User.* parameters. Reference ModName:Id through VisualEffect.Definition from /equipment, /players, or /spawns. Restart to apply definitions.";
    if(AuthoredStarters::Supports(loader))return "Copied from an installed mod's authored file; it may be inactive. Keep the target identity for an override where supported; use a new identity for a separate variant. Duplicate handling is loader-specific. $Clone is not supported here.";
    if(loader=="assets")return "Clone a native recipe-unlocker consumable to retain its Study/Use behavior. RecipesToUnlock accepts the authored JSON name of any local /recipes entry (no RECIPE_ prefix is required), ModID:RecipeName references, or cooked RecipeData paths. A bare globally unique name may also resolve across mods; ambiguous names fail safely. BuildingPieceToUnlock remains a native building-plan link. $Clone inherits omitted unlock links; explicit fields replace them. Keep its PersistenceID after installation.";
    if(loader=="raw")return "Selected scalar row fields only; arrays and nested structs are omitted. Table names must be unique. Patch refuses a missing row.";
    if(loader=="blueprints")return "Selected scalar class defaults only; components are not expanded. Restart to apply. Blueprint cloning is not supported.";
    if(loader=="buildings")return "Registers BuildingPieceData, not a Blueprint class. Clone creates a new building identity; Asset uses the existing record. AddTo requires an existing catalogue page. Keep ModName and key stable.";
    if(loader=="players")return "New name-based player rule, not a dump of player state. Review the name selector and choose a unique Id. Repeated names can match multiple players. Never invent event hooks.";
    if(loader=="skills")return "Declares this mod's cooked SkillData (keyed by full object path) and the game functions that award XP to it. The path must be inside the mod's own PAK mount. Restart to apply.";
    if(loader=="spells")return "Declares JSON UtilitySpellData assets (NewSpells), overrides on existing utility spells (UtilitySpells), spell combinations, detection FX tags and special-requirement text. Restart to apply.";
    if(loader=="prayers")return "Declares JSON PrayerDataAsset and GodDataAsset definitions (NewPrayers, NewGods), overrides on existing prayers/gods (Prayers, Gods), and SkillPerkModule_Prayer unlock perks. Restart to apply.";
    if(loader=="mounts")return "Declares JSON MountDataAsset variants (NewMounts), cooked custom mounts (Mounts), Spellbook mount categories, unlocker items and player runtime components. Restart to apply.";
    if(loader=="regions")return "Declares custom world regions, map bounds, landing points, markers and cross-loader references for Helpy, Lua RuneSchemaMap, quests, and journal entries. Supports live reload.";
    if(loader=="strings")return "Table-scoped replacement of source text, not a string-table key. Edit the replacement value. Equal text is a no-op. Patch and Clone are not supported.";
    if(loader=="farming")return "Declares FarmPlantDataAsset crops, growth stages, compost, water, seeds, and compost charges. Restart to apply.";
    if(loader=="trees")return "Declares TreeData, TreeGrowStagesDataAsset saplings, and HeldTreeSeedData planting bindings. Restart to apply.";
    if(loader=="loot")return "Conflict-free additive merges for native LootDropTableRow, LootDropEnemyTableRow, LootItemSet, and LootItemSetRoll DataTables. Restart to apply.";
    if(loader=="containers")return "Declares ContainerContentDataAsset bulk liquid/fill definitions. Restart to apply.";
    if(loader=="perks")return "Declares standalone SkillPerkData entries for any vanilla or mod skill across all 9 SkillPerkModule types. Restart to apply.";
    if(loader=="weaponeffects")return "Declares HeldEquipmentEffectData weapon oils, imbues, enchants, and on-hit/crit/equip gameplay effects. Restart to apply.";
    if(loader=="abilities")return "Declares ModularAbilityData combat spells, weapon specials, and AbilityModule_Static subobject patches. Restart to apply.";
    if(loader=="followers")return "Declares FollowerDataAsset pets, summons, and familiars. Restart to apply.";
    if(loader=="ai")return "Declares AIDataAsset enemy/boss archetypes, combat styles, tags, and scaling. Restart to apply.";
    if(loader=="weather")return "Declares DynamicWeatherProfile simulation entries and regional DynamicRegionalWeather/StaticRegionalWeather patches. Restart to apply.";
    if(loader=="notifications")return "Declares FTUENotificationData tutorial hints/videos and FixedTextNotificationData tag text maps. Restart to apply.";
    if(loader=="hooks")return "Declares PlayerHook (and subclasses) and WorldHook progression triggers. Restart to apply.";
    if(loader=="difficulty")return "Declares DifficultySettingData world settings sliders, toggles, and Normal/Hard/Creative/Custom defaults. Restart to apply.";
    if(loader=="emotes")return "Declares EmoteData player animations, icons, and montages. Restart to apply.";
    if(loader=="statuseffects")return "Declares StatusEffectData HUD icons, progress bars, colors, and idle pose animations. Restart to apply.";
    if(loader=="runecrafting")return "Declares RunecraftingData, RunecraftingDifficultyData, and RunecraftingColorData altar tuning patches. Restart to apply.";
    throw std::runtime_error("Unsupported starter loader.");
}
inline nlohmann::json Build(const std::string& loader,const nlohmann::json& entry,nlohmann::json fields,int mode,
    const std::string& mod,const std::string& name,const std::string& id) {
    using nlohmann::json;
    Help(loader);
    if(mode<0 || mode>3 || (mode==1&&!Patch(loader)) || (mode==2&&!Clone(loader)))throw std::runtime_error("Format is not supported for this loader.");
    if(!fields.is_object())throw std::runtime_error("Starter fields must be an object.");
    if(mode==3)return {{"$schema","http://json-schema.org/draft-07/schema#"},{"title",loader+" field reference"},
        {"type","object"},{"properties",fields},{"additionalProperties",true},{"x-runeschema-coverage","selected fields; not a complete loader schema"}};
    if(loader=="dialogue")return fields;
    if(loader=="quests")return fields;
    if(loader=="events")return fields;
    if(AuthoredStarters::Supports(loader)) {
        if(loader=="effects")return {{entry.at("Target").get<std::string>(),fields}};
        if(loader=="vendors" || loader=="npc") {
            if(!fields.contains("Id"))fields["Id"]=entry.at("Target");
            return json::array({fields});
        }
        if(loader=="spawns")return json::array({fields});
        if(loader=="courses")return fields;
        if(loader=="enums")return {{entry.at("Target").get<std::string>(),fields.at("Values")}};
        return {{entry.at("Target").get<std::string>(),fields}};
    }
    if(loader=="assets")return AssetTemplate::Build(entry.at("Path"),std::move(fields),mode,mod,name,id);
    if(loader=="skills")return {{"Skills",{{entry.at("Path").get<std::string>(),fields}}}};
    if(loader=="spells")return {{"UtilitySpells",{{entry.at("Path").get<std::string>(),fields}}}};
    if(loader=="prayers")return {{"Prayers",{{entry.at("Path").get<std::string>(),fields}}}};
    if(loader=="mounts")return {{"Mounts",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="farming")return {{"Plants",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="trees")return {{"Trees",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="loot")return {{"LootTables",json::array({{{"Table",entry.at("Path").get<std::string>()},{"Row",entry.at("Row").get<std::string>()},{"DropChance",1.0}}})}};
    if(loader=="containers")return {{"Containers",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="perks")return {{"Perks",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="weaponeffects")return {{"Effects",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="abilities")return {{"Abilities",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="followers")return {{"Followers",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="ai")return {{"AI",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="weather")return {{"Profiles",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="notifications")return {{"FTUE",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="hooks")return {{"PlayerHooks",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="difficulty")return {{"Settings",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="emotes")return {{"Emotes",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="statuseffects")return {{"StatusEffects",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="runecrafting")return {{"Runecrafting",{{entry.at("Path").get<std::string>(),{{"Properties",fields}}}}}};
    if(loader=="regions")return {{name.empty()?entry.value("Target",std::string("CustomRegion")):name,fields}};
    if(loader=="strings")return {{entry.at("Table").get<std::string>(),{{entry.at("Text").get<std::string>(),fields.at("Replacement")}}}};
    if(loader=="players") {
        AssetTemplate::Identifier(name);
        fields["Id"]=name;fields["PlayerName"]=entry.at("Name");return json::array({fields});
    }
    if(loader=="buildings") {
        AssetTemplate::Identifier(mod);AssetTemplate::Identifier(name);
        fields.erase("PersistenceID");fields.erase("InternalName");
        return {{name,{{mode==2?"$Clone":"Asset",entry.at("Path")},{"Properties",fields},{"Unlock",false},
            {"AddTo",{{"Collection","Modded Buildings"},{"PageIndex",0}}}}}};
    }
    const auto target=entry.at("Target").get<std::string>();
    if(loader=="blueprints") {
        if(mode==1)return {{"Patch",{{"$Patch",target},{"$Target",fields}}}};
        return {{target,fields}};
    }
    if(mode==1)return {{"$Patch",target+":"+entry.at("Row").get<std::string>()},{"$Target",fields}};
    return {{target,{{entry.at("Row").get<std::string>(),fields}}}};
}
inline std::string Jsonc(const std::string& loader,int mode,const nlohmann::json& draft) {
    if(mode==4)return ReferenceExport::Jsonc(draft);
    if(mode==3)return "// Field reference only. Do not install in a mod folder.\n// Types without JSON mappings are left open; this is not a full loader schema.\n"+draft.dump(2)+"\n";
    return "// Place in your mod's /"+loader+" folder after review. Export does not install it.\n// "+Help(loader)
        +"\n// "+(mode==1?"$Patch identifies the target; $Target holds changes.":mode==2?"$Clone identifies the source; other fields override inherited values.":"Captured values are unchanged; edit them before installing.")
        +(Append(loader)?"\n// $Append adds entries to supported array fields without replacing existing entries.\n// Put only new entries in $Append; it does not deduplicate. In a patch, place it inside $Target.":"")
        +"\n"+draft.dump(2)+"\n";
}
}
