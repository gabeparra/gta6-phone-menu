#include "phone_app.h"
#include "stream_trigger.h"
#include "prop_builds.h"
#include "teleports.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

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
#define HOME_REFRESH_US UINT64_C(250000)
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
    case PHONE_PAGE_STREAM:       return "Stream Effects";
    case PHONE_PAGE_POWERS_HUB:   return "Powers (Beta)";
    case PHONE_PAGE_POWERS_SELF:  return "Self Powers";
    case PHONE_PAGE_POWERS_VEH:   return "Vehicle Powers";
    case PHONE_PAGE_POWERS_COMBAT: return "Combat & Physics";
    case PHONE_PAGE_POWERS_WORLD: return "World & Time";
    case PHONE_PAGE_POWERS_CHAOS: return "Chaos & Teleport";
    case PHONE_PAGE_POWERS_MODELS: return "Models & Peds";
    case PHONE_PAGE_POWERS_GARAGE: return "Garage & Tuning";
    case PHONE_PAGE_POWERS_CAMERA: return "Camera & Visuals";
    case PHONE_PAGE_POWERS_GUNS: return "Fun Guns";
    case PHONE_PAGE_POWERS_SQUAD: return "QoL & Squad";
    case PHONE_PAGE_PROPS: return "Props & Ramps";
    case PHONE_PAGE_TELEPORTS: return "Teleports & Maps";
    case PHONE_PAGE_MODULES: return "Modules & Alerts";
    default:                      return "Cheats";
    }
}

// Three switches precede the effects. Keep display, footer and confirmation in the
// same order, even when the only available action is the plane.
static int stream_rows(const PhoneAppInput *in, StreamId *rows)
{
    if (!in) return 0;
    int n = 3;
    if (rows) rows[0] = rows[1] = rows[2] = FX_NONE;
    for (int i = 0; i < FX_CLEAR; ++i) {
        StreamId id = i == 0 ? FX_CLEAR : (StreamId)i;
        if (!stream_available(&in->stream, id)) continue;
        if (rows) rows[n] = id;
        ++n;
    }
    return n;
}

static StreamId stream_row(const PhoneAppInput *in, int row)
{
    StreamId rows[FX_COUNT + 2];
    int count = stream_rows(in, rows);
    return row >= 0 && row < count ? rows[row] : FX_NONE;
}

typedef struct { CreatorAction op; const char *label; } CreatorRow;
static const CreatorRow prop_rows[] = {
    {CREATOR_SPAWN, NULL}, {CREATOR_DELETE_LAST, "Delete last prop"}, {CREATOR_CLEAR, "Clear props"},
    {CREATOR_SAVE_BUILD, "Save build"}, {CREATOR_LOAD, "Load build"}, {CREATOR_DELETE_BUILD, "Delete build"}
};
static const CreatorRow teleport_rows[] = {
    {CREATOR_PRESET, NULL}, {CREATOR_SAVE_POINT, "Save location"},
    {CREATOR_SAVED, "Go to location"}, {CREATOR_DELETE_POINT, "Delete location"}
};
static const CreatorRow module_rows[] = {
    {CREATOR_ALLOW_PROPS, "Allow Remote Props"}, {CREATOR_ALLOW_TP, "Allow Remote Teleports"},
    {CREATOR_BANNER, "Test alert"}, {CREATOR_CUE, "Play cue"}
};
#define ROWS(a) (int)(sizeof(a) / sizeof((a)[0]))

static const CreatorRow *creator_row(PhonePageId page, int row)
{
    if (row < 0) return NULL;
    if (page == PHONE_PAGE_PROPS && row < ROWS(prop_rows)) return prop_rows + row;
    if (page == PHONE_PAGE_TELEPORTS && row < ROWS(teleport_rows)) return teleport_rows + row;
    if (page == PHONE_PAGE_MODULES && row < ROWS(module_rows)) return module_rows + row;
    return NULL;
}

static void creator_input(PhoneApp *app, const PhoneAppInput *in, CreatorAction op,
                          int delta, bool confirm, PhoneAppOutput *out)
{
    int *choice = NULL, n = 0, value = 0;
    switch (op) {
    case CREATOR_SPAWN: choice = &app->prop; n = PROP_COUNT; break;
    case CREATOR_PRESET: choice = &app->place; n = PLACE_COUNT; break;
    case CREATOR_SAVE_BUILD: case CREATOR_LOAD: case CREATOR_DELETE_BUILD:
        choice = &app->build_slot; n = PROP_SLOTS; break;
    case CREATOR_SAVE_POINT: case CREATOR_SAVED: case CREATOR_DELETE_POINT:
        choice = &app->location_slot; n = TELEPORT_SLOTS; break;
    case CREATOR_BANNER: choice = &app->banner; n = BANNER_COUNT; break;
    case CREATOR_CUE: choice = &app->cue; n = CUE_COUNT; break;
    case CREATOR_ALLOW_PROPS: case CREATOR_ALLOW_TP:
        value = op == CREATOR_ALLOW_PROPS ? !in->stream.allow_remote_props : !in->stream.allow_remote_teleports;
        if (delta) { confirm = true; value = delta > 0; }
        break;
    default: break;
    }
    if (choice) {
        if (delta) {
            *choice = (*choice + n + delta) % n;
            app->dirty = true;
        }
        value = *choice + (choice == &app->build_slot || choice == &app->location_slot);
    }
    if (confirm) {
        out->actions |= PHONE_ACT_POWER_CMD;
        out->power_cmd = POWER_CMD_CREATOR;
        out->creator_cmd = op;
        out->power_val = value;
    }
}

// Existing rows keep their original indices. The catalog drives all new rows.
static const struct { PhonePageId page; int original; } power_pages[PG_COUNT] = {
    [PG_SELF] = {PHONE_PAGE_POWERS_SELF, 6}, [PG_VEH] = {PHONE_PAGE_POWERS_VEH, 5},
    [PG_COMBAT] = {PHONE_PAGE_POWERS_COMBAT, 0}, [PG_WORLD] = {PHONE_PAGE_POWERS_WORLD, 3},
    [PG_CHAOS] = {PHONE_PAGE_POWERS_CHAOS, 5},
    [PG_MODELS] = {PHONE_PAGE_POWERS_MODELS, 0}, [PG_GARAGE] = {PHONE_PAGE_POWERS_GARAGE, 1},
    [PG_CAMERA] = {PHONE_PAGE_POWERS_CAMERA, 0}, [PG_GUNS] = {PHONE_PAGE_POWERS_GUNS, 0},
    [PG_SQUAD] = {PHONE_PAGE_POWERS_SQUAD, 0},
    [PG_PROPS] = {PHONE_PAGE_PROPS, ROWS(prop_rows)},
    [PG_TELEPORTS] = {PHONE_PAGE_TELEPORTS, ROWS(teleport_rows)},
    [PG_MODULES] = {PHONE_PAGE_MODULES, ROWS(module_rows) + 1}
};

static StreamPower power_at(PhonePageId page, int row, int *count)
{
    for (PowerGroup g = 0; g < PG_COUNT; ++g) {
        if (power_pages[g].page != page) continue;
        int n = power_pages[g].original;
        for (StreamPower i = 0; i < SP_COUNT; ++i)
            if (stream_power_specs[i].group == g && n++ == row) return i;
        if (count) *count = n;
        break;
    }
    return SP_COUNT;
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
        return (in && in->powers.available) ? 4 : 3;
    case PHONE_PAGE_STREAM:
        return stream_rows(in, NULL);
    case PHONE_PAGE_POWERS_HUB:
        return (in && in->powers.available) ? PG_COUNT + 1 : 0;
    case PHONE_PAGE_POWERS_SELF:
    case PHONE_PAGE_POWERS_VEH:
    case PHONE_PAGE_POWERS_COMBAT:
    case PHONE_PAGE_POWERS_WORLD:
    case PHONE_PAGE_POWERS_MODELS:
    case PHONE_PAGE_POWERS_GARAGE:
    case PHONE_PAGE_POWERS_CAMERA:
    case PHONE_PAGE_POWERS_GUNS:
    case PHONE_PAGE_POWERS_SQUAD:
    case PHONE_PAGE_PROPS:
    case PHONE_PAGE_TELEPORTS:
    case PHONE_PAGE_MODULES:
    case PHONE_PAGE_POWERS_CHAOS: {
        int count = 0;
        if (in && in->powers.available) power_at(page, -1, &count);
        return count;
    }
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
    app->slow_percent = 35;
    app->animal_count = 3;
    app->boost_percent = 25;
    app->catapult_height = CATAPULT_DEFAULT;
    app->traffic_speed = TURBO_DEFAULT;
    app->garage_slot = 1;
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
            app->focus_until_us = 0u;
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
        app->focus_until_us = 0u;
        nav_reset_root(app);
        app->dirty = true;
        app->ui_revision++;
    } else if (prev_home != app->on_home_screen) {
        if (!app->on_home_screen)
            app->focus_until_us = 0u;
        app->dirty = true;
        app->ui_revision++;
    }

    if (in->pause_map) {
        // The map fades out over the live phone. Keep the phone painted,
        // but give the map all input and consume no edges on its behalf.
        app->hold_btn = 0;
        app->mask_circle_until_release = false;
        app->mask_cross_until_release = false;
        if (app->stats_confirm_until_us) {
            app->stats_confirm_until_us = 0;
            app->dirty = true;
        }
        if (app->app_open) {
            out.ui_dirty = app->dirty;
            app->dirty = false;
            return out;
        }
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

        // Scaleform can briefly report a tie as the grid settles. Keep the
        // highlighted wand and Cross together, but never follow a move to a
        // different app. A confirmed selection takes effect on this frame.
        if (!in->on_home_screen || (in->native_selected_app >= 0 && !native_on_hijack))
            app->focus_until_us = 0u;
        else if (native_on_hijack || (in->pause_map && prev_focused))
            app->focus_until_us = in->now_us + PHONE_HOME_GRACE_US;

        bool gap = in->native_selected_app < 0 && in->now_us < app->focus_until_us;
        bool focused_now = native_on_hijack ||
                           (gap && prev_focused && (in->pause_map || !(buttons & dpad_any)));
        app->icon_focused = focused_now;
        if (focused_now != prev_focused) {
            app->dirty = true;
            app->ui_revision++;
        }

        if (focused_now && !in->pause_map) {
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
                                 (app->icon_focused || gap));
        // The vector icon can disappear independently of the label, with
        // no selection or layout change to request another draw.
        if (app->on_home_screen && !app->app_open && !in->pause_map) {
            if (in->now_us - app->last_home_draw_us >= HOME_REFRESH_US)
                app->dirty = true;
            if (app->dirty)
                app->last_home_draw_us = in->now_us;
        }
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
    // A capability change can put a different action under an incoming press.
    if (frame->page == PHONE_PAGE_STREAM && frame->param != (int)in->stream.supported) {
        frame->param = (int)in->stream.supported;
        frame->selected_row = 0;
        app->hold_btn = 0;
        app->dirty = true;
        pressed &= GAME_PAD_CIRCLE;
    }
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
            app->last_home_draw_us = in->now_us;
            app->focus_until_us = app->icon_focused ? in->now_us + PHONE_HOME_GRACE_US : 0u;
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

    StreamPower power = power_at(frame->page, sel, NULL);
    if (frame->page == PHONE_PAGE_POWERS_GARAGE && in->powers.available &&
        (sel == 0 || power == SP_SPAWN_GARAGE_CAR) && delta) {
        app->garage_slot = 1 + (app->garage_slot - 1 + GARAGE_SLOTS + delta) % GARAGE_SLOTS;
        app->dirty = true;
    }
    const CreatorRow *row = creator_row(frame->page, sel);
    if (frame->page == PHONE_PAGE_MODULES && sel == ROWS(module_rows) && in->powers.available) {
        if (confirm) {
            out.actions |= PHONE_ACT_POWER_CMD;
            out.power_cmd = POWER_CMD_TOAST;
        }
    } else if (row && in->powers.available) {
        creator_input(app, in, row->op, delta, confirm, &out);
    } else if (frame->page == PHONE_PAGE_POWERS_GARAGE && in->powers.available && sel == 0) {
        if (confirm) {
            out.actions |= PHONE_ACT_POWER_CMD;
            out.power_cmd = POWER_CMD_SAVE_GARAGE;
            out.power_val = app->garage_slot;
        }
    } else if (power != SP_COUNT && in->powers.available) {
        if (power == SP_CAR_TRICK && delta) {
            app->trick_index = (app->trick_index + TRICK_COUNT + delta) % TRICK_COUNT;
            app->dirty = true;
        } else if (power == SP_SLOW_MOTION && delta) {
            app->slow_percent += 5 * delta;
            if (app->slow_percent < 10) app->slow_percent = 10;
            if (app->slow_percent > 100) app->slow_percent = 100;
            app->dirty = true;
        } else if (power == SP_RAINING_ANIMALS && delta) {
            app->animal_count = 1 + (app->animal_count + 3 + delta) % 4;
            app->dirty = true;
        } else if (power == SP_SWAP_ANIMAL && delta) {
            app->animal = (app->animal + ANIMAL_COUNT + delta) % ANIMAL_COUNT;
            app->dirty = true;
        } else if (power == SP_VEHICLE_WRAP && delta) {
            app->wrap = (app->wrap + WRAP_COUNT + delta) % WRAP_COUNT;
            app->dirty = true;
        } else if (power == SP_VEHICLE_STANCE && delta) {
            app->stance = (app->stance + STANCE_COUNT + delta) % STANCE_COUNT;
            app->dirty = true;
        } else if (power == SP_SCREEN_GRADING && delta) {
            app->grade = (app->grade + GRADE_COUNT + delta) % GRADE_COUNT;
            app->dirty = true;
        } else if ((power == SP_VEHICLE_CATAPULT || power == SP_TRAFFIC_TURBO) && delta) {
            bool car = power == SP_VEHICLE_CATAPULT;
            int *setting = car ? &app->catapult_height : &app->traffic_speed;
            int low = car ? CATAPULT_MIN : TURBO_MIN, high = car ? CATAPULT_MAX : TURBO_MAX;
            *setting += delta * 5;
            if (*setting < low) *setting = low;
            if (*setting > high) *setting = high;
            app->dirty = true;
        } else if (power == SP_TOP_SPEED_BOOST && delta) {
            app->boost_percent = 5 + (app->boost_percent - 5 + 100 + 5 * delta) % 100;
            app->dirty = true;
        }
        if (confirm) {
            out.actions |= PHONE_ACT_POWER_CMD;
            out.power_cmd = POWER_CMD_STREAM;
            out.power_id = power;
            out.power_val = power == SP_CAR_TRICK ? app->trick_index :
                            power == SP_SLOW_MOTION ? app->slow_percent :
                            power == SP_RAINING_ANIMALS ? app->animal_count :
                            power == SP_SWAP_ANIMAL ? app->animal :
                            power == SP_VEHICLE_WRAP ? app->wrap :
                            power == SP_VEHICLE_STANCE ? app->stance :
                            power == SP_SCREEN_GRADING ? app->grade :
                            power == SP_TOP_SPEED_BOOST ? app->boost_percent :
                            power == SP_VEHICLE_CATAPULT ? app->catapult_height :
                            power == SP_TRAFFIC_TURBO ? app->traffic_speed :
                            power == SP_SPAWN_GARAGE_CAR ? app->garage_slot :
                            (int)stream_chaos_value(power, 0, 0);
        }
    } else switch (frame->page) {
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

    case PHONE_PAGE_STREAM:
        if (sel == 0) {
            if (confirm) {
                out.actions |= PHONE_ACT_STREAM_SWITCH;
                out.allow_stream = !in->stream.remote;
            }
        } else if (sel == 1) {
            if (confirm || delta) {
                out.actions |= PHONE_ACT_NAMETAGS;
                out.nametags_enabled = confirm ? !in->nametags_enabled : delta > 0;
            }
        } else if (sel == 2) {
            if (confirm || delta) {
                out.actions |= PHONE_ACT_OVERLAY;
                out.overlay_enabled = confirm ? !in->overlay_enabled : delta > 0;
            }
        } else if (confirm) {
            StreamId id = stream_row(in, sel);
            if (stream_available(&in->stream, id) && !(id == FX_PLANE && in->plane_wait) &&
                (id == FX_CLEAR ? (in->stream.seconds != 0 || in->powers.available) : (!in->stream.active && !is_busy))) {
                out.actions |= PHONE_ACT_STREAM_RUN;
                out.stream_id = id;
            }
        }
        break;
    case PHONE_PAGE_SETTINGS:
        if (sel == 2 && confirm) {
            nav_push(app, PHONE_PAGE_STREAM, (int)in->stream.supported);
        } else if (sel == 3 && confirm && in->powers.available) {
            nav_push(app, PHONE_PAGE_POWERS_HUB, 0);
        } else if (confirm || delta != 0) {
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

    case PHONE_PAGE_POWERS_HUB:
        if (confirm && in->powers.available) {
            if (sel >= 0 && sel < PG_COUNT) nav_push(app, power_pages[sel].page, 0);
            else if (sel == PG_COUNT) {
                out.actions |= PHONE_ACT_STREAM_RUN;
                out.stream_id = FX_CLEAR;
            }
        }
        break;

    case PHONE_PAGE_POWERS_SELF:
        if (in->powers.available && (confirm || delta != 0)) {
            if (sel == 0) {
                int next = (in->powers.super_jump_tier + (delta < 0 ? 3 : 1)) % 4;
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_SUPER_JUMP;
                out.power_val = next;
                app->dirty = true;
            } else if (sel == 1) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_NEVER_WANTED;
                out.power_val = confirm ? !in->powers.never_wanted : (delta > 0);
                app->dirty = true;
            } else if (sel == 2 && confirm) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_WANTED_STARS;
                out.power_val = 5;
            } else if (sel == 3 && confirm) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_WANTED_STARS;
                out.power_val = 0;
            } else if (sel == 4) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_NO_RAGDOLL;
                out.power_val = confirm ? !in->powers.no_ragdoll : (delta > 0);
                app->dirty = true;
            } else if (sel == 5 && confirm) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_HEAL;
            }
        }
        break;

    case PHONE_PAGE_POWERS_VEH:
        if (in->powers.available && (confirm || delta != 0)) {
            if (sel == 0 && confirm) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_RANDOM_PAINT;
            } else if (sel == 1) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_RAINBOW_CAR;
                out.power_val = confirm ? !in->powers.rainbow_car : (delta > 0);
                app->dirty = true;
            } else if (sel == 2 && confirm) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_VEH_BOOST;
            } else if (sel == 3 && confirm) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_VEH_HOP;
            } else if (sel == 4 && confirm) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_DESPAWN_VEH;
            }
        }
        break;

    case PHONE_PAGE_POWERS_WORLD:
        if (in->powers.available && (confirm || delta != 0)) {
            if (sel == 0) {
                int next = (in->powers.weather_idx + (delta < 0 ? 5 : 1)) % 6;
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_WEATHER;
                out.power_val = next;
                app->dirty = true;
            } else if (sel == 1) {
                int next = (in->powers.time_idx + (delta < 0 ? 3 : 1)) % 4;
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_TIME;
                out.power_val = next;
                app->dirty = true;
            } else if (sel == 2) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = POWER_CMD_FREEZE_TIME;
                out.power_val = confirm ? !in->powers.time_freeze : (delta > 0);
                app->dirty = true;
            }
        }
        break;

    case PHONE_PAGE_POWERS_CHAOS:
        if (in->powers.available && confirm) {
            static const PowerCmdKind cmds[5] = {
                POWER_CMD_TP_WAYPOINT, POWER_CMD_SKYDIVE, POWER_CMD_LAUNCH_TRAFFIC,
                POWER_CMD_SPAWN_GUARD, POWER_CMD_DESPAWN_GUARDS
            };
            if (sel >= 0 && sel < 5) {
                out.actions |= PHONE_ACT_POWER_CMD;
                out.power_cmd = cmds[sel];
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
        float extra_value_width = 0.0f;

        StreamPower power = power_at(page, r, NULL);
        const CreatorRow *row = creator_row(page, r);
        if (page == PHONE_PAGE_MODULES && r == ROWS(module_rows)) {
            label = "Test toast";
            snprintf(val_txt, sizeof(val_txt), "Run");
        } else if (row) {
            label = row->label;
            switch (row->op) {
            case CREATOR_SPAWN:
                label = prop_labels[app->prop];
                snprintf(val_txt, sizeof(val_txt), "Spawn");
                break;
            case CREATOR_PRESET:
                label = place_labels[app->place];
                snprintf(val_txt, sizeof(val_txt), "Go");
                break;
            case CREATOR_DELETE_LAST: case CREATOR_CLEAR:
                snprintf(val_txt, sizeof(val_txt), "Run");
                break;
            case CREATOR_ALLOW_PROPS: case CREATOR_ALLOW_TP:
                light = row->op == CREATOR_ALLOW_PROPS ? in->stream.allow_remote_props :
                                                         in->stream.allow_remote_teleports;
                label_size = row->op == CREATOR_ALLOW_PROPS ? 25 : 22;
                snprintf(val_txt, sizeof(val_txt), "%s", light ? "On" : "Off");
                break;
            case CREATOR_BANNER: case CREATOR_CUE:
                snprintf(val_txt, sizeof(val_txt), "%s", row->op == CREATOR_BANNER ?
                         stream_banners[app->banner] : stream_cues[app->cue]);
                break;
            default:
                snprintf(val_txt, sizeof(val_txt), "#%d", 1 + (page == PHONE_PAGE_PROPS ?
                         app->build_slot : app->location_slot));
                break;
            }
        } else if (power != SP_COUNT) {
            const StreamPowerSpec *spec = &stream_power_specs[power];
            label = spec->label;
            use_compact_lbl = true;
            if (power == SP_CAR_TRICK) {
                static const char *const tricks[TRICK_COUNT] = {"360", "Frontflip", "Wheelie"};
                snprintf(val_txt, sizeof(val_txt), "%s", tricks[app->trick_index]);
            } else if (power == SP_SLOW_MOTION) {
                snprintf(val_txt, sizeof(val_txt), "%d%%", app->slow_percent);
            } else if (power == SP_RAINING_ANIMALS) {
                snprintf(val_txt, sizeof(val_txt), "x%d", app->animal_count);
            } else if (power == SP_SWAP_ANIMAL) {
                snprintf(val_txt, sizeof(val_txt), "%s", stream_animals[app->animal]);
            } else if (power == SP_VEHICLE_WRAP) {
                snprintf(val_txt, sizeof(val_txt), "%s", stream_wraps[app->wrap]);
            } else if (power == SP_VEHICLE_STANCE) {
                snprintf(val_txt, sizeof(val_txt), "%s", stream_stances[app->stance]);
            } else if (power == SP_SCREEN_GRADING) {
                snprintf(val_txt, sizeof(val_txt), "%s", stream_grades[app->grade]);
            } else if (power == SP_VEHICLE_CATAPULT) {
                snprintf(val_txt, sizeof(val_txt), "%d m", app->catapult_height);
            } else if (power == SP_TRAFFIC_TURBO) {
                snprintf(val_txt, sizeof(val_txt), "%d m/s", app->traffic_speed);
            } else if (power == SP_TOP_SPEED_BOOST) {
                snprintf(val_txt, sizeof(val_txt), "+%d%%", app->boost_percent);
            } else if (power == SP_SPAWN_GARAGE_CAR) {
                snprintf(val_txt, sizeof(val_txt), "#%d", app->garage_slot);
            } else if (power == SP_FREE_CAM) {
                snprintf(val_txt, sizeof(val_txt), "%s", in->powers.free_cam ? "Stop" : "Start");
            } else if (spec->duration_ms) {
                snprintf(val_txt, sizeof(val_txt), "%u s", spec->duration_ms / 1000u);
            } else snprintf(val_txt, sizeof(val_txt), "Run");
        } else switch (page) {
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
                light = in->save_guard_enabled || in->cheat_unlock_enabled || in->stream.remote;
                snprintf(val_txt, sizeof(val_txt), "%d >", phone_app_page_row_count(PHONE_PAGE_SETTINGS, 0, in));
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

        case PHONE_PAGE_STREAM:
            if (r == 0) {
                label = "Streamer Mode";
                light = in->stream.remote;
                label_size = 28;
                extra_value_width = 46.0f;
                snprintf(val_txt, sizeof(val_txt), "PIN: %s", light ? in->stream.pairing_pin : "Off");
            } else if (r == 1 || r == 2) {
                label = r == 1 ? "3D Donor Tags" : "In-Game Overlay";
                light = r == 1 ? in->nametags_enabled : in->overlay_enabled;
                snprintf(val_txt, sizeof(val_txt), "%s", light ? "On" : "Off");
            } else {
                StreamId id = stream_row(in, r);
                label = id == FX_CLEAR ? "All Clear" : stream_labels[id].label;
                if (id == FX_CLEAR) {
                    light = in->powers.active_count != 0;
                    snprintf(val_txt, sizeof(val_txt), "%u active", in->powers.active_count);
                } else if (id == in->stream.active) {
                    light = 1;
                    if (in->stream.phase == FX_STARTING) snprintf(val_txt, sizeof(val_txt), "Wait");
                    else if (in->stream.seconds) snprintf(val_txt, sizeof(val_txt), "%us", in->stream.seconds);
                    else snprintf(val_txt, sizeof(val_txt), "Undo");
                } else if (id == FX_PLANE && in->plane_wait) {
                    snprintf(val_txt, sizeof(val_txt), "%us", in->plane_wait);
                } else {
                    const char *hint = in->stream.active ? "Busy" : "Run";
                    snprintf(val_txt, sizeof(val_txt), "%s", hint);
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
            } else if (r == 2) {
                label = "Stream Effects";
                light = in->stream.remote;
                pill_bg = false;
                snprintf(val_txt, sizeof(val_txt), "%s >", in->stream.remote ? "On" : "Off");
            } else if (r == 3) {
                label = "Powers (Beta)";
                pill_bg = false;
                snprintf(val_txt, sizeof(val_txt), "Open >");
            } else {
                label = "Unlock All Cheats";
                use_compact_lbl = true;
                snprintf(val_txt, sizeof(val_txt), "%s", in->cheat_unlock_enabled ? "On" : "Off");
                pcol = in->cheat_unlock_enabled ? 0x157443u : (is_sel ? 0xC8CCD6u : 0x2C2E38u);
                tcol = in->cheat_unlock_enabled ? "FFFFFF" : (is_sel ? "111216" : "A1A5B0");
            }
            break;

        case PHONE_PAGE_POWERS_GARAGE:
            label = "Save current car";
            snprintf(val_txt, sizeof(val_txt), "#%d", app->garage_slot);
            break;
        case PHONE_PAGE_POWERS_HUB: {
            if (r >= 0 && r < PG_COUNT) {
                PhonePageId sub = power_pages[r].page;
                label = phone_app_page_title(sub, 0);
                snprintf(val_txt, sizeof(val_txt), "%d >", phone_app_page_row_count(sub, 0, in));
            } else {
                label = "Emergency Stop";
                snprintf(val_txt, sizeof(val_txt), "Clear");
            }
            break;
        }
        case PHONE_PAGE_POWERS_SELF: {
            static const char *const sj_lbl[4] = { "Off", "6 m", "12 m", "20 m" };
            if (r == 0) {
                label = "Super Jump";
                int t = in->powers.super_jump_tier & 3;
                light = t > 0;
                snprintf(val_txt, sizeof(val_txt), "%s", sj_lbl[t]);
            } else if (r == 1) {
                label = "Never Wanted";
                light = in->powers.never_wanted;
                snprintf(val_txt, sizeof(val_txt), "%s", in->powers.never_wanted ? "On" : "Off");
            } else if (r == 2) {
                label = "5-Star Wanted";
                snprintf(val_txt, sizeof(val_txt), "Run");
            } else if (r == 3) {
                label = "Clear Wanted";
                snprintf(val_txt, sizeof(val_txt), "Run");
            } else if (r == 4) {
                label = "No Ragdoll";
                light = in->powers.no_ragdoll;
                snprintf(val_txt, sizeof(val_txt), "%s", in->powers.no_ragdoll ? "On" : "Off");
            } else if (r == 5) {
                label = "Heal Player";
                snprintf(val_txt, sizeof(val_txt), "Run");
            }
            break;
        }
        case PHONE_PAGE_POWERS_VEH:
            if (r == 0) { label = "Random Car Paint"; snprintf(val_txt, sizeof(val_txt), "Run"); }
            else if (r == 1) {
                label = "Rainbow Car";
                light = in->powers.rainbow_car;
                snprintf(val_txt, sizeof(val_txt), "%s", in->powers.rainbow_car ? "On" : "Off");
            }
            else if (r == 2) { label = "Nitro Boost"; snprintf(val_txt, sizeof(val_txt), "Run"); }
            else if (r == 3) { label = "Vehicle Hop"; snprintf(val_txt, sizeof(val_txt), "Run"); }
            else if (r == 4) { label = "Despawn Last Car"; snprintf(val_txt, sizeof(val_txt), "Run"); }
            break;
        case PHONE_PAGE_POWERS_WORLD: {
            static const char *const w_lbl[6] = { "Sunny", "Clear", "Rain", "Thunder", "Hurricane", "Fog" };
            static const char *const t_lbl[4] = { "Dawn", "Noon", "Sunset", "Night" };
            if (r == 0) {
                label = "Weather";
                snprintf(val_txt, sizeof(val_txt), "%s", w_lbl[in->powers.weather_idx % 6]);
            } else if (r == 1) {
                label = "Time of Day";
                snprintf(val_txt, sizeof(val_txt), "%s", t_lbl[in->powers.time_idx % 4]);
            } else if (r == 2) {
                label = "Freeze Time";
                light = in->powers.time_freeze;
                snprintf(val_txt, sizeof(val_txt), "%s", in->powers.time_freeze ? "On" : "Off");
            }
            break;
        }
        case PHONE_PAGE_POWERS_CHAOS:
            if (r == 0) { label = "Teleport Waypoint"; snprintf(val_txt, sizeof(val_txt), "Run"); }
            else if (r == 1) { label = "Skydive Drop"; snprintf(val_txt, sizeof(val_txt), "+200m"); }
            else if (r == 2) { label = "Launch Traffic"; snprintf(val_txt, sizeof(val_txt), "Run"); }
            else if (r == 3) { label = "Spawn Bodyguard"; snprintf(val_txt, sizeof(val_txt), "Run"); }
            else if (r == 4) { label = "Clear Bodyguards"; snprintf(val_txt, sizeof(val_txt), "Run"); }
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
        set_text(&slots[10 + v], sx + 18.0f + inset, ly, 294.0f - inset - extra_value_width, 54.0f, fid, "left",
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
            int value_size = strlen(val_txt) >= 8 ? 22 : strlen(val_txt) >= 6 ? 26 : 30;
            set_text(&slots[15 + v], sx + 326.0f - extra_value_width, ry + 26.0f,
                     114.0f + extra_value_width, 62.0f, fid, "center", value_size, tcol, val_txt, pill_bg, pcol, 1.0f);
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
    } else if (page == PHONE_PAGE_STREAM) {
        StreamId selected = stream_row(in, sel);
        bool restoring = in->stream.phase == FX_RESTORING;
        const char *note = restoring && in->stream.active == FX_WATER ? "Checking original water level" :
            restoring && in->stream.active == FX_DOG ? "Restoring. Stay on dry ground" :
            restoring ? "Checking original weather" :
            in->stream.phase == FX_STARTING ? "Waiting for the game" :
            sel == 0 && in->stream.remote && !in->stream.supported ? "Stream on. Plane only" :
            sel == 0 ? "Allow local network requests" :
            sel == 1 ? "Names above cars and bodyguards" :
            sel == 2 ? "Show donor messages on the HUD" :
            selected == FX_CLEAR ? "Stops active effects and powers" :
            selected == FX_PLANE ? "Spawns one plane. Stays in game" :
            selected == FX_WATER ? "Dry shore. +2 m for 10 seconds" :
            selected == FX_HURRICANE ? "Storm for 15 seconds" :
            selected == FX_DOG ? "Stand on dry ground. Lasts 12s" :
            "On foot near cars. Lasts 8s";
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 24,
                 restoring ? "F59E0B" : "D1D5DB", note, true, 0x16171Du, 1.0f);
    } else if (page == PHONE_PAGE_SETTINGS) {
        const char *snote = sel == 3 ? "Beta self, vehicle, world & chaos powers" :
                            sel == 2 ? "Test effects or allow LAN access" :
                            sel ? "Unlocks codes for this session" : "Clears the cheat save block";
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 25,
                 "D1D5DB", snote, true, 0x16171Du, 1.0f);
    } else if (page == PHONE_PAGE_PROPS || page == PHONE_PAGE_TELEPORTS || page == PHONE_PAGE_MODULES) {
        const char *note;
        if (page == PHONE_PAGE_MODULES)
            note = sel == ROWS(module_rows) ? "X shows a four-second message" :
                   sel < 2 ? (in->stream.remote ? "X switches remote access" : "Streamer Mode is off") :
                             "Left / Right to choose, X to test";
        else if (page == PHONE_PAGE_TELEPORTS && sel == 0)
            note = "Left / Right to choose, X to go";
        else if (page == PHONE_PAGE_PROPS && sel < 3)
            note = sel == 0 ? "Choose a prop. X spawns it ahead" : "Only your tracked props are removed";
        else {
            if (page == PHONE_PAGE_PROPS)
                snprintf(tele, sizeof(tele), "Build %d, %u props. Left / Right slot",
                         app->build_slot+1, (unsigned)in->powers.build_counts[app->build_slot]);
            else
                snprintf(tele, sizeof(tele), "Slot %d %s. Left / Right slot", app->location_slot+1,
                         in->powers.location_used[app->location_slot] ? "saved" : "empty");
            note = tele;
        }
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 24,
                 "D1D5DB", note, true, 0x16171Du, 1.0f);
    } else if (page == PHONE_PAGE_POWERS_HUB || page == PHONE_PAGE_POWERS_SELF ||
               page == PHONE_PAGE_POWERS_VEH || page == PHONE_PAGE_POWERS_COMBAT ||
               page == PHONE_PAGE_POWERS_WORLD ||
               page == PHONE_PAGE_POWERS_CHAOS || page == PHONE_PAGE_POWERS_MODELS ||
               page == PHONE_PAGE_POWERS_GARAGE || page == PHONE_PAGE_POWERS_CAMERA ||
               page == PHONE_PAGE_POWERS_GUNS || page == PHONE_PAGE_POWERS_SQUAD) {
        StreamPower id = power_at(page, sel, NULL);
        char slot_note[80];
        const VehicleEntry *car = app->garage_slot >= 1 && app->garage_slot <= GARAGE_SLOTS ?
            vehicle_by_id(in->powers.garage_ids[app->garage_slot - 1]) : NULL;
        snprintf(slot_note, sizeof(slot_note), "Slot %d: %.28s", app->garage_slot, car ? car->name : "Empty");
        const char *note = page == PHONE_PAGE_POWERS_GARAGE && (sel == 0 || id == SP_SPAWN_GARAGE_CAR) ? slot_note :
                           id == SP_SWAP_ANIMAL ? "Left / Right animal, X for 12 s" :
                           id == SP_VEHICLE_WRAP ? "Left / Right style, X to apply" :
                           id == SP_VEHICLE_STANCE ? "Left / Right height, X for 20 s" :
                           id == SP_TOP_SPEED_BOOST ? "Left / Right boost, X for 20 s" :
                           id == SP_SCREEN_GRADING ? "Left / Right filter, X to apply" :
                           id == SP_FREE_CAM ? "D-pad move, L1/R1 lift, O exit" :
                           id == SP_GRAVITY_GUN ? "Hold L2 to grab, R2 to throw" :
                           id == SP_SLOW_MOTION ? "Left / Right speed, X for 10 s" :
                           id == SP_RAINING_ANIMALS ? "Left / Right count, X for 15 s" :
                           id == SP_CAR_TRICK ? "Left / Right trick, X to perform" :
                           id == SP_SUICIDE ? "X kills your character immediately" :
                           id == SP_EXPLODE_VEHICLE ? "X destroys your current or last car" :
                           id == SP_RANDOM_OUTFIT ? "X picks a new story outfit" :
                           "Emergency Stop ends timed powers";
        set_text(&slots[29], sx, 816.0f, sw, 68.0f, fid, "center", 24,
                 "D1D5DB", note, true, 0x16171Du, 1.0f);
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
    else if (page == PHONE_PAGE_STREAM) {
        StreamId selected = stream_row(in, sel);
        bool busy = is_busy || in->stream.active || (selected == FX_PLANE && in->plane_wait);
        hint = sel < 3 ? "X Toggle   O Back" :
            selected == FX_CLEAR ? (in->stream.seconds || in->powers.available ? "X Clear   O Back" : "O Back") :
            busy ? "O Back" : "X Run   O Back";
    }
    else if (page == PHONE_PAGE_SETTINGS && (sel == 2 || sel == 3))
        hint = "X Open   O Back";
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
