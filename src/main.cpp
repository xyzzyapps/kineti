#include "gl_compat.h"
#include <SDL.h>
#include <SDL_opengl.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#ifndef __EMSCRIPTEN__
#include <spdlog/sinks/basic_file_sink.h>
#else
#include <emscripten.h>
#endif
#ifdef KINETI_HAS_TRACY
#include <tracy/Tracy.hpp>
#else
#define ZoneScoped
#define FrameMark
#endif
#include <memory>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "game.h"
#include "audio.h"
#include "db.h"
#include "net.h"
#include "video.h"
#include "ui.h"
#include "imgui_impl_sdl2.h"

struct AppState {
    SDL_Window* window;
    SDL_GLContext gl_context;
    GameState state;
    GameContext* game_ctx;
    AudioContext* audio_ctx;
    DBContext* db_ctx;
    NetContext* net_ctx;
    VideoContext* video_ctx;
    bool quit;
    bool vs_ai;
    bool record_video;
    bool vsync_ok;
    bool demo_mode;
    int demo_frames_left;
    Uint32 start_time;
    Uint64 perf_freq;
    Uint64 last_counter;
    int playing_frame_count;
};

static void init_logging(void) {
    std::vector<spdlog::sink_ptr> sinks;
    sinks.push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
#ifndef __EMSCRIPTEN__
    sinks.push_back(std::make_shared<spdlog::sinks::basic_file_sink_mt>("app.log", true));
#endif
    auto logger = std::make_shared<spdlog::logger>("kineti", sinks.begin(), sinks.end());
    logger->set_level(spdlog::level::trace);
    logger->flush_on(spdlog::level::trace);
    logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] %v");
    spdlog::set_default_logger(logger);
    spdlog::flush_on(spdlog::level::trace);
}

static void main_loop_tick(void* arg) {
    ZoneScoped;
    AppState* app = (AppState*)arg;

    float delta_time = 1.0f / 60.0f;
    if (!app->demo_mode) {
        Uint64 current_counter = SDL_GetPerformanceCounter();
        if (current_counter > app->last_counter && app->perf_freq > 0) {
            delta_time = (float)((double)(current_counter - app->last_counter) / (double)app->perf_freq);
        }
        app->last_counter = current_counter;
        if (delta_time <= 0.0f || delta_time > 0.1f) {
            delta_time = 1.0f / 60.0f;
        }
    }

    int mouse_rel_x = 0;
    int mouse_rel_y = 0;
    SDL_Event e;

    while (SDL_PollEvent(&e) != 0) {
        ImGui_ImplSDL2_ProcessEvent(&e);
        if (e.type == SDL_QUIT) {
            spdlog::info("SDL_QUIT received");
            app->quit = true;
        } else if (e.type == SDL_MOUSEMOTION) {
            mouse_rel_x += e.motion.xrel;
            mouse_rel_y += e.motion.yrel;
        } else if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE && app->state == STATE_PLAYING) {
            spdlog::info("ESC pressed: returning to STATE_MENU");
            if (app->video_ctx) {
                audio_set_capture_mode(app->audio_ctx, false, false);
                video_cleanup(app->video_ctx);
                app->video_ctx = NULL;
            }
            app->state = STATE_MENU;
        } else if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_SPACE &&
                   app->state == STATE_PLAYING && app->game_ctx && app->game_ctx->winner != 0) {
            game_reset_match(app->game_ctx, app->vs_ai);
        }
    }

    glClearColor(0.08f, 0.10f, 0.14f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    if (app->state == STATE_LOADING) {
        if (SDL_GetTicks() - app->start_time > 2000) {
            spdlog::info("Transition STATE_LOADING -> STATE_MENU");
            app->game_ctx = game_init(app->audio_ctx, app->db_ctx);
            app->state = STATE_MENU;
        }
    } else if (app->state == STATE_MENU) {
        if (app->game_ctx) game_render(app->game_ctx);
        ui_render(&app->state, &app->vs_ai, &app->record_video);
        if (app->state == STATE_PLAYING) {
            spdlog::info("Transition STATE_MENU -> STATE_PLAYING (vs_ai={}, record_video={})", app->vs_ai, app->record_video);
            if (app->game_ctx) game_reset_match(app->game_ctx, app->vs_ai);
            app->playing_frame_count = 0;
            if (app->record_video && !app->video_ctx) {
                app->video_ctx = video_init("recording.mp4", 800, 600);
                if (app->video_ctx) {
                    audio_set_capture_mode(app->audio_ctx, true, false);
                } else {
                    spdlog::warn("video_init failed or returned NULL; continuing without MP4 capture");
                }
            }
        }
    } else if (app->state == STATE_PLAYING) {
        if (app->game_ctx) {
            bool trace_frame = (app->playing_frame_count < 3);
            if (trace_frame) spdlog::trace("[frame {}] start (dt={:.4f})", app->playing_frame_count, delta_time);

            int mx = 0, my = 0;
            Uint32 mouse_buttons = SDL_GetMouseState(&mx, &my);
            bool left_down = (mouse_buttons & SDL_BUTTON_LMASK) != 0;
            bool right_down = (mouse_buttons & SDL_BUTTON_RMASK) != 0;
            game_handle_mouse(app->game_ctx, mx, my, mouse_rel_x, mouse_rel_y, left_down, right_down, delta_time);

            const uint8_t* keyboard_state = SDL_GetKeyboardState(NULL);
            game_handle_input(app->game_ctx, keyboard_state, delta_time);
            game_update(app->game_ctx, delta_time);

            if (app->net_ctx) {
                float lx, ly, lz;
                int local_id = app->net_ctx->is_server ? 1 : 2;
                int remote_id = app->net_ctx->is_server ? 2 : 1;
                game_get_paddle_position(app->game_ctx, local_id, &lx, &ly, &lz);
                net_update(app->net_ctx, lx, ly, lz);
                if (app->net_ctx->has_remote_data) {
                    game_set_remote_paddle(app->game_ctx, remote_id, app->net_ctx->remote_paddle.x, app->net_ctx->remote_paddle.y, app->net_ctx->remote_paddle.z);
                }
            }

            game_render(app->game_ctx);

            bool hud_rematch = false;
            bool hud_menu = false;
            ui_render_hud(app->game_ctx->score_p1, app->game_ctx->score_p2, app->game_ctx->current_server,
                          app->game_ctx->vs_ai, app->game_ctx->status_msg, app->game_ctx->status_timer,
                          app->game_ctx->winner, &hud_rematch, &hud_menu);
            if (hud_rematch) {
                game_reset_match(app->game_ctx, app->vs_ai);
            } else if (hud_menu) {
                if (app->video_ctx) {
                    audio_set_capture_mode(app->audio_ctx, false, false);
                    video_cleanup(app->video_ctx);
                    app->video_ctx = NULL;
                }
                app->state = STATE_MENU;
            }

            if (app->video_ctx) {
                video_add_frame(app->video_ctx);
                if (app->demo_mode) {
                    int16_t pcm[735 * 2];
                    audio_mix_offline_frames(app->audio_ctx, pcm, 735);
                    video_add_audio(app->video_ctx, pcm, 735);
                } else {
                    int16_t pcm[4096 * 2];
                    size_t pulled = audio_pull_captured_frames(app->audio_ctx, pcm, 4096);
                    if (pulled > 0) {
                        video_add_audio(app->video_ctx, pcm, pulled);
                    }
                }
            }

            app->playing_frame_count++;
            if (app->demo_mode) {
                if (app->game_ctx->winner != 0) {
                    game_reset_match(app->game_ctx, true);
                    app->game_ctx->demo_ai_vs_ai = true;
                }
                app->demo_frames_left--;
                if (app->demo_frames_left <= 0) {
                    spdlog::info("Demo recording complete; exiting cleanly");
                    app->quit = true;
                }
            }
        }
    }

    SDL_GL_SwapWindow(app->window);
#ifndef __EMSCRIPTEN__
    if (!app->vsync_ok && !app->demo_mode) SDL_Delay(1);
#endif
    FrameMark;

#ifdef __EMSCRIPTEN__
    if (app->quit) {
        emscripten_cancel_main_loop();
    }
#endif
}

int main(int argc, char* argv[]) {
    init_logging();
    spdlog::info("=== Kineti starting ===");

    bool demo_mode = false;
    int demo_seconds = 14;
    const char* demo_output = "demo.mp4";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--demo-record") == 0 && i + 2 < argc) {
            demo_mode = true;
            demo_seconds = atoi(argv[i + 1]);
            if (demo_seconds <= 0) demo_seconds = 12;
            demo_output = argv[i + 2];
            i += 2;
        }
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0) {
        spdlog::error("SDL could not initialize! SDL_Error: {}", SDL_GetError());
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

    SDL_Window* window = SDL_CreateWindow("Kineti Engine - Table Tennis Example",
                                          SDL_WINDOWPOS_UNDEFINED,
                                          SDL_WINDOWPOS_UNDEFINED,
                                          800, 600,
                                          SDL_WINDOW_SHOWN | SDL_WINDOW_OPENGL);

    if (window == NULL) {
        spdlog::error("Window could not be created! SDL_Error: {}", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_GLContext gl_context = SDL_GL_CreateContext(window);
    if (!gl_context) {
        spdlog::error("OpenGL context could not be created! SDL_Error: {}", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    bool vsync_ok = demo_mode ? false : (SDL_GL_SetSwapInterval(1) == 0);
    if (!demo_mode) {
        if (!vsync_ok) {
            spdlog::warn("SDL_GL_SetSwapInterval(1) failed ({}); using frame delay fallback", SDL_GetError());
        } else {
            spdlog::info("VSync enabled (swap interval = 1)");
        }
    }

#ifndef __EMSCRIPTEN__
    glewExperimental = GL_TRUE;
    GLenum err = glewInit();
    if (GLEW_OK != err) {
        spdlog::error("GLEW initialization failed: {}", (const char*)glewGetErrorString(err));
        SDL_GL_DeleteContext(gl_context);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
#endif

    spdlog::info("Initialized Kineti (GL Renderer: {}, GL Version: {})",
                 (const char*)glGetString(GL_RENDERER),
                 (const char*)glGetString(GL_VERSION));

    glViewport(0, 0, 800, 600);
    glEnable(GL_DEPTH_TEST);

    static AppState app = {};
    app.window = window;
    app.gl_context = gl_context;
    app.state = STATE_LOADING;
    app.audio_ctx = audio_init();
    app.db_ctx = db_init("scores.db");
    app.net_ctx = net_init(false, "127.0.0.1", 12345);
    app.vs_ai = true;
    app.vsync_ok = vsync_ok;
    app.demo_mode = demo_mode;
    app.demo_frames_left = demo_seconds * 60;
    app.start_time = SDL_GetTicks();
    app.perf_freq = SDL_GetPerformanceFrequency();
    app.last_counter = SDL_GetPerformanceCounter();

    ui_init(window);

    if (demo_mode) {
        spdlog::info("Running in --demo-record mode ({}s -> {})", demo_seconds, demo_output);
        app.game_ctx = game_init(app.audio_ctx, app.db_ctx);
        game_reset_match(app.game_ctx, true);
        app.game_ctx->demo_ai_vs_ai = true;
        app.state = STATE_PLAYING;
        app.video_ctx = video_init(demo_output, 800, 600);
        if (app.video_ctx) {
            audio_set_capture_mode(app.audio_ctx, false, true);
        }
    }

#ifdef __EMSCRIPTEN__
    app.game_ctx = game_init(app.audio_ctx, app.db_ctx);
    app.state = STATE_MENU;
    emscripten_set_main_loop_arg(main_loop_tick, &app, 0, 1);
#else
    while (!app.quit) {
        main_loop_tick(&app);
    }
#endif

    spdlog::info("Shutting down subsystems");
    if (app.video_ctx) {
        audio_set_capture_mode(app.audio_ctx, false, false);
        video_cleanup(app.video_ctx);
    }
    ui_cleanup();
    if (app.net_ctx) net_cleanup(app.net_ctx);
    if (app.db_ctx) db_cleanup(app.db_ctx);
    if (app.audio_ctx) audio_cleanup(app.audio_ctx);
    if (app.game_ctx) game_cleanup(app.game_ctx);
    SDL_GL_DeleteContext(gl_context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    spdlog::info("Shutdown complete");

    return 0;
}
