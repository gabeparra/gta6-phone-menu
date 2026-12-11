#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { PHONE_HTTP_PORT = 9137 };

typedef struct {
    int listener;
    int client;
    int ticks_left;
    size_t received;
    size_t response_size;
    size_t sent;
    char buffer[4096];
    bool shutdown_requested;

    const char *log_ring;
    size_t log_ring_len;

    size_t (*status_cb)(void *ctx, char *out, size_t cap);
    size_t (*phone_cb)(void *ctx, char *out, size_t cap);
    size_t (*ui_dump_cb)(void *ctx, char *out, size_t cap);
    bool (*cmd_cb)(void *ctx, const char *cmd, int val);
    void *ctx;
} PhoneHttp;

#define PHONE_HTTP_CLOSED ((PhoneHttp){.listener = -1, .client = -1})

bool phone_http_open(PhoneHttp *http, uint32_t address, uint16_t port);
void phone_http_tick(PhoneHttp *http);
void phone_http_close(PhoneHttp *http);

// Short-timeout loopback HTTP/1.0 client for optional Flying Cars add-on (127.0.0.1:9136).
// Returns true and copies the HTTP body into body_out on 200 OK; never blocks longer than timeout_ms.
bool phone_http_loopback_req(uint16_t port, const char *method, const char *path,
                             int timeout_ms, char *body_out, size_t body_cap);

#endif
