# Kineti

**Kineti** is a cross-platform C/C++17 2D/3D game engine combining SDL2, OpenGL 3.3 Core / WebGL2 (OpenGL ES 3.0), Bullet Physics 3, Box2D 3.0, Flecs ECS, SoLoud audio, Dear ImGui, SQLite3, native UDP networking, and FFmpeg video capture — built natively with **Zig 0.16 (`zig build` / Zig CC)** and compiled to WebAssembly with **Emscripten (`emcc`)**.

**Live Engine Example (WebAssembly / WebGL2):** <https://xyzzyapps.github.io/kineti/>

---

## Engine Architecture & Subsystems

Kineti provides modular, C-ABI friendly engine subsystems under [include/](include/) and [src/](src/):

- **Windowing & Rendering (`shader`, `particles`, `gl_compat`):** Cross-platform SDL2 + dual OpenGL 3.3 Core (`#version 330 core`) / WebGL2 (`#version 300 es`) shader wrapper, perspective lighting, camera shake, and additive GPU `GL_POINTS` spark particles.
- **3D & 2D Physics (`physics_wrapper`, Box2D):** Rigid-body 3D simulation via Bullet Physics (`3.25`) paired with a Box2D (`v3.0.0`) 2D world step ready for hybrid 2D/3D tooling and gameplay.
- **Entity Component System (`flecs`):** Static Flecs (`v4.0.0`) C API runtime synchronizing physics bodies, positions, renderables, and gameplay tags.
- **Procedural & Sample Audio (`audio`):** Cross-platform SoLoud `NULLDRIVER` mixer driven by a custom SDL2 stereo audio callback (`44.1 kHz`) with 16-bit procedural PCM synthesis (`loadRawWave16`) and deterministic offline/live PCM capture.
- **UI & HUD (`ui`):** Immediate-mode overlays and HUD windows built on Dear ImGui (`cimgui` SDL2 + OpenGL3 backends).
- **Persistence (`db`):** Parameterized SQLite3 (`3.45.0`) storage (`scores.db`).
- **Networking (`net`):** Zero-dependency non-blocking UDP socket layer (`winsock2` on Windows, POSIX sockets on Unix, stubbed cleanly on WebAssembly).
- **Video + Audio Recording (`video`):** Native framebuffer capture (`glReadPixels` + `sws_scale` into H.264) muxed with synchronized `44.1 kHz` stereo AAC game audio via FFmpeg (supports both interactive `Record MP4` and deterministic `--demo-record` mode).
- **Zero-MSVC Toolchain:** Native builds compile cleanly with **Zig 0.16** (`build.zig`), and browser builds compile with **Emscripten (`emcc`)** (`CMakeLists.txt` + [scripts/build-wasm.ps1](scripts/build-wasm.ps1)).

---

## Included Example: 3D Table Tennis

The repository ships a complete 3D Table Tennis example built on the Kineti engine (`src/game.cpp`, `include/game.h`) featuring:

- **LMB / RMB Directional Swings & Drag-Speed Power:** Calm, upright paddle hover while moving the mouse unclicked; hold **Left Mouse Button (`LMB`)** to strike a **Left Swing** or **Right Mouse Button (`RMB`)** to strike a **Right Swing**, with drag velocity controlling pace, topspin, and Magnus sidespin.
- **Official Rules & Multi-Directional AI:** Enforces serve own-half bounce, net crossing, double-bounce faults, own-side faults, volley faults, out-of-bounds calls, 2-point serve rotation, and 11-point sets (win by 2 with Deuce), against an AI that mixes corner drives and drop shots.
- **Synthesized Ping-Pong Audio & Highlight Reel:** Procedural table bounce (`"tok"`), paddle strike (`"pock"`), net tap, and score chimes; recorded showcase clip available at [media/kineti_twitter.mp4](media/kineti_twitter.mp4).

### Example Controls

| Action | Player 1 | Player 2 (2P Local) |
| --- | --- | --- |
| Move Paddle | `Mouse Move` or `W A S D` | `Arrow Keys` |
| Left Swing | Hold `Left Mouse Button` + Drag Speed = Power | Auto / Velocity Aim |
| Right Swing | Hold `Right Mouse Button` + Drag Speed = Power | Auto / Velocity Aim |
| Rematch (after Game Over) | `Space` or HUD `Rematch` button | `Space` |
| Return to Menu | `Esc` | `Esc` |

---

## Building & Running Natively with Zig

### Prerequisites
- **Zig `0.16.0`** (uses bundled Clang / `zig cc` & `lld-link`, zero MSVC required)
- All third-party library sources cached under `vendor/*-src`

### Build, Run & Record
```powershell
# Build ReleaseFast native executable into zig-out/bin/kineti.exe
zig build -Doptimize=ReleaseFast

# Build and launch Kineti Engine with the Table Tennis example
zig build run

# Record a 14-second 60 FPS AI-vs-AI gameplay video -> zig-out/bin/raw_demo.mp4
zig build demo
```

To transcode a captured clip into an X/Twitter-compatible `1280x720` `60 fps` MP4 (`H.264 High + AAC` preserving recorded game audio):
```powershell
ffmpeg -y -i zig-out/bin/raw_demo.mp4 `
  -vf "scale=1280:720:force_original_aspect_ratio=decrease,pad=1280:720:(ow-iw)/2:(oh-ih)/2:color=#141A24" `
  -c:v libx264 -profile:v high -level 4.0 -pix_fmt yuv420p -r 60 -crf 20 `
  -c:a aac -b:a 128k -movflags +faststart media/kineti_twitter.mp4
```

---

## Building & Playing the WebAssembly Web Target

### Prerequisites
- **Emscripten SDK (`emcc`)** + **CMake** + **Ninja**

### Build WASM Bundle
```powershell
# Runs scripts/build-wasm.ps1 -> outputs web/index.html, web/index.js, web/index.wasm
zig build wasm
```

### Serve Locally
```powershell
python -m http.server -d web 8080
```
Open <http://localhost:8080> in a WebGL2-capable browser, or play live on GitHub Pages at <https://xyzzyapps.github.io/kineti/>. Right-click context menus are suppressed on the canvas so **RMB Right Swing** works natively in-browser.

---

## License

**Kineti** is licensed under the **PolyForm Noncommercial License 1.0.0** — free for personal, educational, hobbyist, and noncommercial research use. See [LICENSE.md](LICENSE.md) for the full license text (`Copyright (c) 2026 Xyzzy Apps <xyzzyapps@gmail.com>`).

## Technical Documentation

For detailed engine module contracts, physics/audio/render architecture, and build matrix internals, see [SPEC.md](SPEC.md).
