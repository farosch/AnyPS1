[CmdletBinding()]
param(
    [switch]$VerifyOnly,
    [switch]$Rebuild,
    [switch]$Fast
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$image = "anyps1-toolchain:18.1.8"
if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    throw "Docker is required; AnyPS1 does not install host compilers."
}
if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    throw "Git is required to initialize AnyPS1 submodules."
}

Write-Host "Checking AnyPS1 submodules..."
if (-not $Fast) {
    & git -C $root submodule sync --recursive
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
$submoduleStatus = & git -C $root submodule status --recursive
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if ($submoduleStatus | Where-Object { $_ -match '^[+\-U]' }) {
    & git -C $root submodule update --init --recursive --jobs 8
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

docker image inspect $image *> $null
$imageExists = $LASTEXITCODE -eq 0
if ((-not $VerifyOnly) -and ($Rebuild -or -not $imageExists)) {
    docker build -f (Join-Path $root ".devcontainer\Dockerfile") `
        -t $image $root
}
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
docker image inspect $image *> $null
if ($LASTEXITCODE -ne 0) {
    throw "Toolchain image anyps1-toolchain:18.1.8 is missing; run tools/bootstrap.ps1."
}

if (-not $Fast) {
    docker run --rm -v "${root}:/work" -w /work `
        $image python3 tools/verify_toolchain.py
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
