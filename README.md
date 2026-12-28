# CHIP-8 Emulator

A standalone CHIP-8 interpreter for Linux and Windows, written in C++20 with Qt 6 Widgets and SDL2 audio/controller input.

## Screenshots

Actual Qt application window captures from the Linux/Xvfb candidate smoke test, using the bundled `test.ch8` ROM (not mockups).

![ROM library with searchable files](screenshots/library.png)

![Paused emulator with the docked CPU debugger, disassembly and memory view](screenshots/debugger.png)

## Features

- CHIP-8, modern SUPER-CHIP and XO-CHIP instruction sets, with separate compatibility profiles.
- 64×32 and 128×64 displays, four palettes, XO-CHIP color planes and programmable audio.
- Resizable window, integer pixel scaling, fullscreen, keyboard and SDL game controller input.
- Native file picker, searchable ROM library, recent files, drag and drop, pause, reset, adjustable CPU speed and sound.
- Dockable debugger with registers, timers, stack, disassembly, hex memory view, breakpoints, stepping and bounded rewind.
- Save states with ROM identity, integrity checks and safe replacement of the previous file.

## Build and run

### NixOS

The flake builds a wrapped Qt application with Wayland support:

```bash
nix run .
```

For development:

```bash
nix develop -c cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
nix develop -c cmake --build build -j
nix develop -c ./build/chip8
```

If flakes are not enabled, use `nix --extra-experimental-features "nix-command flakes" develop`.

The application can also open a ROM directly:

```bash
./build/chip8 --profile original roms/pong.ch8
./build/chip8 --profile superchip --scale 12 roms/example.ch8
./build/chip8 --profile xochip --speed 1000 roms/example.xo8
```

### Linux and Windows

Install a C++20 compiler, CMake, Qt 6 Widgets (6.4 or newer) and SDL2 development libraries. On Windows, MSYS2 UCRT64 is supported by the CI build configuration:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-SDL2 mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-ninja
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/chip8.exe
```

Run without a ROM argument to browse files. On Linux use `./build/chip8`. The previous SDL-only frontend can still be built by configuring with `-DCHIP8_BUILD_LEGACY_SDL=ON` (executable `chip8-sdl`).

## Controls

| Action | Control |
|---|---|
| Open ROM | Ctrl+O, Open, or drag and drop |
| Pause / resume | Space |
| Reset ROM | Backspace |
| CPU speed | Page Up / Page Down |
| Palettes | F1–F4 |
| Save / load state | F5 / F8 |
| Compatibility profile (reloads ROM) | F6 |
| Rewind | F7 |
| Debugger | F9 |
| Help | F10 |
| Fullscreen | F11 |
| Breakpoint (debugger open) | F12 |
| Step (paused) | N |
| Advance one 60 Hz timer tick (paused) | T |
| Mute | M |
| Close panel / exit | Esc |

```text
CHIP-8 keypad:       Keyboard:
1 2 3 C              1 2 3 4
4 5 6 D              Q W E R
7 8 9 E              A S D F
A 0 B F              Z X C V
```

Controller mapping: D-pad up/down/left/right = 2/8/4/6, A/B/X/Y = 5/0/A/B, shoulders = 1/3, Start = pause. Keep the keyboard available for ROMs that use other keys.

Pong uses `1` and `Q` for the left paddle, `4` and `R` for the right paddle. Other ROMs may use different keys.

## Compatibility

| Profile | Shift source | Fx55/Fx65 increment I | Logic resets VF | Jump offset | Drawing |
|---|---|---|---|---|---|
| modern | Vx | No | No | Vx | Clipped |
| original (VIP) | Vy | Yes | Yes | V0 | Clipped, display wait |
| superchip | Vx | No | No | Vx | Clipped |
| xochip | Vy | Yes | No | V0 | Wraps |

The SUPER-CHIP profile targets modern compatibility, not cycle-accurate historical HP48 low-resolution half-pixel behavior. XO-CHIP provides 64 KiB of memory, 16-bit index loads, two drawing planes, register ranges and audio patterns. No host-machine code is executed; unsupported instructions halt with a diagnostic.

## State files

F5 writes a state beside the loaded ROM, for example `pong.ch8.state`. F8 restores it. The format includes the original ROM's identity, memory, registers, timers, display, profile, quirks and RNG state. Version 2 files can be read when their recorded ROM identity matches; old states from self-modifying ROMs may not match.

ROM and state readers reject non-regular files, enforce size limits before allocating, and validate state contents before replacing the running machine. The checksum detects corruption; it is not an authenticity signature. Save files are written through an exclusive temporary file and replaced only after a complete write. Concurrent changes to a shared directory or failure during power loss are not covered by these guarantees.

Rewind keeps up to 180 snapshots in memory while the application is running, captured at approximately 15 Hz or before manual CPU steps. It does not create files.

## Tests

```bash
nix develop -c cmake --build build -j
nix develop -c ctest --test-dir build --output-on-failure
```

The core can be built without Qt or SDL2 using `-DCHIP8_BUILD_APP=OFF`; for GCC/Clang, `-DCHIP8_SANITIZE=ON` enables address and undefined behavior sanitizers.

The optional reference tests use [Timendus' test suite](https://github.com/Timendus/chip8-test-suite), pinned to revision `ab58fc1ff757972f7822249830ef59eab135cc85`. Test ROMs are not included in this repository. Clone the suite separately and configure with `-DCHIP8_TEST_ROM_DIR=/path/to/chip8-test-suite/bin`. The tests compare the logo, IBM logo, Corax+ and flags framebuffers to the upstream reference images.

## ROMs

ROMs are separate binary programs. `roms/test.ch8` is a small local smoke test which draws a zero. Supply your own ROMs; downloaded games are not included.
