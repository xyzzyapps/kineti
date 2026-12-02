#include "render/debug_renderer.h"

#include <spdlog/spdlog.h>
#include <cmath>
#include <cstring>

namespace kineti {

namespace {

#ifdef __EMSCRIPTEN__
const char* kLineVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aColor;
uniform mat4 uVP;
out vec3 vColor;
void main() {
    vColor = aColor;
    gl_Position = uVP * vec4(aPos, 1.0);
}
)";
const char* kLineFS = R"(#version 300 es
precision mediump float;
in vec3 vColor;
out vec4 FragColor;
void main() {
    FragColor = vec4(vColor, 1.0);
}
)";
const char* kTriVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
uniform mat4 uVP;
out vec3 vNormal;
out vec3 vColor;
void main() {
    vNormal = aNormal;
    vColor = aColor;
    gl_Position = uVP * vec4(aPos, 1.0);
}
)";
const char* kTriFS = R"(#version 300 es
precision mediump float;
in vec3 vNormal;
in vec3 vColor;
out vec4 FragColor;
void main() {
    vec3 n = normalize(vNormal);
    vec3 l = normalize(vec3(0.45, 0.85, 0.35));
    float ndl = max(dot(n, l), 0.0);
    float hemi = 0.35 + 0.25 * n.y;
    vec3 lit = vColor * (hemi + 0.65 * ndl);
    FragColor = vec4(lit, 1.0);
}
)";
#else
const char* kLineVS = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aColor;
uniform mat4 uVP;
out vec3 vColor;
void main() {
    vColor = aColor;
    gl_Position = uVP * vec4(aPos, 1.0);
}
)";
const char* kLineFS = R"(#version 330 core
in vec3 vColor;
out vec4 FragColor;
void main() {
    FragColor = vec4(vColor, 1.0);
}
)";
const char* kTriVS = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
uniform mat4 uVP;
out vec3 vNormal;
out vec3 vColor;
void main() {
    vNormal = aNormal;
    vColor = aColor;
    gl_Position = uVP * vec4(aPos, 1.0);
}
)";
const char* kTriFS = R"(#version 330 core
in vec3 vNormal;
in vec3 vColor;
out vec4 FragColor;
void main() {
    vec3 n = normalize(vNormal);
    vec3 l = normalize(vec3(0.45, 0.85, 0.35));
    float ndl = max(dot(n, l), 0.0);
    float hemi = 0.35 + 0.25 * n.y;
    vec3 lit = vColor * (hemi + 0.65 * ndl);
    FragColor = vec4(lit, 1.0);
}
)";
#endif

GLuint compileProgram(const char* vsSrc, const char* fsSrc, const char* tag) {
    auto comp = [&](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[512];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            spdlog::error("DebugRenderer ({}) shader error: {}", tag, log);
            glDeleteShader(s);
            return 0;
        }
        return s;
    };
    GLuint vs = comp(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = comp(GL_FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        spdlog::error("DebugRenderer ({}) link error: {}", tag, log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

}  // namespace

DebugRenderer::~DebugRenderer() { shutdown(); }

bool DebugRenderer::init() {
    mLineProg = compileProgram(kLineVS, kLineFS, "line");
    mTriProg = compileProgram(kTriVS, kTriFS, "tri");
    if (!mLineProg || !mTriProg) return false;
    mLineMvpLoc = glGetUniformLocation(mLineProg, "uVP");
    mTriMvpLoc = glGetUniformLocation(mTriProg, "uVP");

    glGenVertexArrays(1, &mLineVAO);
    glGenBuffers(1, &mLineVBO);
    glBindVertexArray(mLineVAO);
    glBindBuffer(GL_ARRAY_BUFFER, mLineVBO);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(LineVertex), (void*)offsetof(LineVertex, x));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(LineVertex), (void*)offsetof(LineVertex, r));
    glEnableVertexAttribArray(1);

    glGenVertexArrays(1, &mTriVAO);
    glGenBuffers(1, &mTriVBO);
    glBindVertexArray(mTriVAO);
    glBindBuffer(GL_ARRAY_BUFFER, mTriVBO);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TriVertex), (void*)offsetof(TriVertex, x));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(TriVertex), (void*)offsetof(TriVertex, nx));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(TriVertex), (void*)offsetof(TriVertex, r));
    glEnableVertexAttribArray(2);

    glBindVertexArray(0);
    return true;
}

void DebugRenderer::shutdown() {
    if (mLineProg) glDeleteProgram(mLineProg);
    if (mTriProg) glDeleteProgram(mTriProg);
    if (mLineVBO) glDeleteBuffers(1, &mLineVBO);
    if (mLineVAO) glDeleteVertexArrays(1, &mLineVAO);
    if (mTriVBO) glDeleteBuffers(1, &mTriVBO);
    if (mTriVAO) glDeleteVertexArrays(1, &mTriVAO);
    mLineProg = mTriProg = mLineVAO = mLineVBO = mTriVAO = mTriVBO = 0;
}

void DebugRenderer::beginFrame(const JPH::Mat44& proj, const JPH::Mat44& view) {
    mVP = proj * view;
    mLines.clear();
    mTris.clear();
}

void DebugRenderer::endFrame() {
    float vp[16];
    for (int c = 0; c < 4; ++c) {
        const JPH::Vec4 col = mVP.GetColumn4(c);
        vp[c * 4 + 0] = col.GetX();
        vp[c * 4 + 1] = col.GetY();
        vp[c * 4 + 2] = col.GetZ();
        vp[c * 4 + 3] = col.GetW();
    }

    if (!mTris.empty() && mTriProg) {
        glUseProgram(mTriProg);
        glUniformMatrix4fv(mTriMvpLoc, 1, GL_FALSE, vp);
        glBindVertexArray(mTriVAO);
        glBindBuffer(GL_ARRAY_BUFFER, mTriVBO);
        glBufferData(GL_ARRAY_BUFFER, mTris.size() * sizeof(TriVertex), mTris.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)mTris.size());
    }

    if (!mLines.empty() && mLineProg) {
        glUseProgram(mLineProg);
        glUniformMatrix4fv(mLineMvpLoc, 1, GL_FALSE, vp);
        glBindVertexArray(mLineVAO);
        glBindBuffer(GL_ARRAY_BUFFER, mLineVBO);
        glBufferData(GL_ARRAY_BUFFER, mLines.size() * sizeof(LineVertex), mLines.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_LINES, 0, (GLsizei)mLines.size());
    }
    glBindVertexArray(0);
}

void DebugRenderer::drawLine(const JPH::Vec3& a, const JPH::Vec3& b, const JPH::Vec3& color) {
    mLines.push_back({a.GetX(), a.GetY(), a.GetZ(), color.GetX(), color.GetY(), color.GetZ()});
    mLines.push_back({b.GetX(), b.GetY(), b.GetZ(), color.GetX(), color.GetY(), color.GetZ()});
}

void DebugRenderer::pushTriQuad(const JPH::Vec3& a, const JPH::Vec3& b, const JPH::Vec3& c, const JPH::Vec3& d,
                                const JPH::Vec3& n, const JPH::Vec3& col) {
    float nx = n.GetX(), ny = n.GetY(), nz = n.GetZ();
    float cr = col.GetX(), cg = col.GetY(), cb = col.GetZ();
    mTris.push_back({a.GetX(), a.GetY(), a.GetZ(), nx, ny, nz, cr, cg, cb});
    mTris.push_back({b.GetX(), b.GetY(), b.GetZ(), nx, ny, nz, cr, cg, cb});
    mTris.push_back({c.GetX(), c.GetY(), c.GetZ(), nx, ny, nz, cr, cg, cb});
    mTris.push_back({a.GetX(), a.GetY(), a.GetZ(), nx, ny, nz, cr, cg, cb});
    mTris.push_back({c.GetX(), c.GetY(), c.GetZ(), nx, ny, nz, cr, cg, cb});
    mTris.push_back({d.GetX(), d.GetY(), d.GetZ(), nx, ny, nz, cr, cg, cb});
}

void DebugRenderer::drawOrientedBox(const JPH::Vec3& center, const JPH::Quat& rot, const JPH::Vec3& h,
                                    const JPH::Vec3& color, bool wireframe) {
    const JPH::Mat44 m = JPH::Mat44::sRotationTranslation(rot.Normalized(), center);
    const JPH::Vec3 c[8] = {
        m * JPH::Vec3(-h.GetX(), -h.GetY(), -h.GetZ()),
        m * JPH::Vec3( h.GetX(), -h.GetY(), -h.GetZ()),
        m * JPH::Vec3( h.GetX(),  h.GetY(), -h.GetZ()),
        m * JPH::Vec3(-h.GetX(),  h.GetY(), -h.GetZ()),
        m * JPH::Vec3(-h.GetX(), -h.GetY(),  h.GetZ()),
        m * JPH::Vec3( h.GetX(), -h.GetY(),  h.GetZ()),
        m * JPH::Vec3( h.GetX(),  h.GetY(),  h.GetZ()),
        m * JPH::Vec3(-h.GetX(),  h.GetY(),  h.GetZ()),
    };
    if (wireframe) {
        const int e[12][2] = {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}};
        for (auto& edge : e) drawLine(c[edge[0]], c[edge[1]], color);
    } else {
        JPH::Vec3 ax = rot * JPH::Vec3::sAxisX();
        JPH::Vec3 ay = rot * JPH::Vec3::sAxisY();
        JPH::Vec3 az = rot * JPH::Vec3::sAxisZ();
        pushTriQuad(c[3], c[2], c[1], c[0], -az, color);
        pushTriQuad(c[4], c[5], c[6], c[7],  az, color);
        pushTriQuad(c[0], c[1], c[5], c[4], -ay, color);
        pushTriQuad(c[7], c[6], c[2], c[3],  ay, color);
        pushTriQuad(c[0], c[4], c[7], c[3], -ax, color);
        pushTriQuad(c[1], c[2], c[6], c[5],  ax, color);
    }
}

void DebugRenderer::drawOrientedSphere(const JPH::Vec3& center, const JPH::Quat& rot, float radius,
                                       const JPH::Vec3& color, int segments) {
    const JPH::Mat44 m = JPH::Mat44::sRotationTranslation(rot.Normalized(), center);
    constexpr float kTwoPi = 6.2831853f;
    for (int i = 0; i < segments; ++i) {
        float a0 = (float)i / segments * kTwoPi;
        float a1 = (float)(i + 1) / segments * kTwoPi;
        float c0 = std::cos(a0) * radius, s0 = std::sin(a0) * radius;
        float c1 = std::cos(a1) * radius, s1 = std::sin(a1) * radius;
        drawLine(m * JPH::Vec3(c0, s0, 0), m * JPH::Vec3(c1, s1, 0), color);
        drawLine(m * JPH::Vec3(c0, 0, s0), m * JPH::Vec3(c1, 0, s1), color);
        drawLine(m * JPH::Vec3(0, c0, s0), m * JPH::Vec3(0, c1, s1), color);
    }
}

void DebugRenderer::drawOrientedCapsule(const JPH::Vec3& center, const JPH::Quat& rot, float radius,
                                        float halfHeight, const JPH::Vec3& color, int segments) {
    const JPH::Mat44 m = JPH::Mat44::sRotationTranslation(rot.Normalized(), center);
    constexpr float kTwoPi = 6.2831853f;
    for (int i = 0; i < segments; ++i) {
        float a0 = (float)i / segments * kTwoPi;
        float a1 = (float)(i + 1) / segments * kTwoPi;
        float x0 = std::cos(a0) * radius, z0 = std::sin(a0) * radius;
        float x1 = std::cos(a1) * radius, z1 = std::sin(a1) * radius;
        drawLine(m * JPH::Vec3(x0,  halfHeight, z0), m * JPH::Vec3(x1,  halfHeight, z1), color);
        drawLine(m * JPH::Vec3(x0, -halfHeight, z0), m * JPH::Vec3(x1, -halfHeight, z1), color);
    }
    for (int k = 0; k < 4; ++k) {
        float a = k * (kTwoPi * 0.25f);
        float x = std::cos(a) * radius, z = std::sin(a) * radius;
        drawLine(m * JPH::Vec3(x, -halfHeight, z), m * JPH::Vec3(x, halfHeight, z), color);
    }
    drawOrientedSphere(m * JPH::Vec3(0,  halfHeight, 0), rot, radius, color, segments);
    drawOrientedSphere(m * JPH::Vec3(0, -halfHeight, 0), rot, radius, color, segments);
}

void DebugRenderer::drawBoneSegment(const JPH::Vec3& parentPos, const JPH::Vec3& childPos, const JPH::Vec3& color) {
    drawLine(parentPos, childPos, color);
    constexpr float s = 0.025f;
    drawLine(childPos + JPH::Vec3(-s, 0, 0), childPos + JPH::Vec3(s, 0, 0), JPH::Vec3(1, 0.9f, 0.2f));
    drawLine(childPos + JPH::Vec3(0, -s, 0), childPos + JPH::Vec3(0, s, 0), JPH::Vec3(1, 0.9f, 0.2f));
    drawLine(childPos + JPH::Vec3(0, 0, -s), childPos + JPH::Vec3(0, 0, s), JPH::Vec3(1, 0.9f, 0.2f));
}

void DebugRenderer::drawCircleXZ(const JPH::Vec3& center, float radius, const JPH::Vec3& color, int segments) {
    constexpr float kTwoPi = 6.2831853f;
    for (int i = 0; i < segments; ++i) {
        float a0 = (float)i / segments * kTwoPi;
        float a1 = (float)(i + 1) / segments * kTwoPi;
        drawLine(center + JPH::Vec3(std::cos(a0) * radius, 0.0f, std::sin(a0) * radius),
                 center + JPH::Vec3(std::cos(a1) * radius, 0.0f, std::sin(a1) * radius), color);
    }
}

void DebugRenderer::drawArcXZ(const JPH::Vec3& center, const JPH::Vec3& forwardXZ, float innerR, float outerR,
                              float halfAngleRad, const JPH::Vec3& color, int segments) {
    JPH::Vec3 f(forwardXZ.GetX(), 0.0f, forwardXZ.GetZ());
    f = f.NormalizedOr(JPH::Vec3::sAxisZ());
    float baseAngle = std::atan2(f.GetZ(), f.GetX());
    for (int i = 0; i < segments; ++i) {
        float a0 = baseAngle - halfAngleRad + (2.0f * halfAngleRad) * ((float)i / segments);
        float a1 = baseAngle - halfAngleRad + (2.0f * halfAngleRad) * ((float)(i + 1) / segments);
        JPH::Vec3 i0 = center + JPH::Vec3(std::cos(a0) * innerR, 0.0f, std::sin(a0) * innerR);
        JPH::Vec3 o0 = center + JPH::Vec3(std::cos(a0) * outerR, 0.0f, std::sin(a0) * outerR);
        JPH::Vec3 i1 = center + JPH::Vec3(std::cos(a1) * innerR, 0.0f, std::sin(a1) * innerR);
        JPH::Vec3 o1 = center + JPH::Vec3(std::cos(a1) * outerR, 0.0f, std::sin(a1) * outerR);
        pushTriQuad(i0, o0, o1, i1, JPH::Vec3::sAxisY(), color);
        drawLine(o0, o1, JPH::Vec3(1.0f, 1.0f, 0.8f));
    }
}

void DebugRenderer::drawFilledDiscXZ(const JPH::Vec3& center, float radius, const JPH::Vec3& color, int segments) {
    constexpr float kTwoPi = 6.2831853f;
    for (int i = 0; i < segments; ++i) {
        float a0 = (float)i / segments * kTwoPi;
        float a1 = (float)(i + 1) / segments * kTwoPi;
        JPH::Vec3 p0 = center + JPH::Vec3(std::cos(a0) * radius, 0.0f, std::sin(a0) * radius);
        JPH::Vec3 p1 = center + JPH::Vec3(std::cos(a1) * radius, 0.0f, std::sin(a1) * radius);
        mTris.push_back({center.GetX(), center.GetY(), center.GetZ(), 0, 1, 0, color.GetX(), color.GetY(), color.GetZ()});
        mTris.push_back({p1.GetX(), p1.GetY(), p1.GetZ(), 0, 1, 0, color.GetX(), color.GetY(), color.GetZ()});
        mTris.push_back({p0.GetX(), p0.GetY(), p0.GetZ(), 0, 1, 0, color.GetX(), color.GetY(), color.GetZ()});
    }
}

}  // namespace kineti
