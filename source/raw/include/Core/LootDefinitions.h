#pragma once
// Declarations read by the `loot` loader from mods/<Mod>/loot/*.json(c).
// Conflict-free additive merges for native LootDropTableRow, LootDropEnemyTableRow,
// LootItemSet, and LootItemSetRoll DataTables.
#include "Core/DataAssetDefinitions.h"

namespace PS::LootDefinitions {

namespace D = PS::DataAssetDefinitions;

struct SpawnableResourceSpec {
    std::string Item;                      // SpawnedItemData object path
    int MinAmount = 1;                     // MinimumDropAmount
    int MaxAmount = 1;                     // MaximumDropAmount
    double DropChance = 1.0;               // DropChance (0..1)
    bool OneInstancePerPlayer = false;     // bOneInstancePerPlayerOnlyVisibleToThem
    bool AutoAddToInventory = false;       // bAutoAddToInventory
    bool OnlyDamageInflictors = false;     // bOnlyForPlayersThatInflictedDamage

    nlohmann::json ToUnrealJson() const {
        return nlohmann::json{
            {"SpawnedItemData", Item},
            {"MinimumDropAmount", MinAmount},
            {"MaximumDropAmount", MaxAmount},
            {"DropChance", DropChance},
            {"bOneInstancePerPlayerOnlyVisibleToThem", OneInstancePerPlayer},
            {"bAutoAddToInventory", AutoAddToInventory},
            {"bOnlyForPlayersThatInflictedDamage", OnlyDamageInflictors}
        };
    }
};

struct GrantableRecipeSpec {
    std::string Recipe;                    // GrantedRecipe object path
    double DropChance = 1.0;
    bool OnlyDamageInflictors = false;

    nlohmann::json ToUnrealJson() const {
        return nlohmann::json{
            {"GrantedRecipe", Recipe},
            {"DropChance", DropChance},
            {"bOnlyForPlayersThatInflictedDamage", OnlyDamageInflictors}
        };
    }
};

struct RowHandleSpec {
    std::string DataTable;
    std::string RowName;

    nlohmann::json ToUnrealJson() const {
        return nlohmann::json{{"DataTable", DataTable}, {"RowName", RowName}};
    }
};

struct AdditionalItemSetSpec {
    RowHandleSpec LootItemSetHandle;
    double DropChance = 1.0;

    nlohmann::json ToUnrealJson() const {
        return nlohmann::json{
            {"LootItemSetHandle", LootItemSetHandle.ToUnrealJson()},
            {"DropChance", DropChance}
        };
    }
};

struct LootTableMerge {
    std::string Owner, Source, Table, Row;
    std::optional<double> DropChance;
    std::optional<std::vector<std::string>> Conditions; // DayTime, NightTime
    std::vector<SpawnableResourceSpec> AddResources;
    std::vector<GrantableRecipeSpec> AddRecipes;
};

struct EnemyPowerLevelTableMerge {
    int MinimumPowerLevel = 0;
    std::vector<RowHandleSpec> TableHandles;
};

struct EnemyLootMerge {
    std::string Owner, Source, Table, Row;
    std::vector<EnemyPowerLevelTableMerge> AddPowerLevelTables;
};

struct ItemSetMerge {
    std::string Owner, Source, Table, Row;
    std::vector<SpawnableResourceSpec> AddItems;
};

struct ItemSetRollMerge {
    std::string Owner, Source, Table, Row;
    std::vector<RowHandleSpec> AddGuaranteedItemSets;
    std::vector<SpawnableResourceSpec> AddGuaranteedStandaloneItems;
    std::vector<AdditionalItemSetSpec> AddAdditionalItemSets;
    std::optional<int> MinAdditionalSetRolls, MaxAdditionalSetRolls;
};

struct Document {
    std::vector<LootTableMerge> LootTables;
    std::vector<EnemyLootMerge> EnemyLoot;
    std::vector<ItemSetMerge> ItemSets;
    std::vector<ItemSetRollMerge> ItemSetRolls;
};

inline SpawnableResourceSpec ParseResource(const nlohmann::json& obj, const std::string& label) {
    if (!obj.is_object()) throw std::runtime_error(label + " must be an object");
    D::Keys(obj, {"Item", "MinAmount", "MaxAmount", "DropChance", "OneInstancePerPlayer", "AutoAddToInventory", "OnlyDamageInflictors"}, label);
    SpawnableResourceSpec r;
    r.Item = D::RequireObjectPath(obj, "Item", label);
    if (auto v = D::OptionalInt(obj, "MinAmount", 1, 100000, label)) r.MinAmount = *v;
    if (auto v = D::OptionalInt(obj, "MaxAmount", 1, 100000, label)) r.MaxAmount = *v;
    else r.MaxAmount = r.MinAmount;
    if (r.MaxAmount < r.MinAmount) throw std::runtime_error(label + ": MaxAmount must be >= MinAmount");
    if (auto v = D::OptionalNumber(obj, "DropChance", 0.0, 1.0, label)) r.DropChance = *v;
    if (auto v = D::OptionalBool(obj, "OneInstancePerPlayer", label)) r.OneInstancePerPlayer = *v;
    if (auto v = D::OptionalBool(obj, "AutoAddToInventory", label)) r.AutoAddToInventory = *v;
    if (auto v = D::OptionalBool(obj, "OnlyDamageInflictors", label)) r.OnlyDamageInflictors = *v;
    return r;
}

inline GrantableRecipeSpec ParseRecipe(const nlohmann::json& obj, const std::string& label) {
    if (!obj.is_object()) throw std::runtime_error(label + " must be an object");
    D::Keys(obj, {"Recipe", "DropChance", "OnlyDamageInflictors"}, label);
    GrantableRecipeSpec r;
    r.Recipe = D::RequireObjectPath(obj, "Recipe", label);
    if (auto v = D::OptionalNumber(obj, "DropChance", 0.0, 1.0, label)) r.DropChance = *v;
    if (auto v = D::OptionalBool(obj, "OnlyDamageInflictors", label)) r.OnlyDamageInflictors = *v;
    return r;
}

inline RowHandleSpec ParseHandle(const nlohmann::json& obj, const std::string& label) {
    if (!obj.is_object()) throw std::runtime_error(label + " must be an object");
    D::Keys(obj, {"DataTable", "RowName"}, label);
    RowHandleSpec h;
    h.DataTable = D::RequireObjectPath(obj, "DataTable", label);
    h.RowName = D::RequireText(obj, "RowName", label, 128);
    if (!D::RowToken(h.RowName)) throw std::runtime_error(label + ": RowName contains invalid characters");
    return h;
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Loot document must be a JSON object");
    D::Keys(doc, {"LootTables", "EnemyLoot", "ItemSets", "ItemSetRolls"}, "Loot document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("LootTables"); it != doc.end()) {
        if (!it->is_array() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Loot.LootTables must be a non-empty array (max 128)");
        hasAny = true;
        for (std::size_t i = 0; i < it->size(); ++i) {
            const auto& row = (*it)[i];
            const std::string label = "Loot.LootTables[" + std::to_string(i) + "]";
            if (!row.is_object()) throw std::runtime_error(label + " must be an object");
            D::Keys(row, {"Table", "Row", "DropChance", "Conditions", "AddResources", "AddRecipes"}, label);
            LootTableMerge m;
            m.Owner = owner; m.Source = source;
            m.Table = D::RequireObjectPath(row, "Table", label);
            m.Row = D::RequireText(row, "Row", label, 128);
            if (!D::RowToken(m.Row)) throw std::runtime_error(label + ": Row contains invalid characters");
            m.DropChance = D::OptionalNumber(row, "DropChance", 0.0, 1.0, label);
            if (const auto cit = row.find("Conditions"); cit != row.end()) {
                if (!cit->is_array() || cit->size() > 8) throw std::runtime_error(label + ": Conditions must be an array");
                std::vector<std::string> conds;
                for (const auto& c : *cit) {
                    if (!c.is_string()) throw std::runtime_error(label + ": Condition must be string");
                    const auto s = c.get<std::string>();
                    if (s != "DayTime" && s != "NightTime" && s != "ELootDropCondition::DayTime" && s != "ELootDropCondition::NightTime")
                        throw std::runtime_error(label + ": unknown ELootDropCondition '" + s + "'");
                    conds.push_back(s);
                }
                m.Conditions = std::move(conds);
            }
            if (const auto rit = row.find("AddResources"); rit != row.end()) {
                if (!rit->is_array() || rit->size() > 64) throw std::runtime_error(label + ": AddResources must be an array (max 64)");
                for (std::size_t j = 0; j < rit->size(); ++j)
                    m.AddResources.push_back(ParseResource((*rit)[j], label + ".AddResources[" + std::to_string(j) + "]"));
            }
            if (const auto rcit = row.find("AddRecipes"); rcit != row.end()) {
                if (!rcit->is_array() || rcit->size() > 64) throw std::runtime_error(label + ": AddRecipes must be an array (max 64)");
                for (std::size_t j = 0; j < rcit->size(); ++j)
                    m.AddRecipes.push_back(ParseRecipe((*rcit)[j], label + ".AddRecipes[" + std::to_string(j) + "]"));
            }
            if (!m.DropChance && !m.Conditions && m.AddResources.empty() && m.AddRecipes.empty())
                throw std::runtime_error(label + " must specify at least one change");
            out.LootTables.push_back(std::move(m));
        }
    }

    if (const auto it = doc.find("EnemyLoot"); it != doc.end()) {
        if (!it->is_array() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Loot.EnemyLoot must be a non-empty array");
        hasAny = true;
        for (std::size_t i = 0; i < it->size(); ++i) {
            const auto& row = (*it)[i];
            const std::string label = "Loot.EnemyLoot[" + std::to_string(i) + "]";
            if (!row.is_object()) throw std::runtime_error(label + " must be an object");
            D::Keys(row, {"Table", "Row", "AddPowerLevelTables"}, label);
            EnemyLootMerge m;
            m.Owner = owner; m.Source = source;
            m.Table = D::RequireObjectPath(row, "Table", label);
            m.Row = D::RequireText(row, "Row", label, 128);
            if (!D::RowToken(m.Row)) throw std::runtime_error(label + ": Row is invalid");
            const auto plit = row.find("AddPowerLevelTables");
            if (plit == row.end() || !plit->is_array() || plit->empty() || plit->size() > 32)
                throw std::runtime_error(label + ": AddPowerLevelTables must be a non-empty array");
            for (std::size_t j = 0; j < plit->size(); ++j) {
                const auto& pl = (*plit)[j];
                const std::string plLabel = label + ".AddPowerLevelTables[" + std::to_string(j) + "]";
                if (!pl.is_object()) throw std::runtime_error(plLabel + " must be an object");
                D::Keys(pl, {"MinimumPowerLevel", "TableHandles"}, plLabel);
                EnemyPowerLevelTableMerge plm;
                if (auto lvl = D::OptionalInt(pl, "MinimumPowerLevel", 0, 1000, plLabel)) plm.MinimumPowerLevel = *lvl;
                const auto thit = pl.find("TableHandles");
                if (thit == pl.end() || !thit->is_array() || thit->empty() || thit->size() > 32)
                    throw std::runtime_error(plLabel + ": TableHandles must be a non-empty array");
                for (std::size_t k = 0; k < thit->size(); ++k)
                    plm.TableHandles.push_back(ParseHandle((*thit)[k], plLabel + ".TableHandles[" + std::to_string(k) + "]"));
                m.AddPowerLevelTables.push_back(std::move(plm));
            }
            out.EnemyLoot.push_back(std::move(m));
        }
    }

    if (const auto it = doc.find("ItemSets"); it != doc.end()) {
        if (!it->is_array() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Loot.ItemSets must be a non-empty array");
        hasAny = true;
        for (std::size_t i = 0; i < it->size(); ++i) {
            const auto& row = (*it)[i];
            const std::string label = "Loot.ItemSets[" + std::to_string(i) + "]";
            if (!row.is_object()) throw std::runtime_error(label + " must be an object");
            D::Keys(row, {"Table", "Row", "AddItems"}, label);
            ItemSetMerge m;
            m.Owner = owner; m.Source = source;
            m.Table = D::RequireObjectPath(row, "Table", label);
            m.Row = D::RequireText(row, "Row", label, 128);
            if (!D::RowToken(m.Row)) throw std::runtime_error(label + ": Row is invalid");
            const auto ait = row.find("AddItems");
            if (ait == row.end() || !ait->is_array() || ait->empty() || ait->size() > 64)
                throw std::runtime_error(label + ": AddItems must be a non-empty array");
            for (std::size_t j = 0; j < ait->size(); ++j)
                m.AddItems.push_back(ParseResource((*ait)[j], label + ".AddItems[" + std::to_string(j) + "]"));
            out.ItemSets.push_back(std::move(m));
        }
    }

    if (const auto it = doc.find("ItemSetRolls"); it != doc.end()) {
        if (!it->is_array() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Loot.ItemSetRolls must be a non-empty array");
        hasAny = true;
        for (std::size_t i = 0; i < it->size(); ++i) {
            const auto& row = (*it)[i];
            const std::string label = "Loot.ItemSetRolls[" + std::to_string(i) + "]";
            if (!row.is_object()) throw std::runtime_error(label + " must be an object");
            D::Keys(row, {"Table", "Row", "AddGuaranteedItemSets", "AddGuaranteedStandaloneItems",
                          "AddAdditionalItemSets", "MinAdditionalSetRolls", "MaxAdditionalSetRolls"}, label);
            ItemSetRollMerge m;
            m.Owner = owner; m.Source = source;
            m.Table = D::RequireObjectPath(row, "Table", label);
            m.Row = D::RequireText(row, "Row", label, 128);
            if (!D::RowToken(m.Row)) throw std::runtime_error(label + ": Row is invalid");
            if (const auto g = row.find("AddGuaranteedItemSets"); g != row.end()) {
                if (!g->is_array() || g->size() > 64) throw std::runtime_error(label + ": AddGuaranteedItemSets must be an array");
                for (std::size_t j = 0; j < g->size(); ++j)
                    m.AddGuaranteedItemSets.push_back(ParseHandle((*g)[j], label + ".AddGuaranteedItemSets[" + std::to_string(j) + "]"));
            }
            if (const auto gs = row.find("AddGuaranteedStandaloneItems"); gs != row.end()) {
                if (!gs->is_array() || gs->size() > 64) throw std::runtime_error(label + ": AddGuaranteedStandaloneItems must be an array");
                for (std::size_t j = 0; j < gs->size(); ++j)
                    m.AddGuaranteedStandaloneItems.push_back(ParseResource((*gs)[j], label + ".AddGuaranteedStandaloneItems[" + std::to_string(j) + "]"));
            }
            if (const auto a = row.find("AddAdditionalItemSets"); a != row.end()) {
                if (!a->is_array() || a->size() > 64) throw std::runtime_error(label + ": AddAdditionalItemSets must be an array");
                for (std::size_t j = 0; j < a->size(); ++j) {
                    const auto& item = (*a)[j];
                    const std::string aLabel = label + ".AddAdditionalItemSets[" + std::to_string(j) + "]";
                    if (!item.is_object()) throw std::runtime_error(aLabel + " must be an object");
                    D::Keys(item, {"DataTable", "RowName", "DropChance"}, aLabel);
                    AdditionalItemSetSpec spec;
                    spec.LootItemSetHandle.DataTable = D::RequireObjectPath(item, "DataTable", aLabel);
                    spec.LootItemSetHandle.RowName = D::RequireText(item, "RowName", aLabel, 128);
                    if (auto ch = D::OptionalNumber(item, "DropChance", 0.0, 1.0, aLabel)) spec.DropChance = *ch;
                    m.AddAdditionalItemSets.push_back(std::move(spec));
                }
            }
            m.MinAdditionalSetRolls = D::OptionalInt(row, "MinAdditionalSetRolls", 0, 100, label);
            m.MaxAdditionalSetRolls = D::OptionalInt(row, "MaxAdditionalSetRolls", 0, 100, label);
            if (m.AddGuaranteedItemSets.empty() && m.AddGuaranteedStandaloneItems.empty()
                && m.AddAdditionalItemSets.empty() && !m.MinAdditionalSetRolls && !m.MaxAdditionalSetRolls)
                throw std::runtime_error(label + " must specify at least one change");
            out.ItemSetRolls.push_back(std::move(m));
        }
    }

    if (!hasAny) throw std::runtime_error("Loot document must declare at least one loot section");
    return out;
}

inline D::Registry<LootTableMerge>& LootTableRegistry() { static D::Registry<LootTableMerge> r; return r; }
inline D::Registry<EnemyLootMerge>& EnemyLootRegistry() { static D::Registry<EnemyLootMerge> r; return r; }
inline D::Registry<ItemSetMerge>& ItemSetRegistry() { static D::Registry<ItemSetMerge> r; return r; }
inline D::Registry<ItemSetRollMerge>& ItemSetRollRegistry() { static D::Registry<ItemSetRollMerge> r; return r; }

inline void ClearAll() {
    LootTableRegistry().Clear(); EnemyLootRegistry().Clear();
    ItemSetRegistry().Clear(); ItemSetRollRegistry().Clear();
}

} // namespace PS::LootDefinitions
