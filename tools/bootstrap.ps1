[CmdletBinding()]
param(
    [switch]$VerifyOnly,
    [switch]$AllowNewer
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$lock = Get-Content (Join-Path $root "tools\toolchain.lock.json") -Raw |
    ConvertFrom-Json
$tools = $lock.windows

if (-not $VerifyOnly) {
    if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
        throw "winget is required to install the pinned Windows toolchain."
    }
    foreach ($package in @(
        @{ Id = "Kitware.CMake"; Version = $tools.cmake },
        @{ Id = "Ninja-build.Ninja"; Version = $tools.ninja },
        @{ Id = "LLVM.LLVM"; Version = $tools.clang },
        @{ Id = "Python.Python.3.12"; Version = $tools.python }
    )) {
        winget install --exact --id $package.Id --version $package.Version `
            --accept-package-agreements --accept-source-agreements
    }
    winget install --exact --id Microsoft.VisualStudio.2022.BuildTools `
        --accept-package-agreements --accept-source-agreements `
        --override "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
}

$env:PATH =
    "C:\Program Files\LLVM\bin;" +
    "C:\Program Files\CMake\bin;" +
    "C:\Program Files\Ninja-build;" +
    "C:\Program Files\Python312;" +
    $env:PATH

$vswhere = Join-Path `
    ${env:ProgramFiles(x86)} `
    "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhere) {
    $installation = & $vswhere `
        -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -property installationPath
    if ($installation) {
        $devCommand = Join-Path $installation `
            "Common7\Tools\VsDevCmd.bat"
        if (Test-Path $devCommand) {
            & cmd.exe /d /s /c "call `"$devCommand`" -arch=x64 -host_arch=x64 >nul && set" |
                ForEach-Object {
                    if ($_ -match "^([^=]+)=(.*)$") {
                        [Environment]::SetEnvironmentVariable(
                            $Matches[1],
                            $Matches[2],
                            "Process")
                    }
                }
        }
    }
}

$arguments = @((Join-Path $root "tools\verify_toolchain.py"))
if ($AllowNewer) { $arguments += "--allow-newer" }
& py -3.12 $arguments
exit $LASTEXITCODE
