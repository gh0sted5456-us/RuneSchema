#include "NativeLoadHook.h"
#include "LoadoutRetry.h"
#include "BypassRestore.h"
#include "NativeLoad.h"
#include "NativeSaveJson.h"
#include "SkillRetention.h"
#include "Store.h"
#include <Windows.h>
#include <Unreal/FString.hpp>
#include <Unreal/UObject.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/CoreUObject/UObject/FStrProperty.hpp>
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <cstring>
#include <limits>
#include <list>
#include <optional>
#include <utility>
#include <vector>

namespace j4s {
namespace {
struct Argument {
    void* frame;
    RC::Unreal::FString* destination;
    RC::Unreal::FString held;
};
thread_local std::list<Argument> arguments;

std::string Utf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    const auto count = static_cast<int>(wide.size());
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), count, nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string bytes(length, '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), count, bytes.data(), length, nullptr, nullptr)
        != length) return {};
    return bytes;
}

void Note(LoadLogger log, const std::string& message) {
    if (log) log("Skill retention: " + message);
}

std::string Describe(const std::vector<saves::native::SkillEntry>& entries) {
    std::string text;
    for (const auto& entry : entries) {
        if (!text.empty()) text += ", ";
        text += entry.id + " (Xp " + std::to_string(entry.xp) + ")";
    }
    return text;
}

// Applies the skill pass to document. Never throws; on any problem the document is unchanged.
bool RetainSkills(std::string& document, const std::string& sections, const std::string& previous, LoadLogger log) {
    try {
        if (document.find("\"Skills\"") == document.npos) return false;
        const auto registered = RegisteredSkills();
        if (registered.empty()) {
            Note(log, "Skill registry unavailable; character skill entries are unchanged");
            return false;
        }
        auto pass = saves::native::RetainSkills(sections.c_str(), document, previous, registered);
        if (!pass.kept.empty())
            Note(log, "Kept XP of " + std::to_string(pass.kept.size()) +
                 " unregistered skill(s) out of this load: " + Describe(pass.kept));
        if (!pass.restored.empty())
            Note(log, "Restored kept XP of " + std::to_string(pass.restored.size()) +
                 " registered skill(s): " + Describe(pass.restored));
        if (!pass.retired.empty())
            Note(log, "The character save now carries " + std::to_string(pass.retired.size()) +
                 " previously kept skill(s): " + Describe(pass.retired));
        if (!pass.problem.empty()) Note(log, pass.problem);
        if (!pass.changed) return false;
        document = std::move(pass.document);
        return true;
    } catch (const std::exception& e) {
        Note(log, std::string("Skill retention skipped; character skill entries are unchanged: ") + e.what());
        return false;
    }
}
}

std::unordered_set<std::string> RegisteredSkills() {
    using namespace RC::Unreal;
    std::unordered_set<std::string> ids;
    std::vector<UObject*> found;
    UObjectGlobals::FindAllOf(L"SkillSubsystem", found);
    for (auto* object : found) {
        if (!object || object->HasAnyFlags(RF_ClassDefaultObject) || object->HasAnyFlags(RF_ArchetypeObject)) continue;
        auto* property = CastField<FMapProperty>(object->GetPropertyByNameInChain(L"PersistenceIDToDataMap"));
        if (!property || property->GetArrayDim() != 1) continue;
        auto* key = property->GetKeyProp();
        auto* value = property->GetValueProp();
        if (!key || !value || !CastField<FStrProperty>(key) || key->GetElementSize() != sizeof(FString) ||
            value->GetElementSize() != sizeof(void*)) continue;
        const auto layout = FScriptMap::GetScriptLayout(sizeof(FString), alignof(FString), sizeof(void*), alignof(void*));
        auto* map = property->ContainerPtrToValuePtr<FScriptMap>(object);
        if (!map) continue;
        const auto count = map->GetMaxIndex();
        if (count < 0 || count > 1 << 20) continue;
        for (int32 index = 0; index < count; ++index) {
            if (!map->IsValidIndex(index)) continue;
            auto* pair = static_cast<std::uint8_t*>(map->GetData(index, layout));
            if (!pair) continue;
            void* data = nullptr;
            std::memcpy(&data, pair + layout.ValueOffset, sizeof(data));
            if (!data) continue;
            auto& chars = reinterpret_cast<FString*>(pair)->GetCharArray();
            if (chars.Num() <= 1 || chars.Num() > 512 || chars.Max() < chars.Num() || !chars.GetData()) continue;
            const std::wstring_view wide(chars.GetData(), chars.Num() - 1);
            if (wide.find(L'\0') != wide.npos) continue;
            if (auto id = Utf8(wide); !id.empty()) ids.insert(std::move(id));
        }
    }
    return ids;
}

void RestorePrimaryLoad(void* frame) {
    for (auto it=arguments.end(); it!=arguments.begin();) {
        --it;
        if (it->frame!=frame) continue;
        std::swap(it->destination->GetCharArray(),it->held.GetCharArray());
        arguments.erase(it);
        return;
    }
}
PrimaryLoad ApplyPrimaryLoad(void* frame, RC::Unreal::FStrProperty* text, RC::Unreal::FBoolProperty* success,
                             const std::string& journal, const std::string& sections, bool companion,
                             std::string_view onlyCharacter, LoadLogger log) {
    using namespace RC::Unreal;
    using namespace saves::native;
    if (!frame || !text || !success || text->GetElementSize() != sizeof(FString)) return PrimaryLoad::Unchanged;
    auto* value = text->GetPropertyValuePtr(text->ContainerPtrToValuePtr<void>(frame));
    auto& chars = value->GetCharArray();
    if (chars.Num() <= 1 || chars.Num() > maxDocument || chars.Max() < chars.Num() || !chars.GetData())
        return PrimaryLoad::Unchanged;
    std::wstring wide(chars.Num(), L'\0');
    SIZE_T copied = 0;
    Require(ReadProcessMemory(GetCurrentProcess(), chars.GetData(), wide.data(), wide.size()*sizeof(wchar_t), &copied)
                && copied == wide.size()*sizeof(wchar_t) && wide.back() == L'\0', "native load string unreadable");
    wide.pop_back();
    if (wide.find(L"\"char_guid\"") == wide.npos) return PrimaryLoad::Unchanged;
    const auto count = static_cast<int>(wide.size());
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), count, nullptr, 0, nullptr, nullptr);
    Require(length > 0 && length <= maxDocument, "native character load encoding or size is invalid");
    std::string bytes(length, '\0');
    Require(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), count, bytes.data(), length, nullptr, nullptr)
                == length, "native character load conversion failed");
    const bool provided = success->GetPropertyValueInContainer(frame);

    // J4SSaves' earlier complete copy, read before LoadPrimary refreshes it. It still lists skills that
    // another mod may have removed from this load before J4SSaves saw it.
    std::string previous;
    try {
        saves::Section retained;
        if (saves::ReadNative(journal.c_str(), Inspect(bytes, true).guid, retained) == saves::Status::Ok)
            previous = std::move(retained.payload);
    } catch (const std::exception&) {}

    // The skill pass runs even when the primary store fails, so a missing skill never blocks the load.
    NativeLoad result{bytes};
    std::optional<std::string> failure;
    try {
        result = LoadPrimary(journal.c_str(), sections.c_str(), bytes, provided, companion, onlyCharacter);
    } catch (const std::exception& e) {
        failure = e.what();
        result = NativeLoad{bytes};
    }
    std::string document = result.replaced ? result.document : bytes;
    const bool skills = (provided || result.recovered) && RetainSkills(document, sections, previous, log);

    // The game refused this character's last load:
    // Stage 1: unequip hand, ammo and quick slots (items stay in Inventory; worn gear stays equipped).
    // Stage 2 (or if Stage 1 had no reference slots): also move worn Loadout pieces to Inventory or
    // PersonalInventory, and write a durable splice backup for any piece that cannot fit in either.
    bool unequipped = false;
    auto appliedStage = saves::native::RetryStage::None;
    std::string character;
    const std::string preRetryDocument = document;
    try { character = Inspect(bytes, true).guid; } catch (const std::exception&) {}
    try {
        if (!character.empty()) {
            const auto stage = saves::native::TakeRefusedStage(sections, character);
            if (stage == saves::native::RetryStage::References) {
                auto pass = saves::native::UnequipInventoryLoadout(document);
                if (!pass.slots.empty()) {
                    std::string slots;
                    for (const auto& slot : pass.slots) slots += (slots.empty() ? "" : ", ") + slot;
                    document = std::move(pass.document);
                    unequipped = true;
                    appliedStage = saves::native::RetryStage::References;
                    if (log) log("Loadout retry (stage 1): the game refused this character's last load. Unequipped loadout slot(s) " + slots +
                                 " for this load; those items stay in the inventory. Re-equip them in game.");
                } else {
                    // No hand/ammo/quick slots were equipped; escalate directly to moving worn equipment.
                    auto fullPass = saves::native::UnequipAllLoadout(document);
                    if (!fullPass.slots.empty()) {
                        std::string backupPath;
                        if (!fullPass.unplaced.empty())
                            backupPath = saves::native::SaveUnplacedLoadoutBackup(sections, character, fullPass.unplaced, preRetryDocument);
                        document = std::move(fullPass.document);
                        unequipped = true;
                        appliedStage = saves::native::RetryStage::AllLoadout;
                        if (log) {
                            std::string msg = "Loadout retry (stage 2): moved equipped items out of Loadout (to inventory=" +
                                              std::to_string(fullPass.movedToInventory) + ", to personal storage=" +
                                              std::to_string(fullPass.movedToPersonal);
                            if (!fullPass.unplaced.empty())
                                msg += ", backed up for manual splicing=" + std::to_string(fullPass.unplaced.size()) + " at " + backupPath;
                            msg += ").";
                            log(msg);
                        }
                    } else if (log) {
                        appliedStage = saves::native::RetryStage::AllLoadout;
                        log("Loadout retry: the game refused this character's last load, but no loadout items are equipped to retry without.");
                    }
                }
            } else if (stage == saves::native::RetryStage::AllLoadout) {
                auto fullPass = saves::native::UnequipAllLoadout(document);
                if (!fullPass.slots.empty()) {
                    std::string backupPath;
                    if (!fullPass.unplaced.empty())
                        backupPath = saves::native::SaveUnplacedLoadoutBackup(sections, character, fullPass.unplaced, preRetryDocument);
                    document = std::move(fullPass.document);
                    unequipped = true;
                    appliedStage = saves::native::RetryStage::AllLoadout;
                    if (log) {
                        std::string msg = "Loadout retry (stage 2): stage 1 was refused; moved worn equipment out of Loadout (to inventory=" +
                                          std::to_string(fullPass.movedToInventory) + ", to personal storage=" +
                                          std::to_string(fullPass.movedToPersonal);
                        if (!fullPass.unplaced.empty())
                            msg += ", backed up for manual splicing=" + std::to_string(fullPass.unplaced.size()) + " at " + backupPath;
                        msg += ").";
                        log(msg);
                    }
                } else {
                    appliedStage = saves::native::RetryStage::AllLoadout;
                    if (log) log("Loadout retry (stage 2): no worn loadout items remain to move out of Loadout.");
                }
            }
        }
    } catch (const std::exception& e) {
        if (log) log(std::string("Loadout retry skipped; the loadout is unchanged: ") + e.what());
    }
    if (!character.empty()) {
        saves::native::NoteSupplied(character, appliedStage);
        // Kept in memory only; written to disk if RuneSchema reports that Save Bypass entered this load.
        // Keep the pre-retry copy so Save Bypass restore still sees the original worn Loadout pieces.
        saves::native::NoteSuppliedDocument(character, preRetryDocument);
    }

    if (!result.replaced && !skills && !unequipped) {
        if (failure) throw std::runtime_error(*failure);
        if (!result.character.empty() && provided)
            RememberPrimaryLoad(result.character,result.generation);
        return PrimaryLoad::Unchanged;
    }
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, document.data(),
                                        static_cast<int>(document.size()), nullptr, 0);
    Require(size > 0 && size < std::numeric_limits<int>::max(), "primary character load encoding is invalid");
    std::wstring replacement(size, L'\0');
    Require(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, document.data(),
            static_cast<int>(document.size()), replacement.data(), size) == size, "primary character load conversion failed");
    // Use the initialized Unreal allocator. Never write beyond the provider's original FString capacity.
    FString owned(replacement);
    Require(owned.GetCharArray().Num() == size + 1 && owned.GetCharArray().GetData() &&
            std::wstring_view(owned.GetCharArray().GetData(), size) == replacement,
            "primary character FString allocation failed");
    // Native event frames can borrow the caller's FString buffer; return it unchanged after the call.
    auto& argument=arguments.emplace_back(frame,value,std::move(owned));
    std::swap(chars,argument.held.GetCharArray());
    if (result.recovered) success->SetPropertyValueInContainer(frame, true);
    // The skill-only path still reports the original primary-store problem after supplying the document.
    if (failure) throw std::runtime_error(*failure);
    if (!result.character.empty()) RememberPrimaryLoad(result.character,result.generation);
    return result.recovered ? PrimaryLoad::Recovered : PrimaryLoad::Supplied;
}
}
