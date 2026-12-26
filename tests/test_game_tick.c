#define _POSIX_C_SOURCE 200809L
#include "fmath.h"
#include "flight_natives.h"
#include "game_flight_tick.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        exit(1); \
    } \
} while (0)

static void test_fmath_accuracy(void)
{
    for (int i = -720; i <= 720; i += 7) {
        float a = (float)i * (FM_PI / 180.0f);
        CHECK(fabsf(fm_sinf(a) - sinf(a)) < 1e-4f);
        CHECK(fabsf(fm_cosf(a) - cosf(a)) < 1e-4f);
    }
    for (int i = -60; i <= 60; i += 5) {
        float a = (float)i * (FM_PI / 180.0f);
        CHECK(fabsf(fm_tanf(a) - tanf(a)) < 5e-4f);
    }
    for (int i = -100; i <= 100; i += 5) {
        float x = (float)i / 100.0f;
        CHECK(fabsf(fm_asinf(x) - asinf(x)) < 5e-4f);
    }
    for (int iy = -10; iy <= 10; iy += 3) {
        for (int ix = -10; ix <= 10; ix += 3) {
            if (ix == 0 && iy == 0) continue;
            float d = fm_wrap_pi(fm_atan2f((float)iy, (float)ix) - atan2f((float)iy, (float)ix));
            CHECK(fabsf(d) < 5e-4f);
        }
    }
    CHECK(fabsf(fm_sqrtf(0.0f)) < 1e-6f);
    CHECK(fabsf(fm_sqrtf(144.0f) - 12.0f) < 1e-5f);
}

static void test_invalid_angles(void)
{
    const float bad[] = {NAN, INFINITY, -INFINITY, 0x1p40f, -0x1p40f};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
        CHECK(fabsf(fm_wrap_pi(bad[i])) <= FM_PI);
}

static void test_large_finite_angles(void)
{
    // The turn count fits in int32_t, but a float loses the remainder.
    const float angles[] = {1.0e9f, -1.0e9f, 0x1.0ae7d6p33f, -0x1.0ae7d6p33f};
    for (size_t i = 0; i < sizeof(angles) / sizeof(angles[0]); ++i) {
        float a = angles[i];
        CHECK(fabsf(fm_wrap_pi(a)) <= FM_PI);
        CHECK(fabsf(fm_sinf(a) - sinf(a)) < 1e-4f);
        CHECK(fabsf(fm_cosf(a) - cosf(a)) < 1e-4f);
    }
}

static void test_invalid_vehicle_samples(void)
{
    GameFlightState st;
    game_flight_init(&st);
    st.flight.enabled = true;
    CavePadSample pad = {.connected = 1, .lx = 128, .ly = 255};
    GameVehicleSnapshot veh = {.valid = true, .ptr = 1, .handle = 1,
                               .basis = flight_basis(&st.car)};
    // A bad first sample must not seed the next frame's attitude or position.
    veh.basis.up.x = NAN;
    GameFlightCommand cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, FLIGHT_DT, 0);
    CHECK(!cmd.apply_flags && !st.has_prev_pos && isfinite(st.car.bank));
    veh.basis = flight_basis(&st.car);
    game_flight_tick(&st, &pad, true, &veh, NULL, 0, FLIGHT_DT, 1);
    veh.y = 0.6f;
    cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, FLIGHT_DT, 2);
    CHECK(cmd.apply_flags & CAVE_APPLY_XFORM);
    for (int i = 0; i < 12; ++i) CHECK(isfinite(cmd.xform[i]));

    st.car.on_wheels = false;
    const float bad[] = {NAN, INFINITY, -INFINITY};
    for (int i = 0; i < 3; ++i) {
        for (int axis = 0; axis < 4; ++axis) {
            GameVehicleSnapshot sample = veh;
            GameFlightState trial = st;
            sample.y += 0.5f;
            float *fields[] = {&sample.basis.forward.y, &sample.basis.right.x,
                               &sample.basis.up.z, &sample.z};
            *fields[axis] = bad[i];
            cmd = game_flight_tick(&trial, &pad, true, &sample, NULL, 0, FLIGHT_DT, 3);
            CHECK(!cmd.apply_flags && !(cmd.pad_block_mask & FLIGHT_PAD_MASK_LSTICK));
            CHECK(!trial.has_cmd_vel && !trial.has_prev_pos);
        }
    }
}

static void test_disable_before_landing(void)
{
    GameFlightState st;
    game_flight_init(&st);
    CavePadSample pad = {.connected = 1, .lx = 255, .ly = 128};
    GameVehicleSnapshot veh = {.valid = true, .ptr = 1, .handle = 1,
                               .basis = flight_basis(&st.car)};
    game_flight_tick(&st, &pad, true, &veh, NULL, 0, FLIGHT_DT, 0);
    st.flight.enabled = st.cruise_active = st.contact_pending = st.was_descending = true;
    st.flight.phase = FLYING;
    st.car.on_wheels = false;
    st.has_cmd_vel = st.has_prev_cmd_vel = true;
    st.air_frames = 5;
    st.prev_z_nudge = 0.08f;
    // Switch off mid-descent, touch down without wheel telemetry, then re-enable.
    for (int i = 0; i < 8; ++i) {
        pad.buttons = i == 0 || i == 3 ? GAME_PAD_L1 | GAME_PAD_R1 | GAME_PAD_UP : 0;
        veh.y += 0.5f;
        GameFlightCommand cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, FLIGHT_DT, i + 1);
        CHECK(st.flight.phase == (i < 3 ? OFF : GROUND));
        CHECK(st.car.on_wheels && !st.cruise_active && !st.air_frames);
        CHECK(!st.has_cmd_vel && !st.has_prev_cmd_vel && !st.prev_z_nudge);
        CHECK(!st.contact_pending && !st.was_descending);
        CHECK(!cmd.apply_flags && !(cmd.pad_block_mask & FLIGHT_PAD_MASK_LSTICK));
    }
}

static void test_sample_timing(void)
{
    GameFlightState st;
    game_flight_init(&st);
    st.npc_float = true;
    CavePadSample pad = {.connected = 1, .lx = 128, .ly = 128};
    GameVehicleSnapshot veh = {.valid = true, .ptr = 1, .handle = 1,
                               .basis = flight_basis(&st.car)};
    GameNpcVehicle npc = {.ptr = 2, .handle = 2, .dist_sq = 1};
    game_flight_tick(&st, &pad, true, &veh, NULL, 0, FLIGHT_DT, 0);
    veh.y = 2.0f;
    game_flight_tick(&st, &pad, true, &veh, &npc, 1, 0.1f, 100000);
    CHECK(fabsf(st.forward_mps - 0.55f * 20.0f) < 0.01f); // Ground smoothing, 100 ms frame.
    veh.y += 0.04f;
    game_flight_tick(&st, &pad, true, &veh, &npc, 1, 0.002f, 102000);
    CHECK(fabsf(st.forward_mps - (0.45f * 11.0f + 0.55f * 20.0f)) < 0.01f);
    const float bad[] = {NAN, INFINITY, -INFINITY, 0.0f, -1.0f};
    npc.dist_sq = 100;
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        veh.y += 0.3f;
        GameFlightCommand cmd = game_flight_tick(&st, &pad, true, &veh, &npc, 1, bad[i], 120000 + i);
        CHECK(cmd.npc_count == 1 && isfinite(st.forward_mps));
        CHECK(isfinite(cmd.npcs[0].vx) && isfinite(cmd.npcs[0].vy) && isfinite(cmd.npcs[0].vz));
    }
}

static void test_npc_float_expiry(void)
{
    for (int disabled = 0; disabled <= 1; ++disabled) {
        GameFlightState st;
        game_flight_init(&st);
        st.npc_float = true;
        CavePadSample pad = {.connected = 1, .lx = 128, .ly = 128};
        GameVehicleSnapshot veh = {.valid = true, .ptr = 1, .handle = 1,
                                   .basis = flight_basis(&st.car)};
        GameNpcVehicle npc = {.ptr = 2, .handle = 2, .dist_sq = 1};
        game_flight_tick(&st, &pad, true, &veh, &npc, 1, FLIGHT_DT, 0);
        veh.y = 0.5f;
        game_flight_tick(&st, &pad, true, &veh, &npc, 1, FLIGHT_DT, 1);
        CHECK(st.npc_floating_count == 1);
        st.npc_float = !disabled;
        game_flight_tick(&st, &pad, true, &veh, disabled ? &npc : NULL, disabled, FLIGHT_DT, 2);
        CHECK(!st.npc_floating_count && !st.npc_floaters[0].ticks_left);
        st.npc_float = true;
        npc.dist_sq = 100;
        GameFlightCommand cmd = game_flight_tick(&st, &pad, true, &veh, &npc, 1, FLIGHT_DT, 3);
        CHECK(!cmd.npc_count && !(cmd.apply_flags & CAVE_APPLY_NPCS));
    }
}

static void test_paused_chords(void)
{
    const uint32_t keys[] = {GAME_PAD_UP, GAME_PAD_DOWN, GAME_PAD_LEFT, GAME_PAD_RIGHT};
    for (int i = 0; i < 4; ++i) {
        GameFlightState st;
        game_flight_init(&st);
        CavePadSample pad = {.connected = 1, .buttons = GAME_PAD_L1 | GAME_PAD_R1 | keys[i]};
        st.block_until_release = keys[i];
        GameFlightCommand cmd = game_flight_tick(&st, &pad, false, NULL, NULL, 0, FLIGHT_DT, 0);
        CHECK(!cmd.pad_block_mask && !st.block_until_release && !cmd.apply_flags);
        cmd = game_flight_tick(&st, &pad, true, NULL, NULL, 0, FLIGHT_DT, 1);
        CHECK(!cmd.pad_block_mask && !st.flight.enabled && st.soft_landing && !st.npc_float);
        CHECK(!st.toggle_seq && !st.http_toggle_seq && !st.soft_landing_seq && !st.npc_float_seq);
    }
}

static void test_basis_roundtrip(void)
{
    const float headings[] = {-2.7f, -1.1f, 0.0f, 0.8f, 2.9f};
    const float pitches[]  = {-0.6f, -0.2f, 0.0f, 0.3f, 0.7f};
    const float banks[]    = {-0.9f, -0.3f, 0.0f, 0.4f, 0.85f};
    for (size_t ih = 0; ih < 5; ++ih) {
        for (size_t ip = 0; ip < 5; ++ip) {
            for (size_t ib = 0; ib < 5; ++ib) {
                CarState c = {.heading = headings[ih], .pitch = pitches[ip], .bank = banks[ib]};
                Basis b = flight_basis(&c);
                float h = 0, p = 0, bk = 0;
                flight_angles_from_basis(b, 0.0f, &h, &p, &bk);
                CHECK(fabsf(fm_wrap_pi(h - c.heading)) < 2e-3f);
                CHECK(fabsf(p - c.pitch) < 2e-3f);
                CHECK(fabsf(fm_wrap_pi(bk - c.bank)) < 2e-3f);

                float m[12];
                flight_basis_to_matrix(b, m);
                CHECK(fabsf(m[0] - b.right.x) < 1e-6f);
                CHECK(fabsf(m[4] - b.forward.x) < 1e-6f);
                CHECK(fabsf(m[10] - b.up.z) < 1e-6f);
            }
        }
    }
}

static void test_simulated_gta6_flight_lifecycle(void)
{
    GameFlightState st;
    game_flight_init(&st);

    // Simulated GTA VI car: starts on flat ground (z = 10.0), heading +Y, 0 m/s.
    float px = 0.0f, py = 0.0f, pz = 10.0f;
    float vx = 0.0f, vy = 26.0f, vz = 0.0f; // driving fast on freeway (93.6 km/h)
    CarState sim_orient = {.heading = 0.0f, .pitch = 0.0f, .bank = 0.0f};
    Basis basis = flight_basis(&sim_orient);

    uint64_t now_us = 1000000u;
    const float dt = FLIGHT_DT;

    // 1. Toggle flight ON via L1 + R1 + Up, verify UP is masked from GTA VI.
    CavePadSample pad = {
        .buttons = GAME_PAD_L1 | GAME_PAD_R1 | GAME_PAD_UP,
        .lx = 128, .ly = 128, .rx = 128, .ry = 128, .l2 = 0, .r2 = 255, .connected = 1
    };
    GameVehicleSnapshot veh = {
        .ptr = 0x200010000ULL, .handle = 0x00040012u,
        .x = px, .y = py, .z = pz, .basis = basis, .valid = true
    };
    GameFlightCommand cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
    CHECK(st.flight.enabled);
    CHECK(st.toggle_seq == 1u);
    CHECK((cmd.pad_block_mask & GAME_PAD_UP) != 0u);
    CHECK(cmd.apply_flags == 0u); // stick centered on ground -> zero interference!

    // 2. Release chord, drive fast with neutral stick: still zero interference on wheels.
    pad.buttons = 0;
    for (int i = 0; i < 10; ++i) {
        now_us += 16667u;
        px += vx * dt; py += vy * dt;
        veh.x = px; veh.y = py; veh.z = pz; veh.basis = basis;
        cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        CHECK(st.flight.phase == GROUND);
        CHECK(st.car.on_wheels);
        CHECK(cmd.apply_flags == 0u);
    }

    // 3. Pull back on left stick (ly = 255) with full R2 throttle -> ROTATE -> FLYING!
    pad.ly = 255;
    pad.r2 = 255;
    float max_alt = pz;
    bool saw_rotate = false, saw_flying = false;
    uint64_t liftoff_us = 0;
    bool saw_takeoff_filter = false;
    for (int i = 0; i < 240; ++i) {
        now_us += 16667u;
        // Simulate GTA VI physics step: gravity + ground plane at z = 10.0.
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pz < 10.0f) { pz = 10.0f; if (vz < 0.0f) vz = 0.0f; }

        veh.x = px; veh.y = py; veh.z = pz; veh.basis = basis;
        cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        if (st.flight.phase == ROTATE) saw_rotate = true;
        if (st.flight.phase == FLYING) saw_flying = true;
        if (!st.car.on_wheels && !liftoff_us)
            liftoff_us = now_us;
        if (cmd.apply_flags & CAVE_TAKEOFF_REACTION) {
            CHECK(cmd.apply_flags & CAVE_QUIET_PASSENGERS);
            CHECK(liftoff_us && now_us - liftoff_us < 3000000u);
            saw_takeoff_filter = true;
        }
        if (cmd.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){cmd.xform[0], cmd.xform[1], cmd.xform[2]};
            basis.forward = (Vec3){cmd.xform[4], cmd.xform[5], cmd.xform[6]};
            basis.up      = (Vec3){cmd.xform[8], cmd.xform[9], cmd.xform[10]};
            pz += cmd.z_nudge;
        }
        if (cmd.apply_flags & CAVE_APPLY_VEL) {
            vx = cmd.vel[0]; vy = cmd.vel[1]; vz = cmd.vel[2];
        }
        if (pz > max_alt) max_alt = pz;
    }
    CHECK(saw_rotate);
    CHECK(saw_flying);
    CHECK(saw_takeoff_filter && now_us - liftoff_us >= 3000000u);
    CHECK((cmd.apply_flags & CAVE_QUIET_PASSENGERS) && !(cmd.apply_flags & CAVE_TAKEOFF_REACTION));
    CHECK(!st.car.on_wheels);
    CHECK(max_alt > 25.0f);

    // 4. Bank right (lx = 240, ly = 140) and verify crisp coordinated right turn.
    float heading_before = st.car.heading;
    pad.lx = 240; pad.ly = 140;
    for (int i = 0; i < 60; ++i) {
        now_us += 16667u;
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pz < 10.0f) { pz = 10.0f; if (vz < 0.0f) vz = 0.0f; }
        veh.x = px; veh.y = py; veh.z = pz; veh.basis = basis;
        cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        CHECK((cmd.pad_block_mask & FLIGHT_PAD_MASK_LSTICK) != 0u);
        if (cmd.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){cmd.xform[0], cmd.xform[1], cmd.xform[2]};
            basis.forward = (Vec3){cmd.xform[4], cmd.xform[5], cmd.xform[6]};
            basis.up      = (Vec3){cmd.xform[8], cmd.xform[9], cmd.xform[10]};
        }
        if (cmd.apply_flags & CAVE_APPLY_VEL) {
            vx = cmd.vel[0]; vy = cmd.vel[1]; vz = cmd.vel[2];
        }
    }
    CHECK(st.car.bank > 0.38f);
    CHECK(fm_wrap_pi(st.car.heading - heading_before) > 0.60f);

    // 5. Release stick & throttle -> GLIDE down to touchdown + soft-landing repair!
    pad.lx = 128; pad.ly = 128; pad.r2 = 0; pad.l2 = 0;
    bool landed = false, repaired_in_air = false;
    float impact_vz = 0.0f;
    for (int i = 0; i < 5400 && !landed; ++i) {
        now_us += 16667u;
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pz < 10.0f) {
            impact_vz = fminf(impact_vz, vz);
            pz = 10.0f;
            vz = 0.0f;
        }
        veh.x = px; veh.y = py; veh.z = pz; veh.basis = basis;
        cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        if ((cmd.apply_flags & CAVE_APPLY_REPAIR) && pz > 10.0f)
            repaired_in_air = true;
        if (cmd.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){cmd.xform[0], cmd.xform[1], cmd.xform[2]};
            basis.forward = (Vec3){cmd.xform[4], cmd.xform[5], cmd.xform[6]};
            basis.up      = (Vec3){cmd.xform[8], cmd.xform[9], cmd.xform[10]};
        }
        if (cmd.apply_flags & CAVE_APPLY_VEL) {
            vx = cmd.vel[0]; vy = cmd.vel[1]; vz = cmd.vel[2];
        }
        if (st.car.on_wheels)
            landed = true;
    }
    CHECK(landed);
    CHECK(pz == 10.0f);
    CHECK(impact_vz < 0.0f && impact_vz > -2.0f);
    CHECK(repaired_in_air);
    CHECK(cmd.apply_flags & CAVE_APPLY_REPAIR);
    GameFlightState disabled = st;
    disabled.soft_landing = false;
    cmd = game_flight_tick(&disabled, &pad, true, &veh, NULL, 0, dt, now_us + 100000u);
    CHECK(cmd.apply_flags == 0);
    GameFlightState switched = st;
    GameVehicleSnapshot other = veh;
    other.handle++;
    cmd = game_flight_tick(&switched, &pad, true, &other, NULL, 0, dt, now_us + 100000u);
    CHECK(cmd.apply_flags == 0);
    for (unsigned i = 1; i <= 10; ++i) {
        now_us += 100000u;
        cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        CHECK(cmd.apply_flags == (i < 10 ? CAVE_APPLY_REPAIR : 0u));
    }

    // 6. Test bumped NPC cars float toggle (L1 + R1 + Right).
    pad.buttons = GAME_PAD_L1 | GAME_PAD_R1 | GAME_PAD_RIGHT;
    pad.r2 = 255;
    GameNpcVehicle npc = {
        .ptr = 0x200020000ULL, .handle = 0x00040099u,
        .x = px + 2.0f, .y = py + 2.0f, .z = pz, .dist_sq = 8.0f
    };
    now_us += 16667u;
    px += basis.forward.x * 0.4f;
    py += basis.forward.y * 0.4f;
    veh.x = px; veh.y = py; veh.z = pz; veh.basis = basis;
    cmd = game_flight_tick(&st, &pad, true, &veh, &npc, 1, dt, now_us);
    CHECK(st.npc_float);
    CHECK(st.npc_float_seq == 1u);
    CHECK((cmd.apply_flags & CAVE_APPLY_NPCS) != 0u);
    CHECK(cmd.npc_count == 1u);
    CHECK(cmd.npcs[0].handle == npc.handle);
    CHECK(cmd.npcs[0].vz > 1.0f);

    // 7. Offline safety lock immediately suppresses all physics writes.
    st.offline_ok = false;
    pad.buttons = 0;
    now_us += 16667u;
    cmd = game_flight_tick(&st, &pad, true, &veh, &npc, 1, dt, now_us);
    CHECK(cmd.apply_flags == 0u);
}

static void test_ps5_30fps_async_takeoff_and_steering(void)
{
    GameFlightState st;
    game_flight_init(&st);
    st.async_pipeline = true;
    st.flight.enabled = true;

    const float dt = 1.0f / 30.0f;
    const uint64_t dt_us = 33333u;
    uint64_t now_us = 1000000u;

    // Start at moderate city speed (16 m/s = 58 km/h) on a slight downhill grade (vz = -1.0 m/s).
    float px = 0.0f, py = 0.0f, pz = 20.0f;
    float vx = 0.0f, vy = 16.0f, vz = -1.0f;
    float ground_z = 20.0f;
    CarState sim_orient = {.heading = 0.0f, .pitch = 0.0f, .bank = 0.0f};
    Basis basis = flight_basis(&sim_orient);

    CavePadSample pad = {.lx = 128, .ly = 128, .rx = 128, .ry = 128, .l2 = 0, .r2 = 255, .connected = 1};
    GameFlightCommand pending = {0};

    // Prime ground velocity for 5 frames on the downhill road, then simulate a 4-frame
    // hill/wave drop (-3.5 m/s) with neutral stick: must NOT falsely launch into flight.
    for (int i = 0; i < 9; ++i) {
        now_us += dt_us;
        float drop = (i >= 5) ? 3.5f : 1.0f;
        ground_z -= drop * dt;
        px += vx * dt; py += vy * dt; pz = ground_z;
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        CHECK(st.car.on_wheels);
        CHECK(pending.apply_flags == 0u);
        CHECK((pending.pad_block_mask & FLIGHT_PAD_MASK_LSTICK) == 0u);
    }

    // 1. Pull back on left stick: must lift off smoothly in < 0.4s even against stiff suspension.
    pad.ly = 255;
    int takeoff_frame = -1;
    for (int i = 0; i < 50; ++i) {
        now_us += dt_us;
        // GTA VI 30fps physics step from previous frame (gravity + stiff wheel suspension near ground).
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pz < ground_z) {
            pz = ground_z;
            if (vz < 0.0f) vz = 0.0f;
            float h, p, b;
            flight_angles_from_basis(basis, 0.0f, &h, &p, &b);
            CarState flat = {.heading = h, .pitch = p * 0.25f, .bank = b * 0.25f};
            basis = flight_basis(&flat);
        }

        // Apply previous frame's command at the start of PadReadStateHook (real PS5 1-frame IPC delay).
        if (pending.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){pending.xform[0], pending.xform[1], pending.xform[2]};
            basis.forward = (Vec3){pending.xform[4], pending.xform[5], pending.xform[6]};
            basis.up      = (Vec3){pending.xform[8], pending.xform[9], pending.xform[10]};
            pz += pending.z_nudge;
        }
        if (pending.apply_flags & CAVE_APPLY_VEL) {
            vx = pending.vel[0]; vy = pending.vel[1]; vz = pending.vel[2];
        }

        // Snapshot right after applying pending command (matching game_cave.c).
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);

        if (!st.car.on_wheels && takeoff_frame < 0)
            takeoff_frame = i;
    }
    CHECK(takeoff_frame >= 0 && takeoff_frame < 12);
    CHECK(!st.car.on_wheels);
    CHECK(pz > ground_z + 6.0f);
    CHECK((pending.pad_block_mask & FLIGHT_PAD_MASK_LSTICK) != 0u);

    // 2. Center stick + hold R2: must cruise smoothly with zero 15 Hz vertical oscillation.
    pad.ly = 128;
    float prev_vz = vz;
    int sign_flips = 0;
    float prev_dvz = 0.0f;
    for (int i = 0; i < 30; ++i) {
        now_us += dt_us;
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pending.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){pending.xform[0], pending.xform[1], pending.xform[2]};
            basis.forward = (Vec3){pending.xform[4], pending.xform[5], pending.xform[6]};
            basis.up      = (Vec3){pending.xform[8], pending.xform[9], pending.xform[10]};
        }
        if (pending.apply_flags & CAVE_APPLY_VEL) {
            vx = pending.vel[0]; vy = pending.vel[1]; vz = pending.vel[2];
        }
        float dvz = vz - prev_vz;
        if (i > 4 && fabsf(dvz) > 0.15f && fabsf(prev_dvz) > 0.15f && dvz * prev_dvz < 0.0f)
            sign_flips++;
        prev_dvz = dvz;
        prev_vz = vz;

        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
    }
    CHECK(sign_flips == 0);

    // 3. Full right stick for 1.0s (30 frames): must carve > 70 deg right with tight velocity tracking.
    float h0 = st.car.heading;
    float alt0 = pz;
    pad.lx = 255;
    for (int i = 0; i < 30; ++i) {
        now_us += dt_us;
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pending.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){pending.xform[0], pending.xform[1], pending.xform[2]};
            basis.forward = (Vec3){pending.xform[4], pending.xform[5], pending.xform[6]};
            basis.up      = (Vec3){pending.xform[8], pending.xform[9], pending.xform[10]};
        }
        if (pending.apply_flags & CAVE_APPLY_VEL) {
            vx = pending.vel[0]; vy = pending.vel[1]; vz = pending.vel[2];
        }
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
    }
    float turned = fm_wrap_pi(st.car.heading - h0);
    float sh = sinf(st.car.heading), ch = cosf(st.car.heading);
    float hfwd = vx * sh + vy * ch;
    float hslip = fabsf(vx * ch - vy * sh);
    CHECK(turned > 0.85f);
    CHECK(hfwd > 18.0f);
    CHECK(hslip < hfwd * 0.25f); // tight carving, minimal sideways crabbing
    CHECK(pz > alt0 - 4.0f);     // banked turn holds altitude cleanly
}

static void test_pause_radio_and_non_ufo_landing(void)
{
    GameFlightState st;
    game_flight_init(&st);
    st.async_pipeline = true;
    st.flight.enabled = true;

    const float dt = 1.0f / 30.0f;
    const uint64_t dt_us = 33333u;
    uint64_t now_us = 1000000u;

    // Flying level at 120 m altitude, 34 m/s forward (+Y).
    float px = 0.0f, py = 0.0f, pz = 120.0f;
    float vx = 0.0f, vy = 34.0f, vz = 0.0f;
    CarState so = {0};
    Basis basis = flight_basis(&so);
    CavePadSample pad = {.lx = 128, .ly = 128, .rx = 128, .ry = 128, .l2 = 0, .r2 = 255, .connected = 1};
    GameFlightCommand pending = {0};

    // Establish airborne cruise for 10 frames.
    st.tracked_veh_ptr = 1;
    st.tracked_veh_handle = 1;
    st.car.on_wheels = false;
    for (int i = 0; i < 10; ++i) {
        now_us += dt_us;
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pending.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){pending.xform[0], pending.xform[1], pending.xform[2]};
            basis.forward = (Vec3){pending.xform[4], pending.xform[5], pending.xform[6]};
            basis.up      = (Vec3){pending.xform[8], pending.xform[9], pending.xform[10]};
        }
        if (pending.apply_flags & CAVE_APPLY_VEL) { vx = pending.vel[0]; vy = pending.vel[1]; vz = pending.vel[2]; }
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
    }
    CHECK(!st.car.on_wheels);
    float alt_before_pause = pz;

    // 1. Pause menu (in_gameplay == false, veh invalid) for 30 frames, then unpause.
    for (int i = 0; i < 30; ++i) {
        now_us += dt_us;
        GameVehicleSnapshot empty = {0};
        pending = game_flight_tick(&st, &pad, false, &empty, NULL, 0, dt, now_us);
        CHECK(pending.apply_flags == 0u);
        CHECK(pending.pad_block_mask == 0u);
        CHECK(!st.car.on_wheels); // MUST stay airborne across pause!
    }
    // Resume for 15 frames: must stay airborne and hold altitude cleanly.
    for (int i = 0; i < 15; ++i) {
        now_us += dt_us;
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pending.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){pending.xform[0], pending.xform[1], pending.xform[2]};
            basis.forward = (Vec3){pending.xform[4], pending.xform[5], pending.xform[6]};
            basis.up      = (Vec3){pending.xform[8], pending.xform[9], pending.xform[10]};
        }
        if (pending.apply_flags & CAVE_APPLY_VEL) { vx = pending.vel[0]; vy = pending.vel[1]; vz = pending.vel[2]; }
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        CHECK(!st.car.on_wheels);
    }
    CHECK(pz > alt_before_pause - 2.0f);
    CHECK(vy > 28.0f);

    // 2. Frozen-physics pause while GameStateFlags stays free-roam for 30 frames.
    float alt_before_freeze = pz;
    for (int i = 0; i < 30; ++i) {
        if (i == 10) pad.buttons = GAME_PAD_L1 | GAME_PAD_R1 | GAME_PAD_UP;
        now_us += dt_us;
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        CHECK(pending.apply_flags == 0u);
        CHECK(st.flight.enabled && !st.car.on_wheels);
        if (i >= 10) CHECK(st.physics_paused && !pending.pad_block_mask);
    }
    pad.buttons = 0;
    for (int i = 0; i < 15; ++i) {
        now_us += dt_us;
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pending.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){pending.xform[0], pending.xform[1], pending.xform[2]};
            basis.forward = (Vec3){pending.xform[4], pending.xform[5], pending.xform[6]};
            basis.up      = (Vec3){pending.xform[8], pending.xform[9], pending.xform[10]};
        }
        if (pending.apply_flags & CAVE_APPLY_VEL) { vx = pending.vel[0]; vy = pending.vel[1]; vz = pending.vel[2]; }
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        CHECK(!st.car.on_wheels);
    }
    CHECK(pz > alt_before_freeze - 2.0f);
    CHECK(vy > 28.0f);

    // 3. Radio wheel slow-motion (0.15x game time) + D-Pad Left held + stick deflected down + R2 released.
    float alt_before_radio = pz;
    pad.buttons = GAME_PAD_LEFT;
    pad.ly = 0; // stick pushed up while picking station -> must NOT dive!
    pad.r2 = 0;
    const float slow_scale = 0.15f;
    for (int i = 0; i < 30; ++i) {
        now_us += dt_us;
        vz -= FLIGHT_GRAVITY * (dt * slow_scale);
        px += vx * (dt * slow_scale); py += vy * (dt * slow_scale); pz += vz * (dt * slow_scale);
        if (pending.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){pending.xform[0], pending.xform[1], pending.xform[2]};
            basis.forward = (Vec3){pending.xform[4], pending.xform[5], pending.xform[6]};
            basis.up      = (Vec3){pending.xform[8], pending.xform[9], pending.xform[10]};
        }
        if (pending.apply_flags & CAVE_APPLY_VEL) { vx = pending.vel[0]; vy = pending.vel[1]; vz = pending.vel[2]; }
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        CHECK(!st.car.on_wheels);
        CHECK((pending.pad_block_mask & FLIGHT_PAD_MASK_LSTICK) == 0u);
    }
    // Release radio wheel back to 1.0x speed: airspeed & altitude must be fully preserved!
    pad.buttons = 0;
    pad.ly = 128;
    pad.r2 = 255;
    for (int i = 0; i < 15; ++i) {
        now_us += dt_us;
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pending.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){pending.xform[0], pending.xform[1], pending.xform[2]};
            basis.forward = (Vec3){pending.xform[4], pending.xform[5], pending.xform[6]};
            basis.up      = (Vec3){pending.xform[8], pending.xform[9], pending.xform[10]};
        }
        if (pending.apply_flags & CAVE_APPLY_VEL) { vx = pending.vel[0]; vy = pending.vel[1]; vz = pending.vel[2]; }
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        CHECK(!st.car.on_wheels);
    }
    CHECK(vy > 25.0f);
    CHECK(pz > alt_before_radio - 3.0f);

    // 4. Fully stopped in mid-air (0 m/s forward): must drop with real gravity, NOT hover like a UFO.
    vx = 0.0f; vy = 0.0f; vz = 0.0f;
    st.car.velocity = (Vec3){0.0f, 0.0f, 0.0f};
    st.has_cmd_vel = false;
    st.has_prev_cmd_vel = false;
    pad.r2 = 0;
    pad.l2 = 0;
    float min_vz = 0.0f;
    for (int i = 0; i < 30; ++i) {
        now_us += dt_us;
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pending.apply_flags & CAVE_APPLY_VEL) { vx = pending.vel[0]; vy = pending.vel[1]; vz = pending.vel[2]; }
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        if (vz < min_vz) min_vz = vz;
    }
    CHECK(min_vz < -4.5f); // real gravity drop, no -1.5 m/s UFO hover!

    // 5. Airborne Cruise Control: L3 engages, holds speed & altitude hands-off, L2 cancels.
    vx = 0.0f; vy = 34.0f; vz = 0.0f;
    pz = 140.0f;
    st.car.velocity = (Vec3){0.0f, 34.0f, 0.0f};
    st.forward_mps = 34.0f;
    st.has_prev_pos = false;
    st.has_cmd_vel = false;
    st.has_prev_cmd_vel = false;
    pending = (GameFlightCommand){0};
    pad.buttons = GAME_PAD_L3;
    pad.r2 = 0; pad.l2 = 0; pad.lx = 128; pad.ly = 128;
    for (int i = 0; i < 45; ++i) {
        if (i == 1) pad.buttons = 0;
        now_us += dt_us;
        vz -= FLIGHT_GRAVITY * dt;
        px += vx * dt; py += vy * dt; pz += vz * dt;
        if (pending.apply_flags & CAVE_APPLY_XFORM) {
            basis.right   = (Vec3){pending.xform[0], pending.xform[1], pending.xform[2]};
            basis.forward = (Vec3){pending.xform[4], pending.xform[5], pending.xform[6]};
            basis.up      = (Vec3){pending.xform[8], pending.xform[9], pending.xform[10]};
        }
        if (pending.apply_flags & CAVE_APPLY_VEL) { vx = pending.vel[0]; vy = pending.vel[1]; vz = pending.vel[2]; }
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        if (i == 0) CHECK((pending.pad_block_mask & GAME_PAD_L3) != 0u);
    }
    CHECK(st.cruise_active);
    CHECK(vy > 30.0f && vy < 38.0f);
    CHECK(fabsf(pz - 140.0f) < 3.0f);
    // Tap L2 brake -> must immediately disengage Cruise Control.
    pad.l2 = 120;
    now_us += dt_us;
    {
        GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .x = px, .y = py + vy * dt, .z = pz, .basis = basis, .valid = true};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
    }
    CHECK(!st.cruise_active);
}

// Gravity, flat road and one frame of command latency. Only the simulated
// world knows road height. The controller must infer it from motion.
static void check_approach(int hz, float height, int r2, int l2, int lx, int ly,
                           bool soft, bool jitter)
{
    GameFlightState st;
    game_flight_init(&st);
    st.flight.enabled = true;
    st.async_pipeline = true;
    st.soft_landing = soft;
    st.tracked_veh_ptr = st.tracked_veh_handle = 1;
    st.car.on_wheels = false;
    st.has_prev_pos = true;
    st.prev_z = height;
    st.prev_x = -2500.0f; // Run approaches inside VCIA.
    st.prev_y = -800.0f;
    Vec3 vel = {0, 26, -1};
    st.car.velocity = vel;
    GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .valid = true, .x = st.prev_x, .y = st.prev_y, .z = height,
                               .basis = flight_basis(&st.car)};
    CavePadSample pad = {.connected = 1, .lx = lx, .ly = ly, .r2 = r2, .l2 = l2};
    GameFlightCommand pending = {0};
    uint64_t now_us = 1000000u;
    int hit = -1;
    for (int i = 0; i < hz * 30; ++i) {
        float dt = (jitter ? 1.0f + 0.12f * sinf(i * 1.62f) : 1.0f) / hz;
        now_us += (uint64_t)(dt * 1000000.0f);
        vel.z -= FLIGHT_GRAVITY * dt;
        veh.x += vel.x * dt;
        veh.y += vel.y * dt;
        veh.z += vel.z * dt;
        if (veh.z <= 0.0f) {
            if (hit < 0) {
                hit = i;
                if (l2 == 255 && soft) {
                    CHECK(vel.z > -2.6f);
                    CHECK(fabsf(veh.basis.forward.z) < 0.03f);
                }
            }
            veh.z = 0.0f;
            vel.z = 0.0f;
        }
        if (pending.apply_flags & CAVE_APPLY_XFORM) {
            const float *m = pending.xform;
            veh.basis.right = (Vec3){m[0], m[1], m[2]};
            veh.basis.forward = (Vec3){m[4], m[5], m[6]};
            veh.basis.up = (Vec3){m[8], m[9], m[10]};
        }
        if (pending.apply_flags & CAVE_APPLY_VEL)
            vel = (Vec3){pending.vel[0], pending.vel[1], pending.vel[2]};
        pending = game_flight_tick(&st, &pad, true, &veh, NULL, 0, dt, now_us);
        CHECK(pending.z_nudge == 0.0f);
        if (hit < 0)
            CHECK(!st.car.on_wheels);
        if (st.contact_pending || st.car.on_wheels)
            CHECK(!(pending.apply_flags & (CAVE_AIRPORT_FLYOVER | CAVE_QUIET_PASSENGERS)));
        if (st.car.on_wheels) {
            CHECK(st.flight.phase == GROUND);
            CHECK(!(pending.pad_block_mask & FLIGHT_PAD_MASK_LSTICK));
            CHECK(!(pending.apply_flags & CAVE_APPLY_XFORM));
            CHECK(soft ? pending.apply_flags == (CAVE_APPLY_VEL | CAVE_APPLY_REPAIR)
                       : pending.apply_flags == 0u);
            CHECK(pending.vel[2] == 0.0f);
            return;
        }
        CHECK(hit < 0 || i - hit < 2);
    }
    CHECK(0 && "approach timed out");
}

// Unlike the flat-road replay, suspension can compress and throw the
// chassis upward. Apply each queued command one frame after it was sent.
static void check_suspension(int hz, float speed, int r2, int l2, int lx, int ly, float road)
{
    GameFlightState st;
    game_flight_init(&st);
    st.flight.enabled = true;
    st.async_pipeline = true;
    st.tracked_veh_ptr = st.tracked_veh_handle = 1;
    st.has_prev_pos = true;
    st.prev_z = road + 16.0f;
    st.car.on_wheels = false;
    st.car.velocity = (Vec3){0, speed, -2};
    Vec3 v = st.car.velocity;
    GameVehicleSnapshot car = {.ptr = 1, .handle = 1, .valid = true, .z = st.prev_z,
                               .basis = flight_basis(&st.car)};
    CavePadSample pad = {.connected = 1, .ly = ly, .lx = lx, .r2 = r2, .l2 = l2};
    GameFlightCommand pending = {0};
    int hit = -1;
    float dt = 1.0f / hz;
    for (int i = 0; i < 24 * hz; ++i) {
        v.z -= FLIGHT_GRAVITY * dt;
        car.x += v.x * dt;
        car.y += v.y * dt;
        car.z += v.z * dt;
        float dz = car.z - road;
        bool sampled = (pending.apply_flags & CAVE_CHECK_LANDING) != 0;
        car.wheel_contact = sampled && dz <= 0;
        car.clearance_m = sampled && dz > 0 ? dz + 0.75f : 0;
        if (dz <= 0 && hit < 0) {
            hit = i;
            CHECK(car.wheel_contact);
            if (ly == 0)
                CHECK(hit < 7 * hz);
            CHECK(v.z > -1.0f);
            CHECK(fabsf(car.basis.forward.z) < 0.03f);
            CHECK(fabsf(car.basis.right.z) < 0.03f);
        }
        uint32_t flags = flight_contact_flags(pending.apply_flags, car.wheel_contact);
        if (flags & CAVE_APPLY_XFORM) {
            const float *m = pending.xform;
            car.basis.right = (Vec3){m[0], m[1], m[2]};
            car.basis.forward = (Vec3){m[4], m[5], m[6]};
            car.basis.up = (Vec3){m[8], m[9], m[10]};
        }
        if (flags & CAVE_APPLY_VEL)
            v = (Vec3){pending.vel[0], pending.vel[1], pending.vel[2]};
        if (dz <= 0)
            v.z += (FLIGHT_GRAVITY - 200.0f * dz - 9.0f * v.z) * dt;
        pending = game_flight_tick(&st, &pad, true, &car, NULL, 0, dt, 1000000 + i * 1000000ull / hz);
        if (hit < 0) {
            CHECK(!st.car.on_wheels);
            continue;
        }
        CHECK(st.car.on_wheels && st.wheel_handoffs == 1);
        CHECK(!(flags & (CAVE_APPLY_XFORM | CAVE_APPLY_VEL)));
        CHECK(!(pending.pad_block_mask & FLIGHT_PAD_MASK_LSTICK));
        CHECK(dz > -0.08f && dz < 0.03f);
        if (i - hit >= hz)
            return;
    }
    CHECK(0 && "suspension approach timed out");
}

static void test_surface_flare(void)
{
    for (int hz = 30; hz <= 60; hz += 15) {
        check_suspension(hz, 4, 0, 0, 128, 128, 140);
        check_suspension(hz, 25, 0, 255, 128, 128, 10);
        check_suspension(hz, 25, 0, 255, 128, 0, 10);
        check_suspension(hz, 30, 0, 0, 128, 0, 10);
        check_suspension(hz, 34, 255, 0, 215, 0, 10);
        check_suspension(hz, 21, 0, 0, 255, 128, 10);
        check_suspension(hz, 0, 0, 0, 128, 128, -5);
    }
}

static void test_landing_handoff(void)
{
    for (int hz = 30; hz <= 60; hz += 15) {
        // Sweep throttle and contact timing, including near-level powered flight.
        for (int r2 = 0; r2 <= 255; r2 += 5) {
            for (int j = 0; j < 10; ++j) {
                float height = 1.0f + 0.023f * j;
                check_approach(hz, height, r2, 0, 128, 128, true, false);
                check_approach(hz, height, r2, 0, 128, 128, true, true);
            }
        }
        check_approach(hz, 12, 0, 0, 255, 128, true, false);    // banked
        check_approach(hz, 12, 0, 0, 128, 149, true, false);    // levels off high in the air
        check_approach(hz, 12, 0, 255, 128, 128, true, false);  // braking into stall
        check_approach(hz, 12, 51, 255, 128, 128, true, false); // L2 cancels thrust
        check_approach(hz, 12, 51, 0, 128, 128, false, false);
    }

    // A rebound with >5 m/s prediction error invalidates the usual velocity
    // history. A held flare must still release the stick and cancel cruise.
    GameFlightState st;
    game_flight_init(&st);
    st.flight.enabled = st.async_pipeline = st.cruise_active = true;
    st.tracked_veh_ptr = st.tracked_veh_handle = 1;
    st.car.on_wheels = false;
    st.has_prev_pos = st.has_cmd_vel = st.has_prev_cmd_vel = true;
    st.prev_cmd_vy = st.cmd_vy = 30;
    st.prev_cmd_vz = st.cmd_vz = -6;
    CavePadSample pad = {.connected = 1, .lx = 128, .ly = 180};
    GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .valid = true,
                               .basis = flight_basis(&st.car), .z = 0.02f};
    for (int i = 0; i < 12; ++i) {
        veh.y += 0.5f;
        if (i == 10) pad.ly = 128;
        if (i == 11) pad.ly = 255;
        GameFlightCommand cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0,
                                                  FLIGHT_DT, 1000000u + i * 16667u);
        CHECK(!st.cruise_active && st.cruise_seq == 1);
        CHECK(!(cmd.pad_block_mask & FLIGHT_PAD_MASK_LSTICK));
        if (i == 11) {
            CHECK(st.flight.phase == ROTATE && cmd.z_nudge > 0);
        } else {
            CHECK(st.car.on_wheels && st.flight.phase == GROUND);
            CHECK(!(cmd.apply_flags & CAVE_APPLY_XFORM) && cmd.z_nudge == 0);
            CHECK((cmd.apply_flags & CAVE_APPLY_VEL) == (i == 0 ? CAVE_APPLY_VEL : 0u));
            CHECK(cmd.vel[2] == 0);
        }
    }
}

static void test_repeated_airborne_samples(void)
{
    GameFlightState st;
    game_flight_init(&st);
    CavePadSample pad = {.connected = 1, .lx = 128, .ly = 128};
    GameVehicleSnapshot veh = {.valid = true, .ptr = 1, .handle = 1,
                               .basis = flight_basis(&st.car)};
    game_flight_tick(&st, &pad, true, &veh, NULL, 0, FLIGHT_DT, 0);
    st.flight.enabled = true;
    st.car.on_wheels = false;
    for (unsigned i = 1; i <= 60; ++i) {
        if (i % 2 == 0)
            veh.y += 1.0f; // 30 m/s at 30 physics frames per second.
        GameFlightCommand cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0,
                                                 FLIGHT_DT, i * 16667u);
        CHECK(!st.car.on_wheels);
        if (i % 2 == 0) {
            CHECK(cmd.apply_flags & CAVE_APPLY_VEL);
            CHECK(fabsf(cmd.vel[1] - 30.0f) < 0.2f);
        } else {
            CHECK(cmd.apply_flags == 0);
        }
    }
}

static void test_airborne_effects(void)
{
    GameFlightState st;
    game_flight_init(&st);
    st.flight.enabled = true;
    st.async_pipeline = true;
    st.tracked_veh_ptr = st.tracked_veh_handle = 1;
    st.has_prev_pos = true;
    st.car.on_wheels = false;
    st.car.velocity.y = 30;
    CavePadSample pad = {.connected = 1, .lx = 128, .ly = 128, .r2 = 255};
    GameVehicleSnapshot veh = {.ptr = 1, .handle = 1, .valid = true,
                               .basis = flight_basis(&st.car), .z = 120};
    const uint32_t both = CAVE_AIRPORT_FLYOVER | CAVE_QUIET_PASSENGERS;
    const struct { float x, y; bool inside; } locations[] = {
        {-2569, -769, true}, {-2056, -482, true}, {-3260, 65, true},
        {-1822.58f, -828.88f, true}, // recorded four-star VCIA incident
        {-3650, -1600, false}, {-1500, 100, false}, // inside rectangle, outside polygon
        {-5918, -2384, false}, {0, 0, false}
    };
    for (size_t i = 0; i < sizeof(locations)/sizeof(locations[0]); ++i) {
        veh.x = st.prev_x = locations[i].x;
        veh.y = locations[i].y;
        st.prev_y = veh.y - 0.5f;
        st.prev_z = veh.z;
        GameFlightState copy = st;
        GameFlightCommand cmd = game_flight_tick(&copy, &pad, true, &veh, NULL, 0, FLIGHT_DT, 1000000);
        CHECK((cmd.apply_flags & both) == (locations[i].inside ? both : CAVE_QUIET_PASSENGERS));
        CHECK(copy.flyover_requests == (unsigned)locations[i].inside);
    }
    veh.x = st.prev_x = -2500;
    veh.y = -740;
    st.prev_y = veh.y - 0.5f;
    for (int i = 0; i < 9; ++i) {
        GameFlightState copy = st;
        GameVehicleSnapshot car = veh;
        if (i == 0) copy.offline_ok = false;
        if (i == 1) copy.flight.enabled = false;
        if (i == 2) car.handle++;
        if (i == 3) car.valid = false;
        if (i == 4) copy.car.on_wheels = true;
        if (i == 5) copy.prev_y = car.y;
        if (i == 6) car.y += 500;
        if (i == 7) copy.airport_flyover = copy.quiet_passengers = false;
        GameFlightCommand cmd = game_flight_tick(&copy, &pad, i != 8, &car, NULL, 0, FLIGHT_DT, 1000000);
        CHECK(!(cmd.apply_flags & both));
        CHECK(copy.flyover_requests == 0);
    }

    // A sudden change of speed leaves a window for real crash reactions.
    st.has_cmd_vel = st.has_prev_cmd_vel = true;
    st.prev_cmd_vx = 10;
    st.cmd_vy = st.prev_cmd_vy = 30;
    GameFlightCommand cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, FLIGHT_DT, 1000000);
    CHECK((cmd.apply_flags & both) == CAVE_AIRPORT_FLYOVER);
    CHECK(st.collision_until_us == 2500000u);
    veh.y += 0.5f;
    cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, FLIGHT_DT, 2000000);
    CHECK(!(cmd.apply_flags & CAVE_QUIET_PASSENGERS));
    veh.y += 0.5f;
    cmd = game_flight_tick(&st, &pad, true, &veh, NULL, 0, FLIGHT_DT, 2600000);
    CHECK((cmd.apply_flags & both) == both);
}

static struct {
    bool grounded, other_driver, scripted, changed, nonambient, front_occupied;
    unsigned calls, seats, stops, contexts, suppressions;
    uint32_t speech;
} mock;

static void mock_seat(FlightNativeContext *c)
{
    CHECK(c->count == 3 && c->args[0] == 10 && c->args[1] == 11);
    // The game adds one to the signed script argument before indexing its
    // occupancy table. Keep this mock independent of the caller's mapping.
    uint32_t slot = (uint32_t)c->args[2] + 1u;
    CHECK(slot < 16);
    mock.calls++;
    mock.seats |= 1u << slot;
    if (slot == 0)
        *c->result = (FlightGuid){20, mock.other_driver ? 22 : 21};
    else if (slot == 15 || (slot == 1 && mock.front_occupied))
        *c->result = (FlightGuid){30, 31};
}

static void mock_in_air(FlightNativeContext *c)
{
    CHECK(c->count == 2 && c->args[0] == 10 && c->args[1] == 11);
    c->result->lo = !mock.grounded;
}

static void mock_height(FlightNativeContext *c)
{
    CHECK(c->count == 3 && c->args[0] == 10 && c->args[1] == 11 && c->args[2] == 1);
    c->result->lo = 0x40200000u; // 2.5 metres
}

static void mock_on_wheels(FlightNativeContext *c)
{
    CHECK(c->count == 2 && c->args[0] == 10 && c->args[1] == 11);
    c->result->lo = mock.grounded;
}

static void mock_suppress(FlightNativeContext *c)
{
    CHECK(c->count == 6 && c->args[0] == 20 && c->args[1] == 21);
    CHECK(c->args[2] == (mock.suppressions == 0 ? 0xBA4373BDu : 0xED68B0D1u));
    CHECK(c->args[3] == 8 && !c->args[4] && !c->args[5]);
    mock.suppressions++;
}

static void mock_context(FlightNativeContext *c)
{
    CHECK(c->count == 2 && c->args[0] == 30 && c->args[1] == 31);
    mock.contexts++;
    c->result->lo = mock.changed && mock.contexts > 1 ? 123 : mock.speech;
}

static void mock_ambient(FlightNativeContext *c) { c->result->lo = !mock.nonambient; }
static void mock_scripted(FlightNativeContext *c) { c->result->lo = mock.scripted; }

static void mock_stop(FlightNativeContext *c)
{
    CHECK(c->count == 3 && c->args[0] == 30 && c->args[1] == 31 && c->args[2] == 0);
    mock.stops++;
}

static void test_native_dispatch(void)
{
    const FlightHandlers handlers = {
        .seat = mock_seat, .in_air = mock_in_air, .suppress = mock_suppress,
        .context = mock_context, .ambient = mock_ambient,
        .scripted = mock_scripted, .stop_ambient = mock_stop,
        .height = mock_height, .on_wheels = mock_on_wheels
    };
    FlightShared landing = {.verified_effects = CAVE_CHECK_LANDING};
    flight_native_effects(&landing, &handlers, (FlightGuid){10, 11}, (FlightGuid){20, 21},
                          0, CAVE_CHECK_LANDING);
    CHECK(landing.clearance_m == 2.5f && !landing.wheel_contact);
    mock.grounded = true;
    landing.clearance_m = 0.0f;
    flight_native_effects(&landing, &handlers, (FlightGuid){10, 11}, (FlightGuid){20, 21},
                          0, CAVE_CHECK_LANDING);
    CHECK(!landing.clearance_m && landing.wheel_contact);
    CHECK(flight_contact_flags(CAVE_APPLY_XFORM | CAVE_APPLY_NPCS | CAVE_APPLY_VEL, true) ==
          CAVE_APPLY_NPCS);
    const uint32_t both = CAVE_AIRPORT_FLYOVER | CAVE_QUIET_PASSENGERS;
    // A solo driver and a driver with a front passenger can both overfly VCIA.
    for (unsigned occupied = 0; occupied <= 1; ++occupied) {
        FlightShared shared = {.verified_effects = both};
        memset(&mock, 0, sizeof(mock));
        mock.front_occupied = occupied;
        mock.speech = 0x36456C98u;
        flight_native_effects(&shared, &handlers, (FlightGuid){10, 11}, (FlightGuid){20, 21},
                              occupied << 1, both);
        CHECK(mock.suppressions == 2 && shared.flyover_calls == 1);
        CHECK(mock.seats == (occupied ? 3u : 1u));
        CHECK(mock.stops == occupied);
    }
    for (int i = 0; i < 10; ++i) {
        FlightShared shared = {.verified_effects = both};
        memset(&mock, 0, sizeof(mock));
        mock.grounded = i == 0; // touchdown after the daemon sent its command
        mock.other_driver = i == 1;
        mock.scripted = i == 2;
        mock.changed = i == 3;
        mock.nonambient = i == 9;
        mock.speech = i == 4 ? 123u : 0x36456C98u;
        if (i == 5) shared.verified_effects = 0;
        if (i == 6) shared.verified_effects = CAVE_AIRPORT_FLYOVER;
        if (i == 7) shared.verified_effects = CAVE_QUIET_PASSENGERS;
        flight_native_effects(&shared, &handlers, (FlightGuid){10, 11}, (FlightGuid){20, 21},
                              0x8002u, both);
        CHECK(mock.stops == (i == 7 || i == 8));
        CHECK(mock.suppressions == (i >= 2 && i != 5 && i != 7 ? 2u : 0u));
        CHECK(2 * shared.flyover_calls == mock.suppressions);
        if (i == 5) CHECK(mock.calls == 0);
        if (i == 6) CHECK(mock.seats == 1);
        if (i == 8) CHECK(mock.seats == 0x8003 && shared.last_passenger_context == mock.speech);
    }
    const uint32_t early = CAVE_QUIET_PASSENGERS | CAVE_TAKEOFF_REACTION;
    for (int i = 0; i < 7; ++i) {
        FlightShared shared = {.verified_effects = early};
        memset(&mock, 0, sizeof(mock));
        mock.front_occupied = true;
        mock.speech = i == 5 ? 0x62AF46C2u : 0x5B6C6D51u;
        mock.scripted = i == 2;
        mock.nonambient = i == 3;
        mock.changed = i == 4;
        uint32_t flags = i == 1 ? CAVE_QUIET_PASSENGERS : i == 6 ? CAVE_TAKEOFF_REACTION : early;
        flight_native_effects(&shared, &handlers, (FlightGuid){10, 11}, (FlightGuid){20, 21},
                              2u, flags);
        CHECK(mock.stops == (i == 0));
        CHECK(!mock.suppressions);
    }
}

static void test_local_floor(void)
{
    FlightShared f = {.clearance_m = 65.f};
    flight_floor_sample(&f, 1, 65.f, 64.4f, -200, 1);
    flight_floor_sample(&f, 2, 65.f, 200.f, -200, 1);
    flight_floor_sample(&f, 2, 65.f, NAN, -200, 1);
    CHECK(!f.wheel_contact && f.clearance_m == 65.f);
    flight_floor_sample(&f, 2, 65.f, 60.f, -200, 1);
    CHECK(!f.wheel_contact && f.clearance_m == 5.f);
    flight_floor_sample(&f, 2, 65.f, 64.25f, -200, 1);
    CHECK(f.wheel_contact && f.clearance_m == .75f);
    CHECK(!flight_contact_flags(CAVE_APPLY_XFORM | CAVE_APPLY_VEL, f.wheel_contact));
}

int main(void)
{
    test_local_floor();
    test_fmath_accuracy();
    test_invalid_angles();
    test_large_finite_angles();
    test_invalid_vehicle_samples();
    test_disable_before_landing();
    test_sample_timing();
    test_npc_float_expiry();
    test_paused_chords();
    test_basis_roundtrip();
    test_repeated_airborne_samples();
    test_landing_handoff();
    test_surface_flare();
    test_simulated_gta6_flight_lifecycle();
    test_ps5_30fps_async_takeoff_and_steering();
    test_pause_radio_and_non_ufo_landing();
    test_airborne_effects();
    test_native_dispatch();
    puts("All GTA VI flying-cars game-tick tests passed.");
    return 0;
}
