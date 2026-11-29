#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include "nlohmann/json_fwd.hpp"

namespace PS::JsonHelpers {
    using DiagnosticReporter = void (*)(const char* code,const std::filesystem::path& file,const std::string& field,const std::string& detail) noexcept;
    void SetDiagnosticReporter(DiagnosticReporter reporter) noexcept;
    // A .json or .jsonc definition, extension compared case-insensitively.
    bool IsJsonDefinition(const std::filesystem::path& path);
    // Editor and OS droppings that are never definitions: macOS "._x.json" and dotfiles, Office "~$x.json" locks.
    bool IsIgnoredDefinitionName(const std::filesystem::path& path);
    bool FieldExists(const nlohmann::json& data, const std::string& fieldName);
    void ValidateFieldExists(const nlohmann::json& data, const std::string& fieldName);
    void ParseDouble(const nlohmann::json& value, const std::string& fieldName, double& outValue);
    void ParseInteger(const nlohmann::json& value, const std::string& fieldName, int& outValue);
    void ParseString(const nlohmann::json& value, const std::string& fieldName, std::string& outValue);
    void ParseJsonFileInPath(const std::filesystem::path& path, const std::function<void(const nlohmann::json&)>& callback);
    void ParseJsonFilesInPath(const std::filesystem::path& path, const std::function<void(const nlohmann::json&)>& callback);
    // Delivers every readable file; a failing file does not stop the rest. Throws one summary afterwards if any failed.
    void ParseJsonFilesInPathWithSource(const std::filesystem::path& path,
        const std::function<void(const nlohmann::json&, const std::filesystem::path&)>& callback);
    void ParseJsonFilesInPathIsolated(const std::filesystem::path& path,
        const std::function<void(const nlohmann::json&)>& callback,
        const std::function<void(const std::filesystem::path&, const std::string&)>& onError);
    void ParseJsonFilesInPathWithSourceIsolated(const std::filesystem::path& path,
        const std::function<void(const nlohmann::json&, const std::filesystem::path&)>& callback,
        const std::function<void(const std::filesystem::path&, const std::string&)>& onError);
}
