#include "gl_compat.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include "game.h"
#include "shader.h"
#include "particles.h"
#include <SDL.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cmath>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <vector>

#ifdef __EMSCRIPTEN__
static const char* litVShader = R"(#version 300 es
precision mediump float;
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
uniform mat4 uMVP;
uniform mat4 uModel;
out vec3 Normal;
out vec3 FragPos;
void main() {
    FragPos = vec3(uModel * vec4(aPos, 1.0));
    Normal = mat3(transpose(inverse(uModel))) * aNormal;
    gl_Position = uMVP * vec4(aPos, 1.0);
}
)";

static const char* litFShader = R"(#version 300 es
precision mediump float;
in vec3 Normal;
in vec3 FragPos;
out vec4 FragColor;
uniform vec3 uColor;
uniform vec3 uLightDir;
uniform vec3 uViewPos;
void main() {
    vec3 norm = normalize(Normal);
    vec3 lightDir = normalize(uLightDir);
    float diff = max(dot(norm, lightDir), 0.0);
    vec3 viewDir = normalize(uViewPos - FragPos);
    vec3 halfDir = normalize(lightDir + viewDir);
    float spec = pow(max(dot(norm, halfDir), 0.0), 32.0) * 0.25;
    vec3 ambient = 0.35 * uColor;
    vec3 diffuse = 0.65 * diff * uColor;
    FragColor = vec4(ambient + diffuse + vec3(spec), 1.0);
}
)";
#else
static const char* litVShader = R"(#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
uniform mat4 uMVP;
uniform mat4 uModel;
out vec3 Normal;
out vec3 FragPos;
void main() {
    FragPos = vec3(uModel * vec4(aPos, 1.0));
    Normal = mat3(transpose(inverse(uModel))) * aNormal;
    gl_Position = uMVP * vec4(aPos, 1.0);
}
)";

static const char* litFShader = R"(#version 330 core
in vec3 Normal;
in vec3 FragPos;
out vec4 FragColor;
uniform vec3 uColor;
uniform vec3 uLightDir;
uniform vec3 uViewPos;
void main() {
    vec3 norm = normalize(Normal);
    vec3 lightDir = normalize(uLightDir);
    float diff = max(dot(norm, lightDir), 0.0);
    vec3 viewDir = normalize(uViewPos - FragPos);
    vec3 halfDir = normalize(lightDir + viewDir);
    float spec = pow(max(dot(norm, halfDir), 0.0), 32.0) * 0.25;
    vec3 ambient = 0.35 * uColor;
    vec3 diffuse = 0.65 * diff * uColor;
    FragColor = vec4(ambient + diffuse + vec3(spec), 1.0);
}
)";
#endif

// Global VAOs
static unsigned int cubeVAO = 0, cubeVBO = 0;
static unsigned int sphereVAO = 0, sphereVBO = 0, sphereEBO = 0;
static GLsizei sphereIndexCount = 0;

static void init_render_data() {
    static const float cubeVertices[] = {
        // Back face (-Z)
        -0.5f, -0.5f, -0.5f,  0.0f,  0.0f, -1.0f,
         0.5f,  0.5f, -0.5f,  0.0f,  0.0f, -1.0f,
         0.5f, -0.5f, -0.5f,  0.0f,  0.0f, -1.0f,
         0.5f,  0.5f, -0.5f,  0.0f,  0.0f, -1.0f,
        -0.5f, -0.5f, -0.5f,  0.0f,  0.0f, -1.0f,
        -0.5f,  0.5f, -0.5f,  0.0f,  0.0f, -1.0f,
        // Front face (+Z)
        -0.5f, -0.5f,  0.5f,  0.0f,  0.0f,  1.0f,
         0.5f, -0.5f,  0.5f,  0.0f,  0.0f,  1.0f,
         0.5f,  0.5f,  0.5f,  0.0f,  0.0f,  1.0f,
         0.5f,  0.5f,  0.5f,  0.0f,  0.0f,  1.0f,
        -0.5f,  0.5f,  0.5f,  0.0f,  0.0f,  1.0f,
        -0.5f, -0.5f,  0.5f,  0.0f,  0.0f,  1.0f,
        // Left face (-X)
        -0.5f,  0.5f,  0.5f, -1.0f,  0.0f,  0.0f,
        -0.5f,  0.5f, -0.5f, -1.0f,  0.0f,  0.0f,
        -0.5f, -0.5f, -0.5f, -1.0f,  0.0f,  0.0f,
        -0.5f, -0.5f, -0.5f, -1.0f,  0.0f,  0.0f,
        -0.5f, -0.5f,  0.5f, -1.0f,  0.0f,  0.0f,
        -0.5f,  0.5f,  0.5f, -1.0f,  0.0f,  0.0f,
        // Right face (+X)
         0.5f,  0.5f,  0.5f,  1.0f,  0.0f,  0.0f,
         0.5f, -0.5f, -0.5f,  1.0f,  0.0f,  0.0f,
         0.5f,  0.5f, -0.5f,  1.0f,  0.0f,  0.0f,
         0.5f, -0.5f, -0.5f,  1.0f,  0.0f,  0.0f,
         0.5f,  0.5f,  0.5f,  1.0f,  0.0f,  0.0f,
         0.5f, -0.5f,  0.5f,  1.0f,  0.0f,  0.0f,
        // Bottom face (-Y)
        -0.5f, -0.5f, -0.5f,  0.0f, -1.0f,  0.0f,
         0.5f, -0.5f, -0.5f,  0.0f, -1.0f,  0.0f,
         0.5f, -0.5f,  0.5f,  0.0f, -1.0f,  0.0f,
         0.5f, -0.5f,  0.5f,  0.0f, -1.0f,  0.0f,
        -0.5f, -0.5f,  0.5f,  0.0f, -1.0f,  0.0f,
        -0.5f, -0.5f, -0.5f,  0.0f, -1.0f,  0.0f,
        // Top face (+Y)
        -0.5f,  0.5f, -0.5f,  0.0f,  1.0f,  0.0f,
         0.5f,  0.5f,  0.5f,  0.0f,  1.0f,  0.0f,
         0.5f,  0.5f, -0.5f,  0.0f,  1.0f,  0.0f,
         0.5f,  0.5f,  0.5f,  0.0f,  1.0f,  0.0f,
        -0.5f,  0.5f, -0.5f,  0.0f,  1.0f,  0.0f,
        -0.5f,  0.5f,  0.5f,  0.0f,  1.0f,  0.0f
    };

    glGenVertexArrays(1, &cubeVAO);
    glGenBuffers(1, &cubeVBO);
    glBindVertexArray(cubeVAO);
    glBindBuffer(GL_ARRAY_BUFFER, cubeVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(cubeVertices), cubeVertices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);

    // UV Sphere (radius 1.0)
    const int stacks = 16;
    const int slices = 24;
    const float pi = 3.14159265359f;
    std::vector<float> sphereVerts;
    std::vector<unsigned int> sphereIndices;

    for (int i = 0; i <= stacks; i++) {
        float v = (float)i / stacks;
        float phi = v * pi;
        for (int j = 0; j <= slices; j++) {
            float u = (float)j / slices;
            float theta = u * 2.0f * pi;
            float x = sinf(phi) * cosf(theta);
            float y = cosf(phi);
            float z = sinf(phi) * sinf(theta);
            sphereVerts.push_back(x);
            sphereVerts.push_back(y);
            sphereVerts.push_back(z);
            sphereVerts.push_back(x);
            sphereVerts.push_back(y);
            sphereVerts.push_back(z);
        }
    }
    for (int i = 0; i < stacks; i++) {
        for (int j = 0; j < slices; j++) {
            unsigned int first = i * (slices + 1) + j;
            unsigned int second = first + slices + 1;
            sphereIndices.push_back(first);
            sphereIndices.push_back(second);
            sphereIndices.push_back(first + 1);
            sphereIndices.push_back(second);
            sphereIndices.push_back(second + 1);
            sphereIndices.push_back(first + 1);
        }
    }
    sphereIndexCount = (GLsizei)sphereIndices.size();

    glGenVertexArrays(1, &sphereVAO);
    glGenBuffers(1, &sphereVBO);
    glGenBuffers(1, &sphereEBO);
    glBindVertexArray(sphereVAO);
    glBindBuffer(GL_ARRAY_BUFFER, sphereVBO);
    glBufferData(GL_ARRAY_BUFFER, sphereVerts.size() * sizeof(float), sphereVerts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sphereEBO);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sphereIndices.size() * sizeof(unsigned int), sphereIndices.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
}

static void draw_box_rot(Shader* shader, const glm::mat4& vp, const glm::vec3& pos, const glm::vec3& local_offset,
                         const glm::vec3& scale, float yaw, float pitch, const glm::vec3& color) {
    glm::mat4 model = glm::translate(glm::mat4(1.0f), pos);
    if (yaw != 0.0f) model = glm::rotate(model, yaw, glm::vec3(0.0f, 1.0f, 0.0f));
    if (pitch != 0.0f) model = glm::rotate(model, pitch, glm::vec3(0.0f, 0.0f, 1.0f));
    if (local_offset != glm::vec3(0.0f)) model = glm::translate(model, local_offset);
    model = glm::scale(model, scale);
    glm::mat4 mvp = vp * model;
    shader->setMat4("uModel", glm::value_ptr(model));
    shader->setMat4("uMVP", glm::value_ptr(mvp));
    shader->setVec3("uColor", color.r, color.g, color.b);
    glBindVertexArray(cubeVAO);
    glDrawArrays(GL_TRIANGLES, 0, 36);
}

static void draw_box(Shader* shader, const glm::mat4& vp, const glm::vec3& pos, const glm::vec3& scale, const glm::vec3& color) {
    draw_box_rot(shader, vp, pos, glm::vec3(0.0f), scale, 0.0f, 0.0f, color);
}

static void draw_sphere(Shader* shader, const glm::mat4& vp, const glm::vec3& pos, const glm::vec3& scale, const glm::vec3& color) {
    glm::mat4 model = glm::translate(glm::mat4(1.0f), pos);
    model = glm::scale(model, scale);
    glm::mat4 mvp = vp * model;
    shader->setMat4("uModel", glm::value_ptr(model));
    shader->setMat4("uMVP", glm::value_ptr(mvp));
    shader->setVec3("uColor", color.r, color.g, color.b);
    glBindVertexArray(sphereVAO);
    glDrawElements(GL_TRIANGLES, sphereIndexCount, GL_UNSIGNED_INT, 0);
}

// Systems
void PhysicsSystem(ecs_iter_t *it) {
    PhysicsBody *pb = (PhysicsBody*)ecs_field(it, PhysicsBody, 0);
    Position *p = (Position*)ecs_field(it, Position, 1);
    if (!pb || !p) return;

    for (int i = 0; i < it->count; i++) {
        bullet_get_position(pb[i].body_id, &p[i].x, &p[i].y, &p[i].z);
    }
}

static const char* side_name(const GameContext* ctx, int side) {
    if (side == 1) return "Player 1";
    return ctx->vs_ai ? "AI" : "Player 2";
}

static void set_status(GameContext* ctx, const char* msg, float duration) {
    snprintf(ctx->status_msg, sizeof(ctx->status_msg), "%s", msg);
    ctx->status_timer = duration;
}

static void stage_serve(GameContext* ctx) {
    float serve_x = (ctx->current_server == 1) ? -1.10f : 1.10f;
    bullet_reset_ball(ctx->ball_body, serve_x, 0.36f, 0.0f);
    ctx->rally_phase = RALLY_SERVE_WAIT;
    ctx->serve_timer = 0.70f;
    ctx->last_hitter = ctx->current_server;
    ctx->serve_own_bounce = false;
    ctx->bounces_on_target = 0;
    ctx->prev_ball_vx = 0.0f;
    ctx->prev_ball_vy = 0.0f;
    ctx->spin_y = 0.0f;
    ctx->spin_z = 0.0f;
    ctx->bounce_cooldown = 0.0f;
    ctx->net_cooldown = 0.0f;
    ctx->stall_timer = 0.0f;
}

static void award_point(GameContext* ctx, int scorer, const char* reason) {
    if (ctx->rally_phase == RALLY_MATCH_OVER) return;

    if (scorer == 1) {
        ctx->score_p1++;
    } else {
        ctx->score_p2++;
    }
    if (ctx->audio_ctx) {
        audio_play_score(ctx->audio_ctx, scorer == 1);
    }

    spdlog::info("Point {} ({}) | Score: {} - {}", side_name(ctx, scorer), reason, ctx->score_p1, ctx->score_p2);

    // Official 11-point table tennis match rule (win by 2)
    int diff = abs(ctx->score_p1 - ctx->score_p2);
    if ((ctx->score_p1 >= 11 || ctx->score_p2 >= 11) && diff >= 2) {
        ctx->winner = scorer;
        ctx->rally_phase = RALLY_MATCH_OVER;
        if (ctx->db_ctx) {
            db_save_score(ctx->db_ctx, side_name(ctx, scorer), (scorer == 1) ? ctx->score_p1 : ctx->score_p2);
        }
        char win_buf[96];
        snprintf(win_buf, sizeof(win_buf), "%s Wins %d - %d!", side_name(ctx, scorer), ctx->score_p1, ctx->score_p2);
        set_status(ctx, win_buf, 10.0f);
        bullet_reset_ball(ctx->ball_body, 0.0f, 0.36f, 0.0f);
        return;
    }

    // Official serve rotation: every 2 points, or every 1 point at Deuce (10-10+)
    int total_points = ctx->score_p1 + ctx->score_p2;
    if (ctx->score_p1 >= 10 && ctx->score_p2 >= 10) {
        ctx->current_server = (total_points % 2 == 0) ? 1 : 2;
    } else {
        ctx->current_server = ((total_points / 2) % 2 == 0) ? 1 : 2;
    }

    char msg[96];
    if (ctx->score_p1 >= 10 && ctx->score_p2 >= 10 && ctx->score_p1 == ctx->score_p2) {
        snprintf(msg, sizeof(msg), "DEUCE! (%s: %s)", side_name(ctx, scorer), reason);
    } else {
        snprintf(msg, sizeof(msg), "%s Point - %s", side_name(ctx, scorer), reason);
    }
    set_status(ctx, msg, 1.8f);
    stage_serve(ctx);
}

GameContext* game_init(AudioContext* audio_ctx, DBContext* db_ctx) {
    spdlog::info("game_init: starting initialization");
    GameContext* ctx = (GameContext*)calloc(1, sizeof(GameContext));
    ctx->shake_intensity = 0.0f;
    ctx->audio_ctx = audio_ctx;
    ctx->db_ctx = db_ctx;
    ctx->vs_ai = true;
    ctx->current_server = 1;
    
    if (cubeVAO == 0) {
        init_render_data();
        spdlog::debug("game_init: initialized cubeVAO={}, sphereVAO={}", cubeVAO, sphereVAO);
    }
    
    ctx->basic_shader = new Shader(litVShader, litFShader);
    ctx->particle_system = new ParticleSystem(1000);
    spdlog::debug("game_init: lit shader and particle system created");

    // Initialize Box2D 3.0 (available for 2D UI or secondary physics)
    b2WorldDef worldDef = b2DefaultWorldDef();
    worldDef.gravity = b2Vec2{0.0f, 0.0f};
    ctx->world_id = b2CreateWorld(&worldDef);
    
    // Initialize Bullet Physics (3D Wrapper)
    ctx->bullet_world = bullet_init();
    spdlog::debug("game_init: bullet_world={}", ctx->bullet_world);
    
    // Initialize Flecs
    ctx->ecs = ecs_init();
    spdlog::debug("game_init: flecs ecs={}", (void*)ctx->ecs);
    
    // Register Components
    ECS_COMPONENT(ctx->ecs, Position);
    ECS_COMPONENT(ctx->ecs, Velocity);
    ECS_COMPONENT(ctx->ecs, PhysicsBody);
    ECS_COMPONENT(ctx->ecs, Renderable);
    ECS_COMPONENT(ctx->ecs, PlayerID);
    ECS_TAG(ctx->ecs, Racket);
    ECS_TAG(ctx->ecs, Ball);
    
    // Register Systems (typed terms avoid Flecs script/meta addons)
    ecs_entity_desc_t sys_ent_desc = {};
    sys_ent_desc.name = "PhysicsSystem";
    ecs_id_t sys_add[2] = { ecs_pair(EcsDependsOn, EcsOnUpdate), 0 };
    sys_ent_desc.add = sys_add;

    ecs_system_desc_t sys_desc = {};
    sys_desc.entity = ecs_entity_init(ctx->ecs, &sys_ent_desc);
    sys_desc.query.terms[0].id = ecs_id(PhysicsBody);
    sys_desc.query.terms[1].id = ecs_id(Position);
    sys_desc.callback = PhysicsSystem;
    ecs_system_init(ctx->ecs, &sys_desc);

    // Cache Flecs queries
    ecs_query_desc_t ball_q_desc = {};
    ball_q_desc.terms[0].id = ecs_id(Ball);
    ball_q_desc.terms[1].id = ecs_id(Position);
    ctx->ball_query = ecs_query_init(ctx->ecs, &ball_q_desc);

    ecs_query_desc_t render_q_desc = {};
    render_q_desc.terms[0].id = ecs_id(Position);
    render_q_desc.terms[1].id = ecs_id(Renderable);
    ctx->render_query = ecs_query_init(ctx->ecs, &render_q_desc);
    
    // Create 3D Table (top surface at y = +0.01) & Center Net in Bullet
    bullet_create_table(ctx->bullet_world, 0.0f, -0.02f, 0.0f, 1.37f, 0.03f, 0.76f);
    bullet_create_table(ctx->bullet_world, 0.0f, 0.08f, 0.0f, 0.015f, 0.07f, 0.76f);

    // Create 3D Ball in Bullet
    ctx->ball_body = bullet_create_ball(ctx->bullet_world, -1.10f, 0.36f, 0.0f, 0.025f, 0.027f);

    // Create Ball Entity in Flecs
    ecs_entity_desc_t ball_desc = {};
    ball_desc.name = "Ball";
    ecs_entity_t ball = ecs_entity_init(ctx->ecs, &ball_desc);
    ecs_add_id(ctx->ecs, ball, ecs_id(Ball));
    Position pos = {-1.10f, 0.36f, 0.0f};
    ecs_set_id(ctx->ecs, ball, ecs_id(Position), sizeof(Position), &pos);
    Renderable rend = {0.035f, 0.035f, 255, 240, 200};
    ecs_set_id(ctx->ecs, ball, ecs_id(Renderable), sizeof(Renderable), &rend);
    PhysicsBody pb = {ctx->ball_body};
    ecs_set_id(ctx->ecs, ball, ecs_id(PhysicsBody), sizeof(PhysicsBody), &pb);

    // Create 3D Racket 1 (Left, Red)
    ctx->racket_r1 = bullet_create_racket(ctx->bullet_world, -1.30f, 0.24f, 0.0f, 0.1f);
    ecs_entity_desc_t r1_desc = {};
    r1_desc.name = "Racket1";
    ecs_entity_t r1 = ecs_entity_init(ctx->ecs, &r1_desc);
    ecs_add_id(ctx->ecs, r1, ecs_id(Racket));
    Position r1_pos = {-1.30f, 0.24f, 0.0f};
    ecs_set_id(ctx->ecs, r1, ecs_id(Position), sizeof(Position), &r1_pos);
    PlayerID pid1 = {1};
    ecs_set_id(ctx->ecs, r1, ecs_id(PlayerID), sizeof(PlayerID), &pid1);
    PhysicsBody pb1 = {ctx->racket_r1};
    ecs_set_id(ctx->ecs, r1, ecs_id(PhysicsBody), sizeof(PhysicsBody), &pb1);
    Renderable rend1 = {0.18f, 0.18f, 230, 65, 65};
    ecs_set_id(ctx->ecs, r1, ecs_id(Renderable), sizeof(Renderable), &rend1);

    // Create 3D Racket 2 (Right, Blue)
    ctx->racket_r2 = bullet_create_racket(ctx->bullet_world, 1.30f, 0.24f, 0.0f, 0.1f);
    ecs_entity_desc_t r2_desc = {};
    r2_desc.name = "Racket2";
    ecs_entity_t r2 = ecs_entity_init(ctx->ecs, &r2_desc);
    ecs_add_id(ctx->ecs, r2, ecs_id(Racket));
    Position r2_pos = {1.30f, 0.24f, 0.0f};
    ecs_set_id(ctx->ecs, r2, ecs_id(Position), sizeof(Position), &r2_pos);
    PlayerID pid2 = {2};
    ecs_set_id(ctx->ecs, r2, ecs_id(PlayerID), sizeof(PlayerID), &pid2);
    PhysicsBody pb2 = {ctx->racket_r2};
    ecs_set_id(ctx->ecs, r2, ecs_id(PhysicsBody), sizeof(PhysicsBody), &pb2);
    Renderable rend2 = {0.18f, 0.18f, 65, 130, 240};
    ecs_set_id(ctx->ecs, r2, ecs_id(Renderable), sizeof(Renderable), &rend2);

    stage_serve(ctx);
    spdlog::info("game_init: complete");
    return ctx;
}

void game_reset_match(GameContext* ctx, bool vs_ai) {
    if (!ctx) return;
    ctx->vs_ai = vs_ai;
    ctx->score_p1 = 0;
    ctx->score_p2 = 0;
    ctx->winner = 0;
    ctx->current_server = 1;
    ctx->hit_cooldown = 0.0f;
    ctx->shake_intensity = 0.0f;
    ctx->swing_side = 0;
    ctx->swing_vx = 0.0f;
    ctx->swing_vy = 0.0f;
    ctx->swing_vz = 0.0f;
    ctx->swing_power = 0.0f;
    ctx->swing_hold_timer = 0.0f;
    ctx->paddle1_yaw = 0.0f;
    ctx->paddle1_pitch = 0.0f;
    ctx->p2_vx = 0.0f;
    ctx->p2_vz = 0.0f;
    ctx->paddle2_yaw = 0.0f;
    ctx->paddle2_pitch = 0.0f;
    ctx->spin_y = 0.0f;
    ctx->spin_z = 0.0f;
    ctx->is_dragging = false;
    bullet_set_position(ctx->racket_r1, -1.30f, 0.24f, 0.0f);
    bullet_set_position(ctx->racket_r2, 1.30f, 0.24f, 0.0f);
    set_status(ctx, "First to 11 (Win by 2) - Player 1 Serves", 2.0f);
    stage_serve(ctx);
    spdlog::info("game_reset_match: mode={}", vs_ai ? "VS AI" : "2P Local");
}

void game_handle_mouse(GameContext* ctx, int mouse_x, int mouse_y, int rel_x, int rel_y, bool left_down, bool right_down, float delta_time) {
    if (!ctx || delta_time <= 0.0f || ctx->rally_phase == RALLY_MATCH_OVER || ctx->demo_ai_vs_ai) return;
    float dt = std::min(delta_time, 0.05f);

    float pos1[3];
    bullet_get_position(ctx->racket_r1, &pos1[0], &pos1[1], &pos1[2]);

    float norm_x = std::clamp((float)mouse_x / 800.0f, 0.0f, 1.0f);
    float norm_y = std::clamp((float)(600 - mouse_y) / 600.0f, 0.0f, 1.0f);

    float target_z = (norm_x * 2.0f - 1.0f) * 0.88f;
    float target_y = 0.14f + norm_y * 0.40f;

    bool swinging = (left_down || right_down);
    ctx->is_dragging = swinging;

    if (ctx->swing_hold_timer > 0.0f) {
        ctx->swing_hold_timer = std::max(0.0f, ctx->swing_hold_timer - dt);
    }

    if (swinging) {
        // Left Mouse Button = Left Swing (-1), Right Mouse Button = Right Swing (+1)
        ctx->swing_side = right_down ? 1 : -1;

        float drag_speed = sqrtf((float)(rel_x * rel_x + rel_y * rel_y)) / dt;
        float instant_power = std::clamp(drag_speed / 1200.0f, 0.20f, 1.0f);
        if (instant_power > ctx->swing_power) {
            ctx->swing_power = instant_power;
            ctx->swing_hold_timer = 0.14f;
        } else if (ctx->swing_hold_timer <= 0.0f) {
            ctx->swing_power = std::max(0.20f, ctx->swing_power - dt * 2.5f);
        }

        // Subtle, controlled swing lunge and directional blade angle
        float lunge_x = -1.35f + ctx->swing_power * 0.45f;
        float snap = std::min(1.0f, 24.0f * dt);
        pos1[0] += (lunge_x - pos1[0]) * snap;
        pos1[1] += (target_y - pos1[1]) * snap;
        pos1[2] += (target_z - pos1[2]) * snap;

        float target_yaw = (ctx->swing_side == -1) ? 0.36f : -0.36f;
        float target_pitch = -0.22f;
        ctx->paddle1_yaw += (target_yaw - ctx->paddle1_yaw) * std::min(1.0f, 18.0f * dt);
        ctx->paddle1_pitch += (target_pitch - ctx->paddle1_pitch) * std::min(1.0f, 18.0f * dt);
    } else {
        // Calm hover tracking (no wild swinging)
        if (ctx->swing_hold_timer <= 0.0f) {
            ctx->swing_side = 0;
            ctx->swing_power = std::max(0.0f, ctx->swing_power - dt * 6.0f);
        }

        float hover_lerp = std::min(1.0f, 15.0f * dt);
        pos1[0] += (-1.30f - pos1[0]) * std::min(1.0f, 10.0f * dt);
        pos1[1] += (target_y - pos1[1]) * hover_lerp;
        pos1[2] += (target_z - pos1[2]) * hover_lerp;

        ctx->paddle1_yaw += (0.0f - ctx->paddle1_yaw) * std::min(1.0f, 14.0f * dt);
        ctx->paddle1_pitch += (0.0f - ctx->paddle1_pitch) * std::min(1.0f, 14.0f * dt);
    }

    pos1[0] = std::clamp(pos1[0], -1.55f, -0.45f);
    pos1[1] = std::clamp(pos1[1], 0.14f, 0.56f);
    pos1[2] = std::clamp(pos1[2], -0.88f, 0.88f);
    bullet_set_position(ctx->racket_r1, pos1[0], pos1[1], pos1[2]);
}

void game_handle_input(GameContext* ctx, const uint8_t* keyboard_state, float delta_time) {
    if (!ctx || !keyboard_state || delta_time <= 0.0f || ctx->rally_phase == RALLY_MATCH_OVER) return;
    float pos1[3], pos2[3], ball_pos[3];
    bullet_get_position(ctx->racket_r1, &pos1[0], &pos1[1], &pos1[2]);
    bullet_get_position(ctx->racket_r2, &pos2[0], &pos2[1], &pos2[2]);
    bullet_get_position(ctx->ball_body, &ball_pos[0], &ball_pos[1], &ball_pos[2]);

    float speed = 2.6f;
    float dt = std::min(delta_time, 0.05f);

    bool p1_moved = false;
    if (keyboard_state[SDL_SCANCODE_A]) { pos1[2] -= speed * dt; p1_moved = true; }
    if (keyboard_state[SDL_SCANCODE_D]) { pos1[2] += speed * dt; p1_moved = true; }
    if (keyboard_state[SDL_SCANCODE_W]) { pos1[0] += speed * dt; p1_moved = true; }
    if (keyboard_state[SDL_SCANCODE_S]) { pos1[0] -= speed * dt; p1_moved = true; }
    if (p1_moved) {
        pos1[0] = std::clamp(pos1[0], -1.55f, -0.45f);
        pos1[2] = std::clamp(pos1[2], -0.88f, 0.88f);
        bullet_set_position(ctx->racket_r1, pos1[0], pos1[1], pos1[2]);
    }

    if (!ctx->vs_ai) {
        float vx2 = 0.0f, vz2 = 0.0f;
        if (keyboard_state[SDL_SCANCODE_LEFT])  { pos2[2] -= speed * dt; vz2 -= speed; }
        if (keyboard_state[SDL_SCANCODE_RIGHT]) { pos2[2] += speed * dt; vz2 += speed; }
        if (keyboard_state[SDL_SCANCODE_UP])    { pos2[0] -= speed * dt; vx2 -= speed; }
        if (keyboard_state[SDL_SCANCODE_DOWN])  { pos2[0] += speed * dt; vx2 += speed; }
        ctx->p2_vx = ctx->p2_vx * 0.7f + vx2 * 0.3f;
        ctx->p2_vz = ctx->p2_vz * 0.7f + vz2 * 0.3f;
        ctx->paddle2_yaw += (std::clamp(ctx->p2_vz * 0.14f, -0.45f, 0.45f) - ctx->paddle2_yaw) * std::min(1.0f, 14.0f * dt);
        ctx->paddle2_pitch += (std::clamp(ctx->p2_vx * 0.08f, -0.35f, 0.35f) - ctx->paddle2_pitch) * std::min(1.0f, 14.0f * dt);

        pos2[0] = std::clamp(pos2[0], 0.35f, 1.55f);
        pos2[2] = std::clamp(pos2[2], -0.85f, 0.85f);
        float target_y2 = (ball_pos[0] > -0.1f) ? std::clamp(ball_pos[1], 0.16f, 0.48f) : 0.24f;
        pos2[1] += (target_y2 - pos2[1]) * std::min(1.0f, dt * 10.0f);
        bullet_set_position(ctx->racket_r2, pos2[0], pos2[1], pos2[2]);
    }
}

static bool check_paddle_overlap(BulletBody racket, float bx, float by, float bz, float tol_x, float tol_yz, float* out_rz) {
    float rp[3];
    bullet_get_position(racket, &rp[0], &rp[1], &rp[2]);
    if (out_rz) *out_rz = rp[2];
    return fabsf(bx - rp[0]) < tol_x && fabsf(by - rp[1]) < tol_yz && fabsf(bz - rp[2]) < tol_yz;
}

void game_update(GameContext* ctx, float delta_time) {
    if (!ctx || delta_time <= 0.0f) return;
    float dt = std::min(delta_time, 0.05f);

    b2World_Step(ctx->world_id, dt, 4);

    if (ctx->shake_intensity > 0.0f) ctx->shake_intensity = std::max(0.0f, ctx->shake_intensity - dt * 4.0f);
    if (ctx->hit_cooldown > 0.0f) ctx->hit_cooldown = std::max(0.0f, ctx->hit_cooldown - dt);
    if (ctx->bounce_cooldown > 0.0f) ctx->bounce_cooldown = std::max(0.0f, ctx->bounce_cooldown - dt);
    if (ctx->net_cooldown > 0.0f) ctx->net_cooldown = std::max(0.0f, ctx->net_cooldown - dt);
    if (ctx->status_timer > 0.0f) ctx->status_timer = std::max(0.0f, ctx->status_timer - dt);

    ((ParticleSystem*)ctx->particle_system)->update(dt);

    if (ctx->rally_phase == RALLY_MATCH_OVER) {
        ecs_progress(ctx->ecs, dt);
        return;
    }

    // Serve wait phase
    if (ctx->rally_phase == RALLY_SERVE_WAIT) {
        ctx->serve_timer -= dt;
        float serve_x = (ctx->current_server == 1) ? -1.10f : 1.10f;
        bullet_reset_ball(ctx->ball_body, serve_x, 0.36f, 0.0f);
        if (ctx->serve_timer <= 0.0f) {
            ctx->serve_timer = 0.0f;
            float dir = (ctx->current_server == 1) ? 1.0f : -1.0f;
            float vx = dir * 3.10f;
            float vz = ((rand() % 100) / 100.0f - 0.5f) * 1.90f;
            bullet_set_velocity(ctx->ball_body, vx, -1.10f, vz);
            ctx->prev_ball_vx = vx;
            ctx->prev_ball_vy = -1.10f;
            ctx->spin_y = 0.0f;
            ctx->spin_z = 0.0f;
            ctx->rally_phase = RALLY_SERVE_IN_PLAY;
            ctx->last_hitter = ctx->current_server;
            ctx->serve_own_bounce = false;
            ctx->bounces_on_target = 0;
            if (ctx->audio_ctx) audio_play_hit(ctx->audio_ctx, 0.35f);
            spdlog::debug("Serve launched from side {} (vx={:.2f}, vz={:.2f})", ctx->current_server, vx, vz);
        }
        ecs_progress(ctx->ecs, dt);
        return;
    }

    // Apply Magnus spin curve to ball in flight before stepping physics
    {
        float bvel_pre[3];
        bullet_get_velocity(ctx->ball_body, &bvel_pre[0], &bvel_pre[1], &bvel_pre[2]);
        if (fabsf(ctx->spin_y) > 0.01f || fabsf(ctx->spin_z) > 0.01f) {
            bvel_pre[1] -= ctx->spin_z * 2.4f * dt;
            bvel_pre[2] += ctx->spin_y * 1.8f * dt;
            bullet_set_velocity(ctx->ball_body, bvel_pre[0], bvel_pre[1], bvel_pre[2]);
            float spin_decay = std::max(0.0f, 1.0f - 0.8f * dt);
            ctx->spin_y *= spin_decay;
            ctx->spin_z *= spin_decay;
        }
    }

    bullet_step(ctx->bullet_world, dt);

    // Update AI paddles
    if (ctx->demo_ai_vs_ai) {
        float bpos[3], bvel[3], p1[3];
        bullet_get_position(ctx->ball_body, &bpos[0], &bpos[1], &bpos[2]);
        bullet_get_velocity(ctx->ball_body, &bvel[0], &bvel[1], &bvel[2]);
        bullet_get_position(ctx->racket_r1, &p1[0], &p1[1], &p1[2]);

        bool coming_p1 = (bvel[0] < 0.0f);
        float tz1 = coming_p1 ? std::clamp(bpos[2], -0.82f, 0.82f) : 0.0f;
        float step1 = (coming_p1 ? 3.5f : 1.8f) * dt;
        float dz1 = tz1 - p1[2];
        if (fabsf(dz1) > step1) dz1 = (dz1 > 0.0f ? step1 : -step1);
        p1[2] += dz1;
        p1[0] = -1.32f;
        float ty1 = coming_p1 ? std::clamp(bpos[1], 0.16f, 0.50f) : 0.24f;
        p1[1] += (ty1 - p1[1]) * std::min(1.0f, dt * 10.0f);
        bullet_set_position(ctx->racket_r1, p1[0], p1[1], p1[2]);

        ctx->paddle1_yaw += (0.0f - ctx->paddle1_yaw) * std::min(1.0f, 8.0f * dt);
        ctx->paddle1_pitch += (0.0f - ctx->paddle1_pitch) * std::min(1.0f, 8.0f * dt);
    }

    if (ctx->vs_ai || ctx->demo_ai_vs_ai) {
        float bpos[3], bvel[3], p2[3];
        bullet_get_position(ctx->ball_body, &bpos[0], &bpos[1], &bpos[2]);
        bullet_get_velocity(ctx->ball_body, &bvel[0], &bvel[1], &bvel[2]);
        bullet_get_position(ctx->racket_r2, &p2[0], &p2[1], &p2[2]);

        bool ball_coming = (bvel[0] > 0.0f);
        float target_z = ball_coming ? std::clamp(bpos[2], -0.82f, 0.82f) : 0.0f;
        float max_step = (ball_coming ? 3.4f : 1.6f) * dt;
        float dz = target_z - p2[2];
        if (fabsf(dz) > max_step) dz = (dz > 0.0f ? max_step : -max_step);
        p2[2] += dz;
        p2[0] = 1.32f;
        float target_y = ball_coming ? std::clamp(bpos[1], 0.16f, 0.50f) : 0.24f;
        p2[1] += (target_y - p2[1]) * std::min(1.0f, dt * 10.0f);
        bullet_set_position(ctx->racket_r2, p2[0], p2[1], p2[2]);

        ctx->paddle2_yaw += (0.0f - ctx->paddle2_yaw) * std::min(1.0f, 8.0f * dt);
        ctx->paddle2_pitch += (0.0f - ctx->paddle2_pitch) * std::min(1.0f, 8.0f * dt);
    }

    ecs_progress(ctx->ecs, dt);

    float bpos[3], bvel[3];
    bullet_get_position(ctx->ball_body, &bpos[0], &bpos[1], &bpos[2]);
    bullet_get_velocity(ctx->ball_body, &bvel[0], &bvel[1], &bvel[2]);
    float bx = bpos[0], by = bpos[1], bz = bpos[2];
    float bvx = bvel[0], bvy = bvel[1], bvz = bvel[2];

    // 1. Detect table bounce & enforce table tennis bounce rules
    if (ctx->bounce_cooldown <= 0.0f && ctx->prev_ball_vy < -0.25f && bvy > 0.15f &&
        by < 0.11f && fabsf(bx) <= 1.38f && fabsf(bz) <= 0.77f) {
        ctx->bounce_cooldown = 0.08f;
        if (ctx->audio_ctx) {
            audio_play_bounce(ctx->audio_ctx, fabsf(ctx->prev_ball_vy));
        }
        // Sidespin kicks lateral velocity slightly on table bounce
        if (fabsf(ctx->spin_y) > 0.05f) {
            bvz += ctx->spin_y * 0.35f;
            bullet_set_velocity(ctx->ball_body, bvx, bvy, bvz);
            ctx->spin_y *= 0.65f;
            ctx->spin_z *= 0.65f;
        }

        int side = (bx < 0.0f) ? 1 : 2;
        if (ctx->rally_phase == RALLY_SERVE_IN_PLAY) {
            if (side == ctx->current_server) {
                if (!ctx->serve_own_bounce) {
                    ctx->serve_own_bounce = true;
                } else {
                    award_point(ctx, 3 - ctx->current_server, "Serve Fault (Double Own Bounce)");
                    return;
                }
            } else {
                if (!ctx->serve_own_bounce) {
                    award_point(ctx, 3 - ctx->current_server, "Serve Fault (Missed Own Half)");
                    return;
                } else {
                    ctx->bounces_on_target = 1;
                    ctx->rally_phase = RALLY_ACTIVE;
                }
            }
        } else if (ctx->rally_phase == RALLY_ACTIVE) {
            int target_side = (ctx->last_hitter == 1) ? 2 : 1;
            if (side != target_side) {
                award_point(ctx, target_side, "Own-Side Bounce Fault");
                return;
            } else {
                ctx->bounces_on_target++;
                if (ctx->bounces_on_target >= 2) {
                    award_point(ctx, ctx->last_hitter, "Double Bounce");
                    return;
                }
            }
        }
    }

    // 2. Detect net contact sound
    if (ctx->net_cooldown <= 0.0f && fabsf(bx) < 0.07f && by < 0.18f && fabsf(bz) <= 0.78f) {
        if ((ctx->prev_ball_vx * bvx <= 0.0f && fabsf(ctx->prev_ball_vx) > 0.3f) ||
            (fabsf(bvx) < fabsf(ctx->prev_ball_vx) * 0.55f && fabsf(ctx->prev_ball_vx) > 0.5f)) {
            ctx->net_cooldown = 0.15f;
            if (ctx->audio_ctx) audio_play_net(ctx->audio_ctx);
        }
    }

    // 3. Paddle hit detection + volley rules
    float r1z = 0.0f, r2z = 0.0f;
    float p1_tol_x = ctx->is_dragging ? 0.28f : 0.20f;
    bool hit1 = (bvx <= 0.0f && ctx->last_hitter != 1 &&
                 check_paddle_overlap(ctx->racket_r1, bx, by, bz, p1_tol_x, 0.24f, &r1z));
    bool hit2 = (bvx >= 0.0f && ctx->last_hitter != 2 &&
                 check_paddle_overlap(ctx->racket_r2, bx, by, bz, 0.22f, 0.24f, &r2z));

    // In AI / demo mode, paddles respect table tennis rules and wait for legal bounce
    if (ctx->demo_ai_vs_ai && hit1 && ctx->bounces_on_target == 0) {
        hit1 = false;
    }
    if ((ctx->vs_ai || ctx->demo_ai_vs_ai) && hit2 && ctx->bounces_on_target == 0) {
        hit2 = false;
    }

    if (hit1 && ctx->hit_cooldown <= 0.0f) {
        if (ctx->bounces_on_target == 0) {
            if (fabsf(bx) <= 1.38f) {
                award_point(ctx, 2, "Volley Fault");
            } else {
                award_point(ctx, 1, "Opponent Ball Out");
            }
            return;
        }
        float power = ctx->swing_power;
        float out_vx = 3.60f;
        float out_vy = 1.65f;
        float out_vz = 0.0f;

        if (ctx->demo_ai_vs_ai) {
            int demo_side = ((rand() % 2) == 0) ? -1 : 1;
            float demo_pow = 0.40f + ((rand() % 100) / 100.0f) * 0.45f;
            float target_x = 0.72f + ((rand() % 100) / 100.0f) * 0.42f;
            float target_z = demo_side * (0.25f + ((rand() % 100) / 100.0f) * 0.40f);
            float speed_x = 3.80f + demo_pow * 1.40f;
            float t_air = std::max(0.35f, (target_x - bx) / speed_x);
            float topspin = 0.35f + demo_pow * 0.8f;
            float g_eff = 7.2f + topspin * 2.4f;
            out_vx = speed_x;
            out_vy = std::clamp((0.035f - by + 0.5f * g_eff * t_air * t_air) / t_air, 1.15f, 2.30f);
            float side_spin = demo_side * (0.35f + demo_pow * 0.7f);
            out_vz = std::clamp((target_z - bz) / t_air - 0.5f * side_spin * 1.8f * t_air, -3.0f, 3.0f);
            ctx->spin_y = side_spin;
            ctx->spin_z = topspin;
            ctx->paddle1_yaw = -demo_side * 0.38f;
            ctx->paddle1_pitch = -0.25f;
            power = demo_pow;
        } else if (ctx->swing_side == -1) {
            // Left Mouse Button -> Left Swing
            out_vx = 3.55f + power * 2.25f;
            out_vy = std::clamp(1.60f - power * 0.42f, 1.05f, 1.75f);
            out_vz = std::clamp(-(0.75f + power * 2.15f) + (bz - r1z) * 1.4f, -3.2f, -0.35f);
            ctx->spin_y = -(0.35f + power * 0.90f);
            ctx->spin_z = 0.35f + power * 1.15f;
        } else if (ctx->swing_side == 1) {
            // Right Mouse Button -> Right Swing
            out_vx = 3.55f + power * 2.25f;
            out_vy = std::clamp(1.60f - power * 0.42f, 1.05f, 1.75f);
            out_vz = std::clamp((0.75f + power * 2.15f) + (bz - r1z) * 1.4f, 0.35f, 3.2f);
            ctx->spin_y = (0.35f + power * 0.90f);
            ctx->spin_z = 0.35f + power * 1.15f;
        } else {
            // Neutral hover block
            out_vx = 3.60f;
            out_vy = 1.65f;
            out_vz = std::clamp((bz - r1z) * 1.6f, -1.6f, 1.6f);
            ctx->spin_y = 0.0f;
            ctx->spin_z = 0.25f;
        }

        bullet_set_velocity(ctx->ball_body, out_vx, out_vy, out_vz);
        bvx = out_vx;
        bvy = out_vy;
        bvz = out_vz;
        ctx->last_hitter = 1;
        ctx->bounces_on_target = 0;
        ctx->rally_phase = RALLY_ACTIVE;
        ctx->hit_cooldown = 0.14f;
        ctx->shake_intensity = 0.15f + power * 0.30f;
        ((ParticleSystem*)ctx->particle_system)->emit(bx, by, bz, 1.0f, 0.55f, 0.2f);
        if (power > 0.45f) {
            ((ParticleSystem*)ctx->particle_system)->emit(bx, by, bz, 1.0f, 0.85f, 0.3f);
        }
        if (ctx->audio_ctx) audio_play_hit(ctx->audio_ctx, power);
        spdlog::debug("Ball hit by Racket1 (side={}, power={:.2f}, vel=({:.2f}, {:.2f}, {:.2f}))",
                      ctx->swing_side, power, out_vx, out_vy, out_vz);
    } else if (hit2 && ctx->hit_cooldown <= 0.0f) {
        if (ctx->bounces_on_target == 0) {
            if (fabsf(bx) <= 1.38f) {
                award_point(ctx, 1, "Volley Fault");
            } else {
                award_point(ctx, 2, "Opponent Ball Out");
            }
            return;
        }
        float out_vx = -3.70f;
        float out_vy = 1.60f;
        float out_vz = 0.0f;

        if (ctx->vs_ai || ctx->demo_ai_vs_ai) {
            // Smart multi-directional AI shot targeting Player 1's open space
            float p1_pos[3];
            bullet_get_position(ctx->racket_r1, &p1_pos[0], &p1_pos[1], &p1_pos[2]);

            int shot_roll = rand() % 100;
            bool drop_shot = (shot_roll < 20);
            float target_x = drop_shot
                ? (-0.42f - ((rand() % 100) / 100.0f) * 0.22f)
                : (-0.75f - ((rand() % 100) / 100.0f) * 0.40f);

            float open_sign = (p1_pos[2] >= 0.0f) ? -1.0f : 1.0f;
            float target_z = 0.0f;
            if (shot_roll < 72) {
                // Aim toward open corner away from P1
                target_z = open_sign * (0.35f + ((rand() % 100) / 100.0f) * 0.33f);
            } else {
                // Occasional down-the-line / body surprise
                target_z = -open_sign * (0.15f + ((rand() % 100) / 100.0f) * 0.40f);
            }

            float speed_x = drop_shot ? 3.00f : (3.85f + ((rand() % 100) / 100.0f) * 0.90f);
            float ai_topspin = drop_shot ? -0.30f : (0.25f + ((rand() % 100) / 100.0f) * 0.65f);
            float dist_x = std::max(0.5f, bx - target_x);
            float t_air = dist_x / speed_x;
            float g_eff = 7.2f + ai_topspin * 2.4f;

            out_vx = -speed_x;
            out_vy = std::clamp((0.035f - by + 0.5f * g_eff * t_air * t_air) / t_air, 1.10f, 2.50f);
            float ai_sidespin = std::clamp((target_z - bz) * 0.65f, -1.2f, 1.2f);
            out_vz = std::clamp((target_z - bz) / t_air - 0.5f * ai_sidespin * 1.8f * t_air, -3.2f, 3.2f);

            ctx->spin_y = ai_sidespin;
            ctx->spin_z = ai_topspin;
            ctx->paddle2_yaw = std::clamp(out_vz * 0.18f, -0.55f, 0.55f);
            ctx->paddle2_pitch = drop_shot ? -0.25f : 0.35f;
        } else {
            out_vx = std::clamp(-3.70f + ctx->p2_vx * 0.45f, -5.2f, -2.8f);
            out_vz = std::clamp((bz - r2z) * 2.4f + ctx->p2_vz * 0.85f, -3.2f, 3.2f);
            ctx->spin_y = std::clamp(ctx->p2_vz * 0.30f, -1.2f, 1.2f);
            ctx->spin_z = 0.35f;
        }

        bullet_set_velocity(ctx->ball_body, out_vx, out_vy, out_vz);
        bvx = out_vx;
        bvy = out_vy;
        bvz = out_vz;
        ctx->last_hitter = 2;
        ctx->bounces_on_target = 0;
        ctx->rally_phase = RALLY_ACTIVE;
        ctx->hit_cooldown = 0.14f;
        ctx->shake_intensity = 0.15f;
        ((ParticleSystem*)ctx->particle_system)->emit(bx, by, bz, 0.3f, 0.55f, 1.0f);
        if (ctx->audio_ctx) audio_play_hit(ctx->audio_ctx, 0.45f);
        spdlog::debug("Ball hit by Racket2 (vel=({:.2f}, {:.2f}, {:.2f}))", out_vx, out_vy, out_vz);
    }

    // 4. Stall & Out-of-Bounds Resolution (Official Rules)
    float speed_sq = bvx * bvx + bvy * bvy + bvz * bvz;
    if (speed_sq < 0.08f) {
        ctx->stall_timer += dt;
    } else {
        ctx->stall_timer = 0.0f;
    }

    if (fabsf(bx) > 1.95f || fabsf(bz) > 1.35f || by < -0.35f || ctx->stall_timer > 1.0f) {
        if (ctx->rally_phase == RALLY_SERVE_IN_PLAY) {
            award_point(ctx, 3 - ctx->current_server, "Serve Fault");
        } else if (ctx->bounces_on_target >= 1) {
            award_point(ctx, ctx->last_hitter, "Winner (No Return)");
        } else {
            award_point(ctx, 3 - ctx->last_hitter, "Ball Out / Net");
        }
        return;
    }

    ctx->prev_ball_vx = bvx;
    ctx->prev_ball_vy = bvy;
}

void game_render(GameContext* ctx) {
    if (!ctx) return;
    static bool first_render = true;

    Shader* shader = (Shader*)ctx->basic_shader;
    shader->use();
    shader->setVec3("uLightDir", 0.35f, 0.85f, 0.50f);

    // Player 1 POV camera behind -X end of table looking toward opponent (+X)
    glm::mat4 projection = glm::perspective(glm::radians(50.0f), 800.0f / 600.0f, 0.1f, 100.0f);
    glm::vec3 cam_pos(-2.55f, 1.15f, 0.0f);
    if (ctx->shake_intensity > 0.0f) {
        cam_pos.z += ((rand() % 100) / 100.0f - 0.5f) * ctx->shake_intensity * 0.08f;
        cam_pos.y += ((rand() % 100) / 100.0f - 0.5f) * ctx->shake_intensity * 0.08f;
    }
    shader->setVec3("uViewPos", cam_pos.x, cam_pos.y, cam_pos.z);
    glm::mat4 view = glm::lookAt(cam_pos, glm::vec3(0.45f, 0.10f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    glm::mat4 vp = projection * view;

    // 1. Tournament-Blue Tabletop (top surface at y = +0.01) & Frame/Legs
    draw_box(shader, vp, glm::vec3(0.0f, -0.02f, 0.0f), glm::vec3(2.74f, 0.06f, 1.52f), glm::vec3(0.09f, 0.28f, 0.56f));
    draw_box(shader, vp, glm::vec3(0.0f, -0.08f, 0.0f), glm::vec3(2.54f, 0.06f, 1.34f), glm::vec3(0.12f, 0.14f, 0.18f));
    draw_box(shader, vp, glm::vec3(-1.18f, -0.45f, -0.60f), glm::vec3(0.07f, 0.72f, 0.07f), glm::vec3(0.10f, 0.12f, 0.15f));
    draw_box(shader, vp, glm::vec3( 1.18f, -0.45f, -0.60f), glm::vec3(0.07f, 0.72f, 0.07f), glm::vec3(0.10f, 0.12f, 0.15f));
    draw_box(shader, vp, glm::vec3(-1.18f, -0.45f,  0.60f), glm::vec3(0.07f, 0.72f, 0.07f), glm::vec3(0.10f, 0.12f, 0.15f));
    draw_box(shader, vp, glm::vec3( 1.18f, -0.45f,  0.60f), glm::vec3(0.07f, 0.72f, 0.07f), glm::vec3(0.10f, 0.12f, 0.15f));

    // 2. White Table Markings
    glm::vec3 lineCol(0.92f, 0.94f, 0.96f);
    draw_box(shader, vp, glm::vec3(0.0f, 0.012f, -0.745f), glm::vec3(2.74f, 0.004f, 0.03f), lineCol);
    draw_box(shader, vp, glm::vec3(0.0f, 0.012f,  0.745f), glm::vec3(2.74f, 0.004f, 0.03f), lineCol);
    draw_box(shader, vp, glm::vec3(-1.355f, 0.012f, 0.0f), glm::vec3(0.03f, 0.004f, 1.52f), lineCol);
    draw_box(shader, vp, glm::vec3( 1.355f, 0.012f, 0.0f), glm::vec3(0.03f, 0.004f, 1.52f), lineCol);
    draw_box(shader, vp, glm::vec3(0.0f, 0.012f, 0.0f), glm::vec3(2.72f, 0.004f, 0.018f), lineCol);

    // 3. Center Net & Posts
    draw_box(shader, vp, glm::vec3(0.0f, 0.085f, 0.0f), glm::vec3(0.015f, 0.14f, 1.54f), glm::vec3(0.84f, 0.87f, 0.90f));
    draw_box(shader, vp, glm::vec3(0.0f, 0.155f, 0.0f), glm::vec3(0.020f, 0.015f, 1.55f), lineCol);
    draw_box(shader, vp, glm::vec3(0.0f, 0.09f, -0.79f), glm::vec3(0.035f, 0.16f, 0.035f), glm::vec3(0.18f, 0.20f, 0.24f));
    draw_box(shader, vp, glm::vec3(0.0f, 0.09f,  0.79f), glm::vec3(0.035f, 0.16f, 0.035f), glm::vec3(0.18f, 0.20f, 0.24f));

    // 4. Entities (Ball + shadow, and 3D Rackets with handles)
    if (ctx->render_query) {
        ecs_iter_t it = ecs_query_iter(ctx->ecs, ctx->render_query);
        while (ecs_query_next(&it)) {
            Position *p = (Position*)ecs_field(&it, Position, 0);
            Renderable *r = (Renderable*)ecs_field(&it, Renderable, 1);
            if (!p || !r) continue;

            for (int i = 0; i < it.count; i++) {
                glm::vec3 col(r[i].r / 255.0f, r[i].g / 255.0f, r[i].b / 255.0f);
                if (r[i].width < 0.08f) {
                    draw_sphere(shader, vp, glm::vec3(p[i].x, p[i].y, p[i].z), glm::vec3(0.035f), col);
                    if (fabsf(p[i].x) <= 1.37f && fabsf(p[i].z) <= 0.76f) {
                        draw_sphere(shader, vp, glm::vec3(p[i].x, 0.015f, p[i].z), glm::vec3(0.045f, 0.002f, 0.045f), glm::vec3(0.03f, 0.07f, 0.15f));
                    }
                } else {
                    bool is_p1 = (r[i].r > r[i].b);
                    float yaw = is_p1 ? ctx->paddle1_yaw : ctx->paddle2_yaw;
                    float pitch = is_p1 ? ctx->paddle1_pitch : ctx->paddle2_pitch;
                    glm::vec3 rp(p[i].x, p[i].y, p[i].z);
                    draw_box_rot(shader, vp, rp, glm::vec3(0.0f), glm::vec3(0.025f, 0.18f, 0.18f), yaw, pitch, col);
                    draw_box_rot(shader, vp, rp, glm::vec3(0.0f, -0.14f, 0.0f), glm::vec3(0.025f, 0.11f, 0.035f), yaw, pitch, glm::vec3(0.65f, 0.45f, 0.25f));
                }
            }
        }
    }

    // 5. Particles
    ((ParticleSystem*)ctx->particle_system)->render(glm::value_ptr(vp));

    if (first_render) {
        GLenum gl_err = glGetError();
        if (gl_err != GL_NO_ERROR) {
            spdlog::error("game_render: OpenGL error on first frame: 0x{:X}", gl_err);
        } else {
            spdlog::debug("game_render: first frame rendered cleanly (GL_NO_ERROR)");
        }
        first_render = false;
    }
}

void game_set_remote_paddle(GameContext* ctx, int id, float x, float y, float z) {
    if (!ctx) return;
    if (id == 1) bullet_set_position(ctx->racket_r1, x, y, z);
    else if (id == 2) bullet_set_position(ctx->racket_r2, x, y, z);
}

void game_get_paddle_position(GameContext* ctx, int id, float* x, float* y, float* z) {
    if (!ctx) return;
    if (id == 1) bullet_get_position(ctx->racket_r1, x, y, z);
    else if (id == 2) bullet_get_position(ctx->racket_r2, x, y, z);
}

void game_cleanup(GameContext* ctx) {
    if (!ctx) return;
    spdlog::info("game_cleanup: tearing down game resources");
    if (ctx->ball_query) ecs_query_fini(ctx->ball_query);
    if (ctx->render_query) ecs_query_fini(ctx->render_query);
    bullet_cleanup(ctx->bullet_world);
    b2DestroyWorld(ctx->world_id);
    ecs_fini(ctx->ecs);
    delete (Shader*)ctx->basic_shader;
    delete (ParticleSystem*)ctx->particle_system;
    free(ctx);
}
