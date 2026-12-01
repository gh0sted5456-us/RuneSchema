#include "AuthorRegionBridgeCommandlet.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/ShapeComponent.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/TriggerBox.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"

namespace {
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
    ResultNode->NodePosX = 300;
    ResultNode->NodePosY = 0;
    ResultNode->AllocateDefaultPins();

    UEdGraphPin* ExecOut = EntryNode->FindPin(UEdGraphSchema_K2::PN_Then);
    UEdGraphPin* ExecIn = ResultNode->FindPin(UEdGraphSchema_K2::PN_Execute);
    if (!ExecOut || !ExecIn || !Graph->GetSchema()->TryCreateConnection(ExecOut, ExecIn))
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
    EventNode->AllocateDefaultPins();

    UK2Node_CallFunction* CallNode = NewObject<UK2Node_CallFunction>(EventGraph);
    CallNode->FunctionReference.SetSelfMember(CallbackName);
    CallNode->NodePosX = 360;
    CallNode->NodePosY = PosY;
    EventGraph->AddNode(CallNode, false, false);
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
}

int32 UAuthorRegionBridgeCommandlet::Main(const FString& Params)
{
    constexpr const TCHAR* PackagePath = TEXT("/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume");
    UPackage* Package = CreatePackage(PackagePath);
    if (!Package)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create package %s"), PackagePath);
        return 1;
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
        return 1;
    }
    FAssetRegistryModule::AssetCreated(Blueprint);

    // Add RegionKey (FString) member variable so each spawned volume stores its "Owner/Id".
    FEdGraphPinType StringPinType;
    StringPinType.PinCategory = UEdGraphSchema_K2::PC_String;
    if (!FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("RegionKey"), StringPinType))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to add RegionKey variable"));
        return 1;
    }
    FBlueprintEditorUtils::SetBlueprintOnlyEditableFlag(Blueprint, TEXT("RegionKey"), false);

    // Add Blueprint callback functions hooked by RuneSchema's ProcessEvent observer.
    if (!AddActorCallbackFunction(Blueprint, TEXT("RS_OnRegionEntered"))
        || !AddActorCallbackFunction(Blueprint, TEXT("RS_OnRegionExited")))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to create RS_OnRegionEntered / RS_OnRegionExited functions"));
        return 1;
    }

    // Compile once so self-member references to RS_OnRegionEntered / RS_OnRegionExited resolve cleanly.
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

    UEdGraph* EventGraph = FBlueprintEditorUtils::FindEventGraph(Blueprint);
    if (!EventGraph)
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to locate EventGraph"));
        return 1;
    }

    if (!WireOverlapEventToCallback(Blueprint, EventGraph, TEXT("ReceiveActorBeginOverlap"), TEXT("RS_OnRegionEntered"), 0)
        || !WireOverlapEventToCallback(Blueprint, EventGraph, TEXT("ReceiveActorEndOverlap"), TEXT("RS_OnRegionExited"), 220))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to wire overlap events to callbacks"));
        return 1;
    }

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

    if (Blueprint->Status == BS_Error || !Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RegionBridgeVolume compilation failed (status=%d)"), static_cast<int32>(Blueprint->Status));
        return 1;
    }

    // Configure CDO: zero tick overhead, non-replicated, overlap events enabled.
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

    // Recompile & verify exact function contracts.
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
    UFunction* EnterFn = Blueprint->GeneratedClass->FindFunctionByName(TEXT("RS_OnRegionEntered"));
    UFunction* ExitFn = Blueprint->GeneratedClass->FindFunctionByName(TEXT("RS_OnRegionExited"));
    UFunction* BeginOverlapFn = Blueprint->GeneratedClass->FindFunctionByName(TEXT("ReceiveActorBeginOverlap"));
    UFunction* EndOverlapFn = Blueprint->GeneratedClass->FindFunctionByName(TEXT("ReceiveActorEndOverlap"));

    if (!EnterFn || EnterFn->NumParms != 1 || EnterFn->ParmsSize != sizeof(UObject*)
        || !ExitFn || ExitFn->NumParms != 1 || ExitFn->ParmsSize != sizeof(UObject*)
        || !BeginOverlapFn || BeginOverlapFn->GetOuter() != Blueprint->GeneratedClass
        || !EndOverlapFn || EndOverlapFn->GetOuter() != Blueprint->GeneratedClass)
    {
        UE_LOG(LogTemp, Error, TEXT("BP_RegionBridgeVolume contract verification failed"));
        return 1;
    }

    Blueprint->MarkPackageDirty();
    FSavePackageArgs SaveArgs;
    SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
    const FString Filename = FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());
    if (!UPackage::SavePackage(Package, Blueprint, *Filename, SaveArgs))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to save %s"), *Filename);
        return 1;
    }

    UE_LOG(LogTemp, Display, TEXT("REGION_BRIDGE_BP_AUTHORED enterParms=%d(%dB) exitParms=%d(%dB) file=%s"),
        EnterFn->NumParms, EnterFn->ParmsSize, ExitFn->NumParms, ExitFn->ParmsSize, *Filename);
    return 0;
}
