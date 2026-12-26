#ifndef STREAM_SCENE_H
#define STREAM_SCENE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Phone Menu runs all operations on its own update loop. The host supplies
// non-blocking, typed scene controls. A declined request has no side effects.
// Accepted changes settle within 1500 ms. Model preparation can take 5000 ms.
// An unbound menu exposes only the existing vehicle queue.
typedef struct { float x, y, z; } ScenePoint;
typedef struct {
    uint64_t actor;
    ScenePoint position, forward;
    bool on_foot, dry;
} ScenePlayer;

typedef struct {
    uint64_t model;
    uint64_t appearance; // Host-owned snapshot including clothing and inventory.
} SceneAvatar;

typedef struct {
    uint64_t id; // Stable for this vehicle's lifetime, never a reusable slot number.
    ScenePoint position;
    float speed;
    bool grounded, occupied_by_player, last_vehicle, protected_vehicle, passengers;
} SceneVehicle;

typedef struct {
    void *ctx;
    // False during loading, cutscenes, transitions, death or a lost session.
    bool (*player)(void *, ScenePlayer *);

    uint32_t storm;
    bool (*weather)(void *, uint32_t *current, uint32_t *next);
    bool (*set_weather)(void *, uint32_t weather);

    // The same wave-free site must be used throughout, including recovery.
    bool (*water)(void *, ScenePoint site, float *height);
    bool (*set_water)(void *, ScenePoint site, float height);

    SceneAvatar dog;
    bool (*avatar)(void *, uint64_t actor, SceneAvatar *);
    bool (*prepare)(void *, SceneAvatar original, SceneAvatar dog);
    bool (*loaded)(void *, SceneAvatar);
    bool (*set_avatar)(void *, uint64_t actor, SceneAvatar);
    void (*release_models)(void *, SceneAvatar original, SceneAvatar dog);

    // Discovery uses a bounded list or a nearest query, never both.
    size_t (*vehicles)(void *, uint64_t *ids, size_t capacity);
    uint64_t (*nearest)(void *, ScenePoint site, float radius);
    bool (*vehicle)(void *, uint64_t id, SceneVehicle *);
    // Motion expires each effect frame. Release relinquishes only this effect's control.
    bool (*motion)(void *, uint64_t id, ScenePoint velocity);
    void (*release_motion)(void *, uint64_t id);
    void (*light)(void *, ScenePoint position, uint32_t rgb, float radius);
    // Independent of the legacy scene. May be active when no scene is running.
    bool (*clear_powers)(void *);
} StreamWorld;

enum { SCENE_CARS = 6 };
typedef struct {
    ScenePoint origin, center, forward;
    uint64_t next_frame;
    uint64_t cars[SCENE_CARS];
    bool controlled[SCENE_CARS];
    unsigned count;
    float strength, radius;
} SceneTraffic;

typedef struct {
    uint64_t actor, started, deadline, observe_until, retry_at;
    uint32_t duration_override_ms;
    unsigned resets;
    bool requested, avatar_power;
    SceneAvatar target; // Immutable through preparation, swap and recovery.
    union {
        uint32_t weather;
        struct { ScenePoint site; float baseline, target; } water;
        SceneAvatar avatar;
        SceneTraffic traffic;
    } initial;
} StreamScene;

#endif
