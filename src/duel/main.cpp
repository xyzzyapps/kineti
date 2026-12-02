#include "game.h"
#include "audio/audio.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

#ifndef KINETI_HEADLESS
#include "skin2d.h"
#include "render/gl_compat.h"
#include "video/video.h"

#include <SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_opengl3.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#endif

namespace {

#ifndef KINETI_HEADLESS
struct AppState {
    duel::DuelGame game;
    duel::DuelRenderer2D renderer;
    kineti::AudioSystem audio;

    SDL_Window* window = nullptr;
    SDL_GLContext glCtx = nullptr;
    int width = 1280;
    int height = 720;

    bool running = true;
    bool keys[SDL_NUM_SCANCODES]{};
    int mouseX = 880;
    int mouseY = 440;
    bool fireQueued = false;
    bool reloadQueued = false;
    bool swapSkinQueued = false;
    bool nextRoundQueued = false;

    double lastTime = 0.0;
    double accum = 0.0;

    VideoContext* video = nullptr;
    bool isRecording = false;
    bool demoRecordMode = false;
    float demoDuration = 0.0f;
    float demoElapsed = 0.0f;
};

AppState gApp;

void renderHUD() {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    const auto& p1 = gApp.game.fighter(0);
    const auto& p2 = gApp.game.fighter(1);

    // Top Center Standoff Banner
    ImGui::SetNextWindowPos(ImVec2(gApp.width * 0.5f, 16.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::Begin("##Banner", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::Text("COWBOY DUEL  |  ROUND %d  |  SCORE %d - %d",
                gApp.game.roundNumber(), p1.wins, p2.wins);
    ImVec4 col = (gApp.game.roundState() == duel::RoundState::Draw)
                     ? ImVec4(1.0f, 0.85f, 0.15f, 1.0f)
                     : (gApp.game.roundState() == duel::RoundState::RoundOver
                            ? ImVec4(0.35f, 1.0f, 0.55f, 1.0f)
                            : ImVec4(1.0f, 0.45f, 0.35f, 1.0f));
    ImGui::TextColored(col, "%s", gApp.game.bannerText().c_str());
    ImGui::TextColored(ImVec4(0.55f, 0.90f, 1.0f, 1.0f),
                       "Active 2D Skin [M]: %s", duel::skinModeName(gApp.game.skinMode()));
    ImGui::End();

    // Left Fighter Panel (Player 1)
    ImGui::SetNextWindowPos(ImVec2(14.0f, 14.0f), ImGuiCond_Always);
    ImGui::Begin("##PlayerHUD", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::Text("SHERIFF (YOU)");
    ImGui::ProgressBar(p1.hp / 100.0f, ImVec2(170.0f, 14.0f));
    ImGui::Text("Cylinder: %d / %d %s", p1.ammo, p1.maxAmmo, (p1.reloadTimer > 0.0f ? "(RELOADING)" : ""));
    ImGui::End();

    // Right Fighter Panel (AI Bandit)
    ImGui::SetNextWindowPos(ImVec2((float)gApp.width - 14.0f, 14.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::Begin("##BanditHUD", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::Text("DESPERADO (AI)");
    ImGui::ProgressBar(p2.hp / 100.0f, ImVec2(170.0f, 14.0f));
    ImGui::Text("Cylinder: %d / %d", p2.ammo, p2.maxAmmo);
    ImGui::End();

    // Bottom Controls Bar
    ImGui::SetNextWindowPos(ImVec2(14.0f, (float)gApp.height - 14.0f), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
    ImGui::Begin("##Controls", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::Text("A/D Step  |  S Crouch  |  Mouse Aim + LMB Fire (after DRAW!)  |  R Reload  |  M Swap 2D Skin  |  Space Next");
    ImGui::End();

    // Floating callouts projected from Box2D world coordinates onto screen space
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    const auto screenProject = [&](b2Vec2 wp) -> ImVec2 {
        float aspect = (gApp.height > 0) ? ((float)gApp.width / (float)gApp.height) : (16.0f / 9.0f);
        float halfH = 0.5f * (7.6f - (-1.1f));
        float midY = 0.5f * (-1.1f + 7.6f);
        float halfW = std::max(10.2f, halfH * aspect);
        float sx = ((wp.x / halfW) * 0.5f + 0.5f) * gApp.width;
        float sy = (1.0f - (((wp.y - midY) / halfH) * 0.5f + 0.5f)) * gApp.height;
        return ImVec2(sx, sy);
    };
    for (const auto& c : gApp.game.callouts()) {
        ImVec2 sp = screenProject(c.pos);
        ImU32 col32 = ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, std::clamp(c.ttl, 0.0f, 1.0f)));
        bg->AddText(nullptr, 20.0f, ImVec2(sp.x - 42.0f, sp.y), col32, c.text.c_str());
    }

    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void mainTick(void*) {
    constexpr float kFixedDt = 1.0f / 60.0f;
    double now = SDL_GetTicks() / 1000.0;
    double dt = std::min(0.05, now - gApp.lastTime);
    gApp.lastTime = now;

    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        ImGui_ImplSDL2_ProcessEvent(&ev);
        if (ev.type == SDL_QUIT) gApp.running = false;
        if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
            gApp.width = ev.window.data1;
            gApp.height = ev.window.data2;
        }
        if (ev.type == SDL_MOUSEMOTION) {
            gApp.mouseX = ev.motion.x;
            gApp.mouseY = ev.motion.y;
        }
        if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
            if (!ImGui::GetIO().WantCaptureMouse) {
                gApp.fireQueued = true;
            }
        }
        if (ev.type == SDL_KEYDOWN) {
            gApp.keys[ev.key.keysym.scancode] = true;
            if (!ev.key.repeat) {
                SDL_Scancode sc = ev.key.keysym.scancode;
                if (sc == SDL_SCANCODE_R) gApp.reloadQueued = true;
                else if (sc == SDL_SCANCODE_M) gApp.swapSkinQueued = true;
                else if (sc == SDL_SCANCODE_SPACE) gApp.nextRoundQueued = true;
                else if (sc == SDL_SCANCODE_1) gApp.game.setSkinMode(duel::SkinMode::NoneBareBones);
                else if (sc == SDL_SCANCODE_2) gApp.game.setSkinMode(duel::SkinMode::OutlawSheriff);
                else if (sc == SDL_SCANCODE_3) gApp.game.setSkinMode(duel::SkinMode::MechaGunslinger);
            }
        }
        if (ev.type == SDL_KEYUP) {
            gApp.keys[ev.key.keysym.scancode] = false;
        }
    }

    b2Vec2 mouseWorld = duel::DuelRenderer2D::screenToWorld(
        (float)gApp.mouseX, (float)gApp.mouseY, gApp.width, gApp.height);

    if (gApp.demoRecordMode) {
        gApp.demoElapsed += kFixedDt;
        const float t = gApp.demoElapsed;

        duel::DuelInput in{};
        // Show all 3 2D skins over identical Box2D bones + hat shot + headshot ragdoll
        if (t < 2.2f) gApp.game.setSkinMode(duel::SkinMode::NoneBareBones);
        else if (t < 6.4f) gApp.game.setSkinMode(duel::SkinMode::OutlawSheriff);
        else gApp.game.setSkinMode(duel::SkinMode::MechaGunslinger);

        in.crouch = (t > 2.6f && t < 3.4f);
        in.moveX = (t > 3.5f && t < 4.5f) ? 0.8f : ((t > 6.8f && t < 7.6f) ? -0.6f : 0.0f);

        const auto& enemy = gApp.game.fighter(1);
        b2Vec2 target = enemy.rig.bone(duel::BoneId::Torso).worldPos;
        if (t >= 1.55f && t < 1.60f) {
            // Knock Bandit's hat clean off on first draw in bare-bones mode!
            target = enemy.rig.bone(duel::BoneId::Hat).worldPos;
            in.aimWorld = target;
            in.firePressed = true;
        } else if (t >= 2.85f && t < 2.90f) {
            target = enemy.rig.bone(duel::BoneId::Torso).worldPos;
            in.aimWorld = target;
            in.firePressed = true;
        } else if (t >= 4.25f && t < 4.30f) {
            target = enemy.rig.bone(duel::BoneId::Head).worldPos;
            in.aimWorld = target;
            in.firePressed = true;
        } else if (t >= 6.9f && t < 6.95f) {
            in.nextRoundPressed = true;
        } else if (t >= 8.75f && t < 8.80f) {
            target = enemy.rig.bone(duel::BoneId::Head).worldPos;
            in.aimWorld = target;
            in.firePressed = true;
        } else {
            in.aimWorld = enemy.rig.bone(duel::BoneId::Torso).worldPos;
        }
        mouseWorld = in.aimWorld;

        gApp.game.step(in, kFixedDt);
        if (gApp.demoElapsed >= gApp.demoDuration) gApp.running = false;
    } else {
        gApp.accum += dt;
        while (gApp.accum >= kFixedDt) {
            duel::DuelInput in{};
            in.moveX = (gApp.keys[SDL_SCANCODE_D] ? 1.0f : 0.0f) - (gApp.keys[SDL_SCANCODE_A] ? 1.0f : 0.0f);
            in.crouch = gApp.keys[SDL_SCANCODE_S] || gApp.keys[SDL_SCANCODE_DOWN];
            in.aimWorld = mouseWorld;
            in.firePressed = gApp.fireQueued; gApp.fireQueued = false;
            in.reloadPressed = gApp.reloadQueued; gApp.reloadQueued = false;
            in.swapSkinPressed = gApp.swapSkinQueued; gApp.swapSkinQueued = false;
            in.nextRoundPressed = gApp.nextRoundQueued; gApp.nextRoundQueued = false;
            gApp.game.step(in, kFixedDt);
            gApp.accum -= kFixedDt;
        }
    }

    gApp.renderer.render(gApp.game, gApp.width, gApp.height, mouseWorld);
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
#endif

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

    if (selftest) {
        kineti::AudioSystem headlessAudio;
        headlessAudio.init(true);
        int rc = duel::runSelfTests(&headlessAudio);
        headlessAudio.shutdown();
        return rc;
    }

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
        "Kineti Engine - Cowboy Duel (Box2D 3.0)",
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
    GLenum glewErr = glewInit();
    if (glewErr != GLEW_OK) {
        spdlog::critical("glewInit failed");
        return 1;
    }
#endif

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplSDL2_InitForOpenGL(gApp.window, gApp.glCtx);
#ifdef __EMSCRIPTEN__
    ImGui_ImplOpenGL3_Init("#version 300 es");
#else
    ImGui_ImplOpenGL3_Init("#version 330 core");
#endif

    const bool demoMode = !recordOut.empty() && recordSecs > 0.0f;
    gApp.audio.init(demoMode);
    gApp.game.init(&gApp.audio, 1881u);
    gApp.renderer.init();

    if (demoMode) {
        gApp.game.startRound(1.4f);
        gApp.demoRecordMode = true;
        gApp.demoDuration = recordSecs;
        gApp.video = video_init(recordOut.c_str(), gApp.width, gApp.height);
        gApp.isRecording = (gApp.video != nullptr);
        gApp.audio.setCaptureMode(false, true);
        spdlog::info("Recording Cowboy Duel demo ({:.1f}s) -> {}", recordSecs, recordOut);
    }

    gApp.lastTime = SDL_GetTicks() / 1000.0;

#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop_arg(mainTick, nullptr, 0, true);
#else
    while (gApp.running) {
        mainTick(nullptr);
    }
#endif

    if (gApp.video) {
        video_cleanup(gApp.video);
        gApp.video = nullptr;
    }
    gApp.renderer.shutdown();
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
