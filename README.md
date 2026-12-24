<h1 align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-dark.svg">
    <img src="assets/logo.svg" width="460" alt="Blood2D">
  </picture>
</h1>

<p align="center"><b>Android-first, code-first 2D game framework written in Blood.</b></p>

<p align="center">
  <a href="#status--limits"><img src="https://img.shields.io/badge/status-work_in_progress-C4122F?style=flat&labelColor=16090C" alt="Work in progress"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-C4122F?style=flat&labelColor=16090C" alt="MIT license"></a>
  <a href="https://blood-lang.org"><img src="https://img.shields.io/badge/Blood-0.0.22-C4122F?style=flat&labelColor=16090C" alt="Blood 0.0.22"></a>
  <a href="#architecture"><img src="https://img.shields.io/badge/Android-API_28%2B_arm64-C4122F?style=flat&labelColor=16090C" alt="Android API 28+ arm64"></a>
  <a href="docs/vulkan-evaluation.md"><img src="https://img.shields.io/badge/renderer-Vulkan_%2F_GLES_3.0-C4122F?style=flat&labelColor=16090C" alt="Vulkan and GLES 3.0"></a>
</p>

[Blood](https://blood-lang.org) is a compiled systems programming language by [Anomaly](https://github.com/anomalyco/blood). **Blood2D** lets you write native Android 2D games in Blood — game logic, physics, animation clips, and `.aseprite` decoding all run inside a compiled `arm64-v8a` shared library with a thin Kotlin/C++ host for Vulkan (or GLES 3.0) rendering and low-latency `AAudio` sound.

No visual editor, no JavaScript runtime, no WebView, no third-party game engine wrapper.

> **Independent project:** Blood2D is not affiliated with Anomaly. Both Blood (`v0.0.22`) and Blood2D are early pre-alpha — expect breaking changes before `1.0`.

<table>
<tr>
<td width="33%" align="center" valign="top">
  <img src="docs/assets/demo-hero-aseprite.png" width="230" alt="Blood2D running hero.aseprite decoded in Blood on Vulkan"><br>
  <b>Native Aseprite</b><br>
  <code>hero.aseprite</code> zlib-decompressed inside Blood on Android, running at 120 FPS on Vulkan.
</td>
<td width="33%" align="center" valign="top">
  <img src="docs/assets/demo-hero-tapped.png" width="230" alt="Hero reversed on touch with coral tint, pure-Blood bitmap HUD, and live drag reticle"><br>
  <b>Touch, drag &amp; bitmap HUD</b><br>
  4–8 ms touch-to-Blood latency, multi-touch drag reticle, pure-Blood 5×7 HUD, and 8.0 ms <code>AAudio</code> mixer.
</td>
<td width="33%" align="center" valign="top">
  <img src="docs/assets/demo-stress-1000.png" width="230" alt="1000 animated pixel-art sprites rendered in one batched draw call"><br>
  <b>Batched sprites</b><br>
  1,000 animated sprites in 1 draw call (<code>0.41–0.95 ms</code> Vulkan CPU record+submit).
</td>
</tr>
</table>

<p align="center"><sub>Captured on a physical <b>OnePlus CPH2793</b> (Android 16 / SDK 36, Adreno 825, 1272×2772 @ 120 Hz).</sub></p>

[Quick start](#quick-start) · [Configuration](#configuration-infojson) · [What you get](#what-you-get) · [Architecture](#architecture) · [Layout](#repository-layout) · [Status & limits](#status--limits) · [Contributing](CONTRIBUTING.md)

## Quick start

Prerequisites: [Blood `0.0.22`](https://github.com/anomalyco/blood/releases) (`~/.blood/bin/blood`), JDK 17+, Android SDK (`platform 36`), NDK `28.2.13676358`, Gradle `8.x`, and an `arm64-v8a` Android device (API 28+).

```sh
# 0. Install the `blood2d` command onto your PATH (symlinks into ~/.local/bin)
sh tools/install.sh

# 1. Check installed toolchain & connected device
blood2d doctor

# 2. Run Blood unit tests & typecheck across the workspace
blood2d check

# Build, install, and launch either sample game (default: Vulkan)
blood2d run examples/moving-hero
blood2d run examples/gem-catcher

# Override backend, build an AAB bundle, or run the 1,000-sprite stress benchmark
blood2d build examples/moving-hero --renderer gles3
blood2d build examples/moving-hero --release --aab
blood2d run examples/moving-hero --sprites 1000

# Run a debug build under the active Khronos validation layer (0 errors required)
blood2d validate examples/gem-catcher
blood2d validate examples/moving-hero --sprites 1000

# Final deliverables land at build/outputs/apk/ and build/outputs/aab/ (override with --out <dir>)

# Scaffold a new game (inside a game folder, just run `blood2d run`)
blood2d init examples/my-game --name "My Game" --renderer vulkan
```

## Configuration (`info.json`)

- **`package.blood`** is Blood's strict dependency/FFI manifest (`name`, `deps`, `ffi`). It does not allow custom keys.
- **`info.json`** holds game & Android packaging settings next to `package.blood`:

```json
{
  "app_name": "Moving Hero",
  "app_id": "dev.blood2d.movinghero",
  "version_name": "0.5.0",
  "version_code": 5,
  "orientation": "portrait",
  "renderer": "vulkan",
  "min_sdk": 28,
  "debug_hud": true
}
```

If `app_name` is omitted, it falls back to `package.blood`'s `name`. Setting `"renderer"` to `"vulkan"` (default), `"gles3"`, or `"auto"` compiles **only** the selected backend(s) via Gradle source sets and CMake `-DBLOOD2D_ENABLE_VULKAN`. Set `"debug_hud": false` to hide the FPS/telemetry overlay while keeping `Blood2DPerf` logcat output.

Any `.ase`/`.aseprite` or image file (`.png`, `.jpg`, `.jpeg`, `.webp`, `.gif`, `.bmp`, `.heif`, `.heic`) inside `assets/` is auto-discovered, shelf-packed into a power-of-two RGBA8 texture atlas on GPU slot `1` (with `1 px` edge extrusion; oversized textures spill to slots `2..31`), and registered by relative path + UV bounds in Blood's 64-entry `AssetTable` so game code looks up sprites by name (`assets.find("hero.aseprite")`) and draws them via `entry.frame_uv(idx)` in a single sprite batch. WAV files under `assets/sfx/` are auto-loaded into `AAudio`.

## What you get

| Module | Contents |
| --- | --- |
| `blood2d/math` | `Vec2`, `Rect`, `Color` (with `from_hex` / `with_alpha`), scalar helpers |
| `blood2d/collision` | AABB, `Circle`, and rect–circle overlap checks |
| `blood2d/input` | Android `MotionEvent` decoding + 4-pointer `TouchTracker` (`Down`/`Move`/`Up`/`Cancel`) |
| `blood2d/scene` | `SceneKind` lifecycle enum (`Menu`, `Playing`, `Paused`, `GameOver`) |
| `blood2d/core` | Clamped delta-time stepping and `@repr(C)` `FrameSnapshot` (ABI v7) |
| `blood2d/graphics` | `@repr(C)` `DrawCmd` sprite/quad batcher, strip UVs, built-in 5×7 HUD (`draw_text`, `draw_u32`), and atlas-backed `BitmapFont` (ASCII grid, `\n`, drop shadows) |
| `blood2d/animation` | `LoopMode` (`Forward`, `Reverse`, `PingPong`) and `Clip.sample()` |
| `blood2d/audio` | One-shot `SFX_*` event bitmask (`trigger`, `has`, `drain`) |
| `blood2d/assets` | Image sniffer, pure-Blood Aseprite parser with zlib decompression, `ShelfPacker` atlas builder (`blit_rgba_into`), and 64-entry `AssetTable` with atlas UV sub-rects (`frame_uv`) |

## Architecture

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/architecture-dark.svg">
    <img src="assets/architecture.svg" width="760" alt="Blood2D architecture: game written in Blood compiled with blood build --target android-arm64 --emit cdylib --emit-header into a versioned C ABI (generated/game.h), called via a C++17 JNI bridge (-DANDROID_STL=none, blood_last_trap_code) from a thin Kotlin Android host with Vulkan 1.1+ or GLES 3.0 rendering, lock-free NDK AAudio 48 kHz mixing, and asset auto-discovery.">
  </picture>
</p>

See [docs/vulkan-evaluation.md](docs/vulkan-evaluation.md) for measured Vulkan vs GLES 3.0 numbers and caveats.

## Blood2D vs Godot 4.8

<p align="center">
  <a href="docs/benchmark-vs-godot.md">
    <img src="assets/benchmark-vs-godot.svg" width="840" alt="Blood2D vs Godot 4.8 benchmark: 10.6x smaller APK (2.3 MiB vs 24.7 MiB), 61% less total RAM (101.4 MiB vs 261.1 MiB), 14.9x smaller native heap, 3.2x faster cold start to ready, both locked at 120 FPS. Click for full report.">
  </a>
</p>

<p align="center"><sub>Click the chart to open <a href="docs/benchmark-vs-godot.md">docs/benchmark-vs-godot.md</a> (full methodology, raw metrics, and caveats).</sub></p>

## Repository layout

```text
assets/           Project brand icons, wordmark, and architecture SVGs (light & dark)
blood2d/          FRAMEWORK: Blood SDK package + csrc/game_slot.c
runtime/android/  FRAMEWORK: Clean Android host template (zero game assets)
tools/            blood2d CLI & build-blood-android.sh
docs/             Vulkan evaluation & README screenshots
examples/         Sample games (moving-hero, gem-catcher)
workspace.blood   Pinned Blood 0.0.22 workspace
idea.md           Specification & roadmap
```

## Status & limits

This project is actively **work in progress**. Known gaps today:

- Android `arm64-v8a` only (API 28+); no iOS, desktop, or x86_64 emulator ABI yet.
- Tested on two physical Qualcomm Adreno devices (**OnePlus CPH2793 / Adreno 825 / Android 16** and **vivo V2247 / Adreno 610 / Android 15**); non-Adreno GPUs (Mali, PowerVR, Xclipse) are not tested yet. Active `VK_LAYER_KHRONOS_validation` runs (`blood2d validate`) pass with zero errors/warnings on Adreno 825.
- Packed sprite atlas supports up to `64` named assets (`AssetTable`) in a single power-of-two page up to `2048×2048`; larger images spill onto standalone GPU slots `2..31`.
- No Gradle Wrapper (`gradlew`) committed yet (`tools/blood2d` uses cached Gradle `8.x` or system `gradle`).
- Blood itself is pre-alpha (`v0.0.22`) with breaking changes expected before `1.0`.

### Next on the roadmap
- [x] Named asset registry (`assets.find("hero.aseprite")`) & per-asset Aseprite clip timing
- [x] Multi-touch `Down`/`Move`/`Up`/`Cancel` forwarding & pure-Blood `TouchTracker`
- [x] Pure-Blood 5×7 bitmap text & numeric HUD primitives (`draw_text`, `draw_u32`)
- [x] Full playable sample game (`examples/gem-catcher`: 3 Aseprite assets, collision, scoring, scenes, SFX, multi-touch)
- [x] Shelf-packed sprite atlas & per-asset UV sub-rects (ABI v7, 64 named assets)
- [x] Vulkan GPU timestamp queries (`vkGpuMs`) & opportunistic debug validation-layer hook
- [x] Custom atlas-backed `BitmapFont` rendering (`blood2d/graphics/font.blood`)
- [x] SDF text & active `VK_LAYER_KHRONOS_validation` run
- [ ] Non-Adreno device benchmarks & release-mode APK profiling

## Contributing & License

- [CONTRIBUTING.md](CONTRIBUTING.md) · [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) · [SECURITY.md](SECURITY.md) · [CHANGELOG.md](CHANGELOG.md)
- MIT licensed — see [LICENSE](LICENSE).
