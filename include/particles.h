#ifndef PARTICLES_H
#define PARTICLES_H

#include "gl_compat.h"
#include <vector>

struct Particle {
    float x, y, z;
    float vx, vy, vz;
    float life;
    float r, g, b;
};

class ParticleSystem {
public:
    ParticleSystem(int maxParticles);
    ~ParticleSystem();
    void emit(float x, float y, float z, float r, float g, float b);
    void update(float dt);
    void render(const float* viewProj);

private:
    std::vector<Particle> particles;
    unsigned int VAO, VBO;
    unsigned int shaderProgram;
    int maxParticles;
};

#endif
