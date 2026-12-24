# Blood2D
## Android-First, Code-First 2D Game Framework for Blood

**Tagline:** Fast, code-first 2D Android game development powered by Blood.

**Project name:** Blood2D
**Language:** Blood (game logic, framework core)
**Initial platform:** Android ARM64 (`aarch64-unknown-linux-android28`, API 28+)
**Toolchain baseline:** Blood `v0.0.22` (pinned; pre-alpha, breaking changes expected before 1.0)
**License:** MIT

> **Pivot note:** The previous Mobbl native-UI-framework concept was dropped after discovering [erkamyaman/blood-native](https://github.com/erkamyaman/blood-native) already covers that space. This repository now focuses strictly on **Blood2D** — a mobile-first, code-first 2D game framework written primarily in Blood with a thin native Android host.

---

# 1. Product Definition

Blood2D is a code-first 2D game framework for writing Android games in Blood.

It is **not**:

- A visual game editor (no Godot/Unity-style GUI editor).
- A game engine with its own scripting language.
- A 3D engine.
- A wrapper around Unity, Godot, or another engine.

Its initial purpose is to make small 2D games straightforward to write, iterate on, and package for Android using Blood — eventually supporting fast imports of all common image formats (PNG, JPEG, WebP, BMP, etc.) and 2D sprite/animation assets such as Aseprite (`.ase` / `.aseprite`) files.

## Engineering discipline

Do not assume Blood's Android target or GPU packages are mobile-ready just because they exist in the repository:

- `android-arm64` (`aarch64-unknown-linux-android28`) is listed in Blood's `docs/targets.md` as **cross-compile** (NDK API 28+, `exe`/`cdylib`/`dylib`/`ir`, no `staticlib`), **not tested in CI**.
- Blood's existing `pkg/ui` is a GPU-backed native-window UI library, not automatically a mobile game renderer.
- Blood `v0.0.22` is pre-alpha; pin an exact compiler release or commit rather than tracking `dev`.
- Verify compiler, C ABI, JNI loading, and graphics path first; adjust the architecture if any foundation fails.

---

# 2. Architecture

```text
Game written in Blood
  Game state · Rules · Scenes · Input handling · Animation
        |
        v
Versioned C ABI (generated header from Blood — no hand-maintained duplicate)
        |
        v
Blood2D runtime (Blood)
  Game loop · Math · Collision · Render commands · Asset metadata
        |
        v
Thin C/C++ JNI bridge
  Call Blood exports safely · Check blood_last_trap_code()
        |
        v
Android host (Kotlin)
  Activity · Lifecycle · Touch · Surface · Permissions
        |
        v
Graphics backend (swappable interface)
  Initial prototype: OpenGL ES 3.0
  Long-term evaluation: Vulkan (Android's primary low-level GPU API)
        |
        v
Android device
  Installable APK · Native GPU rendering · Touchscreen
```

## Responsibility separation

| Layer | Responsibility |
| --- | --- |
| Blood | Game logic, state, simulation, input processing |
| Blood2D core | Game loop, math, scenes, collision, asset metadata, render data |
| Kotlin | Android Activity, lifecycle, permissions, touch, and surface |
| C/C++ JNI bridge | Call Blood exports safely using the generated C header |
| Graphics backend | Execute drawing operations (textures, sprites, batching) on the GPU |
| Gradle | Build and package APK |

Blood owns the game; Android owns the device integration.

## Graphics API decision

- Android designates **Vulkan** as its primary low-level graphics API. **OpenGL ES** remains supported but is no longer under active feature development.
- For the initial prototype (P2–P4), use **OpenGL ES 3.0** via `GLSurfaceView` to keep the rendering proof small and clear.
- Keep rendering behind a backend interface so Vulkan can be evaluated cleanly before committing to the long-term backend.

---

# 3. Eventual Developer API Direction

Illustrative design (not yet verified or implemented; final syntax will match pinned Blood `v0.0.22+` conventions):

```blood
namespace my_game

struct Game {
    player_x: f32
    player_y: f32
    velocity: f32
}

fn update(mut game: Game, dt: f32) {
    game.player_x += game.velocity * dt
}

fn render(game: Game, mut canvas: blood2d.Canvas) {
    canvas.clear(blood2d.Color.black())
    canvas.sprite("player", game.player_x, game.player_y)
}
```

Planned module scope (incremental — do not build all of this before P0–P4 succeed):

| Module | Features |
| --- | --- |
| `math` | Vector2, Rect, Color, transforms |
| `graphics` | Sprite, Texture, Camera, shapes, batching |
| `input` | Touch, gestures, pointer IDs |
| `animation` | Sprite sheets, animation clips |
| `audio` | Sound effects, music, volume |
| `scene` | Scene lifecycle and transitions |
| `collision` | AABB, circles, collision queries |
| `assets` | Image imports (PNG/JPEG/WebP/etc.) and 2D sprite sources (e.g., Aseprite `.ase`/`.aseprite`) |

---

# 4. C ABI Design

Keep the initial boundary tiny, fixed-layout, and explicit. Generate the C header directly from Blood (`--emit-header`) rather than maintaining a duplicate header by hand.

Proposed exports for the moving-square POC (P3):

```c
uint32_t game_abi_version(void);
int32_t  game_init(uint32_t width, uint32_t height);
void     game_update(float delta_seconds);
void     game_touch(int32_t action, int32_t pointer_id, float x, float y);
void     game_snapshot(GameSnapshot* out);
void     game_pause(void);
void     game_resume(void);
void     game_shutdown(void);
```

Rules:

- Use fixed-width numeric types and `@repr(C)` structs (`GameSnapshot`).
- No managed strings or complex Blood objects across the ABI.
- Explicit memory ownership and ABI versioning.
- Serialize Blood calls on one runtime thread initially (`blood_thread_enter()` / `blood_thread_leave()`).
- Check `blood_last_trap_code()` immediately on the same thread after native `cdylib` calls.
- Keep Android UI mutations on the Android main thread.
- Avoid one JNI call per game object — move to batched render commands once past the POC.

---

# 5. First Proof of Concept & Development Order

The first deliverable is deliberately boring: a dark screen with a single colored square that moves horizontally, bounces at the screen edges, and reverses direction on touch — with position and velocity owned by Blood.

| Phase | Goal | Acceptance Criteria |
| --- | --- | --- |
| **P0** | Blood compiler & Android `.so` proof | Minimal Blood package exporting a function returning `42` compiles with `--target android-arm64 --emit cdylib --emit-header generated/game.h -o libblood_game.so`; verified as an AArch64 ELF shared library with expected exported symbols and dependencies. |
| **P1** | Android loading & JNI proof | Minimal Kotlin Android app packages `libblood_game.so` in `jniLibs/arm64-v8a/`, links a thin C/C++ JNI bridge against the generated header, calls the exported Blood function, and displays `42` on screen. |
| **P2** | GPU rendering | Add `GLSurfaceView` with an OpenGL ES 3.0 renderer behind a clean renderer interface and render one colored square independently of game logic. |
| **P3** | Blood-controlled movement | Export `game_abi_version`, `game_init`, `game_update`, `game_touch`, `game_snapshot`, `game_pause`, `game_resume`, `game_shutdown`; Blood drives square position and direction, touch reverses direction. |
| **P4** | Physical device validation | Install on a real ARM64 Android device; verify continuous animation, touch input, pause/resume, surface recreation, frame time (targeting 60 FPS), and memory usage. |
| **P5** | Framework extraction | Extract reusable `blood2d/` modules (`math`, `core`, `graphics`, `input`, `scene`, asset pipeline including image & Aseprite imports) from the working prototype. |

---

# 6. Planned Repository Structure

Start simple — single repository, no premature multi-package sprawl:

```text
mobbl/  (Blood2D)
├── blood2d/            # P5+: math, core, graphics, input, scene, assets
├── runtime/android/    # P1+: Kotlin host, JNI bridge, GLES 3.0 renderer
├── examples/
│   └── moving-square/  # P0–P4 proof of concept
├── generated/          # Generated C header from `blood build --emit-header`
├── tools/
├── tests/
├── docs/
├── package.blood
├── idea.md
└── README.md
```

---

# 7. Explicit Non-Goals (First Release)

- Visual editor
- 3D rendering
- ECS (later)
- Full physics engine (later)
- Vulkan backend (evaluate after initial GLES 3.0 renderer)
- iOS support
- Desktop support
- Asset marketplace
- Hot reload (later)

---

# 8. Key Technical Risks

1. **Blood Android runtime:** `android-arm64` is cross-compile only (no CI verification); linking against Bionic and executing on a real ARM64 device must be proven.
2. **Graphics integration:** Do not depend on `pkg/ui` until its mobile suitability is verified; keep the Android renderer behind a backend interface.
3. **Toolchain maturity:** Blood `v0.0.22` is pre-alpha with breaking changes expected before 1.0; pin the compiler version.
4. **Device requirements:** API 28+, `arm64-v8a` only initially, and check ELF `LOAD` segment alignment (16 KB page compatibility on Android 15+ devices).

---

# 9. References

- Blood build targets: https://github.com/anomalyco/blood/blob/dev/docs/targets.md
- Blood FFI & C ABI guide: https://github.com/anomalyco/blood/blob/dev/docs/guide/ffi.md
- Android Vulkan overview: https://developer.android.com/games/develop/vulkan/overview
- Android NDK: https://developer.android.com/ndk
- Existing native UI project (reason for pivot): https://github.com/erkamyaman/blood-native
