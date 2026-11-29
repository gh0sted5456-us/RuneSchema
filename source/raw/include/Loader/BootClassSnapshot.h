#pragma once
#include "Loader/LoaderBootCache.h"
#include "SDK/WeakObjectHandle.h"
#include "SDK/Classes/Custom/UObjectGlobals.h"
#include <vector>

namespace DragonWilds {
// "Objects of class X right now", shared by the lookups inside one Scope.
// Open a Scope only around work that neither loads nor creates objects of the
// classes it asks for; every Scope starts empty and its results are dropped
// when the outermost Scope ends. Outside a Scope each lookup scans directly.
// Handles are weak, so an object collected inside the Scope is skipped.
class BootClassSnapshot {
public:
    class Scope {
    public:
        Scope() {if(Depth()++==0)Cache().Invalidate();}
        ~Scope() {if(--Depth()==0)Cache().Invalidate();}
        Scope(const Scope&)=delete;
        Scope& operator=(const Scope&)=delete;
    };

    static std::vector<RC::Unreal::UObject*> Objects(RC::Unreal::UClass* type) {
        std::vector<RC::Unreal::UObject*> live;
        if(!type)return live;
        if(Depth()==0) {
            RC::Unreal::TArray<RC::Unreal::UObject*> found;
            UECustom::UObjectGlobals::GetObjectsOfClass(type,found,true);
            live.reserve(static_cast<std::size_t>(found.Num()>0?found.Num():0));
            for(auto* object:found)live.push_back(object);
            return live;
        }
        const auto handles=Cache().Get(type,[&] {
            RC::Unreal::TArray<RC::Unreal::UObject*> found;
            UECustom::UObjectGlobals::GetObjectsOfClass(type,found,true);
            std::vector<PS::WeakObjectHandle> result;
            result.reserve(static_cast<std::size_t>(found.Num()>0?found.Num():0));
            for(auto* object:found)if(object)result.emplace_back(object);
            return result;
        });
        live.reserve(handles.size());
        for(const auto& handle:handles)if(auto* object=handle.Get())live.push_back(object);
        return live;
    }

    // Drop every cached class, e.g. after something inside a Scope loaded assets.
    static void Invalidate() {Cache().Invalidate();}
    static std::size_t Scans() {return Cache().Scans();}

private:
    // Game-thread startup work only; the depth is not shared between threads.
    static int& Depth() {static thread_local int depth=0;return depth;}
    static LoaderBootCache::Snapshot<RC::Unreal::UClass*,std::vector<PS::WeakObjectHandle>>& Cache() {
        static LoaderBootCache::Snapshot<RC::Unreal::UClass*,std::vector<PS::WeakObjectHandle>> cache;
        return cache;
    }
};
}
