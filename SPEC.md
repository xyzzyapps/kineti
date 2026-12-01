# Technical Specification (`SPEC.md`)

This document describes the architecture, pure Zig build system, engine subsystems, included example game, and engineering conventions of the **Kineti** game engine.

---

## 1. Kineti Engine Overview

**Kineti** is a modular C11/C++17 2D/3D game engine compiled for both native desktop and WebAssembly targets through a single **Zig `0.16.0`** build script ([build.zig](build.zig)):
- **Native Desktop:** Compiles static C/C++ dependencies and [kineti.exe](zig-out/bin/kineti.exe) via Zig CC/LLVM (GNU ABI on Windows, system GL on Unix).
- **WebAssembly / Browser:** Cross-compiles all C/C++ libraries and engine modules to `wasm32-emscripten` via Zig, then links the Emscripten SDL2 port and WebGL2 runtime via `em++` against [web/shell.html](web/shell.html).

### Subsystem Separation
- **Engine Core Modules (`include/` + `src/`):**
  - `main.cpp` — SDL2 windowing, OpenGL 3.3 Core / GLES3 context, VSync + QPC high-resolution monotonic delta timing, static `AppState` lifecycle, CLI `--demo-record`, Emscripten main-loop integration
  - `shader.h` / `shader.cpp` / `gl_compat.h` — Unified GLSL `330 core` and `300 es` shader compilation (`#version` strictly on line 1) and uniform setters
  - `particles.h` / `particles.cpp` — Additive GPU `GL_POINTS` particle emitter & renderer
  - `physics_wrapper.h` / `physics_wrapper.cpp` — Opaque C-ABI wrapper over Bullet Physics 3.25 (`btDiscreteDynamicsWorld`) with interpolation-synced teleports (`setInterpolationWorldTransform`) so high-refresh displays (`dt < 1/60s`) stay deterministic
  - `audio.h` / `audio.cpp` — SoLoud `NULLDRIVER` mixer driven by a custom SDL2 stereo `44.1 kHz` callback (`allowed_changes = 0`), 16-bit PCM procedural synthesizer, live ring-capture (`audio_pull_captured_frames`), and deterministic offline mixing (`audio_mix_offline_frames`)
  - `ui.h` / `ui.cpp` — Dear ImGui (`cimgui`) menu, live HUD, callouts, and modal overlays (`IMGUI_IMPL_OPENGL_ES3` on WebGL2)
  - `db.h` / `db.cpp` — Parameterized SQLite3 persistence layer
  - `net.h` / `net.cpp` — Zero-dependency non-blocking UDP socket transport (`winsock2` / POSIX / Emscripten stubs)
  - `video.h` / `video.cpp` — Native synchronized A/V MP4 encoder (`glReadPixels` -> `sws_scale` -> `libx264` + interleaved S16 -> planar FLTP -> `aac`, native only)
- **Included Example Game Module:**
  - `game.h` / `game.cpp` — **3D Table Tennis Example** demonstrating Flecs ECS (`ecs_init`, typed `ecs_system_desc_t` + `ecs_query_desc_t` term arrays), Bullet rigid-body collisions + Magnus spin, LMB/RMB directional drag-speed swings, multi-directional AI, official rule enforcement, particle VFX, and procedural sound triggers.

---

## 2. Repository Structure

```text
kineti/
├── build.zig                   # Unified Zig 0.16 build system (`zig build`, `run`, `demo`, `wasm`)
├── build.zig.zon               # Zig package manifest (kineti v0.1.0, min Zig 0.16.0)
├── LICENSE.md                  # PolyForm Noncommercial License 1.0.0 (Xyzzy Apps, 2026)
├── README.md                   # Engine & example overview, controls, Zig & WASM usage
├── SPEC.md                     # Technical specification
├── assets/                     # Font & UI imagery
├── include/                    # Engine & example C/C++ headers
├── media/
│   └── kineti_twitter.mp4      # 1280x720 60fps H.264 + AAC highlight recording
├── src/                        # Engine core subsystems + Table Tennis example (`game.cpp`)
└── web/
    ├── shell.html              # Responsive WebGL2 canvas shell (RMB context menu disabled, inline SVG icon)
    ├── index.html              # Generated Emscripten HTML shell output
    ├── index.js                # Generated Emscripten loader
    └── index.wasm              # Generated WebAssembly module
```

---

## 3. Unified Zig 0.16 Build Architecture ([build.zig](build.zig))

`build.zig` exposes shared parameterized builders (`LibCtx`, `buildCommonLibs`, `addKinetiEngineIncludes`) used by both native desktop and `wasm32-emscripten` targets:
- **Common Static Libraries Compiled by Zig:**
  - `flecs` (`v4.0.0` amalgamation `flecs.c`, `-Dflecs_STATIC`; WASM builds enable `-DFLECS_CUSTOM_BUILD -DFLECS_SYSTEM -DFLECS_PIPELINE -DFLECS_MODULE -DFLECS_OS_API_IMPL` while C++ TUs define `-DFLECS_NO_CPP` and use typed term arrays, avoiding unused `meta`/`units`/`script` addons).
  - `sqlite3` (`3.45.0` amalgamation `sqlite3.c`).
  - `box2d` (`v3.0.0` C17 + bundled SIMDe headers `vendor/box2d-src/extern/simde`).
  - `bullet` (`3.25` `LinearMath`, `BulletCollision`, `BulletDynamics`).
  - `soloud` (`WITH_NULL`, core + `audiosource/wav` + `backend/null`, driven via SDL2 `AUDIO_S16SYS` callback in `src/audio.cpp`).
  - `imgui` (Dear ImGui core + `imgui_impl_sdl2` + `imgui_impl_opengl3`; `-DIMGUI_IMPL_OPENGL_ES3` for WebGL2).
- **Native-Only Libraries (`zig build`):**
  - `sdl2` (`release-2.30.x`, compiled with `-DSDL_VIDEO_RENDER_D3D*=0`, `direct3d*/*.c` dynapi stubs, `-D_INC_WINSDKVER`, and `src/video/khronos` include path).
  - `glew` (`2.2.0`, `-DGLEW_STATIC`).
  - Links FFmpeg GNU import libs (`libavcodec.dll.a`, `libavformat.dll.a`, `libavutil.dll.a`, `libswscale.dll.a`), copies FFmpeg runtime DLLs + `assets/` into `zig-out/bin/`, and exposes `zig build run` and `zig build demo`.
- **WebAssembly Target (`zig build wasm`):**
  - Resolves `.cpu_arch = .wasm32, .os_tag = .emscripten`, compiles C/C++ modules with `-I` ordering pointed at Emscripten's sysroot (`c++/v1`, `compat`, `sysroot/include`, `SDL2`) and `-fno-exceptions -DSPDLOG_NO_EXCEPTIONS -DFMT_EXCEPTIONS=0`.
  - Links static `.o`/`.a` artifacts through `em++.exe` (`-sUSE_SDL=2 -sMAX_WEBGL_VERSION=2 -sFULL_ES3=1 -sALLOW_MEMORY_GROWTH=1 --shell-file web/shell.html -o web/index.html`).

---

## 4. Example Game Implementation (`src/game.cpp`)

### 4.1 Controls & Swing Model
- **Spatial Movement:** Screen cursor position maps smoothly to the Player 1 hitting plane (`y`, `z`) alongside `WASD` fine adjustment. When neither mouse button is held, the paddle stays upright in a calm neutral stance.
- **Left / Right Swings (`LMB` / `RMB`):** Holding **LMB** sets `swing_side = -1` (**Left Swing**, negative `vz` & sidespin) and holding **RMB** sets `swing_side = 1` (**Right Swing**, positive `vz` & sidespin). Normalized mouse drag velocity (`rel_x`, `rel_y` over `dt`) drives `swing_power` (`0.15`–`1.0`), controlling forward drive (`out_vx`), net arc (`out_vy`), lateral direction (`out_vz`), topspin, and sidespin.

### 4.2 Physics, Magnus Effect & AI
- **Bullet World & Magnus Acceleration:** Bullet (`g = -7.2`) simulates ball collisions against the table (`restitution = 0.88`) and kinematic rackets (`CF_KINEMATIC_OBJECT | DISABLE_DEACTIVATION`), while `game_update` applies Magnus acceleration from `spin_y` (lateral curve) and `spin_z` (topspin dip / backspin float).
- **AI Opponent & Demo Showcase (`demo_ai_vs_ai`):** Tracks incoming ball trajectory (`x`, `z`) and computes gravity-compensated return arcs combining open-corner drives, down-the-line shots, and drop shots.

### 4.3 Official Table Tennis Rules
- **Serve Sequence (`RALLY_SERVE_WAIT` -> `RALLY_SERVE_IN_PLAY` -> `RALLY_ACTIVE`):** Ball must bounce once on the server's own half before crossing `x = 0` and landing on the receiver's half.
- **Faults & Scoring:** Enforces double bounce, own-side bounce fault, volley fault, net fault (`|x| < 0.08`, `y < 0.16`), and out-of-bounds calls; 11-point sets with 2-point lead from 10–10 (`DEUCE`) and 2-point serve rotation (1-point in Deuce), persisted via SQLite (`scores.db`).

---

## 5. Conventions for Contributors and Agents

1. **Engine vs Example Separation:** Keep generic rendering, physics wrappers, audio, storage, UI chrome, networking, and video encoding reusable inside dedicated modules; isolate Table Tennis rules and match state inside `src/game.cpp` / `include/game.h`.
2. **Pure Zig Toolchain:** Everything (native and WASM) builds through `build.zig` via `zig build` / `zig build wasm`. Do not add CMake or MSVC build configurations.
3. **Flecs C API Discipline:** Keep `-DFLECS_NO_CPP` enabled in C++ build targets, use typed `ecs_term_t` queries rather than string `.expr`, and keep Flecs v4 `ecs_field` indices 0-based.
4. **License:** All contributions and redistributions must comply with the **PolyForm Noncommercial License 1.0.0** in [LICENSE.md](LICENSE.md).
