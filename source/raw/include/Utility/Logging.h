#pragma once

#include <HAL/Platform.hpp>
#include <DynamicOutput/DynamicOutput.hpp>
#include "Utility/Config.h"
#include "Utility/DiagnosticLog.h"
#include "Core/DiagnosticCodes.h"
#include <string_view>
#include <utility>
#include <cstddef>
#include <chrono>
#include <map>
#include <mutex>
#include <string>

namespace PS {
    inline bool PerformanceDiagnosticsEnabled() {
        return PSConfig::Get()->GetSettings().diagnostics.performance;
    }
    // Inspect format strings only. User-provided mod names never control routing.
    inline bool PerformanceRow(std::wstring_view text) {
        return text.starts_with(L"[PERF]") || text.starts_with(L"[RuneSchema] [PERF]") ||
            text.starts_with(L"[RuneSchema] [NETWORK-ID-SYNC][OFFER] [PERF]");
    }
    // Non-profiling normal rows go to RuneSchema.log even without advanced logging.
    // Preserve the original UE4SS route if the file cannot accept the row.
    template <RC::Unreal::int32 level, bool announce=false, typename... Args>
    void ConsolidatedLog(RC::File::StringViewType content,Args&&... args) {
        constexpr bool urgent = level==RC::LogLevel::Error || level==RC::LogLevel::Warning;
        try {
            if constexpr (!urgent) if (PerformanceRow(content) && !PerformanceDiagnosticsEnabled()) return;
            const auto row = std::vformat(content,std::make_wformat_args(args...));
            if (!DiagnosticLog::Write(row,urgent) || urgent || announce)
                RC::Output::send<level>(STR("{}"),row);
        } catch (...) {} // Logging must never interrupt a loader or a save.
    }

    template <typename... Args>
    void ConsoleNotice(RC::File::StringViewType content,Args&&... args) {
        ConsolidatedLog<RC::LogLevel::Normal,true>(content,std::forward<Args>(args)...);
    }

    inline auto ToWideSafe(const char* text) -> RC::StringType
    {
        RC::StringType wide;
        if (!text)
        {
            return wide;
        }

        for (auto* byte = reinterpret_cast<const unsigned char*>(text); *byte; ++byte)
        {
            wide.push_back(*byte < 0x80 ? static_cast<RC::CharType>(*byte) : STR('?'));
        }
        return wide;
    }

    inline auto ToWideSafe(std::string_view text) -> RC::StringType
    {
        RC::StringType wide;
        wide.reserve(text.size());
        for (const auto byte : text)
            wide.push_back(static_cast<unsigned char>(byte) < 0x80
                ? static_cast<RC::CharType>(static_cast<unsigned char>(byte))
                : STR('?'));
        return wide;
    }

    template <RC::Unreal::int32 level>
    void PluginLog(std::string_view plugin,std::string_view message){
        const auto id=ToWideSafe(plugin),text=ToWideSafe(message);
        const bool overlay=plugin=="RuneSchema.Helpy"&&(message.starts_with("[RS-OVL-")||message.starts_with("[HELPY][OVERLAY]"));
        if(overlay)DiagnosticLog::Formatted(STR("[RuneSchema] [plugin={}] [{}] {}\n"),level==RC::LogLevel::Warning||level==RC::LogLevel::Error,id,level==RC::LogLevel::Error?STR("error"):level==RC::LogLevel::Warning?STR("warning"):STR("info"),text);
        else ConsolidatedLog<level>(STR("[RuneSchema] Plugin {}: {}\n"),id,text);
    }

    // Stable codes are emitted at the decision site, not inferred by the sink.
    template <RC::Unreal::int32 level,typename... Args>
    void CodedLog(Diagnostics::Id id,RC::File::StringViewType content,Args&&... args){
        RC::StringType decorated=STR("[RuneSchema] [");
        decorated+=level==RC::LogLevel::Error?STR("error"):level==RC::LogLevel::Warning?STR("warning"):STR("info");
        decorated+=STR("] [");decorated+=ToWideSafe(Diagnostics::Get(id).Code);decorated+=STR("] ");decorated.append(content.data(),content.size());
        ConsolidatedLog<level>(decorated,std::forward<Args>(args)...);
    }

    template <RC::Unreal::int32 optional_arg, typename... FmtArgs>
    auto Log(RC::File::StringViewType content, FmtArgs&&... fmt_args) -> void
    {
        if (optional_arg == RC::LogLevel::Error)
        {
            auto formatted_log = std::format(STR("[RuneSchema] [error] {}"), content);
            ConsolidatedLog<optional_arg>(formatted_log,std::forward<FmtArgs>(fmt_args)...);
        }
        else if (optional_arg == RC::LogLevel::Warning)
        {
            auto formatted_log = std::format(STR("[RuneSchema] [warning] {}"), content);
            ConsolidatedLog<optional_arg>(formatted_log,std::forward<FmtArgs>(fmt_args)...);
        }
        else if (optional_arg == RC::LogLevel::Verbose)
        {
            auto config = PS::PSConfig::Get();
            if (!config->IsDebugLoggingEnabled()) return;

            auto formatted_log = std::format(STR("[RuneSchema] [diagnostic] {}"), content);
            DiagnosticLog::Formatted(formatted_log,false,fmt_args...);
        }
        else
        {
            if (PerformanceRow(content) ? !PerformanceDiagnosticsEnabled() : !PS::PSConfig::Get()->IsDebugLoggingEnabled()) return;
            auto formatted_log = std::format(STR("[RuneSchema] {}"), content);
            DiagnosticLog::Formatted(formatted_log,false,fmt_args...);
        }
    }

    template <RC::Unreal::int32 level, typename... Args>
    void LogStructuredFallback(bool accepted,RC::File::StringViewType content,Args&&... args) {
        if(!accepted){Log<level>(content,std::forward<Args>(args)...);return;}
        if constexpr(level==RC::LogLevel::Error||level==RC::LogLevel::Warning){
            const auto decorated=std::format(level==RC::LogLevel::Error?STR("[RuneSchema] [error] {}"):STR("[RuneSchema] [warning] {}"),content);
            RC::Output::send<level>(decorated,std::forward<Args>(args)...);
        }
    }

    template <typename... FmtArgs>
    auto RoutineLog(std::string_view channel, RC::File::StringViewType content,
        FmtArgs&&... fmt_args) -> void
    {
        if (!PS::PSConfig::Get()->IsRoutineNotificationEnabled(channel)) return;
        RC::StringType decorated = STR("[loader=");
        decorated += ToWideSafe(channel);
        decorated += STR("] ");
        decorated.append(content.data(), content.size());
        Log<RC::LogLevel::Normal>(decorated,
            std::forward<FmtArgs>(fmt_args)...);
    }

    // One column-aligned file row per completed loader pass.
    // Individual objects and property writes remain diagnostic-only (or [loaderLogging]).
    namespace Detail {
        struct LoaderSummaryCounts {
            std::size_t Loaded = 0;
            std::size_t Created = 0;
            std::size_t Updated = 0;
            std::size_t Placed = 0;
            std::size_t Errors = 0;
            bool Empty() const { return Loaded == 0 && Created == 0 && Updated == 0 && Placed == 0 && Errors == 0; }
        };

        struct LoaderSummaryBatchState {
            std::mutex Gate;
            bool Active = false;
            std::string Phase;
            std::chrono::steady_clock::time_point Started{};
            std::map<std::string, LoaderSummaryCounts> Rows;
        };

        inline LoaderSummaryBatchState& SummaryBatch() {
            static LoaderSummaryBatchState state;
            return state;
        }

        inline void EmitLoaderSummaryRow(std::string_view loader, const LoaderSummaryCounts& counts) {
            if (counts.Errors && loader != "Total")
                Log<RC::LogLevel::Warning>(STR("Loader '{}' reported {} error(s). See RuneSchema.log for details.\n"),
                    ToWideSafe(loader), counts.Errors);
            ConsolidatedLog<RC::LogLevel::Normal>(
                STR("[RuneSchema] [summary] {:<10} | loaded={:>4} | created={:>4} | updated={:>4} | placed={:>4} | errors={:>4}\n"),
                ToWideSafe(loader), counts.Loaded, counts.Created, counts.Updated, counts.Placed, counts.Errors);
        }
    }

    inline void LoaderSummary(std::string_view loader, std::size_t loaded,
        std::size_t created, std::size_t updated, std::size_t placed,
        std::size_t errors)
    {
        Detail::LoaderSummaryCounts counts{loaded, created, updated, placed, errors};
        auto& batch = Detail::SummaryBatch();
        {
            std::lock_guard lock(batch.Gate);
            if (batch.Active) {
                if (!counts.Empty()) {
                    auto& slot = batch.Rows[std::string(loader)];
                    slot.Loaded += counts.Loaded;
                    slot.Created += counts.Created;
                    slot.Updated += counts.Updated;
                    slot.Placed += counts.Placed;
                    slot.Errors += counts.Errors;
                }
                return;
            }
        }
        Detail::EmitLoaderSummaryRow(loader, counts);
    }

    // Collects all LoaderSummary() calls during one startup phase and emits one
    // uninterrupted, column-aligned table when the phase completes.
    class LoaderSummaryScope {
    public:
        explicit LoaderSummaryScope(std::string phase) {
            auto& batch = Detail::SummaryBatch();
            std::lock_guard lock(batch.Gate);
            if (!batch.Active) {
                batch.Active = true;
                batch.Phase = std::move(phase);
                batch.Started = std::chrono::steady_clock::now();
                batch.Rows.clear();
                m_owns = true;
            }
        }
        ~LoaderSummaryScope() { Flush(); }
        LoaderSummaryScope(const LoaderSummaryScope&) = delete;
        LoaderSummaryScope& operator=(const LoaderSummaryScope&) = delete;

        void Flush() {
            if (!m_owns) return;
            m_owns = false;
            std::string phase;
            long long elapsedMs = 0;
            std::map<std::string, Detail::LoaderSummaryCounts> rows;
            {
                auto& batch = Detail::SummaryBatch();
                std::lock_guard lock(batch.Gate);
                phase = std::move(batch.Phase);
                elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - batch.Started).count();
                rows.swap(batch.Rows);
                batch.Active = false;
            }
            if (rows.empty()) {
                ConsolidatedLog<RC::LogLevel::Normal>(
                    STR("[RuneSchema] [summary] === {} Loaders ({} ms) === No mod content loaded.\n"),
                    ToWideSafe(phase), elapsedMs);
                return;
            }
            ConsolidatedLog<RC::LogLevel::Normal>(
                STR("[RuneSchema] [summary] === {} Loaders ({} ms) ===\n"),
                ToWideSafe(phase), elapsedMs);
            ConsolidatedLog<RC::LogLevel::Normal>(
                STR("[RuneSchema] [summary] {:<10} | {:<11} | {:<12} | {:<12} | {:<11} | {:<11}\n"),
                STR("Loader"), STR("Loaded"), STR("Created"), STR("Updated"), STR("Placed"), STR("Errors"));
            ConsolidatedLog<RC::LogLevel::Normal>(
                STR("[RuneSchema] [summary] ---------- | ----------- | ------------ | ------------ | ----------- | -----------\n"));
            Detail::LoaderSummaryCounts total{};
            for (const auto& [name, counts] : rows) {
                Detail::EmitLoaderSummaryRow(name, counts);
                total.Loaded += counts.Loaded;
                total.Created += counts.Created;
                total.Updated += counts.Updated;
                total.Placed += counts.Placed;
                total.Errors += counts.Errors;
            }
            ConsolidatedLog<RC::LogLevel::Normal>(
                STR("[RuneSchema] [summary] ---------- | ----------- | ------------ | ------------ | ----------- | -----------\n"));
            Detail::EmitLoaderSummaryRow("Total", total);
        }

    private:
        bool m_owns = false;
    };
}
