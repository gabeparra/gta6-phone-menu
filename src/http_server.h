#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PHONE_HTTP_PORT = 9137,
    HTTP_REQUEST_MAX = 8192,
    HTTP_BUFFER_SIZE = 32768,
    HTTP_BODY_MAX = HTTP_BUFFER_SIZE - 512 // leaves room for the response headers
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
    // Borrowed live PIN buffer. NULL or an empty string disables pairing.
    const char *required_pin;

    size_t (*status_cb)(void *ctx, char *out, size_t cap);
    size_t (*phone_cb)(void *ctx, char *out, size_t cap);
    size_t (*ui_dump_cb)(void *ctx, char *out, size_t cap);
    size_t (*stats_cb)(void *ctx, char *out, size_t cap);
    // Runs over several game frames, so it is polled: called with start=true for a new request,
    // then start=false every tick until it returns a non-zero body length. It must always finish
    // on its own deadline; the server only drops the client if it does not.
    size_t (*max_stats_cb)(void *ctx, bool start, char *out, size_t cap);
    // Empty id requests the catalog. Remote control is opt-in.
    size_t (*stream_cb)(void *ctx, const char *id, char *out, size_t cap);
    // Unified POST /trigger JSON receiver envelope (GiftBridge Studio contract).
    size_t (*trigger_cb)(void *ctx, const char *json_body, char *out, size_t cap);
    // Extended capability catalog for GET /trigger/actions (GiftBridge Beta discovery).
    size_t (*trigger_catalog_cb)(void *ctx, char *out, size_t cap);
    int (*addon_cb)(void *ctx, const char *method, const char *path, char *out, size_t cap);
    bool (*cmd_cb)(void *ctx, const char *cmd, int val);
    // Debug builds only (PHONE_DEBUG_HTTP): GET /debug[/<query>] diagnostics for hardware bring-up.
    size_t (*debug_cb)(void *ctx, const char *query, char *out, size_t cap);
    void *ctx;
} PhoneHttp;

#define PHONE_HTTP_CLOSED ((PhoneHttp){.listener = -1, .client = -1})

bool phone_http_open(PhoneHttp *http, uint32_t address, uint16_t port);
void phone_http_tick(PhoneHttp *http);
void phone_http_close(PhoneHttp *http);

// Loopback HTTP/1.0 client for local add-ons.
// Requires a complete 200 response within one timeout budget. Pass NULL to discard the body.
bool phone_http_loopback_req(uint16_t port, const char *method, const char *path,
                             int timeout_ms, char *body_out, size_t body_cap);

// Distinguish an explicit refusal from a timeout when talking to local add-ons.
typedef enum {
    PHONE_REPLY_OK, PHONE_REPLY_DECLINED, PHONE_REPLY_UNREACHABLE,
    PHONE_REPLY_TIMEOUT, PHONE_REPLY_INVALID, PHONE_REPLY_IO
} PhoneReply;
PhoneReply phone_http_loopback_result(uint16_t port, const char *method, const char *path,
                                      int timeout_ms, char *body_out, size_t body_cap);

#endif
