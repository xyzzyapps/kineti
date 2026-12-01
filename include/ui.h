#ifndef UI_H
#define UI_H

#include <SDL.h>
#include <stdbool.h>

typedef enum {
    STATE_LOADING,
    STATE_MENU,
    STATE_PLAYING
} GameState;

#ifdef __cplusplus
extern "C" {
#endif

void ui_init(SDL_Window* window);
void ui_render(GameState* state, bool* vs_ai, bool* record_video);
void ui_render_hud(int score_p1, int score_p2, int current_server, bool vs_ai,
                   const char* status_msg, float status_timer, int winner,
                   bool* out_rematch, bool* out_menu);
void ui_cleanup(void);

#ifdef __cplusplus
}
#endif

#endif
