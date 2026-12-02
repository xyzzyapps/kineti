# Technical Specification (`SPEC.md`)

Architecture, pure Zig 0.16 build matrix, asset baking pipeline, and subsystem contracts for the **Kineti** engine and its two included examples (`kineti-quake` and `kineti-pong`).

---

## 1. Repository Layout

```text
kineti/
├── build.zig                       # Unified Zig 0.16 build (native + wasm32-emscripten)
├── build.zig.zon                   # Zig package manifest (kineti v0.1.0, min Zig 0.16.0)
├── LICENSE.md                      # PolyForm Noncommercial License 1.0.0 (Xyzzy Apps, 2026)
├── README.md                       # Overview, controls, commands, live URLs
├── SPEC.md                         # Technical architecture & binary formats
├── assets/
│   ├── pong/                       # Font, loading image, WAV audio for Pong
│   └── quake/
│       ├── baked/                  # Baked runtime assets (humanoid_skeleton.ozz, humanoid_anim_0.ozz,
│       │                           #   humanoid_rig.json, cesium_man.kskin, cyber_trooper.kskin)
│       ├── levels/test.json        # Arena walls, dynamic physics boxes, player spawn, enemies
│       └── source/                 # Generated source glTF (cyber_trooper.gltf)
├── include/pong/                   # Headers for 3D Table Tennis (`kineti-pong`)
├── src/
│   ├── pong/                       # 3D Table Tennis implementation (Bullet, Box2D, Flecs, SoLoud)
│   └── quake/                      # Rig-driven skeletal FPS (`kineti-quake`)
│       ├── asset/kskin.h           # Binary `.kskin` weighted mesh header + R/W
│       ├── audio/audio.{h,cpp}     # SoLoud NULLDRIVER + SDL2 stereo callback & capture
│       ├── game/game.{h,cpp}       # Pure bone+collider gameplay, weapons, AI, JSON levels
│       ├── physics/                # Jolt 5.2 wrapper (CastRay, GroupFilterTable, CharacterVirtual)
│       ├── render/                 # Dual GL 3.3 / GLES 3.0 DebugRenderer & SkinRenderer
│       ├── rig/rig.{h,cpp}         # RigAssets, RigInstance (Animated / Ragdoll / Blend)
│       └── main.cpp                # App loop, ImGui HUD, FFmpeg capture, 9 headless `--selftest`s
├── tools/
│   ├── import/main.cpp             # `kineti-import`: Assimp glTF 2.0 -> .ozz + .kskin + rig.json
│   └── gen_cyber_skin.py           # Generates armored cyber_trooper.gltf matching CesiumMan rig
├── media/
│   ├── kineti_quake_demo.mp4       # 1280x720 60fps H.264 + AAC Quake sandbox demo (12.0s)
│   └── kineti_twitter.mp4          # 1280x720 60fps H.264 + AAC Table Tennis demo (14.0s)
├── vendor-config/                  # Generated Assimp/zlib headers & Jolt Emscripten `<type_traits>` prefix
├── vendor-docs/                    # Official README/HTML manuals copied from vendored upstream repos
├── vendor-examples/                # Symlinks into official sample suites inside `vendor/*-src`
└── web/
    ├── index.html                  # Landing page linking `./quake/` and `./pong/`
    ├── pong/{shell.html,index.*}   # Pong Emscripten WebGL2 bundle
    └── quake/{shell.html,index.*}  # Quake Emscripten WebGL2 bundle (+ preloaded `index.data`)
```

---

## 2. Zig 0.16 Build Matrix ([build.zig](build.zig))

All C/C++ third-party dependencies and application targets compile directly via Zig's Clang driver (no CMake or MSVC):

| Target / Library | Native (`zig build`) | WebAssembly (`zig build wasm`) | Notes |
| --- | --- | --- | --- |
| `sdl2`, `glew` | Zig-compiled static `.lib` | Emscripten `-sUSE_SDL=2 -sFULL_ES3=1` | GL 3.3 Core natively, WebGL2 ES 3.0 in browser |
| `jolt` (`5.2.0`) | `JobSystemThreadPool` | `JobSystemSingleThreaded` + `-include vendor-config/jolt_wasm_prefix.h` | Identical `joltDefines` (`-DJPH_ENABLE_ASSERTS` in Debug) shared by lib & consumer |
| `ozz_runtime` | SSE/native SIMD | `-DOZZ_BUILD_SIMD_REF` (scalar) | Base + Animation Runtime + Geometry Runtime |
| `ozz_offline`, `assimp` (`5.3.0`) | Linked into `kineti-import` | Not shipped to browser | Assimp compiled with glTF 2.0 importer only + `ASSIMP_BUILD_NO_EXPORT` |
| `bullet` (`3.25`), `box2d` (`v3.0`), `flecs` (`v4.0`), `sqlite3` (`3.45`), `soloud`, `imgui` | Static libs | Static libs (`-fno-exceptions`) | Shared `buildCommonLibs(ctx)` builder |

Build & verification steps exposed by `build.zig`:
- `zig build` — installs `kineti-pong`, `kineti-quake`, `kineti-import`, FFmpeg DLLs (Windows), `assets/pong/`, and `assets/quake/`.
- `zig build run-quake` / `zig build run-pong` — runs either example natively with `zig-out/bin` as working directory.
- `zig build test-quake` — runs `kineti-quake --selftest` headless suite (no OpenGL context needed).
- `zig build demo-quake` / `zig build demo-pong` — records deterministic offline H.264 + AAC MP4 captures.
- `zig build wasm` (or `wasm-quake` / `wasm-pong`) — cross-compiles `.o`/`.a` with Zig and links via `em++` (preloading `assets/quake/baked` & `assets/quake/levels` into `web/quake/index.data`).

---

## 3. Quake Rig-Driven & Swappable Skin Architecture

### 3.1 Gameplay ↔ Skin Decoupling
- `src/quake/game/` contains **zero mesh, texture, or `.kskin` includes**.
- Every enemy holds:
  1. `CharacterController mover` (`JPH::CharacterVirtual` colliding against `STATIC | DYNAMIC`, explicitly ignoring `Layers::ENEMY_COLLIDER` so ragdoll capsules/boxes never lift the mover off the floor).
  2. `RigInstance rig` driving `ozz::animation::Skeleton` + `SamplingJob` + `BlendingJob` + `LocalToModelJob`, synced with `ENEMY_COLLIDER` bodies grouped via `JPH::GroupFilterTable` (zero intra-character self-collision).
- Rendering layers compose independently in `src/quake/main.cpp`:
  - **Bones:** line segments from `worldBoneMatrices[parent]` to `worldBoneMatrices[child]`.
  - **Oriented Colliders:** Jolt `BoxShape`/`SphereShape` bodies rendered with live world position & quaternion rotation (`DebugRenderer::drawOrientedBox`, `drawOrientedSphere`).
  - **Optional Weighted Skin (`SkinRenderer`):** draws any loaded `.kskin` whose joint names match the rig's `ozz::animation::Skeleton`, uploading `uBones[k] = worldBones[ozzIdx] * inverseBind[k]` and integer joint attributes via `glVertexAttribIPointer`.

### 3.2 Modes (`RigInstance::Mode`)
- **`Animated`:** Samples `humanoid_anim_0.ozz` scaled by horizontal mover velocity and updates kinematic collider transforms to track `worldBones * localOffset`.
- **`Ragdoll`:** Switches collider bodies to `Dynamic`, creates `SwingTwistConstraint`s anchored at child joint world pivots (zero initial violation), applies hit impulse at impact world point, and derives `worldBones` back from live collider transforms (`bodyWorld * inverse(localOffset)`).
- **`Blend`:** Converts ragdoll `worldBones` back to joint-local transforms, switches bodies back to `Kinematic`, and blends `ragdollLocals -> animLocals` with `ozz::animation::BlendingJob` (`threshold = 0.01f`).

### 3.3 Asset Pipeline (`tools/import/main.cpp` & `.kskin` Format)
- Resolves glTF node hierarchies (including unnamed glTF nodes such as `CesiumMan`) onto canonical joint names shared identically across `<base>_skeleton.ozz`, `<base>_anim_<i>.ozz`, `<base>_rig.json`, and `<skin>.kskin`.
- Fills un-keyed animation channels (e.g., Z-up-to-Y-up scene root nodes) from rest-pose transforms so exported animations preserve upright Y-up orientation.
- Auto-generates `<base>_rig.json` joint-local colliders from dominant vertex weights, tagging the highest-Y collider as head (`hitMultiplier = 2.5`, `isHead = true`), plus ancestor `SwingTwistConstraint` topology.
- **`kskin::Vertex` (56 bytes):** `pos[3]`, `nrm[3]`, `uv[2]`, `uint16_t joints[4]`, normalized `float weights[4]`, serialized with magic `0x4E4B534B` (`"KSKN"`), joint name palette (<= 64), column-major `inverseBind` matrices, indices, and optional embedded PNG/JPEG bytes.

### 3.4 Headless Verification Suite (`kineti-quake --selftest`)
All 9 tests run deterministically without a window or OpenGL context:
1. `test_import_and_ozz` — verifies 100% joint name binding of `cesium_man.kskin` & `cyber_trooper.kskin` against `humanoid_skeleton.ozz`.
2. `test_ragdoll_stability` — steps forceful ragdoll 180 ticks; asserts finite non-exploded bone poses.
3. `test_hitscan_headshot_and_ragdoll` — raycasts head collider; asserts `>= 2.0x` multiplier, lethal damage, and `Animated -> Ragdoll` transition.
4. `test_blend_mode` — transitions `Ragdoll -> Blend -> Animated` via `BlendingJob`; asserts unit/finite poses.
5. `test_ai_line_of_sight` — confirms unobstructed AI activation and static-wall occlusion.
6. `test_fire_rate` — holds fire 1.0s; verifies expected shot cadence (no double-clock regression).
7. `test_skin_swap_preserves_physics` — verifies zero bone/physics divergence across different active skins.
8. `test_enemy_grounded` — steps 120 ticks and asserts enemies stay grounded flush at floor `Y = 0` (`lowestBoneY` near `0`).
9. `test_ai_active_movement` — steps 180 ticks (3.0s) and asserts every enemy actively moves `>= 6.0 m` via waypoint patrol, pursuit, obstacle avoidance, and circle-strafing.
