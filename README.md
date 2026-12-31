<h1 align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-dark.svg">
    <img src="assets/logo.svg" width="460" alt="Blood2D">
  </picture>
</h1>

<p align="center"><b>Code-first 2D game framework written in Blood.</b></p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-C4122F?style=flat&labelColor=16090C" alt="MIT license"></a>
  <a href="https://blood-lang.org"><img src="https://img.shields.io/badge/Blood-0.0.28-C4122F?style=flat&labelColor=16090C" alt="Blood 0.0.28"></a>
  <a href="#architecture"><img src="https://img.shields.io/badge/Android-API_28%2B_arm64-C4122F?style=flat&labelColor=16090C" alt="Android API 28+ arm64"></a>
  <a href="docs/vulkan-evaluation.md"><img src="https://img.shields.io/badge/renderer-Vulkan_%2F_GLES_3.0-C4122F?style=flat&labelColor=16090C" alt="Vulkan and GLES 3.0"></a>
</p>

Write native Android 2D games in [Blood](https://blood-lang.org) — logic, animation clips, physics, saves, and `.aseprite` decoding compile to an `arm64-v8a` shared library paired with a thin Kotlin/C++ host for **Vulkan / GLES 3.0** rendering and low-latency **AAudio** sound.

No visual editor, no JS runtime, no WebView, no third-party engine wrapper.

> **Independent, pre-alpha project:** Not affiliated with Anomaly. Both Blood (`v0.0.28`) and Blood2D may change before `1.0`.

<p align="center">
  <img src="assets/hero-demo.svg" width="840" alt="Aseprite sprites decoded in Blood: hero.aseprite (16x16, 2 frames, 150ms), basket.aseprite (16x16, 2 frames, 180ms), gem.aseprite (16x16, 2 frames, 160ms), and hazard.aseprite (16x16, 2 frames, 120ms).">
</p>

<table>
<tr>
<td width="25%" align="center" valign="top">
  <img src="docs/assets/demo-hero-aseprite.png" width="180" alt="Blood2D running hero.aseprite decoded in Blood on Vulkan"><br>
  <b>Native Aseprite</b><br>
  <code>hero.aseprite</code> running at 120 FPS on Vulkan.
</td>
<td width="25%" align="center" valign="top">
  <img src="docs/assets/demo-gem-catcher.png" width="180" alt="Gem Catcher sample game with smooth SDF text, rotated hazard shard, and 3 Aseprite sprites"><br>
  <b>SDF UI &amp; audio</b><br>
  <code>gem-catcher</code> with 3 sprites, SDF text, and music.
</td>
<td width="25%" align="center" valign="top">
  <img src="docs/assets/demo-lane-runner.png" width="180" alt="Lane Runner multi-scene sample game with full-screen 3-lane track, progress HUD, and vector icons"><br>
  <b>Multi-scene &amp; saves</b><br>
  <code>lane-runner</code> with 6 scenes, 3 levels, swipes, and saves.
</td>
<td width="25%" align="center" valign="top">
  <img src="docs/assets/demo-stress-1000.png" width="180" alt="1000 animated pixel-art sprites rendered in one batched draw call"><br>
  <b>Batched sprites</b><br>
  1,000 sprites in 1 draw call (<code>0.41–0.95 ms</code> CPU submit).
</td>
</tr>
</table>

<p align="center"><sub>Captured on a <b>OnePlus CPH2793</b> (Android 16, Adreno 825, 1272×2772 @ 120 Hz).</sub></p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="#configuration-infojson">Config</a> ·
  <a href="#what-you-get">Modules</a> ·
  <a href="#architecture">Architecture</a> ·
  <a href="docs/api-reference.md">API Reference</a> ·
  <a href="docs/cookbook.md">Cookbook</a> ·
  <a href="#status--limits">Status</a>
</p>

## Quick start

**Requires:** [Blood `0.0.28`](https://github.com/anomalyco/blood/releases), JDK 17+, Android SDK (`platform 36`), NDK `28.2.13676358`, and an `arm64-v8a` Android device (API 28+). Gradle `8.14.5` is included via `runtime/android/gradlew`.

```sh
sh tools/install.sh                          # Install `blood2d` into ~/.local/bin
blood2d doctor                               # Check toolchain & connected device
blood2d check                                # Run Blood unit tests & typecheck

blood2d run examples/lane-runner             # Build, install, and launch (Vulkan)
blood2d run examples/gem-catcher
blood2d run examples/moving-hero --sprites 1000
```

Common flags:

```sh
blood2d init examples/my-game --name "My Game" --renderer vulkan
blood2d assets examples/my-game              # Pack atlas + manifest.json offline
blood2d build examples/my-game --renderer gles3
blood2d build examples/my-game --release --aab
blood2d validate examples/gem-catcher        # Run with Khronos validation layer
```

APKs and AABs export to `build/outputs/apk/` and `build/outputs/aab/` (override with `--out <dir>`). See [docs/api-reference.md](docs/api-reference.md) for all flags and signing env vars.

## Configuration (`info.json`)

- **`package.blood`** — Blood's dependency & FFI manifest (`name`, `deps`, `ffi`).
- **`info.json`** — game & Android packaging config next to `package.blood`:

```json
{
  "app_name": "Lane Runner",
  "app_id": "dev.blood2d.lanerunner",
  "version_name": "0.1.0",
  "version_code": 1,
  "orientation": "portrait",
  "renderer": "vulkan",
  "present_mode": "fifo",
  "icon": "icon.png",
  "min_sdk": 28,
  "debug_hud": false
}
```

- **`renderer`:** `"vulkan"` (default), `"gles3"`, or `"auto"` — compiles only the chosen backend(s).
- **`present_mode`:** `"mailbox"` (default) or `"fifo"` (lower memory on some GPUs).
- **`icon`:** Optional PNG relative to your game folder (outside `assets/`).
- **`debug_hud`:** Defaults to `false` (no overlay, no `Blood2DPerf` logcat in release builds).
- **`assets/`:** Offline-packed at build time into `manifest.json`, `atlas_*.png` (`nearest` sprites separated from `linear` `*_sdf.png` fonts), `fonts/*.font.json`, and audio slots (`sfx/` SFX, `music/` looping audio).

## What you get

| Module | Contents |
| --- | --- |
| `blood2d/math` | `Vec2`, `Rect`, `Color`, `Rng`, trig helpers, `Viewport` (`Contain`/`Cover`/`Stretch`), `SafeInsets`, `Camera2D` |
| `blood2d/collision` | AABB, `Circle`, and rect–circle overlap checks |
| `blood2d/tile` | Tilemap solidity, swept-AABB line-of-sight (`has_bullet_path`), BFS pathfinding |
| `blood2d/input` | 4-pointer `TouchTracker`, `GestureDetector` (`Tap`, `Drag`, 4-way `Swipe`), `VirtualStick` |
| `blood2d/scene` | `SceneStack` (depth `8`), fade `Transition`, and `SceneKind` |
| `blood2d/core` | Clamped `dt`, `FrameSnapshot` (ABI v12), `Timer`, `Tween`, easing, `SaveStore` (`B2DS`) |
| `blood2d/graphics` | `DrawCmd` (`72` B: rotation, pivot, flip), `custom_cmd`, scissor clipping, `ScrollView`, shapes, `BitmapFont`, SDF text |
| `blood2d/animation` | `LoopMode`, `Clip`, and `AnimPlayer` (frame events) |
| `blood2d/audio` | Batched `AudioState`, `12` SFX voices, looping `.wav` music, volume & mute |
| `blood2d/assets` | Aseprite decoder (zlib + tags), `AssetTable` (`64` assets, `256` frames, `48` tags, `4` fonts), optional KTX1 ASTC/ETC2 & deferred pages |

## Architecture

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/architecture-dark.svg">
    <img src="assets/architecture.svg" width="760" alt="Blood2D architecture diagram: Blood game logic compiled to arm64 cdylib with generated C ABI header, bridged via C++17 JNI to a thin Kotlin host with Vulkan/GLES 3.0 rendering, AAudio mixing, and packed manifest assets.">
  </picture>
</p>

See [docs/vulkan-evaluation.md](docs/vulkan-evaluation.md) for Vulkan vs GLES 3.0 measurements.

## Blood2D vs Godot 4.8

<p align="center">
  <a href="docs/benchmark-vs-godot.md">
    <img src="assets/benchmark-vs-godot.svg" width="840" alt="Blood2D vs Godot 4.8 benchmark: 10.6x smaller APK, 61% less RAM, 14.9x smaller native heap, 3.2x faster cold start, both at 120 FPS. Click for full report.">
  </a>
</p>

<p align="center"><sub>Click the chart for methodology, raw metrics, and caveats.</sub></p>

## Repository layout

```text
assets/           Project logo, icons, and architecture/benchmark SVGs
blood2d/          Framework SDK in Blood (+ csrc/game_slot.c)
runtime/android/  Clean Android host template (Kotlin, C++17 JNI, Gradle wrapper)
tools/            blood2d CLI, offline asset packer, and Android build script
docs/             API reference, benchmarks, and README screenshots
examples/         moving-hero, gem-catcher, lane-runner, and bloodwave (showcase link)
workspace.blood   Pinned Blood 0.0.28 workspace
```

## Status & limits

- **Platform:** Android `arm64-v8a` only (API 28+); no iOS, desktop, or `x86_64` emulator ABI.
- **Tested devices:** **OnePlus CPH2793** (Adreno 825, Android 16, 120 Hz), **vivo V2247** (Adreno 610, Android 15, 60 Hz), **Xiaomi M1906G7I** (Mali-G76 MC4, Android 11, 60 Hz), and **Xiaomi M2010J19SG** (Adreno 610, Android 16, `1080×2340` @ 60 Hz). Active `VK_LAYER_KHRONOS_validation` passes with **0 errors / 0 warnings** on both Adreno 825 and Mali-G76 MC4.
- **Asset limits:** Up to `64` named assets, `256` frames, `48` animation tags, and `4` font metric tables per game (multi-page `atlas_*.png` output via `tools/pack-assets.py`).
- **Pre-alpha toolchain:** Blood `v0.0.28` expects breaking changes before `1.0`.

## Contributing & License

- [CONTRIBUTING.md](CONTRIBUTING.md) · [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) · [SECURITY.md](SECURITY.md) · [CHANGELOG.md](CHANGELOG.md)
- MIT licensed — see [LICENSE](LICENSE).
