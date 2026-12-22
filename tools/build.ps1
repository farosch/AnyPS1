[CmdletBinding()]
param(
    [ValidateSet("windows", "linux")]
    [string]$Target = "windows",
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug",
    [switch]$Reconfigure,
    [switch]$SkipTests,
    [string]$RelinkPackage,
    [switch]$DisableRelinkCache,
    [ValidateRange(1, 64)]
    [int]$RelinkJobs = 8,
    [ValidateRange(1, 64)]
    [int]$TestJobs = 8
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$image = "anyps1-toolchain:18.1.8"
$preset = if ($Configuration -eq "Release") {
    "linux-clang-lld-release"
} else {
    "linux-clang-lld"
}

if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    throw "Docker is required; AnyPS1 does not use host compilers."
}
& (Join-Path $PSScriptRoot "bootstrap.ps1") -Fast
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$test = ""
if (-not $SkipTests) {
    $test = if ($Target -eq "windows") {
        " && ctest --preset $preset -L windows-target --parallel $TestJobs"
    } else {
        " && ctest --preset $preset --parallel $TestJobs"
    }
}
$buildRelative = if ($Configuration -eq "Release") {
    "build\linux-x64\release"
} else {
    "build\linux-x64\debug"
}
$buildDirectory = Join-Path $root $buildRelative
$cache = Join-Path $buildDirectory "CMakeCache.txt"
$fingerprintMarker = Join-Path $buildDirectory ".toolchain-fingerprint"
$fingerprintHasher = [System.Security.Cryptography.SHA256]::Create()
try {
    $fingerprintText = (
        @(
        (Join-Path $root ".devcontainer\Dockerfile"),
        (Join-Path $root "tools\toolchain.lock.json")
        ) | ForEach-Object {
            [System.IO.File]::ReadAllText($_) `
                -replace "`r`n", "`n" `
                -replace "`r", "`n"
        }
    ) -join ""
    $fingerprintBytes =
        [System.Text.Encoding]::UTF8.GetBytes($fingerprintText)
    $fingerprint = [BitConverter]::ToString(
        $fingerprintHasher.ComputeHash(
            $fingerprintBytes
        )).Replace("-", "").ToLowerInvariant()
} finally {
    $fingerprintHasher.Dispose()
}
$toolchainChanged =
    -not (Test-Path $fingerprintMarker) -or
    (Get-Content -LiteralPath $fingerprintMarker -Raw).Trim() -ne $fingerprint
$presetFile = Join-Path $root "CMakePresets.json"
$needsConfigure = $Reconfigure -or -not (Test-Path $cache)
if (-not $needsConfigure -and (Test-Path $presetFile) -and
    (Get-Item $presetFile).LastWriteTimeUtc -gt
        (Get-Item $cache).LastWriteTimeUtc) {
    $needsConfigure = $true
}
$configure = if ($needsConfigure) { "cmake --preset $preset && " } else { "" }
$clean = if ($toolchainChanged -and (Test-Path $cache)) {
    "(cmake --build --preset $preset --target clean || true) && "
} else {
    ""
}
$command = $configure + $clean +
    "cmake --build --preset $preset --parallel$test"
$dockerOptions = @(
    "-e",
    "ANYPS1_TOOLCHAIN_FINGERPRINT=$fingerprint"
)
if ($DisableRelinkCache) {
    if (-not $RelinkPackage) {
        throw "-DisableRelinkCache requires -RelinkPackage."
    }
    $dockerOptions += @("-e", "ANYPS1_DISABLE_CACHE=1")
}
if ($RelinkPackage) {
    $dockerOptions += @("-e", "ANYPS1_RELINK_JOBS=$RelinkJobs")
}
if ($RelinkPackage) {
    $packagePath = (Resolve-Path $RelinkPackage -ErrorAction Stop).Path
    $rootPrefix = $root.TrimEnd("\") + "\"
    if (-not $packagePath.StartsWith(
            $rootPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "-RelinkPackage must be inside the repository."
    }
    $packageRelative = $packagePath.Substring($rootPrefix.Length) `
        -replace "\\", "/"
    $containerPackage = "/work/$packageRelative"
    $quotedPackage = "'" + $containerPackage.Replace("'", "'\''") + "'"
    $relinker = "./" + $buildRelative.Replace("\", "/") + "/anyps1"
    $command += " && $relinker --target $Target $quotedPackage"
}
docker run --rm @dockerOptions -v "${root}:/work" -w /work `
    $image bash -lc $command
if ($LASTEXITCODE -eq 0 -and -not $SkipTests) {
    [System.IO.Directory]::CreateDirectory($buildDirectory) *> $null
    [System.IO.File]::WriteAllText($fingerprintMarker, "$fingerprint`n")
} elseif ($LASTEXITCODE -eq 0) {
    [System.IO.Directory]::CreateDirectory($buildDirectory) *> $null
    [System.IO.File]::WriteAllText($fingerprintMarker, "$fingerprint`n")
}
exit $LASTEXITCODE
