// Loads RuneSchema.SaveSync.dll ("Vault Sync") with a fake Helpy host: registration, the helpy.save-sync
// service, default Vault/World/Character collections, portable bundle export/import, and fallback Draw.
#include "Core/HelpyPluginNavigation.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include <nlohmann/json.hpp>
#include <windows.h>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
namespace fs = std::filesystem;
using Json = nlohmann::json;
namespace {
RuneSchemaServiceFn ServiceFn{}; const RuneSchemaNavTabV1* Tab{};
std::vector<std::string> Texts; std::string Click;
int32_t RS_PLUGIN_CALL Capability(const char*, const char*) { return RS_PLUGIN_OK; }
int32_t RS_PLUGIN_CALL Register(const char*, const char* service, RuneSchemaServiceFn fn, void*) { if (std::string(service) == "helpy.save-sync") ServiceFn = fn; return RS_PLUGIN_OK; }
int32_t RS_PLUGIN_CALL Call(const char*, const char* service, const char*, char* out, uint32_t cap, uint32_t* size) {
    if (std::string(service) != "helpy.host") return RS_PLUGIN_NOT_FOUND;
    const std::string reply = R"({"Process":"Helpy"})"; *size = uint32_t(reply.size() + 1); if (cap < *size) return RS_PLUGIN_BUFFER_TOO_SMALL; std::memcpy(out, reply.c_str(), *size); return RS_PLUGIN_OK;
}
int32_t RS_PLUGIN_CALL Nav(const char*, const RuneSchemaNavTabV1* tab) { Tab = tab; return RS_PLUGIN_OK; }
void RS_PLUGIN_CALL Text(void*, const char* t) { Texts.push_back(t); }
int32_t RS_PLUGIN_CALL Button(void*, const char* t) { assert(PS::HelpyPluginNavigation::ButtonLabel(t, 256)); Texts.push_back(std::string("[") + t + "]"); return Click == t; }
void RS_PLUGIN_CALL Separator(void*) {}
int32_t RS_PLUGIN_CALL Input(void*, const char*, char*, uint32_t) { return 0; }
Json Ask(const Json& request) {
    std::string out(65536, '\0'); uint32_t size = 0;
    assert(ServiceFn(nullptr, request.dump().c_str(), out.data(), uint32_t(out.size()), &size) == RS_PLUGIN_OK);
    return Json::parse(out.c_str());
}
void DrawPage(const std::string& click = {}) {
    Texts.clear(); Click = click;
    RuneSchemaNavUiV1 ui{}; ui.StructSize = sizeof(ui); ui.Text = Text; ui.Button = Button; ui.Separator = Separator; ui.InputText = Input;
    assert(Tab->Draw(nullptr, &ui) == RS_PLUGIN_OK);
}
bool Shows(const std::string& part) { for (const auto& t : Texts) if (t.find(part) != std::string::npos) return true; return false; }
}
int main(int argc, char** argv) {
    assert(argc == 2);
    wchar_t temp[MAX_PATH]{}; GetTempPathW(MAX_PATH, temp);
    const auto root = fs::path(temp) / (L"helpy-savesync-plugin-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec; fs::remove_all(root, ec);
    fs::create_directories(root / "Saved" / "SaveCharacters");
    fs::create_directories(root / "Saved" / "SaveGames");
    fs::create_directories(root / "RuneSchema" / "RSSaves");
    SetEnvironmentVariableW(L"RUNESCHEMA_SAVE_SYNC_ROOT", root.c_str());
    const auto module = LoadLibraryA(argv[1]); assert(module);
    const auto query = reinterpret_cast<RuneSchemaPluginQueryFn>(GetProcAddress(module, "RuneSchemaPlugin_Query"));
    const auto init = reinterpret_cast<RuneSchemaPluginInitializeFn>(GetProcAddress(module, "RuneSchemaPlugin_Initialize"));
    const auto shutdown = reinterpret_cast<RuneSchemaPluginShutdownFn>(GetProcAddress(module, "RuneSchemaPlugin_Shutdown"));
    assert(query && init && shutdown && std::string(query()->Id) == "RuneSchema.RecoveryVault");
    RuneSchemaHostApi host{}; host.StructSize = sizeof(host); host.ApiVersion = RUNESCHEMA_PLUGIN_API_VERSION;
    host.RegisterCapability = Capability; host.RegisterService = Register; host.CallService = Call; host.RegisterNavTab = Nav;
    void* instance = nullptr;
    assert(init(&host, &instance) == RS_PLUGIN_OK && instance && ServiceFn && Tab && std::string(Tab->Title) == "Vault");
    assert(fs::exists(root / "RuneSchema" / "helpy" / "save-sync" / "device.json"));

    // Off by default; registers all 6 Vault, World, and Character collections.
    auto status = Ask({{"Op", "status"}});
    assert(status["Ok"] == true && status["On"] == false && status["Collections"].size() == 6);
    DrawPage(); assert(Shows("[Turn Vault Sync on]") && Shows("None yet"));

    // Sister apps register their own folder; ids must carry the owner prefix.
    fs::create_directories(root / "AFK");
    auto reply = Ask({{"Op", "register"}, {"Collection", {{"Id", "afk.ledger"}, {"Owner", "afk"}, {"Title", "AFK Training"}, {"Root", (root / "AFK").string()}, {"Patterns", {"*.json"}}, {"JsonMerge", true}}}});
    assert(reply["Ok"] == true);
    reply = Ask({{"Op", "register"}, {"Collection", {{"Id", "ge.vault"}, {"Owner", "afk"}, {"Title", "Wrong"}, {"Root", (root / "AFK").string()}}}});
    assert(reply["Ok"] == false);
    assert(Ask({{"Op", "status"}})["Collections"].size() == 7);
    DrawPage(); assert(Shows("AFK Training"));

    // Verify portable bundle export + non-destructive Vault item merge on import.
    {
        const auto vaultFile = root / "RuneSchema" / "RSSaves" / "recovery-vault.json";
        {
            std::ofstream out(vaultFile, std::ios::binary);
            out << Json{{"BoxCount", 1}, {"Items", {{{"VaultId", "item-a"}, {"Box", 0}, {"Slot", 0}, {"ItemData", "SwordA"}}}}}.dump(2);
        }
        const auto bundlePath = root / "test-bundle.rsvaultsync.json";
        assert(Ask({{"Op", "export_bundle"}, {"File", bundlePath.string()}}).value("Ok", false));
        // Simulate PC B having deposited item-b in slot 0 before importing PC A's bundle!
        {
            std::ofstream out(vaultFile, std::ios::binary);
            out << Json{{"BoxCount", 1}, {"Items", {{{"VaultId", "item-b"}, {"Box", 0}, {"Slot", 0}, {"ItemData", "ShieldB"}}}}}.dump(2);
        }
        const auto imp = Ask({{"Op", "import_bundle"}, {"File", bundlePath.string()}});
        assert(imp.value("Ok", false) && imp.value("Merged", 0) == 1);
        std::ifstream in(vaultFile, std::ios::binary);
        const auto mergedVault = Json::parse(in);
        assert(mergedVault["Items"].size() == 2);
    }

    shutdown(instance);
    FreeLibrary(module);
    fs::remove_all(root, ec);
    std::puts("savesync-plugin ok");
    return 0;
}
