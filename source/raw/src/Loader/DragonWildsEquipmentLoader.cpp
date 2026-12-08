#include "Loader/DragonWildsEquipmentLoader.h"
#include "Loader/SurgeNativeContract.h"
#include "Loader/EquipmentShadowveil.h"
#include "Loader/EquipmentAmmoFamilies.h"
#include "Loader/DefinitionRegistry.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "Unreal/UObject.hpp"
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Helpers/Casting.hpp"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include "Utility/StructuredDiagnosticB3C.h"
#include "Runtime/GameplayTagAutoEnroll.h"
#include "Runtime/Storefront.h"
#include <Windows.h>
#include <safetyhook.hpp>
#include <atomic>
#include <cstring>
#include <vector>

using namespace RC;
using namespace RC::Unreal;
namespace DragonWilds {
namespace {
std::array<safetyhook::MidHook, 8> Hooks;
std::vector<RC::StringType> LegPaths;
std::atomic<bool> Active{false};
std::atomic<unsigned> Observed{0};
uintptr_t ImageBase{};
uint32_t ExecutableTimestamp{},ExecutableImageSize{};
const NativeHookContract::Profile<SurgeNative::Site>* SelectedProfile{};

bool UsesGamePassSurgeContract() noexcept {
    return SelectedProfile
        && SelectedProfile->timestamp == SurgeNative::GamePassTimestamp
        && SelectedProfile->imageSize == SurgeNative::GamePassImageSize;
}

bool UsesRbxStaminaCostContract() noexcept {
    return UsesGamePassSurgeContract()
        || (SelectedProfile
            && SelectedProfile->timestamp == SurgeNative::LuminanceSteamTimestamp
            && SelectedProfile->imageSize == SurgeNative::LuminanceSteamImageSize);
}

UObject* ObjectRef(UObject* owner, const TCHAR* name) {
    if (!owner || !owner->GetClassPrivate()) return nullptr;
    auto* field = CastField<FObjectPropertyBase>(PropertyHelper::GetPropertyByName(owner->GetClassPrivate(), name));
    if (!field || field->GetElementSize() != sizeof(UObject*)) return nullptr;
    return *field->ContainerPtrToValuePtr<UObject*>(owner);
}

bool WearsSurgeLegs(uintptr_t address, unsigned site) noexcept {
    if (!Active.load(std::memory_order_acquire) || !address) return false;
    try {
        auto* component = reinterpret_cast<UObject*>(address);
        auto* player = ObjectRef(component, TEXT("PlayerCharacter"));
        if (!player) return false;
        auto* equipment = ObjectRef(player, TEXT("PlayerEquipmentComponent"));
        if (!equipment) return false;
        auto* legs = ObjectRef(equipment, TEXT("CurrentLegsWearable"));
        if (!legs) return false;
        const auto path = legs->GetPathName();
        for (const auto& allowed : LegPaths) {
            if (path != allowed) continue;
            const unsigned bit = 1u << site;
            if (!(Observed.fetch_or(bit, std::memory_order_relaxed) & bit))
                PS::Log<LogLevel::Verbose>(TEXT("Equipment Surge: native path {} observed for configured legs.\n"), site);
            return true;
        }
    } catch (...) {
        Active.store(false, std::memory_order_release);
        // Do not unwind through native game code.
    }
    return false;
}
void Select(safetyhook::Context& c) { if (WearsSurgeLegs(c.rbx, 0)) c.rcx = (c.rcx & ~uintptr_t{255}) | 1; }
void ValidateRequest(safetyhook::Context& c) { if (WearsSurgeLegs(c.rcx - 0xc0, 1)) c.rip = ImageBase + SelectedProfile->sites[1].resume; }
void StaminaGate(safetyhook::Context& c) { if (WearsSurgeLegs(c.rbx, 2)) c.rip = ImageBase + SelectedProfile->sites[2].resume; }
void StaminaQuery(safetyhook::Context& c) { if (WearsSurgeLegs(c.rbx, 3)) c.rip = ImageBase + SelectedProfile->sites[3].resume; }
void StaminaCost(safetyhook::Context& c) { if (WearsSurgeLegs(UsesRbxStaminaCostContract() ? c.rbx : c.rdi, 4)) c.rip = ImageBase + SelectedProfile->sites[4].resume; }
void Animation(safetyhook::Context& c) { if (WearsSurgeLegs(UsesGamePassSurgeContract() ? c.rsi : c.rbx, 5)) c.rip = ImageBase + SelectedProfile->sites[5].resume; }
void ServerCharges(safetyhook::Context& c) { if (WearsSurgeLegs((UsesGamePassSurgeContract() ? c.rbp : c.rdi) - 0xc0, 6)) c.rip = ImageBase + SelectedProfile->sites[6].resume; }
void ClientCharges(safetyhook::Context& c) { if (WearsSurgeLegs(c.rbx - 0xc0, 7)) c.rip = ImageBase + SelectedProfile->sites[7].resume; }
constexpr safetyhook::MidHookFn Callbacks[]{Select, ValidateRequest, StaminaGate, StaminaQuery, StaminaCost, Animation, ServerCharges, ClientCharges};

void ResetHooks() {
    Active.store(false, std::memory_order_release);
    for (auto& hook : Hooks) hook = {};
}
bool Install(const TCHAR*& failure) {
    failure = TEXT("invalid executable headers");
    ImageBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(ImageBase);
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 4096) return false;
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(ImageBase + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return false;
    ExecutableTimestamp=nt->FileHeader.TimeDateStamp;
    ExecutableImageSize=nt->OptionalHeader.SizeOfImage;
    const auto lane = PS::Storefront::CurrentNativeLane();
    if (lane != PS::Storefront::NativeLane::SteamNative
        && lane != PS::Storefront::NativeLane::GamePassNative) {
        failure = TEXT("Surge/Dash native contract requires a verified Steam/Epic or Game Pass lane");
        return false;
    }
    failure = TEXT("unsupported executable build");
    SelectedProfile = NativeHookContract::Select(ExecutableTimestamp, ExecutableImageSize, SurgeNative::Profiles);
    if (!SelectedProfile) return false;
    if ((lane == PS::Storefront::NativeLane::GamePassNative) != UsesGamePassSurgeContract()) {
        failure = TEXT("Surge/Dash native contract does not match the active storefront lane");
        return false;
    }
    failure = TEXT("native hook or resume bytes differ");
    if (!NativeHookContract::Validate(std::span(reinterpret_cast<const unsigned char*>(ImageBase), SelectedProfile->imageSize), SelectedProfile->sites)) return false;
    failure = TEXT("native hook creation failed");
    for (size_t i = 0; i < Hooks.size(); ++i) {
        auto hook = safetyhook::MidHook::create(reinterpret_cast<void*>(ImageBase + SelectedProfile->sites[i].rva),
            Callbacks[i], safetyhook::MidHook::StartDisabled);
        if (!hook) { ResetHooks(); return false; }
        Hooks[i] = std::move(*hook);
    }
    failure = TEXT("native hook activation failed");
    for (auto& hook : Hooks) if (!hook.enable()) { ResetHooks(); return false; }
    Active.store(true, std::memory_order_release);
    return true;
}

UObject* ResolveAsset(const std::string& path) {
    const auto wide=RC::to_generic_string(path);
    auto* object=UECustom::UObjectGlobals::StaticFindObject(nullptr,nullptr,wide.c_str(),false);
    if(object)return object;
    UECustom::TSoftObjectPtr<UObject> soft{UECustom::FSoftObjectPath(wide)};
    return UECustom::UKismetSystemLibrary::LoadAsset_Blocking(soft);
}

void ApplyEffects(UObject* item,const EquipmentEffectRules::Assignment& rule) {
    auto* property=CastField<FArrayProperty>(PropertyHelper::GetPropertyByName(item->GetClassPrivate(),TEXT("GrantedEffects")));
    if(!property)throw std::runtime_error("item does not expose a GrantedEffects array");
    nlohmann::json effects=nlohmann::json::array();
    for(const auto& effect:rule.effects) {
        if(effect.starts_with('/'))effects.push_back(effect);
        else {
            const auto found=DefinitionRegistry::Effects.find(effect);
            if(found==DefinitionRegistry::Effects.end() || !found->second)
                throw std::runtime_error("unknown gameplay-effect alias: "+effect);
            effects.push_back(RC::to_string(found->second->GetPathName()));
        }
    }
    if(rule.mode==EquipmentEffectRules::Mode::Clear)effects=nlohmann::json::array();
    else if(rule.mode==EquipmentEffectRules::Mode::Append)effects=PropertyHelper::BuildAppendValue(property,effects);
    PropertyHelper::CopyJsonValueToContainer(item,property,effects);
}

void ApplyField(UObject* item,const TCHAR* field,const std::optional<std::string>& value) {
    if(!value)return;
    auto* property=PropertyHelper::GetPropertyByName(item->GetClassPrivate(),field);
    if(!property)throw std::runtime_error("item does not expose the requested equipment field");
    PropertyHelper::CopyJsonValueToContainer(item,property,*value);
}

void ApplyReflectedProperties(UObject* item,const nlohmann::json& values) {
    if(values.empty())return;
    // Resolve the entire requested surface before the first write. This keeps
    // misspellings and version-mismatched fields from producing partial rules.
    std::vector<std::pair<FProperty*,const nlohmann::json*>> fields;
    fields.reserve(values.size());
    for(const auto& [name,value]:values.items()) {
        auto* property=PropertyHelper::GetPropertyByName(
            item->GetClassPrivate(),RC::to_generic_string(name));
        if(!property)throw std::runtime_error("item does not expose reflected field: "+name);
        fields.emplace_back(property,&value);
    }
    for(const auto& [property,value]:fields)
        PropertyHelper::CopyJsonValueToContainer(item,property,*value);
}
}

DragonWildsEquipmentLoader::DragonWildsEquipmentLoader() : DragonWildsModLoaderBase("equipment") {
    SetDisplayName(TEXT("Equipment Loader"));
}
DragonWildsEquipmentLoader::~DragonWildsEquipmentLoader() { ShutdownEquipmentAmmoFamilies(); ShutdownEquipmentShadowveil(); ResetHooks(); LegPaths.clear(); Observed.store(0, std::memory_order_relaxed); }
bool DragonWildsEquipmentLoader::CanInitialize(const EEngineLifecyclePhase& phase) {
    return phase == EEngineLifecyclePhase::PostEngineInit;
}
void DragonWildsEquipmentLoader::OnLoad(const std::filesystem::path& path, const RC::StringType& owner, const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::PostEngineInit || m_finalized) return;
    PS::JsonHelpers::ParseJsonFilesInPathWithSource(path, [&](const nlohmann::json& data,const std::filesystem::path& relative) {
        try { EquipmentRules::Merge(m_rules, data); }
        catch(const std::exception& e) {
            PS::StructuredDiagnosticB3C::Report("RS-EQP-006","Error","Skipped","EquipmentLoader",
                "Equipment definition rejected",e.what(),RC::to_string(owner),
                PS::StructuredDiagnosticB2::Utf8Path(relative),{},"Validation");
            throw;
        }
    });
}
void DragonWildsEquipmentLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase == EEngineLifecyclePhase::GameInstanceInit && m_finalized && !m_ammoApplied) {
        m_ammoApplied = true;
        m_rules.gameplayTags.clear();
        if (!m_rules.ammo.empty()) {
            try {
                const auto ammo = InitializeEquipmentAmmoFamilies(std::move(m_rules.ammo));
                PS::RoutineLog("equipment", TEXT("ammo families={} listed weapons={} listed ammo={} unresolved={} weapons given native ammo={} (ranged={} runes={}) late weapons covered={}.\n"),
                    ammo.families, ammo.listedWeapons, ammo.listedAmmo, ammo.unresolved, ammo.defaulted,
                    ammo.guardRanged ? TEXT("yes") : TEXT("no"),
                    ammo.guardRunes ? TEXT("yes") : TEXT("no"),
                    ammo.spawnHook ? TEXT("yes") : TEXT("no"));
                if (ammo.families || ammo.listedWeapons || ammo.listedAmmo || ammo.unresolved)
                    PS::LoaderSummary("equipment", ammo.families + ammo.listedWeapons + ammo.listedAmmo, 0,
                        ammo.listedWeapons + ammo.listedAmmo, 0, ammo.unresolved);
            } catch (const std::exception& error) {
                PS::Log<LogLevel::Error>(TEXT("[loader=equipment] Ammo families were not applied: {}. Other equipment rules remain active.\n"), PS::ToWideSafe(error.what()));
            }
            m_rules.ammo.clear();
        }
        if (!m_rules.magicAmmo.empty()) {
            try {
                const auto magic = InitializeEquipmentMagicAmmo(std::move(m_rules.magicAmmo));
                PS::RoutineLog("equipment", TEXT("magic ammo items={} spell map entries={} unresolved={}.\n"),
                    magic.items, magic.collections, magic.unresolved);
                if (magic.items || magic.unresolved)
                    PS::LoaderSummary("equipment", magic.items, 0,
                        magic.items > magic.unresolved ? magic.items - magic.unresolved : 0, 0, magic.unresolved);
            } catch (const std::exception& error) {
                PS::Log<LogLevel::Error>(TEXT("[loader=equipment] MagicAmmo bindings were not applied: {}. Other equipment rules remain active.\n"), PS::ToWideSafe(error.what()));
            }
            m_rules.magicAmmo.clear();
        }
        return;
    }
    if (phase != EEngineLifecyclePhase::PostEngineInit || m_finalized) return;
    m_finalized = true;
    PS::GameplayTagAutoEnroll::BindGameThread();
    {
        std::map<std::string, std::string> customTags = m_rules.gameplayTags;
        for (const auto& [familyId, family] : m_rules.ammo) {
            customTags.try_emplace(family.tag, "RuneSchema ammo family " + familyId);
        }
        for (const auto& [ammoPath, binding] : m_rules.magicAmmo) {
            (void)ammoPath;
            if (binding.category && !binding.category->empty() && *binding.category != "None")
                customTags.try_emplace(*binding.category, "RuneSchema magic ammo category");
        }
        for (const auto& [itemPath, rule] : m_rules.items) {
            (void)itemPath;
            if (!rule.properties.is_object()) continue;
            for (const char* fieldName : {"Category", "RequiredAmmoCategory", "ExcludedAmmoCategory"}) {
                if (const auto it = rule.properties.find(fieldName); it != rule.properties.end())
                    PS::GameplayTagsPak::Detail::ExtractTagFromJsonField(*it, customTags, "RuneSchema equipment tag");
            }
        }
        PS::GameplayTagAutoEnroll::EnsureRegistered(customTags);
    }
    size_t effectItems=0,errors=0;
    for(const auto& [path,rule]:m_rules.effects)try {
        auto* item=ResolveAsset(path);
        if(!item)throw std::runtime_error("item asset did not resolve");
        ApplyEffects(item,rule);
        ++effectItems;
    }catch(const std::exception& error) {
        ++errors;
        const bool missing=std::string_view(error.what())=="item asset did not resolve";
        if (!PS::StructuredDiagnosticB3C::Report(missing?"RS-EQP-001":"RS-EQP-002","Error","Failed","EquipmentLoader",
            missing?"Equipment target unavailable":"Equipment effect rule rejected",error.what(),{},{},path,"Application"))
            PS::Log<LogLevel::Error>(TEXT("Equipment effects '{}': {}.\n"),RC::to_generic_string(path),PS::ToWideSafe(error.what()));
    }
    m_rules.effects.clear();
    size_t configuredItems=0;
    for(const auto& [path,rule]:m_rules.items)try {
        auto* item=ResolveAsset(path);
        if(!item)throw std::runtime_error("item asset did not resolve");
        ApplyField(item,TEXT("AssociatedSkill"),rule.associatedSkill);
        ApplyField(item,TEXT("SkillUsed"),rule.skillUsed);
        ApplyField(item,TEXT("SkillPerkRequiredToEquip"),rule.skillPerkRequiredToEquip);
        ApplyReflectedProperties(item,rule.properties);
        if(rule.grantedEffects)ApplyEffects(item,*rule.grantedEffects);
        ++configuredItems;
    }catch(const std::exception& error) {
        ++errors;
        const bool missing=std::string_view(error.what())=="item asset did not resolve";
        if (!PS::StructuredDiagnosticB3C::Report(missing?"RS-EQP-001":"RS-EQP-003","Error","Failed","EquipmentLoader",
            missing?"Equipment target unavailable":"Equipment field rule rejected",error.what(),{},{},path,"Application"))
            PS::Log<LogLevel::Error>(TEXT("Equipment item '{}': {}. Other item rules continue.\n"),RC::to_generic_string(path),PS::ToWideSafe(error.what()));
    }
    m_rules.items.clear();
    const auto shadowveil=InitializeEquipmentShadowveil(m_rules.shadowveil);
    m_rules.shadowveil.clear();
    const auto surgeCount=m_rules.surge.size();
    for (const auto& [path, enabled] : m_rules.surge) LegPaths.push_back(RC::to_generic_string(path));
    m_rules.surge.clear();
    bool surgeEnabled=false;
    bool surgeServer=false;
    if (!LegPaths.empty()) {
        const TCHAR* failure{};
        if (Install(failure)) {
            surgeEnabled=true;
            surgeServer=SelectedProfile->timestamp == SurgeNative::ServerTimestamp;
            PS::Log<LogLevel::Verbose>(TEXT("Equipment Surge ({}): {} leg items; 8 native sites validated.\n"),
                surgeServer ? TEXT("server") : TEXT("client"), LegPaths.size());
        } else {
            PS::StructuredDiagnosticB3C::Report("RS-EQP-004","Warning","Blocked","EquipmentLoader",
                "Native equipment capability unavailable","Surge/Dash native hook contract was unavailable; other equipment rules remain active.",
                {},{}, {},"Finalization");
            if(ExecutableTimestamp && ExecutableImageSize)
            PS::Log<LogLevel::Normal>(TEXT("[CAPABILITY][equipment.surge-native][inactive] {} (exe 0x{:08X}/0x{:X}); other equipment capabilities remain available.\n"),failure,ExecutableTimestamp,ExecutableImageSize);
        else PS::Log<LogLevel::Normal>(TEXT("[CAPABILITY][equipment.surge-native][inactive] {}; other equipment capabilities remain available.\n"), failure);
        }
    }
    if (shadowveil.enabled || surgeEnabled)
        PS::Log<LogLevel::Verbose>(TEXT("[loader=equipment] lane={} shadowveil={} surge={}.\n"),
            (shadowveil.enabled ? shadowveil.server : surgeServer) ? TEXT("server") : TEXT("client"),
            shadowveil.enabled ? shadowveil.wearables : 0, surgeEnabled ? surgeCount : 0);
    const auto behaviorItems=(shadowveil.enabled?shadowveil.wearables:0)+(surgeEnabled?surgeCount:0);
    if(effectItems||configuredItems||behaviorItems||errors)
        PS::LoaderSummary("equipment",effectItems+configuredItems+behaviorItems,
            0,effectItems+configuredItems+behaviorItems,0,errors);
    PS::Log<LogLevel::Verbose>(TEXT("[CAPABILITY][equipment] reflected item fields, GrantedEffects, cooked visuals, NPC equipment and native replication remain independent of optional native behavior bindings.\n"));
}
void DragonWildsEquipmentLoader::OnAutoReload(const RC::StringType& owner, const std::filesystem::path&) {
    if (!PS::StructuredDiagnosticB3C::Report("RS-EQP-005","Warning","Deferred","EquipmentLoader",
        "Equipment behavior reload deferred","Equipment behavior rule changes require restarting the game.",RC::to_string(owner), {},{},"Reload"))
        PS::Log<LogLevel::Warning>(TEXT("Equipment behavior rule changes require restarting the game.\n"));
}
}
