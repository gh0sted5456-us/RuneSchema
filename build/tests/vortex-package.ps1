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
    # A synthetic Wine compatibility archive, as package-wine-compat.ps1 produces.
    $wine=Join-Path $fixture 'Wine.zip'
    $wineZip=[IO.Compression.ZipFile]::Open($wine,[IO.Compression.ZipArchiveMode]::Create)
    try{foreach($pair in @(@('RuneSchema/dlls/main.dll','unpacked core'),@('RuneSchema/settings/WINE-COMPATIBILITY.json','{}'),@('RuneSchema/tools/proton/check-ue4ss-abi.py','checker'))){$entry=$wineZip.CreateEntry($pair[0]);$writer=New-Object IO.StreamWriter($entry.Open());try{$writer.Write($pair[1])}finally{$writer.Dispose()}}}finally{$wineZip.Dispose()}
    $plain=Join-Path $fixture 'VortexWindowsOnly.zip'
    & (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath $plain -Version '0.0.0.1' | Out-Null
    $stream=[IO.File]::OpenRead($plain);$zip=New-Object IO.Compression.ZipArchive($stream,[IO.Compression.ZipArchiveMode]::Read,$false)
    try{
        $entry=$zip.GetEntry('fomod/ModuleConfig.xml');$reader=New-Object IO.StreamReader($entry.Open());try{[xml]$config=$reader.ReadToEnd()}finally{$reader.Dispose()}
        Need (@($config.config.installSteps.installStep).Count -eq 1) 'Without a Proton archive only the store is asked'
        Need (@($config.config.conditionalFileInstalls.patterns.pattern).Count -eq 2) 'Without a Proton archive each store installs the Windows tree'
        Need (@($zip.Entries|Where-Object {$_.FullName -like 'RuneSchema-Proton/*'}).Count -eq 0) 'No Proton tree without a Proton archive'
    }finally{$zip.Dispose();$stream.Dispose()}
    $output=Join-Path $fixture 'Vortex.zip'
    & (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath $output -Version '0.0.0.1' -ProtonArchive $wine | Out-Null
    $stream=[IO.File]::OpenRead($output);$zip=New-Object IO.Compression.ZipArchive($stream,[IO.Compression.ZipArchiveMode]::Read,$false)
    function ReadEntry([string]$name){$entry=$zip.GetEntry($name);Need ($null -ne $entry) "Missing archive entry: $name";$reader=New-Object IO.StreamReader($entry.Open());try{$reader.ReadToEnd()}finally{$reader.Dispose()}}
    try{
        $instructions=@(ConvertFrom-Json (ReadEntry 'vortex_override_instructions.json'))
        Need ($instructions.Count -eq 1 -and $instructions[0].type -eq 'setmodtype' -and $instructions[0].value -eq 'dinput') 'Override must only set the game-root mod type; the FOMOD chooses files'
        [xml]$config=ReadEntry 'fomod/ModuleConfig.xml';[xml]$info=ReadEntry 'fomod/info.xml'
        Need ($info.fomod.Version -eq '0.0.0.1') 'FOMOD info must carry the package version'
        $steps=@($config.config.installSteps.installStep)
        Need ($steps.Count -eq 2 -and $steps[0].name -eq 'Store' -and $steps[1].name -eq 'System') 'FOMOD asks the store, then the system'
        $flags=@{}
        foreach($step in $steps){
            $group=$step.optionalFileGroups.group
            Need ($group.type -eq 'SelectExactlyOne') "Exactly one $($step.name) choice is required"
            foreach($plugin in @($group.plugins.plugin)){Need ($null -eq $plugin.files) 'Choices only set flags';$flags[$plugin.name]=$plugin.conditionFlags.flag}
        }
        Need ((($flags.Keys|Sort-Object) -join ',') -eq 'Game Pass,Linux / Proton,Steam,Windows') 'Offered choices differ'
        Need ($flags['Steam'].name -eq 'store' -and $flags['Steam'].'#text' -eq 'Win64' -and $flags['Game Pass'].'#text' -eq 'WinGDK') 'Store flags differ'
        Need ($flags['Windows'].name -eq 'system' -and $flags['Windows'].'#text' -eq 'Windows' -and $flags['Linux / Proton'].'#text' -eq 'Proton') 'System flags differ'
        $installs=@{}
        foreach($pattern in @($config.config.conditionalFileInstalls.patterns.pattern)){
            Need ($pattern.dependencies.operator -eq 'And') 'Patterns need both choices'
            $key=(@($pattern.dependencies.flagDependency|ForEach-Object {"$($_.flag)=$($_.value)"})|Sort-Object) -join ';'
            $folders=@($pattern.files.folder);Need ($folders.Count -eq 1) 'One complete framework tree per pattern'
            $installs[$key]="$($folders[0].source)>$($folders[0].destination)"
        }
        Need ($installs.Count -eq 4) 'Every store/system combination installs exactly one tree'
        foreach($case in @(@('Win64','Windows','RuneSchema'),@('Win64','Proton','RuneSchema-Proton'),@('WinGDK','Windows','RuneSchema'),@('WinGDK','Proton','RuneSchema-Proton'))){
            Need ($installs["store=$($case[0]);system=$($case[1])"] -eq "$($case[2])>RSDragonwilds\Binaries\$($case[0])\ue4ss\Mods\RuneSchema") "Wrong install for $($case[0]) / $($case[1])"
        }
        foreach($name in @('RuneSchema-Proton/dlls/main.dll','RuneSchema-Proton/settings/WINE-COMPATIBILITY.json','RuneSchema-Proton/tools/proton/check-ue4ss-abi.py','RuneSchema-Proton/mods/.keep')){Need ($null -ne $zip.GetEntry($name)) "Proton tree missing: $name"}
        Need ((ReadEntry 'RuneSchema-Proton/dlls/main.dll') -eq 'unpacked core') 'Proton tree must come from the Wine archive'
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
    Put 'RuneSchema.log' 'private runtime data';$rejected=$false
    try{& (Join-Path $repo 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath (Join-Path $fixture 'bad.zip') | Out-Null}catch{$rejected=$true}
    Need $rejected 'Runtime logs must not leak into release archives'
    Write-Output 'Vortex package destination, complete-container and privacy checks passed.'
}finally{
    if(!$fixture.StartsWith($temporaryBase.TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or !(Split-Path $fixture -Leaf).StartsWith('RuneSchemaVortexContract-')){throw 'Refusing cleanup outside private test root'}
    if(Test-Path -LiteralPath $fixture){Remove-Item -LiteralPath $fixture -Recurse -Force}
}
