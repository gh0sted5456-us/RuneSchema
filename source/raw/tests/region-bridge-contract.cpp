#include "Core/FogPolygonTriangulator.h"
#include "Core/MapProjection.h"
#include "MapAreas.h"
#include <nlohmann/json.hpp>

#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string ReadAllText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    assert(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

double TriangleAreaAbs(const RuneSchema::RegionBridge::FogMath::Triangle2D& t) {
    return 0.5 * std::abs(RuneSchema::RegionBridge::FogMath::Cross2D(t[0], t[1], t[2]));
}

} // namespace

int main(int argc, char** argv) {
    assert(argc >= 5);
    const std::filesystem::path runtimeCppPath = argv[1];
    const std::filesystem::path runtimeHeaderPath = argv[2];
    const std::filesystem::path receiptPath = argv[3];
    const std::filesystem::path pakDirPath = argv[4];

    const std::string runtimeSrc = ReadAllText(runtimeCppPath);
    const std::string runtimeHdr = ReadAllText(runtimeHeaderPath);

    // 1. Zero-EngineTick & zero-BeginPlay/EndPlay contract: lean cooked-pak region mount glue.
    assert(runtimeSrc.find("RegisterEngineTickPostCallback") == std::string::npos);
    assert(runtimeSrc.find("RegisterEngineTickPreCallback") == std::string::npos);
    assert(runtimeSrc.find("RegisterBeginPlayPostCallback") == std::string::npos);
    assert(runtimeSrc.find("RegisterEndPlayPreCallback") == std::string::npos);
    assert(runtimeSrc.find("RegisterProcessEventPreCallback") == std::string::npos);
    assert(runtimeSrc.find("TickGroundSafety") == std::string::npos);
    assert(runtimeSrc.find("TickMainlandCellEdits") == std::string::npos);
    assert(runtimeSrc.find("BP_RegionBridgeCoordinator") != std::string::npos);
    assert(runtimeSrc.find("RS_BindLevelStreaming") != std::string::npos);
    assert(runtimeHdr.find("m_inInternalDispatch") != std::string::npos);
    assert(runtimeHdr.find("m_syncTimerArmed") != std::string::npos);
    assert(runtimeSrc.find("if (m_inInternalDispatch || m_spawningInternalActor || m_inCoordinatorCallback) return;") != std::string::npos);

    // 2. Cooked-pak mount & native registration invariants:
    //    - Mounts cooked .umaps at normal background priority (0), never preempting vanilla World Partition
    //    - Adopts cooked AMapRegion actors and registers with WorldMapSubsystem
    //    - Enrolls weather + utility magic tags and ensures global CellBuildingManager for far regions
    assert(runtimeSrc.find("MountPakLevels") != std::string::npos);
    assert(runtimeSrc.find("AdoptCookedMapRegions") != std::string::npos);
    assert(runtimeSrc.find("EnrollWeatherTags") != std::string::npos);
    assert(runtimeSrc.find("EnrollUtilityMagicTags") != std::string::npos);
    assert(runtimeSrc.find("EnsureGlobalBuildingCell") != std::string::npos);
    assert(runtimeSrc.find("SyncMapLayers") != std::string::npos);
    assert(runtimeSrc.find("SetPriority\")).Int32(TEXT(\"NewPriority\"), 0)") != std::string::npos);

    // 3. NativePak + top-level Level/Origin shorthand contract in MapAreas.h
    {
        const nlohmann::json nativePakDoc = {
            {"Id", "ScorchedIsle"},
            {"Title", "Scorched Isle"},
            {"NativePak", true},
            {"Level", "/Game/Mods/MyRegionMod/L_ScorchedIsle"},
            {"Origin", {250000.0, -150000.0, 0.0}},
            {"Min", {200000.0, -200000.0}},
            {"Max", {300000.0, -100000.0}},
            {"RegionTag", "Location.Region.ScorchedIsle"}
        };
        const auto area = PS::MapAreas::ParseArea(nativePakDoc, "MyRegionMod");
        assert(area.NativePak);
        assert(!area.SpawnNativeRegion);
        assert(area.Mainland.has_value());
        assert(area.Mainland->Level == "/Game/Mods/MyRegionMod/L_ScorchedIsle");
        assert(area.Mainland->Origin[0] == 250000.0 && area.Mainland->Origin[1] == -150000.0);
        assert(area.RegionBridge.WeatherEnabled);
        assert(area.RegionBridge.UtilityMagicEnabled);
        assert(!area.RegionBridge.NavMeshEnabled);
        assert(!area.RegionBridge.GroundSafetyEnabled);
        const auto rt = PS::MapAreas::ToJson(area);
        assert(rt.value("NativePak", false) == true);
        assert(rt.value("SpawnNativeRegion", true) == false);
    }

    // 4. Cooked pak & CONTENT-RECEIPT.json verification
    const auto receipt = nlohmann::json::parse(ReadAllText(receiptPath));
    assert(receipt.at("Plugin").get<std::string>() == "RuneSchema.RegionBridge");
    const auto pkgs = receipt.at("Packages").get<std::vector<std::string>>();
    bool hasVol = false, hasCoord = false;
    for (const auto& pkg : pkgs) {
        if (pkg == "/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume") hasVol = true;
        if (pkg == "/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator") hasCoord = true;
    }
    assert(hasVol && hasCoord);

    for (const auto& container : receipt.at("Containers")) {
        const auto file = pakDirPath / container.at("Name").get<std::string>();
        assert(std::filesystem::exists(file));
        assert(std::filesystem::file_size(file) == container.at("Bytes").get<std::uintmax_t>());
    }

    // 5. FogMath triangulation & UV alignment verification (convex + concave L-shape + collinear/duplicate cleanup)
    using namespace RuneSchema::RegionBridge::FogMath;

    // Convex rectangle [100..500] x [200..400] -> area = 400 * 200 = 80,000
    const std::vector<Point2D> rect = {
        {100.0, 200.0}, {300.0, 200.0}, {500.0, 200.0}, // collinear midpoint
        {500.0, 400.0}, {100.0, 400.0}, {100.0, 200.0}  // duplicate closing vertex
    };
    const auto rectTris = TriangulatePolygon2D(rect);
    assert(rectTris.size() == 2);
    double rectArea = 0.0;
    for (const auto& t : rectTris) rectArea += TriangleAreaAbs(t);
    assert(std::abs(rectArea - 80000.0) < 1e-3);

    // Concave L-shape (clockwise winding):
    // (0,0) -> (0,100) -> (100,100) -> (100,60) -> (40,60) -> (40,0)
    // Area = 40*100 + 60*40 = 4000 + 2400 = 6400
    const std::vector<Point2D> concaveL = {
        {0.0, 0.0}, {0.0, 100.0}, {100.0, 100.0},
        {100.0, 60.0}, {40.0, 60.0}, {40.0, 0.0}
    };
    const auto lTris = TriangulatePolygon2D(concaveL);
    assert(lTris.size() == 4);
    double lArea = 0.0;
    for (const auto& t : lTris) {
        lArea += TriangleAreaAbs(t);
        // Centroid of every ear must NOT lie in the cutout notch (x > 45 && y < 55)
        const double cx = (t[0].first + t[1].first + t[2].first) / 3.0;
        const double cy = (t[0].second + t[1].second + t[2].second) / 3.0;
        assert(!(cx > 45.0 && cy < 55.0));
    }
    assert(std::abs(lArea - 6400.0) < 1e-3);

    // WorldToBoundsUV must match PS::MapProjection::Projection::ToUV for standard Ashenfall axes Right=(1,0), Up=(0,-1)
    const PS::MapProjection::Projection proj{
        {198000.0, 91450.0}, {1.0, 0.0}, {0.0, -1.0}, 210000.0, 210000.0, -90000.0, 90000.0
    };
    assert(proj.Valid());
    const auto pUv = proj.ToUV({18672.0, 224160.0});
    const auto fUv = WorldToBoundsUV(18672.0, 224160.0, -12000.0, -118550.0, 408000.0, 301450.0);
    assert(std::abs(pUv.X - fUv.first) < 1e-9);
    assert(std::abs(pUv.Y - fUv.second) < 1e-9);

    return 0;
}
