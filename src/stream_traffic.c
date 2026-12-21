#include "stream_internal.h"
#include <math.h>

float vortex_strength(float value)
{
    return !isfinite(value) || value == 0.0f ? 1.0f : fminf(3.0f, fmaxf(0.25f, value));
}

float vortex_radius(float value)
{
    return !isfinite(value) || value == 0.0f ? 26.0f : fminf(80.0f, fmaxf(10.0f, value));
}

static bool finite_point(ScenePoint p)
{
    return isfinite(p.x) && isfinite(p.y) && isfinite(p.z);
}

static float squared_distance(ScenePoint a, ScenePoint b)
{
    float x = a.x - b.x, y = a.y - b.y;
    return x * x + y * y;
}

static bool eligible(const StreamWorld *w, const SceneTraffic *t, uint64_t id,
                     ScenePoint player, bool captured, float max_r, ScenePoint *position)
{
    SceneVehicle car = {0};
    if (!id || !w->vehicle(w->ctx, id, &car) || car.id != id ||
        car.occupied_by_player || car.last_vehicle || car.protected_vehicle || car.passengers ||
        !isfinite(car.speed) || car.speed < 0) return false;
    if (!captured && (!car.grounded || car.speed > 25.0f)) return false;
    if (captured && car.speed > 55.0f) return false;
    *position = car.position;
    float max_dz = captured ? 25.0f : 4.0f;
    return finite_point(car.position) && fabsf(car.position.z - t->origin.z) < max_dz &&
           squared_distance(car.position, t->center) <= max_r * max_r &&
           squared_distance(car.position, t->origin) >= 6*6 &&
           squared_distance(car.position, player) >= 6*6;
}

bool traffic_begin(SceneTraffic *t, const StreamWorld *w, const ScenePlayer *p)
{
    if (!finite_point(p->position) || !finite_point(p->forward)) return false;
    float length = hypotf(p->forward.x, p->forward.y);
    if (!isfinite(length) || length < 0.5f) return false;
    t->strength = vortex_strength(t->strength);
    t->radius = vortex_radius(t->radius);
    t->origin = p->position;
    t->forward = (ScenePoint){p->forward.x / length, p->forward.y / length, 0};
    t->center = (ScenePoint){t->origin.x + 15 * t->forward.x, t->origin.y + 15 * t->forward.y,
                             t->origin.z + 2};
    uint64_t ids[64] = {0};
    size_t count = 0;
    if (w->vehicles) {
        count = w->vehicles(w->ctx, ids, 64);
        if (count > 64) return false;
    } else {
        float spacing = 9.0f * t->radius / 26.0f;
        const float shift[] = {0, -spacing, spacing};
        for (int i = 0; i < 9; ++i) {
            ScenePoint site = {t->center.x + shift[i / 3], t->center.y + shift[i % 3], t->origin.z};
            ids[count++] = w->nearest(w->ctx, site, t->radius);
        }
    }
    for (size_t i = 0; i < count && t->count < SCENE_CARS; ++i) {
        unsigned j = 0;
        while (j < t->count && t->cars[j] != ids[i]) ++j;
        if (j < t->count) continue;
        ScenePoint pos;
        if (eligible(w, t, ids[i], t->origin, false, t->radius, &pos) &&
            squared_distance(pos, t->center) >= 0.01f)
            t->cars[t->count++] = ids[i];
    }
    return t->count > 0;
}

void traffic_draw(const SceneTraffic *t, const StreamWorld *w, StreamId id, float time)
{
    // Transient light trails. No spawned objects to persist after cancellation.
    if (id == FX_METEORS) {
        for (int i = 0; i < 4; ++i) {
            float phase = fmodf(time * (0.54f + 0.05f * i) + 0.25f * i, 1.0f);
            for (int j = 0; j < 4; ++j) {
                float f = phase - 0.045f * j;
                if (f < 0) break;
                float side = -15 + 7 * i + 8 * f;
                float depth = 5 + 2 * i - 7 * f;
                ScenePoint trail = {t->center.x + depth * t->forward.x - side * t->forward.y,
                                    t->center.y + depth * t->forward.y + side * t->forward.x,
                                    t->origin.z + 1 + 28 * (1 - f * f)};
                w->light(w->ctx, trail, j == 0 ? 0xfff6da : 0xff832c, 6.0f - j);
            }
        }
    } else {
        float ring = 3.0f * fminf(2.0f, fmaxf(0.6f, t->radius / 26.0f));
        for (int i = 0; i < 8; ++i) {
            float angle = time * 3 + i * 0.78539816f;
            ScenePoint point = {t->center.x + ring * cosf(angle), t->center.y + ring * sinf(angle),
                                t->center.z + sinf(angle * 2)};
            w->light(w->ctx, point, i % 4 ? 0x843cff : 0xe3caff, 4.0f);
        }
    }
}

static void release(SceneTraffic *t, const StreamWorld *w, unsigned i)
{
    if (t->controlled[i]) w->release_motion(w->ctx, t->cars[i]);
    t->controlled[i] = false;
    t->cars[i] = 0;
}

bool traffic_step(SceneTraffic *t, const StreamWorld *w, const ScenePlayer *p,
                  StreamId id, float time, float remaining)
{
    if (!finite_point(p->position) || squared_distance(p->position, t->origin) > 100) return false;
    float fade = fmaxf(0.0f, fminf(1.0f, fminf(time * 2.0f, remaining)));
    float tether = id == FX_VORTEX ? fmaxf(45.0f, t->radius * 1.75f) : 45.0f;
    bool moved = false;
    for (unsigned i = 0; i < t->count; ++i) {
        ScenePoint pos;
        bool captured = t->controlled[i];
        if (!eligible(w, t, t->cars[i], p->position, captured, captured ? tether : t->radius, &pos)) {
            release(t, w, i);
            continue;
        }
        float dx = t->center.x - pos.x, dy = t->center.y - pos.y;
        float radius = hypotf(dx, dy);
        if (radius < 0.1f) {
            release(t, w, i);
            continue;
        }
        dx /= radius;
        dy /= radius;
        float inward = fminf(14.0f, fmaxf(-10.0f, (radius - 5.0f) * 2.5f));
        float sideways = 8.0f;
        float target_z = t->origin.z + 5.5f + 2.0f * sinf(time * 2.5f + (float)i);
        float vz = fminf(9.0f, fmaxf(-6.0f, (target_z - pos.z) * 2.5f));
        if (id == FX_METEORS) {
            inward = (radius > 10.0f) ? fminf(10.0f, (radius - 8.0f) * 1.5f)
                                      : 4.0f * cosf(time * 3.0f + (float)i);
            sideways = 7.0f * sinf(time * 3.5f + (float)i);
            vz = (pos.z < t->origin.z + 7.5f)
                     ? (6.5f + 3.0f * fabsf(sinf(time * 4.5f + (float)i)))
                     : -4.0f;
        } else {
            // Leave headroom below the 55 m/s release threshold without changing direction.
            float speed = sqrtf(inward * inward + sideways * sideways + vz * vz);
            float scale = fminf(t->strength, 50.0f / speed);
            inward *= scale;
            sideways *= scale;
            vz *= scale;
        }
        ScenePoint velocity = {fade * (dx * inward - dy * sideways),
                               fade * (dy * inward + dx * sideways),
                               fade * vz};
        if (!finite_point(velocity) || !w->motion(w->ctx, t->cars[i], velocity)) {
            release(t, w, i);
            continue;
        }
        t->controlled[i] = true;
        moved = true;
    }
    return moved;
}

void traffic_end(SceneTraffic *t, const StreamWorld *w)
{
    for (unsigned i = 0; i < t->count; ++i) release(t, w, i);
}
