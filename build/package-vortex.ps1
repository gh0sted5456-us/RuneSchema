[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$RuneSchemaRoot,
    [Parameter(Mandatory=$true)][string]$OutputPath,
    [string]$HelpyRoot='',
    [string]$Version='',
    [string]$RepositoryRoot=(Split-Path -Parent $PSScriptRoot)
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression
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
        if($relative -match '^(?i:cache|profiles|backups)/' -or $item.Extension -in @('.log','.dmp','.sav','.jsonl','.key') -or $relative.StartsWith('mods/',[StringComparison]::OrdinalIgnoreCase)){throw "Use a clean release payload; runtime/user file found: $relative"}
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

# Optional Combined Core + Helpy FOMOD support when -HelpyRoot is supplied.
$combinedHelpy=$false
$helpyCoreFiles=New-Object 'System.Collections.Generic.List[object]'
$helpyPluginFiles=[ordered]@{}
$orderedHelpyPlugins=New-Object 'System.Collections.Generic.List[object]'
if(-not [string]::IsNullOrWhiteSpace($HelpyRoot)){
    $combinedHelpy=$true
    $hRoot=[IO.Path]::GetFullPath((Resolve-Path -LiteralPath $HelpyRoot).Path).TrimEnd('\','/')
    if($output.StartsWith($hRoot+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Output must be outside the Helpy input'}
    foreach($req in @('Helpy.exe','Helpy.dll','SDL3.dll','plugin.json')){
        if(!(Test-Path -LiteralPath (Join-Path $hRoot $req) -PathType Leaf)){throw "Combined Helpy payload is missing required file: $req"}
    }
    $hQueue=New-Object 'System.Collections.Generic.Stack[string]';$hQueue.Push($hRoot)
    $hNames=New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    $hTriplets=@{}
    while($hQueue.Count){
        $dir=$hQueue.Pop()
        if((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Reparse directories are not release inputs'}
        foreach($item in Get-ChildItem -LiteralPath $dir -Force){
            if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw "Reparse entry is not a release input: $($item.Name)"}
            $rel=$item.FullName.Substring($hRoot.Length+1).Replace('\','/')
            if($item.PSIsContainer){$hQueue.Push($item.FullName);continue}
            if($rel -match '^(?i:cache|profiles|backups)/' -or $item.Extension -in @('.log','.dmp','.sav','.jsonl','.key')){
                throw "Use a clean public Helpy payload; runtime/private file found: $rel"
            }
            if($item.Name -eq '__folder_managed_by_vortex'){continue}
            if(!$hNames.Add($rel)){throw "Case-colliding Helpy release path: $rel"}
            if($item.Extension -ieq '.dll'){
                $head=New-Object byte[] 4096;$read=[IO.File]::OpenRead($item.FullName);try{$count=$read.Read($head,0,$head.Length)}finally{$read.Dispose()}
                if([Text.Encoding]::ASCII.GetString($head,0,$count).Contains('UPX0')){throw "Release DLLs must be uncompressed: Helpy/$rel is UPX-packed"}
            }
            if($rel -match '^(?i:plugins)/.+/(?i:paks)/.+\.(?i:pak|ucas|utoc)$'){
                $key=$rel.Substring(0,$rel.LastIndexOf('.')).ToLowerInvariant()
                $bit=switch($item.Extension.ToLowerInvariant()){'.pak'{1};'.ucas'{2};'.utoc'{4}}
                $hTriplets[$key]=([int]$hTriplets[$key] -bor $bit)
            }
            if($rel -match '^plugins/([^/]+)/(.+)$'){
                $pidName=$Matches[1];$subPath=$Matches[2]
                if(!$helpyPluginFiles.Contains($pidName)){$helpyPluginFiles[$pidName]=New-Object 'System.Collections.Generic.List[object]'}
                $helpyPluginFiles[$pidName].Add([pscustomobject]@{Path=$item.FullName;Relative=$rel;SubPath=$subPath})
            }else{
                $helpyCoreFiles.Add([pscustomobject]@{Path=$item.FullName;Relative=$rel})
            }
        }
    }
    foreach($key in $hTriplets.Keys){if($hTriplets[$key] -ne 7){throw "Incomplete Helpy plugin container: $key"}}
    $pluginCatalog=[ordered]@{
        'RuneSchema.RecoveryVault'=@{Label='Recovery Vault & Saves';Description='Save Vault, automated character/world backups, safe restore, and save health inspection inside Helpy.'}
        'RuneSchema.Wiki'=@{Label='Wiki & Reference';Description='Built-in RuneSchema & Dragonwilds documentation, item/recipe guides, and authoring reference browser.'}
        'RuneSchema.Achievements'=@{Label='Achievements';Description='Modded achievement tracking, progress views, and toast notifications inside Helpy.'}
        'RuneSchema.HUD'=@{Label='HUD Extensions';Description='Custom HUD overlay bridge and widget support for RuneSchema mods.'}
        'RuneSchema.ModMenu2'=@{Label='Mod Menu 2';Description='In-game mod configuration and quick tools overlay inside Helpy.'}
    }
    foreach($knownId in $pluginCatalog.Keys){
        if($helpyPluginFiles.Contains($knownId)){
            $orderedHelpyPlugins.Add([pscustomobject]@{
                Id=$knownId;Flag='plugin_'+($knownId -replace '[^0-9A-Za-z_]','_')
                Label=$pluginCatalog[$knownId].Label;Description=$pluginCatalog[$knownId].Description
                Files=$helpyPluginFiles[$knownId]
            })
        }
    }
    foreach($extraId in ($helpyPluginFiles.Keys | Sort-Object)){
        if(!$pluginCatalog.Contains($extraId)){
            $orderedHelpyPlugins.Add([pscustomobject]@{
                Id=$extraId;Flag='plugin_'+($extraId -replace '[^0-9A-Za-z_]','_')
                Label=$extraId;Description="Optional Helpy plugin ($extraId)."
                Files=$helpyPluginFiles[$extraId]
            })
        }
    }
}

# Vortex resolves these paths from the game/server root (Game Pass: Content).
$destinations=@('Win64','WinGDK'|ForEach-Object {"RSDragonwilds/Binaries/$_/ue4ss/Mods/RuneSchema"})
$paksNote='RSDragonwilds/Content/Paks/~mods/RuneSchema-README.txt'
$paksKeep='RSDragonwilds/Content/Paks/~mods/.keep'
$instructions=New-Object 'System.Collections.Generic.List[object]'
$instructions.Add(@{type='setmodtype';value='runescapedragonwilds-root'})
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
    if($combinedHelpy){
        foreach($file in $helpyCoreFiles | Sort-Object Relative){
            $entry=$archive.CreateEntry(('HelpyCore/'+$file.Relative),[IO.Compression.CompressionLevel]::Optimal)
            $write=$entry.Open();$read=[IO.File]::OpenRead($file.Path)
            try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
        }
        foreach($plugin in $orderedHelpyPlugins){
            foreach($file in $plugin.Files | Sort-Object SubPath){
                $entry=$archive.CreateEntry(('HelpyPlugins/'+$plugin.Id+'/'+$file.SubPath),[IO.Compression.CompressionLevel]::Optimal)
                $write=$entry.Open();$read=[IO.File]::OpenRead($file.Path)
                try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
            }
        }
    }

    function New-ChoiceXml([string]$Flag,[Collections.IDictionary]$Choices){
        foreach($choice in $Choices.Keys){
@"
          <plugin name="$(ConvertTo-XmlText $choice)">
            <description>$(ConvertTo-XmlText $Choices[$choice].Text)</description>
            <conditionFlags><flag name="$Flag">$($Choices[$choice].Value)</flag></conditionFlags>
            <typeDescriptor><type name="Optional" /></typeDescriptor>
          </plugin>
"@
        }
    }
    $targetChoices=[ordered]@{
        'Player'=@{Value='Player';Text='Install RuneSchema for playing Dragonwilds. Creates RSDragonwilds/Content/Paks/~mods/.keep. Deploy from the game root; if Vortex shows Default, select Root Folder (the game-root mod type) before deployment.'}
        'Server'=@{Value='Server';Text='Install RuneSchema for a dedicated server. UE4SS must already work on the server. Creates RSDragonwilds/Content/Paks/~mods/.keep. If Vortex shows Default, select Root Folder (the game-root mod type) before deployment.'}
    }
    $storeChoices=[ordered]@{
        'Steam'=@{Value='Steam';Text='Install into the Steam game folder.'}
        'Game Pass'=@{Value='GamePass';Text='Install into the Xbox Game Pass Content folder on Windows. Configure UE4SS for Game Pass separately.'}
    }
    $playerChoices=[ordered]@{
        'Windows'=@{Value='Windows';Text='Steam on Windows. Requires a working UE4SS installation.'}
        'Linux / Proton'=@{Value='Linux';Text='Steam or Steam Deck running the Windows game through Proton. Requires UE4SS already working in that Proton prefix.'}
    }
    $serverChoices=[ordered]@{
        'Windows'=@{Value='Windows';Text='Windows dedicated server. Requires a working server UE4SS installation.'}
        'Linux'=@{Value='Linux';Text='Requires the Windows dedicated server and UE4SS already working through Proton/Wine. Installs the same Win64 RuneSchema folder.'}
    }
    $stepDefinitions=@(
        @{Name='Player or Server';Flag='target';Choices=$targetChoices;Visible=''},
        @{Name='Steam or Game Pass';Flag='storefront';Choices=$storeChoices;Visible='<visible><flagDependency flag="target" value="Player" /></visible>'},
        @{Name='Steam Operating System';Flag='playerOs';Choices=$playerChoices;Visible='<visible operator="And"><flagDependency flag="target" value="Player" /><flagDependency flag="storefront" value="Steam" /></visible>'},
        @{Name='Server Operating System';Flag='serverOs';Choices=$serverChoices;Visible='<visible><flagDependency flag="target" value="Server" /></visible>'}
    )
    $steps=New-Object 'System.Collections.Generic.List[string]'
    foreach($step in $stepDefinitions){
        $steps.Add(@"
    <installStep name="$($step.Name)">
      $($step.Visible)
      <optionalFileGroups order="Explicit">
        <group name="$($step.Name)?" type="SelectExactlyOne">
          <plugins order="Explicit">
$(New-ChoiceXml $step.Flag $step.Choices)
          </plugins>
        </group>
      </optionalFileGroups>
    </installStep>
"@)
    }
    if($combinedHelpy){
        $helpyItems=New-Object 'System.Collections.Generic.List[string]'
        $helpyItems.Add(@"
          <plugin name="Helpy Companion App (Core)">
            <description>Installs the Helpy desktop/overlay companion app (Helpy.exe, Helpy.dll, SDL3.dll) into RuneSchema/Helpy. Uncheck to install RuneSchema Core only (e.g. for a dedicated server).</description>
            <conditionFlags><flag name="helpy_core">On</flag></conditionFlags>
            <typeDescriptor><type name="Recommended" /></typeDescriptor>
          </plugin>
"@)
        foreach($plugin in $orderedHelpyPlugins){
            $helpyItems.Add(@"
          <plugin name="$(ConvertTo-XmlText $plugin.Label)">
            <description>$(ConvertTo-XmlText $plugin.Description) Requires Helpy Companion App (Core).</description>
            <conditionFlags><flag name="$($plugin.Flag)">On</flag></conditionFlags>
            <typeDescriptor><type name="Recommended" /></typeDescriptor>
          </plugin>
"@)
        }
        $steps.Add(@"
    <installStep name="Helpy Companion &amp; Plugins">
      <optionalFileGroups order="Explicit">
        <group name="Optional Helpy Components" type="SelectAny">
          <plugins order="Explicit">
$($helpyItems -join "`r`n")
          </plugins>
        </group>
      </optionalFileGroups>
    </installStep>
"@)
    }

    $routes=@(
        @{Flags=[ordered]@{target='Player';storefront='Steam';playerOs='Windows'};Folder='Win64'},
        @{Flags=[ordered]@{target='Player';storefront='Steam';playerOs='Linux'};Folder='Win64'},
        @{Flags=[ordered]@{target='Player';storefront='GamePass'};Folder='WinGDK'},
        @{Flags=[ordered]@{target='Server';serverOs='Windows'};Folder='Win64'},
        @{Flags=[ordered]@{target='Server';serverOs='Linux'};Folder='Win64'}
    )
    $patterns=New-Object 'System.Collections.Generic.List[string]'
    foreach($route in $routes){
        $dependencies=foreach($flag in $route.Flags.Keys){'<flagDependency flag="'+$flag+'" value="'+$route.Flags[$flag]+'" />'}
        $depText=$dependencies -join ''
        $destination=ConvertTo-FomodPath "RSDragonwilds/Binaries/$($route.Folder)/ue4ss/Mods/RuneSchema"
        $patterns.Add(@"
      <pattern>
        <dependencies operator="And">$depText</dependencies>
        <files><folder source="RuneSchema" destination="$destination" priority="0" /></files>
      </pattern>
"@)
        if($combinedHelpy){
            $helpyDest=ConvertTo-FomodPath "RSDragonwilds/Binaries/$($route.Folder)/ue4ss/Mods/RuneSchema/Helpy"
            $patterns.Add(@"
      <pattern>
        <dependencies operator="And">$depText<flagDependency flag="helpy_core" value="On" /></dependencies>
        <files><folder source="HelpyCore" destination="$helpyDest" priority="1" /></files>
      </pattern>
"@)
            foreach($plugin in $orderedHelpyPlugins){
                $pluginDest=ConvertTo-FomodPath "RSDragonwilds/Binaries/$($route.Folder)/ue4ss/Mods/RuneSchema/Helpy/plugins/$($plugin.Id)"
                $pluginSrc=ConvertTo-FomodPath "HelpyPlugins/$($plugin.Id)"
                $patterns.Add(@"
      <pattern>
        <dependencies operator="And">$depText<flagDependency flag="helpy_core" value="On" /><flagDependency flag="$($plugin.Flag)" value="On" /></dependencies>
        <files><folder source="$pluginSrc" destination="$pluginDest" priority="2" /></files>
      </pattern>
"@)
            }
        }
    }

    $locations=@(
        '  Steam / Epic / Dedicated Server (Windows & Linux/Proton): RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema',
        '  Xbox Game Pass (Windows WinGDK): Content/RSDragonwilds/Binaries/WinGDK/ue4ss/Mods/RuneSchema (requires UE4SS_Signatures in Content/RSDragonwilds/Binaries/WinGDK/ue4ss/UE4SS_Signatures)'
    ) -join "`r`n"
    $hasMergedHelpy=Test-Path -LiteralPath (Join-Path $root 'Helpy/Helpy.exe') -PathType Leaf
    $label=if($hasMergedHelpy){if($Version){"RuneSchema $Version"}else{'RuneSchema'}}elseif($combinedHelpy){if($Version){"RuneSchema $Version (Combined Core + Helpy)"}else{'RuneSchema (Combined Core + Helpy)'}}else{if($Version){"RuneSchema Core $Version"}else{'RuneSchema Core'}}
    $installIntro=if($hasMergedHelpy){
        "RuneSchema (Core + Helpy merged) manual and Vortex installation.`r`n`r`nUE4SS 4.0 must already work for your game or server, including any Game Pass signatures or Proton/Wine configuration. This package ships RuneSchema Core with the Helpy companion app and its plugins already merged inside the RuneSchema folder."
    }elseif($combinedHelpy){
        "RuneSchema Combined (Core + Helpy) manual and Vortex installation.`r`n`r`nUE4SS 4.0 must already work for your game or server, including any Game Pass signatures or Proton/Wine configuration. This package installs RuneSchema Core and optionally the Helpy companion app and its plugins (all pre-selected by default)."
    }else{
        "RuneSchema Core manual and Vortex installation.`r`n`r`nUE4SS 4.0 must already work for your game or server, including any Game Pass signatures or Proton/Wine configuration. This package installs RuneSchema Core only. The Helpy companion app and its optional plugins are available separately in RuneSchema-Helpy-$Version-Vortex.zip (or already merged in RuneSchema-$Version-Vortex.zip)."
    }
    $manualHelpyHint=if($combinedHelpy){
        "`r`nTo also install Helpy manually from this Combined archive, copy the contents of HelpyCore/ into RuneSchema/Helpy/ and any desired HelpyPlugins/<PluginId>/ folders into RuneSchema/Helpy/plugins/<PluginId>/."
    }else{''}
    $texts=@{
        'RuneSchema/mods/.keep'='';
        'RuneSchema-Paks.keep'='';
        'RuneSchema-Paks-README.txt'="RuneSchema framework location:`r`n$locations`r`n`r`nThis note does not load content. Keep framework plugin .pak/.ucas/.utoc files together inside RuneSchema/dlls/plugins. Install RuneSchema add-ons inside RuneSchema/mods.`r`nHelp: https://gh0sted5456-us.github.io/RuneSchema/INSTALLATION/`r`n";
        'INSTALL.txt'="$installIntro`r`n`r`nVortex 1.14 or newer: choose Player or Server. Players choose Steam or Game Pass; Steam players then choose Windows or Linux / Proton. Servers choose Windows or Linux. The Linux server option requires the Windows server running through Proton/Wine. Close the game, server and Helpy before deployment. Vortex maps paths from the Steam game/server root, or the Game Pass Content folder.`r`n`r`nManual: copy the complete RuneSchema folder into your existing ue4ss/Mods folder:`r`n$locations$manualHelpyHint`r`nKeep local settings, activation keys, saves and add-on mods when upgrading. Ensure RuneSchema : 1 is enabled in ue4ss/Mods/mods.txt; preserve other entries. All framework DLLs and cooked plugin containers must stay together.`r`n`r`nThe installer creates RSDragonwilds/Content/Paks/~mods/.keep as an empty folder marker; it loads no game content. A marker does not select a Vortex mod type. If Vortex shows Default, select Root Folder (the game-root mod type) before deployment. Vortex collections require separate verification of the mod type and install mapping.`r`n";
        'fomod/info.xml'="<?xml version=`"1.0`" encoding=`"utf-8`"?>`r`n<fomod>`r`n  <Name>$(ConvertTo-XmlText $label)</Name>`r`n  <Author>RuneSchema</Author>`r`n  <Version>$(ConvertTo-XmlText $Version)</Version>`r`n  <Website>https://gh0sted5456-us.github.io/RuneSchema/</Website>`r`n</fomod>`r`n";
        'fomod/ModuleConfig.xml'=@"
<?xml version="1.0" encoding="utf-8"?>
<config xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xsi:noNamespaceSchemaLocation="http://qconsulting.ca/fo3/ModConfig5.0.xsd">
  <moduleName>$(ConvertTo-XmlText $label)</moduleName>
  <requiredInstallFiles>
    <file source="RuneSchema-Paks-README.txt" destination="$(ConvertTo-XmlText (ConvertTo-FomodPath $paksNote))" />
    <file source="RuneSchema-Paks.keep" destination="$(ConvertTo-XmlText (ConvertTo-FomodPath $paksKeep))" />
    <file source="vortex_override_instructions.json" destination="vortex_override_instructions.json" />
  </requiredInstallFiles>
  <installSteps order="Explicit">
$($steps -join "`r`n")
  </installSteps>
  <conditionalFileInstalls>
    <patterns>
$($patterns -join "`r`n")
    </patterns>
  </conditionalFileInstalls>
</config>
"@
    }
    $texts['vortex_override_instructions.json']=ConvertTo-Json -InputObject @($instructions.ToArray()) -Depth 4
    foreach($name in $texts.Keys){$entry=$archive.CreateEntry($name);$write=$entry.Open();try{$bytes=$utf8.GetBytes($texts[$name]);$write.Write($bytes,0,$bytes.Length)}finally{$write.Dispose()}}
    $archive.Dispose();$archive=$null;$stream.Dispose();$stream=$null
    Move-Item -LiteralPath $temporary -Destination $output
    [pscustomobject]@{Archive=$output;Combined=$combinedHelpy;FrameworkFiles=$files.Count;HelpyCoreFiles=$helpyCoreFiles.Count;HelpyPlugins=@($orderedHelpyPlugins|ForEach-Object Id);Destinations=$destinations;Targets=@($targetChoices.Keys);Storefronts=@($storeChoices.Keys);PlayerSystems=@($playerChoices.Keys);ServerSystems=@($serverChoices.Keys)}
}finally{
    if($archive){$archive.Dispose()};if($stream){$stream.Dispose()}
    if(Test-Path -LiteralPath $temporary){Remove-Item -LiteralPath $temporary}
}
