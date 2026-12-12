# Age2HDFix

[![Build](https://github.com/alexdzindzik/Age2HDFix/actions/workflows/build.yml/badge.svg)](https://github.com/alexdzindzik/Age2HDFix/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

**English** | [Português (Brasil)](README.pt-BR.md)

A **100% non-destructive** HUD scaling and sharp upscaling wrapper (`version.dll`) for **Age of Empires II: HD Edition** (`AoK HD.exe`, Steam, x86) on Windows 10/11.

> Zero modifications are made to `AoK HD.exe` or any original game file. All fixes are applied dynamically in memory at runtime via AoB pattern scanning, `WndProc` subclassing, and direct render call-site hooking.

---

## Why Age2HDFix?

*Age of Empires II: HD Edition* calls `SetProcessDPIAware()` on startup and renders its in-game UI at `1:1` physical pixel size. On `1440p`, `4K`, and ultrawide displays, the top resource bar becomes tiny (often covered by the Steam Overlay), the minimap and unit icons shrink, and the bottom parchment stretches across an oversized empty bar.

Traditional Windows DPI compatibility overrides blur the entire window and can break mouse coordinates or Steam Overlay clarity. **Age2HDFix** drives the game's own native virtual-resolution pipeline (`SetVirtualRes`) while keeping the window and Steam Overlay at your monitor's native `1440p`/`4K` resolution, then composites the frame `1:1` through an embedded Direct3D 9 `ps_2_0` sharpening shader (**SharpCAS**) so sprites, terrain, and HUD text remain crisp.

---

## Key Features

- **Native Engine HUD Scaling (`Mode=Auto`):**
  - **`1440p` (`2560×1440`):** defaults to **`1600×900`** (`1.60×` HUD scale — readable top/bottom bars, crisp minimap, balanced field of view).
  - **`4K+` (`3840×2160`):** defaults to **`1920×1080`** (exact `2×` integer scale).
  - **`<= 1080p`:** stays native (`1:1`).
  - Fixed-resolution menus stay untouched by default (`ScaleMenus=0`), and mouse/selection-box hitboxes remain 100% accurate.
- **Sharp Direct3D 9 Upscaling (`UpscaleFilter=SharpCAS`):**
  - Intercepts `AoK HD.exe`'s 5 internal render call sites (`SetRenderTarget`, `CombineTerrainSprite` / `UIOverlay` `DrawPrimitive`, `EndScene`, and `OnLostDevice`), rendering the scene `1:1` off-screen and upscaling cleanly to the native backbuffer.
  - Built-in precompiled `ps_2_0` shaders (zero extra runtime DLLs):
    - **`SharpCAS`** *(default)*: pixel-box sharp-bilinear + Contrast-Adaptive Sharpening (`SharpenStrength=0.65`).
    - **`SharpBilinear`**: clean sharp-bilinear without extra sharpening.
    - **`Point`**: nearest-neighbor (ideal for exact `2×` integer scales like `1280×720` on `1440p` or `1920×1080` on `4K`).
    - **`Linear`**: vanilla bilinear passthrough.
- **Conflict-Free Live In-Game Hotkeys (`EnableHotkeys=1`):**
  - **`Ctrl + F8`** — Cycle resolution / HUD scale live (`INI/Auto` → `1280×720 (2×)` → `1600×900` → `1920×1080` → `Native`).
  - **`Ctrl + F9`** — Cycle upscaling filter live (`SharpCAS` → `SharpBilinear` → `Point` → `Linear`).
  - **`Ctrl + F7`** — Toggle mouse cursor clamp (`ClipCursor`) inside the game client window.
  - Handled via `WndProc` subclassing so key presses never leak to the game.
- **Multi-Monitor Mouse Clamp (`EnforceMouseClamp=0`):** Opt-in confinement to the game client area while focused, automatically released on `Alt+Tab`.
- **Diagnostics & Crash Safety (`Age2HDFix.log`):** Auto-generates `Age2HDFix.ini` on first launch and logs applied hooks, resolution transitions, VEH crash telemetry, and loaded modules.

---

## Installation (Users)

1. Download the latest release ZIP from [Releases](https://github.com/alexdzindzik/Age2HDFix/releases) and copy **`version.dll`** into your `Age2HD` folder next to `AoK HD.exe`  
   (typical Steam path: `...\SteamLibrary\steamapps\common\Age2HD\`).
2. Launch **Age of Empires II (2013)** normally from Steam. `Age2HDFix.ini` and `Age2HDFix.log` are created automatically on first launch.
3. To uninstall, simply delete `version.dll`, `Age2HDFix.ini`, and `Age2HDFix.log`.

---

## Live In-Game Hotkeys

| Shortcut | Action | Cycle / Behavior |
| :--- | :--- | :--- |
| **`Ctrl + F8`** | Cycle HUD / Virtual Resolution | `INI/Auto` → `1280×720 (2×)` → `1600×900` → `1920×1080` → `Native` |
| **`Ctrl + F9`** | Cycle Upscale Sharpness Filter | `SharpCAS` → `SharpBilinear` → `Point` → `Linear` |
| **`Ctrl + F7`** | Toggle Mouse Cursor Clamp | `OFF` ↔ `ON` (auto-releases when unfocused) |

---

## Configuration Reference (`Age2HDFix.ini`)

| Section | Key | Default | Values / Description |
| :--- | :--- | :---: | :--- |
| `[General]` | `EnableLog` | `1` | `1` writes `Age2HDFix.log`; `0` disables |
| `[General]` | `LogLevel` | `2` | `0` = Error, `1` = Warn, `2` = Info, `3` = Debug |
| `[HUD]` | `EnableHudScale` | `1` | `1` enables virtual-resolution HUD scaling; `0` disables |
| `[HUD]` | `Mode` | `Auto` | `Auto` (`900p` on `1440p`, `1080p` on `4K+`), `Scale`, or `Custom` |
| `[HUD]` | `HUDScale` | `1.60` | Divisor used when `Mode=Scale` (`1.00` to `4.00`) |
| `[HUD]` | `VirtualWidth` | `1600` | Custom width used when `Mode=Custom` |
| `[HUD]` | `VirtualHeight` | `900` | Custom height used when `Mode=Custom` |
| `[HUD]` | `ScaleMenus` | `0` | `0` keeps fixed-size menus native; `1` scales all screens |
| `[Upscaling]` | `UpscaleFilter` | `SharpCAS` | `SharpCAS`, `SharpBilinear`, `Point`, or `Linear` |
| `[Upscaling]` | `SharpenStrength` | `0.65` | `SharpCAS` sharpening intensity (`0.00` to `1.00`) |
| `[QoL]` | `EnableHotkeys` | `1` | `1` enables `Ctrl+F7`/`F8`/`F9` live hotkeys; `0` disables |
| `[QoL]` | `EnforceMouseClamp` | `0` | `0` = game default; `1` = confine cursor to game window while focused |

---

## Compatibility Notes

- **Why `version.dll`?** `Launcher.exe` does not import `version.dll`, while `AoK HD.exe` does (and `version.dll` is not in Windows `KnownDLLs`). Leaving `d3d9.dll` free avoids conflicts with **Steam Overlay**, **DXVK**, or **ReShade**.
- **Direct3D 9 Call-Site Hooking:** Windows `d3d9.dll` uses a mutable in-object vtable that can reset device method slots during `SetRenderTarget`. Hooking the 5 internal call sites inside `AoK HD.exe` guarantees stable upscaling on every frame without touching `d3d9.dll`'s exports.

---

## Building from Source

Requires **Visual Studio 2022 Build Tools** (Desktop C++ / x86 toolset), **CMake 3.20+**, and **Ninja**.

```bat
set VSLANG=1033
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x86
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --clean-first
```

Output binary: `build\version.dll` (`14C machine (x86)`, static CRT `/MT`, 0 warnings at `/W4`, depends only on `KERNEL32.dll` and `USER32.dll`).

---

## License

Distributed under the **MIT License**. See [LICENSE](LICENSE) for details.
