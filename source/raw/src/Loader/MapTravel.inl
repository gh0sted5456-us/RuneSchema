// Included in DragonWildsSpawnLoader.cpp, on the game thread only.
namespace {
    struct ToolMapTravelJob {
        std::function<void()> Authorize;
        PS::WeakObjectHandle World,Controller,Pawn,Anchor,Source,Service;
        PS::MapProjection::Projection Projection;PS::MapProjection::Point Point;
        PS::MapLanding::Position Landing;PS::MapTravel::Gate Gate;
        PS::MapTravel::LandingProbe GroundProbe;
        std::optional<double> TerrainReference,AuthoredFloor,GroundHint,DirectSurface;
        std::vector<PS::WeakObjectHandle> TerrainIgnored;
        double Radius=0,HalfHeight=0,GroundZ=0;bool NearMarker=false,DirectCoordinates=false;
        uint64_t Generation=0;std::chrono::steady_clock::time_point Next{},NextProgress{};
        std::string Phase;
        std::string LastGroundError;
        size_t Candidate=0;
        // Travel notices: mods that opted in, and whether BeforeTravel was sent (AfterTravel must follow).
        std::vector<PS::WeakObjectHandle> Listeners;bool Notified=false,LongJump=false;
    };
    std::optional<ToolMapTravelJob> g_mapTravel;
    std::int64_t ToolMapTravelTime(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
    void ToolMapTravelProgress(const char* phase,const char* status){
        if(!g_mapTravel)return;auto& job=*g_mapTravel;const auto now=std::chrono::steady_clock::now();
        if(job.Phase==phase&&now<job.NextProgress)return;
        if(job.Phase!=phase)PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [HELPY][MAP-TRAVEL] phase={} target=({:.0f},{:.0f}) elapsed_ms={}\n"),
            PS::ToWideSafe(phase),job.Point.X,job.Point.Y,ToolMapTravelTime()-job.Gate.Began);
        job.Phase=phase;job.NextProgress=now+std::chrono::milliseconds(500);
        PS::SpawnToolRequests::Progress(status,{{"MapTravel",{{"Phase",phase},{"ElapsedSeconds",std::max<std::int64_t>(0,ToolMapTravelTime()-job.Gate.Began)/1000},
            {"Committed",job.Gate.Committed}}}});
    }
    bool ToolMapTravelAlive(UObject* object){return object&&!object->HasAnyFlags(static_cast<EObjectFlags>(RF_BeginDestroyed|RF_FinishDestroyed));}
    bool ToolMapTravelTeleporting(UObject* pawn){ActorHelper::FunctionCall call(pawn,TEXT("/Script/Dominion.DominionPlayerCharacter:IsTeleporting"));call.Invoke();return call.Result<bool>();}
    void ToolMapTravelReset(bool destroy=true){
        if(!g_mapTravel)return;
        // Only our transient, non-replicated actor is ever retired. During DLL
        // destruction do not call ProcessEvent against a shutting-down engine.
        if(destroy){
            if(auto* source=g_mapTravel->Source.Get();ToolMapTravelAlive(source)){
                try{ActorHelper::FunctionCall off(source,TEXT("/Script/Engine.WorldPartitionStreamingSourceComponent:DisableStreamingSource"));off.Invoke();}catch(...){}
                try{ActorHelper::FunctionCall killComp(source,TEXT("/Script/Engine.ActorComponent:K2_DestroyComponent"));killComp.Arg(TEXT("Object"),source).Invoke();}catch(...){}
            }
            if(auto* actor=g_mapTravel->Anchor.Get();ToolMapTravelAlive(actor)&&actor->IsA<AActor>())try{ActorHelper::DestroyActor(static_cast<AActor*>(actor));}catch(...){}
        }
        g_mapTravel.reset();
    }
    // Optional travel notices for mods (docs/HELPY-MAP-TRAVEL.md, "Travel notices"). An object opts
    // in with a true bool bRuneSchemaTravelListener: the GameState, the travelling pawn, its controller,
    // or a component on one of them. At most 64 listeners; weak handles, so a listener may go away.
    constexpr size_t ToolMapTravelMaxListeners=64;
    std::vector<PS::WeakObjectHandle> ToolMapTravelListeners(UWorld* world,UObject* controller,UObject* pawn){
        std::vector<PS::WeakObjectHandle> found;
        auto* componentType=ActorHelper::ResolveClass(TEXT("/Script/Engine.ActorComponent"));
        const auto consider=[&](UObject* object){
            if(found.size()>=ToolMapTravelMaxListeners||!ToolMapTravelAlive(object)||object->GetWorld()!=world)return;
            auto* flag=CastField<FBoolProperty>(PropertyHelper::GetPropertyByName(object->GetClassPrivate(),TEXT("bRuneSchemaTravelListener")));
            if(!flag||flag->GetArrayDim()!=1||!flag->GetPropertyValue(flag->ContainerPtrToValuePtr<void>(object)))return;
            if(std::any_of(found.begin(),found.end(),[&](const PS::WeakObjectHandle& handle){return handle.Get()==object;}))return;
            found.emplace_back(object);
        };
        const auto withComponents=[&](UObject* owner){
            if(!ToolMapTravelAlive(owner))return;
            consider(owner);
            if(componentType&&owner->IsA<AActor>())for(auto* component:static_cast<AActor*>(owner)->GetComponentsByClass(componentType))consider(component);
        };
        withComponents(ActorHelper::GetObjectRef(world,TEXT("GameState")));
        withComponents(controller);withComponents(pawn);
        return found;
    }
    // Exactly (Player: Actor, Destination: Vector, <flag>: bool), no return, not a network event.
    // nullptr when the listener doesn't implement it; throws when it does but with another shape.
    UFunction* ToolMapTravelNoticeFunction(UObject* listener,const TCHAR* name,const TCHAR* flag){
        auto* function=listener->GetFunctionByNameInChain(name);if(!function)return nullptr;
        auto* actorType=ActorHelper::ResolveClass(TEXT("/Script/Engine.Actor"));
        bool valid=actorType&&!function->HasAnyFunctionFlags(FUNC_Net)&&!function->GetReturnProperty();size_t count=0;
        try{DragonWilds::ReflectedContract::Frame(function);}catch(...){valid=false;}
        for(auto* property:TFieldRange<FProperty>(function,EFieldIterationFlags::Default))if(property->HasAnyPropertyFlags(CPF_Parm)){
            ++count;
            valid&=DragonWilds::ReflectedContract::Input(property,function)&&!property->HasAnyPropertyFlags(CPF_OutParm|CPF_ReturnParm|CPF_ReferenceParm);
            const auto fname=property->GetFName();
            if(fname==FName(TEXT("Player"),FNAME_Add)){auto* object=CastField<FObjectPropertyBase>(property);valid&=object&&property->GetElementSize()==sizeof(UObject*)&&object->GetPropertyClass().Get()==actorType;}
            else if(fname==FName(TEXT("Destination"),FNAME_Add)){auto* vector=CastField<FStructProperty>(property);valid&=vector&&vector->GetStruct()&&vector->GetStruct()->GetPathName()==TEXT("/Script/CoreUObject.Vector");}
            else if(fname==FName(flag,FNAME_Add))valid&=CastField<FBoolProperty>(property)&&property->GetElementSize()==1;
            else valid=false;
        }
        if(!valid||count!=3)throw std::runtime_error("expects (Player: Actor, Destination: Vector, "+RC::to_string(RC::StringType(flag))+": Boolean) with no return value");
        return function;
    }
    // Snapshot of weak identities: one listener may destroy itself or another. Failures are logged and
    // never stop or undo the journey.
    void ToolMapTravelNotify(const std::vector<PS::WeakObjectHandle>& listeners,UObject* world,const TCHAR* name,const TCHAR* flag,UObject* pawn,const PS::MapLanding::Position& at,bool value){
        for(const auto& handle:listeners){
            auto* listener=handle.Get();
            if(!ToolMapTravelAlive(listener)||!ToolMapTravelAlive(world)||listener->GetWorld()!=world)continue;
            try{
                auto* function=ToolMapTravelNoticeFunction(listener,name,flag);if(!function)continue;
                ActorHelper::FunctionCall(listener,function).Arg(TEXT("Player"),static_cast<UObject*>(ToolMapTravelAlive(pawn)?pawn:nullptr))
                    .Arg(TEXT("Destination"),FVector(at.X,at.Y,at.Z)).Arg(flag,value).Invoke();
            }catch(const std::exception& error){
                PS::Log<LogLevel::Warning>(STR("[HELPY][MAP-TRAVEL] travel listener {} {} skipped: {}\n"),
                    PS::ToWideSafe(ToolMapTravelAlive(listener)?RC::to_string(listener->GetClassPrivate()->GetPathName()):std::string("(gone)")),name,PS::ToWideSafe(error.what()));
            }
        }
    }
    void ToolMapTravelFinish(const std::string& status,bool arrived=false){
        auto result=PS::SpawnToolRequests::Read();result["Status"]=status;
        if(g_mapTravel){
            if(arrived){
                auto* pawn=g_mapTravel->Pawn.Get();
                const bool loaded=ToolMapTravelAlive(pawn) && PS::PlayerControlRecovery::Detail::ReadBool(
                    pawn,TEXT("bWorldLoadedAroundCharacter"),false);
                PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [HELPY][MAP-TRAVEL] arrived=true elapsed_ms={} world_loaded_confirmed={} status={}\n"),
                    ToolMapTravelTime()-g_mapTravel->Gate.Began,loaded,PS::ToWideSafe(status));
            }
            else PS::Log<LogLevel::Warning>(STR("[HELPY][MAP-TRAVEL] stopped committed={} elapsed_ms={} status={}\n"),
                g_mapTravel->Gate.Committed,ToolMapTravelTime()-g_mapTravel->Gate.Began,PS::ToWideSafe(status));
        }
        // Every BeforeTravel gets its AfterTravel, whether or not the player arrived.
        if(g_mapTravel&&g_mapTravel->Notified){
            g_mapTravel->Notified=false;const auto listeners=g_mapTravel->Listeners;const auto landing=g_mapTravel->Landing;
            ToolMapTravelNotify(listeners,g_mapTravel->World.Get(),TEXT("RuneSchemaAfterTravel"),TEXT("Arrived"),g_mapTravel->Pawn.Get(),landing,arrived);
        }
        if(arrived&&g_mapTravel)if(auto* pawn=g_mapTravel->Pawn.Get();ToolMapTravelAlive(pawn)){
            const auto at=ActorHelper::GetActorLocation(static_cast<AActor*>(pawn));
            result["MapPoint"]={{"GroundAvailable",true},{"Location",{g_mapTravel->Landing.X,g_mapTravel->Landing.Y,g_mapTravel->GroundZ}}};
            result["PlayerLocation"]={at.X(),at.Y(),at.Z()};
        }
        ToolMapTravelReset();PS::SpawnToolRequests::Publish(std::move(result));
    }
    UFunction* ToolMapTravelContract(UObject* service,bool named){
        using namespace DragonWilds::ReflectedContract;
        const auto* path=named?TEXT("/Script/Dominion.TeleportationSubsystem:TeleportToNamedLocation")
            :TEXT("/Script/Dominion.TeleportationSubsystem:TeleportWithParams");
        auto* function=UECustom::UObjectGlobals::StaticFindObject<UFunction*>(nullptr,nullptr,path,false);
        if(!service||!function||Count(function)!=(named?7:4))throw std::runtime_error("The native teleport service contract is unavailable; no teleport attempted");
        const auto field=[&](const TCHAR* name){return function->FindProperty(FName(name,FNAME_Find));};
        auto* player=CastField<FObjectProperty>(field(TEXT("PlayerCharacter")));
        auto* callback=CastField<FDelegateProperty>(field(TEXT("TeleportSuccessCallbackDelegate")));
        auto* returned=CastField<FBoolProperty>(function->GetReturnProperty());
        if(!Input(player,function)||!Input(callback,function)||!Output(returned,function))
            throw std::runtime_error("The native teleport parameters changed; no teleport attempted");
        if(named){
            auto* name=CastField<FNameProperty>(field(TEXT("LocationName")));
            auto* loading=CastField<FBoolProperty>(field(TEXT("bShowLoadingScreen")));
            auto* graveyard=CastField<FObjectProperty>(field(TEXT("OptionalGraveyard")));
            auto* type=field(TEXT("OptionalTeleportType"));
            UEnum* enumeration=nullptr;
            if(auto* value=CastField<FEnumProperty>(type))enumeration=value->GetEnum();
            else if(auto* value=CastField<FByteProperty>(type))enumeration=value->GetEnum().Get();
            if(!Input(name,function)||name->GetElementSize()!=sizeof(FName)||!Input(loading,function)
                ||!Input(graveyard,function)||!Input(type,function)||!enumeration
                ||enumeration->GetPathName()!=TEXT("/Script/Dominion.ETeleportationType"))
                throw std::runtime_error("The native Dragon Gate travel parameters changed; no teleport attempted");
            return function;
        }
        auto* params=CastField<FStructProperty>(field(TEXT("TeleportParams")));
        if(!Input(params,function)||!params->GetStruct()||params->GetStruct()->GetPathName()!=TEXT("/Script/Dominion.PlayerTeleportParams"))
            throw std::runtime_error("The native teleport parameters changed; no teleport attempted");
        auto* structure=params->GetStruct().Get();
        for(const auto* name:{TEXT("TargetLocation"),TEXT("TargetRotation"),TEXT("bShowLoadingScreen"),TEXT("bNoCheck"),TEXT("bIsATest"),TEXT("TeleportationType")}){
            auto* field=PropertyHelper::GetPropertyByName(structure,name);
            if(!Fits(field,structure->GetPropertiesSize()))throw std::runtime_error("Native teleport fields are unavailable; no teleport attempted");
        }
        for(const auto* name:{TEXT("bShowLoadingScreen"),TEXT("bNoCheck"),TEXT("bIsATest")})
            if(!CastField<FBoolProperty>(PropertyHelper::GetPropertyByName(structure,name)))throw std::runtime_error("Native teleport safety flags changed type");
        auto* location=CastField<FStructProperty>(PropertyHelper::GetPropertyByName(structure,TEXT("TargetLocation")));
        auto* rotation=CastField<FStructProperty>(PropertyHelper::GetPropertyByName(structure,TEXT("TargetRotation")));
        if(!location||!rotation||!location->GetStruct()||!rotation->GetStruct()
            ||location->GetStruct()->GetPathName()!=TEXT("/Script/CoreUObject.Vector")
            ||rotation->GetStruct()->GetPathName()!=TEXT("/Script/CoreUObject.Rotator"))throw std::runtime_error("Native teleport coordinate types changed");
        return function;
    }
    void ToolMapTravelBegin(std::function<void()> authorize,UWorld* world,UObject* controller,AActor* pawn,const PS::MapProjection::Projection& projection,PS::MapProjection::Point point,bool nearby,std::optional<double> groundHint={},std::optional<double> authoredFloor={},bool directCoordinates=false){
        if(g_mapTravel)throw std::runtime_error("A map journey is already active");
        if(!world||!controller||!pawn||!projection.Contains(point)||pawn->GetWorld()!=world)throw std::runtime_error("Map travel has no valid player/world");
        auto* playerClass=ActorHelper::ResolveClass(TEXT("/Script/Dominion.DominionPlayerCharacter"));
        if(!playerClass||!pawn->IsA(playerClass))throw std::runtime_error("The selected pawn is not a native player character; no teleport attempted");
        if(ToolMapTravelTeleporting(pawn))throw std::runtime_error("This player is already teleporting; wait for native travel to finish");
        auto* capsule=ActorHelper::GetObjectRef(pawn,TEXT("CapsuleComponent"));if(!capsule)throw std::runtime_error("Player capsule is unavailable");
        ActorHelper::FunctionCall height(capsule,TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight"));height.Invoke();
        ActorHelper::FunctionCall width(capsule,TEXT("/Script/Engine.CapsuleComponent:GetScaledCapsuleRadius"));width.Invoke();
        const double halfHeight=height.Result<float>(),radius=width.Result<float>();
        if(!std::isfinite(radius)||!std::isfinite(halfHeight)||radius<1||radius>500||halfHeight<radius||halfHeight>1000)throw std::runtime_error("Player collision bounds are invalid");
        auto* type=ActorHelper::ResolveClass(TEXT("/Script/Dominion.TeleportationSubsystem"));
        auto* library=ActorHelper::ResolveObject(TEXT("/Script/Engine.Default__SubsystemBlueprintLibrary"));
        if(!type||!library)throw std::runtime_error("Native world-subsystem lookup is unavailable; no teleport attempted");
        ActorHelper::FunctionCall get(library,TEXT("/Script/Engine.SubsystemBlueprintLibrary:GetWorldSubsystem"));get.Arg(TEXT("ContextObject"),static_cast<UObject*>(world)).Arg(TEXT("Class"),type).Invoke();
        auto* service=get.Result<UObject*>();if(!type||!service||!service->IsA(type))throw std::runtime_error("Native teleport service is not available in this world");
        ToolMapTravelContract(service,authoredFloor.has_value());
        auto* anchorClass=ActorHelper::ResolveClass(TEXT("/Script/Engine.TargetPoint"));
        auto* sourceClass=ActorHelper::ResolveClass(TEXT("/Script/Engine.WorldPartitionStreamingSourceComponent"));
        if(!anchorClass||!sourceClass)throw std::runtime_error("Destination streaming support is unavailable");
        ToolMapTravelJob job;job.Authorize=std::move(authorize);job.World=PS::WeakObject(world);job.Controller=PS::WeakObject(controller);job.Pawn=PS::WeakObject(pawn);job.Service=PS::WeakObject(service);
        job.Point=point;job.Projection=projection;job.Radius=radius;job.HalfHeight=halfHeight;job.NearMarker=nearby;job.AuthoredFloor=authoredFloor;job.GroundHint=groundHint;job.DirectCoordinates=directCoordinates;
        job.Gate=PS::MapTravel::Gate(ToolMapTravelTime());job.Generation=PS::SpawnToolRequests::Generation.load();g_mapTravel=std::move(job);
        try{
            const auto origin=ActorHelper::GetActorLocation(pawn);
            auto* anchor=ActorHelper::SpawnActor(world,anchorClass,FVector(point.X,point.Y,std::clamp(authoredFloor.value_or(groundHint.value_or(origin.Z())),projection.MinZ,projection.MaxZ)),FRotator{},[](AActor* actor){
                actor->SetFlags(RF_Transient);ActorHelper::FunctionCall replicate(actor,TEXT("/Script/Engine.Actor:SetReplicates"));replicate.Arg(TEXT("bInReplicates"),false).Invoke();
            });
            if(!anchor)throw std::runtime_error("Could not create a destination streaming anchor");g_mapTravel->Anchor=PS::WeakObject(anchor);
            if(!ActorHelper::GetObjectRef(anchor,TEXT("RootComponent")))throw std::runtime_error("Destination anchor has no scene root");
            ActorHelper::FunctionCall add(anchor,TEXT("/Script/Engine.Actor:AddComponentByClass"));add.Arg(TEXT("Class"),sourceClass).Arg(TEXT("bManualAttachment"),true).Arg(TEXT("RelativeTransform"),FTransform{}).Arg(TEXT("bDeferredFinish"),true).Invoke();
            auto* source=add.Result<UObject*>();if(!source||!source->IsA(sourceClass)||source->GetOuterPrivate()!=anchor)throw std::runtime_error("Could not create an owned destination streaming source");
            g_mapTravel->Source=PS::WeakObject(source);source->SetFlags(RF_Transient);
            auto* state=PropertyHelper::GetPropertyByName(source->GetClassPrivate(),TEXT("TargetState"));
            if(!CastField<FEnumProperty>(state))throw std::runtime_error("Streaming activation state is unavailable");
            PropertyHelper::CopyJsonValueToContainer(source,state,"Activated");
            ActorHelper::FunctionCall finish(anchor,TEXT("/Script/Engine.Actor:FinishAddComponent"));finish.Arg(TEXT("Component"),source).Arg(TEXT("bManualAttachment"),true).Arg(TEXT("RelativeTransform"),FTransform{}).Invoke();
            // This is an ActorComponent: its provider uses the owning actor, not scene attachment.
            ActorHelper::FunctionCall owner(source,TEXT("/Script/Engine.ActorComponent:GetOwner"));owner.Invoke();
            const auto at=ActorHelper::GetActorLocation(anchor);
            if(owner.Result<UObject*>()!=anchor||anchor->GetWorld()!=world||!std::isfinite(at.X())||!std::isfinite(at.Y())||!std::isfinite(at.Z())||std::abs(at.X()-point.X)>2||std::abs(at.Y()-point.Y)>2)
                throw std::runtime_error("Destination streaming source owner/location could not be verified");
            ActorHelper::FunctionCall enable(source,TEXT("/Script/Engine.WorldPartitionStreamingSourceComponent:EnableStreamingSource"));enable.Invoke();
            ActorHelper::FunctionCall enabled(source,TEXT("/Script/Engine.WorldPartitionStreamingSourceComponent:IsStreamingSourceEnabled"));enabled.Invoke();
            if(!enabled.Result<bool>())throw std::runtime_error("The destination streaming source did not enable");
            ToolMapTravelProgress("Preparing","Loading destination terrain...");
        }catch(...){ToolMapTravelReset();throw;}
    }
    bool ToolMapTravelPump(UWorld* activeWorld){
        if(!g_mapTravel)return false;
        if(g_mapTravel->Generation!=PS::SpawnToolRequests::Generation.load()){ToolMapTravelReset();return false;}
        const auto now=std::chrono::steady_clock::now();if(now<g_mapTravel->Next)return true;
        static PS::SlowWork::Meter timing;PS::SlowWork::Scope scope(timing,"helpy.map.travel");
        g_mapTravel->Next=now+std::chrono::milliseconds(g_mapTravel->Gate.Committed?100:20);
        try{
            auto& job=*g_mapTravel;auto* world=job.World.Get();auto* controller=job.Controller.Get();auto* pawnObject=job.Pawn.Get();auto* source=job.Source.Get();
            const bool valid=activeWorld&&world==activeWorld&&ToolMapTravelAlive(world)&&GetGameMode(activeWorld)&&ToolMapTravelAlive(controller)&&ToolMapTravelAlive(pawnObject)&&ToolMapTravelAlive(source)
                &&ActorHelper::GetObjectRef(controller,TEXT("Pawn"))==pawnObject;
            if(!valid){ToolMapTravelFinish("Map travel stopped because the world or selected character changed.");return true;}
            auto* pawn=static_cast<AActor*>(pawnObject);
            const bool cancelled=PS::SpawnToolRequests::CancelRequested.exchange(false);
            if(cancelled&&!job.Gate.Committed){ToolMapTravelFinish("Map travel cancelled before departure; the player was not moved.");return true;}
            ActorHelper::FunctionCall completed(source,TEXT("/Script/Engine.WorldPartitionStreamingSourceComponent:IsStreamingCompleted"));completed.Invoke();
            bool streamingReady=completed.Result<bool>();
            if(streamingReady&&!job.Gate.Committed){
                const auto customLevels=PS::PlayerControlRecovery::Detail::LocalReady::LocalLevelsAt(
                    RC::to_string(activeWorld->GetPathName()),job.Point.X,job.Point.Y);
                if(!customLevels.empty()&&!PS::PlayerControlRecovery::Detail::LocalReady::Visible(activeWorld,customLevels))
                    streamingReady=false;
            }
            const auto step=job.Gate.Poll(ToolMapTravelTime(),valid,streamingReady);
            if(step==PS::MapTravel::Gate::Step::Expired){ToolMapTravelFinish(job.Gate.Committed?"Native map travel did not confirm arrival within 60 seconds. Check the player in game before retrying; no second teleport was issued.":"Destination did not become collision-ready within 30 seconds; the player was not moved. "+job.LastGroundError);return true;}
            if(step==PS::MapTravel::Gate::Step::Invalidated){ToolMapTravelFinish("Map travel was invalidated before completion.");return true;}
            if(job.Gate.Committed){
                ToolMapTravelProgress("Travelling","Native travel in progress; waiting for confirmed arrival...");
                const auto at=ActorHelper::GetActorLocation(pawn);
                if((!job.AuthoredFloor||streamingReady)&&!ToolMapTravelTeleporting(pawn)
                    &&PS::MapTravel::Arrived(job.Landing,{at.X(),at.Y(),at.Z()},job.HalfHeight))
                    ToolMapTravelFinish(std::format("Teleported the selected player via native travel to X {:.0f}, Y {:.0f}, Z {:.0f}.",at.X(),at.Y(),at.Z()),true);
                return true;
            }
            if(step!=PS::MapTravel::Gate::Step::Probe){job.GroundProbe={};job.TerrainReference.reset();job.DirectSurface.reset();job.TerrainIgnored.clear();ToolMapTravelProgress("Preparing","Loading destination terrain...");return true;}
            ToolMapTravelProgress("Checking ground","Checking safe landing and player clearance...");
            bool groundContractFailed=false;
            try{
                auto candidate=job.Point;
                if(!job.AuthoredFloor){
                    const auto candidates=PS::MapLanding::TravelCandidates(job.Point,job.NearMarker);
                    candidate=candidates[job.Candidate%candidates.size()];
                }
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(2);bool queried=false;
                job.Landing=job.GroundProbe.Resolve(job.Projection,candidate,job.Radius,job.HalfHeight,[&](PS::MapProjection::Point sample,double top,double bottom,std::optional<double> reference){
                    if(queried&&std::chrono::steady_clock::now()>=deadline)throw PS::MapTravel::LandingProbe::Yield{};
                    queried=true;FVector hit{};std::string error;
                    if(!reference)reference=job.AuthoredFloor;
                    if(!reference&&job.DirectCoordinates&&job.GroundHint.has_value()){
                        if(UECustom::UKismetSystemLibrary::FindGroundSurface(activeWorld,FVector(sample.X,sample.Y,top),FVector(sample.X,sample.Y,bottom),{pawn},hit,error,job.GroundHint))
                            return PS::MapLanding::Position{hit.X(),hit.Y(),hit.Z()};
                        if(!error.empty()){groundContractFailed=true;throw std::runtime_error(error);}
                    }
                    // Discover one terrain obstruction per slice, rather than
                    // running up to sixteen full-height queries in one tick.
                    if(!reference){
                        if(!job.TerrainReference){
                            std::vector<AActor*> ignored{pawn};
                            for(const auto& handle:job.TerrainIgnored)if(auto* actor=handle.Get();ToolMapTravelAlive(actor)&&actor->IsA<AActor>())ignored.push_back(static_cast<AActor*>(actor));
                            auto* landscape=ActorHelper::ResolveClass(TEXT("/Script/Landscape.LandscapeHeightfieldCollisionComponent"));
                            if(!landscape){groundContractFailed=true;throw std::runtime_error("Terrain collision metadata is unavailable");}
                            UObject* component=nullptr;
                            const bool found=PS::Grounding::QuerySurface([&](bool complex){
                                if(!error.empty())return false;
                                return UECustom::UKismetSystemLibrary::LineTraceGround(activeWorld,FVector(sample.X,sample.Y,top),FVector(sample.X,sample.Y,bottom),ignored,hit,error,&component,complex);
                            });
                            if(!found){
                                if(error.empty()&&job.DirectSurface.has_value()){
                                    job.TerrainReference=*job.DirectSurface;
                                }else{
                                    groundContractFailed=!error.empty();throw std::runtime_error(error.empty()?"No blocking terrain surface":error);
                                }
                            }else{
                                if(!ToolMapTravelAlive(component)||component->GetWorld()!=activeWorld){groundContractFailed=true;throw std::runtime_error("Terrain collision owner could not be verified");}
                                if(component->IsA(landscape)){
                                    if(!std::isfinite(hit.X())||!std::isfinite(hit.Y())||!std::isfinite(hit.Z())||hit.Z()<bottom||hit.Z()>top||std::abs(hit.X()-sample.X)>1||std::abs(hit.Y()-sample.Y)>1){groundContractFailed=true;throw std::runtime_error("Terrain hit lies outside the destination column");}
                                    job.TerrainReference=hit.Z();
                                }else{
                                    if(!job.DirectSurface.has_value()&&std::isfinite(hit.X())&&std::isfinite(hit.Y())&&std::isfinite(hit.Z())&&hit.Z()>=bottom&&hit.Z()<=top&&std::abs(hit.X()-sample.X)<=1&&std::abs(hit.Y()-sample.Y)<=1)
                                        job.DirectSurface=hit.Z();
                                    auto* actor=component->GetOuterPrivate();
                                    if(job.DirectSurface.has_value()&&job.TerrainIgnored.size()>=16){
                                        job.TerrainReference=*job.DirectSurface;
                                    }else{
                                        if(!ToolMapTravelAlive(actor)||!actor->IsA<AActor>()||actor->GetWorld()!=activeWorld||std::find(ignored.begin(),ignored.end(),actor)!=ignored.end()||job.TerrainIgnored.size()>=16){groundContractFailed=true;throw std::runtime_error("Destination terrain search could not advance safely");}
                                        job.TerrainIgnored.push_back(PS::WeakObject(actor));throw PS::MapTravel::LandingProbe::Yield{};
                                    }
                                }
                            }
                        }
                        reference=job.TerrainReference;
                        if(std::chrono::steady_clock::now()>=deadline)throw PS::MapTravel::LandingProbe::Yield{};
                    }
                    if(!UECustom::UKismetSystemLibrary::FindGroundSurface(activeWorld,FVector(sample.X,sample.Y,top),FVector(sample.X,sample.Y,bottom),{pawn},hit,error,reference)){
                        groundContractFailed=!error.empty();throw std::runtime_error(error.empty()?"No blocking ground surface":error);
                    }
                    return PS::MapLanding::Position{hit.X(),hit.Y(),hit.Z()};
                });
                if(queried&&std::chrono::steady_clock::now()>=deadline)return true;
                // The named call lands at the authored capsule, above the verified floor.
                if(job.AuthoredFloor)job.Landing.Z=*job.AuthoredFloor;
                std::string clearanceError;
                const bool blocked=UECustom::UKismetSystemLibrary::CapsuleBlocked(activeWorld,FVector(job.Landing.X,job.Landing.Y,job.Landing.Z),job.Radius,job.HalfHeight,{pawn},clearanceError);
                if(!clearanceError.empty()){groundContractFailed=true;throw std::runtime_error(clearanceError);}
                if(blocked)throw std::runtime_error(job.AuthoredFloor?"Player clearance blocked at the Dragon Gate arrival point":"Player clearance blocked; checking nearby ground");
                job.GroundZ=job.GroundProbe.Hits[0].Z;
            }catch(const PS::MapTravel::LandingProbe::Yield&){return true;}
            catch(const std::exception& error){
                if(groundContractFailed)throw;
                job.LastGroundError=error.what();job.GroundProbe={};job.TerrainReference.reset();job.DirectSurface.reset();job.TerrainIgnored.clear();job.Candidate++;
                job.Next=std::chrono::steady_clock::now()+std::chrono::milliseconds(100);return true;
            }
            if(job.Authorize)job.Authorize(); // Policy can change while terrain streams.
            PS::SpawnToolRequests::Progress("Ground verified; starting native travel...",{{"MapPoint",{{"GroundAvailable",true},{"Location",{job.Landing.X,job.Landing.Y,job.GroundZ}}}}});
            if(ToolMapTravelTeleporting(pawn)){ToolMapTravelFinish("Another native journey started while preparing this destination; no additional teleport issued.");return true;}
            auto* service=job.Service.Get();if(!ToolMapTravelAlive(service))throw std::runtime_error("Native teleport service changed before departure");
            const bool named=job.AuthoredFloor.has_value();
            // Every journey uses the game's loading screen, so streaming and region changes (weather,
            // environment, mod systems) settle behind it instead of in front of the player. LongJump only
            // tells travel listeners whether this is a long (300 m or more) or nearby hop.
            const auto origin=ActorHelper::GetActorLocation(pawn);
            job.LongJump=named||PS::MapTravel::LongJump({origin.X(),origin.Y(),origin.Z()},job.Landing);
            ActorHelper::FunctionCall teleport(service,ToolMapTravelContract(service,named));
            teleport.Arg(TEXT("PlayerCharacter"),pawn);
            if(named){
                // Match the cooked Dragon Gate call and let the game own its loading screen.
                const FName entrance(PS::ScornedTravel::NativeTarget,FNAME_Find);
                if(entrance.IsNone())throw std::runtime_error("The native Dragon Gate destination disappeared before departure");
                teleport.Arg(TEXT("LocationName"),entrance).Arg(TEXT("bShowLoadingScreen"),true)
                    .JsonArg(TEXT("OptionalTeleportType"),"Teleport");
            }else{
                ActorHelper::FunctionCall rotation(pawn,TEXT("/Script/Engine.Actor:K2_GetActorRotation"));rotation.Invoke();
                const auto facing=rotation.Result<FRotator>();
                teleport.JsonArg(TEXT("TeleportParams"),{{"LocationName","None"},{"TargetLocation",{{"X",job.Landing.X},{"Y",job.Landing.Y},{"Z",job.Landing.Z}}},
                    {"TargetRotation",{{"Pitch",facing.GetPitch()},{"Yaw",facing.GetYaw()},{"Roll",facing.GetRoll()}}},{"bShowLoadingScreen",true},{"bNoCheck",false},{"bIsATest",false},{"TeleportationType","Teleport"},
                    {"bVFXOnTeleportStart",true},{"bVFXOnTeleportEnd",true},{"bDropAnyLoadoutExclusiveEquipment",false}});
            }
            if(!job.Gate.Commit(ToolMapTravelTime()))throw std::runtime_error("Map travel preparation expired before departure");
            // Opted-in mods hear about the jump before it starts; Finish sends the matching AfterTravel.
            job.Listeners=ToolMapTravelListeners(activeWorld,controller,pawn);
            PS::ConsolidatedLog<LogLevel::Normal>(STR("[RuneSchema] [HELPY][MAP-TRAVEL] departing long_jump={} loading_screen=true listeners={}\n"),
                job.LongJump,job.Listeners.size());
            if(!job.Listeners.empty()){
                job.Notified=true;
                ToolMapTravelNotify(job.Listeners,activeWorld,TEXT("RuneSchemaBeforeTravel"),TEXT("LongJump"),pawn,job.Landing,job.LongJump);
                // A listener runs game code: confirm nothing it did invalidated the journey.
                if(!g_mapTravel)return true;
                if(!ToolMapTravelAlive(pawn)||!ToolMapTravelAlive(controller)||ActorHelper::GetObjectRef(controller,TEXT("Pawn"))!=pawn
                    ||!ToolMapTravelAlive(service)||ToolMapTravelTeleporting(pawn)){
                    ToolMapTravelFinish("A travel listener changed the player before departure; no teleport was issued.");return true;
                }
            }
            // The unbound dynamic result delegate is a valid zero-initialized
            // native delegate. Completion is verified from pawn state/location,
            // never inferred from this acceptance Boolean alone.
            if(named)ToolMapTravelProgress("Travelling","Dragon Gate travel in progress; waiting for confirmed arrival...");
            teleport.Invoke();if(!teleport.Result<bool>()){ToolMapTravelFinish("The game's native travel service rejected this destination; no fallback position jump was attempted.");return true;}
            try{PS::PlayerControlRecovery::Detail::WatchArrival(controller,pawn);}catch(...){}
            ToolMapTravelProgress("Travelling","Native travel in progress; waiting for confirmed arrival...");
        }catch(const std::exception& error){ToolMapTravelFinish(std::string("Map travel stopped: ")+error.what());}
        catch(...){ToolMapTravelFinish("Map travel stopped after an unexpected native error; check the player before retrying.");}
        return true;
    }
}
