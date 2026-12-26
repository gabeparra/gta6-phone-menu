#include "ps5_stream_world.h"
#include "gta6_offsets.h"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { FRAME_TTL = 12, SNAP_RETRIES = 3, SNAP_GRACE_MISSES = 8 };
#define IPC(field) offsetof(StreamIpcBlock, field)
#define READ_GLOBAL(w, rva, value) read_at(w, (w)->ops.eboot_base, rva, &(value), sizeof(value))

static bool read_at(Ps5StreamWorld *w, uint64_t base, uint64_t offset, void *dst, size_t len)
{
    return w->ops.read_mem && offset <= UINT64_MAX - base && len <= UINT64_MAX - base - offset &&
           w->ops.read_mem(w->ops.ctx, base + offset, dst, len);
}

static bool write_range(Ps5StreamWorld *w, size_t first, size_t end)
{
    return w->has_script_hook && w->ops.write_ipc_range &&
           w->ops.write_ipc_range(w->ops.ctx, first, (const uint8_t *)&w->snap + first, end - first);
}

static bool send_script_cmd(Ps5StreamWorld *w, uint32_t op, uint64_t arg0, uint64_t arg1)
{
    StreamIpcBlock *b = &w->snap;
    // Don't overwrite the identity or completion of a pending delete.
    if (b->cmd_op == STREAM_CMD_DESPAWN_VEH && b->cmd_seq != b->cmd_ack &&
        (!ps5_stream_refresh(w) || b->cmd_seq != b->cmd_ack)) return false;
    // An overlay or legacy one-shot must not replace a pending appearance command.
    if (b->cmd_seq != b->cmd_ack && b->cmd_op >= STREAM_CMD_PREPARE_DOG &&
        b->cmd_op <= STREAM_CMD_RELEASE_DOG && op != STREAM_CMD_RELEASE_DOG &&
        (!ps5_stream_refresh(w) || b->cmd_seq != b->cmd_ack)) return false;
    b->cmd_op = op;
    b->cmd_arg0 = arg0;
    b->cmd_arg1 = arg1;
    // Publish the sequence last. The scene observes completion on a later tick.
    if (!write_range(w, IPC(cmd_op), IPC(cmd_ok))) return false;
    ++b->cmd_seq;
    if (write_range(w, IPC(cmd_seq), IPC(cmd_ack))) return true;
    --b->cmd_seq;
    return false;
}

// The 10 KiB copy can straddle a complete tick, even if the sequence
// embedded in its middle happens to be even. Sample both edges separately.
bool ps5_stream_read_snapshot(Ps5StreamWorld *w, StreamIpcBlock *b)
{
    if (!w) return false;
    if (b == &w->snap) w->snap_valid = false;
    w->snap_contended = false;
    if (!b || !w->has_script_hook || !w->ops.read_ipc || !w->ops.read_snap_seq) return false;
    bool contended = false;
    for (unsigned i = 0; i <= SNAP_RETRIES; ++i) {
        uint32_t before, after;
        if (!w->ops.read_snap_seq(w->ops.ctx, &before)) {
            contended = false;
            continue;
        }
        if (before & 1u) {
            contended = true;
            if (i < SNAP_RETRIES && w->ops.retry_pause) w->ops.retry_pause(w->ops.ctx);
            continue;
        }
        if (!w->ops.read_ipc(w->ops.ctx, b)) {
            contended = false;
            continue;
        }
        if (b->snap_seq != before) {
            contended = true;
            if (i < SNAP_RETRIES && w->ops.retry_pause) w->ops.retry_pause(w->ops.ctx);
            continue;
        }
        if (!w->ops.read_snap_seq(w->ops.ctx, &after)) {
            contended = false;
            continue;
        }
        if (after != before) {
            contended = true;
            if (i < SNAP_RETRIES && w->ops.retry_pause) w->ops.retry_pause(w->ops.ctx);
            continue;
        }
        if (b->magic != STREAM_IPC_MAGIC || b->version != STREAM_IPC_VERSION || !b->ready)
            return false;
        if (b->cmd_op == STREAM_CMD_DESPAWN_VEH && b->cmd_ack == b->cmd_seq && b->cmd_ok &&
            w->spawn_handle && (uint32_t)b->cmd_arg1 == w->spawn_handle && b->cmd_arg0 == w->spawn_ptr) {
            // Older v8 scripts acknowledged submission. Only retire our
            // handle after this generation has passed the pool check.
            const DespawnCheck *job = &DESPAWN_CHECK(b);
            if (job->handle == w->spawn_handle && job->ptr == w->spawn_ptr &&
                (job->phase == DV_IDLE || job->phase >= DV_WATCH))
                ps5_stream_track_spawn(w, 0, 0);
        }
        return true;
    }
    w->snap_contended = contended;
    return false;
}

bool ps5_stream_refresh(Ps5StreamWorld *w)
{
    w->snap_valid = false;
    if (!w->active_in_gameplay) {
        w->last_snap_valid = false;
        w->snap_miss_streak = 0;
        return false;
    }
    if (!ps5_stream_read_snapshot(w, &w->snap)) {
        if (!w->snap_contended) {
            w->last_snap_valid = false;
            w->snap_miss_streak = 0;
        }
        return false;
    }
    StreamIpcBlock *b = &w->snap;
    if (!b->script_ticks || !b->in_gameplay || !b->player_ped_ptr) {
        w->last_snap_valid = false;
        w->snap_miss_streak = 0;
        return false;
    }
    if (b->veh_count > STREAM_IPC_MAX_VEHS) b->veh_count = STREAM_IPC_MAX_VEHS;
    w->last_snap = *b;
    w->last_snap_valid = true;
    w->snap_miss_streak = 0;
    w->snap_valid = true;
    return true;
}

static ScenePoint point(const float p[3])
{
    return (ScenePoint){p[0], p[1], p[2]};
}

// The payload SDK's C11 isfinite macro triggers -Wunreachable-code-generic-assoc.
static bool finite_float(float value)
{
    return value >= -FLT_MAX && value <= FLT_MAX;
}

static bool finite_point(ScenePoint p)
{
    return finite_float(p.x) && finite_float(p.y) && finite_float(p.z);
}

static bool player(void *ctx, ScenePlayer *out)
{
    Ps5StreamWorld *w = ctx;
    if (!w->active_in_gameplay || !w->session_actor) return false;
    // CHANGE_PLAYER_PED replaces the entity during a swap, but the actor stays the same.
    if (w->has_script_hook) {
        if (!ps5_stream_refresh(w)) {
            if (!w->snap_contended || !w->last_snap_valid || w->snap_miss_streak >= SNAP_GRACE_MISSES)
                return false;
            ++w->snap_miss_streak;
            w->snap = w->last_snap;
            w->snap_valid = true;
        }
        const StreamIpcBlock *b = &w->snap;
        *out = (ScenePlayer){w->session_actor, point(b->player_pos), point(b->player_fwd),
                             b->player_on_foot != 0, b->player_dry != 0};
        return true;
    }

    uint32_t state;
    uint64_t ped, veh;
    float height;
    struct {
        float right[4], forward[4], up[4], pos[3];
        int16_t sx, sy;
    } transform;
    _Static_assert(sizeof(transform) == 0x40, "Entity transform size");
    if (!READ_GLOBAL(w, GTA6_RVA_GAME_STATE_FLAGS, state) || state != GTA6_GAME_STATE_FREE_ROAM ||
        !READ_GLOBAL(w, GTA6_RVA_LOCAL_PLAYER_PED, ped) || ped < 0x100000 ||
        !READ_GLOBAL(w, GTA6_RVA_LOCAL_PLAYER_VEH, veh) ||
        !read_at(w, ped, GTA6_ENT_XFORM_OFF, &transform, sizeof(transform)) ||
        !READ_GLOBAL(w, GTA6_RVA_WATER_HEIGHT, height)) return false;
    ScenePoint pos = point(transform.pos);
    pos.x += transform.sx * 32.0f;
    pos.y += transform.sy * 32.0f;
    *out = (ScenePlayer){w->session_actor, pos, point(transform.forward), veh == 0,
                         finite_float(height) && pos.z > height + 0.25f};
    return true;
}

enum {
    WATER_GRID_ROWS = 60,
    WATER_GRID_COLS = 68,
    WATER_CELLS_OFF = 0x138,
    WATER_CELL_STRIDE = 0x0C,
    WATER_QUAD_STRIDE = 0x28,
    WATER_QUAD_Z_OFF = 0x18,
    WATER_QUAD_FLAGS_OFF = 0x1C,
    WATER_ORIGIN_X = -19456,
    WATER_ORIGIN_Y = -17408,
    WATER_CELL_SIZE = 512,
    WATER_SPARE_MAX = 64,
    WATER_BATCH_QUADS = 32
};

static bool write_at(Ps5StreamWorld *w, uint64_t base, uint64_t offset, const void *src, size_t len)
{
    return w->ops.write_mem && offset <= UINT64_MAX - base && len <= UINT64_MAX - base - offset &&
           w->ops.write_mem(w->ops.ctx, base + offset, src, len);
}

static void water_cell_box(int r, int c, int16_t box[4])
{
    int x0 = r * WATER_CELL_SIZE + WATER_ORIGIN_X;
    int y0 = c * WATER_CELL_SIZE + WATER_ORIGIN_Y;
    box[0] = (int16_t)x0;
    box[1] = (int16_t)y0;
    box[2] = (int16_t)(x0 + WATER_CELL_SIZE);
    box[3] = (int16_t)(y0 + WATER_CELL_SIZE);
}

void ps5_stream_world_restore_water(Ps5StreamWorld *w)
{
    if (!w) return;
    if (w->ops.write_mem && w->water_mgr_va >= 0x100000 && w->water_quads_va >= 0x100000) {
        for (uint32_t i = w->water_cell_backups_n; i > 0; --i) {
            const WaterCellBackup *cb = &w->water_cell_backups[i - 1];
            uint8_t cell[WATER_CELL_STRIDE];
            memcpy(cell + 0, &cb->min_z, 4);
            memcpy(cell + 4, &cb->max_z, 4);
            memcpy(cell + 8, &cb->count_start, 4);
            (void)write_at(w, w->water_mgr_va,
                           (uint64_t)WATER_CELLS_OFF + (uint64_t)cb->cell_idx * WATER_CELL_STRIDE,
                           cell, sizeof(cell));
            (void)write_at(w, w->water_quads_va,
                           (uint64_t)cb->quad_idx * WATER_QUAD_STRIDE,
                           cb->quad_bounds, sizeof(cb->quad_bounds));
        }
        for (uint32_t i = w->water_quad_backups_n; i > 0; --i) {
            const WaterQuadBackup *qb = &w->water_quad_backups[i - 1];
            (void)write_at(w, w->water_quads_va,
                           (uint64_t)qb->quad_idx * WATER_QUAD_STRIDE,
                           qb->bounds, sizeof(qb->bounds));
        }
    }
    w->water_quad_backups_n = 0;
    w->water_cell_backups_n = 0;
    w->water_mgr_va = 0;
    w->water_quads_va = 0;
    w->water_patched = false;
}

static void water_patch_quads(Ps5StreamWorld *w, ScenePoint site)
{
    if (w->water_patched || !w->ops.read_mem || !w->ops.write_mem) return;
    uint64_t mgr = 0;
    if (!READ_GLOBAL(w, GTA6_RVA_WATER_QUADS_PTR, mgr) || mgr < 0x100000) return;
    uint8_t hdr[16];
    if (!read_at(w, mgr, 0, hdr, sizeof(hdr))) return;
    uint64_t quads_va = 0;
    uint16_t qcount = 0;
    memcpy(&quads_va, hdr + 0, sizeof(quads_va));
    memcpy(&qcount, hdr + 8, sizeof(qcount));
    if (quads_va < 0x100000 || qcount != GTA6_WATER_QUADS_MAGIC) return;

    float fx = floorf((site.x - (float)WATER_ORIGIN_X) / (float)WATER_CELL_SIZE);
    float fy = floorf((site.y - (float)WATER_ORIGIN_Y) / (float)WATER_CELL_SIZE);
    if (!finite_float(fx) || !finite_float(fy) ||
        fx < -2.0f || fx >= (float)(WATER_GRID_ROWS + 2) ||
        fy < -2.0f || fy >= (float)(WATER_GRID_COLS + 2)) return;
    int cr = (int)fx;
    int cc = (int)fy;

    w->water_mgr_va = mgr;
    w->water_quads_va = quads_va;
    w->water_quad_backups_n = 0;
    w->water_cell_backups_n = 0;

    uint16_t empty_cells[WATER_PATCH_MAX_CELLS];
    uint32_t empty_n = 0;
    uint16_t spares[WATER_SPARE_MAX];
    uint32_t spare_n = 0;
    uint8_t qbuf[WATER_BATCH_QUADS * WATER_QUAD_STRIDE];

    for (int dr = -2; dr <= 2; ++dr) {
        int r = cr + dr;
        if (r < 0 || r >= WATER_GRID_ROWS) continue;
        for (int dc = -2; dc <= 2; ++dc) {
            int c = cc + dc;
            if (c < 0 || c >= WATER_GRID_COLS) continue;
            uint16_t cell_idx = (uint16_t)(r * WATER_GRID_COLS + c);
            uint8_t cell[WATER_CELL_STRIDE];
            if (!read_at(w, mgr, (uint64_t)WATER_CELLS_OFF + (uint64_t)cell_idx * WATER_CELL_STRIDE,
                         cell, sizeof(cell))) {
                ps5_stream_world_restore_water(w);
                return;
            }
            int16_t cnt = 0, start = 0;
            memcpy(&cnt, cell + 8, 2);
            memcpy(&start, cell + 10, 2);
            if (cnt == 0) {
                if (empty_n < WATER_PATCH_MAX_CELLS) empty_cells[empty_n++] = cell_idx;
                continue;
            }
            if (cnt < 0 || start < 0 || (uint32_t)start + (uint32_t)cnt > qcount) continue;

            int16_t box[4];
            water_cell_box(r, c, box);

            bool already_full = false;
            bool has_sea = false;
            float min_low = 1e9f;
            for (int off = 0; off < cnt; off += WATER_BATCH_QUADS) {
                int n = cnt - off;
                if (n > WATER_BATCH_QUADS) n = WATER_BATCH_QUADS;
                if (!read_at(w, quads_va, (uint64_t)(start + off) * WATER_QUAD_STRIDE,
                             qbuf, (size_t)n * WATER_QUAD_STRIDE)) {
                    ps5_stream_world_restore_water(w);
                    return;
                }
                for (int k = 0; k < n; ++k) {
                    const uint8_t *q = qbuf + k * WATER_QUAD_STRIDE;
                    if (!memcmp(q, box, sizeof(box))) {
                        already_full = true;
                        break;
                    }
                    float z = 0;
                    memcpy(&z, q + WATER_QUAD_Z_OFF, sizeof(z));
                    if (!finite_float(z)) continue;
                    if (z > 0.29f && z < 0.31f) has_sea = true;
                    else if (z > 0.31f && z < min_low) min_low = z;
                }
                if (already_full) break;
            }
            if (already_full) continue;
            float best_z = has_sea ? 0.30f : min_low;
            if (best_z > 3.1f) continue;

            int chosen = -1;
            int16_t chosen_bounds[4] = {0};
            uint16_t cell_spares[WATER_SPARE_MAX];
            uint32_t cell_spare_n = 0;
            for (int off = 0; off < cnt; off += WATER_BATCH_QUADS) {
                int n = cnt - off;
                if (n > WATER_BATCH_QUADS) n = WATER_BATCH_QUADS;
                if (!read_at(w, quads_va, (uint64_t)(start + off) * WATER_QUAD_STRIDE,
                             qbuf, (size_t)n * WATER_QUAD_STRIDE)) {
                    ps5_stream_world_restore_water(w);
                    return;
                }
                for (int k = 0; k < n; ++k) {
                    const uint8_t *q = qbuf + k * WATER_QUAD_STRIDE;
                    if (q[WATER_QUAD_FLAGS_OFF] != 0) continue;
                    float z = 0;
                    memcpy(&z, q + WATER_QUAD_Z_OFF, sizeof(z));
                    if (!finite_float(z)) continue;
                    if (z > best_z - 0.01f && z < best_z + 0.01f) {
                        chosen = start + off + k;
                        memcpy(chosen_bounds, q, sizeof(chosen_bounds));
                    }
                    if (has_sea && z > 0.295f && z < 0.305f && cell_spare_n < WATER_SPARE_MAX)
                        cell_spares[cell_spare_n++] = (uint16_t)(start + off + k);
                }
            }
            if (chosen < 0 || w->water_quad_backups_n >= WATER_PATCH_MAX_QUADS) continue;

            if (has_sea) {
                for (uint32_t s = 0; s < cell_spare_n && spare_n < WATER_SPARE_MAX; ++s) {
                    if (cell_spares[s] != (uint16_t)chosen)
                        spares[spare_n++] = cell_spares[s];
                }
            }

            WaterQuadBackup *qb = &w->water_quad_backups[w->water_quad_backups_n];
            qb->quad_idx = (uint16_t)chosen;
            memcpy(qb->bounds, chosen_bounds, sizeof(chosen_bounds));
            ++w->water_quad_backups_n;
            if (!write_at(w, quads_va, (uint64_t)chosen * WATER_QUAD_STRIDE, box, sizeof(box))) {
                ps5_stream_world_restore_water(w);
                return;
            }
        }
    }

    for (uint32_t i = 0; i < empty_n && i < spare_n && w->water_cell_backups_n < WATER_PATCH_MAX_CELLS; ++i) {
        uint16_t cell_idx = empty_cells[i];
        uint16_t qidx = spares[i];
        uint8_t orig_cell[WATER_CELL_STRIDE];
        uint8_t orig_quad[WATER_QUAD_STRIDE];
        if (!read_at(w, mgr, (uint64_t)WATER_CELLS_OFF + (uint64_t)cell_idx * WATER_CELL_STRIDE,
                     orig_cell, sizeof(orig_cell)) ||
            !read_at(w, quads_va, (uint64_t)qidx * WATER_QUAD_STRIDE,
                     orig_quad, sizeof(orig_quad))) {
            ps5_stream_world_restore_water(w);
            return;
        }
        float qz = 0;
        memcpy(&qz, orig_quad + WATER_QUAD_Z_OFF, sizeof(qz));
        if (!finite_float(qz)) continue;

        WaterCellBackup *cb = &w->water_cell_backups[w->water_cell_backups_n];
        cb->cell_idx = cell_idx;
        cb->quad_idx = qidx;
        memcpy(&cb->min_z, orig_cell + 0, 4);
        memcpy(&cb->max_z, orig_cell + 4, 4);
        memcpy(&cb->count_start, orig_cell + 8, 4);
        memcpy(cb->quad_bounds, orig_quad, sizeof(cb->quad_bounds));
        ++w->water_cell_backups_n;

        int r = cell_idx / WATER_GRID_COLS;
        int c = cell_idx % WATER_GRID_COLS;
        int16_t box[4];
        water_cell_box(r, c, box);

        uint8_t new_cell[WATER_CELL_STRIDE];
        uint32_t cs = ((uint32_t)qidx << 16) | 1u;
        memcpy(new_cell + 0, &qz, 4);
        memcpy(new_cell + 4, &qz, 4);
        memcpy(new_cell + 8, &cs, 4);

        if (!write_at(w, quads_va, (uint64_t)qidx * WATER_QUAD_STRIDE, box, sizeof(box)) ||
            !write_at(w, mgr, (uint64_t)WATER_CELLS_OFF + (uint64_t)cell_idx * WATER_CELL_STRIDE,
                      new_cell, sizeof(new_cell))) {
            ps5_stream_world_restore_water(w);
            return;
        }
    }

    if (w->water_quad_backups_n > 0 || w->water_cell_backups_n > 0) {
        w->water_patched = true;
    } else {
        w->water_mgr_va = 0;
        w->water_quads_va = 0;
    }
}

static bool water(void *ctx, ScenePoint site, float *height)
{
    Ps5StreamWorld *w = ctx;
    uint64_t quads;
    uint16_t magic;
    float h;
    if (!finite_point(site) || !READ_GLOBAL(w, GTA6_RVA_WATER_QUADS_PTR, quads) ||
        quads < 0x100000 || !read_at(w, quads, 8, &magic, sizeof(magic)) ||
        magic != GTA6_WATER_QUADS_MAGIC || !READ_GLOBAL(w, GTA6_RVA_WATER_HEIGHT, h) ||
        !finite_float(h)) return false;
    *height = h;
    return true;
}

static bool set_water(void *ctx, ScenePoint site, float height)
{
    Ps5StreamWorld *w = ctx;
    if (!finite_point(site) || !finite_float(height) || height < -50.0f || height > 300.0f ||
        !w->ops.write_mem || w->ops.eboot_base > UINT64_MAX - GTA6_RVA_WATER_HEIGHT - sizeof(height))
        return false;
    if (fabsf(height) > 0.05f) {
        water_patch_quads(w, site);
        if (!w->ops.write_mem(w->ops.ctx, w->ops.eboot_base + GTA6_RVA_WATER_HEIGHT,
                              &height, sizeof(height))) {
            ps5_stream_world_restore_water(w);
            return false;
        }
        return true;
    }
    if (!w->ops.write_mem(w->ops.ctx, w->ops.eboot_base + GTA6_RVA_WATER_HEIGHT,
                          &height, sizeof(height)))
        return false;
    ps5_stream_world_restore_water(w);
    return true;
}

// The portable scene asks for the current and next weather. On hardware the game blends between 168 table
// entries whose keys are not weather types (cur and next differ even in settled weather and do not follow
// SET_WEATHER), so a hurricane could never start or be recognised from them. Report what this mod has pinned
// instead: the pinned type while the script hook holds a pin, otherwise "whatever the game is doing".
enum { WEATHER_NATURAL = 1, WEATHER_PINNED_UNKNOWN = 2 };

static bool weather(void *ctx, uint32_t *current, uint32_t *next)
{
    Ps5StreamWorld *w = ctx;
    if (!w->has_script_hook || (!w->snap_valid && !ps5_stream_refresh(w))) return false;
    uint32_t now = !w->snap.weather_pinned ? WEATHER_NATURAL
                 : w->pinned_weather ? w->pinned_weather : WEATHER_PINNED_UNKNOWN;
    *current = *next = now;
    return true;
}

static bool set_weather(void *ctx, uint32_t hash)
{
    Ps5StreamWorld *w = ctx;
    if (!hash) return false;
    // Going back to natural weather releases the pin. The record stays until the hook reports the pin gone.
    if (hash == WEATHER_NATURAL || hash == WEATHER_PINNED_UNKNOWN)
        return send_script_cmd(w, STREAM_CMD_SET_WEATHER, 0u, 0u);
    if (!send_script_cmd(w, STREAM_CMD_SET_WEATHER, hash, 1u)) return false;
    w->pinned_weather = hash;
    return true;
}

static const uint64_t animal_models[ANIMAL_COUNT] = {
    GTA6_DOG_MODEL_HASH, GTA6_MODEL_CAT, GTA6_MODEL_PIG, GTA6_MODEL_CHICKEN,
    GTA6_MODEL_ALLIGATOR, GTA6_MODEL_FLAMINGO, GTA6_MODEL_PELICAN, GTA6_MODEL_DEER
};

bool ps5_stream_avatar(Ps5StreamWorld *w, StreamEffects *s, StreamPower id,
                       uint32_t ms, uint32_t animal, uint64_t now)
{
    if (!w || !s || !w->has_script_hook || s->world != &w->host) return false;
    if (id == SP_RESTORE_PROTAGONIST) return stream_restore_avatar(s, now);
    if ((id != SP_SWAP_ANIMAL && id != SP_POSSESS_NEAREST) || animal >= ANIMAL_COUNT) return false;
    bool borrow = id == SP_POSSESS_NEAREST;
    if (!ms) {
        if (s->active != FX_DOG || (s->scene.target.model == BORROWED_PED) != borrow) return false;
        return stream_restore_avatar(s, now);
    }
    if (!ps5_stream_refresh(w) || w->snap.clear_seq != w->snap.clear_ack ||
        (w->snap.player_model != GTA6_STORY_MODEL_A && w->snap.player_model != GTA6_STORY_MODEL_B) ||
        w->snap.dog_state || w->snap.dog_swapped || w->snap.powers[SP_RAINING_ANIMALS].deadline_us)
        return false;
    SceneAvatar target = {borrow ? BORROWED_PED : animal_models[animal], 1};
    return stream_start_avatar(s, target, now, ms);
}

static bool avatar(void *ctx, uint64_t actor, SceneAvatar *out)
{
    Ps5StreamWorld *w = ctx;
    if (!actor || actor != w->session_actor || (!w->snap_valid && !ps5_stream_refresh(w))) return false;
    const StreamIpcBlock *b = &w->snap;
    if (!b->player_model || !(b->player_guid[0] | b->player_guid[1])) return false;
    uint64_t appearance = b->player_guid[0] ^ (b->player_guid[1] * UINT64_C(0x9E3779B97F4A7C15));
    if (appearance <= 1) appearance += 2;
    uint64_t model = b->player_model;
    if (b->dog_swapped && b->player_guid[0] == b->dog_guid[0] && b->player_guid[1] == b->dog_guid[1]) {
        if (b->dog_model_hash == BORROWED_PED) model = BORROWED_PED;
        if (model == b->dog_model_hash) appearance = 1;
    }
    *out = (SceneAvatar){model, appearance};
    return true;
}

static bool prepare(void *ctx, SceneAvatar original, SceneAvatar dog)
{
    Ps5StreamWorld *w = ctx;
    uint32_t idx;
    if (!original.model || original.model == dog.model || w->snap.dog_swapped ||
        w->snap.dog_state || w->snap.powers[SP_RAINING_ANIMALS].deadline_us) return false;
    if (dog.model == BORROWED_PED)
        return send_script_cmd(w, STREAM_CMD_PREPARE_DOG, BORROWED_PED, 0);
    unsigned i = 0;
    while (i < ANIMAL_COUNT && animal_models[i] != dog.model) ++i;
    return i < ANIMAL_COUNT &&
           w->ops.lookup_model && w->ops.lookup_model(w->ops.ctx, dog.model, &idx) && idx &&
           send_script_cmd(w, STREAM_CMD_PREPARE_DOG, dog.model, idx);
}

static bool loaded(void *ctx, SceneAvatar av)
{
    Ps5StreamWorld *w = ctx;
    if (!ps5_stream_refresh(w)) return false;
    const StreamIpcBlock *b = &w->snap;
    if (av.appearance == 1) return b->dog_loaded && b->dog_model_hash == av.model;
    return b->orig_alive || (b->player_model == av.model && !b->dog_swapped);
}

static bool set_avatar(void *ctx, uint64_t actor, SceneAvatar target)
{
    Ps5StreamWorld *w = ctx;
    if (!w->active_in_gameplay || !actor || actor != w->session_actor || !target.model) return false;
    uint32_t op = target.appearance == 1 ? STREAM_CMD_SWAP_TO_DOG : STREAM_CMD_RESTORE_ORIG;
    return send_script_cmd(w, op, target.model, 0);
}

static void release_models(void *ctx, SceneAvatar original, SceneAvatar dog)
{
    (void)original;
    send_script_cmd(ctx, STREAM_CMD_RELEASE_DOG, dog.model, 0);
}

static size_t vehicles(void *ctx, uint64_t *ids, size_t cap)
{
    Ps5StreamWorld *w = ctx;
    if (!w->snap_valid && !ps5_stream_refresh(w)) return 0;
    size_t n = w->snap.veh_count;
    if (n > cap) n = cap;
    for (size_t i = 0; i < n; ++i) ids[i] = w->snap.vehs[i].id;
    return n;
}

static const StreamVehSnap *find_vehicle(Ps5StreamWorld *w, uint64_t id)
{
    if (!id || (!w->snap_valid && !ps5_stream_refresh(w))) return NULL;
    for (uint32_t i = 0; i < w->snap.veh_count; ++i)
        if (w->snap.vehs[i].id == id) return &w->snap.vehs[i];
    return NULL;
}

static bool vehicle(void *ctx, uint64_t id, SceneVehicle *out)
{
    const StreamVehSnap *v = find_vehicle(ctx, id);
    if (!v) return false;
    *out = (SceneVehicle){
        .id = id, .position = point(v->pos), .speed = v->speed, .grounded = v->grounded,
        .occupied_by_player = v->occupied_by_player, .last_vehicle = v->last_vehicle,
        .protected_vehicle = v->protected_vehicle, .passengers = v->passengers
    };
    return true;
}

static bool motion(void *ctx, uint64_t id, ScenePoint velocity)
{
    Ps5StreamWorld *w = ctx;
    const StreamVehSnap *v = find_vehicle(w, id);
    if (!v) return false;
    uint32_t i = 0;
    while (i < w->motion_count && w->staged_motions[i].id != id) ++i;
    if (i == STREAM_IPC_MAX_MOTIONS) return false;
    if (i == w->motion_count) ++w->motion_count;
    w->staged_motions[i] = (StreamMotionItem){
        .id = id, .guid = {v->guid[0], v->guid[1]},
        .vx = velocity.x, .vy = velocity.y, .vz = velocity.z
    };
    w->motions_dirty = true;
    return true;
}

static void release_motion(void *ctx, uint64_t id)
{
    Ps5StreamWorld *w = ctx;
    for (uint32_t i = 0; i < w->motion_count; ++i) {
        StreamMotionItem *m = &w->staged_motions[i];
        if (m->id != id) continue;
        --w->motion_count;
        memmove(m, m + 1, (w->motion_count - i) * sizeof(*m));
        w->motions_dirty = true;
        return;
    }
}

static void light(void *ctx, ScenePoint pos, uint32_t rgb, float radius)
{
    Ps5StreamWorld *w = ctx;
    if (w->light_count == STREAM_IPC_MAX_LIGHTS) return;
    if (rgb == 0xfff6dau || rgb == 0xff832cu) w->staged_scene_fx = 1u;
    else if (rgb == 0x843cffu || rgb == 0xe3caffu) w->staged_scene_fx = 2u;
    w->staged_lights[w->light_count++] = (StreamLightItem){
        .x = pos.x, .y = pos.y, .z = pos.z, .radius = radius, .rgb = rgb
    };
    w->lights_dirty = true;
}

void ps5_stream_world_flush_frame(Ps5StreamWorld *w)
{
    if (!w->has_script_hook || (!w->motions_dirty && !w->lights_dirty)) return;
    StreamIpcBlock *b = &w->snap;
    if (w->motions_dirty) {
        ++b->motion_seq;
        b->motion_ttl = FRAME_TTL;
        b->motion_count = w->motion_count;
        memcpy(b->motions, w->staged_motions, w->motion_count * sizeof(*b->motions));
    }
    if (w->lights_dirty) {
        ++b->light_seq;
        b->light_ttl = FRAME_TTL;
        b->light_count = w->light_count;
        b->scene_fx_kind = w->staged_scene_fx;
        memcpy(b->lights, w->staged_lights, w->light_count * sizeof(*b->lights));
    }
    // Both control groups are contiguous. Never renew a clean group's TTL.
    size_t first = w->motions_dirty ? IPC(motion_seq) : IPC(light_seq);
    size_t end = w->lights_dirty ? IPC(snap_seq) : IPC(light_seq);
    if (write_range(w, first, end)) {
        w->motions_dirty = false;
    } else {
        if (w->motions_dirty) --b->motion_seq;
        if (w->lights_dirty) --b->light_seq;
    }
    // Retry motion changes on sync, but never append new lights to a stale frame.
    w->light_count = 0;
    w->staged_scene_fx = 0;
    w->lights_dirty = false;
}

void ps5_stream_world_sync(Ps5StreamWorld *w, bool want_scan, bool in_gameplay)
{
    if (in_gameplay && !w->active_in_gameplay) {
        ++w->session_actor;
        if (!w->session_actor) ++w->session_actor;
    }
    w->active_in_gameplay = in_gameplay;
    w->snap_valid = false;
    if (!in_gameplay || !w->has_script_hook) {
        w->last_snap_valid = false;
        w->snap_miss_streak = 0;
        w->snap_contended = false;
    }
    if (!w->has_script_hook) return;
    if (want_scan != w->want_scan) {
        w->snap.want_scan = want_scan;
        if (write_range(w, IPC(want_scan), IPC(cmd_seq))) w->want_scan = want_scan;
    }
    ps5_stream_world_flush_frame(w);
}

static bool clear_powers(void *ctx)
{
    Ps5StreamWorld *w = ctx;
    uint32_t next = w->clear_seq + 1u;
    w->snap.clear_seq = next ? next : 1u;
    if (!write_range(w, IPC(clear_seq), IPC(clear_ack))) return false;
    w->clear_seq = w->snap.clear_seq;
    // The script drains live frames. Discard unpublished frames too, so a
    // retry after the clear acknowledgement cannot restart the last scene.
    w->motions_dirty = w->lights_dirty = false;
    w->motion_count = w->light_count = w->staged_scene_fx = 0;
    // A hurricane may have temporarily replaced a timed weather trigger.
    // On panic the script releases both pins. Never reissue the original.
    w->pinned_weather = 0;
    w->last_snap_valid = false;
    w->snap_miss_streak = 0;
    return true;
}

bool ps5_stream_world_clear_pending(Ps5StreamWorld *w)
{
    return w->has_script_hook && w->clear_seq &&
           (!ps5_stream_read_snapshot(w, &w->snap) || w->snap.clear_ack != w->clear_seq);
}

void ps5_stream_world_keep_flags(Ps5StreamWorld *w, uint32_t flags)
{
    if (!w->has_script_hook || w->keep_flags == flags) return;
    w->snap.keep_flags = flags;
    if (write_range(w, IPC(keep_flags), IPC(weather_pinned))) w->keep_flags = flags;
}

bool ps5_stream_garage(Ps5StreamWorld *w, unsigned op, uint64_t ptr, uint32_t handle,
                       GarageCar car, uint32_t launch_seq)
{
    if (!w || op > GARAGE_LAUNCH || !ptr || !handle || (op != GARAGE_CAPTURE && !car.model) ||
        !ps5_stream_refresh(w) || w->snap.clear_ack != w->snap.clear_seq) return false;
    GarageJob *job = &w->snap.garage;
    if (job->seq != job->ack || (op == GARAGE_LAUNCH &&
        (!w->snap.powers[SP_VEHICLE_GUN].deadline_us || !w->snap.aim.shots ||
         launch_seq != w->snap.aim.launch_seq))) return false;
    job->launch_seq = launch_seq;
    job->car = car;
    job->op = op;
    job->ptr = ptr;
    job->handle = handle;
    size_t seq = IPC(garage) + offsetof(GarageJob, seq);
    if (!write_range(w, IPC(garage), seq)) return false;
    ++job->seq;
    return write_range(w, seq, seq + sizeof(job->seq));
}

bool ps5_stream_world_power(Ps5StreamWorld *w, StreamPower id, uint32_t duration_ms, uint32_t value)
{
    // The daemon owns scene transitions and disk-backed spawns.
    if (!w || (unsigned)id >= SP_COUNT || !ps5_stream_refresh(w)) return false;
    StreamIpcBlock *b = &w->snap;
    if (b->clear_ack != b->clear_seq) return false;
    if (id >= SP_VEHICLE_CATAPULT) {
        ChaosSlot *q = &CHAOS_SLOT(b, id);
        if (q->seq != q->ack) return false;
        if (id == SP_VEHICLE_CATAPULT) {
            if (duration_ms || b->player_on_foot || value < CATAPULT_MIN || value > CATAPULT_MAX)
                return false;
        } else if (id == SP_TRAFFIC_TURBO) {
            if (duration_ms && (value < TURBO_MIN || value > TURBO_MAX)) return false;
        } else if (value) return false;
        q->duration_ms = duration_ms > CHAOS_MAX_MS ? CHAOS_MAX_MS : (uint16_t)duration_ms;
        q->value = (uint16_t)value;
        size_t start = (uint8_t *)q - (uint8_t *)b;
        size_t seq = start + offsetof(ChaosSlot, seq);
        if (!write_range(w, start, seq)) return false;
        ++q->seq;
        return write_range(w, seq, seq + sizeof(q->seq));
    }
    if (id >= SP_MAILBOX_COUNT) return false;
    PowerRequest *req = &b->requests[id];
    if (req->seq != b->powers[id].ack) return false;
    if ((id == SP_VEHICLE_WRAP && value >= WRAP_COUNT) ||
        (id == SP_VEHICLE_STANCE && value >= STANCE_COUNT) ||
        (id == SP_SCREEN_GRADING && value >= GRADE_COUNT) ||
        (id == SP_TOP_SPEED_BOOST && duration_ms && (!value || value > 100)) ||
        (id == SP_SYNC_CLOCK && value >= 1440)) return false;
    if (id == SP_CAR_TRICK && value >= TRICK_COUNT) return false;
    if (id == SP_MOON_GRAVITY && duration_ms > 60000u) duration_ms = 60000u;
    if (id >= SP_SHOCKWAVE && id <= SP_VEHICLE_SPINOUT &&
        (duration_ms || !valid_chaos_value(id, value))) return false;
    if (id == SP_SLOW_MOTION && duration_ms) {
        float scale;
        memcpy(&scale, &value, sizeof(scale));
        if (!(scale >= 0.1f && scale <= 1.0f)) return false;
    }
    if (id == SP_RANDOM_OUTFIT && (b->dog_swapped ||
        (b->player_model != GTA6_STORY_MODEL_A && b->player_model != GTA6_STORY_MODEL_B))) return false;
    if (id == SP_PAINT_GUN && duration_ms) {
        for (unsigned i = 0; i < 16; ++i) b->paint_palette[i] = ps5_stream_paint_hash((int)i);
        if (!write_range(w, IPC(paint_palette), IPC(requests))) return false;
    }
    req->model_idx = 0;
    if (id == SP_RAINING_ANIMALS && duration_ms) {
        if (!value || value > 4 || b->dog_state || b->dog_swapped || !w->ops.lookup_model ||
            !w->ops.lookup_model(w->ops.ctx, GTA6_DOG_MODEL_HASH, &req->model_idx) || !req->model_idx)
            return false;
    }
    req->duration_ms = duration_ms > 120000u ? 120000u : duration_ms;
    req->value = value;
    size_t start = IPC(requests) + (size_t)id * sizeof(*req);
    size_t seq = start + offsetof(PowerRequest, seq);
    if (!write_range(w, start, seq)) return false;
    ++req->seq;
    return write_range(w, seq, seq + sizeof(req->seq));
}

void ps5_stream_world_init(Ps5StreamWorld *w, const Ps5StreamOps *ops, bool has_script_hook)
{
    *w = (Ps5StreamWorld){.ops = *ops, .has_script_hook = has_script_hook};
    w->host = (StreamWorld){.ctx = w, .player = player, .water = water, .set_water = set_water};
    if (!has_script_hook) return;
    w->snap.overlay_enabled = 1;
    w->host.clear_powers = clear_powers;
    w->host.storm = GTA6_WEATHER_HURRICANE_HASH;
    w->host.weather = weather;
    w->host.set_weather = set_weather;
    w->host.dog = (SceneAvatar){GTA6_DOG_MODEL_HASH, 1u};
    w->host.avatar = avatar;
    w->host.prepare = prepare;
    w->host.loaded = loaded;
    w->host.set_avatar = set_avatar;
    w->host.release_models = release_models;
    w->host.vehicles = vehicles;
    w->host.vehicle = vehicle;
    w->host.motion = motion;
    w->host.release_motion = release_motion;
    w->host.light = light;
}

static bool ascii_ieq(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
        if (ca != cb) return false;
    }
    return *a == '\0' && *b == '\0';
}

uint32_t ps5_stream_weather_hash(const char *name)
{
    static const struct { const char *name; uint32_t hash; } table[] = {
        {"sunny", GTA6_WEATHER_SUNNY_HASH},
        {"extrasunny", GTA6_WEATHER_SUNNY_HASH},
        {"clear", GTA6_WEATHER_CLEAR_HASH},
        {"clouds", GTA6_WEATHER_CLOUDS_HASH},
        {"overcast", GTA6_WEATHER_OVERCAST_HASH},
        {"fog", GTA6_WEATHER_FOG_HASH},
        {"foggy", GTA6_WEATHER_FOG_HASH},
        {"rain", GTA6_WEATHER_RAIN_HASH},
        {"thunder", GTA6_WEATHER_THUNDER_HASH},
        {"thunderstorm", GTA6_WEATHER_THUNDERSTORM_HASH},
        {"hurricane", GTA6_WEATHER_HURRICANE_HASH},
        {"sandstorm", GTA6_WEATHER_SANDSTORM_HASH}
    };
    if (!name || !*name) return 0u;
    for (size_t i = 0; i < sizeof(table) / sizeof(*table); ++i) {
        if (ascii_ieq(name, table[i].name))
            return table[i].hash;
    }
    return 0u;
}

uint32_t ps5_stream_paint_hash(int index)
{
    // Sixteen paint items read from the live 01.002.001 item index on a PS5 (2026-12-19), each in the paint
    // category 0xFDB508CB. The previous table held eight category keys (the first was the paint category
    // itself) and eight items from three other categories, so the paint native refused every entry.
    static const uint32_t palette[16] = {
        0x05D44796u, 0x27E2751Eu, 0x3F8F0105u, 0x3FF3B479u,
        0x492DC765u, 0x4C748211u, 0x789C12E4u, 0x78EFE555u,
        0x8816E209u, 0x9C98A383u, 0xB2BDA53Bu, 0xBE83D329u,
        0xC80F0FFEu, 0xCA2A1F20u, 0xF0C0896Eu, 0xF2FCE65Au
    };
    unsigned idx = (unsigned)(index < 0 ? (-index) : index) % 16u;
    return palette[idx];
}

bool ps5_stream_world_paint_vehicle(Ps5StreamWorld *w, uint32_t paint_hash)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    if (!paint_hash) {
        paint_hash = ps5_stream_paint_hash((int)(w->paint_cursor & 15u));
        ++w->paint_cursor;
    }
    return send_script_cmd(w, STREAM_CMD_PAINT_VEH, paint_hash, 0u);
}

bool ps5_stream_world_set_weather_hash(Ps5StreamWorld *w, uint32_t hash, uint32_t duration_ms)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay || (!hash && duration_ms)) return false;
    if (duration_ms > 300000u) duration_ms = 300000u;
    uint64_t options = duration_ms ? ((uint64_t)duration_ms << 32) | 1u : 0;
    if (!send_script_cmd(w, STREAM_CMD_SET_WEATHER, hash, options)) return false;
    w->pinned_weather = duration_ms ? hash : 0;
    return true;
}

bool ps5_stream_world_nametags(Ps5StreamWorld *w, bool enabled)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    uint32_t old = w->snap.nametags_enabled;
    w->snap.nametags_enabled = enabled;
    if (write_range(w, IPC(nametags_enabled), IPC(nametags_enabled) + sizeof(uint32_t))) return true;
    w->snap.nametags_enabled = old;
    return false;
}

// Return the length of one complete UTF-8 scalar, or zero for invalid input.
static unsigned utf8_width(const unsigned char *p)
{
    unsigned c = p[0];
    if (c < 0x80) return 1;
    if (c < 0xc2 || c > 0xf4) return 0;
    unsigned n = c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    for (unsigned i = 1; i < n; ++i)
        if ((p[i] & 0xc0) != 0x80) return 0;
    if ((c == 0xe0 && p[1] < 0xa0) || (c == 0xed && p[1] >= 0xa0) ||
        (c == 0xf0 && p[1] < 0x90) || (c == 0xf4 && p[1] >= 0x90)) return 0;
    return n;
}

// Labels go into both Scaleform HTML and diagnostic JSON. Exclude syntax,
// controls, partial UTF-8 and excess whitespace before crossing the IPC boundary.
static void tag_label(char dst[TAG_LABEL_CAP], const char *src, const char *fallback)
{
    size_t n = 0;
    const unsigned char *p = (const unsigned char *)(src ? src : "");
    memset(dst, 0, TAG_LABEL_CAP);
    while (*p && n < TAG_LABEL_CAP - 1) {
        unsigned c = *p, bytes = utf8_width(p);
        if (!bytes || c < 32 || c == 127 || strchr("<>&\"\\", c) ||
            (c == ' ' && (!n || dst[n - 1] == ' '))) {
            ++p;
            continue;
        }
        if (n + bytes >= TAG_LABEL_CAP) break;
        memcpy(dst + n, p, bytes);
        n += bytes;
        p += bytes;
    }
    while (n && dst[n - 1] == ' ') dst[--n] = 0;
    if (!n) strcpy(dst, fallback);
}

static bool publish_banner(Ps5StreamWorld *w, const StreamBannerReq *request)
{
    StreamBannerReq *q = &w->snap.banner_req;
    const size_t seq = IPC(banner_req) + offsetof(StreamBannerReq, seq);
    memcpy(q, request, offsetof(StreamBannerReq, seq));
    if (!write_range(w, IPC(banner_req), seq)) return false;
    __atomic_add_fetch(&q->seq, 1u, __ATOMIC_RELEASE);
    if (write_range(w, seq, seq + sizeof(q->seq))) return true;
    --q->seq;
    return false;
}

bool ps5_stream_world_overlay_enabled(Ps5StreamWorld *w, bool enabled)
{
    if (!w || !w->has_script_hook) return false;
    uint32_t old = w->snap.overlay_enabled;
    w->snap.overlay_enabled = enabled;
    size_t end = IPC(overlay_enabled) + sizeof(uint32_t);
    if (!write_range(w, IPC(overlay_enabled), end)) {
        w->snap.overlay_enabled = old;
        return false;
    }
    if (enabled || publish_banner(w, &(StreamBannerReq){0})) return true;
    // Keep a failed clear from leaving the phone switch and the HUD out of sync.
    w->snap.overlay_enabled = old;
    if (!write_range(w, IPC(overlay_enabled), end)) w->snap.overlay_enabled = 0;
    return false;
}

static float banner_advance(unsigned c)
{
    if (c >= 128 || strchr("MW@%#", c)) return 1.0f;
    if (strchr(" ilI.,!':;|", c)) return 0.35f;
    return c >= 'A' && c <= 'Z' ? 0.76f : 0.62f;
}

// Append a whole glyph and its pending separator together. Always reserve the
// closing markup, and keep the diagnostic text identical to the visible text.
static bool banner_format(StreamBannerReq *q, const char *text)
{
    int prefix = snprintf(q->html, sizeof(q->html),
        "<p align=\"center\"><font face=\"$font30\" size=\"%u\" color=\"#FFFFFF\">", q->font_px);
    if (prefix < 0 || (size_t)prefix >= sizeof(q->html)) return false;
    size_t used = (size_t)prefix, n = 0;
    unsigned lines = 1;
    float line = 0, widest = 0;
    char sep = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        unsigned c = *p, bytes = utf8_width(p);
        if (c == '\n') {
            if (lines == 2 || sep == '\n') break;
            if (n) sep = '\n';
        } else if (c == ' ') {
            if (n && !sep) sep = ' ';
        } else if (bytes && c >= 32 && c != 127) {
            const char *escape = c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : NULL;
            size_t length = escape ? strlen(escape) : bytes;
            size_t gap = sep == '\n' ? 5 : !!sep;
            if (n + !!sep + bytes > 120 ||
                used + gap + length + sizeof(TAG_HTML_SUFFIX) > sizeof(q->html)) break;
            if (sep) {
                q->text[n++] = sep;
                memcpy(q->html + used, sep == '\n' ? "<br/>" : " ", gap);
                used += gap;
                if (sep == '\n') {
                    ++lines;
                    line = 0;
                } else line += banner_advance(' ');
                sep = 0;
            }
            memcpy(q->text + n, p, bytes);
            memcpy(q->html + used, escape ? escape : (const char *)p, length);
            n += bytes;
            used += length;
            line += banner_advance(c);
            if (line > widest) widest = line;
        }
        p += bytes ? bytes : 1;
    }
    if (!n) return false;
    q->text[n] = 0;
    memcpy(q->html + used, TAG_HTML_SUFFIX, sizeof(TAG_HTML_SUFFIX));
    float width = widest * q->font_px + 96;
    if (width < 280) width = 280;
    if (width > 3840 - 2 * 140) width = 3840 - 2 * 140;
    float height = 40 + lines * q->font_px * 1.35f;
    float x = (3840 - width) * 0.5f, y = 96;
    if (q->pos == HUD_POS_TOP_LEFT || q->pos == HUD_POS_BOTTOM_LEFT) x = 140;
    if (q->pos == HUD_POS_TOP_RIGHT || q->pos == HUD_POS_BOTTOM_RIGHT) x = 3840 - 140 - width;
    if (q->pos == HUD_POS_CENTER) y = (2160 - height) * 0.5f;
    if (q->pos == HUD_POS_TOP_RIGHT) y = 220;
    if (q->pos == HUD_POS_BOTTOM || q->pos == HUD_POS_BOTTOM_RIGHT) y = 2160 - 150 - height;
    // Leave room for the driving minimap and street name.
    if (q->pos == HUD_POS_BOTTOM_LEFT) y = 2160 - 620 - height;
    if (y < 96) y = 96;
    q->box[0] = x;
    q->box[1] = y;
    q->box[2] = width;
    q->box[3] = height;
    return true;
}

bool ps5_stream_world_hud_overlay(Ps5StreamWorld *w, const char *text, int font_size,
                                  uint32_t pos, float duration_sec)
{
    // Recheck both acknowledgments before writing over the previous message.
    if (!w || !text || !ps5_stream_refresh(w) || !w->snap.overlay_enabled ||
        w->snap.clear_seq != w->snap.clear_ack || w->snap.banner_req.seq != w->snap.banner_req.ack)
        return false;
    if (font_size <= 0) font_size = 32;
    if (!finite_float(duration_sec)) duration_sec = 4;
    if (duration_sec < 1) duration_sec = 1;
    if (duration_sec > 30) duration_sec = 30;
    StreamBannerReq q = {
        .pos = pos < HUD_POS_COUNT ? pos : HUD_POS_TOP,
        .font_px = font_size < 18 ? 36 : font_size > 60 ? 120 : (uint32_t)font_size * 2,
        .duration_us = (uint64_t)(duration_sec * 1000000.0f)
    };
    return banner_format(&q, text) && publish_banner(w, &q);
}

bool ps5_stream_world_tag_vehicle(Ps5StreamWorld *w, uint64_t ptr, uint32_t handle, uint64_t model,
                                  const char *label)
{
    if (!w || !ptr || !handle || !model || !label || !ps5_stream_refresh(w) ||
        !w->snap.nametags_enabled || w->snap.clear_seq != w->snap.clear_ack) return false;
    VehicleTagRequest *q = &w->snap.vehicle_tag;
    if (q->seq != q->ack) return false;
    q->ptr = ptr;
    q->handle = handle;
    q->model = model;
    tag_label(q->label, label, "My Ride");
    size_t seq = IPC(vehicle_tag) + offsetof(VehicleTagRequest, seq);
    if (!write_range(w, IPC(vehicle_tag), seq)) return false;
    ++q->seq;
    return write_range(w, seq, seq + sizeof(q->seq));
}

void ps5_stream_track_spawn(Ps5StreamWorld *w, uint64_t ptr, uint32_t handle)
{
    w->spawn_known = true;
    w->spawn_ptr = ptr;
    w->spawn_handle = handle;
}

bool ps5_stream_world_despawn_vehicle(Ps5StreamWorld *w, uint64_t veh_ptr)
{
    if (!w || !ps5_stream_refresh(w) || w->snap.cmd_seq != w->snap.cmd_ack ||
        w->snap.clear_ack != w->snap.clear_seq) return false;
    if (!veh_ptr && w->spawn_known) {
        uint64_t ptr = w->spawn_ptr;
        uint32_t handle = w->spawn_handle;
        if (!ptr || !handle) {
            // The script positively identified a returning last ride.
            // Never redirect a duplicate end to the current last vehicle.
            const DespawnCheck *job = &DESPAWN_CHECK(&w->snap);
            if (job->phase != DV_RETURNED || w->snap.script_us >= job->until_us ||
                !job->ptr || !job->handle) return false;
            ptr = job->ptr;
            handle = job->handle;
        }
        // Low word identifies this spawn. High word bounds the grace
        // period for the engine to detach a just-exited player from a seat.
        uint64_t ticket = (w->snap.script_us << 32) | handle;
        return send_script_cmd(w, STREAM_CMD_DESPAWN_VEH, ptr, ticket);
    }
    if (!veh_ptr && !w->snap.last_veh_ptr) {
        unsigned i = 0;
        while (i < STREAM_IPC_MAX_TAGS && w->snap.tags[i].entity_type != GTA6_HANDLE_TYPE_VEHICLE) ++i;
        if (i == STREAM_IPC_MAX_TAGS) return false;
    }
    return send_script_cmd(w, STREAM_CMD_DESPAWN_VEH, veh_ptr, 0u);
}

bool ps5_stream_world_hud_toast(Ps5StreamWorld *w, const char *text, float duration_sec)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay || !text) return false;
    char clean[sizeof(w->snap.toast_text)];
    size_t out = 0u;
    for (const unsigned char *p = (const unsigned char *)text; *p && out + 1u < sizeof(clean); ++p) {
        if (*p == '\n' || *p == '\r' || *p == '\t') {
            if (out > 0u && clean[out - 1u] != ' ')
                clean[out++] = ' ';
        } else if (*p >= 0x20u && *p != 0x7Fu) {
            clean[out++] = (char)*p;
        }
    }
    while (out > 0u && clean[out - 1u] == ' ')
        --out;
    clean[out] = '\0';
    if (out == 0u) return false;

    if (!finite_float(duration_sec) || duration_sec <= 0.0f) duration_sec = 4.0f;
    if (duration_sec < 1.0f) duration_sec = 1.0f;
    if (duration_sec > 15.0f) duration_sec = 15.0f;

    w->snap.toast_sec = duration_sec;
    memset(w->snap.toast_text, 0, sizeof(w->snap.toast_text));
    memcpy(w->snap.toast_text, clean, out + 1u);
    // An optional overlay must never replace its own spawn or weather command.
    if (!write_range(w, IPC(toast_sec), IPC(toast_seq))) return false;
    ++w->snap.toast_seq;
    return write_range(w, IPC(toast_seq), IPC(toast_ack));
}

static uint64_t legacy_ms(uint32_t ms, bool permanent, uint32_t limit)
{
    if (permanent) return UINT64_MAX;
    if (!ms) return 0;
    if (ms < 2000) return 2000;
    return ms < limit ? ms : limit;
}

bool ps5_stream_world_super_jump(Ps5StreamWorld *w, float height_m, uint32_t duration_ms, bool instant)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    if (duration_ms == 0u)
        return send_script_cmd(w, STREAM_CMD_SUPER_JUMP, 0u, 0u);
    if (!finite_float(height_m) || height_m <= 0.0f) height_m = 12.0f;
    if (height_m < 2.0f) height_m = 2.0f;
    if (height_m > 25.0f) height_m = 25.0f;

    // Exact 01.002.001 jump impulse formula: vz = sqrt(2*g*h + 0.962361) - 0.981
    w->snap.sjump_vz = sqrtf(19.62f * height_m + 0.962361f) - 0.981f;
    if (!write_range(w, IPC(sjump_vz), IPC(guard_count)))
        return false;
    return send_script_cmd(w, STREAM_CMD_SUPER_JUMP, legacy_ms(duration_ms, false, 60000), instant);
}

bool ps5_stream_world_spawn_bodyguard(Ps5StreamWorld *w, const char *donor_name)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay || !w->ops.lookup_model) return false;
    if (!ps5_stream_refresh(w)) return false;
    uint64_t model = w->snap.player_model;
    uint32_t idx = 0u;
    if (!model || !w->ops.lookup_model(w->ops.ctx, model, &idx) || !idx) return false;

    if (w->snap.guard_pending || w->snap.cmd_seq != w->snap.cmd_ack) return false;
    tag_label(w->snap.pending_donor, donor_name, "Bodyguard");
    if (!write_range(w, IPC(pending_donor), IPC(pending_donor) + TAG_LABEL_CAP)) return false;
    return send_script_cmd(w, STREAM_CMD_SPAWN_GUARD, idx, donor_name == NULL);
}

bool ps5_stream_world_despawn_bodyguards(Ps5StreamWorld *w)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    return send_script_cmd(w, STREAM_CMD_DESPAWN_GUARDS, 0u, 0u);
}

bool ps5_stream_world_set_wanted(Ps5StreamWorld *w, int stars)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    if (stars < 0) stars = 0;
    if (stars > 5) stars = 5;
    return send_script_cmd(w, STREAM_CMD_SET_WANTED, (uint64_t)(unsigned)stars, 0u);
}

bool ps5_stream_world_never_wanted(Ps5StreamWorld *w, uint32_t duration_ms, bool permanent)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    return send_script_cmd(w, STREAM_CMD_SET_WANTED, UINT64_C(0xFFFFFFFF),
                           legacy_ms(duration_ms, permanent, 300000));
}

bool ps5_stream_world_set_time(Ps5StreamWorld *w, int hour, int minute, int freeze_mode)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    if (freeze_mode < 0 || freeze_mode > 2) freeze_mode = 0;
    if (hour < 0) hour = 0;
    if (hour > 23) hour %= 24;
    if (minute < 0) minute = 0;
    if (minute > 59) minute %= 60;
    uint64_t packed = (uint64_t)(unsigned)hour | ((uint64_t)(unsigned)minute << 8);
    return send_script_cmd(w, STREAM_CMD_SET_TIME, packed, (uint64_t)(unsigned)freeze_mode);
}

bool ps5_stream_world_no_ragdoll(Ps5StreamWorld *w, uint32_t duration_ms, bool permanent)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    return send_script_cmd(w, STREAM_CMD_NO_RAGDOLL, legacy_ms(duration_ms, permanent, 300000), 0u);
}

bool ps5_stream_world_rainbow_car(Ps5StreamWorld *w, uint32_t duration_ms, bool permanent)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    uint64_t ms = legacy_ms(duration_ms, permanent, 300000);
    if (ms) {
        for (int i = 0; i < 16; ++i)
            w->snap.paint_palette[i] = ps5_stream_paint_hash(i);
        if (!write_range(w, IPC(paint_palette), IPC(requests)))
            return false;
    }
    return send_script_cmd(w, STREAM_CMD_RAINBOW_CAR, ms, 0u);
}

bool ps5_stream_world_vehicle_impulse(Ps5StreamWorld *w, bool upward, float value)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    float mag;
    if (upward) {
        if (!finite_float(value) || value <= 0.0f) value = 10.0f;
        if (value < 3.0f) value = 3.0f;
        if (value > 25.0f) value = 25.0f;
        mag = sqrtf(19.62f * value);
    } else {
        if (!finite_float(value) || value <= 0.0f) value = 45.0f;
        if (value < 15.0f) value = 15.0f;
        if (value > 80.0f) value = 80.0f;
        mag = value;
    }
    w->snap.power_f0 = mag;
    if (!write_range(w, IPC(power_f0), IPC(paint_palette)))
        return false;
    return send_script_cmd(w, STREAM_CMD_VEH_IMPULSE, upward ? 1u : 0u, 0u);
}

bool ps5_stream_world_launch_traffic(Ps5StreamWorld *w, float vz)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    if (!finite_float(vz) || vz <= 0.0f) vz = 22.0f;
    if (vz < 10.0f) vz = 10.0f;
    if (vz > 40.0f) vz = 40.0f;
    w->snap.power_f0 = vz;
    if (!write_range(w, IPC(power_f0), IPC(paint_palette)))
        return false;
    return send_script_cmd(w, STREAM_CMD_LAUNCH_TRAFFIC, 0u, 0u);
}

bool ps5_stream_world_skydive(Ps5StreamWorld *w, float height_m)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    if (!finite_float(height_m) || height_m <= 0.0f) height_m = 200.0f;
    if (height_m < 40.0f) height_m = 40.0f;
    if (height_m > 400.0f) height_m = 400.0f;
    w->snap.power_f0 = height_m;
    w->snap.power_f1 = 200.0f;
    if (!write_range(w, IPC(power_f0), IPC(paint_palette)))
        return false;
    return send_script_cmd(w, STREAM_CMD_TELEPORT, 0u, 0u);
}

bool ps5_stream_world_tp_waypoint(Ps5StreamWorld *w)
{
    if (!w || !w->has_script_hook || !w->active_in_gameplay) return false;
    return send_script_cmd(w, STREAM_CMD_TELEPORT, 1u, 0u);
}
