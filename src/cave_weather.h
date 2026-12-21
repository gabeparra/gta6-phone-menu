#ifndef CAVE_WEATHER_H
#define CAVE_WEATHER_H

static __attribute__((noinline))
void weather_release(uint64_t base, StreamIpcBlock *st)
{
    uint64_t ret[4];
    native_call(base, GTA6_NAT_CLEAR_WEATHER, 0, 0, ret);
    st->weather_pinned = 0;
    st->weather_deadline_us = 0;
}

// Bit zero retains the scene's indefinite pin. Timed triggers carry their
// duration in the high word so it is published with the same command.
static __attribute__((noinline))
void weather_set(uint64_t base, StreamIpcBlock *st, uint32_t hash, uint64_t options)
{
    uint32_t ms = (uint32_t)(options >> 32);
    if (ms > 300000u) ms = 300000u;
    if (hash) {
        uint64_t args[7], ret[4];
        cave_zero_u64(args, 7);
        args[0] = hash;
        args[1] = args[6] = 1;
        args[2] = options != 0;
        native_call(base, GTA6_NAT_SET_WEATHER, args, 7, ret);
    }
    if (!hash || !options) weather_release(base, st);
    else {
        st->weather_pinned = 1;
        st->weather_deadline_us = ms ? st->script_us + (uint64_t)ms * 1000u : 0;
    }
}

static inline void weather_tick(uint64_t base, StreamIpcBlock *st)
{
    if (st->weather_pinned && st->weather_deadline_us && st->script_us >= st->weather_deadline_us)
        weather_release(base, st);
}
#endif
