[CmdletBinding()]
param(
    [ValidateSet("windows", "linux")]
    [string]$Target = "windows",
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug",
    [switch]$SkipTests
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
docker image inspect $image *> $null
if ($LASTEXITCODE -ne 0) {
    throw "Toolchain image $image is missing; run tools/bootstrap.sh."
}
$test = ""
if (-not $SkipTests) {
    $test = if ($Target -eq "windows") {
        " && ctest --preset $preset -L windows-target"
    } else {
        " && ctest --preset $preset"
    }
}
$command = "python3 tools/verify_toolchain.py && cmake --preset $preset && " +
    "cmake --build --preset $preset --parallel$test"
docker run --rm -v "${root}:/work" -w /work `
    $image bash -lc $command
exit $LASTEXITCODE
