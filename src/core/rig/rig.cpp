#include "rig/rig.h"
#include "physics/physics_world.h"

#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <nlohmann/json.hpp>
#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/maths/soa_float.h>
#include <ozz/base/maths/soa_quaternion.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <unordered_map>

namespace kineti {

namespace {

JPH::Mat44 ozzToJphMat44(const ozz::math::Float4x4& m) {
    float cols[4][4];
    for (int c = 0; c < 4; ++c) {
        ozz::math::StorePtrU(m.cols[c], cols[c]);
    }
    return JPH::Mat44(
        JPH::Vec4(cols[0][0], cols[0][1], cols[0][2], cols[0][3]),
        JPH::Vec4(cols[1][0], cols[1][1], cols[1][2], cols[1][3]),
        JPH::Vec4(cols[2][0], cols[2][1], cols[2][2], cols[2][3]),
        JPH::Vec4(cols[3][0], cols[3][1], cols[3][2], cols[3][3]));
}

JPH::Mat44 rootTransformMat(const JPH::Vec3& pos, float yaw) {
    // Baked humanoid glTF models face +X in local rest space; rotate -90 deg so yaw=atan2(dx,dz) faces forward.
    constexpr float kRigForwardYawOffset = -1.5707963268f;
    return JPH::Mat44::sRotationTranslation(JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw + kRigForwardYawOffset), pos);
}

void packTransform4(const JPH::Vec3 t[4], const JPH::Quat q[4], ozz::math::SoaTransform& out) {
    out.translation = ozz::math::SoaFloat3::Load(
        ozz::math::simd_float4::Load(t[0].GetX(), t[1].GetX(), t[2].GetX(), t[3].GetX()),
        ozz::math::simd_float4::Load(t[0].GetY(), t[1].GetY(), t[2].GetY(), t[3].GetY()),
        ozz::math::simd_float4::Load(t[0].GetZ(), t[1].GetZ(), t[2].GetZ(), t[3].GetZ()));
    out.rotation = ozz::math::SoaQuaternion::Load(
        ozz::math::simd_float4::Load(q[0].GetX(), q[1].GetX(), q[2].GetX(), q[3].GetX()),
        ozz::math::simd_float4::Load(q[0].GetY(), q[1].GetY(), q[2].GetY(), q[3].GetY()),
        ozz::math::simd_float4::Load(q[0].GetZ(), q[1].GetZ(), q[2].GetZ(), q[3].GetZ()),
        ozz::math::simd_float4::Load(q[0].GetW(), q[1].GetW(), q[2].GetW(), q[3].GetW()));
    out.scale = ozz::math::SoaFloat3::one();
}

}  // namespace

bool RigAssets::loadFromFile(const std::string& rigJsonPath) {
    std::ifstream f(rigJsonPath);
    if (!f) {
        spdlog::error("RigAssets: cannot open '{}'", rigJsonPath);
        return false;
    }
    nlohmann::json j = nlohmann::json::parse(f, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        spdlog::error("RigAssets: invalid JSON in '{}'", rigJsonPath);
        return false;
    }

    std::filesystem::path baseDir = std::filesystem::path(rigJsonPath).parent_path();
    std::string skelFile = (baseDir / j.value("skeleton", "")).string();
    {
        ozz::io::File sf(skelFile.c_str(), "rb");
        if (!sf.opened()) {
            spdlog::error("RigAssets: cannot open skeleton '{}'", skelFile);
            return false;
        }
        ozz::io::IArchive ar(&sf);
        if (!ar.TestTag<ozz::animation::Skeleton>()) {
            spdlog::error("RigAssets: bad skeleton archive '{}'", skelFile);
            return false;
        }
        ar >> mSkeleton;
    }

    mHasWalkAnim = false;
    if (j.contains("walkAnim") && j["walkAnim"].is_string()) {
        std::string animFile = (baseDir / j["walkAnim"].get<std::string>()).string();
        ozz::io::File af(animFile.c_str(), "rb");
        if (af.opened()) {
            ozz::io::IArchive ar(&af);
            if (ar.TestTag<ozz::animation::Animation>()) {
                ar >> mWalkAnim;
                mHasWalkAnim = true;
            }
        }
    }

    std::unordered_map<std::string, int> jointIdxMap;
    for (int i = 0; i < mSkeleton.num_joints(); ++i) {
        jointIdxMap[mSkeleton.joint_names()[i]] = i;
    }

    // Unpack rest-pose local matrices from SoA rest poses for leaf/ancestor propagation in Ragdoll mode.
    mRestLocalMats.resize(mSkeleton.num_joints(), JPH::Mat44::sIdentity());
    const auto restSoa = mSkeleton.joint_rest_poses();
    for (int i = 0; i < mSkeleton.num_joints(); ++i) {
        const auto& soa = restSoa[i / 4];
        int lane = i % 4;
        float tx[4], ty[4], tz[4], rx[4], ry[4], rz[4], rw[4], sx[4], sy[4], sz[4];
        ozz::math::StorePtrU(soa.translation.x, tx);
        ozz::math::StorePtrU(soa.translation.y, ty);
        ozz::math::StorePtrU(soa.translation.z, tz);
        ozz::math::StorePtrU(soa.rotation.x, rx);
        ozz::math::StorePtrU(soa.rotation.y, ry);
        ozz::math::StorePtrU(soa.rotation.z, rz);
        ozz::math::StorePtrU(soa.rotation.w, rw);
        ozz::math::StorePtrU(soa.scale.x, sx);
        ozz::math::StorePtrU(soa.scale.y, sy);
        ozz::math::StorePtrU(soa.scale.z, sz);
        JPH::Quat q(rx[lane], ry[lane], rz[lane], rw[lane]);
        q = q.Normalized();
        mRestLocalMats[i] = JPH::Mat44::sRotationTranslation(q, JPH::Vec3(tx[lane], ty[lane], tz[lane])) *
                            JPH::Mat44::sScale(JPH::Vec3(sx[lane], sy[lane], sz[lane]));
    }

    mColliders.clear();
    std::unordered_map<std::string, int> colliderByJointName;
    if (j.contains("colliders") && j["colliders"].is_array()) {
        for (const auto& cj : j["colliders"]) {
            RigColliderDef def;
            def.jointName = cj.value("joint", "");
            auto jit = jointIdxMap.find(def.jointName);
            if (jit == jointIdxMap.end()) continue;
            def.jointIndex = jit->second;
            def.shape = (cj.value("shape", "box") == "sphere") ? RigColliderDef::Shape::Sphere : RigColliderDef::Shape::Box;
            if (cj.contains("offset") && cj["offset"].is_array() && cj["offset"].size() == 3) {
                def.offset = JPH::Vec3(cj["offset"][0], cj["offset"][1], cj["offset"][2]);
            }
            if (cj.contains("halfExtents") && cj["halfExtents"].is_array() && cj["halfExtents"].size() == 3) {
                def.halfExtents = JPH::Vec3(
                    std::max(0.035f, cj["halfExtents"][0].get<float>()),
                    std::max(0.035f, cj["halfExtents"][1].get<float>()),
                    std::max(0.035f, cj["halfExtents"][2].get<float>()));
            }
            def.radius = std::max(0.05f, cj.value("radius", 0.14f));
            def.mass = std::max(1.0f, cj.value("mass", 5.0f));
            def.hitMultiplier = cj.value("hitMultiplier", 1.0f);
            def.isHead = cj.value("isHead", false);
            colliderByJointName[def.jointName] = (int)mColliders.size();
            mColliders.push_back(std::move(def));
        }
    }

    mJoints.clear();
    if (j.contains("joints") && j["joints"].is_array()) {
        for (const auto& jj : j["joints"]) {
            RigJointDef jt;
            jt.parentName = jj.value("parent", "");
            jt.childName = jj.value("child", "");
            auto ip = colliderByJointName.find(jt.parentName);
            auto ic = colliderByJointName.find(jt.childName);
            if (ip == colliderByJointName.end() || ic == colliderByJointName.end()) continue;
            jt.parentColliderIdx = ip->second;
            jt.childColliderIdx = ic->second;
            jt.swingDeg = jj.value("swingDeg", 45.0f);
            jt.twistDeg = jj.value("twistDeg", 30.0f);
            mJoints.push_back(std::move(jt));
        }
    }

    spdlog::info("RigAssets loaded '{}': {} joints, {} colliders, {} constraints, anim={}",
                 rigJsonPath, mSkeleton.num_joints(), mColliders.size(), mJoints.size(), mHasWalkAnim);
    return true;
}

int RigAssets::findColliderForJoint(int jointIndex) const {
    for (size_t i = 0; i < mColliders.size(); ++i) {
        if (mColliders[i].jointIndex == jointIndex) return (int)i;
    }
    return -1;
}

RigInstance::~RigInstance() { destroy(); }

bool RigInstance::create(PhysicsWorld* physics, const RigAssets* assets, uint32_t entityIndex,
                         const JPH::Vec3& worldPos, float yawRad,
                         BodyTagKind tagKind, JPH::ObjectLayer layer) {
    destroy();
    if (!physics || !assets) return false;
    mPhysics = physics;
    mAssets = assets;
    mEntityIndex = entityIndex;
    mRootPos = worldPos;
    mRootYaw = yawRad;
    mMode = Mode::Animated;

    const auto& skel = mAssets->skeleton();
    const int nJoints = skel.num_joints();
    const int nSoa = skel.num_soa_joints();
    mSampleCtx.Resize(nJoints);
    mAnimLocals.resize(nSoa);
    mRagdollLocals.resize(nSoa);
    mBlendedLocals.resize(nSoa);
    mModelMats.resize(nJoints);
    mWorldBones.resize(nJoints, JPH::Mat44::sIdentity());
    for (int i = 0; i < nSoa; ++i) {
        mAnimLocals[i] = skel.joint_rest_poses()[i];
        mRagdollLocals[i] = skel.joint_rest_poses()[i];
        mBlendedLocals[i] = skel.joint_rest_poses()[i];
    }

    mAnimTime = 0.0f;
    evaluateAnimatedPose(0.0f, 0.0f, worldPos, yawRad);

    const auto& cols = mAssets->colliders();
    mGroupFilter = mPhysics->createNonCollidingGroup((uint32_t)std::max<size_t>(1, cols.size()));
    const JPH::CollisionGroup::GroupID groupId = entityIndex + 10;

    mColliderBodies.resize(cols.size());
    mColliderFlash.assign(cols.size(), false);
    mFlashTimers.assign(cols.size(), 0.0f);

    for (size_t ci = 0; ci < cols.size(); ++ci) {
        const auto& c = cols[ci];
        const JPH::Mat44& wb = mWorldBones[c.jointIndex];
        JPH::Vec3 bodyPos = wb * c.offset;
        JPH::Quat bodyRot = wb.GetRotation().GetQuaternion().Normalized();
        JPH::CollisionGroup cg(mGroupFilter, groupId, (JPH::CollisionGroup::SubGroupID)ci);
        uint64_t ud = packUserData(tagKind, entityIndex, (uint16_t)c.jointIndex);

        if (c.shape == RigColliderDef::Shape::Sphere) {
            mColliderBodies[ci] = mPhysics->createRagdollPartSphere(bodyPos, bodyRot, c.radius, c.mass, ud, cg, layer);
        } else {
            mColliderBodies[ci] = mPhysics->createRagdollPartBox(bodyPos, bodyRot, c.halfExtents, c.mass, ud, cg, layer);
        }
    }
    return true;
}

void RigInstance::clearConstraints() {
    if (mPhysics && mPhysics->system()) {
        for (auto& c : mConstraints) {
            if (c) mPhysics->system()->RemoveConstraint(c.GetPtr());
        }
    }
    mConstraints.clear();
}

void RigInstance::destroy() {
    clearConstraints();
    if (mPhysics && mPhysics->system()) {
        for (auto id : mColliderBodies) {
            mPhysics->removeBody(id);
        }
    }
    mColliderBodies.clear();
    mColliderFlash.clear();
    mFlashTimers.clear();
    mGroupFilter = nullptr;
}

void RigInstance::flashCollider(size_t colliderIdx, float duration) {
    if (colliderIdx < mFlashTimers.size()) {
        mFlashTimers[colliderIdx] = duration;
        mColliderFlash[colliderIdx] = true;
    }
}

void RigInstance::evaluateAnimatedPose(float dt, float animSpeedScale, const JPH::Vec3& rootPos, float rootYaw) {
    const auto& skel = mAssets->skeleton();
    if (mAssets->hasWalkAnim() && mAssets->walkAnim().duration() > 0.0f) {
        mAnimTime = std::fmod(mAnimTime + dt * animSpeedScale, mAssets->walkAnim().duration());
        if (mAnimTime < 0.0f) mAnimTime += mAssets->walkAnim().duration();

        ozz::animation::SamplingJob sj;
        sj.animation = &mAssets->walkAnim();
        sj.context = &mSampleCtx;
        sj.ratio = mAnimTime / mAssets->walkAnim().duration();
        sj.output = ozz::make_span(mAnimLocals);
        sj.Run();
    } else {
        for (int i = 0; i < skel.num_soa_joints(); ++i) mAnimLocals[i] = skel.joint_rest_poses()[i];
    }

    ozz::animation::LocalToModelJob ltm;
    ltm.skeleton = &skel;
    ltm.input = ozz::make_span(mAnimLocals);
    ltm.output = ozz::make_span(mModelMats);
    ltm.Run();

    const JPH::Mat44 root = rootTransformMat(rootPos, rootYaw);
    for (int j = 0; j < skel.num_joints(); ++j) {
        mWorldBones[j] = root * ozzToJphMat44(mModelMats[j]);
    }
}

void RigInstance::syncCollidersToBones() {
    const auto& cols = mAssets->colliders();
    for (size_t ci = 0; ci < cols.size(); ++ci) {
        const auto& c = cols[ci];
        const JPH::Mat44& wb = mWorldBones[c.jointIndex];
        JPH::Vec3 bodyPos = wb * c.offset;
        JPH::Quat bodyRot = wb.GetRotation().GetQuaternion().Normalized();
        mPhysics->setBodyTransform(mColliderBodies[ci], bodyPos, bodyRot, false);
    }
}

void RigInstance::updateBonesFromRagdoll() {
    const auto& skel = mAssets->skeleton();
    const auto& cols = mAssets->colliders();
    const auto& restLocal = mAssets->restLocalMats();
    const auto parents = skel.joint_parents();

    std::vector<bool> driven(skel.num_joints(), false);
    for (size_t ci = 0; ci < cols.size(); ++ci) {
        const auto& c = cols[ci];
        JPH::Vec3 pos;
        JPH::Quat rot;
        mPhysics->getBodyTransform(mColliderBodies[ci], pos, rot);
        JPH::Mat44 bodyMat = JPH::Mat44::sRotationTranslation(rot.Normalized(), pos);
        mWorldBones[c.jointIndex] = bodyMat * JPH::Mat44::sTranslation(-c.offset);
        driven[c.jointIndex] = true;
    }

    // Joints without colliders (e.g. root/neck/ancestors) follow nearest driven parent via rest offset
    const JPH::Mat44 root = rootTransformMat(mRootPos, mRootYaw);
    for (int j = 0; j < skel.num_joints(); ++j) {
        if (driven[j]) continue;
        int p = parents[j];
        mWorldBones[j] = (p != ozz::animation::Skeleton::kNoParent) ? (mWorldBones[p] * restLocal[j]) : (root * restLocal[j]);
    }
}

void RigInstance::update(float dt, float animSpeedScale, const JPH::Vec3& rootPos, float rootYaw) {
    mRootPos = rootPos;
    mRootYaw = rootYaw;

    for (size_t i = 0; i < mFlashTimers.size(); ++i) {
        if (mFlashTimers[i] > 0.0f) {
            mFlashTimers[i] -= dt;
            mColliderFlash[i] = (mFlashTimers[i] > 0.0f);
        }
    }

    if (mMode == Mode::Animated) {
        evaluateAnimatedPose(dt, animSpeedScale, rootPos, rootYaw);
        syncCollidersToBones();
    } else if (mMode == Mode::Ragdoll) {
        updateBonesFromRagdoll();
    } else if (mMode == Mode::Blend) {
        mBlendTimer += dt;
        float t = std::min(1.0f, mBlendTimer / std::max(0.01f, mBlendDuration));

        const auto& skel = mAssets->skeleton();
        if (mAssets->hasWalkAnim() && mAssets->walkAnim().duration() > 0.0f) {
            mAnimTime = std::fmod(mAnimTime + dt * animSpeedScale, mAssets->walkAnim().duration());
            ozz::animation::SamplingJob sj;
            sj.animation = &mAssets->walkAnim();
            sj.context = &mSampleCtx;
            sj.ratio = mAnimTime / mAssets->walkAnim().duration();
            sj.output = ozz::make_span(mAnimLocals);
            sj.Run();
        } else {
            for (int i = 0; i < skel.num_soa_joints(); ++i) mAnimLocals[i] = skel.joint_rest_poses()[i];
        }

        ozz::animation::BlendingJob::Layer layers[2];
        layers[0].transform = ozz::make_span(mRagdollLocals);
        layers[0].weight = 1.0f - t;
        layers[1].transform = ozz::make_span(mAnimLocals);
        layers[1].weight = t;

        ozz::animation::BlendingJob bj;
        bj.layers = layers;
        bj.rest_pose = skel.joint_rest_poses();
        bj.output = ozz::make_span(mBlendedLocals);
        bj.threshold = 0.01f;
        bj.Run();

        ozz::animation::LocalToModelJob ltm;
        ltm.skeleton = &skel;
        ltm.input = ozz::make_span(mBlendedLocals);
        ltm.output = ozz::make_span(mModelMats);
        ltm.Run();

        const JPH::Mat44 root = rootTransformMat(rootPos, rootYaw);
        for (int j = 0; j < skel.num_joints(); ++j) {
            mWorldBones[j] = root * ozzToJphMat44(mModelMats[j]);
        }
        syncCollidersToBones();

        if (t >= 1.0f) {
            mMode = Mode::Animated;
        }
    }
}

void RigInstance::enterRagdoll(JPH::BodyID hitBody, const JPH::Vec3& impulse, const JPH::Vec3& hitPoint) {
    if (!mPhysics || !mAssets) return;
    if (mMode == Mode::Ragdoll) {
        if (!hitBody.IsInvalid()) mPhysics->addImpulse(hitBody, impulse, hitPoint);
        return;
    }

    clearConstraints();
    mMode = Mode::Ragdoll;

    for (auto id : mColliderBodies) {
        mPhysics->setBodyMotionType(id, JPH::EMotionType::Dynamic, true);
    }

    // Create SwingTwistConstraints anchored at the child joint's exact current world pivot -> zero error on spawn.
    const auto& lockIface = mPhysics->system()->GetBodyLockInterfaceNoLock();
    const auto& cols = mAssets->colliders();
    for (const auto& jt : mAssets->joints()) {
        JPH::BodyID b1 = mColliderBodies[jt.parentColliderIdx];
        JPH::BodyID b2 = mColliderBodies[jt.childColliderIdx];
        JPH::Vec3 anchor = mWorldBones[cols[jt.childColliderIdx].jointIndex].GetTranslation();

        JPH::SwingTwistConstraintSettings s;
        s.mSpace = JPH::EConstraintSpace::WorldSpace;
        s.mPosition1 = JPH::RVec3(anchor);
        s.mPosition2 = JPH::RVec3(anchor);
        s.mTwistAxis1 = JPH::Vec3::sAxisY();
        s.mTwistAxis2 = JPH::Vec3::sAxisY();
        s.mPlaneAxis1 = JPH::Vec3::sAxisX();
        s.mPlaneAxis2 = JPH::Vec3::sAxisX();
        constexpr float kDeg2Rad = JPH::JPH_PI / 180.0f;
        s.mNormalHalfConeAngle = jt.swingDeg * kDeg2Rad;
        s.mPlaneHalfConeAngle = jt.swingDeg * kDeg2Rad;
        s.mTwistMinAngle = -jt.twistDeg * kDeg2Rad;
        s.mTwistMaxAngle = jt.twistDeg * kDeg2Rad;
        s.mMaxFrictionTorque = 0.8f;

        JPH::BodyLockWrite lock1(lockIface, b1);
        JPH::BodyLockWrite lock2(lockIface, b2);
        if (lock1.Succeeded() && lock2.Succeeded()) {
            JPH::Ref<JPH::TwoBodyConstraint> con = s.Create(lock1.GetBody(), lock2.GetBody());
            mPhysics->system()->AddConstraint(con.GetPtr());
            mConstraints.push_back(con);
        }
    }

    if (!hitBody.IsInvalid()) {
        mPhysics->addImpulse(hitBody, impulse, hitPoint);
    }
}

void RigInstance::startBlendToAnimated(const JPH::Vec3& rootPos, float rootYaw, float duration) {
    if (!mPhysics || !mAssets) return;
    if (mMode == Mode::Animated) return;

    updateBonesFromRagdoll();
    clearConstraints();
    for (auto id : mColliderBodies) {
        mPhysics->setBodyMotionType(id, JPH::EMotionType::Kinematic, false);
    }

    const auto& skel = mAssets->skeleton();
    const auto parents = skel.joint_parents();
    const JPH::Mat44 invRoot = rootTransformMat(rootPos, rootYaw).Inversed();

    std::vector<JPH::Vec3> localT(skel.num_soa_joints() * 4, JPH::Vec3::sZero());
    std::vector<JPH::Quat> localQ(skel.num_soa_joints() * 4, JPH::Quat::sIdentity());
    for (int j = 0; j < skel.num_joints(); ++j) {
        int p = parents[j];
        JPH::Mat44 localM = (p == ozz::animation::Skeleton::kNoParent)
                                ? (invRoot * mWorldBones[j])
                                : (mWorldBones[p].Inversed() * mWorldBones[j]);
        localT[j] = localM.GetTranslation();
        localQ[j] = localM.GetRotation().GetQuaternion().Normalized();
    }
    for (int s = 0; s < skel.num_soa_joints(); ++s) {
        packTransform4(&localT[s * 4], &localQ[s * 4], mRagdollLocals[s]);
    }

    mRootPos = rootPos;
    mRootYaw = rootYaw;
    mBlendTimer = 0.0f;
    mBlendDuration = std::max(0.05f, duration);
    mMode = Mode::Blend;
}

int RigInstance::findColliderIndex(JPH::BodyID body) const {
    for (size_t i = 0; i < mColliderBodies.size(); ++i) {
        if (mColliderBodies[i] == body) return (int)i;
    }
    return -1;
}

void RigInstance::getColliderWorldTransform(size_t colliderIdx, JPH::Vec3& pos, JPH::Quat& rot) const {
    if (colliderIdx < mColliderBodies.size() && mPhysics) {
        mPhysics->getBodyTransform(mColliderBodies[colliderIdx], pos, rot);
    } else {
        pos = JPH::Vec3::sZero();
        rot = JPH::Quat::sIdentity();
    }
}

JPH::Vec3 RigInstance::hipWorldPosition() const {
    if (!mColliderBodies.empty()) {
        JPH::Vec3 pos;
        JPH::Quat rot;
        getColliderWorldTransform(0, pos, rot);
        return pos;
    }
    return mRootPos + JPH::Vec3(0, 0.8f, 0);
}

}  // namespace kineti
