#include "Runtime/RuneSchemaPluginApi.h"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <LuaMadeSimple/LuaMadeSimple.hpp>
#include <Windows.h>
#include <ShlObj.h>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <limits>
#include "Store.h"
#include "J4SSaves.h"
#include "SaveRuntime.h"
#include "NativeLoad.h"
#include "PortableExport.h"
#include <cstdio>
#ifdef J4S_PRIVATE_NATIVE_LOAD_PROBE
#include "../tests/NativePrimaryProbe.h"
#endif
#ifdef J4S_PRIVATE_NATIVE_BOUNDARY_PROBE
#include "../tests/NativeBoundaryProbe.h"
#endif

#ifdef J4S_STEAM_CLOUD_PREVIEW
void RegisterSteamCloudPreview(const RC::LuaMadeSimple::Lua&, std::string);
void StartSteamNativeLoad(std::string);
void StopSteamNativeLoad();
#endif

#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
void StartGamePassCloudPreview(const std::string&);
void StopGamePassCloudPreview();
std::string GamePassPreviewDatabase(std::string_view);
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
    // Resolve the local user directory from the process, including isolated launch profiles.
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    std::filesystem::path local;
    if (length != 0) {
        std::wstring value(length, L'\0');
        const DWORD copied = GetEnvironmentVariableW(L"LOCALAPPDATA", value.data(), length);
        if (copied == 0 || copied >= length) return {};
        value.resize(copied);
        local = value;
    } else {
        PWSTR raw = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw))) return {};
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> known(raw, CoTaskMemFree);
        local = known.get();
    }
    if (!local.is_absolute()) return {};
    const auto folder = local / L"J4SSaves";
    if (write) std::filesystem::create_directories(folder);
    const auto path = (folder / L"J4SSaves.sqlite3").u8string();
    return {path.begin(), path.end()};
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
// standalone mod used: Initialize is start_mod, OnUnrealInit is on_unreal_init, OnLuaStart is
// on_lua_start and Shutdown is uninstall_mod.
const RuneSchemaHostApi* host = nullptr;
constexpr RuneSchemaPluginDescriptor descriptor{
    sizeof(RuneSchemaPluginDescriptor), RUNESCHEMA_PLUGIN_API_VERSION, "RSSaves", "RSSaves", "1.3.2"};
std::atomic<bool> ownScriptStarted = false;

void HostLog(std::uint32_t level, const std::string& message) {
    if (host && host->Log) host->Log(level, descriptor.Id, message.c_str());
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
                    const auto chunk = path.generic_u8string();
                    lua.set_string(text);
                    lua.set_string(std::string(chunk.begin(), chunk.end()));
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
local source = J4SSavesPluginSourceV1
J4SSavesPluginSourceV1 = nil
local function chunk(name)
    local text, path = source(name)
    if not text then error(path, 0) end
    return assert(load(text, "@" .. path, "t"))
end
for _, name in ipairs({"J4SSavesNativeLoading", "J4SSavesBlueprintSections", "J4SSavesSkipIntro"}) do
    package.preload[name] = function(...) return chunk(name)(...) end
end
local ok, problem = pcall(function() chunk("main")() end)
if not ok then print("[J4SSaves] Plugin script failed: " .. tostring(problem)) end
)lua";

void RegisterShared(const Lua& lua) {
    lua.register_function("J4SSavesReadV1", LuaRead);
    lua.register_function("J4SSavesWriteV1", LuaWrite);
    lua.register_function("J4SSavesDeleteV1", LuaDelete);
    lua.register_function("J4SSavesListV1", LuaList);
    lua.register_function("J4SSavesEmbeddedRevisionV1", LuaEmbeddedRevision);
}

void RegisterOwn(const Lua& lua) {
    lua.register_function("J4SRuntimeLane", LuaRuntimeLane);
#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::GamePass) {
        lua.register_function("J4SGamePassImportPending", LuaGamePassImportPending);
        lua.register_function("J4SPrepareGamePassImport", LuaPrepareGamePassImport);
        lua.register_function("J4SGamePassSaveResult", LuaGamePassSaveResult);
    }
#endif
#ifdef J4S_STEAM_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::Steam)
        RegisterSteamCloudPreview(lua, DatabasePath(false));
#endif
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
    if (result == RS_PLUGIN_OK) enabled = true;
    return result;
}

extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_OnUnrealInit(void*) {
    if (!enabled) return RS_PLUGIN_OK;
    try { saves::native::MigratePortableSettings(saves::native::PortableModRoot()); }
    catch (const std::exception& e) { std::fprintf(stderr,"[J4SSaves] Settings migration deferred; original retained: %s\n",e.what()); }
#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::GamePass) StartGamePassCloudPreview(DatabasePath(false));
#endif
#ifdef J4S_STEAM_CLOUD_PREVIEW
    if (SaveLane() == j4s::SaveRuntime::Steam) StartSteamNativeLoad(DatabasePath(false));
#endif
    return RS_PLUGIN_OK;
}

// Optional RuneSchema export, called from RuneSchema's on_lua_start for every UE4SS Lua mod.
// lua and mainLua are that mod's RC::LuaMadeSimple::Lua root and main-thread states.
extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_OnLuaStart(void*, const wchar_t* modName,
                                                                                 void* rootLua, void* mainLua) {
    if (!enabled || !modName || !rootLua || !mainLua) return;
    try {
        // The loader retains registered function pointers beyond the plugin's shutdown callback.
        HMODULE self = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&LuaRead), &self)) return;
        const auto& lua = *static_cast<const Lua*>(rootLua);
        RegisterShared(lua);
        // The standalone mod ran its own scripts as the "J4SSaves" UE4SS Lua mod. The plugin has no
        // Lua mod of its own, so it runs them once in RuneSchema's Lua mod.
        if (std::wstring_view(modName) != L"RuneSchema" || ownScriptStarted.exchange(true)) return;
        RegisterOwn(lua);
        const auto& main = *static_cast<const Lua*>(mainLua);
        main.register_function("J4SSavesPluginSourceV1", LuaBundledSource);
        main.execute_string(bootstrap);
    } catch (const std::exception& e) {
        HostLog(RS_LOG_WARNING, std::string("Lua start failed: ") + e.what());
    } catch (...) {
        HostLog(RS_LOG_WARNING, "Lua start failed");
    }
}

extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_Shutdown(void*) {
    enabled = false;
    try { saves::native::ClearPrimaryLoads(); } catch (...) {}
#ifdef J4S_STEAM_CLOUD_PREVIEW
    StopSteamNativeLoad();
#endif
#ifdef J4S_GAMEPASS_CLOUD_PREVIEW
    StopGamePassCloudPreview();
#endif
    host = nullptr;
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
