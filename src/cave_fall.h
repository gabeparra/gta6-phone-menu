#ifndef CAVE_FALL_H
#define CAVE_FALL_H

// Super Jump and teleports share the existing temporary No Fall switch.
// Each owns its own expiry. The manual phone switch outlives both timers.
static __attribute__((noinline))
void temporary_no_fall(uint64_t base, StreamIpcBlock *st, const uint8_t *ped, bool enable)
{
    if (!ped || !!st->sjump_nofall_on == enable) return;
    if (enable || !(st->keep_flags & KEEP_NO_FALL))
        ((SetEntFlagFn)(base + GTA6_RVA_SET_ENTITY_FLAG))((void *)(uintptr_t)ped,
                                                        GTA6_ENT_FLAG_PED_NO_FALL, enable);
    st->sjump_nofall_on = enable;
}
#endif
