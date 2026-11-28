#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

static std::string Read(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) std::exit(2);
    std::ostringstream value;
    value << file.rdbuf();
    return value.str();
}

static void Check(bool value, const char* message)
{
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

int main(int argc, char** argv)
{
    Check(argc >= 10, "host, loaders, player rules, registrar, save viewer, cleanup panel, pruner, and appearance defaults supplied");
    const auto host = Read(argv[1]);
    const auto mainLoader = Read(argv[2]);
    const auto buildingLoader = Read(argv[3]);
    const auto playerRules = Read(argv[4]);
    const auto registrar = Read(argv[5]);
    const auto saveViewer = Read(argv[6]);
    const auto cleanupPanel = Read(argv[7]);
    const auto pruner = Read(argv[8]);
    const auto appearanceDefaults = Read(argv[9]);
    Check(host.find("RSDragonwilds") != std::string::npos
        && host.find("Saved") != std::string::npos
        && host.find("RuneSchema") != std::string::npos,
        "mutable state is rooted in the game's AppData Saved tree");
    Check(host.find("GetCurrentPackageFamilyName") != std::string::npos
        && host.find("LocalState") != std::string::npos
        && host.find("SystemAppData\\wgs") != std::string::npos,
        "Game Pass state is package-local and Xbox WGS is never treated as a normal save directory");
    Check(host.find("OwnedContentLedger.json") == std::string::npos,
        "runtime state migration does not create or move an ownership ledger");
    Check(host.find("MappingCacheDirectory()") != std::string::npos
        && host.find("RuneSchemaData::MappingDirectory(Storefront::MappingCachePlatform") != std::string::npos,
        "reflection mapping cache lives in platform-separated RuneSchema AppData");
    Check(host.find("RelocateDirectory") == std::string::npos
        && host.find("RuntimeLayout::Initialize(RuntimeDirectory())") != std::string::npos
        && host.find("MigrateLegacyLayout") == std::string::npos,
        "startup must initialize fresh AppData state without touching legacy install-local data");
    Check(mainLoader.find("OwnedContent::BeginSnapshot") == std::string::npos,
        "automatic cleanup does not create an ownership ledger");
    Check(buildingLoader.find("CustomBuildingData.json") == std::string::npos
        && buildingLoader.find("HistoricalIndex") == std::string::npos
        && buildingLoader.find("PersistenceId < right.PersistenceId") != std::string::npos,
        "building registration is deterministic and does not create a world manifest");
    Check(playerRules.find("RuneSchemaPlayerAppearanceSnapshot") == std::string::npos
        && playerRules.find("WriteOnceFallback") == std::string::npos
        && playerRules.find("AppearanceDefaults::BuiltIn") != std::string::npos
        && playerRules.find("ReconcileDeclaredPlayerAppearance") == std::string::npos,
        "appearance recovery retains snapshots or periodic player scans");
    Check(playerRules.find("CanonicalAppearanceFields") != std::string::npos
        && playerRules.find("\"FacialHairPreset\"") != std::string::npos
        && playerRules.find("\"EyebrowColor\"") != std::string::npos,
        "baked appearance recovery covers the canonical appearance handles");
    Check(playerRules.find("IsValidAppearanceReference") != std::string::npos
        && playerRules.find("ReadDefaultPlayerAppearance") != std::string::npos,
        "appearance is replaced only after validation fails");
    Check(registrar.find("CleanLocalCharacterSaves") != std::string::npos
        && registrar.find("BackupCharacterSave") != std::string::npos
        && registrar.find("ConfigFiles::Write(path, encoded)") != std::string::npos
        && registrar.find("GamePassNative") != std::string::npos
        && registrar.find("PROVIDER-DEFERRED") != std::string::npos,
        "Steam startup cleanup is not atomic or can rewrite Xbox WGS storage");
    Check(pruner.find("AppearanceDefaults::BuiltIn") != std::string::npos
        && appearanceDefaults.find("male_A_01") != std::string::npos
        && appearanceDefaults.find("Default.json") == std::string::npos
        && pruner.find("settings/defaults/default.json") != std::string::npos
        && pruner.find("defaultRecovery") != std::string::npos,
        "appearance recovery lacks baked defaults or isolated opt-in external selection");
    Check(registrar.find("ScrubCharacterJsonBeforeLoad") != std::string::npos,
        "shared native character-load preflight is missing");
    Check(pruner.find("s_cleanupConsumedForProcess") == std::string::npos
        && pruner.find("bool PersistencePruner::PruneBeforeCharacterLoad") != std::string::npos
        && registrar.find("m_pruner.PruneBeforeCharacterLoad") != std::string::npos
        && registrar.find("Hook::RegisterProcessEventPreCallback") != std::string::npos
        && registrar.find("[PERSISTENCE-PRUNER][REFLECTED-BOUNDARY-READY]") != std::string::npos
        && registrar.find("ForEachUObject") == std::string::npos
        && registrar.find("InstallInlineHook") == std::string::npos,
        "automatic recovery is missing its reflected load boundary or uses an unsafe inline detour");
    Check(registrar.find("PublishRegistry") != std::string::npos
        && registrar.find("snapshot.Journals") != std::string::npos,
        "native item, recipe, quest, and journal registries feed pruning");
    Check(cleanupPanel.find("Remove invalid item/recipe/quest PersistenceIDs") != std::string::npos
        && cleanupPanel.find("ReadRegistry()") != std::string::npos,
        "Safe Clean exposes explicit live-registry orphan repair");
    Check(registrar.find("RegisterInitGameStatePreCallback") == std::string::npos
        && registrar.find("SaveLoadHookPaths") == std::string::npos
        && registrar.find("[REGISTRY][LIFECYCLE][SEALED]") != std::string::npos
        && registrar.find("OwnedContent::CompareSnapshot") == std::string::npos
        && registrar.find("OwnedContent::CommitSnapshot") == std::string::npos,
        "automatic pruning is not based on one sealed startup registry without a manifest or ledger");
    Check(registrar.find("fingerprint != m_registryCandidateFingerprint") != std::string::npos
        && pruner.find("m_checkedCharacters") == std::string::npos
        && pruner.find("Every incoming gameplay payload is checked") != std::string::npos
        && pruner.find("if (!registry || !registry->AnyCleanable())") < pruner.find("SaveCleanup::PlanAvailable(")
        && pruner.find("if (characterId.empty()) return 0;") != std::string::npos
        && pruner.find("if (cleaned.Removed.empty() && restored.empty() && !kept.ChangedDocument())") != std::string::npos
        && pruner.find("verified != serialized") < pruner.find("characterJson=std::move(replacement)"),
        "each character payload must use a certified registry, stable identity, verified writeback and a nonempty removal plan");
    Check(registrar.find("for (auto* subsystem : subsystems)") != std::string::npos
        && registrar.find("const auto registered = RegisterMissing") != std::string::npos
        && registrar.find("itemsReady=itemsReady&&cleanBinding") != std::string::npos
        && registrar.find("reverseVerified") != std::string::npos
        && registrar.find("roundTrip == dataAsset") != std::string::npos,
        "startup can leave a live native registry unpopulated");
    Check(saveViewer.find("Character-save file browsing is unavailable for Xbox WGS storage") != std::string::npos,
        "the file viewer does not mistake Steam saves for Game Pass saves");
    std::cout << "Mutable state storage contract passed.\n";
}
