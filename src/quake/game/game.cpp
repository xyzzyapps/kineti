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
            mEnemySpawns.push_back({pos, ent.value("health", 100.0f), ent.value("weapon", "hitscan") == "projectile"});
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
        actor->useProjectile = sp.useProjectile;
        actor->strafeDir = (i % 2 == 0) ? 1.0f : -1.0f;
        actor->strafeTimer = 0.35f * (float)i;
        actor->jumpTimer = 0.6f * (float)i;
        actor->waypointIdx = (int)(i * 2) % 6;
        actor->attackCooldown = sp.useProjectile ? 1.05f : 0.90f;
        actor->attackTimer = 0.55f;
        actor->mover = std::make_unique<CharacterController>(&mPhysics);
        JPH::Vec3 startCenter = sp.pos + JPH::Vec3(0.0f, kEnemyFootOffset, 0.0f);
        actor->mover->init(startCenter, 0.35f, 0.55f);
        actor->prevPos = startCenter;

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

void Game::setLookAngles(float yaw, float pitch) {
    mYaw = yaw;
    mPitch = std::clamp(pitch, -kMaxPitch, kMaxPitch);
}

void Game::steerAimTowards(const JPH::Vec3& targetPos, float maxRadPerSec, float dt) {
    JPH::Vec3 d = targetPos - playerEyePosition();
    float xz = std::sqrt(d.GetX() * d.GetX() + d.GetZ() * d.GetZ());
    if (xz < 1e-4f && std::fabs(d.GetY()) < 1e-4f) return;
    float targetYaw = std::atan2(d.GetX(), d.GetZ());
    float targetPitch = std::clamp(std::atan2(d.GetY(), std::max(0.05f, xz)), -kMaxPitch, kMaxPitch);
    float dyaw = targetYaw - mYaw;
    while (dyaw > kPi) dyaw -= 2.0f * kPi;
    while (dyaw < -kPi) dyaw += 2.0f * kPi;
    float maxStep = maxRadPerSec * dt;
    mYaw += std::clamp(dyaw, -maxStep, maxStep);
    mPitch += std::clamp(targetPitch - mPitch, -maxStep, maxStep);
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
    // Juke strafe direction when hit so bots react dynamically!
    e->strafeDir = -e->strafeDir;
    e->strafeTimer = 0.0f;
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

        // Mark projectile expired on first contact (skip enemy-fired bullets hitting enemies)
        for (auto& pr : mProjectiles) {
            if (pr.bodyID == projBody && pr.age < pr.lifetime) {
                JPH::Vec3 ppos; JPH::Quat prot;
                mPhysics.getBodyTransform(projBody, ppos, prot);
                BodyTagKind otherKind = unpackKind(otherUD);
                if (pr.fromEnemy && otherKind == BodyTagKind::EnemyCollider) {
                    continue;
                }
                if (!pr.fromEnemy && otherKind == BodyTagKind::EnemyCollider) {
                    int idx = (int)unpackEntityIndex(otherUD);
                    JPH::Vec3 dir = (ev.position - ppos).NormalizedOr(-ev.normal);
                    applyDamageToEnemy(idx, otherBody, ev.position, dir, pr.damage, pr.knockback);
                } else if (otherKind == BodyTagKind::DynamicProp) {
                    mPhysics.addImpulse(otherBody, -ev.normal * 120.0f, ev.position);
                }
                pr.age = pr.lifetime;
                break;
            }
        }
    }
}

void Game::updateProjectiles(float dt) {
    const JPH::Vec3 pFoot = mPlayerCtrl->position() - JPH::Vec3(0.0f, 0.85f, 0.0f);
    const JPH::Vec3 pHead = playerEyePosition() + JPH::Vec3(0.0f, 0.15f, 0.0f);
    const JPH::Vec3 seg = pHead - pFoot;
    const float segLenSq = std::max(1e-4f, seg.LengthSq());

    for (size_t i = 0; i < mProjectiles.size();) {
        mProjectiles[i].age += dt;
        if (mProjectiles[i].fromEnemy && mProjectiles[i].age < mProjectiles[i].lifetime) {
            JPH::Vec3 ppos; JPH::Quat prot;
            mPhysics.getBodyTransform(mProjectiles[i].bodyID, ppos, prot);
            float t = std::clamp((ppos - pFoot).Dot(seg) / segLenSq, 0.0f, 1.0f);
            JPH::Vec3 closest = pFoot + seg * t;
            if ((ppos - closest).LengthSq() <= 0.65f * 0.65f) {
                mPlayerHP -= mProjectiles[i].damage;
                mDamageFlash = 0.25f;
                if (mAudio) mAudio->playPlayerHurt();
                if (mPlayerHP <= 0.0f) {
                    mPlayerHP = mPlayerMaxHP;
                    mPlayerCtrl->setPosition(mPlayerSpawn);
                    mDamageFlash = 0.55f;
                }
                mProjectiles[i].age = mProjectiles[i].lifetime;
            }
        }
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
    static const JPH::Vec3 kPatrolWaypoints[6] = {
        JPH::Vec3(-12.0f, 0.0f,  12.0f),
        JPH::Vec3( 12.0f, 0.0f,  12.0f),
        JPH::Vec3(  0.0f, 0.0f,  10.0f),
        JPH::Vec3( 12.0f, 0.0f, -12.0f),
        JPH::Vec3(-12.0f, 0.0f, -12.0f),
        JPH::Vec3(  0.0f, 0.0f,  -4.0f),
    };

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
        JPH::Vec3 dirToPlayer = toPlayer.NormalizedOr(JPH::Vec3::sAxisZ());
        e->hasLOS = (dist <= e->alertRange) && hasClearLineOfSight((int)i, pEye);

        e->strafeTimer += dt;
        e->jumpTimer += dt;
        const float strafeFlipPeriod = 1.0f + 0.25f * (float)(i % 3);
        if (e->strafeTimer >= strafeFlipPeriod) {
            e->strafeTimer = 0.0f;
            e->strafeDir = -e->strafeDir;
        }

        float moveSpeed = 5.2f;
        JPH::Vec3 steerForward = dirToPlayer;
        MoveInput aiMove{};

        switch (e->aiState) {
        case EnemyAIState::Idle: {
            if (e->hasLOS) {
                e->aiState = EnemyAIState::Alert;
                e->alertTimer = 0.0f;
            } else {
                // Active arena patrol even when player is occluded
                JPH::Vec3 wp = kPatrolWaypoints[e->waypointIdx % 6];
                JPH::Vec3 toWp = wp - ePos;
                toWp.SetY(0.0f);
                if (toWp.Length() < 2.6f) {
                    e->waypointIdx = (e->waypointIdx + 1) % 6;
                    wp = kPatrolWaypoints[e->waypointIdx];
                    toWp = wp - ePos;
                    toWp.SetY(0.0f);
                }
                steerForward = toWp.NormalizedOr(JPH::Vec3::sAxisZ());
                aiMove.forward = 1.0f;
                aiMove.strafe = 0.25f * e->strafeDir;
                moveSpeed = 5.0f;
            }
            break;
        }
        case EnemyAIState::Alert:
            e->alertTimer += dt;
            aiMove.strafe = e->strafeDir;
            aiMove.forward = 0.6f;
            moveSpeed = 5.4f;
            if (e->hasLOS) {
                e->aiState = (dist <= e->attackRange) ? EnemyAIState::Attack : EnemyAIState::Chase;
            } else if (e->alertTimer > 2.0f) {
                e->aiState = EnemyAIState::Idle;
            }
            break;

        case EnemyAIState::Chase:
            aiMove.forward = 1.0f;
            aiMove.strafe = 0.35f * e->strafeDir;
            moveSpeed = 6.4f;
            if (e->jumpTimer >= 1.9f + 0.2f * (float)i) {
                e->jumpTimer = 0.0f;
                aiMove.jump = true;
            }
            if (e->hasLOS && dist <= e->attackRange) {
                e->aiState = EnemyAIState::Attack;
                e->attackTimer = 0.35f;
            } else if (!e->hasLOS && dist > e->alertRange * 1.25f) {
                e->aiState = EnemyAIState::Idle;
            }
            break;

        case EnemyAIState::Attack:
            // Aggressive Quake circle-strafing: NEVER stand still!
            aiMove.strafe = e->strafeDir;
            if (dist > 8.5f) aiMove.forward = 0.85f;
            else if (dist < 4.2f) aiMove.forward = -0.75f;
            else aiMove.forward = 0.25f * std::sin(mCurrentTime * 2.1f + (float)i * 1.7f);
            moveSpeed = 5.6f;

            if (e->jumpTimer >= 1.5f + 0.3f * (float)(i % 3)) {
                e->jumpTimer = 0.0f;
                aiMove.jump = true;
            }

            e->attackTimer += dt;
            if (e->hasLOS && e->attackTimer >= e->attackCooldown) {
                e->attackTimer = 0.0f;
                JPH::Vec3 muzzle = ePos + dirToPlayer * 0.65f + JPH::Vec3(0.0f, 0.38f, 0.0f);
                JPH::Vec3 aimTarget = pEye - JPH::Vec3(0.0f, 0.10f, 0.0f);
                JPH::Vec3 aimDir = (aimTarget - muzzle).NormalizedOr(dirToPlayer);
                float bulletSpeed = e->useProjectile ? 22.0f : 28.0f;

                Projectile p;
                p.vel = aimDir * bulletSpeed;
                p.bodyID = mPhysics.createProjectileSphere(muzzle + aimDir * 0.45f,
                                                           e->useProjectile ? 0.14f : 0.10f,
                                                           1.0f, p.vel,
                                                           packUserData(BodyTagKind::Projectile));
                p.damage = e->useProjectile ? 12.0f : 8.0f;
                p.knockback = 120.0f;
                p.fromEnemy = true;
                mProjectiles.push_back(p);

                // Brief muzzle flash streak at barrel tip
                RayTracer flash;
                flash.start = muzzle;
                flash.end = muzzle + aimDir * 1.4f;
                flash.color = JPH::Vec3(1.0f, 0.55f, 0.12f);
                flash.lifetime = 0.09f;
                mTracers.push_back(flash);

                if (mAudio) {
                    if (e->useProjectile) mAudio->playProjectile();
                    else mAudio->playHitscan();
                }
            }
            if (!e->hasLOS || dist > e->attackRange * 1.25f) {
                e->aiState = EnemyAIState::Chase;
            }
            break;

        case EnemyAIState::Dead:
            break;
        }

        // Obstacle whisker avoidance + ally separation
        JPH::Vec3 right = steerForward.Cross(JPH::Vec3::sAxisY()).NormalizedOr(JPH::Vec3::sAxisX());
        JPH::Vec3 probeOrigin = ePos + JPH::Vec3(0.0f, 0.1f, 0.0f);
        JPH::Vec3 moveWorld = (steerForward * aiMove.forward + right * aiMove.strafe).NormalizedOr(steerForward);
        RaycastHit fwdHit = mPhysics.castRay(probeOrigin, moveWorld, 2.0f, &e->rig->bodyIDs());
        if (fwdHit.hit) {
            aiMove.forward = -0.35f;
            e->strafeDir = -e->strafeDir;
            e->strafeTimer = 0.0f;
            aiMove.strafe = e->strafeDir;
            aiMove.jump = true;
        } else {
            RaycastHit sideHit = mPhysics.castRay(probeOrigin, right * e->strafeDir, 1.7f, &e->rig->bodyIDs());
            if (sideHit.hit) {
                e->strafeDir = -e->strafeDir;
                e->strafeTimer = 0.0f;
                aiMove.strafe = e->strafeDir;
            }
        }

        // Fan out from neighboring enemies
        for (size_t j = 0; j < mEnemies.size(); ++j) {
            if (j == i || mEnemies[j]->aiState == EnemyAIState::Dead) continue;
            JPH::Vec3 sep = ePos - mEnemies[j]->mover->position();
            sep.SetY(0.0f);
            float sd = sep.Length();
            if (sd > 1e-4f && sd < 2.8f) {
                JPH::Vec3 sepDir = sep / sd;
                aiMove.forward += sepDir.Dot(steerForward) * 0.7f;
                aiMove.strafe += sepDir.Dot(right) * 0.7f;
            }
        }

        const bool facePlayer = (e->aiState != EnemyAIState::Idle || e->hasLOS);
        JPH::Vec3 faceDir = facePlayer ? dirToPlayer : steerForward;
        e->yaw = std::atan2(faceDir.GetX(), faceDir.GetZ());
        e->mover->step(aiMove, steerForward, right, dt, moveSpeed, 5.4f, false, &e->rig->bodyIDs());

        JPH::Vec3 newPos = e->mover->position();
        JPH::Vec3 delta = newPos - e->prevPos;
        delta.SetY(0.0f);
        e->totalMoved += delta.Length();
        e->prevPos = newPos;

        float horizSpeed = JPH::Vec3(e->mover->velocity().GetX(), 0.0f, e->mover->velocity().GetZ()).Length();
        float animScale = (horizSpeed > 0.25f) ? std::clamp(horizSpeed / 2.4f, 0.75f, 2.3f) : 0.2f;
        JPH::Vec3 feet = newPos - JPH::Vec3(0.0f, kEnemyFootOffset, 0.0f);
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
