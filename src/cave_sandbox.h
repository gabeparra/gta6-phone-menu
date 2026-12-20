// Release 2 uses the existing sequence, deadline and ownership checks. These
// helpers run only on the script thread, with all mutable data in StreamIpcBlock.
#ifndef CAVE_SANDBOX_H
#define CAVE_SANDBOX_H

#include "cave_camera.h"
#include "cave_garage.h"
#include "cave_guns.h"

static void stop_power(PhoneShared *, StreamIpcBlock *, StreamPower);

static bool camera_mode(StreamPower id) { return id >= SP_TOP_DOWN_CAM && id <= SP_FREE_CAM; }
static bool gun_mode(StreamPower id) { return id >= SP_GRAVITY_GUN && id <= SP_PAINT_GUN; }
static bool grading(StreamPower id) { return id == SP_NIGHT_VISION || id == SP_SCREEN_GRADING; }

static __attribute__((noinline))
void protect_guards(PhoneShared *s, StreamIpcBlock *st, bool enable)
{
    for (unsigned i = 0; i < st->guard_count && i < STREAM_IPC_MAX_GUARDS; ++i) {
        uint64_t *guid = st->guard_guids[i];
        uint8_t *ent = resolve_guid(s->eboot_base, guid);
        if (live_entity(s, ent, GTA6_HANDLE_TYPE_PED) && !same_owner(guid, st->legacy_owner))
            entity_call(s->eboot_base, GTA6_NAT_GUARD_INVINCIBLE, guid, 3, enable, 0);
    }
}

static __attribute__((noinline))
void sandbox_stop(PhoneShared *s, StreamIpcBlock *st, StreamPower id)
{
    uint64_t base = s->eboot_base;
    PowerState *p = &st->powers[id];
    if (camera_mode(id)) camera_stop(base, &st->camera, p);
    else if (grading(id)) {
        uint64_t ret[4];
        native_call(base, GTA6_NAT_CLEAR_GRADING, 0, 0, ret);
    } else if (gun_mode(id)) {
        cave_zero_u64(st->aim.held, 2);
        st->aim.pressed = 0;
    } else if (id == SP_TOP_SPEED_BOOST) {
        speed_cap(s, st, p, resolve_guid(base, p->owner), false);
    } else if (id == SP_VEHICLE_STANCE) {
        ride_height(s, p, resolve_guid(base, p->owner), false);
    } else if (id == SP_POLICE_IGNORE && live_entity(s, resolve_guid(base, p->owner), GTA6_HANDLE_TYPE_PED)) {
        entity_call(base, GTA6_NAT_POLICE_IGNORE, p->owner, 3, 0, 0);
    } else if (id == SP_PED_GOD_MODE) protect_guards(s, st, false);
}

static __attribute__((noinline))
void sandbox_begin(PhoneShared *s, StreamIpcBlock *st, StreamPower id, const float pos[3], uint8_t *ent)
{
    PowerState *p = &st->powers[id];
    uint64_t base = s->eboot_base;
    if (camera_mode(id) || gun_mode(id)) {
        unsigned first = camera_mode(id) ? SP_TOP_DOWN_CAM : SP_GRAVITY_GUN;
        unsigned last = camera_mode(id) ? SP_FREE_CAM : SP_PAINT_GUN;
        for (unsigned i = first; i <= last; ++i)
            if (i != (unsigned)id) stop_power(s, st, (StreamPower)i);
        if (camera_mode(id)) camera_start(s, st, id, pos);
        else {
            st->aim.shots = st->aim.pressed = 0;
            st->aim.next_us = 0;
            cave_zero_u64(st->aim.held, 2);
        }
    } else if (grading(id)) {
        stop_power(s, st, id == SP_NIGHT_VISION ? SP_SCREEN_GRADING : SP_NIGHT_VISION);
        if (id == SP_SCREEN_GRADING && p->value >= GRADE_RESET) {
            p->deadline_us = 0;
            return;
        }
        uint32_t hash = id == SP_NIGHT_VISION ? GTA6_GRADE_NIGHT :
                        p->value == GRADE_NOIR ? GTA6_GRADE_NOIR : GTA6_GRADE_FILM;
        scalar_call(base, GTA6_NAT_SET_GRADING, hash);
        scalar_call(base, GTA6_NAT_GRADING_STRENGTH, 0x3f800000);
    } else if (id == SP_POLICE_IGNORE) {
        entity_call(base, GTA6_NAT_POLICE_IGNORE, p->owner, 3, 1, 0);
    } else if (id == SP_PED_GOD_MODE) {
        protect_guards(s, st, true);
        p->applied = st->guard_revision;
    } else if (id == SP_TOP_SPEED_BOOST) {
        speed_cap(s, st, p, ent, true);
    } else if (id == SP_VEHICLE_STANCE) {
        ride_height(s, p, ent, true);
    }
}

static __attribute__((noinline))
void sandbox_step(PhoneShared *s, StreamIpcBlock *st, StreamPower id, const float pos[3], bool on_foot)
{
    PowerState *p = &st->powers[id];
    if (camera_mode(id)) camera_step(s, st, id, pos);
    else if (gun_mode(id)) gun_step(s, st, id, pos, on_foot);
    else if (id == SP_PED_GOD_MODE && (p->applied != st->guard_revision || st->script_ticks % 150 == 0)) {
        protect_guards(s, st, true);
        p->applied = st->guard_revision;
    } else if (id == SP_TOP_SPEED_BOOST || id == SP_VEHICLE_STANCE) {
        uint8_t *car = resolve_guid(s->eboot_base, p->owner);
        if (!car || !s->veh_valid || s->veh_ptr != (uintptr_t)car) stop_power(s, st, id);
    }
}
#endif
