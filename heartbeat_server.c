/*
 * RR2 (Rec Room 2) — Heartbeat / Watchdog Daemon
 *
 * Tiny UDP service. Every RR2 server component (gateway, physics, matchmaking,
 * stats) sends a heartbeat packet every few seconds:
 *
 *     {"service":"gateway","room":"dance-party-1","players":12}
 *
 * This daemon tracks which services are alive and responds to status queries.
 * If a service stops sending heartbeats, it is considered DOWN and a line is
 * logged so an operator (or a supervisor script) can restart it.
 *
 * Build (Windows/MinGW):  gcc -O2 -o rr2-heartbeat heartbeat_server.c -lws2_32
 * Build (Linux):          gcc -O2 -o rr2-heartbeat heartbeat_server.c
 *
 * Protocol (newline-delimited JSON over UDP, port 9500):
 *   -> {"type":"heartbeat","service":"gateway", ...}
 *   <- {"type":"status","services":[...]}          (on any {"type":"status"} query)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#endif

#ifdef _WIN32
typedef SOCKET socket_t;
#define INVALID_SOCKET_VAL INVALID_SOCKET
#define CLOSE_SOCKET(s) closesocket(s)
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
typedef int socket_t;
#define INVALID_SOCKET_VAL (-1)
#define CLOSE_SOCKET(s) close(s)
#endif

#define PORT 9500
#define STALE_SECONDS 10

struct Service {
    char name[64];
    time_t last_seen;
};

static struct Service services[64];
static int service_count = 0;

static struct Service *find_service(const char *name) {
    for (int i = 0; i < service_count; i++)
        if (strcmp(services[i].name, name) == 0) return &services[i];
    return NULL;
}

static void mark_alive(const char *name) {
    struct Service *s = find_service(name);
    if (!s) {
        if (service_count >= 64) return;
        s = &services[service_count++];
        memset(s, 0, sizeof(*s));
        strncpy(s->name, name, sizeof(s->name) - 1);
        printf("[watchdog] new service registered: %s\n", name);
    }
    s->last_seen = time(NULL);
}

static void reap_stale(void) {
    time_t now = time(NULL);
    for (int i = 0; i < service_count; i++) {
        if (now - services[i].last_seen > STALE_SECONDS) {
            printf("[watchdog] ALERT: service '%s' DOWN (no heartbeat for %lds)\n",
                   services[i].name, (long)(now - services[i].last_seen));
            services[i] = services[--service_count];
            i--;
        }
    }
}

static void build_status(char *out, size_t outlen) {
    reap_stale();
    size_t used = (size_t)snprintf(out, outlen, "{\"type\":\"status\",\"services\":[");
    time_t now = time(NULL);
    for (int i = 0; i < service_count && used < outlen - 80; i++) {
        used += (size_t)snprintf(out + used, outlen - used,
                                 "%s{\"name\":\"%s\",\"age\":%ld}",
                                 i ? "," : "", services[i].name,
                                 (long)(now - services[i].last_seen));
    }
    snprintf(out + used, outlen - used, "]}");
}

int main(void) {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        fprintf(stderr, "WSAStartup failed\n");
        return 1;
    }
#endif

    socket_t sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock == INVALID_SOCKET_VAL) {
        fprintf(stderr, "socket() failed\n");
        return 1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(PORT);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        fprintf(stderr, "bind() failed on port %d\n", PORT);
        return 1;
    }

    printf("RR2 Heartbeat Daemon listening on udp://localhost:%d\n", PORT);

    char buf[2048];
    char reply[4096];
    for (;;) {
        struct sockaddr_in from;
#ifdef _WIN32
        int fromlen = sizeof(from);
#else
        socklen_t fromlen = sizeof(from);
#endif
        int n = recvfrom(sock, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &fromlen);
        if (n <= 0) continue;
        buf[n] = '\0';

        if (strstr(buf, "\"type\":\"heartbeat\"")) {
            const char *p = strstr(buf, "\"service\":\"");
            if (p) {
                p += strlen("\"service\":\"");
                char name[64];
                size_t i = 0;
                while (p[i] && p[i] != '"' && i < sizeof(name) - 1) { name[i] = p[i]; i++; }
                name[i] = '\0';
                mark_alive(name);
            }
        } else if (strstr(buf, "\"type\":\"status\"")) {
            build_status(reply, sizeof(reply));
            sendto(sock, reply, (int)strlen(reply), 0, (struct sockaddr *)&from, fromlen);
        }
    }
}
