#pragma once

#include <box2d/box2d.h>
#include <array>
#include <cstdint>
#include <vector>

namespace duel {

enum class BoneId : uint8_t {
    Pelvis = 0,
    Torso = 1,
    Head = 2,
    UpperArmF = 3,
    ForearmF = 4,
    UpperLegF = 5,
    UpperLegB = 6,
    Hat = 7,
    Count = 8
};

struct BoneColliderTag {
    int fighterIndex = 0;
    BoneId bone = BoneId::Pelvis;
    bool isCrate = false;
    bool isWorld = false;
};

struct BoneBody {
    b2BodyId body = b2_nullBodyId;
    b2ShapeId shape = b2_nullShapeId;
    float halfW = 0.1f;
    float halfH = 0.1f;
    float massDensity = 1.0f;
    b2Vec2 worldPos{0.0f, 0.0f};
    float worldAngle = 0.0f;
    BoneColliderTag tag{};
};

struct PoseParams2D {
    b2Vec2 rootPos{0.0f, 0.0f};   // Feet center on ground (y = 0)
    float facing = 1.0f;          // +1 right, -1 left
    float crouch01 = 0.0f;        // 0 standing, 1 crouched
    float aimAngleWorld = 0.0f;   // World radians for revolver arm
    float walkPhase = 0.0f;
    float recoil = 0.0f;          // 0..1 kickback on arm
    float lean = 0.0f;
};

class Rig2D {
public:
    static constexpr size_t kBoneCount = static_cast<size_t>(BoneId::Count);

    void create(b2WorldId world, int fighterIndex, b2Vec2 rootPos, float facing,
                uint32_t categoryBits, uint32_t collideMaskBits);
    void reset(b2WorldId world, b2Vec2 rootPos, float facing,
               uint32_t categoryBits, uint32_t collideMaskBits);
    void destroy(b2WorldId world);

    // Update kinematic bone transforms from gameplay pose while alive;
    // when ragdolled, reads simulated transforms back from Box2D bodies.
    void update(const PoseParams2D& pose, float dt);
    void syncFromPhysics();

    void detachHat(b2Vec2 impulse, float angularImpulse);
    void goRagdoll(b2WorldId world, BoneId hitBone, b2Vec2 impulse);

    bool isRagdoll() const { return mRagdoll; }
    bool isHatDetached() const { return mHatDetached; }

    const BoneBody& bone(BoneId id) const { return mBones[static_cast<size_t>(id)]; }
    b2Vec2 muzzleWorldPos(float facing, float aimAngleWorld) const;
    b2Vec2 shoulderWorldPos() const;
    float headWorldY() const { return mBones[static_cast<size_t>(BoneId::Head)].worldPos.y; }

private:
    void setBoneKinematicPose(BoneId id, b2Vec2 pos, float angle, float dt);

    std::array<BoneBody, kBoneCount> mBones{};
    std::vector<b2JointId> mJoints;
    int mFighterIndex = 0;
    uint32_t mCategoryBits = 0;
    uint32_t mCollideMaskBits = 0;
    bool mCreated = false;
    bool mRagdoll = false;
    bool mHatDetached = false;
};

}  // namespace duel
