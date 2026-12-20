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

static __attribute__((noinline))
bool despawn_vehicle(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped,
                     const uint64_t cur_guid[2], uint64_t target)
{
    uint64_t base = s->eboot_base;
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
    const uint8_t *car = (const uint8_t *)(uintptr_t)target;
    if (target < UINT64_C(0x10000) || (target & 7u) || !vma_r(s, target, 0xA0u) ||
        car[GTA6_ENT_TYPE_OFF] != GTA6_HANDLE_TYPE_VEHICLE) return false;

    uint32_t why = 0x20000u;
    if (cur_guid[0] | cur_guid[1]) {
        uint64_t args[3] = {cur_guid[0], cur_guid[1], 0}, ret[4];
        native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3u, ret);
        if ((ret[0] | ret[1]) && resolve_guid(base, ret) == car) why |= 1u;
    }
    if (ped) {
        float ppos[3], vpos[3];
        read_pos(s, ped, ppos);
        read_pos(s, car, vpos);
        float dx = vpos[0] - ppos[0], dy = vpos[1] - ppos[1], dz = vpos[2] - ppos[2];
        if (dx * dx + dy * dy + dz * dz < power_float(0x40C80000u)) why |= 2u;
    }
    uint32_t vh = handle_of(car);
    uint8_t *seats = (vh && (vh & 0x1FFFFu) != 0x1FFFFu)
        ? ((GetCompFn)(base + GTA6_RVA_VEH_GET_SEATS))(vh) : 0;
    if (!seats || !vma_r(s, (uintptr_t)seats, GTA6_SEATS_HANDLES_OFF + 64u)) {
        why |= 4u;
    } else {
        const uint32_t *handles = (const uint32_t *)(seats + GTA6_SEATS_HANDLES_OFF);
        for (unsigned i = 0; i < 16; ++i) {
            if ((handles[i] & 0x1FFFFu) != 0x1FFFFu) {
                why |= 4u;
                break;
            }
        }
    }
    if (why & 7u) {
        st->dbg[DBG_DESPAWN] = why;
        return false;
    }

    typedef void (*DeleteVehicleFn)(void *veh);
    tag_clear(st, GTA6_HANDLE_TYPE_VEHICLE, target);
    ((DeleteVehicleFn)(base + GTA6_RVA_DELETE_VEHICLE))((void *)(uintptr_t)target);
    st->dbg[DBG_DESPAWN] = why | 0x40000u;
    return true;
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
