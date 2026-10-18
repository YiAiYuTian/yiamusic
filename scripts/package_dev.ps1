# Windows 插件开发包：cmake --install dev 组件 → zip
param(
    [string]$Version = '',
    [string]$Config = 'Release'
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Root 'build\msvc'
$Stage = Join-Path $Root 'build\release_pkg\dev-stage'
$OutDir = Join-Path $Root 'build\dev_pkg'

if (-not $Version) {
    $m = Select-String -Path (Join-Path $Root 'CMakeLists.txt') -Pattern '^\s*VERSION\s+([0-9.]+)' | Select-Object -First 1
    $Version = if ($m) { $m.Matches[0].Groups[1].Value } else { '0.0.0' }
}
if (-not (Test-Path (Join-Path $Build 'CMakeCache.txt'))) {
    throw "未配置 build/msvc，请先运行 cmake --preset msvc"
}

if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
New-Item -ItemType Directory -Path $Stage -Force | Out-Null

& cmake --install $Build --config $Config --prefix $Stage --component dev
if ($LASTEXITCODE -ne 0) { throw "cmake --install dev 失败" }

$Zip = Join-Path $OutDir "yiamusic-$Version-dev-win64.zip"
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
if (Test-Path $Zip) { Remove-Item -Force $Zip }
Compress-Archive -Path (Join-Path $Stage 'plugin-dev') -DestinationPath $Zip
Write-Host "插件开发包: $Zip"
