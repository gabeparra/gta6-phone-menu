#define _POSIX_C_SOURCE 200809L
#include "http_server.h"
#include "vehicles.h"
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
    memset(out, ' ', cap);
    snprintf(out, cap, "{\"ok\":true");
    size_t n = strlen(out);
    out[n] = ' ';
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

int main(void)
{
    test_http_endpoints();
    test_commands();
    test_reply("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc", 4, true);
    test_reply("HTTP/1.0 200 OK\r\n\r\nabc", 4, true);
    test_reply("HTTP/1.1 500 Error\r\n\r\n 200 OK ", 16, false);
    test_reply("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nabc", 4, false);
    test_reply("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc", 3, false);
    test_reply("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nabc", 4, false);
    test_reply("HTTP/1.1 200 OK\r\nContent-Length: 3\r\nContent-Length: 3\r\n\r\nabc", 4, false);
    printf("test_http: %s (%d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_checks);
    return g_failures != 0;
}
