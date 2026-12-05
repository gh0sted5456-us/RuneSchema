#include "Core/SaveSync/SaveSyncPhoneRelay.h"
#include <cassert>
#include <cstdio>
#include <thread>
using namespace PS::SaveSync;

namespace {
fs::path Temp(const char* name) {
    wchar_t buffer[MAX_PATH]{}; GetTempPathW(MAX_PATH, buffer);
    auto dir = fs::path(buffer) / (std::wstring(L"helpy-save-sync-test-") + std::to_wstring(GetCurrentProcessId())) / name;
    std::error_code ec; fs::remove_all(dir, ec); fs::create_directories(dir); return dir;
}
void Put(const fs::path& file, const std::string& text) { WriteAtomic(file, text); }
std::string Get(const fs::path& file) { return ReadFile(file); }
template <class F> bool Throws(F f) { try { f(); } catch (const std::exception&) { return true; } return false; }

struct DeviceUnderTest {
    Store State; Collections Apps; Collection Characters;
    DeviceUnderTest(const char* name)
        : State(Temp((std::string(name) + "-state").c_str())), Characters{"helpy.characters", "helpy", "Characters", Temp((std::string(name) + "-saves").c_str()), {"*.json"}, false, true} {
        State.Rename(name); Apps.Register(Characters);
    }
    fs::path File(const char* n) const { return Characters.Root / n; }
};
const ConfirmCode Yes = [](const std::string& code, const std::string&) { return code.size() == 6; };

// Pairs a with b over a fresh loopback.
void PairOver(DeviceUnderTest& a, DeviceUnderTest& b, ConfirmCode clientSays = Yes, ConfirmCode hostSays = Yes) {
    auto [client, host] = Loopback::Pair();
    std::string hostCode, clientCode; std::exception_ptr hostError;
    std::thread server([&, host = host] { try { (void)Accept(host, b.State, [&](const std::string& c, const std::string& n) { hostCode = c; return hostSays(c, n); }); } catch (...) { hostError = std::current_exception(); } host->Close(); });
    try { PairClient(*client, a.State, [&](const std::string& c, const std::string& n) { clientCode = c; return clientSays(c, n); }); } catch (...) { client->Close(); server.join(); throw; }
    server.join();
    if (hostError) std::rethrow_exception(hostError);
    assert(hostCode == clientCode && hostCode.size() == 6);
}
Report SyncOver(DeviceUnderTest& a, DeviceUnderTest& b, const Options& clientOptions = {}, const Options& hostOptions = {}) {
    auto [client, host] = Loopback::Pair();
    std::thread server([&, host = host] { try { if (auto ch = Accept(host, b.State, Yes)) Serve(*ch, b.State, b.Apps, hostOptions); } catch (...) {} host->Close(); });
    Report report;
    try { auto channel = Connect(client, a.State, b.State.Self().Id); report = Sync(channel, a.State, a.Apps, clientOptions); } catch (...) { client->Close(); server.join(); throw; }
    server.join();
    return report;
}
}

int Run() {
    // --- Crypto ---
    // RFC 5869 test case 1.
    assert(Crypto::Hex(Crypto::Hkdf(std::string(22, '\x0b'), Crypto::Unhex("000102030405060708090a0b0c"), Crypto::Unhex("f0f1f2f3f4f5f6f7f8f9"), 42))
        == "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865");
    assert(Crypto::Hex(Crypto::Sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    {
        const auto key = Crypto::Random(32), nonce = Crypto::Random(12);
        const auto sealed = Crypto::Seal(key, nonce, "save data", "HSS1");
        assert(Crypto::Open(key, nonce, sealed, "HSS1") == "save data");
        auto tampered = sealed; tampered[0] ^= 1;
        assert(Throws([&] { (void)Crypto::Open(key, nonce, tampered, "HSS1"); }));
        assert(Throws([&] { (void)Crypto::Open(key, nonce, sealed, "other"); }));
        assert(Crypto::Open(key, nonce, Crypto::Seal(key, nonce, ""), "") == "");
        Crypto::Ecdh a, b; assert(a.Shared(b.Public()) == b.Shared(a.Public()) && a.Public().size() == 64);
        assert(Crypto::Protect(Crypto::Protect("secret"), true) == "secret");
        assert(Unbase64(Base64("")) == "" && Unbase64(Base64("a")) == "a" && Unbase64(Base64("ab")) == "ab" && Unbase64(Base64(std::string("\0\xff\x10", 3))) == std::string("\0\xff\x10", 3));
    }
    // --- Paths and globs ---
    assert(SafeRelative("A1B2.json") && SafeRelative("sub/file.json") && !SafeRelative("../x") && !SafeRelative("/x") && !SafeRelative("C:x") && !SafeRelative("a\\b") && !SafeRelative("a/./b") && !SafeRelative("x.json:ads"));
    assert(Glob("*.json", "ABC.JSON") && !Glob("*.json", "abc.json.bak") && Glob("slot?.sav", "slot1.sav"));

    // --- Compare: three-way decisions ---
    const Entry e1{1, std::string(64, '1')}, e2{1, std::string(64, '2')}, e3{1, std::string(64, '3')};
    const auto decide = [](std::optional<Manifest> b, Manifest l, Manifest r, bool json = false) { return Compare(b, l, r, json).at(0).What; };
    assert(decide(Manifest{{"f", e1}}, {{"f", e1}}, {{"f", e2}}) == Action::Pull);
    assert(decide(Manifest{{"f", e1}}, {{"f", e2}}, {{"f", e1}}) == Action::Push);
    assert(decide(Manifest{{"f", e1}}, {{"f", e2}}, {{"f", e3}}) == Action::Conflict);
    assert(decide(Manifest{{"f", e1}}, {{"f", e2}}, {{"f", e3}}, true) == Action::Merge);
    assert(decide(Manifest{{"f", e1}}, {{"f", e1}}, {}) == Action::DeleteLocal);
    assert(decide(Manifest{{"f", e1}}, {}, {{"f", e1}}) == Action::DeleteRemote);
    assert(decide(Manifest{{"f", e1}}, {{"f", e2}}, {}) == Action::Conflict); // Edited here, deleted there: keep the edit.
    assert(decide(std::nullopt, {{"f", e1}}, {}) == Action::Push && decide(std::nullopt, {}, {{"f", e1}}) == Action::Pull);
    assert(decide(std::nullopt, {{"f", e1}}, {{"f", e2}}) == Action::Conflict); // Never overwrite without a common ancestor.
    assert(decide(Manifest{}, {{"f", e2}}, {{"f", e2}}) == Action::Same);

    // --- JSON merge ---
    {
        const auto merged = MergeText(R"({"Name":"A","XP":{"Mining":10,"Fishing":5},"Inv":[1]})", R"({"Name":"A","XP":{"Mining":20,"Fishing":5},"Inv":[1]})", R"({"Name":"A","XP":{"Mining":10,"Fishing":9},"Inv":[1,2]})");
        assert(merged.Clean);
        const auto j = Json::parse(merged.Text);
        assert(j["XP"]["Mining"] == 20 && j["XP"]["Fishing"] == 9 && j["Inv"] == Json::array({1, 2}));
        const auto clash = MergeText(R"({"XP":{"Mining":10}})", R"({"XP":{"Mining":20}})", R"({"XP":{"Mining":30}})");
        assert(!clash.Clean && clash.Conflicts == std::vector<std::string>{"/XP/Mining"});
        const auto removed = MergeText(R"({"a":1,"b":2})", R"({"a":1})", R"({"a":1,"b":2,"c":3})");
        assert(removed.Clean && Json::parse(removed.Text) == Json::parse(R"({"a":1,"c":3})"));
        assert(!MergeText("{}", "not json", "{}").Clean);
    }

    // --- Pairing ---
    DeviceUnderTest pc("Desk PC"), laptop("Laptop"), phone("Phone");
    assert(pc.State.Self().Id != laptop.State.Self().Id);
    assert(Throws([&] { PairOver(pc, laptop, Yes, [](const std::string&, const std::string&) { return false; }); })); // The host user said no.
    assert(!pc.State.Find(laptop.State.Self().Id) && !laptop.State.Find(pc.State.Self().Id));
    // Unpaired devices cannot open a session.
    assert(Throws([&] { SyncOver(pc, laptop); }));
    PairOver(pc, laptop); PairOver(pc, phone);
    assert(pc.State.Find(laptop.State.Self().Id)->Key == laptop.State.Find(pc.State.Self().Id)->Key);
    assert(pc.State.Devices().size() == 2);
    // Keys survive a restart (DPAPI round trip).
    { Store again(pc.State.Root()); assert(again.Devices().size() == 2 && again.Self().Id == pc.State.Self().Id); }

    // --- First sync: each side gets the other's new files ---
    Put(pc.File("AAAA.json"), R"({"Name":"Rune","XP":{"Mining":10,"Fishing":5}})");
    Put(laptop.File("BBBB.json"), R"({"Name":"Pike","XP":{}})");
    auto r = SyncOver(pc, laptop);
    assert(r.Problems.empty() && r.Pushed == 1 && r.Pulled == 1 && r.Conflicts == 0);
    assert(Get(laptop.File("AAAA.json")) == Get(pc.File("AAAA.json")) && Get(pc.File("BBBB.json")) == Get(laptop.File("BBBB.json")));
    r = SyncOver(pc, laptop); assert(r.Pushed + r.Pulled + r.Merged + r.Conflicts + r.Deleted == 0);

    // --- An edit on one side is pulled, with a backup of what it replaced ---
    Put(laptop.File("AAAA.json"), R"({"Name":"Rune","XP":{"Mining":12,"Fishing":5}})");
    r = SyncOver(pc, laptop); assert(r.Pulled == 1 && Get(pc.File("AAAA.json")) == Get(laptop.File("AAAA.json")));
    bool backedUp = false; for (const auto& f : fs::recursive_directory_iterator(pc.State.Root() / "backups")) backedUp = backedUp || f.path().filename() == "AAAA.json";
    assert(backedUp);

    // --- Both edit different fields: merged on both devices ---
    Put(pc.File("AAAA.json"), R"({"Name":"Rune","XP":{"Mining":40,"Fishing":5}})");
    Put(laptop.File("AAAA.json"), R"({"Name":"Rune","XP":{"Mining":12,"Fishing":30}})");
    r = SyncOver(pc, laptop);
    assert(r.Merged == 1 && r.Conflicts == 0);
    assert(Get(pc.File("AAAA.json")) == Get(laptop.File("AAAA.json")));
    assert(Json::parse(Get(pc.File("AAAA.json")))["XP"] == Json::parse(R"({"Mining":40,"Fishing":30})"));

    // --- Both edit the same field: conflict, nothing overwritten, theirs kept aside ---
    Put(pc.File("AAAA.json"), R"({"Name":"Rune","XP":{"Mining":50,"Fishing":30}})");
    Put(laptop.File("AAAA.json"), R"({"Name":"Rune","XP":{"Mining":60,"Fishing":30}})");
    r = SyncOver(pc, laptop);
    assert(r.Conflicts == 1 && Json::parse(Get(pc.File("AAAA.json")))["XP"]["Mining"] == 50 && Json::parse(Get(laptop.File("AAAA.json")))["XP"]["Mining"] == 60);
    assert(r.Files.at(0).Fields == std::vector<std::string>{"/XP/Mining"});
    r = SyncOver(pc, laptop); assert(r.Conflicts == 1); // Still waiting for the user.
    // The user keeps the laptop's copy.
    Options takeTheirs; takeTheirs.Resolve["helpy.characters"]["AAAA.json"] = Action::Pull;
    r = SyncOver(pc, laptop, takeTheirs); assert(r.Pulled == 1 && r.Conflicts == 0 && Json::parse(Get(pc.File("AAAA.json")))["XP"]["Mining"] == 60);
    r = SyncOver(pc, laptop); assert(r.Conflicts == 0 && r.Pulled + r.Pushed == 0);

    // --- Deletion propagates (as a backup on the other side) ---
    fs::remove(laptop.File("BBBB.json"));
    r = SyncOver(pc, laptop); assert(r.Deleted == 1 && !fs::exists(pc.File("BBBB.json")));

    // --- The game-running guard blocks writes on the host ---
    Put(pc.File("CCCC.json"), R"({"Name":"New"})");
    Options gameOpen; gameOpen.CanWrite = [](const Collection&) { return false; };
    r = SyncOver(pc, laptop, {}, gameOpen);
    assert(r.Pushed == 0 && !fs::exists(laptop.File("CCCC.json")) && r.Files.at(0).Note.find("Close the game") != std::string::npos);
    r = SyncOver(pc, laptop); assert(r.Pushed == 1 && fs::exists(laptop.File("CCCC.json")));

    // --- Several devices: the phone gets everything the PC has; laptop then learns the phone's edit through the PC ---
    r = SyncOver(pc, phone); assert(r.Pushed == 2 && fs::exists(phone.File("AAAA.json")) && fs::exists(phone.File("CCCC.json")));
    Put(phone.File("CCCC.json"), R"({"Name":"New","XP":{"Agility":3}})");
    r = SyncOver(pc, phone); assert(r.Pulled == 1);
    r = SyncOver(pc, laptop); assert(r.Pushed == 1 && Get(laptop.File("CCCC.json")) == Get(phone.File("CCCC.json")));

    // --- Forgetting a device revokes it ---
    pc.State.Forget(phone.State.Self().Id);
    assert(Throws([&] { SyncOver(phone, pc); }));

    // --- Tampered and replayed frames are rejected ---
    {
        auto [a, b] = Loopback::Pair();
        const auto key1 = Crypto::Random(32), key2 = Crypto::Random(32);
        Channel sender(a, "x", key1, key2), receiver(b, "y", key2, key1);
        sender.Send({{"Op", "one"}});
        assert(receiver.Receive()["Op"] == "one");
        // Replay the same counter by hand.
        std::string head(8, '\0');
        WriteFrame(*a, head + Crypto::Seal(key1, std::string(12, '\0'), Json{{"Op", "one"}}.dump(), Proto));
        assert(Throws([&] { (void)receiver.Receive(); }));
    }

    // --- Same protocol over real TCP on this machine ---
    {
        Winsock ws;
        TcpListener listener(0, true);
        std::thread server([&] { try { auto link = listener.Accept(); if (link) if (auto ch = Accept(link, laptop.State, Yes)) Serve(*ch, laptop.State, laptop.Apps); } catch (...) {} });
        auto link = ConnectTcp("::1", listener.Port());
        assert(link->Describe() == "lan ::1");
        auto channel = Connect(link, pc.State, laptop.State.Self().Id);
        Put(pc.File("DDDD.json"), R"({"Name":"Over TCP"})");
        r = Sync(channel, pc.State, pc.Apps);
        server.join(); listener.Close();
        assert(r.Pushed == 1 && Get(laptop.File("DDDD.json")) == Get(pc.File("DDDD.json")) && r.Via == "lan ::1");
        assert(Throws([] { (void)ConnectTcp("8.8.8.8", 1); })); // Never leaves the local network.

        // --- Zero-telemetry Phone Relay HTTP round-trip + PIN enforcement ---
        PhoneRelayServer relay(pc.State, pc.Apps, [] { return false; }, 0, true);
        assert(relay.Port() > 0 && relay.Pin().size() == 6);
        auto httpCall = [&](const std::string& reqText) -> std::string {
            auto c = ConnectTcp("::1", relay.Port());
            c->Write(reqText);
            std::string resp;
            char ch = 0;
            try { for (;;) { c->ReadExact(&ch, 1); resp.push_back(ch); } } catch (...) {}
            c->Close();
            return resp;
        };
        const auto unauth = httpCall("GET /api/info HTTP/1.1\r\nHost: localhost\r\n\r\n");
        assert(unauth.find("401 Unauthorized") != std::string::npos);
        const auto appHtml = httpCall("GET / HTTP/1.1\r\nHost: localhost\r\n\r\n");
        assert(appHtml.find("200 OK") != std::string::npos && appHtml.find("Zero Data Collected") != std::string::npos);
        const auto authed = httpCall("GET /api/bundle HTTP/1.1\r\nHost: localhost\r\nX-Vault-Pin: " + relay.Pin() + "\r\n\r\n");
        assert(authed.find("200 OK") != std::string::npos && authed.find("runeschema.vaultsync.bundle.v1") != std::string::npos);
        relay.Close();
    }
    std::puts("save-sync ok");
    return 0;
}
int main() {
    try { return Run(); } catch (const std::exception& error) { std::fprintf(stderr, "save-sync failed: %s\n", error.what()); return 1; }
}
