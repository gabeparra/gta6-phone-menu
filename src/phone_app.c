#include "phone_app.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

// Verified live GTA VI phone Scaleform container scales on PPSA38500 01.002.001:
#define PHONE_SCALE_X (512.0f / 864.0f)
#define PHONE_SCALE_Y (1024.0f / 1536.0f)

// Measured live A09 (News, row 2 col 1) bounding box in 864x1536 authoring pixels:
#define NEWS_DEF_X1 (272.0f * PHONE_SCALE_X)
#define NEWS_DEF_Y1 (840.0f * PHONE_SCALE_Y)
#define NEWS_DEF_X2 (416.0f * PHONE_SCALE_X)
#define NEWS_DEF_Y2 (984.0f * PHONE_SCALE_Y)

// Verified live bottom app-name pill (H13/H14):
// robin_pro_regular ($font15) at 30pt with scaleX=0.85 centers "Cheats" inside H13 with
// ~19px native left/right padding and unbolded weight identical to stock apps.
#define BOTTOM_PILL_SCALEX 0.85f
#define BOTTOM_PILL_Y      864.0f
#define BOTTOM_PILL_H      46.0f
#define BOTTOM_PILL_X      178.0f
#define BOTTOM_PILL_W      (156.0f / BOTTOM_PILL_SCALEX)

#define FEEDBACK_SHOW_US UINT64_C(2000000)
#define STATS_CONFIRM_US UINT64_C(5000000)
#define LIGHT_ON  0x28C76Fu
#define LIGHT_OFF 0xF05255u
_Static_assert((int)PHONE_VISIBLE_ROWS <= (int)CAVE_UI_MAX_CIRCLES, "one light per visible row");

typedef enum {
    ROOT_ITEM_ADDONS,
    ROOT_ITEM_INSTANT,
    ROOT_ITEM_VEHICLES,
    ROOT_ITEM_PLAYER,
    ROOT_ITEM_WEAPONS,
    ROOT_ITEM_WORLD,
    ROOT_ITEM_SETTINGS
} RootItemId;

// Flying Cars hub submenus: Flight Controls, Flight Tuning, Flight Presets.
enum { FLY_HUB_SUBMENU_COUNT = 3 };

// The enum follows screen order. Only the leading Add-Ons row is optional.
// Every companion, including Flying Cars, lives inside that one section.
static RootItemId first_root_item(const PhoneAppInput *in)
{
    return in && addons_any_detected(&in->addons) ? ROOT_ITEM_ADDONS : ROOT_ITEM_INSTANT;
}

// Player & Wanted opens with "Max Muscle & Stamina"; its catalog cheats follow from row 1.
static int cheat_cat_lead_rows(int param)
{
    return param == (int)VCHEAT_CAT_PLAYER ? 1 : 0;
}

static int cheat_cat_row_count(int param)
{
    return cheat_cat_lead_rows(param) + vanilla_cheat_cat_count((VanillaCheatCat)param);
}

static bool is_flying_page(PhonePageId p)
{
    return p == PHONE_PAGE_FLYING_HUB ||
           p == PHONE_PAGE_FLY_CONTROLS ||
           p == PHONE_PAGE_FLY_TUNING ||
           p == PHONE_PAGE_FLY_PRESETS;
}

static bool is_physique_page(PhonePageId p)
{
    return p == PHONE_PAGE_PHYSIQUE_HUB ||
           p == PHONE_PAGE_PHYS_FAT ||
           p == PHONE_PAGE_PHYS_MUSCLE ||
           p == PHONE_PAGE_PHYS_SLIDERS_HUB ||
           p == PHONE_PAGE_PHYS_ZONE;
}

static float clampf_pa(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float round_step_05(float v)
{
    int steps = (int)floorf(v * 20.0f + 0.5f);
    return clampf_pa((float)steps * 0.05f, 0.25f, 2.00f);
}

static float round_step_25(float v, float lo, float hi)
{
    int steps = (int)floorf(v * 4.0f + 0.5f);
    return clampf_pa((float)steps * 0.25f, lo, hi);
}

static bool zone_modified(const PhysiqueAddon *ph, int zone)
{
    for (int i = 0; i < PHYS_SLIDER_COUNT; ++i)
        if (ph->body_set[i] && (zone < 0 || addons_phys_slider_by_idx(i)->zone == zone))
            return true;
    return false;
}

static void fmt_html(char *dst, size_t cap, int font_id, const char *align,
                     int size, const char *color_hex, const char *body)
{
    if (font_id > 0) {
        snprintf(dst, cap,
                 "<p align=\"%s\"><font face=\"$font%d\" size=\"%d\" color=\"#%s\">%s</font></p>",
                 align, font_id, size, color_hex, body);
    } else {
        snprintf(dst, cap,
                 "<p align=\"%s\"><font face=\"Arial\" size=\"%d\" color=\"#%s\"><b>%s</b></font></p>",
                 align, size, color_hex, body);
    }
}

static void set_circle(CaveUiEllipse *c, float x, float y, float w, float h,
                       uint32_t color, float alpha)
{
    c->fill[0] = (float)(color & 0x00FFFFFFu);
    c->fill[1] = alpha;
    c->rect[0] = x;
    c->rect[1] = y;
    c->rect[2] = w;
    c->rect[3] = h;
}

// Home-screen glyph: Lucide "wand-sparkles" (ISC, see NOTICES.md) flattened from its 24x24
// stroke artwork into filled quads, because the cave only draws solid moveTo/lineTo polygons.
enum { WAND_POLY_COUNT = 8, WAND_POLY_PTS = 4 };

typedef struct {
    uint32_t color;
    float pts[WAND_POLY_PTS][2]; // 0..24 Lucide viewBox units
} WandPoly;

static const WandPoly kWandPolys[WAND_POLY_COUNT] = {
    {0xFFFFFFu, {{ 2.7f, 18.5f}, {14.2f,  7.0f}, {17.0f,  9.8f}, { 5.5f, 21.3f}}}, // wand shaft
    {0xFFE8A3u, {{15.6f,  5.6f}, {18.6f,  2.6f}, {21.4f,  5.4f}, {18.4f,  8.4f}}}, // wand tip cap
    {0xFFFFFFu, {{ 5.0f,  5.3f}, { 6.2f,  5.3f}, { 6.2f, 10.7f}, { 5.0f, 10.7f}}}, // left sparkle |
    {0xFFFFFFu, {{ 2.9f,  7.4f}, { 8.3f,  7.4f}, { 8.3f,  8.6f}, { 2.9f,  8.6f}}}, // left sparkle -
    {0xFFFFFFu, {{18.2f, 13.3f}, {19.4f, 13.3f}, {19.4f, 18.7f}, {18.2f, 18.7f}}}, // right sparkle |
    {0xFFFFFFu, {{16.1f, 15.4f}, {21.5f, 15.4f}, {21.5f, 16.6f}, {16.1f, 16.6f}}}, // right sparkle -
    {0xFFE8A3u, {{ 9.6f,  1.8f}, {10.6f,  1.8f}, {10.6f,  5.2f}, { 9.6f,  5.2f}}}, // top mini sparkle |
    {0xFFE8A3u, {{ 8.4f,  3.0f}, {11.8f,  3.0f}, {11.8f,  4.0f}, { 8.4f,  4.0f}}}, // top mini sparkle -
};

_Static_assert((int)WAND_POLY_COUNT <= (int)CAVE_UI_MAX_POLYS &&
               (int)WAND_POLY_PTS <= (int)CAVE_UI_MAX_POLY_PTS,
               "wand glyph must fit the cave polygon table");

// Maps the glyph into the central 58% of the icon tile so every vertex stays inside the inner disc.
static uint32_t build_wand_polys(CaveUiPoly *polys, float x1, float y1, float iw, float ih)
{
    float ox = x1 + iw * 0.21f;
    float oy = y1 + ih * 0.21f;
    float sx = (iw * 0.58f) / 24.0f;
    float sy = (ih * 0.58f) / 24.0f;
    for (uint32_t k = 0; k < WAND_POLY_COUNT; ++k) {
        CaveUiPoly *p = &polys[k];
        p->fill[0] = (float)kWandPolys[k].color;
        p->fill[1] = 1.0f;
        p->pt_count = WAND_POLY_PTS;
        for (uint32_t i = 0; i < WAND_POLY_PTS; ++i) {
            p->pts[i][0] = ox + kWandPolys[k].pts[i][0] * sx;
            p->pts[i][1] = oy + kWandPolys[k].pts[i][1] * sy;
        }
    }
    return WAND_POLY_COUNT;
}

static void set_box(CaveUiSlot *sl, float x, float y, float w, float h,
                    uint32_t bg_color, float alpha)
{
    memset(sl, 0, sizeof(*sl));
    sl->num[0] = x;
    sl->num[1] = y;
    sl->num[2] = w;
    sl->num[3] = h;
    sl->num[4] = alpha;
    sl->num[5] = (float)(bg_color & 0x00FFFFFFu);
    sl->num[6] = 1.0f;
    sl->visible = 1u;
    sl->has_bg = 1u;
    sl->embed_fonts = 0u;
    sl->html[0] = '\0';
}

static void set_text(CaveUiSlot *sl, float x, float y, float w, float h,
                     int font_id, const char *align, int size,
                     const char *color_hex, const char *body,
                     bool has_bg, uint32_t bg_color, float alpha)
{
    memset(sl, 0, sizeof(*sl));
    sl->num[0] = x;
    sl->num[1] = y;
    sl->num[2] = w;
    sl->num[3] = h;
    sl->num[4] = alpha;
    sl->num[5] = (float)(bg_color & 0x00FFFFFFu);
    sl->num[6] = 1.0f;
    sl->visible = 1u;
    sl->has_bg = has_bg ? 1u : 0u;
    sl->embed_fonts = (font_id > 0) ? 1u : 0u;
    fmt_html(sl->html, sizeof(sl->html), font_id, align, size, color_hex, body);
}

static PhoneNavFrame *cur_frame(PhoneApp *app)
{
    if (app->depth < 1) app->depth = 1;
    if (app->depth > PHONE_STACK_MAX) app->depth = PHONE_STACK_MAX;
    return &app->stack[app->depth - 1];
}

static const PhoneNavFrame *cur_frame_const(const PhoneApp *app)
{
    int d = app->depth;
    if (d < 1) d = 1;
    if (d > PHONE_STACK_MAX) d = PHONE_STACK_MAX;
    return &app->stack[d - 1];
}

PhonePageId phone_app_current_page(const PhoneApp *app)
{
    return app ? cur_frame_const(app)->page : PHONE_PAGE_ROOT;
}

int phone_app_current_param(const PhoneApp *app)
{
    return app ? cur_frame_const(app)->param : 0;
}

int phone_app_selected_row(const PhoneApp *app)
{
    return app ? cur_frame_const(app)->selected_row : 0;
}

int phone_app_scroll_top(const PhoneApp *app)
{
    return app ? cur_frame_const(app)->scroll_top : 0;
}

const char *phone_app_page_title(PhonePageId page, int param)
{
    switch (page) {
    case PHONE_PAGE_ROOT:         return "Cheats";
    case PHONE_PAGE_FLYING_HUB:   return "Flying Cars";
    case PHONE_PAGE_FLY_CONTROLS: return "Flight Controls";
    case PHONE_PAGE_FLY_TUNING:   return "Flight Tuning";
    case PHONE_PAGE_FLY_PRESETS:  return "Flight Presets";
    case PHONE_PAGE_VEHICLES_HUB: return "Vehicles";
    case PHONE_PAGE_VEH_CAT:      return vehicle_cat_name(param);
    case PHONE_PAGE_WORLD_HUB:    return "World & Filters";
    case PHONE_PAGE_DIRECT_CF:    return "Color Filters";
    case PHONE_PAGE_CHEAT_CAT:    return vanilla_cheat_cat_title((VanillaCheatCat)param);
    case PHONE_PAGE_ADDONS_HUB:       return "Add-Ons";
    case PHONE_PAGE_PHYSIQUE_HUB:     return "Physique";
    case PHONE_PAGE_PHYS_FAT:         return "Fat Presets";
    case PHONE_PAGE_PHYS_MUSCLE:      return "Muscle Presets";
    case PHONE_PAGE_PHYS_SLIDERS_HUB: return "Body Sliders";
    case PHONE_PAGE_PHYS_ZONE:        return addons_phys_zone_label(param);
    case PHONE_PAGE_VIPATCH_HUB:      return "VI-Patch";
    case PHONE_PAGE_VIPATCH_SUB:
        switch ((ViPatchSubmenu)param) {
        case VIP_SUB_CAMERA:       return "Camera & Fun";
        case VIP_SUB_VISUALS:      return "Visuals";
        case VIP_SUB_GORE_WORLD:   return "Gore & World";
        case VIP_SUB_COLOR_FILTER: return "VI-Patch Filters";
        default:                   return "VI-Patch";
        }
    case PHONE_PAGE_PS5PATCHES:   return "GTA VI Patches";
    case PHONE_PAGE_SETTINGS:     return "Settings";
    default:                      return "Cheats";
    }
}

int phone_app_page_row_count(PhonePageId page, int param, const PhoneAppInput *in)
{
    switch (page) {
    case PHONE_PAGE_ROOT: return ROOT_ITEM_SETTINGS - first_root_item(in) + 1;
    case PHONE_PAGE_FLYING_HUB:   return (in && in->addons.fly.detected) ? FLY_HUB_SUBMENU_COUNT : 0;
    case PHONE_PAGE_FLY_CONTROLS: return (in && in->addons.fly.detected) ? 4 : 0;
    case PHONE_PAGE_FLY_TUNING:   return (in && in->addons.fly.detected) ? 4 : 0;
    case PHONE_PAGE_FLY_PRESETS:  return (in && in->addons.fly.detected) ? FLY_PRESET_COUNT : 0;
    case PHONE_PAGE_VEHICLES_HUB: return 1 + vehicle_cat_count();
    case PHONE_PAGE_VEH_CAT:      return vehicle_cat_item_count(param);
    case PHONE_PAGE_WORLD_HUB:    return 4; // Time & Weather, Seasons, Color Filters, Vanilla Filters
    case PHONE_PAGE_DIRECT_CF:    return 1 + direct_cf_count(); // Strength slider + 8 presets
    case PHONE_PAGE_CHEAT_CAT:    return cheat_cat_row_count(param);
    case PHONE_PAGE_ADDONS_HUB: {
        AddonHubItem tmp[4];
        return in ? addons_hub_list(&in->addons, tmp) : 0;
    }
    case PHONE_PAGE_PHYSIQUE_HUB:     return (in && in->addons.phys.detected) ? 5 : 0;
    case PHONE_PAGE_PHYS_FAT:         return (in && in->addons.phys.detected) ? PHYS_FAT_TIER_COUNT : 0;
    case PHONE_PAGE_PHYS_MUSCLE:      return (in && in->addons.phys.detected) ? PHYS_MUSCLE_TIER_COUNT : 0;
    case PHONE_PAGE_PHYS_SLIDERS_HUB: return (in && in->addons.phys.detected) ? PHYS_ZONE_COUNT : 0;
    case PHONE_PAGE_PHYS_ZONE:        return (in && in->addons.phys.detected) ? addons_phys_zone_count(param) : 0;
    case PHONE_PAGE_VIPATCH_HUB: {
        ViPatchSubmenu tmp[4];
        return in ? addons_vipatch_submenus(&in->addons.vip, tmp) : 0;
    }
    case PHONE_PAGE_VIPATCH_SUB: {
        ViPatchItemId tmp[16];
        return in ? addons_vipatch_items(&in->addons.vip, (ViPatchSubmenu)param, tmp) : 0;
    }
    case PHONE_PAGE_PS5PATCHES: {
        Ps5PatchItemId tmp[8];
        return in ? addons_ps5patches_items(&in->addons.ps5p, tmp) : 0;
    }
    case PHONE_PAGE_SETTINGS:
        return 2; // AutoSave Guard + Unlock All Cheats
    default:
        return 0;
    }
}

static void sync_frame_scroll(PhoneNavFrame *f, int count)
{
    if (count <= 0) {
        f->selected_row = 0;
        f->scroll_top = 0;
        return;
    }
    if (f->selected_row < 0) f->selected_row = 0;
    if (f->selected_row >= count) f->selected_row = count - 1;
    if (f->selected_row < f->scroll_top)
        f->scroll_top = f->selected_row;
    if (f->selected_row >= f->scroll_top + PHONE_VISIBLE_ROWS)
        f->scroll_top = f->selected_row - PHONE_VISIBLE_ROWS + 1;
    int max_top = count - PHONE_VISIBLE_ROWS;
    if (max_top < 0) max_top = 0;
    if (f->scroll_top < 0) f->scroll_top = 0;
    if (f->scroll_top > max_top) f->scroll_top = max_top;
}

static void nav_reset_root(PhoneApp *app)
{
    app->stats_confirm_until_us = 0;
    app->hold_btn = 0;
    int saved_row = app->stack[0].selected_row;
    int saved_top = app->stack[0].scroll_top;
    memset(app->stack, 0, sizeof(app->stack));
    app->stack[0].page = PHONE_PAGE_ROOT;
    app->stack[0].selected_row = saved_row;
    app->stack[0].scroll_top = saved_top;
    app->depth = 1;
}

// Keep the parent selection stable even if discovery runs several pages deep.
static bool update_sections(PhoneApp *app, const PhoneAppInput *in)
{
    AddonHubItem suites[4] = {0};
    int n = addons_hub_list(&in->addons, suites);
    bool changed = app->layout_known && memcmp(suites, app->last_suites, sizeof(suites)) != 0;
    int old_n = app->last_suite_count;
    bool root_changed = (old_n > 0) != (n > 0);
    if (changed) {
        if (root_changed) {
            PhoneNavFrame *root = &app->stack[0];
            // Removing a selected Add-Ons row falls back to Instant Cheats.
            root->selected_row += n ? 1 : -1;
            sync_frame_scroll(root, phone_app_page_row_count(PHONE_PAGE_ROOT, 0, in));
        }

        PhoneNavFrame *hub = &app->stack[1];
        if (app->depth > 1 && hub->page == PHONE_PAGE_ADDONS_HUB) {
            if (hub->selected_row >= 0 && hub->selected_row < old_n) {
                for (int i = 0; i < n; ++i) {
                    if (suites[i] == app->last_suites[hub->selected_row]) {
                        hub->selected_row = i;
                        break;
                    }
                }
            }
            sync_frame_scroll(hub, n);
        }
        app->dirty = true;
    }
    memcpy(app->last_suites, suites, sizeof(suites));
    app->last_suite_count = n;
    app->layout_known = true;
    // A new companion changes the count without moving the existing root rows.
    return changed && (app->depth > 1 || root_changed);
}

static void nav_push(PhoneApp *app, PhonePageId page, int param)
{
    if (app->depth >= PHONE_STACK_MAX)
        return;
    PhoneNavFrame *nf = &app->stack[app->depth++];
    nf->page = page;
    nf->param = param;
    nf->selected_row = 0;
    nf->scroll_top = 0;
    app->hold_btn = 0u;
    app->dirty = true;
}

static bool nav_pop(PhoneApp *app)
{
    if (app->depth <= 1)
        return false;
    app->depth--;
    app->hold_btn = 0u;
    app->dirty = true;
    return true;
}

void phone_app_init(PhoneApp *app)
{
    memset(app, 0, sizeof(*app));
    app->font_id = 14;      // GTA VI robin_pro_bold (crisp app menu headers/rows)
    app->pill_font_id = 15; // GTA VI robin_pro_regular (matches unbolded stock app pill names)
    app->depth = 1;
    app->stack[0].page = PHONE_PAGE_ROOT;
    app->dirty = true;
}

void phone_app_set_open(PhoneApp *app, bool open)
{
    if (!app)
        return;
    bool next = open && app->phone_open;
    if (app->app_open != next) {
        app->stats_confirm_until_us = 0;
        app->app_open = next;
        if (next)
            nav_reset_root(app);
        app->dirty = true;
        app->ui_revision++;
    }
}

void phone_app_set_font(PhoneApp *app, int font_id)
{
    if (!app)
        return;
    if (font_id < 0) font_id = 0;
    if (font_id > 40) font_id = 40;
    if (app->font_id != font_id || app->pill_font_id != font_id) {
        app->font_id = font_id;
        app->pill_font_id = font_id;
        app->dirty = true;
        app->ui_revision++;
    }
}

void phone_app_mark_dirty(PhoneApp *app)
{
    if (!app)
        return;
    app->dirty = true;
    app->ui_revision++;
}

static bool repeat_fires(PhoneApp *app, uint32_t btn_mask, uint32_t buttons,
                         uint32_t pressed, uint64_t now_us,
                         uint64_t delay_us, uint64_t interval_us)
{
    if (pressed & btn_mask) {
        app->hold_btn = btn_mask;
        app->hold_start_us = now_us;
        app->hold_last_us = now_us;
        return true;
    }
    if ((buttons & btn_mask) && app->hold_btn == btn_mask && now_us >= app->hold_start_us) {
        if ((now_us - app->hold_start_us) >= delay_us &&
            (now_us - app->hold_last_us) >= interval_us) {
            app->hold_last_us = now_us;
            return true;
        }
    }
    return false;
}

PhoneAppOutput phone_app_step(PhoneApp *app, const PhoneAppInput *in)
{
    PhoneAppOutput out;
    memset(&out, 0, sizeof(out));
    out.requested_cheat_id = VCHEAT_ID_NONE;
    out.requested_vehicle_id = VEHICLE_ID_NONE;
    out.want_direct_cf_preset = in->direct_cf_preset;
    out.want_direct_cf_strength = in->direct_cf_strength;
    out.want_fly_enabled = in->addons.fly.enabled;
    out.want_fly_cruise = in->addons.fly.cruise_active;
    out.want_fly_soft = in->addons.fly.soft_landing;
    out.want_fly_npc = in->addons.fly.npc_float;
    out.want_fly_lift = in->addons.fly.lift;
    out.want_fly_thrust = in->addons.fly.thrust;
    out.want_fly_drag = in->addons.fly.drag;

    bool prev_phone = app->phone_open;
    bool prev_home = app->on_home_screen;
    bool prev_focused = app->icon_focused;
    app->phone_open = in->phone_open;
    app->on_home_screen = in->on_home_screen;

    uint32_t buttons = in->buttons;
    uint32_t pressed = buttons & ~app->prev_buttons;
    app->prev_buttons = buttons;

    // One-shot feedback tracking for cheats & spawned vehicles.
    if (in->completed_cheat_id != VCHEAT_ID_NONE) {
        app->feedback_cheat_id = in->completed_cheat_id;
        app->feedback_vehicle_id = VEHICLE_ID_NONE;
        app->feedback_until_us = in->now_us + FEEDBACK_SHOW_US;
        app->dirty = true;
    }
    if (in->completed_vehicle_id != VEHICLE_ID_NONE) {
        app->feedback_vehicle_id = in->completed_vehicle_id;
        app->feedback_cheat_id = VCHEAT_ID_NONE;
        app->feedback_until_us = in->now_us + FEEDBACK_SHOW_US;
        app->dirty = true;
    }
    if ((app->feedback_cheat_id != VCHEAT_ID_NONE || app->feedback_vehicle_id != VEHICLE_ID_NONE) &&
        in->now_us >= app->feedback_until_us) {
        app->feedback_cheat_id = VCHEAT_ID_NONE;
        app->feedback_vehicle_id = VEHICLE_ID_NONE;
        app->feedback_until_us = 0u;
        app->dirty = true;
    }
    if (in->busy_cheat_id != app->prev_busy_cheat_id ||
        in->busy_vehicle_id != app->prev_busy_vehicle_id) {
        app->prev_busy_cheat_id = in->busy_cheat_id;
        app->prev_busy_vehicle_id = in->busy_vehicle_id;
        app->dirty = true;
    }

    if (!in->phone_open) {
        if (prev_phone || app->app_open || app->icon_focused ||
            app->feedback_cheat_id != VCHEAT_ID_NONE ||
            app->feedback_vehicle_id != VEHICLE_ID_NONE) {
            app->app_open = false;
            app->icon_focused = false;
            app->focus_leave_until_us = 0u;
            nav_reset_root(app);
            app->feedback_cheat_id = VCHEAT_ID_NONE;
            app->feedback_vehicle_id = VEHICLE_ID_NONE;
            app->feedback_until_us = 0u;
            app->mask_circle_until_release = false;
            app->mask_cross_until_release = false;
            app->hold_btn = 0u;
            app->dirty = true;
            app->ui_revision++;
        }
        out.ui_dirty = app->dirty;
        app->dirty = false;
        return out;
    }

    if (!prev_phone) {
        app->icon_focused = false;
        app->focus_leave_until_us = 0u;
        nav_reset_root(app);
        app->dirty = true;
        app->ui_revision++;
    } else if (prev_home != in->on_home_screen) {
        if (!in->on_home_screen)
            app->focus_leave_until_us = 0u;
        app->dirty = true;
        app->ui_revision++;
    }

    if (app->mask_circle_until_release) {
        if (buttons & GAME_PAD_CIRCLE)
            out.pad_block_mask |= GAME_PAD_CIRCLE;
        else
            app->mask_circle_until_release = false;
    }
    if (app->mask_cross_until_release) {
        if (buttons & GAME_PAD_CROSS)
            out.pad_block_mask |= GAME_PAD_CROSS;
        else
            app->mask_cross_until_release = false;
    }

    // Mode A: Phone Home Screen (hijacking News app A09).
    if (!app->app_open) {
        const uint32_t dpad_any = GAME_PAD_UP | GAME_PAD_DOWN | GAME_PAD_LEFT | GAME_PAD_RIGHT;
        bool native_on_hijack = in->on_home_screen && (in->native_selected_app == PHONE_HIJACK_APP_IDX);

        // Keep H14 hidden across the 1-2 frame animation gap until GTA VI lands on another stock app!
        if (in->native_selected_app >= 0 && in->native_selected_app != PHONE_HIJACK_APP_IDX)
            app->focus_leave_until_us = 0u;

        if (app->icon_focused &&
            ((pressed & dpad_any) != 0u || in->native_selected_app < 0))
            app->focus_leave_until_us = in->now_us + UINT64_C(220000);

        bool leaving = (app->focus_leave_until_us != 0u && in->now_us < app->focus_leave_until_us);
        bool focused_now = native_on_hijack && !leaving;
        app->icon_focused = focused_now;
        if (focused_now != prev_focused) {
            app->dirty = true;
            app->ui_revision++;
        }

        if (focused_now) {
            out.pad_block_mask |= GAME_PAD_CROSS;
            if (pressed & GAME_PAD_CROSS) {
                app->app_open = true;
                nav_reset_root(app);
                int rcnt = phone_app_page_row_count(PHONE_PAGE_ROOT, 0, in);
                sync_frame_scroll(cur_frame(app), rcnt);
                app->mask_cross_until_release = true;
                app->hold_btn = 0u;
                app->dirty = true;
                app->ui_revision++;
                out.actions |= PHONE_ACT_OPENED;
                out.pad_block_mask |= GAME_PAD_UP | GAME_PAD_DOWN | GAME_PAD_LEFT |
                                      GAME_PAD_RIGHT | GAME_PAD_CIRCLE;
            }
        }

        out.hide_native_label = (!app->app_open && app->on_home_screen &&
                                 (app->icon_focused || native_on_hijack || leaving));
        out.ui_dirty = app->dirty;
        app->dirty = false;
        return out;
    }

    // Mode B: Full-screen multi-level "Cheats" app is open.
    bool is_busy = (in->busy_cheat_id != VCHEAT_ID_NONE || in->busy_vehicle_id != VEHICLE_ID_NONE);
    out.pad_block_mask |= GAME_PAD_UP | GAME_PAD_DOWN | GAME_PAD_LEFT | GAME_PAD_RIGHT |
                          GAME_PAD_CROSS | GAME_PAD_CIRCLE | GAME_PAD_SQUARE;
    if (is_busy)
        out.pad_block_mask |= GAME_PAD_L1 | GAME_PAD_R1;

    if (app->hold_btn && !(buttons & app->hold_btn))
        app->hold_btn = 0u;

    bool layout_changed = update_sections(app, in);
    int prev_depth = app->depth;
    // Auto-unwind if an optional add-on disappears while browsing its submenu.
    while (app->depth > 1) {
        PhoneNavFrame *cf = cur_frame(app);
        if (phone_app_page_row_count(cf->page, cf->param, in) > 0)
            break;
        nav_pop(app);
    }

    PhoneNavFrame *frame = cur_frame(app);
    int row_count = phone_app_page_row_count(frame->page, frame->param, in);
    sync_frame_scroll(frame, row_count);

    // Never apply input intended for a vanished row to the page beneath it.
    if (prev_depth != app->depth || (layout_changed &&
        (frame->page == PHONE_PAGE_ROOT || frame->page == PHONE_PAGE_ADDONS_HUB))) {
        pressed = 0;
        app->hold_btn = 0;
    }

    if (app->stats_confirm_until_us && (in->now_us >= app->stats_confirm_until_us ||
        is_busy || (pressed & (GAME_PAD_UP | GAME_PAD_DOWN | GAME_PAD_CIRCLE)))) {
        app->stats_confirm_until_us = 0;
        app->dirty = true;
        if (pressed & GAME_PAD_CIRCLE)
            pressed &= ~GAME_PAD_CIRCLE;
    }

    // A running pad sequence owns Circle. Spawning and stat updates can finish in the background.
    if ((pressed & GAME_PAD_CIRCLE) &&
        (!in->busy_cheat_id || in->busy_cheat_id == PHONE_FEEDBACK_ID_MAX_STATS)) {
        app->mask_circle_until_release = true;
        if (nav_pop(app)) {
            PhoneNavFrame *pf = cur_frame(app);
            sync_frame_scroll(pf, phone_app_page_row_count(pf->page, pf->param, in));
            app->ui_revision++;
        } else {
            app->app_open = false;
            app->icon_focused = in->on_home_screen && (in->native_selected_app == PHONE_HIJACK_APP_IDX);
            app->focus_leave_until_us = 0u;
            app->dirty = true;
            app->ui_revision++;
            out.actions |= PHONE_ACT_CLOSED;
            out.hide_native_label = app->icon_focused;
        }
        out.ui_dirty = true;
        app->dirty = false;
        return out;
    }

    if (row_count > 0) {
        uint64_t interval = row_count > 10 && in->now_us >= app->hold_start_us + 900000u
                            ? 85000u : 130000u;
        if (repeat_fires(app, GAME_PAD_UP, buttons, pressed, in->now_us, 300000u, interval)) {
            frame->selected_row = (frame->selected_row + row_count - 1) % row_count;
            sync_frame_scroll(frame, row_count);
            app->dirty = true;
        } else if (repeat_fires(app, GAME_PAD_DOWN, buttons, pressed, in->now_us, 300000u, interval)) {
            frame->selected_row = (frame->selected_row + 1) % row_count;
            sync_frame_scroll(frame, row_count);
            app->dirty = true;
        }
    }

    int delta = 0;
    if (repeat_fires(app, GAME_PAD_LEFT, buttons, pressed, in->now_us, 250000u, 80000u))
        delta = -1;
    else if (repeat_fires(app, GAME_PAD_RIGHT, buttons, pressed, in->now_us, 250000u, 80000u))
        delta = +1;

    if (delta && row_count > PHONE_VISIBLE_ROWS &&
        (frame->page == PHONE_PAGE_VEH_CAT || frame->page == PHONE_PAGE_VEHICLES_HUB ||
         frame->page == PHONE_PAGE_CHEAT_CAT)) {
        frame->selected_row += delta * PHONE_VISIBLE_ROWS;
        sync_frame_scroll(frame, row_count);
        app->stats_confirm_until_us = 0;
        app->dirty = true;
    }
    bool confirm = (pressed & GAME_PAD_CROSS) != 0u;
    int sel = frame->selected_row;

    switch (frame->page) {
    case PHONE_PAGE_ROOT:
        if (confirm && sel >= 0 && sel < row_count) {
            switch ((RootItemId)(first_root_item(in) + sel)) {
            case ROOT_ITEM_INSTANT:     nav_push(app, PHONE_PAGE_CHEAT_CAT, VCHEAT_CAT_INSTANT); break;
            case ROOT_ITEM_VEHICLES:    nav_push(app, PHONE_PAGE_VEHICLES_HUB, 0); break;
            case ROOT_ITEM_PLAYER:      nav_push(app, PHONE_PAGE_CHEAT_CAT, VCHEAT_CAT_PLAYER); break;
            case ROOT_ITEM_WEAPONS:     nav_push(app, PHONE_PAGE_CHEAT_CAT, VCHEAT_CAT_WEAPONS); break;
            case ROOT_ITEM_WORLD:       nav_push(app, PHONE_PAGE_WORLD_HUB, 0); break;
            case ROOT_ITEM_ADDONS:      nav_push(app, PHONE_PAGE_ADDONS_HUB, 0); break;
            case ROOT_ITEM_SETTINGS:    nav_push(app, PHONE_PAGE_SETTINGS, 0); break;
            }
        }
        break;

    case PHONE_PAGE_FLYING_HUB:
        if (confirm) {
            if (sel == 0)      nav_push(app, PHONE_PAGE_FLY_CONTROLS, 0);
            else if (sel == 1) nav_push(app, PHONE_PAGE_FLY_TUNING, 0);
            else if (sel == 2) nav_push(app, PHONE_PAGE_FLY_PRESETS, 0);
        }
        break;

    case PHONE_PAGE_FLY_CONTROLS:
        if (confirm || delta != 0) {
            const FlyingCarsAddon *fl = &in->addons.fly;
            if (sel == 0) {
                if (confirm || (delta > 0 && !fl->enabled) || (delta < 0 && fl->enabled)) {
                    out.want_fly_enabled = confirm ? !fl->enabled : (delta > 0);
                    out.actions |= PHONE_ACT_FLY_TOGGLE;
                    app->dirty = true;
                }
            } else if (sel == 1) {
                if (!fl->cruise_active && (!fl->enabled || !fl->in_vehicle || fl->on_wheels))
                    break;
                if (confirm || (delta > 0 && !fl->cruise_active) || (delta < 0 && fl->cruise_active)) {
                    out.want_fly_cruise = confirm ? !fl->cruise_active : (delta > 0);
                    out.actions |= PHONE_ACT_FLY_CRUISE;
                    app->dirty = true;
                }
            } else if (sel == 2) {
                if (confirm || (delta > 0 && !fl->soft_landing) || (delta < 0 && fl->soft_landing)) {
                    out.want_fly_soft = confirm ? !fl->soft_landing : (delta > 0);
                    out.actions |= PHONE_ACT_FLY_SOFT;
                    app->dirty = true;
                }
            } else if (sel == 3) {
                if (confirm || (delta > 0 && !fl->npc_float) || (delta < 0 && fl->npc_float)) {
                    out.want_fly_npc = confirm ? !fl->npc_float : (delta > 0);
                    out.actions |= PHONE_ACT_FLY_NPC;
                    app->dirty = true;
                }
            }
        }
        break;

    case PHONE_PAGE_FLY_TUNING:
        if (sel >= 0 && sel <= 2 && delta != 0) {
            const FlyingCarsAddon *fl = &in->addons.fly;
            float cur = (sel == 0) ? fl->lift : (sel == 1 ? fl->thrust : fl->drag);
            float nv = round_step_05(cur + (float)delta * 0.05f);
            if (fabsf(nv - cur) > 0.001f) {
                if (sel == 0) out.want_fly_lift = nv;
                else if (sel == 1) out.want_fly_thrust = nv;
                else out.want_fly_drag = nv;
                out.actions |= PHONE_ACT_FLY_TUNING;
                app->dirty = true;
            }
        } else if (sel == 3 && confirm) {
            out.want_fly_lift = 1.0f;
            out.want_fly_thrust = 1.0f;
            out.want_fly_drag = 1.0f;
            out.actions |= PHONE_ACT_FLY_RESET;
            app->dirty = true;
        }
        break;

    case PHONE_PAGE_FLY_PRESETS:
        if (confirm) {
            const FlyingCarsPreset *pr = addons_flying_preset(sel);
            if (pr) {
                out.want_fly_lift = pr->lift;
                out.want_fly_thrust = pr->thrust;
                out.want_fly_drag = pr->drag;
                out.actions |= PHONE_ACT_FLY_TUNING;
                app->dirty = true;
            }
        }
        break;

    case PHONE_PAGE_VEHICLES_HUB:
        if (confirm) {
            if (sel == 0)
                nav_push(app, PHONE_PAGE_CHEAT_CAT, VCHEAT_CAT_VEH_ACTIONS);
            else if (sel >= 1 && sel <= vehicle_cat_count())
                nav_push(app, PHONE_PAGE_VEH_CAT, sel - 1);
        }
        break;

    case PHONE_PAGE_VEH_CAT:
        if (confirm && !is_busy) {
            const VehicleEntry *v = vehicle_cat_item(frame->param, sel);
            if (v) {
                out.requested_vehicle_id = v->id;
                out.actions |= PHONE_ACT_SPAWN_VEHICLE;
                app->dirty = true;
            }
        }
        break;

    case PHONE_PAGE_WORLD_HUB:
        if (confirm) {
            if (sel == 0)      nav_push(app, PHONE_PAGE_CHEAT_CAT, VCHEAT_CAT_WORLD_TIME);
            else if (sel == 1) nav_push(app, PHONE_PAGE_CHEAT_CAT, VCHEAT_CAT_SEASONS);
            else if (sel == 2) nav_push(app, PHONE_PAGE_DIRECT_CF, 0);
            else if (sel == 3) nav_push(app, PHONE_PAGE_CHEAT_CAT, VCHEAT_CAT_VANILLA_FILTERS);
        }
        break;

    case PHONE_PAGE_DIRECT_CF:
        if (sel == 0 && delta != 0) {
            int ns = in->direct_cf_strength + delta;
            if (ns < 1) ns = 1;
            if (ns > 10) ns = 10;
            if (ns != in->direct_cf_strength) {
                out.want_direct_cf_strength = ns;
                out.actions |= PHONE_ACT_DIRECT_CF_CHANGE;
                app->dirty = true;
            }
        } else if (sel >= 1 && sel <= direct_cf_count() && confirm) {
            int np = sel - 1;
            out.want_direct_cf_preset = np;
            if (np > 0 && in->direct_cf_strength <= 0)
                out.want_direct_cf_strength = 10;
            out.actions |= PHONE_ACT_DIRECT_CF_CHANGE;
            app->dirty = true;
        }
        break;

    case PHONE_PAGE_CHEAT_CAT:
        if (confirm && !is_busy) {
            int lead = cheat_cat_lead_rows(frame->param);
            const VanillaCheat *c = vanilla_cheat_in_cat((VanillaCheatCat)frame->param, sel - lead);
            if (sel < lead) {
                if (app->stats_confirm_until_us) {
                    app->stats_confirm_until_us = 0;
                    out.actions |= PHONE_ACT_MAX_STATS;
                } else {
                    app->stats_confirm_until_us = in->now_us + STATS_CONFIRM_US;
                }
                app->dirty = true;
            } else if (c) {
                out.requested_cheat_id = c->id;
                out.actions |= PHONE_ACT_RUN_CHEAT;
                app->dirty = true;
            }
        }
        break;

    case PHONE_PAGE_ADDONS_HUB:
        if (confirm) {
            AddonHubItem list[4];
            int cnt = addons_hub_list(&in->addons, list);
            if (sel >= 0 && sel < cnt) {
                if (list[sel] == ADDON_HUB_FLYING_CARS)      nav_push(app, PHONE_PAGE_FLYING_HUB, 0);
                else if (list[sel] == ADDON_HUB_PHYSIQUE)    nav_push(app, PHONE_PAGE_PHYSIQUE_HUB, 0);
                else if (list[sel] == ADDON_HUB_VIPATCH)     nav_push(app, PHONE_PAGE_VIPATCH_HUB, 0);
                else if (list[sel] == ADDON_HUB_PS5_PATCHES) nav_push(app, PHONE_PAGE_PS5PATCHES, 0);
            }
        }
        break;

    case PHONE_PAGE_PHYSIQUE_HUB:
        if (confirm || (sel == 3 && delta != 0)) {
            if (sel == 0 && confirm) {
                nav_push(app, PHONE_PAGE_PHYS_FAT, 0);
            } else if (sel == 1 && confirm) {
                nav_push(app, PHONE_PAGE_PHYS_MUSCLE, 0);
            } else if (sel == 2 && confirm) {
                nav_push(app, PHONE_PAGE_PHYS_SLIDERS_HUB, 0);
            } else if (sel == 3) {
                bool is_buff = strcmp(in->addons.phys.preset_mode, "buff") == 0;
                if (confirm || (delta > 0 && !is_buff) || (delta < 0 && is_buff)) {
                    out.phys_cmd = PHYS_CMD_PRESET_TOG;
                    out.want_phys_buff = confirm ? !is_buff : (delta > 0);
                    out.actions |= PHONE_ACT_PHYSIQUE_CMD;
                    app->dirty = true;
                }
            } else if (sel == 4 && confirm) {
                out.phys_cmd = PHYS_CMD_RESET;
                out.actions |= PHONE_ACT_PHYSIQUE_CMD;
                app->dirty = true;
            }
        }
        break;

    case PHONE_PAGE_PHYS_FAT:
        if (confirm && sel >= 0 && sel < PHYS_FAT_TIER_COUNT) {
            out.phys_cmd = PHYS_CMD_FAT_TIER;
            out.phys_idx = sel;
            out.actions |= PHONE_ACT_PHYSIQUE_CMD;
            app->dirty = true;
        }
        break;

    case PHONE_PAGE_PHYS_MUSCLE:
        if (confirm && sel >= 0 && sel < PHYS_MUSCLE_TIER_COUNT) {
            out.phys_cmd = PHYS_CMD_MUSCLE_TIER;
            out.phys_idx = sel;
            out.actions |= PHONE_ACT_PHYSIQUE_CMD;
            app->dirty = true;
        }
        break;

    case PHONE_PAGE_PHYS_SLIDERS_HUB:
        if (confirm && sel >= 0 && sel < PHYS_ZONE_COUNT)
            nav_push(app, PHONE_PAGE_PHYS_ZONE, sel);
        break;

    case PHONE_PAGE_PHYS_ZONE:
        if (confirm || delta != 0) {
            const PhysiqueSlider *sl = addons_phys_zone_slider(frame->param, sel);
            if (sl) {
                int d = delta != 0 ? delta : (confirm ? +1 : 0);
                float cur = in->addons.phys.body_set[sl->idx] ? in->addons.phys.body_cur[sl->idx] : 0.0f;
                float lo = sl->is_signed ? -5.0f : 0.0f;
                float nv = round_step_25(cur + (float)d * 0.25f, lo, 5.0f);
                if (!in->addons.phys.body_set[sl->idx] || fabsf(nv - cur) > 0.001f) {
                    out.phys_cmd = PHYS_CMD_BODY_SLIDER;
                    out.phys_idx = sl->idx;
                    out.phys_val = nv;
                    out.actions |= PHONE_ACT_PHYSIQUE_CMD;
                    app->dirty = true;
                }
            }
        }
        break;

    case PHONE_PAGE_VIPATCH_HUB:
        if (confirm) {
            ViPatchSubmenu subs[4];
            int cnt = addons_vipatch_submenus(&in->addons.vip, subs);
            if (sel >= 0 && sel < cnt)
                nav_push(app, PHONE_PAGE_VIPATCH_SUB, (int)subs[sel]);
        }
        break;

    case PHONE_PAGE_VIPATCH_SUB:
        if (!is_busy && (confirm || delta != 0)) {
            ViPatchItemId items[16];
            int cnt = addons_vipatch_items(&in->addons.vip, (ViPatchSubmenu)frame->param, items);
            if (sel >= 0 && sel < cnt) {
                ViPatchItemId it = items[sel];
                bool is_slider = (it == VIP_ITEM_FREECAM_SPEED || it == VIP_ITEM_FOV_TP ||
                                  it == VIP_ITEM_FOV_FP || it == VIP_ITEM_ULTRAWIDE ||
                                  it == VIP_ITEM_DISMEMBER || it == VIP_ITEM_CF_PRESET ||
                                  it == VIP_ITEM_CF_STRENGTH);
                if (addons_vipatch_item_is_info(&in->addons.vip, it)) {
                    // Boot-time patch status row: nothing to send.
                } else if (is_slider) {
                    int d = delta != 0 ? delta : (confirm ? +1 : 0);
                    if (d != 0) {
                        out.vipatch_item = it;
                        out.vipatch_delta = d;
                        out.actions |= PHONE_ACT_VIPATCH_CMD;
                        app->dirty = true;
                    }
                } else if (confirm) {
                    out.vipatch_item = it;
                    out.vipatch_delta = 0;
                    out.actions |= PHONE_ACT_VIPATCH_CMD;
                    app->dirty = true;
                }
            }
        }
        break;

    case PHONE_PAGE_PS5PATCHES:
        if (confirm && !is_busy) {
            Ps5PatchItemId items[8];
            int cnt = addons_ps5patches_items(&in->addons.ps5p, items);
            if (sel >= 0 && sel < cnt) {
                Ps5PatchItemId it = items[sel];
                if (it == PS5P_ITEM_FPS_COUNTER || it == PS5P_ITEM_ALL_WEAPONS || it == PS5P_ITEM_NEVER_DIE) {
                    out.ps5patch_item = it;
                    out.actions |= PHONE_ACT_PS5PATCH_CMD;
                    app->dirty = true;
                }
            }
        }
        break;

    case PHONE_PAGE_SETTINGS:
        if (confirm || delta != 0) {
            if (sel == 0) {
                if (confirm || (delta > 0 && !in->save_guard_enabled) || (delta < 0 && in->save_guard_enabled)) {
                    out.want_save_guard = confirm ? !in->save_guard_enabled : (delta > 0);
                    out.actions |= PHONE_ACT_SAVE_GUARD_TOG;
                    app->dirty = true;
                }
            } else if (sel == 1) {
                if (confirm || (delta > 0 && !in->cheat_unlock_enabled) || (delta < 0 && in->cheat_unlock_enabled)) {
                    out.want_cheat_unlock = confirm ? !in->cheat_unlock_enabled : (delta > 0);
                    out.actions |= PHONE_ACT_CHEAT_UNLOCK_TOG;
                    app->dirty = true;
                }
            }
        }
        break;

    default:
        break;
    }

    // Periodic telemetry refresh (~4 Hz on Flying Cars pages).
    if (is_flying_page(cur_frame(app)->page) &&
        in->now_us >= app->last_telemetry_draw_us &&
        (in->now_us - app->last_telemetry_draw_us) >= 250000u) {
        app->last_telemetry_draw_us = in->now_us;
        app->dirty = true;
    }

    if (app->dirty)
        app->ui_revision++;
    out.ui_dirty = app->dirty;
    app->dirty = false;
    return out;
}

static const char *fly_phase_label(const FlyingCarsAddon *fl)
{
    if (!fl->detected) return "Ready";
    if (!fl->enabled) return "Off";
    if (fl->cruise_active) return "Cruise";
    return fl->phase[0] ? fl->phase : "Armed";
}

uint32_t phone_app_build_ui(const PhoneApp *app,
                            const PhoneAppInput *in,
                            CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES],
                            uint32_t *out_circle_count,
                            CaveUiPoly polys[CAVE_UI_MAX_POLYS],
                            uint32_t *out_poly_count,
                            CaveUiSlot slots[CAVE_UI_MAX_SLOTS])
{
    if (out_circle_count) *out_circle_count = 0u;
    if (out_poly_count) *out_poly_count = 0u;
    if (circles) memset(circles, 0, sizeof(CaveUiEllipse) * CAVE_UI_MAX_CIRCLES);
    if (polys) memset(polys, 0, sizeof(CaveUiPoly) * CAVE_UI_MAX_POLYS);
    memset(slots, 0, sizeof(CaveUiSlot) * CAVE_UI_MAX_SLOTS);
    if (!app || !in || !app->phone_open)
        return 0u;

    int fid = app->font_id;

    // Mode A: Phone Home Screen ROUND "Cheats" icon seamlessly replacing News (A09).
    if (!app->app_open) {
        if (!app->on_home_screen)
            return 0u;

        float x1 = NEWS_DEF_X1, y1 = NEWS_DEF_Y1, x2 = NEWS_DEF_X2, y2 = NEWS_DEF_Y2;
        if (in->hijack_box[2] > in->hijack_box[0] + 20.0f &&
            in->hijack_box[3] > in->hijack_box[1] + 20.0f) {
            x1 = in->hijack_box[0];
            y1 = in->hijack_box[1];
            x2 = in->hijack_box[2];
            y2 = in->hijack_box[3];
        }
        float iw = x2 - x1;
        float ih = y2 - y1;

        bool any_active = (in->direct_toggles_mask != 0u) ||
                          (in->addons.fly.detected && in->addons.fly.enabled);
        // Vice coral-pink while idle, emerald once any direct toggle or Flying Cars is live.
        uint32_t outer_col = any_active ? 0x1F7A38u : 0xC2225Cu;
        uint32_t inner_col = any_active ? 0x2FB350u : 0xE83677u;

        uint32_t cc = 0u;
        if (circles) {
            if (app->icon_focused) {
                set_circle(&circles[cc++], x1 - 1.5f, y1 - 1.5f, iw + 3.0f, ih + 3.0f, 0xF5F5F7u, 1.0f);
                set_circle(&circles[cc++], x1 + 2.5f, y1 + 2.8f, iw - 5.0f, ih - 5.6f, outer_col, 1.0f);
                set_circle(&circles[cc++], x1 + 6.5f, y1 + 7.2f, iw - 13.0f, ih - 14.4f, inner_col, 1.0f);
            } else {
                set_circle(&circles[cc++], x1 - 0.5f, y1 - 0.5f, iw + 1.0f, ih + 1.0f, outer_col, 1.0f);
                set_circle(&circles[cc++], x1 + 4.0f, y1 + 4.5f, iw - 8.0f, ih - 9.0f, inner_col, 1.0f);
            }
        }
        if (out_circle_count) *out_circle_count = cc;

        // The glyph is pure vector geometry on the icon Shape, so the unfocused tile needs no
        // TextField at all; the cave hides every slot at or past the returned count.
        if (polys) {
            uint32_t pc = build_wand_polys(polys, x1, y1, iw, ih);
            if (out_poly_count) *out_poly_count = pc;
        }

        if (!app->icon_focused)
            return 0u;

        set_text(&slots[0], BOTTOM_PILL_X, BOTTOM_PILL_Y, BOTTOM_PILL_W, BOTTOM_PILL_H,
                 app->pill_font_id, "center", 30, "FFFFFF", "Cheats", false, 0u, 1.0f);
        slots[0].num[6] = BOTTOM_PILL_SCALEX;
        return 1u;
    }

    // Mode B: Full-Screen Native Settings-Style Multi-Level "Cheats" App (512 x 1024).
    const float sx = 20.0f;
    const float sw = 472.0f;
    const PhoneNavFrame *frame = cur_frame_const(app);
    PhonePageId page = frame->page;
    int param = frame->param;

    // Slot 0..2: Dark matte canvas + header + divider.
    set_box(&slots[0], 0.0f, 0.0f, 512.0f, 1024.0f, 0x0E0F13u, 0.99f);
    set_box(&slots[1], 0.0f, 0.0f, 512.0f, 162.0f, 0x16171Du, 1.0f);
    set_box(&slots[2], 0.0f, 162.0f, 512.0f, 2.0f, 0x2C2E38u, 1.0f);

    // Slot 3: Page title (size scaled gently for longer subcategory titles).
    const char *title = phone_app_page_title(page, param);
    size_t title_len = strlen(title);
    int title_sz = title_len >= 19 ? 28 : title_len >= 17 ? 31 : title_len >= 14 ? 36 : 42;
    set_text(&slots[3], sx + 4.0f, 68.0f, 340.0f, 64.0f, fid, "left", title_sz,
             "F5F5F7", title, false, 0u, 1.0f);

    int row_count = phone_app_page_row_count(page, param, in);
    int sel = frame->selected_row;
    if (sel < 0) sel = 0;
    if (row_count > 0 && sel >= row_count) sel = row_count - 1;
    int max_top = row_count - PHONE_VISIBLE_ROWS;
    if (max_top < 0) max_top = 0;
    int top = frame->scroll_top;
    if (top < 0) top = 0;
    if (top > max_top) top = max_top;

    // Slot 4: Header right-side row counter + status.
    bool is_busy = (in->busy_cheat_id != VCHEAT_ID_NONE || in->busy_vehicle_id != VEHICLE_ID_NONE);
    char hdr_r[96];
    const char *st_col = "8E919B";
    const char *st_txt = "Ready";
    bool stats_busy = in->busy_cheat_id == PHONE_FEEDBACK_ID_MAX_STATS;
    bool stats_row = page == PHONE_PAGE_CHEAT_CAT && param == VCHEAT_CAT_PLAYER && sel == 0;
    if (stats_busy) {
        st_txt = "Applying";
        st_col = "F59E0B";
    } else if (is_busy) {
        st_col = "F59E0B";
        st_txt = (in->busy_vehicle_id != VEHICLE_ID_NONE) ? "Spawning" : "Sending";
    } else if (is_flying_page(page)) {
        st_col = in->addons.fly.enabled ? "34C759" : "8E919B";
        st_txt = fly_phase_label(&in->addons.fly);
    } else if (in->direct_toggles_mask != 0u) {
        st_col = "34C759";
        st_txt = "Active";
    }
    snprintf(hdr_r, sizeof(hdr_r), "%d / %d<br><font size=\"22\" color=\"#%s\">%s</font>",
             (row_count > 0) ? (sel + 1) : 0, row_count, st_col, st_txt);
    set_text(&slots[4], 364.0f, 66.0f, 124.0f, 84.0f, fid, "right", 26,
             "A1A5B0", hdr_r, false, 0u, 1.0f);

    const float list_y = 180.0f;
    const float row_h = 114.0f;
    const float row_stride = 122.0f;
    const float row_w = sw - 16.0f;
    uint32_t slider_slot = 0u;
    uint32_t lights = 0u;
    const bool phys_active = in->addons.phys.modified_entries > 0;
    const bool flight_active = in->addons.fly.detected && in->addons.fly.enabled;

    AddonHubItem addon_items[4];
    int addon_cnt = (page == PHONE_PAGE_ADDONS_HUB) ? addons_hub_list(&in->addons, addon_items) : 0;
    ViPatchSubmenu vip_subs[4];
    int vip_sub_cnt = (page == PHONE_PAGE_VIPATCH_HUB) ? addons_vipatch_submenus(&in->addons.vip, vip_subs) : 0;
    ViPatchItemId vip_items[16];
    int vip_item_cnt = (page == PHONE_PAGE_VIPATCH_SUB)
                           ? addons_vipatch_items(&in->addons.vip, (ViPatchSubmenu)param, vip_items)
                           : 0;
    Ps5PatchItemId ps5p_items[8];
    int ps5p_cnt = (page == PHONE_PAGE_PS5PATCHES) ? addons_ps5patches_items(&in->addons.ps5p, ps5p_items) : 0;

    for (int v = 0; v < PHONE_VISIBLE_ROWS; ++v) {
        int r = top + v;
        if (r >= row_count)
            break;
        float ry = list_y + (float)v * row_stride;
        bool is_sel = (r == sel);

        set_box(&slots[5 + v], sx, ry, row_w, row_h, is_sel ? 0xECEEF2u : 0x17181Fu, 1.0f);

        const char *lcol = is_sel ? "111216" : "E5E7EB";
        const char *label = "";
        char val_txt[28] = "";
        bool pill_bg = false;
        int light = -1; // -1 for sections without an on/off state
        uint32_t pcol = 0x2B2D36u;
        const char *tcol = is_sel ? "111216" : "A1A5B0";
        bool is_slider = false;
        float slider_frac = 0.0f;
        bool use_compact_lbl = false;
        int label_size = 0; // 0 = standard or compact size

        switch (page) {
        case PHONE_PAGE_ROOT:
            switch ((RootItemId)(first_root_item(in) + r)) {
            case ROOT_ITEM_INSTANT:
                label = "Instant Cheats";
                snprintf(val_txt, sizeof(val_txt), "%d >", vanilla_cheat_cat_count(VCHEAT_CAT_INSTANT));
                break;
            case ROOT_ITEM_VEHICLES:
                label = "Vehicles";
                snprintf(val_txt, sizeof(val_txt), "%d >", vehicle_count());
                break;
            case ROOT_ITEM_PLAYER:
                label = "Player & Wanted";
                snprintf(val_txt, sizeof(val_txt), "%d >", cheat_cat_row_count(VCHEAT_CAT_PLAYER));
                break;
            case ROOT_ITEM_WEAPONS:
                label = "Weapons & Chaos";
                snprintf(val_txt, sizeof(val_txt), "%d >", vanilla_cheat_cat_count(VCHEAT_CAT_WEAPONS));
                break;
            case ROOT_ITEM_WORLD:
                label = "World & Filters";
                snprintf(val_txt, sizeof(val_txt), "4 >");
                break;
            case ROOT_ITEM_ADDONS: {
                AddonHubItem htmp[4];
                label = "Add-Ons";
                light = flight_active || phys_active || in->addons.vip.active_mask ||
                        in->addons.ps5p.fps_counter_visible;
                snprintf(val_txt, sizeof(val_txt), "%d >", addons_hub_list(&in->addons, htmp));
                break;
            }
            case ROOT_ITEM_SETTINGS:
                label = "Settings";
                light = in->save_guard_enabled || in->cheat_unlock_enabled;
                snprintf(val_txt, sizeof(val_txt), "2 >");
                break;
            }
            break;

        case PHONE_PAGE_FLYING_HUB:
            if (r == 0) {
                label = "Flight Controls";
                light = flight_active;
                snprintf(val_txt, sizeof(val_txt), "%d >",
                         phone_app_page_row_count(PHONE_PAGE_FLY_CONTROLS, 0, in));
            } else if (r == 1) {
                label = "Flight Tuning";
                snprintf(val_txt, sizeof(val_txt), "%d >",
                         phone_app_page_row_count(PHONE_PAGE_FLY_TUNING, 0, in));
            } else {
                label = "Flight Presets";
                snprintf(val_txt, sizeof(val_txt), "%d >", FLY_PRESET_COUNT);
            }
            break;

        case PHONE_PAGE_FLY_CONTROLS: {
            const FlyingCarsAddon *fl = &in->addons.fly;
            pill_bg = true;
            if (r == 0) {
                label = "Flying Cars";
                snprintf(val_txt, sizeof(val_txt), "%s", fl->enabled ? "On" : "Off");
                pcol = fl->enabled ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                tcol = fl->enabled ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
            } else if (r == 1) {
                label = "Cruise Control";
                if (fl->cruise_active) {
                    snprintf(val_txt, sizeof(val_txt), "%.0f", fl->speed_mps * 3.6f);
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                } else {
                    snprintf(val_txt, sizeof(val_txt), "Off");
                    pcol = is_sel ? 0xC8CCD6u : 0x2C2E38u;
                    tcol = is_sel ? "111216" : "A1A5B0";
                }
            } else if (r == 2) {
                label = "Soft Landing";
                snprintf(val_txt, sizeof(val_txt), "%s", fl->soft_landing ? "On" : "Off");
                pcol = fl->soft_landing ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                tcol = fl->soft_landing ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
            } else {
                label = "NPC Float";
                snprintf(val_txt, sizeof(val_txt), "%s", fl->npc_float ? "On" : "Off");
                pcol = fl->npc_float ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                tcol = fl->npc_float ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
            }
            break;
        }

        case PHONE_PAGE_FLY_TUNING:
            if (r <= 2) {
                const FlyingCarsAddon *fl = &in->addons.fly;
                static const char *const kTuneLbl[3] = { "Wing Lift", "Jet Thrust", "Air Drag" };
                float val = (r == 0) ? fl->lift : (r == 1 ? fl->thrust : fl->drag);
                label = kTuneLbl[r];
                snprintf(val_txt, sizeof(val_txt), "%.2fx", val);
                is_slider = true;
                slider_frac = clampf_pa((val - 0.25f) / 1.75f, 0.0f, 1.0f);
                tcol = is_sel ? "111216" : "D1D5DB";
            } else {
                label = "Reset Defaults";
                snprintf(val_txt, sizeof(val_txt), "Reset");
                pill_bg = true;
                pcol = is_sel ? 0x111216u : 0x2C2E38u;
                tcol = "F5F5F7";
            }
            break;

        case PHONE_PAGE_FLY_PRESETS: {
            const FlyingCarsPreset *pr = addons_flying_preset(r);
            if (pr) {
                label = pr->name;
                snprintf(val_txt, sizeof(val_txt), "%s", pr->badge);
                pill_bg = true;
                bool active = fabsf(in->addons.fly.lift - pr->lift) < 0.02f &&
                              fabsf(in->addons.fly.thrust - pr->thrust) < 0.02f &&
                              fabsf(in->addons.fly.drag - pr->drag) < 0.02f;
                pcol = active ? 0x157443u : (is_sel ? 0x111216u : 0x2C2E38u);
                tcol = "FFFFFF";
            }
            break;
        }

        case PHONE_PAGE_VEHICLES_HUB:
            if (r == 0) {
                label = "Vehicle Actions";
                snprintf(val_txt, sizeof(val_txt), "%d >", vanilla_cheat_cat_count(VCHEAT_CAT_VEH_ACTIONS));
            } else {
                int vc = r - 1;
                label = vehicle_cat_name(vc);
                use_compact_lbl = true;
                snprintf(val_txt, sizeof(val_txt), "%d >", vehicle_cat_item_count(vc));
            }
            break;

        case PHONE_PAGE_VEH_CAT: {
            const VehicleEntry *ve = vehicle_cat_item(param, r);
            if (ve) {
                label = ve->name;
                use_compact_lbl = true;
                pill_bg = true;
                if (in->busy_vehicle_id == ve->id) {
                    snprintf(val_txt, sizeof(val_txt), "...");
                    pcol = 0xD97706u;
                    tcol = "FFFFFF";
                } else if (app->feedback_vehicle_id == ve->id && in->now_us < app->feedback_until_us) {
                    snprintf(val_txt, sizeof(val_txt), "Done");
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                } else {
                    snprintf(val_txt, sizeof(val_txt), "Spawn");
                    pcol = is_sel ? 0x111216u : 0x2C2E38u;
                    tcol = "F5F5F7";
                }
            }
            break;
        }

        case PHONE_PAGE_WORLD_HUB:
            if (r == 0) {
                label = "Time & Weather";
                snprintf(val_txt, sizeof(val_txt), "%d >", vanilla_cheat_cat_count(VCHEAT_CAT_WORLD_TIME));
            } else if (r == 1) {
                label = "Seasons";
                snprintf(val_txt, sizeof(val_txt), "%d >", vanilla_cheat_cat_count(VCHEAT_CAT_SEASONS));
            } else if (r == 2) {
                label = "Color Filters";
                light = in->direct_cf_preset > 0;
                snprintf(val_txt, sizeof(val_txt), "%d >", direct_cf_count() - 1);
            } else {
                label = "Vanilla Filters";
                snprintf(val_txt, sizeof(val_txt), "%d >", vanilla_cheat_cat_count(VCHEAT_CAT_VANILLA_FILTERS));
            }
            break;

        case PHONE_PAGE_DIRECT_CF:
            if (r == 0) {
                int st = in->direct_cf_strength;
                if (st < 1) st = 1;
                if (st > 10) st = 10;
                label = "Strength";
                snprintf(val_txt, sizeof(val_txt), "%d%%", st * 10);
                is_slider = true;
                slider_frac = (float)(st - 1) / 9.0f;
                tcol = is_sel ? "111216" : "D1D5DB";
            } else {
                const DirectColorFilter *cf = direct_cf_preset(r - 1);
                if (cf) {
                    label = r == 1 ? "No Filter" : cf->name;
                    use_compact_lbl = true;
                    pill_bg = true;
                    bool active = (in->direct_cf_preset == r - 1);
                    snprintf(val_txt, sizeof(val_txt), "%s", active ? "Active" : "Set");
                    pcol = active ? 0x157443u : (is_sel ? 0x111216u : 0x2C2E38u);
                    tcol = "FFFFFF";
                }
            }
            break;

        case PHONE_PAGE_CHEAT_CAT: {
            int lead = cheat_cat_lead_rows(param);
            const VanillaCheat *c = vanilla_cheat_in_cat((VanillaCheatCat)param, r - lead);
            if (r < lead) {
                bool done = app->feedback_cheat_id == PHONE_FEEDBACK_ID_MAX_STATS &&
                            in->now_us < app->feedback_until_us;
                label = "Max Muscle & Stamina";
                label_size = 26; // the label field does not wrap, and this is wider than any cheat name
                pill_bg = true;
                snprintf(val_txt, sizeof(val_txt), "%s", stats_busy ? "..." :
                         app->stats_confirm_until_us ? "Apply?" : done ? "Done" : "Set");
                pcol = stats_busy || app->stats_confirm_until_us ? 0x994600u :
                       done ? 0x157443u : (is_sel ? 0x111216u : 0x2C2E38u);
                tcol = done ? "FFFFFF" : "F5F5F7";
            } else if (c) {
                label = c->name;
                if (c->id == VCHEAT_ID_HAUNERS_HAT && (in->addons.ps5p.installed_mask & PS5PF_ALL_WEAPONS))
                    label = "All Weapons+Trunk";
                use_compact_lbl = true;
                pill_bg = true;
                uint32_t tbit = (c->kind == VCHEAT_DIRECT_ACTION) ? vanilla_cheat_toggle_bit(c->action_id) : 0u;
                if (in->busy_cheat_id == c->id) {
                    snprintf(val_txt, sizeof(val_txt), "...");
                    pcol = 0xD97706u;
                    tcol = "FFFFFF";
                } else if (tbit != 0u) {
                    bool is_on = (in->direct_toggles_mask & tbit) != 0u;
                    snprintf(val_txt, sizeof(val_txt), "%s", is_on ? "On" : "Off");
                    pcol = is_on ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                    tcol = is_on ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
                } else if (app->feedback_cheat_id == c->id && in->now_us < app->feedback_until_us) {
                    snprintf(val_txt, sizeof(val_txt), "Done");
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                } else if (c->kind == VCHEAT_DIRECT_TABLE || c->kind == VCHEAT_DIRECT_ACTION) {
                    snprintf(val_txt, sizeof(val_txt), "Now");
                    pcol = is_sel ? 0x111216u : 0x2C2E38u;
                    tcol = "F5F5F7";
                } else {
                    snprintf(val_txt, sizeof(val_txt), "%s", c->is_toggle ? "Toggle" : "Run");
                    pcol = is_sel ? 0xC8CCD6u : 0x2C2E38u;
                    tcol = is_sel ? "111216" : "A1A5B0";
                }
            }
            break;
        }

        case PHONE_PAGE_ADDONS_HUB:
            if (r < addon_cnt) {
                if (addon_items[r] == ADDON_HUB_FLYING_CARS) {
                    label = "Flying Cars";
                    light = flight_active;
                    snprintf(val_txt, sizeof(val_txt), "%d >", FLY_HUB_SUBMENU_COUNT);
                } else if (addon_items[r] == ADDON_HUB_PHYSIQUE) {
                    label = "Physique";
                    light = phys_active;
                    snprintf(val_txt, sizeof(val_txt), "%d >",
                             phone_app_page_row_count(PHONE_PAGE_PHYSIQUE_HUB, 0, in));
                } else if (addon_items[r] == ADDON_HUB_VIPATCH) {
                    ViPatchSubmenu stmp[4];
                    label = "VI-Patch";
                    light = in->addons.vip.active_mask != 0;
                    snprintf(val_txt, sizeof(val_txt), "%d >", addons_vipatch_submenus(&in->addons.vip, stmp));
                } else {
                    Ps5PatchItemId ptmp[8];
                    label = "GTA VI Patches";
                    if (in->addons.ps5p.installed_mask & PS5PF_FPS_COUNTER)
                        light = in->addons.ps5p.fps_counter_visible;
                    snprintf(val_txt, sizeof(val_txt), "%d >", addons_ps5patches_items(&in->addons.ps5p, ptmp));
                }
            }
            break;

        case PHONE_PAGE_PHYSIQUE_HUB: {
            const PhysiqueAddon *ph = &in->addons.phys;
            if (r == 0) {
                label = "Fat Presets";
                light = strcmp(ph->fat_tier, "stock") != 0;
                snprintf(val_txt, sizeof(val_txt), "%d >", PHYS_FAT_TIER_COUNT);
            } else if (r == 1) {
                label = "Muscle Presets";
                light = strcmp(ph->muscle_tier, "stock") != 0;
                snprintf(val_txt, sizeof(val_txt), "%d >", PHYS_MUSCLE_TIER_COUNT);
            } else if (r == 2) {
                label = "Body Sliders";
                light = zone_modified(ph, -1);
                snprintf(val_txt, sizeof(val_txt), "%d >", PHYS_SLIDER_COUNT);
            } else if (r == 3) {
                bool is_buff = strcmp(ph->preset_mode, "buff") == 0;
                label = "Jason Buff Tag";
                use_compact_lbl = true;
                pill_bg = true;
                snprintf(val_txt, sizeof(val_txt), "%s", is_buff ? "Buff" : "Stock");
                pcol = is_buff ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                tcol = is_buff ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
            } else {
                label = "Reset All Body";
                use_compact_lbl = true;
                pill_bg = true;
                snprintf(val_txt, sizeof(val_txt), "%s", ph->modified_entries > 0u ? "Reset" : "Stock");
                pcol = is_sel ? 0x111216u : 0x2C2E38u;
                tcol = "F5F5F7";
            }
            break;
        }

        case PHONE_PAGE_PHYS_FAT: {
            const char *k = addons_phys_fat_tier_key(r);
            bool active = strcmp(in->addons.phys.fat_tier, k) == 0;
            label = (r == 0) ? "Stock (Reset Fat)" : addons_phys_fat_tier_label(r);
            use_compact_lbl = (r == 0);
            pill_bg = true;
            snprintf(val_txt, sizeof(val_txt), "%s", active ? "On" : (r == 0 ? "Reset" : "Set"));
            pcol = active ? 0x157443u : (is_sel ? 0x111216u : 0x2C2E38u);
            tcol = "FFFFFF";
            break;
        }

        case PHONE_PAGE_PHYS_MUSCLE: {
            const char *k = addons_phys_muscle_tier_key(r);
            bool active = strcmp(in->addons.phys.muscle_tier, k) == 0;
            label = (r == 0) ? "Stock (Reset)" : addons_phys_muscle_tier_label(r);
            use_compact_lbl = (r == 0);
            pill_bg = true;
            snprintf(val_txt, sizeof(val_txt), "%s", active ? "On" : (r == 0 ? "Reset" : "Set"));
            pcol = active ? 0x157443u : (is_sel ? 0x111216u : 0x2C2E38u);
            tcol = "FFFFFF";
            break;
        }

        case PHONE_PAGE_PHYS_SLIDERS_HUB:
            label = addons_phys_zone_label(r);
            light = zone_modified(&in->addons.phys, r);
            snprintf(val_txt, sizeof(val_txt), "%d >", addons_phys_zone_count(r));
            break;

        case PHONE_PAGE_PHYS_ZONE: {
            const PhysiqueSlider *sl = addons_phys_zone_slider(param, r);
            if (sl) {
                const PhysiqueAddon *ph = &in->addons.phys;
                bool is_set = ph->body_set[sl->idx];
                float val = is_set ? ph->body_cur[sl->idx] : 0.0f;
                label = sl->label;
                use_compact_lbl = true;
                if (!is_set)
                    snprintf(val_txt, sizeof(val_txt), "Stock");
                else if (sl->is_signed && val > 0.001f)
                    snprintf(val_txt, sizeof(val_txt), "+%.2f", (double)val);
                else
                    snprintf(val_txt, sizeof(val_txt), "%.2f", (double)val);
                if (is_sel) {
                    is_slider = true;
                    slider_frac = sl->is_signed
                                      ? clampf_pa((val + 5.0f) / 10.0f, 0.0f, 1.0f)
                                      : clampf_pa(val / 5.0f, 0.0f, 1.0f);
                    tcol = "111216";
                } else {
                    pill_bg = is_set;
                    pcol = 0x157443u;
                    tcol = is_set ? "FFFFFF" : "A1A5B0";
                }
            }
            break;
        }

        case PHONE_PAGE_VIPATCH_HUB:
            if (r < vip_sub_cnt) {
                ViPatchItemId itmp[16];
                int ic = addons_vipatch_items(&in->addons.vip, vip_subs[r], itmp);
                switch (vip_subs[r]) {
                case VIP_SUB_CAMERA:       label = "Camera & Fun";     break;
                case VIP_SUB_VISUALS:      label = "Visuals";          break;
                case VIP_SUB_COLOR_FILTER: label = "VI-Patch Filters"; break;
                case VIP_SUB_GORE_WORLD:   label = "Gore & World";     break;
                }
                snprintf(val_txt, sizeof(val_txt), "%d >", ic);
            }
            break;

        case PHONE_PAGE_VIPATCH_SUB:
            if (r < vip_item_cnt) {
                const ViPatchAddon *vp = &in->addons.vip;
                ViPatchItemId it = vip_items[r];
                use_compact_lbl = true;
                switch (it) {
                case VIP_ITEM_FIRST_PERSON:
                    label = "First Person";
                    pill_bg = true;
                    snprintf(val_txt, sizeof(val_txt), "Toggle");
                    pcol = is_sel ? 0x111216u : 0x2C2E38u;
                    tcol = "F5F5F7";
                    break;
                case VIP_ITEM_FREECAM_TOG:
                    label = "Freecam";
                    pill_bg = true;
                    snprintf(val_txt, sizeof(val_txt), "%s", vp->freecam_on ? "On" : "Off");
                    pcol = vp->freecam_on ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                    tcol = vp->freecam_on ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
                    break;
                case VIP_ITEM_FREECAM_SPEED:
                    label = "Freecam Speed";
                    snprintf(val_txt, sizeof(val_txt), "%.1f", vp->freecam_speed);
                    is_slider = true;
                    slider_frac = clampf_pa((vp->freecam_speed - 0.5f) / 63.5f, 0.0f, 1.0f);
                    tcol = is_sel ? "111216" : "D1D5DB";
                    break;
                case VIP_ITEM_NO_CLOTHING:
                    label = "No Clothing";
                    pill_bg = true;
                    snprintf(val_txt, sizeof(val_txt), "Toggle");
                    pcol = is_sel ? 0x111216u : 0x2C2E38u;
                    tcol = "F5F5F7";
                    break;
                case VIP_ITEM_FOV_TP:
                    label = "3rd Person FOV";
                    snprintf(val_txt, sizeof(val_txt), "%u%%", vp->fov_tp_pct);
                    is_slider = true;
                    slider_frac = clampf_pa(((float)vp->fov_tp_pct - 30.0f) / 370.0f, 0.0f, 1.0f);
                    tcol = is_sel ? "111216" : "D1D5DB";
                    break;
                case VIP_ITEM_FOV_FP:
                    label = "1st Person FOV";
                    if (vp->fov_fp_row == 0u)
                        snprintf(val_txt, sizeof(val_txt), "Off");
                    else
                        snprintf(val_txt, sizeof(val_txt), "%u%%", 30u + 5u * vp->fov_fp_row);
                    is_slider = true;
                    slider_frac = clampf_pa((float)vp->fov_fp_row / 74.0f, 0.0f, 1.0f);
                    tcol = is_sel ? "111216" : "D1D5DB";
                    break;
                case VIP_ITEM_GYRO:
                case VIP_ITEM_NO_VIGNETTE:
                case VIP_ITEM_NO_DARK_EDGES:
                case VIP_ITEM_NO_DOF:
                case VIP_ITEM_NO_LENS_FLARE:
                case VIP_ITEM_NO_MOTION_BLUR:
                case VIP_ITEM_NO_BLOOM:
                case VIP_ITEM_NO_CAM_SHAKE:
                case VIP_ITEM_GORE_DEAD:
                case VIP_ITEM_UNCENSORED: {
                    uint32_t bit = 0u;
                    if (it == VIP_ITEM_GYRO)                { label = "Gyro Aim";         bit = VIPF_GYRO; }
                    else if (it == VIP_ITEM_NO_VIGNETTE)    { label = "No Vignette";      bit = VIPF_NO_VIGNETTE; }
                    else if (it == VIP_ITEM_NO_DARK_EDGES)  { label = "No Dark Edges";    bit = VIPF_NO_DARK_EDGES; }
                    else if (it == VIP_ITEM_NO_DOF)         { label = "No Depth of Field";  bit = VIPF_NO_DOF; }
                    else if (it == VIP_ITEM_NO_LENS_FLARE)  { label = "No Lens Flare";    bit = VIPF_NO_LENS_FLARE; }
                    else if (it == VIP_ITEM_NO_MOTION_BLUR) { label = "No Motion Blur";   bit = VIPF_NO_MOTION_BLUR; }
                    else if (it == VIP_ITEM_NO_BLOOM)       { label = "No Bloom";         bit = VIPF_NO_BLOOM; }
                    else if (it == VIP_ITEM_NO_CAM_SHAKE)   { label = "No Camera Shake";     bit = VIPF_NO_CAM_SHAKE; }
                    else if (it == VIP_ITEM_GORE_DEAD)      { label = "Gore Dead Bodies"; bit = VIPF_GORE_DEAD; }
                    else                                    { label = "Uncensored";       bit = VIPF_UNCENSORED; }
                    bool on = (vp->active_mask & bit) != 0u;
                    pill_bg = true;
                    snprintf(val_txt, sizeof(val_txt), "%s", on ? "On" : "Off");
                    pcol = on ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                    tcol = on ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
                    break;
                }
                case VIP_ITEM_ULTRAWIDE:
                    label = "Ultrawide";
                    pill_bg = true;
                    snprintf(val_txt, sizeof(val_txt), "%s",
                             vp->ultrawide == 2u ? "32:9" : (vp->ultrawide == 1u ? "21:9" : "Off"));
                    pcol = vp->ultrawide ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                    tcol = vp->ultrawide ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
                    break;
                case VIP_ITEM_FPS_INFO:
                    label = "Frame Rate";
                    pill_bg = true;
                    if (vp->installed_mask & VIPF_60FPS)
                        snprintf(val_txt, sizeof(val_txt), "%s", (vp->installed_mask & VIPF_120HZ) ? "60/120" : "60 FPS");
                    else if (vp->installed_mask & VIPF_40FPS)
                        snprintf(val_txt, sizeof(val_txt), "%s", (vp->installed_mask & VIPF_120HZ) ? "40/120" : "40 FPS");
                    else
                        snprintf(val_txt, sizeof(val_txt), "120 Hz");
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                    break;
                case VIP_ITEM_RESOLUTION:
                    label = "Resolution";
                    pill_bg = true;
                    snprintf(val_txt, sizeof(val_txt), "%s", (vp->installed_mask & VIPF_1080P) ? "1080p" : "720p");
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                    break;
                case VIP_ITEM_PRO_PRESET:
                    label = "PS5 Pro Preset";
                    pill_bg = true;
                    snprintf(val_txt, sizeof(val_txt), "%s", (vp->installed_mask & VIPF_PRO_TAA) ? "TAA" : "PSSR");
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                    break;
                case VIP_ITEM_MANDY:
                case VIP_ITEM_SKIP_INTRO:
                case VIP_ITEM_CLOSE_FIX:
                case VIP_ITEM_HIDDEN_SETTINGS:
                    label = (it == VIP_ITEM_MANDY)        ? "Mandy for Lucia" :
                            (it == VIP_ITEM_SKIP_INTRO)   ? "Skip Intro Logos" :
                            (it == VIP_ITEM_CLOSE_FIX)    ? "Close Game Fix" : "Hidden Settings";
                    pill_bg = true;
                    snprintf(val_txt, sizeof(val_txt), "On");
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                    break;
                case VIP_ITEM_DISMEMBER:
                    label = "Dismemberment";
                    snprintf(val_txt, sizeof(val_txt), "%u%%", vp->dismember_pct);
                    is_slider = true;
                    slider_frac = clampf_pa((float)vp->dismember_pct / 100.0f, 0.0f, 1.0f);
                    tcol = is_sel ? "111216" : "D1D5DB";
                    break;
                case VIP_ITEM_WEATHER_FIX:
                    label = (vp->installed_mask & VIPF_WEATHER_CLASSIC) ? "Weather Classic" : "Weather Fix";
                    pill_bg = true;
                    snprintf(val_txt, sizeof(val_txt), "On");
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                    break;
                case VIP_ITEM_CF_PRESET:
                    label = addons_vipatch_cf_name(vp->cf_preset);
                    pill_bg = true;
                    snprintf(val_txt, sizeof(val_txt), "%u/%d", vp->cf_preset, VIPATCH_CF_COUNT - 1);
                    pcol = vp->cf_preset ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                    tcol = vp->cf_preset ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
                    break;
                case VIP_ITEM_CF_STRENGTH:
                    label = "Filter Strength";
                    if (vp->cf_strength == 0u) snprintf(val_txt, sizeof(val_txt), "Auto");
                    else snprintf(val_txt, sizeof(val_txt), "%u%%", vp->cf_strength * 10u);
                    is_slider = true;
                    slider_frac = clampf_pa((float)vp->cf_strength / 10.0f, 0.0f, 1.0f);
                    tcol = is_sel ? "111216" : "D1D5DB";
                    break;
                default:
                    break;
                }
            }
            break;

        case PHONE_PAGE_PS5PATCHES:
            if (r < ps5p_cnt) {
                const Ps5PatchesAddon *pp = &in->addons.ps5p;
                use_compact_lbl = true;
                pill_bg = true;
                switch (ps5p_items[r]) {
                case PS5P_ITEM_FPS_COUNTER:
                    label = "FPS Counter";
                    snprintf(val_txt, sizeof(val_txt), "%s", pp->fps_counter_visible ? "On" : "Off");
                    pcol = pp->fps_counter_visible ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                    tcol = pp->fps_counter_visible ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
                    break;
                case PS5P_ITEM_ALL_WEAPONS:
                    label = "All Weapons+Trunk";
                    snprintf(val_txt, sizeof(val_txt), "Run");
                    pcol = is_sel ? 0x111216u : 0x2C2E38u;
                    tcol = "F5F5F7";
                    break;
                case PS5P_ITEM_NEVER_DIE:
                    label = (pp->installed_mask & PS5PF_NEVER_DIE_ARMOR) ? "Armor + Never Die" : "Never Die";
                    snprintf(val_txt, sizeof(val_txt),
                             (pp->installed_mask & PS5PF_NEVER_DIE_TOG) ? "Toggle" : "Run");
                    pcol = is_sel ? 0x111216u : 0x2C2E38u;
                    tcol = "F5F5F7";
                    break;
                case PS5P_ITEM_STORY_CHEATS:
                    label = "Mission AutoSaves";
                    snprintf(val_txt, sizeof(val_txt), "On");
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                    break;
                case PS5P_ITEM_CLOSE_FIX:
                    label = "Close Game Fix";
                    snprintf(val_txt, sizeof(val_txt), "On");
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                    break;
                case PS5P_ITEM_FPS_PRESET:
                    label = "FPS Preset";
                    snprintf(val_txt, sizeof(val_txt), "%s",
                             (pp->installed_mask & PS5PF_FPS_60) ? "60 FPS" :
                             (pp->installed_mask & PS5PF_FPS_40) ? "40 FPS" : "30 FPS");
                    pcol = 0x157443u;
                    tcol = "FFFFFF";
                    break;
                default:
                    break;
                }
            }
            break;

        case PHONE_PAGE_SETTINGS:
            pill_bg = true;
            if (r == 0) {
                label = "AutoSave Guard";
                snprintf(val_txt, sizeof(val_txt), "%s", in->save_guard_enabled ? "On" : "Off");
                pcol = in->save_guard_enabled ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                tcol = in->save_guard_enabled ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
            } else {
                label = "Unlock All Cheats";
                use_compact_lbl = true;
                snprintf(val_txt, sizeof(val_txt), "%s", in->cheat_unlock_enabled ? "On" : "Off");
                pcol = in->cheat_unlock_enabled ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                tcol = in->cheat_unlock_enabled ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
            }
            break;

        default:
            break;
        }

        // Slots 10..14: Row label
        float ly = is_slider ? (ry + 12.0f) : (ry + 33.0f);
        int lsize = label_size > 0 ? label_size : (use_compact_lbl ? 32 : 34);
        // Long catalog names must fit the single-line Scaleform field. Leave a
        // separate gutter for state so a section always keeps its count and arrow.
        size_t len = strlen(label);
        int fit = len >= 20 ? 25 : len >= 18 ? 27 : len >= 16 ? 29 : len >= 14 ? 32 : 34;
        if (lsize > fit) lsize = fit;
        float inset = 0.0f;
        if (light >= 0 && circles) {
            set_circle(&circles[lights++], sx + 15.0f, ry + 49.0f, 15.0f, 17.0f,
                       light ? LIGHT_ON : LIGHT_OFF, 1.0f);
            inset = 24.0f;
            if (len >= 13 && lsize > 30) lsize = 30;
        }
        ly += (34 - lsize) * 0.55f;
        set_text(&slots[10 + v], sx + 18.0f + inset, ly, 294.0f - inset, 54.0f, fid, "left",
                 lsize, lcol, label, false, 0u, 1.0f);

        // Slots 15..19: Right-side value pill or slider readout + Slots 20..25: slider track/fill
        if (is_slider) {
            set_text(&slots[15 + v], sx + 312.0f, ry + 12.0f, 128.0f, 50.0f, fid, "right", 32,
                     tcol, val_txt, false, 0u, 1.0f);
            if (slider_slot < 3u) {
                float bar_w = row_w - 36.0f;
                float fill_w = 10.0f + clampf_pa(slider_frac, 0.0f, 1.0f) * (bar_w - 10.0f);
                uint32_t trk_col = is_sel ? 0xC5C9D3u : 0x2C2E38u;
                uint32_t fil_col = is_sel ? 0x16171Du : 0xE5E7EBu;
                set_box(&slots[20u + slider_slot], sx + 18.0f, ry + 76.0f, bar_w, 16.0f, trk_col, 1.0f);
                set_box(&slots[23u + slider_slot], sx + 18.0f, ry + 76.0f, fill_w, 16.0f, fil_col, 1.0f);
                slider_slot++;
            }
        } else {
            int value_size = strlen(val_txt) >= 6 ? 26 : 30;
            set_text(&slots[15 + v], sx + 326.0f, ry + 26.0f, 114.0f, 62.0f, fid, "center", value_size,
                     tcol, val_txt, pill_bg, pcol, 1.0f);
        }
    }

    if (out_circle_count) *out_circle_count = lights;

    // Slots 26..27: Scrollbar when rows > 5.
    if (row_count > PHONE_VISIBLE_ROWS) {
        float sb_h = (float)PHONE_VISIBLE_ROWS * row_stride - 8.0f;
        float thumb_h = sb_h * ((float)PHONE_VISIBLE_ROWS / (float)row_count);
        if (thumb_h < 36.0f) thumb_h = 36.0f;
        float thumb_y = list_y + (sb_h - thumb_h) * ((float)top / (float)max_top);
        set_box(&slots[26], sx + sw - 8.0f, list_y, 6.0f, sb_h, 0x262830u, 1.0f);
        set_box(&slots[27], sx + sw - 8.0f, thumb_y, 6.0f, thumb_h, 0xA1A5B0u, 1.0f);
    }

    // Slot 28: Divider above footer.
    set_box(&slots[28], 0.0f, 798.0f, 512.0f, 2.0f, 0x2C2E38u, 1.0f);

    // Slot 29: Live status / telemetry strip.
    char tele[96];
    bool flight_needed = page == PHONE_PAGE_FLY_CONTROLS && sel == 1 &&
        !in->addons.fly.cruise_active && (!flight_active || !in->addons.fly.in_vehicle || in->addons.fly.on_wheels);
    bool info_only = (page == PHONE_PAGE_VIPATCH_SUB && sel < vip_item_cnt &&
                      addons_vipatch_item_is_info(&in->addons.vip, vip_items[sel])) ||
                     (page == PHONE_PAGE_PS5PATCHES && sel < ps5p_cnt && ps5p_items[sel] >= PS5P_ITEM_STORY_CHEATS);
    if (stats_busy) {
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 27,
                 "F59E0B", "Updating both characters...", true, 0x16171Du, 1.0f);
    } else if (stats_row && !is_busy) {
        bool done = app->feedback_cheat_id == PHONE_FEEDBACK_ID_MAX_STATS &&
                    in->now_us < app->feedback_until_us && !app->stats_confirm_until_us;
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 26,
                 done ? "34C759" : "FFBE62", done ? "Save to keep your new stats" :
                 "Sets both players to Low weight", true, 0x16171Du, 1.0f);
    } else if (info_only) {
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 26,
                 "D1D5DB", "Installed at game start", true, 0x16171Du, 1.0f);
    } else if (flight_needed) {
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 26,
                 "FFBE62", "Take off to use cruise control", true, 0x16171Du, 1.0f);
    } else if (is_flying_page(page) && in->addons.fly.detected) {
        snprintf(tele, sizeof(tele), "%.0f km/h  |  Alt %.0fm",
                 in->addons.fly.speed_mps * 3.6f, in->addons.fly.altitude_m);
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 30,
                 "E5E7EB", tele, true, 0x16171Du, 1.0f);
    } else if (is_physique_page(page) && in->addons.phys.detected) {
        if (!in->addons.phys.heap_scanned || in->addons.phys.float_slots == 0u) {
            snprintf(tele, sizeof(tele), "Load save to scan body pool");
            set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 26,
                     "F59E0B", tele, true, 0x16171Du, 1.0f);
        } else if (page == PHONE_PAGE_PHYSIQUE_HUB && sel < 2) {
            snprintf(tele, sizeof(tele), "Current %s: %s", sel ? "muscle" : "fat",
                     sel ? in->addons.phys.muscle_tier : in->addons.phys.fat_tier);
            set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 26,
                     "D1D5DB", tele, true, 0x16171Du, 1.0f);
        } else {
            snprintf(tele, sizeof(tele), "Change outfit in Wardrobe to apply");
            set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 24,
                     "34C759", tele, true, 0x16171Du, 1.0f);
        }
    } else if (in->busy_vehicle_id != VEHICLE_ID_NONE) {
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 28,
                 "F59E0B", "Spawning Vehicle...", true, 0x16171Du, 1.0f);
    } else if (in->busy_cheat_id != VCHEAT_ID_NONE) {
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 28,
                 "F59E0B", "Entering Cheat Code...", true, 0x16171Du, 1.0f);
    } else if (page == PHONE_PAGE_SETTINGS) {
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 25,
                 "D1D5DB", sel ? "Unlocks codes for this session" : "Clears the cheat save block",
                 true, 0x16171Du, 1.0f);
    } else if (in->save_guard_enabled && in->cheat_unlock_enabled) {
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 26,
                 "34C759", "Save Guard ON  |  Cheats Unlocked", true, 0x16171Du, 1.0f);
    } else if (in->save_guard_enabled) {
        snprintf(tele, sizeof(tele), "%s",
                 in->save_guard_clears > 0u ? "AutoSave Guard: ON (Protected)" : "AutoSave Guard: ON");
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 28,
                 "34C759", tele, true, 0x16171Du, 1.0f);
    } else if (in->cheat_unlock_enabled) {
        snprintf(tele, sizeof(tele), "Cheats Unlocked (%u/61 RAM)",
                 (unsigned)(in->cheat_unlock_count > 0u ? in->cheat_unlock_count : 61u));
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 28,
                 "34C759", tele, true, 0x16171Du, 1.0f);
    } else {
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 26,
                 "8E919B", "Save Guard: Off  (See Settings)", true, 0x16171Du, 1.0f);
    }

    // Slot 30: Context-aware controls footer bar.
    const char *hint = "X Select   O Back";
    if (page == PHONE_PAGE_ROOT)
        hint = "X Open   O Close";
    else if (info_only || flight_needed)
        hint = "O Back";
    else if (app->stats_confirm_until_us)
        hint = "X Confirm   O Cancel";
    else if (stats_row)
        hint = "X Review   O Back";
    else if (page == PHONE_PAGE_VEHICLES_HUB)
        hint = row_count > PHONE_VISIBLE_ROWS ? "X Open   L/R Page   O Back" : "X Open   O Back";
    else if (page == PHONE_PAGE_CHEAT_CAT && row_count > PHONE_VISIBLE_ROWS)
        hint = "X Use   L/R Page   O Back";
    else if (page == PHONE_PAGE_SETTINGS || page == PHONE_PAGE_FLY_CONTROLS)
        hint = "X / L-R Toggle   O Back";
    else if (page == PHONE_PAGE_FLY_TUNING || page == PHONE_PAGE_DIRECT_CF ||
             page == PHONE_PAGE_VIPATCH_SUB || page == PHONE_PAGE_PHYS_ZONE)
        hint = "X Select   L/R Adjust   O Back";
    else if (page == PHONE_PAGE_VEH_CAT)
        hint = row_count > PHONE_VISIBLE_ROWS ? "X Spawn   L/R Page   O Back" : "X Spawn   O Back";
    else if (page == PHONE_PAGE_CHEAT_CAT)
        hint = "X Activate   O Back";
    set_text(&slots[30], sx, 896.0f, sw, 62.0f, fid, "center", 26,
             "A1A5B0", hint, true, 0x16171Du, 1.0f);

    return 31u;
}
