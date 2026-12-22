[CmdletBinding()]
param(
    [switch]$VerifyOnly,
    [switch]$Rebuild,
    [switch]$Fast
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$image = "anyps1-toolchain:18.1.8"
$fingerprintInputs = @(
    (Join-Path $root ".devcontainer\Dockerfile"),
    (Join-Path $root "tools\toolchain.lock.json")
)
$fingerprintHasher = [System.Security.Cryptography.SHA256]::Create()
try {
    $fingerprintText = (
        $fingerprintInputs | ForEach-Object {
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
    & git -C $root submodule foreach --recursive `
        "git fetch --force --tags origin"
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
$imageFingerprint = ""
if ($imageExists) {
    $imageFingerprint = & docker image inspect $image `
        --format '{{ index .Config.Labels "org.anyps1.toolchain-fingerprint" }}'
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
$imageMatches = $imageFingerprint -eq $fingerprint
if ($VerifyOnly -and -not $imageMatches) {
    throw "Toolchain image is stale; run tools/bootstrap.ps1."
}
if ((-not $VerifyOnly) -and ($Rebuild -or -not $imageExists)) {
    docker build -f (Join-Path $root ".devcontainer\Dockerfile") `
        --load `
        --label "org.anyps1.toolchain-fingerprint=$fingerprint" `
        -t $image $root
}
elseif ((-not $VerifyOnly) -and -not $imageMatches) {
    docker build -f (Join-Path $root ".devcontainer\Dockerfile") `
        --load `
        --label "org.anyps1.toolchain-fingerprint=$fingerprint" `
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
