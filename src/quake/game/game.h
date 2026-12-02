#pragma once

// Gameplay module for the Quake skeletal sandbox.
// Notice: ZERO mesh or skin includes here — gameplay operates strictly on bones
// (ozz Skeleton / pose matrices) and Jolt collision shapes. Models are optional skins
// bound separately by renderers.

#include "physics/character_controller.h"
#include "physics/physics_world.h"
#include "rig/rig.h"

#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kineti {
class AudioSystem;
}

namespace quake {

using namespace kineti;

enum class WeaponType : uint8_t { Hitscan = 0, Projectile = 1 };

enum class EnemyAIState : uint8_t { Idle = 0, Alert = 1, Chase = 2, Attack = 3, Dead = 4 };

struct LevelBox {
    JPH::BodyID bodyID;
    JPH::Vec3 halfExtents = JPH::Vec3::sReplicate(0.5f);
    JPH::Vec3 color = JPH::Vec3::sReplicate(0.5f);
    bool dynamic = false;
    bool wireframe = false;
};

struct Projectile {
    JPH::BodyID bodyID;
    JPH::Vec3 vel = JPH::Vec3::sZero();
    float age = 0.0f;
    float lifetime = 3.0f;
    float damage = 35.0f;
    float knockback = 240.0f;
    bool fromEnemy = false;
};

struct RayTracer {
    JPH::Vec3 start = JPH::Vec3::sZero();
    JPH::Vec3 end = JPH::Vec3::sZero();
    JPH::Vec3 color = JPH::Vec3(1.0f, 0.9f, 0.15f);
    float age = 0.0f;
    float lifetime = 0.25f;
};

struct EnemyActor {
    std::unique_ptr<RigInstance> rig;
    std::unique_ptr<CharacterController> mover;
    EnemyAIState aiState = EnemyAIState::Idle;
    float hp = 100.0f;
    float maxHp = 100.0f;
    float yaw = 0.0f;
    float attackRange = 16.0f;
    float alertRange = 30.0f;
    float attackCooldown = 1.15f;
    float attackTimer = 0.0f;
    float alertTimer = 0.0f;
    float strafeDir = 1.0f;
    float strafeTimer = 0.0f;
    float jumpTimer = 0.0f;
    int waypointIdx = 0;
    bool useProjectile = false;
    bool hasLOS = false;
    float totalMoved = 0.0f;
    JPH::Vec3 prevPos = JPH::Vec3::sZero();
};

struct PlayerInput {
    float forward = 0.0f;
    float strafe = 0.0f;
    bool jump = false;
    float mouseDeltaX = 0.0f;
    float mouseDeltaY = 0.0f;
    bool fire = false;
    int selectWeapon = 0;  // 0 = unchanged, 1 = Hitscan, 2 = Projectile
};

struct HitReport {
    bool hit = false;
    int enemyIndex = -1;
    int colliderIndex = -1;
    std::string jointName;
    float damageDealt = 0.0f;
    float hitMultiplier = 1.0f;
    bool headshot = false;
    bool killed = false;
    JPH::Vec3 point = JPH::Vec3::sZero();
};

class Game {
public:
    Game() = default;
    ~Game();

    bool init(const std::string& rigPath, const std::string& levelPath, AudioSystem* audio = nullptr);
    void shutdown();

    void applyLookDelta(float dx, float dy);
    void setLookAngles(float yaw, float pitch);
    void steerAimTowards(const JPH::Vec3& targetPos, float maxRadPerSec, float dt);
    void fixedUpdate(float dt, const PlayerInput& input);

    // Explicit gameplay actions (also callable directly by tests)
    HitReport fireHitscanFrom(const JPH::Vec3& origin, const JPH::Vec3& dir);
    HitReport fireCurrentWeapon();
    bool hasClearLineOfSight(int enemyIdx, const JPH::Vec3& targetPos) const;
    void respawnEnemies();
    void toggleNearestEnemyRagdollOrBlend();
    void forceEnemyRagdoll(size_t idx, const JPH::Vec3& impulse);
    void forceEnemyBlendToAnimated(size_t idx, float duration = 0.45f);

    // Camera helpers (computed from yaw/pitch + player capsule position)
    JPH::Vec3 playerPosition() const { return mPlayerCtrl->position(); }
    JPH::Vec3 playerEyePosition() const { return mPlayerCtrl->position() + JPH::Vec3(0.0f, 0.52f, 0.0f); }
    JPH::Vec3 cameraForward() const;
    JPH::Vec3 cameraRight() const;
    JPH::Mat44 viewMatrix() const;
    JPH::Mat44 projectionMatrix(float aspect) const;

    // Read-only world state for decoupled rendering & tests
    PhysicsWorld* physics() { return &mPhysics; }
    const RigAssets& rigAssets() const { return mRigAssets; }
    const std::vector<LevelBox>& levelBoxes() const { return mLevelBoxes; }
    const std::vector<Projectile>& projectiles() const { return mProjectiles; }
    const std::vector<RayTracer>& tracers() const { return mTracers; }
    const std::vector<std::unique_ptr<EnemyActor>>& enemies() const { return mEnemies; }
    std::vector<std::unique_ptr<EnemyActor>>& enemiesMut() { return mEnemies; }

    WeaponType activeWeapon() const { return mWeapon; }
    void setWeapon(WeaponType w) { mWeapon = w; }
    float fireCooldownRemaining() const;
    int shotsFired() const { return mShotsFired; }
    float playerHP() const { return mPlayerHP; }
    float playerMaxHP() const { return mPlayerMaxHP; }
    float damageFlash() const { return mDamageFlash; }
    int kills() const { return mKills; }
    std::string lastHitBanner() const { return mLastHitBanner; }
    float currentTime() const { return mCurrentTime; }
    float playerYaw() const { return mYaw; }
    float playerPitch() const { return mPitch; }

    static constexpr float kEnemyFootOffset = 0.895f;
    static constexpr float kHitscanCooldown = 0.14f;
    static constexpr float kProjectileCooldown = 0.32f;

private:
    struct SpawnTemplate {
        JPH::Vec3 pos = JPH::Vec3::sZero();
        float health = 100.0f;
        bool useProjectile = false;
    };

    bool loadLevel(const std::string& levelPath);
    void spawnAllEnemies();
    void updateProjectiles(float dt);
    void processContacts();
    void updateEnemyAI(float dt);
    HitReport applyDamageToEnemy(int enemyIdx, JPH::BodyID hitBody, const JPH::Vec3& hitPos,
                                 const JPH::Vec3& hitDir, float baseDamage, float impulseMag);

    PhysicsWorld mPhysics;
    RigAssets mRigAssets;
    AudioSystem* mAudio = nullptr;
    std::unique_ptr<CharacterController> mPlayerCtrl;

    std::vector<LevelBox> mLevelBoxes;
    std::vector<Projectile> mProjectiles;
    std::vector<RayTracer> mTracers;
    std::vector<SpawnTemplate> mEnemySpawns;
    std::vector<std::unique_ptr<EnemyActor>> mEnemies;

    JPH::Vec3 mPlayerSpawn = JPH::Vec3(0.0f, 1.2f, -10.0f);
    float mYaw = 0.0f;
    float mPitch = -0.05f;
    float mPlayerHP = 100.0f;
    float mPlayerMaxHP = 100.0f;
    float mDamageFlash = 0.0f;

    WeaponType mWeapon = WeaponType::Hitscan;
    float mCurrentTime = 0.0f;
    float mLastFireTime = -10.0f;
    int mShotsFired = 0;
    int mKills = 0;
    std::string mLastHitBanner;
};

}  // namespace quake
