// Map registry: area/marker validation, ownership, limits, travel lookup, /regions document parsing and the Exchange contract.
#include "CookedWorldConfig.h"
#include "Core/ModMapCacheStore.h"
#include "Core/RegionLegacyLuaMigration.h"
#include "RegionDefinitions.h"
#include "Runtime/MapRegistry.h"
#include <iostream>
#include <stdexcept>
#undef assert
#define assert(expression) do { if(!(expression)) throw std::runtime_error("Assertion failed: " #expression); } while(false)
using nlohmann::json;
namespace R=PS::MapRegistry;namespace A=PS::MapAreas;

static bool Rejects(const json& area,const std::string& owner="SkyIsles"){
    try{(void)A::ParseArea(area,owner);return false;}catch(const std::exception&){return true;}
}

int main(){
    try{
        const json isle={{"Id","Isle"},{"Title","Sky Isle"},{"Min",{500000,-200000}},{"Max",{420000,-120000}},{"Image","SkyIsles/map/isle.png"}};
        const auto area=A::ParseArea(isle,"SkyIsles");
        assert(area.Min.X==420000&&area.Max.X==500000&&area.Title=="Sky Isle"&&area.Overview&&area.World==A::DefaultWorld);
        assert(area.Contains({450000,-150000})&&!area.Contains({0,0}));
        const auto projection=area.Project();
        assert(projection.Valid()&&projection.Contains({450000,-150000})&&!projection.Contains({0,0}));

        // Validation: ids, sizes, image paths, owners.
        assert(Rejects({{"Id","bad id"},{"Min",{0,0}},{"Max",{5000,5000}}}));
        assert(Rejects({{"Id","Tiny"},{"Min",{0,0}},{"Max",{10,10}}}));
        assert(Rejects({{"Id","Huge"},{"Min",{0,0}},{"Max",{3000000,5000}}}));
        assert(Rejects({{"Id","Far"},{"Min",{0,0}},{"Max",{15000000,5000}}}));
        assert(Rejects({{"Id","Up"},{"Min",{0,0}},{"Max",{5000,5000}},{"Image","../evil.png"}}));
        assert(Rejects({{"Id","Abs"},{"Min",{0,0}},{"Max",{5000,5000}},{"Image","C:/evil.png"}}));
        assert(Rejects({{"Id","Jpg"},{"Min",{0,0}},{"Max",{5000,5000}},{"Image","Mod/map.jpg"}}));
        assert(Rejects({{"Id","Z"},{"Min",{0,0}},{"Max",{5000,5000}},{"MinZ",10},{"MaxZ",5}}));
        assert(Rejects(isle,"../Other"));
        assert(A::ImagePath("RuneSchema/mods/SkyIsles/map/isle.PNG")&&!A::ImagePath("Mod/./x.png"));

        // Registration, replacement and per-owner keys.
        assert(R::Exchange({{"Op","RegisterArea"},{"Owner","SkyIsles"},{"Body",isle}}).value("Accepted",false));
        const auto again=R::Exchange({{"Op","RegisterArea"},{"Owner","SkyIsles"},{"Body",isle}});
        assert(again.value("Accepted",false)&&again.value("Replaced",false));
        assert(R::Exchange({{"Op","RegisterArea"},{"Owner","Other Mod"},{"Body",isle}}).value("Accepted",false));
        auto snapshot=R::Snapshot();assert(snapshot["Areas"].size()==2);
        const auto round=A::AreaFrom(snapshot["Areas"][0]);assert(!round.Owner.empty()&&round.Id=="Isle");

        // Travel lookup: world-aware.
        assert(R::AreaAt("/Game/Maps/World/L_World",{450000,-150000}).has_value());
        assert(R::AreaAt("/Game/Maps/World/L_World.L_World",{450000,-150000}).has_value());
        assert(!R::AreaAt("/Game/Maps/Other/L_Other.L_Other",{450000,-150000}).has_value());
        assert(!R::AreaAt("/Game/Maps/World/L_World",{0,0}).has_value());

        // Markers: single, batch, invalid, removal.
        assert(R::Exchange({{"Op","RegisterMarker"},{"Owner","SkyIsles"},{"Body",{{"Id","Shrine"},{"Label","Shrine"},{"Location",{450000,-150000,2000}}}}}).value("Accepted",false));
        assert(R::Exchange({{"Op","RegisterMarkers"},{"Owner","SkyIsles"},{"Body",json::array({{{"Id","A"},{"Location",{1,2}}},{{"Id","B"},{"Location",{3,4}}}})}}).value("Accepted",false));
        const auto badMarker=R::Exchange({{"Op","RegisterMarker"},{"Owner","SkyIsles"},{"Body",{{"Id","Bad"},{"Location",{1}}}}});
        assert(!badMarker.value("Accepted",true)&&!badMarker.value("Error",std::string{}).empty());
        snapshot=R::Snapshot();assert(snapshot["Markers"].size()==3);
        assert(R::Exchange({{"Op","RemoveMarker"},{"Owner","SkyIsles"},{"Body","A"}}).value("Removed",false));
        assert(!R::Exchange({{"Op","RemoveMarker"},{"Owner","Other Mod"},{"Body","B"}}).value("Removed",true));

        // Clear removes only the caller's entries; revisions advance.
        const auto before=R::Revision.load();
        assert(R::Exchange({{"Op","Clear"},{"Owner","SkyIsles"}}).value("Removed",0)==3);
        snapshot=R::Snapshot();assert(snapshot["Areas"].size()==1&&snapshot["Markers"].empty()&&R::Revision.load()>before);

        // Limits.
        for(size_t i=snapshot["Areas"].size();i<A::MaxAreas;++i){
            json body=isle;
            body["Id"]="Area"+std::to_string(i);
            assert(R::Exchange({{"Op","RegisterArea"},{"Owner","Bulk"},{"Body",body}}).value("Accepted",false));
        }
        assert(R::Snapshot()["Areas"].size()==A::MaxAreas);
        const auto full=R::Exchange({{"Op","RegisterArea"},{"Owner","Late"},{"Body",isle}});
        assert(!full.value("Accepted",true));
        assert(!R::Exchange({{"Op","Nope"},{"Owner","Late"}}).value("Accepted",true));
        assert(!R::Exchange({{"Op","RegisterArea"},{"Owner",""},{"Body",isle}}).value("Accepted",true));

        // Clear bulk registrations and verify /regions loader document parsing, metadata, FindRegion, and RegionAt.
        R::Clear("Bulk");R::Clear("Other Mod");
        const json regionsDoc={
            {"$schema","https://example.invalid/regions.schema.json"},
            {"SkyIsle",{
                {"Title","Sky Isle"},
                {"Group","Outer Isles"},
                {"RegionTag","Location.Region.SkyIsle"},
                {"WeatherTag","Location.Region.Brynmoor.Swamp"},
                {"WeatherType","Rain_Heavy"},
                {"Description","Floating far-flung islands."},
                {"Min",{520000,-140000}},
                {"Max",{600000,-60000}},
                {"LandingLocation",{560000,-100000,12500}},
                {"Image","SkyIsles/map/sky-isle.png"},
                {"MapTexture","/SkyIsles/UI/T_SkyIsle.T_SkyIsle"},
                {"QuestRegion","Brynmoor"},
                {"JournalMapRegion","/SkyIsles/Map/DA_SkyIsle.DA_SkyIsle"},
                {"JournalRegionId",42},
                {"RegionId",30},
                {"PowerLevel",5},
                {"ShowBanner",true},
                {"BannerOnEveryEntry",true},
                {"BannerCooldownSeconds",5},
                {"EnableFarSystems",true},
                {"Polygon",json::array({json::array({520000,-140000}),json::array({600000,-140000}),json::array({600000,-60000}),json::array({520000,-60000})})},
                {"Markers",json::array({{{"Id","Pad"},{"Label","Sky Pad"},{"Kind","Lodestone"},{"Location",{560000,-100000,12500}}}})}
            }}
        };
        const auto parsed=PS::RegionDefinitions::ParseDocument(regionsDoc,"SkyIsles");
        assert(parsed.Areas.size()==1&&parsed.Markers.size()==1);
        assert(parsed.Areas[0].Title=="Sky Isle"&&parsed.Areas[0].RegionTag=="Location.Region.SkyIsle");
        assert(parsed.Areas[0].WeatherTag=="Location.Region.Brynmoor.Swamp"&&parsed.Areas[0].WeatherType=="Rain_Heavy");
        assert(parsed.Areas[0].LandingLocation.has_value()&&(*parsed.Areas[0].LandingLocation)[2]==12500);
        assert(parsed.Areas[0].JournalRegionId==42&&parsed.Areas[0].QuestRegion=="Brynmoor");
        assert(parsed.Areas[0].RegionId==30&&parsed.Areas[0].PowerLevel==5&&parsed.Areas[0].SpawnNativeRegion&&parsed.Areas[0].ShowBanner&&parsed.Areas[0].EnableFarSystems&&parsed.Areas[0].BannerOnEveryEntry&&parsed.Areas[0].BannerCooldownSeconds==5.0&&parsed.Areas[0].Polygon.size()==4);
        R::RegisterParsedArea(parsed.Areas[0]);
        R::RegisterParsedMarkers(parsed.Markers,"SkyIsles");
        // FindRegion by Owner/Id, Tag, bare Id, and Title (case-insensitive) + Exchange FindRegion / RegionAt.
        assert(R::FindRegion("SkyIsles/SkyIsle").has_value());
        assert(R::FindRegion("location.region.skyisle")->Id=="SkyIsle");
        assert(R::FindRegion("skyisle")->Group=="Outer Isles");
        assert(R::FindRegion("sky isle")->MapTexture=="/SkyIsles/UI/T_SkyIsle.T_SkyIsle");
        const auto findReply=R::Exchange({{"Op","FindRegion"},{"Body",{{"Query","Sky Isle"}}}});
        assert(findReply.value("Accepted",false)&&findReply.value("Found",false)&&findReply["Area"]["JournalRegionId"]==42);
        const auto atReply=R::Exchange({{"Op","RegionAt"},{"Body",{{"X",560000},{"Y",-100000}}}});
        assert(atReply.value("Accepted",false)&&atReply.value("Found",false)&&atReply["Area"]["Id"]=="SkyIsle");
        // Reject unknown fields and out-of-bounds LandingLocation in /regions documents.
        bool badFieldRejected=false;
        try{(void)PS::RegionDefinitions::ParseDocument({{"Bad",{{"Min",{0,0}},{"Max",{5000,5000}},{"LandingLoction",{1,2,3}}}}},"SkyIsles");}catch(const std::exception&){badFieldRejected=true;}
        assert(badFieldRejected);
        bool badLandingRejected=false;
        try{(void)PS::RegionDefinitions::ParseDocument({{"Bad",{{"Min",{0,0}},{"Max",{5000,5000}},{"LandingLocation",{99999,0,0}}}}},"SkyIsles");}catch(const std::exception&){badLandingRejected=true;}
        assert(badLandingRejected);
        auto mainland=isle;
        mainland["$MainlandAttachment"]={{"Level","/Game/Mods/SkyIsles/Environment/L_Extension"},{"Origin",{397071,94768,-250}}};
        auto mainlandArea=PS::RegionDefinitions::ParseDocument({{"Isle",mainland}},"SkyIsles").Areas.at(0);
        const auto restored=A::AreaFrom(A::ToJson(mainlandArea));
        assert(restored.Mainland && restored.Mainland->Level=="/Game/Mods/SkyIsles/Environment/L_Extension");
        assert(restored.Mainland->Origin[0]==397071 && restored.Mainland->Origin[2]==-250);
        assert(Rejects(mainland,"OtherMod"));
        auto invalidAttachment=mainland;
        invalidAttachment["World"]="/Game/Maps/Other.L_Other";
        assert(Rejects(invalidAttachment));
        invalidAttachment=mainland;
        invalidAttachment["$MainlandAttachment"]["Origin"]={397071,94768,10000001};
        assert(Rejects(invalidAttachment));
        invalidAttachment=mainland;
        invalidAttachment["$MainlandAttachment"]["Level"]="/Game/Mods/SkyIsles/../L_World";
        assert(Rejects(invalidAttachment));
        auto withAtlas=mainland;
        withAtlas["$MainlandAttachment"]["Atlas"]={{"Texture","/Game/Mods/SkyIsles/Map/T_Atlas.T_Atlas"},
            {"Min",{-12000,-118550}},{"Max",{500000,301450}}};
        assert(A::AreaFrom(A::ToJson(A::ParseArea(withAtlas,"SkyIsles"))).Mainland->Atlas->Max.X==500000);
        withAtlas["$MainlandAttachment"]["Atlas"]["Texture"]="/Game/Art/UI/Map/T_WorldMap_Landmass.T_WorldMap_Landmass";
        assert(Rejects(withAtlas));

        // Landmass MapLayer and $MainlandAttachment.Layer validation, mutual exclusion, and CollectMapLayers ordering.
        auto withLayer=mainland;
        withLayer["$MainlandAttachment"]["Layer"]={
            {"Texture","/Game/Mods/SkyIsles/Map/T_CoalridgeLayer.T_CoalridgeLayer"},
            {"Min",{410000,-210000}},
            {"Max",{510000,-110000}},
            {"Order",15}
        };
        const auto parsedLayerArea=A::AreaFrom(A::ToJson(A::ParseArea(withLayer,"SkyIsles")));
        assert(parsedLayerArea.Mainland&&parsedLayerArea.Mainland->Layer.has_value());
        assert(parsedLayerArea.Mainland->Layer->Texture=="/Game/Mods/SkyIsles/Map/T_CoalridgeLayer.T_CoalridgeLayer");
        assert(parsedLayerArea.Mainland->Layer->Min.X==410000&&parsedLayerArea.Mainland->Layer->Max.Y==-110000&&parsedLayerArea.Mainland->Layer->Order==15);
        assert(parsedLayerArea.ActiveLayer()!=nullptr&&parsedLayerArea.ActiveLayer()->Order==15);

        // Standalone MapLayer without $MainlandAttachment defaults bounds to the region Min/Max when omitted.
        json standaloneLayer={
            {"Id","WestPatch"},
            {"Title","West Patch"},
            {"Min",{100000,100000}},
            {"Max",{180000,140000}},
            {"MapLayer",{{"Texture","/Game/Mods/SkyIsles/Map/T_WestPatch.T_WestPatch"},{"Order",-5}}}
        };
        const auto parsedStandalone=A::AreaFrom(A::ToJson(PS::RegionDefinitions::ParseDocument({{"WestPatch",standaloneLayer}},"SkyIsles").Areas.at(0)));
        assert(parsedStandalone.Layer.has_value()&&parsedStandalone.Layer->Min.X==100000&&parsedStandalone.Layer->Max.Y==140000&&parsedStandalone.Layer->Order==-5);

        // Reject mutual exclusion ($MainlandAttachment with both Atlas and Layer, or MapLayer + Layer), stock texture overwrite, unowned texture, and non-mainland $MainlandAttachment.Layer.
        auto bothAtlasAndLayer=withLayer;
        bothAtlasAndLayer["$MainlandAttachment"]["Atlas"]={{"Texture","/Game/Mods/SkyIsles/Map/T_Atlas.T_Atlas"},{"Min",{-12000,-118550}},{"Max",{500000,301450}}};
        assert(Rejects(bothAtlasAndLayer,"SkyIsles"));
        auto bothTopAndAttachment=withLayer;
        bothTopAndAttachment["MapLayer"]={{"Texture","/Game/Mods/SkyIsles/Map/T_WestPatch.T_WestPatch"}};
        assert(Rejects(bothTopAndAttachment,"SkyIsles"));
        auto stockLayer=standaloneLayer;
        stockLayer["MapLayer"]["Texture"]="/Game/Art/UI/Map/T_WorldMap_Landmass.T_WorldMap_Landmass";
        assert(Rejects(stockLayer,"SkyIsles"));
        auto unownedLayer=standaloneLayer;
        unownedLayer["MapLayer"]["Texture"]="/Game/Mods/OtherMod/Map/T_WestPatch.T_WestPatch";
        assert(Rejects(unownedLayer,"SkyIsles"));
        auto wrongWorldAttachmentLayer=withLayer;
        wrongWorldAttachmentLayer["World"]="/Game/Maps/Other/L_Other";
        assert(Rejects(wrongWorldAttachmentLayer,"SkyIsles"));
        auto otherWorldLayer=standaloneLayer;
        otherWorldLayer["Id"]="OtherWorldPatch";
        otherWorldLayer["World"]="/Game/Maps/Other/L_Other";
        const auto parsedOtherWorld=A::AreaFrom(A::ToJson(A::ParseArea(otherWorldLayer,"SkyIsles")));

        // ValidateLayerTextureDimensions checks pixel limits and aspect ratio alignment; CollectMapLayers filters by World, sorts by (Order, Key) and skips duplicates.
        std::string dimReason;
        assert(A::ValidateLayerTextureDimensions(2048,1024,{100000,100000},{180000,140000},&dimReason));
        assert(!A::ValidateLayerTextureDimensions(1024,1024,{100000,100000},{180000,140000},&dimReason)&&!dimReason.empty());
        assert(!A::ValidateLayerTextureDimensions(16384,16384,{100000,100000},{180000,180000},&dimReason));
        std::vector<std::string> layerWarnings;
        const auto collectedLayers=A::CollectMapLayers({parsedLayerArea,parsedStandalone,parsedOtherWorld,parsedLayerArea},A::DefaultWorld,&layerWarnings);
        assert(collectedLayers.size()==2&&layerWarnings.size()==1);
        assert(collectedLayers[0].Key=="SkyIsles/WestPatch"&&collectedLayers[1].Key=="SkyIsles/Isle");
        assert(A::CollectMapLayers({parsedLayerArea,parsedStandalone,parsedOtherWorld},"/Game/Maps/Other/L_Other.L_Other").size()==1);
        // Ambiguity detection when two mods share a bare Id.
        R::RegisterArea({{"Id","SkyIsle"},{"Title","Other Isle"},{"Min",{620000,-140000}},{"Max",{700000,-60000}}},"OtherMod");
        const auto ambig=R::Exchange({{"Op","FindRegion"},{"Body","SkyIsle"}});
        assert(!ambig.value("Accepted",true)&&ambig.value("Error",std::string{}).find("ambiguous")!=std::string::npos);
        assert(R::FindRegion("OtherMod/SkyIsle")->Title=="Other Isle");

        // Per-region RegionBridge sub-object parsing, round-trip, and invalid-field rejection.
        const json bridgedRegion={
            {"SunkenKeep",{
                {"Title","Sunken Keep"},
                {"Min",{-4760000,4735000}},
                {"Max",{-4725000,4765000}},
                {"MinZ",40000},{"MaxZ",90000},
                {"LandingLocation",{-4743000,4750000,60500}},
                {"RegionBridge",{
                    {"NavMesh",{{"Enabled",true},{"BoundsMode","regionBounds"},{"GenRadiusCm",11000},{"RemRadiusCm",14000},{"HysteresisM",60}}},
                    {"Weather",{{"Enabled",true},{"Profile","rain"},{"FallbackWeatherTag","Location.Region.Brynmoor.Swamp"}}},
                    {"UtilityMagic",{{"Enabled",false}}},
                    {"GroundSafety",{{"Enabled",true},{"TraceUpCm",800},{"TraceDownCm",2500}}},
                    {"EventOverlap",{{"Enabled",true}}},
                    {"AllowBuilding",false}
                }}
            }}
        };
        const auto parsedBridge=PS::RegionDefinitions::ParseDocument(bridgedRegion,"WorldBuilderMod");
        assert(parsedBridge.Areas.size()==1);
        const auto& rb=parsedBridge.Areas[0].RegionBridge;
        assert(rb.HasOverrides&&rb.NavMeshEnabled&&rb.NavMeshBoundsMode=="regionBounds"&&rb.NavMeshGenRadiusCm==11000.0&&rb.NavMeshRemRadiusCm==14000.0&&rb.NavMeshHysteresisM==60.0);
        assert(rb.WeatherEnabled&&rb.WeatherProfile=="rain"&&rb.WeatherFallbackTag=="Location.Region.Brynmoor.Swamp");
        assert(!rb.UtilityMagicEnabled&&rb.GroundSafetyEnabled&&rb.GroundSafetyTraceUpCm==800.0&&rb.GroundSafetyTraceDownCm==2500.0&&rb.EventOverlapEnabled&&!rb.AllowBuilding);
        const auto bridgeRoundTrip=A::AreaFrom(A::ToJson(parsedBridge.Areas[0]));
        assert(bridgeRoundTrip.RegionBridge.HasOverrides&&bridgeRoundTrip.RegionBridge.NavMeshBoundsMode=="regionBounds"&&!bridgeRoundTrip.RegionBridge.AllowBuilding);
        assert(Rejects({{"Id","BadBridge"},{"Min",{0,0}},{"Max",{5000,5000}},{"RegionBridge",{{"NavMesh",{{"BoundsMode","invalid"}}}}}}));
        assert(Rejects({{"Id","BadWeather"},{"Min",{0,0}},{"Max",{5000,5000}},{"RegionBridge",{{"Weather",{{"Profile","tornado"}}}}}}));
        // Cooked UDynamicWeatherProfile asset + extended weather profiles round-trip cleanly.
        {
            const json stormRegion={
                {"StormIsle",{
                    {"Title","Storm Isle"},
                    {"RegionTag","Location.Region.OuterIsles.StormIsle"},
                    {"WeatherProfileAsset","/Game/Mods/OuterIsles/Weather/DA_Weather_StormIsle.DA_Weather_StormIsle"},
                    {"Min",{750000,-2320000}},{"Max",{820000,-2250000}},
                    {"RegionBridge",{
                        {"Weather",{
                            {"Enabled",true},
                            {"Profile","sandstorm"},
                            {"AlternativeProfileAsset","/Game/Mods/OuterIsles/Weather/DA_Weather_StormAlt.DA_Weather_StormAlt"},
                            {"AlternativeChance",0.35},
                            {"AlternativeMinDay",3}
                        }}
                    }}
                }}
            };
            const auto parsedStorm=PS::RegionDefinitions::ParseDocument(stormRegion,"OuterIsles");
            assert(parsedStorm.Areas.size()==1);
            const auto& sw=parsedStorm.Areas[0].RegionBridge;
            assert(sw.WeatherProfile=="sandstorm");
            assert(sw.WeatherProfileAsset=="/Game/Mods/OuterIsles/Weather/DA_Weather_StormIsle.DA_Weather_StormIsle");
            assert(sw.WeatherAlternativeProfileAsset=="/Game/Mods/OuterIsles/Weather/DA_Weather_StormAlt.DA_Weather_StormAlt");
            assert(std::abs(sw.WeatherAlternativeChance-0.35)<1e-9 && sw.WeatherAlternativeMinDay==3);
            const auto rtStorm=A::AreaFrom(A::ToJson(parsedStorm.Areas[0]));
            assert(rtStorm.RegionBridge.WeatherProfileAsset==sw.WeatherProfileAsset);
            assert(rtStorm.RegionBridge.WeatherAlternativeProfileAsset==sw.WeatherAlternativeProfileAsset);
            assert(std::abs(rtStorm.RegionBridge.WeatherAlternativeChance-0.35)<1e-9 && rtStorm.RegionBridge.WeatherAlternativeMinDay==3);
            assert(Rejects({{"Id","BadAsset"},{"Min",{0,0}},{"Max",{5000,5000}},{"WeatherProfileAsset","relative/bad.uasset"}}));
            assert(Rejects({{"Id","BadChance"},{"Min",{0,0}},{"Max",{5000,5000}},{"RegionBridge",{{"Weather",{{"AlternativeChance",1.5}}}}}}));
            assert(Rejects({{"Id","UnsupportedSnow"},{"Min",{0,0}},{"Max",{5000,5000}},{"RegionBridge",{{"Weather",{{"Profile","snow"}}}}}}));
        }

        // CookedWorldConfig: mod.json table discovery + FGameplayTagTableRow parsing + out-of-order RegionBridge merge + loose override precedence.
        const auto tables=PS::CookedWorldConfig::ExtractCookedConfigTablesFromModJson({
            {"cookedConfigTable","/Game/Mods/AstralWorldSunkenKeep/RuneSchema/DT_SunkenKeep_RuneSchemaConfig"}
        });
        assert(tables.size()==1&&tables[0]=="/Game/Mods/AstralWorldSunkenKeep/RuneSchema/DT_SunkenKeep_RuneSchemaConfig.DT_SunkenKeep_RuneSchemaConfig");
        assert(PS::CookedWorldConfig::NormalizeCookedTablePath("/Script/Engine/Bad").empty());
        const std::vector<PS::CookedWorldConfig::Row> cookedRows{
            {"Meta","RuneSchema.Config.Meta",R"({"schema":1,"worldId":"SunkenKeep","modId":"AstralWorldSunkenKeep","version":2,"originCm":[-4743000,4750000,60000]})"},
            {"RegionBridge_SunkenKeep","RuneSchema.Config.RegionBridge.SunkenKeep",R"({"Weather":{"Enabled":true,"Profile":"storm"},"AllowBuilding":false})"},
            {"Region_SunkenKeep","RuneSchema.Config.Region.SunkenKeep",R"({"Title":"Sunken Keep Cooked","Min":[-4760000,4735000],"Max":[-4725000,4765000],"MinZ":40000,"MaxZ":90000})"},
            {"Spawns_AI","RuneSchema.Config.Spawns.AI",R"([{"Id":"guard_01","Type":"AISpawnPoint","Location":[-4743000,4750000,60500]}])"},
            {"RawPatch_AstralRealms","RuneSchema.Config.RawPatch.AstralRealms",R"({"/Game/Mods/AstralGate/Worlds/DT_AstralRealms.DT_AstralRealms":{"SunkenKeep":{"Tag":"AstralGate.Realm.SunkenKeep","DevComment":"v1|Sunken Keep"}}})"},
            {"Region_Broken","RuneSchema.Config.Region.Broken",R"({"Min":[0,0],"Max":[10,10]})"}
        };
        const auto cooked=PS::CookedWorldConfig::ParseRows(cookedRows,"AstralWorldSunkenKeep");
        assert(cooked.Metadata.has_value()&&cooked.Metadata->WorldId=="SunkenKeep"&&cooked.Metadata->Version==2);
        assert(cooked.RegionCount==1&&cooked.RegionBridgeCount==1&&cooked.SpawnGroupCount==1&&cooked.RawPatchCount==1);
        assert(cooked.Warnings.size()==1); // Region_Broken rejected without discarding SunkenKeep
        const auto cookedDoc=PS::RegionDefinitions::ParseDocument(cooked.RegionsDocument,"AstralWorldSunkenKeep");
        assert(cookedDoc.Areas.size()==1&&cookedDoc.Areas[0].Title=="Sunken Keep Cooked"&&cookedDoc.Areas[0].RegionBridge.WeatherProfile=="storm"&&!cookedDoc.Areas[0].RegionBridge.AllowBuilding);
        R::RegisterParsedArea(cookedDoc.Areas[0]);
        assert(R::FindRegion("AstralWorldSunkenKeep/SunkenKeep")->Title=="Sunken Keep Cooked");
        // Loose file overrides cooked region with the same Owner/Id.
        const auto looseOverride=PS::RegionDefinitions::ParseDocument({{"SunkenKeep",{{"Title","Sunken Keep Loose Override"},{"Min",{-4760000,4735000}},{"Max",{-4725000,4765000}}}}},"AstralWorldSunkenKeep");
        R::RegisterParsedArea(looseOverride.Areas[0]);
        assert(R::FindRegion("AstralWorldSunkenKeep/SunkenKeep")->Title=="Sunken Keep Loose Override");

        // Lua-free RegionBridge declarative cell edits, multi-level mainland streaming, boundary openings, and AI patrols.
        const json luaFreeDoc={
            {"Coalridge",{
                {"Title","Coalridge — Withering Glade"},
                {"Min",{135000,-120000}},
                {"Max",{205000,-70000}},
                {"$MainlandAttachment",{
                    {"Levels",json::array({
                        {{"Level","/Game/Mods/CastleWars/L_RedCastleVillage.L_RedCastleVillage"},{"Origin",{138600,-112400,9016.5}},{"Instance","RSMainland_L_RedCastleVillage"}},
                        {{"Level","/Game/Mods/CastleWars/L_CoalridgeConnector"},{"Origin",{197950,-87200,0}}}
                    })},
                    {"Instances",json::array({
                        {
                            {"Path","/Game/Maps/World/L_World.L_World:PersistentLevel.Tile.SM_Dandelion"},
                            {"Type","FoliageInstancedStaticMeshComponent"},
                            {"Mesh","/Game/Art/Foliage/SM_Dandelion.SM_Dandelion"},
                            {"Count",26},
                            {"Points",json::array({{{"Index",0},{"At",{185804.47,-78782.86,-10513.59}}}})}
                        }
                    })},
                    {"Ground",json::array({
                        {
                            {"Path","/Game/Maps/World/L_World.L_World:PersistentLevel.Proxy.LandscapeComponent_2"},
                            {"Collision","/Game/Maps/World/L_World.L_World:PersistentLevel.Proxy.LandscapeHeightfieldCollisionComponent_2"},
                            {"At",{176400,-88200,-10900}},
                            {"Tag","WB_Ground_0"},
                            {"Mesh","/Game/Mods/CastleWars/SM_Ground_0.SM_Ground_0"}
                        }
                    })},
                    {"Removals",json::array({
                        {
                            {"Path","/Game/Maps/World/L_World.L_World:PersistentLevel.Rock_1"},
                            {"Mesh","/Game/Art/Rocks/SM_Rock.SM_Rock"},
                            {"At",{180000,-80000,-10000}}
                        }
                    })},
                    {"BoundaryOpenings",json::array({
                        {
                            {"ActorMatch","AC1A3DB43E39159702_2109958972"},
                            {"At",{197950,-83704}},
                            {"HalfWidthCm",510},
                            {"WaitForLevel","/Game/Mods/CastleWars/L_CoalridgeConnector"}
                        }
                    })}
                }},
                {"Patrols",json::array({
                    {
                        {"Tag","WorldBuilderPatrol_GuardA"},
                        {"Class","/Game/Characters/Enemies/BP_Guard.BP_Guard_C"},
                        {"Speed","run"},
                        {"Mode","pingPong"},
                        {"Delay",1.5},
                        {"Respawn","timer"},
                        {"Seconds",45},
                        {"Aggro",1800},
                        {"Waits",{1.0,2.5,1.0}}
                    }
                })}
            }}
        };
        const auto luaFreeParsed=PS::RegionDefinitions::ParseDocument(luaFreeDoc,"CastleWars");
        assert(luaFreeParsed.Areas.size()==1);
        const auto luaFreeRt=A::AreaFrom(A::ToJson(luaFreeParsed.Areas[0]));
        assert(luaFreeRt.Mainland.has_value());
        assert(luaFreeRt.Mainland->Level=="/Game/Mods/CastleWars/L_RedCastleVillage");
        assert(luaFreeRt.Mainland->Levels.size()==2&&luaFreeRt.Mainland->Levels[1].Level=="/Game/Mods/CastleWars/L_CoalridgeConnector");
        assert(luaFreeRt.Mainland->Instances.size()==1&&luaFreeRt.Mainland->Instances[0].Count==26&&luaFreeRt.Mainland->Instances[0].Points.size()==1);
        assert(luaFreeRt.Mainland->Ground.size()==1&&luaFreeRt.Mainland->Ground[0].Tag=="WB_Ground_0");
        assert(luaFreeRt.Mainland->Removals.size()==1);
        assert(luaFreeRt.Mainland->BoundaryOpenings.size()==1&&luaFreeRt.Mainland->BoundaryOpenings[0].HalfWidthCm==510.0);
        assert(luaFreeRt.Patrols.size()==1&&luaFreeRt.Patrols[0].Speed=="run"&&luaFreeRt.Patrols[0].Mode=="pingPong"&&luaFreeRt.Patrols[0].Waits.size()==3);

        // Legacy WorldBuilder Lua companion auto-migration & package retirement detection.
        assert(PS::RegionLegacyLuaMigration::IsRetiredRegionLuaPackageName("AstralCastleWarsWorldBuilderMainland"));
        assert(PS::RegionLegacyLuaMigration::IsRetiredRegionLuaPackageName("AstralCaveCampWorldBuilderPatrols"));
        assert(!PS::RegionLegacyLuaMigration::IsRetiredRegionLuaPackageName("CustomGameplayLuaMod"));

        A::MainlandAttachment migratedMainland{};
        PS::RegionLegacyLuaMigration::ParseMainlandLuaInto(R"LUA(
local root = "/Game/Mods/AstralCastleWars/"
local levels = {
    {"L_RedCastleVillage", {X=138600, Y=-112400, Z=9016.45}},
    {"L_CoalridgeConnector", {X=197950, Y=-87200, Z=0}},
}
local function openTrialBoundary(world)
    for _,actor in ipairs(FindAllOf("BP_WorldBoundary_C") or {}) do
        if valid(actor) and actor:GetFullName():find("AC1A3DB43E39159702_2109958972",1,true) then break end
    end
    local position=(197950-here.X)*tangent.X+(-83704-here.Y)*tangent.Y
    local gap=510
    if streams.L_CoalridgeConnector:IsLevelLoaded() then end
end
)LUA","AstralCastleWars",migratedMainland);
        assert(migratedMainland.Levels.size()==2&&migratedMainland.BoundaryOpenings.size()==1);
        assert(migratedMainland.BoundaryOpenings[0].ActorMatch=="AC1A3DB43E39159702_2109958972");
        assert(migratedMainland.BoundaryOpenings[0].WaitForLevel=="/Game/Mods/AstralCastleWars/L_CoalridgeConnector");

        std::vector<A::RegionPatrol> migratedPatrols;
        PS::RegionLegacyLuaMigration::ParsePatrolsLuaInto(R"LUA(
local patrols = {
    {tag="WorldBuilderPatrol_Scout", class="/Game/AI/BP_Scout.BP_Scout_C", speed="run", mode="loop", delay=2, respawn="onReentry", seconds=20, aggro=1400, waits={0.5, 1.5}},
}
)LUA",migratedPatrols);
        assert(migratedPatrols.size()==1&&migratedPatrols[0].Tag=="WorldBuilderPatrol_Scout"&&migratedPatrols[0].Respawn=="onReentry"&&migratedPatrols[0].Waits.size()==2);

        // ModMapCacheStore: PNG encode, virtual image path, upsert, offline retention, and uninstall pruning.
        {
            namespace fs=std::filesystem;
            const auto tempCache=PS::RuneSchemaData::Directory()/"core"/"tools"/"test-mod-map-cache";
            std::error_code ec;
            fs::remove_all(tempCache,ec);

            const std::array<uint8_t,16> pixels{
                255,64,32,255,   0,128,255,200,
                16,220,90,128,   0,0,0,0
            };
            assert(PS::ModMapCacheStore::WriteCachedRgbaPng(tempCache,"CastleWars","Coalridge",2,2,pixels.data(),pixels.size()));
            assert(PS::ModMapCacheStore::HasCachedImage(tempCache,"CastleWars","Coalridge"));
            const auto virt=PS::ModMapCacheStore::VirtualImagePath("CastleWars","Coalridge");
            assert(A::ImagePath(virt)&&PS::ModMapCacheStore::IsVirtualImagePath(virt));
            assert(fs::is_regular_file(PS::ModMapCacheStore::ResolveVirtualImage(tempCache,virt)));

            A::Area cookedOnlyArea=luaFreeRt;
            cookedOnlyArea.Image.clear();
            cookedOnlyArea.Layer=A::MapLayer{"/Game/Mods/CastleWars/Map/T_Coalridge.T_Coalridge",{135000,-120000},{205000,-70000},5};
            assert(PS::ModMapCacheStore::Upsert(tempCache,{cookedOnlyArea}));

            const auto retained=PS::ModMapCacheStore::LoadRetained(tempCache);
            assert(retained.Areas.size()==1&&retained.Areas[0].Image==virt);
            assert(retained.Areas[0].ActiveLayer()!=nullptr&&retained.Areas[0].ActiveLayer()->Order==5);

            // Disabled mods are filtered when loading retained maps; uninstalled mods are pruned cleanly.
            assert(PS::ModMapCacheStore::LoadRetained(tempCache,{"castlewars"}).Areas.empty());
            assert(PS::ModMapCacheStore::PruneUninstalledMods(tempCache,{"othermod"})>=1);
            assert(!PS::ModMapCacheStore::HasCachedImage(tempCache,"CastleWars","Coalridge"));
            fs::remove_all(tempCache,ec);
        }

        std::cout<<"PASS: map registry validates areas and markers, keys them per mod, enforces limits and finds travel areas by world.\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<"\n";return 1;}
}
