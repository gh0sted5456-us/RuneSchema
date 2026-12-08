#include "Loader/BinkVideoResolver.h"
#include "Loader/CharacterSelectUiFix.h"
#include "Loader/DragonWildsSkillLoader.h"
#include "Generator/CharacterNativeData.h"
#include "Loader/PlayerActivityEvents.h"
#include "Loader/SkillPerkIndex.h"
#include "Loader/SpellBookSkillOrderFix.h"
#include "Generator/EventParameters.h"
#include "Utility/Config.h"
#include "Runtime/BuildingPolicy/WorldEffects.h"
#include "SDK/Helper/EquipmentDelivery.h"
#include "SDK/Structs/FSoftObjectPtr.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Helper/ActorHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "Unreal/Property/FMapProperty.hpp"
#include "Utility/JsonHelpers.h"
#include "Utility/Logging.h"
#include "Unreal/UClass.hpp"
#include "Unreal/UFunction.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/Property/FEnumProperty.hpp"
#include "Unreal/CoreUObject/UObject/FStrProperty.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Helpers/String.hpp"
#include <chrono>
#include <cstring>

// [loaderLogging] skills: routine skill lines (declared files, hooks seen, triggers applied, spell XP switches).
static bool SkillDetail() { const auto* config = PS::PSConfig::Get(); return config && config->IsLoaderLoggingEnabled("skills"); }

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
namespace {
UClass* FindClass(const TCHAR* path) { return UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, path, false); }

// Why an ApplyEffect asset cannot be applied, or empty when it can.
std::string EffectProblem(UObject* effect) {
    static auto* effectType = FindClass(TEXT("/Script/Dominion.DominionGameplayEffectData"));
    if (!effectType) return "cannot be checked: /Script/Dominion.DominionGameplayEffectData is missing";
    if (!effect) return "did not load: check the path, and that its pak and everything it references are installed";
    if (!effect->IsA<UClass>()) return "is a " + to_string(effect->GetClassPrivate()->GetName()) + ", not a class: use the class path ending in _C";
    if (!static_cast<UClass*>(effect)->IsChildOf(effectType)) return "is a class, but not a DominionGameplayEffectData";
    return {};
}

// Reads a bool, integer, enum, name or string parameter for a Where check. Unsupported types never match.
nlohmann::json ReadParameter(UFunction* function, void* parameters, const std::string& name) {
    if (!parameters) return nullptr;
    auto* property = function->FindProperty(FName(PS::ToWideSafe(name).c_str(), FNAME_Find));
    if (!property || !property->HasAnyPropertyFlags(CPF_Parm) || property->GetOffset_Internal() < 0
        || property->GetOffset_Internal() + property->GetSize() > function->GetParmsSize()) return nullptr;
    if (auto* flag = CastField<FBoolProperty>(property)) return flag->GetPropertyValueInContainer(parameters);
    auto* value = property->ContainerPtrToValuePtr<void>(parameters);
    if (auto* number = CastField<FIntProperty>(property)) return *static_cast<int32_t*>(value);
    if (auto* wide = CastField<FInt64Property>(property)) return *static_cast<int64_t*>(value);
    if (auto* byte = CastField<FByteProperty>(property)) return static_cast<int>(*static_cast<uint8_t*>(value));
    if (auto* enumeration = CastField<FEnumProperty>(property)) {
        auto* underlying = enumeration->GetUnderlyingProperty();
        if (auto* small = CastField<FByteProperty>(underlying)) return static_cast<int>(*static_cast<uint8_t*>(value));
        if (auto* larger = CastField<FIntProperty>(underlying)) return *static_cast<int32_t*>(value);
        return nullptr;
    }
    if (auto* label = CastField<FNameProperty>(property)) return to_string(static_cast<FName*>(value)->ToString());
    if (auto* object = CastField<FObjectPropertyBase>(property)) {
        auto* target = object->GetObjectPropertyValue(value);
        return target ? to_string(target->GetPathName()) : std::string{};
    }
    if (auto* text = CastField<FStrProperty>(property)) {
        const auto& chars = static_cast<FString*>(value)->GetCharArray();
        return chars.Num() > 1 && chars.GetData() ? to_string(StringType(chars.GetData(), chars.Num() - 1)) : std::string{};
    }
    return nullptr;
}

// Empty when `name` is a parameter ReadParameter can compare, else why not.
std::string WhereProblem(UFunction* function, const std::string& name) {
    auto* property = function->FindProperty(FName(PS::ToWideSafe(name).c_str(), FNAME_Find));
    if (!property || !property->HasAnyPropertyFlags(CPF_Parm)) return "has no parameter '" + name + "'";
    if (CastField<FBoolProperty>(property) || CastField<FIntProperty>(property) || CastField<FInt64Property>(property) || CastField<FByteProperty>(property)
        || CastField<FEnumProperty>(property) || CastField<FNameProperty>(property) || CastField<FObjectPropertyBase>(property) || CastField<FStrProperty>(property)) return {};
    return "parameter '" + name + "' is a type Where can't compare (use bool, integer, enum number, name, string or object path)";
}

UObject* ObjectParameter(UFunction* function, void* parameters, const std::string& name) {
    if (!parameters) return nullptr;
    auto* property = CastField<FObjectPropertyBase>(function->FindProperty(FName(PS::ToWideSafe(name).c_str(), FNAME_Find)));
    if (!property || !property->HasAnyPropertyFlags(CPF_Parm) || property->GetOffset_Internal() < 0
        || property->GetOffset_Internal() + property->GetSize() > function->GetParmsSize()) return nullptr;
    return property->GetObjectPropertyValue(property->ContainerPtrToValuePtr<void>(parameters));
}

// Walks from the hooked object to the owning player controller: component -> actor,
// pawn -> Controller, other actor -> Owner. Non-player subjects resolve to null.
UObject* ResolveController(UObject* subject) {
    static auto* controllerType = FindClass(TEXT("/Script/Dominion.DominionPlayerControllerBase"));
    static auto* pawnType = FindClass(TEXT("/Script/Engine.Pawn"));
    static auto* actorType = FindClass(TEXT("/Script/Engine.Actor"));
    if (!controllerType || !pawnType || !actorType) return nullptr;
    for (int hop = 0; subject && hop < 6; ++hop) {
        if (subject->IsA(controllerType)) return subject;
        if (!subject->IsA(actorType)) { subject = subject->GetOuterPrivate(); continue; }
        subject = ActorHelper::GetObjectRef(subject, subject->IsA(pawnType) ? STR("Controller") : STR("Owner"));
    }
    return nullptr;
}

// Each spell cast passes through here on the host before its damage awards XP.
constexpr const char* SpellCastEvent = "/Script/Dominion.PlayerModularAbilityComponent:Multicast_SendPayloadForAbility";
constexpr const char* LegacySpellCastEvent = "/Script/Dominion.PlayerMagicComponent:Multicast_SendPayloadForSpellCasting";

std::string NormalizeHookFunctionPath(const std::string& path) {
    if (path == LegacySpellCastEvent) {
        if (!UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, PS::ToWideSafe(LegacySpellCastEvent).c_str(), false)
            && UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, PS::ToWideSafe(SpellCastEvent).c_str(), false))
            return SpellCastEvent;
    } else if (path == SpellCastEvent) {
        if (!UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, PS::ToWideSafe(SpellCastEvent).c_str(), false)
            && UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, PS::ToWideSafe(LegacySpellCastEvent).c_str(), false))
            return LegacySpellCastEvent;
    }
    return path;
}

std::string HookShortName(const std::string& fullPath) {
    const auto sep = fullPath.rfind(':');
    return sep == std::string::npos ? fullPath : fullPath.substr(sep + 1);
}
// A skill's XP changed (SkillData, CurrentXP, PreviousXP): the Blueprint skill component's event and its native declaration.
constexpr const char* SkillXPChangedEvent = "/Game/Gameplay/Character/Components/BP_Components_Skill.BP_Components_Skill_C:BP_OnSkillXPChanged";
constexpr const char* NativeSkillXPChangedEvent = "/Script/Dominion.SkillComponent:BP_OnSkillXPChanged";

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// PlayerModularAbilityComponent.AbilityDamageXpEvent (Luminance) / PlayerMagicComponent.SpellDamageXpEvent {DataTable, RowName}.
struct SpellXPEvent { FObjectPropertyBase* Table = nullptr; FNameProperty* Row = nullptr; void* Value = nullptr; };
SpellXPEvent FindSpellXPEvent(UObject* magic) {
    auto* handle = CastField<FStructProperty>(magic->GetClassPrivate()->GetPropertyByNameInChain(STR("AbilityDamageXpEvent")));
    if (!handle) handle = CastField<FStructProperty>(magic->GetClassPrivate()->GetPropertyByNameInChain(STR("SpellDamageXpEvent")));
    auto* tableField = handle && handle->GetStruct() ? CastField<FObjectPropertyBase>(handle->GetStruct()->FindProperty(FName(STR("DataTable"), FNAME_Find))) : nullptr;
    auto* rowField = handle && handle->GetStruct() ? CastField<FNameProperty>(handle->GetStruct()->FindProperty(FName(STR("RowName"), FNAME_Find))) : nullptr;
    if (!tableField || !rowField) throw std::runtime_error("PlayerModularAbilityComponent.AbilityDamageXpEvent changed");
    return {tableField, rowField, handle->ContainerPtrToValuePtr<void>(magic)};
}
void WriteSpellXPEvent(const SpellXPEvent& event, UObject* table, FName row) {
    // A plain object pointer; UE4SS v4 has no SetObjectPropertyValue on UE 5.6, so write it directly after checking the field.
    auto* hard = CastField<FObjectProperty>(event.Table);
    if (!hard || hard->GetSize() != sizeof(UObject*) || (table && hard->GetPropertyClass() && !table->IsA(hard->GetPropertyClass().Get())))
        throw std::runtime_error("SpellDamageXpEvent.DataTable is not a plain DataTable pointer");
    std::memcpy(event.Table->ContainerPtrToValuePtr<void>(event.Value), &table, sizeof(table));
    if (event.Table->GetObjectPropertyValue(event.Table->ContainerPtrToValuePtr<void>(event.Value)) != table) throw std::runtime_error("the XP event table could not be set");
    *event.Row->ContainerPtrToValuePtr<FName>(event.Value) = row;
}
} // namespace

struct DragonWildsSkillLoader::ActiveEffects {
    struct Entry { std::unique_ptr<PS::Buildings::WorldEffects::Effect> Effect; std::string Path; std::vector<std::string> EndOn; };
    std::map<UObject*, std::vector<Entry>> ByPawn;
    // Drops entries whose effect has ended by itself (duration) or whose target is gone.
    void Prune(std::vector<Entry>& entries) {
        std::erase_if(entries, [](Entry& entry) {
            try { return !entry.Effect || !PS::Buildings::WorldEffects::Exists(*entry.Effect); } catch (...) { return true; }
        });
    }
    template<class Match> std::size_t Remove(UObject* pawn, Match&& match) {
        const auto found = ByPawn.find(pawn);
        if (found == ByPawn.end()) return 0;
        Prune(found->second);
        std::size_t removed = 0;
        std::erase_if(found->second, [&](Entry& entry) {
            if (!match(entry)) return false;
            try { entry.Effect->Remove(); ++removed; } catch (...) {}
            return true;
        });
        if (found->second.empty()) ByPawn.erase(found);
        return removed;
    }
};

DragonWildsSkillLoader::DragonWildsSkillLoader() : DragonWildsModLoaderBase("skills"), m_active(std::make_unique<ActiveEffects>()) {
    SetDisplayName(TEXT("Skills Loader"));
}

DragonWildsSkillLoader::~DragonWildsSkillLoader() {
    PS::ProcessEventDispatch::Remove(m_route);
    PS::ProcessEventDispatch::Remove(m_watchRoute);
    PS::ProcessEventDispatch::Remove(m_indexRoute);
    PS::ProcessEventDispatch::Remove(m_charSelectLayoutRoute);
    PS::ProcessEventDispatch::Remove(m_spellBookOrderRoute);
    PS::ProcessEventDispatch::Remove(m_spellRoute);
    PS::ProcessEventDispatch::Remove(m_layoutRoute);
    // Undo what perks applied, through the same path as RemoveEffect.
    if (m_active) {
        std::vector<UObject*> pawns;
        for (const auto& [pawn, entries] : m_active->ByPawn) pawns.push_back(pawn);
        for (auto* pawn : pawns)
            try { (void)m_active->Remove(pawn, [](const ActiveEffects::Entry&) { return true; }); } catch (...) {}
    }
    // Give each still-live PlayerMagicComponent its own spell-damage XP event back.
    for (const auto& [magic, original] : m_spellOriginals) {
        if (original.Component.Get() != magic || magic->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed | RF_FinishDestroyed))) continue;
        try { WriteSpellXPEvent(FindSpellXPEvent(magic), original.Table, original.Row); } catch (...) {}
    }
    m_spellOriginals.clear();
    PS::SkillDefinitions::Registry::Get().Clear();
    PS::SkillDefinitions::NewSkillRegistry::Get().Clear();
    PS::SkillDefinitions::GameSkillRegistry::Get().Clear();
    PS::SkillDefinitions::PerkRegistry::Get().Clear();
    PS::SkillDefinitions::SpellXPRegistry::Get().Clear();
}

// Skills must be declared before the data registrar enrolls them at GameInstance startup.
bool DragonWildsSkillLoader::CanInitialize(const EEngineLifecyclePhase& phase) { return phase == EEngineLifecyclePhase::GameInstanceInit; }
bool DragonWildsSkillLoader::OnInitialize() { return true; }

void DragonWildsSkillLoader::OnAutoReload(const StringType& owner, const std::filesystem::path&) {
    PS::Log<LogLevel::Warning>(STR("[SKILLS] {}: skill declarations and XP sources apply after a game restart.\n"), owner);
}

void DragonWildsSkillLoader::OnLoad(const std::filesystem::path& path, const StringType& owner, const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    const auto mod = to_string(owner);
    PS::JsonHelpers::ParseJsonFilesInPathWithSource(path, [&](const nlohmann::json& data, const std::filesystem::path& relative) {
        try {
            const auto source = to_string(relative.generic_wstring());
            auto skills = PS::SkillDefinitions::Parse(data, mod, source);
            const auto newSkills = PS::SkillDefinitions::ParseNewSkills(data, mod, source);
            const auto gameSkills = PS::SkillDefinitions::ParseGameSkills(data, mod, source);
            auto perks = PS::SkillDefinitions::ParsePerks(data, mod, source);
            const auto spellRules = PS::SkillDefinitions::ParseSpellXP(data, mod, source);
            // JSON skills enroll and earn XP through the same Skill entries as cooked ones; their perks' trigger rules
            // run like those of cooked perks.
            for (const auto& created : newSkills) {
                skills.push_back(created.Declared);
                for (const auto& perk : created.Perks) if (!perk.Triggers.Triggers.empty()) perks.push_back(perk.Triggers);
            }
            PS::SkillDefinitions::Registry::Get().Add(skills);
            PS::SkillDefinitions::NewSkillRegistry::Get().Add(newSkills);
            PS::SkillDefinitions::GameSkillRegistry::Get().Add(gameSkills);
            PS::SkillDefinitions::PerkRegistry::Get().Add(perks);
            PS::SkillDefinitions::SpellXPRegistry::Get().Add(spellRules);
            std::size_t sources = 0, triggers = 0;
            for (const auto& skill : skills) sources += skill.XPSources.size();
            for (const auto& skill : gameSkills) sources += skill.XPSources.size();
            for (const auto& perk : perks) triggers += perk.Triggers.size();
            if (SkillDetail()) PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][DECLARED] owner='{}' file='{}' skills={} (json {}) game_skills={} xp_sources={} perks={} perk_triggers={} spell_xp_rules={}; skills enroll at startup through the data registrar.\n"),
                owner, relative.generic_wstring(), skills.size(), newSkills.size(), gameSkills.size(), sources, perks.size(), triggers, spellRules.size());
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Error>(STR("[SKILLS][REJECTED] owner='{}' file='{}': {}. No skill from this file is declared.\n"),
                owner, relative.generic_wstring(), PS::ToWideSafe(error.what()));
            throw;
        }
    });
}

void DragonWildsSkillLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase != EEngineLifecyclePhase::GameInstanceInit) return;
    InstallXPSources();
    InstallFunctionWatch();
    const auto cookedSkills = PS::SkillDefinitions::Registry::Get().Snapshot().size();
    const auto jsonSkills = PS::SkillDefinitions::NewSkillRegistry::Get().Snapshot().size();
    const auto gameSkills = PS::SkillDefinitions::GameSkillRegistry::Get().Snapshot().size();
    const auto perks = PS::SkillDefinitions::PerkRegistry::Get().Snapshot().size();
    const auto spellRules = PS::SkillDefinitions::SpellXPRegistry::Get().Snapshot().size();
    const auto total = cookedSkills + gameSkills + perks + spellRules;
    if (total > 0) {
        PS::LoaderSummary("skills", total, jsonSkills, gameSkills + spellRules, 0, 0);
    }
}

void DragonWildsSkillLoader::InstallXPSources() {
    // Once only: a second finalize pass must not add routes or bindings again (duplicate awards).
    if (m_installed) return;
    m_installed = true;
    m_charSelectLayoutRoute = PS::ProcessEventDispatch::Add(
        PS::ProcessEventDispatch::Phase::Post,
        std::vector<FName>{FName(STR("Construct"), FNAME_Add), FName(STR("BP_OnActivated"), FNAME_Add)},
        "RuneSchemaCharacterSelectLayout",
        [](Hook::TCallbackIterationData<void>&, UObject* source, UFunction*, void*) {
            if (DragonWilds::CharacterSelectUiFix::IsCharacterSelectScreen(source)) {
                DragonWilds::CharacterSelectUiFix::RelocateAchievementWarning(source);
            }
        });
    DragonWilds::CharacterSelectUiFix::RelocateExistingScreens();
    if (!PS::Storefront::IsDedicatedServer()) {
        const FName possessName(STR("HandlePossessedPawnChanged"), FNAME_Add);
        m_spellBookOrderRoute = PS::ProcessEventDispatch::Add(
            PS::ProcessEventDispatch::Phase::Pre,
            std::vector<FName>{
                possessName,
                FName(STR("Construct"), FNAME_Add),
                FName(STR("BP_OnActivated"), FNAME_Add)
            },
            "RuneSchemaSpellBookSkillOrder",
            [this, possessName](Hook::TCallbackIterationData<void>&, UObject* source, UFunction* function, void*) {
                if (!function) return;
                const bool onPossess = function->GetFName() == possessName
                    && to_string(function->GetPathName()) == "/Script/Dominion.SkillPerkComponent:HandlePossessedPawnChanged";
                if (!onPossess && !PS::SpellBookSkillOrderFix::IsSpellBookScreen(source)) return;
                const auto synced = PS::SpellBookSkillOrderFix::Sync(source);
                if (!synced.Problem.empty()) {
                    Report("spellbook skill order", true, "problem:" + synced.Problem,
                        "could not sync DA_SkillOrderData for Spellbook: " + synced.Problem);
                } else if (synced.Added > 0) {
                    Report("spellbook skill order", false, "added:" + std::to_string(synced.Existing + synced.Added),
                        "appended " + std::to_string(synced.Added) + " spell-bearing skill(s) to DA_SkillOrderData.SkillOrder (total "
                        + std::to_string(synced.Existing + synced.Added) + ") to prevent vanilla Spellbook truncation");
                }
            });
    }
    m_bindings.clear();
    m_perkBindings.clear();
    m_spellRules = PS::SkillDefinitions::SpellXPRegistry::Get().Snapshot();
    if (!m_spellRules.empty()) {
        m_spellRoute = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Pre,
            std::vector<FName>{
                FName(STR("Multicast_SendPayloadForAbility"), FNAME_Add),
                FName(STR("Multicast_SendPayloadForSpellCasting"), FNAME_Add)
            },
            "RuneSchemaSpellXP", [this](Hook::TCallbackIterationData<void>&, UObject* source, UFunction* function, void*) {
                if (!function) return;
                const auto fnPath = to_string(function->GetPathName());
                if (fnPath != SpellCastEvent && fnPath != LegacySpellCastEvent) return;
                ApplySpellXP(source);
            });
        if (SkillDetail()) PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][SPELL-XP] {} rule(s) switch spell-damage XP by equipped item at each spell cast.\n"), m_spellRules.size());
    }
    if (!PS::SkillDefinitions::PerkRegistry::Get().Snapshot().empty() || !PS::SkillDefinitions::Registry::Get().Snapshot().empty())
        m_indexRoute = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Pre, std::vector<FName>{FName(STR("HandlePossessedPawnChanged"), FNAME_Add)},
            "RuneSchemaSkillPerkIndex", [this](Hook::TCallbackIterationData<void>&, UObject*, UFunction* function, void*) {
                if (!function || to_string(function->GetPathName()) != "/Script/Dominion.SkillPerkComponent:HandlePossessedPawnChanged") return;
                // A good moment to forget effects whose pawn or effect is gone.
                for (auto it = m_active->ByPawn.begin(); it != m_active->ByPawn.end();) {
                    m_active->Prune(it->second);
                    it = it->second.empty() ? m_active->ByPawn.erase(it) : std::next(it);
                }
                m_controllersAt = -1;
                const auto index = PS::SkillPerkIndex::Refresh();
                if (!index.Applied) Report("perk index", true, "problem:" + index.Problem, "mod perks are missing from the Skills panel: " + index.Problem);
                else if (index.Added) Report("perk index", false, "added", "added " + std::to_string(index.Added) + " perks (" + std::to_string(index.NewSkills) + " new skills) to the game's per-skill perk list");
                for (const auto& perk : PS::SkillDefinitions::PerkRegistry::Get().Snapshot()) {
                    if (!perk.Video) continue;
                    if (auto* perkObj = Resolve(perk.Path))
                        DragonWilds::BinkVideoResolver::ApplyToSkillPerk(perkObj, *perk.Video, perk.Owner);
                }
            });
    std::vector<FName> names;
    std::set<std::string> unique;
    // Mod skills and the game's own skills bind the same way; only mod skills are enrolled by the registrar.
    auto declared = PS::SkillDefinitions::Registry::Get().Snapshot();
    for (auto& skill : PS::SkillDefinitions::GameSkillRegistry::Get().Snapshot()) declared.push_back(std::move(skill));
    for (const auto& skill : declared)
        for (const auto& source : skill.XPSources) {
            const auto fnPath = NormalizeHookFunctionPath(source.Function);
            const auto fnShort = HookShortName(fnPath);
            m_bindings[fnPath].push_back({skill, source});
            if (unique.insert(fnShort).second) names.emplace_back(PS::ToWideSafe(fnShort).c_str(), FNAME_Add);
        }
    std::size_t triggers = 0;
    for (const auto& perk : PS::SkillDefinitions::PerkRegistry::Get().Snapshot())
        for (const auto& trigger : perk.Triggers) {
            const auto fnPath = NormalizeHookFunctionPath(trigger.Hook.Function);
            const auto fnShort = HookShortName(fnPath);
            m_perkBindings[fnPath].push_back({perk, trigger});
            ++triggers;
            if (trigger.Action.Type == "ApplyEffect" && trigger.Action.EndOn.empty())
                Report(perk.Owner + ":" + perk.Path + ":" + trigger.Hook.Id, false, "no-endon",
                    "ApplyEffect " + trigger.Action.Asset + " has no EndOn; the effect stays until the game removes it (RuneSchema removes it only through RemoveEffect or at shutdown)");
            if (unique.insert(fnShort).second) names.emplace_back(PS::ToWideSafe(fnShort).c_str(), FNAME_Add);
        }
    // NewSkills XPFromSkills: watch the game's skill XP change event.
    std::size_t shares = 0;
    for (const auto& created : PS::SkillDefinitions::NewSkillRegistry::Get().Snapshot())
        for (const auto& share : created.XPFromSkills) {
            m_shares[PS::CookedPakRegistryManifest::Detail::Fold(share.Skill)].push_back(
                {created.Declared.Owner, created.Declared.Path, created.Declared.Owner + ":" + created.Id + ":from:" + share.Skill, share.Share});
            ++shares;
        }
    if (shares) {
        const std::string full(SkillXPChangedEvent);
        const auto name = full.substr(full.rfind(':') + 1);
        if (unique.insert(name).second) names.emplace_back(PS::ToWideSafe(name).c_str(), FNAME_Add);
    }
    bool endings = false;
    for (const auto& [path, list] : m_perkBindings) for (const auto& binding : list) endings = endings || !binding.Trigger.Action.EndOn.empty();
    if (endings)
        for (const auto* path : {ToolAttackEvent, PlayerDamageEvent}) {
            const std::string full(path);
            const auto name = full.substr(full.rfind(':') + 1);
            if (unique.insert(name).second) names.emplace_back(PS::ToWideSafe(name).c_str(), FNAME_Add);
        }
    if (names.empty()) return;
    // Native functions exist from startup, so a typo in one is reported now rather than never firing.
    {
        std::set<std::string> paths;
        for (const auto& [path, list] : m_bindings) paths.insert(path);
        for (const auto& [path, list] : m_perkBindings) paths.insert(path);
        for (const auto& path : paths)
            if (path.starts_with("/Script/") && !UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, PS::ToWideSafe(path).c_str(), false))
                PS::Log<LogLevel::Warning>(STR("[SKILLS][XP] Function '{}' does not exist in this game version; the XP sources and perk triggers using it never fire. Check the class and function name.\n"), PS::ToWideSafe(path));
    }
    // Perk effects load now, not inside the game call that triggers them, and a bad one is reported once with its reason.
    {
        std::set<std::string> effects;
        for (const auto& [path, list] : m_perkBindings)
            for (const auto& binding : list) if (binding.Trigger.Action.Type == "ApplyEffect") effects.insert(binding.Trigger.Action.Asset);
        std::size_t ready = 0;
        for (const auto& asset : effects) {
            auto* effect = Resolve(asset);
            // Not pinned with SetRootSet: pinning them made world loads very slow (bisect 2026-11-30, 7601672b).
            if (const auto problem = EffectProblem(effect); problem.empty()) ++ready;
            else PS::Log<LogLevel::Warning>(STR("[SKILLS][PERK] Effect {} {}. Perk triggers that apply it fail.\n"), PS::ToWideSafe(asset), PS::ToWideSafe(problem));
        }
        if (!effects.empty() && SkillDetail()) PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][PERK] {} of {} perk effects loaded at start-up.\n"), ready, effects.size());
    }
    // Routed by function name through the shared dispatcher; Observe checks the full path.
    m_route = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Post, std::move(names), "RuneSchemaSkillXP",
        [this](Hook::TCallbackIterationData<void>&, UObject* source, UFunction* function, void* parameters) {
            if (!function) return;
            const auto path = to_string(function->GetPathName()); // Built once per call for all three checks.
            Observe(source, function, parameters, path);
            ObservePerks(source, function, parameters, path);
            if (!m_shares.empty() && (path == SkillXPChangedEvent || path == NativeSkillXPChangedEvent)) ObserveShares(source, function, parameters);
            if (!m_active->ByPawn.empty()) {
                if (path == ToolAttackEvent) EndEffects(source, "Attack");
                else if (path == PlayerDamageEvent) EndEffects(source, "DamageTaken");
            }
        });
    if (!m_route) PS::Log<LogLevel::Warning>(STR("[SKILLS][XP] The XP source observer could not be registered; declared skills enroll but earn no XP from sources.\n"));
    else if (SkillDetail()) PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][XP] Watching {} game functions for {} XP sources, {} XP shares and {} perk triggers.\n"), unique.size(),
        [&] { std::size_t n = 0; for (const auto& [path, list] : m_bindings) n += list.size(); return n; }(), shares, triggers);
}

void DragonWildsSkillLoader::ObserveShares(UObject* source, UFunction* function, void* parameters) {
    auto* skill = ObjectParameter(function, parameters, "SkillData");
    if (!skill) return;
    const auto found = m_shares.find(PS::CookedPakRegistryManifest::Detail::Fold(to_string(skill->GetPathName())));
    if (found == m_shares.end()) return;
    const auto current = ReadParameter(function, parameters, "CurrentXP");
    const auto previous = ReadParameter(function, parameters, "PreviousXP");
    if (!current.is_number_integer() || !previous.is_number_integer()) {
        Report("xp-share", true, "shape", std::string(SkillXPChangedEvent) + " no longer passes SkillData, CurrentXP and PreviousXP; XPFromSkills never fires");
        return;
    }
    // The event can repeat for one gain (server change and replicated notification); share only XP not seen yet.
    const auto key = std::make_pair(source, skill);
    const bool first = !m_shareSeen.contains(key);
    auto& seen = m_shareSeen[key];
    const int now = current.get<int>(), before = std::max(previous.get<int>(), seen);
    if (!first && now <= seen) return;
    seen = now;
    // A first event from 0 is the saved total arriving at load, not a gain.
    if (first && previous.get<int>() == 0) return;
    if (now <= before) return;
    auto* controller = ResolveController(source);
    if (!controller) return;
    for (const auto& rule : found->second) {
        auto& carry = m_shareCarry[{controller, rule.Label}];
        carry += (now - before) * rule.Share;
        const int amount = static_cast<int>(std::min(carry, 1000000.0));
        if (amount < 1) continue;
        auto* target = Resolve(rule.Target);
        if (!target) { Report(rule.Label, true, "missing", "the JSON skill " + rule.Target + " was not built, so it gains no shared XP"); continue; }
        try {
            const auto result = PS::CharacterNativeData::AwardSkillXP(controller, target, amount);
            if (!result.value("Applied", false)) {
                // Clients see the event too; only the authority changes progression. Keep the carry for the host.
                if (result.value("Reason", std::string{}) != "Not the authority")
                    Report(rule.Label, false, "not-applied:" + result.value("Reason", std::string{}), "shared XP not applied: " + result.value("Reason", std::string{}));
                continue;
            }
            carry -= amount;
            Report(rule.Label, false, "applied", "first shared award applied (+" + std::to_string(amount) + " XP, now " + std::to_string(result.value("XP", 0)) + "); later awards are not logged");
        } catch (const std::exception& error) {
            Report(rule.Label, true, std::string("failed:") + error.what(), std::string("shared XP award failed: ") + error.what());
        }
    }
}

void DragonWildsSkillLoader::Report(const std::string& label, bool warning, const std::string& key, const std::string& message) {
    // Routine lines (hook seen, applied, switched) only with [loaderLogging] skills; warnings always.
    if (!warning && !SkillDetail()) return;
    // Each key once; at most 16 distinct keys per label, so one noisy rule can't use up every other rule's warnings.
    if (m_reported.size() >= 8192 || m_reported.contains(label + "|" + key) || m_reportsPerLabel[label] >= 16) return;
    m_reported.insert(label + "|" + key);
    ++m_reportsPerLabel[label];
    if (warning) PS::Log<LogLevel::Warning>(STR("[SKILLS][PERK] {}: {}\n"), PS::ToWideSafe(label), PS::ToWideSafe(message));
    else PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][PERK] {}: {}\n"), PS::ToWideSafe(label), PS::ToWideSafe(message));
}

void DragonWildsSkillLoader::CheckShape(const std::string& label, UFunction* function, void* parameters, const nlohmann::json& where, const std::string& subject) {
    if (!m_shapeChecked.insert(label).second) return;
    std::vector<std::string> problems;
    for (const auto& [name, expected] : where.items()) if (auto problem = WhereProblem(function, name); !problem.empty()) problems.push_back("Where " + problem);
    if (subject != "Self") {
        auto* property = CastField<FObjectPropertyBase>(function->FindProperty(FName(PS::ToWideSafe(subject).c_str(), FNAME_Find)));
        if (!property || !property->HasAnyPropertyFlags(CPF_Parm)) problems.push_back("Subject '" + subject + "' is not an object parameter");
    }
    if (!parameters && (!where.empty() || subject != "Self")) problems.push_back("the function passes no parameters");
    if (problems.empty()) return;
    std::string text;
    for (const auto& problem : problems) text += (text.empty() ? "" : "; ") + problem;
    PS::Log<LogLevel::Warning>(STR("[SKILLS] {}: {} {}, so this rule never matches.\n"), PS::ToWideSafe(label), function->GetName(), PS::ToWideSafe(text));
}

void DragonWildsSkillLoader::Observe(UObject* source, UFunction* function, void* parameters, const std::string& path) {
    // Functions without parameters arrive with a null frame; Where and parameter subjects then simply do not match.
    const auto found = m_bindings.find(path);
    if (found == m_bindings.end()) return;
    for (const auto& binding : found->second) {
        const auto& rule = binding.Source;
        const auto label = binding.Skill.Owner + ":" + binding.Skill.Path + ":" + rule.Id;
        // Each distinct key is logged once; the message may carry values that change between awards.
        const auto report = [&](bool warning, const std::string& key, const std::string& message) {
            if (!warning && !SkillDetail()) return;
            if (m_reported.size() >= 8192 || m_reported.contains(label + "|" + key) || m_reportsPerLabel[label] >= 16) return;
            m_reported.insert(label + "|" + key);
            ++m_reportsPerLabel[label];
            if (warning) PS::Log<LogLevel::Warning>(STR("[SKILLS][XP] {}: {}\n"), PS::ToWideSafe(label), PS::ToWideSafe(message));
            else PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][XP] {}: {}\n"), PS::ToWideSafe(label), PS::ToWideSafe(message));
        };
        try {
            CheckShape(label, function, parameters, rule.Where, rule.Subject);
            bool matched = true;
            for (const auto& [name, expected] : rule.Where.items())
                if (!PS::SkillDefinitions::Matches(expected, ReadParameter(function, parameters, name))) { matched = false; break; }
            if (!matched) continue;
            auto* subject = rule.Subject == "Self" ? source : ObjectParameter(function, parameters, rule.Subject);
            auto* controller = ResolveController(subject);
            if (!controller) continue; // Not a player, e.g. an NPC blocking.
            if (!m_cooldowns.Allow(to_string(controller->GetPathName()) + "|" + label, Now(), rule.CooldownSeconds)) continue;
            auto* skill = Resolve(binding.Skill.Path);
            if (!skill) { report(true, "not-loaded", "the cooked skill is not loaded"); continue; }
            const auto result = PS::CharacterNativeData::AwardSkillXP(controller, skill, rule.XP);
            if (!result.value("Applied", false) && result.value("Reason", std::string{}) == "The character has no record for this skill")
                report(true, "no-record", "the player has no record for this skill; it is not registered in the game");
            else if (result.value("Applied", false))
                report(false, "applied", "first award applied (+" + std::to_string(rule.XP) + " XP, now " + std::to_string(result.value("XP", 0)) + "); later awards are not logged");
        } catch (const std::exception& error) {
            report(true, std::string("failed:") + error.what(), std::string("award failed: ") + error.what());
        }
    }
}

// Reads PerkUnlockInfo {AssociatedSkill (soft), RequiredSkillLevel} from the cooked perk once.
DragonWildsSkillLoader::Unlock DragonWildsSkillLoader::PerkUnlock(const std::string& perkPath) {
    if (const auto found = m_unlocks.find(perkPath); found != m_unlocks.end()) return found->second;
    Unlock unlock;
    try {
        auto* perk = Resolve(perkPath);
        // Not loaded yet is temporary: report it without caching, so the perk works once it loads.
        if (!perk) { unlock.Problem = "the cooked perk is not loaded"; return unlock; }
        auto* info = CastField<FStructProperty>(perk->GetClassPrivate()->GetPropertyByNameInChain(STR("PerkUnlockInfo")));
        auto* type = info ? info->GetStruct().Get() : nullptr;
        if (!info || !type || info->GetArrayDim() != 1) throw std::runtime_error("SkillPerkData.PerkUnlockInfo changed");
        auto* data = info->ContainerPtrToValuePtr<uint8_t>(perk);
        auto* skill = CastField<FSoftObjectProperty>(type->FindProperty(FName(STR("AssociatedSkill"), FNAME_Find)));
        auto* level = CastField<FIntProperty>(type->FindProperty(FName(STR("RequiredSkillLevel"), FNAME_Find)));
        if (!skill || skill->GetElementSize() != sizeof(UECustom::FSoftObjectPtr) || !level || level->GetSize() != sizeof(int32_t))
            throw std::runtime_error("PerkUnlockInfo fields changed");
        const auto& id = static_cast<UECustom::FSoftObjectPtr*>(skill->ContainerPtrToValuePtr<void>(data))->ObjectID;
        const auto package = to_string(id.GetLongPackageFName().ToString()), asset = to_string(id.GetAssetFName().ToString());
        if (package.empty() || package == "None" || asset.empty() || asset == "None") throw std::runtime_error("the perk names no AssociatedSkill");
        unlock.Skill = package + "." + asset;
        unlock.Level = *level->ContainerPtrToValuePtr<int32_t>(data);
    } catch (const std::exception& error) {
        unlock.Problem = error.what();
    }
    return m_unlocks.emplace(perkPath, std::move(unlock)).first->second;
}

UObject* DragonWildsSkillLoader::Resolve(const std::string& path) {
    auto& cached = m_resolved[path];
    if (auto* live = cached.Handle.Get()) return live;
    const auto wide = PS::ToWideSafe(path);
    auto* found = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, wide.c_str(), false);
    if (!found && Now() >= cached.RetryAt) {
        cached.RetryAt = Now() + 30;
        found = ActorHelper::ResolveObject(wide);
    }
    if (found) cached.Handle.Assign(found);
    return found;
}

std::vector<UObject*> DragonWildsSkillLoader::Controllers() {
    static auto* controllerType = FindClass(TEXT("/Script/Dominion.DominionPlayerControllerBase"));
    std::vector<UObject*> result;
    if (!controllerType) return result;
    if (m_controllersAt < 0 || Now() - m_controllersAt > 2) {
        m_controllersAt = Now();
        m_controllers.clear();
        TArray<UObject*> found;
        UECustom::UObjectGlobals::GetObjectsOfClass(controllerType, found, true);
        for (auto* other : found)
            if (other && !other->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed)))
                m_controllers.emplace_back(other);
    }
    for (const auto& handle : m_controllers) if (auto* live = handle.Get()) result.push_back(live);
    return result;
}

void DragonWildsSkillLoader::RunAction(const PS::SkillDefinitions::PerkAction& action, UObject* target, UObject* instigator) {
    if (action.Type == "GrantXP") {
        auto* skill = Resolve(action.Asset);
        if (!skill) throw std::runtime_error("skill " + action.Asset + " did not load");
        const auto result = PS::CharacterNativeData::AwardSkillXP(target, skill, action.XP);
        if (!result.value("Applied", false)) throw std::runtime_error("GrantXP was not applied: " + result.value("Reason", std::string("unknown reason")));
        return;
    }
    auto* pawn = ActorHelper::GetObjectRef(target, STR("Pawn"));
    if (!pawn) throw std::runtime_error("the player has no pawn");
    if (action.Type == "ApplyEffect") {
        // The game's own effect system: GameplayEffectsComponent.InstantiateGameplayEffect + ApplyGameplayEffect.
        auto* effect = Resolve(action.Asset);
        if (const auto problem = EffectProblem(effect); !problem.empty()) throw std::runtime_error(action.Asset + " " + problem);
        auto* source = ActorHelper::GetObjectRef(instigator, STR("Pawn"));
        // Every applied effect is tracked, with or without EndOn, so RemoveEffect and shutdown can undo it.
        // Check the limit first: an untracked application could never be removed again.
        auto& entries = m_active->ByPawn[pawn];
        m_active->Prune(entries);
        if (entries.size() >= 32) throw std::runtime_error("too many tracked effects on this player");
        auto applied = PS::Buildings::WorldEffects::ApplyTo(pawn, effect, source ? source : pawn, source ? source : pawn);
        entries.push_back({std::move(applied), action.Asset, action.EndOn});
        return;
    }
    if (action.Type == "RemoveEffect") {
        // Only effects this loader applied are tracked, so a perk never removes another source's effect.
        (void)m_active->Remove(pawn, [&](const ActiveEffects::Entry& entry) { return entry.Path == action.Asset; });
        return;
    }
    if (action.Type == "GrantItem") {
        auto* item = Resolve(action.Asset);
        if (!item) throw std::runtime_error("item " + action.Asset + " did not load");
        auto* inventory = PS::EquipmentDelivery::Owned(target, STR("InventoryComponent"), STR("/Script/Dominion.InventoryComponent"));
        ActorHelper::FunctionCall ready(inventory, STR("/Script/Dominion.InventoryComponent:CanAddItemByData"));
        ready.Arg(STR("ItemData"), item).Arg(STR("Count"), static_cast<int32_t>(action.Count)).Invoke();
        if (!ready.Result<bool>()) throw std::runtime_error("the inventory has no room");
        ActorHelper::FunctionCall give(inventory, STR("/Script/Dominion.InventoryComponent:AddItemByData"));
        give.Arg(STR("ItemData"), item).Arg(STR("Count"), static_cast<int32_t>(action.Count)).Arg(STR("DurabilityPercentage"), 1.0f)
            .JsonArg(STR("GameplayTags"), nlohmann::json::object()).Invoke();
        if (!give.Result<bool>()) throw std::runtime_error("the game refused the item");
        return;
    }
    throw std::runtime_error("unsupported action " + action.Type);
}

void DragonWildsSkillLoader::ObservePerks(UObject* source, UFunction* function, void* parameters, const std::string& path) {
    if (m_perkBindings.empty()) return;
    const auto found = m_perkBindings.find(path);
    if (found == m_perkBindings.end()) return;
    // Routine "seen/skip" messages are only built with [loaderLogging] skills: they cost string work on every call.
    const bool detail = SkillDetail();
    for (const auto& binding : found->second) {
        const auto& rule = binding.Trigger;
        const auto label = binding.Perk.Owner + ":" + binding.Perk.Path + ":" + rule.Hook.Id;
        // Each trigger logs, once per reason, when its hook is first seen and why it did not apply.
        const auto skip = [&](const std::string& key, auto&& why) { if (detail) Report(label, false, "skip:" + key, "hook seen, not applied: " + why()); };
        try {
            CheckShape(label, function, parameters, rule.Hook.Where, rule.Hook.Subject);
            if (detail) Report(label, false, "seen", "hook first seen on " + (source ? to_string(source->GetFullName()) : std::string("<none>")));
            bool matched = true;
            for (const auto& [name, expected] : rule.Hook.Where.items()) {
                const auto actual = ReadParameter(function, parameters, name);
                if (!PS::SkillDefinitions::Matches(expected, actual)) {
                    matched = false;
                    skip("where:" + name, [&] { return "Where " + name + " expected " + expected.dump() + ", got " + actual.dump(); });
                    break;
                }
            }
            if (!matched) continue;
            auto* subject = rule.Hook.Subject == "Self" ? source : ObjectParameter(function, parameters, rule.Hook.Subject);
            auto* controller = ResolveController(subject);
            if (!controller) { skip("player", [&] { return "no player controller found from " + (subject ? to_string(subject->GetFullName()) : std::string("<null subject>")); }); continue; }
            // Host only: the authority decides perk outcomes; clients receive the results.
            PS::EquipmentDelivery::Call authority(controller, L"/Script/Engine.Actor:HasAuthority", 1); authority.Invoke();
            if (!authority.Bool()) { skip("authority", [] { return std::string("not the authority (client)"); }); continue; }
            const auto unlock = PerkUnlock(binding.Perk.Path);
            if (!unlock.Problem.empty()) { Report(label, true, "unlock", "perk unlock unavailable: " + unlock.Problem); continue; }
            auto* skill = Resolve(unlock.Skill);
            if (!skill) { Report(label, true, "skill", "the perk's skill " + unlock.Skill + " is not loaded"); continue; }
            const auto level = PS::CharacterNativeData::SkillLevel(controller, skill);
            if (level < unlock.Level) { skip("level", [&] { return "player level " + std::to_string(level) + " in " + unlock.Skill + " is below " + std::to_string(unlock.Level); }); continue; }
            // Roll first: only a successful roll starts the cooldown, so failed rolls do not lock the trigger.
            if (rule.Chance < 1 && std::uniform_real_distribution<double>(0, 1)(m_random) >= rule.Chance) { skip("chance", [&] { return "chance roll failed (Chance " + std::to_string(rule.Chance) + ")"; }); continue; }
            if (!m_cooldowns.Allow(to_string(controller->GetPathName()) + "|" + label, Now(), rule.Hook.CooldownSeconds)) { skip("cooldown", [] { return std::string("cooldown running"); }); continue; }
            std::vector<UObject*> targets;
            if (rule.Targets != "Others") targets.push_back(controller);
            // A caster without a pawn still gets its own Self target; only the nearby search needs a position.
            auto* pawn = rule.Targets != "Self" ? ActorHelper::GetObjectRef(controller, STR("Pawn")) : nullptr;
            if (pawn) {
                const auto origin = PS::Buildings::ActorPosition(pawn);
                const double reach = rule.RadiusMeters * 100.0; // Unreal units are centimetres.
                for (auto* other : Controllers()) {
                    if (other == controller) continue;
                    auto* otherPawn = ActorHelper::GetObjectRef(other, STR("Pawn"));
                    if (!otherPawn || otherPawn->GetWorld() != pawn->GetWorld()) continue;
                    const auto at = PS::Buildings::ActorPosition(otherPawn);
                    const double dx = at.x - origin.x, dy = at.y - origin.y, dz = at.z - origin.z;
                    if (dx * dx + dy * dy + dz * dz <= reach * reach) targets.push_back(other);
                }
            }
            std::size_t applied = 0;
            for (auto* target : targets) {
                try { RunAction(rule.Action, target, controller); ++applied; }
                catch (const std::exception& error) { Report(label, true, std::string("action:") + error.what(), rule.Action.Type + " failed: " + error.what()); }
            }
            if (applied) Report(label, false, "applied", "first trigger applied " + rule.Action.Type + " to " + std::to_string(applied) + " player(s); later triggers are not logged");
        } catch (const std::exception& error) {
            Report(label, true, std::string("failed:") + error.what(), std::string("trigger failed: ") + error.what());
        }
    }
}

void DragonWildsSkillLoader::EndEffects(UObject* source, const char* event) {
    try {
        auto* controller = ResolveController(source);
        if (!controller) return;
        auto* pawn = ActorHelper::GetObjectRef(controller, STR("Pawn"));
        if (!pawn) return;
        const auto removed = m_active->Remove(pawn, [&](const ActiveEffects::Entry& entry) {
            return std::find(entry.EndOn.begin(), entry.EndOn.end(), event) != entry.EndOn.end();
        });
        if (removed) Report(std::string("EndOn:") + event, false, "ended", std::to_string(removed) + " effect(s) ended on " + event + "; later endings are not logged");
    } catch (const std::exception& error) {
        Report(std::string("EndOn:") + event, true, std::string("failed:") + error.what(), std::string("ending effects failed: ") + error.what());
    }
}

void DragonWildsSkillLoader::InstallFunctionWatch() {
    if (m_watchRoute) return;
    std::vector<std::string> words;
    {
        const auto& setting = PS::PSConfig::Get()->GetSettings().skillFunctionWatch;
        std::string word;
        for (const char c : setting + ",") {
            if (c == ',') { while (!word.empty() && word.back() == ' ') word.pop_back(); if (!word.empty() && words.size() < 32) words.push_back(word); word.clear(); }
            else if (c != ' ' || !word.empty()) word += c;
        }
    }
    if (words.empty()) return;
    // The watch and the perk layout dump are research tools: they also need [loaderLogging] skills = true, so a
    // leftover skillFunctionWatch value can't flood the log.
    if (!SkillDetail()) {
        PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][WATCH] skillFunctionWatch is set but [loaderLogging] skills is off, so the function watch and perk layout dump are not installed.\n"));
        return;
    }
    // Perk layout dump: at possession and on the next skill replications (at most 3 dumps, 5 s apart).
    m_layoutRoute = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Post,
        std::vector<FName>{FName(STR("HandlePossessedPawnChanged"), FNAME_Add), FName(STR("OnRep_Skills"), FNAME_Add)}, "RuneSchemaSkillPerkLayout",
        [this](Hook::TCallbackIterationData<void>&, UObject*, UFunction* function, void*) {
            if (!function || m_layoutDumps >= 3 || Now() - m_layoutLast < 5) return;
            const auto path = to_string(function->GetPathName());
            if (path != "/Script/Dominion.SkillPerkComponent:HandlePossessedPawnChanged" && path != "/Script/Dominion.SkillComponent:OnRep_Skills") return;
            ++m_layoutDumps;
            m_layoutLast = Now();
            try { DumpPerkLayout(path); }
            catch (const std::exception& error) { PS::Log<LogLevel::Warning>(STR("[SKILLS][PERKLAYOUT] dump failed: {}\n"), PS::ToWideSafe(error.what())); }
        });
    // The first matching word, or -1. Each word gets its own share of the limit, so one common word cannot use it all.
    const auto matchIndex = [&](const std::string& text) {
        for (std::size_t i = 0; i < words.size(); ++i) if (text.find(words[i]) != std::string::npos) return static_cast<int>(i);
        return -1;
    };
    auto* functionType = FindClass(TEXT("/Script/CoreUObject.Function"));
    if (!functionType) { PS::Log<LogLevel::Warning>(STR("[SKILLS][WATCH] UFunction class unavailable; skillFunctionWatch is off.\n")); return; }
    TArray<UObject*> functions;
    UECustom::UObjectGlobals::GetObjectsOfClass(functionType, functions, true);
    std::set<std::string> paths;
    std::vector<FName> names;
    std::set<std::string> uniqueNames;
    constexpr std::size_t Limit = 300;
    const std::size_t perWord = std::max<std::size_t>(10, Limit / words.size());
    std::vector<std::size_t> perWordCount(words.size(), 0);
    std::vector<std::string> sample;
    for (auto* object : functions) {
        if (!object || paths.size() >= Limit) continue;
        const auto path = to_string(object->GetPathName());
        const auto colon = path.rfind(':');
        if (colon == std::string::npos) continue;
        const auto owner = path.substr(0, colon), name = path.substr(colon + 1);
        // Native game classes: match the function name. Game Blueprints: match the class or function name.
        // Other mods' content (/Game/Mods/) is left out so it cannot crowd out the game's own functions.
        if (owner.starts_with("/Game/Mods/")) continue;
        int word = -1;
        if (owner.starts_with("/Script/Dominion.")) {
            // A word matching the class name (for example SkillPerkSubsystem) lists every function of that class.
            word = matchIndex(owner.substr(owner.find_last_of('.') + 1));
            if (word < 0) word = matchIndex(name);
        } else if (!owner.starts_with("/Script/")) {
            word = matchIndex(owner.substr(owner.find_last_of("/.") + 1));
            if (word < 0) word = matchIndex(name);
        }
        if (word < 0 || perWordCount[word] >= perWord) continue;
        if (!paths.insert(path).second) continue;
        ++perWordCount[word];
        if (uniqueNames.insert(name).second) names.emplace_back(PS::ToWideSafe(name).c_str(), FNAME_Add);
        // One line per function only at Verbose level; the normal log gets the summary below.
        PS::Log<LogLevel::Verbose>(STR("[SKILLS][WATCH] Watching {}\n"), PS::ToWideSafe(path));
        if (sample.size() < 5) sample.push_back(name);
    }
    std::string examples;
    for (const auto& name : sample) examples += (examples.empty() ? "" : ", ") + name;
    if (paths.size() > sample.size()) examples += ", ...";
    PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][WATCH] skillFunctionWatch is on: watching {} functions for {} words ({}). The full list is logged at Verbose level; calls through ProcessEvent are logged, C++-only calls are not visible. Clear skillFunctionWatch in settings.ini to turn this off.\n"),
        paths.size(), words.size(), PS::ToWideSafe(examples));
    if (names.empty()) return;
    m_watchRoute = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Post, std::move(names), "RuneSchemaSkillFunctionWatch",
        [this, paths](Hook::TCallbackIterationData<void>&, UObject* source, UFunction* function, void* parameters) {
            if (!function) return;
            const auto path = to_string(function->GetPathName());
            if (!paths.contains(path)) return;
            auto& count = m_watchCalls[path];
            if (++count > 20) return;
            std::string captured;
            try { captured = parameters ? PS::InspectionTools::CaptureEventParameters(function, parameters).dump() : "{}"; }
            catch (const std::exception& error) { captured = std::string("<unreadable: ") + error.what() + ">"; }
            if (captured.size() > 2000) captured = captured.substr(0, 2000) + "...";
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][WATCH] Called {} on {} (#{}) params={}\n"),
                PS::ToWideSafe(path), source ? source->GetFullName() : StringType(STR("<none>")), count, PS::ToWideSafe(captured));
        });
}

namespace {
constexpr auto DeadFlags = static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed);
std::string TypeName(FProperty* property) {
    try { return DragonWilds::PropertyHelper::GetPropertyTypeAsUTF8String(property); }
    catch (...) { return to_string(property->GetClass().GetName()); }
}
std::string Short(UObject* object) { return object ? to_string(object->GetName()) : std::string("null"); }
std::vector<UObject*> Live(UClass* type) {
    std::vector<UObject*> live;
    if (!type) return live;
    TArray<UObject*> all;
    UECustom::UObjectGlobals::GetObjectsOfClass(type, all, true);
    for (auto* object : all) if (object && !object->HasAnyFlags(DeadFlags) && live.size() < 64) live.push_back(object);
    return live;
}
std::string Value(FProperty* property, void* value, int depth);
std::string Fields(UStruct* type, void* memory, int depth) {
    std::string text = "{";
    bool first = true;
    for (auto* field : TFieldRange<FProperty>(type, EFieldIterationFlags::IncludeSuper)) {
        text += (first ? "" : ", ") + to_string(field->GetName()) + "=" + Value(field, field->ContainerPtrToValuePtr<void>(memory), depth + 1);
        first = false;
    }
    return text + "}";
}
// Compact summary of a value: object names, container sizes, and struct fields two levels deep.
std::string Value(FProperty* property, void* value, int depth) {
    if (auto* array = CastField<FArrayProperty>(property)) {
        auto* items = static_cast<FScriptArray*>(value);
        std::string text = "Num=" + std::to_string(items->Num());
        if (depth > 2 || !items->Num()) return text;
        auto* inner = array->GetInner();
        text += " [";
        for (int i = 0; i < items->Num() && i < 40; ++i)
            text += (i ? "; " : "") + Value(inner, static_cast<uint8_t*>(items->GetData()) + std::size_t(i) * inner->GetSize(), depth + 1);
        return text + "]";
    }
    if (auto* map = CastField<FMapProperty>(property)) {
        UECustom::FScriptMapHelper helper(map, value);
        int count = 0;
        std::string entries;
        helper.ForEachPair([&](void* pair, void* item) {
            if (++count > 40 || depth > 2) return;
            entries += (count > 1 ? "; " : "") + Value(map->GetKeyProp(), pair, depth + 1) + " -> " + Value(map->GetValueProp(), item, depth + 1);
        });
        return "Num=" + std::to_string(count) + (entries.empty() ? "" : " [" + entries + "]");
    }
    if (auto* object = CastField<FObjectPropertyBase>(property)) return Short(object->GetObjectPropertyValue(value));
    if (auto* structure = CastField<FStructProperty>(property)) return depth > 2 || !structure->GetStruct() ? "{...}" : Fields(structure->GetStruct(), value, depth);
    if (auto* number = CastField<FIntProperty>(property)) return std::to_string(*static_cast<int32_t*>(value));
    if (auto* flag = CastField<FBoolProperty>(property)) return flag->GetPropertyValue(value) ? "true" : "false";
    if (auto* label = CastField<FNameProperty>(property)) return to_string(static_cast<FName*>(value)->ToString());
    return "<" + TypeName(property) + ">";
}
void Line(const std::string& text) { PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SKILLS][PERKLAYOUT] {}\n"), PS::ToWideSafe(text.size() > 6000 ? text.substr(0, 6000) + "..." : text)); }
// Calls a native getter taking a SkillData (and optionally an int level) and summarises its array result.
std::string CallGetter(UObject* self, UFunction* function, UObject* skill) {
    if (!function->HasAnyFunctionFlags(FUNC_Native) || function->HasAnyFunctionFlags(FUNC_Net) || function->GetParmsSize() > 4096) return "not callable";
    std::vector<uint8_t> bytes(std::max<int>(function->GetParmsSize(), 1));
    std::vector<FProperty*> parameters;
    for (auto* parameter : TFieldRange<FProperty>(function, EFieldIterationFlags::Default))
        if (parameter->HasAnyPropertyFlags(CPF_Parm)) { parameter->InitializeValue_InContainer(bytes.data()); parameters.push_back(parameter); }
    std::string result = "no array result";
    bool skillSet = false;
    for (auto* parameter : parameters) {
        if (parameter->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm)) continue;
        if (auto* object = CastField<FObjectProperty>(parameter); object && object->GetPropertyClass() && skill->IsA(object->GetPropertyClass().Get())) {
            *object->ContainerPtrToValuePtr<UObject*>(bytes.data()) = skill;
            skillSet = true;
        } else if (auto* number = CastField<FIntProperty>(parameter)) *number->ContainerPtrToValuePtr<int32_t>(bytes.data()) = 99;
    }
    if (skillSet) {
        self->ProcessEvent(function, bytes.data());
        for (auto* parameter : parameters)
            if (parameter->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm) && CastField<FArrayProperty>(parameter)) {
                result = Value(parameter, parameter->ContainerPtrToValuePtr<void>(bytes.data()), 1);
                break;
            }
    } else result = "no SkillData parameter";
    for (auto it = parameters.rbegin(); it != parameters.rend(); ++it) (*it)->DestroyValue_InContainer(bytes.data());
    return result;
}
} // namespace

void DragonWildsSkillLoader::DumpPerkLayout(const std::string& reason) {
    Line("dump " + std::to_string(m_layoutDumps) + "/3 after " + reason);
    auto* functionType = FindClass(TEXT("/Script/CoreUObject.Function"));
    auto* classType = FindClass(TEXT("/Script/CoreUObject.Class"));
    auto* structType = FindClass(TEXT("/Script/CoreUObject.ScriptStruct"));
    // Every Dominion class or struct whose name mentions skills or perks.
    std::vector<UStruct*> types;
    for (auto* meta : {classType, structType}) {
        TArray<UObject*> all;
        if (meta) UECustom::UObjectGlobals::GetObjectsOfClass(meta, all, false);
        std::string names;
        for (auto* object : all) {
            if (!object) continue;
            const auto path = to_string(object->GetPathName());
            if (!path.starts_with("/Script/Dominion.")) continue;
            const auto name = path.substr(17);
            if (name.find("Perk") == std::string::npos && name.find("Skill") == std::string::npos) continue;
            names += (names.empty() ? "" : ", ") + name;
            if (types.size() < 80) types.push_back(static_cast<UStruct*>(object));
        }
        Line(std::string(meta == classType ? "classes: " : "structs: ") + names);
    }
    // Reflected layout and functions of each.
    TArray<UObject*> functions;
    if (functionType) UECustom::UObjectGlobals::GetObjectsOfClass(functionType, functions, true);
    for (auto* type : types) {
        std::string fields;
        for (auto* field : TFieldRange<FProperty>(type, EFieldIterationFlags::None))
            fields += (fields.empty() ? "" : ", ") + TypeName(field) + " " + to_string(field->GetName()) + "@" + std::to_string(field->GetOffset_Internal());
        std::string calls;
        for (auto* object : functions) {
            if (!object || object->GetOuterPrivate() != type) continue;
            auto* function = static_cast<UFunction*>(object);
            std::string signature;
            for (auto* parameter : TFieldRange<FProperty>(function, EFieldIterationFlags::Default))
                if (parameter->HasAnyPropertyFlags(CPF_Parm))
                    signature += (signature.empty() ? "" : ",") + std::string(parameter->HasAnyPropertyFlags(CPF_ReturnParm) ? "ret " : parameter->HasAnyPropertyFlags(CPF_OutParm) ? "out " : "") + TypeName(parameter);
            calls += (calls.empty() ? "" : ", ") + to_string(function->GetName()) + "(" + signature + ")" + (function->HasAnyFunctionFlags(FUNC_Native) ? "" : "[bp]")
                + (function->HasAnyFunctionFlags(FUNC_Net) ? "[net]" : "");
        }
        Line(to_string(type->GetName()) + " (" + std::to_string(type->GetPropertiesSize()) + " bytes) fields: " + fields + (calls.empty() ? "" : " | functions: " + calls));
    }
    // Live contents of the perk and skill subsystems, components and UI objects.
    for (const auto* path : {TEXT("/Script/Dominion.SkillPerkSubsystem"), TEXT("/Script/Dominion.SkillSubsystem"), TEXT("/Script/Dominion.SkillPerkComponent"), TEXT("/Script/Dominion.SkillsUIAPI")}) {
        auto* type = FindClass(path);
        for (auto* object : Live(type)) {
            std::string text = to_string(object->GetFullName()) + ":";
            for (auto* field : TFieldRange<FProperty>(object->GetClassPrivate(), EFieldIterationFlags::IncludeSuper)) {
                if (field->GetOffset_Internal() < 0 || field->GetOffset_Internal() + field->GetSize() > object->GetClassPrivate()->GetPropertiesSize()) continue;
                if (!CastField<FArrayProperty>(field) && !CastField<FMapProperty>(field) && !CastField<FObjectPropertyBase>(field) && !CastField<FStructProperty>(field) && !CastField<FIntProperty>(field)) continue;
                text += " " + to_string(field->GetName()) + "=" + Value(field, field->ContainerPtrToValuePtr<void>(object), 1);
            }
            Line(text);
        }
        if (!type) Line(to_string(StringType(path)) + ": class not found");
    }
    // What the native perk lookups return for each skill, vanilla and mod alike.
    auto* skillType = FindClass(TEXT("/Script/Dominion.SkillData"));
    auto* componentType = FindClass(TEXT("/Script/Dominion.SkillPerkComponent"));
    const auto components = Live(componentType);
    if (components.empty()) return;
    for (const auto* name : {TEXT("/Script/Dominion.SkillPerkComponent:GetPerksForSkill"), TEXT("/Script/Dominion.SkillPerkComponent:GetPerksUnlockedAtLevelForSkill")}) {
        auto* function = UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, name, false);
        if (!function) { Line(to_string(StringType(name)) + ": not found"); continue; }
        for (auto* skill : Live(skillType)) {
            std::string result;
            try { result = CallGetter(components.front(), function, skill); } catch (const std::exception& error) { result = std::string("failed: ") + error.what(); }
            Line(to_string(function->GetName()) + "(" + Short(skill) + ") -> " + result);
        }
    }
}

void DragonWildsSkillLoader::ApplySpellXP(UObject* magic) {
    if (!magic) return;
    const auto label = std::string("SpellXP");
    try {
        auto* controller = ResolveController(magic);
        if (!controller) return;
        PS::EquipmentDelivery::Call authority(controller, L"/Script/Engine.Actor:HasAuthority", 1); authority.Invoke();
        if (!authority.Bool()) return; // XP is decided on the host.
        const auto event = FindSpellXPEvent(magic);
        auto* currentTable = event.Table->GetObjectPropertyValue(event.Table->ContainerPtrToValuePtr<void>(event.Value));
        const FName currentRow = *event.Row->ContainerPtrToValuePtr<FName>(event.Value);
        // Forget components that are gone, so a reused address never inherits another component's original.
        std::erase_if(m_spellOriginals, [](const auto& entry) { return entry.second.Component.Get() != entry.first; });
        const auto original = m_spellOriginals.try_emplace(magic, XPEventHandle{currentTable, currentRow, PS::WeakObjectHandle(magic)}).first->second;

        // Worn item paths, folded for comparison.
        std::set<std::string> worn;
        auto* loadout = PS::EquipmentDelivery::Owned(controller, STR("LoadoutComponent"), STR("/Script/Dominion.LoadoutComponent"));
        for (auto* item : PS::EquipmentDelivery::Slots(loadout))
            if (item) if (auto* data = PS::EquipmentDelivery::Data(item)) worn.insert(PS::CookedPakRegistryManifest::Detail::Fold(to_string(data->GetPathName())));

        const PS::SkillDefinitions::SpellXPRule* chosen = nullptr;
        std::string wornItem;
        for (const auto& rule : m_spellRules) {
            for (const auto& path : rule.WhileEquipped)
                if (worn.contains(PS::CookedPakRegistryManifest::Detail::Fold(path))) { chosen = &rule; wornItem = path; break; }
            if (chosen) break;
        }
        UObject* table = original.Table;
        FName row = original.Row;
        if (chosen) {
            const auto key = chosen->Owner + ":" + chosen->Id;
            auto* target = Resolve(chosen->DataTable);
            static auto* tableType = FindClass(TEXT("/Script/Engine.DataTable"));
            auto& ready = m_spellRuleReady[key];
            // Checked on every cast: a table that unloads must never be written into the game's XP event.
            if (ready && (!target || !tableType || !target->IsA(tableType))) ready = false;
            if (!ready) {
                if (!target || !tableType || !target->IsA(tableType)) throw std::runtime_error(key + ": XPEvent.DataTable " + chosen->DataTable + " is not a loaded DataTable");
                auto* rowStruct = CastField<FObjectPropertyBase>(target->GetClassPrivate()->GetPropertyByNameInChain(STR("RowStruct")));
                if (rowStruct && original.Table) {
                    auto* mine = rowStruct->GetObjectPropertyValue(rowStruct->ContainerPtrToValuePtr<void>(target));
                    auto* theirs = rowStruct->GetObjectPropertyValue(rowStruct->ContainerPtrToValuePtr<void>(original.Table));
                    if (mine != theirs) throw std::runtime_error(key + ": XPEvent.DataTable rows are " + (mine ? to_string(mine->GetName()) : std::string("unknown")) +
                        ", but the game's spell XP table uses " + (theirs ? to_string(theirs->GetName()) : std::string("unknown")));
                }
                ActorHelper::FunctionCall exists(UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, STR("/Script/Engine.Default__DataTableFunctionLibrary"), false),
                    STR("/Script/Engine.DataTableFunctionLibrary:DoesDataTableRowExist"));
                exists.Arg(STR("Table"), target).Arg(STR("RowName"), FName(PS::ToWideSafe(chosen->RowName).c_str(), FNAME_Add)).Invoke();
                if (!exists.Result<bool>()) throw std::runtime_error(key + ": row '" + chosen->RowName + "' is not in " + chosen->DataTable);
                ready = true;
            }
            table = target;
            row = FName(PS::ToWideSafe(chosen->RowName).c_str(), FNAME_Add);
            Report(label, false, "on:" + key, key + ": spell-damage XP uses " + chosen->DataTable + ":" + chosen->RowName + " while " + wornItem + " is worn; later switches are not logged");
        } else if (table == currentTable && row == currentRow) {
            return;
        } else {
            Report(label, false, "off", "spell-damage XP is back on the game's own row (no listed item worn); later switches are not logged");
        }
        if (table == currentTable && row == currentRow) return;
        WriteSpellXPEvent(event, table, row);
    } catch (const std::exception& error) {
        Report(label, true, std::string("failed:") + error.what(), std::string("spell XP switch failed: ") + error.what());
    }
}
}
