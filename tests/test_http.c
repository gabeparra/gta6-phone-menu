#define _POSIX_C_SOURCE 200809L
#include "http_server.h"
#include "vehicles.h"
#include "stream_effects.h"
#include "stream_trigger.h"
#include <poll.h>
#include <sys/wait.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int g_failures = 0;
static int g_checks = 0;

#define EXPECT(cond, ...)                                                       \
    do {                                                                        \
        g_checks++;                                                             \
        if (!(cond)) {                                                          \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                \
            fprintf(stderr, __VA_ARGS__);                                       \
            fprintf(stderr, "\n");                                              \
            g_failures++;                                                       \
        }                                                                       \
    } while (0)

// --- HTTP routing, single threaded like the payload's own loop ---

typedef struct {
    int reads;
    int starts;
    int polls;
    int polls_needed; // polls before the result is ready; negative = never
} HttpFake;

static size_t fake_stats(void *ctx, char *out, size_t cap)
{
    ((HttpFake *)ctx)->reads++;
    return (size_t)snprintf(out, cap, "{\"jason\":{}}");
}

static size_t fake_max(void *ctx, bool start, char *out, size_t cap)
{
    HttpFake *f = (HttpFake *)ctx;
    if (start) f->starts++;
    else f->polls++;
    if (f->polls_needed < 0 || f->polls < f->polls_needed)
        return 0u;
    // Larger than the old 4 KiB buffer, like a full before/after response can be.
    if (!out || cap <= 6000) return 0;
    static const char prefix[] = "{\"ok\":true";
    memset(out, ' ', 6000);
    memcpy(out, prefix, sizeof(prefix) - 1);
    out[5999] = '}';
    out[6000] = '\0';
    return 6000u;
}

static int http_connect(const PhoneHttp *srv)
{
    struct sockaddr_in sa;
    socklen_t len = sizeof(sa);
    if (getsockname(srv->listener, (struct sockaddr *)&sa, &len) != 0)
        return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd >= 0 && connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

// Sends one request and ticks the server until it closes the connection. Returns ticks used.
static int http_exchange(PhoneHttp *srv, const char *req, char *resp, size_t cap)
{
    int fd = http_connect(srv);
    EXPECT(fd >= 0 && send(fd, req, strlen(req), 0) == (ssize_t)strlen(req), "client send");
    int ticks = 0;
    size_t got = 0;
    for (; ticks < 5000; ++ticks) {
        phone_http_tick(srv);
        ssize_t n = recv(fd, resp + got, cap - 1 - got, MSG_DONTWAIT);
        if (n > 0) got += (size_t)n;
        if (n == 0) break;
    }
    resp[got] = '\0';
    close(fd);
    return ticks;
}

static void test_http_endpoints(void)
{
    static char resp[16384];
    HttpFake f = { 0, 0, 0, 0 };
    PhoneHttp srv = PHONE_HTTP_CLOSED;
    srv.stats_cb = fake_stats;
    srv.max_stats_cb = fake_max;
    srv.ctx = &f;
    EXPECT(phone_http_open(&srv, INADDR_LOOPBACK, 0), "open ephemeral port");

    (void)http_exchange(&srv, "GET /stats HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, " 200 OK") && strstr(resp, "{\"jason\":{}}") && f.reads == 1, "GET /stats: %s", resp);

    // Only POST /stats/max may ever start an apply.
    static const char *const denied[] = {
        "GET /stats/max HTTP/1.1\r\n\r\n", "PUT /stats/max HTTP/1.1\r\n\r\n",
        "POST /stats HTTP/1.1\r\n\r\n", "POST /stats/maxx HTTP/1.1\r\n\r\n"
    };
    for (size_t i = 0; i < sizeof(denied) / sizeof(denied[0]); ++i) {
        (void)http_exchange(&srv, denied[i], resp, sizeof(resp));
        EXPECT(strstr(resp, " 404 ") != NULL, "%s -> %s", denied[i], resp);
    }
    EXPECT(f.starts == 0 && f.polls == 0 && f.reads == 1, "GET and unknown routes never apply");

    // Immediate result (error path), then one that needs more ticks than a normal client gets.
    (void)http_exchange(&srv, "POST /stats/max HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, " 200 OK") && f.starts == 1 && f.polls == 0, "immediate result");
    f = (HttpFake){ 0, 0, 0, 500 };
    (void)http_exchange(&srv, "POST /stats/max HTTP/1.1\r\nContent-Length: 0\r\n\r\n", resp, sizeof(resp));
    const char *body = strstr(resp, "\r\n\r\n");
    EXPECT(f.starts == 1 && f.polls == 500, "started once, polled to completion (%d/%d)", f.starts, f.polls);
    EXPECT(strstr(resp, "Content-Length: 6000\r\n") && body && strlen(body + 4) == 6000u &&
           body[4 + 5999] == '}', "6000-byte body arrives whole");

    // A job that never ends cannot hold the server forever, and the next request starts clean.
    f = (HttpFake){ 0, 0, 0, -1 };
    int ticks = http_exchange(&srv, "POST /stats/max HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(ticks > 2000 && ticks < 5000 && strstr(resp, " 504 "), "stuck job returns timeout after %d ticks", ticks);
    EXPECT(!srv.max_stats_pending, "pending flag cleared on drop");
    (void)http_exchange(&srv, "GET /stats HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, " 200 OK") && f.reads == 1, "server still serves");
    phone_http_close(&srv);
}

typedef struct {
    int calls;
    int value;
    char name[16];
} Command;

static bool record_command(void *ctx, const char *name, int value)
{
    Command *cmd = ctx;
    cmd->calls++;
    cmd->value = value;
    snprintf(cmd->name, sizeof(cmd->name), "%s", name);
    return strcmp(name, "open") != 0;
}

static size_t too_big(void *ctx, char *out, size_t cap)
{
    (void)ctx;
    (void)out;
    return cap;
}

static size_t record_request(void *ctx, const char *arg, char *out, size_t cap)
{
    (void)arg;
    ++((Command *)ctx)->calls;
    return (size_t)snprintf(out, cap, "{\"ok\":true}\n");
}

static size_t record_catalog(void *ctx, char *out, size_t cap)
{
    return record_request(ctx, "", out, cap);
}

static void expect_unauthorized(PhoneHttp *srv, const char *req)
{
    char resp[1024];
    http_exchange(srv, req, resp, sizeof(resp));
    const char *body = strstr(resp, "\r\n\r\n");
    EXPECT(strstr(resp, "HTTP/1.1 401 Unauthorized\r\n") && strstr(resp, "Content-Type: application/json\r\n") &&
           body && !strcmp(body + 4, "{\"error\":\"pin required or invalid\",\"pin_required\":true}\n"),
           "expected PIN challenge for %s, got %s", req, resp);
}

static void test_pairing(void)
{
    PhoneHttp srv = PHONE_HTTP_CLOSED;
    Command cmd = {0};
    srv.ctx = &cmd;
    srv.required_pin = "482917";
    srv.cmd_cb = record_command;
    srv.stream_cb = srv.trigger_cb = record_request;
    srv.trigger_catalog_cb = record_catalog;
    srv.debug_cb = record_request;
    EXPECT(phone_http_open(&srv, INADDR_LOOPBACK, 0), "open pairing server");
    if (srv.listener < 0) return;

    char req[512], resp[1024];
    http_exchange(&srv, "GET /status HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "200 OK") && strstr(resp, "\"pin_required\":true") &&
           !strstr(resp, srv.required_pin) && !strstr(resp, "debug_pin"), "public status without PIN");

    const char *routes[] = {
        "POST /trigger", "GET /trigger/actions", "GET /actions", "POST /actions/hurricane",
        "PUT /phone/vehicle/1", "PUT /shutdown"
    };
    const char *credentials[] = {
        "", "X-GiftBridge-Pin: 482916\r\n", "Authorization: Bearer 582917\r\n",
        "x-GiFtBrIdGe-pIn:\t 482917 \t\r\n", "aUtHoRiZaTiOn:  bEaReR  482917  \r\n"
    };
    for (size_t r = 0; r < sizeof(routes) / sizeof(*routes); ++r) {
        for (size_t i = 0; i < sizeof(credentials) / sizeof(*credentials); ++i) {
            int before = cmd.calls;
            snprintf(req, sizeof(req), "%s HTTP/1.1\r\nContent-Type: application/json\r\n%s"
                     "Content-Length: 2\r\n\r\n{}", routes[r], credentials[i]);
            if (i < 3) {
                expect_unauthorized(&srv, req);
                EXPECT(cmd.calls == before && !srv.shutdown_requested, "no dispatch for %s", routes[r]);
            } else {
                http_exchange(&srv, req, resp, sizeof(resp));
                bool shutdown = !strcmp(routes[r], "PUT /shutdown");
                EXPECT(strstr(resp, "200 OK") && cmd.calls == before + !shutdown &&
                       srv.shutdown_requested == shutdown, "valid header %zu for %s: %s", i, routes[r], resp);
                srv.shutdown_requested = false;
            }
        }
    }
    const char *invalid[] = {
        "X-GiftBridge-Pin:", "X-GiftBridge-Pin: 48291", "X-GiftBridge-Pin: 4829170",
        "X-GiftBridge-Pin: 482917 extra", "X-GiftBridge-Pin: 482 917", "Other: X-GiftBridge-Pin: 482917",
        "Authorization: 482917", "Authorization: Basic 482917", "Authorization: Bearer482917",
        "Authorization: Bearer 482917x", "X-GiftBridge-Pin: 482917\r\nX-GiftBridge-Pin: 000000",
        "Authorization: Bearer 000000\r\nX-GiftBridge-Pin: 482917"
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i) {
        snprintf(req, sizeof(req), "PUT /shutdown HTTP/1.1\r\n%s\r\n\r\n", invalid[i]);
        expect_unauthorized(&srv, req);
    }
    expect_unauthorized(&srv, "PUT /shutdown HTTP/1.1\r\nContent-Length: 26\r\n\r\nX-GiftBridge-Pin: 482917\r\n");
    EXPECT(!srv.shutdown_requested, "invalid headers cannot shut down the server");
    expect_unauthorized(&srv, "POST /phone/vehicle/1 HTTP/1.1\r\n\r\n");
    expect_unauthorized(&srv, "PUT /phone/cmd/open/1 HTTP/1.1\r\n\r\n");
    expect_unauthorized(&srv, "POST /stats/max HTTP/1.1\r\n\r\n");
    expect_unauthorized(&srv, "GET /log HTTP/1.1\r\n\r\n");
    expect_unauthorized(&srv, "GET /debug/allow HTTP/1.1\r\n\r\n");
#ifdef PHONE_DEBUG_HTTP
    http_exchange(&srv, "GET /debug HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "200 OK"), "public debug snapshot for QA");
#else
    http_exchange(&srv, "GET /debug HTTP/1.1\r\nX-GiftBridge-Pin: 482917\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "404 Not Found"), "no debug route in release");
#endif
    http_exchange(&srv, "POST /trigger HTTP/1.1\r\nX-GiftBridge-Pin: 482917\r\n"
                  "Content-Type: application/json\r\nOrigin: null\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "403 Forbidden"), "pairing preserves browser-origin rejection");
    http_exchange(&srv, "PUT /phone/vehicle/1 HTTP/1.0\nX-GiftBridge-Pin:482917\n\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "200 OK") && !strcmp(cmd.name, "vehicle") && cmd.value == 1, "LF-only PIN");
    srv.required_pin = "";
    http_exchange(&srv, "GET /status HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "200 OK") && strstr(resp, "\"pin_required\":false"), "unpaired status");
    http_exchange(&srv, "PUT /shutdown HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "200 OK") && srv.shutdown_requested, "reload when streaming is off");
    phone_http_close(&srv);
}

static void test_commands(void)
{
    PhoneHttp srv = PHONE_HTTP_CLOSED;
    Command cmd = {0};
    char resp[HTTP_BUFFER_SIZE], req[128];
    srv.cmd_cb = record_command;
    srv.ctx = &cmd;
    EXPECT(phone_http_open(&srv, INADDR_LOOPBACK, 0), "open ephemeral port");
    if (srv.listener < 0) return;
    const char *bad[] = {
        "vehicle/0", "vehicle/252", "cheat/0", "cheat/62", "font/41", "open/2", "saveguard/-1",
        "cheatunlock/3", "open/", "font/+2", "cheat/1x", "vehicle/1/2", "unknown/0",
        "vehicle/4294967297", "vehicle/18446744073709551617"
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        snprintf(req, sizeof(req), "PUT /phone/%s HTTP/1.1\r\n\r\n", bad[i]);
        http_exchange(&srv, req, resp, sizeof(resp));
        EXPECT(strstr(resp, " 400 ") && cmd.calls == 0, "rejected %s", bad[i]);
    }
    const char *wrong[] = { "GET /shutdown", "POST /phone/open/1", "PUT /stats", "GET /phone/cheat/1" };
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) {
        snprintf(req, sizeof(req), "%s HTTP/1.0\r\n\r\n", wrong[i]);
        http_exchange(&srv, req, resp, sizeof(resp));
        EXPECT(strstr(resp, " 404 ") && !srv.shutdown_requested && !cmd.calls, "%s", wrong[i]);
    }

    int fd = http_connect(&srv);
    char first[96];
    snprintf(first, sizeof(first), "PUT /phone/vehicle/%d HTTP/1.1\r\nHost: localhost\r\n", vehicle_count());
    EXPECT(fd >= 0 && send(fd, first, strlen(first), 0) == (ssize_t)strlen(first), "first fragment");
    phone_http_tick(&srv);
    EXPECT(!cmd.calls && srv.client >= 0, "incomplete header did not execute");
    EXPECT(send(fd, "\r\n", 2, 0) == 2, "final fragment");
    phone_http_tick(&srv);
    EXPECT(cmd.calls == 1 && cmd.value == vehicle_count() && !strcmp(cmd.name, "vehicle"), "one command after header");
    close(fd);

    fd = http_connect(&srv);
    const char nul[] = "PUT /shutdown HTTP/1.1\0\r\n\r\n";
    EXPECT(fd >= 0 && send(fd, nul, sizeof(nul)-1, 0) == (ssize_t)sizeof(nul)-1, "embedded NUL");
    phone_http_tick(&srv);
    EXPECT(!srv.shutdown_requested && srv.client < 0, "embedded NUL cannot trigger shutdown");
    close(fd);

    const char *good[] = { "cheat/61", "saveguard/0", "cheatunlock/1", "font/40", "font/0" };
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); ++i) {
        snprintf(req, sizeof(req), "PUT /phone/%s HTTP/1.1\r\n\r\n", good[i]);
        http_exchange(&srv, req, resp, sizeof(resp));
        EXPECT(strstr(resp, " 200 ") && cmd.calls == (int)i + 2, "accepted %s", good[i]);
    }
    http_exchange(&srv, "PUT /phone/open/1 HTTP/1.0\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, " 409 ") && !strcmp(cmd.name, "open"), "unavailable command");
    srv.log_ring = "sample";
    srv.log_ring_len = 6;
    http_exchange(&srv, "GET /log HTTP/1.0\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "\r\n\r\nsample"), "log read");
    http_exchange(&srv, "GET /ui HTTP/1.0\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "(not attached)"), "UI when detached");
    http_exchange(&srv, "GET /phone HTTP/1.0\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "\"phone_open\":false"), "phone when detached");
    srv.status_cb = too_big;
    http_exchange(&srv, "GET /status HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, " 500 ") && strstr(resp, "response too large"), "no truncated success");
    phone_http_close(&srv);
}

static void test_reply(const char *reply, size_t cap, bool expected)
{
    PhoneHttp srv = PHONE_HTTP_CLOSED;
    EXPECT(phone_http_open(&srv, INADDR_LOOPBACK, 0), "open loopback peer");
    if (srv.listener < 0) return;
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    EXPECT(getsockname(srv.listener, (struct sockaddr *)&addr, &len) == 0, "port");
    pid_t pid = fork();
    EXPECT(pid >= 0, "fork");
    if (pid == 0) {
        phone_http_close(&srv);
        char out[16];
        bool ok = phone_http_loopback_req(ntohs(addr.sin_port), "GET", "/status", 500, out, cap);
        _exit(ok == expected && (ok ? !strcmp(out, "abc") : out[0] == '\0') ? 0 : 1);
    }
    if (pid > 0) {
        struct pollfd p = {srv.listener, POLLIN, 0};
        EXPECT(poll(&p, 1, 1000) == 1, "peer connected");
        int fd = accept(srv.listener, NULL, NULL);
        char buf[256];
        if (fd >= 0) {
            EXPECT(recv(fd, buf, sizeof(buf), 0) > 0, "request");
            EXPECT(send(fd, reply, strlen(reply), 0) == (ssize_t)strlen(reply), "reply");
            close(fd);
        }
        int status = 0;
        EXPECT(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status),
               "response validation failed for %s", reply);
    }
    phone_http_close(&srv);
}

typedef struct { StreamEffects state; int planes; } StreamFixture;
static bool plane_once(void *ctx)
{
    ++((StreamFixture *)ctx)->planes;
    return true;
}

static size_t stream_route(void *ctx, const char *id, char *out, size_t cap)
{
    return stream_request(&((StreamFixture *)ctx)->state, id, 10000, plane_once, ctx, out, cap);
}

static void test_stream_routes(void)
{
    StreamFixture f = {0};
    StreamEffects *s = &f.state;
    char state[224];
    EXPECT(stream_status_json(s, state, sizeof(state)) &&
           strstr(state, "\"last_check\":\"plane_only\"") && strstr(state, "\"backend\":\"local\"") &&
           strstr(state, "\"companion\":false") && strstr(state, "\"phase\":\"idle\""),
           "startup has no phantom gameplay adapter");
    EXPECT(!stream_status_json(s, state, 16), "never expose a truncated state");
    EXPECT(!stream_available(s, FX_NONE) && !stream_available(s, FX_COUNT) &&
           !stream_available(s, (StreamId)-1), "unknown action IDs");
    for (int id = 1; id < FX_COUNT; ++id)
        EXPECT(stream_available(s, (StreamId)id) == (id == FX_PLANE), "empty scene ID %d", id);
    char resp[2048];
    PhoneHttp srv = PHONE_HTTP_CLOSED;
    srv.stream_cb = stream_route;
    srv.ctx = &f;
    EXPECT(phone_http_open(&srv, INADDR_LOOPBACK, 0), "open stream test port");
    http_exchange(&srv, "GET /actions HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "409 Conflict"), "no access until explicitly enabled");
    http_exchange(&srv, "POST /actions/plane HTTP/1.1\r\nContent-Type: application/json\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "409 Conflict") && !f.planes, "locked plane");
    EXPECT(stream_set_remote(s, true, 0), "opt in");
    const VehicleEntry *dodo = vehicle_by_id(FX_PLANE_ID);
    EXPECT(dodo && dodo->is_aircraft && !strcmp(dodo->name, "Dodo"), "plane ID still maps to Dodo");
    const char *headers[] = {"", "Content-Type: text/plain\r\n", "Content-Type: application/json\r\nOrigin: null\r\n",
                             "Origin: http://example.test\r\nContent-Type: application/json\r\n",
                             "Content-Type: application/jsonp\r\n", "Content-Type: application/json\r\nTransfer-Encoding: chunked\r\n"};
    for (size_t i = 0; i < sizeof(headers) / sizeof(*headers); i++) {
        char req[192];
        snprintf(req, sizeof(req), "POST /actions/plane HTTP/1.1\r\n%s\r\n", headers[i]);
        http_exchange(&srv, req, resp, sizeof(resp));
        EXPECT(strstr(resp, "403 Forbidden") && !f.planes, "reject web form %zu", i);
    }
    http_exchange(&srv, "GET /actions HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "\"plane\"") && !strstr(resp, "\"dog\""), "only native plane on standalone");
    const char *timed[] = {"hurricane", "meteor-traffic", "vortex", "water", "dog", "clear"};
    for (size_t i = 0; i < sizeof(timed)/sizeof(*timed); ++i) {
        char req[196];
        snprintf(req, sizeof(req), "POST /actions/%s HTTP/1.1\r\nContent-Type: application/json\r\nContent-Length: 2\r\n\r\n{}", timed[i]);
        http_exchange(&srv, req, resp, sizeof(resp));
        EXPECT(strstr(resp, "409 Conflict") && !f.planes && !s->active, "missing action %s", timed[i]);
    }
    EXPECT(!stream_catalog(s, resp, 25), "truncation rejected");
    const char *deny[] = {"GET /actions/plane", "POST /actions", "POST /actions/",
                          "POST /actions/plane/1", "POST /actions/plane?x=1", "PUT /actions/plane",
                          "POST /actions/water", "POST /actions/clear"};
    for (size_t i=0; i<sizeof(deny)/sizeof(*deny); i++) {
        char req[128];
        snprintf(req, sizeof(req), "%s HTTP/1.0\r\nContent-Type: application/json\r\n\r\n", deny[i]);
        http_exchange(&srv, req, resp, sizeof(resp));
        EXPECT(!strstr(resp, "200 OK") && !f.planes, "deny %s", deny[i]);
    }
    for (int i = 0; i < 2; ++i) {
        http_exchange(&srv, "POST /actions/plane HTTP/1.1\r\nContent-Type: application/json\r\nContent-Length: 2\r\n\r\n{}", resp, sizeof(resp));
        EXPECT(strstr(resp, i ? "409 Conflict" : "\"ok\":true") && f.planes == 1, "one plane per cooldown");
    }
    EXPECT(!stream_run(s, FX_PLANE, 39999, plane_once, &f), "manual request shares cooldown");
    EXPECT(stream_run(s, FX_PLANE, 40000, plane_once, &f) && f.planes == 2, "cooldown expires");
    EXPECT(stream_set_remote(s, false, 80000) && !s->remote, "disarm");
    http_exchange(&srv, "GET /actions HTTP/1.1\r\n\r\n", resp, sizeof(resp));
    EXPECT(strstr(resp, "409 Conflict") && f.planes == 2, "no discovery after disarm");
    phone_http_close(&srv);
}

typedef struct {
    int calls;
    char last_body[512];
    bool allow;
} TriggerFixture;

static size_t fake_trigger(void *ctx, const char *body, char *out, size_t cap)
{
    TriggerFixture *f = ctx;
    ++f->calls;
    snprintf(f->last_body, sizeof(f->last_body), "%s", body ? body : "");
    if (!f->allow) return 0;
    return (size_t)snprintf(out, cap, "{\"ok\":true,\"echo\":%zu}\n", strlen(f->last_body));
}

static size_t fake_trigger_cat(void *ctx, char *out, size_t cap)
{
    TriggerFixture *f = ctx;
    if (!f->allow) return 0;
    StreamEffects s = {.remote = true, .supported = FX_TIMED_MASK};
    return stream_trigger_catalog_json(&s, true, out, cap);
}

static size_t large_catalog(void *ctx, char *out, size_t cap)
{
    (void)ctx;
    if (cap < 16) return 0;
    size_t len = 12;
    memcpy(out, "{\"actions\":[", len);
    for (unsigned i = 0; i < 128; ++i) {
        int n = snprintf(out + len, cap - len,
                         "%s{\"id\":\"sandbox_action_%03u\",\"label\":\"Extended vehicle customization\","
                         "\"labelPt\":\"Personalizacao estendida de veiculos\",\"params\":[\"style\",\"slot\"]}",
                         i ? "," : "", i);
        if (n < 0 || (size_t)n >= cap - len) return 0;
        len += (size_t)n;
    }
    if (cap - len < 4) return 0;
    memcpy(out + len, "]}\n", 4);
    return len + 3;
}

static void test_trigger_route(void)
{
    PhoneHttp http = PHONE_HTTP_CLOSED;
    TriggerFixture f = {.allow = true};
    http.ctx = &f;
    http.trigger_cb = fake_trigger;
    http.trigger_catalog_cb = fake_trigger_cat;
    EXPECT(phone_http_open(&http, INADDR_LOOPBACK, 0), "open trigger server");
    if (http.listener < 0) return;

    char resp[HTTP_BUFFER_SIZE];
    const char *payload = "{\"action\":\"random_color\",\"sender\":\"Mia\"}";
    char req[512];
    snprintf(req, sizeof(req),
             "POST /trigger HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\n"
             "Content-Length: %zu\r\n\r\n%s",
             strlen(payload), payload);
    EXPECT(http_exchange(&http, req, resp, sizeof(resp)) > 0, "trigger ok");
    EXPECT(strstr(resp, "200 OK") && strstr(resp, "\"ok\":true"), "trigger 200: %s", resp);
    EXPECT(f.calls == 1 && !strcmp(f.last_body, payload), "trigger body matched");

    // Browser Origin header must be blocked (403 Forbidden)
    snprintf(req, sizeof(req),
             "POST /trigger HTTP/1.1\r\nOrigin: http://evil.local\r\nContent-Type: application/json\r\n"
             "Content-Length: %zu\r\n\r\n%s",
             strlen(payload), payload);
    EXPECT(http_exchange(&http, req, resp, sizeof(resp)) > 0, "trigger origin blocked");
    EXPECT(strstr(resp, "403 Forbidden") && f.calls == 1, "trigger 403: %s", resp);

    // Oversized Content-Length must be rejected (413)
    EXPECT(http_exchange(&http,
                         "POST /trigger HTTP/1.1\r\nContent-Type: application/json\r\n"
                         "Content-Length: 9999\r\n\r\n{}",
                         resp, sizeof(resp)) > 0,
           "trigger oversized");
    EXPECT(strstr(resp, "413 Payload Too Large") && f.calls == 1, "trigger 413: %s", resp);

    // Refusal from callback -> 409 Conflict
    f.allow = false;
    snprintf(req, sizeof(req),
             "POST /trigger HTTP/1.1\r\nContent-Type: application/json\r\n"
             "Content-Length: %zu\r\n\r\n%s",
             strlen(payload), payload);
    EXPECT(http_exchange(&http, req, resp, sizeof(resp)) > 0, "trigger refused");
    EXPECT(strstr(resp, "409 Conflict") && f.calls == 2, "trigger 409: %s", resp);

    // Extended catalog GET /trigger/actions -> 200 when allowed, 409 when refused
    f.allow = true;
    EXPECT(http_exchange(&http, "GET /trigger/actions HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n",
                         resp, sizeof(resp)) > 0, "trigger catalog ok");
    EXPECT(strstr(resp, "200 OK") && strstr(resp, "\"super_jump\"") &&
           strstr(resp, "\"random_outfit\"") && strstr(resp, "\"raining_animals\"") &&
           strstr(resp, "\"params\":[\"count\"]") && strstr(resp, "\"spawn_garage_car\"") &&
           strstr(resp, "\"sync_clock\"") && strstr(resp, "\"banner_alert\"") && strstr(resp, "\"play_cue\"") &&
           strstr(resp, "\"params\":[\"cue\"]}]}\n"), "complete trigger catalog");
    http.trigger_catalog_cb = large_catalog;
    char expected[HTTP_BODY_MAX], header[64];
    size_t len = large_catalog(NULL, expected, sizeof(expected));
    snprintf(header, sizeof(header), "Content-Length: %zu\r\n", len);
    EXPECT(len > 16384 && http_exchange(&http, "GET /trigger/actions HTTP/1.1\r\n\r\n",
           resp, sizeof(resp)) > 0, "128-action catalog");
    const char *body = strstr(resp, "\r\n\r\n");
    EXPECT(strstr(resp, "200 OK") && strstr(resp, header) && body && !strcmp(body + 4, expected) &&
           strstr(resp, "sandbox_action_127"), "complete body and final action");
    printf("HTTP catalog capacity: 128 actions, %zu bytes (body limit %d)\n", len, HTTP_BODY_MAX);
    http.trigger_catalog_cb = fake_trigger_cat;
    f.allow = false;
    EXPECT(http_exchange(&http, "GET /trigger/actions HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n",
                         resp, sizeof(resp)) > 0, "trigger catalog refused");
    EXPECT(strstr(resp, "409 Conflict"), "trigger catalog 409: %s", resp);

    phone_http_close(&http);
}

int main(void)
{
    test_pairing();
    test_stream_routes();
    test_trigger_route();
    test_http_endpoints();
    test_commands();
    test_reply("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc", 4, true);
    test_reply("HTTP/1.0 200 OK\r\n\r\nabc", 4, true);
    test_reply("HTTP/1.0 409 Conflict\r\nContent-Length: 3\r\n\r\nabc", 4, false);
    test_reply("HTTP/1.1 500 Error\r\n\r\n 200 OK ", 16, false);
    test_reply("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nabc", 4, false);
    test_reply("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc", 3, false);
    test_reply("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nabc", 4, false);
    test_reply("HTTP/1.1 200 OK\r\nContent-Length: 3\r\nContent-Length: 3\r\n\r\nabc", 4, false);
    printf("test_http: %s (%d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_checks);
    return g_failures != 0;
}
