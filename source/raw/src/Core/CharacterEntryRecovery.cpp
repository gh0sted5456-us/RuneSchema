#include "Core/CharacterEntryRecovery.h"
#include "Core/PlayerStateRetry.h"
#include "Core/CharacterLoadAudit.h"
#include "Core/LoadProtectionNotice.h"
#include "Core/NativePersistencePolicy.h"
#include "Runtime/Storefront.h"
#include "Core/CharacterEntryReturnGate.h"
#include "SDK/DragonWildsSignatures.h"
#include "Runtime/NativeExecutableDiscovery.h"
#include "Runtime/HostServices.h"
#include "Utility/Logging.h"
#include "Zydis/Zydis.h"
#include <Windows.h>
#include <TlHelp32.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <string>

using namespace RC;
namespace {
std::atomic_bool Reported=false,PlayerStateReported=false,PlayerStateKept=false,RetryWarned=false;
bool MayBypass()noexcept{try{
    const auto& settings=PS::PSConfig::Get()->GetSettings();
    return PS::NativePersistencePolicy::BypassRequested(PS::Storefront::IsDedicatedServer(),
        settings.persistence.allowCorruptCharacterEntry,settings.quickLaunch.mode);
}catch(...){return false;}}
bool MayBypassPlayerState()noexcept{try{
    return PS::NativePersistencePolicy::PlayerStateBypassRequested(PS::PSConfig::Get()->GetSettings().persistence.allowCorruptCharacterEntry);
}catch(...){return false;}}
// 1 when RSSaves is loaded but its save lane cannot supply characters this session (an update broke its load hook),
// so it could not protect this refusal; 0 when RSSaves is absent, active, or too old to say.
bool RSSavesLaneOff()noexcept{try{
    auto* module=GetModuleHandleW(L"RSSaves.dll");
    using Active=int(*)();
    const auto active=module?reinterpret_cast<Active>(GetProcAddress(module,"RSSavesCharacterLoadActiveV1")):nullptr;
    return active&&active()==0;
}catch(...){return false;}}
void ReportPlayerStateKept()noexcept{try{
    if(PlayerStateKept.exchange(true))return;
    PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][PLAYER-STATE][KEPT] The game could not load this character's saved state and kept it out of the world. RuneSchema left that in place so the character is not entered with default progress and saved over. Save Bypass enters anyway; keep a backup first.\n"));
    if(RSSavesLaneOff())
        PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][PLAYER-STATE][KEPT] RSSaves would normally protect and recover this character, but its character loading is off this session; the RSSaves start-up line in this log says why (usually a game or Windows update).\n"));
}catch(...){}}
// Without the explicit setting, a refused player state may still enter when RSSaves has kept the document
// it supplied: its next save then gets the unaffected progress back, so only the failing data is lost.
bool ProtectedByRSSaves()noexcept{try{
    auto* module=GetModuleHandleW(L"RSSaves.dll");
    using Bypassed=int(*)();
    const auto bypassed=module?reinterpret_cast<Bypassed>(GetProcAddress(module,"RSSavesPlayerStateBypassedV1")):nullptr;
    return bypassed&&bypassed()==0;
}catch(...){return false;}}
// The refusals seen so far come from re-equipping the loadout. RSSaves records the character it just
// supplied and retries its next load with loadout slots unequipped (items stay in inventory/storage).
// Returns true when an automatic retry is armed (or when unprotected refusal must stay in place);
// emits at most one warning per recovery sequence.
bool ReportRefusalToRSSaves()noexcept{try{
    auto* module=GetModuleHandleW(L"RSSaves.dll");if(!module)return false;
    using Refused=int(*)();
    const auto refused=reinterpret_cast<Refused>(GetProcAddress(module,"RSSavesPlayerStateRefusedV1"));
    if(!refused)return false;
    const auto status=refused();
    if(status==0){
        // Retried automatically on the next tick so players do not have to manually retry.
        if(PS::PlayerStateRetry::Arm()){
            if(!RetryWarned.exchange(true))
                PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][PLAYER-STATE][RETRY] The game could not load this character's saved state; RuneSchema/RSSaves is retrying automatically with loadout unequipped. Items stay safe in inventory or storage.\n"));
            else
                PS::DiagnosticLog::Write(STR("[RuneSchema] [diagnostic] [SAVE-ENTRY][PLAYER-STATE][RETRY] Automatic retry escalated to full loadout unequip.\n"));
            return true;
        }
        // Automatic retry could not arm; if RSSaves already kept the document (or Save Bypass is enabled),
        // enter automatically with protected bypass restoration instead of forcing manual retries.
        if(MayBypass()&&(MayBypassPlayerState()||ProtectedByRSSaves())){
            if(!RetryWarned.exchange(true))
                PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][PLAYER-STATE][RETRY] The game could not load this character's saved state; entering automatically with RSSaves progress protection so earlier progress is restored on save.\n"));
            return false;
        }
        if(!RetryWarned.exchange(true))
            PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][PLAYER-STATE][RETRY] The game could not load this character's saved state. Load the character again: RSSaves will supply it with its loadout unequipped. Items stay safe in inventory or storage; nothing is deleted.\n"));
        return true;
    }
    if(status==2)
        PS::DiagnosticLog::Write(STR("[RuneSchema] [diagnostic] [SAVE-ENTRY][PLAYER-STATE][RETRY-FAILED] The game also refused this character with its loadout unequipped; falling back to protected Save Bypass.\n"));
    return false;
}catch(...){return false;}}
// Save Bypass entered a refused character: everything after the failing section runs with defaults. RSSaves
// keeps the document it supplied and merges the unaffected progress into the character's next save.
void ReportBypassToRSSaves()noexcept{try{
    auto* module=GetModuleHandleW(L"RSSaves.dll");
    using Bypassed=int(*)();
    const auto bypassed=module?reinterpret_cast<Bypassed>(GetProcAddress(module,"RSSavesPlayerStateBypassedV1")):nullptr;
    if(bypassed&&bypassed()==0)
        PS::DiagnosticLog::Write(STR("[RuneSchema] [diagnostic] [SAVE-ENTRY][PLAYER-STATE][BYPASS-RESTORE] Save Bypass entered a refused character. RSSaves will restore earlier progress (recipes, quests, journal, map, inventory) on the next save and move missing equipped pieces to inventory or personal storage (or back them up for manual splicing if full).\n"));
    else
        PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][PLAYER-STATE][BYPASS-UNPROTECTED] Save Bypass entered a refused character and RSSaves could not keep its earlier progress. Quit without saving and restore a backup if progress is missing.\n"));
}catch(...){}}
bool StandaloneBypassEnabledOrLoaded() {
    // enabled.txt starts after mods.txt, regardless of a mods.txt :0 entry.
    const auto mods=PS::HostServices::WorkingDirectory()/"Mods";
    std::error_code error;
    if(std::filesystem::exists(mods/"CorruptCharacterBypass"/"enabled.txt",error)||error)return true;
    std::ifstream list(mods/"mods.txt");std::string line;std::size_t bytes=0;
    while(std::getline(list,line)) {
        if((bytes+=line.size())>1024*1024)return true;
        if(const auto comment=line.find(';');comment!=line.npos)line.resize(comment);
        std::erase_if(line,[](unsigned char c){return std::isspace(c);});
        std::transform(line.begin(),line.end(),line.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        if(line.starts_with("corruptcharacterbypass:1"))return true;
    }
    const auto snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,GetCurrentProcessId());
    if(snapshot==INVALID_HANDLE_VALUE)return true;
    MODULEENTRY32W module{};module.dwSize=sizeof(module);bool conflict=false;
    if(!Module32FirstW(snapshot,&module))conflict=true;
    else do {
        std::wstring path{module.szExePath};std::transform(path.begin(),path.end(),path.begin(),[](wchar_t c){return std::towlower(c);});
        if(path.find(L"\\corruptcharacterbypass\\")!=path.npos){conflict=true;break;}
    }while(Module32NextW(snapshot,&module));
    CloseHandle(snapshot);return conflict;
}
// No native loader is called through a guessed ABI. Hook its decoded return
// tail after native work has completed, covering every caller like the original.
void* FindNativeReturnGate(void* native) {
    const auto* image=reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
    if(!image||!PS::NativeExecutableDiscovery::Readable(image,sizeof(IMAGE_DOS_HEADER)))return nullptr;
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<=0||dos->e_lfanew>4096)return nullptr;
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(image+dos->e_lfanew);
    if(!PS::NativeExecutableDiscovery::Readable(nt,sizeof(*nt))||nt->Signature!=IMAGE_NT_SIGNATURE||nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC||nt->FileHeader.NumberOfSections>96)return nullptr;
    const auto imageSize=nt->OptionalHeader.SizeOfImage;
    const auto address=reinterpret_cast<std::uintptr_t>(image);
    const auto target=reinterpret_cast<std::uintptr_t>(native);
    if(!imageSize||imageSize>512*1024*1024||target<address||target-address>=imageSize)return nullptr;
    DWORD64 owner=0;const auto* function=RtlLookupFunctionEntry(target,&owner,nullptr);
    if(!function||owner!=address||function->BeginAddress!=target-address||function->BeginAddress>=function->EndAddress
        ||function->EndAddress>imageSize||function->EndAddress-function->BeginAddress>65536)return nullptr;
    const auto* sections=IMAGE_FIRST_SECTION(nt);
    if(!PS::NativeExecutableDiscovery::Readable(sections,nt->FileHeader.NumberOfSections*sizeof(*sections)))return nullptr;
    bool executable=false;
    for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i) {
        const auto& section=sections[i];const auto size=section.Misc.VirtualSize;
        if(!(section.Characteristics&IMAGE_SCN_MEM_EXECUTE)||(section.Characteristics&IMAGE_SCN_MEM_WRITE))continue;
        if(section.VirtualAddress>=imageSize||size>imageSize-section.VirtualAddress)return nullptr;
        if(function->BeginAddress>=section.VirtualAddress&&function->EndAddress<=section.VirtualAddress+size)executable=true;
    }
    const auto length=function->EndAddress-function->BeginAddress;
    if(!executable||!PS::NativeExecutableDiscovery::Readable(native,length))return nullptr;
    const auto gate=PS::CharacterEntryBypassPlan::DecodeReturn({static_cast<const std::uint8_t*>(native),length});
    return gate?static_cast<std::uint8_t*>(native)+*gate:nullptr;
}
void* FindPlayerStateLoad() {
    void* result=nullptr;
    for(const auto pattern:PS::CharacterEntryBypassPlan::PlayerStatePatterns) {
        auto* candidate=PS::NativeExecutableDiscovery::Resolve(pattern);
        if(candidate){if(result&&candidate!=result)return nullptr;result=candidate;}
    }
    return result;
}
}
namespace DragonWilds {
void CharacterEntryRecovery::Initialize() {
    if(IsActive())return;
    if(StandaloneBypassEnabledOrLoaded()) {
        State="Blocked: standalone CorruptCharacterBypass is enabled or loaded";
        PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][CONFLICT] Standalone CorruptCharacterBypass is enabled or loaded. Disable it before using RuneSchema's optional bypass; no duplicate hook was installed.\n"));return;
    }
    auto* validation=SignatureManager::GetSignature("CharacterSave::Validate");
    if(!validation){State="Unavailable: native validator binding was not found";PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][UNAVAILABLE][VALIDATOR] The native validator binding was not found. No acceptance hook was installed.\n"));return;}
    auto* gate=FindNativeReturnGate(validation);
    auto* player=FindPlayerStateLoad();
    auto* playerGate=player?FindNativeReturnGate(player):nullptr;
    if(!gate||!playerGate||gate==playerGate){State="Unavailable: both native return gates must be verified";PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][UNAVAILABLE][RETURN-GATES] Character validation and ProcessPlayerStateLoad must both have uniquely verified native return gates. No bypass hook was installed.\n"));return;}
    auto created=safetyhook::MidHook::create(gate,&AcceptCharacter,safetyhook::MidHook::StartDisabled);
    auto playerCreated=safetyhook::MidHook::create(playerGate,&AcceptPlayerState,safetyhook::MidHook::StartDisabled);
    if(!created||!playerCreated){State="Unavailable: paired hook preparation failed";PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][UNAVAILABLE] The paired native return hooks could not be prepared. Native acceptance remains unchanged.\n"));return;}
    AcceptanceHook=std::move(*created);
    PlayerStateHook=std::move(*playerCreated);
    if(!AcceptanceHook.enable()||!PlayerStateHook.enable()){
        PlayerStateHook={};AcceptanceHook={};State="Unavailable: paired hook activation failed";
        PS::Log<LogLevel::Warning>(STR("[SAVE-ENTRY][UNAVAILABLE] Paired bypass activation failed; both native return hooks were removed.\n"));return;
    }
    PS::PlayerStateRetry::Start();
    const bool forced=PS::PSConfig::Get()->GetSettings().persistence.allowCorruptCharacterEntry;
    State=forced?"Ready: Save Bypass by default":"Armed: automatic fallback after native rejection";
    PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [SAVE-ENTRY][READY] {}. Native work runs first; bypass changes only a rejected return, without replaying a load or repairing data.\n"),forced?STR("Save Bypass by default"):STR("Automatic fallback after native rejection"));
}
void CharacterEntryRecovery::Shutdown(){PS::PlayerStateRetry::Stop();PlayerStateHook={};AcceptanceHook={};Reported=false;PlayerStateReported=false;PlayerStateKept=false;RetryWarned=false;State="Disabled for this session";}
bool CharacterEntryRecovery::IsActive() const noexcept{return static_cast<bool>(AcceptanceHook)&&static_cast<bool>(PlayerStateHook);}
void CharacterEntryRecovery::AcceptCharacter(SafetyHookContext& context) {
    if(context.rax&0xffu)return;
    if(!MayBypass())return;
    context.rax=PS::CharacterEntryBypassPlan::AcceptRejected(context.rax);
    const auto token=PS::CharacterLoadAudit::Token();
    if(token)PS::LoadProtectionNotice::Record(PS::CharacterLoadAudit::Current.Character,0,0,true);
    const bool first=token?PS::CharacterLoadAudit::Bypassed(PS::CharacterLoadAudit::Gate::Validation):!Reported.exchange(true);
    if(!first)return;
    if(!token)PS::LoadProtectionNotice::SessionBypasses.fetch_add(1,std::memory_order_relaxed);
    PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [info] [SAVE-ENTRY][BYPASSED] Save Bypass initiated (character validation). Details: RuneSchema.log.\n"));
    if(token)PS::DiagnosticLog::Formatted(STR("[RuneSchema] [diagnostic] [SAVE-ENTRY][BYPASSED] load={} native character validation rejected; acceptance overridden. This is not a record-rejection, world-entry or persisted-save receipt.\n"),false,token);
    else PS::DiagnosticLog::Write(STR("[RuneSchema] [diagnostic] [SAVE-ENTRY][BYPASSED][UNATTRIBUTED] Native character validation rejected; the configured policy accepted its return. No reflected gameplay preflight receipt was observed. Pruning, world entry and progress retention are not verified; keep your backup.\n"));
}
void CharacterEntryRecovery::AcceptPlayerState(SafetyHookContext& context) {
    if(context.rax&0xffu)return;
    if(ReportRefusalToRSSaves())return;
    if(!MayBypass())return;
    if(!MayBypassPlayerState()&&!ProtectedByRSSaves()){ReportPlayerStateKept();return;}
    context.rax=PS::CharacterEntryBypassPlan::AcceptRejected(context.rax);
    ReportBypassToRSSaves();
    const auto token=PS::CharacterLoadAudit::Token();
    if(token)PS::LoadProtectionNotice::Record(PS::CharacterLoadAudit::Current.Character,0,0,true);
    const bool first=token?PS::CharacterLoadAudit::Bypassed(PS::CharacterLoadAudit::Gate::PlayerState):!PlayerStateReported.exchange(true);
    if(!first)return;
    if(!token)PS::LoadProtectionNotice::SessionBypasses.fetch_add(1,std::memory_order_relaxed);
    PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [info] [SAVE-ENTRY][BYPASSED][PLAYER-STATE] Save Bypass initiated (player state). Details: RuneSchema.log.\n"));
    if(token)PS::DiagnosticLog::Formatted(STR("[RuneSchema] [diagnostic] [SAVE-ENTRY][BYPASSED][PLAYER-STATE] load={} native player-state rejection overridden after native work. World entry and persisted save remain unverified.\n"),false,token);
    else PS::DiagnosticLog::Write(STR("[RuneSchema] [diagnostic] [SAVE-ENTRY][BYPASSED][PLAYER-STATE][UNATTRIBUTED] Native ProcessPlayerStateLoad rejected; the configured policy accepted its return. Native loading ran once. No reflected gameplay preflight receipt was observed; world entry and progress retention remain unverified.\n"));
}
}
