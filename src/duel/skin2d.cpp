#include "skin2d.h"
#include "render/gl_compat.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace duel {

namespace {

constexpr float kViewHalfW = 10.2f;
constexpr float kViewBottomY = -1.1f;
constexpr float kViewTopY = 7.6f;
constexpr float kPi = 3.1415926535f;

#ifdef __EMSCRIPTEN__
const char* kVertSrc = R"(#version 300 es
precision mediump float;
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aCol;
uniform mat4 uProj;
out vec4 vCol;
void main() {
    vCol = aCol;
    gl_Position = uProj * vec4(aPos, 0.0, 1.0);
})";

const char* kFragSrc = R"(#version 300 es
precision mediump float;
in vec4 vCol;
out vec4 FragColor;
void main() {
    FragColor = vCol;
})";
#else
const char* kVertSrc = R"(#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aCol;
uniform mat4 uProj;
out vec4 vCol;
void main() {
    vCol = aCol;
    gl_Position = uProj * vec4(aPos, 0.0, 1.0);
})";

const char* kFragSrc = R"(#version 330 core
in vec4 vCol;
out vec4 FragColor;
void main() {
    FragColor = vCol;
})";
#endif

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char buf[512];
        glGetShaderInfoLog(s, sizeof(buf), nullptr, buf);
        std::fprintf(stderr, "[duel-gl] shader error: %s\n", buf);
    }
    return s;
}

b2Vec2 rotPoint(b2Vec2 center, float c, float s, float lx, float ly) {
    return b2Vec2{center.x + lx * c - ly * s, center.y + lx * s + ly * c};
}

}  // namespace

DuelRenderer2D::~DuelRenderer2D() { shutdown(); }

bool DuelRenderer2D::init() {
    if (mInitialized) return true;
    GLuint vs = compileShader(GL_VERTEX_SHADER, kVertSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFragSrc);
    mProgram = glCreateProgram();
    glAttachShader(mProgram, vs);
    glAttachShader(mProgram, fs);
    glLinkProgram(mProgram);
    glDeleteShader(vs);
    glDeleteShader(fs);

    mProjLoc = glGetUniformLocation(mProgram, "uProj");

    glGenVertexArrays(1, &mVao);
    glGenBuffers(1, &mVbo);
    glBindVertexArray(mVao);
    glBindBuffer(GL_ARRAY_BUFFER, mVbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);

    mInitialized = true;
    return true;
}

void DuelRenderer2D::shutdown() {
    if (!mInitialized) return;
    if (mVbo) glDeleteBuffers(1, &mVbo);
    if (mVao) glDeleteVertexArrays(1, &mVao);
    if (mProgram) glDeleteProgram(mProgram);
    mProgram = mVao = mVbo = 0;
    mInitialized = false;
}

b2Vec2 DuelRenderer2D::screenToWorld(float px, float py, int width, int height) {
    float aspect = (height > 0) ? (static_cast<float>(width) / static_cast<float>(height)) : (16.0f / 9.0f);
    float midY = 0.5f * (kViewBottomY + kViewTopY);
    float halfH = 0.5f * (kViewTopY - kViewBottomY);
    float halfW = std::max(kViewHalfW, halfH * aspect);
    float nx = (width > 0) ? (px / static_cast<float>(width)) : 0.5f;
    float ny = (height > 0) ? (py / static_cast<float>(height)) : 0.5f;
    return b2Vec2{(nx * 2.0f - 1.0f) * halfW, midY + (1.0f - ny * 2.0f) * halfH};
}

void DuelRenderer2D::addTri(b2Vec2 a, b2Vec2 b, b2Vec2 c, float r, float g, float bl, float al) {
    mVerts.push_back(Vertex{a.x, a.y, r, g, bl, al});
    mVerts.push_back(Vertex{b.x, b.y, r, g, bl, al});
    mVerts.push_back(Vertex{c.x, c.y, r, g, bl, al});
}

void DuelRenderer2D::addQuadOriented(b2Vec2 center, float angle, float hw, float hh,
                                     float r, float g, float b, float a) {
    float c = std::cos(angle);
    float s = std::sin(angle);
    b2Vec2 p0 = rotPoint(center, c, s, -hw, -hh);
    b2Vec2 p1 = rotPoint(center, c, s, +hw, -hh);
    b2Vec2 p2 = rotPoint(center, c, s, +hw, +hh);
    b2Vec2 p3 = rotPoint(center, c, s, -hw, +hh);
    addTri(p0, p1, p2, r, g, b, a);
    addTri(p0, p2, p3, r, g, b, a);
}

void DuelRenderer2D::addBoxOutline(b2Vec2 center, float angle, float hw, float hh, float t,
                                   float r, float g, float b, float a) {
    float c = std::cos(angle);
    float s = std::sin(angle);
    b2Vec2 p0 = rotPoint(center, c, s, -hw, -hh);
    b2Vec2 p1 = rotPoint(center, c, s, +hw, -hh);
    b2Vec2 p2 = rotPoint(center, c, s, +hw, +hh);
    b2Vec2 p3 = rotPoint(center, c, s, -hw, +hh);
    addLine(p0, p1, t, r, g, b, a);
    addLine(p1, p2, t, r, g, b, a);
    addLine(p2, p3, t, r, g, b, a);
    addLine(p3, p0, t, r, g, b, a);
}

void DuelRenderer2D::addCircle(b2Vec2 center, float radius, int segs,
                               float r, float g, float b, float a) {
    for (int i = 0; i < segs; ++i) {
        float a0 = (2.0f * kPi * i) / segs;
        float a1 = (2.0f * kPi * (i + 1)) / segs;
        addTri(center,
               b2Vec2{center.x + std::cos(a0) * radius, center.y + std::sin(a0) * radius},
               b2Vec2{center.x + std::cos(a1) * radius, center.y + std::sin(a1) * radius},
               r, g, b, a);
    }
}

void DuelRenderer2D::addLine(b2Vec2 a, b2Vec2 b, float halfThick,
                             float r, float g, float bl, float al) {
    float dx = b.x - a.x;
    float dy = b.y - a.y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-5f) return;
    float nx = (-dy / len) * halfThick;
    float ny = (dx / len) * halfThick;
    b2Vec2 q0{a.x + nx, a.y + ny};
    b2Vec2 q1{b.x + nx, b.y + ny};
    b2Vec2 q2{b.x - nx, b.y - ny};
    b2Vec2 q3{a.x - nx, a.y - ny};
    addTri(q0, q1, q2, r, g, bl, al);
    addTri(q0, q2, q3, r, g, bl, al);
}

void DuelRenderer2D::drawEnvironment(const DuelGame& game) {
    const bool bare = (game.skinMode() == SkinMode::NoneBareBones);
    const bool mecha = (game.skinMode() == SkinMode::MechaGunslinger);

    // Sky gradient bands
    if (bare) {
        addQuadOriented({0.0f, 3.2f}, 0.0f, 18.0f, 5.2f, 0.05f, 0.08f, 0.12f, 1.0f);
        for (float gx = -12.0f; gx <= 12.0f; gx += 1.0f) {
            addLine({gx, -1.5f}, {gx, 8.0f}, 0.012f, 0.14f, 0.24f, 0.34f, 0.45f);
        }
        for (float gy = 0.0f; gy <= 8.0f; gy += 1.0f) {
            addLine({-14.0f, gy}, {14.0f, gy}, 0.012f, 0.14f, 0.24f, 0.34f, 0.45f);
        }
    } else if (mecha) {
        addQuadOriented({0.0f, 5.4f}, 0.0f, 18.0f, 3.0f, 0.06f, 0.07f, 0.16f, 1.0f);
        addQuadOriented({0.0f, 2.0f}, 0.0f, 18.0f, 2.2f, 0.16f, 0.09f, 0.26f, 1.0f);
        addCircle({0.0f, 3.3f}, 2.1f, 32, 0.98f, 0.34f, 0.56f, 0.85f);
        // Synthwave horizon neon strips
        addQuadOriented({0.0f, 2.6f}, 0.0f, 2.3f, 0.06f, 0.16f, 0.09f, 0.26f, 1.0f);
        addQuadOriented({0.0f, 2.2f}, 0.0f, 2.3f, 0.08f, 0.16f, 0.09f, 0.26f, 1.0f);
    } else {
        // High-noon desert sunset
        addQuadOriented({0.0f, 5.6f}, 0.0f, 18.0f, 2.8f, 0.72f, 0.32f, 0.18f, 1.0f);
        addQuadOriented({0.0f, 2.4f}, 0.0f, 18.0f, 1.8f, 0.94f, 0.56f, 0.24f, 1.0f);
        addQuadOriented({0.0f, 0.8f}, 0.0f, 18.0f, 1.0f, 0.98f, 0.74f, 0.40f, 1.0f);
        // Blazing desert sun
        addCircle({0.0f, 3.65f}, 1.55f, 32, 1.0f, 0.90f, 0.52f, 0.92f);
        // Distant mesas
        addTri({-11.0f, 0.0f}, {-7.2f, 2.4f}, {-3.8f, 0.0f}, 0.45f, 0.22f, 0.16f, 1.0f);
        addTri({3.2f, 0.0f}, {7.5f, 2.7f}, {11.5f, 0.0f}, 0.45f, 0.22f, 0.16f, 1.0f);
        // Saloon & clocktower silhouettes
        addQuadOriented({-8.2f, 1.8f}, 0.0f, 1.5f, 1.8f, 0.26f, 0.13f, 0.10f, 1.0f);
        addQuadOriented({-8.2f, 3.7f}, 0.0f, 1.7f, 0.28f, 0.22f, 0.11f, 0.08f, 1.0f);
        addQuadOriented({8.2f, 1.5f}, 0.0f, 1.4f, 1.5f, 0.26f, 0.13f, 0.10f, 1.0f);
        // Cactus
        addQuadOriented({3.6f, 0.9f}, 0.0f, 0.12f, 0.9f, 0.24f, 0.34f, 0.20f, 1.0f);
        addQuadOriented({3.3f, 1.15f}, 0.0f, 0.22f, 0.08f, 0.24f, 0.34f, 0.20f, 1.0f);
        addQuadOriented({3.14f, 1.35f}, 0.0f, 0.08f, 0.26f, 0.24f, 0.34f, 0.20f, 1.0f);
    }

    // Ground slab
    if (bare) {
        addQuadOriented({0.0f, -0.6f}, 0.0f, 18.0f, 0.6f, 0.09f, 0.15f, 0.21f, 1.0f);
        addLine({-14.0f, 0.0f}, {14.0f, 0.0f}, 0.025f, 0.28f, 0.85f, 0.95f, 1.0f);
    } else if (mecha) {
        addQuadOriented({0.0f, -0.6f}, 0.0f, 18.0f, 0.6f, 0.10f, 0.09f, 0.18f, 1.0f);
        addLine({-14.0f, 0.0f}, {14.0f, 0.0f}, 0.03f, 0.2f, 0.95f, 0.92f, 1.0f);
    } else {
        addQuadOriented({0.0f, -0.6f}, 0.0f, 18.0f, 0.6f, 0.56f, 0.35f, 0.18f, 1.0f);
        addLine({-14.0f, 0.0f}, {14.0f, 0.0f}, 0.03f, 0.78f, 0.54f, 0.30f, 1.0f);
    }

    // Dynamic wooden/cyber crates
    for (const auto& crate : game.crates()) {
        if (bare) {
            addQuadOriented(crate.pos, crate.angle, crate.halfW, crate.halfH, 0.2f, 0.55f, 0.7f, 0.22f);
            addBoxOutline(crate.pos, crate.angle, crate.halfW, crate.halfH, 0.02f, 0.45f, 0.85f, 1.0f, 1.0f);
        } else if (mecha) {
            addQuadOriented(crate.pos, crate.angle, crate.halfW, crate.halfH, 0.18f, 0.22f, 0.30f, 1.0f);
            addBoxOutline(crate.pos, crate.angle, crate.halfW * 0.92f, crate.halfH * 0.92f, 0.018f, 0.2f, 0.95f, 0.95f, 0.9f);
        } else {
            addQuadOriented(crate.pos, crate.angle, crate.halfW, crate.halfH, 0.58f, 0.36f, 0.18f, 1.0f);
            addBoxOutline(crate.pos, crate.angle, crate.halfW * 0.95f, crate.halfH * 0.95f, 0.025f, 0.35f, 0.20f, 0.09f, 1.0f);
            float c = std::cos(crate.angle), s = std::sin(crate.angle);
            addLine(rotPoint(crate.pos, c, s, -crate.halfW, -crate.halfH),
                    rotPoint(crate.pos, c, s, +crate.halfW, +crate.halfH),
                    0.022f, 0.42f, 0.24f, 0.11f, 1.0f);
        }
    }

    // Tumbleweed
    const auto& tw = game.tumbleweed();
    if (bare) {
        addCircle(tw.pos, tw.radius, 16, 0.35f, 0.85f, 0.55f, 0.25f);
        addLine(tw.pos,
                b2Vec2{tw.pos.x + std::cos(tw.angle) * tw.radius, tw.pos.y + std::sin(tw.angle) * tw.radius},
                0.016f, 0.4f, 0.95f, 0.6f, 0.95f);
    } else {
        for (int spoke = 0; spoke < 5; ++spoke) {
            float a = tw.angle + spoke * (kPi / 5.0f);
            b2Vec2 d{std::cos(a) * tw.radius, std::sin(a) * tw.radius};
            addLine({tw.pos.x - d.x, tw.pos.y - d.y}, {tw.pos.x + d.x, tw.pos.y + d.y},
                    0.022f, 0.68f, 0.50f, 0.28f, 0.85f);
        }
        addCircle(tw.pos, tw.radius * 0.72f, 12, 0.62f, 0.46f, 0.26f, 0.38f);
    }
}

void DuelRenderer2D::drawFighterBareBones(const FighterState& f, int idx) {
    const float baseR = (idx == 0) ? 0.25f : 0.98f;
    const float baseG = (idx == 0) ? 0.90f : 0.42f;
    const float baseB = (idx == 0) ? 1.00f : 0.32f;

    for (size_t i = 0; i < Rig2D::kBoneCount; ++i) {
        const auto& b = f.rig.bone(static_cast<BoneId>(i));
        addQuadOriented(b.worldPos, b.worldAngle, b.halfW, b.halfH, baseR, baseG, baseB, 0.22f);
        addBoxOutline(b.worldPos, b.worldAngle, b.halfW, b.halfH, 0.014f, baseR, baseG, baseB, 0.95f);
        addCircle(b.worldPos, 0.032f, 10, 1.0f, 0.95f, 0.4f, 1.0f);
    }
    // Bone skeleton links
    auto link = [&](BoneId a, BoneId b) {
        addLine(f.rig.bone(a).worldPos, f.rig.bone(b).worldPos, 0.018f, 1.0f, 0.96f, 0.55f, 0.9f);
    };
    link(BoneId::Pelvis, BoneId::Torso);
    link(BoneId::Torso, BoneId::Head);
    link(BoneId::Torso, BoneId::UpperArmF);
    link(BoneId::UpperArmF, BoneId::ForearmF);
    link(BoneId::Pelvis, BoneId::UpperLegF);
    link(BoneId::Pelvis, BoneId::UpperLegB);
}

void DuelRenderer2D::drawFighterOutlawSheriff(const FighterState& f, int idx) {
    const bool sheriff = (idx == 0);
    const float hurt = f.hurtFlash * 2.0f;
    const float coatR = std::min(1.0f, (sheriff ? 0.22f : 0.48f) + hurt);
    const float coatG = sheriff ? 0.34f : 0.16f;
    const float coatB = sheriff ? 0.54f : 0.15f;
    const float pantsR = 0.22f, pantsG = 0.18f, pantsB = 0.16f;
    const float skinR = 0.92f, skinG = 0.72f, skinB = 0.54f;

    // Back leg + boot
    {
        const auto& lb = f.rig.bone(BoneId::UpperLegB);
        addQuadOriented(lb.worldPos, lb.worldAngle, 0.085f, 0.25f, pantsR * 0.8f, pantsG * 0.8f, pantsB * 0.8f, 1.0f);
    }
    // Front leg + boot
    {
        const auto& lf = f.rig.bone(BoneId::UpperLegF);
        addQuadOriented(lf.worldPos, lf.worldAngle, 0.09f, 0.25f, pantsR, pantsG, pantsB, 1.0f);
        float c = std::cos(lf.worldAngle), s = std::sin(lf.worldAngle);
        b2Vec2 bootPos = rotPoint(lf.worldPos, c, s, f.facing * 0.04f, -0.22f);
        addQuadOriented(bootPos, lf.worldAngle, 0.12f, 0.06f, 0.32f, 0.18f, 0.09f, 1.0f);
    }
    // Pelvis + brass belt buckle
    {
        const auto& p = f.rig.bone(BoneId::Pelvis);
        addQuadOriented(p.worldPos, p.worldAngle, 0.15f, 0.11f, coatR * 0.85f, coatG * 0.85f, coatB * 0.85f, 1.0f);
        addQuadOriented(p.worldPos, p.worldAngle, 0.05f, 0.04f, 0.96f, 0.78f, 0.22f, 1.0f);
    }
    // Torso duster vest + Sheriff star / Bandit bandana
    {
        const auto& t = f.rig.bone(BoneId::Torso);
        addQuadOriented(t.worldPos, t.worldAngle, 0.17f, 0.27f, coatR, coatG, coatB, 1.0f);
        float c = std::cos(t.worldAngle), s = std::sin(t.worldAngle);
        if (sheriff) {
            b2Vec2 star = rotPoint(t.worldPos, c, s, f.facing * 0.09f, 0.11f);
            addCircle(star, 0.052f, 5, 1.0f, 0.86f, 0.25f, 1.0f);
        } else {
            b2Vec2 scarf = rotPoint(t.worldPos, c, s, 0.0f, 0.22f);
            addQuadOriented(scarf, t.worldAngle, 0.16f, 0.06f, 0.82f, 0.16f, 0.14f, 1.0f);
        }
    }
    // Head + eye slit / bandit mask
    {
        const auto& h = f.rig.bone(BoneId::Head);
        addCircle(h.worldPos, 0.15f, 16, skinR, skinG, skinB, 1.0f);
        float c = std::cos(h.worldAngle), s = std::sin(h.worldAngle);
        b2Vec2 eye = rotPoint(h.worldPos, c, s, f.facing * 0.07f, 0.03f);
        addCircle(eye, 0.025f, 8, 0.10f, 0.08f, 0.08f, 1.0f);
        if (!sheriff) {
            b2Vec2 mask = rotPoint(h.worldPos, c, s, f.facing * 0.03f, -0.05f);
            addQuadOriented(mask, h.worldAngle, 0.12f, 0.055f, 0.78f, 0.16f, 0.14f, 1.0f);
        }
    }
    // Arm + Forearm + Six-Shooter Revolver!
    {
        const auto& ua = f.rig.bone(BoneId::UpperArmF);
        const auto& fa = f.rig.bone(BoneId::ForearmF);
        addQuadOriented(ua.worldPos, ua.worldAngle, ua.halfW, ua.halfH * 0.9f, coatR * 1.1f, coatG * 1.1f, coatB * 1.1f, 1.0f);
        addQuadOriented(fa.worldPos, fa.worldAngle, fa.halfW * 0.88f, fa.halfH, coatR * 1.15f, coatG * 1.15f, coatB * 1.15f, 1.0f);
        float c = std::cos(fa.worldAngle), s = std::sin(fa.worldAngle);
        b2Vec2 grip = rotPoint(fa.worldPos, c, s, 0.11f, -0.04f);
        b2Vec2 barrel = rotPoint(fa.worldPos, c, s, 0.24f, 0.025f);
        addQuadOriented(grip, fa.worldAngle - 0.35f * f.facing, 0.038f, 0.075f, 0.42f, 0.23f, 0.10f, 1.0f);
        addQuadOriented(barrel, fa.worldAngle, 0.14f, 0.028f, 0.75f, 0.78f, 0.82f, 1.0f);
    }
    // Detachable Stetson / Cowboy Hat (tracks BoneId::Hat transform whether worn or spinning mid-air!)
    {
        const auto& hat = f.rig.bone(BoneId::Hat);
        const float hr = sheriff ? 0.48f : 0.16f;
        const float hg = sheriff ? 0.32f : 0.14f;
        const float hb = sheriff ? 0.18f : 0.15f;
        float c = std::cos(hat.worldAngle), s = std::sin(hat.worldAngle);
        // Wide brim
        addQuadOriented(hat.worldPos, hat.worldAngle, 0.27f, 0.035f, hr * 0.85f, hg * 0.85f, hb * 0.85f, 1.0f);
        // Crown + ribbon
        b2Vec2 crown = rotPoint(hat.worldPos, c, s, 0.0f, 0.09f);
        addQuadOriented(crown, hat.worldAngle, 0.14f, 0.085f, hr, hg, hb, 1.0f);
        b2Vec2 band = rotPoint(hat.worldPos, c, s, 0.0f, 0.03f);
        addQuadOriented(band, hat.worldAngle, 0.145f, 0.022f, sheriff ? 0.92f : 0.82f, sheriff ? 0.72f : 0.18f, 0.16f, 1.0f);
    }
}

void DuelRenderer2D::drawFighterMecha(const FighterState& f, int idx) {
    const bool p1 = (idx == 0);
    const float accentR = p1 ? 0.15f : 1.0f;
    const float accentG = p1 ? 0.92f : 0.32f;
    const float accentB = p1 ? 1.0f : 0.45f;
    const float plateR = 0.24f + f.hurtFlash * 0.6f, plateG = 0.26f, plateB = 0.33f;

    auto drawArmored = [&](BoneId id, float r, float g, float b) {
        const auto& bn = f.rig.bone(id);
        addQuadOriented(bn.worldPos, bn.worldAngle, bn.halfW * 1.05f, bn.halfH * 1.05f, r, g, b, 1.0f);
        addBoxOutline(bn.worldPos, bn.worldAngle, bn.halfW * 1.05f, bn.halfH * 1.05f, 0.015f, accentR, accentG, accentB, 0.85f);
    };

    drawArmored(BoneId::UpperLegB, plateR * 0.8f, plateG * 0.8f, plateB * 0.8f);
    drawArmored(BoneId::UpperLegF, plateR, plateG, plateB);
    drawArmored(BoneId::Pelvis, plateR * 0.9f, plateG * 0.9f, plateB * 0.9f);
    drawArmored(BoneId::Torso, plateR * 1.15f, plateG * 1.1f, plateB * 1.15f);
    drawArmored(BoneId::UpperArmF, plateR, plateG, plateB);
    drawArmored(BoneId::ForearmF, plateR * 1.1f, plateG * 1.1f, plateB * 1.1f);

    // Reactor core & visor head
    const auto& t = f.rig.bone(BoneId::Torso);
    addCircle(t.worldPos, 0.06f, 12, accentR, accentG, accentB, 1.0f);
    const auto& h = f.rig.bone(BoneId::Head);
    addQuadOriented(h.worldPos, h.worldAngle, 0.14f, 0.15f, plateR * 1.2f, plateG * 1.2f, plateB * 1.25f, 1.0f);
    float hc = std::cos(h.worldAngle), hs = std::sin(h.worldAngle);
    addQuadOriented(rotPoint(h.worldPos, hc, hs, f.facing * 0.05f, 0.03f),
                    h.worldAngle, 0.09f, 0.03f, accentR, accentG, accentB, 1.0f);

    // Rail-revolver barrel
    const auto& fa = f.rig.bone(BoneId::ForearmF);
    float fc = std::cos(fa.worldAngle), fs = std::sin(fa.worldAngle);
    b2Vec2 rail = rotPoint(fa.worldPos, fc, fs, 0.24f, 0.02f);
    addQuadOriented(rail, fa.worldAngle, 0.16f, 0.035f, 0.12f, 0.15f, 0.22f, 1.0f);
    addLine(rotPoint(fa.worldPos, fc, fs, 0.08f, 0.02f),
            rotPoint(fa.worldPos, fc, fs, 0.39f, 0.02f),
            0.012f, accentR, accentG, accentB, 1.0f);

    // Neon-trimmed Exo Hat
    const auto& hat = f.rig.bone(BoneId::Hat);
    addQuadOriented(hat.worldPos, hat.worldAngle, 0.27f, 0.032f, 0.14f, 0.16f, 0.22f, 1.0f);
    addLine(rotPoint(hat.worldPos, std::cos(hat.worldAngle), std::sin(hat.worldAngle), -0.26f, 0.0f),
            rotPoint(hat.worldPos, std::cos(hat.worldAngle), std::sin(hat.worldAngle), +0.26f, 0.0f),
            0.012f, accentR, accentG, accentB, 1.0f);
    addQuadOriented(rotPoint(hat.worldPos, std::cos(hat.worldAngle), std::sin(hat.worldAngle), 0.0f, 0.08f),
                    hat.worldAngle, 0.14f, 0.075f, 0.20f, 0.23f, 0.30f, 1.0f);
}

void DuelRenderer2D::drawTracersAndFx(const DuelGame& game, b2Vec2 mouseWorld) {
    for (const auto& t : game.tracers()) {
        float alpha = std::clamp(t.ttl / t.maxTtl, 0.0f, 1.0f);
        float r = t.headshot ? 1.0f : (t.hitFlesh ? 1.0f : 1.0f);
        float g = t.headshot ? 0.35f : 0.88f;
        float b = t.hitFlesh ? 0.25f : 0.42f;
        addLine(t.a, t.b, 0.024f * alpha + 0.008f, r, g, b, alpha);
    }

    for (const auto& p : game.particles()) {
        float alpha = std::clamp(p.ttl / p.maxTtl, 0.0f, 1.0f);
        addCircle(p.pos, p.radius * (0.6f + 0.6f * (1.0f - alpha)), 10, p.r, p.g, p.b, alpha * 0.85f);
    }

    // Reticle crosshair at mouse world pos
    addCircle(mouseWorld, 0.16f, 16, 1.0f, 0.9f, 0.3f, 0.22f);
    addLine({mouseWorld.x - 0.22f, mouseWorld.y}, {mouseWorld.x + 0.22f, mouseWorld.y}, 0.014f, 1.0f, 0.92f, 0.35f, 0.9f);
    addLine({mouseWorld.x, mouseWorld.y - 0.22f}, {mouseWorld.x, mouseWorld.y + 0.22f}, 0.014f, 1.0f, 0.92f, 0.35f, 0.9f);
}

void DuelRenderer2D::render(const DuelGame& game, int width, int height, b2Vec2 mouseWorld) {
    if (!mInitialized) init();
    mVerts.clear();

    drawEnvironment(game);
    for (int i = 0; i < 2; ++i) {
        const auto& f = game.fighter(i);
        switch (game.skinMode()) {
            case SkinMode::NoneBareBones: drawFighterBareBones(f, i); break;
            case SkinMode::OutlawSheriff: drawFighterOutlawSheriff(f, i); break;
            case SkinMode::MechaGunslinger: drawFighterMecha(f, i); break;
            default: drawFighterOutlawSheriff(f, i); break;
        }
    }
    drawTracersAndFx(game, mouseWorld);

    float aspect = (height > 0) ? (static_cast<float>(width) / static_cast<float>(height)) : (16.0f / 9.0f);
    float midY = 0.5f * (kViewBottomY + kViewTopY);
    float halfH = 0.5f * (kViewTopY - kViewBottomY);
    float halfW = std::max(kViewHalfW, halfH * aspect);
    float left = -halfW, right = +halfW, bottom = midY - halfH, top = midY + halfH;

    // Column-major ortho projection matrix
    float proj[16] = {
        2.0f / (right - left), 0.0f, 0.0f, 0.0f,
        0.0f, 2.0f / (top - bottom), 0.0f, 0.0f,
        0.0f, 0.0f, -1.0f, 0.0f,
        -(right + left) / (right - left), -(top + bottom) / (top - bottom), 0.0f, 1.0f
    };

    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.06f, 0.06f, 0.09f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(mProgram);
    glUniformMatrix4fv(mProjLoc, 1, GL_FALSE, proj);
    glBindVertexArray(mVao);
    glBindBuffer(GL_ARRAY_BUFFER, mVbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(mVerts.size() * sizeof(Vertex)),
                 mVerts.data(),
                 GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(mVerts.size()));
    glBindVertexArray(0);
    glUseProgram(0);
}

}  // namespace duel
