#include "physics/character_controller.h"
#include "physics/physics_world.h"

#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>

#include <algorithm>
#include <cmath>

namespace kineti {

namespace {
class MoverObjLayerFilter final : public JPH::ObjectLayerFilter {
public:
    explicit MoverObjLayerFilter(bool collideEnemies) : mCollideEnemies(collideEnemies) {}
    bool ShouldCollide(JPH::ObjectLayer inLayer) const override {
        if (inLayer == Layers::STATIC || inLayer == Layers::DYNAMIC) return true;
        if (inLayer == Layers::ENEMY_COLLIDER) return mCollideEnemies;
        return false;
    }
private:
    bool mCollideEnemies;
};

class MoverIgnoreBodiesFilter final : public JPH::BodyFilter {
public:
    explicit MoverIgnoreBodiesFilter(const std::vector<JPH::BodyID>* list) : mList(list) {}
    bool ShouldCollide(const JPH::BodyID& inBodyID) const override {
        if (!mList) return true;
        for (const auto& id : *mList) {
            if (id == inBodyID) return false;
        }
        return true;
    }
private:
    const std::vector<JPH::BodyID>* mList;
};
}  // namespace

CharacterController::CharacterController(PhysicsWorld* physics) : mPhysics(physics) {}
CharacterController::~CharacterController() = default;

bool CharacterController::init(const JPH::Vec3& startPos, float radius, float halfHeight) {
    JPH::CharacterVirtualSettings s;
    s.mShape = new JPH::CapsuleShape(halfHeight, radius);
    s.mMass = 75.0f;
    s.mMaxStrength = 180.0f;
    s.mCharacterPadding = 0.02f;
    s.mPenetrationRecoverySpeed = 1.0f;
    s.mPredictiveContactDistance = 0.1f;

    mCharacter = std::make_unique<JPH::CharacterVirtual>(&s, startPos, JPH::Quat::sIdentity(), mPhysics->system());
    mVelocity = JPH::Vec3::sZero();
    mGrounded = false;
    return true;
}

void CharacterController::setPosition(const JPH::Vec3& pos) {
    if (mCharacter) {
        mCharacter->SetPosition(pos);
        mVelocity = JPH::Vec3::sZero();
    }
}

void CharacterController::step(const MoveInput& input, const JPH::Vec3& forwardXZ, const JPH::Vec3& rightXZ,
                               float dt, float maxSpeed, float jumpSpeed,
                               bool collideWithEnemies, const std::vector<JPH::BodyID>* ignoreBodies) {
    if (!mCharacter || dt <= 0.0f) return;

    // 1. Query ground state BEFORE computing wish speed/acceleration (fixes previous-frame bug).
    mGrounded = (mCharacter->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround);

    JPH::Vec3 fwd(forwardXZ.GetX(), 0.0f, forwardXZ.GetZ());
    fwd = fwd.NormalizedOr(JPH::Vec3::sAxisZ());
    JPH::Vec3 right(rightXZ.GetX(), 0.0f, rightXZ.GetZ());
    right = right.NormalizedOr(JPH::Vec3::sAxisX());

    JPH::Vec3 wishDir = fwd * input.forward + right * input.strafe;
    float wishLen = wishDir.Length();
    if (wishLen > 1e-4f) wishDir /= wishLen;
    else wishDir = JPH::Vec3::sZero();

    // 2. Apply friction ONLY to horizontal velocity when grounded (never damp vertical Y).
    JPH::Vec3 horiz(mVelocity.GetX(), 0.0f, mVelocity.GetZ());
    if (mGrounded) {
        float spd = horiz.Length();
        if (spd > 1e-5f) {
            constexpr float kFriction = 6.5f;
            float drop = spd * kFriction * dt;
            float newSpd = std::max(0.0f, spd - drop);
            horiz *= (newSpd / spd);
        }
    }

    // 3. Quake acceleration formula: addSpeed = wishSpeed - currentSpeed (dot(horiz, wishDir)).
    float wishSpeed = (wishLen > 1e-4f) ? maxSpeed : 0.0f;
    float currentSpeed = horiz.Dot(wishDir);
    float addSpeed = wishSpeed - currentSpeed;
    if (addSpeed > 0.0f) {
        float accelRate = mGrounded ? 12.0f : 2.5f;
        float airCap = mGrounded ? wishSpeed : std::min(wishSpeed, 2.2f);
        addSpeed = airCap - currentSpeed;
        if (addSpeed > 0.0f) {
            float accelSpeed = std::min(accelRate * dt * wishSpeed, addSpeed);
            horiz += wishDir * accelSpeed;
        }
    }

    float vy = mVelocity.GetY();
    if (mGrounded && vy < 0.0f) vy = 0.0f;
    if (input.jump && mGrounded) {
        vy = jumpSpeed;
        mGrounded = false;
    } else if (!mGrounded) {
        vy -= kGravity * dt;
    }

    mVelocity = JPH::Vec3(horiz.GetX(), vy, horiz.GetZ());
    mCharacter->SetLinearVelocity(mVelocity);

    JPH::CharacterVirtual::ExtendedUpdateSettings ext;
    MoverObjLayerFilter objFilter(collideWithEnemies);
    MoverIgnoreBodiesFilter bodyFilter(ignoreBodies);
    mCharacter->ExtendedUpdate(
        dt,
        JPH::Vec3(0.0f, -kGravity, 0.0f),
        ext,
        mPhysics->system()->GetDefaultBroadPhaseLayerFilter(Layers::PLAYER),
        objFilter,
        bodyFilter,
        {},
        *mPhysics->tempAllocator());

    // Keep actual resolved velocity after wall/slope slides
    mVelocity = mCharacter->GetLinearVelocity();
}

void CharacterController::dashBurst(const JPH::Vec3& dirXZ, float speed, float dt,
                                    bool collideWithEnemies, const std::vector<JPH::BodyID>* ignoreBodies) {
    if (!mCharacter || dt <= 0.0f) return;
    JPH::Vec3 d(dirXZ.GetX(), 0.0f, dirXZ.GetZ());
    d = d.NormalizedOr(JPH::Vec3::sAxisZ());
    mVelocity = JPH::Vec3(d.GetX() * speed, 0.0f, d.GetZ() * speed);
    mCharacter->SetLinearVelocity(mVelocity);

    JPH::CharacterVirtual::ExtendedUpdateSettings ext;
    MoverObjLayerFilter objFilter(collideWithEnemies);
    MoverIgnoreBodiesFilter bodyFilter(ignoreBodies);
    mCharacter->ExtendedUpdate(
        dt,
        JPH::Vec3(0.0f, -kGravity, 0.0f),
        ext,
        mPhysics->system()->GetDefaultBroadPhaseLayerFilter(Layers::PLAYER),
        objFilter,
        bodyFilter,
        {},
        *mPhysics->tempAllocator());
    mVelocity = mCharacter->GetLinearVelocity();
}

JPH::Vec3 CharacterController::position() const {
    return mCharacter ? JPH::Vec3(mCharacter->GetPosition()) : JPH::Vec3::sZero();
}

}  // namespace kineti
