[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$RuneSchemaRoot,
    [Parameter(Mandatory=$true)][string]$OutputPath,
    [string]$Version='',
    # Holds source/proton (setup scripts, README), source/gamepass (Game Pass UE4SS
    # signature checklist/checker), and build/check-ue4ss-abi.py.
    [string]$RepositoryRoot=(Split-Path -Parent $PSScriptRoot),
    # Optional directory containing Game Pass UE4SS_Signatures (*.lua) to bundle
    # directly into RSDragonwilds\Binaries\WinGDK\ue4ss\UE4SS_Signatures.
    [string]$GamePassSignaturesRoot=''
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

# One archive serves Windows (Steam/Epic/Server + Game Pass) and Linux (Steam/Proton
# game + server). Vortex merges vortex_override_instructions.json with the FOMOD
# output and applies setmodtype=dinput afterwards, so FOMOD destinations resolve
# from the game root (Steam: game folder; Game Pass: Content\ folder).
$storefronts=[ordered]@{'Steam / Epic / Dedicated Server'='Win64';'Xbox Game Pass'='WinGDK'}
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

    # Linux / Proton gets the same framework plus tools/proton; nothing is overwritten.
    $protonTools=[ordered]@{
        'proton-setup.sh'=(Join-Path $RepositoryRoot 'source/proton/proton-setup.sh');
        'use-ue4ss-dwmapi.sh'=(Join-Path $RepositoryRoot 'source/proton/use-ue4ss-dwmapi.sh');
        'README.txt'=(Join-Path $RepositoryRoot 'source/proton/README.txt');
        'check-ue4ss-abi.py'=(Join-Path $RepositoryRoot 'build/check-ue4ss-abi.py')
    }
    foreach($tool in $protonTools.Keys){
        if(!(Test-Path -LiteralPath $protonTools[$tool] -PathType Leaf)){throw "Proton tool is missing: $($protonTools[$tool])"}
        if($names.Contains("tools/proton/$tool")){throw "The framework input already has tools/proton/$tool"}
        $entry=$archive.CreateEntry("RuneSchema-Proton/tools/proton/$tool",[IO.Compression.CompressionLevel]::Optimal)
        # Unix LF line endings, so POSIX sh runs every script cleanly on Linux/Steam Deck.
        $bytes=[IO.File]::ReadAllBytes($protonTools[$tool]);if($tool -like '*.sh'){$bytes=$utf8.GetBytes($utf8.GetString($bytes).Replace("`r`n","`n"))}
        $write=$entry.Open();try{$write.Write($bytes,0,$bytes.Length)}finally{$write.Dispose()}
    }

    # Windows -> Xbox Game Pass gets tools/gamepass (mandatory UE4SS_Signatures guide + verifier); nothing is overwritten.
    $gamePassTools=[ordered]@{
        'GAMEPASS-SIGNATURES.txt'=(Join-Path $RepositoryRoot 'source/gamepass/GAMEPASS-SIGNATURES.txt');
        'Check-GamePassUE4SS.ps1'=(Join-Path $RepositoryRoot 'source/gamepass/Check-GamePassUE4SS.ps1')
    }
    foreach($tool in $gamePassTools.Keys){
        if(!(Test-Path -LiteralPath $gamePassTools[$tool] -PathType Leaf)){throw "Game Pass tool is missing: $($gamePassTools[$tool])"}
        if($names.Contains("tools/gamepass/$tool")){throw "The framework input already has tools/gamepass/$tool"}
        $entry=$archive.CreateEntry("RuneSchema-GamePass/tools/gamepass/$tool",[IO.Compression.CompressionLevel]::Optimal)
        $bytes=[IO.File]::ReadAllBytes($gamePassTools[$tool])
        $write=$entry.Open();try{$write.Write($bytes,0,$bytes.Length)}finally{$write.Dispose()}
    }

    # Optional: bundle user-supplied Game Pass UE4SS_Signatures/*.lua directly when explicitly provided.
    $bundledGamePassSignatures=$false
    if($GamePassSignaturesRoot){
        $sigRoot=[IO.Path]::GetFullPath((Resolve-Path -LiteralPath $GamePassSignaturesRoot).Path)
        $sigFiles=@(Get-ChildItem -LiteralPath $sigRoot -Filter '*.lua' -File)
        if($sigFiles.Count -eq 0){throw "GamePassSignaturesRoot contains no .lua signature files: $sigRoot"}
        foreach($sig in $sigFiles | Sort-Object Name){
            $entry=$archive.CreateEntry("RuneSchema-GamePass-Signatures/$($sig.Name)",[IO.Compression.CompressionLevel]::Optimal)
            $write=$entry.Open();$read=[IO.File]::OpenRead($sig.FullName)
            try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
        }
        $bundledGamePassSignatures=$true
    }

    # Step 1: Operating System (Windows vs Linux)
    $osOptions=[ordered]@{
        'Windows'=@{
            Flag='Windows';
            Text="Windows PC. In the next step, choose between Steam / Epic / Dedicated Server (Universal Win64) or Xbox Game Pass (WinGDK)."
        };
        'Linux (Steam / Proton / Steam Deck)'=@{
            Flag='Linux';
            Text="Linux / Steam Deck using Steam Proton directories (RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema) for both the game and Windows Dedicated Server. Adds tools/proton including setup scripts to load UE4SS 4.0's dwmapi.dll instead of Steam/Proton's built-in dwmapi.dll. All DLLs are uncompressed."
        }
    }
    $osChoices=foreach($os in $osOptions.Keys){
@"
          <plugin name="$(ConvertTo-XmlText $os)">
            <description>$(ConvertTo-XmlText $osOptions[$os].Text)</description>
            <conditionFlags><flag name="os">$($osOptions[$os].Flag)</flag></conditionFlags>
            <typeDescriptor><type name="Optional" /></typeDescriptor>
          </plugin>
"@
    }

    # Step 2 (Windows only): Steam (Universal + Server) vs Xbox Game Pass (WinGDK + mandatory UE4SS signatures)
    $gamePassSigNote=if($bundledGamePassSignatures){
        'Installs the bundled mandatory Game Pass UE4SS_Signatures into RSDragonwilds\Binaries\WinGDK\ue4ss\UE4SS_Signatures and adds tools/gamepass/Check-GamePassUE4SS.ps1.'
    }else{
        'Mandatory UE4SS Game Pass signatures: unlike Steam, your Game Pass UE4SS installation MUST include UE4SS_Signatures (including StaticConstructObject.lua) under Content\RSDragonwilds\Binaries\WinGDK\ue4ss\UE4SS_Signatures. Adds tools/gamepass/GAMEPASS-SIGNATURES.txt and Check-GamePassUE4SS.ps1 to verify your Game Pass UE4SS setup.'
    }
    $windowsEditions=[ordered]@{
        'Steam / Epic / Dedicated Server (Universal)'=@{
            Flag='Steam';
            Folder='Win64';
            Text="Universal Win64 installation for Steam client, Epic Games, and Windows Dedicated Server (RSDragonwildsServer-Win64-Shipping.exe).`r`nInstall path: RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema (relative to game/server root; UE4SS 4.0 must already be installed in Binaries\Win64).`r`nDifference vs Game Pass: uses the Win64 native lane (steam-native) and standard local saves, and does NOT require Game Pass UE4SS_Signatures."
        };
        'Xbox Game Pass (WinGDK)'=@{
            Flag='GamePass';
            Folder='WinGDK';
            Text="Xbox Game Pass (PC) installation.`r`nInstall path: Content\RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema (Vortex deploys RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema inside your Xbox Game Pass Content\ game root; UE4SS 4.0 for Game Pass must already be installed there).`r`nDifference vs Steam: uses the isolated WinGDK native lane (gamepass-native) and Xbox Game Save containers.`r`n$gamePassSigNote"
        }
    }
    $windowsChoices=foreach($edition in $windowsEditions.Keys){
@"
          <plugin name="$(ConvertTo-XmlText $edition)">
            <description>$(ConvertTo-XmlText $windowsEditions[$edition].Text)</description>
            <conditionFlags><flag name="windowsEdition">$($windowsEditions[$edition].Flag)</flag></conditionFlags>
            <typeDescriptor><type name="Optional" /></typeDescriptor>
          </plugin>
"@
    }

    # Step 3 (Linux only): How Proton loads UE4SS 4.0 dwmapi.dll for game and dedicated server
    $setupScript='sh RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/proton-setup.sh'
    $dwmapiScript='sh RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/use-ue4ss-dwmapi.sh'
    $protonStarts=[ordered]@{
        'UE4SS 4.0 dwmapi.dll setup script (recommended)'=@{
            Flag='Script';
            Text="No Steam launch option needed. Works for both the game (RSDragonwilds-Win64-Shipping.exe) and Dedicated Server (RSDragonwildsServer-Win64-Shipping.exe) in Steam's Win64 directories.`r`nStart Dragonwilds (or the Dedicated Server) once with Proton, close it, then run once from the game/server folder:`r`n  $setupScript --fix`r`nOr run the dedicated UE4SS 4.0 dwmapi.dll override script alone (--check / --apply / --revert):`r`n  $dwmapiScript --apply`r`nThis enables RuneSchema in mods.txt and tells the Proton prefix to load UE4SS 4.0's dwmapi.dll instead of Steam/Proton's built-in dwmapi.dll for every Shipping executable. Backs up modified files once and preserves existing mods/registry changes."
        };
        'Steam launch option'=@{
            Flag='LaunchOption';
            Text="Leaves Proton's prefix user.reg untouched. In Steam, set Properties > General > Launch Options (for Dragonwilds and/or Dedicated Server) to:`r`n  WINEDLLOVERRIDES=`"dwmapi=n,b`" %command%`r`nThen run once from the game/server folder to enable RuneSchema in UE4SS's mods.txt:`r`n  $setupScript --fix --no-prefix"
        }
    }
    $protonChoices=foreach($start in $protonStarts.Keys){
@"
          <plugin name="$(ConvertTo-XmlText $start)">
            <description>$(ConvertTo-XmlText $protonStarts[$start].Text)</description>
            <conditionFlags><flag name="proton">$($protonStarts[$start].Flag)</flag></conditionFlags>
            <typeDescriptor><type name="Optional" /></typeDescriptor>
          </plugin>
"@
    }

    $win64Target=ConvertTo-XmlText (ConvertTo-FomodPath 'RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema')
    $winGdkTarget=ConvertTo-XmlText (ConvertTo-FomodPath 'RSDragonwilds/Binaries/WinGDK/ue4ss/Mods/RuneSchema')
    $winGdkSigTarget=ConvertTo-XmlText (ConvertTo-FomodPath 'RSDragonwilds/Binaries/WinGDK/ue4ss/UE4SS_Signatures')
    $protonNextTarget=ConvertTo-XmlText (ConvertTo-FomodPath 'RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/NEXT-STEP.txt')

    $gamePassFolders=@(
        "          <folder source=`"RuneSchema`" destination=`"$winGdkTarget`" priority=`"0`" />",
        "          <folder source=`"RuneSchema-GamePass`" destination=`"$winGdkTarget`" priority=`"0`" />"
    )
    if($bundledGamePassSignatures){
        $gamePassFolders+="          <folder source=`"RuneSchema-GamePass-Signatures`" destination=`"$winGdkSigTarget`" priority=`"0`" />"
    }

    $patterns=@(
@"
      <pattern>
        <dependencies operator="And">
          <flagDependency flag="os" value="Windows" />
          <flagDependency flag="windowsEdition" value="Steam" />
        </dependencies>
        <files>
          <folder source="RuneSchema" destination="$win64Target" priority="0" />
        </files>
      </pattern>
"@,
@"
      <pattern>
        <dependencies operator="And">
          <flagDependency flag="os" value="Windows" />
          <flagDependency flag="windowsEdition" value="GamePass" />
        </dependencies>
        <files>
$($gamePassFolders -join "`r`n")
        </files>
      </pattern>
"@,
@"
      <pattern>
        <dependencies operator="And">
          <flagDependency flag="os" value="Linux" />
        </dependencies>
        <files>
          <folder source="RuneSchema" destination="$win64Target" priority="0" />
          <folder source="RuneSchema-Proton" destination="$win64Target" priority="0" />
        </files>
      </pattern>
"@
    )
    $patterns+=foreach($start in $protonStarts.Keys){
@"
      <pattern>
        <dependencies operator="And">
          <flagDependency flag="os" value="Linux" />
          <flagDependency flag="proton" value="$($protonStarts[$start].Flag)" />
        </dependencies>
        <files>
          <file source="RuneSchema-Proton-$($protonStarts[$start].Flag)/NEXT-STEP.txt" destination="$protonNextTarget" priority="0" />
        </files>
      </pattern>
"@
    }

    $locations=@(
        '  Steam / Epic / Dedicated Server (Windows & Linux/Proton): RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema',
        '  Xbox Game Pass (Windows WinGDK): Content/RSDragonwilds/Binaries/WinGDK/ue4ss/Mods/RuneSchema (requires UE4SS_Signatures in Content/RSDragonwilds/Binaries/WinGDK/ue4ss/UE4SS_Signatures)'
    ) -join "`r`n"
    $label=if($Version){"RuneSchema $Version"}else{'RuneSchema'}
    $texts=@{
        'RuneSchema/mods/.keep'='';
        'RuneSchema-Paks-README.txt'="RuneSchema framework location:`r`n$locations`r`n`r`nThis note does not load content. Keep framework plugin .pak/.ucas/.utoc files together inside RuneSchema/plugins. Install RuneSchema add-ons inside RuneSchema/mods.`r`nHelp: https://gh0sted5456-us.github.io/RuneSchema/INSTALLATION/`r`n";
        'INSTALL.txt'="RuneSchema Vortex package for Windows (Steam / Epic / Dedicated Server and Xbox Game Pass) and Linux / Steam Deck (Proton).`r`nInstall with Vortex 1.14 or newer, choose your operating system (Windows or Linux), then choose your edition/setup in the next step and deploy with the game/server closed. The override sets the Engine Injector/game-root mod type, so paths resolve from the game root (game folder on Steam/Server, Content\ folder on Xbox Game Pass). UE4SS 4.0 must already be installed separately.`r`n`r`nFor manual installation, copy the RuneSchema folder to the UE4SS Mods folder for your storefront:`r`n$locations`r`nOn Windows Xbox Game Pass, verify your UE4SS installation includes the mandatory Game Pass UE4SS_Signatures (see RuneSchema-GamePass/tools/gamepass/GAMEPASS-SIGNATURES.txt and Check-GamePassUE4SS.ps1).`r`nOn Linux or Steam Deck (game or Windows Dedicated Server under Proton), also copy RuneSchema-Proton into that RuneSchema folder, then follow RuneSchema/tools/proton/README.txt: run proton-setup.sh --fix (or use-ue4ss-dwmapi.sh --apply) once, or set the Steam launch option WINEDLLOVERRIDES=`"dwmapi=n,b`" %command% and run proton-setup.sh --fix --no-prefix.`r`nCopy RuneSchema-Paks-README.txt to $paksNote if desired.`r`n`r`nVortex collections do not apply file override instructions. Verify the collection's mod type and install mapping before deployment; the supplied overrides are not a collection installer.`r`n";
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
    <installStep name="Operating System">
      <optionalFileGroups order="Explicit">
        <group name="Which operating system are you installing on?" type="SelectExactlyOne">
          <plugins order="Explicit">
$($osChoices -join "`r`n")
          </plugins>
        </group>
      </optionalFileGroups>
    </installStep>
    <installStep name="Windows Edition">
      <visible>
        <flagDependency flag="os" value="Windows" />
      </visible>
      <optionalFileGroups order="Explicit">
        <group name="Which Windows edition of Dragonwilds are you installing for?" type="SelectExactlyOne">
          <plugins order="Explicit">
$($windowsChoices -join "`r`n")
          </plugins>
        </group>
      </optionalFileGroups>
    </installStep>
    <installStep name="Linux / Proton Setup">
      <visible>
        <flagDependency flag="os" value="Linux" />
      </visible>
      <optionalFileGroups order="Explicit">
        <group name="How should Proton load UE4SS 4.0 dwmapi.dll (game &amp; dedicated server)?" type="SelectExactlyOne">
          <plugins order="Explicit">
$($protonChoices -join "`r`n")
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
    $texts['RuneSchema-GamePass/mods/.keep']=''
    foreach($start in $protonStarts.Keys){$texts["RuneSchema-Proton-$($protonStarts[$start].Flag)/NEXT-STEP.txt"]="RuneSchema on Linux / Steam Deck (Proton): $start`r`n`r`n$($protonStarts[$start].Text)`r`n`r`nSee README.txt in this folder for full game & dedicated server setup and troubleshooting.`r`n"}
    $texts['vortex_override_instructions.json']=ConvertTo-Json -InputObject @($instructions.ToArray()) -Depth 4
    foreach($name in $texts.Keys){$entry=$archive.CreateEntry($name);$write=$entry.Open();try{$bytes=$utf8.GetBytes($texts[$name]);$write.Write($bytes,0,$bytes.Length)}finally{$write.Dispose()}}
    $archive.Dispose();$archive=$null;$stream.Dispose();$stream=$null
    Move-Item -LiteralPath $temporary -Destination $output
    [pscustomobject]@{Archive=$output;FrameworkFiles=$files.Count;Destinations=$destinations;Choices=@($osOptions.Keys);WindowsEditions=@($windowsEditions.Keys);ProtonModes=@($protonStarts.Keys)}
}finally{
    if($archive){$archive.Dispose()};if($stream){$stream.Dispose()}
    if(Test-Path -LiteralPath $temporary){Remove-Item -LiteralPath $temporary}
}
