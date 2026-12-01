[CmdletBinding()]
param(
    [ValidateSet("windows", "linux")]
    [string]$Target = "windows",
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug",
    [switch]$AllowNewer,
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$preset = if ($Configuration -eq "Release") {
    if ($Target -eq "windows") { "windows-clang-lld-release" } else { "linux-clang-lld-release" }
} else {
    if ($Target -eq "windows") { "windows-clang-lld" } else { "linux-clang-lld" }
}

if ($Target -eq "linux") {
    if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
        throw "Docker is required to build the Linux relinker from Windows."
    }
    docker build -f (Join-Path $root ".devcontainer\Dockerfile") `
        -t anyps1-toolchain:18.1.8 $root
    $test = if ($SkipTests) { "" } else {
        " && cmake --build --preset $preset --parallel" +
        " && ctest --preset $preset"
    }
    docker run --rm -v "${root}:/workspace" -w /workspace `
        anyps1-toolchain:18.1.8 sh -lc `
        "python3 tools/verify_toolchain.py && cmake --preset $preset$test"
    exit $LASTEXITCODE
}

$verifyArguments = @((Join-Path $root "tools\verify_toolchain.py"))
if ($AllowNewer) { $verifyArguments += "--allow-newer" }
& py -3.12 $verifyArguments
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Push-Location $root
try {
    cmake --preset $preset
    cmake --build --preset $preset --parallel
    if (-not $SkipTests) { ctest --preset $preset }
} finally {
    Pop-Location
}
