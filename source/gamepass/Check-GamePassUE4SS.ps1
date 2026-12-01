# Read-only verification for RuneSchema on Xbox Game Pass (WinGDK).
# Checks UE4SS installation, mandatory Game Pass UE4SS_Signatures, and mods.txt.
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$runeschema = Split-Path -Parent (Split-Path -Parent $here) # ...\ue4ss\Mods\RuneSchema
$mods = Split-Path -Parent $runeschema                       # ...\ue4ss\Mods
$ue4ss = Split-Path -Parent $mods                            # ...\ue4ss
$bin = Split-Path -Parent $ue4ss                             # ...\RSDragonwilds\Binaries\WinGDK
$signatures = Join-Path $ue4ss 'UE4SS_Signatures'

$problems = 0
function Say([string]$msg) { Write-Output $msg }
function Bad([string]$msg) { Write-Output "PROBLEM: $msg"; $script:problems++ }

Say 'RuneSchema Xbox Game Pass (WinGDK) check'
Say "  RuneSchema: $runeschema"
Say "  WinGDK bin: $bin"

if ($bin -notmatch '(?i)[\\/]Binaries[\\/]WinGDK$') {
    Bad 'RuneSchema is not installed under Content\RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema.'
}

if (!(Test-Path -LiteralPath (Join-Path $runeschema 'dlls\main.dll') -PathType Leaf)) {
    Bad 'dlls\main.dll is missing. Reinstall RuneSchema.'
}

$ue4ssDll = @(Join-Path $ue4ss 'UE4SS.dll'; Join-Path $bin 'UE4SS.dll') | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
if ($ue4ssDll) {
    Say "  UE4SS host: $ue4ssDll"
} else {
    Bad "UE4SS.dll was not found in $ue4ss. Install the Game Pass UE4SS build first."
}

$proxyDll = @('dwmapi.dll','dinput8.dll','xinput1_3.dll','version.dll') | ForEach-Object { Join-Path $bin $_ } | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
if ($proxyDll) {
    Say "  UE4SS proxy: $proxyDll"
} else {
    Bad "No UE4SS proxy DLL (dwmapi.dll) found in $bin. Install UE4SS 4.0 for Game Pass first."
}

$staticConstruct = Join-Path $signatures 'StaticConstructObject.lua'
if (!(Test-Path -LiteralPath $signatures -PathType Container)) {
    Bad "Mandatory Game Pass UE4SS_Signatures folder is missing: $signatures. Install the Game Pass UE4SS signatures from your UE4SS Game Pass setup."
} elseif (!(Test-Path -LiteralPath $staticConstruct -PathType Leaf)) {
    Bad "Mandatory Game Pass signature file is missing: $staticConstruct. Install the Game Pass UE4SS signatures before launching the game."
} else {
    $luaFiles = @(Get-ChildItem -LiteralPath $signatures -Filter '*.lua' -File -ErrorAction SilentlyContinue)
    Say "  Game Pass UE4SS_Signatures found ($($luaFiles.Count) .lua file(s), including StaticConstructObject.lua)."
}

$modsTxt = Join-Path $mods 'mods.txt'
if (!(Test-Path -LiteralPath $modsTxt -PathType Leaf)) {
    Bad "UE4SS Mods\mods.txt is missing at $modsTxt."
} elseif ((Get-Content -LiteralPath $modsTxt -Raw) -match '(?im)^\s*RuneSchema\s*:\s*1(\s*#.*)?\s*$') {
    Say '  RuneSchema is enabled in Mods\mods.txt.'
} else {
    Bad "RuneSchema is not enabled in $modsTxt. Add or enable: RuneSchema : 1"
}

if ($problems -gt 0) {
    Say ''
    Say "$problems problem(s) found."
    exit 1
}
Say ''
Say 'No problems found. Game Pass WinGDK layout and mandatory UE4SS signatures are in place.'
