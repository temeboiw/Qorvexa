# Qorvexa

Qorvexa is a code-driven, cross-platform game engine written in C++23.

## Target platforms

- Windows
- Linux
- Android

## Planned graphics backends

- Vulkan
- WebGPU

## Scripting

Qubic is the planned custom, statically typed scripting language.
It will use C++-inspired syntax and ahead-of-time native compilation.

## Project principles

- Modular engine architecture.
- No dedicated visual editor.
- Engine systems are developed incrementally.
- Core engine code is written in C++23.

## Current development status

### Core V1

- [x] Engine lifecycle: initialize, tick and shutdown.
- [x] Engine state tracking.
- [x] Basic application configuration.
- [x] Core logging.
- [x] Continuous application loop.
- [x] Keyboard shutdown using Q.

### Core V2 — Time System

- [x] Dedicated time module using a monotonic clock.
- [x] Delta time measurement.
- [x] Total application runtime.
- [x] Frame counter.
- [x] Frames-per-second sampling.
- [x] Engine accessors for timing information.
- [x] Average FPS reported at shutdown.

### Performance test

- [x] Unlimited-FPS loop with frame pacing disabled.
- [x] Frame count and average FPS reported at shutdown.

### Not implemented yet

- Platform and window management.
- Input system.
- Graphics backends.
- Rendering.
- Physics and audio.
- Qubic compiler.

## Build

Requirements:

- CMake 3.20 or newer.
- A C++23-compatible compiler.

Configure and build:

```bash
cmake -S . -B build
cmake --build build -j
```

Run on Linux:

```bash
./build/Qorvexa
```

Press `Q` to shut down the application. The current performance test runs without a frame-rate cap.
