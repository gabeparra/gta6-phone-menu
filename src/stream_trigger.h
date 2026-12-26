#ifndef STREAM_TRIGGER_H
#define STREAM_TRIGGER_H

#include "stream_effects.h"
#include "cave_ipc.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { PG_SELF, PG_VEH, PG_COMBAT, PG_WORLD, PG_CHAOS, PG_MODELS, PG_GARAGE, PG_CAMERA, PG_GUNS, PG_SQUAD,
               PG_PROPS, PG_TELEPORTS, PG_MODULES, PG_COUNT } PowerGroup;
typedef struct {
    const char *id, *label, *pt, *params;
    PowerGroup group;
    uint32_t duration_ms;
} StreamPowerSpec;

extern const char *const stream_banners[BANNER_COUNT];
extern const char *const stream_cues[CUE_COUNT];
extern const char *const stream_animals[ANIMAL_COUNT];
extern const char *const stream_stances[STANCE_COUNT];
extern const char *const stream_wraps[WRAP_COUNT];
extern const char *const stream_grades[GRADE_COUNT];
extern const StreamPowerSpec stream_power_specs[SP_COUNT];

// Shared by HTTP and the phone. Strength is in hundredths, radius in metres.
uint32_t stream_chaos_value(StreamPower id, float strength, float radius);
unsigned stream_active_count(const StreamEffects *s, const StreamIpcBlock *snapshot, uint64_t now_ms);
// Append the public active_effects field and close a JSON object after the
// checked snprintf prefix. No request text or credentials enter this field.
size_t stream_finish_status(const StreamEffects *s, const StreamIpcBlock *snapshot,
                            uint64_t now_ms, char *out, size_t cap, int prefix);

typedef struct {
    const char *text;
    int font_size;
    uint32_t pos;
    float duration_sec;
} StreamOverlayBanner;

typedef struct {
    void *ctx;
    // NULL suppresses this spawn's name. Empty text selects the local fallback.
    bool (*spawn_vehicle)(void *ctx, int id, const char *tag);
    bool (*nametags)(void *ctx, bool enabled);
    bool (*paint_vehicle)(void *ctx, uint32_t paint_hash);
    bool (*set_weather)(void *ctx, uint32_t weather_hash, uint32_t duration_ms);
    bool (*despawn_vehicle)(void *ctx);
    bool (*hud_toast)(void *ctx, const char *text, float duration_sec);
    bool (*hud_overlay_show)(void *ctx, const StreamOverlayBanner *banner);
    bool (*hud_overlay_toggle)(void *ctx, bool enabled);
    bool (*super_jump)(void *ctx, float height_m, uint32_t duration_ms, bool instant);
    bool (*spawn_bodyguard)(void *ctx, const char *donor_name);
    bool (*despawn_bodyguards)(void *ctx);
    bool (*set_wanted)(void *ctx, int stars);
    bool (*never_wanted)(void *ctx, uint32_t duration_ms, bool permanent);
    bool (*set_time)(void *ctx, int hour, int minute, int freeze_mode);
    bool (*no_ragdoll)(void *ctx, uint32_t duration_ms, bool permanent);
    bool (*rainbow_car)(void *ctx, uint32_t duration_ms, bool permanent);
    bool (*vehicle_impulse)(void *ctx, bool upward, float value);
    bool (*launch_traffic)(void *ctx, float vz);
    bool (*skydive)(void *ctx, float height_m);
    bool (*tp_waypoint)(void *ctx);
    bool (*heal_player)(void *ctx);
    bool (*addon)(void *ctx, bool flight, const char *path);
    bool (*creator)(void *ctx, CreatorAction op, unsigned value, const char *text);
    bool (*power)(void *ctx, StreamPower power, uint32_t duration_ms, uint32_t value);
} StreamTriggerOps;

typedef struct {
    char action[48];
    char value[128];
    char sender[48];
    char gift_name[48];
    char phase[16];
    uint32_t duration_ms;

    char param_weather[32];
    char param_text[128];
    int param_color;
    int param_vehicle;
    int param_stars;
    int param_hour;
    int param_minute;
    bool param_freeze;
    float param_height;
    float param_speed;
    float param_scale;
    uint32_t param_count;
    uint32_t animal, style, mode, preset, percent, slot;
    uint32_t prop, place, banner, cue;
    bool has_slot;
    char param_trick[16];
    bool param_instant;
    bool has_enabled, param_enabled;

    bool overlay_enabled;
    bool has_floating_names, overlay_floating_names;
    char overlay_text[128];
    float overlay_duration;
    int overlay_font_size;
    uint32_t overlay_pos;
    float param_strength, param_radius;
} StreamTriggerReq;

// Parse a GiftBridge Studio POST /trigger JSON envelope into req.
bool stream_trigger_parse(const char *json, StreamTriggerReq *req);

// Validate and dispatch a POST /trigger request. Returns response JSON length, or 0 if refused.
size_t stream_trigger_dispatch(StreamEffects *s, const StreamTriggerOps *ops, uint64_t now,
                               StreamPlaneFn plane, void *plane_ctx, const char *json_body,
                               char *out, size_t cap);

// Extended capability catalog JSON for GET /trigger/actions (GiftBridge Beta discovery).
size_t stream_trigger_catalog_json(const StreamEffects *s, bool has_script_hook, char *out, size_t cap);

#endif
