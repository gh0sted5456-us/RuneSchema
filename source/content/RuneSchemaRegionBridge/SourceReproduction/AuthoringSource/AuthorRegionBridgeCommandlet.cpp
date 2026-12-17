#include "AuthorRegionBridgeCommandlet.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/ShapeComponent.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/LevelStreaming.h"
#include "Engine/TriggerBox.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "K2Node_AddDelegate.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CreateDelegate.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"

namespace {
// A single deferred notification per actor. The timer dispatches through
// ProcessEvent after the overlap/streaming callback has unwound. Repeated
// events in the same frame replace the pending timer. No tick or polling.
bool FinishCallback(UEdGraph* Graph, FName Name, UEdGraphPin* Out, UEdGraphPin* In)
{
    if (!Out || !In) return false;
    const UEdGraphSchema* Schema = Graph->GetSchema();
    if (Name == TEXT("RS_OnRegionEntered") || Name == TEXT("RS_OnStreamedLevelShown"))
    {
        UK2Node_CallFunction* Timer = NewObject<UK2Node_CallFunction>(Graph);
        Timer->SetFromFunction(UKismetSystemLibrary::StaticClass()->FindFunctionByName(
            GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, K2_SetTimer)));
        Graph->AddNode(Timer, false, false);
        Timer->NodeGuid = FGuid::NewDeterministicGuid(Timer->GetPathName());
        Timer->NodePosX = 260;
        Timer->AllocateDefaultPins();
        // Object is DefaultToSelf on K2_SetTimer.
        UEdGraphPin* Function = Timer->FindPin(TEXT("FunctionName"));
        UEdGraphPin* Delay = Timer->FindPin(TEXT("Time"));
        UEdGraphPin* Loop = Timer->FindPin(TEXT("bLooping"));
        if (!Function || !Delay || !Loop || !Timer->GetExecPin() || !Timer->GetThenPin()) return false;
        Schema->TrySetDefaultValue(*Function, TEXT("RS_RequestLocalReadiness"));
        Schema->TrySetDefaultValue(*Delay, TEXT("0.050000"));
        Schema->TrySetDefaultValue(*Loop, TEXT("false"));
        In->GetOwningNode()->NodePosX = 800;
        if (Function->DefaultValue != TEXT("RS_RequestLocalReadiness") ||
            !Schema->TryCreateConnection(Out, Timer->GetExecPin())) return false;
        Out = Timer->GetThenPin();
    }
    return Schema->TryCreateConnection(Out, In);
}

bool AddVoidCallbackFunction(UBlueprint* Blueprint, const FName FunctionName)
{
    UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(
        Blueprint,
        FunctionName,
        UEdGraph::StaticClass(),
        UEdGraphSchema_K2::StaticClass());
    if (!Graph) return false;

    FBlueprintEditorUtils::AddFunctionGraph<UFunction>(Blueprint, Graph, /*bIsUserCreated=*/true, nullptr);

    UK2Node_FunctionEntry* EntryNode = nullptr;
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
        {
            EntryNode = Entry;
            break;
        }
    }
    if (!EntryNode) return false;

    EntryNode->ClearExtraFlags(FUNC_BlueprintPure);
    EntryNode->AddExtraFlags(FUNC_BlueprintCallable);
    EntryNode->ReconstructNode();

    UK2Node_FunctionResult* ResultNode = NewObject<UK2Node_FunctionResult>(Graph);
    Graph->AddNode(ResultNode, false, false);
    ResultNode->NodeGuid = FGuid::NewDeterministicGuid(ResultNode->GetPathName());
    ResultNode->NodePosX = 300;
    ResultNode->NodePosY = 0;
    ResultNode->AllocateDefaultPins();

    UEdGraphPin* ExecOut = EntryNode->FindPin(UEdGraphSchema_K2::PN_Then);
    UEdGraphPin* ExecIn = ResultNode->FindPin(UEdGraphSchema_K2::PN_Execute);
    if (!FinishCallback(Graph, FunctionName, ExecOut, ExecIn))
    {
        return false;
    }
    return true;
}

bool AddActorCallbackFunction(UBlueprint* Blueprint, const FName FunctionName)
{
    UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(
        Blueprint,
        FunctionName,
        UEdGraph::StaticClass(),
        UEdGraphSchema_K2::StaticClass());
    if (!Graph) return false;

    FBlueprintEditorUtils::AddFunctionGraph<UFunction>(Blueprint, Graph, /*bIsUserCreated=*/true, nullptr);

    UK2Node_FunctionEntry* EntryNode = nullptr;
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
        {
            EntryNode = Entry;
            break;
        }
    }
    if (!EntryNode) return false;

    FEdGraphPinType ActorPinType;
    ActorPinType.PinCategory = UEdGraphSchema_K2::PC_Object;
    ActorPinType.PinSubCategoryObject = AActor::StaticClass();
    EntryNode->CreateUserDefinedPin(TEXT("OverlappingActor"), ActorPinType, EGPD_Output);
    EntryNode->ClearExtraFlags(FUNC_BlueprintPure);
    EntryNode->AddExtraFlags(FUNC_BlueprintCallable);
    EntryNode->ReconstructNode();

    UK2Node_FunctionResult* ResultNode = NewObject<UK2Node_FunctionResult>(Graph);
    Graph->AddNode(ResultNode, false, false);
    ResultNode->NodeGuid = FGuid::NewDeterministicGuid(ResultNode->GetPathName());
    ResultNode->NodePosX = 300;
    ResultNode->NodePosY = 0;
    ResultNode->AllocateDefaultPins();

    UEdGraphPin* ExecOut = EntryNode->FindPin(UEdGraphSchema_K2::PN_Then);
    UEdGraphPin* ExecIn = ResultNode->FindPin(UEdGraphSchema_K2::PN_Execute);
    if (!FinishCallback(Graph, FunctionName, ExecOut, ExecIn))
    {
        return false;
    }
    return true;
}

bool AddBindLevelStreamingFunction(UBlueprint* Blueprint)
{
    UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(
        Blueprint,
        TEXT("RS_BindLevelStreaming"),
        UEdGraph::StaticClass(),
        UEdGraphSchema_K2::StaticClass());
    if (!Graph) return false;

    FBlueprintEditorUtils::AddFunctionGraph<UFunction>(Blueprint, Graph, /*bIsUserCreated=*/true, nullptr);

    UK2Node_FunctionEntry* EntryNode = nullptr;
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
        {
            EntryNode = Entry;
            break;
        }
    }
    if (!EntryNode) return false;

    FEdGraphPinType StreamPinType;
    StreamPinType.PinCategory = UEdGraphSchema_K2::PC_Object;
    StreamPinType.PinSubCategoryObject = ULevelStreaming::StaticClass();
    EntryNode->CreateUserDefinedPin(TEXT("StreamingLevel"), StreamPinType, EGPD_Output);
    EntryNode->ClearExtraFlags(FUNC_BlueprintPure);
    EntryNode->AddExtraFlags(FUNC_BlueprintCallable);
    EntryNode->ReconstructNode();

    UEdGraphPin* StreamOutPin = EntryNode->FindPin(TEXT("StreamingLevel"));
    UEdGraphPin* PrevExecPin = EntryNode->FindPin(UEdGraphSchema_K2::PN_Then);
    if (!StreamOutPin || !PrevExecPin) return false;

    struct DelegateBindingSpec
    {
        const TCHAR* DelegatePropName;
        const TCHAR* CallbackFnName;
        int32 PosX;
    };
    const DelegateBindingSpec Specs[] = {
        { TEXT("OnLevelLoaded"), TEXT("RS_OnStreamedLevelLoaded"), 320 },
        { TEXT("OnLevelShown"),  TEXT("RS_OnStreamedLevelShown"),  680 },
        { TEXT("OnLevelHidden"), TEXT("RS_OnStreamedLevelHidden"), 1040 },
    };

    const UEdGraphSchema* Schema = Graph->GetSchema();
    for (const DelegateBindingSpec& Spec : Specs)
    {
        FProperty* DelProp = ULevelStreaming::StaticClass()->FindPropertyByName(Spec.DelegatePropName);
        if (!DelProp) return false;

        UK2Node_AddDelegate* AddNode = NewObject<UK2Node_AddDelegate>(Graph);
        AddNode->SetFromProperty(DelProp, /*bSelfContext=*/false, ULevelStreaming::StaticClass());
        AddNode->NodePosX = Spec.PosX;
        AddNode->NodePosY = 0;
        Graph->AddNode(AddNode, false, false);
        AddNode->NodeGuid = FGuid::NewDeterministicGuid(AddNode->GetPathName());
        AddNode->AllocateDefaultPins();

        UK2Node_CreateDelegate* CreateNode = NewObject<UK2Node_CreateDelegate>(Graph);
        CreateNode->NodePosX = Spec.PosX - 40;
        CreateNode->NodePosY = 180;
        Graph->AddNode(CreateNode, false, false);
        CreateNode->NodeGuid = FGuid::NewDeterministicGuid(CreateNode->GetPathName());
        CreateNode->AllocateDefaultPins();
        CreateNode->SetFunction(Spec.CallbackFnName);

        UEdGraphPin* AddExecIn = AddNode->FindPin(UEdGraphSchema_K2::PN_Execute);
        UEdGraphPin* AddExecOut = AddNode->FindPin(UEdGraphSchema_K2::PN_Then);
        UEdGraphPin* AddSelfPin = AddNode->FindPin(UEdGraphSchema_K2::PN_Self);
        UEdGraphPin* AddDelPin = AddNode->GetDelegatePin();
        UEdGraphPin* CreateDelOut = CreateNode->GetDelegateOutPin();

        if (!AddExecIn || !AddExecOut || !AddSelfPin || !AddDelPin || !CreateDelOut) return false;
        if (!Schema->TryCreateConnection(PrevExecPin, AddExecIn)) return false;
        if (!Schema->TryCreateConnection(StreamOutPin, AddSelfPin)) return false;
        if (!Schema->TryCreateConnection(CreateDelOut, AddDelPin)) return false;

        CreateNode->HandleAnyChangeWithoutNotifying();
        PrevExecPin = AddExecOut;
    }

    UK2Node_FunctionResult* ResultNode = NewObject<UK2Node_FunctionResult>(Graph);
    Graph->AddNode(ResultNode, false, false);
    ResultNode->NodeGuid = FGuid::NewDeterministicGuid(ResultNode->GetPathName());
    ResultNode->NodePosX = 1400;
    ResultNode->NodePosY = 0;
    ResultNode->AllocateDefaultPins();

    UEdGraphPin* ResultExecIn = ResultNode->FindPin(UEdGraphSchema_K2::PN_Execute);
    if (!ResultExecIn || !Schema->TryCreateConnection(PrevExecPin, ResultExecIn))
    {
        return false;
    }
    return true;
}

bool WireOverlapEventToCallback(UBlueprint* Blueprint, UEdGraph* EventGraph, const FName EventName, const FName CallbackName, int32 PosY)
{
    UK2Node_Event* EventNode = NewObject<UK2Node_Event>(EventGraph);
    EventNode->EventReference.SetExternalMember(EventName, AActor::StaticClass());
    EventNode->bOverrideFunction = true;
    EventNode->NodePosX = 0;
    EventNode->NodePosY = PosY;
    EventGraph->AddNode(EventNode, false, false);
    EventNode->NodeGuid = FGuid::NewDeterministicGuid(EventNode->GetPathName());
    EventNode->AllocateDefaultPins();

    UK2Node_CallFunction* CallNode = NewObject<UK2Node_CallFunction>(EventGraph);
    CallNode->FunctionReference.SetSelfMember(CallbackName);
    CallNode->NodePosX = 360;
    CallNode->NodePosY = PosY;
    EventGraph->AddNode(CallNode, false, false);
    CallNode->NodeGuid = FGuid::NewDeterministicGuid(CallNode->GetPathName());
    CallNode->AllocateDefaultPins();

    UEdGraphPin* EventExec = EventNode->FindPin(UEdGraphSchema_K2::PN_Then);
    UEdGraphPin* CallExec = CallNode->FindPin(UEdGraphSchema_K2::PN_Execute);
    UEdGraphPin* EventActor = EventNode->FindPin(TEXT("OtherActor"));
    UEdGraphPin* CallActor = CallNode->FindPin(TEXT("OverlappingActor"));

    if (!EventExec || !CallExec || !EventActor || !CallActor) return false;
    if (!EventGraph->GetSchema()->TryCreateConnection(EventExec, CallExec)) return false;
    if (!EventGraph->GetSchema()->TryCreateConnection(EventActor, CallActor)) return false;
    return true;
}

bool AuthorVolumeBlueprint()
{
    constexpr const TCHAR* PackagePath = TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume");
    UPackage* Package = CreatePackage(PackagePath);
    if (!Package)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create package %s"), PackagePath);
        return false;
    }

    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
        ATriggerBox::StaticClass(),
        Package,
        TEXT("BP_RegionBridgeVolume"),
        BPTYPE_Normal,
        UBlueprint::StaticClass(),
        UBlueprintGeneratedClass::StaticClass(),
        TEXT("AuthorRegionBridgeCommandlet"));
    if (!Blueprint)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create BP_RegionBridgeVolume"));
        return false;
    }
    FAssetRegistryModule::AssetCreated(Blueprint);

    FEdGraphPinType StringPinType;
    StringPinType.PinCategory = UEdGraphSchema_K2::PC_String;
    if (!FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("RegionKey"), StringPinType))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to add RegionKey variable"));
        return false;
    }
    FBlueprintEditorUtils::SetBlueprintOnlyEditableFlag(Blueprint, TEXT("RegionKey"), false);

    if (!AddVoidCallbackFunction(Blueprint, TEXT("RS_RequestLocalReadiness"))
        || !AddActorCallbackFunction(Blueprint, TEXT("RS_OnRegionEntered"))
        || !AddActorCallbackFunction(Blueprint, TEXT("RS_OnRegionExited")))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create RS_OnRegionEntered / RS_OnRegionExited functions"));
        return false;
    }

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

    UEdGraph* EventGraph = FBlueprintEditorUtils::FindEventGraph(Blueprint);
    if (!EventGraph)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to locate EventGraph"));
        return false;
    }

    if (!WireOverlapEventToCallback(Blueprint, EventGraph, TEXT("ReceiveActorBeginOverlap"), TEXT("RS_OnRegionEntered"), 0)
        || !WireOverlapEventToCallback(Blueprint, EventGraph, TEXT("ReceiveActorEndOverlap"), TEXT("RS_OnRegionExited"), 220))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to wire overlap events to callbacks"));
        return false;
    }

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

    if (Blueprint->Status == BS_Error || !Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RegionBridgeVolume compilation failed (status=%d)"), static_cast<int32>(Blueprint->Status));
        return false;
    }

    if (ATriggerBox* CDO = Cast<ATriggerBox>(Blueprint->GeneratedClass->GetDefaultObject()))
    {
        CDO->PrimaryActorTick.bCanEverTick = false;
        CDO->PrimaryActorTick.bStartWithTickEnabled = false;
        CDO->SetReplicates(false);
        CDO->SetHidden(true);
        if (UShapeComponent* Shape = CDO->GetCollisionComponent())
        {
            Shape->SetGenerateOverlapEvents(true);
            Shape->SetCollisionProfileName(TEXT("Trigger"));
        }
    }

    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
    UFunction* EnterFn = Blueprint->GeneratedClass->FindFunctionByName(TEXT("RS_OnRegionEntered"));
    UFunction* ExitFn = Blueprint->GeneratedClass->FindFunctionByName(TEXT("RS_OnRegionExited"));
    UFunction* BeginOverlapFn = Blueprint->GeneratedClass->FindFunctionByName(TEXT("ReceiveActorBeginOverlap"));
    UFunction* EndOverlapFn = Blueprint->GeneratedClass->FindFunctionByName(TEXT("ReceiveActorEndOverlap"));

    UFunction* Request = Blueprint->GeneratedClass->FindFunctionByName(TEXT("RS_RequestLocalReadiness"));
    if (!Request || Request->NumParms || Request->ParmsSize || !EnterFn || EnterFn->NumParms != 1 || EnterFn->ParmsSize != sizeof(UObject*)
        || !ExitFn || ExitFn->NumParms != 1 || ExitFn->ParmsSize != sizeof(UObject*)
        || !BeginOverlapFn || BeginOverlapFn->GetOuter() != Blueprint->GeneratedClass
        || !EndOverlapFn || EndOverlapFn->GetOuter() != Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RegionBridgeVolume contract verification failed"));
        return false;
    }

    Blueprint->MarkPackageDirty();
    FSavePackageArgs SaveArgs;
    SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
    const FString Filename = FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());
    if (!UPackage::SavePackage(Package, Blueprint, *Filename, SaveArgs))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to save %s"), *Filename);
        return false;
    }

    UE_LOG(LogTemp, Display, TEXT("REGION_BRIDGE_BP_AUTHORED enterParms=%d(%dB) exitParms=%d(%dB) file=%s"),
        EnterFn->NumParms, EnterFn->ParmsSize, ExitFn->NumParms, ExitFn->ParmsSize, *Filename);
    return true;
}

bool AuthorCoordinatorBlueprint()
{
    constexpr const TCHAR* PackagePath = TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator");
    UPackage* Package = CreatePackage(PackagePath);
    if (!Package)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create package %s"), PackagePath);
        return false;
    }

    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
        AActor::StaticClass(),
        Package,
        TEXT("BP_RegionBridgeCoordinator"),
        BPTYPE_Normal,
        UBlueprint::StaticClass(),
        UBlueprintGeneratedClass::StaticClass(),
        TEXT("AuthorRegionBridgeCommandlet"));
    if (!Blueprint)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create BP_RegionBridgeCoordinator"));
        return false;
    }
    FAssetRegistryModule::AssetCreated(Blueprint);

    // ManagedObjects (TArray<UObject*>) keeps strong GC references to runtime fog RenderTargets while the world lives.
    FEdGraphPinType ObjArrayPinType;
    ObjArrayPinType.PinCategory = UEdGraphSchema_K2::PC_Object;
    ObjArrayPinType.PinSubCategoryObject = UObject::StaticClass();
    ObjArrayPinType.ContainerType = EPinContainerType::Array;
    if (!FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("ManagedObjects"), ObjArrayPinType))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to add ManagedObjects array variable"));
        return false;
    }
    FBlueprintEditorUtils::SetBlueprintOnlyEditableFlag(Blueprint, TEXT("ManagedObjects"), false);

    const TCHAR* VoidCallbacks[] = {
        TEXT("RS_RequestLocalReadiness"),
        TEXT("RS_OnSyncTimer"),
        TEXT("RS_OnGroundSafetyTimer"),
        TEXT("RS_OnBannerTimer"),
        TEXT("RS_OnBannerWatchdogTimer"),
        TEXT("RS_OnFarNavTimer"),
        TEXT("RS_OnMembershipTimer"),
        TEXT("RS_OnCellEditTimer"),
        TEXT("RS_OnPatrolTimer"),
        TEXT("RS_OnCaveRiverTimer"),
        TEXT("RS_OnStreamedLevelLoaded"),
        TEXT("RS_OnStreamedLevelShown"),
        TEXT("RS_OnStreamedLevelHidden"),
    };
    for (const TCHAR* FnName : VoidCallbacks)
    {
        if (!AddVoidCallbackFunction(Blueprint, FnName))
        {
            UE_LOG(LogTemp, Error, TEXT("Failed to create coordinator callback %s"), FnName);
            return false;
        }
    }

    // Compile once so RS_OnStreamedLevel* self-functions exist in GeneratedClass before UK2Node_CreateDelegate resolves them.
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

    if (!AddBindLevelStreamingFunction(Blueprint))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create RS_BindLevelStreaming function"));
        return false;
    }

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

    if (Blueprint->Status == BS_Error || !Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RegionBridgeCoordinator compilation failed (status=%d)"), static_cast<int32>(Blueprint->Status));
        return false;
    }

    if (AActor* CDO = Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject()))
    {
        CDO->PrimaryActorTick.bCanEverTick = false;
        CDO->PrimaryActorTick.bStartWithTickEnabled = false;
        CDO->SetReplicates(false);
        CDO->SetHidden(true);
        CDO->SetActorEnableCollision(false);
    }

    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
    if (Blueprint->Status == BS_Error || !Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RegionBridgeCoordinator final compile failed"));
        return false;
    }

    for (const TCHAR* FnName : VoidCallbacks)
    {
        UFunction* Fn = Blueprint->GeneratedClass->FindFunctionByName(FnName);
        if (!Fn || Fn->NumParms != 0 || Fn->ParmsSize != 0)
        {
            UE_LOG(LogTemp, Error, TEXT("BP_RegionBridgeCoordinator callback verification failed for %s"), FnName);
            return false;
        }
    }

    UFunction* BindFn = Blueprint->GeneratedClass->FindFunctionByName(TEXT("RS_BindLevelStreaming"));
    FArrayProperty* ManagedProp = FindFProperty<FArrayProperty>(Blueprint->GeneratedClass, TEXT("ManagedObjects"));
    if (!BindFn || BindFn->NumParms != 1 || BindFn->ParmsSize != sizeof(UObject*) || !ManagedProp)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RegionBridgeCoordinator RS_BindLevelStreaming / ManagedObjects verification failed"));
        return false;
    }

    Blueprint->MarkPackageDirty();
    FSavePackageArgs SaveArgs;
    SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
    const FString Filename = FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());
    if (!UPackage::SavePackage(Package, Blueprint, *Filename, SaveArgs))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to save %s"), *Filename);
        return false;
    }

    UE_LOG(LogTemp, Display, TEXT("REGION_BRIDGE_COORDINATOR_AUTHORED bindParms=%d(%dB) file=%s"),
        BindFn->NumParms, BindFn->ParmsSize, *Filename);
    return true;
}
}

int32 UAuthorRegionBridgeCommandlet::Main(const FString& Params)
{
    if (!AuthorVolumeBlueprint()) return 1;
    if (!AuthorCoordinatorBlueprint()) return 1;
    return 0;
}
