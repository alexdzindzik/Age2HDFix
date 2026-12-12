# Changelog

All notable changes to **Age2HDFix** will be documented in this file.

## [1.0.0] - 2026-12-12

### Added
- **Non-destructive `version.dll` proxy (x86):** Exports all 17 `version.dll` symbols with exact ordinals, lazy-loads the system `version.dll` via `GetSystemDirectoryW`, initializes safely only in `AoK HD.exe`, and links strictly against baseline `KERNEL32.dll` and `USER32.dll` with static CRT (`/MT`).
- **Native Engine HUD Scaling (`SetVirtualRes` AoB hook):**
  - Scales dynamic in-game screens (`HUD`, minimap, resource bar, unit panels, tooltips, and map editor) while keeping fixed-size menus untouched by default (`ScaleMenus=0`).
  - Preserves native desktop borderless resolution (`1440p`, `4K`, ultrawide) and exact mouse/hitbox alignment via the engine's own `VirtualToScreen`/`ScreenToVirtual` pipeline.
  - Supports `Auto` (`1600x900` on `1440p`, exact `2x` `1920x1080` on `4K+`, native `<= 1080p`), `Scale` (`HUDScale`), and `Custom` (`VirtualWidth` × `VirtualHeight`).
- **Sharp Direct3D 9 Upscaling (`ps_2_0`):**
  - Hooks the 5 verified `AoK HD.exe` render call sites directly (`SetRenderTarget`, `DrawPrimitive` in `CombineTerrainSprite` & `UIOverlay`, `EndScene`, and `OnLostDevice`), remaining immune to Windows `d3d9.dll` mutable vtable rewrites and compatible with Steam Overlay, DXVK, and ReShade.
  - Composites the frame at `1:1` into a `D3DPOOL_DEFAULT` render target and upscales to the native backbuffer with embedded `ps_2_0` shaders: **`SharpCAS`** (default, `SharpenStrength=0.65`), **`SharpBilinear`**, **`Point`** (nearest-neighbor for integer `2x` scales), and **`Linear`** (vanilla passthrough).
- **Conflict-Free Live Hotkeys (`WndProc` subclassing):**
  - `Ctrl + F8`: Cycle resolution / HUD scale preset (`INI/Auto` → `1280x720 (2x)` → `1600x900` → `1920x1080` → `Native`), forcing immediate panel refresh even when switching back from `Native`.
  - `Ctrl + F9`: Cycle sharpness filter live (`SharpCAS` → `SharpBilinear` → `Point` → `Linear`).
  - `Ctrl + F7`: Toggle cursor confinement (`ClipCursor`) to the game client area (`EnforceMouseClamp=0` opt-in default, automatically released on Alt+Tab).
- **Diagnostics & Configuration:** Auto-generates `Age2HDFix.ini` on first launch and writes thread-safe `Age2HDFix.log` with VEH crash telemetry, `LdrRegisterDllNotification` module logging, and `PostQuitMessage`/`MessageBoxA/W` IAT observers.
- **Release Polish & CI:** Win32 `VS_VERSION_INFO`, bilingual documentation (`README.md` / `README.pt-BR.md`), and automated x86 MSVC/Ninja GitHub Actions workflow.
