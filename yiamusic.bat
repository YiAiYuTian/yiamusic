@echo off
rem yiamusic 启动脚本：双击即可从本目录启动（等价于直接双击 yiamusic.exe）
setlocal
cd /d "%~dp0"

if not exist "yiamusic.exe" (
    echo [yiamusic] 未找到 yiamusic.exe，请确认本脚本与程序在同一目录。
    pause
    exit /b 1
)

start "" "yiamusic.exe"
endlocal
