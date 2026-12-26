#include "cave_fixture.h"

static void put32(void *where, uint32_t value) { memcpy(where, &value, sizeof(value)); }
static void put64(void *where, uint64_t value) { memcpy(where, &value, sizeof(value)); }

static unsigned wave_calls;
static bool record_wave(uint64_t rva, uint64_t *args, uint32_t n, uint64_t *ret)
{
    (void)ret;
    if (rva == GTA6_NAT_GET_SCRIPT_PED) return false;
    static const uint64_t order[] = {
        GTA6_NAT_GET_VEH_PED_IS_IN, GTA6_NAT_CLEAR_PED_TASKS, GTA6_NAT_SET_PED_CAN_RAGDOLL,
        GTA6_NAT_SET_ENT_COORDS, GTA6_NAT_ACTIVATE_PHYSICS, GTA6_NAT_SET_ENT_VELOCITY,
        GTA6_NAT_SET_ANGULAR_VELOCITY
    };
    unsigned count = sizeof(order) / sizeof(order[0]);
    unsigned i = wave_calls / count;
    CHECK(i < 2 && rva == order[wave_calls % count]);
    CHECK(n >= 2 && args[0] == 3 + i && args[1] == ambient_guid_hi);
    ++wave_calls;
    if (rva == GTA6_NAT_SET_ENT_COORDS) {
        float pos[3];
        read_pos(&shared, animals[i], pos);
        CHECK(n == 8 && args[2] == pack_f32_pair(pos[0], pos[1]));
        CHECK(args[3] == f32_bits(pos[2] + 3) && args[4] == GTA6_KEEP_HEADING_BITS);
        CHECK(!args[5] && !args[6] && !args[7]);
        return true;
    }
    if (rva == GTA6_NAT_SET_ENT_VELOCITY)
        CHECK(n == 4 && args[2] == pack_f32_pair(i ? -6 : 6, 8) && args[3] == f32_bits(5));
    if (rva == GTA6_NAT_SET_ANGULAR_VELOCITY) {
        CHECK(n == 4 && args[2] == pack_f32_pair(-4, i ? -3 : 3) && !args[3]);
        return true;
    }
    return false;
}

static void check_actors(void)
{
    _Alignas(16) uint8_t pool[0x28] = {0}, human[0x270] = {0};
    uint32_t flags[2] = {0x1ffff, 0x1ffff};
    uint8_t states[4] = {0, 0, 0, 5};
    uint64_t original[2] = {1,0}, borrowed[2] = {3,0};
    ipc.player_model = GTA6_STORY_MODEL_A;
    put64(ped + GTA6_ENT_MODEL_INFO_OFF, (uintptr_t)model);
    put64(model + GTA6_MODEL_INFO_HASH_OFF, ipc.player_model);
    put64(human + GTA6_MODEL_INFO_HASH_OFF, 99);
    put32(human + 0x264, 0xf6a70676u);
    put64(animals[0] + GTA6_ENT_MODEL_INFO_OFF, (uintptr_t)human);
    put64(animals[0] + 0x38, (uintptr_t)human);
    animals[0][GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_PED;
    put64(pool, (uintptr_t)animals);
    put64(pool + GTA6_POOL_FLAGS_OFF, (uintptr_t)&flags);
    put32(pool + GTA6_POOL_STRIDE_OFF, sizeof(animals[0]));
    put32(pool + GTA6_POOL_CAP_OFF, 1);
    ped_pool = (uintptr_t)pool;
    ped_states = (uintptr_t)states;
    ipc.cmd_op = STREAM_CMD_PREPARE_DOG;
    ipc.cmd_arg0 = BORROWED_PED;
    CHECK(!model_command(&shared, &ipc, ped, original, true)); // dead
    states[3] = 0;
    put32(animals[0] + GTA6_ENT_POP_FLAGS_OFF, 6u << 18);
    CHECK(!model_command(&shared, &ipc, ped, original, true)); // protected
    put32(animals[0] + GTA6_ENT_POP_FLAGS_OFF, 0);
    ipc.guard_count = 1;
    ipc.guard_guids[0][0] = 3;
    CHECK(!model_command(&shared, &ipc, ped, original, true));
    ipc.guard_count = 0;
    CHECK(!model_command(&shared, &ipc, ped, original, true)); // no on-foot candidate
    // Both waves share the possession filters without taking over the GUID.
    put32(animals[0] + 0x70, f32_bits(8));
    unsigned before_fx = fx, before_v = velocity;
    post(SP_NPC_RAGDOLL_WAVE, 0, 15u << 16);
    tick(false); // in a car
    in_vehicle = 0;
    ipc.guard_count = 1;
    post(SP_SHOCKWAVE, 0, (15u << 16) | 100u);
    tick(false); // donor guard
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    ipc.guard_count = 0;
    put32(animals[0] + GTA6_ENT_POP_FLAGS_OFF, 6u << 18);
    post(SP_NPC_RAGDOLL_WAVE, 0, 15u << 16);
    tick(false); // protected
    put32(animals[0] + GTA6_ENT_POP_FLAGS_OFF, 0);
    put32(animals[0] + 0x70, f32_bits(16));
    post(SP_NPC_RAGDOLL_WAVE, 0, 15u << 16);
    tick(false); // out of range
    CHECK(fx == before_fx && velocity == before_v && !tasks_cleared && !ragdoll_enabled);
    // Even an ambient-looking player, a stale pad snapshot or a borrowed
    // protagonist must not receive any task, physics or area effects.
    CHECK(!scan_peds(&shared, &ipc, animals[0], 15u << 16));
    shared.ped_ptr = (uintptr_t)animals[0];
    CHECK(!scan_peds(&shared, &ipc, ped, 20u << 16));
    shared.ped_ptr = (uintptr_t)ped;
    shared.ped_handle = handle_of(animals[0]);
    CHECK(!scan_peds(&shared, &ipc, ped, 20u << 16));
    shared.ped_handle = handle_of(ped);
    ipc.legacy_owner[0] = 3;
    CHECK(!scan_peds(&shared, &ipc, ped, 20u << 16));
    ipc.legacy_owner[0] = 1;
    ipc.orig_guid[0] = 3;
    CHECK(!scan_peds(&shared, &ipc, ped, 20u << 16));
    ipc.orig_guid[0] = 0;
    // Two patrons, one just 1.25 m away. Only the two exact GUIDs may be hit.
    put32(animals[0] + 0x70, f32_bits(0.75f));
    put32(animals[0] + 0x74, f32_bits(1));
    memcpy(animals[1], animals[0], sizeof(animals[1]));
    put32(animals[1] + 0x70, f32_bits(-3));
    put32(animals[1] + 0x74, f32_bits(4));
    put32(animals[1] + 0x78, f32_bits(1.5f));
    put32(pool + GTA6_POOL_CAP_OFF, 2);
    ambient_guid_hi = UINT64_C(0x76543210fedcba98);
    extra_native = record_wave;
    post(SP_NPC_RAGDOLL_WAVE, 0, 15u << 16);
    tick(false);
    CHECK(wave_calls == 14 && fx == before_fx && velocity == before_v + 2);
    CHECK(tasks_cleared == 2 && ragdoll_enabled == 2);
    extra_native = NULL;
    ambient_guid_hi = 0;
    put32(pool + GTA6_POOL_CAP_OFF, 1);
    memset(animals[1], 0, sizeof(animals[1]));
    put32(animals[0] + 0x74, 0);
    put32(animals[0] + 0x70, f32_bits(8));
    post(SP_SHOCKWAVE, 0, (15u << 16) | 100u);
    tick(false);
    traffic_power(&shared, &ipc, ipc.player_pos, ipc.player_fwd);
    tick(false);
    CHECK(fx == before_fx + 1 && velocity == before_v + 3 && !ipc.dog_guid[0]);
    CHECK(tasks_cleared == 2 && ragdoll_enabled == 2);
    CHECK(!ipc.powers[SP_NPC_RAGDOLL_WAVE].deadline_us && !ipc.powers[SP_SHOCKWAVE].deadline_us);
    // Same direction as the close target, now 10 m away. Only Shockwave used an area effect.
    put32(animals[0] + 0x70, f32_bits(6));
    put32(animals[0] + 0x74, f32_bits(8));
    wave_calls = 0;
    extra_native = record_wave;
    post(SP_NPC_RAGDOLL_WAVE, 0, 15u << 16);
    tick(false);
    extra_native = NULL;
    CHECK(wave_calls == 7 && fx == before_fx + 1 && velocity == before_v + 4 && ipc.wave_far_hits == 2);
    fx = before_fx;
    velocity = before_v;
    CHECK(model_command(&shared, &ipc, ped, original, true));
    in_vehicle = 2;
    CHECK(ipc.dog_loaded && ipc.dog_guid[0] == 3 && !spawned);
    ipc.cmd_op = STREAM_CMD_SWAP_TO_DOG;
    CHECK(!model_command(&shared, &ipc, ped, original, true)); // target in a car
    in_vehicle = 0;
    CHECK(model_command(&shared, &ipc, ped, original, true));
    observe_actor(&shared, &ipc, ped, original, true);
    CHECK(ipc.dog_swapped && !ipc.saw_target && changes == 1);
    observe_actor(&shared, &ipc, animals[0], borrowed, true);
    CHECK(ipc.saw_target);
    ipc.cmd_op = STREAM_CMD_RESTORE_ORIG;
    CHECK(!model_command(&shared, &ipc, animals[0], borrowed, false));
    live = false;
    CHECK(!model_command(&shared, &ipc, animals[0], borrowed, true));
    live = true;
    CHECK(model_command(&shared, &ipc, animals[0], borrowed, true));
    observe_actor(&shared, &ipc, ped, original, true);
    CHECK(!ipc.dog_state && !ipc.dog_swapped && !deleted && !coords && changes == 2);

    ipc.cmd_op = STREAM_CMD_PREPARE_DOG;
    ipc.cmd_arg0 = GTA6_DOG_MODEL_HASH;
    ipc.cmd_arg1 = 73;
    CHECK(model_command(&shared, &ipc, ped, original, true));
    ipc.cmd_op = STREAM_CMD_SWAP_TO_DOG;
    CHECK(!model_command(&shared, &ipc, ped, original, true));
    ipc.dog_state = STREAM_DOG_READY;
    ipc.dog_loaded = 1;
    ipc.dog_var_req[0] = 33;
    ipc.dog_var_req[1] = 17;
    ipc.c_spawn_offset = 1;
    CHECK(model_command(&shared, &ipc, ped, original, true));
    CHECK(spawned == 1 && releases == 1);
    ipc.return_pending = 3;
    ipc.script_ticks = 30;
    observe_actor(&shared, &ipc, animals[0], borrowed, false);
    CHECK(changes == 3 && ipc.return_pending == 3);
    observe_actor(&shared, &ipc, animals[0], borrowed, true);
    CHECK(changes == 4 && !ipc.return_pending && !deleted && coords == 1);
    observe_actor(&shared, &ipc, ped, original, true);
    CHECK(!ipc.dog_state && !ipc.dog_swapped && deleted == 1);
    ped_pool = ped_states = 0;
    in_vehicle = 2;
}

static void check_cameras(void)
{
    failed_create = true;
    post(SP_TOP_DOWN_CAM, 20000, 0);
    tick(false);
    CHECK(!rendering && !ipc.powers[SP_TOP_DOWN_CAM].deadline_us && !destroyed);
    failed_create = false;
    post(SP_TOP_DOWN_CAM, 20000, 0);
    post(SP_NIGHT_VISION, 1000, 0);
    tick(false);
    CHECK(created && rendering && attachments == 1 && rotations && grade == GTA6_GRADE_NIGHT);
    post(SP_ORBIT_CAM, 20000, 0);
    post(SP_SCREEN_GRADING, 3000, GRADE_NOIR);
    tick(false);
    CHECK(rendering && destroyed == 1 && points == 1 && positions);
    CHECK(resets == 1 && grade == GTA6_GRADE_NOIR && !ipc.powers[SP_NIGHT_VISION].deadline_us);
    post(SP_SCREEN_GRADING, 3000, GRADE_RESET);
    // In four quarter turns the camera should return to the starting point.
    for (int i = 0; i < 240; ++i) {
        ipc.script_us += 49000;
        tick(false);
        if (i == 59) CHECK(ipc.camera.pos[1] > 0.99f);
        if (i == 119) CHECK(ipc.camera.pos[0] < -0.99f);
    }
    CHECK(ipc.camera.pos[0] > 0.99f && resets == 2 && !grade);
    post(SP_FREE_CAM, 60, 0);
    shared.pad.connected = true;
    shared.pad.buttons = GAME_PAD_UP | GAME_PAD_R1;
    shared.pad_block_mask = GAME_PAD_UP | GAME_PAD_DOWN | GAME_PAD_LEFT | GAME_PAD_RIGHT |
                            GAME_PAD_R1 | GAME_PAD_L1;
    tick(false);
    ipc.script_us += 20000;
    tick(false);
    CHECK(destroyed == 2 && ipc.camera.pos[0] > 0 && ipc.camera.pos[2] > 0);
    ipc.script_us += 60000;
    tick(false);
    CHECK(!rendering && !created && destroyed == 3);
    shared.pad_block_mask |= GAME_PAD_CIRCLE;
    shared.pad.buttons = GAME_PAD_CIRCLE;
    post(SP_FREE_CAM, 20000, 0);
    tick(false);
    CHECK(rendering); // holding Circle while closing the phone
    shared.pad.buttons = 0;
    tick(false);
    shared.pad.buttons = GAME_PAD_CIRCLE;
    tick(false);
    CHECK(!created && !rendering && destroyed == 4);
    shared.pad_block_mask = shared.pad.buttons = 0;
    post(SP_TOP_DOWN_CAM, 20000, 0);
    for (int i = 0; i < 11; ++i) tick(false);
    rendering = false; // a game camera has taken over
    tick(false);
    CHECK(!ipc.powers[SP_TOP_DOWN_CAM].deadline_us && destroyed == 5);
}

static void request_wrap(uint32_t style)
{
    painted = removed = 0;
    post(SP_VEHICLE_WRAP, 0, style);
    tick(false);
    CHECK(!ipc.powers[SP_VEHICLE_WRAP].deadline_us);
}

// Reuse the vehicle slot with a different second GUID word.
static bool second_vehicle(uint64_t rva, uint64_t *args, uint32_t n, uint64_t *ret)
{
    if (rva == GTA6_NAT_GET_VEH_PED_IS_IN) ret[1] = 1;
    if (rva == GTA6_NAT_REMOVE_VEH_ITEM || rva == GTA6_NAT_SET_VEH_PAINT)
        CHECK(n == 3 && args[1] == 1);
    return false;
}

static void check_garage(void)
{
    static _Alignas(16) uint8_t car_model[0x80], car_data[0x240];
    _Alignas(16) uint8_t index[32] = {0}, items[0x70] = {0}, category[16] = {0};
    uint32_t offsets[] = {0x10, 0x30, 0x50};
    const uint32_t stripes = UINT32_C(0x785A294A); // Banshee 47
    uintptr_t installed[1] = {(uintptr_t)(items + offsets[0])};
    uint64_t hash = UINT64_C(0x2c2aed8cdc208c27);
    put64(car + GTA6_ENT_MODEL_INFO_OFF, (uintptr_t)car_model);
    put64(car_model + GTA6_MODEL_INFO_HASH_OFF, hash);
    put64(car + 0x38, (uintptr_t)car_data);
    put64(car_data + 8, (uintptr_t)(car_data + 0x1d0));
    float *limit = (float *)(car_data + 0x234);
    *limit = 200;
    shared.veh_valid = 1;
    shared.veh_ptr = (uintptr_t)car;
    post(SP_TOP_SPEED_BOOST, 500, 25);
    tick(false);
    CHECK(*limit == 250);
    tick(true);
    CHECK(*limit == 200);
    post(SP_TOP_SPEED_BOOST, 500, 50);
    tick(false);
    CHECK(*limit == 300);
    *limit = 180;
    tick(true);
    CHECK(*limit == 180);
    post(SP_TOP_SPEED_BOOST, 500, 101);
    tick(false);
    CHECK(*limit == 180 && !ipc.powers[SP_TOP_SPEED_BOOST].deadline_us);

    item_ptr = (uintptr_t)items;
    index_ptr = (uintptr_t)index;
    put32(index + 0x14, 3);
    put64(index + 0x18, (uintptr_t)offsets);
    for (unsigned i = 0; i < 3; ++i) {
        put64(items + offsets[i], GTA6_RVA_ITEM_VTABLE);
        put64(items + offsets[i] + 0x10, (uintptr_t)category);
    }
    put32(items + offsets[0] + 0x1c, stripes);
    put32(items + offsets[1] + 0x1c, GTA6_WRAP_CHROME);
    put32(items + offsets[2] + 0x1c, GTA6_WRAP_GOLD);
    put32(category + 12, GTA6_VEH_WRAP_CATEGORY);
    put32(appearance + 0x304, 1);
    put64(appearance + 0x308, (uintptr_t)installed);
    PowerState *wrap = &ipc.powers[SP_VEHICLE_WRAP];
    request_wrap(WRAP_CHROME);
    CHECK(removed == stripes && painted == GTA6_WRAP_CHROME);
    installed[0] = (uintptr_t)(items + offsets[1]);
    request_wrap(WRAP_GOLD);
    CHECK(painted == GTA6_WRAP_GOLD && removed == GTA6_WRAP_CHROME);
    CHECK(wrap->applied && ipc.dbg[DBG_PAINT] == 0x81000);
    installed[0] = (uintptr_t)(items + offsets[2]);
    in_vehicle = 0;
    request_wrap(WRAP_GOLD);
    CHECK(!painted && !removed && !wrap->applied && ipc.dbg[DBG_PAINT] == 0x82001);
    stop_power(&shared, &ipc, SP_VEHICLE_WRAP);
    clear_legacy(&shared, &ipc);
    CHECK(wrap->owner[0] == 2 && !wrap->owner[1] && wrap->saved == stripes);
    in_vehicle = 2;
    request_wrap(WRAP_STOCK);
    CHECK(removed == GTA6_WRAP_GOLD && painted == stripes);
    CHECK(wrap->applied && ipc.dbg[DBG_PAINT] == 0x85000);
    installed[0] = (uintptr_t)(items + offsets[0]);
    request_wrap(WRAP_STOCK);
    CHECK(!removed && !painted && wrap->applied && ipc.dbg[DBG_PAINT] == 0x80800);

    extra_native = second_vehicle;
    put32(appearance + 0x304, 0);
    request_wrap(WRAP_CHROME);
    CHECK(!removed && painted == GTA6_WRAP_CHROME && wrap->owner[1] == 1 && !wrap->saved);
    put32(appearance + 0x304, 1);
    installed[0] = (uintptr_t)(items + offsets[1]);
    request_wrap(WRAP_STOCK);
    CHECK(removed == GTA6_WRAP_CHROME && !painted && wrap->applied && ipc.dbg[DBG_PAINT] == 0x81000);

    // Capture a late factory item, then reject it if it leaves the index.
    installed[0] = (uintptr_t)(items + offsets[0]);
    request_wrap(WRAP_CHROME);
    CHECK(wrap->saved == stripes && removed == stripes && painted == GTA6_WRAP_CHROME);
    installed[0] = (uintptr_t)(items + offsets[1]);
    put32(items + offsets[0] + 0x1c, 1);
    request_wrap(WRAP_STOCK);
    CHECK(removed == GTA6_WRAP_CHROME && !painted && wrap->applied);
    extra_native = NULL;

    in_vehicle = 0;
    last_vehicle = 2;
    request_wrap(WRAP_GOLD);
    CHECK(painted == GTA6_WRAP_GOLD && removed == GTA6_WRAP_CHROME && ipc.dbg[DBG_PAINT] == 0x83000);
    CHECK(!wrap->saved);
    put32(category + 12, GTA6_VEH_PAINT_CATEGORY);
    request_wrap(WRAP_GOLD);
    CHECK(!painted && !wrap->applied && ipc.dbg[DBG_PAINT] == 0x82200);
    put32(category + 12, GTA6_VEH_WRAP_CATEGORY);
    last_vehicle = 0;
    in_vehicle = 2;
    GarageJob *job = &ipc.garage;
    job->handle = 2;
    job->ptr = (uintptr_t)car;
    job->op = GARAGE_CAPTURE;
    ++job->seq;
    tick(false);
    CHECK(job->ok && job->seq == job->ack && job->car.model == hash && job->car.wrap == GTA6_WRAP_CHROME);
    ++job->seq;
    tick(true);
    CHECK(!job->ok && job->seq == job->ack);
    job->op = GARAGE_APPLY;
    job->car.wrap = GTA6_WRAP_GOLD;
    painted = removed = 0;
    CHECK(!garage_job(&shared, &ipc)); // last handle has changed
    last_cheat = 2;
    ++job->car.model;
    CHECK(!garage_job(&shared, &ipc));
    job->car.model = hash;
    job->car.paint = GTA6_WRAP_CHROME;
    CHECK(!garage_job(&shared, &ipc) && !painted && !removed);
    job->car.paint = 0;
    CHECK(garage_job(&shared, &ipc) && painted == GTA6_WRAP_GOLD);
    put32(appearance + 0x304, 1024);
    CHECK(!garage_job(&shared, &ipc));
    put32(appearance + 0x304, 1);
    put32(category + 12, GTA6_VEH_STANCE_CATEGORY);
    put32(index + 0x14, 2);
    installed[0] = (uintptr_t)(items + offsets[0]);
    put32(items + offsets[0] + 0x1c, GTA6_STANCE_HIGH);
    put32(items + offsets[1] + 0x1c, GTA6_STANCE_LOW);
    post(SP_VEHICLE_STANCE, 10, STANCE_LOW);
    tick(false);
    CHECK(painted == GTA6_STANCE_LOW && removed == GTA6_STANCE_HIGH);
    installed[0] = (uintptr_t)(items + offsets[1]);
    tick(true);
    CHECK(painted == GTA6_STANCE_HIGH && removed == GTA6_STANCE_LOW);
    post(SP_VEHICLE_STANCE, 10, STANCE_HIGH);
    tick(false);
    painted = removed = 0;
    tick(true); // player changed to a different item
    CHECK(!painted && !removed);
    shared.veh_ptr = shared.veh_valid = 0;
    index_ptr = item_ptr = 0;
    memset(appearance, 0, sizeof(appearance));
}

static void fire(void)
{
    shooting = false;
    tick(false);
    ipc.script_us += 400000;
    shooting = true;
    tick(false);
}

static void check_guns(void)
{
    _Alignas(16) uint8_t pool[16] = {0}, blip[0x150] = {0};
    put64(pool, (uintptr_t)blip);
    put32(pool + 8, sizeof(blip));
    put32(pool + 12, 1);
    blip_pool = (uintptr_t)pool;
    ray_target = 2;
    shared.pad.buttons = GAME_PAD_L2;
    post(SP_GRAVITY_GUN, 10000, 0);
    tick(false);
    CHECK(!velocity && !ipc.aim.held[0]); // occupied
    memset(seats, 0xff, sizeof(seats));
    tick(false);
    CHECK(velocity == 1 && ipc.aim.held[0] == 2);
    shared.pad.buttons |= GAME_PAD_R2;
    tick(false);
    CHECK(velocity == 2 && !ipc.aim.held[0]);
    shared.pad.buttons = 0;
    post(SP_PAINT_GUN, 10000, 0);
    for (unsigned i = 0; i < 16; ++i) ipc.paint_palette[i] = 42;
    put32(blip + 0x100, 1);
    put32(blip + 0x88, 0x7af2a916);
    put32(blip + 0xd0, f32_bits(1));
    fire();
    CHECK(!painted && !ipc.powers[SP_GRAVITY_GUN].deadline_us);
    put32(blip + 0xd0, f32_bits(8));
    fire();
    CHECK(painted == 42);
    post(SP_TELEPORT_GUN, 10000, 0);
    unsigned before = coords;
    fire();
    CHECK(coords == before); // vehicle
    ray_target = 0;
    ray_status = 1;
    fire();
    CHECK(coords == before); // no completed test
    ray_status = 2;
    ground = false;
    fire();
    CHECK(coords == before); // wall
    ground = true;
    fire();
    CHECK(coords == before + 1);
    post(SP_LIGHTNING_GUN, 10000, 0);
    fire();
    tick(false);
    CHECK(light_calls == 1 && fx == 1);
    post(SP_VEHICLE_GUN, 30000, 0);
    fire();
    CHECK(ipc.aim.shots == 1 && ipc.aim.launch_seq == 1);
    GarageJob *job = &ipc.garage;
    job->op = GARAGE_LAUNCH;
    CHECK(!garage_job(&shared, &ipc)); // stale shot
    job->launch_seq = 1;
    CHECK(garage_job(&shared, &ipc) && velocity == 3);
    fire();
    CHECK(ipc.aim.shots == 1);
    for (int i = 0; i < 3; ++i) {
        ipc.script_us += 4000000;
        fire();
    }
    CHECK(ipc.aim.shots == 2 && ipc.aim.launch_seq == 2);
    CHECK(!garage_job(&shared, &ipc));
    tick(true);
    CHECK(!garage_job(&shared, &ipc));
    blip_pool = 0;
    shooting = false;
}

static void check_stop(void)
{
    ipc.time_freeze_on = 1;
    post(SP_SYNC_CLOCK, 0, 719);
    post(SP_POLICE_IGNORE, 5000, 0);
    post(SP_PED_GOD_MODE, 5000, 0);
    post(SP_FREE_CAM, 5000, 0);
    post(SP_NIGHT_VISION, 5000, 0);
    post(SP_GRAVITY_GUN, 5000, 0);
    tick(false);
    CHECK(!ipc.time_freeze_on && minutes == 719 && police && !guard && created && grade);
    ipc.guard_count = 1;
    ++ipc.guard_revision;
    tick(false);
    CHECK(guard);
    tick(true);
    CHECK(!created && !rendering && !grade && !guard && !police && !ipc.aim.held[0]);
    for (int i = 0; i < SP_MAILBOX_COUNT; ++i)
        CHECK(!ipc.powers[i].deadline_us && ipc.powers[i].ack == ipc.requests[i].seq);
    unsigned stopped = calls;
    tick(false);
    CHECK(calls == stopped);
}

int main(void)
{
    (void)traffic_power;
    ped[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_PED;
    car[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_VEHICLE;
    ipc.legacy_owner[0] = 1;
    check_actors();
    check_cameras();
    check_garage();
    check_guns();
    check_stop();
    printf("test_cave_sandbox: PASS (%u checks, %u native calls)\n", checks, calls);
    return 0;
}
