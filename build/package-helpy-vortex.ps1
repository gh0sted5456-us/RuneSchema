[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$HelpyRoot,
    [Parameter(Mandatory=$true)][string]$OutputPath,
    [string]$ManualOutputPath='',
    [string]$Version='',
    [string]$RepositoryRoot=(Split-Path -Parent $PSScriptRoot)
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression

$root=[IO.Path]::GetFullPath((Resolve-Path -LiteralPath $HelpyRoot).Path).TrimEnd('\','/')
$output=[IO.Path]::GetFullPath($OutputPath)
if($output.StartsWith($root+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Output must be outside the Helpy input'}
if(Test-Path -LiteralPath $output){throw 'Output archive already exists'}
if($ManualOutputPath){
    $manualOutput=[IO.Path]::GetFullPath($ManualOutputPath)
    if($manualOutput.StartsWith($root+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Manual output must be outside the Helpy input'}
    if(Test-Path -LiteralPath $manualOutput){throw 'Manual output archive already exists'}
}else{
    $manualOutput=''
}

foreach($required in @('Helpy.exe','Helpy.dll','SDL3.dll','plugin.json')){
    if(!(Test-Path -LiteralPath (Join-Path $root $required) -PathType Leaf)){
        throw "Helpy add-on package is missing required file: $required"
    }
}

$coreFiles=New-Object 'System.Collections.Generic.List[object]'
$pluginFiles=[ordered]@{}
$queue=New-Object 'System.Collections.Generic.Stack[string]';$queue.Push($root)
$names=New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
$triplets=@{}

while($queue.Count){
    $directory=$queue.Pop()
    if((Get-Item -LiteralPath $directory -Force).Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Reparse directories are not release inputs'}
    foreach($item in Get-ChildItem -LiteralPath $directory -Force){
        if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw "Reparse entry is not a release input: $($item.Name)"}
        $relative=$item.FullName.Substring($root.Length+1).Replace('\','/')
        if($item.PSIsContainer){$queue.Push($item.FullName);continue}
        if($relative -match '^(?i:cache|profiles|backups)/' -or $item.Extension -in @('.log','.dmp','.sav','.jsonl','.key')){
            throw "Use a clean public Helpy payload; runtime/private file found: $relative"
        }
        if($item.Name -eq '__folder_managed_by_vortex'){continue}
        if(!$names.Add($relative)){throw "Case-colliding Helpy release path: $relative"}
        if($item.Extension -ieq '.dll'){
            $head=New-Object byte[] 4096;$read=[IO.File]::OpenRead($item.FullName);try{$count=$read.Read($head,0,$head.Length)}finally{$read.Dispose()}
            if([Text.Encoding]::ASCII.GetString($head,0,$count).Contains('UPX0')){throw "Release DLLs must be uncompressed: $relative is UPX-packed"}
        }
        if($relative -match '^(?i:plugins)/.+/(?i:paks)/.+\.(?i:pak|ucas|utoc)$'){
            $key=$relative.Substring(0,$relative.LastIndexOf('.')).ToLowerInvariant()
            $bit=switch($item.Extension.ToLowerInvariant()){'.pak'{1};'.ucas'{2};'.utoc'{4}}
            $triplets[$key]=([int]$triplets[$key] -bor $bit)
        }
        $entryObj=[pscustomobject]@{Path=$item.FullName;Relative=$relative}
        if($relative -match '^plugins/([^/]+)/(.+)$'){
            $pluginId=$Matches[1]
            $subPath=$Matches[2]
            if(!$pluginFiles.Contains($pluginId)){$pluginFiles[$pluginId]=New-Object 'System.Collections.Generic.List[object]'}
            $pluginFiles[$pluginId].Add([pscustomobject]@{Path=$item.FullName;Relative=$relative;SubPath=$subPath})
        }else{
            $coreFiles.Add($entryObj)
        }
    }
}
foreach($key in $triplets.Keys){if($triplets[$key] -ne 7){throw "Incomplete Helpy plugin container: $key"}}

$pluginCatalog=[ordered]@{
    'RuneSchema.RecoveryVault'=@{
        Label='Recovery Vault & Saves'
        Description='Save Vault, automated character/world backups, safe restore, and save health inspection inside Helpy.'
    }
    'RuneSchema.Wiki'=@{
        Label='Wiki & Reference'
        Description='Built-in RuneSchema & Dragonwilds documentation, item/recipe guides, and authoring reference browser.'
    }
    'RuneSchema.Achievements'=@{
        Label='Achievements'
        Description='Modded achievement tracking, progress views, and toast notifications inside Helpy.'
    }
    'RuneSchema.HUD'=@{
        Label='HUD Extensions'
        Description='Custom HUD overlay bridge and widget support for RuneSchema mods.'
    }
    'RuneSchema.ModMenu2'=@{
        Label='Mod Menu 2'
        Description='In-game mod configuration and quick tools overlay inside Helpy.'
    }
}
$orderedPlugins=New-Object 'System.Collections.Generic.List[object]'
foreach($knownId in $pluginCatalog.Keys){
    if($pluginFiles.Contains($knownId)){
        $orderedPlugins.Add([pscustomobject]@{
            Id=$knownId
            Flag='plugin_'+($knownId -replace '[^0-9A-Za-z_]','_')
            Label=$pluginCatalog[$knownId].Label
            Description=$pluginCatalog[$knownId].Description
            Files=$pluginFiles[$knownId]
        })
    }
}
foreach($extraId in ($pluginFiles.Keys | Sort-Object)){
    if(!$pluginCatalog.Contains($extraId)){
        $orderedPlugins.Add([pscustomobject]@{
            Id=$extraId
            Flag='plugin_'+($extraId -replace '[^0-9A-Za-z_]','_')
            Label=$extraId
            Description="Optional Helpy plugin ($extraId)."
            Files=$pluginFiles[$extraId]
        })
    }
}

$licenseSources=@('LICENSE','THIRD_PARTY_NOTICES.md','licenses/SDL3-zlib.txt','licenses/WebView2-Loader.txt','licenses/WebView2-NOTICE.txt')
$licenseFiles=New-Object 'System.Collections.Generic.List[object]'
foreach($rel in $licenseSources){
    $full=Join-Path $RepositoryRoot $rel
    if(Test-Path -LiteralPath $full -PathType Leaf){
        $licenseFiles.Add([pscustomobject]@{Path=$full;Relative=$rel})
    }
}

function ConvertTo-XmlText([string]$value){[Security.SecurityElement]::Escape($value)}
function ConvertTo-FomodPath([string]$value){$value.Replace('/','\')}

$locations=@(
    '  Steam / Epic / Dedicated Server (Windows & Linux/Proton): RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/Helpy',
    '  Xbox Game Pass (Windows WinGDK): Content/RSDragonwilds/Binaries/WinGDK/ue4ss/Mods/RuneSchema/Helpy'
) -join "`r`n"
$label=if($Version){"RuneSchema Helpy $Version"}else{'RuneSchema Helpy'}
$installNote="RuneSchema Helpy companion add-on (manual and Vortex installation).`r`n`r`nRequires RuneSchema Core ($Version) and UE4SS 4.0 already installed. This package installs only into RuneSchema/Helpy and never overwrites RuneSchema Core DLLs, settings.ini, plugins.txt, or user mods.`r`n`r`nVortex 1.14 or newer: choose the same Player/Server, Steam/Game Pass, and OS route you chose for RuneSchema Core, then choose which Helpy components to include (all recommended plugins are pre-selected). Close the game, server, and Helpy before deployment. If Vortex shows Default, select Root Folder (the game-root mod type) before deployment.`r`n`r`nManual: extract this archive's RuneSchema folder into your existing ue4ss/Mods folder so Helpy lands at:`r`n$locations`r`nRuneSchema Core already enables RuneSchema.Helpy : 1 in settings/plugins.txt, so Helpy activates automatically on the next game launch.`r`n"

$instructions=New-Object 'System.Collections.Generic.List[object]'
$instructions.Add(@{type='setmodtype';value='runescapedragonwilds-root'})

$parent=Split-Path -Parent $output;New-Item -ItemType Directory -Path $parent -Force | Out-Null
$temporary=Join-Path $parent ('.helpy-vortex-'+[Guid]::NewGuid().ToString('N')+'.zip')
$utf8=New-Object Text.UTF8Encoding($false)
$stream=$null;$archive=$null
try{
    $stream=[IO.File]::Open($temporary,[IO.FileMode]::CreateNew,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
    $archive=New-Object IO.Compression.ZipArchive($stream,[IO.Compression.ZipArchiveMode]::Create,$false)

    foreach($file in $coreFiles | Sort-Object Relative){
        $entry=$archive.CreateEntry(('HelpyCore/'+$file.Relative),[IO.Compression.CompressionLevel]::Optimal)
        $write=$entry.Open();$read=[IO.File]::OpenRead($file.Path)
        try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
    }
    foreach($lic in $licenseFiles){
        if($names.Contains($lic.Relative)){continue}
        $entry=$archive.CreateEntry(('HelpyCore/'+$lic.Relative),[IO.Compression.CompressionLevel]::Optimal)
        $write=$entry.Open();$read=[IO.File]::OpenRead($lic.Path)
        try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
    }
    foreach($plugin in $orderedPlugins){
        foreach($file in $plugin.Files | Sort-Object SubPath){
            $entry=$archive.CreateEntry(('HelpyPlugins/'+$plugin.Id+'/'+$file.SubPath),[IO.Compression.CompressionLevel]::Optimal)
            $write=$entry.Open();$read=[IO.File]::OpenRead($file.Path)
            try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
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
        'Player'=@{Value='Player';Text='Install Helpy into your player RuneSchema installation. Deploy from the game root; if Vortex shows Default, select Root Folder (the game-root mod type) before deployment.'}
        'Server'=@{Value='Server';Text='Install Helpy into a dedicated server RuneSchema installation. If Vortex shows Default, select Root Folder (the game-root mod type) before deployment.'}
    }
    $storeChoices=[ordered]@{
        'Steam'=@{Value='Steam';Text='Install into your Steam RuneSchema folder (Win64).'}
        'Game Pass'=@{Value='GamePass';Text='Install into your Xbox Game Pass Content RuneSchema folder (WinGDK).'}
    }
    $playerChoices=[ordered]@{
        'Windows'=@{Value='Windows';Text='Steam on Windows. Installs into RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/Helpy.'}
        'Linux / Proton'=@{Value='Linux';Text='Steam or Steam Deck through Proton. Installs into RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/Helpy.'}
    }
    $serverChoices=[ordered]@{
        'Windows'=@{Value='Windows';Text='Windows dedicated server. Installs into RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/Helpy.'}
        'Linux'=@{Value='Linux';Text='Windows dedicated server running through Proton/Wine. Installs into RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/Helpy.'}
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
    if($orderedPlugins.Count -gt 0){
        $componentChoices=foreach($plugin in $orderedPlugins){
@"
          <plugin name="$(ConvertTo-XmlText $plugin.Label)">
            <description>$(ConvertTo-XmlText $plugin.Description)</description>
            <conditionFlags><flag name="$($plugin.Flag)">On</flag></conditionFlags>
            <typeDescriptor><type name="Recommended" /></typeDescriptor>
          </plugin>
"@
        }
        $steps.Add(@"
    <installStep name="Helpy Components">
      <optionalFileGroups order="Explicit">
        <group name="Optional Helpy Plugins" type="SelectAny">
          <plugins order="Explicit">
$($componentChoices -join "`r`n")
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
        $baseDest=ConvertTo-FomodPath "RSDragonwilds/Binaries/$($route.Folder)/ue4ss/Mods/RuneSchema/Helpy"
        $patterns.Add(@"
      <pattern>
        <dependencies operator="And">$($dependencies -join '')</dependencies>
        <files><folder source="HelpyCore" destination="$baseDest" priority="0" /></files>
      </pattern>
"@)
        foreach($plugin in $orderedPlugins){
            $pluginDeps=($dependencies -join '')+'<flagDependency flag="'+$plugin.Flag+'" value="On" />'
            $pluginDest=ConvertTo-FomodPath "RSDragonwilds/Binaries/$($route.Folder)/ue4ss/Mods/RuneSchema/Helpy/plugins/$($plugin.Id)"
            $pluginSrc=ConvertTo-FomodPath "HelpyPlugins/$($plugin.Id)"
            $patterns.Add(@"
      <pattern>
        <dependencies operator="And">$pluginDeps</dependencies>
        <files><folder source="$pluginSrc" destination="$pluginDest" priority="1" /></files>
      </pattern>
"@)
        }
    }

    $texts=@{
        'INSTALL.txt'=$installNote
        'fomod/info.xml'="<?xml version=`"1.0`" encoding=`"utf-8`"?>`r`n<fomod>`r`n  <Name>$(ConvertTo-XmlText $label)</Name>`r`n  <Author>RuneSchema</Author>`r`n  <Version>$(ConvertTo-XmlText $Version)</Version>`r`n  <Website>https://gh0sted5456-us.github.io/RuneSchema/</Website>`r`n</fomod>`r`n"
        'fomod/ModuleConfig.xml'=@"
<?xml version="1.0" encoding="utf-8"?>
<config xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xsi:noNamespaceSchemaLocation="http://qconsulting.ca/fo3/ModConfig5.0.xsd">
  <moduleName>$(ConvertTo-XmlText $label)</moduleName>
  <requiredInstallFiles>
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
    foreach($name in $texts.Keys){
        $entry=$archive.CreateEntry($name)
        $write=$entry.Open()
        try{$bytes=$utf8.GetBytes($texts[$name]);$write.Write($bytes,0,$bytes.Length)}finally{$write.Dispose()}
    }
    $archive.Dispose();$archive=$null;$stream.Dispose();$stream=$null
    Move-Item -LiteralPath $temporary -Destination $output
}finally{
    if($archive){$archive.Dispose()};if($stream){$stream.Dispose()}
    if(Test-Path -LiteralPath $temporary){Remove-Item -LiteralPath $temporary}
}

if($manualOutput){
    $manualParent=Split-Path -Parent $manualOutput;New-Item -ItemType Directory -Path $manualParent -Force | Out-Null
    $manualTemp=Join-Path $manualParent ('.helpy-manual-'+[Guid]::NewGuid().ToString('N')+'.zip')
    $mStream=$null;$mArchive=$null
    try{
        $mStream=[IO.File]::Open($manualTemp,[IO.FileMode]::CreateNew,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
        $mArchive=New-Object IO.Compression.ZipArchive($mStream,[IO.Compression.ZipArchiveMode]::Create,$false)
        foreach($file in $coreFiles | Sort-Object Relative){
            $entry=$mArchive.CreateEntry(('RuneSchema/Helpy/'+$file.Relative),[IO.Compression.CompressionLevel]::Optimal)
            $write=$entry.Open();$read=[IO.File]::OpenRead($file.Path)
            try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
        }
        foreach($plugin in $orderedPlugins){
            foreach($file in $plugin.Files | Sort-Object SubPath){
                $entry=$mArchive.CreateEntry(('RuneSchema/Helpy/'+$file.Relative),[IO.Compression.CompressionLevel]::Optimal)
                $write=$entry.Open();$read=[IO.File]::OpenRead($file.Path)
                try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
            }
        }
        foreach($lic in $licenseFiles){
            if($names.Contains($lic.Relative)){continue}
            $entry=$mArchive.CreateEntry(('RuneSchema/Helpy/'+$lic.Relative),[IO.Compression.CompressionLevel]::Optimal)
            $write=$entry.Open();$read=[IO.File]::OpenRead($lic.Path)
            try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
        }
        $noteEntry=$mArchive.CreateEntry('RuneSchema/Helpy/HELPY-INSTALL.txt')
        $nWrite=$noteEntry.Open()
        try{$bytes=$utf8.GetBytes($installNote);$nWrite.Write($bytes,0,$bytes.Length)}finally{$nWrite.Dispose()}
        $mArchive.Dispose();$mArchive=$null;$mStream.Dispose();$mStream=$null
        Move-Item -LiteralPath $manualTemp -Destination $manualOutput
    }finally{
        if($mArchive){$mArchive.Dispose()};if($mStream){$mStream.Dispose()}
        if(Test-Path -LiteralPath $manualTemp){Remove-Item -LiteralPath $manualTemp}
    }
}

[pscustomobject]@{
    Archive=$output
    ManualArchive=$manualOutput
    CoreFiles=$coreFiles.Count
    Plugins=@($orderedPlugins | ForEach-Object Id)
}
