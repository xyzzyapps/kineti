# Kineti

**Kineti** is a cross-platform C/C++17 2D/3D game engine built **100% with Zig 0.16 (`zig build`)** for both native desktop and WebAssembly / WebGL2 (`em++` link) — zero CMake and zero MSVC required.

**Live WebAssembly Examples (WebGL2):** <https://xyzzyapps.github.io/kineti/>
- **Quake Rig-Driven Skeletal Sandbox:** <https://xyzzyapps.github.io/kineti/quake/>
- **3D Table Tennis:** <https://xyzzyapps.github.io/kineti/pong/>

---

## Engine Subsystems & Capabilities

- **Physics (3D & 2D):** Jolt Physics (`5.2.0`, single-threaded job system on WASM, multi-threaded thread pool natively, `CharacterVirtual`, `CastRay`, `GroupFilterTable`, `SwingTwistConstraint` ragdolls), Bullet Physics (`3.25`), and Box2D (`v3.0.0`).
- **Skeletal Animation (`ozz-animation`):** Runtime sampling (`SamplingJob`), weighted pose blending (`BlendingJob`), local-to-model evaluation (`LocalToModelJob`), and offline skeleton/animation compilation (`SkeletonBuilder`, `AnimationBuilder`) compiled with Zig (`OZZ_BUILD_SIMD_REF` on WASM).
- **Asset Pipeline (`Assimp 5.3.0` -> `kineti-import`):** Native `kineti-import` tool converts glTF 2.0 assets via Assimp into compact runtime `.ozz` skeletons/animations, binary weighted `.kskin` meshes (`joints[4]` integer attributes + normalized weights + embedded textures), and auto-generated `*_rig.json` collision shapes & joint constraints.
- **Windowing & Rendering:** SDL2 + OpenGL 3.3 Core / WebGL2 (OpenGL ES 3.0) with dual-profile shaders, oriented wireframe/lit primitive debug rendering, additive GPU `GL_POINTS` spark particles, and 64-joint linear-blend skinning.
- **ECS (`flecs` v4.0.0), UI (`Dear ImGui`), Persistence (`sqlite3`), UDP Networking (`net`), Procedural Audio (`SoLoud NULLDRIVER` + SDL2 stereo callback), & FFmpeg H.264 + AAC Recording (`video`).**
- **Official Vendor References:** Tracked documentation for all vendored libraries lives in [vendor-docs/](vendor-docs/) alongside direct links to upstream sample suites in [vendor-examples/](vendor-examples/).

---

## Included Examples

### 1. Quake Rig-Driven Skeletal Sandbox (`src/quake/`, `kineti-quake`)
Built around a **decoupled physics/bones architecture** where gameplay logic never touches meshes — only `ozz` bone poses and oriented **Jolt Physics** collision shapes:
- **Runtime-Swappable Weighted Skins (`.kskin`):** Press **`M`** (or click HUD radio buttons) at any time to cycle between **`None (Bones + Colliders Only)`**, **`CesiumMan`**, and **`CyberTrooper`** without disturbing physics, AI, or skeletal poses.
- **Animated ↔ Ragdoll ↔ Blend Modes:** Enemies walk grounded on `CharacterVirtual` capsules driven by `walkAnim`, transition into `GroupFilterTable`-isolated `SwingTwistConstraint` ragdolls on death or **`R`**, and blend smoothly back into animation via `ozz::animation::BlendingJob`.
- **Combat, Hitboxes & JSON Levels:** True Quake air-strafing (`CharacterController`), Hitscan (`1`, raycast with per-bone `hitMultiplier` and `2.5x` headshots) and Projectile (`2`, sphere launcher with `ContactListener`), Enemy AI line-of-sight state machine, and data-driven arenas ([assets/quake/levels/test.json](assets/quake/levels/test.json)).
- **Recorded Showcase (`1280x720` `60 fps` H.264 + AAC):** [media/kineti_quake_demo.mp4](media/kineti_quake_demo.mp4).

| Action | Quake Sandbox Controls |
| --- | --- |
| Move / Jump | `W A S D` / `Space` |
| Look / Lock Aim | `Click Canvas` + `Mouse Move` |
| Release Cursor | `Esc` (without exiting) |
| Fire Weapon | `Left Mouse Button` |
| Switch Weapon | `1` (Hitscan Rail) / `2` (Projectile Sphere) |
| Swap Visual Skin Live | `M` (`None` → `CesiumMan` → `CyberTrooper`) |
| Toggle Overlays | `F1` Bones / `F2` Oriented Colliders / `F3` Skin Mesh |
| Ragdoll / Blend / Respawn | `R` (Ragdoll ↔ Recover) / `E` (Respawn Enemies) |

### 2. 3D Table Tennis (`src/pong/`, `include/pong/`, `kineti-pong`)
Complete physics table tennis example on **Bullet Physics** + **Flecs C API** + **SoLoud** + GPU spark particles:
- Hold **`LMB`** / **`RMB`** for Left/Right directional swings with drag-speed power & Magnus topspin/sidespin, `Space` rematch, `Esc` menu, SQLite score persistence, and procedural ping-pong SFX.
- **Recorded Showcase:** [media/kineti_twitter.mp4](media/kineti_twitter.mp4).

---

## Building, Testing & Running with Zig 0.16

### Prerequisites
- **Zig `0.16.0`** (compiles all native and `wasm32-emscripten` static libraries and binaries)
- **Emscripten SDK (`emsdk`)** for `zig build wasm` (default `-Demsdk=C:/Users/manic/Documents/dev-apps/emsdk`)
- Third-party library sources under `vendor/*-src`

### Native Commands
```powershell
# Build everything (kineti-pong, kineti-quake, kineti-import)
zig build -Doptimize=ReleaseFast

# Run examples natively
zig build run-quake
zig build run-pong

# Run all 9 headless Quake skeletal/physics/AI self-tests (no window required)
zig build test-quake -Doptimize=ReleaseFast

# Record synchronized H.264 + AAC demo videos
zig build demo-quake   # -> zig-out/bin/raw_quake_demo.mp4 (12s)
zig build demo-pong    # -> zig-out/bin/raw_demo.mp4 (14s)

# Convert a glTF 2.0 model into baked .ozz + .kskin + rig.json
.\zig-out\bin\kineti-import.exe <input.gltf> <out_dir> <base_name> [--skin-only] [--skin-name <name>] [--verify]
```

### WebAssembly Commands
```powershell
# Compile both examples to WASM with Zig and link via em++ -> web/
zig build wasm -Doptimize=ReleaseFast
# Or build individually:
zig build wasm-quake -Doptimize=ReleaseFast
zig build wasm-pong -Doptimize=ReleaseFast

# Serve the landing page + both WebGL2 apps locally
python -m http.server -d web 8080
```
Open <http://localhost:8080>, or play online at <https://xyzzyapps.github.io/kineti/>.

---

## License & Docs

**Kineti** is licensed under the **PolyForm Noncommercial License 1.0.0** (`Copyright (c) 2026 Xyzzy Apps <xyzzyapps@gmail.com>`). See [LICENSE.md](LICENSE.md). For architectural details, module layout, and asset binary formats, see [SPEC.md](SPEC.md).
