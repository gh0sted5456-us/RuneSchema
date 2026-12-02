#pragma once
namespace PS::InspectionTools {
    void Tick();
    // Game-thread cleanup; preserves authoring controls and exported files.
    void Reset();
}
