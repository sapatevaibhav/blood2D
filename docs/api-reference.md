# Blood2D API & CLI Reference

Pre-alpha reference matching **Blood `0.0.28`** and **C ABI v12**. For practical recipes, see [cookbook.md](cookbook.md).

## CLI (`tools/blood2d`)

Install onto `PATH` via `sh tools/install.sh`.

```sh
blood2d doctor                                       # Verify Blood, Java, SDK, NDK, glslc, Gradle, ADB
blood2d check                                        # Run `blood test` + `blood check` across workspace
blood2d init <dir> [--name "My Game"] [--renderer vulkan|gles3|auto]   # In-repo workspace game
blood2d new  <dir> [--name "My Game"] [--renderer vulkan|gles3|auto]   # Standalone external game (vendors vendor/blood2d)
blood2d sync [game-dir]                              # Update vendored vendor/blood2d/ on SDK/ABI bumps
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
| `assets` | `{}` | Offline packer overrides: `max_atlas_size`, `power_of_two`, `trim`, `rotate`, `padding`, `extrude`, `compression` (`"none"\|"astc"\|"etc2"`), `stream_pages` (`[page_idx, ...]`), `fonts`, `audio_slots` |
| `custom_shader` | *(none)* | Optional custom material shader hook: `{ "frag": "shaders/custom.frag", "gles3_frag": "shaders/custom.gles3.frag" }` used by `CMD_CUSTOM_BASE..+3` (`custom_cmd`) |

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
| `blood2d.math` (`math.blood`) | `Vec2` (`length`, `normalize`), `Rect`, `Color`, `PI`/`TWO_PI`/`HALF_PI`, `clamp_f32`, `min_f32`, `max_f32`, `abs_f32`, `lerp_f32`, `sqrt_f32`, `sin_f32`, `cos_f32`, `atan2_f32`, `Rng` (`new`, `next_u32`, `next_range`, `next_f32`, `shuffle_u8`) |
| `blood2d.math` (`camera.blood`) | `FitMode` (`Contain`/`Cover`/`Stretch`), `SafeInsets`, `Viewport`, `Camera2D` (pan, zoom, bounds, deterministic shake, screen ↔ virtual ↔ world transforms) |
| `blood2d.collision` | `Circle`, `rect_overlaps`, `circle_overlaps`, `rect_circle_overlaps` |
| `blood2d.tile` (`tile.blood`) | Zero-allocation grid helpers: `MAX_BFS_CELLS` (`529`), `tile_at`, `is_solid`, `move_with_slide` (doorway corner-slip), `has_los_wide`, `has_los`, `reveal_fog`, `fill_bfs_dist`, `bfs_next_dir` |
| `blood2d.input` (`input.blood`) | `TouchAction`, `TouchTracker` (4 pointers), `PointerState` |
| `blood2d.input` (`gesture.blood`) | `GestureKind`, `GestureEvent`, `GestureDetector` (`Tap`, `Drag`, 4-way `Swipe`) |
| `blood2d.input` (`stick.blood`) | `VirtualStick` (floating/fixed analog thumbstick with deadzone, radius clamp, pointer isolation, `apply_in_bounds`, `knob_pos`) |
| `blood2d.scene` | `SceneKind`, `SceneStack` (depth `8`), `Transition` (two-phase screen fade) |
| `blood2d.core` (`core.blood`) | `clamp_dt`, `FrameSnapshot` (`96` B ABI v11 telemetry + batched audio state) |
| `blood2d.core` (`util.blood`) | `ease` (`EASE_*`), `Timer` (one-shot/repeating), `Tween`, `screen_fade_cmd` |
| `blood2d.core` (`save.blood`) | `SaveStore` (versioned `B2DS` binary key-value store, `32` FNV-1a entries, `encode_bytes` / `decode_bytes`) |
| `blood2d.audio` | `SFX_*` flags, `MUSIC_CMD_*`, `AudioState` (master/music/SFX volume, mute, music transport, event drain) |
| `blood2d.animation` | `LoopMode`, `Clip`, `AnimPlayer` (one-shot frame event detection) |
| `blood2d.assets` | `AssetTable` (`64` entries, `256` `FrameInfo`, `48` `AssetTag`, `4` `FontMetrics`, `tag_clip`), `AseInfo`, pure-Blood Aseprite decoder (`parse_aseprite`), `ShelfPacker` |
| `blood2d.graphics` (`graphics.blood`) | `MAX_DRAW_CMDS` (`2048`), `DrawCmd` (`72` B), `quad_cmd`, `quad_cmd_rotated`, `sprite_cmd`, `sprite_frame_cmd_ex`, `sdf_cmd`, `clip_push_cmd`, `clip_reset_cmd` |
| `blood2d.graphics` (`shapes.blood`) | `line_cmd`, `rect_outline_cmds`, `progress_bar_cmds`, `crosshair_cmds`, `circle_outline_cmds` |
| `blood2d.graphics` (`scroll.blood`) | `ScrollView` (vertical scissor-clipped scroll container with drag-vs-tap threshold, `consume_tap_item`, `is_visible`, `scrollbar_cmds`) |
| `blood2d.graphics` (`font.blood`, `text.blood`, `layout.blood`) | `BitmapFont` (`from_assets`, `ascii_grid`, `sdf_ascii_grid`, proportional advances, auto SDF-centered `draw_centered` & `draw_u32_centered`, `draw_wrapped`, `draw_shadowed`, `draw_u32`), built-in 5×7 HUD text, `button_pressed`, `hit_button` |

## Offline Asset Packer (`tools/pack-assets.py`)

Run `blood2d assets <game>` (also invoked automatically by `blood2d build`). Writes:
- `manifest.json` (`version: 1`): deterministic GPU slots, pages, trimmed/rotated frames, Aseprite `tags`/`layers`, font metrics, and audio slots.
- `atlas_<n>.png`: power-of-two RGBA8 pages (`nearest` sprites separated from `linear` `*_sdf.png` fonts).
- `fonts/<name>.font.json`: exported proportional glyph metrics.
- Audio files copied under their relative paths (`sfx/` = SFX, `music/` = looping music).

## Host Save Persistence (ABI v12)

Export `game_save_load` and `game_save_export` (backed by `SaveStore.decode_bytes` / `encode_bytes`). The Android host loads `filesDir/blood2d_save.bin` on startup and writes it atomically on pause/shutdown (max `396` B).

## Optional Compressed Textures & Multi-Page Streaming

- Set `"assets": { "compression": "astc" | "etc2" }` in `info.json` to emit KTX1 compressed atlas pages (when `astcenc` / `etc2comp` / `etcpak` is on `PATH`) with automatic PNG fallback when unsupported by the GPU or encoder.
- List deferred page indices in `"assets": { "stream_pages": [2] }` so `AssetScanner` skips them at launch; call `AssetScanner.ensurePageLoaded(assets, renderer, slot)` / `unloadPage(renderer, slot)` to stream pages on demand.

## Optional Custom Shader / Material Hook

Add `"custom_shader": { "frag": "shaders/custom.frag", "gles3_frag": "shaders/custom.gles3.frag" }` to `info.json` and draw with `blood2d.graphics.custom_cmd(material_id, tex_id, rect, uv, tint, rotation, flags)` (`material_id` in `0..3`, `kind = CMD_CUSTOM_BASE + material_id`). `pc.uMode` / `uMode` receives `float(material_id)`. Vulkan compiles the fragment shader via `glslc` into `kCustomFragSpv` (secondary `VkPipeline`); GLES 3.0 compiles `assets/shaders/custom.gles3.frag` if staged. When omitted, zero extra pipeline or shader bytes are bundled.

## Draw Command Budget & Culling

The native host accepts up to **`blood2d.graphics.MAX_DRAW_CMDS` (`2048`)** commands per frame (`kMaxDrawCmds` in `game_jni.cpp`); extra commands are silently truncated.
- **Cull tiles to the camera viewport** (`camera.x ± visible_w * 0.5 + tile_sz`) instead of iterating the entire grid.
- **Optimize minimaps** by drawing only explored **wall** quads over a single dark background rect (cuts minimap commands ~50% on `23×23` maps).
- **Cull scroll lists** with `ScrollView.is_visible(content_y, item_h)` before emitting commands inside `clip_push_cmd` / `clip_reset_cmd`.

## Multi-File Game Structure

All files inside a game package share the same `namespace <pkg>` automatically, so larger games stay readable when split by concern (used in the standalone BloodWave showcase):

| File | Responsibility |
| --- | --- |
| `types.blood` | Constants, `@repr(C)` structs, `GameState`, `extern service StateSlot` / `AssetSlot`, lookup helpers |
| `maps.blood` | Level layouts & grid wrappers (split large late-game maps into `maps_hi.blood` if needed) |
| `sim.blood` | `sim_init`, `sim_update`, `sim_touch`, entity AI, physics, progression, save sync |
| `render.blood` | UI rect helpers, scene overlays, camera-culled world rendering, HUD, `build_draw_commands` |
| `game.blood` | Thin `@export` ABI entrypoints (`game_init`, `game_update`, `game_render_commands`, …) and unit tests |

## Common Gotchas & Randomness Tips

- **`[u8]` vs `str` branch typing:** Mixing a byte-slice helper and a string literal in one `if` expression (`if flag { get_label() } else { "READY" }`) fails type checking with `expected [u8], found str`. Annotate the binding explicitly:
  ```blood
  let label: [u8] = if flag { get_label() } else { "READY" }
  ```
- **Avoid modulo-bias & option starvation in random picks:** Never derive multiple distinct choices using small modular offsets like `(a + 1 + rng % 3) % 7` — when `a` is pinned (e.g. prioritizing speed), items at indices like `4` (`HEAL`) can become mathematically unreachable. Shuffle a small pool with **`blood2d.math.Rng.shuffle_u8`** instead:
  ```blood
  let pool: [u8; 7] = [0u8, 1u8, 2u8, 3u8, 4u8, 5u8, 6u8]
  rng.shuffle_u8(mut pool[..])
  // Take pool[0], pool[1], pool[2] — guaranteed distinct and unbiased.
  ```
- **Keep negative offsets out of `for` ranges:** Blood `for` ranges are unsigned (`u64`), so loop `0..(2 * r + 1)` and subtract `r` with `.to_i32()`.
