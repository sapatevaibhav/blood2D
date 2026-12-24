# Security Policy

## Pre-alpha notice

Blood2D and the [Blood](https://github.com/anomalyco/blood) compiler (`v0.0.22`) are both **early pre-alpha**. Do not ship security-critical production workloads on this stack yet.

## Reporting a vulnerability

Please do **not** open a public issue for security vulnerabilities (for example, memory safety bugs in the C++ JNI bridge, Vulkan backend, `AAudio` WAV parser, or Blood Aseprite parser).

Instead, report issues privately via GitHub Security Advisories on this repository with:

1. A minimal reproduction (input file, Blood snippet, or device steps).
2. The Blood version, Android version, and device/GPU model.
3. Relevant crash logs or `blood_last_trap_msg()` output.

## Scope notes

- Blood's `@export` C ABI functions return `0` on trap; the JNI bridge always checks `blood_last_trap_code()` on the same thread.
- Game assets (`.ase`/`.aseprite`, `.wav`, images) are parsed locally in-process. Treat untrusted third-party assets carefully until fuzzing coverage is added.
