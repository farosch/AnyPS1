[CmdletBinding()]
param(
    [ValidateSet("windows", "linux")]
    [string]$Target = "windows",
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug",
    [switch]$SkipTests,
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
& (Join-Path $PSScriptRoot "bootstrap.ps1")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$test = ""
if (-not $SkipTests) {
    $test = if ($Target -eq "windows") {
        " && ctest --preset $preset -L windows-target --parallel $TestJobs"
    } else {
        " && ctest --preset $preset --parallel $TestJobs"
    }
}
$command = "cmake --preset $preset && " +
    "cmake --build --preset $preset --parallel$test"
docker run --rm -v "${root}:/work" -w /work `
    $image bash -lc $command
exit $LASTEXITCODE
