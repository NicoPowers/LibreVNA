<#
.SYNOPSIS
    Builds and deploys LibreVNA-GUI.exe locally on Windows using MSYS2 UCRT64 Qt 6.
.PARAMETER Zip
    Also packs the deployed folder into this zip file, laid out like the
    LibreVNA-GUI_Windows-<tag>.zip release asset (files at the top level).
.EXAMPLE
    .\Software\PC_Application\scripts\windows-ucrt64-build.ps1
.EXAMPLE
    .\Software\PC_Application\scripts\windows-ucrt64-build.ps1 -Zip LibreVNA-GUI_Windows-v1.6.5.2.zip
#>
param(
    [string]$MsysRoot = "C:\msys64",
    [switch]$Clean,
    [string]$Zip
)

$ErrorActionPreference = "Stop"
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$proFile = Join-Path $repoRoot "Software\PC_Application\LibreVNA-GUI\LibreVNA-GUI.pro"
$buildDir = Join-Path $repoRoot "build-local"
$distDir = Join-Path $repoRoot "dist-local"
$ucrtBin = Join-Path $MsysRoot "ucrt64\bin"

# Runs a native tool and fails only on a non-zero exit code. Windows PowerShell 5.1
# turns any stderr line into an error record when output is redirected, so with
# ErrorActionPreference=Stop a harmless warning (windeployqt prints several) would
# abort the build halfway through deploying.
function Invoke-Tool {
    param([string]$Tool, [string[]]$Arguments)
    $ErrorActionPreference = "Continue"
    & $Tool @Arguments 2>&1 | ForEach-Object { "$_" }
    if ($LASTEXITCODE -ne 0) { throw "$Tool failed with exit code $LASTEXITCODE" }
}

if (-not (Test-Path (Join-Path $ucrtBin "qmake6.exe"))) {
    throw "qmake6.exe not found in $ucrtBin. Install MSYS2 packages: mingw-w64-ucrt-x86_64-{gcc,make,qt6-base,qt6-svg,libusb}"
}

$env:PATH = "$ucrtBin;$env:PATH"

if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $buildDir
}
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null

Push-Location $buildDir
try {
    $libusbInc = (Join-Path $MsysRoot "ucrt64\include\libusb-1.0").Replace("\", "/")
    Invoke-Tool qmake6 @($proFile, "INCLUDEPATH+=$libusbInc", "CONFIG+=release")

    $jobs = [Environment]::ProcessorCount
    Invoke-Tool mingw32-make @("-j", "$jobs")

    if (Test-Path $distDir) { Remove-Item -Recurse -Force $distDir }
    New-Item -ItemType Directory -Force -Path $distDir | Out-Null
    $exe = Join-Path $distDir "LibreVNA-GUI.exe"
    Copy-Item (Join-Path $buildDir "release\LibreVNA-GUI.exe") $exe

    Invoke-Tool windeployqt6 @("--no-translations", "--no-opengl-sw", $exe)
    $ldd = Join-Path $MsysRoot "usr\bin\ldd.exe"
    if (Test-Path $ldd) {
        $deps = Invoke-Tool $ldd @($exe) | Select-String "/ucrt64/bin/" | ForEach-Object {
            if ($_ -match "(/ucrt64/bin/\S+)") {
                Join-Path $MsysRoot ($matches[1].TrimStart("/").Replace("/", "\"))
            }
        }
        foreach ($d in ($deps | Sort-Object -Unique)) {
            if (Test-Path $d) { Copy-Item $d $distDir -Force }
        }
    }

    Write-Host "Built and deployed: $exe"
} finally {
    Pop-Location
}

if ($Zip) {
    $zipPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Zip)
    if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
    # Not Compress-Archive: in Windows PowerShell 5.1 it stores paths with backslashes.
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [System.IO.Compression.ZipFile]::CreateFromDirectory($distDir, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)
    Write-Host "Packed release zip: $zipPath"
}
