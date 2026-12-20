#ifndef CAVE_PROPS_H
#define CAVE_PROPS_H

enum { PROP_IDLE, PROP_NEXT, PROP_STREAM, PROP_SUBMITTED, PROP_DRAIN };
typedef struct { uint64_t words[16]; } ObjectOptions;
typedef void (*ObjectTokenFn)(uint32_t *);
typedef int (*ObjectCreateFn)(void *, void *, int, void *, ObjectResult *, ObjectOptions);

static __attribute__((noinline))
uint64_t prop_model(unsigned kind)
{
    if (kind == PROP_RAMP) return GTA6_PROP_RAMP;
    if (kind == PROP_BOWLING_RAMP) return GTA6_PROP_BOWLING_RAMP;
    if (kind == PROP_CONE) return GTA6_PROP_CONE;
    if (kind == PROP_BALL) return GTA6_PROP_BALL;
    if (kind == PROP_DUMPSTER) return GTA6_PROP_DUMPSTER;
    if (kind == PROP_SOFA) return GTA6_PROP_SOFA;
    if (kind == PROP_TOILET) return GTA6_PROP_TOILET;
    if (kind == PROP_HAY) return GTA6_PROP_HAY;
    if (kind == PROP_FLAMINGO) return GTA6_PROP_FLAMINGO;
    return 0;
}

// Resolve only the encoded handle from our own factory result. A nearby
// object of the same model can be map scenery or belong to another creator.
static __attribute__((noinline))
uint8_t *created_object(PhoneShared *s, uint32_t h, uint64_t model)
{
    uint32_t index = h & 0x1ffffu, pool_id = (h >> 17) & 31u;
    if (!h || index == 0x1ffffu || !model) return 0;
    uintptr_t table = s->eboot_base + GTA6_RVA_ENTITY_POOLS;
    if (!vma_r(s, table + pool_id * sizeof(uintptr_t), sizeof(uintptr_t))) return 0;
    uintptr_t pool = ((const uintptr_t *)table)[pool_id];
    if (!pool || (pool & 7) || !vma_r(s, pool, 0x2c)) return 0;
    uintptr_t data = *(const uintptr_t *)(pool + GTA6_POOL_BASE_OFF);
    uintptr_t flags = *(const uintptr_t *)(pool + GTA6_POOL_FLAGS_OFF);
    unsigned stride = *(const uint32_t *)(pool + GTA6_POOL_STRIDE_OFF);
    uint32_t mask = *(const uint32_t *)(pool + GTA6_POOL_ACTIVE_MASK_OFF);
    if (!data || !flags || !mask || (data & 7) || (flags & 3) || stride < 0xa0 || stride > 0x10000 ||
        (stride & 7) || index >= *(const uint32_t *)(pool + GTA6_POOL_CAP_OFF) ||
        flags > UINTPTR_MAX - 4u*index || !vma_r(s, flags + 4u*index, 4)) return 0;
    uint32_t state = ((const uint32_t *)flags)[index];
    uintptr_t offset = (uintptr_t)index * stride;
    if ((state & mask) != mask || ((state >> 17) & 1023) != (h >> 22) ||
        data > UINTPTR_MAX - offset) return 0;
    uint8_t *p = (uint8_t *)(data + offset);
    if (!live_entity(s, p, GTA6_HANDLE_TYPE_OBJECT) || handle_of(p) != h || entity_model(s, p) != model)
        return 0;
    return p;
}

static uint8_t *owned_object(PhoneShared *s, const OwnedProp *p)
{
    uint8_t *ent = created_object(s, p->handle, prop_model(p->placement.kind));
    return ent && resolve_guid(s->eboot_base, p->guid) == ent ? ent : 0;
}

static __attribute__((noinline))
void remove_props(PhoneShared *s, PropJob *job, unsigned keep)
{
    while (job->count > keep) {
        OwnedProp *p = &job->pool[--job->count];
        uint8_t *ent = owned_object(s, p);
        if (ent) ((EntityDeleteRawFn)(s->eboot_base + GTA6_RVA_ENTITY_DELETE_RAW))(ent);
        cave_zero_u8((uint8_t *)p, sizeof(*p));
    }
}

static __attribute__((noinline))
bool submit_object(PhoneShared *s, PropJob *job, const PropPlacement *p, uint64_t model)
{
    uint64_t base = s->eboot_base;
    uintptr_t queue = *(const uintptr_t *)(base + GTA6_RVA_OBJECT_QUEUE);
    if (!queue || (queue & 7) || !vma_r(s, queue, 0x20) ||
        *(const uint32_t *)(queue+0x18) == *(const uint32_t *)(queue+0x1c)) return false;

    // Object factory ABI, reference 656e1..6588d. Heading is part of the
    // transform. Keep request, auxiliary data and result alive across frames.
    uint8_t *buf = job->params;
    cave_zero_u8(buf, sizeof(job->params));
    float *basis = (float *)(buf + 0x10);
    basis[0] = p->forward[1];
    basis[1] = -p->forward[0];
    basis[4] = p->forward[0];
    basis[5] = p->forward[1];
    basis[10] = scalar(1);
    basis[12] = basis[15] = p->point.xyz[0];
    basis[13] = p->point.xyz[1];
    basis[14] = p->point.xyz[2];
    buf[0x50] = 2;
    *(volatile uint32_t *)(buf+0x54) = 0x3fffff;
    *(volatile uint32_t *)(buf+0x58) = UINT32_MAX;
    *(volatile uint32_t *)(buf+0x5c) = 0x3fffff;
    *(uint64_t *)(buf+0x60) = model;
    *(volatile uint32_t *)(buf+0x68) = 0x1ffff;
    *(volatile uint32_t *)(buf+0x70) = 5;
    *(volatile uint32_t *)(buf+0x78) = 0x3f800000;
    ((ObjectTokenFn)(base + GTA6_RVA_OBJECT_TOKEN))((uint32_t *)(buf+0xd0));
    *(uint32_t *)(buf+0x7c) = *(uint32_t *)(buf+0xd0);
    *(volatile uint64_t *)(buf+0x88) = UINT64_MAX;
    *(volatile uint64_t *)(buf+0x90) = UINT64_MAX;
    *(volatile uint64_t *)(buf+0x98) = UINT64_C(0xdffffffff);
    buf[0xa1] = 0x21;
    buf[0xa2] = 8;
    buf[0xb8] = 1;
    ObjectOptions opts;
    cave_zero_u64(opts.words, 16);
    cave_zero_u8((uint8_t *)&job->result, sizeof(job->result));
    job->result.id = UINT32_MAX;
    int id = ((ObjectCreateFn)(base + GTA6_RVA_CREATE_OBJECT))(
        (void *)queue, buf, 0, buf+0xc0, &job->result, opts);
    if (id < 0) return false;
    job->result.id = (uint32_t)id;
    return true;
}

static __attribute__((noinline))
bool prop_in_range(const PropPlacement *p, const float pos[3])
{
    const float *v = p->point.xyz;
    float dx = v[0]-pos[0], dy = v[1]-pos[1], dz = v[2]-pos[2];
    float distance = dx*dx + dy*dy;
    float norm = p->forward[0]*p->forward[0] + p->forward[1]*p->forward[1];
    return bounded_point(v) && norm > power_float(0x3f7d70a4) && norm < power_float(0x3f8147ae) &&
           distance >= scalar(9) && distance + dz*dz <= scalar(10000);
}

static __attribute__((noinline))
bool start_prop_job(PhoneShared *s, PropJob *job, const uint8_t *ped, const float pos[3])
{
    if (job->op == CREATOR_DELETE_LAST) {
        if (!job->count) return false;
        remove_props(s, job, job->count - 1);
        return true;
    }
    if (job->op == CREATOR_SAVE_BUILD) {
        job->build.count = 0;
        for (unsigned i = 0; i < job->count; ++i) {
            OwnedProp *p = &job->pool[i];
            if (owned_object(s, p)) job->build.items[job->build.count++] = p->placement;
        }
        return job->build.count != 0;
    }
    if (job->op == CREATOR_SPAWN) {
        float x = *(const float *)(ped + GTA6_ENT_XFORM_OFF + 0x10);
        float y = *(const float *)(ped + GTA6_ENT_XFORM_OFF + 0x14);
        float len = __builtin_sqrtf(x*x+y*y);
        if (!(len > power_float(0x3c23d70a))) return false;
        PropPlacement *p = &job->build.items[0];
        job->build.count = 1;
        p->kind = job->value;
        p->forward[0] = x/len;
        p->forward[1] = y/len;
        // Every prop used to land on the same point, so the second one was refused for standing on the first.
        // Fan them out instead: centre, right, left, further right, further left, then the next row back.
        unsigned k = job->count % 5u;
        float side = scalar((int)((k + 1u) / 2u) * ((k & 1u) ? 5 : -5)) * power_float(0x3f000000);
        float ahead = scalar(GTA6_PROP_FORWARD_METERS + (int)(job->count / 5u) * 3);
        p->point.xyz[0] = pos[0] + p->forward[0]*ahead + p->forward[1]*side;
        p->point.xyz[1] = pos[1] + p->forward[1]*ahead - p->forward[0]*side;
        p->point.xyz[2] = pos[2] + power_float(GTA6_PROP_Z_OFFSET_BITS);
    } else if (job->op != CREATOR_LOAD) return false;
    if (!job->build.count || job->build.count > PROP_LIMIT - job->count) return false;
    job->index = 0;
    job->first = job->count;
    return true;
}

static __attribute__((noinline))
void finish_props(PropJob *job, bool ok)
{
    job->phase = PROP_IDLE;
    job->ok = ok;
    __atomic_store_n(&job->ack, job->seq, __ATOMIC_RELEASE);
}

// One outstanding factory request. Don't reuse its storage, acknowledge Stop
// or drop its model while the engine can still write the completion. A late
// result after cancellation is deleted, never added to the active build.
static __attribute__((noinline))
bool prop_tick(PhoneShared *s, StreamIpcBlock *st, uint8_t *ped, const float pos[3], bool safe, bool stop)
{
    PropJob *job = &st->props;
    uint64_t base = s->eboot_base;
    uint32_t clear = __atomic_load_n(&job->clear_seq, __ATOMIC_ACQUIRE);
    bool purge = stop || clear != job->clear_ack;
    if (job->count > PROP_LIMIT) job->count = PROP_LIMIT;
    if (purge) remove_props(s, job, 0);
    if (__atomic_load_n(&job->seq, __ATOMIC_ACQUIRE) == job->ack) {
        if (purge) job->clear_ack = clear;
        return true;
    }
    bool abort = purge || !safe || __atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE) == job->seq ||
                 !same_owner(job->owner, st->legacy_owner) ||
                 resolve_guid(base, job->owner) != ped || !bounded_point(pos);
    uint32_t why = (purge ? 1u : 0u) | (!safe ? 2u : 0u) |
                   (__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE) == job->seq ? 4u : 0u) |
                   (!same_owner(job->owner, st->legacy_owner) ? 8u : 0u) |
                   (resolve_guid(base, job->owner) != ped ? 16u : 0u) | (!bounded_point(pos) ? 32u : 0u);
    if (!abort && job->op != CREATOR_DELETE_LAST && job->op != CREATOR_SAVE_BUILD) {
        abort = native_bool_guid(base, GTA6_NAT_IS_ENT_IN_AIR, job->owner);
        if (abort) why |= 64u;
    }
    if (!job->phase) {
        st->dbg[DBG_PROPS] = why | 0x10000u;
        if (abort) goto failed;
        if (!start_prop_job(s, job, ped, pos)) { st->dbg[DBG_PROPS] = why | 0x10080u; goto failed; }
        if (job->op == CREATOR_SAVE_BUILD || job->op == CREATOR_DELETE_LAST) {
            finish_props(job, true);
            return true;
        }
    }
    if (job->index >= PROP_LIMIT) goto failed;
    const PropPlacement *p = &job->build.items[job->index];
    uint64_t model = prop_model(p->kind);
    if (job->phase <= PROP_NEXT) {
        // Objects are checked the way the reference object path does (650b9): in the image, then request.
        // 6CD2250 is only used on its ped and vehicle paths and reports false for every prop on hardware.
        st->dbg[DBG_PROPS] = 0x20000u | (abort ? 0x80u : 0u) | (!model ? 0x100u : 0u) |
            (model && !native_bool_model(base, GTA6_NAT_IS_MODEL_CDIMAGE, model) ? 0x400u : 0u);
        if (abort || !model || !native_bool_model(base, GTA6_NAT_IS_MODEL_CDIMAGE, model)) goto rollback;
        native_bool_model(base, GTA6_NAT_REQUEST_MODEL, model);
        job->phase = PROP_STREAM;
        job->deadline = st->script_us + 5000000;
        return true;
    }
    abort |= st->script_us >= job->deadline;
    if (job->phase == PROP_STREAM) {
        st->dbg[DBG_PROPS] = 0x30000u | (abort ? 0x800u : 0u);
        if (abort) goto release;
        if (!native_bool_model(base, GTA6_NAT_HAS_MODEL_LOADED, model)) return true;
        float floor;
        st->dbg[DBG_PROPS] = 0x40000u | 0x1000u;
        if (!prop_in_range(p, pos)) goto release;
        st->dbg[DBG_PROPS] = 0x40000u | 0x2000u;
        // The floor probe and the ground trace answer over several frames. Asking once failed eight props
        // out of nine on hardware, on open ground. Keep asking until the streaming deadline, as the
        // landmark teleport already does.
        if (!creator_floor(base, job->owner, p->point.xyz, &floor)) {
            // Say which half refused: the floor probe (status, height) or the downward ground trace.
            float probe_z = 0;
            uint64_t pret[4], pargs[4] = {pack_f32_pair(p->point.xyz[0], p->point.xyz[1]),
                                          f32_bits(p->point.xyz[2] + scalar(2)), 1, (uintptr_t)&probe_z};
            native_call(base, GTA6_NAT_PROBE_FLOOR, pargs, 4, pret);
            st->dbg[DBG_AUX0] = (uint32_t)pret[0];
            st->dbg[DBG_AUX1] = f32_bits(probe_z);
            float above[3] = {p->point.xyz[0], p->point.xyz[1], probe_z + scalar(2)};
            float below[3] = {p->point.xyz[0], p->point.xyz[1], probe_z - scalar(1)};
            SandboxHit ground;
            bool hit = trace_hit(base, job->owner, above, below, &ground);
            st->dbg[DBG_PROPS] = 0x40000u | 0x2000u | (!hit ? 0x100u : 0u) |
                                 ((ground.guid[0] | ground.guid[1]) ? 0x200u : 0u);
            return true;
        }
        st->dbg[DBG_PROPS] = 0x40000u | 0x4000u;
        if (!submit_object(s, job, p, model)) goto release;
        st->dbg[DBG_PROPS] = 0x50000u;
        job->phase = PROP_SUBMITTED;
        job->deadline = st->script_us + 10000000;
        return true;
    }
    if (abort) {
        job->phase = PROP_DRAIN;
        remove_props(s, job, job->first);
    }
    if (!__atomic_load_n(&job->result.ready, __ATOMIC_ACQUIRE)) return !purge;
    uint8_t *ent = created_object(s, job->result.handle, model);
    if (!ent) { st->dbg[DBG_PROPS] = 0x50000u | 0x8000u; goto release; }
    st->dbg[DBG_PROPS] = 0x60000u;
    uint64_t guid[2] = {0, 0};
    ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(ent, guid, 0);
    if (job->phase == PROP_DRAIN || job->count >= PROP_LIMIT || !prop_in_range(p, pos) ||
        resolve_guid(base, guid) != ent) {
        ((EntityDeleteRawFn)(base + GTA6_RVA_ENTITY_DELETE_RAW))(ent);
        goto release;
    }
    OwnedProp *entry = &job->pool[job->count++];
    entry->guid[0] = guid[0];
    entry->guid[1] = guid[1];
    entry->handle = job->result.handle;
    entry->placement = *p;
    entity_call(base, GTA6_NAT_PLACE_OBJECT, guid, 4, 0, 0);
    entity_call(base, GTA6_NAT_FREEZE_ENTITY, guid, 3, 1, 0);
    native_bool_model(base, GTA6_NAT_RELEASE_MODEL, model);
    if (++job->index == job->build.count) {
        finish_props(job, true);
        return true;
    }
    // Start streaming the next item on the next tick, preserving rollback
    // ownership of the entire batch.
    job->phase = PROP_NEXT;
    return true;
release:
    native_bool_model(base, GTA6_NAT_RELEASE_MODEL, model);
rollback:
    remove_props(s, job, job->first);
failed:
    finish_props(job, false);
    if (purge) job->clear_ack = clear;
    return true;
}
#endif
