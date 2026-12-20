#ifndef CAVE_UI_H
#define CAVE_UI_H

// Common Scaleform operations for both movies and the recording host fixture.
typedef bool (*UiMemberFn)(void *movie, uintptr_t obj, const char *name, CaveUiVal *val, int z0, int z1);
typedef bool (*UiCreateFn)(void *movie, CaveUiVal *out, const char *cls, CaveUiVal *args, int cnt, int z0);
typedef bool (*UiInvokeFn)(void *movie, uintptr_t obj, CaveUiVal *ret, const char *meth, CaveUiVal *args, int cnt);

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
    CaveUiVal args[6];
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
    // The owning movie initialized its output slots together at bind time.
    if (!((UiCreateFn)(c->s->eboot_base + GTA6_RVA_UI_CREATE_OBJECT))(c->movie, out, c->u->str[cls_idx], 0, 0, 0) ||
        out->value == 0u)
        return false;
    ui_invoke(c, parent, UI_STR_ADDCHILD, out, 1);
    return true;
}

#endif
