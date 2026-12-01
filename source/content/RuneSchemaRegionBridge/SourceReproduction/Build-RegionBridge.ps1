param(
    [string]$UnrealRoot = 'D:\Program Files\Epic Games\UE_5.6',
    [string]$RetocExe = 'F:\Projects\AirBalloon-20261030\Dependencies\retoc\retoc.exe',
    [string]$WorkRoot = 'F:\BuildCache\RegionBridgeCook'
)
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..')).Path
$contentRoot = Join-Path $repoRoot 'source\content\RuneSchemaRegionBridge'
$pluginDest = Join-Path $repoRoot 'source\plugins\RuneSchema.RegionBridge\paks\RuneSchemaRegionBridge'
$editorCmd = Join-Path $UnrealRoot 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$buildBat = Join-Path $UnrealRoot 'Engine\Build\BatchFiles\Build.bat'
$unrealPak = Join-Path $UnrealRoot 'Engine\Binaries\Win64\UnrealPak.exe'

foreach ($req in @($editorCmd, $buildBat, $unrealPak, $RetocExe)) {
    if (-not (Test-Path -LiteralPath $req -PathType Leaf)) {
        throw "Required tool not found: $req"
    }
}

$uproject = Join-Path $WorkRoot 'RegionBridgeCook.uproject'
if (-not (Test-Path -LiteralPath $uproject -PathType Leaf)) {
    throw "Cook project missing at $uproject"
}

Write-Host '=== 1. Build RegionBridgeCookEditor commandlet ===' -ForegroundColor Cyan
& $buildBat RegionBridgeCookEditor Win64 Development "-Project=$uproject" -WaitMutex -FromMsBuild
if ($LASTEXITCODE -ne 0) { throw "Build.bat failed with exit code $LASTEXITCODE" }

Write-Host '=== 2. Author BP_RegionBridgeVolume ===' -ForegroundColor Cyan
& $editorCmd $uproject -run=AuthorRegionBridge -unattended -nop4 -nosplash -nullrhi -nosound -stdout -FullStdOutLogOutput
if ($LASTEXITCODE -ne 0) { throw "AuthorRegionBridge commandlet failed with exit code $LASTEXITCODE" }

# Preserve editable .uasset inside repo
$authoredAsset = Join-Path $WorkRoot 'Plugins\RuneSchemaRegionBridge\Content\Blueprints\BP_RegionBridgeVolume.uasset'
$editableDest = Join-Path $contentRoot 'EditablePlugin\RuneSchemaRegionBridge\Content\Blueprints'
New-Item -ItemType Directory -Path $editableDest -Force | Out-Null
Copy-Item -LiteralPath $authoredAsset -Destination (Join-Path $editableDest 'BP_RegionBridgeVolume.uasset') -Force

Write-Host '=== 3. Cook /RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume ===' -ForegroundColor Cyan
$cookOut = Join-Path $WorkRoot 'Cooked'
if (Test-Path $cookOut) { Remove-Item -Recurse -Force $cookOut }
& $editorCmd $uproject -run=Cook -TargetPlatform=Windows `
    -PACKAGE=/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume `
    -cooksinglepackagenorefs -CookSkipRequests -SkipHardReferences -SkipSoftReferences `
    "-OutputDir=$cookOut\[Platform]" `
    -ddc=InstalledNoZenLocalFallback -unattended -nop4 -nosplash -nullrhi -nosound -stdout -FullStdOutLogOutput
if ($LASTEXITCODE -ne 0) { throw "Cook failed with exit code $LASTEXITCODE" }

Write-Host '=== 4. Pack legacy pak and convert to UE 5.6 Zen IoStore ===' -ForegroundColor Cyan
$stage = Join-Path $WorkRoot 'Stage'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Path $stage -Force | Out-Null

$cookedPluginRoot = Join-Path $cookOut 'Windows\RegionBridgeCook\Plugins\RuneSchemaRegionBridge\Content\Blueprints'
$cookedFiles = Get-ChildItem -LiteralPath $cookedPluginRoot -Filter 'BP_RegionBridgeVolume.*' | Sort-Object Name
if ($cookedFiles.Count -eq 0) { throw "No cooked BP_RegionBridgeVolume files found under $cookedPluginRoot" }

$lines = [System.Collections.Generic.List[string]]::new()
foreach ($f in $cookedFiles) {
    $lines.Add('"' + $f.FullName + '" "../../../RSDragonwilds/Plugins/RuneSchemaRegionBridge/Content/Blueprints/' + $f.Name + '"')
}
$upluginSrc = Join-Path $WorkRoot 'Plugins\RuneSchemaRegionBridge\RuneSchemaRegionBridge.uplugin'
$lines.Add('"' + $upluginSrc + '" "../../../RSDragonwilds/Plugins/RuneSchemaRegionBridge/RuneSchemaRegionBridge.uplugin"')

$receiptStage = Join-Path $stage 'SharedPackageReceipt.json'
@{
    content_plugin = 'RuneSchemaRegionBridge'
    packages = @('/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume')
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
    Packages = @('/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume')
    ParentClass = '/Script/Engine.TriggerBox'
    Callbacks = @('RS_OnRegionEntered', 'RS_OnRegionExited')
    Containers = $containers
}
$receiptPath = Join-Path $contentRoot 'CONTENT-RECEIPT.json'
$receipt | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $receiptPath -Encoding UTF8
Write-Host "DONE: Packed RuneSchemaRegionBridge_P triplet and wrote $receiptPath" -ForegroundColor Green
