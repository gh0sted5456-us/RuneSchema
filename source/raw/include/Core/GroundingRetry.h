#pragma once
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace PS::Grounding {
// Only the missed-event fallback uses this clock. OnCellShown remains immediate.
// Default to an idle retry if no work qualifies. A running scan overrides
// this with zero to continue its bounded slice, or two seconds on completion.
inline bool CellCatchupDue(double& delay, double seconds) noexcept {
    if (!std::isfinite(seconds) || seconds<=0) return false;
    delay -= std::min(1.0,seconds);
    if (delay>0) return false;
    delay=0.5;
    return true;
}

struct SurfacePending final:std::runtime_error {explicit SurfacePending(const std::string& reason="Ground surface is not available yet"):std::runtime_error(reason) {}};
// A missed collision trace is not permission to guess Z. Encounters retain a
// bounded burst; eligible persistent placements keep their slow retry alive
// even when collision becomes ready after the cell's sole shown notification.
struct Retry {
    bool Pending=false,Announced=false;
    unsigned Attempts=0;
    double Wait=0;
    bool Ready()const{return !Pending||(Attempts<8&&Wait<=0);}
    bool PlacementReady()const{return !Pending||Wait<=0;}
    bool Missed(){Pending=true;if(Attempts<1000000)++Attempts;Wait=std::min(30.0,std::ldexp(1.0,std::min(Attempts,5u)));const bool notify=!Announced;Announced=true;return notify;}
    void Advance(double seconds){if(Pending&&std::isfinite(seconds)&&seconds>0)Wait=std::max(0.0,Wait-std::min(seconds,1.0));}
    void CellShown(){if(Pending&&Attempts>=8){Attempts=0;Wait=0;}}
    void Resolved(){Pending=false;Attempts=0;Wait=0;}
};
}
