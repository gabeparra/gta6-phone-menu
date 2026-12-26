// Included once by game_cave.c. Use the phone's locks, vehicle helpers and
// script thread. No separate controller hook or allocator for Flying Cars.
#include "flight_natives.h"

// Build script GUIDs just as GET_PED_IN_VEHICLE_SEAT does. Read only the
// occupancy mask under the physics lock. The handlers acquire their own lock
// and resolve each current seat again, so no actor pointer escapes the lock.
static __attribute__((noinline))
void airborne_effects(PhoneShared *s, uint8_t *veh, uint8_t *ped, uint32_t flags)
{
    uint64_t base = s->eboot_base;
    flags &= s->flight.verified_effects;
    if (!flags)
        return;

    typedef void (*MakeGuidFn)(uint8_t *, FlightGuid *, int);
    MakeGuidFn make_guid = (MakeGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID);
    _Alignas(16) FlightGuid vehicle, player;
    uint32_t passengers = 0;
    phys_lock(base, 1);
    if (flags & CAVE_QUIET_PASSENGERS) {
        uint8_t *seats = ((GetCompFn)(base + GTA6_RVA_VEH_GET_SEATS))(handle_of(veh));
        if (seats && vma_r(s, (uintptr_t)seats, GTA6_SEATS_HANDLES_OFF + 64u)) {
            const uint32_t *ids = (const uint32_t *)(seats + GTA6_SEATS_HANDLES_OFF);
            for (unsigned i = 1; i < 16; ++i)
                if (ids[i] != 0x1FFFFu)
                    passengers |= 1u << i;
        }
    }
    bool needed = passengers || (flags & (CAVE_AIRPORT_FLYOVER | CAVE_CHECK_LANDING));
    if (needed) {
        make_guid(veh, &vehicle, 2);
        make_guid(ped, &player, 2);
    }
    phys_lock(base, 0);
    if (!needed)
        return;

    FlightHandlers h = {
        .height = (FlightHandler)(base + GTA6_RVA_HEIGHT_ABOVE_GROUND),
        .on_wheels = (FlightHandler)(base + GTA6_RVA_ON_ALL_WHEELS),
        .seat = (FlightHandler)(base + GTA6_RVA_PED_IN_SEAT),
        .in_air = (FlightHandler)(base + GTA6_RVA_IN_AIR),
        .suppress = (FlightHandler)(base + GTA6_RVA_SUPPRESS_CRIME_FRAME),
        .context = (FlightHandler)(base + GTA6_RVA_SPEECH_CONTEXT),
        .ambient = (FlightHandler)(base + GTA6_RVA_IS_AMBIENT_SPEECH),
        .scripted = (FlightHandler)(base + GTA6_RVA_IS_SCRIPTED_SPEECH),
        .stop_ambient = (FlightHandler)(base + GTA6_RVA_STOP_AMBIENT_SPEECH),
    };
    flight_native_effects(&s->flight, &h, vehicle, player, passengers, flags);
}

static bool flight_vehicle(PhoneShared *s, uint8_t *ped, uint8_t *veh, float out_pos[3])
{
    uint64_t base = s->eboot_base;
    uint32_t vh = handle_of(veh);
    if (vehicle_slot(s, (uintptr_t)veh, vh) != SLOT_LIVE) return false;

    float pp[3];
    read_pos(s, ped, pp);
    read_pos(s, veh, out_pos);
    float dx = pp[0] - out_pos[0], dy = pp[1] - out_pos[1], dz = pp[2] - out_pos[2];
    float c9 = *(const volatile float *)&s->c_9;
    if (dx * dx + dy * dy + dz * dz >= c9)
        return false;

    phys_lock(base, 1);
    uint8_t *phys = ((GetPhysFn)(base + GTA6_RVA_GET_PHYSICS_COLLIDER))(vh);
    phys_lock(base, 0);
    if (!phys || !vma_r(s, (uint64_t)phys, 0x10u))
        return false;

    return true;
}

// Consume at most one complete command per script tick. Never replay an
// old command after a pause, vehicle switch, shutdown or lost controller.
static __attribute__((noinline)) void flight_apply(PhoneShared *s, uint8_t *ped, uint64_t now)
{
    FlightShared *f = &s->flight;
    uint32_t seq = __atomic_load_n(&f->cmd_seq, __ATOMIC_ACQUIRE);
    if (seq == f->applied_seq) return;
    const CaveCmdBlock *c = &f->cmd;
    uint8_t *veh = *(uint8_t *volatile *)(s->eboot_base + GTA6_RVA_LOCAL_PLAYER_VEH);
    f->clearance_m = *(const volatile float *)&s->c_zero;
    f->wheel_contact = 0;
    float pos[3];
    if (ped && f->sampled_us && now - f->sampled_us <= 100000u && (uint64_t)veh == c->veh_ptr &&
        ent_ok(s, c->veh_ptr, c->veh_handle) && flight_vehicle(s, ped, veh, pos)) {
        uint32_t flags = c->flags;
        airborne_effects(s, veh, ped, flags);
        if ((flags & CAVE_CHECK_LANDING) && !f->wheel_contact) {
            uint64_t args[4] = {pack_f32_pair(pos[0], pos[1]), f32_bits(pos[2]), 0, 0}, ret[4];
            float floor_z = 0;
            native_call(s->eboot_base, GTA6_NAT_REQUEST_COLLISION, args, 4, ret);
            args[1] = f32_bits(pos[2] + scalar(2));
            args[2] = 1;
            args[3] = (uintptr_t)&floor_z;
            native_call(s->eboot_base, GTA6_NAT_PROBE_FLOOR, args, 4, ret);
            flight_floor_sample(f, (uint32_t)ret[0], pos[2], floor_z, scalar(-200), scalar(1));
        }
        flags = flight_contact_flags(flags, f->wheel_contact != 0);
        if (flags & CAVE_APPLY_XFORM)
            set_xform(s, veh, c->xform, pos[0], pos[1], pos[2] + c->z_nudge);
        if (flags & CAVE_APPLY_VEL) set_vel(s, veh, c->vel[0], c->vel[1], c->vel[2]);
        if (flags & CAVE_APPLY_VEL) ++f->applied_moves;
        if (flags & CAVE_APPLY_REPAIR) repair_parts(s, c->veh_handle);
        if (flags & CAVE_APPLY_NPCS) {
            for (uint32_t i = 0; i < c->npc_count && i < FLIGHT_MAX_NPC_CMDS; ++i) {
                const CaveNpcVelCmd *n = &c->npcs[i];
                if (n->ptr != c->veh_ptr && ent_ok(s, n->ptr, n->handle))
                    set_vel(s, (uint8_t *)n->ptr, n->vx, n->vy, n->vz);
            }
        }
    }
    __atomic_store_n(&f->applied_seq, seq, __ATOMIC_RELEASE);
}
