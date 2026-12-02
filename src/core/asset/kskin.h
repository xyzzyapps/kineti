// .kskin: Kineti skinned-mesh asset (written by kineti-import, read by the game).
//
// A skin is *only* a visual layer. It binds to a rig by joint NAME: every
// skin joint carries a name + inverse-bind matrix, so the same rig (skeleton,
// animation, colliders) can wear any skin that uses matching joint names.
//
// Binary layout (little endian):
//   char[4] "KSKN"; u32 version(=1)
//   u32 vertexCount, indexCount, jointCount, imageBytes
//   f32 baseColor[4]
//   jointCount x { u16 nameLen; char name[nameLen] }
//   jointCount x f32[16]   inverse-bind matrices (column-major, joint-local <- model)
//   vertexCount x KSkinVertex (56 bytes)
//   indexCount  x u32
//   imageBytes  x u8       (encoded JPEG/PNG base-color texture, optional)
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace kskin {

constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxJoints = 64;  // palette limit (3 x vec4 per joint -> 192 uniforms)

struct Vertex {
    float pos[3];
    float nrm[3];
    float uv[2];
    uint16_t joints[4];   // indices into Data::jointNames (skin-local palette)
    float weights[4];     // sum to 1
};
static_assert(sizeof(Vertex) == 56, "kskin::Vertex must be tightly packed");

struct Data {
    float baseColor[4] = {1, 1, 1, 1};
    std::vector<std::string> jointNames;
    std::vector<float> inverseBind;  // 16 floats per joint, column-major
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint8_t> image;      // encoded image bytes (may be empty)
};

namespace detail {
struct File {
    FILE* f = nullptr;
    explicit File(const std::string& p, const char* mode) { f = std::fopen(p.c_str(), mode); }
    ~File() { if (f) std::fclose(f); }
    bool ok() const { return f != nullptr; }
    bool write(const void* d, size_t n) { return n == 0 || std::fwrite(d, 1, n, f) == n; }
    bool read(void* d, size_t n) { return n == 0 || std::fread(d, 1, n, f) == n; }
};
}  // namespace detail

inline bool write(const std::string& path, const Data& d) {
    detail::File f(path, "wb");
    if (!f.ok()) return false;
    const uint32_t hdr[6] = {0x4E4B534Bu /* "KSKN" LE */, kVersion, (uint32_t)d.vertices.size(),
                             (uint32_t)d.indices.size(), (uint32_t)d.jointNames.size(),
                             (uint32_t)d.image.size()};
    bool ok = f.write(hdr, sizeof(hdr)) && f.write(d.baseColor, sizeof(d.baseColor));
    for (const auto& n : d.jointNames) {
        const uint16_t len = (uint16_t)n.size();
        ok = ok && f.write(&len, 2) && f.write(n.data(), len);
    }
    ok = ok && f.write(d.inverseBind.data(), d.inverseBind.size() * sizeof(float));
    ok = ok && f.write(d.vertices.data(), d.vertices.size() * sizeof(Vertex));
    ok = ok && f.write(d.indices.data(), d.indices.size() * sizeof(uint32_t));
    ok = ok && f.write(d.image.data(), d.image.size());
    return ok;
}

inline bool read(const std::string& path, Data& d) {
    detail::File f(path, "rb");
    if (!f.ok()) return false;
    uint32_t hdr[6];
    if (!f.read(hdr, sizeof(hdr)) || hdr[0] != 0x4E4B534Bu || hdr[1] != kVersion) return false;
    const uint32_t vc = hdr[2], ic = hdr[3], jc = hdr[4], img = hdr[5];
    if (jc > kMaxJoints || vc > (1u << 24) || ic > (1u << 26) || img > (1u << 28)) return false;
    if (!f.read(d.baseColor, sizeof(d.baseColor))) return false;
    d.jointNames.resize(jc);
    for (auto& n : d.jointNames) {
        uint16_t len = 0;
        if (!f.read(&len, 2)) return false;
        n.resize(len);
        if (!f.read(n.data(), len)) return false;
    }
    d.inverseBind.resize(size_t(jc) * 16);
    d.vertices.resize(vc);
    d.indices.resize(ic);
    d.image.resize(img);
    if (!f.read(d.inverseBind.data(), d.inverseBind.size() * sizeof(float))) return false;
    if (!f.read(d.vertices.data(), vc * sizeof(Vertex))) return false;
    if (!f.read(d.indices.data(), ic * sizeof(uint32_t))) return false;
    if (!f.read(d.image.data(), img)) return false;
    for (uint32_t i : d.indices)
        if (i >= vc) return false;
    for (const auto& v : d.vertices)
        for (int k = 0; k < 4; ++k)
            if (v.joints[k] >= jc && v.weights[k] > 0.0f) return false;
    return true;
}

}  // namespace kskin
