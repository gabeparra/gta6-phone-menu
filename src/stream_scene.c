#include "stream_internal.h"
#include <math.h>

enum { APPLY_MS = 1500, MODEL_MS = 5000, RESET_MS = 500, RESET_LIMIT = 3 };
static const float rise = 2.0f, tolerance = 0.05f;

bool stream_bind(StreamEffects *s, const StreamWorld *w)
{
    if (s->active || s->remote) return false;
    s->world = w;
    s->supported = 0;
    if (!w || !w->player) return true;
    // Require the read and recovery operations too. A write alone is insufficient.
    if (w->storm && w->weather && w->set_weather) s->supported |= FX_BIT(FX_HURRICANE);
    if (w->water && w->set_water) s->supported |= FX_BIT(FX_WATER);
    if (w->dog.model && w->avatar && w->prepare && w->loaded && w->set_avatar && w->release_models)
        s->supported |= FX_BIT(FX_DOG);
    if ((w->vehicles || w->nearest) && w->vehicle && w->motion && w->release_motion && w->light)
        s->supported |= FX_BIT(FX_METEORS) | FX_BIT(FX_VORTEX);
    return true;
}

static bool water_site(StreamScene *scene, const StreamWorld *w, ScenePoint p)
{
    if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z)) return false;
    static const int offsets[][2] = {{0,0},{8,0},{-8,0},{0,8},{0,-8},{18,0},{-18,0},{0,18},{0,-18}};
    for (size_t i = 0; i < sizeof(offsets) / sizeof(*offsets); ++i) {
        ScenePoint site = {p.x + offsets[i][0], p.y + offsets[i][1], p.z + rise + 1};
        float base;
        if (!w->water(w->ctx, site, &base)) continue;
        if (!isfinite(base) || fabsf(base) > tolerance) return false;
        // Raise water enough to visibly flood low coastal streets while refusing high terrain.
        float target = base + rise;
        if (p.z > target - 0.5f) {
            if (p.z > base + 25.0f) return false;
            target = p.z + 1.25f;
        }
        scene->initial.water.site = site;
        scene->initial.water.baseline = base;
        scene->initial.water.target = target;
        return w->set_water(w->ctx, site, target);
    }
    return false;
}

static bool safe(const ScenePlayer *p)
{
    return p->dry && p->on_foot;
}

uint32_t scene_duration_ms(const StreamEffects *s)
{
    static const uint32_t defaults[FX_COUNT] = {
        [FX_HURRICANE] = 15000u, [FX_METEORS] = 8000u, [FX_VORTEX] = 8000u,
        [FX_WATER] = 10000u, [FX_DOG] = 12000u
    };
    return s->scene.duration_override_ms ? s->scene.duration_override_ms : defaults[s->active];
}

static void running(StreamEffects *s, uint64_t now)
{
    uint32_t ms = scene_duration_ms(s);
    s->phase = FX_RUNNING;
    s->scene.started = now;
    s->scene.deadline = now + ms;
    s->scene.observe_until = 0;
    s->seconds = (unsigned)((ms + 999u) / 1000u);
}

static bool same_avatar(SceneAvatar a, SceneAvatar b)
{
    return a.model == b.model && a.appearance == b.appearance;
}

bool scene_begin(StreamEffects *s, StreamId id, uint64_t now, SceneAvatar target, SceneOptions options)
{
    const StreamWorld *w = s->world;
    ScenePlayer player = {0};
    if (!w || !w->player || !w->player(w->ctx, &player) || !player.actor) return false;
    StreamScene scene = {.actor = player.actor, .started = now, .duration_override_ms = options.duration_ms};
    uint32_t next;
    switch (id) {
    case FX_HURRICANE:
        if (!w->weather(w->ctx, &scene.initial.weather, &next) || !next || next == w->storm ||
            next != scene.initial.weather || !w->set_weather(w->ctx, w->storm)) return false;
        break;
    case FX_WATER:
        if (!safe(&player) || !water_site(&scene, w, player.position)) return false;
        break;
    case FX_DOG:
        scene.target = target;
        if (!target.model || !safe(&player) || !w->avatar(w->ctx, player.actor, &scene.initial.avatar) ||
            !scene.initial.avatar.model || scene.initial.avatar.model == target.model ||
            !w->prepare(w->ctx, scene.initial.avatar, target)) return false;
        break;
    case FX_METEORS:
    case FX_VORTEX:
        if (id == FX_VORTEX) {
            scene.initial.traffic.strength = options.strength;
            scene.initial.traffic.radius = options.radius;
        }
        if (!player.on_foot || !traffic_begin(&scene.initial.traffic, w, &player)) return false;
        break;
    default:
        return false;
    }
    s->scene = scene;
    s->active = id;
    s->remote_scene = false;
    if (id == FX_METEORS || id == FX_VORTEX) {
        running(s, now);
    } else {
        // Count the actual effect only after observation. Pending writes can
        // arrive after an early Clear, so keep watching through the apply window.
        s->phase = FX_STARTING;
        s->scene.deadline = now + (id == FX_DOG ? MODEL_MS : APPLY_MS);
        s->scene.observe_until = s->scene.deadline;
        s->seconds = (unsigned)((s->scene.deadline - now + 999) / 1000);
    }
    return true;
}

static bool restore(StreamEffects *s, uint64_t now)
{
    const StreamWorld *w = s->world;
    StreamScene *a = &s->scene;
    if (now < a->retry_at) return false;
    a->retry_at = now + RESET_MS;
    bool settled = now >= a->observe_until;
    switch (s->active) {
    case FX_HURRICANE: {
        uint32_t current, next;
        if (!w->weather(w->ctx, &current, &next) || !current || !next) return false;
        if (current != w->storm && next != w->storm) return settled;
        // Don't overwrite a third party's newer weather transition.
        if (next != w->storm && next != a->initial.weather) return false;
        if (a->resets < RESET_LIMIT) {
            ++a->resets;
            w->set_weather(w->ctx, a->initial.weather);
        }
        return false;
    }
    case FX_WATER: {
        float height;
        ScenePoint site = a->initial.water.site;
        if (!w->water(w->ctx, site, &height) || !isfinite(height)) return false;
        float change = height - a->initial.water.baseline;
        float expected = a->initial.water.target - a->initial.water.baseline;
        if (fabsf(change) <= tolerance) return settled;
        if (fabsf(change - expected) <= tolerance && a->resets < RESET_LIMIT) {
            ++a->resets;
            w->set_water(w->ctx, site, a->initial.water.baseline);
        }
        return false;
    }
    case FX_DOG: {
        if (!a->requested) return true;
        ScenePlayer player = {0};
        SceneAvatar current;
        if (!w->player(w->ctx, &player) ||
            !w->avatar(w->ctx, player.actor, &current) || !current.model) return false;
        // The game may resume with the original actor after a loading screen.
        // Only observe that recovery. Never issue a change across sessions.
        if (player.actor != a->actor) return settled && same_avatar(current, a->initial.avatar);
        if (current.model == a->initial.avatar.model)
            return settled && same_avatar(current, a->initial.avatar);
        if (current.model != a->target.model) return settled;
        if (a->resets < RESET_LIMIT && safe(&player) && w->loaded(w->ctx, a->initial.avatar)) {
            ++a->resets;
            w->set_avatar(w->ctx, a->actor, a->initial.avatar);
        }
        return false;
    }
    case FX_VORTEX:
    case FX_METEORS:
        traffic_end(&a->initial.traffic, w);
        return true;
    default:
        return false;
    }
}

void scene_finish(StreamEffects *s, uint64_t now)
{
    if (!s->active) return;
    s->phase = FX_RESTORING;
    s->seconds = 0;
    if (!restore(s, now)) return;
    if (s->active == FX_DOG)
        s->world->release_models(s->world->ctx, s->scene.initial.avatar, s->scene.target);
    s->scene = (StreamScene){0};
    s->active = FX_NONE;
    s->phase = FX_IDLE;
}

static bool advance(StreamEffects *s, const ScenePlayer *p, uint64_t now)
{
    const StreamWorld *w = s->world;
    StreamScene *a = &s->scene;
    bool waiting = s->phase == FX_STARTING;
    switch (s->active) {
    case FX_HURRICANE: {
        uint32_t current, next;
        if (!w->weather(w->ctx, &current, &next) || !current || !next) return false;
        if (waiting && current == w->storm && next == w->storm) running(s, now);
        return waiting || (current == w->storm && next == w->storm);
    }
    case FX_WATER: {
        float height;
        if (!w->water(w->ctx, a->initial.water.site, &height) || !isfinite(height)) return false;
        bool raised = fabsf(height - a->initial.water.target) <= tolerance;
        if (waiting && raised) running(s, now);
        return waiting || raised;
    }
    case FX_DOG: {
        SceneAvatar current;
        if (!safe(p) || !w->avatar(w->ctx, a->actor, &current)) return false;
        if (a->requested && same_avatar(current, a->target)) {
            if (waiting) running(s, now);
            return true;
        }
        if (!waiting || !same_avatar(current, a->initial.avatar)) return false;
        if (!a->requested && w->loaded(w->ctx, a->initial.avatar) && w->loaded(w->ctx, a->target)) {
            if (!w->set_avatar(w->ctx, a->actor, a->target)) return false;
            a->requested = true;
            a->observe_until = now + APPLY_MS;
            // A request just before the preparation deadline can still settle
            // later. Never release the original model before that window ends.
            a->deadline = a->observe_until;
        }
        return true;
    }
    case FX_METEORS:
    case FX_VORTEX: {
        SceneTraffic *traffic = &a->initial.traffic;
        if (!p->on_foot) return false;
        if (now < traffic->next_frame) return true;
        traffic->next_frame = now + 16;
        float time = (float)(now - a->started) / 1000.0f;
        float remaining = a->deadline > now ? (float)(a->deadline - now) / 1000.0f : 0.0f;
        if (!traffic_step(traffic, w, p, s->active, time, remaining)) return false;
        traffic_draw(traffic, w, s->active, time);
        return true;
    }
    default:
        return false;
    }
}

void stream_tick(StreamEffects *s, uint64_t now)
{
    if (!s->active) return;
    ScenePlayer player = {0};
    if (s->phase == FX_RESTORING || now >= s->scene.deadline || now < s->scene.started ||
        !s->world->player(s->world->ctx, &player) || player.actor != s->scene.actor ||
        !advance(s, &player, now)) {
        scene_finish(s, now);
        return;
    }
    s->seconds = (unsigned)((s->scene.deadline - now + 999) / 1000);
}
