#ifndef PHONE_APP_H
#define PHONE_APP_H

#include "addons.h"
#include "cave_ipc.h"
#include "vanilla_cheats.h"
#include "vehicles.h"
#include <stdbool.h>
#include <stdint.h>

// Stock phone app index replaced on the home screen (verified live on PPSA38500 01.002.001:
// A09 = row 2, col 1 = News app). Hijacking News preserves 100% native home-screen navigation,
// single selection highlight, and leaves Reminders/Settings/all other stock apps untouched.
#define PHONE_HIJACK_APP_IDX 9

enum {
    PHONE_VISIBLE_ROWS = 5,
    PHONE_STACK_MAX = 6
};

typedef enum {
    PHONE_PAGE_ROOT = 0,
    PHONE_PAGE_FLYING_HUB,
    PHONE_PAGE_FLY_CONTROLS,
    PHONE_PAGE_FLY_TUNING,
    PHONE_PAGE_FLY_PRESETS,
    PHONE_PAGE_VEHICLES_HUB,
    PHONE_PAGE_VEH_CAT,       // param = zero-based vehicle category
    PHONE_PAGE_WORLD_HUB,
    PHONE_PAGE_DIRECT_CF,     // built-in direct XO-safe timecycle color filters
    PHONE_PAGE_CHEAT_CAT,     // param = VanillaCheatCat
    PHONE_PAGE_ADDONS_HUB,
    PHONE_PAGE_PHYSIQUE_HUB,
    PHONE_PAGE_PHYS_FAT,
    PHONE_PAGE_PHYS_MUSCLE,
    PHONE_PAGE_PHYS_SLIDERS_HUB,
    PHONE_PAGE_PHYS_ZONE,     // param = zone 0..5
    PHONE_PAGE_VIPATCH_HUB,
    PHONE_PAGE_VIPATCH_SUB,   // param = ViPatchSubmenu
    PHONE_PAGE_PS5PATCHES,
    PHONE_PAGE_SETTINGS,      // Opt-in toggles: AutoSave Guard & Unlock All Cheats
    PHONE_PAGE_COUNT
} PhonePageId;

typedef struct {
    PhonePageId page;
    int param;
    int selected_row;
    int scroll_top;
} PhoneNavFrame;

// Action bitmask returned by phone_app_step().
#define PHONE_ACT_OPENED            UINT32_C(1u << 0)
#define PHONE_ACT_CLOSED            UINT32_C(1u << 1)
#define PHONE_ACT_RUN_CHEAT         UINT32_C(1u << 2)
#define PHONE_ACT_SPAWN_VEHICLE     UINT32_C(1u << 3)
#define PHONE_ACT_DIRECT_CF_CHANGE  UINT32_C(1u << 4)
#define PHONE_ACT_FLY_TOGGLE        UINT32_C(1u << 5)
#define PHONE_ACT_FLY_CRUISE        UINT32_C(1u << 6)
#define PHONE_ACT_FLY_SOFT          UINT32_C(1u << 7)
#define PHONE_ACT_FLY_NPC           UINT32_C(1u << 8)
#define PHONE_ACT_FLY_TUNING        UINT32_C(1u << 9)
#define PHONE_ACT_FLY_RESET         UINT32_C(1u << 10)
#define PHONE_ACT_VIPATCH_CMD       UINT32_C(1u << 11)
#define PHONE_ACT_PS5PATCH_CMD      UINT32_C(1u << 12)
#define PHONE_ACT_SAVE_GUARD_TOG    UINT32_C(1u << 13)
#define PHONE_ACT_CHEAT_UNLOCK_TOG  UINT32_C(1u << 14)
#define PHONE_ACT_MAX_STATS         UINT32_C(1u << 15)
#define PHONE_ACT_PHYSIQUE_CMD      UINT32_C(1u << 16)

typedef enum {
    PHYS_CMD_NONE = 0,
    PHYS_CMD_FAT_TIER,
    PHYS_CMD_MUSCLE_TIER,
    PHYS_CMD_BODY_SLIDER,
    PHYS_CMD_PRESET_TOG,
    PHYS_CMD_RESET
} PhysiqueCmdKind;

// Pseudo cheat id for the "Max Muscle & Stamina" row, which is not a catalog cheat. Reported as
// completed_cheat_id to show the row's "Done" badge; vanilla_cheat_by_id() never resolves it.
#define PHONE_FEEDBACK_ID_MAX_STATS UINT16_C(0xFFF0)

typedef struct {
    bool phone_open;
    bool on_home_screen;
    bool app_open;
    bool icon_focused;

    PhoneNavFrame stack[PHONE_STACK_MAX];
    int depth; // 1..PHONE_STACK_MAX (stack[depth - 1] is active page)

    // Inline feedback badge ("Done")
    uint16_t feedback_cheat_id;
    uint16_t feedback_vehicle_id;
    uint64_t feedback_until_us;
    uint64_t stats_confirm_until_us;
    // Keep the same item selected if optional sections appear or disappear.
    AddonHubItem last_suites[4];
    int last_suite_count;
    bool layout_known;
    uint16_t prev_busy_cheat_id;
    uint16_t prev_busy_vehicle_id;

    // Fonts: font_id=14 (robin_pro_bold) for menu UI; pill_font_id=15 (robin_pro_regular) for home pill
    int font_id;
    int pill_font_id;

    // Input debounce & repeat state
    uint32_t prev_buttons;
    bool mask_circle_until_release;
    bool mask_cross_until_release;
    uint64_t focus_leave_until_us;
    uint32_t hold_btn;
    uint64_t hold_start_us;
    uint64_t hold_last_us;

    // Dirty tracking & periodic telemetry refresh
    uint32_t ui_revision;
    bool dirty;
    uint64_t last_telemetry_draw_us;
} PhoneApp;

typedef struct {
    bool phone_open;
    bool on_home_screen;
    int stock_app_count;
    int native_selected_app;
    float hijack_box[4];
    uint32_t buttons;
    uint64_t now_us;

    uint16_t busy_cheat_id;
    uint16_t completed_cheat_id;
    uint16_t busy_vehicle_id;
    uint16_t completed_vehicle_id;
    uint32_t direct_toggles_mask;
    uint32_t save_guard_clears;
    bool save_guard_enabled;
    bool cheat_unlock_enabled;
    uint8_t cheat_unlock_count;

    // Direct built-in timecycle color filter state
    int direct_cf_preset;    // 0..DIRECT_CF_COUNT-1
    int direct_cf_strength;  // 1..10 (10%..100%)

    // Optional auto-detected external add-ons
    AddonState addons;
} PhoneAppInput;

typedef struct {
    uint32_t actions;
    uint32_t pad_block_mask;
    bool hide_native_label;
    bool ui_dirty;

    uint16_t requested_cheat_id;
    uint16_t requested_vehicle_id;

    int want_direct_cf_preset;
    int want_direct_cf_strength;

    // Flying Cars optional add-on commands (sent via loopback HTTP :9136)
    bool want_fly_enabled;
    bool want_fly_cruise;
    bool want_fly_soft;
    bool want_fly_npc;
    float want_fly_lift;
    float want_fly_thrust;
    float want_fly_drag;

    // Physique optional add-on command (sent via loopback HTTP :9138)
    PhysiqueCmdKind phys_cmd;
    int phys_idx;      // tier idx or slider idx 0..35
    float phys_val;    // slider value
    bool want_phys_buff;

    // VI-Patch optional add-on command
    ViPatchItemId vipatch_item;
    int vipatch_delta; // 0 = toggle/trigger, -1/+1 = adjust slider/choice

    // GTA VI Patches optional add-on command
    Ps5PatchItemId ps5patch_item;

    // Opt-in Settings toggles
    bool want_save_guard;
    bool want_cheat_unlock;
} PhoneAppOutput;

void phone_app_init(PhoneApp *app);
void phone_app_set_open(PhoneApp *app, bool open);
void phone_app_set_font(PhoneApp *app, int font_id);
void phone_app_mark_dirty(PhoneApp *app);

PhonePageId phone_app_current_page(const PhoneApp *app);
int phone_app_current_param(const PhoneApp *app);
int phone_app_selected_row(const PhoneApp *app);
int phone_app_scroll_top(const PhoneApp *app);
const char *phone_app_page_title(PhonePageId page, int param);
int phone_app_page_row_count(PhonePageId page, int param, const PhoneAppInput *in);

PhoneAppOutput phone_app_step(PhoneApp *app, const PhoneAppInput *in);

uint32_t phone_app_build_ui(const PhoneApp *app,
                            const PhoneAppInput *in,
                            CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES],
                            uint32_t *out_circle_count,
                            CaveUiPoly polys[CAVE_UI_MAX_POLYS],
                            uint32_t *out_poly_count,
                            CaveUiSlot slots[CAVE_UI_MAX_SLOTS]);

#endif
