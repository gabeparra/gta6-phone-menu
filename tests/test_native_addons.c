#include "native_addons.h"
#include "gta6_offsets.h"
#include "stream_trigger.h"

#include <arpa/inet.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(c) do { ++checks; if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
static NativeAddons native;
static AddonState menu;
static PhysApp app;
static char body[HTTP_BODY_MAX];
static PhoneReply availability = PHONE_REPLY_UNREACHABLE;
static int puts_sent, posts_sent;
static bool enabled;

static PhoneReply standalone(uint16_t port, const char *method, const char *path, int timeout,
                             char *out, size_t cap)
{
    (void)timeout;
    if (availability != PHONE_REPLY_OK) return availability;
    if (port == FLYING_CARS_HTTP_PORT) {
        if (!strcmp(method, "PUT")) {
            ++puts_sent;
            enabled = !strcmp(path, "/toggle/flight/1");
        }
        snprintf(out, cap, "{\"source\":\"gta6-ps5\",\"lift\":1,\"thrust\":1,\"drag\":1,\"enabled\":%s}",
                 enabled ? "true" : "false");
    } else if (port == PHYSIQUE_HTTP_PORT) {
        if (!strcmp(method, "POST")) {
            ++posts_sent;
            snprintf(out, cap, "{\"failed\":0}");
        } else snprintf(out, cap, "{\"mod\":\"gta6-physique\",\"attached\":true,\"fat_tier\":\"plus\"}");
    } else return PHONE_REPLY_INVALID;
    return PHONE_REPLY_OK;
}

#define BASE UINT64_C(0x700000000)
static uint8_t slab[16384], stock[sizeof(slab)];

static bool read_mem(void *ctx, uint64_t addr, void *dst, size_t len)
{
    (void)ctx;
    if (len > sizeof(slab) || addr - BASE > sizeof(slab) - len) return false;
    memcpy(dst, &slab[addr - BASE], len);
    return true;
}

static bool write_mem(void *ctx, uint64_t addr, const void *src, size_t len)
{
    (void)ctx;
    if (len != 4 || addr - BASE > sizeof(slab) - len) return false;
    memcpy(&slab[addr - BASE], src, len);
    return true;
}

static void fixture(void)
{
    StreamIpcBlock snap = {.in_gameplay = 1};
    CHECK(!native_physique_ready(&snap));
    snap.script_ticks = 1;
    snap.player_ped_ptr = BASE;
    CHECK(!native_physique_ready(&snap));
    snap.player_model = GTA6_STORY_MODEL_A;
    CHECK(native_physique_ready(&snap));
    snap.player_model = GTA6_STORY_MODEL_B;
    CHECK(native_physique_ready(&snap));
    snap.in_gameplay = 0;
    CHECK(!native_physique_ready(&snap));
    CHECK(phys_app_init(&app));
    app.mem = (PhysMem){NULL, read_mem, write_mem, NULL};
    phys_app_attach(&app, 101, BASE);
    memset(slab, 0xcd, sizeof(slab));
    size_t off = 4096;
    for (unsigned i = 0; i < PHYS_BODY_COUNT; ++i) {
        const PhysBodyControl *c = phys_body_control(i);
        const PhysiqueSlider *slider = addons_phys_slider_by_idx(i);
        CHECK(phys_body_find(slider->key) >= 0);
        CHECK(slider->is_signed == (phys_body_control(phys_body_find(slider->key))->less_hash != 0u));
        float value = 0.20f;
        memcpy(slab + off, &c->more_hash, 4);
        memcpy(slab + off + 4, &value, 4);
        off += 8;
        if (c->less_hash) {
            memcpy(slab + off, &c->less_hash, 4);
            memset(slab + off + 4, 0, 4);
            off += 8;
        }
    }
    memcpy(stock, slab, sizeof(slab));
    phys_heap_begin(&app.heap, BASE);
    CHECK(phys_heap_feed(&app.heap, BASE, slab, sizeof(slab)));
    phys_heap_finalize(&app.heap, &app.mem);
    CHECK(app.heap.verified_clusters == 1 && app.heap.slot_count == 55);
    addons_init(&menu);
    native_addons_init(&native, &menu, &app, standalone);
    native.flight_ready = true;
    native_flight_poll(&native, false);
    native_physique_poll(&native);
    CHECK(menu.fly.builtin && menu.phys.builtin && menu.phys.float_slots == 55);
}

static int request(const char *method, const char *path)
{
    return native_addon_request(&native, method, path, body, sizeof(body));
}

static void controls(void)
{
    CHECK(request("PUT", "/flight/toggle/flight/1") == 200 && menu.fly.enabled);
    CHECK(request("PUT", "/flight/toggle/npc_float/1") == 200 && native.flight.npc_float);
    CHECK(request("PUT", "/flight/toggle/soft_landing/0") == 200 && !menu.fly.soft_landing);
    CHECK(request("PUT", "/flight/tuning/lift/1.65") == 200 && menu.fly.lift == 1.65f);
    CHECK(request("PUT", "/flight/tuning/drag/nan") == 400 && menu.fly.drag == 1.f);
    for (int i = 0; i < FLY_PRESET_COUNT; ++i) {
        const FlyingCarsPreset *p = addons_flying_preset(i);
        char path[64];
        snprintf(path, sizeof(path), "/flight/preset/%d", i);
        CHECK(request("PUT", path) == 200);
        CHECK(menu.fly.lift == p->lift && menu.fly.drag == p->drag && menu.fly.thrust == p->thrust);
    }
    CHECK(request("PUT", "/flight/preset/4") == 400);
    FlyingCarsAddon f;
    CHECK(request("GET", "/flight/status") == 200 && addons_parse_flying_cars_json(body, &f));
    CHECK(f.attached && f.enabled && f.npc_float && f.drag == menu.fly.drag);
    CHECK(request("POST", "/physique/fat?tier=heavy") == 200);
    CHECK(request("POST", "/physique/muscle?tier=hulk") == 200);
    CHECK(menu.phys.modified_entries > 0 && !strcmp(menu.phys.muscle_tier, "hulk"));
    CHECK(!strcmp(menu.phys.fat_tier, "heavy") && memcmp(stock, slab, sizeof(slab)));
    CHECK(request("GET", "/physique/controls") == 200 && strstr(body, "\"count\":36"));
    for (unsigned i = 0; i < PHYS_SLIDER_COUNT; ++i) {
        const PhysiqueSlider *slider = addons_phys_slider_by_idx(i);
        char path[128];
        float v = slider->is_signed ? -0.75f : 1.25f;
        snprintf(path, sizeof(path), "/physique/body?control=%s&value=%.2f", slider->key, v);
        CHECK(request("POST", path) == 200);
        CHECK(menu.phys.body_set[i] && menu.phys.body_cur[i] == v);
    }
    PhysiqueAddon p;
    CHECK(request("GET", "/physique/status") == 200 && addons_parse_physique_json(body, &p));
    CHECK(p.modified_entries == menu.phys.modified_entries && p.modified_entries > 0);
    CHECK(request("POST", "/physique/reset") == 200 && !menu.phys.modified_entries);
    CHECK(!memcmp(stock, slab, sizeof(slab)));
    CHECK(request("GET", "/physique/peek?addr=0") == 404);
    CHECK(request("PUT", "/physique/shutdown") == 404);
    CHECK(request("GET", "/physique/fat?tier=heavy") == 405);
    CHECK(request("PUT", "/flight/shutdown") == 404);
}

static void coexistence(void)
{
    CHECK(request("POST", "/physique/fat?tier=heavy") == 200 && menu.phys.modified_entries);
    availability = PHONE_REPLY_OK;
    native_flight_poll(&native, true);
    native_physique_poll(&native);
    CHECK(!menu.fly.builtin && !menu.phys.builtin && !native.flight.flight.enabled && !app.attached);
    CHECK(!memcmp(stock, slab, sizeof(slab)));
    CHECK(request("PUT", "/flight/toggle/flight/1") == 200 && menu.fly.enabled && !native.flight.flight.enabled);
    CHECK(request("POST", "/physique/fat?tier=plus") == 200 && !strcmp(menu.phys.fat_tier, "plus"));
    CHECK(puts_sent == 1 && posts_sent == 1);
    CHECK(request("PUT", "/flight/shutdown") == 404 && puts_sent == 1);
    availability = PHONE_REPLY_TIMEOUT;
    for (int i = 0; i < 4; ++i) {
        native_flight_poll(&native, false);
        native_physique_poll(&native);
    }
    CHECK(native.external_flight && native.external_phys);
    CHECK(request("PUT", "/flight/toggle/flight/1") == 503 && !native.flight.flight.enabled);
    availability = PHONE_REPLY_UNREACHABLE;
    for (int i = 0; i < 3; ++i) {
        native_flight_poll(&native, true);
        native_physique_poll(&native);
    }
    CHECK(native.external_flight && !native.external_phys);
    native_flight_poll(&native, false);
    native_flight_poll(&native, false);
    CHECK(native.external_flight);
    native_flight_poll(&native, false);
    CHECK(menu.fly.builtin && !menu.fly.enabled && menu.phys.builtin);
}

static bool trigger(void *ctx, bool flight, const char *path)
{
    char full[224];
    snprintf(full, sizeof(full), "%s%s", flight ? "/flight" : "/physique", path);
    return native_addon_request(ctx, flight ? "PUT" : "POST", full, body, sizeof(body)) == 200;
}

static void stream_controls(void)
{
    StreamTriggerOps ops = {.ctx = &native, .addon = trigger};
    StreamEffects effects = {0};
    char reply[256];
#define RUN(json) stream_trigger_dispatch(&effects, &ops, 100, NULL, NULL, json, reply, sizeof(reply))
    CHECK(!RUN("{\"action\":\"flying_cars\"}"));
    effects.remote = true;
    CHECK(RUN("{\"action\":\"flying_cars\"}") && menu.fly.enabled);
    CHECK(RUN("{\"action\":\"flight_preset\",\"params\":{\"value\":\"1\"}}") && menu.fly.lift == 1.35f);
    CHECK(RUN("{\"action\":\"flight_tuning\",\"value\":\"drag=0.50\"}") && menu.fly.drag == .5f);
    CHECK(RUN("{\"action\":\"flying_cars\",\"phase\":\"end\"}") && !menu.fly.enabled);
    CHECK(RUN("{\"action\":\"physique_fat\",\"value\":\"heavy\"}") && menu.phys.modified_entries);
    CHECK(RUN("{\"action\":\"physique_muscle\",\"value\":\"max\"}"));
    CHECK(RUN("{\"action\":\"physique_body\",\"value\":\"belly_fat=-0.5\"}"));
    CHECK(!RUN("{\"action\":\"physique_body\",\"value\":\"belly_fat=1&force=1\"}"));
    CHECK(RUN("{\"action\":\"physique_reset\"}") && !menu.phys.modified_entries);
    CHECK(!memcmp(stock, slab, sizeof(stock)));
#undef RUN
}

static int addon_http(void *ctx, const char *method, const char *path, char *out, size_t cap)
{
    return native_addon_request(ctx, method, path, out, cap);
}

static size_t status(void *ctx, char *out, size_t cap)
{
    return addons_status_json(((NativeAddons *)ctx)->menu, out, cap);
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
    CHECK(fd >= 0 && send(fd, req, strlen(req), 0) == (ssize_t)strlen(req));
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

static void http_controls(void)
{
    PhoneHttp srv = PHONE_HTTP_CLOSED;
    srv.addon_cb = addon_http;
    srv.status_cb = status;
    srv.ctx = &native;
    srv.required_pin = "123456";
    CHECK(phone_http_open(&srv, INADDR_LOOPBACK, 0));
#define SEND(req) http_exchange(&srv, req " HTTP/1.1\r\n\r\n", body, sizeof(body))
#define PAIRED(req) http_exchange(&srv, req " HTTP/1.1\r\nX-GiftBridge-Pin: 123456\r\n\r\n", body, sizeof(body))
    SEND("GET /status");
    CHECK(strstr(body, "\"flying_cars\":true") && strstr(body, "\"flying_builtin\":true"));
    CHECK(strstr(body, "\"physique\":true") && strstr(body, "\"physique_builtin\":true"));
    CHECK(!strstr(body, "123456"));
    SEND("PUT /flight/toggle/flight/1");
    CHECK(strstr(body, "401 Unauthorized") && !menu.fly.enabled);
    PAIRED("PUT /flight/toggle/flight/1");
    CHECK(strstr(body, "200 OK") && menu.fly.enabled);
    SEND("POST /physique/fat?tier=plus");
    CHECK(strstr(body, "401 Unauthorized") && !menu.phys.modified_entries);
    PAIRED("POST /physique/fat?tier=plus");
    CHECK(strstr(body, "200 OK") && menu.phys.modified_entries);
    SEND("GET /status");
    CHECK(strstr(body, "\"physique_fat_tier\":\"plus\"") && !strstr(body, "\"physique_modified\":0"));
    PAIRED("POST /physique/reset");
    CHECK(strstr(body, "200 OK") && !memcmp(stock, slab, sizeof(stock)));
    PAIRED("GET /debug");
    CHECK(strstr(body, "404 Not Found"));
    phone_http_close(&srv);
}

int main(void)
{
    fixture();
    controls();
    stream_controls();
    http_controls();
    coexistence();
    phys_app_free(&app);
    printf("Native add-ons: %u checks, 36 sliders, 4 presets, loopback HTTP and Stream Effects\n", checks);
    return 0;
}
