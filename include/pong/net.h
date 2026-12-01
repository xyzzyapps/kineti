#ifndef NET_H
#define NET_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float x, y, z;
} PaddlePacket;

typedef struct NetContext {
    uintptr_t sock;
    bool is_server;
    bool has_peer;
    bool has_remote_data;
    PaddlePacket remote_paddle;
    uint8_t peer_storage[32];
} NetContext;

#ifdef __cplusplus
extern "C" {
#endif

NetContext* net_init(bool is_server, const char* host, int port);
void net_update(NetContext* ctx, float local_x, float local_y, float local_z);
void net_cleanup(NetContext* ctx);

#ifdef __cplusplus
}
#endif

#endif
