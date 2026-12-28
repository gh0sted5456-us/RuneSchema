#include "Store.h"
#include "AsyncSaveWork.h"
#include "NativeCommit.h"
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
    Document precommittedDoc;
    std::string bypassGuid;
};

struct CachedSlot {
    FILETIME writeTime{};
    ULONGLONG size = 0;
    Document doc;
};

bool ReadFileStamp(const fs::path& path, FILETIME& writeTime, ULONGLONG& size) noexcept {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return false;
    if (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    writeTime = data.ftLastWriteTime;
    size = (static_cast<ULONGLONG>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    return true;
}

std::wstring LowerPathKey(const fs::path& path) {
    auto s = path.wstring();
    for (auto& ch : s) ch = static_cast<wchar_t>(towlower(ch));
    return s;
}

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
std::unordered_map<std::wstring, CachedSlot> slotCache;
std::recursive_mutex pendingMutex;

int Prepare(const Lua& lua) {
    std::lock_guard lock(pendingMutex);
    pending = {};
    try {
        Require(lua.get_stack_size() == 2 && lua.is_string(1) && lua.is_string(2), "invalid save dispatch");
        const std::string controller(lua.get_string());
        const std::string name(lua.get_string());
        auto slot = SlotPath(fs::u8path(databasePath), name);
        const auto expectedGuid = ControllerGuid(controller);
        FILETIME writeTime{};
        ULONGLONG fileSize = 0;
        const auto cacheKey = LowerPathKey(slot);
        if (ReadFileStamp(slot, writeTime, fileSize)) {
            if (const auto it = slotCache.find(cacheKey); it != slotCache.end() &&
                it->second.size == fileSize &&
                it->second.writeTime.dwLowDateTime == writeTime.dwLowDateTime &&
                it->second.writeTime.dwHighDateTime == writeTime.dwHighDateTime &&
                it->second.doc.guid == expectedGuid) {
                pending = {controller, name, it->second.doc, std::move(slot)};
                lua.set_string("ready");
                return 1;
            }
        }
        AsyncSaveWorker::Shared().FlushCharacter();
        auto original = ReadSlot(OpenSlot(slot));
        // The character creator writes a roster save before the first GameProgress document.
        auto old = Inspect(original, /*allowNewCharacter=*/true);
        Require(old.guid == expectedGuid, "active character differs from the slot");
        fs::create_directories(fs::u8path(databasePath).parent_path());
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
        if (ReadFileStamp(slot, writeTime, fileSize))
            slotCache[cacheKey] = CachedSlot{writeTime, fileSize, old};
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

NativeCommit Merge(std::string_view bytes, const Document& current, const Document& previous) {
    Require(current.guid == previous.guid, "save changed character");
    int64_t priorCount = -1;
    saves::Section stored;
    const auto status = saves::ReadNative(databasePath.c_str(), current.guid, stored);
    Require(status == saves::Status::Ok || status == saves::Status::Missing, "local save journal unavailable");
    auto section = previous.section;
    if (status == saves::Status::Ok) {
        const auto prior = Inspect(stored.payload);
        Require(prior.guid == current.guid, "Steam journal GUID differs");
        priorCount = prior.generation;
        if (section.empty()) section = prior.section;
    }
    if (section.empty()) section = current.section;
    if (section.empty()) section = R"({"format":1,"mods":{}})";
    Require(current.section.empty() || current.section == section, "conflicting RSSaves sections");
    const auto mode = ReadPortableSettings().companionSections ? saves::SectionSync::Companion : saves::SectionSync::Embed;
    Require(saves::SyncSections(databasePath.c_str(), current.guid, section, mode) == saves::Status::Ok,
            "cannot merge Steam mod sections");
    auto draft = WithModSection(bytes, current, section);
    return StageNative(current, stored.revision, priorCount, std::move(draft));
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
bool BeforeFinalMove(const wchar_t* source, const wchar_t* destination, std::optional<NativeCommit>& write,
                     std::optional<Document>& committedDoc, std::string& clearAfterMove, bool& isWorldTarget) noexcept {
    if (!source || !destination) return true;
    // Never stall the game's MoveFileExW on multi-MB world .sav files: FinalMove enqueues
    // a coalesced background mirror right after the atomic rename completes.
    try {
        const auto target = NativePath(destination);
        if (IsWorldSaveTarget(target)) {
            isWorldTarget = true;
            return true;
        }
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
        // Ensure any prior async journal write finished before reading RSSaves.sqlite3.
        AsyncSaveWorker::Shared().FlushCharacter();
        // After Save Bypass entered this character, bring back its unaffected progress first (BypassRestore.h),
        // then monotonically retain unlocked progress and annotate held items from RSSaves's authoritative copy.
        std::string source = raw, bypassGuid;
        std::optional<Document> rawDoc;
        try {
            rawDoc = Inspect(raw);
            const auto& who = rawDoc->guid;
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
        const auto current = (rawDoc && source == raw) ? *rawDoc : Inspect(source);
        auto stage = Merge(source, current, hasPending ? pending.previous : current);
        const auto& draft = *stage.bytes;
        if (draft != raw) {
            // Live slot on disk is still untouched until move() runs; write PreviewRecovery off-thread.
            AsyncSaveWorker::Shared().EnqueueCharacter([rawCopy = raw, curDoc = current] {
                try { PreserveNative(rawCopy, curDoc); } catch (...) {}
            });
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
        const auto finalDoc = (draft == source) ? current : Inspect(draft);
        if (hasPending) {
            pending.precommitted = draft;
            pending.precommittedDoc = finalDoc;
            // Defer ClearBypass until Complete() verifies the final file on disk so a failed MoveFile/ReplaceFile never drops the backup.
            if (!bypassGuid.empty()) pending.bypassGuid = std::move(bypassGuid);
        }
        if (!hasPending) clearAfterMove = std::move(bypassGuid);
        committedDoc = finalDoc;
        write = std::move(stage);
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

template<class MoveAction>
BOOL FinalMove(const wchar_t* source, const wchar_t* target, MoveAction move) {
    const auto incoming = GetLastError();
    std::optional<NativeCommit> write;
    std::optional<Document> committedDoc;
    std::string clearAfterMove;
    bool isWorldTarget = false;
    if (!BeforeFinalMove(source, target, write, committedDoc, clearAfterMove, isWorldTarget)) { SetLastError(ERROR_WRITE_FAULT); return FALSE; }
    SetLastError(incoming);
    const BOOL ok = move();
    const auto result = GetLastError();
    if (ok && isWorldTarget) {
        try {
            const auto destPath = NativePath(target);
            const auto slot = PS::RSSavesWorldStore::WideToUtf8(destPath.stem().wstring());
            if (PS::RSSavesWorldStore::ValidSlot(slot)) {
                AsyncSaveWorker::Shared().EnqueueWorld(slot, [destPath, slot] {
                    try {
                        if (!fs::is_regular_file(destPath)) return;
                        const auto raw = PS::RSSavesWorldStore::ReadBinary(destPath);
                        if (raw.size() < 8 || raw.substr(0, 4) != "SAVE") return;
                        const auto root = PS::RSSavesWorldStore::DefaultRoot();
                        if (root.empty()) return;
                        const auto mirrored = PS::RSSavesWorldStore::MirrorWorld(root, slot, raw, "Save");
                        if (mirrored.Mirrored || mirrored.BackupCreated)
                            LoadLog("Mirrored Steam world '" + slot + "' (" + std::to_string(raw.size()) + " bytes)");
                    } catch (const std::exception& e) {
                        LoadLog(std::string("Steam world mirror skipped: ") + e.what());
                    } catch (...) {}
                });
            }
        } catch (...) {}
    } else if (ok && write) {
        try {
            const auto destPath = NativePath(target);
            if (committedDoc) {
                FILETIME writeTime{};
                ULONGLONG fileSize = 0;
                if (ReadFileStamp(destPath, writeTime, fileSize)) {
                    std::lock_guard lock(pendingMutex);
                    slotCache[LowerPathKey(destPath)] = CachedSlot{writeTime, fileSize, *committedDoc};
                }
            }
            // Offload SQLite journal commit (PRAGMA synchronous=FULL) + bypass clear off the save thread.
            auto commit = std::move(*write);
            auto db = databasePath;
            auto clearGuid = std::move(clearAfterMove);
            AsyncSaveWorker::Shared().EnqueueCharacter([commit = std::move(commit), db = std::move(db),
                                                        clearGuid = std::move(clearGuid)] {
                try {
                    if (commit.bytes) commit.Confirm(db.c_str(), *commit.bytes);
                    if (!clearGuid.empty()) saves::native::ClearBypass(db, clearGuid);
                    LoadLog("Steam native commit verified: previous=" + std::to_string(commit.previous) +
                            " SaveCount=" + std::to_string(commit.generation));
                } catch (const std::exception& e) { LoadLog(e.what()); }
            });
        } catch (const std::exception& e) { LoadLog(e.what()); }
    }
    SetLastError(result);
    return ok;
}
BOOL WINAPI Move(const wchar_t* source, const wchar_t* target) {
    return FinalMove(source, target, [&]{ return moveFile(source, target); });
}
BOOL WINAPI MoveEx(const wchar_t* source, const wchar_t* target, DWORD flags) {
    if (flags & MOVEFILE_DELAY_UNTIL_REBOOT) return moveFileEx(source, target, flags);
    return FinalMove(source, target, [&]{ return moveFileEx(source, target, flags); });
}
BOOL WINAPI Replace(const wchar_t* target, const wchar_t* source, const wchar_t* backup,
                    DWORD flags, LPVOID exclude, LPVOID reserved) {
    return FinalMove(source, target, [&]{ return replaceFile(target, source, backup, flags, exclude, reserved); });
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

// Only called after a matched positive game acknowledgment and final file readback.
std::string RecordReceipt(const Document& written, const Document& previous) {
    if (written.guid != previous.guid) return "; save receipt not recorded: unexpected character";
    const auto status = saves::RecordEmbedded(databasePath.c_str(), written.guid,
                                              static_cast<int>(j4s::SaveRuntime::Steam), written.generation, written.section, /*verifiedNative=*/true);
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
        if (!saved.precommitted.empty()) {
            FILETIME wt{};
            ULONGLONG sz = 0;
            const bool sizeMatched = ReadFileStamp(saved.slot, wt, sz) && sz == saved.precommitted.size();
            if (!sizeMatched) {
                const auto file = OpenSlot(saved.slot);
                Require(ReadSlot(file) == saved.precommitted, "Steam final save differs from the staged draft");
            }
            const auto db = databasePath;
            const auto portable = ReadPortableSettings();
            AsyncSaveWorker::Shared().EnqueueCharacter([db, saved = std::move(saved), portable] {
                try {
                    if (!saved.bypassGuid.empty()) try { saves::native::ClearBypass(db, saved.bypassGuid); } catch (...) {}
                    const auto& current = saved.precommittedDoc.guid.empty() ? Inspect(saved.precommitted) : saved.precommittedDoc;
                    const auto receipt = RecordReceipt(current, saved.previous);
                    if (!receipt.empty()) LoadLog("Steam save receipt warning" + receipt);
                    ExportPortable(db, saved.precommitted, current, portable);
                } catch (const std::exception& e) {
                    LoadLog(std::string("Steam post-save work skipped: ") + e.what());
                }
            });
            lua.set_string("published before final move");
            return 1;
        }
        const auto file = OpenSlot(saved.slot);
        auto bytes = ReadSlot(file);
        const auto current = Inspect(bytes);
        // Fallback path when BeforeFinalMove did not intercept the temp-file swap: still restore any pending Save Bypass progress and retain monotonic unlocks before Merge.
        AsyncSaveWorker::Shared().FlushCharacter();
        auto applied = saves::native::ApplyPendingBypassRestore(databasePath, current.guid, bytes, LoadLog, "fallback");
        std::string source = applied.document.empty() ? bytes : std::move(applied.document);
        if (auto retained = saves::native::ApplyProgressRetentionForSave(databasePath, databasePath, current.guid, source, LoadLog, "Steam fallback");
            !retained.empty()) {
            source = std::move(retained);
        }
        const auto fallbackBypassGuid = std::move(applied.bypassGuidToClear);
        const auto mergeCurrent = source == bytes ? current : Inspect(source);
        const auto stage = Merge(source, mergeCurrent, saved.previous);
        const auto& draft = *stage.bytes;

        if (draft != bytes) {
            PreserveNative(bytes, current);
            Require(ReadSlot(OpenSlot(saved.slot)) == bytes, "native slot changed during publication");
            Publish(saved.slot, draft, PublishMode::Replace);
            Require(ReadSlot(OpenSlot(saved.slot)) == draft, "published save readback differs");
        }
        stage.Confirm(databasePath.c_str(), ReadSlot(OpenSlot(saved.slot)));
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
            AsyncSaveWorker::Shared().FlushCharacter();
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
    AsyncSaveWorker::Shared().FlushAndStop();
    if (primaryLoadFunction) {
        try { UObjectGlobals::UnregisterHook(primaryLoadFunction,primaryLoadHook); } catch (...) {}
        primaryLoadFunction=nullptr;
    }
}
