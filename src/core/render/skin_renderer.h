#pragma once

#include "asset/kskin.h"
#ifndef KINETI_HEADLESS
#include "render/gl_compat.h"
#endif

#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
#include <Jolt/Math/Vec3.h>

#include <string>
#include <vector>

namespace ozz {
namespace animation {
class Skeleton;
}
}  // namespace ozz

namespace kineti {

struct SkinAsset {
    kskin::Data data;
#ifndef KINETI_HEADLESS
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ebo = 0;
    GLuint tex = 0;
#endif
    bool loaded = false;

    bool loadFromFile(const std::string& path);
#ifndef KINETI_HEADLESS
    void uploadGL();
    void destroyGL();
#endif
};

// Maps a SkinAsset's joint palette onto a runtime Rig's ozz::Skeleton by joint NAME.
struct SkinBinding {
    std::vector<int> skinToOzzJoint;
    std::vector<JPH::Mat44> inverseBindMats;
    bool valid = false;

    bool bind(const SkinAsset& skin, const ozz::animation::Skeleton& skel);
};

#ifndef KINETI_HEADLESS
class SkinRenderer {
public:
    SkinRenderer() = default;
    ~SkinRenderer();

    SkinRenderer(const SkinRenderer&) = delete;
    SkinRenderer& operator=(const SkinRenderer&) = delete;

    bool init();
    void shutdown();

    void draw(const SkinAsset& skin, const SkinBinding& binding,
              const std::vector<JPH::Mat44>& worldBones,
              const JPH::Mat44& view, const JPH::Mat44& proj,
              const JPH::Vec3& tint = JPH::Vec3(1.0f, 1.0f, 1.0f));

private:
    GLuint mProg = 0;
    GLint mVpLoc = -1;
    GLint mBonesLoc = -1;
    GLint mBaseColorLoc = -1;
    GLint mHasTexLoc = -1;
    GLint mTexLoc = -1;
    GLint mTintLoc = -1;
};
#endif

}  // namespace kineti
