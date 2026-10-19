@echo off
rem Windows ???? + ????????
rem ????powershell -NoProfile -ExecutionPolicy Bypass -File scripts\package_windows.ps1 -Verify
setlocal
cd /d "%~dp0.."

where powershell >nul 2>nul
if errorlevel 1 (
    echo [yiamusic] ??? powershell?
    pause
    exit /b 1
)

powershell -NoProfile -ExecutionPolicy Bypass -File "scripts\package_windows.ps1" -Verify
if errorlevel 1 goto fail

echo.
echo ?????? dist\ ???
pause
exit /b 0

:fail
echo.
echo ????????????????
pause
exit /b 1
