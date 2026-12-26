#pragma once

// Wanted level commands and quiet Never Wanted suppression.
// Keeping max wanted clamped to 0 and gating clear_wanted_full behind an
// active incident check prevents repeated "Heat cleared" game notifications.

static __attribute__((noinline))
void clear_incident_id(uint64_t base, int32_t incident)
{
    if (incident == -1) return;
    uint64_t args[2] = {(uint64_t)(int64_t)incident, 0u};
    uint64_t ret[4];
    native_call(base, GTA6_NAT_INCIDENT_ACTIVE, args, 2u, ret);
    if ((ret[0] & 1u) != 0u)
        native_call(base, GTA6_NAT_CLEAR_INCIDENT, args, 1u, ret);
}

static __attribute__((noinline))
bool scan_wanted_pool(PhoneShared *s, const uint8_t *ped, bool clear_all)
{
    uint32_t phandle = ped ? handle_of(ped) : 0u;
    uint64_t base = s->eboot_base;
    if (!phandle || !vma_r(s, base + GTA6_RVA_INCIDENT_POOL_PTR, 8u)) return false;
    uint64_t pool = *(const uint64_t *)(uintptr_t)(base + GTA6_RVA_INCIDENT_POOL_PTR);
    if (pool < UINT64_C(0x10000) || (pool & 7u) != 0u || !vma_r(s, pool, 0x30u)) return false;
    uint64_t arr = *(const uint64_t *)(uintptr_t)(pool + 0x00u);
    uint32_t stride = *(const uint32_t *)(uintptr_t)(pool + GTA6_POOL_STRIDE_OFF);
    uint32_t cap = *(const uint32_t *)(uintptr_t)(pool + GTA6_POOL_CAP_OFF);
    uint64_t flags_va = *(const uint64_t *)(uintptr_t)(pool + GTA6_POOL_FLAGS_OFF);
    uint32_t mask = *(const uint32_t *)(uintptr_t)(pool + 0x28u);
    if (cap > 0x1000u) cap = 0x1000u;
    if (arr < UINT64_C(0x10000) || flags_va < UINT64_C(0x10000) ||
        stride < 0x2C30u || stride > 0x10000u || cap == 0u ||
        !vma_r(s, flags_va, (uint64_t)cap * 4u))
        return false;
    const uint32_t *flags = (const uint32_t *)(uintptr_t)flags_va;
    bool found = false;
    for (uint32_t i = 0u; i < cap; ++i) {
        if (((~flags[i]) & mask) != 0u) continue;
        uint64_t slot = arr + (uint64_t)i * (uint64_t)stride;
        if (!vma_r(s, slot, 0x2C30u)) continue;
        if (*(const uint32_t *)(uintptr_t)(slot + 0x2A78u) == phandle &&
            *(const uint32_t *)(uintptr_t)(slot + 0x2B58u) == 1u) {
            int32_t inc = *(const int32_t *)(uintptr_t)(slot + 0x2C2Cu);
            if (clear_all) {
                clear_incident_id(base, inc);
                found = true;
            } else if (inc != -1) {
                uint64_t args[2] = {(uint64_t)(int64_t)inc, 0u};
                uint64_t ret[4];
                native_call(base, GTA6_NAT_INCIDENT_ACTIVE, args, 2u, ret);
                if ((ret[0] & 1u) != 0u) return true;
            }
        }
    }
    return found;
}

static __attribute__((noinline))
bool wanted_incident_active(PhoneShared *s, const uint8_t *ped, const uint64_t cur_guid[2])
{
    uint64_t base = s->eboot_base;
    uint64_t args[4] = {cur_guid[0], cur_guid[1], 0u, 1u};
    uint64_t ret[4];
    native_call(base, GTA6_NAT_CLEAR_WANTED_FAST, args, 4u, ret);
    int32_t incident = (int32_t)ret[0];
    if (incident != -1) {
        uint64_t chk[2] = {(uint64_t)(int64_t)incident, 0u};
        native_call(base, GTA6_NAT_INCIDENT_ACTIVE, chk, 2u, ret);
        if ((ret[0] & 1u) != 0u) return true;
    }
    return scan_wanted_pool(s, ped, false);
}

static __attribute__((noinline))
void clear_wanted_full(PhoneShared *s, const uint8_t *ped, const uint64_t cur_guid[2])
{
    uint64_t base = s->eboot_base;
    uint64_t args[5];
    uint64_t ret[4];

    // 0x06BBDF40 queries the active incident ID rather than clearing wanted stars.
    args[0] = cur_guid[0];
    args[1] = cur_guid[1];
    args[2] = 0u;
    args[3] = 1u;
    native_call(base, GTA6_NAT_CLEAR_WANTED_FAST, args, 4u, ret);
    int32_t incident = (int32_t)ret[0];

    args[0] = cur_guid[0];
    args[1] = cur_guid[1];
    args[2] = UINT64_C(0x11CA4541);
    args[3] = 0u;
    args[4] = 0u;
    native_call(base, GTA6_NAT_CLEAR_WANTED_EVENT, args, 5u, ret);

    args[0] = cur_guid[0];
    args[1] = cur_guid[1];
    native_call(base, GTA6_NAT_CLEAR_WANTED_A, args, 2u, ret);
    native_call(base, GTA6_NAT_CLEAR_WANTED_B, args, 2u, ret);
    clear_incident_id(base, incident);
    (void)scan_wanted_pool(s, ped, true);

    args[0] = cur_guid[0];
    args[1] = cur_guid[1];
    args[2] = 0u;
    native_call(base, GTA6_NAT_RESET_WANTED_STATE, args, 3u, ret);
    native_call(base, GTA6_NAT_SET_WANTED_LEVEL, args, 3u, ret);
}

static inline void set_max_wanted_pair(uint64_t base, uint32_t cap, uint32_t aux)
{
    uint64_t args[1], ret[4];
    args[0] = (uint64_t)cap;
    native_call(base, GTA6_NAT_SET_MAX_WANTED, args, 1u, ret);
    args[0] = (uint64_t)aux;
    native_call(base, GTA6_NAT_SET_MAX_WANTED_AUX, args, 1u, ret);
}

static __attribute__((noinline))
void stop_never_wanted(uint64_t base, StreamIpcBlock *st)
{
    uint32_t saved = st->never_wanted_saved_max;
    st->never_wanted_deadline_us = 0;
    st->never_wanted_next_clear_us = 0;
    st->never_wanted_saved_max = 0;
    if (saved) {
        uint32_t aux = saved > 5u ? 5u : saved;
        set_max_wanted_pair(base, aux + 1u, aux);
    }
}

static __attribute__((noinline))
void refresh_never_wanted(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped,
                          const uint64_t cur_guid[2], bool force_initial)
{
    uint64_t base = s->eboot_base, ret[4];
    native_call(base, GTA6_NAT_GET_MAX_WANTED, 0, 0u, ret);
    uint32_t cur_max = (uint32_t)ret[0];
    if (!st->never_wanted_saved_max)
        st->never_wanted_saved_max = (cur_max >= 1u && cur_max <= 6u) ? cur_max : 5u;
    if (cur_max != 0u)
        set_max_wanted_pair(base, 0u, 0u);

    bool active = !force_initial && wanted_incident_active(s, ped, cur_guid);
    if (force_initial || (active && st->script_us >= st->never_wanted_next_clear_us)) {
        clear_wanted_full(s, ped, cur_guid);
        st->never_wanted_next_clear_us = finite_deadline(st->script_us, UINT64_C(1500000));
    }
}

static __attribute__((noinline, unused))
uint32_t wanted_command(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped,
                        const uint64_t cur_guid[2], uint64_t a0, uint64_t a1)
{
    if (!(cur_guid[0] | cur_guid[1])) return 0u;
    uint64_t base = s->eboot_base;
    if (a0 == UINT64_C(0xFFFFFFFF)) {
        if (a1 == 0u) {
            stop_never_wanted(base, st);
        } else {
            bool was_active = legacy_active(&st->never_wanted_deadline_us, st->script_us);
            st->never_wanted_deadline_us = legacy_deadline(st->script_us, a1);
            st->never_wanted_total_ms = legacy_total_ms(a1);
            refresh_never_wanted(s, st, ped, cur_guid, !was_active);
        }
        return 1u;
    }

    uint32_t stars = (uint32_t)a0;
    if (stars > 5u) stars = 5u;
    stop_never_wanted(base, st);
    if (stars == 0u) {
        clear_wanted_full(s, ped, cur_guid);
    } else {
        uint64_t args[3], ret[4];
        native_call(base, GTA6_NAT_GET_MAX_WANTED, 0, 0u, ret);
        if ((uint32_t)ret[0] < stars)
            set_max_wanted_pair(base, stars + 1u, stars);
        args[0] = cur_guid[0];
        args[1] = cur_guid[1];
        args[2] = (uint64_t)stars;
        native_call(base, GTA6_NAT_SET_WANTED_LEVEL, args, 3u, ret);
    }
    return 1u;
}
