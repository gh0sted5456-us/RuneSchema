#include "Runtime/GroundReset.h"
#include "Core/GroundReset.h"
#include "SDK/Helper/NativeInventoryWidgets.h"

// Included by QuickLoad.cpp. Manual Z requests and automatic custom entry
// have separate limits. Only the owning authority can apply either correction.
namespace PS::GroundReset {
using namespace RC;
using namespace RC::Unreal;
namespace R = PlayerControlRecovery::Detail;
namespace AH = DragonWilds::ActorHelper;
namespace {
template<class T>
T Query(UObject* target, const TCHAR* path) {
    AH::FunctionCall call(target,path);
    call.Invoke();
    return call.Result<T>();
}

bool Owned(UObject* controller,UObject* pawn) {
    if (!R::Usable(controller) || !R::Usable(pawn) || !R::IsGameplayWorld(pawn->GetWorld()) ||
        controller->GetWorld()!=pawn->GetWorld() || AH::GetObjectRef(controller,TEXT("Pawn"))!=pawn ||
        AH::GetObjectRef(pawn,TEXT("Controller"))!=controller ||
        !R::Usable(AH::GetObjectRef(controller,TEXT("PlayerState")))) return false;
    auto* type=AH::ResolveClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
    return type && pawn->IsA(type);
}
bool CanCorrect(UObject* pawn,UObject* capsule) {
    const auto mode=R::ReadMovementMode(AH::GetObjectRef(pawn,TEXT("CharacterMovement")));
    if (mode<0 || mode>2 || !R::Usable(capsule) || capsule!=AH::GetObjectRef(pawn,TEXT("RootComponent")) ||
        R::FatalDamagePending(pawn) || Query<bool>(pawn,TEXT("/Script/Dominion.DominionPlayerCharacter:IsMounted")) ||
        Query<bool>(pawn,TEXT("/Script/Dominion.DominionPlayerCharacter:IsTeleporting")) ||
        Query<UObject*>(pawn,TEXT("/Script/Engine.Actor:GetAttachParentActor")))
        return false;
    return true;
}

enum class Correction { Blocked, Unconfirmed, Confirmed };

Correction ApplyRise(UObject* controller,AActor* actor,UWorld* world,const FVector& before,
                     double radius,double half,double rise) {
    UObject* pawn=actor;
    const FVector target(before.X(),before.Y(),before.Z()+rise);
    std::string error;
    if (UECustom::UKismetSystemLibrary::CapsuleBlocked(world,target,radius,half,{actor},error) ||
        !error.empty() || !Owned(controller,pawn) || pawn->GetWorld()!=world)
        return Correction::Blocked;
    // Sweeping upwards from inside a blocker can reject the correction.
    // The full Pawn sweep from above already verified this path and endpoint.
    AH::FunctionCall move(pawn,TEXT("/Script/Engine.Actor:K2_SetActorLocation"));
    move.Arg(TEXT("NewLocation"),target).Arg(TEXT("bSweep"),false).Arg(TEXT("bTeleport"),true).Invoke();
    if (!move.Result<bool>() || !Owned(controller,pawn)) return Correction::Unconfirmed;
    const auto after=AH::GetActorLocation(actor);
    const bool confirmed=std::abs(after.X()-target.X())<0.1 && std::abs(after.Y()-target.Y())<0.1 &&
                         std::abs(after.Z()-target.Z())<0.1;
    return confirmed ? Correction::Confirmed : Correction::Unconfirmed;
}
}

std::string ResetOwnedPawn(UObject* controller,UObject* pawn) {
    if (!IsInGameThreadRaw() || !Owned(controller,pawn) ||
        !Query<bool>(pawn,TEXT("/Script/Engine.Actor:HasAuthority")))
        throw std::runtime_error("Ground reset requires the current owned character on the host.");
    auto* world=pawn->GetWorld();
    auto* actor=static_cast<AActor*>(pawn);
    auto* capsule=AH::GetObjectRef(pawn,TEXT("CapsuleComponent"));
    if (!CanCorrect(pawn,capsule)) return "Ground reset unavailable in this state";
    const auto before=AH::GetActorLocation(actor);
    const auto radius=Query<float>(capsule,TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleRadius"));
    const auto half=Query<float>(capsule,TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight"));
    UObject *original=nullptr, *surface=nullptr, *wide=nullptr, *core=nullptr;
    const auto overlap=R::ProbeGroundBelowPawn(pawn,world,1.,0.,&original);
    if (!overlap || !overlap->penetrating) return "No ground overlap detected";
    const auto line=R::ProbeIslandFloor(pawn,world,&surface);
    const auto lift=LocalSupport::Lift(line,radius);
    if (!lift || original!=surface || !R::CustomArrival::UsableSurface(surface,world))
        return "No stable ground within 64 cm";
    const auto full=R::ProbeGroundBelowPawn(pawn,world,0.,*lift,&wide);
    const auto centre=R::ProbeGroundBelowPawn(pawn,world,0.,*lift,&core,true);
    if (!full || !centre) return "Ground check incomplete";
    const auto rise=Rise(*line,*full,*centre,overlap->penetrating,wide==surface && core==surface,radius);
    if (!rise) return "No safe ground directly above";

    const auto result=ApplyRise(controller,actor,world,before,radius,half,*rise);
    if (result==Correction::Blocked) return "No clear standing room";
    const bool confirmed=result==Correction::Confirmed;
    PS::Log<LogLevel::Normal>(STR("[PLAYER-CONTROL][GROUND-RESET] rise={:.2f} cm confirmed={}\n"),*rise,confirmed);
    return confirmed ? "Ground position reset" : "Ground reset was not confirmed";
}

bool SeatCustomEntryPawn(UObject* controller,UObject* pawn,
                         const EntryGround::Sample& full,const EntryGround::Sample& centre,
                         UObject* support,double capsuleRadius) noexcept {
    try {
        if (!IsInGameThreadRaw() || !Owned(controller,pawn) ||
            !Query<bool>(pawn,TEXT("/Script/Engine.Actor:HasAuthority"))) return false;
        auto* world=pawn->GetWorld();
        auto* actor=static_cast<AActor*>(pawn);
        auto* capsule=AH::GetObjectRef(pawn,TEXT("CapsuleComponent"));
        if (!CanCorrect(pawn,capsule)) return false;
        UObject* original=nullptr;
        const auto overlap=R::ProbeGroundBelowPawn(pawn,world,1.,0.,&original);
        if (!overlap || !overlap->penetrating || original!=support || !R::CustomArrival::UsableSurface(support,world)) return false;
        const auto radius=Query<float>(capsule,TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleRadius"));
        const auto half=Query<float>(capsule,TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight"));
        if (radius!=capsuleRadius) return false;
        const auto rise=EntryRise(full,centre,overlap->penetrating,radius);
        if (!rise) return false;
        const auto before=AH::GetActorLocation(actor);
        if (before.X()!=full.x || before.Y()!=full.y || before.Z()-half!=full.feet) return false;
        const bool confirmed=ApplyRise(controller,actor,world,before,radius,half,*rise)==Correction::Confirmed;
        PS::ConsolidatedLog<LogLevel::Normal>(
            STR("[RuneSchema] [PLAYER-CONTROL][CUSTOM-ENTRY][SEATED] rise={:.2f} cm confirmed={}\n"),
            *rise,confirmed);
        return confirmed;
    } catch (...) { return false; }
}

namespace {
using UI=NativeInventoryWidgets;
ProcessEventDispatch::Route route;
Hook::GlobalCallbackId tick=Hook::ERROR_ID;
WeakObjectHandle menu,label;
Key key;
uint64_t nextPress=0, restoreHint=0;
constexpr auto Hint="Reset Ground Position    [ Z ]";

bool Down(int vk) { return (GetAsyncKeyState(vk)&0x8000)!=0; }

bool Foreground() {
    DWORD process=0;
    const auto window=GetForegroundWindow();
    return window && GetWindowThreadProcessId(window,&process) && process==GetCurrentProcessId();
}

void Display(const std::string& text) {
    if (auto* widget=label.Get(); R::Usable(widget))
        AH::FunctionCall(widget,TEXT("/Script/UMG.TextBlock:SetText")).JsonArg(TEXT("InText"),text).Invoke();
}

void Attach(UObject* screen) {
    auto* tree=UI::Ref(screen,TEXT("WidgetTree"));
    auto* box=UI::Ref(screen,TEXT("VerticalBox_Inputs"));
    if (!tree || !box || !UI::Ref(screen,TEXT("InputLegendEntry_Unstuck"))) return;
    auto* text=UI::Node(tree,TEXT("/Script/UMG.TextBlock"));
    try {
        UI::CopyStyle(text,TEXT("/Script/UMG.TextBlock:SetFont"),TEXT("InFontInfo"),text,
            TEXT("Font"),TEXT("/Script/SlateCore.SlateFontInfo"),{{"Size",13}});
        AH::FunctionCall(text,TEXT("/Script/UMG.Widget:SetVisibility")).JsonArg(TEXT("InVisibility"),"HitTestInvisible").Invoke();
        auto* slot=UI::Add(box,text);
        AH::FunctionCall(slot,TEXT("/Script/UMG.VerticalBoxSlot:SetHorizontalAlignment"))
            .JsonArg(TEXT("InHorizontalAlignment"),"HAlign_Right").Invoke();
        AH::FunctionCall(slot,TEXT("/Script/UMG.VerticalBoxSlot:SetPadding"))
            .JsonArg(TEXT("InPadding"),{{"Left",0},{"Top",8},{"Right",10},{"Bottom",0}}).Invoke();
        label.Assign(text);
        Display(Hint);
    } catch (...) { UI::Remove(text); label.Reset(); throw; }
}

std::string Request(UObject* screen) {
    auto* controller=Query<UObject*>(screen,TEXT("/Script/UMG.Widget:GetOwningPlayer"));
    if (!R::IsLocalGameplayController(controller) || screen->GetWorld()!=controller->GetWorld())
        return "No active local character";
    auto* pawn=AH::GetObjectRef(controller,TEXT("Pawn"));
    if (!Owned(controller,pawn)) return "No active local character";
    const auto net=Network::Detect(controller);
    if (net.World!=pawn->GetWorld() || !Network::HasLocalPresentation(net.Mode)) return "World unavailable";
    if (net.Mode!=Network::Role::Client) return ResetOwnedPawn(controller,pawn);
    R::ServerUnlockTransport transport;
    { std::lock_guard lock(R::g_unlockMutex); transport=R::g_serverUnlockTransport; }
    return transport && transport("ResetGround",R"({"Action":"ResetGround"})")
        ? "Ground check requested from server" : "Server ground check unavailable";
}

void ClearMenu() {
    key={};
    restoreHint=0;
    auto* text=label.Get();
    label.Reset();
    menu.Reset();
    if (IsInGameThreadRaw() && R::Usable(text)) UI::Remove(text);
}

void OnTick(Hook::TCallbackIterationData<void>&,UEngine*,float,bool) {
    PS::DeferredHookCleanup::Scope cleanupScope;
    if (tick==Hook::ERROR_ID || !IsInGameThreadRaw()) return;
    try {
        auto* screen=menu.Get();
        if (R::Usable(screen) && R::ReadBool(screen,TEXT("bIsActive"))) {
            const auto now=GetTickCount64();
            if (restoreHint && now>=restoreHint) { restoreHint=0; Display(Hint); }
            const bool eligible=Foreground() && !Down(VK_CONTROL) && !Down(VK_MENU) &&
                !Down(VK_SHIFT) && !Down(VK_LWIN) && !Down(VK_RWIN);
            if (key.Press(eligible,Down('Z')) && now>=nextPress &&
                Query<bool>(screen,TEXT("/Script/UMG.Widget:IsVisible"))) {
                nextPress=now+2000;
                restoreHint=now+3000;
                std::string result;
                try { result=Request(screen); }
                catch (const std::exception& e) {
                    result="Ground check unavailable";
                    PS::Log<LogLevel::Normal>(STR("[PLAYER-CONTROL][GROUND-RESET] {}\n"),PS::ToWideSafe(e.what()));
                }
                Display(result);
            }
            return;
        }
    } catch (...) {}
    ClearMenu();
    PS::DeferredHookCleanup::Retire(std::exchange(tick,Hook::ERROR_ID));
}
}

void Start() {
    if (route || Storefront::IsDedicatedServer()) return;
    route=ProcessEventDispatch::Add(ProcessEventDispatch::Phase::Post,
        {TEXT("BP_OnActivated"),TEXT("Construct"),TEXT("BP_OnDeactivated"),TEXT("Destruct")},
        "GroundReset",[](auto&,UObject* source,UFunction* fn,void*) {
            if (!IsInGameThreadRaw() || !source || !fn ||
                source->GetClassPrivate()->GetName()!=TEXT("WBP_PauseMenuScreen_C")) return;
            const auto event=fn->GetName();
            if (event==TEXT("BP_OnDeactivated") || event==TEXT("Destruct")) {
                if (source==menu.Get()) ClearMenu();
                return;
            }
            if (!R::Usable(source) || !R::IsGameplayWorld(source->GetWorld()) ||
                source->GetClassPrivate()->GetPathName()!=TEXT("/Game/UI/InGameMenus/WBP_PauseMenuScreen.WBP_PauseMenuScreen_C")) return;
            if (menu.Get()!=source) { ClearMenu(); menu.Assign(source); }
            if (tick==Hook::ERROR_ID) {
                Hook::FCallbackOptions options{};
                options.OwnerModName=TEXT("RuneSchema");
                options.HookName=TEXT("PauseGroundReset");
                tick=Hook::RegisterEngineTickPostCallback(OnTick,options);
            }
            if (tick!=Hook::ERROR_ID && !label.Get()) Attach(source);
        });
}

void Shutdown() noexcept {
    ProcessEventDispatch::Remove(route);
    if (tick!=Hook::ERROR_ID) Hook::UnregisterCallback(std::exchange(tick,Hook::ERROR_ID));
    ClearMenu();
}
}
