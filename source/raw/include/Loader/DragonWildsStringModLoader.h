#pragma once

#include <string>
#include <unordered_map>

#include "nlohmann/json.hpp"
#include "Unreal/Hooks.hpp"
#include "Loader/DragonWildsModLoaderBase.h"
#include "Utility/StructuredDiagnosticOutcomeEvidence.h"

namespace DragonWilds {

    class DragonWildsStringModLoader : public DragonWildsModLoaderBase {
    public:
        DragonWildsStringModLoader();

        ~DragonWildsStringModLoader();

        void ApplyPending();

    protected:
        bool WantsPhase(const EEngineLifecyclePhase& phase) const override { return phase==EEngineLifecyclePhase::GameInstanceInit; }
        virtual void OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase) override final;

        virtual bool CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        virtual bool OnInitialize() override final;

    private:
        struct Replacement {
            std::wstring To;
            RC::StringType Owner;
            bool Matched = false;
        };

        using ReplacementMap = std::unordered_map<std::wstring, Replacement>;

        void LoadStrings(const nlohmann::json& data, const RC::StringType& modName,
            PS::StructuredDiagnosticOutcomeEvidence::AppliedProgress& applied);

        void AddEntry(ReplacementMap& target, const std::wstring& source, const std::wstring& replacement,
            const RC::StringType& modName, const std::wstring& scope);

        void ReportMissing();

    private:
        ReplacementMap m_global;

        std::unordered_map<std::wstring, ReplacementMap> m_scoped;

        size_t m_passCount = 0;
        RC::Unreal::Hook::GlobalCallbackId m_initGameStateCallbackId = RC::Unreal::Hook::ERROR_ID;
        bool m_reportedMissing = false;
    };
}
