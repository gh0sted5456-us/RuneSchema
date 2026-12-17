#include "Runtime/RuneSchemaPluginApi.h"
#include <nlohmann/json.hpp>
#include <cctype>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <mutex>
#include <vector>
#include <LuaMadeSimple/LuaMadeSimple.hpp>
#include <Windows.h>
#include <psapi.h>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <limits>
#include "Store.h"
#include "J4SSaves.h"
#include "RSSaves.h"
#include "RuneSchemaSettings.h"
#include "SkillRetention.h"
#include "LoadoutRetry.h"
#include "BypassRestore.h"
#include "RSSavesRoot.h"
#include "RSSavesWorldStore.h"

// The save code reads its options from RuneSchema settings.ini [rssaves] (PortableExport.h).
saves::native::PortableSettings saves::native::ReadPortableSettings() noexcept {
    return saves::runeschema::ToPortable(saves::runeschema::Current());
}
#include "SaveRuntime.h"
#include "NativeLoad.h"

#include "LaneStatus.h"

#ifdef J4S_STEAM_CLOUD_PREVIEW
void RegisterSteamCloudPreview(const RC::LuaMadeSimple::Lua&, std::string);
j4s::LaneStatus StartSteamNativeLoad(std::string);
void StopSteamNativeLoad();
#endif

#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
j4s::LaneStatus StartGamePassCloudPreview(const std::string&);
void StopGamePassCloudPreview();
std::string GamePassPreviewDatabase(std::string_view);
bool GamePassSaveProtectionActive();
std::string GamePassActiveDatabase();
bool GamePassImportPending();
std::string PrepareGamePassImport(std::string_view persistencePath);
std::string GamePassSaveResult(std::string_view controllerPath, bool success);
#endif

namespace {
using Lua = RC::LuaMadeSimple::Lua;
using saves::Status;
std::atomic<bool> enabled = false;

j4s::SaveRuntime SaveLane() {
    static const auto lane = [] {
        wchar_t path[32768]{};
        const auto length = GetModuleFileNameW(nullptr, path, _countof(path));
        if (!length || length >= _countof(path)) return j4s::SaveRuntime::Other;
        const auto* slash = wcsrchr(path, L'\\');
        return j4s::DetectSaveRuntime(slash ? slash + 1 : path);
    }();
    return lane;
}

int LuaRuntimeLane(const Lua& lua) {
    switch (SaveLane()) {
        case j4s::SaveRuntime::Steam: lua.set_string("steam"); break;
        case j4s::SaveRuntime::GamePass: lua.set_string("gamepass"); break;
        case j4s::SaveRuntime::Other: lua.set_string("unsupported"); break;
    }
    return 1;
}

std::string DatabasePath(bool write) {
    // Resolve canonical %LOCALAPPDATA%\RSDragonwilds\RuneSchema\RSSaves (migrating legacy J4SSaves + junction).
    const auto folder = PS::RSSavesRoot::Root(write);
    if (folder.empty()) return {};
    const auto path = PS::RSSavesRoot::DatabaseFile(folder).u8string();
    return {path.begin(), path.end()};
}

std::string ActiveLaneDatabasePath(bool write) {
#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::GamePass) {
        auto activeDb = GamePassActiveDatabase();
        if (!activeDb.empty()) return activeDb;
    }
#endif
    return DatabasePath(write);
}

std::atomic<bool> saveProtectionActive = false;

bool SaveProtectionReady() {
    if (saveProtectionActive.load()) return true;
#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::GamePass && GamePassSaveProtectionActive()) {
        saveProtectionActive.store(true);
        return true;
    }
#endif
    return false;
}

std::string ModDatabasePath(std::string_view character, bool write) {
#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::GamePass) {
        auto preview = GamePassPreviewDatabase(character);
        if (!preview.empty()) return preview;
    }
#endif
    return DatabasePath(write);
}

Status Read(std::string_view character, std::string_view owner, saves::Section& section) {
    if (!enabled) return Status::Unavailable;
    const auto path = ModDatabasePath(character, false);
    if (path.empty()) return Status::StorageError;
    return saves::Read(path.c_str(), character, owner, section);
}

Status Write(std::string_view character, std::string_view owner, std::int64_t expected,
             int schema, std::string_view payload, std::int64_t& revision) {
    if (!enabled) return Status::Unavailable;
    const auto path = ModDatabasePath(character, true);
    if (path.empty()) return Status::StorageError;
    return saves::Write(path.c_str(), character, owner, expected, schema, payload, revision);
}

Status Delete(std::string_view character, std::string_view owner, std::int64_t expected) {
    if (!enabled) return Status::Unavailable;
    const auto path = ModDatabasePath(character, false);
    if (path.empty()) return Status::StorageError;
    return saves::Delete(path.c_str(), character, owner, expected);
}

Status List(std::string_view character, std::vector<saves::Listing>& rows) {
    if (!enabled) return Status::Unavailable;
    const auto path = ModDatabasePath(character, false);
    if (path.empty()) return Status::StorageError;
    return saves::List(path.c_str(), character, rows);
}

// The section revision embedded in the latest game-acknowledged native save of this character on
// the running lane (Store.h, ReadEmbedded). Unsupported executables have no lane and no receipts.
Status EmbeddedRevision(std::string_view character, std::string_view owner, std::int64_t& revision,
                        std::int64_t& generation) {
    revision = 0;
    generation = 0;
    if (!enabled) return Status::Unavailable;
    const auto lane = SaveLane();
    if (lane == j4s::SaveRuntime::Other) return Status::Unavailable;
    const auto path = ModDatabasePath(character, false);
    if (path.empty()) return Status::StorageError;
    return saves::ReadEmbedded(path.c_str(), character, static_cast<int>(lane), owner, revision, generation);
}

// One JSON array: [{"owner":"a.b","revision":1,"schema":1,"size":12},...]. Owner IDs are
// validated by the store, so they need no escaping.
std::string ListText(const std::vector<saves::Listing>& rows) {
    std::string text = "[";
    for (const auto& row : rows) {
        if (text.size() > 1) text += ',';
        text += "{\"owner\":\"" + row.owner + "\",\"revision\":" + std::to_string(row.revision) +
                ",\"schema\":" + std::to_string(row.schema) + ",\"size\":" + std::to_string(row.size) + '}';
    }
    return text + ']';
}

int LuaRead(const Lua& lua) {
    auto status = Status::Invalid;
    saves::Section section;
    try {
        if (lua.get_stack_size() == 4 && lua.is_string(1) && lua.is_string(2) &&
            lua.is_integer(3) && lua.is_integer(4)) {
            const auto character = std::string(lua.get_string());
            const auto owner = std::string(lua.get_string());
            const auto characterSize = lua.get_integer();
            const auto ownerSize = lua.get_integer();
            if (characterSize == std::ssize(character) && ownerSize == std::ssize(owner))
                status = Read(character, owner, section);
        }
    } catch (...) {
        status = Status::StorageError;
    }
    lua.set_string(saves::Name(status));
    lua.set_integer(section.revision);
    lua.set_integer(section.schema);
    lua.set_string(section.payload);
    return 4;
}

int LuaWrite(const Lua& lua) {
    auto status = Status::Invalid;
    std::int64_t revision = 0;
    try {
        if (lua.get_stack_size() == 8 && lua.is_string(1) && lua.is_string(2) &&
            lua.is_integer(3) && lua.is_integer(4) && lua.is_string(5) &&
            lua.is_integer(6) && lua.is_integer(7) && lua.is_integer(8)) {
            const auto character = std::string(lua.get_string());
            const auto owner = std::string(lua.get_string());
            const auto expected = lua.get_integer();
            const auto schema = lua.get_integer();
            const auto payload = std::string(lua.get_string());
            const auto characterSize = lua.get_integer();
            const auto ownerSize = lua.get_integer();
            const auto payloadSize = lua.get_integer();
            if (characterSize == std::ssize(character) && ownerSize == std::ssize(owner) &&
                payloadSize == std::ssize(payload) && schema > 0 && schema <= std::numeric_limits<int>::max())
                status = Write(character, owner, expected, static_cast<int>(schema), payload, revision);
        }
    } catch (...) {
        status = Status::StorageError;
    }
    lua.set_string(saves::Name(status));
    lua.set_integer(revision);
    return 2;
}

int LuaDelete(const Lua& lua) {
    auto status = Status::Invalid;
    try {
        if (lua.get_stack_size() == 5 && lua.is_string(1) && lua.is_string(2) && lua.is_integer(3) &&
            lua.is_integer(4) && lua.is_integer(5)) {
            const auto character = std::string(lua.get_string());
            const auto owner = std::string(lua.get_string());
            const auto expected = lua.get_integer();
            const auto characterSize = lua.get_integer();
            const auto ownerSize = lua.get_integer();
            if (characterSize == std::ssize(character) && ownerSize == std::ssize(owner))
                status = Delete(character, owner, expected);
        }
    } catch (...) {
        status = Status::StorageError;
    }
    lua.set_string(saves::Name(status));
    return 1;
}

int LuaList(const Lua& lua) {
    auto status = Status::Invalid;
    std::vector<saves::Listing> rows;
    try {
        if (lua.get_stack_size() == 2 && lua.is_string(1) && lua.is_integer(2)) {
            const auto character = std::string(lua.get_string());
            if (lua.get_integer() == std::ssize(character)) status = List(character, rows);
        }
    } catch (...) {
        status = Status::StorageError;
    }
    lua.set_string(saves::Name(status));
    lua.set_string(status == Status::Ok ? ListText(rows) : std::string("[]"));
    return 2;
}

int LuaEmbeddedRevision(const Lua& lua) {
    auto status = Status::Invalid;
    std::int64_t revision = 0, generation = 0;
    try {
        if (lua.get_stack_size() == 4 && lua.is_string(1) && lua.is_string(2) &&
            lua.is_integer(3) && lua.is_integer(4)) {
            const auto character = std::string(lua.get_string());
            const auto owner = std::string(lua.get_string());
            const auto characterSize = lua.get_integer();
            const auto ownerSize = lua.get_integer();
            if (characterSize == std::ssize(character) && ownerSize == std::ssize(owner))
                status = EmbeddedRevision(character, owner, revision, generation);
        }
    } catch (...) {
        status = Status::StorageError;
    }
    lua.set_string(saves::Name(status));
    lua.set_integer(revision);
    lua.set_integer(generation);
    return 3;
}

#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
int LuaGamePassSaveResult(const Lua& lua) {
    try {
        if (lua.get_stack_size() == 2 && lua.is_string(1) && lua.is_integer(2)) {
            const auto path = std::string(lua.get_string());
            const auto result = lua.get_integer();
            lua.set_string(GamePassSaveResult(path, result == 1));
            return 1;
        }
        lua.set_string("no receipt: invalid save result");
    } catch (const std::exception& e) {
        lua.set_string(std::string("no receipt: ") + e.what());
    }
    return 1;
}

int LuaGamePassImportPending(const Lua& lua) {
    lua.set_bool(GamePassImportPending());
    return 1;
}

int LuaPrepareGamePassImport(const Lua& lua) {
    try {
        if (lua.get_stack_size() == 1 && lua.is_string(1)) {
            const auto folder = PrepareGamePassImport(lua.get_string());
            if (!folder.empty()) {
                lua.set_string("ready");
                lua.set_string(folder);
                return 2;
            }
        }
        lua.set_string("waiting");
        return 1;
    } catch (const std::exception& e) {
        lua.set_string("blocked");
        lua.set_string(e.what());
        return 2;
    }
}
#endif

// RuneSchema plugin host entry points. They replace the UE4SS CppUserModBase lifecycle that the
// standalone J4SSaves used: Initialize is start_mod, OnUnrealInit is on_unreal_init, OnLuaStart is
// on_lua_start and Shutdown is uninstall_mod.
const RuneSchemaHostApi* host = nullptr;
constexpr RuneSchemaPluginDescriptor descriptor{
    sizeof(RuneSchemaPluginDescriptor), RUNESCHEMA_PLUGIN_API_VERSION, "RSSaves", "RSSaves", "1.4.0"};
std::atomic<bool> ownScriptStarted = false;
std::once_flag decided;
std::atomic<bool> standingDown = false;
// The lane's character-load hook is armed (LaneStatus::characterLoad); see RSSavesCharacterLoadActiveV1.
std::atomic<bool> characterLoadActive = false;

void HostLog(std::uint32_t level, const std::string& message) {
    if (host && host->Log) host->Log(level, descriptor.Id, message.c_str());
}

std::string Utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

// A standalone J4SSaves hooks the same load and Xbox commit functions, so only one of the two may
// run. UE4SS starts every C++ mod before it fires on_unreal_init, so when RuneSchema forwards that
// phase, a standalone J4SSaves that is going to run is already loaded. It is the module, other than
// this one, that exports both J4SSavesReadV1 and UE4SS's start_mod.
std::filesystem::path FindStandaloneJ4SSaves() {
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&FindStandaloneJ4SSaves), &self)) return {};
    std::vector<HMODULE> modules(1024);
    DWORD needed = 0;
    for (;;) {
        const auto bytes = static_cast<DWORD>(modules.size() * sizeof(HMODULE));
        if (!K32EnumProcessModules(GetCurrentProcess(), modules.data(), bytes, &needed)) return {};
        if (needed <= bytes) break;
        modules.resize(needed / sizeof(HMODULE) + 64);
    }
    modules.resize(needed / sizeof(HMODULE));
    for (const auto module : modules) {
        if (module == self || !GetProcAddress(module, "J4SSavesReadV1") || !GetProcAddress(module, "start_mod")) continue;
        wchar_t path[32768]{};
        const auto length = GetModuleFileNameW(module, path, _countof(path));
        return length && length < _countof(path) ? std::filesystem::path(path) : std::filesystem::path(L"main.dll");
    }
    return {};
}

// RSSaves' options are RuneSchema settings ([rssaves] in settings.ini). Until that section
// exists, J4SSaves' settings.json is copied into it once; the original stays where it is.
void MigrateJ4SSavesSettings(const std::filesystem::path& j4ssavesRoot) {
    try {
        const auto source = j4ssavesRoot / L"settings.json";
        const auto result = saves::runeschema::MigrateJ4SSaves(saves::runeschema::SettingsFile(), source);
        if (result == saves::runeschema::Migration::Copied)
            HostLog(RS_LOG_INFO, "Copied J4SSaves settings from " + Utf8(source) +
                " into RuneSchema settings.ini [rssaves]. The original is unchanged; settings.ini.before-rssaves is the previous file.");
    } catch (const std::exception& e) {
        HostLog(RS_LOG_WARNING, std::string("J4SSaves settings were not copied into settings.ini: ") + e.what());
    }
}

// Decides once whether RSSaves runs. While a standalone J4SSaves is loaded, RSSaves registers no
// hooks or Lua functions, and its C exports return J4S_UNAVAILABLE.
void Decide() {
    std::call_once(decided, [] {
        const auto standalone = FindStandaloneJ4SSaves();
        // <Mods>/RuneSchema/dlls/plugins/RSSaves -> <Mods>/J4SSaves
        std::filesystem::path j4ssavesRoot;
        try { j4ssavesRoot = saves::native::PortableModRoot().parent_path().parent_path().parent_path().parent_path() / L"J4SSaves"; }
        catch (...) {}
        if (!standalone.empty()) j4ssavesRoot = standalone.parent_path().parent_path();
        if (!j4ssavesRoot.empty()) MigrateJ4SSavesSettings(j4ssavesRoot);
        if (standalone.empty()) return;
        standingDown = true;
        enabled = false;
        HostLog(RS_LOG_WARNING, "J4SSaves is installed (" + Utf8(standalone) +
            "). RSSaves is standing down so that only one save mod runs. Remove ue4ss/Mods/J4SSaves to use RSSaves.");
    });
}

// The standalone mod kept its Lua scripts beside its DLL folder. The plugin keeps the same
// layout: <plugin>/dll/RSSaves.dll and <plugin>/scripts/*.lua.
std::filesystem::path ScriptFile(std::string_view name) {
    return saves::native::PortableModRoot() / L"scripts" / std::filesystem::u8path(std::string(name) + ".lua");
}

// Returns the source and the chunk path of one bundled script. The chunk path is the file's own
// absolute path, so scripts that locate settings.json from their source keep working.
int LuaBundledSource(const Lua& lua) {
    static constexpr std::string_view names[]{"main", "J4SSavesNativeLoading", "J4SSavesBlueprintSections",
                                              "J4SSavesSkipIntro"};
    try {
        if (lua.get_stack_size() == 1 && lua.is_string(1)) {
            const auto name = std::string(lua.get_string());
            if (std::find(std::begin(names), std::end(names), name) != std::end(names)) {
                const auto path = ScriptFile(name);
                std::ifstream input(path, std::ios::binary);
                if (input) {
                    const std::string text{std::istreambuf_iterator<char>(input), {}};
                    lua.set_string(text);
                    lua.set_string(Utf8(path.generic_wstring()));
                    return 2;
                }
            }
        }
    } catch (...) {}
    lua.set_nil();
    lua.set_string("bundled script unavailable");
    return 2;
}

// Runs main.lua in the given state. require() of the bundled helpers resolves through
// package.preload, so the scripts load from the plugin folder without changing package.path.
constexpr std::string_view bootstrap = R"lua(
local source = RSSavesPluginSourceV1
RSSavesPluginSourceV1 = nil
local function chunk(name)
    local text, path = source(name)
    if not text then error(path, 0) end
    return assert(load(text, "@" .. path, "t"))
end
for _, name in ipairs({"J4SSavesNativeLoading", "J4SSavesBlueprintSections", "J4SSavesSkipIntro"}) do
    package.preload[name] = function(...) return chunk(name)(...) end
end
local ok, problem = pcall(function() chunk("main")() end)
if not ok then print("[RSSaves] Plugin script failed: " .. tostring(problem)) end
)lua";

// Every name is registered twice: the RSSaves name and the J4SSaves name existing mods call.
void Register(const Lua& lua, std::string_view rssaves, std::string_view j4ssaves, int (*function)(const Lua&)) {
    lua.register_function(std::string(rssaves), function);
    lua.register_function(std::string(j4ssaves), function);
}

void RegisterShared(const Lua& lua) {
    Register(lua, "RSSavesReadV1", "J4SSavesReadV1", LuaRead);
    Register(lua, "RSSavesWriteV1", "J4SSavesWriteV1", LuaWrite);
    Register(lua, "RSSavesDeleteV1", "J4SSavesDeleteV1", LuaDelete);
    Register(lua, "RSSavesListV1", "J4SSavesListV1", LuaList);
    Register(lua, "RSSavesEmbeddedRevisionV1", "J4SSavesEmbeddedRevisionV1", LuaEmbeddedRevision);
}

// RuneSchema settings.ini [rssaves] as the settings.json text the cinematic-skip script reads.
int LuaSettingsJson(const Lua& lua) {
    const auto options = saves::runeschema::Current();
    lua.set_string(std::string("{\"SkipNewCharacterIntro\": ") + (options.skipNewCharacterIntro ? "true" : "false") + "}");
    return 1;
}

void RegisterOwn(const Lua& lua) {
    Register(lua, "RSSavesRuntimeLane", "J4SRuntimeLane", LuaRuntimeLane);
    lua.register_function("RSSavesSettingsJson", LuaSettingsJson);
#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::GamePass) {
        Register(lua, "RSSavesGamePassImportPending", "J4SGamePassImportPending", LuaGamePassImportPending);
        Register(lua, "RSSavesPrepareGamePassImport", "J4SPrepareGamePassImport", LuaPrepareGamePassImport);
        Register(lua, "RSSavesGamePassSaveResult", "J4SGamePassSaveResult", LuaGamePassSaveResult);
    }
#endif
#ifdef J4S_STEAM_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::Steam)
        RegisterSteamCloudPreview(lua, DatabasePath(false));
#endif
}
}

// Kept records for RuneSchema's pre-load cleanup. RuneSchema decides what a character cannot load
// (it holds the certified registries); RSSaves keeps what was removed with the character:
//  - skill XP in j4ssaves.kept-skills (the record J4SSaves 1.3.2 already uses),
//  - whole item records in rssaves.kept-items: {"format":1,"items":[{"Section","Slot","Record"}]}, and
//  - recipes, building unlocks, journals, spells, item pickups, and quests in rssaves.kept-progress:
//    {"format":1,"progress":{...}}.
// rssaves.kept.read  {"Character"} -> {"Available","Skills":{Id:Xp},"Items":[...],"ItemsRevision","Progress":{...},"ProgressRevision","Problem"}
// rssaves.kept.write {"Character","KeepSkills":[{"Id","Xp"}],"RetireSkills":[Id,...],"Items":[...],"ItemsRevision","Progress":{...},"ProgressRevision"} -> {"Ok","Problem"}
// Items / Progress, when present, replace their respective kept records; revisions are the ones read.
namespace {
using Json = nlohmann::json;
constexpr std::string_view keptItemsOwner = "rssaves.kept-items";
constexpr std::string_view keptProgressOwner = "rssaves.kept-progress";
int32_t Reply(const Json& value, char* response, std::uint32_t capacity, std::uint32_t* size) {
    if (!size) return RS_PLUGIN_INVALID_ARGUMENT;
    const auto text = value.dump();
    *size = static_cast<std::uint32_t>(text.size() + 1);
    if (!response || capacity < *size) return RS_PLUGIN_BUFFER_TOO_SMALL;
    std::memcpy(response, text.c_str(), *size);
    return RS_PLUGIN_OK;
}
std::string Character(const Json& request) {
    const auto character = request.value("Character", std::string{});
    if (character.empty() || character.size() > 64 ||
        !std::all_of(character.begin(), character.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_'; }))
        throw std::runtime_error("invalid character identity");
    return character;
}
int32_t RS_PLUGIN_CALL KeptRead(void*, const char* requestJson, char* response, std::uint32_t capacity, std::uint32_t* size) {
    Json reply{{"Available", false}, {"Skills", Json::object()}, {"Items", Json::array()}, {"ItemsRevision", 0},
               {"Progress", Json::object()}, {"ProgressRevision", 0}, {"Problem", ""}};
    try {
        const auto character = Character(Json::parse(requestJson ? requestJson : "{}"));
        if (!enabled) return Reply(reply, response, capacity, size);
        const auto path = ModDatabasePath(character, false);
        if (path.empty()) throw std::runtime_error("store unavailable");
        saves::Section skills, items, progress;
        const auto skillStatus = saves::Read(path.c_str(), character, saves::native::keptSkillsOwner, skills);
        const auto itemStatus = saves::Read(path.c_str(), character, keptItemsOwner, items);
        const auto progressStatus = saves::Read(path.c_str(), character, keptProgressOwner, progress);
        for (const auto status : {skillStatus, itemStatus, progressStatus})
            if (status != Status::Ok && status != Status::Missing) throw std::runtime_error(std::string("store ") + saves::Name(status));
        if (skillStatus == Status::Ok) {
            const auto kept = Json::parse(skills.payload, nullptr, false);
            if (kept.is_object() && kept.value("format", 0) == 1 && kept.contains("skills") && kept["skills"].is_object())
                for (const auto& [id, xp] : kept["skills"].items())
                    if (xp.is_number()) reply["Skills"][id] = static_cast<std::int64_t>(xp.get<double>());
        }
        if (itemStatus == Status::Ok) {
            const auto kept = Json::parse(items.payload, nullptr, false);
            if (!kept.is_object() || kept.value("format", 0) != 1 || !kept.contains("items") || !kept["items"].is_array())
                throw std::runtime_error("kept-item record is unreadable");
            reply["Items"] = kept["items"];
            reply["ItemsRevision"] = items.revision;
        }
        if (progressStatus == Status::Ok) {
            const auto kept = Json::parse(progress.payload, nullptr, false);
            if (!kept.is_object() || kept.value("format", 0) != 1 || !kept.contains("progress") || !kept["progress"].is_object())
                throw std::runtime_error("kept-progress record is unreadable");
            reply["Progress"] = kept["progress"];
            reply["ProgressRevision"] = progress.revision;
        }
        reply["Available"] = true;
    } catch (const std::exception& e) {
        reply["Available"] = false;
        reply["Problem"] = e.what();
    }
    return Reply(reply, response, capacity, size);
}
int32_t RS_PLUGIN_CALL KeptWrite(void*, const char* requestJson, char* response, std::uint32_t capacity, std::uint32_t* size) {
    // Never write during the host's response-size probe.
    if (!size) return RS_PLUGIN_INVALID_ARGUMENT;
    if (!response || capacity < 4096) { *size = 4096; return RS_PLUGIN_BUFFER_TOO_SMALL; }
    Json reply{{"Ok", false}, {"Problem", ""}};
    try {
        const auto request = Json::parse(requestJson ? requestJson : "{}");
        const auto character = Character(request);
        if (!enabled) throw std::runtime_error("RSSaves is not active");
        const auto path = ModDatabasePath(character, true);
        if (path.empty()) throw std::runtime_error("store unavailable");
        std::string problems;
        if (request.contains("KeepSkills")) {
            std::vector<saves::native::SkillEntry> entries;
            for (const auto& row : request.at("KeepSkills"))
                if (row.is_object() && row.contains("Id") && row["Id"].is_string())
                    entries.push_back({row["Id"].get<std::string>(), row.contains("Xp") && row["Xp"].is_number() ? static_cast<std::int64_t>(row["Xp"].get<double>()) : 0});
            problems += saves::native::KeepSkills(path.c_str(), character, entries);
        }
        if (request.contains("RetireSkills") && request["RetireSkills"].is_array() && !request["RetireSkills"].empty()) {
            saves::Section stored;
            const auto readStatus = saves::Read(path.c_str(), character, saves::native::keptSkillsOwner, stored);
            if (readStatus == Status::Ok) {
                auto kept = Json::parse(stored.payload, nullptr, false);
                if (kept.is_object() && kept.value("format", 0) == 1 && kept.contains("skills") && kept["skills"].is_object()) {
                    bool changed = false;
                    for (const auto& id : request["RetireSkills"]) {
                        if (id.is_string() && kept["skills"].erase(id.get<std::string>()) > 0) changed = true;
                    }
                    if (changed) {
                        Status status;
                        if (kept["skills"].empty()) {
                            status = saves::Delete(path.c_str(), character, saves::native::keptSkillsOwner, stored.revision);
                        } else {
                            std::int64_t revision = 0;
                            status = saves::Write(path.c_str(), character, saves::native::keptSkillsOwner, stored.revision, 1,
                                                  kept.dump(), revision);
                        }
                        if (status != Status::Ok)
                            problems += std::string(problems.empty() ? "" : "; ") + "kept skills could not be retired (" + saves::Name(status) + ")";
                    }
                }
            }
        }
        if (request.contains("Items")) {
            const auto& items = request.at("Items");
            if (!items.is_array()) throw std::runtime_error("Items must be a list");
            const auto expected = request.value("ItemsRevision", std::int64_t{0});
            Status status;
            if (items.empty()) {
                status = expected ? saves::Delete(path.c_str(), character, keptItemsOwner, expected) : Status::Ok;
            } else {
                std::int64_t revision = 0;
                status = saves::Write(path.c_str(), character, keptItemsOwner, expected, 1,
                                      Json{{"format", 1}, {"items", items}}.dump(), revision);
            }
            if (status != Status::Ok) problems += std::string(problems.empty() ? "" : "; ") + "kept items could not be stored (" + saves::Name(status) + ")";
        }
        if (request.contains("Progress")) {
            const auto& progress = request.at("Progress");
            if (!progress.is_object()) throw std::runtime_error("Progress must be an object");
            const auto expected = request.value("ProgressRevision", std::int64_t{0});
            Status status;
            if (progress.empty()) {
                status = expected ? saves::Delete(path.c_str(), character, keptProgressOwner, expected) : Status::Ok;
            } else {
                std::int64_t revision = 0;
                status = saves::Write(path.c_str(), character, keptProgressOwner, expected, 1,
                                      Json{{"format", 1}, {"progress", progress}}.dump(), revision);
            }
            if (status != Status::Ok) problems += std::string(problems.empty() ? "" : "; ") + "kept progress could not be stored (" + saves::Name(status) + ")";
        }
        reply["Ok"] = problems.empty();
        reply["Problem"] = problems.substr(0, 3000);
    } catch (const std::exception& e) {
        reply["Problem"] = e.what();
    }
    return Reply(reply, response, capacity, size);
}
}

extern "C" __declspec(dllexport) const RuneSchemaPluginDescriptor* RS_PLUGIN_CALL RuneSchemaPlugin_Query() {
    return &descriptor;
}

extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_Initialize(const RuneSchemaHostApi* api,
                                                                                     void** instance) {
    if (!api || api->ApiVersion != RUNESCHEMA_PLUGIN_API_VERSION ||
        api->StructSize < offsetof(RuneSchemaHostApi, RegisterService) || !api->RegisterCapability)
        return RS_PLUGIN_INCOMPATIBLE_API;
    if (!instance) return RS_PLUGIN_INVALID_ARGUMENT;
    *instance = nullptr;
    host = api;
    const auto result = api->RegisterCapability(descriptor.Id, "saves.character-sections");
    if (result != RS_PLUGIN_OK) return result;
    enabled = true;
    // RuneSchema's pre-load cleanup keeps what it removes through these (see KeptRead).
    if (api->StructSize >= offsetof(RuneSchemaHostApi, CallService) && api->RegisterService &&
        (api->RegisterService(descriptor.Id, "rssaves.kept.read", KeptRead, nullptr) != RS_PLUGIN_OK ||
         api->RegisterService(descriptor.Id, "rssaves.kept.write", KeptWrite, nullptr) != RS_PLUGIN_OK))
        HostLog(RS_LOG_WARNING, "Kept-record services are unavailable; RuneSchema's cleanup will not keep removed skills or items.");
    return RS_PLUGIN_OK;
}

extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_OnUnrealInit(void*) {
    if (!enabled) return RS_PLUGIN_OK;
    Decide();
    if (standingDown) return RS_PLUGIN_OK;
    // Server profiles have no local storefront. The core owns incoming
    // character loads. RSSaves supplies profile-local kept-record services.
    if (!PS::ServerPaths::Runtime().empty()) {
        if (DatabasePath(true).empty()) return RS_PLUGIN_INVALID_ARGUMENT;
        HostLog(RS_LOG_INFO, "Dedicated server kept-record services ready in RuneSchema/server/RSSaves.");
        return RS_PLUGIN_OK;
    }
    // Both lanes report the same capabilities (LaneStatus.h), so an update that breaks one hook shows here, in
    // RuneSchema.log, instead of only in a lane's private log.
    j4s::LaneStatus status;
    status.reason = "this game executable has no RSSaves save lane";
#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::GamePass) status = StartGamePassCloudPreview(DatabasePath(false));
#endif
#ifdef J4S_STEAM_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::Steam) status = StartSteamNativeLoad(DatabasePath(false));
#endif
    characterLoadActive = status.characterLoad;
    saveProtectionActive = status.saveProtection;
    const auto lane = SaveLane() == j4s::SaveRuntime::Steam ? "Steam" : SaveLane() == j4s::SaveRuntime::GamePass ? "Game Pass" : "unsupported";
    HostLog(status.Complete() ? RS_LOG_INFO : RS_LOG_WARNING, j4s::DescribeLane(descriptor.Version, lane, status, !PS::ServerPaths::Runtime().empty()));
    return RS_PLUGIN_OK;
}

// Optional RuneSchema export, called from RuneSchema's on_lua_start for every UE4SS Lua mod.
// rootLua and mainLua are that mod's RC::LuaMadeSimple::Lua root and main-thread states.
extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_OnLuaStart(void*, const wchar_t* modName,
                                                                                 void* rootLua, void* mainLua) {
    if (!enabled || !modName || !rootLua || !mainLua || !PS::ServerPaths::Runtime().empty()) return;
    Decide();
    if (standingDown) return;
    try {
        // The loader retains registered function pointers beyond the plugin's shutdown callback.
        HMODULE self = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&LuaRead), &self)) return;
        const auto& lua = *static_cast<const Lua*>(rootLua);
        RegisterShared(lua);
        // J4SSaves ran its own scripts as the "J4SSaves" UE4SS Lua mod. RSSaves has no Lua mod of
        // its own, so it runs them once in RuneSchema's Lua mod.
        if (std::wstring_view(modName) != L"RuneSchema" || ownScriptStarted.exchange(true)) return;
        RegisterOwn(lua);
        const auto& main = *static_cast<const Lua*>(mainLua);
        main.register_function("RSSavesPluginSourceV1", LuaBundledSource);
        main.execute_string(bootstrap);
    } catch (const std::exception& e) {
        HostLog(RS_LOG_WARNING, std::string("Lua start failed: ") + e.what());
    } catch (...) {
        HostLog(RS_LOG_WARNING, "Lua start failed");
    }
}

extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_Shutdown(void*) {
    const bool started = enabled.exchange(false);
    host = nullptr;
    if (!started) return;
    try { saves::native::ClearPrimaryLoads(); } catch (...) {}
#ifdef J4S_STEAM_CLOUD_PREVIEW
    StopSteamNativeLoad();
#endif
#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
    StopGamePassCloudPreview();
#endif
}

extern "C" __declspec(dllexport) int J4SSavesReadV1(const char* character, const char* owner,
    std::int64_t* revision, std::int32_t* schema, void* buffer, std::uint32_t capacity, std::uint32_t* size) {
    if (!revision || !schema || !size) return J4S_INVALID;
    *revision = 0;
    *schema = 0;
    *size = 0;
    if (!character || !owner || (!buffer && capacity != 0)) return J4S_INVALID;
    try {
        saves::Section section;
        const auto status = Read(character, owner, section);
        if (status != Status::Ok) return static_cast<int>(status);
        *revision = section.revision;
        *schema = section.schema;
        *size = static_cast<std::uint32_t>(section.payload.size());
        if (capacity < *size) return J4S_BUFFER_TOO_SMALL;
        std::memcpy(buffer, section.payload.data(), *size);
        return J4S_OK;
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}

extern "C" __declspec(dllexport) int J4SSavesWriteV1(const char* character, const char* owner,
    std::int64_t expected, std::int32_t schema, const void* payload, std::uint32_t size, std::int64_t* revision) {
    if (!revision) return J4S_INVALID;
    *revision = 0;
    if (!character || !owner || !payload || size == 0 || size > saves::maxPayload) return J4S_INVALID;
    try {
        return static_cast<int>(Write(character, owner, expected, schema,
                                      {static_cast<const char*>(payload), size}, *revision));
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}

// 1 when this session's lane can supply characters and so recover refused ones, 0 when its character-load hook is
// off (an update changed the game's load function, or RSSaves stood down). RuneSchema uses it to say why a refused
// character was kept out, instead of treating "RSSaves supplied nothing" as a plain refusal.
extern "C" __declspec(dllexport) int RSSavesCharacterLoadActiveV1() {
    return enabled && !standingDown && characterLoadActive ? 1 : 0;
}

// Read-only check: 1 when RSSaves has both save protection hooks armed and a complete supplied character
// document in memory so a Save Bypass refusal can be safely restored on the next save; 0 otherwise.
extern "C" __declspec(dllexport) int RSSavesCanProtectBypassV1() {
    if (!enabled || standingDown || !characterLoadActive || !SaveProtectionReady()) return 0;
    try {
        return saves::native::CanNoteBypassed() ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

// RuneSchema calls this when the game refused the character RSSaves last supplied (its native
// player-state load failed). The next load of that character is retried with its hand, ammo and quick
// slots unequipped. Returns J4S_OK when that retry was recorded, J4S_CONFLICT when the refused load
// already was the unequipped retry, and J4S_MISSING when RSSaves supplied no load in this process.
extern "C" __declspec(dllexport) int RSSavesPlayerStateRefusedV1() {
    try {
        switch (saves::native::NoteRefused(ActiveLaneDatabasePath(true))) {
            case saves::native::Refusal::Recorded: return J4S_OK;
            case saves::native::Refusal::RetryFailed: return J4S_CONFLICT;
            default: return J4S_MISSING;
        }
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}

// RuneSchema calls this when Save Bypass entered the character RSSaves last supplied although the game
// refused it. RSSaves keeps that supplied document and merges its unaffected progress into the
// character's next save (BypassRestore.h). Returns J4S_OK when recorded, J4S_MISSING when RSSaves
// supplied no load or save protection hooks are inactive in this process.
extern "C" __declspec(dllexport) int RSSavesPlayerStateBypassedV1() {
    if (!enabled || standingDown || !SaveProtectionReady()) return J4S_MISSING;
    try {
        const auto database = ActiveLaneDatabasePath(true);
        const auto character = saves::native::NoteBypassed(database);
        if (character.empty()) return J4S_MISSING;
        // Clear any pending refusal entry for this character so the next clean load does not needlessly unequip it.
        (void)saves::native::TakeRefusedStage(database, character);
        return J4S_OK;
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}

extern "C" __declspec(dllexport) int J4SSavesDeleteV1(const char* character, const char* owner, std::int64_t expected) {
    if (!character || !owner) return J4S_INVALID;
    try {
        return static_cast<int>(Delete(character, owner, expected));
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}

extern "C" __declspec(dllexport) int J4SSavesListV1(const char* character, char* buffer, std::uint32_t capacity,
                                                   std::uint32_t* size) {
    if (!size) return J4S_INVALID;
    *size = 0;
    if (!character || (!buffer && capacity != 0)) return J4S_INVALID;
    try {
        std::vector<saves::Listing> rows;
        const auto status = List(character, rows);
        if (status != Status::Ok) return static_cast<int>(status);
        const auto text = ListText(rows);
        *size = static_cast<std::uint32_t>(text.size());
        if (capacity < *size) return J4S_BUFFER_TOO_SMALL;
        std::memcpy(buffer, text.data(), *size);
        return J4S_OK;
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}

extern "C" __declspec(dllexport) int J4SSavesEmbeddedRevisionV1(const char* character, const char* owner,
    std::int64_t* revision, std::int64_t* saveGeneration) {
    if (!revision || !saveGeneration) return J4S_INVALID;
    *revision = 0;
    *saveGeneration = 0;
    if (!character || !owner) return J4S_INVALID;
    try {
        return static_cast<int>(EmbeddedRevision(character, owner, *revision, *saveGeneration));
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}

// RSSaves names for the J4SSaves C API (RSSaves.h). Same behaviour and the same stored sections.
extern "C" __declspec(dllexport) int RSSavesReadV1(const char* character, const char* owner, std::int64_t* revision,
    std::int32_t* schema, void* buffer, std::uint32_t capacity, std::uint32_t* size) {
    return J4SSavesReadV1(character, owner, revision, schema, buffer, capacity, size);
}

extern "C" __declspec(dllexport) int RSSavesWriteV1(const char* character, const char* owner, std::int64_t expected,
    std::int32_t schema, const void* payload, std::uint32_t size, std::int64_t* revision) {
    return J4SSavesWriteV1(character, owner, expected, schema, payload, size, revision);
}

extern "C" __declspec(dllexport) int RSSavesDeleteV1(const char* character, const char* owner, std::int64_t expected) {
    return J4SSavesDeleteV1(character, owner, expected);
}

extern "C" __declspec(dllexport) int RSSavesListV1(const char* character, char* buffer, std::uint32_t capacity,
                                                  std::uint32_t* size) {
    return J4SSavesListV1(character, buffer, capacity, size);
}

extern "C" __declspec(dllexport) int RSSavesEmbeddedRevisionV1(const char* character, const char* owner,
    std::int64_t* revision, std::int64_t* saveGeneration) {
    return J4SSavesEmbeddedRevisionV1(character, owner, revision, saveGeneration);
}

// Portable world save mirror + rolling backups + kept removed buildings (RSSavesWorldStore.h).
// Data lives under %LOCALAPPDATA%\J4SSaves\worlds\.
extern "C" __declspec(dllexport) int RSSavesWorldMirrorV1(const wchar_t* slot, const std::uint8_t* data,
    std::uint32_t size, const char* reason) {
    if (!slot || !data || size < 8) return J4S_INVALID;
    if (!enabled) return J4S_UNAVAILABLE;
    try {
        const auto root = PS::RSSavesWorldStore::DefaultRoot();
        if (root.empty()) return J4S_STORAGE_ERROR;
        const auto slotUtf8 = PS::RSSavesWorldStore::SanitizeSlot(PS::RSSavesWorldStore::WideToUtf8(slot));
        const std::string_view bytes(reinterpret_cast<const char*>(data), size);
        (void)PS::RSSavesWorldStore::MirrorWorld(root, slotUtf8, bytes, reason && *reason ? reason : "Save");
        return J4S_OK;
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}

extern "C" __declspec(dllexport) int RSSavesWorldKeepBuildingsV1(const wchar_t* slot, const char* piecesJson) {
    if (!slot || !piecesJson) return J4S_INVALID;
    if (!enabled) return J4S_UNAVAILABLE;
    try {
        const auto root = PS::RSSavesWorldStore::DefaultRoot();
        if (root.empty()) return J4S_STORAGE_ERROR;
        const auto slotUtf8 = PS::RSSavesWorldStore::SanitizeSlot(PS::RSSavesWorldStore::WideToUtf8(slot));
        const auto additions = PS::RSSavesWorldStore::ParseKeptBuildingsJson(piecesJson);
        (void)PS::RSSavesWorldStore::KeepBuildings(root, slotUtf8, additions);
        return J4S_OK;
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}

extern "C" __declspec(dllexport) int RSSavesWorldReadKeptBuildingsV1(const wchar_t* slot, char* buffer,
    std::uint32_t capacity, std::uint32_t* outSize) {
    if (!outSize) return J4S_INVALID;
    *outSize = 0;
    if (!slot || (!buffer && capacity != 0)) return J4S_INVALID;
    if (!enabled) return J4S_UNAVAILABLE;
    try {
        const auto root = PS::RSSavesWorldStore::DefaultRoot();
        if (root.empty()) return J4S_STORAGE_ERROR;
        const auto slotUtf8 = PS::RSSavesWorldStore::SanitizeSlot(PS::RSSavesWorldStore::WideToUtf8(slot));
        const auto kept = PS::RSSavesWorldStore::ReadKeptBuildings(root, slotUtf8);
        if (kept.empty()) return J4S_MISSING;
        const auto text = PS::RSSavesWorldStore::SerializeKeptBuildingsJson(kept);
        *outSize = static_cast<std::uint32_t>(text.size());
        if (capacity < *outSize) return J4S_BUFFER_TOO_SMALL;
        std::memcpy(buffer, text.data(), *outSize);
        return J4S_OK;
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}

extern "C" __declspec(dllexport) int RSSavesWorldWriteKeptBuildingsV1(const wchar_t* slot, const char* remainingJson) {
    if (!slot || !remainingJson) return J4S_INVALID;
    if (!enabled) return J4S_UNAVAILABLE;
    try {
        const auto root = PS::RSSavesWorldStore::DefaultRoot();
        if (root.empty()) return J4S_STORAGE_ERROR;
        const auto slotUtf8 = PS::RSSavesWorldStore::SanitizeSlot(PS::RSSavesWorldStore::WideToUtf8(slot));
        const auto remaining = PS::RSSavesWorldStore::ParseKeptBuildingsJson(remainingJson);
        PS::RSSavesWorldStore::WriteKeptBuildings(root, slotUtf8, remaining);
        return J4S_OK;
    } catch (...) {
        return J4S_STORAGE_ERROR;
    }
}
