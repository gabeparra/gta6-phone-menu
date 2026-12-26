// Script-thread implementation. Included once by game_cave.c and by the
// host fixture with a recording native dispatcher. No external data in .cave.
#ifndef CAVE_POWERS_H
#define CAVE_POWERS_H
#include "cave_weather.h"

static __attribute__((noinline))
uint64_t entity_call(uint64_t base, uint64_t rva, const uint64_t guid[2],
                     uint32_t argc, uint64_t a, uint64_t b)
{
    uint64_t args[7], ret[4];
    cave_zero_u64(args, 7);
    args[0] = guid[0];
    args[1] = guid[1];
    args[2] = a;
    args[3] = b;
    native_call(base, rva, args, argc, ret);
    return ret[0];
}

static void scalar_call(uint64_t base, uint64_t rva, uint32_t value)
{
    uint64_t arg = value, ret[4];
    native_call(base, rva, &arg, 1, ret);
}

static __attribute__((noinline))
void set_velocity(uint64_t base, const uint64_t guid[2], float x, float y, float z)
{
    entity_call(base, GTA6_NAT_SET_ENT_VELOCITY, guid, 4, pack_f32_pair(x, y), f32_bits(z));
}

static void get_velocity(uint64_t base, const uint64_t guid[2], float v[3])
{
    uint64_t args[3] = {guid[0], guid[1], 0}, ret[4];
    native_call(base, GTA6_NAT_GET_ENT_VELOCITY, args, 3, ret);
    v[0] = power_float((uint32_t)ret[0]);
    v[1] = power_float((uint32_t)(ret[0] >> 32));
    v[2] = power_float((uint32_t)ret[1]);
}

static __attribute__((noinline))
void release_variation(uint64_t base, PowerVariation *var)
{
    if (var->request[0]) {
        ((PedVarRelFn)(base + GTA6_RVA_PED_VAR_RELEASE))(var->request);
        cave_zero_u64(var->request, 2);
    }
}

static __attribute__((noinline))
bool request_variation(uint64_t base, PowerVariation *var, uint64_t model, uint32_t key)
{
    PedVarRet result = ((PedVarLookupFn)(base + GTA6_RVA_PED_VAR_LOOKUP))(model, key);
    if (!(uint32_t)result.a) return false;
    var->request[0] = result.a;
    var->request[1] = (uint32_t)result.b;
    cave_zero_u8(var->aux, sizeof(var->aux));
    PedVarOptions options;
    cave_zero_u64(options.words, 8);
    ((PedVarReqFn)(base + GTA6_RVA_PED_VAR_REQUEST))(var->request, 0, var->aux, options);
    return true;
}

// Select an existing complete outfit, never assemble pieces or write inventory.
// 61093..6110f probes the model-key map, a2651 loads the key at row * 32.
static __attribute__((noinline))
uint32_t choose_outfit(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped)
{
    uint64_t info = *(const uint64_t *)(ped + GTA6_ENT_MODEL_INFO_OFF);
    st->dbg[DBG_OUTFIT] = 1;
    if (!info || !vma_r(s, info, GTA6_MODEL_OUTFIT_KEY_OFF + 4)) return 0;
    uint64_t model = *(const uint64_t *)(info + GTA6_MODEL_INFO_HASH_OFF);
    st->dbg[DBG_OUTFIT] = 2;
    if (model != GTA6_STORY_MODEL_A && model != GTA6_STORY_MODEL_B) return 0;
    uint32_t key = *(const uint32_t *)(info + GTA6_MODEL_OUTFIT_KEY_OFF);
    uint64_t map = *(const uint64_t *)(s->eboot_base + GTA6_RVA_OUTFIT_TABLE_PTR);
    st->dbg[DBG_OUTFIT] = 3u | (!key ? 0x100u : 0u) | (!map ? 0x200u : 0u);
    st->dbg[DBG_AUX0] = key;
    if (!key || !map || !vma_r(s, map, 16)) return 0;
    uint32_t cap = *(const uint32_t *)map;
    uint64_t slots = *(const uint64_t *)(map + 8);
    st->dbg[DBG_OUTFIT] = 4;
    st->dbg[DBG_AUX1] = cap;
    if (!cap || cap > 65536u || (cap & (cap - 1)) || !slots || !vma_r(s, slots, cap * 24u))
        return 0;
    st->dbg[DBG_OUTFIT] = 5;
    for (uint32_t i = 0; i < cap; ++i) {
        uint64_t slot = slots + 24u * ((key + i) & (cap - 1u));
        uint32_t found = *(const uint32_t *)slot;
        if (!found) return 0;
        if (found != key) continue;
        uint32_t count = *(const uint32_t *)(slot + 12);
        uint64_t rows = *(const uint64_t *)(slot + 16);
        st->dbg[DBG_OUTFIT] = 6;
        st->dbg[DBG_AUX1] = count;
        if (!count || count > 4096 || !rows || !vma_r(s, rows, count * 32u)) return 0;
        st->dbg[DBG_OUTFIT] = 7;
        uint32_t start = (uint32_t)(st->script_us ^ (st->script_us >> 17)) % count;
        for (uint32_t j = 0; j < count; ++j) {
            uint32_t choice = *(const uint32_t *)(rows + 32u * ((start + j) % count));
            if (choice && (count == 1 || choice != st->last_outfit)) {
                st->outfit_model = model;
                st->dbg[DBG_OUTFIT] = 8;
                return choice;
            }
        }
        break;
    }
    return 0;
}

static void apply_outfit(uint64_t base, StreamIpcBlock *st, PowerState *p)
{
    uint64_t ret[4];
    native_call(base, GTA6_NAT_PED_VAR_READY, st->outfit.request, 2, ret);
    if (!(ret[0] & 1)) return;
    uint64_t args[5] = {p->owner[0], p->owner[1], st->outfit.request[0], st->outfit.request[1], 0};
    native_call(base, GTA6_NAT_APPLY_PED_VARIATION, args, 5, ret);
    if (ret[0] & 1) st->last_outfit = p->value;
    release_variation(base, &st->outfit);
    p->deadline_us = 0;
}

static __attribute__((noinline))
void clear_animals(PhoneShared *s, StreamIpcBlock *st)
{
    for (unsigned i = 0; i < 4; ++i) {
        if (st->animal_guids[i][0] || st->animal_guids[i][1])
            delete_temp_ped(s, st->animal_guids[i]);
    }
    release_variation(s->eboot_base, &st->animal);
    if (st->animal_requested) {
        uint64_t args[2], ret[4];
        args[0] = GTA6_DOG_MODEL_HASH;
        args[1] = 0;
        native_call(s->eboot_base, GTA6_NAT_RELEASE_MODEL, args, 2, ret);
    }
    st->animal_requested = st->animal_count = 0;
}

static __attribute__((noinline))
void rain_animals(PhoneShared *s, StreamIpcBlock *st, PowerState *p, const uint8_t *ped)
{
    uint64_t base = s->eboot_base, ret[4];
    if (st->animal_count >= p->value || st->animal_count >= 4) return;
    if (!st->animal_requested) {
        uint64_t args[2];
        args[0] = GTA6_DOG_MODEL_HASH;
        args[1] = 0;
        native_call(base, GTA6_NAT_REQUEST_MODEL, args, 2, ret);
        st->animal_requested = 1;
        return;
    }
    if (!native_bool_model(base, GTA6_NAT_HAS_MODEL_LOADED, GTA6_DOG_MODEL_HASH)) return;
    if (!st->animal.request[0]) {
        if (!request_variation(base, &st->animal, GTA6_DOG_MODEL_HASH, 0))
            p->deadline_us = st->script_us;
        return;
    }
    native_call(base, GTA6_NAT_PED_VAR_READY, st->animal.request, 2, ret);
    if (!(ret[0] & 1)) return;
    unsigned i = st->animal_count;
    void *animal = spawn_ped_model(s, st, ped, st->animal_model_idx, st->animal.request[0],
                                   (uint32_t)st->animal.request[1], scalar(5 + 2 * (int)i), scalar(4));
    if (!animal) {
        p->deadline_us = st->script_us;
        return;
    }
    uint64_t *guid = st->animal_guids[i];
    ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(animal, guid, 0);
    if (resolve_guid(base, guid) != animal) {
        cave_zero_u64(guid, 2);
        ((EntityDeleteRawFn)(base + GTA6_RVA_ENTITY_DELETE_RAW))(animal);
        p->deadline_us = st->script_us;
        return;
    }
    ++st->animal_count;
    if (st->animal_count == p->value) release_variation(base, &st->animal);
}

static __attribute__((noinline))
void burst_fx(uint64_t base, const float pos[3], uint32_t type, uint32_t damage,
              uint32_t sound, uint32_t hidden)
{
    uint64_t args[8], ret[4];
    args[0] = pack_f32_pair(pos[0], pos[1]);
    args[1] = f32_bits(pos[2]);
    args[2] = type;
    args[3] = 0;
    args[4] = damage;
    args[5] = sound;
    args[6] = hidden;
    args[7] = 0;
    native_call(base, GTA6_NAT_EXPLOSION_FX, args, 8, ret);
}

// Reuse the lightning gun's blue-white light and zero-damage thunder.
static __attribute__((noinline))
void lightning_flash(uint64_t base, const float point[3])
{
    uint64_t args[7], ret[4];
    args[0] = pack_f32_pair(point[0], point[1]);
    args[1] = f32_bits(point[2] + scalar(2));
    args[2] = 150;
    args[3] = 200;
    args[4] = 255;
    args[5] = args[6] = 0x41400000;
    native_call(base, GTA6_NAT_DRAW_LIGHT, args, 7, ret);
    burst_fx(base, point, 0x15, 0, 1, 0);
}

// Both pulses are spatial. Only use them for the player's Ragdoll Now.
static __attribute__((noinline))
void stumble(uint64_t base, const uint64_t guid[2], const float pos[3], float x, float y)
{
    float hit[3] = {pos[0], pos[1], pos[2] - scalar(1)};
    burst_fx(base, hit, 10, 0, 0, 1);
    float behind = power_float(0x3ee66666);
    hit[0] -= x * behind;
    hit[1] -= y * behind;
    hit[2] = pos[2] - power_float(0x3f333333);
    burst_fx(base, hit, 12, 0x3ca3d70a, 0, 1);
    set_velocity(base, guid, x * scalar(5), y * scalar(5), scalar(2));
}

static __attribute__((noinline))
void wave_hit(uint64_t base, const uint64_t guid[2], const float pos[3],
              float dx, float dy, unsigned strength, bool pedestrian)
{
    float dist = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(dx*dx + dy*dy)));
    if (pedestrian && !strength) {
        // Lift the target clear of ground locomotion before the impulse.
        // Spatial pulses can alarm bystanders and stagger the player.
        float x = dist > 0 ? dx / dist : scalar(1), y = dist > 0 ? dy / dist : 0;
        float speed = scalar(10);
        entity_call(base, GTA6_NAT_CLEAR_PED_TASKS, guid, 4, 0, 0);
        entity_call(base, GTA6_NAT_SET_PED_CAN_RAGDOLL, guid, 3, 1, 0);
        uint64_t args[8], ret[4];
        cave_zero_u64(args, 8);
        args[0] = guid[0];
        args[1] = guid[1];
        args[2] = pack_f32_pair(pos[0], pos[1]);
        args[3] = f32_bits(pos[2] + scalar(3));
        args[4] = GTA6_KEEP_HEADING_BITS;
        native_call(base, GTA6_NAT_SET_ENT_COORDS, args, 8, ret);
        entity_call(base, GTA6_NAT_ACTIVATE_PHYSICS, guid, 2, 0, 0);
        set_velocity(base, guid, x * speed, y * speed, scalar(5));
        entity_call(base, GTA6_NAT_SET_ANGULAR_VELOCITY, guid, 4,
                    pack_f32_pair(y * scalar(-5), x * scalar(5)), 0);
        return;
    }
    if (!(dist > 0)) return;
    if (pedestrian) {
        float feet[3] = {pos[0], pos[1], pos[2] - scalar(1)};
        burst_fx(base, feet, 10, 0, 0, 1);
    } else {
        entity_call(base, GTA6_NAT_ACTIVATE_PHYSICS, guid, 2, 0, 0);
    }
    float speed = scalar((int)strength) / scalar(pedestrian ? 20 : 7);
    float lift = scalar((int)strength) / scalar(pedestrian ? 40 : 16);
    set_velocity(base, guid, dx / dist * speed, dy / dist * speed, lift);
}

static __attribute__((noinline))
void spinout(uint64_t base, const uint8_t *car, const uint64_t guid[2], unsigned strength)
{
    const float *right = (const float *)(car + GTA6_ENT_XFORM_OFF);
    const float *up = right + 8;
    float v[3];
    get_velocity(base, guid, v);
    // Keep forward momentum and vertical motion. The brief side slip comes
    // from the impulse itself, so there is no tyre or handling state to undo.
    float slip = scalar((int)strength) / scalar(12);
    float spin = scalar((int)strength) / scalar(30);
    entity_call(base, GTA6_NAT_ACTIVATE_PHYSICS, guid, 2, 0, 0);
    set_velocity(base, guid, v[0] + right[0]*slip, v[1] + right[1]*slip, v[2]);
    entity_call(base, GTA6_NAT_SET_ANGULAR_VELOCITY, guid, 4,
                pack_f32_pair(up[0]*spin, up[1]*spin), f32_bits(up[2]*spin));
}

static __attribute__((noinline))
void trick_impulse(uint64_t base, const uint8_t *car, const uint64_t guid[2], uint32_t trick)
{
    if (trick >= TRICK_COUNT) return;
    float v[3];
    get_velocity(base, guid, v);
    float lift = scalar(trick == TRICK_WHEELIE ? 1 : trick == TRICK_360 ? 6 : 9);
    set_velocity(base, guid, v[0], v[1], v[2] + lift);
    const float *axis = (const float *)(car + GTA6_ENT_XFORM_OFF + (trick == TRICK_360 ? 32 : 0));
    float spin = scalar(trick == TRICK_FRONTFLIP ? -9 : trick == TRICK_WHEELIE ? 4 : 9);
    entity_call(base, GTA6_NAT_SET_ANGULAR_VELOCITY, guid, 4,
                pack_f32_pair(axis[0] * spin, axis[1] * spin), f32_bits(axis[2] * spin));
}

static __attribute__((noinline))
void vehicle_once(uint64_t base, StreamPower id, const uint64_t guid[2], const uint8_t *car, uint32_t value)
{
    if (id == SP_REPAIR_VEHICLE) {
        entity_call(base, GTA6_NAT_SET_ENGINE_HEALTH, guid, 3, 0x3F800000, 0);
        entity_call(base, GTA6_NAT_REPAIR_BODY, guid, 3, 0x3F800000, 0);
        entity_call(base, GTA6_NAT_REPAIR_PARTS, guid, 3, 0x3F800000, 0);
        for (uint32_t i = 0; i < 8; ++i)
            entity_call(base, GTA6_NAT_FIX_TYRE, guid, 3, i, 0);
        entity_call(base, GTA6_NAT_FIX_ENGINE, guid, 3, 0, 0);
        entity_call(base, GTA6_NAT_FIX_VEHICLE, guid, 2, 0, 0);
    } else if (id == SP_CLEAN_VEHICLE) {
        entity_call(base, GTA6_NAT_WASH_VEHICLE, guid, 2, 0, 0);
    } else if (id == SP_FLIP_VEHICLE) {
        entity_call(base, GTA6_NAT_UPRIGHT_VEHICLE, guid, 5, 1, 0);
    } else if (id == SP_EXPLODE_VEHICLE) {
        entity_call(base, GTA6_NAT_EXPLODE_VEHICLE, guid, 6, 1, 0);
    } else if (id == SP_BURST_TYRES) {
        uint64_t args[9], ret[4];
        cave_zero_u64(args, 9);
        args[0] = guid[0];
        args[1] = guid[1];
        args[2] = GTA6_TYRE_DAMAGE_HASH;
        args[3] = 0x3F800000;
        args[4] = 1;
        native_call(base, GTA6_NAT_DAMAGE_VEH_PART, args, 9, ret);
    } else if (id == SP_VEHICLE_SPINOUT) {
        spinout(base, car, guid, value);
    } else if (id == SP_CAR_TRICK) {
        trick_impulse(base, car, guid, value);
    }
}


static bool car_power(StreamPower id)
{
    return (id >= SP_REPAIR_VEHICLE && id <= SP_RAINBOW_NEON && id != SP_SEATBELT) ||
           id == SP_TOP_SPEED_BOOST || id == SP_VEHICLE_STANCE || id == SP_VEHICLE_WRAP ||
           id == SP_VEHICLE_SPINOUT;
}

static bool live_entity(PhoneShared *s, const uint8_t *ent, uint32_t type)
{
    if (!ent || !vma_r(s, (uintptr_t)ent, 0xA0) || ent[GTA6_ENT_TYPE_OFF] != type) return false;
    uint32_t handle = handle_of(ent);
    return handle && (handle & 0x1ffffu) != 0x1ffffu;
}

static __attribute__((noinline))
bool eligible_car(PhoneShared *s, const StreamVehSnap *car, bool allow_driver)
{
    uint8_t *ent = resolve_guid(s->eboot_base, car->guid);
    if ((uintptr_t)ent != car->ptr || !live_entity(s, ent, GTA6_HANDLE_TYPE_VEHICLE) ||
        handle_of(ent) != (uint32_t)(car->id >> 32)) return false;
    uint8_t *seats = ((GetCompFn)(s->eboot_base + GTA6_RVA_VEH_GET_SEATS))(handle_of(ent));
    if (!seats || !vma_r(s, (uintptr_t)seats, GTA6_SEATS_HANDLES_OFF + 64)) return false;
    const uint32_t *handles = (const uint32_t *)(seats + GTA6_SEATS_HANDLES_OFF);
    for (unsigned i = 0; i < 16; ++i) {
        if ((handles[i] & 0x1ffffu) == 0x1ffffu) continue;
        // Only the road effects may move a lone ambient driver.
        if (!allow_driver || i || !handles[i] || handles[i] == s->ped_handle) return false;
    }
    return true;
}

static bool empty_car(PhoneShared *s, const StreamVehSnap *car)
{
    return eligible_car(s, car, false);
}

#include "cave_sandbox.h"

static __attribute__((noinline))
void stop_power(PhoneShared *s, StreamIpcBlock *st, StreamPower id)
{
    PowerState *p = &st->powers[id];
    if (!p->deadline_us) return;
    p->deadline_us = 0;
    if (id >= SP_VEHICLE_WRAP) {
        sandbox_stop(s, st, id);
        return;
    }
    uint64_t base = s->eboot_base;
    if (id == SP_RANDOM_OUTFIT) release_variation(base, &st->outfit);
    if (id == SP_RAINING_ANIMALS) clear_animals(s, st);
    if (id == SP_SLOW_MOTION) scalar_call(base, GTA6_NAT_SET_TIME_SCALE, 0x3f800000);
    if (id == SP_BLACKOUT) scalar_call(base, GTA6_NAT_BLACKOUT, p->saved);
    if (id == SP_DRUNK_MODE && p->applied) {
        scalar_call(base, GTA6_NAT_STOP_CAM_SHAKE, 1);
        cave_arm_rumble_stop(s, 12u);
    }
    // Always undo globals. Entity restores require the original live GUID.
    uint8_t *ent = resolve_guid(base, p->owner);
    if (!live_entity(s, ent, car_power(id) ? GTA6_HANDLE_TYPE_VEHICLE : GTA6_HANDLE_TYPE_PED)) return;
    if (id == SP_DRUNK_MODE) {
        entity_call(base, GTA6_NAT_SET_DRUNK, p->owner, 4, 0, 0);
    } else if (id == SP_INVISIBLE_PLAYER && p->saved) {
        entity_call(base, GTA6_NAT_SET_VISIBLE, p->owner, 3, 1, 0);
    } else if (id == SP_INFINITE_AMMO) {
        entity_call(base, GTA6_NAT_INFINITE_AMMO, p->owner, 3, 0, 0);
        entity_call(base, GTA6_NAT_NO_RELOAD, p->owner, 3, 0, 0);
    } else if (id == SP_KILL_ENGINE) {
        // Don't undo a repair made during the timer.
        if ((uint32_t)entity_call(base, GTA6_NAT_GET_ENGINE_HEALTH, p->owner, 2, 0, 0) == 0)
            entity_call(base, GTA6_NAT_SET_ENGINE_HEALTH, p->owner, 3, p->saved, 0);
    } else if (id == SP_VEHICLE_GOD) {
        bool keep = (st->keep_flags & KEEP_VEH_GOD) && s->veh_valid && s->veh_ptr == (uintptr_t)ent;
        if (!keep) ((SetEntFlagFn)(base + GTA6_RVA_SET_ENTITY_FLAG))(ent, GTA6_ENT_FLAG_VEH_GOD, 0);
    } else if (id == SP_SEATBELT) {
        entity_call(base, GTA6_NAT_SET_SEATBELT, p->owner, 3, !!(st->keep_flags & KEEP_PED_GOD), 0);
        entity_call(base, GTA6_NAT_SET_PED_FLAG, p->owner, 4, 3, p->saved);
    }
}

static __attribute__((noinline))
void begin_timed(PhoneShared *s, StreamIpcBlock *st, StreamPower id, PowerState *p, uint8_t *ent)
{
    uint64_t base = s->eboot_base, ret[4];
    p->saved = p->applied = 0;
    if (id == SP_DRUNK_MODE) {
        entity_call(base, GTA6_NAT_SET_DRUNK, p->owner, 4, 1, 0x3f800000);
        native_call(base, GTA6_NAT_CAM_SHAKING, 0, 0, ret);
        if (!(ret[0] & 1)) {
            uint64_t args[2];
            args[0] = GTA6_DRUNK_CAM_HASH;
            args[1] = 0x3f800000;
            native_call(base, GTA6_NAT_SHAKE_CAM, args, 2, ret);
            p->applied = 1;
        }
    } else if (id == SP_SLOW_MOTION) {
        if (p->value < 0x3dcccccdu || p->value > 0x3f800000u) p->deadline_us = 0;
        else scalar_call(base, GTA6_NAT_SET_TIME_SCALE, p->value);
    } else if (id == SP_INVISIBLE_PLAYER) {
        p->saved = native_bool_guid(base, GTA6_NAT_IS_VISIBLE, p->owner);
        if (p->saved) entity_call(base, GTA6_NAT_SET_VISIBLE, p->owner, 3, 0, 0);
    } else if (id == SP_INFINITE_AMMO) {
        entity_call(base, GTA6_NAT_INFINITE_AMMO, p->owner, 3, 1, 0);
        entity_call(base, GTA6_NAT_NO_RELOAD, p->owner, 3, 1, 0);
    } else if (id == SP_KILL_ENGINE) {
        p->saved = (uint32_t)entity_call(base, GTA6_NAT_GET_ENGINE_HEALTH, p->owner, 2, 0, 0);
        if (!p->saved || p->saved > 0x3f800000u) p->deadline_us = 0;
        else entity_call(base, GTA6_NAT_SET_ENGINE_HEALTH, p->owner, 3, 0, 0);
    } else if (id == SP_VEHICLE_GOD) {
        ((SetEntFlagFn)(base + GTA6_RVA_SET_ENTITY_FLAG))(ent, GTA6_ENT_FLAG_VEH_GOD, 1);
    } else if (id == SP_SEATBELT) {
        p->saved = entity_call(base, GTA6_NAT_GET_PED_FLAG, p->owner, 3, 3, 0) & 1;
        entity_call(base, GTA6_NAT_SET_SEATBELT, p->owner, 3, 1, 0);
        entity_call(base, GTA6_NAT_SET_PED_FLAG, p->owner, 4, 3, 1);
    } else if (id == SP_BLACKOUT) {
        p->saved = !*(const volatile uint8_t *)(base + GTA6_RVA_LIGHTS_ENABLED);
        scalar_call(base, GTA6_NAT_BLACKOUT, 1);
    } else if (id == SP_RAINING_ANIMALS) {
        st->animal_model_idx = st->requests[id].model_idx;
        if (!p->value || p->value > 4 || !st->animal_model_idx || st->dog_state || st->dog_swapped)
            p->deadline_us = 0;
    }
}

static __attribute__((noinline))
void start_power(PhoneShared *s, StreamIpcBlock *st, StreamPower id, uint8_t *ped,
                 const uint64_t guid[2], const float pos[3], bool on_foot)
{
    uint64_t base = s->eboot_base, ret[4];
    PowerState *p = &st->powers[id];
    const PowerRequest *req = &st->requests[id];
    uint32_t ms = req->duration_ms;
    p->value = req->value;
    if (id >= SP_SHOCKWAVE && id <= SP_VEHICLE_SPINOUT) {
        if (ms || !valid_chaos_value(id, p->value)) return;
        if (id != SP_VEHICLE_SPINOUT) {
            scan_peds(s, st, ped, p->value);
            // Defer the vehicle half to the fresh scan later in this tick.
            if (id == SP_SHOCKWAVE) p->applied = 1;
            return;
        }
    }
    if (id == SP_MOON_GRAVITY) {
        if (ms > 60000u) return;
        p->applied = 0;
    }
    uint8_t *ent = ped;
    if (car_power(id)) {
        uint64_t args[3] = {guid[0], guid[1], 0};
        native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3, ret);
        if (id == SP_VEHICLE_WRAP) {
            p->applied = 0;
            st->dbg[DBG_PAINT] = 0x80000u | (!(ret[0] | ret[1]) ? 0x2000u : 0u);
        }
        if (!(ret[0] | ret[1]) && (id == SP_VEHICLE_WRAP || id == SP_REPAIR_VEHICLE || id == SP_CLEAN_VEHICLE ||
            id == SP_FLIP_VEHICLE || id == SP_EXPLODE_VEHICLE))
            native_call(base, GTA6_NAT_GET_LAST_VEHICLE, 0, 0, ret);
        ent = resolve_guid(base, ret);
        if (!live_entity(s, ent, GTA6_HANDLE_TYPE_VEHICLE)) {
            if (id == SP_VEHICLE_WRAP) st->dbg[DBG_PAINT] |= 1u;
            return;
        }
        guid = ret;
        if (id == SP_VEHICLE_WRAP) {
            wrap_vehicle(s, st, guid, ent);
            return;
        }
        if (id != SP_VEHICLE_STANCE && id != SP_TOP_SPEED_BOOST && id != SP_KILL_ENGINE && id != SP_VEHICLE_GOD &&
            id != SP_NEON_UNDERGLOW && id != SP_RAINBOW_NEON) {
            if (id == SP_REPAIR_VEHICLE || id == SP_EXPLODE_VEHICLE)
                stop_power(s, st, SP_KILL_ENGINE);
            vehicle_once(base, id, guid, ent, p->value);
            return;
        }
    } else if (id == SP_RANDOM_OUTFIT) {
        st->dbg[DBG_OUTFIT] = 12;
        if (st->dog_swapped || st->dog_state) return;
        uint32_t key = choose_outfit(s, st, ped);
        if (!key) return;
        if (!request_variation(base, &st->outfit, st->outfit_model, key)) { st->dbg[DBG_OUTFIT] = 9; return; }
        st->dbg[DBG_OUTFIT] = 10;
        p->value = key;
        ms = 5000; // load deadline, not an inventory change
    } else if (id == SP_SYNC_CLOCK) {
        if (p->value < 1440) {
            uint64_t args[4] = {p->value / 60, p->value % 60, 0, 0};
            st->time_freeze_on = 0;
            native_call(base, GTA6_NAT_SET_CLOCK_TIME, args, 4, ret);
        }
        return;
    } else if (id == SP_RAGDOLL_NOW) {
        if (on_foot && st->no_ragdoll_deadline_us <= st->script_us && !st->powers[SP_PED_GOD_MODE].deadline_us &&
            !(st->keep_flags & KEEP_PED_GOD) &&
            !st->powers[SP_FORCEFIELD].deadline_us) {
            const float *fwd = (const float *)(ped + GTA6_ENT_XFORM_OFF + 16);
            stumble(base, guid, pos, fwd[0], fwd[1]);
        }
        return;
    } else if (id == SP_SUICIDE) {
        entity_call(base, GTA6_NAT_SET_HEALTH_ZERO, guid, 7, 0, 0);
        return;
    }
    if (!ms || ms > 120000) return;
    p->owner[0] = guid[0];
    p->owner[1] = guid[1];
    p->deadline_us = st->script_us + (uint64_t)ms * 1000;
    if (id >= SP_VEHICLE_WRAP) sandbox_begin(s, st, id, pos, ent);
    else begin_timed(s, st, id, p, ent);
}


static __attribute__((noinline))
void movement_boost(uint64_t base, const uint64_t guid[2], bool swim)
{
    // Per-frame only. Cap speed, keep direction and the game's vertical motion.
    float v[3];
    get_velocity(base, guid, v);
    float speed = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(v[0]*v[0] + v[1]*v[1])));
    float cap = scalar(swim ? 8 : 16);
    if (speed > power_float(0x3f000000) && speed < cap)
        set_velocity(base, guid, v[0] * (cap / speed), v[1] * (cap / speed), v[2]);
}

static __attribute__((noinline))
void draw_neon(PhoneShared *s, const uint8_t *car, uint32_t phase)
{
    float pos[3];
    read_pos(s, car, pos);
    const float *fwd = (const float *)(car + GTA6_ENT_XFORM_OFF + 16);
    const float *up = fwd + 4;
    float drop = power_float(0xbecccccd);
    uint64_t args[7], ret[4];
    for (unsigned c = 0; c < 3; ++c) {
        unsigned t = (phase + c * 256u) % 768u;
        args[2 + c] = t < 256 ? 255 - t : t < 512 ? 0 : t - 512;
    }
    args[5] = 0x40600000;
    args[6] = 0x40c00000;
    for (int side = -1; side <= 1; side += 2) {
        float d = scalar(side);
        args[0] = pack_f32_pair(pos[0] + d*fwd[0] + drop*up[0], pos[1] + d*fwd[1] + drop*up[1]);
        args[1] = f32_bits(pos[2] + d*fwd[2] + drop*up[2]);
        native_call(s->eboot_base, GTA6_NAT_DRAW_LIGHT, args, 7, ret);
    }
}

// A small takeoff followed by a slow descent, without changing the game's
// global gravity. Once the timer stops, normal acceleration resumes unaided.
static __attribute__((noinline))
void moon_pulse(uint64_t base, const uint64_t guid[2], bool launch)
{
    float v[3];
    get_velocity(base, guid, v);
    float z = scalar(launch ? 6 : -2);
    if (v[2] < z) set_velocity(base, guid, v[0], v[1], z);
}

static bool road_effects(const StreamIpcBlock *st)
{
    return CHAOS_SLOT(st, SP_TRAFFIC_TURBO).deadline_us ||
           CHAOS_SLOT(st, SP_CROWD_FRENZY).deadline_us ||
           CHAOS_SLOT(st, SP_STORM_BURST).deadline_us;
}

static __attribute__((noinline))
void traffic_power(PhoneShared *s, StreamIpcBlock *st, const float pos[3], const float fwd[3])
{
    bool pull = st->powers[SP_BLACK_HOLE].deadline_us != 0;
    bool push = st->powers[SP_FORCEFIELD].deadline_us != 0;
    PowerState *wave = &st->powers[SP_SHOCKWAVE];
    uint32_t pulse = wave->applied ? wave->value : 0;
    wave->applied = 0;
    bool moon = st->powers[SP_MOON_GRAVITY].deadline_us != 0;
    bool zero_g = st->powers[SP_NO_GRAVITY_NEARBY].deadline_us != 0;
    bool road = !pulse && !pull && !push && !moon && !zero_g;
    if (road && !road_effects(st)) return;
    unsigned radius = pulse ? pulse >> 16 : 30;
    float ahead = scalar(pull ? 10 : 0);
    unsigned moved = 0;
    for (unsigned i = 0; i < st->veh_count && i < STREAM_IPC_MAX_VEHS && moved < 6; ++i) {
        const StreamVehSnap *car = &st->vehs[i];
        if (car->protected_vehicle || car->occupied_by_player || car->last_vehicle || car->passengers)
            continue;
        float dx = car->pos[0] - pos[0], dy = car->pos[1] - pos[1], dz = car->pos[2] - pos[2];
        float r2 = dx*dx + dy*dy + dz*dz;
        if (!(r2 < scalar(radius * radius)) || (road && (!car->grounded || r2 < scalar(9))) ||
            !eligible_car(s, car, road)) continue;
        if (pulse) {
            wave_hit(s->eboot_base, car->guid, car->pos, dx, dy, pulse & 0xffffu, false);
            ++moved;
            continue;
        }
        if (moon && !pull && !push && !zero_g) {
            if (car->grounded)
                entity_call(s->eboot_base, GTA6_NAT_ACTIVATE_PHYSICS, car->guid, 2, 0, 0);
            moon_pulse(s->eboot_base, car->guid, car->grounded);
            ++moved;
            continue;
        }
        float vx = 0, vy = 0, vz = scalar(3);
        if (road) {
            const float *axis = (const float *)(car->ptr + GTA6_ENT_XFORM_OFF + 16);
            const ChaosSlot *turbo = &CHAOS_SLOT(st, SP_TRAFFIC_TURBO);
            bool panic = CHAOS_SLOT(st, SP_CROWD_FRENZY).deadline_us != 0;
            bool gust = CHAOS_SLOT(st, SP_STORM_BURST).deadline_us != 0;
            float speed = scalar(turbo->deadline_us ? turbo->active_value : panic ? 23 : 8);
            int drift = (panic ? 9 : 0) + (gust ? 14 : 0);
            float side = scalar(dx*axis[1] < dy*axis[0] ? -drift : drift);
            vx = axis[0]*speed + axis[1]*side;
            vy = axis[1]*speed - axis[0]*side;
            vz = scalar(gust ? 6 : 0);
        } else if (pull || push) {
            dx -= fwd[0] * ahead;
            dy -= fwd[1] * ahead;
            dz -= scalar(pull ? 4 : 0);
            float dist = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(dx*dx + dy*dy + dz*dz)));
            float k = scalar(pull ? -12 : 14) / (dist > scalar(2) ? dist : scalar(2));
            vx = dx*k;
            vy = dy*k;
            if (pull) vz = dz*k;
        } else {
            float v[3];
            get_velocity(s->eboot_base, car->guid, v);
            vx = v[0];
            vy = v[1];
        }
        entity_call(s->eboot_base, GTA6_NAT_ACTIVATE_PHYSICS, car->guid, 2, 0, 0);
        set_velocity(s->eboot_base, car->guid, vx, vy, vz);
        ++moved;
    }
}

static __attribute__((noinline))
void run_power(PhoneShared *s, StreamIpcBlock *st, StreamPower id, const uint8_t *ped,
               const float pos[3], bool on_foot, bool in_water)
{
    uint64_t base = s->eboot_base;
    PowerState *p = &st->powers[id];
    if (id == SP_MOON_GRAVITY) {
        if (on_foot && !in_water && !st->drop_until && !st->wp_active &&
            (!p->applied || !(st->script_ticks & 3u))) {
            bool air = native_bool_guid(base, GTA6_NAT_IS_ENT_IN_AIR, p->owner);
            if (air || !p->applied) moon_pulse(base, p->owner, !air);
            p->applied = 1;
        }
    } else if (id >= SP_VEHICLE_WRAP) {
        sandbox_step(s, st, id, pos, on_foot);
    } else if (id == SP_RANDOM_OUTFIT) {
        if (st->dog_state || st->dog_swapped)
            stop_power(s, st, id);
        else apply_outfit(base, st, p);
    } else if (id == SP_RAINING_ANIMALS) {
        if (st->dog_state || st->dog_swapped) stop_power(s, st, id);
        else rain_animals(s, st, p, ped);
    } else if (id == SP_SLOW_MOTION && st->script_ticks % 30 == 0) {
        scalar_call(base, GTA6_NAT_SET_TIME_SCALE, p->value);
    } else if (id == SP_DRUNK_MODE && st->script_ticks % 150 == 0) {
        entity_call(base, GTA6_NAT_SET_DRUNK, p->owner, 4, 1, 0x3f800000);
    } else if (id == SP_INFINITE_AMMO && st->script_ticks % 30 == 9) {
        entity_call(base, GTA6_NAT_INFINITE_AMMO, p->owner, 3, 1, 0);
        entity_call(base, GTA6_NAT_NO_RELOAD, p->owner, 3, 1, 0);
    } else if (id == SP_INFINITE_STAMINA) {
        entity_call(base, GTA6_NAT_REFILL_STAMINA, p->owner, 3, 0x3f800000, 0);
    } else if (id == SP_SUPER_RUN && on_foot && !in_water &&
               native_bool_guid(base, GTA6_NAT_IS_RUNNING, p->owner) &&
               !native_bool_guid(base, GTA6_NAT_IS_ENT_IN_AIR, p->owner)) {
        movement_boost(base, p->owner, false);
    } else if (id == SP_FAST_SWIM && on_foot && in_water) {
        movement_boost(base, p->owner, true);
    } else if (id == SP_EVERYONE_FLEES) {
        entity_call(base, GTA6_NAT_EVERYONE_FLEES, p->owner, 2, 0, 0);
    } else if (id == SP_GHOST_TOWN) {
        scalar_call(base, GTA6_NAT_PED_DENSITY_A, 0);
        scalar_call(base, GTA6_NAT_PED_DENSITY_B, 0);
        scalar_call(base, GTA6_NAT_PED_DENSITY_C, 0);
        scalar_call(base, GTA6_NAT_TRAFFIC_DENSITY, 0);
    } else if (id == SP_BLACKOUT && (st->script_ticks % 60) == 0) {
        scalar_call(base, GTA6_NAT_BLACKOUT, 1);
    } else if (id == SP_NEON_UNDERGLOW || id == SP_RAINBOW_NEON) {
        const uint8_t *car = resolve_guid(base, p->owner);
        if (live_entity(s, car, GTA6_HANDLE_TYPE_VEHICLE))
            draw_neon(s, car, id == SP_RAINBOW_NEON ? st->script_ticks * 6 : 384);
    } else if (id == SP_FIREWORKS && p->applied++ % 8 == 0) {
        const float *right = (const float *)(ped + GTA6_ENT_XFORM_OFF);
        const float *fwd = right + 4;
        uint32_t seed = (uint32_t)(st->script_us ^ (st->script_us >> 13));
        float ahead = scalar(14 + (int)(seed % 11));
        float side = scalar((int)((seed >> 6) % 13) - 6);
        float dx = ahead*fwd[0] + side*right[0], dy = ahead*fwd[1] + side*right[1];
        float dz = scalar(6 + (int)((seed >> 11) % 8));
        if (dx*dx + dy*dy + dz*dz >= scalar(144)) {
            float sky[3] = {pos[0] + dx, pos[1] + dy, pos[2] + dz};
            burst_fx(base, sky, 5u, 0x3f800000u, 1u, 0u);
        }
    }
}

// Leave UINT64_MAX exclusively for permanent powers, even at the clock limit.
static inline uint64_t finite_deadline(uint64_t now, uint64_t us)
{
    return us >= UINT64_MAX - now ? UINT64_MAX - 1 : now + us;
}

static inline uint64_t legacy_deadline(uint64_t now, uint64_t ms)
{
    if (!ms || ms == UINT64_MAX) return ms;
    if (ms > 300000) ms = 300000;
    return finite_deadline(now, ms * UINT64_C(1000));
}

static inline uint32_t legacy_total_ms(uint64_t ms)
{
    return ms == UINT64_MAX ? 0 : ms > 300000 ? 300000 : (uint32_t)ms;
}

static inline void legacy_jump(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped,
                               uint64_t ms, bool instant)
{
    uint64_t now = st->script_us, end = st->sjump_deadline_us;
    if (end <= now || !ms) st->sjump_was_jumping = 0;
    st->sjump_instant = ms && instant;
    if (!ms) {
        st->sjump_deadline_us = 0;
        if (!st->drop_until) temporary_no_fall(s->eboot_base, st, ped, false);
        return;
    }
    if (ms > 60000) ms = 60000;
    uint64_t cap = finite_deadline(now, UINT64_C(120000000));
    end = finite_deadline(end > now ? end : now, ms * UINT64_C(1000));
    uint64_t prev = st->sjump_deadline_us;
    st->sjump_deadline_us = end < cap ? end : cap;
    // A second jump extends the existing countdown, capped at 120 s left.
    uint64_t added = st->sjump_deadline_us - (prev > now ? prev : now);
    st->sjump_total_ms = (prev > now ? st->sjump_total_ms : 0) + (uint32_t)(added / 1000u);
    temporary_no_fall(s->eboot_base, st, ped, true);
}

static inline void legacy_ragdoll(uint64_t base, StreamIpcBlock *st, const uint64_t guid[2], bool block)
{
    entity_call(base, GTA6_NAT_SET_PED_CAN_RAGDOLL, guid, 3, !block, 0);
    st->no_ragdoll_on = block;
}

static inline void legacy_rainbow(StreamIpcBlock *st, uint64_t ms)
{
    st->rainbow_deadline_us = legacy_deadline(st->script_us, ms);
    st->rainbow_total_ms = legacy_total_ms(ms);
    st->rainbow_next_us = ms ? st->script_us : 0;
}

static inline bool legacy_active(volatile uint64_t *deadline, uint64_t now)
{
    uint64_t end = *deadline;
    if (!end) return false;
    if (end == UINT64_MAX || now < end) return true;
    *deadline = 0;
    return false;
}

#include "cave_wanted.h"

static inline void legacy_tick(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped,
                               const uint64_t guid[2], bool on_foot)
{
    uint64_t base = s->eboot_base, now = st->script_us;
    bool valid = (guid[0] | guid[1]) != 0;
    bool refresh = st->script_ticks % 30u == 0;
    if (legacy_active(&st->sjump_deadline_us, now)) {
        bool jumping = on_foot && valid && native_bool_guid(base, GTA6_NAT_IS_PED_JUMPING, guid);
        if (on_foot && valid && (st->sjump_instant || (jumping && !st->sjump_was_jumping))) {
            st->sjump_instant = 0;
            float v[3];
            get_velocity(base, guid, v);
            if (st->sjump_vz > v[2]) set_velocity(base, guid, v[0], v[1], st->sjump_vz);
        }
        st->sjump_was_jumping = jumping;
    } else if (st->sjump_nofall_on && !st->drop_until) {
        temporary_no_fall(base, st, ped, false);
    }

    if (legacy_active(&st->never_wanted_deadline_us, now)) {
        if (valid && refresh) refresh_never_wanted(s, st, ped, guid, false);
    } else if (st->never_wanted_saved_max) {
        stop_never_wanted(base, st);
    }
    bool block = legacy_active(&st->no_ragdoll_deadline_us, now);
    if (valid && (block ? refresh : st->no_ragdoll_on))
        legacy_ragdoll(base, st, guid, block);

    if (!legacy_active(&st->rainbow_deadline_us, now)) {
        st->rainbow_next_us = 0;
    } else if (now >= st->rainbow_next_us) {
        // Let each paint finish before submitting another, even after a stall.
        st->rainbow_next_us = finite_deadline(now, UINT64_C(900000));
        uint32_t paint = st->paint_palette[st->rainbow_idx++ & 15u];
        if (valid && paint) {
            uint64_t args[3] = {guid[0], guid[1], 0}, vehicle[4];
            native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3, vehicle);
            if (vehicle[0] | vehicle[1])
                entity_call(base, GTA6_NAT_SET_VEH_PAINT, vehicle, 3, paint, 0);
        }
    }
}

// The script owns both activation and expiry. A clear also drains a request
// that arrived just before gameplay ended, so it cannot reappear later.
static __attribute__((noinline))
void banner_tick(StreamIpcBlock *st, bool clearing)
{
    StreamBannerReq *q = &st->banner_req;
    StreamBannerLive *b = &st->banner;
    uint32_t seq = __atomic_load_n(&q->seq, __ATOMIC_ACQUIRE);
    bool pending = seq != q->ack;
    if (!pending && (!b->deadline_us || (!clearing && st->script_us < b->deadline_us))) return;
    __atomic_add_fetch(&b->seq, 1u, __ATOMIC_ACQ_REL);
    b->deadline_us = 0;
    if (pending) {
        b->pos = q->pos;
        b->font_px = q->font_px;
        for (unsigned i = 0; i < 4; ++i) b->box[i] = q->box[i];
        for (unsigned i = 0; i < sizeof(b->text); ++i) b->text[i] = q->text[i];
        for (unsigned i = 0; i < sizeof(b->html); ++i) b->html[i] = q->html[i];
        if (!clearing && q->duration_us && b->html[0])
            b->deadline_us = finite_deadline(st->script_us, q->duration_us);
        if (!++b->gen) ++b->gen;
    }
    __atomic_add_fetch(&b->seq, 1u, __ATOMIC_RELEASE);
    if (pending) __atomic_store_n(&q->ack, seq, __ATOMIC_RELEASE);
}

static __attribute__((noinline))
void clear_legacy(PhoneShared *s, StreamIpcBlock *st)
{
    uint64_t base = s->eboot_base;
    uint8_t *old = resolve_guid(base, st->legacy_owner);
    if (live_entity(s, old, GTA6_HANDLE_TYPE_PED)) {
        if (st->no_ragdoll_on)
            entity_call(base, GTA6_NAT_SET_PED_CAN_RAGDOLL, st->legacy_owner, 3, 1, 0);
        temporary_no_fall(base, st, old, false);
    }
    if (CHAOS_SLOT(st, SP_STORM_BURST).deadline_us) storm_end(s, st, true);
    else if (st->weather_pinned) weather_release(base, st);
    cave_arm_rumble_stop(s, 12u);
    DESPAWN_CHECK(st).phase = DV_IDLE;
    DESPAWN_RIDE(st).driven_handle = 0;
    DESPAWN_SPOT(st).flags = 0;
    DESPAWN_SPOT(st).model = 0;
    st->wp_active = 0;
    st->drop_until = st->drop_airborne = 0;
    st->no_ragdoll_on = st->sjump_nofall_on = 0;
    stop_never_wanted(base, st);
    st->sjump_deadline_us = st->no_ragdoll_deadline_us = 0;
    st->sjump_instant = st->sjump_was_jumping = 0;
    st->rainbow_deadline_us = st->rainbow_next_us = 0;
    st->time_freeze_on = 0;
    banner_tick(st, true);
    st->motion_ttl = st->light_ttl = 0;
    st->motion_count = st->light_count = 0;
    st->powers[SP_SHOCKWAVE].applied = 0;
    st->scene_fx_kind = 0;
}

// Shared by the legacy boost and jump and by catapult. Never fall back
// to GET_LAST_VEHICLE between a request and the script tick.
static __attribute__((noinline))
bool vehicle_impulse(PhoneShared *s, const uint64_t owner[2], float mag, bool upward)
{
    uint64_t base = s->eboot_base, args[3] = {owner[0], owner[1], 0}, guid[4];
    if (!(owner[0] | owner[1])) return false;
    native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3, guid);
    const uint8_t *car = resolve_guid(base, guid);
    if (!live_entity(s, car, GTA6_HANDLE_TYPE_VEHICLE)) return false;
    entity_call(base, GTA6_NAT_ACTIVATE_PHYSICS, guid, 2, 0, 0);
    if (upward) {
        float v[3];
        get_velocity(base, guid, v);
        set_velocity(base, guid, v[0], v[1], mag);
    } else {
        const float *fwd = (const float *)(car + GTA6_ENT_XFORM_OFF + 16);
        set_velocity(base, guid, fwd[0] * mag, fwd[1] * mag, fwd[2] * mag);
    }
    return true;
}

// These requests share the script's player-change and stop boundary with
// legacy powers. A replacement publishes its new total only on acceptance.
static __attribute__((noinline))
void chaos_tick(PhoneShared *s, StreamIpcBlock *st, const float pos[3], bool on_foot, bool clearing)
{
    uint64_t base = s->eboot_base;
    for (StreamPower id = SP_VEHICLE_CATAPULT; id < SP_COUNT; ++id) {
        ChaosSlot *q = &CHAOS_SLOT(st, id);
        uint32_t seq = __atomic_load_n(&q->seq, __ATOMIC_ACQUIRE);
        bool pending = seq != q->ack;
        if (!pending && !q->deadline_us) continue;
        bool live = q->deadline_us != 0;
        if (clearing) q->deadline_us = 0;
        else if (pending) {
            unsigned ms = q->duration_ms, value = q->value;
            if (id == SP_VEHICLE_CATAPULT) {
                if (!on_foot && !ms && value >= CATAPULT_MIN && value <= CATAPULT_MAX) {
                    // sqrt(2gh), bounded to 44.3 m/s vertically at 100 m.
                    float vz = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(power_float(0x419cf5c3) * scalar(value))));
                    vehicle_impulse(s, st->legacy_owner, vz, true);
                }
            } else if (ms <= CHAOS_MAX_MS && (!ms || id != SP_TRAFFIC_TURBO ||
                       (value >= TURBO_MIN && value <= TURBO_MAX))) {
                q->total_ms = ms;
                q->active_value = value;
                q->deadline_us = ms ? st->script_us + ms * 1000u : 0;
            }
        }
        if (q->deadline_us <= st->script_us) q->deadline_us = 0;
        if (id == SP_STORM_BURST) {
            if (!live && q->deadline_us) storm_begin(s, st);
            if (live && !q->deadline_us) storm_end(s, st, clearing);
            if (q->deadline_us) {
                // Flash on entry and roughly once every two real seconds.
                uint16_t beat = (uint16_t)(st->script_us / 2000000u);
                if (pending || q->active_value != beat) {
                    q->active_value = beat;
                    float bolt[3] = {pos[0] + scalar((beat & 1) ? 12 : -12), pos[1], pos[2] + scalar(8)};
                    lightning_flash(base, bolt);
                }
            }
        } else if (id == SP_CROWD_FRENZY && q->deadline_us &&
                   (st->legacy_owner[0] | st->legacy_owner[1])) {
            entity_call(base, GTA6_NAT_EVERYONE_FLEES, st->legacy_owner, 2, 0, 0);
        }
        if (pending) __atomic_store_n(&q->ack, seq, __ATOMIC_RELEASE);
    }
}

// Every slot has one daemon writer and one script-thread consumer. A stop
// supersedes queued requests and is acknowledged only after all restores.
static __attribute__((noinline))
void power_tick(PhoneShared *s, StreamIpcBlock *st, uint8_t *ped, const float pos[3],
                bool on_foot, bool in_water, uint64_t model, bool clearing)
{
    chaos_tick(s, st, pos, on_foot, clearing);
    unsigned i = 0;
    while (i < SP_MAILBOX_COUNT && !st->powers[i].deadline_us && st->requests[i].seq == st->powers[i].ack)
        ++i;
    if (i == SP_MAILBOX_COUNT && st->garage.ack == st->garage.seq) return;
    uint64_t guid[4];
    cave_zero_u64(guid, 4);
    if (!clearing) {
        // This handler contains the tick site. script_busy excludes a nested
        // dispatch while the nested call still runs the displaced physics lock.
        native_call(s->eboot_base, GTA6_NAT_GET_SCRIPT_PED, 0, 0, guid);
        if (resolve_guid(s->eboot_base, guid) != ped) clearing = true;
    }
    for (StreamPower id = 0; id < SP_MAILBOX_COUNT; ++id) {
        PowerState *p = &st->powers[id];
        uint32_t seq = __atomic_load_n(&st->requests[id].seq, __ATOMIC_ACQUIRE);
        bool pending = seq != p->ack;
        // The wardrobe path uses PLAYER_PED_ID (263a4), including on completion.
        const uint64_t *actor = id == SP_RANDOM_OUTFIT ? st->legacy_owner : guid;
        if (p->deadline_us && (clearing || pending || st->script_us >= p->deadline_us ||
            (id == SP_RANDOM_OUTFIT && model != st->outfit_model) ||
            (!car_power(id) && !same_owner(actor, p->owner))))
            stop_power(s, st, id);
        if (pending && clearing && id == SP_VEHICLE_WRAP) {
            p->applied = 0;
            st->dbg[DBG_PAINT] = 0x80008u;
        }
        if (pending && id == SP_RANDOM_OUTFIT) st->dbg[DBG_OUTFIT] = 11;
        if (!clearing && pending && (id != SP_RANDOM_OUTFIT || resolve_guid(s->eboot_base, actor) == ped))
            start_power(s, st, id, ped, actor, pos, on_foot);
        if (p->deadline_us) run_power(s, st, id, ped, pos, on_foot, in_water);
        if (pending) __atomic_store_n(&p->ack, seq, __ATOMIC_RELEASE);
    }
    garage_tick(s, st, clearing);
}
#endif
