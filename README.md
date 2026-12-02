<p align="center">
  <img src="media/kineti_logo.svg" alt="Kineti Engine" width="560" />
</p>

# Kineti

**Kineti** is a cross-platform C/C++17 2D/3D game engine built **100% with Zig 0.16 (`zig build`)** for both native desktop and WebAssembly / WebGL2 (`em++` link) — zero CMake and zero MSVC required.

**Live WebAssembly Examples (WebGL2):** <https://xyzzyapps.github.io/kineti/>
- **Quake Rig-Driven Skeletal Sandbox:** <https://xyzzyapps.github.io/kineti/quake/>
- **Hades Isometric Training Courtyard:** <https://xyzzyapps.github.io/kineti/hades/>
- **Cowboy Duel (2D Box2D Quick-Draw):** <https://xyzzyapps.github.io/kineti/duel/>
- **3D Table Tennis:** <https://xyzzyapps.github.io/kineti/pong/>

---

## Architecture: Shared Core (`src/core/`)

Gameplay modules never touch meshes or textures directly — they drive bones, joints, and physics colliders, while visual models (`.kskin` 3D skins or 2D vector costumes) attach independently and can be hot-swapped live (`M`):

- **`src/core/` (`namespace kineti`, static lib `kineti_core`):** Shared Jolt Physics wrapper (`PhysicsWorld`, `CharacterController`), `ozz-animation` rig & ragdoll solver (`RigAssets`, `RigInstance`), `.kskin` binary format, dual GL 3.3 / WebGL2 ES 3.0 `DebugRenderer` & `SkinRenderer`, SoLoud procedural `AudioSystem`, and guarded FFmpeg `VideoContext`.
- **Both `kineti-quake` (`src/quake/`) and `kineti-hades` (`src/hades/`)** link `kineti_core` and share the exact same baked rig & `.kskin` assets (`assets/quake/baked/`).
- **`kineti-duel` (`src/duel/`)** applies the same bare-rig separation in 2D using **Box2D 3.0** (`Rig2D`: 8 kinematic bones + detachable hat + revolute-joint ragdoll) with decoupled live-swappable 2D visual skins (`Skin2D`).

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
- **Combat, Hitboxes & JSON Levels:** True Quake air-strafing (`CharacterController`), Hitscan (`1`, raycast with per-bone `hitMultiplier` and `2.5x` headshots) and Projectile (`2`, sphere launcher with `ContactListener`), enemies that face the player and shoot glowing bullets, line-of-sight AI state machine, and data-driven arenas ([assets/quake/levels/test.json](assets/quake/levels/test.json)).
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

### 2. Hades Isometric Training Courtyard (`src/hades/`, `kineti-hades`)
Isometric action courtyard built directly on `src/core/` and the shared Quake rig + `.kskin` assets:
- **Movement & Dash i-Frames:** Screen-aligned isometric `WASD` movement, `Space` burst dash with invulnerability frames + fading ghost trails, and mouse ray-plane aim.
- **Combat & Combos:** `LMB` 3-hit melee cleave combo (escalating arcs/damage), `RMB` Nova radial slam, `Q` Bloodstone projectile cast (`ContactListener`), live DPS & combo counter.
- **Skelly Dummy & Sparring Shades:** Central Skelly dummy ragdolls on KO and auto-reassembles back into animation via `ozz::animation::BlendingJob`; press `T` to toggle active AI Sparring Shades with red telegraph windup circles; press `M` to live-swap skins.

### 3. Cowboy Duel 2D (`src/duel/`, `kineti-duel`)
High-noon 2D standoff built on **Box2D 3.0** + `src/core/audio`:
- **8-Bone Box2D `Rig2D`:** Kinematic pose animation while alive, detachable dynamic spinning cowboy hat (`HAT SHOT!` deals `0` HP damage), crouch dodge (`S`), step dodge (`A`/`D`), pushable crates & rolling tumbleweed, and angle-limited `b2RevoluteJoint` ragdolls on fatal hits.
- **Standoff & Live 2D Skin Swap (`M`):** Wait for the western chime (`DRAW!`; early fire incurs a foul lockout), aim with mouse + `LMB`, reload (`R`), and swap live between `None [Bones+Box2D Colliders]`, `Outlaw vs Sheriff (2D)`, and `Mecha Gunslinger (2D)`.

### 4. 3D Table Tennis (`src/pong/`, `include/pong/`, `kineti-pong`)
Complete physics table tennis example on **Bullet Physics** + **Flecs C API** + **SoLoud** + GPU spark particles:
- Hold **`LMB`** / **`RMB`** for Right / Left directional swings with drag-speed power & Magnus topspin/sidespin, `Space` rematch, `Esc` menu, SQLite score persistence, and procedural ping-pong SFX.
- **Recorded Showcase:** [media/kineti_twitter.mp4](media/kineti_twitter.mp4).

---

## Building, Testing & Running with Zig 0.16

### Prerequisites
- Clone with submodules:
  ```bash
  git clone --recursive https://github.com/xyzzyapps/kineti.git
  ```
- **Zig `0.16.0`** (compiles Windows, Linux, and `wasm32-emscripten` targets)
- **Emscripten SDK (`emsdk`)** for `zig build wasm` (default `-Demsdk=C:/Users/manic/Documents/dev-apps/emsdk`)
- **Linux system dev packages** (native GUI build / `.github/workflows/linux.yml`): `libsdl2-dev libgl1-mesa-dev libglew-dev libavcodec-dev libavformat-dev libavutil-dev libswscale-dev pkg-config`

### Native & Cross-Platform Commands
```powershell
# Build all native executables (kineti-pong, kineti-quake, kineti-hades, kineti-duel, kineti-import)
zig build -Doptimize=ReleaseFast

# Run examples natively
zig build run-quake
zig build run-hades
zig build run-duel
zig build run-pong

# Run all 20 headless engine self-tests (9 Quake + 6 Hades + 5 Cowboy Duel; no window required)
zig build test -Doptimize=ReleaseFast

# Cross-compile headless Linux x86_64 ELF64 binaries from Windows (or macOS)
zig build -Dtarget=x86_64-linux-gnu -Dheadless=true -Dffmpeg=false -Doptimize=ReleaseFast -p zig-out/linux-x86_64

# Record synchronized H.264 + AAC demo videos
zig build demo-quake   # -> zig-out/bin/raw_quake_demo.mp4 (12s)
zig build demo-hades   # -> zig-out/bin/raw_hades_demo.mp4 (12s)
zig build demo-duel    # -> zig-out/bin/raw_duel_demo.mp4 (10s)
zig build demo-pong    # -> zig-out/bin/raw_demo.mp4 (14s)

# Convert a glTF 2.0 model into baked .ozz + .kskin + rig.json
.\zig-out\bin\kineti-import.exe <input.gltf> <out_dir> <base_name> [--skin-only] [--skin-name <name>] [--verify]
```

### WebAssembly Commands
```powershell
# Compile all 4 examples to WASM with Zig and link via em++ -> web/
zig build wasm -Doptimize=ReleaseFast
# Or build individually:
zig build wasm-quake -Doptimize=ReleaseFast
zig build wasm-hades -Doptimize=ReleaseFast
zig build wasm-duel -Doptimize=ReleaseFast
zig build wasm-pong -Doptimize=ReleaseFast

# Serve the landing page + all 4 WebGL2 apps locally
python -m http.server -d web 8080
```
Open <http://localhost:8080>, or play online at <https://xyzzyapps.github.io/kineti/>.

---

## License & Docs

**Kineti** is licensed under the **PolyForm Noncommercial License 1.0.0** (`Copyright (c) 2026 Xyzzy Apps <xyzzyapps@gmail.com>`). See [LICENSE.md](LICENSE.md). For architectural details, module layout, and asset binary formats, see [SPEC.md](SPEC.md).
