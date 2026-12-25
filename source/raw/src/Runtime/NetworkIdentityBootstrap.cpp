#include "Runtime/NetworkIdentityBootstrap.h"
#include "Core/NetworkIdentityWelcome.h"
#include "Runtime/NativeWelcomeDiscovery.h"
#include "Core/NetworkIdentityState.h"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/WeakObjectHandle.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "Utility/Logging.h"
#include "Utility/BuildInfo.h"
#include <Unreal/AGameModeBase.hpp>
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <Unreal/FWorldContext.hpp>
#include <Unreal/Hooks.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/World.hpp>
#include <future>
#include "Runtime/Storefront.h"
#include <Helpers/Casting.hpp>

using namespace RC;
using namespace RC::Unreal;
namespace PS::NetworkIdentityBootstrap {
namespace {
    Snapshot Read;
    NetworkIdentityWelcome::OfferCache Offer;
    Apply Align;
    Witness Inspect;
    std::string Prepared;
    std::future<NetworkIdentityWelcome::OfferCache> Encoding;
    Hook::GlobalCallbackId ReadyHook=Hook::ERROR_ID;

    void ResetOffer() {
        Encoding={}; // join the pure-data worker before dropping a world
        Offer={};
        Prepared.clear();
    }
    std::string LiveWitness() {
        if (!Inspect || !Storefront::IsDedicatedServer()) return {};
        try { return Inspect(); } catch (...) { return {}; }
    }
    void PrepareDedicated(AGameModeBase* mode) {
        if (!Storefront::IsDedicatedServer() || !Read || !mode || !mode->GetWorld() ||
            mode->GetWorld()->GetName()!=TEXT("L_World")) return;
        const auto start=std::chrono::steady_clock::now();
        auto document=Read();
        document["runeSchemaBuild"]=PS::BuildInfo::Version;
        auto check=LiveWitness();
        if(check.empty())return;
        // No UObjects, references into the game, or host callbacks on the worker.
        Encoding=std::async(std::launch::async,[copy=std::move(document)]() mutable {
            NetworkIdentityWelcome::OfferCache ready;
            ready.Refresh(std::move(copy));
            return ready;
        });
        Prepared=std::move(check);
        ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [PERF][WELCOME-PREPARE] snapshot_ms={} encoding=background\n"),
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count());
    }
    Hook::GlobalCallbackId WorldHook = Hook::ERROR_ID, MapHook = Hook::ERROR_ID;
    using WelcomeFunction = void(*)(AGameModeBase*, void*, FString&);
    WelcomeFunction Original = nullptr;
    void** PatchedSlot = nullptr;
    std::size_t WelcomeOffset = 0;
    WeakObjectHandle Mode;
    constexpr std::string_view FailurePrefix = "runeschema-ids-error-v1:";
    void PublishAuthority(const nlohmann::json& document, const std::string* proof=nullptr) {
        const auto& lanes=document.at("lanes");
        const auto count=lanes.contains("BUILDING")?lanes.at("BUILDING").at("prefixCount").get<std::size_t>()+lanes.at("BUILDING").at("entries").size():0;
        NetworkIdentityState::SetAuthorityOrderProof(proof ? *proof : NetworkIdentityWelcome::OrderProof(document),count);
    }

    void Welcome(AGameModeBase* mode, void* connection, FString& redirect) {
        using Clock=std::chrono::steady_clock;
        const auto start=Clock::now();
        Original(mode, connection, redirect);
        const auto native=Clock::now();
        if (Mode.Get() != mode || !Read || redirect.GetCharArray().Num() > 1) return;
        try {
            auto current=LiveWitness();
            if(Encoding.valid()) {
                try { Offer=Encoding.get(); }
                catch(...) { Prepared.clear(); Offer={}; }
            }
            const bool reuse=NetworkIdentityWelcome::Reusable(Prepared,current,!Offer.Token.empty());
            nlohmann::json document;
            if(!reuse) {
                Prepared.clear();
                document=Read();
                document["runeSchemaBuild"]=PS::BuildInfo::Version;
            }
            const auto snapshot=Clock::now();
            const bool rebuilt=!reuse && Offer.Refresh(std::move(document));
            if(!reuse) Prepared=std::move(current);
            const auto encoded=Clock::now();
            PublishAuthority(Offer.Document,&Offer.Proof);
            redirect = FString(ToWideSafe(std::string_view(Offer.Token)));
            const auto ms=[](auto d){return std::chrono::duration_cast<std::chrono::milliseconds>(d).count();};
            try { ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [NETWORK-ID-SYNC][OFFER] [PERF][WELCOME] native_ms={} snapshot_ms={} encode_proof_ms={} publish_ms={} cache_hit={} chars={} live_roster_match={}\n"),
                ms(native-start),ms(snapshot-native),ms(encoded-snapshot),ms(Clock::now()-encoded),!rebuilt,Offer.Token.size(),reuse); } catch(...) {}
        } catch (const std::exception& error) {
            redirect = FString(ToWideSafe((std::string(FailurePrefix) + "Registry synchronization is unavailable; see the server log.").c_str()));
            Log<LogLevel::Warning>(STR("[RS-NET-002] [NETWORK-ID-SYNC][OFFER-REJECTED] {}\n"), ToWideSafe(error.what()));
        }
    }
    bool Unpatch() noexcept {
        if (!PatchedSlot) return true;
        DWORD protect = 0;
        bool restored = false;
        if (VirtualProtect(PatchedSlot, sizeof(void*), PAGE_READWRITE, &protect)) {
            const auto previous = InterlockedCompareExchangePointer(PatchedSlot, reinterpret_cast<void*>(Original), reinterpret_cast<void*>(&Welcome));
            restored = previous == reinterpret_cast<void*>(&Welcome) || previous == reinterpret_cast<void*>(Original);
            DWORD ignored; VirtualProtect(PatchedSlot, sizeof(void*), protect, &ignored);
        }
        if (restored) { PatchedSlot = nullptr; Mode.Reset(); }
        return restored;
    }
    std::size_t VerifiedWelcomeOffset() {
        const auto* image = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
        const auto lane = NativeWelcomeDiscovery::DetectLane(Storefront::CurrentDetection());
        const auto result = NativeWelcomeDiscovery::ResolveImage(image, lane);
        if (result.Fallback)
            Log<LogLevel::Normal>(STR("[NETWORK-ID-SYNC][WELCOME-DISCOVERY] Unknown build: {} stamp=0x{:X} image=0x{:X}, exact call site RVA=0x{:X} function=[0x{:X},0x{:X}) slot=0x{:X}; local contract verified, full semantic ABI not established.\n"),
                ToWideSafe(NativeWelcomeLayout::Name(lane)), result.Stamp, result.ImageSize, result.CallsiteRva, result.FunctionBegin, result.FunctionEnd, result.Offset);
        return result.Offset;
    }
    void Install(AGameModeBase* mode) {
        if (!mode || mode->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject))) return;
        const auto offset = WelcomeOffset;
        auto** table = *reinterpret_cast<void***>(mode); auto** slot = table + offset / sizeof(void*);
        if (PatchedSlot == slot) { Mode.Assign(mode); return; }
        if (!Unpatch()) throw std::runtime_error("Another plugin retains the previous welcome hook; synchronization was not rebound");
        MEMORY_BASIC_INFORMATION page{};
        if (!VirtualQuery(slot, &page, sizeof(page)) || page.State != MEM_COMMIT || (page.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            throw std::runtime_error("Native welcome virtual slot is unreadable");
        void* target = *slot;
        if (!VirtualQuery(target, &page, sizeof(page)) || page.State != MEM_COMMIT
            || !(page.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
            throw std::runtime_error("Native welcome target is not executable");
        DWORD protect = 0;
        // A later plugin can retain our callback in its own chain after shutdown.
        HMODULE resident = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                reinterpret_cast<LPCWSTR>(&Welcome), &resident)) throw std::runtime_error("Cannot retain the native welcome callback module");
        if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &protect)) throw std::runtime_error("Native welcome virtual slot is protected");
        Original = reinterpret_cast<WelcomeFunction>(target);
        const auto previous = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(&Welcome), target);
        DWORD ignored; VirtualProtect(slot, sizeof(void*), protect, &ignored);
        if (previous != target) throw std::runtime_error("Another plugin changed the native welcome slot");
        PatchedSlot = slot; Mode.Assign(mode);
        Log<LogLevel::Normal>(STR("[NETWORK-ID-SYNC][HOOK] Native welcome slot 0x{:X} installed after executable call-site verification.\n"), offset);
    }
    bool NetworkIdle(FWorldContext& context) {
        auto* world = context.GetThisCurrentWorld().Get(); if (!world) return true;
        auto* field = CastField<FObjectPropertyBase>(DragonWilds::PropertyHelper::GetPropertyByName(world->GetClassPrivate(), TEXT("NetDriver")));
        NetworkIdentitySync::Require(field != nullptr, "Cannot verify the current world's network boundary");
        return field->GetObjectPropertyValue(field->ContainerPtrToValuePtr<void>(world)) == nullptr;
    }
}
void Start(Snapshot snapshot, Apply apply, Witness witness) {
    Stop();
    wchar_t enabled[4]{};
    // Every executable must pass call-site verification before any native hook is installed.
    if (GetEnvironmentVariableW(L"RUNESCHEMA_NETWORK_ID_SYNC", enabled, 4) == 1 && enabled[0] == L'0') return;
    WelcomeOffset = VerifiedWelcomeOffset();
    Read = std::move(snapshot); Align = std::move(apply); Inspect=std::move(witness);
    // Warm a dedicated gameplay world once, then validate it at each welcome.
    Hook::FCallbackOptions options{}; options.OwnerModName = TEXT("RuneSchema"); options.HookName = TEXT("RegistryNativeWelcome");
    WorldHook = Hook::RegisterInitGameStatePostCallback([](auto&, AGameModeBase* mode) {
        ResetOffer();
        if (Storefront::IsDedicatedServer()) NetworkIdentityState::SetAuthorityOrderProof({});
        try { Install(mode); } catch (const std::exception& error) { Log<LogLevel::Warning>(STR("[NETWORK-ID-SYNC][HOOK-UNAVAILABLE] {}\n"), ToWideSafe(error.what())); }
        try { if(mode && Mode.Get()==mode) PrepareDedicated(mode); }
        catch(const std::exception& e) {
            ResetOffer();
            Log<LogLevel::Normal>(STR("[NETWORK-ID-SYNC] Preparation deferred to welcome: {}\n"),ToWideSafe(e.what()));
        }
    }, options);
    // If an early InitGameState preceded registry readiness, retry once
    // at map completion. No game-thread polling and no UObject work in async.
    if(Storefront::IsDedicatedServer()) {
        options.HookName=TEXT("RegistryWelcomeMapReady");
        ReadyHook=Hook::RegisterLoadMapPostCallback([](auto& iteration,auto*,FWorldContext& context,auto&&...) {
            if(!iteration.GetOriginalFunctionCallResult() || Encoding.valid() || !Offer.Token.empty()) return;
            try {
                auto* mode=static_cast<AGameModeBase*>(Mode.Get());
                if(mode && mode->GetWorld()==context.GetThisCurrentWorld().Get()) PrepareDedicated(mode);
            } catch(...) { ResetOffer(); }
        },options);
    }
    options.HookName = TEXT("RegistryPreJoinIds");
    MapHook = Hook::RegisterLoadMapPreCallback([](auto& info, UEngine*, FWorldContext& context, FURL url, UPendingNetGame* pending, FString& error) {
        if (!pending || !Read || !Align) return;
        NetworkIdentityState::SetAuthorityOrderProof({});
        const auto& chars = url.RedirectURL.GetCharArray();
        if (chars.Num() <= 1) return;
        try {
            NetworkIdentitySync::Require(chars.GetData() && chars.Num() <= static_cast<int32>(NetworkIdentitySync::MaxWelcome + 1)
                && chars.GetData()[chars.Num() - 1] == 0, "Invalid native welcome string");
            const auto token = RC::to_string(RC::StringType(chars.GetData(), chars.Num() - 1));
            if (token.starts_with(FailurePrefix)) throw NetworkIdentitySync::Incompatible("Authority mapping is unavailable; native handling retained");
            if (!token.starts_with(NetworkIdentitySync::WelcomePrefix) && !token.starts_with(NetworkIdentitySync::LegacyWelcomePrefix)) return;
            NetworkIdentitySync::Compatible(NetworkIdle(context), "Existing network world retained; live registry IDs were not changed");
            nlohmann::json local;
            try { local = Read(); } catch(const std::exception& problem) { throw NetworkIdentitySync::Incompatible(problem.what()); }
            auto decoded = NetworkIdentityWelcome::DecodeBestEffort(token, local);
            const auto& authority = decoded.Document;
            const auto buildIt = authority.find("runeSchemaBuild");
            const auto remoteBuild = (buildIt != authority.end() && buildIt->is_string())
                ? buildIt->get_ref<const std::string&>() : std::string{};
            const bool buildMatched = !remoteBuild.empty() && remoteBuild == PS::BuildInfo::Version;
            if (!buildMatched)
                Log<LogLevel::Normal>(STR("[NETWORK-ID-SYNC][BUILD-NOTICE] Server RuneSchema build ('{}') differs from local ('{}'); aligning every compatible registry lane automatically.\n"),
                    ToWideSafe(remoteBuild.empty() ? "<unspecified>" : remoteBuild), ToWideSafe(PS::BuildInfo::Version));
            if(authority.value("telemetryOmitted",false))
                Log<LogLevel::Normal>(STR("[RS-NET-002] [NETWORK-ID-SYNC][TELEMETRY-REDUCED] Optional source metadata was reduced to fit the native welcome; shared-ID alignment continues normally.\n"));
            if(authority.contains("sourceVersions")&&local.contains("sourceVersions"))
                for(const auto& [owner,version]:authority.at("sourceVersions").items())
                    if(local.at("sourceVersions").contains(owner)&&local.at("sourceVersions").at(owner)!=version)
                        Log<LogLevel::Normal>(STR("[RS-NET-002] [NETWORK-ID-SYNC][CONTENT-NOTICE] Mod '{}' version differs from the server (server='{}', local='{}'); matching registry lanes still align automatically.\n"),
                            ToWideSafe(owner), ToWideSafe(version.get<std::string>()), ToWideSafe(local.at("sourceVersions").at(owner).get<std::string>()));
            if(!authority.at("registryOwners").empty()&&local.at("registryOwners") != authority.at("registryOwners"))
                Log<LogLevel::Normal>(STR("[RS-NET-002] [NETWORK-ID-SYNC][CONTENT-NOTICE] Mod definitions or versions differ from the server; matching registry lanes still align automatically.\n"));
            auto plan = NetworkIdentitySync::PlanBestEffort(local, authority, std::move(decoded.SkippedLanes));
            if (plan.AlignedLanes.empty()) {
                std::string summary;
                for (const auto& [laneKey, reason] : plan.SkippedLanes) {
                    if (!summary.empty()) summary += "; ";
                    summary += laneKey + " (" + reason + ")";
                }
                if (summary.empty()) summary = "No shared modded lanes required alignment";
                throw NetworkIdentitySync::Incompatible(summary);
            }
            const auto& order = plan.Order;
            std::size_t moved = 0;
            for (const auto& [key, rows] : order) for (std::size_t i = 0; i < rows.size(); ++i) moved += rows[i] != i;
            const bool changed = moved != 0;
            const bool fullMatch = buildMatched && plan.SkippedLanes.empty() && plan.FixedLanesMatched;
            ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [NETWORK-ID-SYNC][PLAN] build={} aligned={} skipped={} moved={}\n"),
                ToWideSafe(PS::BuildInfo::Version), plan.AlignedLanes.size(), plan.SkippedLanes.size(), moved);
            NetworkIdentitySync::Permutations undo;
            if (changed) {
                for (const auto& [key, rows] : order) { auto& inverse = undo[key]; inverse.resize(rows.size()); for (std::size_t i = 0; i < rows.size(); ++i) inverse[rows[i]] = i; }
                Align(order);
            }
            try {
                if (changed) NetworkIdentityWelcome::VerifyApplied(local, order, Read());
                if (fullMatch) {
                    PublishAuthority(authority);
                } else if (authority.at("lanes").contains("BUILDING")
                    && std::find(plan.AlignedLanes.begin(), plan.AlignedLanes.end(), "BUILDING") != plan.AlignedLanes.end()) {
                    const auto& buildingLane = authority.at("lanes").at("BUILDING");
                    NetworkIdentityState::SetAuthorityBuildingCount(
                        buildingLane.at("prefixCount").get<std::size_t>() + buildingLane.at("entries").size());
                }
            } catch (const std::exception& problem) {
                if (changed) Align(undo);
                // A failed live audit must stop this join, even for an Incompatible exception.
                throw std::runtime_error(problem.what());
            }
            std::size_t clientExtras = 0;
            for (const auto& key : plan.AlignedLanes) {
                const auto localSize = local.at("lanes").at(key).at("entries").size();
                const auto serverSize = authority.at("lanes").at(key).at("entries").size();
                if (localSize > serverSize) clientExtras += localSize - serverSize;
            }
            if (fullMatch) {
                ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [NETWORK-ID-SYNC][{}] {} native registry lanes verified before LoadMap/SendJoin; protected IDs retained; {} client-only entries retained locally.\n"),
                    changed ? STR("SYNCHRONIZED") : STR("MATCH"), plan.AlignedLanes.size(), clientExtras);
            } else {
                std::string skippedSummary;
                for (const auto& [laneKey, reason] : plan.SkippedLanes) {
                    if (!skippedSummary.empty()) skippedSummary += ", ";
                    skippedSummary += laneKey;
                }
                for (const auto& fixedKey : plan.DifferingFixedLanes) {
                    if (!skippedSummary.empty()) skippedSummary += ", ";
                    skippedSummary += "fixed:" + fixedKey;
                }
                if (skippedSummary.empty() && !buildMatched) skippedSummary = "build-difference";
                ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [NETWORK-ID-SYNC][PARTIAL] Aligned {} registry lane(s) before join ({} client-only entries retained locally); skipped [{}]; entry continues normally.\n"),
                    plan.AlignedLanes.size(), clientExtras, ToWideSafe(skippedSummary));
            }
        } catch (const NetworkIdentitySync::Incompatible& problem) {
            Log<LogLevel::Warning>(STR("[RS-NET-002] [NETWORK-ID-SYNC][CONTENT-WARNING] {}; alignment skipped, native entry remains available.\n"), ToWideSafe(problem.what()));
        } catch (const std::exception& problem) {
            error = FString(ToWideSafe((std::string("RuneSchema registry synchronization failed: ") + problem.what()).c_str()));
            info.TrySetReturnValue(false); info.PreventOriginalFunctionCall();
            Log<LogLevel::Warning>(STR("[NETWORK-ID-SYNC][JOIN-REJECTED] {}\n"), ToWideSafe(problem.what()));
        }
    }, options);
    if (WorldHook == Hook::ERROR_ID || MapHook == Hook::ERROR_ID) { Stop(); throw std::runtime_error("Native registry synchronization hooks are unavailable"); }
    Log<LogLevel::Normal>(STR("[NETWORK-ID-SYNC][READY] Executable welcome contract verified; authority and client pre-join hooks registered.\n"));
    TArray<UObject*> modes;
    UECustom::UObjectGlobals::GetObjectsOfClass(AGameModeBase::StaticClass(), modes, true);
    for (auto* object : modes) if (object && !object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed | RF_FinishDestroyed))) {
        auto* mode = static_cast<AGameModeBase*>(object);
        if (mode->GetWorld()) Install(mode);
    }
}
void Stop() noexcept {
    NetworkIdentityState::SetAuthorityOrderProof({});
    Unpatch();
    for (auto* hook : {&WorldHook, &MapHook, &ReadyHook}) if (*hook != Hook::ERROR_ID) { Hook::UnregisterCallback(*hook); *hook = Hook::ERROR_ID; }
    ResetOffer();
    Read = {}; Align = {}; Inspect={};
}
}
