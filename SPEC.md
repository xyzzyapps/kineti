# Technical Specification (`SPEC.md`)

This document describes the architecture, build systems, gameplay rules, module contracts, and engineering conventions of **Kineti**.

---

## 1. Overview & Runtime Goals

**Kineti** is a C11/C++17 real-time 3D Table Tennis game and multi-library engine sandbox designed to compile cleanly with:
- **Native Desktop:** **Zig `0.16.0`** ([build.zig](build.zig)) compiling C/C++ sources via Clang/LLVM (`zig cc`, zero MSVC/Visual Studio dependency).
- **WebAssembly / Browser:** **Emscripten (`emcc`)** + Ninja + CMake ([CMakeLists.txt](CMakeLists.txt)), targeting WebGL2 (`OpenGL ES 3.0`, `#version 300 es`) in [web/shell.html](web/shell.html).

---

## 2. Repository Structure

```text
kineti/
├── build.zig                   # Primary Zig 0.16 native build system (+ run/demo/wasm steps)
├── build.zig.zon               # Zig package manifest (kineti v0.1.0, min Zig 0.16.0)
├── CMakeLists.txt              # MSVC-free CMake build config (used for Emscripten WASM & dependency graph)
├── LICENSE.md                  # PolyForm Noncommercial License 1.0.0 (Xyzzy Apps, 2026)
├── README.md                   # User guide, controls, Zig & WASM build instructions
├── SPEC.md                     # Technical specification
├── assets/                     # Font, UI art
├── include/
│   ├── audio.h                 # SoLoud synthesized audio API
│   ├── db.h                    # SQLite3 persistence API
│   ├── game.h                  # ECS components, GameContext, RallyPhase, game API
│   ├── gl_compat.h             # <GLES3/gl3.h> on __EMSCRIPTEN__, <GL/glew.h> natively
│   ├── net.h                   # Cross-platform non-blocking UDP API
│   ├── particles.h             # GPU additive point-particle system
│   ├── physics_wrapper.h       # Opaque C-ABI Bullet Physics wrapper
│   ├── shader.h                # GLSL 330 / 300 es shader compiler & uniform helpers
│   ├── ui.h                    # Dear ImGui menu + HUD + match-over UI
│   └── video.h                 # FFmpeg H.264/MP4 framebuffer encoder (native only)
├── media/
│   └── kineti_twitter.mp4      # 1280x720 60fps H.264 + AAC X/Twitter highlight video
├── scripts/
│   └── build-wasm.ps1          # Emscripten configure/build script invoked by `zig build wasm`
├── src/
│   ├── audio.cpp               # Procedural 44.1 kHz 16-bit PCM synthesis via SoLoud
│   ├── db.cpp                  # Parameterized SQLite3 score table
│   ├── game.cpp                # Table tennis physics, AI, rules, swings, OpenGL rendering
│   ├── main.cpp                # SDL2/GL init, VSync + QPC delta timing, `--demo-record`, Emscripten loop
│   ├── net.cpp                 # Winsock2 / POSIX UDP socket sync (stubbed cleanly on Emscripten)
│   ├── particles.cpp           # Particle emitter + GL_POINTS renderer
│   ├── physics_wrapper.cpp     # Bullet btDiscreteDynamicsWorld wrapper
│   ├── shader.cpp              # GL shader compile/link wrapper
│   ├── ui.cpp                  # ImGui menu, scoreboard, serve callouts, rematch overlay
│   └── video.cpp               # glReadPixels -> sws_scale -> libx264 MP4 pipeline
└── web/
    ├── shell.html              # Responsive WebGL2 canvas shell (RMB context menu disabled)
    ├── index.html              # Generated Emscripten page
    ├── index.js                # Generated Emscripten loader
    └── index.wasm              # Generated WebAssembly module
```

---

## 3. Build Architecture & Dependencies

### 3.1 Pure Zig 0.16 Native Build (`build.zig`)
`build.zig` compiles static libraries and `kineti.exe` directly with Zig CC (zero MSVC flags or generators):
- **Static Libraries Built by Zig:**
  - `sdl2` (`release-2.30.x`, compiled directly with Windows WGI/D3D renderers disabled via `-D_INC_WINSDKVER` and `-DSDL_VIDEO_RENDER_D3D*=0` while keeping stub `direct3d*/*.c` dynapi symbols intact and `src/video/khronos` on include path).
  - `glew` (`2.2.0`, `-DGLEW_STATIC`).
  - `flecs` (`v4.0.0` amalgamation `flecs.c`, `-Dflecs_STATIC`). Note: C++ translation units define `-DFLECS_NO_CPP` because Kineti uses the Flecs C API (`ecs_init`, `ecs_query_init`, `ecs_field`) exclusively, avoiding Clang 21 template issues in `enum.hpp`.
  - `sqlite3` (`3.45.0` amalgamation `sqlite3.c`).
  - `box2d` (`v3.0.0` C17 + bundled SIMDe headers `vendor/box2d-src/extern/simde`).
  - `bullet` (`3.25` `LinearMath`, `BulletCollision`, `BulletDynamics`).
  - `soloud` (`WITH_SDL2_STATIC`, core + `audiosource/wav` + `backend/sdl2_static`).
  - `imgui` (Dear ImGui core + `imgui_impl_sdl2` + `imgui_impl_opengl3`).
- **Executable (`kineti`):** Compiled with `-std=c++17` (ensures compatibility with `spdlog` 1.15 bundled `fmt` under Clang 21 without `consteval` breakage), links FFmpeg GNU import libs (`libavcodec.dll.a`, `libavformat.dll.a`, `libavutil.dll.a`, `libswscale.dll.a`), copies FFmpeg runtime DLLs + `assets/` into `zig-out/bin/`, and exposes `zig build run`, `zig build demo`, and `zig build wasm`.

### 3.2 Emscripten WASM Build (`CMakeLists.txt` + `scripts/build-wasm.ps1`)
- Strictly MSVC-free (`CMAKE_CXX_STANDARD 17`, `FLECS_NO_CPP`, `BOX2D_ENABLE_SIMD OFF`).
- Links Emscripten's SDL2 port (`-sUSE_SDL=2`), requests a WebGL2 / OpenGL ES 3.0 context (`-sMAX_WEBGL_VERSION=2 -sFULL_ES3=1`), enables heap growth (`-sALLOW_MEMORY_GROWTH=1`), and embeds [web/shell.html](web/shell.html) to emit `web/index.{html,js,wasm}`.

---

## 4. Gameplay Mechanics, Rules & Physics

### 4.1 Controls & Swing Model ([src/game.cpp](src/game.cpp))
- **Spatial Movement:** Screen cursor position maps to the Player 1 hitting plane (`y` height and `z` lateral lane) plus `WASD` fine nudging. When neither mouse button is held, the racket tracks smoothly in a neutral upright stance with minimal tilt.
- **Left / Right Swings (`LMB` / `RMB`):**
  - Holding **Left Mouse Button** (`swing_side = -1`) winds and swings the racket for a **Left Swing** (`out_vz < 0`, counterclockwise sidespin + topspin).
  - Holding **Right Mouse Button** (`swing_side = 1`) winds and swings for a **Right Swing** (`out_vz > 0`, clockwise sidespin + topspin).
  - Mouse drag velocity (`rel_x`, `rel_y` normalized by clamped frame `dt`) accumulates into `swing_power` (`0.15` to `1.0`), directly scaling forward drive speed (`out_vx`), net clearance arc (`out_vy`), lateral angle, and topspin/sidespin RPM.

### 4.2 Physics, Magnus Effect & AI
- **Bullet World (`src/physics_wrapper.cpp`):** Gravity `-9.81 m/s^2`, kinematic rackets (`CF_KINEMATIC_OBJECT | DISABLE_DEACTIVATION`), restitution `0.85` tabletop.
- **Magnus Spin Acceleration (`game_update`):** Applies lateral acceleration (`spin_y`) and downward topspin dive (`spin_z`) per tick inside [src/game.cpp](src/game.cpp).
- **AI Opponent (`Racket2` & Demo AI-vs-AI `Racket1`):** Reads incoming ball trajectory and predicts bounce arrival (`x`, `z`), mixing deep open-corner drives, down-the-line surprise shots, and short drop shots with computed gravity-compensated arcs so AI-vs-AI rallies showcase realistic multi-directional ping-pong play.

### 4.3 Official Table Tennis Rules
- **Serve Sequence (`RALLY_SERVE_WAIT` -> `RALLY_SERVE_IN_PLAY` -> `RALLY_ACTIVE`):** Server must bounce the ball once on their own half before crossing the center net (`x = 0`) and landing on the opponent's half (`bounces_on_target`).
- **Fault Resolution:** Enforces Double Bounce (`bounces_on_target >= 2`), Own Side Fault (ball hits hitter's own half during active rally), Volley Fault (hitter strikes ball before it bounces on their side), Net Fault (`|x| < 0.08`, `y < 0.16`), and Out-of-Bounds / Winner resolution.
- **Scoring & Match Flow:** Standard 11-point game, **2-point lead required from 10–10 (`DEUCE`)**, server alternates every 2 points (every 1 point in Deuce), results saved to SQLite (`scores.db`).

---

## 5. Audio, UI, Networking & Video Capture

- **Procedural Audio ([src/audio.cpp](src/audio.cpp)):** Generates mono 44.1 kHz 16-bit PCM waveforms at startup (`synth_ping_pong_impact` and `synth_chime`) and loads them via `SoLoud::Wav::loadRawWave16` into SoLoud (`AUDIO`, `CLIP_ROUNDOFF`, max 8 active voices) for crisp impact/bounce/net/chime feedback without asset bloat or codec artifacts.
- **HUD & Menu ([src/ui.cpp](src/ui.cpp)):** Dear ImGui centered menu (`Play vs AI`, `2P Local`, native `Record MP4`, `Quit`), live top-center scoreboard with active server indicator (`*`) and `DEUCE` badge, transient point-reason callouts, bottom control bar, and Match Over rematch modal.
- **Networking ([src/net.cpp](src/net.cpp)):** Zero-dependency non-blocking UDP socket abstraction (`winsock2` on Windows, POSIX sockets on Unix, stubbed no-op on `__EMSCRIPTEN__`), guarded with `has_remote_data` so offline sessions never overwrite local paddles.
- **Video Capture ([src/video.cpp](src/video.cpp) & [src/main.cpp](src/main.cpp)):** Captures `glReadPixels` frames via negative-stride `sws_scale` into `libx264` MP4 (`800x600 @ 60 fps`), plus `--demo-record <seconds> <output.mp4>` which runs fixed `1/60s` simulation ticks in AI-vs-AI showcase mode and exits cleanly upon completion.

---

## 6. Conventions for Contributors & Agents

1. **No MSVC:** Native builds strictly target Zig 0.16 (`zig build` / `zig cc`); Web builds strictly target Emscripten (`emcc`). Do not reintroduce Visual Studio / MSVC build files or flags.
2. **Flecs C API Discipline:** Keep `-DFLECS_NO_CPP` enabled in C++ build targets and cache/finalize `ecs_query_t*` cleanly in `game_init` / `game_cleanup`. Notice Flecs v4 `ecs_field` indices are 0-based.
3. **Browser Input & GLES3 Shaders:** Keep shader sources dual-targeted (`#version 330 core` vs `#version 300 es`) via `include/gl_compat.h`, and keep canvas `contextmenu` suppressed in [web/shell.html](web/shell.html) for Right Mouse Button swings.
4. **License:** All contributions and redistributions must comply with the **PolyForm Noncommercial License 1.0.0** in [LICENSE.md](LICENSE.md).
