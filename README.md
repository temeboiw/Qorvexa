# Qorvexa

Qorvexa is a code-driven, cross-platform game engine written in C++23.

## Target platforms

- Windows
- Linux
- Android (native window backend planned)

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

### Core V1 — Engine lifecycle

- [x] Engine initialization, ticking and shutdown.
- [x] Engine state tracking.
- [x] Application configuration.
- [x] Core logging.
- [x] Continuous application loop.

### Core V2 — Time System

- [x] Dedicated monotonic time module.
- [x] Delta time measurement.
- [x] Total application runtime.
- [x] Frame counter.
- [x] FPS sampling.
- [x] Average FPS reported at shutdown.

### Performance test

- [x] Unlimited-FPS loop with frame pacing disabled.
- [x] Frame count and average FPS reported at shutdown.

### Core V3 — Native Window System

- [x] Native Linux window using X11.
- [x] Native Windows window using Win32.
- [x] Configurable title and initial dimensions.
- [x] Window close event handling.
- [x] Q and Escape keyboard shutdown.
- [x] Window resize tracking.
- [x] Window presentation integrated with the engine loop.
- [x] Basic visible window content for platform verification.
- [ ] Android native window backend.
- [ ] Dedicated input system.
- [ ] Vulkan and WebGPU rendering backends.

## Build requirements

All platforms:

- CMake 3.20 or newer.
- A C++23-compatible compiler.

Linux additionally:

- X11 development headers and libraries.

Ubuntu/Debian dependency installation:

```bash
sudo apt update
sudo apt install -y build-essential cmake libx11-dev
```

Configure and build:

```bash
cmake -S . -B build
cmake --build build -j
```

Run on Linux:

```bash
./build/Qorvexa
```

The native window can be closed using its window-manager close button, Q, or Escape.
