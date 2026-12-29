#pragma once
// Declarations read by the `trees` loader from mods/<Mod>/trees/*.json(c).
// Covers TreeData, TreeGrowStagesDataAsset, and HeldTreeSeedData.
#include "Core/DataAssetDefinitions.h"

namespace PS::TreeDefinitions {

namespace D = PS::DataAssetDefinitions;

struct NewTree {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::optional<double> MaxInitialToppleForce;
    std::optional<std::string> FelledTreeActorClass, SplittableLogActorClass, NonSplittableLogActorClass, WholeTreeMesh;
    nlohmann::json Properties = nlohmann::json::object();
};

struct TreePatch {
    std::string Owner, Source, Path;
    std::optional<double> MaxInitialToppleForce;
    std::optional<std::string> FelledTreeActorClass, SplittableLogActorClass, NonSplittableLogActorClass, WholeTreeMesh;
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewTreeGrowth {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::optional<double> FullyGrownActorMinScale, FullyGrownActorMaxScale;
    std::optional<nlohmann::json> GrowStages;
    std::optional<nlohmann::json> FullyGrownActorClass;
    nlohmann::json Properties = nlohmann::json::object();
};

struct TreeGrowthPatch {
    std::string Owner, Source, Path;
    std::optional<double> FullyGrownActorMinScale, FullyGrownActorMaxScale;
    std::optional<nlohmann::json> GrowStages;
    std::optional<nlohmann::json> FullyGrownActorClass;
    nlohmann::json Properties = nlohmann::json::object();
};

struct TreeSeedBinding {
    std::string Owner, Source, Path;
    std::optional<std::string> TreeGrowStagesData;
    std::optional<std::vector<std::string>> ValidPlantingRegions;
};

struct Document {
    std::vector<NewTree> NewTrees;
    std::vector<TreePatch> Trees;
    std::vector<NewTreeGrowth> NewTreeGrowth;
    std::vector<TreeGrowthPatch> TreeGrowth;
    std::vector<TreeSeedBinding> TreeSeeds;
};

inline std::string NewTreePath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Trees", "TREE_", id);
}
inline std::string NewTreeGrowthPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Trees", "TREEGROW_", id);
}

inline void ParseTreeFields(const nlohmann::json& body, const std::string& label, auto& target) {
    target.MaxInitialToppleForce = D::OptionalNumber(body, "MaxInitialToppleForce", 0.0, 1e9, label);
    target.FelledTreeActorClass = D::OptionalObjectPath(body, "FelledTreeActorClass", label, true);
    target.SplittableLogActorClass = D::OptionalObjectPath(body, "SplittableLogActorClass", label, true);
    target.NonSplittableLogActorClass = D::OptionalObjectPath(body, "NonSplittableLogActorClass", label, true);
    target.WholeTreeMesh = D::OptionalObjectPath(body, "WholeTreeMesh", label, true);
    target.Properties = D::OptionalProperties(body, label);
}

inline void ParseGrowthFields(const nlohmann::json& body, const std::string& label, auto& target) {
    target.FullyGrownActorMinScale = D::OptionalNumber(body, "FullyGrownActorMinScale", 0.01, 100.0, label);
    target.FullyGrownActorMaxScale = D::OptionalNumber(body, "FullyGrownActorMaxScale", 0.01, 100.0, label);
    if (const auto it = body.find("GrowStages"); it != body.end()) {
        if (!it->is_array() || it->size() > 32) throw std::runtime_error(label + ": GrowStages must be an array (max 32)");
        target.GrowStages = *it;
    }
    if (const auto it = body.find("FullyGrownActorClass"); it != body.end()) {
        if (!it->is_object()) throw std::runtime_error(label + ": FullyGrownActorClass must be an object");
        target.FullyGrownActorClass = *it;
    }
    target.Properties = D::OptionalProperties(body, label);
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Trees document must be a JSON object");
    D::Keys(doc, {"NewTrees", "Trees", "NewTreeGrowth", "TreeGrowth", "TreeSeeds"}, "Trees document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewTrees"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Trees.NewTrees must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Trees.NewTrees id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Trees.NewTrees." + id + " must be an object");
            const std::string label = "Trees.NewTrees." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "MaxInitialToppleForce",
                           "FelledTreeActorClass", "SplittableLogActorClass", "NonSplittableLogActorClass",
                           "WholeTreeMesh", "Properties"}, label);
            NewTree t;
            t.Owner = owner; t.Source = source; t.Id = id;
            t.Path = NewTreePath(owner, id);
            D::ParseIdentityOverrides(body, owner, "TreeData", "TREE", id, t.PersistenceID, t.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) t.Template = *tpl;
            ParseTreeFields(body, label, t);
            out.NewTrees.push_back(std::move(t));
        }
    }

    if (const auto it = doc.find("Trees"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Trees.Trees must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Trees.Trees key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Trees.Trees entry must be non-empty");
            const std::string label = "Trees.Trees['" + path + "']";
            D::Keys(body, {"MaxInitialToppleForce", "FelledTreeActorClass", "SplittableLogActorClass",
                           "NonSplittableLogActorClass", "WholeTreeMesh", "Properties"}, label);
            TreePatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            ParseTreeFields(body, label, p);
            out.Trees.push_back(std::move(p));
        }
    }

    if (const auto it = doc.find("NewTreeGrowth"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Trees.NewTreeGrowth must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Trees.NewTreeGrowth id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Trees.NewTreeGrowth." + id + " must be an object");
            const std::string label = "Trees.NewTreeGrowth." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "FullyGrownActorMinScale",
                           "FullyGrownActorMaxScale", "GrowStages", "FullyGrownActorClass", "Properties"}, label);
            NewTreeGrowth g;
            g.Owner = owner; g.Source = source; g.Id = id;
            g.Path = NewTreeGrowthPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "TreeGrowth", "TREEGROW", id, g.PersistenceID, g.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) g.Template = *tpl;
            ParseGrowthFields(body, label, g);
            out.NewTreeGrowth.push_back(std::move(g));
        }
    }

    if (const auto it = doc.find("TreeGrowth"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Trees.TreeGrowth must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Trees.TreeGrowth key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Trees.TreeGrowth entry must be non-empty");
            const std::string label = "Trees.TreeGrowth['" + path + "']";
            D::Keys(body, {"FullyGrownActorMinScale", "FullyGrownActorMaxScale", "GrowStages", "FullyGrownActorClass", "Properties"}, label);
            TreeGrowthPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            ParseGrowthFields(body, label, p);
            out.TreeGrowth.push_back(std::move(p));
        }
    }

    if (const auto it = doc.find("TreeSeeds"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Trees.TreeSeeds must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Trees.TreeSeeds key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Trees.TreeSeeds entry must be a non-empty object");
            const std::string label = "Trees.TreeSeeds['" + path + "']";
            D::Keys(body, {"TreeGrowStagesData", "ValidPlantingRegions"}, label);
            TreeSeedBinding sb;
            sb.Owner = owner; sb.Source = source; sb.Path = path;
            sb.TreeGrowStagesData = D::OptionalObjectPath(body, "TreeGrowStagesData", label);
            sb.ValidPlantingRegions = D::OptionalTagList(body, "ValidPlantingRegions", label, 64);
            if (!sb.TreeGrowStagesData && !sb.ValidPlantingRegions)
                throw std::runtime_error(label + " must set TreeGrowStagesData or ValidPlantingRegions");
            out.TreeSeeds.push_back(std::move(sb));
        }
    }

    if (!hasAny) throw std::runtime_error("Trees document must declare at least one section");
    return out;
}

inline D::Registry<NewTree>& NewTreeRegistry() { static D::Registry<NewTree> r; return r; }
inline D::Registry<TreePatch>& TreePatchRegistry() { static D::Registry<TreePatch> r; return r; }
inline D::Registry<NewTreeGrowth>& NewTreeGrowthRegistry() { static D::Registry<NewTreeGrowth> r; return r; }
inline D::Registry<TreeGrowthPatch>& TreeGrowthPatchRegistry() { static D::Registry<TreeGrowthPatch> r; return r; }
inline D::Registry<TreeSeedBinding>& TreeSeedRegistry() { static D::Registry<TreeSeedBinding> r; return r; }

inline void ClearAll() {
    NewTreeRegistry().Clear(); TreePatchRegistry().Clear();
    NewTreeGrowthRegistry().Clear(); TreeGrowthPatchRegistry().Clear();
    TreeSeedRegistry().Clear();
}

} // namespace PS::TreeDefinitions
