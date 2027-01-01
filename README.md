# R2BOY

<div align="center">
  <img src="https://github.com/jpaulobf/R2BOY/blob/main/assets/r2boy2.png" height="450"/>
</div>

A Game Boy and Game Boy Color emulator written from scratch in C++, developed
alongside R2NES.

R2BOY is a work in progress. Game compatibility and graphics accuracy are still
improving.

## Features

- Open Game Boy and Game Boy Color games from `.gb`, `.gbc`, or `.zip` files.
- Play with a keyboard or gamepad, with turbo buttons and fast-forward.
- Automatic battery saves and three save state slots.
- Windowed and fullscreen display, color palettes, scanlines and selectable scaling filters.
- Experimental GPU shaders on Windows: Gauss Scanlines, HQ2, CRT, CRT 3D and ScaleFX.
- Optional CPU overclock with an adjustable 1.00x–2.00x multiplier, and unlimited sprites.
- Complete audio: two pulse channels (with sweep), wave and noise channels,
  stereo mixing, played through the default output device. Master and per-channel
  volume controls are available in the **Audio** menu.

## Getting started

Download a Windows x64 or Linux x64 package from [Releases](https://github.com/jpaulobf/R2BOY/releases)
and extract it before running. Keep the Windows runtime DLLs beside `R2BOY.exe`.
On Linux, launch the extracted executable with `./R2BOY`.

Launch R2BOY, choose **File > Open ROM...** (or press **Ctrl+O**) and select a
game. If a ZIP contains multiple games, choose one from the list.

The **Options > Display** menu provides window scales, fullscreen modes and visual options.
**Options > Display > Render** switches between Software, DirectX (Direct3D 11), OpenGL
and Vulkan without restarting the game. SDL drivers missing from the build are
disabled. A failed switch keeps the previous renderer. The selection is saved
in `resources/config.ini`. If the saved driver fails at startup, R2BOY tries
Software. The `SDL_RENDER_DRIVER` environment variable overrides the saved choice
at startup.

**Options > Display > Render with GPU** is off by default and requires Windows with
Direct3D 12. An emulator profile can enable it at startup. The PPU still fetches tiles and sprites at dot timing. A compute
shader resolves background/window and sprite priority, expands DMG and CGB
colors, and applies the palette preset and scanlines directly to the SDL GPU
texture. **Options > Display > Render** is disabled while GPU composition is active.
Turning it off restores the previous renderer and re-enables the menu.
The separate **Shaders** effects use
CPU composition while enabled. Save states remain compatible with CPU mode.

On a Windows machine with Direct3D 12, run `bin\window_input_tests.exe --gpu`
to exercise the switch and compare GPU pixels with the CPU reference.

The main thread handles input, menus and rendering. After the current image
and tile data have been copied, a worker emulates the next frame while SDL
presents the current one. Both threads synchronize before audio, save states
and the next input update.

**Options > Display > Integer Scaling** is off by default. Enable it to center the largest whole
multiple of 160 × 144 that fits in the window or fullscreen. Smaller windows
use fractional scaling to keep the full image visible. Turn the option off
for a proportional fit at any size. **Fullscreen Stretched** always fills the screen.
**Options > Display > Pixel Art** is the default SDL filter. Selecting **Bilinear Filter**
switches off Pixel Art and vice versa. Uncheck the active filter to use nearest
neighbor scaling. Shaders use their own filtering.
The **Options > Display > Shaders** effects currently require the Windows Direct3D 11 backend;
the normal display remains available on Linux and if a shader cannot be loaded.
Press **Esc** to leave fullscreen.

## Controls

| Game Boy | Keyboard |
| --- | --- |
| D-pad | W / A / S / D |
| A | K |
| B | J |
| Turbo A | I |
| Turbo B | U |
| Start | Enter |
| Select | Backspace |

Gamepads can use the D-pad or left stick to move. With Xbox button labels,
A / B map to Game Boy B / A, and X / Y provide Turbo B / Turbo A.
Use **Options > Input > Invert BA/YB Buttons** to switch the action-button layout.

| Shortcut | Action |
| --- | --- |
| Ctrl+O | Open a ROM |
| Ctrl+Shift+E | Save the emulator profile, including in fullscreen |
| Ctrl+Shift+G | Save the current game profile, including in fullscreen |
| Ctrl+1 to Ctrl+5 | Set window size to 1X through 5X |
| F5 | Save state |
| F6 | Load state |
| F12 | Reset the game |
| Pause/Break | Pause or resume |
| Tab (hold) | Fast-forward, when enabled in Hacks |
| Caps Lock (hold) | Rewind, when enabled in Hacks |
| Esc | Leave fullscreen |

## Profiles

### Emulator profile

Open **Profiles > Emulator Profile** and choose **Save Profile** to replace
the global snapshot with the current display, renderer, GPU, audio, keyboard,
button layout and Hacks settings. **Restore Profile** applies the snapshot
to the current session. It preserves the keyboard and renderer preferences in
`resources/config.ini` and leaves game progress and save slots alone.

Enable **Auto-Restore Emulator Profile** to apply the snapshot on startup.
It starts off. **Delete Profile** removes the global snapshot and turns off
both emulator profile auto-restore and global save-state auto-load. It keeps
the current settings and per-game choices. **Restore Factory Defaults**
resets the current settings and keeps the saved profile.

The SDL preferences directory contains `profiles/emulator.ini` and
`profiles/preferences.ini`. On Windows, look under
`%APPDATA%\R2BOY\R2BOY\profiles`. Invalid profiles are ignored and reported
in the console. Saving again replaces a damaged snapshot.

### Game profile

With a ROM loaded, choose **Profiles > Game Profile > Save Game Profile** to
save the same settings for that game. **Restore Game Profile** applies them
immediately. **Delete Game Profile** removes only that snapshot and keeps the
current settings.

**Auto-Restore Game Profile** is independent of the emulator startup option.
It starts off and can be toggled even without a loaded game. When enabled,
opening a ROM applies its profile if available. A missing or invalid profile
leaves the current settings unchanged.

Profiles use `profiles/games/<ROM SHA-256>.ini`. Renaming a ROM or opening
the same contents inside a ZIP selects the same profile. Different ROMs with
the same filename have separate profiles.

## Auto-load Last Save-State

Open **File** and look below **Save State Slot**. Both options start off and
are independent of profile auto-restore.

- **Auto-load Last Save-State (Global)** applies to every ROM.
- **Auto-load Last Save-State (Current Game)** remembers the loaded ROM's choice.
  It is unavailable without a ROM or while Global is on. Turning Global off
  restores each game's choice.

Changes are saved immediately and take effect the next time a ROM opens.
Per-game choices are stored in `profiles/autoload/<ROM SHA-256>.ini` and
survive profile deletion.

After applying any automatic game profile, R2BOY loads the most recently
modified of the three slots and selects it for F5 and F6. Ties use the lowest
slot number. If no state exists or the newest state is unreadable, invalid or
incompatible, the game starts normally. Reset does not trigger auto-load.
Closing the emulator does not create a save state.

## Saves

Battery saves are stored automatically in the `saves/` folder beside the
executable. Save states use the same folder; choose one of three slots in
**File > Save State Slot**, then press **F5** to save or **F6** to load.

Starting with 0.3.0, save filenames use the SHA-256 of the ROM contents, so
different ROMs with the same name keep separate saves. Older filenames are not
imported automatically. Battery save data remains compatible; to reuse an older
`.sav`, back it up and rename a copy to the new filename for the same ROM in
`saves/`, with R2BOY closed.

For MBC3 and HuC3 games with a real-time clock, time keeps passing while R2BOY is
closed. The clock is stored in the same `.sav` file as your game progress.

Version 0.3.0 loads only save state format 17. States from earlier versions must
be recreated; renaming them does not make them compatible.

Enable **Options > Hacks > Enable Rewind** to keep up to ten seconds of emulated history
in memory. Hold **Caps Lock** to go back; release it to resume from that point.
**Rewind Level** selects Light (one snapshot every 10 frames), Normal (every 5
frames, the default), or Precise (every frame). Audio is muted while rewinding.
Changing the level, disabling rewind, resetting, loading a state, or changing
ROMs clears the history. Rewind is disabled by default.

## Known limitations

Some games may show graphical glitches or fail to run correctly. HuC3 infrared
communication and the cartridge speaker are not supported.
Optional hacks can affect compatibility and can be toggled in the **Options > Hacks** menu.
Enable **Options > Hacks > Enable CPU Overclock**, then adjust **CPU Multiplier** from
1.00x to 2.00x (2.00x by default).

See the [offline ROM tester](docs/RomTester.md) to check a game collection and review screenshots in your browser.

## Building

You need **CMake 3.16+**, a **C++17 compiler** and **Git**. The first setup
downloads the required libraries and needs internet access.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
```

The executable is generated in `bin/` or `bin/Debug/`, depending on your build
setup. For MinGW with Ninja on Windows, add `-G Ninja` to the first command.

### Linux

Linux builds have been tested. The release workflow builds on Ubuntu 22.04.
On Ubuntu 22.04, install the build dependencies used by the workflow:

```sh
sudo apt-get update
sudo apt-get install -y build-essential cmake git pkg-config \
  libpulse-dev libasound2-dev libpipewire-0.3-dev \
  libx11-dev libxext-dev libxcursor-dev libxi-dev libxrandr-dev libxss-dev libxfixes-dev libxtst-dev \
  libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev \
  libegl1-mesa-dev libgl1-mesa-dev libgles-dev libdrm-dev libgbm-dev \
  libdbus-1-dev libudev-dev
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build-linux --target R2BOY --parallel 2
./bin/R2BOY
```

Omit `-DBUILD_TESTING=OFF` and `--target R2BOY` to also build the tests, then run
`ctest --test-dir build-linux --output-on-failure`.

See [CHANGELOG.md](CHANGELOG.md) for version history and compatibility fixes.

## License

Released under the GNU General Public License v3.0. See [LICENSE](LICENSE).
