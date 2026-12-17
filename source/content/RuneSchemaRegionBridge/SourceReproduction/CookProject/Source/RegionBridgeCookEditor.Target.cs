using UnrealBuildTool;
public class RegionBridgeCookEditorTarget : TargetRules
{
    public RegionBridgeCookEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V5;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_6;
        ExtraModuleNames.Add("RegionBridgeAuthoring");
    }
}
