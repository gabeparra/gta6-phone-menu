#define _POSIX_C_SOURCE 200809L
#include "http_server.h"
#include "stream_world.h"
#include "stream_trigger.h"
#include <arpa/inet.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// Local integration fixture. No game, platform loader, app profile or LAN listener.
typedef struct {
    TestWorld world; // First member, also used as the world's callback context.
    StreamEffects menu;
    StreamIpcBlock ipc;
    uint64_t now;
} Receiver;

static uint64_t clock_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) exit(2);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

static size_t route(void *ctx, const char *id, char *out, size_t cap)
{
    Receiver *r = ctx;
    return stream_request(&r->menu, id, r->now, world_plane, &r->world, out, cap);
}

static size_t catalog(void *ctx, char *out, size_t cap)
{
    Receiver *r = ctx;
    if (!r->menu.remote) return 0;
    return stream_trigger_catalog_json(&r->menu, r->menu.world != NULL, out, cap);
}

// Mock just the final gameplay submission. test_creator checks the real IPC.
static bool accept_creator(void *ctx, CreatorAction op, unsigned value, const char *text)
{
    (void)value;
    (void)text;
    return ctx && (unsigned)op < CREATOR_REMOTE_COUNT;
}

// Model the script clock and acknowledgements for the loopback contract.
static bool accept_power(void *ctx, StreamPower id, uint32_t ms, uint32_t value)
{
    Receiver *r = ctx;
    if (id >= SP_VEHICLE_CATAPULT && id < SP_COUNT) {
        ChaosSlot *q = &CHAOS_SLOT(&r->ipc, id);
        q->ack = ++q->seq;
        q->duration_ms = q->total_ms = ms;
        q->value = q->active_value = value;
        q->deadline_us = ms ? r->ipc.script_us + (uint64_t)ms * 1000 : 0;
        return true;
    }
    if ((unsigned)id >= SP_MAILBOX_COUNT) return false;
    PowerRequest *q = &r->ipc.requests[id];
    q->duration_ms = ms;
    q->value = value;
    r->ipc.powers[id].ack = ++q->seq;
    r->ipc.powers[id].deadline_us = ms ? r->ipc.script_us + (uint64_t)ms * 1000 : 0;
    return true;
}

static bool clear_powers(void *ctx)
{
    Receiver *r = ctx;
    memset(r->ipc.powers, 0, sizeof(r->ipc.powers));
    return true;
}

static size_t trigger(void *ctx, const char *json, char *out, size_t cap)
{
    Receiver *r = ctx;
    StreamTriggerOps ops = {.ctx = r, .creator = accept_creator};
    if (r->world.host.clear_powers) ops.power = accept_power;
    return stream_trigger_dispatch(&r->menu, &ops, r->now, world_plane, &r->world, json, out, cap);
}

static size_t status(void *ctx, char *out, size_t cap)
{
    Receiver *r = ctx;
    TestWorld *w = &r->world;
    char state[224];
    if (!stream_status_json(&r->menu, state, sizeof(state))) return 0;
    int n = snprintf(out, cap, "{\"simulated\":true,\"pin_required\":%s,\"stream\":%s,\"planes\":%u,"
                     "\"storm\":%s,\"water\":%.2f,\"dog\":%s,\"moves\":%u,\"lights\":%u,"
                     "\"restored\":%s", r->menu.pairing_pin[0] ? "true" : "false", state, w->planes,
                     w->current == w->host.storm ? "true" : "false", (double)w->height,
                     w->avatar.model == w->host.dog.model ? "true" : "false", w->moves, w->lights,
                     !r->menu.active && world_restored(w) ? "true" : "false");
    return stream_finish_status(&r->menu, &r->ipc, r->now, out, cap, n);
}

static void advance(Receiver *r, uint64_t now)
{
    while (r->now < now) {
        uint64_t dt = now - r->now > 16 ? 16 : now - r->now;
        r->now += dt;
        r->ipc.script_us += dt * 1000u;
        world_advance(&r->world, (float)dt / 1000);
        stream_tick(&r->menu, r->now);
    }
}

int main(int argc, char **argv)
{
    bool modules = argc == 2 && !strcmp(argv[1], "--modules");
    bool manual = modules || (argc == 2 && !strcmp(argv[1], "--clock"));
    bool plane_only = argc == 2 && !strcmp(argv[1], "--plane-only");
    if (!manual && !plane_only && !(argc == 2 && !strcmp(argv[1], "--serve"))) {
        fprintf(stderr, "Choose --serve for a simulated world or --plane-only for no world.\n");
        return 2;
    }
    Receiver r = {0};
    world_init(&r.world);
    if (modules) r.world.host.clear_powers = clear_powers;
    if (!stream_bind(&r.menu, plane_only ? NULL : &r.world.host) ||
        !stream_set_remote(&r.menu, true, 0)) return 1;
    PhoneHttp http = PHONE_HTTP_CLOSED;
    r.menu.allow_remote_props = r.menu.allow_remote_teleports = modules;
    http.required_pin = r.menu.pairing_pin;
    http.stream_cb = route;
    http.trigger_catalog_cb = catalog;
    http.trigger_cb = trigger;
    http.status_cb = status;
    http.ctx = &r;
    if (!phone_http_open(&http, INADDR_LOOPBACK, 0)) return 1;
    struct sockaddr_in addr = {0};
    socklen_t length = sizeof(addr);
    if (getsockname(http.listener, (struct sockaddr *)&addr, &length) ||
        ntohl(addr.sin_addr.s_addr) != INADDR_LOOPBACK) return 1;
    // The local test process stands in for the phone display and physical switch.
    printf("127.0.0.1:%u\nPIN: %s\n", (unsigned)ntohs(addr.sin_port), r.menu.pairing_pin);
    fflush(stdout);
    uint64_t start = clock_ms();
    struct pollfd input = {.fd = STDIN_FILENO, .events = POLLIN};
    while (!http.shutdown_requested && clock_ms() - start < 90000) {
        if (!manual) advance(&r, clock_ms() - start);
        phone_http_tick(&http);
        int ready = poll(&input, 1, 1);
        if (ready < 0) break;
        if (ready) {
            char line[32];
            if (!manual || !fgets(line, sizeof(line), stdin)) break;
            if (!strcmp(line, "on\n") || !strcmp(line, "off\n")) {
                if (!stream_set_remote(&r.menu, !strcmp(line, "on\n"), r.now)) break;
                printf("PIN: %s\n", r.menu.remote ? r.menu.pairing_pin : "Off");
                fflush(stdout);
                continue;
            }
            unsigned long dt = strtoul(line, NULL, 10);
            if (!dt || dt > 60000) break;
            advance(&r, r.now + dt);
            puts("advanced");
            fflush(stdout);
        }
    }
    phone_http_close(&http);
    bool idle = !r.menu.active;
    stream_set_remote(&r.menu, false, r.now);
    advance(&r, r.now + 6000);
    bool restored = world_restored(&r.world) && !r.menu.active;
    printf("idle_before_exit=%s planes=%u weather_writes=%u model_writes=%u "
           "water_writes=%u moves=%u lights=%u restored=%s\n", idle ? "yes" : "no",
           r.world.planes, r.world.weather_writes, r.world.model_writes,
           r.world.water_writes, r.world.moves, r.world.lights, restored ? "yes" : "no");
    return restored ? 0 : 1;
}
