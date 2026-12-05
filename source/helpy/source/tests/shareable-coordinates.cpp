#include "Core/ShareableCoordinates.h"
#include "Core/MapSpawnRequest.h"
#include "Core/MapParty.h"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void Need(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}
bool Near(double a, double b) { return std::abs(a - b) < 1e-3; }
}

int main() {
    using namespace PS::ShareableCoordinates;
    Parsed p{};

    // 1. Canonical Helpy format
    Need(Parse("X=12450 Y=-38120 Z=4210", p), "parse canonical XYZ");
    Need(Near(p.X, 12450) && Near(p.Y, -38120) && p.Z.has_value() && Near(*p.Z, 4210), "canonical values");
    Need(Format(p.X, p.Y, p.Z) == "X=12450 Y=-38120 Z=4210", "format canonical XYZ");

    // 2. Coalridge handoff format ("X 197950, Y -82800, Z 9104")
    Need(Parse("X 197950, Y -82800, Z 9104", p), "parse Coalridge format");
    Need(Near(p.X, 197950) && Near(p.Y, -82800) && p.Z && Near(*p.Z, 9104), "Coalridge values");

    // 3. Helpy map bar copy with "(ground)" suffix
    Need(Parse("X -797000   Y 688000   Z 1540 (ground)", p), "parse ground suffix");
    Need(Near(p.X, -797000) && Near(p.Y, 688000) && p.Z && Near(*p.Z, 1540), "ground suffix values");

    // 4. Comma / space 2D & 3D tuples and Unreal FVector / JSON / slash command
    Need(Parse("12450, -38120", p) && !p.Z.has_value(), "parse 2D tuple");
    Need(Format(p.X, p.Y, p.Z) == "X=12450 Y=-38120", "format 2D");
    Need(Parse("(X=12450.5,Y=-38120.25,Z=4210.75)", p) && p.Z.has_value(), "parse Unreal FVector");
    Need(Parse(R"({"X":-15000,"Y":22000,"Z":850})", p) && p.Z && Near(*p.Z, 850), "parse JSON");
    Need(Parse("/tp 450000 -620000 15000", p) && Near(p.X, 450000) && Near(p.Y, -620000) && p.Z && Near(*p.Z, 15000), "parse /tp");

    // 5. Rejections
    Need(!Parse("12450", p), "reject single number");
    Need(!Parse("X=99999999 Y=0", p), "reject out of world bounds");
    Need(!Parse("X=100 200", p), "reject mixed labeled and positional");

    // 6. LocalProjection outside mainland map + sky island Z widening
    const auto local = LocalProjection({450000.0, -620000.0}, {}, 150000.0);
    Need(local.Valid() && local.Contains({450000.0, -620000.0}) && local.MaxZ >= 200000.0, "local projection valid and Z-widened");

    // 7. Request builders
    const auto req = PS::MapSpawnRequest::DirectTeleport({450000.0, -620000.0}, 15000.0, "/Game/Controller", 42);
    Need(req.value("Action", std::string{}) == "MapTeleport" && req.value("DirectCoordinates", false), "DirectTeleport payload");

    const nlohmann::json snap = {
        {"CanBuildAndTeleport", true},
        {"PartyTravelVersion", 2},
        {"World", "/Game/Maps/World/L_World.L_World"},
        {"Players", {{{"Path", "/Game/OtherPC"}, {"Guid", "0123456789abcdef0123456789abcdef"}}}}
    };
    const auto partyReq = PS::MapParty::ToDirectCoordinates(snap, "/Game/OtherPC", {450000.0, -620000.0}, 15000.0, 7, 99);
    Need(partyReq.value("PartyPoint", false) && partyReq.value("DirectCoordinates", false), "ToDirectCoordinates payload");

    std::cout << "shareable-coordinates: PASS\n";
    return 0;
}
