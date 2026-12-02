#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Core/JobSystem.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace kineti {

namespace Layers {
static constexpr JPH::ObjectLayer STATIC = 0;
static constexpr JPH::ObjectLayer DYNAMIC = 1;
static constexpr JPH::ObjectLayer PLAYER = 2;
static constexpr JPH::ObjectLayer ENEMY_COLLIDER = 3;
static constexpr JPH::ObjectLayer PROJECTILE = 4;
static constexpr JPH::ObjectLayer NUM_LAYERS = 5;
}  // namespace Layers

enum class BodyTagKind : uint8_t {
    None = 0,
    World = 1,
    DynamicProp = 2,
    EnemyCollider = 3,
    Projectile = 4,
    PlayerCollider = 5,
};

inline uint64_t packUserData(BodyTagKind kind, uint32_t entityIndex = 0, uint16_t jointIndex = 0) {
    return (uint64_t(kind) << 48) | (uint64_t(entityIndex & 0xFFFFFFFFu) << 16) | uint64_t(jointIndex);
}

inline BodyTagKind unpackKind(uint64_t ud) {
    return static_cast<BodyTagKind>((ud >> 48) & 0xFFu);
}

inline uint32_t unpackEntityIndex(uint64_t ud) {
    return static_cast<uint32_t>((ud >> 16) & 0xFFFFFFFFu);
}

inline uint16_t unpackJointIndex(uint64_t ud) {
    return static_cast<uint16_t>(ud & 0xFFFFu);
}

struct RaycastHit {
    bool hit = false;
    JPH::Vec3 position = JPH::Vec3::sZero();
    JPH::Vec3 normal = JPH::Vec3::sAxisY();
    JPH::BodyID bodyID;
    float fraction = 1.0f;
    uint64_t userData = 0;
};

struct ContactEvent {
    JPH::BodyID bodyA;
    JPH::BodyID bodyB;
    uint64_t userDataA = 0;
    uint64_t userDataB = 0;
    JPH::Vec3 position = JPH::Vec3::sZero();
    JPH::Vec3 normal = JPH::Vec3::sAxisY();
};

class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    bool init();
    void shutdown();
    void step(float dt);

    JPH::BodyID createStaticBox(const JPH::Vec3& center, const JPH::Vec3& halfExtents, uint64_t userData = 0);
    JPH::BodyID createDynamicBox(const JPH::Vec3& center, const JPH::Vec3& halfExtents, float mass,
                                 const JPH::Vec3& linVel = JPH::Vec3::sZero(), uint64_t userData = 0);
    JPH::BodyID createProjectileSphere(const JPH::Vec3& center, float radius, float mass,
                                       const JPH::Vec3& vel, uint64_t userData = 0);

    // Creates a group filter table where all parts in a character do NOT collide with each other.
    JPH::Ref<JPH::GroupFilterTable> createNonCollidingGroup(uint32_t partCount);

    JPH::BodyID createRagdollPartBox(const JPH::Vec3& pos, const JPH::Quat& rot, const JPH::Vec3& halfExtents,
                                     float mass, uint64_t userData, const JPH::CollisionGroup& group,
                                     JPH::ObjectLayer layer = Layers::ENEMY_COLLIDER);
    JPH::BodyID createRagdollPartSphere(const JPH::Vec3& pos, const JPH::Quat& rot, float radius,
                                        float mass, uint64_t userData, const JPH::CollisionGroup& group,
                                        JPH::ObjectLayer layer = Layers::ENEMY_COLLIDER);

    void removeBody(JPH::BodyID id);
    void setBodyMotionType(JPH::BodyID id, JPH::EMotionType motion, bool activate);
    void setBodyTransform(JPH::BodyID id, const JPH::Vec3& pos, const JPH::Quat& rot, bool activate = false);
    void addImpulse(JPH::BodyID id, const JPH::Vec3& impulse, const JPH::Vec3& worldPoint);
    void getBodyTransform(JPH::BodyID id, JPH::Vec3& outPos, JPH::Quat& outRot) const;

    RaycastHit castRay(const JPH::Vec3& origin, const JPH::Vec3& dir, float maxDist,
                       const std::vector<JPH::BodyID>* ignoreBodies = nullptr) const;

    std::vector<ContactEvent> drainContacts();

    JPH::PhysicsSystem* system() { return mSystem.get(); }
    JPH::TempAllocator* tempAllocator() { return mTempAlloc.get(); }

    void pushContact(const ContactEvent& ev);

private:
    class BPLayerImpl;
    class ObjVsBPFilterImpl;
    class ObjPairFilterImpl;
    class ContactCollector;

    std::unique_ptr<JPH::TempAllocator> mTempAlloc;
    std::unique_ptr<JPH::JobSystem> mJobSystem;
    std::unique_ptr<BPLayerImpl> mBPLayers;
    std::unique_ptr<ObjVsBPFilterImpl> mObjVsBP;
    std::unique_ptr<ObjPairFilterImpl> mObjPair;
    std::unique_ptr<ContactCollector> mContactListener;
    std::unique_ptr<JPH::PhysicsSystem> mSystem;

    std::mutex mContactMutex;
    std::vector<ContactEvent> mContacts;
    bool mInitialized = false;
};

}  // namespace kineti
