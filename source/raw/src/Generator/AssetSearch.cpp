#include "Loader/AssetAuthoringMetadata.h"
#include "Generator/AssetSearch.h"
#include "Generator/F2CatalogPlan.h"
#include "Core/ItemCatalogLayout.h"
#include "Core/AlphabeticalItemCatalog.h"
#include "Core/PersistentItemCatalog.h"
#include "Core/CacheBundleItems.h"
#include "Core/LearnedItemCatalog.h"
#include "Core/ItemCatalogFilter.h"
#include "Core/LoadoutEligibility.h"
#include "Generator/ToolRequest.h"
#include "Generator/HelpyIconTrace.h"
#include "Core/HelpyCacheSources.h"
#include "Core/HelpySourceCache.h"
#include "Core/ItemSource.h"
#include "Core/FocusedItemQuery.h"
#include "Core/ItemFamily.h"
#include "Core/BoundedLru.h"
#include "SDK/WeakObjectHandle.h"
#include "Generator/ItemCatalogMetadata.h"
#include "Generator/QuickMenuDecorations.h"
#include "SDK/Helper/CookedAssetLookup.h"
#include "SDK/Helper/RecipeAssetCatalog.h"
#include "SDK/Helper/ItemAppearanceMetadata.h"
#include "Loader/AssetProvenance.h"
#include "Generator/AssetTemplate.h"
#include "Generator/LoaderTemplate.h"
#include "Generator/LoaderSchemas.h"
#include "Core/ConfigFiles.h"
#include "Runtime/HostServices.h"
#include "Utility/Logging.h"
#include <filesystem>
#include "SDK/Helper/StringTableHelper.h"
#include "SDK/Helper/ActorHelper.h"
#include "Unreal/Engine/UDataTable.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ReflectedContract.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Structs/FSoftObjectPtr.h"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/Property/FTextProperty.hpp"
#include "Unreal/FText.hpp"
#include "Unreal/UObjectArray.hpp"
#include "Unreal/UObjectHashTables.hpp"
#include "Helpers/String.hpp"
#include <cmath>
#include <cctype>
#include <initializer_list>
#include <set>
#include <chrono>
#include <atomic>
#include <sstream>
#include <tuple>
#include <vector>
#include <unordered_map>
#include <unordered_set>

using namespace RC;using namespace RC::Unreal;using namespace DragonWilds;
using nlohmann::json;
namespace PS::AssetSearch {
namespace {
bool Usable(UObject* object) {
    return object && object->GetClassPrivate() && !object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject|RF_NeedLoad|RF_NeedPostLoad|RF_NeedInitialization|RF_BeginDestroyed|RF_FinishDestroyed));
}
json Value(FProperty* p,void* container,int size,bool references=true) {
    if(!p || p->GetArrayDim()!=1 || p->GetOffset_Internal()<0)return nullptr;
    if(p->GetElementSize()<=0 || p->GetOffset_Internal()>size || p->GetElementSize()>size-p->GetOffset_Internal())return nullptr;
    auto* address=p->ContainerPtrToValuePtr<void>(container);
    if(CastField<FTextProperty>(p)) {
        auto text=to_string(PropertyHelper::GetTextAsString(*static_cast<FText*>(address)));
        return text.size()<=4096?json(text):json(nullptr);
    }
    if(CastField<FStrProperty>(p)) {
        const auto& chars=static_cast<FString*>(address)->GetCharArray();
        if(chars.Num()<0 || chars.Num()>4097 || (chars.Num() && !chars.GetData()))return nullptr;
        return chars.Num()?json(to_string(StringType(chars.GetData(),chars.Num()-1))):json("");
    }
    if(auto* b=CastField<FBoolProperty>(p))return b->GetPropertyValue(address);
    if(auto* n=CastField<FNumericProperty>(p)) {
        if(n->IsInteger())return n->GetSignedIntPropertyValue(address);
        const auto value=n->GetFloatingPointPropertyValue(address);return std::isfinite(value)?json(value):json(nullptr);
    }
    if(auto* array=CastField<FArrayProperty>(p)) {
        auto* scriptArray=static_cast<FScriptArray*>(address);
        const auto count=scriptArray?scriptArray->Num():-1;
        auto* inner=array->GetInner();
        // Unlockers may use hard RecipeData references or soft asset links.
        // Handle only flat reference arrays; never recurse into arbitrary structs.
        const bool supportedReference = inner &&
            ((CastField<FSoftObjectProperty>(inner) && inner->GetElementSize()==sizeof(UECustom::FSoftObjectPtr))
                || (CastField<FObjectProperty>(inner) && inner->GetElementSize()==sizeof(UObject*)));
        if(!references || count<0 || count>64 || !inner || inner->GetOffset_Internal()!=0
            || !supportedReference
            || (count>0 && !scriptArray->GetData()))return nullptr;
        json values=json::array();
        const auto stride=inner->GetElementSize();
        for(int32 index=0;index<count;++index) {
            auto value=Value(inner,static_cast<uint8*>(scriptArray->GetData())+static_cast<size_t>(index)*stride,
                stride,references);
            if(value.is_null())return nullptr;
            values.push_back(std::move(value));
        }
        return values;
    }
    if(references && CastField<FSoftObjectProperty>(p) && p->GetElementSize()==sizeof(UECustom::FSoftObjectPtr)) {
        const auto& path=static_cast<UECustom::FSoftObjectPtr*>(address)->ObjectID;
        const auto package=to_string(path.GetLongPackageFName().ToString());
        const auto asset=to_string(path.GetAssetFName().ToString());
        if(package.starts_with('/') && path.SubPathString.IsEmpty())
            return {{"AssetPathName",package+"."+asset},{"SubPathString",""}};
    }
    if(references && p->GetElementSize()==sizeof(UObject*)) {
        if(auto* hardReference=CastField<FObjectPropertyBase>(p)) {
            auto* linked=hardReference->GetObjectPropertyValue(address);
            if(linked && !linked->HasAnyFlags(static_cast<EObjectFlags>(RF_NeedLoad|RF_NeedPostLoad|RF_NeedInitialization|RF_BeginDestroyed|RF_FinishDestroyed)))
                return to_string(linked->GetPathName());
        }
    }
    return nullptr;
}
json Read(UObject* object,const char* name) {
    return Value(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),to_wstring(name)),object,object->GetClassPrivate()->GetPropertiesSize());
}
std::string Text(UObject* object,const char* name) {auto value=Read(object,name);return value.is_string()?value.get<std::string>():std::string{};}
std::string CheapText(UObject* object,const char* name) {
    if(!object||!object->GetClassPrivate())return {};
    auto* p=PropertyHelper::GetPropertyByName(object->GetClassPrivate(),to_wstring(name));
    if(!p||p->GetArrayDim()!=1||p->GetOffset_Internal()<0)return {};
    const auto size=object->GetClassPrivate()->GetPropertiesSize();
    if(p->GetElementSize()<=0||p->GetOffset_Internal()>size||p->GetElementSize()>size-p->GetOffset_Internal())return {};
    auto* address=p->ContainerPtrToValuePtr<void>(object);
    if(CastField<FTextProperty>(p))return {};
    if(CastField<FStrProperty>(p)) {
        const auto& chars=static_cast<FString*>(address)->GetCharArray();
        if(chars.Num()<0||chars.Num()>4097||(chars.Num()&&!chars.GetData()))return {};
        return chars.Num()?to_string(StringType(chars.GetData(),chars.Num()-1)):std::string{};
    }
    if(auto* n=CastField<FNameProperty>(p))return to_string(n->GetPropertyValue(address).ToString());
    return {};
}
std::string CachedItemName(UObject* object) {
    struct Entry {WeakObjectHandle Handle;std::string Name;};
    static BoundedLru<std::string,Entry> cache(65536);static uint64_t cacheGeneration=0;
    const auto generation=SpawnToolRequests::Generation.load();
    if(cacheGeneration!=generation){cache.Clear();cacheGeneration=generation;}
    if(!object)return {};
    const auto path=to_string(object->GetPathName());
    if(auto* entry=cache.Find(path);entry&&entry->Handle.Get()==object)return entry->Name;
    auto name=Text(object,"Name");
    if(QuickDecorations::MissingDisplayName(name))name=Text(object,"DisplayName");
    if(QuickDecorations::MissingDisplayName(name))name=QuickDecorations::ReadableAssetName(to_string(object->GetName()));
    Entry entry;entry.Handle.Assign(object);entry.Name=name;
    if(entry.Handle.Get()==object)cache.Put(path,std::move(entry));
    return name;
}
std::string IconReferenceValue(FProperty* p,void* container,int containerSize,int depth=0) {
    if(!p||!container||depth>4||p->GetArrayDim()!=1)return {};
    const auto offset=p->GetOffset_Internal(),size=p->GetElementSize();
    if(offset<0||size<=0||offset>containerSize||size>containerSize-offset)return {};
    auto* address=p->ContainerPtrToValuePtr<void>(container);
    if((CastField<FSoftObjectProperty>(p)||CastField<FSoftClassProperty>(p))&&size==sizeof(UECustom::FSoftObjectPtr)) {
        const auto& path=static_cast<UECustom::FSoftObjectPtr*>(address)->ObjectID;
        const auto package=to_string(path.GetLongPackageFName().ToString()),asset=to_string(path.GetAssetFName().ToString());
        if(package.starts_with('/')&&!asset.empty()&&asset!="None"&&path.SubPathString.IsEmpty())return package+"."+asset;
    }
    if(auto* objectProperty=CastField<FObjectPropertyBase>(p)) {
        if(auto* linked=objectProperty->GetObjectPropertyValue(address))return to_string(linked->GetPathName());
    }
    if(CastField<FStrProperty>(p)) {
        const auto& chars=static_cast<FString*>(address)->GetCharArray();
        if(chars.Num()>0&&chars.Num()<1025&&chars.GetData()) {
            auto value=to_string(StringType(chars.GetData(),chars.Num()-1));if(value.starts_with('/'))return value;
        }
    }
    if(auto* structure=CastField<FStructProperty>(p);structure&&structure->GetStruct()) {
        static constexpr const char* preferred[]={"ResourceObject","Resource","Texture","Texture2D","Icon","Image","Brush","Asset","Object","Value"};
        auto* type=structure->GetStruct().Get();const auto structSize=size;
        for(const auto* childName:preferred)if(auto* child=PropertyHelper::GetPropertyByName(type,to_wstring(childName))) {
            auto value=IconReferenceValue(child,address,structSize,depth+1);if(!value.empty())return value;
        }
        std::size_t scanned=0;for(auto* child:TFieldRange<FProperty>(type,EFieldIterationFlags::Default)) {
            if(++scanned>48)break;const auto childName=to_string(child->GetName());std::string lower=childName;for(auto& c:lower)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if(lower.find("icon")==std::string::npos&&lower.find("texture")==std::string::npos&&lower.find("image")==std::string::npos&&lower.find("brush")==std::string::npos&&lower.find("resource")==std::string::npos&&lower.find("asset")==std::string::npos)continue;
            auto value=IconReferenceValue(child,address,structSize,depth+1);if(!value.empty())return value;
        }
    }
    return {};
}
std::string PropertyType(FProperty* property) {
    if(!property)return "<missing>";
    try{return PropertyHelper::GetPropertyTypeAsUTF8String(property);}catch(...){return to_string(property->GetClass().GetName());}
}
void TraceItemIcon(UObject* object,const std::string& selectedField,const std::string& selectedType,const std::string& iconPath,const std::string& candidates) {
    if(!object || !PS::HelpyIconTrace::Enabled())return;
    static std::unordered_set<std::string> traced;static std::size_t emitted=0;
    const auto itemPath=to_string(object->GetPathName());if(emitted>=100||!traced.insert(itemPath).second)return;++emitted;
    const auto label=CachedItemName(object);const auto cls=object->GetClassPrivate()?to_string(object->GetClassPrivate()->GetPathName()):std::string("<unknown>");
    PS::HelpyIconTrace::Event("row",itemPath,
        "item='"+label+"' class='"+cls+"' selected='"+selectedField+"' type='"+selectedType+
        "' rowIcon='"+iconPath+"' candidates=["+candidates+"]");
}
std::string ItemIconPath(UObject* object) {
    if(!object||!object->GetClassPrivate())return {};
    static constexpr const char* fields[]={"Icon","ItemIcon","InventoryIcon","DisplayIcon","IconTexture","Thumbnail","CategoryIcon","Image","Brush","Portrait","PortraitTexture","JournalPortrait","CharacterPortrait"};
    const bool trace=PS::HelpyIconTrace::Enabled();
    auto* type=object->GetClassPrivate();const auto size=type->GetPropertiesSize();std::string candidates;std::string selectedField,selectedType,result;
    if(!trace) {
        // The icon-like fields of a class never change, so they are looked up once per class instead of
        // 13 name lookups plus a 128-field scan for every item row.
        struct Fields {PS::WeakObjectHandle Class;std::vector<FProperty*> Named,Fallback;};
        static std::unordered_map<UClass*,Fields> byClass;
        if(byClass.size()>4096)byClass.clear();
        auto& entry=byClass[type];
        if(entry.Class.Get()!=type) {
            entry=Fields{PS::WeakObjectHandle(type),{},{}};
            for(const auto* name:fields)if(auto* property=PropertyHelper::GetPropertyByName(type,to_wstring(name)))entry.Named.push_back(property);
            std::size_t scanned=0;for(auto* property:TFieldRange<FProperty>(type,EFieldIterationFlags::Default)) {
                if(++scanned>128)break;std::string lower=to_string(property->GetName());for(auto& c:lower)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if(lower.find("icon")!=std::string::npos||lower.find("thumbnail")!=std::string::npos||lower.find("image")!=std::string::npos||lower.find("brush")!=std::string::npos)entry.Fallback.push_back(property);
            }
        }
        for(auto* property:entry.Named)if(result=IconReferenceValue(property,object,size);!result.empty())break;
        if(result.empty())for(auto* property:entry.Fallback)if(result=IconReferenceValue(property,object,size);!result.empty())break;
        if(!result.empty())PS::HelpyCacheSources::Reference(to_string(object->GetPathName()),result);
        return result;
    }
    for(const auto* name:fields)if(auto* p=PropertyHelper::GetPropertyByName(type,to_wstring(name))) {
        const auto propertyType=trace?PropertyType(p):std::string{};const auto path=IconReferenceValue(p,object,size);
        if(!candidates.empty())candidates+="; ";candidates+=std::string(name)+":"+propertyType+(path.empty()?"=<none>":"="+path);
        if(result.empty()&&!path.empty()){result=path;selectedField=name;selectedType=propertyType;}
        // Every resolved icon must publish the native item -> icon dependency,
        // including the normal tracing-off path (clones often cross mounts).
        if(!trace && !result.empty())break;
    }
    if(result.empty()) {
        std::size_t scanned=0;for(auto* p:TFieldRange<FProperty>(type,EFieldIterationFlags::Default)) {
            if(++scanned>128)break;const auto fieldName=to_string(p->GetName());std::string lower=fieldName;for(auto& c:lower)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if(lower.find("icon")==std::string::npos&&lower.find("thumbnail")==std::string::npos&&lower.find("image")==std::string::npos&&lower.find("brush")==std::string::npos)continue;
            const auto propertyType=PropertyType(p);const auto path=IconReferenceValue(p,object,size);
            if(!candidates.empty())candidates+="; ";candidates+=fieldName+":"+propertyType+(path.empty()?"=<none>":"="+path);
            if(!path.empty()){result=path;selectedField=fieldName;selectedType=propertyType;break;}
        }
    }
    TraceItemIcon(object,selectedField.empty()?"<none>":selectedField,selectedType.empty()?"<none>":selectedType,result.empty()?"<none>":result,candidates.empty()?"no icon-like reflected properties":candidates);
    if(!result.empty())PS::HelpyCacheSources::Reference(to_string(object->GetPathName()),result);
    return result;
}
// Read reflected tag structures without guessing offsets or walking arbitrary object graphs.
std::string TagValue(void* container,int size,FProperty* raw) {
    auto* property=CastField<FStructProperty>(raw);
    if(!property||property->GetArrayDim()!=1||!property->GetStruct())return {};
    const auto offset=property->GetOffset_Internal(),stride=property->GetElementSize();
    if(offset<0||stride<=0||offset>size||stride>size-offset)return {};
    auto* tag=CastField<FNameProperty>(PropertyHelper::GetPropertyByName(property->GetStruct().Get(),TEXT("TagName")));
    if(!tag||tag->GetArrayDim()!=1||tag->GetElementSize()!=sizeof(FName)||tag->GetOffset_Internal()<0
        ||tag->GetOffset_Internal()>stride||tag->GetElementSize()>stride-tag->GetOffset_Internal())return {};
    auto* value=property->ContainerPtrToValuePtr<void>(container);
    return to_string(tag->ContainerPtrToValuePtr<FName>(value)->ToString());
}
std::string ItemTags(UObject* object) {
    auto* type=object->GetClassPrivate();
    std::string tags=TagValue(object,type->GetPropertiesSize(),PropertyHelper::GetPropertyByName(type,TEXT("Category")));
    auto* container=CastField<FStructProperty>(PropertyHelper::GetPropertyByName(type,TEXT("ItemFilterTags")));
    if(!container||!container->GetStruct()||container->GetArrayDim()!=1)return tags;
    const auto offset=container->GetOffset_Internal(),size=container->GetElementSize();
    if(offset<0||size<=0||offset>type->GetPropertiesSize()||size>type->GetPropertiesSize()-offset)return tags;
    auto* array=CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(container->GetStruct().Get(),TEXT("GameplayTags")));
    if(!array||array->GetArrayDim()!=1||array->GetOffset_Internal()<0||array->GetElementSize()!=sizeof(FScriptArray)
        ||array->GetOffset_Internal()>size||array->GetElementSize()>size-array->GetOffset_Internal())return tags;
    auto* inner=CastField<FStructProperty>(array->GetInner());
    if(!inner||inner->GetOffset_Internal()!=0||inner->GetArrayDim()!=1||inner->GetElementSize()<=0)return tags;
    auto* data=container->ContainerPtrToValuePtr<void>(object);
    auto* values=array->ContainerPtrToValuePtr<FScriptArray>(data);
    if(!values||values->Num()<0||values->Num()>256||(values->Num()&&!values->GetData()))return tags;
    for(int i=0;i<values->Num();++i) {
        auto value=TagValue(static_cast<uint8_t*>(values->GetData())+static_cast<std::size_t>(i)*inner->GetElementSize(),inner->GetElementSize(),inner);
        if(!value.empty())tags+=" "+value;
    }
    return tags;
}
bool ItemBool(UObject* object,std::initializer_list<const char*> names) {
    for(const auto* name:names) {const auto value=Read(object,name);if(value.is_boolean()&&value.get<bool>())return true;}
    return false;
}
std::string ReferencePath(UObject* object,const char* name) {
    const auto value=Read(object,name);
    if(value.is_string())return value.get<std::string>();
    if(value.is_object() && value.contains("AssetPathName") && value["AssetPathName"].is_string())return value["AssetPathName"].get<std::string>();
    return {};
}
UClass* Class(const std::string& loader) {
    const auto* path=loader=="raw"?TEXT("/Script/Engine.DataTable"):loader=="blueprints"?TEXT("/Script/Engine.BlueprintGeneratedClass"):
        loader=="players"?TEXT("/Script/Engine.PlayerState"):loader=="buildings"?TEXT("/Script/Dominion.BuildingPieceData"):
        loader=="mounts"?TEXT("/Script/Dominion.MountDataAsset"):
        TEXT("/Script/Dominion.ItemData");
    auto* cls=UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,path);
    if(!cls)throw std::runtime_error("Type unavailable. Enter a world first.");return cls;
}
json Available(UStruct* type) {
    json result=json::object();size_t count=0;
    for(auto* p:TFieldRange<FProperty>(type,EFieldIterationFlags::Default)) {
        if(++count>256)break;
        json field={{"description",PropertyHelper::GetPropertyTypeAsUTF8String(p)}};
        if(CastField<FBoolProperty>(p))field["type"]="boolean";
        else if(auto* n=CastField<FNumericProperty>(p))field["type"]=n->IsInteger()?"integer":"number";
        else if(CastField<FStrProperty>(p)||CastField<FTextProperty>(p)||CastField<FNameProperty>(p))field["type"]="string";
        result[to_string(p->GetName())]=field;
    }return result;
}
std::string PlayerName(UObject* player) {
    ActorHelper::FunctionCall call(player,TEXT("/Script/Engine.PlayerState:GetPlayerName"));call.Invoke();
    const auto value=call.Result<FString>();
    const auto& chars=value.GetCharArray();
    if(chars.Num()<1 || chars.Num()>4097 || !chars.GetData())return {};
    return to_string(StringType(chars.GetData(),chars.Num()-1));
}
}
json Search(const std::string& query,const std::string& loader) {
    LoaderTemplate::Help(loader);
    if(query.size()>96 || AssetTemplate::Fold(query).size()<2)throw std::runtime_error("Enter at least two letters or digits.");
    json rows=json::array();
    if(AuthoredStarters::Supports(loader)) {
        const auto root=std::filesystem::path(PS::HostServices::WorkingDirectory())/"Mods/RuneSchema/mods";
        size_t files=0,bytes=0,scanned=0,reportBytes=0;
        for(const auto& mod:std::filesystem::directory_iterator(root)) {
            if(++scanned>512)throw std::runtime_error("Mod search exceeds 512 folders.");
            if(mod.is_symlink() || !mod.is_directory())continue;
            const auto folder=mod.path()/loader;if(!std::filesystem::exists(folder)||std::filesystem::is_symlink(folder))continue;
            for(const auto& file:std::filesystem::directory_iterator(folder)) {
                if(++files>256)throw std::runtime_error("Definition search exceeds 256 files.");
                if(file.is_symlink() || !file.is_regular_file() || (file.path().extension()!=".json"&&file.path().extension()!=".jsonc"))continue;
                const auto text=PS::ConfigFiles::Read(file.path(),262144);
                if((bytes+=text.size())>4*1024*1024)throw std::runtime_error("Definition search exceeds 4 MiB.");
                size_t nodes=0;
                const auto doc=json::parse(text,[&](int depth,json::parse_event_t,json&){if(depth>24||++nodes>32768)throw std::runtime_error("Definition structure exceeds limits.");return true;},true,true);
                for(auto entry:AuthoredStarters::Entries(doc,loader,query,mod.path().filename().string())) {
                    const auto target=entry.at("Target").get<std::string>();
                    if((reportBytes+=entry.dump().size())>1024*1024)throw std::runtime_error("Search results exceed 1 MiB; narrow the query.");
                    entry["Authored"]=true;entry["Path"]=file.path().string();entry["Key"]=file.path().string()+":"+target;entry["Name"]=target;
                    rows.push_back(std::move(entry));if(rows.size()>=100)return rows;
                }
            }
        }return rows;
    }
    if(loader=="strings") {
        struct Enough{};
        try {StringTableHelper::ForEachEntry([&](UObject* table,FString& value) {
            if(value.Len()<1 || value.Len()>4096)return;
            const auto text=to_string(StringType(*value,value.Len())),path=to_string(table->GetPathName());
            if(!AssetTemplate::Matches(query,path+" "+text))return;
            rows.push_back({{"Path",path},{"Key",path+":"+text},{"Name",text},{"Text",text},{"Table",to_string(table->GetName())}});
            if(rows.size()>=100)throw Enough{};
        },256,65536);}catch(const Enough&){}
        return rows;
    }
    TArray<UObject*> objects;UECustom::UObjectGlobals::GetObjectsOfClass(Class(loader),objects,true);
    if(objects.Num()<0)throw std::runtime_error("Loaded object roster has an invalid size.");
    size_t visitedRows=0;
    for(auto* object:objects) {
        if(!Usable(object))continue;
        const auto path=to_string(object->GetPathName());
        const auto target=to_string(object->GetName());
        if(loader=="raw") {
            auto* table=static_cast<UDataTable*>(object);
            if(table->GetRowMap().Num()<0 || (visitedRows+=table->GetRowMap().Num())>65536)throw std::runtime_error("Row search exceeds 65536 rows; use a smaller loaded data set.");
            for(const auto& [key,rowData]:table->GetRowMap()) {
                const auto row=to_string(key.ToString());
                if(!AssetTemplate::Matches(query,path+" "+row))continue;
                rows.push_back({{"Path",path},{"Key",path+":"+row},{"Name",row},{"Row",row},{"Target",target}});
                if(rows.size()>=100)return rows;
            }continue;
        }
        if(loader=="blueprints" || loader=="players") {
            const auto name=loader=="players"?PlayerName(object):target;
            if(name.empty() || !AssetTemplate::Matches(query,path+" "+name))continue;
            rows.push_back({{"Path",path},{"Key",path},{"Name",name},{"Target",target}});
            if(rows.size()>=100)break;continue;
        }
        const auto internal=Text(object,"InternalName");auto name=Text(object,"Name");
        if(name.empty())name=Text(object,"DisplayName");
        if(!AssetTemplate::Matches(query,path+" "+internal+" "+name))continue;
        rows.push_back({{"Path",path},{"Key",path},{"Name",name},{"InternalName",internal},
            {"CloneProvenance",AssetProvenance::Lookup(object)}});
        if(rows.size()==100)break;
    }
    return rows;
}

namespace {
// Reflection facts that hold for a class's lifetime, gathered once per UClass instead of for every item row.
struct ClassFacts {WeakObjectHandle Class;std::string Ancestors24,Ancestors64,FoldedAncestors64;FProperty* Slot=nullptr;};
const ClassFacts& FactsFor(UClass* type){
    static std::unordered_map<UClass*,ClassFacts> byClass;
    if(byClass.size()>4096)byClass.clear();
    auto& entry=byClass[type];
    if(entry.Class.Get()!=type){
        entry=ClassFacts{};entry.Class.Assign(type);std::size_t depth=0;
        for(UStruct* ancestor=type;ancestor&&depth++<64;ancestor=ancestor->GetSuperStruct()){
            const auto name=" "+to_string(ancestor->GetName());entry.Ancestors64+=name;if(depth<=24)entry.Ancestors24+=name;}
        entry.FoldedAncestors64=QuickDecorations::Fold(entry.Ancestors64);
        entry.Slot=PropertyHelper::GetPropertyByName(type,TEXT("Slot"));
    }
    return entry;
}
UClass* MagicAmmoClass(){
    // A native script class; only a successful lookup is kept, so a later module load is still observed.
    static WeakObjectHandle cached;
    if(auto* found=cached.Get())return static_cast<UClass*>(found);
    auto* type=UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,TEXT("/Script/Dominion.MagicAmmoData"),false);
    if(type)cached.Assign(type);
    return type;
}
}
json NativeItemBadges(UObject* object,const std::string& tags) {
    return {{"PowerLevel",Read(object,"PowerLevel")},
        {"Masterwork",QuickDecorations::Token(tags,"masterwork")||ItemBool(object,{"bIsMasterworkItem","bIsMasterwork","IsMasterwork","bMasterwork","Masterwork"})},
        {"MasterworkType",Read(object,"MasterworkType")},
        {"CategoryIcon",ReferencePath(object,"CategoryClassIcon")}};
}
json NativeLoadoutFields(UObject* object){
    // Runes have their own native ItemData subtype; they are not wearable
    // equipment and need not expose EquipmentData.Slot.
    auto* magicAmmo=MagicAmmoClass();
    if(magicAmmo&&object->IsA(magicAmmo))return {{"NativeSlotVerified",true},{"NativeMagicAmmo",true}};
    auto row=json::object();auto* field=FactsFor(object->GetClassPrivate()).Slot;
    if(!ReflectedContract::Fits(field,object->GetClassPrivate()->GetPropertiesSize())||field->GetArrayDim()!=1)return row;
    UEnum* enumeration=nullptr;int64_t value=0;
    if(auto* p=CastField<FEnumProperty>(field);p&&p->GetUnderlyingProperty()){enumeration=p->GetEnum();value=p->GetUnderlyingProperty()->GetSignedIntPropertyValue(p->ContainerPtrToValuePtr<void>(object));}
    else if(auto* p=CastField<FByteProperty>(field)){enumeration=p->GetEnum().Get();value=p->GetUnsignedIntPropertyValue(p->ContainerPtrToValuePtr<void>(object));}
    if(!enumeration||to_string(enumeration->GetName())!="ELoadoutSlotStrategy")return row;
    auto strategy=to_string(enumeration->GetNameByValue(value).ToString());const auto colon=strategy.rfind("::");if(colon!=strategy.npos)strategy=strategy.substr(colon+2);
    if(strategy.empty()||strategy=="None"||strategy.ends_with("_MAX"))return row;
    row["NativeSlotVerified"]=true;row["SlotStrategy"]=strategy;return row;
}
json DescribeItemWithSource(UObject* object,const ItemSource::Info* knownSource) {
    if(!Usable(object))return nullptr;
    const auto path=to_string(object->GetPathName());
    auto name=Text(object,"Name");if(QuickDecorations::MissingDisplayName(name))name=Text(object,"DisplayName");
    if(QuickDecorations::MissingDisplayName(name))name=QuickDecorations::ReadableAssetName(to_string(object->GetName()));
    const auto provenance=AssetProvenance::Lookup(object);
    const bool runtimeClone=provenance.is_object()&&provenance.value("Kind",std::string{})=="RuneSchemaAssetClone"
        &&provenance.value("Confirmed",false);
    const auto declared=AssetMetadata::Lookup(object);
    const bool cooked=CookedAssets::VerifiedLoadedObject(object);
    std::string cloneReason;
    const bool cloneEligible=AssetMetadata::Allowed(declared,cooked,runtimeClone,
        provenance.is_object()&&provenance.value("Registered",false),QuickDecorations::ModPath(path),
        AssetMetadata::HasInstalledDefinition(object),false,cloneReason);
    const auto tags=ItemTags(object);
    const auto classText=FactsFor(object->GetClassPrivate()).FoldedAncestors64;
    const bool consumable=QuickDecorations::Token(tags,"consumable")||classText.find("consumable")!=std::string::npos;
    const bool quest=QuickDecorations::Token(tags,"quest")||ItemBool(object,{"bIsQuestItem","IsQuestItem","bQuestItem"});
    // Do not infer quality from PowerLevel or a user-editable display name.
    auto row=json{{"Name",name},{"Path",path},{"InternalName",Text(object,"InternalName")},
        {"PersistenceID",Text(object,"PersistenceID")},{"Icon",ItemIconPath(object)},
        {"RuneSchema",runtimeClone||declared.runeSchema.value_or(AssetMetadata::IsManaged(object))},{"RuntimeClone",runtimeClone},
        {"RuneSchemaManaged",runtimeClone||declared.runeSchema.value_or(AssetMetadata::IsManaged(object))},
        {"DeclaredModded",declared.modded.value_or(false)},{"DeclaredCooked",declared.cooked.value_or(false)},
        {"CloneEligible",cloneEligible&&!AssetMetadata::IsIncomplete(object)},{"CloneReason",cloneReason},{"Modded",AssetMetadata::Encode(declared)},
        {"Available",!AssetMetadata::IsIncomplete(object)&&(!runtimeClone||provenance.value("Registered",false))},
        {"Reason",AssetMetadata::IsIncomplete(object)?"Helpy companion files incomplete; grants and cloning blocked until repaired":runtimeClone&&!provenance.value("Registered",false)?"Runtime clone is not registered with the item subsystem":""},
        {"Consumable",consumable},{"QuestItem",quest},{"Tags",tags},
        {"bSoftDeleted",ItemBool(object,{"bSoftDeleted","IsSoftDeleted","bIsSoftDeleted","IsSoftDelete","bIsSoftDelete"})},
        {"Class",to_string(object->GetClassPrivate()->GetPathName())},
        {"Cooked",cooked},{"AppearanceGroup",ItemAppearanceMetadata::Group(object)}};
    row.update(NativeItemBadges(object,tags));row.update(NativeLoadoutFields(object));
    auto source=knownSource?*knownSource:ItemSource::Describe(path,*HelpySourceCache::SharedItemPlan(),*HelpySourceCache::SharedNativePluginRoots(),
        runtimeClone?provenance.value("CreatingMod",std::string{}):std::string{},
        runtimeClone||declared.modded.value_or(false),!runtimeClone&&AssetMetadata::IsManaged(object),AssetMetadata::Owner(object));
    if((source.Group==ItemSource::Kind::Vanilla||source.Group==ItemSource::Kind::Expansion)&&!object->HasAnyFlags(RF_WasLoaded))source.Group=ItemSource::Kind::Unknown;
    row.update(ItemSource::Fields(source));ItemCategory::Repair(row);return row;
}
json DescribeItem(UObject* object){return DescribeItemWithSource(object,nullptr);}
json LoadoutWindow(const std::string& slot,const std::string& query,std::size_t offset){
    if(!LoadoutEligibility::Valid(slot)||query.size()>256)throw std::runtime_error("Invalid native slot search");
    static std::vector<std::string> candidates;static std::string activeSlot,activeQuery,scope,coverage;
    const auto current=SpawnToolRequests::Generation.load();
    const auto currentScope=json::array({current,HelpySourceCache::PublishedCatalogKey()}).dump();
    if(offset==0||scope!=currentScope||activeSlot!=slot||activeQuery!=query){
        auto* itemType=Class("assets");if(!itemType)throw std::runtime_error("Native ItemData is not ready");
        TArray<UObject*> items;UECustom::UObjectGlobals::GetObjectsOfClass(itemType,items,true);
        if(items.Num()<0||items.Num()>32768)throw std::runtime_error("Loaded item roster exceeds the fitting bound");
        std::set<std::string> paths;for(auto* item:items)if(Usable(item))paths.insert(to_string(item->GetPathName()));
        // A frontend/normal play session does not preload every armor ItemData.
        // Enumerate mounted metadata as well; load and verify a bounded slice.
        coverage="Loaded and mounted item definitions";
        try{for(auto& path:RecipeAssetCatalog::MountedPaths(TEXT("ItemData")))paths.insert(std::move(path));}
        catch(...){coverage="Loaded item definitions only; mounted metadata unavailable";if(paths.empty())throw;}
        if(paths.size()>32768)throw std::runtime_error("Mounted fitting roster exceeds its bound");
        candidates.assign(paths.begin(),paths.end());
        activeSlot=slot;activeQuery=query;scope=currentScope;
    }
    if(offset>candidates.size())throw std::runtime_error("Native slot cursor expired; refresh the picker");
    const ItemCatalogFilter::Query match(query);auto rows=json::array();const auto begin=std::chrono::steady_clock::now();size_t scanned=0;
    size_t loaded=0;
    while(offset<candidates.size()&&rows.size()<48&&scanned<512&&loaded<4){
        if(scanned&&std::chrono::steady_clock::now()-begin>std::chrono::microseconds(1800))break;
        const auto& path=candidates[offset++];++scanned;
        auto* item=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,to_wstring(path).c_str(),false);
        if(!Usable(item)){++loaded;try{item=ActorHelper::ResolveObject(to_wstring(path));}catch(...){continue;}}
        auto* type=Class("assets");
        if(!Usable(item)||!type||!item->IsA(type)||!LoadoutEligibility::Matches(NativeLoadoutFields(item),slot))continue;
        auto row=DescribeItem(item);if(!match(row))continue;rows.push_back(std::move(row));
    }
    return {{"Rows",std::move(rows)},{"NextOffset",offset},{"HasMore",offset<candidates.size()},{"Scanned",scanned},{"Coverage",coverage}};
}

namespace {
std::string HelpyBroadItemCategory(UObject* object,const std::string& path,const std::string& name,const std::string& internal,const std::string& tags) {
    const auto classes=object&&object->GetClassPrivate()?FactsFor(object->GetClassPrivate()).Ancestors24:std::string{};
    const auto category=ItemCategory::Classify(path,name,internal,tags,classes);
    return category.empty()?"Misc":category;
}
int HelpyMaxStack(UObject* object) {
    const auto value=Read(object,"MaxStackSize");
    try {if(value.is_number_integer())return std::clamp(value.get<int>(),1,10000);if(value.is_number_unsigned())return std::clamp(static_cast<int>(value.get<unsigned>()),1,10000);if(value.is_number_float())return std::clamp(static_cast<int>(value.get<double>()),1,10000);}catch(...){}
    return 1;
}
std::uint64_t HelpyStableId(const std::string& value) {
    std::uint64_t hash=1469598103934665603ull;
    for(const unsigned char c:value){hash^=c;hash*=1099511628211ull;}return hash;
}
json DescribeItemBasic(UObject* object,const std::string& path,const std::string& name,const std::string& internal,const std::string& tags,const std::string& category) {
    auto persistence=CheapText(object,"PersistenceID");
    auto row=json{{"StableId",HelpyStableId(path)},{"Name",name},{"Path",path},
        {"InternalName",internal},{"PersistenceID",std::move(persistence)},{"Icon",ItemIconPath(object)},
        {"Class",object&&object->GetClassPrivate()?to_string(object->GetClassPrivate()->GetPathName()):std::string{}},
        {"Tags",tags},{"Category",category},{"MaxStackSize",HelpyMaxStack(object)}};
    row.update(NativeItemBadges(object,tags));row.update(NativeLoadoutFields(object));return row;
}
}

std::vector<std::string> IconReferences(UObject* object) {
    std::set<std::string> paths;if(!Usable(object)||!object->GetClassPrivate())return {};
    auto* type=object->GetClassPrivate();size_t visited=0;
    for(auto* field:TFieldRange<FProperty>(type,EFieldIterationFlags::Default)) {
        if(++visited>256)break;const auto name=F2Catalog::Lower(to_string(field->GetName()));
        if(name.find("icon")==name.npos&&name.find("thumbnail")==name.npos&&name.find("brush")==name.npos&&name!="image")continue;
        const auto path=IconReferenceValue(field,object,type->GetPropertiesSize());
        if(!path.empty()){paths.insert(path);HelpyCacheSources::Reference(to_string(object->GetPathName()),path);}
    }
    return {paths.begin(),paths.end()};
}
json ItemMetadata(const std::string& path) {
    auto* item=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,RC::to_generic_string(path).c_str(),false);
    auto* type=UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr,nullptr,TEXT("/Script/Dominion.ItemData"),false);
    if(!Usable(item)||!type||!item->IsA(type))return {{"Path",path},{"Name",QuickDecorations::ReadableAssetName(path)},{"Available",false},{"Reason","Item is not loaded in this session; checked again at delivery."}};
    auto row=DescribeItem(item);row["MaxStackSize"]=HelpyMaxStack(item);
    row["Category"]=HelpyBroadItemCategory(item,path,row.value("Name",std::string{}),row.value("InternalName",std::string{}),row.value("Tags",std::string{}));
    return row;
}
std::string PresentationIcon(UObject* object){return object&&object->GetClassPrivate()&&!object->HasAnyFlags(static_cast<EObjectFlags>(RF_NeedLoad|RF_NeedPostLoad|RF_NeedInitialization|RF_BeginDestroyed|RF_FinishDestroyed))?ItemIconPath(object):std::string{};}
std::string PresentationName(UObject* object){
    if(!object||!object->GetClassPrivate()||object->HasAnyFlags(static_cast<EObjectFlags>(RF_NeedLoad|RF_NeedPostLoad|RF_NeedInitialization|RF_BeginDestroyed|RF_FinishDestroyed)))return {};
    for(const auto* name:{TEXT("DisplayName"),TEXT("Name")}){auto* field=PropertyHelper::GetPropertyByName(object->GetClassPrivate(),name);
        if(ReflectedContract::Fits(field,object->GetClassPrivate()->GetPropertiesSize())&&ReflectedContract::Text(field)){
            const auto text=to_string(PropertyHelper::GetTextAsString(*field->ContainerPtrToValuePtr<FText>(object)));if(!text.empty()&&text.size()<=1024)return text;
        }}return {};
}
namespace {
LearnedItemCatalog::Store LearnedItems;
LearnedItemCatalog::IndexRefresh LearnedIndexRefresh;
struct PriorityItems {std::vector<std::string> Paths;std::unordered_set<std::string> Set;};
// The lookup set is rebuilt with the list, not on every catalogue window.
const PriorityItems& PriorityItemRoster(){
    static uint64_t revision=0,generation=0;static PriorityItems items;
    const auto current=SpawnToolRequests::Generation.load();
    if(revision!=AssetProvenance::Revision()||generation!=current){
        items.Paths=AssetProvenance::LivePaths();items.Set=std::unordered_set<std::string>(items.Paths.begin(),items.Paths.end());
        revision=AssetProvenance::Revision();generation=current;}
    return items;
}
const std::vector<std::string>& PriorityItemPaths(){return PriorityItemRoster().Paths;}
// A json::array(values).dump() scope string, re-serialised only when one of its values changes.
template<class... Values> class ScopeText {
public:
    const std::string& Get(const Values&... values){
        if(!m_ready||m_values!=std::tie(values...)){m_values=std::tuple<Values...>(values...);m_text=json::array({json(values)...}).dump();m_ready=true;}
        return m_text;
    }
private:
    bool m_ready=false;std::tuple<Values...> m_values;std::string m_text;
};
const std::vector<F2Catalog::Candidate>& ContainerItemMetadata(){
    static std::string key;static std::vector<F2Catalog::Candidate> items;
    const auto& snapshot=HelpySourceCache::Current;
    const auto current=snapshot.CatalogKey+(snapshot.Authoritative&&!snapshot.Provisional?":live":":waiting");
    if(key!=current){
        items.clear();
        if(snapshot.Authoritative&&!snapshot.Provisional&&snapshot.ContainerAssets)
            for(const auto& [package,owners]:*snapshot.ContainerAssets)if(!owners.empty())
                if(auto candidate=F2Catalog::MountedItemPackage(package))items.push_back(std::move(*candidate));
        key=current;
    }return items;
}
}
json ItemWindow(const std::string& query,std::size_t offset,std::size_t limit,std::uint64_t startSeed,bool randomOrder,
    const std::string& fieldSet,std::size_t scanBudget,std::uint64_t timeBudgetMicros,bool classIndex,bool refreshMounted) {
    if(limit<1||limit>128)throw std::runtime_error("Catalog window limit must be 1..128 rows.");
    if(query.size()>512)throw std::runtime_error("Catalog query and filter controls exceed 512 characters.");
    if(fieldSet!="BasicRow"&&fieldSet!="Detail")throw std::runtime_error("Unsupported item catalog field projection.");
    scanBudget=std::clamp<std::size_t>(scanBudget,128,8192);timeBudgetMicros=std::clamp<std::uint64_t>(timeBudgetMicros,100,5000);
    // The game-thread budget covers the whole slice, including roster refreshes below.
    const auto sliceStart=std::chrono::steady_clock::now();
    json rows=json::array();ItemSearchExpression::Expression queryTokens;std::string categoryFilter,slotFilter,searchQuery=query;
    constexpr std::string_view slotPrefix="__helpyslot:";
    if(searchQuery.starts_with(slotPrefix)){const auto split=searchQuery.find(' ');slotFilter=searchQuery.substr(slotPrefix.size(),split==std::string::npos?std::string::npos:split-slotPrefix.size());if(!LoadoutEligibility::Valid(slotFilter))throw std::runtime_error("Invalid native loadout slot filter");searchQuery=split==std::string::npos?std::string{}:searchQuery.substr(split+1);}
    const auto sourceFilter=ItemSource::TakeFilter(searchQuery);
    const auto providerFilter=ItemSource::TakeProvider(searchQuery);
    const ItemSource::ProviderMatcher providerMatch(providerFilter);
    // Shared immutable copies: rebuilt only when the plan or the published manifest changes, not per window.
    const auto sharedPlan=HelpySourceCache::SharedItemPlan();const auto sharedPlugins=HelpySourceCache::SharedNativePluginRoots();
    const auto& sourcePlan=*sharedPlan;const auto& nativePlugins=*sharedPlugins;
    // Mounted rows cache their source decision for one plan/manifest pair. The previous pair is
    // held, so a new pair can never reuse an old address and alias a stale epoch.
    static std::shared_ptr<const HelpyCacheSources::Plan> epochPlan;static std::shared_ptr<const std::set<std::string>> epochPlugins;static std::uint64_t sourceEpoch=0;
    if(epochPlan!=sharedPlan||epochPlugins!=sharedPlugins){epochPlan=sharedPlan;epochPlugins=sharedPlugins;++sourceEpoch;}
    constexpr std::string_view categoryPrefix="__helpycat:";
    if(searchQuery.starts_with(categoryPrefix)){const auto split=searchQuery.find(' ');categoryFilter=HelpyCacheSources::Lower(searchQuery.substr(categoryPrefix.size(),split==std::string::npos?std::string::npos:split-categoryPrefix.size()));searchQuery=split==std::string::npos?std::string{}:searchQuery.substr(split+1);}
    const auto familyFilter=ItemFamily::TakeFilter(searchQuery);
    if(searchQuery.size()>256)throw std::runtime_error("Catalog search text exceeds 256 characters.");
    // Same boolean syntax and lowercase normalization as Helpy (ItemCatalogFilter::Query).
    queryTokens=ItemSearchExpression::Expression::Parse(searchQuery,[](std::string word){return HelpyCacheSources::Lower(std::move(word));});
    const auto matchesFolded=[&](std::string_view text){return queryTokens.Matches(text);};
    auto* itemType=Class("assets");if(!itemType)throw std::runtime_error("ItemData class is not ready.");
    const auto objectCount=FUObjectArray::GetNumElements();
    if(objectCount<0||objectCount>4'000'000)throw std::runtime_error("Global object roster exceeds the safe catalog bound.");
    static std::string mountedScope;static bool mountedReady=false;static std::vector<CookedAssets::Record> mountedItems;
    struct MountedHint {std::string Name,Search;ItemSource::Info Source;std::uint64_t SourceEpoch=0;WeakObjectHandle Object;};
    static std::vector<std::optional<MountedHint>> mountedHints;
    static std::chrono::steady_clock::time_point nextMetadataRefresh{};
    const auto now=std::chrono::steady_clock::now();
    const auto generation=SpawnToolRequests::Generation.load();
    // A verified content census change may reflect a newly mounted package.
    // Re-query live ItemData metadata once for that scope, not on every poll or
    // thumbnail update. This observes mounts; it does not mount/re-register them.
    static ScopeText<std::uint64_t,std::string,bool,bool> metadataScopeText;
    const auto& metadataScope=metadataScopeText.Get(generation,HelpySourceCache::PublishedCatalogKey(),HelpySourceCache::Current.Authoritative,HelpySourceCache::Current.Provisional);
    if(mountedScope!=metadataScope||((refreshMounted||!mountedReady)&&now>=nextMetadataRefresh)) {
        nextMetadataRefresh=now+(mountedReady?std::chrono::seconds(30):std::chrono::seconds(2));
        if(mountedScope!=metadataScope){mountedScope=metadataScope;mountedReady=false;mountedItems.clear();}
        bool classMetadataReady=false;
        try {
            // Ask the native registry for ItemData (including subclasses),
            // rather than copying/filtering every art/texture/world record.
            // This is metadata only: do not bulk-load the returned items.
            auto paths=RecipeAssetCatalog::MountedPaths(TEXT("ItemData"));
            if(paths.empty())throw std::runtime_error("Native ItemData metadata is not ready");
            std::vector<CookedAssets::Record> discovered;discovered.reserve(paths.size());
            for(auto& path:paths){const auto split=path.rfind('.');const auto name=path.substr(split==path.npos?0:split+1);
                discovered.push_back({std::move(path),name,"/Script/Dominion.ItemData"});}
            mountedItems=std::move(discovered);mountedScope=metadataScope;mountedReady=classMetadataReady=true;
        }catch(const std::exception& error){PS::Log<RC::LogLevel::Verbose>(STR("Item class metadata unavailable; using the bounded catalogue fallback: {}\n"),PS::ToWideSafe(error.what()));}
        if(!classMetadataReady&&CookedAssets::TryEnsure()) {
            std::vector<CookedAssets::Record> discovered;
            for(const auto& record:CookedAssets::MetadataSnapshot()) {
                const auto hint=F2Catalog::MountedCandidate(record.path,record.name,record.type);
                if(hint&&hint->kind==F2Catalog::Kind::Item)discovered.push_back(record);
            }
            mountedItems=std::move(discovered);mountedScope=metadataScope;mountedReady=true;
        }
        // A populated native registry may still omit an enabled mod's packages.
        std::unordered_set<std::string> known;for(const auto& record:mountedItems)known.insert(F2Catalog::Lower(record.path));
        for(const auto& candidate:ContainerItemMetadata())if(known.insert(F2Catalog::Lower(candidate.path)).second)
            mountedItems.push_back({candidate.path,candidate.name,{}});
        // Keep the name/search cache when the refreshed roster is unchanged (the usual 30 s case).
        static std::vector<std::string> hintedPaths;
        const bool sameRoster=hintedPaths.size()==mountedItems.size()&&mountedHints.size()==mountedItems.size()
            &&std::equal(hintedPaths.begin(),hintedPaths.end(),mountedItems.begin(),[](const auto& path,const auto& record){return path==record.path;});
        if(!sameRoster){
            mountedHints.clear();mountedHints.resize(mountedItems.size());
            hintedPaths.clear();hintedPaths.reserve(mountedItems.size());
            for(const auto& record:mountedItems)hintedPaths.push_back(record.path);
        }
        if(!mountedReady)nextMetadataRefresh=now+std::chrono::seconds(2);
    }
    const bool mountedFirst=!queryTokens.Empty()||!familyFilter.empty()||!providerFilter.empty();
    static const std::vector<std::string> noPriority;
    static const std::unordered_set<std::string> noPrioritySet;
    const auto* priorityRoster=mountedFirst?nullptr:&PriorityItemRoster();
    const auto& priorityPaths=priorityRoster?priorityRoster->Paths:noPriority;
    const auto& prioritySet=priorityRoster?priorityRoster->Set:noPrioritySet;
    static std::string indexedScope;static std::vector<WeakObjectHandle> indexedItems;
    // Each indexed item's search row, worked out on first use and kept for the scope. The scope already covers the
    // content generation, catalogue key and provenance revision, so path, names, tags, category and source hold.
    struct LoadedHint {std::string Path,Internal,Name,Tags,Category,FoldedCategory,Search;ItemSource::Info Source;WeakObjectHandle Object;};
    static std::vector<std::optional<LoadedHint>> indexedHints;
    static std::unordered_map<std::string,WeakObjectHandle> indexedPaths;
    static std::chrono::steady_clock::time_point nextLoadedRefresh{};
    const bool useClassIndex=classIndex&&FUObjectHashTables::IsAvailable();
    if(useClassIndex){
        static ScopeText<std::uint64_t,std::string,std::uint64_t> indexedScopeText;
        const auto& scope=indexedScopeText.Get(generation,HelpySourceCache::Current.CatalogKey,AssetProvenance::Revision());
        if(scope!=indexedScope||(mountedFirst&&offset==0&&now>=nextLoadedRefresh)){
            nextLoadedRefresh=now+std::chrono::seconds(2);
            TArray<UObject*> items;UECustom::UObjectGlobals::GetObjectsOfClass(itemType,items,true);
            if(items.Num()<0||items.Num()>AlphabeticalItemCatalog::Cache::MaxRows)throw std::runtime_error("Native item class index exceeds its safe bound");
            // Same scope and the same live objects: skip rebuilding a path string for every loaded item.
            // A weak handle that no longer resolves to the listed object (including a reused address) forces a rebuild.
            static std::vector<UObject*> indexedRaw;
            bool unchanged=scope==indexedScope&&static_cast<std::size_t>(items.Num())==indexedRaw.size();
            for(int32 index=0;unchanged&&index<items.Num();++index)unchanged=items[index]==indexedRaw[static_cast<std::size_t>(index)];
            if(unchanged){
                std::size_t usable=0;
                for(auto* item:items)if(Usable(item)){
                    if(usable>=indexedItems.size()||indexedItems[usable].Get()!=item){unchanged=false;break;}
                    ++usable;
                }
                unchanged=unchanged&&usable==indexedItems.size();
            }
            if(!unchanged){
                indexedRaw.clear();indexedRaw.reserve(static_cast<std::size_t>(items.Num()));for(auto* item:items)indexedRaw.push_back(item);
                indexedItems.clear();indexedItems.reserve(items.Num());indexedPaths.clear();indexedHints.clear();
                for(auto* item:items)if(Usable(item)){indexedItems.emplace_back(item);indexedPaths.emplace(to_string(item->GetPathName()),indexedItems.back());}
            }
            indexedScope=scope;
        }
    }
    // Use the public class hash only when available. Hosts without it keep
    // the original time-bounded object-array walk, not a synchronous fallback.
    const ItemCatalogLayout layout{{priorityPaths.size(),useClassIndex?indexedItems.size():static_cast<std::size_t>(objectCount),mountedItems.size()}};
    const auto total=layout.Total();
    if(!total){
        if(mountedFirst)LearnedIndexRefresh.SearchSlice(std::chrono::steady_clock::now(),false);
        return {{"Rows",std::move(rows)},{"NextOffset",0},{"Start",0},{"HasMore",false},{"Scanned",0},{"MountedMetadataReady",mountedReady}};
    }
    const std::size_t start=randomOrder?static_cast<std::size_t>(startSeed%total):0;
    std::size_t visited=std::min(offset,total),scanned=0;const auto begin=sliceStart;
    while(visited<total&&rows.size()<limit&&scanned<scanBudget) {
        if(scanned>0&&std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-begin).count()>=static_cast<long long>(timeBudgetMicros))break;
        const std::size_t index=randomOrder?(start+visited)%total:visited;
        const auto [segment,localIndex]=layout.At(index,mountedFirst);
        UObject* object=nullptr;
        ++visited;++scanned;
        if(segment==2) {
            const auto& record=mountedItems[localIndex];
            auto& cachedHint=mountedHints[localIndex];
            // Name and search text depend only on the path; the source decision on the plan/manifest epoch.
            if(!cachedHint){
                auto name=QuickDecorations::ReadableAssetName(record.path);
                auto searchable=ItemCatalogFilter::FoldSearch(record.path+" "+name+" "+record.type,record.path.size());
                cachedHint.emplace();cachedHint->Name=std::move(name);cachedHint->Search=std::move(searchable);
            }
            const auto mountedSource=[&]()->const ItemSource::Info&{
                if(cachedHint->SourceEpoch!=sourceEpoch){cachedHint->Source=ItemSource::Describe(record.path,sourcePlan,nativePlugins);cachedHint->SourceEpoch=sourceEpoch;}
                return cachedHint->Source;
            };
            if(mountedFirst){
                if(!matchesFolded(cachedHint->Search)||!ItemFamily::Matches(familyFilter,cachedHint->Name))continue;
                if(!providerMatch.Matches(sourceFilter,mountedSource()))continue;
            }
            // A live object found earlier is reused while its weak handle still resolves and it stays usable;
            // otherwise (never found, unloaded, destroyed) the path is looked up again, as every slice did before.
            object=cachedHint->Object.Get();
            if(!Usable(object)){
                object=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,RC::to_generic_string(record.path).c_str(),false);
                if(Usable(object))cachedHint->Object.Assign(object);else cachedHint->Object.Reset();
            }
            if(Usable(object)){
                const auto captured=indexedPaths.find(record.path);
                // Loading after the class snapshot must not make an item disappear from both slices.
                if(!mountedFirst&&(prioritySet.contains(record.path)||!useClassIndex||(captured!=indexedPaths.end()&&captured->second.Get()==object)))continue;
            }else{
            const auto& name=cachedHint->Name;
            const auto category=HelpyBroadItemCategory(nullptr,record.path,name,{},record.type);
            if(!categoryFilter.empty()&&HelpyCacheSources::Lower(category)!=categoryFilter)continue;
            const auto& source=mountedSource();
            if(!providerMatch.Matches(sourceFilter,source)||!ItemFamily::Matches(familyFilter,name))continue;
            auto entry=json{{"StableId",HelpyStableId(record.path)},{"Path",record.path},{"Name",name},{"Class",record.type},{"Category",category},
                {"Cooked",true},{"Mounted",true},{"Loaded",false},{"Available",true},{"Reason","Mounted ItemData candidate; native fields and inventory compatibility are checked when loaded"}};
            entry.update(ItemSource::Fields(source));
            if(!slotFilter.empty()&&!LoadoutEligibility::Matches(entry,slotFilter))continue;
            rows.push_back(std::move(entry));
            continue;
            }
        }
        if(segment==0)object=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,RC::to_generic_string(priorityPaths[localIndex]).c_str(),false);
        else if(segment==1){if(useClassIndex)object=indexedItems[localIndex].Get();
            else{auto* slot=FUObjectArray::IndexToObject(static_cast<int32>(localIndex));object=slot?slot->GetUObject():nullptr;}}
        if(!Usable(object)||!object->IsA(itemType))continue;
        // An indexed row's hint is keyed by the weak handle of the object it described, so a
        // cached row needs no path rebuild; a reused slot or replaced object misses and is described again.
        std::optional<LoadedHint>* slot=nullptr;const LoadedHint* cached=nullptr;
        if(segment==1&&useClassIndex){
            if(indexedHints.size()!=indexedItems.size())indexedHints.assign(indexedItems.size(),std::nullopt);
            slot=&indexedHints[localIndex];
            if(*slot&&(*slot)->Object.Get()==object)cached=&**slot;
        }
        std::string freshPath;
        if(!cached){freshPath=to_string(object->GetPathName());if(freshPath.empty())continue;}
        const auto& path=cached?cached->Path:freshPath;
        if(segment==1&&prioritySet.contains(path))continue;
        const auto describe=[&](LoadedHint& hint){
            hint.Object.Assign(object);hint.Path=path;hint.Internal=CheapText(object,"InternalName");hint.Name=CachedItemName(object);hint.Tags=ItemTags(object);
            hint.Category=HelpyBroadItemCategory(object,path,hint.Name,hint.Internal,hint.Tags);hint.FoldedCategory=HelpyCacheSources::Lower(hint.Category);
            hint.Search=ItemCatalogFilter::FoldSearch(path+" "+hint.Internal+" "+hint.Name+" "+CheapText(object,"PersistenceID")+" "+hint.Tags+" "+hint.Category+" "+to_string(object->GetClassPrivate()->GetName()),path.size());
            const auto provenance=AssetProvenance::Lookup(object);const auto declared=AssetMetadata::Lookup(object);
            const bool runtimeClone=provenance.is_object()&&provenance.value("Confirmed",false);
            hint.Source=ItemSource::Describe(path,sourcePlan,nativePlugins,
                runtimeClone?provenance.value("CreatingMod",std::string{}):std::string{},
                declared.modded.value_or(false)||runtimeClone,!runtimeClone&&AssetMetadata::IsManaged(object),AssetMetadata::Owner(object));
            if((hint.Source.Group==ItemSource::Kind::Vanilla||hint.Source.Group==ItemSource::Kind::Expansion)&&!object->HasAnyFlags(RF_WasLoaded))hint.Source.Group=ItemSource::Kind::Unknown;
        };
        LoadedHint computed;const LoadedHint* hint=cached;
        if(!hint){
            if(slot){LoadedHint fresh;describe(fresh);*slot=std::move(fresh);hint=&**slot;}
            else{describe(computed);hint=&computed;}
        }
        const auto& internal=hint->Internal;const auto& name=hint->Name;const auto& tags=hint->Tags;const auto& broadCategory=hint->Category;
        if(!categoryFilter.empty()&&hint->FoldedCategory!=categoryFilter)continue;
        if(!queryTokens.Empty()&&!matchesFolded(hint->Search))continue;
        const auto& source=hint->Source;
        if(!providerMatch.Matches(sourceFilter,source)||!ItemFamily::Matches(familyFilter,name))continue;
        // Reuse this slice's source decision: copying the full mount/owner
        // census again for every schema clone made large mod lists expensive.
        auto entry=fieldSet=="Detail"||segment==0?DescribeItemWithSource(object,&source):DescribeItemBasic(object,path,name,internal,tags,broadCategory);
        if(entry.is_object()){entry["StableId"]=HelpyStableId(path);entry["Category"]=broadCategory;entry.update(ItemSource::Fields(source));if(slotFilter.empty()||LoadoutEligibility::Matches(entry,slotFilter))rows.push_back(std::move(entry));}
    }
    if(mountedFirst){
        LearnedIndexRefresh.SearchSlice(std::chrono::steady_clock::now(),visited<total);
        if(!rows.empty())LearnedItems.Observe(HelpySourceCache::Directory(false),HelpySourceCache::Current,CacheBundleStore::Locale(),rows);
    }
    return {{"Rows",std::move(rows)},{"NextOffset",visited},{"Start",start},{"HasMore",visited<total},
        {"Scanned",scanned},{"BudgetExhausted",visited<total&&scanned>=scanBudget},{"FieldSet",fieldSet},{"MountedMetadataReady",mountedReady}};
}

json RefreshItemMetadata(const std::string& path){
    if(!F2Catalog::ValidObjectPath(path))throw std::runtime_error("Invalid item path");
    auto* object=ActorHelper::ResolveObject(RC::to_generic_string(path));
    auto* type=Class("assets");
    if(!Usable(object)||!type||!object->IsA(type)||to_string(object->GetPathName())!=path)
        throw std::runtime_error("The selected ItemData did not resolve in this game");
    auto row=ItemMetadata(path);
    if(!row.value("Available",true))throw std::runtime_error("The selected ItemData is unavailable");
    return row;
}

namespace {
PersistentItemCatalog::Store ItemManifest;PagedItemCatalog::Store ItemPages,ItemPreviewPages;CacheBundleItems::Store BundleItems;
std::atomic<bool> ImportedCacheChanged=false;bool ItemRefreshPending=false,ItemRefreshPumping=false;HelpyBrowsePolicy::Policy BrowsePolicy;
void ReportLearnedItemWrites(bool shutdown=false){
    static std::string lastError;
    static size_t reportedDrops=0;
    static std::chrono::steady_clock::time_point nextReport{};
    if(LearnedItems.Error.empty())lastError.clear();
    const bool failed=!LearnedItems.Error.empty()&&LearnedItems.Error!=lastError;
    const bool dropped=LearnedItems.Dropped>reportedDrops;
    const auto now=std::chrono::steady_clock::now();
    if((!failed&&!dropped)||(!shutdown&&now<nextReport))return;
    if(failed){
        CodedLog<LogLevel::Warning>(Diagnostics::Id::CachePublish,STR("Learned item cache write failed: {}\n"),ToWideSafe(LearnedItems.Error));
        lastError=LearnedItems.Error;
    }
    if(dropped){
        CodedLog<LogLevel::Warning>(Diagnostics::Id::CachePartial,STR("Learned item cache did not save {} queued observations. Search again to rediscover them.\n"),LearnedItems.Dropped-reportedDrops);
        reportedDrops=LearnedItems.Dropped;
    }
    nextReport=now+std::chrono::minutes(1);
}
}
void RememberRefreshedItem(const json& row){
    LearnedItems.Observe(HelpySourceCache::Directory(false),HelpySourceCache::Current,CacheBundleStore::Locale(),json::array({row}));
}
HelpyBrowsePolicy::Policy ItemBrowsePolicy() noexcept {return BrowsePolicy;}
void NotifyImportedCache() noexcept {ImportedCacheChanged.store(true);}
void ShutdownItemCatalog() noexcept {
    ItemRefreshPending=false;
    LearnedItems.Shutdown();
    LearnedIndexRefresh={};
    try{ReportLearnedItemWrites(true);}catch(...){}
    BundleItems.Shutdown();ItemPreviewPages.Shutdown();ItemPages.Shutdown();ItemManifest.Shutdown();
}
bool HasPendingLearnedItems(){return LearnedItems.HasWork()||LearnedIndexRefresh.Ready(std::chrono::steady_clock::now(),false);}
void PumpItemCatalog(bool passiveRefresh){
    const auto now=std::chrono::steady_clock::now();
    if(LearnedItems.Flush())LearnedIndexRefresh.Committed(now);
    if(LearnedIndexRefresh.Take(now,LearnedItems.HasWork()))BundleItems.Invalidate();
    ReportLearnedItemWrites();
    if(!passiveRefresh||!ItemRefreshPending||!BrowsePolicy.PassiveRefresh)return;
    static auto next=std::chrono::steady_clock::time_point{};
    if(now<next)return;next=now+std::chrono::milliseconds(50);
    ItemRefreshPumping=true;
    struct ResetPump{~ResetPump(){ItemRefreshPumping=false;}} reset;
    try{(void)AlphabeticalItemWindow("","",1,"BasicRow",BrowsePolicy);}catch(...){ItemRefreshPending=false;}
}
namespace {
// Game-first browsing reads only the rows of the requested window from the game: the saved catalogue gives
// the order, then each row present in this session is refreshed from its live ItemData. Only fields the
// row already carries are updated, so the reply keeps its BasicRow shape. Rows not loaded keep their saved
// values and are still validated live when used.
thread_local bool GameFirstWindow=false;
json LiveWindowRows(json page){
    if(!page.contains("Rows")||!page["Rows"].is_array())return page;
    std::size_t live=0;
    const auto begin=std::chrono::steady_clock::now();
    for(auto& row:page["Rows"]){
        if(live&&std::chrono::steady_clock::now()-begin>std::chrono::microseconds(1800))break;
        if(!row.is_object()||row.value("RuntimeClone",false))continue;
        const auto path=row.value("Path",std::string{});if(path.empty())continue;
        try{
            const auto fresh=ItemMetadata(path);if(!fresh.value("Available",true))continue;
            for(const auto& [key,value]:fresh.items())if(key!="Path"&&row.contains(key))row[key]=value;
            ++live;
        }catch(...){}
    }
    page["LiveRows"]=live;
    return page;
}
}
json AlphabeticalItemWindow(const std::string& query,const std::string& cursor,std::size_t limit,const std::string& fieldSet,HelpyBrowsePolicy::Policy policy){
    if(fieldSet!="BasicRow"&&fieldSet!="Detail")throw std::runtime_error("Unsupported item catalog field projection.");
    const auto focused=[&](size_t offset){
        auto page=ItemWindow(query,offset,limit,0,false,fieldSet,4096,1800,true,offset==0);
        page["NextCursor"]="F:"+std::to_string(page.value("NextOffset",size_t{}));page["AlphabeticalReady"]=true;
        page["PopulationStage"]="searching-live-items";page["PopulationDone"]=page.value("NextOffset",size_t{});page["CacheHit"]=false;
        page["Coverage"]="Bounded mounted-item check; discoveries are queued for the persistent cache.";return page;
    };
    if(!query.empty()&&cursor.starts_with("F:")){
        size_t offset=0;const auto text=std::string_view(cursor).substr(2);const auto [end,error]=std::from_chars(text.data(),text.data()+text.size(),offset);
        if(text.empty()||error!=std::errc{}||end!=text.data()+text.size())throw std::runtime_error("Invalid focused item search cursor");return focused(offset);
    }
    if(!ItemRefreshPumping&&fieldSet=="BasicRow"&&!GameFirstWindow){
        static bool reported=false;
        if(!reported||BrowsePolicy!=policy){CodedLog<LogLevel::Normal>(Diagnostics::Id::CacheLoadPolicy,STR("Helpy item browsing: {} first; passive refresh {}.\n"),policy.CacheFirst?STR("cache"):STR("game"),policy.PassiveRefresh?STR("enabled"):STR("disabled"));reported=true;}
        BrowsePolicy=policy;
    }
    if(!policy.CacheFirst&&fieldSet=="BasicRow"&&!ItemRefreshPumping&&!GameFirstWindow){
        if(!query.empty()){auto live=focused(0);live["Reset"]=true;return live;}
        GameFirstWindow=true;struct Reset{~Reset(){GameFirstWindow=false;}} reset;
        auto ordered=policy;ordered.CacheFirst=true;
        return LiveWindowRows(AlphabeticalItemWindow(query,cursor,limit,fieldSet,ordered));
    }
    if(ImportedCacheChanged.exchange(false))BundleItems.Invalidate();
    // Two consumers must not evict each other's in-progress source snapshot.
    static auto basicCache=std::make_unique<AlphabeticalItemCatalog::Cache>();
    static AlphabeticalItemCatalog::Cache detailCache;static std::string basicScope;
    // Authored runtime items change independently of mounted content. Their
    // exact live path list invalidates this index without chasing transient
    // UObject counts (which change constantly while a menu is open).
    const ItemCatalogFilter::Query filter(query);
    static std::string pathScope,pathDigest;static std::vector<std::string> paths;
    static ScopeText<std::uint64_t,std::uint64_t,std::string,bool> rosterScopeText;
    const auto& rosterScope=rosterScopeText.Get(SpawnToolRequests::Generation.load(),AssetProvenance::Revision(),HelpySourceCache::Current.CatalogKey,HelpySourceCache::Current.Provisional);
    if(pathScope!=rosterScope){paths=PriorityItemPaths();for(const auto& candidate:ContainerItemMetadata())paths.push_back(candidate.path);
        std::sort(paths.begin(),paths.end());paths.erase(std::unique(paths.begin(),paths.end()),paths.end());pathDigest=CacheBundleIO::Hash(json(paths).dump());pathScope=rosterScope;}
    const auto published=HelpySourceCache::ClientStatus();
    const auto sharedProviders=HelpySourceCache::SharedNativePluginRoots();const auto& pageProviders=*sharedProviders;
    const auto fingerprint=fieldSet=="BasicRow"?published.CatalogKey:HelpySourceCache::PublishedFingerprint();
    static ScopeText<std::uint64_t,std::string,std::string,std::string,bool> windowScopeText;
    const auto scope=windowScopeText.Get(SpawnToolRequests::Generation.load(),fingerprint,pathDigest,fieldSet,policy.CacheFirst);
    static FocusedItemQuery::Misses cacheMisses;
    wchar_t localeName[LOCALE_NAME_MAX_LENGTH]{};GetUserDefaultLocaleName(localeName,LOCALE_NAME_MAX_LENGTH);
    const auto language=to_string(RC::StringType(localeName));
    const auto manifest=HelpySourceCache::Directory(false).parent_path()/"item-catalogues"/"native-items.json";
    std::optional<json> bundled;
    if(fieldSet=="BasicRow"&&!ItemRefreshPumping)bundled=BundleItems.Lookup(HelpySourceCache::Directory(false),HostServices::ModDirectory(),HelpySourceCache::Current,language,query,cursor,limit);
    static FocusedItemQuery::Misses bundleMisses;
    if(bundled&&bundleMisses.NeedsLive(scope,query,*bundled)){
        auto live=focused(0);live["Reset"]=true;return live;
    }
    const auto awaitingBundle=[&](){return json{{"Rows",json::array()},{"HasMore",true},{"NextCursor",cursor},{"AlphabeticalReady",false},{"PopulationStage","filtering-cache"},{"Coverage","Searching imported references on a file worker; existing results remain visible"}};};
    const auto decorateSaved=[](json page){
        const auto plan=HelpySourceCache::SharedItemPlan();const auto nativePlugins=HelpySourceCache::SharedNativePluginRoots();
        for(auto& row:page["Rows"]){
            if(!row.is_object()||row.value("RuntimeClone",false))continue;
            const auto source=ItemSource::Reattribute(row,*plan,*nativePlugins);
            row.update(ItemSource::Fields(source));
        }return page;
    };
    const auto bundlePage=[&](bool checking){
        static std::string lastFallback;
        const auto fallbackScope=std::to_string(SpawnToolRequests::Generation.load())+fingerprint;
        if(!policy.CacheFirst&&lastFallback!=fallbackScope){CodedLog<LogLevel::Normal>(Diagnostics::Id::CacheFallback,STR("Helpy is displaying cached references while the requested live item page is unavailable. Gameplay still requires live validation.\n"));lastFallback=fallbackScope;}
        auto page=std::move(*bundled);checking=checking||published.CheckingChanges;
        page["CachePreview"]=checking;page["CheckingChanges"]=checking;
        if(!checking)page["PopulationStage"]="cached-items";
        return decorateSaved(std::move(page));
    };
    if(fieldSet=="BasicRow"&&policy.CacheFirst&&!policy.PassiveRefresh&&bundled){ItemRefreshPending=false;return bundlePage(false);}
    if(fieldSet=="BasicRow"&&(!published.Ready||!published.Authoritative)){
        ItemRefreshPending=false;
        if(bundled)return bundlePage(true);
        if(auto page=ItemPreviewPages.Preview(manifest,language,query,cursor,limit,pageProviders))return decorateSaved(std::move(*page));
        return {{"Rows",json::array()},{"HasMore",true},{"NextCursor",cursor},{"AlphabeticalReady",false},{"PopulationStage","checking-cache"},{"Coverage","No compatible saved presentation cache; waiting for mounted content verification"}};
    }
    std::string diskScope;static uint64_t waiting=0;
    if(fieldSet=="BasicRow"){
        if(basicScope!=scope){basicScope=scope;basicCache=std::make_unique<AlphabeticalItemCatalog::Cache>();basicCache->Scope(scope);ItemManifest.ResetScope();}
        // Strict reusable pages require the authoritative source census;
        // presentation previews above remain explicitly provisional.
        if(!published.Ready||!published.Authoritative)return {{"Rows",json::array()},{"HasMore",true},{"NextCursor","W:"+std::to_string(++waiting)},{"AlphabeticalReady",false},{"PopulationStage","checking-cache"},{"Coverage","Waiting for mounted content verification"}};
        diskScope=PersistentItemCatalog::DiskScope(json{{"CatalogKey",published.CatalogKey}},pathDigest,language);
        const auto legacyScope=json::array({"item-browse-v1",published.Key,paths,language}).dump();
        if(policy.CacheFirst)if(auto page=ItemPages.Lookup(manifest,diskScope,query,cursor,limit,false,{},pageProviders)){
            ItemRefreshPending=!page->value("AlphabeticalReady",false)&&policy.PassiveRefresh;
            // A verified read is still asynchronous. Keep the old presentation
            // page visible while the strict scope check runs on its worker.
            if(!ItemRefreshPumping&&!page->value("AlphabeticalReady",false))
                if(bundled)return bundlePage(true);
            if(!ItemRefreshPumping&&!page->value("AlphabeticalReady",false))
                if(auto preview=ItemPreviewPages.Preview(manifest,language,query,cursor,limit,pageProviders))return decorateSaved(std::move(*preview));
            (*page)["CheckingChanges"]=published.CheckingChanges;
            // Shared immutable copies; the captured pointers keep them alive for a deferred repair.
            const auto plan=HelpySourceCache::SharedItemPlan();const auto nativePlugins=HelpySourceCache::SharedNativePluginRoots();
            const auto repair=[plan,nativePlugins](json& row){
                if(!row.is_object()||row.value("RuntimeClone",false))return false;
                const auto info=ItemSource::Reattribute(row,*plan,*nativePlugins);
                const auto fields=ItemSource::Fields(info);bool changed=false;
                for(const auto& [key,value]:fields.items())if(!row.contains(key)||row[key]!=value){row[key]=value;changed=true;}return changed;
            };
            if((*page).value("AlphabeticalReady",false))ItemManifest.Repair(manifest,diskScope,repair,json(pageProviders).dump());
            if(bundled)return bundlePage(!page->value("AlphabeticalReady",false));
            for(auto& row:(*page)["Rows"])repair(row);
            if(!ItemRefreshPumping&&(*page)["Rows"].empty()&&!query.empty()&&BundleItems.Awaiting())return awaitingBundle();
            if(cacheMisses.NeedsLive(scope,query,*page)){auto live=focused(0);live["Reset"]=true;return live;}return *page;
        }
        if(policy.CacheFirst&&!ItemManifest.Restore(manifest,diskScope,basicCache,legacyScope)){
            ItemRefreshPending=policy.PassiveRefresh;
            if(bundled)return bundlePage(true);
            if(!ItemRefreshPumping)if(auto preview=ItemPreviewPages.Preview(manifest,language,query,cursor,limit,pageProviders))return decorateSaved(std::move(*preview));
            return {{"Rows",json::array()},{"HasMore",true},{"NextCursor","W:"+std::to_string(++waiting)},{"AlphabeticalReady",false},{"PopulationStage","reading-catalogue"},{"Coverage","Reading saved item manifest"}};
        }
    }
    auto& cache=fieldSet=="Detail"?detailCache:*basicCache;
    if(fieldSet=="Detail")cache.Scope(scope);
    auto result=cache.ReadRecovering(json::array({query,fieldSet}).dump(),cursor,limit,[&](size_t offset){
        return ItemWindow({},offset,128,0,false,fieldSet,ItemRefreshPumping?512:4096,ItemRefreshPumping?500:1800,true);
    },filter);
    if(fieldSet=="BasicRow"){
        ItemRefreshPending=!cache.Ready();ItemManifest.Persist(manifest,diskScope,cache);
        // A genuine content-scope change must not turn a usable saved page
        // into a blank discovery screen. Continue bounded native slices on
        // idle game-thread ticks, then replace this presentation in place.
        if(ItemRefreshPending&&!ItemRefreshPumping)
            if(bundled)return bundlePage(true);
        if(ItemRefreshPending&&!ItemRefreshPumping)
            if(auto preview=ItemPreviewPages.Preview(manifest,language,query,cursor,limit,pageProviders)){
                (*preview)["Coverage"]="Saved presentation cache; mounted content changed. Refreshing the catalogue in bounded background slices; gameplay actions remain live-validated.";
                (*preview)["RefreshScanned"]=result.value("Scanned",size_t{});return decorateSaved(std::move(*preview));
            }
    }
    result["PopulationStage"]=cache.Ready()?"items-ready":"discovering-items";
    result["CheckingChanges"]=published.CheckingChanges;
    if(fieldSet=="BasicRow"&&!cache.Ready()&&!ItemPages.Failure.empty())result["Coverage"]="Saved catalogue not reusable: "+ItemPages.Failure+". Rebuilding presentation data; gameplay remains live-validated.";
    if(bundled&&policy.UseBundle(cache.Ready(),result["Rows"].empty()))return bundlePage(!cache.Ready());
    if(fieldSet=="BasicRow"&&!ItemRefreshPumping&&result["Rows"].empty()&&!query.empty()&&BundleItems.Awaiting())return awaitingBundle();
    if(fieldSet=="BasicRow"&&cacheMisses.NeedsLive(scope,query,result)){auto live=focused(0);live["Reset"]=true;return live;}
    return result;
}
json ItemRoster() {
    json rows=json::array();
    auto* itemType=Class("assets");if(!itemType)throw std::runtime_error("ItemData class is not ready.");
    TArray<UObject*> objects;UECustom::UObjectGlobals::GetObjectsOfClass(itemType,objects,true);
    if(objects.Num()<0)throw std::runtime_error("Loaded item roster has an invalid size.");
    std::set<std::string> paths;
    for(auto* object:objects) {
        if(!Usable(object))continue;
        const auto path=to_string(object->GetPathName());
        if(!paths.insert(path).second)continue;
        auto entry=DescribeItem(object);
        if(!entry.is_object())continue;
        if(entry.value("Available",false)&&!entry.value("bSoftDeleted",false)){
            entry["Loaded"]=true;
            entry["MaxStackSize"]=HelpyMaxStack(object);
        }
        rows.push_back(std::move(entry));
    }
    std::sort(rows.begin(),rows.end(),[](const json& left,const json& right){
        return left.value("Name",std::string{})<right.value("Name",std::string{});
    });
    return rows;
}
json Capture(const json& entry,const std::string& loader,bool readValues) {
    LoaderTemplate::Help(loader);
    if(AuthoredStarters::Supports(loader)) {
        const auto fields=loader=="enums"?json{{"Values",entry.at("Body")}}:entry.at("Body");
        return {{"Values",readValues?fields:json::object()},{"Available",AuthoredStarters::Reference(fields)}};
    }
    const auto path=entry.at("Path").get<std::string>();
    auto* object=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,to_wstring(path).c_str());
    if(loader=="strings") {
        if(!Usable(object))throw std::runtime_error("String table unloaded. Search again.");
        return {{"Values",{{"Replacement",entry.at("Text")}}},{"Available",{{"Replacement",{{"type","string"}}}}}};
    }
    if(!Usable(object) || !object->IsA(Class(loader)))throw std::runtime_error("Object unloaded. Search again.");
    if(loader=="players") {
        if(PlayerName(object)!=entry.at("Name").get<std::string>())throw std::runtime_error("Player changed. Search again.");
        return {{"Values",{{"Nameplate",{{"Mode","Name"},{"Client","Yes"},{"Server","Yes"}}}}},
            {"Available",JsonSchemaGenerator::LoaderSchemas().at("players").at("items").at("anyOf").at(0).at("properties")}};
    }
    UStruct* type=object->GetClassPrivate();void* data=object;
    if(loader=="raw" || loader=="blueprints") {
        TArray<UObject*> matches;UECustom::UObjectGlobals::GetObjectsOfClass(Class(loader),matches,true);
        if(matches.Num()>32768)throw std::runtime_error("Object inventory exceeds capture limit.");
        size_t count=0;for(auto* match:matches)if(Usable(match)&&match->GetFName()==object->GetFName())++count;
        if(count!=1)throw std::runtime_error("Duplicate short names; this loader cannot select the target unambiguously.");
        if(loader=="raw") {
            auto* table=static_cast<UDataTable*>(object);type=table->GetRowStruct().Get();
            data=table->FindRowUnchecked(FName(to_wstring(entry.at("Row").get<std::string>()),FNAME_Find));
        }else {type=static_cast<UClass*>(object);data=static_cast<UClass*>(object)->GetClassDefaultObject();}
        if(!type || !data)throw std::runtime_error("Selected row/defaults unavailable.");
        json fields=json::object();size_t countFields=0;
        if(readValues)for(auto* p:TFieldRange<FProperty>(type,EFieldIterationFlags::Default)) {
            if(++countFields>256 || fields.size()>=64)break;
            if(p->HasAnyPropertyFlags(static_cast<EPropertyFlags>(CPF_Transient|CPF_Deprecated)))continue;
            auto value=Value(p,data,type->GetPropertiesSize(),false);
            if(!value.is_null())fields[to_string(p->GetName())]=std::move(value);
        }
        return {{"Values",fields},{"Available",Available(type)}};
    }
    json fields=json::object();
    if(readValues)for(const auto* name:loader=="buildings"?std::vector<const char*>{"DisplayName","Description","DisplayIcon","ConstructionXPOnBuild"}:
        loader=="mounts"?std::vector<const char*>{"DisplayName","Description","MountIcon","AttachSocketName","bAttachImmediately",
            "JumpZVelocity","GravityScale","MaxAccelerationScale","AirControlScale","BrakingDecelerationScale","bCanWalkOnWater","CarryWeight"}:
        std::vector<const char*>{"Name","FlavourText","Icon","MaxStackSize","Weight","bGoIntoHotbarOnPickup","bDropOnDeath",
            "RecipesToUnlock","BuildingPieceToUnlock","ArmorWeight","bIsMasterworkItem","MasterworkType",
            "BuffDatas","GrantedEffects","bSoftDeleted"}) {
        auto value=Read(object,name);if(!value.is_null())fields[name]=std::move(value);
    }
    return {{"Values",fields},{"Available",Available(type)}};
}
json Reference(const json& entry,const std::string& loader) {
    LoaderTemplate::Help(loader);
    if(AuthoredStarters::Supports(loader) || loader=="strings" || loader=="players") {
        auto captured=Capture(entry,loader,true);
        if(loader=="players")captured["Values"]={{"PlayerName",entry.at("Name")}};
        return ReferenceExport::Build(loader,entry,captured["Values"],captured["Available"]);
    }
    auto* object=UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,to_wstring(entry.at("Path").get<std::string>()).c_str());
    if(!Usable(object) || !object->IsA(Class(loader)))throw std::runtime_error("Object unloaded; search again.");
    UStruct* type=object->GetClassPrivate();void* data=object;
    if(loader=="raw") {
        auto* table=static_cast<UDataTable*>(object);type=table->GetRowStruct().Get();
        data=table->FindRowUnchecked(FName(to_wstring(entry.at("Row").get<std::string>()),FNAME_Find));
    } else if(loader=="blueprints") {type=static_cast<UClass*>(object);data=static_cast<UClass*>(object)->GetClassDefaultObject();}
    if(!type || !data)throw std::runtime_error("Record data unavailable.");
    json values=json::object();size_t count=0;bool truncated=false;
    for(auto* field:TFieldRange<FProperty>(type,EFieldIterationFlags::Default)) {
        if(++count>256){truncated=true;break;}
        const auto name=to_string(field->GetName());values[name]=nullptr;
        const auto size=field->GetElementSize(),offset=field->GetOffset_Internal();
        if(field->GetArrayDim()!=1 || size<=0 || offset<0 || offset>type->GetPropertiesSize()
            || size>type->GetPropertiesSize()-offset
            || field->HasAnyPropertyFlags(static_cast<EPropertyFlags>(CPF_Transient|CPF_Deprecated)))continue;
        auto* address=field->ContainerPtrToValuePtr<void>(data);
        if(auto* ref=CastField<FObjectProperty>(field);ref && size==sizeof(UObject*)) {
            auto* linked=ref->GetObjectPropertyValue(address);
            if(linked)values[name]=to_string(linked->GetPathName());
        } else if(CastField<FNameProperty>(field) && size==sizeof(FName)) {
            values[name]=to_string(static_cast<FName*>(address)->ToString());
        } else {
            if(CastField<FTextProperty>(field) && !ReflectedContract::Text(field))continue;
            if(CastField<FStrProperty>(field) && size!=sizeof(FString))continue;
            if(auto* boolean=CastField<FBoolProperty>(field);boolean
                && (!boolean->IsNativeBool() || size!=sizeof(bool) || boolean->GetByteOffset()!=0))continue;
            if(auto* number=CastField<FNumericProperty>(field);number
                && size!=1 && size!=2 && size!=4 && size!=8)continue;
            if(auto* number=CastField<FNumericProperty>(field);number
                && (CastField<FByteProperty>(field) || CastField<FUInt16Property>(field)
                    || CastField<FUInt32Property>(field) || CastField<FUInt64Property>(field))) {
                values[name]=number->GetUnsignedIntPropertyValue(address);continue;
            }
            values[name]=Value(field,data,type->GetPropertiesSize());
        }
    }
    auto source=entry;source["ReflectedType"]=to_string(type->GetPathName());
    auto report=ReferenceExport::Build(loader,source,values,Available(type));
    if(auto provenance=AssetProvenance::Lookup(object);!provenance.is_null()) {
        report["Origin"]="Confirmed RuneSchema asset clone";
        report["CloneProvenance"]=std::move(provenance);
    }
    report["Truncated"]=truncated || report["Truncated"].get<bool>();
    report["CaptureLimits"]="256 reflected fields; arrays are expanded only when their elements are supported references or scalar values; no struct expansion, asset loading or continuous sampling.";
    return report;
}
}
