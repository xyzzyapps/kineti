# Technical Specification (`SPEC.md`)

This document describes the architecture, build systems, engine subsystems, included example game, and engineering conventions of the **Kineti** game engine.

---

## 1. Kineti Engine Overview

**Kineti** is a modular C11/C++17 2D/3D game engine compiled cleanly across native desktop and browser targets:
- **Native Desktop:** **Zig `0.16.0`** ([build.zig](build.zig)) compiling C/C++ sources via Clang/LLVM (`zig cc`, zero MSVC/Visual Studio dependency).
- **WebAssembly / Browser:** **Emscripten (`emcc`)** + Ninja + CMake ([CMakeLists.txt](CMakeLists.txt)), targeting WebGL2 (`OpenGL ES 3.0`, `#version 300 es`) in [web/shell.html](web/shell.html).

### Subsystem Separation
- **Engine Core Modules (`include/` + `src/`):**
  - `main.cpp` — SDL2 windowing, OpenGL 3.3 Core / GLES3 context, VSync + QPC high-resolution delta timing, CLI `--demo-record`, Emscripten main-loop integration
  - `shader.h` / `shader.cpp` / `gl_compat.h` — Unified GLSL `330 core` and `300 es` shader compilation and uniform setters
  - `particles.h` / `particles.cpp` — Additive GPU `GL_POINTS` particle emitter & renderer
  - `physics_wrapper.h` / `physics_wrapper.cpp` — Opaque C-ABI wrapper over Bullet Physics 3.25 (`btDiscreteDynamicsWorld`)
  - `audio.h` / `audio.cpp` — SoLoud `NULLDRIVER` mixer driven by a custom SDL2 stereo `44.1 kHz` callback, 16-bit PCM procedural synthesizer, live ring-capture (`audio_pull_captured_frames`), and deterministic offline mixing (`audio_mix_offline_frames`)
  - `ui.h` / `ui.cpp` — Dear ImGui (`cimgui`) menu, live HUD, callouts, and modal overlays
  - `db.h` / `db.cpp` — Parameterized SQLite3 persistence layer
  - `net.h` / `net.cpp` — Zero-dependency non-blocking UDP socket transport (`winsock2` / POSIX / Emscripten stubs)
  - `video.h` / `video.cpp` — Native synchronized A/V MP4 encoder (`glReadPixels` -> `sws_scale` -> `libx264` + interleaved S16 -> planar FLTP -> `aac`, native only)
- **Included Example Game Module:**
  - `game.h` / `game.cpp` — **3D Table Tennis Example** demonstrating Flecs ECS integration (`ecs_init`, `ecs_query_init`, `ecs_field`), Bullet rigid-body collisions + Magnus spin, LMB/RMB directional drag-speed swings, multi-directional AI, official rule enforcement, particle VFX, and procedural sound triggers.

---

## 2. Repository Structure

```text
kineti/
├── build.zig                   # Primary Zig 0.16 native build system (+ run/demo/wasm steps)
├── build.zig.zon               # Zig package manifest (kineti v0.1.0, min Zig 0.16.0)
├── CMakeLists.txt              # MSVC-free CMake config (Emscripten WASM & dependency graph)
├── LICENSE.md                  # PolyForm Noncommercial License 1.0.0 (Xyzzy Apps, 2026)
├── README.md                   # Engine & example overview, Zig & WASM build instructions
├── SPEC.md                     # Technical specification
├── assets/                     # Font & UI imagery
├── include/                    # Engine & example C/C++ headers
├── media/
│   └── kineti_twitter.mp4      # 1280x720 60fps H.264 + AAC highlight recording
├── scripts/
│   └── build-wasm.ps1          # Emscripten configure/build script invoked by `zig build wasm`
├── src/                        # Engine core subsystems + Table Tennis example (`game.cpp`)
└── web/
    ├── shell.html              # Responsive WebGL2 canvas shell (RMB context menu disabled)
    ├── index.html              # Generated Emscripten page
    ├── index.js                # Generated Emscripten loader
    └── index.wasm              # Generated WebAssembly module
```

---

## 3. Build Architecture & Dependencies

### 3.1 Pure Zig 0.16 Native Build (`build.zig`)
`build.zig` compiles static dependencies and `kineti.exe` directly with Zig CC (zero MSVC flags or generators):
- **Static Libraries Built by Zig:**
  - `sdl2` (`release-2.30.x`, Windows D3D renderers disabled via `-DSDL_VIDEO_RENDER_D3D*=0` while keeping stub `direct3d*/*.c` dynapi symbols intact, `-D_INC_WINSDKVER` to bypass WGI headers absent in MinGW, `src/video/khronos` on include path).
  - `glew` (`2.2.0`, `-DGLEW_STATIC`).
  - `flecs` (`v4.0.0` amalgamation `flecs.c`, `-Dflecs_STATIC`; C++ TUs pass `-DFLECS_NO_CPP` for Clang 21 compatibility).
  - `sqlite3` (`3.45.0` amalgamation `sqlite3.c`).
  - `box2d` (`v3.0.0` C17 + bundled SIMDe headers `vendor/box2d-src/extern/simde`).
  - `bullet` (`3.25` `LinearMath`, `BulletCollision`, `BulletDynamics`).
  - `soloud` (`WITH_NULL`, core + `audiosource/wav` + `backend/null`, driven via SDL2 `AUDIO_S16SYS` callback in `src/audio.cpp`).
  - `imgui` (Dear ImGui core + `imgui_impl_sdl2` + `imgui_impl_opengl3`).
- **Executable (`kineti`):** Compiled with `-std=c++17` (compatibility with `spdlog` 1.15 bundled `fmt` under Clang 21), links FFmpeg GNU import libs (`libavcodec.dll.a`, `libavformat.dll.a`, `libavutil.dll.a`, `libswscale.dll.a`), copies FFmpeg runtime DLLs + `assets/` into `zig-out/bin/`, and exposes `zig build run`, `zig build demo`, and `zig build wasm`.

### 3.2 Emscripten WASM Build (`CMakeLists.txt` + `scripts/build-wasm.ps1`)
- MSVC-free configuration (`CMAKE_CXX_STANDARD 17`, `FLECS_NO_CPP`, `BOX2D_ENABLE_SIMD OFF`, `FLECS_NO_HTTP ON`).
- Links Emscripten's SDL2 port (`-sUSE_SDL=2`), targets WebGL2 / OpenGL ES 3.0 (`-sMAX_WEBGL_VERSION=2 -sFULL_ES3=1`), enables memory growth (`-sALLOW_MEMORY_GROWTH=1`), uses [web/shell.html](web/shell.html), and outputs [web/index.html](web/index.html), [web/index.js](web/index.js), and [web/index.wasm](web/index.wasm) (deployed to GitHub Pages at <https://xyzzyapps.github.io/kineti/>).

---

## 4. Example Game Implementation (`src/game.cpp`)

### 4.1 Controls & Swing Model
- **Spatial Movement:** Screen cursor position maps smoothly to the Player 1 hitting plane (`y`, `z`) alongside `WASD` fine adjustment. When neither mouse button is held, the paddle stays upright in a calm neutral stance.
- **Left / Right Swings (`LMB` / `RMB`):** Holding **LMB** sets `swing_side = -1` (**Left Swing**, negative `vz` & sidespin) and holding **RMB** sets `swing_side = 1` (**Right Swing**, positive `vz` & sidespin). Normalized mouse drag velocity (`rel_x`, `rel_y` over `dt`) drives `swing_power` (`0.15`–`1.0`), controlling forward drive (`out_vx`), net arc (`out_vy`), lateral direction (`out_vz`), topspin, and sidespin.

### 4.2 Physics, Magnus Effect & AI
- **Bullet World & Magnus Acceleration:** Bullet (`g = -9.81`) simulates ball collisions against the table (`restitution = 0.85`) and kinematic rackets (`CF_KINEMATIC_OBJECT | DISABLE_DEACTIVATION`), while `game_update` applies Magnus acceleration from `spin_y` (lateral curve) and `spin_z` (topspin dip / backspin float).
- **AI Opponent & Demo Showcase (`demo_ai_vs_ai`):** Predicts incoming ball trajectory (`x`, `z`) and computes gravity-compensated return arcs combining open-corner drives, down-the-line shots, and drop shots.

### 4.3 Official Table Tennis Rules
- **Serve Sequence (`RALLY_SERVE_WAIT` -> `RALLY_SERVE_IN_PLAY` -> `RALLY_ACTIVE`):** Ball must bounce once on the server's own half before crossing `x = 0` and landing on the receiver's half.
- **Faults & Scoring:** Enforces double bounce, own-side bounce fault, volley fault, net fault (`|x| < 0.08`, `y < 0.16`), and out-of-bounds calls; 11-point sets with 2-point lead from 10–10 (`DEUCE`) and 2-point serve rotation (1-point in Deuce), persisted via SQLite (`scores.db`).

---

## 5. Conventions for Contributors and Agents

1. **Engine vs Example Separation:** Keep generic rendering, physics wrappers, audio, storage, UI chrome, networking, and video encoding reusable inside dedicated modules; isolate Table Tennis rules and match state inside `src/game.cpp` / `include/game.h`.
2. **No MSVC:** Native builds target Zig 0.16 (`zig build` / `zig cc`); web builds target Emscripten (`emcc`). Do not reintroduce Visual Studio / MSVC build files or flags.
3. **Flecs C API Discipline:** Keep `-DFLECS_NO_CPP` enabled in C++ build targets and remember Flecs v4 `ecs_field` indices are 0-based.
4. **License:** All contributions and redistributions must comply with the **PolyForm Noncommercial License 1.0.0** in [LICENSE.md](LICENSE.md).
