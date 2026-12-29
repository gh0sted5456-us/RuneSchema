#pragma once
// Declarations read by the `farming` loader from mods/<Mod>/farming/*.json(c).
// Covers FarmPlantDataAsset, FarmPlantStageData, FarmCompostData, FarmWaterData,
// SeedHeldEquipmentData, and CompostChargeData.
#include "Core/DataAssetDefinitions.h"

namespace PS::FarmingDefinitions {

namespace D = PS::DataAssetDefinitions;

struct NewPlant {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::string DisplayName;
    std::optional<double> Tier;
    std::optional<std::vector<std::string>> Stages;
    std::optional<std::vector<std::string>> StageDisplayTexts;
    std::optional<int> BaseYield;
    std::optional<double> DiseaseChance;
    std::optional<double> DiseaseChanceNotPreferred;
    std::optional<std::string> HarvestableItem;
    std::optional<nlohmann::json> SeedDropPerHarvestableItem;
    std::optional<std::string> HarvestVFX, HarvestSFX;
    std::optional<std::vector<std::string>> PlantableIn;
    std::optional<bool> IsBerryBush;
    std::optional<double> HarvestXpFactor;
    nlohmann::json Properties = nlohmann::json::object();
};

struct PlantPatch {
    std::string Owner, Source, Path;
    std::optional<std::string> DisplayName;
    std::optional<double> Tier;
    std::optional<std::vector<std::string>> Stages;
    std::optional<std::vector<std::string>> StageDisplayTexts;
    std::optional<int> BaseYield;
    std::optional<double> DiseaseChance;
    std::optional<double> DiseaseChanceNotPreferred;
    std::optional<std::string> HarvestableItem;
    std::optional<nlohmann::json> SeedDropPerHarvestableItem;
    std::optional<std::string> HarvestVFX, HarvestSFX;
    std::optional<std::vector<std::string>> PlantableIn;
    std::optional<bool> IsBerryBush;
    std::optional<double> HarvestXpFactor;
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewStage {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::optional<double> CyclesToGrow, CyclesToGrowNotPreferred;
    std::optional<double> DiseaseChance, DiseaseChanceNotPreferred;
    std::optional<std::string> MeshBase;
    nlohmann::json Properties = nlohmann::json::object();
};

struct StagePatch {
    std::string Owner, Source, Path;
    std::optional<double> CyclesToGrow, CyclesToGrowNotPreferred;
    std::optional<double> DiseaseChance, DiseaseChanceNotPreferred;
    std::optional<std::string> MeshBase;
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewTreatment {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    bool IsWater = false; // false = FarmCompostData, true = FarmWaterData
    std::optional<double> DiseaseChance, YieldMultiplier;
    std::optional<std::string> VFX, SFX, StatusText, Material, Icon;
    nlohmann::json Properties = nlohmann::json::object();
};

struct TreatmentPatch {
    std::string Owner, Source, Path;
    bool IsWater = false;
    std::optional<double> DiseaseChance, YieldMultiplier;
    std::optional<std::string> VFX, SFX, StatusText, Material, Icon;
    nlohmann::json Properties = nlohmann::json::object();
};

struct SeedBinding {
    std::string Owner, Source, Path;
    std::string FarmPlantData;
};

struct CompostChargeBinding {
    std::string Owner, Source, Path;
    int CompostLevel = 0;
};

struct Document {
    std::vector<NewPlant> NewPlants;
    std::vector<PlantPatch> Plants;
    std::vector<NewStage> NewStages;
    std::vector<StagePatch> Stages;
    std::vector<NewTreatment> NewCompost;
    std::vector<TreatmentPatch> Compost;
    std::vector<NewTreatment> NewWater;
    std::vector<TreatmentPatch> Water;
    std::vector<SeedBinding> Seeds;
    std::vector<CompostChargeBinding> CompostCharges;
};

inline std::string NewPlantPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Farming", "PLANT_", id);
}
inline std::string NewStagePath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Farming", "STAGE_", id);
}
inline std::string NewCompostPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Farming", "COMPOST_", id);
}
inline std::string NewWaterPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Farming", "WATER_", id);
}

inline void ParsePlantFields(const nlohmann::json& body, const std::string& label, auto& target) {
    target.Tier = D::OptionalNumber(body, "Tier", 0.0, 1000.0, label);
    target.Stages = D::OptionalPathList(body, "Stages", label, 32);
    if (const auto it = body.find("StageDisplayTexts"); it != body.end()) {
        if (!it->is_array() || it->size() > 32) throw std::runtime_error(label + ": StageDisplayTexts must be an array of at most 32 strings");
        std::vector<std::string> texts;
        for (const auto& s : *it) {
            if (!s.is_string() || s.get_ref<const std::string&>().size() > 256)
                throw std::runtime_error(label + ": StageDisplayTexts entries must be strings <= 256 chars");
            texts.push_back(s.get<std::string>());
        }
        target.StageDisplayTexts = std::move(texts);
    }
    target.BaseYield = D::OptionalInt(body, "BaseYield", 0, 100000, label);
    target.DiseaseChance = D::OptionalNumber(body, "DiseaseChance", 0.0, 100.0, label);
    target.DiseaseChanceNotPreferred = D::OptionalNumber(body, "DiseaseChanceNotPreferred", 0.0, 100.0, label);
    target.HarvestableItem = D::OptionalObjectPath(body, "HarvestableItem", label);
    if (const auto it = body.find("SeedDropPerHarvestableItem"); it != body.end()) {
        if (!it->is_object()) throw std::runtime_error(label + ": SeedDropPerHarvestableItem must be an object");
        target.SeedDropPerHarvestableItem = *it;
    }
    target.HarvestVFX = D::OptionalObjectPath(body, "HarvestVFX", label, true);
    target.HarvestSFX = D::OptionalObjectPath(body, "HarvestSFX", label, true);
    target.PlantableIn = D::OptionalTagList(body, "PlantableIn", label, 64);
    target.IsBerryBush = D::OptionalBool(body, "IsBerryBush", label);
    target.HarvestXpFactor = D::OptionalNumber(body, "HarvestXpFactor", 0.0, 1000.0, label);
    target.Properties = D::OptionalProperties(body, label);
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Farming document must be a JSON object");
    D::Keys(doc, {"NewPlants", "Plants", "NewStages", "Stages", "NewCompost", "Compost", "NewWater", "Water", "Seeds", "CompostCharges"}, "Farming document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewPlants"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Farming.NewPlants must be a non-empty object (max 128)");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Farming.NewPlants id '" + id + "' must be alphanumeric/underscore");
            if (!body.is_object()) throw std::runtime_error("Farming.NewPlants." + id + " must be an object");
            const std::string label = "Farming.NewPlants." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "DisplayName", "Tier", "Stages", "StageDisplayTexts",
                           "BaseYield", "DiseaseChance", "DiseaseChanceNotPreferred", "HarvestableItem",
                           "SeedDropPerHarvestableItem", "HarvestVFX", "HarvestSFX", "PlantableIn", "IsBerryBush",
                           "HarvestXpFactor", "Properties"}, label);
            NewPlant item;
            item.Owner = owner; item.Source = source; item.Id = id;
            item.Path = NewPlantPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "FarmPlant", "PLANT", id, item.PersistenceID, item.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) item.Template = *tpl;
            item.DisplayName = D::RequireText(body, "DisplayName", label, 128);
            ParsePlantFields(body, label, item);
            out.NewPlants.push_back(std::move(item));
        }
    }

    if (const auto it = doc.find("Plants"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Farming.Plants must be a non-empty object (max 128)");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Farming.Plants key '" + path + "' must be a valid object path");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Farming.Plants['" + path + "'] must be a non-empty object");
            const std::string label = "Farming.Plants['" + path + "']";
            D::Keys(body, {"DisplayName", "Tier", "Stages", "StageDisplayTexts", "BaseYield", "DiseaseChance",
                           "DiseaseChanceNotPreferred", "HarvestableItem", "SeedDropPerHarvestableItem",
                           "HarvestVFX", "HarvestSFX", "PlantableIn", "IsBerryBush", "HarvestXpFactor", "Properties"}, label);
            PlantPatch patch;
            patch.Owner = owner; patch.Source = source; patch.Path = path;
            patch.DisplayName = D::OptionalText(body, "DisplayName", label, 128);
            ParsePlantFields(body, label, patch);
            out.Plants.push_back(std::move(patch));
        }
    }

    if (const auto it = doc.find("NewStages"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Farming.NewStages must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Farming.NewStages id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Farming.NewStages." + id + " must be an object");
            const std::string label = "Farming.NewStages." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "CyclesToGrow", "CyclesToGrowNotPreferred",
                           "DiseaseChance", "DiseaseChanceNotPreferred", "MeshBase", "Properties"}, label);
            NewStage st;
            st.Owner = owner; st.Source = source; st.Id = id;
            st.Path = NewStagePath(owner, id);
            D::ParseIdentityOverrides(body, owner, "FarmStage", "STAGE", id, st.PersistenceID, st.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) st.Template = *tpl;
            st.CyclesToGrow = D::OptionalNumber(body, "CyclesToGrow", 0.0, 100000.0, label);
            st.CyclesToGrowNotPreferred = D::OptionalNumber(body, "CyclesToGrowNotPreferred", 0.0, 100000.0, label);
            st.DiseaseChance = D::OptionalNumber(body, "DiseaseChance", 0.0, 100.0, label);
            st.DiseaseChanceNotPreferred = D::OptionalNumber(body, "DiseaseChanceNotPreferred", 0.0, 100.0, label);
            st.MeshBase = D::OptionalObjectPath(body, "MeshBase", label, true);
            st.Properties = D::OptionalProperties(body, label);
            out.NewStages.push_back(std::move(st));
        }
    }

    if (const auto it = doc.find("Stages"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Farming.Stages must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Farming.Stages key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Farming.Stages entry must be a non-empty object");
            const std::string label = "Farming.Stages['" + path + "']";
            D::Keys(body, {"CyclesToGrow", "CyclesToGrowNotPreferred", "DiseaseChance", "DiseaseChanceNotPreferred", "MeshBase", "Properties"}, label);
            StagePatch patch;
            patch.Owner = owner; patch.Source = source; patch.Path = path;
            patch.CyclesToGrow = D::OptionalNumber(body, "CyclesToGrow", 0.0, 100000.0, label);
            patch.CyclesToGrowNotPreferred = D::OptionalNumber(body, "CyclesToGrowNotPreferred", 0.0, 100000.0, label);
            patch.DiseaseChance = D::OptionalNumber(body, "DiseaseChance", 0.0, 100.0, label);
            patch.DiseaseChanceNotPreferred = D::OptionalNumber(body, "DiseaseChanceNotPreferred", 0.0, 100.0, label);
            patch.MeshBase = D::OptionalObjectPath(body, "MeshBase", label, true);
            patch.Properties = D::OptionalProperties(body, label);
            out.Stages.push_back(std::move(patch));
        }
    }

    const auto parseNewTreatment = [&](const char* key, bool isWater, std::vector<NewTreatment>& dest) {
        const auto it = doc.find(key);
        if (it == doc.end()) return;
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error(std::string("Farming.") + key + " must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error(std::string("Farming.") + key + " id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error(std::string("Farming.") + key + "." + id + " must be an object");
            const std::string label = std::string("Farming.") + key + "." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "DiseaseChance", "YieldMultiplier",
                           "VFX", "SFX", "StatusText", "Material", "Icon", "Properties"}, label);
            NewTreatment t;
            t.Owner = owner; t.Source = source; t.Id = id; t.IsWater = isWater;
            t.Path = isWater ? NewWaterPath(owner, id) : NewCompostPath(owner, id);
            D::ParseIdentityOverrides(body, owner, isWater ? "FarmWater" : "FarmCompost", isWater ? "WATER" : "COMPOST", id, t.PersistenceID, t.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) t.Template = *tpl;
            t.DiseaseChance = D::OptionalNumber(body, "DiseaseChance", -100.0, 100.0, label);
            t.YieldMultiplier = D::OptionalNumber(body, "YieldMultiplier", 0.0, 100.0, label);
            t.VFX = D::OptionalObjectPath(body, "VFX", label, true);
            t.SFX = D::OptionalObjectPath(body, "SFX", label, true);
            t.StatusText = D::OptionalText(body, "StatusText", label, 256);
            t.Material = D::OptionalObjectPath(body, "Material", label, true);
            t.Icon = D::OptionalObjectPath(body, "Icon", label, true);
            t.Properties = D::OptionalProperties(body, label);
            dest.push_back(std::move(t));
        }
    };
    const auto parsePatchTreatment = [&](const char* key, bool isWater, std::vector<TreatmentPatch>& dest) {
        const auto it = doc.find(key);
        if (it == doc.end()) return;
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error(std::string("Farming.") + key + " must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error(std::string("Farming.") + key + " key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error(std::string("Farming.") + key + " entry must be non-empty");
            const std::string label = std::string("Farming.") + key + "['" + path + "']";
            D::Keys(body, {"DiseaseChance", "YieldMultiplier", "VFX", "SFX", "StatusText", "Material", "Icon", "Properties"}, label);
            TreatmentPatch p;
            p.Owner = owner; p.Source = source; p.Path = path; p.IsWater = isWater;
            p.DiseaseChance = D::OptionalNumber(body, "DiseaseChance", -100.0, 100.0, label);
            p.YieldMultiplier = D::OptionalNumber(body, "YieldMultiplier", 0.0, 100.0, label);
            p.VFX = D::OptionalObjectPath(body, "VFX", label, true);
            p.SFX = D::OptionalObjectPath(body, "SFX", label, true);
            p.StatusText = D::OptionalText(body, "StatusText", label, 256);
            p.Material = D::OptionalObjectPath(body, "Material", label, true);
            p.Icon = D::OptionalObjectPath(body, "Icon", label, true);
            p.Properties = D::OptionalProperties(body, label);
            dest.push_back(std::move(p));
        }
    };
    parseNewTreatment("NewCompost", false, out.NewCompost);
    parsePatchTreatment("Compost", false, out.Compost);
    parseNewTreatment("NewWater", true, out.NewWater);
    parsePatchTreatment("Water", true, out.Water);

    if (const auto it = doc.find("Seeds"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Farming.Seeds must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Farming.Seeds key '" + path + "' is invalid");
            const std::string label = "Farming.Seeds['" + path + "']";
            SeedBinding sb{owner, source, path, {}};
            if (body.is_string()) {
                if (!D::ObjectPath(body.get_ref<const std::string&>()))
                    throw std::runtime_error(label + " must be a valid FarmPlantDataAsset object path");
                sb.FarmPlantData = body.get<std::string>();
            } else if (body.is_object()) {
                D::Keys(body, {"FarmPlantData"}, label);
                sb.FarmPlantData = D::RequireObjectPath(body, "FarmPlantData", label);
            } else {
                throw std::runtime_error(label + " must be an object or plant path string");
            }
            out.Seeds.push_back(std::move(sb));
        }
    }

    if (const auto it = doc.find("CompostCharges"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Farming.CompostCharges must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Farming.CompostCharges key '" + path + "' is invalid");
            const std::string label = "Farming.CompostCharges['" + path + "']";
            CompostChargeBinding cb{owner, source, path, 0};
            if (body.is_number_integer()) {
                const auto v = body.get<std::int64_t>();
                if (v < 0 || v > 100) throw std::runtime_error(label + " level must be 0..100");
                cb.CompostLevel = static_cast<int>(v);
            } else if (body.is_object()) {
                D::Keys(body, {"CompostLevel"}, label);
                auto lvl = D::OptionalInt(body, "CompostLevel", 0, 100, label);
                if (!lvl) throw std::runtime_error(label + ": CompostLevel is required");
                cb.CompostLevel = *lvl;
            } else {
                throw std::runtime_error(label + " must be an integer or {CompostLevel}");
            }
            out.CompostCharges.push_back(std::move(cb));
        }
    }

    if (!hasAny) throw std::runtime_error("Farming document must declare at least one farming section");
    return out;
}

inline D::Registry<NewPlant>& NewPlantRegistry() { static D::Registry<NewPlant> r; return r; }
inline D::Registry<PlantPatch>& PlantPatchRegistry() { static D::Registry<PlantPatch> r; return r; }
inline D::Registry<NewStage>& NewStageRegistry() { static D::Registry<NewStage> r; return r; }
inline D::Registry<StagePatch>& StagePatchRegistry() { static D::Registry<StagePatch> r; return r; }
inline D::Registry<NewTreatment>& NewTreatmentRegistry() { static D::Registry<NewTreatment> r; return r; }
inline D::Registry<TreatmentPatch>& TreatmentPatchRegistry() { static D::Registry<TreatmentPatch> r; return r; }
inline D::Registry<SeedBinding>& SeedBindingRegistry() { static D::Registry<SeedBinding> r; return r; }
inline D::Registry<CompostChargeBinding>& CompostChargeRegistry() { static D::Registry<CompostChargeBinding> r; return r; }

inline void ClearAll() {
    NewPlantRegistry().Clear(); PlantPatchRegistry().Clear();
    NewStageRegistry().Clear(); StagePatchRegistry().Clear();
    NewTreatmentRegistry().Clear(); TreatmentPatchRegistry().Clear();
    SeedBindingRegistry().Clear(); CompostChargeRegistry().Clear();
}

} // namespace PS::FarmingDefinitions
