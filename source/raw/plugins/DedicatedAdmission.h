#pragma once
#include <chrono>
#include <string>
#include <vector>
#include <array>
#include <cmath>
#include <algorithm>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace RuneSchema::RegionBridge {
struct AdmissionGate {
    using Clock = std::chrono::steady_clock;
    using Point = std::array<double,3>;
    struct Site { std::string key; Point at; };
    enum class Action { Wait, Release, Expired, Idle };
    std::vector<Site> sites;
    std::string reason;
    size_t cursor=0;
    static constexpr char package[]="/game/mods/outerisles/world/l_gladearchipelago";
    static constexpr const char* expected[]={"GladeArchipelago","OuterIslesCinderfall",
        "OuterIslesSunspire","OuterIslesAmberStrand","OuterIslesWispfen","OuterIslesBriarKey",
        "OuterIslesWindward","OuterIslesReedbank","OuterIslesVeilfall"};
    static bool ValidToken(std::wstring_view token) {
        return token.size()==32 && token.find_first_not_of(L"0123456789abcdef")==token.npos;
    }
    static bool Owner(std::string_view value) {
        constexpr std::string_view required="outerisles";
        return value.size()==required.size() && std::equal(value.begin(),value.end(),required.begin(),
            [](char a,char b){ return (a>='A' && a<='Z'?a-'A'+'a':a)==b; });
    }
    std::wstring eventName;
    static constexpr size_t count=std::size(expected);
    struct Landing {
        Clock::time_point first{};
        bool passed=false, confirmed=false;
        std::string failure;
    };
    std::array<Landing,count> landings{};
    Clock::time_point deadline{}, nextReport{};
    bool configured=false, active=false;
    bool Signal() const {
#ifdef _WIN32
        if (eventName.empty()) return false;
        HANDLE event=OpenEventW(EVENT_MODIFY_STATE|SYNCHRONIZE,FALSE,eventName.c_str());
        if (!event) return false;
        const bool signalled=WaitForSingleObject(event,0)==WAIT_TIMEOUT && SetEvent(event)!=FALSE;
        CloseHandle(event);
        return signalled;
#else
        return false;
#endif
    }
    void ResetChecks() {
        cursor=0;
        landings={};
    }
    void Begin(Clock::time_point now) {
        active=true;
        ResetChecks();
        reason.clear();
        nextReport={};
        deadline=now+std::chrono::seconds(150);
    }
    void Invalidate() { ResetChecks(); sites.clear(); }
    size_t Passed() const {
        return std::count_if(landings.begin(),landings.end(),[](const Landing& l){return l.passed;});
    }
    std::string Progress() const {
        std::string result=std::to_string(Passed())+"/9 passed";
        for(const auto& l:landings) if(!l.failure.empty()) result+=" | "+l.failure;
        return result;
    }
    // A shared stream loss invalidates every result. A local failure affects
    // only this landing. Recheck even successful sites while any is pending.
    Action Step(Clock::time_point now,bool streamReady,const std::string& failure) {
        if (!active) return Action::Idle;
        if (now>=deadline) { active=false; return Action::Expired; }
        if (!streamReady || sites.size()!=count) {
            ResetChecks();
            return Action::Wait;
        }
        auto& site=landings[cursor];
        if (!failure.empty()) {
            site={};
            site.failure=failure;
        } else if (!site.passed) {
            site.first=now;
            site.passed=true;
            site.failure.clear();
        } else {
            site.confirmed=now-site.first>=std::chrono::milliseconds(750);
        }
        // Decide only at a full sweep boundary, after every site has been
        // revisited. Never combine stale successes from disjoint sweeps.
        if (++cursor<count) return Action::Wait;
        cursor=0;
        if (!std::all_of(landings.begin(),landings.end(),[](const Landing& l){return l.confirmed;}))
            return Action::Wait;
        active=false;
        return Action::Release;
    }
    static bool Valid(Point p) {
        return std::all_of(p.begin(),p.end(),[](double v){return std::isfinite(v);});
    }
    static bool Near(Point a,Point b) {
        return Valid(a) && Valid(b) && std::hypot(a[0]-b[0],a[1]-b[1])<=85.0 &&
               std::abs(a[2]-b[2])<=65.0;
    }
};
}
