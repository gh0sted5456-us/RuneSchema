[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$RuneSchemaRoot,
    [Parameter(Mandatory=$true)][string]$OutputPath,
    [string]$Version='',
    # Output of package-wine-compat.ps1 for the same payload. When given, the
    # FOMOD also asks Windows or Linux/Proton and installs uncompressed DLLs for Proton.
    [string]$ProtonArchive=''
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
    # Each framework tree is a complete copy, so no FOMOD install relies on
    # one folder overwriting another.
    $variants=[ordered]@{'Windows'='RuneSchema'}
    if($ProtonArchive){
        $wine=[IO.Compression.ZipFile]::OpenRead([IO.Path]::GetFullPath($ProtonArchive))
        try{
            $copied=0
            foreach($item in $wine.Entries){
                $name=$item.FullName.Replace('\','/')
                if($name.StartsWith('/') -or $name.Contains(':') -or @($name.Split('/')|Where-Object {$_ -eq '..'}).Count){throw "Unsafe Proton archive entry: $name"}
                if(!$name.StartsWith('RuneSchema/') -or $name.EndsWith('/')){continue}
                $entry=$archive.CreateEntry('RuneSchema-Proton/'+$name.Substring('RuneSchema/'.Length),[IO.Compression.CompressionLevel]::Optimal)
                $write=$entry.Open();$read=$item.Open()
                try{$read.CopyTo($write)}finally{$read.Dispose();$write.Dispose()}
                $copied++
            }
            foreach($needed in @('RuneSchema/dlls/main.dll','RuneSchema/settings/WINE-COMPATIBILITY.json')){if(!$wine.GetEntry($needed)){throw "Proton archive is not a Wine compatibility package: $needed missing"}}
        }finally{$wine.Dispose()}
        $variants['Linux / Proton']='RuneSchema-Proton'
    }
    $storeFlag=@{};foreach($store in $storefronts.Keys){$storeFlag[$store]=$storefronts[$store]}
    $systemFlag=@{'Windows'='Windows';'Linux / Proton'='Proton'}
    $locations=($storefronts.Keys|ForEach-Object {"  ${_}: RSDragonwilds/Binaries/$($storefronts[$_])/ue4ss/Mods/RuneSchema"}) -join "`r`n"
    function New-Choice([string]$name,[string]$description,[string]$flag,[string]$value){
@"
          <plugin name="$(ConvertTo-XmlText $name)">
            <description>$(ConvertTo-XmlText $description)</description>
            <conditionFlags><flag name="$flag">$(ConvertTo-XmlText $value)</flag></conditionFlags>
            <typeDescriptor><type name="Optional" /></typeDescriptor>
          </plugin>
"@
    }
    $storeChoices=foreach($store in $storefronts.Keys){New-Choice $store "Installs into RSDragonwilds\Binaries\$($storefronts[$store])\ue4ss\Mods\RuneSchema. Choose the store your copy of Dragonwilds came from. UE4SS must already be installed there." 'store' $storeFlag[$store]}
    $systemChoices=@(
        New-Choice 'Windows' 'Standard package with compressed DLLs, for Windows.' 'system' 'Windows'
        New-Choice 'Linux / Proton' 'Uncompressed DLLs for Wine and Proton, plus tools/proton/check-ue4ss-abi.py to check UE4SS exports. Use this when Dragonwilds runs through Proton (Steam Deck, Linux).' 'system' 'Proton'
    )
    $patterns=foreach($store in $storefronts.Keys){foreach($variant in $variants.Keys){
        $target=ConvertTo-FomodPath "RSDragonwilds/Binaries/$($storefronts[$store])/ue4ss/Mods/RuneSchema"
        $systemCheck=if($variants.Count -gt 1){"`r`n          <flagDependency flag=`"system`" value=`"$($systemFlag[$variant])`" />"}else{''}
@"
      <pattern>
        <dependencies operator="And">
          <flagDependency flag="store" value="$($storeFlag[$store])" />$systemCheck
        </dependencies>
        <files>
          <folder source="$($variants[$variant])" destination="$(ConvertTo-XmlText $target)" priority="0" />
        </files>
      </pattern>
"@
    }}
    $systemStep=if($variants.Count -gt 1){@"

    <installStep name="System">
      <optionalFileGroups order="Explicit">
        <group name="How do you run Dragonwilds?" type="SelectExactlyOne">
          <plugins order="Explicit">
$($systemChoices -join "`r`n")
          </plugins>
        </group>
      </optionalFileGroups>
    </installStep>
"@}else{''}
    $label=if($Version){"RuneSchema $Version"}else{'RuneSchema'}
    $texts=@{
        'RuneSchema/mods/.keep'='';
        'RuneSchema-Paks-README.txt'="RuneSchema framework location:`r`n$locations`r`n`r`nThis note does not load content. Keep framework plugin .pak/.ucas/.utoc files together inside RuneSchema/plugins. Install RuneSchema add-ons inside RuneSchema/mods.`r`nHelp: https://gh0sted5456-us.github.io/RuneSchema/INSTALLATION/`r`n";
        'INSTALL.txt'="RuneSchema Vortex package for Steam and Game Pass.`r`nInstall with Vortex 1.14 or newer and choose your store in the installer, then deploy with the game closed. The override sets the Engine Injector/game-root mod type, so the chosen path is relative to the game folder. UE4SS must already be installed separately.`r`n`r`nFor manual installation, copy the RuneSchema folder to the UE4SS Mods folder for your store:`r`n$locations`r`nCopy RuneSchema-Paks-README.txt to $paksNote if desired.`r`n`r`nVortex collections do not apply file override instructions. Verify the collection's mod type and install mapping before deployment; the supplied overrides are not a collection installer.`r`n";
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
    <installStep name="Store">
      <optionalFileGroups order="Explicit">
        <group name="Which store is Dragonwilds installed from?" type="SelectExactlyOne">
          <plugins order="Explicit">
$($storeChoices -join "`r`n")
          </plugins>
        </group>
      </optionalFileGroups>
    </installStep>$systemStep
  </installSteps>
  <conditionalFileInstalls>
    <patterns>
$($patterns -join "`r`n")
    </patterns>
  </conditionalFileInstalls>
</config>
"@
    }
    if($variants.Count -gt 1){
        $texts['RuneSchema-Proton/mods/.keep']=''
        $texts['INSTALL.txt']=$texts['INSTALL.txt'].Replace("copy the RuneSchema folder to","copy the RuneSchema folder (or RuneSchema-Proton, renamed to RuneSchema, for Linux/Proton) to")
    }
    $texts['vortex_override_instructions.json']=ConvertTo-Json -InputObject @($instructions.ToArray()) -Depth 4
    foreach($name in $texts.Keys){$entry=$archive.CreateEntry($name);$write=$entry.Open();try{$bytes=$utf8.GetBytes($texts[$name]);$write.Write($bytes,0,$bytes.Length)}finally{$write.Dispose()}}
    $archive.Dispose();$archive=$null;$stream.Dispose();$stream=$null
    Move-Item -LiteralPath $temporary -Destination $output
    [pscustomobject]@{Archive=$output;FrameworkFiles=$files.Count;Destinations=$destinations;Systems=@($variants.Keys)}
}finally{
    if($archive){$archive.Dispose()};if($stream){$stream.Dispose()}
    if(Test-Path -LiteralPath $temporary){Remove-Item -LiteralPath $temporary}
}
