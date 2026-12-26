// Script-thread appearance ownership. A borrowed ped is never deleted, moved,
// task-cleared, or passed to model streaming as an asset.
#ifndef CAVE_MODELS_H
#define CAVE_MODELS_H

// Keep nonzero floats out of the executable's discarded constant pool.
static __attribute__((noinline)) float power_float(uint32_t bits)
{
    union { uint32_t u; float f; } v = {bits};
    return v.f;
}

static __attribute__((noinline)) float scalar(int n)
{
    return (float)n;
}

static bool same_owner(const uint64_t a[2], const uint64_t b[2])
{
    return a[0] == b[0] && a[1] == b[1];
}

static uint64_t entity_model(PhoneShared *s, const uint8_t *ent)
{
    if (!ent || !vma_r(s, (uintptr_t)ent, 0xa0)) return 0;
    uint64_t mi = *(const uint64_t *)(ent + GTA6_ENT_MODEL_INFO_OFF);
    if (!mi || !vma_r(s, mi, GTA6_MODEL_INFO_HASH_OFF + 8)) return 0;
    return *(const uint64_t *)(mi + GTA6_MODEL_INFO_HASH_OFF);
}

static __attribute__((noinline))
bool eligible_ped(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ent, const uint8_t *states)
{
    if (!ent || !states || !vma_r(s, (uintptr_t)ent, 0xf0) ||
        ent[GTA6_ENT_TYPE_OFF] != GTA6_HANDLE_TYPE_PED) return false;
    uint64_t mi = *(const uint64_t *)(ent + GTA6_ENT_MODEL_INFO_OFF);
    if (!mi || !vma_r(s, mi, 0x268) || *(const uint32_t *)(mi + 0x264) != 0xf6a70676u)
        return false;
    uint32_t h = handle_of(ent), idx = h & 0x1ffffu;
    uint32_t pop = (*(const uint32_t *)(ent + GTA6_ENT_POP_FLAGS_OFF) >> 18) & 15;
    if (!h || idx == 0x1ffffu || pop >= 6 ||
        !vma_r(s, (uintptr_t)states + idx, 1) || states[idx] >= 5) return false;
    uint64_t model = entity_model(s, ent);
    if (!model || model == GTA6_STORY_MODEL_A || model == GTA6_STORY_MODEL_B) return false;
    uint64_t base = s->eboot_base;
    for (unsigned i = 0; i < st->guard_count && i < STREAM_IPC_MAX_GUARDS; ++i)
        if (resolve_guid(base, st->guard_guids[i]) == ent) return false;
    uint64_t data = *(const uint64_t *)(ent + 0x38);
    return !(data & 7) && vma_r(s, data, 8) &&
           ((GetCompFn)(base + GTA6_RVA_PED_COMPONENT))(h) &&
           ((GetCompFn)(base + GTA6_RVA_GET_PHYSICS_COLLIDER))(h);
}

static bool ped_on_foot(uint64_t base, const uint64_t guid[2])
{
    uint64_t args[3] = {guid[0], guid[1], 0}, ret[4];
    native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3, ret);
    return !(ret[0] | ret[1]);
}

static void wave_hit(uint64_t base, const uint64_t guid[2], const float pos[3],
                     float dx, float dy, unsigned strength, bool pedestrian);

// The possession scan already verifies live ambient humans, excludes guards
// and story actors, and resolves each GUID before checking vehicle occupancy.
// A wave uses those same filters without acquiring or changing actor ownership.
static __attribute__((noinline))
bool scan_peds(PhoneShared *s, StreamIpcBlock *st, const uint8_t *player, uint32_t wave)
{
    uint64_t base = s->eboot_base;
    const uint8_t *pool = *(uint8_t *const *)(base + GTA6_RVA_PED_POOL_PTR);
    const uint8_t *states = *(uint8_t *const *)(base + GTA6_RVA_PED_STATES_PTR);
    if (!pool || !states || !vma_r(s, (uintptr_t)pool, 0x28)) return false;
    uintptr_t data = *(const uintptr_t *)pool;
    uint32_t stride = *(const uint32_t *)(pool + GTA6_POOL_STRIDE_OFF);
    uint32_t count = *(const uint32_t *)(pool + GTA6_POOL_CAP_OFF);
    const uint32_t *flags = *(uint32_t *const *)(pool + GTA6_POOL_FLAGS_OFF);
    if (count > 4096) count = 4096;
    if (!data || !flags || !count || stride < 0xf0 || stride > 0x10000 || (stride & 7) ||
        !vma_r(s, (uintptr_t)flags, 4u * count)) return false;
    float pos[3], here[3];
    read_pos(s, player, here);
    unsigned radius = wave ? wave >> 16 : 15;
    float best = scalar(radius * radius);
    unsigned hits = 0;
    bool found = false;
    for (unsigned i = 0; i < count; ++i) {
        if ((flags[i] & 0x1ffffu) != 0x1ffffu) continue;
        uint8_t *ent = (uint8_t *)(data + (uintptr_t)i * stride);
        if (ent == player || !vma_r(s, (uintptr_t)ent, 0xa0)) continue;
        read_pos(s, ent, pos);
        float x = pos[0]-here[0], y = pos[1]-here[1], z = pos[2]-here[2];
        float d = x*x + y*y + z*z;
        if (d < best && eligible_ped(s, st, ent, states)) {
            // The controlled ped can change between the pad and script snapshots.
            // Exclude both identities, including a second view of the same handle.
            if (wave && ((uintptr_t)ent == s->ped_ptr || handle_of(ent) == s->ped_handle ||
                         handle_of(ent) == handle_of(player))) continue;
            uint64_t candidate[2] = {0, 0};
            ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(ent, candidate, 0);
            if (wave && (((wave & 0xffffu) && d < scalar(9)) || same_owner(candidate, st->legacy_owner) ||
                         same_owner(candidate, st->dog_guid) || same_owner(candidate, st->orig_guid))) continue;
            if (resolve_guid(base, candidate) != ent || !ped_on_foot(base, candidate)) continue;
            if (wave) {
                if (!(wave & 0xffffu) && native_bool_guid(base, GTA6_NAT_IS_PED_RAGDOLL, candidate))
                    continue;
                wave_hit(base, candidate, pos, x, y, wave & 0xffffu, true);
                if (!(wave & 0xffffu) && x*x + y*y >= scalar(16)) ++st->wave_far_hits;
                if (++hits == 6) break;
                continue;
            }
            st->dog_guid[0] = candidate[0];
            st->dog_guid[1] = candidate[1];
            found = true;
            best = d;
        }
    }
    return found || hits;
}

static __attribute__((noinline))
void release_dog(PhoneShared *s, StreamIpcBlock *st)
{
    if (st->dog_swapped) return;
    uint64_t base = s->eboot_base;
    if (st->dog_var_req[0]) {
        ((PedVarRelFn)(base + GTA6_RVA_PED_VAR_RELEASE))(st->dog_var_req);
        cave_zero_u64(st->dog_var_req, 2);
    }
    if (st->dog_model_hash && st->dog_model_hash != BORROWED_PED) {
        if (st->dog_guid[0] | st->dog_guid[1]) delete_temp_ped(s, st->dog_guid);
        native_bool_model(base, GTA6_NAT_RELEASE_MODEL, st->dog_model_hash);
    }
    cave_zero_u64(st->dog_guid, 2);
    cave_zero_u64(st->orig_guid, 2);
    st->orig_model_hash = st->dog_model_hash = 0;
    st->return_pending = st->saw_target = st->dog_model_idx = st->dog_loaded = 0;
    st->dog_state = STREAM_DOG_IDLE;
}

static __attribute__((noinline))
bool change_actor(uint64_t base, const uint64_t guid[2], bool clear_tasks)
{
    uint64_t args[6], ret[4];
    cave_zero_u64(args, 6);
    args[1] = guid[0];
    args[2] = guid[1];
    native_call(base, GTA6_NAT_CHANGE_PLAYER_PED, args, 6, ret);
    if (!(ret[0] & 1)) return false;
    if (clear_tasks) {
        args[0] = guid[0];
        args[1] = guid[1];
        args[2] = 0;
        native_call(base, GTA6_NAT_CLEAR_PED_TASKS, args, 4, ret);
    }
    return true;
}

static __attribute__((noinline))
bool restore_actor(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped, const uint64_t guid[2])
{
    uint64_t base = s->eboot_base;
    if (!st->dog_swapped || !same_owner(guid, st->dog_guid) ||
        resolve_guid(base, guid) != ped || !st->orig_model_hash ||
        entity_model(s, resolve_guid(base, st->orig_guid)) != st->orig_model_hash) return false;
    bool borrow = st->dog_model_hash == BORROWED_PED;
    float pos[3];
    read_pos(s, ped, pos);
    if (!change_actor(base, st->orig_guid, !borrow)) return false;
    if (!borrow) {
        uint64_t args[8], ret[4];
        cave_zero_u64(args, 8);
        args[0] = st->orig_guid[0];
        args[1] = st->orig_guid[1];
        args[2] = pack_f32_pair(pos[0], pos[1]);
        args[3] = f32_bits(pos[2]);
        native_call(base, GTA6_NAT_SET_ENT_COORDS, args, 8, ret);
    }
    // Release the temporary ped only after observing the switch on a later tick.
    st->return_pending = 0;
    return true;
}

// A successful change may still report the old ped for several frames.
// Keep ownership until we see the target and then the original, or until
// the scene's full observation window closes without a change.
static void observe_actor(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped,
                          const uint64_t guid[2], bool safe)
{
    if (!st->dog_swapped || resolve_guid(s->eboot_base, guid) != ped) return;
    if (same_owner(guid, st->dog_guid)) {
        st->saw_target = 1;
        bool queued = st->cmd_seq != st->cmd_ack && st->cmd_op == STREAM_CMD_RESTORE_ORIG;
        if (st->return_pending && safe && !queued && st->script_ticks % 30u == 0) {
            --st->return_pending;
            restore_actor(s, st, ped, guid);
        }
    } else if (st->saw_target && same_owner(guid, st->orig_guid) &&
               entity_model(s, ped) == st->orig_model_hash) {
        st->dog_swapped = 0;
        release_dog(s, st);
    }
}

static __attribute__((noinline))
bool model_command(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped,
                   const uint64_t guid[2], bool safe)
{
    uint64_t base = s->eboot_base, target = st->cmd_arg0;
    if (st->cmd_op == STREAM_CMD_RELEASE_DOG) {
        if (same_owner(guid, st->orig_guid) && resolve_guid(base, guid) == ped &&
            entity_model(s, ped) == st->orig_model_hash) st->dog_swapped = 0;
        release_dog(s, st);
        return !st->dog_swapped;
    }
    st->dbg[DBG_MODEL] = 0x10000u | (st->cmd_op << 20) | (!safe ? 2u : 0u) |
                         (resolve_guid(base, guid) != ped ? 16u : 0u);
    if (!safe || resolve_guid(base, guid) != ped) return false;
    if (st->cmd_op == STREAM_CMD_RESTORE_ORIG)
        return restore_actor(s, st, ped, guid);
    if (st->dog_swapped || !target) return false;
    bool borrow = target == BORROWED_PED;
    if (st->cmd_op == STREAM_CMD_PREPARE_DOG) {
        st->dbg[DBG_MODEL] |= (st->dog_state ? 0x100u : 0u) |
                              (st->powers[SP_RAINING_ANIMALS].deadline_us ? 0x200u : 0u) |
                              (!st->player_model ? 0x400u : 0u) | (!st->cmd_arg1 ? 0x800u : 0u);
        if (st->dog_state || st->powers[SP_RAINING_ANIMALS].deadline_us || !st->player_model) return false;
        if (!borrow) {
            if (!native_bool_model(base, GTA6_NAT_IS_MODEL_CDIMAGE, target)) st->dbg[DBG_MODEL] |= 0x1000u;
            if (!native_bool_model(base, GTA6_NAT_IS_MODEL_VALID, target)) st->dbg[DBG_MODEL] |= 0x2000u;
            if (st->dbg[DBG_MODEL] & 0x3800u) return false;
        }
        st->orig_guid[0] = guid[0];
        st->orig_guid[1] = guid[1];
        st->orig_model_hash = st->player_model;
        st->dog_model_hash = target;
        if (borrow) {
            if (!scan_peds(s, st, ped, 0)) {
                release_dog(s, st);
                return false;
            }
            st->dog_state = STREAM_DOG_READY;
            st->dog_loaded = 1;
        } else {
            st->dog_model_idx = (uint32_t)st->cmd_arg1;
            native_bool_model(base, GTA6_NAT_REQUEST_MODEL, target);
            st->dog_state = STREAM_DOG_WAIT_MODEL;
        }
        return true;
    }
    if (st->dog_state != STREAM_DOG_READY || !st->dog_loaded || st->dog_model_hash != target ||
        !same_owner(guid, st->orig_guid) || st->player_model != st->orig_model_hash) return false;
    if (borrow) {
        uint8_t *ent = resolve_guid(base, st->dog_guid);
        if (ent == ped || !eligible_ped(s, st, ent, *(uint8_t **)(base + GTA6_RVA_PED_STATES_PTR))) return false;
        if (!ped_on_foot(base, st->dog_guid)) return false;
    } else {
        if (!st->dog_model_idx || !st->dog_var_req[0]) return false;
        void *animal = spawn_ped_model(s, st, ped, st->dog_model_idx, st->dog_var_req[0],
                                       (uint32_t)st->dog_var_req[1], st->c_spawn_offset, 0);
        ((PedVarRelFn)(base + GTA6_RVA_PED_VAR_RELEASE))(st->dog_var_req);
        cave_zero_u64(st->dog_var_req, 2);
        if (!animal) return false;
        ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(animal, st->dog_guid, 0);
        if (resolve_guid(base, st->dog_guid) != animal) {
            cave_zero_u64(st->dog_guid, 2);
            ((EntityDeleteRawFn)(base + GTA6_RVA_ENTITY_DELETE_RAW))(animal);
            return false;
        }
    }
    st->dog_swapped = change_actor(base, st->dog_guid, !borrow);
    return st->dog_swapped != 0;
}
#endif
