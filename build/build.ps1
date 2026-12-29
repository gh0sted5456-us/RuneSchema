[CmdletBinding()]
param(
    [switch]$Clean,
    [switch]$PluginOnly,
    [switch]$Tests,
    [switch]$ManagedUE4SSHost
)
$ErrorActionPreference = 'Stop'
if ($ManagedUE4SSHost) {
    throw 'Custom UE4SS hosts are retired. RuneSchema must run on an unmodified UE4SS.dll; build a framework-only package instead.'
}
$Version = '1.0.7.3'
$BuildRoot = [IO.Path]::GetFullPath($PSScriptRoot)
if (-not (Test-Path -LiteralPath (Join-Path $BuildRoot 'source\raw\CMakeLists.txt') -PathType Leaf)) {
    $BuildRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
}
$releaseVersionPattern = '^(?:\d+\.\d+\.\d+(?:\.\d+(?:[bem]|HF|-alpha(?:\.\d+)?)?)?|1\.0\.0\.J0[0-9A-Z]{4})$'
if ($Version -cnotmatch $releaseVersionPattern) {
    throw "Expected a RuneSchema version such as 0.9.0.2 or 1.0.1. $Version"
}
$releaseBranch = $env:GITHUB_REF_NAME
if ([string]::IsNullOrWhiteSpace($releaseBranch) -and (Test-Path -LiteralPath (Join-Path $BuildRoot '.git'))) {
    $branchOutput = & git.exe -C $BuildRoot branch --show-current 2>$null
    $releaseBranch = if ($branchOutput) { ([string]$branchOutput).Trim() } else { '' }
}
$legacyChannelVersion = $Version -match '^\d+\.\d+\.\d+\.\d+(?:[em]|-alpha(?:\.\d+)?)$'
if ($legacyChannelVersion -and $releaseBranch -eq 'main' -and -not $Version.EndsWith('m')) {
    throw "Main builds must end in lowercase 'm': $Version"
}
if ($legacyChannelVersion -and $releaseBranch -eq 'experimental' -and -not $Version.EndsWith('e')) {
    throw "Experimental builds must end in lowercase 'e': $Version"
}
$SourceRoot = Join-Path $BuildRoot 'source'
$RawSource = Join-Path $SourceRoot 'raw'
$DependencyCache = Join-Path $BuildRoot '.cache\dependencies'
$CleanBase = Join-Path $DependencyCache 'runtime-template'
$BuildDependencyArchive = Join-Path $DependencyCache 'RuneSchema-BuildDependencies.zip'
$BuildDependencyUrl = 'https://github.com/gh0sted5456-us/RuneSchema/releases/download/v1.0.1/RuneSchema-BuildDependencies.zip'
$BuildDependencySha256 = '11f5eba4403c24b8085976176af0a20e0f298468e9c52fabaaa99349818cbd2c'
$UE4SSSource = Join-Path $DependencyCache 'ue4ss-source'
$UE4SSRepository = 'https://github.com/UE4SS-RE/RE-UE4SS.git'
$UEPseudoRepository = 'https://github.com/Re-UE4SS/UEPseudo.git'
# Keep only generated CMake/Ninja state on a short path. The successful
# e7e8a32 dependency/configure behavior remains otherwise unchanged.
$BuildCacheSeed = [Text.Encoding]::UTF8.GetBytes($BuildRoot.ToLowerInvariant())
$BuildCacheHasher = [Security.Cryptography.SHA256]::Create()
try {
    $BuildCacheDigest = (($BuildCacheHasher.ComputeHash($BuildCacheSeed) | ForEach-Object { $_.ToString('x2') }) -join '')
} finally {
    $BuildCacheHasher.Dispose()
}
if ($env:RUNESCHEMA_BUILD_CACHE) {
    $BuildCache = [IO.Path]::GetFullPath($env:RUNESCHEMA_BUILD_CACHE)
} else {
    $BuildCache = Join-Path ([IO.Path]::GetTempPath()) ("RSB-" + $BuildCacheDigest.Substring(0,12))
}
$DistRoot = Join-Path $BuildRoot 'dist'
$LogRoot = Join-Path $PSScriptRoot 'logs'
$Configuration = 'Game__Shipping__Win64'

$OwnTranscript = -not [bool]$env:RUNESCHEMA_OUTER_TRANSCRIPT
if ($OwnTranscript) {
    New-Item -ItemType Directory -Path $LogRoot -Force | Out-Null
    $log = Join-Path $LogRoot ("build-{0:yyyyMMdd-HHmmss}.log" -f (Get-Date))
    Start-Transcript -LiteralPath $log | Out-Null
}
try {
    function Find-Exe([string]$Name, [string[]]$Hints = @()) {
        $cmd = Get-Command $Name -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
        foreach ($hint in $Hints) { if (Test-Path -LiteralPath $hint -PathType Leaf) { return $hint } }
        return $null
    }
    function Get-Sha256Hex([string]$Path) {
        $stream = [IO.File]::OpenRead($Path)
        $sha = [Security.Cryptography.SHA256]::Create()
        try {
            return (($sha.ComputeHash($stream) | ForEach-Object { $_.ToString('x2') }) -join '')
        } finally {
            $sha.Dispose()
            $stream.Dispose()
        }
    }
    function Assert-Sha256([string]$Path, [string]$Expected) {
        if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $false }
        $actual = Get-Sha256Hex $Path
        if ($actual -ne $Expected.ToLowerInvariant()) {
            Write-Warning "Cached dependency hash mismatch; discarding $Path"
            Remove-Item -LiteralPath $Path -Force
            return $false
        }
        return $true
    }
    function Ensure-BuildDependencies {
        if (Test-Path -LiteralPath $CleanBase -PathType Container) {
            return
        }

        New-Item -ItemType Directory -Path $DependencyCache -Force | Out-Null
        if (-not (Assert-Sha256 $BuildDependencyArchive $BuildDependencySha256)) {
            $temporary = "$BuildDependencyArchive.download"
            Remove-Item -LiteralPath $temporary -Force -ErrorAction SilentlyContinue
            Write-Host 'Downloading RuneSchema build dependencies...' -ForegroundColor Cyan
            Invoke-WebRequest -Uri $BuildDependencyUrl -OutFile $temporary
            $actual = Get-Sha256Hex $temporary
            if ($actual -ne $BuildDependencySha256.ToLowerInvariant()) {
                Remove-Item -LiteralPath $temporary -Force -ErrorAction SilentlyContinue
                throw 'Downloaded RuneSchema build dependency package failed SHA-256 verification.'
            }
            Move-Item -LiteralPath $temporary -Destination $BuildDependencyArchive -Force
        }

        Remove-Item -LiteralPath $CleanBase -Recurse -Force -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath (Join-Path $DependencyCache 'tools') -Recurse -Force -ErrorAction SilentlyContinue
        Expand-Archive -LiteralPath $BuildDependencyArchive -DestinationPath $DependencyCache -Force

        if (-not (Test-Path -LiteralPath $CleanBase -PathType Container)) {
            throw 'RuneSchema build dependency package did not contain the expected runtime-template/tools layout.'
        }
        Write-Host "Build dependencies ready in $DependencyCache" -ForegroundColor Green
    }
    function Initialize-RustToolchain {
        # UE4SS checks rustc during configure. rustup installs into CARGO_HOME, which a
        # double-clicked window may not have on PATH; add the usual locations when needed.
        if (Get-Command rustc.exe -ErrorAction SilentlyContinue) { return }
        $candidates = @()
        if ($env:CARGO_HOME) { $candidates += (Join-Path $env:CARGO_HOME 'bin') }
        if ($env:USERPROFILE) { $candidates += (Join-Path $env:USERPROFILE '.cargo\bin') }
        foreach ($candidate in $candidates) {
            if (Test-Path -LiteralPath (Join-Path $candidate 'rustc.exe') -PathType Leaf) {
                $env:PATH = $candidate + ';' + $env:PATH
                Write-Host "Using Rust from $candidate" -ForegroundColor DarkCyan
                return
            }
        }
        throw 'Rust (rustc) is required by UE4SS but was not found. Install it from https://rustup.rs, then run the build again.'
    }
    function Initialize-MsvcEnvironment {
        if ($env:VCToolsInstallDir -and $env:WindowsSdkDir -and (Get-Command cl.exe -ErrorAction SilentlyContinue)) { return }
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) { throw 'Visual Studio locator (vswhere.exe) was not found.' }
        $installation = (& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
        if (-not $installation) { throw 'Visual Studio C++ build tools were not found.' }
        $vcvars = Join-Path $installation 'VC\Auxiliary\Build\vcvars64.bat'
        if (-not (Test-Path -LiteralPath $vcvars -PathType Leaf)) { throw "Missing Visual Studio environment script: $vcvars" }
        $environment = & $env:ComSpec /d /s /c "`"$vcvars`" >nul && set"
        if ($LASTEXITCODE) { throw 'Visual Studio x64 environment initialization failed.' }
        $pathValues = @()
        foreach ($line in $environment) {
            $separator = $line.IndexOf('=')
            if ($separator -le 0) { continue }
            $key = $line.Substring(0,$separator)
            $value = $line.Substring($separator+1)
            if ($key -ieq 'Path') { $pathValues += $value; continue }
            Set-Item -LiteralPath "Env:$key" -Value $value
        }
        # Prefer the vcvars PATH containing the selected compiler.
        $compilerPath = $pathValues | Where-Object { $_ -match 'VC\\Tools\\MSVC\\.+\\bin\\Hostx64\\x64' } | Select-Object -First 1
        if (-not $compilerPath) { $compilerPath = $pathValues | Sort-Object Length -Descending | Select-Object -First 1 }
        if ($compilerPath) { $env:PATH = $compilerPath }
    }
    function Invoke-Checked([string]$Exe, [string[]]$Arguments, [string]$What) {
        & $Exe @Arguments
        if ($LASTEXITCODE) { throw "$What failed (exit $LASTEXITCODE)." }
    }
    function Get-ConfigureFingerprint([string]$SourceDirectory, [string[]]$ConfigureArguments = @()) {
        $sha = [Security.Cryptography.SHA256]::Create()
        try {
            $builder = [Text.StringBuilder]::new()

            # CMake content controls the generated build graph.
            Get-ChildItem -LiteralPath $SourceDirectory -Filter 'CMakeLists.txt' -File -Recurse |
                Sort-Object FullName |
                ForEach-Object {
                    [void]$builder.AppendLine($_.FullName.Substring($SourceDirectory.Length).Replace('\','/'))
                    [void]$builder.AppendLine((Get-Content -LiteralPath $_.FullName -Raw))
                }

            # Adding/removing/renaming a .cpp must force configure for source
            # Helpy is a sibling, not a descendant of raw. Ninja regeneration
            # is disabled, so fingerprint its explicit build graph too.
            $helpyCmake = Join-Path (Split-Path $SourceDirectory -Parent) 'helpy\CMakeLists.txt'
            if ((Split-Path $SourceDirectory -Leaf) -eq 'raw' -and (Test-Path -LiteralPath $helpyCmake -PathType Leaf)) {
                [void]$builder.AppendLine('../helpy/CMakeLists.txt')
                [void]$builder.AppendLine((Get-Content -LiteralPath $helpyCmake -Raw))
            }
            # RSSaves is a sibling too, included by both raw and raw\core.
            $rssavesCmake = Join-Path (Split-Path $SourceDirectory -Parent) 'rssaves\CMakeLists.txt'
            if ((Split-Path $SourceDirectory -Leaf) -eq 'core') { $rssavesCmake = Join-Path $SourceDirectory '..\..\rssaves\CMakeLists.txt' }
            if (Test-Path -LiteralPath $rssavesCmake -PathType Leaf) {
                [void]$builder.AppendLine('rssaves/CMakeLists.txt')
                [void]$builder.AppendLine((Get-Content -LiteralPath $rssavesCmake -Raw))
            }

            # Adding/removing/renaming a .cpp must force configure for source
            # trees that discover files by glob. Smaller subprojects such as
            # source\raw\core do not have their own src directory; their
            # CMakeLists explicitly names sources, so the CMake file hash is
            # sufficient to detect graph changes.
            $sourceCppRoot = Join-Path $SourceDirectory 'src'
            if (Test-Path -LiteralPath $sourceCppRoot -PathType Container) {
                Get-ChildItem -LiteralPath $sourceCppRoot -Filter '*.cpp' -File -Recurse |
                    Sort-Object FullName |
                    ForEach-Object {
                        [void]$builder.AppendLine($_.FullName.Substring($SourceDirectory.Length).Replace('\','/'))
                    }
            }

            [void]$builder.AppendLine('--- configure arguments ---')
            foreach ($argument in $ConfigureArguments) {
                [void]$builder.AppendLine($argument)
            }

            $bytes = [Text.Encoding]::UTF8.GetBytes($builder.ToString())
            $hashBytes = $sha.ComputeHash($bytes)
            return (($hashBytes | ForEach-Object { $_.ToString('x2') }) -join '')
        } finally {
            $sha.Dispose()
        }
    }
    function Ensure-CMakeConfigured(
        [string]$SourceDirectory,
        [string]$BuildDirectory,
        [string[]]$ConfigureArguments,
        [string]$Label
    ) {
        $stamp = Join-Path $BuildDirectory '.runeschema-configure.sha256'
        $ninjaFile = Join-Path $BuildDirectory 'build.ninja'
        $fingerprint = Get-ConfigureFingerprint $SourceDirectory $ConfigureArguments
        $prior = if (Test-Path -LiteralPath $stamp -PathType Leaf) {
            (Get-Content -LiteralPath $stamp -Raw).Trim()
        } else { '' }

        if ((Test-Path -LiteralPath $ninjaFile -PathType Leaf) -and $prior -eq $fingerprint) {
            Write-Host "=== Reuse configured $Label ===" -ForegroundColor DarkCyan
            return
        }

        New-Item -ItemType Directory -Path $BuildDirectory -Force | Out-Null
        Write-Host "=== Configure $Label ===" -ForegroundColor Cyan
        Invoke-Checked 'cmake.exe' $ConfigureArguments "CMake configure for $Label"
        Set-Content -LiteralPath $stamp -Value $fingerprint -Encoding ascii
    }
    function Remove-SafeTree([string]$Path) {
        $resolved = [IO.Path]::GetFullPath($Path)
        $allowedRoots = @($BuildRoot, $BuildCache)
        $safe = $false
        foreach ($candidate in $allowedRoots) {
            $root = [IO.Path]::GetFullPath($candidate).TrimEnd('\')
            if ($resolved.Equals($root, [StringComparison]::OrdinalIgnoreCase) -or
                $resolved.StartsWith($root + '\', [StringComparison]::OrdinalIgnoreCase)) {
                $safe = $true
                break
            }
        }
        if (-not $safe) {
            throw "Refusing unsafe clean path: $resolved"
        }
        if (-not (Test-Path -LiteralPath $resolved)) { return }
        # Build intermediates can exceed the legacy Win32 path limit.
        $extended = if ($resolved.StartsWith('\\')) { '\\?\UNC\' + $resolved.Substring(2) } else { '\\?\' + $resolved }
        $tree = [IO.DirectoryInfo]::new($extended)
        foreach ($file in $tree.EnumerateFiles('*',[IO.SearchOption]::AllDirectories)) {
            try { $file.Attributes = [IO.FileAttributes]::Normal } catch {}
        }
        foreach ($directory in $tree.EnumerateDirectories('*',[IO.SearchOption]::AllDirectories)) {
            try { $directory.Attributes = [IO.FileAttributes]::Directory } catch {}
        }
        $tree.Attributes = [IO.FileAttributes]::Directory
        [IO.Directory]::Delete($extended, $true)
    }
    function Initialize-GitHubTransport {
        # UE4SS itself is public, but its UEPseudo submodule is private and
        # requires the builder's GitHub account to have accepted the Epic Games
        # organization invitation. Rewrite UE4SS's SSH submodule URLs to HTTPS
        # so normal Git Credential Manager authentication works on Windows.
        if ($env:GITHUB_ACTIONS -eq 'true') {
            $env:GIT_TERMINAL_PROMPT = '0'
            $env:GCM_INTERACTIVE = 'Never'
        } else {
            Remove-Item Env:GIT_TERMINAL_PROMPT -ErrorAction SilentlyContinue
            Remove-Item Env:GCM_INTERACTIVE -ErrorAction SilentlyContinue
        }
        $env:GIT_CONFIG_COUNT = '3'
        $env:GIT_CONFIG_KEY_0 = 'url.https://github.com/.insteadOf'
        $env:GIT_CONFIG_VALUE_0 = 'git@github.com:'
        $env:GIT_CONFIG_KEY_1 = 'url.https://github.com/.insteadOf'
        $env:GIT_CONFIG_VALUE_1 = 'ssh://git@github.com/'
        $env:GIT_CONFIG_KEY_2 = 'core.longpaths'
        $env:GIT_CONFIG_VALUE_2 = 'true'
        if ($env:GITHUB_ACTIONS -eq 'true') {
            if ([string]::IsNullOrWhiteSpace($env:UEPSEUDO_READ_TOKEN)) {
                throw 'GitHub Actions cannot build RuneSchema without a read token for the private UE4SS UEPseudo dependency. Configure the UEPSEUDO_READ_TOKEN repository secret with access to Re-UE4SS/UEPseudo, then rerun the build.'
            }
            # Remove any GITHUB_TOKEN extraheader persisted by actions/checkout so Git never sends duplicate Authorization headers.
            try { & git.exe -C $BuildRoot config --local --unset-all 'http.https://github.com/.extraheader' *> $null } catch {}
            $credential = [Convert]::ToBase64String([Text.Encoding]::ASCII.GetBytes("x-access-token:$($env:UEPSEUDO_READ_TOKEN)"))
            $env:GIT_CONFIG_COUNT = '4'
            $env:GIT_CONFIG_KEY_3 = 'http.https://github.com/.extraheader'
            $env:GIT_CONFIG_VALUE_3 = "AUTHORIZATION: basic $credential"
        }
        Invoke-Checked 'git.exe' @('ls-remote', '--exit-code', $UE4SSRepository, 'HEAD') 'GitHub connectivity check'
    }
    function Get-UE4SSPinnedCommit {
        $cmakeFile = Join-Path $RawSource 'CMakeLists.txt'
        $text = Get-Content -LiteralPath $cmakeFile -Raw
        $match = [regex]::Match($text, 'set\(RUNESCHEMA_UE4SS_TAG\s+"([0-9a-fA-F]{40})"')
        if (-not $match.Success) {
            throw 'Could not read RUNESCHEMA_UE4SS_TAG from source\raw\CMakeLists.txt.'
        }
        return $match.Groups[1].Value.ToLowerInvariant()
    }
    function Assert-UEPseudoAccess {
        try { & git.exe ls-remote --exit-code $UEPseudoRepository HEAD *> $null } catch {}
        if ($LASTEXITCODE -eq 0) { return }

        $message = @'
RuneSchema cannot access UE4SS's private UEPseudo dependency.

UE4SS requires source builders to:
  1. Connect the same GitHub account to an Epic Games account.
  2. Accept the Epic Games organization invitation on GitHub.
  3. Sign in to GitHub through Git Credential Manager (HTTPS).

After linking Epic/GitHub, check:
  https://github.com/settings/organizations

Then run Build RuneSchema.bat again.

For CI, the workflow token must separately have access to UEPseudo; the normal
GITHUB_TOKEN for the RuneSchema repository does not grant that private access.
'@
        throw $message.Trim()
    }
    function Ensure-UE4SSSource {
        $pin = Get-UE4SSPinnedCommit
        $gitDirectory = Join-Path $UE4SSSource '.git'

        if (-not (Test-Path -LiteralPath $gitDirectory -PathType Container)) {
            if (Test-Path -LiteralPath $UE4SSSource) {
                Remove-SafeTree $UE4SSSource
            }
            New-Item -ItemType Directory -Path $DependencyCache -Force | Out-Null
            Write-Host "Preparing pinned UE4SS source ($pin)..." -ForegroundColor Cyan
            Invoke-Checked 'git.exe' @('clone', '--filter=blob:none', '--no-checkout', $UE4SSRepository, $UE4SSSource) 'UE4SS source clone'
        }

        & git.exe -C $UE4SSSource cat-file -e "$pin^{commit}" 2>$null
        if ($LASTEXITCODE -ne 0) {
            Invoke-Checked 'git.exe' @('-C', $UE4SSSource, 'fetch', '--no-tags', 'origin', $pin) 'UE4SS pinned commit fetch'
        }
        Invoke-Checked 'git.exe' @('-C', $UE4SSSource, 'checkout', '--detach', '--force', $pin) 'UE4SS pinned checkout'
        Invoke-Checked 'git.exe' @('-C', $UE4SSSource, 'submodule', 'sync', '--recursive') 'UE4SS submodule sync'

        Assert-UEPseudoAccess
        Write-Host 'Initializing UE4SS private/public submodules with the authenticated Git session...' -ForegroundColor Cyan
        Invoke-Checked 'git.exe' @('-C', $UE4SSSource, 'submodule', 'update', '--init', '--recursive') 'UE4SS submodule initialization'

        $pseudo = Join-Path $UE4SSSource 'deps\first\Unreal'
        $patterns = Join-Path $UE4SSSource 'deps\first\patternsleuth'
        if (-not (Test-Path -LiteralPath (Join-Path $pseudo '.git')) -and
            -not (Test-Path -LiteralPath (Join-Path $pseudo 'CMakeLists.txt') -PathType Leaf)) {
            throw 'UE4SS UEPseudo submodule did not initialize correctly.'
        }
        if (-not (Test-Path -LiteralPath $patterns -PathType Container)) {
            throw 'UE4SS patternsleuth submodule did not initialize correctly.'
        }
        Write-Host "UE4SS source ready: $UE4SSSource" -ForegroundColor Green
        return $pin
    }
    function Assert-DllUncompressed([string]$Dll) {
        # DLLs ship uncompressed so Wine/Proton loads them like Windows does.
        $head = New-Object byte[] 4096
        $read = [IO.File]::OpenRead($Dll)
        try { $count = $read.Read($head, 0, $head.Length) } finally { $read.Dispose() }
        if ([Text.Encoding]::ASCII.GetString($head, 0, $count).Contains('UPX0')) { throw "Release DLL is UPX-packed: $Dll" }
    }
    function Find-SignTool {
        $found = Get-Command signtool.exe -ErrorAction SilentlyContinue
        if ($found) { return $found.Source }
        $kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
        if (Test-Path $kits) {
            return Get-ChildItem -LiteralPath $kits -Filter signtool.exe -Recurse -File -ErrorAction SilentlyContinue |
                Where-Object FullName -Match '\\x64\\signtool.exe$' | Sort-Object FullName -Descending |
                Select-Object -First 1 -ExpandProperty FullName
        }
        return $null
    }
    function Attempt-Signing([string[]]$Files) {
        # Optional signer downloads require a pinned SHA-256 hash.
        $signer = $null
        if ($env:RUNESCHEMA_SIGNER_URL -and $env:RUNESCHEMA_SIGNER_SHA256) {
            if ($env:RUNESCHEMA_SIGNER_URL -notmatch '^https://github\.com/') {
                Write-Warning 'Optional signer URL must be an HTTPS GitHub release URL; ignoring it.'
            } else {
                try {
                    $download = Join-Path $PSScriptRoot 'signer\signer.exe'
                    New-Item -ItemType Directory -Path (Split-Path $download) -Force | Out-Null
                    Invoke-WebRequest -Uri $env:RUNESCHEMA_SIGNER_URL -OutFile $download
                    $actual = Get-Sha256Hex $download
                    if ($actual -ne $env:RUNESCHEMA_SIGNER_SHA256.ToLowerInvariant()) { throw 'Downloaded signer SHA-256 did not match the configured pin.' }
                    $signer = $download
                    Write-Host 'Pinned GitHub signer downloaded and verified.'
                } catch { Write-Warning "Could not obtain configured GitHub signer; continuing unsigned: $_" }
            }
        }
        if (-not $signer) { $signer = Find-SignTool }
        $hasPfx = [bool]$env:RUNESCHEMA_SIGN_PFX
        $hasThumbprint = [bool]$env:RUNESCHEMA_SIGN_CERT_THUMBPRINT
        if (-not $signer) { Write-Warning 'No signing utility is installed/configured; continuing unsigned.'; return }
        if (-not $hasPfx -and -not $hasThumbprint) { Write-Warning 'No code-signing certificate configured; signing skipped and build continues.'; return }
        foreach ($file in $Files) {
            try {
                $args = @('sign', '/fd', 'SHA256')
                if ($env:RUNESCHEMA_SIGN_TIMESTAMP) { $args += @('/tr', $env:RUNESCHEMA_SIGN_TIMESTAMP, '/td', 'SHA256') }
                if ($hasPfx) {
                    $args += @('/f', $env:RUNESCHEMA_SIGN_PFX)
                    if ($env:RUNESCHEMA_SIGN_PFX_PASSWORD) { $args += @('/p', $env:RUNESCHEMA_SIGN_PFX_PASSWORD) }
                } else { $args += @('/sha1', $env:RUNESCHEMA_SIGN_CERT_THUMBPRINT) }
                $args += $file
                & $signer @args
                if ($LASTEXITCODE) { Write-Warning "Signing failed for $file (exit $LASTEXITCODE); retaining the build." }
            } catch { Write-Warning "Signing attempt failed for $file; retaining the build: $_" }
        }
    }
    function Invoke-UniversalBuild([switch]$OnlyPlugin) {
        $build = Join-Path $BuildCache 'universal'
        $generator = 'Ninja'
        $ninjaHints = @()
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        if (Test-Path $vswhere) {
            $vs = & $vswhere -latest -products '*' -property installationPath | Select-Object -First 1
            if ($vs) { $ninjaHints += Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe' }
        }
        $ninja = Find-Exe 'ninja.exe' $ninjaHints
        if (-not $ninja) { throw 'Ninja was not found (Visual Studio C++ CMake tools include it).'}
        $env:PATH = "$(Split-Path $ninja);$env:PATH"
        if (-not (Test-Path -LiteralPath $UE4SSSource -PathType Container)) {
            throw 'Prepared UE4SS source is missing; Ensure-UE4SSSource must run before CMake configure.'
        }
        Write-Host "Short generated build cache: $BuildCache" -ForegroundColor DarkCyan
        $configureArgs = @(
            '-S', $RawSource,
            '-B', $build,
            '-G', $generator,
            "-DCMAKE_BUILD_TYPE=$Configuration",
            '-DFETCHCONTENT_FULLY_DISCONNECTED=OFF',
            '-DFETCHCONTENT_UPDATES_DISCONNECTED=ON',
            "-DFETCHCONTENT_SOURCE_DIR_UE4SS=$UE4SSSource",
            '-DCMAKE_SUPPRESS_REGENERATION=ON',
            '-Wno-author',
            '-Wno-deprecated'
        )
        $configureArgs += '-DRUNESCHEMA_BUILD_MANAGED_UE4SS_HOST=OFF'
        Ensure-CMakeConfigured $RawSource $build $configureArgs 'universal RuneSchema'
        $targets = if ($OnlyPlugin) { @('RuneSchemaHelpyPlugin','RuneSchemaHudPlugin','HelpyDesktop','HelpyVulkanBootstrap','RuneSchemaModMenuPlugin','RuneSchemaAchievementsPlugin','RuneSchemaWikiPlugin','RuneSchemaWikiGamePlugin','RuneSchemaRecoveryVaultPlugin') } else { @('RuneSchema', 'RuneSchemaMultiplayerPlugin','RuneSchemaRegionBridgePlugin','RuneSchemaRegistryBridgePlugin','RuneSchemaHelpyPlugin','RuneSchemaHudPlugin','HelpyDesktop','HelpyVulkanBootstrap','RuneSchemaModMenuPlugin','RuneSchemaAchievementsPlugin','RuneSchemaWikiPlugin','RuneSchemaWikiGamePlugin','RuneSchemaRecoveryVaultPlugin') }
        Write-Host $(if ($OnlyPlugin) { '=== Compile Helpy plugin only (RuneSchema.dll is untouched) ===' } else { '=== Compile universal RuneSchema ===' }) -ForegroundColor Cyan
        Write-Host 'Ninja auto-regeneration is disabled; build.ps1 owns all CMake reconfiguration.' -ForegroundColor DarkGray

        function Invoke-NinjaCaptured([string[]]$Arguments, [string]$Label) {
            $stdout = Join-Path $LogRoot 'ninja-stdout.log'
            $stderr = Join-Path $LogRoot 'ninja-stderr.log'
            Remove-Item -LiteralPath $stdout,$stderr -Force -ErrorAction SilentlyContinue
            New-Item -ItemType Directory -Path $LogRoot -Force | Out-Null

            # Windows PowerShell 5's Start-Process -Wait follows descendants;
            # Cargo helpers can outlive a completed Ninja process and strand
            # the builder after a successful link. The native call operator
            # waits for Ninja itself and leaves its exact status in LASTEXITCODE.
            $savedErrorPreference = $ErrorActionPreference
            try {
                # Cargo writes ordinary progress to stderr. Under the script's
                # fail-fast preference PowerShell 5 promotes that text to a
                # terminating NativeCommandError even when Cargo succeeds.
                $ErrorActionPreference = 'Continue'
                $nativeOutput = & $ninja @Arguments 2>&1
                $exitCode = $LASTEXITCODE
                $nativeOutput | Set-Content -LiteralPath $stdout -Encoding utf8
                Set-Content -LiteralPath $stderr -Value '' -Encoding utf8
            } finally {
                $ErrorActionPreference = $savedErrorPreference
            }

            if (Test-Path -LiteralPath $stdout) {
                Get-Content -LiteralPath $stdout | ForEach-Object { Write-Host $_ }
            }
            if (Test-Path -LiteralPath $stderr) {
                Get-Content -LiteralPath $stderr | ForEach-Object { Write-Host $_ -ForegroundColor DarkYellow }
            }

            if ($exitCode -ne 0) {
                Write-Host "$Label failed with exit code $exitCode." -ForegroundColor Red
                Write-Host "Ninja stdout: $stdout" -ForegroundColor DarkGray
                Write-Host "Ninja stderr: $stderr" -ForegroundColor DarkGray
            }
            return $exitCode
        }

        $parallelArgs = @('-C', $build) + $targets
        $parallelExit = Invoke-NinjaCaptured $parallelArgs 'Parallel Ninja compile'
        if ($parallelExit -ne 0) {
            Write-Warning 'Parallel Ninja compile failed. Retrying the same generated graph single-threaded with verbose diagnostics.'
            $serialArgs = @('-C', $build, '-j', '1', '-v') + $targets
            $serialExit = Invoke-NinjaCaptured $serialArgs 'Serial Ninja compile'
            if ($serialExit -ne 0) { throw "Universal build failed (serial retry exit $serialExit)." }
        }
        $core = if ($OnlyPlugin) { $null } else { Join-Path $build 'RuneSchema.dll' }
        if (-not $OnlyPlugin) {
            if (-not (Test-Path $core -PathType Leaf)) { throw "Built core DLL not found: $core" }
            $hostDll = Join-Path $build "$Configuration\bin\UE4SS.dll"
            $abiCheck = Join-Path $RawSource 'tools\test-ue4ss-abi.ps1'
            if (Test-Path $hostDll -PathType Leaf) {
                & $abiCheck -Plugin $core -HostDll $hostDll
                if ($LASTEXITCODE) { throw 'UE4SS ABI audit failed for universal RuneSchema.' }
            } else { Write-Warning "Built UE4SS host DLL not found for an ABI audit: $hostDll" }
        }
        [pscustomobject]@{ Build = $build; Core = $core; Helpy = (Join-Path $build 'RuneSchema.Helpy.dll'); Host = (Join-Path $build "$Configuration\bin\UE4SS.dll") }
    }
    function Copy-HelpyDlls([string]$HelpyDll,[string]$Destination) {
        New-Item -ItemType Directory -Path $Destination -Force | Out-Null
        Copy-Item -LiteralPath $HelpyDll -Destination (Join-Path $Destination 'RuneSchema.Helpy.dll') -Force
        $desktop=Join-Path (Split-Path -Parent $HelpyDll) 'Helpy.exe'
        if(!(Test-Path -LiteralPath $desktop -PathType Leaf)){throw 'The Helpy bridge requires its matching application'}
        Copy-Item -LiteralPath $desktop -Destination (Join-Path $Destination 'Helpy.exe') -Force
        $controller=Join-Path (Split-Path -Parent $HelpyDll) 'SDL3.dll'
        if(-not (Test-Path -LiteralPath $controller -PathType Leaf)){throw 'Helpy controller runtime SDL3.dll is missing'}
        Copy-Item -LiteralPath $controller -Destination (Join-Path $Destination 'SDL3.dll') -Force
        $vulkan=Join-Path (Split-Path -Parent $HelpyDll) 'RuneSchema.Helpy.Vulkan.dll'
        if(!(Test-Path -LiteralPath $vulkan -PathType Leaf)){throw 'The Helpy package requires its matching opt-in Vulkan startup selector'}
        Copy-Item -LiteralPath $vulkan -Destination (Join-Path $Destination 'RuneSchema.Helpy.Vulkan.dll') -Force
    }
    function New-HelpyPluginPackage([string]$HelpyDll) {
        $name="RuneSchema.Helpy-$Version"
        $packageRoot=Join-Path $DistRoot $name
        $runtime=Join-Path $packageRoot 'RuneSchema'
        if(Test-Path $packageRoot){Remove-Item -LiteralPath $packageRoot -Recurse -Force}
        $payload=Join-Path $runtime 'plugins/RuneSchema.Helpy'
        New-Item -ItemType Directory -Path $payload -Force|Out-Null
        Get-ChildItem -LiteralPath (Join-Path $SourceRoot 'plugins/RuneSchema.Helpy') -Force|ForEach-Object{Copy-Item -LiteralPath $_.FullName -Destination $payload -Recurse -Force}
        Copy-HelpyDlls $HelpyDll (Join-Path $payload 'dll')
        Copy-HudPlugin $HelpyDll (Join-Path $runtime 'plugins/RuneSchema.HUD')
        foreach($id in @('RuneSchema.ModMenu2','RuneSchema.Achievements','RuneSchema.Wiki','RuneSchema.RecoveryVault')){Copy-HelpyFeaturePlugin $HelpyDll $id (Join-Path $runtime ('plugins/'+$id))}
        & (Join-Path $BuildRoot 'build/package-optional-art.ps1') -PayloadRoot $payload -StagingRoot $DistRoot -RepositoryRoot $BuildRoot
        . (Join-Path $PSScriptRoot 'runtime-layout.ps1')
        Set-RuneSchemaRuntimeLayout $runtime
        $dlls=@(Get-ChildItem -LiteralPath $runtime -Filter '*.dll' -File -Recurse|ForEach-Object FullName)
        foreach($dll in $dlls){Assert-DllUncompressed $dll}
        Attempt-Signing $dlls
        $zip=Join-Path $DistRoot "$name.zip"
        if(Test-Path $zip){Remove-Item -LiteralPath $zip -Force}
        Compress-Archive -LiteralPath $runtime -DestinationPath $zip -CompressionLevel Optimal
        $pluginRoot=Join-Path $BuildRoot 'plugins/RuneSchema/Helpy'
        if(Test-Path $pluginRoot){Remove-Item -LiteralPath $pluginRoot -Recurse -Force}
        New-Item -ItemType Directory -Path (Split-Path -Parent $pluginRoot) -Force|Out-Null
        Copy-Item -LiteralPath (Join-Path $runtime 'Helpy') -Destination $pluginRoot -Recurse
        Write-Host "Created plugin-only package $zip; RuneSchema.dll was not built or replaced." -ForegroundColor Green
    }
    function Copy-HelpyFeaturePlugin([string]$HelpyDll,[string]$Id,[string]$Destination) {
        $dll=Join-Path (Split-Path -Parent $HelpyDll) ($Id+'.dll')
        if(-not(Test-Path -LiteralPath $dll -PathType Leaf)){throw "Matching native Helpy plugin is missing: $Id"}
        New-Item -ItemType Directory -Path (Join-Path $Destination 'dll') -Force|Out-Null
        Get-ChildItem -LiteralPath (Join-Path $SourceRoot ('plugins/'+$Id)) -File|ForEach-Object{Copy-Item -LiteralPath $_.FullName -Destination $Destination -Force}
        Copy-Item -LiteralPath $dll -Destination (Join-Path $Destination ('dll/'+$Id+'.dll')) -Force
        # A Host=helpy plugin may declare an in-game half; it ships beside the Helpy DLL.
        $declared=(Get-Content -LiteralPath (Join-Path $Destination 'plugin.json') -Raw|ConvertFrom-Json).GameEntryPoint
        if($declared){
            $game=Join-Path (Split-Path -Parent $HelpyDll) $declared
            if(-not(Test-Path -LiteralPath $game -PathType Leaf)){throw "Matching in-game half is missing: $declared"}
            Copy-Item -LiteralPath $game -Destination (Join-Path $Destination ('dll/'+$declared)) -Force
        }
        if($Id -eq 'RuneSchema.ModMenu2'){
            Write-ModMenu2Key $Destination
            # The key carries the full MIT text and the consolidated licence bundle has it too.
            $copy=Join-Path $Destination 'ModMenu-MIT.txt';if(Test-Path -LiteralPath $copy -PathType Leaf){Remove-Item -LiteralPath $copy -Force}
        }
    }
    # modmenu2.key = activation hash, a blank line, then the complete original MIT license.
    # Both halves come from the repository, and the license must match the digest the
    # runtime checks, so a changed notice fails the build instead of shipping a dead key.
    function Write-ModMenu2Key([string]$Destination) {
        if ($env:GITHUB_ACTIONS -eq 'true') { return }
        $header=[IO.File]::ReadAllText((Join-Path $SourceRoot 'shared/ModMenu2Key.h'))
        $hash=[regex]::Match($header,'Hash\[\]="([0-9a-f]{64})"').Groups[1].Value
        $digest=[regex]::Match($header,'LicenseDigest\[\]="([0-9a-f]{64})"').Groups[1].Value
        if(-not $hash -or -not $digest){throw 'ModMenu2Key.h no longer declares the activation hash and license digest'}
        $license=[IO.File]::ReadAllText((Join-Path $BuildRoot 'licenses/ModMenu-MIT.txt')).Replace("`r",'').TrimStart([char]0xFEFF).TrimEnd("`n")
        $sha=[Security.Cryptography.SHA256]::Create()
        try{$actual=-join($sha.ComputeHash([Text.UTF8Encoding]::new($false).GetBytes($license))|ForEach-Object{$_.ToString('x2')})}finally{$sha.Dispose()}
        if($actual -ne $digest){throw "licenses/ModMenu-MIT.txt does not match the Mod Menu 2 key digest ($actual)"}
        [IO.File]::WriteAllText((Join-Path $Destination 'modmenu2.key'),$hash+"`n`n"+$license+"`n",[Text.UTF8Encoding]::new($false))
    }
    function Copy-HudPlugin([string]$HelpyDll,[string]$Destination) {
        $hud=Join-Path (Split-Path -Parent $HelpyDll) 'RuneSchema.HUD.dll'
        if(-not (Test-Path -LiteralPath $hud -PathType Leaf)){throw 'The runtime requires its matching RuneSchema.HUD.dll'}
        New-Item -ItemType Directory -Path (Join-Path $Destination 'dll') -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $SourceRoot 'plugins\RuneSchema.HUD\plugin.json') -Destination (Join-Path $Destination 'plugin.json') -Force
        Copy-Item -LiteralPath $hud -Destination (Join-Path $Destination 'dll\RuneSchema.HUD.dll') -Force
    }
    function New-Package([string]$Name, [string]$CoreDll, [string]$HelpyDll) {
        $packageRoot = Join-Path $DistRoot $Name
        $payload = Join-Path $packageRoot 'RuneSchema'
        if (Test-Path $packageRoot) { Remove-Item -LiteralPath $packageRoot -Recurse -Force }

        # Build dependencies store the package template under the neutral
        # directory name "runtime-template". Do not copy that directory name
        # into dist; create the intended RuneSchema payload explicitly and copy
        # the template CONTENTS into it.
        New-Item -ItemType Directory -Path $payload -Force | Out-Null
        Get-ChildItem -LiteralPath $CleanBase -Force | ForEach-Object {
            Copy-Item -LiteralPath $_.FullName -Destination $payload -Recurse -Force
        }
        $legacyMappings = [IO.Path]::GetFullPath((Join-Path $payload 'dlls/mappings'))
        if (-not $legacyMappings.StartsWith([IO.Path]::GetFullPath($DistRoot) + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) { throw 'Mapping cleanup escaped package staging' }
        if (Test-Path -LiteralPath $legacyMappings) { Remove-Item -LiteralPath $legacyMappings -Recurse -Force }

        # Guarantee package directories required by the current build even if a
        # future slim dependency template omits an empty directory.
        foreach ($requiredDirectory in @(
            (Join-Path $payload 'dlls'),
            (Join-Path $payload 'settings'),
            (Join-Path $payload 'settings\defaults')
        )) {
            New-Item -ItemType Directory -Path $requiredDirectory -Force | Out-Null
        }
        $sourceSettingsFile = Join-Path $SourceRoot 'settings\settings.ini'
        # The pinned runtime template predates INI. Never ship its legacy
        # settings beside the new file and accidentally trigger migration.
        $legacyPackagedSettings = Join-Path $payload 'settings\settings.jsonc'
        if (Test-Path -LiteralPath $legacyPackagedSettings -PathType Leaf) {
            Remove-Item -LiteralPath $legacyPackagedSettings -Force
        }
        if (Test-Path -LiteralPath $sourceSettingsFile -PathType Leaf) {
            Copy-Item -LiteralPath $sourceSettingsFile -Destination (Join-Path $payload 'settings\settings.ini') -Force
        }
        Copy-Item -LiteralPath (Join-Path $RawSource 'sm.json') -Destination (Join-Path $payload 'sm.json') -Force
        $legacyMenu = Join-Path $payload 'modmenu.json'
        if (Test-Path -LiteralPath $legacyMenu -PathType Leaf) {
            Remove-Item -LiteralPath $legacyMenu -Force
        }
        $luaBootstrap = Join-Path $SourceRoot 'ue4ss\scripts\main.lua'
        if (-not (Test-Path -LiteralPath $luaBootstrap -PathType Leaf)) {
            throw "RuneSchema UE4SS Lua bootstrap is missing: $luaBootstrap"
        }
        New-Item -ItemType Directory -Path (Join-Path $payload 'scripts') -Force | Out-Null
        Copy-Item -LiteralPath $luaBootstrap -Destination (Join-Path $payload 'scripts\main.lua') -Force
        Copy-Item -LiteralPath (Join-Path $SourceRoot 'ue4ss\scripts\packages-loader.lua') -Destination (Join-Path $payload 'scripts\packages-loader.lua') -Force
        Copy-Item -LiteralPath (Join-Path $SourceRoot 'ue4ss\scripts\package-discovery.lua') -Destination (Join-Path $payload 'scripts\package-discovery.lua') -Force
        Copy-Item -LiteralPath (Join-Path $SourceRoot 'ue4ss\scripts\mapping-loader.lua') -Destination (Join-Path $payload 'scripts\mapping-loader.lua') -Force
        Copy-Item -LiteralPath (Join-Path $SourceRoot 'ue4ss\scripts\mod-data-relay.lua') -Destination (Join-Path $payload 'scripts\mod-data-relay.lua') -Force
        Copy-Item -LiteralPath (Join-Path $SourceRoot 'ue4ss\scripts\helpy-mod-menu.lua') -Destination (Join-Path $payload 'scripts\helpy-mod-menu.lua') -Force
        Copy-Item -LiteralPath (Join-Path $SourceRoot 'ue4ss\scripts\helpy-hud.lua') -Destination (Join-Path $payload 'scripts\helpy-hud.lua') -Force
        $logicModsHelper = Join-Path $SourceRoot 'ue4ss\scripts\logicmods-register.lua'
        if (-not (Test-Path -LiteralPath $logicModsHelper -PathType Leaf)) {
            throw "RuneSchema LogicMods Lua helper is missing: $logicModsHelper"
        }
        Copy-Item -LiteralPath $logicModsHelper -Destination (Join-Path $payload 'scripts\logicmods-register.lua') -Force
        $runeLuaLoader = Join-Path $SourceRoot 'ue4ss\scripts\logicmods-loader.lua'
        if (-not (Test-Path -LiteralPath $runeLuaLoader -PathType Leaf)) {
            throw "RuneSchema-owned Lua ModActor loader is missing: $runeLuaLoader"
        }
        Copy-Item -LiteralPath $runeLuaLoader -Destination (Join-Path $payload 'scripts\logicmods-loader.lua') -Force
        # Plugin source is authoritative. Never let a cached runtime
        # template resurrect retired plugin names, PAKs, or manifests.
        $payloadPlugins = Join-Path $payload 'plugins'
        if (Test-Path -LiteralPath $payloadPlugins) {
            Remove-Item -LiteralPath $payloadPlugins -Recurse -Force
        }
        New-Item -ItemType Directory -Path $payloadPlugins -Force | Out-Null
        $sourcePlugins = Join-Path $SourceRoot 'plugins'
        if (Test-Path -LiteralPath $sourcePlugins -PathType Container) {
            Get-ChildItem -LiteralPath $sourcePlugins -Force | ForEach-Object {
                Copy-Item -LiteralPath $_.FullName -Destination $payloadPlugins -Recurse -Force
            }
        }
        foreach ($pluginDll in @(
            @{ File = 'RuneSchema.Multiplayer.dll'; Target = 'RSNetworking/dll'; Label = 'The RSNetworking policy DLL' },
            @{ File = 'RuneSchema.RegionBridge.dll'; Target = 'RuneSchema.RegionBridge/dll'; Label = 'The RuneSchema.RegionBridge DLL' },
            @{ File = 'RuneSchema.RegistryBridge.dll'; Target = 'RuneSchema.RegistryBridge/dll'; Label = 'The RuneSchema.RegistryBridge DLL' }
        )) {
            $dllSrc = Join-Path (Split-Path -Parent $CoreDll) $pluginDll.File
            if (-not (Test-Path -LiteralPath $dllSrc -PathType Leaf)) { throw "$($pluginDll.Label) is missing." }
            $dllDst = Join-Path $payloadPlugins $pluginDll.Target
            New-Item -ItemType Directory -Path $dllDst -Force | Out-Null
            Copy-Item -LiteralPath $dllSrc -Destination $dllDst
        }
        & (Join-Path $BuildRoot 'build/package-optional-art.ps1') -PayloadRoot (Join-Path $payload 'plugins/RuneSchema.Helpy') -StagingRoot $DistRoot -RepositoryRoot $BuildRoot

        # The release package promises usable shared registry and networking
        # bridges. Reject partial IoStore containers that cannot mount in game.
        foreach ($bridge in @(
            @{ Folder = 'RuneSchema.RegistryBridge\paks\RegistryBridge'; Name = 'RegistryBridge_P' },
            @{ Folder = 'RuneSchema.RegistryBridge\paks\MountBridge'; Name = 'RuneSchemaMountBridge_P' },
            @{ Folder = 'RSNetworking\paks\Networking'; Name = 'Networking_P' },
            @{ Folder = 'RuneSchema.QuestItems\paks\RuneSchemaQuestItems'; Name = 'RuneSchemaQuestItems_P' }
        )) {
            $bridgeContainer = Join-Path (Join-Path $payload 'plugins') $bridge.Folder
            foreach ($extension in @('.pak', '.utoc', '.ucas')) {
                $bridgePath = Join-Path $bridgeContainer ($bridge.Name + $extension)
                if (-not (Test-Path -LiteralPath $bridgePath -PathType Leaf) -or
                    (Get-Item -LiteralPath $bridgePath).Length -le 0) {
                    throw "RuneSchema package is missing bridge runtime file: $bridgePath"
                }
            }
        }

        $networkContentLockPath = Join-Path $SourceRoot 'content\RuneSchemaNetworking\CONTENT-RECEIPT.json'
        $networkContentLock = Get-Content -LiteralPath $networkContentLockPath -Raw | ConvertFrom-Json
        $networkContainerNames=@($networkContentLock.Containers | ForEach-Object Name | Sort-Object)
        if (($networkContainerNames -join ',') -ne 'Networking_P.pak,Networking_P.ucas,Networking_P.utoc') {
            throw 'Networking receipt must cover exactly the complete verified container triplet'
        }
        foreach ($container in $networkContentLock.Containers) {
            $contentFile = Join-Path $payloadPlugins ('RSNetworking\paks\Networking\' + $container.Name)
            if ((Get-Item -LiteralPath $contentFile).Length -ne $container.Bytes -or (Get-Sha256Hex $contentFile) -ne $container.SHA256) {
                throw "Shared networking content differs from its verified receipt: $contentFile"
            }
        }
        Copy-Item -LiteralPath $networkContentLockPath -Destination (Join-Path $payloadPlugins 'RSNetworking\CONTENT-RECEIPT.json')

        $questContentLockPath = Join-Path $SourceRoot 'content\RuneSchemaQuestItems\CONTENT-RECEIPT.json'
        $questContentLock = Get-Content -LiteralPath $questContentLockPath -Raw | ConvertFrom-Json
        foreach ($container in $questContentLock.Containers) {
            if ($container.Name -notmatch '^RuneSchemaQuestItems_P\.(pak|utoc|ucas)$') { throw 'Unexpected shared quest-items container name' }
            $contentFile = Join-Path $payloadPlugins ('RuneSchema.QuestItems\paks\RuneSchemaQuestItems\' + $container.Name)
            if ((Get-Item -LiteralPath $contentFile).Length -ne $container.Bytes -or (Get-Sha256Hex $contentFile) -ne $container.SHA256) {
                throw "Shared quest-items content differs from its verified receipt: $contentFile"
            }
        }
        Copy-Item -LiteralPath $questContentLockPath -Destination (Join-Path $payloadPlugins 'RuneSchema.QuestItems\CONTENT-RECEIPT.json')

        $regionContentLockPath = Join-Path $SourceRoot 'content\RuneSchemaRegionBridge\CONTENT-RECEIPT.json'
        if (Test-Path -LiteralPath $regionContentLockPath -PathType Leaf) {
            $regionContentLock = Get-Content -LiteralPath $regionContentLockPath -Raw | ConvertFrom-Json
            foreach ($container in $regionContentLock.Containers) {
                if ($container.Name -notmatch '^RuneSchemaRegionBridge_P\.(pak|utoc|ucas)$') { throw 'Unexpected shared region-bridge container name' }
                $contentFile = Join-Path $payloadPlugins ('RuneSchema.RegionBridge\paks\RuneSchemaRegionBridge\' + $container.Name)
                if (-not (Test-Path -LiteralPath $contentFile -PathType Leaf) -or
                    (Get-Item -LiteralPath $contentFile).Length -ne $container.Bytes -or (Get-Sha256Hex $contentFile) -ne $container.SHA256) {
                    throw "Shared region-bridge content differs from its verified receipt: $contentFile"
                }
            }
            Copy-Item -LiteralPath $regionContentLockPath -Destination (Join-Path $payloadPlugins 'RuneSchema.RegionBridge\CONTENT-RECEIPT.json')
        }

        $mountContentLockPath = Join-Path $SourceRoot 'content\RuneSchemaMountBridge\CONTENT-RECEIPT.json'
        if (Test-Path -LiteralPath $mountContentLockPath -PathType Leaf) {
            $mountContentLock = Get-Content -LiteralPath $mountContentLockPath -Raw | ConvertFrom-Json
            foreach ($container in $mountContentLock.Containers) {
                if ($container.Name -notmatch '^RuneSchemaMountBridge_P\.(pak|utoc|ucas)$') { throw 'Unexpected shared mount-bridge container name' }
                $contentFile = Join-Path $payloadPlugins ('RuneSchema.RegistryBridge\paks\MountBridge\' + $container.Name)
                if (-not (Test-Path -LiteralPath $contentFile -PathType Leaf) -or
                    (Get-Item -LiteralPath $contentFile).Length -ne $container.Bytes -or (Get-Sha256Hex $contentFile) -ne $container.SHA256) {
                    throw "Shared mount-bridge content differs from its verified receipt: $contentFile"
                }
            }
            Copy-Item -LiteralPath $mountContentLockPath -Destination (Join-Path $payloadPlugins 'RuneSchema.RegistryBridge\MOUNT-BRIDGE-RECEIPT.json')
        }

        # UE4SS enable marker.
        Set-Content -LiteralPath (Join-Path $payload 'enabled.txt') -Value '' -Encoding ascii
        $mods = Join-Path $payload 'mods'
        if (Test-Path $mods) { Remove-Item -LiteralPath $mods -Recurse -Force }
        # Keep the documented drop-in layout without shipping a load-order file
        # or sample mods that could replace an existing installation's content.
        New-Item -ItemType Directory -Path $mods -Force | Out-Null
        Copy-Item -LiteralPath $CoreDll -Destination (Join-Path $payload 'dlls\main.dll') -Force
        $sisterPlugin = Join-Path $payload 'plugins/RuneSchema.UE4SS.Bridge/dll'
        New-Item -ItemType Directory -Path $sisterPlugin -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path (Split-Path -Parent $CoreDll) 'RuneSchema.UE4SS.Bridge.dll') -Destination $sisterPlugin -Force
        # RSSaves (source/rssaves): plugin.json comes from source/plugins/RSSaves; the DLL, its Lua
        # scripts under the names its loader requires, and the author's license. Its options live in RuneSchema settings.ini [rssaves].
        $rssavesSource = Join-Path $SourceRoot 'rssaves'
        $rssaves = Join-Path $payload 'plugins/RSSaves'
        if (-not (Test-Path -LiteralPath (Join-Path $rssaves 'plugin.json') -PathType Leaf)) { throw 'The RSSaves plugin manifest is missing.' }
        $rssavesDll = Join-Path (Split-Path -Parent $CoreDll) 'RSSaves.dll'
        if (-not (Test-Path -LiteralPath $rssavesDll -PathType Leaf)) { throw "The RSSaves DLL is missing: $rssavesDll" }
        New-Item -ItemType Directory -Path (Join-Path $rssaves 'dll'), (Join-Path $rssaves 'scripts') -Force | Out-Null
        Copy-Item -LiteralPath $rssavesDll -Destination (Join-Path $rssaves 'dll/RSSaves.dll') -Force
        foreach ($script in @(
            @{ From = 'SteamCloudPreview.lua'; To = 'main.lua' },
            @{ From = 'NativeLoading.lua'; To = 'J4SSavesNativeLoading.lua' },
            @{ From = 'BlueprintSections.lua'; To = 'J4SSavesBlueprintSections.lua' },
            @{ From = 'SkipIntro.lua'; To = 'J4SSavesSkipIntro.lua' }
        )) {
            Copy-Item -LiteralPath (Join-Path $rssavesSource ('src/' + $script.From)) -Destination (Join-Path $rssaves ('scripts/' + $script.To)) -Force
        }
        Copy-Item -LiteralPath (Join-Path $rssavesSource 'license-jonesing4space.txt') -Destination (Join-Path $rssaves 'license-jonesing4space.txt') -Force
        Copy-HelpyDlls $HelpyDll (Join-Path $payload 'plugins\RuneSchema.Helpy\dll')
        Copy-HudPlugin $HelpyDll (Join-Path $payload 'plugins\RuneSchema.HUD')
        foreach($id in @('RuneSchema.ModMenu2','RuneSchema.Achievements','RuneSchema.Wiki','RuneSchema.RecoveryVault')){Copy-HelpyFeaturePlugin $HelpyDll $id (Join-Path $payload ('plugins/'+$id))}
        . (Join-Path $PSScriptRoot "runtime-layout.ps1")
        Set-RuneSchemaRuntimeLayout $payload
        $dlls = @(Get-ChildItem -LiteralPath $payload -Filter '*.dll' -File -Recurse | ForEach-Object FullName)
        if (-not $dlls) { throw "No RuneSchema DLLs found in $payload" }
        foreach ($dll in $dlls) { Assert-DllUncompressed $dll }
        Attempt-Signing $dlls
        # Keep the loose payload lean too: the launcher finalizes its notices
        # after this step, and must not recreate documentation/sample clutter.
        foreach ($extra in @('dlls/mappings/README.txt', 'settings/defaults/README.md',
            'settings/DLL-COMPRESSION.json', 'settings/MAPPINGS-SOURCE.json',
            'settings/jobs/building-menu.example.json', 'settings/jobs/character-editor.example.json')) {
            $extraPath = Join-Path $payload $extra
            if (Test-Path -LiteralPath $extraPath -PathType Leaf) { Remove-Item -LiteralPath $extraPath -Force }
        }
        # Strip any private activation key from the public Helpy tree BEFORE
        # packaging any public archive; local dev syncs under repo/plugins/RuneSchema
        # still write it below when not in CI.
        $helpyPayload = Join-Path $payload 'Helpy'
        Get-ChildItem -LiteralPath $helpyPayload -Filter '*.key' -File -Recurse -ErrorAction SilentlyContinue | Remove-Item -Force

        # Primary RuneSchema archives (both manual RuneSchema-<Version>.zip and
        # Vortex RuneSchema-<Version>-Vortex.zip) ship Core + Helpy already merged
        # inside the single RuneSchema/ payload folder.
        $zip = Join-Path $DistRoot "$Name.zip"
        if (Test-Path $zip) { Remove-Item -LiteralPath $zip -Force }
        Compress-Archive -LiteralPath $payload -DestinationPath $zip -CompressionLevel Optimal
        & (Join-Path $BuildRoot 'build/package-runtime.ps1') -SourceArchive $zip -DestinationArchive $zip -RepositoryRoot $BuildRoot
        & (Join-Path $BuildRoot 'build/package-licenses.ps1') -RepositoryRoot $BuildRoot -PayloadRoot $payload | Out-Null

        # One Vortex archive covers Steam and Game Pass through its FOMOD step.
        foreach ($retired in @("$Name-Vortex-Steam.zip","$Name-Vortex-GamePass.zip")) {
            $retiredPath=Join-Path $DistRoot $retired
            if(Test-Path -LiteralPath $retiredPath){Remove-Item -LiteralPath $retiredPath}
        }
        $vortexArchive=Join-Path $DistRoot "$Name-Vortex.zip"
        $coreVortexArchive=Join-Path $DistRoot "RuneSchema-Core-$Version-Vortex.zip"
        foreach ($oldVortex in @($vortexArchive, $coreVortexArchive)) {
            if(Test-Path -LiteralPath $oldVortex){Remove-Item -LiteralPath $oldVortex}
        }
        # Primary Combined FOMOD: RuneSchema + Helpy already merged in RuneSchema/.
        & (Join-Path $BuildRoot 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath $vortexArchive -Version $Version -RepositoryRoot $BuildRoot | Out-Null

        # Split Helpy into its own standalone add-on staging tree for the
        # separate Helpy-only FOMOD/manual archive and Core-only FOMOD.
        $helpyPackageRoot = Join-Path $DistRoot "RuneSchema-Helpy-$Version"
        if (Test-Path -LiteralPath $helpyPackageRoot) { Remove-Item -LiteralPath $helpyPackageRoot -Recurse -Force }
        $helpyStage = Join-Path $helpyPackageRoot 'RuneSchema\Helpy'
        New-Item -ItemType Directory -Path (Split-Path -Parent $helpyStage) -Force | Out-Null
        Move-Item -LiteralPath $helpyPayload -Destination $helpyStage
        $helpyVortexArchive = Join-Path $DistRoot "RuneSchema-Helpy-$Version-Vortex.zip"
        $helpyManualArchive = Join-Path $DistRoot "RuneSchema-Helpy-$Version.zip"
        foreach ($oldHelpyArchive in @($helpyVortexArchive, $helpyManualArchive)) {
            if (Test-Path -LiteralPath $oldHelpyArchive) { Remove-Item -LiteralPath $oldHelpyArchive -Force }
        }
        & (Join-Path $BuildRoot 'build/package-helpy-vortex.ps1') -HelpyRoot $helpyStage -OutputPath $helpyVortexArchive -ManualOutputPath $helpyManualArchive -Version $Version -RepositoryRoot $BuildRoot | Out-Null
        Write-Host "Created $helpyManualArchive and $helpyVortexArchive" -ForegroundColor Green

        # Core-only FOMOD (no Helpy/).
        & (Join-Path $BuildRoot 'build/package-vortex.ps1') -RuneSchemaRoot $payload -OutputPath $coreVortexArchive -Version $Version -RepositoryRoot $BuildRoot | Out-Null
        Write-Host "Created $vortexArchive (Merged Core+Helpy FOMOD), $coreVortexArchive (Core FOMOD), and $helpyVortexArchive (Helpy FOMOD)" -ForegroundColor Green
    }

    Ensure-BuildDependencies
    foreach ($required in @((Join-Path $RawSource 'CMakeLists.txt'), $CleanBase)) {
        if (-not (Test-Path -LiteralPath $required)) { throw "Required build input is missing: $required" }
    }
    $cmake = Find-Exe 'cmake.exe'; $git = Find-Exe 'git.exe'
    if (-not $cmake -or -not $git) { throw 'CMake and Git are required and must be on PATH.' }
    Initialize-MsvcEnvironment
    Initialize-RustToolchain
    Initialize-GitHubTransport
    $ue4ssPin = Ensure-UE4SSSource
    Write-Host "RuneSchema will compile against pinned UE4SS $ue4ssPin." -ForegroundColor DarkCyan
    if ($Clean -and -not $PluginOnly) {
        foreach ($path in @($BuildCache, $DistRoot)) {
            Remove-SafeTree $path
        }
    }
    New-Item -ItemType Directory -Path $BuildCache, $DistRoot -Force | Out-Null
    $universal = Invoke-UniversalBuild -OnlyPlugin:$PluginOnly
    if ($Tests) {
        Write-Host "`n=== Optional RuneSchema contract tests ===" -ForegroundColor Cyan
        $dependencyRoot = Join-Path $universal.Build '_deps'
        $jsonHeaders = Join-Path $dependencyRoot 'nlohmann_json-src\include'
        $glazeHeaders = Join-Path $dependencyRoot 'glaze-src\include'
        $contractBuild = Join-Path $BuildCache 'contracts'
        $contractSource = Join-Path $RawSource 'core'
        $contractConfigureArgs = @(
            '-S', $contractSource,
            '-B', $contractBuild,
            '-G', 'Ninja',
            "-DRUNESCHEMA_JSON_INCLUDE_DIR=$jsonHeaders",
            "-DRUNESCHEMA_GLAZE_INCLUDE_DIR=$glazeHeaders",
            # RSSaves' Lua script tests run on a Lua built from the sources Helpy already fetched.
            "-DRUNESCHEMA_LUA_SOURCE_DIR=$(Join-Path $dependencyRoot 'helpy_lua-src')",
            '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_SUPPRESS_REGENERATION=ON',
            '-Wno-author',
            '-Wno-deprecated'
        )
        Ensure-CMakeConfigured $contractSource $contractBuild $contractConfigureArgs 'release contract tests'

        $releaseContracts = if ($PluginOnly) {
            @('helpy-instant-open')
        } else {
            @(
                'vendor-offers','vendor-spawn-gate','loader-schemas','npc-catalog','npc-cleanup-contract','human-npc-visibility-contract','player-activity-events',
                'quest-gameplay-owner','quest-native-contract','quest-definition','quest-kill-credit','summon-kill-credit','summon-kill-credit-contract','event-definition',
                'item-cart','asset-preload-plan','helpy-lazy-thread','alpha-ui-contract','icon-capture-schedule','helpy-popup-input','npc-journal-unlocks','helpy-kit-files',
                'consume-queue','ordered-callbacks','authoring-policy','unreal-readiness','ghost-tools-options','surge-evade-rules','ModFolderLayoutTests','example-mods','startup-trace-optin',
                'character-entry-recovery-contract',
                'appearance-defaults-contract',
                'dialogue-definition','building-preview-safety','building-clone-contract',
                'static-building-assembly-contract','quest-building-lifecycle-contract','owned-save-cleanup-contract',
                'world-building-registry-validation','temporary-resource-lifecycle-contract',
                'resource-additional-drops','resource-scale-idempotence','niagara-preset',
                'time-of-day-contract','registry-patch-plan','cooked-pak-registry-manifest','registry-manifest-summary','skills-loader','prayers-loader','mounts-loader','extended-loaders','starter-preflight','network-identity-plan','network-identity-sync','building-network-guard','registry-bridge-lifecycle-contract',
                'presentation-transport-contract','summoning-authority-contract','cooked-registry-discovery-contract',
                'json-document','asset-patch-v2-contract','helpy-instant-open',
                'auto-reload-scope','row-name-glob','json-value-checks','loader-pass','effect-replacement-check',
                'plugin-catalog-compatibility','item-snapshot-contract','recipe-placement-contract',
                'loader-folder-case','usmap-index','native-binding-resolution','identity-only-cleanup','rssaves-kept-records','persistence-diagnostic-ledger','native-persistence-policy','character-load-audit','quick-load-settings','quick-launch-contract','quick-launch-configuration','additional-logging',
                'vendor-category-refresh-contract','storefront-lanes','state-storage-contract',
                'equipment-storefront-lane','ammo-family-rules','native-contract','journal-failure-isolation',
                'journal-wingdk-lane','journal-save-ownership','journal-player-selection','journal-unlock-condition','loader-lifecycle-contract',
                'recipe-reference-contract','main-menu-log-budget','runtime-widget-contract','ue4ss-companion-bootstrap-contract','config-settings','config-migration',
                'persistence-mode-contract','preview-refresh-contract','logic-pak-bridge-contract',
                'blueprint-path-rules','region-bridge-contract'
            )
        }
        # RSSaves (source/rssaves): the J4SSaves 1.3.2 test suite plus RSSaves' settings.ini test. The three Lua tests run on
        # rssaves-lua, which has no test of its own.
        $rssavesTests = @(
            'rssaves-native-load','rssaves-loadout-retry','rssaves-bypass-restore','rssaves-skill-retention','rssaves-save-store','rssaves-save-store-delete',
            'rssaves-gamepass-carry','rssaves-gamepass-transfer','rssaves-xbox-runtime','rssaves-lane-parity','rssaves-portable-save','rssaves-embedded-receipt',
            'rssaves-save-receipt','rssaves-runeschema-settings','rssaves-keep-skills','rssaves-blueprint-sections','rssaves-native-loading-policy','rssaves-skip-intro'
        )
        $rssavesTargets = @($rssavesTests | Where-Object { $_ -notin @('rssaves-blueprint-sections','rssaves-native-loading-policy','rssaves-skip-intro') }) + 'rssaves-lua'
        if (-not $PluginOnly) {
            & ninja.exe -C $contractBuild @rssavesTargets
            if ($LASTEXITCODE) { & ninja.exe -C $contractBuild -j 1 @rssavesTargets }
            if ($LASTEXITCODE) { throw "RSSaves test build failed (exit $LASTEXITCODE)." }
            $rssavesPattern = '^(' + (($rssavesTests | ForEach-Object {[regex]::Escape($_)}) -join '|') + ')$'
            Invoke-Checked 'ctest.exe' @('--test-dir', $contractBuild, '--output-on-failure', '-R', $rssavesPattern) 'RSSaves tests'
            $rssavesListed = @(& ctest.exe --test-dir $contractBuild -N -R $rssavesPattern | Select-String '^\s*Test\s+#')
            if ($rssavesListed.Count -ne $rssavesTests.Count) { throw "Expected $($rssavesTests.Count) RSSaves tests, found $($rssavesListed.Count)." }
        }

        & ninja.exe -C $contractBuild @releaseContracts
        if ($LASTEXITCODE) { & ninja.exe -C $contractBuild -j 1 @releaseContracts }
        if ($LASTEXITCODE) { throw "Optional contract test build failed (exit $LASTEXITCODE)." }

        $contractPattern = '^(' + (($releaseContracts | ForEach-Object {[regex]::Escape($_)}) -join '|') + ')$'
        Invoke-Checked 'ctest.exe' @('--test-dir', $contractBuild, '--output-on-failure', '-R', $contractPattern) 'Optional contract tests'
        & (Join-Path $BuildRoot 'build/tests/release-version.ps1') -Root $BuildRoot
        & (Join-Path $BuildRoot 'build/tests/public-release-keys.ps1') -Root $BuildRoot
        & (Join-Path $BuildRoot 'build/test-package-optional-art.ps1')
        & (Join-Path $BuildRoot 'build/test-package-mappings.ps1')
        & (Join-Path $BuildRoot 'build/tests/vortex-package.ps1')
    } else {
        Write-Host "`nSkipping internal contract tests for normal package build." -ForegroundColor DarkGray
        Write-Host "Run Build RuneSchema.bat -Tests to execute the supported local contract suite." -ForegroundColor DarkGray
    }

    $helpy = $universal.Helpy
    if (-not (Test-Path $helpy -PathType Leaf)) { throw "Built Helpy DLL not found: $helpy" }
    $desktopArchive=Join-Path $DistRoot "RuneSchema.Helpy-Standalone-$Version.zip"
    if(Test-Path -LiteralPath $desktopArchive){Remove-Item -LiteralPath $desktopArchive}
    & (Join-Path $BuildRoot 'build/package-helpy-desktop.ps1') -Executable (Join-Path (Split-Path -Parent $helpy) 'Helpy.exe') -OutputPath $desktopArchive
    if ($PluginOnly) {
        New-HelpyPluginPackage $helpy
        Write-Host "`n$Version Helpy-only build complete: $DistRoot" -ForegroundColor Green
        return
    }
    Copy-Item -LiteralPath $universal.Core `
        -Destination (Join-Path $DistRoot "RuneSchema-$Version.dll") -Force
    New-Package "RuneSchema-$Version" $universal.Core $helpy
    $pluginRoot = Join-Path $BuildRoot 'plugins'
    if (Test-Path $pluginRoot) { Remove-Item -LiteralPath $pluginRoot -Recurse -Force }
    New-Item -ItemType Directory -Path $pluginRoot -Force | Out-Null
    $package = Get-ChildItem -LiteralPath $DistRoot -Directory -Filter "RuneSchema-$Version" | Select-Object -First 1
    if (-not $package) { throw 'RuneSchema package directory was not produced.' }
    $helpyPackage = Get-ChildItem -LiteralPath $DistRoot -Directory -Filter "RuneSchema-Helpy-$Version" | Select-Object -First 1
    if (-not $helpyPackage) { throw 'RuneSchema Helpy package directory was not produced.' }
    New-Item -ItemType Directory -Path (Join-Path $pluginRoot 'RuneSchema') -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $package.FullName 'RuneSchema\dlls') -Destination (Join-Path $pluginRoot 'RuneSchema\dlls') -Recurse
    Copy-Item -LiteralPath (Join-Path $helpyPackage.FullName 'RuneSchema\Helpy') -Destination (Join-Path $pluginRoot 'RuneSchema\Helpy') -Recurse
    $localModMenu = Join-Path $pluginRoot 'RuneSchema\Helpy\plugins\RuneSchema.ModMenu2'
    if (Test-Path -LiteralPath $localModMenu -PathType Container) { Write-ModMenu2Key $localModMenu }
    Copy-Item -LiteralPath (Join-Path $package.FullName 'RuneSchema\sm.json') -Destination (Join-Path $pluginRoot 'RuneSchema\sm.json')
    Write-Host "`n$Version build complete: $DistRoot" -ForegroundColor Green
    Write-Host 'UE4SS storefront packages are distributed separately from RuneSchema build output.' -ForegroundColor DarkGray
} catch {
    Write-Error $_
    exit 1
} finally {
    if ($OwnTranscript) {
        try { Stop-Transcript | Out-Null } catch {}
    }
}
