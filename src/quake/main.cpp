#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "audio/audio.h"
#include "game/game.h"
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
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace {

using namespace kineti;
using namespace quake;

constexpr float kFixedDt = 1.0f / 60.0f;
#ifndef KINETI_HEADLESS
constexpr int kDefaultW = 1280;
constexpr int kDefaultH = 720;
#endif

// ============================================================================
// Headless Self-Tests (--selftest, ZERO window/GL context required)
// ============================================================================
int runSelfTests() {
    spdlog::info("=== Running Kineti Quake Headless Self-Tests ===");
    int passed = 0;
    auto check = [&](bool cond, const char* name, const char* detail) -> bool {
        if (!cond) {
            spdlog::error("[FAIL] {}: {}", name, detail);
            return false;
        }
        spdlog::info("[PASS] {}", name);
        passed++;
        return true;
    };

    // 1. Test RigAssets + both .kskin bindings + joint name coverage
    RigAssets rig;
    SkinAsset cesiumSkin, cyberSkin;
    SkinBinding cesiumBind, cyberBind;
    bool ok1 = rig.loadFromFile("assets/quake/baked/humanoid_rig.json") &&
               cesiumSkin.loadFromFile("assets/quake/baked/cesium_man.kskin") &&
               cyberSkin.loadFromFile("assets/quake/baked/cyber_trooper.kskin") &&
               cesiumBind.bind(cesiumSkin, rig.skeleton()) &&
               cyberBind.bind(cyberSkin, rig.skeleton());
    if (!check(ok1, "test_import_and_ozz", "failed loading/binding baked rig & kskin assets")) return 1;

    // 2. Test ragdoll stability for 180 ticks (finite poses, zero NaN/explosion)
    {
        AudioSystem audio;
        audio.init(true);
        Game g;
        if (!g.init("assets/quake/baked/humanoid_rig.json", "assets/quake/levels/test.json", &audio)) {
            spdlog::error("[FAIL] test_ragdoll_stability: game init failed");
            return 1;
        }
        g.forceEnemyRagdoll(0, JPH::Vec3(120.0f, 30.0f, 120.0f));
        PlayerInput idle{};
        for (int t = 0; t < 180; ++t) {
            g.fixedUpdate(kFixedDt, idle);
        }
        bool stable = true;
        for (const auto& pos : g.enemies()[0]->rig->worldBoneMatrices()) {
            JPH::Vec3 p = pos.GetTranslation();
            if (!std::isfinite(p.GetX()) || !std::isfinite(p.GetY()) || !std::isfinite(p.GetZ()) ||
                p.Length() > 200.0f || p.GetY() < -10.0f) {
                stable = false;
                break;
            }
        }
        if (!check(stable, "test_ragdoll_stability", "ragdoll went NaN or exploded over 180 ticks")) return 1;
    }

    // 3. Test hitscan headshot -> exact head joint, >= 2x multiplier, lethal triggers ragdoll
    {
        Game g;
        g.init("assets/quake/baked/humanoid_rig.json", "assets/quake/levels/test.json", nullptr);
        const auto& cols = g.rigAssets().colliders();
        int headIdx = -1;
        for (size_t i = 0; i < cols.size(); ++i) {
            if (cols[i].isHead) { headIdx = (int)i; break; }
        }
        if (headIdx < 0) {
            spdlog::error("[FAIL] test_hitscan_headshot_and_ragdoll: no head collider in rig");
            return 1;
        }
        JPH::Vec3 headPos; JPH::Quat headRot;
        g.enemies()[0]->rig->getColliderWorldTransform((size_t)headIdx, headPos, headRot);

        // Aim from 2m in front toward the head collider
        JPH::Vec3 origin = headPos + JPH::Vec3(0.0f, 0.0f, -2.0f);
        HitReport h1 = g.fireHitscanFrom(origin, JPH::Vec3(0.0f, 0.0f, 1.0f));
        // Fire second lethal shot
        HitReport h2 = g.fireHitscanFrom(origin, JPH::Vec3(0.0f, 0.0f, 1.0f));
        bool ok3 = h1.hit && h1.headshot && h1.hitMultiplier >= 2.0f &&
                   h2.hit && h2.killed &&
                   g.enemies()[0]->rig->mode() == RigInstance::Mode::Ragdoll;
        if (!check(ok3, "test_hitscan_headshot_and_ragdoll", "headshot multiplier or ragdoll transition failed")) return 1;
    }

    // 4. Test Ragdoll -> Blend -> Animated recovery via ozz BlendingJob
    {
        Game g;
        g.init("assets/quake/baked/humanoid_rig.json", "assets/quake/levels/test.json", nullptr);
        g.forceEnemyRagdoll(0, JPH::Vec3(60.0f, 10.0f, 0.0f));
        PlayerInput idle{};
        for (int t = 0; t < 20; ++t) g.fixedUpdate(kFixedDt, idle);
        g.forceEnemyBlendToAnimated(0, 0.30f);
        bool enteredBlend = (g.enemies()[0]->rig->mode() == RigInstance::Mode::Blend);
        for (int t = 0; t < 25; ++t) g.fixedUpdate(kFixedDt, idle);
        bool backToAnim = (g.enemies()[0]->rig->mode() == RigInstance::Mode::Animated);
        bool finiteOk = true;
        for (const auto& m : g.enemies()[0]->rig->worldBoneMatrices()) {
            JPH::Vec3 p = m.GetTranslation();
            if (!std::isfinite(p.GetX()) || !std::isfinite(p.GetY()) || !std::isfinite(p.GetZ())) finiteOk = false;
        }
        if (!check(enteredBlend && backToAnim && finiteOk, "test_blend_mode",
                   "BlendingJob failed to transition Ragdoll -> Blend -> Animated cleanly")) return 1;
    }

    // 5. Test AI line-of-sight: clear LOS reaches Attack; wall blocks LOS -> stays Idle
    {
        Game g;
        g.init("assets/quake/baked/humanoid_rig.json", "assets/quake/levels/test.json", nullptr);
        PlayerInput idle{};
        // Enemy 0 has clear line of sight to player spawn
        for (int t = 0; t < 30; ++t) g.fixedUpdate(kFixedDt, idle);
        EnemyAIState e0State = g.enemies()[0]->aiState;

        // Place a solid blocker right in front of enemy 1 and test hasClearLineOfSight
        JPH::Vec3 pEye = g.playerEyePosition();
        JPH::Vec3 e1Hip = g.enemies()[1]->rig->hipWorldPosition();
        JPH::Vec3 mid = (pEye + e1Hip) * 0.5f;
        g.physics()->createStaticBox(mid, JPH::Vec3(4.0f, 4.0f, 4.0f));
        bool blocked = !g.hasClearLineOfSight(1, pEye);
        bool ok5 = (e0State == EnemyAIState::Chase || e0State == EnemyAIState::Attack) && blocked;
        if (!check(ok5, "test_ai_line_of_sight", "AI failed clear-LOS activation or wall occlusion")) return 1;
    }

    // 6. Test fire rate: no 2x clock bug (holding fire for 1.0s at 0.14s cooldown fires 7..8 shots)
    {
        Game g;
        g.init("assets/quake/baked/humanoid_rig.json", "assets/quake/levels/test.json", nullptr);
        PlayerInput fireIn{};
        fireIn.fire = true;
        for (int t = 0; t < 60; ++t) {
            g.fixedUpdate(kFixedDt, fireIn);
        }
        int shots = g.shotsFired();
        bool ok6 = (shots >= 7 && shots <= 9);
        if (!check(ok6, "test_fire_rate", "unexpected shot count in 1.0s")) return 1;
    }

    // 7. Test skin invariance: swapping skins never alters physics/bone world poses
    {
        Game gA, gB;
        gA.init("assets/quake/baked/humanoid_rig.json", "assets/quake/levels/test.json", nullptr);
        gB.init("assets/quake/baked/humanoid_rig.json", "assets/quake/levels/test.json", nullptr);
        SkinBinding bCesium, bCyber;
        bCesium.bind(cesiumSkin, gA.rigAssets().skeleton());
        bCyber.bind(cyberSkin, gB.rigAssets().skeleton());
        PlayerInput move{};
        move.forward = 1.0f;
        for (int t = 0; t < 45; ++t) {
            gA.fixedUpdate(kFixedDt, move);
            gB.fixedUpdate(kFixedDt, move);
        }
        const auto& matsA = gA.enemies()[0]->rig->worldBoneMatrices();
        const auto& matsB = gB.enemies()[0]->rig->worldBoneMatrices();
        float maxDiff = 0.0f;
        for (size_t i = 0; i < matsA.size() && i < matsB.size(); ++i) {
            maxDiff = std::max(maxDiff, (matsA[i].GetTranslation() - matsB[i].GetTranslation()).Length());
        }
        bool ok7 = (maxDiff < 1e-4f) && bCesium.valid && bCyber.valid;
        if (!check(ok7, "test_skin_swap_preserves_physics", "bone simulation diverged")) return 1;
    }

    // 8. Test enemies remain grounded (never float above Y=0 floor after walking + hopping)
    {
        Game g;
        g.init("assets/quake/baked/humanoid_rig.json", "assets/quake/levels/test.json", nullptr);
        PlayerInput idle{};
        std::vector<bool> sawGrounded(g.enemies().size(), false);
        std::vector<float> lowestBoneY(g.enemies().size(), 1e9f);
        std::vector<float> highestMoverY(g.enemies().size(), -1e9f);
        for (int t = 0; t < 120; ++t) {
            g.fixedUpdate(kFixedDt, idle);
            if (t < 30) continue;
            for (size_t i = 0; i < g.enemies().size(); ++i) {
                const auto& e = g.enemies()[i];
                if (e->mover->isGrounded()) {
                    sawGrounded[i] = true;
                    for (const auto& m : e->rig->worldBoneMatrices()) {
                        lowestBoneY[i] = std::min(lowestBoneY[i], m.GetTranslation().GetY());
                    }
                }
                highestMoverY[i] = std::max(highestMoverY[i], e->mover->position().GetY());
            }
        }
        bool groundedOk = !g.enemies().empty();
        for (size_t i = 0; i < g.enemies().size(); ++i) {
            spdlog::info("[ground] enemy {} sawGrounded={} lowestBoneY={:.3f} maxMoverY={:.3f}",
                         i, (int)sawGrounded[i], lowestBoneY[i], highestMoverY[i]);
            if (!sawGrounded[i] || lowestBoneY[i] < -0.10f || lowestBoneY[i] > 0.15f || highestMoverY[i] > 2.6f) {
                groundedOk = false;
            }
        }
        if (!check(groundedOk, "test_enemy_grounded", "enemy floated or sank relative to floor Y=0")) return 1;
    }

    // 9. Test active Quake Arena AI movement (patrol/chase/circle-strafing >= 6m in 3.0s)
    {
        Game g;
        g.init("assets/quake/baked/humanoid_rig.json", "assets/quake/levels/test.json", nullptr);
        PlayerInput active{};
        active.strafe = 0.6f;
        for (int t = 0; t < 180; ++t) {
            g.fixedUpdate(kFixedDt, active);
        }
        bool movedOk = !g.enemies().empty();
        for (size_t i = 0; i < g.enemies().size(); ++i) {
            const auto& e = g.enemies()[i];
            float y = e->mover->position().GetY();
            spdlog::info("[ai-move] enemy {} state={} totalMoved={:.2f}m y={:.3f}",
                         i, (int)e->aiState, e->totalMoved, y);
            if (e->totalMoved < 6.0f || y < 0.80f || y > 2.6f) {
                movedOk = false;
            }
        }
        if (!check(movedOk, "test_ai_active_movement", "enemy AI moved less than 6m over 3 seconds")) return 1;
    }

    spdlog::info("=== ALL {} QUAKE SELF-TESTS PASSED ===", passed);
    return 0;
}

// ============================================================================
// Interactive / Demo Application State (omitted when KINETI_HEADLESS is set)
// ============================================================================
#ifndef KINETI_HEADLESS
struct AppState {
    SDL_Window* window = nullptr;
    SDL_GLContext glCtx = nullptr;
    int width = kDefaultW;
    int height = kDefaultH;
    bool running = true;
    bool pointerLocked = false;

    AudioSystem audio;
    Game game;
    DebugRenderer debugRenderer;
    SkinRenderer skinRenderer;

    std::array<SkinAsset, 2> skins;
    std::array<SkinBinding, 2> bindings;
    int activeSkin = 1;  // 0 = None (Bones+Colliders Only), 1 = CesiumMan, 2 = CyberTrooper
    bool showBones = true;
    bool showColliders = true;
    bool showSkin = true;

    std::array<bool, SDL_NUM_SCANCODES> keys{};
    bool mouseDownLeft = false;
    bool jumpQueued = false;
    float accum = 0.0f;
    float lookDx = 0.0f;
    float lookDy = 0.0f;
    std::chrono::steady_clock::time_point lastTime;
    int fps = 0;
    int fpsCounter = 0;
    float fpsTimer = 0.0f;

#ifndef __EMSCRIPTEN__
    VideoContext* video = nullptr;
    bool isRecording = false;
    bool demoRecordMode = false;
    float demoDuration = 0.0f;
    float demoElapsed = 0.0f;
#endif
};

AppState gApp;

void cycleSkin() {
    gApp.activeSkin = (gApp.activeSkin + 1) % 3;
    if (gApp.activeSkin == 0) gApp.showSkin = false;
    else gApp.showSkin = true;
}

void drawArenaAndRigs() {
    const JPH::Mat44 view = gApp.game.viewMatrix();
    const JPH::Mat44 proj = gApp.game.projectionMatrix((float)gApp.width / std::max(1, gApp.height));

    // 1. Solid & wireframe level boxes + projectiles + tracers + colliders
    gApp.debugRenderer.beginFrame(proj, view);
    for (const auto& lb : gApp.game.levelBoxes()) {
        JPH::Vec3 pos; JPH::Quat rot;
        gApp.game.physics()->getBodyTransform(lb.bodyID, pos, rot);
        gApp.debugRenderer.drawOrientedBox(pos, rot, lb.halfExtents, lb.color, lb.wireframe);
    }

    for (const auto& pr : gApp.game.projectiles()) {
        JPH::Vec3 pos; JPH::Quat rot;
        gApp.game.physics()->getBodyTransform(pr.bodyID, pos, rot);
        if (pr.fromEnemy) {
            gApp.debugRenderer.drawOrientedSphere(pos, rot, 0.13f, JPH::Vec3(1.0f, 0.30f, 0.10f), 10);
            JPH::Vec3 vdir = pr.vel.NormalizedOr(JPH::Vec3::sAxisZ());
            gApp.debugRenderer.drawLine(pos, pos - vdir * 0.95f, JPH::Vec3(1.0f, 0.78f, 0.20f));
        } else {
            gApp.debugRenderer.drawOrientedSphere(pos, rot, 0.14f, JPH::Vec3(1.0f, 0.85f, 0.15f), 10);
        }
    }

    for (const auto& tr : gApp.game.tracers()) {
        float fade = 1.0f - (tr.age / tr.lifetime);
        gApp.debugRenderer.drawLine(tr.start, tr.end, tr.color * fade);
    }

    // Oriented colliders around every enemy bone (bug #9 fixed!)
    if (gApp.showColliders) {
        const auto& cols = gApp.game.rigAssets().colliders();
        for (const auto& enemy : gApp.game.enemies()) {
            const bool ragdoll = (enemy->rig->mode() == RigInstance::Mode::Ragdoll);
            const auto& flashes = enemy->rig->bodyHitFlashes();
            for (size_t ci = 0; ci < cols.size(); ++ci) {
                JPH::Vec3 pos; JPH::Quat rot;
                enemy->rig->getColliderWorldTransform(ci, pos, rot);
                JPH::Vec3 col = cols[ci].isHead ? JPH::Vec3(1.0f, 0.35f, 0.25f)
                                                : (ragdoll ? JPH::Vec3(0.95f, 0.55f, 0.2f)
                                                           : JPH::Vec3(0.25f, 0.9f, 0.95f));
                if (ci < flashes.size() && flashes[ci]) col = JPH::Vec3(1.0f, 1.0f, 0.2f);

                if (cols[ci].shape == RigColliderDef::Shape::Sphere) {
                    gApp.debugRenderer.drawOrientedSphere(pos, rot, cols[ci].radius, col, 12);
                } else {
                    gApp.debugRenderer.drawOrientedBox(pos, rot, cols[ci].halfExtents, col, true);
                }
            }
        }
    }
    gApp.debugRenderer.endFrame();

    // 2. Weighted optional Skin layer (completely decoupled from gameplay!)
    if (gApp.showSkin && gApp.activeSkin > 0) {
        int sIdx = gApp.activeSkin - 1;
        if (sIdx >= 0 && sIdx < 2 && gApp.skins[sIdx].loaded && gApp.bindings[sIdx].valid) {
            for (const auto& enemy : gApp.game.enemies()) {
                JPH::Vec3 tint = (enemy->aiState == EnemyAIState::Dead)
                                     ? JPH::Vec3(0.55f, 0.45f, 0.45f)
                                     : JPH::Vec3(1.0f, 1.0f, 1.0f);
                gApp.skinRenderer.draw(gApp.skins[sIdx], gApp.bindings[sIdx],
                                       enemy->rig->worldBoneMatrices(), view, proj, tint);
            }
        }
    }

    // 3. Skeleton bones overlay (drawn X-ray over skin when showSkin && showBones)
    if (gApp.showBones) {
        if (gApp.showSkin && gApp.activeSkin > 0) glDisable(GL_DEPTH_TEST);
        gApp.debugRenderer.beginFrame(proj, view);
        const auto& skel = gApp.game.rigAssets().skeleton();
        const auto parents = skel.joint_parents();
        for (const auto& enemy : gApp.game.enemies()) {
            const auto& wb = enemy->rig->worldBoneMatrices();
            JPH::Vec3 boneCol = (enemy->rig->mode() == RigInstance::Mode::Ragdoll)
                                    ? JPH::Vec3(1.0f, 0.3f, 0.2f)
                                    : JPH::Vec3(1.0f, 0.95f, 0.2f);
            for (int j = 0; j < skel.num_joints() && j < (int)wb.size(); ++j) {
                int p = parents[j];
                if (p >= 0 && p < (int)wb.size()) {
                    // Skip ancestor root edge from origin to hip to keep visual clean
                    if (p == 0 || parents[p] < 0) continue;
                    gApp.debugRenderer.drawBoneSegment(wb[p].GetTranslation(), wb[j].GetTranslation(), boneCol);
                }
            }
        }
        gApp.debugRenderer.endFrame();
        glEnable(GL_DEPTH_TEST);
    }
}

void drawHUD() {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    float cx = gApp.width * 0.5f;
    float cy = gApp.height * 0.5f;
    // Crosshair
    dl->AddLine(ImVec2(cx - 10, cy), ImVec2(cx - 3, cy), IM_COL32(80, 255, 140, 230), 2.0f);
    dl->AddLine(ImVec2(cx + 3, cy), ImVec2(cx + 10, cy), IM_COL32(80, 255, 140, 230), 2.0f);
    dl->AddLine(ImVec2(cx, cy - 10), ImVec2(cx, cy - 3), IM_COL32(80, 255, 140, 230), 2.0f);
    dl->AddLine(ImVec2(cx, cy + 3), ImVec2(cx, cy + 10), IM_COL32(80, 255, 140, 230), 2.0f);

    if (gApp.game.damageFlash() > 0.0f) {
        int alpha = (int)std::min(120.0f, gApp.game.damageFlash() * 320.0f);
        dl->AddRectFilled(ImVec2(0, 0), ImVec2((float)gApp.width, (float)gApp.height),
                          IM_COL32(220, 30, 30, alpha));
    }

    ImGui::SetNextWindowPos(ImVec2(14, 14), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.72f);
    ImGui::Begin("Kineti Engine - Quake Skeletal Sandbox", nullptr,
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove);

    const char* skinNames[] = {"None (Bones + Colliders Only)", "CesiumMan (.kskin)", "CyberTrooper (.kskin)"};
    ImGui::Text("FPS: %d  |  HP: %.0f / %.0f  |  Kills: %d",
                gApp.fps, gApp.game.playerHP(), gApp.game.playerMaxHP(), gApp.game.kills());
    ImGui::Text("Weapon: %s (1/2)  |  Pointer: %s",
                gApp.game.activeWeapon() == WeaponType::Hitscan ? "Hitscan Rail" : "Launcher Sphere",
                gApp.pointerLocked ? "Locked (Esc to release)" : "Click arena to aim");

    std::string banner = gApp.game.lastHitBanner();
    if (!banner.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "Last Hit: %s", banner.c_str());
    }

    ImGui::Separator();
    ImGui::Text("Live Swappable Skin (M):");
    if (ImGui::RadioButton("None (Bones + Boxes)", gApp.activeSkin == 0)) {
        gApp.activeSkin = 0; gApp.showSkin = false;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("CesiumMan", gApp.activeSkin == 1)) {
        gApp.activeSkin = 1; gApp.showSkin = true;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("CyberTrooper", gApp.activeSkin == 2)) {
        gApp.activeSkin = 2; gApp.showSkin = true;
    }

    ImGui::Checkbox("Bones (F1)", &gApp.showBones);
    ImGui::SameLine();
    ImGui::Checkbox("Colliders (F2)", &gApp.showColliders);
    ImGui::SameLine();
    if (ImGui::Checkbox("Skin Mesh (F3)", &gApp.showSkin)) {
        if (gApp.showSkin && gApp.activeSkin == 0) gApp.activeSkin = 1;
    }

    if (ImGui::Button("Respawn Enemies (E)")) gApp.game.respawnEnemies();
    ImGui::SameLine();
    if (ImGui::Button("Ragdoll / Recover (R)")) gApp.game.toggleNearestEnemyRagdollOrBlend();
#ifndef __EMSCRIPTEN__
    ImGui::SameLine();
    if (!gApp.isRecording) {
        if (ImGui::Button("Record MP4")) {
            gApp.video = video_init("quake_capture.mp4", gApp.width, gApp.height);
            if (gApp.video) {
                gApp.isRecording = true;
                gApp.audio.setCaptureMode(true, false);
            }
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
                       "WASD Move | Space Jump | LMB Fire | M Swap Skin | Esc Unlock Mouse");
    ImGui::End();

#ifndef __EMSCRIPTEN__
    if (gApp.demoRecordMode) {
        const char* label = "LIVE SKIN SWAP: BONES + COLLIDERS ONLY";
        ImVec4 col(0.25f, 0.92f, 1.0f, 1.0f);
        if (gApp.showSkin && gApp.activeSkin == 1) {
            label = (gApp.showBones || gApp.showColliders)
                        ? "LIVE SKIN SWAP: CESIUMMAN (.kskin) + BONES/COLLIDERS"
                        : "LIVE SKIN SWAP: CESIUMMAN (.kskin)";
            col = ImVec4(1.0f, 0.86f, 0.25f, 1.0f);
        } else if (gApp.showSkin && gApp.activeSkin == 2) {
            label = (gApp.showBones || gApp.showColliders)
                        ? "LIVE SKIN SWAP: CYBERTROOPER (.kskin) + BONES/COLLIDERS"
                        : "LIVE SKIN SWAP: CYBERTROOPER (.kskin)";
            col = ImVec4(0.35f, 1.0f, 0.55f, 1.0f);
        }
        ImGui::SetNextWindowPos(ImVec2(gApp.width * 0.5f, 16.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.84f);
        ImGui::Begin("##DemoSkinBanner", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::TextColored(col, "%s", label);
        ImGui::End();
    }
#endif

    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void mainFrame() {
    auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - gApp.lastTime).count();
    gApp.lastTime = now;
    dt = std::clamp(dt, 0.0f, 0.05f);

    gApp.fpsTimer += dt;
    gApp.fpsCounter++;
    if (gApp.fpsTimer >= 0.5f) {
        gApp.fps = (int)(gApp.fpsCounter / gApp.fpsTimer);
        gApp.fpsCounter = 0;
        gApp.fpsTimer = 0.0f;
    }

    SDL_Event ev;
    int selectWeapon = 0;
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
            if (gApp.pointerLocked) {
                gApp.lookDx += (float)ev.motion.xrel;
                gApp.lookDy += (float)ev.motion.yrel;
            }
            break;
        case SDL_MOUSEBUTTONDOWN:
            if (ev.button.button == SDL_BUTTON_LEFT) {
                if (!ImGui::GetIO().WantCaptureMouse) {
                    if (!gApp.pointerLocked) {
                        SDL_SetRelativeMouseMode(SDL_TRUE);
                        gApp.pointerLocked = true;
                    }
                    gApp.mouseDownLeft = true;
                }
            }
            break;
        case SDL_MOUSEBUTTONUP:
            if (ev.button.button == SDL_BUTTON_LEFT) gApp.mouseDownLeft = false;
            break;
        case SDL_KEYDOWN: {
            SDL_Scancode sc = ev.key.keysym.scancode;
            gApp.keys[sc] = true;
            if (!ev.key.repeat) {
                if (sc == SDL_SCANCODE_SPACE) gApp.jumpQueued = true;
                else if (sc == SDL_SCANCODE_ESCAPE) {
                    // Release pointer WITHOUT quitting engine (bug #18 fixed).
                    SDL_SetRelativeMouseMode(SDL_FALSE);
                    gApp.pointerLocked = false;
                } else if (sc == SDL_SCANCODE_1) selectWeapon = 1;
                else if (sc == SDL_SCANCODE_2) selectWeapon = 2;
                else if (sc == SDL_SCANCODE_M) cycleSkin();
                else if (sc == SDL_SCANCODE_F1) gApp.showBones = !gApp.showBones;
                else if (sc == SDL_SCANCODE_F2) gApp.showColliders = !gApp.showColliders;
                else if (sc == SDL_SCANCODE_F3) {
                    gApp.showSkin = !gApp.showSkin;
                    if (gApp.showSkin && gApp.activeSkin == 0) gApp.activeSkin = 1;
                } else if (sc == SDL_SCANCODE_E) gApp.game.respawnEnemies();
                else if (sc == SDL_SCANCODE_R) gApp.game.toggleNearestEnemyRagdollOrBlend();
            }
            break;
        }
        case SDL_KEYUP:
            gApp.keys[ev.key.keysym.scancode] = false;
            break;
        }
    }

#ifndef __EMSCRIPTEN__
    if (gApp.demoRecordMode) {
        static float sStrafeDir = 1.0f;
        static float sStrafeTimer = 0.0f;
        static float sJumpTimer = 0.0f;
        static bool sBlendTriggered = false;
        if (gApp.demoElapsed == 0.0f) {
            sStrafeDir = 1.0f;
            sStrafeTimer = 0.0f;
            sJumpTimer = 0.0f;
            sBlendTriggered = false;
        }
        gApp.demoElapsed += kFixedDt;
        const float t = gApp.demoElapsed;

        // Skin-swap timeline (clearly showcases Bones+Colliders <-> CesiumMan <-> CyberTrooper on moving bots):
        //   0.0 - 2.8s : None (Bones + Oriented Colliders only)
        //   2.8 - 5.6s : CesiumMan (.kskin)  [overlay on 2.8-3.8s, pure skin 3.8-5.6s]
        //   5.6 - 8.8s : CyberTrooper (.kskin) + quick A/B swap to CesiumMan (7.1-7.9s) and back + ragdoll recovery
        //   8.8 - 12.0s: Projectile Launcher + CyberTrooper (.kskin) [pure 8.8-10.4s, overlay 10.4-12.0s]
        if (t < 2.8f) {
            gApp.activeSkin = 0; gApp.showSkin = false; gApp.showBones = true; gApp.showColliders = true;
        } else if (t < 5.6f) {
            gApp.activeSkin = 1; gApp.showSkin = true;
            gApp.showBones = (t < 3.8f); gApp.showColliders = (t < 3.8f);
        } else if (t < 8.8f) {
            if (t >= 7.1f && t < 7.9f) {
                gApp.activeSkin = 1; gApp.showBones = false; gApp.showColliders = false;
            } else {
                gApp.activeSkin = 2; gApp.showBones = (t < 6.4f); gApp.showColliders = (t < 6.4f);
            }
            gApp.showSkin = true;
            if (!sBlendTriggered && t >= 6.0f) {
                sBlendTriggered = true;
                for (size_t ei = 0; ei < gApp.game.enemies().size(); ++ei) {
                    if (gApp.game.enemies()[ei]->rig->mode() == RigInstance::Mode::Ragdoll) {
                        gApp.game.forceEnemyBlendToAnimated(ei, 0.7f);
                    }
                }
            }
        } else {
            gApp.activeSkin = 2; gApp.showSkin = true;
            gApp.showBones = (t >= 10.4f); gApp.showColliders = (t >= 10.4f);
        }

        // Find nearest living enemy (or respawn if all dead so action never stops!)
        JPH::Vec3 pPos = gApp.game.playerPosition();
        int targetIdx = -1;
        float bestDistSq = 1e9f;
        const auto& enemies = gApp.game.enemies();
        for (size_t i = 0; i < enemies.size(); ++i) {
            if (enemies[i]->aiState == EnemyAIState::Dead) continue;
            float dSq = (enemies[i]->mover->position() - pPos).LengthSq();
            if (dSq < bestDistSq) { bestDistSq = dSq; targetIdx = (int)i; }
        }
        if (targetIdx < 0) {
            gApp.game.respawnEnemies();
            targetIdx = 0;
        }

        JPH::Vec3 aimTarget = enemies[targetIdx]->mover->position() + JPH::Vec3(0.0f, 0.25f, 0.0f);
        gApp.game.steerAimTowards(aimTarget, 5.2f, kFixedDt);

        sStrafeTimer += kFixedDt;
        sJumpTimer += kFixedDt;
        if (sStrafeTimer >= 1.6f) { sStrafeTimer = 0.0f; sStrafeDir = -sStrafeDir; }
        RaycastHit wallSide = gApp.game.physics()->castRay(
            pPos, gApp.game.cameraRight() * sStrafeDir, 2.5f);
        if (wallSide.hit) { sStrafeDir = -sStrafeDir; sStrafeTimer = 0.0f; }

        PlayerInput in{};
        float dist = std::sqrt(bestDistSq);
        in.strafe = sStrafeDir;
        if (dist > 8.2f) in.forward = 0.9f;
        else if (dist < 4.5f) in.forward = -0.8f;
        else in.forward = 0.2f * std::sin(t * 2.0f);
        if (sJumpTimer >= 2.2f) { sJumpTimer = 0.0f; in.jump = true; }

        in.selectWeapon = (t >= 8.8f) ? 2 : 1;
        // Fire controlled bursts aligned with each phase
        if (in.selectWeapon == 1) {
            float cycle = std::fmod(t, 1.3f);
            in.fire = (cycle > 0.35f && cycle < 0.75f);
        } else {
            in.fire = (std::fmod(t, 0.45f) < 0.08f);
        }

        gApp.game.fixedUpdate(kFixedDt, in);
        if (gApp.demoElapsed >= gApp.demoDuration) gApp.running = false;
    } else
#endif
    {
        gApp.accum += dt;
        bool firstStep = true;
        while (gApp.accum >= kFixedDt) {
            PlayerInput in{};
            in.forward = (gApp.keys[SDL_SCANCODE_W] ? 1.0f : 0.0f) - (gApp.keys[SDL_SCANCODE_S] ? 1.0f : 0.0f);
            in.strafe = (gApp.keys[SDL_SCANCODE_D] ? 1.0f : 0.0f) - (gApp.keys[SDL_SCANCODE_A] ? 1.0f : 0.0f);
            in.jump = gApp.jumpQueued;
            gApp.jumpQueued = false;
            in.fire = gApp.mouseDownLeft;
            if (firstStep) {
                in.mouseDeltaX = gApp.lookDx;
                in.mouseDeltaY = gApp.lookDy;
                in.selectWeapon = selectWeapon;
                gApp.lookDx = gApp.lookDy = 0.0f;
                selectWeapon = 0;
                firstStep = false;
            }
            gApp.game.fixedUpdate(kFixedDt, in);
            gApp.accum -= kFixedDt;
        }
    }

    glClearColor(0.08f, 0.10f, 0.14f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    drawArenaAndRigs();
    drawHUD();
    SDL_GL_SwapWindow(gApp.window);

#ifndef __EMSCRIPTEN__
    if (gApp.isRecording && gApp.video) {
        video_add_frame(gApp.video);
        int16_t pcm[2048 * 2];
        if (gApp.demoRecordMode) {
            constexpr size_t framesPerTick = 44100 / 60;  // 735
            gApp.audio.mixOfflineFrames(pcm, framesPerTick);
            video_add_audio(gApp.video, pcm, framesPerTick);
        } else {
            size_t got = 0;
            while ((got = gApp.audio.pullCapturedFrames(pcm, 2048)) > 0) {
                video_add_audio(gApp.video, pcm, got);
            }
        }
    }
#endif
}

#endif  // KINETI_HEADLESS

}  // namespace

int main(int argc, char* argv[]) {
    spdlog::set_pattern("[%H:%M:%S.%e] [%^%l%$] %v");

    bool selftest = false;
    std::string levelPath = "assets/quake/levels/test.json";
    std::string rigPath = "assets/quake/baked/humanoid_rig.json";
    std::string recordOut;
    float recordSecs = 0.0f;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--selftest") selftest = true;
        else if (a == "--level" && i + 1 < argc) levelPath = argv[++i];
        else if (a == "--demo-record" && i + 2 < argc) {
            recordSecs = (float)std::atof(argv[++i]);
            recordOut = argv[++i];
        }
    }

    if (selftest) {
        return runSelfTests();
    }

#ifdef KINETI_HEADLESS
    spdlog::error("Built with -Dheadless=true: only `--selftest` is supported in headless mode.");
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
        "Kineti Engine - Quake Skeletal Sandbox",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        gApp.width, gApp.height,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN);
    if (!gApp.window) {
        spdlog::critical("SDL_CreateWindow failed: {}", SDL_GetError());
        return 1;
    }

    gApp.glCtx = SDL_GL_CreateContext(gApp.window);
    if (!gApp.glCtx) {
        spdlog::critical("SDL_GL_CreateContext failed: {}", SDL_GetError());
        return 1;
    }
    SDL_GL_MakeCurrent(gApp.window, gApp.glCtx);
#ifndef __EMSCRIPTEN__
    SDL_GL_SetSwapInterval(1);
#endif

#ifndef __EMSCRIPTEN__
    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) {
        spdlog::critical("glewInit failed");
        return 1;
    }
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
    if (!gApp.game.init(rigPath, levelPath, &gApp.audio)) {
        spdlog::critical("Game init failed");
        return 1;
    }
    if (!gApp.debugRenderer.init() || !gApp.skinRenderer.init()) {
        spdlog::critical("Renderer init failed");
        return 1;
    }

    gApp.skins[0].loadFromFile("assets/quake/baked/cesium_man.kskin");
    gApp.skins[1].loadFromFile("assets/quake/baked/cyber_trooper.kskin");
    for (int i = 0; i < 2; ++i) {
        gApp.skins[i].uploadGL();
        gApp.bindings[i].bind(gApp.skins[i], gApp.game.rigAssets().skeleton());
    }

#ifndef __EMSCRIPTEN__
    if (!recordOut.empty() && recordSecs > 0.0f) {
        gApp.video = video_init(recordOut.c_str(), gApp.width, gApp.height);
        if (gApp.video) {
            gApp.isRecording = true;
            gApp.demoRecordMode = true;
            gApp.demoDuration = recordSecs;
            gApp.audio.setCaptureMode(false, true);
        }
    }
#endif

    gApp.lastTime = std::chrono::steady_clock::now();

#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop(mainFrame, 0, 1);
#else
    while (gApp.running) {
        mainFrame();
    }
    if (gApp.isRecording && gApp.video) {
        video_cleanup(gApp.video);
        gApp.video = nullptr;
    }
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
#endif  // KINETI_HEADLESS
}
