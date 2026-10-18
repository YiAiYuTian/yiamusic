# Build the yiamusic Windows installer with Inno Setup 6.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File scripts/build_installer.ps1
#   powershell -ExecutionPolicy Bypass -File scripts/build_installer.ps1 -Version 1.1.1
#   powershell -ExecutionPolicy Bypass -File scripts/build_installer.ps1 -SkipPackage
#
# Behaviour:
#   1. Locate ISCC.exe (PATH / registry / common install dirs).
#   2. If Inno Setup is not installed, skip with a clear message (unless -RequireInno).
#   3. Build the runtime package via package_release.ps1 (unless -SkipPackage).
#   4. Compile scripts/yiamusic.iss into dist/yiamusic-<version>-setup.exe.

param(
    [string]$Version = '',
    [switch]$SkipPackage,
    [switch]$Verify,
    [switch]$RequireInno
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$PkgDir = Join-Path $Root 'build\release_pkg\yiamusic'
$DistDir = Join-Path $Root 'dist'
$Iss = Join-Path $PSScriptRoot 'yiamusic.iss'

function Find-InnoCompiler {
    $candidates = @()
    $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($cmd) { $candidates += $cmd.Source }

    $roots = @(
        'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall',
        'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall',
        'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
    )
    foreach ($rootKey in $roots) {
        if (!(Test-Path $rootKey)) { continue }
        Get-ChildItem $rootKey -ErrorAction SilentlyContinue | ForEach-Object {
            $p = Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue
            if ($p -and $p.DisplayName -like '*Inno Setup*' -and $p.InstallLocation) {
                $candidates += (Join-Path $p.InstallLocation 'ISCC.exe')
            }
        }
    }

    $candidates += @(
        (Join-Path ${env:ProgramFiles} 'Inno Setup 6\ISCC.exe'),
        (Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\ISCC.exe'),
        'C:\Program Files\Inno Setup 6\ISCC.exe',
        'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
        'D:\Inno Setup 6\ISCC.exe',
        'D:\Program Files\Inno Setup 6\ISCC.exe'
    )

    foreach ($candidate in ($candidates | Where-Object { $_ } | Select-Object -Unique)) {
        if (Test-Path $candidate) { return (Resolve-Path $candidate).Path }
    }
    return $null
}

if (!$Version) {
    $cmakeText = Get-Content (Join-Path $Root 'CMakeLists.txt') -Raw
    $m = [regex]::Match($cmakeText, 'project\(\s*yiamusic\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)', 'IgnoreCase')
    if ($m.Success) { $Version = $m.Groups[1].Value } else { $Version = '1.1.1' }
}
$Version = $Version.TrimStart('v', 'V')

$numericParts = @(($Version -replace '[^0-9.]', '') -split '\.' | Where-Object { $_ -ne '' })
while ($numericParts.Count -lt 4) { $numericParts += '0' }
if ($numericParts.Count -gt 4) { $numericParts = $numericParts[0..3] }
$VersionNumeric = $numericParts -join '.'

$Iscc = Find-InnoCompiler
if (!$Iscc) {
    Write-Warning '未检测到 Inno Setup 6（ISCC.exe），已跳过安装包。'
    Write-Host '安装 Inno Setup 6 后重新运行本脚本即可：'
    Write-Host '  winget install --id JRSoftware.InnoSetup -e'
    Write-Host '  或从 https://jrsoftware.org/isdl.php 下载安装。'
    if ($RequireInno) { exit 2 }
    exit 0
}
Write-Host "使用 Inno Setup: $Iscc"

if (!(Test-Path $Iss)) { throw "缺少 Inno 脚本：$Iss" }

if (!$SkipPackage) {
    Write-Host "构建 runtime 包（版本 $Version）..."
    $pkgArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                 (Join-Path $PSScriptRoot 'package_release.ps1'), '-Version', $Version)
    if ($Verify) { $pkgArgs += '-Verify' }
    & powershell.exe @pkgArgs
    if ($LASTEXITCODE -ne 0) { throw "package_release.ps1 失败（exit $LASTEXITCODE）" }
}

$Exe = Join-Path $PkgDir 'yiamusic.exe'
if (!(Test-Path $Exe)) { throw "未找到 runtime 包：$Exe`n请先运行 package_release.ps1，或去掉 -SkipPackage" }

New-Item -ItemType Directory -Path $DistDir -Force | Out-Null
$Setup = Join-Path $DistDir ("yiamusic-" + $Version + '-setup.exe')

Write-Host "编译安装包..."
$isccArgs = @(
    "/DSourceDir=$PkgDir",
    "/DMyVersion=$Version",
    "/DMyVersionNumeric=$VersionNumeric",
    "/DOutputDir=$DistDir",
    $Iss
)
& $Iscc @isccArgs
if ($LASTEXITCODE -ne 0) { throw "Inno Setup 编译失败（exit $LASTEXITCODE）" }
if (!(Test-Path $Setup)) { throw "安装包未生成：$Setup" }

$item = Get-Item $Setup
Write-Host ("安装包: {0} ({1:N2} MB)" -f $item.FullName, ($item.Length / 1MB))
