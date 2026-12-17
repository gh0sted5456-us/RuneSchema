#pragma once
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

namespace DragonWilds::Spawns {
// Only the point's top-level actor property changed. The public document,
// persistence identity and AI variant structs continue to use AIClass.
inline void AssignAIClass(nlohmann::json& properties,const std::string& path,
                          bool hasSoftClassPtr,bool hasLegacyClass) {
    if(hasSoftClassPtr)properties["AIClassPtr"]=path;
    else if(hasLegacyClass)properties["AIClass"]=path;
    else throw std::runtime_error("AI spawn point exposes neither a soft AIClassPtr nor AIClass");
}
}
