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
$preset = if ($Configuration -eq "Release") {
    "linux-clang-lld-release"
} else {
    "linux-clang-lld"
}

if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    throw "Docker is required; AnyPS1 does not use host compilers."
}
$test = ""
if (-not $SkipTests) {
    $test = if ($Target -eq "windows") {
        " && ctest --preset $preset -R '^pe_'"
    } else {
        " && ctest --preset $preset"
    }
}
$command = "python3 tools/verify_toolchain.py && cmake --preset $preset && " +
    "cmake --build --preset $preset --parallel$test"
docker run --rm -v "${root}:/workspace" -w /workspace `
    anyps1-toolchain:18.1.8 bash -lc $command
exit $LASTEXITCODE
