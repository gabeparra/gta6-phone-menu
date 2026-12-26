#if !defined(__PROSPERO__) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif
#include "stream_internal.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool stream_available(const StreamEffects *s, StreamId id)
{
    if (id <= FX_NONE || id >= FX_COUNT) return false;
    if (id == FX_PLANE) return true;
    if (id == FX_CLEAR) return s->active || s->supported || (s->world && s->world->clear_powers);
    return (s->supported & FX_BIT(id)) != 0;
}

size_t stream_catalog(const StreamEffects *s, char *out, size_t cap)
{
    size_t len = 0;
    if (cap < 16) return 0;
    len = (size_t)snprintf(out, cap, "{\"actions\":[");
    bool comma = false;
    for (int i = 1; s->remote && i < FX_COUNT; ++i) {
        if (!stream_available(s, (StreamId)i)) continue;
        const StreamLabel *label = &stream_labels[i];
        int n = snprintf(out + len, cap - len,
                         "%s{\"id\":\"%s\",\"label\":\"%s\",\"labelPt\":\"%s\"}",
                         comma ? "," : "", label->id, label->label, label->pt);
        if (n < 0 || (size_t)n >= cap - len) return 0;
        len += (size_t)n;
        comma = true;
    }
    if (cap - len < 4) return 0;
    memcpy(out + len, "]}\n", 4);
    return len + 3;
}

size_t stream_status_json(const StreamEffects *s, char *out, size_t cap)
{
    static const char *const phases[] = {"idle", "starting", "running", "restoring"};
    const char *check = s->phase == FX_RESTORING ? "restoring" : s->supported ? "ready" : "plane_only";
    // Preserve the legacy fields. There is no external companion to contact.
    int n = snprintf(out, cap,
        "{\"enabled\":%s,\"companion\":false,\"unconfirmed\":%s,"
        "\"active\":\"%s\",\"seconds\":%u,\"last_check\":\"%s\",\"seen\":false,"
        "\"supported\":%" PRIu32 ",\"backend\":\"local\",\"phase\":\"%s\"}",
        s->remote ? "true" : "false", s->phase == FX_RESTORING ? "true" : "false",
        s->active ? stream_labels[s->active].id : "", s->seconds, check, s->supported,
        phases[s->phase]);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

bool stream_run_with_options(StreamEffects *s, StreamId id, uint64_t now, SceneOptions options,
                             StreamPlaneFn plane, void *ctx)
{
    if (!stream_available(s, id)) return false;
    if (id == FX_CLEAR) {
        bool cleared = s->world && s->world->clear_powers && s->world->clear_powers(s->world->ctx);
        if (!s->active || s->phase == FX_RESTORING) return cleared;
        scene_finish(s, now);
        return !s->world || !s->world->clear_powers || cleared;
    }
    uint32_t ms = options.duration_ms;
    if (s->active == id && ms && (s->phase == FX_RUNNING || s->phase == FX_STARTING)) {
        if (id == FX_DOG && s->scene.target.model != s->world->dog.model) return false;
        if (now < s->scene.started || now >= s->scene.deadline) return false;
        // Boost the existing scene without recapturing cars or changing their orbit.
        uint32_t add = ms < 1000u ? 1000u : (ms > 120000u ? 120000u : ms);
        uint64_t remaining = s->phase == FX_RUNNING ? s->scene.deadline - now : scene_duration_ms(s);
        uint32_t next = remaining + add > 600000u ? 600000u : (uint32_t)remaining + add;
        if (s->phase == FX_RUNNING) {
            s->scene.deadline = now + next;
            s->seconds = (next + 999u) / 1000u;
        } else {
            s->scene.duration_override_ms = next;
        }
        return true;
    }
    if (s->active || now < s->next_request_ms) return false;
    if (id == FX_PLANE) {
        if (now < s->next_plane_ms || !plane || !plane(ctx)) return false;
        s->next_plane_ms = now + 30000;
    } else {
        if (ms) options.duration_ms = ms < 2000u ? 2000u : (ms > 300000u ? 300000u : ms);
        if (!scene_begin(s, id, now, s->world->dog, options)) return false;
    }
    s->next_request_ms = now + 1000;
    return true;
}

bool stream_run_timed(StreamEffects *s, StreamId id, uint64_t now, uint32_t duration_ms,
                      StreamPlaneFn plane, void *ctx)
{
    return stream_run_with_options(s, id, now, (SceneOptions){.duration_ms = duration_ms}, plane, ctx);
}

bool stream_run(StreamEffects *s, StreamId id, uint64_t now, StreamPlaneFn plane, void *ctx)
{
    return stream_run_timed(s, id, now, 0, plane, ctx);
}

bool stream_start_avatar(StreamEffects *s, SceneAvatar target, uint64_t now, uint32_t ms)
{
    SceneOptions options = {.duration_ms = ms > 120000u ? 120000u : ms};
    if (!stream_available(s, FX_DOG) || s->active || now < s->next_request_ms || !ms ||
        !scene_begin(s, FX_DOG, now, target, options)) return false;
    s->scene.avatar_power = true;
    s->next_request_ms = now + 1000;
    return true;
}

bool stream_restore_avatar(StreamEffects *s, uint64_t now)
{
    if (s->active != FX_DOG) return false;
    scene_finish(s, now);
    return true;
}

static void generate_pairing_pin(StreamEffects *s)
{
    // Reject consecutive repeats without keeping a complete PIN while disabled.
    unsigned pin;
    do {
#ifdef __PROSPERO__
        pin = 100000u + arc4random_uniform(900000u);
#else
        pin = 100000u + (s->pin_uniform ? s->pin_uniform : arc4random_uniform)(900000u);
#endif
    } while (pin / 1000u == s->last_pin_prefix);
    s->last_pin_prefix = (uint16_t)(pin / 1000u);
    snprintf(s->pairing_pin, sizeof(s->pairing_pin), "%06u", pin);
}

bool stream_set_remote(StreamEffects *s, bool enabled, uint64_t now)
{
    if (enabled && s->phase == FX_RESTORING) return false;
    if (enabled && !s->remote) generate_pairing_pin(s);
    s->remote = enabled;
    if (!enabled) {
        memset(s->pairing_pin, 0, sizeof(s->pairing_pin));
        s->allow_remote_props = s->allow_remote_teleports = false;
        // Access and Emergency Stop are separate controls. A local scene
        // and local powers must survive a change to network access.
        if (s->active && s->remote_scene && s->phase != FX_RESTORING) scene_finish(s, now);
    }
    return true;
}

size_t stream_request(StreamEffects *s, const char *id, uint64_t now, StreamPlaneFn plane,
                      void *ctx, char *out, size_t cap)
{
    if (!s->remote || !id || cap < 64) return 0;
    StreamId fx = stream_find(id);
    if (*id && !fx) return 0;
    if (!*id) return stream_catalog(s, out, cap);
    if (!stream_run(s, fx, now, plane, ctx)) return 0;
    if (fx != FX_CLEAR && s->active) s->remote_scene = true;
    return (size_t)snprintf(out, cap, "{\"ok\":true,\"accepted\":\"%s\"}\n", id);
}
