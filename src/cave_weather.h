#ifndef CAVE_WEATHER_H
#define CAVE_WEATHER_H

// SET_WEATHER accepts preset hashes. Natural weather uses a pair of table
// indices and a blend weight, which must stay together across a burst.
static __attribute__((noinline))
void apply_weather(uint64_t base, uint32_t hash, bool pin)
{
    uint64_t args[7], ret[4];
    if (!hash) {
        native_call(base, GTA6_NAT_CLEAR_WEATHER, 0, 0, ret);
        return;
    }
    cave_zero_u64(args, 7);
    args[0] = hash;
    args[1] = args[6] = 1;
    args[2] = pin;
    native_call(base, GTA6_NAT_SET_WEATHER, args, 7, ret);
}

static __attribute__((noinline))
void stop_storm_shake(uint64_t base, StreamIpcBlock *st)
{
    uint64_t arg = 1u, ret[4];
    native_call(base, GTA6_NAT_STOP_CAM_SHAKE, &arg, 1u, ret);
    ++st->shake_stop_calls;
}

static __attribute__((noinline))
void weather_release(uint64_t base, StreamIpcBlock *st)
{
    uint32_t prev = st->weather_hash;
    apply_weather(base, 0, false);
    if (prev == GTA6_WEATHER_HURRICANE_HASH || prev == GTA6_WEATHER_THUNDERSTORM_HASH)
        stop_storm_shake(base, st);
    st->weather_hash = st->weather_pinned = 0;
    st->weather_deadline_us = 0;
    CHAOS_SLOT(st, SP_STORM_BURST).deadline_us = 0;
}

// Releasing the pin alone leaves the storm in the blend for tens of
// seconds. Snapshot once, even if a later trigger extends this burst.
static __attribute__((noinline))
void storm_begin(PhoneShared *s, StreamIpcBlock *st)
{
    uint64_t base = s->eboot_base;
    StormWeather *w = &STORM_WEATHER(st);
    w->table = 0;
    if (!st->weather_pinned) {
        uint64_t table = *(const volatile uint64_t *)(base + GTA6_RVA_WEATHER_TABLE_PTR);
        w->count = *(const volatile uint32_t *)(base + GTA6_RVA_WEATHER_TABLE_COUNT);
        w->current = *(const volatile uint32_t *)(base + GTA6_RVA_WEATHER_CUR_IDX);
        w->next = *(const volatile uint32_t *)(base + GTA6_RVA_WEATHER_NEXT_IDX);
        w->blend = *(const volatile float *)(base + GTA6_RVA_WEATHER_BLEND);
        if (w->count <= 256 && w->current < w->count && w->next < w->count &&
            w->blend >= 0 && w->blend <= scalar(1) &&
            vma_r(s, table, w->count * GTA6_WEATHER_ENTRY_STRIDE))
            w->table = table;
    }
    apply_weather(base, GTA6_WEATHER_THUNDERSTORM_HASH, true);
}

static __attribute__((noinline))
void storm_end(PhoneShared *s, StreamIpcBlock *st, bool clearing)
{
    uint64_t base = s->eboot_base;
    StormWeather *w = &STORM_WEATHER(st);
    CHAOS_SLOT(st, SP_STORM_BURST).deadline_us = 0;
    stop_storm_shake(base, st);
    cave_arm_rumble_stop(s, 12u);
    if (st->weather_pinned) {
        // Preserve the original deadline on expiry. All Clear may restore
        // the look once but must never leave an override running.
        apply_weather(base, st->weather_hash, !clearing);
        if (!clearing) return;
    }
    weather_release(base, st);
    if (w->table && w->table == *(const volatile uint64_t *)(base + GTA6_RVA_WEATHER_TABLE_PTR) &&
        w->count == *(const volatile uint32_t *)(base + GTA6_RVA_WEATHER_TABLE_COUNT) &&
        vma_ok(s, base + GTA6_RVA_WEATHER_CUR_IDX, 12, SCE_KERNEL_PROT_CPU_READ | SCE_KERNEL_PROT_CPU_WRITE)) {
        *(volatile uint32_t *)(base + GTA6_RVA_WEATHER_CUR_IDX) = w->current;
        *(volatile uint32_t *)(base + GTA6_RVA_WEATHER_NEXT_IDX) = w->next;
        *(volatile float *)(base + GTA6_RVA_WEATHER_BLEND) = w->blend;
    }
    w->table = 0;
}

// Bit zero retains the scene's indefinite pin. Timed triggers carry their
// duration in the high word so it is published with the same command.
static __attribute__((noinline))
void weather_set(uint64_t base, StreamIpcBlock *st, uint32_t hash, uint64_t options)
{
    uint32_t ms = (uint32_t)(options >> 32);
    if (ms > 300000u) ms = 300000u;
    // A newer explicit weather request supersedes a burst.
    CHAOS_SLOT(st, SP_STORM_BURST).deadline_us = 0;
    STORM_WEATHER(st).table = 0;
    if (hash) apply_weather(base, hash, options != 0);
    if (!hash || !options) weather_release(base, st);
    else {
        st->weather_hash = hash;
        st->weather_pinned = 1;
        st->weather_total_ms = ms;
        st->weather_deadline_us = ms ? st->script_us + (uint64_t)ms * 1000u : 0;
    }
}

static inline void weather_tick(uint64_t base, StreamIpcBlock *st)
{
    if (st->weather_pinned && st->weather_deadline_us && st->script_us >= st->weather_deadline_us) {
        // A timed preset continues counting down underneath the burst.
        if (!CHAOS_SLOT(st, SP_STORM_BURST).deadline_us) weather_release(base, st);
        else {
            st->weather_hash = st->weather_pinned = 0;
            st->weather_deadline_us = 0;
        }
    }
}
#endif
