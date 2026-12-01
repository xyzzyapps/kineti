#include "net.h"
#include <spdlog/spdlog.h>
#include <stdlib.h>
#include <string.h>

#ifdef __EMSCRIPTEN__

NetContext* net_init(bool is_server, const char* host, int port) {
    (void)is_server;
    (void)host;
    (void)port;
    return NULL;
}

void net_update(NetContext* ctx, float local_x, float local_y, float local_z) {
    (void)ctx;
    (void)local_x;
    (void)local_y;
    (void)local_z;
}

void net_cleanup(NetContext* ctx) {
    (void)ctx;
}

#else

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t_compat;
#define KINETI_INVALID_SOCK ((uintptr_t)INVALID_SOCKET)
#define KINETI_CLOSE_SOCK(s) closesocket((SOCKET)(s))
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef socklen_t socklen_t_compat;
#define KINETI_INVALID_SOCK ((uintptr_t)-1)
#define KINETI_CLOSE_SOCK(s) close((int)(s))
#endif

NetContext* net_init(bool is_server, const char* host, int port) {
#ifdef _WIN32
    WSADATA wsa_data;
    if (WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {
        spdlog::error("net_init: WSAStartup failed");
        return NULL;
    }
#endif

    NetContext* ctx = (NetContext*)calloc(1, sizeof(NetContext));
    if (!ctx) return NULL;
    ctx->is_server = is_server;
    ctx->sock = KINETI_INVALID_SOCK;

#ifdef _WIN32
    SOCKET raw_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (raw_sock == INVALID_SOCKET) {
        spdlog::error("net_init: socket() failed");
        free(ctx);
        WSACleanup();
        return NULL;
    }
    u_long nonblock = 1;
    ioctlsocket(raw_sock, FIONBIO, &nonblock);
    ctx->sock = (uintptr_t)raw_sock;
#else
    int raw_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (raw_sock < 0) {
        spdlog::error("net_init: socket() failed");
        free(ctx);
        return NULL;
    }
    int flags = fcntl(raw_sock, F_GETFL, 0);
    fcntl(raw_sock, F_SETFL, flags | O_NONBLOCK);
    ctx->sock = (uintptr_t)raw_sock;
#endif

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (host && host[0] != '\0') {
        inet_pton(AF_INET, host, &addr.sin_addr);
    } else {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    }

    if (is_server) {
        if (bind((int)ctx->sock, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
            spdlog::error("net_init: bind() failed on {}:{}", host ? host : "0.0.0.0", port);
            KINETI_CLOSE_SOCK(ctx->sock);
            free(ctx);
#ifdef _WIN32
            WSACleanup();
#endif
            return NULL;
        }
    } else {
        memcpy(ctx->peer_storage, &addr, sizeof(addr));
        ctx->has_peer = true;
    }

    spdlog::info("net_init: UDP {} ready ({}:{})", is_server ? "server" : "client", host ? host : "0.0.0.0", port);
    return ctx;
}

void net_update(NetContext* ctx, float local_x, float local_y, float local_z) {
    if (!ctx || ctx->sock == KINETI_INVALID_SOCK) return;

    PaddlePacket r_pkt;
    struct sockaddr_in from_addr;
    while (true) {
        socklen_t_compat from_len = (socklen_t_compat)sizeof(from_addr);
        int n = recvfrom((int)ctx->sock, (char*)&r_pkt, (int)sizeof(r_pkt), 0,
                         (struct sockaddr*)&from_addr, &from_len);
        if (n == (int)sizeof(r_pkt)) {
            ctx->remote_paddle = r_pkt;
            ctx->has_remote_data = true;
            if (ctx->is_server) {
                memcpy(ctx->peer_storage, &from_addr, sizeof(from_addr));
                ctx->has_peer = true;
            }
        } else {
            break;
        }
    }

    if (ctx->has_peer) {
        PaddlePacket pkt = {local_x, local_y, local_z};
        sendto((int)ctx->sock, (const char*)&pkt, (int)sizeof(pkt), 0,
               (const struct sockaddr*)ctx->peer_storage, (socklen_t_compat)sizeof(struct sockaddr_in));
    }
}

void net_cleanup(NetContext* ctx) {
    if (!ctx) return;
    if (ctx->sock != KINETI_INVALID_SOCK) {
        KINETI_CLOSE_SOCK(ctx->sock);
    }
    free(ctx);
#ifdef _WIN32
    WSACleanup();
#endif
}

#endif
