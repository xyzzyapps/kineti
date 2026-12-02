#include "render/skin_renderer.h"

#include <ozz/animation/runtime/skeleton.h>
#include <spdlog/spdlog.h>

#ifndef KINETI_HEADLESS
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#endif

#include <cstddef>
#include <cstring>
#include <unordered_map>

namespace kineti {

namespace {

#ifndef KINETI_HEADLESS
#ifdef __EMSCRIPTEN__
const char* kSkinVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
layout(location = 3) in uvec4 aJoints;
layout(location = 4) in vec4 aWeights;
uniform mat4 uVP;
uniform mat4 uBones[64];
out vec3 vNormal;
out vec2 vUV;
void main() {
    mat4 skinMat =
        aWeights.x * uBones[aJoints.x] +
        aWeights.y * uBones[aJoints.y] +
        aWeights.z * uBones[aJoints.z] +
        aWeights.w * uBones[aJoints.w];
    vec4 wp = skinMat * vec4(aPos, 1.0);
    vNormal = normalize(mat3(skinMat) * aNormal);
    vUV = aUV;
    gl_Position = uVP * wp;
}
)";
const char* kSkinFS = R"(#version 300 es
precision mediump float;
in vec3 vNormal;
in vec2 vUV;
uniform vec4 uBaseColor;
uniform vec3 uTint;
uniform int uHasTex;
uniform sampler2D uTex;
out vec4 FragColor;
void main() {
    vec3 albedo = uBaseColor.rgb;
    if (uHasTex != 0) albedo *= texture(uTex, vUV).rgb;
    albedo *= uTint;
    vec3 n = normalize(vNormal);
    vec3 l = normalize(vec3(0.45, 0.85, 0.35));
    float ndl = max(dot(n, l), 0.0);
    float rim = pow(1.0 - max(dot(n, vec3(0.0, 1.0, 0.0)), 0.0), 2.0) * 0.2;
    FragColor = vec4(albedo * (0.38 + 0.72 * ndl + rim), 1.0);
}
)";
#else
const char* kSkinVS = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
layout(location = 3) in uvec4 aJoints;
layout(location = 4) in vec4 aWeights;
uniform mat4 uVP;
uniform mat4 uBones[64];
out vec3 vNormal;
out vec2 vUV;
void main() {
    mat4 skinMat =
        aWeights.x * uBones[aJoints.x] +
        aWeights.y * uBones[aJoints.y] +
        aWeights.z * uBones[aJoints.z] +
        aWeights.w * uBones[aJoints.w];
    vec4 wp = skinMat * vec4(aPos, 1.0);
    vNormal = normalize(mat3(skinMat) * aNormal);
    vUV = aUV;
    gl_Position = uVP * wp;
}
)";
const char* kSkinFS = R"(#version 330 core
in vec3 vNormal;
in vec2 vUV;
uniform vec4 uBaseColor;
uniform vec3 uTint;
uniform int uHasTex;
uniform sampler2D uTex;
out vec4 FragColor;
void main() {
    vec3 albedo = uBaseColor.rgb;
    if (uHasTex != 0) albedo *= texture(uTex, vUV).rgb;
    albedo *= uTint;
    vec3 n = normalize(vNormal);
    vec3 l = normalize(vec3(0.45, 0.85, 0.35));
    float ndl = max(dot(n, l), 0.0);
    float rim = pow(1.0 - max(dot(n, vec3(0.0, 1.0, 0.0)), 0.0), 2.0) * 0.2;
    FragColor = vec4(albedo * (0.38 + 0.72 * ndl + rim), 1.0);
}
)";
#endif

void mat44ToFloats(const JPH::Mat44& m, float out[16]) {
    for (int c = 0; c < 4; ++c) {
        const JPH::Vec4 col = m.GetColumn4(c);
        out[c * 4 + 0] = col.GetX();
        out[c * 4 + 1] = col.GetY();
        out[c * 4 + 2] = col.GetZ();
        out[c * 4 + 3] = col.GetW();
    }
}
#endif

JPH::Mat44 floatsToMat44(const float f[16]) {
    return JPH::Mat44(
        JPH::Vec4(f[0],  f[1],  f[2],  f[3]),
        JPH::Vec4(f[4],  f[5],  f[6],  f[7]),
        JPH::Vec4(f[8],  f[9],  f[10], f[11]),
        JPH::Vec4(f[12], f[13], f[14], f[15]));
}

}  // namespace

bool SkinAsset::loadFromFile(const std::string& path) {
    loaded = kskin::read(path, data);
    if (!loaded) {
        spdlog::error("SkinAsset: failed to load '{}'", path);
    } else {
        spdlog::info("SkinAsset loaded '{}': {} verts, {} tris, {} joints",
                     path, data.vertices.size(), data.indices.size() / 3, data.jointNames.size());
    }
    return loaded;
}

#ifndef KINETI_HEADLESS
void SkinAsset::uploadGL() {
    if (!loaded || vao != 0) return;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glGenBuffers(1, &ebo);

    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, data.vertices.size() * sizeof(kskin::Vertex), data.vertices.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, data.indices.size() * sizeof(uint32_t), data.indices.data(), GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(kskin::Vertex), (void*)offsetof(kskin::Vertex, pos));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(kskin::Vertex), (void*)offsetof(kskin::Vertex, nrm));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(kskin::Vertex), (void*)offsetof(kskin::Vertex, uv));
    glEnableVertexAttribArray(2);
    // True integer vertex attribute for bone indices (bug #6 fixed).
    glVertexAttribIPointer(3, 4, GL_UNSIGNED_SHORT, sizeof(kskin::Vertex), (void*)offsetof(kskin::Vertex, joints));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(kskin::Vertex), (void*)offsetof(kskin::Vertex, weights));
    glEnableVertexAttribArray(4);
    glBindVertexArray(0);

    if (!data.image.empty()) {
        int w = 0, h = 0, comp = 0;
        stbi_uc* pixels = stbi_load_from_memory(data.image.data(), (int)data.image.size(), &w, &h, &comp, 4);
        if (pixels) {
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glBindTexture(GL_TEXTURE_2D, 0);
            stbi_image_free(pixels);
        }
    }
}

void SkinAsset::destroyGL() {
    if (tex) glDeleteTextures(1, &tex);
    if (ebo) glDeleteBuffers(1, &ebo);
    if (vbo) glDeleteBuffers(1, &vbo);
    if (vao) glDeleteVertexArrays(1, &vao);
    tex = ebo = vbo = vao = 0;
}
#endif

bool SkinBinding::bind(const SkinAsset& skin, const ozz::animation::Skeleton& skel) {
    if (!skin.loaded) return false;
    std::unordered_map<std::string, int> ozzMap;
    for (int i = 0; i < skel.num_joints(); ++i) {
        ozzMap[skel.joint_names()[i]] = i;
    }

    const size_t n = skin.data.jointNames.size();
    skinToOzzJoint.assign(n, -1);
    inverseBindMats.resize(n);
    valid = true;
    for (size_t k = 0; k < n; ++k) {
        auto it = ozzMap.find(skin.data.jointNames[k]);
        if (it == ozzMap.end()) {
            spdlog::error("SkinBinding: missing skeleton joint '{}' for skin!", skin.data.jointNames[k]);
            valid = false;
            return false;
        }
        skinToOzzJoint[k] = it->second;
        inverseBindMats[k] = floatsToMat44(&skin.data.inverseBind[k * 16]);
    }
    return true;
}

#ifndef KINETI_HEADLESS
SkinRenderer::~SkinRenderer() { shutdown(); }

bool SkinRenderer::init() {
    auto comp = [&](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[512];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            spdlog::error("SkinRenderer shader error: {}", log);
            glDeleteShader(s);
            return 0;
        }
        return s;
    };
    GLuint vs = comp(GL_VERTEX_SHADER, kSkinVS);
    GLuint fs = comp(GL_FRAGMENT_SHADER, kSkinFS);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }
    mProg = glCreateProgram();
    glAttachShader(mProg, vs);
    glAttachShader(mProg, fs);
    glLinkProgram(mProg);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(mProg, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(mProg, sizeof(log), nullptr, log);
        spdlog::error("SkinRenderer link error: {}", log);
        glDeleteProgram(mProg);
        mProg = 0;
        return false;
    }

    mVpLoc = glGetUniformLocation(mProg, "uVP");
    mBonesLoc = glGetUniformLocation(mProg, "uBones");
    mBaseColorLoc = glGetUniformLocation(mProg, "uBaseColor");
    mHasTexLoc = glGetUniformLocation(mProg, "uHasTex");
    mTexLoc = glGetUniformLocation(mProg, "uTex");
    mTintLoc = glGetUniformLocation(mProg, "uTint");
    return true;
}

void SkinRenderer::shutdown() {
    if (mProg) glDeleteProgram(mProg);
    mProg = 0;
}

void SkinRenderer::draw(const SkinAsset& skin, const SkinBinding& binding,
                        const std::vector<JPH::Mat44>& worldBones,
                        const JPH::Mat44& view, const JPH::Mat44& proj,
                        const JPH::Vec3& tint) {
    if (!mProg || !skin.loaded || !binding.valid || skin.vao == 0) return;

    const size_t n = binding.skinToOzzJoint.size();
    float boneFloats[kskin::kMaxJoints * 16];
    for (size_t k = 0; k < n && k < kskin::kMaxJoints; ++k) {
        int oj = binding.skinToOzzJoint[k];
        JPH::Mat44 skinM = (oj >= 0 && oj < (int)worldBones.size())
                               ? (worldBones[oj] * binding.inverseBindMats[k])
                               : JPH::Mat44::sIdentity();
        mat44ToFloats(skinM, boneFloats + k * 16);
    }

    float vp[16];
    mat44ToFloats(proj * view, vp);

    glUseProgram(mProg);
    glUniformMatrix4fv(mVpLoc, 1, GL_FALSE, vp);
    glUniformMatrix4fv(mBonesLoc, (GLsizei)n, GL_FALSE, boneFloats);
    glUniform4fv(mBaseColorLoc, 1, skin.data.baseColor);
    glUniform3f(mTintLoc, tint.GetX(), tint.GetY(), tint.GetZ());

    if (skin.tex != 0) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, skin.tex);
        glUniform1i(mTexLoc, 0);
        glUniform1i(mHasTexLoc, 1);
    } else {
        glUniform1i(mHasTexLoc, 0);
    }

    glBindVertexArray(skin.vao);
    glDrawElements(GL_TRIANGLES, (GLsizei)skin.data.indices.size(), GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
}
#endif

}  // namespace kineti
