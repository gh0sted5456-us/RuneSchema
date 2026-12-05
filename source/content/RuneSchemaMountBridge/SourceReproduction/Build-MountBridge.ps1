param(
    [string]$UnrealRoot = 'D:\Program Files\Epic Games\UE_5.6',
    [string]$RetocExe = 'F:\Projects\AirBalloon-20261030\Dependencies\retoc\retoc.exe',
    [string]$WorkRoot = 'F:\BuildCache\MountBridgeCook'
)
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..')).Path
$contentRoot = Join-Path $repoRoot 'source\content\RuneSchemaMountBridge'
$authoringSrc = Join-Path $PSScriptRoot 'AuthoringSource'
$pluginDest = Join-Path $repoRoot 'source\plugins\RuneSchema.RegistryBridge\paks\MountBridge'
$editorCmd = Join-Path $UnrealRoot 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$buildBat = Join-Path $UnrealRoot 'Engine\Build\BatchFiles\Build.bat'
$unrealPak = Join-Path $UnrealRoot 'Engine\Binaries\Win64\UnrealPak.exe'

foreach ($req in @($editorCmd, $buildBat, $unrealPak, $RetocExe)) {
    if (-not (Test-Path -LiteralPath $req -PathType Leaf)) {
        throw "Required tool not found: $req"
    }
}

New-Item -ItemType Directory -Path $WorkRoot -Force | Out-Null
$uproject = Join-Path $WorkRoot 'MountBridgeCook.uproject'
if (-not (Test-Path -LiteralPath $uproject -PathType Leaf)) {
    @{
        FileVersion = 3
        EngineAssociation = '5.6'
        Category = ''
        Description = 'Isolated cook project for RuneSchemaMountBridge'
        Modules = @(
            @{
                Name = 'MountBridgeAuthoring'
                Type = 'Editor'
                LoadingPhase = 'Default'
            }
        )
        Plugins = @(
            @{
                Name = 'RuneSchemaMountBridge'
                Enabled = $true
            }
        )
    } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $uproject -Encoding UTF8
}

$configDir = Join-Path $WorkRoot 'Config'
New-Item -ItemType Directory -Path $configDir -Force | Out-Null
$engineIni = Join-Path $configDir 'DefaultEngine.ini'
if (-not (Test-Path -LiteralPath $engineIni -PathType Leaf)) {
    @(
        '[/Script/EngineSettings.GameMapsSettings]',
        'EditorStartupMap=',
        'GameDefaultMap='
    ) | Set-Content -LiteralPath $engineIni -Encoding ASCII
}

$sourceRoot = Join-Path $WorkRoot 'Source'
New-Item -ItemType Directory -Path $sourceRoot -Force | Out-Null
$targetCs = Join-Path $sourceRoot 'MountBridgeCookEditor.Target.cs'
@(
    'using UnrealBuildTool;',
    'public class MountBridgeCookEditorTarget : TargetRules',
    '{',
    '    public MountBridgeCookEditorTarget(TargetInfo Target) : base(Target)',
    '    {',
    '        Type = TargetType.Editor;',
    '        DefaultBuildSettings = BuildSettingsVersion.V5;',
    '        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_6;',
    '        ExtraModuleNames.Add("MountBridgeAuthoring");',
    '    }',
    '}'
) | Set-Content -LiteralPath $targetCs -Encoding UTF8

$upluginDir = Join-Path $WorkRoot 'Plugins\RuneSchemaMountBridge'
New-Item -ItemType Directory -Path $upluginDir -Force | Out-Null
$upluginPath = Join-Path $upluginDir 'RuneSchemaMountBridge.uplugin'
@{
    FileVersion = 3
    Version = 1
    VersionName = '1.0.0'
    FriendlyName = 'RuneSchema Mount Bridge'
    Description = 'Shared replicated 3D flight and custom mount visual rig bridge Blueprints for RuneSchema /mounts.'
    Category = 'RuneSchema'
    CanContainContent = $true
    EnabledByDefault = $true
    Installed = $false
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $upluginPath -Encoding UTF8

# Sync canonical AuthoringSource into cook workspace before compiling
$workAuthoring = Join-Path $WorkRoot 'Source\MountBridgeAuthoring'
New-Item -ItemType Directory -Path $workAuthoring -Force | Out-Null
Get-ChildItem -LiteralPath $authoringSrc -File | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $workAuthoring $_.Name) -Force
}

Write-Host '=== 1. Build MountBridgeCookEditor commandlet ===' -ForegroundColor Cyan
& $buildBat MountBridgeCookEditor Win64 Development "-Project=$uproject" -WaitMutex -FromMsBuild
if ($LASTEXITCODE -ne 0) { throw "Build.bat failed with exit code $LASTEXITCODE" }

Write-Host '=== 2. Author BP_RuneSchemaMountActor & BPC_RuneSchemaMountBridge ===' -ForegroundColor Cyan
$workBpDir = Join-Path $WorkRoot 'Plugins\RuneSchemaMountBridge\Content\Blueprints'
if (Test-Path -LiteralPath $workBpDir) {
    Remove-Item -LiteralPath $workBpDir -Recurse -Force
}
New-Item -ItemType Directory -Path $workBpDir -Force | Out-Null
& $editorCmd $uproject -run=AuthorMountBridge -unattended -nop4 -nosplash -nullrhi -nosound -stdout -FullStdOutLogOutput
if ($LASTEXITCODE -ne 0) { throw "AuthorMountBridge commandlet failed with exit code $LASTEXITCODE" }

# Preserve editable .uasset + .uplugin files inside repo
$editablePluginRoot = Join-Path $contentRoot 'EditablePlugin\RuneSchemaMountBridge'
$editableDest = Join-Path $editablePluginRoot 'Content\Blueprints'
New-Item -ItemType Directory -Path $editableDest -Force | Out-Null
Copy-Item -LiteralPath $upluginPath -Destination (Join-Path $editablePluginRoot 'RuneSchemaMountBridge.uplugin') -Force
foreach ($bpName in @('BP_RuneSchemaMountActor', 'BPC_RuneSchemaMountBridge')) {
    $authoredAsset = Join-Path $WorkRoot ("Plugins\RuneSchemaMountBridge\Content\Blueprints\$bpName.uasset")
    if (-not (Test-Path -LiteralPath $authoredAsset -PathType Leaf)) {
        throw "Expected authored asset missing: $authoredAsset"
    }
    Copy-Item -LiteralPath $authoredAsset -Destination (Join-Path $editableDest "$bpName.uasset") -Force
}

Write-Host '=== 3. Cook /RuneSchemaMountBridge/Blueprints/* ===' -ForegroundColor Cyan
$cookOut = Join-Path $WorkRoot 'Cooked'
if (Test-Path $cookOut) { Remove-Item -Recurse -Force $cookOut }
$packages = @(
    '/RuneSchemaMountBridge/Blueprints/BP_RuneSchemaMountActor',
    '/RuneSchemaMountBridge/Blueprints/BPC_RuneSchemaMountBridge'
)
& $editorCmd $uproject -run=Cook -TargetPlatform=Windows `
    "-PACKAGE=$($packages -join '+')" `
    -cooksinglepackagenorefs -CookSkipRequests -SkipHardReferences -SkipSoftReferences `
    "-OutputDir=$cookOut\[Platform]" `
    -ddc=InstalledNoZenLocalFallback -unattended -nop4 -nosplash -nullrhi -nosound -stdout -FullStdOutLogOutput
if ($LASTEXITCODE -ne 0) { throw "Cook failed with exit code $LASTEXITCODE" }

Write-Host '=== 4. Pack legacy pak and convert to UE 5.6 Zen IoStore ===' -ForegroundColor Cyan
$stage = Join-Path $WorkRoot 'Stage'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Path $stage -Force | Out-Null

$cookedPluginRoot = Join-Path $cookOut 'Windows\MountBridgeCook\Plugins\RuneSchemaMountBridge\Content\Blueprints'
foreach ($bpName in @('BP_RuneSchemaMountActor', 'BPC_RuneSchemaMountBridge')) {
    if (@(Get-ChildItem -LiteralPath $cookedPluginRoot -Filter "$bpName.*" -ErrorAction SilentlyContinue).Count -eq 0) {
        throw "Cooked files missing for $bpName under $cookedPluginRoot"
    }
}
$cookedFiles = Get-ChildItem -LiteralPath $cookedPluginRoot -File |
    Where-Object { $_.BaseName -in @('BP_RuneSchemaMountActor', 'BPC_RuneSchemaMountBridge') } |
    Sort-Object Name

$lines = [System.Collections.Generic.List[string]]::new()
foreach ($f in $cookedFiles) {
    $lines.Add('"' + $f.FullName + '" "../../../RSDragonwilds/Plugins/RuneSchemaMountBridge/Content/Blueprints/' + $f.Name + '"')
}
$lines.Add('"' + $upluginPath + '" "../../../RSDragonwilds/Plugins/RuneSchemaMountBridge/RuneSchemaMountBridge.uplugin"')

$receiptStage = Join-Path $stage 'SharedPackageReceipt.json'
@{
    content_plugin = 'RuneSchemaMountBridge'
    packages = $packages
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $receiptStage -Encoding UTF8
$lines.Add('"' + $receiptStage + '" "../../../RSDragonwilds/Content/Mods/RuneSchemaMountBridge/SharedPackageReceipt.json"')

$responseFile = Join-Path $stage 'MountBridge.response.txt'
Set-Content -LiteralPath $responseFile -Value ($lines -join "`r`n") -Encoding ASCII

$legacyPak = Join-Path $stage 'MountBridge.pak'
& $unrealPak $legacyPak "-Create=$responseFile" -compress
if ($LASTEXITCODE -ne 0) { throw "UnrealPak failed with exit code $LASTEXITCODE" }

if (Test-Path -LiteralPath $pluginDest) { Remove-Item -LiteralPath $pluginDest -Recurse -Force }
New-Item -ItemType Directory -Path $pluginDest -Force | Out-Null
$tocOut = Join-Path $pluginDest 'RuneSchemaMountBridge_P.utoc'
& $RetocExe to-zen --version UE5_6 $legacyPak $tocOut
if ($LASTEXITCODE -ne 0) { throw "retoc to-zen failed with exit code $LASTEXITCODE" }

& $RetocExe verify $tocOut
if ($LASTEXITCODE -ne 0) { throw "retoc verify failed with exit code $LASTEXITCODE" }

Write-Host '=== 5. Write CONTENT-RECEIPT.json ===' -ForegroundColor Cyan
$containers = @()
foreach ($ext in @('.pak', '.ucas', '.utoc')) {
    $name = "RuneSchemaMountBridge_P$ext"
    $p = Join-Path $pluginDest $name
    $item = Get-Item -LiteralPath $p
    $sha = (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToUpperInvariant()
    $containers += [ordered]@{ Name = $name; Bytes = [int64]$item.Length; SHA256 = $sha }
}

$receipt = [ordered]@{
    SchemaVersion = 1
    Plugin = 'RuneSchema.RegistryBridge'
    ContentMount = '/RuneSchemaMountBridge'
    Packages = $packages
    MountActorClass = '/RuneSchemaMountBridge/Blueprints/BP_RuneSchemaMountActor.BP_RuneSchemaMountActor_C'
    MountBridgeComponentClass = '/RuneSchemaMountBridge/Blueprints/BPC_RuneSchemaMountBridge.BPC_RuneSchemaMountBridge_C'
    RpcEvents = @(
        'ServerUpdateMountFlightInput',
        'ServerSetMountFlightAction'
    )
    Callbacks = @(
        'OnRep_MountConfigPayload',
        'OnRep_MountStatePayload',
        'RS_OnServerFlightTimer',
        'RS_OnClientVisualTimer',
        'OnRep_ActiveMountActor',
        'OnRep_ActiveMountId',
        'RS_OnMountStateChanged',
        'RS_OnMountWatchTimer',
        'RS_OnClientInputTimer'
    )
    Containers = $containers
}
$receiptPath = Join-Path $contentRoot 'CONTENT-RECEIPT.json'
$receipt | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $receiptPath -Encoding UTF8
Write-Host "DONE: Packed RuneSchemaMountBridge_P triplet and wrote $receiptPath" -ForegroundColor Green
