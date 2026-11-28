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
        $steps=@($config.config.installSteps.installStep)
        Need ($steps.Count -eq 2 -and $steps[0].name -eq 'Game' -and $steps[1].name -eq 'Proton') 'FOMOD asks the game version, then (Linux only) how UE4SS starts'
        # The Proton step is shown only after the Linux choice.
        Need ($null -eq $steps[0].visible -and $steps[1].visible.flagDependency.flag -eq 'game' -and $steps[1].visible.flagDependency.value -eq 'Proton') 'Proton step must be visible only for Linux'
        $startGroup=$steps[1].optionalFileGroups.group
        Need ($startGroup.type -eq 'SelectExactlyOne') 'Exactly one Proton start choice is required'
        $starts=@{};foreach($plugin in @($startGroup.plugins.plugin)){Need ($plugin.conditionFlags.flag.name -eq 'proton') 'Start choices set the proton flag';$starts[$plugin.name]=$plugin.conditionFlags.flag.'#text'}
        Need ($starts['Setup script (recommended)'] -eq 'Script' -and $starts['Steam launch option'] -eq 'LaunchOption' -and $starts.Count -eq 2) 'Proton start choices differ'
        Need ((@($startGroup.plugins.plugin)[0].description).Contains('proton-setup.sh --fix') -and (@($startGroup.plugins.plugin)[1].description).Contains('WINEDLLOVERRIDES')) 'Start choices explain what to do next'
        $group=$steps[0].optionalFileGroups.group
        Need ($group.type -eq 'SelectExactlyOne') 'Exactly one game choice is required'
        $flags=@{}
        foreach($plugin in @($group.plugins.plugin)){Need ($null -eq $plugin.files) 'Choices only set flags';Need ($plugin.conditionFlags.flag.name -eq 'game') 'Choices set the game flag';$flags[$plugin.name]=$plugin.conditionFlags.flag.'#text'}
        Need ((($flags.Keys|Sort-Object) -join ',') -eq 'Game Pass,Steam on Linux / Steam Deck,Steam on Windows') 'Offered choices differ'
        Need ($flags['Steam on Windows'] -eq 'Steam' -and $flags['Steam on Linux / Steam Deck'] -eq 'Proton' -and $flags['Game Pass'] -eq 'GamePass') 'Game flags differ'
        $installs=@{};$nextSteps=@{}
        foreach($pattern in @($config.config.conditionalFileInstalls.patterns.pattern)){
            $dependency=@($pattern.dependencies.flagDependency)
            if($dependency.Count -eq 1){
                Need ($dependency[0].flag -eq 'game') 'Framework patterns depend on the game choice only'
                $installs[$dependency[0].value]=(@($pattern.files.folder)|ForEach-Object {"$($_.source)>$($_.destination)"}) -join ';'
            }else{
                Need ($dependency.Count -eq 2 -and $dependency[0].flag -eq 'game' -and $dependency[0].value -eq 'Proton' -and $dependency[1].flag -eq 'proton') 'Start patterns need the Linux choice and a start choice'
                $file=@($pattern.files.file);Need ($file.Count -eq 1 -and $null -eq $pattern.files.folder) 'A start choice adds one note'
                $nextSteps[$dependency[1].value]="$($file[0].source)>$($file[0].destination)"
            }
        }
        Need ($installs.Count -eq 3) 'Every game choice installs files'
        foreach($flag in @('Script','LaunchOption')){
            Need ($nextSteps[$flag] -eq "RuneSchema-Proton-$flag/NEXT-STEP.txt>RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema\tools\proton\NEXT-STEP.txt") "Wrong next-step note for $flag"
        }
        Need ((ReadEntry 'RuneSchema-Proton-Script/NEXT-STEP.txt').Contains('proton-setup.sh --fix') -and (ReadEntry 'RuneSchema-Proton-LaunchOption/NEXT-STEP.txt').Contains('--no-prefix')) 'Next-step notes describe the chosen way'
        Need ($installs['Steam'] -eq 'RuneSchema>RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema') 'Wrong Steam on Windows install'
        Need ($installs['Proton'] -eq 'RuneSchema>RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema;RuneSchema-Proton>RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema') 'Linux installs the same framework plus the Proton tools'
        Need ($installs['GamePass'] -eq 'RuneSchema>RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema') 'Wrong Game Pass install'
        # The Proton tree only adds files; it never replaces framework files.
        $proton=@($zip.Entries|Where-Object {$_.FullName -like 'RuneSchema-Proton/*'}|ForEach-Object {$_.FullName.Substring('RuneSchema-Proton/'.Length)})
        Need ((($proton|Sort-Object) -join ',') -eq 'mods/.keep,tools/proton/check-ue4ss-abi.py,tools/proton/proton-setup.sh,tools/proton/README.txt') "Proton tree differs: $($proton -join ',')"
        Need (!(ReadEntry 'RuneSchema-Proton/tools/proton/proton-setup.sh').Contains("`r")) 'The setup script must have Unix line endings'
        Need ((ReadEntry 'RuneSchema-Proton/tools/proton/proton-setup.sh').StartsWith('#!/bin/sh')) 'The setup script is a POSIX shell script'
        $required=@($config.config.requiredInstallFiles.file)
        Need ($required.Count -eq 2) 'FOMOD requires only the PAK note and the override file'
        Need (@($required|Where-Object {$_.source -eq 'RuneSchema-Paks-README.txt' -and $_.destination -eq 'RSDragonwilds\Content\Paks\~mods\RuneSchema-README.txt'}).Count -eq 1) 'Only the explanatory note belongs in ordinary PAK mods'
        # Vortex reads the override only from installer output, then strips it before deployment.
        Need (@($required|Where-Object {$_.source -eq 'vortex_override_instructions.json' -and $_.destination -eq 'vortex_override_instructions.json'}).Count -eq 1) 'FOMOD must pass the override file through to Vortex'
        foreach($name in @('RuneSchema/dlls/main.dll','RuneSchema/plugins/RuneSchema.HUD/dll/RuneSchema.HUD.dll','RuneSchema/mods/.keep')){Need ($null -ne $zip.GetEntry($name)) "Framework file missing: $name"}
        foreach($entry in $zip.Entries){Need (!$entry.FullName.Contains('..') -and !$entry.FullName.StartsWith('/')) 'Unsafe archive path'}
        Need (@($zip.Entries|Where-Object {$_.FullName -like '*plugins/RSNetworking/paks/RegistryBridge/*'}).Count -eq 0) 'Retired duplicate must not be packaged'
        Need (@($zip.Entries|Where-Object {$_.Name -like 'RegistryBridge_P.*'}).Count -eq 3) 'One complete canonical bridge triplet required'
        Need (@($zip.Entries|Where-Object {$_.Name -in @('UE4SS.dll','dinput8.dll')}).Count -eq 0) 'Framework package must not replace the loader'
        Need (@($zip.Entries|Where-Object {$_.Name -eq 'Helpy.exe'}).Count -eq 1) 'The complete runtime includes the primary Helpy application'
    }finally{$zip.Dispose();$stream.Dispose()}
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
    Write-Output 'Vortex package destination, Proton tools, uncompressed-DLL, complete-container and privacy checks passed.'
}finally{
    if(!$fixture.StartsWith($temporaryBase.TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or !(Split-Path $fixture -Leaf).StartsWith('RuneSchemaVortexContract-')){throw 'Refusing cleanup outside private test root'}
    if(Test-Path -LiteralPath $fixture){Remove-Item -LiteralPath $fixture -Recurse -Force}
}
