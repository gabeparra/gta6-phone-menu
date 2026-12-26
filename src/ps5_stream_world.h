#ifndef PS5_STREAM_WORLD_H
#define PS5_STREAM_WORLD_H

#include "cave_ipc.h"
#include "stream_effects.h"

typedef struct {
    void *ctx;
    uint64_t eboot_base;
    bool (*read_mem)(void *ctx, uint64_t va, void *dst, size_t len);
    bool (*write_mem)(void *ctx, uint64_t va, const void *src, size_t len);
    bool (*read_snap_seq)(void *ctx, uint32_t *seq);
    bool (*read_ipc)(void *ctx, StreamIpcBlock *out);
    bool (*write_ipc_range)(void *ctx, size_t offset, const void *src, size_t len);
    bool (*lookup_model)(void *ctx, uint64_t model_hash, uint32_t *out_idx);
    void (*retry_pause)(void *ctx);
} Ps5StreamOps;

enum { WATER_PATCH_MAX_QUADS = 25, WATER_PATCH_MAX_CELLS = 25 };

typedef struct {
    uint16_t quad_idx;
    int16_t bounds[4];
} WaterQuadBackup;

typedef struct {
    uint16_t cell_idx;
    uint16_t quad_idx;
    float min_z;
    float max_z;
    uint32_t count_start;
    int16_t quad_bounds[4];
} WaterCellBackup;

typedef struct {
    StreamWorld host;
    Ps5StreamOps ops;
    bool has_script_hook, active_in_gameplay, want_scan, snap_valid;
    bool snap_contended, last_snap_valid;
    uint32_t snap_miss_streak;
    uint64_t session_actor;
    StreamIpcBlock snap;
    StreamIpcBlock last_snap;

    // Motions survive until release. Lights belong to a single frame.
    bool motions_dirty, lights_dirty;
    uint32_t motion_count, light_count;
    uint32_t paint_cursor, clear_seq, keep_flags;
    // Independent of labels and GET_LAST_VEHICLE. A cleared spawn stays
    // known so another end notification cannot delete an unrelated car.
    bool spawn_known;
    uint32_t spawn_handle;
    uint64_t spawn_ptr;
    uint32_t pinned_weather; // last weather type this daemon asked the script hook to pin
    uint8_t staged_scene_fx;
    StreamMotionItem staged_motions[STREAM_IPC_MAX_MOTIONS];
    StreamLightItem staged_lights[STREAM_IPC_MAX_LIGHTS];

    // Local 5x5 water-quad patch backups (restored before clearing water height).
    uint64_t water_mgr_va, water_quads_va;
    uint32_t water_quad_backups_n, water_cell_backups_n;
    bool water_patched;
    WaterQuadBackup water_quad_backups[WATER_PATCH_MAX_QUADS];
    WaterCellBackup water_cell_backups[WATER_PATCH_MAX_CELLS];
} Ps5StreamWorld;

// Bind &w->host after initialization. Keep w at a stable address while bound.
void ps5_stream_world_init(Ps5StreamWorld *w, const Ps5StreamOps *ops, bool has_script_hook);
// Sync before processing requests, then flush immediately after stream_tick.
void ps5_stream_world_sync(Ps5StreamWorld *w, bool want_scan, bool in_gameplay);
void ps5_stream_world_flush_frame(Ps5StreamWorld *w);
void ps5_stream_world_restore_water(Ps5StreamWorld *w);

bool ps5_stream_avatar(Ps5StreamWorld *w, StreamEffects *s, StreamPower id,
                       uint32_t ms, uint32_t animal, uint64_t now);
bool ps5_stream_garage(Ps5StreamWorld *w, unsigned op, uint64_t ptr, uint32_t handle,
                       GarageCar car, uint32_t launch_seq);
bool ps5_stream_read_snapshot(Ps5StreamWorld *w, StreamIpcBlock *out);
bool ps5_stream_refresh(Ps5StreamWorld *w);
bool ps5_stream_world_power(Ps5StreamWorld *w, StreamPower id, uint32_t duration_ms, uint32_t value);
bool ps5_stream_world_clear_pending(Ps5StreamWorld *w);
void ps5_stream_world_keep_flags(Ps5StreamWorld *w, uint32_t flags);

// Verified 01.002.001 direct creator actions (require script hook + active gameplay).
uint32_t ps5_stream_weather_hash(const char *name);
uint32_t ps5_stream_paint_hash(int index);
bool ps5_stream_world_paint_vehicle(Ps5StreamWorld *w, uint32_t paint_hash);
bool ps5_stream_world_set_weather_hash(Ps5StreamWorld *w, uint32_t hash, uint32_t duration_ms);
bool ps5_stream_world_nametags(Ps5StreamWorld *w, bool enabled);
bool ps5_stream_world_overlay_enabled(Ps5StreamWorld *w, bool enabled);
bool ps5_stream_world_hud_overlay(Ps5StreamWorld *w, const char *text, int font_size,
                                  uint32_t pos, float duration_sec);
bool ps5_stream_world_tag_vehicle(Ps5StreamWorld *w, uint64_t ptr, uint32_t handle, uint64_t model,
                                  const char *label);
void ps5_stream_track_spawn(Ps5StreamWorld *w, uint64_t ptr, uint32_t handle);
bool ps5_stream_world_despawn_vehicle(Ps5StreamWorld *w, uint64_t veh_ptr);
bool ps5_stream_world_hud_toast(Ps5StreamWorld *w, const char *text, float duration_sec);
bool ps5_stream_world_super_jump(Ps5StreamWorld *w, float height_m, uint32_t duration_ms, bool instant);
bool ps5_stream_world_spawn_bodyguard(Ps5StreamWorld *w, const char *donor_name);
bool ps5_stream_world_despawn_bodyguards(Ps5StreamWorld *w);
bool ps5_stream_world_set_wanted(Ps5StreamWorld *w, int stars);
bool ps5_stream_world_never_wanted(Ps5StreamWorld *w, uint32_t duration_ms, bool permanent);
bool ps5_stream_world_set_time(Ps5StreamWorld *w, int hour, int minute, int freeze_mode);
bool ps5_stream_world_no_ragdoll(Ps5StreamWorld *w, uint32_t duration_ms, bool permanent);
bool ps5_stream_world_rainbow_car(Ps5StreamWorld *w, uint32_t duration_ms, bool permanent);
bool ps5_stream_world_vehicle_impulse(Ps5StreamWorld *w, bool upward, float value);
bool ps5_stream_world_launch_traffic(Ps5StreamWorld *w, float vz);
bool ps5_stream_world_skydive(Ps5StreamWorld *w, float height_m);
bool ps5_stream_world_tp_waypoint(Ps5StreamWorld *w);

#endif
