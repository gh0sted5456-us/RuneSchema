#include "AuthorMountBridgeCommandlet.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

namespace
{
struct FPinSpec
{
    const TCHAR* Name;
    FName Category;
    FName SubCategory = NAME_None;
    UClass* ObjectClass = nullptr;
};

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
    ResultNode->NodePosX = 300;
    ResultNode->NodePosY = 0;
    ResultNode->AllocateDefaultPins();

    UEdGraphPin* ExecOut = EntryNode->FindPin(UEdGraphSchema_K2::PN_Then);
    UEdGraphPin* ExecIn = ResultNode->FindPin(UEdGraphSchema_K2::PN_Execute);
    return ExecOut && ExecIn && Graph->GetSchema()->TryCreateConnection(ExecOut, ExecIn);
}

bool AddMemberVar(UBlueprint* Blueprint, const TCHAR* Name, const FEdGraphPinType& Type, EPropertyFlags ExtraFlags, const TCHAR* RepNotifyFunc = nullptr)
{
    const FName VarName(Name);
    if (!FBlueprintEditorUtils::AddMemberVariable(Blueprint, VarName, Type))
    {
        return false;
    }
    FBlueprintEditorUtils::SetBlueprintOnlyEditableFlag(Blueprint, VarName, false);
    FBPVariableDescription* Desc = Blueprint->NewVariables.FindByPredicate(
        [&](const FBPVariableDescription& V) { return V.VarName == VarName; });
    if (!Desc) return false;
    Desc->PropertyFlags |= (CPF_Edit | CPF_BlueprintVisible | ExtraFlags);
    if (RepNotifyFunc && *RepNotifyFunc)
    {
        Desc->PropertyFlags |= (CPF_Net | CPF_RepNotify);
        Desc->RepNotifyFunc = FName(RepNotifyFunc);
    }
    return true;
}

bool AddCustomRpcEvent(UEdGraph* EventGraph, const TCHAR* EventName, EFunctionFlags Flags, const TArray<FPinSpec>& Pins, int32 PosY)
{
    if (!EventGraph) return false;
    UK2Node_CustomEvent* Event = NewObject<UK2Node_CustomEvent>(EventGraph);
    Event->CustomFunctionName = FName(EventName);
    Event->FunctionFlags = Flags;
    Event->bIsEditable = true;
    Event->SetFlags(RF_Transactional);
    Event->NodePosX = 0;
    Event->NodePosY = PosY;
    EventGraph->Modify();
    EventGraph->AddNode(Event, true, false);
    Event->CreateNewGuid();
    Event->PostPlacedNewNode();
    Event->AllocateDefaultPins();
    for (const FPinSpec& Pin : Pins)
    {
        FEdGraphPinType PinType;
        PinType.PinCategory = Pin.Category;
        PinType.PinSubCategory = Pin.SubCategory;
        PinType.PinSubCategoryObject = Pin.ObjectClass;
        if (!Event->CreateUserDefinedPin(Pin.Name, PinType, EGPD_Output))
        {
            return false;
        }
    }
    return true;
}

bool AuthorMountActorBlueprint()
{
    constexpr const TCHAR* PackagePath = TEXT("/Game/RuneSchema/MountBridge/Blueprints/BP_RuneSchemaMountActor");
    UPackage* Package = CreatePackage(PackagePath);
    if (!Package)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create package %s"), PackagePath);
        return false;
    }

    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
        AActor::StaticClass(),
        Package,
        TEXT("BP_RuneSchemaMountActor"),
        BPTYPE_Normal,
        UBlueprint::StaticClass(),
        UBlueprintGeneratedClass::StaticClass(),
        TEXT("AuthorMountBridgeCommandlet"));
    if (!Blueprint || !Blueprint->SimpleConstructionScript)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create BP_RuneSchemaMountActor"));
        return false;
    }
    FAssetRegistryModule::AssetCreated(Blueprint);

    USimpleConstructionScript* SCS = Blueprint->SimpleConstructionScript;
    USCS_Node* SceneRootNode = SCS->CreateNode(USceneComponent::StaticClass(), TEXT("SceneRoot"));
    USCS_Node* DisplayMountNode = SCS->CreateNode(USkeletalMeshComponent::StaticClass(), TEXT("DisplayMount"));
    USCS_Node* DisplaySaddleNode = SCS->CreateNode(USkeletalMeshComponent::StaticClass(), TEXT("DisplaySaddle"));
    USCS_Node* RiderAnchorNode = SCS->CreateNode(USceneComponent::StaticClass(), TEXT("RiderAnchor"));
    if (!SceneRootNode || !DisplayMountNode || !DisplaySaddleNode || !RiderAnchorNode)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create SCS nodes on BP_RuneSchemaMountActor"));
        return false;
    }

    // Sibling layout under SceneRoot prevents DisplayMount's Scale or raw bone axes from distorting DisplaySaddle or RiderAnchor.
    SCS->AddNode(SceneRootNode);
    SceneRootNode->AddChildNode(DisplayMountNode);
    SceneRootNode->AddChildNode(DisplaySaddleNode);
    SceneRootNode->AddChildNode(RiderAnchorNode);

    for (USCS_Node* MeshNode : { DisplayMountNode, DisplaySaddleNode })
    {
        if (USkeletalMeshComponent* SkelComp = Cast<USkeletalMeshComponent>(MeshNode->ComponentTemplate))
        {
            SkelComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            SkelComp->SetGenerateOverlapEvents(false);
            SkelComp->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickMontagesWhenNotRendered;
        }
    }

    // Create RepNotify, lifecycle, and active-session timer callback functions first so references resolve cleanly.
    const TCHAR* ActorFunctions[] = {
        TEXT("OnRep_MountConfigPayload"),
        TEXT("OnRep_MountStatePayload"),
        TEXT("RS_OnServerFlightTimer"),
        TEXT("RS_OnClientVisualTimer"),
        TEXT("RS_OnMountActorEndPlay"),
    };
    for (const TCHAR* FnName : ActorFunctions)
    {
        if (!AddVoidCallbackFunction(Blueprint, FnName))
        {
            UE_LOG(LogTemp, Error, TEXT("Failed to add function %s on BP_RuneSchemaMountActor"), FnName);
            return false;
        }
    }

    FEdGraphPinType StringType;
    StringType.PinCategory = UEdGraphSchema_K2::PC_String;

    FEdGraphPinType BoolType;
    BoolType.PinCategory = UEdGraphSchema_K2::PC_Boolean;

    FEdGraphPinType IntType;
    IntType.PinCategory = UEdGraphSchema_K2::PC_Int;

    FEdGraphPinType DoubleType;
    DoubleType.PinCategory = UEdGraphSchema_K2::PC_Real;
    DoubleType.PinSubCategory = UEdGraphSchema_K2::PC_Double;

    FEdGraphPinType ObjArrayType;
    ObjArrayType.PinCategory = UEdGraphSchema_K2::PC_Object;
    ObjArrayType.PinSubCategoryObject = UObject::StaticClass();
    ObjArrayType.ContainerType = EPinContainerType::Array;

    if (!AddMemberVar(Blueprint, TEXT("MountConfigPayload"), StringType, CPF_Net, TEXT("OnRep_MountConfigPayload"))
        || !AddMemberVar(Blueprint, TEXT("MountStatePayload"), StringType, CPF_Net, TEXT("OnRep_MountStatePayload"))
        || !AddMemberVar(Blueprint, TEXT("bMountActive"), BoolType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("bGrounded"), BoolType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("bBoosting"), BoolType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("bHovering"), BoolType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("FlightMode"), IntType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("FlightSpeed"), DoubleType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("ForwardSpeed"), DoubleType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("VerticalSpeed"), DoubleType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("ClimbPitch"), DoubleType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("BankRoll"), DoubleType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("BoostAlpha"), DoubleType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("ForwardInput"), DoubleType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("RightInput"), DoubleType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("VerticalInput"), DoubleType, CPF_Net)
        || !AddMemberVar(Blueprint, TEXT("ManagedObjects"), ObjArrayType, CPF_None))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to add member variables on BP_RuneSchemaMountActor"));
        return false;
    }

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
    if (Blueprint->Status == BS_Error || !Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RuneSchemaMountActor initial compilation failed"));
        return false;
    }

    // Wire AActor::ReceiveEndPlay -> RS_OnMountActorEndPlay so EndPlay fires reliably via ProcessEvent.
    UEdGraph* ActorEventGraph = FBlueprintEditorUtils::FindEventGraph(Blueprint);
    if (!ActorEventGraph)
    {
        UE_LOG(LogTemp, Error, TEXT("EventGraph missing on BP_RuneSchemaMountActor"));
        return false;
    }
    {
        UK2Node_Event* EndPlayNode = NewObject<UK2Node_Event>(ActorEventGraph);
        EndPlayNode->EventReference.SetExternalMember(TEXT("ReceiveEndPlay"), AActor::StaticClass());
        EndPlayNode->bOverrideFunction = true;
        EndPlayNode->NodePosX = 0;
        EndPlayNode->NodePosY = 0;
        ActorEventGraph->AddNode(EndPlayNode, false, false);
        EndPlayNode->AllocateDefaultPins();

        UK2Node_CallFunction* CallEndPlayNode = NewObject<UK2Node_CallFunction>(ActorEventGraph);
        CallEndPlayNode->FunctionReference.SetSelfMember(TEXT("RS_OnMountActorEndPlay"));
        CallEndPlayNode->NodePosX = 360;
        CallEndPlayNode->NodePosY = 0;
        ActorEventGraph->AddNode(CallEndPlayNode, false, false);
        CallEndPlayNode->AllocateDefaultPins();

        UEdGraphPin* EventExec = EndPlayNode->FindPin(UEdGraphSchema_K2::PN_Then);
        UEdGraphPin* CallExec = CallEndPlayNode->FindPin(UEdGraphSchema_K2::PN_Execute);
        if (!EventExec || !CallExec || !ActorEventGraph->GetSchema()->TryCreateConnection(EventExec, CallExec))
        {
            UE_LOG(LogTemp, Error, TEXT("Failed to wire ReceiveEndPlay on BP_RuneSchemaMountActor"));
            return false;
        }
    }

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
    if (Blueprint->Status == BS_Error || !Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RuneSchemaMountActor event compilation failed"));
        return false;
    }

    if (AActor* CDO = Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject()))
    {
        CDO->PrimaryActorTick.bCanEverTick = false;
        CDO->PrimaryActorTick.bStartWithTickEnabled = false;
        CDO->SetReplicates(true);
        CDO->SetReplicateMovement(false);
        CDO->SetNetUpdateFrequency(30.0f);
        CDO->SetMinNetUpdateFrequency(10.0f);
        CDO->SetNetCullDistanceSquared(225000000.0f); // 150m co-op visibility radius
        CDO->SetActorEnableCollision(false);
    }

    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
    if (Blueprint->Status == BS_Error || !Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RuneSchemaMountActor final compilation failed"));
        return false;
    }

    UClass* GenClass = Blueprint->GeneratedClass;
    FStrProperty* ConfigProp = FindFProperty<FStrProperty>(GenClass, TEXT("MountConfigPayload"));
    FStrProperty* StateProp = FindFProperty<FStrProperty>(GenClass, TEXT("MountStatePayload"));
    FDoubleProperty* SpeedProp = FindFProperty<FDoubleProperty>(GenClass, TEXT("FlightSpeed"));
    FDoubleProperty* BankProp = FindFProperty<FDoubleProperty>(GenClass, TEXT("BankRoll"));
    FObjectProperty* DisplayMountProp = FindFProperty<FObjectProperty>(GenClass, TEXT("DisplayMount"));
    FObjectProperty* RiderAnchorProp = FindFProperty<FObjectProperty>(GenClass, TEXT("RiderAnchor"));
    FArrayProperty* ManagedProp = FindFProperty<FArrayProperty>(GenClass, TEXT("ManagedObjects"));
    UFunction* ServerTimerFn = GenClass->FindFunctionByName(TEXT("RS_OnServerFlightTimer"));
    UFunction* EndPlayCallbackFn = GenClass->FindFunctionByName(TEXT("RS_OnMountActorEndPlay"));
    if (!ConfigProp || !ConfigProp->HasAllPropertyFlags(CPF_Net | CPF_RepNotify)
        || !StateProp || !StateProp->HasAllPropertyFlags(CPF_Net | CPF_RepNotify)
        || !SpeedProp || !BankProp || !DisplayMountProp || !RiderAnchorProp || !ManagedProp
        || !ServerTimerFn || ServerTimerFn->NumParms != 0
        || !EndPlayCallbackFn || EndPlayCallbackFn->NumParms != 0)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RuneSchemaMountActor contract verification failed"));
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

    UE_LOG(LogTemp, Display, TEXT("MOUNT_BRIDGE_ACTOR_AUTHORED file=%s"), *Filename);
    return true;
}

bool AuthorMountBridgeComponentBlueprint()
{
    constexpr const TCHAR* PackagePath = TEXT("/Game/RuneSchema/MountBridge/Blueprints/BPC_RuneSchemaMountBridge");
    UPackage* Package = CreatePackage(PackagePath);
    if (!Package)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create package %s"), PackagePath);
        return false;
    }

    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
        UActorComponent::StaticClass(),
        Package,
        TEXT("BPC_RuneSchemaMountBridge"),
        BPTYPE_Normal,
        UBlueprint::StaticClass(),
        UBlueprintGeneratedClass::StaticClass(),
        TEXT("AuthorMountBridgeCommandlet"));
    if (!Blueprint)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create BPC_RuneSchemaMountBridge"));
        return false;
    }
    FAssetRegistryModule::AssetCreated(Blueprint);

    const TCHAR* ComponentFunctions[] = {
        TEXT("OnRep_ActiveMountActor"),
        TEXT("OnRep_ActiveMountId"),
        TEXT("RS_OnMountStateChanged"),
        TEXT("RS_OnClientInputTimer"),
    };
    for (const TCHAR* FnName : ComponentFunctions)
    {
        if (!AddVoidCallbackFunction(Blueprint, FnName))
        {
            UE_LOG(LogTemp, Error, TEXT("Failed to add function %s on BPC_RuneSchemaMountBridge"), FnName);
            return false;
        }
    }

    FEdGraphPinType ActorObjType;
    ActorObjType.PinCategory = UEdGraphSchema_K2::PC_Object;
    ActorObjType.PinSubCategoryObject = AActor::StaticClass();

    FEdGraphPinType StringType;
    StringType.PinCategory = UEdGraphSchema_K2::PC_String;

    if (!AddMemberVar(Blueprint, TEXT("ActiveMountActor"), ActorObjType, CPF_Net, TEXT("OnRep_ActiveMountActor"))
        || !AddMemberVar(Blueprint, TEXT("ActiveMountId"), StringType, CPF_Net, TEXT("OnRep_ActiveMountId")))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to add member variables on BPC_RuneSchemaMountBridge"));
        return false;
    }

    UEdGraph* EventGraph = FBlueprintEditorUtils::FindEventGraph(Blueprint);
    if (!EventGraph)
    {
        UE_LOG(LogTemp, Error, TEXT("EventGraph missing on BPC_RuneSchemaMountBridge"));
        return false;
    }

    const TArray<FPinSpec> InputRpcPins = {
        { TEXT("Forward"), UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Double, nullptr },
        { TEXT("Right"), UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Double, nullptr },
        { TEXT("Vertical"), UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Double, nullptr },
        { TEXT("ControlYaw"), UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Double, nullptr },
        { TEXT("ControlPitch"), UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Double, nullptr },
        { TEXT("Boosting"), UEdGraphSchema_K2::PC_Boolean, NAME_None, nullptr },
    };
    const TArray<FPinSpec> ActionRpcPins = {
        { TEXT("Action"), UEdGraphSchema_K2::PC_String, NAME_None, nullptr },
        { TEXT("Active"), UEdGraphSchema_K2::PC_Boolean, NAME_None, nullptr },
    };

    if (!AddCustomRpcEvent(EventGraph, TEXT("ServerUpdateMountFlightInput"),
            FUNC_BlueprintEvent | FUNC_Net | FUNC_NetServer | FUNC_Public, InputRpcPins, 0)
        || !AddCustomRpcEvent(EventGraph, TEXT("ServerSetMountFlightAction"),
            FUNC_BlueprintEvent | FUNC_Net | FUNC_NetServer | FUNC_NetReliable | FUNC_Public, ActionRpcPins, 280))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to author RPC events on BPC_RuneSchemaMountBridge"));
        return false;
    }

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
    if (Blueprint->Status == BS_Error || !Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BPC_RuneSchemaMountBridge initial compilation failed"));
        return false;
    }

    if (UActorComponent* CDO = Cast<UActorComponent>(Blueprint->GeneratedClass->GetDefaultObject()))
    {
        CDO->PrimaryComponentTick.bCanEverTick = false;
        CDO->PrimaryComponentTick.bStartWithTickEnabled = false;
        if (FBoolProperty* RepProp = FindFProperty<FBoolProperty>(UActorComponent::StaticClass(), TEXT("bReplicates")))
        {
            RepProp->SetPropertyValue_InContainer(CDO, true);
        }
    }

    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
    if (Blueprint->Status == BS_Error || !Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BPC_RuneSchemaMountBridge final compilation failed"));
        return false;
    }

    UClass* GenClass = Blueprint->GeneratedClass;
    UFunction* InputRpc = GenClass->FindFunctionByName(TEXT("ServerUpdateMountFlightInput"));
    UFunction* ActionRpc = GenClass->FindFunctionByName(TEXT("ServerSetMountFlightAction"));
    FObjectProperty* ActiveActorProp = FindFProperty<FObjectProperty>(GenClass, TEXT("ActiveMountActor"));
    FStrProperty* ActiveIdProp = FindFProperty<FStrProperty>(GenClass, TEXT("ActiveMountId"));
    if (!InputRpc || !InputRpc->HasAllFunctionFlags(FUNC_Net | FUNC_NetServer) || InputRpc->NumParms != 6
        || !ActionRpc || !ActionRpc->HasAllFunctionFlags(FUNC_Net | FUNC_NetServer | FUNC_NetReliable) || ActionRpc->NumParms != 2
        || !ActiveActorProp || !ActiveActorProp->HasAllPropertyFlags(CPF_Net | CPF_RepNotify)
        || !ActiveIdProp || !ActiveIdProp->HasAllPropertyFlags(CPF_Net | CPF_RepNotify))
    {
        UE_LOG(LogTemp, Error, TEXT("BPC_RuneSchemaMountBridge contract verification failed"));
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

    UE_LOG(LogTemp, Display, TEXT("MOUNT_BRIDGE_COMPONENT_AUTHORED inputParms=%d(%dB) actionParms=%d(%dB) file=%s"),
        InputRpc->NumParms, InputRpc->ParmsSize, ActionRpc->NumParms, ActionRpc->ParmsSize, *Filename);
    return true;
}
}

int32 UAuthorMountBridgeCommandlet::Main(const FString& Params)
{
    if (!AuthorMountActorBlueprint()) return 1;
    if (!AuthorMountBridgeComponentBlueprint()) return 1;
    return 0;
}
