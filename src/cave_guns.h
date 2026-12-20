#ifndef CAVE_GUNS_H
#define CAVE_GUNS_H

typedef struct {
    uint64_t point[4], aux[4], guid[4];
} SandboxHit;

static __attribute__((noinline))
bool trace_hit(uint64_t base, const uint64_t player[2], const float start[3],
               const float end[3], SandboxHit *hit)
{
    uint64_t args[8], ret[4];
    args[0] = pack_f32_pair(start[0], start[1]);
    args[1] = f32_bits(start[2]);
    args[2] = pack_f32_pair(end[0], end[1]);
    args[3] = f32_bits(end[2]);
    args[4] = 31;
    args[5] = player[0];
    args[6] = player[1];
    args[7] = 0;
    native_call(base, GTA6_NAT_START_RAY, args, 8, ret);
    uint32_t found = 0;
    cave_zero_u8((uint8_t *)hit, sizeof(*hit));
    args[0] = ret[0];
    args[1] = (uintptr_t)&found;
    args[2] = (uintptr_t)hit->point;
    args[3] = (uintptr_t)hit->aux;
    args[4] = (uintptr_t)hit->guid;
    args[5] = 0;
    native_call(base, GTA6_NAT_RAY_RESULT, args, 6, ret);
    return (uint32_t)ret[0] == 2 && found;
}

static bool aim_hit(uint64_t base, const uint64_t player[2], const float fwd[3], SandboxHit *hit)
{
    float eye[3], start[3], end[3];
    camera_vector(base, GTA6_NAT_GAME_CAM_COORD, eye);
    for (unsigned i = 0; i < 3; ++i) {
        start[i] = eye[i] + fwd[i]*power_float(0x3f000000);
        end[i] = eye[i] + fwd[i]*scalar(300);
    }
    return trace_hit(base, player, start, end, hit);
}

// The reference consumes only the hit point and entity. Leave the other
// output opaque and verify ground with a second, downward trace.
static bool landing_clear(uint64_t base, const uint64_t player[2], const float point[3])
{
    float above[3] = {point[0], point[1], point[2] + scalar(2)};
    float below[3] = {point[0], point[1], point[2] - scalar(1)};
    SandboxHit ground;
    if (!trace_hit(base, player, above, below, &ground)) return false;
    if (ground.guid[0] | ground.guid[1]) {
        // The trace names an entity for building floors and for our own props as well. Refusing every entity
        // rejected eight props out of nine and three landmarks out of eight on hardware. Only refuse a surface
        // that can move away: a vehicle, a ped, or something that no longer resolves.
        const uint8_t *ent = resolve_guid(base, ground.guid);
        if (!ent || ent[GTA6_ENT_TYPE_OFF] == GTA6_HANDLE_TYPE_VEHICLE ||
            ent[GTA6_ENT_TYPE_OFF] == GTA6_HANDLE_TYPE_PED) return false;
    }
    float dz = power_float((uint32_t)ground.point[1]) - point[2];
    return dz*dz <= power_float(0x3e800000);
}

// A missing or unreadable blip pool is not evidence that a vehicle is safe.
static __attribute__((noinline))
bool away_from_personal_cars(PhoneShared *s, const float pos[3])
{
    uintptr_t pool = *(uintptr_t *)(s->eboot_base + GTA6_RVA_BLIP_POOL_PTR);
    if (!pool || !vma_r(s, pool, 16)) return false;
    uintptr_t data = *(uintptr_t *)pool;
    uint32_t stride = *(uint32_t *)(pool + 8), count = *(uint32_t *)(pool + 12);
    if (!data || !count || count > 4096 || stride < 0x14b || stride > 0x4000 || (stride & 3) ||
        !vma_r(s, data, stride * count)) return false;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *b = (const uint8_t *)(data + i*stride);
        if (b[0x14a] || !*(const uint32_t *)(b + 0x100)) continue;
        uint32_t type = *(const uint32_t *)(b + 0x88);
        if (type != 0x7af2a916u && type != 0xd5287eccu) continue;
        float x = *(const float *)(b + 0xd0), y = *(const float *)(b + 0xd4);
        if (x == 0 && y == 0) continue;
        x -= pos[0];
        y -= pos[1];
        if (!(x*x + y*y > scalar(25))) return false;
    }
    return true;
}

static __attribute__((noinline))
bool ambient_car(PhoneShared *s, const uint64_t guid[2], const float origin[3], float pos[3])
{
    uint8_t *car = resolve_guid(s->eboot_base, guid);
    if (!live_entity(s, car, GTA6_HANDLE_TYPE_VEHICLE) || s->veh_ptr == (uintptr_t)car ||
        !vma_r(s, (uintptr_t)car, 0xf0) || ((*(uint32_t *)(car + GTA6_ENT_POP_FLAGS_OFF) >> 18) & 15) >= 6)
        return false;
    uint64_t last[4];
    native_call(s->eboot_base, GTA6_NAT_GET_LAST_VEHICLE, 0, 0, last);
    if (resolve_guid(s->eboot_base, last) == car) return false;
    StreamVehSnap snap;
    snap.ptr = (uintptr_t)car;
    snap.id = (uint64_t)handle_of(car) << 32;
    snap.guid[0] = guid[0];
    snap.guid[1] = guid[1];
    read_pos(s, car, pos);
    float x = pos[0] - origin[0], y = pos[1] - origin[1], z = pos[2] - origin[2];
    return x*x + y*y + z*z <= scalar(900) && empty_car(s, &snap) && away_from_personal_cars(s, pos);
}

static __attribute__((noinline))
void gun_step(PhoneShared *s, StreamIpcBlock *st, StreamPower id, const float pos[3], bool on_foot)
{
    uint64_t base = s->eboot_base;
    SandboxAim *aim = &st->aim;
    const uint64_t *owner = st->powers[id].owner;
    float fwd[3], car[3];
    bool grab = id == SP_GRAVITY_GUN;
    if (!on_foot || (s->pad_block_mask & GAME_PAD_CROSS) || !aim_vector(base, fwd) ||
        (grab && (!s->pad.connected || !(s->pad.buttons & GAME_PAD_L2)))) {
        cave_zero_u64(aim->held, 2);
        aim->pressed = 0;
        return;
    }
    bool fire = grab ? (s->pad.buttons & GAME_PAD_R2) != 0 :
                       native_bool_guid(base, GTA6_NAT_IS_SHOOTING, owner);
    bool edge = fire && !aim->pressed;
    aim->pressed = fire;
    if (st->script_us < aim->next_us || (!grab && !edge)) return;
    if (id == SP_VEHICLE_GUN) {
        if (aim->shots >= 2) return;
        for (unsigned i = 0; i < 3; ++i) aim->direction[i] = fwd[i];
        ++aim->shots;
        aim->next_us = st->script_us + 4000000;
        __atomic_add_fetch(&aim->launch_seq, 1, __ATOMIC_RELEASE);
        return;
    }
    SandboxHit hit;
    if (!grab || !(aim->held[0] | aim->held[1])) {
        if (!aim_hit(base, owner, fwd, &hit)) return;
        if (grab) {
            aim->held[0] = hit.guid[0];
            aim->held[1] = hit.guid[1];
        }
    }
    if (grab) {
        if (!ambient_car(s, aim->held, pos, car)) {
            cave_zero_u64(aim->held, 2);
            return;
        }
        float v[3];
        for (unsigned i = 0; i < 3; ++i) {
            float delta = pos[i] + fwd[i]*scalar(7) + scalar(i == 2 ? 2 : 0) - car[i];
            if (delta > scalar(4)) delta = scalar(4);
            if (delta < scalar(-4)) delta = scalar(-4);
            v[i] = edge ? fwd[i]*scalar(32) : delta*scalar(4);
        }
        entity_call(base, GTA6_NAT_ACTIVATE_PHYSICS, aim->held, 2, 0, 0);
        set_velocity(base, aim->held, v[0], v[1], v[2]);
        if (edge) {
            cave_zero_u64(aim->held, 2);
            aim->next_us = st->script_us + 500000;
        }
        return;
    }
    aim->next_us = st->script_us + 350000;
    if (id == SP_PAINT_GUN) {
        if (ambient_car(s, hit.guid, pos, car)) {
            uint32_t color = st->paint_palette[(st->script_us >> 8) & 15];
            if (color) entity_call(base, GTA6_NAT_SET_VEH_PAINT, hit.guid, 3, color, 0);
        }
        return;
    }
    float point[3] = {power_float((uint32_t)hit.point[0]), power_float((uint32_t)(hit.point[0] >> 32)),
                      power_float((uint32_t)hit.point[1])};
    float dx = point[0]-pos[0], dy = point[1]-pos[1], dz = point[2]-pos[2];
    float d = dx*dx + dy*dy + dz*dz;
    if (!(d > scalar(9) && d <= scalar(10000))) return;
    if (id == SP_LIGHTNING_GUN) {
        uint64_t args[7], ret[4];
        args[0] = hit.point[0];
        args[1] = f32_bits(point[2] + scalar(2));
        args[2] = 150;
        args[3] = 200;
        args[4] = 255;
        args[5] = 0x41400000;
        args[6] = 0x41400000;
        native_call(base, GTA6_NAT_DRAW_LIGHT, args, 7, ret);
        burst_fx(base, point, 0x15, 0, 1, 0);
    } else if (id == SP_TELEPORT_GUN && !(hit.guid[0] | hit.guid[1]) &&
               landing_clear(base, owner, point)) {
        uint64_t args[8], ret[4];
        cave_zero_u64(args, 8);
        args[0] = owner[0];
        args[1] = owner[1];
        args[2] = hit.point[0];
        args[3] = f32_bits(point[2] + scalar(1));
        native_call(base, GTA6_NAT_SET_ENT_COORDS, args, 8, ret);
    }
}
#endif
