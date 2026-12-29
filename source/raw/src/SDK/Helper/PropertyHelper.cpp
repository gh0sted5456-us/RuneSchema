#include <algorithm>
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <Unreal/CoreUObject/UObject/FStrProperty.hpp>
#include <Unreal/Property/FEnumProperty.hpp>
#include <Unreal/Property/FTextProperty.hpp>
#include <Unreal/FText.hpp>
#include "Helpers/Casting.hpp"
#include "SDK/Classes/TSoftObjectPtr.h"
#include "SDK/Classes/TSoftClassPtr.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "SDK/Classes/KismetSystemLibrary.h"
#include "SDK/Structs/Custom/FManagedValue.h"
#include "SDK/Structs/Custom/FScriptMapHelper.h"
#include "SDK/Structs/Custom/FScriptArrayHelper.h"
#include "SDK/Helper/PropertyHelper.h"
#include "Loader/VendorCategoryText.h"
#include "Runtime/GameplayTagAutoEnroll.h"
#include "SDK/Helper/ArrayFieldPatch.h"
#include "SDK/DragonWildsSignatures.h"
#include "Utility/Logging.h"
#include "Loader/DefinitionRegistry.h"
#include "Loader/VirtualDefinitionId.h"
#include "SDK/WeakObjectHandle.h"
#include "Core/JsonValueChecks.h"
#include "Core/EquipmentCurveCompatibility.h"
#include <cstdint>
#include <memory>
#include <set>
#include <unordered_map>

using namespace RC;
using namespace RC::Unreal;

namespace {
    RC::StringType GetReferencePath(const nlohmann::json& value, bool classReference)
    {
        RC::StringType objectPath;
        RC::StringType objectName;

        if (value.is_string())
        {
            objectPath = RC::to_generic_string(value.get<std::string>());
        }
        else if (value.is_object())
        {
            if (value.contains("ObjectPath") && value.at("ObjectPath").is_string())
            {
                objectPath = RC::to_generic_string(value.at("ObjectPath").get<std::string>());
            }
            else if (value.contains("AssetPathName") && value.at("AssetPathName").is_string())
            {
                objectPath = RC::to_generic_string(value.at("AssetPathName").get<std::string>());
            }

            if (value.contains("ObjectName") && value.at("ObjectName").is_string())
            {
                auto exportText = RC::to_generic_string(value.at("ObjectName").get<std::string>());
                auto firstQuote = exportText.find(TEXT('\''));
                auto lastQuote = exportText.find_last_of(TEXT('\''));
                objectName = firstQuote != RC::StringType::npos && lastQuote > firstQuote
                    ? exportText.substr(firstQuote + 1, lastQuote - firstQuote - 1)
                    : exportText;
            }

            if (value.contains("SubPathString") && value.at("SubPathString").is_string())
            {
                auto subPath = RC::to_generic_string(value.at("SubPathString").get<std::string>());
                if (!objectPath.empty() && !subPath.empty() && objectPath.find(TEXT(':')) == RC::StringType::npos)
                {
                    objectPath += TEXT(":") + subPath;
                }
            }
        }

        if (!objectPath.empty() && !objectName.empty())
        {
            auto slash = objectPath.find_last_of(TEXT('/'));
            auto dot = objectPath.find_last_of(TEXT('.'));
            if (dot == RC::StringType::npos || (slash != RC::StringType::npos && dot < slash))
            {
                objectPath += TEXT(".") + objectName;
            }
            else
            {
                auto suffix = objectPath.substr(dot + 1);
                auto numericSuffix = !suffix.empty()
                    && std::all_of(suffix.begin(), suffix.end(), [](auto character) {
                        return character >= TEXT('0') && character <= TEXT('9');
                    });
                if (numericSuffix)
                {
                    objectPath = objectPath.substr(0, dot + 1) + objectName;
                }
            }
        }

        if (classReference && !objectPath.empty() && !objectPath.ends_with(TEXT("_C"))
            && !objectPath.starts_with(TEXT("/Script/")))
        {
            auto slash = objectPath.find_last_of(TEXT('/'));
            auto dot = objectPath.find_last_of(TEXT('.'));
            if (dot == RC::StringType::npos || (slash != RC::StringType::npos && dot < slash))
            {
                auto assetName = objectPath.substr(slash + 1);
                objectPath += TEXT(".") + assetName + TEXT("_C");
            }
            else
            {
                objectPath += TEXT("_C");
            }
        }

        return objectPath;
    }
}

namespace DragonWilds {
    nlohmann::json PropertyHelper::BuildAppendValue(FProperty* Property, const nlohmann::json& Items)
    {
        if (auto StructProperty = CastProperty<FStructProperty>(Property))
        {
            auto StructType = StructProperty->GetStruct();
            if (StructType && GetPropertyByName(StructType.Get(), TEXT("GameplayTags")))
            {
                auto Tags = nlohmann::json::array();
                for (auto& Item : Items)
                {
                    Tags.push_back(Item.is_string() ? nlohmann::json{ { "TagName", Item } } : Item);
                }

                return { { "GameplayTags", { { "Items", std::move(Tags) } } } };
            }
        }

        return { { "Items", Items } };
    }

    int PropertyHelper::AppendJsonValuesToContainer(void* Container, UClass* Class, const nlohmann::json& AppendData)
    {
        if (!AppendData.is_object())
        {
            throw std::runtime_error("$Append must be an object");
        }

        int Written = 0;
        for (auto& [PropertyName, Items] : AppendData.items())
        {
            auto PropertyNameWide = RC::to_generic_string(PropertyName);
            if (!Items.is_array())
            {
                throw std::runtime_error(std::format("$Append value for '{}' must be an array", PropertyName));
            }

            auto Property = GetPropertyByName(Class, PropertyNameWide);
            if (!Property)
            {
                throw std::runtime_error(std::format("Append target '{}' was not found", PropertyName));
            }

            CopyJsonValueToContainer(Container, Property, BuildAppendValue(Property, Items));
            Written++;
        }

        return Written;
    }

    namespace {
        FArrayProperty* ResolveInnerGameplayTagArray(FProperty* Property, void*& ContainerInOut)
        {
            auto* StructProp = PropertyHelper::CastProperty<FStructProperty>(Property);
            if (!StructProp) return nullptr;
            auto StructType = StructProp->GetStruct();
            if (!StructType) return nullptr;
            auto* TagsProp = PropertyHelper::GetPropertyByName(StructType.Get(), TEXT("GameplayTags"));
            auto* ArrayProp = PropertyHelper::CastProperty<FArrayProperty>(TagsProp);
            if (!ArrayProp) return nullptr;
            ContainerInOut = StructProp->ContainerPtrToValuePtr<void>(ContainerInOut);
            return ArrayProp;
        }

        nlohmann::json NormalizeItemForInnerProperty(FProperty* InnerProperty, const nlohmann::json& Item, bool isGameplayTagArray)
        {
            if (isGameplayTagArray && Item.is_string())
            {
                return nlohmann::json{ { "TagName", Item } };
            }
            return Item;
        }
    }

    int PropertyHelper::ClearJsonPropertiesInContainer(void* Container, UClass* Class, const nlohmann::json& ClearList)
    {
        if (!ClearList.is_array())
        {
            throw std::runtime_error("$Clear must be an array of property names");
        }

        int Cleared = 0;
        for (const auto& Entry : ClearList)
        {
            if (!Entry.is_string())
            {
                throw std::runtime_error("$Clear entries must be property name strings");
            }
            const auto Name = Entry.get<std::string>();
            auto* Property = GetPropertyByName(Class, RC::to_generic_string(Name));
            if (!Property)
            {
                throw std::runtime_error(std::format("$Clear target '{}' was not found", Name));
            }

            void* TargetContainer = Container;
            if (auto* ArrayProp = CastProperty<FArrayProperty>(Property))
            {
                void* Data = ArrayProp->ContainerPtrToValuePtr<void>(TargetContainer);
                UECustom::FScriptArrayHelper Helper(Data, ArrayProp);
                Helper.Empty();
                ++Cleared;
            }
            else if (auto* TagArrayProp = ResolveInnerGameplayTagArray(Property, TargetContainer))
            {
                void* Data = TagArrayProp->ContainerPtrToValuePtr<void>(TargetContainer);
                UECustom::FScriptArrayHelper Helper(Data, TagArrayProp);
                Helper.Empty();
                ++Cleared;
            }
            else if (auto* MapProp = CastProperty<FMapProperty>(Property))
            {
                void* Data = MapProp->ContainerPtrToValuePtr<void>(TargetContainer);
                UECustom::FScriptMapHelper Helper(MapProp, Data);
                Helper.Empty();
                ++Cleared;
            }
            else
            {
                throw std::runtime_error(std::format("$Clear target '{}' is neither a TArray nor a TMap", Name));
            }
        }
        return Cleared;
    }

    int PropertyHelper::AppendUniqueJsonValuesToContainer(void* Container, UClass* Class, const nlohmann::json& AppendData)
    {
        if (!AppendData.is_object())
        {
            throw std::runtime_error("$AppendUnique must be an object");
        }

        int Written = 0;
        for (const auto& [PropertyName, Items] : AppendData.items())
        {
            if (!Items.is_array())
            {
                throw std::runtime_error(std::format("$AppendUnique value for '{}' must be an array", PropertyName));
            }
            auto* Property = GetPropertyByName(Class, RC::to_generic_string(PropertyName));
            if (!Property)
            {
                throw std::runtime_error(std::format("$AppendUnique target '{}' was not found", PropertyName));
            }

            void* TargetContainer = Container;
            bool isGameplayTagArray = false;
            auto* ArrayProp = CastProperty<FArrayProperty>(Property);
            if (!ArrayProp)
            {
                ArrayProp = ResolveInnerGameplayTagArray(Property, TargetContainer);
                isGameplayTagArray = (ArrayProp != nullptr);
            }

            if (ArrayProp)
            {
                void* Data = ArrayProp->ContainerPtrToValuePtr<void>(TargetContainer);
                UECustom::FScriptArrayHelper Helper(Data, ArrayProp);
                auto* Inner = ArrayProp->GetInner();

                for (const auto& RawItem : Items)
                {
                    const auto Item = NormalizeItemForInnerProperty(Inner, RawItem, isGameplayTagArray);
                    UECustom::FManagedValue Candidate;
                    Helper.InitializeValue(Candidate);
                    CopyJsonValueToContainer(Candidate.GetData(), Inner, Item);

                    bool Exists = false;
                    Helper.ForEachElement([&](void* ExistingPtr) {
                        if (!Exists && Inner->Identical(ExistingPtr, Candidate.GetData(), 0))
                        {
                            Exists = true;
                        }
                    });
                    if (!Exists)
                    {
                        Helper.Add(Candidate);
                        ++Written;
                    }
                }
            }
            else if (auto* MapProp = CastProperty<FMapProperty>(Property))
            {
                void* Data = MapProp->ContainerPtrToValuePtr<void>(TargetContainer);
                auto* KeyProp = MapProp->GetKeyProp();
                auto* ValProp = MapProp->GetValueProp();
                UECustom::FScriptMapHelper Helper(MapProp, Data);
                bool AddedAny = false;
                for (const auto& Entry : Items)
                {
                    if (!Entry.is_object() || !Entry.contains("Key") || !Entry.contains("Value"))
                    {
                        throw std::runtime_error("Each $AppendUnique TMap entry must have 'Key' and 'Value'");
                    }
                    UECustom::FManagedValue ScopedPair;
                    Helper.InitializePair(ScopedPair);
                    CopyJsonValueToContainer(ScopedPair.GetData(), KeyProp, Entry.at("Key"));
                    if (Helper.FindValue(ScopedPair.GetData()) == nullptr)
                    {
                        CopyJsonValueToContainer(ScopedPair.GetData(), ValProp, Entry.at("Value"));
                        Helper.Add(ScopedPair);
                        AddedAny = true;
                        ++Written;
                    }
                }
                if (AddedAny)
                {
                    Helper.Rehash();
                }
            }
            else
            {
                throw std::runtime_error(std::format("$AppendUnique target '{}' must be a TArray, TMap, or GameplayTagContainer", PropertyName));
            }
        }
        return Written;
    }

    int PropertyHelper::RemoveJsonValuesFromContainer(void* Container, UClass* Class, const nlohmann::json& RemoveData)
    {
        if (!RemoveData.is_object())
        {
            throw std::runtime_error("$Remove must be an object");
        }

        int Removed = 0;
        for (const auto& [PropertyName, Items] : RemoveData.items())
        {
            if (!Items.is_array())
            {
                throw std::runtime_error(std::format("$Remove value for '{}' must be an array", PropertyName));
            }
            auto* Property = GetPropertyByName(Class, RC::to_generic_string(PropertyName));
            if (!Property)
            {
                throw std::runtime_error(std::format("$Remove target '{}' was not found", PropertyName));
            }

            void* TargetContainer = Container;
            bool isGameplayTagArray = false;
            auto* ArrayProp = CastProperty<FArrayProperty>(Property);
            if (!ArrayProp)
            {
                ArrayProp = ResolveInnerGameplayTagArray(Property, TargetContainer);
                isGameplayTagArray = (ArrayProp != nullptr);
            }

            if (ArrayProp)
            {
                void* Data = ArrayProp->ContainerPtrToValuePtr<void>(TargetContainer);
                UECustom::FScriptArrayHelper Helper(Data, ArrayProp);
                auto* Inner = ArrayProp->GetInner();

                std::vector<std::unique_ptr<UECustom::FManagedValue>> Targets;
                Targets.reserve(Items.size());
                for (const auto& RawItem : Items)
                {
                    const auto Item = NormalizeItemForInnerProperty(Inner, RawItem, isGameplayTagArray);
                    auto Target = std::make_unique<UECustom::FManagedValue>();
                    Helper.InitializeValue(*Target);
                    CopyJsonValueToContainer(Target->GetData(), Inner, Item);
                    Targets.push_back(std::move(Target));
                }

                std::vector<std::unique_ptr<UECustom::FManagedValue>> Kept;
                int LocalRemoved = 0;
                Helper.ForEachElement([&](void* ExistingPtr) {
                    bool Match = false;
                    for (const auto& Target : Targets)
                    {
                        if (Inner->Identical(ExistingPtr, Target->GetData(), 0))
                        {
                            Match = true;
                            break;
                        }
                    }
                    if (Match)
                    {
                        ++LocalRemoved;
                    }
                    else
                    {
                        auto Copy = std::make_unique<UECustom::FManagedValue>();
                        Helper.InitializeValue(*Copy);
                        Inner->CopyCompleteValue(Copy->GetData(), ExistingPtr);
                        Kept.push_back(std::move(Copy));
                    }
                });

                if (LocalRemoved > 0)
                {
                    Helper.Empty();
                    for (const auto& Item : Kept)
                    {
                        Helper.Add(*Item);
                    }
                    Removed += LocalRemoved;
                }
            }
            else if (auto* MapProp = CastProperty<FMapProperty>(Property))
            {
                void* Data = MapProp->ContainerPtrToValuePtr<void>(TargetContainer);
                auto* KeyProp = MapProp->GetKeyProp();
                UECustom::FScriptMapHelper Helper(MapProp, Data);
                bool RemovedAny = false;
                for (const auto& Entry : Items)
                {
                    const auto& KeyJson = (Entry.is_object() && Entry.contains("Key") && Entry.size() <= 2)
                        ? Entry.at("Key")
                        : Entry;
                    UECustom::FManagedValue ScopedPair;
                    Helper.InitializePair(ScopedPair);
                    CopyJsonValueToContainer(ScopedPair.GetData(), KeyProp, KeyJson);
                    if (Helper.Remove(ScopedPair.GetData()))
                    {
                        RemovedAny = true;
                        ++Removed;
                    }
                }
                if (RemovedAny)
                {
                    Helper.Rehash();
                }
            }
            else
            {
                throw std::runtime_error(std::format("$Remove target '{}' is neither a TArray nor a TMap", PropertyName));
            }
        }
        return Removed;
    }

    void PropertyHelper::CopyJsonValueToContainer(void* Container, FProperty* Property, const nlohmann::json& Value)
    {
        if(!Container||!Property)throw std::runtime_error("Cannot write a property on an unresolved object or field");
        auto PropertyName = Property->GetName();
        auto Type = Property->GetCPPType();
        auto Class = Property->GetClass();
        auto ClassName = Class.GetName();
        auto ValuePtr = Property->ContainerPtrToValuePtr<void>(Container);

        if (auto EnumProperty = CastProperty<FEnumProperty>(Property))
        {
            SetEnumPropertyValueFromJsonValue(ValuePtr, EnumProperty, Value);
        }
        else if (auto NumProperty = CastProperty<FNumericProperty>(Property))
        {
            SetNumericPropertyValueFromJsonValue(ValuePtr, NumProperty, Value);
        }
        else if (auto BoolProperty = CastProperty<FBoolProperty>(Property))
        {
            SetBoolPropertyValueFromJsonValue(ValuePtr, BoolProperty, Value);
        }
        else if (auto NameProperty = CastProperty<FNameProperty>(Property))
        {
            SetNamePropertyValueFromJsonValue(ValuePtr, NameProperty, Value);
        }
        else if (auto StrProperty = CastProperty<FStrProperty>(Property))
        {
            SetStrPropertyValueFromJsonValue(ValuePtr, StrProperty, Value);
        }
        else if (auto TextProperty = CastProperty<FTextProperty>(Property))
        {
            SetTextPropertyValueFromJsonValue(ValuePtr, TextProperty, Value);
        }
        else if (auto ClassProperty = CastProperty<FClassProperty>(Property))
        {
            SetClassPropertyValueFromJsonValue(ValuePtr, ClassProperty, Value);
        }
        else if (CastProperty<FObjectProperty>(Property) && ClassName == STR("ObjectProperty"))
        {
            auto ObjectProperty = CastProperty<FObjectProperty>(Property);
            SetObjectPropertyValueFromJsonValue(Container, ObjectProperty, Value);
        }
        else if (CastProperty<FSoftObjectProperty>(Property) && ClassName == STR("SoftObjectProperty"))
        {
            auto SoftObjectProperty = CastProperty<FSoftObjectProperty>(Property);
            SetSoftObjectPropertyValueFromJsonValue(ValuePtr, SoftObjectProperty, Value);
        }
        else if (CastProperty<FSoftClassProperty>(Property) && ClassName == STR("SoftClassProperty"))
        {
            auto SoftClassProperty = CastProperty<FSoftClassProperty>(Property);
            SetSoftClassPropertyValueFromJsonValue(ValuePtr, SoftClassProperty, Value);
        }
        else if (auto StructProperty = CastProperty<FStructProperty>(Property))
        {
            SetStructPropertyValueFromJsonValue(ValuePtr, StructProperty, Value);
        }
        else if (auto ArrayProperty = CastProperty<FArrayProperty>(Property))
        {
            SetArrayPropertyValueFromJsonValue(ValuePtr, ArrayProperty, Value);
        }
        else if (auto MapProperty = CastProperty<FMapProperty>(Property))
        {
            SetMapPropertyValueFromJsonValue(ValuePtr, MapProperty, Value);
        }
        else
        {
            PS::Log<RC::LogLevel::Warning>(STR("Unhandled property '{}' with class of {} and type of {}\n"), PropertyName, ClassName, Type.GetCharArray());
        }
    }

    static bool FindEnumValueByName(auto Enum, const std::string& Input, int64& OutValue)
    {
        auto Short = Input;
        if (auto Separator = Short.rfind("::"); Separator != std::string::npos)
        {
            Short = Short.substr(Separator + 2);
        }

        auto ShortName = FName(RC::to_generic_string(Short));
        auto QualifiedName = FName(RC::to_generic_string(std::format("{}::{}", RC::to_string(Enum->GetName()), Short)));

        for (const auto& EnumPair : Enum->GetEnumNames())
        {
            if (EnumPair.Key == ShortName || EnumPair.Key == QualifiedName)
            {
                OutValue = EnumPair.Value;
                return true;
            }
        }

        return false;
    }

    int64 PropertyHelper::ParseEnumFromJsonValue(FEnumProperty* Property, const nlohmann::json& Value)
    {
        auto PropertyName = GetPropertyNameAsUTF8String(Property);

        ValidateJsonValueType(Property, Value);

        auto Enum = Property->GetEnum();
        if (!Enum)
        {
            throw std::runtime_error(std::format("EnumProperty {} had an invalid Enum value", PropertyName));
        }

        auto ParsedValue = Value.get<std::string>();

        int64 EnumValue = 0;
        if (!FindEnumValueByName(Enum, ParsedValue, EnumValue))
        {
            throw std::runtime_error(std::format("Enum '{}' doesn't exist", ParsedValue));
        }

        return EnumValue;
    }

    int64 PropertyHelper::ParseByteFromJsonValue(FNumericProperty* Property, const nlohmann::json& Value)
    {
        auto PropertyName = GetPropertyNameAsUTF8String(Property);

        auto Enum = Property->GetIntPropertyEnum();
        if (!Enum)
        {
            throw std::runtime_error(std::format("EnumProperty {} had an invalid Enum value", PropertyName));
        }
        if (!Value.is_string())
        {
            throw std::runtime_error(std::format("Property {} is an enum byte and must be an enum name string, not {}", PropertyName, Value.dump()));
        }

        auto ParsedValue = Value.get<std::string>();

        int64 EnumValue = 0;
        if (!FindEnumValueByName(Enum, ParsedValue, EnumValue))
        {
            throw std::runtime_error(std::format("Enum '{}' doesn't exist", ParsedValue));
        }

        return EnumValue;
    }

    void PropertyHelper::SetEnumPropertyValueFromJsonValue(void* Data, FEnumProperty* Property, const nlohmann::json& Value)
    {
        auto EnumValue = ParseEnumFromJsonValue(Property, Value);
        FMemory::Memcpy(Data, &EnumValue, Property->GetElementSize());
    }

    void PropertyHelper::SetNumericPropertyValueFromJsonValue(void* Data, RC::Unreal::FNumericProperty* Property, const nlohmann::json& Value)
    {
        auto PropertyName = GetPropertyNameAsUTF8String(Property);
        if (!Property->IsEnum())
        {
            ValidateJsonValueType(Property, Value);
        }

        if (Property->IsEnum())
        {
            auto EnumValue = ParseByteFromJsonValue(Property, Value);
            Property->SetIntPropertyValue(Data, EnumValue);
        }
        else
        {
            if (Property->IsInteger())
            {
                // Reject fractions and out-of-range values instead of letting the
                // native setter truncate (2.5 -> 2) or wrap (300 -> uint8 44).
                const auto NumericClass = Property->GetClass().GetName();
                const bool Unsigned = NumericClass == STR("ByteProperty") || NumericClass == STR("UInt16Property")
                    || NumericClass == STR("UInt32Property") || NumericClass == STR("UInt64Property");
                const int Bytes = static_cast<int>(Property->GetElementSize());
                if (!PS::JsonValueChecks::IntegralFits(Value, Bytes, !Unsigned))
                {
                    throw std::runtime_error(std::format("Property {} needs a whole number that fits a {} {}-bit integer, not {}",
                        PropertyName, Unsigned ? "unsigned" : "signed", Bytes * 8, Value.dump()));
                }
                if (Unsigned) Property->SetIntPropertyValue(Data, Value.is_number_float() ? static_cast<uint64>(Value.get<double>()) : Value.get<uint64>());
                else Property->SetIntPropertyValue(Data, Value.is_number_float() ? static_cast<int64>(Value.get<double>()) : Value.get<int64>());
            }
            else if (Property->IsFloatingPoint())
            {
                Property->SetFloatingPointPropertyValue(Data, Value.get<double>());
            }
            else
            {
                PS::Log<RC::LogLevel::Warning>(STR("Unhandled Numeric Type: {}\n"), Property->GetName());
            }
        }
    }

    void PropertyHelper::SetBoolPropertyValueFromJsonValue(void* Data, RC::Unreal::FBoolProperty* Property, const nlohmann::json& Value)
    {
        ValidateJsonValueType(Property, Value);

        Property->SetPropertyValue(Data, Value.get<bool>());
    }

    void PropertyHelper::SetNamePropertyValueFromJsonValue(void* Data, RC::Unreal::FNameProperty* Property, const nlohmann::json& Value)
    {
        ValidateJsonValueType(Property, Value);

        auto ParsedValue = Value.get<std::string>();
        auto Name = FName(RC::to_generic_string(ParsedValue), FNAME_Add);
        Property->SetPropertyValue(Data, Name);
    }

    void PropertyHelper::SetStrPropertyValueFromJsonValue(void* Data, RC::Unreal::FStrProperty* Property, const nlohmann::json& Value)
    {
        ValidateJsonValueType(Property, Value);

        auto ParsedValue = Value.get<std::string>();
        auto String = FString(RC::to_generic_string(ParsedValue).c_str());
        Property->SetPropertyValue(Data, String);
    }

    void PropertyHelper::SetTextPropertyValueFromJsonValue(void* Data, RC::Unreal::FTextProperty* Property, const nlohmann::json& Value)
    {
        ValidateJsonValueType(Property, Value);

        auto StringValue = Value.get<std::string>();
        auto Text = FText(RC::to_generic_string(StringValue).c_str());
        Property->SetPropertyValue(Data, Text);
    }

    RC::StringType PropertyHelper::GetTextAsString(const RC::Unreal::FText& Text)
    {
        return Text.ToString();
    }

    void PropertyHelper::SetClassPropertyValueFromJsonValue(void* Data, RC::Unreal::FClassProperty* Property, const nlohmann::json& Value)
    {
        if (Value.is_null())
        {
            if (Property->GetElementSize() != sizeof(UClass*))
            {
                throw std::runtime_error(std::format("Class property {} had an unexpected element size",
                    GetPropertyNameAsUTF8String(Property)));
            }

            UClass* nullClass = nullptr;
            FMemory::Memcpy(Data, &nullClass, sizeof(nullClass));
            return;
        }

        ValidateJsonValueType(Property, Value);

        auto PropertyName = GetPropertyNameAsUTF8String(Property);

        auto classPath = GetReferencePath(Value, false);
        if (classPath.empty())
        {
            throw std::runtime_error(std::format("Property {} was supplied an empty class reference", PropertyName));
        }

        UClass* resolvedClass=nullptr;
        if(VirtualDefinitionId::IsCanonical(RC::to_string(classPath))) {
            const auto id=RC::to_string(classPath);
            const auto found=DefinitionRegistry::Effects.find(id);
            if(found==DefinitionRegistry::Effects.end())throw std::runtime_error("Unknown effect definition: "+id);
            resolvedClass=found->second;
        } else {
            classPath=GetReferencePath(Value,true);
        }

        auto* classObject = resolvedClass ? static_cast<UObject*>(resolvedClass) : UECustom::UObjectGlobals::StaticFindObject(
            nullptr, nullptr, classPath.c_str(), false);
        if (!classObject)
        {
            auto softObject = UECustom::TSoftObjectPtr<UObject>(UECustom::FSoftObjectPath(classPath));
            classObject = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(softObject);
        }

        if (!classObject || !classObject->IsA<UClass>())
        {
            throw std::runtime_error(std::format("Property {} was supplied an invalid class of {}",
                PropertyName, RC::to_string(classPath)));
        }

        if (Property->GetElementSize() != sizeof(UClass*))
        {
            throw std::runtime_error(std::format("Class property {} had an unexpected element size", PropertyName));
        }

        resolvedClass = static_cast<UClass*>(classObject);
        auto* expected=Property->GetMetaClass().Get();
        if(expected && !resolvedClass->IsChildOf(expected))
            throw std::runtime_error(std::format("Effect class is incompatible with property {}",PropertyName));
        FMemory::Memcpy(Data, &resolvedClass, sizeof(resolvedClass));
    }

    struct PropertyHelper::ReferenceCacheScope::State {
        std::unordered_map<RC::StringType, PS::WeakObjectHandle> Objects;
        std::unordered_map<const void*, std::unordered_map<RC::StringType, RC::Unreal::FProperty*>> Properties;
        std::size_t Hits = 0, Lookups = 0;
    };
    namespace {
        thread_local PropertyHelper::ReferenceCacheScope::State* ActiveReferenceCache = nullptr;
        RC::Unreal::UObject* CachedReference(const RC::StringType& key)
        {
            auto* cache = ActiveReferenceCache;
            if (!cache) return nullptr;
            ++cache->Lookups;
            const auto found = cache->Objects.find(key);
            auto* object = found == cache->Objects.end() ? nullptr : found->second.Get();
            if (object) ++cache->Hits;
            return object;
        }
        void RememberReference(const RC::StringType& key, RC::Unreal::UObject* object)
        {
            if (auto* cache = ActiveReferenceCache; cache && object)
                cache->Objects.insert_or_assign(key, PS::WeakObjectHandle(object));
        }
    }
    PropertyHelper::ReferenceCacheScope::ReferenceCacheScope() : m_state(new State), m_before(ActiveReferenceCache) { ActiveReferenceCache = m_state; }
    PropertyHelper::ReferenceCacheScope::~ReferenceCacheScope() { ActiveReferenceCache = m_before; delete m_state; }
    std::size_t PropertyHelper::ReferenceCacheScope::Hits() const noexcept { return m_state->Hits; }
    std::size_t PropertyHelper::ReferenceCacheScope::Lookups() const noexcept { return m_state->Lookups; }

    void PropertyHelper::SetObjectPropertyValueFromJsonValue(void* Data, RC::Unreal::FObjectProperty* Property, const nlohmann::json& Value)
    {
        if (Value.is_null())
        {
            if (Property->GetElementSize() != sizeof(UObject*))
            {
                throw std::runtime_error(std::format("Object property {} had an unexpected element size",
                    GetPropertyNameAsUTF8String(Property)));
            }

            auto* valuePtr = Property->ContainerPtrToValuePtr<void>(Data);
            UObject* nullObject = nullptr;
            FMemory::Memcpy(valuePtr, &nullObject, sizeof(nullObject));
            return;
        }

        ValidateJsonValueType(Property, Value);

        bool isReference = Value.is_string()
            || (Value.is_object() && (Value.contains("ObjectPath") || Value.contains("ObjectName")));

        if (isReference)
        {
            RC::StringType objectPath;
            RC::StringType objectName;

            if (Value.is_string())
            {
                objectPath = RC::to_generic_string(Value.get<std::string>());
                // String references carry no separate ObjectName. Preserve a
                // stable-name fallback so a RuneSchema object can move to a
                // different runtime package without breaking every recipe
                // that names its former path.
                const auto slash = objectPath.find_last_of(TEXT('/'));
                const auto dot = objectPath.find(TEXT('.'),
                    slash == RC::StringType::npos ? 0 : slash + 1);
                const auto end = objectPath.find(TEXT(':'),
                    dot == RC::StringType::npos ? 0 : dot + 1);
                if (dot != RC::StringType::npos && dot + 1 < objectPath.size())
                    objectName = objectPath.substr(dot + 1,
                        end == RC::StringType::npos ? RC::StringType::npos : end - dot - 1);
            }
            else
            {
                if (Value.contains("ObjectPath") && Value.at("ObjectPath").is_string())
                {
                    objectPath = RC::to_generic_string(Value.at("ObjectPath").get<std::string>());
                }

                if (Value.contains("ObjectName") && Value.at("ObjectName").is_string())
                {
                    auto exportText = RC::to_generic_string(Value.at("ObjectName").get<std::string>());
                    auto firstQuote = exportText.find(TEXT('\''));
                    auto lastQuote = exportText.find_last_of(TEXT('\''));
                    if (firstQuote != RC::StringType::npos && lastQuote > firstQuote)
                    {
                        objectName = exportText.substr(firstQuote + 1, lastQuote - firstQuote - 1);
                    }
                    else
                    {
                        objectName = exportText;
                    }
                }
            }

            if (!objectPath.empty() && !objectName.empty())
            {
                auto slash = objectPath.find_last_of(TEXT('/'));
                auto dot = objectPath.find_last_of(TEXT('.'));
                if (dot == RC::StringType::npos || (slash != RC::StringType::npos && dot < slash))
                {
                    objectPath += TEXT(".") + objectName;
                }
                else
                {
                    auto suffix = objectPath.substr(dot + 1);
                    bool numericSuffix = !suffix.empty();
                    for (auto character : suffix)
                    {
                        if (character < TEXT('0') || character > TEXT('9'))
                        {
                            numericSuffix = false;
                            break;
                        }
                    }

                    if (numericSuffix)
                    {
                        objectPath = objectPath.substr(0, dot + 1) + objectName;
                    }
                }
            }

            UObject* referencedObject = nullptr;
            if(DragonWilds::VirtualDefinitionId::IsCanonical(RC::to_string(objectPath))) {
                const auto id=RC::to_string(objectPath);
                const auto found=DefinitionRegistry::Effects.find(id);
                if(found==DefinitionRegistry::Effects.end())throw std::runtime_error("Unknown effect definition: "+id);
                referencedObject=found->second;
                auto* expected=Property->GetPropertyClass().Get();
                if(!referencedObject || !expected || !referencedObject->IsA(expected))
                    throw std::runtime_error("Effect definition type is incompatible with property: "+GetPropertyNameAsUTF8String(Property));
            }
            if (!referencedObject && !objectPath.empty())
            {
                referencedObject = CachedReference(objectPath);
                if (!referencedObject)
                {
                    referencedObject = UECustom::UObjectGlobals::StaticFindObject(
                        nullptr, nullptr, objectPath.c_str(), false);

                    if (!referencedObject)
                    {
                        auto softObject = UECustom::TSoftObjectPtr<UObject>(UECustom::FSoftObjectPath(objectPath));
                        referencedObject = UECustom::UKismetSystemLibrary::LoadAsset_Blocking(softObject);
                    }
                    RememberReference(objectPath, referencedObject);
                }
            }

            // The relocated-name fallback walks every live object; within a
            // batch, remember each name it settles for this property class.
            RC::StringType relocatedKey;
            if (!referencedObject && !objectName.empty() && ActiveReferenceCache)
            {
                relocatedKey = objectName + TEXT("|") + RC::to_generic_string(std::to_string(reinterpret_cast<std::uintptr_t>(Property->GetPropertyClass().Get())));
                referencedObject = CachedReference(relocatedKey);
            }
            if (!referencedObject && !objectName.empty())
            {
                const FName targetName(objectName,FNAME_Add);
                auto* expectedClass=Property->GetPropertyClass().Get();
                bool ambiguous=false;
                UObjectGlobals::ForEachUObject([&](UObject* object, int32_t, int32_t) -> LoopAction {
                    if (object && object->GetFName() == targetName
                        && (!expectedClass || object->IsA(expectedClass)))
                    {
                        if(referencedObject && referencedObject!=object) {
                            ambiguous=true;
                            return LoopAction::Break;
                        }
                        referencedObject = object;
                    }
                    return LoopAction::Continue;
                });
                if(ambiguous)
                    throw std::runtime_error(std::format(
                        "Ambiguous relocated object reference for property {}",
                        GetPropertyNameAsUTF8String(Property)));
                if (!relocatedKey.empty()) RememberReference(relocatedKey, referencedObject);
            }

            if (!referencedObject)
            {
                throw std::runtime_error(std::format(
                    "Failed to resolve object reference for property {} (path='{}', name='{}')",
                    GetPropertyNameAsUTF8String(Property), RC::to_string(objectPath), RC::to_string(objectName)));
            }

            auto* expectedClass=Property->GetPropertyClass().Get();
            if(expectedClass && !referencedObject->IsA(expectedClass))
                throw std::runtime_error(std::format(
                    "Resolved object has the wrong type for property {}",
                    GetPropertyNameAsUTF8String(Property)));

            if (Property->GetElementSize() != sizeof(UObject*))
            {
                throw std::runtime_error(std::format("Object property {} had an unexpected element size", GetPropertyNameAsUTF8String(Property)));
            }

            auto* valuePtr = Property->ContainerPtrToValuePtr<void>(Data);
            FMemory::Memcpy(valuePtr, &referencedObject, sizeof(referencedObject));
            return;
        }

        auto ObjectValue = *Property->ContainerPtrToValuePtr<UObject*>(Data);
        if (ObjectValue)
        {
            std::vector<std::string> Unmatched;
            for (auto& [InnerKey, InnerValue] : Value.items())
            {
                auto ObjectValue_PropertyName = RC::to_generic_string(InnerKey);
                auto ObjectValue_Property = ObjectValue->GetPropertyByNameInChain(ObjectValue_PropertyName.c_str());

                if (!ObjectValue_Property)
                {
                    ObjectValue_Property = DragonWilds::PropertyHelper::GetPropertyByName(ObjectValue->GetClassPrivate(), ObjectValue_PropertyName);
                }

                if (ObjectValue_Property)
                {
                    CopyJsonValueToContainer(ObjectValue, ObjectValue_Property, InnerValue);
                }
                else Unmatched.push_back(InnerKey);
            }
            // Typo'd sub-object keys stay non-fatal, but are no longer dropped silently.
            if (!Unmatched.empty()
                && PS::JsonValueChecks::FirstWarning(RC::to_string(ObjectValue->GetClassPrivate()->GetName()) + "." + RC::to_string(Property->GetName()) + ":" + PS::JsonValueChecks::JoinKeys(Unmatched)))
                PS::Log<RC::LogLevel::Warning>(STR("Object property '{}' ({}) has no member named {}; ignored.\n"),
                    Property->GetName(), ObjectValue->GetClassPrivate()->GetName(), RC::to_generic_string(PS::JsonValueChecks::JoinKeys(Unmatched)));
        }
    }

    void PropertyHelper::SetSoftClassPropertyValueFromJsonValue(void* Data, RC::Unreal::FSoftClassProperty* Property, const nlohmann::json& Value)
    {
        if (Property->GetElementSize() != sizeof(UECustom::TSoftClassPtr<UClass>))
        {
            throw std::runtime_error(std::format("Soft class property {} had an unexpected element size ({} vs {})",
                GetPropertyNameAsUTF8String(Property), Property->GetElementSize(), sizeof(UECustom::TSoftClassPtr<UClass>)));
        }

        auto* Destination = static_cast<UECustom::TSoftClassPtr<UClass>*>(Data);

        if (Value.is_null())
        {
            *Destination = UECustom::TSoftClassPtr<UClass>(UECustom::FSoftObjectPath());
            return;
        }

        ValidateJsonValueType(Property, Value);

        auto String = GetReferencePath(Value, false);
        if (String.empty())
        {
            throw std::runtime_error(std::format("Property {} was supplied an empty soft class reference",
                GetPropertyNameAsUTF8String(Property)));
        }

        if(VirtualDefinitionId::IsCanonical(RC::to_string(String))) {
            const auto id=RC::to_string(String);
            const auto found=DefinitionRegistry::Effects.find(id);
            if(found==DefinitionRegistry::Effects.end())throw std::runtime_error("Unknown effect definition: "+id);
            auto* expected=Property->GetMetaClass().Get();
            if(!found->second || (expected && !found->second->IsChildOf(expected)))
                throw std::runtime_error("Incompatible soft effect class reference: "+id);
            String=found->second->GetPathName();
        } else String=GetReferencePath(Value,true);

        *Destination = UECustom::TSoftClassPtr<UClass>(UECustom::FSoftObjectPath(String));
    }

    void PropertyHelper::SetSoftObjectPropertyValueFromJsonValue(void* Data, RC::Unreal::FSoftObjectProperty* Property, const nlohmann::json& Value)
    {
        if (Property->GetElementSize() != sizeof(UECustom::TSoftObjectPtr<UObject>))
        {
            throw std::runtime_error(std::format("Soft object property {} had an unexpected element size ({} vs {})",
                GetPropertyNameAsUTF8String(Property), Property->GetElementSize(), sizeof(UECustom::TSoftObjectPtr<UObject>)));
        }

        auto* Destination = static_cast<UECustom::TSoftObjectPtr<UObject>*>(Data);

        if (Value.is_null())
        {
            *Destination = UECustom::TSoftObjectPtr<UObject>();
            return;
        }

        ValidateJsonValueType(Property, Value);

        auto PackagePath = GetReferencePath(Value, false);
        if(VirtualDefinitionId::IsCanonical(RC::to_string(PackagePath))) {
            const auto id=RC::to_string(PackagePath);
            const auto found=DefinitionRegistry::Effects.find(id);
            if(found==DefinitionRegistry::Effects.end())throw std::runtime_error("Unknown effect definition: "+id);
            auto* expected=Property->GetPropertyClass().Get();
            if(!found->second || !expected || !found->second->IsA(expected))throw std::runtime_error("Incompatible soft effect reference: "+id);
            PackagePath=found->second->GetPathName();
        }

        *Destination = UECustom::TSoftObjectPtr<UObject>(UECustom::FSoftObjectPath(PackagePath));
    }

    void PropertyHelper::SetStructPropertyValueFromJsonValue(void* Data, RC::Unreal::FStructProperty* Property, const nlohmann::json& Value)
    {
        auto Struct = Property->GetStruct();
        if (!Struct)
        {
            throw std::runtime_error(std::format("Failed to get Struct"));
        }

        auto ParsedObject = Struct->GetPathName()==TEXT("/Script/Engine.CurveTableRowHandle")
            ? PS::EquipmentCurveCompatibility::CurveRowHandle(Value) : Value;
        if (Value.is_string() && Struct->GetName() == STR("GameplayTag"))
        {
            ParsedObject = nlohmann::json{ { "TagName", Value.get<std::string>() } };
        }
        else if (Value.is_array())
        {
            auto* gameplayTagsProperty = GetPropertyByName(Struct.Get(), TEXT("GameplayTags"));
            if (!gameplayTagsProperty)
            {
                ValidateJsonValueType(Property, Value);
            }

            auto gameplayTags = nlohmann::json::array();
            for (const auto& tag : Value)
            {
                if (tag.is_string())
                {
                    gameplayTags.push_back({ { "TagName", tag } });
                }
                else
                {
                    gameplayTags.push_back(tag);
                }
            }

            ParsedObject = nlohmann::json::object();
            ParsedObject["GameplayTags"] = std::move(gameplayTags);
        }
        else
        {
            ValidateJsonValueType(Property, Value);
        }

        std::set<std::string> Reflected;
        const bool IsGuidStruct = Struct->GetName() == STR("Guid");
        if (PS::GameplayTagAutoEnroll::IsOnGameThread()
            && Struct->GetName() == STR("GameplayTag")
            && ParsedObject.is_object())
        {
            if (const auto tagIt = ParsedObject.find("TagName"); tagIt != ParsedObject.end() && tagIt->is_string())
            {
                (void)PS::GameplayTagAutoEnroll::EnsureSingleTagRegistered(
                    tagIt->get<std::string>(), "RuneSchema reflected GameplayTag");
            }
        }
        FField* Field = Struct->GetChildProperties();
        while (Field)
        {
            auto FieldName = GetPropertyNameAsUTF8String(static_cast<FProperty*>(Field));
            if (ParsedObject.contains(FieldName))
            {
                const auto& FieldValue = ParsedObject.at(FieldName);
                std::int32_t NormalizedGuidWord = 0;
                if (IsGuidStruct
                    && (FieldName == "A" || FieldName == "B" || FieldName == "C" || FieldName == "D")
                    && PS::JsonValueChecks::GuidWordToInt32(FieldValue, NormalizedGuidWord))
                {
                    CopyJsonValueToContainer(Data, static_cast<FProperty*>(Field), nlohmann::json(NormalizedGuidWord));
                }
                else
                {
                    CopyJsonValueToContainer(Data, static_cast<FProperty*>(Field), FieldValue);
                }
            }
            Reflected.insert(std::move(FieldName));

            Field = GetNextField(Field);
        }
        // Members inherited from a parent struct exist, so they are not typos (they are still not written here).
        std::size_t Depth = 0;
        for (UStruct* Parent = Struct->GetSuperStruct(); Parent && Depth++ < 16; Parent = Parent->GetSuperStruct())
            for (FField* Inherited = Parent->GetChildProperties(); Inherited; Inherited = GetNextField(Inherited))
                Reflected.insert(GetPropertyNameAsUTF8String(static_cast<FProperty*>(Inherited)));
        // Unknown members stay non-fatal so valid mods behave the same; each distinct warning is logged once,
        // not once per array element.
        if (const auto Unused = PS::JsonValueChecks::UnusedKeys(ParsedObject, Reflected); !Unused.empty()
            && PS::JsonValueChecks::FirstWarning(RC::to_string(Struct->GetName()) + "." + RC::to_string(Property->GetName()) + ":" + PS::JsonValueChecks::JoinKeys(Unused)))
            PS::Log<RC::LogLevel::Warning>(STR("Struct property '{}' ({}) has no member named {}; ignored.\n"),
                Property->GetName(), Struct->GetName(), RC::to_generic_string(PS::JsonValueChecks::JoinKeys(Unused)));
    }

    void PropertyHelper::SetArrayPropertyValueFromJsonValue(void* Data, RC::Unreal::FArrayProperty* Property, const nlohmann::json& Value)
    {
        if (Value.is_object() && Value.contains("$Patch"))
        {
            PatchArrayFields(Data, Property, Value);
            return;
        }
        ValidateJsonValueType(Property, Value);

        auto ParsedValue = Value.get<nlohmann::json>();

        auto ScriptArray = static_cast<FScriptArray*>(Data);
        auto ScriptArrayHelper = UECustom::FScriptArrayHelper(ScriptArray, Property);

        auto InnerProperty = Property->GetInner();

        if (Value.is_object())
        {
            if (Value.contains("Action"))
            {
                const auto& Action = Value.at("Action");
                if (!Action.is_string() || Action.get<std::string>() != "Clear")
                {
                    throw std::runtime_error(std::format("Property {} has unsupported array Action {}; only \"Clear\" is supported",
                        GetPropertyNameAsUTF8String(Property), Action.dump()));
                }
                ScriptArrayHelper.Empty();
            }

            if (Value.contains("Items"))
            {
                if (!Value.at("Items").is_array())
                {
                    throw std::runtime_error(std::format("Field Items must be an array"));
                }

                auto Items = Value.at("Items").get<nlohmann::json::array_t>();
                for (auto& Item : Items)
                {
                    UECustom::FManagedValue ValuePtr;
                    ScriptArrayHelper.InitializeValue(ValuePtr);
                    CopyJsonValueToContainer(ValuePtr.GetData(), InnerProperty, Item);
                    ScriptArrayHelper.Add(ValuePtr);
                }
            }
        }
        else if (Value.is_array())
        {
            ScriptArrayHelper.Empty();

            auto Items = Value.get<nlohmann::json::array_t>();
            for (auto& Item : Items)
            {
                UECustom::FManagedValue ValuePtr;
                ScriptArrayHelper.InitializeValue(ValuePtr);
                CopyJsonValueToContainer(ValuePtr.GetData(), InnerProperty, Item);
                ScriptArrayHelper.Add(ValuePtr);
            }
        }
    }

    void PropertyHelper::SetMapPropertyValueFromJsonValue(void* Data, RC::Unreal::FMapProperty* Property, const nlohmann::json& Value)
    {
        ValidateJsonValueType(Property, Value);

        std::vector<std::pair<nlohmann::json, nlohmann::json>> Pairs;
        if (Value.is_object())
        {
            Pairs.reserve(Value.size());
            for (const auto& [Key, Val] : Value.items())
            {
                Pairs.emplace_back(nlohmann::json(Key), Val);
            }
        }
        else
        {
            Pairs.reserve(Value.size());
            for (const auto& Entry : Value)
            {
                if (!Entry.is_object() || !Entry.contains("Key") || !Entry.contains("Value"))
                {
                    throw std::runtime_error("Each TMap entry must have a 'Key' and 'Value' property.");
                }
                Pairs.emplace_back(Entry.at("Key"), Entry.at("Value"));
            }
        }

        auto KeyProperty = Property->GetKeyProp();
        auto ValueProperty = Property->GetValueProp();

        auto MapLayout = FScriptMap::GetScriptLayout(
            KeyProperty->GetSize(),
            KeyProperty->GetMinAlignment(),
            ValueProperty->GetSize(),
            ValueProperty->GetMinAlignment());

        auto ScriptMap = static_cast<Unreal::FScriptMap*>(Data);
        auto ScriptMapHelper = UECustom::FScriptMapHelper(ScriptMap, MapLayout, KeyProperty, ValueProperty);

        for (const auto& [EntryKey, EntryValue] : Pairs)
        {
            UECustom::FManagedValue ScopedPair;

            ScriptMapHelper.InitializePair(ScopedPair);

            auto* KeyContainer = static_cast<uint8*>(ScriptMapHelper.GetKeyPtr(ScopedPair.GetData())) - KeyProperty->GetOffset_Internal();
            auto* ValContainer = static_cast<uint8*>(ScriptMapHelper.GetValuePtr(ScopedPair.GetData())) - ValueProperty->GetOffset_Internal();
            CopyJsonValueToContainer(KeyContainer, KeyProperty, EntryKey);
            if (auto* ValTextProp = CastProperty<FTextProperty>(ValueProperty); ValTextProp && EntryValue.is_string())
            {
                VendorCategoryText::Write(ValContainer, ValTextProp, EntryValue.get<std::string>());
            }
            else
            {
                CopyJsonValueToContainer(ValContainer, ValueProperty, EntryValue);
            }

            if (!ScriptMapHelper.Update(ScopedPair.GetData()))
            {
                ScriptMapHelper.Add(ScopedPair);
            }
        }

        ScriptMap->Rehash(MapLayout,
        [&](const void* Src) -> uint32 {
            return KeyProperty->GetValueTypeHash(Src);
        });
    }

    void PropertyHelper::ValidateJsonValueType(RC::Unreal::FProperty* Property, const nlohmann::json& Value)
    {
        auto PropertyName = GetPropertyNameAsUTF8String(Property);
        auto PropertyClass = Property->GetClass();
        auto PropertyClassName = PropertyClass.GetName();

        if (auto EnumProperty = CastProperty<FEnumProperty>(Property))
        {
            if (!Value.is_string()) throw std::runtime_error(std::format("Property {} must be a string", PropertyName));
        }
        else if (auto NumProperty = CastProperty<FNumericProperty>(Property))
        {
            if (!Value.is_number()) throw std::runtime_error(std::format("Property {} must be a number", PropertyName));
        }
        else if (auto BoolProperty = CastProperty<FBoolProperty>(Property))
        {
            if (!Value.is_boolean()) throw std::runtime_error(std::format("Property {} must be a boolean", PropertyName));
        }
        else if (auto NameProperty = CastProperty<FNameProperty>(Property))
        {
            if (!Value.is_string()) throw std::runtime_error(std::format("Property {} must be a string", PropertyName));
        }
        else if (auto StrProperty = CastProperty<FStrProperty>(Property))
        {
            if (!Value.is_string()) throw std::runtime_error(std::format("Property {} must be a string", PropertyName));
        }
        else if (auto TextProperty = CastProperty<FTextProperty>(Property))
        {
            if (!Value.is_string()) throw std::runtime_error(std::format("Property {} must be a string", PropertyName));
        }
        else if (auto ClassProperty = CastProperty<FClassProperty>(Property))
        {
            if (!Value.is_string() && !Value.is_object()) throw std::runtime_error(std::format("Property {} must be an object or string", PropertyName));
        }
        else if (auto ObjectProperty = CastProperty<FObjectProperty>(Property) && PropertyClassName == STR("ObjectProperty"))
        {
            if (!Value.is_object() && !Value.is_string()) throw std::runtime_error(std::format("Property {} must be an object or string", PropertyName));
        }
        else if (auto SoftObjectProperty = CastProperty<FSoftObjectProperty>(Property) && PropertyClassName == STR("SoftObjectProperty"))
        {
            if (!Value.is_string() && !Value.is_object()) throw std::runtime_error(std::format("Property {} must be an object or string", PropertyName));
        }
        else if (auto SoftClassProperty = CastProperty<FSoftClassProperty>(Property) && PropertyClassName == STR("SoftClassProperty"))
        {
            if (!Value.is_string() && !Value.is_object()) throw std::runtime_error(std::format("Property {} must be an object or string", PropertyName));
        }
        else if (auto StructProperty = CastProperty<FStructProperty>(Property))
        {
            if (!Value.is_object()) throw std::runtime_error(std::format("Property {} must be an object", PropertyName));
        }
        else if (auto ArrayProperty = CastProperty<FArrayProperty>(Property))
        {
            if (!Value.is_object() && !Value.is_array()) throw std::runtime_error(std::format("Property {} must be an object or array", PropertyName));
        }
        else if (auto MapProperty = CastProperty<FMapProperty>(Property))
        {
            if (!Value.is_array() && !Value.is_object()) throw std::runtime_error(std::format("Property {} must be an object or an array of {{Key, Value}} objects", PropertyName));
        }
    }

    std::string PropertyHelper::GetPropertyNameAsUTF8String(FProperty* Property)
    {
        auto PropertyName = Property->GetName();
        auto PropertyNameUTF8 = RC::to_string(PropertyName);
        return PropertyNameUTF8;
    }

    std::string PropertyHelper::GetPropertyTypeAsUTF8String(FProperty* Property)
    {
        auto PropertyType = RC::to_string(*Property->GetCPPType());
        return PropertyType;
    }

    RC::Unreal::FProperty* PropertyHelper::GetPropertyByName(RC::Unreal::UClass* Class, const RC::StringType& PropertyName)
    {
        if (!Class) return nullptr;
        auto* cache = ActiveReferenceCache;
        if (cache)
        {
            if (const auto classIt = cache->Properties.find(Class); classIt != cache->Properties.end())
            {
                if (const auto propIt = classIt->second.find(PropertyName); propIt != classIt->second.end())
                    return propIt->second;
            }
        }
        RC::Unreal::FProperty* result = nullptr;
        // Find, not Add: an unknown or typo'd name must not grow the global name table.
        const FName PropertyFName(PropertyName, FNAME_Find);
        if (PropertyFName != NAME_None)
        for (FProperty* It = Class->GetPropertyLink(); It != nullptr; It = It->GetPropertyLinkNext())
        {
            // Compare the reflected name value directly. UE4SS experimental
            // hosts changed their internal field-name string conversion path;
            // materializing a temporary string here can cross that private ABI.
            if (It->GetFName() == PropertyFName)
            {
                result = It;
                break;
            }
        }
        if (!result)
        {
            const auto current=PS::EquipmentCurveCompatibility::CurrentProperty(PropertyName);
            if(current!=PropertyName)result=GetPropertyByName(Class,RC::StringType(current));
        }
        if (cache && (cache->Properties.contains(Class) || cache->Properties.size() < 4096))
        {
            auto& classCache = cache->Properties[Class];
            if (classCache.size() < 512)
                classCache.emplace(PropertyName, result);
        }
        return result;
    }

    RC::Unreal::FProperty* PropertyHelper::GetPropertyByName(RC::Unreal::UScriptStruct* Struct, const RC::StringType& PropertyName)
    {
        if (!Struct) return nullptr;
        auto* cache = ActiveReferenceCache;
        if (cache)
        {
            if (const auto structIt = cache->Properties.find(Struct); structIt != cache->Properties.end())
            {
                if (const auto propIt = structIt->second.find(PropertyName); propIt != structIt->second.end())
                    return propIt->second;
            }
        }
        RC::Unreal::FProperty* result = nullptr;
        const FName PropertyFName(PropertyName, FNAME_Find);
        if (PropertyFName != NAME_None)
        {
            for (FProperty* It = Struct->GetPropertyLink(); It != nullptr; It = It->GetPropertyLinkNext())
            {
                if (It->GetFName() == PropertyFName)
                {
                    result = It;
                    break;
                }
            }
        }
        if (cache && (cache->Properties.contains(Struct) || cache->Properties.size() < 4096))
        {
            auto& structCache = cache->Properties[Struct];
            if (structCache.size() < 512)
                structCache.emplace(PropertyName, result);
        }
        return result;
    }

    void* PropertyHelper::GetValuePtrByPropertyNameInChain(RC::Unreal::UObject* Instance, const RC::StringType& PropertyName)
    {
        if (!Instance)
        {
            return nullptr;
        }

        RC::Unreal::FProperty* Property = PropertyHelper::GetPropertyByName(Instance->GetClassPrivate(), PropertyName);
        if (!Property)
        {
            return nullptr;
        }

        auto ValuePtr = Property->ContainerPtrToValuePtr<void>(Instance);
        return ValuePtr;
    }

    RC::Unreal::FFieldClass* PropertyHelper::FindFieldClassByName(const RC::Unreal::FName& Name)
    {
        auto NameToFieldClassMap = GetNameToFieldClassMap();
        if (!NameToFieldClassMap)
        {
            return nullptr;
        }

        auto FieldClass = NameToFieldClassMap->Find(Name);
        if (!FieldClass)
        {
            return nullptr;
        }

        return *FieldClass;
    }

    FFieldClass* PropertyHelper::FindFieldClassByName(const RC::StringType& Name)
    {
        auto NewName = FName(Name, FNAME_Add);
        return FindFieldClassByName(NewName);
    }

    FField* PropertyHelper::GetNextField(FField* Field)
    {
        if (!Field)
        {
            return nullptr;
        }

        return Field->GetNextFieldAsProperty();
    }

    TMap<FName, FFieldClass*>* PropertyHelper::GetNameToFieldClassMap()
    {
        using NativeGetMap = TMap<FName, FFieldClass*>&(*)();
        static const auto nativeGetMap = reinterpret_cast<NativeGetMap>(
            DragonWilds::SignatureManager::GetSignature("FFieldClass::GetNameToFieldClassMap"));
        if (nativeGetMap) return &nativeGetMap();
        return &FFieldClass::GetNameToFieldClassMap();
    }

    bool PropertyHelper::IsPropertyA(RC::Unreal::FField* Field, RC::Unreal::FFieldClass* FieldClass)
    {
        return Field && FieldClass && Field->IsA(FieldClass);
    }
}
