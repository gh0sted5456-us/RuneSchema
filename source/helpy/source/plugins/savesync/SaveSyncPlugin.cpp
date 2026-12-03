// RuneSchema.SaveSync: Helpy Save Sync. One sync service every Helpy app uses the same way.
// Apps (Helpy itself, AFK Training, Grand Exchange, ...) register the save folders they own through
// the "helpy.save-sync" service; the user pairs their PCs and phones once and syncs over Wi-Fi/LAN
// or Bluetooth. Off until the user turns it on. Protocol: docs/experimental/HELPY-SAVE-SYNC.md.
#include "Core/SaveSync/SaveSyncEngine.h"
#include "Core/HelpyBranding.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include <initguid.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <array>
#include <cstddef>
#include <cstring>
#include <thread>

namespace {
using namespace PS::SaveSync;
constexpr RuneSchemaPluginDescriptor Descriptor{sizeof(RuneSchemaPluginDescriptor), RUNESCHEMA_PLUGIN_API_VERSION, "RuneSchema.SaveSync", "Helpy Save Sync", PS::HelpyBranding::Version};
constexpr const char* Route = "RuneSchema.SaveSync.home";
constexpr auto ConfirmWindow = std::chrono::minutes(2);

fs::path LocalAppData() {
    PWSTR path = nullptr; fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path))) out = path;
    CoTaskMemFree(path); return out;
}
// Writes wait while the game runs: it holds saves in memory and would overwrite a synced file.
bool GameRunning() {
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); if (snap == INVALID_HANDLE_VALUE) return true;
    PROCESSENTRY32W entry{sizeof(entry)}; bool found = false;
    for (BOOL ok = Process32FirstW(snap, &entry); ok && !found; ok = Process32NextW(snap, &entry)) {
        std::wstring name = entry.szExeFile; for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
        found = name.starts_with(L"rsdragonwilds") || name == L"dominion.exe";
    }
    CloseHandle(snap); return found;
}

struct Pending { std::string Code, Peer; bool Incoming = false; std::optional<bool> Answer; std::chrono::steady_clock::time_point Asked; };
struct State {
    std::mutex Mutex; std::condition_variable Answered;
    std::unique_ptr<Winsock> Net;
    std::unique_ptr<Store> Local;
    Collections Apps;
    bool On = false; std::string Status = "Save Sync is off.", BluetoothStatus;
    std::unique_ptr<TcpListener> Listener; std::unique_ptr<DiscoveryResponder> Responder; std::unique_ptr<BluetoothListener> Bluetooth;
    std::vector<std::thread> Threads; std::thread Worker; std::atomic<bool> Busy{false};
    std::vector<Found> Nearby; std::map<std::string, std::string> Addresses; // device id -> last LAN address
    std::optional<Pending> Confirm;
    std::optional<Report> Last;
    std::map<std::string, std::map<std::string, Action>> Resolve;
    std::array<char, 128> Address{};
    std::array<char, 65> Name{};
};
State* S = nullptr;

void SetStatus(std::string text) { std::lock_guard lock(S->Mutex); S->Status = std::move(text); }
// Blocks a network thread until the user answers on the Save Sync page (or two minutes pass).
bool AskUser(const std::string& code, const std::string& peer, bool incoming) {
    std::unique_lock lock(S->Mutex);
    S->Confirm = Pending{code, peer, incoming, std::nullopt, std::chrono::steady_clock::now()};
    const bool answered = S->Answered.wait_for(lock, ConfirmWindow, [] { return S->Confirm && S->Confirm->Answer.has_value(); });
    const bool yes = answered && *S->Confirm->Answer;
    S->Confirm.reset();
    return yes;
}
Options SyncOptions() {
    Options o; o.CanWrite = [](const Collection&) { return !GameRunning(); };
    std::lock_guard lock(S->Mutex); o.Resolve = S->Resolve; return o;
}
void SettingsWrite() { WriteAtomic(S->Local->Root() / "settings.json", Json{{"Format", 1}, {"On", S->On}}.dump(2)); }

// Serves one accepted connection (sessions are short; one at a time per transport).
void Handle(std::shared_ptr<Link> link) {
    try {
        auto channel = Accept(link, *S->Local, [](const std::string& code, const std::string& peer) { return AskUser(code, peer, true); });
        if (!channel) { SetStatus("Paired with a new device."); return; }
        SetStatus("Syncing with " + (S->Local->Find(channel->Peer()) ? S->Local->Find(channel->Peer())->Name : channel->Peer()) + "...");
        Serve(*channel, *S->Local, S->Apps, SyncOptions());
        SetStatus("Synced with " + (S->Local->Find(channel->Peer()) ? S->Local->Find(channel->Peer())->Name : channel->Peer()) + ".");
    } catch (const std::exception& error) { SetStatus(std::string("A device could not sync: ") + error.what()); }
    link->Close();
}
void TurnOn(bool remember = true) {
    if (S->On) return;
    try {
        S->Listener = std::make_unique<TcpListener>(TcpPort);
        S->Responder = std::make_unique<DiscoveryResponder>(S->Local->Self().Id, S->Local->Self().Name, S->Listener->Port());
        S->Threads.emplace_back([] { for (;;) { std::shared_ptr<Link> link; try { link = S->Listener->Accept(); } catch (...) { return; } if (link) Handle(link); } });
        S->Threads.emplace_back([] { S->Responder->Serve(); });
        try {
            S->Bluetooth = std::make_unique<BluetoothListener>();
            S->Threads.emplace_back([] { for (;;) { std::shared_ptr<Link> link; try { link = S->Bluetooth->Accept(); } catch (...) { return; } Handle(link); } });
            S->BluetoothStatus = "Bluetooth: waiting for paired phones.";
        } catch (const std::exception& error) { S->BluetoothStatus = std::string("Bluetooth: ") + error.what(); }
        S->On = true; if (remember) SettingsWrite(); SetStatus("Save Sync is on. Other devices on this Wi-Fi can find this PC.");
    } catch (const std::exception& error) {
        if (S->Listener) S->Listener->Close(); if (S->Responder) S->Responder->Close();
        for (auto& t : S->Threads) if (t.joinable()) t.join(); S->Threads.clear(); S->Listener.reset(); S->Responder.reset();
        SetStatus(std::string("Save Sync could not start: ") + error.what());
    }
}
void TurnOff(bool remember = true) {
    if (S->Listener) S->Listener->Close(); if (S->Responder) S->Responder->Close(); if (S->Bluetooth) S->Bluetooth->Close();
    { std::lock_guard lock(S->Mutex); if (S->Confirm) S->Confirm->Answer = false; } S->Answered.notify_all();
    for (auto& t : S->Threads) if (t.joinable()) t.join();
    S->Threads.clear(); S->Listener.reset(); S->Responder.reset(); S->Bluetooth.reset();
    if (S->On && remember) { S->On = false; SettingsWrite(); } S->On = false;
    SetStatus("Save Sync is off.");
}
// One background job at a time (pair, sync, search).
template <class F> void Run(F job) {
    if (S->Busy.exchange(true)) return;
    if (S->Worker.joinable()) S->Worker.join();
    S->Worker = std::thread([job] { try { job(); } catch (const std::exception& error) { SetStatus(error.what()); } S->Busy = false; });
}
void Search() {
    Run([] {
        SetStatus("Looking for devices on this Wi-Fi...");
        auto found = Discover(1500);
        std::erase_if(found, [](const Found& f) { return f.Device == S->Local->Self().Id; });
        std::lock_guard lock(S->Mutex);
        for (const auto& f : found) S->Addresses[f.Device] = f.Address;
        S->Nearby = std::move(found);
        S->Status = S->Nearby.empty() ? "No devices found. Turn Save Sync on on the other device, on the same Wi-Fi." : "Found " + std::to_string(S->Nearby.size()) + " device(s).";
    });
}
void PairWith(std::string address) {
    Run([address] {
        SetStatus("Pairing with " + address + "... compare the code on both screens.");
        auto link = ConnectTcp(address);
        const auto device = PairClient(*link, *S->Local, [](const std::string& code, const std::string& peer) { return AskUser(code, peer, false); });
        link->Close();
        { std::lock_guard lock(S->Mutex); S->Addresses[device.Id] = address; }
        SetStatus("Paired with " + device.Name + ".");
    });
}
void SyncWith(std::string device) {
    Run([device] {
        std::string address; { std::lock_guard lock(S->Mutex); if (const auto f = S->Addresses.find(device); f != S->Addresses.end()) address = f->second; }
        if (address.empty()) for (const auto& f : Discover(1500)) if (f.Device == device) address = f.Address;
        if (address.empty()) throw std::runtime_error("That device is not on this Wi-Fi right now. Turn Save Sync on there and try again.");
        SetStatus("Syncing...");
        auto channel = Connect(ConnectTcp(address), *S->Local, device);
        auto report = Sync(channel, *S->Local, S->Apps, SyncOptions());
        channel.Close();
        std::lock_guard lock(S->Mutex);
        S->Addresses[device] = address;
        for (const auto& f : report.Files) if (f.Done) if (auto c = S->Resolve.find(f.Collection); c != S->Resolve.end()) c->second.erase(f.Path);
        S->Status = "Synced with " + (report.PeerName.empty() ? device : report.PeerName) + ": " + std::to_string(report.Pulled) + " received, " + std::to_string(report.Pushed) + " sent, "
            + std::to_string(report.Merged) + " merged, " + std::to_string(report.Conflicts) + " to review.";
        S->Last = std::move(report);
    });
}

// ---- helpy.save-sync service, for other apps ----
int32_t Reply(const Json& value, char* output, uint32_t capacity, uint32_t* size) {
    const auto text = value.dump();
    if (text.size() + 1 > RUNESCHEMA_PLUGIN_MAX_MESSAGE) return RS_PLUGIN_FAILED;
    *size = uint32_t(text.size() + 1);
    if (!output || capacity < *size) return RS_PLUGIN_BUFFER_TOO_SMALL;
    std::memcpy(output, text.c_str(), *size); return RS_PLUGIN_OK;
}
int32_t RS_PLUGIN_CALL Service(void*, const char* input, char* output, uint32_t capacity, uint32_t* size) {
    if (!input || !size || (!output && capacity) || strnlen_s(input, 65537) > 65536) return RS_PLUGIN_INVALID_ARGUMENT;
    *size = 0;
    try {
        const auto request = Json::parse(input);
        const auto op = request.at("Op").get<std::string>();
        if (op == "register") {
            // {"Op":"register","Collection":{"Id":"afk.ledger","Owner":"afk","Title":"AFK Training","Root":"C:\\...","Patterns":["*.json"],"JsonMerge":true}}
            const auto& c = request.at("Collection");
            Collection collection{c.at("Id"), c.at("Owner"), c.at("Title"), fs::u8path(c.at("Root").get<std::string>()), c.value("Patterns", std::vector<std::string>{"*"}), c.value("Recursive", false), c.value("JsonMerge", false)};
            if (!collection.Id.starts_with(collection.Owner + ".") || !collection.Root.is_absolute()) return Reply({{"Ok", false}, {"Message", "Collection ids start with the owner, and roots are absolute"}}, output, capacity, size);
            S->Apps.Register(std::move(collection));
            return Reply({{"Ok", true}}, output, capacity, size);
        }
        if (op == "unregister") { S->Apps.Unregister(request.at("Id").get<std::string>()); return Reply({{"Ok", true}}, output, capacity, size); }
        if (op == "status") {
            std::lock_guard lock(S->Mutex);
            Json devices = Json::array(); for (const auto& d : S->Local->Devices()) devices.push_back({{"Id", d.Id}, {"Name", d.Name}, {"LastSync", d.LastSync}});
            Json collections = Json::array(); for (const auto& c : S->Apps.All()) collections.push_back({{"Id", c.Id}, {"Owner", c.Owner}, {"Title", c.Title}});
            return Reply({{"Ok", true}, {"On", S->On}, {"Device", S->Local->Self().Id}, {"Name", S->Local->Self().Name}, {"Status", S->Status}, {"Devices", devices}, {"Collections", collections},
                {"Last", S->Last ? S->Last->ToJson() : Json(nullptr)}}, output, capacity, size);
        }
        if (op == "sync") { SyncWith(request.at("Device").get<std::string>()); return Reply({{"Ok", true}, {"Started", true}}, output, capacity, size); }
        return RS_PLUGIN_INVALID_ARGUMENT;
    } catch (const std::exception& error) { return Reply({{"Ok", false}, {"Message", std::string(error.what()).substr(0, 300)}}, output, capacity, size); }
}

// ---- The Save Sync page ----
int32_t RS_PLUGIN_CALL Draw(void*, const RuneSchemaNavUiV1* ui) {
    if (!ui || !ui->Text || !ui->Button || !ui->Separator) return RS_PLUGIN_INVALID_ARGUMENT;
    const bool input = ui->StructSize >= offsetof(RuneSchemaNavUiV1, InputText) + sizeof(ui->InputText) && ui->InputText;
    const auto text = [&](const std::string& t) { ui->Text(ui->Context, t.c_str()); };
    const auto button = [&](const std::string& t) { return ui->Button(ui->Context, t.c_str()) != 0; };
    std::string status, bluetooth; std::optional<Pending> confirm; std::vector<Found> nearby; std::optional<Report> last;
    { std::lock_guard lock(S->Mutex); status = S->Status; bluetooth = S->BluetoothStatus; confirm = S->Confirm; nearby = S->Nearby; last = S->Last; }

    text("Keep save files in step across your PCs and phones, over Wi-Fi or Bluetooth.");
    text("This device: " + S->Local->Self().Name + "    " + status);
    if (button(S->On ? "Turn Save Sync off" : "Turn Save Sync on")) { if (S->On) TurnOff(); else TurnOn(); }
    if (S->On && !bluetooth.empty()) text(bluetooth);

    if (confirm) {
        ui->Separator(ui->Context);
        text((confirm->Incoming ? "\"" + confirm->Peer + "\" wants to pair with this device." : "Pairing with \"" + confirm->Peer + "\".") + " Check both screens show the same code:");
        text("        " + confirm->Code.substr(0, 3) + " " + confirm->Code.substr(3));
        if (button("The codes match##pair-yes")) { std::lock_guard lock(S->Mutex); if (S->Confirm) S->Confirm->Answer = true; S->Answered.notify_all(); }
        if (button("Cancel pairing##pair-no")) { std::lock_guard lock(S->Mutex); if (S->Confirm) S->Confirm->Answer = false; S->Answered.notify_all(); }
    }

    ui->Separator(ui->Context);
    text("Paired devices");
    const auto devices = S->Local->Devices();
    if (devices.empty()) text("  None yet. Turn Save Sync on on both devices, then find and pair one below.");
    for (const auto& d : devices) {
        text("  " + d.Name + (d.LastSync ? "" : "  (never synced)"));
        if (button("Sync now##sync-" + d.Id) && !S->Busy) SyncWith(d.Id);
        if (button("Forget##forget-" + d.Id)) S->Local->Forget(d.Id);
    }

    ui->Separator(ui->Context);
    text("Find a device");
    if (button(S->Busy ? "Working...##search" : "Search this Wi-Fi##search") && !S->Busy) Search();
    for (const auto& f : nearby) if (!S->Local->Find(f.Device)) if (button("Pair with " + f.Name + " (" + f.Address + ")##pair-" + f.Device) && !S->Busy) PairWith(f.Address);
    if (input && ui->InputText(ui->Context, "Or type its address and press Enter", S->Address.data(), uint32_t(S->Address.size())) == 1 && S->Address[0] && !S->Busy) PairWith(S->Address.data());
    if (input && ui->InputText(ui->Context, "Name this device (Enter to save)", S->Name.data(), uint32_t(S->Name.size())) == 1 && S->Name[0]) { try { S->Local->Rename(S->Name.data()); } catch (const std::exception& e) { SetStatus(e.what()); } }

    ui->Separator(ui->Context);
    text("What syncs");
    for (const auto& c : S->Apps.All()) text("  " + c.Title + "  (" + c.Owner + ", " + c.Root.string() + ")");

    if (last) {
        ui->Separator(ui->Context);
        text("Last sync with " + (last->PeerName.empty() ? last->Peer : last->PeerName) + " via " + last->Via);
        for (const auto& p : last->Problems) text("  Problem: " + p);
        for (const auto& f : last->Files) {
            text("  " + std::string(Name(f.What)) + "  " + f.Collection + "/" + f.Path + (f.Done ? "" : "  - " + f.Note));
            if (f.What == Action::Conflict && !f.Done) {
                std::string fields; for (const auto& x : f.Fields) fields += (fields.empty() ? "" : ", ") + x;
                if (!fields.empty()) text("     Changed on both: " + fields);
                const auto key = f.Collection + "|" + f.Path;
                if (button("Keep this device's copy##keep-" + key)) { std::lock_guard lock(S->Mutex); S->Resolve[f.Collection][f.Path] = Action::Push; S->Status = "Choice saved. Sync again to apply it."; }
                if (button("Use the other device's copy##take-" + key)) { std::lock_guard lock(S->Mutex); S->Resolve[f.Collection][f.Path] = Action::Pull; S->Status = "Choice saved. Sync again to apply it."; }
            }
        }
        text("Replaced and removed files are kept in " + (S->Local->Root() / "backups").string());
    }
    return RS_PLUGIN_OK;
}
}

extern "C" __declspec(dllexport) const RuneSchemaPluginDescriptor* RS_PLUGIN_CALL RuneSchemaPlugin_Query() noexcept { return &Descriptor; }
extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_Initialize(const RuneSchemaHostApi* host, void** instance) noexcept {
    if (!host || !instance || host->StructSize < offsetof(RuneSchemaHostApi, RegisterNavTab) + sizeof(host->RegisterNavTab) || host->ApiVersion != RUNESCHEMA_PLUGIN_API_VERSION
        || !host->RegisterService || !host->RegisterCapability || !host->CallService || !host->RegisterNavTab) return RS_PLUGIN_INCOMPATIBLE_API;
    *instance = nullptr;
    try {
        char identity[256]{}; uint32_t size = 0;
        if (host->CallService(Descriptor.Id, "helpy.host", "{}", identity, sizeof(identity), &size) != RS_PLUGIN_OK || Json::parse(identity).value("Process", std::string{}) != "Helpy") return RS_PLUGIN_INCOMPATIBLE_API;
        auto state = std::make_unique<State>();
        S = state.get();
        S->Net = std::make_unique<Winsock>();
        // RUNESCHEMA_SAVE_SYNC_ROOT replaces %LOCALAPPDATA%\RSDragonwilds (tests and portable setups).
        wchar_t overrideRoot[MAX_PATH]{};
        const auto data = GetEnvironmentVariableW(L"RUNESCHEMA_SAVE_SYNC_ROOT", overrideRoot, MAX_PATH) ? fs::path(overrideRoot) : LocalAppData() / "RSDragonwilds";
        S->Local = std::make_unique<Store>(data / "RuneSchema" / "helpy" / "save-sync");
        // Helpy's own collection: Steam/Epic character saves. (Game Pass keeps saves in WGS containers; not synced yet.)
        S->Apps.Register({"helpy.characters", "helpy", "Characters (Steam/Epic)", data / "Saved" / "SaveCharacters", {"*.json"}, false, true});
        if (host->RegisterCapability(Descriptor.Id, "helpy.nav-tab") != RS_PLUGIN_OK || host->RegisterCapability(Descriptor.Id, "helpy.save-sync") != RS_PLUGIN_OK) { S = nullptr; return RS_PLUGIN_DUPLICATE; }
        if (host->RegisterService(Descriptor.Id, "helpy.save-sync", Service, nullptr) != RS_PLUGIN_OK) { S = nullptr; return RS_PLUGIN_DUPLICATE; }
        static const RuneSchemaNavTabV1 tab{sizeof(RuneSchemaNavTabV1), Route, "Save Sync", "S", Draw, nullptr,
            "Sync saves between your PCs and phones over Wi-Fi or Bluetooth.", "savesync.png", RS_NAV_ICON_FULL_COLOR, nullptr};
        if (host->RegisterNavTab(Descriptor.Id, &tab) != RS_PLUGIN_OK) { S = nullptr; return RS_PLUGIN_FAILED; }
        const auto settings = S->Local->Root() / "settings.json";
        if (fs::exists(settings) && Json::parse(ReadFile(settings, 64 * 1024)).value("On", false)) TurnOn(false);
        *instance = state.release();
        return RS_PLUGIN_OK;
    } catch (...) { S = nullptr; return RS_PLUGIN_FAILED; }
}
extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_Shutdown(void* instance) noexcept {
    if (!instance) return;
    try {
        TurnOff(false);
        if (S->Worker.joinable()) S->Worker.join();
    } catch (...) {}
    delete static_cast<State*>(instance); S = nullptr;
}
