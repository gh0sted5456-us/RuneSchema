#include "Utility/Logging.h"
#include <cassert>
#include <vector>
namespace PS::DiagnosticLog {
std::vector<std::wstring> Rows;
bool Writable=true;
bool Write(std::wstring_view text,bool) noexcept {
    if(!Writable)return false;
    Rows.emplace_back(text);
    return true;
}
}
int main(){
    using namespace PS;namespace L=RC::LogLevel;
    Log<L::Verbose>(STR("hidden verbose {}"),1);Log<L::Normal>(STR("hidden detail"));RoutineLog("spawns",STR("hidden routine"));
    assert(RC::Output::Rows.empty()&&DiagnosticLog::Rows.empty());
    ConsolidatedLog<L::Normal>(STR("[RuneSchema] normal {}"),42);
    Log<L::Warning>(STR("warning {}"),43);Log<L::Error>(STR("error {}"),44);
    LoaderSummary("recipes",10,1,2,3,0);
    assert(RC::Output::Rows.size()==2&&DiagnosticLog::Rows.size()==4);
    assert(DiagnosticLog::Rows[0]==L"[RuneSchema] normal 42"&&DiagnosticLog::Rows[3].contains(L"recipes"));
    assert(RC::Output::Rows[0].contains(L"[warning] warning 43")&&RC::Output::Rows[1].contains(L"[error] error 44"));
    assert(RC::Output::Rows[0]==DiagnosticLog::Rows[1]&&RC::Output::Rows[1]==DiagnosticLog::Rows[2]);
    PSConfig::Get()->Advanced=true;
    Log<L::Verbose>(STR("verbose {}"),45);Log<L::Normal>(STR("per-object {}"),46);RoutineLog("spawns",STR("placed {}"),47);
    assert(RC::Output::Rows.size()==2&&DiagnosticLog::Rows.size()==7);
    assert(DiagnosticLog::Rows[4]==L"[RuneSchema] [diagnostic] verbose 45");
    assert(DiagnosticLog::Rows[5]==L"[RuneSchema] per-object 46");
    assert(DiagnosticLog::Rows[6].contains(L"[loader=spawns] placed 47"));
    Log<L::Error>(STR("still visible"));assert(RC::Output::Rows.size()==3&&DiagnosticLog::Rows.size()==8);
    DiagnosticLog::Formatted(L"malformed {",false);assert(DiagnosticLog::Rows.size()==8);
    ConsolidatedLog<L::Normal>(L"phase={} source={}",std::wstring(L"npcs.scan"),std::wstring(L"Mod/quests/test.jsonc"));
    assert(RC::Output::Rows.size()==3&&DiagnosticLog::Rows.back()==L"phase=npcs.scan source=Mod/quests/test.jsonc");
    PluginLog<L::Normal>("Test.Plugin","ready");
    assert(RC::Output::Rows.size()==3&&DiagnosticLog::Rows.back().contains(L"Test.Plugin: ready"));
    ConsoleNotice(L"[RuneSchema] v{} loaded",std::wstring(L"test"));
    assert(RC::Output::Rows.size()==4&&RC::Output::Rows.back()==DiagnosticLog::Rows.back());
    assert(RC::Output::Rows.back()==L"[RuneSchema] vtest loaded");
    PSConfig::Get()->Advanced=false;
    CodedLog<L::Warning>(Diagnostics::Id::CacheMismatch,STR("Reference mismatch {}"),48);
    assert(RC::Output::Rows.back()==DiagnosticLog::Rows.back());
    assert(DiagnosticLog::Rows.back().contains(L"[RS-CACHE-003] Reference mismatch 48"));
    const auto visible=RC::Output::Rows.size(),file=DiagnosticLog::Rows.size();
    PluginLog<L::Normal>("RuneSchema.Helpy","[RS-OVL-001] D3D12 presenting");
    PluginLog<L::Warning>("RuneSchema.Helpy","[RS-OVL-002] Surface unavailable");
    PluginLog<L::Normal>("RuneSchema.Helpy","[HELPY][OVERLAY] older bridge status");
    assert(RC::Output::Rows.size()==visible&&DiagnosticLog::Rows.size()==file+3);
    assert(DiagnosticLog::Rows[file].contains(L"[info] [RS-OVL-001]"));
    assert(DiagnosticLog::Rows[file+1].contains(L"[warning] [RS-OVL-002]"));
    PluginLog<L::Error>("Other.Plugin","[RS-OVL-002] unrelated plugin error");
    PluginLog<L::Warning>("RuneSchema.Helpy","[RS-UI-002] Desktop unavailable");
    assert(RC::Output::Rows.size()==visible+2&&DiagnosticLog::Rows.size()==file+5);
    // LoaderSummaryScope batches non-empty loader rows into one aligned phase table with totals.
    const auto beforeConsole=RC::Output::Rows.size();
    const auto beforeTable=DiagnosticLog::Rows.size();
    {
        LoaderSummaryScope scope("PostEngineInit");
        LoaderSummary("regions",2,2,0,0,0);
        LoaderSummary("buildings",0,0,0,0,0); // empty rows are omitted from the phase table
        LoaderSummary("blueprints",1,0,1,0,0);
        LoaderSummary("regions",1,1,0,0,0); // duplicate loader rows in one phase accumulate
    }
    // Header + columns + rule + 2 rows (blueprints, regions) + rule + Total = 7 lines.
    assert(DiagnosticLog::Rows.size()==beforeTable+7);
    assert(DiagnosticLog::Rows[beforeTable].contains(L"=== PostEngineInit Loaders"));
    assert(DiagnosticLog::Rows[beforeTable+3].contains(L"blueprints | loaded=   1 | created=   0 | updated=   1 | placed=   0 | errors=   0"));
    assert(DiagnosticLog::Rows[beforeTable+4].contains(L"regions    | loaded=   3 | created=   3 | updated=   0 | placed=   0 | errors=   0"));
    assert(DiagnosticLog::Rows[beforeTable+6].contains(L"Total      | loaded=   4 | created=   3 | updated=   1 | placed=   0 | errors=   0"));
    assert(RC::Output::Rows.size()==beforeConsole);
    {
        LoaderSummaryScope scope("World");
        LoaderSummary("items",3,0,0,0,2);
    }
    assert(RC::Output::Rows.size()==beforeConsole+1&&RC::Output::Rows.back().contains(L"[warning] Loader 'items' reported 2"));
    assert(DiagnosticLog::Rows.back().contains(L"Total")&&DiagnosticLog::Rows.back().contains(L"errors=   2"));
    const auto beforeFailure=DiagnosticLog::Rows.size();
    DiagnosticLog::Writable=false;
    ConsolidatedLog<L::Normal>(L"[RuneSchema] fallback {}",123);
    assert(RC::Output::Rows.back()==L"[RuneSchema] fallback 123");
    Log<L::Error>(L"failure");
    assert(RC::Output::Rows.back()==L"[RuneSchema] [error] failure");
    assert(RC::Output::Rows.size()==beforeConsole+3&&DiagnosticLog::Rows.size()==beforeFailure);
}
