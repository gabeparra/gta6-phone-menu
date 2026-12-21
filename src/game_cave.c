// Execute-Only (XO-safe) position-independent code cave for standalone GTA VI Phone Mod Menu
// (PPSA38500 v01.002.001).
//
// Zero .rodata / (%rip) reads, zero relocations: all state, strings, and constants live in RW
// memory (PhoneShared + private mmap'd CaveUiBlock). Coexists cleanly with gta6-flying-cars.elf
// ("FLY6") and VI-Patch via 16-byte CaveBlobHeader + CaveCommonHdr GOT chaining.

#include "cave_ipc.h"
#include "gta6_offsets.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xmmintrin.h>

#define SCE_KERNEL_PROT_CPU_READ  0x1u
#define SCE_KERNEL_PROT_CPU_WRITE 0x2u

// 16-byte external-only metadata header at cave_addr + 0x00 (never read by XO cave CPU).
__attribute__((section(".cave.hdr"), used))
const CaveBlobHeader kPhoneCaveHdr = {
    PHONE_SHARED_MAGIC,
    CAVE_HDR_VERSION,
    PHONE_SHARED_HDR_SENTINEL
};

typedef struct {
    void *start;
    void *end;
    uint64_t offset;
    int32_t protection;
    int32_t memoryType;
    uint8_t flags;
    char name[32];
    uint8_t pad[7];
} Ps5VirtualQueryInfo;

_Static_assert(sizeof(Ps5VirtualQueryInfo) == 0x48, "Ps5VirtualQueryInfo size");

typedef struct {
    uint32_t buttons;
    uint8_t lx, ly;
    uint8_t rx, ry;
    uint8_t l2, r2;
    uint8_t pad0[0x42];
    uint8_t connected;
    uint8_t pad1[0x13];
} Ps5PadData;

_Static_assert(__builtin_offsetof(Ps5PadData, connected) == 0x4C, "Ps5PadData.connected offset");

typedef int32_t  (*PadReadStateFn)(int32_t handle, Ps5PadData *data);
typedef int32_t  (*VirtualQueryFn)(const void *addr, int flags, Ps5VirtualQueryInfo *info, size_t size);
typedef uint64_t (*GetProcessTimeFn)(void);
typedef void     (*LockFn)(void *singleton);
typedef uint8_t *(*GetPhysFn)(uint32_t handle);
typedef uint8_t *(*GetCompFn)(uint32_t handle);
typedef void     (*SetSubVelFn)(uint8_t *sub, __m128 vel);
typedef void     (*ColliderSetVelFn)(uint8_t *phys, __m128 vel);
typedef void     (*SetXformFn)(uint8_t *ent, const void *xform, int a, int b, int c);
typedef void     (*SyncApplyFn)(uint8_t *sync_obj);
typedef void     (*OnAcquireFn)(intptr_t object);
typedef void    *(*MmapFn)(void *addr, size_t len, int prot, int flags, int fd, int64_t offset);

static __attribute__((noinline)) PhoneShared *get_shared_ptr(void)
{
    uint64_t addr;
    // Patched by ps5_injector before writing the cave into GTA VI.
    __asm__("movabsq $0x5249504150484f4e, %0" : "=r"(addr));
    return (PhoneShared *)addr;
}

static inline uint32_t handle_of(const uint8_t *ent)
{
    return *(const uint32_t *)(ent + GTA6_ENT_HANDLE_OFF);
}

static __attribute__((noinline))
bool vma_ok(PhoneShared *s, uint64_t addr, uint64_t len, uint32_t prot)
{
    uint64_t base = s->eboot_base;
    PhoneVmaCache *vc = &s->vma;
    if (addr < UINT64_C(0x100000) || addr + len < addr)
        return false;
    if (prot == SCE_KERNEL_PROT_CPU_READ) {
        for (uint32_t i = 0; i < vc->count && i < PHONE_VMA_CACHE_SIZE; ++i) {
            if (addr >= vc->start[i] && addr + len <= vc->end[i])
                return true;
        }
    }
    VirtualQueryFn vq = *(VirtualQueryFn const *)(base + GTA6_GOT_SCE_KERNEL_VQUERY);
    if (!vq)
        return false;
    Ps5VirtualQueryInfo info;
    if (vq((const void *)addr, 0, &info, sizeof(info)) < 0)
        return false;
    uint64_t st = (uint64_t)info.start;
    uint64_t en = (uint64_t)info.end;
    if (((uint32_t)info.protection & prot) != prot || st > addr || en < addr + len)
        return false;
    if (prot == SCE_KERNEL_PROT_CPU_READ) {
        uint32_t idx = (vc->count < PHONE_VMA_CACHE_SIZE)
                           ? vc->count++
                           : (vc->next++ & (PHONE_VMA_CACHE_SIZE - 1u));
        vc->start[idx] = st;
        vc->end[idx] = en;
    }
    return true;
}

static __attribute__((noinline))
bool vma_r(PhoneShared *s, uint64_t addr, uint64_t len)
{
    return vma_ok(s, addr, len, SCE_KERNEL_PROT_CPU_READ);
}

static __attribute__((noinline))
bool ent_ok(PhoneShared *s, uint64_t ptr, uint32_t handle)
{
    return ptr && vma_r(s, ptr, 0xA0u) && handle_of((const uint8_t *)ptr) == handle;
}

static __attribute__((noinline))
void phys_lock(uint64_t base, int do_lock)
{
    void *lock = (void *)(base + GTA6_RVA_PHYSICS_LOCK_SINGLETON);
    ((LockFn)(base + (do_lock ? GTA6_RVA_PHYSICS_LOCK : GTA6_RVA_PHYSICS_UNLOCK)))(lock);
}

static __attribute__((noinline))
void read_pos(const PhoneShared *s, const uint8_t *ent, float out[3])
{
    float c32 = *(const volatile float *)&s->c_32;
    int16_t sx = *(const int16_t *)(ent + 0x7Cu);
    int16_t sy = *(const int16_t *)(ent + 0x7Eu);
    out[0] = (float)sx * c32 + *(const float *)(ent + 0x70u);
    out[1] = (float)sy * c32 + *(const float *)(ent + 0x74u);
    out[2] = *(const float *)(ent + 0x78u);
}

static __attribute__((noinline))
void set_vel(PhoneShared *s, uint8_t *ent, float vx, float vy, float vz)
{
    uint64_t base = s->eboot_base;
    uint32_t h = handle_of(ent);
    if (!h)
        return;
    phys_lock(base, 1);
    uint8_t *phys = ((GetPhysFn)(base + GTA6_RVA_GET_PHYSICS_COLLIDER))(h);
    if (phys && vma_r(s, (uint64_t)phys, 0x10u)) {
        float cz = *(const volatile float *)&s->c_zero;
        __m128 vel = _mm_set_ps(cz, vz, vy, vx);
        uint64_t sub_ptr = *(uint64_t *)(phys + 0x8u) & ~UINT64_C(0xF);
        if (sub_ptr && vma_r(s, sub_ptr, 0x40u)) {
            uint8_t *sub = *(uint8_t **)(sub_ptr + 0x38u);
            if (sub && vma_r(s, (uint64_t)sub, 0x18u) &&
                *(int32_t *)(sub + 0x10u) != 0)
                ((SetSubVelFn)(base + GTA6_RVA_SET_COLLIDER_VELOCITY))(sub, vel);
        }
        void **vtbl = *(void ***)phys;
        if (vtbl && vma_r(s, (uint64_t)vtbl + GTA6_COLLIDER_VTBL_SET_VEL, 8u)) {
            ColliderSetVelFn fn = (ColliderSetVelFn)vtbl[GTA6_COLLIDER_VTBL_SET_VEL / 8u];
            if (fn)
                fn(phys, vel);
        }
    }
    phys_lock(base, 0);
}

static __attribute__((noinline))
void set_xform(PhoneShared *s, uint8_t *ent, const float m[12], float wx, float wy, float wz)
{
    uint64_t base = s->eboot_base;
    float c32 = *(const volatile float *)&s->c_32;
    float cinv32 = *(const volatile float *)&s->c_inv32;
    float cz = *(const volatile float *)&s->c_zero;

    uint8_t xform[0x40];
    float *xf = (float *)xform;
    for (uint32_t i = 0; i < 12u; ++i)
        xf[i] = m[i];

    int32_t nsx = (int32_t)(wx * cinv32);
    int32_t nsy = (int32_t)(wy * cinv32);
    if (wx < cz && (float)nsx * c32 > wx) nsx--;
    if (wy < cz && (float)nsy * c32 > wy) nsy--;
    *(float *)(xform + 0x30u) = wx - (float)nsx * c32;
    *(float *)(xform + 0x34u) = wy - (float)nsy * c32;
    *(float *)(xform + 0x38u) = wz;
    *(int16_t *)(xform + 0x3Cu) = (int16_t)nsx;
    *(int16_t *)(xform + 0x3Eu) = (int16_t)nsy;

    phys_lock(base, 1);
    void **vtbl = *(void ***)ent;
    if (vtbl && vma_r(s, (uint64_t)vtbl + GTA6_ENT_VTBL_SET_XFORM, 8u)) {
        SetXformFn fn = (SetXformFn)vtbl[GTA6_ENT_VTBL_SET_XFORM / 8u];
        if (fn)
            fn(ent, xform, 1, 1, 0);
    }
    if (*(const uint8_t *)(ent + GTA6_ENT_TYPE_OFF) == GTA6_HANDLE_TYPE_VEHICLE) {
        uint8_t *sync_obj = ((GetCompFn)(base + GTA6_RVA_SYNC_ENT_LOOKUP))(handle_of(ent));
        if (sync_obj)
            ((SyncApplyFn)(base + GTA6_RVA_SYNC_ENT_APPLY))(sync_obj);
    }
    phys_lock(base, 0);
}

static __attribute__((noinline))
void repair_parts(PhoneShared *s, uint32_t vh)
{
    uint64_t base = s->eboot_base;
    float cz = *(const volatile float *)&s->c_zero;
    uint8_t *comp = ((GetCompFn)(base + GTA6_RVA_GET_VEH_PARTS_COMP))(vh);
    if (!comp || !vma_r(s, (uint64_t)comp, 0xD0u))
        return;
    uint32_t count = *(const uint32_t *)(comp + 0xC4u);
    uint8_t *arr = *(uint8_t **)(comp + 0xC8u);
    if (!arr || count == 0u || count > 256u)
        return;
    if (!vma_ok(s, (uint64_t)arr, (uint64_t)count * 20u,
                SCE_KERNEL_PROT_CPU_READ | SCE_KERNEL_PROT_CPU_WRITE))
        return;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t *p = arr + (uint64_t)i * 20u;
        float max_hp = *(const float *)(p + 0x00u);
        if (max_hp < cz) max_hp = cz;
        if (max_hp > *(const float *)(p + 0x04u))
            *(uint8_t *)(p + 0x11u) = 1u;
        *(float *)(p + 0x04u) = max_hp;
    }
}

static __attribute__((noinline))
void snapshot_entities(PhoneShared *s)
{
    uint64_t base = s->eboot_base;
    uint8_t *ped = *(uint8_t *volatile *)(base + GTA6_RVA_LOCAL_PLAYER_PED);
    if (ped && vma_r(s, (uint64_t)ped, 0xA0u)) {
        s->ped_ptr = (uint64_t)ped;
        s->ped_handle = handle_of(ped);
    } else {
        s->ped_ptr = 0u;
        s->ped_handle = 0u;
    }

    uint8_t *veh = *(uint8_t *volatile *)(base + GTA6_RVA_LOCAL_PLAYER_VEH);
    if (veh && vma_r(s, (uint64_t)veh, 0xA0u)) {
        uint32_t vh = handle_of(veh);
        uint32_t slot = vh & 0x1FFFFu;
        if (vh && slot != 0x1FFFFu && ((vh >> 17) & 0x1Fu) == GTA6_HANDLE_TYPE_VEHICLE) {
            s->veh_valid = 1u;
            s->veh_ptr = (uint64_t)veh;
            s->veh_handle = vh;
            return;
        }
    }
    s->veh_valid = 0u;
    s->veh_ptr = 0u;
    s->veh_handle = 0u;
}

__attribute__((section(".cave.entry"), used))
int32_t PadReadStateHook(int32_t handle, Ps5PadData *data)
{
    PhoneShared *s = get_shared_ptr();
    uint64_t orig_addr = s->orig_pad_read_state;
    if (!orig_addr)
        return -1;
    int32_t ret = ((PadReadStateFn)orig_addr)(handle, data);

    if (!s->ready || s->magic != PHONE_SHARED_MAGIC || !s->eboot_base)
        return ret;

    s->hook_calls = s->hook_calls + 1u;
    if (ret != 0 || !data || !data->connected)
        return ret;

    int32_t primary = s->primary_pad_handle;
    if (primary < 0 || (handle != primary && data->buttons != 0u)) {
        s->primary_pad_handle = handle;
        primary = handle;
    }
    if (handle != primary)
        return ret;

    uint32_t raw_buttons = data->buttons;
    uint32_t blk = s->pad_block_mask;
    uint32_t inj = s->pad_inject_mask;
    if (blk || inj)
        data->buttons = (raw_buttons & ~(blk & UINT32_C(0x7FFFFFFF))) | inj;

    if (__atomic_exchange_n(&s->in_tick, 1u, __ATOMIC_ACQ_REL) != 0u)
        return ret;

    if (!s->ui_alloc_tried && !s->ui_block_addr && s->fn_mmap) {
        s->ui_alloc_tried = 1u;
        void *p = ((MmapFn)s->fn_mmap)(0, CAVE_PAGE_SIZE, 3, 0x1002, -1, 0);
        if (p && p != (void *)(intptr_t)-1)
            s->ui_block_addr = (uint64_t)(uintptr_t)p;
    }
    if (!s->stream_alloc_tried && !s->stream_block_addr && s->fn_mmap) {
        s->stream_alloc_tried = 1u;
        void *p = ((MmapFn)s->fn_mmap)(0, CAVE_STREAM_SIZE, 3, 0x1002, -1, 0);
        if (p && p != (void *)(intptr_t)-1)
            s->stream_block_addr = (uint64_t)(uintptr_t)p;
    }

    uint64_t base = s->eboot_base;
    uint64_t now_us = s->fn_get_process_time ? ((GetProcessTimeFn)s->fn_get_process_time)() : (s->last_tick_us + 16667u);
    bool run_tick = true;
    if (s->last_tick_us && (now_us - s->last_tick_us) < 6000u)
        run_tick = false;
    else
        s->last_tick_us = now_us;

    if (run_tick) {
        bool in_game = (*(const volatile uint32_t *)(base + GTA6_RVA_GAME_STATE_FLAGS) == GTA6_GAME_STATE_FREE_ROAM);
        if (in_game) {
            snapshot_entities(s);
        } else {
            s->ped_ptr = 0u;
            s->ped_handle = 0u;
            s->veh_valid = 0u;
            s->veh_ptr = 0u;
            s->veh_handle = 0u;
        }

        uint32_t cseq = s->cmd_seq;
        if (cseq != s->applied_seq) {
            uint32_t flags = s->cmd.flags;
            uint8_t *tveh = (uint8_t *)s->cmd.veh_ptr;
            if (in_game && (flags & (CAVE_APPLY_XFORM | CAVE_APPLY_VEL | CAVE_APPLY_REPAIR)) &&
                ent_ok(s, s->cmd.veh_ptr, s->cmd.veh_handle)) {
                if (flags & CAVE_APPLY_XFORM) {
                    float pos[3];
                    read_pos(s, tveh, pos);
                    set_xform(s, tveh, s->cmd.xform, pos[0], pos[1], pos[2] + s->cmd.z_nudge);
                }
                if (flags & CAVE_APPLY_VEL)
                    set_vel(s, tveh, s->cmd.vel[0], s->cmd.vel[1], s->cmd.vel[2]);
                if (flags & CAVE_APPLY_REPAIR)
                    repair_parts(s, s->cmd.veh_handle);
            }
            if ((flags & CAVE_APPLY_CALL) && in_game && s->ped_ptr != 0u &&
                s->rpc.rva != 0u && s->rpc.rva < GTA6_IMAGE_SIZE) {
                typedef uint64_t (*RpcFn)(uint64_t, uint64_t, uint64_t, uint64_t,
                                          uint64_t, uint64_t, uint64_t, uint64_t);
                const uint64_t *a = s->rpc.args;
                s->rpc.ret = ((RpcFn)(base + s->rpc.rva))(
                    a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
            }
            s->applied_seq = cseq;
        }

        s->pad.buttons = raw_buttons;
        s->pad.lx = data->lx;
        s->pad.ly = data->ly;
        *(uint32_t *)&s->pad.rx = *(const uint32_t *)&data->rx;
        s->pad.connected = data->connected;
        s->now_us = now_us;
        s->in_gameplay = in_game ? 1u : 0u;
        s->frame_seq = s->frame_seq + 1u;
    }

    __atomic_store_n(&s->in_tick, 0u, __ATOMIC_RELEASE);
    return ret;
}

#include "cave_ui.h"

static __attribute__((noinline)) void hud_render(UiCtx *c, uintptr_t object);

__attribute__((section(".cave.ui"), used))
void OnAcquireHook(intptr_t object)
{
    PhoneShared *s = get_shared_ptr();
    uint64_t orig = s->orig_on_acquire;
    if (orig)
        ((OnAcquireFn)orig)(object);
    if (!s->ready || s->magic != PHONE_SHARED_MAGIC || !s->eboot_base)
        return;

    CaveUiBlock *u = (CaveUiBlock *)(uintptr_t)s->ui_block_addr;
    if (!u || !u->ready)
        return;
    u->acq_calls = u->acq_calls + 1u;
    if (!object) return;
    bool hud_target = (uint64_t)object == u->hud_target_obj;
    bool phone = (uint64_t)object == u->target_obj && !(hud_target && u->hide_all);
    if (!phone && !hud_target) {
        if (u->hide_all || (!u->hud_target_obj && !s->in_gameplay) ||
            (u->hud_target_obj && u->probe_generation == u->hud_candidates_seq)) return;
        unsigned i = 0;
        while (i < u->hud_candidates.count && i < HUD_MAX_MOVIES &&
               u->hud_candidates.movies[i].object != (uint64_t)object) ++i;
        if (i >= u->hud_candidates.count || i == HUD_MAX_MOVIES) return;
    }

    uint64_t desc = *(const uint64_t *)((const uint8_t *)object + 0xC0u);
    if (!desc)
        return;
    void *movie = *(void *const *)((const uint8_t *)desc + 0x18u);
    if (!movie)
        return;

    uint64_t base = s->eboot_base;
    UiCtx ctx = {s, u, movie, 0u};

    if (!phone) {
        // Two acquires must never populate the same intrusive value slots.
        if (__atomic_exchange_n(&u->hud_busy, 1u, __ATOMIC_ACQUIRE)) return;
        hud_render(&ctx, (uintptr_t)object);
        __atomic_store_n(&u->hud_busy, 0u, __ATOMIC_RELEASE);
        return;
    }

    if (u->phone_hidden) return;
    uint32_t gen = u->phone_gen;
    if (u->bound_gen != gen || u->bound_obj != (uint64_t)object || !u->root_ok) {
        u->bound_gen = gen;
        u->bound_obj = (uint64_t)object;
        u->root_ok = 0u;
        u->created_count = 0u;
        u->applied_seq = 0u;
        for (uint32_t i = 0; i < UI_VAL_TOTAL; ++i)
            ui_val_init(&u->vals[i], 0u, 0u);

        if (((UiCreateFn)(base + GTA6_RVA_UI_FIND_OBJECT))(movie, &u->vals[UI_VAL_ROOT], u->str[UI_STR_ROOT], 0, 0, 0) &&
            u->vals[UI_VAL_ROOT].value != 0u) {
            u->root_ok = 1u;
            uintptr_t robj = (uintptr_t)u->vals[UI_VAL_ROOT].value;

            if (ui_create_add(&ctx, robj, UI_STR_SHAPE, &u->vals[UI_VAL_SHAPE])) {
                ((UiMemberFn)(base + GTA6_RVA_UI_GET_MEMBER))(
                    movie, (uintptr_t)u->vals[UI_VAL_SHAPE].value, u->str[UI_STR_GRAPHICS],
                    &u->vals[UI_VAL_GFX], 0, 0);
            }
        }
    }

    if (!u->root_ok || !u->vals[UI_VAL_ROOT].value)
        return;

    uintptr_t root_obj = (uintptr_t)u->vals[UI_VAL_ROOT].value;
    uint32_t req = u->render_seq;
    uint32_t hide = u->hide_all;
    if (req == u->applied_seq && !hide)
        return;

    if (u->vals[UI_VAL_GFX].type != 0u && u->vals[UI_VAL_GFX].value != 0u) {
        ctx.obj = (uintptr_t)u->vals[UI_VAL_GFX].value;
        ui_inv_nums(&ctx, UI_STR_CLEAR, 0, 0);
        uint32_t cc = hide ? 0u : u->circle_count;
        if (cc > CAVE_UI_MAX_CIRCLES) cc = CAVE_UI_MAX_CIRCLES;
        for (uint32_t k = 0; k < cc; ++k) {
            ui_inv_nums(&ctx, UI_STR_BEGINFILL, u->circles[k].fill, 2);
            ui_inv_nums(&ctx, UI_STR_DRAWELLIPSE, u->circles[k].rect, 4);
            ui_inv_nums(&ctx, UI_STR_ENDFILL, 0, 0);
        }
        uint32_t pc = hide ? 0u : u->poly_count;
        if (pc > CAVE_UI_MAX_POLYS) pc = CAVE_UI_MAX_POLYS;
        for (uint32_t k = 0; k < pc; ++k) {
            uint32_t n = u->polys[k].pt_count;
            if (n < 3u) continue;
            if (n > CAVE_UI_MAX_POLY_PTS) n = CAVE_UI_MAX_POLY_PTS;
            ui_inv_nums(&ctx, UI_STR_BEGINFILL, u->polys[k].fill, 2);
            ui_inv_nums(&ctx, UI_STR_MOVETO, u->polys[k].pts[0], 2);
            for (uint32_t p = 1u; p < n; ++p)
                ui_inv_nums(&ctx, UI_STR_LINETO, u->polys[k].pts[p], 2);
            ui_inv_nums(&ctx, UI_STR_LINETO, u->polys[k].pts[0], 2);
            ui_inv_nums(&ctx, UI_STR_ENDFILL, 0, 0);
        }
    }
    if (hide && u->vals[UI_VAL_SHAPE].type != 0u && u->vals[UI_VAL_SHAPE].value != 0u)
        ui_invoke(&ctx, root_obj, UI_STR_REMOVECHILD, &u->vals[UI_VAL_SHAPE], 1);

    uint32_t cnt = hide ? 0u : u->slot_count;
    if (cnt > CAVE_UI_MAX_SLOTS)
        cnt = CAVE_UI_MAX_SLOTS;

    for (uint32_t i = 0; i < CAVE_UI_MAX_SLOTS; ++i) {
        CaveUiVal *fld = &u->vals[UI_VAL_FIELD0 + i];
        const CaveUiSlot *sl = &u->slots[i];
        if (i >= cnt || sl->visible == 0u) {
            if (fld->type != 0u && fld->value != 0u) {
                ctx.obj = (uintptr_t)fld->value;
                ui_set_val(&ctx, UI_STR_VISIBLE, 2u, 0u);
                if (hide)
                    ui_invoke(&ctx, root_obj, UI_STR_REMOVECHILD, fld, 1);
            }
            continue;
        }
        if (fld->type == 0u || fld->value == 0u) {
            if (!ui_create_add(&ctx, root_obj, UI_STR_TEXTFIELD, fld))
                continue;
            ctx.obj = (uintptr_t)fld->value;
            for (uint32_t ni = UI_STR_MULTILINE; ni <= UI_STR_TABENABLED; ++ni)
                ui_set_val(&ctx, ni, 2u, ni == UI_STR_MULTILINE ? 1u : 0u);
            u->created_count = u->created_count + 1u;
        }
        ctx.obj = (uintptr_t)fld->value;
        for (uint32_t p = 0; p < 7u; ++p) {
            union { double d; uint64_t u; } cvt;
            cvt.d = (double)sl->num[p];
            ui_set_val(&ctx, p, 5u, cvt.u);
        }
        const uint8_t *bflags = &sl->visible;
        for (uint32_t b = 0; b < 3u; ++b)
            ui_set_val(&ctx, UI_STR_VISIBLE + b, 2u, bflags[b] ? 1u : 0u);
        ui_set_val(&ctx, UI_STR_HTMLTEXT, 6u, (uint64_t)(uintptr_t)sl->html);
    }

    // addChild moves the existing Shape to the front. Restore it above
    // the stock grid on Home and above the opaque text canvas in Cheats.
    CaveUiVal *shape = &u->vals[UI_VAL_SHAPE];
    if (!hide && u->circle_count && shape->type && shape->value) {
        ctx.obj = (uintptr_t)shape->value;
        ui_set_val(&ctx, UI_STR_VISIBLE, 2u, 1u);
        ui_invoke(&ctx, root_obj, UI_STR_ADDCHILD, shape, 1);
    }

    u->applied_seq = req;
    u->render_count = u->render_count + 1u;
    // Shutdown stays latched so the HUD can hide even if the phone runs first.
    u->phone_hidden = hide;
}

// --- Script-thread hook for live Stream Effects (XO-safe, zero .rodata) ---

typedef struct {
    void *args;
    void *ret;
    uint32_t argc;
    uint8_t zero[0x34];
} NativeCallCtx;

typedef void (*NativeHandlerFn)(NativeCallCtx *ctx);
typedef void *(*ResolveGuidFn)(const uint64_t guid[2]);
typedef void (*GetGuidFn)(void *ent, uint64_t out_guid[2], int flags);
typedef struct { uint64_t a; uint64_t b; } PedVarRet;
typedef PedVarRet (*PedVarLookupFn)(uint64_t model_hash, int flags);
// 26445..26462 and 27c9b both zero a 64-byte stack argument at the call.
typedef struct { uint64_t words[8]; } PedVarOptions;
typedef void (*PedVarReqFn)(void *var_req, int zero, void *aux, PedVarOptions options);
typedef void (*PedVarRelFn)(void *var_req);
typedef void *(*PedCreateFn)(void *params);
typedef void (*PedPostCreateFn)(void *ped, int a, int b);
typedef void (*PedCleanupAFn)(void *obj, void **slot);
typedef void (*EntityDeleteRawFn)(void *ent);
typedef void (*HudToastFn)(void *mgr, void *msg);
typedef void (*SetEntFlagFn)(void *ent, uint32_t flag, int val);
typedef void (*VtblRelFn)(void *obj);

static __attribute__((noinline))
void cave_zero_u64(uint64_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
        p[i] = 0u;
}

static __attribute__((noinline))
void cave_zero_u8(uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
        p[i] = 0u;
}

static __attribute__((noinline))
void native_call(uint64_t base, uint64_t rva, uint64_t *args, uint32_t argc, uint64_t ret[4])
{
    uint64_t dummy[8];
    cave_zero_u64(dummy, 8u);
    cave_zero_u64(ret, 4u);

    NativeCallCtx ctx;
    cave_zero_u8((uint8_t *)&ctx, (uint32_t)sizeof(ctx));
    ctx.args = args ? (void *)args : (void *)dummy;
    ctx.ret = (void *)ret;
    ctx.argc = argc;
    ((NativeHandlerFn)(base + rva))(&ctx);
}

static __attribute__((noinline))
uint32_t native_bool_model(uint64_t base, uint64_t rva, uint64_t hash)
{
    uint64_t args[2];
    uint64_t ret[4];
    args[0] = hash;
    args[1] = 0u;
    native_call(base, rva, args, 2u, ret);
    return (uint32_t)(ret[0] & 1u);
}

static __attribute__((noinline))
uint32_t native_bool_guid(uint64_t base, uint64_t rva, const uint64_t guid[2])
{
    uint64_t args[2];
    uint64_t ret[4];
    args[0] = guid[0];
    args[1] = guid[1];
    native_call(base, rva, args, 2u, ret);
    return (uint32_t)(ret[0] & 1u);
}

static __attribute__((noinline))
uint32_t f32_bits(float v)
{
    union { float f; uint32_t u; } cvt;
    cvt.f = v;
    return cvt.u;
}

static __attribute__((noinline))
uint64_t pack_f32_pair(float a, float b)
{
    return (uint64_t)f32_bits(a) | ((uint64_t)f32_bits(b) << 32);
}

static __attribute__((noinline))
void *resolve_guid(uint64_t base, const uint64_t guid[2])
{
    if (!guid[0] && !guid[1])
        return 0;
    return ((ResolveGuidFn)(base + GTA6_RVA_RESOLVE_ENTITY_GUID))(guid);
}

static __attribute__((noinline))
void delete_temp_ped(PhoneShared *s, uint64_t guid[2])
{
    uint64_t base = s->eboot_base;
    void *ent = resolve_guid(base, guid);
    if (!ent || ent == *(void *volatile *)(base + GTA6_RVA_LOCAL_PLAYER_PED) ||
        !vma_r(s, (uintptr_t)ent, 0xA0u) ||
        ((uint8_t *)ent)[GTA6_ENT_TYPE_OFF] != GTA6_HANDLE_TYPE_PED) {
        guid[0] = 0u;
        guid[1] = 0u;
        return;
    }
    uint64_t local_guid[2];
    local_guid[0] = guid[0];
    local_guid[1] = guid[1];
    uint64_t arg0 = (uint64_t)(uintptr_t)local_guid;
    uint64_t ret[4];
    native_call(base, GTA6_NAT_DELETE_PED, &arg0, 1u, ret);

    void *still = resolve_guid(base, guid);
    if (still && still == ent && vma_r(s, (uint64_t)(uintptr_t)still, 0xA0u)) {
        uint8_t *cur_ped = *(uint8_t *volatile *)(base + GTA6_RVA_LOCAL_PLAYER_PED);
        if (*(const uint8_t *)((const uint8_t *)still + GTA6_ENT_TYPE_OFF) == GTA6_HANDLE_TYPE_PED &&
            still != (void *)cur_ped &&
            ((GetCompFn)(base + GTA6_RVA_PED_COMPONENT))(handle_of((const uint8_t *)still)) != 0) {
            ((EntityDeleteRawFn)(base + GTA6_RVA_ENTITY_DELETE_RAW))(still);
        }
    }
    guid[0] = 0u;
    guid[1] = 0u;
}

static __attribute__((noinline))
void *spawn_ped_model(PhoneShared *s, StreamIpcBlock *st, const uint8_t *player_ped,
                      uint32_t model_idx, uint64_t var0, uint32_t var1, float off, float height)
{
    uint64_t base = s->eboot_base;
    uint8_t *buf = st->ped_create_buf;
    cave_zero_u8(buf, 0x400u);

    // Copy 48-byte rotation basis (right, forward, up) from current player ped.
    for (uint32_t i = 0; i < 48u; ++i)
        buf[0x10u + i] = player_ped[GTA6_ENT_XFORM_OFF + i];

    float pos[3];
    read_pos(s, player_ped, pos);
    float fx = *(const float *)(player_ped + GTA6_ENT_XFORM_OFF + 0x10u);
    float fy = *(const float *)(player_ped + GTA6_ENT_XFORM_OFF + 0x14u);
    *(float *)(buf + 0x40u) = pos[0] + fx * off;
    *(float *)(buf + 0x44u) = pos[1] + fy * off;
    *(float *)(buf + 0x48u) = pos[2] + height;
    *(uint32_t *)(buf + 0x4Cu) = 0u;

    *(uint16_t *)(buf + 0x00u) = 1u;
    *(uint32_t *)(buf + 0x04u) = 7u;
    *(uint16_t *)(buf + 0x08u) = 6u;
    *(uint32_t *)(buf + 0x0Cu) = model_idx;
    *(uint32_t *)(buf + 0x54u) = (uint32_t)var0;
    *(uint32_t *)(buf + 0x58u) = (uint32_t)(var0 >> 32);
    *(uint32_t *)(buf + 0x5Cu) = var1;
    *(uint8_t *)(buf + 0x60u) = 0u;
    *(uint8_t *)(buf + 0x64u) = 1u;
    *(uint8_t *)(buf + 0x69u) = 1u;
    *(uint64_t *)(buf + 0x78u) = UINT64_C(0x0000000DFFFFFFFF);
    *(uint32_t *)(buf + 0xA4u) = 0x10u;
    *(uint32_t *)(buf + 0x10Cu) = 0x1FFFFu;
    *(uint64_t *)(buf + 0x128u) = UINT64_C(0xFFFFFFFF0001FFFF);
    *(volatile uint32_t *)(buf + 0x15Cu) = 0x1FFFFu;
    *(volatile uint32_t *)(buf + 0x160u) = 0u;
    *(volatile uint32_t *)(buf + 0x164u) = 0x1FFFFu;
    *(volatile uint32_t *)(buf + 0x168u) = 0xFFFFFFFFu;

    void *ped = ((PedCreateFn)(base + GTA6_RVA_PED_CREATE))(buf);
    if (ped)
        ((PedPostCreateFn)(base + GTA6_RVA_PED_POST_CREATE))(ped, 0, 0);

    void **slot_a = (void **)(buf + 0x130u);
    if (*slot_a)
        ((PedCleanupAFn)(base + GTA6_RVA_PED_CLEANUP_A))(*slot_a, slot_a);

    uint64_t obj_b = *(uint64_t *)(buf + 0x110u);
    if (obj_b >= UINT64_C(0x100001) && (obj_b >> 39) == 0u && vma_r(s, obj_b, 8u)) {
        void **vtbl = *(void ***)obj_b;
        if (vtbl && vma_r(s, (uint64_t)(uintptr_t)vtbl + 0x10u, 8u)) {
            VtblRelFn rel = (VtblRelFn)vtbl[2];
            if (rel)
                rel((void *)(uintptr_t)obj_b);
        }
    }
    return ped;
}

#include "cave_models.h"
static bool live_entity(PhoneShared *s, const uint8_t *ent, uint32_t type);
#include "cave_tags.h"
#include "cave_hud.h"
#include "cave_weather.h"
#include "cave_fall.h"
#include "cave_alerts.h"

static __attribute__((noinline))
void clear_guards(PhoneShared *s, StreamIpcBlock *st)
{
    tag_clear(st, GTA6_HANDLE_TYPE_PED, 0);
    if (st->guard_var.request[0]) {
        ((PedVarRelFn)(s->eboot_base + GTA6_RVA_PED_VAR_RELEASE))(st->guard_var.request);
        cave_zero_u64(st->guard_var.request, 2u);
    }
    st->guard_pending = 0u;
    st->guard_pending_midx = 0u;
    st->guard_pending_model = 0u;
    st->guard_deadline_us = 0u;
    uint32_t gc = st->guard_count;
    if (gc > STREAM_IPC_MAX_GUARDS) gc = STREAM_IPC_MAX_GUARDS;
    for (uint32_t gi = 0u; gi < gc; ++gi) {
        if (st->guard_guids[gi][0] | st->guard_guids[gi][1])
            delete_temp_ped(s, st->guard_guids[gi]);
        st->guard_blips[gi] = 0u;
    }
    st->guard_count = 0u;
}

static __attribute__((noinline))
void finish_pending_guard(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped, const uint64_t cur_guid[2])
{
    if (!st->guard_pending) return;
    uint64_t base = s->eboot_base;
    if (!st->guard_var.request[0] || st->script_us >= st->guard_deadline_us) {
        if (st->guard_var.request[0]) {
            ((PedVarRelFn)(base + GTA6_RVA_PED_VAR_RELEASE))(st->guard_var.request);
            cave_zero_u64(st->guard_var.request, 2u);
        }
        st->guard_pending = 0u;
        st->guard_pending_midx = 0u;
        st->guard_pending_model = 0u;
        st->guard_deadline_us = 0u;
        return;
    }
    uint64_t ret[4];
    native_call(base, GTA6_NAT_PED_VAR_READY, st->guard_var.request, 2u, ret);
    if ((ret[0] & 1u) == 0u) return;

    uint64_t var0 = st->guard_var.request[0];
    uint32_t var1 = (uint32_t)st->guard_var.request[1];
    uint32_t midx = st->guard_pending_midx;
    // Publish the free mailbox only after we have copied this guard's label.
    char donor[TAG_LABEL_CAP];
    for (unsigned i = 0; i < TAG_LABEL_CAP; ++i) donor[i] = st->pending_donor[i];
    __atomic_store_n(&st->guard_pending, 0u, __ATOMIC_RELEASE);
    st->guard_pending_midx = 0u;
    st->guard_pending_model = 0u;
    st->guard_deadline_us = 0u;

    if (st->guard_count >= STREAM_IPC_MAX_GUARDS) {
        uintptr_t oldest = (uintptr_t)resolve_guid(base, st->guard_guids[0]);
        if (oldest) tag_clear(st, GTA6_HANDLE_TYPE_PED, oldest);
        delete_temp_ped(s, st->guard_guids[0]);
        for (uint32_t gi = 1u; gi < STREAM_IPC_MAX_GUARDS; ++gi) {
            st->guard_guids[gi - 1u][0] = st->guard_guids[gi][0];
            st->guard_guids[gi - 1u][1] = st->guard_guids[gi][1];
            st->guard_blips[gi - 1u] = st->guard_blips[gi];
            for (unsigned j = 0; j < TAG_LABEL_CAP; ++j)
                st->guard_donors[gi - 1][j] = st->guard_donors[gi][j];
        }
        st->guard_count = STREAM_IPC_MAX_GUARDS - 1u;
    }
    float off = scalar(3 + (int)st->guard_count);
    void *gped = spawn_ped_model(s, st, ped, midx, var0, var1, off, 0.0f);
    ((PedVarRelFn)(base + GTA6_RVA_PED_VAR_RELEASE))(st->guard_var.request);
    cave_zero_u64(st->guard_var.request, 2u);
    if (!gped || !(cur_guid[0] | cur_guid[1])) return;

    uint64_t gguid[2] = {0u, 0u};
    ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(gped, gguid, 0);
    if (resolve_guid(base, gguid) != gped) {
        ((EntityDeleteRawFn)(base + GTA6_RVA_ENTITY_DELETE_RAW))(gped);
        return;
    }
    uint32_t slot = st->guard_count;
    st->guard_guids[slot][0] = gguid[0];
    st->guard_guids[slot][1] = gguid[1];
    st->guard_blips[slot] = 0u;
    uint64_t args[8];
    args[0] = cur_guid[0];
    args[1] = cur_guid[1];
    native_call(base, GTA6_NAT_GET_PED_GROUP, args, 2u, ret);
    if (ret[0] | ret[1]) {
        args[0] = gguid[0];
        args[1] = gguid[1];
        args[2] = ret[0];
        args[3] = ret[1];
        native_call(base, GTA6_NAT_SET_GROUP_MEMBER, args, 4u, ret);
    }
    cave_zero_u64(args, 8u);
    args[0] = GTA6_BLIP_STYLE_ALLY;
    args[1] = gguid[0];
    args[2] = gguid[1];
    args[3] = GTA6_BLIP_STYLE_ALLY;
    native_call(base, GTA6_NAT_ADD_ENTITY_BLIP, args, 8u, ret);
    st->guard_blips[slot] = (uint32_t)ret[0];
    for (unsigned i = 0; i < TAG_LABEL_CAP; ++i)
        st->guard_donors[slot][i] = donor[i];
    if (!st->guard_suppress_tag)
        tag_register(s, st, gped, gguid, GTA6_HANDLE_TYPE_PED, st->guard_donors[slot]);
    st->guard_count = slot + 1u;
    ++st->guard_revision;
}

#include "cave_powers.h"
#include "cave_teleports.h"

static __attribute__((noinline))
void script_exec_cmd(PhoneShared *s, StreamIpcBlock *st, const uint8_t *ped, const uint64_t cur_guid[2], bool safe)
{
    uint64_t base = s->eboot_base;
    uint32_t op = st->cmd_op;
    uint64_t a0 = st->cmd_arg0;
    uint64_t a1 = st->cmd_arg1;
    uint32_t ok = 0u;
    uint64_t args[8];
    uint64_t ret[4];

    if (op == STREAM_CMD_SET_WEATHER) {
        weather_set(base, st, (uint32_t)a0, a1);
        ok = 1u;
    } else if (op >= STREAM_CMD_PREPARE_DOG && op <= STREAM_CMD_RELEASE_DOG) {
        ok = model_command(s, st, ped, cur_guid, safe);
    } else if (op == STREAM_CMD_PAINT_VEH) {
        st->dbg[DBG_PAINT] = 0x10000u | (!a0 ? 1u : 0u) | (!(cur_guid[0] | cur_guid[1]) ? 2u : 0u);
        if (a0 != 0u && (cur_guid[0] | cur_guid[1]) != 0u) {
            uint64_t vguid[2];
            vguid[0] = 0u;
            vguid[1] = 0u;
            args[0] = cur_guid[0];
            args[1] = cur_guid[1];
            args[2] = 0u;
            native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3u, ret);
            vguid[0] = ret[0];
            vguid[1] = ret[1];
            if (!(vguid[0] | vguid[1])) {
                native_call(base, GTA6_NAT_GET_LAST_VEHICLE, 0, 0u, ret);
                vguid[0] = ret[0];
                vguid[1] = ret[1];
            }
            if (vguid[0] | vguid[1]) {
                args[0] = vguid[0];
                args[1] = vguid[1];
                args[2] = (uint32_t)a0;
                native_call(base, GTA6_NAT_SET_VEH_PAINT, args, 3u, ret);
                st->dbg[DBG_PAINT] |= 8u | ((uint32_t)(ret[0] & 0xffu) << 8);
                ok = 1u;
            } else st->dbg[DBG_PAINT] |= 4u;
        }
    } else if (op == STREAM_CMD_DESPAWN_VEH) {
        ok = despawn_vehicle(s, st, ped, cur_guid, a0);
    } else if (op == STREAM_CMD_SUPER_JUMP) {
        legacy_jump(s, st, ped, a0, a1 != 0);
        ok = 1;
    } else if (op == STREAM_CMD_SPAWN_GUARD) {
        // arg0 = model_idx for current player clone; request live variation before spawning.
        uint32_t midx = (uint32_t)a0;
        if (midx != 0u && ped && (cur_guid[0] | cur_guid[1]) != 0u &&
            st->player_model != 0u && !st->guard_pending) {
            PedVarRet vr = ((PedVarLookupFn)(base + GTA6_RVA_PED_VAR_LOOKUP))(st->player_model, 0);
            if ((uint32_t)vr.a != 0u) {
                st->guard_var.request[0] = vr.a;
                st->guard_var.request[1] = (uint32_t)vr.b;
                cave_zero_u8(st->guard_var.aux, (uint32_t)sizeof(st->guard_var.aux));
                PedVarOptions options;
                cave_zero_u64(options.words, 8u);
                ((PedVarReqFn)(base + GTA6_RVA_PED_VAR_REQUEST))(st->guard_var.request, 0, st->guard_var.aux, options);
                st->guard_pending_midx = midx;
                st->guard_pending_model = st->player_model;
                st->guard_deadline_us = st->script_us + UINT64_C(5000000);
                st->guard_suppress_tag = a1 != 0 || !st->nametags_enabled;
                st->guard_pending = 1u;
                ok = 1u;
            }
        }
    } else if (op == STREAM_CMD_DESPAWN_GUARDS) {
        clear_guards(s, st);
        ok = 1u;
    } else if (op == STREAM_CMD_SET_WANTED) {
        ok = wanted_command(s, st, ped, cur_guid, a0, a1);
    } else if (op == STREAM_CMD_SET_TIME) {
        if (a1 == 2u) {
            st->time_freeze_on = 0u;
            ok = 1u;
        } else {
            uint32_t hr = (uint32_t)(a0 & 0xFFu);
            uint32_t mn = (uint32_t)((a0 >> 8) & 0xFFu);
            if (hr > 23u) hr = hr % 24u;
            if (mn > 59u) mn = mn % 60u;
            st->time_freeze_hour = hr;
            st->time_freeze_min = mn;
            st->time_freeze_on = (a1 == 1u) ? 1u : 0u;
            args[0] = hr;
            args[1] = mn;
            args[2] = 0u;
            args[3] = 0u;
            native_call(base, GTA6_NAT_SET_CLOCK_TIME, args, 4u, ret);
            ok = 1u;
        }
    } else if (op == STREAM_CMD_NO_RAGDOLL) {
        if (cur_guid[0] | cur_guid[1]) {
            st->no_ragdoll_deadline_us = legacy_deadline(st->script_us, a0);
            legacy_ragdoll(base, st, cur_guid, a0 != 0);
            ok = 1u;
        }
    } else if (op == STREAM_CMD_RAINBOW_CAR) {
        legacy_rainbow(st, a0);
        ok = 1u;
    } else if (op == STREAM_CMD_VEH_IMPULSE) {
        if (cur_guid[0] | cur_guid[1]) {
            args[0] = cur_guid[0];
            args[1] = cur_guid[1];
            args[2] = 0u;
            native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3u, ret);
            if (ret[0] | ret[1]) {
                uint64_t vguid[2];
                vguid[0] = ret[0];
                vguid[1] = ret[1];
                uint8_t *vent = (uint8_t *)resolve_guid(base, vguid);
                if (vent && vma_r(s, (uint64_t)(uintptr_t)vent, 0xA0u)) {
                    float mag = *(const volatile float *)&st->power_f0;
                    args[0] = vguid[0];
                    args[1] = vguid[1];
                    native_call(base, GTA6_NAT_ACTIVATE_PHYSICS, args, 2u, ret);
                    args[2] = 0u;
                    native_call(base, GTA6_NAT_GET_ENT_VELOCITY, args, 3u, ret);
                    const float *vf = (const float *)ret;
                    float vx = vf[0], vy = vf[1], vz = vf[2];
                    if (a0 == 0u) {
                        float fx = *(const float *)(vent + GTA6_ENT_XFORM_OFF + 0x10u);
                        float fy = *(const float *)(vent + GTA6_ENT_XFORM_OFF + 0x14u);
                        float fz = *(const float *)(vent + GTA6_ENT_XFORM_OFF + 0x18u);
                        vx = fx * mag;
                        vy = fy * mag;
                        vz = fz * mag;
                    } else {
                        vz = mag;
                    }
                    args[0] = vguid[0];
                    args[1] = vguid[1];
                    args[2] = pack_f32_pair(vx, vy);
                    args[3] = (uint64_t)f32_bits(vz);
                    native_call(base, GTA6_NAT_SET_ENT_VELOCITY, args, 4u, ret);
                    ok = 1u;
                }
            }
        }
    } else if (op == STREAM_CMD_LAUNCH_TRAFFIC) {
        if (ped) {
            float ppos[3];
            read_pos(s, ped, ppos);
            float r2max = *(const volatile float *)&st->c_scan_r2;
            float vz = *(const volatile float *)&st->power_f0;
            uint64_t pool = *(const volatile uint64_t *)(base + GTA6_RVA_VEHICLE_POOL_PTR);
            if (pool && vma_r(s, pool, 0x30u)) {
                uint64_t pbase = *(const uint64_t *)(uintptr_t)(pool + GTA6_POOL_BASE_OFF);
                uint32_t stride = *(const uint32_t *)(uintptr_t)(pool + GTA6_POOL_STRIDE_OFF);
                uint32_t cap = *(const uint32_t *)(uintptr_t)(pool + GTA6_POOL_CAP_OFF);
                uint64_t flags = *(const uint64_t *)(uintptr_t)(pool + GTA6_POOL_FLAGS_OFF);
                uint64_t lveh = s->veh_valid ? s->veh_ptr : 0u;
                if (cap > 256u) cap = 256u;
                if (pbase && flags && stride >= 0x100u && stride <= 0x8000u &&
                    vma_r(s, flags, (uint64_t)cap)) {
                    uint32_t launched = 0u;
                    for (uint32_t i = 0u; i < cap && launched < 8u; ++i) {
                        uint8_t fl = *(const uint8_t *)(uintptr_t)(flags + i);
                        if ((fl & 0x80u) != 0u) continue;
                        uint64_t vptr = pbase + (uint64_t)i * (uint64_t)stride;
                        if (vptr == lveh || vptr == st->last_veh_ptr) continue;
                        if (!vma_r(s, vptr, 0x100u)) continue;
                        uint8_t *ent = (uint8_t *)(uintptr_t)vptr;
                        if (ent[GTA6_ENT_TYPE_OFF] != GTA6_HANDLE_TYPE_VEHICLE) continue;
                        uint32_t pop = (*(const uint32_t *)(ent + GTA6_ENT_POP_FLAGS_OFF) >> 18) & 0xFu;
                        if (pop >= 6u) continue;
                        float vpos[3];
                        read_pos(s, ent, vpos);
                        float dx = vpos[0] - ppos[0], dy = vpos[1] - ppos[1];
                        if (dx * dx + dy * dy > r2max) continue;
                        uint64_t vguid[2];
                        vguid[0] = 0u;
                        vguid[1] = 0u;
                        ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(ent, vguid, 0);
                        if (!(vguid[0] | vguid[1])) continue;
                        args[0] = vguid[0];
                        args[1] = vguid[1];
                        native_call(base, GTA6_NAT_ACTIVATE_PHYSICS, args, 2u, ret);
                        args[2] = pack_f32_pair(*(const volatile float *)&st->c_zero,
                                                *(const volatile float *)&st->c_zero);
                        args[3] = (uint64_t)f32_bits(vz);
                        native_call(base, GTA6_NAT_SET_ENT_VELOCITY, args, 4u, ret);
                        ++launched;
                    }
                    ok = (launched > 0u) ? 1u : 0u;
                }
            }
        }
    } else if (op == STREAM_CMD_TELEPORT) {
        if (ped && (cur_guid[0] | cur_guid[1]) && !st->wp_active) {
            if (a0 == 1u) {
                float x, y;
                if (map_waypoint(s, &x, &y)) ok = waypoint_start(s, st, x, y);
            } else if (a0 == 0u) {
                read_pos(s, ped, st->drop_home);
                float z = st->drop_home[2] + *(const volatile float *)&st->power_f0;
                st->drop_until = st->script_us + 60000000u;
                st->drop_airborne = 0;
                st->drop_top = z;
                st->drop_started = st->script_us;
                temporary_no_fall(base, st, ped, true);
                cave_zero_u64(args, 8);
                args[0] = cur_guid[0];
                args[1] = cur_guid[1];
                args[2] = pack_f32_pair(st->drop_home[0], st->drop_home[1]);
                args[3] = f32_bits(z);
                native_call(base, GTA6_NAT_SET_ENT_COORDS, args, 8, ret);
                ok = 1;
            }
        }
    }

    st->cmd_ok = ok;
}

static __attribute__((noinline))
void script_scan_vehicles(PhoneShared *s, StreamIpcBlock *st, const float ppos[3],
                          uint64_t local_veh_ptr, uint64_t last_veh_ptr)
{
    uint64_t base = s->eboot_base;
    uint64_t pool_ptr = *(const uint64_t *)(base + GTA6_RVA_VEHICLE_POOL_PTR);
    if (!pool_ptr || !vma_r(s, pool_ptr, 0x30u)) {
        st->veh_count = 0u;
        return;
    }
    uint64_t arr = *(const uint64_t *)(pool_ptr + GTA6_POOL_BASE_OFF);
    uint32_t stride = *(const uint32_t *)(pool_ptr + GTA6_POOL_STRIDE_OFF);
    uint32_t cap = *(const uint32_t *)(pool_ptr + GTA6_POOL_CAP_OFF);
    uint64_t flags_va = *(const uint64_t *)(pool_ptr + GTA6_POOL_FLAGS_OFF);
    if (!arr || !flags_va || stride < 0x100u || stride > 0x4000u || cap == 0u || cap > 4096u) {
        st->veh_count = 0u;
        return;
    }
    if (!vma_r(s, flags_va, (uint64_t)cap * 4u)) {
        st->veh_count = 0u;
        return;
    }

    const uint32_t *flags = (const uint32_t *)(uintptr_t)flags_va;
    float max_r2 = *(const volatile float *)&st->c_scan_r2;
    // A trigger uses the latest snapshot. Fill spare slots with candidates up to
    // 80 m from a center 15 m ahead, without displacing the usual nearby cars.
    float outer_r2 = st->want_scan ? scalar(95 * 95 + 4 * 4) : max_r2;
    uint32_t outer[STREAM_IPC_MAX_VEHS], outer_n = 0u, out_n = 0u;
    uint32_t moving = st->motion_ttl ? st->motion_count : 0u;
    if (moving > STREAM_IPC_MAX_MOTIONS) moving = STREAM_IPC_MAX_MOTIONS;

    for (uint32_t scan = 0; scan < cap + outer_n && out_n < STREAM_IPC_MAX_VEHS; ++scan) {
        uint32_t i = scan < cap ? scan : outer[scan - cap];
        if (((~flags[i]) & 0x1FFFFu) != 0u)
            continue;
        uint64_t vptr = arr + (uint64_t)i * (uint64_t)stride;
        if (!vma_r(s, vptr, 0xF0u))
            continue;
        const uint8_t *ent = (const uint8_t *)(uintptr_t)vptr;
        if (ent[GTA6_ENT_TYPE_OFF] != GTA6_HANDLE_TYPE_VEHICLE)
            continue;
        uint32_t vh = handle_of(ent);
        if (!vh || (vh & 0x1FFFFu) == 0x1FFFFu)
            continue;

        float vpos[3];
        read_pos(s, ent, vpos);
        float dx = vpos[0] - ppos[0];
        float dy = vpos[1] - ppos[1];
        float dz = vpos[2] - ppos[2];
        uint64_t id = ((uint64_t)vh << 32) | (vptr & UINT64_C(0xFFFFFFFF));
        float r2 = dx * dx + dy * dy + dz * dz;
        if (r2 > max_r2) {
            if (moving) {
                // Follow captured cars until the scene's own tether releases them.
                uint32_t j = 0;
                while (j < moving && st->motions[j].id != id) ++j;
                if (j == moving) continue;
            } else if (scan < cap) {
                if (r2 <= outer_r2 && outer_n < STREAM_IPC_MAX_VEHS) outer[outer_n++] = i;
                continue;
            }
        }

        uint64_t guid[2];
        guid[0] = 0u;
        guid[1] = 0u;
        ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))((void *)(uintptr_t)vptr, guid, 0);
        if (!(guid[0] | guid[1]))
            continue;

        uint32_t in_air = native_bool_guid(base, GTA6_NAT_IS_ENT_IN_AIR, guid);
        uint64_t vargs[3];
        uint64_t vret[4];
        vargs[0] = guid[0];
        vargs[1] = guid[1];
        vargs[2] = 0u;
        native_call(base, GTA6_NAT_GET_ENT_VELOCITY, vargs, 3u, vret);
        const float *vf = (const float *)vret;
        float sp2 = vf[0] * vf[0] + vf[1] * vf[1] + vf[2] * vf[2];
        float speed = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(sp2)));

        uint32_t pop = (*(const uint32_t *)(ent + GTA6_ENT_POP_FLAGS_OFF) >> 18) & 0xFu;

        StreamVehSnap *dst = &st->vehs[out_n++];
        dst->id = id;
        dst->ptr = vptr;
        dst->guid[0] = guid[0];
        dst->guid[1] = guid[1];
        dst->pos[0] = vpos[0];
        dst->pos[1] = vpos[1];
        dst->pos[2] = vpos[2];
        dst->speed = speed;
        dst->grounded = in_air ? 0u : 1u;
        dst->occupied_by_player = (vptr == local_veh_ptr) ? 1u : 0u;
        dst->last_vehicle = (vptr == last_veh_ptr) ? 1u : 0u;
        dst->protected_vehicle = (pop >= 6u) ? 1u : 0u;
        dst->passengers = 0u;
    }
    st->veh_count = out_n;
}

#include "cave_props.h"

static __attribute__((noinline)) void script_tick(PhoneShared *s)
{
    if (!s->ready || s->magic != PHONE_SHARED_MAGIC || !s->eboot_base || !s->script_hook_active)
        return;

    StreamIpcBlock *st = (StreamIpcBlock *)(uintptr_t)s->stream_block_addr;
    if (!st || !st->ready || st->magic != STREAM_IPC_MAGIC || st->version != STREAM_IPC_VERSION)
        return;

    // Only execute RAGE native handlers when the current thread has a live scrThread TLS slot.
    uint64_t tls = 0u;
    __asm__("movq %%fs:0, %0" : "=r"(tls));
    if (tls < UINT64_C(0x10000) || (tls & 7u) != 0u || !vma_r(s, tls - 0x180u, 8u))
        return;
    if (*(const uint64_t *)(uintptr_t)(tls - 0x180u) == 0u)
        return;

    if (__atomic_exchange_n(&s->script_busy, 1u, __ATOMIC_ACQ_REL) != 0u)
        return;

    uint64_t base = s->eboot_base;
    uint32_t ticks = st->script_ticks + 1u;
    st->script_ticks = ticks;
    uint32_t stop = __atomic_load_n(&st->clear_seq, __ATOMIC_ACQUIRE);
    bool clearing = stop != st->clear_ack;
    st->script_us = s->fn_get_process_time ? ((GetProcessTimeFn)s->fn_get_process_time)()
                                           : st->script_us + 16667u;

    weather_tick(base, st);
    if (clearing) st->toast_ack = st->toast_seq;
    if (clearing) {
        stop_power(s, st, SP_PED_GOD_MODE);
        clear_guards(s, st);
        // If the daemon lost gameplay before it could queue a restore (for
        // example on pause), the script can still recover the same two GUIDs.
        if (st->dog_swapped) st->return_pending = 3;
        else if (st->dog_state) release_dog(s, st);
    }
    bool in_game = (*(const volatile uint32_t *)(base + GTA6_RVA_GAME_STATE_FLAGS) == GTA6_GAME_STATE_FREE_ROAM);
    uint8_t *ped = in_game ? *(uint8_t *volatile *)(base + GTA6_RVA_LOCAL_PLAYER_PED) : 0;
    if (!in_game || !ped || !vma_r(s, (uint64_t)(uintptr_t)ped, 0xA0u)) {
        alert_tick(s, &st->alert, true);
        teleport_tick(s, st, 0, 0, false);
        bool drained = prop_tick(s, st, 0, 0, false, true);
        if (clearing || st->in_gameplay) {
            if (st->dog_swapped) st->return_pending = 3;
            else if (st->dog_state) release_dog(s, st);
            tag_clear(st, 0, 0);
            clear_legacy(s, st);
            power_tick(s, st, 0, 0, false, false, 0, true);
            st->cmd_ok = 0;
            st->cmd_ack = st->cmd_seq;
            if (drained) __atomic_store_n(&st->clear_ack, stop, __ATOMIC_RELEASE);
        } else {
            banner_tick(st, true);
        }
        st->snap_seq = st->snap_seq + 1u;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        st->in_gameplay = 0u;
        st->wp_map_active = 0;
        st->wp_map_x = st->wp_map_y = 0;
        st->player_ped_ptr = 0u;
        st->veh_count = 0u;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        st->snap_seq = st->snap_seq + 1u;
        __atomic_store_n(&s->script_busy, 0u, __ATOMIC_RELEASE);
        return;
    }

    uint64_t ret[4];
    // Take the GUID from the ped the game is actually controlling. On hardware PLAYER_PED_ID (6C7C390) can name
    // the other story protagonist, which the game parks out of sight: on 2026-12-19 it resolved to the pool
    // neighbour 200 m overhead while LOCAL_PLAYER_PED was the character on screen. Every owner check, the
    // on-foot and in-water probes and the vehicle lookup then described the wrong ped.
    uint64_t pguid[2];
    pguid[0] = pguid[1] = 0u;
    ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(ped, pguid, 0);
    if (resolve_guid(base, pguid) != ped)
        pguid[0] = pguid[1] = 0u;
    native_call(base, GTA6_NAT_PLAYER_PED_ID, 0, 0u, ret);
    bool split_story_ped = ret[0] != pguid[0] || ret[1] != pguid[1];

    uint64_t cur_model = 0u;
    uint64_t mi = *(const uint64_t *)(ped + GTA6_ENT_MODEL_INFO_OFF);
    if (mi && vma_r(s, mi + GTA6_MODEL_INFO_HASH_OFF, 8u))
        cur_model = *(const uint64_t *)(uintptr_t)(mi + GTA6_MODEL_INFO_HASH_OFF);

    uint32_t in_water = (pguid[0] | pguid[1]) ? native_bool_guid(base, GTA6_NAT_IS_ENT_IN_WATER, pguid) : 0u;

    uint32_t on_foot = (s->veh_valid == 0u) ? 1u : 0u;
    if (on_foot && (pguid[0] | pguid[1])) {
        uint64_t vargs[3];
        vargs[0] = pguid[0];
        vargs[1] = pguid[1];
        vargs[2] = 0u;
        native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, vargs, 3u, ret);
        if (ret[0] | ret[1])
            on_foot = 0u;
    }

    uint64_t last_veh_ptr = 0u;
    native_call(base, GTA6_NAT_GET_LAST_VEHICLE, 0, 0u, ret);
    if (ret[0] | ret[1]) {
        uint64_t lv[2];
        lv[0] = ret[0];
        lv[1] = ret[1];
        last_veh_ptr = (uint64_t)(uintptr_t)resolve_guid(base, lv);
    }

    float ppos[3];
    read_pos(s, ped, ppos);

    if ((st->legacy_owner[0] | st->legacy_owner[1]) && !same_owner(pguid, st->legacy_owner)) {
        if (st->guard_pending) clear_guards(s, st);
        clearing = true;
    }
    if (clearing) {
        if (same_owner(pguid, st->legacy_owner)) waypoint_tick(s, st, ped, true);
        tag_clear(st, 0, 0);
        clear_legacy(s, st);
    }
    st->legacy_owner[0] = pguid[0];
    st->legacy_owner[1] = pguid[1];

    // Never restore across a session boundary by model alone. The original
    // and controlled GUIDs must both resolve in this exact game instance.
    observe_actor(s, st, ped, pguid, on_foot && !in_water);
    // 1. Advance async dog model + variation preparation state machine.
    if (st->dog_state == STREAM_DOG_WAIT_MODEL && st->dog_model_hash != 0u) {
        if (native_bool_model(base, GTA6_NAT_HAS_MODEL_LOADED, st->dog_model_hash)) {
            PedVarRet vr = ((PedVarLookupFn)(base + GTA6_RVA_PED_VAR_LOOKUP))(st->dog_model_hash, 0);
            st->dog_var_req[0] = vr.a;
            st->dog_var_req[1] = (uint32_t)vr.b;
            if (vr.a != 0u) {
                cave_zero_u8(st->dog_var_aux, 32u);
                PedVarOptions options;
                cave_zero_u64(options.words, 8);
                ((PedVarReqFn)(base + GTA6_RVA_PED_VAR_REQUEST))(st->dog_var_req, 0, st->dog_var_aux, options);
                st->dog_state = STREAM_DOG_WAIT_VAR;
            }
        }
    } else if (st->dog_state == STREAM_DOG_WAIT_VAR && st->dog_var_req[0] != 0u) {
        uint64_t vargs[2];
        vargs[0] = st->dog_var_req[0];
        vargs[1] = (uint32_t)st->dog_var_req[1];
        native_call(base, GTA6_NAT_PED_VAR_READY, vargs, 2u, ret);
        if ((ret[0] & 1u) != 0u) {
            st->dog_loaded = 1u;
            st->dog_state = STREAM_DOG_READY;
        }
    }

    if (!clearing && st->guard_pending)
        finish_pending_guard(s, st, ped, pguid);

    // 2. Execute one-shot script command if queued.
    uint32_t cseq = st->cmd_seq;
    if (cseq != st->cmd_ack) {
        st->player_model = cur_model;
        if (!clearing || st->cmd_op == STREAM_CMD_RESTORE_ORIG ||
            st->cmd_op == STREAM_CMD_RELEASE_DOG || st->cmd_op == STREAM_CMD_DESPAWN_GUARDS ||
            (st->cmd_op == STREAM_CMD_SET_WEATHER && !st->cmd_arg1))
            script_exec_cmd(s, st, ped, pguid, on_foot && !in_water);
        else st->cmd_ok = 0;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        st->cmd_ack = cseq;
    }

    if (!clearing) {
        tags_tick(s, st);
        banner_tick(st, false);
    }
    power_tick(s, st, ped, ppos, on_foot, in_water, cur_model, clearing);
    bool safe = !clearing && on_foot && !in_water && !st->dog_state && !st->dog_swapped &&
                (cur_model == GTA6_STORY_MODEL_A || cur_model == GTA6_STORY_MODEL_B);
    st->dbg[DBG_TICK] = (clearing ? 1u : 0u) | (on_foot ? 2u : 0u) | (in_water ? 4u : 0u) |
                        (st->dog_state ? 8u : 0u) | (st->dog_swapped ? 16u : 0u) |
                        ((cur_model == GTA6_STORY_MODEL_A || cur_model == GTA6_STORY_MODEL_B) ? 32u : 0u) |
                        (resolve_guid(base, pguid) == ped ? 64u : 0u) | ((pguid[0] | pguid[1]) ? 128u : 0u) |
                        (safe ? 256u : 0u) | (split_story_ped ? 512u : 0u);
    uint32_t toast = __atomic_load_n(&st->toast_seq, __ATOMIC_ACQUIRE);
    if (toast != st->toast_ack) {
        if (!clearing) hud_banner(s, BANNER_HELP, st->toast_text, st->toast_sec);
        __atomic_store_n(&st->toast_ack, toast, __ATOMIC_RELEASE);
    }
    alert_tick(s, &st->alert, clearing);
    teleport_tick(s, st, ped, ppos, safe);
    bool drained = prop_tick(s, st, ped, ppos, safe, clearing);
    if (clearing && drained) __atomic_store_n(&st->clear_ack, stop, __ATOMIC_RELEASE);

    // 3. Apply per-frame traffic motions (auto-expiring via motion_ttl).
    if (st->motion_ttl > 0u) {
        st->motion_ttl = st->motion_ttl - 1u;
        uint32_t mc = st->motion_count;
        if (mc > STREAM_IPC_MAX_MOTIONS)
            mc = STREAM_IPC_MAX_MOTIONS;
        for (uint32_t i = 0; i < mc; ++i) {
            const StreamMotionItem *m = &st->motions[i];
            if (!m->id || !(m->guid[0] | m->guid[1]))
                continue;
            if (!resolve_guid(base, m->guid))
                continue;
            uint64_t margs[4];
            margs[0] = m->guid[0];
            margs[1] = m->guid[1];
            native_call(base, GTA6_NAT_ACTIVATE_PHYSICS, margs, 2u, ret);
            margs[2] = pack_f32_pair(m->vx, m->vy);
            margs[3] = (uint64_t)f32_bits(m->vz);
            native_call(base, GTA6_NAT_SET_ENT_VELOCITY, margs, 4u, ret);
        }
    }

    // 4. Draw transient scene lights (auto-expiring via light_ttl).
    if (st->light_ttl > 0u) {
        st->light_ttl = st->light_ttl - 1u;
        uint32_t lc = st->light_count;
        if (lc > STREAM_IPC_MAX_LIGHTS)
            lc = STREAM_IPC_MAX_LIGHTS;
        uint32_t inten_bits = f32_bits(*(const volatile float *)&st->c_light_intensity);
        for (uint32_t i = 0; i < lc; ++i) {
            const StreamLightItem *lt = &st->lights[i];
            uint64_t largs[7];
            largs[0] = pack_f32_pair(lt->x, lt->y);
            largs[1] = (uint64_t)f32_bits(lt->z);
            largs[2] = (lt->rgb >> 16) & 0xFFu;
            largs[3] = (lt->rgb >> 8) & 0xFFu;
            largs[4] = lt->rgb & 0xFFu;
            largs[5] = (uint64_t)f32_bits(lt->radius);
            largs[6] = (uint64_t)inten_bits;
            native_call(base, GTA6_NAT_DRAW_LIGHT, largs, 7u, ret);
        }
        if (st->scene_fx_kind == 1u && (ticks % 12u) == 0u) {
            const float *fwd = (const float *)(ped + GTA6_ENT_XFORM_OFF + 0x10u);
            float dist = scalar(14 + (int)(st->script_us % 9u));
            float side = scalar((int)((st->script_us >> 8) % 11u) - 5);
            float impact[3] = {
                ppos[0] + dist * fwd[0] - side * fwd[1],
                ppos[1] + dist * fwd[1] + side * fwd[0],
                ppos[2] + scalar(3 + (int)((st->script_us >> 16) % 5u))
            };
            burst_fx(base, impact, 5u, 0x3f800000u, 1u, 0u);
        }
    }

    // 4b. Legacy powers use the process clock regardless of script tick rate.
    legacy_tick(s, st, ped, pguid, on_foot != 0);
    if (st->time_freeze_on && (ticks % 30u) == 0u) {
        uint64_t targs[4];
        targs[0] = st->time_freeze_hour;
        targs[1] = st->time_freeze_min;
        targs[2] = 0u;
        targs[3] = 0u;
        native_call(base, GTA6_NAT_SET_CLOCK_TIME, targs, 4u, ret);
    }

    // 5. Publish consistent player + nearby vehicle snapshot via seqlock.
    uint32_t orig_alive = (resolve_guid(base, st->orig_guid) != 0) ? 1u : 0u;
    st->snap_seq = st->snap_seq + 1u;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    st->in_gameplay = 1u;
    st->player_ped_ptr = (uint64_t)(uintptr_t)ped;
    st->player_guid[0] = pguid[0];
    st->player_guid[1] = pguid[1];
    st->player_model = cur_model;
    st->player_on_foot = on_foot;
    st->player_dry = in_water ? 0u : 1u;
    st->player_pos[0] = ppos[0];
    st->player_pos[1] = ppos[1];
    st->player_pos[2] = ppos[2];
    st->player_fwd[0] = *(const float *)(ped + GTA6_ENT_XFORM_OFF + 0x10u);
    st->player_fwd[1] = *(const float *)(ped + GTA6_ENT_XFORM_OFF + 0x14u);
    st->player_fwd[2] = *(const float *)(ped + GTA6_ENT_XFORM_OFF + 0x18u);
    st->last_veh_ptr = last_veh_ptr;
    st->orig_alive = orig_alive;
    publish_map_waypoint(s, st);

    bool gravity = st->powers[SP_FORCEFIELD].deadline_us || st->powers[SP_BLACK_HOLE].deadline_us ||
                   st->powers[SP_NO_GRAVITY_NEARBY].deadline_us;
    if ((gravity && (ticks & 3u) == 0u) ||
        (st->want_scan != 0u && (st->motion_ttl > 0u || (ticks & 3u) == 0u))) {
        script_scan_vehicles(s, st, ppos, s->veh_valid ? s->veh_ptr : 0u, last_veh_ptr);
        if (gravity) traffic_power(s, st, ppos, st->player_fwd);
    } else if (!gravity && st->want_scan == 0u) {
        st->veh_count = 0u;
    }

    __atomic_thread_fence(__ATOMIC_RELEASE);
    st->snap_seq = st->snap_seq + 1u;
    __atomic_store_n(&s->script_busy, 0u, __ATOMIC_RELEASE);
}

// Both a direct call and the far tail-jump stub arrive with the game's
// original argument. Always run the displaced lock, even on early exits.
__attribute__((section(".cave.script"), used))
void ScriptTickHook(void *singleton)
{
    PhoneShared *s = get_shared_ptr();
    LockFn lock = (LockFn)(s->eboot_base + GTA6_RVA_PHYSICS_LOCK);
    script_tick(s);
    lock(singleton);
}
