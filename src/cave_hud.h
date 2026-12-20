#ifndef CAVE_HUD_H
#define CAVE_HUD_H

typedef struct {
    float row[4][3], proj_x, proj_y;
} TagCamera;

static float tag_dot(const float a[3], const float b[3])
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

static float tag_sqrt(float n)
{
    return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(n)));
}

// 5b113 and 7d527 use the completed buffer (zero interpolation). Normalize
// the basis only. The fourth row is a world position, not a direction.
static __attribute__((noinline))
bool tag_camera(TagCamera *cam, const volatile float *views, uint32_t slot)
{
    if (slot > 1) return false;
    const volatile float *v = views + (slot ^ 1u) * (0x730 / sizeof(float));
    for (unsigned i = 0; i < 4; ++i) {
        float *r = cam->row[i];
        for (unsigned j = 0; j < 3; ++j) r[j] = v[0xc0 / sizeof(float) + i*4 + j];
        if (i == 3) break;
        float d2 = tag_dot(r, r);
        if (!(d2 > power_float(0x38d1b717))) return false;
        float inv = scalar(1) / tag_sqrt(d2);
        for (unsigned j = 0; j < 3; ++j) r[j] *= inv;
    }
    cam->proj_x = v[0x80 / sizeof(float)];
    cam->proj_y = v[0x94 / sizeof(float)];
    return cam->proj_x > 0 && cam->proj_y > 0;
}

static __attribute__((noinline))
bool tag_project(const TagCamera *cam, const float pos[3], float *sx, float *sy, float *dist)
{
    float d[3];
    for (unsigned i = 0; i < 3; ++i) d[i] = pos[i] - cam->row[3][i];
    float depth = tag_dot(d, cam->row[2]);
    float half = power_float(0x3f000000);
    *dist = tag_sqrt(tag_dot(d, d));
    if (!(*dist >= half && *dist <= scalar(120) && depth <= power_float(0xbe4ccccd))) return false;
    *sx = half - tag_dot(d, cam->row[0]) * half * cam->proj_x / depth;
    *sy = half + tag_dot(d, cam->row[1]) * half * cam->proj_y / depth;
    return *sx > power_float(0x3ca3d70a) && *sx < power_float(0x3f7ae148) &&
           *sy > power_float(0x3d23d70a) && *sy < power_float(0x3f75c28f);
}

static uint64_t ui_number_bits(float num)
{
    union { double d; uint64_t u; } cvt = {num};
    return cvt.u;
}

static void hud_init_values(CaveUiBlock *u)
{
    for (unsigned i = 0; i < HUD_VALUES; ++i) ui_val_init(&u->hud_vals[i], 0, 0);
    ui_val_init(&u->hud_banner_val, 0, 0);
    u->banner_applied_gen = 0;
}

static __attribute__((noinline))
bool hud_bind(UiCtx *c, uintptr_t object, bool gameplay)
{
    CaveUiBlock *u = c->u;
    uint32_t seq = __atomic_load_n(&u->hud_candidates_seq, __ATOMIC_ACQUIRE);
    if (seq & 1) return false;
    if (u->hud_target_obj && u->probe_generation != seq) {
        bool present = hud_has_movie(&u->hud_candidates, u->hud_target_obj, u->hud_movie);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (seq != u->hud_candidates_seq) return false;
        // A paused or infrequently acquired movie still owns its values.
        // Only a fresh list without that pair permits reusing their storage.
        if (!present) {
            u->hud_target_obj = u->hud_movie = u->hud_root_ok = 0;
            hud_init_values(u);
        }
        u->probe_generation = seq;
    }
    if (u->hud_target_obj) {
        if (u->hud_target_obj != object || u->hud_movie != (uintptr_t)c->movie) return false;
        u->hud_last_frame = c->s->frame_seq;
        return true;
    }

    // The previous binding may have disappeared during a loading screen.
    if (!gameplay || u->hud_candidates.hud_pause_hide ||
        !hud_has_movie(&u->hud_candidates, object, (uintptr_t)c->movie)) return false;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (seq != u->hud_candidates_seq) return false;
    // The first bind needs fresh slots. Later unloads already reset them.
    if (!u->probe_generation) hud_init_values(u);
    u->probe_generation = seq;

    // FIND_OBJECT links the output address itself. Retain a successful result
    // even if the next candidate generation arrives during the call.
    ((UiCreateFn)(c->s->eboot_base + GTA6_RVA_UI_FIND_OBJECT))(
        c->movie, &u->hud_vals[HUD_ROOT], u->str[UI_STR_ROOT], 0, 0, 0);
    if (!u->hud_vals[HUD_ROOT].value) return false;
    u->hud_target_obj = object;
    u->hud_movie = (uintptr_t)c->movie;
    u->hud_root_ok = 1;
    u->hud_last_frame = c->s->frame_seq;
    ++u->hud_gen;
    cave_zero_u8((uint8_t *)u->tag_text, sizeof(u->tag_text));
    return true;
}

static void hud_rect(UiCtx *c, int rgb, float alpha, float rect[6], int radius)
{
    float fill[2] = {scalar(rgb), alpha};
    // drawRoundRect takes the width and height of the corner ellipse.
    rect[4] = rect[5] = scalar(2 * radius);
    ui_inv_nums(c, UI_STR_BEGINFILL, fill, 2);
    ui_inv_nums(c, UI_STR_ROUNDRECT, rect, 6);
    ui_inv_nums(c, UI_STR_ENDFILL, 0, 0);
}

static __attribute__((noinline))
bool hud_prepare_field(UiCtx *c, CaveUiVal *field, bool multiline)
{
    CaveUiBlock *u = c->u;
    uintptr_t root = u->hud_vals[HUD_ROOT].value;
    CaveUiVal *shape = &u->hud_vals[HUD_SHAPE], *gfx = &u->hud_vals[HUD_GRAPHICS];
    if (!shape->value && !ui_create_add(c, root, UI_STR_SHAPE, shape)) return false;
    if (!gfx->value && (!((UiMemberFn)(c->s->eboot_base + GTA6_RVA_UI_GET_MEMBER))(
        c->movie, shape->value, u->str[UI_STR_GRAPHICS], gfx, 0, 0) || !gfx->value)) return false;
    if (!field->value) {
        // A retained HUD binding from an earlier load has a zero-filled, unused banner slot.
        if (field->type & 0x40) return false;
        if (!field->reserved0 && !field->reserved1) ui_val_init(field, 0, 0);
        if (!ui_create_add(c, root, UI_STR_TEXTFIELD, field)) return false;
        c->obj = field->value;
        ui_set_val(c, UI_STR_MULTILINE, 2, multiline);
        for (unsigned j = UI_STR_SELECTABLE; j <= UI_STR_TABENABLED; ++j) ui_set_val(c, j, 2, 0);
        ui_set_val(c, UI_STR_EMBEDFONTS, 2, 1);
    }
    c->obj = field->value;
    return true;
}

static __attribute__((noinline))
bool hud_draw_tag(UiCtx *c, unsigned i, uint32_t type, const char *text, float x, float y)
{
    CaveUiBlock *u = c->u;
    if (!hud_prepare_field(c, &u->hud_vals[HUD_FIELD0 + i], false)) return false;
    unsigned n = 0, width = 76;
    bool changed = false;
    while (text[n]) {
        unsigned char ch = text[n];
        if (text[n] != u->tag_text[i][n]) changed = true;
        if ((ch & 0xc0) != 0x80) width += ch == 'W' || ch == 'M' || ch >= 128 ? 52 :
                                       ch == 'i' || ch == 'l' || ch == ' ' ? 22 : 38;
        ++n;
    }
    float w = scalar((int)width), h = scalar(88);
    float left = x * scalar(3840) - w * power_float(0x3f000000);
    float top = y * scalar(2160) - h;
    if (changed || u->tag_text[i][n]) {
        char *dst = u->tag_html[i];
        for (const char *p = u->tag_prefix; *p; ++p) *dst++ = *p;
        for (unsigned j = 0; j < n; ++j) *dst++ = u->tag_text[i][j] = text[j];
        u->tag_text[i][n] = 0;
        for (const char *p = u->tag_suffix; *p; ++p) *dst++ = *p;
        *dst = 0;
        ui_set_val(c, UI_STR_W, 5, ui_number_bits(w - scalar(10)));
        ui_set_val(c, UI_STR_H, 5, ui_number_bits(h));
        ui_set_val(c, UI_STR_HTMLTEXT, 6, (uintptr_t)u->tag_html[i]);
    }
    ui_set_val(c, UI_STR_X, 5, ui_number_bits(left + scalar(10)));
    ui_set_val(c, UI_STR_Y, 5, ui_number_bits(top + scalar(6)));
    ui_set_val(c, UI_STR_VISIBLE, 2, 1);
    c->obj = u->hud_vals[HUD_GRAPHICS].value;
    float rect[6] = {left, top, w, h};
    hud_rect(c, 0x0e0f13, power_float(0x3f59999a), rect, 24);
    rect[0] += scalar(10);
    rect[1] += scalar(12);
    rect[2] = scalar(10);
    rect[3] -= scalar(24);
    hud_rect(c, type == GTA6_HANDLE_TYPE_PED ? 0x38bdf8 : 0xffe866, scalar(1), rect, 5);
    return true;
}

static void hud_clear_graphics(UiCtx *c)
{
    c->obj = c->u->hud_vals[HUD_GRAPHICS].value;
    if (c->obj) ui_inv_nums(c, UI_STR_CLEAR, 0, 0);
}

static void hud_hide_banner(UiCtx *c)
{
    c->obj = c->u->hud_banner_val.value;
    if (c->obj) ui_set_val(c, UI_STR_VISIBLE, 2, 0);
}

static __attribute__((noinline))
bool hud_draw_banner(UiCtx *c, const StreamIpcBlock *st)
{
    CaveUiBlock *u = c->u;
    const StreamBannerLive *b = &st->banner;
    uint32_t seq = __atomic_load_n(&b->seq, __ATOMIC_ACQUIRE);
    if ((seq & 1u) || !b->deadline_us || st->script_us >= b->deadline_us || !b->html[0]) return false;
    uint32_t gen = b->gen;
    float rect[6];
    for (unsigned i = 0; i < 4; ++i) rect[i] = b->box[i];
    bool changed = gen != u->banner_applied_gen;
    char html[HUD_BANNER_HTML_CAP];
    if (changed)
        for (unsigned i = 0; i < sizeof(html); ++i) html[i] = b->html[i];
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (seq != b->seq || !hud_prepare_field(c, &u->hud_banner_val, true)) return false;
    if (changed) {
        for (unsigned i = 0; i < sizeof(html) - 1; ++i) u->banner_html[i] = html[i];
        u->banner_html[sizeof(html) - 1] = 0;
        ui_set_val(c, UI_STR_W, 5, ui_number_bits(rect[2] - scalar(48)));
        ui_set_val(c, UI_STR_H, 5, ui_number_bits(rect[3] - scalar(16)));
        ui_set_val(c, UI_STR_HTMLTEXT, 6, (uintptr_t)u->banner_html);
        u->banner_applied_gen = gen;
    }
    ui_set_val(c, UI_STR_X, 5, ui_number_bits(rect[0] + scalar(24)));
    ui_set_val(c, UI_STR_Y, 5, ui_number_bits(rect[1] + scalar(16)));
    ui_set_val(c, UI_STR_VISIBLE, 2, 1);
    c->obj = u->hud_vals[HUD_GRAPHICS].value;
    hud_rect(c, 0x0e0f13, power_float(0x3f5c28f6), rect, 28);
    rect[0] += scalar(12);
    rect[1] += scalar(16);
    rect[2] = scalar(12);
    rect[3] -= scalar(32);
    hud_rect(c, 0xffe866, scalar(1), rect, 6);
    return true;
}

static __attribute__((noinline))
void hud_render(UiCtx *c, uintptr_t object)
{
    CaveUiBlock *u = c->u;
    if (u->hud_hidden) return;
    if (u->hide_all) {
        if (u->hud_target_obj != object || u->hud_movie != (uintptr_t)c->movie) return;
        hud_clear_graphics(c);
        for (unsigned i = HUD_FIELD0; i < HUD_VALUES; ++i) {
            c->obj = u->hud_vals[i].value;
            if (c->obj) ui_set_val(c, UI_STR_VISIBLE, 2, 0);
        }
        hud_hide_banner(c);
        u->hud_hidden = 1;
        return;
    }

    StreamIpcBlock *st = (StreamIpcBlock *)(uintptr_t)c->s->stream_block_addr;
    if (!st || !st->ready || st->magic != STREAM_IPC_MAGIC || st->version != STREAM_IPC_VERSION) return;
    bool gameplay = c->s->in_gameplay && st->in_gameplay;
    if (!gameplay) {
        for (unsigned i = 0; i < STREAM_IPC_MAX_TAGS; ++i) st->tags[i].visible = 0;
        st->banner.visible = 0;
        if (!u->hud_target_obj) return;
    }
    if (!hud_bind(c, object, gameplay) || u->probe_generation != u->hud_candidates_seq) return;
    if (!gameplay) {
        if (u->hud_banner_val.value) hud_clear_graphics(c);
        hud_hide_banner(c);
        return;
    }
    bool show = st->nametags_enabled && !u->hud_candidates.hud_pause_hide;
    hud_clear_graphics(c);
    TagCamera cam;
    bool loaded = false;
    for (unsigned i = 0; i < STREAM_IPC_MAX_TAGS; ++i) {
        StreamNametagSlot *t = &st->tags[i];
        bool visible = false;
        float x = 0, y = 0, dist = 0;
        uint32_t seq = __atomic_load_n(&t->seq, __ATOMIC_ACQUIRE);
        uint32_t type = t->entity_type;
        if (show && !(seq & 1) && type) {
            float pos[3] = {t->pos[0], t->pos[1], t->pos[2] + t->z_offset};
            char text[TAG_LABEL_CAP];
            for (unsigned j = 0; j < TAG_LABEL_CAP - 1; ++j) text[j] = t->label[j];
            text[TAG_LABEL_CAP - 1] = 0;
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if (!loaded) {
                uintptr_t base = c->s->eboot_base;
                show = tag_camera(&cam, (const volatile float *)(base + GTA6_RVA_CAM_VIEW_BUF),
                                  *(const volatile uint32_t *)(base + GTA6_RVA_CAM_RENDER_SLOT));
                loaded = true;
            }
            if (show && text[0] && seq == t->seq && tag_project(&cam, pos, &x, &y, &dist))
                visible = hud_draw_tag(c, i, type, text, x, y);
        }
        if (!visible) {
            c->obj = u->hud_vals[HUD_FIELD0 + i].value;
            if (c->obj) ui_set_val(c, UI_STR_VISIBLE, 2, 0);
        }
        t->sx = x;
        t->sy = y;
        t->dist = dist;
        t->visible = visible;
    }
    bool banner = st->overlay_enabled && !u->hud_candidates.hud_pause_hide && hud_draw_banner(c, st);
    if (!banner) hud_hide_banner(c);
    st->banner.visible = banner;
    ++u->hud_renders;
}
#endif
