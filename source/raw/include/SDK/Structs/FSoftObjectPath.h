#pragma once

#include "SDK/Structs/FTopLevelAssetPath.h"
#include "Unreal/FString.hpp"
#include "Unreal/NameTypes.hpp"

#include <cstdint>
#include <string>

namespace UECustom {
    // Engine storage for FSoftObjectPath::SubPathString. UE 5.0-5.5 store an
    // FString; UE 5.6+ (Dragonwilds' mappings report Utf8StrProperty) store an
    // FUtf8String. Both are TArray-shaped {Data, Num, Max} with Num counting
    // elements including the terminator, so the layout is identical and only
    // the element width differs. Treating the UTF-8 buffer as an FString
    // over-reads it and writes wide text the engine cannot resolve.
    struct FSoftObjectSubPath
    {
        FSoftObjectSubPath() = default;
        FSoftObjectSubPath(const RC::Unreal::FString& value) { Assign(value); }
        FSoftObjectSubPath(const FSoftObjectSubPath& other) { CopyFrom(other); }
        FSoftObjectSubPath(FSoftObjectSubPath&& other) noexcept : Data(other.Data), Num(other.Num), Max(other.Max)
        {
            other.Data = nullptr; other.Num = other.Max = 0;
        }
        FSoftObjectSubPath& operator=(const FSoftObjectSubPath& other)
        {
            if (this != &other) { Release(); CopyFrom(other); }
            return *this;
        }
        FSoftObjectSubPath& operator=(FSoftObjectSubPath&& other) noexcept
        {
            if (this != &other) {
                Release();
                Data = other.Data; Num = other.Num; Max = other.Max;
                other.Data = nullptr; other.Num = other.Max = 0;
            }
            return *this;
        }
        FSoftObjectSubPath& operator=(const RC::Unreal::FString& value) { Assign(value); return *this; }
        ~FSoftObjectSubPath() { Release(); }

        // True when the running engine stores the sub path as UTF-8.
        static bool IsUtf8();
        bool IsEmpty() const { return !Data || Num <= 1; }
        RC::StringType ToString() const;
        std::string ToUtf8() const;
        void Assign(const RC::Unreal::FString& value);
        void Reset() { Release(); }

    private:
        void Release();
        void CopyFrom(const FSoftObjectSubPath& other);
        void AssignBytes(const void* bytes, std::int32_t elements, std::size_t width);

        void* Data{};
        std::int32_t Num{};
        std::int32_t Max{};
    };
    static_assert(sizeof(FSoftObjectSubPath) == sizeof(RC::Unreal::FString), "SubPathString must match the engine's TArray layout");

    struct FSoftObjectPath
    {
    public:
        FSoftObjectPath() {};

        FSoftObjectPath(RC::StringViewType Path);

        FSoftObjectPath(RC::Unreal::FName InPackageName, RC::Unreal::FName InAssetName, RC::Unreal::FString InSubPathString)
        {
            SetPath(FTopLevelAssetPath(InPackageName, InAssetName), RC::Unreal::MoveTemp(InSubPathString));
        }

		FTopLevelAssetPath GetAssetPath() const
		{
			return AssetPath;
		}

		RC::Unreal::FString GetLongPackageName() const
		{
			RC::Unreal::FName PackageName = GetAssetPath().GetPackageName();
			return PackageName == RC::Unreal::NAME_None ? RC::Unreal::FString() : RC::Unreal::FString(PackageName.ToString().c_str());
		}

		RC::Unreal::FName GetLongPackageFName() const
		{
			return GetAssetPath().GetPackageName();
		}

		RC::Unreal::FString GetAssetName() const
		{
			RC::Unreal::FName AssetName = GetAssetPath().GetAssetName();
			return AssetName == RC::Unreal::NAME_None ? RC::Unreal::FString() : RC::Unreal::FString(AssetName.ToString().c_str());
		}

		RC::Unreal::FName GetAssetFName() const
		{
			return GetAssetPath().GetAssetName();
		}

		void SetPath(const FTopLevelAssetPath& InAssetPath, RC::Unreal::FString InSubPathString = RC::Unreal::FString());

		void Reset()
		{
			AssetPath.Reset();
			SubPathString.Reset();
		}

        FTopLevelAssetPath AssetPath;
		FSoftObjectSubPath SubPathString{};
    };
}
