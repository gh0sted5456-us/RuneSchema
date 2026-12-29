#pragma once
// Declarations read by the `containers` loader from mods/<Mod>/containers/*.json(c).
// Covers ContainerContentDataAsset (bulk liquid/fill container contents: water, compost, potions).
#include "Core/DataAssetDefinitions.h"

namespace PS::ContainerDefinitions {

namespace D = PS::DataAssetDefinitions;

struct NewContainer {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::string Name;
    std::optional<std::string> Description;
    std::optional<std::array<double, 4>> FillColor, BorderColor, IconTint, InventorySlotIconTint;
    std::optional<std::string> Icon, LargeIcon, InventorySlotIcon, LevelGaugeMaterial;
    std::optional<std::string> NoContainerNotificationTag;
    nlohmann::json Properties = nlohmann::json::object();
};

struct ContainerPatch {
    std::string Owner, Source, Path;
    std::optional<std::string> Name, Description;
    std::optional<std::array<double, 4>> FillColor, BorderColor, IconTint, InventorySlotIconTint;
    std::optional<std::string> Icon, LargeIcon, InventorySlotIcon, LevelGaugeMaterial;
    std::optional<std::string> NoContainerNotificationTag;
    nlohmann::json Properties = nlohmann::json::object();
};

struct Document {
    std::vector<NewContainer> NewContainers;
    std::vector<ContainerPatch> Containers;
};

inline std::string NewContainerPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Containers", "CONT_", id);
}

inline void ParseFields(const nlohmann::json& body, const std::string& label, auto& target) {
    target.Description = D::OptionalText(body, "Description", label, 1024);
    target.FillColor = D::OptionalColor(body, "FillColor", label, false);
    target.BorderColor = D::OptionalColor(body, "BorderColor", label, false);
    target.Icon = D::OptionalObjectPath(body, "Icon", label, true);
    target.LargeIcon = D::OptionalObjectPath(body, "LargeIcon", label, true);
    target.IconTint = D::OptionalColor(body, "IconTint", label, false);
    target.InventorySlotIcon = D::OptionalObjectPath(body, "InventorySlotIcon", label, true);
    target.InventorySlotIconTint = D::OptionalColor(body, "InventorySlotIconTint", label, false);
    target.LevelGaugeMaterial = D::OptionalObjectPath(body, "LevelGaugeMaterial", label, true);
    target.NoContainerNotificationTag = D::OptionalGameplayTag(body, "NoContainerNotificationTag", label, true);
    target.Properties = D::OptionalProperties(body, label);
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Containers document must be a JSON object");
    D::Keys(doc, {"NewContainers", "Containers"}, "Containers document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewContainers"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Containers.NewContainers must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Containers.NewContainers id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Containers.NewContainers." + id + " must be an object");
            const std::string label = "Containers.NewContainers." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "Name", "Description", "FillColor", "BorderColor",
                           "Icon", "LargeIcon", "IconTint", "InventorySlotIcon", "InventorySlotIconTint",
                           "LevelGaugeMaterial", "NoContainerNotificationTag", "Properties"}, label);
            NewContainer c;
            c.Owner = owner; c.Source = source; c.Id = id;
            c.Path = NewContainerPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "ContainerContent", "CONT", id, c.PersistenceID, c.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) c.Template = *tpl;
            c.Name = D::RequireText(body, "Name", label, 128);
            ParseFields(body, label, c);
            out.NewContainers.push_back(std::move(c));
        }
    }

    if (const auto it = doc.find("Containers"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Containers.Containers must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Containers.Containers key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Containers.Containers entry must be non-empty");
            const std::string label = "Containers.Containers['" + path + "']";
            D::Keys(body, {"Name", "Description", "FillColor", "BorderColor", "Icon", "LargeIcon", "IconTint",
                           "InventorySlotIcon", "InventorySlotIconTint", "LevelGaugeMaterial",
                           "NoContainerNotificationTag", "Properties"}, label);
            ContainerPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.Name = D::OptionalText(body, "Name", label, 128);
            ParseFields(body, label, p);
            out.Containers.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("Containers document must declare NewContainers or Containers");
    return out;
}

inline D::Registry<NewContainer>& NewContainerRegistry() { static D::Registry<NewContainer> r; return r; }
inline D::Registry<ContainerPatch>& ContainerPatchRegistry() { static D::Registry<ContainerPatch> r; return r; }
inline void ClearAll() { NewContainerRegistry().Clear(); ContainerPatchRegistry().Clear(); }

} // namespace PS::ContainerDefinitions
