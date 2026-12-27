#include "Core/SaveCleanup.h"
#include "Generator/ClonePresentation.h"
#include "SaveCleanupAttribution.h"
#include "SaveUnlockAnnotations.h"
#include <filesystem>
#include <chrono>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace PS::SaveCleanup;
void RequireAt(bool b,int line){if(!b)throw std::runtime_error("Save cleanup regression at line "+std::to_string(line));}
#define Require(value) RequireAt((value),__LINE__)
template<class F>bool Rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
Json WithoutRetiredJournalMetadata(Json source){source.at("GameProgress").at("Journal").erase(DragonWilds::JournalSave::Manifest);return source;}
#include "Core/BorrowedCharacterLoad.h"
#include <memory>

namespace {
struct TestLoadString {
    std::shared_ptr<std::string> buffer;
    TestLoadString& GetCharArray() { return *this; }
    const void* GetData() const { return buffer.get(); }
};
void TestBorrowedCharacterLoad() {
    auto make=[](std::string value) { return TestLoadString{std::make_shared<std::string>(std::move(value))}; };
    auto read=[](const TestLoadString& s){ return *s.buffer; };
    for (int rssOrder : {0,1,2}) {
        BorrowedCharacterLoads<TestLoadString> loads;
        auto frame=make(std::string(166949, 'x'));
        std::weak_ptr<std::string> caller=frame.buffer;
        TestLoadString rss;
        if (rssOrder) {
            rss=make("RSSaves override");
            std::swap(frame,rss);
        }
        std::weak_ptr<std::string> before=frame.buffer;
        LoadFrame key{&caller,&rss,&frame};
        {
            auto bad=make("wrong");
            Require(Rejects([&]{loads.Publish(key,frame,bad,"clean",read);}));
            Require(frame.buffer==before.lock() && *bad.buffer=="wrong");
        }
        std::weak_ptr<std::string> vault,clean;
        {
            auto first=make("vault transfer");
            vault=first.buffer;
            loads.Publish(key,frame,first,"vault transfer",read);
        }
        Require(!before.expired() && frame.buffer==vault.lock());
        {
            auto retry=make("second");
            Require(Rejects([&]{loads.Publish(key,frame,retry,"second",[](auto&)->std::string{throw std::runtime_error("read failed");});}));
            Require(frame.buffer==vault.lock());
            auto second=make(std::string(166899,'x'));
            clean=second.buffer;
            loads.Publish(key,frame,second,std::string(166899,'x'),read);
        }
        Require(!before.expired() && vault.expired() && frame.buffer==clean.lock());
        auto other=make("inner");
        LoadFrame child{&caller,&rss,&other};
        auto temp=make("filtered");
        loads.Publish(child,other,temp,"filtered",read);
        loads.Restore({nullptr,&rss,&frame});
        loads.Restore({&caller,nullptr,&frame});
        loads.Restore(child);
        Require(*other.buffer=="inner" && frame.buffer==clean.lock());
        auto restoreRss=[&]{std::swap(frame,rss);rss.buffer.reset();};
        if (rssOrder==1) restoreRss();
        loads.Restore(key);
        if (rssOrder==2) restoreRss();
        loads.Restore(key);
        Require(clean.expired() && !caller.expired() && frame.buffer==caller.lock());
        Require(frame.buffer->size()==166949 && (!rssOrder || before.expired()));
        frame.buffer.reset();
        Require(caller.expired());
    }
}
}

int Run() {
    TestBorrowedCharacterLoad();
    {
        std::string frame="original", candidate="filtered";
        Require(Rejects([&]{CommitArgument(frame,candidate,"filtered",[](auto&){return "stale";});}));
        Require(frame=="original" && candidate=="filtered");
        CommitArgument(frame,candidate,"filtered",[](const auto& actual){return actual;});
        Require(frame=="filtered" && candidate=="original");
        RegistrySnapshot reg;reg.MountsComplete=true;
        reg.Mounts={"valid","other","horse","wolf","stag"};
        Json current={{"GameProgress",{{"Character",{{"Mount",{
            {"MountEquipped","legacy_white"},
            {"MountsUnlockedList",Json::array({"valid","legacy","legacy_black","legacy_blue","legacy_red","legacy_white","other"})}
        }}}}}}};
        auto trial=PlanAvailable(current,reg);
        Require(trial.Removed.size()==6);
        auto input=current.dump(), clean=trial.Save.dump();
        CommitArgument(input,clean,trial.Save.dump(),[](const auto& v){return v;});
        Require(input.find("legacy")==std::string::npos);
        Require(Json::parse(input)["GameProgress"]["Character"]["Mount"]["MountEquipped"]=="valid");
        Require(PlanAvailable(Json::parse(input),reg).Removed.empty());
        Require(clean==current.dump());
    }
    const std::string id="xBicTfzWYkeOCtOLKtSRFQ";
    for(size_t at=0;at<id.size();++at)for(int character=0;character<128;++character){auto candidate=id;candidate[at]=static_cast<char>(character);
        Require(PS::ClonePresentation::ValidId(candidate,"AnyMod")==DragonWilds::IsCanonicalPersistenceId(candidate));}
    for(int i=0;i<2048;++i)Require(DragonWilds::IsCanonicalPersistenceId(PS::ClonePresentation::NewId("AnyMod")));
    auto ints=DragonWilds::Quests::OwnershipVariables("Example",id);
    ints.push_back({{"QuestVariableName","RuneSchema.Location:owned-location"},{"QuestVariableValue",7001}});
    Json source={{"GameProgress",{{"Character",{{"Name","Preserve me"}}},{"Inventory",{{"0",{{"ItemData","unrelated"}}}}},
        {"QuestProgress",{{"QuestTracked",id},{"Quests",Json::array({{{"QuestId",id},{"QuestInts",ints}},{{"QuestId","vanilla"},{"QuestInts",Json::array()}}})},
            {"QuestLocations",Json::array({{{"QuestLocationId","owned-location"}},{{"QuestLocationId","vanilla-location"}}})}}},
        {"Journal",{{"UnlockedEntries",Json::array({"book","vanilla"})},{"UnreadEntries",Json::array({"book"})},
            {"RuneSchemaOwnership",DragonWilds::JournalSave::EncodeNative({{"book","Example"}})},{"FutureNativeField",42}}}}}};
    const Json profileOnly={{"Version",83},{"meta_data",{{"char_guid","profile"}}},
        {"Customization",{{"CustomizationData",Json::object()}}},{"IsNewCharacter",true}};
    Require(ClassifyCharacterDocument(source)==CharacterDocumentKind::Gameplay);
    Require(ClassifyCharacterDocument(profileOnly)==CharacterDocumentKind::ProfileOnly);
    Require(ClassifyCharacterDocument(Json::array())==CharacterDocumentKind::Unsupported);
    const auto normalized=WithoutRetiredJournalMetadata(source);
    Require(Plan(source,{}).Save==normalized);
    Require(Plan(source,{"Example"}).Save==normalized);
    auto cleaned=Plan(source,{"Example"},true);
    Require(cleaned.Owners.at("Example")==1 && cleaned.Removed.size()==2);
    const auto& game=cleaned.Save.at("GameProgress");
    Require(game.at("QuestProgress").at("Quests").size()==1 && game.at("QuestProgress").at("QuestTracked")=="");
    Require(game.at("QuestProgress").at("QuestLocations").size()==1);
    // Owner selection is not evidence that a journal ID is unresolved. Only
    // the complete live journal registry can certify orphaned discovery IDs.
    Require(game.at("Journal").at("UnlockedEntries")==Json::array({"book","vanilla"}));
    Require(game.at("Journal").at("UnreadEntries")==Json::array({"book"}));
    Require(!game.at("Journal").contains("RuneSchemaOwnership"));
    Require(game.at("Journal").at("FutureNativeField")==42);
    Require(game.at("Character")==source.at("GameProgress").at("Character"));
    Require(game.at("Inventory")==source.at("GameProgress").at("Inventory"));
    Require(Plan(cleaned.Save,{"Example"}).Save==cleaned.Save);
    auto pending=source;pending["GameProgress"]["QuestProgress"]["Quests"][0]["QuestInts"].push_back({{"QuestVariableName","RuneSchema.Phase"},{"QuestVariableValue",3}});
    Require(Rejects([&]{Plan(pending,{"Example"},true);}));
    Require(Plan(pending,{}).Save==WithoutRetiredJournalMetadata(pending));
    auto malformed=source;malformed["GameProgress"]["Journal"]["RuneSchemaOwnership"]={"garbage"};
    Require(Plan(malformed,{"Example"}).Save==normalized); // Retired metadata is not a cleanup authority.
    Require(Rejects([&]{Plan(Json::array(),{});}));
    Require(AbsentOwners({{"Enabled",1},{"Missing",2}},{{"enabled"}})==std::set<std::string>{"Missing"});
    RegistrySnapshot registry;
    for(int i=0;i<500;++i)registry.Items.insert("item"+std::to_string(i));
    for(int i=0;i<300;++i)registry.Recipes.insert("recipe"+std::to_string(i));
    registry.Quests={id,"vanilla"};registry.QuestsComplete=true; registry.QuestCompletedState=2;
    auto movedOwners=source;
    movedOwners["GameProgress"]["QuestProgress"]["Quests"][0]["QuestInts"].push_back({{"QuestVariableName","RuneSchema.Owner:OldMod"},{"QuestVariableValue",DragonWilds::Quests::OwnershipVersion}});
    auto earlyRegistry=registry;earlyRegistry.QuestsComplete=false;
    const auto earlyPlan=Plan(movedOwners,{},false,&earlyRegistry);
    Require(earlyPlan.Save["GameProgress"]["QuestProgress"]==movedOwners["GameProgress"]["QuestProgress"]);
    auto assetSave=source;
    assetSave["GameProgress"]["Inventory"]["1"]={{"ItemData","item1"}};
    assetSave["GameProgress"]["Loadout"]={{"Head",{{"PlayerInventoryItemIndex",0}}},{"Body",{{"PlayerInventoryItemIndex",1}}}};
    assetSave["GameProgress"]["Progress"]={{"ItemsPickedUp",{"unrelated","item1"}},{"RecipesUnlocked",{"missing","recipe1"}}};
    assetSave["GameProgress"]["Progress"]["BuildingsUnlocked"]={"unresolved-but-no-complete-building-registry"};
    assetSave["GameProgress"]["Progress"]["SpellsUnlocked"]={"unresolved-but-no-complete-spell-registry"};
    assetSave["GameProgress"]["Progress"]["PlayerHooksTriggered"]={"unresolved-but-no-complete-hook-registry"};
    // The automatic ownership-only mode must preserve every unowned record,
    // including unresolved third-party assets and equipment.
    Require(Plan(assetSave,{}).Save==WithoutRetiredJournalMetadata(assetSave));
    const auto preserved=Plan(assetSave,{},false,&registry);
    Require(preserved.Save["GameProgress"]["Inventory"].size()==1);
    Require(preserved.Save["GameProgress"]["Loadout"].contains("Body") && !preserved.Save["GameProgress"]["Loadout"].contains("Head"));
    Require(preserved.Save["GameProgress"]["Progress"]==assetSave["GameProgress"]["Progress"]);
    Require(preserved.Save["GameProgress"]["QuestProgress"]==assetSave["GameProgress"]["QuestProgress"]);
    const auto erased=Plan(assetSave,{},true,&registry);
    Require(erased.Save["GameProgress"]["Progress"]["RecipesUnlocked"]==Json::array({"recipe1"}));
    Require(erased.Save["GameProgress"]["Progress"]["ItemsPickedUp"]==Json::array({"item1"}));
    const auto orphanPruned=Plan(assetSave,{},false,&registry,false,true);
    Require(orphanPruned.Save["GameProgress"]["Progress"]["RecipesUnlocked"]==Json::array({"recipe1"}));
    Require(orphanPruned.Save["GameProgress"]["Progress"]["ItemsPickedUp"]==Json::array({"item1"}));
    Require(orphanPruned.Save["GameProgress"]["Progress"]["BuildingsUnlocked"]==assetSave["GameProgress"]["Progress"]["BuildingsUnlocked"]);
    Require(orphanPruned.Save["GameProgress"]["Progress"]["SpellsUnlocked"]==assetSave["GameProgress"]["Progress"]["SpellsUnlocked"]);
    Require(orphanPruned.Save["GameProgress"]["Progress"]["PlayerHooksTriggered"]==assetSave["GameProgress"]["Progress"]["PlayerHooksTriggered"]);
    Require(orphanPruned.Save["GameProgress"]["QuestProgress"]==assetSave["GameProgress"]["QuestProgress"]);
    auto missingQuest=assetSave;
    missingQuest["GameProgress"]["QuestProgress"]["Quests"][0]["QuestId"]="missing-quest";
    missingQuest["GameProgress"]["QuestProgress"]["Quests"][0]["QuestInts"]=Json::array();
    const auto questErased=Plan(missingQuest,{},true,&registry);
    Require(questErased.Save["GameProgress"]["QuestProgress"]["Quests"].size()==1);
    Require(questErased.Removed.end()!=std::find_if(questErased.Removed.begin(),questErased.Removed.end(),
        [](const auto& row){return row.value("Kind","")=="Quest/dialogue" && row.value("Id","")=="missing-quest";}));
    auto trackedOnly=assetSave;
    trackedOnly["GameProgress"]["QuestProgress"]["QuestTracked"]="missing-tracked";
    const auto trackedCleaned=Plan(trackedOnly,{},false,&registry,false,true,true);
    Require(trackedCleaned.Save["GameProgress"]["QuestProgress"]["QuestTracked"]=="");
    Require(trackedCleaned.Removed.end()!=std::find_if(trackedCleaned.Removed.begin(),trackedCleaned.Removed.end(),
        [](const auto& row){return row.value("Kind","")=="Quest tracked" && row.value("Id","")=="missing-tracked";}));
    auto duplicateMissing=missingQuest;
    duplicateMissing["GameProgress"]["QuestProgress"]["Quests"].push_back(
        duplicateMissing["GameProgress"]["QuestProgress"]["Quests"][0]);
    Require(Plan(duplicateMissing,{},false,&registry,false,true,true).Save
        ["GameProgress"]["QuestProgress"]["Quests"].size()==1);
    auto unresolvedPending=missingQuest;
    unresolvedPending["GameProgress"]["QuestProgress"]["Quests"][0]["QuestInts"]={
        {{"QuestVariableName","RuneSchema.Phase"},{"QuestVariableValue",3}}};
    Require(Plan(unresolvedPending,{},false,&registry,false,true).Save
        ["GameProgress"]["QuestProgress"]["Quests"].size()==1);
    Require(Plan(preserved.Save,{},false,&registry).Save==preserved.Save);
    auto ownedSave=assetSave;
    ownedSave["GameProgress"]["Inventory"]["7"]={{"ItemData","missing-helmet"},{"Count",1}};
    ownedSave["GameProgress"]["PersonalInventory"]["9"]={{"ItemData","missing-shield"}};
    ownedSave["GameProgress"]["Loadout"]["Helmet"]={{"PlayerInventoryItemIndex",7}};
    ownedSave["GameProgress"]["Loadout"]["Chest"]={{"ItemData","missing-body"}};
    ownedSave["GameProgress"]["Loadout"]["Cape"]={{"ItemData","active-cape"}};
    ownedSave["GameProgress"]["Progress"]={{"ItemsPickedUp",{"unrelated","missing-helmet"}},
        {"MilestoneMaterialsPickedUp",{"missing-shield"}},
        {"RecipesUnlocked",{"missing-recipe","recipe1"}},
        {"RecipesNew",{"missing-recipe"}}};
    const std::unordered_map<std::string,std::string> retiredItems={
        {"missing-helmet","BlackG"},{"missing-shield","BlackG"},{"missing-body","BlackG"}};
    const std::unordered_map<std::string,std::string> retiredRecipes={{"missing-recipe","BlackG"}};
    const auto ownedCleaned=PlanOwned(ownedSave,retiredItems,retiredRecipes);
    Require(!ownedCleaned.Save["GameProgress"]["Inventory"].contains("7"));
    Require(!ownedCleaned.Save["GameProgress"]["PersonalInventory"].contains("9"));
    Require(!ownedCleaned.Save["GameProgress"]["Loadout"].contains("Helmet"));
    Require(!ownedCleaned.Save["GameProgress"]["Loadout"].contains("Chest"));
    Require(ownedCleaned.Save["GameProgress"]["Loadout"].contains("Cape"));
    Require(ownedCleaned.Save["GameProgress"]["Inventory"].contains("0"));
    Require(ownedCleaned.Save["GameProgress"]["Progress"]["ItemsPickedUp"]==Json::array({"unrelated"}));
    Require(ownedCleaned.Save["GameProgress"]["Progress"]["RecipesUnlocked"]==Json::array({"recipe1"}));
    Require(PlanOwned(ownedCleaned.Save,retiredItems,retiredRecipes).Save==ownedCleaned.Save);
    Require(PlanOwned(ownedSave,{}, {}).Save==ownedSave);
    auto pendingOwned=ownedSave;
    const std::string retiredQuest="BBBBBBBBBBBBBBBBBBBBBA";
    auto pendingInts=DragonWilds::Quests::OwnershipVariables("BlackG",retiredQuest);
    pendingInts.push_back({{"QuestVariableName","RuneSchema.Phase"},{"QuestVariableValue",3}});
    pendingOwned["GameProgress"]["QuestProgress"]["Quests"].push_back(
        {{"QuestId",retiredQuest},{"QuestInts",pendingInts}});
    const std::unordered_map<std::string,std::string> retiredQuests={{retiredQuest,"BlackG"}};
    const auto pendingRemoved=PlanOwned(pendingOwned,retiredItems,retiredRecipes,retiredQuests);
    Require(pendingRemoved.Save["GameProgress"]["QuestProgress"]["Quests"].end()==
        std::find_if(pendingRemoved.Save["GameProgress"]["QuestProgress"]["Quests"].begin(),
            pendingRemoved.Save["GameProgress"]["QuestProgress"]["Quests"].end(),
            [&](const auto& row){return row.value("QuestId","")==retiredQuest;}));
    auto damaged=assetSave;
    damaged["GameProgress"]["Inventory"]["broken"]="not-an-item";
    damaged["GameProgress"]["Loadout"]["broken"]={{"PlayerInventoryItemIndex","not-an-index"}};
    damaged["GameProgress"]["QuestProgress"]["Quests"].push_back(
        damaged["GameProgress"]["QuestProgress"]["Quests"][0]);
    const auto repaired=Plan(damaged,{},true,&registry);
    Require(!repaired.Save["GameProgress"]["Inventory"].contains("broken"));
    Require(!repaired.Save["GameProgress"]["Loadout"].contains("broken"));
    Require(repaired.Save["GameProgress"]["QuestProgress"]["Quests"].size()==3);
    Require(repaired.Removed.end()==std::find_if(repaired.Removed.begin(),repaired.Removed.end(),
        [](const auto& row){return row.value("Mod","")=="Duplicate native record";}));
    auto strictIdentity=damaged;
    strictIdentity["GameProgress"]["Progress"]={{"RecipesUnlocked",{"missing","recipe1"}}};
    const auto identityOnly=Plan(strictIdentity,{},false,&registry,false,true,true);
    Require(identityOnly.Save["GameProgress"]["Inventory"].contains("broken"));
    Require(identityOnly.Save["GameProgress"]["Loadout"].contains("broken"));
    Require(identityOnly.Save["GameProgress"]["Progress"]["RecipesUnlocked"]==Json::array({"recipe1"}));
    Require(identityOnly.Save["GameProgress"]["Journal"]["RuneSchemaOwnership"]
        ==strictIdentity["GameProgress"]["Journal"]["RuneSchemaOwnership"]);
    auto strictDamaged=damaged;
    strictDamaged["GameProgress"]["QuestProgress"]["Quests"].push_back("opaque-third-party-row");
    Require(Plan(strictDamaged,{}).Save==WithoutRetiredJournalMetadata(strictDamaged));
    auto journalRegistry=registry;
    journalRegistry.Journals={"vanilla"};journalRegistry.JournalsComplete=true;
    const auto orphanJournal=Plan(source,{},false,&journalRegistry,false,true,true);
    Require(orphanJournal.Save["GameProgress"]["Journal"]["UnlockedEntries"]==Json::array({"vanilla"}));
    Require(orphanJournal.Save["GameProgress"]["Journal"]["UnreadEntries"].empty());
    Require(orphanJournal.Save["GameProgress"]["Journal"]["FutureNativeField"]==42);
    journalRegistry.Journals.insert("book");
    const auto activeJournal=Plan(source,{},false,&journalRegistry,false,true,true);
    Require(activeJournal.Save["GameProgress"]["Journal"]==source["GameProgress"]["Journal"]);
    RegistrySnapshot incomplete;
    Require(Rejects([&]{Plan(assetSave,{},false,&incomplete);}));
    PublishRegistry(registry);auto snapshot=ReadRegistry();Require(snapshot && snapshot->Ready());
    {
        using Kind=PS::RegistryEnrollment::IdentityKind;
        PS::RegistryEnrollment::Await("quest:late",Kind::Quest,"late-quest");PS::RegistryEnrollment::Await("clone:late",Kind::Item,"late-clone");
        PS::RegistryEnrollment::Await("quest:late",Kind::Quest,"late-quest"); // duplicate discovery is one obligation
        PS::RegistryEnrollment::Await("journal:late",Kind::Journal,"late-journal");
        PS::RegistryEnrollment::Await("recipe:late",Kind::Recipe,"late-recipe");
        Require(PS::RegistryEnrollment::PendingCount()==4 && snapshot->Ready());
        PublishRegistry(registry);auto waiting=ReadRegistry();Require(waiting&&waiting->Ready());
        auto duringLoad=assetSave;
        auto& game=duringLoad["GameProgress"];
        game["Inventory"]["0"]["ItemData"]="late-clone";game["Inventory"]["8"]={{"ItemData","orphan-item"}};
        game["PersonalInventory"]["0"]={{"ItemData","late-clone"}};game["PersonalInventory"]["1"]={{"ItemData","orphan-item"}};
        game["QuestProgress"]["Quests"].push_back({{"QuestId","late-quest"}});
        game["QuestProgress"]["Quests"].push_back({{"QuestId","orphan-quest"}});
        game["QuestProgress"]["QuestTracked"]="late-quest";
        game["Journal"]={{"UnlockedEntries",{"late-journal","orphan-journal"}},{"UnreadEntries",{"late-journal","orphan-journal"}}};
        game["Progress"]={{"RecipesUnlocked",{"late-recipe","orphan-recipe"}},{"ItemsPickedUp",{"late-clone","orphan-item"}}};
        auto live=*waiting;live.JournalsComplete=true;
        const auto general=Plan(duringLoad,{},false,&live,false,true,true);const auto& cleaned=general.Save["GameProgress"];
        Require(cleaned["Inventory"].contains("0")&&!cleaned["Inventory"].contains("8"));
        Require(cleaned["PersonalInventory"].contains("0")&&!cleaned["PersonalInventory"].contains("1"));
        Require(cleaned["QuestProgress"]["QuestTracked"]=="late-quest");
        bool pendingQuest=false,orphanQuest=false;for(const auto& q:cleaned["QuestProgress"]["Quests"]){pendingQuest|=q.value("QuestId",std::string{})=="late-quest";orphanQuest|=q.value("QuestId",std::string{})=="orphan-quest";}
        Require(pendingQuest&&!orphanQuest);
        Require(cleaned["Journal"]["UnlockedEntries"]==Json::array({"late-journal"}));
        Require(cleaned["Progress"]["RecipesUnlocked"]==Json::array({"late-recipe"}));
        Require(cleaned["Progress"]["ItemsPickedUp"]==Json::array({"late-clone"}));
        Require(!general.Removed.empty()&&Plan(general.Save,{},false,&live,false,true,true).Removed.empty());
        // Protection is registry-specific: a pending quest cannot preserve an item.
        Require(!PS::RegistryEnrollment::IsPending(Kind::Item,"late-quest"));
        Require(IncludeVerifiedIdentity(VerifiedKind::Quest,"late-quest"));
        Require(IncludeVerifiedIdentity(VerifiedKind::Item,"late-clone"));
        PS::RegistryEnrollment::Complete("quest:late");Require(ReadRegistry()->Ready());
        PS::RegistryEnrollment::Complete("unknown");Require(ReadRegistry()->Ready());
        PS::RegistryEnrollment::Complete("clone:late");auto settled=ReadRegistry();Require(settled->Ready());
        Require(settled->Quests.contains("late-quest")&&settled->Items.contains("late-clone"));
        auto beforeWorld=assetSave;beforeWorld["GameProgress"]["Inventory"]["0"]["ItemData"]="late-clone";
        auto afterWorld=Plan(beforeWorld,{},false,settled.get(),false,true,true);
        Require(afterWorld.Save["GameProgress"]["Inventory"].contains("0"));
        // Another character in the same world also receives complete cleanup.
        auto another=assetSave;another["GameProgress"]["Inventory"]["9"]={{"ItemData","orphan-from-removed-mod"}};
        Require(!Plan(another,{},false,settled.get(),false,true,true).Save["GameProgress"]["Inventory"].contains("9"));
        // On the next launch after mod removal there are no pending declarations.
        // Their old IDs must not be exempt from orphan cleanup.
        PS::RegistryEnrollment::Reset();PublishRegistry(registry);
        auto removedMod=Plan(general.Save,{},false,&live,false,true,true);
        Require(!removedMod.Save["GameProgress"]["Inventory"].contains("0"));
        Require(removedMod.Save["GameProgress"]["QuestProgress"]["QuestTracked"]=="");
        Require(removedMod.Save["GameProgress"]["Journal"]["UnlockedEntries"].empty());
        Require(removedMod.Save["GameProgress"]["Progress"]["RecipesUnlocked"].empty());
    }
    {
        const auto clone=PS::ClonePresentation::NewId("AnyMod");Require(DragonWilds::IsCanonicalPersistenceId(clone));
        Require(PS::ClonePresentation::ValidId(id,"NotTheOriginalMod"));
        Require(IncludeVerifiedIdentity(VerifiedKind::Item,clone));Require(!snapshot->Items.contains(clone));
        auto live=ReadRegistry();Require(live->Items.contains(clone)&&live->Ready());
        Require(IncludeVerifiedIdentity(VerifiedKind::Quest,clone));Require(IncludeVerifiedIdentity(VerifiedKind::Journal,clone));
        live=ReadRegistry();Require(live->Quests.contains(clone)&&live->Journals.contains(clone));
        // Repeated identity or batched building inclusion must avoid redundant snapshot copies.
        Require(IncludeVerifiedIdentity(VerifiedKind::Quest,clone));
        Require(ReadRegistry().get()==live.get());
        Require(IncludeVerifiedBuildings({"","bldg-batch-1","bldg-batch-2",std::string(2048,'x')}));
        auto afterBuildings=ReadRegistry();
        Require(afterBuildings.get()!=live.get()&&afterBuildings->Buildings.contains("bldg-batch-1")&&afterBuildings->Buildings.contains("bldg-batch-2")&&afterBuildings->Buildings.size()==live->Buildings.size()+2);
        Require(IncludeVerifiedBuildings({"bldg-batch-1","bldg-batch-2"}));
        Require(ReadRegistry().get()==afterBuildings.get());
        {
            // An installed mod's piece is missing from the startup snapshot: cleanup would remove its unlock and favorite.
            auto startup=std::make_shared<RegistrySnapshot>(registry);
            for(int i=0;i<15;++i)startup->Buildings.insert("bldg_"+std::to_string(i));
            startup->BuildingsComplete=true;
            const Json character={{"GameProgress",{{"Progress",{
                {"BuildingsUnlocked",{"bldg_0","bldg_installed","bldg_removed"}},
                {"BuildingPiecesNew",{"bldg_installed"}},
                {"BuildingsFavourited",{"bldg_installed","bldg_removed"}}}}}}};
            const auto progress=[&]{return PlanAvailable(character,*ReadRegistry()).Save["GameProgress"]["Progress"];};
            PublishRegistry(*startup);
            Require(progress()["BuildingsFavourited"].empty());
            Require(IncludeVerifiedBuildings({"bldg_installed"}));
            Require(progress()["BuildingsUnlocked"]==Json::array({"bldg_0","bldg_installed"}));
            Require(progress()["BuildingPiecesNew"]==Json::array({"bldg_installed"}));
            Require(progress()["BuildingsFavourited"]==Json::array({"bldg_installed"}));
            // The building loader could not verify its declarations: nothing building-related is removed.
            PublishRegistry(*startup);WithdrawBuildingCleanup();
            Require(!ReadRegistry()->BuildingsComplete&&startup->BuildingsComplete);
            Require(progress()==character["GameProgress"]["Progress"]);
            PublishRegistry(*afterBuildings);
        }
        live=afterBuildings;
        Require(Plan(movedOwners,{},false,live.get(),false,true,true).Save["GameProgress"]["QuestProgress"]==movedOwners["GameProgress"]["QuestProgress"]);
        auto mixed=assetSave;mixed["GameProgress"]["Inventory"]["0"]["ItemData"]=clone;
        mixed["GameProgress"]["Inventory"]["7"]={{"ItemData","removed-mod-item"}};
        mixed["GameProgress"]["PersonalInventory"]["0"]={{"ItemData","removed-mod-item"}};
        mixed["GameProgress"]["Loadout"]["Head"]={{"PlayerInventoryItemIndex",7}};
        auto& quests=mixed["GameProgress"]["QuestProgress"]["Quests"];
        quests.push_back({{"QuestId","removed-mod-without-ints"}});
        auto locationInts=Json::array({{{"QuestVariableName","RuneSchema.Location:removed-mod-location"},{"QuestVariableValue",7001}}});
        quests.push_back({{"QuestId","removed-mod-location-quest"},{"QuestInts",locationInts}});
        mixed["GameProgress"]["QuestProgress"]["QuestLocations"].push_back({{"QuestLocationId","removed-mod-location"}});
        quests.push_back({{"QuestId","removed-mod-broken-markers"},{"QuestInts",{{{"QuestVariableName","RuneSchema.Owner:"},{"QuestVariableValue",-1}}}}});
        auto cleaned=Plan(mixed,{},false,live.get(),false,true,true);
        Require(cleaned.Save["GameProgress"]["Inventory"]["0"]["ItemData"]==clone);
        Require(!cleaned.Save["GameProgress"]["Inventory"].contains("7"));
        Require(cleaned.Save["GameProgress"]["PersonalInventory"].empty());
        Require(!cleaned.Save["GameProgress"]["Loadout"].contains("Head"));
        Require(cleaned.Save["GameProgress"]["QuestProgress"]["Quests"].size()==2);
        Require(cleaned.Save["GameProgress"]["QuestProgress"]["QuestLocations"].size()==2);
        Require(Plan(cleaned.Save,{},false,live.get(),false,true,true).Save==cleaned.Save);
        // Simulate next launch after the clone mod is removed: no prefix/owner
        // exception may keep an identity that no longer resolves.
        PublishRegistry(registry);live=ReadRegistry();
        auto retired=Plan(cleaned.Save,{},false,live.get(),false,true,true);
        Require(!retired.Save["GameProgress"]["Inventory"].contains("0"));
        PublishRegistry({});Require(!IncludeVerifiedIdentity(VerifiedKind::Item,clone)&&!ReadRegistry());
    }
    {
        {std::unordered_set<std::string> utility,combat{"native-ability-marker"};
            for(int i=0;i<12;++i)utility.insert("utility"+std::to_string(i));
            RegistrySnapshot complete;complete.SetSpellRegistries(utility,combat,true,true);
            Require(complete.CanClean(VerifiedKind::UtilitySpell)&&complete.Spells.contains("native-ability-marker"));
            auto markers=assetSave;
            markers["GameProgress"]["Progress"]["SpellsNew"]={"native-ability-marker","utility1"};
            markers["GameProgress"]["Progress"]["SpellsUnlocked"]=Json::array();
            markers["GameProgress"]["Spellcasting"]={{"SelectedSpells",Json::array({"",""})}};
            const auto clean=PlanAvailable(markers,complete);
            Require(clean.Save==markers&&clean.Removed.empty());
            // Historical NEW badges need not occur in any current spell registry.
            auto& badges=markers["GameProgress"]["Progress"]["SpellsNew"];badges=Json::array();
            const std::string alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
            for(int i=0;i<44;++i){const auto badge=std::string(20,'A')+alphabet[i+1]+"A";Require(DragonWilds::IsCanonicalPersistenceId(badge));badges.push_back(badge);}
            const auto unchanged=PlanAvailable(markers,complete);
            Require(unchanged.Save==markers&&unchanged.Removed.empty());
            const Json badgeOnly={{"GameProgress",{{"Progress",{{"SpellsNew",badges}}}}}};
            Require(Plan(badgeOnly,{},true,&complete).Save==badgeOnly);
            Require(PlanAvailable(unchanged.Save,complete).Save==markers);

            for(const auto readiness:{std::pair{false,true},std::pair{true,false}}){
                RegistrySnapshot partial;partial.SetSpellRegistries(utility,combat,readiness.first,readiness.second);
                Require(!partial.CanClean(VerifiedKind::UtilitySpell));
                auto unavailable=markers;unavailable["GameProgress"]["Progress"]["SpellsNew"].push_back("not-yet-indexed");
                Require(PlanAvailable(unavailable,partial).Save==unavailable);
            }
            RegistrySnapshot tiny;tiny.SetSpellRegistries({"utility0"},complete.Spells,true,true);
            Require(!tiny.CanClean(VerifiedKind::UtilitySpell));
            tiny.SetSpellRegistries(utility,{},true,true);Require(!tiny.CanClean(VerifiedKind::UtilitySpell));
        }
        // Certified UtilitySpell cleanup: prunes unknown IDs from SpellsUnlocked and preserves SpellsNew
        // and clears orphaned positional SelectedSpells slots to "" without shifting indices.
        auto spellRegistry=registry;
        for(int i=0;i<12;++i)spellRegistry.Spells.insert("spell"+std::to_string(i));
        spellRegistry.SpellsComplete=true;
        Require(spellRegistry.CanClean(VerifiedKind::UtilitySpell));

        auto spellSave=assetSave;
        spellSave["GameProgress"]["Progress"]["SpellsUnlocked"]={"spell0","removed-mod-spell","spell1"};
        spellSave["GameProgress"]["Progress"]["SpellsNew"]={"removed-mod-new","spell2"};
        spellSave["GameProgress"]["Spellcasting"]={{"SelectedSpells",{"spell0","","removed-mod-spell","spell3",""}}};

        // Without eraseProgress/pruneRegistryProgress: SelectedSpells still clears orphaned wheel slots; Progress is preserved.
        const auto wheelOnly=Plan(spellSave,{},false,&spellRegistry);
        Require(wheelOnly.Save["GameProgress"]["Spellcasting"]["SelectedSpells"]==Json::array({"spell0","","","spell3",""}));
        Require(wheelOnly.Save["GameProgress"]["Progress"]["SpellsUnlocked"]==spellSave["GameProgress"]["Progress"]["SpellsUnlocked"]);

        // Active spell unlocks and wheel slots require live IDs; badge history is preserved.
        const auto fullSpellClean=Plan(spellSave,{},false,&spellRegistry,false,true);
        Require(fullSpellClean.Save["GameProgress"]["Progress"]["SpellsUnlocked"]==Json::array({"spell0","spell1"}));
        Require(fullSpellClean.Save["GameProgress"]["Progress"]["SpellsNew"]==spellSave["GameProgress"]["Progress"]["SpellsNew"]);
        Require(fullSpellClean.Save["GameProgress"]["Spellcasting"]["SelectedSpells"]==Json::array({"spell0","","","spell3",""}));
        Require(fullSpellClean.Save["GameProgress"]["Spellcasting"]["SelectedSpells"].size()==5);
        Require(Plan(fullSpellClean.Save,{},false,&spellRegistry,false,true).Save==fullSpellClean.Save);

        // PlanAvailable (automatic runtime cleanup) must also prune removed skills (including float Xp)
        // and active utility spells from SpellsUnlocked and positional SelectedSpells; badges stay intact.
        for(int i=0;i<12;++i)spellRegistry.Skills.insert("skill"+std::to_string(i));
        spellRegistry.SkillsComplete=true;
        spellSave["GameProgress"]["Skills"]={{"Skills",Json::array({{{"Id","skill0"},{"Xp",100}},{{"Id","removed-mod-skill"},{"Xp",250.5}}})}};
        const auto autoClean=PlanAvailable(spellSave,spellRegistry);
        Require(autoClean.Save["GameProgress"]["Progress"]["SpellsUnlocked"]==Json::array({"spell0","spell1"}));
        Require(autoClean.Save["GameProgress"]["Progress"]["SpellsNew"]==spellSave["GameProgress"]["Progress"]["SpellsNew"]);
        Require(autoClean.Save["GameProgress"]["Spellcasting"]["SelectedSpells"]==Json::array({"spell0","","","spell3",""}));
        Require(autoClean.Save["GameProgress"]["Skills"]["Skills"]==Json::array({{{"Id","skill0"},{"Xp",100}}}));
        bool sawRemovedSkill=false;
        for(const auto& row:autoClean.Removed)if(row["Kind"]=="Skill"&&row["Id"]=="removed-mod-skill"&&row["Xp"]==250)sawRemovedSkill=true;
        Require(sawRemovedSkill);
        Require(PlanAvailable(autoClean.Save,spellRegistry).Save==autoClean.Save);

        // Prayers: a removed mod's id leaves every prayer field; registered ids and unrelated prayer state stay.
        {
            auto prayers=registry;
            for(int i=0;i<11;++i)prayers.Prayers.insert("prayer"+std::to_string(i));
            Require(!prayers.CanClean(VerifiedKind::Prayer)); // Not certified until the live map was read.
            prayers.PrayersComplete=true;
            Require(prayers.CanClean(VerifiedKind::Prayer));
            auto saved=assetSave;
            saved["GameProgress"]["Progress"]["PrayersUnlocked"]={"prayer0","removed-prayer","prayer1"};
            saved["GameProgress"]["Prayer"]={{"PrayerPoints",40},{"EquippedPrayer","removed-prayer"},{"ActivePrayer","removed-prayer"},
                {"ActivePrayerRemainingTime",12.5},{"SelectedPrayers",{"prayer1","removed-prayer","prayer0"}},{"AlignedGod",""}};
            const auto clean=PlanAvailable(saved,prayers);
            const auto& game=clean.Save["GameProgress"];
            Require(game["Progress"]["PrayersUnlocked"]==Json::array({"prayer0","prayer1"}));
            Require(game["Prayer"]["SelectedPrayers"]==Json::array({"prayer1","prayer0"}));
            Require(game["Prayer"]["EquippedPrayer"]==""&&game["Prayer"]["ActivePrayer"]==""&&game["Prayer"]["ActivePrayerRemainingTime"]==0);
            Require(game["Prayer"]["PrayerPoints"]==40&&game["Prayer"]["AlignedGod"]=="");
            std::set<std::string> kinds;
            for(const auto& row:clean.Removed)if(row["Id"]=="removed-prayer")kinds.insert(row["Kind"].get<std::string>());
            Require((kinds==std::set<std::string>{"PrayersUnlocked","SelectedPrayers","EquippedPrayer","ActivePrayer"}));
            Require(PlanAvailable(clean.Save,prayers).Save==clean.Save);

            // An unknown equipped id is cleared on its own; a registered active prayer keeps its timer.
            auto equipped=clean.Save;
            equipped["GameProgress"]["Prayer"]["EquippedPrayer"]="removed-prayer";
            equipped["GameProgress"]["Prayer"]["ActivePrayer"]="prayer0";
            equipped["GameProgress"]["Prayer"]["ActivePrayerRemainingTime"]=7.5;
            const auto equippedClean=PlanAvailable(equipped,prayers).Save["GameProgress"]["Prayer"];
            Require(equippedClean["EquippedPrayer"]==""&&equippedClean["ActivePrayer"]=="prayer0"&&equippedClean["ActivePrayerRemainingTime"]==7.5);

            // An incomplete prayer registry changes nothing, base-game ids included, and says so.
            auto unread=prayers;unread.PrayersComplete=false;
            auto partial=prayers;partial.Prayers.erase("prayer0");
            for(const auto& incomplete:{unread,partial}){
                Require(!incomplete.CanClean(VerifiedKind::Prayer)&&incomplete.ReadinessReport().find("prayers(")!=std::string::npos);
                const auto kept=PlanAvailable(saved,incomplete);
                Require(kept.Save["GameProgress"]["Progress"]["PrayersUnlocked"]==saved["GameProgress"]["Progress"]["PrayersUnlocked"]);
                Require(kept.Save["GameProgress"]["Prayer"]==saved["GameProgress"]["Prayer"]);
                bool reported=false;for(const auto& row:kept.Skipped)if(row["Section"]=="Prayers")reported=true;
                Require(reported);
            }

            // A declared prayer that is still pending is not an orphan.
            PS::RegistryEnrollment::Await("prayer:test",VerifiedKind::Prayer,"removed-prayer");
            const auto pendingPrayer=PlanAvailable(saved,prayers).Save;
            PS::RegistryEnrollment::Complete("prayer:test");
            Require(pendingPrayer["GameProgress"]["Progress"]["PrayersUnlocked"]==saved["GameProgress"]["Progress"]["PrayersUnlocked"]);
            Require(pendingPrayer["GameProgress"]["Prayer"]==saved["GameProgress"]["Prayer"]);

            // Unfamiliar entries and layouts are retained and reported; readable neighbors are still cleaned.
            auto unfamiliar=saved;
            unfamiliar["GameProgress"]["Progress"]["PrayersUnlocked"]={"prayer0",7,"removed-prayer"};
            unfamiliar["GameProgress"]["Prayer"]["SelectedPrayers"]="removed-prayer";
            const auto retained=PlanAvailable(unfamiliar,prayers);
            Require(retained.Save["GameProgress"]["Progress"]["PrayersUnlocked"]==Json::array({"prayer0",7}));
            Require(retained.Save["GameProgress"]["Prayer"]==unfamiliar["GameProgress"]["Prayer"]);
            bool listReported=false,layoutReported=false;
            for(const auto& row:retained.Skipped){if(row["Section"]=="PrayersUnlocked")listReported=true;if(row["Section"]=="Prayer")layoutReported=true;}
            Require(listReported&&layoutReported);
            unfamiliar["GameProgress"]["Progress"]["PrayersUnlocked"]="removed-prayer";
            Require(PlanAvailable(unfamiliar,prayers).Save["GameProgress"]["Progress"]["PrayersUnlocked"]=="removed-prayer");

            // A prayer an installed Lua mod registered after the startup snapshot joins it before cleanup.
            Require(!IncludeVerifiedPrayers({"removed-prayer"})); // No published registry: nothing to extend.
            PublishRegistry(prayers);const auto sealed=ReadRegistry();
            Require(IncludeVerifiedPrayers({"prayer0","prayer1"})&&ReadRegistry().get()==sealed.get());
            Require(IncludeVerifiedPrayers({"prayer0","removed-prayer"}));
            const auto refreshed=ReadRegistry();
            Require(refreshed->Prayers.size()==12&&!sealed->Prayers.contains("removed-prayer"));
            Require(PlanAvailable(saved,*refreshed).Save["GameProgress"]["Prayer"]==saved["GameProgress"]["Prayer"]);
            Require(IncludeVerifiedIdentity(VerifiedKind::Prayer,"prayer-late")&&ReadRegistry()->Prayers.contains("prayer-late"));
            // The live map could not be read: prayer cleanup is withdrawn, other sections stay certified.
            Require(!IncludeVerifiedPrayers({}));
            const auto withdrawn=ReadRegistry();
            Require(withdrawn&&!withdrawn->CanClean(VerifiedKind::Prayer)&&withdrawn->CanClean(VerifiedKind::Item));
            PublishRegistry({});
        }

        // SaveCleanupAttribution: resolves item/building/skill IDs + asset paths to owning mods, enriches Removed rows, and persists receipts.
        {
            const auto tempDir=std::filesystem::temp_directory_path()/("rs-cleanup-attr-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            Require(!std::filesystem::exists(tempDir));
            std::filesystem::create_directories(tempDir);
            const auto catPath=tempDir/"attribution-catalog.json";
            const auto histPath=tempDir/"cleanup-history.json";
            PS::SaveCleanupAttribution::SaveMergedCatalogEntries({
                {"removed-mod-spell","ForgottenSkills","Surge of Air","UtilitySpell","/Game/Mods/ForgottenSkills/Spells/DA_SurgeOfAir"},
                {"removed-mod-skill","ForgottenSkills","Runecrafting","Skill","/Game/Mods/ForgottenSkills/Skills/DA_Runecrafting"},
                {"bldg-pid-1","CozyHearths","Stone Hearth","Building","/Game/Mods/CozyHearths/Buildings/DA_StoneHearth"}
            },catPath);
            const auto catalog=PS::SaveCleanupAttribution::LoadCatalog(catPath);
            Json removed=autoClean.Removed;
            std::map<std::string,std::size_t> owners;
            PS::SaveCleanupAttribution::AnnotateRemovedRows(removed,owners,catalog);
            Require(owners["ForgottenSkills"]>=2);
            const auto charEv=PS::SaveCleanupAttribution::BuildCharacterEvent("guid-1","Adventurer","steam",removed,true,"backup-1");
            Require(charEv.ModCounts.at("ForgottenSkills")>=2);
            Require(PS::SaveCleanupAttribution::RecordCleanupEvent(charEv,histPath));
            const auto worldEv=PS::SaveCleanupAttribution::BuildWorldBuildingEvent("Slot01","Ashenfall","steam",{"bldg-pid-1","bldg-pid-1"},catalog,true,"backup-w1");
            Require(worldEv.TotalRemoved==2&&worldEv.ModCounts.at("CozyHearths")==2&&worldEv.Items.size()==1&&worldEv.Items[0].Count==2&&worldEv.Items[0].Name=="Stone Hearth");
            Require(PS::SaveCleanupAttribution::RecordCleanupEvent(worldEv,histPath));
            const auto loadedHist=PS::SaveCleanupAttribution::LoadCleanupHistory(histPath);
            Require(loadedHist.size()==2&&loadedHist[0].Scope=="World"&&loadedHist[1].Scope=="Character");
            Require(PS::SaveCleanupAttribution::FormatCompactSummary(worldEv).find("CozyHearths")!=std::string::npos);
            std::filesystem::remove_all(tempDir);
        }

        // SaveUnlockAnnotations & RestoreKeptItems: restores unlock/seen flags and suppresses duplicate *New / Unread popups.
        {
            Json preCleanup={{"GameProgress",{
                {"Inventory",{{"0",{{"ItemData","mod-sword"},{"Count",1}}}}},
                {"Progress",{
                    {"ItemsPickedUp",{"mod-sword","vanilla-log"}},
                    {"MilestoneMaterialsPickedUp",{"mod-ingot"}},
                    {"RecipesUnlocked",{"mod-recipe"}},
                    {"RecipesNew",Json::array()},
                    {"BuildingsUnlocked",{"mod-wall"}},
                    {"BuildingPiecesNew",Json::array()},
                    {"BuildingsFavourited",{"mod-wall"}},
                    {"SpellsUnlocked",{"mod-spell"}},
                    {"SpellsNew",Json::array()}
                }},
                {"Journal",{{"UnlockedEntries",{"mod-lore"}},{"UnreadEntries",Json::array()}}},
                {"RevealedFog",{{"RevealedRegionsBitmap",7}}}
            }}};
            Json postRestoreSave={{"GameProgress",{
                {"Inventory",Json::object()},
                {"Progress",{
                    {"ItemsPickedUp",{"vanilla-log"}},
                    {"RecipesUnlocked",Json::array()},
                    {"RecipesNew",{"mod-recipe","brand-new-recipe"}},
                    {"BuildingsUnlocked",Json::array()},
                    {"BuildingPiecesNew",{"mod-wall"}},
                    {"SpellsUnlocked",Json::array()},
                    {"SpellsNew",{"mod-spell"}}
                }},
                {"Journal",{{"UnlockedEntries",Json::array()},{"UnreadEntries",{"mod-lore","brand-new-lore"}}}},
                {"RevealedFog",{{"RevealedRegionsBitmap",2}}}
            }}};
            const Json keptRows=Json::array({
                {{"Section","Inventory"},{"Slot","0"},{"Record",{{"ItemData","mod-sword"},{"Count",1}}}}
            });
            auto restoreRegistry=registry;
            restoreRegistry.Items.insert("mod-sword");
            const auto restored=RestoreKeptItems(postRestoreSave,keptRows,restoreRegistry);
            Require(restored.Restored.size()==1&&restored.Remaining.empty());
            postRestoreSave=restored.Save;
            const auto& gp=postRestoreSave["GameProgress"];
            Require(gp["Inventory"].contains("0"));
            // RestoreKeptItems already annotated mod-sword into ItemsPickedUp without requiring manual pickup!
            Require(std::find(gp["Progress"]["ItemsPickedUp"].begin(),gp["Progress"]["ItemsPickedUp"].end(),"mod-sword")!=gp["Progress"]["ItemsPickedUp"].end());
            const auto snap=PS::SaveUnlockAnnotations::ExtractUnlockSnapshot(preCleanup);
            PS::SaveUnlockAnnotations::ApplyRestoredUnlockAnnotations(postRestoreSave,snap);
            const auto& prog=gp["Progress"];
            Require(std::find(prog["MilestoneMaterialsPickedUp"].begin(),prog["MilestoneMaterialsPickedUp"].end(),"mod-ingot")!=prog["MilestoneMaterialsPickedUp"].end());
            Require(std::find(prog["RecipesUnlocked"].begin(),prog["RecipesUnlocked"].end(),"mod-recipe")!=prog["RecipesUnlocked"].end());
            Require(prog["RecipesNew"]==Json::array({"brand-new-recipe"}));
            Require(prog["BuildingPiecesNew"].empty());
            Require(prog["SpellsNew"].empty());
            Require(gp["Journal"]["UnreadEntries"]==Json::array({"brand-new-lore"}));
            Require(gp["RevealedFog"]["RevealedRegionsBitmap"]==7);
        }
    }
    {
        Json original={{"GameProgress",{{"MapCustomization",{{"WaypointLocation",{1,2,3,4,5,6}},{"Pins",Json::array({{{"Id","keep"}}})}}}}}};
        const auto captured=PS::SaveUnlockAnnotations::ExtractUnlockSnapshot(original);
        Require(!captured["MapCustomization"].contains("WaypointLocation"));
        Require(original["GameProgress"]["MapCustomization"]["WaypointLocation"].size()==6);
        Json restored={{"GameProgress",{{"MapCustomization",{{"WaypointLocation",{0,0,0}}}}}}};
        PS::SaveUnlockAnnotations::ApplyRestoredUnlockAnnotations(restored,captured);
        Require(restored["GameProgress"]["MapCustomization"]["WaypointLocation"]==Json::array({0,0,0}));
        Require(restored["GameProgress"]["MapCustomization"]["Pins"].size()==1);
        // Complete save-schema audit coverage: buildings unlocks, dangling Loadout inventory refs,
        // item HeldEquipmentEffects (stripped without removing armor/weapon), Food/Drink/Potion buffs,
        // UtilityMagic spell cooldowns, and QuestTrackedMain / QuestTrackedTask.
        {
            RegistrySnapshot full=registry;
            for(int i=0;i<15;++i)full.Buildings.insert("bldg_"+std::to_string(i));
            full.BuildingsComplete=true;
            full.EquipmentEffects={"eff_valid"};
            full.EquipmentEffectsComplete=true;
            full.Quests={"quest_valid"};
            full.QuestsComplete=true;
            full.QuestCompletedState=2;
            std::unordered_set<std::string> utilitySpells;
            for(int i=0;i<12;++i)utilitySpells.insert("spell_"+std::to_string(i));
            full.SetSpellRegistries(utilitySpells,{"combat_0"},true,true);

            Json dirty={{"GameProgress",{
                {"Inventory",{
                    {"0",{{"ItemData","item0"},{"GUID","g0"},{"MagicalHeldEquipmentEffect","eff_gone"},{"PhysicalHeldEquipmentEffect","eff_valid"}}},
                    {"MaxSlotIndex",5}
                }},
                {"Loadout",{
                    {"0",{{"ItemData","item0"},{"GUID","armor_keep"},{"PhysicalHeldEquipmentEffect",{{"PersistenceID","eff_gone"},{"Lifetime",10.0}}}}},
                    {"7",{{"PlayerInventoryItemIndex",99}}},
                    {"8",{{"PlayerInventoryItemIndex",0}}},
                    {"MaxSlotIndex",11}
                }},
                {"Progress",{
                    {"BuildingsUnlocked",{"bldg_0","bldg_removed"}},
                    {"BuildingPiecesNew",{"bldg_removed"}},
                    {"BuildingsFavourited",{"bldg_0","bldg_removed"}}
                }},
                {"Character",{
                    {"Sustenance",{{"SustenanceValue",88},{"SustenanceDecayBuffer",0},{"FoodBuffPersistenceId","mod_food_gone"},{"FoodBuffTimeRemaining",120},{"FoodBuffItemTags",Json::array()}}},
                    {"Hydration",{{"HydrationValue",77},{"HydrationDecayBuffer",0},{"DrinkBuffPersistenceId","mod_drink_gone"},{"DrinkBuffTimeRemaining",60}}},
                    {"Potions",{{"ActivePotions",Json::array({{{"PotionPersistenceID","mod_potion_gone"},{"PotionTimeRemaining",30}},{{"PotionPersistenceID","item0"},{"PotionTimeRemaining",20}}})}}},
                    {"UtilityMagic",{{"Cooldowns",Json::array({{{"Spell","mod_spell_gone"},{"TimeElapsed",5.0}},{{"Spell","spell_0"},{"TimeElapsed",2.0}}})}}}
                }},
                {"QuestProgress",{
                    {"Quests",Json::array()},
                    {"QuestTrackedMain","mod_quest_gone"},
                    {"QuestTrackedTask","mod_quest_gone"}
                }}
            }}};
            const auto out=PlanAvailable(dirty,full);
            const auto& gp=out.Save["GameProgress"];
            // Valid armor & weapon kept intact, only missing HeldEquipmentEffect stripped.
            Require(gp["Inventory"].contains("0")&&!gp["Inventory"]["0"].contains("MagicalHeldEquipmentEffect")&&gp["Inventory"]["0"]["PhysicalHeldEquipmentEffect"]=="eff_valid");
            Require(gp["Loadout"].contains("0")&&gp["Loadout"]["0"]["GUID"]=="armor_keep"&&!gp["Loadout"]["0"].contains("PhysicalHeldEquipmentEffect"));
            // Dangling Loadout slot 7 removed, valid Loadout slot 8 kept.
            Require(!gp["Loadout"].contains("7")&&gp["Loadout"].contains("8"));
            // Missing building unlocks cleaned, valid ones kept.
            Require(gp["Progress"]["BuildingsUnlocked"]==Json::array({"bldg_0"}));
            Require(gp["Progress"]["BuildingPiecesNew"].empty());
            Require(gp["Progress"]["BuildingsFavourited"]==Json::array({"bldg_0"}));
            // Missing food/drink/potion buffs & spell cooldowns removed; base stats & valid buffs kept.
            Require(gp["Character"]["Sustenance"]["SustenanceValue"]==88&&!gp["Character"]["Sustenance"].contains("FoodBuffPersistenceId"));
            Require(gp["Character"]["Hydration"]["HydrationValue"]==77&&!gp["Character"]["Hydration"].contains("DrinkBuffPersistenceId"));
            Require(gp["Character"]["Potions"]["ActivePotions"].size()==1&&gp["Character"]["Potions"]["ActivePotions"][0]["PotionPersistenceID"]=="item0");
            Require(gp["Character"]["UtilityMagic"]["Cooldowns"].size()==1&&gp["Character"]["UtilityMagic"]["Cooldowns"][0]["Spell"]=="spell_0");
            // QuestTrackedMain & QuestTrackedTask cleared.
            Require(gp["QuestProgress"]["QuestTrackedMain"]==""&&gp["QuestProgress"]["QuestTrackedTask"]=="");
        }
    }
    PublishRegistry({});Require(!ReadRegistry() && snapshot->Ready());
    return 0;
}
int main(int argc,char** argv){try{
    if(argc>1){std::ifstream input(argv[1],std::ios::binary);Json save;input>>save;
        const auto preview=Plan(save,{"RuneSchema2VendorTest","TravellingMerchants"},true);
        std::cout<<preview.Removed.dump()<<'\n';return 0;}
    return Run();
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
