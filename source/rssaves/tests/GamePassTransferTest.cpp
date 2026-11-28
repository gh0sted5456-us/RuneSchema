#include "GamePassTransfer.h"
#include <iostream>

using namespace saves::native;

namespace {
constexpr std::string_view character = "91b07326715d4489ad62d4ef030360b1";
constexpr std::string_view other = "ec734a85b9504561a4b44721df74228e";
constexpr auto ticket = "4be782f7f26e46e6ba36bbc391cae9cb";

std::string Save(int generation, std::string_view guid, std::string_view name, int progress) {
    return "{\"Version\":86,\"SaveCount\":" + std::to_string(generation) +
        ",\"meta_data\":{\"char_guid\":\"" + std::string(guid) + "\",\"char_name\":\"" +
        std::string(name) + "\"},\"GameProgress\":{\"Inventory\":" + std::to_string(progress) +
        "},\"J4SSaves\":{\"format\":1,\"mods\":{\"test\":{\"color\":\"blue\"}}}}";
}

void Replace(std::string& bytes, std::string_view from, std::string_view to) {
    const auto offset = bytes.find(from);
    Require(offset != bytes.npos, "fixture field missing");
    bytes.replace(offset, from.size(), to);
}
}

int main() try {
    const auto steam = Save(12, character, "Steam", 10);
    const auto xbox = Save(8, character, "Xbox", 4);
    const auto outgoing = Save(9, character, "Xbox", 5);
    const auto differentSlot = Save(9, character, "Other", 5);
    const auto unrelated = Save(9, other, "Xbox", 5);
    const auto newer = Save(13, character, "Xbox", 11);
    GamePassTransfer update(steam, xbox, {});
    Require(!update.Match(outgoing, Inspect(outgoing)), "update started before a verified target read");
    Require(!update.Observe(xbox, Inspect(xbox)), "baseline was reported as the restored save");
    Require(!update.Match(differentSlot, Inspect(differentSlot)) &&
            !update.Match(unrelated, Inspect(unrelated)), "another slot was eligible for the update");
    const auto replacement = update.Match(outgoing, Inspect(outgoing));
    Require(replacement && *replacement == steam, "update did not preserve every Steam byte");
    Require(!update.Observe(steam, Inspect(steam)), "readback was accepted before submission");

    GamePassTransfer committed(steam, xbox, {});
    committed.Observe(xbox, Inspect(xbox));
    Require(static_cast<bool>(committed.Match(outgoing, Inspect(outgoing))), "could not stage the valid update");
    committed.Submitted();
    Require(committed.Observe(steam, Inspect(steam)) && !committed.Observe(steam, Inspect(steam)),
            "committed readback did not produce exactly one confirmation");
    const auto repeated = committed.Match(newer, Inspect(newer));
    Require(repeated && *repeated == steam, "old gameplay could overwrite the staged import");

    GamePassTransfer conflict(steam, xbox, {});
    conflict.Observe(xbox, Inspect(xbox));
    Require(!conflict.Match(newer, Inspect(newer)) && !conflict.Match(outgoing, Inspect(outgoing)),
            "an already newer Xbox save did not disarm the update");

    auto revivalSource = steam;
    Replace(revivalSource, "\"Inventory\":10",
            "\"Inventory\":10,\"Float\":0.5555555820465088,\"LargeInt\":9007199254740993");
    GamePassTransfer revive(revivalSource, {}, ticket);
    auto draft = revive.MarkedRevival();
    Replace(draft, character, other);
    Replace(draft, "\"char_name\":\"Steam\"", "\"char_name\":\"XboxGenerated\"");
    auto changed = draft;
    Replace(changed, "\"Inventory\":10", "\"Inventory\":20");
    Require(!revive.Match(changed, Inspect(changed)) &&
            !revive.Match(Save(12, other, "XboxGenerated", 10), Inspect(Save(12, other, "XboxGenerated", 10))),
            "unrelated or changed native data matched the revival request");
    Replace(draft, "0.5555555820465088", "0.55555558204650879");
    auto changedFloat = draft;
    Replace(changedFloat, "0.55555558204650879", "0.5555555820465089");
    auto changedInteger = draft;
    Replace(changedInteger, "9007199254740993", "9007199254740992");
    Require(!revive.Match(changedFloat, Inspect(changedFloat)) &&
            !revive.Match(changedInteger, Inspect(changedInteger)),
            "revival accepted changed numeric data");
    const auto revived = revive.Match(draft, Inspect(draft));
    Require(revived && *revived == revivalSource && revived->find(ticket) == revived->npos,
            "revival did not restore the original GUID and bytes");
    revive.Submitted();
    Require(revive.Observe(revivalSource, Inspect(revivalSource)),
            "revival readback did not confirm the committed payload");

    GamePassTransfer duplicate(steam, {}, ticket);
    duplicate.Observe(steam, Inspect(steam));
    Require(!duplicate.Match(draft, Inspect(draft)), "revival duplicated a known native GUID");
    std::cout << "Verified update, revival, stale and unrelated slot protection, and exact readback.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
