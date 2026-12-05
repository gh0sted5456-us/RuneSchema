#pragma once
#include <cstdint>

namespace PS {
// Decides when Helpy.exe should leave instead of staying frozen. Helpy's window thread can be held by a call that
// never returns; nothing on that thread (the window, its tray icon, its Exit command) can then close Helpy, so the
// desktop host's main thread watches it and exits cleanly when this says so.
//
// "Hung" is Windows' own test (IsHungAppWindow: no message pumping for about 5 seconds). A modal dialog still
// pumps messages and is never hung. The window must stay hung for StallMs without a break before Helpy exits;
// the longest legitimate block is one desktop exchange (HelpyDesktop::ExchangeDeadlineMs, 20 seconds).
class HelpyStallWatch {
public:
    static constexpr uint64_t StallMs=30000;
    // Shutdown runs plugin and window cleanup that can wait on the same stuck work.
    static constexpr uint64_t ShutdownMs=10000;
    enum class Verdict {Responsive,Hung,Exit};
    explicit HelpyStallWatch(uint64_t stallMs=StallMs):Limit(stallMs){}
    // Call regularly with the window's current state. Returns Exit once it has been hung for the whole limit.
    Verdict Update(bool hung,uint64_t nowMs){
        if(!hung){Hanging=false;return Verdict::Responsive;}
        if(!Hanging){Hanging=true;Since=nowMs;}
        return HungForMs(nowMs)>=Limit?Verdict::Exit:Verdict::Hung;
    }
    // A second launch (or an open request from the game) while the window is hung is the player asking for Helpy
    // back; a fresh process is the only way to give it to them.
    static bool ExitOnReopen(bool hung){return hung;}
    uint64_t HungForMs(uint64_t nowMs)const{return Hanging&&nowMs>Since?nowMs-Since:0;}
private:
    uint64_t Limit,Since=0;bool Hanging=false;
};
}
