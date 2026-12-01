#include "particles.h"
#include "gl_compat.h"
#include <stdlib.h>
#include <math.h>

#ifdef __EMSCRIPTEN__
static const char* vShader = R"(
#version 300 es
precision mediump float;
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aColor;
layout (location = 2) in float aAlpha;
out vec4 Color;
uniform mat4 uProjection;
void main() {
    gl_Position = uProjection * vec4(aPos, 1.0);
    gl_PointSize = 5.0 * aAlpha;
    Color = vec4(aColor, aAlpha);
}
)";

static const char* fShader = R"(
#version 300 es
precision mediump float;
in vec4 Color;
out vec4 FragColor;
void main() {
    FragColor = Color;
}
)";
#else
static const char* vShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aColor;
layout (location = 2) in float aAlpha;
out vec4 Color;
uniform mat4 uProjection;
void main() {
    gl_Position = uProjection * vec4(aPos, 1.0);
    gl_PointSize = 5.0 * aAlpha;
    Color = vec4(aColor, aAlpha);
}
)";

static const char* fShader = R"(
#version 330 core
in vec4 Color;
out vec4 FragColor;
void main() {
    FragColor = Color;
}
)";
#endif

ParticleSystem::ParticleSystem(int max) : maxParticles(max) {
    // Shader setup (simplified, should use Shader class)
    unsigned int v, f;
    v = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(v, 1, &vShader, NULL);
    glCompileShader(v);
    f = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(f, 1, &fShader, NULL);
    glCompileShader(f);
    shaderProgram = glCreateProgram();
    glAttachShader(shaderProgram, v);
    glAttachShader(shaderProgram, f);
    glLinkProgram(shaderProgram);
    glDeleteShader(v);
    glDeleteShader(f);

    glGenVertexArrays(1, &VAO);
    glGenBuffers(1, &VBO);
}

ParticleSystem::~ParticleSystem() {
    glDeleteVertexArrays(1, &VAO);
    glDeleteBuffers(1, &VBO);
    glDeleteProgram(shaderProgram);
}

void ParticleSystem::emit(float x, float y, float z, float r, float g, float b) {
    for (int i = 0; i < 10; i++) {
        Particle p;
        p.x = x; p.y = y; p.z = z;
        p.vx = (rand() % 100 - 50) / 100.0f;
        p.vy = (rand() % 100 - 50) / 100.0f;
        p.vz = (rand() % 100 - 50) / 100.0f;
        p.life = 1.0f;
        p.r = r; p.g = g; p.b = b;
        if (particles.size() < maxParticles)
            particles.push_back(p);
    }
}

void ParticleSystem::update(float dt) {
    for (int i = 0; i < particles.size(); i++) {
        particles[i].x += particles[i].vx * dt;
        particles[i].y += particles[i].vy * dt;
        particles[i].z += particles[i].vz * dt;
        particles[i].life -= dt;
        if (particles[i].life <= 0) {
            particles.erase(particles.begin() + i);
            i--;
        }
    }
}

void ParticleSystem::render(const float* viewProj) {
    if (particles.empty()) return;

    glUseProgram(shaderProgram);
    int projLoc = glGetUniformLocation(shaderProgram, "uProjection");
    glUniformMatrix4fv(projLoc, 1, GL_FALSE, viewProj);

    std::vector<float> data;
    data.reserve(particles.size() * 7);
    for (const auto& p : particles) {
        data.push_back(p.x); data.push_back(p.y); data.push_back(p.z);
        data.push_back(p.r); data.push_back(p.g); data.push_back(p.b);
        data.push_back(p.life);
    }

    glBindVertexArray(VAO);
    glBindBuffer(GL_ARRAY_BUFFER, VBO);
    glBufferData(GL_ARRAY_BUFFER, data.size() * sizeof(float), data.data(), GL_DYNAMIC_DRAW);
    
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(2);

#ifndef __EMSCRIPTEN__
    glEnable(GL_PROGRAM_POINT_SIZE);
#endif
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDrawArrays(GL_POINTS, 0, (GLsizei)particles.size());
    glDisable(GL_BLEND);
#ifndef __EMSCRIPTEN__
    glDisable(GL_PROGRAM_POINT_SIZE);
#endif
}
