#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

int main(int argc, char** argv) {
    if (argc != 3) throw std::runtime_error("HumanNpc and NpcEquipment sources required");
    const auto read = [](const char* path) {
        std::ifstream file(path);
        if (!file) throw std::runtime_error("Source unavailable");
        return std::string(std::istreambuf_iterator<char>(file), {});
    };
    const auto human = read(argv[1]);
    const auto equipment = read(argv[2]);
    const auto require = [](bool value, const char* msg) {
        if (!value) throw std::runtime_error(msg);
    };

    const auto childVisible = human.find("ActorHelper::FunctionCall(child,TEXT(\"/Script/Engine.SceneComponent:SetVisibility\"))");
    const auto childUnhidden = human.find("ActorHelper::FunctionCall(child,TEXT(\"/Script/Engine.SceneComponent:SetHiddenInGame\"))");
    require(childVisible != human.npos && childUnhidden != human.npos,
        "Human NPC child actor component must enforce scene visibility and unhidden state");

    const auto previewInitUnhide = human.find(
        "ActorHelper::FunctionCall(preview,TEXT(\"/Script/Engine.Actor:SetActorHiddenInGame\"))");
    const auto customizationCall = human.find("ApplyFullCustomization");
    require(previewInitUnhide != human.npos && customizationCall != human.npos && previewInitUnhide < customizationCall,
        "Human NPC child preview must be unhidden before customization");

    const auto previewFinalUnhide = human.find(
        "ActorHelper::FunctionCall(preview,TEXT(\"/Script/Engine.Actor:SetActorHiddenInGame\"))",
        customizationCall);
    const auto hideAnchor = human.find("ActorHelper::FunctionCall hide(anchor,TEXT(\"/Script/Engine.SceneComponent:SetVisibility\"))");
    require(previewFinalUnhide != human.npos && hideAnchor != human.npos && previewFinalUnhide < hideAnchor,
        "Human NPC child preview must re-assert bHidden=false after customization/loadout before hiding anchor mesh");

    require(human.find("VisibilityBasedAnimTickOption") == human.npos,
        "Human NPC visibility must remain one-shot BP calls with zero forced off-screen tick");

    const auto loadoutRefresh = equipment.find("HandleCharacterLoadoutChanged");
    const auto refreshUnhide = equipment.find(
        "ActorHelper::FunctionCall(preview,TEXT(\"/Script/Engine.Actor:SetActorHiddenInGame\"))",
        loadoutRefresh);
    require(loadoutRefresh != equipment.npos && refreshUnhide != equipment.npos,
        "Human NPC equipment refresh must keep the child preview unhidden");
    return 0;
}
