#pragma once
#include "Core/NativeDataFamilies.h"
#include <nlohmann/json.hpp>
#include "Generator/LoaderCapabilities.h"
#include "Loader/HumanNpc.h"
namespace PS::JsonSchemaGenerator {
// Structural authoring contracts; reflected asset fields remain open-ended.
inline nlohmann::json LoaderSchemas() {
    using nlohmann::json;
    const json object={{"type","object"}};
    const json text={{"type","string"}};
    const json textList={{"type","array"},{"items",text}};
    const json record={{"type","object"},{"additionalProperties",true}};
    const json patch={{"type","object"},{"required",{"$Patch","$Target"}},
        {"properties",{{"$Patch",text},{"$Target",object}}}};
    const auto map=[&](const json& value) {return json{{"type","object"},
        {"patternProperties",{{"^[^$]",value}}},{"additionalProperties",true}};};
    const auto many=[&](const json& item) {return json{{"anyOf",{item,{{"type","array"},{"items",item}}}}};};
    const json number={{"type","number"}};
    const json placementRotator={{"type","object"},{"additionalProperties",false},{"required",{"Pitch","Yaw","Roll"}},
        {"properties",{{"Pitch",number},{"Yaw",number},{"Roll",number}}},
        {"description","Unreal rotator in degrees. Use the named Pitch, Yaw and Roll fields."}};
    // Dialogue::Reference ([Mod:]Id, 257 at most) and Dialogue::Id (local id), shared by dialogue, quests, events, spawns and NPCs.
    const json reference={{"type","string"},{"minLength",1},{"maxLength",257},{"pattern",R"(^(?:[^:\r\n\t]{1,128}:)?[^:\r\n\t ]{1,128}$)"}};
    const json localId={{"type","string"},{"minLength",1},{"maxLength",128},{"pattern",R"(^[^:\r\n\t ]{1,128}$)"}};
    const json cookedVideoPath={{"type","string"},{"minLength",4},{"maxLength",1024},
        {"pattern",R"(^/(?!.*\.\.)(?!.*//)[^.\x00-\x20\x7f\\:]+/[^/.\x00-\x20\x7f\\:]+\.[^/.\x00-\x20\x7f\\:]+$)"},
        {"description","Cooked UBinkMediaPlayer object path (e.g. /MyMod/Videos/BM_Spell.BM_Spell or a vanilla /Game/... asset)."}};
    const json modBk2Path={{"type","string"},{"minLength",5},{"maxLength",260},
        {"pattern",R"(^(?![/\\])(?!.*(?:^|[/\\])\.\.(?:$|[/\\]))[^:\x00-\x1f\x7f<>\"|?*]+\.[Bb][Kk]2$)"},
        {"description","Mod-relative .bk2 video path (e.g. videos/clip.bk2) resolved inside the mod folder without UE cooking. Optional _<lang>.srt subtitles beside the .bk2 are loaded automatically by Bink."}};
    const json videoPath={{"anyOf",{cookedVideoPath,modBk2Path}},
        {"description","Cooked UBinkMediaPlayer asset path (/Mount/Path/Asset.Asset) or mod-relative .bk2 file path (e.g. videos/clip.bk2)."}};
    const auto videoSpec=[&](const std::vector<std::string>& triggers,const std::string& defaultTrigger,bool defaultLooping,const char* defaultSound,const char* description) {
        json obj={{"type","object"},{"additionalProperties",false},{"required",{"Path"}},
            {"properties",{
                {"Path",videoPath},
                {"Text",{{"type","string"},{"maxLength",512},{"description","Optional caption/tutorial text shown with the native video notification."}}},
                {"Looping",{{"type","boolean"},{"default",defaultLooping},{"description","Loop playback continuously (for runtime mod-local .bk2 files)."}}},
                {"Sound",{{"enum",{"None","Simple"}},{"default",defaultSound},{"description","Audio track mode for runtime mod-local .bk2 files: None for silent clips/GIF conversions, Simple for standard audio."}}},
                {"$Comment",text}}}};
        if(!triggers.empty()) obj["properties"]["On"]={{"enum",triggers},{"default",defaultTrigger},{"description","Trigger event that presents this video."}};
        return json{{"anyOf",{videoPath,obj}},{"description",description}};
    };
    json result=json::object();
    for(const auto* name:{"assets","journal","lore"}) result[name]=map(record);
    for (const auto* name : {"journal", "lore"}) {
        auto& entry = result[name]["patternProperties"]["^[^$]"];
        auto& fields = entry["properties"];
        fields["Type"]={{"enum",{"Lore","People","Place","Treasure","World","Recipe"}},{"default","Lore"}};
        const json localizedText={{"type",{"string","object"}}};
        fields["DisplayName"]=localizedText;
        fields["Image"]={{"type",{"string","object","null"}},{"description","Cooked image reference using the native Image field. The asset must load and match the live property class."}};
        fields["PageDescriptions"]={{"type","array"},{"items",{{"type","object"},{"properties",{{"Description",localizedText}}},{"additionalProperties",true}}}};
        fields["Unlock"]={{"type","boolean"},{"description","Request immediate journal discovery, not a crafting-recipe grant. If omitted, runtime-created entries default to true unless UnlockOnAcquire or UnlockCondition is present; declared cooked entries default to false. False does not revoke previous discovery."}};
        fields["UnlockOnAcquire"]={{"type","boolean"},{"default",false},{"description","Unlock this entry when the owning player first receives its ItemData. If Unlock is omitted, acquisition mode suppresses the normal automatic unlock. Unlock delivery uses the active native journal/lore path; Safe Clean removes orphaned RuneSchema identities when supplying content is removed."}};
        // Trigger references (JournalUnlockCondition::Validate): no "..", whitespace, control characters or backslashes.
        const json unlockPath={{"type","string"},{"maxLength",1024},{"pattern",R"(^/(?!.*\.\.)[^\x00-\x20\x7f\\]*$)"}};
        fields["UnlockCondition"]={{"type","object"},{"required",{"UnlockType"}},
            {"description","Native Dominion discovery condition. RuneSchema validates known trigger references and writes the reflected struct; in-game event indexing and persistence require runtime verification."},
            {"properties",{{"UnlockType",{{"type","string"},{"minLength",1},
                    {"pattern","^(?:EJournalEntryUnlockType::)?(?:PlayerStart|ItemFirstPickup|RecipeUnlocked|Interaction|AIKill|RegionUnlocked|Manual|NeverUnlock)$"}}},
                {"UnlockingItemData",unlockPath},
                {"UnlockingRecipe",unlockPath},
                {"UnlockingInteractionActor",unlockPath},
                {"AIData",unlockPath},
                {"RegionID",{{"type","integer"}}},
                {"MapRegion",{{"type","string"},{"pattern","^/"}}},
                {"Region",{{"type","string"},{"minLength",1},{"maxLength",128},
                    {"description","Optional /regions reference (Owner/Id, Id, RegionTag, or Title). Automatically populates MapRegion and RegionID from the registered region."}}}}},
            {"allOf",{
                json{{"if",{{"properties",{{"UnlockType",{{"pattern","(^|::)ItemFirstPickup$"}}}}}}},{"then",{{"required",{"UnlockingItemData"}}}}},
                json{{"if",{{"properties",{{"UnlockType",{{"pattern","(^|::)RecipeUnlocked$"}}}}}}},{"then",{{"required",{"UnlockingRecipe"}}}}},
                json{{"if",{{"properties",{{"UnlockType",{{"pattern","(^|::)Interaction$"}}}}}}},{"then",{{"required",{"UnlockingInteractionActor"}}}}},
                json{{"if",{{"properties",{{"UnlockType",{{"pattern","(^|::)AIKill$"}}}}}}},{"then",{{"required",{"AIData"}}}}}}}};
        fields["RecipeData"]={{"type",{"string","object"}},{"description","Required for Recipe entries; full asset path or unique loaded recipe name."}};
        fields["ItemData"]={{"type",{"string","object"}},{"description","Recipe output item. Inferred only when ItemsCreated has one distinct item."}};
        fields["StationTableRowHandle"]={{"type","object"},{"required",{"DataTable","RowName"}},{"properties",{{"DataTable",text},{"RowName",text}}},{"additionalProperties",false}};
        // JournalPlacement::RequiredString: present, a string, not empty or whitespace-only.
        const json placementText={{"type","string"},{"minLength",1},{"pattern","[^ \\t\\r\\n]"}};
        const json group={{"type","object"},{"required",{"Id"}},{"additionalProperties",false},
            {"properties",{{"Id",placementText},{"DisplayName",placementText},{"CreateIfMissing",{{"type","boolean"},{"default",false}}}}},
            {"if",{{"required",{"CreateIfMissing"}},{"properties",{{"CreateIfMissing",{{"const",true}}}}}}},{"then",{{"required",{"DisplayName"}}}}};
        json subCategory=placementText;subCategory["description"]="Full cooked JournalSubCategoryData path or an unambiguous loaded category name.";
        json section=placementText;section["description"]="Friendly native section name, used with Category.";
        json category=placementText;category["description"]="Friendly native category name, used with Section.";
        fields["AddTo"]={{"type","object"},{"additionalProperties",false},
            {"oneOf",{json{{"required",{"SubCategory"}},{"not",{{"anyOf",{json{{"required",{"Section"}}},json{{"required",{"Category"}}}}}}}},
                json{{"required",{"Section","Category"}},{"not",{{"required",{"SubCategory"}}}}}}},
            {"properties",{{"SubCategory",subCategory},
                {"Section",section},
                {"Category",category},
                {"Key",placementText},{"Group",group}}},
            {"description","Place into any loaded native subcategory. For categories that support groups, Group.CreateIfMissing creates a mod-owned visible category within that native section."}};
        fields["PersistenceID"]={{"type","string"},{"pattern","^[A-Za-z0-9_-]{21}[AQgw]$"}};
        fields["InternalName"]=text;
        entry["allOf"].push_back({{"if",{{"required",{"UnlockOnAcquire"}},{"properties",{{"UnlockOnAcquire",{{"const",true}}}}}}},
            {"then",{{"required",{"ItemData"}},{"properties",{{"ItemData",{{"type","string"}}}}}}}});
        // New entries (keys that are not cooked "/..." paths) need AddTo unless the body is a $Patch envelope.
        result[name]["patternProperties"]["^[^$/]"]={{"if",{{"not",{{"required",{"$Patch"}}}}}},{"then",{{"required",{"AddTo"}}}}};
    }
    result["lore"]["patternProperties"]["^[^$]"]["properties"]["Type"]={{"const","Lore"},{"default","Lore"}};
    json recipe=record;
    const json recipePlacement={{"type","object"},{"additionalProperties",false},{"required",{"Row"}},
        {"allOf",{
            json{{"oneOf",{
                json{{"required",{"Table"}},{"not",{{"required",{"DataTable"}}}}},
                json{{"required",{"DataTable"}},{"not",{{"required",{"Table"}}}}}
            }}},
            json{{"oneOf",{
                json{{"required",{"Array"}},{"not",{{"required",{"Category"}}}}},
                json{{"required",{"Category"}},{"not",{{"required",{"Array"}}}}}
            }}}
        }},
        {"properties",{
            {"Table",{{"type","string"},{"minLength",1},{"description","Legacy DataTable object-name lookup. Retained for vanilla tables and existing definitions; use DataTable for a custom cooked table."}}},
            {"DataTable",{{"type","string"},{"pattern","^/[^\\r\\n\\t]+\\.[^\\r\\n\\t]+$"},{"description","Exact cooked DataTable object path, for example /Game/MyMod/Data/DT_MyStation.DT_MyStation. The asset is loaded on demand and also matched when serialized later."}}},
            {"Row",{{"type","string"},{"minLength",1}}},
            {"Array",{{"type","string"},{"minLength",1},{"description","Direct RecipeData object-array field on the selected row. Dragonwilds processing-station rows use Recipes. RuneSchema gives authored recipes a stable runtime identity and admits registered /assets clone outputs only when their PersistenceID and retained lifetime are verified."}}},
            {"Category",{{"type","string"},{"minLength",1},{"description","LabeledRecipes category label used by native crafting stations and merchants."}}},
            {"Replaces",{{"type","string"},{"minLength",1},{"description","Optional existing recipe name to replace in Array instead of appending."}}}
        }},
        {"dependencies",{{"Replaces",{"Array"}}}}};
    recipe["properties"]["AddTo"]={{"type","array"},{"minItems",1},{"maxItems",128},{"items",recipePlacement},{"description","Place this recipe into station rows or merchant categories. Use exactly one of Table (legacy short name) or DataTable (exact cooked asset path)."}};
    recipe["properties"]["Unlock"]={{"type","boolean"},{"default",false},{"description","Opt into automatic grants. False does not revoke learned recipes; AddTo alone never grants them."}};
    recipe["properties"]["PersistenceID"]={{"type","string"},{"pattern","^[A-Za-z0-9_-]{21}[AQgw]$"},{"description","Optional canonical save identity for a newly authored recipe. When omitted, RuneSchema derives a stable ID from the owning mod and recipe key. It is verified and recorded in SafeSave after registration."}};
    recipe["properties"]["VendorID"]={{"type","string"},{"minLength",1},{"description","Contribute a store offer using a local store Id or Mod:Id. Requires Item, Currency and Price; permits Count and Category. Cannot be combined with ordinary recipe properties or Unlock. Restart required."}};
    recipe["properties"]["Order"]={{"type","integer"},{"minimum",0},{"maximum",1000000},{"description","Optional sort position within the offer Category for RuneSchema and vanilla vendors. Lower numbers appear first; equal/missing positions retain source order."}};
    recipe["properties"]["RuneSchemaVendors"]={{"type","array"},{"maxItems",128},{"items",{{"type","string"},{"minLength",1}}},{"description","Local store IDs or Mod:Id. Duplicate references collapse. Can be combined with VanillaVendors and legacy VendorID. Restart required."}};
    recipe["properties"]["VanillaVendors"]={{"type","array"},{"maxItems",128},{"items",{{"type","object"},{"required",{"Table","Row"}},{"additionalProperties",false},{"properties",{{"Table",{{"type","string"},{"minLength",1}}},{"Row",{{"type","string"},{"minLength",1}}}}}}},{"description","Native merchant Table object name and Row. Appends to the offer Category, never replaces native offers. Duplicate targets collapse."}};
    // Store references (NpcCatalog::Reference / VanillaTargets) and offer fields (VendorOffers).
    const json storeReference={{"type","string"},{"minLength",1},{"maxLength",257},{"pattern",R"(^(?:[^:\r\n\t]{1,128}:)?[^:\s]{1,128}$)"}};
    recipe["properties"]["VendorID"]["pattern"]=storeReference["pattern"];
    recipe["properties"]["VendorID"]["maxLength"]=257;
    recipe["properties"]["RuneSchemaVendors"]["items"]=storeReference;
    recipe["properties"]["VanillaVendors"]["items"]["properties"]["Table"]={{"type","string"},{"minLength",1},{"maxLength",256},{"pattern",R"(^[^/\\.\r\n\t]+$)"}};
    recipe["properties"]["VanillaVendors"]["items"]["properties"]["Row"]={{"type","string"},{"minLength",1},{"maxLength",128},{"pattern",R"(^[^\r\n\t]+$)"}};
    const json offerPath={{"type","string"},{"minLength",2},{"maxLength",1024},{"pattern",R"(^/[^\r\n\t]*$)"}};
    recipe["properties"]["Properties"]={{"type","object"},{"additionalProperties",true},{"description","Reflected RecipeData fields. When present, only these are applied; top-level reflected keys are ignored."}};
    // Discovery (RecipeDiscovery.h): Native, one operand, or All/Any of one or two operands.
    const json discoveryPath={{"type","string"},{"maxLength",1024},
        {"pattern",R"(^/(?!Script/|Engine/)[^\x00-\x20\x7f\\,\[\]]*/[^\x00-\x20\x7f\\,\[\]/]*\.[^\x00-\x20\x7f\\,\[\]./]+$)"},{"not",{{"pattern",R"(\.\.)"}}}};
    const json discoveryPaths={{"type","array"},{"minItems",1},{"maxItems",64},{"uniqueItems",true},{"items",discoveryPath}};
    json discoveryOperand={{"type","object"},{"minProperties",1},{"maxProperties",1},{"additionalProperties",false}};
    discoveryOperand["properties"]={{"AllItems",discoveryPaths},{"AnyItems",discoveryPaths},{"AllActors",discoveryPaths},{"AnyActors",discoveryPaths}};
    discoveryOperand["properties"]["SkillLevel"]={{"type","object"},{"additionalProperties",false},{"required",{"Skill","Level"}},
        {"properties",{{"Skill",discoveryPath},{"Level",{{"type","integer"},{"minimum",1},{"maximum",100000}}}}}};
    const json discoveryOperands={{"type","array"},{"minItems",1},{"maxItems",2},{"items",discoveryOperand}};
    json discoveryGroup={{"type","object"},{"additionalProperties",false},{"properties",{{"All",discoveryOperands},{"Any",discoveryOperands}}}};
    discoveryGroup["oneOf"]=json::array({json{{"required",{"All"}}},json{{"required",{"Any"}}}});
    recipe["properties"]["Discovery"]={{"description","Native recipe discovery compiled to ProgressionBundleRow queries; see recipe-discovery.schema.json. Not with Unlock:true or store offers. Restart required."}};
    recipe["properties"]["Discovery"]["oneOf"]=json::array({json{{"const","Native"}},discoveryOperand,discoveryGroup});
    recipe["dependencies"]["Discovery"]={{"not",{{"required",{"Unlock"}},{"properties",{{"Unlock",{{"const",true}}}}}}}};
    // Store offers (NpcCatalog::ParseStoreOffer) accept only offer keys and need a merchant target, Item, Currency and Price.
    json storeOffer={{"required",{"Item","Currency","Price"}},
        {"propertyNames",{{"enum",{"VendorID","RuneSchemaVendors","VanillaVendors","Item","Currency","Price","Count","Category","Order"}}}}};
    storeOffer["anyOf"]=json::array({json{{"required",{"VendorID"}}},json{{"required",{"RuneSchemaVendors"}},{"properties",{{"RuneSchemaVendors",{{"minItems",1}}}}}},
        json{{"required",{"VanillaVendors"}},{"properties",{{"VanillaVendors",{{"minItems",1}}}}}}});
    storeOffer["properties"]["Item"]=offerPath;
    storeOffer["properties"]["Item"]["description"]="The item sold.";
    storeOffer["properties"]["Currency"]=offerPath;
    storeOffer["properties"]["Currency"]["description"]="The item paid with.";
    storeOffer["properties"]["Price"]={{"type","integer"},{"minimum",0},{"maximum",2147483647}};
    storeOffer["properties"]["Count"]={{"type","integer"},{"minimum",1},{"maximum",2147483647},{"default",1}};
    storeOffer["properties"]["Category"]={{"type","string"},{"minLength",1},{"maxLength",128},{"pattern",R"(\S)"},{"default","Items"}};
    json storeKeys;storeKeys["anyOf"]=json::array({json{{"required",{"VendorID"}}},json{{"required",{"RuneSchemaVendors"}}},json{{"required",{"VanillaVendors"}}}});
    recipe["allOf"].push_back({{"if",storeKeys},{"then",storeOffer}});
    // A $Patch envelope (JsonPatchDirective): only $Patch, $Target and $Comment; InternalName stays protected.
    json recipePatchTarget={{"type","object"},{"minProperties",1}};
    recipePatchTarget["not"]["anyOf"]=json::array({json{{"required",{"InternalName"}}},json{{"required",{"$Patch"}}},json{{"required",{"$Target"}}},
        json{{"required",{"$Clone"}}},json{{"required",{"$Create"}}},json{{"required",{"$CloneFrom"}}},json{{"required",{"$clone"}}}});
    json recipePatch={{"required",{"$Patch","$Target"}},{"propertyNames",{{"enum",{"$Patch","$Target","$Comment"}}}}};
    recipePatch["properties"]={{"$Patch",{{"type","string"},{"pattern",R"(\S)"}}},{"$Comment",text},{"$Target",recipePatchTarget}};
    json recipePatchKeys;recipePatchKeys["anyOf"]=json::array({json{{"required",{"$Patch"}}},json{{"required",{"$Target"}}}});
    recipe["allOf"].push_back({{"if",recipePatchKeys},{"then",recipePatch}});
    result["recipes"]=map(recipe);
    // Generated vendor recipe identities are reserved; using one fails the whole file.
    result["recipes"]["propertyNames"]={{"not",{{"pattern","^RS(?:Vendor|Merchant)_"}}}};
    {
        // DragonWildsBlueprintModLoader::LoadSafe: class-keyed bodies, $Patch envelopes (document or entry), nested arrays.
        const json blueprintTargetNot={{"anyOf",{json{{"required",{"$Patch"}}},json{{"required",{"$Target"}}},json{{"required",{"$Clone"}}},
            json{{"required",{"$Create"}}},json{{"required",{"$CloneFrom"}}},json{{"required",{"$clone"}}}}}};
        json blueprintPatch={{"type","object"},{"additionalProperties",false},{"required",{"$Patch","$Target"}},
            {"properties",{{"$Patch",{{"type","string"},{"pattern",R"(^(?:[^/.\s][^/.]*_C|/Game/[^.]+(?:\.[^.]+_C)?)$)"},
                    {"description","A generated class name ending _C, or a /Game/ class path."}}},
                {"$Comment",text},{"$Target",{{"type","object"},{"minProperties",1},{"not",blueprintTargetNot}}}}}};
        const json storefrontToken={{"type","string"},{"description","Case-insensitive: any, all, universal, gamepass, wingdk, xbox, steam, steamepic, epic, steamgog, gog, win64 or unknown."}};
        const json storefront={{"anyOf",{storefrontToken,json{{"type","array"},{"minItems",1},{"items",storefrontToken}}}}};
        const json when={{"anyOf",{text,json{{"type","object"},{"required",{"Function"}},
            {"properties",{{"Function",{{"anyOf",{text,json{{"type","array"},{"minItems",1},{"items",text}}}}}}}}}}}};
        const json call={{"type","object"},{"required",{"Function"}},{"properties",{{"Function",{{"type","string"},{"minLength",1}}},{"Target",text},{"Args",object}}}};
        const json calls={{"anyOf",{call,json{{"type","array"},{"minItems",1},{"items",call}}}}};
        const json bind={{"type","object"},{"required",{"Event","Function"}},
            {"properties",{{"Event",{{"type","string"},{"minLength",1}}},{"Function",{{"type","string"},{"minLength",1}}},{"Target",text}}}};
        const json find={{"type","object"},{"required",{"Scope"}},{"anyOf",{json{{"required",{"Name"}}},json{{"required",{"Class"}}}}},
            {"properties",{{"Scope",{{"type","string"},{"description","Case-insensitive WidgetTree (needs Name), HUD, CommonUI or activatable."}}},{"Name",text},{"Class",text}}}};
        json widgetRule={{"type","object"},{"additionalProperties",true},
            {"properties",{{"$Find",find},{"$Activate",{{"type","boolean"}}},{"$Call",calls},{"$TextStyle",{{"type","object"},{"minProperties",1}}},
                {"$Bind",bind},{"$When",when},{"$Once",{{"type","boolean"}}}}}};
        json runtimeWidget={{"type","object"},{"properties",{{"$Storefront",storefront},{"$SkipMessage",text}}},
            {"propertyNames",{{"anyOf",{json{{"enum",{"$Storefront","$SkipMessage"}}},json{{"pattern","^[^$]"}}}}}},
            {"patternProperties",{{"^[^$]",widgetRule}}},
            {"description","Runtime widget rules keyed by widget path; the entry key must be a _C class name or a /Game/ class path."}};
        // $RuntimeUI trees: depth 8, at most 32 children per node; text and image nodes have none, Border and Button one.
        std::function<json(int)> uiNode=[&](int depth)->json {
            json node={{"type","object"},{"required",{"Type"}},{"properties",{
                {"Type",{{"type","string"},{"pattern","^(?:[Cc][Aa][Nn][Vv][Aa][Ss](?:[Pp][Aa][Nn][Ee][Ll])?|[Bb][Oo][Rr][Dd][Ee][Rr]|[Tt][Ee][Xx][Tt](?:[Bb][Ll][Oo][Cc][Kk])?|[Ii][Mm][Aa][Gg][Ee]|[Bb][Uu][Tt][Tt][Oo][Nn])$"}}},
                {"Name",{{"type","string"},{"pattern","^[A-Za-z0-9_]{1,64}$"}}},{"Slot",object},{"$Bind",bind},{"$Call",calls}}}};
            node["properties"]["Children"]={{"type","array"},{"maxItems",depth<8?32:0}};
            if(depth<8)node["properties"]["Children"]["items"]=uiNode(depth+1);
            node["allOf"]={json{{"if",{{"properties",{{"Type",{{"pattern","^(?:[Tt][Ee][Xx][Tt](?:[Bb][Ll][Oo][Cc][Kk])?|[Ii][Mm][Aa][Gg][Ee])$"}}}}}}},
                    {"then",{{"properties",{{"Children",{{"maxItems",0}}}}}}}},
                json{{"if",{{"properties",{{"Type",{{"pattern","^(?:[Bb][Oo][Rr][Dd][Ee][Rr]|[Bb][Uu][Tt][Tt][Oo][Nn])$"}}}}}}},
                    {"then",{{"properties",{{"Children",{{"maxItems",1}}}}}}}}};
            return node;
        };
        json uiRule={{"type","object"},{"required",{"Root"}},{"properties",{{"ZOrder",{{"type","integer"},{"minimum",-1000},{"maximum",10000},{"default",95}}},
            {"Properties",object},{"$When",when}}}};
        uiRule["properties"]["Root"]=uiNode(0);
        json runtimeUi={{"type","object"},{"maxProperties",18},{"properties",{{"$Storefront",storefront},{"$SkipMessage",text}}},
            {"propertyNames",{{"anyOf",{json{{"enum",{"$Storefront","$SkipMessage"}}},json{{"pattern","^[A-Za-z0-9_]{1,64}$"}}}}}},
            {"patternProperties",{{"^[A-Za-z0-9_]{1,64}$",uiRule}}},
            {"description","At most 16 named runtime widgets; the entry key must be a _C class name or a /Game/ class path."}};
        json blueprintBody={{"type","object"},{"additionalProperties",true},{"properties",{
            {"$Append",{{"type","object"},{"additionalProperties",{{"type","array"}}}}},
            {"$VisualEffect",{{"type",{"object","null"}},{"additionalProperties",true},
                {"properties",{{"Type",{{"enum",{"Ghost","Niagara"}}}},{"Definition",{{"type","string"},{"minLength",1}}}}},
                {"description","Load-order merged visual effect fragment; null resets it."}}},
            {"$RuntimeWidget",runtimeWidget},{"$RuntimeUI",runtimeUi}}}};
        json blueprintEntryPatch=blueprintPatch;
        blueprintEntryPatch["properties"]["$RuntimeWidget"]=runtimeWidget;
        blueprintEntryPatch["properties"]["$RuntimeUI"]=runtimeUi;
        const json patchKeys={{"anyOf",{json{{"required",{"$Patch"}}},json{{"required",{"$Target"}}}}}};
        const json blueprintEntry={{"if",patchKeys},{"then",blueprintEntryPatch},{"else",blueprintBody}};
        const json blueprintDocument={{"if",patchKeys},{"then",blueprintPatch},
            {"else",{{"type","object"},{"patternProperties",{{"^[^$]",blueprintEntry}}},{"additionalProperties",true}}}};
        result["blueprints"]={{"anyOf",{blueprintDocument,json{{"type","array"},{"items",{{"$ref","#"}}}}}}};
    }
    const json buildingPlacement={{"type","object"},{"additionalProperties",false},{"required",{"Collection"}},
        {"properties",{{"Collection",{{"type","string"},{"minLength",1}}},{"PageIndex",{{"type","integer"},{"minimum",0}}}}}};
    const json buildingRequirement={{"type","object"},{"additionalProperties",false},{"required",{"ItemData","Amount"}},
        {"properties",{{"ItemData",{{"type","string"},{"minLength",1}}},{"Amount",{{"type","integer"},{"minimum",1}}}}}};
    json buildingOverrides={{"type","object"},{"additionalProperties",false},
        {"description","Optional direct-building presentation, placement, shelter and station-row overrides. Omitted fields preserve cooked values; every requested runtime target is verified before registration."},
        {"properties",json::object()}};
    buildingOverrides["properties"]["Names"]={{"type","object"},{"additionalProperties",false},{"properties",{
        {"Catalogue",{{"type","string"},{"minLength",1}}},{"World",{{"type","string"},{"minLength",1}}},
        {"Interact",{{"type","string"},{"minLength",1}}},{"Menu",{{"type","string"},{"minLength",1}}}
    }}};
    json placementFields=json::object();
    placementFields["Profile"]={{"type","string"},{"minLength",1},{"description","Existing row in the building's cooked placement-profile table. PropProfile is the standard terrain-capable station profile."}};
    placementFields["RequiresFoundation"]={{"type","boolean"},{"description","False selects Profile, or PropProfile when Profile is omitted. True requires an explicit verified profile."}};
    placementFields["RequiresRoof"]={{"type","boolean"},{"description","Compatibility alias. True selects InteractInShelterOnly; false selects InteractAnywhere."}};
    placementFields["RequiresShelter"]={{"type","boolean"},{"description","Compatibility alias. True selects InteractInShelterOnly; false selects InteractAnywhere."}};
    for(const auto* field:{"bAllowUserHeightModification","bAllowUserRotationModification","bCanOnlyBeSnapped","bForcePlugRotation","bCanSharePlugWithSamePieces","bCanOnlyBePlacedOnDefinedSurface","bCanOnlyBePlacedOnCertainPhysicalSurfaces","bOverrideRotationFromHitSurface","bCanOnlyBePlacedOnGround","bOverrideProjectionNormal","bShouldOffsetFromNonBuildingSurface","bAllowOverlappingWithBuildingPieces","bForceBuildingBlockerOverlapDuringPlacement","bOverrideSnappingMode"})placementFields[field]={{"type","boolean"}};
    const json vectorFields={{"type","object"},{"additionalProperties",false},{"properties",{{"X",number},{"Y",number},{"Z",number}}}};
    placementFields["SurfacePlacementNormal"]=vectorFields;
    placementFields["OverrideProjectionNormal"]=vectorFields;
    placementFields["SurfaceRotationOffset"]={{"type","object"},{"additionalProperties",false},{"properties",{{"Pitch",number},{"Yaw",number},{"Roll",number}}}};
    placementFields["AcceptedPhysicalSurfaces"]={{"type","array"},{"maxItems",128},{"items",{{"type","string"}}}};
    placementFields["OverlapExceptionFilter"]={{"type","array"},{"maxItems",128},{"items",{{"type","string"}}}};
    placementFields["RegionBlockList"]={{"type","object"},{"description","Advanced native GameplayTagQuery object. Prefer copying a known-good FModel value."}};
    placementFields["MagnetizingMultiplier"]={{"type","number"},{"minimum",0},{"maximum",100}};
    placementFields["OverlappingBoundsMultiplier"]={{"type","number"},{"minimum",0},{"maximum",100}};
    placementFields["SnappingModeOverride"]={{"enum",{"Basic","Advanced","Free","EBuildSnappingMode::Basic","EBuildSnappingMode::Advanced","EBuildSnappingMode::Free"}}};
    buildingOverrides["properties"]["Placement"]={{"type","object"},{"additionalProperties",false},{"properties",std::move(placementFields)}};
    buildingOverrides["properties"]["Stability"]={{"type","object"},{"additionalProperties",false},{"properties",{
        {"Profile",{{"type","string"},{"minLength",1},{"description","Existing DT_StabilityProfile row used as the source."}}},
        {"MaxStability",{{"type","number"},{"minimum",0},{"maximum",1000000}}},
        {"MinStability",{{"type","number"},{"minimum",0},{"maximum",1000000}}},
        {"VerticalLoss",{{"type","number"},{"minimum",0},{"maximum",1000000}}},
        {"HorizontalLoss",{{"type","number"},{"minimum",0},{"maximum",1000000}}}
    }}};
    buildingOverrides["properties"]["DerivedData"]={{"type","object"},{"additionalProperties",false},{"properties",{
        {"PlacementZOffset",{{"type","number"},{"minimum",-100000},{"maximum",100000}}},
        {"PhysicalSurfaceExtentNeg",{{"type","number"},{"minimum",-100000},{"maximum",100000}}},
        {"PhysicalSurfaceExtentPos",{{"type","number"},{"minimum",-100000},{"maximum",100000}}}
    }}};
    json shelterFields=json::object();
    shelterFields["InteractionRequirements"]={{"enum",{"InteractInShelterOnly","InteractExternallyOnly","InteractAnywhere","EBuildingRequirements::InteractInShelterOnly","EBuildingRequirements::InteractExternallyOnly","EBuildingRequirements::InteractAnywhere"}}};
    shelterFields["bShelterCheckedOnPlacement"]={{"type","boolean"}};
    shelterFields["bIncludeNonBuildingPartActors"]={{"type","boolean"}};
    for(const auto* field:{"RequiresRoofText","RequiresShelterText","RequiresNoRoofText","RequiresNoShelterText"})shelterFields[field]={{"type","string"}};
    const json rayArray={{"type","array"},{"maxItems",128},{"items",vectorFields}};
    shelterFields["RoofRays"]=rayArray;shelterFields["ShelterRays"]=rayArray;
    const json tagArray={{"type","array"},{"maxItems",128},{"items",{{"type","string"}}}};
    shelterFields["RoofTraceExclusionFilter"]=tagArray;shelterFields["ShelterTraceExclusionFilter"]=tagArray;
    for(const auto* field:{"SweepRayThickness","SweepRayDistance","ValidityPercentage"})shelterFields[field]={{"type","number"},{"minimum",0},{"maximum",100000}};
    buildingOverrides["properties"]["Shelter"]={{"type","object"},{"additionalProperties",false},{"properties",std::move(shelterFields)},{"description","Actor-component settings. On $Clone, these require Properties.BuildableActor to name a private cooked actor."}};
    buildingOverrides["properties"]["Health"]={{"type","object"},{"additionalProperties",false},{"properties",{
        {"MaxHealth",{{"type","number"},{"exclusiveMinimum",0},{"maximum",100000000}}},{"bCanDie",{{"type","boolean"}}}
    }},{"description","HealthComponent defaults. On $Clone, requires a private cooked BuildableActor."}};
    buildingOverrides["properties"]["Snapping"]={{"type","object"},{"additionalProperties",false},{"properties",{
        {"bUseSocketsForPlugGeneration",{{"type","boolean"}}},
        {"SnappingRadius",{{"type","number"},{"minimum",0},{"maximum",100000}}},
        {"SnappingRadiusInBasicSnappingMode",{{"type","number"},{"minimum",0},{"maximum",100000}}}
    }},{"description","BuildingSnapComponent defaults. On $Clone, requires a private cooked BuildableActor."}};
    json buildingFuelRule={{"type","object"},{"additionalProperties",false},{"required",{"Mode"}},
        {"properties",json::object()},
        {"description","Mutate the processing row's AcceptedFuels array. Append preserves native fuels; authors should not repeat a fuel already present. Replace and Clear are explicit."}};
    buildingFuelRule["properties"]["Mode"]={{"enum",{"Replace","Append","Clear"}}};
    buildingFuelRule["properties"]["Items"]={{"type","array"},{"maxItems",64},
        {"items",{{"type","string"},{"minLength",1},{"pattern","^/"}}}};
    buildingFuelRule["oneOf"]=json::array();
    // Clear takes no Items or an empty array; Replace and Append need 1..64.
    json clearFuel={{"properties",json::object()}};
    clearFuel["properties"]["Mode"]={{"const","Clear"}};
    clearFuel["properties"]["Items"]={{"maxItems",0}};
    json assignedFuel={{"properties",json::object()},{"required",{"Items"}}};
    assignedFuel["properties"]["Mode"]={{"enum",{"Replace","Append"}}};
    assignedFuel["properties"]["Items"]={{"minItems",1}};
    buildingFuelRule["oneOf"].push_back(std::move(clearFuel));
    buildingFuelRule["oneOf"].push_back(std::move(assignedFuel));
    buildingOverrides["properties"]["Processing"]={{"type","object"},{"additionalProperties",false},{"properties",{
        {"Rate",{{"type","number"},{"exclusiveMinimum",0},{"maximum",100},{"description","ProcessingRate multiplier on the single station row that references this building. Recipe Min/MaxProcessingTime still takes precedence for per-recipe duration."}}},
        {"AcceptedFuels",buildingFuelRule},
        {"StartingFuelItem",{{"type",{"string","null"}},{"minLength",1},{"pattern","^/"},{"description","Optional starting FuelItemData object path; null preserves an explicitly empty starter slot."}}},
        {"StartingFuelCount",{{"type","integer"},{"minimum",0},{"maximum",100000}}},
        {"MaxResourceSlots",{{"type","integer"},{"minimum",1},{"maximum",64}}},
        {"MaxFuelSlots",{{"type","integer"},{"minimum",0},{"maximum",64}}},
        {"InfluenceRange",{{"type","number"},{"minimum",0},{"maximum",100000}}},
        {"IgnitesBurning",{{"type","boolean"},{"description","Writes native bIgnitesBurning."}}},
        {"StopsWhenRecipeChanges",{{"type","boolean"},{"description","Writes native bStopsWhenRecipeChanges."}}},
        {"CanProcessBeStartedThroughUI",{{"type","boolean"},{"description","Writes native bCanProcessBeStartedThroughUI."}}},
        {"AutoStartProcess",{{"type","boolean"},{"description","Writes native bAutoStartProcess."}}}
    }}};
    // Managed BuildingPieceData fields are refused in Properties; BuildableActor must be a string.
    json buildingProperties={{"type","object"},{"additionalProperties",true},
        {"description","Reflected BuildingPieceData overrides. PersistenceID, InternalName, BuildingPieceDataIndex and Requirements are managed and rejected here. A BuildableActor override must be a cooked BP_BaseBuilding_BaseActor or BP_BasePiece child."}};
    buildingProperties["properties"]["BuildableActor"]={{"type","string"},{"minLength",1}};
    buildingProperties["not"]["anyOf"]=json::array({json{{"required",{"PersistenceID"}}},json{{"required",{"InternalName"}}},
        json{{"required",{"BuildingPieceDataIndex"}}},json{{"required",{"Requirements"}}}});
    const json buildingRequirements={{"type","array"},{"items",buildingRequirement},{"description","Complete replacement build cost. Every item must resolve before the clone is registered."}};
    const json buildingAddTo={{"oneOf",{buildingPlacement,json{{"type","array"},{"minItems",1},{"items",buildingPlacement}}}},
        {"description","Optional explicit placement(s). When omitted, RuneSchema appends the clone to every page/collection containing its $Clone source."}};
    const json buildingDefinition={{"type","object"},{"additionalProperties",false},
        {"oneOf",{json{{"required",{"$Clone"}},{"not",{{"required",{"Asset"}}}}},
                   json{{"required",{"Asset"}},{"not",{{"required",{"$Clone"}}}}}}},
        {"properties",{{"$Clone",{{"type","string"},{"pattern","^/"},{"description","Clone a cooked BuildingPieceData asset. The clone receives a new RuneSchema identity and remains a separate build-menu entry."}}},
            {"Asset",{{"type","string"},{"pattern","^/"},{"description","Register an existing BuildingPieceData asset; use $Clone when changing the actor or cost."}}},
            {"Properties",buildingProperties},
            {"Overrides",buildingOverrides},
            {"Requirements",buildingRequirements},
            {"Unlock",{{"type","boolean"},{"default",true},{"description","Session-unlock the separate cloned entry. False does not revoke an unlock already persisted by the game."}}},
            {"AddTo",buildingAddTo}}}};
    // ApplyPatch: $Target may change only Properties, Requirements, Unlock, AddTo and Overrides.
    json buildingPatch={{"type","object"},{"required",{"$Patch","$Target"}},
        {"properties",{{"$Patch",{{"type","string"},{"minLength",1}}},
            {"$Target",{{"type","object"},{"additionalProperties",false},{"properties",{{"Properties",buildingProperties},{"Requirements",buildingRequirements},
                {"Unlock",{{"type","boolean"}}},{"AddTo",buildingAddTo},{"Overrides",buildingOverrides}}}}}}}};
    // RSDW Base Builder export (rsdwtools.buildings.v1), placed through RuneSchemaPlacement.
    const json baseNumber={{"type","number"}};
    json basePiece={{"type","object"},{"required",{"piece_id","piece_data_name"}},
        {"properties",{{"piece_id",{{"type","integer"}}},{"piece_data_name",{{"type","string"},{"pattern","^(?:BuildingPieceData )?/"}}},
            {"is_ghosted",{{"type","boolean"}}},{"class_name",text}}}};
    for(const auto* field:{"x","y","z","pitch","yaw","roll","scale_x","scale_y","scale_z"})basePiece["properties"][field]=baseNumber;
    json basePlacement={{"type","object"},{"additionalProperties",false},{"properties",{
        {"Location",{{"type","object"},{"additionalProperties",false},{"properties",{{"X",baseNumber},{"Y",baseNumber},{"Z",baseNumber}}}}},
        {"Rotation",{{"type","object"},{"additionalProperties",false},{"properties",{{"Yaw",baseNumber}}}}},
        {"OriginMode",{{"enum",{"LocalOrigin","BoundsCenter","AnchorPiece"}},{"default","LocalOrigin"}}},
        {"ImportMode",{{"enum",{"NativeBuildingPieces","StaticAssembly"}},{"default","NativeBuildingPieces"}}},
        {"AssemblyId",{{"type","string"},{"pattern","^[A-Za-z0-9._-]{0,128}$"}}},
        {"NativePieceIds",{{"type","array"},{"maxItems",4096},{"items",{{"type","integer"}}}}},
        {"AllowDeconstruction",{{"type","boolean"},{"default",false}}},{"IncludeGhosted",{{"type","boolean"},{"default",false}}}}}};
    json baseBuilder={{"type","object"},{"required",{"schema","pieces"}},{"properties",{
        {"schema",{{"const","rsdwtools.buildings.v1"}}},{"pieces",{{"type","array"},{"maxItems",4096},{"items",basePiece}}},
        {"anchor_piece_id",{{"type","integer"}}},{"name",text},{"items",{{"type","array"}}},{"actors",{{"type","array"}}},
        {"RuneSchemaPlacement",basePlacement}}},
        {"description","RSDW Base Builder import. Items and actors are ignored; invalid pieces are rejected one at a time."}};
    baseBuilder["if"]={{"required",{"RuneSchemaPlacement"}},{"properties",{{"RuneSchemaPlacement",{{"required",{"OriginMode"}},{"properties",{{"OriginMode",{{"const","AnchorPiece"}}}}}}}}}};
    baseBuilder["then"]={{"required",{"anchor_piece_id"}}};
    json buildingMap=map(buildingDefinition);
    buildingMap["not"]={{"anyOf",{json{{"required",{"$Patch"}}},json{{"required",{"schema"}},{"properties",{{"schema",{{"const","rsdwtools.buildings.v1"}}}}}}}}};
    result["buildings"]=many({{"anyOf",{buildingMap,buildingPatch,baseBuilder}}});
    {
        // DragonWildsCourseLoader::RegisterCourse / ApplyPatch. Unknown keys are ignored by the loader.
        const json courseVector={{"type","object"},{"required",{"X","Y","Z"}},{"properties",{{"X",number},{"Y",number},{"Z",number}}}};
        const json point3={{"type","array"},{"minItems",3},{"maxItems",3},{"items",number}};
        const json courseOrb={{"anyOf",{point3,json{{"type","object"},{"required",{"Location"}},{"properties",{{"Location",courseVector},{"XP",{{"type","integer"}}}}}}}}};
        const json staminaOrb={{"anyOf",{point3,json{{"type","object"},{"required",{"Location"}},{"properties",{{"Location",courseVector},{"Stamina",number}}}}}}};
        json rewardObject={{"type","object"},{"properties",{{"XP",{{"type","integer"}}},{"Recipes",textList},{"Buildings",textList}}}};
        rewardObject["properties"]["Items"]={{"type","array"},{"items",{{"anyOf",{text,json{{"type","object"},{"required",{"Path"}},
            {"properties",{{"Path",text},{"Count",{{"type","integer"},{"default",1}}}}}}}}}}};
        const json reward={{"anyOf",{json{{"type","integer"}},rewardObject}},{"description","XP as a number, or XP with Recipes, Buildings and Items."}};
        const json medal={{"type","object"},{"properties",{{"TimeSeconds",{{"type","integer"}}},{"FirstTime",reward},{"Repeat",reward},
            {"FirstTimeXP",{{"type","integer"}}},{"RepeatXP",{{"type","integer"}}}}}};
        json course={{"type","object"},{"required",{"Id","StarterLocation","Orbs"}},{"not",{{"required",{"$Patch"}}}}};
        course["properties"]={{"Id",{{"type","string"},{"minLength",1}}},{"DisplayName",text},
            {"MinSkillLevel",{{"type","integer"},{"default",0}}},{"OrbXP",{{"type","integer"},{"default",10}}},{"RequiredSkills",textList},
            {"StarterLocation",courseVector},{"StarterRotation",placementRotator},{"StartLocation",courseVector},{"StartRotation",placementRotator},
            {"Orbs",{{"type","array"},{"minItems",1},{"items",courseOrb}}},{"StaminaOrbs",{{"type","array"},{"items",staminaOrb}}},
            {"Gold",medal},{"Silver",medal},{"Bronze",medal},{"NoMedal",reward},{"NoMedalXP",{{"type","integer"}}},
            {"Reward",reward},{"FirstTimeReward",reward}};
        course["properties"]["Props"]={{"type","array"},{"items",{{"type","object"},{"required",{"ClassPath","Location"}},
            {"properties",{{"ClassPath",text},{"Location",courseVector},{"Rotation",placementRotator}}}}}};
        course["properties"]["Zone"]={{"type","object"},{"properties",{{"Padding",{{"type","number"},{"default",2500}}},
            {"Points",{{"type","array"},{"anyOf",{json{{"maxItems",0}},json{{"minItems",3}}}},
                {"items",{{"type","array"},{"minItems",2},{"maxItems",3},{"items",number}}},
                {"description","Empty for an automatic box, otherwise at least three [x, y] or [x, y, z] points."}}}}}};
        // $Target is deep-merged into the stored course (arrays replace) and re-validated, so nested objects may be partial.
        json coursePatch={{"type","object"},{"required",{"$Patch","$Target"}},
            {"properties",{{"$Patch",{{"type","string"},{"pattern","^[^:]+(?::[^:]+)?$"},{"description","Course Id, or Mod:Id."}}},
                {"$Target",{{"type","object"},{"not",{{"required",{"Id"}}}}}}}}};
        result["courses"]={{"anyOf",{course,coursePatch,json{{"type","array"},{"items",{{"anyOf",{course,coursePatch}}}}}}}};
    }
    result["spawns"]={{"type","array"},{"items",record}};
    const json groundZ={{"anyOf",{json{{"type","number"}},json{{"type","string"},{"pattern","^\\$([+-][0-9]+(?:\\.[0-9]+)?)?$"}}}}};
    const json groundLocation={{"oneOf",{
        json{{"type","array"},{"minItems",3},{"maxItems",3},{"items",json::array({number,number,groundZ})},{"additionalItems",false}},
        json{{"type","object"},{"additionalProperties",false},{"required",{"X","Y","Z"}},{"properties",{{"X",number},{"Y",number},{"Z",groundZ}}}}
    }},{"description","World coordinates as [X,Y,Z] or {X,Y,Z}. Z accepts $, $+offset, or $-offset and resolves to blocking ground."}};
    result["spawns"]["items"]["properties"]["Location"]=groundLocation;
    result["spawns"]["items"]["properties"]["Rotation"]=placementRotator;
    result["spawns"]["items"]["properties"]["Grid"]={{"type","object"},{"additionalProperties",false},{"required",{"Rows","Columns","SpacingMeters"}},
        {"properties",{{"Rows",{{"type","integer"},{"minimum",1},{"maximum",20}}},{"Columns",{{"type","integer"},{"minimum",1},{"maximum",20}}},{"SpacingMeters",{{"type","number"},{"minimum",0.1},{"maximum",1000}}}}}};
    result["spawns"]["items"]["properties"]["AdditionalDrops"]={{"type","array"},{"maxItems",16},{"items",{{"type","object"},{"additionalProperties",false},
        {"required",{"Item","Min","Max","ChancePercent"}},{"properties",{{"Item",{{"type","string"},{"pattern","^/[^\\r\\n\\t]+\\.[^\\r\\n\\t]+$"}}},
        {"Min",{{"type","integer"},{"minimum",1},{"maximum",10000}}},{"Max",{{"type","integer"},{"minimum",1},{"maximum",10000}}},{"ChancePercent",{{"type","number"},{"minimum",0},{"maximum",100}}}}}}}};
    result["spawns"]["items"]["properties"]["PowerLevel"]={{"type","integer"},{"minimum",1},{"maximum",100},{"description","Native Dominion AI spawn power level. Supported on AISpawnPoint entries and validated for every authored ID."}};
    result["spawns"]["items"]["properties"]["Scale"]={{"anyOf",{
        json{{"type","number"},{"minimum",0.01},{"maximum",100}},
        json{{"type","array"},{"minItems",3},{"maxItems",3},{"items",{{"type","number"},{"minimum",0.01},{"maximum",100}}}}
    }},{"description","Uniform number or XYZ actor scale. Every component accepts 0.01 through 100."}};
    result["spawns"]["items"]["properties"]["SpawnRadiusMeters"]={{"type","number"},{"minimum",0.01},{"maximum",10000},{"description","Ordinary AISpawnPoint native proximity eligibility radius in metres. Minimum distance becomes zero; external activation is disabled. Cannot combine with MinSpawnDistance, MaxSpawnDistance or raw radius/activation Properties. Native streaming, navigation, population and respawn rules still apply; not a guaranteed one-shot ambush trigger."}};
    result["spawns"]["items"]["properties"]["GroundToSurface"]={{"type","boolean"},{"default",true},{"description","Trace the authored X/Y placement onto blocking ground before spawning. Disable only for intentionally airborne actors."}};
    const json groundReference={{"type","number"},{"minimum",-100000000},{"maximum",100000000},{"description","Approximate floor height in centimetres, not a placement fallback. Selects collision below this height plus a 45 cm stair allowance. For bare $ without a hint, use the landscape beneath overhead roofs and bridges."}};
    result["spawns"]["items"]["properties"]["GroundReferenceZ"]=groundReference;
    const json migrationRadius={{"type","number"},{"minimum",0},{"maximum",1000},{"default",300},
        {"description","Bounded nearby collision-clear placement radius in centimetres; 0 disables relocation. Native capsule or GroundClearance required. Authored location and identity remain unchanged."}};
    const json groundClearance={{"type","object"},{"additionalProperties",false},{"required",{"Radius","HalfHeight"}},
        {"description","Unscaled capsule clearance envelope above the surface for props/resources without an owned native capsule. HalfHeight must be at least Radius; verify native/runtime geometry."},
        {"properties",{{"Radius",{{"type","number"},{"minimum",0.1},{"maximum",10000}}},
            {"HalfHeight",{{"type","number"},{"minimum",0.1},{"maximum",100000}}}}}};
    result["spawns"]["items"]["properties"]["GroundMigrationRadius"]=migrationRadius;
    result["spawns"]["items"]["properties"]["GroundClearance"]=groundClearance;
    result["spawns"]["items"]["properties"]["GroundOffset"]={{"type","number"},{"minimum",-100000},{"maximum",100000},{"default",0},{"description","Centimetre offset above or below the resolved ground. Do not combine with the Location.Z $+offset shorthand."}};
    result["spawns"]["items"]["properties"]["TimeOfDay"]={{"enum",{"Any","Day","Night"}},{"default","Any"},{"description","Authority-controlled lifecycle gate for AI spawn points, resource actors, and functional BuildingProp entries. Timed actors are transient and cannot use native respawn persistence."}};
    result["spawns"]["items"]["properties"]["QuestCompleted"]={{"type","string"},{"minLength",1},{"maxLength",257},{"pattern","^([^:\\r\\n\\t]+:)?[^:\\s]+$"},{"description","Activate this placement after a local Id or Mod:Id quest is completed by a connected participant. Quest-linked BuildingProp actors are transient: RuneSchema recreates them while the quest definition is available, and they leave no saved collision shell when that quest or mod is removed. Combines with TimeOfDay when both are present."}};
    result["spawns"]["items"]["properties"]["QuestActive"]={{"type","string"},{"minLength",1},{"maxLength",257},{"pattern","^([^:\\r\\n\\t]+:)?[^:\\s]+$"},{"description","Temporary Actor resource exists only while a RuneSchema quest is Given to a connected participant. A local Id is qualified with the mod name. Requires a cooked subclass of the game's ore-node or fellable-tree base with SpudGuid and bSkipSpudStore. The actor is excluded from world saves and removed when the quest is no longer active."}};
    result["spawns"]["items"]["properties"]["EventActive"]={{"type","string"},{"minLength",1},{"maxLength",257},{"pattern","^([^:\\r\\n\\t]+:)?[^:\\s]+$"},{"description","Temporary Actor resource exists only while the named RuneSchema event runs in this world. A local Id is qualified with the mod name. It is excluded from world saves and removed when the event ends or is cancelled."}};
    result["spawns"]["items"]["properties"]["PersistAfterCondition"]={{"type","boolean"},{"default",true},{"description","Latch a completed quest condition so an activated placement remains available. Set false for a placement that should exist only while the completion state is observable."}};
    result["spawns"]["items"]["properties"]["Building"]={{"type","string"},{"pattern","^/"},{"description","BuildingPieceData asset path for transient BuildingProp or permanent native BuildingPiece placements."}};
    result["spawns"]["items"]["properties"]["DuplicateRadius"]={{"type","number"},{"minimum",0},{"maximum",10000},{"default",100},{"description","BuildingPiece skips creation when any native building occupies this radius in centimetres (grounded: XY column; ungrounded: XYZ). Must be positive for BuildingPiece. Quest-activated Actor/BuildingProp retain same-class checks; zero disables those checks."}};
    result["spawns"]["items"]["dependencies"]["PersistAfterCondition"]={{"required",{"QuestCompleted"}}};
    result["spawns"]["items"]["dependencies"]["DuplicateRadius"]={{"anyOf",{json{{"required",{"QuestCompleted"}}},json{{"required",{"Type"}},{"properties",{{"Type",{{"const","BuildingPiece"}}}}}}}}};
    result["spawns"]["items"]["dependencies"]["SpawnRadiusMeters"]={{"required",{"Type"}},{"properties",{{"Type",{{"const","AISpawnPoint"}}},{"RequiresActivation",{{"const",false}}}}},{"not",{{"anyOf",{json{{"required",{"MinSpawnDistance"}}},json{{"required",{"MaxSpawnDistance"}}},json{{"required",{"EventOnly"}}}}}}}};
    json vendor=record;
    vendor["required"]={"Location"};
    vendor["anyOf"]=json::array();
    for(const auto* field:{"Actor","VisualSource","Mesh","VisualMesh","SkeletalMesh"})
        vendor["anyOf"].push_back(json{{"required",{field}}});
    vendor["properties"]["Id"]=text;
    vendor["properties"]["Stage"]={{"enum",{"Visual","Interaction","Merchant"}},{"default","Visual"}};
    vendor["properties"]["Name"]=text;
    vendor["properties"]["DisplayName"]=text;
    vendor["properties"]["MerchantName"]=text;
    vendor["properties"]["VendorHeaderImage"]={{"anyOf",{
        json{{"const",""}},
        json{{"type","string"},{"minLength",2},{"maxLength",1024},{"pattern","^/"}}
    }},{"default","/Game/Art/UI/Craft/T_DeathShop_Banner.T_DeathShop_Banner"},{"description","Optional cooked banner path. Omit or leave blank to use the vanilla Death banner. RuneSchema custom banners mount below /Game/Mods/RuneSchema/UI/Icons/Banners/. Requires Items; restart after changes."}};
    vendor["properties"]["Repairable"]={{"type","boolean"},{"default",false},{"description","Expose the native Repair tab in the merchant/crafting overlay. When false or omitted, Repair is excluded and E cannot navigate to it."}};
    vendor["properties"]["Masterworkable"]={{"type","boolean"},{"default",false},{"description","Expose the native Ascend/Masterwork tab and its vanilla normal/highlight icons."}};
    vendor["properties"]["CategoryRules"]={{"type","array"},{"maxItems",64},{"uniqueItems",true},
        {"items",{{"type","object"},{"additionalProperties",false},{"required",{"Category"}},
            {"properties",{{"Category",{{"type","string"},{"minLength",1},{"maxLength",128}}},
                {"MinPowerLevel",{{"type","integer"},{"minimum",0},{"maximum",100}}},
                {"MaxPowerLevel",{{"type","integer"},{"minimum",0},{"maximum",100}}},
                {"TimeOfDay",{{"enum",{"Any","Day","Night"}}}},
                {"QuestCompleted",text},{"QuestID",text},{"QuestState",{{"const","Complete"}}}}}}},
        {"description","Per-player category visibility. Offers in a matching Category appear only when native power level, time, and completed-quest gates pass. Unlisted categories remain visible."}};
    vendor["properties"]["VendorName"]=text;
    vendor["properties"]["Actor"]=text;
    vendor["properties"]["VisualSource"]=text;
    vendor["properties"]["BaseActor"]=text;
    vendor["properties"]["BaseActorClass"]=text;
    vendor["properties"]["Mesh"]=text;
    vendor["properties"]["VisualMesh"]=text;
    vendor["properties"]["SkeletalMesh"]=text;
    vendor["properties"]["IdleAnimation"]=text;
    vendor["properties"]["IdleAnim"]=text;
    vendor["properties"]["Materials"]=textList;
    vendor["properties"]["DataTable"]=text;
    vendor["properties"]["RowName"]=text;
    vendor["properties"]["Row"]=text;
    vendor["properties"]["Location"]=groundLocation;
    vendor["properties"]["Rotation"]=placementRotator;
    const json positiveNumber={{"type","number"},{"minimum",0.01},{"maximum",100}};
    vendor["properties"]["Scale"]={{"anyOf",{positiveNumber,
        json{{"type","array"},{"minItems",3},{"maxItems",3},{"items",positiveNumber}}}}};
    vendor["properties"]["EnableCollision"]={{"type","boolean"}};
    vendor["properties"]["ItemsProperty"]=text;
    vendor["properties"]["Items"]={{"type","array"},{"items",record}};
    vendor["properties"]["Items"]["items"]["properties"]["Order"]={{"type","integer"},{"minimum",0},{"maximum",1000000},{"description","Optional sort position within this offer Category. Lower numbers appear first; equal/missing positions retain source order."}};
    for(const auto& [field,schema]:json{{"MinPowerLevel",{{"type","integer"},{"minimum",0},{"maximum",100}}},
        {"MaxPowerLevel",{{"type","integer"},{"minimum",0},{"maximum",100}}},{"TimeOfDay",{{"enum",{"Any","Day","Night"}}}},
        {"QuestCompleted",text},{"QuestID",text},{"QuestState",{{"const","Complete"}}}}.items())
        vendor["properties"]["Items"]["items"]["properties"][field]=schema;
    vendor["properties"]["InteractionComponentClass"]=text;
    vendor["properties"]["VendorComponentClass"]=text;
    vendor["properties"]["InteractionProperties"]=record;
    vendor["properties"]["VendorProperties"]=record;
    const json vendorCollection={{"anyOf",{vendor,json{{"type","array"},{"items",vendor}},map(vendor)}}};
    result["vendors"]={{"anyOf",{vendorCollection,json{{"type","object"},{"required",{"Vendors"}},
        {"properties",{{"Vendors",vendorCollection}}}}}}};
    json npc={{"type","object"},{"additionalProperties",false},{"required",{"Id","Location"}},
        {"anyOf",{json{{"required",{"Mesh"}}},json{{"required",{"VisualSource"}}},json{{"required",{"Type","Appearance"}},{"properties",{{"Type",{{"const","Human"}}}}}}}},
        {"properties",json::object()}};
    for(const auto* field:{"Id","DisplayName","VisualSource","Mesh","Materials","IdleAnimation","Location","Rotation","Scale","EnableCollision"})
        npc["properties"][field]=vendor["properties"][field];
    npc["properties"]["Enabled"]={{"type","boolean"}};
    npc["properties"]["GroundReferenceZ"]=groundReference;
    npc["properties"]["GroundMigrationRadius"]=migrationRadius;
    npc["properties"]["GroundClearance"]=groundClearance;
    npc["properties"]["VendorID"]={{"type","string"},{"minLength",1},{"maxLength",257},{"pattern","^([^:\\r\\n\\t]+:)?[^:\\s]+$"},{"description","Direct Trade interaction: local store Id or Mod:Id. Omit for a visual-only NPC."}};
    npc["properties"]["MeshCollision"]={{"enum",{"Native","Pawn","None"}},{"description","AI Pawn uses the selected mesh's reinitialized PhysicsAsset and removes capsule pawn blocking; missing physics fails setup. AI Native preserves mesh defaults and capsule blocking; None disables mesh collision but retains capsule blocking. Humans use a body capsule, not equipment collision. Resources use authored static-mesh query collision for Native/Pawn and no capsule pawn blocking. EnableCollision=false disables all actor collision."}};
    npc["properties"]["DialogueID"]={{"type","string"},{"minLength",1},{"maxLength",257},{"pattern","^([^:\\r\\n\\t]+:)?[^:\\s]+$"},{"description","Native Talk interaction; local dialogue Id or Mod:Id. With VendorID, dialogue choices may open that bound store after closing the conversation."}};
    npc["properties"]["LoreID"]={{"type","string"},{"minLength",1},{"maxLength",257},{"pattern","^([^:\\r\\n\\t]+:)?[^:\\s]+$"},{"description","Preferred /lore reference: local lore Id or Mod:Id. Creates the direct Examine interaction. Do not combine with LoreEntry, DialogueID or VendorID."}};
    npc["properties"]["LoreEntry"]={{"type","string"},{"minLength",1},{"maxLength",1024},{"description","Direct Examine interaction: /lore entry ID or cooked lore asset path. Do not combine with DialogueID or VendorID."}};
    npc["properties"]["JournalEntries"]={{"type","array"},{"minItems",1},{"maxItems",32},{"uniqueItems",true},
        {"items",{{"type","string"},{"minLength",1},{"maxLength",1024}}},
        {"description","Unlock these registered journal/lore entries when this NPC is interacted with. Use local entry IDs, Mod:Id, or full cooked asset paths. Works alongside dialogue and shops; native player unlock confirmation is required."}};
    npc["properties"]["QuestID"]={{"type","string"},{"minLength",1},{"maxLength",257},{"pattern","^([^:\\r\\n\\t]+:)?[^:\\s]+$"},{"description","Associated /quests definition: local quest Id or Mod:Id. This records the NPC/quest relationship; dialogue choices still control acquisition and completion."}};
    npc["properties"]["Type"]={{"enum",{"AI","Human","Resource","Prop"}},{"default","AI"},{"description","Resource and Prop use an explicit StaticMesh on a neutral NPC, without harvesting, damage, drops or building behavior."}};
    json appearance={{"type","object"},{"additionalProperties",false},{"required",DragonWilds::HumanNpc::AppearanceKeys}};
    const json appearanceDescriptions={
        {"BodyType","Row name from DT_Customization_BodyType."},
        {"Head","Row name from DT_Customization_FaceType (the native FaceDataHandle)."},
        {"HairPreset","Row name from DT_Customization_HairPresets."},
        {"FacialHairPreset","Row name from DT_Customization_FacialHairPresets."},
        {"HairColor","Row name from DT_Customization_HairColor."},
        {"SkinTone","Row name from DT_Customization_SkinTone."},
        {"EyeColor","Row name from DT_Customization_EyeColor."},
        {"EyebrowColor","Row name from DT_Customization_EyebrowColor."}};
    for(const auto* key:DragonWilds::HumanNpc::AppearanceKeys)appearance["properties"][key]={{"type","string"},{"minLength",1},{"maxLength",128},{"description",appearanceDescriptions.at(key)}};
    npc["properties"]["Appearance"]=appearance;
    json equipment={{"type","object"},{"additionalProperties",false}};
    const json equipmentDescriptions={
        {"Head","WearableEquipmentData whose native Slot is Head."},
        {"Body","WearableEquipmentData whose native Slot is Body."},
        {"Legs","WearableEquipmentData whose native Slot is Legs."},
        {"Cape","WearableEquipmentData whose native Slot is Cape."},
        {"Trinket","WearableEquipmentData whose native Slot is Trinket."},
        {"Necklace","WearableEquipmentData whose native Slot is Necklace (1.0.1)."},
        {"Trinket2","Alias for Necklace. Must reference a native Necklace item; cannot accompany Necklace."},
        {"MainHand","HeldEquipmentData with native Slot HeldOnlyRight or HeldTwoHanded."},
        {"OffHand","HeldEquipmentData with native Slot HeldOnlyLeft. Cannot accompany a two-handed MainHand."}};
    const json equipmentReference={{"oneOf",{
        json{{"type","string"},{"pattern","^/[^\\r\\n\\t]+$"},{"maxLength",1024}},
        json{{"type","string"},{"pattern","^[A-Za-z0-9_-]{21}[AQgw]$"}}}}};
    for(const auto* key:DragonWilds::HumanNpc::EquipmentKeys) {
        equipment["properties"][key]=equipmentReference;
        equipment["properties"][key]["description"]=equipmentDescriptions.at(key);
    }
    equipment["not"]={{"required",{"Necklace","Trinket2"}}};
    npc["properties"]["Equipment"]=equipment;
    auto consequenceEquipment=equipment;
    consequenceEquipment["minProperties"]=1;
    consequenceEquipment["properties"].erase("MainHand");consequenceEquipment["properties"].erase("OffHand");
    npc["properties"]["EquipmentWhen"]={{"type","array"},{"minItems",1},{"maxItems",16},
        {"items",{{"type","object"},{"additionalProperties",false},{"required",{"Id","QuestCompleted","Policy","Equipment"}},
            {"properties",{{"Id",{{"type","string"},{"pattern","^[A-Za-z0-9_-]{1,64}$"}}},
                {"QuestCompleted",text},{"Policy",{{"const","WorldEverCompleted"}}},{"Equipment",consequenceEquipment}}}}},
        {"description","Human-only durable shared-world equipment consequence. Any authoritative player completion latches this rule for the world-save GUID, including after disconnect/restart. Rule IDs and wearable slots must not overlap; rewards remain per-character quest receipts. Back up RuneSchema saved/progress/worlds with world saves."}};
    npc["properties"]["HideWeapon"]={{"type","boolean"},{"default",false},{"description","Human only. Keeps MainHand and OffHand equipment data for pose selection but hides the rendered held weapon visuals."}};
    json poseNames=json::array(),heldPoseNames=json::array();
    for(const auto& preset:DragonWilds::HumanPose::Presets) {
        poseNames.push_back(preset.Name);
        if(preset.Mode==DragonWilds::HumanPose::Playback::Hold)heldPoseNames.push_back(preset.Name);
    }
    npc["properties"]["Pose"]={{"type","object"},{"oneOf",{json{{"required",{"Preset"}},{"not",{{"anyOf",{json{{"required",{"Asset"}}},json{{"required",{"Playback"}}}}}}}},json{{"required",{"Asset"}},{"not",{{"required",{"Preset"}}}}}}},{"additionalProperties",false},
        {"properties",{{"Preset",{{"enum",poseNames}}},{"Asset",{{"type","string"},{"pattern","^/"},{"minLength",2},{"maxLength",1024}}},{"Playback",{{"enum",{"Hold","Loop","Once"}}}},{"WeaponVisibility",{{"enum",{"Auto","Show","Hide"}}}},{"Time",{{"type","number"},{"minimum",0},{"maximum",60}}}}},
        {"if",{{"required",{"Time"}}}},{"then",{{"anyOf",{json{{"required",{"Preset"}},{"properties",{{"Preset",{{"enum",heldPoseNames}}}}}},json{{"required",{"Asset","Playback"}},{"properties",{{"Playback",{{"const","Hold"}}}}}}}}}},
        {"description","Human only. Equipment preserves the held item's pose, or uses Relaxed when empty-handed. Time samples held poses in seconds; must be below the loaded clip duration. IdleAnimation and Pose are mutually exclusive. Full-body idles/emotes do not preserve every weapon grip."}};
    npc["properties"]["DialoguePose"]=npc["properties"]["Pose"];
    npc["properties"]["DialoguePose"]["description"]="Human only. Optional concrete pose applied while dialogue is active; the authored Pose is restored when dialogue closes. Equipment is not supported here.";
    npc["properties"]["Ghost"]={{"type","object"},{"additionalProperties",false},{"properties",{{"Character",{{"type","boolean"}}},{"Equipment",{{"type","boolean"}}},{"Weapons",{{"type","boolean"}}}}}};
    json glowColor={{"type","object"},{"additionalProperties",false},{"required",{"R","G","B","A"}}};
    for(const auto* channel:{"R","G","B","A"})glowColor["properties"][channel]={{"type","number"},{"minimum",0},{"maximum",std::string(channel)=="A"?1:64}};
    npc["properties"]["VisualEffect"]={{"type","object"},{"additionalProperties",false},{"required",{"Type"}},
        {"properties",{{"Type",{{"const","Ghost Glow"}}},{"MainColor",glowColor},{"SecondaryColor",glowColor},
            {"Overlay",{{"type","boolean"},{"default",true}}},{"BodyMaterial",{{"type","boolean"},{"default",false}}}}},
        {"description","All NPC visual types. Applies to meshes, including human equipment/weapons, not nameplate widgets. Enable Overlay or BodyMaterial."}};
    const auto ghostVisual=npc["properties"]["VisualEffect"];
    const json boundedNumber={{"type","number"},{"minimum",-100000},{"maximum",100000}};
    json offset={{"type","object"},{"additionalProperties",false},{"required",{"X","Y","Z"}}};
    for(const auto* key:{"X","Y","Z"})offset["properties"][key]=boundedNumber;
    json parameterColor={{"type","object"},{"additionalProperties",false},{"required",{"R","G","B","A"}}};
    for(const auto* key:{"R","G","B","A"})parameterColor["properties"][key]=boundedNumber;
    const json parameter={{"anyOf",{json{{"type","boolean"}},boundedNumber,offset,parameterColor}}};
    const json npcNiagara={{"type","object"},{"additionalProperties",false},{"required",{"Type","System"}},
        {"properties",{{"Type",{{"const","Niagara"}}},{"System",{{"type","string"},{"minLength",3},{"maxLength",1024},{"pattern","^/[^\\r\\n\\t]+\\.[^\\r\\n\\t]+$"}}},
            {"LocationOffset",offset},{"Parameters",{{"type","object"},{"maxProperties",32},{"propertyNames",{{"maxLength",128},{"pattern","^User\\.[^\\r\\n\\t]*$"}}},{"additionalProperties",parameter}}}}}};
    npc["properties"]["VisualEffect"]={{"anyOf",{ghostVisual,npcNiagara}}};
    npc["properties"]["HideMesh"]={{"type","boolean"},{"description","Prop only: hide visual mesh while retaining collision."}};
    npc["properties"]["NoInteract"]={{"type","boolean"},{"default",false},{"description","Disable interaction and suppress VendorID, DialogueID, LoreID, LoreEntry and JournalEntries bindings without changing collision."}};
    npc["properties"]["HideName"]={{"type","boolean"},{"default",false},{"description","Hide the in-world NPC name independently of interaction. Map.ShowName controls map labels."}};
    npc["properties"]["TimeOfDay"]={{"type","string"},{"enum",{"Any","Day","Night"}},{"default","Any"},{"description","Native lifecycle gate. Day/Night NPCs exist only during that phase; authority removes and restores them at the game's dawn/dusk transition while respecting world-cell loading."}};
    json marker={{"type","object"},{"additionalProperties",false},{"properties",{{"Enabled",{{"type","boolean"},{"default",false}}},{"Icon",{{"type","string"},{"pattern","^/"},{"minLength",2},{"maxLength",1024}}}}}};
    marker["properties"]["Size"]={{"type","number"},{"minimum",1},{"maximum",4096}};
    npc["properties"]["Map"]=marker;
    npc["properties"]["Map"]["properties"]["SizeMode"]={{"type","string"},{"enum",{"Pixels","WorldUnits"}},{"default","Pixels"}};
    npc["properties"]["Map"]["properties"]["ShowName"]={{"type","boolean"},{"default",true},{"description","Show the NPC name on its map icon. False keeps the icon without a label; does not change in-world names."}};
    marker["properties"]["Height"]={{"type","number"},{"minimum",0},{"maximum",2000},{"default",220}};
    marker["properties"]["Scale"]={{"type","number"},{"minimum",0.01},{"maximum",5},{"default",0.35}};
    marker["properties"]["Distance"]={{"type","number"},{"minimum",100},{"maximum",100000},{"default",5000}};
    marker["properties"]["SizeMode"]={{"type","string"},{"enum",{"Scale","Pixels"}},{"default","Scale"}};
    npc["properties"]["OverheadIcon"]=marker;
    npc["allOf"]=json::array({json{
        {"if",{{"required",{"Type"}},{"properties",{{"Type",{{"const","Human"}}}}}}},
        {"then",{{"required",{"Appearance"}},{"not",{{"anyOf",{json{{"required",{"Mesh"}}},json{{"required",{"VisualSource"}}},json{{"required",{"Materials"}}}}}}}}},
        {"else",{{"not",{{"anyOf",{json{{"required",{"Appearance"}}},json{{"required",{"Equipment"}}},json{{"required",{"EquipmentWhen"}}},json{{"required",{"Pose"}}},json{{"required",{"DialoguePose"}}},json{{"required",{"Ghost"}}}}}}}}}
    }});
    npc["allOf"].push_back({{"not",{{"required",{"Pose","IdleAnimation"}}}}});
    npc["allOf"].push_back({{"not",{{"anyOf",{
        json{{"required",{"LoreID","LoreEntry"}}},json{{"required",{"LoreID","DialogueID"}}},
        json{{"required",{"LoreID","VendorID"}}},json{{"required",{"LoreEntry","DialogueID"}}},
        json{{"required",{"LoreEntry","VendorID"}}}}}}}});
    npc["allOf"].push_back({{"if",{{"required",{"Type"}},{"properties",{{"Type",{{"enum",{"Resource","Prop"}}}}}}}},
        {"then",{{"required",{"Mesh"}},{"properties",{{"Mesh",{{"type","string"},{"pattern","^/"}}}}},{"not",{{"anyOf",{json{{"required",{"VisualSource"}}},json{{"required",{"IdleAnimation"}}}}}}}}}});
    // NpcCatalog::AddNpc / HumanNpc::Validate rules.
    npc["properties"]["Id"]=localId;
    npc["properties"]["Scale"]["anyOf"].push_back({{"type","object"},{"additionalProperties",false},{"required",{"X","Y","Z"}},
        {"properties",{{"X",positiveNumber},{"Y",positiveNumber},{"Z",positiveNumber}}}});
    npc["properties"]["Multiplayer"]={{"description","Ignored pre-0.7.9 flag; one definition serves standalone and multiplayer."}};
    npc["properties"]["DialoguePose"]["not"]={{"required",{"Preset"}},{"properties",{{"Preset",{{"const","Equipment"}}}}}};
    npc["properties"]["EquipmentWhen"]["items"]["properties"]["QuestCompleted"]=reference;
    npc["properties"]["JournalEntries"]["items"]={{"type","string"},{"minLength",1},{"maxLength",1024},
        {"anyOf",{json{{"pattern",R"(^/[^\r\n\t]*$)"}},json{{"maxLength",257},{"pattern",reference["pattern"]}}}}};
    // Ghost Glow needs Overlay or BodyMaterial.
    npc["properties"]["VisualEffect"]["anyOf"][0]["not"]={{"properties",{{"Overlay",{{"const",false}}},{"BodyMaterial",{{"const",false}}}}},{"required",{"Overlay"}}};
    // LorePresentation (LoreBookPresentation::Parse): mesh/system object paths; Enabled needs a Prop lore book.
    const json lorePath={{"type","string"},{"minLength",1},{"maxLength",1024},{"pattern",R"(^/(?!.*\.\.)[^\r\n\t\\:\x00]*\.[^\r\n\t\\:\x00]*$)"}};
    npc["properties"]["LorePresentation"]={{"type","object"},{"additionalProperties",false},
        {"properties",{{"Enabled",{{"type","boolean"}}},{"UnreadMesh",lorePath},{"ReadMesh",lorePath},{"GlowSystem",{{"anyOf",{json{{"const",""}},lorePath}}}}}},
        {"description","Lore-book prop presentation: unread/read meshes and glow system. Enabled requires Type Prop with LoreID or LoreEntry."}};
    npc["allOf"].push_back({{"if",{{"required",{"LorePresentation"}},{"properties",{{"LorePresentation",{{"required",{"Enabled"}},{"properties",{{"Enabled",{{"const",true}}}}}}}}}}},
        {"then",{{"required",{"Type"}},{"properties",{{"Type",{{"const","Prop"}}}}},{"anyOf",{json{{"required",{"LoreID"}}},json{{"required",{"LoreEntry"}}}}}}}});
    // HideWeapon is Human-only; HideMesh is Prop-only; Human NPCs cannot use MeshCollision Pawn.
    npc["allOf"][0]["else"]["not"]["anyOf"].push_back({{"required",{"HideWeapon"}}});
    npc["allOf"][0]["then"]["properties"]["MeshCollision"]={{"not",{{"const","Pawn"}}}};
    npc["allOf"].push_back({{"if",{{"required",{"HideMesh"}}}},{"then",{{"required",{"Type"}},{"properties",{{"Type",{{"const","Prop"}}}}}}}});
    result["npc"]={{"anyOf",{many(npc),json{{"type","object"},{"required",{"Npcs"}},{"properties",{{"Npcs",many(npc)}}}}}}};
    json store={{"type","object"},{"additionalProperties",false},{"required",{"Id","Items"}},
        {"properties",json::object()}};
    for(const auto* field:{"Id","Items","MerchantName","VendorHeaderImage","Repairable","Masterworkable","DataTable","RowName","VendorProperties","CategoryRules"})
        store["properties"][field]=vendor["properties"][field];
    store["properties"]["Enabled"]={{"type","boolean"}};
    // NpcCatalog::AddStore and VendorOffers: store Id, at most 128 offers, each with Item, Currency and Price.
    store["properties"]["Id"]=localId;
    {
        const json questGate={{"type","string"},{"minLength",1},{"maxLength",512}};
        auto& items=store["properties"]["Items"];
        items["maxItems"]=128;
        auto& offer=items["items"];
        offer["required"]={"Item","Currency","Price"};
        offer["not"]={{"required",{"_RecipeSlot"}}};
        offer["dependencies"]["QuestState"]={"QuestID"};
        const json offerAsset={{"type","string"},{"minLength",2},{"maxLength",1024},{"pattern",R"(^/[^\r\n\t]*$)"}};
        offer["properties"]["Item"]=offerAsset;
        offer["properties"]["Currency"]=offerAsset;
        offer["properties"]["Price"]={{"type","integer"},{"minimum",0},{"maximum",2147483647}};
        offer["properties"]["Count"]={{"type","integer"},{"minimum",1},{"maximum",2147483647},{"default",1}};
        offer["properties"]["Category"]={{"type","string"},{"minLength",1},{"maxLength",128},{"pattern",R"(\S)"}};
        offer["properties"]["QuestCompleted"]=questGate;
        offer["properties"]["QuestID"]=questGate;
        auto& rule=store["properties"]["CategoryRules"]["items"];
        rule["properties"]["QuestCompleted"]=questGate;
        rule["properties"]["QuestID"]=questGate;
        rule["dependencies"]["QuestState"]={"QuestID"};
        // A rule needs a power, time (not Any) or completed-quest gate.
        rule["anyOf"]=json::array({json{{"required",{"MinPowerLevel"}}},json{{"required",{"MaxPowerLevel"}}},json{{"required",{"QuestCompleted"}}},
            json{{"required",{"QuestID"}}},json{{"required",{"TimeOfDay"}},{"properties",{{"TimeOfDay",{{"enum",{"Day","Night"}}}}}}}});
        store["properties"]["VendorHeaderImage"]["anyOf"][1]["pattern"]=R"(^/[^\r\n\t]*$)";
    }
    result["vendors"]={{"anyOf",json::array({many(store),
        json{{"type","object"},{"required",{"Vendors"}},{"additionalProperties",false},{"properties",{{"Vendors",many(store)}}}}})}};
    {
        // DragonWildsRawTableLoader::LoadDocument: table maps, a $Patch envelope, registry-patch and
        // character-customization documents, or arrays of any of these.
        json rawRow={{"type","object"},{"additionalProperties",true},
            {"propertyNames",{{"pattern",R"(^(?:[^$]|\$(?:PatchOnly|Append|Filters|Comment)$))"}}},
            {"description","Reflected row fields plus the row directives $PatchOnly, $Append, $Filters (wildcard keys only) and $Comment."}};
        rawRow["properties"]["$PatchOnly"]={{"type","boolean"},{"description","Only change an existing row; never add one."}};
        rawRow["properties"]["$Append"]={{"type","object"},{"additionalProperties",{{"type","array"}}},{"description","Array fields whose items are appended."}};
        rawRow["properties"]["$Comment"]=json::object();
        json wildcardFilter={{"type","object"},{"required",{"FieldName","Operation"}},
            {"anyOf",{json{{"required",{"Value"}}},json{{"required",{"Values"}}}}},
            {"description","Numeric fields take every operation; booleans and enums only Equals; text fields Equals, Contains, StartsWith and EndsWith."}};
        wildcardFilter["properties"]={{"FieldName",{{"type","string"},{"minLength",1}}},
            {"Operation",{{"enum",{"Equals","Equal","==","GreaterThan",">","GreaterThanOrEqual",">=","LessThan","<","LessThanOrEqual","<=","Contains","StartsWith","EndsWith"}}}},
            {"Value",{{"not",{{"type","array"}}}}},{"Values",{{"type","array"}}}};
        rawRow["properties"]["$Filters"]={{"type","array"},{"items",wildcardFilter},
            {"description","Wildcard row keys only: a matching row must pass every filter."}};
        json rawTable={{"type","object"},{"properties",{{"Rows",false}}},
            {"additionalProperties",{{"anyOf",{json{{"type","null"}},json{{"$ref","#/definitions/row"}}}}}},
            {"description","Row name (or a pattern containing '*', matched case-insensitively; '*' alone is every row) to row fields; null deletes the row. Copy rows directly, not FModel's Rows wrapper."}};
        json rawTables={{"type","object"},{"properties",{{"schema",false}}},
            {"not",{{"anyOf",{json{{"required",{"$Patch"}}},json{{"required",{"$Target"}}}}}}},
            {"patternProperties",{{"^[^$]",{{"$ref","#/definitions/table"}}}}},{"additionalProperties",true},
            {"description","DataTable name to rows. Top-level keys starting with $ are ignored."}};
        json rawPatch={{"type","object"},{"additionalProperties",false},{"required",{"$Patch","$Target"}},
            {"properties",{{"$Patch",{{"type","string"},{"pattern","^[^:]+:.+$"},{"description","DataTable:RowName of an existing row."}}},
                {"$Comment",text},{"$Target",{{"allOf",{json{{"$ref","#/definitions/row"}},json{{"minProperties",1}}}}}}}}};
        rawPatch["properties"]["$Target"]["not"]={{"anyOf",{json{{"required",{"$Patch"}}},json{{"required",{"$Target"}}},json{{"required",{"$Clone"}}},
            json{{"required",{"$Create"}}},json{{"required",{"$CloneFrom"}}},json{{"required",{"$clone"}}}}}};
        const json registryPatchDocument={{"type","object"},{"required",{"schema","modId","patches"}},
            {"properties",{{"schema",{{"const","runeschema.registry-patch/v1"}}},{"patches",{{"type","array"},{"minItems",1},{"maxItems",4096}}}}},
            {"description","Registry patch document; see registry-patch-v1.schema.json."}};
        const json customizationDocument={{"type","object"},{"required",{"schema","modId","entries"}},
            {"properties",{{"schema",{{"const","runeschema.character-customization/v1"}}},{"entries",{{"type","array"},{"maxItems",1024}}}}},
            {"description","Character customization document; see character-customization-v1.schema.json."}};
        result["raw"]={{"anyOf",{json{{"$ref","#/definitions/tables"}},rawPatch,registryPatchDocument,customizationDocument,
            json{{"type","array"},{"items",{{"$ref","#"}}}}}},
            {"definitions",{{"tables",rawTables},{"table",rawTable},{"row",rawRow}}}};
    }
    json choice={{"type","object"},{"additionalProperties",false},{"required",{"Id","Text"}},
        {"properties",{{"Id",localId},{"Text",{{"type","string"},{"minLength",1},{"maxLength",512}}},{"Next",localId},{"End",{{"const",true}}},{"Complete",{{"const",true}}}}},
        {"dependencies",{{"Complete",{"Next"}}}},
        {"oneOf",{json{{"required",{"Next"}}},json{{"required",{"End"}}}}}};
    choice["properties"]["Quest"]={{"type","object"},{"additionalProperties",false},{"required",{"Id","Action"}},
        {"properties",{{"Id",text},{"Action",{{"enum",{"Accept","TurnIn","Abandon"}}}}}}};
    choice["properties"]["Quest"]["properties"]["EntryID"]=text;
    choice["properties"]["Quest"]["dependencies"]["EntryID"]["properties"]["Action"]={{"const","Accept"}};
    choice["allOf"]=json::array({{{"not",{{"required",{"Quest","Complete"}}}}}});
    choice["properties"]["Event"]={{"type","object"},{"additionalProperties",false},{"required",{"Id","Action"}},
        {"properties",{{"Id",text},{"Action",{{"enum",{"Start","Cancel"}}}}}}};
    choice["allOf"].push_back({{"not",{{"required",{"Event","Complete"}}}}});
    json combined={{"if",{{"required",{"Event","Quest"}}}},{"then",{{"anyOf",json::array()}}}};
    const auto paired=[](const char* questAction,const char* eventAction) {
        json rule={{"properties",json::object()}};
        rule["properties"]["Quest"]["properties"]["Action"]={{"const",questAction}};
        rule["properties"]["Event"]["properties"]["Action"]={{"const",eventAction}};
        return rule;
    };
    combined["then"]["anyOf"].push_back(paired("Accept","Start"));
    combined["then"]["anyOf"].push_back(paired("Abandon","Cancel"));
    choice["allOf"].push_back(std::move(combined));
    choice["properties"]["VendorID"]=reference;
    choice["properties"]["Quest"]["properties"]["Id"]=reference;
    choice["properties"]["Quest"]["properties"]["EntryID"]=localId;
    choice["properties"]["Event"]["properties"]["Id"]=reference;
    // Quest and Event choices need Next or End, so they cannot open a store.
    choice["allOf"].push_back({{"not",{{"required",{"Quest","VendorID"}}}}});
    choice["allOf"].push_back({{"not",{{"required",{"Event","VendorID"}}}}});
    choice["properties"]["NpcGoAway"]={{"type","string"},{"minLength",1},{"maxLength",257},{"pattern",reference["pattern"]},
        {"description","Retire this mod NPC for the current server session after the choice executes. Use its Id or ModId:Id."}};
    choice["properties"]["VisualEffect"]={{"type","object"},{"additionalProperties",false},{"required",{"Action"}},
        {"properties",{{"Action",{{"enum",{"Activate","Deactivate"}}}},{"Effect",npcNiagara}}},
        {"allOf",json::array({
            json{{"if",{{"properties",{{"Action",{{"const","Activate"}}}}}}},{"then",{{"required",{"Effect"}}}}},
            json{{"if",{{"properties",{{"Action",{{"const","Deactivate"}}}}}}},{"then",{{"not",{{"required",{"Effect"}}}}}}}
        })},
        {"description","Server-authoritative Niagara side effect. Activate attaches the effect after the choice action succeeds; Deactivate removes the prior dialogue effect. The revision is presented locally by every client."}};
    choice["properties"]["WhenQuest"]={{"type","object"},{"additionalProperties",false},{"required",{"Id","States"}},
        {"properties",{{"Id",reference},
            {"States",{{"type","array"},{"minItems",1},{"maxItems",3},{"uniqueItems",true},{"items",{{"enum",{"NotStarted","Active","Completed"}}}}}},
            {"Stage",localId},{"ObjectivesComplete",{{"type","boolean"}}},{"RepeatReady",{{"type","boolean"}}}}}};
    choice["properties"]["WhenTimeOfDay"]={{"enum",{"Day","Night"}},{"description","Hide this branch unless the game's native time state matches."}};
    choice["properties"]["RequirementUnlock"]={{"type","object"},{"additionalProperties",false},{"minProperties",1},
        {"properties",{{"Quest",choice["properties"]["WhenQuest"]},{"TimeOfDay",choice["properties"]["WhenTimeOfDay"]}}},
        {"description","Player-specific unlock requirements evaluated before native conversation choices are populated. Unmet or unreadable requirements omit the branch completely; they never create a blank option."}};
    choice["allOf"].push_back({{"not",{{"anyOf",{
        json{{"required",{"RequirementUnlock","WhenQuest"}}},json{{"required",{"RequirementUnlock","WhenTimeOfDay"}}}}}}}});
    choice["oneOf"].push_back(json{{"required",{"VendorID"}}});
    const json questItem={{"type","string"},{"pattern",R"(^/[^\r\n\t]*$)"},{"minLength",1},{"maxLength",1024}};
    const json questCount={{"type","integer"},{"minimum",1},{"maximum",999}};
    const json questLocation={{"type","array"},{"minItems",3},{"maxItems",3},
        {"items",{{"type","number"},{"minimum",-100000000},{"maximum",100000000}}},
        {"description","Optional native quest objective position [X,Y,Z]. Marker lifecycle is experimental."}};
    // Only Z may be the "$" ground shorthand; X and Y stay numeric.
    auto eventLocation=questLocation;
    eventLocation["items"]=json::array({questLocation["items"],questLocation["items"],
        json{{"anyOf",json::array({questLocation["items"],json{{"type","string"},{"pattern","^\\$([+-][0-9]+(\\.[0-9]+)?)?$"}}})}}});
    eventLocation["additionalItems"]=false;
    json eventMember={{"type","object"},{"additionalProperties",false},{"required",{"SpawnID","Location"}},
        {"properties",{{"SpawnID",reference},{"Location",eventLocation},
            {"GroundToSurface",{{"type","boolean"},{"default",true},{"description","Trace this event member onto blocking ground. Disable only for an intentionally airborne actor and use a numeric Z."}}},
            {"GroundOffset",{{"type","number"},{"minimum",-100000},{"maximum",100000},{"default",0},{"description","Additional centimetres above or below RuneSchema's standard 10 cm ground clearance. Do not combine with the Location.Z $+offset shorthand."}}}}}};
    const json eventArea={{"type","object"},{"additionalProperties",false},{"required",{"Location","RadiusMeters"}},
        {"properties",{{"Location",questLocation},{"RadiusMeters",{{"type","number"},{"minimum",0.01},{"maximum",10000}}},
            {"Visibility",{{"enum",{"Auto","Always","Never"}}}}}}};
    json eventMessages={{"type","object"},{"additionalProperties",false},{"properties",json::object()}};
    for(const auto* field:{"Started","WaveStarted","BossStarted","Completed","Failed","Cancelled"})
        eventMessages["properties"][field]={{"type","string"},{"minLength",1},{"maxLength",512}};
    // A "$" Z already grounds the member: GroundOffset is refused and GroundToSurface must stay true.
    eventMember["allOf"]=json::array({json{{"if",{{"required",{"Location"}},{"properties",{{"Location",{{"items",json::array({json::object(),json::object(),json{{"type","string"}}})}}}}}}},
        {"then",{{"not",{{"required",{"GroundOffset"}}}},{"properties",{{"GroundToSurface",{{"const",true}}}}}}}}});
    const json healthStage={{"type","object"},{"additionalProperties",false},{"required",{"Percent","Message"}},
        {"properties",{{"Percent",{{"type","number"},{"exclusiveMinimum",0},{"exclusiveMaximum",100}}},
            {"Message",{{"type","string"},{"minLength",1},{"maxLength",512}}},{"SpawnID",reference}}}};
    // Pose and Emote must resolve to an animation (not the Equipment preset); Emote must play Once.
    json concretePose=npc["properties"]["Pose"];
    concretePose["allOf"].push_back({{"not",{{"required",{"Preset"}},{"properties",{{"Preset",{{"const","Equipment"}}}}}}}});
    json oncePose=concretePose;
    oncePose["allOf"].push_back({{"anyOf",{json{{"required",{"Preset"}},{"properties",{{"Preset",{{"enum",{"Yes","No","Wave","Point","NoWay","Celebrate"}}}}}}},
        json{{"required",{"Asset","Playback"}},{"properties",{{"Playback",{{"const","Once"}}}}}}}}});
    json eventAction={{"type","object"},{"additionalProperties",false},{"required",{"AfterSeconds","SpawnID"}},
        {"oneOf",json::array({json{{"required",{"Pose"}}},json{{"required",{"Emote"}}}})},
        {"properties",{{"AfterSeconds",{{"type","number"},{"minimum",0},{"maximum",900}}},{"SpawnID",reference},
            {"Pose",concretePose},{"Emote",oncePose}}}};
    eventAction["properties"]["Emote"]["description"]="One-shot human NPC animation applied after the event delay.";
    const json eventContract={{"type","object"},{"additionalProperties",false},{"required",{"QuestID"}},
        {"properties",{{"QuestID",reference},
            {"SpawnOrigin",{{"enum",{"World","Participant"}},{"default","World"}}},
            {"ActivationRadiusMeters",{{"type","number"},{"minimum",1},{"maximum",100},{"default",15}}},
            {"ExitGraceSeconds",{{"type","number"},{"minimum",0},{"maximum",60},{"default",10}}}}}};
    result["events"]=many({{"type","object"},{"additionalProperties",false},{"required",{"Id","Waves"}},
        {"properties",{{"Id",text},{"TimeoutSeconds",{{"type","number"},{"minimum",10},{"maximum",900},{"default",300}}},
            {"Scope",{{"enum",{"Participant","Party","World"}}}},{"TimeOfDay",{{"enum",{"Any","Day","Night"}}}},
            {"SpawnTimeOfDay",{{"enum",{"Any","Day","Night"}},{"description","Native time state required when event actors appear. Replaces legacy TimeOfDay."}}},
            {"DespawnTimeOfDay",{{"enum",{"Day","Night"}},{"description","Retire event actors and restore event weather when this native time state begins."}}},
            {"Weather",{{"enum",{"Sunny","Cloudy","Fog","Rain_Light","Rain_Heavy","Rain_Storm","Rain_LightningStorm","Sandstorm","Velgar_BossFight"}}}},
            {"Area",eventArea},{"Contract",eventContract},{"Messages",eventMessages},
            {"Video",videoSpec({"Started","WaveStarted","BossStarted","Completed","Failed"},"Started",false,"Simple","Optional Bink video/movie (cooked UBinkMediaPlayer path or mod-relative .bk2) played on an event trigger. Exclusive with Videos.")},
            {"Videos",{{"type","array"},{"minItems",1},{"maxItems",8},{"items",videoSpec({"Started","WaveStarted","BossStarted","Completed","Failed"},"Started",false,"Simple","Bink video/movie played on an event trigger.")},{"description","Optional list of 1..8 Bink videos/movies played on event triggers. Exclusive with Video."}}},
            {"HealthStages",{{"type","array"},{"minItems",1},{"maxItems",16},{"items",healthStage},{"description","Health-threshold taunts sent through the native text-notification route. Optional SpawnID limits a threshold to one event spawn template."}}},
            {"Actions",{{"type","array"},{"minItems",1},{"maxItems",32},{"items",eventAction},{"description","Delayed pose or emote actions applied to live event actors matching SpawnID."}}},
            {"Waves",{{"type","array"},{"minItems",1},{"maxItems",8},{"items",{{"type","array"},{"minItems",1},{"maxItems",16},{"items",eventMember}}}}}}}});
    const json contractCondition={{"if",{{"required",{"Contract"}}}},{"then",{{"required",{"Area"}},
        {"properties",{{"Scope",{{"const","Participant"}}}}},{"not",{{"required",{"DespawnTimeOfDay"}}}}}}};
    // Legacy TimeOfDay and SpawnTimeOfDay are exclusive in both the single-event and array forms.
    const json oneSpawnTime={{"not",{{"required",{"TimeOfDay","SpawnTimeOfDay"}}}}};
    const json oneEventVideo={{"not",{{"required",{"Video","Videos"}}}}};
    for(auto* event:{&result["events"]["anyOf"][0],&result["events"]["anyOf"][1]["items"]}) {
        (*event)["properties"]["Id"]=reference;
        (*event)["allOf"].push_back(oneSpawnTime);
        (*event)["allOf"].push_back(contractCondition);
        (*event)["allOf"].push_back(oneEventVideo);
    }
    json eventSpawn={{"type","object"},{"additionalProperties",false},{"required",{"Id","Type","EventOnly","AIClass"}},
        {"properties",{{"Id",reference},{"Type",{{"const","AISpawnPoint"}}},{"EventOnly",{{"const",true}}},
            {"AIClass",{{"type","string"},{"pattern","^/"},{"maxLength",1024}}},{"DisplayName",{{"type","string"},{"minLength",1},{"maxLength",128}}},{"BossName",{{"type","string"},{"minLength",1},{"maxLength",128}}},{"Scale",{{"type","number"},{"minimum",0.01},{"maximum",100}}}}}};
    result["spawns"]["items"]["allOf"]=json::array({{{"if",{{"required",{"EventOnly"}}}},{"then",eventSpawn}}});
    result["spawns"]["items"]["allOf"].push_back({{"if",{{"required",{"Type"}},{"properties",{{"Type",{{"const","BuildingPiece"}}}}}}},
        {"then",{{"required",{"Id","Type","Building","Location"}},
            {"properties",{{"AllowDeconstruction",{{"const",true}}},{"TimeOfDay",{{"const","Any"}}},{"UseNativeRespawn",{{"const",false}}},{"PersistAfterCondition",{{"const",true}}},{"DuplicateRadius",{{"exclusiveMinimum",0}}}}},
            {"not",{{"anyOf",{json{{"required",{"QuestActive"}}},json{{"required",{"EventActive"}}}}}}}}}});
    result["spawns"]["items"]["allOf"][0]["then"]["properties"]["GroundMigrationRadius"]=migrationRadius;
    result["spawns"]["items"]["allOf"][0]["then"]["properties"]["VisualEffect"]=ghostVisual;
    result["spawns"]["items"]["allOf"][0]["then"]["properties"]["PowerLevel"]={{"type","integer"},{"minimum",1},{"maximum",100}};
    result["spawns"]["items"]["allOf"][0]["then"]["properties"]["LootRow"]={{"type","string"},{"minLength",1},{"maxLength",256},{"pattern","^[^\\r\\n\\t]+$"}};
    result["spawns"]["items"]["allOf"][0]["then"]["properties"]["AdditionalDrops"]=result["spawns"]["items"]["properties"]["AdditionalDrops"];
    {
        // DragonWildsSpawnLoader rules for ordinary placements.
        auto& spawn=result["spawns"]["items"];
        // Scale: a number or an {X,Y,Z} object (JsonHelpers::ParseVector); arrays are refused.
        const json scaleComponent={{"type","number"},{"minimum",0.01},{"maximum",100}};
        spawn["properties"]["Scale"]={{"anyOf",{scaleComponent,json{{"type","object"},{"additionalProperties",false},{"required",{"X","Y","Z"}},
            {"properties",{{"X",scaleComponent},{"Y",scaleComponent},{"Z",scaleComponent}}}}}},
            {"description","Uniform number or {X,Y,Z} actor scale. Every component accepts 0.01 through 100."}};
        // AISpawnPoint keeps the native power level with -1 (AuthoringPolicy::ValidatePower); event templates do not.
        spawn["properties"]["PowerLevel"]["anyOf"]=json::array({json{{"const",-1}},json{{"minimum",1},{"maximum",100}}});
        spawn["properties"]["PowerLevel"].erase("minimum");spawn["properties"]["PowerLevel"].erase("maximum");
        for(const auto* field:{"QuestCompleted","QuestActive","EventActive"})spawn["properties"][field]["pattern"]=reference["pattern"];
        spawn["properties"]["Type"]={{"enum",{"AISpawnPoint","Actor","BuildingProp","BuildingPiece","StaticAssembly","RemoveActor"}}};
        spawn["properties"]["Id"]={{"type","string"},{"minLength",1}};
        spawn["properties"]["Radius"]={{"type","number"},{"exclusiveMinimum",0},{"description","RemoveActor search radius."}};
        const json activeOnlyActor={{"required",{"Type"}},{"properties",{{"Type",{{"const","Actor"}}}}}};
        spawn["dependencies"]["QuestActive"]=activeOnlyActor;
        spawn["dependencies"]["QuestActive"]["not"]={{"anyOf",{json{{"required",{"EventActive"}}},json{{"required",{"QuestCompleted"}}},json{{"required",{"TimeOfDay"}}},json{{"required",{"UseNativeRespawn"}}}}}};
        spawn["dependencies"]["EventActive"]=activeOnlyActor;
        spawn["dependencies"]["EventActive"]["not"]={{"anyOf",{json{{"required",{"QuestActive"}}},json{{"required",{"QuestCompleted"}}},json{{"required",{"TimeOfDay"}}},json{{"required",{"UseNativeRespawn"}}}}}};
        const json dropTypes={{"required",{"Type"}},{"properties",{{"Type",{{"enum",{"AISpawnPoint","Actor"}}}}}}};
        spawn["dependencies"]["AdditionalDrops"]=dropTypes;
        spawn["dependencies"]["Grid"]=dropTypes;
        spawn["dependencies"]["Grid"]["not"]={{"required",{"EventOnly"}}};
        // A "$" Z already resolves ground, so GroundOffset is refused with it.
        spawn["allOf"].push_back({{"if",{{"required",{"Location"}},{"properties",{{"Location",{{"anyOf",{
                json{{"type","array"},{"items",json::array({json::object(),json::object(),json{{"type","string"}}})}},
                json{{"type","object"},{"required",{"Z"}},{"properties",{{"Z",{{"type","string"}}}}}}}}}}}}}},
            {"then",{{"not",{{"required",{"GroundOffset"}}}}}}});
        spawn["allOf"].push_back({{"if",{{"required",{"Type"}},{"properties",{{"Type",{{"const","RemoveActor"}}}}}}},
            {"then",{{"required",{"Class"}},{"not",{{"anyOf",{json{{"required",{"GroundMigrationRadius"}}},json{{"required",{"GroundClearance"}}}}}}}}}});
        json buildingProp={{"required",{"Id","Building"}},{"properties",{{"UseNativeRespawn",{{"const",false}}}}}};
        buildingProp["properties"]["Properties"]["not"]["anyOf"]=json::array({json{{"required",{"BuildingPieceData"}}},json{{"required",{"BuildingData"}}},
            json{{"required",{"BuildingPiece"}}},json{{"required",{"BuildingPieceDataIndex"}}}});
        spawn["allOf"].push_back({{"if",{{"required",{"Type"}},{"properties",{{"Type",{{"const","BuildingProp"}}}}}}},{"then",buildingProp}});
        spawn["allOf"].push_back({{"if",{{"required",{"Type","UseNativeRespawn"}},{"properties",{{"Type",{{"const","Actor"}}},{"UseNativeRespawn",{{"const",true}}}}}}},
            {"then",{{"properties",{{"TimeOfDay",{{"const","Any"}}}}}}}});
    }
    result["quests"]=many({{"type","object"},{"additionalProperties",false},{"required",{"Id","PersistenceID","Title","Description","Objective","Reward"}},
        {"properties",{{"Id",reference},{"PersistenceID",{{"type","string"},{"pattern","^[A-Za-z0-9_-]{21}[AQgw]$"}}},
            {"Title",{{"type","string"},{"minLength",1},{"maxLength",256}}},{"Description",{{"type","string"},{"minLength",1},{"maxLength",4096}}},
            {"Objective",{{"type","object"},{"additionalProperties",false},{"required",{"Id","Text","Item","Count"}},
                {"dependencies",{{"RadiusMeters",{"Location"}}}},
                {"properties",{{"Id",localId},{"Text",{{"type","string"},{"minLength",1},{"maxLength",1024}}},{"Item",questItem},{"Count",questCount},{"Location",questLocation},
                    {"RadiusMeters",{{"type","number"},{"minimum",0.01},{"maximum",10000},{"description","Optional search-area radius in meters from Location; omit for the existing point marker."}}}}}}},
            {"Reward",{{"type","object"},{"additionalProperties",false},{"required",{"Item","Count"}},
                {"properties",{{"Item",questItem},{"Count",questCount},{"TimeOfDay",{{"enum",{"Any","Day","Night"}},{"default","Any"},{"description","Hold delivery until the authoritative native time phase matches; quest progress and the unclaimed receipt remain intact."}}}}}}}}}});
    auto killObjective=result["quests"]["anyOf"][0]["properties"]["Objective"];
    killObjective["required"]={"Id","Text","Count","Type","AIClasses"};
    killObjective["properties"].erase("Item");
    killObjective["properties"]["Type"]={{"const","Kill"}};
    killObjective["properties"]["AIClasses"]={{"type","array"},{"minItems",1},{"maxItems",32},{"uniqueItems",true},{"items",{{"type","string"},{"pattern",R"(^/[^\r\n\t]*$)"},{"maxLength",1024}}}};
    killObjective["properties"]["IncludeDerived"]={{"type","boolean"},{"default",true}};
    killObjective["properties"]["EventID"]=text;
    killObjective["properties"]["SpawnID"]=text;
    killObjective["dependencies"]["SpawnID"]={"EventID"};
    killObjective["description"]="Kill objective: native counter keyed by objective Id; credited local authoritative player only. Candidate requires live death and reload verification.";
    auto collectObjective=result["quests"]["anyOf"][0]["properties"]["Objective"];
    collectObjective["properties"]["Type"]={{"const","Collect"}};
    for(auto* objective:{&collectObjective,&killObjective}) {
        for(const auto* key:{"SubobjectiveDescription","Hint","QuestDescriptionOverride"})
            (*objective)["properties"][key]={{"type","string"},{"minLength",1},{"maxLength",std::string_view(key)=="QuestDescriptionOverride"?2048:1024}};
        (*objective)["properties"]["Hidden"]={{"type","boolean"},{"default",false}};
        (*objective)["properties"]["Optional"]={{"type","boolean"},{"default",false}};
        (*objective)["properties"]["ProgressText"]={{"type","string"},{"minLength",1},{"maxLength",1024},{"description","Live objective template. Supports {current}, {required}, {remaining}, and repeat-safe {run}; for example: Run {run}: kill {remaining} more goblins."}};
        (*objective)["properties"]["CompleteText"]={{"type","string"},{"minLength",1},{"maxLength",1024},{"description","Optional text shown when this objective reaches its required count."}};
        (*objective)["properties"]["AnnounceProgress"]={{"type","boolean"},{"default",false},{"description","Push the expanded progress text through the native player text-notification route whenever credited progress changes."}};
        (*objective)["properties"]["Video"]=videoSpec({"Active","Complete","Both"},"Active",false,"Simple","Optional Bink video (cooked UBinkMediaPlayer path or mod-relative .bk2) played when this objective becomes active or completes.");
        // A hidden objective must also be optional.
        (*objective)["if"]={{"required",{"Hidden"}},{"properties",{{"Hidden",{{"const",true}}}}}};
        (*objective)["then"]={{"required",{"Optional"}},{"properties",{{"Optional",{{"const",true}}}}}};
    }
    auto acquireObjective=collectObjective;
    acquireObjective["properties"]["Type"]={{"const","Acquire"}};
    acquireObjective["required"].push_back("Type");
    acquireObjective["description"]="Positive inventory additions after acceptance. Any source counts; AOR checks player location. No items consumed at turn-in. Candidate requires multiplayer verification.";
    const json objectives={{"oneOf",{collectObjective,killObjective,acquireObjective}}};
    result["quests"]["anyOf"][0]["properties"]["Objective"]=objectives;
    result["quests"]["anyOf"][1]["items"]["properties"]["Objective"]=objectives;
    json repeatReset={{"type","object"},{"additionalProperties",false},{"required",{"Frequency"}}};
    repeatReset["properties"]["Frequency"]={{"enum",{"Daily","Weekly"}}};
    repeatReset["properties"]["HourUTC"]={{"type","integer"},{"minimum",0},{"maximum",23},{"default",0}};
    repeatReset["properties"]["MinuteUTC"]={{"type","integer"},{"minimum",0},{"maximum",59},{"default",0}};
    repeatReset["properties"]["WeekdayUTC"]={{"type","integer"},{"minimum",0},{"maximum",6},{"description","Monday=0; required for Weekly, forbidden for Daily."}};
    repeatReset["if"]["properties"]["Frequency"]={{"const","Weekly"}};
    repeatReset["then"]["required"]={"WeekdayUTC"};
    repeatReset["else"]["not"]["required"]={"WeekdayUTC"};
    for(auto* questSchema:{&result["quests"]["anyOf"][0],&result["quests"]["anyOf"][1]["items"]}) {
        (*questSchema)["required"]={"Id","PersistenceID","Title","Description","Reward"};
        (*questSchema)["oneOf"]=json::array({{{"required",{"Objective"}},{"not",{{"required",{"Stages"}}}}},{{"required",{"Stages"}},{"not",{{"required",{"Objective"}}}}}});
        (*questSchema)["properties"]["Stages"]={{"type","array"},{"minItems",1},{"maxItems",32},
            {"items",{{"type","object"},{"additionalProperties",false},{"required",{"Id","Objectives"}},
                {"properties",{{"Id",{{"type","string"},{"pattern","^[A-Za-z0-9_-]{1,64}$"}}},
                    {"Completion",{{"enum",{"All","Any"}},{"default","All"},{"description","Any completes on the first successful alternative, consumes only that hand-in route, and uses one quest reward receipt. Any requires at least two visible mandatory objectives."}}},
                    {"Objectives",{{"type","array"},{"minItems",1},{"maxItems",16},{"items",objectives}}}}}}}};
        auto& stageSchema=(*questSchema)["properties"]["Stages"]["items"];
        stageSchema["properties"]["Id"]["not"]={{"const","__ready"}};
        // Stage objective Ids are short tokens; every stage keeps at least one mandatory objective.
        stageSchema["properties"]["Objectives"]["items"]={{"allOf",{objectives,json{{"properties",{{"Id",{{"pattern","^[A-Za-z0-9_-]{1,64}$"}}}}}}}}};
        stageSchema["properties"]["Objectives"]["contains"]={{"not",{{"required",{"Optional"}},{"properties",{{"Optional",{{"const",true}}}}}}}};
        // A single (non-staged) Objective cannot be Hidden or Optional, and ResultTiers cannot use RequiresObjectives.
        (*questSchema)["allOf"].push_back({{"if",{{"required",{"Objective"}}}},{"then",{{"properties",{
            {"Objective",{{"properties",{{"Hidden",{{"const",false}}},{"Optional",{{"const",false}}}}}}},
            {"ResultTiers",{{"items",{{"not",{{"required",{"RequiresObjectives"}}}}}}}}}}}}});
        stageSchema["if"]={{"required",{"Completion"}},{"properties",{{"Completion",{{"const","Any"}}}}}};
        stageSchema["then"]["properties"]["Objectives"]={{"minItems",2},{"items",{{"properties",{{"Optional",{{"const",false}}},{"Hidden",{{"const",false}}}}}}}};
        (*questSchema)["properties"]["Category"]={{"enum",{"Regular","Story","Task"}},{"default","Regular"},{"description","Task uses the game's green task-quest presentation."}};
        (*questSchema)["properties"]["Icon"]={{"type","string"},{"maxLength",2048},
            {"pattern",R"(^(?:$|/(?!.*//)(?!.*[\\:\u0000-\u001f\u007f])[^.]+/[^/.]+\.[^/.]+)$)"},
            {"description","Optional quest-board texture object path. Empty uses fallback artwork; URLs and filesystem paths are unsupported."}};
        (*questSchema)["properties"]["Video"]=videoSpec({"Accept","Complete","Both"},"Accept",false,"Simple","Optional Bink video/movie (cooked UBinkMediaPlayer path or mod-relative .bk2) played on quest accept or completion. Exclusive with Videos.");
        (*questSchema)["properties"]["Videos"]={{"type","array"},{"minItems",1},{"maxItems",8},
            {"items",videoSpec({"Accept","Complete","Both"},"Accept",false,"Simple","Bink video/movie played on quest accept or completion.")},
            {"description","Optional list of 1..8 Bink videos/movies played on quest accept or completion. Exclusive with Video."}};
        (*questSchema)["allOf"].push_back({{"not",{{"required",{"Video","Videos"}}}}});
        (*questSchema)["properties"]["CompletedDescription"]={{"type","string"},{"minLength",1},{"maxLength",2048},{"description","Native completed quest description; omitted values inherit Description."}};
        (*questSchema)["properties"]["Region"]={{"type","string"},{"minLength",1},{"maxLength",80},{"pattern","^(EQuestRegion::)?(?!(?:None|MAX)$)[A-Za-z0-9_]{1,64}$"},{"description","Native EQuestRegion name, resolved by reflected enum rather than a numeric ID. Current names: Brynmoor, Ghornfell, Fellhollow, Dowdun_Reach, Umbral_Sands, Scorned_Wilderness. None/MAX are not regions. Omit for legacy behavior; no location is guessed."}};
        (*questSchema)["properties"]["HideInQuestList"]={{"type","boolean"},{"default",false}};
        (*questSchema)["properties"]["ShowInCompletedQuestList"]={{"type","boolean"},{"default",true},{"description","Expose the quest in the native completed list after native completion. Does not complete it or grant rewards."}};
        (*questSchema)["properties"]["TimeOfDay"]={{"enum",{"Any","Day","Night"}},{"default","Any"},{"description","Acceptance gate evaluated from the game's native time state. Active quest progress remains intact across later day/night transitions."}};
        (*questSchema)["properties"]["Prerequisites"]={{"type","array"},{"maxItems",32},{"uniqueItems",true},{"items",reference}};
        (*questSchema)["properties"]["Repeatable"]={{"type","boolean"},{"default",false}};
        (*questSchema)["properties"]["Completion"]={{"type","string"},{"enum",{"ReturnToNPC","Automatic"}},{"default","ReturnToNPC"}};
        (*questSchema)["properties"]["Repeat"]={{"type","object"},{"additionalProperties",false},
            {"properties",{{"CooldownSeconds",{{"type","integer"},{"minimum",0},{"maximum",31536000}}},{"Reset",repeatReset},
                {"RewardMultiplierPerRun",{{"type","number"},{"minimum",0},{"maximum",10},{"default",0},{"description","Additive multiplier applied for each run after the first."}}},
                {"MaximumRewardMultiplier",{{"type","number"},{"minimum",1},{"maximum",100},{"default",1},{"description","Required cap when RewardMultiplierPerRun is greater than zero."}}}}},
            {"description","Cooldown starts at completion. UTC daily/weekly reset may be used alone or combined; all specified gates must pass. Never starts a new run automatically."},
            {"if",{{"required",{"RewardMultiplierPerRun"}},{"properties",{{"RewardMultiplierPerRun",{{"exclusiveMinimum",0}}}}}}},
            {"then",{{"required",{"MaximumRewardMultiplier"}}}}};
        auto costAmount=(*questSchema)["properties"]["Reward"];
        costAmount["properties"].erase("TimeOfDay");
        (*questSchema)["properties"]["StartCost"]=costAmount;
        (*questSchema)["properties"]["RepeatReward"]=(*questSchema)["properties"]["Reward"];
        (*questSchema)["dependencies"]["RepeatReward"]={{"required",{"Repeatable"}},{"properties",{{"Repeatable",{{"const",true}}}}}};
        const auto amount=(*questSchema)["properties"]["Reward"];
        (*questSchema)["properties"]["EntryOptions"]={{"type","array"},{"minItems",1},{"maxItems",8},
            {"items",{{"type","object"},{"additionalProperties",false},{"required",{"Id","Cost"}},{"properties",{{"Id",localId},{"Cost",costAmount}}}}}};
        json tier={{"type","object"},{"additionalProperties",false},{"required",{"Id","Priority","Reward"}}};
        tier["properties"]["Id"]=localId;tier["properties"]["EntryID"]=localId;tier["properties"]["Reward"]=amount;
        tier["properties"]["RequiresObjectives"]={{"type","array"},{"minItems",1},{"maxItems",128},{"uniqueItems",true},
            {"items",{{"type","string"},{"pattern","^[A-Za-z0-9_-]{1,64}:[A-Za-z0-9_-]{1,64}$"}}}};
        tier["properties"]["Priority"]={{"type","integer"},{"minimum",-100000},{"maximum",100000}};
        tier["properties"]["MaxElapsedSeconds"]={{"type","integer"},{"minimum",1},{"maximum",31536000},
            {"description","Accept to confirmed kill-goal completion, or to first eligible fetch hand-in attempt. Includes offline time. Missing timing does not qualify."}};
        (*questSchema)["properties"]["ResultTiers"]={{"type","array"},{"minItems",1},{"maxItems",16},{"items",tier},
            {"description","Highest unique Priority among matching entry/time conditions replaces the base Reward; never stacks."}};
        (*questSchema)["not"]["required"]={"StartCost","EntryOptions"};
        (*questSchema)["dependencies"]["Repeat"]={{"required",{"Repeatable"}},{"properties",{{"Repeatable",{{"const",true}}}}}};
    }
    json dialogueNode={{"type","object"},{"additionalProperties",false},{"required",{"Text","Choices"}},
        {"properties",{{"Text",{{"type","string"},{"minLength",1},{"maxLength",4096}}},{"Choices",{{"type","array"},{"minItems",1},{"maxItems",4},{"items",choice}}}}}};
    dialogueNode["properties"]["Pose"]=concretePose;
    dialogueNode["properties"]["Emote"]=oncePose;
    dialogueNode["properties"]["Emote"]["description"]="Human NPC animation played once when this node is entered. Asset cues must use Playback Once.";
    // Every node keeps at least one ungated choice.
    dialogueNode["properties"]["Choices"]["contains"]={{"not",{{"anyOf",{json{{"required",{"WhenQuest"}}},json{{"required",{"WhenTimeOfDay"}}},json{{"required",{"RequirementUnlock"}}}}}}}};
    result["dialogue"]=many({{"type","object"},{"additionalProperties",false},{"required",{"Id","Entry","Nodes"}},
        {"properties",{{"Id",reference},{"Entry",localId},{"CompletedEntry",localId},
            {"Completion",{{"type","object"},{"additionalProperties",false},{"required",{"Flag","Item","Count"}},
                {"properties",{{"Flag",reference},{"Item",{{"type","string"},{"pattern",R"(^/[^\r\n\t]*$)"},{"maxLength",1024}}},{"Count",{{"type","integer"},{"minimum",1},{"maximum",999}}}}}}},
            {"Nodes",{{"type","object"},{"minProperties",1},{"maxProperties",128},{"propertyNames",{{"pattern",R"(^[^:\r\n\t ]{1,128}$)"}}},{"additionalProperties",dialogueNode}}}}},
        {"dependencies",{{"CompletedEntry",{"Completion"}}}}});
    // Enums: names are appended to an existing enum, without the "Enum::" prefix; ESkill belongs to the skills loader.
    result["enums"]=map({{"type","array"},{"items",{{"type","string"},{"pattern","^[^:]*$"}}}});
    result["enums"]["propertyNames"]={{"minLength",1}};
    result["enums"]["properties"]["ESkill"]=false;
    // Strings (StringReplacementRules.h): replacements are non-empty; an array joins its lines with CRLF.
    const json replacementLines={{"type","array"},{"minItems",1},{"items",text},
        {"anyOf",{json{{"minItems",2}},json{{"items",{{"minLength",1}}}}}}};
    const json replacement={{"anyOf",{json{{"type","string"},{"minLength",1}},replacementLines}}};
    result["strings"]={{"type","object"},{"propertyNames",{{"minLength",1}}},{"additionalProperties",{{"anyOf",{replacement,
        {{"type","object"},{"propertyNames",{{"minLength",1}}},{"additionalProperties",replacement}}}}}}};
    // A canonical virtual definition id (VirtualDefinitionId::IsCanonical): Mod:Category/Id, no "..", "//" or leading "/".
    const json virtualDefinitionId={{"type","string"},{"pattern",R"(^[A-Za-z0-9_.-]+:(?!/)[A-Za-z0-9_./-]*[A-Za-z0-9_.-]$)"},{"not",{{"pattern",R"(\.\.|//)"}}}};
    const json equipmentEffectReference={{"type","string"},
        {"anyOf",json::array({virtualDefinitionId,json{{"pattern",R"(^/[\s\S]*\.[\s\S]*_C$)"}}})},
        {"description","A gameplay-effect definition id (Mod:Category/Id) or a cooked class path ending in _C."}};
    json equipmentEffectRule={{"type","object"},{"additionalProperties",false},{"required",{"Mode"}}};
    equipmentEffectRule["properties"]["Mode"]={{"enum",{"Replace","Append","Clear"}}};
    equipmentEffectRule["properties"]["Effects"]={{"type","array"},{"maxItems",64},{"items",equipmentEffectReference}};
    equipmentEffectRule["properties"]["$Comment"]=text;
    // Clear takes no effects (an empty array is allowed); Replace and Append need 1..64.
    equipmentEffectRule["if"]={{"properties",{{"Mode",{{"const","Clear"}}}}}};
    equipmentEffectRule["then"]={{"properties",{{"Effects",{{"maxItems",0}}}}}};
    equipmentEffectRule["else"]={{"required",{"Effects"}},{"properties",{{"Effects",{{"minItems",1}}}}}};
    const json equipmentEffects={{"type","object"},{"maxProperties",256},{"propertyNames",{{"maxLength",1024},{"pattern",R"(^/[\s\S]*\.)"}}},
        {"additionalProperties",equipmentEffectRule}};
    const json equipmentAssetReference={{"type","string"},{"pattern",R"(^/[^\r\n\t]*\.[^\r\n\t]*$)"},{"not",{{"pattern",R"(\.\.)"}}},{"maxLength",1024}};
    // SurgeEvadeLegs and Shadowveil keys: exact /Game/Package.Asset paths of at most 512 bytes (SurgeEvadeRules.h, ShadowveilRules.h).
    const json wearablePathKey={{"maxLength",512},{"pattern",R"(^/Game/[^*?:\\\x00-\x1f]*\.[^*?:\\\x00-\x1f]*$)"}};
    json shadowveilPreserve={{"type","object"},{"additionalProperties",false},{"required",{"PreserveOn"}}};
    shadowveilPreserve["properties"]["PreserveOn"]={{"type","array"},{"maxItems",5},{"uniqueItems",true},
        {"items",{{"enum",{"MeleeAttack","RangedAttack","Evade","MagicAttack","UtilityCast"}}}}};
    json shadowveilWearables={{"type","object"},{"maxProperties",64},{"propertyNames",wearablePathKey},
        {"description","Wearable path to false (no preservation) or {PreserveOn: [actions]}."}};
    shadowveilWearables["additionalProperties"]["anyOf"]=json::array({json{{"const",false}},shadowveilPreserve});
    json equipmentItemRule={{"type","object"},{"minProperties",1},{"additionalProperties",false},
        {"properties",{{"AssociatedSkill",equipmentAssetReference},{"SkillUsed",equipmentAssetReference},
            {"SkillPerkRequiredToEquip",equipmentAssetReference},{"GrantedEffects",equipmentEffectRule},
            {"Properties",{{"type","object"},{"minProperties",1},{"maxProperties",128},
                {"propertyNames",{{"pattern",R"(^(?!\$)(?!(?:PersistenceID|InternalName|GrantedEffects|AssociatedSkill|SkillUsed|SkillPerkRequiredToEquip)$)[\s\S]{1,256}$)"}}},
                {"additionalProperties",true},{"description","Additional reflected fields already exposed by the resolved equipment ItemData class. Use this for native PrimaryActionClass, SpecialActionClass, BuffDatas, GameplayEffectOnBlock, GrantedTags, action/projectile data, durability behavior and similar cooked fields. Identity and explicit convenience fields are protected."}}},
            {"$Comment",text}}}};
    const json equipmentItems={{"type","object"},{"maxProperties",256},{"propertyNames",{{"maxLength",1024},{"pattern",R"(^/[^\r\n\t]*\.[^\r\n\t]*$)"},{"not",{{"pattern",R"(\.\.)"}}}}},
        {"additionalProperties",equipmentItemRule}};
    // AmmoFamilies (AmmoFamilyRules.h): isolated ranged and magic-rune ammo tag branches.
    const json ammoAssetPath={{"type","string"},{"maxLength",512},{"pattern",R"(^/(?!.*\.\.)[^*?:\\ \x00-\x1f]*\.[^*?:\\ \x00-\x1f]*$)"}};
    const json ammoFamily={{"type","object"},{"additionalProperties",false},{"required",{"Tag"}},
        {"properties",{{"Tag",{{"type","string"},{"maxLength",128},
                {"pattern","^Item\\.Equipment\\.Ammo\\.(?!(?:Arrow|Bolt|Bait)(?:\\.|$))[A-Za-z0-9_]+(?:\\.[A-Za-z0-9_]+)*$"},
                {"description","Gameplay tag carried by this family's ammo items. Must not be under the native Arrow, Bolt or Bait families. Automatically synthesized into RuneSchema's startup GameplayTags pak."}}},
            {"AmmoType",{{"enum",{"Auto","Ranged","Arrows","CrossbowBolts","Runes","Magic"}},{"default","Auto"},
                {"description","Ammo domain guarded by this family. Runes/Magic isolates standard staves and wands to ItemFilter.Type.Equipment.Ammo.Rune; Ranged/Arrows/CrossbowBolts isolates bows and crossbows to Arrow and Bolt; Auto inspects resolved Weapons/Ammo."}}},
            {"Weapons",{{"type","array"},{"maxItems",256},{"items",ammoAssetPath},
                {"description","Weapons (HeldEquipmentData) that use this family. Their RequiredAmmoCategory becomes Tag. Optional when the weapons already set it. Repeated paths are ignored."}}},
            {"Ammo",{{"type","array"},{"maxItems",256},{"items",ammoAssetPath},
                {"description","Optional AmmoData (RangedAmmoData or MagicAmmoData) items belonging to this family. RuneSchema stamps their Category to Tag while keeping ItemFilterTags intact."}}},
            {"$Comment",text}}}};
    const json ammoFamilies={{"type","object"},{"minProperties",1},{"maxProperties",32},
        {"propertyNames",{{"pattern","^[A-Za-z0-9_.-]{1,64}$"}}},{"additionalProperties",ammoFamily},
        {"description","Isolated projectile and magic-rune ammo families. Ranged families guard empty bows and crossbows with Arrow/Bolt; Runes families guard empty staves and wands with ItemFilter.Type.Equipment.Ammo.Rune."}};
    const json equipmentTagName={{"type","string"},{"minLength",1},{"maxLength",128},{"pattern","^(?!\\.)(?!.*\\.\\.)[A-Za-z0-9_.-]+(?<!\\.)$"}};
    const json equipmentGameplayTagEntry={{"anyOf",{equipmentTagName,
        json{{"type","object"},{"additionalProperties",false},{"required",{"Tag"}},
            {"properties",{{"Tag",equipmentTagName},{"DevComment",text},{"$Comment",text}}}}}}};
    const json equipmentGameplayTags={{"anyOf",{
        json{{"type","array"},{"minItems",1},{"maxItems",256},{"items",equipmentGameplayTagEntry}},
        json{{"type","object"},{"minProperties",1},{"maxProperties",256},{"propertyNames",equipmentTagName},{"additionalProperties",text}}}},
        {"description","Optional custom GameplayTag declarations synthesized into RuneSchema's startup GameplayTags pak for Windows, WindowsServer, and WinGDK."}};
    const json magicAmmoCategory={{"anyOf",{equipmentTagName,
        json{{"type","object"},{"additionalProperties",false},{"required",{"TagName"}},{"properties",{{"TagName",equipmentTagName}}}}}}};
    json magicAmmoRule={{"type","object"},{"additionalProperties",false},
        {"anyOf",{json{{"required",{"TemplateAmmo"}}},json{{"required",{"PrimarySpell"}}},json{{"required",{"SecondarySpell"}}},
                  json{{"required",{"Category"}}},json{{"required",{"AmmoVfxElement"}}}}},
        {"properties",{
            {"TemplateAmmo",equipmentAssetReference},
            {"PrimarySpell",equipmentAssetReference},
            {"SecondarySpell",equipmentAssetReference},
            {"Category",magicAmmoCategory},
            {"AmmoVfxElement",{{"enum",{"None","Air","Fire","Water","EMagicAmmoVfxElement::None","EMagicAmmoVfxElement::Air","EMagicAmmoVfxElement::Fire","EMagicAmmoVfxElement::Water"}}}},
            {"AttackCollections",{{"type","array"},{"minItems",1},{"maxItems",128},{"items",equipmentAssetReference}}},
            {"Weapons",{{"type","array"},{"minItems",1},{"maxItems",128},{"items",equipmentAssetReference}}},
            {"$Comment",text}}}};
    magicAmmoRule["allOf"]=json::array({{
        {"if",{{"anyOf",{json{{"required",{"AttackCollections"}}},json{{"required",{"Weapons"}}}}}}},
        {"then",{{"anyOf",{json{{"required",{"TemplateAmmo"}}},json{{"required",{"PrimarySpell"}}},json{{"required",{"SecondarySpell"}}}}}}}}});
    const json magicAmmo={{"type","object"},{"minProperties",1},{"maxProperties",256},
        {"propertyNames",{{"maxLength",1024},{"pattern",R"(^/(?!.*\.\.)[^*?:\\ \x00-\x1f]*\.[^*?:\\ \x00-\x1f]*$)"}}},
        {"additionalProperties",magicAmmoRule},
        {"description","Registers custom MagicAmmoData items (e.g. $Clone'd or cooked runes, grimoires, or tomes) into PlayerMagicAttackCollection starter-spell maps so staves and wands can cast with them."}};
    result["equipment"]={{"type","object"},{"minProperties",1},{"additionalProperties",false},
        {"properties",{{"$Comment",text},
            {"SurgeEvadeLegs",{{"type","object"},{"maxProperties",64},{"propertyNames",wearablePathKey},{"additionalProperties",{{"type","boolean"}}}}},
            {"ShadowveilWearables",shadowveilWearables},
            {"ShadowveilAttackEvadeWearables",{{"type","object"},{"maxProperties",64},{"propertyNames",wearablePathKey},{"additionalProperties",{{"type","boolean"}}}}},
            {"GrantedEffects",equipmentEffects},{"Items",equipmentItems},{"AmmoFamilies",ammoFamilies},
            {"MagicAmmo",magicAmmo},{"GameplayTags",equipmentGameplayTags}}},
        {"anyOf",{json{{"required",{"SurgeEvadeLegs"}}},json{{"required",{"ShadowveilWearables"}}},json{{"required",{"ShadowveilAttackEvadeWearables"}}},
                  json{{"required",{"GrantedEffects"}}},json{{"required",{"Items"}}},json{{"required",{"AmmoFamilies"}}},
                  json{{"required",{"MagicAmmo"}}},json{{"required",{"GameplayTags"}}}}},
        {"not",{{"required",{"ShadowveilWearables","ShadowveilAttackEvadeWearables"}}}}};
    const json scalar={{"anyOf",{json{{"type",{"number","boolean"}}},json{{"type","string"},{"minLength",1},{"maxLength",512},{"pattern","^/"}}}}};
    const json condition={{"type","object"},{"additionalProperties",false},{"required",{"Path"}},
        {"properties",{{"Path",{{"type","array"},{"minItems",1},{"maxItems",5},
            {"items",{{"type","string"},{"pattern","^[A-Za-z0-9_]{1,64}$"}}}}},{"Equals",scalar},
            {"NotEquals",scalar},{"NonEmpty",{{"type","boolean"}}},{"Exists",{{"type","boolean"}}},
            {"GreaterThan",number},{"GreaterOrEqual",number},{"LessThan",number},{"LessOrEqual",number}}},
        {"oneOf",json::array({json{{"required",{"Equals"}}},json{{"required",{"NotEquals"}}},json{{"required",{"NonEmpty"}}},
            json{{"required",{"Exists"}}},json{{"required",{"GreaterThan"}}},json{{"required",{"GreaterOrEqual"}}},
            json{{"required",{"LessThan"}}},json{{"required",{"LessOrEqual"}}}})}};
    json event=object;
    event["additionalProperties"]=false;
    event["required"]={"Function","State"};
    // Native and explicitly observed Blueprint paths are both valid. Runtime
    // validation applies the stricter exact-path and tick/update safeguards.
    event["properties"]["Function"]={{"type","string"},{"pattern","^/[^:]+:[^:]+$"}};
    event["properties"]["State"]={{"type","string"},{"pattern","^[A-Za-z0-9_]{1,64}$"},{"not",{{"const","Dead"}}}};
    event["properties"]["Parameters"]={{"type","array"},{"maxItems",8},{"items",condition}};
    event["properties"]["Action"]={{"enum",{"Pulse","Activate","Deactivate"}}};
    const json events={{"type","array"},{"minItems",1},{"maxItems",64},{"items",event}};
    // Reflected native patches (ValidateReflectedPatch): property names of 1..128 characters.
    const json nativePatch={{"type","object"},{"maxProperties",64},{"propertyNames",{{"minLength",1},{"maxLength",128}}},{"additionalProperties",true}};
    // PlayerActivityEvents::ActivityObjectPath: [A-Za-z0-9_/.] only, a leading '/', a dot, 512 at most.
    const json activityObjectPath={{"type","string"},{"maxLength",512},{"pattern","^/[A-Za-z0-9_/.]*\\.[A-Za-z0-9_/.]*$"}};
    const json activityState={{"type","string"},{"pattern","^[A-Za-z0-9_]{1,64}$"}};
    const json nameplateState={{"type","object"},{"additionalProperties",false},
        {"anyOf",{json{{"required",{"Icon"}}},json{{"required",{"Native"}}}}},{"properties",{
            {"Icon",{{"type","string"},{"minLength",1}}},{"Scale",{{"type","number"},{"minimum",0.1},{"maximum",4}}},
            {"InactivitySeconds",{{"type","number"},{"minimum",0},{"maximum",3600}}},
            {"Priority",{{"type","integer"},{"minimum",-10000},{"maximum",10000}}},
            {"While",{{"type","object"},{"additionalProperties",false},{"required",{"GameplayEffect"}},
                {"properties",{{"GameplayEffect",activityObjectPath}}}}},
            {"Native",{{"type","object"},{"additionalProperties",false},{"properties",{
                {"Component",nativePatch},{"Widget",nativePatch},{"Text",nativePatch}}}}}}}};
    json nameplateStates=map(nameplateState);
    nameplateStates["propertyNames"]=activityState;
    json skillXPState=activityState;skillXPState["not"]={{"const","Dead"}};
    const json yesNo={{"anyOf",{json{{"type","boolean"}},json{{"enum",{"Yes","No","yes","no"}}}}}};
    const json nameplate={{"type","object"},{"additionalProperties",false},{"properties",{
        {"Definition",{{"type","string"},{"minLength",1},{"maxLength",192},{"description","Reusable /nameplates Id. Local Id or Mod:Id; inline fields override the resolved definition."}}},
        {"Mode",{{"enum",{"Name","Icon","Hidden"}}}}, {"Icon",text},
        {"ActivityTimeoutSeconds",{{"type","number"},{"minimum",0},{"maximum",3600}}},
        {"Scale",{{"type","number"},{"minimum",0.1},{"maximum",4}}},
        {"PixelWidth",{{"type","number"},{"minimum",1},{"maximum",4096}}},
        {"PixelHeight",{{"type","number"},{"minimum",1},{"maximum",4096}}},
        {"Distance",{{"type","number"},{"minimum",0},{"maximum",100000}}},
        {"AlwaysFaceCamera",{{"type","boolean"},{"description","Keep the native world-space nameplate facing the local camera."}}},
        {"OnlyShowNearby",{{"type","boolean"},{"description","Use the game's native distance visibility check with Distance as its range."}}},
        {"ShowSelf",{{"type","boolean"}}},{"Client",yesNo},{"Server",yesNo},
        {"States",nameplateStates},{"Events",events},
        {"SkillXP",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",activityObjectPath},{"additionalProperties",skillXPState},
            {"description","Gameplay effect path to a configured state name (not Dead)."}}},
        {"Native",{{"type","object"},{"additionalProperties",false},{"properties",{
            {"Component",nativePatch},{"Widget",nativePatch},{"Text",nativePatch}}}}}}}};
    json archetype=object;
    archetype["required"]={"Name","Icon"};
    archetype["additionalProperties"]=false;
    archetype["properties"]["Name"]={{"type","string"},{"minLength",1},{"maxLength",64}};
    archetype["properties"]["Icon"]=text;
    archetype["properties"]["Scale"]={{"type","number"},{"minimum",0.1},{"maximum",4}};
    const json duration={{"anyOf",{{{"type","number"},{"exclusiveMinimum",0},{"maximum",300}},{{"const","INFINITE"}}}}};
    const auto visualEffect=[&](std::initializer_list<const char*> triggers) {
        json triggerValues=json::array();
        for(const auto* trigger:triggers)triggerValues.push_back(trigger);
        return json{{"type","object"},{"additionalProperties",true},{"properties",{
            {"Trigger",{{"enum",std::move(triggerValues)}}},{"DurationSeconds",duration}}}};
    };
    json player={{"type","object"},{"additionalProperties",false},{"properties",json::object()}};
    player["properties"]["Id"]=text;
    player["properties"]["$Id"]=text;
    player["properties"]["PlayerName"]=text;
    player["properties"]["PlayerNames"]=textList;
    player["properties"]["PlayerGuid"]=text;
    player["properties"]["PlayerGuids"]=textList;
    const json multiplier={{"type","number"},{"minimum",0},{"maximum",100}};
    player["properties"]["Scale"]={{"type","number"},{"minimum",0.01},{"maximum",100}};
    for(const auto* field:{"HealthMultiplier","DefenseMultiplier","DamageMultiplier","StaminaMultiplier",
        "WalkSpeedMultiplier","RunSpeedMultiplier","CarryWeightMultiplier","PoisonResistanceMultiplier",
        "StaminaRecoveryMultiplier","PhysicalAttackMultiplier","MagicalAttackMultiplier","MagicAttackMultiplier",
        "RangedAttackMultiplier","RangeAttackMultiplier","PhysicalDefenseMultiplier","MagicalDefenseMultiplier",
        "MagicDefenseMultiplier","RangedDefenseMultiplier","RangeDefenseMultiplier"})
        player["properties"][field]=multiplier;
    for(const auto* field:{"MaxHealth","BaseHealth","MaxStamina","MaxCarryWeight"})
        player["properties"][field]={{"type","number"},{"minimum",1},{"maximum",1000000}};
    player["properties"]["AttributeMultipliers"]={{"type","object"},{"additionalProperties",multiplier}};
    const json attributeEdit={{"type","object"},{"additionalProperties",false},{"oneOf",{
        json{{"required",{"Set"}}},json{{"required",{"Add"}}},json{{"required",{"Multiply"}}}}},
        {"properties",{{"Set",number},{"Add",number},{"Multiply",multiplier}}}};
    player["properties"]["Attributes"]={{"type","object"},{"additionalProperties",attributeEdit}};
    const json appearanceFallback={{"anyOf",{text,json{{"type","object"},{"additionalProperties",false},
        {"required",{"RowName"}},{"properties",{{"DataTable",text},{"RowName",text}}}}}}};
    const json appearanceSelection={{"anyOf",{text,json{{"type","object"},{"additionalProperties",false},
        {"required",{"RowName"}},{"properties",{{"DataTable",text},{"RowName",text},{"Source",text},{"Fallback",appearanceFallback}}}}}}};
    json playerAppearance={{"type","object"},{"additionalProperties",false},{"properties",json::object()}};
    for(const auto* field:{"BodyType","FaceType","Head","HairPreset","HairStyle","FacialHairPreset",
        "BeardStyle","SkinTone","SkinColor","HairColor","EyeColor","EyebrowColor"})
        playerAppearance["properties"][field]=appearanceSelection;
    player["properties"]["Appearance"]=playerAppearance;
    player["properties"]["Nameplate"]=nameplate;
    player["properties"]["MapIcon"]=npc["properties"]["Map"];
    player["properties"]["Native"]={{"type","object"},{"additionalProperties",false},{"properties",{
        {"Pawn",{{"type","object"},{"maxProperties",128},{"additionalProperties",true}}},
        {"Components",{{"type","object"},{"maxProperties",128},{"additionalProperties",{{"type","object"},{"maxProperties",128},{"additionalProperties",true}}}}}}}};
    player["properties"]["VisualEffect"]=visualEffect({"Load","Respawn"});
    player["properties"]["Archetype"]=archetype;
    {
        // ParsePlayerRulesDocument: core multipliers start at 0.1 (walk/run stop at 10).
        for(const auto* field:{"HealthMultiplier","DefenseMultiplier","DamageMultiplier","StaminaMultiplier","CarryWeightMultiplier"})
            player["properties"][field]={{"type","number"},{"minimum",0.1},{"maximum",100}};
        for(const auto* field:{"WalkSpeedMultiplier","RunSpeedMultiplier"})
            player["properties"][field]={{"type","number"},{"minimum",0.1},{"maximum",10}};
        const json attributeValue={{"type","number"},{"minimum",-1000000},{"maximum",1000000}};
        player["properties"]["Attributes"]["additionalProperties"]["properties"]["Set"]=attributeValue;
        player["properties"]["Attributes"]["additionalProperties"]["properties"]["Add"]=attributeValue;
        for(const auto* field:{"Attributes","AttributeMultipliers"})player["properties"][field]["propertyNames"]={{"minLength",1}};
        // Appearance rows: a non-empty string, or an object naming the row as Name, Row or RowName.
        for(auto& [field,selection]:player["properties"]["Appearance"]["properties"].items()) {
            (void)field;
            selection["anyOf"][0]={{"type","string"},{"minLength",1}};
            auto& row=selection["anyOf"][1];
            row.erase("required");
            for(const auto* key:{"Name","Row","RowName","DataTable"})row["properties"][key]={{"type","string"},{"minLength",1}};
            row["anyOf"]=json::array({json{{"required",{"Name"}}},json{{"required",{"Row"}}},json{{"required",{"RowName"}}}});
        }
        // Multipliers and absolute values for the same stat are exclusive.
        player["allOf"]=json::array({json{{"not",{{"required",{"HealthMultiplier","MaxHealth"}}}}},json{{"not",{{"required",{"HealthMultiplier","BaseHealth"}}}}},
            json{{"not",{{"required",{"StaminaMultiplier","MaxStamina"}}}}},json{{"not",{{"required",{"CarryWeightMultiplier","MaxCarryWeight"}}}}}});
        // An archetype always draws an icon nameplate.
        player["allOf"].push_back({{"if",{{"required",{"Archetype","Nameplate"}}}},{"then",{{"properties",{{"Nameplate",{{"properties",{{"Mode",{{"const","Icon"}}}}}}}}}}}});
        // VisualEffect: Ghost or Niagara (or a Niagara Definition id); a Niagara Target must be EntirePerson or PlayerMesh.
        auto& visual=player["properties"]["VisualEffect"];
        visual["properties"]["Type"]={{"enum",{"Ghost","Niagara"}}};
        visual["properties"]["Definition"]={{"type","string"},{"minLength",1}};
        visual["properties"]["Target"]={{"enum",{"EntirePerson","PlayerMesh"}}};
        visual["anyOf"]=json::array({json{{"required",{"Type"}}},json{{"required",{"Definition"}}}});
        // PlayerArchetype: icon object path without "..", whitespace, control characters or backslashes; plain-text name.
        player["properties"]["Archetype"]["properties"]["Icon"]={{"type","string"},{"maxLength",2048},{"pattern",R"(^/(?!.*\.\.)[^\x00-\x20\x7f\\]*\.[^\x00-\x20\x7f\\]*$)"}};
        player["properties"]["Archetype"]["properties"]["Name"]["pattern"]=R"(^[^\x00-\x1f\x7f]+$)";
        // Native components and reflected patch names are 1..128 characters.
        auto& native=player["properties"]["Native"]["properties"];
        native["Pawn"]["propertyNames"]={{"minLength",1},{"maxLength",128}};
        native["Components"]["propertyNames"]={{"minLength",1},{"maxLength",128}};
        native["Components"]["additionalProperties"]["propertyNames"]={{"minLength",1},{"maxLength",128}};
        // "*" is every player; "*N" (1..9999) the Nth; other names cannot start with "*".
        const json playerName={{"type","string"},{"anyOf",{json{{"pattern","^[^*]"}},json{{"const",""}},json{{"const","*"}},json{{"pattern","^\\*0*[1-9][0-9]{0,3}$"}}}}};
        player["properties"]["PlayerName"]=playerName;
        player["properties"]["PlayerNames"]={{"type","array"},{"items",playerName}};
    }
    result["players"]={{"type","array"},{"items",{{"anyOf",{player,patch}}}}};
    const json assetReferenceObject={{"type","object"},{"additionalProperties",false},
        {"properties",{{"ObjectPath",text},{"AssetPathName",text},{"ObjectName",text},{"SubPathString",text}}}};
    const json assetReference={{"anyOf",{text,assetReferenceObject}}};
    json asset=record;
    asset["description"]="Reflected asset fields are accepted. Unlockable item assets may set RecipesToUnlock, or BuildingPieceToUnlock; $Clone inherits these fields before applying overrides. $DominionSpheres patches validated named sphere subobjects owned by the target asset.";
    asset["properties"]["$Clone"]={{"type","string"},{"minLength",1},{"description","Baked ItemData object path to copy. A new clone also needs InternalName and a canonical PersistenceID."}};
    asset["properties"]["InternalName"]=text;
    asset["properties"]["PersistenceID"]=text;
    asset["properties"]["$InheritEquipmentStats"]={{"type","boolean"},{"default",false},
        {"description","With $Clone: keep the source equipment stats row instead of renaming it to InternalName."}};
    asset["properties"]["$Append"]={{"type","object"},{"additionalProperties",{{"type","array"}}},{"description","Reflected array fields whose items are appended."}};
    // Module imports (ParseModuleImportSettings): every $Imp* directive needs $ImpModule.
    const json importTarget={{"anyOf",{json{{"type","string"},{"minLength",1}},
        json{{"type","array"},{"minItems",1},{"maxItems",64},{"items",{{"type","string"},{"minLength",1}}}}}}};
    asset["properties"]["$ImpModule"]={{"anyOf",{json{{"type","string"},{"minLength",1}},
        json{{"type","array"},{"minItems",1},{"maxItems",256},{"items",{{"type","string"},{"minLength",1}}}}}}};
    asset["properties"]["$ImpPolicy"]={{"enum",{"Explicit","Required","Closure"}},{"default","Explicit"}};
    asset["properties"]["$ImpConflict"]={{"enum",{"Error","Reuse","Replace","AllowDuplicate"}},{"default","Error"}};
    asset["properties"]["$ImpAtomic"]={{"type","boolean"},{"default",true}};
    asset["properties"]["$ImpDry"]={{"type","boolean"},{"default",false}};
    asset["properties"]["$ImpVerbose"]={{"type","boolean"},{"default",false}};
    asset["properties"]["$ImpExternal"]={{"enum",{"Off","Plan"}},{"default","Off"}};
    asset["properties"]["$ImpRemap"]={{"type","object"},{"propertyNames",{{"minLength",1}}},
        {"additionalProperties",{{"anyOf",{importTarget,json{{"type","object"},{"propertyNames",{{"minLength",1}}},{"additionalProperties",importTarget}}}}}}};
    for(const auto* directive:{"$ImpPolicy","$ImpConflict","$ImpAtomic","$ImpDry","$ImpVerbose","$ImpExternal","$ImpRemap"})
        asset["dependencies"][directive]={"$ImpModule"};
    asset["dependencies"]["$Clone"]={{"required",{"InternalName","PersistenceID"}},
        {"properties",{{"InternalName",{{"type","string"},{"minLength",1}}},{"PersistenceID",{{"type","string"},{"pattern","^[A-Za-z0-9_-]{21}[AQgw]$"}}}}}};
    // DA_ field patches (IsDirectDataAssetPatch / RuneSchema.AssetPatch.v2) use a string $Target and these directives.
    asset["properties"]["$ExpectedClass"]={{"type","string"},{"description","DA_ field patches: the class the target must have."}};
    asset["properties"]["$Operations"]={{"type","array"},{"minItems",1},{"maxItems",1024},{"items",{{"type","object"},{"required",{"Op","Path","Value"}},
        {"properties",{{"Op",{{"enum",{"Set","Merge","Append","AppendUnique","MergeWhere"}}}},{"Path",{{"type","string"},{"minLength",1},{"maxLength",1024}}},
            {"IdentityPath",text},{"TemplateIndex",{{"type","integer"},{"minimum",0}}},{"SelectorPath",text},{"SelectorValues",{{"type","array"},{"minItems",1}}}}}}},
        {"description","DA_ field patches: explicit operations; field keys are ignored when present."}};
    asset["properties"]["bSoftDeleted"]={{"type","boolean"},{"description","Native item retirement flag, including wearable/cape data. Applies only when the target exposes this reflected Boolean. It is not proof of save exclusion and is not injected into ordinary asset patches."}};
    asset["properties"]["BuildingPieceToUnlock"]=assetReference;
    asset["properties"]["RecipesToUnlock"]={{"type","array"},{"items",{{"type","string"},{"minLength",1},{"maxLength",1024}}},
        {"description","Recipes learned when this native recipe-unlocker consumable is used. Accepts any authored local /recipes JSON name (no RECIPE_ prefix required), ModID:RecipeName, a globally unique authored name, or a full cooked RecipeData path. Ambiguous bare names are rejected."}};
    asset["properties"]["$VisualEffect"]={{"type",{"object","null"}},{"additionalProperties",true},
        {"properties",{{"Trigger",{{"const","Equip"}}},
            {"DurationSeconds",{{"const","INFINITE"}}},{"Type",{{"enum",{"Ghost","Niagara"}}}},
            {"Definition",{{"type","string"},{"minLength",1}}},{"Target",{{"const","ItemMesh"}}}}},
        {"anyOf",{json{{"type","null"}},json{{"required",{"Type"}}},json{{"required",{"Definition"}}}}},
        {"description","Ghost or Niagara effect while the item is equipped (Type, or a Niagara Definition id); null removes the item's effect."}};
    asset["properties"]["$WearableBridge"]={{"type","boolean"},{"description","Request native wearable enumeration/cache enrollment after successful field writes. Supports cooked, PAK and RuneSchema-cloned WearableEquipmentData. Does not allocate item/network identities or fabricate mesh data; false is a no-op, not a global bridge disable."}};
    asset["properties"]["$QuestScroll"]={{"type","object"},{"additionalProperties",false},{"required",{"QuestID","PersistenceID"}},
        {"properties",{{"QuestID",{{"type","string"},{"minLength",1},{"maxLength",257},{"pattern",R"(^[^:/\\\r\n\t ]{1,128}(?::[^:/\\\r\n\t ]{1,128})?$)"}}},
            {"PersistenceID",{{"type","string"},{"pattern","^[A-Za-z0-9_-]{21}[AQgw]$"}}},
            {"EntryID",{{"type","string"},{"minLength",1},{"maxLength",128},{"pattern","^[^:\\r\\n\\t ]+$"}}}}},
        {"description","Replace a cooked Blueprint ConsumableItemData UseItem override with authoritative acceptance of an existing local quest Id or Mod:Id. Requires an inert impure script UseItem override returning false (BlueprintPure=false); native-only C++ consumables are not supported. PersistenceID is the expected item identity (not the quest ID). One scroll plus any normal quest start cost is charged only after native acceptance; active/cooldown/prerequisite/missing-quest rejection leaves the scroll. EntryID selects an existing quest entry option. Original cooked use callbacks are not also executed. Restart required."}};
    asset["properties"]["$QuestScroll"]["properties"]["Action"]={{"enum",{"Accept","Abandon"}},{"default","Accept"}};
    asset["properties"]["$QuestScroll"]["dependencies"]["EntryID"]={{"properties",{{"Action",{{"const","Accept"}}}}}};
    asset["properties"]["$QuestScroll"]["description"]="An authoritative Accept (default) or Abandon action for the bound quest. Requires an inert impure Blueprint UseItem override returning false and the exact stable item identity. EntryID applies only to Accept. Abandon consumes one scroll only after cancelling an active quest; inactive/completed/pending quests consume nothing. Cancelling clears active progress and stops its contract encounter without rewards or refunds. Quest Board acceptance recipes automatically generate a matching cancellation scroll in Quest Cancellations. Original cooked callbacks are not also executed. Restart required.";
    asset["properties"]["$DominionSpheres"]={{"type","object"},{"minProperties",1},{"maxProperties",32},
        {"propertyNames",{{"maxLength",512},{"pattern","^[A-Za-z0-9_]+(?:\\.[A-Za-z0-9_]+)*$"}}},
        {"additionalProperties",{{"type","object"},{"additionalProperties",false},{"required",{"Radius"}},
            {"properties",{{"Radius",{{"type","number"},{"exclusiveMinimum",0},{"maximum",100000},
                {"description","Sphere radius in Unreal centimeters."}}}}}}}};
    asset["allOf"].push_back({{"not",{{"required",{"$Clone","$DominionSpheres"}}}}});
    const json authorFlag = {
        {"anyOf", {
            json{{"type", "boolean"}},
            json{
                {"type", "string"},
                {"pattern", "^(?:[Yy][Ee][Ss]|[Nn][Oo]|[Tt][Rr][Uu][Ee]|[Ff][Aa][Ll][Ss][Ee])$"}
            }
        }}
    };
    const json moddedBlock={{"type","object"},{"additionalProperties",false},
        {"properties",{{"RuneSchema",authorFlag},{"Cooked",authorFlag},{"SafeToClone",authorFlag}}},
        {"description","Author declarations consumed by RuneSchema, not Unreal properties. SafeToClone is permission; actual source type, package evidence and dependencies are still checked."}};
    const json moddedValue={{"anyOf",{authorFlag,moddedBlock}}};
    asset["properties"]["RuneSchema"]=authorFlag;
    asset["properties"]["Modded"]=moddedValue;
    asset["properties"]["$clone"]=false;
    asset["properties"]["$CloneFrom"]=false;
    // Ordinary bodies: reflected fields plus the directives the field loop skips; any other "$" key is not a property.
    asset["propertyNames"]={{"anyOf",{json{{"pattern","^[^$]"}},json{{"enum",{"$Clone","$Append","$InheritEquipmentStats","$WearableBridge","$QuestScroll",
        "$DominionSpheres","$VisualEffect","$ImpModule","$ImpPolicy","$ImpRemap","$ImpConflict","$ImpAtomic","$ImpDry","$ImpVerbose","$ImpExternal",
        "$Target","$ExpectedClass","$Operations","$Patch","$Comment"}}}}}};
    // A $Patch envelope (JsonPatchDirective) carries only $Patch, $Target and $Comment; identity fields stay protected.
    json assetPatch={{"additionalProperties",false},{"required",{"$Patch","$Target"}},
        {"properties",{{"$Patch",{{"type","string"},{"pattern","\\S"}}},{"$Comment",text},{"$Target",{{"type","object"},{"minProperties",1}}}}}};
    assetPatch["properties"]["$Target"]["not"]={{"anyOf",{json{{"required",{"$Patch"}}},json{{"required",{"$Target"}}},json{{"required",{"$Clone"}}},
        json{{"required",{"$Create"}}},json{{"required",{"$CloneFrom"}}},json{{"required",{"$clone"}}},json{{"required",{"PersistenceID"}}},json{{"required",{"InternalName"}}}}}};
    asset["if"]={{"anyOf",{json{{"required",{"$Patch"}}},json{{"required",{"$Target"}},{"properties",{{"$Target",{{"type","object"}}}}}}}}};
    asset["then"]=assetPatch;
    asset["else"]={{"properties",{{"$Target",{{"enum",{"Object","ClassDefaultObject"}},{"description","DA_ field patches only."}}},
        {"$Comment",false},{"$Patch",false}}}};
    // Registry patch documents (RegistryPatch::Schema) are read from /assets too; their object operations need objectPath targets.
    const json assetsRegistryDocument={{"$schema",text},{"schema",{{"const","runeschema.registry-patch/v1"}}},
        {"modId",{{"type","string"},{"pattern","^[A-Za-z0-9][A-Za-z0-9._-]{0,127}$"}}},{"profile",text},
        {"priority",{{"type","integer"},{"minimum",-100000},{"maximum",100000}}},
        {"patches",{{"type","array"},{"minItems",1},{"maxItems",4096},{"items",{{"type","object"}}},{"description","See registry-patch-v1.schema.json. Row operations are ignored here."}}}};
    result["assets"]={{"type","object"},{"patternProperties",{{"^(?!(?:RuneSchema|Modded|schema|modId|profile|priority|patches)$)[^$]",asset}}},
        {"properties",{{"RuneSchema",authorFlag},{"Modded",moddedValue}}},{"additionalProperties",true}};
    for(const auto& [key,value]:assetsRegistryDocument.items())if(key!="$schema")result["assets"]["properties"][key]=value;
    for(const auto* key:{"modId","profile","priority","patches"})result["assets"]["dependencies"][key]={"schema"};
    result["assets"]["dependencies"]["schema"]={"modId","patches"};

    json flatNameplate=nameplate;
    flatNameplate["required"]={"Id"};
    flatNameplate["properties"]["Id"]={{"type","string"},{"minLength",1},{"maxLength",96}};
    json wrappedNameplate={{"type","object"},{"additionalProperties",false},{"required",{"Id","Nameplate"}},
        {"properties",{{"Id",flatNameplate["properties"]["Id"]},{"Nameplate",nameplate}}}};
    result["nameplates"]={{"type","array"},{"items",{{"oneOf",{flatNameplate,wrappedNameplate}}}}};
    // Niagara definitions go through SpawnRuntime::ValidateVisualEffect with Type forced to Niagara.
    const json niagaraNumber={{"type","number"}};
    const json niagaraParameter={{"anyOf",{{{"type","boolean"}},{{"type","number"}},
        json{{"type","object"},{"required",{"R","G","B","A"}},{"properties",{{"R",niagaraNumber},{"G",niagaraNumber},{"B",niagaraNumber},{"A",niagaraNumber}}}},
        json{{"type","object"},{"required",{"X","Y","Z"}},{"not",{{"required",{"R"}}}},{"properties",{{"X",niagaraNumber},{"Y",niagaraNumber},{"Z",niagaraNumber}}}}}}};
    const json niagaraOffset={{"type","number"},{"minimum",-100000},{"maximum",100000}};
    const json niagaraAngle={{"type","number"},{"minimum",-360000},{"maximum",360000}};
    json niagara={{"type","object"},{"additionalProperties",false},{"required",{"System"}},
        {"properties",{{"System",{{"type","string"},{"maxLength",1024},{"pattern",R"(^/[\s\S]*\.)"}}},
            {"Socket",{{"type","string"},{"maxLength",128}}},{"AutoActivate",{{"type","boolean"}}},
            {"LocationOffset",{{"type","object"},{"additionalProperties",false},{"required",{"X","Y","Z"}},{"properties",{{"X",niagaraOffset},{"Y",niagaraOffset},{"Z",niagaraOffset}}}}},
            {"RotationOffset",{{"type","object"},{"additionalProperties",false},{"required",{"Pitch","Yaw","Roll"}},{"properties",{{"Pitch",niagaraAngle},{"Yaw",niagaraAngle},{"Roll",niagaraAngle}}}}},
            {"Emitters",{{"type","object"},{"maxProperties",16},{"propertyNames",{{"minLength",1},{"maxLength",96},{"pattern",R"(^[^\x00-\x1f\x7f]+$)"}}},{"additionalProperties",{{"type","boolean"}}}}},
            {"Parameters",{{"type","object"},{"maxProperties",32},{"propertyNames",{{"maxLength",128},{"pattern",R"(^User\.[^\x00-\x1f\x7f]*$)"}}},
                {"additionalProperties",niagaraParameter}}},
            {"TimeOfDay",{{"enum",{"Any","Day","Night",""}}}},
            {"Target",{{"enum",{"ItemMesh","EntirePerson","PlayerMesh","ActorRoot","ActorMesh"}},{"description","Where a referencing loader attaches the system; each loader accepts its own subset."}}},
            {"Type",{{"const","Niagara"},{"description","Optional; the loader always sets Niagara."}}},
            {"Definition",false}}}};
    // Keys are definition ids (Mod:Category/Id or Category/Id in the owning mod); only $Comment is skipped.
    const json definitionKey={{"pattern",R"(^(?:[A-Za-z0-9_.-]+:)?(?!/)[A-Za-z0-9_./-]*[A-Za-z0-9_.-]$)"},{"not",{{"pattern",R"(\.\.|//)"}}}};
    result["niagara"]={{"type","object"},{"properties",{{"$Comment",json::object()}}},
        {"propertyNames",{{"anyOf",{json{{"const","$Comment"}},definitionKey}}}},
        {"patternProperties",{{"^[^$]",niagara}}},{"additionalProperties",false}};
    const json effect={{"type","object"},{"additionalProperties",false},{"required",{"Class"}},
        {"properties",{{"Class",{{"type","string"},{"pattern",R"(^/[\s\S]*\.[\s\S]*_C$)"}}},{"$Comment",json::object()}}}};
    result["effects"]={{"type","object"},{"patternProperties",{{"^[^$]",effect}}},{"additionalProperties",false},
        {"properties",{{"$Comment",json::object()}}},{"propertyNames",{{"anyOf",{json{{"const","$Comment"}},definitionKey}}}},
        {"description","Gameplay-effect definitions alias verified cooked Blueprint classes under virtual IDs. They do not clone or patch class defaults."},
        {"x-runeschema-definition-id","ModName:Category/Id"},
        {"x-runeschema-reference-forms",{"ModName:Category/Id","/Game/.../Effect.Effect_C"}}};
    // Registry path checks: AssetPath/ValidAssetPath (any non-Script/Engine mount, no "..") and exact cooked object paths.
    const json registryAssetPath={{"type","string"},{"minLength",1},{"maxLength",1024},
        {"pattern",R"(^/(?!(?:Script|Engine)/)[A-Za-z0-9_.-]+/[^\r\n\t]*$)"},{"not",{{"pattern",R"(\.\.)"}}}};
    const json registryClassPath={{"type","string"},{"minLength",1},{"maxLength",1024},
        {"pattern",R"(^/(?!(?:Script|Engine)/)[A-Za-z0-9_.-]+/[^\r\n\t]*_C$)"},{"not",{{"pattern",R"(\.\.)"}}}};
    const json exactObjectPath={{"type","string"},{"maxLength",1024},
        {"pattern",R"(^/(?!(?:Script|Engine)/)[A-Za-z0-9_.-]+/(?:[!-.0-9;-\[\]-~]*/)*[!-\-0-9;-\[\]-~]*\.[!-\-0-9;-\[\]-~]+$)"},{"not",{{"pattern",R"(\.\.)"}}}};
    const json exactClassPath={{"type","string"},{"maxLength",1024},
        {"pattern",R"(^/(?!(?:Script|Engine)/)[A-Za-z0-9_.-]+/(?:[!-.0-9;-\[\]-~]*/)*[!-\-0-9;-\[\]-~]*\.[!-\-0-9;-\[\]-~]*_C$)"},{"not",{{"pattern",R"(\.\.)"}}}};
    json registryPresentation={{"type","object"},{"additionalProperties",false}};
    registryPresentation["required"]={"Phase","Class","Classification"};
    registryPresentation["properties"]={
        {"Phase",{{"type","string"},{"pattern","^[A-Za-z0-9_.-]+$"},{"maxLength",96}}},
        {"Class",registryAssetPath},
        {"Classification",{{"enum",{"PureVFX","CosmeticWrapper","NativeReplicated","Unsupported"}}}},
        {"Socket",{{"type","string"},{"maxLength",128}}},
        {"Parameters",{{"type","object"},{"description","Serialized size must stay within 4096 bytes."}}}
    };
    json registryEntry={{"type","object"},{"additionalProperties",false}};
    registryEntry["required"]={"Id","Kind"};
    json registryAuthority={{"type","object"},{"additionalProperties",false},
        {"required",{"Action","GraphClass"}},
        {"properties",{{"Action",{{"enum",{"SpawnFollower","ExecuteGraph","ConsumedItemAuthority"}}}},
            {"GraphClass",registryClassPath},
            {"Function",{{"type","string"},{"pattern","^[A-Za-z0-9_.-]+$"},{"maxLength",96},{"default","Trigger"}}},
            {"DataAsset",registryAssetPath},
            {"Bindings",{{"type","object"},{"maxProperties",32},{"propertyNames",{{"minLength",1},{"maxLength",128}}},{"additionalProperties",registryAssetPath}}}}}};
    registryAuthority["properties"]["OwnerPresentation"]={{"type","object"},{"additionalProperties",false},{"required",{"Connection","Key"}},
        {"properties",{{"Connection",{{"type","string"},{"minLength",1},{"maxLength",96},{"pattern","^[A-Za-z0-9_.-]+$"}}},
            {"Key",{{"type","string"},{"minLength",1},{"maxLength",96},{"pattern","^[A-Za-z0-9_.-]+$"}}}}}};
    registryAuthority["allOf"]={{{"if",{{"required",{"OwnerPresentation"}}}},
        {"then",{{"required",{"DataAsset","Function"}},{"properties",{{"Action",{{"const","ConsumedItemAuthority"}}},{"Function",{{"const","OnConsumeSuccess"}}}}}}}}};
    registryAuthority["allOf"].push_back({{"if",{{"properties",{{"Action",{{"const","SpawnFollower"}}}}}}},{"then",{{"required",{"DataAsset"}}}}});
    registryAuthority["allOf"].push_back({{"if",{{"properties",{{"Action",{{"const","ConsumedItemAuthority"}}}}}}},
        {"then",{{"required",{"DataAsset","Function"}},{"properties",{{"Function",{{"const","OnConsumeSuccess"}}},{"Bindings",{{"maxProperties",0}}}}}}}});
    registryAuthority["allOf"].push_back({{"if",{{"properties",{{"Action",{{"const","ExecuteGraph"}}}}}}},
        {"then",{{"required",{"Bindings"}},{"properties",{{"Bindings",{{"minProperties",1}}}}}}}});
    registryEntry["anyOf"]={json{{"required",{"Presentation"}}},json{{"required",{"Authority"}}},json{{"required",{"Relay"}}},json{{"required",{"Consumer"}}},json{{"required",{"Profile"}}},json{{"required",{"Appearance"}}},json{{"required",{"ActorClass"}}}};
    registryEntry["properties"]={
        {"Id",{{"type","string"},{"pattern","^[A-Za-z0-9_.-]+$"},{"maxLength",96}}},
        {"Kind",{{"enum",{"SpellPresentation","UtilitySpellPresentation","SkillPresentation","GameplayEffectPresentation","EquipmentPresentation",
            "PersistentEffect","WeatherPresentation","WorldPresentation","AudioPresentation","CosmeticWrapper","DataRelay","GameplayAuthority","LocalProfile","CharacterAppearance","MultiplayerActor"}}}},
        {"Spell",registryAssetPath},
        {"Presentation",{{"type","array"},{"maxItems",64},{"items",registryPresentation}}},
        {"Authority",registryAuthority},
        {"Consumer",{{"type","object"},{"additionalProperties",false},{"required",{"Connection","Class","AllowedKeys"}},
            {"properties",{{"Connection",{{"type","string"},{"minLength",1},{"maxLength",96},{"pattern","^[A-Za-z0-9_.-]+$"}}},
                {"Class",registryClassPath},
                {"Function",{{"type","string"},{"pattern","^[A-Za-z0-9_.-]+$"},{"maxLength",96},{"default","OnRuneSchemaPresentation"}}},
                {"AllowedKeys",{{"type","array"},{"minItems",1},{"maxItems",256},{"items",{{"type","string"},{"minLength",1},{"maxLength",96},{"pattern","^[A-Za-z0-9_.-]+$"}}},
                    {"description","Duplicate keys are ignored."}}},
                {"Audience",{{"enum",{"World","Owner"}},{"default","World"}}}}}}},
        {"Metadata",{{"type","object"},{"description","Serialized size must stay within 4096 bytes."}}},
        {"ActorClass",{{"type","string"},{"pattern","^/(?:[A-Za-z0-9_-]+/)*[A-Za-z0-9_-]+\\.[A-Za-z0-9_-]*$"},
            {"anyOf",{json{{"pattern","^/Script/"}},json{{"pattern","_C$"}}}},
            {"description","MultiplayerActor only: an exact Blueprint (_C) or native /Script/ actor class path."}}}
    };
    registryEntry["properties"]["Consumer"]["allOf"]={{{"if",{{"required",{"Audience"}},{"properties",{{"Audience",{{"const","Owner"}}}}}}},
        {"then",{{"required",{"Function"}}}}}};
    registryEntry["properties"]["Relay"]={{"type","object"},{"additionalProperties",false},{"required",{"Channel"}},
        {"properties",{{"Channel",{{"type","string"},{"minLength",1},{"maxLength",96},{"pattern","^[A-Za-z0-9_.-]+$"}}},
            {"Version",{{"type","integer"},{"minimum",1},{"maximum",65535},{"default",1}}},
            {"MaxBytes",{{"type","integer"},{"minimum",1},{"maximum",4194304},{"default",65536}}},
            {"ClientPublish",{{"type","boolean"},{"default",false}}},{"Broadcast",{{"type","boolean"},{"default",false}}},{"Snapshot",{{"type","boolean"},{"default",false}}}}},
        {"if",{{"required",{"Snapshot"}},{"properties",{{"Snapshot",{{"const",true}}}}}}},
        {"then",{{"required",{"Broadcast"}},{"properties",{{"Broadcast",{{"const",true}}}}}}}};
    registryEntry["allOf"]={{{"if",{{"properties",{{"Kind",{{"const","DataRelay"}}}}}}},
        {"then",{{"required",{"Relay"}},{"maxProperties",3}}},{"else",{{"not",{{"required",{"Relay"}}}}}}}};
    registryEntry["properties"]["Profile"]={{"type","object"},{"additionalProperties",false},{"required",{"Class"}},
        {"properties",{{"Class",{{"type","string"},{"maxLength",1024},{"pattern",R"(^/(?!Script/|Engine/)[^/\r\n\t\\\x00]+/[^\r\n\t\\\x00]*_C$)"},{"not",{{"pattern","\\.\\."}}}}}}}};
    registryEntry["allOf"].push_back({{"if",{{"properties",{{"Kind",{{"const","LocalProfile"}}}}}}},
        {"then",{{"required",{"Profile"}},{"maxProperties",3}}},{"else",{{"not",{{"required",{"Profile"}}}}}}});
    registryEntry["properties"]["Appearance"]={{"type","object"},{"additionalProperties",false},
        {"properties",{{"MaxBytes",{{"type","integer"},{"minimum",2},{"maximum",16384},{"default",4096}}},
            {"Class",{{"type","string"},{"minLength",5},{"maxLength",1024},{"pattern",R"(^/(?!Script/|Engine/)[^\x00-\x20\\]*_C$)"},{"not",{{"pattern",R"(\.\.)"}}}}},
            {"Function",{{"type","string"},{"pattern","^[A-Za-z0-9_.-]+$"},{"maxLength",96},{"default","OnRuneSchemaCharacterAppearance"}}}}},
        {"dependencies",{{"Function",{"Class"}}}}};
    registryEntry["allOf"].push_back({{"if",{{"properties",{{"Kind",{{"const","CharacterAppearance"}}}}}}},
        {"then",{{"required",{"Appearance"}},{"maxProperties",3}}},{"else",{{"not",{{"required",{"Appearance"}}}}}}});
    registryEntry["allOf"].push_back({{"if",{{"properties",{{"Kind",{{"const","MultiplayerActor"}}}}}}},
        {"then",{{"required",{"ActorClass"}},{"maxProperties",3}}},{"else",{{"not",{{"required",{"ActorClass"}}}}}}});
    // Owner presentation: an Owner consumer needs Authority.OwnerPresentation, and the reverse (ConsumedOwnerPresentation.h).
    registryEntry["allOf"].push_back({{"if",{{"required",{"Consumer"}},{"properties",{{"Consumer",{{"required",{"Audience"}},{"properties",{{"Audience",{{"const","Owner"}}}}}}}}}}},
        {"then",{{"required",{"Authority"}},{"properties",{{"Authority",{{"required",{"OwnerPresentation"}}}}}}}}});
    registryEntry["allOf"].push_back({{"if",{{"required",{"Authority"}},{"properties",{{"Authority",{{"required",{"OwnerPresentation"}}}}}}}},
        {"then",{{"required",{"Consumer"}},{"properties",{{"Consumer",{{"required",{"Audience","Function"}},{"properties",{{"Audience",{{"const","Owner"}}}}}}}}}}}});
    result["registry"]={{"type","object"},{"additionalProperties",false},{"required",{"Entries"}},
        {"properties",{{"SchemaVersion",{{"description","Informational authoring version; supported fields are validated independently."}}},
            {"Entries",{{"type","array"},{"maxItems",256},{"items",registryEntry}}}}},
        {"description","Enabled loose schema mods and cooked declarations share native-registry enrollment and client/server declarations. Every asset still requires a correct live type and verified native identity; a declaration does not construct an asset or authorize cleanup."}};
    json nativeRegistries={{"type","object"},{"additionalProperties",false},{"properties",json::object()}};
    const json nativePath=registryAssetPath;
    for(const auto& family:PS::NativeDataFamilies::Families)
        nativeRegistries["properties"][family.Lane]={{"type","array"},{"maxItems",4096},{"uniqueItems",true},{"items",exactObjectPath},
            {"description","Exact existing cooked objects only. Startup identity enrollment does not synthesize assets, activate hooks or certify gameplay/save lifecycle."}};
    for(const auto* lane:{"AIDataAssets","DifficultySettings","Emotes","Followers","Runecrafting","StatusEffects","WeatherProfiles"})
        nativeRegistries["properties"][lane]={{"type","array"},{"maxItems",4096},{"uniqueItems",true},{"items",exactObjectPath},
            {"description","Exact existing cooked objects enrolled at startup for this extended native domain."}};
    nativeRegistries["properties"]["CacheAssets"]={{"type","array"},{"maxItems",4096},{"uniqueItems",true},
        {"items",{{"type","string"},{"maxLength",1024},{"pattern",R"(^/(?!(?:Script|Engine)/)[A-Za-z0-9_.-]+/(?:[^\x00-\x1f\x7f\\:]*/)?[^\x00-\x1f\x7f\\:/]*\.[^\x00-\x1f\x7f\\:/]+$)"},{"not",{{"pattern",R"(\.\.)"}}}}},
        {"description","Original artwork references; not gameplay registry identities."}};
    const json schemaPath={{"type","object"},{"additionalProperties",false},{"required",{"Path","Source"}},{"properties",{{"Path",nativePath},{"Source",{{"const","Schema"}}}}}};
    for(const auto* lane:{"Items","Recipes","Quests","CombatSpells","UtilitySpells","Prayers","Gods","EquipmentEffects","Journals","Lore","WearableMeshData","MeleeAttackClasses","RangedAttackClasses","WorldComponents"})
        nativeRegistries["properties"][lane]={{"type","array"},{"maxItems",4096},{"uniqueItems",true},{"items",{{"anyOf",{nativePath,schemaPath}}}}};
    for(const auto* lane:{"MeleeAttackClasses","RangedAttackClasses","WorldComponents"})nativeRegistries["properties"][lane]["items"]=nativePath;
    nativeRegistries["properties"]["WorldComponents"]={{"type","array"},{"maxItems",4096},{"uniqueItems",true},{"items",exactClassPath},{"description","Mod-owned, nonreplicated cooked ActorComponent classes enrolled once per local gameplay GameState."}};
    nativeRegistries["properties"]["ConsoleCommands"]={{"type","array"},{"maxItems",256},{"items",{
        {"type","object"},{"additionalProperties",false},{"required",{"Version","Id","Class"}},{"properties",{
            {"Version",{{"const",1}}},{"Id",{{"type","string"},{"minLength",1},{"maxLength",96},{"pattern","^[A-Za-z0-9_.-]+$"},{"not",{{"enum",{".",".."}}}}}},
            {"Class",exactClassPath}}}}},
        {"description","Mod-owned host-only local console handlers on existing GameState components. Runtime validates unique IDs, class ownership and the four-pin local Blueprint signature."}};
    nativeRegistries["properties"]["LocalServices"]=nativeRegistries["properties"]["ConsoleCommands"];
    auto& localServices=nativeRegistries["properties"]["LocalServices"];
    localServices["items"]["properties"]["Templates"]={{"type","boolean"}};
    localServices["items"]["properties"]["ComputeProviders"]={{"type","array"},{"maxItems",32},{"uniqueItems",true},{"items",{{"type","string"},{"maxLength",193},{"pattern","^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$"},
        {"not",{{"pattern",R"((?:^|/)\.{1,2}(?:/|$))"}}}}}};
    localServices["items"]["anyOf"]={json{{"required",{"Templates"}},{"properties",{{"Templates",{{"const",true}}}}}},
        json{{"required",{"ComputeProviders"}},{"properties",{{"ComputeProviders",{{"minItems",1}}}}}}};
    localServices["description"]="Explicit local template and native compute services. Runtime binds owner, class, local PlayerController, exact typed pins and allowed owner-prefixed native providers.";
    result["registry"]["definitions"]["modOwnedCookedPaths"]={{"type","array"},{"maxItems",4096},{"uniqueItems",true},
        {"items",exactObjectPath},
        {"description","Runtime requires the owning /Owner/ or /Game/Mods/Owner/ namespace and rejects case-insensitive duplicates. Strings only; no Source:Schema or arbitrary property writes."}};
    nativeRegistries["properties"]["Skills"]={{"$ref","#/definitions/modOwnedCookedPaths"},{"description","Staged declaration only. Native enrollment remains blocked pending verified ESkill consumers and lifecycle."}};
    nativeRegistries["properties"]["SkillPerks"]={{"$ref","#/definitions/modOwnedCookedPaths"},{"description","Staged declaration only. Native enrollment remains blocked pending verified perk startup/cache and unlock lifecycle."}};
    nativeRegistries["properties"]["Enums"]={{"$ref","#/definitions/modOwnedCookedPaths"},{"description","Read-only verification of exact mod-owned cooked UserDefinedEnum symbol tables; never extends a native enum."}};
    result["registry"]["properties"]["NativeRegistries"]=nativeRegistries;
    result["registry"]["properties"]["LoaderDefinitions"]={{"type","object"},{"additionalProperties",false},{"properties",json::object()}};
    result["registry"]["properties"]["LoaderDefinitions"]["properties"]["DataTables"]={{"type","object"},{"maxProperties",4096},{"propertyNames",exactObjectPath},
        {"additionalProperties",{{"type","object"},{"required",json::array({"Target"})},{"additionalProperties",false},
            {"properties",{{"Target",{{"type","string"},{"maxLength",1024},{"pattern",R"(^/Game/(?:[!-.0-9;-\[\]-~]*/)*[!-\-0-9;-\[\]-~]*\.[!-\-0-9;-\[\]-~]+$)"},{"not",{{"pattern",R"(\.\.)"}}}}}}}}},
        {"description","Append missing rows from each mod-owned cooked source DataTable key into its exact plain vanilla Target before loose JSON edits. Runtime verifies identical RowStruct, row limits and copies; existing target rows are preserved."}};
    const json loaderDefinitionKey={{"maxLength",1024},{"pattern",R"(^/(?!(?:Script|Engine)/)[A-Za-z0-9_.-]+/(?:[^\r\n\t]*/)?[^\r\n\t/]*\.[^\r\n\t/]*[^\r\n\t/.]$)"},{"not",{{"pattern",R"(\.\.)"}}}};
    for(const auto* lane:{"Recipes","Journals","Lore"})result["registry"]["properties"]["LoaderDefinitions"]["properties"][lane]=
        {{"type","object"},{"maxProperties",4096},{"propertyNames",loaderDefinitionKey},
        {"additionalProperties",{{"type","object"},{"properties",{{"Unlock",{{"type","boolean"}}}}},
            {"not",{{"anyOf",{json{{"required",{"$Patch"}}},json{{"required",{"$Clone"}}},json{{"required",{"$Target"}}},
                json{{"required",{"VendorID"}}},json{{"required",{"RuneSchemaVendors"}}},json{{"required",{"VanillaVendors"}}}}}}}}}};
    nativeRegistries["properties"]["Buildings"]={{"type","array"},{"maxItems",4096},{"uniqueItems",true},{"items",exactObjectPath},
        {"description","Existing cooked BuildingPieceData only. Preserves native identity and gameplay; no schema clones or automatic unlock."}};
    result["registry"]["properties"]["NativeRegistries"]=nativeRegistries;
    const json cookedBuildingPlacement={{"type","object"},{"additionalProperties",false},{"required",{"Collection"}},
        {"properties",{{"Collection",{{"type","string"},{"minLength",1},{"maxLength",256},{"pattern",R"(^[^\r\n\t\x00]*$)"}}},
            {"PageIndex",{{"type","integer"},{"minimum",0},{"maximum",2147483647}}}}}};
    const json cookedBuildingIdentity={{"type","string"},{"minLength",1},{"maxLength",1024},{"pattern",R"(^[^\r\n\t\x00]*$)"}};
    result["registry"]["properties"]["LoaderDefinitions"]["properties"]["Buildings"]=
        {{"type","object"},{"maxProperties",4096},{"propertyNames",exactObjectPath},
        {"additionalProperties",{{"type","object"},{"additionalProperties",false},{"properties",{
            {"PersistenceID",cookedBuildingIdentity},
            {"InternalName",cookedBuildingIdentity},
            {"Unlock",{{"type","boolean"},{"default",false}}},
            {"AddTo",{{"anyOf",{cookedBuildingPlacement,{{"type","array"},{"minItems",1},{"maxItems",64},{"items",cookedBuildingPlacement}}}}}}
        }}}}};
    {
        // SkillDefinitions.h Detail::ObjectPath: printable ASCII without '\' or ':', no "..", one dot in the last segment.
        const json objectPath={{"type","string"},{"minLength",4},{"maxLength",1024},
            {"pattern",R"(^(?!.*\.\.)/(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]+$)"}};
        const json effectClass={{"type","string"},{"minLength",4},{"maxLength",1024},
            {"pattern",R"(^(?!.*\.\.)/(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]*_C$)"},{"description","DominionGameplayEffectData class path ending in _C."}};
        // Not a NewSkills skill (/Game/RuneSchema/...): Template and XPFromSkills name game or cooked skills.
        json cookedSkillPath=objectPath;cookedSkillPath["not"]={{"pattern","^/[Gg][Aa][Mm][Ee]/[Rr][Uu][Nn][Ee][Ss][Cc][Hh][Ee][Mm][Aa]/"}};
        // CookedPakRegistryManifest OwnedObjectPath without the owner: /<Owner>/... or /Game/Mods/<Owner>/...; the owner is checked at runtime.
        const json ownedObjectPath={{"type","string"},{"maxLength",1024},
            {"pattern",R"(^(?!.*\.\.)/(?:[Gg][Aa][Mm][Ee]/[Mm][Oo][Dd][Ss]/|(?!(?:[Gg][Aa][Mm][Ee]|[Ee][Nn][Gg][Ii][Nn][Ee]|[Ss][Cc][Rr][Ii][Pp][Tt]|[Rr][Uu][Nn][Ee][Ss][Cc][Hh][Ee][Mm][Aa]|[Ff][Mm][Oo][Dd][Ee][Ll])/))[A-Za-z0-9_.-]{1,96}/(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]+$)"}};
        json source={{"type","object"},{"additionalProperties",false},{"required",{"Id","Function","XP"}},{"properties",{
            {"Id",{{"type","string"},{"pattern","^[A-Za-z0-9_-]{1,96}$"}}},
            {"Function",{{"type","string"},{"pattern",R"(^/[!-9;-\[\]-~]*\.[!-9;-\[\]-~]*:[A-Za-z0-9_-]{1,128}$)"},{"not",{{"pattern","\\.\\."}}},{"minLength",6},{"maxLength",512},
                {"description","Full game function path. XP is awarded after the function runs through ProcessEvent (Blueprint events, RPCs and script-callable functions)."}}},
            {"XP",{{"type","integer"},{"minimum",1},{"maximum",1000000}}},
            {"Subject",{{"type","string"},{"pattern","^[A-Za-z0-9_-]{1,128}$"},{"default","Self"},{"description","\"Self\" (the object the function ran on) or an object parameter name; it must lead to a player controller."}}},
            {"Where",{{"type","object"},{"maxProperties",8},{"propertyNames",{{"pattern","^[A-Za-z0-9_-]{1,128}$"}}},{"additionalProperties",{{"type",{"boolean","integer","string"}},{"maxLength",128}}},
                {"description","Required parameter values: bool, integer (including enums) or name/string."}}},
            {"CooldownSeconds",{{"type","number"},{"minimum",0},{"maximum",3600}}},{"$Comment",text}}}};
        const json identity={{"type","string"},{"pattern","^[!-~]{1,128}$"},{"description","Optional check against the cooked asset; a mismatch refuses the skill."}};
        json skill={{"type","object"},{"additionalProperties",false},{"properties",{
            {"PersistenceID",identity},
            {"InternalName",identity},
            {"MaxLevel",{{"type","integer"},{"minimum",1},{"maximum",200},{"description","Optional override applied before enrollment."}}},
            {"SkillType",{{"type","integer"},{"minimum",1},{"maximum",255},{"description","Optional fixed ESkill value. Leave it out: RuneSchema keeps the cooked value when no other skill uses it, otherwise assigns a free one from 17. A pinned value another skill already uses refuses this skill."}}},
            {"XPSources",{{"type","array"},{"maxItems",32},{"items",source}}},{"$Comment",text}}}};
        const json gameSkill={{"type","object"},{"additionalProperties",false},{"required",{"XPSources"}},{"properties",{
            {"XPSources",{{"type","array"},{"minItems",1},{"maxItems",32},{"items",source}}},{"$Comment",text}}},
            {"description","XP sources only. The game's skill is not enrolled or changed; MaxLevel and identity checks apply to the mod's own skills."}};
        json action={{"type","object"},{"required",{"Type"}},{"oneOf",json::array({
            json{{"additionalProperties",false},{"required",{"Type","Effect"}},{"properties",{{"Type",{{"const","ApplyEffect"}}},{"Effect",effectClass},{"$Comment",text},{"EndOn",{{"type","array"},{"minItems",1},{"maxItems",2},{"uniqueItems",true},{"items",{{"enum",{"Attack","DamageTaken"}}}},{"description","Remove the applied effect when the target attacks or takes damage."}}}}}},
            json{{"additionalProperties",false},{"required",{"Type","Effect"}},{"properties",{{"Type",{{"const","RemoveEffect"}}},{"Effect",effectClass},{"$Comment",text}}}},
            json{{"additionalProperties",false},{"required",{"Type","Item"}},{"properties",{{"Type",{{"const","GrantItem"}}},{"Item",objectPath},{"Count",{{"type","integer"},{"minimum",1},{"maximum",999}}},{"$Comment",text}}}},
            json{{"additionalProperties",false},{"required",{"Type","Skill","XP"}},{"properties",{{"Type",{{"const","GrantXP"}}},{"Skill",objectPath},{"XP",{{"type","integer"},{"minimum",1},{"maximum",1000000}}},{"$Comment",text}}}}})}};
        json trigger=source;trigger["required"]={"Id","Function","Action"};trigger["properties"].erase("XP");
        trigger["properties"]["Function"]["description"]="Full game function path. The trigger is checked after the function runs through ProcessEvent (Blueprint events, RPCs and script-callable functions).";
        trigger["properties"]["Chance"]={{"type","number"},{"exclusiveMinimum",0},{"maximum",1},{"default",1}};
        trigger["properties"]["Targets"]={{"enum",{"Self","Nearby","Others"}},{"default","Self"}};
        trigger["properties"]["Radius"]={{"type","number"},{"exclusiveMinimum",0},{"maximum",100},{"description","Metres. Required for Targets Nearby or Others."}};
        trigger["properties"]["Action"]=action;
        // Nearby and Others need a Radius; Self (the default) takes none.
        trigger["anyOf"]=json::array({json{{"required",{"Targets","Radius"}},{"properties",{{"Targets",{{"enum",{"Nearby","Others"}}}}}}},
            json{{"properties",{{"Targets",{{"const","Self"}}}}},{"not",{{"required",{"Radius"}}}}}});
        const json perkVideo=videoSpec({},"",true,"None","Optional Bink usage video (cooked UBinkMediaPlayer path or mod-relative .bk2) assigned to USkillPerkData::PerkUsageVideo.");
        const json perk={{"type","object"},{"additionalProperties",false},{"properties",{
            {"Triggers",{{"type","array"},{"maxItems",16},{"items",trigger}}},{"Video",perkVideo},{"$Comment",text}}}};
        const json spellXP={{"type","object"},{"additionalProperties",false},{"required",{"Id","WhileEquipped","XPEvent"}},{"properties",{
            {"Id",{{"type","string"},{"pattern","^[A-Za-z0-9_-]{1,96}$"}}},
            {"WhileEquipped",{{"type","array"},{"minItems",1},{"maxItems",64},{"uniqueItems",true},{"items",ownedObjectPath},
                {"description","Cooked items owned by this mod. While the player wears any one, their spell-damage XP uses XPEvent."}}},
            {"XPEvent",{{"type","object"},{"additionalProperties",false},{"required",{"DataTable","RowName"}},{"properties",{
                {"DataTable",ownedObjectPath},{"RowName",{{"type","string"},{"pattern","^[!-~]{1,128}$"}}},{"$Comment",text}}},
                {"description","A row in this mod's cooked XP-event table, with the same row type as the game's spell XP table. The row decides which skill earns the XP."}}},
            {"$Comment",text}}}};
        const json newPerk={{"type","object"},{"additionalProperties",false},{"required",{"Id","Level","Name"}},{"properties",{{"Id",{{"type","string"},{"pattern","^[A-Za-z0-9_]{1,48}$"}}},{"Level",{{"type","integer"},{"minimum",1},{"maximum",200}}},{"Name",{{"type","string"},{"minLength",1},{"maxLength",64}}},{"Description",{{"type","string"},{"minLength",1},{"maxLength",1024}}},{"Icon",objectPath},{"Video",perkVideo},{"Effects",{{"type","array"},{"minItems",1},{"maxItems",8},{"uniqueItems",true},{"items",objectPath}}},{"Spell",objectPath},{"Recipes",{{"type","array"},{"minItems",1},{"maxItems",16},{"uniqueItems",true},{"items",objectPath}}},{"Triggers",{{"type","array"},{"maxItems",16},{"items",trigger}}},{"PersistenceID",identity},{"InternalName",identity},{"$Comment",text}}}};
        const json newShare={{"type","object"},{"additionalProperties",false},{"required",{"Skill","Share"}},{"properties",{{"Skill",cookedSkillPath},{"Share",{{"type","number"},{"exclusiveMinimum",0},{"maximum",100}}},{"$Comment",text}}}};
        const json newIcons={{"type","object"},{"additionalProperties",false},{"properties",{{"Icon",objectPath},{"Background",objectPath},{"Tag",objectPath},{"Symbol",objectPath},{"$Comment",text}}},{"description","Cooked texture object paths; one that does not load keeps the template's icon."}};
        const json newMinor={{"type","object"},{"additionalProperties",false},{"required",{"Effect","Bands"}},{"properties",{{"Effect",effectClass},{"Image",objectPath},{"Bands",{{"type","array"},{"minItems",1},{"maxItems",20},{"items",{{"type","object"},{"additionalProperties",false},{"required",{"To","Amount","Text"}},{"properties",{{"To",{{"type","integer"},{"minimum",1},{"maximum",200}}},{"Amount",{{"type","number"}}},{"Text",{{"type","string"},{"minLength",1},{"maxLength",256}}},{"$Comment",text}}}}}}},{"$Comment",text}}},{"description","Per-level stat rows: each band is an instance of Effect with Data.AmountToModify set to Amount, active up to level To."}};
        json newSkill={{"type","object"},{"additionalProperties",false},{"required",{"Name"}},{"properties",{
            {"Name",{{"type","string"},{"minLength",1},{"maxLength",64},{"description","Shown in the Skills panel."}}},
            {"Description",{{"type","string"},{"minLength",1},{"maxLength",1024}}},
            {"HowToLevel",{{"type","string"},{"minLength",1},{"maxLength",256},{"description","The Skills panel line under the icon. Default: Description."}}},
            {"MaxLevel",{{"type","integer"},{"minimum",1},{"maximum",200},{"default",99}}},
            {"Icons",newIcons},
            {"Template",cookedSkillPath},
            {"PersistenceID",identity},{"InternalName",identity},
            {"SkillType",{{"type","integer"},{"minimum",1},{"maximum",255}}},
            {"XPSources",{{"type","array"},{"maxItems",32},{"items",source}}},
            {"XPFromSkills",{{"type","array"},{"minItems",1},{"maxItems",16},{"items",newShare},{"description","Gain Share x the XP the player gains in another (game or cooked) skill."}}},
            {"Perks",{{"type","array"},{"minItems",1},{"maxItems",64},{"items",newPerk},{"description","Perks built at startup; each unlocks at Level of this skill. Effects are cooked gameplay effect classes applied while unlocked; Spell grants a cooked UtilitySpellData; Recipes unlocks cooked recipes; Triggers are RuneSchema perk triggers."}}},
            {"MinorPerks",newMinor},
            {"MenuAfter",objectPath},
            {"$Comment",text}}}};
        newSkill["properties"]["Template"]["description"]="A cooked SkillData the new skill starts as a copy of. Default: the game's Magic.";
        newSkill["properties"]["MenuAfter"]["description"]="A SkillData path: this skill is listed right after it in the Skills menu.";
        // Without MaxLevel the skill caps at 99, so perk levels and band ends stop there too.
        newSkill["if"]={{"not",{{"required",{"MaxLevel"}}}}};
        newSkill["then"]["properties"]["Perks"]["items"]["properties"]["Level"]["maximum"]=99;
        newSkill["then"]["properties"]["MinorPerks"]["properties"]["Bands"]["items"]["properties"]["To"]["maximum"]=99;
        result["skills"]={{"type","object"},{"additionalProperties",false},{"anyOf",json::array({json{{"required",{"Skills"}}},json{{"required",{"NewSkills"}}},json{{"required",{"GameSkills"}}},json{{"required",{"Perks"}}},json{{"required",{"SpellXP"}}}})},{"properties",{
            {"Skills",{{"type","object"},{"maxProperties",256},{"propertyNames",ownedObjectPath},{"additionalProperties",skill},
                {"description","Cooked SkillData owned by this mod (/<Mod>/... or /Game/Mods/<Mod>/...), keyed by full object path. Enrolled at startup as new skills."}}},
            {"NewSkills",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",{{"pattern","^[A-Za-z0-9_]{1,48}$"}}},{"additionalProperties",newSkill},
                {"description","Skills made from JSON alone, keyed by a short name. RuneSchema builds each SkillData at startup as /Game/RuneSchema/<Mod>/Skills/SKILL_<Name> and enrolls it."}}},
            {"GameSkills",{{"type","object"},{"minProperties",1},{"maxProperties",64},
                {"propertyNames",{{"minLength",4},{"maxLength",1024},
                    {"pattern",R"(^(?!.*\.\.)/(?![Ss][Cc][Rr][Ii][Pp][Tt]/|[Ee][Nn][Gg][Ii][Nn][Ee]/)(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]+$)"},
                    {"not",{{"pattern","/[Dd][Ee][Pp][Rr][Ee][Cc][Aa][Tt][Ee][Dd][Ss][Kk][Ii][Ll][Ll][Ss]/"}}}}},{"additionalProperties",gameSkill},
                {"description","The game's own registered skills (vanilla or add-on mounts such as /Fishing/), keyed by SkillData path, with extra XP sources. Retired DeprecatedSkills paths are refused."}}},
            {"Perks",{{"type","object"},{"maxProperties",256},{"propertyNames",ownedObjectPath},{"additionalProperties",perk},
                {"description","Cooked SkillPerkData owned by this mod, keyed by full object path, with trigger rules. Triggers run only for players whose level meets the perk's PerkUnlockInfo."}}},
            {"SpellXP",{{"type","array"},{"minItems",1},{"maxItems",32},{"items",spellXP},
                {"description","Spell-damage XP switches to the mod's cooked XP-event row while the player wears one of the mod's items; the game's row returns otherwise."}}},
            {"$Comment",text}}},
            {"description","Skills document: the mod's own cooked SkillData (Skills), extra XP sources for the game's skills (GameSkills), perk triggers (Perks) and spell XP rules (SpellXP). Read at startup; restart to apply."}};
    }
    {
        const json objectPath={{"type","string"},{"minLength",4},{"maxLength",1024},{"pattern",R"(^(?!.*\.\.)/(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]+$)"}};
        const json classPath={{"type","string"},{"minLength",4},{"maxLength",1024},{"pattern",R"(^(?!.*\.\.)/(?:Script/(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]+|(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]+_C)$)"}};
        const json identity={{"type","string"},{"pattern","^[!-~]{1,128}$"}};
        const json gameplayTag={{"type","string"},{"minLength",1},{"maxLength",160},{"pattern","^[A-Za-z0-9_-]+(?:\\.[A-Za-z0-9_-]+)*$"}};
        const json cookedSpellTemplate={{"allOf",json::array({objectPath,json{{"not",{{"pattern","^/[Gg][Aa][Mm][Ee]/[Rr][Uu][Nn][Ee][Ss][Cc][Hh][Ee][Mm][Aa]/.*/[Ss][Pp][Ee][Ll][Ll][Ss]/"}}}}})}};
        const json runeCostEntry={{"type","object"},{"additionalProperties",false},{"required",{"Item"}},{"properties",{
            {"Item",objectPath},{"Count",{{"type","integer"},{"minimum",1},{"maximum",9999},{"default",1}}},{"$Comment",text}}}};
        const json runeCost={{"type","array"},{"maxItems",8},{"items",runeCostEntry},{"description","Item/rune costs for SpellModule_CostItems. Pass [] to remove rune costs."}};
        const json effectEntry={{"anyOf",json::array({
            classPath,
            json{{"type","object"},{"additionalProperties",false},{"required",{"Effect"}},{"properties",{
                {"Effect",classPath},
                {"Target",{{"type","string"},{"enum",{"OverlappedTargets","CollisionTarget","SpellOwner","SpellTargetActors"}},{"default","SpellOwner"}}},
                {"Trigger",{{"type","string"},{"enum",{"Immediate","FinishedCasting","StartedExpiring","Expired"}},{"default","Immediate"}}},
                {"IgnoreOwner",{{"type","boolean"},{"default",false}}},
                {"RemoveOnShutdown",{{"type","boolean"},{"default",false}}},
                {"RemoveSameBeforeApply",{{"type","boolean"},{"default",false}}},
                {"$Comment",text}}}}
        })}};
        const json castXpEvent={{"type","object"},{"additionalProperties",false},{"required",{"DataTable","RowName"}},{"properties",{
            {"DataTable",objectPath},{"RowName",identity},{"$Comment",text}}}};
        const json spawnActor={{"type","object"},{"additionalProperties",false},{"required",{"ActorClass"}},{"properties",{
            {"ActorClass",classPath},{"Attach",{{"type","boolean"},{"default",false}}},
            {"UseTargetTransform",{{"type","boolean"},{"default",true}}},
            {"Lifespan",{{"type","number"},{"minimum",0},{"maximum",3600},{"default",0}}},
            {"$Comment",text}}}};
        const json spawnVfx={{"type","object"},{"additionalProperties",false},{"required",{"ActorClass"}},{"properties",{
            {"ActorClass",classPath},{"BlockExpiration",{{"type","boolean"},{"default",false}}},{"$Comment",text}}}};
        const json unlockVideo={{"anyOf",json::array({
            json{{"type","string"},{"minLength",1},{"maxLength",512}},
            json{{"type","object"},{"additionalProperties",false},{"required",{"Path"}},{"properties",{
                {"Path",{{"type","string"},{"minLength",1},{"maxLength",512}}},
                {"Loop",{{"type","boolean"},{"default",true}}},
                {"$Comment",text}}}}
        })}};
        const json unlockSpec={{"type","object"},{"additionalProperties",false},{"required",{"Skill","Level"}},{"properties",{
            {"Skill",objectPath},{"Level",{{"type","integer"},{"minimum",1},{"maximum",200}}},
            {"PerkName",{{"type","string"},{"minLength",1},{"maxLength",64}}},
            {"Description",{{"type","string"},{"minLength",1},{"maxLength",1024}}},
            {"Icon",objectPath},{"Video",unlockVideo},{"$Comment",text}}},
            {"description","Auto-generates a SkillPerkData unlocking this spell at Level of Skill and wires UtilitySpellData.OwningPerk."}};
        const json newSpell={{"type","object"},{"additionalProperties",false},{"required",{"Name"}},{"properties",{
            {"Name",{{"type","string"},{"minLength",1},{"maxLength",64}}},
            {"SpecialRequirementsText",{{"type","string"},{"minLength",1},{"maxLength",256}}},
            {"Template",cookedSpellTemplate},
            {"PersistenceID",identity},{"InternalName",identity},
            {"Icon",objectPath},{"TagIcon",objectPath},
            {"Cooldown",{{"type","number"},{"minimum",0},{"maximum",3600}}},
            {"CastType",{{"type","string"},{"enum",{"Instant","Placed","Aimed","AllowMovementThenCastInstant"}}}},
            {"NeedsUnlocking",{{"type","boolean"}}},
            {"AllowWhileFalling",{{"type","boolean"}}},
            {"BlockInventoryDuringCast",{{"type","boolean"}}},
            {"ContinuouslyCast",{{"type","boolean"}}},
            {"CenterOnCaster",{{"type","boolean"}}},
            {"AlwaysPlaceOnSurface",{{"type","boolean"}}},
            {"RotateVisualizationWithAim",{{"type","boolean"}}},
            {"PlacementActorClass",classPath},
            {"PlacementAdjustment",{{"type","string"},{"enum",{"None","Distance","Rotation","Scale"}}}},
            {"MaxPlacementDistance",{{"type","number"},{"minimum",0},{"maximum",50000}}},
            {"DistanceAboveGround",{{"type","number"},{"minimum",-1000},{"maximum",10000}}},
            {"BlockingTags",{{"type","array"},{"maxItems",16},{"items",gameplayTag}}},
            {"NotifyFailedSpecialRequirements",{{"type","array"},{"maxItems",16},{"items",gameplayTag}}},
            {"OwningPerk",objectPath},
            {"Unlock",unlockSpec},
            {"ReplaceModules",{{"type","boolean"},{"default",false}}},
            {"RuneCost",runeCost},
            {"StaminaCost",{{"type","number"},{"minimum",0},{"maximum",10000}}},
            {"Duration",{{"type","number"},{"minimum",0.05},{"maximum",3600}}},
            {"CastXPEvent",castXpEvent},
            {"Effects",{{"type","array"},{"minItems",1},{"maxItems",8},{"items",effectEntry}}},
            {"UtilitySpellClass",classPath},
            {"BlueprintGraphClass",classPath},
            {"SpawnActor",spawnActor},
            {"SpawnVFX",spawnVfx},
            {"$Comment",text}}},
            {"not",{{"required",{"OwningPerk","Unlock"}}}}};
        const json spellPatch={{"type","object"},{"additionalProperties",false},{"minProperties",1},{"properties",{
            {"Name",{{"type","string"},{"minLength",1},{"maxLength",64}}},
            {"SpecialRequirementsText",{{"type","string"},{"maxLength",256}}},
            {"Icon",objectPath},{"TagIcon",objectPath},
            {"Cooldown",{{"type","number"},{"minimum",0},{"maximum",3600}}},
            {"NeedsUnlocking",{{"type","boolean"}}},
            {"AllowWhileFalling",{{"type","boolean"}}},
            {"BlockInventoryDuringCast",{{"type","boolean"}}},
            {"OwningPerk",objectPath},
            {"RuneCost",runeCost},
            {"StaminaCost",{{"type","number"},{"minimum",0},{"maximum",10000}}},
            {"Duration",{{"type","number"},{"minimum",0.05},{"maximum",3600}}},
            {"$Comment",text}}}};
        const json combination={{"type","object"},{"additionalProperties",false},{"required",{"Spell1","Spell2","CombinationSpell"}},{"properties",{
            {"Spell1",objectPath},{"Spell2",objectPath},{"CombinationSpell",objectPath},
            {"TransformType",{{"type","string"},{"enum",{"ExistingSpell","NewSpell","Midpoint","TypeOfSpell1","TypeOfSpell2"}},{"default","ExistingSpell"}}},
            {"$Comment",text}}}};
        const json detectionFx={{"type","object"},{"additionalProperties",false},{"required",{"Color"}},{"properties",{
            {"Color",{{"type","array"},{"minItems",3},{"maxItems",4},{"items",{{"type","number"},{"minimum",0},{"maximum",100}}}}},
            {"DepthStencilValue",{{"type","integer"},{"minimum",0},{"maximum",255},{"default",1}}},
            {"$Comment",text}}}};
        result["spells"]={{"type","object"},{"additionalProperties",false},
            {"anyOf",json::array({json{{"required",{"NewSpells"}}},json{{"required",{"UtilitySpells"}}},json{{"required",{"Combinations"}}},json{{"required",{"DetectionFX"}}},json{{"required",{"RequirementText"}}}})},
            {"properties",{
                {"NewSpells",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",{{"pattern","^[A-Za-z0-9_]{1,48}$"}}},{"additionalProperties",newSpell},
                    {"description","Utility spells created from JSON alone, keyed by short spell name. Built at startup at /Game/RuneSchema/<Mod>/Spells/USD_<Name> and enrolled into UtilitySpellDataSubsystem."}}},
                {"UtilitySpells",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",objectPath},{"additionalProperties",spellPatch},
                    {"description","Overrides applied to existing vanilla or cooked UtilitySpellData assets (cooldown, rune cost, stamina cost, OwningPerk, etc.)."}}},
                {"Combinations",{{"type","array"},{"minItems",1},{"maxItems",64},{"items",combination},
                    {"description","Spell combinations appended to UtilityMagicSettings.SpellCombinations (USC_UtilitySpellCombinations)."}}},
                {"DetectionFX",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",gameplayTag},{"additionalProperties",detectionFx},
                    {"description","Detection spell highlight colors added to UtilityMagicSettings.TargetTagToDetectionSpellFXConfig."}}},
                {"RequirementText",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",gameplayTag},{"additionalProperties",{{"type","string"},{"minLength",1},{"maxLength",256}}},
                    {"description","Special requirement failure messages added to UtilityMagicSettings.SpecialRequirementTextMapDataAsset (DA_UtilityMagic_SpecialRequirementsTagToText)."}}},
                {"$Comment",text}}},
            {"description","Utility spells document: JSON-created utility spells (NewSpells), overrides on existing spells (UtilitySpells), spell combinations (Combinations), detection FX tags (DetectionFX), and special-requirement failure text (RequirementText). Read at startup; restart to apply."}};
    }
    {
        const json objectPath={{"type","string"},{"minLength",4},{"maxLength",1024},{"pattern",R"(^(?!.*\.\.)/(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]+$)"}};
        const json identity={{"type","string"},{"pattern","^[!-~]{1,128}$"}};
        const json gameplayTag={{"type","string"},{"minLength",1},{"maxLength",160},{"pattern","^[A-Za-z0-9_-]+(?:\\.[A-Za-z0-9_-]+)*$"}};
        const json formatArgs={{"type","object"},{"maxProperties",16},{"additionalProperties",{{"type","string"},{"maxLength",256}}}};
        const json associatedGod={{"anyOf",json::array({json{{"type","null"}},json{{"type","string"},{"maxLength",0}},objectPath})}};
        const json prayerUnlock={{"type","object"},{"additionalProperties",false},{"required",{"Skill","Level"}},{"properties",{
            {"Skill",objectPath},
            {"Level",{{"type","integer"},{"minimum",1},{"maximum",255}}},
            {"PerkName",{{"type","string"},{"minLength",1},{"maxLength",64}}},
            {"Description",{{"type","string"},{"minLength",1},{"maxLength",1024}}},
            {"Icon",objectPath},
            {"PersistenceID",identity},
            {"InternalName",identity},
            {"$Comment",text}}}};
        const json newPrayer={{"type","object"},{"additionalProperties",false},{"required",{"Name"}},{"properties",{
            {"Name",{{"type","string"},{"minLength",1},{"maxLength",64}}},
            {"Template",objectPath},
            {"Description",{{"type","string"},{"minLength",1},{"maxLength",1024}}},
            {"EffectsDescription",{{"type","string"},{"minLength",1},{"maxLength",1024}}},
            {"EffectsDescriptionFormatArguments",formatArgs},
            {"Icon",objectPath},{"LockedIcon",objectPath},
            {"ActivationSound",objectPath},{"EquipUISound",objectPath},
            {"Order",{{"type","integer"},{"minimum",0},{"maximum",10000}}},
            {"PrayerBookOrderNumber",{{"type","integer"},{"minimum",0},{"maximum",10000}}},
            {"PointsCost",{{"type","integer"},{"minimum",0},{"maximum",100}}},
            {"PrayerPointsCost",{{"type","integer"},{"minimum",0},{"maximum",100}}},
            {"ActivatePrayerAbility",objectPath},
            {"GameplayEffect",objectPath},{"GameplayEffectData",objectPath},
            {"AssociatedGod",associatedGod},
            {"OwningPerk",objectPath},
            {"Unlock",prayerUnlock},
            {"PersistenceID",identity},{"InternalName",identity},
            {"$Comment",text}}}};
        const json prayerPatch={{"type","object"},{"additionalProperties",false},{"minProperties",1},{"properties",{
            {"Name",{{"type","string"},{"minLength",1},{"maxLength",64}}},
            {"Description",{{"type","string"},{"minLength",1},{"maxLength",1024}}},
            {"EffectsDescription",{{"type","string"},{"minLength",1},{"maxLength",1024}}},
            {"EffectsDescriptionFormatArguments",formatArgs},
            {"Icon",objectPath},{"LockedIcon",objectPath},
            {"ActivationSound",objectPath},{"EquipUISound",objectPath},
            {"Order",{{"type","integer"},{"minimum",0},{"maximum",10000}}},
            {"PrayerBookOrderNumber",{{"type","integer"},{"minimum",0},{"maximum",10000}}},
            {"PointsCost",{{"type","integer"},{"minimum",0},{"maximum",100}}},
            {"PrayerPointsCost",{{"type","integer"},{"minimum",0},{"maximum",100}}},
            {"ActivatePrayerAbility",objectPath},
            {"GameplayEffect",objectPath},{"GameplayEffectData",objectPath},
            {"AssociatedGod",associatedGod},
            {"OwningPerk",objectPath},
            {"$Comment",text}}}};
        const json newGod={{"type","object"},{"additionalProperties",false},{"required",{"Name"}},{"properties",{
            {"Name",{{"type","string"},{"minLength",1},{"maxLength",64}}},
            {"Template",objectPath},
            {"Icon",objectPath},{"NotificationIcon",objectPath},
            {"UnlockQuest",objectPath},
            {"UnlockQuestTag",gameplayTag},{"UnlockQuest_ConversationEntryTag",gameplayTag},
            {"AlignmentAbility",objectPath},{"AlignmentAbilityData",objectPath},
            {"PersistenceID",identity},{"InternalName",identity},
            {"$Comment",text}}}};
        const json godPatch={{"type","object"},{"additionalProperties",false},{"minProperties",1},{"properties",{
            {"Name",{{"type","string"},{"minLength",1},{"maxLength",64}}},
            {"Icon",objectPath},{"NotificationIcon",objectPath},
            {"UnlockQuest",objectPath},
            {"UnlockQuestTag",gameplayTag},{"UnlockQuest_ConversationEntryTag",gameplayTag},
            {"AlignmentAbility",objectPath},{"AlignmentAbilityData",objectPath},
            {"$Comment",text}}}};
        result["prayers"]={{"type","object"},{"additionalProperties",false},
            {"anyOf",json::array({json{{"required",{"NewPrayers"}}},json{{"required",{"Prayers"}}},json{{"required",{"NewGods"}}},json{{"required",{"Gods"}}}})},
            {"properties",{
                {"NewPrayers",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",{{"pattern","^[A-Za-z0-9_]{1,48}$"}}},{"additionalProperties",newPrayer},
                    {"description","Prayers created from JSON, built at /Game/RuneSchema/<Mod>/Prayers/PRAYER_<Id> and enrolled into PrayerDataSubsystem."}}},
                {"Prayers",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",objectPath},{"additionalProperties",prayerPatch},
                    {"description","Overrides applied to existing vanilla or cooked PrayerDataAsset objects."}}},
                {"NewGods",{{"type","object"},{"minProperties",1},{"maxProperties",32},{"propertyNames",{{"pattern","^[A-Za-z0-9_]{1,48}$"}}},{"additionalProperties",newGod},
                    {"description","Gods created from JSON, built at /Game/RuneSchema/<Mod>/Prayers/GOD_<Id> and enrolled into GodDataSubsystem."}}},
                {"Gods",{{"type","object"},{"minProperties",1},{"maxProperties",32},{"propertyNames",objectPath},{"additionalProperties",godPatch},
                    {"description","Overrides applied to existing vanilla or cooked GodDataAsset objects."}}},
                {"$Comment",text}}},
            {"description","Prayers document: JSON-created prayers/gods (NewPrayers, NewGods) and overrides on existing prayers/gods (Prayers, Gods). Read at startup; restart to apply."}};
    }
    {
        const json objectPath={{"type","string"},{"minLength",4},{"maxLength",1024},{"pattern",R"(^(?!.*\.\.)/(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]+$)"}};
        const json classPath={{"type","string"},{"minLength",4},{"maxLength",1024},{"pattern",R"(^(?!.*\.\.)/(?:Script/(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]+|(?:[!-9;-\[\]-~]*/)?[!-,\-0-9;-\[\]-~]*\.[!-,\-0-9;-\[\]-~]+_C)$)"}};
        const json identity={{"type","string"},{"pattern","^[!-~]{1,128}$"}};
        const json gameplayTag={{"type","string"},{"minLength",1},{"maxLength",160},{"pattern","^[A-Za-z0-9_-]+(?:\\.[A-Za-z0-9_-]+)*$"}};
        const json mountTemplate={{"anyOf",json::array({
            json{{"type","string"},{"pattern","^(?:[Tt][Ee][Rr][Rr][Oo][Rr][Bb][Ii][Rr][Dd]|[Mm][Aa][Gg][Ii][Cc][Cc][Aa][Rr][Pp][Ee][Tt]|[Ff][Ll][Yy][Ii][Nn][Gg][Cc][Aa][Rr][Pp][Ee][Tt])$"}},
            json{{"allOf",json::array({objectPath,json{{"not",{{"pattern","^/[Gg][Aa][Mm][Ee]/[Rr][Uu][Nn][Ee][Ss][Cc][Hh][Ee][Mm][Aa]/.*/[Mm][Oo][Uu][Nn][Tt][Ss]/"}}}}})}}
        })}};
        const auto makeVec3=[&](double low,double high){
            const json boundedNum={{"type","number"},{"minimum",low},{"maximum",high}};
            return json{{"anyOf",json::array({
                json{{"type","array"},{"minItems",3},{"maxItems",3},{"items",boundedNum}},
                json{{"type","object"},{"additionalProperties",false},{"properties",{{"X",boundedNum},{"Y",boundedNum},{"Z",boundedNum},{"$Comment",text}}}},
                json{{"type","object"},{"additionalProperties",false},{"properties",{{"Pitch",boundedNum},{"Yaw",boundedNum},{"Roll",boundedNum},{"$Comment",text}}}}
            })}};
        };
        const json vec3Offset=makeVec3(-10000,10000);
        const json vec3Rot=makeVec3(-360,360);
        const json vec3RotRate=makeVec3(-36000,36000);
        const json cameraSpec={{"type","object"},{"additionalProperties",false},
            {"anyOf",json::array({json{{"required",{"ArmLength"}}},json{{"required",{"SocketOffset"}}},json{{"required",{"TargetOffset"}}},json{{"required",{"TransitionSpeed"}}}})},
            {"properties",{
            {"ArmLength",{{"type","number"},{"minimum",50},{"maximum",20000}}},
            {"SocketOffset",vec3Offset},
            {"TargetOffset",vec3Offset},
            {"TransitionSpeed",{{"type","number"},{"minimum",0.01},{"maximum",1000}}},
            {"$Comment",text}}}};
        const json playerCompEntry={{"anyOf",json::array({
            classPath,
            json{{"type","object"},{"additionalProperties",false},{"required",{"Class"}},
                {"not",{{"required",{"Client","Server"}},{"properties",{{"Client",{{"const",false}}},{"Server",{{"const",false}}}}}}},
                {"properties",{
                {"Class",classPath},
                {"Client",{{"type","boolean"},{"default",true}}},
                {"Server",{{"type","boolean"},{"default",true}}},
                {"$Comment",text}}}}
        })}};
        const json unlockerSpec={{"anyOf",json::array({
            objectPath,
            json{{"type","object"},{"additionalProperties",false},{"properties",{
                {"Name",{{"type","string"},{"minLength",1},{"maxLength",96}}},
                {"Description",{{"type","string"},{"maxLength",1024}}},
                {"Icon",objectPath},
                {"StaticMesh",objectPath},
                {"Template",objectPath},
                {"PersistenceID",identity},
                {"InternalName",identity},
                {"MaxStackSize",{{"type","integer"},{"minimum",1},{"maximum",9999},{"default",99}}},
                {"$Comment",text}}}}
        })}};
        const json skillUnlockSpec={{"type","object"},{"additionalProperties",false},{"required",{"Skill","Level"}},{"properties",{
            {"Skill",objectPath},
            {"Level",{{"type","integer"},{"minimum",1},{"maximum",200}}},
            {"$Comment",text}}}};
        const json materialSlot={{"anyOf",json::array({objectPath,json{{"type","string"},{"maxLength",0}},json{{"type","null"}}})}};
        json mountFields={
            {"Name",{{"type","string"},{"minLength",1},{"maxLength",96}}},
            {"Description",{{"type","string"},{"maxLength",1024}}},
            {"Icon",objectPath},
            {"MountType",gameplayTag},
            {"CategoryHeader",{{"type","string"},{"minLength",1},{"maxLength",96}}},
            {"LockedIcon",objectPath},
            {"MountedTag",gameplayTag},
            {"MountedTags",{{"type","array"},{"maxItems",16},{"items",gameplayTag}}},
            {"CarryWeight",{{"type","number"},{"minimum",-10000},{"maximum",100000}}},
            {"SkeletalMesh",objectPath},
            {"AnimBP",classPath},
            {"MaterialOverrides",{{"type","array"},{"maxItems",32},{"items",materialSlot}}},
            {"AttachSocketName",identity},
            {"AttachImmediately",{{"type","boolean"}}},
            {"MountedBlendSpace",objectPath},
            {"MountingSequence",objectPath},
            {"MountingMontage",objectPath},
            {"UnmountingSequence",objectPath},
            {"DismountMontage",objectPath},
            {"IdleCameraProfile",objectPath},
            {"WalkingCameraProfile",objectPath},
            {"SprintingCameraProfile",objectPath},
            {"Camera",cameraSpec},
            {"FXData",{{"anyOf",json::array({json{{"type","string"},{"enum",{"Silent","None","silent","none"}}},objectPath})}}},
            {"AudioMountTag",gameplayTag},
            {"UseCustomCollision",{{"type","boolean"}}},
            {"CapsuleRadius",{{"type","number"},{"minimum",1},{"maximum",5000}}},
            {"CapsuleHalfHeight",{{"type","number"},{"minimum",1},{"maximum",5000}}},
            {"JumpZVelocity",{{"type","number"},{"minimum",0},{"maximum",50000}}},
            {"GroundFriction",{{"type","number"},{"minimum",0},{"maximum",1000}}},
            {"RotationRate",{{"anyOf",json::array({json{{"type","number"},{"minimum",0},{"maximum",36000}},vec3RotRate})}}},
            {"GravityScale",{{"type","number"},{"minimum",0},{"maximum",100}}},
            {"MaxAccelerationScale",{{"type","number"},{"minimum",0},{"maximum",100}}},
            {"AirControlScale",{{"type","number"},{"minimum",0},{"maximum",100}}},
            {"BrakingDecelerationScale",{{"type","number"},{"minimum",0},{"maximum",100}}},
            {"CanWalkOnWater",{{"type","boolean"}}},
            {"WalkingToFallingMaintainsZ",{{"type","boolean"}}},
            {"ScorchExposureScale",{{"type","number"},{"minimum",0},{"maximum",100}}},
            {"AppliedEffects",{{"type","array"},{"maxItems",16},{"items",classPath}}},
            {"Properties",{{"type","object"},{"maxProperties",64},{"additionalProperties",true}}},
            {"UnlockerItem",unlockerSpec},
            {"UnlockByDefault",{{"type","boolean"},{"default",false}}},
            {"UnlockOnQuest",{{"type","string"},{"minLength",1},{"maxLength",257},{"pattern","^[!-~]{1,257}$"}}},
            {"UnlockOnSkill",skillUnlockSpec},
            {"RuntimeComponents",{{"type","array"},{"minItems",1},{"maxItems",32},{"items",playerCompEntry}}},
            {"$Comment",text}
        };
        json newMountFields=mountFields;
        newMountFields["Template"]=mountTemplate;
        const json newMount={{"type","object"},{"additionalProperties",false},{"required",{"Name"}},{"properties",newMountFields}};
        const json cookedMount={{"type","object"},{"additionalProperties",false},{"properties",mountFields}};
        const json categoryEntry={{"type","object"},{"additionalProperties",false},{"required",{"HeaderText"}},{"properties",{
            {"HeaderText",{{"type","string"},{"minLength",1},{"maxLength",96}}},
            {"DefaultMount",{{"anyOf",json::array({objectPath,json{{"type","string"},{"pattern","^[A-Za-z0-9_]{1,48}$"}}})}}},
            {"LockedIcon",objectPath},
            {"$Comment",text}}}};
        const json customTagItem={{"anyOf",json::array({
            gameplayTag,
            json{{"type","object"},{"additionalProperties",false},{"required",{"Tag"}},{"properties",{
                {"Tag",gameplayTag},{"DevComment",{{"type","string"},{"maxLength",160}}},{"$Comment",text}}}}
        })}};
        result["mounts"]={{"type","object"},{"additionalProperties",false},
            {"anyOf",json::array({json{{"required",{"NewMounts"}}},json{{"required",{"Mounts"}}},json{{"required",{"Categories"}}},json{{"required",{"PlayerComponents"}}},json{{"required",{"GameplayTags"}}}})},
            {"properties",{
                {"$schema",text},
                {"NewMounts",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",{{"pattern","^[A-Za-z0-9_]{1,48}$"}}},{"additionalProperties",newMount},
                    {"description","Mounts created from JSON alone, cloned at /Game/RuneSchema/<Mod>/Mounts/DA_Mount_<Id> and registered into UAssetManager as MountDataAsset:DA_Mount_<Id>."}}},
                {"Mounts",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",objectPath},{"additionalProperties",cookedMount},
                    {"description","Cooked native custom MountDataAsset entries (or overrides on existing mounts), registered into UAssetManager without requiring GameFeatureData or AssetRegistry.bin."}}},
                {"Categories",{{"type","object"},{"minProperties",1},{"maxProperties",64},{"propertyNames",gameplayTag},{"additionalProperties",categoryEntry},
                    {"description","Custom Spellbook Mounts tab categories injected non-destructively into WBP_SpellBookScreen_C.MountListsData."}}},
                {"PlayerComponents",{{"type","array"},{"minItems",1},{"maxItems",32},{"items",playerCompEntry},
                    {"description","Runtime ActorComponent classes attached transiently to ADominionPlayerCharacter in gameplay worlds (replaces GameFeatureAction_AddComponents)."}}},
                {"GameplayTags",{{"anyOf",json::array({
                    json{{"type","array"},{"items",customTagItem}},
                    json{{"type","object"},{"propertyNames",{{"anyOf",json::array({gameplayTag,json{{"const","$Comment"}}})}}},{"additionalProperties",text}}
                })},{"description","Additional custom GameplayTags staged at startup alongside automatically harvested MountType, MountedTag, MountedTags, AudioMountTag, and Categories tags."}}},
                {"$Comment",text}}},
            {"description","Mounts document: JSON-created MountDataAsset variants (NewMounts), cooked custom MountDataAsset registrations (Mounts), Spellbook mount categories (Categories), and player runtime components (PlayerComponents). Read at startup; restart to apply."}};
    }
    {
        const json coord={{"type","number"},{"minimum",-10000000},{"maximum",10000000}};
        const json xy={{"type","array"},{"minItems",2},{"maxItems",2},{"items",coord}};
        const json xyz={{"type","array"},{"minItems",3},{"maxItems",3},{"items",coord}};
        const json objPath={{"type","string"},{"minLength",2},{"maxLength",512},{"pattern",R"(^/(?!.*\.\.)[^\x00-\x20\x7f\\]+$)"}};
        const json regionMarker={{"type","object"},{"required",{"Id","Location"}},{"additionalProperties",false},
            {"patternProperties",{{"^\\$",{}}}},
            {"properties",{
                {"Id",{{"type","string"},{"pattern","^[A-Za-z0-9_.-]{1,64}$"}}},
                {"Label",{{"type","string"},{"minLength",1},{"maxLength",96}}},
                {"Kind",{{"type","string"},{"maxLength",32}}},
                {"World",{{"type","string"},{"minLength",2},{"maxLength",256},{"pattern","^/"}}},
                {"Location",{{"type","array"},{"minItems",2},{"maxItems",3},{"items",coord}}}
            }}};
        const json regionBridgeConfig={{"type","object"},{"additionalProperties",false},
            {"patternProperties",{{"^\\$",{}}}},
            {"description","Optional per-region RuneSchema.RegionBridge far-region tuning overrides."},
            {"properties",{
                {"NavMesh",{{"type","object"},{"additionalProperties",false},{"patternProperties",{{"^\\$",{}}}},
                    {"properties",{
                        {"Enabled",{{"type","boolean"},{"default",true}}},
                        {"BoundsMode",{{"type","string"},{"enum",{"playerFollowing","regionBounds"}},{"default","playerFollowing"}}},
                        {"GenRadiusCm",{{"type","number"},{"minimum",1000},{"maximum",100000},{"default",9500}}},
                        {"RemRadiusCm",{{"type","number"},{"minimum",1000},{"maximum",150000},{"default",12500}}},
                        {"HysteresisM",{{"type","number"},{"minimum",5},{"maximum",500},{"default",45}}}
                    }}}},
                {"Weather",{{"type","object"},{"additionalProperties",false},{"patternProperties",{{"^\\$",{}}}},
                    {"properties",{
                        {"Enabled",{{"type","boolean"},{"default",true}}},
                        {"Profile",{{"type","string"},{"enum",{"dynamic","clear","overcast","rain","storm","snow"}}}},
                        {"FallbackWeatherTag",{{"type","string"},{"pattern","^[A-Za-z0-9_-]+(?:\\.[A-Za-z0-9_-]+)*$"},{"maxLength",128}}}
                    }}}},
                {"UtilityMagic",{{"type","object"},{"additionalProperties",false},{"patternProperties",{{"^\\$",{}}}},
                    {"properties",{{"Enabled",{{"type","boolean"},{"default",true}}}}}}},
                {"GroundSafety",{{"type","object"},{"additionalProperties",false},{"patternProperties",{{"^\\$",{}}}},
                    {"properties",{
                        {"Enabled",{{"type","boolean"},{"default",true}}},
                        {"TraceUpCm",{{"type","number"},{"minimum",50},{"maximum",50000},{"default",500}}},
                        {"TraceDownCm",{{"type","number"},{"minimum",100},{"maximum",100000},{"default",1500}}}
                    }}}},
                {"EventOverlap",{{"type","object"},{"additionalProperties",false},{"patternProperties",{{"^\\$",{}}}},
                    {"properties",{{"Enabled",{{"type","boolean"},{"default",true}}}}}}},
                {"AllowBuilding",{{"type","boolean"},{"default",true}}}
            }}};
        const json mapLayer={{"type","object"},{"required",{"Texture"}},{"additionalProperties",false},
            {"patternProperties",{{"^\\$",{}}}},
            {"description","Stackable, transparent, coordinate-aligned native map layer owned by this mod. Keeps the stock map texture and projection intact."},
            {"properties",{
                {"Texture",{{"type","string"},{"maxLength",256},{"pattern","^/Game/Mods/[A-Za-z0-9_/]+\\.[A-Za-z0-9_]+$"}}},
                {"Min",xy},{"Max",xy},
                {"Order",{{"type","integer"},{"minimum",-1000},{"maximum",1000},{"default",0},{"description","Deterministic overlap order among custom map layers (higher draws on top; ties break by Owner/Id)."}}}
            }},
            {"dependentRequired",{{"Min",{"Max"}},{"Max",{"Min"}}}}};
        const json regionEntry={{"type","object"},{"required",{"Min","Max"}},{"additionalProperties",false},
            {"patternProperties",{{"^\\$",{}}}},
            {"not",{{"anyOf",json::array({
                json{{"required",{"MapLayer","$MainlandAttachment"}},{"properties",{{"$MainlandAttachment",{{"anyOf",json::array({json{{"required",{"Atlas"}}},json{{"required",{"Layer"}}}})}}}}}},
                json{{"required",{"$MainlandAttachment"}},{"properties",{{"$MainlandAttachment",{{"required",{"Atlas","Layer"}}}}}}}
            })}}},
            {"properties",{
                {"Id",{{"type","string"},{"pattern","^[A-Za-z0-9_.-]{1,64}$"}}},
                {"Title",{{"type","string"},{"minLength",1},{"maxLength",64},{"description","Display name shown in Helpy map tabs and region lookups."}}},
                {"Group",{{"type","string"},{"maxLength",64},{"description","Optional parent region group name."}}},
                {"RegionTag",{{"type","string"},{"pattern","^[A-Za-z0-9_-]+(?:\\.[A-Za-z0-9_-]+)*$"},{"maxLength",128},{"description","Optional GameplayTag identifier such as Location.Region.SkyIsle."}}},
                {"WeatherTag",{{"type","string"},{"pattern","^[A-Za-z0-9_-]+(?:\\.[A-Za-z0-9_-]+)*$"},{"maxLength",128},{"description","Optional vanilla GameplayTag (for example Location.Region.Brynmoor.Swamp) selecting which RegionalWeather entry to enroll this region's RegionTag into."}}},
                {"WeatherType",{{"type","string"},{"pattern","^[A-Za-z0-9_.-]{1,64}$"},{"description","Optional EWeatherType preset name (for example Rain_Heavy, Rain_Storm, Sunny, Fog, Cloudy, Sandstorm) selecting which RegionalWeather entry to enroll into."}}},
                {"Description",{{"type","string"},{"maxLength",512}}},
                {"World",{{"type","string"},{"minLength",2},{"maxLength",256},{"pattern","^/"},{"default","/Game/Maps/World/L_World.L_World"}}},
                {"Min",xy},{"Max",xy},
                {"MinZ",coord},{"MaxZ",coord},
                {"Overview",{{"type","boolean"},{"default",true}}},
                {"Image",{{"type","string"},{"maxLength",260},{"pattern","(?i)\\.png$"},{"description","Optional .png path relative to the UE4SS Mods folder for Helpy map tiles."}}},
                {"MapTexture",{{"type","string"},{"minLength",2},{"maxLength",512},{"pattern",R"(^/(?!.*\.\.)[^\x00-\x20\x7f\\]+$)"},{"description","Optional cooked UTexture2D object path for in-game map UI."}}},
                {"MapLayer",mapLayer},
                {"LandingLocation",xyz},
                {"TeleportTargetName",{{"type","string"},{"maxLength",128}}},
                {"QuestRegion",{{"type","string"},{"pattern","^[A-Za-z0-9_.-]{1,64}$"},{"description","Optional EQuestRegion name used when quests reference this region."}}},
                {"JournalMapRegion",objPath},
                {"JournalRegionId",{{"type","integer"},{"minimum",0}}},
                {"RegionId",{{"type","integer"},{"minimum",0},{"maximum",255},{"description","Requested discovery bit (1..63). Omit for automatic allocation. Native regions take priority. The bridge skips invalid or exhausted requests."}}},
                {"PowerLevel",{{"type","integer"},{"minimum",0},{"maximum",999},{"default",1},{"description","Optional native MapRegion.PowerLevel value."}}},
                {"SpawnNativeRegion",{{"type","boolean"},{"default",true},{"description","When true (default), spawns a transient /Script/Dominion.MapRegion spline actor in the matching world so entering it triggers the native region-name banner and MapRegionTag."}}},
                {"ShowBanner",{{"type","boolean"},{"default",true},{"description","When true (default), entering this region displays the native region-name banner."}}},
                {"BannerOnEveryEntry",{{"type","boolean"},{"default",false},{"description","When true, resets the banner cooldown after the player leaves so re-entering shows the vanilla region-name revisit toast without re-triggering 'New Region Discovered' once unlocked."}}},
                {"BannerCooldownSeconds",{{"type","number"},{"minimum",0},{"maximum",86400},{"default",0},{"description","Minimum seconds after leaving a BannerOnEveryEntry region before re-arming its native region-name banner."}}},
                {"EnableFarSystems",{{"type","boolean"},{"default",true},{"description","When true (default), enrolls custom regions into universal far-region native systems (dynamic AI NavMesh, Weather tables, Utility Magic placement, global building cell, and sublevel load ground-safety)."}}},
                {"RegionBridge",regionBridgeConfig},
                {"$MainlandAttachment",{{"type","object"},{"required",{"Level","Origin"}},{"additionalProperties",false},
                    {"description","Stream an owned cooked level into Ashenfall at a world-space origin in Unreal centimetres."},
                    {"properties",{
                        {"Level",{{"type","string"},{"maxLength",256},{"pattern","^/Game/Mods/[A-Za-z0-9_/]+$"}}},
                        {"Origin",xyz},
                        {"Atlas",{{"type","object"},{"required",{"Texture","Min","Max"}},{"additionalProperties",false},
                            {"description","Legacy single-mod full-atlas replacement for T_WorldMap_Landmass. Prefer MapLayer or Layer for stackable transparent landmass layers."},
                            {"properties",{{"Texture",objPath},{"Min",xy},{"Max",xy}}}}},
                        {"Layer",mapLayer}
                    }}}},
                {"Polygon",{{"type","array"},{"minItems",3},{"maxItems",256},{"items",{{"type","array"},{"minItems",2},{"maxItems",3},{"items",coord}}},{"description","Optional closed boundary spline vertices [X, Y] for the native MapRegion actor. Defaults to the 4 corners of Min/Max."}}},
                {"Markers",{{"type","array"},{"maxItems",1024},{"items",regionMarker}}}
            }}};
        result["regions"]={{"type","object"},{"additionalProperties",false},
            {"patternProperties",{{"^\\$",{}},{"^[A-Za-z0-9_.-]{1,64}$",regionEntry}}},
            {"description","Declarative custom world regions, map bounds, optional map images/textures, default teleport landing points, markers and cross-loader region references. Supports live reload."}};
    }
    {
        // Extended native DataAsset and additive loot loaders (16 domains).
        const json idKeyPattern={{"pattern","^[A-Za-z0-9_]{1,48}$"}};
        const json objPathPattern={{"type","string"},{"minLength",4},{"maxLength",1024},{"pattern",R"(^/(?!.*\.\.)[^\x00-\x20\x7f\\:]+/[^\x00-\x20\x7f\\:/]+\.[^\x00-\x20\x7f\\:/]+$)"}};
        const json tagPattern={{"type","string"},{"minLength",1},{"maxLength",160},{"pattern","^[A-Za-z0-9_-]+(?:\\.[A-Za-z0-9_-]+)*$"}};
        const json propsMap={{"type","object"},{"maxProperties",64},{"additionalProperties",true}};
        const auto idMap=[&](const json& item){return json{{"type","object"},{"minProperties",1},{"maxProperties",128},{"propertyNames",idKeyPattern},{"additionalProperties",item}};};
        const auto pathMap=[&](const json& item){return json{{"type","object"},{"minProperties",1},{"maxProperties",128},{"propertyNames",objPathPattern},{"additionalProperties",item}};};
        const auto domainDoc=[&](const std::vector<std::string>& sections,const json& props,const char* desc){
            json any=json::array();
            for(const auto& s:sections) any.push_back(json{{"required",{s}}});
            json fullProps=props;
            fullProps["$schema"]=text;
            fullProps["$Comment"]=text;
            return json{{"type","object"},{"additionalProperties",false},{"anyOf",std::move(any)},{"properties",std::move(fullProps)},{"description",desc}};
        };
        const json genericNew={{"type","object"},{"additionalProperties",true},{"properties",{{"Template",objPathPattern},{"PersistenceID",text},{"InternalName",text},{"Properties",propsMap}}}};
        const json genericPatch={{"type","object"},{"minProperties",1},{"additionalProperties",true},{"properties",{{"Properties",propsMap}}}};

        result["farming"]=domainDoc({"NewPlants","Plants","NewStages","Stages","NewCompost","Compost","NewWater","Water","Seeds","CompostCharges"},{
            {"NewPlants",idMap(genericNew)},{"Plants",pathMap(genericPatch)},
            {"NewStages",idMap(genericNew)},{"Stages",pathMap(genericPatch)},
            {"NewCompost",idMap(genericNew)},{"Compost",pathMap(genericPatch)},
            {"NewWater",idMap(genericNew)},{"Water",pathMap(genericPatch)},
            {"Seeds",pathMap({{"anyOf",{objPathPattern,json{{"type","object"},{"required",{"FarmPlantData"}},{"properties",{{"FarmPlantData",objPathPattern}}}}}}})},
            {"CompostCharges",pathMap({{"anyOf",{json{{"type","integer"},{"minimum",0},{"maximum",100}},json{{"type","object"},{"required",{"CompostLevel"}},{"properties",{{"CompostLevel",{{"type","integer"},{"minimum",0},{"maximum",100}}}}}}}}})}
        },"Farming crops (FarmPlantDataAsset), growth stages, compost, water, seeds, and compost charges.");

        result["trees"]=domainDoc({"NewTrees","Trees","NewTreeGrowth","TreeGrowth","TreeSeeds"},{
            {"NewTrees",idMap(genericNew)},{"Trees",pathMap(genericPatch)},
            {"NewTreeGrowth",idMap(genericNew)},{"TreeGrowth",pathMap(genericPatch)},
            {"TreeSeeds",pathMap({{"type","object"},{"minProperties",1},{"properties",{{"TreeGrowStagesData",objPathPattern},{"ValidPlantingRegions",{{"type","array"},{"items",tagPattern}}}}}})}
        },"Trees (TreeData), sapling growth stages (TreeGrowStagesDataAsset), and HeldTreeSeedData bindings.");

        const json lootEntry={{"type","object"},{"required",{"Table","Row"}},{"properties",{{"Table",objPathPattern},{"Row",text}}},{"additionalProperties",true}};
        result["loot"]=domainDoc({"LootTables","EnemyLoot","ItemSets","ItemSetRolls"},{
            {"LootTables",{{"type","array"},{"minItems",1},{"maxItems",128},{"items",lootEntry}}},
            {"EnemyLoot",{{"type","array"},{"minItems",1},{"maxItems",128},{"items",lootEntry}}},
            {"ItemSets",{{"type","array"},{"minItems",1},{"maxItems",128},{"items",lootEntry}}},
            {"ItemSetRolls",{{"type","array"},{"minItems",1},{"maxItems",128},{"items",lootEntry}}}
        },"Conflict-free additive merges for native LootDropTableRow, LootDropEnemyTableRow, LootItemSet, and LootItemSetRoll DataTables.");

        result["containers"]=domainDoc({"NewContainers","Containers"},{
            {"NewContainers",idMap(genericNew)},{"Containers",pathMap(genericPatch)}
        },"Bulk liquid/fill container definitions (ContainerContentDataAsset).");

        result["perks"]=domainDoc({"NewPerks","Perks"},{
            {"NewPerks",idMap({{"type","object"},{"required",{"Name","Skill","Level"}},{"additionalProperties",true},{"properties",{{"Name",text},{"Skill",objPathPattern},{"Level",{{"type","integer"},{"minimum",1},{"maximum",200}}},{"Properties",propsMap}}}})},
            {"Perks",pathMap(genericPatch)}
        },"Standalone SkillPerkData entries for any vanilla or mod skill across all 9 SkillPerkModule types.");

        result["weaponeffects"]=domainDoc({"NewEffects","Effects"},{
            {"NewEffects",idMap({{"type","object"},{"required",{"Name"}},{"additionalProperties",true},{"properties",{{"Name",text},{"EffectCategory",{{"enum",{"Magical","Physical","EHeldEquipmentEffectCategory::Magical","EHeldEquipmentEffectCategory::Physical"}}}},{"Properties",propsMap}}}})},
            {"Effects",pathMap(genericPatch)}
        },"HeldEquipmentEffectData weapon oils, imbues, enchants, and on-hit/crit/equip gameplay effects.");

        result["abilities"]=domainDoc({"NewAbilities","Abilities"},{
            {"NewAbilities",idMap({{"type","object"},{"required",{"Template"}},{"additionalProperties",true},{"properties",{{"Template",objPathPattern},{"AbilityTag",tagPattern},{"Properties",propsMap}}}})},
            {"Abilities",pathMap(genericPatch)}
        },"ModularAbilityData combat spells, weapon specials, and AbilityModule_Static subobject patches.");

        result["followers"]=domainDoc({"NewFollowers","Followers"},{
            {"NewFollowers",idMap(genericNew)},{"Followers",pathMap(genericPatch)}
        },"FollowerDataAsset pets, summons, and familiars.");

        result["ai"]=domainDoc({"NewAI","AI"},{
            {"NewAI",idMap({{"type","object"},{"required",{"Template"}},{"additionalProperties",true},{"properties",{{"Template",objPathPattern},{"AIName",text},{"Archetype",{{"enum",{"Aggressive","Defensive","Passive","Bird","NeutralUntilAttacked"}}}},{"CombatStyle",{{"enum",{"Melee","Ranged"}}}},{"Properties",propsMap}}}})},
            {"AI",pathMap(genericPatch)}
        },"AIDataAsset enemy and boss archetypes, combat styles, tags, and scaling.");

        result["weather"]=domainDoc({"NewProfiles","Profiles","RegionalWeather"},{
            {"NewProfiles",idMap(genericNew)},{"Profiles",pathMap(genericPatch)},{"RegionalWeather",pathMap(genericPatch)}
        },"DynamicWeatherProfile simulation entries and regional DynamicRegionalWeather/StaticRegionalWeather assets.");

        result["notifications"]=domainDoc({"NewFTUE","FTUE","NewFixedText","FixedText"},{
            {"NewFTUE",idMap(genericNew)},{"FTUE",pathMap(genericPatch)},
            {"NewFixedText",idMap({{"type","object"},{"required",{"TagToText"}},{"additionalProperties",true},{"properties",{{"TagToText",{{"type","object"},{"minProperties",1},{"additionalProperties",text}}}}}})},
            {"FixedText",pathMap(genericPatch)}
        },"FTUENotificationData tutorial popups/videos and FixedTextNotificationData tag-keyed HUD text.");

        result["hooks"]=domainDoc({"NewPlayerHooks","PlayerHooks","NewWorldHooks","WorldHooks"},{
            {"NewPlayerHooks",idMap(genericNew)},{"PlayerHooks",pathMap(genericPatch)},
            {"NewWorldHooks",idMap(genericNew)},{"WorldHooks",pathMap(genericPatch)}
        },"PlayerHook (and subclasses) and WorldHook progression triggers.");

        result["difficulty"]=domainDoc({"NewSettings","Settings"},{
            {"NewSettings",idMap({{"type","object"},{"required",{"SettingName","SettingTag"}},{"additionalProperties",true},{"properties",{{"SettingName",text},{"SettingTag",tagPattern},{"Properties",propsMap}}}})},
            {"Settings",pathMap(genericPatch)}
        },"DifficultySettingData world settings sliders, toggles, and Normal/Hard/Creative/Custom defaults.");

        result["emotes"]=domainDoc({"NewEmotes","Emotes"},{
            {"NewEmotes",idMap({{"type","object"},{"required",{"DisplayName"}},{"additionalProperties",true},{"properties",{{"DisplayName",text},{"Icon",objPathPattern},{"Montage",objPathPattern},{"Properties",propsMap}}}})},
            {"Emotes",pathMap(genericPatch)}
        },"EmoteData player animations, icons, and montages.");

        result["statuseffects"]=domainDoc({"NewStatusEffects","StatusEffects"},{
            {"NewStatusEffects",idMap(genericNew)},{"StatusEffects",pathMap(genericPatch)}
        },"StatusEffectData HUD icons, progress bars, colors, and idle pose animations.");

        result["runecrafting"]=domainDoc({"Runecrafting","Difficulty","Colors"},{
            {"Runecrafting",pathMap(genericPatch)},{"Difficulty",pathMap(genericPatch)},{"Colors",pathMap(genericPatch)}
        },"RunecraftingData, RunecraftingDifficultyData, and RunecraftingColorData altar tuning and bonus maps.");
    }
    for(auto& [name,schema]:result.items()) {
        if(name=="registry") {
            schema["$schema"]="http://json-schema.org/draft-07/schema#";
            schema["title"]="RuneSchema registry manifest";
            schema["x-runeschema-coverage"]="structural";
            continue;
        }
        const auto& capability=Capability(name);
        schema["x-runeschema-starter-capabilities"]={{"patch",capability.StarterPatch},
            {"clone",capability.Clone},{"append",capability.Append},
            {"search",capability.AuthoredSearch?"authored files":"loaded records"}};
        schema["$schema"]="http://json-schema.org/draft-07/schema#";
        schema["title"]="RuneSchema /"+name;
        if(!schema.contains("description"))schema["description"]="Structural authoring hints, not an exhaustive runtime validator. Asset paths, identities, reflected properties and event compatibility must be validated in game.";
        schema["x-runeschema-coverage"]="structural";
    }
    return result;
}
}
