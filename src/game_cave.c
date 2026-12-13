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

typedef bool (*UiMemberFn)(void *movie, uintptr_t obj, const char *name, CaveUiVal *val, int z0, int z1);
typedef bool (*UiCreateFn)(void *movie, CaveUiVal *out, const char *cls, CaveUiVal *args, int cnt, int z0);
typedef bool (*UiInvokeFn)(void *movie, uintptr_t obj, CaveUiVal *ret, const char *meth, CaveUiVal *args, int cnt);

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
        void *p = ((MmapFn)s->fn_mmap)(0, 0x4000u, 3, 0x1002, -1, 0);
        if (p && p != (void *)(intptr_t)-1)
            s->ui_block_addr = (uint64_t)(uintptr_t)p;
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

typedef struct {
    PhoneShared *s;
    CaveUiBlock *u;
    void *movie;
    uintptr_t obj;
} UiCtx;

static __attribute__((noinline))
void ui_val_init(CaveUiVal *v, uint32_t type, uint64_t val)
{
    v->reserved0 = UINT64_MAX;
    v->reserved1 = UINT64_MAX;
    v->reserved2 = 0u;
    v->type = type;
    v->padding = 0u;
    v->value = val;
    v->extra = 0u;
}

static __attribute__((noinline))
void ui_set_val(const UiCtx *c, uint32_t sidx, uint32_t type, uint64_t bits)
{
    CaveUiVal v;
    ui_val_init(&v, type, bits);
    ((UiMemberFn)(c->s->eboot_base + GTA6_RVA_UI_SET_MEMBER))(c->movie, c->obj, c->u->str[sidx], &v, 0, 0);
}

static __attribute__((noinline))
void ui_invoke(const UiCtx *c, uintptr_t obj, uint32_t meth_idx, CaveUiVal *args, int cnt)
{
    ((UiInvokeFn)(c->s->eboot_base + GTA6_RVA_UI_INVOKE_METHOD))(
        c->movie, obj, 0, c->u->str[meth_idx], args, cnt);
}

static __attribute__((noinline))
void ui_inv_nums(const UiCtx *c, uint32_t meth_idx, const float *nums, int cnt)
{
    CaveUiVal args[4];
    for (int i = 0; i < cnt; ++i) {
        union { double d; uint64_t u; } cvt;
        cvt.d = (double)nums[i];
        ui_val_init(&args[i], 5u, cvt.u);
    }
    ui_invoke(c, c->obj, meth_idx, cnt ? args : 0, cnt);
}

static __attribute__((noinline))
bool ui_create_add(const UiCtx *c, uintptr_t parent, uint32_t cls_idx, CaveUiVal *out)
{
    ui_val_init(out, 0u, 0u);
    if (!((UiCreateFn)(c->s->eboot_base + GTA6_RVA_UI_CREATE_OBJECT))(c->movie, out, c->u->str[cls_idx], 0, 0, 0) ||
        out->value == 0u)
        return false;
    ui_invoke(c, parent, UI_STR_ADDCHILD, out, 1);
    return true;
}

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
    if (!object || (uint64_t)object != u->target_obj)
        return;

    uint64_t desc = *(const uint64_t *)((const uint8_t *)object + 0xC0u);
    if (!desc)
        return;
    void *movie = *(void *const *)((const uint8_t *)desc + 0x18u);
    if (!movie)
        return;

    uint64_t base = s->eboot_base;
    UiCtx ctx = {s, u, movie, 0u};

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

    // The opaque app canvas is itself a TextField. Bring the existing vector
    // Shape above newly created fields so section lights remain visible.
    if (cnt > 1u && u->circle_count && u->vals[UI_VAL_SHAPE].value)
        ui_invoke(&ctx, root_obj, UI_STR_ADDCHILD, &u->vals[UI_VAL_SHAPE], 1);

    u->applied_seq = req;
    u->render_count = u->render_count + 1u;
    if (hide)
        u->hide_all = 0u;
}
