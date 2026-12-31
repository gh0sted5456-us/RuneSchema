#include "GamePassCarry.h"
#include "AsyncSaveWork.h"
#include "BypassRestore.h"
#include "ProgressRetention.h"
#include "NativeLoadHook.h"
#include "NativeCommit.h"
#include "NativeSaveJson.h"
#include "PortableExport.h"
#include "XboxBlobDispatch.h"
#include "GamePassTransfer.h"
#include "ControllerIdentity.h"
#include "SaveReceipt.h"
#include "SaveRuntime.h"
#include "Store.h"
#include "RSSavesWorldStore.h"
#include "GamePassXavCodec.h"
#include "LaneStatus.h"
#include <unordered_set>
#include <Unreal/UFunctionStructs.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/CoreUObject/UObject/Class.hpp>
#include <Unreal/CoreUObject/UObject/FStrProperty.hpp>
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <Unreal/UObject.hpp>
#include <algorithm>
#include <array>
#include <vector>
#include <atomic>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <unordered_map>

namespace {
using namespace RC::Unreal;
using namespace saves::native;
namespace fs = std::filesystem;

constexpr DWORD gameTimestamp = 0x315b2d33;
constexpr DWORD gameImageSize = 0x0dbc7000;
j4s::xbox::SubmitBlobWrite originalWrite = nullptr;
j4s::xbox::CloseUpdate originalClose = nullptr;
std::atomic<bool> active{false}, loadActive{false}, receiptsActive{false};
std::mutex bufferMutex, journalMutex, armMutex;
fs::path laneFolder, traceRequest;
bool ArmSaveHooks(bool retry);
std::unordered_map<void*, std::shared_ptr<const std::string>> updates;
std::string allowedGuid, journal, modDatabase;
fs::path configuration, logPath, evidenceDirectory;
UFunction* loadFunction = nullptr;

std::pair<int, int> loadHook{InvalidCallbackId, InvalidCallbackId};
// Saves J4SSaves staged into Xbox updates, waiting for the game's disk result (SaveReceipt.h).
std::mutex receiptMutex;
j4s::receipt::GamePassTracker receipts;
// Opt-in (gamepass-commit-trace.txt beside gamepass-preview.txt): observe-only hooks on the Xbox commit
// calls, and one ordered trace line per save event. Without them, Game Pass records no receipts.
j4s::xbox::CommitHooks originalCommits;
std::atomic<bool> commitTrace{false};
std::atomic<uint64_t> traceSequence{0};
std::unordered_map<void*, void*> pendingCommits; // async block -> update, under receiptMutex
std::unordered_map<void*, std::string> pendingBypassClears; // update -> char_guid to ClearBypass on confirmed commit, under receiptMutex

void Log(std::string_view message) noexcept;
// Xbox retains the buffer through Close and may complete asynchronously.
// The commit result, not Submit or Close, establishes which write succeeded.
std::unordered_map<void*, NativeCommit> pendingNative; // journalMutex

void FinishNative(void* update, bool succeeded) noexcept {
    try {
        std::optional<NativeCommit> write;
        {
            std::lock_guard lock(journalMutex);
            auto item = pendingNative.extract(update);
            if (!item) return;
            if (!succeeded) { Log("Xbox write failed, previous RSSaves copy retained"); return; }
            write = std::move(item.mapped());
        }
        const auto journalPath = journal;
        AsyncSaveWorker::Shared().EnqueueCharacter([write = std::move(*write), journalPath] {
            try {
                std::lock_guard lock(journalMutex);
                write.Confirm(journalPath.c_str(), *write.bytes);
                Log(std::format("Xbox native commit verified: previous={} SaveCount={}", write.previous, write.generation));
            } catch (const std::exception& e) { Log(e.what()); }
        });
    } catch (const std::exception& e) { Log(e.what()); }
}

void ResolvePendingBypassClear(void* update, bool succeeded) noexcept {
    FinishNative(update, succeeded);
    std::string guid;
    try {
        std::lock_guard lock(receiptMutex);
        const auto it = pendingBypassClears.find(update);
        if (it == pendingBypassClears.end()) return;
        guid = std::move(it->second);
        pendingBypassClears.erase(it);
    } catch (...) { return; }
    if (succeeded && !guid.empty()) {
        const auto db = modDatabase;
        AsyncSaveWorker::Shared().EnqueueCharacter([db, guid = std::move(guid)] {
            try { ClearBypass(db, guid); } catch (...) {}
        });
    }
}


std::mutex logMutex;
constexpr std::uintmax_t MaxPreviewLogBytes = 1024 * 1024;

void Log(std::string_view message) noexcept {
    try {
        if (logPath.empty()) return;
        std::lock_guard lock(logMutex);
        std::error_code ec;
        const auto size = fs::file_size(logPath, ec);
        if (!ec && size >= MaxPreviewLogBytes) {
            auto prevPath = logPath;
            prevPath.replace_extension(L".prev.log");
            MoveFileExW(logPath.c_str(), prevPath.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
        std::ofstream(logPath, std::ios::app) << message << '\n';
    } catch (...) {}
}

void Evidence(std::string_view name, std::string_view bytes) {
    if (evidenceDirectory.empty()) return;
    std::ofstream file(evidenceDirectory / fs::u8path(name), std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.flush();
    Require(static_cast<bool>(file), "cannot record Game Pass test evidence");
}

// "commit-trace <seq> <qpc> tid=<thread> <event> update=<ptr> async=<ptr> hr=<hex> <detail>"
void Trace(std::string_view event, const void* update, const void* async, HRESULT result, std::string_view detail = {}) noexcept {
    if (!commitTrace) return;
    try {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        Log(std::format("commit-trace {} {} tid={} {} update={} async={} hr=0x{:08x} {}", ++traceSequence, now.QuadPart,
                        GetCurrentThreadId(), event, update, async, static_cast<uint32_t>(result), detail));
    } catch (...) {}
}

bool Configured() {
    return configuration.empty() || GetFileAttributesW(configuration.c_str()) != INVALID_FILE_ATTRIBUTES;
}
// Save protection (the XGameSave write and commit hooks) is armed.
bool Enabled() { return active && Configured(); }
// Character loading (the OnLoadingComplete hook) is armed. It needs nothing from the Xbox save API, so it stays on
// when the save hooks cannot be installed, exactly like the Steam lane keeps loading when its file hooks fail.
bool LoadEnabled() { return loadActive && Configured(); }

bool Selected(std::string_view guid) {
    return allowedGuid.empty() || guid == allowedGuid;
}

std::mutex transferMutex;
std::unique_ptr<GamePassTransfer> transfer;
std::atomic<bool> inspectImportLoads{false}, importPending{false};
std::unordered_map<std::wstring, std::string> loadedCharacters;
using Roster = std::vector<std::pair<std::wstring, std::string>>;
Roster lastRoster;
unsigned rosterSamples = 0;
fs::path importRequest;

void ValidateTransferText(std::string_view source) {
    Require(source.find('\0') == source.npos &&
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, source.data(), static_cast<int>(source.size()),
                                nullptr, 0) > 0, "portable character is not valid UTF-8");
}

std::string Receipt(const Document& character) {
    auto generation = std::to_string(character.generation);
    return allowedGuid.empty() ? character.guid + "-" + generation : generation;
}

std::string WorldSlotFromBlobName(const char* name) {
    if (!name || !*name) return "World";
    std::string_view raw(name);
    const auto slash = raw.find_last_of("/\\");
    if (slash != std::string_view::npos) raw.remove_prefix(slash + 1);
    auto stripCI = [&](std::string_view suffix) {
        if (raw.size() <= suffix.size()) return false;
        const auto tail = raw.substr(raw.size() - suffix.size());
        for (std::size_t i = 0; i < suffix.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(tail[i])) != std::tolower(static_cast<unsigned char>(suffix[i])))
                return false;
        }
        raw.remove_suffix(suffix.size());
        return true;
    };
    stripCI(".bak") || stripCI("Qbak");
    stripCI(".sav") || stripCI(".xav") || stripCI("Qxav") || stripCI("Qsav");
    return PS::RSSavesWorldStore::SanitizeSlot(raw);
}

HRESULT WINAPI Submit(void* api, void* update, const char* name, const uint8_t* data, size_t count) {
    std::shared_ptr<const std::string> owned;
    int64_t generation = -1;
    bool transferWrite = false;
    std::string stagedGuid, stagedEnvelope;
    // Every character save is reported to the receipt tracker, so an untracked save's disk result
    // can never confirm a J4SSaves save. An unknown GUID stops receipts until restart.
    bool characterSave = false;
    bool primaryOwned = false, primaryFailed = false;
    std::string characterGuid, bypassRestored;
    std::optional<NativeCommit> nativeWrite;
    try {
        if (data && count >= 512 && data[0] == '{') {
            const std::string_view input(reinterpret_cast<const char*>(data), count);
            characterSave = input.find("\"char_guid\"") != input.npos && input.find("\"GameProgress\"") != input.npos;
        } else if (data && count >= 8 && count <= PS::RSSavesWorldStore::MaximumWorldBytes
            && (std::memcmp(data, "SAVE", 4) == 0 || PS::GamePassXavCodec::IsXavWorldBlob(data, count)) && Enabled()) {
            // Offload .xav decompression + SHA-256 + rolling world backups off the game/save thread.
            try {
                const auto slot = WorldSlotFromBlobName(name);
                const bool isSpud = std::memcmp(data, "SAVE", 4) == 0;
                std::string rawBlob(reinterpret_cast<const char*>(data), count);
                AsyncSaveWorker::Shared().EnqueueWorld(slot, [slot, rawBlob = std::move(rawBlob), isSpud] {
                    try {
                        const auto worldsRoot = PS::RSSavesWorldStore::DefaultRoot();
                        if (worldsRoot.empty()) return;
                        std::string decompressed;
                        std::string_view spudView;
                        if (isSpud) {
                            spudView = rawBlob;
                        } else {
                            decompressed = PS::GamePassXavCodec::DecompressXavToSpud(
                                reinterpret_cast<const std::uint8_t*>(rawBlob.data()), rawBlob.size());
                            spudView = decompressed;
                        }
                        const auto result = PS::RSSavesWorldStore::MirrorWorld(worldsRoot, slot, spudView, "Save");
                        if (result.Mirrored || result.BackupCreated)
                            Log(std::format("Mirrored Game Pass world '{}' ({} bytes -> {} SPUD bytes, backup={})",
                                slot, rawBlob.size(), spudView.size(), result.BackupCreated ? "created" : "deduplicated"));
                    } catch (const std::exception& e) {
                        Log(std::string("Game Pass world mirror skipped: ") + e.what());
                    } catch (...) {}
                });
            } catch (const std::exception& e) {
                Log(std::string("Game Pass world mirror enqueue skipped: ") + e.what());
            }
        }
        if (characterSave && update && count <= maxDocument && Enabled()) {
            AsyncSaveWorker::Shared().FlushCharacter();
            const std::string_view input(reinterpret_cast<const char*>(data), count);
            {
                // A save can finish after a character switch. The GUID in this
                // transaction owns the section even if another slot has loaded.
                const auto character = Inspect(input);
                characterGuid = character.guid;
                primaryOwned = Selected(character.guid);
                if (inspectImportLoads) {
                    std::lock_guard transferLock(transferMutex);
                    const auto replacement = transfer ? transfer->Match(input, character) : nullptr;
                    if (replacement) {
                        std::lock_guard bufferLock(bufferMutex);
                        const auto held = updates.find(update);
                        if (held != updates.end() && held->second == replacement) owned = replacement;
                        else if (held == updates.end() && updates.size() < 16) {
                            updates.emplace(update, replacement);
                            owned = replacement;
                        }
                        transferWrite = static_cast<bool>(owned);
                    }
                }
                if (!owned && primaryOwned) {
                    // After Save Bypass entered this character, bring back its unaffected progress first, then
                    // monotonically retain unlocked progress and annotate held items from RSSaves's authoritative copy.
                    auto applied = ApplyPendingBypassRestore(modDatabase, character.guid, input,
                        [](const std::string& msg) { Log(msg); });
                    std::string restored = std::move(applied.document);
                    bypassRestored = std::move(applied.bypassGuidToClear);
                    {
                        const std::string_view retainInput = restored.empty() ? input : std::string_view(restored);
                        std::string retained;
                        {
                            std::lock_guard lock(journalMutex);
                            retained = ApplyProgressRetentionForSave(journal, modDatabase, character.guid, retainInput,
                                [](const std::string& msg) { Log(msg); }, "Game Pass");
                        }
                        if (!retained.empty()) restored = std::move(retained);
                    }
                    const std::string_view source = restored.empty() ? input : std::string_view(restored);
                    {
                        std::lock_guard lock(journalMutex);
                        const bool companion = ReadPortableSettings().companionSections;
                        nativeWrite = StageGamePassSection(journal.c_str(), source, modDatabase.c_str(), companion);
                    }
                    {
                        generation = character.generation;
                        const auto& draft = *nativeWrite->bytes;
                        // Receipt bookkeeping never changes what is saved: on failure, no receipt.
                        try {
                            stagedEnvelope = Inspect(draft).section;
                            stagedGuid = character.guid;
                        } catch (...) {
                            stagedGuid.clear();
                        }
                        const auto receipt = Receipt(character);
                        Evidence("native-" + receipt + ".json", input);
                        Evidence("candidate-" + receipt + ".json", draft);
                        auto bytes = nativeWrite->bytes;
                        std::lock_guard lock(bufferMutex);
                        if (updates.size() < 16 && updates.try_emplace(update, bytes).second)
                            owned = std::move(bytes);
                        if (owned && receiptsActive.load()) {
                            std::lock_guard journalLock(journalMutex);
                            if (pendingNative.size() < 32 || pendingNative.contains(update))
                                pendingNative.insert_or_assign(update, std::move(*nativeWrite));
                            else Log("Xbox commit tracking busy, native save continues pending readback");
                        }
                        if (!owned) { primaryFailed=true;Log("Native character save held: pending primary writes are busy"); }
                    }
                }
            }
        }
    } catch (const std::exception& e) {
        primaryFailed=primaryOwned;
        Log(e.what());
    }
    const auto observe = [&](bool staged, HRESULT result) noexcept {
        if (!characterSave) return;
        try {
            std::lock_guard lock(receiptMutex);
            if (characterGuid.empty()) receipts.Unknown(update);
            else if (!staged) receipts.Observed(update, characterGuid);
            else if (SUCCEEDED(result) && !stagedGuid.empty())
                receipts.Submitted(update, std::move(stagedGuid), generation, std::move(stagedEnvelope));
            else receipts.Observed(update, characterGuid);
        } catch (...) {
            try { std::lock_guard lock(receiptMutex); receipts.Unknown(update); } catch (...) {}
        }
    };
    if (primaryFailed) {
        const auto failure=HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
        observe(false,failure);
        Log("Native character save held; the previous Xbox slot and primary copy were not replaced");
        return failure;
    }
    const auto recordBypassClear = [&](HRESULT writeResult) noexcept {
        if (bypassRestored.empty() || FAILED(writeResult)) return;
        if (receiptsActive.load()) {
            try {
                std::lock_guard lock(receiptMutex);
                if (pendingBypassClears.size() < 64) pendingBypassClears[update] = bypassRestored;
            } catch (...) {}
        } else {
            try { ClearBypass(modDatabase, bypassRestored); } catch (...) {}
        }
    };
    if (!owned) {
        const auto result = originalWrite(api, update, name, data, count);
        recordBypassClear(result);
        observe(false, result);
        if (characterSave) Trace("write-passthrough", update, nullptr, result, characterGuid.empty() ? "guid=?" : "guid=" + characterGuid);
        return result;
    }
    const auto result = originalWrite(api, update, name,
        reinterpret_cast<const uint8_t*>(owned->data()), owned->size());
    if (FAILED(result) && nativeWrite) FinishNative(update, false);
    const bool stagedReceipt = !transferWrite && SUCCEEDED(result) && !stagedGuid.empty();
    // Defer clearing the bypass record until XGameSaveSubmitUpdate commits (or immediately if commit observers are unavailable).
    recordBypassClear(result);
    observe(!transferWrite, result);
    if (characterSave)
        Trace(stagedReceipt ? "write-staged" : "write-observed", update, nullptr, result,
              characterGuid.empty() ? std::string("guid=?") : std::format("guid={} generation={}", characterGuid, generation));
    try {
        if (transferWrite) {
            if (SUCCEEDED(result)) {
                std::lock_guard lock(transferMutex);
                transfer->Submitted();
                Evidence("portable-transfer-submitted.json", *owned);
                Log("Xbox accepted a staged portable transfer write. Waiting for native readback.");
            } else {
                Log(std::format("Xbox declined the portable transfer write, HRESULT 0x{:08x}",
                                static_cast<uint32_t>(result)));
            }
            return result;
        }
        Log(std::format("Xbox staged Game Pass carry-forward generation {}: {} -> {} bytes, HRESULT 0x{:08x}",
                        generation, count, owned->size(), static_cast<uint32_t>(result)));
    } catch (...) {}
    return result;
}

void WINAPI Close(void* api, void* update) {
    // Xbox may consume the bytes until it closes this update.
    decltype(updates)::node_type owned;
    {
        std::lock_guard lock(bufferMutex);
        owned = updates.extract(update);
    }
    originalClose(api, update);
    try {
        std::lock_guard lock(receiptMutex);
        receipts.Closed(update);
    } catch (...) {}
    Trace("close", update, nullptr, S_OK);
}

// Observe-only commit hooks: the original runs with the game's own arguments and its result is returned
// unchanged. No lock is held while Xbox runs; the async completion may arrive before the call returns.
HRESULT WINAPI Commit(void* api, void* update) {
    Trace("commit-begin", update, nullptr, S_OK);
    const auto result = originalCommits.commit(api, update);
    try { std::lock_guard lock(receiptMutex); receipts.Committed(update, SUCCEEDED(result)); } catch (...) {}
    ResolvePendingBypassClear(update, SUCCEEDED(result));
    Trace("commit-end", update, nullptr, result);
    return result;
}

HRESULT WINAPI CommitAsync(void* api, void* update, void* async) {
    try {
        std::lock_guard lock(receiptMutex);
        if (async && pendingCommits.size() < 64) pendingCommits[async] = update;
        else if (async) { receipts.Lost(); pendingCommits.clear(); }
    } catch (...) {}
    Trace("commit-async-begin", update, async, S_OK);
    const auto result = originalCommits.commitAsync(api, update, async);
    if (FAILED(result)) {
        try {
            std::lock_guard lock(receiptMutex);
            const auto found = pendingCommits.find(async);
            if (found != pendingCommits.end() && found->second == update) pendingCommits.erase(found);
            receipts.Committed(update, false);
        } catch (...) {}
        ResolvePendingBypassClear(update, false);
    }
    Trace("commit-async-return", update, async, result);
    return result;
}

HRESULT WINAPI CommitResult(void* api, void* async) {
    const auto result = originalCommits.commitResult(api, async);
    void* update = nullptr;
    if (result != E_PENDING) {
        try {
            std::lock_guard lock(receiptMutex);
            const auto found = pendingCommits.find(async);
            if (found != pendingCommits.end()) {
                update = found->second;
                pendingCommits.erase(found);
                receipts.Committed(update, SUCCEEDED(result));
            }
        } catch (...) {}
        if (update) ResolvePendingBypassClear(update, SUCCEEDED(result));
    }
    Trace("commit-result", update, async, result, update ? "" : "unmatched");
    return result;
}

struct StringArray {
    const wchar_t* text;
    int32_t count;
    int32_t capacity;
};
static_assert(sizeof(StringArray) == 16);

bool FieldFits(FProperty* field, int bytes) {
    if (!field || field->GetArrayDim() != 1) return false;
    const int offset = field->GetOffset_Internal(), size = field->GetElementSize();
    return offset >= 0 && size > 0 && offset <= bytes && size <= bytes - offset;
}

FStrProperty* SlotDisplay(FStructProperty* slot) {
    auto* type = slot ? slot->GetStruct().Get() : nullptr;
    if (!type || type->GetName() != L"PlayerCharacterInfo") return nullptr;
    auto* display = CastField<FStrProperty>(type->GetPropertyByNameInChain(L"DisplaySlotName"));
    return FieldFits(display, slot->GetElementSize()) && display->GetElementSize() == sizeof(StringArray)
        ? display : nullptr;
}

std::wstring ReadSlotDisplay(FStrProperty* display, void* slot) {
    if (!display || !slot) return {};
    StringArray array{};
    if (!j4s::xbox::Read(display->ContainerPtrToValuePtr<void>(slot), &array, sizeof(array)) ||
        array.count <= 1 || array.count > 512 || array.capacity < array.count) return {};
    std::wstring name(array.count, L'\0');
    if (!j4s::xbox::Read(array.text, name.data(), name.size() * sizeof(wchar_t)) ||
        name.find(L'\0') != name.size() - 1) return {};
    name.pop_back();
    return name;
}

std::string LoadDocument(UnrealScriptFunctionCallableContext& context, FStrProperty* property, bool inspectUntagged) {
    StringArray array{};
    const auto field = property->ContainerPtrToValuePtr<void>(context.TheStack.Locals());
    if (!j4s::xbox::Read(field, &array, sizeof(array)) || array.count <= 1 ||
        array.count > maxDocument || array.capacity < array.count) return {};
    std::wstring text(array.count, L'\0');
    if (!j4s::xbox::Read(array.text, text.data(), text.size() * sizeof(wchar_t)) || text.back() != 0) return {};

    if (text.find(L"\"J4SSaves\"") == text.npos &&
        (!inspectUntagged || text.find(L"\"char_guid\"") == text.npos ||
         (text.find(L"\"GameProgress\"") == text.npos && text.find(L"\"IsNewCharacter\"") == text.npos))) return {};
    const auto length = array.count - 1;
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0 || bytes > maxDocument) return {};
    std::string utf8(bytes, '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, utf8.data(),
                            bytes, nullptr, nullptr) != bytes) return {};
    return utf8;
}

bool RegisterLoad() {
    auto* function = UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr,
        L"/Script/Dominion.PersistentStoreLocalPlayer:OnLoadingComplete");
    if (!function || !function->HasAnyFunctionFlags(FUNC_Native)) return false;
    FStrProperty* text = nullptr;
    FBoolProperty* success = nullptr;
    FStructProperty* slot = nullptr;
    for (auto* field : TFieldRange<FProperty>(function, EFieldIterationFlags::IncludeDeprecated)) {
        if (!field->HasAnyPropertyFlags(CPF_Parm) || field->HasAnyPropertyFlags(CPF_ReturnParm)) continue;
        if (!FieldFits(field, function->GetParmsSize())) return false;
        if (auto* str = CastField<FStrProperty>(field)) {
            if (text || field->GetElementSize() != sizeof(StringArray)) return false;
            text = str;
        }
        if (auto* boolean = CastField<FBoolProperty>(field)) {
            if (success) return false;
            success = boolean;
        }
        if (field->GetName() == L"CharacterSaveSlot") slot = CastField<FStructProperty>(field);
    }
    if (!text || !success) return false;
    const auto ids = UObjectGlobals::RegisterHook(function, [text, success, slot, display = SlotDisplay(slot)](
        UnrealScriptFunctionCallableContext& context, void*) {
        try {
            const auto frame = context.TheStack.Locals();
            if (!LoadEnabled() || !frame) return;
            // The Xbox save object may not exist yet at start-up; try the save hooks again before each load.
            if (!active) ArmSaveHooks(/*retry=*/true);
            AsyncSaveWorker::Shared().FlushCharacter();
            const auto primary = j4s::ApplyPrimaryLoad(frame, text, success, journal, modDatabase,
                                                       ReadPortableSettings().companionSections, allowedGuid,
                                                       [](const std::string& message) { Log(message); });
            if (primary == j4s::PrimaryLoad::Recovered)
                Log("Complete RSSaves primary character supplied; native validation and world entry are still pending");
            if (!success->GetPropertyValueInContainer(frame)) return;
            const auto name = importPending && slot
                ? ReadSlotDisplay(display, slot->ContainerPtrToValuePtr<void>(frame)) : std::wstring{};
            const auto portable = evidenceDirectory.empty() ? ReadPortableSettings() : PortableSettings{};
            const bool checkingImport = inspectImportLoads;
            const auto input = LoadDocument(context, text, portable.enabled || checkingImport);
            if (input.empty()) return;
            const auto character = Inspect(input, /*allowNewCharacter=*/true);
            if (checkingImport) {
                std::lock_guard lock(transferMutex);
                if (importPending && !name.empty()) {
                    const auto [entry, inserted] = loadedCharacters.try_emplace(name, character.guid);
                    if (!inserted && entry->second != character.guid) entry->second.clear();
                }
                if (!character.rosterOnly && transfer && transfer->Observe(input, character)) {
                    Evidence("portable-transfer-confirmed.json", input);
                    Log("Confirmed the portable transfer by reading the exact committed Xbox character");
                }
            }
            if (character.rosterOnly || !Selected(character.guid)) return;
            try { ExportPortable(modDatabase, input, character, portable); }
            catch (const std::exception& e) { Log(e.what()); }
            if (character.section.empty()) return;
            {
                std::lock_guard lock(journalMutex);
                RememberGamePassSection(journal.c_str(), input, modDatabase.c_str());
            }
            Evidence("reloaded-" + Receipt(character) + ".json", input);
        } catch (const std::exception& e) {
            Log(e.what());
        }
    }, [](UnrealScriptFunctionCallableContext& context, void*) {
        j4s::RestorePrimaryLoad(context.TheStack.Locals());
    }, nullptr);
    if (ids.first == InvalidCallbackId) return false;
    loadFunction = function;
    loadHook = ids;
    return true;
}

bool KnownRosterImage() {
    const auto* base = reinterpret_cast<const std::byte*>(GetModuleHandleW(nullptr));
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 pe{};
    return j4s::xbox::Read(base, &dos, sizeof(dos)) && dos.e_magic == IMAGE_DOS_SIGNATURE &&
        dos.e_lfanew >= static_cast<int>(sizeof(dos)) && dos.e_lfanew <= 4096 &&
        j4s::xbox::Read(base + dos.e_lfanew, &pe, sizeof(pe)) && pe.Signature == IMAGE_NT_SIGNATURE &&
        pe.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        pe.FileHeader.TimeDateStamp == gameTimestamp && pe.OptionalHeader.SizeOfImage == gameImageSize;
}

// Installs the XGameSave write and commit hooks. Returns whether save protection is on. On failure character loading
// stays on and the next character load tries again; only the first failure is logged.
bool ArmSaveHooks(bool retry) {
    std::lock_guard lock(armMutex);
    if (active) return true;
    if (!j4s::xbox::Install(Submit, Close, originalWrite, originalClose)) {
        // The runtime is missing, its save object is unavailable, or a save slot no longer points to runtime
        // code (usually another hook). The build is logged for diagnosis only; RSSaves accepts any build.
        if (!retry)
            Log(std::format("Game Pass Xbox save API unavailable (Gaming Runtime build 0x{:08x}); save protection is off"
                            " and retried at each character load. Character loading stays on.", j4s::xbox::RuntimeTimestamp()));
        return false;
    }
    // Observe-only commit hooks are always on: without them no RSSaves write is ever confirmed on Game Pass.
    // gamepass-commit-trace.txt beside gamepass-preview.txt only adds the per-event trace lines.
    if (j4s::xbox::InstallCommitObservers({Commit, CommitAsync, CommitResult}, originalCommits)) {
        { std::lock_guard receiptLock(receiptMutex); receipts.ObserveCommits(); }
        receiptsActive = true;
        commitTrace = GetFileAttributesW(traceRequest.c_str()) != INVALID_FILE_ATTRIBUTES;
        if (commitTrace)
            Log(std::format("Game Pass commit trace on: SubmitUpdate 0x{:x}, SubmitUpdateAsync 0x{:x}, SubmitUpdateResult 0x{:x}",
                            originalCommits.rva[0], originalCommits.rva[1], originalCommits.rva[2]));
    } else Log("Game Pass commit hooks unavailable; saving continues and Game Pass records no receipts");
    if (!transfer) {
        importRequest = laneFolder / L"import-character.json";
        if (GetFileAttributesW(importRequest.c_str()) != INVALID_FILE_ATTRIBUTES) {
            inspectImportLoads = true;
            importPending = true;
        }
    }
    active = true;
    Log(std::format("Game Pass save lane active in process {}{}", GetCurrentProcessId(), retry ? " (save hooks armed at a later load)" : ""));
    return true;
}
}

void StopGamePassCloudPreview() {
    active = false;
    loadActive = false;
    AsyncSaveWorker::Shared().FlushAndStop();

    if (loadFunction) {
        try { UObjectGlobals::UnregisterHook(loadFunction, loadHook); } catch (...) {}
        loadFunction = nullptr;
    }
}

j4s::LaneStatus StartGamePassCloudPreview(const std::string& localDatabase) {
    j4s::LaneStatus status;
    try {
        if (loadActive || active) {
            status.characterLoad = loadActive;status.saveProtection = active;status.receipts = receiptsActive;
            return status;
        }
        if (localDatabase.empty()) { status.reason = "no RSSaves database"; return status; }
        HMODULE self = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                reinterpret_cast<LPCWSTR>(&StartGamePassCloudPreview), &self)) return status;
        wchar_t path[32768]{};
        const auto length = GetModuleFileNameW(self, path, _countof(path));
        if (!length || length >= _countof(path)) return status;
        const auto config = fs::path(path).parent_path().parent_path() / L"gamepass-preview.txt";
        std::string evidence;
        if (fs::exists(config)) {
            Require(fs::is_regular_file(config) && fs::file_size(config) <= 1024,
                    "invalid Game Pass preview configuration");
            std::ifstream settings(config, std::ios::binary);
            Require(static_cast<bool>(settings), "cannot open Game Pass preview configuration");
            std::string guid;
            std::getline(settings, guid);
            std::getline(settings, evidence);
            if (!guid.empty() && guid.back() == '\r') guid.pop_back();
            if (!evidence.empty() && evidence.back() == '\r') evidence.pop_back();
            if (!guid.empty()) allowedGuid = Identity(std::move(guid));
            configuration = config;
        }
        auto folder = fs::u8path(localDatabase).parent_path();
        if (!evidence.empty()) {
            evidenceDirectory = fs::u8path(evidence);
            Require(evidenceDirectory.is_absolute() && fs::is_directory(evidenceDirectory),
                    "Game Pass proof directory unavailable");
            folder = evidenceDirectory;
        }
        fs::create_directories(folder);
        const auto encoded = (folder / L"WinGdkNative.sqlite3").u8string();
        journal.assign(encoded.begin(), encoded.end());
        modDatabase = localDatabase;
        if (!evidenceDirectory.empty()) {
            const auto testDatabase = PS::RSSavesRoot::DatabaseFile(evidenceDirectory).u8string();
            modDatabase.assign(testDatabase.begin(), testDatabase.end());
        }
        logPath = folder / L"WinGdkPreview.log";
        laneFolder = folder;
        traceRequest = fs::path(path).parent_path().parent_path() / L"gamepass-commit-trace.txt";
        // Character loading and save protection are armed independently (see LaneStatus.h).
        if (RegisterLoad()) loadActive = true;
        else {
            Log("Game Pass load signature unavailable; character loading is off");
            status.reason = "the game's OnLoadingComplete function no longer has the expected parameters";
        }
        status.characterLoad = loadActive;
        status.saveProtection = ArmSaveHooks(/*retry=*/false);
        status.receipts = receiptsActive;
        if (!status.saveProtection) {
            const auto build = std::format("the Xbox save API could not be hooked (Gaming Runtime build 0x{:08x}); retried at each "
                                           "character load", j4s::xbox::RuntimeTimestamp());
            status.reason += (status.reason.empty() ? "" : "; ") + build;
        } else if (!status.receipts) status.reason += std::string(status.reason.empty() ? "" : "; ") + "the Xbox commit calls could not be observed";
    } catch (const std::exception& e) {
        StopGamePassCloudPreview();
        Log(e.what());
        status = {};
        status.reason = e.what();
    }
    return status;
}

bool GamePassImportPending() {
    return Enabled() && importPending;
}

std::string PrepareGamePassImport(std::string_view persistencePath) {
    if (!GamePassImportPending()) return {};
    Require(persistencePath.starts_with("/Engine/Transient.") && persistencePath.size() <= 512,
            "Xbox persistence subsystem unavailable");
    auto* persistence = UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr,
        RC::to_wstring(persistencePath));
    auto* type = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, L"/Script/Dominion.PersistenceSubsystem");
    auto* list = UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr,
        L"/Script/Dominion.PersistenceSubsystem:GetPlayerCharacterSaveSlots");
    auto* array = list ? CastField<FArrayProperty>(list->GetReturnProperty()) : nullptr;
    auto* slot = array ? CastField<FStructProperty>(array->GetInner()) : nullptr;
    auto* display = SlotDisplay(slot);
    Require(persistence && type && persistence->IsA(type) && list && list->HasAnyFunctionFlags(FUNC_Native) &&
            array && display && list->GetParmsSize() == sizeof(FScriptArray) && array->GetOffset_Internal() == 0 &&
            array->GetElementSize() == sizeof(FScriptArray) && array->GetArrayDim() == 1,
            "Xbox character roster signature unavailable");
    // The legacy layout supplies GUIDs for slots whose documents the game has never loaded here.
    // New builds use the GUIDs from confirmed document reads and wait for every roster entry.
    constexpr int legacySlotSize = 0x130;
    constexpr size_t legacyGuidOffset = 0x40;
    const bool legacyLayout = KnownRosterImage() && slot->GetElementSize() == legacySlotSize &&
                              slot->GetStruct().Get()->GetPropertiesSize() == legacySlotSize;

    alignas(FScriptArray) std::byte result[sizeof(FScriptArray)]{};
    array->InitializeValue_InContainer(result);
    const auto destroy = [array](void* frame) { array->DestroyValue_InContainer(frame); };
    const std::unique_ptr<void, decltype(destroy)> release(result, destroy);
    persistence->ProcessEvent(list, result);
    auto* values = array->ContainerPtrToValuePtr<FScriptArray>(result);
    const int count = values->Num();
    Require(count >= 0 && count <= 1000 && (!count || values->GetData()), "Invalid Xbox character roster");
    if (!count) return {};

    const auto row = [&](size_t index) {
        return static_cast<std::byte*>(values->GetData()) + index * slot->GetElementSize();
    };
    Roster roster;
    std::unordered_set<std::wstring> names;
    for (int i = 0; i < count; ++i) {
        auto name = ReadSlotDisplay(display, row(i));
        Require(!name.empty() && names.insert(name).second, "Xbox roster has an unreadable or duplicate slot label");
        std::string guid;
        if (legacyLayout) {
            std::array<uint32_t, 4> lanes{};
            Require(j4s::xbox::Read(row(i) + legacyGuidOffset, lanes.data(), sizeof(lanes)), "Xbox roster GUID is unreadable");
            if (std::ranges::any_of(lanes, [](uint32_t lane) { return lane != 0; }))
                guid = std::format("{:08x}{:08x}{:08x}{:08x}", lanes[0], lanes[1], lanes[2], lanes[3]);
        }
        roster.emplace_back(std::move(name), std::move(guid));
    }

    std::lock_guard lock(transferMutex);
    if (roster != lastRoster) {
        lastRoster = roster;
        rosterSamples = 0;
        return {};
    }
    if (rosterSamples < 2) {
        ++rosterSamples;
        return {};
    }

    size_t corroborated = 0, unresolved = 0;
    for (auto& [name, guid] : roster) {
        const auto found = loadedCharacters.find(name);
        if (found != loadedCharacters.end()) {
            Require(!found->second.empty() && (guid.empty() || guid == found->second),
                    "Xbox roster GUID disagrees with the saved character");
            if (!guid.empty() || !legacyLayout) ++corroborated;
            if (guid.empty()) guid = found->second;
        }
        if (guid.empty()) ++unresolved;
    }
    if (unresolved || corroborated < std::min<size_t>(2, roster.size())) {
        static size_t lastCount = maxDocument, lastUnresolved = maxDocument, lastCorroborated = maxDocument;
        if (lastCount != roster.size() || lastUnresolved != unresolved || lastCorroborated != corroborated) {
            lastCount = roster.size();
            lastUnresolved = unresolved;
            lastCorroborated = corroborated;
            Log(std::format("Xbox roster has {} slots, {} payload matches and {} unresolved GUIDs",
                            lastCount, lastCorroborated, lastUnresolved));
        }
        return {};
    }
    Log(std::format("Xbox roster verified {} slot GUIDs against {} saved payloads", roster.size(), corroborated));
    importPending = false;

    const auto source = ReadSlot(OpenSlot(importRequest));
    ValidateTransferText(source);
    const auto character = Inspect(source);
    Require(Selected(character.guid), "The import does not match the selected test character");
    const auto hasGuid = [&](const auto& slot) { return slot.second == character.guid; };
    const bool exists = std::ranges::any_of(roster, hasGuid) || std::ranges::any_of(loadedCharacters, hasGuid);
    Require(!exists, "This character already exists in the Xbox roster");

    GUID id{};
    wchar_t text[39]{};
    Require(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, text, 39), "Cannot create an import ticket");
    std::string ticketText;
    for (wchar_t c : std::wstring_view(text + 1, 36)) ticketText.push_back(static_cast<char>(c));
    const auto ticket = Identity(std::move(ticketText));
    const auto attempt = importRequest.parent_path() / fs::u8path("import-" + ticket);
    const auto claimed = attempt / L"source.json";
    const auto inbox = attempt / L"inbox";
    auto plan = std::make_unique<GamePassTransfer>(source, std::string{}, ticket);
    const auto draft = plan->MarkedRevival();
    Require(fs::create_directory(attempt) && fs::create_directory(inbox), "Cannot create a private import folder");
    Require(MoveFileExW(importRequest.c_str(), claimed.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE &&
            ReadSlot(OpenSlot(claimed)) == source, "The queued import changed before it was claimed");
    Publish(inbox / L"J4STransfer.json", draft, PublishMode::Create);
    transfer = std::move(plan);
    Log("Prepared a new Xbox slot from the one-time character import");
    const auto path = inbox.u8string();
    return {path.begin(), path.end()};
}

// The game's disk result for a local gameplay controller. Records a receipt only for the one closed
// Xbox update J4SSaves staged for that controller's character, and only on success.
std::string GamePassSaveResult(std::string_view controllerPath, bool success) {
    try {
        if (!Enabled() || modDatabase.empty()) return "Game Pass save lane inactive";
        const auto guid = j4s::ControllerGuid(std::string(controllerPath));
        std::optional<j4s::receipt::Staged> staged;
        bool uncertain = false, observing = false;
        {
            std::lock_guard lock(receiptMutex);
            staged = receipts.Result(guid, success);
            uncertain = receipts.Uncertain();
            observing = receipts.ObservingCommits();
        }
        Trace("disk-result", nullptr, nullptr, success ? S_OK : E_FAIL,
              std::format("guid={} receipt={} uncertain={}", guid, staged ? staged->generation : -1, uncertain));
        if (!staged) {
            if (!observing) return "no receipt: Xbox commits are not observed";
            if (success) Log("Game Pass save result could not be matched to one committed RSSaves write of its character; this save is unconfirmed, the next one confirms again");
            return "no receipt";
        }
        Require(staged->guid == guid, "Game Pass save result names a different character");
        const auto db = modDatabase;
        const auto generation = staged->generation;
        auto envelope = std::move(staged->envelope);
        AsyncSaveWorker::Shared().EnqueueCharacter([db, guid, generation, envelope = std::move(envelope)] {
            try {
                const auto status = saves::RecordEmbedded(db.c_str(), guid, static_cast<int>(j4s::SaveRuntime::GamePass),
                                                          generation, envelope, /*verifiedNative=*/true);
                Log(std::format("Game Pass save receipt for generation {}: {}", generation, saves::Name(status)));
            } catch (const std::exception& e) {
                Log(std::string("Game Pass async save receipt failed: ") + e.what());
            }
        });
        return "receipt recorded";
    } catch (const std::exception& e) {
        Log(std::string("Game Pass save result left unconfirmed: ") + e.what());
        return std::string("no receipt: ") + e.what();
    }
}

std::string GamePassPreviewDatabase(std::string_view guid) {
    if (!Enabled() || evidenceDirectory.empty()) return {};
    try {
        if (Selected(Identity(std::string(guid)))) return modDatabase;
    } catch (const std::exception&) {}
    return {};
}

bool GamePassSaveProtectionActive() {
    return Enabled();
}

std::string GamePassActiveDatabase() {
    return modDatabase;
}
