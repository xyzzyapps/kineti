#include "ui.h"
#include <imgui.h>
#include "imgui_impl_sdl2.h"
#include "imgui_impl_opengl3.h"
#include <spdlog/spdlog.h>

void ui_init(SDL_Window* window) {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
#ifdef __EMSCRIPTEN__
    io.IniFilename = nullptr;
#endif
    
    ImGui_ImplSDL2_InitForOpenGL(window, SDL_GL_GetCurrentContext());
#ifdef __EMSCRIPTEN__
    ImGui_ImplOpenGL3_Init("#version 300 es");
#else
    ImGui_ImplOpenGL3_Init("#version 330");
#endif
}

void ui_render(GameState* state, bool* vs_ai, bool* record_video) {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
#ifdef __EMSCRIPTEN__
    ImGui::SetNextWindowSize(ImVec2(270, 215), ImGuiCond_Always);
#else
    ImGui::SetNextWindowSize(ImVec2(270, 250), ImGuiCond_Always);
#endif
    ImGui::Begin("Kineti Engine", NULL, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);
    ImGui::TextDisabled("Example: 3D Table Tennis");
    ImGui::Separator();
    ImGui::Spacing();

    if (ImGui::Button("Play vs AI", ImVec2(-1, 36))) {
        if (vs_ai) *vs_ai = true;
        *state = STATE_PLAYING;
    }
    if (ImGui::Button("2P Local", ImVec2(-1, 36))) {
        if (vs_ai) *vs_ai = false;
        *state = STATE_PLAYING;
    }
#ifndef __EMSCRIPTEN__
    if (record_video) {
        ImGui::Checkbox("Record MP4 (recording.mp4)", record_video);
    }
    ImGui::Spacing();
    if (ImGui::Button("Quit", ImVec2(-1, 32))) {
        SDL_Event quit_event;
        quit_event.type = SDL_QUIT;
        SDL_PushEvent(&quit_event);
    }
#endif
    ImGui::End();
    
    ImGui::Render();
    ImDrawData* draw_data = ImGui::GetDrawData();
    static bool logged_first_menu = false;
    if (!logged_first_menu) {
        spdlog::info("ui_render: first menu frame (DisplaySize={}x{}, CmdLists={})",
                     (int)io.DisplaySize.x, (int)io.DisplaySize.y,
                     draw_data ? draw_data->CmdListsCount : 0);
        logged_first_menu = true;
    }
    ImGui_ImplOpenGL3_RenderDrawData(draw_data);
}

void ui_render_hud(int score_p1, int score_p2, int current_server, bool vs_ai,
                   const char* status_msg, float status_timer, int winner,
                   bool* out_rematch, bool* out_menu) {
    if (out_rematch) *out_rematch = false;
    if (out_menu) *out_menu = false;

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    ImGuiIO& io = ImGui::GetIO();

    // Top-center scoreboard with active server indicator
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 14.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.65f);
    ImGui::Begin("Scoreboard", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    const char* p1_mark = (current_server == 1 && winner == 0) ? "* " : "  ";
    const char* p2_mark = (current_server == 2 && winner == 0) ? " *" : "  ";
    bool is_deuce = (score_p1 >= 10 && score_p2 >= 10 && score_p1 == score_p2);
    ImGui::Text("%sPlayer 1: %d   |   %s: %d%s%s",
                p1_mark, score_p1, vs_ai ? "AI" : "Player 2", score_p2, p2_mark,
                is_deuce ? "   [DEUCE]" : "");
    ImGui::End();

    // Callout banner for point reasons / faults
    if (winner == 0 && status_msg && status_msg[0] != '\0' && status_timer > 0.0f) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 56.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.55f);
        ImGui::Begin("Callout", NULL,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
        ImGui::Text("%s", status_msg);
        ImGui::End();
    }

    // Match over overlay
    if (winner != 0) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.45f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(280, 150), ImGuiCond_Always);
        ImGui::Begin("Match Over", NULL, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);
        ImGui::Text("%s Wins! (%d - %d)", (winner == 1) ? "Player 1" : (vs_ai ? "AI" : "Player 2"), score_p1, score_p2);
        ImGui::Spacing();
        if (ImGui::Button("Play Again (SPACE)", ImVec2(-1, 34)) && out_rematch) {
            *out_rematch = true;
        }
        if (ImGui::Button("Main Menu (ESC)", ImVec2(-1, 32)) && out_menu) {
            *out_menu = true;
        }
        ImGui::End();
    }

    // Bottom controls bar
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y - 12.0f), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.45f);
    ImGui::Begin("Controls", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    if (vs_ai) {
        ImGui::Text("LMB Drag: Right Swing  |  RMB Drag: Left Swing (Speed = Power)  |  WASD: Move  |  ESC: Menu");
    } else {
        ImGui::Text("LMB Right / RMB Left: P1 Swing  |  WASD: P1  |  Arrows: P2  |  ESC: Menu");
    }
    ImGui::End();

    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void ui_cleanup(void) {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
}
