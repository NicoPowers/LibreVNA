<#
.SYNOPSIS
    Builds and deploys LibreVNA-GUI.exe locally on Windows using MSYS2 UCRT64 Qt 6.
.EXAMPLE
    .\Software\PC_Application\build-windows-ucrt64.ps1
#>
param(
    [string]$MsysRoot = "C:\msys64",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$proFile = Join-Path $repoRoot "Software\PC_Application\LibreVNA-GUI\LibreVNA-GUI.pro"
$buildDir = Join-Path $repoRoot "build-local"
$distDir = Join-Path $repoRoot "dist-local"
$ucrtBin = Join-Path $MsysRoot "ucrt64\bin"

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
    & qmake6 $proFile "INCLUDEPATH+=$libusbInc" "CONFIG+=release"
    if ($LASTEXITCODE -ne 0) { throw "qmake6 failed with exit code $LASTEXITCODE" }

    $jobs = [Environment]::ProcessorCount
    & mingw32-make -j $jobs
    if ($LASTEXITCODE -ne 0) { throw "mingw32-make failed with exit code $LASTEXITCODE" }

    if (Test-Path $distDir) { Remove-Item -Recurse -Force $distDir }
    New-Item -ItemType Directory -Force -Path $distDir | Out-Null
    Copy-Item (Join-Path $buildDir "release\LibreVNA-GUI.exe") (Join-Path $distDir "LibreVNA-GUI.exe")

    & windeployqt6 --no-translations --no-opengl-sw (Join-Path $distDir "LibreVNA-GUI.exe")
    $ldd = Join-Path $MsysRoot "usr\bin\ldd.exe"
    if (Test-Path $ldd) {
        $deps = & $ldd (Join-Path $distDir "LibreVNA-GUI.exe") | Select-String "/ucrt64/bin/" | ForEach-Object {
            if ($_ -match "(/ucrt64/bin/\S+)") {
                Join-Path $MsysRoot ($matches[1].TrimStart("/").Replace("/", "\"))
            }
        }
        foreach ($d in ($deps | Sort-Object -Unique)) {
            if (Test-Path $d) { Copy-Item $d $distDir -Force }
        }
    }

    Write-Host "Built and deployed: $(Join-Path $distDir 'LibreVNA-GUI.exe')"
} finally {
    Pop-Location
}
