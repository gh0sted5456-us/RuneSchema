#pragma once
#include "Core/FrameRate.h"
#include "Core/ProcessExitFuture.h"
#include <nlohmann/json.hpp>
#include <functional>
#include <future>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace PS::HelpyPerformance {
inline FrameRate Counter;
inline FrameRate::Clock::time_point Next{};
inline double UiFps=0,GameFps=0;
inline PS::ProcessExitFuture<double> Worker;
inline void PollGame(bool enabled,int refreshMs,const std::function<bool(const nlohmann::json&,nlohmann::json&)>& read){
    if(!enabled){Next={};GameFps=0;return;}
    if(Worker.valid()&&Worker.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        try{const double fps=Worker.get();GameFps=(std::isfinite(fps)&&fps>0)?fps:0;}catch(...){GameFps=0;}
    }
    if(Worker.valid())return;
    const auto now=FrameRate::Clock::now();
    const auto interval=std::chrono::milliseconds(std::clamp(refreshMs,500,2000));
    if(now<Next)return;
    Next=now+interval;
    if(!read){GameFps=0;return;}
    // Asynchronous read off the UI thread so pipe contention never stalls rendering.
    Worker=std::async(std::launch::async,[read]() -> double {
        nlohmann::json result;
        try{
            if(read({{"Action","FrameRate"}},result)&&result.value("Available",false)){
                const auto fps=result.value("Fps",0.0);if(std::isfinite(fps)&&fps>0)return fps;
            }
        }catch(...){}
        return 0.0;
    });
}
inline void Poll(bool enabled,int refreshMs,const std::function<bool(const nlohmann::json&,nlohmann::json&)>& read){
    if(!enabled){Counter={};UiFps=0;return;}
    const auto now=FrameRate::Clock::now();
    if(Counter.Active&&now-Counter.Last>std::chrono::seconds(2))UiFps=0;
    if(const auto fps=Counter.Sample(now,std::chrono::milliseconds(std::clamp(refreshMs,500,2000))))UiFps=*fps;
    PollGame(true,refreshMs,read);
}
inline std::string GameLabel(){char text[48];if(GameFps>0)std::snprintf(text,sizeof(text),"Game %.0f FPS",GameFps);else std::snprintf(text,sizeof(text),"Game -- FPS");return text;}
inline std::string Label(bool server){
    char game[32]="--",ui[32]="--",text[96];
    if(GameFps>0)std::snprintf(game,sizeof(game),"%.0f",GameFps);
    if(UiFps>0)std::snprintf(ui,sizeof(ui),"%.0f",UiFps);
    std::snprintf(text,sizeof(text),"%s %s | Helpy %s FPS",server?"Server tick":"Game",game,ui);return text;
}
}
