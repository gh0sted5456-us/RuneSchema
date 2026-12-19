#pragma once
#include "Core/SlowWork.h"
#include "Utility/Config.h"
#include "Utility/Logging.h"
#include <chrono>
#include <utility>

namespace PS::SlowWork {
class Scope {
    Meter& Stats;
    const char* Phase;
    bool Enabled=PS::PerformanceDiagnosticsEnabled();
    std::chrono::steady_clock::time_point Began=Enabled?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
public:
    Scope(Meter& meter,const char* phase):Stats(meter),Phase(phase){}
    ~Scope() noexcept {
        if(!Enabled)return;
        try {
            const auto now=std::chrono::steady_clock::now();
            const auto elapsed=std::chrono::duration_cast<std::chrono::microseconds>(now-Began).count();
            const auto stamp=std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
            if(const auto report=Stats.ObserveUs(static_cast<uint64_t>(elapsed),static_cast<uint64_t>(stamp))){
                if(report->PeakMs>=1000)
                    PS::CodedLog<RC::LogLevel::Normal>(PS::Diagnostics::Id::SlowWork,STR("[PERFORMANCE][SLOW-WORK] phase={} elapsed_ms={} peak_ms={} slow_calls={}; attribution only, not a network rejection.\n"),
                        PS::ToWideSafe(Phase),report->ElapsedMs,report->PeakMs,report->SlowCalls);
                else
                    PS::DiagnosticLog::Formatted(STR("[RuneSchema] [PERFORMANCE][SUMMARY] phase={} calls={} total_us={} avg_us={} peak_us={} calls_over_2ms={}; aggregated timing, 10s reporting cadence.\n"),false,
                        PS::ToWideSafe(Phase),report->Calls,report->TotalUs,report->TotalUs/report->Calls,report->PeakUs,report->SlowCalls);
            }
        }catch(...){} // Diagnostics must not turn a slow callback into a crash.
    }
};
template<class Fn> decltype(auto) Measure(const char* phase,Fn&& function){
    // General debug logging does not implicitly enable frame profiling.
    if(!PS::PerformanceDiagnosticsEnabled())
        return std::forward<Fn>(function)();
    // Each lambda expression is a distinct type/call site. No global map,
    // locks, file I/O or retained UObject references on the frame path.
    static thread_local Meter meter;
    Scope scope(meter,phase);return std::forward<Fn>(function)();
}
}
