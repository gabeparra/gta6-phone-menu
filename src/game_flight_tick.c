#include "game_flight_tick.h"
#include "fmath.h"
#include <math.h>
#include <string.h>

// REGION_VCIA_NAME, world metres. See ragetools/vi-data map_regions.json.
// Both crime IDs also occur away from the airport. Never filter them globally.
static bool over_vcia(float x, float y)
{
    static const struct { float x, y; } boundary[] = {
        {-1453.7f, -718.9f}, {-1508.3f, -543.5f}, {-1646.4f, -340.8f},
        {-1701.7f, -289.4f}, {-1767.3f, -272.3f}, {-1894.9f, -178.9f},
        {-2026.2f, -129.7f}, {-2348.2f, -80.0f}, {-2725.1f, 68.2f},
        {-3083.1f, 153.0f}, {-3265.2f, 170.7f}, {-3539.7f, 100.2f},
        {-3703.0f, 90.1f}, {-3702.0f, -461.1f}, {-3682.6f, -580.3f},
        {-3652.1f, -676.3f}, {-3771.1f, -739.6f}, {-3603.2f, -912.7f},
        {-3583.7f, -957.9f}, {-3247.4f, -1239.4f}, {-2951.1f, -1443.4f},
        {-2830.9f, -1505.2f}, {-2723.9f, -1523.7f}, {-2566.8f, -1515.1f},
        {-2249.8f, -1719.5f}, {-2191.8f, -1889.6f}, {-1863.8f, -1811.7f},
        {-1708.7f, -1682.9f}, {-1610.6f, -1571.5f}, {-1589.5f, -1379.0f},
        {-1558.3f, -1224.0f}, {-1525.1f, -1088.1f}, {-1485.6f, -1021.6f},
        {-1459.3f, -945.6f},
    };
    if (!(x >= -3771.1f && x <= -1450.8f && y >= -1889.6f && y <= 170.7f))
        return false;
    bool inside = false;
    const size_t n = sizeof(boundary) / sizeof(boundary[0]);
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        float a = boundary[j].y, b = boundary[i].y;
        if ((a > y) != (b > y) &&
            x < boundary[j].x + (boundary[i].x - boundary[j].x) * (y - a) / (b - a))
            inside = !inside;
    }
    return inside;
}

static bool finite_vec(Vec3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static bool usable_vehicle(const GameVehicleSnapshot *veh)
{
    return veh && veh->valid && isfinite(veh->x) && isfinite(veh->y) && isfinite(veh->z) &&
           finite_vec(veh->basis.forward) && finite_vec(veh->basis.right) && finite_vec(veh->basis.up);
}

static void clear_airborne(GameFlightState *st)
{
    st->car.on_wheels = true;
    st->flight.phase = st->flight.enabled ? GROUND : OFF;
    st->takeoff_reaction_until_us = 0;
    st->was_descending = false;
    st->cruise_active = false;
    st->cruise_speed_mps = 0.0f;
    st->cruise_alt_m = 0.0f;
    st->has_cmd_vel = false;
    st->has_prev_cmd_vel = false;
    st->prev_z_nudge = 0.0f;
    st->air_frames = 0;
    st->liftoff_grace_frames = 0;
    st->contact_pending = false;
}

static void reset_vehicle_tracking(GameFlightState *st)
{
    clear_airborne(st);
    st->collision_until_us = 0;
    st->repair_until_us = 0;
    st->last_repair_us = 0;
    st->tracked_veh_ptr = 0;
    st->tracked_veh_handle = 0;
    st->has_prev_pos = false;
    st->stationary_time = 0.0f;
    st->physics_paused = false;
    st->takeoff_needs_release = false;
    st->car.velocity = (Vec3){0.0f, 0.0f, 0.0f};
    st->car.heading = 0.0f;
    st->car.pitch = 0.0f;
    st->car.bank = 0.0f;
    st->forward_mps = 0.0f;
    st->vertical_mps = 0.0f;
}

void game_flight_set_enabled(GameFlightState *st, bool enabled)
{
    if (st->flight.enabled == enabled)
        return;
    st->flight.enabled = enabled;
    if (!enabled)
        reset_vehicle_tracking(st);
    st->toggle_seq++;
}

static void clear_npc_floaters(GameFlightState *st)
{
    memset(st->npc_floaters, 0, sizeof(st->npc_floaters));
    st->npc_floating_count = 0;
}

void game_flight_set_npc_float(GameFlightState *st, bool enabled)
{
    if (st->npc_float == enabled)
        return;
    st->npc_float = enabled;
    if (!enabled)
        clear_npc_floaters(st);
    st->npc_float_seq++;
}

void game_flight_init(GameFlightState *st)
{
    memset(st, 0, sizeof(*st));
    st->offline_ok = true;
    st->soft_landing = true;
    st->npc_float = false;
    st->airport_flyover = true;
    st->quiet_passengers = true;
    st->tuning = flight_defaults;
    st->car.on_wheels = true;
}

static void tick_npc_floaters(GameFlightState *st,
                              const GameVehicleSnapshot *veh,
                              const GameNpcVehicle *nearby,
                              int count,
                              float player_speed,
                              float dt,
                              GameFlightCommand *cmd)
{
    if (!st->npc_float || !nearby || count <= 0)
        return;

    if (veh && veh->valid && player_speed > 4.5f) {
        for (int i = 0; i < count; ++i) {
            if (!(nearby[i].dist_sq >= 0 && nearby[i].dist_sq <= 5.5f * 5.5f) ||
                !isfinite(nearby[i].x - veh->x) || !isfinite(nearby[i].y - veh->y))
                continue;
            int slot = -1, empty = -1;
            for (int k = 0; k < FLIGHT_MAX_NPC_CMDS; ++k) {
                if (st->npc_floaters[k].ticks_left > 0 &&
                    st->npc_floaters[k].handle == nearby[i].handle) {
                    slot = k;
                    break;
                }
                if (empty < 0 && st->npc_floaters[k].ticks_left == 0)
                    empty = k;
            }
            if (slot < 0)
                slot = (empty >= 0) ? empty : 0;
            GameNpcFloater *f = &st->npc_floaters[slot];
            f->handle = nearby[i].handle;
            f->ticks_left = 600u;
            float dx = nearby[i].x - veh->x;
            float dy = nearby[i].y - veh->y;
            float d = fm_sqrtf(dx * dx + dy * dy);
            float inv = (d > 0.25f) ? (1.0f / d) : 0.0f;
            f->vx = st->car.velocity.x * 0.45f + dx * inv * 4.0f;
            f->vy = st->car.velocity.y * 0.45f + dy * inv * 4.0f;
            f->vz = 2.8f;
        }
    }

    uint32_t out_n = 0;
    for (int k = 0; k < FLIGHT_MAX_NPC_CMDS; ++k) {
        GameNpcFloater *f = &st->npc_floaters[k];
        if (f->ticks_left == 0)
            continue;
        f->ticks_left--;
        int found = -1;
        for (int i = 0; i < count; ++i) {
            if (nearby[i].handle == f->handle) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            f->ticks_left = 0;
            continue;
        }
        float target_vz = (f->ticks_left > 420u) ? 1.8f : 0.45f;
        float blend = fm_clampf(dt * 3.0f, 0.0f, 0.25f);
        f->vz += (target_vz - f->vz) * blend;
        f->vx *= (1.0f - 0.15f * dt);
        f->vy *= (1.0f - 0.15f * dt);
        cmd->npcs[out_n].ptr = nearby[found].ptr;
        cmd->npcs[out_n].handle = nearby[found].handle;
        cmd->npcs[out_n].vx = f->vx;
        cmd->npcs[out_n].vy = f->vy;
        cmd->npcs[out_n].vz = f->vz;
        out_n++;
    }
    if (out_n > 0) {
        cmd->npc_count = out_n;
        cmd->apply_flags |= CAVE_APPLY_NPCS;
    }
    st->npc_floating_count = out_n;
}

GameFlightCommand game_flight_tick(GameFlightState *st,
                                   const CavePadSample *pad,
                                   bool in_gameplay,
                                   const GameVehicleSnapshot *veh,
                                   const GameNpcVehicle *nearby_npcs,
                                   int nearby_count,
                                   float dt,
                                   uint64_t now_us)
{
    GameFlightCommand cmd;
    memset(&cmd, 0, sizeof(cmd));
    if (!st || !pad)
        return cmd;

    st->clearance_m = 0.0f;
    if (!isfinite(dt) || dt <= 0.0f)
        dt = FLIGHT_DT;
    const float input_dt = fm_clampf(dt, 0.004f, 0.05f);

    // Process controller chords (L1 + R1 + D-Pad).
    uint32_t buttons = pad->connected ? pad->buttons : 0u;
    uint32_t prev = st->prev_buttons;
    st->prev_buttons = buttons;

    st->in_gameplay = in_gameplay;
    bool has_veh = usable_vehicle(veh);
    st->in_vehicle = has_veh;

    // Hard safety guard: offline story mode only.
    if (!st->offline_ok) {
        reset_vehicle_tracking(st);
        st->veh_handle = 0;
        clear_npc_floaters(st);
        return cmd;
    }

    // Some overlays leave the gameplay flag set. Ignore chords once physics
    // freezes too, but keep sampling button levels so resume isn't a new press.
    bool repeat_pos = has_veh && st->has_prev_pos && st->tracked_veh_ptr == veh->ptr &&
                      st->tracked_veh_handle == veh->handle && veh->x == st->prev_x &&
                      veh->y == st->prev_y && veh->z == st->prev_z;
    bool frozen = in_gameplay && repeat_pos && !st->car.on_wheels &&
                  !(st->soft_landing && veh->wheel_contact) &&
                  (st->physics_paused || (st->stationary_time + dt >= 0.05f &&
                   vec_dot(st->car.velocity, st->car.velocity) > 3.0f * 3.0f));
    if (!in_gameplay || frozen) {
        st->block_until_release = 0;
        st->has_prev_pos = frozen; // Preserve the reference until physics moves again.
        st->stationary_time = 0.0f;
        st->physics_paused = frozen;
        st->has_cmd_vel = false;
        st->has_prev_cmd_vel = false;
        st->contact_pending = false;
        if (!st->car.on_wheels)
            st->liftoff_grace_frames = 8u;
        clear_npc_floaters(st);
        return cmd;
    }
    st->physics_paused = false;

    if (!st->npc_float || !nearby_npcs || nearby_count <= 0)
        clear_npc_floaters(st);

    uint32_t shoulders = GAME_PAD_L1 | GAME_PAD_R1;
    bool pair = (buttons & shoulders) == shoulders;
    bool prev_pair = (prev & shoulders) == shoulders;

    bool up_now    = pair && ((buttons & GAME_PAD_UP) != 0);
    bool down_now  = pair && ((buttons & GAME_PAD_DOWN) != 0);
    bool left_now  = pair && ((buttons & GAME_PAD_LEFT) != 0);
    bool right_now = pair && ((buttons & GAME_PAD_RIGHT) != 0);

    bool up_edge    = up_now    && !(prev_pair && ((prev & GAME_PAD_UP) != 0));
    bool down_edge  = down_now  && !(prev_pair && ((prev & GAME_PAD_DOWN) != 0));
    bool left_edge  = left_now  && !(prev_pair && ((prev & GAME_PAD_LEFT) != 0));
    bool right_edge = right_now && !(prev_pair && ((prev & GAME_PAD_RIGHT) != 0));

    if (up_edge && !down_now && !left_now && !right_now) {
        game_flight_set_enabled(st, !st->flight.enabled);
        st->block_until_release |= GAME_PAD_UP;
    }
    bool l3_edge = !pair && ((buttons & GAME_PAD_L3) != 0u) && ((prev & GAME_PAD_L3) == 0u);
    bool cross_chord_edge = pair && ((buttons & GAME_PAD_CROSS) != 0u) &&
                            !(prev_pair && ((prev & GAME_PAD_CROSS) != 0u));
    if ((l3_edge || cross_chord_edge) && st->flight.enabled && !st->car.on_wheels &&
        has_veh) {
        st->cruise_active = !st->cruise_active;
        if (st->cruise_active) {
            st->cruise_speed_mps = fm_clampf(st->forward_mps, 24.0f, 65.0f);
            st->cruise_alt_m = veh->z;
        }
        st->cruise_seq++;
        st->block_until_release |= l3_edge ? GAME_PAD_L3 : GAME_PAD_CROSS;
    }
    if (down_edge && !up_now) {
        st->http_toggle_seq++;
        st->block_until_release |= GAME_PAD_DOWN;
    }
    if (left_edge && !up_now && !down_now) {
        st->soft_landing = !st->soft_landing;
        st->soft_landing_seq++;
        st->block_until_release |= GAME_PAD_LEFT;
    }
    if (right_edge && !up_now && !down_now) {
        game_flight_set_npc_float(st, !st->npc_float);
        st->block_until_release |= GAME_PAD_RIGHT;
    }

    if (st->block_until_release) {
        uint32_t still_held = st->block_until_release & buttons;
        st->block_until_release = still_held;
        cmd.pad_block_mask = still_held;
    }

    if (!has_veh) {
        reset_vehicle_tracking(st);
        st->veh_handle = 0;
        clear_npc_floaters(st);
        return cmd;
    }

    // Reset state cleanly whenever the player enters a different vehicle.
    if (st->tracked_veh_ptr != veh->ptr || st->tracked_veh_handle != veh->handle) {
        reset_vehicle_tracking(st);
        st->tracked_veh_ptr = veh->ptr;
        st->tracked_veh_handle = veh->handle;
        st->takeoff_z = veh->z;
    }
    st->veh_handle = veh->handle;
    cmd.veh_ptr = veh->ptr;
    cmd.veh_handle = veh->handle;

    bool protect_landing = st->soft_landing && st->flight.enabled;
    bool wheel_contact = protect_landing && !st->car.on_wheels && veh->wheel_contact;
    if (protect_landing && !st->car.on_wheels && veh->clearance_m > 0.0f && veh->clearance_m < 1000.0f)
        st->clearance_m = veh->clearance_m;
    if (!protect_landing || now_us < st->last_repair_us)
        st->repair_until_us = 0;

    // Extract current orientation angles from GTA VI's 3x3 vehicle matrix.
    float cur_heading = st->car.heading;
    float cur_pitch = st->car.pitch;
    float cur_bank = st->car.bank;
    flight_angles_from_basis(veh->basis, st->car.heading, &cur_heading, &cur_pitch, &cur_bank);
    if (!isfinite(cur_heading) || !isfinite(cur_pitch) || !isfinite(cur_bank)) {
        reset_vehicle_tracking(st);
        return cmd;
    }
    bool orient_collision = false;
    if (st->has_cmd_vel && st->flight.enabled) {
        if (!st->car.on_wheels) {
            // Ignore small residual GTA physics angular spin between ticks while
            // still syncing immediately to major wall/building collisions.
            float dh = fm_wrap_pi(cur_heading - st->car.heading);
            float dp = cur_pitch - st->car.pitch;
            float db = fm_wrap_pi(cur_bank - st->car.bank);
            if (fm_fabsf(dh) > 0.65f || fm_fabsf(dp) > 0.65f || fm_fabsf(db) > 0.75f) {
                orient_collision = true;
                st->car.heading = cur_heading;
                st->car.pitch = cur_pitch;
                st->car.bank = cur_bank;
            }
        } else if (st->flight.phase == ROTATE) {
            // Keep road heading/bank from GTA, but prevent stiff front-wheel
            // suspension from smashing takeoff pitch rotation back to zero.
            st->car.heading = cur_heading;
            st->car.bank = cur_bank;
            st->car.pitch = fm_fmaxf(cur_pitch, st->car.pitch * 0.90f);
        } else {
            st->car.heading = cur_heading;
            st->car.pitch = cur_pitch;
            st->car.bank = cur_bank;
        }
    } else {
        st->car.heading = cur_heading;
        st->car.pitch = cur_pitch;
        st->car.bank = cur_bank;
    }

    // Input may be sampled twice between physics frames. Disabling flight
    // above clears the position history even for the same vehicle.
    repeat_pos = repeat_pos && st->has_prev_pos;
    if (repeat_pos && !st->car.on_wheels && !wheel_contact && st->stationary_time + dt < 0.05f) {
        st->stationary_time += dt;
        bool wheel_ui = (!pair && ((buttons & GAME_PAD_LEFT) != 0u)) ||
                        (((buttons & GAME_PAD_L1) != 0u) && ((buttons & GAME_PAD_R1) == 0u));
        if (st->flight.enabled && st->flight.phase != OFF && st->flight.phase != GROUND && !wheel_ui)
            cmd.pad_block_mask |= FLIGHT_PAD_MASK_LSTICK;
        tick_npc_floaters(st, veh, nearby_npcs, nearby_count, st->forward_mps, input_dt, &cmd);
        return cmd;
    }
    bool ground_repeat_hold = repeat_pos && st->car.on_wheels &&
                              st->forward_mps > 2.0f && st->stationary_time + dt < 0.04f;
    if (ground_repeat_hold) {
        st->stationary_time += dt;
    } else {
        dt += st->stationary_time;
        st->stationary_time = 0.0f;
    }
    // Measure displacement over the full sample interval. Limit only the
    // integration step so a slow frame cannot amplify speed or acceleration.
    const float elapsed = dt;
    dt = fm_clampf(elapsed, 0.004f, 0.05f);
    Vec3 raw_vel = st->car.velocity;
    bool valid_vel = false;
    if (st->has_prev_pos && !ground_repeat_hold) {
        float vx = (veh->x - st->prev_x) / elapsed;
        float vy = (veh->y - st->prev_y) / elapsed;
        float vz = (veh->z - st->prev_z - st->prev_z_nudge) / elapsed;
        st->prev_z_nudge = 0.0f;
        float spd_sq = vx * vx + vy * vy + vz * vz;
        if (spd_sq < 220.0f * 220.0f) {
            raw_vel = (Vec3){vx, vy, vz};
            valid_vel = true;
        } else {
            clear_airborne(st);
            st->takeoff_z = veh->z;
        }
    }
    st->prev_x = veh->x;
    st->prev_y = veh->y;
    st->prev_z = veh->z;
    st->has_prev_pos = true;
    st->position = (Vec3){veh->x, veh->y, veh->z};

    // Keep the command that drove this displacement. A large impact can
    // invalidate prediction history below, but is still evidence of contact.
    bool has_contact_ref = st->async_pipeline ? st->has_prev_cmd_vel : st->has_cmd_vel;
    float ref_vz = st->async_pipeline ? st->prev_cmd_vz : st->cmd_vz;
    float expected_vz = ref_vz - FLIGHT_GRAVITY * dt;
    bool collision = orient_collision;
    bool slowmo = false;
    float time_scale = 1.0f;
    if (valid_vel) {
        if (st->car.on_wheels) {
            st->car.velocity.x = st->car.velocity.x * 0.45f + raw_vel.x * 0.55f;
            st->car.velocity.y = st->car.velocity.y * 0.45f + raw_vel.y * 0.55f;
            st->car.velocity.z = st->car.velocity.z * 0.45f + raw_vel.z * 0.55f;
        } else {
            // Detect GTA VI slow-motion time dilation (e.g. radio/weapon wheel):
            // raw_vel stays closely aligned with our last velocity but uniformly scaled down.
            Vec3 ref_v = st->car.velocity;
            bool has_ref = false;
            if (st->async_pipeline && st->has_prev_cmd_vel) {
                ref_v = (Vec3){st->prev_cmd_vx, st->prev_cmd_vy, st->prev_cmd_vz};
                has_ref = true;
            } else if (st->has_cmd_vel) {
                ref_v = (Vec3){st->cmd_vx, st->cmd_vy, st->cmd_vz};
                has_ref = true;
            }
            if (has_ref && !orient_collision) {
                float ref_sq = vec_dot(ref_v, ref_v);
                float raw_sq = vec_dot(raw_vel, raw_vel);
                if (ref_sq > 8.0f * 8.0f && raw_sq > 0.25f * 0.25f) {
                    float ref_len = fm_sqrtf(ref_sq);
                    float raw_len = fm_sqrtf(raw_sq);
                    float ratio = raw_len / ref_len;
                    float cos_align = vec_dot(raw_vel, ref_v) / (raw_len * ref_len);
                    if (ratio > 0.02f && ratio < 0.62f && cos_align > 0.92f) {
                        slowmo = true;
                        time_scale = ratio;
                    }
                }
            }

            if (slowmo) {
                float sdt = dt * time_scale;
                if (st->async_pipeline && st->has_cmd_vel)
                    st->car.velocity = (Vec3){st->cmd_vx, st->cmd_vy, st->cmd_vz - FLIGHT_GRAVITY * sdt};
                else
                    st->car.velocity.z -= FLIGHT_GRAVITY * sdt;
            } else if (st->async_pipeline && st->has_cmd_vel) {
                // Account for the 1-frame IPC pipeline between PadReadStateHook and ps5.c:
                // cmd_v is currently moving the car during this frame, while raw_vel reflects
                // prev_cmd_v from one frame earlier. This eliminates 50% force attenuation
                // and 15 Hz even/odd oscillation while still catching collisions immediately.
                Vec3 pred = {st->cmd_vx, st->cmd_vy, st->cmd_vz - FLIGHT_GRAVITY * dt};
                if (st->has_prev_cmd_vel) {
                    Vec3 expected = {st->prev_cmd_vx, st->prev_cmd_vy,
                                     st->prev_cmd_vz - FLIGHT_GRAVITY * dt};
                    Vec3 err = {raw_vel.x - expected.x, raw_vel.y - expected.y, raw_vel.z - expected.z};
                    if (vec_dot(err, err) > 5.0f * 5.0f) {
                        collision = true;
                        st->car.velocity = raw_vel;
                        st->has_prev_cmd_vel = false;
                    } else {
                        st->car.velocity = vec_add(pred, vec_scale(err, 0.25f));
                    }
                } else {
                    st->car.velocity = pred;
                }
            } else {
                st->car.velocity = raw_vel;
            }
        }
    }

    Controls ctrl = flight_pad(pad->lx, pad->ly, pad->l2, pad->r2, false);
    // Pressing L2 brake automatically disengages airborne Cruise Control.
    if (st->cruise_active && (!st->flight.enabled || st->car.on_wheels || ctrl.brake > 0.18f)) {
        st->cruise_active = false;
        st->cruise_seq++;
    }
    // While holding Radio Wheel (D-Pad Left alone) or Weapon Wheel (L1 alone) in flight,
    // keep smooth level cruise so browsing stations/weapons doesn't pitch or drop the car.
    bool wheel_ui_held = !st->car.on_wheels && st->flight.enabled &&
                         ((!pair && ((buttons & GAME_PAD_LEFT) != 0u)) ||
                          (((buttons & GAME_PAD_L1) != 0u) && ((buttons & GAME_PAD_R1) == 0u)));
    if (wheel_ui_held || slowmo) {
        ctrl.pitch = 0.0f;
        ctrl.turn = 0.0f;
        ctrl.brake = 0.0f;
        ctrl.throttle = 1.0f;
    }
    Tuning tuning = flight_tuning_valid(st->tuning) ? st->tuning : flight_defaults;

    Basis axes = flight_basis(&st->car);
    float fwd_speed = fm_fmaxf(0.0f, vec_dot(st->car.velocity, axes.forward));

    // Airborne Cruise Control: auto-throttle to locked speed & track manual climbs/boosts.
    bool cruise_hold = st->cruise_active && !st->car.on_wheels && st->flight.enabled &&
                       !wheel_ui_held && !slowmo;
    if (cruise_hold) {
        if (st->cruise_speed_mps < 24.0f)
            st->cruise_speed_mps = fm_clampf(fwd_speed, 24.0f, 65.0f);
        if (ctrl.throttle > 0.25f && fwd_speed > st->cruise_speed_mps)
            st->cruise_speed_mps = fm_clampf(fwd_speed, 24.0f, 65.0f);
        if (fm_fabsf(ctrl.pitch) >= 0.08f)
            st->cruise_alt_m = veh->z;
        float eq_drag = tuning.drag * (0.015f + 0.0020f * st->cruise_speed_mps) * st->cruise_speed_mps;
        float thrust_cap = tuning.thrust * 9.5f;
        float ff_thr = (thrust_cap > 0.5f) ? (eq_drag / thrust_cap) : 0.35f;
        float auto_thr = fm_clampf(ff_thr + 0.14f * (st->cruise_speed_mps - fwd_speed), 0.0f, 1.0f);
        if (auto_thr > ctrl.throttle)
            ctrl.throttle = auto_thr;
    }

    // Touchdown & takeoff detection.
    if (!st->car.on_wheels && valid_vel && slowmo && !wheel_contact) {
        st->contact_pending = false;
        st->liftoff_grace_frames = 4u;
    } else if (!st->car.on_wheels && valid_vel) {
        if (st->liftoff_grace_frames > 0u)
            st->liftoff_grace_frames--;
        // Keep protection through the first bounce, even if contact is detected late.
        if (protect_landing && raw_vel.z < -0.6f)
            st->repair_until_us = now_us + 1000000u;
        // A flare in free air can level off for many frames. Require the
        // road to have interrupted a predicted descent, independently of
        // throttle, steering, bank or cruise. Ignore a single weak sample.
        float arrest = raw_vel.z - expected_vz;
        bool can_land = st->liftoff_grace_frames == 0u && has_contact_ref;
        // Position may reflect the average velocity over a gravity step.
        // Don't mistake that difference for suspension arrest.
        bool supported = can_land && expected_vz < -0.18f &&
                         arrest > fm_fmaxf(0.15f, 0.65f * FLIGHT_GRAVITY * dt);
        bool impact = supported && arrest > 1.8f && raw_vel.z > 0.5f * expected_vz;
        // Under full power the remaining sink can be just 5 cm/s. Only
        // accept that small a discrepancy after actual descent followed
        // by two samples at the same height while still moving.
        bool flat = can_land && !repeat_pos && raw_vel.z == 0.0f;
        bool settled = st->contact_pending && (flat || (supported && raw_vel.z >= -0.08f));
        st->contact_pending = (supported && raw_vel.z > -0.15f) ||
                              (flat && st->was_descending && expected_vz < 0.0f && !cruise_hold);

        if (wheel_contact || impact || settled) {
            if (wheel_contact)
                st->wheel_handoffs++;
            if (st->cruise_active)
                st->cruise_seq++;
            clear_airborne(st);
            st->takeoff_needs_release = ctrl.pitch >= 0.15f;
            st->car.velocity = raw_vel;
            st->takeoff_z = veh->z;

            if (protect_landing && !wheel_contact) {
                // The delayed flight command may already be pushing into
                // the road. Cancel it once and leave attitude to suspension.
                st->car.velocity.z = 0.0f;
                cmd.vel[0] = raw_vel.x;
                cmd.vel[1] = raw_vel.y;
                cmd.vel[2] = 0.0f;
                cmd.apply_flags |= CAVE_APPLY_VEL | CAVE_APPLY_REPAIR;
                st->last_repair_us = now_us;
                st->repair_until_us = now_us + 1000000u;
            }
        }
    } else if (st->car.on_wheels && valid_vel) {
        if (st->flight.enabled && st->flight.phase == ROTATE) {
            if (raw_vel.z > 0.7f || veh->z > st->takeoff_z + 0.22f) {
                st->air_frames++;
                if (st->air_frames >= 2u || veh->z > st->takeoff_z + 0.30f) {
                    st->car.on_wheels = false;
                    st->contact_pending = false;
                    st->liftoff_grace_frames = 6u;
                    st->takeoff_reaction_until_us = now_us + 3000000u;
                }
            } else {
                st->air_frames = 0;
            }
        } else if (st->flight.enabled && raw_vel.z < -5.5f && fwd_speed > 12.0f) {
            st->air_frames++;
            if (st->air_frames >= 5u) {
                st->car.on_wheels = false;
                st->contact_pending = false;
                st->liftoff_grace_frames = 4u;
            }
        } else {
            st->air_frames = 0;
            st->takeoff_z = veh->z;
        }
    }

    if (st->car.on_wheels || !st->flight.enabled)
        st->takeoff_reaction_until_us = 0;
    st->was_descending = !st->car.on_wheels && valid_vel && !slowmo && raw_vel.z < 0.0f;

    // A held flare must not become a fresh ROTATE on the landing tick.
    if (!st->flight.enabled || !st->car.on_wheels || ctrl.pitch < 0.15f)
        st->takeoff_needs_release = false;
    if (st->takeoff_needs_release)
        ctrl.pitch = 0.0f;

    if (collision || st->contact_pending)
        st->collision_until_us = now_us + 1500000u;
    FlightEffect eff = flight_step(&st->flight, &st->car, ctrl, tuning);
    st->flight_ticks++;

    if (st->flight.enabled && st->flight.phase != OFF && st->flight.phase != GROUND && valid_vel) {
        float phys_dt = slowmo ? (dt * time_scale) : dt;
        float new_heading = fm_wrap_pi(st->car.heading + eff.heading_rate * phys_dt);
        float new_pitch = fm_clampf(st->car.pitch + eff.pitch_rate * phys_dt, -1.10f, 1.10f);
        float new_bank = fm_clampf(st->car.bank + eff.bank_rate * phys_dt, -1.20f, 1.20f);
        if (st->car.on_wheels) {
            new_pitch = fm_clampf(new_pitch, -0.25f, 0.44f);
            new_bank = st->car.bank * 0.85f;
        }

        // Cruise Control altitude hold: lock level altitude smoothly when pitch stick is centered.
        if (cruise_hold && fm_fabsf(ctrl.pitch) < 0.08f) {
            float alt_err = st->cruise_alt_m - veh->z;
            float target_vz = fm_clampf(0.8f * alt_err, -2.5f, 2.5f);
            float vz_err = target_vz - st->car.velocity.z;
            eff.acceleration.z = FLIGHT_GRAVITY + fm_clampf(2.6f * vz_err, -4.5f, 4.5f);
        }

        // L2 bleeds away the airspeed that normally cushions a glide.
        // Keep a braked approach level as lift fades, while preserving
        // the faster gravity drop when stopped with both triggers released.
        if (protect_landing && !st->car.on_wheels && !slowmo && !cruise_hold &&
            ctrl.throttle * (1.0f - ctrl.brake) < 0.05f && fm_fabsf(ctrl.pitch) < 0.08f) {
            float glide_blend = fm_clampf((fwd_speed - 2.5f) / 6.5f, 0.0f, 1.0f);
            float braking = fm_clampf(ctrl.brake * 2.0f, 0.0f, 1.0f);
            float max_sink = -1.8f - (6.0f - 5.4f * braking) * (1.0f - glide_blend);
            if (braking > 0.0f && st->car.velocity.z < 0.0f) {
                float level_pitch = st->car.pitch * (1.0f - 4.0f * phys_dt);
                new_pitch += braking * (level_pitch - new_pitch);
            }
            if (st->car.velocity.z < max_sink) {
                float recovery = fm_fminf(8.0f, 2.5f * (max_sink - st->car.velocity.z));
                eff.acceleration.z = fm_fmaxf(eff.acceleration.z, FLIGHT_GRAVITY + recovery);
            }
        }
        Vec3 new_vel = vec_add(st->car.velocity, vec_scale(eff.acceleration, phys_dt));
        // Ask only on descent, after the launch grace period. Missing
        // surface samples retain the velocity-based approach above.
        if (protect_landing && !st->car.on_wheels && !st->liftoff_grace_frames &&
            !slowmo && !wheel_ui_held && (st->was_descending || new_vel.z < FLIGHT_GRAVITY * phys_dt)) {
            cmd.apply_flags |= CAVE_CHECK_LANDING;
            float h = st->clearance_m;
            if (h > 0.0f && h < 40.0f && (!cruise_hold || fm_fabsf(ctrl.pitch) >= 0.08f)) {
                // Allow for the origin above the tires and a pending frame
                // of travel. Slow the last metre without adding upward lift.
                float drop = fm_fmaxf(0.0f, -raw_vel.z) * phys_dt;
                float room = fm_fmaxf(0.0f, h - 1.5f - drop);
                float sink = 0.85f + 0.85f * room;
                float floor_vz = fm_fminf(0.0f, FLIGHT_GRAVITY * phys_dt - sink);
                new_vel.z = fm_fmaxf(new_vel.z, floor_vz);
                // Keep deliberate pull-ups responsive during a go-around.
                float level = ctrl.pitch >= 0.15f ? 0.0f : fm_clampf((6.0f - h) / 4.0f, 0.0f, 1.0f);
                // Leveling can otherwise leave a powered nose-down approach
                // floating at trim speed just above the runway.
                if (ctrl.pitch < -0.15f && st->was_descending && level > 0.0f) {
                    float descend = fm_fminf(0.0f, FLIGHT_GRAVITY * phys_dt - 0.65f);
                    new_vel.z += level * (fm_fminf(new_vel.z, descend) - new_vel.z);
                }
                float recovery = fm_fminf(1.0f, 5.0f * phys_dt);
                new_pitch += level * (st->car.pitch * (1.0f - recovery) - new_pitch);
                new_bank += level * (st->car.bank * (1.0f - recovery) - new_bank);
            }
        }
        float z_nudge = 0.0f;
        if (st->car.on_wheels && st->flight.phase == ROTATE) {
            // Unstick tires cleanly off GTA's road suspension and climb smoothly
            // even from slight downhill grades once above takeoff speed.
            float base_vz = fm_fmaxf(st->car.velocity.z, 0.0f);
            if (st->async_pipeline && st->has_cmd_vel) {
                float pred_vz = st->cmd_vz - FLIGHT_GRAVITY * phys_dt;
                if (pred_vz > base_vz)
                    base_vz = pred_vz;
            }
            float target_vz = 2.0f + 2.2f * ctrl.pitch;
            float boost_vz = base_vz + (FLIGHT_GRAVITY + 5.5f + 3.5f * ctrl.pitch) * phys_dt;
            if (boost_vz > target_vz)
                boost_vz = target_vz;
            if (new_vel.z < boost_vz)
                new_vel.z = boost_vz;
            z_nudge = 0.04f + 0.05f * ctrl.pitch;
        }

        float speed_len = fm_sqrtf(vec_dot(new_vel, new_vel));
        if (speed_len > 115.0f)
            new_vel = vec_scale(new_vel, 115.0f / speed_len);

        CarState next_car = st->car;
        next_car.heading = new_heading;
        next_car.pitch = new_pitch;
        next_car.bank = new_bank;

        if (!isfinite(new_heading) || !isfinite(new_pitch) || !isfinite(new_bank) ||
            !finite_vec(new_vel) || !isfinite(z_nudge)) {
            reset_vehicle_tracking(st);
            return (GameFlightCommand){0};
        }
        flight_basis_to_matrix(flight_basis(&next_car), cmd.xform);
        cmd.z_nudge = z_nudge;
        cmd.vel[0] = new_vel.x;
        cmd.vel[1] = new_vel.y;
        cmd.vel[2] = new_vel.z;
        cmd.apply_flags |= CAVE_APPLY_XFORM | CAVE_APPLY_VEL;
        if (!st->car.on_wheels && !wheel_ui_held)
            cmd.pad_block_mask |= FLIGHT_PAD_MASK_LSTICK;

        // One command per moving physics frame. The game rechecks the driver
        // and wheel support before acting on this asynchronous snapshot.
        if (!st->car.on_wheels && !st->contact_pending && !repeat_pos && pad->connected) {
            if (st->airport_flyover && over_vcia(veh->x, veh->y)) {
                cmd.apply_flags |= CAVE_AIRPORT_FLYOVER;
                st->flyover_requests++;
            }
            if (st->quiet_passengers && now_us >= st->collision_until_us) {
                cmd.apply_flags |= CAVE_QUIET_PASSENGERS;
                if (now_us < st->takeoff_reaction_until_us)
                    cmd.apply_flags |= CAVE_TAKEOFF_REACTION;
            }
        }

        st->car.heading = new_heading;
        st->car.pitch = new_pitch;
        st->car.bank = new_bank;
        st->car.velocity = new_vel;
        if (st->has_cmd_vel) {
            st->prev_cmd_vx = st->cmd_vx;
            st->prev_cmd_vy = st->cmd_vy;
            st->prev_cmd_vz = st->cmd_vz;
            st->has_prev_cmd_vel = true;
        }
        st->cmd_vx = new_vel.x;
        st->cmd_vy = new_vel.y;
        st->cmd_vz = new_vel.z;
        st->prev_z_nudge = z_nudge;
        st->has_cmd_vel = true;
    } else if (!ground_repeat_hold) {
        st->has_cmd_vel = false;
        st->has_prev_cmd_vel = false;
    }

    if (now_us < st->repair_until_us &&
        (st->last_repair_us == 0 || now_us - st->last_repair_us >= 100000u)) {
        cmd.apply_flags |= CAVE_APPLY_REPAIR;
        st->last_repair_us = now_us;
    }

    tick_npc_floaters(st, veh, nearby_npcs, nearby_count, fwd_speed, input_dt, &cmd);

    Basis final_axes = flight_basis(&st->car);
    st->forward_mps = vec_dot(st->car.velocity, final_axes.forward);
    st->vertical_mps = st->car.velocity.z;
    return cmd;
}
