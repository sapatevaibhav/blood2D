# Security Policy

## Pre-alpha notice

Blood2D and the [Blood](https://github.com/anomalyco/blood) compiler (`v0.0.28`) are both **early pre-alpha**. Do not ship security-critical production workloads on this stack yet.

## Reporting a vulnerability

Please do **not** open a public issue for security vulnerabilities (for example, memory safety bugs in the C++ JNI bridge, Vulkan backend, `AAudio` WAV parser, or Blood Aseprite parser).

Instead, report issues privately via GitHub Security Advisories on this repository with:

1. A minimal reproduction (input file, Blood snippet, or device steps).
2. The Blood version, Android version, and device/GPU model.
3. Relevant crash logs or `blood_last_trap_msg()` output.

## Scope notes

- Blood's `@export` C ABI functions return `0` on trap; the JNI bridge always checks `blood_last_trap_code()` on the same thread.
- Game assets (`.ase`/`.aseprite`, `.wav`, images) are parsed locally in-process. Treat untrusted third-party assets carefully until fuzzing coverage is added.

## Static scanner notes (intentional findings)

The core `blood2d/` library contains **zero** `std.Unsafe` blocks. The remaining findings flagged by `blood-scanner` are intentional requirements of an Android `cdylib` framework and reproducible Gradle builds:

| Rule | Scope | Reason |
| --- | --- | --- |
| `UNSAFE_CODE` | `examples/*/game.blood` (`load_state`, `store_state`, `load_assets`, `store_assets`, `@export` shims) | Reads/writes the two fixed-size 16-byte-aligned C storage slots (`blood2d_state_slot`, `blood2d_asset_slot`, `16,384` B each) across the single-threaded Android C ABI boundary. |
| `FFI_SELF` | `blood2d/package.blood`, `examples/*/package.blood` | `blood2d/csrc/game_slot.c` defines the two zero-initialized static buffers (no game logic). Examples declare their exported `game_*` C ABI symbols for the Kotlin/C++ JNI bridge. |
| `FFI_DEP` | `examples/*/package.blood` | Grants `allow_ffi: true` solely to the local `blood2d` workspace member. |
| `NATIVE_BINARY_COMMITTED` | `runtime/android/gradle/wrapper/gradle-wrapper.jar` | Standard Gradle `8.14.5` wrapper JAR committed for reproducible builds and CI (`SHA-256: 7d3a4ac4de1c32b59bc6a4eb8ecb8e612ccd0cf1ae1e99f66902da64df296172`). |
