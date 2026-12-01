#ifndef GAME_H
#define GAME_H

#include <flecs.h>
#include <box2d/box2d.h>
#include <stdbool.h>
#include <stdint.h>
#include "physics_wrapper.h"
#include "audio.h"
#include "db.h"

// Components
typedef struct {
    float x, y, z;
} Position;

typedef struct {
    float vx, vy;
} Velocity;

typedef struct {
    BulletBody body_id;
} PhysicsBody;

typedef struct {
    float width, height;
    uint8_t r, g, b;
} Renderable;

typedef struct {
    int id;
} PlayerID;

// Tags
typedef struct { int dummy; } Racket;
typedef struct { int dummy; } Ball;

// Rally Phases
typedef enum {
    RALLY_SERVE_WAIT = 0,
    RALLY_SERVE_IN_PLAY = 1,
    RALLY_ACTIVE = 2,
    RALLY_MATCH_OVER = 3
} RallyPhase;

// Global Game Context
typedef struct {
    b2WorldId world_id;
    BulletWorld bullet_world;
    BulletBody ball_body;
    BulletBody racket_r1;
    BulletBody racket_r2;
    ecs_world_t* ecs;
    ecs_query_t* ball_query;
    ecs_query_t* render_query;
    AudioContext* audio_ctx;
    DBContext* db_ctx;
    int score_p1;
    int score_p2;
    bool vs_ai;
    bool demo_ai_vs_ai;
    int rally_phase;
    int current_server;
    int last_hitter;
    bool serve_own_bounce;
    int bounces_on_target;
    float prev_ball_vx;
    float prev_ball_vy;
    float bounce_cooldown;
    float net_cooldown;
    float stall_timer;
    float serve_timer;
    float hit_cooldown;
    float shake_intensity;
    int winner;
    char status_msg[96];
    float status_timer;
    int swing_side;
    float swing_vx, swing_vy, swing_vz;
    float swing_power;
    float swing_hold_timer;
    float paddle1_yaw, paddle1_pitch;
    float p2_vx, p2_vz;
    float paddle2_yaw, paddle2_pitch;
    float spin_y, spin_z;
    bool is_dragging;
    void* particle_system;
    void* basic_shader;
} GameContext;

#ifdef __cplusplus
extern "C" {
#endif

// Functions
GameContext* game_init(AudioContext* audio_ctx, DBContext* db_ctx);
void game_reset_match(GameContext* ctx, bool vs_ai);
void game_handle_input(GameContext* ctx, const uint8_t* keyboard_state, float delta_time);
void game_handle_mouse(GameContext* ctx, int mouse_x, int mouse_y, int rel_x, int rel_y, bool left_down, bool right_down, float delta_time);
void game_update(GameContext* ctx, float delta_time);
void game_render(GameContext* ctx);
void game_set_remote_paddle(GameContext* ctx, int id, float x, float y, float z);
void game_get_paddle_position(GameContext* ctx, int id, float* x, float* y, float* z);
void game_cleanup(GameContext* ctx);

#ifdef __cplusplus
}
#endif

#endif
