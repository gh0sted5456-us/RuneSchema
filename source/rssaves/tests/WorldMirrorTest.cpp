#include "RSSavesWorldStore.h"
#include "AsyncSaveWork.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace W = PS::RSSavesWorldStore;

static int checks = 0;
static void Need(bool ok, const char* msg) {
    ++checks;
    if (!ok) throw std::runtime_error(msg);
}

static std::string MakeSpudWorld(std::string_view tagPayload) {
    std::string out = "SAVE";
    const std::uint32_t len = static_cast<std::uint32_t>(tagPayload.size());
    out.push_back(static_cast<char>(len & 0xFF));
    out.push_back(static_cast<char>((len >> 8) & 0xFF));
    out.push_back(static_cast<char>((len >> 16) & 0xFF));
    out.push_back(static_cast<char>((len >> 24) & 0xFF));
    out.append(tagPayload);
    return out;
}

int main(int argc, char** argv) {
    try {
        const fs::path base = argc >= 2 ? fs::path(argv[1]) : fs::temp_directory_path() / L"rssaves-world-mirror-test";
        std::error_code ec;
        fs::remove_all(base, ec);
        const fs::path root = base / L"worlds";

        // 1. Slot validation & sanitization
        Need(W::ValidSlot("MyWorld"), "valid slot rejected");
        Need(W::ValidSlot("World #2; New"), "valid spaced slot rejected");
        Need(!W::ValidSlot(""), "empty slot accepted");
        Need(!W::ValidSlot("EnhancedInputUserSettings"), "settings sav accepted as world");
        Need(!W::ValidSlot("../evil"), "traversal slot accepted");
        Need(W::SanitizeSlot("My/World:1") == "My_World_1", "slot sanitize mismatch");

        // 2. SPUD validation rejects corrupt/truncated payloads
        bool rejected = false;
        try { W::ValidateSpudArchive("NOT_SAVE"); } catch (...) { rejected = true; }
        Need(rejected, "non-SPUD payload accepted");
        rejected = false;
        try { W::ValidateSpudArchive(MakeSpudWorld("hello") + "extra"); } catch (...) { rejected = true; }
        Need(rejected, "length-mismatched SPUD payload accepted");

        // 3. Pillar A: Mirror + SHA-256 dedup + bounded 5 rolling backups
        const auto v1 = MakeSpudWorld("world-payload-v1");
        const auto m1 = W::MirrorWorld(root, "TestRealm", v1, "Save");
        Need(m1.Mirrored && m1.BackupCreated, "first mirror did not write mirror and backup");
        Need(W::ReadBinary(m1.MirrorFile) == v1, "mirror bytes mismatch");

        // Exact duplicate does not create a redundant backup
        const auto m1dup = W::MirrorWorld(root, "TestRealm", v1, "Load");
        Need(!m1dup.Mirrored && !m1dup.BackupCreated, "duplicate mirror created redundant copy");

        // Write 6 more distinct versions -> rolling backup directory stays capped at 5
        for (int i = 2; i <= 7; ++i) {
            const auto vi = MakeSpudWorld("world-payload-v" + std::to_string(i));
            const auto mi = W::MirrorWorld(root, "TestRealm", vi, "Save");
            Need(mi.Mirrored && mi.BackupCreated, "new version did not mirror/backup");
        }
        auto listed = W::ListWorlds(root);
        Need(listed.size() == 1 && listed[0].Slot == "TestRealm", "ListWorlds did not find mirrored world");
        Need(listed[0].Backups.size() == 5, "rolling backups were not capped at 5");

        // 4. Pillar B: Kept removed buildings sidecar + JSON round-trip
        const std::vector<W::KeptBuilding> pieces = {
            {42, "mod-forge-piece", {0x01, 0x02, 0x03, 0xFE, 0xFF}},
            {99, "mod-wall-piece", {0xAA, 0xBB, 0xCC}}
        };
        const auto json = W::SerializeKeptBuildingsJson(pieces);
        const auto parsedJson = W::ParseKeptBuildingsJson(json);
        Need(parsedJson.size() == 2 && parsedJson[0].Id == 42 && parsedJson[0].RawBytes == pieces[0].RawBytes,
            "kept buildings JSON round-trip mismatch");

        Need(W::KeepBuildings(root, "TestRealm", pieces) == 2, "KeepBuildings did not store both pieces");
        Need(W::KeepBuildings(root, "TestRealm", pieces) == 0, "KeepBuildings duplicated existing pieces");
        const auto readBack = W::ReadKeptBuildings(root, "TestRealm");
        Need(readBack.size() == 2 && readBack[1].Id == 99 && readBack[1].PersistenceId == "mod-wall-piece",
            "ReadKeptBuildings mismatch");
        listed = W::ListWorlds(root);
        Need(listed[0].KeptBuildings == 2, "ListWorlds kept buildings count mismatch");
        W::WriteKeptBuildings(root, "TestRealm", {});
        Need(W::ReadKeptBuildings(root, "TestRealm").empty(), "clearing kept buildings did not remove sidecar");

        // 5. Pillar C: One-shot queued world import (Game Pass / Steam) + offline Steam SaveGames import
        const auto importedPayload = MakeSpudWorld("steam-to-gamepass-world-data");
        const fs::path sourceSav = base / L"SteamSource.sav";
        W::WriteAtomicVerified(sourceSav, importedPayload);

        // Must refuse while game is running
        rejected = false;
        try { (void)W::QueueWorldImport(root, "TargetGP", sourceSav, [] { return false; }); }
        catch (...) { rejected = true; }
        Need(rejected, "QueueWorldImport allowed queueing while game running");

        const auto queuedPath = W::QueueWorldImport(root, "TargetGP", sourceSav, [] { return true; });
        Need(fs::is_regular_file(queuedPath), "queued import file missing");

        const auto priorGP = MakeSpudWorld("existing-gamepass-world");
        std::string appliedBytes;
        const bool applied = W::ApplyQueuedWorldImport(root, "TargetGP", priorGP,
            [&](const std::string& bytes) { appliedBytes = bytes; });
        Need(applied && appliedBytes == importedPayload, "ApplyQueuedWorldImport did not supply imported bytes");
        // Second call must be a strict one-shot no-op
        const bool appliedAgain = W::ApplyQueuedWorldImport(root, "TargetGP", appliedBytes,
            [&](const std::string&) { throw std::runtime_error("should not replay"); });
        Need(!appliedAgain, "queued world import replayed twice");
        // Prior Game Pass payload must have been backed up!
        const auto gpListed = W::ListWorlds(root);
        bool foundGP = false;
        for (const auto& w : gpListed) {
            if (w.Slot == "TargetGP") {
                foundGP = true;
                Need(w.Backups.size() >= 2, "prior Game Pass world was not backed up before import");
            }
        }
        Need(foundGP, "TargetGP not present in ListWorlds after import");

        // Offline Steam SaveGames import
        const fs::path steamDir = base / L"SaveGames";
        const auto existingSteam = MakeSpudWorld("old-steam-world");
        W::WriteAtomicVerified(steamDir / L"SteamSlot.sav", existingSteam);
        const auto importedSteamPath = W::ImportWorldToLocalSaveGames(root, sourceSav, steamDir, "SteamSlot", [] { return true; });
        Need(W::ReadBinary(importedSteamPath) == importedPayload, "ImportWorldToLocalSaveGames did not write imported bytes");

        // 6. AsyncSaveWorker: strict FIFO character ordering, world slot coalescing, and clean flush/stop
        {
            saves::native::AsyncSaveWorker worker;
            std::mutex orderMutex;
            std::vector<int> order;
            std::atomic<int> worldRuns{0};
            std::atomic<int> lastWorldVersion{0};
            std::atomic<bool> gateOpen{false};
            worker.EnqueueCharacter([&] {
                while (!gateOpen.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                std::lock_guard lk(orderMutex);
                order.push_back(1);
            });
            for (int i = 2; i <= 5; ++i) {
                worker.EnqueueCharacter([&, i] {
                    std::lock_guard lk(orderMutex);
                    order.push_back(i);
                });
            }
            // Enqueue 4 world updates for the same slot while worker is blocked -> must coalesce to v4 only
            for (int v = 1; v <= 4; ++v) {
                worker.EnqueueWorld("CoalescedRealm", [&, v] {
                    ++worldRuns;
                    lastWorldVersion.store(v, std::memory_order_release);
                });
            }
            gateOpen.store(true, std::memory_order_release);
            worker.FlushCharacter();
            {
                std::lock_guard lk(orderMutex);
                Need(order == std::vector<int>({1, 2, 3, 4, 5}), "AsyncSaveWorker character tasks did not preserve FIFO order");
            }
            worker.FlushAndStop();
            Need(worldRuns.load() == 1 && lastWorldVersion.load() == 4,
                 "AsyncSaveWorker did not coalesce repeated world mirror tasks for the same slot");
        }

        fs::remove_all(base, ec);
        std::cout << checks << " RSSaves world mirror/kept-buildings/import checks passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
