#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Math/Vec3.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>

#include <memory>
#include <vector>

namespace kineti {

class PhysicsWorld;

struct MoveInput {
    float forward = 0.0f;  // [-1, 1]
    float strafe = 0.0f;   // [-1, 1]
    bool jump = false;
};

// Quake-style CharacterVirtual controller (usable for player, AI movers, & isometric dashes).
class CharacterController {
public:
    explicit CharacterController(PhysicsWorld* physics);
    ~CharacterController();

    bool init(const JPH::Vec3& startPos, float radius = 0.32f, float halfHeight = 0.55f);
    void setPosition(const JPH::Vec3& pos);
    void step(const MoveInput& input, const JPH::Vec3& forwardXZ, const JPH::Vec3& rightXZ, float dt,
              float maxSpeed = 7.5f, float jumpSpeed = 7.2f,
              bool collideWithEnemies = true, const std::vector<JPH::BodyID>* ignoreBodies = nullptr);
    void dashBurst(const JPH::Vec3& dirXZ, float speed, float dt,
                   bool collideWithEnemies = false, const std::vector<JPH::BodyID>* ignoreBodies = nullptr);

    JPH::Vec3 position() const;
    JPH::Vec3 velocity() const { return mVelocity; }
    bool isGrounded() const { return mGrounded; }

    static constexpr float kGravity = 18.0f;

private:
    PhysicsWorld* mPhysics = nullptr;
    std::unique_ptr<JPH::CharacterVirtual> mCharacter;
    JPH::Vec3 mVelocity = JPH::Vec3::sZero();
    bool mGrounded = false;
};

}  // namespace kineti
