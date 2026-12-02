#pragma once

#include "physics/physics_world.h"

#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>

#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kineti {

struct RigColliderDef {
    enum class Shape : uint8_t { Box, Sphere };
    std::string jointName;
    int jointIndex = -1;
    Shape shape = Shape::Box;
    JPH::Vec3 offset = JPH::Vec3::sZero();
    JPH::Vec3 halfExtents = JPH::Vec3::sReplicate(0.1f);
    float radius = 0.12f;
    float mass = 5.0f;
    float hitMultiplier = 1.0f;
    bool isHead = false;
};

struct RigJointDef {
    std::string parentName;
    std::string childName;
    int parentColliderIdx = -1;
    int childColliderIdx = -1;
    float swingDeg = 45.0f;
    float twistDeg = 30.0f;
};

class RigAssets {
public:
    bool loadFromFile(const std::string& rigJsonPath);

    const ozz::animation::Skeleton& skeleton() const { return mSkeleton; }
    const ozz::animation::Animation& walkAnim() const { return mWalkAnim; }
    bool hasWalkAnim() const { return mHasWalkAnim; }
    const std::vector<RigColliderDef>& colliders() const { return mColliders; }
    const std::vector<RigJointDef>& joints() const { return mJoints; }
    const std::vector<JPH::Mat44>& restLocalMats() const { return mRestLocalMats; }

    int findColliderForJoint(int jointIndex) const;

private:
    ozz::animation::Skeleton mSkeleton;
    ozz::animation::Animation mWalkAnim;
    bool mHasWalkAnim = false;
    std::vector<RigColliderDef> mColliders;
    std::vector<RigJointDef> mJoints;
    std::vector<JPH::Mat44> mRestLocalMats;
};

class RigInstance {
public:
    enum class Mode : uint8_t { Animated, Ragdoll, Blend };

    RigInstance() = default;
    ~RigInstance();

    RigInstance(const RigInstance&) = delete;
    RigInstance& operator=(const RigInstance&) = delete;

    bool create(PhysicsWorld* physics, const RigAssets* assets, uint32_t entityIndex,
                const JPH::Vec3& worldPos, float yawRad,
                BodyTagKind tagKind = BodyTagKind::EnemyCollider,
                JPH::ObjectLayer layer = Layers::ENEMY_COLLIDER);
    void destroy();

    void update(float dt, float animSpeedScale, const JPH::Vec3& rootPos, float rootYaw);
    void enterRagdoll(JPH::BodyID hitBody, const JPH::Vec3& impulse, const JPH::Vec3& hitPoint);
    void startBlendToAnimated(const JPH::Vec3& rootPos, float rootYaw, float duration = 0.45f);

    Mode mode() const { return mMode; }
    const RigAssets* assets() const { return mAssets; }
    const std::vector<JPH::Mat44>& worldBoneMatrices() const { return mWorldBones; }
    const std::vector<JPH::BodyID>& bodyIDs() const { return mColliderBodies; }
    const std::vector<bool>& bodyHitFlashes() const { return mColliderFlash; }
    void flashCollider(size_t colliderIdx, float duration = 0.15f);

    // Maps a Jolt body owned by this rig -> collider index (-1 if none).
    int findColliderIndex(JPH::BodyID body) const;

    // Debug helpers
    void getColliderWorldTransform(size_t colliderIdx, JPH::Vec3& pos, JPH::Quat& rot) const;
    JPH::Vec3 hipWorldPosition() const;
    float blendAlpha() const { return mBlendDuration > 0.0f ? (mBlendTimer / mBlendDuration) : 1.0f; }

private:
    void evaluateAnimatedPose(float dt, float animSpeedScale, const JPH::Vec3& rootPos, float rootYaw);
    void syncCollidersToBones();
    void updateBonesFromRagdoll();
    void clearConstraints();

    PhysicsWorld* mPhysics = nullptr;
    const RigAssets* mAssets = nullptr;
    uint32_t mEntityIndex = 0;
    Mode mMode = Mode::Animated;

    ozz::animation::SamplingJob::Context mSampleCtx;
    std::vector<ozz::math::SoaTransform> mAnimLocals;
    std::vector<ozz::math::SoaTransform> mRagdollLocals;
    std::vector<ozz::math::SoaTransform> mBlendedLocals;
    std::vector<ozz::math::Float4x4> mModelMats;
    std::vector<JPH::Mat44> mWorldBones;

    std::vector<JPH::BodyID> mColliderBodies;
    std::vector<bool> mColliderFlash;
    std::vector<float> mFlashTimers;
    JPH::Ref<JPH::GroupFilterTable> mGroupFilter;
    std::vector<JPH::Ref<JPH::TwoBodyConstraint>> mConstraints;

    float mAnimTime = 0.0f;
    float mBlendTimer = 0.0f;
    float mBlendDuration = 0.45f;
    JPH::Vec3 mRootPos = JPH::Vec3::sZero();
    float mRootYaw = 0.0f;
};

}  // namespace kineti
