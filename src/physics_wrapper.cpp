#include "physics_wrapper.h"
#include <btBulletDynamicsCommon.h>
#include <vector>

struct BulletContext {
    btDefaultCollisionConfiguration* collisionConfiguration;
    btCollisionDispatcher* dispatcher;
    btBroadphaseInterface* overlappingPairCache;
    btSequentialImpulseConstraintSolver* solver;
    btDiscreteDynamicsWorld* dynamicsWorld;
    std::vector<btRigidBody*> bodies;
};

BulletWorld bullet_init(void) {
    BulletContext* ctx = new BulletContext();
    ctx->collisionConfiguration = new btDefaultCollisionConfiguration();
    ctx->dispatcher = new btCollisionDispatcher(ctx->collisionConfiguration);
    ctx->overlappingPairCache = new btDbvtBroadphase();
    ctx->solver = new btSequentialImpulseConstraintSolver();
    ctx->dynamicsWorld = new btDiscreteDynamicsWorld(ctx->dispatcher, ctx->overlappingPairCache, ctx->solver, ctx->collisionConfiguration);
    ctx->dynamicsWorld->setGravity(btVector3(0, -7.2f, 0));
    return (BulletWorld)ctx;
}

void bullet_step(BulletWorld world, float dt) {
    BulletContext* ctx = (BulletContext*)world;
    ctx->dynamicsWorld->stepSimulation(dt, 10);
}

BulletBody bullet_create_table(BulletWorld world, float x, float y, float z, float w, float h, float d) {
    BulletContext* ctx = (BulletContext*)world;
    btCollisionShape* groundShape = new btBoxShape(btVector3(w, h, d));
    btTransform groundTransform;
    groundTransform.setIdentity();
    groundTransform.setOrigin(btVector3(x, y, z));
    
    btScalar mass(0.);
    btVector3 localInertia(0, 0, 0);
    btDefaultMotionState* myMotionState = new btDefaultMotionState(groundTransform);
    btRigidBody::btRigidBodyConstructionInfo rbInfo(mass, myMotionState, groundShape, localInertia);
    btRigidBody* body = new btRigidBody(rbInfo);
    body->setRestitution(0.88f);
    ctx->dynamicsWorld->addRigidBody(body);
    ctx->bodies.push_back(body);
    return (BulletBody)body;
}

BulletBody bullet_create_ball(BulletWorld world, float x, float y, float z, float radius, float mass) {
    BulletContext* ctx = (BulletContext*)world;
    btCollisionShape* colShape = new btSphereShape(radius);
    btTransform startTransform;
    startTransform.setIdentity();
    startTransform.setOrigin(btVector3(x, y, z));
    
    btVector3 localInertia(0, 0, 0);
    if (mass > 0.0f) {
        colShape->calculateLocalInertia(mass, localInertia);
    }
    btDefaultMotionState* myMotionState = new btDefaultMotionState(startTransform);
    btRigidBody::btRigidBodyConstructionInfo rbInfo(mass, myMotionState, colShape, localInertia);
    btRigidBody* body = new btRigidBody(rbInfo);
    body->setRestitution(0.90f);
    body->setDamping(0.0f, 0.0f);
    body->setActivationState(DISABLE_DEACTIVATION);
    ctx->dynamicsWorld->addRigidBody(body);
    ctx->bodies.push_back(body);
    return (BulletBody)body;
}

BulletBody bullet_create_racket(BulletWorld world, float x, float y, float z, float radius) {
    BulletContext* ctx = (BulletContext*)world;
    btCollisionShape* colShape = new btSphereShape(radius);
    btTransform startTransform;
    startTransform.setIdentity();
    startTransform.setOrigin(btVector3(x, y, z));

    btDefaultMotionState* myMotionState = new btDefaultMotionState(startTransform);
    btRigidBody::btRigidBodyConstructionInfo rbInfo(0.0f, myMotionState, colShape, btVector3(0, 0, 0));
    btRigidBody* body = new btRigidBody(rbInfo);
    body->setCollisionFlags(body->getCollisionFlags() | btCollisionObject::CF_KINEMATIC_OBJECT | btCollisionObject::CF_NO_CONTACT_RESPONSE);
    body->setActivationState(DISABLE_DEACTIVATION);
    body->setRestitution(0.95f);
    ctx->dynamicsWorld->addRigidBody(body);
    ctx->bodies.push_back(body);
    return (BulletBody)body;
}

void bullet_reset_ball(BulletBody body, float x, float y, float z) {
    if (!body) return;
    btRigidBody* rb = (btRigidBody*)body;
    btTransform trans;
    trans.setIdentity();
    trans.setOrigin(btVector3(x, y, z));
    rb->setWorldTransform(trans);
    rb->setInterpolationWorldTransform(trans);
    if (rb->getMotionState()) {
        rb->getMotionState()->setWorldTransform(trans);
    }
    rb->setLinearVelocity(btVector3(0, 0, 0));
    rb->setAngularVelocity(btVector3(0, 0, 0));
    rb->setInterpolationLinearVelocity(btVector3(0, 0, 0));
    rb->setInterpolationAngularVelocity(btVector3(0, 0, 0));
    rb->clearForces();
    rb->activate(true);
}

void bullet_set_velocity(BulletBody body, float vx, float vy, float vz) {
    if (!body) return;
    btRigidBody* rb = (btRigidBody*)body;
    rb->setLinearVelocity(btVector3(vx, vy, vz));
    rb->activate(true);
}

void bullet_get_velocity(BulletBody body, float* vx, float* vy, float* vz) {
    if (!body) {
        if (vx) *vx = 0.0f;
        if (vy) *vy = 0.0f;
        if (vz) *vz = 0.0f;
        return;
    }
    btRigidBody* rb = (btRigidBody*)body;
    const btVector3& vel = rb->getLinearVelocity();
    if (vx) *vx = vel.getX();
    if (vy) *vy = vel.getY();
    if (vz) *vz = vel.getZ();
}

void bullet_get_position(BulletBody body, float* x, float* y, float* z) {
    if (!body) {
        if (x) *x = 0.0f;
        if (y) *y = 0.0f;
        if (z) *z = 0.0f;
        return;
    }
    btRigidBody* rb = (btRigidBody*)body;
    const btTransform& trans = rb->getWorldTransform();
    if (x) *x = trans.getOrigin().getX();
    if (y) *y = trans.getOrigin().getY();
    if (z) *z = trans.getOrigin().getZ();
}

void bullet_set_position(BulletBody body, float x, float y, float z) {
    if (!body) return;
    btRigidBody* rb = (btRigidBody*)body;
    btTransform trans;
    trans.setIdentity();
    trans.setOrigin(btVector3(x, y, z));
    rb->setWorldTransform(trans);
    rb->setInterpolationWorldTransform(trans);
    if (rb->getMotionState()) {
        rb->getMotionState()->setWorldTransform(trans);
    }
}

void bullet_cleanup(BulletWorld world) {
    if (!world) return;
    BulletContext* ctx = (BulletContext*)world;
    for (auto body : ctx->bodies) {
        ctx->dynamicsWorld->removeRigidBody(body);
        delete body->getMotionState();
        delete body->getCollisionShape();
        delete body;
    }
    delete ctx->dynamicsWorld;
    delete ctx->solver;
    delete ctx->overlappingPairCache;
    delete ctx->dispatcher;
    delete ctx->collisionConfiguration;
    delete ctx;
}
