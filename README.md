# KuroBoy

Fast, lightweight **Game Boy (DMG)** and **Game Boy Color (CGB)** emulator written in pure **C11** with **SDL2** video/audio and a native **Win32** ROM launcher on Windows.

> **GitHub About Description:**
> `Fast, lightweight Game Boy & Game Boy Color emulator in pure C11 + SDL2 with O(1) page-table MMU and auto-resume saves.`

## Features
- **O(1) Page-Table MMU**: 256-byte pointer lookup tables (`read_page[256]` / `write_page[256]`) for zero-branch hot-path memory reads and writes.
- **Accurate Sharp SM83 + CGB**: Full 256 base + 256 CB opcodes, HALT bug, CGB Double-Speed (`KEY1`), VRAM/WRAM banking (`VBK`/`SVBK`), HBlank HDMA, and falling-edge timer.
- **4-Channel APU (48 kHz Stereo)**: 2x Pulse (+ Sweep), Wave, and LFSR Noise with DC-blocking filter and lock-free SPSC audio ring buffer.
- **Native Windows Launcher**: Minimalist Win32 dialog (`Segoe UI`, `SysListView32`, `Open...` file picker, Drag & Drop, Force DMG toggle) with zero custom bitmap fonts.
- **Auto-Save & Resume (`saves/`)**: Pressing `Esc`, closing the window, or switching ROMs saves exact execution state to `saves/<rom>.auto` and battery SRAM to `saves/<rom>.sav`, resuming from the exact spot on next launch (`R` resets).
- **Zero-Allocation Rewind & Controls**: Up to ~30s instant rewind (`Backspace`), 5 manual state slots (`F5`/`F6`/`F8`), 6 DMG palettes (`F1`), video modes (`F4`: `Clean` default, `LCD Grid`, `Scanlines`, `Frame Blend`), live key remapper (`F2`), `gbc_emu.ini` config, and gamepad support.

## Building

### Windows (MinGW / LLVM-MinGW)
```bat
build_win.bat
```
Automatically downloads official SDL2 MinGW dev libraries if missing, embeds the Windows Common Controls v6 + High-DPI manifest, and builds `dist\gbc_emu.exe`.

### Linux (Ubuntu / Debian)
```bash
sudo apt install build-essential libsdl2-dev
make
./gbc_emu path/to/rom.gbc
```

### macOS (Homebrew)
```bash
brew install sdl2 cmake
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/gbc_emu path/to/rom.gbc
```

## Controls
| Key / Gamepad | Action |
|---|---|
| Arrows / D-Pad / Left Stick | D-Pad |
| `X` / Gamepad A | A |
| `Z` / Gamepad B / X | B |
| `Enter` / Start | Start |
| `Right Shift` / Back | Select |
| `Tab` (hold) | Turbo 4x speed |
| `Backspace` (hold) | Rewind (~30s) |
| `F1` | Cycle DMG palettes |
| `F2` | Live key remapper |
| `F4` | Video effect (`Clean` / `LCD Grid` / `Scanlines` / `Frame Blend`) |
| `F5` / `F6` / `F8` | Save / Next slot (0–4) / Load state (`saves/`) |
| `F9` | Return to ROM launcher |
| `F12` | Save BMP screenshot |
| `P` / `.` | Pause / Frame step |
| `M` / `R` / `Esc` | Mute / Reset / Save & Quit |
