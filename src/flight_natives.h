#ifndef FLIGHT_NATIVES_H
#define FLIGHT_NATIVES_H

#include "cave_ipc.h"
#include <stdbool.h>

// PS5 script handlers receive 8-byte cells. An entity GUID consumes two.
// Only these handlers are used. The daemon verifies their embedded IDs.
typedef struct { uint64_t lo, hi; } FlightGuid;
typedef struct {
    uint64_t *args;
    FlightGuid *result;
    int32_t count, data_count;
    uint8_t scratch[48];
} FlightNativeContext;

typedef void (*FlightHandler)(FlightNativeContext *);
typedef struct {
    FlightHandler in_air, seat, suppress, context, ambient, scripted, stop_ambient;
    FlightHandler height, on_wheels;
} FlightHandlers;

// VCIA can report generic secure-area invasion even well above the runway.
#define GTA6_INVASION_CRIME UINT32_C(0xBA4373BD)
#define GTA6_RUNWAY_CRIME UINT32_C(0xED68B0D1)
#define GTA6_TAKEOFF_CONTEXT UINT32_C(0x5B6C6D51)

static inline bool flight_scream(uint32_t hash)
{
    // Case-folded and literal JOAAT forms. Leave unknown contexts alone.
    return hash == 0x36456C98u || hash == 0xADEFC481u || // SCREAM_PANIC
           hash == 0x6681471Eu || hash == 0x4BCE7BB4u || // SCREAM_PANIC_SHORT
           hash == 0x42A2B1F3u || hash == 0x4BD3885Fu || // SCREAM_SCARED
           hash == 0xC272618Fu || hash == 0xCC9FD54Cu || // SCREAM_TERROR
           hash == 0xBDB45BECu || hash == 0x03ECAF1Bu;   // SCREAM_FALL
}

static __attribute__((noinline)) FlightGuid
flight_native(FlightHandler fn, FlightGuid entity, int cells, uint32_t value)
{
    // All verified handlers read only args, result and count. Cell 2 is
    // a seat, crime hash or stop delay. Cells 3..5 are for crime filtering.
    _Alignas(16) uint64_t args[6];
    args[0] = entity.lo;
    args[1] = entity.hi;
    args[2] = value;
    args[3] = 8; // full supported range
    args[4] = 0;
    args[5] = 0;
    _Alignas(16) FlightGuid result = {0, 0};
    FlightNativeContext ctx;
    ctx.args = args;
    ctx.result = &result;
    ctx.count = cells;
    ctx.data_count = 0;
    fn(&ctx);
    return result;
}

// Height-above-ground can return the vehicle's world Z over missing terrain.
// Only a completed local floor probe may override it. Return the last metre
// to suspension before applying a delayed nose-down transform.
static inline void flight_floor_sample(FlightShared *s, uint32_t result, float z, float ground,
                                       float low, float one)
{
    if (result != 2 || !(ground > low && ground <= z + one)) return;
    s->clearance_m = z - ground;
    if (s->clearance_m <= one) s->wheel_contact = 1;
}

static inline uint32_t flight_contact_flags(uint32_t flags, bool supported)
{
    return supported ? flags & ~(CAVE_APPLY_XFORM | CAVE_APPLY_VEL) : flags;
}

static inline __attribute__((always_inline)) FlightGuid flight_occupant(const FlightHandlers *h, FlightGuid vehicle, uint32_t slot)
{
    // The seat component numbers slots 0..15. GET_PED_IN_VEHICLE_SEAT
    // expects a signed 32-bit seat (-1 for the driver, 0..14 for passengers).
    return flight_native(h->seat, vehicle, 3, slot - 1u);
}

static inline void flight_native_effects(FlightShared *s, const FlightHandlers *h,
                                         FlightGuid vehicle, FlightGuid player,
                                         uint32_t passengers, uint32_t flags)
{
    flags &= s->verified_effects;
    if (!passengers)
        flags &= ~(CAVE_QUIET_PASSENGERS | CAVE_TAKEOFF_REACTION);
    if (!vehicle.lo || !player.lo || !flags)
        return;
    FlightGuid driver = flight_occupant(h, vehicle, 0);
    if (driver.lo != player.lo || driver.hi != player.hi)
        return;
    if (!flight_native(h->in_air, vehicle, 2, 0).lo) {
        if ((flags & CAVE_CHECK_LANDING) && flight_native(h->on_wheels, vehicle, 2, 0).lo)
            s->wheel_contact = 1;
        return;
    }
    if (flags & CAVE_CHECK_LANDING) {
        // The third cell selects the surface-aware height query. Its
        // result is a float in the low 32 bits, not an integer distance.
        union { uint32_t bits; float value; } height;
        height.bits = (uint32_t)flight_native(h->height, vehicle, 3, 1).lo;
        s->clearance_m = height.value;
    }

    if (flags & CAVE_AIRPORT_FLYOVER) {
        flight_native(h->suppress, player, 6, GTA6_INVASION_CRIME);
        flight_native(h->suppress, player, 6, GTA6_RUNWAY_CRIME);
        // Keep the status counter comparable with requests (one per frame).
        s->flyover_calls++;
    }
    if (!(flags & CAVE_QUIET_PASSENGERS))
        return;
    for (unsigned i = 1; i < 16; ++i) {
        if (!(passengers & (1u << i)))
            continue;
        FlightGuid ped = flight_occupant(h, vehicle, i);
        if (!ped.lo || (ped.lo == player.lo && ped.hi == player.hi))
            continue;
        uint32_t hash = (uint32_t)flight_native(h->context, ped, 2, 0).lo;
        if (!hash)
            continue;
        s->last_passenger_context = hash;
        bool takeoff = (flags & CAVE_TAKEOFF_REACTION) && hash == GTA6_TAKEOFF_CONTEXT;
        if ((takeoff || flight_scream(hash)) && flight_native(h->ambient, ped, 2, 0).lo &&
            !flight_native(h->scripted, ped, 2, 0).lo &&
            flight_native(h->context, ped, 2, 0).lo == hash)
            flight_native(h->stop_ambient, ped, 3, 0);
    }
}

#endif
