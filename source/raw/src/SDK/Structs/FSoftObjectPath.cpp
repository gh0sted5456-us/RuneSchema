#include "SDK/Structs/FSoftObjectPath.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include "Utility/SoftPathParts.h"
#include "Utility/AssetAliases.h"
#include "Unreal/FField.hpp"
#include "Unreal/Core/HAL/UnrealMemory.hpp"
#include "Unreal/FProperty.hpp"
#include "Unreal/UScriptStruct.hpp"

#include <atomic>
#include <cstring>
#include <new>

using namespace RC;
using namespace RC::Unreal;
namespace UECustom {
bool FSoftObjectSubPath::IsUtf8() {
    // 0 = not resolved yet, 1 = FString, 2 = FUtf8String.
    static std::atomic<int> state{0};
    if(const auto known=state.load(std::memory_order_acquire))return known==2;
    auto* type=UObjectGlobals::StaticFindObject<UScriptStruct*>(nullptr,nullptr,STR("/Script/CoreUObject.SoftObjectPath"));
    FProperty* property=nullptr;
    if(type)for(auto* field=type->GetPropertyLink();field;field=field->GetPropertyLinkNext())
        if(field->GetName()==STR("SubPathString")){property=field;break;}
    // Reflection is unavailable only before CoreUObject registers. Dragonwilds
    // is UE 5.6, whose mappings report Utf8StrProperty, so assume UTF-8 without
    // caching and decide again once reflection is available.
    if(!property)return true;
    const bool utf8=property->GetClass().GetName()==STR("Utf8StrProperty");
    state.store(utf8?2:1,std::memory_order_release);
    return utf8;
}
void FSoftObjectSubPath::Release() {
    if(Data)FMemory::Free(Data);
    Data=nullptr;Num=Max=0;
}
void FSoftObjectSubPath::AssignBytes(const void* bytes,std::int32_t elements,std::size_t width) {
    Release();
    if(!bytes||elements<=1)return;
    auto* copy=FMemory::Malloc(static_cast<SIZE_T>(elements)*width);
    if(!copy)throw std::bad_alloc();
    std::memcpy(copy,bytes,static_cast<std::size_t>(elements)*width);
    Data=copy;Num=Max=elements;
}
void FSoftObjectSubPath::CopyFrom(const FSoftObjectSubPath& other) {
    // Both copies live in the same process, so they share one encoding.
    AssignBytes(other.Data,other.Num,IsUtf8()?1:sizeof(TCHAR));
}
void FSoftObjectSubPath::Assign(const FString& value) {
    const auto& chars=value.GetCharArray();
    if(chars.Num()<=1||!chars.GetData()) { Release();return; }
    if(!IsUtf8()) { AssignBytes(chars.GetData(),chars.Num(),sizeof(TCHAR));return; }
    const auto utf8=RC::to_string(RC::StringType(chars.GetData(),static_cast<std::size_t>(chars.Num()-1)));
    AssignBytes(utf8.c_str(),static_cast<std::int32_t>(utf8.size()+1),1);
}
std::string FSoftObjectSubPath::ToUtf8() const {
    if(IsEmpty())return {};
    if(IsUtf8()) {
        const auto* bytes=static_cast<const char*>(Data);
        return std::string(bytes,strnlen(bytes,static_cast<std::size_t>(Num)));
    }
    const auto* wide=static_cast<const TCHAR*>(Data);
    return RC::to_string(RC::StringType(wide,static_cast<std::size_t>(Num-1)));
}
RC::StringType FSoftObjectSubPath::ToString() const {
    if(IsEmpty())return {};
    if(!IsUtf8())return RC::StringType(static_cast<const TCHAR*>(Data),static_cast<std::size_t>(Num-1));
    return RC::to_generic_string(ToUtf8());
}

FSoftObjectPath::FSoftObjectPath(RC::StringViewType path) {
    const auto resolved=PS::AssetAliases::Resolve(RC::StringType(path));
    const auto parts=PS::SplitSoftPath(RC::StringViewType(resolved));
    if(!parts.valid) { Reset();return; }
    AssetPath=FTopLevelAssetPath(FName(RC::StringType(parts.package),FNAME_Add),
        parts.asset.empty()?FName{}:FName(RC::StringType(parts.asset),FNAME_Add));
    // string_view may not be NUL-terminated.
    if(parts.subobject.empty())SubPathString.Reset();
    else SubPathString=FString(RC::StringType(parts.subobject).c_str());
}
void FSoftObjectPath::SetPath(const FTopLevelAssetPath& asset,FString subpath) {
    AssetPath=asset;SubPathString=subpath;
}
}
