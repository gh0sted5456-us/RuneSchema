// RuneSchema.RecoveryVault: Unified Helpy Vault workspace + built-in Vault Sync service.
// Helpy's native ImGui host intercepts Route ("RuneSchema.RecoveryVault.vault") and renders
// RecoveryVaultPanel::Render() (Vault & Recovery, Worlds & Backups, Character & Saves, Live Players, Vault Sync),
// while this plugin also hosts the shared "helpy.save-sync" LAN / Bluetooth / Phone Pocket Relay service.
#include "Core/SaveSync/SaveSyncPhoneRelay.h"
#include "Core/HelpyBranding.h"
#include "CrossPlatformSaveConverter.h"
#include "Runtime/RuneSchemaPluginApi.h"
#include <initguid.h>
#include <knownfolders.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#pragma comment(lib, "advapi32.lib")
#include <array>
#include <cstddef>
#include <cstring>
#include <memory>
#include <string>
#include <thread>

namespace {
using namespace PS::SaveSync;

constexpr RuneSchemaPluginDescriptor Descriptor{
    sizeof(RuneSchemaPluginDescriptor), RUNESCHEMA_PLUGIN_API_VERSION,
    "RuneSchema.RecoveryVault", "Vault", PS::HelpyBranding::Version};
constexpr const char* Route = "RuneSchema.RecoveryVault.vault";
constexpr auto ConfirmWindow = std::chrono::minutes(2);

fs::path LocalAppData() {
    PWSTR path = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path))) out = path;
    CoTaskMemFree(path);
    return out;
}

// Writes wait while the game runs: it holds saves in memory and would overwrite a synced file.
bool GameRunning() {
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return true;
    PROCESSENTRY32W entry{sizeof(entry)};
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &entry); ok && !found; ok = Process32NextW(snap, &entry)) {
        std::wstring name = entry.szExeFile;
        for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
        found = name.starts_with(L"rsdragonwilds") || name == L"dominion.exe";
    }
    CloseHandle(snap);
    return found;
}

struct Pending {
    std::string Code, Peer;
    bool Incoming = false;
    std::optional<bool> Answer;
    std::chrono::steady_clock::time_point Asked;
};

struct State {
    const RuneSchemaHostApi* Host = nullptr;
    std::mutex Mutex;
    std::condition_variable Answered;
    std::unique_ptr<Winsock> Net;
    std::unique_ptr<Store> Local;
    Collections Apps;
    fs::path RsSavesRoot;
    bool IsolatedRoot = false;
    bool On = false;
    std::string Status = "Vault Sync is off.", BluetoothStatus;
    std::unique_ptr<TcpListener> Listener;
    std::unique_ptr<DiscoveryResponder> Responder;
    std::unique_ptr<BluetoothListener> Bluetooth;
    std::unique_ptr<PhoneRelayServer> PhoneRelay;
    std::vector<std::thread> Threads;
    std::thread Worker;
    std::atomic<bool> Busy{false};
    std::atomic<int> CachedFirewallAllowed{-1};
    std::vector<std::string> CachedLanAddresses;
    std::chrono::steady_clock::time_point NextLanAddressCheck{};
    std::vector<Found> Nearby;
    std::map<std::string, std::string> Addresses; // device id -> last LAN address
    std::optional<Pending> Confirm;
    std::optional<Report> Last;
    std::map<std::string, std::map<std::string, Action>> Resolve;
    std::array<char, 128> Address{};
    std::array<char, 65> Name{};
};

State* S = nullptr;

void SetStatus(std::string text) {
    std::lock_guard lock(S->Mutex);
    S->Status = std::move(text);
}

// Blocks a network thread until the user answers in Vault > Vault Sync (or two minutes pass).
bool AskUser(const std::string& code, const std::string& peer, bool incoming) {
    std::unique_lock lock(S->Mutex);
    S->Confirm = Pending{code, peer, incoming, std::nullopt, std::chrono::steady_clock::now()};
    const bool answered = S->Answered.wait_for(lock, ConfirmWindow, [] {
        return S->Confirm && S->Confirm->Answer.has_value();
    });
    const bool yes = answered && *S->Confirm->Answer;
    S->Confirm.reset();
    return yes;
}

bool CanWriteCollection(const Collection& c) {
    if (S && S->IsolatedRoot) return true;
    if (c.Id == "helpy.vault" || c.Id == "helpy.vault_icons") return true;
    return !GameRunning();
}

void ExportGamePassForSyncIfEnabled() {
    if (!S || S->IsolatedRoot || S->RsSavesRoot.empty()) return;
    try { PS::CrossPlatformSaveConverter::ExportGamePassSavesForSync(S->RsSavesRoot); }
    catch (...) {}
}

void ApplySyncedToGamePassIfEnabled() {
    if (!S || S->IsolatedRoot || S->RsSavesRoot.empty()) return;
    try { PS::CrossPlatformSaveConverter::ApplySyncedSavesToGamePass(S->RsSavesRoot, [] { return !GameRunning(); }); }
    catch (...) {}
}

bool CheckFirewallRuleInstalled() noexcept {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters\\FirewallPolicy\\FirewallRules",
            0, KEY_READ, &key) != ERROR_SUCCESS || !key) {
        return false;
    }
    bool found = false;
    std::vector<wchar_t> nameBuf(512);
    std::vector<BYTE> dataBuf(4096);
    for (DWORD idx = 0; idx < 16384; ++idx) {
        DWORD nameLen = static_cast<DWORD>(nameBuf.size());
        DWORD type = 0;
        DWORD dataLen = static_cast<DWORD>(dataBuf.size());
        const LSTATUS st = RegEnumValueW(key, idx, nameBuf.data(), &nameLen, nullptr, &type, dataBuf.data(), &dataLen);
        if (st == ERROR_NO_MORE_ITEMS) break;
        if (st == ERROR_MORE_DATA) {
            if (nameLen >= nameBuf.size()) nameBuf.resize(nameLen + 64);
            if (dataLen > dataBuf.size()) dataBuf.resize(dataLen + 256);
            --idx;
            continue;
        }
        if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || dataLen < sizeof(wchar_t)) continue;
        const std::wstring_view val(reinterpret_cast<const wchar_t*>(dataBuf.data()), (dataLen / sizeof(wchar_t)) - 1);
        if (val.find(L"Active=TRUE") == std::wstring_view::npos || val.find(L"Action=Allow") == std::wstring_view::npos)
            continue;
        if (val.find(L"Name=RuneSchema Vault Sync (Local LAN)") != std::wstring_view::npos
            || val.find(L"LPort=47832") != std::wstring_view::npos) {
            found = true;
            break;
        }
    }
    RegCloseKey(key);
    return found;
}

bool AllowLocalLanInFirewallUac(std::string& outMessage) {
    wchar_t sysDir[MAX_PATH]{};
    const UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
    const fs::path cmdExe = (n > 0 && n < MAX_PATH) ? (fs::path(sysDir) / L"cmd.exe") : fs::path(L"C:\\Windows\\System32\\cmd.exe");
    const std::wstring params =
        L"/c netsh advfirewall firewall delete rule name=\"RuneSchema Vault Sync (Local LAN)\" >nul 2>&1"
        L" & netsh advfirewall firewall add rule name=\"RuneSchema Vault Sync (Local LAN)\" dir=in action=allow protocol=TCP localport=47830,47832 remoteip=LocalSubnet,192.168.0.0/16,10.0.0.0/8,172.16.0.0/12 profile=private,public,domain"
        L" & netsh advfirewall firewall add rule name=\"RuneSchema Vault Sync (Local LAN)\" dir=in action=allow protocol=UDP localport=47831 remoteip=LocalSubnet,192.168.0.0/16,10.0.0.0/8,172.16.0.0/12 profile=private,public,domain";

    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = GetActiveWindow();
    sei.lpVerb = L"runas";
    sei.lpFile = cmdExe.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) {
        const DWORD err = GetLastError();
        outMessage = (err == ERROR_CANCELLED)
            ? "Administrator prompt cancelled; Windows Firewall rule was not added."
            : ("Could not launch Windows Firewall setup (Win32 error " + std::to_string(err) + ").");
        return false;
    }
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 15000);
        CloseHandle(sei.hProcess);
    }
    const bool ok = CheckFirewallRuleInstalled();
    outMessage = ok
        ? "Allowed local Wi-Fi & LAN ports (TCP 47830/47832, UDP 47831) in Windows Firewall."
        : "Firewall command finished, but the rule could not be verified yet.";
    return ok;
}

Options SyncOptions() {
    Options o;
    o.CanWrite = [](const Collection& c) { return CanWriteCollection(c); };
    std::lock_guard lock(S->Mutex);
    o.Resolve = S->Resolve;
    return o;
}

void SettingsWrite() {
    WriteAtomic(S->Local->Root() / "settings.json", Json{{"Format", 1}, {"On", S->On}}.dump(2));
}

void Handle(std::shared_ptr<Link> link) {
    try {
        auto channel = Accept(link, *S->Local, [](const std::string& code, const std::string& peer) {
            return AskUser(code, peer, true);
        });
        if (!channel) {
            SetStatus("Paired with a new computer/device.");
            return;
        }
        SetStatus("Syncing with " + (S->Local->Find(channel->Peer()) ? S->Local->Find(channel->Peer())->Name : channel->Peer()) + "...");
        ExportGamePassForSyncIfEnabled();
        Serve(*channel, *S->Local, S->Apps, SyncOptions());
        ApplySyncedToGamePassIfEnabled();
        SetStatus("Synced with " + (S->Local->Find(channel->Peer()) ? S->Local->Find(channel->Peer())->Name : channel->Peer()) + ".");
    } catch (const std::exception& error) {
        SetStatus(std::string("A device could not sync: ") + error.what());
    }
    link->Close();
}

void TurnOn(bool remember = true) {
    if (S->On) return;
    try {
        S->Listener = std::make_unique<TcpListener>(TcpPort);
        S->Responder = std::make_unique<DiscoveryResponder>(S->Local->Self().Id, S->Local->Self().Name, S->Listener->Port());
        S->Threads.emplace_back([] {
            for (;;) {
                std::shared_ptr<Link> link;
                try { link = S->Listener->Accept(); } catch (...) { return; }
                if (link) Handle(link);
            }
        });
        S->Threads.emplace_back([] { S->Responder->Serve(); });
        try {
            S->PhoneRelay = std::make_unique<PhoneRelayServer>(
                *S->Local, S->Apps,
                [] { return !S->IsolatedRoot && GameRunning(); },
                PhoneRelayPort, false,
                [] { ExportGamePassForSyncIfEnabled(); },
                [] { ApplySyncedToGamePassIfEnabled(); });
        } catch (...) {
            try {
                S->PhoneRelay = std::make_unique<PhoneRelayServer>(
                    *S->Local, S->Apps,
                    [] { return !S->IsolatedRoot && GameRunning(); },
                    0, false,
                    [] { ExportGamePassForSyncIfEnabled(); },
                    [] { ApplySyncedToGamePassIfEnabled(); });
            } catch (...) {}
        }
        try {
            S->Bluetooth = std::make_unique<BluetoothListener>(L"Helpy Vault Sync");
            S->Threads.emplace_back([] {
                for (;;) {
                    std::shared_ptr<Link> link;
                    try { link = S->Bluetooth->Accept(); } catch (...) { return; }
                    Handle(link);
                }
            });
            S->BluetoothStatus = "Bluetooth: waiting for paired phones.";
        } catch (const std::exception& error) {
            S->BluetoothStatus = std::string("Bluetooth: ") + error.what();
        }
        S->On = true;
        S->CachedFirewallAllowed.store(-1, std::memory_order_relaxed);
        {
            std::lock_guard lock(S->Mutex);
            S->NextLanAddressCheck = {};
        }
        if (remember) SettingsWrite();
        SetStatus("Vault Sync is on. Other computers and your phone on this LAN can connect.");
    } catch (const std::exception& error) {
        if (S->PhoneRelay) S->PhoneRelay->Close();
        if (S->Listener) S->Listener->Close();
        if (S->Responder) S->Responder->Close();
        for (auto& t : S->Threads) if (t.joinable()) t.join();
        S->Threads.clear();
        S->PhoneRelay.reset();
        S->Listener.reset();
        S->Responder.reset();
        SetStatus(std::string("Vault Sync could not start: ") + error.what());
    }
}

void TurnOff(bool remember = true) {
    if (S->PhoneRelay) S->PhoneRelay->Close();
    if (S->Listener) S->Listener->Close();
    if (S->Responder) S->Responder->Close();
    if (S->Bluetooth) S->Bluetooth->Close();
    {
        std::lock_guard lock(S->Mutex);
        if (S->Confirm) S->Confirm->Answer = false;
    }
    S->Answered.notify_all();
    for (auto& t : S->Threads) if (t.joinable()) t.join();
    S->Threads.clear();
    S->PhoneRelay.reset();
    S->Listener.reset();
    S->Responder.reset();
    S->Bluetooth.reset();
    if (S->On && remember) {
        S->On = false;
        SettingsWrite();
    }
    S->On = false;
    SetStatus("Vault Sync is off.");
}

template <class F>
void Run(F job) {
    if (S->Busy.exchange(true)) return;
    if (S->Worker.joinable()) S->Worker.join();
    S->Worker = std::thread([job] {
        try { job(); } catch (const std::exception& error) { SetStatus(error.what()); }
        S->Busy = false;
    });
}

void Search() {
    Run([] {
        SetStatus("Scanning all local LAN / Wi-Fi interfaces for computers...");
        auto found = Discover(1500);
        std::erase_if(found, [](const Found& f) { return f.Device == S->Local->Self().Id; });
        std::lock_guard lock(S->Mutex);
        for (const auto& f : found) S->Addresses[f.Device] = f.Address;
        S->Nearby = std::move(found);
        S->Status = S->Nearby.empty()
            ? "No other computers found yet. Turn Vault Sync on on the other computer (same LAN / Wi-Fi) or enter its IP."
            : "Found " + std::to_string(S->Nearby.size()) + " computer(s) on your LAN.";
    });
}

void PairWith(std::string address) {
    Run([address] {
        SetStatus("Pairing with " + address + "... compare the 6-digit code on both screens.");
        auto link = ConnectTcp(address);
        const auto device = PairClient(*link, *S->Local, [](const std::string& code, const std::string& peer) {
            return AskUser(code, peer, false);
        });
        link->Close();
        {
            std::lock_guard lock(S->Mutex);
            S->Addresses[device.Id] = address;
        }
        SetStatus("Paired with " + device.Name + ".");
    });
}

void SyncWith(std::string device) {
    Run([device] {
        std::string address;
        {
            std::lock_guard lock(S->Mutex);
            if (const auto f = S->Addresses.find(device); f != S->Addresses.end()) address = f->second;
        }
        if (address.empty()) {
            for (const auto& f : Discover(1500)) {
                if (f.Device == device) address = f.Address;
            }
        }
        if (address.empty()) {
            throw std::runtime_error("That computer is not reachable on the LAN right now. Turn Vault Sync on there and try again.");
        }
        SetStatus("Syncing Vault, Worlds, and Characters...");
        ExportGamePassForSyncIfEnabled();
        auto channel = Connect(ConnectTcp(address), *S->Local, device);
        auto report = Sync(channel, *S->Local, S->Apps, SyncOptions());
        channel.Close();
        ApplySyncedToGamePassIfEnabled();
        std::lock_guard lock(S->Mutex);
        S->Addresses[device] = address;
        for (const auto& f : report.Files) {
            if (f.Done) {
                if (auto c = S->Resolve.find(f.Collection); c != S->Resolve.end()) c->second.erase(f.Path);
            }
        }
        S->Status = "Synced with " + (report.PeerName.empty() ? device : report.PeerName) + ": "
            + std::to_string(report.Pulled) + " received, " + std::to_string(report.Pushed) + " sent, "
            + std::to_string(report.Merged) + " merged, " + std::to_string(report.Conflicts) + " to review.";
        S->Last = std::move(report);
    });
}

// ---- helpy.save-sync service, for Helpy Vault UI and sister apps ----
int32_t Reply(const Json& value, char* output, uint32_t capacity, uint32_t* size) {
    const auto text = value.dump();
    if (text.size() + 1 > RUNESCHEMA_PLUGIN_MAX_MESSAGE) return RS_PLUGIN_FAILED;
    *size = uint32_t(text.size() + 1);
    if (!output || capacity < *size) return RS_PLUGIN_BUFFER_TOO_SMALL;
    std::memcpy(output, text.c_str(), *size);
    return RS_PLUGIN_OK;
}

int32_t RS_PLUGIN_CALL Service(void*, const char* input, char* output, uint32_t capacity, uint32_t* size) {
    if (!input || !size || (!output && capacity) || strnlen_s(input, 65537) > 65536) return RS_PLUGIN_INVALID_ARGUMENT;
    *size = 0;
    try {
        const auto request = Json::parse(input);
        const auto op = request.at("Op").get<std::string>();
        if (op == "register") {
            const auto& c = request.at("Collection");
            Collection collection{
                c.at("Id"), c.at("Owner"), c.at("Title"),
                fs::u8path(c.at("Root").get<std::string>()),
                c.value("Patterns", std::vector<std::string>{"*"}),
                c.value("Recursive", false),
                c.value("JsonMerge", false)
            };
            if (!collection.Id.starts_with(collection.Owner + ".") || !collection.Root.is_absolute()) {
                return Reply({{"Ok", false}, {"Message", "Collection ids start with the owner, and roots are absolute"}}, output, capacity, size);
            }
            S->Apps.Register(std::move(collection));
            return Reply({{"Ok", true}}, output, capacity, size);
        }
        if (op == "unregister") {
            S->Apps.Unregister(request.at("Id").get<std::string>());
            return Reply({{"Ok", true}}, output, capacity, size);
        }
        if (op == "status") {
            int fwState = S->IsolatedRoot ? 1 : S->CachedFirewallAllowed.load(std::memory_order_acquire);
            if (fwState < 0) {
                fwState = CheckFirewallRuleInstalled() ? 1 : 0;
                S->CachedFirewallAllowed.store(fwState, std::memory_order_release);
            }
            const bool firewallAllowed = (fwState != 0);
            const auto now = std::chrono::steady_clock::now();
            bool refreshLan = false;
            {
                std::lock_guard lock(S->Mutex);
                refreshLan = S->CachedLanAddresses.empty() || now >= S->NextLanAddressCheck;
            }
            if (refreshLan) {
                auto freshIps = LocalLanAddresses();
                std::lock_guard lock(S->Mutex);
                S->CachedLanAddresses = std::move(freshIps);
                S->NextLanAddressCheck = now + std::chrono::seconds(10);
            }
            std::lock_guard lock(S->Mutex);
            const auto& lanIps = S->CachedLanAddresses;
            Json devices = Json::array();
            for (const auto& d : S->Local->Devices()) {
                const auto addrIt = S->Addresses.find(d.Id);
                devices.push_back({{"Id", d.Id}, {"Name", d.Name}, {"LastSync", d.LastSync},
                    {"Address", addrIt != S->Addresses.end() ? addrIt->second : std::string{}}});
            }
            Json nearby = Json::array();
            for (const auto& f : S->Nearby) {
                nearby.push_back({{"Device", f.Device}, {"Name", f.Name}, {"Address", f.Address}, {"Port", f.Port},
                    {"Paired", S->Local->Find(f.Device).has_value()}});
            }
            Json collections = Json::array();
            for (const auto& c : S->Apps.All()) {
                collections.push_back({{"Id", c.Id}, {"Owner", c.Owner}, {"Title", c.Title}, {"Root", c.Root.string()}, {"JsonMerge", c.JsonMerge}});
            }
            Json confirmJson = nullptr;
            if (S->Confirm && !S->Confirm->Answer.has_value()) {
                confirmJson = {{"Code", S->Confirm->Code}, {"Peer", S->Confirm->Peer}, {"Incoming", S->Confirm->Incoming}};
            }
            const unsigned short relayPort = S->PhoneRelay ? S->PhoneRelay->Port() : 0;
            const std::string relayPin = S->PhoneRelay ? S->PhoneRelay->CurrentPin() : std::string{};
            const std::string relayHost = !lanIps.empty() ? lanIps.front() : "127.0.0.1";
            const std::string relayUrl = (S->On && relayPort > 0)
                ? ("http://" + relayHost + ":" + std::to_string(relayPort) + "/#pin=" + relayPin)
                : std::string{};
            Json allRelayUrls = Json::array();
            if (S->On && relayPort > 0) {
                for (const auto& ip : lanIps) {
                    allRelayUrls.push_back("http://" + ip + ":" + std::to_string(relayPort) + "/#pin=" + relayPin);
                }
            }
            return Reply({
                {"Ok", true},
                {"On", S->On},
                {"Busy", S->Busy.load()},
                {"FirewallAllowed", firewallAllowed},
                {"Device", S->Local->Self().Id},
                {"Name", S->Local->Self().Name},
                {"Status", S->Status},
                {"BluetoothStatus", S->BluetoothStatus},
                {"LanAddresses", lanIps},
                {"TcpPort", S->Listener ? S->Listener->Port() : TcpPort},
                {"PhoneRelayPort", relayPort},
                {"PhoneRelayPin", relayPin},
                {"PhoneRelayUrl", relayUrl},
                {"AllPhoneRelayUrls", std::move(allRelayUrls)},
                {"BackupsDir", (S->Local->Root() / "backups").string()},
                {"Devices", std::move(devices)},
                {"Nearby", std::move(nearby)},
                {"Confirm", std::move(confirmJson)},
                {"Collections", std::move(collections)},
                {"Last", S->Last ? S->Last->ToJson() : Json(nullptr)}
            }, output, capacity, size);
        }
        if (op == "allow_firewall") {
            std::string msg;
            const bool ok = AllowLocalLanInFirewallUac(msg);
            const bool installed = CheckFirewallRuleInstalled();
            S->CachedFirewallAllowed.store(installed ? 1 : 0, std::memory_order_release);
            SetStatus(msg);
            return Reply({{"Ok", ok}, {"FirewallAllowed", installed}, {"Message", msg}}, output, capacity, size);
        }
        if (op == "toggle") {
            const bool wantOn = request.value("On", !S->On);
            if (wantOn) TurnOn(); else TurnOff();
            return Reply({{"Ok", true}, {"On", S->On}}, output, capacity, size);
        }
        if (op == "search") { Search(); return Reply({{"Ok", true}, {"Started", true}}, output, capacity, size); }
        if (op == "pair") {
            PairWith(request.at("Address").get<std::string>());
            return Reply({{"Ok", true}, {"Started", true}}, output, capacity, size);
        }
        if (op == "confirm") {
            const bool accept = request.value("Accept", false);
            {
                std::lock_guard lock(S->Mutex);
                if (S->Confirm) S->Confirm->Answer = accept;
            }
            S->Answered.notify_all();
            return Reply({{"Ok", true}}, output, capacity, size);
        }
        if (op == "forget") {
            S->Local->Forget(request.at("Device").get<std::string>());
            return Reply({{"Ok", true}}, output, capacity, size);
        }
        if (op == "rename") {
            S->Local->Rename(request.at("Name").get<std::string>());
            if (S->On) { TurnOff(false); TurnOn(false); }
            return Reply({{"Ok", true}, {"Name", S->Local->Self().Name}}, output, capacity, size);
        }
        if (op == "new_pin") {
            if (S->PhoneRelay) S->PhoneRelay->RegeneratePin();
            return Reply({{"Ok", true}, {"Pin", S->PhoneRelay ? S->PhoneRelay->CurrentPin() : std::string{}}}, output, capacity, size);
        }
        if (op == "resolve") {
            const auto col = request.at("Collection").get<std::string>();
            const auto path = request.at("Path").get<std::string>();
            const auto act = request.at("Action").get<std::string>() == "push" ? Action::Push : Action::Pull;
            {
                std::lock_guard lock(S->Mutex);
                S->Resolve[col][path] = act;
                S->Status = "Conflict choice saved. Sync again to apply it.";
            }
            return Reply({{"Ok", true}}, output, capacity, size);
        }
        if (op == "export_bundle") {
            const auto dst = fs::u8path(request.at("File").get<std::string>());
            ExportGamePassForSyncIfEnabled();
            const auto bundle = ExportSaveBundle(*S->Local, S->Apps);
            WriteAtomic(dst, bundle.dump(2));
            SetStatus("Exported Vault Sync bundle to " + dst.filename().string() + ".");
            return Reply({{"Ok", true}, {"File", dst.string()}}, output, capacity, size);
        }
        if (op == "import_bundle") {
            const auto src = fs::u8path(request.at("File").get<std::string>());
            const auto raw = ReadFile(src, MaxRelayHttpBody);
            const auto doc = Json::parse(raw);
            const auto& bundle = doc.contains("Bundle") ? doc["Bundle"] : doc;
            const auto summary = ApplySaveBundle(*S->Local, S->Apps, bundle, [](const Collection& c) { return CanWriteCollection(c); });
            if (summary.Updated > 0 || summary.Merged > 0) ApplySyncedToGamePassIfEnabled();
            SetStatus("Imported bundle: " + std::to_string(summary.Updated) + " updated, " + std::to_string(summary.Merged) + " merged.");
            return Reply({{"Ok", true}, {"Updated", summary.Updated}, {"Merged", summary.Merged}, {"SkippedSame", summary.SkippedSame}}, output, capacity, size);
        }
        if (op == "sync") {
            SyncWith(request.at("Device").get<std::string>());
            return Reply({{"Ok", true}, {"Started", true}}, output, capacity, size);
        }
        return RS_PLUGIN_INVALID_ARGUMENT;
    } catch (const std::exception& error) {
        return Reply({{"Ok", false}, {"Message", std::string(error.what()).substr(0, 300)}}, output, capacity, size);
    }
}

// Fallback RuneSchemaNavUiV1 page (Helpy Desktop intercepts Route into RecoveryVaultPanel)
int32_t RS_PLUGIN_CALL Draw(void*, const RuneSchemaNavUiV1* ui) noexcept {
    if (!ui || ui->StructSize < sizeof(RuneSchemaNavUiV1) || !ui->Text) return RS_PLUGIN_INVALID_ARGUMENT;
    try {
        ui->Text(ui->Context, "Vault & Vault Sync are rendered natively by Helpy's unified Vault workspace.");
        if (!S || !S->Local || !ui->Button || !ui->Separator) return RS_PLUGIN_OK;
        const bool input = ui->StructSize >= offsetof(RuneSchemaNavUiV1, InputText) + sizeof(ui->InputText) && ui->InputText;
        const auto text = [&](const std::string& t) { ui->Text(ui->Context, t.c_str()); };
        const auto button = [&](const std::string& t) { return ui->Button(ui->Context, t.c_str()) != 0; };
        std::string status, bluetooth;
        std::optional<Pending> confirm;
        std::vector<Found> nearby;
        std::optional<Report> last;
        {
            std::lock_guard lock(S->Mutex);
            status = S->Status;
            bluetooth = S->BluetoothStatus;
            confirm = S->Confirm;
            nearby = S->Nearby;
            last = S->Last;
        }
        ui->Separator(ui->Context);
        text("This computer: " + S->Local->Self().Name + "    " + status);
        if (button(S->On ? "Turn Vault Sync off" : "Turn Vault Sync on")) {
            if (S->On) TurnOff(); else TurnOn();
        }
        if (S->On && !bluetooth.empty()) text(bluetooth);
        if (confirm) {
            ui->Separator(ui->Context);
            text((confirm->Incoming ? "\"" + confirm->Peer + "\" wants to pair with this computer." : "Pairing with \"" + confirm->Peer + "\".")
                + " Check both screens show the same code:");
            text("        " + confirm->Code.substr(0, 3) + " " + confirm->Code.substr(3));
            if (button("The codes match##pair-yes")) { std::lock_guard lock(S->Mutex); if (S->Confirm) S->Confirm->Answer = true; S->Answered.notify_all(); }
            if (button("Cancel pairing##pair-no")) { std::lock_guard lock(S->Mutex); if (S->Confirm) S->Confirm->Answer = false; S->Answered.notify_all(); }
        }
        ui->Separator(ui->Context);
        text("Paired computers & devices");
        const auto devices = S->Local->Devices();
        if (devices.empty()) text("  None yet. Turn Vault Sync on on both computers, then scan your LAN below.");
        for (const auto& d : devices) {
            text("  " + d.Name + (d.LastSync ? "" : "  (never synced)"));
            if (button("Sync now##sync-" + d.Id) && !S->Busy) SyncWith(d.Id);
            if (button("Forget##forget-" + d.Id)) S->Local->Forget(d.Id);
        }
        ui->Separator(ui->Context);
        text("Find computers on local LAN");
        if (button(S->Busy ? "Working...##search" : "Scan local LAN##search") && !S->Busy) Search();
        for (const auto& f : nearby) {
            if (!S->Local->Find(f.Device) && button("Pair with " + f.Name + " (" + f.Address + ")##pair-" + f.Device) && !S->Busy)
                PairWith(f.Address);
        }
        if (input && ui->InputText(ui->Context, "Or type LAN IP and press Enter", S->Address.data(), uint32_t(S->Address.size())) == 1 && S->Address[0] && !S->Busy)
            PairWith(S->Address.data());
        if (input && ui->InputText(ui->Context, "Name this computer (Enter to save)", S->Name.data(), uint32_t(S->Name.size())) == 1 && S->Name[0]) {
            try { S->Local->Rename(S->Name.data()); } catch (const std::exception& e) { SetStatus(e.what()); }
        }
        ui->Separator(ui->Context);
        text("What syncs");
        for (const auto& c : S->Apps.All()) text("  " + c.Title + "  (" + c.Owner + ", " + c.Root.string() + ")");
        if (last) {
            ui->Separator(ui->Context);
            text("Last sync with " + (last->PeerName.empty() ? last->Peer : last->PeerName) + " via " + last->Via);
            for (const auto& p : last->Problems) text("  Problem: " + p);
        }
        return RS_PLUGIN_OK;
    } catch (...) {
        return RS_PLUGIN_FAILED;
    }
}
} // namespace

extern "C" __declspec(dllexport) const RuneSchemaPluginDescriptor* RS_PLUGIN_CALL RuneSchemaPlugin_Query() noexcept {
    return &Descriptor;
}

extern "C" __declspec(dllexport) int32_t RS_PLUGIN_CALL RuneSchemaPlugin_Initialize(
    const RuneSchemaHostApi* host, void** instance) noexcept {
    if (!host || !instance || host->StructSize < offsetof(RuneSchemaHostApi, RegisterNavTab) + sizeof(host->RegisterNavTab)
        || host->ApiVersion != RUNESCHEMA_PLUGIN_API_VERSION
        || !host->RegisterService || !host->RegisterCapability || !host->CallService || !host->RegisterNavTab)
        return RS_PLUGIN_INCOMPATIBLE_API;
    *instance = nullptr;
    try {
        char identity[256]{};
        uint32_t size = 0;
        if (host->CallService(Descriptor.Id, "helpy.host", "{}", identity, sizeof(identity), &size) != RS_PLUGIN_OK
            || Json::parse(identity).value("Process", std::string{}) != "Helpy")
            return RS_PLUGIN_INCOMPATIBLE_API;

        auto state = std::make_unique<State>();
        state->Host = host;
        S = state.get();
        S->Net = std::make_unique<Winsock>();

        wchar_t overrideRoot[MAX_PATH]{};
        const bool hasOverride = GetEnvironmentVariableW(L"RUNESCHEMA_SAVE_SYNC_ROOT", overrideRoot, MAX_PATH) > 0;
        S->IsolatedRoot = hasOverride;
        const auto data = hasOverride ? fs::path(overrideRoot) : (PS::ServerPaths::Runtime().empty()?LocalAppData()/"RSDragonwilds":PS::ServerPaths::Project(PS::ServerPaths::Runtime()));
        const auto rsSavesRoot = hasOverride?data/"RuneSchema"/"RSSaves":PS::RSSavesRoot::Root(true);
        const auto syncRoot=hasOverride?data/"RuneSchema"/"helpy"/"save-sync":PS::RuneSchemaData::SharedDirectory("HELPY")/"save-sync";
        S->RsSavesRoot = rsSavesRoot;
        S->Local = std::make_unique<Store>(syncRoot);
        S->Apps.Register({"helpy.vault", "helpy", "Shared Vault & Ledger", rsSavesRoot, {"recovery-vault.json", "recovery-catalog.json", "vault-settings.json"}, false, true});
        S->Apps.Register({"helpy.vault_icons", "helpy", "Vault Offline Icons", rsSavesRoot / "vault-icons", {"*.rsicon"}, false, false});
        S->Apps.Register({"helpy.worlds", "helpy", "Worlds (Steam / Local)", (hasOverride?data/"Saved":PS::RuneSchemaData::GameSavedDirectory()) / "SaveGames", {"*.sav"}, false, false});
        S->Apps.Register({"helpy.portable_worlds", "helpy", "Portable & Game Pass Worlds", rsSavesRoot / "worlds", {"*.sav"}, false, false});
        S->Apps.Register({"helpy.characters", "helpy", "Characters (Steam / Epic)", (hasOverride?data/"Saved":PS::RuneSchemaData::GameSavedDirectory()) / "SaveCharacters", {"*.json"}, false, true});
        S->Apps.Register({"helpy.portable_characters", "helpy", "Portable & Game Pass Characters", rsSavesRoot / "characters", {"*.json"}, false, true});

        if (host->RegisterCapability(Descriptor.Id, "helpy.save-sync") != RS_PLUGIN_OK
            || host->RegisterCapability(Descriptor.Id, "helpy.nav-tab") != RS_PLUGIN_OK) {
            S = nullptr;
            return RS_PLUGIN_DUPLICATE;
        }
        if (host->RegisterService(Descriptor.Id, "helpy.save-sync", Service, nullptr) != RS_PLUGIN_OK) {
            S = nullptr;
            return RS_PLUGIN_DUPLICATE;
        }
        static const RuneSchemaNavTabV1 tab{
            sizeof(RuneSchemaNavTabV1), Route, "Vault", "V", Draw, nullptr,
            "PC-wide Vault, Recovery, Portable Worlds, Save Backups, Character & Save Editor, Live Players, and Vault Sync in one workspace.",
            "vault.png", RS_NAV_ICON_FULL_COLOR, nullptr};
        if (host->RegisterNavTab(Descriptor.Id, &tab) != RS_PLUGIN_OK) {
            S = nullptr;
            return RS_PLUGIN_FAILED;
        }
        const auto settings = S->Local->Root() / "settings.json";
        if (fs::exists(settings) && Json::parse(ReadFile(settings, 64 * 1024)).value("On", false)) TurnOn(false);

        *instance = state.release();
        return RS_PLUGIN_OK;
    } catch (...) {
        S = nullptr;
        return RS_PLUGIN_FAILED;
    }
}

extern "C" __declspec(dllexport) void RS_PLUGIN_CALL RuneSchemaPlugin_Shutdown(void* instance) noexcept {
    if (!instance) return;
    try {
        TurnOff(false);
        if (S && S->Worker.joinable()) S->Worker.join();
    } catch (...) {}
    delete static_cast<State*>(instance);
    S = nullptr;
}
