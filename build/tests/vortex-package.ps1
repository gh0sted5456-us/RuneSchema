$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$repo=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$temporaryBase=[IO.Path]::GetFullPath([IO.Path]::GetTempPath())
$fixture=[IO.Path]::GetFullPath((Join-Path $temporaryBase ('RuneSchemaVortexContract-'+[Guid]::NewGuid().ToString('N'))))
$payload=Join-Path $fixture 'RuneSchema'
function Need([bool]$condition,[string]$message){if(!$condition){throw $message}}
function Put([string]$relative,[string]$value='fixture'){$path=Join-Path $payload $relative;New-Item -ItemType Directory -Path (Split-Path -Parent $path) -Force | Out-Null;[IO.File]::WriteAllText($path,$value)}
try{
    Put 'dlls/main.dll'
    Put 'dlls/plugins/RSNetworking/plugin.json' '{}';Put 'dlls/plugins/RuneSchema.RegistryBridge/plugin.json' '{}'
    foreach($extension in @('pak','ucas','utoc')){Put "dlls/plugins/RSNetworking/paks/Networking/Networking_P.$extension";Put "dlls/plugins/RuneSchema.RegistryBridge/paks/RegistryBridge/RegistryBridge_P.$extension"}
    Put 'dlls/plugins/RSNetworking/paks/RegistryBridge/RegistryBridge_P.pak' 'retired partial duplicate'
    $helpyFixture=Join-Path $fixture 'Helpy'
    function PutHelpy([string]$relative,[string]$value='fixture'){$path=Join-Path $helpyFixture $relative;New-Item -ItemType Directory -Path (Split-Path -Parent $path) -Force | Out-Null;[IO.File]::WriteAllText($path,$value)}
    PutHelpy 'Helpy.exe' 'optional desktop fixture'
    PutHelpy 'Helpy.dll' 'helpy bridge fixture'
    PutHelpy 'SDL3.dll' 'controller runtime fixture'
    PutHelpy 'plugin.json' '{"Id":"RuneSchema.Helpy","Version":"0.0.0.1","EntryPoint":"Helpy.dll"}'
    PutHelpy 'plugins/RuneSchema.HUD/plugin.json' '{"Id":"RuneSchema.HUD","Host":"helpy"}';PutHelpy 'plugins/RuneSchema.HUD/dll/RuneSchema.HUD.dll' 'shared HUD fixture'
    PutHelpy 'plugins/RuneSchema.RecoveryVault/plugin.json' '{"Id":"RuneSchema.RecoveryVault","Host":"helpy"}';PutHelpy 'plugins/RuneSchema.RecoveryVault/dll/RuneSchema.RecoveryVault.dll' 'vault fixture'
    PutHelpy 'plugins/RuneSchema.Wiki/plugin.json' '{"Id":"RuneSchema.Wiki","Host":"helpy"}';PutHelpy 'plugins/RuneSchema.Wiki/dll/RuneSchema.Wiki.dll' 'wiki fixture'
    PutHelpy 'plugins/RuneSchema.Achievements/plugin.json' '{"Id":"RuneSchema.Achievements","Host":"helpy"}';PutHelpy 'plugins/RuneSchema.Achievements/dll/RuneSchema.Achievements.dll' 'achievements fixture'
    PutHelpy 'plugins/RuneSchema.ModMenu2/plugin.json' '{"Id":"RuneSchema.ModMenu2","Host":"helpy"}';PutHelpy 'plugins/RuneSchema.ModMenu2/dll/RuneSchema.ModMenu2.dll' 'modmenu2 fixture'
    $output=Join-Path $fixture 'Vortex.zip'
    & (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath $output -Version '0.0.0.1' | Out-Null
    $stream=[IO.File]::OpenRead($output);$zip=New-Object IO.Compression.ZipArchive($stream,[IO.Compression.ZipArchiveMode]::Read,$false)
    function ReadEntry([string]$name){$entry=$zip.GetEntry($name);Need ($null -ne $entry) "Missing archive entry: $name";$reader=New-Object IO.StreamReader($entry.Open());try{$reader.ReadToEnd()}finally{$reader.Dispose()}}
    try{
        $instructions=@(ConvertFrom-Json (ReadEntry 'vortex_override_instructions.json'))
        Need ($instructions.Count -eq 1 -and $instructions[0].type -eq 'setmodtype' -and $instructions[0].value -eq 'runescapedragonwilds-root') 'Override must only set the game-root mod type; the FOMOD chooses files'
        [xml]$config=ReadEntry 'fomod/ModuleConfig.xml';[xml]$info=ReadEntry 'fomod/info.xml'
        Need ($info.fomod.Version -eq '0.0.0.1') 'FOMOD info must carry the package version'

        $steps=@($config.config.installSteps.installStep)
        Need (($steps.name -join ',') -eq 'Player or Server,Steam or Game Pass,Steam Operating System,Server Operating System') 'Installer must ask target first, then only applicable storefront/OS questions'
        Need ($null -eq $steps[0].visible) 'Target step must always be visible'
        $expectedChoices=@('Player,Server','Steam,Game Pass','Windows,Linux / Proton','Windows,Linux')
        $expectedFlags=@('target','storefront','playerOs','serverOs')
        for($i=0;$i -lt $steps.Count;$i++){
            $group=$steps[$i].optionalFileGroups.group
            Need ($group.type -eq 'SelectExactlyOne') 'Exactly one choice is required per visible step'
            Need ((@($group.plugins.plugin).name -join ',') -eq $expectedChoices[$i]) 'Unexpected installer choices'
            foreach($plugin in @($group.plugins.plugin)){
                Need ($null -eq $plugin.files) 'Choices only set flags'
                Need ($plugin.conditionFlags.flag.name -eq $expectedFlags[$i]) 'Choice sets the wrong flag'
            }
        }
        function Matches-Flags($dependency,$flags){
            foreach($condition in @($dependency.flagDependency)){if($flags[$condition.flag] -ne $condition.value){return $false}}
            return $true
        }
        $routes=@(
            @{Flags=@{target='Player';storefront='Steam';playerOs='Windows'};Visible='Player or Server,Steam or Game Pass,Steam Operating System';Bin='Win64'},
            @{Flags=@{target='Player';storefront='Steam';playerOs='Linux'};Visible='Player or Server,Steam or Game Pass,Steam Operating System';Bin='Win64'},
            @{Flags=@{target='Player';storefront='GamePass'};Visible='Player or Server,Steam or Game Pass';Bin='WinGDK'},
            @{Flags=@{target='Server';serverOs='Windows'};Visible='Player or Server,Server Operating System';Bin='Win64'},
            @{Flags=@{target='Server';serverOs='Linux'};Visible='Player or Server,Server Operating System';Bin='Win64'},
            # Hidden choices retained after Back must not select a second destination.
            @{Flags=@{target='Server';serverOs='Linux';storefront='GamePass';playerOs='Windows'};Visible='Player or Server,Server Operating System';Bin='Win64'},
            @{Flags=@{target='Player';storefront='GamePass';playerOs='Linux';serverOs='Windows'};Visible='Player or Server,Steam or Game Pass';Bin='WinGDK'}
        )
        Need (@($config.config.conditionalFileInstalls.patterns.pattern).Count -eq 5) 'Expected five complete install routes'
        foreach($route in $routes){
            $visible=@($steps|Where-Object {$null -eq $_.visible -or (Matches-Flags $_.visible $route.Flags)})
            Need (($visible.name -join ',') -eq $route.Visible) 'Wrong step visibility for route'
            $matching=@($config.config.conditionalFileInstalls.patterns.pattern|Where-Object {Matches-Flags $_.dependencies $route.Flags})
            Need ($matching.Count -eq 1) 'Each completed route must select exactly one framework install'
            $folders=@($matching[0].files.folder)
            Need ($folders.Count -eq 1 -and $folders[0].source -eq 'RuneSchema' -and $folders[0].destination -eq "RSDragonwilds\Binaries\$($route.Bin)\ue4ss\Mods\RuneSchema") 'Route must copy only the full RuneSchema folder to the correct Mods directory'
        }
        foreach($flags in @(@{target='Player'},@{target='Player';storefront='Steam'},@{target='Server'})){
            Need (@($config.config.conditionalFileInstalls.patterns.pattern|Where-Object {Matches-Flags $_.dependencies $flags}).Count -eq 0) 'Incomplete choices must not choose an install destination'
        }
        Need ($steps[3].optionalFileGroups.group.plugins.plugin[1].description.Contains('Proton/Wine')) 'Linux server choice must explain its Windows server prerequisite'
        Need (@($zip.Entries|Where-Object {$_.FullName -match 'UE4SS_Signatures|RuneSchema-GamePass|RuneSchema-Proton'}).Count -eq 0) 'UE4SS signatures and setup tools are separate prerequisites'

        $required=@($config.config.requiredInstallFiles.file)
        Need ($required.Count -eq 3) 'FOMOD requires the PAK note, empty marker and override file'
        Need (@($required|Where-Object {$_.source -eq 'RuneSchema-Paks.keep' -and $_.destination -eq 'RSDragonwilds\Content\Paks\~mods\.keep'}).Count -eq 1) 'Empty marker must deploy to ordinary PAK mods'
        Need ($null -ne $zip.GetEntry('RuneSchema-Paks.keep') -and $zip.GetEntry('RuneSchema-Paks.keep').Length -eq 0) 'PAK folder marker must be empty'
        Need ((ReadEntry 'INSTALL.txt').Contains('If Vortex shows Default, select Root Folder (the game-root mod type)')) 'Installer must explain the game-root fallback'
        Need (@($required|Where-Object {$_.source -eq 'RuneSchema-Paks-README.txt' -and $_.destination -eq 'RSDragonwilds\Content\Paks\~mods\RuneSchema-README.txt'}).Count -eq 1) 'Only the explanatory note belongs in ordinary PAK mods'
        Need (@($required|Where-Object {$_.source -eq 'vortex_override_instructions.json' -and $_.destination -eq 'vortex_override_instructions.json'}).Count -eq 1) 'FOMOD must pass the override file through to Vortex'
        foreach($name in @('RuneSchema/dlls/main.dll','RuneSchema/mods/.keep')){Need ($null -ne $zip.GetEntry($name)) "Framework file missing: $name"}
        foreach($entry in $zip.Entries){Need (!$entry.FullName.Contains('..') -and !$entry.FullName.StartsWith('/')) 'Unsafe archive path'}
        Need (@($zip.Entries|Where-Object {$_.FullName -like '*plugins/RSNetworking/paks/RegistryBridge/*'}).Count -eq 0) 'Retired duplicate must not be packaged'
        Need (@($zip.Entries|Where-Object {$_.Name -like 'RegistryBridge_P.*'}).Count -eq 3) 'One complete canonical bridge triplet required'
        Need (@($zip.Entries|Where-Object {$_.Name -in @('UE4SS.dll','dinput8.dll','dwmapi.dll')}).Count -eq 0) 'Framework package must not replace the loader'
        Need (@($zip.Entries|Where-Object {$_.Name -eq 'Helpy.exe' -or $_.FullName -like 'RuneSchema/Helpy/*'}).Count -eq 0) 'Core RuneSchema Vortex archive must exclude Helpy (packaged separately)'
    }finally{$zip.Dispose();$stream.Dispose()}

    # Separate Helpy FOMOD + manual drop-in contract verification (Option A split)
    $helpyVortexOut=Join-Path $fixture 'Helpy-Vortex.zip'
    $helpyManualOut=Join-Path $fixture 'Helpy-Manual.zip'
    & (Join-Path $repo 'build/package-helpy-vortex.ps1') -HelpyRoot $helpyFixture -OutputPath $helpyVortexOut -ManualOutputPath $helpyManualOut -Version '0.0.0.1' | Out-Null
    $hStream=[IO.File]::OpenRead($helpyVortexOut);$hZip=New-Object IO.Compression.ZipArchive($hStream,[IO.Compression.ZipArchiveMode]::Read,$false)
    function ReadHelpyEntry([string]$name){$entry=$hZip.GetEntry($name);Need ($null -ne $entry) "Missing Helpy archive entry: $name";$reader=New-Object IO.StreamReader($entry.Open());try{$reader.ReadToEnd()}finally{$reader.Dispose()}}
    try{
        $hInst=@(ConvertFrom-Json (ReadHelpyEntry 'vortex_override_instructions.json'))
        Need ($hInst.Count -eq 1 -and $hInst[0].type -eq 'setmodtype' -and $hInst[0].value -eq 'runescapedragonwilds-root') 'Helpy FOMOD must set the game-root mod type'
        [xml]$hConfig=ReadHelpyEntry 'fomod/ModuleConfig.xml';[xml]$hInfo=ReadHelpyEntry 'fomod/info.xml'
        Need ($hInfo.fomod.Version -eq '0.0.0.1') 'Helpy FOMOD info must carry the package version'
        $hSteps=@($hConfig.config.installSteps.installStep)
        Need (($hSteps.name -join ',') -eq 'Player or Server,Steam or Game Pass,Steam Operating System,Server Operating System,Helpy Components') 'Helpy FOMOD must present platform steps plus Helpy Components'
        Need ($hSteps[4].optionalFileGroups.group.type -eq 'SelectAny') 'Helpy Components must allow selecting any combination of optional plugins'
        $hCompPlugins=@($hSteps[4].optionalFileGroups.group.plugins.plugin)
        Need ($hCompPlugins.Count -eq 5) 'Expected all five optional Helpy plugins in Helpy Components step'
        foreach($cp in $hCompPlugins){Need ($cp.typeDescriptor.type.name -eq 'Recommended') 'Optional Helpy plugins should default to Recommended'}
        $hRequired=@($hConfig.config.requiredInstallFiles.file)
        Need ($hRequired.Count -eq 1 -and $hRequired[0].source -eq 'vortex_override_instructions.json') 'Helpy FOMOD must not collide with Core ~mods markers'
        foreach($route in $routes){
            $flagsWithPlugins=@{} + $route.Flags + @{plugin_RuneSchema_HUD='On';plugin_RuneSchema_RecoveryVault='On';plugin_RuneSchema_Wiki='On';plugin_RuneSchema_Achievements='On';plugin_RuneSchema_ModMenu2='On'}
            $hMatching=@($hConfig.config.conditionalFileInstalls.patterns.pattern|Where-Object {Matches-Flags $_.dependencies $flagsWithPlugins})
            Need ($hMatching.Count -eq 6) 'Each completed Helpy route with all 5 plugins enabled must select HelpyCore plus 5 plugins'
            $coreDest="RSDragonwilds\Binaries\$($route.Bin)\ue4ss\Mods\RuneSchema\Helpy"
            Need (@($hMatching|Where-Object {$_.files.folder.source -eq 'HelpyCore' -and $_.files.folder.destination -eq $coreDest}).Count -eq 1) "HelpyCore must target $coreDest"
            Need (@($hMatching|Where-Object {$_.files.folder.source -eq 'HelpyPlugins\RuneSchema.HUD' -and $_.files.folder.destination -eq "$coreDest\plugins\RuneSchema.HUD"}).Count -eq 1) 'Helpy plugin must route beneath RuneSchema\Helpy\plugins'
            $coreOnlyMatching=@($hConfig.config.conditionalFileInstalls.patterns.pattern|Where-Object {Matches-Flags $_.dependencies $route.Flags})
            Need ($coreOnlyMatching.Count -eq 1 -and $coreOnlyMatching[0].files.folder.source -eq 'HelpyCore') 'Disabling optional plugins must install only HelpyCore'
        }
        Need (@($hZip.Entries|Where-Object {$_.Name -in @('main.dll','UE4SS.dll','dinput8.dll','dwmapi.dll','settings.ini','modmenu2.key')}).Count -eq 0) 'Helpy archive must never ship Core DLLs, user settings, or activation keys'
        Need ($null -ne $hZip.GetEntry('HelpyCore/Helpy.exe') -and $null -ne $hZip.GetEntry('HelpyCore/Helpy.dll') -and $null -ne $hZip.GetEntry('HelpyCore/SDL3.dll')) 'HelpyCore binaries missing'
    }finally{$hZip.Dispose();$hStream.Dispose()}

    $hmStream=[IO.File]::OpenRead($helpyManualOut);$hmZip=New-Object IO.Compression.ZipArchive($hmStream,[IO.Compression.ZipArchiveMode]::Read,$false)
    try{
        Need ($null -ne $hmZip.GetEntry('RuneSchema/Helpy/Helpy.exe') -and $null -ne $hmZip.GetEntry('RuneSchema/Helpy/Helpy.dll') -and $null -ne $hmZip.GetEntry('RuneSchema/Helpy/plugins/RuneSchema.HUD/dll/RuneSchema.HUD.dll')) 'Helpy manual drop-in archive must extract directly under RuneSchema/Helpy/'
        Need (@($hmZip.Entries|Where-Object {$_.Name -like '*.key'}).Count -eq 0) 'Helpy manual archive must never include private .key files'
    }finally{$hmZip.Dispose();$hmStream.Dispose()}

    # Refuse private activation keys in Helpy packaging
    PutHelpy 'plugins/RuneSchema.ModMenu2/modmenu2.key' 'private key fixture'
    $keyRejected=$false
    try{& (Join-Path $repo 'build/package-helpy-vortex.ps1') -HelpyRoot $helpyFixture -OutputPath (Join-Path $fixture 'helpy-key.zip') | Out-Null}catch{$keyRejected=$true}
    Need ($keyRejected -and !(Test-Path -LiteralPath (Join-Path $fixture 'helpy-key.zip'))) 'Helpy packaging must refuse private .key files'
    Remove-Item -LiteralPath (Join-Path $helpyFixture 'plugins/RuneSchema.ModMenu2/modmenu2.key')

    # Primary merged Core + Helpy payload FOMOD contract verification
    $mergedFixture=Join-Path $fixture 'RuneSchemaMerged'
    Copy-Item -LiteralPath $payload -Destination $mergedFixture -Recurse
    Copy-Item -LiteralPath $helpyFixture -Destination (Join-Path $mergedFixture 'Helpy') -Recurse
    $mergedOut=Join-Path $fixture 'Merged-Vortex.zip'
    & (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $mergedFixture -OutputPath $mergedOut -Version '0.0.0.1' | Out-Null
    $mStream=[IO.File]::OpenRead($mergedOut);$mZip=New-Object IO.Compression.ZipArchive($mStream,[IO.Compression.ZipArchiveMode]::Read,$false)
    function ReadMergedEntry([string]$name){$entry=$mZip.GetEntry($name);Need ($null -ne $entry) "Missing merged archive entry: $name";$reader=New-Object IO.StreamReader($entry.Open());try{$reader.ReadToEnd()}finally{$reader.Dispose()}}
    try{
        [xml]$mConfig=ReadMergedEntry 'fomod/ModuleConfig.xml';[xml]$mInfo=ReadMergedEntry 'fomod/info.xml'
        Need ($mInfo.fomod.Name -eq 'RuneSchema 0.0.0.1') 'Merged FOMOD name must identify the primary RuneSchema package'
        $mSteps=@($mConfig.config.installSteps.installStep)
        Need ($mSteps.Count -eq 4) 'Primary merged FOMOD installs the unified RuneSchema payload via the 4 platform steps'
        Need ($null -ne $mZip.GetEntry('RuneSchema/dlls/main.dll') -and $null -ne $mZip.GetEntry('RuneSchema/Helpy/Helpy.exe') -and $null -ne $mZip.GetEntry('RuneSchema/Helpy/Helpy.dll') -and $null -ne $mZip.GetEntry('RuneSchema/Helpy/plugins/RuneSchema.HUD/dll/RuneSchema.HUD.dll')) 'Primary merged FOMOD must have Core and Helpy already merged inside RuneSchema/'
        Need (@($mZip.Entries|Where-Object {$_.FullName -like 'HelpyCore/*' -or $_.FullName -like 'HelpyPlugins/*'}).Count -eq 0) 'Primary merged FOMOD must not split Helpy outside the RuneSchema/ payload'
        Need (@($mZip.Entries|Where-Object {$_.Name -like '*.key'}).Count -eq 0) 'Primary merged FOMOD must never leak private .key files'
    }finally{$mZip.Dispose();$mStream.Dispose()}

    # Combined Core + Helpy FOMOD contract verification (optional -HelpyRoot mode)
    $combinedOut=Join-Path $fixture 'Combined-Vortex.zip'
    & (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -HelpyRoot $helpyFixture -OutputPath $combinedOut -Version '0.0.0.1' | Out-Null
    $cStream=[IO.File]::OpenRead($combinedOut);$cZip=New-Object IO.Compression.ZipArchive($cStream,[IO.Compression.ZipArchiveMode]::Read,$false)
    function ReadCombinedEntry([string]$name){$entry=$cZip.GetEntry($name);Need ($null -ne $entry) "Missing combined archive entry: $name";$reader=New-Object IO.StreamReader($entry.Open());try{$reader.ReadToEnd()}finally{$reader.Dispose()}}
    try{
        $cInst=@(ConvertFrom-Json (ReadCombinedEntry 'vortex_override_instructions.json'))
        Need ($cInst.Count -eq 1 -and $cInst[0].type -eq 'setmodtype' -and $cInst[0].value -eq 'runescapedragonwilds-root') 'Combined FOMOD must set the game-root mod type'
        [xml]$cConfig=ReadCombinedEntry 'fomod/ModuleConfig.xml';[xml]$cInfo=ReadCombinedEntry 'fomod/info.xml'
        Need ($cInfo.fomod.Version -eq '0.0.0.1') 'Combined FOMOD info must carry the package version'
        $cSteps=@($cConfig.config.installSteps.installStep)
        Need ($cSteps.Count -eq 5 -and $cSteps[4].name -eq 'Helpy Companion & Plugins') 'Combined FOMOD must add Step 5 for Helpy Companion & Plugins'
        Need ($cSteps[4].optionalFileGroups.group.type -eq 'SelectAny') 'Combined Step 5 must allow selecting any combination of Helpy components'
        Need (@($cSteps[4].optionalFileGroups.group.plugins.plugin).Count -eq 6) 'Combined Step 5 must list Helpy Core plus all 5 plugins'
        foreach($route in $routes){
            $allFlags=@{} + $route.Flags + @{helpy_core='On';plugin_RuneSchema_HUD='On';plugin_RuneSchema_RecoveryVault='On';plugin_RuneSchema_Wiki='On';plugin_RuneSchema_Achievements='On';plugin_RuneSchema_ModMenu2='On'}
            $cMatching=@($cConfig.config.conditionalFileInstalls.patterns.pattern|Where-Object {Matches-Flags $_.dependencies $allFlags})
            Need ($cMatching.Count -eq 7) 'Combined route with all Helpy components must match Core + HelpyCore + 5 plugins'
            $coreOnly=@($cConfig.config.conditionalFileInstalls.patterns.pattern|Where-Object {Matches-Flags $_.dependencies $route.Flags})
            Need ($coreOnly.Count -eq 1 -and $coreOnly[0].files.folder.source -eq 'RuneSchema') 'Unchecking Helpy Core in Combined FOMOD must install Core only'
        }
        Need ($null -ne $cZip.GetEntry('RuneSchema/dlls/main.dll') -and $null -ne $cZip.GetEntry('HelpyCore/Helpy.exe') -and $null -ne $cZip.GetEntry('HelpyPlugins/RuneSchema.HUD/dll/RuneSchema.HUD.dll')) 'Combined FOMOD must bundle Core, HelpyCore, and HelpyPlugins'
        Need (@($cZip.Entries|Where-Object {$_.Name -like '*.key'}).Count -eq 0) 'Combined FOMOD must never leak private .key files'
    }finally{$cZip.Dispose();$cStream.Dispose()}

    # End-to-end test of Check-GamePassUE4SS.ps1 against a mock WinGDK install
    $gpMock=Join-Path $fixture 'XboxGames/RuneScape Dragonwilds/Content/RSDragonwilds/Binaries/WinGDK'
    New-Item -ItemType Directory -Path (Join-Path $gpMock 'ue4ss/Mods/RuneSchema/dlls') -Force | Out-Null
    New-Item -ItemType Directory -Path (Join-Path $gpMock 'ue4ss/Mods/RuneSchema/tools/gamepass') -Force | Out-Null
    [IO.File]::WriteAllText((Join-Path $gpMock 'dwmapi.dll'),'MZ')
    [IO.File]::WriteAllText((Join-Path $gpMock 'ue4ss/UE4SS.dll'),'MZ')
    [IO.File]::WriteAllText((Join-Path $gpMock 'ue4ss/Mods/mods.txt'),"RuneSchema : 1`r`n")
    [IO.File]::WriteAllText((Join-Path $gpMock 'ue4ss/Mods/RuneSchema/dlls/main.dll'),'MZ')
    Copy-Item (Join-Path $repo 'source/gamepass/Check-GamePassUE4SS.ps1') (Join-Path $gpMock 'ue4ss/Mods/RuneSchema/tools/gamepass/Check-GamePassUE4SS.ps1')
    $gpChecker=Join-Path $gpMock 'ue4ss/Mods/RuneSchema/tools/gamepass/Check-GamePassUE4SS.ps1'
    & powershell -NoProfile -ExecutionPolicy Bypass -File $gpChecker 2>&1 | Out-Null
    Need ($LASTEXITCODE -ne 0) 'Check-GamePassUE4SS.ps1 must fail when mandatory StaticConstructObject.lua is missing'
    New-Item -ItemType Directory -Path (Join-Path $gpMock 'ue4ss/UE4SS_Signatures') -Force | Out-Null
    [IO.File]::WriteAllText((Join-Path $gpMock 'ue4ss/UE4SS_Signatures/StaticConstructObject.lua'),'-- test')
    & powershell -NoProfile -ExecutionPolicy Bypass -File $gpChecker 2>&1 | Out-Null
    Need ($LASTEXITCODE -eq 0) 'Check-GamePassUE4SS.ps1 must succeed when WinGDK UE4SS + mandatory StaticConstructObject.lua are present'

    # End-to-end test of Proton shell scripts (when POSIX sh is available, e.g. Git Bash)
    $shExe=@('C:\Program Files\Git\bin\sh.exe','C:\Program Files\Git\usr\bin\sh.exe') | Where-Object { Test-Path $_ } | Select-Object -First 1
    if($shExe){
        $steamMock=Join-Path $fixture 'steamapps'
        $win64Mock=Join-Path $steamMock 'common/RuneScape Dragonwilds/RSDragonwilds/Binaries/Win64'
        $pfxMock=Join-Path $steamMock 'compatdata/1374490/pfx'
        New-Item -ItemType Directory -Path (Join-Path $win64Mock 'ue4ss/Mods/RuneSchema/dlls') -Force | Out-Null
        New-Item -ItemType Directory -Path (Join-Path $win64Mock 'ue4ss/Mods/RuneSchema/tools/proton') -Force | Out-Null
        New-Item -ItemType Directory -Path $pfxMock -Force | Out-Null
        [IO.File]::WriteAllText((Join-Path $steamMock 'appmanifest_1374490.acf'),'"AppState" { "appid" "1374490" "installdir" "RuneScape Dragonwilds" }')
        [IO.File]::WriteAllText((Join-Path $win64Mock 'RSDragonwilds-Win64-Shipping.exe'),'MZ')
        [IO.File]::WriteAllText((Join-Path $win64Mock 'RSDragonwildsServer-Win64-Shipping.exe'),'MZ')
        [IO.File]::WriteAllText((Join-Path $win64Mock 'dwmapi.dll'),'MZ')
        [IO.File]::WriteAllText((Join-Path $win64Mock 'ue4ss/UE4SS.dll'),'MZ')
        [IO.File]::WriteAllText((Join-Path $win64Mock 'ue4ss/Mods/RuneSchema/dlls/main.dll'),'MZ')
        [IO.File]::WriteAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt'),"ExistingMod : 1`n")
        [IO.File]::WriteAllText((Join-Path $pfxMock 'user.reg'),"WINE REGISTRY Version 2`n`n[Software\\\\Wine\\\\Direct3D]`n`"renderer`"=`"vulkan`"`n")
        $utf8NoBom=New-Object Text.UTF8Encoding($false)
        foreach($s in @('proton-setup.sh','use-ue4ss-dwmapi.sh')){
            $src=Join-Path $repo "source/proton/$s"
            $dst=Join-Path $win64Mock "ue4ss/Mods/RuneSchema/tools/proton/$s"
            [IO.File]::WriteAllText($dst,([IO.File]::ReadAllText($src).Replace("`r`n","`n")),$utf8NoBom)
        }
        $setupPath=(Join-Path $win64Mock 'ue4ss/Mods/RuneSchema/tools/proton/proton-setup.sh').Replace('\','/')
        $dwmapiPath=(Join-Path $win64Mock 'ue4ss/Mods/RuneSchema/tools/proton/use-ue4ss-dwmapi.sh').Replace('\','/')
        function Invoke-ShQuiet([string[]]$ShArgs){
            $prev=$ErrorActionPreference
            try{$ErrorActionPreference='Continue';& $shExe @ShArgs 2>&1 | Out-Null}finally{$ErrorActionPreference=$prev}
        }
        Invoke-ShQuiet @($setupPath,'--fix','--force')
        $modsContent=[IO.File]::ReadAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt'))
        $regContent=[IO.File]::ReadAllText((Join-Path $pfxMock 'user.reg'))
        Need ($modsContent.Contains('ExistingMod : 1') -and $modsContent.Contains('RuneSchema : 1')) 'proton-setup.sh --fix must enable RuneSchema while preserving existing mods'
        Need ($regContent.Contains('AppDefaults\\RSDragonwilds-Win64-Shipping.exe\\DllOverrides') -and $regContent.Contains('AppDefaults\\RSDragonwildsServer-Win64-Shipping.exe\\DllOverrides') -and $regContent.Contains('"dwmapi"="native,builtin"')) 'proton-setup.sh --fix must configure dwmapi override for both game and dedicated server'
        # Verify re-running --fix NEVER clobbers mods or registry keys added after the first run
        [IO.File]::AppendAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt'),"LaterUserMod : 1`n")
        [IO.File]::AppendAllText((Join-Path $pfxMock 'user.reg'),"`n[Software\\\\Wine\\\\LaterKey]`n`"keep`"=`"yes`"`n")
        $modsNoRs=([IO.File]::ReadAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt')) -replace 'RuneSchema\s*:\s*1','RuneSchema : 0')
        [IO.File]::WriteAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt'),$modsNoRs,$utf8NoBom)
        Invoke-ShQuiet @($setupPath,'--fix','--force')
        $modsAfter=[IO.File]::ReadAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt'))
        $regAfter=[IO.File]::ReadAllText((Join-Path $pfxMock 'user.reg'))
        Need ($modsAfter.Contains('LaterUserMod : 1') -and $modsAfter.Contains('RuneSchema : 1')) 'Re-running proton-setup.sh --fix must not overwrite later mods from .before-runeschema'
        Need ($regAfter.Contains('LaterKey')) 'Re-running proton-setup.sh --fix must not overwrite later user.reg edits from .before-runeschema'
        # Verify use-ue4ss-dwmapi.sh --revert and --apply round-trip cleanly
        Invoke-ShQuiet @($dwmapiPath,'--revert')
        $regReverted=[IO.File]::ReadAllText((Join-Path $pfxMock 'user.reg'))
        Need (!$regReverted.Contains('"dwmapi"="native,builtin"') -and $regReverted.Contains('LaterKey')) 'use-ue4ss-dwmapi.sh --revert must remove dwmapi overrides while keeping other registry keys'
        Invoke-ShQuiet @($dwmapiPath,'--apply','--force')
        $regReapplied=[IO.File]::ReadAllText((Join-Path $pfxMock 'user.reg'))
        Need ($regReapplied.Contains('"dwmapi"="native,builtin"') -and $regReapplied.Contains('LaterKey')) 'use-ue4ss-dwmapi.sh --apply must re-apply dwmapi overrides for game and server'
    }

    $desktop=Join-Path $fixture 'desktop.zip'
    & (Join-Path $repo 'build/package-helpy-desktop.ps1') -Executable (Join-Path $helpyFixture 'Helpy.exe') -OutputPath $desktop|Out-Null
    $stream=[IO.File]::OpenRead($desktop);$zip=New-Object IO.Compression.ZipArchive($stream,[IO.Compression.ZipArchiveMode]::Read,$false)
    try{Need ($null -ne $zip.GetEntry('Helpy.exe') -and $null -ne $zip.GetEntry('HELPY-STANDALONE.md') -and $null -ne $zip.GetEntry('LICENSE')) 'Optional desktop archive includes executable, setup guide and license';Need (@($zip.Entries|Where-Object {$_.Name -in @('main.dll','RuneSchema.Helpy.dll')}).Count -eq 0) 'Optional archive must not silently replace runtime DLLs'}finally{$zip.Dispose();$stream.Dispose()}
    Put 'dlls/plugins/RSNetworking/dll/Packed.dll' ('MZ'+('.'*200)+'UPX0');$rejected=$false
    try{& (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath (Join-Path $fixture 'packed.zip') | Out-Null}catch{$rejected=$true}
    Need ($rejected -and !(Test-Path -LiteralPath (Join-Path $fixture 'packed.zip'))) 'UPX-packed DLLs must be refused'
    Remove-Item -LiteralPath (Join-Path $payload 'dlls/plugins/RSNetworking/dll/Packed.dll')
    Put 'RuneSchema.log' 'private runtime data';$rejected=$false
    try{& (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath (Join-Path $fixture 'bad.zip') | Out-Null}catch{$rejected=$true}
    Need $rejected 'Runtime logs must not leak into release archives'
    Write-Output 'Vortex Player/Server routes, Steam/Game Pass choices, OS visibility, stale-choice isolation, separate UE4SS setup, helper contracts, uncompressed-DLL, complete-container and privacy checks passed.'
}finally{
    if(!$fixture.StartsWith($temporaryBase.TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or !(Split-Path $fixture -Leaf).StartsWith('RuneSchemaVortexContract-')){throw 'Refusing cleanup outside private test root'}
    if(Test-Path -LiteralPath $fixture){Remove-Item -LiteralPath $fixture -Recurse -Force}
}
