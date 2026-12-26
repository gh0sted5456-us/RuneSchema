#include <regex>
#include <cctype>
#include <Windows.h>
#include "Unreal/CoreUObject/UObject/Class.hpp"
#include "Unreal/CoreUObject/UObject/UnrealType.hpp"
#include "Unreal/UObject.hpp"
#include "Unreal/UObjectGlobals.hpp"
#include "Unreal/AActor.hpp"
#include "Helpers/String.hpp"
#include "SDK/Helper/PropertyHelper.h"
#include "SDK/Helper/ActorHelper.h"
#include "Utility/Config.h"
#include "Utility/Logging.h"
#include "Utility/StructuredDiagnosticB2.h"
#include "Utility/StructuredDiagnosticOutcomeEvidence.h"
#include "Utility/StructuredDiagnosticB3C.h"
#include "Utility/InlineHook.h"
#include "Utility/JsonHelpers.h"
#include "Loader/DragonWildsBlueprintModLoader.h"
#include "Loader/NativeAssetPrefetch.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Helper/Memory.h"
#include "SDK/Classes/Custom/UBlueprintGeneratedClass.h"
#include "SDK/Classes/Custom/UInheritableComponentHandler.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "Core/BlueprintPathRules.h"
#include "Core/JsonPatchDirective.h"
#include "Core/RuntimeWidgetEvents.h"
#include "Core/EffectReplacementCheck.h"
#include "Loader/Spawn/RuntimeSupport.h"
#include "Runtime/Storefront.h"
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <Unreal/Property/FEnumProperty.hpp>
#include "Unreal/Property/FTextProperty.hpp"

using namespace RC;
using namespace RC::Unreal;

namespace DragonWilds {
    namespace {
        // RS-BP-012: what the game reads from a gameplay effect class default (see Core/EffectReplacementCheck.h).
        PS::EffectReplacementCheck::Facts ReadEffect(UClass* type) {
            PS::EffectReplacementCheck::Facts facts;
            if(!type)return facts;
            UObject* defaults=type->GetClassDefaultObject();if(!defaults)return facts;
            auto* data=CastField<FStructProperty>(PropertyHelper::GetPropertyByName(type,STR("Data")));
            if(!data||!data->GetStruct())return facts;
            auto* layout=data->GetStruct().Get();auto* value=data->ContainerPtrToValuePtr<void>(defaults);
            auto* amount=CastField<FStructProperty>(PropertyHelper::GetPropertyByName(layout,STR("AmountToModify")));
            auto* duration=PropertyHelper::GetPropertyByName(layout,STR("DurationType"));
            if(!amount&&!duration)return facts;   // a Data struct, but not an effect's
            facts.Effect=true;
            const auto text=[](FProperty* property,void* container){
                auto* field=CastField<FTextProperty>(property);
                return field?RC::to_string(PropertyHelper::GetTextAsString(*field->ContainerPtrToValuePtr<FText>(container))):std::string{};
            };
            facts.Name=text(PropertyHelper::GetPropertyByName(type,STR("Name")),defaults);
            facts.TooltipName=text(PropertyHelper::GetPropertyByName(layout,STR("OverrideTooltipStatName")),value);
            if(amount&&amount->GetStruct())
                if(auto* number=CastField<FNumericProperty>(PropertyHelper::GetPropertyByName(amount->GetStruct().Get(),STR("Value")))){
                    auto* address=number->ContainerPtrToValuePtr<void>(amount->ContainerPtrToValuePtr<void>(value));
                    facts.Amount=number->IsInteger()?static_cast<double>(number->GetSignedIntPropertyValue(address)):number->GetFloatingPointPropertyValue(address);
                }
            UEnum* enumeration=nullptr;int64_t index=0;
            if(auto* field=CastField<FEnumProperty>(duration);field&&field->GetUnderlyingProperty()){enumeration=field->GetEnum();index=field->GetUnderlyingProperty()->GetSignedIntPropertyValue(field->ContainerPtrToValuePtr<void>(value));}
            else if(auto* field=CastField<FByteProperty>(duration)){enumeration=field->GetEnum().Get();index=static_cast<int64_t>(field->GetUnsignedIntPropertyValue(field->ContainerPtrToValuePtr<void>(value)));}
            if(enumeration){auto name=RC::to_string(enumeration->GetNameByValue(index).ToString());const auto colon=name.rfind("::");facts.Duration=colon==name.npos?name:name.substr(colon+2);}
            else if(duration)facts.Duration=std::to_string(index);
            return facts;
        }
        UClass* ClassIn(UObject* container,FProperty* property) {
            auto* field=CastField<FClassProperty>(property);
            return field&&container?*field->ContainerPtrToValuePtr<UClass*>(container):nullptr;
        }
        // After a rule wrote a class into a game effect slot: warn (never block) when the replacement loses what
        // the game reads from the original, or when another mod already replaced the same slot.
        void CheckEffectReplacement(UObject* container,FProperty* property,UClass* before,const std::string& mod,
            const std::string& file,const std::string& target,const std::string& operation,const std::string& field) {
            try {
                auto* after=ClassIn(container,property);if(!after||after==before)return;
                const auto slot=RC::to_string(container->GetPathName())+"."+RC::to_string(property->GetName());
                // Compare with the game's class: on a live reload `before` is this mod's own earlier replacement.
                auto* gameClass=static_cast<UClass*>(const_cast<void*>(PS::EffectReplacementCheck::SlotOwners::Get().Original(slot,before)));
                if(!gameClass||after==gameClass)return;
                const auto original=ReadEffect(gameClass);if(!original.Effect)return;
                auto problems=PS::EffectReplacementCheck::Differences(original,ReadEffect(after));
                if(const auto previous=PS::EffectReplacementCheck::SlotOwners::Get().Claim(slot,mod.empty()?file:mod);!previous.empty())
                    problems.push_back("this slot was already replaced by "+previous+"; only the last mod loaded takes effect");
                if(problems.empty())return;
                std::string message="The game reads this slot's effect class for tooltips and timing, but "+RC::to_string(after->GetName())
                    +" differs from "+RC::to_string(gameClass->GetName())+": ";
                for(std::size_t i=0;i<problems.size();++i)message+=(i?"; ":"")+problems[i];
                message+=". The rule still applied. Copy the original effect and add your changes as a child group.";
                const PS::StructuredDiagnosticB2::Provenance origin{mod,file,target,operation};
                (void)PS::LogStructuredFallback<LogLevel::Warning>(
                    PS::StructuredDiagnosticB2::Report("RS-BP-012","Warning","Succeeded","BlueprintLoader",
                    "Game effect replacement differs from the original",message,origin,"Validation",field),
                    TEXT("RS-BP-012 {}: {}\n"),RC::to_generic_string(field),RC::to_generic_string(message));
            } catch(...) {}
        }
        template<class Layout> void* ResolveLifecycle(uintptr_t** vtable,const Layout& layout,const TCHAR* name) {
            const auto slot=layout.find(name);
            if(!vtable || slot==layout.end() || slot->second%sizeof(void*) || slot->second>8192)
                throw std::runtime_error("Blueprint lifecycle metadata unavailable: "+RC::to_string(name));
            auto* target=GetVirtualFunctionFromVTable(vtable,slot->second/sizeof(void*));
            MEMORY_BASIC_INFORMATION memory{};
            if(!target || !VirtualQuery(target,&memory,sizeof(memory)) || memory.State!=MEM_COMMIT
                || (memory.Protect&(PAGE_GUARD|PAGE_NOACCESS))
                || !(memory.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY)))
                throw std::runtime_error("Blueprint lifecycle target is not executable: "+RC::to_string(name));
            return target;
        }

        bool RuntimePropertyTypeCompatible(FProperty* delegateProperty, FProperty* functionProperty)
        {
            if (!delegateProperty || !functionProperty) return delegateProperty == functionProperty;
            if (delegateProperty->GetClass() != functionProperty->GetClass()
                || delegateProperty->GetArrayDim() != functionProperty->GetArrayDim())
                return false;

            const auto sameFlag = [&](EPropertyFlags flag) {
                return delegateProperty->HasAnyPropertyFlags(flag)
                    == functionProperty->HasAnyPropertyFlags(flag);
            };
            if (!sameFlag(CPF_OutParm)
                || !sameFlag(CPF_ReferenceParm)
                || !sameFlag(CPF_ConstParm))
                return false;

            if (auto* left = CastField<FStructProperty>(delegateProperty))
            {
                auto* right = CastField<FStructProperty>(functionProperty);
                return right && left->GetStruct() == right->GetStruct();
            }

            if (auto* left = CastField<FClassProperty>(delegateProperty))
            {
                auto* right = CastField<FClassProperty>(functionProperty);
                return right
                    && left->GetMetaClass().Get() == right->GetMetaClass().Get();
            }

            if (auto* left = CastField<FSoftClassProperty>(delegateProperty))
            {
                auto* right = CastField<FSoftClassProperty>(functionProperty);
                return right
                    && left->GetMetaClass().Get() == right->GetMetaClass().Get();
            }

            if (auto* left = CastField<FObjectPropertyBase>(delegateProperty))
            {
                auto* right = CastField<FObjectPropertyBase>(functionProperty);
                return right
                    && left->GetPropertyClass().Get() == right->GetPropertyClass().Get();
            }

            if (PropertyHelper::IsPropertyA(
                    delegateProperty, DragonWilds::StaticClassStorage::EnumPropertyStaticClass))
            {
                if (!PropertyHelper::IsPropertyA(
                        functionProperty, DragonWilds::StaticClassStorage::EnumPropertyStaticClass))
                    return false;

                // UE4SS 3.0.1 exposes FEnumProperty layout but does not mark it
                // as an FFieldDerivative for CastField's concept constraints.
                // Runtime field-class verification above makes this cast safe.
                auto* left = reinterpret_cast<FEnumProperty*>(delegateProperty);
                auto* right = reinterpret_cast<FEnumProperty*>(functionProperty);
                return left->GetEnum() == right->GetEnum();
            }

            if (auto* left = CastField<FByteProperty>(delegateProperty))
            {
                auto* right = CastField<FByteProperty>(functionProperty);
                return right && left->GetEnum().Get() == right->GetEnum().Get();
            }

            if (auto* left = CastField<FArrayProperty>(delegateProperty))
            {
                auto* right = CastField<FArrayProperty>(functionProperty);
                return right && RuntimePropertyTypeCompatible(left->GetInner(), right->GetInner());
            }

            if (auto* left = CastField<FSetProperty>(delegateProperty))
            {
                auto* right = CastField<FSetProperty>(functionProperty);
                return right && RuntimePropertyTypeCompatible(
                    left->GetElementProp(), right->GetElementProp());
            }

            if (auto* left = CastField<FMapProperty>(delegateProperty))
            {
                auto* right = CastField<FMapProperty>(functionProperty);
                return right
                    && RuntimePropertyTypeCompatible(left->GetKeyProp(), right->GetKeyProp())
                    && RuntimePropertyTypeCompatible(left->GetValueProp(), right->GetValueProp());
            }

            // Primitive reflected property classes already matched above. Raw
            // byte offsets and ParmsSize are deliberately not part of delegate
            // compatibility because Unreal may pad equivalent signatures
            // differently between generated functions and delegate signatures.
            return true;
        }

        std::vector<FProperty*> RuntimeCallableParameters(UFunction* function)
        {
            std::vector<FProperty*> result;
            if (!function) return result;
            for (auto* property : TFieldRange<FProperty>(
                function, EFieldIterationFlags::Default))
            {
                if (property->HasAnyPropertyFlags(CPF_Parm)
                    && !property->HasAnyPropertyFlags(CPF_ReturnParm))
                    result.push_back(property);
            }
            return result;
        }

        bool RuntimeCallableCompatible(UFunction* delegateSignature, UFunction* targetFunction)
        {
            if (!delegateSignature || !targetFunction) return false;

            const auto delegateParameters = RuntimeCallableParameters(delegateSignature);
            const auto targetParameters = RuntimeCallableParameters(targetFunction);

            // Match UE4SS's delegate Add behavior without permitting an unsafe
            // target that requires arguments the delegate will never provide.
            // Unreal can pass a larger delegate parameter buffer to a function
            // that consumes only its leading subset; the extra event arguments
            // are simply unused by the target UFunction.
            if (targetParameters.size() > delegateParameters.size()) return false;

            for (size_t index = 0; index < targetParameters.size(); ++index)
                if (!RuntimePropertyTypeCompatible(
                    delegateParameters[index], targetParameters[index]))
                    return false;

            auto* delegateReturn = delegateSignature->GetReturnProperty();
            auto* targetReturn = targetFunction->GetReturnProperty();

            // A target must not introduce a return value when the delegate has
            // none. If both have one, keep strict reflected type compatibility.
            if (!delegateReturn && targetReturn) return false;
            if (delegateReturn && targetReturn
                && !RuntimePropertyTypeCompatible(delegateReturn, targetReturn))
                return false;
            return true;
        }

        bool RuntimeObjectUsable(UObject* object)
        {
            return object
                && object->GetClassPrivate()
                && !object->HasAnyFlags(static_cast<EObjectFlags>(
                    RF_ClassDefaultObject | RF_ArchetypeObject
                    | RF_BeginDestroyed | RF_FinishDestroyed
                    | RF_NeedLoad | RF_NeedPostLoad | RF_NeedInitialization));
        }

        std::vector<UObject*> RuntimeObjectArrayValues(
            UObject* container,
            const RC::StringType& propertyName,
            int32_t maximum = 512)
        {
            std::vector<UObject*> result;
            if (!RuntimeObjectUsable(container)) return result;

            auto* arrayProperty = CastField<FArrayProperty>(
                PropertyHelper::GetPropertyByName(
                    container->GetClassPrivate(), propertyName));
            auto* objectInner = arrayProperty
                ? CastField<FObjectPropertyBase>(arrayProperty->GetInner())
                : nullptr;
            if (!arrayProperty || !objectInner
                || arrayProperty->GetArrayDim() != 1
                || objectInner->GetElementSize() != sizeof(UObject*))
                return result;

            FScriptArrayHelper helper(
                arrayProperty,
                arrayProperty->ContainerPtrToValuePtr<void>(container));
            if (helper.Num() < 0 || helper.Num() > maximum)
                throw std::runtime_error(std::format(
                    "Runtime widget object array '{}' exceeded the safety limit",
                    RC::to_string(propertyName)));

            result.reserve(static_cast<size_t>(helper.Num()));
            for (int32_t index = 0; index < helper.Num(); ++index)
            {
                auto* value = objectInner->GetObjectPropertyValue(helper.GetRawPtr(index));
                if (RuntimeObjectUsable(value))
                    result.push_back(value);
            }
            return result;
        }

        bool RuntimeOuterChainContains(UObject* candidate, UObject* expectedOuter)
        {
            if (!candidate || !expectedOuter) return false;
            auto* current = candidate->GetOuterPrivate();
            for (int depth = 0; current && depth < 16; ++depth)
            {
                if (current == expectedOuter) return true;
                current = current->GetOuterPrivate();
            }
            return false;
        }

        bool RuntimeUiNameValid(const std::string& name)
        {
            if (name.empty() || name.size() > 64) return false;
            return std::all_of(name.begin(), name.end(), [](unsigned char value) {
                return std::isalnum(value) || value == '_';
            });
        }

        const TCHAR* RuntimeUiPrimitivePath(std::string type)
        {
            std::transform(type.begin(), type.end(), type.begin(),
                [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
            if (type == "canvaspanel" || type == "canvas") return TEXT("/Script/UMG.CanvasPanel");
            if (type == "border") return TEXT("/Script/UMG.Border");
            if (type == "textblock" || type == "text") return TEXT("/Script/UMG.TextBlock");
            if (type == "image") return TEXT("/Script/UMG.Image");
            if (type == "button") return TEXT("/Script/UMG.Button");
            return nullptr;
        }

        bool RuntimeStorefrontTokenMatches(std::string token)
        {
            std::transform(token.begin(), token.end(), token.begin(),
                [](unsigned char value) { return static_cast<char>(std::tolower(value)); });

            const auto storefront = PS::Storefront::Current();
            if (token == "any" || token == "all" || token == "universal") return true;
            if (token == "gamepass" || token == "wingdk" || token == "xbox")
                return storefront == PS::Storefront::Kind::GamePass;
            // Old schema tokens remain aliases; emitted/displayed names use
            // Steam/Epic. This does not claim a separate GOG distribution.
            if (token == "steam" || token == "steamepic" || token == "epic"
                || token == "steamgog" || token == "gog" || token == "win64")
                return storefront == PS::Storefront::Kind::SteamEpic;
            if (token == "unknown")
                return storefront == PS::Storefront::Kind::Unknown;
            throw std::runtime_error("Blueprint $RuntimeWidget $Storefront contains an unsupported value");
        }

        bool RuntimeStorefrontMatches(const nlohmann::json& value)
        {
            if (value.is_string())
                return RuntimeStorefrontTokenMatches(value.get<std::string>());
            if (value.is_array())
            {
                if (value.empty())
                    throw std::runtime_error("Blueprint $RuntimeWidget $Storefront array cannot be empty");
                for (const auto& entry : value)
                {
                    if (!entry.is_string())
                        throw std::runtime_error("Blueprint $RuntimeWidget $Storefront array must contain strings");
                    if (RuntimeStorefrontTokenMatches(entry.get<std::string>()))
                        return true;
                }
                return false;
            }
            throw std::runtime_error("Blueprint $RuntimeWidget $Storefront must be a string or array");
        }
    }
    DragonWildsBlueprintModLoader::DragonWildsBlueprintModLoader() : DragonWildsModLoaderBase("blueprints")
    {
        SetDisplayName(TEXT("Blueprints Loader"));
    }

    DragonWildsBlueprintModLoader::~DragonWildsBlueprintModLoader()
    {
        if (m_runtimeWidgetCallbackId != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_runtimeWidgetCallbackId);
        if (m_worldTeardownCallbackId != Hook::ERROR_ID)
            Hook::UnregisterCallback(m_worldTeardownCallbackId);
        ResetHooks();
        ActorInitializedObserver = nullptr;
        ActorInitializedObservers.clear();

        ClearWorldVisualEffects();
        ClearRuntimeUiInstances();
        ClearRuntimeWidgetState();
        m_reportedRuntimeWidgetFailures.clear();
        m_reportedRuntimeUiFailures.clear();
        m_runtimeWidgetRules.clear();
        m_runtimeUiRules.clear();
        m_runtimeWidgetOwnerClasses.clear();m_runtimeWidgetPathOwners.clear();
        m_modsMap.clear();
    }

    void DragonWildsBlueprintModLoader::ClearWorldVisualEffects()
    {
        for (const auto& ref : m_ghostRoots)
            if (auto* material=ref.Get()) if (material->IsRootSet()) material->ClearRootSet();
        m_ghostRoots.clear();
        m_ghostMaterials.clear();
    }

    void DragonWildsBlueprintModLoader::ClearRuntimeWidgetState()
    {
        m_runtimeWidgetActiveRules.clear();
        m_runtimeWidgetCompletedRules.clear();
        m_runtimeWidgetObservedTargets.clear();
        m_runtimeOwnerClassPaths.clear();
    }

    void DragonWildsBlueprintModLoader::ClearRuntimeUiInstances()
    {
        m_runtimeUiTearingDown = true;
        for (auto& [key, instance] : m_runtimeUiInstances)
        {
            auto* widget = instance.Widget.Get();
            if (!widget) continue;
            try
            {
                const auto functionName = RC::StringType(TEXT("RemoveFromParent"));
                auto* function = widget->GetFunctionByNameInChain(functionName.c_str());
                if (function && function->GetParmsSize() == 0)
                    ActorHelper::FunctionCall(widget, function).Invoke();
            }
            catch (...) {}
        }
        m_runtimeUiInstances.clear();
        m_runtimeUiActiveRules.clear();
        m_runtimeUiTearingDown = false;
    }

    void DragonWildsBlueprintModLoader::RemoveRuntimeUiInstancesForOwner(UObject* owner)
    {
        if (!owner || m_runtimeUiTearingDown) return;

        m_runtimeUiTearingDown = true;
        for (auto it = m_runtimeUiInstances.begin(); it != m_runtimeUiInstances.end();)
        {
            auto* instanceOwner = it->second.Owner.Get();
            if (instanceOwner != owner)
            {
                ++it;
                continue;
            }

            if (auto* widget = it->second.Widget.Get())
            {
                try
                {
                    const auto removeName = RC::StringType(TEXT("RemoveFromParent"));
                    auto* remove = widget->GetFunctionByNameInChain(removeName.c_str());
                    if (remove && remove->GetParmsSize() == 0)
                        ActorHelper::FunctionCall(widget, remove).Invoke();
                }
                catch (...) {}
            }
            it = m_runtimeUiInstances.erase(it);
        }

        for (auto it = m_runtimeWidgetObservedTargets.begin();
             it != m_runtimeWidgetObservedTargets.end();)
        {
            if (it->second.Owner.Get() == owner)
                it = m_runtimeWidgetObservedTargets.erase(it);
            else
                ++it;
        }

        m_runtimeUiTearingDown = false;
    }

    void DragonWildsBlueprintModLoader::SetActorInitializedObserver(
        std::function<void(AActor*)> observer)
    {
        ActorInitializedObserver = std::move(observer);
    }

    uint64_t DragonWildsBlueprintModLoader::RegisterActorInitializedObserver(
        std::function<void(AActor*)> observer)
    {
        const auto observerId = NextActorObserverId++;
        ActorInitializedObservers.emplace(observerId, std::move(observer));
        return observerId;
    }

    void DragonWildsBlueprintModLoader::UnregisterActorInitializedObserver(uint64_t observerId)
    {
        if (observerId != 0)
        {
            ActorInitializedObservers.erase(observerId);
        }
    }

    void DragonWildsBlueprintModLoader::OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase)
    {
        if (engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit)
        {
            PS::JsonHelpers::ParseJsonFilesInPathWithSource(loaderPath,
                [&](const nlohmann::json& data, const std::filesystem::path& source) {
                LoadSafe(data, modName, PS::StructuredDiagnosticB2::Utf8Path(source));
            });
        }
        else if (engineLifecyclePhase == EEngineLifecyclePhase::GameInstanceInit)
        {
            PS::JsonHelpers::ParseJsonFilesInPathWithSource(loaderPath,
                [&](const nlohmann::json& data, const std::filesystem::path& source) {
                LoadUnsafe(data, modName, PS::StructuredDiagnosticB2::Utf8Path(source));
            });
        }
    }

    void DragonWildsBlueprintModLoader::OnAutoReload(const std::filesystem::path::string_type& modName, const std::filesystem::path& modFilePath)
    {
        PS::JsonHelpers::ParseJsonFileInPath(modFilePath, [&](const nlohmann::json& data) {
            const auto requiresRestart = [](const nlohmann::json& item) {
                return item.is_object()
                    && (item.contains("$Patch")
                        || item.contains("$Target")
                        || item.contains("$RuntimeWidget")
                        || item.contains("$RuntimeUI"));
            };
            if (requiresRestart(data) || std::any_of(data.begin(), data.end(), requiresRestart)) {
                const PS::StructuredDiagnosticB2::Provenance context{RC::to_string(modName),
                    PS::StructuredDiagnosticB2::SourceWithinSection(modFilePath,"blueprints"),{},
                    PS::StructuredDiagnosticB2::NewOperationId("blueprint")};
                if(!PS::StructuredDiagnosticB2::Report("RS-BP-003","Warning","Deferred","BlueprintLoader",
                    "Blueprint changes require restart",
                    "Runtime or $Patch rules were changed by live reload; existing objects and rules require a restart.",
                    context,"Reload"))
                    PS::Log<LogLevel::Warning>(STR("Blueprint runtime/$Patch rules changed in {}. Restart the game to reload rules and existing objects.\n"), modName);
                return;
            }
            LoadUnsafe(data,modName,PS::StructuredDiagnosticB2::SourceWithinSection(modFilePath,"blueprints"));
        });
    }

    bool DragonWildsBlueprintModLoader::CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase)
    {
        if (engineLifecyclePhase == EEngineLifecyclePhase::PostEngineInit)
        {
            return true;
        }

        return false;
    }

    bool DragonWildsBlueprintModLoader::OnInitialize()
    {
        // Require both hooks before enabling writes.
        HooksReady.store(false, std::memory_order_release);
        std::string installingHook="UBlueprintGeneratedClass::PostLoad";
        try
        {
            if (!HookPostLoad())
            {
                ResetHooks();
                const PS::StructuredDiagnosticB2::Provenance context{{},{},"UBlueprintGeneratedClass::PostLoad",
                    PS::StructuredDiagnosticB2::NewOperationId("blueprint-hook")};
                if(!PS::StructuredDiagnosticB2::Report("RS-BP-002","Error","Failed","BlueprintLoader",
                    "Required Blueprint lifecycle hook unavailable",
                    "The Blueprint PostLoad hook could not be installed; Blueprint modifications are disabled.",
                    context,"Validation"))
                    PS::Log<LogLevel::Error>(TEXT("Cannot hook UBlueprintGeneratedClass::PostLoad which means blueprint mods will not function properly.\n"));
                return false;
            }

            installingHook="AActor::PostInitComponents";
            if (!HookPostInitComponents())
            {
                ResetHooks();
                const PS::StructuredDiagnosticB2::Provenance context{{},{},"AActor::PostInitComponents",
                    PS::StructuredDiagnosticB2::NewOperationId("blueprint-hook")};
                if(!PS::StructuredDiagnosticB2::Report("RS-BP-002","Error","Failed","BlueprintLoader",
                    "Required Blueprint lifecycle hook unavailable",
                    "The Actor PostInitComponents hook could not be installed; Blueprint modifications are disabled.",
                    context,"Validation"))
                    PS::Log<LogLevel::Error>(TEXT("Cannot hook AActor::PostInitComponents which means blueprint mods will not function properly.\n"));
                return false;
            }

            installingHook.clear();
            HooksReady.store(true, std::memory_order_release);
            Hook::FCallbackOptions options{};
            options.OwnerModName = TEXT("RuneSchema");
            options.HookName = TEXT("BlueprintGhostWorldTeardown");
            m_worldTeardownCallbackId = Hook::RegisterInitGameStatePreCallback(
                [this](Hook::TCallbackIterationData<void>&, AGameModeBase*) {
                    ClearWorldVisualEffects();
                    ClearRuntimeUiInstances();
                    ClearRuntimeWidgetState();
                }, options);
            if (m_worldTeardownCallbackId == Hook::ERROR_ID) {
                PS::LogStructuredFallback<LogLevel::Warning>(
                    PS::StructuredDiagnosticB3C::Report("RS-BP-004","Warning","Partial","BlueprintLoader",
                    "Blueprint world-teardown cleanup hook unavailable","Visual/runtime UI cleanup observer could not be registered.",{}, {},"BlueprintWorldTeardown","Validation"),
                    TEXT("Blueprint ghost world-teardown cleanup could not be registered.\n"));
            }

            return true;
        }
        catch (...)
        {
            if(!installingHook.empty()) {
                const PS::StructuredDiagnosticB2::Provenance context{{},{},installingHook,
                    PS::StructuredDiagnosticB2::NewOperationId("blueprint-hook")};
                (void)PS::StructuredDiagnosticB2::Report("RS-BP-002","Error","Failed","BlueprintLoader",
                    "Required Blueprint lifecycle hook unavailable",
                    "A Blueprint lifecycle hook could not be installed; Blueprint modifications are disabled.",
                    context,"Validation");
            }
            if (m_runtimeWidgetCallbackId != Hook::ERROR_ID) {
                Hook::UnregisterCallback(m_runtimeWidgetCallbackId);
                m_runtimeWidgetCallbackId = Hook::ERROR_ID;
            }
            ResetHooks();
            throw;
        }
    }

    void DragonWildsBlueprintModLoader::EnsureRuntimeWidgetObserver()
    {
        if(m_runtimeWidgetCallbackId!=Hook::ERROR_ID||(m_runtimeWidgetRules.empty()&&m_runtimeUiRules.empty()))return;
        Hook::FCallbackOptions options{};options.OwnerModName=TEXT("RuneSchema");options.HookName=TEXT("BlueprintRuntimeWidget");
        m_runtimeWidgetCallbackId=Hook::RegisterProcessEventPostCallback(
            [this](Hook::TCallbackIterationData<void>&,UObject* source,UFunction* function,void*){
                try{ObserveRuntimeWidgetEvent(source,function);}
                catch(const std::exception& error){PS::RoutineLog("blueprints",STR("Blueprint $RuntimeWidget event failed: {}.\n"),PS::ToWideSafe(error.what()));}
            },options);
        if(m_runtimeWidgetCallbackId==Hook::ERROR_ID)throw std::runtime_error("Blueprint $RuntimeWidget ProcessEvent observer registration failed");
    }

    void DragonWildsBlueprintModLoader::RegisterRuntimeWidgetEvents(const nlohmann::json& rule)
    {
        if (m_runtimeWidgetAnyEvent) return;
        m_runtimeWidgetAnyEvent = PS::RuntimeWidgetEvents::Collect(rule, [&](const std::string& name) {
            m_runtimeWidgetEvents.emplace(to_generic_string(name), FNAME_Add);
        });
    }

    FName DragonWildsBlueprintModLoader::RuntimeWidgetOwnerClassPath(UClass* type)
    {
        if(!type)return NAME_None;
        if(const auto found=m_runtimeOwnerClassPaths.find(type);found!=m_runtimeOwnerClassPaths.end()&&found->second.Type.Get()==type)return found->second.Path;
        // Widget hierarchies seen through ProcessEvent span thousands of classes; a small cap rebuilt paths constantly.
        if(m_runtimeOwnerClassPaths.size()>=8192)m_runtimeOwnerClassPaths.clear();
        const auto path=FName(type->GetPathName(),FNAME_Find);
        m_runtimeOwnerClassPaths.insert_or_assign(type,RuntimeOwnerClassPath{PS::WeakObjectHandle(type),path});return path;
    }

    void DragonWildsBlueprintModLoader::ResetHooks()
    {
        HooksReady.store(false, std::memory_order_release);
        PostInitComponentsHook = {};
        PostLoadHook = {};
        PostInitComponentsCallback = nullptr;
        PostLoadCallback = nullptr;
    }

    bool DragonWildsBlueprintModLoader::HookPostLoad()
    {
        auto vtable = DragonWilds::GetVTablePtrByClassPath(TEXT("/Script/Engine.BlueprintGeneratedClass"));
        if (!vtable)
        {
            PS::LogStructuredFallback<LogLevel::Error>(
                PS::StructuredDiagnosticB3C::Report("RS-BP-005","Error","Blocked","BlueprintLoader",
                "Blueprint PostLoad vtable unavailable","The generated-class vtable pointer could not be resolved.",{}, {},"BlueprintPostLoad","Resolution"),
                STR("Something went wrong with getting VTable pointer for UBlueprintGeneratedClass."));
            return false;
        }

        void* postloadPtr = ResolveLifecycle(vtable,UObject::VTableLayoutMap,TEXT("PostLoad"));
        PS::Log<LogLevel::Verbose>(TEXT("Found UBlueprintGeneratedClass::PostLoad: {}\n"), postloadPtr);

        PostLoadCallback = [&](UClass* actorClass) {
            ModifyObject(actorClass->GetClassDefaultObject());
        };

        return PS::InstallInlineHook(PostLoadHook, postloadPtr,
            reinterpret_cast<void*>(PostLoad));
    }

    bool DragonWildsBlueprintModLoader::HookPostInitComponents()
    {
        auto vtable = DragonWilds::GetVTablePtrByClassPath(TEXT("/Script/Engine.Actor"));
        if (!vtable)
        {
            PS::LogStructuredFallback<LogLevel::Error>(
                PS::StructuredDiagnosticB3C::Report("RS-BP-006","Error","Blocked","BlueprintLoader",
                "Actor PostInitComponents vtable unavailable","The Actor vtable pointer could not be resolved.",{}, {},"ActorPostInitComponents","Resolution"),
                TEXT("Something went wrong with getting VTable pointer for AActor.\n"));
            return false;
        }

        void* postInitCompsPtr = ResolveLifecycle(vtable,AActor::VTableLayoutMap,TEXT("PostInitializeComponents"));
        PS::Log<LogLevel::Verbose>(TEXT("Found AActor::PostInitializeComponents: {}\n"), postInitCompsPtr);

        PostInitComponentsCallback = [&](AActor* self) {
            ModifyObject(self);

            auto actorClass = self->GetClassPrivate();
            if (!actorClass)
            {
                return;
            }

            const RC::StringType componentArrayNames[] = {
                TEXT("BlueprintCreatedComponents"),
                TEXT("InstanceComponents")
            };

            for (const auto& arrayName : componentArrayNames)
            {
                auto arrayPropertyBase = DragonWilds::PropertyHelper::GetPropertyByName(actorClass, arrayName);
                auto arrayProperty = CastField<FArrayProperty>(arrayPropertyBase);
                if (!arrayProperty)
                {
                    continue;
                }

                auto objectInner = CastField<FObjectProperty>(arrayProperty->GetInner());
                if (!objectInner)
                {
                    continue;
                }

                FScriptArrayHelper arrayHelper(arrayProperty, arrayProperty->ContainerPtrToValuePtr<void>(self));
                for (int32 index = 0; index < arrayHelper.Num(); ++index)
                {
                    UObject* component = objectInner->GetObjectPropertyValue(arrayHelper.GetRawPtr(index));
                    if (component)
                    {
                        ModifyObject(component);
                    }
                }
            }

            if (ActorInitializedObserver)
            {
                ActorInitializedObserver(self);
            }
            for (const auto& [observerId, observer] : ActorInitializedObservers)
            {
                if (observer)
                {
                    observer(self);
                }
            }
            ApplyBlueprintVisualEffect(self);
        };

        return PS::InstallInlineHook(PostInitComponentsHook, postInitCompsPtr,
            reinterpret_cast<void*>(PostInitComponents));
    }

    void DragonWildsBlueprintModLoader::LoadSafe(const nlohmann::json& data, const RC::StringType& modName,
        const std::string& source)
    {
        if (data.is_array()) { for (const auto& entry : data) LoadSafe(entry, modName, source); return; }
        static constexpr std::array<std::string_view, 0> noProtected{};
        if (const auto patch = JsonPatchDirective::Parse(data, noProtected, "blueprint"))
        {
            m_pendingBlueprintPatches.push_back({{{patch->Reference, patch->Changes}},modName,source});
            WarnPatchConflicts(m_patchConflicts, "blueprints:" + patch->Reference, patch->Changes, RC::to_string(modName), false);
            return;
        }
        for (auto& [assetName, assetData] : data.items())
        {
            if (assetName.starts_with("$"))
            {
                continue;
            }

            auto assetNameWide = RC::to_generic_string(assetName);
            nlohmann::json staticData = assetData;

            if (assetData.is_object())
            {
                if (const auto runtime = assetData.find("$RuntimeWidget"); runtime != assetData.end())
                {
                    RegisterRuntimeWidgetRules(assetName, *runtime, modName);
                    staticData.erase("$RuntimeWidget");
                }
                if (const auto runtimeUi = assetData.find("$RuntimeUI"); runtimeUi != assetData.end())
                {
                    RegisterRuntimeUiRules(assetName, *runtimeUi, modName);
                    staticData.erase("$RuntimeUI");
                }
            }

            if (const auto patch = JsonPatchDirective::Parse(staticData, noProtected, "blueprint"))
            {
                m_pendingBlueprintPatches.push_back({{{patch->Reference, patch->Changes}},modName,source});
                WarnPatchConflicts(m_patchConflicts, "blueprints:" + patch->Reference, patch->Changes, RC::to_string(modName), false);
                continue;
            }
            if (!PS::BlueprintPathRules::IsMountedBlueprintPath(assetName) && !staticData.empty())
            {
                auto assetFName = FName(assetNameWide, FNAME_Add);
                auto newMod = DragonWildsBlueprintMod(assetFName, staticData,modName,source,
                    PS::StructuredDiagnosticB2::NewOperationId("blueprint"));
                auto it = m_modsMap.find(assetFName);
                if (it != m_modsMap.end())
                {
                    m_modsMap.at(assetFName).push_back(newMod);
                }
                else
                {
                    auto newModContainer = std::vector<DragonWildsBlueprintMod>{
                        newMod
                    };
                    m_modsMap.emplace(assetFName, newModContainer);
                }
            }
        }
    }

    void DragonWildsBlueprintModLoader::RegisterRuntimeWidgetRules(
        const std::string& identity,
        const nlohmann::json& runtimeWidgets,
        const RC::StringType& modName)
    {
        if (!runtimeWidgets.is_object())
            throw std::runtime_error("Blueprint $RuntimeWidget must be an object keyed by widget path");

        auto classPath = identity;
        if (PS::BlueprintPathRules::IsMountedBlueprintPath(classPath))
        {
            classPath = PS::BlueprintPathRules::NormalizeBlueprintClassPath(classPath);
            if (classPath.empty() || !classPath.ends_with("_C"))
                throw std::runtime_error("Blueprint $RuntimeWidget path must identify a generated class ending _C");
        }
        else
        {
            if (classPath.contains('/') || classPath.contains('.') || !classPath.ends_with("_C"))
                throw std::runtime_error("Blueprint $RuntimeWidget requires a class name ending _C or a mounted /Root/ class path");
        }

        if (const auto storefront = runtimeWidgets.find("$Storefront");
            storefront != runtimeWidgets.end() && !RuntimeStorefrontMatches(*storefront))
        {
            const auto message = runtimeWidgets.value("$SkipMessage", std::string{});
            if (!message.empty() && PS::Storefront::Current() != PS::Storefront::Kind::Unknown)
                PS::Log<LogLevel::Normal>(STR("[{}] {}\n"), modName, PS::ToWideSafe(message.c_str()));
            else
                PS::Log<LogLevel::Verbose>(
                    STR("Blueprint $RuntimeWidget rules from '{}' skipped on storefront {}.\n"),
                    modName,
                    PS::ToWideSafe(PS::Storefront::Name(PS::Storefront::Current())));
            return;
        }

        const auto ownerClass = FName(to_generic_string(classPath), FNAME_Add);
        for (const auto& [widgetPath, ruleData] : runtimeWidgets.items())
        {
            if (widgetPath == "$Storefront" || widgetPath == "$SkipMessage")
                continue;
            if (widgetPath.empty() || widgetPath.starts_with("$"))
                throw std::runtime_error("Blueprint $RuntimeWidget metadata/widget path was invalid");
            if (!ruleData.is_object())
                throw std::runtime_error("Blueprint $RuntimeWidget rule must be an object");

            m_runtimeWidgetRules.push_back({
                ownerClass,
                to_generic_string(widgetPath),
                ruleData,
                modName
            });
            RegisterRuntimeWidgetEvents(ruleData);
            m_runtimeWidgetOwnerClasses.insert(ownerClass);
            if(classPath.starts_with('/'))m_runtimeWidgetPathOwners.insert(ownerClass);
            m_runtimeOwnerClassPaths.clear();EnsureRuntimeWidgetObserver();
        }
    }

    void DragonWildsBlueprintModLoader::RegisterRuntimeUiRules(
        const std::string& identity,
        const nlohmann::json& runtimeUi,
        const RC::StringType& modName)
    {
        if (!runtimeUi.is_object())
            throw std::runtime_error("Blueprint $RuntimeUI must be an object keyed by UI name");

        auto classPath = identity;
        if (PS::BlueprintPathRules::IsMountedBlueprintPath(classPath))
        {
            classPath = PS::BlueprintPathRules::NormalizeBlueprintClassPath(classPath);
            if (classPath.empty() || !classPath.ends_with("_C"))
                throw std::runtime_error("Blueprint $RuntimeUI path must identify a generated class ending _C");
        }
        else
        {
            if (classPath.contains('/') || classPath.contains('.') || !classPath.ends_with("_C"))
                throw std::runtime_error("Blueprint $RuntimeUI requires a class name ending _C or a mounted /Root/ class path");
        }

        if (const auto storefront = runtimeUi.find("$Storefront");
            storefront != runtimeUi.end() && !RuntimeStorefrontMatches(*storefront))
        {
            const auto message = runtimeUi.value("$SkipMessage", std::string{});
            if (!message.empty() && PS::Storefront::Current() != PS::Storefront::Kind::Unknown)
                PS::Log<LogLevel::Normal>(STR("[{}] {}\n"), modName, PS::ToWideSafe(message.c_str()));
            return;
        }

        const auto ownerClass = FName(to_generic_string(classPath), FNAME_Add);
        size_t count = 0;
        for (const auto& [uiName, ruleData] : runtimeUi.items())
        {
            if (uiName == "$Storefront" || uiName == "$SkipMessage")
                continue;
            if (!RuntimeUiNameValid(uiName))
                throw std::runtime_error("Blueprint $RuntimeUI names must use only letters, numbers, and underscores");
            if (!ruleData.is_object())
                throw std::runtime_error("Blueprint $RuntimeUI rule must be an object");
            if (++count > 16)
                throw std::runtime_error("Blueprint $RuntimeUI block exceeds the 16-widget safety limit");

            const auto root = ruleData.find("Root");
            if (root == ruleData.end() || !root->is_object())
                throw std::runtime_error("Blueprint $RuntimeUI rule requires a Root object");

            m_runtimeUiRules.push_back({
                ownerClass,
                uiName,
                ruleData,
                modName
            });
            RegisterRuntimeWidgetEvents(ruleData);
            m_runtimeWidgetOwnerClasses.insert(ownerClass);
            if(classPath.starts_with('/'))m_runtimeWidgetPathOwners.insert(ownerClass);
            m_runtimeOwnerClassPaths.clear();EnsureRuntimeWidgetObserver();
        }
    }

    RC::Unreal::UObject* DragonWildsBlueprintModLoader::ResolveRuntimeWidgetPath(
        UObject* owner,
        const RC::StringType& widgetPath)
    {
        if (!owner || widgetPath.empty()) return nullptr;

        UObject* current = owner;
        size_t offset = 0;
        while (offset < widgetPath.size())
        {
            const auto dot = widgetPath.find(TEXT('.'), offset);
            const auto length = dot == RC::StringType::npos ? widgetPath.size() - offset : dot - offset;
            if (!length) return nullptr;

            const auto segment = widgetPath.substr(offset, length);
            auto* objectProperty = CastField<FObjectProperty>(
                PropertyHelper::GetPropertyByName(current->GetClassPrivate(), segment));
            if (!objectProperty) return nullptr;

            current = objectProperty->GetObjectPropertyValue(
                objectProperty->ContainerPtrToValuePtr<void>(current));
            if (!current) return nullptr;

            if (dot == RC::StringType::npos) break;
            offset = dot + 1;
        }

        return current;
    }

    bool DragonWildsBlueprintModLoader::RuntimeWidgetPathContains(
        UObject* owner,
        UObject* candidate,
        const RC::StringType& widgetPath)
    {
        if (!owner || !candidate || widgetPath.empty()) return false;
        if (owner == candidate) return true;

        UObject* current = owner;
        size_t offset = 0;
        while (offset < widgetPath.size())
        {
            const auto dot = widgetPath.find(TEXT('.'), offset);
            const auto length = dot == RC::StringType::npos ? widgetPath.size() - offset : dot - offset;
            if (!length) return false;

            const auto segment = widgetPath.substr(offset, length);
            auto* objectProperty = CastField<FObjectProperty>(
                PropertyHelper::GetPropertyByName(current->GetClassPrivate(), segment));
            if (!objectProperty) return false;

            current = objectProperty->GetObjectPropertyValue(
                objectProperty->ContainerPtrToValuePtr<void>(current));
            if (!current) return false;
            if (current == candidate) return true;

            if (dot == RC::StringType::npos) break;
            offset = dot + 1;
        }
        return false;
    }

    UObject* DragonWildsBlueprintModLoader::FindRuntimeWidgetOwner(
        UObject* source,
        const FName& ownerClass)
    {
        UObject* current = source;
        for (int depth = 0; current && depth < 16; ++depth)
        {
            auto* type = current->GetClassPrivate();
            if (type)
            {
                const auto typeName = type->GetNamePrivate();
                if (ownerClass == typeName || (m_runtimeWidgetPathOwners.contains(ownerClass)&&ownerClass == RuntimeWidgetOwnerClassPath(type)))
                    return current;
            }
            current = current->GetOuterPrivate();
        }
        return nullptr;
    }

    void DragonWildsBlueprintModLoader::CollectRuntimeWidgetOwners(
        UObject* source,
        RuntimeWidgetOwnerList& owners)
    {
        if (m_runtimeWidgetOwnerClasses.empty()) return;
        // Classes already matched nearer the source; a farther outer of the
        // same class is not that class's owner (same result as one
        // FindRuntimeWidgetOwner walk per class).
        FName matched[34];
        size_t matchedCount = 0;
        const auto claim = [&](const FName& key) {
            if (key == NAME_None || !m_runtimeWidgetOwnerClasses.contains(key)) return false;
            for (size_t index = 0; index < matchedCount; ++index) if (matched[index] == key) return false;
            if (matchedCount < std::size(matched)) matched[matchedCount++] = key;
            return true;
        };
        const bool paths = !m_runtimeWidgetPathOwners.empty();
        UObject* current = source;
        for (int depth = 0; current && depth < 16 && matchedCount < m_runtimeWidgetOwnerClasses.size(); ++depth)
        {
            if (auto* type = current->GetClassPrivate())
            {
                bool owner = claim(type->GetNamePrivate());
                if (paths)
                {
                    const auto path = RuntimeWidgetOwnerClassPath(type);
                    if (m_runtimeWidgetPathOwners.contains(path) && claim(path)) owner = true;
                }
                if (owner) owners.Add(current);
            }
            current = current->GetOuterPrivate();
        }
    }

    bool DragonWildsBlueprintModLoader::RuntimeWidgetSelectorMatches(
        UObject* candidate,
        const nlohmann::json& selector) const
    {
        if (!RuntimeObjectUsable(candidate)) return false;

        const auto name = selector.value("Name", std::string{});
        const auto className = selector.value("Class", std::string{});
        if (name.empty() && className.empty())
            throw std::runtime_error("Blueprint $RuntimeWidget $Find requires Name or Class");

        if (!name.empty())
        {
            const auto wanted = FName(to_generic_string(name), FNAME_Find);
            if (wanted == NAME_None || candidate->GetFName() != wanted)
                return false;
        }

        if (!className.empty())
        {
            auto* type = candidate->GetClassPrivate();
            if (!type) return false;
            const auto actualName = RC::to_string(type->GetName());
            const auto actualPath = RC::to_string(type->GetPathName());
            if (className != actualName && className != actualPath)
                return false;
        }

        return true;
    }

    UObject* DragonWildsBlueprintModLoader::FindRuntimeWidgetTarget(
        UObject* owner,
        const RuntimeWidgetRule& rule)
    {
        const auto find = rule.Data.find("$Find");
        if (find == rule.Data.end()) return nullptr;
        if (!find->is_object())
            throw std::runtime_error("Blueprint $RuntimeWidget $Find must be an object");

        auto scope = find->value("Scope", std::string{});
        std::transform(scope.begin(), scope.end(), scope.begin(),
            [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
        if (scope.empty())
            throw std::runtime_error("Blueprint $RuntimeWidget $Find requires Scope");

        const auto name = find->value("Name", std::string{});
        const auto className = find->value("Class", std::string{});
        if (name.empty() && className.empty())
            throw std::runtime_error("Blueprint $RuntimeWidget $Find requires Name or Class");

        std::vector<UObject*> matches;
        std::unordered_set<UObject*> seen;
        const auto addMatch = [&](UObject* candidate) {
            if (!RuntimeWidgetSelectorMatches(candidate, *find)) return;
            if (seen.emplace(candidate).second)
                matches.push_back(candidate);
        };

        if (scope == "widgettree" || scope == "widget-tree")
        {
            if (name.empty())
                throw std::runtime_error("Blueprint $RuntimeWidget WidgetTree discovery requires Name");

            auto* treeProperty = CastField<FObjectPropertyBase>(
                PropertyHelper::GetPropertyByName(
                    owner->GetClassPrivate(), TEXT("WidgetTree")));
            auto* widgetTree = treeProperty
                ? treeProperty->GetObjectPropertyValue(
                    treeProperty->ContainerPtrToValuePtr<void>(owner))
                : nullptr;
            if (!RuntimeObjectUsable(widgetTree)) return nullptr;

            const auto widgetName = to_generic_string(name);
            const auto directPath = std::format(
                STR("{}.{}"), widgetTree->GetPathName(), widgetName);
            if (auto* direct = UECustom::UObjectGlobals::StaticFindObject(
                    nullptr, nullptr, directPath.c_str(), false);
                RuntimeObjectUsable(direct)
                    && RuntimeOuterChainContains(direct, widgetTree))
            {
                addMatch(direct);
            }

            if (matches.empty())
            {
                const auto wantedName = FName(widgetName, FNAME_Find);
                if (wantedName != NAME_None)
                {
                    RC::Unreal::UObjectGlobals::ForEachUObject(
                        [&](UObject* candidate, int32_t, int32_t) -> LoopAction {
                            if (!RuntimeObjectUsable(candidate)
                                || candidate->GetFName() != wantedName
                                || !RuntimeOuterChainContains(candidate, widgetTree))
                                return LoopAction::Continue;
                            addMatch(candidate);
                            return matches.size() > 1
                                ? LoopAction::Break : LoopAction::Continue;
                        });
                }
            }
        }
        else if (scope == "hud")
        {
            auto* controllerClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                nullptr, nullptr, TEXT("/Script/Dominion.DominionPlayerController"));
            if (!controllerClass) return nullptr;

            auto* ownerWorld = owner->GetWorld();
            TArray<UObject*> controllers;
            UECustom::UObjectGlobals::GetObjectsOfClass(
                controllerClass, controllers, true);
            if (controllers.Num() > 64)
                throw std::runtime_error("Blueprint $RuntimeWidget HUD discovery exceeded the controller safety limit");

            for (auto* controller : controllers)
            {
                if (!RuntimeObjectUsable(controller)
                    || (ownerWorld && controller->GetWorld() != ownerWorld))
                    continue;

                auto* hudProperty = CastField<FObjectPropertyBase>(
                    PropertyHelper::GetPropertyByName(
                        controller->GetClassPrivate(), TEXT("MyHUD")));
                auto* hud = hudProperty
                    ? hudProperty->GetObjectPropertyValue(
                        hudProperty->ContainerPtrToValuePtr<void>(controller))
                    : nullptr;
                if (!RuntimeObjectUsable(hud)) continue;

                for (auto* candidate : RuntimeObjectArrayValues(
                        hud, TEXT("HUDWidgetRefs"), 256))
                    addMatch(candidate);
            }
        }
        else if (scope == "commonui" || scope == "common-ui"
            || scope == "activatable")
        {
            auto* containerClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                nullptr, nullptr,
                TEXT("/Script/CommonUI.CommonActivatableWidgetContainerBase"));
            if (!containerClass) return nullptr;

            auto* ownerWorld = owner->GetWorld();
            TArray<UObject*> containers;
            UECustom::UObjectGlobals::GetObjectsOfClass(
                containerClass, containers, true);
            if (containers.Num() > 128)
                throw std::runtime_error("Blueprint $RuntimeWidget CommonUI discovery exceeded the container safety limit");

            for (auto* container : containers)
            {
                if (!RuntimeObjectUsable(container)
                    || (ownerWorld && container->GetWorld()
                        && container->GetWorld() != ownerWorld))
                    continue;

                for (auto* candidate : RuntimeObjectArrayValues(
                        container, TEXT("WidgetList"), 256))
                    addMatch(candidate);
            }
        }
        else
        {
            throw std::runtime_error(
                "Blueprint $RuntimeWidget $Find Scope must be WidgetTree, HUD, or CommonUI");
        }

        if (matches.size() > 1)
            throw std::runtime_error("Blueprint $RuntimeWidget $Find matched more than one live object");
        return matches.empty() ? nullptr : matches.front();
    }

    UObject* DragonWildsBlueprintModLoader::ResolveRuntimeWidgetTarget(
        UObject* owner,
        const RuntimeWidgetRule& rule)
    {
        if (auto* direct = ResolveRuntimeWidgetPath(owner, rule.WidgetPath))
            return direct;

        auto* discovered = FindRuntimeWidgetTarget(owner, rule);
        if (discovered)
        {
            m_runtimeWidgetObservedTargets[discovered] = {
                PS::WeakObject(discovered),
                PS::WeakObject(owner)
            };
        }
        return discovered;
    }

    UObject* DragonWildsBlueprintModLoader::ResolveRuntimeWidgetCallTarget(
        UObject* owner,
        UObject* widget,
        const std::string& targetPath)
    {
        if (targetPath.empty() || targetPath == "." || targetPath == "$Self"
            || targetPath == "$Target")
            return widget;
        if (targetPath == "$Owner")
            return owner;
        return ResolveRuntimeWidgetPath(owner, to_generic_string(targetPath));
    }

    bool DragonWildsBlueprintModLoader::RuntimeWidgetRuleMatchesEvent(
        const nlohmann::json& data,
        UFunction* function)
    {
        return PS::RuntimeWidgetEvents::Match(data, [&](const std::string& name) {
            return function && RC::to_string(function->GetName()) == name;
        });
    }

    bool DragonWildsBlueprintModLoader::RuntimeUiRuleMatchesEvent(
        const RuntimeUiRule& rule,
        UFunction* function)
    {
        return RuntimeWidgetRuleMatchesEvent(rule.Data, function);
    }

    std::string DragonWildsBlueprintModLoader::RuntimeWidgetRuleKey(
        UObject* owner,
        const RuntimeWidgetRule& rule) const
    {
        return std::to_string(reinterpret_cast<uintptr_t>(owner))
            + ":" + std::to_string(reinterpret_cast<uintptr_t>(&rule))
            + ":" + RC::to_string(rule.ModName)
            + ":" + RC::to_string(rule.WidgetPath);
    }

    void DragonWildsBlueprintModLoader::ApplyRuntimeWidgetActivation(
        UObject* widget,
        const RuntimeWidgetRule& rule)
    {
        const auto activation = rule.Data.find("$Activate");
        if (activation == rule.Data.end()) return;
        if (!activation->is_boolean())
            throw std::runtime_error("Blueprint $RuntimeWidget $Activate must be true or false");

        const auto functionName = activation->get<bool>()
            ? RC::StringType(TEXT("ActivateWidget"))
            : RC::StringType(TEXT("DeactivateWidget"));
        auto* function = widget->GetFunctionByNameInChain(functionName.c_str());
        if (!function)
            throw std::runtime_error("Blueprint $RuntimeWidget $Activate target is not a CommonUI activatable widget");

        if (function->GetParmsSize() != 0)
            throw std::runtime_error("Blueprint $RuntimeWidget activation function has an unexpected parameter contract");

        ActorHelper::FunctionCall(widget, function).Invoke();
    }

    void DragonWildsBlueprintModLoader::ApplyRuntimeWidgetCalls(
        UObject* owner,
        UObject* widget,
        const RuntimeWidgetRule& rule)
    {
        const auto calls = rule.Data.find("$Call");
        if (calls == rule.Data.end()) return;

        const auto invoke = [&](const nlohmann::json& callData) {
            if (!callData.is_object())
                throw std::runtime_error("Blueprint $RuntimeWidget $Call entries must be objects");

            const auto functionName = callData.value("Function", std::string{});
            if (functionName.empty())
                throw std::runtime_error("Blueprint $RuntimeWidget $Call requires Function");

            const auto targetPath = callData.value("Target", std::string{"$Self"});
            auto* targetObject = ResolveRuntimeWidgetCallTarget(owner, widget, targetPath);
            if (!targetObject)
                throw std::runtime_error("Blueprint $RuntimeWidget $Call target could not be resolved");

            const auto functionNameWide = to_generic_string(functionName);
            auto* targetFunction = targetObject->GetFunctionByNameInChain(functionNameWide.c_str());
            if (!targetFunction)
                throw std::runtime_error("Blueprint $RuntimeWidget $Call Function was not found on target");

            if (targetFunction->GetReturnProperty())
                throw std::runtime_error("Blueprint $RuntimeWidget $Call does not support return-valued functions yet");
            for (auto* property : RuntimeCallableParameters(targetFunction))
            {
                if (property->HasAnyPropertyFlags(CPF_OutParm))
                    throw std::runtime_error("Blueprint $RuntimeWidget $Call does not support output parameters yet");
            }

            auto args = callData.find("Args");
            if (args != callData.end() && !args->is_object())
                throw std::runtime_error("Blueprint $RuntimeWidget $Call Args must be an object");

            ActorHelper::FunctionCall call(targetObject, targetFunction);
            if (args != callData.end())
            {
                for (const auto& [argName, argValue] : args->items())
                {
                    const auto argNameWide = to_generic_string(argName);
                    auto* property = targetFunction->FindProperty(FName(argNameWide, FNAME_Find));
                    if (!property
                        || !property->HasAnyPropertyFlags(CPF_Parm)
                        || property->HasAnyPropertyFlags(CPF_ReturnParm))
                        throw std::runtime_error(std::format(
                            "Blueprint $RuntimeWidget $Call argument '{}' is not an input parameter",
                            argName));
                    call.JsonArg(argNameWide.c_str(), argValue);
                }
            }
            call.Invoke();
        };

        if (calls->is_object())
        {
            invoke(*calls);
            return;
        }
        if (calls->is_array())
        {
            if (calls->empty())
                throw std::runtime_error("Blueprint $RuntimeWidget $Call array cannot be empty");
            for (const auto& call : *calls) invoke(call);
            return;
        }

        throw std::runtime_error("Blueprint $RuntimeWidget $Call must be an object or array");
    }

    void DragonWildsBlueprintModLoader::ApplyRuntimeWidgetTextStyle(
        UObject* widget,
        const RuntimeWidgetRule& rule)
    {
        const auto style = rule.Data.find("$TextStyle");
        if (style == rule.Data.end()) return;
        if (!style->is_object() || style->empty())
            throw std::runtime_error("Blueprint $RuntimeWidget $TextStyle must be a non-empty object");

        nlohmann::json properties = nlohmann::json::object();
        nlohmann::json richTextStyle = nlohmann::json::object();
        const bool hasRichTextOverride = PropertyHelper::GetPropertyByName(
            widget->GetClassPrivate(), TEXT("DefaultTextStyleOverride")) != nullptr;
        const auto copy = [&](const char* authored, const char* reflected) {
            const auto found = style->find(authored);
            if (found != style->end()) properties[reflected] = *found;
        };
        const auto copyVisual = [&](const char* authored, const char* reflected) {
            const auto found = style->find(authored);
            if (found == style->end()) return;
            if (hasRichTextOverride)
                richTextStyle[reflected] = *found;
            else
                properties[reflected] = *found;
        };
        if (const auto color = style->find("Color"); color != style->end())
        {
            if (!color->is_object())
                throw std::runtime_error("Blueprint $RuntimeWidget $TextStyle Color must be an RGBA object");
            auto reflectedColor = color->contains("SpecifiedColor")
                ? *color : nlohmann::json{{"SpecifiedColor", *color}};
            if (hasRichTextOverride)
                richTextStyle["ColorAndOpacity"] = std::move(reflectedColor);
            else
                properties["ColorAndOpacity"] = std::move(reflectedColor);
        }
        copyVisual("ColorAndOpacity", "ColorAndOpacity");
        copyVisual("Font", "Font");
        copyVisual("ShadowColor", "ShadowColorAndOpacity");
        copyVisual("ShadowColorAndOpacity", "ShadowColorAndOpacity");
        copyVisual("ShadowOffset", "ShadowOffset");
        copy("MinDesiredWidth", "MinDesiredWidth");
        copy("AutoWrapText", "AutoWrapText");
        copy("Justification", "Justification");
        copy("Text", "Text");
        copy("TextStyleSet", "TextStyleSet");
        copy("DecoratorClasses", "DecoratorClasses");
        copy("TextTransformPolicy", "TextTransformPolicy");
        copy("LineHeightPercentage", "LineHeightPercentage");
        copy("WrapTextAt", "WrapTextAt");
        copy("Margin", "Margin");

        if (!richTextStyle.empty())
        {
            properties["DefaultTextStyleOverride"] = std::move(richTextStyle);
            if (PropertyHelper::GetPropertyByName(
                    widget->GetClassPrivate(), TEXT("bOverrideDefaultStyle")))
                properties["bOverrideDefaultStyle"] = true;
        }

        static const std::unordered_set<std::string> supported{
            "Color", "ColorAndOpacity", "Font", "ShadowColor",
            "ShadowColorAndOpacity", "ShadowOffset", "MinDesiredWidth",
            "AutoWrapText", "Justification", "Text", "TextStyleSet",
            "DecoratorClasses", "TextTransformPolicy", "LineHeightPercentage",
            "WrapTextAt", "Margin"
        };
        for (const auto& [name, value] : style->items())
            if (!supported.contains(name))
                throw std::runtime_error(std::format(
                    "Blueprint $RuntimeWidget $TextStyle member '{}' is unsupported", name));

        ApplyData(properties, widget, false);
        auto* synchronize = widget->GetFunctionByNameInChain(TEXT("SynchronizeProperties"));
        if (!synchronize || synchronize->GetParmsSize() != 0)
            throw std::runtime_error("Blueprint $RuntimeWidget $TextStyle target is not a synchronizable text widget");
        ActorHelper::FunctionCall(widget, synchronize).Invoke();
    }

    void DragonWildsBlueprintModLoader::ApplyRuntimeWidgetBinding(
        UObject* owner,
        UObject* widget,
        const RuntimeWidgetRule& rule)
    {
        const auto binding = rule.Data.find("$Bind");
        if (binding == rule.Data.end()) return;
        if (!binding->is_object())
            throw std::runtime_error("Blueprint $RuntimeWidget $Bind must be an object");

        const auto eventName = binding->value("Event", std::string{});
        const auto functionName = binding->value("Function", std::string{});
        const auto targetPath = binding->value("Target", std::string{});
        if (eventName.empty() || functionName.empty())
            throw std::runtime_error("Blueprint $RuntimeWidget $Bind requires Event and Function");

        UObject* targetObject = owner;
        if (!targetPath.empty() && targetPath != "." && targetPath != "$Owner")
        {
            targetObject = ResolveRuntimeWidgetPath(owner, to_generic_string(targetPath));
        }
        if (!targetObject)
            throw std::runtime_error("Blueprint $RuntimeWidget $Bind target could not be resolved");

        auto* delegateProperty = CastField<FMulticastDelegateProperty>(
            PropertyHelper::GetPropertyByName(
                widget->GetClassPrivate(),
                to_generic_string(eventName)));
        if (!delegateProperty)
            throw std::runtime_error("Blueprint $RuntimeWidget $Bind Event is not a multicast delegate");

        const auto functionNameWide = to_generic_string(functionName);
        const auto functionFName = FName(functionNameWide, FNAME_Add);
        auto* targetFunction = targetObject->GetFunctionByNameInChain(functionNameWide.c_str());
        if (!targetFunction)
            throw std::runtime_error("Blueprint $RuntimeWidget $Bind Function was not found on target");

        auto& signaturePtr = delegateProperty->GetSignatureFunction();
        if (!signaturePtr.Get())
            throw std::runtime_error("Blueprint $RuntimeWidget delegate signature was unavailable");

        // Mirror UE4SS XMulticastDelegateProperty::Add: once the delegate,
        // target object, and target UFunction have all resolved, bind the
        // FScriptDelegate directly. UE4SS does not impose an additional
        // reflected-parameter equality gate here, and valid Blueprint events
        // can expose wrapper/signature metadata that differs from the native
        // target function even though Unreal accepts the binding.
        void* propertyValue = delegateProperty->ContainerPtrToValuePtr<void>(widget);
        auto* delegateValue = delegateProperty->GetMulticastDelegate(propertyValue);
        if (!delegateValue)
            throw std::runtime_error("Blueprint $RuntimeWidget delegate value was unavailable");

        for (int32_t index = 0; index < delegateValue->Num(); ++index)
        {
            const auto& existing = delegateValue->InvocationList[index];
            if (existing.GetUObject() == targetObject
                && existing.GetFunctionName() == functionFName)
                return;
        }

        FScriptDelegate scriptDelegate;
        scriptDelegate.BindUFunction(targetObject, functionFName);
        delegateProperty->AddDelegate(scriptDelegate, widget, propertyValue);
    }

    std::string DragonWildsBlueprintModLoader::RuntimeUiRuleKey(
        const RuntimeUiRule& rule) const
    {
        return "ui:" + std::to_string(reinterpret_cast<uintptr_t>(&rule))
            + ":" + RC::to_string(rule.ModName)
            + ":" + rule.Name;
    }

    UObject* DragonWildsBlueprintModLoader::BuildRuntimeUiNode(
        UObject* owner,
        UObject* widgetTree,
        const nlohmann::json& node,
        const RuntimeUiRule& rule,
        size_t depth,
        size_t& budget,
        std::unordered_set<std::string>& names)
    {
        if (!node.is_object())
            throw std::runtime_error("Blueprint $RuntimeUI nodes must be objects");
        if (depth > 8)
            throw std::runtime_error("Blueprint $RuntimeUI tree exceeds the depth safety limit");
        if (++budget > 64)
            throw std::runtime_error("Blueprint $RuntimeUI tree exceeds the 64-node safety limit");

        const auto type = node.value("Type", std::string{});
        const auto classPath = RuntimeUiPrimitivePath(type);
        if (!classPath)
            throw std::runtime_error("Blueprint $RuntimeUI Type must be CanvasPanel, Border, TextBlock, Image, or Button");

        auto name = node.value("Name", std::string{});
        if (name.empty())
            name = "RuneSchemaNode_" + std::to_string(budget);
        if (!RuntimeUiNameValid(name))
            throw std::runtime_error("Blueprint $RuntimeUI node names must use only letters, numbers, and underscores");
        if (!names.emplace(name).second)
            throw std::runtime_error("Blueprint $RuntimeUI node names must be unique within the tree");

        auto* widgetClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
            nullptr, nullptr, classPath, false);
        if (!widgetClass)
            throw std::runtime_error("Blueprint $RuntimeUI primitive class was unavailable");

        FStaticConstructObjectParameters params(widgetClass, widgetTree);
        params.Name = FName(to_generic_string(name), FNAME_Add);
        params.SetFlags = static_cast<EObjectFlags>(RF_Transactional);
        auto* widget = UObjectGlobals::StaticConstructObject<UObject*>(params);
        if (!widget)
            throw std::runtime_error("Blueprint $RuntimeUI failed to construct a widget node");

        m_runtimeWidgetObservedTargets[widget] = {
            PS::WeakObject(widget),
            PS::WeakObject(owner)
        };

        auto properties = node;
        properties.erase("Type");
        properties.erase("Name");
        properties.erase("Children");
        properties.erase("Slot");
        properties.erase("$Bind");
        properties.erase("$Call");
        properties.erase("$When");
        properties.erase("$Once");
        properties.erase("$Activate");
        properties.erase("$Find");
        if (!properties.empty())
            ApplyData(properties, widget, false);

        if (const auto children = node.find("Children"); children != node.end())
        {
            if (!children->is_array())
                throw std::runtime_error("Blueprint $RuntimeUI Children must be an array");
            if (children->size() > 32)
                throw std::runtime_error("Blueprint $RuntimeUI node exceeds the 32-child safety limit");

            std::string loweredType = type;
            std::transform(loweredType.begin(), loweredType.end(), loweredType.begin(),
                [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
            if ((loweredType == "textblock" || loweredType == "text" || loweredType == "image")
                && !children->empty())
                throw std::runtime_error("Blueprint $RuntimeUI leaf widgets cannot contain Children");
            if ((loweredType == "border" || loweredType == "button")
                && children->size() > 1)
                throw std::runtime_error("Blueprint $RuntimeUI single-content widgets accept at most one child");

            for (const auto& childData : *children)
            {
                auto* child = BuildRuntimeUiNode(
                    owner, widgetTree, childData, rule, depth + 1, budget, names);

                const auto addChildName = RC::StringType(TEXT("AddChild"));
                auto* addChildFunction = widget->GetFunctionByNameInChain(
                    addChildName.c_str());
                if (!addChildFunction)
                    throw std::runtime_error("Blueprint $RuntimeUI parent does not support child widgets");

                ActorHelper::FunctionCall addChild(widget, addChildFunction);
                addChild.Arg(TEXT("Content"), child).Invoke();
                auto* slot = addChild.Result<UObject*>();

                if (const auto slotData = childData.find("Slot");
                    slotData != childData.end())
                {
                    if (!slotData->is_object())
                        throw std::runtime_error("Blueprint $RuntimeUI Slot must be an object");
                    if (!slot)
                        throw std::runtime_error("Blueprint $RuntimeUI child slot was unavailable");
                    ApplyData(*slotData, slot, false);
                }
            }
        }

        RuntimeWidgetRule actionRule{
            rule.OwnerClass,
            to_generic_string(name),
            node,
            rule.ModName
        };
        ApplyRuntimeWidgetBinding(owner, widget, actionRule);
        ApplyRuntimeWidgetCalls(owner, widget, actionRule);
        return widget;
    }

    void DragonWildsBlueprintModLoader::ApplyRuntimeUiRule(
        UObject* owner,
        const RuntimeUiRule& rule,
        UFunction* function)
    {
        if (m_runtimeUiTearingDown
            || !RuntimeUiRuleMatchesEvent(rule, function))
            return;

        const auto key = RuntimeUiRuleKey(rule);
        if (const auto existing = m_runtimeUiInstances.find(key);
            existing != m_runtimeUiInstances.end())
        {
            auto* existingOwner = existing->second.Owner.Get();
            auto* existingWidget = existing->second.Widget.Get();
            if (existingOwner && existingWidget)
                return;

            if (existingWidget)
            {
                try
                {
                    const auto removeName = RC::StringType(TEXT("RemoveFromParent"));
                    auto* remove = existingWidget->GetFunctionByNameInChain(removeName.c_str());
                    if (remove && remove->GetParmsSize() == 0)
                        ActorHelper::FunctionCall(existingWidget, remove).Invoke();
                }
                catch (...) {}
            }
            m_runtimeUiInstances.erase(existing);
        }

        if (!m_runtimeUiActiveRules.emplace(key).second)
            return;

        try
        {
            if (!owner)
            {
                m_runtimeUiActiveRules.erase(key);
                return;
            }

            auto* gameInstance = SpawnRuntime::CallWorldContextGetter(
                TEXT("/Script/Engine.GameplayStatics:GetGameInstance"),
                TEXT("/Script/Engine.Default__GameplayStatics"),
                owner);
            if (!RuntimeObjectUsable(gameInstance))
            {
                m_runtimeUiActiveRules.erase(key);
                return;
            }

            const auto zOrder = rule.Data.value("ZOrder", 95);
            if (!rule.Data.at("Root").is_object()
                || zOrder < -1000 || zOrder > 10000)
                throw std::runtime_error("Blueprint $RuntimeUI ZOrder is outside the supported range");

            auto* userWidgetClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                nullptr, nullptr, TEXT("/Script/UMG.UserWidget"), false);
            auto* widgetTreeClass = UECustom::UObjectGlobals::StaticFindObject<UClass*>(
                nullptr, nullptr, TEXT("/Script/UMG.WidgetTree"), false);
            if (!userWidgetClass || !widgetTreeClass)
                throw std::runtime_error("Blueprint $RuntimeUI required UMG classes were unavailable");

            const auto generation = ++m_runtimeUiGeneration;
            const auto runtimeName = "RuneSchemaUI_" + rule.Name + "_"
                + std::to_string(generation);
            FStaticConstructObjectParameters widgetParams(userWidgetClass, gameInstance);
            widgetParams.Name = FName(to_generic_string(runtimeName), FNAME_Add);
            widgetParams.SetFlags = static_cast<EObjectFlags>(RF_Transactional);
            auto* userWidget = UObjectGlobals::StaticConstructObject<UObject*>(widgetParams);
            if (!userWidget)
                throw std::runtime_error("Blueprint $RuntimeUI failed to construct its UserWidget");

            FStaticConstructObjectParameters treeParams(widgetTreeClass, userWidget);
            treeParams.Name = FName(to_generic_string(runtimeName + "_Tree"), FNAME_Add);
            treeParams.SetFlags = static_cast<EObjectFlags>(RF_Transactional);
            auto* widgetTree = UObjectGlobals::StaticConstructObject<UObject*>(treeParams);
            if (!widgetTree)
                throw std::runtime_error("Blueprint $RuntimeUI failed to construct its WidgetTree");

            ActorHelper::SetObjectRef(userWidget, TEXT("WidgetTree"), widgetTree);

            if (const auto properties = rule.Data.find("Properties");
                properties != rule.Data.end())
            {
                if (!properties->is_object())
                    throw std::runtime_error("Blueprint $RuntimeUI Properties must be an object");
                ApplyData(*properties, userWidget, false);
            }

            size_t budget = 0;
            std::unordered_set<std::string> names;
            auto* root = BuildRuntimeUiNode(
                owner, widgetTree, rule.Data.at("Root"), rule, 0, budget, names);
            ActorHelper::SetObjectRef(widgetTree, TEXT("RootWidget"), root);

            m_runtimeWidgetObservedTargets[userWidget] = {
                PS::WeakObject(userWidget),
                PS::WeakObject(owner)
            };

            const auto addToViewportName = RC::StringType(TEXT("AddToViewport"));
            auto* addToViewport = userWidget->GetFunctionByNameInChain(
                addToViewportName.c_str());
            if (!addToViewport)
                throw std::runtime_error("Blueprint $RuntimeUI AddToViewport was unavailable");
            ActorHelper::FunctionCall(userWidget, addToViewport)
                .Arg(TEXT("ZOrder"), static_cast<int32_t>(zOrder)).Invoke();

            m_runtimeUiInstances.insert_or_assign(key, RuntimeUiInstance{
                PS::WeakObject(owner),
                PS::WeakObject(userWidget)
            });
        }
        catch (...)
        {
            m_runtimeUiActiveRules.erase(key);
            throw;
        }

        m_runtimeUiActiveRules.erase(key);
    }

    void DragonWildsBlueprintModLoader::ApplyRuntimeWidgetRule(
        UObject* owner,
        const RuntimeWidgetRule& rule)
    {
        const auto ruleKey = RuntimeWidgetRuleKey(owner, rule);

        bool runOnce = false;
        if (const auto once = rule.Data.find("$Once"); once != rule.Data.end())
        {
            if (!once->is_boolean())
                throw std::runtime_error("Blueprint $RuntimeWidget $Once must be true or false");
            runOnce = once->get<bool>();
            if (runOnce && m_runtimeWidgetCompletedRules.contains(ruleKey))
                return;
        }

        // $Call and $Activate themselves dispatch ProcessEvent. Never let the
        // post-observer recursively execute the same rule while it is active.
        if (!m_runtimeWidgetActiveRules.emplace(ruleKey).second)
            return;

        try
        {
            auto* target = ResolveRuntimeWidgetTarget(owner, rule);
            if (!target)
            {
                m_runtimeWidgetActiveRules.erase(ruleKey);
                return;
            }

            ApplyRuntimeWidgetBinding(owner, target, rule);

            auto properties = rule.Data;
            properties.erase("$Bind");
            properties.erase("$Call");
            properties.erase("$When");
            properties.erase("$Once");
            properties.erase("$Activate");
            properties.erase("$Find");
            properties.erase("$TextStyle");
            if (!properties.empty())
                ApplyData(properties, target, false);

            ApplyRuntimeWidgetTextStyle(target, rule);
            ApplyRuntimeWidgetActivation(target, rule);
            ApplyRuntimeWidgetCalls(owner, target, rule);

            if (runOnce)
                m_runtimeWidgetCompletedRules.emplace(ruleKey);
        }
        catch (...)
        {
            m_runtimeWidgetActiveRules.erase(ruleKey);
            throw;
        }

        m_runtimeWidgetActiveRules.erase(ruleKey);
    }

    void DragonWildsBlueprintModLoader::ObserveRuntimeWidgetEvent(
        UObject* source,
        UFunction* function)
    {
        if (!source || (m_runtimeWidgetRules.empty() && m_runtimeUiRules.empty())) return;

        const auto eventName = function ? function->GetFName() : NAME_None;
        // RuntimeUI is viewport-owned, but its logical lifetime is the live
        // owner screen. Character-select deactivation does not tear down the
        // UWorld, so remove transient UI when that owner closes instead of
        // letting it leak into later menus/gameplay.
        if (function && !m_runtimeUiRules.empty())
        {
            static const FName destruct(TEXT("Destruct"),FNAME_Add),nativeDestruct(TEXT("NativeDestruct"),FNAME_Add),deactivated(TEXT("OnDeactivated"),FNAME_Add),bpDeactivated(TEXT("BP_OnDeactivated"),FNAME_Add);
            const bool ownerClosing =
                eventName == destruct || eventName == nativeDestruct
                || eventName == deactivated || eventName == bpDeactivated;
            if (ownerClosing)
            {
                bool removedOwnerUi = false;
                for (const auto& uiRule : m_runtimeUiRules)
                {
                    auto* owner = FindRuntimeWidgetOwner(source, uiRule.OwnerClass);
                    if (owner == source)
                    {
                        RemoveRuntimeUiInstancesForOwner(owner);
                        removedOwnerUi = true;
                    }
                }
                if (removedOwnerUi)
                    return;
            }
        }

        if (!m_runtimeWidgetAnyEvent && (!function || !m_runtimeWidgetEvents.contains(eventName)))
            return;

        // Fixed buffer: this runs for every matching ProcessEvent, so no allocation.
        RuntimeWidgetOwnerList ownersToRefresh;

        if (const auto observed = m_runtimeWidgetObservedTargets.find(source);
            observed != m_runtimeWidgetObservedTargets.end())
        {
            auto* trackedTarget = observed->second.Target.Get();
            auto* trackedOwner = observed->second.Owner.Get();
            if (trackedTarget == source && trackedOwner)
                ownersToRefresh.Add(trackedOwner);
            else
                m_runtimeWidgetObservedTargets.erase(observed);
        }

        // A native widget can be collapsed before it emits any useful
        // ProcessEvent traffic of its own. Once an event originates
        // anywhere inside the matching live owner hierarchy, refresh the
        // owner's runtime rules and let exact path/$Find resolution decide
        // whether the target exists. Re-entry is still guarded per rule.
        CollectRuntimeWidgetOwners(source, ownersToRefresh);

        for (size_t ownerIndex = 0; ownerIndex < ownersToRefresh.Count; ++ownerIndex)
        {
            auto* owner = ownersToRefresh.Items[ownerIndex];
            auto* type = owner ? owner->GetClassPrivate() : nullptr;
            if (!type) continue;
            const auto ownerName = type->GetNamePrivate();
            const auto ownerPath = m_runtimeWidgetPathOwners.empty()?NAME_None:RuntimeWidgetOwnerClassPath(type);

            for (const auto& rule : m_runtimeWidgetRules)
            {
                if (rule.OwnerClass != ownerName && rule.OwnerClass != ownerPath)
                    continue;
                try {
                    if (!RuntimeWidgetRuleMatchesEvent(rule.Data, function))
                        continue;
                    ApplyRuntimeWidgetRule(owner, rule);
                } catch (const std::exception& error) {
                    const auto failureKey = RC::to_string(rule.ModName)
                        + ":" + RC::to_string(rule.WidgetPath)
                        + ":" + error.what();
                    if (m_reportedRuntimeWidgetFailures.emplace(failureKey).second)
                    {
                        PS::LogStructuredFallback<LogLevel::Warning>(
                            PS::StructuredDiagnosticB3C::Report("RS-BP-007","Warning","Partial","BlueprintLoader",
                            "Runtime widget rule failed",error.what(),RC::to_string(rule.ModName),{},RC::to_string(rule.WidgetPath),"Application"),
                            STR("Blueprint $RuntimeWidget '{}' from '{}' failed: {}. Further identical failures are suppressed.\n"),
                            rule.WidgetPath,
                            rule.ModName,
                            PS::ToWideSafe(error.what()));
                    }
                }
            }

            for (const auto& rule : m_runtimeUiRules)
            {
                if (rule.OwnerClass != ownerName && rule.OwnerClass != ownerPath)
                    continue;
                try
                {
                    ApplyRuntimeUiRule(owner, rule, function);
                }
                catch (const std::exception& error)
                {
                    const auto failureKey = RC::to_string(rule.ModName)
                        + ":" + rule.Name + ":" + error.what();
                    if (m_reportedRuntimeUiFailures.emplace(failureKey).second)
                    {
                        PS::LogStructuredFallback<LogLevel::Warning>(
                            PS::StructuredDiagnosticB3C::Report("RS-BP-008","Warning","Partial","BlueprintLoader",
                            "Runtime UI rule failed",error.what(),RC::to_string(rule.ModName),{},rule.Name,"Application"),
                            STR("Blueprint $RuntimeUI '{}' from '{}' failed: {}. Further identical failures are suppressed.\n"),
                            PS::ToWideSafe(rule.Name.c_str()),
                            rule.ModName,
                            PS::ToWideSafe(error.what()));
                    }
                }
            }
        }
    }

    void DragonWildsBlueprintModLoader::LoadUnsafe(const nlohmann::json& data,
        const RC::StringType& modName, const std::string& source)
    {
        if (data.is_array()) { for (const auto& entry : data) LoadUnsafe(entry,modName,source); return; }
        if (data.contains("$Patch") || data.contains("$Target")) return;
        ScopedAsyncPrefetcher bpPrefetcher;
        if (bpPrefetcher.Ready()) {
            for (const auto& [assetName, assetData] : data.items()) {
                if (assetData.is_object() && (assetData.contains("$Patch") || assetData.contains("$Target"))) continue;
                if (PS::BlueprintPathRules::IsMountedBlueprintPath(assetName)) {
                    const auto normalizedPath = PS::BlueprintPathRules::NormalizeBlueprintClassPath(assetName);
                    if (!normalizedPath.empty()) bpPrefetcher.Queue(RC::to_generic_string(normalizedPath));
                }
            }
        }
        constexpr size_t detailLimit = 8;
        size_t applied = 0;
        for (auto& [assetName, assetData] : data.items())
        {
            if (assetData.is_object() && (assetData.contains("$Patch") || assetData.contains("$Target"))) continue;
            if (PS::BlueprintPathRules::IsMountedBlueprintPath(assetName))
            {
                BlueprintApplicationOutcome outcome;
                outcome.ModId=RC::to_string(modName);
                outcome.File=source;
                outcome.Target=assetName;
                outcome.OperationId=PS::StructuredDiagnosticB2::NewOperationId("blueprint");
                // One bad asset is reported and skipped; the rest of the file still applies.
                try {
                const auto normalizedPath = PS::BlueprintPathRules::NormalizeBlueprintClassPath(assetName);
                if (normalizedPath.empty())
                {
                    throw std::runtime_error(std::format("Blueprint path '{}' could not be normalized to a generated class", assetName));
                }
                const auto assetNameWide = RC::to_generic_string(normalizedPath);

                auto* asset = UECustom::UObjectGlobals::StaticFindObject<UObject*>(
                    nullptr, nullptr, assetNameWide.c_str(), false);
                if (!asset) {
                    auto softObjectPtr = UECustom::TSoftObjectPtr<UObject>(UECustom::FSoftObjectPath(assetNameWide));
                    asset = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(softObjectPtr);
                }
                if (!asset)
                {
                    throw std::runtime_error(RC::fmt("Failed to apply blueprint changes, asset '%S' was invalid", assetNameWide.c_str()));
                }

                UClass* targetClass = asset->IsA(UClass::StaticClass())
                    ? static_cast<UClass*>(asset)
                    : asset->GetClassPrivate();
                if (!targetClass)
                {
                    throw std::runtime_error(RC::fmt("Failed to resolve UClass for blueprint target '%S'", assetNameWide.c_str()));
                }

                targetClass->SetRootSet();

                auto& defaultObject = targetClass->GetClassDefaultObject();
                try { ApplyData(assetData, defaultObject.Get(), true, &outcome); }
                catch (...) { ReportMissingProperties(outcome); throw; }
                ReportMissingProperties(outcome);
                ApplyDeferredPatches(defaultObject.Get());

                if (applied < detailLimit)
                    PS::Log<RC::LogLevel::Verbose>(TEXT("Applied Blueprint changes to {}.\n"),
                        targetClass->GetNamePrivate().ToString());
                ++applied;
                } catch (const std::exception& e) {
                    const PS::StructuredDiagnosticB2::Provenance origin{outcome.ModId,outcome.File,
                        outcome.Target,outcome.OperationId};
                    (void)PS::LogStructuredFallback<RC::LogLevel::Error>(
                        PS::StructuredDiagnosticB2::Report("RS-BP-009","Error",
                        PS::StructuredDiagnosticOutcomeEvidence::InterruptedAfter(outcome.Completed>0),"BlueprintLoader",
                        "Blueprint modification failed",e.what(),origin,
                        outcome.CurrentProperty.empty()?"Validation":"Application",outcome.CurrentProperty),
                        TEXT("[MOD:{}][FILE:{}] Failed modifying blueprint '{}', {}; other assets in this file continue.\n"),
                        modName, RC::to_generic_string(source), RC::to_generic_string(assetName), PS::ToWideSafe(e.what()));
                }
            }
        }
        if (applied > detailLimit)
            PS::Log<LogLevel::Verbose>(STR("Blueprints: {} additional successful change detail(s) omitted.\n"),
                applied - detailLimit);
        if (applied)
            PS::LoaderSummary("blueprints", applied, 0, applied, 0, 0);
    }

    void DragonWildsBlueprintModLoader::ModifyObject(RC::Unreal::UObject* object)
    {
        if (!object) return;

        auto objectClass = object->GetClassPrivate();
        if (!objectClass)
        {
            return;
        }

        auto& objectName = objectClass->GetNamePrivate();

        for (const auto key : {objectName, FName(objectClass->GetPathName(), FNAME_Find)})
        {
          const auto found = m_modsMap.find(key);
          if (found == m_modsMap.end()) continue;
          for (auto& mod : found->second) {
            BlueprintApplicationOutcome progress;
            try
            {
                ApplyMod(mod, object, &progress);
            }
            catch (const std::exception& e)
            {
                const PS::StructuredDiagnosticB2::Provenance origin{progress.ModId,progress.File,
                    progress.Target,progress.OperationId};
                (void)PS::LogStructuredFallback<RC::LogLevel::Error>(
                    PS::StructuredDiagnosticB2::Report("RS-BP-009","Error",
                    PS::StructuredDiagnosticOutcomeEvidence::InterruptedAfter(progress.Completed>0),"BlueprintLoader",
                    "Blueprint modification failed",e.what(),origin,
                    progress.CurrentProperty.empty()?"Validation":"Application",progress.CurrentProperty),
                    TEXT("Failed modifying blueprint '{}', {}\n"), objectName.ToString(), PS::ToWideSafe(e.what()));
            }
          }
        }
        ApplyDeferredPatches(object);
    }

    void DragonWildsBlueprintModLoader::ApplyMod(const DragonWildsBlueprintMod& mod, UObject* object,
        BlueprintApplicationOutcome* observed)
    {
        BlueprintApplicationOutcome local;
        auto& outcome=observed?*observed:local;
        outcome.ModId=RC::to_string(mod.GetModName());
        outcome.File=mod.GetSource();
        outcome.Target=RC::to_string(mod.GetBlueprintName().ToString());
        outcome.OperationId=mod.GetOperationId();
        try { ApplyData(mod.GetData(), object, false, &outcome); }
        catch (...) { ReportMissingProperties(outcome); throw; }
        ReportMissingProperties(outcome);
    }

    void DragonWildsBlueprintModLoader::ReportMissingProperties(const BlueprintApplicationOutcome& outcome)
    {
        if(outcome.MissingProperties.empty()) return;
        const PS::StructuredDiagnosticB2::Provenance context{outcome.ModId,outcome.File,
            outcome.Target,outcome.OperationId};
        for(const auto& property:outcome.MissingProperties) {
            if(!PS::StructuredDiagnosticB2::Report("RS-BP-001","Warning",
                outcome.Completed>0?"Partial":"Skipped","BlueprintLoader",
                "Blueprint property not found",
                "The requested property was not found on the target class; this property modification was skipped.",
                context,"Application",property))
                PS::Log<LogLevel::Warning>(STR("Blueprint '{}' property '{}' was not found.\n"),
                    RC::to_generic_string(outcome.Target),RC::to_generic_string(property));
        }
    }

    void DragonWildsBlueprintModLoader::ApplyData(const nlohmann::json& data, RC::Unreal::UObject* object,
        bool resolveWidgetTemplates, BlueprintApplicationOutcome* outcome, const std::string& prefix)
    {
        auto objectClass = object->GetClassPrivate();
        if (!objectClass)
        {
            throw std::runtime_error("Cannot apply data, object class was null.");
        }

        auto& objectName = objectClass->GetNamePrivate();

        UECustom::UBlueprintGeneratedClass* blueprintClass = nullptr;
        if (objectClass->IsA(UECustom::UBlueprintGeneratedClass::StaticClass()))
        {
            blueprintClass = static_cast<UECustom::UBlueprintGeneratedClass*>(objectClass);
        }

        if (const auto clearIt = data.find("$Clear"); clearIt != data.end())
        {
            if (outcome) outcome->CurrentProperty = prefix.empty() ? "$Clear" : prefix + ".$Clear";
            const int cleared = PropertyHelper::ClearJsonPropertiesInContainer(object, objectClass, *clearIt);
            if (outcome) outcome->Completed += cleared;
        }

        for (auto& [propertyName, propertyValue] : data.items())
        {
            if (propertyName == "$Append" || propertyName == "$AppendUnique"
                || propertyName == "$Remove" || propertyName == "$Clear"
                || propertyName == "$VisualEffect"
                || propertyName == "$RuntimeWidget" || propertyName == "$RuntimeUI")
            {
                continue;
            }

            auto propertyNameWide = RC::to_generic_string(propertyName);
            const auto fieldPath=prefix.empty()?propertyName:prefix+"."+propertyName;
            if(outcome)outcome->CurrentProperty=fieldPath;
            auto property = DragonWilds::PropertyHelper::GetPropertyByName(objectClass, propertyNameWide);

            if (!property)
            {
                if (resolveWidgetTemplates && propertyValue.is_object())
                {
                    if (auto widgetTemplate = FindWidgetTemplate(objectClass, propertyNameWide))
                    {
                        ApplyData(propertyValue, widgetTemplate, resolveWidgetTemplates,outcome,fieldPath);
                        continue;
                    }
                }

                if(outcome && outcome->MissingProperties.size()<64)
                    outcome->MissingProperties.push_back(fieldPath);
                else
                    PS::Log<RC::LogLevel::Warning>(TEXT("Property '{}' does not exist in {}\n"), propertyNameWide, objectName.ToString());
                continue;
            }

            if (auto objectProperty = CastField<FObjectProperty>(property))
            {
                if (propertyValue.is_null())
                {
                    PropertyHelper::CopyJsonValueToContainer(object, property, propertyValue);
                    if(outcome) ++outcome->Completed;
                    continue;
                }

                auto objectValue = *property->ContainerPtrToValuePtr<UObject*>(object);
                if (!objectValue)
                {
                    if (resolveWidgetTemplates && propertyValue.is_object())
                    {
                        if (auto widgetTemplate = FindWidgetTemplate(objectClass, propertyNameWide))
                        {
                            ApplyData(propertyValue, widgetTemplate, resolveWidgetTemplates,outcome,fieldPath);
                            continue;
                        }
                    }

                    if (blueprintClass)
                    {
                        HandleInheritableComponent(blueprintClass, propertyNameWide, propertyValue,outcome,fieldPath);
                    }
                    else
                    {
                        const PS::StructuredDiagnosticB2::Provenance origin{
                            outcome?outcome->ModId:std::string{},outcome?outcome->File:std::string{},
                            outcome?outcome->Target:RC::to_string(objectName.ToString()),
                            outcome?outcome->OperationId:std::string{}};
                        (void)PS::LogStructuredFallback<LogLevel::Warning>(
                            PS::StructuredDiagnosticB2::Report("RS-BP-010","Warning","Skipped","BlueprintLoader",
                            "Blueprint component template unavailable","A null component could not be resolved as a Blueprint template.",
                            origin,"Resolution",fieldPath),
                            TEXT("Property '{}' in {} was null and couldn't be resolved as a blueprint component template.\n"),
                            propertyNameWide, objectName.ToString());
                    }
                }
                else if (propertyValue.is_object()
                    && !propertyValue.contains("ObjectPath")
                    && !propertyValue.contains("ObjectName"))
                {
                    ApplyData(propertyValue, objectValue, resolveWidgetTemplates,outcome,fieldPath);
                }
                else
                {
                    auto* before = ClassIn(object, property);
                    PropertyHelper::CopyJsonValueToContainer(object, property, propertyValue);
                    CheckEffectReplacement(object, property, before, outcome ? outcome->ModId : std::string{}, outcome ? outcome->File : std::string{},
                        outcome ? outcome->Target : std::string{}, outcome ? outcome->OperationId : std::string{}, fieldPath);
                    if(outcome) ++outcome->Completed;
                }
            }
            else
            {
                PropertyHelper::CopyJsonValueToContainer(object, property, propertyValue);
                if(outcome) ++outcome->Completed;
            }
        }

        if (const auto removeIt = data.find("$Remove"); removeIt != data.end())
        {
            if (outcome) outcome->CurrentProperty = prefix.empty() ? "$Remove" : prefix + ".$Remove";
            const int removed = PropertyHelper::RemoveJsonValuesFromContainer(object, objectClass, *removeIt);
            if (outcome) outcome->Completed += removed;
        }

        auto append = data.find("$Append");
        if (append != data.end())
        {
            if(outcome)outcome->CurrentProperty=prefix.empty()?"$Append":prefix+".$Append";
            const int appended = PropertyHelper::AppendJsonValuesToContainer(object, objectClass, *append);
            if (outcome) outcome->Completed += appended;
        }

        if (const auto uniqueIt = data.find("$AppendUnique"); uniqueIt != data.end())
        {
            if (outcome) outcome->CurrentProperty = prefix.empty() ? "$AppendUnique" : prefix + ".$AppendUnique";
            const int appended = PropertyHelper::AppendUniqueJsonValuesToContainer(object, objectClass, *uniqueIt);
            if (outcome) outcome->Completed += appended;
        }
    }

    RC::Unreal::UObject* DragonWildsBlueprintModLoader::FindWidgetTemplate(RC::Unreal::UClass* objectClass, const RC::StringType& widgetName)
    {
        for (auto currentClass = objectClass; currentClass; currentClass = static_cast<UClass*>(currentClass->GetSuperStruct()))
        {
            auto treeProperty = CastField<FObjectProperty>(PropertyHelper::GetPropertyByName(currentClass->GetClassPrivate(), TEXT("WidgetTree")));
            if (!treeProperty)
            {
                return nullptr;
            }

            auto widgetTree = *treeProperty->ContainerPtrToValuePtr<UObject*>(currentClass);
            if (!widgetTree)
            {
                continue;
            }

            auto widgetPath = std::format(STR("{}.{}"), widgetTree->GetPathName(), widgetName);
            if (auto widget = UECustom::UObjectGlobals::StaticFindObject(nullptr, nullptr, widgetPath.c_str(), false))
            {
                return widget;
            }
        }

        return nullptr;
    }

    void DragonWildsBlueprintModLoader::HandleInheritableComponent(UECustom::UBlueprintGeneratedClass* bpClass, const RC::StringType& componentName,
        const nlohmann::json& componentData,BlueprintApplicationOutcome* outcome,const std::string& fieldPath)
    {
        auto& bpClassName = bpClass->GetNamePrivate();

        if (!componentData.is_object())
        {
            const PS::StructuredDiagnosticB2::Provenance origin{
                outcome?outcome->ModId:std::string{},outcome?outcome->File:std::string{},
                outcome?outcome->Target:RC::to_string(bpClassName.ToString()),
                outcome?outcome->OperationId:std::string{}};
            (void)PS::LogStructuredFallback<LogLevel::Warning>(
                PS::StructuredDiagnosticB2::Report("RS-BP-011","Warning","Skipped","BlueprintLoader",
                "Blueprint component definition invalid","The authored component value must be an object.",
                origin,"Validation",fieldPath),
                TEXT("{} failed to apply, provided JSON value wasn't an object\n"), bpClassName.ToString());
            return;
        }

        auto componentFullName = std::format(TEXT("{}_GEN_VARIABLE"), componentName);
        const FName componentFullFName(componentFullName,FNAME_Add);
        UObject* inheritableComponent = nullptr;

        auto inheritableComponentHandler = bpClass->GetInheritableComponentHandler();
        if (inheritableComponentHandler)
        {
            auto records = inheritableComponentHandler->GetRecords();
            for (auto& record : records)
            {
                if (record.ComponentTemplate.Get() == nullptr) continue;

                if (record.ComponentTemplate.Get()->GetFName() == componentFullFName)
                {
                    inheritableComponent = record.ComponentTemplate.Get();
                    break;
                }
            }
        }

        if (inheritableComponent)
        {
            ModifyComponent(inheritableComponent, componentData,outcome,fieldPath);
            return;
        }

        HandleNodeComponent(bpClass, componentFullName, componentData,outcome,fieldPath);
    }

    void DragonWildsBlueprintModLoader::HandleNodeComponent(UECustom::UBlueprintGeneratedClass* bpClass, const RC::StringType& componentName,
        const nlohmann::json& componentData,BlueprintApplicationOutcome* outcome,const std::string& fieldPath)
    {
        auto simpleConstructionScript = bpClass->GetSimpleConstructionScript();
        if (!simpleConstructionScript)
        {
            PS::Log<LogLevel::Warning>(TEXT("{}Component '{}' was not applied: {} has no inherited template and no construction script.\n"),
                outcome?RC::to_generic_string("[MOD:"+outcome->ModId+"][FILE:"+outcome->File+"] "):RC::StringType{},
                componentName, bpClass->GetNamePrivate().ToString());
            return;
        }

        UObject* nodeComponent = nullptr;
        const FName componentFName(componentName,FNAME_Add);

        auto& nodes = simpleConstructionScript->GetAllNodes();
        for (auto& nodeElement : nodes)
        {
            auto nodeComponentTemplate = nodeElement->GetComponentTemplate();
            if (!nodeComponentTemplate)
            {
                continue;
            }

            if (nodeComponentTemplate->GetFName() == componentFName)
            {
                nodeComponent = nodeComponentTemplate;
                break;
            }
        }

        if (!nodeComponent)
        {
            PS::Log<LogLevel::Warning>(TEXT("{}Component '{}' was not applied: no inherited or construction-script template with that name exists in {}.\n"),
                outcome?RC::to_generic_string("[MOD:"+outcome->ModId+"][FILE:"+outcome->File+"] "):RC::StringType{},
                componentName, bpClass->GetNamePrivate().ToString());
            return;
        }

        ModifyComponent(nodeComponent, componentData,outcome,fieldPath);
    }

    void DragonWildsBlueprintModLoader::ModifyComponent(RC::Unreal::UObject* component, const nlohmann::json& componentData,
        BlueprintApplicationOutcome* outcome,const std::string& fieldPath)
    {
        auto* compClass = component->GetClassPrivate();
        if (!compClass) return;

        if (const auto clearIt = componentData.find("$Clear"); clearIt != componentData.end())
        {
            if (outcome) outcome->CurrentProperty = fieldPath.empty() ? "$Clear" : fieldPath + ".$Clear";
            const int cleared = PropertyHelper::ClearJsonPropertiesInContainer(component, compClass, *clearIt);
            if (outcome) outcome->Completed += cleared;
        }

        for (auto& [innerKey, innerValue] : componentData.items())
        {
            if (innerKey == "$Append" || innerKey == "$AppendUnique"
                || innerKey == "$Remove" || innerKey == "$Clear")
            {
                continue;
            }
            if(outcome)outcome->CurrentProperty=fieldPath.empty()?innerKey:fieldPath+"."+innerKey;
            auto componentPropertyName = RC::to_generic_string(innerKey);
            auto componentProperty = PropertyHelper::GetPropertyByName(compClass, componentPropertyName.c_str());
            if (!componentProperty)
            {
                // Same RS-BP-001 path ApplyData uses: collected on the outcome, reported by ReportMissingProperties.
                if(outcome && outcome->MissingProperties.size()<64)
                    outcome->MissingProperties.push_back(fieldPath.empty()?innerKey:fieldPath+"."+innerKey);
                else
                    PS::Log<LogLevel::Warning>(TEXT("Property {} doesn't exist in {}\n"), componentPropertyName, component->GetName());
                continue;
            }

            auto* before = ClassIn(component, componentProperty);
            PropertyHelper::CopyJsonValueToContainer(component, componentProperty, innerValue);
            CheckEffectReplacement(component, componentProperty, before, outcome ? outcome->ModId : std::string{}, outcome ? outcome->File : std::string{},
                outcome ? outcome->Target : std::string{}, outcome ? outcome->OperationId : std::string{}, fieldPath.empty() ? innerKey : fieldPath + "." + innerKey);
            if(outcome)++outcome->Completed;
        }

        if (const auto removeIt = componentData.find("$Remove"); removeIt != componentData.end())
        {
            if (outcome) outcome->CurrentProperty = fieldPath.empty() ? "$Remove" : fieldPath + ".$Remove";
            const int removed = PropertyHelper::RemoveJsonValuesFromContainer(component, compClass, *removeIt);
            if (outcome) outcome->Completed += removed;
        }

        if (const auto appendIt = componentData.find("$Append"); appendIt != componentData.end())
        {
            if (outcome) outcome->CurrentProperty = fieldPath.empty() ? "$Append" : fieldPath + ".$Append";
            const int appended = PropertyHelper::AppendJsonValuesToContainer(component, compClass, *appendIt);
            if (outcome) outcome->Completed += appended;
        }

        if (const auto uniqueIt = componentData.find("$AppendUnique"); uniqueIt != componentData.end())
        {
            if (outcome) outcome->CurrentProperty = fieldPath.empty() ? "$AppendUnique" : fieldPath + ".$AppendUnique";
            const int appended = PropertyHelper::AppendUniqueJsonValuesToContainer(component, compClass, *uniqueIt);
            if (outcome) outcome->Completed += appended;
        }
    }

    void DragonWildsBlueprintModLoader::PostLoad(RC::Unreal::UClass* self)
    {
        PostLoadHook.call(self);

        if (!HooksReady.load(std::memory_order_acquire) || !PostLoadCallback)
        {
            return;
        }

        PostLoadCallback(self);
    }

    void DragonWildsBlueprintModLoader::PostInitComponents(RC::Unreal::AActor* self)
    {
        PostInitComponentsHook.call(self);

        if (!HooksReady.load(std::memory_order_acquire) || !PostInitComponentsCallback)
        {
            return;
        }

        PostInitComponentsCallback(self);
    }
}
