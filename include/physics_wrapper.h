#ifndef PHYSICS_WRAPPER_H
#define PHYSICS_WRAPPER_H

#ifdef __cplusplus
extern "C" {
#endif

typedef void* BulletWorld;
typedef void* BulletBody;

BulletWorld bullet_init(void);
void bullet_step(BulletWorld world, float dt);
BulletBody bullet_create_table(BulletWorld world, float x, float y, float z, float w, float h, float d);
BulletBody bullet_create_ball(BulletWorld world, float x, float y, float z, float radius, float mass);
BulletBody bullet_create_racket(BulletWorld world, float x, float y, float z, float radius);
void bullet_reset_ball(BulletBody body, float x, float y, float z);
void bullet_set_velocity(BulletBody body, float vx, float vy, float vz);
void bullet_get_velocity(BulletBody body, float* vx, float* vy, float* vz);
void bullet_get_position(BulletBody body, float* x, float* y, float* z);
void bullet_set_position(BulletBody body, float x, float y, float z);
void bullet_cleanup(BulletWorld world);

#ifdef __cplusplus
}
#endif

#endif
