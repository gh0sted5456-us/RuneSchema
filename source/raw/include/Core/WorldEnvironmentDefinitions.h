#pragma once
// Declarations read by the `weather`, `difficulty`, `notifications`, and `hooks` loaders:
// - mods/<Mod>/weather/*.json(c)       -> DynamicWeatherProfile, DynamicRegionalWeather, StaticRegionalWeather
// - mods/<Mod>/difficulty/*.json(c)    -> DifficultySettingData
// - mods/<Mod>/notifications/*.json(c) -> FTUENotificationData, FixedTextNotificationData
// - mods/<Mod>/hooks/*.json(c)         -> PlayerHook (and subclasses), WorldHook
#include "Core/DataAssetDefinitions.h"

namespace PS::WeatherDefinitions {

namespace D = PS::DataAssetDefinitions;

struct WeatherEntrySpec {
    int WeightedProbability = 10;
    std::string WeatherType = "Sunny"; // EWeatherType
    std::optional<double> MinActiveMinutes, MaxActiveMinutes;
    std::optional<bool> ConstrainStartTime;
    std::optional<double> MinTimeOfDay, MaxTimeOfDay;
    std::optional<int> MinWeatherDayNum;
};

struct NewWeatherProfile {
    std::string Owner, Source, Id, Path, Template;
    std::vector<WeatherEntrySpec> Entries;
    nlohmann::json Properties = nlohmann::json::object();
};

struct WeatherProfilePatch {
    std::string Owner, Source, Path;
    std::optional<std::vector<WeatherEntrySpec>> ReplaceEntries;
    std::vector<WeatherEntrySpec> AddEntries;
    nlohmann::json Properties = nlohmann::json::object();
};

struct RegionalWeatherPatch {
    std::string Owner, Source, Path;
    std::optional<std::string> WeatherProfile, AlternativeWeatherProfile, WeatherType;
    std::optional<double> DailyChanceOfAlternative;
    std::optional<int> MinDayForAlternative;
    nlohmann::json Properties = nlohmann::json::object();
};

struct Document {
    std::vector<NewWeatherProfile> NewProfiles;
    std::vector<WeatherProfilePatch> Profiles;
    std::vector<RegionalWeatherPatch> RegionalWeather;
};

inline std::string NewProfilePath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Weather", "WEATHER_", id);
}

inline bool ValidWeatherType(const std::string& v) {
    static constexpr std::array<const char*, 10> Valid{
        "Default", "Sunny", "Rain_Light", "Rain_Heavy", "Rain_Storm",
        "Rain_LightningStorm", "Fog", "Cloudy", "Velgar_BossFight", "Sandstorm"};
    for (const auto* w : Valid) if (v == w || v == std::string("EWeatherType::") + w) return true;
    return false;
}

inline WeatherEntrySpec ParseEntry(const nlohmann::json& obj, const std::string& label) {
    if (!obj.is_object()) throw std::runtime_error(label + " must be an object");
    D::Keys(obj, {"WeightedProbability", "WeatherType", "MinActiveMinutes", "MaxActiveMinutes",
                  "ConstrainStartTime", "MinTimeOfDay", "MaxTimeOfDay", "MinWeatherDayNum"}, label);
    WeatherEntrySpec e;
    if (auto w = D::OptionalInt(obj, "WeightedProbability", 0, 100000, label)) e.WeightedProbability = *w;
    if (auto t = D::OptionalText(obj, "WeatherType", label, 64)) {
        if (!ValidWeatherType(*t)) throw std::runtime_error(label + ": unknown EWeatherType '" + *t + "'");
        e.WeatherType = *t;
    } else {
        throw std::runtime_error(label + ": WeatherType is required");
    }
    e.MinActiveMinutes = D::OptionalNumber(obj, "MinActiveMinutes", 0.0, 100000.0, label);
    e.MaxActiveMinutes = D::OptionalNumber(obj, "MaxActiveMinutes", 0.0, 100000.0, label);
    e.ConstrainStartTime = D::OptionalBool(obj, "ConstrainStartTime", label);
    e.MinTimeOfDay = D::OptionalNumber(obj, "MinTimeOfDay", 0.0, 24.0, label);
    e.MaxTimeOfDay = D::OptionalNumber(obj, "MaxTimeOfDay", 0.0, 24.0, label);
    e.MinWeatherDayNum = D::OptionalInt(obj, "MinWeatherDayNum", 0, 100000, label);
    return e;
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Weather document must be a JSON object");
    D::Keys(doc, {"NewProfiles", "Profiles", "RegionalWeather"}, "Weather document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewProfiles"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Weather.NewProfiles must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Weather.NewProfiles id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Weather.NewProfiles." + id + " must be an object");
            const std::string label = "Weather.NewProfiles." + id;
            D::Keys(body, {"Template", "Entries", "Properties"}, label);
            NewWeatherProfile p;
            p.Owner = owner; p.Source = source; p.Id = id;
            p.Path = NewProfilePath(owner, id);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) p.Template = *tpl;
            if (const auto eit = body.find("Entries"); eit != body.end()) {
                if (!eit->is_array() || eit->empty() || eit->size() > 64)
                    throw std::runtime_error(label + ": Entries must be a non-empty array (max 64)");
                for (std::size_t i = 0; i < eit->size(); ++i)
                    p.Entries.push_back(ParseEntry((*eit)[i], label + ".Entries[" + std::to_string(i) + "]"));
            }
            p.Properties = D::OptionalProperties(body, label);
            if (p.Template.empty() && p.Entries.empty())
                throw std::runtime_error(label + " requires Template or Entries");
            out.NewProfiles.push_back(std::move(p));
        }
    }

    if (const auto it = doc.find("Profiles"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Weather.Profiles must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Weather.Profiles key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Weather.Profiles entry must be non-empty");
            const std::string label = "Weather.Profiles['" + path + "']";
            D::Keys(body, {"Entries", "AddEntries", "Properties"}, label);
            WeatherProfilePatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            if (const auto eit = body.find("Entries"); eit != body.end()) {
                if (!eit->is_array() || eit->size() > 64) throw std::runtime_error(label + ": Entries must be an array");
                std::vector<WeatherEntrySpec> list;
                for (std::size_t i = 0; i < eit->size(); ++i)
                    list.push_back(ParseEntry((*eit)[i], label + ".Entries[" + std::to_string(i) + "]"));
                p.ReplaceEntries = std::move(list);
            }
            if (const auto ait = body.find("AddEntries"); ait != body.end()) {
                if (!ait->is_array() || ait->size() > 64) throw std::runtime_error(label + ": AddEntries must be an array");
                for (std::size_t i = 0; i < ait->size(); ++i)
                    p.AddEntries.push_back(ParseEntry((*ait)[i], label + ".AddEntries[" + std::to_string(i) + "]"));
            }
            p.Properties = D::OptionalProperties(body, label);
            out.Profiles.push_back(std::move(p));
        }
    }

    if (const auto it = doc.find("RegionalWeather"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Weather.RegionalWeather must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Weather.RegionalWeather key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Weather.RegionalWeather entry must be non-empty");
            const std::string label = "Weather.RegionalWeather['" + path + "']";
            D::Keys(body, {"WeatherProfile", "AlternativeWeatherProfile", "DailyChanceOfAlternative",
                           "MinDayForAlternative", "WeatherType", "Properties"}, label);
            RegionalWeatherPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.WeatherProfile = D::OptionalObjectPath(body, "WeatherProfile", label, true);
            p.AlternativeWeatherProfile = D::OptionalObjectPath(body, "AlternativeWeatherProfile", label, true);
            p.DailyChanceOfAlternative = D::OptionalNumber(body, "DailyChanceOfAlternative", 0.0, 1.0, label);
            p.MinDayForAlternative = D::OptionalInt(body, "MinDayForAlternative", 0, 100000, label);
            if (auto wt = D::OptionalText(body, "WeatherType", label, 64)) {
                if (!ValidWeatherType(*wt)) throw std::runtime_error(label + ": unknown EWeatherType '" + *wt + "'");
                p.WeatherType = *wt;
            }
            p.Properties = D::OptionalProperties(body, label);
            out.RegionalWeather.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("Weather document must declare NewProfiles, Profiles, or RegionalWeather");
    return out;
}

inline D::Registry<NewWeatherProfile>& NewProfileRegistry() { static D::Registry<NewWeatherProfile> r; return r; }
inline D::Registry<WeatherProfilePatch>& ProfilePatchRegistry() { static D::Registry<WeatherProfilePatch> r; return r; }
inline D::Registry<RegionalWeatherPatch>& RegionalWeatherRegistry() { static D::Registry<RegionalWeatherPatch> r; return r; }
inline void ClearAll() { NewProfileRegistry().Clear(); ProfilePatchRegistry().Clear(); RegionalWeatherRegistry().Clear(); }

} // namespace PS::WeatherDefinitions

namespace PS::DifficultyDefinitions {

namespace D = PS::DataAssetDefinitions;

struct SliderSpec {
    std::optional<double> MinValue, MaxValue;
    std::optional<int> GamepadSteps, DecimalPlaces;
    std::optional<std::string> Postfix;
};

struct DifficultyFields {
    std::optional<std::string> SettingName, SettingTag, PlayerAdjustable, SettingsSection;
    std::optional<bool> CanBeChangedAfterWorldCreation, DigitalValue;
    std::optional<SliderSpec> Slider;
    std::optional<std::map<std::string, double>> PresetDefaults; // Normal, Hard, Creative, Custom -> float
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewSetting {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    DifficultyFields Fields;
};

struct SettingPatch {
    std::string Owner, Source, Path;
    DifficultyFields Fields;
};

struct Document {
    std::vector<NewSetting> NewSettings;
    std::vector<SettingPatch> Settings;
};

inline std::string NewSettingPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Difficulty", "DIFF_", id);
}

inline DifficultyFields ParseFields(const nlohmann::json& body, const std::string& label) {
    DifficultyFields f;
    f.SettingName = D::OptionalText(body, "SettingName", label, 128);
    f.SettingTag = D::OptionalGameplayTag(body, "SettingTag", label);
    if (auto adj = D::OptionalText(body, "PlayerAdjustable", label, 64)) {
        static constexpr std::array<const char*, 4> Valid{"Never", "OnlyCustom", "CustomAndCreative", "AllModes"};
        bool ok = false;
        for (const auto* v : Valid) if (*adj == v || *adj == std::string("EWorldSettingUserAdjustability::") + v) ok = true;
        if (!ok) throw std::runtime_error(label + ": unknown PlayerAdjustable value '" + *adj + "'");
        f.PlayerAdjustable = *adj;
    }
    f.CanBeChangedAfterWorldCreation = D::OptionalBool(body, "CanBeChangedAfterWorldCreation", label);
    f.SettingsSection = D::OptionalText(body, "SettingsSection", label, 128);
    f.DigitalValue = D::OptionalBool(body, "DigitalValue", label);
    if (const auto it = body.find("Slider"); it != body.end()) {
        if (!it->is_object()) throw std::runtime_error(label + ": Slider must be an object");
        D::Keys(*it, {"MinValue", "MaxValue", "GamepadSteps", "DecimalPlaces", "Postfix"}, label + ".Slider");
        SliderSpec s;
        s.MinValue = D::OptionalNumber(*it, "MinValue", -1e6, 1e6, label + ".Slider");
        s.MaxValue = D::OptionalNumber(*it, "MaxValue", -1e6, 1e6, label + ".Slider");
        s.GamepadSteps = D::OptionalInt(*it, "GamepadSteps", 0, 255, label + ".Slider");
        s.DecimalPlaces = D::OptionalInt(*it, "DecimalPlaces", 0, 8, label + ".Slider");
        s.Postfix = D::OptionalText(*it, "Postfix", label + ".Slider", 32, true);
        f.Slider = std::move(s);
    }
    if (const auto it = body.find("PresetDefaults"); it != body.end()) {
        if (!it->is_object() || it->empty()) throw std::runtime_error(label + ": PresetDefaults must be a non-empty object");
        std::map<std::string, double> m;
        for (const auto& [k, v] : it->items()) {
            if (k != "Normal" && k != "Hard" && k != "Creative" && k != "Custom")
                throw std::runtime_error(label + ": unknown ESurvivalDifficulty preset '" + k + "'");
            if (!v.is_number() || !std::isfinite(v.get<double>()))
                throw std::runtime_error(label + ": PresetDefaults." + k + " must be a finite number");
            m.emplace(k, v.get<double>());
        }
        f.PresetDefaults = std::move(m);
    }
    f.Properties = D::OptionalProperties(body, label);
    return f;
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Difficulty document must be a JSON object");
    D::Keys(doc, {"NewSettings", "Settings"}, "Difficulty document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewSettings"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Difficulty.NewSettings must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Difficulty.NewSettings id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Difficulty.NewSettings." + id + " must be an object");
            const std::string label = "Difficulty.NewSettings." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "SettingName", "SettingTag",
                           "PlayerAdjustable", "CanBeChangedAfterWorldCreation", "SettingsSection",
                           "DigitalValue", "Slider", "PresetDefaults", "Properties"}, label);
            NewSetting s;
            s.Owner = owner; s.Source = source; s.Id = id;
            s.Path = NewSettingPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "DifficultySetting", "DIFF", id, s.PersistenceID, s.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) s.Template = *tpl;
            s.Fields = ParseFields(body, label);
            if (!s.Fields.SettingName || !s.Fields.SettingTag)
                throw std::runtime_error(label + " requires SettingName and SettingTag");
            out.NewSettings.push_back(std::move(s));
        }
    }

    if (const auto it = doc.find("Settings"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Difficulty.Settings must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Difficulty.Settings key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Difficulty.Settings entry must be non-empty");
            const std::string label = "Difficulty.Settings['" + path + "']";
            D::Keys(body, {"SettingName", "SettingTag", "PlayerAdjustable", "CanBeChangedAfterWorldCreation",
                           "SettingsSection", "DigitalValue", "Slider", "PresetDefaults", "Properties"}, label);
            SettingPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.Fields = ParseFields(body, label);
            out.Settings.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("Difficulty document must declare NewSettings or Settings");
    return out;
}

inline D::Registry<NewSetting>& NewSettingRegistry() { static D::Registry<NewSetting> r; return r; }
inline D::Registry<SettingPatch>& SettingPatchRegistry() { static D::Registry<SettingPatch> r; return r; }
inline void ClearAll() { NewSettingRegistry().Clear(); SettingPatchRegistry().Clear(); }

} // namespace PS::DifficultyDefinitions

namespace PS::NotificationDefinitions {

namespace D = PS::DataAssetDefinitions;

struct FTUEFields {
    std::optional<std::string> Type; // Basic, SpeechBubble, Video
    std::optional<std::string> Title, Text, InputActionDescription;
    std::optional<std::string> InputAction, InputMappingContext, Video, NextFTUE;
    std::optional<bool> ShowForLonger;
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewFTUE {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    FTUEFields Fields;
};

struct FTUEPatch {
    std::string Owner, Source, Path;
    FTUEFields Fields;
};

struct NewFixedText {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::map<std::string, std::string> TagToText;
    nlohmann::json Properties = nlohmann::json::object();
};

struct FixedTextPatch {
    std::string Owner, Source, Path;
    std::map<std::string, std::string> AddTagToText;
    nlohmann::json Properties = nlohmann::json::object();
};

struct Document {
    std::vector<NewFTUE> NewFTUE;
    std::vector<FTUEPatch> FTUE;
    std::vector<NewFixedText> NewFixedText;
    std::vector<FixedTextPatch> FixedText;
};

inline std::string NewFTUEPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Notifications", "FTUE_", id);
}
inline std::string NewFixedTextPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Notifications", "FIXEDTEXT_", id);
}

inline FTUEFields ParseFTUEFields(const nlohmann::json& body, const std::string& label) {
    FTUEFields f;
    if (auto t = D::OptionalText(body, "Type", label, 64)) {
        if (*t != "Basic" && *t != "SpeechBubble" && *t != "Video"
            && *t != "EFTUENotificationType::Basic" && *t != "EFTUENotificationType::SpeechBubble" && *t != "EFTUENotificationType::Video")
            throw std::runtime_error(label + ": Type must be Basic, SpeechBubble, or Video");
        f.Type = *t;
    }
    f.Title = D::OptionalText(body, "Title", label, 256);
    f.Text = D::OptionalText(body, "Text", label, 2048);
    f.InputActionDescription = D::OptionalText(body, "InputActionDescription", label, 256, true);
    f.InputAction = D::OptionalObjectPath(body, "InputAction", label, true);
    f.InputMappingContext = D::OptionalObjectPath(body, "InputMappingContext", label, true);
    f.Video = D::OptionalObjectPath(body, "Video", label, true);
    f.NextFTUE = D::OptionalObjectPath(body, "NextFTUE", label, true);
    f.ShowForLonger = D::OptionalBool(body, "ShowForLonger", label);
    f.Properties = D::OptionalProperties(body, label);
    return f;
}

inline std::map<std::string, std::string> ParseTagTextMap(const nlohmann::json& obj, const std::string& label) {
    if (!obj.is_object() || obj.empty() || obj.size() > 256)
        throw std::runtime_error(label + " must be a non-empty GameplayTag -> Text map (max 256)");
    std::map<std::string, std::string> out;
    for (const auto& [tag, val] : obj.items()) {
        if (!D::GameplayTag(tag) || !val.is_string() || val.get_ref<const std::string&>().size() > 2048)
            throw std::runtime_error(label + ": invalid GameplayTag or text for '" + tag + "'");
        out.emplace(tag, val.get<std::string>());
    }
    return out;
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Notifications document must be a JSON object");
    D::Keys(doc, {"NewFTUE", "FTUE", "NewFixedText", "FixedText"}, "Notifications document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewFTUE"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Notifications.NewFTUE must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Notifications.NewFTUE id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Notifications.NewFTUE." + id + " must be an object");
            const std::string label = "Notifications.NewFTUE." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "Type", "Title", "Text",
                           "InputActionDescription", "InputAction", "InputMappingContext", "Video",
                           "NextFTUE", "ShowForLonger", "Properties"}, label);
            NewFTUE n;
            n.Owner = owner; n.Source = source; n.Id = id;
            n.Path = NewFTUEPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "FTUE", "FTUE", id, n.PersistenceID, n.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) n.Template = *tpl;
            n.Fields = ParseFTUEFields(body, label);
            if (!n.Fields.Title && !n.Fields.Text && n.Template.empty())
                throw std::runtime_error(label + " requires Title, Text, or Template");
            out.NewFTUE.push_back(std::move(n));
        }
    }

    if (const auto it = doc.find("FTUE"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Notifications.FTUE must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Notifications.FTUE key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Notifications.FTUE entry must be non-empty");
            const std::string label = "Notifications.FTUE['" + path + "']";
            D::Keys(body, {"Type", "Title", "Text", "InputActionDescription", "InputAction",
                           "InputMappingContext", "Video", "NextFTUE", "ShowForLonger", "Properties"}, label);
            FTUEPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            p.Fields = ParseFTUEFields(body, label);
            out.FTUE.push_back(std::move(p));
        }
    }

    if (const auto it = doc.find("NewFixedText"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Notifications.NewFixedText must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Notifications.NewFixedText id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Notifications.NewFixedText." + id + " must be an object");
            const std::string label = "Notifications.NewFixedText." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "TagToText", "Properties"}, label);
            NewFixedText n;
            n.Owner = owner; n.Source = source; n.Id = id;
            n.Path = NewFixedTextPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "FixedText", "FIXEDTEXT", id, n.PersistenceID, n.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) n.Template = *tpl;
            const auto tit = body.find("TagToText");
            if (tit == body.end()) throw std::runtime_error(label + ": TagToText is required");
            n.TagToText = ParseTagTextMap(*tit, label + ".TagToText");
            n.Properties = D::OptionalProperties(body, label);
            out.NewFixedText.push_back(std::move(n));
        }
    }

    if (const auto it = doc.find("FixedText"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Notifications.FixedText must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error("Notifications.FixedText key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error("Notifications.FixedText entry must be non-empty");
            const std::string label = "Notifications.FixedText['" + path + "']";
            D::Keys(body, {"AddTagToText", "Properties"}, label);
            FixedTextPatch p;
            p.Owner = owner; p.Source = source; p.Path = path;
            if (const auto ait = body.find("AddTagToText"); ait != body.end())
                p.AddTagToText = ParseTagTextMap(*ait, label + ".AddTagToText");
            p.Properties = D::OptionalProperties(body, label);
            if (p.AddTagToText.empty() && p.Properties.empty())
                throw std::runtime_error(label + " requires AddTagToText or Properties");
            out.FixedText.push_back(std::move(p));
        }
    }

    if (!hasAny) throw std::runtime_error("Notifications document must declare at least one section");
    return out;
}

inline D::Registry<NewFTUE>& NewFTUERegistry() { static D::Registry<NewFTUE> r; return r; }
inline D::Registry<FTUEPatch>& FTUEPatchRegistry() { static D::Registry<FTUEPatch> r; return r; }
inline D::Registry<NewFixedText>& NewFixedTextRegistry() { static D::Registry<NewFixedText> r; return r; }
inline D::Registry<FixedTextPatch>& FixedTextPatchRegistry() { static D::Registry<FixedTextPatch> r; return r; }
inline void ClearAll() {
    NewFTUERegistry().Clear(); FTUEPatchRegistry().Clear();
    NewFixedTextRegistry().Clear(); FixedTextPatchRegistry().Clear();
}

} // namespace PS::NotificationDefinitions

namespace PS::HookDefinitions {

namespace D = PS::DataAssetDefinitions;

struct TextNotificationEntry {
    std::string Tag;
    std::string Text;
};

struct NewPlayerHook {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::string HookType = "PlayerHook"; // PlayerHook, AddItemsAndSkills, TextNotifications, TextNotificationsAndJournal, FTUENotification, NarrativeIntro
    std::optional<bool> CanBeTriggeredMultipleTimes;
    std::vector<TextNotificationEntry> Notifications;
    std::optional<std::string> JournalEntry;
    std::optional<double> DelayBeforeJournalSecs;
    std::vector<std::string> FTUENotifications;
    nlohmann::json Properties = nlohmann::json::object();
};

struct HookPatch {
    std::string Owner, Source, Path;
    bool IsWorldHook = false;
    std::optional<bool> CanBeTriggeredMultipleTimes;
    nlohmann::json Properties = nlohmann::json::object();
};

struct NewWorldHook {
    std::string Owner, Source, Id, Path, PersistenceID, InternalName, Template;
    std::optional<bool> CanBeTriggeredMultipleTimes;
    nlohmann::json Properties = nlohmann::json::object();
};

struct Document {
    std::vector<NewPlayerHook> NewPlayerHooks;
    std::vector<HookPatch> PlayerHooks;
    std::vector<NewWorldHook> NewWorldHooks;
    std::vector<HookPatch> WorldHooks;
};

inline std::string NewPlayerHookPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Hooks", "PHOOK_", id);
}
inline std::string NewWorldHookPath(const std::string& owner, const std::string& id) {
    return D::GeneratedAssetPath(owner, "Hooks", "WHOOK_", id);
}

inline Document Parse(const nlohmann::json& doc, const std::string& owner, const std::string& source) {
    if (!doc.is_object()) throw std::runtime_error("Hooks document must be a JSON object");
    D::Keys(doc, {"NewPlayerHooks", "PlayerHooks", "NewWorldHooks", "WorldHooks"}, "Hooks document");
    Document out;
    bool hasAny = false;

    if (const auto it = doc.find("NewPlayerHooks"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Hooks.NewPlayerHooks must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Hooks.NewPlayerHooks id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Hooks.NewPlayerHooks." + id + " must be an object");
            const std::string label = "Hooks.NewPlayerHooks." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "HookType", "CanBeTriggeredMultipleTimes",
                           "Notifications", "JournalEntry", "DelayBeforeJournalSecs", "FTUENotifications", "Properties"}, label);
            NewPlayerHook h;
            h.Owner = owner; h.Source = source; h.Id = id;
            h.Path = NewPlayerHookPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "PlayerHook", "PHOOK", id, h.PersistenceID, h.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) h.Template = *tpl;
            if (auto ht = D::OptionalText(body, "HookType", label, 64)) {
                static constexpr std::array<const char*, 6> Valid{
                    "PlayerHook", "AddItemsAndSkills", "TextNotifications",
                    "TextNotificationsAndJournal", "FTUENotification", "NarrativeIntro"};
                if (std::ranges::find(Valid, *ht) == Valid.end())
                    throw std::runtime_error(label + ": unknown HookType '" + *ht + "'");
                h.HookType = *ht;
            }
            h.CanBeTriggeredMultipleTimes = D::OptionalBool(body, "CanBeTriggeredMultipleTimes", label);
            if (const auto nit = body.find("Notifications"); nit != body.end()) {
                if (!nit->is_array() || nit->size() > 32) throw std::runtime_error(label + ": Notifications must be an array");
                for (std::size_t i = 0; i < nit->size(); ++i) {
                    const auto& row = (*nit)[i];
                    const std::string rLabel = label + ".Notifications[" + std::to_string(i) + "]";
                    if (!row.is_object()) throw std::runtime_error(rLabel + " must be an object");
                    D::Keys(row, {"Tag", "Text"}, rLabel);
                    auto tag = D::OptionalGameplayTag(row, "Tag", rLabel);
                    if (!tag) throw std::runtime_error(rLabel + ": Tag is required");
                    h.Notifications.push_back({*tag, D::RequireText(row, "Text", rLabel, 1024)});
                }
            }
            h.JournalEntry = D::OptionalObjectPath(body, "JournalEntry", label);
            h.DelayBeforeJournalSecs = D::OptionalNumber(body, "DelayBeforeJournalSecs", 0.0, 600.0, label);
            if (auto f = D::OptionalPathList(body, "FTUENotifications", label, 32)) h.FTUENotifications = std::move(*f);
            h.Properties = D::OptionalProperties(body, label);
            out.NewPlayerHooks.push_back(std::move(h));
        }
    }

    if (const auto it = doc.find("NewWorldHooks"); it != doc.end()) {
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error("Hooks.NewWorldHooks must be a non-empty object");
        hasAny = true;
        for (const auto& [id, body] : it->items()) {
            if (!D::Token(id)) throw std::runtime_error("Hooks.NewWorldHooks id '" + id + "' is invalid");
            if (!body.is_object()) throw std::runtime_error("Hooks.NewWorldHooks." + id + " must be an object");
            const std::string label = "Hooks.NewWorldHooks." + id;
            D::Keys(body, {"Template", "PersistenceID", "InternalName", "CanBeTriggeredMultipleTimes", "Properties"}, label);
            NewWorldHook h;
            h.Owner = owner; h.Source = source; h.Id = id;
            h.Path = NewWorldHookPath(owner, id);
            D::ParseIdentityOverrides(body, owner, "WorldHook", "WHOOK", id, h.PersistenceID, h.InternalName, label);
            if (auto tpl = D::OptionalObjectPath(body, "Template", label)) h.Template = *tpl;
            h.CanBeTriggeredMultipleTimes = D::OptionalBool(body, "CanBeTriggeredMultipleTimes", label);
            h.Properties = D::OptionalProperties(body, label);
            out.NewWorldHooks.push_back(std::move(h));
        }
    }

    const auto parsePatches = [&](const char* key, bool isWorld, std::vector<HookPatch>& dest) {
        const auto it = doc.find(key);
        if (it == doc.end()) return;
        if (!it->is_object() || it->empty() || it->size() > D::MaxEntriesPerSection)
            throw std::runtime_error(std::string("Hooks.") + key + " must be a non-empty object");
        hasAny = true;
        for (const auto& [path, body] : it->items()) {
            if (!D::ObjectPath(path)) throw std::runtime_error(std::string("Hooks.") + key + " key '" + path + "' is invalid");
            if (!body.is_object() || body.empty()) throw std::runtime_error(std::string("Hooks.") + key + " entry must be non-empty");
            const std::string label = std::string("Hooks.") + key + "['" + path + "']";
            D::Keys(body, {"CanBeTriggeredMultipleTimes", "Properties"}, label);
            HookPatch p;
            p.Owner = owner; p.Source = source; p.Path = path; p.IsWorldHook = isWorld;
            p.CanBeTriggeredMultipleTimes = D::OptionalBool(body, "CanBeTriggeredMultipleTimes", label);
            p.Properties = D::OptionalProperties(body, label);
            dest.push_back(std::move(p));
        }
    };
    parsePatches("PlayerHooks", false, out.PlayerHooks);
    parsePatches("WorldHooks", true, out.WorldHooks);

    if (!hasAny) throw std::runtime_error("Hooks document must declare at least one hook section");
    return out;
}

inline D::Registry<NewPlayerHook>& NewPlayerHookRegistry() { static D::Registry<NewPlayerHook> r; return r; }
inline D::Registry<HookPatch>& HookPatchRegistry() { static D::Registry<HookPatch> r; return r; }
inline D::Registry<NewWorldHook>& NewWorldHookRegistry() { static D::Registry<NewWorldHook> r; return r; }
inline void ClearAll() {
    NewPlayerHookRegistry().Clear(); HookPatchRegistry().Clear(); NewWorldHookRegistry().Clear();
}

} // namespace PS::HookDefinitions
