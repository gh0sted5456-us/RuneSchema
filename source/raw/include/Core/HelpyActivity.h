#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
namespace PS::HelpyActivity {
inline std::atomic<bool> Visible{false};
inline std::atomic<bool> CaptureInput{false};
inline std::atomic<bool> HudCaptureInput{false};
// Steady-clock milliseconds of Helpy.exe's last request over the desktop bridge (0 = none since it connected).
// A visible Helpy polls at least every 10 seconds, so 30 seconds of silence means Helpy.exe is frozen. Its own
// watchdog closes it soon after; until then the player gets movement and look back instead of a locked character.
inline std::atomic<std::uint64_t> DesktopContactMs{0};
inline constexpr std::uint64_t DesktopSilentMs=30000;
inline std::uint64_t NowMs(){return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
inline void NoteDesktopContact(std::uint64_t now=NowMs()){DesktopContactMs.store(now?now:1,std::memory_order_relaxed);}
inline bool DesktopSilent(std::uint64_t now=NowMs()){const auto last=DesktopContactMs.load(std::memory_order_relaxed);return last&&now>last&&now-last>DesktopSilentMs;}
inline bool WantsInputCapture(std::uint64_t now=NowMs()){return HudCaptureInput.load(std::memory_order_relaxed)||(Visible.load(std::memory_order_relaxed)&&CaptureInput.load(std::memory_order_relaxed)&&!DesktopSilent(now));}
struct InputCapture {
    bool Move=false,Look=false;
    bool Applied()const{return Move||Look;}
    void Forget(){Move=Look=false;}
    template<class F> void Update(bool enabled,F apply){
        if(Move!=enabled){apply(true,enabled);Move=enabled;}
        if(Look!=enabled){apply(false,enabled);Look=enabled;}
    }
};
inline bool BackgroundAllowed(bool explicitJob=false){return explicitJob||Visible.load(std::memory_order_relaxed);}
}
