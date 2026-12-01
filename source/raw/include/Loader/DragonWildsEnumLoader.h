#pragma once

#include "Unreal/NameTypes.hpp"
#include "Loader/DragonWildsModLoaderBase.h"
#include "Utility/StructuredDiagnosticOutcomeEvidence.h"
#include "nlohmann/json.hpp"

namespace UECustom {
    class UDataAsset;
}

namespace RC::Unreal {
    class UEnum;
}

namespace DragonWilds {
    class DragonWildsEnumLoader : public DragonWildsModLoaderBase {
    public:
        DragonWildsEnumLoader();
        ~DragonWildsEnumLoader();
    protected:
        bool WantsPhase(const EEngineLifecyclePhase& phase) const override { return phase==EEngineLifecyclePhase::PostEngineInit; }
        virtual void OnLoad(const std::filesystem::path& loaderPath, const RC::StringType& modName, const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        virtual void OnFinalizeLoad(const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        
        virtual bool CanInitialize(const EEngineLifecyclePhase& engineLifecyclePhase) override final;
        virtual bool OnInitialize() override final;
    private:
        std::unordered_map<RC::StringType, RC::Unreal::UEnum*> m_enumNameToObjectMap;
        std::size_t m_loadedValues = 0;
        std::size_t m_errorCount = 0;

        void LoadEnums(const nlohmann::json& data, PS::StructuredDiagnosticOutcomeEvidence::AppliedProgress& applied);

        RC::Unreal::UEnum* GetEnumByName(const RC::StringType& Name);
    };
}
