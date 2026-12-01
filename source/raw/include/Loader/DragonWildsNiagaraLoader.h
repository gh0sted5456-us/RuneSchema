#pragma once
#include "Loader/DragonWildsModLoaderBase.h"
namespace DragonWilds {
class DragonWildsNiagaraLoader final : public DragonWildsModLoaderBase {
public:
    DragonWildsNiagaraLoader();
    ~DragonWildsNiagaraLoader() override;
protected:
    bool CanInitialize(const EEngineLifecyclePhase&) override;
    bool OnInitialize() override;
    bool WantsPhase(const EEngineLifecyclePhase& phase) const override { return phase==EEngineLifecyclePhase::PostEngineInit; }
    void OnLoad(const std::filesystem::path&,const RC::StringType&,const EEngineLifecyclePhase&) override;
    void OnFinalizeLoad(const EEngineLifecyclePhase&) override;
    void OnAutoReload(const RC::StringType&,const std::filesystem::path&) override;
private:
    std::size_t m_errorCount = 0;
};
}
