$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression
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
        $group=$config.config.installSteps.installStep.optionalFileGroups.group
        Need ($group.type -eq 'SelectExactlyOne') 'Exactly one storefront must be chosen'
        $choices=@{};foreach($plugin in @($group.plugins.plugin)){$choices[$plugin.name]=@($plugin.files.folder)}
        foreach($store in @(@('Steam','Win64'),@('Game Pass','WinGDK'))){
            $folders=$choices[$store[0]]
            Need ($folders.Count -eq 1 -and $folders[0].source -eq 'RuneSchema' -and $folders[0].destination -eq "RSDragonwilds\Binaries\$($store[1])\ue4ss\Mods\RuneSchema") "$($store[0]) must install the whole framework into its UE4SS Mods folder"
        }
        Need ($choices.Count -eq 2) 'Only Steam and Game Pass are offered'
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
