param(
    [string]$UnrealRoot = 'D:\Program Files\Epic Games\UE_5.6',
    [string]$RetocExe,
    [Parameter(Mandatory)][string]$WorkRoot,
    [Parameter(Mandatory)][string]$OutputRoot
)
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..')).Path
if (!$RetocExe) { $RetocExe = Join-Path (Split-Path $repoRoot) '.work\gamepass-native-fix-20261208\tools\retoc\retoc.exe' }
foreach ($target in @($OutputRoot,$WorkRoot)) {
    if ($target -notmatch '^[DF]:[\\/]' -or (Test-Path -LiteralPath $target)) { throw "Use fresh D: or F: directories for cook and candidate." }
}
$env:TEMP = $env:TMP = (New-Item -ItemType Directory -Path (Join-Path $WorkRoot 'Temp') -Force).FullName
$env:DOTNET_CLI_HOME = $WorkRoot
$env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'
$env:DOTNET_SKIP_FIRST_TIME_EXPERIENCE = '1'
$env:UE_LocalDataCachePath = Join-Path $WorkRoot 'DerivedDataCache'
${env:UE-LocalDataCachePath} = $env:UE_LocalDataCachePath
$contentRoot = Join-Path $OutputRoot 'source\content\RuneSchemaRegionBridge'
$authoringSrc = Join-Path $PSScriptRoot 'AuthoringSource'
$pluginDest = Join-Path $OutputRoot 'source\plugins\RuneSchema.RegionBridge\paks\RuneSchemaRegionBridge'
$editorCmd = Join-Path $UnrealRoot 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$buildBat = Join-Path $UnrealRoot 'Engine\Build\BatchFiles\Build.bat'
$unrealPak = Join-Path $UnrealRoot 'Engine\Binaries\Win64\UnrealPak.exe'

foreach ($req in @($editorCmd, $buildBat, $unrealPak, $RetocExe)) {
    if (-not (Test-Path -LiteralPath $req -PathType Leaf)) {
        throw "Required tool not found: $req"
    }
}

Copy-Item -Path (Join-Path $PSScriptRoot 'CookProject\*') -Destination $WorkRoot -Recurse
$pluginRoot = Join-Path $WorkRoot 'Plugins\RuneSchemaRegionBridge'
New-Item -ItemType Directory -Path $pluginRoot -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $repoRoot 'source\content\RuneSchemaRegionBridge\EditablePlugin\RuneSchemaRegionBridge\RuneSchemaRegionBridge.uplugin') -Destination $pluginRoot
$uproject = Join-Path $WorkRoot 'RegionBridgeCook.uproject'
if (-not (Test-Path -LiteralPath $uproject -PathType Leaf)) {
    throw "Cook project missing at $uproject"
}

# Sync canonical AuthoringSource into cook workspace before compiling
$workAuthoring = Join-Path $WorkRoot 'Source\RegionBridgeAuthoring'
New-Item -ItemType Directory -Path $workAuthoring -Force | Out-Null
Get-ChildItem -LiteralPath $authoringSrc -File | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $workAuthoring $_.Name) -Force
}

Write-Host '=== 1. Build RegionBridgeCookEditor commandlet ===' -ForegroundColor Cyan
& $buildBat RegionBridgeCookEditor Win64 Development "-Project=$uproject" -WaitMutex -FromMsBuild "-Log=$WorkRoot\UBT.log" -NoUBA -MaxParallelActions=3
if ($LASTEXITCODE -ne 0) { throw "Build.bat failed with exit code $LASTEXITCODE" }

Write-Host '=== 2. Author BP_RegionBridgeVolume & BP_RegionBridgeCoordinator ===' -ForegroundColor Cyan
$workBpDir = Join-Path $WorkRoot 'Plugins\RuneSchemaRegionBridge\Content\Blueprints'
New-Item -ItemType Directory -Path $workBpDir -Force | Out-Null
& $editorCmd $uproject -run=AuthorRegionBridge -ddc=InstalledNoZenLocalFallback "-UserDir=$WorkRoot\User" -unattended -nop4 -nosplash -nullrhi -nosound -stdout -FullStdOutLogOutput
if ($LASTEXITCODE -ne 0) { throw "AuthorRegionBridge commandlet failed with exit code $LASTEXITCODE" }

# Stage the editable assets beside the candidate receipt for verification.
$editableDest = Join-Path $contentRoot 'EditablePlugin\RuneSchemaRegionBridge\Content\Blueprints'
New-Item -ItemType Directory -Path $editableDest -Force | Out-Null
foreach ($bpName in @('BP_RegionBridgeVolume', 'BP_RegionBridgeCoordinator')) {
    $authoredAsset = Join-Path $WorkRoot ("Plugins\RuneSchemaRegionBridge\Content\Blueprints\$bpName.uasset")
    if (-not (Test-Path -LiteralPath $authoredAsset -PathType Leaf)) {
        throw "Expected authored asset missing: $authoredAsset"
    }
    Copy-Item -LiteralPath $authoredAsset -Destination (Join-Path $editableDest "$bpName.uasset") -Force
}

Write-Host '=== 3. Cook /RuneSchemaRegionBridge/Blueprints/* ===' -ForegroundColor Cyan
$cookOut = Join-Path $WorkRoot 'Cooked'
$packages = @(
    '/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume',
    '/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator'
)
& $editorCmd $uproject -run=Cook -TargetPlatform=Windows `
    "-PACKAGE=$($packages -join '+')" `
    -cooksinglepackagenorefs -CookSkipRequests -SkipHardReferences -SkipSoftReferences `
    "-OutputDir=$cookOut\[Platform]" `
    -ddc=InstalledNoZenLocalFallback "-UserDir=$WorkRoot\User" -unattended -nop4 -nosplash -nullrhi -nosound -stdout -FullStdOutLogOutput
if ($LASTEXITCODE -ne 0) { throw "Cook failed with exit code $LASTEXITCODE" }

Write-Host '=== 4. Pack legacy pak and convert to UE 5.6 Zen IoStore ===' -ForegroundColor Cyan
$stage = Join-Path $WorkRoot 'Stage'
New-Item -ItemType Directory -Path $stage -Force | Out-Null

$cookedPluginRoot = Join-Path $cookOut 'Windows\RegionBridgeCook\Plugins\RuneSchemaRegionBridge\Content\Blueprints'
foreach ($bpName in @('BP_RegionBridgeVolume', 'BP_RegionBridgeCoordinator')) {
    if (@(Get-ChildItem -LiteralPath $cookedPluginRoot -Filter "$bpName.*" -ErrorAction SilentlyContinue).Count -eq 0) {
        throw "Cooked files missing for $bpName under $cookedPluginRoot"
    }
}
$cookedFiles = Get-ChildItem -LiteralPath $cookedPluginRoot -File |
    Where-Object { $_.BaseName -in @('BP_RegionBridgeVolume', 'BP_RegionBridgeCoordinator') } |
    Sort-Object Name

$lines = [System.Collections.Generic.List[string]]::new()
foreach ($f in $cookedFiles) {
    $lines.Add('"' + $f.FullName + '" "../../../RSDragonwilds/Plugins/RuneSchemaRegionBridge/Content/Blueprints/' + $f.Name + '"')
}
$upluginSrc = Join-Path $WorkRoot 'Plugins\RuneSchemaRegionBridge\RuneSchemaRegionBridge.uplugin'
$lines.Add('"' + $upluginSrc + '" "../../../RSDragonwilds/Plugins/RuneSchemaRegionBridge/RuneSchemaRegionBridge.uplugin"')

$receiptStage = Join-Path $stage 'SharedPackageReceipt.json'
@{
    content_plugin = 'RuneSchemaRegionBridge'
    packages = $packages
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $receiptStage -Encoding UTF8
$lines.Add('"' + $receiptStage + '" "../../../RSDragonwilds/Content/Mods/RuneSchemaRegionBridge/SharedPackageReceipt.json"')

$responseFile = Join-Path $stage 'RegionBridge.response.txt'
Set-Content -LiteralPath $responseFile -Value ($lines -join "`r`n") -Encoding ASCII

$legacyPak = Join-Path $stage 'RegionBridge.pak'
& $unrealPak $legacyPak "-Create=$responseFile" -compress
if ($LASTEXITCODE -ne 0) { throw "UnrealPak failed with exit code $LASTEXITCODE" }

New-Item -ItemType Directory -Path $pluginDest -Force | Out-Null
$tocOut = Join-Path $pluginDest 'RuneSchemaRegionBridge_P.utoc'
& $RetocExe to-zen --version UE5_6 $legacyPak $tocOut
if ($LASTEXITCODE -ne 0) { throw "retoc to-zen failed with exit code $LASTEXITCODE" }

& $RetocExe verify $tocOut
if ($LASTEXITCODE -ne 0) { throw "retoc verify failed with exit code $LASTEXITCODE" }

Write-Host '=== 5. Write CONTENT-RECEIPT.json ===' -ForegroundColor Cyan
$containers = @()
foreach ($ext in @('.pak', '.ucas', '.utoc')) {
    $name = "RuneSchemaRegionBridge_P$ext"
    $p = Join-Path $pluginDest $name
    $item = Get-Item -LiteralPath $p
    $sha = (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToUpperInvariant()
    $containers += [ordered]@{ Name = $name; Bytes = [int64]$item.Length; SHA256 = $sha }
}

$receipt = [ordered]@{
    SchemaVersion = 1
    Plugin = 'RuneSchema.RegionBridge'
    ContentMount = '/RuneSchemaRegionBridge'
    Packages = $packages
    ParentClass = '/Script/Engine.TriggerBox'
    CoordinatorClass = '/Script/Engine.Actor'
    Callbacks = @(
        'RS_RequestLocalReadiness',
        'RS_OnRegionEntered',
        'RS_OnRegionExited',
        'RS_BindLevelStreaming',
        'RS_OnSyncTimer',
        'RS_OnGroundSafetyTimer',
        'RS_OnBannerTimer',
        'RS_OnBannerWatchdogTimer',
        'RS_OnFarNavTimer',
        'RS_OnMembershipTimer',
        'RS_OnCellEditTimer',
        'RS_OnPatrolTimer',
        'RS_OnCaveRiverTimer',
        'RS_OnStreamedLevelLoaded',
        'RS_OnStreamedLevelShown',
        'RS_OnStreamedLevelHidden'
    )
    Containers = $containers
}
$receiptPath = Join-Path $contentRoot 'CONTENT-RECEIPT.json'
$receipt | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $receiptPath -Encoding UTF8
Write-Host "DONE: Packed RuneSchemaRegionBridge_P triplet and wrote $receiptPath" -ForegroundColor Green
