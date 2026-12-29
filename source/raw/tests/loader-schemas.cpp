#include "Generator/LoaderSchemas.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#undef assert
#define assert(expression) do { if(!(expression)) throw std::runtime_error("Assertion failed: " #expression); } while(false)
int RunLoaderSchemas(int argc,char** argv) {
    const auto schemas=PS::JsonSchemaGenerator::LoaderSchemas();
    assert(schemas.size()==43);
    const auto& ownerEntry=schemas.at("registry").at("properties").at("Entries").at("items");
    assert(ownerEntry.at("properties").at("Authority").at("properties").contains("OwnerPresentation"));
    assert(ownerEntry.at("properties").at("Consumer").at("properties").at("Audience").at("enum")==nlohmann::json::array({"World","Owner"}));
    assert(ownerEntry.at("properties").at("Profile").at("required")==nlohmann::json::array({"Class"}));
    // Registry entries: every Kind NormalizeEntry accepts, MultiplayerActor's ActorClass and the owner-presentation pairing.
    assert(ownerEntry.at("allOf").size()==6);
    assert(ownerEntry.at("properties").at("Kind").at("enum").size()==15);
    assert(ownerEntry.at("properties").at("ActorClass").at("anyOf").size()==2);
    assert(ownerEntry.at("properties").at("Appearance").at("properties").at("MaxBytes").at("maximum")==16384);
    assert(ownerEntry.at("properties").at("Appearance").at("properties").at("MaxBytes").at("default")==4096);
    assert(ownerEntry.at("properties").at("Appearance").at("dependencies").at("Function")==nlohmann::json::array({"Class"}));
    assert(!ownerEntry.at("properties").at("Appearance").contains("dependentRequired"));
    assert(ownerEntry.at("properties").at("Relay").at("properties").at("MaxBytes").at("maximum")==4194304);
    assert(ownerEntry.at("properties").at("Relay").at("then").at("required")==nlohmann::json::array({"Broadcast"}));
    assert(ownerEntry.at("properties").at("Authority").at("allOf").size()==4);
    assert(!ownerEntry.at("properties").at("Presentation").contains("minItems"));
    assert(ownerEntry.at("properties").at("Spell").at("pattern").get<std::string>().starts_with("^/(?!(?:Script|Engine)/)"));
    assert(schemas["registry"]["properties"]["NativeRegistries"]["properties"].size()==36);
    const auto& worldComponents=schemas["registry"]["properties"]["NativeRegistries"]["properties"]["WorldComponents"];
    assert(worldComponents["items"]["type"]=="string" && worldComponents["uniqueItems"]==true);
    assert(worldComponents["items"]["pattern"].get<std::string>().ends_with("_C$"));
    assert(worldComponents["items"]["not"]["pattern"]=="\\.\\.");
    assert(schemas["registry"]["properties"]["NativeRegistries"]["properties"]["LocalServices"]["items"]["anyOf"].size()==2);
    assert(schemas["registry"]["properties"]["LoaderDefinitions"]["properties"]["Recipes"]["additionalProperties"]["not"]["anyOf"].size()==6);
    for(const auto& family:PS::NativeDataFamilies::Families)assert(schemas["registry"]["properties"]["NativeRegistries"]["properties"][family.Lane]["items"]["type"]=="string");
    for(const auto* lane:{"Skills","SkillPerks","Enums"})assert(schemas["registry"]["properties"]["NativeRegistries"]["properties"][lane]["$ref"]=="#/definitions/modOwnedCookedPaths");
    assert(schemas["registry"]["properties"]["LoaderDefinitions"]["properties"].size()==5);
    assert(schemas["registry"]["properties"]["LoaderDefinitions"]["properties"]["DataTables"]["additionalProperties"]["required"][0]=="Target");
    assert(schemas["registry"]["properties"]["NativeRegistries"]["properties"]["Buildings"]["items"]["type"]=="string");
    assert(schemas["registry"]["properties"]["LoaderDefinitions"]["properties"]["Buildings"]["additionalProperties"]["additionalProperties"]==false);
    assert(schemas["assets"]["patternProperties"]["^(?!(?:RuneSchema|Modded|schema|modId|profile|priority|patches)$)[^$]"]["properties"]["$WearableBridge"]["type"]=="boolean");
    const auto& humanEquipment=schemas.at("npc").at("anyOf").at(0).at("anyOf").at(0).at("properties").at("Equipment");
    assert(humanEquipment.at("properties").contains("Necklace"));
    assert(humanEquipment.at("properties").contains("Trinket2"));
    assert(humanEquipment.at("not").at("required")==nlohmann::json::array({"Necklace","Trinket2"}));
    assert(!schemas.contains("animations"));
    assert(!schemas.contains("behaviors"));
    assert(schemas["lore"]["patternProperties"]["^[^$]"]["properties"]["Type"]["const"]=="Lore");
    assert(schemas["journal"]["patternProperties"]["^[^$]"]["properties"].contains("StationTableRowHandle"));
    for(const auto* name:{"journal","lore"}) {
        const auto& properties=schemas[name]["patternProperties"]["^[^$]"]["properties"];
        const auto& condition=properties.at("UnlockCondition");
        assert(condition.at("required").at(0)=="UnlockType");
        assert(condition.at("properties").contains("UnlockingItemData"));
        assert(condition.at("properties").contains("UnlockingRecipe"));
        assert(condition.at("properties").contains("UnlockingInteractionActor"));
        assert(condition.at("properties").contains("AIData"));
        assert(condition.at("allOf").size()==4);
        assert(!properties.at("Unlock").contains("default"));
    }
    assert(schemas["lore"]["patternProperties"]["^[^$]"]["properties"].contains("PageDescriptions"));
    {
        // Skills: the schema mirrors SkillDefinitions.h limits and the GameSkills entry for the game's own skills.
        const auto& skills=schemas.at("skills");
        assert(skills.at("anyOf").size()==5);
        const auto& properties=skills.at("properties");
        // NewSkills: skills from JSON alone, keyed by a short name, Name required, the same XP source items.
        const auto& created=properties.at("NewSkills");
        assert(created.at("maxProperties")==64&&created.at("propertyNames").at("pattern")=="^[A-Za-z0-9_]{1,48}$");
        assert(created.at("additionalProperties").at("required")==nlohmann::json::array({"Name"}));
        assert(created.at("additionalProperties").at("properties").at("XPFromSkills").at("maxItems")==16);
        const auto& perkItems=created.at("additionalProperties").at("properties").at("Perks").at("items");
        assert(perkItems.at("required")==nlohmann::json::array({"Id","Level","Name"})&&perkItems.at("properties").at("Effects").at("maxItems")==8);
        const auto& minor=created.at("additionalProperties").at("properties").at("MinorPerks");
        assert(minor.at("required")==nlohmann::json::array({"Effect","Bands"})&&minor.at("properties").at("Bands").at("maxItems")==20);
        assert(created.at("additionalProperties").at("properties").at("MenuAfter").at("type")=="string");
        assert(created.at("additionalProperties").at("properties").at("XPSources")==properties.at("Skills").at("additionalProperties").at("properties").at("XPSources"));
        const auto& source=properties.at("Skills").at("additionalProperties").at("properties").at("XPSources").at("items");
        assert(source.at("required")==nlohmann::json::array({"Id","Function","XP"}));
        assert(source.at("properties").at("Subject").at("pattern")=="^[A-Za-z0-9_-]{1,128}$");
        assert(source.at("properties").at("Where").at("propertyNames").at("pattern")=="^[A-Za-z0-9_-]{1,128}$");
        assert(properties.at("Skills").at("additionalProperties").at("properties").at("PersistenceID").at("pattern")=="^[!-~]{1,128}$");
        const auto& game=properties.at("GameSkills");
        assert(game.at("maxProperties")==64 && game.at("minProperties")==1);
        assert(game.at("additionalProperties").at("required")==nlohmann::json::array({"XPSources"}));
        assert(game.at("additionalProperties").at("additionalProperties")==false);
        assert(!game.at("additionalProperties").at("properties").contains("MaxLevel"));
        assert(game.at("additionalProperties").at("properties").at("XPSources").at("minItems")==1);
        assert(game.at("additionalProperties").at("properties").at("XPSources").at("items")==source);
        assert(properties.at("Perks").at("additionalProperties").at("properties").contains("Video"));
        assert(perkItems.at("properties").contains("Video"));
        assert(!perkItems.at("properties").at("Video").at("anyOf").at(1).at("properties").contains("On"));
        const auto& trigger=properties.at("Perks").at("additionalProperties").at("properties").at("Triggers").at("items");
        assert(trigger.at("anyOf").size()==2 && !trigger.at("properties").contains("XP"));
        assert(trigger.at("properties").at("Action").at("oneOf")[0].at("properties").at("Effect").at("pattern").get<std::string>().ends_with("_C$"));
        // Paths follow SkillDefinitions.h: ObjectPath for references, OwnedObjectPath for Skills/Perks keys and SpellXP.
        const auto& newBody=created.at("additionalProperties");
        const auto& objectPathSchema=newBody.at("properties").at("MenuAfter");
        assert(objectPathSchema.at("minLength")==4 && objectPathSchema.at("pattern").get<std::string>().starts_with("^(?!.*\\.\\.)/"));
        assert(newBody.at("properties").at("Icons").at("properties").at("Icon").at("pattern")==objectPathSchema.at("pattern"));
        assert(perkItems.at("properties").at("Effects").at("items").at("pattern")==objectPathSchema.at("pattern"));
        assert(perkItems.at("properties").at("Recipes").at("uniqueItems")==true);
        assert(newBody.at("properties").at("Template").contains("not"));
        assert(newBody.at("properties").at("XPFromSkills").at("items").at("properties").contains("$Comment"));
        assert(minor.at("properties").at("Bands").at("items").at("properties").contains("$Comment"));
        assert(newBody.at("then").at("properties").at("Perks").at("items").at("properties").at("Level").at("maximum")==99);
        assert(properties.at("Skills").at("propertyNames")==properties.at("Perks").at("propertyNames"));
        assert(properties.at("SpellXP").at("items").at("properties").at("WhileEquipped").at("items")==properties.at("Skills").at("propertyNames"));
        assert(source.at("properties").at("Function").at("minLength")==6);
        assert(game.at("propertyNames").at("not").at("pattern").get<std::string>().find("[Dd][Ee][Pp]")!=std::string::npos);
        assert(properties.at("SpellXP").at("items").at("properties").at("XPEvent").at("properties").at("RowName").at("pattern")=="^[!-~]{1,128}$");
    }
    assert(schemas.contains("events"));
    assert(schemas.contains("quests"));
    {
        const auto& spells=schemas.at("spells");
        assert(spells.at("anyOf").size()==5);
        const auto& props=spells.at("properties");
        assert(props.at("NewSpells").at("maxProperties")==64 && props.at("NewSpells").at("propertyNames").at("pattern")=="^[A-Za-z0-9_]{1,48}$");
        const auto& newSpell=props.at("NewSpells").at("additionalProperties");
        assert(newSpell.at("required")==nlohmann::json::array({"Name"}));
        assert(newSpell.at("not").at("required")==nlohmann::json::array({"OwningPerk","Unlock"}));
        assert(newSpell.at("properties").at("CastType").at("enum").size()==4);
        assert(newSpell.at("properties").at("Unlock").at("required")==nlohmann::json::array({"Skill","Level"}));
        assert(props.at("UtilitySpells").at("additionalProperties").at("minProperties")==1);
        assert(props.at("Combinations").at("items").at("required")==nlohmann::json::array({"Spell1","Spell2","CombinationSpell"}));
        assert(props.at("DetectionFX").at("additionalProperties").at("required")==nlohmann::json::array({"Color"}));
        assert(props.at("RequirementText").at("additionalProperties").at("type")=="string");
    }
    {
        const auto& mounts=schemas.at("mounts");
        assert(mounts.at("anyOf").size()==5);
        const auto& mprops=mounts.at("properties");
        assert(mprops.at("NewMounts").at("maxProperties")==64 && mprops.at("NewMounts").at("propertyNames").at("pattern")=="^[A-Za-z0-9_]{1,48}$");
        assert(mprops.at("NewMounts").at("additionalProperties").at("required")==nlohmann::json::array({"Name"}));
        const auto& mfields=mprops.at("NewMounts").at("additionalProperties").at("properties");
        assert(mfields.contains("SkeletalMesh") && mfields.contains("AnimBP") && mfields.contains("MaterialOverrides") && !mfields.contains("VisualRig") && !mfields.contains("Flight"));
        assert(mprops.at("Mounts").at("maxProperties")==64);
        assert(mprops.at("Categories").at("additionalProperties").at("required")==nlohmann::json::array({"HeaderText"}));
        assert(mprops.at("PlayerComponents").at("maxItems")==32);
    }
    {
        const auto& prayers=schemas.at("prayers");
        assert(prayers.at("anyOf").size()==4);
        const auto& pprops=prayers.at("properties");
        assert(pprops.at("NewPrayers").at("maxProperties")==64 && pprops.at("NewPrayers").at("propertyNames").at("pattern")=="^[A-Za-z0-9_]{1,48}$");
        assert(pprops.at("NewPrayers").at("additionalProperties").at("required")==nlohmann::json::array({"Name"}));
        assert(pprops.at("Prayers").at("additionalProperties").at("minProperties")==1);
        assert(pprops.at("NewGods").at("maxProperties")==32);
        assert(pprops.at("Gods").at("additionalProperties").at("minProperties")==1);
    }
    for(const auto* name:{"abilities","ai","assets","blueprints","buildings","containers","courses","difficulty","effects","emotes","enums","equipment","farming","followers","hooks","journal","loot","mounts","nameplates","niagara","notifications","perks","players","prayers","raw","recipes","regions","runecrafting","skills","spawns","spells","statuseffects","strings","trees","vendors","weaponeffects","weather"}) {
        assert(schemas.contains(name));
        assert(schemas[name]["x-runeschema-coverage"]=="structural");
        assert(schemas[name]["$schema"]=="http://json-schema.org/draft-07/schema#");
    }
    const auto check=[&](auto&& self,const nlohmann::json& node)->void {
        if(node.is_object()) {
            for(const auto* key:{"anyOf","allOf","oneOf"})if(node.contains(key)) {
                if(!node[key].is_array())throw std::runtime_error(std::string("Schema composition is not an array: ")+key+" "+node.dump());
                for(const auto& branch:node[key])assert(branch.is_object() || branch.is_boolean());
            }
            if(node.contains("properties"))for(const auto& value:node["properties"])
                assert(value.is_object() || value.is_boolean());
            for(const auto& value:node)self(self,value);
        }else if(node.is_array())for(const auto& value:node)self(self,value);
    };
    check(check,schemas);
    const auto& location=schemas["quests"]["anyOf"][0]["properties"]["Objective"]["oneOf"][0]["properties"]["Location"];
    assert(location["minItems"]==3 && location["maxItems"]==3);
    assert(location["items"]["minimum"]==-100000000 && location["items"]["maximum"]==100000000);
    assert(schemas["quests"]["anyOf"][1]["items"]["properties"]["Objective"]["oneOf"][0]["properties"]["Location"]==location);
    const auto& objective=schemas["quests"]["anyOf"][0]["properties"]["Objective"]["oneOf"][0];
    const auto& kill=schemas["quests"]["anyOf"][0]["properties"]["Objective"]["oneOf"][1];
    assert(kill["properties"]["Type"]["const"]=="Kill" && !kill["properties"].contains("Item"));
    assert(kill["properties"]["AIClasses"]["uniqueItems"]==true);
    assert(kill["properties"].contains("SpawnID"));
    assert(kill["dependencies"]["SpawnID"]==nlohmann::json::array({"EventID"}));
    const auto& questSchema=schemas["quests"]["anyOf"][0];
    assert(questSchema["properties"]["Region"]["type"]=="string");
    assert(!questSchema["properties"]["Region"].contains("enum"));
    assert(schemas["spawns"]["items"]["properties"].contains("GroundReferenceZ"));
    assert(schemas["spawns"]["items"]["properties"]["GroundMigrationRadius"]["default"]==300);
    assert(schemas["spawns"]["items"]["allOf"][0]["then"]["properties"]["GroundMigrationRadius"]["maximum"]==1000);
    assert(schemas["npc"]["anyOf"][0]["anyOf"][0]["properties"]["GroundClearance"]["required"].size()==2);
    assert(humanEquipment.is_object());
    assert(questSchema["properties"]["ShowInCompletedQuestList"]["default"]==true);
    assert(questSchema["properties"]["HideInQuestList"]["default"]==false);
    assert(questSchema["properties"]["CompletedDescription"]["maxLength"]==2048);
    for(const auto* field:{"SubobjectiveDescription","Hint","QuestDescriptionOverride"}) {
        assert(objective["properties"].contains(field));assert(kill["properties"].contains(field));
    }
    assert(questSchema["properties"]["Stages"]["items"]["properties"]["Objectives"]["items"]["allOf"][0]==questSchema["properties"]["Objective"]);
    {
        // Quests: reference and local ids, text limits, Hidden needs Optional, stage rules, region names, repeat cap.
        assert(questSchema["properties"]["Id"]["maxLength"]==257 && questSchema["properties"]["Title"]["maxLength"]==256);
        assert(questSchema["properties"]["Prerequisites"]["items"]["maxLength"]==257);
        assert(objective["then"]["required"]==nlohmann::json::array({"Optional"}));
        const auto& stage=questSchema["properties"]["Stages"]["items"];
        assert(stage["properties"]["Id"]["not"]["const"]=="__ready" && stage["properties"]["Objectives"].contains("contains"));
        assert(questSchema["allOf"].size()==2 && questSchema["allOf"][0]["then"]["properties"].contains("ResultTiers"));
        assert(questSchema["properties"].contains("Video") && questSchema["properties"].contains("Videos"));
        assert(objective["properties"].contains("Video") && kill["properties"].contains("Video"));
        assert(questSchema["properties"]["Region"]["pattern"].get<std::string>().find("None|MAX")!=std::string::npos);
        assert(questSchema["properties"]["Repeat"]["then"]["required"]==nlohmann::json::array({"MaximumRewardMultiplier"}));
        // Events: the TimeOfDay exclusion sits on both forms (not a stray root "items"), "$" only for Z, reference ids.
        const auto& events=schemas.at("events");
        assert(!events.contains("items"));
        for(const auto& form:{events.at("anyOf").at(0),events.at("anyOf").at(1).at("items")}) {
            assert(form.at("allOf").size()==3 && form.at("properties").at("Id").at("maxLength")==257);
            assert(form.at("properties").contains("Video") && form.at("properties").contains("Videos"));
        }
        const auto& member=events.at("anyOf").at(0).at("properties").at("Waves").at("items").at("items");
        assert(member.at("properties").at("Location").at("items").size()==3 && member.at("properties").at("Location").at("additionalItems")==false);
        assert(member.at("allOf").at(0).at("then").at("not").at("required")==nlohmann::json::array({"GroundOffset"}));
        const auto& action=events.at("anyOf").at(0).at("properties").at("Actions").at("items").at("properties");
        assert(action.at("Emote").at("allOf").size()==2 && action.at("Pose").at("allOf").size()==1);
        assert(events.at("anyOf").at(0).at("properties").at("Messages").at("properties").at("Started").at("minLength")==1);
        // Spawns: object Scale, PowerLevel -1, lifecycle dependencies, type rules, EventOnly AdditionalDrops.
        const auto& spawn=schemas.at("spawns").at("items");
        assert(spawn.at("properties").at("Scale").at("anyOf").at(1).at("type")=="object");
        assert(spawn.at("properties").at("PowerLevel").at("anyOf").at(0).at("const")==-1);
        assert(spawn.at("dependencies").contains("QuestActive") && spawn.at("dependencies").contains("Grid"));
        assert(spawn.at("allOf").size()==6);
        assert(spawn.at("allOf").at(0).at("then").at("properties").contains("AdditionalDrops"));
        // Journal and lore: native UnlockType names, non-blank placement text, AddTo for new entries.
        for(const auto* name:{"journal","lore"}) {
            const auto& entry=schemas.at(name).at("patternProperties");
            assert(entry.at("^[^$]").at("properties").at("UnlockCondition").at("properties").at("UnlockType").at("pattern").get<std::string>().find("NeverUnlock")!=std::string::npos);
            assert(entry.at("^[^$]").at("properties").at("AddTo").at("properties").at("Group").at("then").at("required")==nlohmann::json::array({"DisplayName"}));
            assert(entry.at("^[^$/]").at("then").at("required")==nlohmann::json::array({"AddTo"}));
            assert(entry.at("^[^$]").at("allOf").size()==1);
        }
    }
    assert(questSchema["oneOf"].size()==2);
    assert(questSchema["properties"]["Category"]["enum"]==nlohmann::json::array({"Regular","Story","Task"}));
    assert(questSchema["properties"].contains("TimeOfDay"));
    assert(questSchema["properties"]["Prerequisites"]["uniqueItems"]==true);
    assert(objective["dependencies"]["RadiusMeters"][0]=="Location");
    assert(objective["properties"]["RadiusMeters"]["maximum"]==10000);
    const auto& npcProperties=schemas["npc"]["anyOf"][0]["anyOf"][0]["properties"];
    assert(npcProperties.at("Rotation").at("type")=="object");
    assert(npcProperties.at("Rotation").at("required")==nlohmann::json::array({"Pitch","Yaw","Roll"}));
    const auto& spawnProperties=schemas.at("spawns").at("items").at("properties");
    assert(spawnProperties.at("Building").at("type")=="string");
    assert(schemas["spawns"]["items"]["allOf"][1]["then"]["properties"]["DuplicateRadius"]["exclusiveMinimum"]==0);
    assert(schemas["spawns"]["items"]["allOf"][1]["then"]["properties"]["AllowDeconstruction"]["const"]==true);
    assert(spawnProperties.at("Rotation")==npcProperties.at("Rotation"));
    assert(spawnProperties.at("Location")==npcProperties.at("Location"));
    assert(npcProperties.at("HideMesh").at("type")=="boolean");
    const auto& orb=npcProperties.at("VisualEffect").at("anyOf")[1];
    assert(orb.at("properties").at("Type").at("const")=="Niagara");
    assert(orb.at("properties").at("Parameters").at("maxProperties")==32);
    assert(orb.at("properties").at("LocationOffset").at("required").size()==3);
    const auto& gate=schemas.at("dialogue").at("anyOf")[0].at("properties").at("Nodes").at("additionalProperties").at("properties").at("Choices").at("items").at("properties").at("WhenQuest");
    assert(gate.at("properties").contains("Stage") && gate.at("properties").contains("RepeatReady"));
    const auto& unlock=schemas.at("dialogue").at("anyOf")[0].at("properties").at("Nodes").at("additionalProperties").at("properties").at("Choices").at("items").at("properties").at("RequirementUnlock");
    assert(unlock.at("properties").contains("Quest") && unlock.at("properties").contains("TimeOfDay"));
    const auto& eventMember=schemas.at("events").at("anyOf")[0].at("properties").at("Waves").at("items").at("items");
    assert(eventMember.at("properties").at("GroundToSurface").at("default")==true);
    assert(schemas.at("events").at("anyOf")[0].at("properties").contains("HealthStages"));
    assert(objective.at("properties").contains("ProgressText") && objective.at("properties").contains("AnnounceProgress"));
    const auto& vendorProperties=schemas.at("vendors").at("anyOf")[0].at("anyOf")[0].at("properties");
    assert(vendorProperties.contains("Items") && !vendorProperties.contains("Location") && !vendorProperties.contains("Actor"));
    assert(vendorProperties.at("Repairable").at("default")==false);
    assert(vendorProperties.at("Masterworkable").at("default")==false);
    assert(vendorProperties.contains("CategoryRules"));
    assert(vendorProperties.at("VendorHeaderImage").at("default")=="/Game/Art/UI/Craft/T_DeathShop_Banner.T_DeathShop_Banner");
    const auto& placement=schemas["journal"]["patternProperties"]["^[^$]"]["properties"]["AddTo"];
    assert(placement["oneOf"].size()==2 && placement["properties"].contains("Section")
        && placement["properties"].contains("Category") && placement["properties"].contains("Group"));
    const auto& eventVisual=schemas.at("spawns").at("items").at("allOf")[0].at("then").at("properties").at("VisualEffect");
    assert(eventVisual.at("properties").at("Type").at("const")=="Ghost Glow");
    assert(npcProperties.at("Map").at("properties").at("ShowName").at("default")==true);
    assert(!npcProperties.at("OverheadIcon").at("properties").contains("ShowName"));
    const auto& playerProperties=schemas.at("players").at("items").at("anyOf")[0].at("properties");
    assert(playerProperties.at("Nameplate").at("properties").contains("Events"));
    assert(playerProperties.at("Nameplate").at("properties").at("Events").at("maxItems")==64);
    const auto& nameplate=playerProperties.at("Nameplate");
    assert(nameplate.at("properties").at("States").at("patternProperties").at("^[^$]").at("properties").contains("While"));
    assert(nameplate.at("properties").contains("SkillXP"));
    assert(nameplate.at("properties").at("Events").at("items").at("properties").contains("Action"));
    {
        // Nameplates and players follow PlayerRules: state names, Icon or Native, activity paths, multipliers, appearance rows.
        const auto& states=nameplate.at("properties").at("States");
        assert(states.at("propertyNames").at("pattern")=="^[A-Za-z0-9_]{1,64}$");
        assert(states.at("patternProperties").at("^[^$]").at("anyOf").size()==2);
        assert(nameplate.at("properties").at("SkillXP").at("additionalProperties").at("not").at("const")=="Dead");
        assert(playerProperties.at("HealthMultiplier").at("minimum")==0.1 && playerProperties.at("RunSpeedMultiplier").at("maximum")==10);
        assert(playerProperties.at("Attributes").at("additionalProperties").at("properties").at("Set").at("maximum")==1000000);
        const auto& row=playerProperties.at("Appearance").at("properties").at("HairPreset").at("anyOf").at(1);
        assert(row.at("anyOf").size()==3 && !row.contains("required") && row.at("properties").contains("Name"));
        assert(schemas.at("players").at("items").at("anyOf")[0].at("allOf").size()==5);
        assert(playerProperties.at("VisualEffect").at("properties").at("Target").at("enum").size()==2);
        // NPCs: LorePresentation, object Scale, Human-only HideWeapon, Prop-only HideMesh, concrete DialoguePose.
        assert(npcProperties.at("LorePresentation").at("additionalProperties")==false);
        assert(npcProperties.at("Scale").at("anyOf").size()==3);
        assert(npcProperties.at("Id").at("maxLength")==128 && npcProperties.contains("Multiplayer"));
        assert(npcProperties.at("DialoguePose").at("not").at("properties").at("Preset").at("const")=="Equipment");
        assert(npcProperties.at("VisualEffect").at("anyOf")[0].contains("not"));
        // Dialogue: references, ungated fallback choice, Quest/Event cannot open a store, full Niagara effect.
        const auto& dialogue=schemas.at("dialogue").at("anyOf")[0].at("properties");
        assert(dialogue.at("Id").at("maxLength")==257 && dialogue.at("Nodes").contains("propertyNames"));
        const auto& node=dialogue.at("Nodes").at("additionalProperties");
        assert(node.at("properties").at("Choices").contains("contains"));
        assert(node.at("properties").at("Choices").at("items").at("properties").at("VisualEffect").at("properties").at("Effect")==npcProperties.at("VisualEffect").at("anyOf")[1]);
        // Vendors: store offers and category rule gates.
        const auto& offers=vendorProperties.at("Items");
        assert(offers.at("maxItems")==128 && offers.at("items").at("required")==nlohmann::json::array({"Item","Currency","Price"}));
        assert(vendorProperties.at("CategoryRules").at("items").at("anyOf").size()==5);
    }
    assert(schemas.at("effects").at("x-runeschema-definition-id")=="ModName:Category/Id");
    assert(schemas.at("effects").at("x-runeschema-reference-forms").size()==2);
    {
        // Effects and Niagara: top-level $Comment, definition-id keys, the loaders' path and range checks.
        const auto& effects=schemas.at("effects");
        assert(effects.at("properties").contains("$Comment") && effects.at("propertyNames").at("anyOf").size()==2);
        assert(effects.at("patternProperties").at("^[^$]").at("properties").at("Class").at("pattern")=="^/[\\s\\S]*\\.[\\s\\S]*_C$");
        const auto& niagara=schemas.at("niagara");
        assert(niagara.at("additionalProperties")==false && niagara.at("propertyNames")==effects.at("propertyNames"));
        const auto& body=niagara.at("patternProperties").at("^[^$]").at("properties");
        assert(body.at("Definition")==false && body.at("Type").at("const")=="Niagara");
        assert(body.at("TimeOfDay").at("enum").size()==4 && body.at("Target").at("enum").size()==5);
        assert(body.at("Socket").at("maxLength")==128 && body.at("LocationOffset").at("properties").at("X").at("maximum")==100000);
        assert(body.at("Parameters").at("propertyNames").at("maxLength")==128 && body.at("Emitters").at("propertyNames").at("maxLength")==96);
        // Raw: table maps, $Patch envelopes, registry/customization documents and nested arrays; null rows; row directives.
        const auto& raw=schemas.at("raw");
        assert(raw.at("anyOf").size()==5 && raw.at("anyOf").at(4).at("items").at("$ref")=="#");
        assert(raw.at("anyOf").at(1).at("required")==nlohmann::json::array({"$Patch","$Target"}));
        assert(raw.at("anyOf").at(2).at("properties").at("schema").at("const")=="runeschema.registry-patch/v1");
        assert(raw.at("anyOf").at(3).at("properties").at("schema").at("const")=="runeschema.character-customization/v1");
        const auto& definitions=raw.at("definitions");
        assert(definitions.at("table").at("properties").at("Rows")==false);
        assert(definitions.at("table").at("additionalProperties").at("anyOf").at(0).at("type")=="null");
        assert(definitions.at("row").at("properties").at("$Filters").at("items").at("required")==nlohmann::json::array({"FieldName","Operation"}));
        assert(definitions.at("row").at("properties").at("$Filters").at("items").at("properties").at("Operation").at("enum").size()==14);
        assert(definitions.at("row").at("properties").at("$PatchOnly").at("type")=="boolean");
        // Enums and strings.
        assert(schemas.at("enums").at("properties").at("ESkill")==false);
        assert(schemas.at("enums").at("patternProperties").at("^[^$]").at("items").at("pattern")=="^[^:]*$");
        assert(schemas.at("strings").at("propertyNames").at("minLength")==1);
    }
    assert(schemas.at("equipment").at("additionalProperties")==false);
    assert(schemas.at("equipment").at("properties").contains("GrantedEffects"));
    assert(schemas.at("equipment").at("properties").contains("Items"));
    const auto& itemProperties=schemas.at("equipment").at("properties").at("Items")
        .at("additionalProperties").at("properties").at("Properties");
    assert(itemProperties.at("type")=="object" && itemProperties.at("maxProperties")==128);
    {
        // Equipment follows EquipmentRules: Clear takes no effects, Replace/Append need 1..64, any canonical effect id.
        const auto& equipment=schemas.at("equipment").at("properties");
        const auto& effectRule=equipment.at("GrantedEffects").at("additionalProperties");
        assert(!effectRule.at("properties").at("Effects").contains("minItems"));
        assert(effectRule.at("then").at("properties").at("Effects").at("maxItems")==0);
        assert(effectRule.at("else").at("required")==nlohmann::json::array({"Effects"}));
        assert(effectRule.at("properties").at("Effects").at("items").at("anyOf").size()==2);
        assert(equipment.at("ShadowveilWearables").at("additionalProperties").at("anyOf").at(1).at("properties").at("PreserveOn").at("maxItems")==5);
        for(const auto* key:{"SurgeEvadeLegs","ShadowveilWearables","ShadowveilAttackEvadeWearables"})
            assert(equipment.at(key).at("propertyNames").at("maxLength")==512);
        const auto& ammoFamilyProps=equipment.at("AmmoFamilies").at("additionalProperties").at("properties");
        const auto& weapons=ammoFamilyProps.at("Weapons");
        assert(weapons.at("items").at("maxLength")==512 && !weapons.contains("uniqueItems"));
        assert(ammoFamilyProps.at("Ammo").at("items").at("maxLength")==512);
        assert(ammoFamilyProps.at("AmmoType").at("enum").size()==6);
        assert(equipment.contains("MagicAmmo") && equipment.contains("GameplayTags"));
        assert(equipment.at("MagicAmmo").at("additionalProperties").at("anyOf").size()==5);
    }
    const auto& processing=schemas.at("buildings").at("anyOf").at(0).at("anyOf").at(0)
        .at("patternProperties").at("^[^$]")
        .at("properties").at("Overrides").at("properties").at("Processing").at("properties");
    assert(processing.contains("AcceptedFuels") && processing.contains("StartingFuelItem")
        && processing.contains("MaxFuelSlots") && processing.contains("AutoStartProcess"));
    const auto& buildingOverrides=schemas.at("buildings").at("anyOf").at(0).at("anyOf").at(0)
        .at("patternProperties").at("^[^$]").at("properties").at("Overrides").at("properties");
    const auto& buildingPlacementFields=buildingOverrides.at("Placement").at("properties");
    assert(buildingPlacementFields.contains("bCanOnlyBeSnapped")
        && buildingPlacementFields.contains("AcceptedPhysicalSurfaces")
        && buildingPlacementFields.contains("RegionBlockList")
        && buildingPlacementFields.contains("SnappingModeOverride"));
    assert(buildingOverrides.at("Stability").at("properties").contains("HorizontalLoss"));
    assert(buildingOverrides.at("DerivedData").at("properties").contains("PlacementZOffset"));
    assert(buildingOverrides.at("Shelter").at("properties").contains("RoofRays"));
    assert(buildingOverrides.at("Health").at("properties").contains("MaxHealth"));
    assert(buildingOverrides.at("Snapping").at("properties").contains("SnappingRadius"));
    assert(schemas.at("assets").dump().find("\"$declaration\"")==std::string::npos);
    assert(schemas.at("journal").dump().find("\"$declaration\"")==std::string::npos);
    assert(schemas.at("lore").dump().find("\"$declaration\"")==std::string::npos);
    assert(schemas.at("quests").at("anyOf").size()==2);
    const auto& recipePlacement=schemas.at("recipes").at("patternProperties").at("^[^$]")
        .at("properties").at("AddTo").at("items");
    assert(schemas.at("recipes").at("patternProperties").at("^[^$]").at("properties")
        .at("PersistenceID").at("pattern")=="^[A-Za-z0-9_-]{21}[AQgw]$");
    assert(recipePlacement.at("properties").contains("Table"));
    assert(recipePlacement.at("properties").contains("DataTable"));
    assert(recipePlacement.at("allOf").at(0).at("oneOf").size()==2);
    assert(recipePlacement.at("allOf").at(1).at("oneOf").size()==2);
    assert(recipePlacement.at("properties").at("Category").at("description").get<std::string>().find("crafting stations")!=std::string::npos);
    assert(recipePlacement.at("properties").at("Array").at("description").get<std::string>().find("processing-station")!=std::string::npos);
    {
        // Recipes: Discovery, store offers, $Patch envelopes and reserved generated identities.
        const auto& recipe=schemas.at("recipes").at("patternProperties").at("^[^$]");
        assert(recipe.at("properties").at("Discovery").at("oneOf").size()==3);
        assert(recipe.at("dependencies").contains("Discovery"));
        assert(recipePlacement.at("dependencies").at("Replaces")==nlohmann::json::array({"Array"}));
        assert(recipe.at("allOf").size()==2);
        assert(recipe.at("allOf").at(0).at("then").at("required")==nlohmann::json::array({"Item","Currency","Price"}));
        assert(recipe.at("allOf").at(0).at("then").at("properties").at("Category").at("maxLength")==128);
        assert(recipe.at("allOf").at(1).at("then").at("required")==nlohmann::json::array({"$Patch","$Target"}));
        assert(recipe.at("properties").at("RuneSchemaVendors").at("items").at("maxLength")==257);
        assert(schemas.at("recipes").at("propertyNames").at("not").at("pattern")=="^RS(?:Vendor|Merchant)_");
        // Buildings: patch $Target fields, managed Properties, AcceptedFuels Clear with [], Base Builder imports.
        const auto& buildings=schemas.at("buildings").at("anyOf").at(0).at("anyOf");
        assert(buildings.size()==3);
        assert(buildings.at(1).at("properties").at("$Target").at("additionalProperties")==false);
        assert(buildings.at(2).at("properties").at("schema").at("const")=="rsdwtools.buildings.v1");
        const auto& definition=buildings.at(0).at("patternProperties").at("^[^$]").at("properties");
        assert(definition.at("Properties").at("not").at("anyOf").size()==4);
        assert(!definition.at("Requirements").contains("maxItems"));
        const auto& fuels=definition.at("Overrides").at("properties").at("Processing").at("properties").at("AcceptedFuels");
        assert(fuels.at("oneOf").at(0).at("properties").at("Items").at("maxItems")==0 && !fuels.at("properties").at("Items").contains("minItems"));
        // Courses: the documented course format and $Patch.
        const auto& courses=schemas.at("courses").at("anyOf");
        assert(courses.size()==3 && courses.at(0).at("required")==nlohmann::json::array({"Id","StarterLocation","Orbs"}));
        assert(courses.at(0).at("properties").at("StarterLocation").at("type")=="object");
        assert(courses.at(0).at("properties").at("Orbs").at("minItems")==1);
        assert(courses.at(1).at("properties").at("$Target").at("not").at("required")==nlohmann::json::array({"Id"}));
    }
    const auto& spheres=schemas.at("assets").at("patternProperties").at("^(?!(?:RuneSchema|Modded|schema|modId|profile|priority|patches)$)[^$]").at("properties").at("$DominionSpheres");
    assert(spheres.at("minProperties")==1 && spheres.at("maxProperties")==32);
    assert(spheres.at("additionalProperties").at("properties").at("Radius").at("maximum")==100000);
    assert(spheres.at("additionalProperties").at("additionalProperties")==false);
    {
        // Assets: the directives the field loop skips, the $Patch envelope, $Clone identity and registry-patch documents.
        const auto& asset=schemas.at("assets").at("patternProperties").at("^(?!(?:RuneSchema|Modded|schema|modId|profile|priority|patches)$)[^$]");
        for(const auto* directive:{"$Append","$InheritEquipmentStats","$ImpModule","$ImpPolicy","$ImpRemap","$ImpConflict","$ImpAtomic","$ImpDry","$ImpVerbose","$ImpExternal","$Operations"})
            assert(asset.at("properties").contains(directive));
        assert(asset.at("dependencies").at("$ImpPolicy")==nlohmann::json::array({"$ImpModule"}));
        assert(asset.at("dependencies").at("$Clone").at("required")==nlohmann::json::array({"InternalName","PersistenceID"}));
        assert(asset.at("then").at("required")==nlohmann::json::array({"$Patch","$Target"}) && asset.at("then").at("additionalProperties")==false);
        assert(asset.at("properties").at("$VisualEffect").at("type")==nlohmann::json::array({"object","null"}));
        assert(asset.at("properties").at("$VisualEffect").at("properties").at("Target").at("const")=="ItemMesh");
        assert(asset.at("properties").at("$clone")==false && asset.at("propertyNames").at("anyOf").size()==2);
        assert(schemas.at("assets").at("properties").at("schema").at("const")=="runeschema.registry-patch/v1");
        assert(schemas.at("assets").at("dependencies").at("schema")==nlohmann::json::array({"modId","patches"}));
        // Blueprints: document and entry $Patch envelopes, $Append, $VisualEffect, $RuntimeWidget and $RuntimeUI.
        const auto& blueprints=schemas.at("blueprints");
        assert(blueprints.at("anyOf").size()==2 && blueprints.at("anyOf").at(1).at("items").at("$ref")=="#");
        const auto& document=blueprints.at("anyOf").at(0);
        assert(document.at("then").at("required")==nlohmann::json::array({"$Patch","$Target"}));
        const auto& entry=document.at("else").at("patternProperties").at("^[^$]");
        assert(entry.at("then").at("properties").contains("$RuntimeUI"));
        const auto& body=entry.at("else").at("properties");
        assert(body.contains("$Append") && body.contains("$VisualEffect") && body.contains("$RuntimeWidget"));
        assert(body.at("$RuntimeUI").at("patternProperties").at("^[A-Za-z0-9_]{1,64}$").at("required")==nlohmann::json::array({"Root"}));
        assert(body.at("$RuntimeUI").at("patternProperties").at("^[A-Za-z0-9_]{1,64}$").at("properties").at("ZOrder").at("default")==95);
        // Regions: stackable landmass MapLayer, $MainlandAttachment.Layer, and Atlas/Layer mutual exclusion.
        const auto& regionEntry=schemas.at("regions").at("patternProperties").at("^[A-Za-z0-9_.-]{1,64}$");
        assert(regionEntry.at("properties").contains("MapLayer"));
        assert(regionEntry.at("properties").at("MapLayer").at("required")==nlohmann::json::array({"Texture"}));
        const auto& mainlandAttachment=regionEntry.at("properties").at("$MainlandAttachment");
        assert(mainlandAttachment.at("properties").contains("Layer") && mainlandAttachment.at("properties").at("Layer")==regionEntry.at("properties").at("MapLayer"));
        assert(regionEntry.at("not").at("anyOf").size()==2);
    }
    if(argc==2) {
        std::filesystem::create_directories(argv[1]);
        for(const auto& [name,schema]:schemas.items()) {
            std::ofstream file(std::filesystem::path(argv[1])/(name+".schema.json"));
            file<<schema.dump(2);file.flush();assert(file.good());
        }
    }
    return 0;
}
int main(int argc,char** argv) {try{return RunLoaderSchemas(argc,argv);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
