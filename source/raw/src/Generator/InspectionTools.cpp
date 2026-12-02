#include "Generator/InspectionTools.h"
#include "Generator/NiagaraTest.h"
#include "Generator/NiagaraPreset.h"
#include "Generator/DiagnosticExport.h"
#include "Generator/TraceProfile.h"
#include "Generator/SaveViewer.h"
#include "Generator/AssetSearch.h"
#include "Generator/AssetTemplate.h"
#include "Generator/LoaderTemplate.h"
#include "Generator/StarterPreflight.h"
#include "Generator/LoaderSchemas.h"
#include "Core/ConfigFiles.h"
#include "Generator/ActivityRuleTemplate.h"
#include "Generator/DiagnosticPreset.h"
#include "Generator/DiagnosticLibrary.h"
#include "Generator/FocusedCapture.h"
#include "Generator/AppearanceTrace.h"
#include "Generator/PlayerTrace.h"
#include "Loader/PlayerGhost.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "Unreal/UObjectGlobals.hpp"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Runtime/HostServices.h"
#include "Runtime/NetworkContext.h"
#include "Core/HelpyAuthoringProtocol.h"
#include "Generator/ToolRequest.h"
#include "Generator/JsonSchemaGenerator.h"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <algorithm>
#include <cctype>
#include <atomic>
#include <deque>
#include <cstdio>
#include <iomanip>
#include <random>

using namespace RC;
using namespace RC::Unreal;
using namespace DragonWilds;
using nlohmann::json;

namespace PS::InspectionTools {
namespace {
    std::mutex mutex;
    enum class Action { None, Target, TraceTarget, TraceBrowse, TraceSelect, Player, Browse, Object, Preset, TraceStart, TraceStop, PlayerTraceStart, PlayerTraceStop, PlayerTraceMarker, SavedItems, SavedWorld, Clear, AssetSearch, AssetCapture, AssetReference, StarterCheck, NiagaraAttach, NiagaraRemove, NiagaraInspect, NiagaraArmorStart, NiagaraArmorStop };
    json appearanceTraceStart;
    struct Request { Action action = Action::None; std::string text; float range = 10000;
        std::chrono::steady_clock::time_point due; std::string selectedObject;
        int objectLimit = 250; };
    Request pending;
    std::atomic<bool> hasRequest = false;
    bool busy = false;
    std::mutex exportMutex;
    char exportName[97] = "";
    bool exportJsonc = false;
    std::string status = "Enter a world, then capture a snapshot.";
    std::string selectedPath;
    std::string traceTargetPath;
    std::vector<std::string> traceTargetMatches;
    json selectedTargetResolver;
    thread_local json captureOrigin={{"mode","unknown"}};
    json eventTraceOrigin={{"mode","unknown"}};
    std::string ResolveProfileTarget(const json& target);
    json snapshot;
    json assetMatches=json::array(),assetFields=json::object();
    json assetRecord,assetHints=json::object();
    std::string assetLoader="assets";
    std::string assetSearchQuery,objectSearchQuery;
    json saveReports[2];
    json lastEventTrace;
    unsigned metadataBudget=16384;
    std::vector<std::string> matches;
    int completedObjectResultLimit = 250;
    float rangeMeters = 100;
    bool delay = true;
    int playerCaptureDelay = 0;
    std::vector<json> presets;
    bool presetsLoaded = false;
    std::atomic<bool> extendedCaptureDepth = false;
    std::vector<std::string> presetErrors;
    std::filesystem::path PresetFolder() {
        return PS::HostServices::PresetsDirectory();
    }
    void ReloadPresets() {
        presets.clear(); presetErrors.clear(); presetsLoaded = true;
        auto library=DiagnosticLibrary::Load(PresetFolder(),{256,1024,16383},[](const std::string& text){
            size_t nodes=0;
            auto preset=json::parse(text,[&](int depth,json::parse_event_t,json&){
                if(depth>32 || ++nodes>8192)throw std::runtime_error("Preset structure exceeds limits");return true;
            },true,true);
            ValidatePreset(preset,extendedCaptureDepth.load());return preset;
        });
        status="Loaded "+std::to_string(library.Documents.size())+" presets; rejected "+std::to_string(library.Rejected)+" files.";
        if(library.Truncated)status+=" Library limit reached; see details.";
        presets=std::move(library.Documents);presetErrors=std::move(library.Errors);
    }

    std::string Path(UObject* object) { return object ? to_string(object->GetPathName()) : ""; }
    std::string Lower(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }
    template<class T = UObject*> T Find(const CharType* path) {
        return UECustom::UObjectGlobals::StaticFindObject<T>(nullptr, nullptr, path);
    }
    bool IsTraceInstance(UObject* object) {
        return object && !object->IsA(UClass::StaticClass())
            && !object->IsA(UScriptStruct::StaticClass()) && !object->IsA(UFunction::StaticClass())
            && !object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject));
    }
    void Queue(Action action, std::string text = {}) {
        if (busy) return;
        int waitSeconds = action == Action::Player ? playerCaptureDelay
            : action == Action::TraceTarget || (action == Action::Target && delay) ? 3 : 0;
        if (action == Action::Preset) {
            playerCaptureDelay = json::parse(text).value("CaptureDelaySeconds", 0);
            waitSeconds = playerCaptureDelay;
        }
        auto inspectedPath = selectedPath;
        if (inspectedPath.empty() && snapshot.is_object() && snapshot.contains("object") && snapshot["object"].is_object())
            inspectedPath = snapshot["object"].value("path", std::string{});
        if(action==Action::PlayerTraceStart)inspectedPath=traceTargetPath;
        pending = { action, std::move(text), rangeMeters * 100,
            std::chrono::steady_clock::now() + std::chrono::seconds(waitSeconds), std::move(inspectedPath) };
        busy = true;
        if(action==Action::SavedItems || action==Action::SavedWorld) {
            const int index=action==Action::SavedWorld?1:0;
            saveReports[index]=nullptr;
        }
        hasRequest = true;
        if(action == Action::Object)selectedPath = pending.text;
        status = waitSeconds > 0 ? "Capture scheduled: return to the game before the countdown ends." : "Capture queued...";
    }
    std::string ResolveProfileTarget(const json& target) {
        const auto mode=target.value("Mode",std::string("ExactPath"));
        if(mode=="ExactPath") {
            const auto path=target.value("Path",std::string{});
            auto* object=path.empty()?nullptr:Find(to_wstring(path).c_str());
            return object?Path(object):std::string{};
        }
        const auto classContains=Lower(target.value("ClassContains",std::string{}));
        const auto nameContains=Lower(target.value("NameContains",std::string{}));
        std::string result;
        UObjectGlobals::ForEachUObject([&](UObject* object, int32_t, int32_t) -> LoopAction {
            if(!object || !object->GetClassPrivate()
                || object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject|RF_ArchetypeObject)))return LoopAction::Continue;
            const auto classPath=Lower(Path(object->GetClassPrivate()));
            const auto objectName=Lower(to_string(object->GetName()));
            if(classPath.find(classContains)==classPath.npos || objectName.find(nameContains)==objectName.npos)return LoopAction::Continue;
            result=Path(object);return LoopAction::Break;
        });
        return result;
    }
    json Fields(UStruct* type, void* data = nullptr) {
        json fields = json::array();
        for (auto* p : TFieldRange<FProperty>(type, EFieldIterationFlags::None)) {
            if(!metadataBudget)throw std::runtime_error("Metadata limit reached (16384 fields); use a focused preset.");
            --metadataBudget;
            json f = {{"name", to_string(p->GetName())}, {"type", PropertyHelper::GetPropertyTypeAsUTF8String(p)},
                {"offset", p->GetOffset_Internal()}, {"arrayDim", p->GetArrayDim()},
                {"elementSize", p->GetElementSize()}, {"flags", static_cast<uint64_t>(p->GetPropertyFlags())}};
            if (auto* s = CastField<FStructProperty>(p)) f["struct"] = Path(s->GetStruct().Get());
            if (auto* a = CastField<FArrayProperty>(p)) f["elementType"] = PropertyHelper::GetPropertyTypeAsUTF8String(a->GetInner());
            if (data && p->GetArrayDim() == 1 && p->GetOffset_Internal() >= 0) {
              try {
                auto* address = p->ContainerPtrToValuePtr<void>(data);
                if (auto* b = CastField<FBoolProperty>(p)) f["value"] = b->GetPropertyValue(address);
                else if (auto* n = CastField<FNumericProperty>(p)) {
                    if (n->IsInteger()) f["value"] = n->GetSignedIntPropertyValue(address);
                    else f["value"] = n->GetFloatingPointPropertyValue(address);
                } else if (auto* o = CastField<FObjectPropertyBase>(p)) {
                    f["value"] = Path(o->GetObjectPropertyValue(address));
                    f["objectReference"] = true;
                }
              } catch (const std::exception& error) { f["readError"] = error.what(); }
            }
            fields.push_back(std::move(f));
        }
        return fields;
    }
    json Describe(UObject* object) {
        if (!object || !object->GetClassPrivate()) throw std::runtime_error("Object is no longer available. Capture again.");
        json result = {{"path", Path(object)}, {"class", Path(object->GetClassPrivate())}, {"hierarchy", json::array()}};
        unsigned depth=0;
        for (UStruct* type = object->GetClassPrivate(); type; type = type->GetSuperStruct()) {
            if(++depth>32)throw std::runtime_error("Class hierarchy exceeds capture limit.");
            result["hierarchy"].push_back({{"class", Path(type)}, {"fields", Fields(type, object)}});
        }
        return result;
    }
    json CaptureGameplayEffects(UObject* component) {
        json report = {{"component", Path(component)}, {"arrays", json::object()}};
        auto* effectClass = Find<UClass*>(TEXT("/Script/Dominion.DominionGameplayEffect"));
        if (!effectClass) return {{"error", "Gameplay effect class unavailable"}};
        for (UStruct* type = component->GetClassPrivate(); type; type = type->GetSuperStruct()) {
            if (Path(type) != "/Script/Dominion.DominionGameplayEffectsComponent") continue;
            for (auto* property : TFieldRange<FProperty>(type, EFieldIterationFlags::None)) {
                const auto name = to_string(property->GetName());
                if (name != "ReplicatedInstances" && name != "NonReplicatedInstances") continue;
                auto& output = report["arrays"][name];
                auto* arrayProperty = CastField<FArrayProperty>(property);
                auto* inner = arrayProperty ? CastField<FObjectProperty>(arrayProperty->GetInner()) : nullptr;
                if (!inner || property->GetArrayDim() != 1 || property->GetOffset_Internal() < 0
                    || inner->GetElementSize() != sizeof(UObject*)) {
                    output = {{"error", "Unsupported effect array layout"}};
                    continue;
                }
                auto* array = property->ContainerPtrToValuePtr<FScriptArray>(component);
                const auto count = array->Num();
                if (count < 0 || (count > 0 && !array->GetData())) {
                    output = {{"error", "Invalid effect array header"}};
                    continue;
                }
                output = {{"count", count}, {"truncated", count > 128}, {"entries", json::array()}};
                for (int32 index = 0; index < std::min<int32>(count, 128); ++index) {
                    auto* address = static_cast<uint8*>(array->GetData()) + index * sizeof(UObject*);
                    auto* effect = inner->GetObjectPropertyValue(address);
                    json entry = {{"index", index}};
                    if (!effect) entry["null"] = true;
                    else if (!effect->IsA(effectClass)) entry["error"] = "Unexpected effect class";
                    else {
                        entry["object"] = Describe(effect);
                        if (Path(effect->GetClassPrivate()) == "/Script/Dominion.ShadowVeilGameplayEffectInstance") {
                            auto* sourceField = CastField<FObjectProperty>(PropertyHelper::GetPropertyByName(effect->GetClassPrivate(), TEXT("Source")));
                            if (sourceField && sourceField->GetArrayDim() == 1 && sourceField->GetElementSize() == sizeof(UObject*)) {
                                auto* source = sourceField->GetObjectPropertyValue(sourceField->ContainerPtrToValuePtr<void>(effect));
                                if (source) entry["sourceObject"] = Describe(source);
                            }
                        }
                    }
                    output["entries"].push_back(std::move(entry));
                }
            }
        }
        return report;
    }
    UObject* Controller() {
        auto* type = Find<UClass*>(TEXT("/Script/Dominion.DominionPlayerController"));
        if (!type) throw std::runtime_error("Player controller class unavailable. Enter a world first.");
        TArray<UObject*> controllers;
        UECustom::UObjectGlobals::GetObjectsOfClass(type, controllers, true);
        for (auto* controller : controllers) {
            if (!controller || !controller->GetWorld() || controller->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject))) continue;
            ActorHelper::FunctionCall call(controller, TEXT("/Script/Engine.Controller:IsLocalController"));
            call.Invoke();
            if (call.Result<bool>()) return controller;
        }
        throw std::runtime_error("No local player found. Enter a world first; dedicated servers have no local camera.");
    }
    UObject* Pawn(UObject* controller) {
        ActorHelper::FunctionCall call(controller, TEXT("/Script/Engine.Controller:K2_GetPawn"));
        call.Invoke(); return call.Result<UObject*>();
    }
    json Capture(UObject* object) {
        json result = {{"object", Describe(object)}, {"components", json::array()}, {"functions", json::array()},
            {"liveGameplayEffects", json::array()},
            {"note", "On-demand snapshot. Scalar and resolved object-reference values; gameplay effect instance arrays capped at 128 entries each. Other arrays are metadata. No property editing or function invocation controls."}};
        auto* actorClass = Find<UClass*>(TEXT("/Script/Engine.Actor"));
        if (actorClass && object->IsA(actorClass)) {
            auto* componentClass = Find<UClass*>(TEXT("/Script/Engine.ActorComponent"));
            if (componentClass) {
                ActorHelper::FunctionCall call(object, TEXT("/Script/Engine.Actor:K2_GetComponentsByClass"));
                call.Arg(TEXT("ComponentClass"), componentClass).Invoke();
                TArray<UObject*> components;
                call.MoveResult(&components, sizeof(components));
                int count = 0;
                auto* effectsClass = Find<UClass*>(TEXT("/Script/Dominion.DominionGameplayEffectsComponent"));
                for (auto* component : components) {
                    if (component && count++ < 128) {
                        result["components"].push_back(Describe(component));
                        if (effectsClass && component->IsA(effectsClass))
                            result["liveGameplayEffects"].push_back(CaptureGameplayEffects(component));
                    }
                }
                result["componentsTruncated"] = count > 128;
            }
        }
        std::vector<std::string> prefixes;
        for (const auto& level : result["object"]["hierarchy"]) prefixes.push_back(level["class"].get<std::string>() + ":");
        for (const auto& component : result["components"])
            for (const auto& level : component["hierarchy"]) prefixes.push_back(level["class"].get<std::string>() + ":");
        UObjectGlobals::ForEachUObject([&](UObject* candidate, int32_t, int32_t) -> LoopAction {
            if (candidate && candidate->IsA(UFunction::StaticClass())) {
                const auto path = Path(candidate);
                if (std::any_of(prefixes.begin(), prefixes.end(), [&](const auto& prefix) { return path.starts_with(prefix); })) {
                    if(result["functions"].size()>=1024) {result["functionsTruncated"]=true;return LoopAction::Break;}
                    auto* fn = static_cast<UFunction*>(candidate);
                    result["functions"].push_back({{"path", path}, {"parameters", Fields(fn)}, {"parameterSize", fn->GetParmsSize()}});
                }
            }
            return LoopAction::Continue;
        });
        return result;
    }
    json ConfigurationValue(FProperty* p, void* address, int depth = 0) {
        if(!metadataBudget)throw std::runtime_error("Configuration capture limit reached; use a focused preset.");
        --metadataBudget;
        if (depth > 5 || p->GetArrayDim() != 1) return {{"omitted", "depth or static array limit"}};
        if (auto* b = CastField<FBoolProperty>(p)) return b->GetPropertyValue(address);
        if (auto* n = CastField<FNumericProperty>(p)) {
            if (n->IsInteger()) return n->GetSignedIntPropertyValue(address);
            return n->GetFloatingPointPropertyValue(address);
        }
        if (CastField<FNameProperty>(p)) return to_string(static_cast<FName*>(address)->ToString());
        if (auto* o = CastField<FObjectPropertyBase>(p)) return Path(o->GetObjectPropertyValue(address));
        if (auto* s = CastField<FStructProperty>(p)) {
            json values = json::object();
            for (auto* child : TFieldRange<FProperty>(s->GetStruct().Get(), EFieldIterationFlags::None))
                values[to_string(child->GetName())] = ConfigurationValue(child, child->ContainerPtrToValuePtr<void>(address), depth + 1);
            return values;
        }
        if (auto* a = CastField<FArrayProperty>(p)) {
            json entries = json::array();
            auto* array = static_cast<FScriptArray*>(address);
            const auto count = array->Num();
            const auto stride = a->GetInner()->GetElementSize();
            if (count < 0 || stride <= 0 || stride > 16384 || (count && !array->GetData()))
                return {{"error", "invalid array header"}};
            for (int32 i = 0; i < std::min<int32>(count, 128); ++i)
                entries.push_back(ConfigurationValue(a->GetInner(), static_cast<uint8*>(array->GetData()) + static_cast<size_t>(i) * stride, depth + 1));
            return {{"entries", entries}, {"count", count}, {"truncated", count > 128}};
        }
        return {{"metadataOnly", PropertyHelper::GetPropertyTypeAsUTF8String(p)}};
    }
    json ResearchObject(UObject* object) {
        json report = Describe(object);
        report["configuration"] = json::object();
        for (UStruct* type = object->GetClassPrivate(); type; type = type->GetSuperStruct()) {
            for (auto* p : TFieldRange<FProperty>(type, EFieldIterationFlags::None)) {
                const auto name = to_string(p->GetName()); const auto lower = Lower(name);
                if (lower.find("category") == std::string::npos && lower.find("filter") == std::string::npos
                    && lower.find("tag") == std::string::npos && lower.find("weight") == std::string::npos
                    && lower.find("stack") == std::string::npos && lower.find("rune") == std::string::npos
                    && lower.find("anima") == std::string::npos && lower.find("allowed") == std::string::npos) continue;
                try { report["configuration"][name] = ConfigurationValue(p, p->ContainerPtrToValuePtr<void>(object)); }
                catch (const std::exception& error) { report["configuration"][name] = {{"error", error.what()}}; }
            }
        }
        return report;
    }
    json TypeMetadata(UStruct* type) {
        json report={{"type",Path(type)},{"fields",Fields(type)}};
        if(type->IsA(UClass::StaticClass())) {
            std::vector<std::string> prefixes;
            unsigned depth=0;
            report["hierarchy"]=json::array();
            report["functions"]=json::array();
            for(auto* parent=type;parent && depth++<32;parent=parent->GetSuperStruct()) {
                prefixes.push_back(Path(parent)+":");
                report["hierarchy"].push_back({{"type",Path(parent)},{"fields",Fields(parent)}});
            }
            UObjectGlobals::ForEachUObject([&](UObject* candidate,int32_t,int32_t)->LoopAction {
                if(!candidate || !candidate->IsA(UFunction::StaticClass()))return LoopAction::Continue;
                const auto path=Path(candidate);
                if(!std::any_of(prefixes.begin(),prefixes.end(),[&](const auto& prefix){return path.starts_with(prefix);}))
                    return LoopAction::Continue;
                if(report["functions"].size()>=1024) {
                    report["functionsTruncated"]=true;
                    return LoopAction::Break;
                }
                report["functions"].push_back(TypeMetadata(static_cast<UFunction*>(candidate)));
                return LoopAction::Continue;
            });
        }
        if (type->IsA(UFunction::StaticClass())) {
            auto* function=static_cast<UFunction*>(type);
            report["parameterSize"]=function->GetParmsSize();
            report["functionFlags"]=static_cast<uint64_t>(function->GetFunctionFlags());
            report["referencedStructs"]=json::array();
            unsigned count=0;
            for (auto* field : TFieldRange<FProperty>(function,EFieldIterationFlags::None)) {
                if (count++>=32) {report["referencedStructsTruncated"]=true;break;}
                auto* nested=CastField<FStructProperty>(field);
                if (!nested) if (auto* array=CastField<FArrayProperty>(field))
                    nested=CastField<FStructProperty>(array->GetInner());
                if (nested && nested->GetStruct().Get())
                    report["referencedStructs"].push_back({{"type",Path(nested->GetStruct().Get())},{"fields",Fields(nested->GetStruct().Get())}});
            }
        }
        return report;
    }
    std::string Export(const json& report, const std::string& prefix, bool ruleTemplate = false, bool assetTemplate = false,int starterMode=0, bool niagaraPreset=false) {
        const bool diagnostic=!ruleTemplate && !assetTemplate && !niagaraPreset && !prefix.starts_with("Schema-");
        const auto document=diagnostic?WithDiagnosticOrigin(report,captureOrigin):report;
        const std::string relativeFolder=niagaraPreset?"jobs/searches/presets/loaders/niagara":prefix.starts_with("Schema-")?"jobs/exports/schema":"jobs/exports";
        auto folder=niagaraPreset?PS::HostServices::PresetsDirectory()/"loaders"/"niagara":
            prefix.starts_with("Schema-")?PS::HostServices::ExportsDirectory()/"schema":PS::HostServices::ExportsDirectory();
        std::string category=prefix;
        if(niagaraPreset || prefix=="NiagaraAttachment")category="niagara";
        else if(ruleTemplate)category="players";
        else if(assetTemplate)category=assetLoader;
        else if(report.contains("Loader") && report["Loader"].is_string() && !report["Loader"].get<std::string>().empty())category=report["Loader"].get<std::string>();
        else if(prefix.starts_with("Schema-"))category=prefix.substr(7);
        else if(prefix.starts_with("Preset-"))category="preset";
        std::filesystem::create_directories(folder);
        const auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        std::string name;
        bool jsonc;
        { std::lock_guard settingsLock(exportMutex);
          jsonc = ruleTemplate || assetTemplate || exportJsonc;
          name = DiagnosticExportName(exportName, prefix, std::to_string(stamp), jsonc,category); }
        if(diagnostic)name=DiagnosticOriginLabel(document)+"_"+name;
        if (std::filesystem::exists(folder / name))
            throw std::runtime_error("Export already exists; retry to generate a new timestamp.");
        std::ofstream file(folder / name);
        if (ruleTemplate) file << "// Review before installing in a mod's players folder. Export does not activate this rule.\n"
            "// Numeric IDs are unresolved; verify across sessions, servers and game versions.\n"
            "// Merge into an existing nameplate rule if needed; a separate rule may replace its states.\n";
        else if (jsonc && !assetTemplate) file << "// RuneSchema diagnostic report.\n";
        if(assetTemplate)file<<LoaderTemplate::Jsonc(assetLoader,starterMode,report);
        else file << std::setw(2) << document;
        file.flush();
        if (!file) throw std::runtime_error("Could not write research snapshot.");
        return relativeFolder+"/"+name;
    }
}
#include "InspectionAuthoring.inl"
void Reset() {
    desktopQuestId=0;desktopLegacyId=0;
    SaveViewer::ResetAuthoring();
    NiagaraTest::Reset();
    PlayerGhost::ClearArmorTest();
    PlayerTrace::Cancel();AppearanceTrace::Cancel();
    std::lock_guard lock(mutex);
    pending={};hasRequest=false;
    std::string().swap(assetSearchQuery);std::string().swap(objectSearchQuery);
    snapshot=nullptr;lastEventTrace=nullptr;appearanceTraceStart=nullptr;
    assetMatches=json::array();assetFields=json::object();
    assetRecord=nullptr;assetHints=json::object();
    std::vector<std::string>().swap(matches);std::string().swap(selectedPath);selectedTargetResolver=nullptr;
    traceTargetPath.clear();traceTargetMatches.clear();
    eventTraceOrigin={{"mode","unknown"}};
    for(int i=0;i<2;++i) saveReports[i]=nullptr;
    busy=false;status="Recordings stopped; cached results cleared. Exported files preserved.";
}

void Tick() {
    DesktopAuthoringTick();
    PlayerTrace::Tick();
    AppearanceTrace::Tick();
    if (!hasRequest.load(std::memory_order_relaxed)) return;
    Request request;
    { std::lock_guard lock(mutex);
      if (pending.action == Action::None || std::chrono::steady_clock::now() < pending.due) return;
      request = std::move(pending); pending = {}; snapshot = nullptr; hasRequest = false; }
    try {
        metadataBudget=16384;
        captureOrigin={{"mode","unknown"},{"source","native world network-mode queries"}};
        struct OriginGuard { ~OriginGuard(){captureOrigin={{"mode","unknown"}};} } originGuard;
        try {
            const bool objectTrace=request.action==Action::PlayerTraceStart
                && json::parse(request.text).value("TraceSelectedObject",false);
            auto* preferred=!objectTrace || request.selectedObject.empty()?nullptr:Find(to_wstring(request.selectedObject).c_str());
            const auto network=PS::Network::Detect(preferred);
            captureOrigin["mode"]=std::string(PS::Network::Label(network.Mode));
            captureOrigin["world"]=Path(network.World);
        }catch(const std::exception& error){captureOrigin["error"]=error.what();}
        json result;
        if(request.action==Action::AssetReference) {
            const auto options=json::parse(request.text);
            auto report=AssetSearch::Reference(options.at("Entry"),options.at("Loader"));
            const auto file=Export(report,"Reference",false,true,4);
            std::lock_guard lock(mutex);snapshot=std::move(report);busy=false;
                status="Reference saved to runtime/"+file+". Not an installable mod; view in Tools > Results.";return;
        }
        if(request.action==Action::NiagaraInspect) {
            auto report=NiagaraTest::Inspect();
            const auto file=Export(report,"NiagaraAttachment");
            std::lock_guard lock(mutex);snapshot=std::move(report);
            status="Attachment snapshot saved to runtime/"+file+". View in Results.";busy=false;return;
        }
        if(request.action==Action::NiagaraArmorStart || request.action==Action::NiagaraArmorStop) {
            std::string message;
            if(request.action==Action::NiagaraArmorStart) {
                const json effect={{"Type","Niagara"},
                    {"System","/Game/Art/VFX/Library/Survival/Burning/NS_Fire_Small_NPC.NS_Fire_Small_NPC"},
                    {"Socket","None"},{"AutoActivate",true},
                    {"Parameters",{{"User.FireStrength",1.0},{"User.LightEnabled",true}}}};
                const auto slots=static_cast<uint8_t>(std::stoul(request.text));
                const auto count=PlayerGhost::ApplyArmorTest(Pawn(Controller()),effect,slots);
                message=count?"Armor fire + smoke test active on "+std::to_string(count)+" equipped armor mesh(es)."
                    :"Armor test is armed, but no equipped armor meshes were found. Equip armor, then press Start again.";
            } else {
                PlayerGhost::ClearArmorTest();message="Armor fire + smoke test removed.";
            }
            std::lock_guard lock(mutex);status=std::move(message);busy=false;return;
        }
        if(request.action==Action::NiagaraAttach || request.action==Action::NiagaraRemove) {
            std::string message;
            if(request.action!=Action::NiagaraRemove) {
                auto* controller=Controller();
                message=NiagaraTest::Attach(controller,Pawn(controller),NiagaraPreset::Validate(NiagaraPreset::Parse(request.text)));
            } else {NiagaraTest::Reset();message="Niagara test removed.";}
            std::lock_guard lock(mutex);status=std::move(message);busy=false;return;
        }
        if(request.action==Action::StarterCheck) {
            const auto options=json::parse(request.text);
            auto report=StarterPreflight::Check(options.at("Loader"), options.at("Draft"), options.at("Baseline"),
                [](const std::string& path){return Find<UObject*>(to_generic_string(path).c_str())!=nullptr;});
            const auto file=Export(report,"StarterPreflight");
            std::lock_guard lock(mutex);
            snapshot=std::move(report);
            status="Preflight saved to runtime/"+file+". View in Results. This is not runtime validation.";
            busy=false;return;
        }
        if(request.action==Action::AssetSearch || request.action==Action::AssetCapture) {
            const auto options=json::parse(request.text);const auto loader=options.at("Loader").get<std::string>();
            auto data=request.action==Action::AssetSearch?AssetSearch::Search(options.at("Query"),loader):AssetSearch::Capture(options.at("Entry"),loader,options.value("ReadValues",false));
            std::lock_guard lock(mutex);
            if(request.action==Action::AssetSearch) {
                assetMatches=std::move(data);assetSearchQuery=options.at("Query");
                status=std::to_string(assetMatches.size())+" matches (limit 100). Inspect a match or export the list.";
            }
            else {assetFields=std::move(data["Values"]);assetHints=std::move(data["Available"]);assetRecord=options.at("Entry");
                status="Select fields, then build a preview.";}
            busy=false;return;
        }
        if(request.action==Action::Clear) {
            const auto receipt=desktopLegacyId;
            Reset();
            if(receipt)HelpyAuthoring::Bridge.Complete(receipt,json::object(),"Traces stopped and captured results cleared.");
            return;
        }
        if(request.action==Action::SavedItems || request.action==Action::SavedWorld) {
            const int index=request.action==Action::SavedWorld?1:0;
            auto report=SaveViewer::Capture(Controller(),index==1);
            std::lock_guard lock(mutex);
            saveReports[index]=std::move(report);busy=false;
            status="Save report refreshed. No save data was modified.";
            return;
        }
        if(request.action==Action::PlayerTraceStart || request.action==Action::PlayerTraceStop
            || request.action==Action::PlayerTraceMarker) {
            std::string message;
            if(request.action==Action::PlayerTraceStart) {
                const auto options=json::parse(request.text);
                auto targetPath=request.selectedObject;
                if(options.value("TraceSelectedObject",false) && !selectedTargetResolver.is_null()
                    && !selectedTargetResolver.empty()) {
                    const auto resolved=ResolveProfileTarget(selectedTargetResolver);
                    targetPath=resolved;
                }
                auto* target=options.value("TraceSelectedObject",false) && !targetPath.empty()
                    ? Find(to_wstring(targetPath).c_str()) : nullptr;
                if(options.value("TraceSelectedObject",false) && !IsTraceInstance(target)) {
                    std::lock_guard lock(mutex);traceTargetPath.clear();
                    throw std::runtime_error("Trace target is unavailable. Pick a live target in step 2, then start again.");
                }
                UObject* controller=nullptr;
                UObject* player=nullptr;
                if (!options.value("TraceSelectedObject",false)) {
                    controller=Controller();
                    player=Pawn(controller);
                }
                PlayerTrace::Start(player,controller,options,target);
                eventTraceOrigin=captureOrigin;
                message=options.value("TraceSelectedObject",false)
                    ? "Object Trace started. It automatically detaches at its limit; Stop and export saves the recording."
                    : "Player Trace started. It automatically detaches at its limit; Stop and export saves the recording.";
            } else if(request.action==Action::PlayerTraceStop) {
                result=PlayerTrace::Stop();
                result=WithDiagnosticOrigin(std::move(result),eventTraceOrigin);
                try { message="Exported "+Export(result,"PlayerTrace"); }
                catch(const std::exception& error) { message=std::string("Trace stopped; use Export JSON to retry: ")+error.what(); }
            } else if(request.action==Action::PlayerTraceMarker) { PlayerTrace::Marker(request.text);message="Marker added."; }
            std::lock_guard lock(mutex);
            if (request.action==Action::PlayerTraceStop) {
                lastEventTrace={{"events",json::array()}};
                for (const auto& event:result.at("events"))
                    if (event.contains("parameters") && lastEventTrace["events"].size()<16)
                        lastEventTrace["events"].push_back(event);
            }
            snapshot=std::move(result);status=message;busy=false;return;
        }
        if (request.action == Action::TraceStart || request.action == Action::TraceStop) {
            const bool starting = request.action == Action::TraceStart;
            // Detach before reflection or export can throw.
            if (!starting) result = AppearanceTrace::Stop();
            auto capture = [&]() {
                auto* player = Pawn(Controller());
                if (!player) throw std::runtime_error("No local player is available.");
                json state={{"player",Path(player)},{"captures",json::array()},{"errors",json::array()}};
                CaptureBudget budget;
                budget.maxDepth=8; budget.maxEntries=256; budget.remaining=8192;
                // Keep the equipment contract fields ahead of the broad snapshots: the
                // latter share this bounded budget and may otherwise hide the first
                // vanilla-versus-mod divergence. Every path is read-only; missing
                // fields are reported individually for the current game build.
                for (const auto& path : std::vector<json>{
                    {"PlayerEquipmentComponent","CurrentHeadWearable"},
                    {"PlayerEquipmentComponent","CurrentHeadWearable","MaleMeshData"},
                    {"PlayerEquipmentComponent","CurrentHeadWearable","FemaleMeshData"},
                    {"PlayerEquipmentComponent","CurrentHeadWearable","MaleMeshData","MaterialSectionsToHide"},
                    {"PlayerEquipmentComponent","CurrentHeadWearable","FemaleMeshData","MaterialSectionsToHide"},
                    {"PlayerEquipmentComponent","CurrentHeadWearable","MaleMeshData","OpacityMask"},
                    {"PlayerEquipmentComponent","CurrentHeadWearable","FemaleMeshData","OpacityMask"},
                    {"EquipmentMaterialComponent","EquipmentMeshDataToMaterialsToHide"},
                    {"PlayerEquipmentComponent","HairMesh","OverrideMaterials"},
                    {"PlayerEquipmentComponent","HairMesh","bVisible"},
                    {"PlayerEquipmentComponent","HairMesh","SkeletalMesh"},
                    {"PlayerEquipmentComponent","HairMesh","SkeletalMeshAsset"},
                    {"PlayerEquipmentComponent","OutfitHeadMesh","OverrideMaterials"},
                    {"PlayerEquipmentComponent","OutfitHeadMesh","bVisible"},
                    {"PlayerEquipmentComponent","OutfitHeadMesh","SkeletalMesh"},
                    {"PlayerEquipmentComponent","OutfitHeadMesh","SkeletalMeshAsset"},
                    {"PlayerEquipmentComponent","HeldEquipmentActorLeft","HeldEquipmentData"},
                    {"PlayerEquipmentComponent","HeldEquipmentActorRight","HeldEquipmentData"},
                    {"PlayerEquipmentComponent","HeldEquipmentActorLeft","MeshComponent","OverrideMaterials"},
                    {"PlayerEquipmentComponent","HeldEquipmentActorRight","MeshComponent","OverrideMaterials"},
                    {"PlayerEquipmentComponent","CurrentBodyWearable"},
                    {"PlayerEquipmentComponent","CurrentLegsWearable"},
                    {"PlayerEquipmentComponent","CurrentCapeWearable"},
                    {"PlayerEquipmentComponent","*"}, {"PlayerCustomizationComponent","*"},
                    {"CPDManager","*"}, {"BodyMesh","OverrideMaterials"},
                    {"HeadMesh","OverrideMaterials"}, {"OutfitBodyMesh","OverrideMaterials"},
                    {"OutfitCapeMesh","OverrideMaterials"}, {"OutfitHeadMesh","OverrideMaterials"},
                    {"OutfitLegsMesh","OverrideMaterials"}}) {
                    try { state["captures"].push_back(CaptureProperty(player,path,budget)); }
                    catch (const std::exception& error) { state["errors"].push_back({{"path",path},{"error",error.what()}}); }
                }
                return state;
            };
            std::string message;
            if (starting) {
                auto* player=Pawn(Controller());
                if (!player) throw std::runtime_error("Enter a world before starting the trace.");
                auto state=capture();
                AppearanceTrace::Start(reinterpret_cast<uintptr_t>(ActorHelper::GetObjectRef(player,TEXT("PlayerEquipmentComponent"))),
                    reinterpret_cast<uintptr_t>(ActorHelper::GetObjectRef(player,TEXT("PlayerCustomizationComponent"))),
                    reinterpret_cast<uintptr_t>(ActorHelper::GetObjectRef(player,TEXT("CPDManager"))));
                appearanceTraceStart=std::move(state);
                message="Appearance trace started. Swap armor, change held items, equip/remove the cloak, then Stop and export. Recording is capped at 60 seconds / 256 events; Stop detaches the recorder.";
            } else {
                result["before"]=std::move(appearanceTraceStart);
                try { result["after"]=capture(); }
                catch (const std::exception& error) { result["afterError"]=error.what(); }
                try { message="Appearance trace detached and exported: "+Export(result,"AppearanceTrace"); }
                catch (const std::exception& error) { message=std::string("Trace detached; export failed, use Export JSON to retry: ")+error.what(); }
            }
            std::lock_guard lock(mutex); snapshot=std::move(result); status=message; busy=false; return;
        }
        if (request.action == Action::Preset) {
            const auto preset = json::parse(request.text); ValidatePreset(preset, extendedCaptureDepth.load());
            result = {{"preset", preset}, {"objects", json::array()}, {"errors", json::array()}};
            if (preset.contains("PropertyCaptures")) {
                result["propertyCaptures"] = json::array();
                CaptureBudget budget;
                const auto limits = preset.value("CaptureLimits", json::object());
                budget.remaining = limits.value("MaxNodes", 2048u);
                budget.maxDepth = limits.value("MaxDepth", DefaultCaptureDepth);
                budget.maxEntries = limits.value("MaxEntries", 64u);
                budget.maxSparseSlots = limits.value("MaxSparseSlots", 4096u);
                budget.followReferences = limits.value("FollowObjectReferences", false);
                result["propertyCaptureLimits"] = {{"MaxNodes", budget.remaining}, {"MaxDepth", budget.maxDepth},
                    {"MaxEntries", budget.maxEntries}, {"MaxSparseSlots", budget.maxSparseSlots},
                    {"FollowObjectReferences", budget.followReferences}};
                UObject* controller = nullptr;
                UObject* player = nullptr;
                for (const auto& target : preset["PropertyCaptures"]) {
                    try {
                        const auto root = target["Root"].get<std::string>();
                        UObject* object = nullptr;
                        if (root == "Player" || root == "Controller") {
                            if (!controller) controller = Controller();
                            if (root == "Controller") object = controller;
                            else { if (!player) player = Pawn(controller); object = player; }
                        } else if (root == "Selected") {
                            if (request.selectedObject.empty()) throw std::runtime_error("Inspect a target or select an object before running this preset");
                            object = Find(to_wstring(request.selectedObject).c_str());
                        } else object = ActorHelper::ResolveObject(to_wstring(root));
                        result["propertyCaptures"].push_back(CaptureProperty(object, target["Path"], budget));
                    } catch (const std::exception& error) {
                        if(target.value("Optional",false))result["skippedOptionalCaptures"].push_back({{"target",target},{"reason",error.what()}});
                        else result["errors"].push_back({{"target", target}, {"error", error.what()}});
                    }
                }
                result["propertyCaptureNodesRemaining"] = budget.remaining;
            }
            auto capture = [&](const std::string& target, auto resolve) {
                try {
                    auto* object = resolve();
                    if (!object) throw std::runtime_error("Target unavailable.");
                    if (object->IsA(UClass::StaticClass()) || object->IsA(UScriptStruct::StaticClass()) || object->IsA(UFunction::StaticClass())) {
                        auto* type = static_cast<UStruct*>(object);
                        result["objects"].push_back(TypeMetadata(type));
                    } else result["objects"].push_back(ResearchObject(object));
                } catch (const std::exception& error) { result["errors"].push_back({{"target", target}, {"error", error.what()}}); }
            };
            for (const auto& entry : preset.value("Objects", json::array())) {
                const auto path = entry.get<std::string>();
                capture(path, [&] { return ActorHelper::ResolveObject(to_wstring(path)); });
            }
            const bool needsPlayer = preset.value("IncludePlayer", false) || preset.value("IncludeControllerComponents", false)
                || !preset.value("ControllerProperties", json::array()).empty();
            if (needsPlayer) {
                try {
                    auto* controller = Controller();
                    for (const auto& entry : preset.value("ControllerProperties", json::array())) {
                        const auto name = entry.get<std::string>();
                        capture(name, [&] {
                            auto* property = CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(controller->GetClassPrivate(), to_wstring(name)));
                            if (!property) throw std::runtime_error("Controller property is not an object reference.");
                            return property->GetObjectPropertyValue(property->ContainerPtrToValuePtr<void>(controller));
                        });
                    }
                    if (preset.value("IncludePlayer", false)) result["player"] = Capture(Pawn(controller));
                    if (preset.value("IncludeControllerComponents", false)) {
                        result["controller"] = Capture(controller);
                        auto* componentClass = Find<UClass*>(TEXT("/Script/Engine.ActorComponent"));
                        if (!componentClass) throw std::runtime_error("ActorComponent class unavailable.");
                        ActorHelper::FunctionCall call(controller, TEXT("/Script/Engine.Actor:K2_GetComponentsByClass"));
                        call.Arg(TEXT("ComponentClass"), componentClass).Invoke();
                        TArray<UObject*> components; call.MoveResult(&components, sizeof(components));
                        int count = 0;
                        for (auto* component : components) if (component && count++ < 128)
                            capture(Path(component), [&] { return component; });
                        result["controllerComponentsTruncated"] = count > 128;
                    }
                } catch (const std::exception& error) { result["errors"].push_back({{"target", "local player"}, {"error", error.what()}}); }
            }
            result=WithDiagnosticOrigin(std::move(result),captureOrigin);
            const auto file = Export(result, "Preset-" + preset.at("Name").get<std::string>());
            const auto message = "Saved runtime/" + file + " (" + std::to_string(result["errors"].size()) + " errors).";
            std::lock_guard lock(mutex); snapshot = std::move(result); status = message; busy = false; return;
        }
        if(request.action==Action::TraceSelect) {
            auto* object=Find(to_wstring(request.text).c_str());
            if(!IsTraceInstance(object))throw std::runtime_error("Target unloaded or is a class/template. Search again for a live instance.");
            std::lock_guard lock(mutex);
            traceTargetPath=Path(object);selectedTargetResolver=nullptr;
            status="Trace target selected. Return to step 3 to start recording.";busy=false;return;
        }
        if (request.action == Action::Browse || request.action == Action::TraceBrowse) {
            std::vector<std::string> found;
            const auto limit = static_cast<size_t>(std::clamp(request.objectLimit, 1, 500));
            const auto needle = Lower(request.text);
            UObjectGlobals::ForEachUObject([&](UObject* object, int32_t, int32_t) -> LoopAction {
                if (object && found.size() < limit && (request.action!=Action::TraceBrowse || IsTraceInstance(object))) {
                    auto path = Path(object);
                    if (Lower(path).find(needle) != std::string::npos) found.push_back(std::move(path));
                }
                return found.size()>=limit ? LoopAction::Break : LoopAction::Continue;
            });
            std::sort(found.begin(), found.end());
            std::lock_guard lock(mutex);
            if(request.action==Action::TraceBrowse) {
                traceTargetMatches=std::move(found);
                status=std::to_string(traceTargetMatches.size())+" instance matches. Choose the world actor or widget, not a data asset; narrow the search if capped.";
                busy=false;return;
            }
            matches = std::move(found);
            objectSearchQuery=request.text;
            completedObjectResultLimit = static_cast<int>(limit);
            status = std::to_string(matches.size()) + " loaded matches (limit " + std::to_string(limit)
                + "). Select one to inspect; narrow the search if capped.";
            busy = false; return;
        }
        if (request.action == Action::Object) {
            auto wide = to_wstring(request.text);
            auto* object = Find(wide.c_str());
            if (!object) throw std::runtime_error("Object unloaded since search. Search again.");
            if(IsTraceInstance(object)) {
                std::lock_guard lock(mutex);traceTargetPath=Path(object);selectedTargetResolver=nullptr;
            }
            if (object->IsA(UClass::StaticClass()) || object->IsA(UScriptStruct::StaticClass()) || object->IsA(UFunction::StaticClass())) {
                auto* type = static_cast<UStruct*>(object);
                result = TypeMetadata(type);
                result["hierarchy"] = json::array();
                for (auto* parent = type->GetSuperStruct(); parent; parent = parent->GetSuperStruct())
                    result["hierarchy"].push_back({{"type", Path(parent)}, {"fields", Fields(parent)}});
            } else result = Capture(object);
        } else {
            auto* controller = Controller();
            auto* pawn = Pawn(controller);
            if (!pawn) throw std::runtime_error("Local pawn unavailable. Finish entering the world.");
            if (request.action == Action::Player) {
                result = Capture(pawn);
                result["controller"] = Describe(controller);
            } else {
                auto* camera = ActorHelper::GetObjectRef(controller, TEXT("PlayerCameraManager"));
                if (!camera) throw std::runtime_error("Local camera unavailable.");
                ActorHelper::FunctionCall location(camera, TEXT("/Script/Engine.PlayerCameraManager:GetCameraLocation"));
                ActorHelper::FunctionCall rotation(camera, TEXT("/Script/Engine.PlayerCameraManager:GetCameraRotation"));
                location.Invoke(); rotation.Invoke();
                const auto start = location.Result<FVector>();
                const auto rot = rotation.Result<FRotator>();
                constexpr double radians = 3.14159265358979323846 / 180;
                const double pitch = rot.GetPitch() * radians, yaw = rot.GetYaw() * radians;
                FVector end(start.X() + request.range * std::cos(pitch) * std::cos(yaw),
                    start.Y() + request.range * std::cos(pitch) * std::sin(yaw),
                    start.Z() + request.range * std::sin(pitch));
                FVector impact{}; std::string error; UObject* component = nullptr;
                if (!UECustom::UKismetSystemLibrary::LineTraceGround(pawn, start, end,
                        {static_cast<AActor*>(pawn)}, impact, error, &component))
                    throw std::runtime_error(error.empty() ? "No blocking visibility hit. Aim at a closer solid surface and capture again." : error);
                if (!component) throw std::runtime_error("Hit had no inspectable component.");
                ActorHelper::FunctionCall owner(component, TEXT("/Script/Engine.ActorComponent:GetOwner"));
                owner.Invoke();
                auto* hitActor=owner.Result<UObject*>();
                if(!IsTraceInstance(hitActor))throw std::runtime_error("Hit has no live actor. Aim at the object and try again.");
                if(request.action==Action::TraceTarget) {
                    std::lock_guard lock(mutex);traceTargetPath=Path(hitActor);selectedTargetResolver=nullptr;
                    status="Target selected from the crosshair. Check its path below before recording.";busy=false;return;
                }
                result = Capture(hitActor);
                {std::lock_guard lock(mutex);traceTargetPath=Path(hitActor);selectedTargetResolver=nullptr;}
                result["hit"] = {{"component", Path(component)}, {"impact", {impact.X(), impact.Y(), impact.Z()}}, {"rangeCm", request.range}};
            }
        }
        result=WithDiagnosticOrigin(std::move(result),captureOrigin);
        std::lock_guard lock(mutex); snapshot = std::move(result); busy = false;
        status = "Snapshot captured. Open Results to filter fields, copy paths, or export JSON.";
    } catch (const std::exception& error) {
        std::lock_guard lock(mutex); busy = false; snapshot = nullptr; status = error.what();desktopRequestSucceeded=false;
    }
}
}
