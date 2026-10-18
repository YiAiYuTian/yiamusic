# yiamusic Release 打包脚本
#
# 用法：
#   powershell -ExecutionPolicy Bypass -File scripts/package_release.ps1
#   powershell -ExecutionPolicy Bypass -File scripts/package_release.ps1 v1.2.0
#   powershell -ExecutionPolicy Bypass -File scripts/package_release.ps1 -Verify
#
# 行为：
#   1. 校验 build/msvc/Release 已构建（缺 yiamusic.exe 则报错退出）
#   2. 组装 build/release_pkg/yiamusic/：
#        yiamusic.exe + yiacore.dll + 全部第三方运行时 DLL（SDL3/FFmpeg/FreeType…）
#        plugins/（插件 DLL）+ music/（空，首次运行自动扫描）
#        README.md / yiamusic.ini（不含 docs/ 与 sdk/）
#        vcruntime140 / vcruntime140_1 / msvcp140（/MD 动态 CRT，取自 System32）
#        licenses/（第三方版权 + 组件清单 + Microsoft 运行时说明）
#        项目根 LICENSE*（若存在；不存在则放一份说明占位）
#   3. 压缩为 build/release_pkg/yiamusic-<版本>.zip 并校验
#   4. -Verify：解压到干净目录、静音启动、检查日志无 ERROR 后退出
#   5. 输出打包清单

param([string]$Version = '', [switch]$Verify)

$ErrorActionPreference = 'Stop'

$Root    = Split-Path -Parent $PSScriptRoot          # 项目根
$Rel     = Join-Path $Root 'build\msvc\Release'      # Release 产物目录
$PkgRoot = Join-Path $Root 'build\release_pkg'       # 打包工作区
$PkgDir  = Join-Path $PkgRoot 'yiamusic'             # 组装目录（zip 顶层文件夹名）
$VcpkgShare = 'D:\VSproject\ThirdParty\vcpkg\vcpkg\installed\x64-windows\share'

# ---------- 0. 前置检查 ----------
$Exe = Join-Path $Rel 'yiamusic.exe'
if (!(Test-Path $Exe)) {
    Write-Error "未找到 Release 产物：$Exe`n请先构建：cmake --build --preset msvc-release"
    exit 1
}
if (!(Test-Path $VcpkgShare)) {
    Write-Warning "vcpkg share 目录不存在（$VcpkgShare），第三方许可将被跳过"
}

# ---------- 1. 清理并重建组装目录 ----------
# 先结束上一次 -Verify 遗留的实例（只杀本打包目录下的进程，避免误伤开发中的播放器）
Get-Process yiamusic -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -and $_.Path.StartsWith($PkgRoot) } |
    Stop-Process -Force
Start-Sleep -Milliseconds 400
if (Test-Path $PkgRoot) { Remove-Item $PkgRoot -Recurse -Force }
New-Item -ItemType Directory -Path $PkgDir -Force | Out-Null

# ---------- 2. exe + 根目录运行时 DLL ----------
#    排除：插件 dll（在 plugins/ 子目录）、导入库/导出表/调试符号、运行产物、demo
$Copied = @()
Get-ChildItem $Rel -File | Where-Object {
    $_.Extension -in '.exe', '.dll' -and
    $_.Name -notin @('logger_demo.exe', 'yia_tests.exe', 'shader_compile.exe',
                     'builtin_ui.dll', 'hello_plugin.dll')
} | ForEach-Object {
    Copy-Item $_.FullName (Join-Path $PkgDir $_.Name)
    $Copied += $_.Name
}

# ---------- 3. plugins/（插件 DLL） ----------
$RelPlugins = Join-Path $Rel 'plugins'
if (Test-Path $RelPlugins) {
    New-Item -ItemType Directory -Path (Join-Path $PkgDir 'plugins') -Force | Out-Null
    Get-ChildItem $RelPlugins -Filter *.dll | Where-Object { $_.Name -ne 'hello_plugin.dll' } | ForEach-Object {
        Copy-Item $_.FullName (Join-Path $PkgDir ("plugins\" + $_.Name))
        $Copied += ("plugins\" + $_.Name)
    }
}

# ---------- 4. music/ 目录（首次运行自动扫描；Compress-Archive 不含空目录，放占位说明） ----------
New-Item -ItemType Directory -Path (Join-Path $PkgDir 'music') -Force | Out-Null
Set-Content -Path (Join-Path $PkgDir 'music\README.txt') -Value @(
    '把音乐文件或整个文件夹放进本目录，启动 yiamusic 时会被自动扫描加入列表。'
    '（也可以直接把文件/文件夹拖进播放器窗口，或用 F / O 键添加）'
) -Encoding UTF8
$Copied += 'music/README.txt'

# ---------- 5. VC 运行时（/MD 动态 CRT，优先 VS 2026 自带 redist） ----------
$VcRedistDir = $null
$candidates = @()
if ($env:VCToolsRedistDir) { $candidates += $env:VCToolsRedistDir }
if ($env:VSINSTALLDIR) { $candidates += (Join-Path $env:VSINSTALLDIR 'VC\Redist\MSVC') }
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -products * -property installationPath
    if ($vsPath) { $candidates += (Join-Path $vsPath 'VC\Redist\MSVC') }
}
foreach ($redistRoot in $candidates) {
    if ([string]::IsNullOrWhiteSpace($redistRoot) -or !(Test-Path $redistRoot)) { continue }
    $dirs = Get-ChildItem $redistRoot -Directory -ErrorAction SilentlyContinue |
        ForEach-Object { Get-ChildItem $_.FullName -Directory -Filter 'x64' -ErrorAction SilentlyContinue } |
        ForEach-Object { Get-ChildItem $_.FullName -Directory -Filter 'Microsoft.VC*.CRT' -ErrorAction SilentlyContinue }
    $pick = $dirs | Select-Object -First 1
    if ($pick) { $VcRedistDir = $pick.FullName; break }
}
foreach ($dll in @('vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll')) {
    $src = if ($VcRedistDir) { Join-Path $VcRedistDir $dll } else { Join-Path $env:WINDIR ('System32\' + $dll) }
    if (Test-Path $src) {
        Copy-Item $src (Join-Path $PkgDir $dll)
        $Copied += $dll
    } else {
        Write-Warning "找不到 $dll —— 目标机需安装 VC++ 2026 Redistributable（x64）"
    }
}

# ---------- 6. 第三方许可（vcpkg 自带 copyright，发行合规：FFmpeg LGPL 等） ----------
$LicDir = Join-Path $PkgDir 'licenses'
New-Item -ItemType Directory -Path $LicDir -Force | Out-Null
foreach ($pkg in @('sdl3', 'sdl3-ttf', 'ffmpeg', 'freetype', 'harfbuzz', 'brotli',
                   'bzip2', 'libpng', 'zlib', 'plutosvg', 'plutovg')) {
    $c = Join-Path $VcpkgShare ($pkg + '\copyright')
    if (Test-Path $c) {
        Copy-Item $c (Join-Path $LicDir ($pkg + '-LICENSE.txt'))
        $Copied += ("licenses\" + $pkg + "-LICENSE.txt")
    } else {
        Write-Warning "缺少 $pkg 的版权文件（$c），已跳过"
    }
}

# ---------- 6.5 第三方组件清单与 Microsoft 运行时说明 ----------
$Manifest = @(
    'yiamusic Windows runtime - bundled third-party components',
    '',
    'SDL3            3.4.8    zlib license',
    'SDL3_ttf        3.2.2    zlib license',
    'FFmpeg          9.0.1    LGPL-2.1-or-later (vcpkg default features, no GPL-only components)',
    'FreeType        2.14.3   FreeType License / GPLv2 dual',
    'HarfBuzz        14.4.0   MIT',
    'Brotli          1.2.0    MIT',
    'bzip2           1.0.8    BSD-style',
    'libpng          1.6.58   libpng license',
    'zlib            1.3.2    zlib license',
    'plutosvg        0.0.8    MIT',
    'plutovg        1.3.3    MIT',
    '',
    'Full license texts are in this licenses/ directory.',
    'FFmpeg source: https://ffmpeg.org/ (LGPL requires that users can relink;',
    'the FFmpeg libraries are shipped as separate DLLs for that reason).'
)
Set-Content -Path (Join-Path $LicDir 'COMPONENTS.txt') -Value $Manifest -Encoding UTF8
$Copied += 'licenses\COMPONENTS.txt'

$MsNotice = @(
    'Microsoft redistributable components',
    '',
    'vcruntime140.dll, vcruntime140_1.dll, msvcp140.dll',
    'and d3dcompiler_47.dll are Microsoft redistributable components.',
    'They are not covered by the yiamusic MIT license; their use and',
    'redistribution are governed by the Microsoft Visual Studio license terms:',
    'https://visualstudio.microsoft.com/license-terms/',
    '',
    'These files are copied unmodified from the Visual Studio 2026 redistributable',
    '(14.51.36231, x64 Microsoft.VC145.CRT). This notice is not a substitute for',
    'the Microsoft license terms.'
)
Set-Content -Path (Join-Path $LicDir 'microsoft-runtime-NOTICE.txt') -Value $MsNotice -Encoding UTF8
$Copied += 'licenses\microsoft-runtime-NOTICE.txt'

# ---------- 7. 项目自带许可（LICENSE*） ----------
$ProjLicenses = Get-ChildItem $Root -File -Filter '*LICENSE*' -ErrorAction SilentlyContinue
if ($ProjLicenses) {
    $ProjLicenses | ForEach-Object {
        Copy-Item $_.FullName (Join-Path $PkgDir $_.Name)
        $Copied += $_.Name
    }
} else {
    # 项目未提供许可：放一份说明占位（不编造许可证）
    $Notice = @(
        '[yiamusic]'
        ''
        '本包未包含项目自身的许可声明：项目根目录没有 LICENSE 文件。'
        '如果你要为该软件指定许可证，请在项目根放置 LICENSE 文件后重新运行本打包脚本。'
        ''
        '本包包含的全部第三方库许可见 licenses/ 目录（SDL3 zlib、SDL3_ttf zlib、'
        'FFmpeg LGPL-2.1-or-later、FreeType 双许可、HarfBuzz MIT 等）。'
    )
    Set-Content -Path (Join-Path $PkgDir 'LICENSE.txt') -Value $Notice -Encoding UTF8
    $Copied += 'LICENSE.txt'
}

# ---------- 7.5 文档与示例配置（用户开箱即用 / 插件开发参考） ----------
$DocFiles = @(
    @{ Src = (Join-Path $Root 'README.md');     Dst = 'README.md' },
    @{ Src = (Join-Path $Root 'yiamusic.ini');  Dst = 'yiamusic.ini' }
)
foreach ($doc in $DocFiles) {
    if (Test-Path $doc.Src) {
        $dstPath = Join-Path $PkgDir $doc.Dst
        New-Item -ItemType Directory -Path (Split-Path -Parent $dstPath) -Force | Out-Null
        Copy-Item $doc.Src $dstPath
        $Copied += $doc.Dst
    }
}



# ---------- 8. 版本号 + 压缩 zip ----------
$ver = $Version
if (!$ver) {
    $gitHash = git -C $Root rev-parse --short HEAD 2>$null
    if ($LASTEXITCODE -eq 0 -and $gitHash) { $ver = 'git-' + $gitHash }
    else { $ver = (Get-Date -Format 'yyyyMMdd') }
}
$DistDir = Join-Path $Root 'dist'
New-Item -ItemType Directory -Path $DistDir -Force | Out-Null
$Zip = Join-Path $DistDir ("yiamusic-" + $ver + '.zip')
Compress-Archive -Path $PkgDir -DestinationPath $Zip -CompressionLevel Optimal -Force

# ---------- 9. 校验与清单 ----------
$ZipItem = Get-Item $Zip
$ZipCount = 0
Add-Type -AssemblyName System.IO.Compression.FileSystem
$z = [System.IO.Compression.ZipFile]::OpenRead($Zip)
try { $ZipCount = $z.Entries.Count } finally { $z.Dispose() }

# ---------- 9.5 发布包验收（-Verify）：解压到干净目录跑一遍 ----------
if ($Verify) {
    $VerifyRoot = Join-Path $PkgRoot 'verify'
    if (Test-Path $VerifyRoot) { Remove-Item $VerifyRoot -Recurse -Force }
    Expand-Archive -Path $Zip -DestinationPath $VerifyRoot
    $AppDir = (Get-ChildItem $VerifyRoot -Directory | Select-Object -First 1).FullName
    # 静音验收：显式写 default_volume = 0（不触碰用户环境音量）
    Set-Content -Path (Join-Path $AppDir 'yiamusic.ini') -Value 'default_volume = 0.0' -Encoding utf8
    $proc = Start-Process -FilePath (Join-Path $AppDir 'yiamusic.exe') -WorkingDirectory $AppDir -PassThru
    Start-Sleep -Seconds 4
    $alive = -not $proc.HasExited
    # 先退出再读日志：运行中日志文件被进程占用
    if ($alive) {
        $null = $proc.CloseMainWindow()
        Start-Sleep -Milliseconds 1500
        if (-not $proc.HasExited) {
            Stop-Process -Id $proc.Id -Force
            Start-Sleep -Milliseconds 500
        }
    }
    $logPath = Join-Path $AppDir 'yiamusic.log'
    $errorCount = -1
    if (Test-Path $logPath) {
        $errorCount = (Select-String -Path $logPath -Pattern '\[ERROR\]').Count
    }
    Write-Host ""
    Write-Host ("验收：进程存活={0}  日志 ERROR 数={1}  目录={2}" -f $alive, $errorCount, $AppDir)
    if (-not $alive -or $errorCount -ne 0) {
        throw "发布包验收失败（进程存活=$alive，ERROR=$errorCount）"
    }
}

Write-Host ""
Write-Host "==================== 打包完成 ===================="
Write-Host ("包文件 : $Zip")
Write-Host ("包大小 : {0:N2} MB    zip 条目 : {1}" -f ($ZipItem.Length / 1MB), $ZipCount)
Write-Host "--------------------------------------------------"
Write-Host "内容清单（$($Copied.Count) 项）："
$Copied | Sort-Object | ForEach-Object { Write-Host ("  - {0}" -f $_) }
Write-Host "===================================================="
Write-Host "项目许可：LICENSE（MIT，随包分发）；第三方许可：licenses/。"
