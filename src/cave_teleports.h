#ifndef CAVE_TELEPORTS_H
#define CAVE_TELEPORTS_H

static bool bounded_point(const float p[3])
{
    uint32_t limit = f32_bits(scalar(32768));
    for (unsigned i = 0; i < 3; ++i)
        if ((f32_bits(p[i]) & 0x7fffffffu) >= limit) return false;
    return true;
}

// Reference 5e9d9: status 2 supplies the ground Z. Never move the player to
// force a load. Refuse missing floors, another storey or a dynamic surface.
static __attribute__((noinline))
bool creator_floor(uint64_t base, const uint64_t player[2], const float pos[3], float *z)
{
    uint64_t ret[4], args[4] = {pack_f32_pair(pos[0], pos[1]), f32_bits(pos[2] + scalar(2)),
                               1, (uintptr_t)z};
    *z = 0;
    native_call(base, GTA6_NAT_PROBE_FLOOR, args, 4, ret);
    if ((uint32_t)ret[0] != 2 || !(*z > pos[2] - scalar(2) && *z <= pos[2] + scalar(1))) return false;
    float hit[3] = {pos[0], pos[1], *z};
    return landing_clear(base, player, hit);
}

// Landmarks are entry points taken from the reference, and three of the eight sit on an upper floor or a
// metre or two off the collision the game actually has loaded (courthouse 101.9 m over a 10.1 m street, Limit
// Tower 113.8 m over 91.8 m, prison 30.1 m under 32.1 m). The strict check above refused all three. A landmark
// may land on whatever solid floor the probe finds under the point, or up to three metres above it.
static __attribute__((noinline))
bool landmark_floor(uint64_t base, const uint64_t player[2], const float pos[3], float *z)
{
    uint64_t ret[4], args[4] = {pack_f32_pair(pos[0], pos[1]), f32_bits(pos[2] + scalar(3)),
                               1, (uintptr_t)z};
    *z = 0;
    native_call(base, GTA6_NAT_PROBE_FLOOR, args, 4, ret);
    if ((uint32_t)ret[0] != 2 || !(*z <= pos[2] + scalar(3))) return false;
    float hit[3] = {pos[0], pos[1], *z};
    return bounded_point(hit) && landing_clear(base, player, hit);
}

enum { WP_IDLE, WP_LOADING, WP_ABOVE };

// A live map marker is independent of a teleport already in progress.
static inline bool map_waypoint(PhoneShared *s, float *x, float *y)
{
    const uint8_t *wp = *(uint8_t *volatile *)(s->eboot_base + GTA6_RVA_WAYPOINT_MGR);
    if (wp && vma_r(s, (uintptr_t)wp, 0x150u) && !wp[0x14a]) {
        *x = *(const float *)(wp + 0xd0);
        *y = *(const float *)(wp + 0xd4);
        return true;
    }
    *x = *y = 0;
    return false;
}

static inline void publish_map_waypoint(PhoneShared *s, StreamIpcBlock *st)
{
    st->wp_map_active = map_waypoint(s, &st->wp_map_x, &st->wp_map_y);
}

static inline bool waypoint_start(PhoneShared *s, StreamIpcBlock *st, float x, float y)
{
    float point[3] = {x, y, 0};
    if (!bounded_point(point) || st->wp_active || st->visit.seq != st->visit.ack ||
        (st->drop_until && st->drop_airborne == 1)) return false;
    uint64_t veh[4], args[3] = {st->legacy_owner[0], st->legacy_owner[1], 0};
    native_call(s->eboot_base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3, veh);
    const uint64_t *target = (veh[0] | veh[1]) ? veh : st->legacy_owner;
    st->wp_target[0] = target[0];
    st->wp_target[1] = target[1];
    st->wp_x = x;
    st->wp_y = y;
    st->wp_deadline_us = st->script_us + 5000000u;
    st->wp_active = WP_LOADING;
    return true;
}

static __attribute__((noinline))
void waypoint_move(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped, float x, float y, float z)
{
    uint64_t base = s->eboot_base, args[8], ret[4];
    temporary_no_fall(base, st, ped, true);
    st->drop_airborne = 2;
    st->drop_until = st->script_us + 5000000u;
    set_velocity(base, st->wp_target, 0, 0, 0);
    cave_zero_u64(args, 8);
    args[0] = st->wp_target[0];
    args[1] = st->wp_target[1];
    args[2] = pack_f32_pair(x, y);
    args[3] = f32_bits(z);
    args[4] = GTA6_KEEP_HEADING_BITS;
    native_call(base, GTA6_NAT_SET_ENT_COORDS, args, 8, ret);
    entity_call(base, GTA6_NAT_ACTIVATE_PHYSICS, st->wp_target, 2, 0, 0);
}

static __attribute__((noinline))
void waypoint_tick(PhoneShared *s, StreamIpcBlock *st, uint8_t *ped, bool cancel)
{
    if (!st->wp_active || !ped) return;
    uint64_t base = s->eboot_base, ret[4];
    uint64_t args[4] = {st->legacy_owner[0], st->legacy_owner[1], 0, 0};
    native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3, ret);
    bool seated = (ret[0] | ret[1]) != 0;
    const uint64_t *target = seated ? ret : st->legacy_owner;
    uint8_t *ent = resolve_guid(base, target);
    if (!live_entity(s, ent, seated ? GTA6_HANDLE_TYPE_VEHICLE : GTA6_HANDLE_TYPE_PED) ||
        (!seated && ent != ped)) {
        st->wp_active = WP_IDLE;
        return;
    }
    if (!same_owner(target, st->wp_target)) {
        // Never take a different vehicle along. Rescue the player if they
        // stepped out while waiting above an unloaded destination.
        if (!seated && st->wp_active == WP_ABOVE) {
            st->wp_target[0] = target[0];
            st->wp_target[1] = target[1];
            waypoint_move(s, st, ped, st->drop_home[0], st->drop_home[1], st->drop_home[2] + scalar(1));
        }
        st->wp_active = WP_IDLE;
        return;
    }
    if (cancel || (st->wp_active == WP_ABOVE && st->script_us >= st->wp_deadline_us)) {
        if (st->wp_active == WP_ABOVE)
            waypoint_move(s, st, ped, st->drop_home[0], st->drop_home[1], st->drop_home[2] + scalar(1));
        st->wp_active = WP_IDLE;
        return;
    }
    float probe = scalar(600);
    float hit[3] = {st->wp_x, st->wp_y, 0};
    args[0] = pack_f32_pair(hit[0], hit[1]);
    args[1] = f32_bits(scalar(1));
    native_call(base, GTA6_NAT_REQUEST_COLLISION, args, 4, ret);
    args[1] = f32_bits(probe);
    args[2] = 1;
    args[3] = (uintptr_t)&hit[2];
    native_call(base, GTA6_NAT_PROBE_FLOOR, args, 4, ret);
    if ((uint32_t)ret[0] == 2 && hit[2] > scalar(-200) && hit[2] < probe &&
        landing_clear(base, st->legacy_owner, hit)) {
        waypoint_move(s, st, ped, hit[0], hit[1], hit[2] + scalar(seated ? 2 : 1));
        st->wp_active = WP_IDLE;
    } else if (st->wp_active == WP_LOADING && st->script_us >= st->wp_deadline_us) {
        read_pos(s, ent, st->drop_home);
        if (!bounded_point(st->drop_home)) { st->wp_active = WP_IDLE; return; }
        waypoint_move(s, st, ped, hit[0], hit[1], probe);
        st->wp_active = WP_ABOVE;
        st->wp_deadline_us = st->script_us + 5000000u;
    } else if (st->wp_active == WP_ABOVE) {
        // The game may only stream collision near the player. Hold above
        // the destination while loading instead of building up fall speed.
        set_velocity(base, st->wp_target, 0, 0, 0);
        st->drop_until = st->script_us + 5000000u;
    }
}

static __attribute__((noinline))
void land_drop(uint64_t base, StreamIpcBlock *st)
{
    // Soft landing, 50 m up. Neither the No Fall flag nor a touchdown grace survived a
    // terminal-velocity impact ("wasted"), and the ped god flag crashed the game when set from this
    // thread. Stop the fall and put the player back where the drop started.
    uint64_t args[8], ret[4];
    cave_zero_u64(args, 8);
    args[0] = st->legacy_owner[0];
    args[1] = st->legacy_owner[1];
    native_call(base, GTA6_NAT_SET_ENT_VELOCITY, args, 4, ret);
    args[2] = pack_f32_pair(st->drop_home[0], st->drop_home[1]);
    args[3] = f32_bits(st->drop_home[2] + scalar(1));
    args[4] = GTA6_KEEP_HEADING_BITS;
    native_call(base, GTA6_NAT_SET_ENT_COORDS, args, 8, ret);
    // A player rescued from a frozen drop stayed frozen a metre above the plaza until the next
    // teleport. Wake his physics so he settles onto the ground.
    args[2] = args[3] = args[4] = 0;
    native_call(base, GTA6_NAT_ACTIVATE_PHYSICS, args, 2, ret);
}

// Cancel only on the same live actor. Removing No Fall mid-skydive without
// first landing can leave the player falling at terminal velocity.
static inline void cancel_travel(PhoneShared *s, StreamIpcBlock *st, uint8_t *ped, bool on_foot)
{
    if (st->wp_active) waypoint_tick(s, st, ped, true);
    if (on_foot && st->drop_until && st->drop_airborne != 2 && st->drop_home[2] > scalar(-30000) &&
        resolve_guid(s->eboot_base, st->legacy_owner) == ped)
        land_drop(s->eboot_base, st);
}

static __attribute__((noinline))
void drop_tick(PhoneShared *s, StreamIpcBlock *st, uint8_t *ped)
{
    if (!st->drop_until || !ped) return;
    uint64_t base = s->eboot_base;
    bool air = native_bool_guid(base, GTA6_NAT_IS_ENT_IN_AIR, st->legacy_owner);
    // The space drop is tracked by height. IS_ENT_IN_AIR stays false through a skydive free fall on hardware,
    // so it never armed the landing logic and the player died on impact.
    bool soft = st->drop_airborne != 2 && st->drop_home[2] > scalar(-30000);
    float here[3];
    read_pos(s, ped, here);
    if (soft) air = here[2] > st->drop_home[2] + scalar(50);
    // Straight after a landmark teleport the game can leave the player frozen at the top of the drop (the
    // world below is not ready), where he hung until another teleport. If he has not fallen 100 m after
    // eight seconds, bring him home the same way.
    bool stuck = soft && st->drop_airborne == 1 && st->script_us - st->drop_started > 8000000u &&
                 here[2] > st->drop_top - scalar(100);
    if (st->script_us >= st->drop_until) {
        st->drop_until = 0;
        st->drop_airborne = 0;
        if (st->sjump_deadline_us <= st->script_us) temporary_no_fall(base, st, ped, false);
    } else if (air && !stuck) {
        if (!st->drop_airborne) st->drop_airborne = 1;
    } else if (st->drop_airborne == 1) {
        if (soft) {
            land_drop(base, st);
        }
        // Touchdown. The game applies a fall after the tick that first reports the ground, so the protection
        // stays for three more seconds and the deadline above ends it.
        st->drop_airborne = 2;
        st->drop_until = st->script_us + 3000000u;
    }
}

static __attribute__((noinline))
void teleport_tick(PhoneShared *s, StreamIpcBlock *st, uint8_t *ped, const float pos[3], bool safe)
{
    TeleportJob *job = &st->visit;
    if (st->wp_active) {
        waypoint_tick(s, st, ped, false);
        if (job->seq != job->ack) {
            job->ok = 0;
            job->deadline = 0;
            __atomic_store_n(&job->ack, job->seq, __ATOMIC_RELEASE);
        }
        return;
    }
    drop_tick(s, st, ped);
    uint32_t seq = __atomic_load_n(&job->seq, __ATOMIC_ACQUIRE);
    if (seq == job->ack) return;
    uint64_t base = s->eboot_base;
    job->ok = 0;
    st->dbg[DBG_VISIT] = 0x10000u | (!safe ? 2u : 0u) |
                         (__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE) == seq ? 4u : 0u) |
                         (!same_owner(job->owner, st->legacy_owner) ? 8u : 0u) |
                         (pos && ped && resolve_guid(base, job->owner) != ped ? 16u : 0u) |
                         (!pos || !bounded_point(pos) ? 32u : 0u);
    if (!safe || __atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE) == seq ||
        !same_owner(job->owner, st->legacy_owner) || !bounded_point(pos) ||
        resolve_guid(base, job->owner) != ped) goto done;
    if (native_bool_guid(base, GTA6_NAT_IS_ENT_IN_AIR, job->owner)) { st->dbg[DBG_VISIT] |= 64u; goto done; }
    float z;
    if (job->op == CREATOR_SAVE_POINT) {
        if (!creator_floor(base, job->owner, pos, &z)) goto done;
        for (unsigned i = 0; i < 3; ++i) job->point.xyz[i] = pos[i];
    } else {
        bool drop = job->op == CREATOR_PRESET && job->value == PLACE_SPACE_DROP;
        const float *target = drop ? pos : job->point.xyz;
        if (!bounded_point(target) || (job->op != CREATOR_SAVED &&
            (job->op != CREATOR_PRESET || job->value >= PLACE_COUNT))) goto done;
        uint64_t args[8], ret[4];
        cave_zero_u64(args, 8);
        if (drop) {
            z = pos[2] + scalar(GTA6_DROP_METERS);
        } else {
            if (!job->deadline) job->deadline = st->script_us + 20000000;
            if (st->script_us >= job->deadline) goto done;
            args[0] = pack_f32_pair(target[0], target[1]);
            args[1] = f32_bits(target[2] + scalar(1));
            native_call(base, GTA6_NAT_REQUEST_COLLISION, args, 4, ret);
            if (job->op == CREATOR_PRESET ? !landmark_floor(base, job->owner, target, &z)
                                          : !creator_floor(base, job->owner, target, &z)) {
                // Record what the floor probe said while the landing keeps waiting.
                float probe_z = 0;
                uint64_t pret[4], pargs[4] = {pack_f32_pair(target[0], target[1]),
                                              f32_bits(target[2] + scalar(2)), 1, (uintptr_t)&probe_z};
                native_call(base, GTA6_NAT_PROBE_FLOOR, pargs, 4, pret);
                st->dbg[DBG_AUX0] = (uint32_t)pret[0];
                st->dbg[DBG_AUX1] = f32_bits(probe_z);
                st->dbg[DBG_VISIT] = 0x20000u;
                return;
            }
            z += scalar(1);
        }
        // Separate wall-clock expiry. This must never arm Super Jump or
        // take away protection that belongs to another phone toggle.
        st->drop_until = st->script_us + (drop ? 120000000u : 5000000u);
        st->drop_airborne = 0;
        // Only the space drop gets the soft landing: an unreachable home height keeps it off otherwise.
        for (unsigned i = 0; i < 3; ++i) st->drop_home[i] = pos[i];
        if (!drop) st->drop_home[2] = scalar(-32768);
        st->drop_top = z;
        st->drop_started = st->script_us;
        temporary_no_fall(base, st, ped, true);
        args[0] = job->owner[0];
        args[1] = job->owner[1];
        args[2] = pack_f32_pair(target[0], target[1]);
        args[3] = f32_bits(z);
        args[4] = GTA6_KEEP_HEADING_BITS;
        native_call(base, GTA6_NAT_SET_ENT_COORDS, args, 8, ret);
    }
    job->ok = 1;
done:
    job->deadline = 0;
    __atomic_store_n(&job->ack, seq, __ATOMIC_RELEASE);
}
#endif
