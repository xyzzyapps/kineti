#include "game.h"

#include <spdlog/spdlog.h>
#include <algorithm>
#include <cmath>

namespace hades {

namespace {
constexpr float kPi = 3.14159265359f;

JPH::Vec3 isoScreenUp() {
    return JPH::Vec3(-1.0f, 0.0f, -1.0f).Normalized();
}

JPH::Vec3 isoScreenRight() {
    return JPH::Vec3(1.0f, 0.0f, -1.0f).Normalized();
}
}  // namespace

Game::~Game() { shutdown(); }

bool Game::init(const std::string& rigPath, AudioSystem* audio) {
    shutdown();
    mAudio = audio;
    if (!mPhysics.init()) return false;
    if (!mRigAssets.loadFromFile(rigPath)) return false;

    buildCourtyard();

    mPlayerCtrl = std::make_unique<CharacterController>(&mPhysics);
    mPlayerCtrl->init(JPH::Vec3(0.0f, kFootOffset, 5.5f), 0.34f, 0.55f);
    mPlayerYaw = kPi;  // face toward (0,0,0) Skelly dummy

    mPlayerRig = std::make_unique<RigInstance>();
    mPlayerRig->create(&mPhysics, &mRigAssets, 99u, JPH::Vec3(0.0f, 0.0f, 5.5f), mPlayerYaw,
                       BodyTagKind::PlayerCollider, Layers::PLAYER);

    mPlayerHP = mPlayerMaxHP = 100.0f;
    mInvulnTimer = mDashTimer = mDashCooldown = 0.0f;
    mComboStep = 0;
    mComboResetTimer = mAttackLockTimer = mNovaCooldown = mCastCooldown = 0.0f;
    mTotalHits = 0;
    mTotalDamage = 0.0f;
    mDpsHistory.clear();
    mSparringMode = false;
    mTime = 0.0f;
    mStatusBanner = "Skelly Training Dummy Ready";

    spawnActors();
    return true;
}

void Game::shutdown() {
    mEnemies.clear();
    mPlayerRig.reset();
    for (auto& c : mCasts) mPhysics.removeBody(c.bodyID);
    mCasts.clear();
    for (auto& b : mArenaBoxes) mPhysics.removeBody(b.bodyID);
    mArenaBoxes.clear();
    mSlashes.clear();
    mGhosts.clear();
    mPlayerCtrl.reset();
    mPhysics.shutdown();
}

void Game::buildCourtyard() {
    auto addBox = [&](const JPH::Vec3& p, const JPH::Vec3& he, const JPH::Vec3& col, bool dyn, bool wf) {
        ArenaBox b;
        b.halfExtents = he;
        b.color = col;
        b.dynamic = dyn;
        b.wireframe = wf;
        b.bodyID = dyn ? mPhysics.createDynamicBox(p, he, 8.0f, JPH::Vec3::sZero(), packUserData(BodyTagKind::DynamicProp))
                       : mPhysics.createStaticBox(p, he, packUserData(BodyTagKind::World));
        mArenaBoxes.push_back(b);
    };

    // Floor slab (surface Y = 0)
    addBox(JPH::Vec3(0, -0.5f, 0), JPH::Vec3(16.0f, 0.5f, 16.0f), JPH::Vec3(0.17f, 0.16f, 0.21f), false, false);
    // Low underworld courtyard parapet walls
    addBox(JPH::Vec3(0, 0.7f, -15.5f), JPH::Vec3(16.0f, 0.7f, 0.5f), JPH::Vec3(0.45f, 0.20f, 0.28f), false, false);
    addBox(JPH::Vec3(0, 0.7f,  15.5f), JPH::Vec3(16.0f, 0.7f, 0.5f), JPH::Vec3(0.45f, 0.20f, 0.28f), false, false);
    addBox(JPH::Vec3(-15.5f, 0.7f, 0), JPH::Vec3(0.5f, 0.7f, 16.0f), JPH::Vec3(0.45f, 0.20f, 0.28f), false, false);
    addBox(JPH::Vec3( 15.5f, 0.7f, 0), JPH::Vec3(0.5f, 0.7f, 16.0f), JPH::Vec3(0.45f, 0.20f, 0.28f), false, false);
    // Corner training pillars
    addBox(JPH::Vec3(-6.0f, 1.3f, -6.0f), JPH::Vec3(0.7f, 1.3f, 0.7f), JPH::Vec3(0.55f, 0.38f, 0.25f), false, false);
    addBox(JPH::Vec3( 6.0f, 1.3f, -6.0f), JPH::Vec3(0.7f, 1.3f, 0.7f), JPH::Vec3(0.55f, 0.38f, 0.25f), false, false);
    addBox(JPH::Vec3(-6.0f, 1.3f,  6.0f), JPH::Vec3(0.7f, 1.3f, 0.7f), JPH::Vec3(0.55f, 0.38f, 0.25f), false, false);
    addBox(JPH::Vec3( 6.0f, 1.3f,  6.0f), JPH::Vec3(0.7f, 1.3f, 0.7f), JPH::Vec3(0.55f, 0.38f, 0.25f), false, false);
    // Dynamic practice urns
    addBox(JPH::Vec3( 2.8f, 0.5f, -2.5f), JPH::Vec3(0.35f, 0.5f, 0.35f), JPH::Vec3(0.85f, 0.65f, 0.25f), true, false);
    addBox(JPH::Vec3(-3.2f, 0.5f,  2.2f), JPH::Vec3(0.35f, 0.5f, 0.35f), JPH::Vec3(0.85f, 0.65f, 0.25f), true, false);
}

void Game::spawnActors() {
    mEnemies.clear();
    struct Spec { JPH::Vec3 pos; bool dummy; float hp; };
    Spec specs[3] = {
        {JPH::Vec3( 0.0f, 0.0f,  0.0f), true,  250.0f},  // Skelly training dummy
        {JPH::Vec3(-4.2f, 0.0f, -3.5f), false, 110.0f},  // Shade 1
        {JPH::Vec3( 4.2f, 0.0f, -3.5f), false, 110.0f},  // Shade 2
    };
    for (size_t i = 0; i < 3; ++i) {
        auto e = std::make_unique<TrainingEnemy>();
        e->isDummy = specs[i].dummy;
        e->hp = e->maxHp = specs[i].hp;
        e->anchorPos = specs[i].pos;
        e->strafeDir = (i % 2 == 0) ? 1.0f : -1.0f;
        e->mover = std::make_unique<CharacterController>(&mPhysics);
        e->mover->init(specs[i].pos + JPH::Vec3(0.0f, kFootOffset, 0.0f), 0.35f, 0.55f);
        e->rig = std::make_unique<RigInstance>();
        e->rig->create(&mPhysics, &mRigAssets, (uint32_t)i, specs[i].pos, e->yaw,
                       BodyTagKind::EnemyCollider, Layers::ENEMY_COLLIDER);
        mEnemies.push_back(std::move(e));
    }
}

void Game::respawnTrainingCourtyard() {
    mTotalHits = 0;
    mTotalDamage = 0.0f;
    mDpsHistory.clear();
    mPlayerHP = mPlayerMaxHP;
    spawnActors();
    mStatusBanner = "Courtyard Reset";
}

void Game::toggleSparringMode() {
    mSparringMode = !mSparringMode;
    mStatusBanner = mSparringMode ? "Sparring Shades: ACTIVE COMBAT" : "Training Mode: Passive Targets";
}

void Game::setAimDirection(const JPH::Vec3& dirXZ) {
    JPH::Vec3 d(dirXZ.GetX(), 0.0f, dirXZ.GetZ());
    if (d.LengthSq() > 1e-6f) {
        d = d.Normalized();
        mPlayerYaw = std::atan2(d.GetX(), d.GetZ());
    }
}

JPH::Mat44 Game::viewMatrix() const {
    JPH::Vec3 target = playerPosition() + JPH::Vec3(0.0f, 0.5f, 0.0f);
    JPH::Vec3 eye = target + JPH::Vec3(9.5f, 11.5f, 9.5f);
    JPH::Vec3 fwd = (target - eye).Normalized();
    JPH::Vec3 right = fwd.Cross(JPH::Vec3::sAxisY()).Normalized();
    JPH::Vec3 up = right.Cross(fwd).Normalized();
    return JPH::Mat44(
        JPH::Vec4(right.GetX(), up.GetX(), -fwd.GetX(), 0.0f),
        JPH::Vec4(right.GetY(), up.GetY(), -fwd.GetY(), 0.0f),
        JPH::Vec4(right.GetZ(), up.GetZ(), -fwd.GetZ(), 0.0f),
        JPH::Vec4(-right.Dot(eye), -up.Dot(eye), fwd.Dot(eye), 1.0f));
}

JPH::Mat44 Game::projectionMatrix(float aspect) const {
    constexpr float kFovY = 38.0f * (kPi / 180.0f);
    constexpr float kNear = 0.5f;
    constexpr float kFar = 120.0f;
    float f = 1.0f / std::tan(kFovY * 0.5f);
    float nf = 1.0f / (kNear - kFar);
    return JPH::Mat44(
        JPH::Vec4(f / std::max(0.1f, aspect), 0.0f, 0.0f, 0.0f),
        JPH::Vec4(0.0f, f, 0.0f, 0.0f),
        JPH::Vec4(0.0f, 0.0f, (kFar + kNear) * nf, -1.0f),
        JPH::Vec4(0.0f, 0.0f, (2.0f * kFar * kNear) * nf, 0.0f));
}

JPH::Vec3 Game::screenToWorldPlane(float normX, float normY, float aspect, float planeY) const {
    JPH::Mat44 invVP = (projectionMatrix(aspect) * viewMatrix()).Inversed();
    float ndcX = normX * 2.0f - 1.0f;
    float ndcY = 1.0f - normY * 2.0f;
    JPH::Vec4 pNear = invVP * JPH::Vec4(ndcX, ndcY, -1.0f, 1.0f);
    JPH::Vec4 pFar  = invVP * JPH::Vec4(ndcX, ndcY,  1.0f, 1.0f);
    JPH::Vec3 a = JPH::Vec3(pNear.GetX(), pNear.GetY(), pNear.GetZ()) / pNear.GetW();
    JPH::Vec3 b = JPH::Vec3(pFar.GetX(), pFar.GetY(), pFar.GetZ()) / pFar.GetW();
    JPH::Vec3 ray = b - a;
    if (std::fabs(ray.GetY()) < 1e-5f) return playerPosition() + JPH::Vec3(std::sin(mPlayerYaw), 0, std::cos(mPlayerYaw));
    float t = (planeY - a.GetY()) / ray.GetY();
    return a + ray * t;
}

float Game::rollingDPS() const {
    float sum = 0.0f;
    for (const auto& s : mDpsHistory) sum += s.amount;
    float window = std::clamp(mTime, 0.5f, 4.0f);
    return sum / window;
}

void Game::applyHitToEnemy(size_t idx, float dmg, float impulseMag, const JPH::Vec3& hitDir,
                           JPH::BodyID hitBody, const JPH::Vec3& hitPoint) {
    if (idx >= mEnemies.size()) return;
    auto& e = mEnemies[idx];

    mTotalHits++;
    mTotalDamage += dmg;
    mDpsHistory.push_back({mTime, dmg});

    int ci = e->rig->findColliderIndex(hitBody);
    if (ci < 0 && !e->rig->bodyIDs().empty()) {
        // Choose torso/middle collider if not directly picked
        ci = (int)(e->rig->bodyIDs().size() / 2);
        hitBody = e->rig->bodyIDs()[(size_t)ci];
    }
    if (ci >= 0) e->rig->flashCollider((size_t)ci, 0.18f);

    if (e->rig->mode() == RigInstance::Mode::Ragdoll) {
        e->rig->enterRagdoll(hitBody, hitDir * impulseMag, hitPoint);
        if (mAudio) mAudio->playHit(false);
        return;
    }

    e->windingUp = false;
    e->hp = std::max(0.0f, e->hp - dmg);
    if (mAudio) mAudio->playHit(dmg >= 45.0f);

    if (e->hp <= 0.0f) {
        e->respawnTimer = 1.8f;
        e->rig->enterRagdoll(hitBody, hitDir * impulseMag + JPH::Vec3(0.0f, impulseMag * 0.35f, 0.0f), hitPoint);
        if (mAudio) mAudio->playRagdollImpact();
        mStatusBanner = (e->isDummy ? "Skelly KO -> Ragdoll (" : "Shade Vanquished (") +
                        std::to_string((int)dmg) + " dmg)";
    } else {
        mStatusBanner = (e->isDummy ? "Skelly -" : "Shade -") + std::to_string((int)dmg) + " HP";
    }
}

void Game::performCleave() {
    mComboStep = (mComboResetTimer > 0.0f) ? ((mComboStep % 3) + 1) : 1;
    mComboResetTimer = 0.70f;
    mAttackLockTimer = (mComboStep == 3) ? 0.34f : 0.21f;

    const float halfAngles[4] = {0.0f, 0.85f, 1.00f, 1.32f};
    const float baseDmg[4] = {0.0f, 24.0f, 32.0f, 52.0f};
    const JPH::Vec3 colors[4] = {
        JPH::Vec3(1, 1, 1),
        JPH::Vec3(0.25f, 0.95f, 1.0f),
        JPH::Vec3(1.0f, 0.78f, 0.2f),
        JPH::Vec3(1.0f, 0.30f, 0.25f),
    };

    const bool isDashStrike = (mDashTimer > 0.0f || mInvulnTimer > 0.08f);
    const float dmg = baseDmg[mComboStep] * (isDashStrike ? 1.5f : 1.0f);
    const float reach = (mComboStep == 3) ? 3.1f : 2.75f;
    const float minCos = std::cos(halfAngles[mComboStep]);
    JPH::Vec3 fwd(std::sin(mPlayerYaw), 0.0f, std::cos(mPlayerYaw));
    JPH::Vec3 pPos = mPlayerCtrl->position();

    SlashArcVFX vfx;
    vfx.origin = JPH::Vec3(pPos.GetX(), 0.78f, pPos.GetZ());
    vfx.dir = fwd;
    vfx.innerR = 0.55f;
    vfx.outerR = reach;
    vfx.halfAngleRad = halfAngles[mComboStep];
    vfx.color = colors[mComboStep];
    vfx.lifetime = 0.20f;
    mSlashes.push_back(vfx);

    if (mAudio) mAudio->playSlash(mComboStep);

    for (size_t i = 0; i < mEnemies.size(); ++i) {
        auto& e = mEnemies[i];
        JPH::Vec3 ePos = e->rig->hipWorldPosition();
        JPH::Vec3 toE = ePos - pPos;
        toE.SetY(0.0f);
        float d = toE.Length();
        if (d > reach + 0.55f) continue;
        JPH::Vec3 dirE = (d > 1e-4f) ? (toE / d) : fwd;
        if (d < 1.1f || dirE.Dot(fwd) >= minCos) {
            float imp = (mComboStep == 3) ? 260.0f : 140.0f;
            JPH::BodyID bid = e->rig->bodyIDs().empty() ? JPH::BodyID() : e->rig->bodyIDs()[0];
            applyHitToEnemy(i, dmg, imp, dirE, bid, ePos);
        }
    }
}

void Game::performNova() {
    mNovaCooldown = 0.90f;
    mAttackLockTimer = 0.28f;
    JPH::Vec3 pPos = mPlayerCtrl->position();
    constexpr float kRadius = 3.85f;

    SlashArcVFX vfx;
    vfx.origin = JPH::Vec3(pPos.GetX(), 0.22f, pPos.GetZ());
    vfx.outerR = kRadius;
    vfx.color = JPH::Vec3(0.95f, 0.35f, 1.0f);
    vfx.lifetime = 0.32f;
    vfx.isCircle = true;
    mSlashes.push_back(vfx);

    if (mAudio) mAudio->playNova();

    for (size_t i = 0; i < mEnemies.size(); ++i) {
        JPH::Vec3 ePos = mEnemies[i]->rig->hipWorldPosition();
        JPH::Vec3 d = ePos - pPos;
        d.SetY(0.0f);
        float len = d.Length();
        if (len <= kRadius + 0.45f) {
            JPH::Vec3 pushDir = (len > 1e-4f) ? (d / len) : JPH::Vec3::sAxisZ();
            JPH::BodyID bid = mEnemies[i]->rig->bodyIDs().empty() ? JPH::BodyID() : mEnemies[i]->rig->bodyIDs()[0];
            applyHitToEnemy(i, 42.0f, 280.0f, pushDir, bid, ePos);
        }
    }
}

void Game::performCast() {
    mCastCooldown = 0.55f;
    JPH::Vec3 fwd(std::sin(mPlayerYaw), 0.0f, std::cos(mPlayerYaw));
    JPH::Vec3 origin = mPlayerCtrl->position() + JPH::Vec3(0.0f, 0.15f, 0.0f) + fwd * 0.75f;
    Bloodstone b;
    b.bodyID = mPhysics.createProjectileSphere(origin, 0.18f, 1.8f, fwd * 28.0f,
                                               packUserData(BodyTagKind::Projectile));
    mCasts.push_back(b);
    if (mAudio) mAudio->playProjectile();
}

void Game::processContacts() {
    auto evs = mPhysics.drainContacts();
    for (const auto& ev : evs) {
        BodyTagKind ka = unpackKind(ev.userDataA);
        BodyTagKind kb = unpackKind(ev.userDataB);
        JPH::BodyID projBody, otherBody;
        uint64_t otherUD = 0;
        if (ka == BodyTagKind::Projectile) {
            projBody = ev.bodyA; otherBody = ev.bodyB; otherUD = ev.userDataB;
        } else if (kb == BodyTagKind::Projectile) {
            projBody = ev.bodyB; otherBody = ev.bodyA; otherUD = ev.userDataA;
        } else {
            continue;
        }
        // Ignore hitting own player collider!
        if (unpackKind(otherUD) == BodyTagKind::PlayerCollider) continue;

        for (auto& c : mCasts) {
            if (c.bodyID == projBody && c.age < c.lifetime) {
                JPH::Vec3 ppos; JPH::Quat prot;
                mPhysics.getBodyTransform(projBody, ppos, prot);
                if (unpackKind(otherUD) == BodyTagKind::EnemyCollider) {
                    size_t idx = (size_t)unpackEntityIndex(otherUD);
                    JPH::Vec3 dir = (ev.position - ppos).NormalizedOr(-ev.normal);
                    dir.SetY(0.0f);
                    dir = dir.NormalizedOr(JPH::Vec3::sAxisZ());
                    applyHitToEnemy(idx, c.damage, c.knockback, dir, otherBody, ev.position);
                } else if (unpackKind(otherUD) == BodyTagKind::DynamicProp) {
                    mPhysics.addImpulse(otherBody, -ev.normal * 110.0f, ev.position);
                }
                c.age = c.lifetime;
                break;
            }
        }
    }
}

void Game::updateEnemies(float dt) {
    JPH::Vec3 pPos = mPlayerCtrl->position();

    for (size_t i = 0; i < mEnemies.size(); ++i) {
        auto& e = mEnemies[i];
        if (e->hp <= 0.0f) {
            e->respawnTimer -= dt;
            if (e->respawnTimer <= 0.0f) {
                e->hp = e->maxHp;
                e->mover->setPosition(e->anchorPos + JPH::Vec3(0.0f, kFootOffset, 0.0f));
                e->rig->startBlendToAnimated(e->anchorPos, e->yaw, 0.50f);
                mStatusBanner = e->isDummy ? "Skelly Reassembled (ozz Blend)" : "Shade Respawned";
            } else {
                e->rig->update(dt, 0.0f, e->mover->position() - JPH::Vec3(0, kFootOffset, 0), e->yaw);
                continue;
            }
        }

        if (e->rig->mode() == RigInstance::Mode::Blend) {
            e->rig->update(dt, 0.3f, e->mover->position() - JPH::Vec3(0, kFootOffset, 0), e->yaw);
            continue;
        }

        e->patrolTimer += dt;
        e->attackCooldown = std::max(0.0f, e->attackCooldown - dt);

        MoveInput mv{};
        float speed = 0.0f;
        JPH::Vec3 pos = e->mover->position();
        JPH::Vec3 toP = pPos - pos;
        toP.SetY(0.0f);
        float dist = toP.Length();
        JPH::Vec3 dirP = toP.NormalizedOr(JPH::Vec3::sAxisZ());

        if (e->isDummy) {
            // Skelly slowly faces player from courtyard center
            e->yaw = std::atan2(dirP.GetX(), dirP.GetZ());
        } else if (mSparringMode) {
            e->yaw = std::atan2(dirP.GetX(), dirP.GetZ());
            if (e->windingUp) {
                e->windupTimer -= dt;
                if (e->windupTimer <= 0.0f) {
                    e->windingUp = false;
                    e->attackCooldown = 1.35f;
                    if (dist <= 2.7f && mInvulnTimer <= 0.0f) {
                        mPlayerHP = std::max(0.0f, mPlayerHP - 12.0f);
                        mStatusBanner = "Shade Strike! (-12 HP)";
                        if (mAudio) mAudio->playPlayerHurt();
                        if (mPlayerHP <= 0.0f) {
                            mPlayerHP = mPlayerMaxHP;
                            mStatusBanner = "Revived in Courtyard";
                        }
                    } else if (dist <= 2.7f) {
                        mStatusBanner = "DASH DODGED!";
                    }
                }
            } else if (dist <= 2.3f && e->attackCooldown <= 0.0f) {
                e->windingUp = true;
                e->windupTimer = 0.60f;
            } else {
                if (e->patrolTimer >= 1.4f) { e->patrolTimer = 0.0f; e->strafeDir = -e->strafeDir; }
                mv.forward = 0.9f;
                mv.strafe = 0.45f * e->strafeDir;
                speed = 4.6f;
            }
        } else {
            // Training patrol back & forth around anchor
            e->windingUp = false;
            JPH::Vec3 target = e->anchorPos + JPH::Vec3(e->strafeDir * 2.5f, 0.0f, std::sin(mTime + (float)i) * 1.5f);
            JPH::Vec3 toT = target - pos;
            toT.SetY(0.0f);
            if (toT.Length() < 0.8f || e->patrolTimer > 2.4f) {
                e->patrolTimer = 0.0f;
                e->strafeDir = -e->strafeDir;
            }
            dirP = toT.NormalizedOr(JPH::Vec3::sAxisZ());
            e->yaw = std::atan2(dirP.GetX(), dirP.GetZ());
            mv.forward = 1.0f;
            speed = 2.8f;
        }

        e->mover->step(mv, dirP, dirP.Cross(JPH::Vec3::sAxisY()), dt, speed, 5.0f, false, &e->rig->bodyIDs());
        float hSpd = JPH::Vec3(e->mover->velocity().GetX(), 0.0f, e->mover->velocity().GetZ()).Length();
        float animScale = (hSpd > 0.25f) ? std::clamp(hSpd / 2.2f, 0.6f, 2.0f) : 0.25f;
        e->rig->update(dt, animScale, e->mover->position() - JPH::Vec3(0.0f, kFootOffset, 0.0f), e->yaw);
    }
}

void Game::fixedUpdate(float dt, const HadesInput& in) {
    mTime += dt;
    while (!mDpsHistory.empty() && (mTime - mDpsHistory.front().time) > 4.0f) {
        mDpsHistory.pop_front();
    }

    mInvulnTimer = std::max(0.0f, mInvulnTimer - dt);
    mDashCooldown = std::max(0.0f, mDashCooldown - dt);
    mComboResetTimer = std::max(0.0f, mComboResetTimer - dt);
    mAttackLockTimer = std::max(0.0f, mAttackLockTimer - dt);
    mNovaCooldown = std::max(0.0f, mNovaCooldown - dt);
    mCastCooldown = std::max(0.0f, mCastCooldown - dt);

    if (in.toggleSparring) toggleSparringMode();

    if (in.hasAimPoint) {
        setAimDirection(in.aimWorldXZ - mPlayerCtrl->position());
    }

    const JPH::Vec3 up = isoScreenUp();
    const JPH::Vec3 rt = isoScreenRight();
    JPH::Vec3 wish = up * in.moveUp + rt * in.moveRight;
    float wLen = wish.Length();

    if (in.dash && mDashCooldown <= 0.0f && mDashTimer <= 0.0f) {
        mDashTimer = 0.16f;
        mDashCooldown = 0.50f;
        mInvulnTimer = 0.24f;
        mDashDir = (wLen > 1e-4f) ? (wish / wLen) : JPH::Vec3(std::sin(mPlayerYaw), 0.0f, std::cos(mPlayerYaw));
        mPlayerYaw = std::atan2(mDashDir.GetX(), mDashDir.GetZ());
        mGhostSpawnTimer = 0.0f;
        if (mAudio) mAudio->playDash();
    }

    if (mDashTimer > 0.0f) {
        mDashTimer = std::max(0.0f, mDashTimer - dt);
        mGhostSpawnTimer -= dt;
        if (mGhostSpawnTimer <= 0.0f) {
            mGhostSpawnTimer = 0.03f;
            mGhosts.push_back({mPlayerCtrl->position() - JPH::Vec3(0.0f, kFootOffset, 0.0f), mPlayerYaw, 0.0f, 0.35f});
        }
        mPlayerCtrl->dashBurst(mDashDir, 19.0f, dt, false, &mPlayerRig->bodyIDs());
    } else {
        MoveInput mi{};
        mi.forward = in.moveUp;
        mi.strafe = in.moveRight;
        if (wLen > 1e-4f && !in.hasAimPoint) {
            setAimDirection(wish);
        }
        float spd = (mAttackLockTimer > 0.0f) ? 3.2f : 7.8f;
        mPlayerCtrl->step(mi, up, rt, dt, spd, 6.0f, false, &mPlayerRig->bodyIDs());
    }

    if (in.attack && mAttackLockTimer <= 0.0f) performCleave();
    if (in.nova && mNovaCooldown <= 0.0f) performNova();
    if (in.cast && mCastCooldown <= 0.0f) performCast();

    float pSpd = JPH::Vec3(mPlayerCtrl->velocity().GetX(), 0.0f, mPlayerCtrl->velocity().GetZ()).Length();
    float pAnim = (mDashTimer > 0.0f) ? 2.6f : (pSpd > 0.25f ? std::clamp(pSpd / 2.4f, 0.8f, 2.2f) : 0.25f);
    mPlayerRig->update(dt, pAnim, mPlayerCtrl->position() - JPH::Vec3(0.0f, kFootOffset, 0.0f), mPlayerYaw);

    mPhysics.step(dt);
    processContacts();
    updateEnemies(dt);

    for (size_t i = 0; i < mCasts.size();) {
        mCasts[i].age += dt;
        if (mCasts[i].age >= mCasts[i].lifetime) {
            mPhysics.removeBody(mCasts[i].bodyID);
            mCasts[i] = mCasts.back();
            mCasts.pop_back();
        } else {
            ++i;
        }
    }
    for (size_t i = 0; i < mSlashes.size();) {
        mSlashes[i].age += dt;
        if (mSlashes[i].age >= mSlashes[i].lifetime) { mSlashes[i] = mSlashes.back(); mSlashes.pop_back(); }
        else ++i;
    }
    for (size_t i = 0; i < mGhosts.size();) {
        mGhosts[i].age += dt;
        if (mGhosts[i].age >= mGhosts[i].lifetime) { mGhosts[i] = mGhosts.back(); mGhosts.pop_back(); }
        else ++i;
    }
}

}  // namespace hades
