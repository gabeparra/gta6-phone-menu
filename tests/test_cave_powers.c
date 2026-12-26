#include "cave_fixture.h"

static struct { uint32_t key, pad[2], count; uint64_t rows; } slot;
static struct { uint32_t cap, pad; uint64_t slots; } table;
static uint32_t rows[2][8] = {{51}, {52}};

static unsigned stumble_step;
static float sky[3];

// A pedestrian can share the player's horizontal position on a different level.
// Even with no radial direction the launch must be finite and target only that GUID.
static bool record_overlap(uint64_t rva, uint64_t *args, uint32_t n, uint64_t *ret)
{
    (void)ret;
    CHECK(n >= 2 && args[0] == 3 && args[1] == 17);
    if (rva == GTA6_NAT_SET_ENT_COORDS) {
        CHECK(n == 8 && args[2] == pack_f32_pair(-12, 9) && args[3] == f32_bits(-1));
        CHECK(args[4] == GTA6_KEEP_HEADING_BITS && !args[5] && !args[6] && !args[7]);
        return true;
    }
    if (rva == GTA6_NAT_SET_ENT_VELOCITY)
        CHECK(n == 4 && args[2] == pack_f32_pair(10, 0) && args[3] == f32_bits(5));
    if (rva == GTA6_NAT_SET_ANGULAR_VELOCITY) {
        CHECK(n == 4 && power_float((uint32_t)args[2]) == 0 && args[2] >> 32 == f32_bits(5) && !args[3]);
        return true;
    }
    return false;
}

static void overlapping_wave(void)
{
    const uint64_t guid[2] = {3, 17};
    const float pos[3] = {-12, 9, -4};
    unsigned before = calls, effects = fx, pushes = velocity;
    extra_native = record_overlap;
    wave_hit(0, guid, pos, 0, 0, 0, true);
    extra_native = NULL;
    CHECK(calls == before + 6 && velocity == pushes + 1 && fx == effects);
}

static bool record_effect(uint64_t rva, uint64_t *args, uint32_t n, uint64_t *ret)
{
    (void)ret;
    if (rva == GTA6_NAT_EXPLOSION_FX) {
        CHECK(n == 8);
        if (args[2] == 5) {
            sky[0] = power_float((uint32_t)args[0]);
            sky[1] = power_float((uint32_t)(args[0] >> 32));
            sky[2] = power_float((uint32_t)args[1]);
        } else {
            CHECK(stumble_step < 2 && args[2] == (stumble_step ? 12 : 10));
            ++stumble_step;
        }
    } else if (rva == GTA6_NAT_SET_ENT_VELOCITY) {
        CHECK(stumble_step == 2 && n == 4 && args[0] == actor && !args[1]);
        CHECK(args[2] == pack_f32_pair(3, -4) && args[3] == f32_bits(2));
        ++stumble_step;
    }
    return false; // Also run the shared argument and damage checks.
}

static void ragdoll_and_fireworks(void)
{
    extra_native = record_effect;
    unsigned before = fx, deaths = knockout;
    float fwd[2] = {0.6f, -0.8f};
    memcpy(ped + GTA6_ENT_XFORM_OFF + 16, fwd, sizeof(fwd));
    ipc.no_ragdoll_deadline_us = ipc.script_us + 2000;
    post(SP_RAGDOLL_NOW, 0, 0);
    tick(false);
    CHECK(!stumble_step && fx == before);
    ipc.no_ragdoll_deadline_us = 0;
    post(SP_RAGDOLL_NOW, 0, 0);
    tick(false);
    CHECK(stumble_step == 3 && fx == before + 2 && knockout == deaths);

    // With no horizontal basis, the 11 ms and 13 ms seeds place bursts at 11 m and 12 m.
    before = fx;
    memset(ped + GTA6_ENT_XFORM_OFF, 0, 32);
    ipc.script_us = 10000;
    post(SP_FIREWORKS, 5000, 0);
    tick(false);
    CHECK(fx == before);
    ipc.script_us = 12000;
    post(SP_FIREWORKS, 5000, 0);
    tick(false);
    CHECK(fx == before + 1 && sky[0] == 0 && sky[1] == 0 && sky[2] == 12);

    // Face west, with the player's right along +Y. Sample a full run away from the origin.
    before = fx;
    const float basis[8] = {0, 1, 0, 0, -1, 0, 0, 0};
    const float pos[3] = {110, -32, 40};
    memcpy(ped + GTA6_ENT_XFORM_OFF, basis, sizeof(basis));
    post(SP_FIREWORKS, 5000, 0);
    unsigned edges = 0;
    for (unsigned i = 0; i < 300; ++i) {
        ipc.script_us = (i + 1) * 16667u;
        ++ipc.script_ticks;
        power_tick(&shared, &ipc, ped, pos, true, false, ipc.player_model, false);
        CHECK(fx == before + 1 + i/8);
        if (i % 8) continue;
        float ahead = pos[0] - sky[0], side = sky[1] - pos[1], z = sky[2] - pos[2];
        CHECK(ahead >= 14 && ahead <= 24 && side >= -6 && side <= 6 && z >= 6 && z <= 13);
        CHECK(ahead*ahead + side*side + z*z >= 144);
        edges |= (ahead == 14) | (ahead == 24) << 1 | (side == -6) << 2 |
                 (side == 6) << 3 | (z == 6) << 4 | (z == 13) << 5;
    }
    CHECK(edges == 63);
    ipc.script_us += 16667;
    tick(false);
    CHECK(!ipc.powers[SP_FIREWORKS].deadline_us && fx == before + 38);
    extra_native = NULL;
}

static unsigned blocks, restores, repaints, lookups;
static bool record_legacy(uint64_t rva, uint64_t *a, uint32_t n, uint64_t *ret)
{
    (void)ret;
    if (rva == GTA6_NAT_SET_PED_CAN_RAGDOLL) {
        CHECK(n == 3 && a[0] == 1 && !a[1] && a[2] <= 1);
        if (a[2]) ++restores;
        else ++blocks;
        return true;
    }
    if (rva == GTA6_NAT_GET_VEH_PED_IS_IN) {
        CHECK(a[0] == 1 && !a[1]);
        ++lookups;
    }
    if (rva == GTA6_NAT_SET_VEH_PAINT) ++repaints;
    return false;
}

static void legacy_timing(void)
{
    const uint64_t start = UINT64_C(12345678901);
    const uint64_t *guid = ipc.legacy_owner;
    extra_native = record_legacy;
    in_vehicle = 2;
    ipc.script_us = start;
    for (unsigned i = 0; i < 16; ++i) ipc.paint_palette[i] = i + 101;
    ipc.sjump_vz = 12;
    unsigned jumps = velocity;
    legacy_jump(&shared, &ipc, ped, 2000, true);
    CHECK(wanted_command(&shared, &ipc, ped, guid, UINT64_C(0xFFFFFFFF), 2000) == 1u);
    CHECK(wanted_events == 1 && wanted_clears_a == 1 && wanted_clears_b == 1);
    CHECK(max_wanted == 0 && max_wanted_aux == 0 && ipc.never_wanted_saved_max == 5);
    ipc.no_ragdoll_deadline_us = legacy_deadline(start, 2000);
    legacy_ragdoll(0, &ipc, guid, true);
    legacy_rainbow(&ipc, 2000);
    CHECK(ipc.rainbow_total_ms == 2000 && ipc.never_wanted_total_ms == 2000);
    CHECK(ipc.rainbow_next_us == start && ipc.sjump_deadline_us == start + 2000000);
    // At 333 Hz the old 120-frame timer would have stopped 546 ticks early.
    for (unsigned i = 0; i < 666; ++i) {
        ipc.script_ticks = i + 1;
        ipc.script_us = start + i * UINT64_C(1000000) / 333;
        legacy_tick(&shared, &ipc, ped, guid, true);
        CHECK(no_fall && ipc.sjump_nofall_on && ipc.sjump_deadline_us);
        CHECK(ipc.never_wanted_deadline_us && ipc.no_ragdoll_on && !restores);
        CHECK(ipc.rainbow_deadline_us && repaints == 1 + i / 300 && painted == 101 + i / 300);
    }
    CHECK(velocity == jumps + 1 && !ipc.sjump_instant);
    // Quiet Never Wanted must not spam CLEAR_WANTED_EVENT while no incident is active.
    CHECK(wanted_events == 1 && wanted_clears_a == 1 && wanted_clears_b == 1);
    CHECK(max_wanted == 0 && max_wanted_aux == 0);
    CHECK(blocks == 23 && lookups == 3);
    ipc.script_us = start + 2000000;
    legacy_tick(&shared, &ipc, ped, guid, true);
    CHECK(!ipc.sjump_deadline_us && !no_fall && !ipc.sjump_nofall_on);
    CHECK(!ipc.never_wanted_deadline_us && !ipc.never_wanted_saved_max && !ipc.never_wanted_next_clear_us);
    CHECK(max_wanted == 6 && max_wanted_aux == 5);
    CHECK(!ipc.no_ragdoll_deadline_us && restores == 1 && !ipc.no_ragdoll_on);
    CHECK(!ipc.rainbow_deadline_us && !ipc.rainbow_next_us && repaints == 3);

    uint64_t now = ipc.script_us;
    legacy_jump(&shared, &ipc, ped, 60000, false);
    ipc.script_us += 5000000;
    legacy_jump(&shared, &ipc, ped, 60000, false);
    CHECK(ipc.sjump_deadline_us == now + 120000000 && ipc.sjump_total_ms == 120000);
    legacy_jump(&shared, &ipc, ped, 60000, false);
    CHECK(ipc.sjump_deadline_us == ipc.script_us + 120000000 && ipc.sjump_total_ms == 125000);
    legacy_jump(&shared, &ipc, ped, 0, true);
    CHECK(!ipc.sjump_deadline_us && !no_fall && !ipc.sjump_instant);
    ipc.sjump_deadline_us = ipc.script_us - 1;
    legacy_jump(&shared, &ipc, ped, 2000, true);
    CHECK(ipc.sjump_deadline_us == ipc.script_us + 2000000);
    ipc.drop_until = ipc.script_us + 5000000;
    legacy_jump(&shared, &ipc, ped, 0, false);
    CHECK(!ipc.sjump_deadline_us && no_fall);
    ipc.drop_until = 0;

    CHECK(wanted_command(&shared, &ipc, ped, guid, UINT64_C(0xFFFFFFFF), UINT64_MAX) == 1u);
    CHECK(wanted_events == 2 && max_wanted == 0 && max_wanted_aux == 0);
    // Extending an already-active Never Wanted does not fire another clear event.
    CHECK(wanted_command(&shared, &ipc, ped, guid, UINT64_C(0xFFFFFFFF), UINT64_MAX) == 1u);
    CHECK(wanted_events == 2);
    // A new active incident during cooldown is throttled until the 1.5 s window passes.
    fast_incident = 42;
    incident_is_active = true;
    ipc.script_ticks = 30;
    ipc.script_us += 500000;
    legacy_tick(&shared, &ipc, ped, guid, false);
    CHECK(wanted_events == 2 && incident_is_active);
    ipc.script_us += 1000000;
    legacy_tick(&shared, &ipc, ped, guid, false);
    CHECK(wanted_events == 3 && !incident_is_active && incident_clears == 1);
    // Incident pool detection also triggers a single clear once cooldown has elapsed.
    static _Alignas(16) uint8_t inc_slot[0x2C40];
    static uint32_t inc_flags[1] = {1u};
    static _Alignas(16) uint8_t inc_pool_hdr[0x30];
    memset(inc_slot, 0, sizeof(inc_slot));
    memset(inc_pool_hdr, 0, sizeof(inc_pool_hdr));
    uint32_t one = 1u, stride_val = 0x2C30u;
    int32_t inc_id = 77;
    uint64_t slot_va = (uintptr_t)inc_slot, flags_va = (uintptr_t)inc_flags;
    memcpy(inc_slot + 0x2A78u, &one, 4);
    memcpy(inc_slot + 0x2B58u, &one, 4);
    memcpy(inc_slot + 0x2C2Cu, &inc_id, 4);
    memcpy(inc_pool_hdr + 0x00u, &slot_va, 8);
    memcpy(inc_pool_hdr + GTA6_POOL_STRIDE_OFF, &stride_val, 4);
    memcpy(inc_pool_hdr + GTA6_POOL_CAP_OFF, &one, 4);
    memcpy(inc_pool_hdr + GTA6_POOL_FLAGS_OFF, &flags_va, 8);
    memcpy(inc_pool_hdr + GTA6_POOL_ACTIVE_MASK_OFF, &one, 4);
    incident_pool = (uintptr_t)inc_pool_hdr;
    incident_is_active = true;
    ipc.script_us += 1500000;
    legacy_tick(&shared, &ipc, ped, guid, false);
    CHECK(wanted_events == 4 && !incident_is_active && incident_clears == 2);
    incident_pool = 0;

    ipc.no_ragdoll_deadline_us = legacy_deadline(ipc.script_us, UINT64_MAX);
    legacy_ragdoll(0, &ipc, guid, true);
    legacy_rainbow(&ipc, UINT64_MAX);
    legacy_tick(&shared, &ipc, ped, guid, false);
    CHECK(!no_fall && repaints == 4 && ipc.rainbow_next_us == ipc.script_us + 900000);
    ipc.script_us += 899999;
    legacy_tick(&shared, &ipc, ped, guid, false);
    CHECK(repaints == 4);
    ++ipc.script_us;
    legacy_tick(&shared, &ipc, ped, guid, false);
    CHECK(repaints == 5);
    in_vehicle = 0;
    ipc.script_us += UINT64_C(600000000);
    legacy_tick(&shared, &ipc, ped, guid, true);
    CHECK(repaints == 5 && lookups == 6 && ipc.rainbow_next_us == ipc.script_us + 900000);
    CHECK(ipc.never_wanted_deadline_us == UINT64_MAX && ipc.no_ragdoll_deadline_us == UINT64_MAX &&
          ipc.rainbow_deadline_us == UINT64_MAX && ipc.no_ragdoll_on);
    ipc.banner.deadline_us = ipc.script_us + 10000;
    clear_legacy(&shared, &ipc);
    CHECK(!ipc.no_ragdoll_on && restores == 2 && !ipc.never_wanted_deadline_us && !ipc.no_ragdoll_deadline_us);
    CHECK(!ipc.never_wanted_saved_max && max_wanted == 6 && max_wanted_aux == 5);
    // Explicit disable, wanted(stars), and clear_wanted paths.
    CHECK(wanted_command(&shared, &ipc, ped, guid, UINT64_C(0xFFFFFFFF), 5000) == 1u);
    CHECK(wanted_events == 5 && max_wanted == 0);
    CHECK(wanted_command(&shared, &ipc, ped, guid, 3, 0) == 1u);
    CHECK(!ipc.never_wanted_deadline_us && !ipc.never_wanted_saved_max && max_wanted == 6 && wanted_stars == 3);
    CHECK(wanted_command(&shared, &ipc, ped, guid, 0, 0) == 1u);
    CHECK(wanted_events == 6 && wanted_stars == 0);
    CHECK(wanted_command(&shared, &ipc, ped, guid, UINT64_C(0xFFFFFFFF), 5000) == 1u);
    CHECK(wanted_command(&shared, &ipc, ped, guid, UINT64_C(0xFFFFFFFF), 0) == 1u);
    CHECK(!ipc.never_wanted_deadline_us && !ipc.never_wanted_saved_max && max_wanted == 6 && max_wanted_aux == 5);
    CHECK(!ipc.rainbow_deadline_us && !ipc.rainbow_next_us && !ipc.banner.deadline_us);
    CHECK(legacy_deadline(now, 0) == 0 && legacy_deadline(now, UINT64_MAX - 1) == now + 300000000);
    CHECK(legacy_deadline(UINT64_MAX - 100, 2000) == UINT64_MAX - 1);
    extra_native = NULL;
}

static uint64_t impulse_target;
static float last_v[3], yaw;
static bool record_impulse(uint64_t rva, uint64_t *args, uint32_t n, uint64_t *ret)
{
    if (rva == GTA6_NAT_GET_ENT_VELOCITY) {
        CHECK(n == 3);
        ret[0] = pack_f32_pair(3, 4);
        ret[1] = f32_bits(-12);
        return true;
    }
    if (rva == GTA6_NAT_SET_ENT_VELOCITY) {
        impulse_target = args[0];
        last_v[0] = power_float((uint32_t)args[2]);
        last_v[1] = power_float((uint32_t)(args[2] >> 32));
        last_v[2] = power_float((uint32_t)args[3]);
    }
    if (rva == GTA6_NAT_SET_ANGULAR_VELOCITY) yaw = power_float((uint32_t)args[3]);
    return false;
}

static void deck_physics(void)
{
    ipc = (StreamIpcBlock){0};
    swim = false;
    extra_native = record_impulse;
    memset(seats, 0xff, sizeof(seats));
    float one = 1;
    memcpy(car + GTA6_ENT_XFORM_OFF, &one, 4);
    memcpy(car + GTA6_ENT_XFORM_OFF + 40, &one, 4);
    unsigned v = velocity, spins = trick_calls;
    in_vehicle = 0;
    last_vehicle = 2;
    post(SP_VEHICLE_SPINOUT, 0, 300);
    tick(false);
    CHECK(velocity == v && trick_calls == spins); // never target the last car
    in_vehicle = 2;
    post(SP_VEHICLE_SPINOUT, 0, 301);
    tick(false);
    CHECK(velocity == v && trick_calls == spins);
    post(SP_VEHICLE_SPINOUT, 0, 300);
    tick(false);
    tick(false);
    CHECK(velocity == ++v && trick_calls == spins + 1 && yaw == 10 && impulse_target == 2);
    CHECK(last_v[0] == 28 && last_v[1] == 4 && last_v[2] == -12);
    CHECK(!ipc.powers[SP_VEHICLE_SPINOUT].deadline_us);

    in_vehicle = last_vehicle = 0;
    ipc.veh_count = 1;
    ipc.vehs[0] = (StreamVehSnap){.ptr = (uintptr_t)car, .guid = {2,0}, .id = UINT64_C(2) << 32,
                                  .pos = {3,4,0}, .grounded = 1};
    post(SP_SHOCKWAVE, 0, (15u << 16) | 140u);
    tick(false);
    CHECK(ipc.powers[SP_SHOCKWAVE].applied);
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == ++v && impulse_target == 2 && !ipc.powers[SP_SHOCKWAVE].applied);
    CHECK(last_v[0] == 12 && last_v[1] == 16 && last_v[2] == 8.75f);
    ipc.vehs[0].last_vehicle = 1;
    post(SP_SHOCKWAVE, 0, (15u << 16) | 100u);
    tick(false);
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == v);
    ipc.vehs[0].last_vehicle = 0;
    ipc.vehs[0].pos[0] = 16;
    post(SP_SHOCKWAVE, 0, (15u << 16) | 100u);
    tick(false);
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == v);

    airborne = false;
    post(SP_MOON_GRAVITY, 60001, 0);
    tick(false);
    CHECK(!ipc.powers[SP_MOON_GRAVITY].deadline_us && velocity == v);
    post(SP_MOON_GRAVITY, 15000, 0);
    tick(false);
    CHECK(velocity == ++v && impulse_target == 1 && last_v[2] == 6);
    CHECK(ipc.powers[SP_MOON_GRAVITY].deadline_us == ipc.script_us + 15000000);
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == ++v && impulse_target == 2 && last_v[2] == 6);
    airborne = true;
    ipc.script_ticks = 15;
    tick(false);
    CHECK(velocity == ++v && impulse_target == 1 && last_v[2] == -2);
    ipc.vehs[0].grounded = 0;
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == ++v && impulse_target == 2 && last_v[2] == -2);
    ipc.script_us = ipc.powers[SP_MOON_GRAVITY].deadline_us;
    tick(false);
    CHECK(!ipc.powers[SP_MOON_GRAVITY].deadline_us && velocity == v);

    post(SP_MOON_GRAVITY, 60000, 0);
    post(SP_SLOW_MOTION, 20000, f32_bits(0.35f));
    post(SP_ORBIT_CAM, 10000, 0);
    post(SP_GRAVITY_GUN, 10000, 0);
    tick(false);
    CHECK(created && rendering && scale == f32_bits(0.35f));
    v = velocity;
    ipc.motion_count = ipc.light_count = ipc.scene_fx_kind = ipc.motion_ttl = ipc.light_ttl = 1;
    post(SP_SHOCKWAVE, 0, (15u << 16) | 100u);
    post(SP_NPC_RAGDOLL_WAVE, 0, 20u << 16);
    post(SP_VEHICLE_SPINOUT, 0, 100);
    clear_legacy(&shared, &ipc);
    tick(true);
    tick(false);
    CHECK(!created && !rendering && scale == f32_bits(1) && velocity == v);
    CHECK(!ipc.motion_ttl && !ipc.light_ttl && !ipc.scene_fx_kind && !ipc.light_count && !ipc.motion_count);
    for (unsigned i = 0; i < SP_MAILBOX_COUNT; ++i)
        CHECK(!ipc.powers[i].deadline_us && ipc.powers[i].ack == ipc.requests[i].seq);
    extra_native = NULL;
}

static uint32_t weather, previous_once;
static unsigned unpins;
static bool record_road(uint64_t rva, uint64_t *args, uint32_t n, uint64_t *ret)
{
    if (rva == GTA6_NAT_SET_WEATHER) {
        CHECK(n == 7 && args[1] && args[6]);
        if (args[0] == GTA6_WEATHER_THUNDERSTORM_HASH) CHECK(args[2] == 1);
        if (!args[2]) previous_once = args[0];
        weather = args[0];
        return true;
    }
    if (rva == GTA6_NAT_CLEAR_WEATHER) {
        CHECK(!n);
        ++unpins;
        weather = 0;
        return true;
    }
    return record_impulse(rva, args, n, ret);
}

static void storm_recovery(void)
{
    ipc = (StreamIpcBlock){.legacy_owner = {1}};
    extra_native = record_road;
    sky_table = 0x12340000;
    sky_count = 168;
    enum { EXPIRE, END, PANIC, OVERRIDE, RELOAD, INVALID };
    for (unsigned mode = EXPIRE; mode <= INVALID; ++mode) {
        sky_blend.current = mode == INVALID ? sky_count : 7;
        sky_blend.next = 19;
        sky_blend.blend = 0.625f;
        post(SP_STORM_BURST, 15000, 0);
        tick(false);
        CHECK(weather == GTA6_WEATHER_THUNDERSTORM_HASH);
        CHECK(STORM_WEATHER(&ipc).table == (mode == INVALID ? 0 : sky_table));
        sky_blend.current = sky_blend.next = 45;
        sky_blend.blend = 0;
        post(SP_SYNC_CLOCK, 0, 615); // shares the v8 storage slot
        post(SP_STORM_BURST, 5000, 0);
        tick(false);
        CHECK(minutes == 615 && weather == GTA6_WEATHER_THUNDERSTORM_HASH);
        if (mode == EXPIRE) ipc.script_us = CHAOS_SLOT(&ipc, SP_STORM_BURST).deadline_us;
        if (mode == RELOAD) ++sky_table;
        if (mode == END || mode == RELOAD || mode == INVALID) post(SP_STORM_BURST, 0, 0);
        if (mode == PANIC) clear_legacy(&shared, &ipc);
        if (mode == OVERRIDE) weather_set(0, &ipc, GTA6_WEATHER_RAIN_HASH, 1);
        tick(mode == PANIC);
        CHECK(!CHAOS_SLOT(&ipc, SP_STORM_BURST).deadline_us && !STORM_WEATHER(&ipc).table);
        if (mode == OVERRIDE) {
            CHECK(weather == GTA6_WEATHER_RAIN_HASH && ipc.weather_pinned);
            weather_set(0, &ipc, 0, 0);
        }
        CHECK(!weather && !ipc.weather_pinned && !ipc.weather_deadline_us);
        if (mode == EXPIRE || mode == END || mode == PANIC) {
            CHECK(sky_blend.current == 7 && sky_blend.next == 19 && sky_blend.blend == 0.625f);
        } else {
            CHECK(sky_blend.current == 45 && sky_blend.next == 45 && !sky_blend.blend);
        }
        sky_blend.current = 8;
        tick(false);
        CHECK(sky_blend.current == 8); // no pin or second restore
    }
    extra_native = NULL;
}

static void road_powers(void)
{
    ipc = (StreamIpcBlock){.legacy_owner = {1}, .script_us = 100000};
    extra_native = record_road;
    unsigned v = velocity, panic = flee, flashes = fx, bolts = light_calls;
    in_vehicle = 0;
    last_vehicle = 2;
    post(SP_VEHICLE_CATAPULT, 0, 55);
    tick(false);
    CHECK(velocity == v); // exited after submission
    in_vehicle = 2;
    post(SP_VEHICLE_CATAPULT, 0, 101);
    power_tick(&shared, &ipc, ped, ipc.player_pos, false, false, 0, false);
    CHECK(velocity == v);
    post(SP_VEHICLE_CATAPULT, 0, 100);
    power_tick(&shared, &ipc, ped, ipc.player_pos, false, false, 0, false);
    CHECK(velocity == ++v && impulse_target == 2 && last_v[0] == 3 && last_v[1] == 4);
    CHECK(last_v[2] > 44 && last_v[2] < 45 && !CHAOS_SLOT(&ipc, SP_VEHICLE_CATAPULT).deadline_us);
    in_vehicle = last_vehicle = 0;

    ipc.veh_count = 1;
    StreamVehSnap *snap = &ipc.vehs[0];
    *snap = (StreamVehSnap){.ptr = (uintptr_t)car, .guid = {2}, .id = UINT64_C(2) << 32,
                            .pos = {5,4,0}, .grounded = 1};
    float axis[3] = {0, 1, 0};
    memcpy(car + GTA6_ENT_XFORM_OFF + 16, axis, sizeof(axis));
    memset(seats, 0xff, sizeof(seats));
    uint32_t driver = 3;
    memcpy(seats + GTA6_SEATS_HANDLES_OFF, &driver, sizeof(driver));
    post(SP_TRAFFIC_TURBO, 12000, 45);
    tick(false);
    ChaosSlot *turbo = &CHAOS_SLOT(&ipc, SP_TRAFFIC_TURBO);
    CHECK(turbo->deadline_us == ipc.script_us + 12000000 && turbo->total_ms == 12000);
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == ++v && last_v[0] == 0 && last_v[1] == 45 && last_v[2] == 0);
    snap->protected_vehicle = 1;
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    snap->protected_vehicle = 0;
    snap->last_vehicle = 1;
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    snap->last_vehicle = 0;
    snap->occupied_by_player = 1;
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    snap->occupied_by_player = 0;
    seats[GTA6_SEATS_HANDLES_OFF + 4] = 3;
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    seats[GTA6_SEATS_HANDLES_OFF + 4] = 0xff;
    CHECK(velocity == v && !empty_car(&shared, snap));

    // The v8 one-shots and extension must not consume one another's requests.
    post(SP_CLEAN_VEHICLE, 0, 0);
    post(SP_FLIP_VEHICLE, 0, 0);
    post(SP_CROWD_FRENZY, 12000, 0);
    post(SP_STORM_BURST, 15000, 0);
    in_vehicle = 2;
    tick(false);
    in_vehicle = 0;
    CHECK(ipc.powers[SP_CLEAN_VEHICLE].ack == 1 && ipc.powers[SP_FLIP_VEHICLE].ack == 1);
    CHECK(weather == GTA6_WEATHER_THUNDERSTORM_HASH && fx == ++flashes && flee == ++panic);
    CHECK(light_calls == ++bolts);
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == ++v && last_v[0] == 23 && last_v[1] == 45 && last_v[2] == 6);
    ipc.script_us += 2000000;
    tick(false);
    CHECK(fx == ++flashes && flee == ++panic);
    ipc.script_us = CHAOS_SLOT(&ipc, SP_CROWD_FRENZY).deadline_us;
    tick(false);
    CHECK(!turbo->deadline_us && !CHAOS_SLOT(&ipc, SP_CROWD_FRENZY).deadline_us && flee == panic);
    CHECK(weather == GTA6_WEATHER_THUNDERSTORM_HASH);
    ipc.script_us = CHAOS_SLOT(&ipc, SP_STORM_BURST).deadline_us;
    tick(false);
    tick(false);
    CHECK(!weather && unpins == 1 && !road_effects(&ipc));
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == v);

    // Restore an earlier live pin with its original deadline. Do not
    // resurrect it if it expired while obscured, or after a panic.
    weather_set(0, &ipc, GTA6_WEATHER_RAIN_HASH, UINT64_C(8000) << 32);
    uint64_t end = ipc.weather_deadline_us;
    post(SP_STORM_BURST, 4000, 0);
    tick(false);
    CHECK(weather == GTA6_WEATHER_THUNDERSTORM_HASH);
    post(SP_STORM_BURST, 0, 0);
    tick(false);
    CHECK(weather == GTA6_WEATHER_RAIN_HASH && end == ipc.weather_deadline_us);
    post(SP_STORM_BURST, 15000, 0);
    tick(false);
    ipc.script_us = end;
    weather_tick(0, &ipc);
    CHECK(!ipc.weather_pinned && weather == GTA6_WEATHER_THUNDERSTORM_HASH);
    ipc.script_us = CHAOS_SLOT(&ipc, SP_STORM_BURST).deadline_us;
    tick(false);
    CHECK(!weather && unpins == 2);
    post(SP_STORM_BURST, 15000, 0);
    tick(false);
    weather_set(0, &ipc, GTA6_WEATHER_RAIN_HASH, UINT64_C(8000) << 32);
    tick(false);
    CHECK(!road_effects(&ipc) && weather == GTA6_WEATHER_RAIN_HASH);
    post(SP_STORM_BURST, 15000, 0);
    post(SP_TRAFFIC_TURBO, 12000, 40);
    tick(false);
    post(SP_CROWD_FRENZY, 60000, 0);
    post(SP_VEHICLE_CATAPULT, 0, 55);
    clear_legacy(&shared, &ipc);
    tick(true);
    tick(false);
    CHECK(!weather && unpins == 3 && !road_effects(&ipc) && velocity == v && flee == panic);
    CHECK(previous_once == GTA6_WEATHER_RAIN_HASH);
    for (StreamPower id = SP_VEHICLE_CATAPULT; id < SP_COUNT; ++id) {
        ChaosSlot *q = &CHAOS_SLOT(&ipc, id);
        CHECK(!q->deadline_us && q->seq == q->ack);
    }
    extra_native = NULL;
}

static unsigned vib_calls;
static int32_t vib_handle;
static uint8_t vib_large = 99, vib_small = 99;
static int32_t mock_pad_set_vibration(int32_t handle, const CavePadVibrationParam *param)
{
    ++vib_calls;
    vib_handle = handle;
    vib_large = param->large_motor;
    vib_small = param->small_motor;
    return 0;
}

static void rumble_cleanup(void)
{
    ipc = (StreamIpcBlock){.legacy_owner = {1}, .script_us = 100000};
    extra_native = record_road;
    shared.fn_pad_set_vibration = (uintptr_t)mock_pad_set_vibration;
    shared.rumble_stop_ticks = 0;
    vib_calls = 0;

    // Ending a storm burst must stop storm camera shake and arm DualSense zeroing.
    cam = 1;
    post(SP_STORM_BURST, 4000, 0);
    tick(false);
    CHECK(cam == 1);
    ipc.script_us = CHAOS_SLOT(&ipc, SP_STORM_BURST).deadline_us;
    tick(false);
    CHECK(!cam && shared.rumble_stop_ticks >= 4u && ipc.shake_stop_calls > 0);
    uint32_t initial = ipc.shake_stop_calls;

    // Releasing Hurricane weather must also stop storm camera shake.
    cam = 1;
    weather_set(0, &ipc, GTA6_WEATHER_HURRICANE_HASH, 1u);
    CHECK(cam == 1 && ipc.weather_pinned);
    weather_set(0, &ipc, 0, 0);
    CHECK(!cam && !ipc.weather_pinned);

    CHECK(ipc.shake_stop_calls > initial);

    // clear_legacy arms DualSense vibration zeroing and PadReadStateHook drains it to 0.
    shared.rumble_stop_ticks = 0;
    clear_legacy(&shared, &ipc);
    CHECK(shared.rumble_stop_ticks > 0);
    uint32_t armed = shared.rumble_stop_ticks;
    CHECK(!cave_service_rumble_stop(&shared, -1) && shared.rumble_stop_ticks == armed);
    for (uint32_t i = 0; i < armed; ++i) {
        vib_large = vib_small = 77;
        CHECK(cave_service_rumble_stop(&shared, 7));
        CHECK(vib_handle == 7 && vib_large == 0 && vib_small == 0);
    }
    CHECK(vib_calls == armed && !shared.rumble_stop_ticks);
    CHECK(shared.rumble_stop_calls == armed && !shared.last_rumble_result);
    CHECK(!cave_service_rumble_stop(&shared, 7) && vib_calls == armed);

    // Without a resolved libScePad pointer, the service helper drains cleanly without crashing.
    shared.fn_pad_set_vibration = 0;
    shared.rumble_stop_ticks = 2;
    CHECK(!cave_service_rumble_stop(&shared, 7) && shared.rumble_stop_ticks == 1);
    CHECK(!cave_service_rumble_stop(&shared, 7) && shared.rumble_stop_ticks == 0);
    extra_native = NULL;
}

int main(void)
{
    (void)model_command;
    (void)observe_actor;
    ped[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_PED;
    car[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_VEHICLE;
    ipc.legacy_owner[0] = 1;
    health = f32_bits(0.75f);
    visible = 1;
    post(SP_SLOW_MOTION, 5, f32_bits(0.35f));
    post(SP_KILL_ENGINE, 5, 0);
    post(SP_DRUNK_MODE, 5, 0);
    post(SP_INVISIBLE_PLAYER, 5, 0);
    post(SP_BLACKOUT, 5, 0);
    post(SP_VEHICLE_GOD, 5, 0);
    post(SP_INFINITE_AMMO, 5, 0);
    post(SP_SEATBELT, 5, 0);
    tick(false);
    CHECK(god && !health && !visible && scale == f32_bits(0.35f) && blackout);
    CHECK(drunk && cam && ammo && reload && belt && flag);
    ipc.script_us += 4000;
    tick(false);
    CHECK(!god && health == f32_bits(0.75f) && visible && scale == f32_bits(1) && !blackout);
    CHECK(!drunk && !cam && !ammo && !reload && !belt && !flag);

    // A manual repair and an already active camera effect survive Stop.
    cam = 1;
    lights = 0;
    post(SP_KILL_ENGINE, 10, 0);
    post(SP_DRUNK_MODE, 10, 0);
    post(SP_BLACKOUT, 10, 0);
    tick(false);
    health = f32_bits(1);
    post(SP_SUICIDE, 0, 0);
    tick(true);
    CHECK(cam && !drunk && blackout && health == f32_bits(1));
    CHECK(ipc.powers[SP_SUICIDE].ack == ipc.requests[SP_SUICIDE].seq);
    post(SP_SLOW_MOTION, 20, f32_bits(0.25f));
    tick(false);
    live = false;
    tick(false);
    CHECK(scale == f32_bits(1));
    live = true;
    post(SP_INVISIBLE_PLAYER, 10, 0);
    tick(false);
    actor = 9;
    tick(false);
    CHECK(visible);
    actor = 1;

    ipc.player_model = GTA6_STORY_MODEL_A;
    uint64_t info = (uintptr_t)model;
    memcpy(ped + GTA6_ENT_MODEL_INFO_OFF, &info, 8);
    memcpy(model + GTA6_MODEL_INFO_HASH_OFF, &ipc.player_model, 8);
    slot.key = 101;
    memcpy(model + GTA6_MODEL_OUTFIT_KEY_OFF, &slot.key, 4);
    slot.count = 2;
    slot.rows = (uintptr_t)rows;
    table.cap = 1;
    table.slots = (uintptr_t)&slot;
    mock_map = (uintptr_t)&table;
    post(SP_RANDOM_OUTFIT, 0, 0);
    tick(false);
    CHECK(!applied && ipc.outfit.request[0] && !releases);
    ready = true;
    tick(false);
    CHECK(applied == 1 && releases == 1 && !ipc.outfit.request[0]);
    uint32_t last = ipc.last_outfit;
    post(SP_RANDOM_OUTFIT, 0, 0);
    tick(false);
    CHECK(applied == 2 && last != ipc.last_outfit);
    ready = false;
    post(SP_RANDOM_OUTFIT, 0, 0);
    tick(false);
    ipc.player_model = GTA6_STORY_MODEL_B;
    ready = true;
    tick(false);
    CHECK(applied == 2 && releases == 3);

    ipc.requests[SP_RAINING_ANIMALS].model_idx = 73;
    post(SP_RAINING_ANIMALS, 1000, 4);
    for (int i = 0; i < 9; ++i) tick(false);
    CHECK(spawned == 4 && ipc.animal_count == 4);
    tick(true);
    CHECK(deleted == 4 && !ipc.animal_count && !ipc.animal_requested);

    ipc.veh_count = 1;
    ipc.vehs[0].ptr = (uintptr_t)car;
    ipc.vehs[0].guid[0] = 2;
    ipc.vehs[0].id = UINT64_C(2) << 32;
    ipc.powers[SP_FORCEFIELD].deadline_us = 1;
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(!velocity);
    memset(seats, 0xff, sizeof(seats));
    seats[GTA6_SEATS_HANDLES_OFF + 15 * 4] = 1;
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(!velocity);
    seats[GTA6_SEATS_HANDLES_OFF + 15 * 4] = 0xff;
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == 1);
    ipc.powers[SP_FORCEFIELD].deadline_us = 0;
    float one = 1;
    memcpy(ped + GTA6_ENT_XFORM_OFF, &one, sizeof(one));
    memcpy(ped + GTA6_ENT_XFORM_OFF + 20, &one, sizeof(one));
    post(SP_RAGDOLL_NOW, 0, 0);
    post(SP_SUPER_RUN, 20, 0);
    post(SP_FAST_SWIM, 20, 0);
    post(SP_INFINITE_STAMINA, 20, 0);
    post(SP_SUICIDE, 0, 0);
    post(SP_REPAIR_VEHICLE, 0, 0);
    post(SP_CLEAN_VEHICLE, 0, 0);
    post(SP_FLIP_VEHICLE, 0, 0);
    post(SP_BURST_TYRES, 0, 0);
    post(SP_EXPLODE_VEHICLE, 0, 0);
    post(SP_CAR_TRICK, 0, TRICK_FRONTFLIP);
    post(SP_NEON_UNDERGLOW, 20, 0);
    post(SP_RAINBOW_NEON, 20, 0);
    post(SP_EVERYONE_FLEES, 20, 0);
    post(SP_GHOST_TOWN, 20, 0);
    post(SP_FIREWORKS, 20, 0);
    tick(false);
    CHECK(velocity == 4 && trick_calls == 1 && light_calls == 4 && fx == 3 && knockout == 1);
    CHECK(fixes == 8 && wash == 1 && tyres == 1 && upright == 1 && explode == 1);
    CHECK(density == 4 && flee == 1 && refill == 1);
    swim = true;
    tick(false);
    CHECK(velocity == 5 && trick_calls == 1 && light_calls == 8 && fx == 3 && knockout == 1);
    post(SP_BLACK_HOLE, 1000, 0);
    tick(false);
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == 7);
    post(SP_BLACK_HOLE, 0, 0);
    post(SP_NO_GRAVITY_NEARBY, 1000, 0);
    tick(false);
    CHECK(!ipc.powers[SP_BLACK_HOLE].deadline_us);
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    CHECK(velocity == 9);
    tick(true);
    unsigned stopped = calls;
    tick(false);
    CHECK(calls == stopped);
    for (StreamPower i = 0; i < SP_MAILBOX_COUNT; ++i)
        CHECK(ipc.powers[i].ack == ipc.requests[i].seq && !ipc.powers[i].deadline_us);
    ipc.sjump_deadline_us = ipc.light_ttl = ipc.motion_ttl = ipc.time_freeze_on = 1;
    clear_legacy(&shared, &ipc);
    CHECK(!ipc.sjump_deadline_us && !ipc.light_ttl && !ipc.motion_ttl && !ipc.time_freeze_on);
    ragdoll_and_fireworks();
    legacy_timing();
    deck_physics();
    road_powers();
    storm_recovery();
    rumble_cleanup();
    overlapping_wave();
    printf("test_cave_powers: PASS (%u checks, %u native calls)\n", checks, calls);
    return 0;
}
