# Vulkan Backend Evaluation (Android 15 & 16 Hardware)

Both **OpenGL ES 3.0** (`Gles3Renderer.kt`) and **Vulkan 1.1+** (`vulkan_backend.cpp` + `VulkanRenderer.kt` with offline SPIR-V shaders compiled via NDK `glslc`) implement the same `RendererBackend` interface and were tested on two physical `arm64-v8a` phones:

- **OnePlus CPH2793** — Android 16 (SDK 36), `Adreno (TM) 825`, Vulkan 1.3, `1272×2772` @ 120 Hz
- **vivo V2247** — Android 15 (SDK 35), `Adreno (TM) 610`, Vulkan 1.1, `1080×2388` @ 60 Hz

## 1. OnePlus CPH2793 (`Adreno 825`, Android 16, 120 Hz)

### Hero scene (`10` commands, `2` draw calls, Blood-decoded `hero.aseprite`)

| Metric | GLES 3.0 | Vulkan 1.1 (`FIFO`) | Vulkan 1.1 (`MAILBOX` + latency fix) |
| --- | --- | --- | --- |
| Cold launch | `354 ms` | `394–457 ms` | `625 ms` (debug) |
| Steady FPS | `120.4–120.9` | `120.0–121.2` | `120.3–120.5` |
| `vkAcquireMs` | N/A | `5.87–7.05 ms` | **`0.10–0.15 ms`** |
| `vkRecordMs` | N/A | `0.77–1.28 ms` | **`0.34–0.57 ms`** |
| Touch → Blood (`lagMs`) | — | queued behind backlog | **`4–7 ms`** steady state (`25 ms` first wake tap) |
| `AAudio` buffer | — | `8.0 ms` (`LOW_LATENCY`, `48 kHz`) | `8.0 ms` (`LOW_LATENCY`, `48 kHz`) |

### 1,000-sprite stress scene (`1` batched draw call)

| Metric | GLES 3.0 | Vulkan 1.1 |
| --- | --- | --- |
| Cold launch | `311 ms` | `337 ms` (ABI v7: `599 ms`) |
| Steady FPS | `117.2–120.6` | `119.9–121.0` |
| Avg frame delta | `8.29–8.53 ms` | `8.27–8.34 ms` |
| CPU record+submit | `0.35–1.67 ms` | **`0.34–0.95 ms`** (`vkRecordMs`) |
| GPU render pass (`vkGpuMs`) | N/A | **`0.92–1.15 ms`** (`period=52.08 ns`, `48-bit`) |
| Total PSS (`meminfo`) | **`115,820 KB`** | `122,870 KB` (`images=6` swapchain) |
| Graphics PSS (`meminfo`) | **`58,660 KB`** | `64,444 KB` |

### `gem-catcher` Menu (`400` commands, `3` draw calls, `64×64` atlas)

- **`vkAcquireMs`:** `0.07–0.12 ms`
- **`vkRecordMs`:** `0.47–0.75 ms`
- **`vkGpuMs`:** **`0.17–0.19 ms`** (~2.2% of the `8.33 ms` 120 Hz budget)

## 2. vivo V2247 (`Adreno 610`, Android 15, 60 Hz)

| Metric (1,000 sprites, `1` draw) | GLES 3.0 | Vulkan 1.1 (pre-`MAILBOX` snapshot) |
| --- | --- | --- |
| Cold launch | `1,095 ms` | `991 ms` (hero: `1,502 ms`) |
| Steady FPS | **`59.6–60.7`** (`16.49–16.77 ms`) | **`59.8–60.4`** (`16.56–16.72 ms`) |
| CPU work | `submitAvgMs = 14.18–15.46 ms`\* | **`vkRecordMs = 0.58–0.78 ms`** |
| Total PSS (`meminfo`) | **`124,797 KB`** | `135,090 KB` (`images=5` swapchain) |
| Graphics PSS | **`76,012 KB`** | `84,124 KB` |
| `AAudio` | `40.0 ms` (`perf=NORMAL`, `48 kHz`) | `40.0 ms` (`perf=NORMAL`, `48 kHz`) |
| Surface recreation | — | Verified (`surfaces=2`, state preserved) |

*\*On the Adreno 610, GLES 3.0 spent ~14–15 ms inside `onDrawFrame` (driver backpressure/staging), while still holding locked 60 FPS.*

## Key observations & recommendation

1. **Both backends work cleanly** across Android 15 and 16 on flagship and budget Adreno GPUs with zero crashes or Blood traps.
2. **Vulkan is the right default** (`"renderer": "vulkan"` in `info.json`) for Android API 28+ devices: sub-millisecond CPU record+submit (`0.34–0.95 ms` even at 1,000 sprites), offline SPIR-V shaders via `glslc`, and `MAILBOX` low-latency presentation where supported.
3. **GLES 3.0 remains valuable** as a compile-time fallback (`"renderer": "gles3"` or `"auto"`), using ~7–10 MB less Graphics PSS at 1,000 sprites on both devices because Vulkan swapchains allocate `5–6` images on Adreno.
4. **`AAudio` degrades gracefully:** granted `8.0 ms` `LOW_LATENCY` on OnePlus CPH2793 and fell back cleanly to `40.0 ms` `NORMAL` on vivo V2247.
5. **Still untested:** non-Adreno GPUs (Mali, PowerVR, Xclipse) and release-mode APK profiling. Active `VK_LAYER_KHRONOS_validation` (`1.4.370.0`, via `blood2d validate`) completed with **0 errors / 0 warnings** on the OnePlus CPH2793 (`Adreno 825`): `gem-catcher` menu (`73` cmds, `3` draws), `moving-hero` at `1,000` sprites (`1` draw), plus surface destruction/recreation and display resize. The run caught and fixed a swapchain present-semaphore reuse hazard by switching to one presentation semaphore per acquired swapchain image.
