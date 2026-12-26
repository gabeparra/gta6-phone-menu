#ifndef CAVE_TAGS_H
#define CAVE_TAGS_H

// The script thread is the only writer of slot identities and world positions.
// An odd sequence tells a concurrent HUD acquire to skip this frame.
static void tag_begin(StreamNametagSlot *t)
{
    __atomic_add_fetch(&t->seq, 1u, __ATOMIC_ACQ_REL);
}

static void tag_end(StreamNametagSlot *t)
{
    __atomic_add_fetch(&t->seq, 1u, __ATOMIC_RELEASE);
}

static void tag_remove(StreamNametagSlot *t)
{
    tag_begin(t);
    t->entity_type = 0;
    t->ptr = 0;
    t->label[0] = 0;
    tag_end(t);
}

static __attribute__((noinline))
void tag_clear(StreamIpcBlock *st, uint32_t type, uint64_t ptr)
{
    for (unsigned i = 0; i < STREAM_IPC_MAX_TAGS; ++i) {
        StreamNametagSlot *t = &st->tags[i];
        if (t->entity_type && (!type || t->entity_type == type) && (!ptr || t->ptr == ptr))
            tag_remove(t);
    }
    if (!type) st->vehicle_tag.ack = st->vehicle_tag.seq;
}

static __attribute__((noinline))
void tag_register(PhoneShared *s, StreamIpcBlock *st, uint8_t *ent, const uint64_t guid[2],
                  uint32_t type, const char *label)
{
    if (!st->nametags_enabled || !label[0] || !live_entity(s, ent, type) ||
        resolve_guid(s->eboot_base, guid) != ent) return;
    StreamNametagSlot *free_slot = 0, *oldest = 0;
    for (unsigned i = 0; i < STREAM_IPC_MAX_TAGS; ++i) {
        StreamNametagSlot *p = &st->tags[i];
        if (p->ptr == (uintptr_t)ent) { free_slot = p; break; }
        if (!p->entity_type && !free_slot) free_slot = p;
        if (p->entity_type == GTA6_HANDLE_TYPE_VEHICLE &&
            (!oldest || p->created_us < oldest->created_us)) oldest = p;
    }
    StreamNametagSlot *t = free_slot ? free_slot : oldest;
    if (!t) return;
    tag_begin(t);
    t->created_us = st->script_us;
    t->ptr = (uintptr_t)ent;
    t->handle = handle_of(ent);
    t->guid[0] = guid[0];
    t->guid[1] = guid[1];
    t->entity_type = type;
    t->z_offset = power_float(type == GTA6_HANDLE_TYPE_PED ? 0x3f933333u : 0x3feccccdu);
    unsigned n = 0;
    while (n < TAG_LABEL_CAP - 1 && label[n]) { t->label[n] = label[n]; ++n; }
    t->label[n] = 0;
    read_pos(s, ent, t->pos);
    tag_end(t);
}

static const uint8_t *tag_entity(PhoneShared *s, const StreamNametagSlot *t)
{
    const uint8_t *ent = resolve_guid(s->eboot_base, t->guid);
    if ((uintptr_t)ent != t->ptr || !live_entity(s, ent, t->entity_type) || handle_of(ent) != t->handle)
        return 0;
    return ent;
}

static void stop_power(PhoneShared *, StreamIpcBlock *, StreamPower);
enum { DESPAWN_DENIED, DESPAWN_DELETED, DESPAWN_RETRY };
enum { DESPAWN_GRACE_US = 500000, DESPAWN_WATCH_US = 45000000 };

// Match script_scan_vehicles: a free slot can still contain the old CVehicle
// bytes. A failed read is inconclusive. Never chase a model or coordinates.
enum { SLOT_UNKNOWN, SLOT_LIVE, SLOT_FREE, SLOT_REUSED };
static __attribute__((noinline))
unsigned vehicle_slot(PhoneShared *s, uint64_t ptr, uint32_t handle)
{
    const uint8_t *pool = *(uint8_t *const *)(s->eboot_base + GTA6_RVA_VEHICLE_POOL_PTR);
    uint32_t slot = handle & 0x1ffffu;
    if (((handle >> 17) & 31u) != GTA6_HANDLE_TYPE_VEHICLE ||
        !pool || ((uintptr_t)pool & 7) || !vma_r(s, (uintptr_t)pool, 0x30)) return SLOT_UNKNOWN;
    uint64_t data = *(const uint64_t *)(pool + GTA6_POOL_BASE_OFF);
    uint32_t stride = *(const uint32_t *)(pool + GTA6_POOL_STRIDE_OFF);
    uint32_t count = *(const uint32_t *)(pool + GTA6_POOL_CAP_OFF);
    uint64_t flags = *(const uint64_t *)(pool + GTA6_POOL_FLAGS_OFF);
    if (slot >= count || count > 4096 || stride < 0x100 || stride > 0x4000 ||
        !data || data > ptr || ptr - data != (uint64_t)slot * stride ||
        !flags || (flags & 3) || !vma_r(s, flags, count * 4u)) return SLOT_UNKNOWN;
    if ((((const volatile uint32_t *)flags)[slot] & 0x1ffffu) != 0x1ffffu) return SLOT_FREE;
    const uint8_t *car = (const uint8_t *)(uintptr_t)ptr;
    if (!live_entity(s, car, GTA6_HANDLE_TYPE_VEHICLE)) return SLOT_UNKNOWN;
    return handle_of(car) == handle ? SLOT_LIVE : SLOT_REUSED;
}

static __attribute__((noinline))
uint64_t vehicle_model_hash(PhoneShared *s, const uint8_t *car)
{
    if (!vma_r(s, (uintptr_t)car, GTA6_ENT_MODEL_INFO_OFF + 8u)) return 0;
    uint64_t mi = *(const uint64_t *)(car + GTA6_ENT_MODEL_INFO_OFF);
    if (!mi || (mi & 7u) || !vma_r(s, mi + GTA6_MODEL_INFO_HASH_OFF, 8u)) return 0;
    return *(const uint64_t *)(uintptr_t)(mi + GTA6_MODEL_INFO_HASH_OFF);
}

// Find a newly reconstructed protected last-ride instance matching the exact
// model and parked coordinates of a recently deleted driven spawn.
static __attribute__((noinline))
uint8_t *find_reborn_vehicle(PhoneShared *s, const DespawnSpot *spot, uint32_t skip_handle)
{
    if (!(spot->flags & 2u) || !spot->model) return 0;
    const uint8_t *pool = *(uint8_t *const *)(s->eboot_base + GTA6_RVA_VEHICLE_POOL_PTR);
    if (!pool || ((uintptr_t)pool & 7u) || !vma_r(s, (uintptr_t)pool, 0x30u)) return 0;
    uint64_t data = *(const uint64_t *)(pool + GTA6_POOL_BASE_OFF);
    uint32_t stride = *(const uint32_t *)(pool + GTA6_POOL_STRIDE_OFF);
    uint32_t count = *(const uint32_t *)(pool + GTA6_POOL_CAP_OFF);
    uint64_t flags = *(const uint64_t *)(pool + GTA6_POOL_FLAGS_OFF);
    if (!data || !count || count > 4096u || stride < 0x100u || stride > 0x4000u ||
        !flags || (flags & 3u) || !vma_r(s, flags, count * 4u)) return 0;
    const volatile uint32_t *f = (const volatile uint32_t *)(uintptr_t)flags;
    float limit2 = scalar(4); // 2.0 m radius around the deleted parked spot
    for (uint32_t i = 0; i < count; ++i) {
        if ((f[i] & 0x1ffffu) != 0x1ffffu) continue;
        uint8_t *car = (uint8_t *)(uintptr_t)(data + (uint64_t)i * stride);
        if (!vma_r(s, (uintptr_t)car, 0xf0u) || !live_entity(s, car, GTA6_HANDLE_TYPE_VEHICLE))
            continue;
        uint32_t vh = handle_of(car);
        if (!vh || vh == skip_handle) continue;
        uint32_t pop = (*(const uint32_t *)(car + GTA6_ENT_POP_FLAGS_OFF) >> 18) & 15u;
        if (pop < 6u) continue; // never touch ambient traffic
        if (vehicle_model_hash(s, car) != spot->model) continue;
        float pos[3];
        read_pos(s, car, pos);
        float dx = pos[0] - spot->pos[0], dy = pos[1] - spot->pos[1], dz = pos[2] - spot->pos[2];
        float distance2 = dx * dx + dy * dy + dz * dz;
        if (distance2 <= limit2) return car;
        // A parked car can roll downhill when the game reconstructs it.
        // Beyond 2 m require the original heading and a narrow wheel track.
        if (distance2 <= scalar(9) && dz * dz <= scalar(1)) {
            const float *fwd = (const float *)(car + GTA6_ENT_XFORM_OFF + 16u);
            float side = dx * s->despawn_fwd[1] - dy * s->despawn_fwd[0];
            float dot = fwd[0] * s->despawn_fwd[0] + fwd[1] * s->despawn_fwd[1];
            if (side * side <= power_float(0x3e800000u) && dot >= power_float(0x3f733333u))
                return car; // 0.5 m either side and dot >= 0.95
        }
    }
    return 0;
}

// Re-run every occupancy check before either delete, including a late retry.
static __attribute__((noinline))
unsigned despawn_blockers(PhoneShared *s, const uint64_t cur_guid[2], const uint8_t *car, uint32_t vh)
{
    uint64_t base = s->eboot_base;
    unsigned why = 0;
    if (cur_guid[0] | cur_guid[1]) {
        uint64_t args[3] = {cur_guid[0], cur_guid[1], 0}, ret[4];
        native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3u, ret);
        if ((ret[0] | ret[1]) && resolve_guid(base, ret) == car) why |= 1u;
    } else why |= 1u;
    if (s->veh_valid && s->veh_ptr == (uintptr_t)car) why |= 1u;
    uint8_t *seats = ((GetCompFn)(base + GTA6_RVA_VEH_GET_SEATS))(vh);
    if (!seats || !vma_r(s, (uintptr_t)seats, GTA6_SEATS_HANDLES_OFF + 64u)) return why | 4u;
    const uint32_t *handles = (const uint32_t *)(seats + GTA6_SEATS_HANDLES_OFF);
    for (unsigned i = 0; i < 16; ++i) {
        if ((handles[i] & 0x1ffffu) == 0x1ffffu) continue;
        if (!handles[i] || handles[i] != s->ped_handle) return why | 4u;
        why |= 8u; // only the just-exited player's seat can receive a grace period
    }
    return why;
}

static __attribute__((noinline))
unsigned despawn_vehicle(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped,
                         const uint64_t cur_guid[2], uint64_t target)
{
    uint64_t base = s->eboot_base;
    uint32_t expected = (uint32_t)st->cmd_arg1;
    volatile uint32_t *spawn = (volatile uint32_t *)(base + GTA6_RVA_LAST_CHEAT_VEH);
    DespawnCheck *job = &DESPAWN_CHECK(st);
    unsigned phase = job->phase;
    bool verify = phase >= DV_VERIFY && phase <= DV_RAW;
    if (verify) {
        unsigned slot = vehicle_slot(s, job->ptr, job->handle);
        // 0x60000 only means the vehicle deleter ran. Bit 19 confirms
        // retirement of the original pool slot. Bit 20 marks raw cleanup.
        unsigned diag = phase == DV_RAW ? 0x160000u : 0x60000u;
        if (slot == SLOT_FREE || slot == SLOT_REUSED) {
            if (expected)
                __atomic_compare_exchange_n(spawn, &expected, 0x1ffffu, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
            // A new generation can already have a tag and be the last ride.
            if (slot == SLOT_FREE) {
                if (st->last_veh_ptr == job->ptr) st->last_veh_ptr = 0;
                tag_clear(st, GTA6_HANDLE_TYPE_VEHICLE, job->ptr);
            }
            DespawnSpot *spot = &DESPAWN_SPOT(st);
            bool watch = phase != DV_VERIFY && *spawn == 0x1ffffu &&
                         (slot == SLOT_FREE || (spot->flags & 2u));
            if (watch && slot == SLOT_REUSED) spot->flags |= 1u;
            if (!watch) {
                spot->flags = 0;
                spot->model = 0;
            }
            job->phase = watch ? DV_WATCH : DV_IDLE;
            job->until_us = st->script_us + DESPAWN_WATCH_US;
            st->dbg[DBG_DESPAWN] = diag | 0x80000u;
            cave_arm_rumble_stop(s, 8u);
            return DESPAWN_DELETED;
        }
        if (st->script_us < job->until_us) return DESPAWN_RETRY;
        // A manual retry of a confirmed return has no factory reference.
        // Retain it if that retry failed, too.
        job->phase = phase == DV_RAW && *spawn == 0x1ffffu ? DV_RETURNED : DV_IDLE;
        if (job->phase == DV_IDLE) {
            DESPAWN_SPOT(st).flags = 0;
            DESPAWN_SPOT(st).model = 0;
        }
        job->until_us = st->script_us + DESPAWN_WATCH_US;
        st->dbg[DBG_DESPAWN] = diag | 8u;
        // Only a tracked, previously driven spawn gets the generic entity
        // fallback, once, after giving the normal delete time to finish.
        if (phase != DV_EXIT || slot != SLOT_LIVE || !expected ||
            target != job->ptr || expected != job->handle) return DESPAWN_DENIED;
    }
    if (!target) target = st->last_veh_ptr;
    if (!target) {
        // A spawned car has no last-vehicle entry until the player gets in.
        // Commands run before tags_tick, so revalidate each candidate here.
        const StreamNametagSlot *newest = 0;
        for (unsigned i = 0; i < STREAM_IPC_MAX_TAGS; ++i) {
            const StreamNametagSlot *t = &st->tags[i];
            if (t->entity_type == GTA6_HANDLE_TYPE_VEHICLE &&
                (!newest || t->created_us > newest->created_us) && tag_entity(s, t))
                newest = t;
        }
        if (newest) target = newest->ptr;
    }

    st->dbg[DBG_DESPAWN] = 0x10000u;
    uint8_t *car = (uint8_t *)(uintptr_t)target;
    if (target < UINT64_C(0x10000) || (target & 7u) ||
        !live_entity(s, car, GTA6_HANDLE_TYPE_VEHICLE)) return DESPAWN_DENIED;
    uint32_t vh = handle_of(car);
    bool returned = phase == DV_RETURNED && target == job->ptr && expected == job->handle &&
                    st->script_us < job->until_us && *spawn == 0x1ffffu;
    if ((expected && (expected != vh || (!returned && *spawn != expected))) ||
        vehicle_slot(s, target, vh) != SLOT_LIVE) return DESPAWN_DENIED;

    unsigned why = despawn_blockers(s, cur_guid, car, vh);
    if (ped && !expected) {
        float ppos[3], vpos[3];
        read_pos(s, ped, ppos);
        read_pos(s, car, vpos);
        float dx = vpos[0] - ppos[0], dy = vpos[1] - ppos[1], dz = vpos[2] - ppos[2];
        if (dx * dx + dy * dy + dz * dz < power_float(0x40C80000u)) why |= 2u;
    }
    if (why) {
        st->dbg[DBG_DESPAWN] = 0x20000u | (why & 3u) | ((why & 12u) ? 4u : 0u);
        if (!verify && expected && why == 8u &&
            (uint32_t)(st->script_us - (st->cmd_arg1 >> 32)) < DESPAWN_GRACE_US) return DESPAWN_RETRY;
        return DESPAWN_DENIED;
    }

    uint64_t *guid = DESPAWN_RIDE(st).guid;
    if (!verify && !returned) {
        cave_zero_u64(guid, 2);
        ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(car, guid, 0);
    }
    if (resolve_guid(base, guid) != car) return DESPAWN_DENIED;
    PowerState *god = &st->powers[SP_VEHICLE_GOD];
    if (god->deadline_us && resolve_guid(base, god->owner) == car)
        stop_power(s, st, SP_VEHICLE_GOD);
    job->ptr = target;
    job->handle = vh;
    job->until_us = st->script_us + DESPAWN_GRACE_US;
    if (verify || returned) {
        job->phase = DV_RAW;
        ((EntityDeleteRawFn)(base + GTA6_RVA_ENTITY_DELETE_RAW))(car);
        st->dbg[DBG_DESPAWN] = 0x160000u;
    } else {
        typedef void (*DeleteVehicleFn)(void *veh);
        bool driven = st->last_veh_ptr == target || DESPAWN_RIDE(st).driven_handle == vh;
        DespawnSpot *spot = &DESPAWN_SPOT(st);
        if (expected && driven) {
            spot->model = vehicle_model_hash(s, car);
            read_pos(s, car, spot->pos);
            const float *fwd = (const float *)(car + GTA6_ENT_XFORM_OFF + 16u);
            s->despawn_fwd[0] = fwd[0];
            s->despawn_fwd[1] = fwd[1];
            spot->flags = spot->model ? 2u : 0u;
        } else {
            spot->model = 0;
            spot->flags = 0;
        }
        job->phase = expected && driven ? DV_EXIT : DV_VERIFY;
        ((DeleteVehicleFn)(base + GTA6_RVA_DELETE_VEHICLE))(car);
        st->dbg[DBG_DESPAWN] = 0x60000u;
    }
    return DESPAWN_RETRY;
}

static bool despawn_command(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped,
                            const uint64_t cur_guid[2])
{
    unsigned result = despawn_vehicle(s, st, ped, cur_guid, st->cmd_arg0);
    st->cmd_ok = result == DESPAWN_DELETED;
    return result != DESPAWN_RETRY;
}

// The game can bring back a parked last ride seconds later. Keep the command
// mailbox free. Never match by position, mark a replacement as ours, or
// repeatedly delete a vehicle the player has got back into.
static __attribute__((noinline))
void despawn_watch(PhoneShared *s, StreamIpcBlock *st, const uint64_t cur_guid[2])
{
    DespawnCheck *job = &DESPAWN_CHECK(st);
    DespawnIdentity *ride = &DESPAWN_RIDE(st);
    DespawnSpot *spot = &DESPAWN_SPOT(st);
    uint64_t base = s->eboot_base;
    // GET_LAST_VEHICLE may change again between exit and despawn.
    if (s->veh_valid && s->veh_handle == *(volatile uint32_t *)(base + GTA6_RVA_LAST_CHEAT_VEH))
        ride->driven_handle = s->veh_handle;
    if (job->phase < DV_WATCH || (st->script_ticks & 15u)) return;
    if (st->script_us >= job->until_us || *(volatile uint32_t *)(base + GTA6_RVA_LAST_CHEAT_VEH) != 0x1ffffu) {
        job->phase = DV_IDLE;
        spot->flags = 0;
        spot->model = 0;
        return;
    }
    unsigned slot = (job->phase == DV_WATCH && (spot->flags & 1u))
        ? SLOT_REUSED : vehicle_slot(s, job->ptr, job->handle);
    if (slot == SLOT_UNKNOWN) return;
    uint8_t *car = (uint8_t *)(uintptr_t)job->ptr;
    bool same_live = slot == SLOT_LIVE && resolve_guid(base, ride->guid) == car;
    if (job->phase == DV_WATCH && !same_live) {
        if (spot->flags & 2u) {
            if (slot == SLOT_REUSED) spot->flags |= 1u;
            uint8_t *twin = find_reborn_vehicle(s, spot, job->handle);
            if (!twin) return;
            car = twin;
            uint32_t th = handle_of(car);
            job->ptr = (uintptr_t)car;
            job->handle = th;
            spot->flags &= ~1u;
            cave_zero_u64(ride->guid, 2);
            ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(car, ride->guid, 0);
            if (resolve_guid(base, ride->guid) != car) {
                job->phase = DV_RETURNED;
                return;
            }
        } else {
            if (slot == SLOT_FREE) return;
            job->phase = DV_IDLE;
            return;
        }
    } else if (!same_live) {
        if (job->phase == DV_LATE && slot != SLOT_LIVE) {
            st->dbg[DBG_DESPAWN] = 0x380000u;
            if (slot == SLOT_FREE && st->last_veh_ptr == job->ptr) st->last_veh_ptr = 0;
        }
        // A driven spawn can be rebuilt repeatedly in different slots. Once
        // a late delete retires, keep the original deadline and parked spot.
        // Skip the retired generation even if its old bytes still resolve.
        if (job->phase == DV_LATE && (spot->flags & 2u)) {
            spot->flags |= 1u;
            job->phase = DV_WATCH;
            return;
        }
        job->phase = DV_IDLE;
        spot->flags = 0;
        spot->model = 0;
        return;
    }
    if (job->phase == DV_RETURNED) return;
    if (job->phase == DV_LATE) {
        if ((uint32_t)st->script_us - ride->late_us >= DESPAWN_GRACE_US) {
            job->phase = DV_RETURNED;
            st->dbg[DBG_DESPAWN] = 0x300008u;
        }
        return;
    }
    st->dbg[DBG_DESPAWN] = 0x200000u;
    if (despawn_blockers(s, cur_guid, car, job->handle)) {
        job->phase = DV_RETURNED; // reoccupied, require an explicit retry
        return;
    }
    job->phase = DV_LATE;
    ride->late_us = (uint32_t)st->script_us;
    ((EntityDeleteRawFn)(base + GTA6_RVA_ENTITY_DELETE_RAW))(car);
    st->dbg[DBG_DESPAWN] |= 0x100000u;
}

static __attribute__((noinline))
void tags_tick(PhoneShared *s, StreamIpcBlock *st)
{
    uint64_t base = s->eboot_base;
    for (unsigned i = 0; i < STREAM_IPC_MAX_TAGS; ++i) {
        StreamNametagSlot *t = &st->tags[i];
        if (!t->entity_type) continue;
        const uint8_t *ent = tag_entity(s, t);
        if (!ent) {
            tag_remove(t);
            continue;
        }
        tag_begin(t);
        read_pos(s, ent, t->pos);
        tag_end(t);
    }
    VehicleTagRequest *q = &st->vehicle_tag;
    uint32_t seq = __atomic_load_n(&q->seq, __ATOMIC_ACQUIRE);
    if (seq == q->ack) return;
    uint8_t *ent = (uint8_t *)(uintptr_t)q->ptr;
    if (st->nametags_enabled && q->handle == *(volatile uint32_t *)(base + GTA6_RVA_LAST_CHEAT_VEH) &&
        live_entity(s, ent, GTA6_HANDLE_TYPE_VEHICLE) && q->handle == handle_of(ent) &&
        q->model && entity_model(s, ent) == q->model) {
        uint64_t guid[2] = {0, 0};
        ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(ent, guid, 0);
        tag_register(s, st, ent, guid, GTA6_HANDLE_TYPE_VEHICLE, q->label);
    }
    __atomic_store_n(&q->ack, seq, __ATOMIC_RELEASE);
}
#endif
