#ifndef CAVE_ALERTS_H
#define CAVE_ALERTS_H

typedef void (*FrontendCueFn)(void *, uint32_t, uint32_t, int, int, float);

static __attribute__((noinline))
bool hud_banner(PhoneShared *s, unsigned style, char *text, float seconds)
{
    uint64_t base = s->eboot_base;
    if (style >= BANNER_COUNT || !text[0] ||
        !*(const volatile uint8_t *)(base + GTA6_RVA_HUD_TOAST_READY)) return false;
    void *mgr = *(void *volatile *)(base + GTA6_RVA_HUD_TOAST_MGR);
    if (!mgr || !vma_r(s, (uintptr_t)mgr, 0x20)) return false;
    text[127] = 0;
    if (style == BANNER_TICKER) {
        ((HudToastFn)(base + GTA6_RVA_HUD_TICKER))(mgr, text);
    } else {
        _Alignas(16) uint8_t msg[0xc0];
        cave_zero_u8(msg, sizeof(msg));
        bool update = style == BANNER_UPDATE;
        if (update) *(volatile uint32_t *)(msg + 0x58) = GTA6_HUD_UPDATE_STYLE;
        else *(volatile uint32_t *)(msg + 0x2c) = GTA6_HUD_TOAST_STYLE_HELP;
        *(volatile uint32_t *)(msg + 0x40) = update ? 3 : 4;
        *(volatile float *)(msg + 0x44) = seconds;
        *(volatile uint64_t *)(msg + 0x50) = (uintptr_t)text;
        ((HudToastFn)(base + (update ? GTA6_RVA_HUD_UPDATE : GTA6_RVA_HUD_TOAST_FN)))(mgr, msg);
    }
    return true;
}

static __attribute__((noinline))
void alert_tick(PhoneShared *s, AlertJob *job, bool stop)
{
    uint32_t seq = __atomic_load_n(&job->seq, __ATOMIC_ACQUIRE);
    if (seq == job->ack) return;
    job->ok = 0;
    if (!stop && job->op == CREATOR_BANNER) {
        job->ok = hud_banner(s, job->value, job->text, scalar(job->value == BANNER_UPDATE ? 6 : 10));
    } else if (!stop && job->op == CREATOR_CUE && job->value < CUE_COUNT) {
        uint32_t cue = job->value == CUE_POSITIVE ? GTA6_CUE_POSITIVE :
                       job->value == CUE_NEUTRAL ? GTA6_CUE_NEUTRAL :
                       job->value == CUE_NEGATIVE ? GTA6_CUE_NEGATIVE : GTA6_CUE_OBJECTIVE;
        uint64_t base = s->eboot_base;
        ((FrontendCueFn)(base + GTA6_RVA_PLAY_CUE))((void *)(base + GTA6_RVA_CUE_MANAGER),
            cue, GTA6_CUE_BANK, 0, 0, power_float(GTA6_CUE_VOLUME_BITS));
        job->ok = 1;
    }
    __atomic_store_n(&job->ack, seq, __ATOMIC_RELEASE);
}
#endif
