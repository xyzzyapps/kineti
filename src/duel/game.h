#pragma once

#include "rig2d.h"

#include <box2d/box2d.h>
#include <cstdint>
#include <string>
#include <vector>

namespace kineti {
class AudioSystem;
}

namespace duel {

enum class RoundState : uint8_t {
    Wait = 0,
    Draw = 1,
    RoundOver = 2
};

enum class SkinMode : uint8_t {
    NoneBareBones = 0,
    OutlawSheriff = 1,
    MechaGunslinger = 2,
    Count = 3
};

inline const char* skinModeName(SkinMode m) {
    switch (m) {
        case SkinMode::NoneBareBones: return "None [Bones+Box2D Colliders]";
        case SkinMode::OutlawSheriff: return "Outlaw vs Sheriff (2D)";
        case SkinMode::MechaGunslinger: return "Mecha Gunslinger (2D)";
        default: return "Unknown";
    }
}

struct DuelInput {
    float moveX = 0.0f;      // -1..+1 (A/D)
    bool crouch = false;     // S / Down
    b2Vec2 aimWorld{2.0f, 1.25f};
    bool firePressed = false;
    bool reloadPressed = false;
    bool swapSkinPressed = false;
    bool nextRoundPressed = false;
};

struct FighterState {
    Rig2D rig;
    b2Vec2 rootPos{0.0f, 0.0f};
    float facing = 1.0f;
    float crouch01 = 0.0f;
    float aimAngleWorld = 0.0f;
    float walkPhase = 0.0f;
    float recoil = 0.0f;
    int hp = 100;
    int maxHp = 100;
    int ammo = 6;
    int maxAmmo = 6;
    float reloadTimer = 0.0f;
    float fireCooldown = 0.0f;
    float foulLockout = 0.0f;
    float hurtFlash = 0.0f;
    int wins = 0;

    // AI timers (used only for fighter 1)
    float aiReactionTimer = 0.0f;
    float aiFireDelay = 0.0f;
    float aiCrouchTimer = 0.0f;
    float aiStrafeDir = -1.0f;
    float aiStrafeTimer = 0.0f;
};

struct CrateBody {
    b2BodyId body = b2_nullBodyId;
    b2ShapeId shape = b2_nullShapeId;
    b2Vec2 pos{0.0f, 0.0f};
    float angle = 0.0f;
    float halfW = 0.42f;
    float halfH = 0.42f;
    BoneColliderTag tag{};
};

struct TumbleweedState {
    b2BodyId body = b2_nullBodyId;
    b2ShapeId shape = b2_nullShapeId;
    b2Vec2 pos{-10.5f, 0.45f};
    float angle = 0.0f;
    float radius = 0.36f;
    BoneColliderTag tag{};
};

struct BulletTracer {
    b2Vec2 a{0.0f, 0.0f};
    b2Vec2 b{0.0f, 0.0f};
    float ttl = 0.0f;
    float maxTtl = 0.16f;
    bool hitFlesh = false;
    bool headshot = false;
};

struct DustParticle {
    b2Vec2 pos{0.0f, 0.0f};
    b2Vec2 vel{0.0f, 0.0f};
    float radius = 0.06f;
    float ttl = 0.0f;
    float maxTtl = 0.5f;
    float r = 0.9f, g = 0.78f, b = 0.55f;
};

struct CalloutText {
    b2Vec2 pos{0.0f, 0.0f};
    std::string text;
    float ttl = 0.0f;
    float r = 1.0f, g = 0.85f, b = 0.25f;
};

class DuelGame {
public:
    static constexpr float kWorldHalfWidth = 10.0f;
    static constexpr float kGroundY = 0.0f;

    DuelGame();
    ~DuelGame();

    void init(kineti::AudioSystem* audio, unsigned int seed = 1881u);
    void shutdown();

    void startRound(float customWaitSeconds = -1.0f);
    void step(const DuelInput& input, float dt);

    void fireShot(int shooterIdx, b2Vec2 aimTargetWorld, bool forceAllowDuringWait = false);
    void forceDrawNow();
    void cycleSkin();
    void setSkinMode(SkinMode mode) { mSkinMode = mode; }

    RoundState roundState() const { return mRoundState; }
    SkinMode skinMode() const { return mSkinMode; }
    int roundNumber() const { return mRoundNumber; }
    float roundTimer() const { return mRoundTimer; }
    float waitDuration() const { return mWaitDuration; }
    float lastDrawTimeMs() const { return mLastDrawTimeMs; }
    const std::string& bannerText() const { return mBannerText; }
    bool aiEnabled() const { return mAiEnabled; }
    void setAiEnabled(bool e) { mAiEnabled = e; }

    const FighterState& fighter(int i) const { return mFighters[i]; }
    FighterState& fighterMut(int i) { return mFighters[i]; }
    const std::vector<CrateBody>& crates() const { return mCrates; }
    const TumbleweedState& tumbleweed() const { return mTumbleweed; }
    const std::vector<BulletTracer>& tracers() const { return mTracers; }
    const std::vector<DustParticle>& particles() const { return mParticles; }
    const std::vector<CalloutText>& callouts() const { return mCallouts; }

    b2WorldId world() const { return mWorld; }

private:
    void createStaticArena();
    void createProps();
    void updatePlayer(const DuelInput& in, float dt);
    void updateAI(float dt);
    void updateParticles(float dt);
    float rand01();

    b2WorldId mWorld = b2_nullWorldId;
    b2BodyId mGroundBody = b2_nullBodyId;
    BoneColliderTag mWorldTag{ -1, BoneId::Pelvis, false, true };

    FighterState mFighters[2];
    std::vector<CrateBody> mCrates;
    TumbleweedState mTumbleweed;
    std::vector<BulletTracer> mTracers;
    std::vector<DustParticle> mParticles;
    std::vector<CalloutText> mCallouts;

    RoundState mRoundState = RoundState::Wait;
    SkinMode mSkinMode = SkinMode::OutlawSheriff;
    int mRoundNumber = 1;
    float mRoundTimer = 0.0f;
    float mWaitDuration = 1.9f;
    float mDrawElapsed = 0.0f;
    float mLastDrawTimeMs = 0.0f;
    std::string mBannerText = "STEADY...";
    bool mAiEnabled = true;

    kineti::AudioSystem* mAudio = nullptr;
    uint32_t mRng = 1881u;
};

int runSelfTests(kineti::AudioSystem* audio);

}  // namespace duel
