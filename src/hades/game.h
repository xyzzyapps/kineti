#pragma once

// Isometric Hades-style training arena built strictly on Kineti core bones & Jolt colliders.
// Zero mesh/skin includes here: visual skins swap freely without touching gameplay.

#include "audio/audio.h"
#include "physics/character_controller.h"
#include "physics/physics_world.h"
#include "rig/rig.h"

#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
#include <Jolt/Math/Vec3.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace hades {

using namespace kineti;

struct ArenaBox {
    JPH::BodyID bodyID;
    JPH::Vec3 halfExtents = JPH::Vec3::sReplicate(0.5f);
    JPH::Vec3 color = JPH::Vec3::sReplicate(0.4f);
    bool dynamic = false;
    bool wireframe = false;
};

struct SlashArcVFX {
    JPH::Vec3 origin = JPH::Vec3::sZero();
    JPH::Vec3 dir = JPH::Vec3::sAxisZ();
    float innerR = 0.6f;
    float outerR = 2.8f;
    float halfAngleRad = 1.0f;
    JPH::Vec3 color = JPH::Vec3(0.25f, 0.95f, 1.0f);
    float age = 0.0f;
    float lifetime = 0.20f;
    bool isCircle = false;
};

struct DashGhostVFX {
    JPH::Vec3 pos = JPH::Vec3::sZero();
    float yaw = 0.0f;
    float age = 0.0f;
    float lifetime = 0.35f;
};

struct Bloodstone {
    JPH::BodyID bodyID;
    float age = 0.0f;
    float lifetime = 2.0f;
    float damage = 38.0f;
    float knockback = 180.0f;
};

struct TrainingEnemy {
    std::unique_ptr<RigInstance> rig;
    std::unique_ptr<CharacterController> mover;
    bool isDummy = false;
    float hp = 250.0f;
    float maxHp = 250.0f;
    float yaw = 0.0f;
    float strafeDir = 1.0f;
    float patrolTimer = 0.0f;
    float respawnTimer = 0.0f;

    // Sparring windup state
    bool windingUp = false;
    float windupTimer = 0.0f;
    float attackCooldown = 0.0f;
    JPH::Vec3 anchorPos = JPH::Vec3::sZero();
};

struct HadesInput {
    float moveUp = 0.0f;     // screen up (+1 W, -1 S)
    float moveRight = 0.0f;  // screen right (+1 D, -1 A)
    bool dash = false;       // Space edge/hold
    bool attack = false;     // LMB cleave combo
    bool nova = false;       // RMB special slam
    bool cast = false;       // Q bloodstone
    bool toggleSparring = false;
    JPH::Vec3 aimWorldXZ = JPH::Vec3::sAxisZ();  // optional explicit world point toward aim
    bool hasAimPoint = false;
};

class Game {
public:
    Game() = default;
    ~Game();

    bool init(const std::string& rigPath, AudioSystem* audio = nullptr);
    void shutdown();

    void fixedUpdate(float dt, const HadesInput& in);
    void setAimDirection(const JPH::Vec3& dirXZ);
    JPH::Vec3 screenToWorldPlane(float normX, float normY, float aspect, float planeY = 0.85f) const;

    void respawnTrainingCourtyard();
    void toggleSparringMode();

    // Camera (fixed-angle isometric follow camera)
    JPH::Vec3 playerPosition() const { return mPlayerCtrl->position(); }
    JPH::Mat44 viewMatrix() const;
    JPH::Mat44 projectionMatrix(float aspect) const;

    PhysicsWorld* physics() { return &mPhysics; }
    const RigAssets& rigAssets() const { return mRigAssets; }
    const RigInstance* playerRig() const { return mPlayerRig.get(); }
    const std::vector<TrainingEnemy>& enemies() const { return {}; }  // unused placeholder
    const std::vector<std::unique_ptr<TrainingEnemy>>& actors() const { return mEnemies; }
    const std::vector<ArenaBox>& arenaBoxes() const { return mArenaBoxes; }
    const std::vector<SlashArcVFX>& slashes() const { return mSlashes; }
    const std::vector<DashGhostVFX>& dashGhosts() const { return mGhosts; }
    const std::vector<Bloodstone>& casts() const { return mCasts; }

    float playerHP() const { return mPlayerHP; }
    float playerMaxHP() const { return mPlayerMaxHP; }
    float playerYaw() const { return mPlayerYaw; }
    float dashCooldownFrac() const { return std::max(0.0f, mDashCooldown / 0.50f); }
    bool isDashing() const { return mDashTimer > 0.0f; }
    bool isInvulnerable() const { return mInvulnTimer > 0.0f; }
    int comboStep() const { return mComboStep; }
    int totalHits() const { return mTotalHits; }
    float totalDamage() const { return mTotalDamage; }
    float rollingDPS() const;
    bool sparringMode() const { return mSparringMode; }
    std::string statusBanner() const { return mStatusBanner; }

    static constexpr float kFootOffset = 0.895f;

private:
    struct DmgSample { float time; float amount; };

    void buildCourtyard();
    void spawnActors();
    void performCleave();
    void performNova();
    void performCast();
    void applyHitToEnemy(size_t idx, float dmg, float impulseMag, const JPH::Vec3& hitDir,
                         JPH::BodyID hitBody, const JPH::Vec3& hitPoint);
    void processContacts();
    void updateEnemies(float dt);

    PhysicsWorld mPhysics;
    RigAssets mRigAssets;
    AudioSystem* mAudio = nullptr;

    std::unique_ptr<CharacterController> mPlayerCtrl;
    std::unique_ptr<RigInstance> mPlayerRig;
    float mPlayerYaw = 0.0f;
    float mPlayerHP = 100.0f;
    float mPlayerMaxHP = 100.0f;
    float mInvulnTimer = 0.0f;

    // Dash state
    float mDashTimer = 0.0f;
    float mDashCooldown = 0.0f;
    JPH::Vec3 mDashDir = JPH::Vec3::sAxisZ();
    float mGhostSpawnTimer = 0.0f;

    // Combat combo & abilities
    int mComboStep = 0;       // 0..3
    float mComboResetTimer = 0.0f;
    float mAttackLockTimer = 0.0f;
    float mNovaCooldown = 0.0f;
    float mCastCooldown = 0.0f;
    int mTotalHits = 0;
    float mTotalDamage = 0.0f;
    std::deque<DmgSample> mDpsHistory;
    bool mSparringMode = false;
    float mTime = 0.0f;
    std::string mStatusBanner;

    std::vector<ArenaBox> mArenaBoxes;
    std::vector<std::unique_ptr<TrainingEnemy>> mEnemies;
    std::vector<SlashArcVFX> mSlashes;
    std::vector<DashGhostVFX> mGhosts;
    std::vector<Bloodstone> mCasts;
};

}  // namespace hades
