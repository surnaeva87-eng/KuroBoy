@echo off
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build_win.ps1"
if %ERRORLEVEL% NEQ 0 (
  pause
  exit /b %ERRORLEVEL%
)
echo.
echo Launching GBC Emulator ROM Picker...
start "" "%~dp0dist\gbc_emu.exe"
