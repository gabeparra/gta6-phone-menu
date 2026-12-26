#include "ps5_stream_world.h"
#include "ps5_injector.h"
#include "stream_trigger.h"
#include "http_server.h"
#include "gta6_offsets.h"
#include "stream_effects.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); exit(1); \
} } while (0)

#define BASE      UINT64_C(0x400000)
#define PED       UINT64_C(0x110000000)
#define DOG_PED   UINT64_C(0x120000000)
#define QUADS     UINT64_C(0x130000000)
#define TABLE     UINT64_C(0x140000000)
#define ORIGINAL  UINT64_C(0x2468ACE013579BDF)
#define SUNNY     UINT32_C(0x76543210)
#define IPC(name) offsetof(StreamIpcBlock, name)

typedef struct {
    uint32_t flags;
    uint64_t ped, veh;
    uint8_t transform[64];
    uint64_t quads, table;
    uint16_t magic;
    float height;
    uint32_t count, hashes[2];
    int32_t current, next;
    bool persist, fail_lookup, fail_read, fail_water, cmd_staged, banner_staged;
    uint32_t model_idx;
    unsigned water_writes, ipc_reads, odd_reads, scans, batches, changed_reads, seq_reads, retry_pauses;
    size_t reject_offset;
    StreamIpcBlock ipc;
} Fake;

static Fake f;
static Ps5StreamWorld w;
static StreamEffects s;

static bool read_mem(void *ctx, uint64_t va, void *dst, size_t len)
{
    Fake *m = ctx;
#define REGION(addr, field) {addr, &m->field, sizeof(m->field)}
    const struct { uint64_t addr; const void *data; size_t size; } map[] = {
        REGION(BASE + GTA6_RVA_GAME_STATE_FLAGS, flags),
        REGION(BASE + GTA6_RVA_LOCAL_PLAYER_PED, ped),
        REGION(BASE + GTA6_RVA_LOCAL_PLAYER_VEH, veh),
        REGION(PED + 0x40, transform),
        REGION(BASE + GTA6_RVA_WATER_QUADS_PTR, quads),
        REGION(QUADS + 8, magic),
        REGION(BASE + GTA6_RVA_WATER_HEIGHT, height),
        REGION(BASE + GTA6_RVA_WEATHER_TABLE_COUNT, count),
        REGION(BASE + GTA6_RVA_WEATHER_TABLE_PTR, table),
        REGION(BASE + GTA6_RVA_WEATHER_CUR_IDX, current),
        REGION(BASE + GTA6_RVA_WEATHER_NEXT_IDX, next),
        REGION(TABLE, hashes[0]),
        REGION(TABLE + GTA6_WEATHER_ENTRY_STRIDE, hashes[1])
    };
#undef REGION
    for (size_t i = 0; i < sizeof(map) / sizeof(*map); ++i) {
        if (map[i].addr != va || map[i].size != len) continue;
        memcpy(dst, map[i].data, len);
        return true;
    }
    return false;
}

static bool write_mem(void *ctx, uint64_t va, const void *src, size_t len)
{
    Fake *m = ctx;
    CHECK(va == BASE + GTA6_RVA_WATER_HEIGHT && len == sizeof(m->height));
    if (m->fail_water) return false;
    memcpy(&m->height, src, len);
    ++m->water_writes;
    return true;
}

static bool read_snap_seq(void *ctx, uint32_t *seq)
{
    Fake *m = ctx;
    ++m->seq_reads;
    *seq = m->ipc.snap_seq;
    return !m->fail_read;
}

static bool read_ipc(void *ctx, StreamIpcBlock *out)
{
    Fake *m = ctx;
    ++m->ipc_reads;
    if (m->fail_read) return false;
    *out = m->ipc;
    if (m->changed_reads) {
        --m->changed_reads;
        m->ipc.snap_seq += 2; // an entire write during the bulk read
        out->script_us = UINT64_MAX;
    }
    if (m->odd_reads) {
        --m->odd_reads;
        out->snap_seq |= 1u;
    }
    return true;
}

static bool write_ipc(void *ctx, size_t offset, const void *src, size_t len)
{
    Fake *m = ctx;
    CHECK(offset < sizeof(m->ipc) && len && len <= sizeof(m->ipc) - offset);
    if (offset == m->reject_offset) return false;
    if (offset == IPC(want_scan)) {
        CHECK(len == sizeof(uint32_t));
        ++m->scans;
    } else if (offset == IPC(cmd_op)) {
        CHECK(offset + len == IPC(cmd_ok));
        m->cmd_staged = true;
    } else if (offset == IPC(cmd_seq)) {
        CHECK(m->cmd_staged && len == sizeof(uint32_t));
        m->cmd_staged = false;
    } else if (offset == IPC(toast_sec)) {
        CHECK(offset + len == IPC(toast_seq));
    } else if (offset == IPC(banner_req)) {
        CHECK(len == offsetof(StreamBannerReq, seq));
        m->banner_staged = true;
    } else if (offset == IPC(banner_req.seq)) {
        CHECK(m->banner_staged && len == sizeof(uint32_t));
        m->banner_staged = false;
    } else if (offset == IPC(toast_seq) || offset == IPC(nametags_enabled) || offset == IPC(overlay_enabled)) {
        CHECK(len == sizeof(uint32_t));
    } else if (offset == IPC(vehicle_tag)) {
        CHECK(len == offsetof(VehicleTagRequest, seq));
    } else if (offset == IPC(vehicle_tag) + offsetof(VehicleTagRequest, seq)) {
        CHECK(len == sizeof(uint32_t));
    } else if (offset == IPC(sjump_vz)) {
        CHECK(offset + len == IPC(guard_count));
    } else if (offset == IPC(pending_donor)) {
        CHECK(len == TAG_LABEL_CAP);
    } else if (offset == IPC(power_f0)) {
        CHECK(offset + len == IPC(paint_palette));
    } else if (offset == IPC(paint_palette)) {
        CHECK(offset + len == IPC(requests));
    } else if (offset == IPC(garage)) {
        CHECK(len == offsetof(GarageJob, seq));
    } else if (offset == IPC(garage) + offsetof(GarageJob, seq)) {
        CHECK(len == sizeof(uint32_t));
    } else if (offset == IPC(clear_seq) || offset == IPC(keep_flags)) {
        CHECK(len == sizeof(uint32_t));
    } else if (offset >= IPC(powers[SP_SUICIDE]) && offset < IPC(powers[SP_FLIP_VEHICLE + 1])) {
        size_t part = (offset - IPC(powers)) % sizeof(PowerState);
        CHECK((part == offsetof(PowerState, chaos) && len == offsetof(ChaosSlot, seq)) ||
              (part == offsetof(PowerState, chaos.seq) && len == sizeof(uint32_t)));
    } else if (offset >= IPC(requests) && offset < IPC(powers)) {
        size_t part = (offset - IPC(requests)) % sizeof(PowerRequest);
        CHECK((!part && len == offsetof(PowerRequest, seq)) ||
              (part == offsetof(PowerRequest, seq) && len == sizeof(uint32_t)));
    } else {
        CHECK((offset == IPC(motion_seq) || offset == IPC(light_seq)) && offset + len <= IPC(snap_seq));
        ++m->batches;
    }
    memcpy((uint8_t *)&m->ipc + offset, src, len);
    return true;
}

static bool lookup(void *ctx, uint64_t hash, uint32_t *index)
{
    Fake *m = ctx;
    CHECK(hash == GTA6_DOG_MODEL_HASH || hash == GTA6_MODEL_CAT || hash == ORIGINAL);
    *index = m->model_idx;
    return !m->fail_lookup;
}

static void retry_pause(void *ctx)
{
    Fake *m = ctx;
    ++m->retry_pauses;
}

static void queued(uint32_t op, uint64_t arg0, uint64_t arg1)
{
    CHECK(f.ipc.cmd_seq == f.ipc.cmd_ack + 1u && f.ipc.cmd_op == op);
    CHECK(f.ipc.cmd_arg0 == arg0 && f.ipc.cmd_arg1 == arg1);
}

// Advance the script independently of the daemon so commands can arrive after Clear.
static void script_tick(void)
{
    StreamIpcBlock *b = &f.ipc;
    ++b->script_ticks;
    b->snap_seq += 2;
    if (b->motion_ttl) --b->motion_ttl;
    if (b->light_ttl) --b->light_ttl;
    if (b->dog_state == STREAM_DOG_WAIT_MODEL) {
        b->dog_state = STREAM_DOG_WAIT_VAR;
    } else if (b->dog_state == STREAM_DOG_WAIT_VAR) {
        b->dog_state = STREAM_DOG_READY;
        b->dog_loaded = 1;
    }
    if (b->cmd_seq == b->cmd_ack) return;
    switch (b->cmd_op) {
    case STREAM_CMD_SET_WEATHER:
        CHECK(!b->cmd_arg0 || b->cmd_arg0 == f.hashes[0] || b->cmd_arg0 == f.hashes[1]);
        CHECK(b->cmd_arg0 || !b->cmd_arg1);
        if (b->cmd_arg0) f.current = f.next = b->cmd_arg0 == f.hashes[1];
        f.persist = b->cmd_arg1 != 0;
        b->weather_pinned = f.persist;
        break;
    case STREAM_CMD_PREPARE_DOG:
        b->dog_loaded = b->cmd_arg0 == BORROWED_PED;
        b->dog_state = b->dog_loaded ? STREAM_DOG_READY : STREAM_DOG_WAIT_MODEL;
        b->dog_model_hash = b->cmd_arg0;
        b->dog_model_idx = (uint32_t)b->cmd_arg1;
        b->orig_alive = 1;
        b->orig_model_hash = b->player_model;
        memcpy(b->orig_guid, b->player_guid, sizeof(b->orig_guid));
        break;
    case STREAM_CMD_SWAP_TO_DOG:
        CHECK(b->dog_loaded && b->dog_model_idx == (b->dog_model_hash == BORROWED_PED ? 0 : f.model_idx));
        b->dog_swapped = 1;
        b->player_ped_ptr = DOG_PED;
        b->player_model = b->dog_model_hash == BORROWED_PED ? ORIGINAL : b->dog_model_hash;
        b->dog_guid[0] = 99;
        b->dog_guid[1] = 100;
        b->player_guid[0] = 99;
        b->player_guid[1] = 100;
        break;
    case STREAM_CMD_RESTORE_ORIG:
        CHECK(b->dog_swapped && b->orig_alive);
        b->dog_swapped = 0;
        b->player_ped_ptr = PED;
        b->player_model = b->orig_model_hash;
        memcpy(b->player_guid, b->orig_guid, sizeof(b->orig_guid));
        break;
    case STREAM_CMD_RELEASE_DOG:
        CHECK(!b->dog_swapped);
        b->dog_state = STREAM_DOG_IDLE;
        b->dog_model_hash = b->dog_model_idx = b->dog_loaded = 0;
        break;
    default: CHECK(false);
    }
    b->cmd_ack = b->cmd_seq;
    b->cmd_ok = 1;
}

static void fresh(bool hook)
{
    f = (Fake){
        .flags = GTA6_GAME_STATE_FREE_ROAM, .ped = PED,
        .quads = QUADS, .magic = GTA6_WATER_QUADS_MAGIC,
        .table = TABLE, .count = 2, .hashes = {SUNNY, GTA6_WEATHER_HURRICANE_HASH},
        .model_idx = 572, .reject_offset = SIZE_MAX,
        .ipc = {
            .magic = STREAM_IPC_MAGIC, .version = STREAM_IPC_VERSION, .ready = 1,
            .script_ticks = 1, .snap_seq = 2, .in_gameplay = 1, .player_ped_ptr = PED,
            .overlay_enabled = 1,
            .player_model = ORIGINAL, .player_guid = {123, 456}, .player_on_foot = 1,
            .player_dry = 1, .player_pos = {0, 0, 5}, .player_fwd = {1, 0, 0}
        }
    };
    float forward[3] = {0.5f, -0.75f, 0.25f}, pos[3] = {1, 2, 5};
    int16_t sectors[2] = {-3, 2};
    memcpy(f.transform + 0x10, forward, sizeof(forward));
    memcpy(f.transform + 0x30, pos, sizeof(pos));
    memcpy(f.transform + 0x3c, sectors, sizeof(sectors));
    const Ps5StreamOps ops = {
        .ctx = &f, .eboot_base = BASE, .read_mem = read_mem, .write_mem = write_mem,
        .read_snap_seq = read_snap_seq, .read_ipc = read_ipc, .write_ipc_range = write_ipc,
        .lookup_model = lookup, .retry_pause = retry_pause
    };
    ps5_stream_world_init(&w, &ops, hook);
    s = (StreamEffects){0};
    CHECK(stream_bind(&s, &w.host) && w.host.ctx == &w && !w.host.nearest);
    CHECK(s.supported == (hook ? FX_TIMED_MASK : FX_BIT(FX_WATER)));
    ScenePlayer p;
    CHECK(!w.host.player(&w, &p));
    ps5_stream_world_sync(&w, false, true);
}

static bool run(StreamId id, uint64_t now)
{
    return stream_run(&s, id, now, NULL, NULL);
}

static void tick(uint64_t now)
{
    ps5_stream_world_sync(&w, w.want_scan, w.active_in_gameplay);
    stream_tick(&s, now);
    ps5_stream_world_flush_frame(&w);
}

static void snapshots(void)
{
    fresh(true);
    CHECK(s.supported == 110 && w.host.storm == GTA6_WEATHER_HURRICANE_HASH);
    CHECK(w.host.dog.model == GTA6_DOG_MODEL_HASH && w.host.dog.appearance == 1);
    ScenePlayer p;
    SceneAvatar av;
    SceneVehicle v;
    uint64_t ids[STREAM_IPC_MAX_VEHS + 1];
    f.reject_offset = IPC(want_scan);
    ps5_stream_world_sync(&w, true, true);
    CHECK(!f.ipc.want_scan);
    f.reject_offset = SIZE_MAX;
    ps5_stream_world_sync(&w, true, true);
    ps5_stream_world_sync(&w, true, true);
    CHECK(f.ipc.want_scan == 1 && f.scans == 1);
    f.odd_reads = 2;
    f.ipc.veh_count = UINT32_MAX;
    f.ipc.vehs[0].id = 1234;
    CHECK(w.host.player(&w, &p) && f.ipc_reads == 3 && f.retry_pauses == 2);
    uint64_t actor = p.actor;
    CHECK(actor && actor == w.session_actor && actor != PED && p.on_foot && p.dry);
    CHECK(p.position.z == 5 && p.forward.x == 1);
    f.ipc.player_model = 0;
    f.ipc.veh_count = 0;
    CHECK(w.host.avatar(&w, actor, &av) && av.model == ORIGINAL);
    CHECK(av.appearance == (123 ^ (456 * UINT64_C(0x9E3779B97F4A7C15))));
    CHECK(w.host.vehicles(&w, ids, 1) == 1 && ids[0] == 1234);
    CHECK(w.host.vehicles(&w, ids, STREAM_IPC_MAX_VEHS + 1) == STREAM_IPC_MAX_VEHS);
    CHECK(w.host.vehicle(&w, 1234, &v) && v.id == 1234 && !w.host.vehicle(&w, 77, &v));
    CHECK(f.ipc_reads == 3);
    ps5_stream_world_sync(&w, false, true);
    CHECK(!f.ipc.want_scan && f.scans == 2 && !w.host.avatar(&w, actor, &av));
    f.ipc.player_model = ORIGINAL;
    f.ipc.player_on_foot = f.ipc.player_dry = 0;
    CHECK(w.host.player(&w, &p) && !p.on_foot && !p.dry);
    f.fail_read = true;
    CHECK(!w.host.player(&w, &p) && !w.host.avatar(&w, actor, &av));
    f.fail_read = false;
    StreamIpcBlock valid = f.ipc;
    f.ipc.magic = 0;
    CHECK(!w.host.player(&w, &p));
    f.ipc = valid;
    ++f.ipc.version;
    CHECK(!w.host.player(&w, &p));
    f.ipc = valid;
    f.ipc.ready = 0;
    CHECK(!w.host.player(&w, &p));
    f.ipc = valid;
    f.ipc.in_gameplay = 0;
    CHECK(!w.host.player(&w, &p));
    f.ipc = valid;
    f.ipc.script_ticks = 0;
    CHECK(!w.host.player(&w, &p));
    f.ipc = valid;
    f.ipc.player_ped_ptr = 0;
    CHECK(!w.host.player(&w, &p));
    f.ipc = valid;
    f.ipc.snap_seq = 3;
    unsigned before = f.seq_reads;
    CHECK(!w.host.player(&w, &p) && f.seq_reads - before == 4);
    f.ipc = valid;
    before = f.ipc_reads;
    f.changed_reads = 2;
    CHECK(ps5_stream_refresh(&w) && f.ipc_reads - before == 3 && w.snap.script_us == valid.script_us);
    f.changed_reads = 4;
    CHECK(!ps5_stream_refresh(&w) && !w.snap_valid);
    char status[256] = "{\"ok\":true";
    CHECK(stream_finish_status(&s, NULL, 0, status, sizeof(status), (int)strlen(status)));
    CHECK(strstr(status, "\"active_effects\":[],\"active_effects_stale\":true}"));
    f.ipc = valid;
    ps5_stream_world_sync(&w, false, false);
    CHECK(!w.host.player(&w, &p) && !w.host.avatar(&w, actor, &av));
    ps5_stream_world_sync(&w, false, true);
    CHECK(w.host.player(&w, &p) && p.actor == actor + 1);
    CHECK(!w.host.avatar(&w, actor, &av) && !w.host.set_avatar(&w, actor, w.host.dog));
}

static void hurricane(void)
{
    fresh(true);
    uint32_t cur, next;
    CHECK(!w.host.set_weather(&w, 0));
    // Weather is reported from the pin the script hook holds, never from the game's blend table.
    f.count = 0;
    f.table = 42;
    f.current = -1;
    CHECK(w.host.weather(&w, &cur, &next) && cur == 1 && next == 1);
    f.count = 2;
    f.table = TABLE;
    f.current = 0;
    f.next = 1;
    CHECK(w.host.weather(&w, &cur, &next) && cur == 1 && next == 1);
    f.ipc.weather_pinned = 1;
    w.snap_valid = false;
    CHECK(w.host.weather(&w, &cur, &next) && cur == 2 && next == 2);
    f.ipc.weather_pinned = 0;
    w.snap_valid = false;
    f.next = 0;
    f.ipc.cmd_seq = f.ipc.cmd_ack = 41;
    f.reject_offset = IPC(cmd_op);
    CHECK(!run(FX_HURRICANE, 0) && f.ipc.cmd_seq == 41);
    f.reject_offset = IPC(cmd_seq);
    CHECK(!run(FX_HURRICANE, 0) && f.ipc.cmd_seq == 41);
    f.reject_offset = SIZE_MAX;
    CHECK(run(FX_HURRICANE, 0) && s.scene.initial.weather == 1);
    queued(STREAM_CMD_SET_WEATHER, GTA6_WEATHER_HURRICANE_HASH, 1);
    tick(10);
    CHECK(s.phase == FX_STARTING && f.current == 0 && !f.ipc.weather_pinned);
    script_tick();
    tick(20);
    CHECK(f.current == 1 && f.next == 1 && f.persist && f.ipc.weather_pinned);
    CHECK(s.phase == FX_RUNNING && s.seconds == 15);
    CHECK(w.host.weather(&w, &cur, &next) && cur == w.host.storm && next == w.host.storm);
    tick(15019);
    CHECK(s.seconds == 1 && f.ipc.cmd_seq == 42);
    tick(15020);
    CHECK(s.phase == FX_RESTORING && !s.seconds);
    queued(STREAM_CMD_SET_WEATHER, 0, 0);
    script_tick();
    tick(15520);
    CHECK(!f.persist && !f.ipc.weather_pinned && s.phase == FX_IDLE && !s.active);
    CHECK(w.host.weather(&w, &cur, &next) && cur == 1 && next == 1);

    // A transient seqlock collision during an active Hurricane (matching live
    // PS5 0.23.1 contention) must not abort the 22 s timer early; sustained
    // contention or a real gameplay exit must still end the scene cleanly.
    CHECK(stream_run_timed(&s, FX_HURRICANE, 20000, 22000, NULL, NULL));
    script_tick();
    tick(20020);
    CHECK(s.phase == FX_RUNNING && s.seconds == 22 && f.ipc.weather_pinned);
    f.changed_reads = 4; // all 4 snapshot attempts collide on one daemon tick
    tick(22400);
    CHECK(s.active == FX_HURRICANE && s.phase == FX_RUNNING && s.seconds == 20 && f.ipc.weather_pinned);
    // An odd snap_seq for a single tick must also survive without cancelling.
    f.ipc.snap_seq |= 1u;
    tick(22420);
    CHECK(s.active == FX_HURRICANE && s.phase == FX_RUNNING && f.ipc.weather_pinned);
    // Recovering on the next tick resets the miss streak so the full timer runs.
    f.ipc.snap_seq &= ~1u;
    tick(22440);
    CHECK(s.active == FX_HURRICANE && s.phase == FX_RUNNING && f.ipc.weather_pinned);
    // Direct refresh still reports contention honestly (for active_effects_stale).
    f.changed_reads = 4;
    CHECK(!ps5_stream_refresh(&w) && !w.snap_valid);
    // Sustained contention past the grace window must eventually restore.
    f.ipc.snap_seq |= 1u;
    for (unsigned k = 0; k < 10; ++k) tick(22500 + k * 20u);
    CHECK(s.phase == FX_RESTORING);
    f.ipc.snap_seq &= ~1u;
    tick(23200);
    script_tick();
    tick(23700);
    CHECK(!s.active && !f.ipc.weather_pinned);

    // A real gameplay exit (in_gameplay == 0) must still abort on the first tick.
    CHECK(stream_run_timed(&s, FX_HURRICANE, 30000, 22000, NULL, NULL));
    script_tick();
    tick(30020);
    CHECK(s.phase == FX_RUNNING && s.seconds == 22);
    f.ipc.in_gameplay = 0;
    tick(30100);
    CHECK(s.phase == FX_RESTORING);
    f.ipc.in_gameplay = 1;
    tick(30600);
    script_tick();
    tick(31100);
    CHECK(!s.active && !f.ipc.weather_pinned);
}

static void flood(bool hook)
{
    fresh(hook);
    ScenePoint site = {0}, invalid = {0, NAN, 0};
    float h;
    if (!hook) {
        ScenePlayer p;
        CHECK(s.supported == 32 && !w.host.weather && !w.host.vehicles && !w.host.avatar);
        ps5_stream_world_sync(&w, true, true);
        f.flags = 0;
        CHECK(!w.host.player(&w, &p));
        f.flags = GTA6_GAME_STATE_FREE_ROAM;
        f.ped = 0;
        CHECK(!w.host.player(&w, &p));
        f.ped = PED;
        f.veh = 123;
        CHECK(w.host.player(&w, &p) && !p.on_foot && p.dry && p.actor == w.session_actor);
        CHECK(p.position.x == -95 && p.position.y == 66 && p.position.z == 5);
        CHECK(p.forward.x == 0.5f && p.forward.y == -0.75f && p.forward.z == 0.25f);
        CHECK(!run(FX_WATER, 0));
        f.veh = 0;
        f.height = 4.75f;
        CHECK(w.host.player(&w, &p) && p.on_foot && !p.dry);
        f.height = NAN;
        CHECK(w.host.player(&w, &p) && !p.dry);
    }
    f.height = 0;
    f.quads = 0;
    CHECK(!w.host.water(&w, site, &h));
    f.quads = QUADS;
    f.magic = 0;
    CHECK(!run(FX_WATER, 0));
    f.magic = GTA6_WATER_QUADS_MAGIC;
    f.height = INFINITY;
    CHECK(!w.host.water(&w, site, &h));
    f.height = 0.06f;
    CHECK(!run(FX_WATER, 0));
    f.height = 0;
    CHECK(!w.host.water(&w, invalid, &h) && !w.host.set_water(&w, invalid, 2));
    CHECK(!w.host.set_water(&w, site, NAN) && !w.host.set_water(&w, site, INFINITY));
    CHECK(!w.host.set_water(&w, site, -50.1f) && !w.host.set_water(&w, site, 300.1f));
    f.fail_water = true;
    CHECK(!run(FX_WATER, 0) && !f.water_writes);
    f.fail_water = false;
    CHECK(run(FX_WATER, 0) && s.phase == FX_STARTING && f.height == 6.25f);
    CHECK(s.scene.initial.water.baseline == 0 && s.scene.initial.water.site.z == 8);
    tick(50);
    CHECK(s.phase == FX_RUNNING && s.seconds == 10);
    tick(10049);
    CHECK(s.seconds == 1 && f.height == 6.25f && f.water_writes == 1);
    tick(10050);
    CHECK(s.phase == FX_RESTORING && f.height == 0 && f.water_writes == 2);
    tick(10550);
    CHECK(!s.active && s.phase == FX_IDLE);
    CHECK(w.host.set_water(&w, site, -50) && w.host.set_water(&w, site, 300));
    if (!hook) CHECK(!f.ipc_reads && !f.scans && !f.batches);
}

static void cars(void)
{
    ps5_stream_world_sync(&w, true, true);
    f.ipc.veh_count = STREAM_IPC_MAX_VEHS;
    for (unsigned i = 0; i < STREAM_IPC_MAX_VEHS; ++i) {
        f.ipc.vehs[i] = (StreamVehSnap){
            .id = UINT64_C(0xA00000000) + i, .guid = {1000 + i, 2000 + i},
            .pos = {10.0f + i, 3, 5}, .speed = 7, .grounded = 1
        };
    }
}

static void traffic(StreamId id)
{
    fresh(true);
    cars();
    StreamVehSnap *v = f.ipc.vehs;
    v[0].occupied_by_player = 1;
    v[1].last_vehicle = 1;
    v[2].protected_vehicle = 1;
    v[3].grounded = 0;
    v[4].speed = 30;
    v[5].passengers = 1;
    f.ipc.veh_count = 6;
    CHECK(!run(id, 0));
    f.ipc.veh_count = 12;
    CHECK(run(id, 0) && s.seconds == 8 && s.scene.initial.traffic.count == 6);
    CHECK(!f.batches);
    tick(300);
    StreamIpcBlock *b = &f.ipc;
    CHECK(f.batches == 1 && b->motion_count == 6 && b->motion_seq == 1 && b->motion_ttl == 12);
    CHECK(b->light_count == (id == FX_METEORS ? 16u : 8u) && b->light_seq == 1 && b->light_ttl == 12);
    CHECK(b->lights[0].rgb == (id == FX_METEORS ? 0xfff6dau : 0xe3caffu));
    CHECK(b->lights[0].radius == (id == FX_METEORS ? 6 : 4));
    for (unsigned i = 0; i < b->motion_count; ++i) {
        const StreamMotionItem *m = &b->motions[i];
        CHECK(m->id == v[6+i].id && !memcmp(m->guid, v[6+i].guid, sizeof(m->guid)));
        CHECK(hypotf(m->vx, m->vy) > 0 && isfinite(m->vz) && m->vz > 0 && m->vz <= 9.5f);
    }
    script_tick();
    tick(310);
    CHECK(f.batches == 1 && b->motion_ttl == 11 && b->light_ttl == 11);
    v[7].passengers = 1;
    tick(320);
    CHECK(f.batches == 2 && b->motion_count == 5 && b->motion_seq == 2 && b->motion_ttl == 12);
    CHECK(b->motions[0].id == v[6].id && b->motions[1].id == v[8].id);
    CHECK(b->light_seq == 2 && b->light_ttl == 12 && !w.light_count);
    tick(7999);
    CHECK(s.seconds == 1 && b->motion_count == 5);
    script_tick();
    tick(8000);
    CHECK(s.phase == FX_IDLE && !s.active && !b->motion_count && b->motion_seq == 4);
    CHECK(b->motion_ttl == 12 && b->light_seq == 3 && b->light_ttl == 11);
    for (int i = 0; i < 12; ++i) script_tick();
    CHECK(!b->light_ttl && !b->motion_ttl && f.batches == 4);
}

static void batches(void)
{
    fresh(true);
    cars();
    ScenePoint p = {1, 2, 3};
    StreamVehSnap *v = f.ipc.vehs;
    CHECK(!w.host.motion(&w, 42, p));
    for (unsigned i = 0; i < STREAM_IPC_MAX_MOTIONS; ++i) CHECK(w.host.motion(&w, v[i].id, p));
    CHECK(!w.host.motion(&w, v[STREAM_IPC_MAX_MOTIONS].id, p));
    CHECK(w.host.motion(&w, v[0].id, (ScenePoint){4, 5, 6}));
    for (unsigned i = 0; i < STREAM_IPC_MAX_LIGHTS + 1; ++i) w.host.light(&w, p, i, 2);
    CHECK(!f.batches && !f.ipc.motion_count && !f.ipc.light_count);
    ps5_stream_world_sync(&w, true, true);
    CHECK(f.batches == 1 && f.ipc.motion_count == STREAM_IPC_MAX_MOTIONS);
    CHECK(f.ipc.motions[0].vx == 4 && f.ipc.motions[0].vy == 5 && f.ipc.motions[0].vz == 6);
    CHECK(f.ipc.light_count == STREAM_IPC_MAX_LIGHTS && f.ipc.lights[0].rgb == 0);
    script_tick();
    w.host.light(&w, p, 123, 5);
    ps5_stream_world_flush_frame(&w);
    CHECK(f.ipc.light_count == 1 && f.ipc.lights[0].rgb == 123 && f.ipc.lights[0].z == 3);
    CHECK(f.ipc.motion_ttl == 11 && f.ipc.motion_seq == 1 && f.batches == 2);
    w.host.release_motion(&w, v[0].id);
    f.reject_offset = IPC(motion_seq);
    ps5_stream_world_flush_frame(&w);
    CHECK(f.ipc.motion_count == 6 && w.motions_dirty);
    f.reject_offset = SIZE_MAX;
    ps5_stream_world_sync(&w, true, true);
    ps5_stream_world_flush_frame(&w);
    CHECK(f.batches == 3 && f.ipc.motion_count == 5 && f.ipc.motion_seq == 2);
    CHECK(f.ipc.motions[0].id == v[1].id && !w.motions_dirty && !w.lights_dirty);
}

static void dog_request(void)
{
    fresh(true);
    CHECK(run(FX_DOG, 0) && s.phase == FX_STARTING && s.seconds == 5);
    queued(STREAM_CMD_PREPARE_DOG, GTA6_DOG_MODEL_HASH, f.model_idx);
    script_tick();
    tick(50);
    CHECK(f.ipc.dog_state == STREAM_DOG_WAIT_MODEL && !s.scene.requested);
    script_tick();
    tick(100);
    CHECK(f.ipc.dog_state == STREAM_DOG_WAIT_VAR && !s.scene.requested);
    script_tick();
    tick(150);
    CHECK(f.ipc.dog_loaded && s.phase == FX_STARTING && s.scene.requested);
    queued(STREAM_CMD_SWAP_TO_DOG, GTA6_DOG_MODEL_HASH, 0);
}

static void dog(void)
{
    fresh(true);
    SceneAvatar av;
    uint64_t actor = w.session_actor;
    f.ipc.player_guid[0] = f.ipc.player_guid[1] = 0;
    CHECK(!run(FX_DOG, 0));
    f.ipc.player_guid[0] = UINT64_C(0x9E3779B97F4A7C15);
    f.ipc.player_guid[1] = 1;
    ps5_stream_world_sync(&w, false, true);
    CHECK(w.host.avatar(&w, actor, &av) && av.appearance == 2);
    f.ipc.player_guid[0] ^= 1;
    ps5_stream_world_sync(&w, false, true);
    CHECK(w.host.avatar(&w, actor, &av) && av.appearance == 3);
    CHECK(!w.host.prepare(&w, w.host.dog, w.host.dog) && !w.host.prepare(&w, av, av));
    CHECK(!w.host.set_avatar(&w, actor, (SceneAvatar){0}));
    f.fail_lookup = true;
    CHECK(!run(FX_DOG, 0));
    f.fail_lookup = false;
    f.model_idx = 0;
    CHECK(!run(FX_DOG, 0) && !f.ipc.cmd_seq);
    CHECK(w.host.loaded(&w, av));
    f.ipc.dog_loaded = 1;
    CHECK(!w.host.loaded(&w, w.host.dog));

    dog_request();
    actor = s.scene.actor;
    SceneAvatar original = s.scene.initial.avatar;
    script_tick();
    tick(200);
    CHECK(s.phase == FX_RUNNING && s.seconds == 12 && f.ipc.player_ped_ptr == DOG_PED);
    ScenePlayer p;
    CHECK(w.host.player(&w, &p) && p.actor == actor && actor == w.session_actor);
    CHECK(w.host.avatar(&w, actor, &av) && av.appearance == 1 && av.model == w.host.dog.model);
    tick(12199);
    CHECK(s.seconds == 1 && f.ipc.dog_swapped);
    tick(12200);
    CHECK(s.phase == FX_RESTORING);
    queued(STREAM_CMD_RESTORE_ORIG, ORIGINAL, 0);
    script_tick();
    CHECK(f.ipc.player_ped_ptr == PED && !f.ipc.dog_swapped);
    ++f.ipc.player_guid[1];
    tick(12700);
    CHECK(s.phase == FX_RESTORING && f.ipc.cmd_seq == 3);
    --f.ipc.player_guid[1];
    tick(13200);
    CHECK(w.host.avatar(&w, actor, &av) && av.appearance == original.appearance && av.model == ORIGINAL);
    queued(STREAM_CMD_RELEASE_DOG, GTA6_DOG_MODEL_HASH, 0);
    script_tick();
    CHECK(s.phase == FX_IDLE && !s.active && !f.ipc.dog_loaded && f.ipc.dog_state == STREAM_DOG_IDLE);
}

static void dog_cancel(void)
{
    fresh(true);
    CHECK(run(FX_DOG, 0));
    script_tick();
    CHECK(run(FX_CLEAR, 1) && s.phase == FX_IDLE);
    queued(STREAM_CMD_RELEASE_DOG, GTA6_DOG_MODEL_HASH, 0);
    script_tick();
    CHECK(!f.ipc.dog_loaded && f.ipc.player_ped_ptr == PED);

    dog_request();
    CHECK(run(FX_CLEAR, 151) && s.phase == FX_RESTORING);
    script_tick();
    tick(651);
    queued(STREAM_CMD_RESTORE_ORIG, ORIGINAL, 0);
    script_tick();
    tick(1151);
    CHECK(s.phase == FX_RESTORING && f.ipc.dog_loaded);
    tick(1651);
    queued(STREAM_CMD_RELEASE_DOG, GTA6_DOG_MODEL_HASH, 0);
    script_tick();
    CHECK(s.phase == FX_IDLE && f.ipc.player_ped_ptr == PED);

    fresh(true);
    CHECK(run(FX_DOG, 0));
    script_tick();
    ps5_stream_world_sync(&w, false, false);
    tick(50);
    CHECK(s.phase == FX_IDLE && !s.active);
    queued(STREAM_CMD_RELEASE_DOG, GTA6_DOG_MODEL_HASH, 0);

    dog_request();
    script_tick();
    tick(200);
    uint64_t actor = s.scene.actor;
    ps5_stream_world_sync(&w, false, false);
    tick(300);
    CHECK(s.phase == FX_RESTORING && !s.seconds);
    ps5_stream_world_sync(&w, false, true);
    tick(800);
    // Never issue a restore for a different session, even if the snapshot still shows the dog.
    CHECK(w.session_actor != actor && s.phase == FX_RESTORING && f.ipc.cmd_seq == 2);
}

static void trampoline(void)
{
    uint64_t base = UINT64_C(0x400000);
    uint64_t site = base + GTA6_RVA_SCRIPT_TICK_CALL_SITE;
    uint64_t tramp = base + GTA6_CAVE_PREF_START + 0x400u;
    uint64_t target = UINT64_C(0x9200401234);
    uint8_t stock[5] = { 0xE8u, 0x50u, 0x4Eu, 0x38u, 0xF9u };
    uint8_t call5[5] = {0}, out[CAVE_TRAMP_SIZE] = {0};
    uint64_t block = UINT64_C(0x9200400000);
    CHECK(CAVE_PRIVATE_SIZE == 0x20000 && CAVE_MAX_SIZE == 0x10000);
    CHECK(CAVE_SHARED_OFFSET == 0x10000 && CAVE_UI_OFFSET == 0x14000 && CAVE_STREAM_OFFSET == 0x18000);
    CHECK(CAVE_STREAM_SIZE == 0x8000 && CAVE_TRAMP_SIZE == 16);
    CHECK(ps5_cave_layout_valid(block, 13937, block + CAVE_SHARED_OFFSET, true));
    CHECK(ps5_cave_layout_valid(block, CAVE_MAX_SIZE, block + CAVE_SHARED_OFFSET, true));
    CHECK(!ps5_cave_layout_valid(block, CAVE_MAX_SIZE + 1, block + CAVE_SHARED_OFFSET, true));
    CHECK(!ps5_cave_layout_valid(block, 13937, block + 0x3000, true));
    CHECK(!ps5_cave_layout_valid(block, 13937, block + 0x3000, false));
    CHECK(!ps5_cave_layout_valid(block, 1, block - 1, false));
    CHECK(!ps5_cave_layout_valid(UINT64_MAX - 10, 11, block, false));
    CHECK(!ps5_cave_layout_valid(block, 0, block + CAVE_SHARED_OFFSET, true));
    CHECK(!ps5_script_needs_trampoline(site, site + 0x7FFEFFFFu));
    CHECK(ps5_script_needs_trampoline(site, site + 0x7FFF0000u));
    CHECK(ps5_script_needs_trampoline(block, block - 0x7FFF0000u));
    CHECK(!ps5_build_script_trampoline(base, site, 0, target, stock, call5, out));

    CHECK(ps5_build_script_trampoline(base, site, tramp, target, stock, call5, out));
    CHECK(call5[0] == 0xE8u);
    int32_t call_rel = 0;
    memcpy(&call_rel, call5 + 1, 4);
    CHECK((uint64_t)((int64_t)(site + 5u) + call_rel) == tramp);
    CHECK(out[0] == 0x48u && out[1] == 0xB8u);
    uint64_t got_target = 0;
    memcpy(&got_target, out + 2, 8);
    CHECK(got_target == target);
    CHECK(out[10] == 0xFFu && out[11] == 0xE0u && out[15] == 0xCCu);
    CHECK(ps5_build_script_trampoline(base, site, 0, site - 400u, stock, call5, out));
    memcpy(&call_rel, call5 + 1, 4);
    CHECK(call_rel == -405 && out[0] == 0 && out[15] == 0);

    // Reject VI-Patch jump or mismatched call target or out-of-range trampoline.
    uint8_t vipatch[5] = { 0xE9u, 0x00u, 0xD6u, 0x2Eu, 0x02u };
    CHECK(!ps5_build_script_trampoline(base, site, tramp, target, vipatch, call5, out));
    uint8_t wrong_call[5] = { 0xE8u, 0x51u, 0x4Eu, 0x38u, 0xF9u };
    CHECK(!ps5_build_script_trampoline(base, site, tramp, target, wrong_call, call5, out));
    CHECK(!ps5_build_script_trampoline(base, site, UINT64_C(0x9200400000), target, stock, call5, out));
}

static bool trig_plane_ok(void *ctx)
{
    ++(*(int *)ctx);
    return true;
}

typedef struct {
    int spawned_veh;
    uint32_t painted_hash;
    uint32_t weather_hash;
    uint32_t weather_ms;
    bool tags_enabled, vehicle_tagged, guard_tagged;
    char vehicle_tag[48];
    int despawns;
    int toasts;
    char last_toast[128];
    float last_toast_sec;
    int sjumps;
    float last_sjump_h;
    uint32_t last_sjump_dur;
    bool last_sjump_instant;
    int guards;
    char last_guard_donor[32];
    int despawn_guards;
    int wanted_stars;
    bool never_wanted;
    int time_h, time_m, time_freeze;
    bool no_ragdoll;
    bool rainbow;
    float impulse_val;
    bool impulse_up;
    float launch_vz;
    float skydive_h;
    int tp_wp;
    int heals;
} TriggerMock;

static bool trig_spawn(void *ctx, int id, const char *tag)
{
    TriggerMock *m = ctx;
    m->spawned_veh = id;
    m->vehicle_tagged = tag != NULL;
    snprintf(m->vehicle_tag, sizeof(m->vehicle_tag), "%s", tag ? tag : "");
    return true;
}

static bool trig_tags(void *ctx, bool enabled)
{
    ((TriggerMock *)ctx)->tags_enabled = enabled;
    return true;
}

static bool trig_paint(void *ctx, uint32_t hash)
{
    ((TriggerMock *)ctx)->painted_hash = hash ? hash : ps5_stream_paint_hash(0);
    return true;
}

static bool trig_weather(void *ctx, uint32_t hash, uint32_t ms)
{
    TriggerMock *m = ctx;
    m->weather_hash = hash;
    m->weather_ms = ms;
    return true;
}

static bool trig_despawn(void *ctx)
{
    ++((TriggerMock *)ctx)->despawns;
    return true;
}

static bool trig_toast(void *ctx, const char *text, float sec)
{
    TriggerMock *m = ctx;
    ++m->toasts;
    snprintf(m->last_toast, sizeof(m->last_toast), "%s", text);
    m->last_toast_sec = sec;
    return true;
}

static bool trig_sjump(void *ctx, float h, uint32_t dur, bool instant)
{
    TriggerMock *m = ctx;
    ++m->sjumps;
    m->last_sjump_h = h;
    m->last_sjump_dur = dur;
    m->last_sjump_instant = instant;
    return true;
}

static bool trig_guard(void *ctx, const char *donor)
{
    TriggerMock *m = ctx;
    ++m->guards;
    m->guard_tagged = donor != NULL;
    snprintf(m->last_guard_donor, sizeof(m->last_guard_donor), "%s", donor ? donor : "");
    return true;
}

static bool trig_despawn_guards(void *ctx)
{
    ++((TriggerMock *)ctx)->despawn_guards;
    return true;
}

static bool trig_wanted(void *ctx, int stars) { ((TriggerMock *)ctx)->wanted_stars = stars; return true; }
static bool trig_never_wanted(void *ctx, uint32_t d, bool p) { ((TriggerMock *)ctx)->never_wanted = p || d > 0u; return true; }
static bool trig_time(void *ctx, int h, int m, int fr) {
    TriggerMock *t = ctx; t->time_h = h; t->time_m = m; t->time_freeze = fr; return true;
}
static bool trig_no_ragdoll(void *ctx, uint32_t d, bool p) { ((TriggerMock *)ctx)->no_ragdoll = p || d > 0u; return true; }
static bool trig_rainbow(void *ctx, uint32_t d, bool p) { ((TriggerMock *)ctx)->rainbow = p || d > 0u; return true; }
static bool trig_impulse(void *ctx, bool up, float v) {
    TriggerMock *t = ctx; t->impulse_up = up; t->impulse_val = v; return true;
}
static bool trig_launch(void *ctx, float vz) { ((TriggerMock *)ctx)->launch_vz = vz; return true; }
static bool trig_skydive(void *ctx, float h) { ((TriggerMock *)ctx)->skydive_h = h; return true; }
static bool trig_tp_wp(void *ctx) { ++((TriggerMock *)ctx)->tp_wp; return true; }
static bool trig_heal(void *ctx) { ++((TriggerMock *)ctx)->heals; return true; }

static void hud_movies(void)
{
    CHECK(!ps5_hud_candidate(NULL) && !ps5_hud_candidate(""));
    CHECK(ps5_hud_candidate("str:00048(1063843),824569,"));
    CHECK(ps5_hud_candidate(",824569,"));
    CHECK(ps5_hud_candidate("ui/hud_modular.gfx"));
    CHECK(!ps5_hud_candidate("(1063843)") && !ps5_hud_candidate("(1063844)") &&
          !ps5_hud_candidate("(1063846)"));
    CHECK(!ps5_hud_candidate("str:00049(1063844),314637,"));
    CHECK(!ps5_hud_candidate("str:00051(1063846),12107,"));
    CHECK(!ps5_hud_candidate("str:00048(1063843),8245690,"));
    CHECK(!ps5_hud_candidate("str:00048(1063843),1824569,"));
    CHECK(!ps5_hud_candidate("str:00048(1063843),1379793,"));
    CHECK(!ps5_hud_candidate("hud_modular,1379793,824569,"));
    CHECK(!ps5_hud_candidate("str:00047(1063842),777088,"));

    static CaveUiBlock old;
    HudCandidates live = {.movies = {{19, 91}, {20, 92}}, .count = 2};
    old.hud_target_obj = 19;
    old.hud_movie = 92;
    old.hud_root_ok = 1;
    old.hud_vals[HUD_ROOT].value = 123;
    CHECK(!ps5_prepare_ui_block(&old, &live));
    CHECK(!old.hud_root_ok && !old.hud_target_obj && !old.hud_movie && !old.hud_vals[HUD_ROOT].value);
    old.hud_target_obj = 20;
    old.hud_movie = 92;
    old.hud_root_ok = 2;
    CHECK(!ps5_prepare_ui_block(&old, &live) && !old.hud_target_obj);
    old.hud_target_obj = 20;
    old.hud_movie = 92;
    old.hud_root_ok = 1;
    live.count = 1;
    CHECK(!ps5_prepare_ui_block(&old, &live) && !old.hud_target_obj);
}

static void legacy_durations(void)
{
    fresh(true);
    CHECK(ps5_stream_world_super_jump(&w, 0, 1, false));
    queued(STREAM_CMD_SUPER_JUMP, 2000, 0);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_super_jump(&w, 0, UINT32_MAX, true));
    queued(STREAM_CMD_SUPER_JUMP, 60000, 1);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_never_wanted(&w, 2001, false));
    queued(STREAM_CMD_SET_WANTED, UINT32_MAX, 2001);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_never_wanted(&w, 0, false));
    queued(STREAM_CMD_SET_WANTED, UINT32_MAX, 0);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_no_ragdoll(&w, UINT32_MAX, false));
    queued(STREAM_CMD_NO_RAGDOLL, 300000, 0);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_no_ragdoll(&w, 2001, true));
    queued(STREAM_CMD_NO_RAGDOLL, UINT64_MAX, 0);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_rainbow_car(&w, 1, false));
    queued(STREAM_CMD_RAINBOW_CAR, 2000, 0);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_rainbow_car(&w, 0, true));
    queued(STREAM_CMD_RAINBOW_CAR, UINT64_MAX, 0);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_rainbow_car(&w, 0, false));
    queued(STREAM_CMD_RAINBOW_CAR, 0, 0);
}

static void overlay_requests(void)
{
    fresh(true);
    StreamBannerReq *q = &f.ipc.banner_req;
    CHECK(ps5_stream_world_set_wanted(&w, 3));
    CHECK(!ps5_stream_world_hud_overlay(&w, "\t \n \x7f", 12, HUD_POS_TOP, 1));
    CHECK(ps5_stream_world_hud_overlay(&w, "  A<  & >\t  \n  Zoë 雪  \nignored", 0, HUD_POS_TOP_RIGHT, 45));
    CHECK(q->seq == 1 && !q->ack && q->font_px == 64 && q->duration_us == 30000000);
    CHECK(!strcmp(q->text, "A< & >\nZoë 雪"));
    CHECK(!strcmp(q->html, "<p align=\"center\"><font face=\"$font30\" size=\"64\" color=\"#FFFFFF\">"
                           "A&lt; &amp; &gt;<br/>Zoë 雪</font></p>"));
    CHECK(q->box[0] == 3700 - q->box[2] && q->box[1] == 220);
    float two_lines = q->box[3];
    queued(STREAM_CMD_SET_WANTED, 3, 0);
    CHECK(!ps5_stream_world_hud_overlay(&w, "Busy", 32, 0, 1));
    CHECK(q->seq == 1 && !strcmp(q->text, "A< & >\nZoë 雪"));
    q->ack = q->seq;
    for (uint32_t i = 0; i < HUD_POS_COUNT; ++i) {
        CHECK(ps5_stream_world_hud_overlay(&w, "One line", 32, i, 2.5f));
        CHECK(q->pos == i && q->duration_us == 2500000 && q->seq == q->ack + 1);
        float x = q->box[0], y = q->box[1], width = q->box[2], h = q->box[3];
        CHECK(h < two_lines && width > 48 && h > 32);
        CHECK(x >= 140 && x + width <= 3700 && y >= 96 && y + h <= 2160);
        if (i == HUD_POS_BOTTOM_LEFT || i == HUD_POS_TOP_LEFT) CHECK(x == 140);
        else if (i == HUD_POS_TOP_RIGHT || i == HUD_POS_BOTTOM_RIGHT) CHECK(x == 3700 - width);
        else CHECK(x == (3840 - width) / 2);
        if (i == HUD_POS_BOTTOM_LEFT) CHECK(y == 2160 - 620 - h);
        else if (i == HUD_POS_BOTTOM || i == HUD_POS_BOTTOM_RIGHT) CHECK(y == 2010 - h);
        else if (i == HUD_POS_TOP_RIGHT) CHECK(y == 220);
        else if (i == HUD_POS_CENTER) CHECK(y == (2160 - h) / 2);
        else CHECK(y == 96);
        q->ack = q->seq;
    }
    CHECK(ps5_stream_world_hud_overlay(&w, "First\nSecond", 60, HUD_POS_BOTTOM_LEFT, 2));
    CHECK(q->box[0] == 140 && q->box[1] == 2160 - 620 - q->box[3] && q->box[1] >= 96);
    q->ack = q->seq;
    CHECK(ps5_stream_world_hud_overlay(&w, "iiiiiiii", 12, 99, -10));
    CHECK(q->font_px == 36 && q->duration_us == 1000000 && q->pos == HUD_POS_TOP);
    float narrow = q->box[2];
    q->ack = q->seq;
    CHECK(ps5_stream_world_hud_overlay(&w, "WWWWWWWW\ni", 12, 0, 1));
    CHECK(q->box[2] > narrow);
    q->ack = q->seq;
    char buf[256];
    memset(buf, 'W', sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    CHECK(ps5_stream_world_hud_overlay(&w, buf, 88, HUD_POS_BOTTOM_RIGHT, NAN));
    CHECK(q->font_px == 120 && q->duration_us == 4000000 && strlen(q->text) == 120);
    CHECK(q->box[0] == 140 && q->box[2] == 3560);
    q->ack = q->seq;
    strcpy(buf + 119, "é");
    CHECK(ps5_stream_world_hud_overlay(&w, buf, 36, 0, 2));
    CHECK(strlen(q->text) == 119 && strstr(q->html, "W</font></p>"));
    q->ack = q->seq;
    memset(buf, '&', 150);
    buf[150] = 0;
    CHECK(ps5_stream_world_hud_overlay(&w, buf, 88, 0, 3));
    const char *body = strstr(q->html, "&amp;");
    CHECK(body && strlen(q->html) < HUD_BANNER_HTML_CAP && strlen(q->text) < 120);
    for (size_t i = 0; q->text[i]; ++i, body += 5) CHECK(!strncmp(body, "&amp;", 5));
    CHECK(!strcmp(body, "</font></p>"));
    uint32_t prior = q->seq;
    CHECK(ps5_stream_world_overlay_enabled(&w, false));
    CHECK(!f.ipc.overlay_enabled && !q->text[0] && !q->html[0] && !q->duration_us && q->seq == prior + 1);
    q->ack = q->seq;
    CHECK(!ps5_stream_world_hud_overlay(&w, "disabled", 32, 0, 1));
    CHECK(ps5_stream_world_overlay_enabled(&w, true) && f.ipc.overlay_enabled);
    f.reject_offset = IPC(banner_req.seq);
    CHECK(!ps5_stream_world_hud_overlay(&w, "unpublished", 32, 0, 1));
    CHECK(q->ack == q->seq && w.snap.banner_req.seq == q->seq);
    CHECK(!ps5_stream_world_overlay_enabled(&w, false) && w.snap.overlay_enabled && f.ipc.overlay_enabled);
    f.reject_offset = IPC(overlay_enabled);
    CHECK(!ps5_stream_world_overlay_enabled(&w, false) && w.snap.overlay_enabled && f.ipc.overlay_enabled);
    queued(STREAM_CMD_SET_WANTED, 3, 0);
    CHECK(!f.ipc.toast_seq);
    ps5_stream_world_sync(&w, false, false);
    CHECK(!ps5_stream_world_hud_overlay(&w, "idle", 32, 0, 1));
    fresh(false);
    CHECK(!ps5_stream_world_overlay_enabled(&w, true));
    CHECK(!ps5_stream_world_hud_overlay(&w, "no script", 32, 0, 1));
}

static void creator_actions_and_trigger(void)
{
    // 1. Direct PS5 creator commands via Ps5StreamWorld IPC
    fresh(true);
    CHECK(ps5_stream_weather_hash("Sunny") == GTA6_WEATHER_SUNNY_HASH);
    CHECK(ps5_stream_weather_hash("hurricane") == GTA6_WEATHER_HURRICANE_HASH);
    CHECK(ps5_stream_weather_hash("unknown_weather") == 0u);

    uint32_t c0 = ps5_stream_paint_hash(0);
    uint32_t c1 = ps5_stream_paint_hash(1);
    CHECK(c0 != 0u && c1 != 0u && c0 != c1);
    CHECK(ps5_stream_world_paint_vehicle(&w, 0u));
    queued(STREAM_CMD_PAINT_VEH, c0, 0u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_paint_vehicle(&w, 0u));
    queued(STREAM_CMD_PAINT_VEH, c1, 0u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;

    CHECK(ps5_stream_world_set_weather_hash(&w, GTA6_WEATHER_SUNNY_HASH, false));
    queued(STREAM_CMD_SET_WEATHER, GTA6_WEATHER_SUNNY_HASH, 0u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;

    // Untagged spawn takes precedence. Neither a failed attempt nor a new
    // request before acknowledgement may redirect a delete to a different car.
    CHECK(!ps5_stream_world_despawn_vehicle(&w, 0u));
    f.ipc.last_veh_ptr = 0x20000;
    f.ipc.script_us = UINT64_C(0x100023456);
    ps5_stream_track_spawn(&w, 0x30000, 45);
    CHECK(ps5_stream_world_despawn_vehicle(&w, 0u));
    queued(STREAM_CMD_DESPAWN_VEH, 0x30000, (UINT64_C(0x23456) << 32) | 45);
    f.ipc.dbg[DBG_DESPAWN] = 0x60000;
    f.ipc.cmd_ok = 0;
    CHECK(ps5_stream_refresh(&w) && w.spawn_handle == 45 && w.spawn_ptr == 0x30000);
    CHECK(!ps5_stream_world_despawn_vehicle(&w, 0u));
    CHECK(!ps5_stream_world_set_weather_hash(&w, SUNNY, 3000));
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    // 0.23 returned ok=1 and 0x60000 on dispatch without verifying deletion.
    f.ipc.cmd_ok = 1;
    CHECK(ps5_stream_refresh(&w) && w.spawn_handle == 45 && w.spawn_ptr == 0x30000);
    f.ipc.cmd_ok = 0;
    CHECK(ps5_stream_world_despawn_vehicle(&w, 0u));
    queued(STREAM_CMD_DESPAWN_VEH, 0x30000, (UINT64_C(0x23456) << 32) | 45);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    f.ipc.cmd_ok = 1;
    f.ipc.dbg[DBG_DESPAWN] = 0xe0000;
    DespawnCheck *check = &DESPAWN_CHECK(&f.ipc);
    *check = (DespawnCheck){.ptr = 0x30000, .handle = 45, .phase = DV_WATCH,
                            .until_us = f.ipc.script_us + 45000000};
    CHECK(!ps5_stream_world_despawn_vehicle(&w, 0u));
    CHECK(!w.spawn_handle && !w.spawn_ptr && w.spawn_known);
    // Reappearance at 29 s only becomes retriable after a positive script
    // match and a failed/blocked cleanup. Never fall back to 0x20000.
    f.ipc.script_us += 29000000;
    check->phase = DV_LATE;
    CHECK(!ps5_stream_world_despawn_vehicle(&w, 0u));
    check->phase = DV_RETURNED;
    CHECK(ps5_stream_world_despawn_vehicle(&w, 0u));
    queued(STREAM_CMD_DESPAWN_VEH, 0x30000, (f.ipc.script_us << 32) | 45);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    f.ipc.script_us = check->until_us;
    CHECK(!ps5_stream_world_despawn_vehicle(&w, 0u));
    check->phase = DV_IDLE;

    CHECK(ps5_stream_world_hud_toast(&w, "BelotoViewer\nRandom Car Color\x07", 25.0f));
    CHECK(f.ipc.toast_seq == 1 && !f.ipc.toast_ack && f.ipc.cmd_op == STREAM_CMD_DESPAWN_VEH);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(!strcmp(f.ipc.toast_text, "BelotoViewer Random Car Color"));
    CHECK(f.ipc.toast_sec == 15.0f);
    CHECK(!ps5_stream_world_hud_toast(&w, "   \n\t ", 3.0f));

    // Beta: Super Jump IPC (precomputes exact vz, clamps height/duration, supports cancel with 0 ms)
    CHECK(ps5_stream_world_super_jump(&w, 12.0f, 15000u, true));
    queued(STREAM_CMD_SUPER_JUMP, 15000u, 1u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(fabsf(f.ipc.sjump_vz - (sqrtf(19.62f * 12.0f + 0.962361f) - 0.981f)) < 0.01f);
    CHECK(ps5_stream_world_super_jump(&w, 0.0f, 0u, false));
    queued(STREAM_CMD_SUPER_JUMP, 0u, 0u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;

    // Beta: Spawn & despawn bodyguard IPC (uses resident player_model + stores donor tag)
    CHECK(ps5_stream_world_spawn_bodyguard(&w, "Mia\x07"));
    queued(STREAM_CMD_SPAWN_GUARD, f.model_idx, 0u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(!strcmp(f.ipc.pending_donor, "Mia"));
    f.ipc.guard_pending = 1;
    CHECK(!ps5_stream_world_spawn_bodyguard(&w, "late"));
    CHECK(!strcmp(f.ipc.pending_donor, "Mia") && f.ipc.guard_pending);
    f.ipc.guard_pending = 0;
    CHECK(ps5_stream_world_spawn_bodyguard(&w, NULL));
    queued(STREAM_CMD_SPAWN_GUARD, f.model_idx, 1u);
    CHECK(!strcmp(f.ipc.pending_donor, "Bodyguard"));
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_nametags(&w, true));
    CHECK(f.ipc.nametags_enabled && ps5_stream_world_tag_vehicle(&w, 123, 45, 67, "<A>&\"\\  Zoe\t"));
    CHECK(!strcmp(f.ipc.vehicle_tag.label, "A Zoe") && f.ipc.vehicle_tag.ptr == 123 &&
          f.ipc.vehicle_tag.handle == 45 && f.ipc.vehicle_tag.model == 67 && f.ipc.vehicle_tag.seq == 1);
    CHECK(!ps5_stream_world_tag_vehicle(&w, 234, 56, 78, "later"));
    f.ipc.vehicle_tag.ack = 1;
    CHECK(ps5_stream_world_nametags(&w, false) && !f.ipc.nametags_enabled);
    CHECK(!ps5_stream_world_tag_vehicle(&w, 234, 56, 78, "off"));
    CHECK(ps5_stream_world_set_weather_hash(&w, GTA6_WEATHER_SUNNY_HASH, 150000));
    queued(STREAM_CMD_SET_WEATHER, GTA6_WEATHER_SUNNY_HASH, (UINT64_C(150000) << 32) | 1);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_set_weather_hash(&w, GTA6_WEATHER_SUNNY_HASH, UINT32_MAX));
    queued(STREAM_CMD_SET_WEATHER, GTA6_WEATHER_SUNNY_HASH, (UINT64_C(300000) << 32) | 1);
    CHECK(ps5_stream_world_hud_toast(&w, "test", 2));
    queued(STREAM_CMD_SET_WEATHER, GTA6_WEATHER_SUNNY_HASH, (UINT64_C(300000) << 32) | 1);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_set_weather_hash(&w, 0, 0));
    queued(STREAM_CMD_SET_WEATHER, 0, 0);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_despawn_bodyguards(&w));
    queued(STREAM_CMD_DESPAWN_GUARDS, 0u, 0u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;

    // Leonida-ported powers IPC checks (wanted, time, no-ragdoll, rainbow, boost/hop, launch, skydive, waypoint)
    CHECK(ps5_stream_world_set_wanted(&w, 5));
    queued(STREAM_CMD_SET_WANTED, 5u, 0u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_never_wanted(&w, 0u, true));
    queued(STREAM_CMD_SET_WANTED, UINT64_C(0xFFFFFFFF), UINT64_MAX);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_set_time(&w, 22, 30, 1));
    queued(STREAM_CMD_SET_TIME, 22u | (30u << 8), 1u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_no_ragdoll(&w, 20000u, false));
    queued(STREAM_CMD_NO_RAGDOLL, 20000u, 0u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_rainbow_car(&w, 15000u, false));
    queued(STREAM_CMD_RAINBOW_CAR, 15000u, 0u);
    CHECK(f.ipc.paint_palette[0] == c0 && f.ipc.paint_palette[1] == c1);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_vehicle_impulse(&w, false, 60.0f));
    queued(STREAM_CMD_VEH_IMPULSE, 0u, 0u);
    CHECK(fabsf(f.ipc.power_f0 - 60.0f) < 0.01f);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_vehicle_impulse(&w, true, 16.0f));
    queued(STREAM_CMD_VEH_IMPULSE, 1u, 0u);
    CHECK(fabsf(f.ipc.power_f0 - sqrtf(19.62f * 16.0f)) < 0.01f);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_launch_traffic(&w, 28.0f));
    queued(STREAM_CMD_LAUNCH_TRAFFIC, 0u, 0u);
    CHECK(fabsf(f.ipc.power_f0 - 28.0f) < 0.01f);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_skydive(&w, 250.0f));
    queued(STREAM_CMD_TELEPORT, 0u, 0u);
    CHECK(fabsf(f.ipc.power_f0 - 250.0f) < 0.01f);
    f.ipc.cmd_ack = f.ipc.cmd_seq;
    CHECK(ps5_stream_world_tp_waypoint(&w));
    queued(STREAM_CMD_TELEPORT, 1u, 0u);
    f.ipc.cmd_ack = f.ipc.cmd_seq;

    // Commands refuse cleanly when out of gameplay or without script hook.
    ps5_stream_world_sync(&w, false, false);
    CHECK(!ps5_stream_world_paint_vehicle(&w, 0u));
    CHECK(!ps5_stream_world_despawn_vehicle(&w, 0u));
    CHECK(!ps5_stream_world_hud_toast(&w, "Hi", 3.0f));

    // 2. Unified POST /trigger parsing, custom duration + boost, custom onEnd reset, and toast
    fresh(true);
    TriggerMock tm = {0};
    StreamTriggerOps tops = {
        .ctx = &tm,
        .spawn_vehicle = trig_spawn,
        .nametags = trig_tags,
        .paint_vehicle = trig_paint,
        .set_weather = trig_weather,
        .despawn_vehicle = trig_despawn,
        .hud_toast = trig_toast,
        .super_jump = trig_sjump,
        .spawn_bodyguard = trig_guard,
        .despawn_bodyguards = trig_despawn_guards,
        .set_wanted = trig_wanted,
        .never_wanted = trig_never_wanted,
        .set_time = trig_time,
        .no_ragdoll = trig_no_ragdoll,
        .rainbow_car = trig_rainbow,
        .vehicle_impulse = trig_impulse,
        .launch_traffic = trig_launch,
        .skydive = trig_skydive,
        .tp_waypoint = trig_tp_wp,
        .heal_player = trig_heal
    };
    int planes = 0;
    char out[256] = {0};

    // Remote disabled -> refused.
    CHECK(stream_trigger_dispatch(&s, &tops, 1000, trig_plane_ok, &planes,
                                  "{\"action\":\"random_color\"}", out, sizeof(out)) == 0u);
    CHECK(stream_set_remote(&s, true, 1000));

    // Malformed JSON -> refused.
    CHECK(stream_trigger_dispatch(&s, &tops, 1000, trig_plane_ok, &planes,
                                  "{bad", out, sizeof(out)) == 0u);

    // 1 Like -> random_color with in-game overlay enabled!
    size_t n = stream_trigger_dispatch(
        &s, &tops, 1000, trig_plane_ok, &planes,
        "{\"action\":\"random_color\",\"sender\":\"Mia\",\"giftName\":\"Like\",\"phase\":\"start\","
        "\"overlay\":{\"enabled\":true,\"text\":\"Mia liked -> Random Car Color\",\"duration\":5}}",
        out, sizeof(out));
    CHECK(n > 0u && strstr(out, "\"accepted\":\"random_color\"") != NULL);
    CHECK(tm.painted_hash == c0 && tm.toasts == 1 && tm.last_toast_sec == 5.0f);
    CHECK(!strcmp(tm.last_toast, "Mia liked -> Random Car Color"));

    // Spawn vehicle + custom onEnd despawn_vehicle!
    n = stream_trigger_dispatch(
        &s, &tops, 1100, trig_plane_ok, &planes,
        "{\"action\":\"vehicle\",\"value\":\"42\",\"sender\":\"Luiz\",\"phase\":\"start\"}",
        out, sizeof(out));
    CHECK(n > 0u && tm.spawned_veh == 42 && tm.vehicle_tagged && !strcmp(tm.vehicle_tag, "Luiz"));
#define TRIGGER(body) stream_trigger_dispatch(&s, &tops, 1120, trig_plane_ok, &planes, body, out, sizeof(out))
    CHECK(TRIGGER("{\"action\":\"vehicle\",\"value\":\"42\",\"sender\":\"Luiz\",\"overlay\":{\"floatingNames\":false}}"));
    CHECK(!tm.vehicle_tagged && tm.toasts == 1);
    CHECK(TRIGGER("{\"action\":\"vehicle\",\"value\":\"42\",\"overlay\":{\"floatingNames\":true},\"sender\":\"Zoe\"}"));
    CHECK(tm.vehicle_tagged && !strcmp(tm.vehicle_tag, "Zoe") && tm.toasts == 1);
    CHECK(TRIGGER("{\"action\":\"vehicle\",\"value\":\"42\"}") && !tm.vehicle_tagged);
    CHECK(TRIGGER("{\"action\":\"floating_nametags\",\"params\":{\"enabled\":true}}") && tm.tags_enabled);
    CHECK(TRIGGER("{\"action\":\"nametags\",\"params\":{\"enabled\":false}}") && !tm.tags_enabled);
    CHECK(TRIGGER("{\"action\":\"nametags\",\"value\":\"on\"}") && tm.tags_enabled);
    CHECK(TRIGGER("{\"action\":\"floating_nametags\",\"value\":\"off\"}") && !tm.tags_enabled);
    CHECK(!TRIGGER("{\"action\":\"nametags\",\"value\":\"bad\"}"));
    CHECK(!TRIGGER("{\"action\":\"nametags\",\"params\":{\"enabled\":\"true\"}}"));
    CHECK(TRIGGER("{\"action\":\"weather\",\"value\":\"sunny\",\"durationMs\":9375}"));
    CHECK(tm.weather_hash == GTA6_WEATHER_SUNNY_HASH && tm.weather_ms == 9375);
    CHECK(TRIGGER("{\"action\":\"weather\",\"value\":\"sunny\",\"durationMs\":130000}") && tm.weather_ms == 130000);
    CHECK(TRIGGER("{\"action\":\"weather\",\"value\":\"rain\",\"durationMs\":300001}") && tm.weather_ms == 300000);
    CHECK(TRIGGER("{\"action\":\"weather\",\"value\":\"rain\",\"durationMs\":0}") && !tm.weather_ms);
    CHECK(TRIGGER("{\"action\":\"weather\",\"phase\":\"end\"}") && !tm.weather_ms && !tm.weather_hash);
#undef TRIGGER
    CHECK(stream_trigger_dispatch(
        &s, &tops, 1200, trig_plane_ok, &planes,
        "{\"action\":\"vehicle\",\"value\":\"999\",\"phase\":\"start\"}", out, sizeof(out)) == 0u);
    n = stream_trigger_dispatch(
        &s, &tops, 1300, trig_plane_ok, &planes,
        "{\"action\":\"despawn_vehicle\",\"phase\":\"end\"}", out, sizeof(out));
    CHECK(n > 0u && tm.despawns == 1 && strstr(out, "\"phase\":\"end\"") != NULL);

    // Hurricane with custom duration (20s) + live duration boost (+5s) + custom onEnd revert to Sunny!
    n = stream_trigger_dispatch(
        &s, &tops, 2000, trig_plane_ok, &planes,
        "{\"action\":\"hurricane\",\"durationMs\":20000,\"sender\":\"Ana\",\"phase\":\"start\"}",
        out, sizeof(out));
    CHECK(n > 0u && s.active == FX_HURRICANE && s.scene.duration_override_ms == 20000u);
    script_tick();
    tick(2100);
    CHECK(s.phase == FX_RUNNING && s.seconds == 20u);

    // Duplicate hurricane boosts active timer by +5s!
    n = stream_trigger_dispatch(
        &s, &tops, 3100, trig_plane_ok, &planes,
        "{\"action\":\"hurricane\",\"durationMs\":5000,\"sender\":\"Beto\",\"phase\":\"start\"}",
        out, sizeof(out));
    CHECK(n > 0u && s.phase == FX_RUNNING && s.seconds == 24u);

    // An end event releases the pin regardless of the supplied preset.
    n = stream_trigger_dispatch(&s, &tops, 3200, trig_plane_ok, &planes,
                                "{\"action\":\"clear\"}", out, sizeof(out));
    CHECK(n > 0u);
    script_tick();
    tick(3700);
    script_tick();
    tick(4200);
    n = stream_trigger_dispatch(
        &s, &tops, 4300, trig_plane_ok, &planes,
        "{\"action\":\"weather\",\"params\":{\"weather\":\"sunny\"},\"phase\":\"end\"}",
        out, sizeof(out));
    CHECK(n > 0u && !tm.weather_hash && !tm.weather_ms);

    // Explicit toast action
    n = stream_trigger_dispatch(
        &s, &tops, 4400, trig_plane_ok, &planes,
        "{\"action\":\"toast\",\"params\":{\"text\":\"Combo 3x Bonus!\"},\"durationMs\":6000}",
        out, sizeof(out));
    CHECK(n > 0u && tm.toasts == 2 && !strcmp(tm.last_toast, "Combo 3x Bonus!") && tm.last_toast_sec == 6.0f);

    // Beta: Super Jump via POST /trigger (custom height + instant + phase=end cancel)
    n = stream_trigger_dispatch(
        &s, &tops, 4500, trig_plane_ok, &planes,
        "{\"action\":\"super_jump\",\"durationMs\":18000,\"params\":{\"height\":16.5,\"instant\":true}}",
        out, sizeof(out));
    CHECK(n > 0u && tm.sjumps == 1 && fabsf(tm.last_sjump_h - 16.5f) < 0.01f &&
          tm.last_sjump_dur == 18000u && tm.last_sjump_instant);
    n = stream_trigger_dispatch(
        &s, &tops, 4600, trig_plane_ok, &planes,
        "{\"action\":\"super_jump\",\"phase\":\"end\"}", out, sizeof(out));
    CHECK(n > 0u && tm.sjumps == 2 && tm.last_sjump_dur == 0u);

    // Floating names are independent of the toast overlay.
    n = stream_trigger_dispatch(
        &s, &tops, 4700, trig_plane_ok, &planes,
        "{\"action\":\"spawn_bodyguard\",\"sender\":\"TiagoFan\",\"overlay\":{\"enabled\":false,\"floatingNames\":true}}",
        out, sizeof(out));
    CHECK(n > 0u && tm.guards == 1 && !strcmp(tm.last_guard_donor, "TiagoFan"));
    CHECK(tm.guard_tagged && tm.toasts == 2);
    CHECK(stream_trigger_dispatch(&s, &tops, 4900, trig_plane_ok, &planes,
          "{\"action\":\"spawn_bodyguard\",\"sender\":\"TiagoFan\",\"overlay\":{\"floatingNames\":false}}",
          out, sizeof(out)) && !tm.guard_tagged && tm.toasts == 2);
    n = stream_trigger_dispatch(
        &s, &tops, 4800, trig_plane_ok, &planes,
        "{\"action\":\"despawn_bodyguards\",\"phase\":\"end\"}", out, sizeof(out));
    CHECK(n > 0u && tm.despawn_guards == 1);

    // Leonida-ported powers via POST /trigger + extended capability catalog
    CHECK(stream_trigger_dispatch(&s, &tops, 4900, trig_plane_ok, &planes,
                                  "{\"action\":\"wanted\",\"params\":{\"stars\":5}}", out, sizeof(out)) > 0u);
    CHECK(tm.wanted_stars == 5);
    CHECK(stream_trigger_dispatch(&s, &tops, 4910, trig_plane_ok, &planes,
                                  "{\"action\":\"clear_wanted\"}", out, sizeof(out)) > 0u);
    CHECK(tm.wanted_stars == 0);
    CHECK(stream_trigger_dispatch(&s, &tops, 4920, trig_plane_ok, &planes,
                                  "{\"action\":\"never_wanted\",\"durationMs\":30000}", out, sizeof(out)) > 0u);
    CHECK(tm.never_wanted);
    CHECK(stream_trigger_dispatch(&s, &tops, 4930, trig_plane_ok, &planes,
                                  "{\"action\":\"time\",\"params\":{\"hour\":23,\"minute\":45,\"freeze\":true}}",
                                  out, sizeof(out)) > 0u);
    CHECK(tm.time_h == 23 && tm.time_m == 45 && tm.time_freeze == 1);
    CHECK(stream_trigger_dispatch(&s, &tops, 4940, trig_plane_ok, &planes,
                                  "{\"action\":\"time\",\"phase\":\"end\"}", out, sizeof(out)) > 0u);
    CHECK(tm.time_freeze == 2);
    CHECK(stream_trigger_dispatch(&s, &tops, 4950, trig_plane_ok, &planes,
                                  "{\"action\":\"rainbow_car\",\"durationMs\":15000}", out, sizeof(out)) > 0u);
    CHECK(tm.rainbow);
    CHECK(stream_trigger_dispatch(&s, &tops, 4960, trig_plane_ok, &planes,
                                  "{\"action\":\"nitro\",\"params\":{\"speed\":55}}", out, sizeof(out)) > 0u);
    CHECK(!tm.impulse_up && fabsf(tm.impulse_val - 55.0f) < 0.01f);
    CHECK(stream_trigger_dispatch(&s, &tops, 4970, trig_plane_ok, &planes,
                                  "{\"action\":\"vehicle_jump\",\"params\":{\"height\":14}}", out, sizeof(out)) > 0u);
    CHECK(tm.impulse_up && fabsf(tm.impulse_val - 14.0f) < 0.01f);
    CHECK(stream_trigger_dispatch(&s, &tops, 4980, trig_plane_ok, &planes,
                                  "{\"action\":\"launch_traffic\",\"params\":{\"speed\":30}}", out, sizeof(out)) > 0u);
    CHECK(fabsf(tm.launch_vz - 30.0f) < 0.01f);
    s.allow_remote_teleports = true;
    CHECK(stream_trigger_dispatch(&s, &tops, 4990, trig_plane_ok, &planes,
                                  "{\"action\":\"skydive\",\"params\":{\"height\":220}}", out, sizeof(out)) > 0u);
    CHECK(fabsf(tm.skydive_h - 220.0f) < 0.01f);
    CHECK(stream_trigger_dispatch(&s, &tops, 5000, trig_plane_ok, &planes,
                                  "{\"action\":\"tp_waypoint\"}", out, sizeof(out)) > 0u);
    CHECK(tm.tp_wp == 1);
    CHECK(stream_trigger_dispatch(&s, &tops, 5010, trig_plane_ok, &planes,
                                  "{\"action\":\"heal\"}", out, sizeof(out)) > 0u);
    CHECK(tm.heals == 1);

    char cat[16384] = {0};
    size_t clen = stream_trigger_catalog_json(&s, true, cat, sizeof(cat));
    CHECK(strstr(cat, "\"floating_nametags\"") && strstr(cat, "\"enabled\""));
    CHECK(clen > 0u && strstr(cat, "\"super_jump\"") && strstr(cat, "\"rainbow_car\"") &&
          strstr(cat, "\"tp_waypoint\"") && strstr(cat, "\"wanted\"") && strstr(cat, "\"skydive\""));
}

static unsigned slot_requested;

static bool queue_power(void *ctx, StreamPower id, uint32_t ms, uint32_t value)
{
    if (id == SP_SWAP_ANIMAL || id == SP_POSSESS_NEAREST || id == SP_RESTORE_PROTAGONIST)
        return ps5_stream_avatar(ctx, &s, id, ms, value, 5000);
    if (id == SP_SPAWN_GARAGE_CAR) {
        slot_requested = value;
        return value && value <= GARAGE_SLOTS;
    }
    return ps5_stream_world_power(ctx, id, ms, value);
}

static bool dispatch(const char *body)
{
    char out[256];
    StreamTriggerOps ops = {.ctx = &w, .power = queue_power};
    return stream_trigger_dispatch(&s, &ops, 5000, NULL, NULL, body, out, sizeof(out)) > 0;
}

static void vortex_frame(void)
{
    static const struct { int radius; float ring; } cases[] = {{10, 1.8f}, {26, 3}, {39, 4.5f}, {80, 6}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        fresh(true);
        cars();
        CHECK(stream_set_remote(&s, true, 0));
        char body[128];
        snprintf(body, sizeof(body), "{\"action\":\"vortex\",\"durationMs\":300000,"
                 "\"params\":{\"radius\":%d,\"strength\":2}}", cases[i].radius);
        CHECK(dispatch(body));
        tick(20000);
        CHECK(f.ipc.light_count == 8 && f.ipc.motion_count == SCENE_CARS && f.ipc.scene_fx_kind == 2);
        for (unsigned j = 0; j < f.ipc.light_count; ++j) {
            const StreamLightItem *light = &f.ipc.lights[j];
            CHECK(fabsf(hypotf(light->x - 15, light->y) - cases[i].ring) < 0.001f);
        }
        CHECK(s.seconds == 285 && f.ipc.motions[0].vz > 0 && f.ipc.motions[0].vz <= 18);
        tick(305000);
        CHECK(s.phase == FX_IDLE && !f.ipc.motion_count);
    }
}

static void sandbox_scenes(void)
{
    StreamTriggerReq req;
    CHECK(stream_trigger_parse("{\"action\":\"swap_animal\",\"params\":{\"animal\":\"bird\"}}", &req) &&
          req.animal == ANIMAL_PELICAN);
    for (int borrow = 0; borrow < 2; ++borrow) {
        fresh(true);
        f.ipc.player_model = GTA6_STORY_MODEL_A;
        CHECK(stream_set_remote(&s, true, 0));
        CHECK(!dispatch("{\"action\":\"restore_protagonist\"}"));
        CHECK(!dispatch("{\"action\":\"swap_animal\",\"params\":{\"animal\":\"unlisted\"}}"));
        CHECK(dispatch(borrow ? "{\"action\":\"possess_nearest\"}" :
              "{\"action\":\"swap_animal\",\"params\":{\"animal\":\"cat\"}}"));
        uint64_t model = borrow ? BORROWED_PED : GTA6_MODEL_CAT;
        queued(STREAM_CMD_PREPARE_DOG, model, borrow ? 0 : f.model_idx);
        CHECK(!dispatch("{\"action\":\"swap_animal\"}"));
        CHECK(!stream_run_timed(&s, FX_DOG, 5010, 1000, NULL, NULL));
        for (unsigned i = 0; i < (borrow ? 1u : 3u); ++i) {
            script_tick();
            tick(5050 + 50*i);
        }
        queued(STREAM_CMD_SWAP_TO_DOG, model, 0);
        script_tick();
        tick(5200);
        CHECK(s.phase == FX_RUNNING && s.seconds == (borrow ? 15u : 12u));
        char status[512] = "{\"attached\":true";
        CHECK(stream_finish_status(&s, &f.ipc, 5201, status, sizeof(status), (int)strlen(status)));
        CHECK(strstr(status, borrow ? "\"id\":\"possess_nearest\"" : "\"id\":\"swap_animal\""));
        CHECK(!strstr(status, "\"id\":\"dog\"") && stream_active_count(&s, &f.ipc, 5201) == 1);
        CHECK(!ps5_stream_avatar(&w, &s, borrow ? SP_SWAP_ANIMAL : SP_POSSESS_NEAREST, 0, 0, 5201));
        CHECK(ps5_stream_avatar(&w, &s, borrow ? SP_POSSESS_NEAREST : SP_RESTORE_PROTAGONIST, 0, 0, 5202));
        queued(STREAM_CMD_RESTORE_ORIG, GTA6_STORY_MODEL_A, 0);
        script_tick();
        tick(7202);
        queued(STREAM_CMD_RELEASE_DOG, model, 0);
        script_tick();
        CHECK(s.phase == FX_IDLE && !f.ipc.dog_state && f.ipc.player_model == GTA6_STORY_MODEL_A);
    }
}

static void sandbox_requests(void)
{
    fresh(true);
    CHECK(stream_set_remote(&s, true, 0));
    CHECK(!dispatch("{\"action\":\"spawn_garage_car\",\"params\":{\"slot\":11}}"));
    CHECK(!dispatch("{\"action\":\"spawn_garage_car\",\"params\":{\"slot\":01}}"));
    CHECK(!dispatch("{\"action\":\"spawn_garage_car\",\"params\":{\"slot\":0}}"));
    CHECK(dispatch("{\"action\":\"spawn_garage_car\",\"params\":{\"slot\":10}}") && slot_requested == 10);
    CHECK(!dispatch("{\"action\":\"top_speed_boost\",\"params\":{\"percent\":101}}"));
    CHECK(dispatch("{\"action\":\"top_speed_boost\",\"params\":{\"percent\":80}}"));
    CHECK(f.ipc.requests[SP_TOP_SPEED_BOOST].value == 80);
    CHECK(!dispatch("{\"action\":\"vehicle_stance\",\"params\":{\"mode\":\"bad\"}}"));
    CHECK(dispatch("{\"action\":\"vehicle_stance\",\"params\":{\"mode\":\"stock\"}}"));
    CHECK(f.ipc.requests[SP_VEHICLE_STANCE].value == STANCE_STOCK);
    CHECK(!dispatch("{\"action\":\"vehicle_wrap\",\"params\":{\"style\":\"bad\"}}"));
    CHECK(dispatch("{\"action\":\"vehicle_wrap\",\"params\":{\"style\":\"gold\"}}"));
    CHECK(f.ipc.requests[SP_VEHICLE_WRAP].value == WRAP_GOLD);
    CHECK(!dispatch("{\"action\":\"screen_grading\",\"params\":{\"preset\":\"bad\"}}"));
    CHECK(dispatch("{\"action\":\"screen_grading\",\"params\":{\"preset\":\"reset\"}}"));
    CHECK(f.ipc.requests[SP_SCREEN_GRADING].value == GRADE_RESET);
    CHECK(dispatch("{\"action\":\"free_cam\",\"phase\":\"end\"}"));
    CHECK(!f.ipc.requests[SP_FREE_CAM].duration_ms && f.ipc.requests[SP_FREE_CAM].seq == 1);
    GarageCar car = {1234, 2, 3};
    CHECK(!ps5_stream_garage(&w, GARAGE_CAPTURE, 0, 2, car, 0));
    CHECK(ps5_stream_garage(&w, GARAGE_CAPTURE, PED, 2, (GarageCar){0}, 0));
    CHECK(f.ipc.garage.seq == 1 && f.ipc.garage.ptr == PED && f.ipc.garage.handle == 2);
    CHECK(!ps5_stream_garage(&w, GARAGE_APPLY, PED, 2, car, 0));
    f.ipc.garage.ack = 1;
    CHECK(ps5_stream_garage(&w, GARAGE_APPLY, PED, 2, car, 0));
    CHECK(f.ipc.garage.seq == 2 && f.ipc.garage.car.wrap == 3);
    f.ipc.garage.ack = 2;
    CHECK(!ps5_stream_garage(&w, GARAGE_LAUNCH, PED, 2, car, 2));
    f.ipc.powers[SP_VEHICLE_GUN].deadline_us = 100;
    f.ipc.aim.shots = 1;
    f.ipc.aim.launch_seq = 3;
    CHECK(!ps5_stream_garage(&w, GARAGE_LAUNCH, PED, 2, car, 2));
    CHECK(ps5_stream_garage(&w, GARAGE_LAUNCH, PED, 2, car, 3));
    CHECK(f.ipc.garage.seq == 3 && f.ipc.garage.launch_seq == 3);
    f.ipc.garage.ack = 3;
    CHECK(dispatch("{\"action\":\"clear\"}"));
    CHECK(!ps5_stream_garage(&w, GARAGE_APPLY, PED, 2, car, 0));
}

static void deck_timers(void)
{
    fresh(true);
    cars();
    CHECK(stream_set_remote(&s, true, 0));
    CHECK(dispatch("{\"action\":\"vortex\",\"durationMs\":60000}"));
    tick(5100);
    CHECK(w.motion_count && f.ipc.scene_fx_kind == 2);
    StreamIpcBlock *b = &f.ipc;
    // An intentionally impossible maximum: every timed mailbox, including
    // mutually exclusive cameras and guns, plus a scene and legacy effects.
    unsigned total = 1;
    b->script_us = UINT64_C(8750000000);
    for (unsigned i = 0; i < SP_MAILBOX_COUNT; ++i) {
        b->requests[i].duration_ms = i == SP_MOON_GRAVITY ? 60000 : 120000;
        b->powers[i].deadline_us = b->script_us + 34567001;
        if (stream_power_specs[i].duration_ms) ++total;
    }
    for (StreamPower id = SP_TRAFFIC_TURBO; id < SP_COUNT; ++id) {
        ChaosSlot *q = &CHAOS_SLOT(b, id);
        q->total_ms = 60000;
        q->deadline_us = b->script_us + 45000000;
        ++total;
    }
    b->sjump_deadline_us = b->script_us + 1234000;
    b->sjump_total_ms = 34567;
    b->never_wanted_deadline_us = b->script_us + 100;
    b->never_wanted_total_ms = 2000;
    b->rainbow_deadline_us = b->no_ragdoll_deadline_us = b->script_us + 25000000;
    b->rainbow_total_ms = b->no_ragdoll_total_ms = 50000;
    b->weather_pinned = 1;
    b->weather_deadline_us = b->script_us + 200000001;
    b->weather_total_ms = 300000;
    b->drop_started = b->script_us;
    b->drop_until = b->script_us + 60000000;
    total += 6;
    CHECK(stream_active_count(&s, b, 5500) == total);
    char status[HTTP_BODY_MAX];
    int prefix = snprintf(status, sizeof(status), "{\"legacy\":\"%02048d\"", 1);
    size_t n = stream_finish_status(&s, b, 5500, status, sizeof(status), prefix);
    CHECK(n > 4096 && n < sizeof(status) && strlen(status) == n && !strcmp(status + n - 3, "]}\n"));
    printf("GET /status: %u timers, %zu bytes including %d-byte prefix (limit %zu)\n",
           total, n, prefix, sizeof(status));
    for (unsigned i = 0; i < SP_MAILBOX_COUNT; ++i) {
        const StreamPowerSpec *p = &stream_power_specs[i];
        char key[96];
        snprintf(key, sizeof(key), "\"id\":\"%s\"", p->id);
        CHECK((strstr(status, key) != NULL) == (p->duration_ms != 0));
    }
    CHECK(strstr(status, "\"remaining_ms\":34568,\"total_ms\":120000"));
    CHECK(strstr(status, "\"remaining_ms\":45000,\"total_ms\":60000"));
    CHECK(!strstr(status, "active_effects_stale") && !strstr(status, "vehicle_catapult"));
    CHECK(strstr(status, "\"remaining_ms\":1234,\"total_ms\":34567"));
    CHECK(strstr(status, "\"remaining_ms\":1,\"total_ms\":2000"));
    CHECK(strstr(status, "\"remaining_ms\":200001,\"total_ms\":300000"));
    CHECK(strstr(status, "\"id\":\"rainbow_car\"") && strstr(status, "\"id\":\"no_ragdoll\""));
    CHECK(strstr(status, "\"id\":\"skydive\"") && strstr(status, "\"id\":\"weather\""));
    CHECK(!strstr(status, "\"pin\"") && !strstr(status, "debug_pin") && !strstr(status, "\"donor\""));
    CHECK(stream_finish_status(&s, b, 5500, status, n + 1, prefix) == n);
    CHECK(!stream_finish_status(&s, b, 5500, status, n, prefix));
    CHECK(!stream_finish_status(&s, b, 5500, status, prefix + 60, prefix));
    CHECK(!stream_finish_status(&s, b, 5500, status, prefix, prefix));
    CHECK(!stream_finish_status(&s, b, 5500, status, sizeof(status), -1));
    b->never_wanted_deadline_us = b->rainbow_deadline_us = UINT64_MAX;
    b->no_ragdoll_deadline_us = b->script_us;
    b->drop_airborne = 2;
    CHECK(stream_active_count(&s, b, 5500) == total - 4);
    // Stop must invalidate an unpublished light frame and motion retry as
    // well as the active scene, even before the script acknowledges Stop.
    w.host.light(&w, (ScenePoint){1,2,3}, 0xff832cu, 1);
    w.motions_dirty = true;
    CHECK(dispatch("{\"action\":\"clear_all\"}"));
    CHECK(!s.active && b->clear_seq != b->clear_ack && !stream_active_count(&s, b, 5500));
    CHECK(!w.motion_count && !w.light_count && !w.staged_scene_fx && !w.motions_dirty && !w.lights_dirty);
    CHECK(!dispatch("{\"action\":\"moon_gravity\"}"));
    CHECK(!dispatch("{\"action\":\"shockwave\"}"));
    CHECK(dispatch("{\"action\":\"clear\"}") && b->clear_seq == 2);
}

static void deck_chaos(void)
{
    fresh(true);
    CHECK(stream_set_remote(&s, true, 0));
    CHECK(!dispatch("{\"action\":\"shockwave\",\"params\":{\"strength\":1e500}}"));
    CHECK(!dispatch("{\"action\":\"npc_ragdoll_wave\",\"params\":{\"radius\":\"wide\"}}"));
    CHECK(dispatch("{\"action\":\"shockwave\",\"durationMs\":5000,\"params\":{\"strength\":999,\"radius\":75}}"));
    StreamIpcBlock *b = &f.ipc;
    CHECK(b->requests[SP_SHOCKWAVE].value == ((30u << 16) | 300u) && !b->requests[SP_SHOCKWAVE].duration_ms);
    CHECK(dispatch("{\"action\":\"npc_ragdoll_wave\",\"params\":{\"radius\":-50}}"));
    CHECK(b->requests[SP_NPC_RAGDOLL_WAVE].value == (10u << 16));
    CHECK(dispatch("{\"action\":\"vehicle_spinout\",\"params\":{\"strength\":0.01}}"));
    CHECK(b->requests[SP_VEHICLE_SPINOUT].value == 25);
    CHECK(dispatch("{\"action\":\"vehicle_spinout\",\"phase\":\"end\"}"));
    CHECK(b->requests[SP_VEHICLE_SPINOUT].seq == 1);
    CHECK(!stream_active_count(&s, b, 5000));
    CHECK(dispatch("{\"action\":\"moon_gravity\",\"durationMs\":120000}"));
    CHECK(b->requests[SP_MOON_GRAVITY].duration_ms == 60000 && !stream_active_count(&s, b, 5000));
    b->powers[SP_MOON_GRAVITY].ack = 1;
    CHECK(dispatch("{\"action\":\"moon_gravity\",\"phase\":\"end\"}"));
    CHECK(!b->requests[SP_MOON_GRAVITY].duration_ms);
    b->powers[SP_SHOCKWAVE].ack = 1;
    CHECK(!ps5_stream_world_power(&w, SP_SHOCKWAVE, 0, UINT32_MAX));
    CHECK(!ps5_stream_world_power(&w, SP_SHOCKWAVE, 1, (15u << 16) | 40u));
    CHECK(dispatch("{\"action\":\"shockwave\"}"));
    CHECK(b->requests[SP_SHOCKWAVE].value == ((26u << 16) | 100u));

    CHECK(!dispatch("{\"action\":\"vehicle_catapult\"}")); // on foot
    CHECK(!dispatch("{\"action\":\"traffic_turbo\",\"params\":{\"speed\":1e800}}"));
    CHECK(!dispatch("{\"action\":\"traffic_turbo\",\"params\":{\"speed\":\"fast\"}}"));
    b->player_on_foot = 0;
    CHECK(dispatch("{\"action\":\"vehicle_catapult\",\"params\":{\"height\":1000}}"));
    ChaosSlot *car = &CHAOS_SLOT(b, SP_VEHICLE_CATAPULT);
    CHECK(car->seq == 1 && !car->duration_ms && car->value == CATAPULT_MAX);
    CHECK(dispatch("{\"action\":\"vehicle_catapult\",\"phase\":\"end\"}") && car->seq == 1);
    CHECK(dispatch("{\"action\":\"traffic_turbo\",\"durationMs\":10000001,\"params\":{\"speed\":1}}"));
    ChaosSlot *turbo = &CHAOS_SLOT(b, SP_TRAFFIC_TURBO);
    CHECK(turbo->duration_ms == 60000 && turbo->value == TURBO_MIN);
    CHECK(!dispatch("{\"action\":\"traffic_turbo\"}"));
    turbo->ack = turbo->seq;
    CHECK(dispatch("{\"action\":\"traffic_turbo\",\"params\":{\"speed\":200}}"));
    CHECK(turbo->duration_ms == 12000 && turbo->value == TURBO_MAX);
    CHECK(dispatch("{\"action\":\"crowd_frenzy\",\"durationMs\":9999999999999999999999999999999999}"));
    CHECK(CHAOS_SLOT(b, SP_CROWD_FRENZY).duration_ms == 60000);
    CHECK(dispatch("{\"action\":\"storm_burst\",\"durationMs\":1e100}"));
    CHECK(CHAOS_SLOT(b, SP_STORM_BURST).duration_ms == 60000);
    CHECK(!stream_active_count(&s, b, 5000)); // queued only
    CHECK(dispatch("{\"action\":\"clear_all\"}"));
    turbo->ack = turbo->seq;
    CHECK(!dispatch("{\"action\":\"traffic_turbo\"}"));

    // Clearing a storm must not turn the preceding timed weather into a
    // new indefinite pin on the next frame.
    fresh(true);
    CHECK(stream_set_remote(&s, true, 0));
    CHECK(ps5_stream_world_set_weather_hash(&w, SUNNY, 5000));
    script_tick();
    CHECK(dispatch("{\"action\":\"hurricane\"}"));
    script_tick();
    tick(5100);
    CHECK(s.phase == FX_RUNNING);
    CHECK(dispatch("{\"action\":\"clear_all\"}"));
    CHECK(!w.pinned_weather && f.ipc.cmd_seq == f.ipc.cmd_ack && !s.active);
}

static void beta_catalog(void)
{
    fresh(true);
    f.ipc.player_model = GTA6_STORY_MODEL_A;
    CHECK(stream_set_remote(&s, true, 0));
    s.allow_remote_props = s.allow_remote_teleports = true;
    char catalog[32768], body[256];
    size_t len = stream_trigger_catalog_json(&s, true, catalog, sizeof(catalog));
    CHECK(len > 4096 && len == strlen(catalog) && !strcmp(catalog + len - 3, "]}\n"));
    int count = 0;
    for (char *q = catalog; (q = strstr(q, "\"id\":")); q += 5) ++count;
    CHECK(count == 42 + SP_COUNT + CREATOR_REMOTE_COUNT && count <= 128 && len <= 32256);
    printf("extended catalog: %d actions, %zu bytes\n", count, len);
    for (StreamPower id = 0; id < SP_COUNT; ++id) {
        const StreamPowerSpec *p = &stream_power_specs[id];
        snprintf(body, sizeof(body), "{\"id\":\"%s\",\"label\":\"%s\",\"labelPt\":\"%s\",\"params\":%s}",
                 p->id, p->label, p->pt, p->params);
        CHECK(strstr(catalog, body) != NULL);
        if (id == SP_SWAP_ANIMAL || id == SP_POSSESS_NEAREST ||
            id == SP_RESTORE_PROTAGONIST || id == SP_SPAWN_GARAGE_CAR) {
            CHECK(!ps5_stream_world_power(&w, id, p->duration_ms, 0));
            continue;
        }
        if (id == SP_VEHICLE_CATAPULT) f.ipc.player_on_foot = 0;
        snprintf(body, sizeof(body), "{\"action\":\"%s\"}", p->id);
        CHECK(dispatch(body));
        CHECK(!dispatch(body)); // can't overwrite an unconsumed slot
        if (id >= SP_VEHICLE_CATAPULT) {
            ChaosSlot *q = &CHAOS_SLOT(&f.ipc, id);
            CHECK(q->seq == 1 && q->duration_ms == p->duration_ms);
        } else CHECK(f.ipc.requests[id].seq == 1 && f.ipc.requests[id].duration_ms == p->duration_ms);
    }
    CHECK(stream_trigger_catalog_json(&s, true, catalog, len) == 0);
    CHECK(stream_trigger_catalog_json(&s, false, catalog, sizeof(catalog)) > 0 &&
          !strstr(catalog, "random_outfit"));
    CHECK(f.ipc.requests[SP_RAINING_ANIMALS].model_idx == f.model_idx &&
          f.ipc.requests[SP_RAINING_ANIMALS].value == 3);
    float scale;
    memcpy(&scale, &f.ipc.requests[SP_SLOW_MOTION].value, sizeof(scale));
    CHECK(scale == 0.35f);
    CHECK(f.ipc.requests[SP_CAR_TRICK].value == TRICK_360);
    CHECK(dispatch("{\"action\":\"suicide\",\"phase\":\"end\"}"));
    CHECK(f.ipc.requests[SP_SUICIDE].seq == 1);
    f.ipc.powers[SP_CAR_TRICK].ack = 1;
    CHECK(!dispatch("{\"action\":\"car_trick\",\"params\":{\"trick\":\"invalid\"}}"));
    CHECK(dispatch("{\"action\":\"car_trick\",\"params\":{\"trick\":\"frontflip\"}}"));
    CHECK(f.ipc.requests[SP_CAR_TRICK].value == TRICK_FRONTFLIP);
    f.ipc.powers[SP_SLOW_MOTION].ack = 1;
    CHECK(!dispatch("{\"action\":\"slow_motion\",\"params\":{\"scale\":0}}"));
    CHECK(dispatch("{\"action\":\"slow_motion\",\"params\":{\"scale\":0.75}}"));
    memcpy(&scale, &f.ipc.requests[SP_SLOW_MOTION].value, sizeof(scale));
    CHECK(scale == 0.75f);
    f.ipc.powers[SP_RAINING_ANIMALS].ack = 1;
    CHECK(!dispatch("{\"action\":\"raining_animals\",\"params\":{\"count\":5}}"));
    CHECK(dispatch("{\"action\":\"raining_animals\",\"params\":{\"count\":4}}"));
    CHECK(f.ipc.requests[SP_RAINING_ANIMALS].value == 4);
    f.ipc.powers[SP_SLOW_MOTION].ack = 2;
    CHECK(dispatch("{\"action\":\"slow_motion\",\"phase\":\"end\"}"));
    CHECK(!f.ipc.requests[SP_SLOW_MOTION].duration_ms);
    CHECK(dispatch("{\"action\":\"clear\"}"));
    CHECK(ps5_stream_world_clear_pending(&w) && f.ipc.clear_seq == 1);
    f.ipc.powers[SP_RANDOM_OUTFIT].ack = 1;
    CHECK(!dispatch("{\"action\":\"random_outfit\"}"));
    f.ipc.clear_ack = 1;
    CHECK(!ps5_stream_world_clear_pending(&w));
    f.ipc.player_model = ORIGINAL;
    CHECK(!dispatch("{\"action\":\"random_outfit\"}"));
    f.ipc.player_model = GTA6_STORY_MODEL_B;
    CHECK(dispatch("{\"action\":\"random_outfit\"}"));
    ps5_stream_world_keep_flags(&w, KEEP_NO_FALL | KEEP_VEH_GOD);
    CHECK(f.ipc.keep_flags == (KEEP_NO_FALL | KEEP_VEH_GOD));
    CHECK(stream_set_remote(&s, false, 0) && f.ipc.clear_seq == 1);
    CHECK(f.ipc.keep_flags == (KEEP_NO_FALL | KEEP_VEH_GOD));
    CHECK(stream_run(&s, FX_CLEAR, 1, NULL, NULL) && f.ipc.clear_seq == 2);
    fresh(false);
    CHECK(!ps5_stream_world_power(&w, SP_SLOW_MOTION, 1000, 0x3f000000));
}

typedef struct {
    uint64_t mgr_ptr;
    uint8_t mgr[0x138 + 60 * 68 * 12];
    uint8_t quads[GTA6_WATER_QUADS_MAGIC * 0x28];
    float height;
    unsigned writes, fail_on_write;
} WaterMock;

#define WMGR_VA   UINT64_C(0x210000000)
#define WQUADS_VA UINT64_C(0x220000000)

static bool wq_read(void *ctx, uint64_t va, void *dst, size_t len)
{
    WaterMock *m = ctx;
    if (va == BASE + GTA6_RVA_WATER_QUADS_PTR && len == sizeof(m->mgr_ptr)) {
        memcpy(dst, &m->mgr_ptr, len);
        return true;
    }
    if (va == BASE + GTA6_RVA_WATER_HEIGHT && len == sizeof(m->height)) {
        memcpy(dst, &m->height, len);
        return true;
    }
    if (va >= WMGR_VA && va <= WMGR_VA + sizeof(m->mgr) && len <= WMGR_VA + sizeof(m->mgr) - va) {
        memcpy(dst, m->mgr + (va - WMGR_VA), len);
        return true;
    }
    if (va >= WQUADS_VA && va <= WQUADS_VA + sizeof(m->quads) && len <= WQUADS_VA + sizeof(m->quads) - va) {
        memcpy(dst, m->quads + (va - WQUADS_VA), len);
        return true;
    }
    return false;
}

static bool wq_write(void *ctx, uint64_t va, const void *src, size_t len)
{
    WaterMock *m = ctx;
    ++m->writes;
    if (m->fail_on_write && m->writes == m->fail_on_write) return false;
    if (va == BASE + GTA6_RVA_WATER_HEIGHT && len == sizeof(m->height)) {
        memcpy(&m->height, src, len);
        return true;
    }
    if (va >= WMGR_VA && va <= WMGR_VA + sizeof(m->mgr) && len <= WMGR_VA + sizeof(m->mgr) - va) {
        memcpy(m->mgr + (va - WMGR_VA), src, len);
        return true;
    }
    if (va >= WQUADS_VA && va <= WQUADS_VA + sizeof(m->quads) && len <= WQUADS_VA + sizeof(m->quads) - va) {
        memcpy(m->quads + (va - WQUADS_VA), src, len);
        return true;
    }
    return false;
}

static void wq_set_cell(WaterMock *m, int r, int c, float minz, float maxz, int16_t cnt, int16_t start)
{
    uint8_t *cell = m->mgr + 0x138 + (size_t)(r * 68 + c) * 12;
    memcpy(cell + 0, &minz, 4);
    memcpy(cell + 4, &maxz, 4);
    memcpy(cell + 8, &cnt, 2);
    memcpy(cell + 10, &start, 2);
}

static void wq_set_quad(WaterMock *m, int idx, int16_t x0, int16_t y0, int16_t x1, int16_t y1, float z, uint8_t flags)
{
    uint8_t *q = m->quads + (size_t)idx * 0x28;
    int16_t b[4] = {x0, y0, x1, y1};
    memcpy(q, b, 8);
    memcpy(q + 0x18, &z, 4);
    q[0x1C] = flags;
}

static void water_quads_patch(void)
{
    static WaterMock m, snap;
    memset(&m, 0, sizeof(m));
    m.mgr_ptr = WMGR_VA;
    uint64_t qva = WQUADS_VA;
    uint16_t magic = GTA6_WATER_QUADS_MAGIC;
    memcpy(m.mgr + 0, &qva, 8);
    memcpy(m.mgr + 8, &magic, 2);

    // Center cell (37, 35): 2 sea-level quads -> expand last (q1), harvest q0 as spare.
    wq_set_cell(&m, 37, 35, 0.30f, 0.30f, 2, 0);
    wq_set_quad(&m, 0, -400, 600, -350, 650, 0.30f, 0);
    wq_set_quad(&m, 1, -300, 700, -250, 750, 0.30f, 0);
    // Neighbor (37, 36): empty -> borrows spare q0 in Pass 2.
    wq_set_cell(&m, 37, 36, 0.0f, 0.0f, 0, 0);
    // Neighbor (38, 35): highland pond (z = 12.0 > 3.1) -> must be skipped.
    wq_set_cell(&m, 38, 35, 12.0f, 12.0f, 1, 2);
    wq_set_quad(&m, 2, 100, 600, 200, 700, 12.0f, 0);
    // Neighbor (36, 35): already full cell box -> must be skipped.
    wq_set_cell(&m, 36, 35, 0.30f, 0.30f, 1, 3);
    wq_set_quad(&m, 3, -1024, 512, -512, 1024, 0.30f, 0);
    snap = m;

    Ps5StreamWorld ww;
    Ps5StreamOps ops = {
        .ctx = &m, .eboot_base = BASE, .read_mem = wq_read, .write_mem = wq_write
    };
    ps5_stream_world_init(&ww, &ops, false);
    ScenePoint site = {-491.7f, 700.7f, 4.2f};
    CHECK(ww.host.set_water(&ww, site, 5.45f));
    CHECK(ww.water_patched && ww.water_quad_backups_n == 1 && ww.water_cell_backups_n == 1);
    CHECK(m.height == 5.45f);
    int16_t b1[4], b0[4], exp_c[4] = {-512, 512, 0, 1024}, exp_e[4] = {-1536, -512, -1024, 0};
    memcpy(b1, m.quads + 1 * 0x28, 8);
    memcpy(b0, m.quads + 0 * 0x28, 8);
    CHECK(!memcmp(b1, exp_c, 8) && !memcmp(b0, exp_e, 8));
    // First empty cell in 5x5 row-major scan (35, 33) now points at borrowed q0 with count 1.
    int16_t cnt = 0, start = 0;
    memcpy(&cnt, m.mgr + 0x138 + (size_t)(35 * 68 + 33) * 12 + 8, 2);
    memcpy(&start, m.mgr + 0x138 + (size_t)(35 * 68 + 33) * 12 + 10, 2);
    CHECK(cnt == 1 && start == 0);
    // Highland cell q2 unchanged.
    CHECK(!memcmp(m.quads + 2 * 0x28, snap.quads + 2 * 0x28, 0x28));

    // Restore to dry height -> byte-exact match on mgr + quads.
    CHECK(ww.host.set_water(&ww, site, 0.0f));
    CHECK(!ww.water_patched && !ww.water_quad_backups_n && !ww.water_cell_backups_n);
    CHECK(m.height == 0.0f);
    CHECK(!memcmp(m.mgr, snap.mgr, sizeof(m.mgr)) && !memcmp(m.quads, snap.quads, sizeof(m.quads)));

    // Write failure mid-patch rolls back cleanly to byte-exact state.
    m.writes = 0;
    m.fail_on_write = 3; // fail writing empty cell after q1 + q0 writes
    CHECK(ww.host.set_water(&ww, site, 5.45f));
    CHECK(!ww.water_patched && m.height == 5.45f);
    CHECK(!memcmp(m.mgr, snap.mgr, sizeof(m.mgr)) && !memcmp(m.quads, snap.quads, sizeof(m.quads)));
    m.fail_on_write = 0;
    CHECK(ww.host.set_water(&ww, site, 0.0f) && m.height == 0.0f);

    // Failure writing water height also rolls back patched quads.
    m.writes = 0;
    m.fail_on_write = 4; // q1, q0, cell, then height write
    CHECK(!ww.host.set_water(&ww, site, 5.45f));
    CHECK(!ww.water_patched && m.height == 0.0f);
    CHECK(!memcmp(m.mgr, snap.mgr, sizeof(m.mgr)) && !memcmp(m.quads, snap.quads, sizeof(m.quads)));
}

int main(void)
{
    snapshots();
    hurricane();
    flood(true);
    flood(false);
    water_quads_patch();
    traffic(FX_METEORS);
    traffic(FX_VORTEX);
    vortex_frame();
    batches();
    dog();
    dog_cancel();
    trampoline();
    hud_movies();
    legacy_durations();
    overlay_requests();
    creator_actions_and_trigger();
    beta_catalog();
    deck_chaos();
    deck_timers();
    sandbox_scenes();
    sandbox_requests();
    printf("test_ps5_stream_world: PASS (%u checks)\n", checks);
    return 0;
}
