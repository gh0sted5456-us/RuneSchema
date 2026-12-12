#pragma once
#include <string>
#include <string_view>

namespace j4s {
// What one save lane (Steam or Game Pass) armed at start-up. Both lanes report the same three capabilities, built
// on independent hooks, so a game, Windows or UE4SS update that breaks one hook switches off only that capability
// and the start-up line in RuneSchema.log says which.
struct LaneStatus {
    // Supplies the character from RSSaves, keeps XP of unregistered skills out of the load, and makes refused
    // characters recoverable (loadout retry, protected Save Bypass). Hook: the game's OnLoadingComplete UFunction,
    // the same on both lanes. Without it RuneSchema keeps a refused character out of the world.
    bool characterLoad = false;
    // Carries mod sections forward, restores progress after Save Bypass and mirrors worlds. Hooks: Steam's
    // MoveFile/ReplaceFile imports; Game Pass's XGameSave CloseUpdate and SubmitBlobWrite slots.
    bool saveProtection = false;
    // Confirms each save reached disk. Steam: the save-result UFunction and a read-back; Game Pass: the XGameSave
    // commit slots.
    bool receipts = false;
    std::string reason; // why a capability is off; empty when all are on
    bool Complete() const { return characterLoad && saveProtection && receipts; }
};

inline std::string DescribeLane(std::string_view version, std::string_view lane, const LaneStatus& status, bool dedicated=false) {
    const auto on = [](bool value) { return value ? "on" : "OFF"; };
    std::string text = "RSSaves " + std::string(version) + " on the " + std::string(lane) + " lane: character loading " +
        on(status.characterLoad) + ", save protection " + on(status.saveProtection) + ", save receipts " + on(status.receipts) + ".";
    if (!status.characterLoad)
        text += " Refused characters cannot be recovered automatically this session; RuneSchema keeps them out of the world"
                " rather than saving over them.";
    if (!status.reason.empty()) text += " Reason: " + status.reason;
    text += dedicated?" Data: RuneSchema/server/RSSaves":" Data: %LOCALAPPDATA%\\RSDragonwilds\\RuneSchema\\RSSaves";
    return text;
}
}
