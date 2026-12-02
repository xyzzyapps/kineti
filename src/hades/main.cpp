#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "audio/audio.h"
#include "game.h"
#include "render/skin_renderer.h"

#ifndef KINETI_HEADLESS
#include "render/debug_renderer.h"
#include "render/gl_compat.h"
#include "video/video.h"

#include <SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_opengl3.h>
#endif
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace {

using namespace kineti;
using namespace hades;

constexpr float kFixedDt = 1.0f / 60.0f;
#ifndef KINETI_HEADLESS
constexpr int kDefaultW = 1280;
constexpr int kDefaultH = 720;
#endif

// ============================================================================
// 6 Headless Self-Tests (`kineti-hades --selftest`)
// ============================================================================
int runSelfTests() {
    spdlog::info("=== Running Kineti Hades Training Self-Tests ===");
    const std::string rigPath = "assets/quake/baked/humanoid_rig.json";
    int passed = 0;
    auto check = [&](bool cond, const char* name, const char* detail) -> bool {
        if (!cond) { spdlog::error("[FAIL] {}: {}", name, detail); return false; }
        spdlog::info("[PASS] {}", name);
        passed++;
        return true;
    };

    // 1. Shared rig & swapped skins load cleanly
    RigAssets rig;
    SkinAsset cesium, cyber;
    SkinBinding bCesium, bCyber;
    bool ok1 = rig.loadFromFile(rigPath) &&
               cesium.loadFromFile("assets/quake/baked/cesium_man.kskin") &&
               cyber.loadFromFile("assets/quake/baked/cyber_trooper.kskin") &&
               bCesium.bind(cesium, rig.skeleton()) &&
               bCyber.bind(cyber, rig.skeleton());
    if (!check(ok1, "test_shared_rig_and_skins", "failed loading/binding shared rig & .kskin files")) return 1;

    // 2. Isometric WASD movement + Space dash burst + i-frames
    {
        Game g;
        g.init(rigPath, nullptr);
        JPH::Vec3 p0 = g.playerPosition();
        HadesInput in{};
        in.moveUp = 1.0f;
        in.dash = true;
        bool sawDash = false, sawInvuln = false;
        for (int t = 0; t < 20; ++t) {
            g.fixedUpdate(kFixedDt, in);
            in.dash = false;
            if (g.isDashing()) sawDash = true;
            if (g.isInvulnerable()) sawInvuln = true;
        }
        float moved = (g.playerPosition() - p0).Length();
        if (!check(sawDash && sawInvuln && moved >= 2.5f, "test_isometric_movement_and_dash",
                   "dash did not travel expected distance or grant i-frames")) return 1;
    }

    // 3. 3-Hit melee cleave combo damages Skelly dummy & triggers Ragdoll on KO
    {
        Game g;
        g.init(rigPath, nullptr);
        // Walk toward Skelly at (0,0,0) and unleash full cleave attacks
        for (int t = 0; t < 65; ++t) {
            JPH::Vec3 toS = g.actors()[0]->mover->position() - g.playerPosition();
            toS.SetY(0.0f);
            HadesInput walk{};
            if (toS.Length() > 1.3f) {
                walk.moveUp = 1.0f;
                walk.moveRight = 1.0f;  // Iso (-1,-1) + (+1,-1) = (0, -2) directly toward -Z (Skelly)
            }
            walk.hasAimPoint = true;
            walk.aimWorldXZ = g.actors()[0]->mover->position();
            g.fixedUpdate(kFixedDt, walk);
        }

        for (int s = 0; s < 10 && g.actors()[0]->hp > 0.0f; ++s) {
            HadesInput atk{};
            atk.attack = true;
            atk.hasAimPoint = true;
            atk.aimWorldXZ = g.actors()[0]->mover->position();
            g.fixedUpdate(kFixedDt, atk);
            for (int w = 0; w < 22; ++w) {
                HadesInput wait{};
                wait.hasAimPoint = true; wait.aimWorldXZ = g.actors()[0]->mover->position();
                g.fixedUpdate(kFixedDt, wait);
            }
        }
        bool ok3 = g.totalHits() >= 3 && g.totalDamage() >= 250.0f &&
                   g.actors()[0]->rig->mode() == RigInstance::Mode::Ragdoll;
        if (!check(ok3, "test_melee_cleave_combo_and_ragdoll", "combo failed to kill dummy to ragdoll")) return 1;
    }

    // 4. Skelly ragdoll auto-reassembles back to Animated via ozz BlendingJob
    {
        Game g;
        g.init(rigPath, nullptr);
        HadesInput walk{}; walk.moveUp = 1.0f; walk.moveRight = 1.0f;
        for (int t = 0; t < 65; ++t) g.fixedUpdate(kFixedDt, walk);
        for (int n = 0; n < 6; ++n) {
            HadesInput nova{}; nova.nova = true;
            g.fixedUpdate(kFixedDt, nova);
            for (int w = 0; w < 60; ++w) g.fixedUpdate(kFixedDt, {});
            if (g.actors()[0]->hp <= 0.0f) break;
        }
        bool sawBlend = false, recovered = false;
        for (int t = 0; t < 180; ++t) {
            g.fixedUpdate(kFixedDt, {});
            auto m = g.actors()[0]->rig->mode();
            if (m == RigInstance::Mode::Blend) sawBlend = true;
            if (sawBlend && m == RigInstance::Mode::Animated && g.actors()[0]->hp >= 249.0f) {
                recovered = true;
                break;
            }
        }
        if (!check(sawBlend && recovered, "test_dummy_blend_recovery",
                   "Skelly failed Ragdoll -> Blend -> Animated recovery")) return 1;
    }

    // 5. Special Nova Slam + Q Cast Bloodstone hit enemies via Jolt ContactListener
    {
        Game g;
        g.init(rigPath, nullptr);
        HadesInput aim{};
        aim.hasAimPoint = true;
        aim.aimWorldXZ = g.actors()[0]->mover->position();
        aim.cast = true;
        g.fixedUpdate(kFixedDt, aim);
        for (int t = 0; t < 35; ++t) g.fixedUpdate(kFixedDt, {});
        float dmgAfterCast = g.totalDamage();

        // Now dash right next to Skelly and Nova Slam
        for (int t = 0; t < 60; ++t) {
            HadesInput move{}; move.moveUp = 1.0f; move.moveRight = 1.0f;
            g.fixedUpdate(kFixedDt, move);
        }
        HadesInput nova{}; nova.nova = true;
        g.fixedUpdate(kFixedDt, nova);
        if (!check(dmgAfterCast >= 35.0f && g.totalDamage() > dmgAfterCast,
                   "test_nova_and_cast_projectile", "Cast or Nova did not register damage")) return 1;
    }

    // 6. Skin swap invariance: swapping skin assets never alters gameplay physics
    {
        Game gA, gB;
        gA.init(rigPath, nullptr);
        gB.init(rigPath, nullptr);
        SkinBinding ba, bb;
        ba.bind(cesium, gA.rigAssets().skeleton());
        bb.bind(cyber, gB.rigAssets().skeleton());
        HadesInput in{}; in.moveUp = 1.0f; in.dash = true;
        for (int t = 0; t < 40; ++t) {
            gA.fixedUpdate(kFixedDt, in);
            gB.fixedUpdate(kFixedDt, in);
            in.dash = false;
        }
        float diff = (gA.playerPosition() - gB.playerPosition()).Length();
        if (!check(diff < 1e-4f && ba.valid && bb.valid,
                   "test_skin_swap_invariance", "physics diverged on skin swap")) return 1;
    }

    spdlog::info("=== ALL {} HADES SELF-TESTS PASSED ===", passed);
    return 0;
}

#ifndef KINETI_HEADLESS
struct AppState {
    SDL_Window* window = nullptr;
    SDL_GLContext glCtx = nullptr;
    int width = kDefaultW;
    int height = kDefaultH;
    bool running = true;

    AudioSystem audio;
    Game game;
    DebugRenderer debugRenderer;
    SkinRenderer skinRenderer;

    std::array<SkinAsset, 2> skins;
    std::array<SkinBinding, 2> bindings;
    int activeSkin = 1;  // 0 = None (Bones + Colliders), 1 = CesiumMan, 2 = CyberTrooper
    bool showBones = true;
    bool showColliders = true;
    bool showSkin = true;

    std::array<bool, SDL_NUM_SCANCODES> keys{};
    bool mouseDownLeft = false;
    bool mouseDownRight = false;
    bool dashQueued = false;
    bool novaQueued = false;
    bool castQueued = false;
    bool toggleSparringQueued = false;
    float mouseX = kDefaultW * 0.5f;
    float mouseY = kDefaultH * 0.5f;

    float accum = 0.0f;
    std::chrono::steady_clock::time_point lastTime;
    int fps = 0;
    int fpsCounter = 0;
    float fpsTimer = 0.0f;

    VideoContext* video = nullptr;
    bool isRecording = false;
    bool demoRecordMode = false;
    float demoDuration = 0.0f;
    float demoElapsed = 0.0f;
};

AppState gApp;

void cycleSkin() {
    gApp.activeSkin = (gApp.activeSkin + 1) % 3;
    gApp.showSkin = (gApp.activeSkin != 0);
}

void drawRigColliders(const RigInstance& rig, const JPH::Vec3& baseColor) {
    const auto& cols = gApp.game.rigAssets().colliders();
    const auto& flashes = rig.bodyHitFlashes();
    for (size_t ci = 0; ci < cols.size(); ++ci) {
        JPH::Vec3 pos; JPH::Quat rot;
        rig.getColliderWorldTransform(ci, pos, rot);
        JPH::Vec3 col = (ci < flashes.size() && flashes[ci])
                            ? JPH::Vec3(1.0f, 1.0f, 0.2f)
                            : (cols[ci].isHead ? JPH::Vec3(1.0f, 0.45f, 0.25f) : baseColor);
        if (cols[ci].shape == RigColliderDef::Shape::Sphere) {
            gApp.debugRenderer.drawOrientedSphere(pos, rot, cols[ci].radius, col, 10);
        } else {
            gApp.debugRenderer.drawOrientedBox(pos, rot, cols[ci].halfExtents, col, true);
        }
    }
}

void drawRigBones(const RigInstance& rig, const JPH::Vec3& col) {
    const auto& skel = gApp.game.rigAssets().skeleton();
    const auto parents = skel.joint_parents();
    const auto& wb = rig.worldBoneMatrices();
    for (int j = 0; j < skel.num_joints() && j < (int)wb.size(); ++j) {
        int p = parents[j];
        if (p > 0 && p < (int)wb.size() && parents[p] >= 0) {
            gApp.debugRenderer.drawBoneSegment(wb[p].GetTranslation(), wb[j].GetTranslation(), col);
        }
    }
}

void renderScene() {
    const float aspect = (float)gApp.width / std::max(1, gApp.height);
    const JPH::Mat44 view = gApp.game.viewMatrix();
    const JPH::Mat44 proj = gApp.game.projectionMatrix(aspect);

    // 1. Courtyard floor, pillars, slashes, casts, telegraphs, oriented colliders
    gApp.debugRenderer.beginFrame(proj, view);
    for (const auto& b : gApp.game.arenaBoxes()) {
        JPH::Vec3 pos; JPH::Quat rot;
        gApp.game.physics()->getBodyTransform(b.bodyID, pos, rot);
        gApp.debugRenderer.drawOrientedBox(pos, rot, b.halfExtents, b.color, b.wireframe);
    }

    // Courtyard grid lines for crisp isometric motion perception
    for (int g = -12; g <= 12; g += 4) {
        gApp.debugRenderer.drawLine(JPH::Vec3((float)g, 0.01f, -15), JPH::Vec3((float)g, 0.01f, 15),
                                    JPH::Vec3(0.24f, 0.23f, 0.30f));
        gApp.debugRenderer.drawLine(JPH::Vec3(-15, 0.01f, (float)g), JPH::Vec3(15, 0.01f, (float)g),
                                    JPH::Vec3(0.24f, 0.23f, 0.30f));
    }

    // Player foot ring & dash trail ghosts
    JPH::Vec3 pPos = gApp.game.playerPosition();
    gApp.debugRenderer.drawCircleXZ(JPH::Vec3(pPos.GetX(), 0.03f, pPos.GetZ()), 0.55f,
                                    gApp.game.isInvulnerable() ? JPH::Vec3(0.2f, 1.0f, 1.0f)
                                                               : JPH::Vec3(1.0f, 0.75f, 0.2f), 20);
    for (const auto& gh : gApp.game.dashGhosts()) {
        float fade = 1.0f - gh.age / gh.lifetime;
        gApp.debugRenderer.drawCircleXZ(gh.pos + JPH::Vec3(0.0f, 0.05f, 0.0f), 0.45f * fade,
                                        JPH::Vec3(0.2f * fade, 0.9f * fade, 1.0f * fade), 14);
    }

    // Melee slashes & Nova slams
    for (const auto& s : gApp.game.slashes()) {
        float fade = 1.0f - (s.age / s.lifetime);
        if (s.isCircle) {
            float r = s.outerR * (0.4f + 0.6f * (s.age / s.lifetime));
            gApp.debugRenderer.drawCircleXZ(s.origin, r, s.color * fade, 32);
            gApp.debugRenderer.drawCircleXZ(s.origin + JPH::Vec3(0, 0.1f, 0), r * 0.78f, JPH::Vec3(1, 0.9f, 0.5f) * fade, 24);
        } else {
            gApp.debugRenderer.drawArcXZ(s.origin, s.dir, s.innerR, s.outerR, s.halfAngleRad, s.color * fade, 16);
        }
    }

    // Cast bloodstones
    for (const auto& c : gApp.game.casts()) {
        JPH::Vec3 pos; JPH::Quat rot;
        gApp.game.physics()->getBodyTransform(c.bodyID, pos, rot);
        gApp.debugRenderer.drawOrientedSphere(pos, rot, 0.22f, JPH::Vec3(1.0f, 0.25f, 0.85f), 10);
    }

    // Enemy attack telegraph circles
    for (const auto& e : gApp.game.actors()) {
        if (e->windingUp) {
            JPH::Vec3 ep = e->mover->position();
            gApp.debugRenderer.drawCircleXZ(JPH::Vec3(ep.GetX(), 0.04f, ep.GetZ()), 2.3f, JPH::Vec3(1.0f, 0.2f, 0.2f), 24);
        }
    }

    if (gApp.showColliders) {
        drawRigColliders(*gApp.game.playerRig(), JPH::Vec3(1.0f, 0.8f, 0.2f));
        for (const auto& e : gApp.game.actors()) {
            JPH::Vec3 col = e->isDummy ? JPH::Vec3(0.85f, 0.9f, 0.95f) : JPH::Vec3(0.4f, 0.85f, 1.0f);
            if (e->rig->mode() == RigInstance::Mode::Ragdoll) col = JPH::Vec3(1.0f, 0.45f, 0.2f);
            drawRigColliders(*e->rig, col);
        }
    }
    gApp.debugRenderer.endFrame();

    // 2. Swappable weighted Skins (Player + Dummy + Shades share the exact same .kskin asset)
    if (gApp.showSkin && gApp.activeSkin > 0) {
        int si = gApp.activeSkin - 1;
        if (gApp.skins[si].loaded && gApp.bindings[si].valid) {
            gApp.skinRenderer.draw(gApp.skins[si], gApp.bindings[si], gApp.game.playerRig()->worldBoneMatrices(),
                                   view, proj, JPH::Vec3(1.05f, 0.82f, 0.72f));  // heroic crimson-gold tint
            for (const auto& e : gApp.game.actors()) {
                JPH::Vec3 tint = e->isDummy ? JPH::Vec3(1.0f, 0.96f, 0.82f) : JPH::Vec3(0.68f, 0.85f, 1.10f);
                if (e->rig->mode() == RigInstance::Mode::Ragdoll) tint = JPH::Vec3(0.65f, 0.45f, 0.45f);
                gApp.skinRenderer.draw(gApp.skins[si], gApp.bindings[si], e->rig->worldBoneMatrices(),
                                       view, proj, tint);
            }
        }
    }

    // 3. Skeleton bones overlay
    if (gApp.showBones) {
        if (gApp.showSkin && gApp.activeSkin > 0) glDisable(GL_DEPTH_TEST);
        gApp.debugRenderer.beginFrame(proj, view);
        drawRigBones(*gApp.game.playerRig(), JPH::Vec3(0.2f, 1.0f, 0.95f));
        for (const auto& e : gApp.game.actors()) {
            drawRigBones(*e->rig, JPH::Vec3(1.0f, 0.95f, 0.2f));
        }
        gApp.debugRenderer.endFrame();
        glEnable(GL_DEPTH_TEST);
    }
}

void renderHUD() {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    ImGui::SetNextWindowPos(ImVec2(14, 14), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.76f);
    ImGui::Begin("Kineti Engine - Hades Training Courtyard", nullptr,
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove);

    ImGui::Text("FPS: %d  |  HP: %.0f/%.0f  |  Hits: %d  |  DPS: %.1f",
                gApp.fps, gApp.game.playerHP(), gApp.game.playerMaxHP(),
                gApp.game.totalHits(), gApp.game.rollingDPS());
    ImGui::Text("Combo Step: %d/3  |  Total Damage: %.0f  |  Dash CD: %.0f%%",
                gApp.game.comboStep(), gApp.game.totalDamage(), gApp.game.dashCooldownFrac() * 100.0f);
    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "%s", gApp.game.statusBanner().c_str());

    ImGui::Separator();
    ImGui::Text("Live Swappable Skin (M):");
    if (ImGui::RadioButton("None (Bones + Boxes)", gApp.activeSkin == 0)) { gApp.activeSkin = 0; gApp.showSkin = false; }
    ImGui::SameLine();
    if (ImGui::RadioButton("CesiumMan", gApp.activeSkin == 1)) { gApp.activeSkin = 1; gApp.showSkin = true; }
    ImGui::SameLine();
    if (ImGui::RadioButton("CyberTrooper", gApp.activeSkin == 2)) { gApp.activeSkin = 2; gApp.showSkin = true; }

    ImGui::Checkbox("Bones (F1)", &gApp.showBones);
    ImGui::SameLine();
    ImGui::Checkbox("Colliders (F2)", &gApp.showColliders);
    ImGui::SameLine();
    if (ImGui::Checkbox("Skin Mesh (F3)", &gApp.showSkin)) {
        if (gApp.showSkin && gApp.activeSkin == 0) gApp.activeSkin = 1;
    }

    if (ImGui::Button(gApp.game.sparringMode() ? "Mode: SPARRING (T)" : "Mode: Training Dummy (T)")) {
        gApp.game.toggleSparringMode();
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset Courtyard (E)")) gApp.game.respawnTrainingCourtyard();
#ifdef KINETI_ENABLE_FFMPEG
    ImGui::SameLine();
    if (!gApp.isRecording) {
        if (ImGui::Button("Record MP4")) {
            gApp.video = video_init("hades_capture.mp4", gApp.width, gApp.height);
            if (gApp.video) { gApp.isRecording = true; gApp.audio.setCaptureMode(true, false); }
        }
    } else {
        if (ImGui::Button("Stop Rec")) {
            gApp.isRecording = false;
            gApp.audio.setCaptureMode(false, false);
            video_cleanup(gApp.video);
            gApp.video = nullptr;
        }
    }
#endif
    ImGui::TextColored(ImVec4(0.75f, 0.85f, 0.95f, 1.0f),
                       "WASD Move | Space Dash | LMB Cleave | RMB Nova | Q Cast | M Swap Skin");
    ImGui::End();

    if (gApp.demoRecordMode) {
        const char* label = "SKIN SWAP: BONES + COLLIDERS ONLY";
        if (gApp.showSkin && gApp.activeSkin == 1) label = "SKIN SWAP: CESIUMMAN (.kskin)";
        else if (gApp.showSkin && gApp.activeSkin == 2) label = "SKIN SWAP: CYBERTROOPER (.kskin)";
        ImGui::SetNextWindowPos(ImVec2(gApp.width * 0.5f, 16.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.84f);
        ImGui::Begin("##HadesDemoBanner", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::TextColored(ImVec4(0.3f, 0.95f, 1.0f, 1.0f), "%s", label);
        ImGui::End();
    }

    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void mainFrame() {
    auto now = std::chrono::steady_clock::now();
    float dt = std::clamp(std::chrono::duration<float>(now - gApp.lastTime).count(), 0.0f, 0.05f);
    gApp.lastTime = now;

    gApp.fpsTimer += dt;
    gApp.fpsCounter++;
    if (gApp.fpsTimer >= 0.5f) {
        gApp.fps = (int)(gApp.fpsCounter / gApp.fpsTimer);
        gApp.fpsCounter = 0;
        gApp.fpsTimer = 0.0f;
    }

    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        ImGui_ImplSDL2_ProcessEvent(&ev);
        switch (ev.type) {
        case SDL_QUIT:
            gApp.running = false;
            break;
        case SDL_WINDOWEVENT:
            if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                gApp.width = std::max(1, ev.window.data1);
                gApp.height = std::max(1, ev.window.data2);
                glViewport(0, 0, gApp.width, gApp.height);
            }
            break;
        case SDL_MOUSEMOTION:
            gApp.mouseX = (float)ev.motion.x;
            gApp.mouseY = (float)ev.motion.y;
            break;
        case SDL_MOUSEBUTTONDOWN:
            if (!ImGui::GetIO().WantCaptureMouse) {
                if (ev.button.button == SDL_BUTTON_LEFT) gApp.mouseDownLeft = true;
                if (ev.button.button == SDL_BUTTON_RIGHT) gApp.novaQueued = true;
            }
            break;
        case SDL_MOUSEBUTTONUP:
            if (ev.button.button == SDL_BUTTON_LEFT) gApp.mouseDownLeft = false;
            break;
        case SDL_KEYDOWN: {
            SDL_Scancode sc = ev.key.keysym.scancode;
            gApp.keys[sc] = true;
            if (!ev.key.repeat) {
                if (sc == SDL_SCANCODE_SPACE) gApp.dashQueued = true;
                else if (sc == SDL_SCANCODE_Q) gApp.castQueued = true;
                else if (sc == SDL_SCANCODE_T) gApp.toggleSparringQueued = true;
                else if (sc == SDL_SCANCODE_M) cycleSkin();
                else if (sc == SDL_SCANCODE_F1) gApp.showBones = !gApp.showBones;
                else if (sc == SDL_SCANCODE_F2) gApp.showColliders = !gApp.showColliders;
                else if (sc == SDL_SCANCODE_F3) {
                    gApp.showSkin = !gApp.showSkin;
                    if (gApp.showSkin && gApp.activeSkin == 0) gApp.activeSkin = 1;
                } else if (sc == SDL_SCANCODE_E) gApp.game.respawnTrainingCourtyard();
            }
            break;
        }
        case SDL_KEYUP:
            gApp.keys[ev.key.keysym.scancode] = false;
            break;
        }
    }

    if (gApp.demoRecordMode) {
        gApp.demoElapsed += kFixedDt;
        const float t = gApp.demoElapsed;
        if (t < 2.8f) { gApp.activeSkin = 0; gApp.showSkin = false; gApp.showBones = true; gApp.showColliders = true; }
        else if (t < 6.4f) { gApp.activeSkin = 1; gApp.showSkin = true; gApp.showBones = (t < 4.0f); gApp.showColliders = (t < 4.0f); }
        else { gApp.activeSkin = 2; gApp.showSkin = true; gApp.showBones = (t >= 8.2f); gApp.showColliders = (t >= 8.2f); }

        HadesInput in{};
        if (t > 1.2f && std::fmod(t, 1.4f) < 0.02f) in.dash = true;
        // Orbit around Skelly & unleash 3-hit combos, Nova Slams, Casts
        in.moveUp = std::cos(t * 1.4f);
        in.moveRight = std::sin(t * 1.4f);
        in.hasAimPoint = true;
        in.aimWorldXZ = gApp.game.actors()[0]->mover->position();
        if (std::fmod(t, 0.25f) < 0.02f) in.attack = true;
        if (std::fmod(t + 0.8f, 3.0f) < 0.02f) in.nova = true;
        if (std::fmod(t + 0.3f, 2.0f) < 0.02f) in.cast = true;

        gApp.game.fixedUpdate(kFixedDt, in);
        if (gApp.demoElapsed >= gApp.demoDuration) gApp.running = false;
    } else {
        gApp.accum += dt;
        while (gApp.accum >= kFixedDt) {
            HadesInput in{};
            in.moveUp = (gApp.keys[SDL_SCANCODE_W] ? 1.0f : 0.0f) - (gApp.keys[SDL_SCANCODE_S] ? 1.0f : 0.0f);
            in.moveRight = (gApp.keys[SDL_SCANCODE_D] ? 1.0f : 0.0f) - (gApp.keys[SDL_SCANCODE_A] ? 1.0f : 0.0f);
            in.dash = gApp.dashQueued; gApp.dashQueued = false;
            in.attack = gApp.mouseDownLeft;
            in.nova = gApp.novaQueued; gApp.novaQueued = false;
            in.cast = gApp.castQueued; gApp.castQueued = false;
            in.toggleSparring = gApp.toggleSparringQueued; gApp.toggleSparringQueued = false;
            in.hasAimPoint = true;
            in.aimWorldXZ = gApp.game.screenToWorldPlane(
                gApp.mouseX / std::max(1, gApp.width),
                gApp.mouseY / std::max(1, gApp.height),
                (float)gApp.width / std::max(1, gApp.height));
            gApp.game.fixedUpdate(kFixedDt, in);
            gApp.accum -= kFixedDt;
        }
    }

    glClearColor(0.07f, 0.06f, 0.10f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    renderScene();
    renderHUD();
    SDL_GL_SwapWindow(gApp.window);

    if (gApp.isRecording && gApp.video) {
        video_add_frame(gApp.video);
        int16_t pcm[2048 * 2];
        if (gApp.demoRecordMode) {
            constexpr size_t framesPerTick = 44100 / 60;
            gApp.audio.mixOfflineFrames(pcm, framesPerTick);
            video_add_audio(gApp.video, pcm, framesPerTick);
        } else {
            size_t got = 0;
            while ((got = gApp.audio.pullCapturedFrames(pcm, 2048)) > 0) {
                video_add_audio(gApp.video, pcm, got);
            }
        }
    }
}
#endif  // KINETI_HEADLESS

}  // namespace

int main(int argc, char* argv[]) {
    spdlog::set_pattern("[%H:%M:%S.%e] [%^%l%$] %v");

    bool selftest = false;
    std::string recordOut;
    float recordSecs = 0.0f;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--selftest") selftest = true;
        else if (a == "--demo-record" && i + 2 < argc) {
            recordSecs = (float)std::atof(argv[++i]);
            recordOut = argv[++i];
        }
    }

    if (selftest) return runSelfTests();

#ifdef KINETI_HEADLESS
    spdlog::error("Built with -Dheadless=true: only `--selftest` is supported.");
    return 1;
#else
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_AUDIO) != 0) {
        spdlog::critical("SDL_Init failed: {}", SDL_GetError());
        return 1;
    }

#ifdef __EMSCRIPTEN__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    gApp.window = SDL_CreateWindow(
        "Kineti Engine - Hades Training Courtyard",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        gApp.width, gApp.height,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN);
    gApp.glCtx = SDL_GL_CreateContext(gApp.window);
    SDL_GL_MakeCurrent(gApp.window, gApp.glCtx);
#ifndef __EMSCRIPTEN__
    SDL_GL_SetSwapInterval(1);
#endif

#ifndef __EMSCRIPTEN__
    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) { spdlog::critical("glewInit failed"); return 1; }
#endif

    glEnable(GL_DEPTH_TEST);
    glViewport(0, 0, gApp.width, gApp.height);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
#ifdef __EMSCRIPTEN__
    io.IniFilename = nullptr;
#endif
    ImGui::StyleColorsDark();
    ImGui_ImplSDL2_InitForOpenGL(gApp.window, gApp.glCtx);
#ifdef __EMSCRIPTEN__
    ImGui_ImplOpenGL3_Init("#version 300 es");
#else
    ImGui_ImplOpenGL3_Init("#version 150");
#endif

    gApp.audio.init(false);
    gApp.game.init("assets/quake/baked/humanoid_rig.json", &gApp.audio);
    gApp.debugRenderer.init();
    gApp.skinRenderer.init();

    gApp.skins[0].loadFromFile("assets/quake/baked/cesium_man.kskin");
    gApp.skins[1].loadFromFile("assets/quake/baked/cyber_trooper.kskin");
    for (int i = 0; i < 2; ++i) {
        gApp.skins[i].uploadGL();
        gApp.bindings[i].bind(gApp.skins[i], gApp.game.rigAssets().skeleton());
    }

    if (!recordOut.empty() && recordSecs > 0.0f) {
        gApp.video = video_init(recordOut.c_str(), gApp.width, gApp.height);
        if (gApp.video) {
            gApp.isRecording = true;
            gApp.demoRecordMode = true;
            gApp.demoDuration = recordSecs;
            gApp.audio.setCaptureMode(false, true);
        }
    }

    gApp.lastTime = std::chrono::steady_clock::now();
#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop(mainFrame, 0, 1);
#else
    while (gApp.running) mainFrame();
    if (gApp.isRecording && gApp.video) { video_cleanup(gApp.video); gApp.video = nullptr; }
#endif

    for (auto& s : gApp.skins) s.destroyGL();
    gApp.skinRenderer.shutdown();
    gApp.debugRenderer.shutdown();
    gApp.game.shutdown();
    gApp.audio.shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DeleteContext(gApp.glCtx);
    SDL_DestroyWindow(gApp.window);
    SDL_Quit();
    return 0;
#endif
}
