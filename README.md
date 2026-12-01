# Kineti

**Play Online (WebAssembly):** <https://xyzzyapps.github.io/kineti/>

**Kineti** is a 3D Table Tennis game and real-time C/C++17 game-engine sandbox powered by SDL2, OpenGL 3.3 Core / WebGL2 (OpenGL ES 3.0), Bullet Physics 3, Flecs ECS, SoLoud, Dear ImGui, SQLite3, and FFmpeg — built natively with **Zig 0.16 (`zig build` / Zig CC)** and compiled to WebAssembly with **Emscripten (`emcc`)**.

---

## Highlights & Features

- **LMB / RMB Directional Swings & Drag-Speed Power:** Calm, upright paddle hover when moving the mouse unclicked; hold **Left Mouse Button (`LMB`)** to wind up and strike a **Left Swing**, or hold **Right Mouse Button (`RMB`)** to strike a **Right Swing**, with mouse drag speed controlling shot pace, topspin, and sidespin.
- **3D Table Tennis Physics + Magnus Spin:** Rigid-body simulation in Bullet Physics (`3.25`) with table restitution, net collisions, Magnus spin deflection (`spin_y`, `spin_z`), camera shake, and additive GPU spark particles.
- **Official Table Tennis Rules & Smart AI:** Enforces serve own-half bounce + net crossing, double-bounce faults, own-side bounce faults, volley faults, out-of-bounds calls, 2-point serve rotation, and 11-point sets (win by 2 with Deuce), plus a multi-directional AI that mixes deep corner drives, cross-court angles, and drop shots.
- **Procedural Ping-Pong Audio:** Synthesizes crisp hollow table bounces (`"tok"`), wood/rubber paddle strikes (`"pock"`), net taps, and score chimes at 44.1 kHz via SoLoud (`loadRawWave16`).
- **Native + Playable WebAssembly Build:**
  - Native desktop build orchestrated directly by [build.zig](build.zig) (`zig build`) using Zig CC (Clang 21 targeting GNU ABI, zero MSVC dependencies).
  - Browser build compiled with Emscripten (`emcc`) into [web/index.html](web/index.html), [web/index.js](web/index.js), and [web/index.wasm](web/index.wasm) using [web/shell.html](web/shell.html).
- **Gameplay Video Capture & Social Export:** Built-in `--demo-record <seconds> <output.mp4>` capture mode via FFmpeg (`H.264 / yuv420p`) and a ready-to-share X/Twitter highlight clip at [media/kineti_twitter.mp4](media/kineti_twitter.mp4).
- **Score Persistence & Diagnostics:** Parameterized SQLite3 score storage (`scores.db`), `spdlog` console/file telemetry (`app.log`), and optional Tracy instrumentation.

---

## Controls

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
- All third-party library sources are cached under `vendor/*-src` via CMake FetchContent.

### Build, Run & Record
```powershell
# Build ReleaseFast native executable into zig-out/bin/kineti.exe
zig build -Doptimize=ReleaseFast

# Build and launch Kineti (sets working directory to zig-out/bin)
zig build run

# Record a 14-second 60 FPS AI-vs-AI gameplay video -> zig-out/bin/raw_demo.mp4
zig build demo
```

To transcode a captured clip into an X/Twitter-compatible `1280x720` `60 fps` MP4 (`H.264 High + AAC`):
```powershell
ffmpeg -y -i zig-out/bin/raw_demo.mp4 -f lavfi -i anullsrc=r=44100:cl=stereo `
  -vf "scale=1280:720:force_original_aspect_ratio=decrease,pad=1280:720:(ow-iw)/2:(oh-ih)/2:color=#141A24" `
  -c:v libx264 -profile:v high -level 4.0 -pix_fmt yuv420p -r 60 -crf 20 `
  -c:a aac -b:a 128k -shortest -movflags +faststart media/kineti_twitter.mp4
```

---

## Building & Playing the WebAssembly Web Version

### Prerequisites
- **Emscripten SDK (`emcc`)** + **CMake** + **Ninja**

### Build WASM Bundle
```powershell
# Runs scripts/build-wasm.ps1 -> outputs web/index.html, web/index.js, web/index.wasm
zig build wasm
```

### Play Locally in Your Browser
Serve `web/` over any static HTTP server (required for `.wasm` MIME type loading):
```powershell
python -m http.server -d web 8080
```
Then open <http://localhost:8080> in a WebGL2-capable browser. Right-click context menus are suppressed on the game canvas so **RMB Right Swing** works natively in-browser.

---

## License

**Kineti** is licensed under the **PolyForm Noncommercial License 1.0.0** — free for personal, educational, hobbyist, and noncommercial research use. See [LICENSE.md](LICENSE.md) for the full license text (`Copyright (c) 2026 Xyzzy Apps <xyzzyapps@gmail.com>`).

## Technical Documentation

For detailed module contracts, physics/audio/render architecture, and build matrix internals, see [SPEC.md](SPEC.md).
