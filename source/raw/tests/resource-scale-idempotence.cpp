#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

static std::string Read(const char* path) {
    std::ifstream file(path,std::ios::binary);
    if(!file)throw std::runtime_error(std::string("Cannot read ")+path);
    return {std::istreambuf_iterator<char>(file),{}};
}

static void Require(bool value,const char* message) {
    if(!value)throw std::runtime_error(message);
}

int main(int argc,char** argv) {
    if(argc!=4)throw std::runtime_error("spawn loader, spawn tools and header sources required");
    const auto loader=Read(argv[1]);
    const auto tools=Read(argv[2]);
    const auto header=Read(argv[3]);

    Require(loader.find("ESpawnActorScaleMethod::OverrideRootScale")!=std::string::npos,
        "permanent resource creation no longer overrides the root scale");
    Require(tools.find("}, ESpawnActorScaleMethod::OverrideRootScale);")!=std::string::npos,
        "temporary resource creation can multiply with an authored root scale");
    Require(loader.find("ReconcileManagedActorScales(deltaSeconds)")!=std::string::npos,
        "managed actor scales are not reconciled from the engine tick");
    Require(header.find("struct PlayerAdjustmentState {")!=std::string::npos
        && header.find("PS::WeakObjectHandle Pawn;")!=std::string::npos,
        "player scale reconciliation retains a raw pawn across world travel");
    Require(loader.find("auto* pawn = state->Pawn.Get();")!=std::string::npos,
        "player scale reconciliation does not serial-validate its pawn");
    Require(loader.find("/Script/Engine.Controller:K2_GetPawn")!=std::string::npos
        && loader.find("currentPawn.Result<UObject*>() == actor")!=std::string::npos,
        "player scale reconciliation retains unpossessed respawn/reconnect pawns");
    Require(loader.find("m_playerAdjustments.clear();")!=std::string::npos,
        "player scale state is not cleared when the world changes");
    Require(loader.find("current.X() - authored.X()")!=std::string::npos
        && loader.find("actor->SetActorScale3D(authored)")!=std::string::npos,
        "managed actor scale is not restored as an absolute value");
    Require(header.find("m_managedScaleElapsed")!=std::string::npos,
        "managed actor scale reconciliation is not rate limited");
    Require(loader.find("[PLAYER-SCALE][ENFORCED]")!=std::string::npos
        && loader.find("[PLAYER-SCALE][SUMMARY]")!=std::string::npos
        && loader.find("TEXT(\"player-rule\"),")!=std::string::npos
        && loader.find("false, &corrected")!=std::string::npos,
        "player scale drift still emits one line per correction");
    Require(loader.find("&& !spawn.bTimeAllowed")!=std::string::npos,
        "inactive conditional actors are rediscovered by the scale reconciler");
    Require(loader.find("GetActorScale3D() *") == std::string::npos
        && loader.find("GetActorScale3D()*") == std::string::npos,
        "resource scale is compounded from the actor's current scale");
    // Every erase or clear of player rule state first restores RuneSchema's direct writes,
    // so repossession or respawn cannot stack multipliers on an already changed value.
    for (const char* erase : {"state = m_playerAdjustments.erase(state);", "m_playerAdjustments.clear();"}) {
        std::size_t count = 0;
        for (auto at = loader.find(erase); at != std::string::npos; at = loader.find(erase, at + 1), ++count) {
            const auto before = loader.rfind("RestorePlayerAdjustment(", at);
            Require(before != std::string::npos && at - before < 120,
                "player rule state is erased without restoring its baselines");
        }
        Require(count >= 2, "player rule state erase sites moved; update the restore contract");
    }

    std::cout<<"PASS: managed scale is absolute at creation and re-normalized after reload or respawn.\n";
}
