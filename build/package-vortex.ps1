[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$RuneSchemaRoot,
    [Parameter(Mandatory=$true)][string]$OutputPath,
    [string]$Version='',
    # Holds source/proton (setup script, README) and build/check-ue4ss-abi.py,
    # which the FOMOD's Linux / Steam Deck choice adds under tools/proton.
    [string]$RepositoryRoot=(Split-Path -Parent $PSScriptRoot)
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root=[IO.Path]::GetFullPath((Resolve-Path -LiteralPath $RuneSchemaRoot).Path).TrimEnd('\','/')
$output=[IO.Path]::GetFullPath($OutputPath)
if($output.StartsWith($root+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Output must be outside the framework input'}
if(Test-Path -LiteralPath $output){throw 'Output archive already exists'}
if(!(Test-Path -LiteralPath (Join-Path $root 'dlls/main.dll') -PathType Leaf) -or !((Test-Path -LiteralPath (Join-Path $root 'plugins') -PathType Container) -or (Test-Path -LiteralPath (Join-Path $root 'dlls/plugins') -PathType Container))){throw 'Use a clean full-framework release payload'}
$files=New-Object 'System.Collections.Generic.List[object]'
$queue=New-Object 'System.Collections.Generic.Stack[string]';$queue.Push($root)
$names=New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
$triplets=@{}
$canonical=(Test-Path -LiteralPath (Join-Path $root 'plugins/RuneSchema.RegistryBridge/paks/RegistryBridge') -PathType Container) -or (Test-Path -LiteralPath (Join-Path $root 'dlls/plugins/RuneSchema.RegistryBridge/paks/RegistryBridge') -PathType Container)
while($queue.Count){
    $directory=$queue.Pop()
    if((Get-Item -LiteralPath $directory -Force).Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Reparse directories are not release inputs'}
    foreach($item in Get-ChildItem -LiteralPath $directory -Force){
        if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw "Reparse entry is not a release input: $($item.Name)"}
        $relative=$item.FullName.Substring($root.Length+1).Replace('\','/')
        if($canonical -and ($relative -match '^(?i:(dlls/)?plugins/RSNetworking/paks/RegistryBridge)(/|$)')){continue}
        if($item.PSIsContainer){$queue.Push($item.FullName);continue}
        if($relative -match '^(?i:cache|profiles|backups)/' -or $item.Extension -in @('.log','.dmp','.sav','.jsonl') -or $relative.StartsWith('mods/',[StringComparison]::OrdinalIgnoreCase)){throw "Use a clean release payload; runtime/user file found: $relative"}
        if($item.Name -eq '__folder_managed_by_vortex'){continue}
        if(!$names.Add($relative)){throw "Case-colliding release path: $relative"}
        # One package serves Windows and Proton, so no DLL may carry a UPX loader.
        if($item.Extension -ieq '.dll'){
            $head=New-Object byte[] 4096;$read=[IO.File]::OpenRead($item.FullName);try{$count=$read.Read($head,0,$head.Length)}finally{$read.Dispose()}
            if([Text.Encoding]::ASCII.GetString($head,0,$count).Contains('UPX0')){throw "Release DLLs must be uncompressed: $relative is UPX-packed"}
        }
        if($relative -match '^(?i:plugins|dlls/plugins|Helpy/plugins)/.+/(?i:paks)/.+\.(?i:pak|ucas|utoc)$'){
            $key=$relative.Substring(0,$relative.LastIndexOf('.')).ToLowerInvariant()
            $bit=switch($item.Extension.ToLowerInvariant()){'.pak'{1};'.ucas'{2};'.utoc'{4}}
            $triplets[$key]=([int]$triplets[$key] -bor $bit)
        }
        $files.Add([pscustomobject]@{Path=$item.FullName;Relative=$relative})
    }
}
foreach($key in $triplets.Keys){if($triplets[$key] -ne 7){throw "Incomplete release container: $key"}}
if($canonical -and !($triplets.Keys | Where-Object {$_ -match '^(dlls/)?plugins/runeschema[.]registrybridge/paks/registrybridge/'})){throw 'Canonical shared registry container is missing'}
# One archive serves both storefronts. Its FOMOD step chooses the UE4SS Mods
# folder (Steam: Win64, Game Pass: WinGDK). Vortex merges the override file
# with the FOMOD's output and applies setmodtype afterwards, so the FOMOD
# destinations resolve from the game root. Vortex finds the override file only
# among the installer's output, so the FOMOD must install it; Vortex then
# removes it before deployment.
$storefronts=[ordered]@{'Steam'='Win64';'Game Pass'='WinGDK'}
$destinations=@($storefronts.Values|ForEach-Object {"RSDragonwilds/Binaries/$_/ue4ss/Mods/RuneSchema"})
$paksNote='RSDragonwilds/Content/Paks/~mods/RuneSchema-README.txt'
$instructions=New-Object 'System.Collections.Generic.List[object]'
$instructions.Add(@{type='setmodtype';value='dinput'})
function ConvertTo-XmlText([string]$value){[Security.SecurityElement]::Escape($value)}
function ConvertTo-FomodPath([string]$value){$value.Replace('/','\')}
$parent=Split-Path -Parent $output;New-Item -ItemType Directory -Path $parent -Force | Out-Null
$temporary=Join-Path $parent ('.vortex-'+[Guid]::NewGuid().ToString('N')+'.zip')
$utf8=New-Object Text.UTF8Encoding($false)
$stream=$null;$archive=$null
try{
    $stream=[IO.File]::Open($temporary,[IO.FileMode]::CreateNew,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
    $archive=New-Object IO.Compression.ZipArchive($stream,[IO.Compression.ZipArchiveMode]::Create,$false)
    foreach($file in $files | Sort-Object Relative){
        $source='RuneSchema/'+$file.Relative
        $entry=$archive.CreateEntry($source,[IO.Compression.CompressionLevel]::Optimal)
        $write=$entry.Open();$read=[IO.File]::OpenRead($file.Path)
        try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
    }
    # Proton gets the same framework plus tools/proton; nothing is overwritten.
    $protonTools=[ordered]@{
        'proton-setup.sh'=(Join-Path $RepositoryRoot 'source/proton/proton-setup.sh');
        'README.txt'=(Join-Path $RepositoryRoot 'source/proton/README.txt');
        'check-ue4ss-abi.py'=(Join-Path $RepositoryRoot 'build/check-ue4ss-abi.py')
    }
    foreach($tool in $protonTools.Keys){
        if(!(Test-Path -LiteralPath $protonTools[$tool] -PathType Leaf)){throw "Proton tool is missing: $($protonTools[$tool])"}
        if($names.Contains("tools/proton/$tool")){throw "The framework input already has tools/proton/$tool"}
        $entry=$archive.CreateEntry("RuneSchema-Proton/tools/proton/$tool",[IO.Compression.CompressionLevel]::Optimal)
        # Unix line endings, so sh runs the script on Linux.
        $bytes=[IO.File]::ReadAllBytes($protonTools[$tool]);if($tool -like '*.sh'){$bytes=$utf8.GetBytes($utf8.GetString($bytes).Replace("`r`n","`n"))}
        $write=$entry.Open();try{$write.Write($bytes,0,$bytes.Length)}finally{$write.Dispose()}
    }
    # Each choice names a store folder and the trees it installs there.
    $games=[ordered]@{
        'Steam on Windows'=@{Flag='Steam';Folder='Win64';Trees=@('RuneSchema');Text='Installs into RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema.'};
        'Steam on Linux / Steam Deck'=@{Flag='Proton';Folder='Win64';Trees=@('RuneSchema','RuneSchema-Proton');Text='For Proton. Installs into RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema and adds tools/proton. The next step asks how UE4SS should start.'};
        'Game Pass'=@{Flag='GamePass';Folder='WinGDK';Trees=@('RuneSchema');Text='Installs into RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema.'}
    }
    $locations=($storefronts.Keys|ForEach-Object {"  ${_}: RSDragonwilds/Binaries/$($storefronts[$_])/ue4ss/Mods/RuneSchema"}) -join "`r`n"
    $gameChoices=foreach($game in $games.Keys){
@"
          <plugin name="$(ConvertTo-XmlText $game)">
            <description>$(ConvertTo-XmlText ($games[$game].Text+' UE4SS must already be installed there.'))</description>
            <conditionFlags><flag name="game">$($games[$game].Flag)</flag></conditionFlags>
            <typeDescriptor><type name="Optional" /></typeDescriptor>
          </plugin>
"@
    }
    $patterns=foreach($game in $games.Keys){
        $target=ConvertTo-XmlText (ConvertTo-FomodPath "RSDragonwilds/Binaries/$($games[$game].Folder)/ue4ss/Mods/RuneSchema")
        $folders=($games[$game].Trees|ForEach-Object {"          <folder source=`"$_`" destination=`"$target`" priority=`"0`" />"}) -join "`r`n"
@"
      <pattern>
        <dependencies operator="And">
          <flagDependency flag="game" value="$($games[$game].Flag)" />
        </dependencies>
        <files>
$folders
        </files>
      </pattern>
"@
    }
    # Linux only: how UE4SS starts under Proton. Each choice adds tools/proton/NEXT-STEP.txt.
    $script='sh RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/proton-setup.sh'
    $starts=[ordered]@{
        'Setup script (recommended)'=@{Flag='Script';Text="No launch option needed. Start Dragonwilds once with Proton, close it, then run this once in a terminal from the game folder:`r`n  $script --fix`r`nIt enables RuneSchema in UE4SS's mods.txt and tells the game's Proton prefix to load UE4SS's dwmapi.dll. It backs up every file it changes."};
        'Steam launch option'=@{Flag='LaunchOption';Text="Leaves Proton's settings alone. In Steam, set Dragonwilds > Properties > General > Launch Options to:`r`n  WINEDLLOVERRIDES=`"dwmapi=n,b`" %command%`r`nThen run this once in a terminal from the game folder, to enable RuneSchema in UE4SS's mods.txt:`r`n  $script --fix --no-prefix"}
    }
    $startChoices=foreach($start in $starts.Keys){
@"
          <plugin name="$(ConvertTo-XmlText $start)">
            <description>$(ConvertTo-XmlText $starts[$start].Text)</description>
            <conditionFlags><flag name="proton">$($starts[$start].Flag)</flag></conditionFlags>
            <typeDescriptor><type name="Optional" /></typeDescriptor>
          </plugin>
"@
    }
    $protonTarget=ConvertTo-XmlText (ConvertTo-FomodPath 'RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/NEXT-STEP.txt')
    $patterns+=foreach($start in $starts.Keys){
@"
      <pattern>
        <dependencies operator="And">
          <flagDependency flag="game" value="Proton" />
          <flagDependency flag="proton" value="$($starts[$start].Flag)" />
        </dependencies>
        <files>
          <file source="RuneSchema-Proton-$($starts[$start].Flag)/NEXT-STEP.txt" destination="$protonTarget" priority="0" />
        </files>
      </pattern>
"@
    }
    $label=if($Version){"RuneSchema $Version"}else{'RuneSchema'}
    $texts=@{
        'RuneSchema/mods/.keep'='';
        'RuneSchema-Paks-README.txt'="RuneSchema framework location:`r`n$locations`r`n`r`nThis note does not load content. Keep framework plugin .pak/.ucas/.utoc files together inside RuneSchema/plugins. Install RuneSchema add-ons inside RuneSchema/mods.`r`nHelp: https://gh0sted5456-us.github.io/RuneSchema/INSTALLATION/`r`n";
        'INSTALL.txt'="RuneSchema Vortex package for Steam (Windows, Linux and Steam Deck) and Game Pass.`r`nInstall with Vortex 1.14 or newer and choose your version of the game in the installer, then deploy with the game closed. The override sets the Engine Injector/game-root mod type, so the chosen path is relative to the game folder. UE4SS must already be installed separately.`r`n`r`nFor manual installation, copy the RuneSchema folder to the UE4SS Mods folder for your store:`r`n$locations`r`nOn Linux or Steam Deck, also copy the contents of RuneSchema-Proton into that RuneSchema folder, then follow RuneSchema/tools/proton/README.txt: run proton-setup.sh --fix once (no launch option needed), or set the Steam launch option and run proton-setup.sh --fix --no-prefix.`r`nCopy RuneSchema-Paks-README.txt to $paksNote if desired.`r`n`r`nVortex collections do not apply file override instructions. Verify the collection's mod type and install mapping before deployment; the supplied overrides are not a collection installer.`r`n";
        'fomod/info.xml'="<?xml version=`"1.0`" encoding=`"utf-8`"?>`r`n<fomod>`r`n  <Name>$(ConvertTo-XmlText $label)</Name>`r`n  <Author>RuneSchema</Author>`r`n  <Version>$(ConvertTo-XmlText $Version)</Version>`r`n  <Website>https://gh0sted5456-us.github.io/RuneSchema/</Website>`r`n</fomod>`r`n";
        'fomod/ModuleConfig.xml'=@"
<?xml version="1.0" encoding="utf-8"?>
<config xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xsi:noNamespaceSchemaLocation="http://qconsulting.ca/fo3/ModConfig5.0.xsd">
  <moduleName>$(ConvertTo-XmlText $label)</moduleName>
  <requiredInstallFiles>
    <file source="RuneSchema-Paks-README.txt" destination="$(ConvertTo-XmlText (ConvertTo-FomodPath $paksNote))" />
    <file source="vortex_override_instructions.json" destination="vortex_override_instructions.json" />
  </requiredInstallFiles>
  <installSteps order="Explicit">
    <installStep name="Game">
      <optionalFileGroups order="Explicit">
        <group name="Which version of Dragonwilds do you have?" type="SelectExactlyOne">
          <plugins order="Explicit">
$($gameChoices -join "`r`n")
          </plugins>
        </group>
      </optionalFileGroups>
    </installStep>
    <installStep name="Proton">
      <visible>
        <flagDependency flag="game" value="Proton" />
      </visible>
      <optionalFileGroups order="Explicit">
        <group name="How should UE4SS start under Proton?" type="SelectExactlyOne">
          <plugins order="Explicit">
$($startChoices -join "`r`n")
          </plugins>
        </group>
      </optionalFileGroups>
    </installStep>
  </installSteps>
  <conditionalFileInstalls>
    <patterns>
$($patterns -join "`r`n")
    </patterns>
  </conditionalFileInstalls>
</config>
"@
    }
    $texts['RuneSchema-Proton/mods/.keep']=''
    foreach($start in $starts.Keys){$texts["RuneSchema-Proton-$($starts[$start].Flag)/NEXT-STEP.txt"]="RuneSchema on Linux / Steam Deck: $start`r`n`r`n$($starts[$start].Text)`r`n`r`nSee README.txt in this folder for both ways and for troubleshooting.`r`n"}
    $texts['vortex_override_instructions.json']=ConvertTo-Json -InputObject @($instructions.ToArray()) -Depth 4
    foreach($name in $texts.Keys){$entry=$archive.CreateEntry($name);$write=$entry.Open();try{$bytes=$utf8.GetBytes($texts[$name]);$write.Write($bytes,0,$bytes.Length)}finally{$write.Dispose()}}
    $archive.Dispose();$archive=$null;$stream.Dispose();$stream=$null
    Move-Item -LiteralPath $temporary -Destination $output
    [pscustomobject]@{Archive=$output;FrameworkFiles=$files.Count;Destinations=$destinations;Choices=@($games.Keys)}
}finally{
    if($archive){$archive.Dispose()};if($stream){$stream.Dispose()}
    if(Test-Path -LiteralPath $temporary){Remove-Item -LiteralPath $temporary}
}
