#include "cave_fixture.h"

static struct { uint32_t key, pad[2], count; uint64_t rows; } slot;
static struct { uint32_t cap, pad; uint64_t slots; } table;
static uint32_t rows[2][8] = {{51}, {52}};

static unsigned stumble_step;
static float sky[3];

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
    CHECK(ipc.sjump_deadline_us == now + 120000000);
    legacy_jump(&shared, &ipc, ped, 60000, false);
    CHECK(ipc.sjump_deadline_us == ipc.script_us + 120000000);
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
    for (StreamPower i = 0; i < SP_COUNT; ++i)
        CHECK(ipc.powers[i].ack == ipc.requests[i].seq && !ipc.powers[i].deadline_us);
    ipc.sjump_deadline_us = ipc.light_ttl = ipc.motion_ttl = ipc.time_freeze_on = 1;
    clear_legacy(&shared, &ipc);
    CHECK(!ipc.sjump_deadline_us && !ipc.light_ttl && !ipc.motion_ttl && !ipc.time_freeze_on);
    ragdoll_and_fireworks();
    legacy_timing();
    printf("test_cave_powers: PASS (%u checks, %u native calls)\n", checks, calls);
    return 0;
}
