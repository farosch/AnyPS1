[CmdletBinding()]
param(
    [switch]$VerifyOnly
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    throw "Docker is required; AnyPS1 does not install host compilers."
}

if (-not $VerifyOnly) {
    docker build -f (Join-Path $root ".devcontainer\Dockerfile") `
        -t anyps1-toolchain:18.1.8 $root
}
docker run --rm -v "${root}:/workspace" -w /workspace `
    anyps1-toolchain:18.1.8 python3 tools/verify_toolchain.py
exit $LASTEXITCODE
