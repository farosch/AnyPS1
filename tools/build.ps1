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
$presetFile = Join-Path $root "CMakePresets.json"
$needsConfigure = $Reconfigure -or -not (Test-Path $cache)
if (-not $needsConfigure -and (Test-Path $presetFile) -and
    (Get-Item $presetFile).LastWriteTimeUtc -gt
        (Get-Item $cache).LastWriteTimeUtc) {
    $needsConfigure = $true
}
$configure = if ($needsConfigure) { "cmake --preset $preset && " } else { "" }
$command = $configure + "cmake --build --preset $preset --parallel$test"
$dockerOptions = @()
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
exit $LASTEXITCODE
