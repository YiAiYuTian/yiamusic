@echo off
rem Windows 一键构建 + 打包（双击运行）
rem 等价于：
rem   cmake --preset msvc
rem   cmake --build --preset msvc-release
rem   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\package_release.ps1 -Verify
setlocal
cd /d "%~dp0.."

where cmake >nul 2>nul
if errorlevel 1 (
    echo [yiamusic] 未找到 cmake，请先把 CMake 加入 PATH。
    pause
    exit /b 1
)

echo ==^> cmake --preset msvc
cmake --preset msvc
if errorlevel 1 goto fail

echo ==^> cmake --build --preset msvc-release
cmake --build --preset msvc-release
if errorlevel 1 goto fail

echo ==^> 打包 + 静音验收
powershell -NoProfile -ExecutionPolicy Bypass -File "scripts\package_release.ps1" -Verify
if errorlevel 1 goto fail

echo.
echo 完成：产物在 dist\ 目录。
pause
exit /b 0

:fail
echo.
echo 构建或打包失败，请查看上方输出。
pause
exit /b 1
