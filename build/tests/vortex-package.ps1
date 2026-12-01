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
    Put 'dlls/main.dll';Put 'plugins/RuneSchema.Helpy/dll/RuneSchema.Helpy.dll'
    Put 'plugins/RuneSchema.Helpy/dll/Helpy.exe' 'optional desktop fixture'
    Put 'plugins/RuneSchema.Helpy/dll/SDL3.dll' 'controller runtime fixture'
    Put 'plugins/RuneSchema.HUD/plugin.json' '{"Id":"RuneSchema.HUD"}';Put 'plugins/RuneSchema.HUD/dll/RuneSchema.HUD.dll' 'shared HUD fixture'
    Put 'plugins/RSNetworking/plugin.json' '{}';Put 'plugins/RuneSchema.RegistryBridge/plugin.json' '{}'
    foreach($extension in @('pak','ucas','utoc')){Put "plugins/RSNetworking/paks/Networking/Networking_P.$extension";Put "plugins/RuneSchema.RegistryBridge/paks/RegistryBridge/RegistryBridge_P.$extension"}
    Put 'plugins/RSNetworking/paks/RegistryBridge/RegistryBridge_P.pak' 'retired partial duplicate'
    $output=Join-Path $fixture 'Vortex.zip'
    & (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath $output -Version '0.0.0.1' | Out-Null
    $stream=[IO.File]::OpenRead($output);$zip=New-Object IO.Compression.ZipArchive($stream,[IO.Compression.ZipArchiveMode]::Read,$false)
    function ReadEntry([string]$name){$entry=$zip.GetEntry($name);Need ($null -ne $entry) "Missing archive entry: $name";$reader=New-Object IO.StreamReader($entry.Open());try{$reader.ReadToEnd()}finally{$reader.Dispose()}}
    try{
        $instructions=@(ConvertFrom-Json (ReadEntry 'vortex_override_instructions.json'))
        Need ($instructions.Count -eq 1 -and $instructions[0].type -eq 'setmodtype' -and $instructions[0].value -eq 'dinput') 'Override must only set the game-root mod type; the FOMOD chooses files'
        [xml]$config=ReadEntry 'fomod/ModuleConfig.xml';[xml]$info=ReadEntry 'fomod/info.xml'
        Need ($info.fomod.Version -eq '0.0.0.1') 'FOMOD info must carry the package version'

        # Three-step FOMOD: Operating System -> Windows Edition (Windows only) / Linux / Proton Setup (Linux only)
        $steps=@($config.config.installSteps.installStep)
        Need ($steps.Count -eq 3 -and $steps[0].name -eq 'Operating System' -and $steps[1].name -eq 'Windows Edition' -and $steps[2].name -eq 'Linux / Proton Setup') 'FOMOD asks Operating System, then Windows Edition or Linux / Proton Setup'
        Need ($null -eq $steps[0].visible) 'Operating System step is always visible'
        Need ($steps[1].visible.flagDependency.flag -eq 'os' -and $steps[1].visible.flagDependency.value -eq 'Windows') 'Windows Edition step must be visible only for Windows'
        Need ($steps[2].visible.flagDependency.flag -eq 'os' -and $steps[2].visible.flagDependency.value -eq 'Linux') 'Linux / Proton Setup step must be visible only for Linux'

        # Step 1: Operating System
        $osGroup=$steps[0].optionalFileGroups.group
        Need ($osGroup.type -eq 'SelectExactlyOne') 'Exactly one OS choice is required'
        $osFlags=@{}
        foreach($plugin in @($osGroup.plugins.plugin)){Need ($null -eq $plugin.files) 'OS choices only set flags';Need ($plugin.conditionFlags.flag.name -eq 'os') 'OS choices set the os flag';$osFlags[$plugin.name]=$plugin.conditionFlags.flag.'#text'}
        Need ($osFlags.Count -eq 2 -and $osFlags['Windows'] -eq 'Windows' -and $osFlags['Linux (Steam / Proton / Steam Deck)'] -eq 'Linux') 'OS choices differ'

        # Step 2: Windows Edition (Steam Universal + Server vs Xbox Game Pass WinGDK + mandatory signatures)
        $winGroup=$steps[1].optionalFileGroups.group
        Need ($winGroup.type -eq 'SelectExactlyOne') 'Exactly one Windows edition choice is required'
        $winFlags=@{};$winDesc=@{}
        foreach($plugin in @($winGroup.plugins.plugin)){
            Need ($null -eq $plugin.files) 'Windows choices only set flags'
            Need ($plugin.conditionFlags.flag.name -eq 'windowsEdition') 'Windows choices set the windowsEdition flag'
            $winFlags[$plugin.name]=$plugin.conditionFlags.flag.'#text'
            $winDesc[$plugin.conditionFlags.flag.'#text']=$plugin.description
        }
        Need ($winFlags.Count -eq 2 -and $winFlags['Steam / Epic / Dedicated Server (Universal)'] -eq 'Steam' -and $winFlags['Xbox Game Pass (WinGDK)'] -eq 'GamePass') 'Windows edition choices differ'
        Need ($winDesc['Steam'].Contains('Dedicated Server') -and $winDesc['Steam'].Contains('Win64')) 'Steam choice explains universal client + server Win64 coverage'
        Need ($winDesc['GamePass'].Contains('WinGDK') -and $winDesc['GamePass'].Contains('UE4SS_Signatures') -and $winDesc['GamePass'].Contains('StaticConstructObject.lua')) 'Game Pass choice explains WinGDK differences and mandatory UE4SS signatures'

        # Step 3: Linux / Proton Setup (UE4SS 4.0 dwmapi.dll setup script vs Steam launch option)
        $protonGroup=$steps[2].optionalFileGroups.group
        Need ($protonGroup.type -eq 'SelectExactlyOne') 'Exactly one Proton setup choice is required'
        $protonFlags=@{};$protonDesc=@{}
        foreach($plugin in @($protonGroup.plugins.plugin)){
            Need ($plugin.conditionFlags.flag.name -eq 'proton') 'Proton choices set the proton flag'
            $protonFlags[$plugin.name]=$plugin.conditionFlags.flag.'#text'
            $protonDesc[$plugin.conditionFlags.flag.'#text']=$plugin.description
        }
        Need ($protonFlags.Count -eq 2 -and $protonFlags['UE4SS 4.0 dwmapi.dll setup script (recommended)'] -eq 'Script' -and $protonFlags['Steam launch option'] -eq 'LaunchOption') 'Proton setup choices differ'
        Need ($protonDesc['Script'].Contains('proton-setup.sh --fix') -and $protonDesc['Script'].Contains('use-ue4ss-dwmapi.sh --apply') -and $protonDesc['Script'].Contains('Dedicated Server')) 'Proton script choice explains game + server UE4SS 4.0 dwmapi.dll setup'
        Need ($protonDesc['LaunchOption'].Contains('WINEDLLOVERRIDES') -and $protonDesc['LaunchOption'].Contains('--no-prefix')) 'Proton launch option choice explains WINEDLLOVERRIDES and --no-prefix'

        # Conditional file installs
        $installs=@{};$nextSteps=@{}
        foreach($pattern in @($config.config.conditionalFileInstalls.patterns.pattern)){
            $deps=@($pattern.dependencies.flagDependency)
            $key=($deps | ForEach-Object {"$($_.flag)=$($_.value)"}) -join '&'
            if($pattern.files.folder){
                $installs[$key]=(@($pattern.files.folder)|ForEach-Object {"$($_.source)>$($_.destination)"}) -join ';'
            }else{
                $file=@($pattern.files.file);Need ($file.Count -eq 1) 'Next-step pattern installs one note'
                $nextSteps[$key]="$($file[0].source)>$($file[0].destination)"
            }
        }
        Need ($installs['os=Windows&windowsEdition=Steam'] -eq 'RuneSchema>RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema') 'Wrong Windows Steam/Server install'
        Need ($installs['os=Windows&windowsEdition=GamePass'] -eq 'RuneSchema>RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema;RuneSchema-GamePass>RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema') 'Wrong Windows Game Pass install'
        Need ($installs['os=Linux'] -eq 'RuneSchema>RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema;RuneSchema-Proton>RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema') 'Wrong Linux/Proton install'
        foreach($flag in @('Script','LaunchOption')){
            Need ($nextSteps["os=Linux&proton=$flag"] -eq "RuneSchema-Proton-$flag/NEXT-STEP.txt>RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema\tools\proton\NEXT-STEP.txt") "Wrong next-step note for $flag"
        }
        Need ((ReadEntry 'RuneSchema-Proton-Script/NEXT-STEP.txt').Contains('use-ue4ss-dwmapi.sh --apply') -and (ReadEntry 'RuneSchema-Proton-LaunchOption/NEXT-STEP.txt').Contains('--no-prefix')) 'Next-step notes describe the chosen Proton method'

        # Proton and Game Pass trees only add files; never overwrite framework files.
        $proton=@($zip.Entries|Where-Object {$_.FullName -like 'RuneSchema-Proton/*'}|ForEach-Object {$_.FullName.Substring('RuneSchema-Proton/'.Length)})
        Need ((($proton|Sort-Object) -join ',') -eq 'mods/.keep,tools/proton/check-ue4ss-abi.py,tools/proton/proton-setup.sh,tools/proton/README.txt,tools/proton/use-ue4ss-dwmapi.sh') "Proton tree differs: $($proton -join ',')"
        $gp=@($zip.Entries|Where-Object {$_.FullName -like 'RuneSchema-GamePass/*'}|ForEach-Object {$_.FullName.Substring('RuneSchema-GamePass/'.Length)})
        Need ((($gp|Sort-Object) -join ',') -eq 'mods/.keep,tools/gamepass/Check-GamePassUE4SS.ps1,tools/gamepass/GAMEPASS-SIGNATURES.txt') "Game Pass tree differs: $($gp -join ',')"
        foreach($scriptName in @('RuneSchema-Proton/tools/proton/proton-setup.sh','RuneSchema-Proton/tools/proton/use-ue4ss-dwmapi.sh')){
            $body=ReadEntry $scriptName
            Need (!$body.Contains("`r")) "$scriptName must have Unix LF line endings"
            Need ($body.StartsWith('#!/bin/sh')) "$scriptName must be a POSIX shell script"
        }

        $required=@($config.config.requiredInstallFiles.file)
        Need ($required.Count -eq 2) 'FOMOD requires only the PAK note and the override file'
        Need (@($required|Where-Object {$_.source -eq 'RuneSchema-Paks-README.txt' -and $_.destination -eq 'RSDragonwilds\Content\Paks\~mods\RuneSchema-README.txt'}).Count -eq 1) 'Only the explanatory note belongs in ordinary PAK mods'
        Need (@($required|Where-Object {$_.source -eq 'vortex_override_instructions.json' -and $_.destination -eq 'vortex_override_instructions.json'}).Count -eq 1) 'FOMOD must pass the override file through to Vortex'
        foreach($name in @('RuneSchema/dlls/main.dll','RuneSchema/plugins/RuneSchema.HUD/dll/RuneSchema.HUD.dll','RuneSchema/mods/.keep')){Need ($null -ne $zip.GetEntry($name)) "Framework file missing: $name"}
        foreach($entry in $zip.Entries){Need (!$entry.FullName.Contains('..') -and !$entry.FullName.StartsWith('/')) 'Unsafe archive path'}
        Need (@($zip.Entries|Where-Object {$_.FullName -like '*plugins/RSNetworking/paks/RegistryBridge/*'}).Count -eq 0) 'Retired duplicate must not be packaged'
        Need (@($zip.Entries|Where-Object {$_.Name -like 'RegistryBridge_P.*'}).Count -eq 3) 'One complete canonical bridge triplet required'
        Need (@($zip.Entries|Where-Object {$_.Name -in @('UE4SS.dll','dinput8.dll','dwmapi.dll')}).Count -eq 0) 'Framework package must not replace the loader'
        Need (@($zip.Entries|Where-Object {$_.Name -eq 'Helpy.exe'}).Count -eq 1) 'The complete runtime includes the primary Helpy application'
    }finally{$zip.Dispose();$stream.Dispose()}

    # Optional GamePassSignaturesRoot bundling contract
    $sigDir=Join-Path $fixture 'gp-sigs';New-Item -ItemType Directory -Path $sigDir -Force | Out-Null
    [IO.File]::WriteAllText((Join-Path $sigDir 'StaticConstructObject.lua'),'-- fixture')
    $withSigs=Join-Path $fixture 'Vortex-WithSigs.zip'
    & (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath $withSigs -Version '0.0.0.1' -GamePassSignaturesRoot $sigDir | Out-Null
    $stream=[IO.File]::OpenRead($withSigs);$zip=New-Object IO.Compression.ZipArchive($stream,[IO.Compression.ZipArchiveMode]::Read,$false)
    try{
        Need ($null -ne $zip.GetEntry('RuneSchema-GamePass-Signatures/StaticConstructObject.lua')) 'Bundled Game Pass signature must be present when GamePassSignaturesRoot is supplied'
        [xml]$sigConfig=(New-Object IO.StreamReader($zip.GetEntry('fomod/ModuleConfig.xml').Open())).ReadToEnd()
        $gpPattern=@($sigConfig.config.conditionalFileInstalls.patterns.pattern | Where-Object {(@($_.dependencies.flagDependency)|ForEach-Object {"$($_.flag)=$($_.value)"}) -join '&' -eq 'os=Windows&windowsEdition=GamePass'})[0]
        $gpFolders=(@($gpPattern.files.folder)|ForEach-Object {"$($_.source)>$($_.destination)"}) -join ';'
        Need ($gpFolders.Contains('RuneSchema-GamePass-Signatures>RSDragonwilds\Binaries\WinGDK\ue4ss\UE4SS_Signatures')) 'Bundled Game Pass signatures must install into WinGDK UE4SS_Signatures'
    }finally{$zip.Dispose();$stream.Dispose()}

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
        & $shExe $setupPath --fix --force 2>&1 | Out-Null
        $modsContent=[IO.File]::ReadAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt'))
        $regContent=[IO.File]::ReadAllText((Join-Path $pfxMock 'user.reg'))
        Need ($modsContent.Contains('ExistingMod : 1') -and $modsContent.Contains('RuneSchema : 1')) 'proton-setup.sh --fix must enable RuneSchema while preserving existing mods'
        Need ($regContent.Contains('AppDefaults\\RSDragonwilds-Win64-Shipping.exe\\DllOverrides') -and $regContent.Contains('AppDefaults\\RSDragonwildsServer-Win64-Shipping.exe\\DllOverrides') -and $regContent.Contains('"dwmapi"="native,builtin"')) 'proton-setup.sh --fix must configure dwmapi override for both game and dedicated server'
        # Verify re-running --fix NEVER clobbers mods or registry keys added after the first run
        [IO.File]::AppendAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt'),"LaterUserMod : 1`n")
        [IO.File]::AppendAllText((Join-Path $pfxMock 'user.reg'),"`n[Software\\\\Wine\\\\LaterKey]`n`"keep`"=`"yes`"`n")
        $modsNoRs=([IO.File]::ReadAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt')) -replace 'RuneSchema\s*:\s*1','RuneSchema : 0')
        [IO.File]::WriteAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt'),$modsNoRs,$utf8NoBom)
        & $shExe $setupPath --fix --force 2>&1 | Out-Null
        $modsAfter=[IO.File]::ReadAllText((Join-Path $win64Mock 'ue4ss/Mods/mods.txt'))
        $regAfter=[IO.File]::ReadAllText((Join-Path $pfxMock 'user.reg'))
        Need ($modsAfter.Contains('LaterUserMod : 1') -and $modsAfter.Contains('RuneSchema : 1')) 'Re-running proton-setup.sh --fix must not overwrite later mods from .before-runeschema'
        Need ($regAfter.Contains('LaterKey')) 'Re-running proton-setup.sh --fix must not overwrite later user.reg edits from .before-runeschema'
        # Verify use-ue4ss-dwmapi.sh --revert and --apply round-trip cleanly
        & $shExe $dwmapiPath --revert 2>&1 | Out-Null
        $regReverted=[IO.File]::ReadAllText((Join-Path $pfxMock 'user.reg'))
        Need (!$regReverted.Contains('"dwmapi"="native,builtin"') -and $regReverted.Contains('LaterKey')) 'use-ue4ss-dwmapi.sh --revert must remove dwmapi overrides while keeping other registry keys'
        & $shExe $dwmapiPath --apply --force 2>&1 | Out-Null
        $regReapplied=[IO.File]::ReadAllText((Join-Path $pfxMock 'user.reg'))
        Need ($regReapplied.Contains('"dwmapi"="native,builtin"') -and $regReapplied.Contains('LaterKey')) 'use-ue4ss-dwmapi.sh --apply must re-apply dwmapi overrides for game and server'
    }

    $desktop=Join-Path $fixture 'desktop.zip'
    & (Join-Path $repo 'build/package-helpy-desktop.ps1') -Executable (Join-Path $payload 'plugins/RuneSchema.Helpy/dll/Helpy.exe') -OutputPath $desktop|Out-Null
    $stream=[IO.File]::OpenRead($desktop);$zip=New-Object IO.Compression.ZipArchive($stream,[IO.Compression.ZipArchiveMode]::Read,$false)
    try{Need ($null -ne $zip.GetEntry('Helpy.exe') -and $null -ne $zip.GetEntry('HELPY-STANDALONE.md') -and $null -ne $zip.GetEntry('LICENSE')) 'Optional desktop archive includes executable, setup guide and license';Need (@($zip.Entries|Where-Object {$_.Name -in @('main.dll','RuneSchema.Helpy.dll')}).Count -eq 0) 'Optional archive must not silently replace runtime DLLs'}finally{$zip.Dispose();$stream.Dispose()}
    Put 'plugins/RuneSchema.HUD/dll/Packed.dll' ('MZ'+('.'*200)+'UPX0');$rejected=$false
    try{& (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath (Join-Path $fixture 'packed.zip') | Out-Null}catch{$rejected=$true}
    Need ($rejected -and !(Test-Path -LiteralPath (Join-Path $fixture 'packed.zip'))) 'UPX-packed DLLs must be refused'
    Remove-Item -LiteralPath (Join-Path $payload 'plugins/RuneSchema.HUD/dll/Packed.dll')
    Put 'RuneSchema.log' 'private runtime data';$rejected=$false
    try{& (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath (Join-Path $fixture 'bad.zip') | Out-Null}catch{$rejected=$true}
    Need $rejected 'Runtime logs must not leak into release archives'
    Write-Output 'Vortex FOMOD (Windows Steam/GamePass + Linux Proton), dwmapi.dll scripts, Game Pass signature verifier, uncompressed-DLL, complete-container and privacy checks passed.'
}finally{
    if(!$fixture.StartsWith($temporaryBase.TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or !(Split-Path $fixture -Leaf).StartsWith('RuneSchemaVortexContract-')){throw 'Refusing cleanup outside private test root'}
    if(Test-Path -LiteralPath $fixture){Remove-Item -LiteralPath $fixture -Recurse -Force}
}
