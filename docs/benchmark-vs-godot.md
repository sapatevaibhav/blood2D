# Blood2D vs Godot 4.8 (Android ARM64 Benchmark)

Measured on the exact same physical device, sprite (`hero_strip.png`, `2`-frame `16×16` horizontal strip), viewport (`1272×2772` @ 120 Hz), clear color (`#0F1115`), deterministic ping-pong animation, and **Vulkan** backend (`arm64-v8a` only, signed with the Android debug keystore for side-by-side local installation).

- **Device:** OnePlus CPH2793 — Android 16 (SDK 36), `Adreno (TM) 825`, Vulkan 1.3, `1272×2772` @ 120 Hz
- **Blood2D:** `examples/moving-hero --sprites 1000` (Blood `0.0.22`, ABI v7, Vulkan 1.1+ `MAILBOX`, Release `--release`)
- **Godot:** `4.8.stable` Mobile renderer (Vulkan 1.3 Forward Mobile), `1,000` `Sprite2D` nodes driven by GDScript `_process(delta)`, `arm64-v8a` Release export (`import_etc2_astc=true`)

## Results (Release vs Release, `1,000` animated sprites)

| Metric | Blood2D (Release) | Godot 4.8 (Release) | Comparison |
| --- | --- | --- | --- |
| **APK size (`arm64-v8a`)** | **`2.32 MiB`** (`2,430,816 B`) | `24.67 MiB` (`25,866,482 B`) | **10.6× smaller** (`90.6%` less) |
| **Debug APK (`arm64-v8a`)** | **`2.65 MiB`** (`2,783,785 B`) | `26.18 MiB` (`27,448,017 B`) | **9.9× smaller** (`89.9%` less) |
| **Release AAB (`arm64-v8a`)** | **`798 KiB`** (`816,919 B`) | — | (not exported) |
| **Cold launch (`am start -S -W`)** | `300 / 359 / 474 ms` (median `359 ms`) | `338 / 493 / 1013 ms` (median `493 ms`, launcher splash) | `GodotBench READY`: **`1,140 ms`** from `START`\* |
| **Steady-state FPS (120 Hz cap)** | `120.4–120.7 FPS` (`8.29–8.30 ms`) | `120.0–120.7 FPS` (`8.29–8.33 ms`) | **Tie** (both hit display cap) |
| **Draw calls** | `1` | `1` | **Tie** |
| **CPU frame work** | `submitAvgMs = 1.29–2.19 ms`\*\* | `procAvgMs = 2.14–2.47 ms`\*\* | Lower end-to-end CPU budget |
| **Vulkan CPU record+submit** | `0.42–0.66 ms` (`vkRecordMs`) | not exposed | — |
| **Vulkan GPU render pass** | `0.92–0.95 ms` (`vkGpuMs`) | not exposed | — |
| **`TOTAL PSS` (`meminfo`)** | **`103,838 KB` (`101.4 MiB`)** | `267,350 KB` (`261.1 MiB`) | **61.2% less RAM** (`2.57×` lower) |
| `Native Heap` | **`9,232 KB` (`9.0 MiB`)** | `137,236 KB` (`134.0 MiB`) | **93.3% smaller** (`14.9×`) |
| `Java Heap` | **`2,076 KB` (`2.0 MiB`)** | `8,540 KB` (`8.3 MiB`) | **75.7% smaller** (`4.1×`) |
| `Code` | **`20,392 KB` (`19.9 MiB`)** | `46,536 KB` (`45.4 MiB`) | **56.2% smaller** (`2.3×`) |
| `Graphics` | `64,448 KB` (`62.9 MiB`) | **`51,106 KB` (`49.9 MiB`)** | **Godot uses 13.0 MiB less** (`6`-image `MAILBOX` swapchain in Blood2D) |
| `TOTAL RSS` | `195,652 KB` (`191.1 MiB`) | `373,686 KB` (`364.9 MiB`) | **47.6% lower** |

*\*For Godot 4.8, `ActivityTaskManager: Displayed` fired `+338 ms` after `START` (`20:38:42.488` → `20:38:42.823`), while Vulkan initialization + `_ready()` finished at `20:38:43.628` (**`1,140 ms`** total). Blood2D's `MainActivity` draws directly without a separate trampoline activity; `TotalTime` on the 3 Release launches was `474 / 359 / 300 ms`.*

*\*\*Scope difference — do not compare blindly:* Blood2D's `submitAvgMs` (`1.29–2.19 ms`) measures the **entire** frame step (Kotlin loop + JNI + Blood simulation + building `1,000` `DrawCmd`s + Vulkan record + submit + present). Godot's `procAvgMs` (`2.14–2.47 ms`) measures **GDScript `_process()` only**, before Godot's C++ `RenderingServer` sync/record/submit.

## Honest caveats

1. **Why Blood2D is much smaller & lighter:** Godot 4.8 ships a complete 2D+3D engine, editor runtime, GDScript VM, physics engines, UI framework, audio buses, and ICU data (`icudt`). Blood2D (`0.1.0-alpha`) is a minimal code-first 2D framework with far fewer features.
2. **FPS is NOT "faster" in this test:** On an Adreno 825 at 120 Hz, both engines lock to `120 FPS` with `1,000` sprites in `1` draw call. Blood2D's advantage here is **lower CPU cost, lower RAM, smaller APK, and faster startup** — not higher FPS at a display-capped workload.
3. **Where Godot won:** Godot used **`13.0 MiB` less Graphics PSS** (`51,106 KB` vs `64,448 KB`), because Blood2D's `MAILBOX` swapchain allocates `6` full-resolution (`1272×2772`) images on Adreno 825.
4. **GDScript `Sprite2D` vs `MultiMeshInstance2D`:** Godot was benchmarked using idiomatic `Sprite2D` nodes updated in GDScript; using `MultiMeshInstance2D` or C++ GDExtension could lower Godot's CPU `_process()` time.
5. **Single device:** Numbers come from one flagship Qualcomm phone (`Adreno 825`, Android 16). Non-Adreno and low-end devices are not yet benchmarked.
6. **Device mode & HUD parity:** Godot was placed inside OnePlus **Game Space** (which can boost clocks / lock 120 Hz), while Blood2D was not; and `godot-bench` printed stats to logcat without an on-screen `Label` overlay or tap-to-reverse `_input()` handler (Blood2D had both active). Neither changes the APK size or `Native Heap` gap materially, though re-running with matched Game Space settings, HUD text, and touch handling would tighten the comparison.
7. **Category difference:** Godot is a **comparison anchor**, not Blood2D's direct peer. Blood2D's closer code-first 2D competitors are **raylib**, **Macroquad**, **LÖVE**, **Ebitengine**, and **libGDX** (not editor-first 2D+3D engines like Godot or Unity).
