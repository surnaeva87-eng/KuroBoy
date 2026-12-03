# Automated Windows .exe builder for GBC Emulator C11 + SDL2
# Usage in PowerShell:  powershell -ExecutionPolicy Bypass -File build_win.ps1

$ErrorActionPreference = "Stop"
$SDL2_VERSION = "2.30.10"
$SDL2_DIR = "deps\SDL2-$SDL2_VERSION"
$DIST_DIR = "dist"

Write-Host "=== GBC Emulator C11 -> Windows .exe Builder ===" -ForegroundColor Cyan

if (-not (Get-Command gcc -ErrorAction SilentlyContinue)) {
    Write-Host "[!] MinGW gcc not found in PATH." -ForegroundColor Yellow
    Write-Host "    Install via winget:  winget install MartinStorsjo.LLVM-MinGW.UCRT" -ForegroundColor Gray
    Write-Host "    Or MSYS2:            pacman -S mingw-w64-x86_64-gcc mingw-w64-x86_64-SDL2" -ForegroundColor Gray
    exit 1
}

if (-not (Test-Path "$SDL2_DIR\x86_64-w64-mingw32\include\SDL2\SDL.h")) {
    New-Item -ItemType Directory -Force -Path "deps" | Out-Null
    $zipPath = "deps\SDL2-devel-$SDL2_VERSION-mingw.zip"
    $url = "https://github.com/libsdl-org/SDL/releases/download/release-$SDL2_VERSION/SDL2-devel-$SDL2_VERSION-mingw.zip"
    Write-Host "[1/3] Downloading official SDL2 $SDL2_VERSION MinGW package..." -ForegroundColor Green
    Invoke-WebRequest -Uri $url -OutFile $zipPath
    Expand-Archive -Path $zipPath -DestinationPath "deps" -Force
}

New-Item -ItemType Directory -Force -Path $DIST_DIR | Out-Null

$sdlInc = "$SDL2_DIR\x86_64-w64-mingw32\include"
$sdlLib = "$SDL2_DIR\x86_64-w64-mingw32\lib"
$sdlBin = "$SDL2_DIR\x86_64-w64-mingw32\bin\SDL2.dll"

$sources = @(
    "src\main.c", "src\demo_rom.c", "src\config.c",
    "src\cpu.c", "src\mmu.c", "src\mbc.c",
    "src\ppu.c", "src\apu.c", "src\timer.c",
    "src\joypad.c", "src\sdl_frontend.c"
)

$extraObjs = @()
$windresCmd = Get-Command windres -ErrorAction SilentlyContinue
if (-not $windresCmd) { $windresCmd = Get-Command llvm-windres -ErrorAction SilentlyContinue }
if ($windresCmd -and (Test-Path "src\app.rc")) {
    $resObj = "$DIST_DIR\app_res.o"
    & $windresCmd.Source "src\app.rc" -O coff -o $resObj
    if ($LASTEXITCODE -eq 0 -and (Test-Path $resObj)) {
        $extraObjs += $resObj
    }
}

Write-Host "[2/3] Compiling C11 sources into dist\gbc_emu.exe..." -ForegroundColor Green
& gcc -std=c11 -O3 -Wall -Wextra -Iinclude "-I$sdlInc" @sources @extraObjs -o "$DIST_DIR\gbc_emu.exe" "-L$sdlLib" -lmingw32 -lSDL2main -lSDL2 -luser32 -lgdi32 -lshell32 -lcomdlg32 -lcomctl32 -lm

if ($LASTEXITCODE -ne 0) {
    Write-Host "[!] Compilation failed." -ForegroundColor Red
    exit $LASTEXITCODE
}
if (Test-Path "$DIST_DIR\app_res.o") { Remove-Item "$DIST_DIR\app_res.o" -Force }

Copy-Item $sdlBin -Destination "$DIST_DIR\SDL2.dll" -Force
Copy-Item "gbc_emu.ini" -Destination "$DIST_DIR\gbc_emu.ini" -Force

Write-Host "[3/3] Done! Ready to run:" -ForegroundColor Cyan
Write-Host "      .\dist\gbc_emu.exe" -ForegroundColor White
