# BloodWave

A portrait, one-thumb **maze dungeon survivors** game built with **Blood2D** (`Blood 0.0.26`, **C ABI v12**).

**Source repo:** [github.com/sapatevaibhav/bloodwave](https://github.com/sapatevaibhav/bloodwave)

> This folder is a showcase link — the full standalone project (vendoring `vendor/blood2d/`) lives in its own repository above.

<p align="center">
  <video src="gameplay-demo.mp4" autoplay loop muted playsinline controls width="280">
    <a href="gameplay-demo.mp4">Watch BloodWave gameplay video (MP4)</a>
  </video>
</p>

<p align="center"><sub>Captured on a <b>OnePlus CPH2793</b> (Android 16, Adreno 825, 1272×2772 @ 120 Hz, Vulkan) · <a href="gameplay-demo.mp4">gameplay-demo.mp4</a> (431 KB, 60 FPS).</sub></p>

## What it showcases

- **10 handcrafted dungeon maze floors** — floors 1–4 (`17×17`), floor 5 (`21×21`, Giant Archer Boss), and floors 6–10 (`23×23`, Giant Mage Boss) with a scissor-clipped scrollable floor selector
- **Fog-of-war maze, minimap & BFS AI** — line-of-sight checks, doorway corner-sliding, floor-gated ranged/melee enemies, and solid player–enemy physics
- **Auto-aim combat & upgrades** — crimson bolt volleys, up to 6 orbiting Blood Blades, difficulty-scaled XP gems, and a Fisher-Yates shuffled 3-card level-up picker
- **One-hand portrait controls** — floating virtual thumbstick + cooldown-filled dash button
- **Native Blood2D stack** — modular multi-file Blood layout (`types`, `maps`, `maps_hi`, `sim`, `render`, `game`), `.aseprite` sprites, SDF text, looping `AAudio` soundtrack + SFX, and `SaveStore` persistence

## Build & run

```sh
git clone https://github.com/sapatevaibhav/bloodwave.git
cd bloodwave
blood check && blood test

# From the Blood2D repo (with an arm64 Android device connected)
./tools/blood2d run ../bloodwave
./tools/blood2d build ../bloodwave --renderer vulkan --release --aab
```
