#include "rig2d.h"

#include <algorithm>
#include <cmath>

namespace duel {

namespace {

constexpr float kPi = 3.1415926535f;

struct BoneGeomSpec {
    float halfW;
    float halfH;
    float density;
};

const BoneGeomSpec kBoneSpecs[Rig2D::kBoneCount] = {
    {0.15f, 0.12f, 2.2f},  // Pelvis
    {0.17f, 0.27f, 2.5f},  // Torso
    {0.14f, 0.16f, 1.4f},  // Head
    {0.16f, 0.065f, 1.0f}, // UpperArmF (horizontal along X before rotation)
    {0.17f, 0.055f, 0.9f}, // ForearmF
    {0.085f, 0.25f, 1.6f}, // UpperLegF
    {0.085f, 0.25f, 1.6f}, // UpperLegB
    {0.24f, 0.08f, 0.45f}, // Hat (brim + crown collider)
};

}  // namespace

void Rig2D::create(b2WorldId world, int fighterIndex, b2Vec2 rootPos, float facing,
                   uint32_t categoryBits, uint32_t collideMaskBits) {
    destroy(world);
    mFighterIndex = fighterIndex;
    mCategoryBits = categoryBits;
    mCollideMaskBits = collideMaskBits;
    mRagdoll = false;
    mHatDetached = false;

    const int32_t selfNoCollideGroup = -(fighterIndex + 10);

    for (size_t i = 0; i < kBoneCount; ++i) {
        auto& b = mBones[i];
        const auto& spec = kBoneSpecs[i];
        b.halfW = spec.halfW;
        b.halfH = spec.halfH;
        b.massDensity = spec.density;
        b.tag = BoneColliderTag{fighterIndex, static_cast<BoneId>(i), false, false};

        b2BodyDef bdef = b2DefaultBodyDef();
        bdef.type = b2_kinematicBody;
        bdef.position = b2Vec2{rootPos.x, rootPos.y + 0.9f};
        bdef.linearDamping = 0.35f;
        bdef.angularDamping = 0.65f;
        bdef.enableSleep = false;
        b.body = b2CreateBody(world, &bdef);

        b2ShapeDef sdef = b2DefaultShapeDef();
        sdef.userData = &b.tag;
        sdef.density = spec.density;
        sdef.friction = 0.65f;
        sdef.restitution = (i == static_cast<size_t>(BoneId::Hat)) ? 0.35f : 0.12f;
        sdef.filter.categoryBits = categoryBits;
        sdef.filter.maskBits = collideMaskBits;
        sdef.filter.groupIndex = selfNoCollideGroup;

        b2Polygon poly = b2MakeBox(spec.halfW, spec.halfH);
        b.shape = b2CreatePolygonShape(b.body, &sdef, &poly);
    }

    mCreated = true;
    PoseParams2D initialPose;
    initialPose.rootPos = rootPos;
    initialPose.facing = facing;
    initialPose.aimAngleWorld = (facing > 0.0f) ? 0.0f : kPi;
    update(initialPose, 0.0f);
}

void Rig2D::reset(b2WorldId world, b2Vec2 rootPos, float facing,
                  uint32_t categoryBits, uint32_t collideMaskBits) {
    create(world, mFighterIndex, rootPos, facing, categoryBits, collideMaskBits);
}

void Rig2D::destroy(b2WorldId world) {
    if (!mCreated) return;
    for (b2JointId j : mJoints) {
        if (b2Joint_IsValid(j)) {
            b2DestroyJoint(j);
        }
    }
    mJoints.clear();

    for (auto& b : mBones) {
        if (b2Body_IsValid(b.body)) {
            b2DestroyBody(b.body);
        }
        b.body = b2_nullBodyId;
        b.shape = b2_nullShapeId;
    }
    mCreated = false;
    mRagdoll = false;
    mHatDetached = false;
}

void Rig2D::setBoneKinematicPose(BoneId id, b2Vec2 pos, float angle, float dt) {
    auto& b = mBones[static_cast<size_t>(id)];
    b.worldPos = pos;
    b.worldAngle = angle;
    if (!b2Body_IsValid(b.body)) return;

    if (dt > 1e-4f) {
        b2Vec2 cur = b2Body_GetPosition(b.body);
        b2Rot curR = b2Body_GetRotation(b.body);
        float curAng = std::atan2(curR.s, curR.c);
        float dAng = std::remainder(angle - curAng, 2.0f * kPi);
        b2Body_SetLinearVelocity(b.body, b2Vec2{(pos.x - cur.x) / dt, (pos.y - cur.y) / dt});
        b2Body_SetAngularVelocity(b.body, dAng / dt);
    }
    b2Body_SetTransform(b.body, pos, b2MakeRot(angle));
}

void Rig2D::update(const PoseParams2D& pose, float dt) {
    if (!mCreated) return;
    if (mRagdoll) {
        syncFromPhysics();
        return;
    }

    const float c = std::clamp(pose.crouch01, 0.0f, 1.0f);
    const float f = (pose.facing >= 0.0f) ? 1.0f : -1.0f;
    const float walkSin = std::sin(pose.walkPhase);

    // Proportions (meters, grounded at rootPos.y = 0):
    // Standing: pelvis ~0.78m, torso ~1.16m, head ~1.62m, hat ~1.84m
    // Crouched: pelvis drops ~0.32m, torso leans forward, head drops ~0.46m
    const float pelvisY = pose.rootPos.y + (0.78f - 0.42f * c);
    const float torsoLean = f * (-0.18f * c + pose.lean + pose.recoil * 0.14f);
    const float torsoLen = 0.38f;
    const float legOffsetX = 0.13f + 0.09f * walkSin;
    const float legAngleF = f * (0.24f * walkSin - 0.42f * c);
    const float legAngleB = f * (-0.24f * walkSin + 0.36f * c);

    const b2Vec2 pelvisPos{pose.rootPos.x, pelvisY};
    const b2Vec2 torsoPos{
        pelvisPos.x - std::sin(torsoLean) * torsoLen,
        pelvisPos.y + std::cos(torsoLean) * torsoLen
    };
    const float headAngle = torsoLean * 0.45f;
    const b2Vec2 headPos{
        torsoPos.x - std::sin(torsoLean) * 0.42f + f * 0.02f * c,
        torsoPos.y + std::cos(torsoLean) * 0.42f
    };

    const b2Vec2 shoulder{
        torsoPos.x - std::sin(torsoLean) * 0.21f + f * 0.04f,
        torsoPos.y + std::cos(torsoLean) * 0.21f
    };

    // Aiming arm (UpperArmF + ForearmF along aimAngleWorld with recoil whip)
    const float armAngle = pose.aimAngleWorld + f * (pose.recoil * 0.28f);
    const float ca = std::cos(armAngle);
    const float sa = std::sin(armAngle);
    const float upperReach = 0.18f;
    const float foreReach = 0.50f;
    const b2Vec2 upperArmPos{shoulder.x + ca * upperReach, shoulder.y + sa * upperReach};
    const b2Vec2 forearmPos{shoulder.x + ca * foreReach, shoulder.y + sa * foreReach};

    const b2Vec2 legPosF{pelvisPos.x + f * (legOffsetX * 0.7f), pose.rootPos.y + (0.36f - 0.15f * c)};
    const b2Vec2 legPosB{pelvisPos.x - f * (legOffsetX * 0.7f), pose.rootPos.y + (0.36f - 0.15f * c)};

    setBoneKinematicPose(BoneId::Pelvis, pelvisPos, torsoLean * 0.4f, dt);
    setBoneKinematicPose(BoneId::Torso, torsoPos, torsoLean, dt);
    setBoneKinematicPose(BoneId::Head, headPos, headAngle, dt);
    setBoneKinematicPose(BoneId::UpperArmF, upperArmPos, armAngle, dt);
    setBoneKinematicPose(BoneId::ForearmF, forearmPos, armAngle, dt);
    setBoneKinematicPose(BoneId::UpperLegF, legPosF, legAngleF, dt);
    setBoneKinematicPose(BoneId::UpperLegB, legPosB, legAngleB, dt);

    if (!mHatDetached) {
        const b2Vec2 hatPos{
            headPos.x - std::sin(headAngle) * 0.25f,
            headPos.y + std::cos(headAngle) * 0.25f
        };
        setBoneKinematicPose(BoneId::Hat, hatPos, headAngle * 1.15f, dt);
    } else {
        auto& hat = mBones[static_cast<size_t>(BoneId::Hat)];
        hat.worldPos = b2Body_GetPosition(hat.body);
        b2Rot r = b2Body_GetRotation(hat.body);
        hat.worldAngle = std::atan2(r.s, r.c);
    }
}

void Rig2D::syncFromPhysics() {
    if (!mCreated) return;
    for (auto& b : mBones) {
        if (!b2Body_IsValid(b.body)) continue;
        b.worldPos = b2Body_GetPosition(b.body);
        b2Rot r = b2Body_GetRotation(b.body);
        b.worldAngle = std::atan2(r.s, r.c);
    }
}

void Rig2D::detachHat(b2Vec2 impulse, float angularImpulse) {
    if (!mCreated || mHatDetached) return;
    mHatDetached = true;
    auto& hat = mBones[static_cast<size_t>(BoneId::Hat)];
    if (!b2Body_IsValid(hat.body)) return;

    b2Body_SetType(hat.body, b2_dynamicBody);
    b2Body_SetLinearVelocity(hat.body, b2Vec2{0.0f, 0.0f});
    b2Body_SetAngularVelocity(hat.body, 0.0f);
    b2Body_ApplyLinearImpulseToCenter(hat.body, impulse, true);
    b2Body_ApplyAngularImpulse(hat.body, angularImpulse, true);
}

void Rig2D::goRagdoll(b2WorldId world, BoneId hitBone, b2Vec2 impulse) {
    if (!mCreated || mRagdoll) return;
    mRagdoll = true;

    // Detach hat energetically if still worn
    if (!mHatDetached) {
        detachHat(b2Vec2{impulse.x * 0.25f, 1.4f}, (impulse.x >= 0.0f ? -0.9f : 0.9f));
    }

    for (size_t i = 0; i < kBoneCount; ++i) {
        if (i == static_cast<size_t>(BoneId::Hat)) continue;
        auto& b = mBones[i];
        if (!b2Body_IsValid(b.body)) continue;
        b2Body_SetType(b.body, b2_dynamicBody);
        b2Body_SetLinearVelocity(b.body, b2Vec2{0.0f, 0.0f});
        b2Body_SetAngularVelocity(b.body, 0.0f);
    }

    auto link = [&](BoneId a, BoneId b, b2Vec2 anchorA, b2Vec2 anchorB, float minDeg, float maxDeg) {
        b2RevoluteJointDef jdef = b2DefaultRevoluteJointDef();
        jdef.bodyIdA = mBones[static_cast<size_t>(a)].body;
        jdef.bodyIdB = mBones[static_cast<size_t>(b)].body;
        jdef.localAnchorA = anchorA;
        jdef.localAnchorB = anchorB;
        jdef.enableLimit = true;
        jdef.lowerAngle = minDeg * (kPi / 180.0f);
        jdef.upperAngle = maxDeg * (kPi / 180.0f);
        jdef.enableSpring = true;
        jdef.hertz = 2.5f;
        jdef.dampingRatio = 0.7f;
        jdef.collideConnected = false;
        mJoints.push_back(b2CreateRevoluteJoint(world, &jdef));
    };

    link(BoneId::Pelvis, BoneId::Torso, {0.0f, 0.11f}, {0.0f, -0.25f}, -45.0f, 45.0f);
    link(BoneId::Torso, BoneId::Head, {0.0f, 0.26f}, {0.0f, -0.14f}, -40.0f, 40.0f);
    link(BoneId::Torso, BoneId::UpperArmF, {0.0f, 0.18f}, {-0.14f, 0.0f}, -120.0f, 120.0f);
    link(BoneId::UpperArmF, BoneId::ForearmF, {0.15f, 0.0f}, {-0.15f, 0.0f}, -95.0f, 95.0f);
    link(BoneId::Pelvis, BoneId::UpperLegF, {0.06f, -0.09f}, {0.0f, 0.23f}, -75.0f, 75.0f);
    link(BoneId::Pelvis, BoneId::UpperLegB, {-0.06f, -0.09f}, {0.0f, 0.23f}, -75.0f, 75.0f);

    const size_t hitIdx = std::min(static_cast<size_t>(hitBone), static_cast<size_t>(BoneId::UpperLegB));
    b2BodyId target = mBones[hitIdx].body;
    b2Body_ApplyLinearImpulse(target, impulse, b2Body_GetWorldCenterOfMass(target), true);
}

b2Vec2 Rig2D::shoulderWorldPos() const {
    const auto& t = mBones[static_cast<size_t>(BoneId::Torso)];
    return b2Vec2{t.worldPos.x, t.worldPos.y + 0.16f};
}

b2Vec2 Rig2D::muzzleWorldPos(float facing, float aimAngleWorld) const {
    const auto& fa = mBones[static_cast<size_t>(BoneId::ForearmF)];
    const float barrelOut = 0.28f;
    return b2Vec2{
        fa.worldPos.x + std::cos(aimAngleWorld) * barrelOut,
        fa.worldPos.y + std::sin(aimAngleWorld) * barrelOut + (facing > 0 ? 0.04f : -0.04f) * 0.0f
    };
}

}  // namespace duel
