# Packages a Windows build for a release: a portable zip and an Inno Setup installer.
#   pwsh tools/release/package-windows.ps1 <version> <build dir> <output dir>
# Run from the repository root. Installs Inno Setup with Chocolatey when ISCC.exe is missing.
param(
    [Parameter(Mandatory)][string]$Version,
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$OutDir
)
$ErrorActionPreference = 'Stop'
$name = "Moonsprout-$Version-windows-x64"
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path
$work = Join-Path ([System.IO.Path]::GetTempPath()) ("moonsprout-" + [guid]::NewGuid())
$dir = Join-Path $work 'Moonsprout'
New-Item -ItemType Directory -Force $dir | Out-Null
try {
    # The program, the DLLs the build put next to it (Dawn's shader compiler), res/ and the notices.
    Copy-Item (Join-Path $BuildDir 'mppm.exe') (Join-Path $dir 'Moonsprout.exe')
    Get-ChildItem $BuildDir -Filter *.dll | Copy-Item -Destination $dir
    Copy-Item -Recurse (Join-Path $BuildDir 'res') (Join-Path $dir 'res')
    # The shipped shader list (docs/SHADER_CACHE.md), next to the program where Aurora looks for it.
    $seed = Join-Path $BuildDir 'initial_pipeline_cache.db'
    if (Test-Path $seed) { Copy-Item $seed (Join-Path $dir 'initial_pipeline_cache.db') }
    Copy-Item LICENSE.MD (Join-Path $dir 'LICENSE.txt')
    $licenses = Join-Path $work 'licenses'
    & bash tools/release/collect-licenses.sh ($BuildDir -replace '\\', '/') ($licenses -replace '\\', '/')
    if ($LASTEXITCODE -ne 0) { throw "collect-licenses.sh failed ($LASTEXITCODE)" }
    Copy-Item -Recurse $licenses (Join-Path $dir 'licenses')
    Copy-Item tools/release/README-release.txt (Join-Path $dir 'README.txt')
    # RecompLauncher reads recomplauncher.json next to Moonsprout.exe (top of the portable zip).
    Copy-Item recomplauncher.json (Join-Path $dir 'recomplauncher.json')
    Get-ChildItem $dir | Format-Table Name, Length

    # Installer (no portable.txt: an installed copy keeps its data in %APPDATA%\mppm).
    $iscc = 'C:\Program Files (x86)\Inno Setup 6\ISCC.exe'
    if (-not (Test-Path $iscc)) {
        choco install innosetup --no-progress -y | Out-Host
    }
    # /O: the installer goes straight to the output folder, not into packaging/windows/ in the git tree.
    & $iscc /Qp "/O$OutDir" "/DAppVersion=$Version" "/DSourceDir=$dir" "/DOutputName=$name-setup" packaging/windows/moonsprout.iss
    if ($LASTEXITCODE -ne 0) { throw "ISCC failed ($LASTEXITCODE)" }

    # Portable zip: the same folder plus portable.txt, so settings and saves stay in Moonsprout\data.
    Set-Content -Path (Join-Path $dir 'portable.txt') -Value @(
        'This file makes Moonsprout portable: settings, saves and mods are kept in the "data" folder',
        'next to Moonsprout.exe. Delete it to use %APPDATA%\mppm instead.')
    Compress-Archive -Path $dir -DestinationPath (Join-Path $OutDir "$name-portable.zip") -CompressionLevel Optimal -Force
    Get-ChildItem $OutDir | Format-Table Name, Length
} finally {
    # The staging folder goes even when a step fails.
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $work
}
