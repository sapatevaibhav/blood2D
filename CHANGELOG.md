# Changelog

All notable changes to Blood2D are documented here. Pre-alpha releases may introduce breaking changes before `1.0`.

## [0.1.0-alpha] — 2026-12-24 (Work in Progress)

### Added
- **Workspace split:** separated reusable `blood2d/` SDK package (with `csrc/game_slot.c`), clean `runtime/android/` host template, and `examples/moving-hero/` sample game via `workspace.blood` (pinned to Blood `0.0.22`).
- **Pure-Blood framework modules:** `math`, `collision`, `input`, `scene`, `core`, `graphics` (`DrawCmd` batching), `animation` (`Forward`/`Reverse`/`PingPong`), `audio` (`SFX_*` bitmask), and `assets` (image format sniffer + pure-Blood Aseprite `.ase`/`.aseprite` parser with zlib decompression via `std.compress.deflate.inflate_zlib`).
- **Generated C ABI v7** (`generated/game.h`, emitted directly by `blood build --emit-header` — no duplicate hand-written header), adding atlas UV sub-rect bounds `(u0, v0, u1, v1)` to `game_register_asset`.
- **Shelf-packed sprite atlas (`blood2d/assets/atlas.blood` + `AssetScanner.kt`):** pure-Blood `ShelfPacker` & `blit_rgba_into` with 1 px edge extrusion; Android packs compatible sprites into the smallest power-of-two RGBA8 page (slot `1`, up to `2048×2048`), expands `AssetTable` to `64` named assets (`4096`-byte `blood2d_asset_slot`), and adds `AssetEntry.frame_uv()`.
- **Named asset registry (`blood2d/assets/registry.blood`):** FNV-1a 64-bit path lookup (`assets.find("hero.aseprite")`) backed by a 1024-byte `blood2d_asset_slot`, isolating per-asset dimensions and Aseprite clip timing so multiple `.aseprite` / image files never clobber each other or shift slot indices.
- **Full multi-touch tracking (`blood2d/input/input.blood` + `SurfaceHost.kt`):** forwards `DOWN`, `POINTER_DOWN`, `MOVE` (all active pointers), `UP`, `POINTER_UP`, and `CANCEL` on both Vulkan and GLES 3.0 into a 4-pointer `TouchTracker`.
- **Atlas-backed `BitmapFont` (`blood2d/graphics/font.blood`):** monospace grid font support (`from_asset`, `ascii_grid`, `\n` newlines, `draw_shadowed`, `draw_centered`, `draw_u32`) sharing the packed sprite atlas with zero ABI/C++/shader changes. Adding `font_8x16.png` (`1,770` bytes) to `examples/gem-catcher` cut Menu `cmds` from `400` → `73` and `draws` from `3` → `2` (Playing: `41` cmds, `2` draws, `120.5 FPS`, `0.39 ms` GPU).
- **Pure-Blood 5×7 bitmap text/HUD (`blood2d/graphics/text.blood`):** run-length merged quad rendering (`draw_text`, `draw_text_centered`, `draw_u32`, `measure_text_width`) with zero font textures or shader changes.
- **Selectable rendering backends** via `info.json` (`"renderer": "vulkan" | "gles3" | "auto"`, defaulting to `"vulkan"`), enforced at compile time via Gradle source sets and CMake `-DBLOOD2D_ENABLE_VULKAN`.
- **Vulkan 1.1+ backend** (`VK_PRESENT_MODE_MAILBOX_KHR`, `minImageCount`, offline SPIR-V via NDK `glslc`, split `vkAcquireMs` / `vkRecordMs` timing).
- **Vulkan GPU timestamps & validation hook (`vulkan_backend.cpp`, `PerfHud.kt`):** added `VK_QUERY_TYPE_TIMESTAMP` render-pass timing (`vkGpuMs`, masked by `timestampValidBits`) and a debug-only `VK_LAYER_KHRONOS_validation` + `VK_EXT_debug_utils` hook (auto-activates when installed). Measured `0.17–0.19 ms` GPU on `gem-catcher` Menu and `0.92–1.15 ms` GPU at 1,000 animated sprites on Adreno 825.
- **OpenGL ES 3.0 backend** (batched alpha-blended sprite/quad renderer).
- **Multi-asset auto-discovery:** loads all `.ase`/`.aseprite` (via Blood) and image assets (via Android `BitmapFactory`) in `assets/` into texture slots `1..N`, and auto-loads `assets/sfx/*.wav`.
- **Low-latency NDK `AAudio` mixer** (`48 kHz`, `LOW_LATENCY`, `8.0 ms` double-burst buffer on OnePlus CPH2793).
- **`tools/blood2d` CLI:** `doctor`, `init`, `check`, `build`, `run`, `clean`.
- **Full playable sample game (`examples/gem-catcher/`):** 3 independent Blood-decoded `.aseprite` sprites (`basket.aseprite`, `gem.aseprite`, `hazard.aseprite`), `Menu` → `Playing` → `GameOver` scene loop, drag-to-move `TouchTracker`, `rect_overlaps` collision, burst particles, escalating waves, pure-Blood `SCORE:`/`BEST:` HUD + life pips, and `48 kHz` WAV SFX (`tap`, `score`, `hit`).
- **Developer QoL:** expanded `blood2d_state_slot` from `256` to `4096` bytes, moved `AseInfo` into `blood2d.assets` (shared `blood2d_assets_AseInfo` across game namespaces), added `SceneKind.GameOver`, added `"debug_hud"` toggle in `info.json`, and exported final APKs/AABs to project-level `build/outputs/{apk,aab}/` with `--aab` and `--out <dir>` CLI flags.
- **Release-mode C++ fix & Godot 4.8 benchmark (`docs/benchmark-vs-godot.md`):** fixed an unused-variable `-Werror` bug under `-DNDEBUG` in `vulkan_backend.cpp` (`use_debug_utils`), verified Release APK (`2.32 MiB`), and ran a side-by-side 1,000-sprite Release benchmark against Godot 4.8 Mobile on OnePlus CPH2793 (`10.6×` smaller APK, `61.2%` lower total PSS, `93.3%` smaller native heap, tied at `120 FPS`).
- **Hardware verification:** OnePlus CPH2793 (Android 16 / SDK 36, Adreno 825, `1272×2772` @ 120 Hz) and vivo V2247 (Android 15 / SDK 35, Adreno 610, `1080×2388` @ 60 Hz).
