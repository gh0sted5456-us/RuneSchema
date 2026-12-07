#include "Store.h"
#include "BypassRestore.h"
#include "ProgressRetention.h"
#include "NativeLoadHook.h"
#include "NativeLoad.h"
#include "NativeSaveFile.h"
#include "PortableExport.h"
#include "SteamImport.h"
#include "ControllerIdentity.h"
#include "SaveRuntime.h"
#include "RSSavesWorldStore.h"
#include "LaneStatus.h"
#include <LuaMadeSimple/LuaMadeSimple.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/UFunctionStructs.hpp>
#include <Unreal/CoreUObject/UObject/FStrProperty.hpp>
#include <Unreal/UObject.hpp>
#include <Unreal/CoreUObject/UObject/Class.hpp>
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <Windows.h>
#include <atomic>
#include <fstream>
#include <filesystem>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace {
using Lua = RC::LuaMadeSimple::Lua;
using namespace RC::Unreal;
namespace fs = std::filesystem;
using namespace saves::native;

using j4s::ControllerGuid;

fs::path SlotPath(const fs::path& database, const std::string& name) {
    Require(!name.empty() && name.size() <= 180 && name.front() != '.' &&
            name.back() != '.' && name.back() != ' ' &&
            name.find_first_of("<>:\"/\\|?*") == name.npos &&
            name.find('\0') == name.npos, "invalid native slot name");
    for (unsigned char c : name) Require(c >= 32, "invalid native slot name");
    const auto root = fs::canonical(PS::RSSavesRoot::LocalSaveCharactersDir(database.parent_path()));
    auto path = root / fs::u8path(name);
    path += L".json";
    return path.make_preferred();
}

struct Pending {
    std::string controller;
    std::string name;
    Document previous;
    fs::path slot;
    std::string precommitted;
    std::string bypassGuid;
};

std::string databasePath;
UFunction* primaryLoadFunction = nullptr;
std::pair<int,int> primaryLoadHook{InvalidCallbackId,InvalidCallbackId};
std::atomic<bool> primaryLoading{false};
void LoadLog(const std::string& message) noexcept {
    try {
        const auto folder=fs::u8path(databasePath).parent_path();
        fs::create_directories(folder);
        std::ofstream(folder / L"NativeLoad.log",std::ios::app) << message << '\n';
    } catch (...) {}
}
Pending pending;
std::recursive_mutex pendingMutex;

int Prepare(const Lua& lua) {
    std::lock_guard lock(pendingMutex);
    pending = {};
    try {
        Require(lua.get_stack_size() == 2 && lua.is_string(1) && lua.is_string(2), "invalid save dispatch");
        const std::string controller(lua.get_string());
        const std::string name(lua.get_string());
        auto slot = SlotPath(fs::u8path(databasePath), name);
        auto original = ReadSlot(OpenSlot(slot));
        // The character creator writes a roster save before the first GameProgress document.
        auto old = Inspect(original, /*allowNewCharacter=*/true);
        Require(old.guid == ControllerGuid(controller), "active character differs from the slot");
        fs::create_directories(fs::u8path(databasePath).parent_path());
        if (const auto loaded=PrimaryLoadGeneration(old.guid);loaded&&*loaded>old.generation) {
            saves::Section primary;
            Require(saves::ReadNative(databasePath.c_str(),old.guid,primary)==saves::Status::Ok,
                    "loaded primary save baseline unavailable");
            const auto effective=Inspect(primary.payload);
            Require(effective.guid==old.guid&&effective.generation==*loaded,
                    "loaded primary save baseline changed");
            original=primary.payload;old=effective;
        }
        if (!old.section.empty()) {
            saves::Section journal;
            const auto status = saves::ReadNative(databasePath.c_str(), old.guid, journal);
            Require(status == saves::Status::Ok || status == saves::Status::Missing, "local save journal unavailable");
            if (status == saves::Status::Missing || Inspect(journal.payload).generation < old.generation) {
                int64_t revision = 0;
                Require(saves::WriteNative(databasePath.c_str(), old.guid, journal.revision, old.version, original,
                                           revision) == saves::Status::Ok, "cannot preserve the previous save");
            }
        }
        pending = {controller, name, std::move(old), std::move(slot)};
        lua.set_string("ready");
    } catch (const std::exception& e) {
        lua.set_string(e.what());
    }
    return 1;
}

int Import(const Lua& lua) {
    try {
        Require(lua.get_stack_size() == 2 && lua.is_string(1) && lua.is_integer(2), "invalid native load");
        const std::string bytes(lua.get_string());
        Require(lua.get_integer() == std::ssize(bytes) && bytes.size() <= maxDocument, "invalid native load length");
        const bool tagged = bytes.find("\"J4SSaves\"") != bytes.npos;
        const auto portable = ReadPortableSettings();
        std::string mirrorFailure;
        const bool mirror = portable.enabled;
        if (tagged || (mirror && bytes.find("\"char_guid\"") != bytes.npos &&
                       bytes.find("\"GameProgress\"") != bytes.npos)) {
            auto character = Inspect(bytes);
            try {
                ExportPortable(databasePath, bytes, character, portable);
            } catch (const std::exception& e) { mirrorFailure = e.what(); }
            if (!character.section.empty()) {
                fs::create_directories(fs::u8path(databasePath).parent_path());
                Require(saves::SyncSections(databasePath.c_str(), character.guid, character.section, saves::SectionSync::Load) ==
                        saves::Status::Ok, "cannot load Steam mod sections");
            }
        }
        lua.set_string(mirrorFailure);
    } catch (const std::exception& e) {
        lua.set_string(e.what());
    }
    return 1;
}

std::string Merge(std::string_view bytes, const Document& current, const Document& previous) {
    Require(current.guid == previous.guid &&
            previous.generation < std::numeric_limits<int64_t>::max() &&
            current.generation >= previous.generation, "save did not advance or preserve the same character");

    saves::Section stored;
    const auto status = saves::ReadNative(databasePath.c_str(), current.guid, stored);
    Require(status == saves::Status::Ok || status == saves::Status::Missing, "local save journal unavailable");
    auto section = previous.section;
    if (status == saves::Status::Ok) {
        const auto prior = Inspect(stored.payload);
        Require(prior.guid == current.guid && prior.generation <= current.generation, "local save journal is newer");
        if (section.empty()) section = prior.section;
    }
    if (section.empty()) section = current.section;
    if (section.empty()) section = R"({"format":1,"mods":{}})";
    Require(current.section.empty() || current.section == section, "conflicting RSSaves sections");
    const auto mode = ReadPortableSettings().companionSections ? saves::SectionSync::Companion : saves::SectionSync::Embed;
    Require(saves::SyncSections(databasePath.c_str(), current.guid, section, mode) == saves::Status::Ok,
            "cannot merge Steam mod sections");
    auto draft = WithModSection(bytes, current, section);
    int64_t revision = 0;
    Require(saves::WriteNative(databasePath.c_str(), current.guid, stored.revision, current.version, draft, revision) ==
            saves::Status::Ok, "cannot journal complete save");

    return draft;
}

void PreserveNative(std::string_view bytes, const Document& current) {
    auto backup = fs::u8path(databasePath).parent_path() / L"PreviewRecovery";
    fs::create_directories(backup);
    const auto attributes = GetFileAttributesW(backup.c_str());
    Require(attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT),
            "recovery folder redirected");
    backup /= fs::u8path(current.guid + ".json");
    Publish(backup, bytes, PublishMode::Upsert);
    Require(ReadSlot(OpenSlot(backup)) == bytes, "recovery copy did not verify");
}

#ifdef J4S_STEAM_PRECOMMIT
decltype(&MoveFileW) moveFile = nullptr;
decltype(&MoveFileExW) moveFileEx = nullptr;
decltype(&ReplaceFileW) replaceFile = nullptr;

fs::path NativePath(const wchar_t* raw) {
    std::wstring_view path(raw);
    if (path.starts_with(L"\\\\?\\")) path.remove_prefix(4);
    return fs::path(path).lexically_normal().make_preferred();
}

bool IsWorldSaveTarget(const fs::path& target) {
    if (_wcsicmp(target.extension().c_str(), L".sav") != 0) return false;
    if (_wcsicmp(target.filename().c_str(), L"EnhancedInputUserSettings.sav") == 0) return false;
    return _wcsicmp(target.parent_path().filename().c_str(), L"SaveGames") == 0;
}

bool IsCharacterSaveTarget(const fs::path& target) {
    const auto ext = target.extension().wstring();
    const auto parent = target.parent_path().filename().wstring();
    return _wcsicmp(ext.c_str(), L".json") == 0 && _wcsicmp(parent.c_str(), L"SaveCharacters") == 0;
}
bool BeforeFinalMove(const wchar_t* source, const wchar_t* destination) noexcept {
    if (!source || !destination) return true;
    // Mirror Steam SPUD world saves to %LOCALAPPDATA%\J4SSaves\worlds\ (read-only, never blocks native save).
    try {
        const auto target = NativePath(destination);
        if (IsWorldSaveTarget(target)) {
            const auto staged = NativePath(source);
            if (staged.is_absolute() && fs::is_regular_file(staged)) {
                const auto raw = PS::RSSavesWorldStore::ReadBinary(staged);
                if (raw.size() >= 8 && raw.substr(0, 4) == "SAVE") {
                    const auto slot = PS::RSSavesWorldStore::WideToUtf8(target.stem().wstring());
                    const auto root = PS::RSSavesWorldStore::DefaultRoot();
                    if (!root.empty() && PS::RSSavesWorldStore::ValidSlot(slot)) {
                        const auto result = PS::RSSavesWorldStore::MirrorWorld(root, slot, raw, "Save");
                        if (result.Mirrored || result.BackupCreated)
                            LoadLog("Mirrored Steam world '" + slot + "' (" + std::to_string(raw.size()) + " bytes)");
                    }
                }
            }
            return true;
        }
    } catch (const std::exception& e) {
        LoadLog(std::string("Steam world mirror skipped: ") + e.what());
        return true;
    } catch (...) {
        return true;
    }
    bool matchedPrimary=false;
    try {
        std::lock_guard lock(pendingMutex);
        const auto target = NativePath(destination);
        const bool hasPending = !pending.controller.empty() && _wcsicmp(target.c_str(), pending.slot.c_str()) == 0;
        const bool directCharSave = !hasPending && !databasePath.empty() && IsCharacterSaveTarget(target);
        if (!hasPending && !directCharSave) return true;
        matchedPrimary = hasPending;
        const auto staged = NativePath(source);
        if (!staged.is_absolute() || _wcsicmp(staged.c_str(), target.c_str()) == 0 ||
            _wcsicmp(staged.parent_path().c_str(), target.parent_path().c_str()) != 0) return true;
        const auto raw = ReadSlot(OpenSlot(staged));
        if (hasPending && !pending.precommitted.empty() && pending.precommitted == raw) return true;
        if (directCharSave) {
            if (raw.size() < 64 || raw[0] != '{' || raw.find("\"char_guid\"") == std::string::npos || raw.find("\"GameProgress\"") == std::string::npos)
                return true;
            matchedPrimary = true;
        }
        // After Save Bypass entered this character, bring back its unaffected progress first (BypassRestore.h),
        // then monotonically retain unlocked progress and annotate held items from RSSaves's authoritative copy.
        std::string source = raw, bypassGuid;
        try {
            const auto who = Inspect(raw).guid;
            auto applied = saves::native::ApplyPendingBypassRestore(databasePath, who, raw, LoadLog);
            if (!applied.document.empty()) source = std::move(applied.document);
            bypassGuid = std::move(applied.bypassGuidToClear);
            if (auto retained = saves::native::ApplyProgressRetentionForSave(databasePath, databasePath, who, source, LoadLog, "Steam");
                !retained.empty()) {
                source = std::move(retained);
            }
        } catch (const std::exception& e) {
            source = raw;
            LoadLog(std::string("Save Bypass / progress retention skipped; the save is written as the game made it: ") + e.what());
        }
        const auto current = Inspect(source);
        Document baseline = hasPending ? pending.previous : current;
        if (!hasPending) {
            saves::Section stored;
            if (saves::ReadNative(databasePath.c_str(), current.guid, stored) == saves::Status::Ok) {
                try {
                    const auto prior = Inspect(stored.payload);
                    if (prior.guid == current.guid && prior.generation <= current.generation) baseline = prior;
                } catch (...) {}
            }
        }
        auto draft = Merge(source, current, baseline);
        if (draft != raw) {
            PreserveNative(raw, current);
            if (ReadSlot(OpenSlot(staged)) != raw) return false;
            try {
                Publish(staged, draft, PublishMode::Replace);
                Require(ReadSlot(OpenSlot(staged)) == draft, "Steam temporary save did not verify");
            } catch (...) {
                try {
                    if (ReadSlot(OpenSlot(staged)) == raw) return false;
                } catch (...) {}
                try {
                    const bool exists = GetFileAttributesW(staged.c_str()) != INVALID_FILE_ATTRIBUTES;
                    Publish(staged, raw, exists ? PublishMode::Replace : PublishMode::Create);
                    Require(ReadSlot(OpenSlot(staged)) == raw,"native staging restore differs");
                    return false;
                } catch (...) {
                    return false;
                }
            }
        }
        if (hasPending) {
            pending.precommitted = std::move(draft);
            // Defer ClearBypass until Complete() verifies the final file on disk so a failed MoveFile/ReplaceFile never drops the backup.
            if (!bypassGuid.empty()) pending.bypassGuid = std::move(bypassGuid);
        } else if (!bypassGuid.empty()) {
            try { saves::native::ClearBypass(databasePath, bypassGuid); } catch (...) {}
        }
    } catch (const std::exception& e) {
        if (!matchedPrimary) return true;
        LoadLog(std::string("Native character save held; existing slot retained: ")+e.what());
        return false;
    } catch (...) {
        if (!matchedPrimary) return true;
        LoadLog("Native character save held; existing slot retained after an unknown staging failure");
        return false;
    }
    return true;
}

BOOL WINAPI Move(const wchar_t* source, const wchar_t* target) {
    const auto last = GetLastError();
    if (!BeforeFinalMove(source, target)) { SetLastError(ERROR_WRITE_FAULT); return FALSE; }
    SetLastError(last);
    return moveFile(source, target);
}

BOOL WINAPI MoveEx(const wchar_t* source, const wchar_t* target, DWORD flags) {
    const auto last = GetLastError();
    if (!(flags & MOVEFILE_DELAY_UNTIL_REBOOT) && !BeforeFinalMove(source, target)) {
        SetLastError(ERROR_WRITE_FAULT);
        return FALSE;
    }
    SetLastError(last);
    return moveFileEx(source, target, flags);
}

BOOL WINAPI Replace(const wchar_t* target, const wchar_t* source, const wchar_t* backup,
                    DWORD flags, LPVOID exclude, LPVOID reserved) {
    const auto last = GetLastError();
    if (!BeforeFinalMove(source, target)) { SetLastError(ERROR_WRITE_FAULT); return FALSE; }
    SetLastError(last);
    return replaceFile(target, source, backup, flags, exclude, reserved);
}

// Returns which of the three final-move imports could not be hooked (empty when all three are). Installed once,
// whichever of Lua start or Unreal init comes first.
const std::string& InstallFinalMoveHooks() {
    static const std::string missing = [] {
        const auto image = GetModuleHandleW(nullptr);
        std::string names;
        const auto note = [&](bool installed, const char* name) { if (!installed) names += (names.empty() ? "" : ", ") + std::string(name); };
        note(j4s::steam::InstallImport(image, "MoveFileW", Move, moveFile), "MoveFileW");
        note(j4s::steam::InstallImport(image, "MoveFileExW", MoveEx, moveFileEx), "MoveFileExW");
        note(j4s::steam::InstallImport(image, "ReplaceFileW", Replace, replaceFile), "ReplaceFileW");
        if (!names.empty())
            LoadLog("Steam save protection is off: the game no longer imports " + names +
                    ". Character loading stays on; saves are written as the game makes them.");
        return names;
    }();
    return missing;
}
#endif

// The game acknowledged this save on disk and J4SSaves read the final file back. Record which
// section revisions it embedded. Anything that is not the prepared character's next generation is
// left unconfirmed. Returns an empty string, or why no receipt was recorded.
std::string RecordReceipt(const Document& written, const Document& previous) {
    if (written.guid != previous.guid || previous.generation == std::numeric_limits<int64_t>::max() ||
        written.generation != previous.generation + 1) return "; save receipt not recorded: unexpected character or generation";
    const auto status = saves::RecordEmbedded(databasePath.c_str(), written.guid,
                                              static_cast<int>(j4s::SaveRuntime::Steam), written.generation, written.section);
    return status == saves::Status::Ok ? std::string{} : std::string("; save receipt not recorded: ") + saves::Name(status);
}

int Complete(const Lua& lua) {
    std::lock_guard lock(pendingMutex);
    auto saved = std::exchange(pending, {});
    try {
        Require(lua.get_stack_size() == 3 && lua.is_string(1) && lua.is_string(2) && lua.is_integer(3),
                "invalid save acknowledgment");
        const std::string controller(lua.get_string());
        const std::string name(lua.get_string());
        const auto result = lua.get_integer();
        Require(!saved.controller.empty() && saved.controller == controller && saved.name == name &&
                result == 1 && ControllerGuid(controller) == saved.previous.guid, "save acknowledgment did not match");
        const auto file = OpenSlot(saved.slot);
        auto bytes = ReadSlot(file);
        const auto current = Inspect(bytes);
        if (!saved.precommitted.empty()) {
            Require(bytes == saved.precommitted, "Steam final save differs from the staged draft");
            if (!saved.bypassGuid.empty()) try { saves::native::ClearBypass(databasePath, saved.bypassGuid); } catch (...) {}
            const auto receipt = RecordReceipt(current, saved.previous);
            ExportPortable(databasePath, bytes, current, ReadPortableSettings());
            lua.set_string("published before final move" + receipt);
            return 1;
        }
        // Fallback path when BeforeFinalMove did not intercept the temp-file swap: still restore any pending Save Bypass progress and retain monotonic unlocks before Merge.
        auto applied = saves::native::ApplyPendingBypassRestore(databasePath, current.guid, bytes, LoadLog, "fallback");
        std::string source = applied.document.empty() ? bytes : std::move(applied.document);
        if (auto retained = saves::native::ApplyProgressRetentionForSave(databasePath, databasePath, current.guid, source, LoadLog, "Steam fallback");
            !retained.empty()) {
            source = std::move(retained);
        }
        const auto fallbackBypassGuid = std::move(applied.bypassGuidToClear);
        const auto mergeCurrent = source == bytes ? current : Inspect(source);
        const auto draft = Merge(source, mergeCurrent, saved.previous);

        if (draft != bytes) {
            PreserveNative(bytes, current);
            Require(ReadSlot(OpenSlot(saved.slot)) == bytes, "native slot changed during publication");
            Publish(saved.slot, draft, PublishMode::Replace);
            Require(ReadSlot(OpenSlot(saved.slot)) == draft, "published save readback differs");
        }
        if (!fallbackBypassGuid.empty()) try { saves::native::ClearBypass(databasePath, fallbackBypassGuid); } catch (...) {}
        const auto receipt = RecordReceipt(draft == bytes ? current : Inspect(draft), saved.previous);
        ExportPortable(databasePath, draft, current, ReadPortableSettings());
        lua.set_string("published" + receipt);
    } catch (const std::exception& e) {
        lua.set_string(e.what());
    }
    return 1;
}
}

void RegisterSteamCloudPreview(const Lua& lua, std::string database) {
    if (database.empty()) return;
    if (databasePath.empty()) databasePath = std::move(database);
    else Require(databasePath == database, "Steam native primary store changed during initialization");
#ifdef J4S_STEAM_PRECOMMIT
    (void)InstallFinalMoveHooks();
#endif
    lua.register_function("RSSavesPreviewImport", Import);
    lua.register_function("J4SPreviewImport", Import);
    lua.register_function("RSSavesPreviewPrepare", Prepare);
    lua.register_function("J4SPreviewPrepare", Prepare);
    lua.register_function("RSSavesPreviewComplete", Complete);
    lua.register_function("J4SPreviewComplete", Complete);
}

j4s::LaneStatus StartSteamNativeLoad(std::string database) {
    j4s::LaneStatus status;
    // Reported from whichever path returns (see LaneStatus.h).
    const auto finish=[&](std::string reason) {
        status.characterLoad=primaryLoading;
#ifdef J4S_STEAM_PRECOMMIT
        const auto& missing=InstallFinalMoveHooks();
        status.saveProtection=missing.empty();
        if (!missing.empty()) reason+=(reason.empty()?"":"; ")+std::string("the game no longer imports ")+missing;
#else
        reason+=(reason.empty()?"":"; ")+std::string("save protection is not built in");
#endif
        // Steam receipts are posted by RSSaves' Lua script (Server_ClientSaveToDiskResult), which logs its own
        // missing bindings; nothing native can fail here.
        status.receipts=true;
        status.reason=std::move(reason);
        return status;
    };
    if (database.empty()) return finish("no RSSaves database");
    if (primaryLoading) return finish({});
    databasePath=std::move(database);
    auto* function=UObjectGlobals::StaticFindObject<UFunction*>(nullptr,nullptr,
        L"/Script/Dominion.PersistentStoreLocalPlayer:OnLoadingComplete");
    if (!function || !function->HasAnyFunctionFlags(FUNC_Native)) {
        LoadLog("Native primary load binding unavailable; native loading is unchanged"); return finish("the game's OnLoadingComplete function is missing");
    }
    FStrProperty* text=nullptr; FBoolProperty* success=nullptr;
    for (auto* field:TFieldRange<FProperty>(function,EFieldIterationFlags::IncludeDeprecated)) {
        if (!field->HasAnyPropertyFlags(CPF_Parm) || field->HasAnyPropertyFlags(CPF_ReturnParm)) continue;
        const int offset=field->GetOffset_Internal(),size=field->GetElementSize();
        if (field->GetArrayDim()!=1 || offset<0 || size<=0 || offset>function->GetParmsSize() ||
            size>function->GetParmsSize()-offset) { LoadLog("Native primary frame layout unavailable"); return finish("OnLoadingComplete has an unexpected parameter layout"); }
        if (auto* str=CastField<FStrProperty>(field)) {
            if (text || size!=sizeof(FString) || offset%alignof(FString)) { LoadLog("Native primary text parameter unavailable"); return finish("OnLoadingComplete has an unexpected text parameter"); }
            text=str;
        }
        if (auto* boolean=CastField<FBoolProperty>(field)) { if (success) { LoadLog("Native primary result parameter unavailable"); return finish("OnLoadingComplete has more than one result parameter"); } success=boolean; }
    }
    if (!text || !success) { LoadLog("Native primary load parameters unavailable"); return finish("OnLoadingComplete no longer has the expected parameters"); }
    HMODULE self=nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&StartSteamNativeLoad),&self)) return finish("RSSaves could not pin its module");
    auto ids=UObjectGlobals::RegisterHook(function,[text,success](UnrealScriptFunctionCallableContext& context,void*) {
        if (!primaryLoading) return;
        try {
            const auto action=j4s::ApplyPrimaryLoad(context.TheStack.Locals(),text,success,databasePath,databasePath,
                                                    ReadPortableSettings().companionSections,{},
                                                    [](const std::string& message) { LoadLog(message); });
            if (action==j4s::PrimaryLoad::Recovered)
                LoadLog("Complete RSSaves primary character supplied; native validation and world entry are still pending");
        } catch (const std::exception& e) { LoadLog(e.what()); }
    },[](UnrealScriptFunctionCallableContext& context,void*) {
        j4s::RestorePrimaryLoad(context.TheStack.Locals());
    },nullptr);
    if (ids.first==InvalidCallbackId) { LoadLog("Native primary hook registration unavailable"); return finish("UE4SS refused the OnLoadingComplete hook"); }
    primaryLoadFunction=function;primaryLoadHook=ids;primaryLoading=true;
    LoadLog("Complete native primary character load adapter active");
    return finish({});
}
void StopSteamNativeLoad() {
    primaryLoading=false;
    if (primaryLoadFunction) {
        try { UObjectGlobals::UnregisterHook(primaryLoadFunction,primaryLoadHook); } catch (...) {}
        primaryLoadFunction=nullptr;
    }
}
