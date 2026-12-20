// Deterministic, in-memory scene. Only linked by the host tests.
#include "stream_world.h"
#include <math.h>

static bool player(void *ctx, ScenePlayer *out)
{
    TestWorld *w = ctx;
    *out = w->player;
    return !w->unavailable;
}

static bool weather(void *ctx, uint32_t *current, uint32_t *next)
{
    TestWorld *w = ctx;
    *current = w->current;
    *next = w->next;
    return true;
}

static bool set_weather(void *ctx, uint32_t value)
{
    TestWorld *w = ctx;
    ++w->weather_writes;
    if (!w->ignore_weather) w->current = w->next = value;
    return true;
}

static bool water(void *ctx, ScenePoint site, float *height)
{
    TestWorld *w = ctx;
    ++w->reads;
    w->last_sample = site;
    *height = w->height;
    return !w->no_water && site.x >= w->shore_x;
}

static bool set_water(void *ctx, ScenePoint site, float height)
{
    TestWorld *w = ctx;
    if (site.x != w->last_sample.x || site.y != w->last_sample.y) return false;
    ++w->water_writes;
    if (!w->ignore_water) w->height = height;
    return true;
}

static bool avatar(void *ctx, uint64_t actor, SceneAvatar *snapshot)
{
    TestWorld *w = ctx;
    *snapshot = w->avatar;
    return actor == w->player.actor;
}

static bool prepare(void *ctx, SceneAvatar original, SceneAvatar dog)
{
    ++((TestWorld *)ctx)->preparations;
    return original.model && dog.model && original.model != dog.model;
}

static bool loaded(void *ctx, SceneAvatar snapshot)
{
    return snapshot.model && !((TestWorld *)ctx)->unloaded;
}

static bool set_avatar(void *ctx, uint64_t actor, SceneAvatar snapshot)
{
    TestWorld *w = ctx;
    if (!snapshot.model || actor != w->player.actor) return false;
    ++w->model_writes;
    if (!w->ignore_model) w->avatar = snapshot;
    return true;
}

static void release_models(void *ctx, SceneAvatar original, SceneAvatar dog)
{
    if (original.model && dog.model) ++((TestWorld *)ctx)->releases;
}

static size_t vehicles(void *ctx, uint64_t *ids, size_t cap)
{
    TestWorld *w = ctx;
    ++w->searches;
    size_t n = cap < TEST_CARS ? cap : TEST_CARS;
    for (size_t i = 0; i < n; ++i) ids[i] = w->cars[i].id;
    return n;
}

static uint64_t nearest(void *ctx, ScenePoint site, float radius)
{
    TestWorld *w = ctx;
    ++w->searches;
    uint64_t match = 0;
    for (unsigned i = 0; i < TEST_CARS; ++i) {
        ScenePoint p = w->cars[i].position;
        float distance = hypotf(p.x - site.x, p.y - site.y);
        if (distance < radius) {
            radius = distance;
            match = w->cars[i].id;
        }
    }
    return match;
}

static bool vehicle(void *ctx, uint64_t id, SceneVehicle *out)
{
    if (!id || id > TEST_CARS) return false;
    *out = ((TestWorld *)ctx)->cars[id - 1];
    return true;
}

static bool motion(void *ctx, uint64_t id, ScenePoint velocity)
{
    TestWorld *w = ctx;
    if (!id || id > TEST_CARS || w->deny_motion) return false;
    w->velocities[id - 1] = velocity;
    w->controlled[id - 1] = true;
    w->peak_speed = fmaxf(w->peak_speed, hypotf(velocity.x, velocity.y));
    unsigned active = 0;
    for (unsigned i = 0; i < TEST_CARS; ++i) active += w->controlled[i];
    if (active > w->max_continuous) w->max_continuous = active;
    ++w->moves;
    return true;
}

static void release_motion(void *ctx, uint64_t id)
{
    TestWorld *w = ctx;
    if (!id || id > TEST_CARS || !w->controlled[id - 1]) return;
    w->controlled[id - 1] = false;
    w->velocities[id - 1] = (ScenePoint){0};
    ++w->released;
}

static void light(void *ctx, ScenePoint point, uint32_t color, float radius)
{
    if (isfinite(point.x) && isfinite(point.y) && isfinite(point.z) && color && radius > 0)
        ++((TestWorld *)ctx)->lights;
}

void world_advance(TestWorld *w, float seconds)
{
    for (unsigned i = 0; i < TEST_CARS; ++i) {
        w->cars[i].position.x += seconds * w->velocities[i].x;
        w->cars[i].position.y += seconds * w->velocities[i].y;
    }
}

bool world_plane(void *ctx)
{
    ++((TestWorld *)ctx)->planes;
    return true;
}

bool world_restored(const TestWorld *w)
{
    for (unsigned i = 0; i < TEST_CARS; ++i) if (w->controlled[i]) return false;
    return w->current == 1 && w->next == 1 && w->height == 0 && w->avatar.model == 100 &&
           w->avatar.appearance == 200 && w->releases == w->preparations;
}

void world_init(TestWorld *w)
{
    *w = (TestWorld){
        .host = {
            .ctx = w, .player = player, .storm = 2, .weather = weather, .set_weather = set_weather,
            .water = water, .set_water = set_water, .dog = {300, 0}, .avatar = avatar,
            .prepare = prepare, .loaded = loaded, .set_avatar = set_avatar, .release_models = release_models,
            .vehicles = vehicles, .nearest = nearest, .vehicle = vehicle, .motion = motion,
            .release_motion = release_motion, .light = light
        },
        .player = {.actor = 1, .on_foot = true, .dry = true, .forward = {1,0,0}},
        .avatar = {100, 200}, .current = 1, .next = 1
    };
    for (unsigned i = 0; i < TEST_CARS; ++i) {
        w->cars[i] = (SceneVehicle){.id = i+1, .grounded = true,
            .position = {10.0f + 4.0f * (i % 4), 6.0f * (i / 4) - 6.0f, 0.0f}};
    }
    w->cars[0].last_vehicle = true;
    w->cars[1].occupied_by_player = true;
    w->cars[2].protected_vehicle = true;
    w->cars[3].passengers = true;
}
