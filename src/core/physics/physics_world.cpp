#include "physics/physics_world.h"

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <atomic>
#include <thread>

namespace kineti {

namespace {
std::atomic<int> gJoltRefCount{0};

void ensureJoltGlobalInit() {
    if (gJoltRefCount.fetch_add(1) == 0) {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }
}

void releaseJoltGlobalInit() {
    if (gJoltRefCount.fetch_sub(1) == 1) {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
}

class IgnoreBodyListFilter final : public JPH::BodyFilter {
public:
    explicit IgnoreBodyListFilter(const std::vector<JPH::BodyID>* list) : mList(list) {}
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

class PhysicsWorld::BPLayerImpl final : public JPH::BroadPhaseLayerInterface {
public:
    static constexpr JPH::BroadPhaseLayer BP_STATIC{0};
    static constexpr JPH::BroadPhaseLayer BP_DYNAMIC{1};

    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return (inLayer == Layers::STATIC) ? BP_STATIC : BP_DYNAMIC;
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        return inLayer == BP_STATIC ? "STATIC" : "DYNAMIC";
    }
#endif
};

class PhysicsWorld::ObjVsBPFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        if (inLayer1 == Layers::STATIC) return inLayer2 == BPLayerImpl::BP_DYNAMIC;
        return true;
    }
};

class PhysicsWorld::ObjPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        if (a > b) std::swap(a, b);
        switch (a) {
        case Layers::STATIC:
            return b != Layers::STATIC;
        case Layers::DYNAMIC:
            return true;
        case Layers::PLAYER:
            return b == Layers::STATIC || b == Layers::DYNAMIC || b == Layers::ENEMY_COLLIDER;
        case Layers::ENEMY_COLLIDER:
            return b == Layers::ENEMY_COLLIDER || b == Layers::PROJECTILE || b == Layers::DYNAMIC || b == Layers::STATIC;
        case Layers::PROJECTILE:
            return b != Layers::PLAYER;  // projectile layer collides with static, dynamic, enemies
        default:
            return false;
        }
    }
};

class PhysicsWorld::ContactCollector final : public JPH::ContactListener {
public:
    explicit ContactCollector(PhysicsWorld* owner) : mOwner(owner) {}

    void OnContactAdded(const JPH::Body& inBody1, const JPH::Body& inBody2,
                        const JPH::ContactManifold& inManifold, JPH::ContactSettings&) override {
        const JPH::ObjectLayer l1 = inBody1.GetObjectLayer();
        const JPH::ObjectLayer l2 = inBody2.GetObjectLayer();
        if (l1 != Layers::PROJECTILE && l2 != Layers::PROJECTILE) return;

        ContactEvent ev;
        ev.bodyA = inBody1.GetID();
        ev.bodyB = inBody2.GetID();
        ev.userDataA = inBody1.GetUserData();
        ev.userDataB = inBody2.GetUserData();
        ev.position = inManifold.mBaseOffset;
        if (!inManifold.mRelativeContactPointsOn1.empty()) {
            ev.position = JPH::Vec3(inManifold.GetWorldSpaceContactPointOn1(0));
        }
        ev.normal = inManifold.mWorldSpaceNormal;
        mOwner->pushContact(ev);
    }

private:
    PhysicsWorld* mOwner;
};

PhysicsWorld::PhysicsWorld() = default;
PhysicsWorld::~PhysicsWorld() { shutdown(); }

bool PhysicsWorld::init() {
    if (mInitialized) return true;
    ensureJoltGlobalInit();

    mTempAlloc = std::make_unique<JPH::TempAllocatorImpl>(10 * 1024 * 1024);
#ifdef __EMSCRIPTEN__
    mJobSystem = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
#else
    int threads = std::max(1, (int)std::thread::hardware_concurrency() - 1);
    mJobSystem = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, threads);
#endif

    mBPLayers = std::make_unique<BPLayerImpl>();
    mObjVsBP = std::make_unique<ObjVsBPFilterImpl>();
    mObjPair = std::make_unique<ObjPairFilterImpl>();
    mContactListener = std::make_unique<ContactCollector>(this);

    mSystem = std::make_unique<JPH::PhysicsSystem>();
    mSystem->Init(8192, 0, 8192, 2048, *mBPLayers, *mObjVsBP, *mObjPair);
    mSystem->SetGravity(JPH::Vec3(0.0f, -18.0f, 0.0f));  // crisp Quake gravity
    mSystem->SetContactListener(mContactListener.get());

    mInitialized = true;
    return true;
}

void PhysicsWorld::shutdown() {
    if (!mInitialized) return;
    mSystem.reset();
    mContactListener.reset();
    mObjPair.reset();
    mObjVsBP.reset();
    mBPLayers.reset();
    mJobSystem.reset();
    mTempAlloc.reset();
    mInitialized = false;
    releaseJoltGlobalInit();
}

void PhysicsWorld::step(float dt) {
    if (!mInitialized) return;
    mSystem->Update(dt, 1, mTempAlloc.get(), mJobSystem.get());
}

void PhysicsWorld::pushContact(const ContactEvent& ev) {
    std::lock_guard<std::mutex> lock(mContactMutex);
    mContacts.push_back(ev);
}

std::vector<ContactEvent> PhysicsWorld::drainContacts() {
    std::lock_guard<std::mutex> lock(mContactMutex);
    std::vector<ContactEvent> out;
    out.swap(mContacts);
    return out;
}

JPH::BodyID PhysicsWorld::createStaticBox(const JPH::Vec3& center, const JPH::Vec3& halfExtents, uint64_t userData) {
    JPH::BodyCreationSettings s(new JPH::BoxShape(halfExtents), center, JPH::Quat::sIdentity(),
                                JPH::EMotionType::Static, Layers::STATIC);
    s.mUserData = userData;
    return mSystem->GetBodyInterface().CreateAndAddBody(s, JPH::EActivation::DontActivate);
}

JPH::BodyID PhysicsWorld::createDynamicBox(const JPH::Vec3& center, const JPH::Vec3& halfExtents, float mass,
                                           const JPH::Vec3& linVel, uint64_t userData) {
    JPH::BodyCreationSettings s(new JPH::BoxShape(halfExtents), center, JPH::Quat::sIdentity(),
                                JPH::EMotionType::Dynamic, Layers::DYNAMIC);
    s.mUserData = userData;
    s.mLinearVelocity = linVel;
    s.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    s.mMassPropertiesOverride.mMass = mass;
    return mSystem->GetBodyInterface().CreateAndAddBody(s, JPH::EActivation::Activate);
}

JPH::BodyID PhysicsWorld::createProjectileSphere(const JPH::Vec3& center, float radius, float mass,
                                                 const JPH::Vec3& vel, uint64_t userData) {
    JPH::BodyCreationSettings s(new JPH::SphereShape(radius), center, JPH::Quat::sIdentity(),
                                JPH::EMotionType::Dynamic, Layers::PROJECTILE);
    s.mUserData = userData;
    s.mLinearVelocity = vel;
    s.mGravityFactor = 0.25f;
    s.mMotionQuality = JPH::EMotionQuality::LinearCast;
    s.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    s.mMassPropertiesOverride.mMass = mass;
    return mSystem->GetBodyInterface().CreateAndAddBody(s, JPH::EActivation::Activate);
}

JPH::Ref<JPH::GroupFilterTable> PhysicsWorld::createNonCollidingGroup(uint32_t partCount) {
    JPH::Ref<JPH::GroupFilterTable> table = new JPH::GroupFilterTable(partCount);
    for (uint32_t i = 0; i < partCount; ++i) {
        for (uint32_t j = i; j < partCount; ++j) {
            table->DisableCollision(i, j);
        }
    }
    return table;
}

JPH::BodyID PhysicsWorld::createRagdollPartBox(const JPH::Vec3& pos, const JPH::Quat& rot,
                                               const JPH::Vec3& halfExtents, float mass,
                                               uint64_t userData, const JPH::CollisionGroup& group,
                                               JPH::ObjectLayer layer) {
    JPH::BodyCreationSettings s(new JPH::BoxShape(halfExtents), pos, rot,
                                JPH::EMotionType::Kinematic, layer);
    s.mUserData = userData;
    s.mCollisionGroup = group;
    s.mAllowDynamicOrKinematic = true;
    s.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    s.mMassPropertiesOverride.mMass = mass;
    s.mLinearDamping = 0.15f;
    s.mAngularDamping = 0.25f;
    return mSystem->GetBodyInterface().CreateAndAddBody(s, JPH::EActivation::DontActivate);
}

JPH::BodyID PhysicsWorld::createRagdollPartSphere(const JPH::Vec3& pos, const JPH::Quat& rot,
                                                  float radius, float mass,
                                                  uint64_t userData, const JPH::CollisionGroup& group,
                                                  JPH::ObjectLayer layer) {
    JPH::BodyCreationSettings s(new JPH::SphereShape(radius), pos, rot,
                                JPH::EMotionType::Kinematic, layer);
    s.mUserData = userData;
    s.mCollisionGroup = group;
    s.mAllowDynamicOrKinematic = true;
    s.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    s.mMassPropertiesOverride.mMass = mass;
    s.mLinearDamping = 0.15f;
    s.mAngularDamping = 0.25f;
    return mSystem->GetBodyInterface().CreateAndAddBody(s, JPH::EActivation::DontActivate);
}

void PhysicsWorld::removeBody(JPH::BodyID id) {
    if (id.IsInvalid()) return;
    auto& bi = mSystem->GetBodyInterface();
    if (bi.IsAdded(id)) bi.RemoveBody(id);
    bi.DestroyBody(id);
}

void PhysicsWorld::setBodyMotionType(JPH::BodyID id, JPH::EMotionType motion, bool activate) {
    if (id.IsInvalid()) return;
    mSystem->GetBodyInterface().SetMotionType(
        id, motion, activate ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
}

void PhysicsWorld::setBodyTransform(JPH::BodyID id, const JPH::Vec3& pos, const JPH::Quat& rot, bool activate) {
    if (id.IsInvalid()) return;
    mSystem->GetBodyInterface().SetPositionAndRotationWhenChanged(
        id, pos, rot, activate ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
}

void PhysicsWorld::addImpulse(JPH::BodyID id, const JPH::Vec3& impulse, const JPH::Vec3& worldPoint) {
    if (id.IsInvalid()) return;
    auto& bi = mSystem->GetBodyInterface();
    if (bi.GetMotionType(id) == JPH::EMotionType::Dynamic) {
        bi.AddImpulse(id, impulse, worldPoint);
    }
}

void PhysicsWorld::getBodyTransform(JPH::BodyID id, JPH::Vec3& outPos, JPH::Quat& outRot) const {
    if (id.IsInvalid()) {
        outPos = JPH::Vec3::sZero();
        outRot = JPH::Quat::sIdentity();
        return;
    }
    mSystem->GetBodyInterface().GetPositionAndRotation(id, outPos, outRot);
}

RaycastHit PhysicsWorld::castRay(const JPH::Vec3& origin, const JPH::Vec3& dir, float maxDist,
                                 const std::vector<JPH::BodyID>* ignoreBodies) const {
    RaycastHit out;
    JPH::Vec3 nDir = dir.NormalizedOr(JPH::Vec3::sAxisZ());
    JPH::RRayCast ray(origin, nDir * maxDist);
    JPH::RayCastResult hit;
    IgnoreBodyListFilter bodyFilter(ignoreBodies);
    if (mSystem->GetNarrowPhaseQuery().CastRay(ray, hit, {}, {}, bodyFilter)) {
        out.hit = true;
        out.fraction = hit.mFraction;
        out.bodyID = hit.mBodyID;
        out.position = JPH::Vec3(ray.GetPointOnRay(hit.mFraction));
        JPH::BodyLockRead lock(mSystem->GetBodyLockInterface(), hit.mBodyID);
        if (lock.Succeeded()) {
            const auto& b = lock.GetBody();
            out.userData = b.GetUserData();
            out.normal = b.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, ray.GetPointOnRay(hit.mFraction));
        } else {
            out.normal = -nDir;
        }
    }
    return out;
}

}  // namespace kineti
