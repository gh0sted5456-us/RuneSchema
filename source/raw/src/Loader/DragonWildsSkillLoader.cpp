#include "Loader/DragonWildsSkillLoader.h"
#include "Generator/CharacterNativeData.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Helper/ActorHelper.h"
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

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
namespace {
UClass* FindClass(const TCHAR* path) { return UECustom::UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, path, false); }

// Reads a bool, integer, enum, name or string parameter for a Where check. Unsupported types never match.
nlohmann::json ReadParameter(UFunction* function, void* parameters, const std::string& name) {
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
    if (auto* text = CastField<FStrProperty>(property)) {
        const auto& chars = static_cast<FString*>(value)->GetCharArray();
        return chars.Num() > 1 && chars.GetData() ? to_string(StringType(chars.GetData(), chars.Num() - 1)) : std::string{};
    }
    return nullptr;
}

UObject* ObjectParameter(UFunction* function, void* parameters, const std::string& name) {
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

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
} // namespace

DragonWildsSkillLoader::DragonWildsSkillLoader() : DragonWildsModLoaderBase("skills") {
    SetDisplayName(TEXT("Skills Loader"));
}

DragonWildsSkillLoader::~DragonWildsSkillLoader() {
    PS::ProcessEventDispatch::Remove(m_route);
    PS::SkillDefinitions::Registry::Get().Clear();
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
            const auto skills = PS::SkillDefinitions::Parse(data, mod, to_string(relative.generic_wstring()));
            PS::SkillDefinitions::Registry::Get().Add(skills);
            std::size_t sources = 0;
            for (const auto& skill : skills) sources += skill.XPSources.size();
            PS::Log<LogLevel::Normal>(STR("[SKILLS][DECLARED] owner='{}' file='{}' skills={} xp_sources={}; enrolled at startup by the data registrar.\n"),
                owner, relative.generic_wstring(), skills.size(), sources);
        } catch (const std::exception& error) {
            PS::Log<LogLevel::Error>(STR("[SKILLS][REJECTED] owner='{}' file='{}': {}. No skill from this file is declared.\n"),
                owner, relative.generic_wstring(), PS::ToWideSafe(error.what()));
            throw;
        }
    });
}

void DragonWildsSkillLoader::OnFinalizeLoad(const EEngineLifecyclePhase& phase) {
    if (phase == EEngineLifecyclePhase::GameInstanceInit) InstallXPSources();
}

void DragonWildsSkillLoader::InstallXPSources() {
    if (m_route) return;
    std::vector<FName> names;
    std::set<std::string> unique;
    for (const auto& skill : PS::SkillDefinitions::Registry::Get().Snapshot())
        for (const auto& source : skill.XPSources) {
            m_bindings[source.Function].push_back({skill, source});
            if (unique.insert(source.FunctionName()).second) names.emplace_back(PS::ToWideSafe(source.FunctionName()).c_str(), FNAME_Add);
        }
    if (names.empty()) return;
    // Routed by function name through the shared dispatcher; Observe checks the full path.
    m_route = PS::ProcessEventDispatch::Add(PS::ProcessEventDispatch::Phase::Post, std::move(names), "RuneSchemaSkillXP",
        [this](Hook::TCallbackIterationData<void>&, UObject* source, UFunction* function, void* parameters) { Observe(source, function, parameters); });
    if (!m_route) PS::Log<LogLevel::Warning>(STR("[SKILLS][XP] The XP source observer could not be registered; declared skills enroll but earn no XP from sources.\n"));
    else PS::Log<LogLevel::Normal>(STR("[SKILLS][XP] Watching {} game functions for {} XP sources.\n"), unique.size(), [&] { std::size_t n = 0; for (const auto& [path, list] : m_bindings) n += list.size(); return n; }());
}

void DragonWildsSkillLoader::Observe(UObject* source, UFunction* function, void* parameters) {
    if (!function || !parameters) return;
    const auto found = m_bindings.find(to_string(function->GetPathName()));
    if (found == m_bindings.end()) return;
    for (const auto& binding : found->second) {
        const auto& rule = binding.Source;
        const auto label = binding.Skill.Owner + ":" + binding.Skill.Path + ":" + rule.Id;
        // Each distinct key is logged once; the message may carry values that change between awards.
        const auto report = [&](bool warning, const std::string& key, const std::string& message) {
            if (m_reported.size() < 512 && m_reported.insert(label + "|" + key).second) {
                if (warning) PS::Log<LogLevel::Warning>(STR("[SKILLS][XP] {}: {}\n"), PS::ToWideSafe(label), PS::ToWideSafe(message));
                else PS::Log<LogLevel::Normal>(STR("[SKILLS][XP] {}: {}\n"), PS::ToWideSafe(label), PS::ToWideSafe(message));
            }
        };
        try {
            bool matched = true;
            for (const auto& [name, expected] : rule.Where.items())
                if (!PS::SkillDefinitions::Matches(expected, ReadParameter(function, parameters, name))) { matched = false; break; }
            if (!matched) continue;
            auto* subject = rule.Subject == "Self" ? source : ObjectParameter(function, parameters, rule.Subject);
            auto* controller = ResolveController(subject);
            if (!controller) continue; // Not a player, e.g. an NPC blocking.
            if (!m_cooldowns.Allow(to_string(controller->GetPathName()) + "|" + label, Now(), rule.CooldownSeconds)) continue;
            auto* skill = UECustom::UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, PS::ToWideSafe(binding.Skill.Path).c_str(), false);
            if (!skill) { report(true, "not-loaded", "the cooked skill is not loaded"); continue; }
            const auto result = PS::CharacterNativeData::AwardSkillXP(controller, skill, rule.XP);
            if (result.value("Applied", false))
                report(false, "applied", "first award applied (+" + std::to_string(rule.XP) + " XP, now " + std::to_string(result.value("XP", 0)) + "); later awards are not logged");
        } catch (const std::exception& error) {
            report(true, std::string("failed:") + error.what(), std::string("award failed: ") + error.what());
        }
    }
}
}
