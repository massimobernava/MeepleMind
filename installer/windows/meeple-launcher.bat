@echo off
setlocal

set WORKSPACE=%USERPROFILE%\Documents\MeepleMind
set BINARY=%~dp0meeple.exe
set PORT=8080

if not exist "%WORKSPACE%" mkdir "%WORKSPACE%"
if not exist "%WORKSPACE%\scripts" mkdir "%WORKSPACE%\scripts"
if not exist "%WORKSPACE%\scripts\lib" mkdir "%WORKSPACE%\scripts\lib"
if not exist "%WORKSPACE%\sessions" mkdir "%WORKSPACE%\sessions"
if not exist "%WORKSPACE%\knowledge" mkdir "%WORKSPACE%\knowledge"

rem Copy default scripts on first run
if not exist "%WORKSPACE%\scripts\azul_logic.lua" (
    xcopy /E /I /Q "%~dp0scripts\*" "%WORKSPACE%\scripts\" >nul 2>&1
)
if exist "%~dp0knowledge\" (
    xcopy /E /I /Q "%~dp0knowledge\*" "%WORKSPACE%\knowledge\" >nul 2>&1
)

cd /d "%WORKSPACE%"

rem Start meeple server in background (hidden window)
start "" /B "%BINARY%" --path "%WORKSPACE%\scripts\" --sessions "%WORKSPACE%\sessions\" %*

rem Wait briefly then open browser
timeout /t 2 /nobreak >nul
start "" "http://localhost:%PORT%/"
