#include "game.h"
#include "audio/audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace duel {

namespace {

constexpr float kPi = 3.1415926535f;

enum CollisionBits : uint32_t {
    CAT_WORLD = 0x0001u,
    CAT_CRATE = 0x0002u,
    CAT_DEBRIS = 0x0004u,
    CAT_P1 = 0x0008u,
    CAT_P2 = 0x0010u,
};

}  // namespace

DuelGame::DuelGame() = default;
DuelGame::~DuelGame() { shutdown(); }

float DuelGame::rand01() {
    mRng = mRng * 1664525u + 1013904223u;
    return static_cast<float>((mRng >> 8) & 0x00FFFFFFu) / 16777216.0f;
}

void DuelGame::init(kineti::AudioSystem* audio, unsigned int seed) {
    shutdown();
    mAudio = audio;
    mRng = seed;
    mRoundNumber = 1;
    mFighters[0].wins = 0;
    mFighters[1].wins = 0;

    b2WorldDef wdef = b2DefaultWorldDef();
    wdef.gravity = b2Vec2{0.0f, -18.0f};
    wdef.enableSleep = false;
    mWorld = b2CreateWorld(&wdef);

    createStaticArena();
    createProps();
    startRound();
}

void DuelGame::shutdown() {
    if (b2World_IsValid(mWorld)) {
        mFighters[0].rig.destroy(mWorld);
        mFighters[1].rig.destroy(mWorld);
        mCrates.clear();
        mTumbleweed.body = b2_nullBodyId;
        mGroundBody = b2_nullBodyId;
        b2DestroyWorld(mWorld);
        mWorld = b2_nullWorldId;
    }
    mTracers.clear();
    mParticles.clear();
    mCallouts.clear();
}

void DuelGame::createStaticArena() {
    mWorldTag = BoneColliderTag{-1, BoneId::Pelvis, false, true};
    b2BodyDef bdef = b2DefaultBodyDef();
    bdef.type = b2_staticBody;
    bdef.position = b2Vec2{0.0f, 0.0f};
    mGroundBody = b2CreateBody(mWorld, &bdef);

    b2ShapeDef sdef = b2DefaultShapeDef();
    sdef.userData = &mWorldTag;
    sdef.friction = 0.85f;
    sdef.restitution = 0.1f;
    sdef.filter.categoryBits = CAT_WORLD;
    sdef.filter.maskBits = 0xFFFFFFFFu;

    // Ground slab centered at y = -0.5, top face at y = 0.0
    b2Polygon floorPoly = b2MakeOffsetBox(14.0f, 0.5f, b2Vec2{0.0f, -0.5f}, 0.0f);
    b2CreatePolygonShape(mGroundBody, &sdef, &floorPoly);

    // Side backstop walls
    b2Polygon leftWall = b2MakeOffsetBox(0.5f, 6.0f, b2Vec2{-kWorldHalfWidth - 0.5f, 5.5f}, 0.0f);
    b2Polygon rightWall = b2MakeOffsetBox(0.5f, 6.0f, b2Vec2{kWorldHalfWidth + 0.5f, 5.5f}, 0.0f);
    b2CreatePolygonShape(mGroundBody, &sdef, &leftWall);
    b2CreatePolygonShape(mGroundBody, &sdef, &rightWall);
}

void DuelGame::createProps() {
    for (auto& c : mCrates) {
        if (b2Body_IsValid(c.body)) {
            b2DestroyBody(c.body);
        }
    }
    mCrates.clear();

    const float crateXs[2] = {-2.15f, 2.15f};
    for (int i = 0; i < 2; ++i) {
        CrateBody crate;
        crate.halfW = 0.36f;
        crate.halfH = 0.36f;
        crate.pos = b2Vec2{crateXs[i], crate.halfH};
        crate.tag = BoneColliderTag{-1, BoneId::Pelvis, true, false};

        b2BodyDef bdef = b2DefaultBodyDef();
        bdef.type = b2_dynamicBody;
        bdef.position = crate.pos;
        bdef.linearDamping = 0.25f;
        bdef.angularDamping = 0.45f;
        crate.body = b2CreateBody(mWorld, &bdef);
        mCrates.push_back(crate);
    }
    for (auto& crate : mCrates) {
        b2ShapeDef sdef = b2DefaultShapeDef();
        sdef.userData = &crate.tag;
        sdef.density = 1.8f;
        sdef.friction = 0.72f;
        sdef.restitution = 0.08f;
        sdef.filter.categoryBits = CAT_CRATE;
        sdef.filter.maskBits = CAT_WORLD | CAT_CRATE | CAT_P1 | CAT_P2 | CAT_DEBRIS;
        b2Polygon box = b2MakeBox(crate.halfW, crate.halfH);
        crate.shape = b2CreatePolygonShape(crate.body, &sdef, &box);
    }

    if (b2Body_IsValid(mTumbleweed.body)) {
        b2DestroyBody(mTumbleweed.body);
    }
    mTumbleweed.radius = 0.34f;
    mTumbleweed.pos = b2Vec2{-8.6f, 0.36f};
    mTumbleweed.tag = BoneColliderTag{-1, BoneId::Pelvis, false, true};

    b2BodyDef tdef = b2DefaultBodyDef();
    tdef.type = b2_dynamicBody;
    tdef.position = mTumbleweed.pos;
    tdef.linearDamping = 0.05f;
    mTumbleweed.body = b2CreateBody(mWorld, &tdef);
    b2Body_SetLinearVelocity(mTumbleweed.body, b2Vec2{1.85f, 0.0f});

    b2ShapeDef tsdef = b2DefaultShapeDef();
    tsdef.userData = &mTumbleweed.tag;
    tsdef.density = 0.25f;
    tsdef.friction = 0.35f;
    tsdef.restitution = 0.48f;
    tsdef.filter.categoryBits = CAT_DEBRIS;
    tsdef.filter.maskBits = CAT_WORLD;  // Passes visually in foreground without tripping fighters
    b2Circle circle{b2Vec2{0.0f, 0.0f}, mTumbleweed.radius};
    mTumbleweed.shape = b2CreateCircleShape(mTumbleweed.body, &tsdef, &circle);
}

void DuelGame::startRound(float customWaitSeconds) {
    createProps();

    mFighters[0].rootPos = b2Vec2{-5.3f, kGroundY};
    mFighters[0].facing = 1.0f;
    mFighters[0].crouch01 = 0.0f;
    mFighters[0].aimAngleWorld = 0.0f;
    mFighters[0].walkPhase = 0.0f;
    mFighters[0].recoil = 0.0f;
    mFighters[0].hp = 100;
    mFighters[0].ammo = 6;
    mFighters[0].reloadTimer = 0.0f;
    mFighters[0].fireCooldown = 0.0f;
    mFighters[0].foulLockout = 0.0f;
    mFighters[0].hurtFlash = 0.0f;

    mFighters[1].rootPos = b2Vec2{5.3f, kGroundY};
    mFighters[1].facing = -1.0f;
    mFighters[1].crouch01 = 0.0f;
    mFighters[1].aimAngleWorld = kPi;
    mFighters[1].walkPhase = 0.0f;
    mFighters[1].recoil = 0.0f;
    mFighters[1].hp = 100;
    mFighters[1].ammo = 6;
    mFighters[1].reloadTimer = 0.0f;
    mFighters[1].fireCooldown = 0.0f;
    mFighters[1].foulLockout = 0.0f;
    mFighters[1].hurtFlash = 0.0f;
    mFighters[1].aiReactionTimer = 0.34f + rand01() * 0.22f;
    mFighters[1].aiFireDelay = 0.45f;
    mFighters[1].aiCrouchTimer = 0.0f;
    mFighters[1].aiStrafeDir = (rand01() > 0.5f) ? 1.0f : -1.0f;
    mFighters[1].aiStrafeTimer = 0.8f;

    mFighters[0].rig.create(mWorld, 0, mFighters[0].rootPos, mFighters[0].facing,
                            CAT_P1, CAT_WORLD | CAT_CRATE | CAT_P2);
    mFighters[1].rig.create(mWorld, 1, mFighters[1].rootPos, mFighters[1].facing,
                            CAT_P2, CAT_WORLD | CAT_CRATE | CAT_P1);

    mRoundState = RoundState::Wait;
    mRoundTimer = 0.0f;
    mDrawElapsed = 0.0f;
    mWaitDuration = (customWaitSeconds >= 0.0f) ? customWaitSeconds : (1.55f + rand01() * 0.85f);
    mBannerText = "HOLSTERS DOWN... WAIT";
    mTracers.clear();
    mParticles.clear();
    mCallouts.clear();
}

void DuelGame::forceDrawNow() {
    if (mRoundState == RoundState::Wait) {
        mRoundState = RoundState::Draw;
        mDrawElapsed = 0.0f;
        mBannerText = "DRAW!";
        if (mAudio) mAudio->playDrawBell();
    }
}

void DuelGame::cycleSkin() {
    int next = (static_cast<int>(mSkinMode) + 1) % static_cast<int>(SkinMode::Count);
    mSkinMode = static_cast<SkinMode>(next);
    mCallouts.push_back(CalloutText{
        b2Vec2{0.0f, 3.65f},
        std::string("SKIN: ") + skinModeName(mSkinMode),
        1.35f,
        0.4f, 0.92f, 1.0f
    });
}

void DuelGame::step(const DuelInput& input, float dt) {
    if (dt <= 0.0f) return;
    dt = std::min(dt, 0.05f);

    if (input.swapSkinPressed) {
        cycleSkin();
    }
    if (input.nextRoundPressed && mRoundState == RoundState::RoundOver) {
        ++mRoundNumber;
        startRound();
        return;
    }

    mRoundTimer += dt;
    if (mRoundState == RoundState::Wait && mRoundTimer >= mWaitDuration) {
        forceDrawNow();
    } else if (mRoundState == RoundState::Draw) {
        mDrawElapsed += dt;
        mLastDrawTimeMs = mDrawElapsed * 1000.0f;
    } else if (mRoundState == RoundState::RoundOver && mRoundTimer >= 2.6f) {
        ++mRoundNumber;
        startRound();
        return;
    }

    updatePlayer(input, dt);
    if (mAiEnabled) {
        updateAI(dt);
    } else if (!mFighters[1].rig.isRagdoll()) {
        PoseParams2D p2;
        p2.rootPos = mFighters[1].rootPos;
        p2.facing = mFighters[1].facing;
        p2.crouch01 = mFighters[1].crouch01;
        p2.aimAngleWorld = mFighters[1].aimAngleWorld;
        p2.walkPhase = mFighters[1].walkPhase;
        p2.recoil = mFighters[1].recoil;
        mFighters[1].rig.update(p2, dt);
    }

    // Wind nudge on tumbleweed so it rolls continuously across the saloon street
    if (b2Body_IsValid(mTumbleweed.body)) {
        b2Vec2 v = b2Body_GetLinearVelocity(mTumbleweed.body);
        if (v.x < 1.6f) {
            b2Body_ApplyForceToCenter(mTumbleweed.body, b2Vec2{1.2f, 0.0f}, true);
        }
        b2Vec2 tp = b2Body_GetPosition(mTumbleweed.body);
        if (tp.x > 9.4f) {
            b2Body_SetTransform(mTumbleweed.body, b2Vec2{-9.2f, 0.55f}, b2MakeRot(0.0f));
            b2Body_SetLinearVelocity(mTumbleweed.body, b2Vec2{2.0f, 0.0f});
        }
    }

    b2World_Step(mWorld, dt, 4);

    if (mFighters[0].rig.isRagdoll()) mFighters[0].rig.syncFromPhysics();
    if (mFighters[1].rig.isRagdoll()) mFighters[1].rig.syncFromPhysics();

    for (auto& c : mCrates) {
        if (!b2Body_IsValid(c.body)) continue;
        c.pos = b2Body_GetPosition(c.body);
        b2Rot r = b2Body_GetRotation(c.body);
        c.angle = std::atan2(r.s, r.c);
    }
    if (b2Body_IsValid(mTumbleweed.body)) {
        mTumbleweed.pos = b2Body_GetPosition(mTumbleweed.body);
        b2Rot r = b2Body_GetRotation(mTumbleweed.body);
        mTumbleweed.angle = std::atan2(r.s, r.c);
    }

    updateParticles(dt);
}

void DuelGame::updatePlayer(const DuelInput& in, float dt) {
    auto& f = mFighters[0];
    f.fireCooldown = std::max(0.0f, f.fireCooldown - dt);
    f.foulLockout = std::max(0.0f, f.foulLockout - dt);
    f.hurtFlash = std::max(0.0f, f.hurtFlash - dt);
    f.recoil = std::max(0.0f, f.recoil - dt * 4.5f);

    if (f.reloadTimer > 0.0f) {
        f.reloadTimer -= dt;
        if (f.reloadTimer <= 0.0f) {
            f.reloadTimer = 0.0f;
            f.ammo = f.maxAmmo;
        }
    }

    if (f.rig.isRagdoll()) return;

    const float targetCrouch = in.crouch ? 1.0f : 0.0f;
    f.crouch01 += (targetCrouch - f.crouch01) * std::min(1.0f, dt * 16.0f);

    const float moveSpeed = (in.crouch ? 1.8f : 3.2f);
    if (std::abs(in.moveX) > 0.05f) {
        f.rootPos.x = std::clamp(f.rootPos.x + in.moveX * moveSpeed * dt, -8.8f, -1.6f);
        f.walkPhase += std::abs(in.moveX) * dt * 10.0f;
    }

    b2Vec2 shoulder = f.rig.shoulderWorldPos();
    if (mRoundState == RoundState::Wait) {
        // Hand hovers near holster during WAIT...
        f.aimAngleWorld = -0.45f;
    } else {
        float dx = in.aimWorld.x - shoulder.x;
        float dy = in.aimWorld.y - shoulder.y;
        if (dx < 0.25f) dx = 0.25f;
        f.aimAngleWorld = std::atan2(dy, dx);
    }

    if (in.reloadPressed && f.ammo < f.maxAmmo && f.reloadTimer <= 0.0f) {
        f.reloadTimer = 0.85f;
        if (mAudio) mAudio->playReload();
        mCallouts.push_back(CalloutText{b2Vec2{f.rootPos.x, 2.25f}, "RELOAD", 0.7f, 0.8f, 0.85f, 1.0f});
    }

    PoseParams2D pose;
    pose.rootPos = f.rootPos;
    pose.facing = f.facing;
    pose.crouch01 = f.crouch01;
    pose.aimAngleWorld = f.aimAngleWorld;
    pose.walkPhase = f.walkPhase;
    pose.recoil = f.recoil;
    f.rig.update(pose, dt);

    if (in.firePressed) {
        fireShot(0, in.aimWorld, false);
    }
}

void DuelGame::updateAI(float dt) {
    auto& ai = mFighters[1];
    const auto& p1 = mFighters[0];

    ai.fireCooldown = std::max(0.0f, ai.fireCooldown - dt);
    ai.hurtFlash = std::max(0.0f, ai.hurtFlash - dt);
    ai.recoil = std::max(0.0f, ai.recoil - dt * 4.5f);
    if (ai.reloadTimer > 0.0f) {
        ai.reloadTimer -= dt;
        if (ai.reloadTimer <= 0.0f) {
            ai.reloadTimer = 0.0f;
            ai.ammo = ai.maxAmmo;
        }
    }
    if (ai.rig.isRagdoll()) return;

    if (mRoundState == RoundState::Wait) {
        ai.aimAngleWorld = kPi + 0.45f;
    } else if (mRoundState == RoundState::Draw && p1.hp > 0) {
        if (ai.aiReactionTimer > 0.0f) {
            ai.aiReactionTimer -= dt;
        } else {
            // Aim toward player torso/head with slight cowboy sway
            b2Vec2 shoulder = ai.rig.shoulderWorldPos();
            b2Vec2 target = p1.rig.bone(BoneId::Torso).worldPos;
            target.y += 0.12f + std::sin(mRoundTimer * 3.1f) * 0.22f;
            ai.aimAngleWorld = std::atan2(target.y - shoulder.y, target.x - shoulder.x);

            ai.aiStrafeTimer -= dt;
            if (ai.aiStrafeTimer <= 0.0f) {
                ai.aiStrafeDir = (rand01() > 0.5f) ? 1.0f : -1.0f;
                ai.aiStrafeTimer = 0.7f + rand01() * 0.7f;
            }
            ai.rootPos.x = std::clamp(ai.rootPos.x + ai.aiStrafeDir * 1.45f * dt, 1.8f, 8.7f);
            ai.walkPhase += dt * 5.2f;

            if (ai.aiCrouchTimer > 0.0f) {
                ai.aiCrouchTimer -= dt;
            }
            const float targetC = (ai.aiCrouchTimer > 0.0f) ? 1.0f : 0.0f;
            ai.crouch01 += (targetC - ai.crouch01) * std::min(1.0f, dt * 12.0f);

            ai.aiFireDelay -= dt;
            if (ai.aiFireDelay <= 0.0f && ai.fireCooldown <= 0.0f && ai.reloadTimer <= 0.0f) {
                if (ai.ammo <= 0) {
                    ai.reloadTimer = 0.95f;
                    if (mAudio) mAudio->playReload();
                } else {
                    fireShot(1, target, false);
                    ai.aiFireDelay = 0.52f + rand01() * 0.35f;
                    if (rand01() > 0.42f) {
                        ai.aiCrouchTimer = 0.42f;
                    }
                }
            }
        }
    }

    PoseParams2D pose;
    pose.rootPos = ai.rootPos;
    pose.facing = ai.facing;
    pose.crouch01 = ai.crouch01;
    pose.aimAngleWorld = ai.aimAngleWorld;
    pose.walkPhase = ai.walkPhase;
    pose.recoil = ai.recoil;
    ai.rig.update(pose, dt);
}

void DuelGame::fireShot(int shooterIdx, b2Vec2 aimTargetWorld, bool forceAllowDuringWait) {
    auto& shooter = mFighters[shooterIdx];
    if (shooter.rig.isRagdoll() || shooter.fireCooldown > 0.0f || shooter.reloadTimer > 0.0f) {
        return;
    }

    if (mRoundState == RoundState::Wait && !forceAllowDuringWait) {
        if (shooterIdx == 0 && shooter.foulLockout <= 0.0f) {
            shooter.foulLockout = 0.65f;
            mBannerText = "FOUL! TOO EARLY!";
            mCallouts.push_back(CalloutText{b2Vec2{shooter.rootPos.x, 2.3f}, "FOUL! WAIT FOR DRAW", 0.9f, 1.0f, 0.3f, 0.25f});
            if (mAudio) mAudio->playRicochet();
        }
        return;
    }
    if (shooter.foulLockout > 0.0f) return;

    if (shooter.ammo <= 0) {
        shooter.reloadTimer = 0.85f;
        if (mAudio) mAudio->playReload();
        return;
    }

    --shooter.ammo;
    shooter.fireCooldown = 0.26f;
    shooter.recoil = 1.0f;

    b2Vec2 origin = shooter.rig.muzzleWorldPos(shooter.facing, shooter.aimAngleWorld);
    b2Vec2 dir{aimTargetWorld.x - origin.x, aimTargetWorld.y - origin.y};
    float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    if (len < 1e-4f) {
        dir = b2Vec2{shooter.facing, 0.0f};
    } else {
        dir.x /= len;
        dir.y /= len;
    }
    shooter.aimAngleWorld = std::atan2(dir.y, dir.x);

    if (mAudio) mAudio->playRevolver();

    // Muzzle flash smoke particles
    for (int p = 0; p < 6; ++p) {
        float sp = 1.5f + rand01() * 2.5f;
        float spread = (rand01() - 0.5f) * 0.6f;
        mParticles.push_back(DustParticle{
            origin,
            b2Vec2{dir.x * sp + spread, dir.y * sp + 0.6f + rand01() * 0.8f},
            0.05f + rand01() * 0.05f,
            0.28f + rand01() * 0.22f,
            0.45f,
            0.95f, 0.86f, 0.68f
        });
    }

    b2QueryFilter qf = b2DefaultQueryFilter();
    qf.categoryBits = 0xFFFFFFFFu;
    qf.maskBits = CAT_WORLD | CAT_CRATE | ((shooterIdx == 0) ? CAT_P2 : CAT_P1);

    const float rayDist = 26.0f;
    b2Vec2 rayEnd{origin.x + dir.x * rayDist, origin.y + dir.y * rayDist};
    b2RayResult hit = b2World_CastRayClosest(mWorld, origin, b2Vec2{dir.x * rayDist, dir.y * rayDist}, qf);

    bool hitFlesh = false;
    bool headshot = false;
    if (hit.hit && b2Shape_IsValid(hit.shapeId)) {
        rayEnd = hit.point;
        auto* tag = static_cast<BoneColliderTag*>(b2Shape_GetUserData(hit.shapeId));
        if (tag && tag->isCrate) {
            b2BodyId cb = b2Shape_GetBody(hit.shapeId);
            b2Body_ApplyLinearImpulse(cb, b2Vec2{dir.x * 4.5f, 1.4f}, hit.point, true);
            if (mAudio) mAudio->playRicochet();
            for (int p = 0; p < 5; ++p) {
                mParticles.push_back(DustParticle{
                    hit.point,
                    b2Vec2{-dir.x * (1.5f + rand01() * 2.0f), 1.2f + rand01() * 2.0f},
                    0.045f, 0.35f, 0.35f, 0.78f, 0.54f, 0.28f
                });
            }
        } else if (tag && !tag->isWorld && tag->fighterIndex >= 0 && tag->fighterIndex < 2 && tag->fighterIndex != shooterIdx) {
            auto& victim = mFighters[tag->fighterIndex];
            if (tag->bone == BoneId::Hat && !victim.rig.isHatDetached()) {
                victim.rig.detachHat(b2Vec2{dir.x * 2.4f, 3.6f}, (dir.x >= 0.0f ? -4.2f : 4.2f));
                if (mAudio) mAudio->playRicochet();
                mCallouts.push_back(CalloutText{hit.point, "HAT SHOT!", 1.0f, 1.0f, 0.9f, 0.3f});
            } else {
                hitFlesh = true;
                int dmg = 28;
                const char* label = "HIT -28";
                if (tag->bone == BoneId::Head) {
                    dmg = 100;
                    headshot = true;
                    label = "HEADSHOT!";
                } else if (tag->bone == BoneId::Torso) {
                    dmg = 45;
                    label = "CHEST -45";
                }
                victim.hp = std::max(0, victim.hp - dmg);
                victim.hurtFlash = 0.25f;
                if (mAudio) mAudio->playHit(headshot);
                mCallouts.push_back(CalloutText{
                    b2Vec2{hit.point.x, hit.point.y + 0.25f},
                    label, 1.1f,
                    headshot ? 1.0f : 1.0f, headshot ? 0.28f : 0.65f, 0.22f
                });

                for (int p = 0; p < 7; ++p) {
                    mParticles.push_back(DustParticle{
                        hit.point,
                        b2Vec2{dir.x * (1.2f + rand01() * 2.5f), (rand01() - 0.2f) * 3.0f},
                        0.05f, 0.32f, 0.32f, 0.92f, 0.18f, 0.16f
                    });
                }

                if (victim.hp <= 0 && !victim.rig.isRagdoll()) {
                    victim.rig.goRagdoll(mWorld, tag->bone, b2Vec2{dir.x * (headshot ? 9.5f : 6.5f), 2.4f});
                    if (mAudio) mAudio->playRagdollImpact();
                    if (mRoundState != RoundState::RoundOver) {
                        mRoundState = RoundState::RoundOver;
                        mRoundTimer = 0.0f;
                        shooter.wins++;
                        mBannerText = (shooterIdx == 0) ? "PLAYER WINS THE DUEL!" : "BANDIT WINS THE DUEL!";
                    }
                }
            }
        } else {
            if (mAudio) mAudio->playRicochet();
            for (int p = 0; p < 4; ++p) {
                mParticles.push_back(DustParticle{
                    hit.point,
                    b2Vec2{-dir.x * (1.0f + rand01() * 2.0f), 1.0f + rand01() * 1.8f},
                    0.04f, 0.25f, 0.25f, 1.0f, 0.85f, 0.35f
                });
            }
        }
    }

    mTracers.push_back(BulletTracer{origin, rayEnd, 0.16f, 0.16f, hitFlesh, headshot});
}

void DuelGame::updateParticles(float dt) {
    for (auto& t : mTracers) t.ttl -= dt;
    mTracers.erase(std::remove_if(mTracers.begin(), mTracers.end(),
                                  [](const BulletTracer& t) { return t.ttl <= 0.0f; }),
                   mTracers.end());

    for (auto& p : mParticles) {
        p.ttl -= dt;
        p.pos.x += p.vel.x * dt;
        p.pos.y += p.vel.y * dt;
        p.vel.y -= 6.0f * dt;
    }
    mParticles.erase(std::remove_if(mParticles.begin(), mParticles.end(),
                                    [](const DustParticle& p) { return p.ttl <= 0.0f; }),
                     mParticles.end());

    for (auto& c : mCallouts) {
        c.ttl -= dt;
        c.pos.y += 0.55f * dt;
    }
    mCallouts.erase(std::remove_if(mCallouts.begin(), mCallouts.end(),
                                   [](const CalloutText& c) { return c.ttl <= 0.0f; }),
                    mCallouts.end());
}

int runSelfTests(kineti::AudioSystem* audio) {
    int passed = 0;
    const int total = 5;
    auto check = [&](bool cond, const char* name) {
        if (cond) {
            std::printf("[duel-selftest] PASS: %s\n", name);
            ++passed;
        } else {
            std::printf("[duel-selftest] FAIL: %s\n", name);
        }
    };

    // 1. Standoff WAIT -> DRAW + early foul lockout
    {
        DuelGame g;
        g.init(audio, 42u);
        g.setAiEnabled(false);
        g.startRound(1.0f);
        DuelInput early;
        early.firePressed = true;
        g.step(early, 1.0f / 60.0f);
        const bool foulBlocked = (g.roundState() == RoundState::Wait &&
                                  g.fighter(0).foulLockout > 0.4f &&
                                  g.fighter(0).ammo == 6);
        DuelInput idle;
        for (int i = 0; i < 65; ++i) g.step(idle, 1.0f / 60.0f);
        const bool drew = (g.roundState() == RoundState::Draw);
        check(foulBlocked && drew, "standoff_wait_foul_and_draw");
    }

    // 2. Raycast bone damage (Torso = 45, Head = 100)
    {
        DuelGame g;
        g.init(audio, 43u);
        g.setAiEnabled(false);
        g.startRound(0.0f);
        g.step(DuelInput{}, 1.0f / 60.0f);  // enters Draw
        b2Vec2 torso = g.fighter(1).rig.bone(BoneId::Torso).worldPos;
        g.fireShot(0, b2Vec2{torso.x, torso.y - 0.08f}, false);
        const bool torsoHit = (g.fighter(1).hp == 55);
        g.fighterMut(0).fireCooldown = 0.0f;
        b2Vec2 head = g.fighter(1).rig.bone(BoneId::Head).worldPos;
        g.fireShot(0, head, false);
        const bool headKill = (g.fighter(1).hp == 0 && g.fighter(1).rig.isRagdoll());
        check(torsoHit && headKill, "raycast_bone_damage_torso_and_head");
    }

    // 3. Crouch dodge & detachable dynamic hat
    {
        DuelGame g;
        g.init(audio, 44u);
        g.setAiEnabled(false);
        g.startRound(0.0f);
        g.step(DuelInput{}, 1.0f / 60.0f);
        const float standingHeadY = g.fighter(0).rig.headWorldY();
        DuelInput crouch;
        crouch.crouch = true;
        for (int i = 0; i < 20; ++i) g.step(crouch, 1.0f / 60.0f);
        const float crouchedHeadY = g.fighter(0).rig.headWorldY();

        b2Vec2 hatPos = g.fighter(1).rig.bone(BoneId::Hat).worldPos;
        g.fireShot(0, b2Vec2{hatPos.x, hatPos.y + 0.03f}, false);
        for (int i = 0; i < 15; ++i) g.step(DuelInput{}, 1.0f / 60.0f);
        const bool hatPopped = (g.fighter(1).rig.isHatDetached() &&
                                g.fighter(1).hp == 100 &&
                                g.fighter(1).rig.bone(BoneId::Hat).worldPos.y > hatPos.y);
        check((standingHeadY - crouchedHeadY) > 0.35f && hatPopped,
              "crouch_lowers_head_and_hat_detaches");
    }

    // 4. Box2D 3.0 articulated revolute-joint ragdoll settles to ground
    {
        DuelGame g;
        g.init(audio, 45u);
        g.setAiEnabled(false);
        g.startRound(0.0f);
        g.step(DuelInput{}, 1.0f / 60.0f);
        b2Vec2 head = g.fighter(1).rig.bone(BoneId::Head).worldPos;
        g.fireShot(0, head, false);
        for (int i = 0; i < 90; ++i) g.step(DuelInput{}, 1.0f / 60.0f);
        const b2Vec2 pelvis = g.fighter(1).rig.bone(BoneId::Pelvis).worldPos;
        const bool settled = g.fighter(1).rig.isRagdoll() &&
                             std::isfinite(pelvis.x) && std::isfinite(pelvis.y) &&
                             pelvis.y > -0.1f && pelvis.y < 0.7f;
        check(settled, "ragdoll_revolute_joints_settle_on_floor");
    }

    // 5. Live skin swap leaves Box2D bone transforms untouched
    {
        DuelGame g;
        g.init(audio, 46u);
        g.setAiEnabled(false);
        g.startRound(0.0f);
        g.step(DuelInput{}, 1.0f / 60.0f);
        const b2Vec2 beforeHead = g.fighter(1).rig.bone(BoneId::Head).worldPos;
        const float beforeAngle = g.fighter(1).rig.bone(BoneId::Torso).worldAngle;
        DuelInput swap;
        swap.swapSkinPressed = true;
        g.step(swap, 1.0f / 60.0f);  // -> MechaGunslinger
        const bool changedMode = (g.skinMode() == SkinMode::MechaGunslinger);
        g.step(swap, 1.0f / 60.0f);  // -> NoneBareBones
        const bool bareMode = (g.skinMode() == SkinMode::NoneBareBones);
        const b2Vec2 afterHead = g.fighter(1).rig.bone(BoneId::Head).worldPos;
        const float afterAngle = g.fighter(1).rig.bone(BoneId::Torso).worldAngle;
        const bool sameBones = (std::abs(beforeHead.x - afterHead.x) < 1e-4f &&
                                std::abs(beforeHead.y - afterHead.y) < 1e-4f &&
                                std::abs(beforeAngle - afterAngle) < 1e-4f);
        check(changedMode && bareMode && sameBones, "live_skin_swap_decoupled_from_box2d_bones");
    }

    std::printf("[duel-selftest] %d/%d passed\n", passed, total);
    return (passed == total) ? 0 : 1;
}

}  // namespace duel
