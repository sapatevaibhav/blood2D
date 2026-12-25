# Blood2D API & CLI Reference

Pre-alpha reference matching **Blood `0.0.22`** and **C ABI v11**.

## CLI (`tools/blood2d`)

Install onto `PATH` via `sh tools/install.sh`.

```sh
blood2d doctor                                       # Verify Blood, Java, SDK, NDK, glslc, Gradle, ADB
blood2d check                                        # Run `blood test` + `blood check` across workspace
blood2d init <dir> [--name "My Game"] [--renderer vulkan|gles3|auto]
blood2d assets [game-dir] [--out <dir>]              # Offline atlas + manifest.json + font metrics packer
blood2d build [game-dir] [--renderer vulkan|gles3|auto] [--release] [--aab] [--out <dir>]
blood2d run [game-dir] [--renderer vulkan|gles3|auto] [--sprites N]
blood2d validate [game-dir] [--sprites N]            # Runs with active VK_LAYER_KHRONOS_validation
blood2d clean
```

Final deliverables export to `build/outputs/apk/` and `build/outputs/aab/`.

## Game Config (`info.json`)

| Key | Default | Description |
| --- | --- | --- |
| `app_name` | `package.blood` `name` | Android launcher label |
| `app_id` | `dev.blood2d.<pkg>` | Android `applicationId` |
| `version_name` | `"0.1.0"` | Display version |
| `version_code` | `1` | Monotonic integer version |
| `orientation` | `"portrait"` | `portrait` or `landscape` |
| `renderer` | `"vulkan"` | `"vulkan"`, `"gles3"`, or `"auto"` (compile-time selection) |
| `present_mode` | `"mailbox"` | Vulkan present mode: `"mailbox"` or `"fifo"` (override via `BLOOD2D_PRESENT_MODE`) |
| `icon` | *(default)* | Optional relative PNG path staged to `mipmap-nodpi/blood2d_custom_icon.png` (wired via `${appIcon}` in `AndroidManifest.xml`) |
| `min_sdk` | `28` | Android API level (28+ floor required by Blood `android-arm64`) |
| `debug_hud` | `false` | Opt-in on-screen FPS/telemetry overlay (also suppresses `Blood2DPerf` logcat in release builds when `false`) |
| `assets` | `{}` | Offline packer overrides: `max_atlas_size`, `power_of_two`, `trim`, `rotate`, `padding`, `extrude`, `fonts`, `audio_slots` |

### Release Signing (Environment Variables)

Unsigned release builds work out-of-the-box. To sign release APKs/AABs automatically, export:

```sh
export BLOOD2D_KEYSTORE=/path/to/release.jks
export BLOOD2D_KEYSTORE_PASSWORD=...
export BLOOD2D_KEY_ALIAS=...
export BLOOD2D_KEY_PASSWORD=...
blood2d build examples/my-game --release --aab
```

## Pure-Blood Modules (`blood2d/`)

| Namespace / File | Key Types & Functions |
| --- | --- |
| `blood2d.math` | `Vec2`, `Rect`, `Color`, `clamp_f32`, `min_f32`, `max_f32`, `abs_f32`, `lerp_f32` |
| `blood2d.math` (`camera.blood`) | `FitMode` (`Contain`/`Cover`/`Stretch`), `SafeInsets`, `Viewport`, `Camera2D` (pan, zoom, bounds, deterministic shake, screen ↔ virtual ↔ world transforms) |
| `blood2d.collision` | `Circle`, `rect_overlaps`, `circle_overlaps`, `rect_circle_overlaps` |
| `blood2d.input` (`input.blood`) | `TouchAction`, `TouchTracker` (4 pointers), `PointerState` |
| `blood2d.input` (`gesture.blood`) | `GestureKind`, `GestureEvent`, `GestureDetector` (`Tap`, `Drag`, 4-way `Swipe`) |
| `blood2d.scene` | `SceneKind`, `SceneStack` (depth `8`), `Transition` (two-phase screen fade) |
| `blood2d.core` (`core.blood`) | `clamp_dt`, `FrameSnapshot` (`96` B ABI v11 telemetry + batched audio state) |
| `blood2d.core` (`util.blood`) | `ease` (`EASE_*`), `Timer` (one-shot/repeating), `Tween`, `screen_fade_cmd` |
| `blood2d.core` (`save.blood`) | `SaveStore` (versioned `B2DS` binary key-value store, `32` FNV-1a entries, `encode_bytes` / `decode_bytes`) |
| `blood2d.audio` | `SFX_*` flags, `MUSIC_CMD_*`, `AudioState` (master/music/SFX volume, mute, music transport, event drain) |
| `blood2d.animation` | `LoopMode`, `Clip`, `AnimPlayer` (one-shot frame event detection) |
| `blood2d.assets` | `AssetTable` (`64` entries, `256` `FrameInfo`, `64` `AssetTag`, `4` `FontMetrics`, `tag_clip`), `AseInfo`, pure-Blood Aseprite decoder (`parse_aseprite`), `ShelfPacker` |
| `blood2d.graphics` (`graphics.blood`) | `DrawCmd` (`72` B), `quad_cmd`, `quad_cmd_rotated`, `sprite_cmd`, `sprite_frame_cmd_ex`, `sdf_cmd`, `clip_push_cmd`, `clip_reset_cmd` |
| `blood2d.graphics` (`shapes.blood`) | `line_cmd`, `rect_outline_cmds`, `progress_bar_cmds`, `crosshair_cmds`, `circle_outline_cmds` |
| `blood2d.graphics` (`font.blood`, `text.blood`, `layout.blood`) | `BitmapFont` (`from_assets`, `ascii_grid`, `sdf_ascii_grid`, proportional advances, `draw_wrapped`, `draw_shadowed`, `draw_u32`), built-in 5×7 HUD text, `button_pressed`, `hit_button` |

## Offline Asset Packer (`tools/pack-assets.py`)

Run `blood2d assets <game>` (also invoked automatically by `blood2d build`). Writes:
- `manifest.json` (`version: 1`): deterministic GPU slots, pages, trimmed/rotated frames, Aseprite `tags`/`layers`, font metrics, and audio slots.
- `atlas_<n>.png`: power-of-two RGBA8 pages (`nearest` sprites separated from `linear` `*_sdf.png` fonts).
- `fonts/<name>.font.json`: exported proportional glyph metrics.
- Audio files copied under their relative paths (`sfx/` = SFX, `music/` = looping music).

## Host Save Persistence (ABI v11)

Export `game_save_load` and `game_save_export` (backed by `SaveStore.decode_bytes` / `encode_bytes`). The Android host loads `filesDir/blood2d_save.bin` on startup and writes it atomically on pause/shutdown (max `396` B).
