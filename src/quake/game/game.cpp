#include "game/game.h"
#include "audio/audio.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <fstream>

namespace quake {

namespace {
constexpr float kSensitivity = 0.0022f;
constexpr float kMaxPitch = 1.48f;
constexpr float kPi = 3.14159265359f;
}  // namespace

Game::~Game() { shutdown(); }

bool Game::init(const std::string& rigPath, const std::string& levelPath, AudioSystem* audio) {
    shutdown();
    mAudio = audio;
    if (!mPhysics.init()) return false;
    if (!mRigAssets.loadFromFile(rigPath)) return false;

    mPlayerCtrl = std::make_unique<CharacterController>(&mPhysics);
    if (!loadLevel(levelPath)) {
        spdlog::warn("Using fallback arena geometry");
        auto addWall = [&](const JPH::Vec3& p, const JPH::Vec3& he, const JPH::Vec3& c, bool wf) {
            LevelBox lb;
            lb.bodyID = mPhysics.createStaticBox(p, he, packUserData(BodyTagKind::World));
            lb.halfExtents = he;
            lb.color = c;
            lb.wireframe = wf;
            mLevelBoxes.push_back(lb);
        };
        addWall(JPH::Vec3(0, -0.5f, 0), JPH::Vec3(40, 0.5f, 40), JPH::Vec3(0.22f, 0.24f, 0.28f), false);
        addWall(JPH::Vec3(0, 2.5f, -24), JPH::Vec3(24, 2.5f, 0.5f), JPH::Vec3(0.75f, 0.25f, 0.25f), true);
        addWall(JPH::Vec3(0, 2.5f,  24), JPH::Vec3(24, 2.5f, 0.5f), JPH::Vec3(0.75f, 0.25f, 0.25f), true);
        addWall(JPH::Vec3(-24, 2.5f, 0), JPH::Vec3(0.5f, 2.5f, 24), JPH::Vec3(0.25f, 0.72f, 0.35f), true);
        addWall(JPH::Vec3( 24, 2.5f, 0), JPH::Vec3(0.5f, 2.5f, 24), JPH::Vec3(0.25f, 0.72f, 0.35f), true);
        mPlayerSpawn = JPH::Vec3(0, 1.2f, -10);
        mEnemySpawns = {{JPH::Vec3(0, 0, -2), 100.0f}, {JPH::Vec3(6, 0, 6), 120.0f}, {JPH::Vec3(-7, 0, 4), 100.0f}};
    }

    mPlayerCtrl->init(mPlayerSpawn, 0.32f, 0.55f);
    // Face +Z towards enemy 0 at spawn
    mYaw = 0.0f;
    mPitch = -0.02f;
    mPlayerHP = mPlayerMaxHP = 100.0f;
    mDamageFlash = 0.0f;
    mCurrentTime = 0.0f;
    mLastFireTime = -10.0f;
    mShotsFired = 0;
    mKills = 0;
    mLastHitBanner.clear();

    spawnAllEnemies();
    return true;
}

void Game::shutdown() {
    mEnemies.clear();
    for (auto& pr : mProjectiles) mPhysics.removeBody(pr.bodyID);
    mProjectiles.clear();
    for (auto& lb : mLevelBoxes) mPhysics.removeBody(lb.bodyID);
    mLevelBoxes.clear();
    mTracers.clear();
    mPlayerCtrl.reset();
    mPhysics.shutdown();
}

bool Game::loadLevel(const std::string& levelPath) {
    if (levelPath.empty()) return false;
    std::ifstream f(levelPath);
    if (!f) return false;
    nlohmann::json j = nlohmann::json::parse(f, nullptr, false);
    if (j.is_discarded() || !j.contains("entities") || !j["entities"].is_array()) return false;

    mEnemySpawns.clear();
    for (const auto& ent : j["entities"]) {
        std::string type = ent.value("type", "");
        JPH::Vec3 pos(0, 0, 0), scale(1, 1, 1), col(0.6f, 0.6f, 0.6f);
        if (ent.contains("position") && ent["position"].size() == 3) {
            pos = JPH::Vec3(ent["position"][0], ent["position"][1], ent["position"][2]);
        }
        if (ent.contains("scale") && ent["scale"].size() == 3) {
            scale = JPH::Vec3(ent["scale"][0], ent["scale"][1], ent["scale"][2]);
        }
        if (ent.contains("color") && ent["color"].size() == 3) {
            col = JPH::Vec3(ent["color"][0], ent["color"][1], ent["color"][2]);
        }

        if (type == "ground" || type == "wall") {
            LevelBox lb;
            lb.halfExtents = scale * 0.5f;
            lb.bodyID = mPhysics.createStaticBox(pos, lb.halfExtents, packUserData(BodyTagKind::World));
            lb.color = col;
            lb.dynamic = false;
            lb.wireframe = (type == "wall");
            mLevelBoxes.push_back(lb);
        } else if (type == "dynamic_box") {
            LevelBox lb;
            lb.halfExtents = scale * 0.5f;
            lb.bodyID = mPhysics.createDynamicBox(pos, lb.halfExtents, 6.0f, JPH::Vec3::sZero(),
                                                  packUserData(BodyTagKind::DynamicProp));
            lb.color = col;
            lb.dynamic = true;
            lb.wireframe = false;
            mLevelBoxes.push_back(lb);
        } else if (type == "player_spawn") {
            mPlayerSpawn = pos;
        } else if (type == "enemy") {
            mEnemySpawns.push_back({pos, ent.value("health", 100.0f)});
        }
    }
    return !mLevelBoxes.empty();
}

void Game::spawnAllEnemies() {
    mEnemies.clear();
    for (size_t i = 0; i < mEnemySpawns.size(); ++i) {
        const auto& sp = mEnemySpawns[i];
        auto actor = std::make_unique<EnemyActor>();
        actor->hp = actor->maxHp = sp.health;
        actor->mover = std::make_unique<CharacterController>(&mPhysics);
        actor->mover->init(sp.pos + JPH::Vec3(0.0f, kEnemyFootOffset, 0.0f), 0.35f, 0.55f);

        // Compute facing yaw toward player spawn
        JPH::Vec3 toP = mPlayerSpawn - sp.pos;
        actor->yaw = std::atan2(toP.GetX(), toP.GetZ());

        actor->rig = std::make_unique<RigInstance>();
        actor->rig->create(&mPhysics, &mRigAssets, (uint32_t)i, sp.pos, actor->yaw);
        mEnemies.push_back(std::move(actor));
    }
}

void Game::respawnEnemies() {
    mKills = 0;
    mLastHitBanner.clear();
    spawnAllEnemies();
}

void Game::applyLookDelta(float dx, float dy) {
    mYaw -= dx * kSensitivity;
    mPitch = std::clamp(mPitch - dy * kSensitivity, -kMaxPitch, kMaxPitch);
}

JPH::Vec3 Game::cameraForward() const {
    float cp = std::cos(mPitch);
    // mYaw == 0 looks down +Z so player faces enemies on spawn
    return JPH::Vec3(std::sin(mYaw) * cp, std::sin(mPitch), std::cos(mYaw) * cp).Normalized();
}

JPH::Vec3 Game::cameraRight() const {
    JPH::Vec3 f = cameraForward();
    return f.Cross(JPH::Vec3::sAxisY()).NormalizedOr(JPH::Vec3::sAxisX());
}

JPH::Mat44 Game::viewMatrix() const {
    JPH::Vec3 eye = playerEyePosition();
    JPH::Vec3 fwd = cameraForward();
    JPH::Vec3 right = fwd.Cross(JPH::Vec3::sAxisY()).NormalizedOr(JPH::Vec3::sAxisX());
    JPH::Vec3 up = right.Cross(fwd).Normalized();
    // Standard right-handed LookAt view matrix stored column-major in JPH::Mat44
    return JPH::Mat44(
        JPH::Vec4(right.GetX(), up.GetX(), -fwd.GetX(), 0.0f),
        JPH::Vec4(right.GetY(), up.GetY(), -fwd.GetY(), 0.0f),
        JPH::Vec4(right.GetZ(), up.GetZ(), -fwd.GetZ(), 0.0f),
        JPH::Vec4(-right.Dot(eye), -up.Dot(eye), fwd.Dot(eye), 1.0f));
}

JPH::Mat44 Game::projectionMatrix(float aspect) const {
    constexpr float kFovY = 72.0f * (kPi / 180.0f);
    constexpr float kNear = 0.08f;
    constexpr float kFar = 180.0f;
    float f = 1.0f / std::tan(kFovY * 0.5f);
    float nf = 1.0f / (kNear - kFar);
    return JPH::Mat44(
        JPH::Vec4(f / std::max(0.1f, aspect), 0.0f, 0.0f, 0.0f),
        JPH::Vec4(0.0f, f, 0.0f, 0.0f),
        JPH::Vec4(0.0f, 0.0f, (kFar + kNear) * nf, -1.0f),
        JPH::Vec4(0.0f, 0.0f, (2.0f * kFar * kNear) * nf, 0.0f));
}

float Game::fireCooldownRemaining() const {
    float cd = (mWeapon == WeaponType::Hitscan) ? kHitscanCooldown : kProjectileCooldown;
    return std::max(0.0f, (mLastFireTime + cd) - mCurrentTime);
}

HitReport Game::applyDamageToEnemy(int enemyIdx, JPH::BodyID hitBody, const JPH::Vec3& hitPos,
                                   const JPH::Vec3& hitDir, float baseDamage, float impulseMag) {
    HitReport rep;
    if (enemyIdx < 0 || enemyIdx >= (int)mEnemies.size()) return rep;
    auto& e = mEnemies[(size_t)enemyIdx];

    int ci = e->rig->findColliderIndex(hitBody);
    float mult = 1.0f;
    bool headshot = false;
    std::string jname = "unknown";
    if (ci >= 0 && ci < (int)mRigAssets.colliders().size()) {
        const auto& cdef = mRigAssets.colliders()[(size_t)ci];
        mult = cdef.hitMultiplier;
        headshot = cdef.isHead;
        jname = cdef.jointName;
        e->rig->flashCollider((size_t)ci, 0.18f);
    }

    rep.hit = true;
    rep.enemyIndex = enemyIdx;
    rep.colliderIndex = ci;
    rep.jointName = jname;
    rep.hitMultiplier = mult;
    rep.headshot = headshot;
    rep.damageDealt = baseDamage * mult;
    rep.point = hitPos;

    if (e->aiState == EnemyAIState::Dead) {
        // Still impart impulse onto dead ragdoll!
        e->rig->enterRagdoll(hitBody, hitDir * impulseMag, hitPos);
        if (mAudio) mAudio->playRagdollImpact();
        return rep;
    }

    e->hp = std::max(0.0f, e->hp - rep.damageDealt);
    if (e->aiState == EnemyAIState::Idle) {
        e->aiState = EnemyAIState::Alert;
        e->alertTimer = 0.0f;
    }

    if (e->hp <= 0.0f) {
        e->aiState = EnemyAIState::Dead;
        e->rig->enterRagdoll(hitBody, hitDir * impulseMag, hitPos);
        rep.killed = true;
        mKills++;
        if (mAudio) {
            mAudio->playHit(headshot);
            mAudio->playRagdollImpact();
        }
    } else {
        if (mAudio) mAudio->playHit(headshot);
    }

    mLastHitBanner = jname + (headshot ? " [HEADSHOT x2.5]" : "") +
                     (rep.killed ? " -> RAGDOLL" : (" -" + std::to_string((int)rep.damageDealt) + " HP"));
    return rep;
}

HitReport Game::fireHitscanFrom(const JPH::Vec3& origin, const JPH::Vec3& dir) {
    JPH::Vec3 nDir = dir.NormalizedOr(JPH::Vec3::sAxisZ());
    RaycastHit r = mPhysics.castRay(origin, nDir, 150.0f);

    RayTracer tr;
    tr.start = origin - JPH::Vec3(0.0f, 0.08f, 0.0f);
    tr.end = r.hit ? r.position : (origin + nDir * 120.0f);
    tr.color = (r.hit && unpackKind(r.userData) == BodyTagKind::EnemyCollider)
                   ? JPH::Vec3(1.0f, 0.25f, 0.15f)
                   : JPH::Vec3(1.0f, 0.9f, 0.2f);
    tr.lifetime = 0.22f;
    mTracers.push_back(tr);

    mLastFireTime = mCurrentTime;
    mShotsFired++;
    if (mAudio) mAudio->playHitscan();

    HitReport rep;
    if (!r.hit) return rep;

    BodyTagKind kind = unpackKind(r.userData);
    if (kind == BodyTagKind::EnemyCollider) {
        int enemyIdx = (int)unpackEntityIndex(r.userData);
        return applyDamageToEnemy(enemyIdx, r.bodyID, r.position, nDir, 35.0f, 220.0f);
    } else if (kind == BodyTagKind::DynamicProp) {
        mPhysics.addImpulse(r.bodyID, nDir * 70.0f, r.position);
        rep.hit = true;
        rep.point = r.position;
    }
    return rep;
}

HitReport Game::fireCurrentWeapon() {
    float cd = (mWeapon == WeaponType::Hitscan) ? kHitscanCooldown : kProjectileCooldown;
    if ((mCurrentTime - mLastFireTime) < cd) return {};

    JPH::Vec3 origin = playerEyePosition();
    JPH::Vec3 dir = cameraForward();
    if (mWeapon == WeaponType::Hitscan) {
        return fireHitscanFrom(origin, dir);
    }

    mLastFireTime = mCurrentTime;
    mShotsFired++;
    if (mAudio) mAudio->playProjectile();

    Projectile p;
    p.bodyID = mPhysics.createProjectileSphere(origin + dir * 0.65f, 0.12f, 1.5f, dir * 32.0f,
                                               packUserData(BodyTagKind::Projectile));
    p.damage = 55.0f;
    p.knockback = 280.0f;
    mProjectiles.push_back(p);
    return {};
}

bool Game::hasClearLineOfSight(int enemyIdx, const JPH::Vec3& targetPos) const {
    if (enemyIdx < 0 || enemyIdx >= (int)mEnemies.size()) return false;
    const auto& e = mEnemies[(size_t)enemyIdx];
    JPH::Vec3 from = e->mover->position() + JPH::Vec3(0.0f, 0.25f, 0.0f);
    JPH::Vec3 delta = targetPos - from;
    float dist = delta.Length();
    if (dist < 0.25f) return true;
    RaycastHit hit = mPhysics.castRay(from, delta / dist, dist, &e->rig->bodyIDs());
    // Player is a CharacterVirtual without a rigid body, so clear LOS has no hit before target!
    return !hit.hit || hit.fraction >= 0.96f;
}

void Game::processContacts() {
    auto events = mPhysics.drainContacts();
    for (const auto& ev : events) {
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

        // Mark projectile expired on first contact
        for (auto& pr : mProjectiles) {
            if (pr.bodyID == projBody && pr.age < pr.lifetime) {
                JPH::Vec3 ppos; JPH::Quat prot;
                mPhysics.getBodyTransform(projBody, ppos, prot);
                if (unpackKind(otherUD) == BodyTagKind::EnemyCollider) {
                    int idx = (int)unpackEntityIndex(otherUD);
                    JPH::Vec3 dir = (ev.position - ppos).NormalizedOr(-ev.normal);
                    applyDamageToEnemy(idx, otherBody, ev.position, dir, pr.damage, pr.knockback);
                } else if (unpackKind(otherUD) == BodyTagKind::DynamicProp) {
                    mPhysics.addImpulse(otherBody, -ev.normal * 120.0f, ev.position);
                }
                pr.age = pr.lifetime;
                break;
            }
        }
    }
}

void Game::updateProjectiles(float dt) {
    for (size_t i = 0; i < mProjectiles.size();) {
        mProjectiles[i].age += dt;
        if (mProjectiles[i].age >= mProjectiles[i].lifetime) {
            mPhysics.removeBody(mProjectiles[i].bodyID);
            mProjectiles[i] = mProjectiles.back();
            mProjectiles.pop_back();
        } else {
            ++i;
        }
    }
}

void Game::updateEnemyAI(float dt) {
    const JPH::Vec3 pEye = playerEyePosition();
    const JPH::Vec3 pPos = mPlayerCtrl->position();

    for (size_t i = 0; i < mEnemies.size(); ++i) {
        auto& e = mEnemies[i];
        if (e->aiState == EnemyAIState::Dead || e->rig->mode() == RigInstance::Mode::Ragdoll) {
            e->rig->update(dt, 0.0f, e->mover->position() - JPH::Vec3(0, kEnemyFootOffset, 0), e->yaw);
            continue;
        }

        JPH::Vec3 ePos = e->mover->position();
        JPH::Vec3 toPlayer = pPos - ePos;
        toPlayer.SetY(0.0f);
        float dist = toPlayer.Length();
        JPH::Vec3 dir = toPlayer.NormalizedOr(JPH::Vec3::sAxisZ());
        e->hasLOS = (dist <= e->alertRange) && hasClearLineOfSight((int)i, pEye);

        float moveSpeed = 0.0f;
        MoveInput aiMove{};
        switch (e->aiState) {
        case EnemyAIState::Idle:
            if (e->hasLOS) {
                e->aiState = EnemyAIState::Alert;
                e->alertTimer = 0.0f;
            }
            break;
        case EnemyAIState::Alert:
            e->alertTimer += dt;
            if (e->hasLOS) {
                e->aiState = (dist <= e->attackRange) ? EnemyAIState::Attack : EnemyAIState::Chase;
                e->yaw = std::atan2(dir.GetX(), dir.GetZ());
            } else if (e->alertTimer > 2.0f) {
                e->aiState = EnemyAIState::Idle;
            }
            break;
        case EnemyAIState::Chase:
            e->yaw = std::atan2(dir.GetX(), dir.GetZ());
            if (dist > 2.8f) {
                aiMove.forward = 1.0f;
                moveSpeed = 3.2f;
            }
            if (e->hasLOS && dist <= e->attackRange) {
                e->aiState = EnemyAIState::Attack;
                e->attackTimer = 0.4f;
            } else if (!e->hasLOS && dist > e->alertRange * 1.3f) {
                e->aiState = EnemyAIState::Idle;
            }
            break;
        case EnemyAIState::Attack:
            e->yaw = std::atan2(dir.GetX(), dir.GetZ());
            if (dist > 4.2f) {
                aiMove.forward = 1.0f;
                moveSpeed = 2.1f;
            }
            e->attackTimer += dt;
            if (e->hasLOS && e->attackTimer >= e->attackCooldown) {
                e->attackTimer = 0.0f;
                // Enemy fires visible orange tracer and damages player
                RayTracer tr;
                tr.start = ePos + JPH::Vec3(0.0f, 0.35f, 0.0f);
                tr.end = pEye - JPH::Vec3(0.0f, 0.15f, 0.0f);
                tr.color = JPH::Vec3(1.0f, 0.45f, 0.1f);
                tr.lifetime = 0.18f;
                mTracers.push_back(tr);
                mPlayerHP -= 6.0f;
                mDamageFlash = 0.25f;
                if (mAudio) mAudio->playPlayerHurt();
                if (mPlayerHP <= 0.0f) {
                    mPlayerHP = mPlayerMaxHP;
                    mPlayerCtrl->setPosition(mPlayerSpawn);
                    mDamageFlash = 0.6f;
                }
            }
            if (!e->hasLOS || dist > e->attackRange * 1.25f) {
                e->aiState = EnemyAIState::Chase;
            }
            break;
        case EnemyAIState::Dead:
            break;
        }

        if (moveSpeed > 0.0f) {
            e->mover->step(aiMove, dir, dir.Cross(JPH::Vec3::sAxisY()), dt, moveSpeed, 5.0f,
                           false, &e->rig->bodyIDs());
        } else {
            e->mover->step({}, dir, dir.Cross(JPH::Vec3::sAxisY()), dt, 0.0f, 5.0f,
                           false, &e->rig->bodyIDs());
        }

        float horizSpeed = JPH::Vec3(e->mover->velocity().GetX(), 0.0f, e->mover->velocity().GetZ()).Length();
        float animScale = (horizSpeed > 0.2f) ? std::clamp(horizSpeed / 2.2f, 0.6f, 2.0f) : 0.12f;
        JPH::Vec3 feet = e->mover->position() - JPH::Vec3(0.0f, kEnemyFootOffset, 0.0f);
        e->rig->update(dt, animScale, feet, e->yaw);
    }
}

void Game::fixedUpdate(float dt, const PlayerInput& input) {
    // Increment game clock ONCE in fixedUpdate (fixes 2x fire-rate bug #17).
    mCurrentTime += dt;
    if (mDamageFlash > 0.0f) mDamageFlash = std::max(0.0f, mDamageFlash - dt);

    if (input.mouseDeltaX != 0.0f || input.mouseDeltaY != 0.0f) {
        applyLookDelta(input.mouseDeltaX, input.mouseDeltaY);
    }
    if (input.selectWeapon == 1) mWeapon = WeaponType::Hitscan;
    if (input.selectWeapon == 2) mWeapon = WeaponType::Projectile;

    bool wasGrounded = mPlayerCtrl->isGrounded();
    MoveInput mi{input.forward, input.strafe, input.jump};
    mPlayerCtrl->step(mi, cameraForward(), cameraRight(), dt, 7.5f, 7.2f);
    if (wasGrounded && !mPlayerCtrl->isGrounded() && input.jump && mAudio) {
        mAudio->playJump();
    }

    if (input.fire) {
        fireCurrentWeapon();
    }

    mPhysics.step(dt);
    processContacts();
    updateProjectiles(dt);
    updateEnemyAI(dt);

    for (size_t i = 0; i < mTracers.size();) {
        mTracers[i].age += dt;
        if (mTracers[i].age >= mTracers[i].lifetime) {
            mTracers[i] = mTracers.back();
            mTracers.pop_back();
        } else {
            ++i;
        }
    }
}

void Game::forceEnemyRagdoll(size_t idx, const JPH::Vec3& impulse) {
    if (idx >= mEnemies.size()) return;
    auto& e = mEnemies[idx];
    e->aiState = EnemyAIState::Dead;
    e->hp = 0.0f;
    JPH::BodyID b = e->rig->bodyIDs().empty() ? JPH::BodyID() : e->rig->bodyIDs()[0];
    e->rig->enterRagdoll(b, impulse, e->rig->hipWorldPosition());
}

void Game::forceEnemyBlendToAnimated(size_t idx, float duration) {
    if (idx >= mEnemies.size()) return;
    auto& e = mEnemies[idx];
    JPH::Vec3 feet = e->mover->position() - JPH::Vec3(0.0f, kEnemyFootOffset, 0.0f);
    e->hp = e->maxHp;
    e->aiState = EnemyAIState::Alert;
    e->rig->startBlendToAnimated(feet, e->yaw, duration);
}

void Game::toggleNearestEnemyRagdollOrBlend() {
    if (mEnemies.empty()) return;
    JPH::Vec3 p = mPlayerCtrl->position();
    size_t best = 0;
    float bestD = 1e9f;
    for (size_t i = 0; i < mEnemies.size(); ++i) {
        float d = (mEnemies[i]->rig->hipWorldPosition() - p).LengthSq();
        if (d < bestD) { bestD = d; best = i; }
    }
    if (mEnemies[best]->rig->mode() == RigInstance::Mode::Ragdoll) {
        forceEnemyBlendToAnimated(best, 0.55f);
    } else {
        forceEnemyRagdoll(best, cameraForward() * 140.0f);
    }
}

}  // namespace quake
