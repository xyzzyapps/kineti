#pragma once

#include "render/gl_compat.h"

#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>

#include <vector>

namespace kineti {

class DebugRenderer {
public:
    DebugRenderer() = default;
    ~DebugRenderer();

    DebugRenderer(const DebugRenderer&) = delete;
    DebugRenderer& operator=(const DebugRenderer&) = delete;

    bool init();
    void shutdown();

    void beginFrame(const JPH::Mat44& proj, const JPH::Mat44& view);
    void endFrame();

    void drawLine(const JPH::Vec3& a, const JPH::Vec3& b, const JPH::Vec3& color);
    void drawOrientedBox(const JPH::Vec3& center, const JPH::Quat& rot, const JPH::Vec3& halfExtents,
                         const JPH::Vec3& color, bool wireframe = true);
    void drawOrientedSphere(const JPH::Vec3& center, const JPH::Quat& rot, float radius,
                            const JPH::Vec3& color, int segments = 12);
    void drawOrientedCapsule(const JPH::Vec3& center, const JPH::Quat& rot, float radius, float halfHeight,
                             const JPH::Vec3& color, int segments = 10);
    void drawBoneSegment(const JPH::Vec3& parentPos, const JPH::Vec3& childPos, const JPH::Vec3& color);
    void drawCircleXZ(const JPH::Vec3& center, float radius, const JPH::Vec3& color, int segments = 28);
    void drawArcXZ(const JPH::Vec3& center, const JPH::Vec3& forwardXZ, float innerR, float outerR,
                   float halfAngleRad, const JPH::Vec3& color, int segments = 16);
    void drawFilledDiscXZ(const JPH::Vec3& center, float radius, const JPH::Vec3& color, int segments = 24);

private:
    struct LineVertex {
        float x, y, z, r, g, b;
    };
    struct TriVertex {
        float x, y, z, nx, ny, nz, r, g, b;
    };

    void pushTriQuad(const JPH::Vec3& a, const JPH::Vec3& b, const JPH::Vec3& c, const JPH::Vec3& d,
                     const JPH::Vec3& n, const JPH::Vec3& col);

    GLuint mLineProg = 0;
    GLuint mTriProg = 0;
    GLuint mLineVAO = 0, mLineVBO = 0;
    GLuint mTriVAO = 0, mTriVBO = 0;
    GLint mLineMvpLoc = -1;
    GLint mTriMvpLoc = -1;

    JPH::Mat44 mVP = JPH::Mat44::sIdentity();
    std::vector<LineVertex> mLines;
    std::vector<TriVertex> mTris;
};

}  // namespace kineti
