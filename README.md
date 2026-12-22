# cs2-wraith

External read-only ESP overlay for Counter-Strike 2. One process, one thread that
only reads memory, one layered overlay window that draws. No DLL injection, no
code caves, no thread creation in the game, no writes to game memory.

> Read [Detection](#detection) before taking it on an account you care about.
> No cheat is "undetected" forever; this one is built to leave the smallest
> possible footprint and to fail safe when the game updates.

[![Download cs2-wraith.exe](https://img.shields.io/badge/Download-latest-4aa8ff?style=for-the-badge&logo=github)](https://github.com/ezurinho/cs2-wraith/releases/latest)

![cs2-wraith overlay preview](docs/preview.png)

Preview rendered by `cs2-wraith-preview` from a mock scene; no game process involved.

## Features

- Enemy (and optional team) boxes: corner brackets or a full rounded box, dark outline for bright maps, light inner fill
- Skeleton from the real 24-bone array with joint dots and a head ring
- Health bar with color fade, damage trail and number; optional armor bar
- Name, weapon + clip, distance, money and ping on dark glass pills that fit the text
- Optional spotted color (yellow when the game's own spotted flag is set), blended smoothly
- Status chips as pills: FLASH / SCOPED / DEFUSING (config: `status_flags`)
- Firing glow at the box corner while the player's shots counter keeps rising (config: `firing_dot`)
- Planted C4 card: site, countdown and progress bar; pulses under 5 seconds and switches to cyan while defusing
- Header bar with state, key caps for the active hotkeys and live status
- Smooth fades, bar smoothing, chip slide and glow fade; `animations: false` jumps to the end value
- Per-frame snapshot read by a reader thread at `reader_hz`; UI thread redraws at up to `render_fps`
- Everything tunable in `config.json`, hotkeys: `F8` toggle, `F9` reload offsets, `END` exit (configurable; the header shows the active keys)

## Build

Requirements: Windows 10/11 x64, Visual Studio 2022/2026 with C++ desktop
workload, CMake 3.20+.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
.\build\Release\cs2-wraith-tests.exe .        # selftest: offsets + config + math + ESP style
.\build\Release\cs2-wraith-preview.exe preview.png   # draw a fake scene to a PNG (no game)
.\build\Release\cs2-wraith.exe
```

The exe and `offsets.json` end up in `build\Release\`. `config.json` is created
next to the exe on first run. `cs2-wraith-preview` takes `--alt` (full boxes,
armor, money, ping, snaplines, team), `--idle` (waiting header) and `--no-bg`
(transparent PNG).

## Offsets

Nothing is hard-coded. `offsets.json` is generated from
[a2x/cs2-dumper](https://github.com/a2x/cs2-dumper) output:

```powershell
python tools\update_offsets.py
```

Then press `F9` in-game (no restart) or restart the exe. The generator keeps
only the fields cs2-wraith reads and fails loudly if any of them disappeared
from the dump. If the game updates and an offset is wrong, the reader stops
drawing that entity instead of reading garbage.

Regenerate after every CS2 update (and whenever the overlay stops lining up
with players); `generated_utc` in `offsets.json` records the dump age. The
three 1.1.0 fields (`m_flFlashDuration`, `m_bIsScoped`, `m_iShotsFired`) are
optional on load: a stale dump without them turns those features off instead
of refusing to start.

## Config

`config.json` next to the exe. Unknown or malformed values are rejected as a
whole file; ranges are enforced on load.

```json
{
  "enabled": true,
  "show_enemies": true,
  "show_team": false,
  "box": false,
  "corner_box": true,
  "skeleton": true,
  "health_bar": true,
  "armor_bar": false,
  "name": true,
  "weapon": true,
  "distance": true,
  "money": false,
  "ping": false,
  "snapline": false,
  "spotted_color": true,
  "bomb": true,
  "status_flags": true,
  "firing_dot": true,
  "animations": true,
  "max_distance": 3000.0,
  "reader_hz": 120,
  "render_fps": 90,
  "toggle_key": "F8",
  "reload_key": "F9",
  "exit_key": "END",
  "enemy_color": "#FF4A4A",
  "team_color": "#4AA8FF",
  "visible_color": "#FFD84A",
  "text_color": "#F2F2F2"
}
```

`reader_hz` (30..1000) is the memory-read poll rate; `render_fps` (30..360)
caps how often the overlay redraws — frames read between redraws are coalesced
into the latest snapshot. `animations` (default `true`) turns on fades, bar
smoothing, the damage trail, the spotted color blend, chip slide and the firing
glow; `false` draws every frame at its end value.

### Multi-monitor

The overlay window covers the whole virtual desktop (positioned at
`SM_XVIRTUALSCREEN`/`SM_YVIRTUALSCREEN`), but the view matrix is projected
against the primary monitor's resolution, assuming the game runs fullscreen on
the primary monitor. A windowed game or a game on a secondary monitor will be
offset; a fullscreen game on the primary monitor lines up on any monitor
layout.

## How it reads the game

- `client.dll` base from a Toolhelp module walk, then pointer chains off
  `dwEntityList`, `dwLocalPlayerPawn`, `dwViewMatrix`, `dwGlobalVars`, `dwPlantedC4`.
- Entity list: 64 controller slots, `0x70` stride inside 8-byte chunks (512
  entities per chunk). Each controller's `m_hPawn` handle resolves to a pawn.
- Player origin from `CGameSceneNode::m_vecAbsOrigin`; bones from
  `*(scene + m_modelState + 0x80)` (32-byte bone records).
- Weapon definition index from `C_EconEntity -> m_AttributeManager -> m_Item -> m_iItemDefinitionIndex`.

## Detection

Honest read, not marketing:

- **What it never does**, and why that matters: no `OpenProcess` with write
  access, no `WriteProcessMemory`, no `CreateRemoteThread`, no `SetWindowsHookEx`,
  no manual mapping, no driver. Those are the things anti-cheats and kernel
  drivers flag first.
- **What is still visible**: an extra top-level layered window in the desktop
  window census, `OpenProcess` on `cs2.exe` with `PROCESS_VM_READ`, and the
  timing of a process polling game memory. VAC/Valve's trusted-mode and
  faceit-style kernel anti-cheats can see far more than VAC alone; a kernel
  driver can enumerate every handle and window on the box.
- **What helps here**: low read rate (~120 Hz, small reads, fail-closed on stale
  pointers), no writes, `WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE` overlay with no
  taskbar entry, `WDA_EXCLUDEFROMCAPTURE`-class visibility is *not* enabled on
  purpose because it makes the window more suspicious on some drivers — test
  your own environment.
- **No guarantee**: offsets break on game updates; unsigned exes can be
  detected by reputation systems; "main acc safe" is not a property any external
  can promise. Use an alt you can lose while you validate a new offset set, and
  keep `config.json` `max_distance` / features modest if you care about looking
  ordinary.

## Layout

```
src/main.cpp          hotkeys, reader thread, message pump
src/process.*         read-only process handle + module base
src/entities.*        snapshot of players, weapon, bones, bomb
src/esp_style.hpp     pure layout, palette, formatting and animation state
src/esp_render.*      GDI+ drawing shared by the overlay and the preview
src/overlay.*         layered window, surface and message pump
src/firing.hpp        shots_fired delta -> firing dot state
src/config.*          JSON config load/save/validate
src/offsets.*         offsets.json loader
src/math.hpp          world-to-screen
tools/update_offsets.py
tests/selftest.cpp
tests/preview.cpp     fake-scene PNG renderer (no game)
```

## Tested and not tested

- Tested headless: `cs2-wraith-tests.exe offsets.json` prints **168 checks, 0 failures** at 1.2.0.
  It covers offsets loading, config ranges, math, the status flag paths, box/bar
  layout, info segments, chips, bomb text and the animation logic.
- `cs2-wraith-preview.exe` draws the fake scene with the same `render_scene`
  code as the live overlay and writes a PNG; CI runs it on every push.
- **Not tested against a live CS2 match or a live anti-cheat.** No game process was
  opened in this environment. The offsets come from a public dump; check them with
  the selftest and test on an account you can lose.
- The release exe was not launched on the user's PC; the selftest, preview and build ran headless.

## License

MIT — see [LICENSE](LICENSE).
