# Kineti

**Kineti** is a cross-platform C/C++17 2D/3D game engine combining SDL2, OpenGL 3.3 Core / WebGL2 (OpenGL ES 3.0), Bullet Physics 3, Box2D 3.0, Flecs ECS, SoLoud audio, Dear ImGui, SQLite3, native UDP networking, and FFmpeg video capture — built **100% with Zig 0.16 (`zig build`)** for both native desktop and WebAssembly (`em++` link).

**Live Engine Example (WebAssembly / WebGL2):** <https://xyzzyapps.github.io/kineti/>

---

## Engine Architecture & Subsystems

Kineti provides modular, C-ABI friendly engine subsystems under [include/](include/) and [src/](src/):

- **Windowing & Rendering (`shader`, `particles`, `gl_compat`):** Cross-platform SDL2 + dual OpenGL 3.3 Core (`#version 330 core`) / WebGL2 (`#version 300 es`) shader wrapper, perspective lighting, camera shake, and additive GPU `GL_POINTS` spark particles.
- **3D & 2D Physics (`physics_wrapper`, Box2D):** Rigid-body 3D simulation via Bullet Physics (`3.25`) paired with a Box2D (`v3.0.0`) 2D world step ready for hybrid 2D/3D tooling and gameplay.
- **Entity Component System (`flecs`):** Static Flecs (`v4.0.0`) C API runtime using typed `ecs_query_desc_t` term queries to synchronize physics bodies, positions, renderables, and gameplay tags across native and WASM builds.
- **Procedural & Sample Audio (`audio`):** Cross-platform SoLoud `NULLDRIVER` mixer driven by a custom SDL2 stereo audio callback (`44.1 kHz`) with 16-bit procedural PCM synthesis (`loadRawWave16`) and deterministic offline/live PCM capture.
- **UI & HUD (`ui`):** Immediate-mode overlays and HUD windows built on Dear ImGui (`cimgui` SDL2 + OpenGL3/GLES3 backends).
- **Persistence (`db`):** Parameterized SQLite3 (`3.45.0`) storage (`scores.db`).
- **Networking (`net`):** Zero-dependency non-blocking UDP socket layer (`winsock2` on Windows, POSIX sockets on Unix, stubbed cleanly on WebAssembly).
- **Video + Audio Recording (`video`):** Native framebuffer capture (`glReadPixels` + `sws_scale` into H.264) muxed with synchronized `44.1 kHz` stereo AAC game audio via FFmpeg (supports both interactive `Record MP4` and deterministic `--demo-record` mode).
- **Pure Zig 0.16 Build System ([build.zig](build.zig)):** Compiles all C/C++ third-party libraries and engine sources natively (`zig build`) and for WebAssembly (`zig build wasm`) directly via Zig CC/LLVM — no external CMake or MSVC required.

---

## Included Example: 3D Table Tennis

The repository ships a complete 3D Table Tennis example built on the Kineti engine (`src/game.cpp`, `include/game.h`) featuring:

- **LMB / RMB Directional Swings & Drag-Speed Power:** Calm, upright paddle hover while moving the mouse unclicked; hold **Left Mouse Button (`LMB`)** to strike a **Left Swing** or **Right Mouse Button (`RMB`)** to strike a **Right Swing**, with drag velocity controlling pace, topspin, and Magnus sidespin.
- **Official Rules & Multi-Directional AI:** Enforces serve own-half bounce, net crossing, double-bounce faults, own-side faults, volley faults, out-of-bounds calls, 2-point serve rotation, and 11-point sets (win by 2 with Deuce), against an AI that mixes corner drives and drop shots.
- **Synthesized Ping-Pong Audio & Highlight Reel:** Procedural table bounce (`"tok"`), paddle strike (`"pock"`), net tap, and score chimes; recorded showcase clip with live audio available at [media/kineti_twitter.mp4](media/kineti_twitter.mp4).

### Example Controls

| Action | Player 1 | Player 2 (2P Local) |
| --- | --- | --- |
| Move Paddle | `Mouse Move` or `W A S D` | `Arrow Keys` |
| Left Swing | Hold `Left Mouse Button` + Drag Speed = Power | Auto / Velocity Aim |
| Right Swing | Hold `Right Mouse Button` + Drag Speed = Power | Auto / Velocity Aim |
| Rematch (after Game Over) | `Space` or HUD `Rematch` button | `Space` |
| Return to Menu | `Esc` | `Esc` |

---

## Building & Running with Zig 0.16

### Prerequisites
- **Zig `0.16.0`** (compiles both native x86_64/Unix and `wasm32-emscripten` targets)
- **Emscripten SDK (`emsdk`)** (sysroot headers, SDL2 WASM port, and `em++` linker for `zig build wasm`; default `-Demsdk=C:/Users/manic/Documents/dev-apps/emsdk`)
- Third-party library sources under `vendor/*-src`

### Native Desktop Build, Run & Record
```powershell
# Build ReleaseFast native executable -> zig-out/bin/kineti.exe
zig build -Doptimize=ReleaseFast

# Build and launch Kineti Engine with the Table Tennis example
zig build run

# Record a 14-second 60 FPS AI-vs-AI gameplay video with real game audio -> zig-out/bin/raw_demo.mp4
zig build demo
```

To transcode a captured clip into an X/Twitter-compatible `1280x720` `60 fps` MP4 (`H.264 High + AAC`):
```powershell
ffmpeg -y -i zig-out/bin/raw_demo.mp4 `
  -vf "scale=1280:720:force_original_aspect_ratio=decrease,pad=1280:720:(ow-iw)/2:(oh-ih)/2:color=#141A24" `
  -c:v libx264 -profile:v high -level 4.0 -pix_fmt yuv420p -r 60 -crf 20 `
  -c:a aac -b:a 128k -movflags +faststart media/kineti_twitter.mp4
```

### WebAssembly Build & Play Online
```powershell
# Compile engine + libraries to wasm32-emscripten with Zig and link via em++ -> web/index.html, index.js, index.wasm
zig build wasm -Doptimize=ReleaseFast
# Or specify custom Emscripten SDK path:
zig build wasm -Doptimize=ReleaseFast -Demsdk=path/to/emsdk

# Serve locally in a browser
python -m http.server -d web 8080
```
Open <http://localhost:8080> in a WebGL2-capable browser, or play live on GitHub Pages at <https://xyzzyapps.github.io/kineti/>. Right-click context menus are suppressed on the canvas so **RMB Right Swing** works natively in-browser.

---

## License

**Kineti** is licensed under the **PolyForm Noncommercial License 1.0.0** — free for personal, educational, hobbyist, and noncommercial research use. See [LICENSE.md](LICENSE.md) for the full license text (`Copyright (c) 2026 Xyzzy Apps <xyzzyapps@gmail.com>`).

## Technical Documentation

For detailed engine module contracts, physics/audio/render architecture, and Zig build matrix internals, see [SPEC.md](SPEC.md).
