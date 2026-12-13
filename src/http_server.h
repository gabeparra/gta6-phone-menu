#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PHONE_HTTP_PORT = 9137,
    HTTP_BUFFER_SIZE = 8192,
    HTTP_BODY_MAX = 7680 // leaves room for the response headers
};

typedef struct {
    int listener;
    int client;
    int ticks_left;
    size_t received;
    size_t response_size;
    size_t sent;
    char buffer[HTTP_BUFFER_SIZE];
    bool shutdown_requested;
    bool max_stats_pending; // response deferred until max_stats_cb has a result

    const char *log_ring;
    size_t log_ring_len;

    size_t (*status_cb)(void *ctx, char *out, size_t cap);
    size_t (*phone_cb)(void *ctx, char *out, size_t cap);
    size_t (*ui_dump_cb)(void *ctx, char *out, size_t cap);
    size_t (*stats_cb)(void *ctx, char *out, size_t cap);
    // Runs over several game frames, so it is polled: called with start=true for a new request,
    // then start=false every tick until it returns a non-zero body length. It must always finish
    // on its own deadline; the server only drops the client if it does not.
    size_t (*max_stats_cb)(void *ctx, bool start, char *out, size_t cap);
    bool (*cmd_cb)(void *ctx, const char *cmd, int val);
    void *ctx;
} PhoneHttp;

#define PHONE_HTTP_CLOSED ((PhoneHttp){.listener = -1, .client = -1})

bool phone_http_open(PhoneHttp *http, uint32_t address, uint16_t port);
void phone_http_tick(PhoneHttp *http);
void phone_http_close(PhoneHttp *http);

// Loopback HTTP/1.0 client for Flying Cars and Physique.
// Requires a complete 200 response within one timeout budget. Pass NULL to discard the body.
bool phone_http_loopback_req(uint16_t port, const char *method, const char *path,
                             int timeout_ms, char *body_out, size_t body_cap);

#endif
