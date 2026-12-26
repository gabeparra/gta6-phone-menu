#include "addons.h"
#include "cave_ipc.h"
#include "phone_app.h"
#include "stream_trigger.h"
#include "ps5_injector.h"
#include "vanilla_cheats.h"
#include "vehicles.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define EXPECT(cond, ...)                                                       \
    do {                                                                        \
        if (!(cond)) {                                                          \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                \
            fprintf(stderr, __VA_ARGS__);                                       \
            fprintf(stderr, "\n");                                              \
            g_failures++;                                                       \
        }                                                                       \
    } while (0)

static PhoneAppInput make_base_input(uint64_t now_us)
{
    PhoneAppInput in;
    memset(&in, 0, sizeof(in));
    in.phone_open = true;
    in.on_home_screen = true;
    in.stock_app_count = 14;
    in.native_selected_app = PHONE_HIJACK_APP_IDX;
    in.hijack_box[0] = 161.2f;
    in.hijack_box[1] = 560.0f;
    in.hijack_box[2] = 246.5f;
    in.hijack_box[3] = 656.0f;
    in.now_us = now_us;
    in.direct_cf_preset = 0;
    in.direct_cf_strength = 8;
    addons_init(&in.addons);
    return in;
}

static PhoneAppOutput press_btn(PhoneApp *app, PhoneAppInput *in, uint32_t btn)
{
    in->now_us += 100000u;
    in->buttons = btn;
    PhoneAppOutput out = phone_app_step(app, in);
    in->now_us += 60000u;
    in->buttons = 0u;
    (void)phone_app_step(app, in);
    return out;
}

static void open_app_from_home(PhoneApp *app, PhoneAppInput *in)
{
    in->phone_open = true;
    in->on_home_screen = true;
    in->native_selected_app = PHONE_HIJACK_APP_IDX;
    in->buttons = 0u;
    in->now_us += 50000u;
    (void)phone_app_step(app, in);
    PhoneAppOutput out = press_btn(app, in, GAME_PAD_CROSS);
    EXPECT((out.actions & PHONE_ACT_OPENED) != 0u, "expected PHONE_ACT_OPENED");
    EXPECT(app->app_open, "expected app_open == true");
    EXPECT(phone_app_current_page(app) == PHONE_PAGE_ROOT, "expected root page");
}

// Rows of the open page as rendered: slots 10..14 hold the labels, slots 15..19 the right-side
// value (plain "N >" submenu count, or a pill when has_bg is set).
static void expect_row(const CaveUiSlot *slots, int row, const char *label, const char *value, bool pill)
{
    EXPECT(strstr(slots[10 + row].html, label) != NULL,
           "row %d label should be '%s': %s", row, label, slots[10 + row].html);
    EXPECT(strstr(slots[15 + row].html, value) != NULL,
           "row %d ('%s') value should be '%s': %s", row, label, value, slots[15 + row].html);
    EXPECT((slots[15 + row].has_bg != 0u) == pill,
           "row %d ('%s') pill background should be %d", row, label, (int)pill);
}

static void test_standalone_root_without_addons(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(1000000u);

    EXPECT(!addons_any_detected(&in.addons), "standalone must detect zero add-ons");
    EXPECT(phone_app_page_row_count(PHONE_PAGE_ROOT, 0, &in) == 6,
           "standalone root must have 6 rows (5 core + Settings, no Flying Cars/Add-Ons), got %d",
           phone_app_page_row_count(PHONE_PAGE_ROOT, 0, &in));

    open_app_from_home(&app, &in);

    // Row 0 -> Instant Cheats
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_CHEAT_CAT, "row 0 should open Instant Cheats");
    EXPECT(phone_app_current_param(&app) == (int)VCHEAT_CAT_INSTANT, "param should be VCHEAT_CAT_INSTANT");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_ROOT, "circle returns to root");
    EXPECT(phone_app_selected_row(&app) == 0, "root selection preserved at 0");

    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 1, "Vehicles", "251 >", false);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_VEHICLES_HUB, "open built-in Vehicles");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
    EXPECT(phone_app_selected_row(&app) == 1, "root selection preserved at 1");

    // Row 2 -> Player & Wanted
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_CHEAT_CAT &&
           phone_app_current_param(&app) == (int)VCHEAT_CAT_PLAYER,
           "row 2 should open Player & Wanted");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);

    // Row 3 -> Weapons & Chaos
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_CHEAT_CAT &&
           phone_app_current_param(&app) == (int)VCHEAT_CAT_WEAPONS,
           "row 3 should open Weapons & Chaos");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);

    // Row 4 -> World & Filters
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_WORLD_HUB, "row 4 should open World & Filters");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);

    // Row 5 -> Settings
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_SETTINGS, "row 5 should open Settings");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);

    // Circle on root closes app
    PhoneAppOutput out = press_btn(&app, &in, GAME_PAD_CIRCLE);
    EXPECT((out.actions & PHONE_ACT_CLOSED) != 0u, "circle on root closes app");
    EXPECT(!app.app_open, "app_open should be false");
}

// "Max Muscle & Stamina" leads Player & Wanted, ahead of the catalog cheats.
static void test_player_page_max_stats_row(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(1500000u);
    int cheats = vanilla_cheat_cat_count(VCHEAT_CAT_PLAYER);
    int rows = phone_app_page_row_count(PHONE_PAGE_CHEAT_CAT, VCHEAT_CAT_PLAYER, &in);
    EXPECT(cheats == 10 && rows == 11, "Player & Wanted: %d cheats, %d rows", cheats, rows);
    for (int c = 0; c < (int)VCHEAT_CAT_COUNT; c++) {
        if (c != (int)VCHEAT_CAT_PLAYER)
            EXPECT(phone_app_page_row_count(PHONE_PAGE_CHEAT_CAT, c, &in) ==
                       vanilla_cheat_cat_count((VanillaCheatCat)c), "category %d must not gain rows", c);
    }
    EXPECT(vanilla_cheat_by_id(PHONE_FEEDBACK_ID_MAX_STATS) == NULL, "feedback id must not be a real cheat");

    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiPoly polys[CAVE_UI_MAX_POLYS];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    uint32_t cc = 0, pc = 0;
    open_app_from_home(&app, &in);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)phone_app_build_ui(&app, &in, circles, &cc, polys, &pc, slots);
    expect_row(slots, 2, "Player & Wanted", "11 >", false);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_param(&app) == (int)VCHEAT_CAT_PLAYER && phone_app_selected_row(&app) == 0,
           "opens on row 0");
    (void)phone_app_build_ui(&app, &in, circles, &cc, polys, &pc, slots);
    expect_row(slots, 0, ">Max Muscle & Stamina<", "Set", true);
    expect_row(slots, 1, "God Mode", "Off", true);

    PhoneAppOutput out = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(!out.actions && app.stats_confirm_until_us, "first press only reviews the weight change");
    (void)phone_app_build_ui(&app, &in, circles, &cc, polys, &pc, slots);
    expect_row(slots, 0, "Max Muscle & Stamina", "Apply?", true);
    EXPECT(strstr(slots[29].html, "weight") && strstr(slots[30].html, "Cancel"), "warn before applying");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
    EXPECT(!app.stats_confirm_until_us && app.depth == 2, "Circle cancels in place");
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    in.now_us += 5100000;
    out = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(!out.actions, "expired review requires a fresh confirmation");
    out = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(out.actions == PHONE_ACT_MAX_STATS && out.requested_cheat_id == VCHEAT_ID_NONE,
           "row 0 fires only PHONE_ACT_MAX_STATS, got 0x%x (cheat %u)", out.actions, out.requested_cheat_id);

    in.busy_cheat_id = PHONE_FEEDBACK_ID_MAX_STATS;
    out = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(!out.actions && !app.stats_confirm_until_us, "ignore repeated apply while busy");
    (void)phone_app_build_ui(&app, &in, circles, &cc, polys, &pc, slots);
    expect_row(slots, 0, "Max Muscle & Stamina", "...", true);
    in.busy_cheat_id = VCHEAT_ID_NONE;
    // "Done" for two seconds after the payload reports completion, on this row only.
    in.completed_cheat_id = PHONE_FEEDBACK_ID_MAX_STATS;
    in.now_us += 20000u;
    out = phone_app_step(&app, &in);
    in.completed_cheat_id = VCHEAT_ID_NONE;
    EXPECT(out.ui_dirty, "completion redraws the page");
    (void)phone_app_build_ui(&app, &in, circles, &cc, polys, &pc, slots);
    expect_row(slots, 0, "Max Muscle & Stamina", "Done", true);
    expect_row(slots, 3, "Raise Wanted", "Now", true);
    in.now_us += 2100000u;
    (void)phone_app_step(&app, &in);
    (void)phone_app_build_ui(&app, &in, circles, &cc, polys, &pc, slots);
    expect_row(slots, 0, "Max Muscle & Stamina", "Set", true);

    // Every catalog cheat moved down by exactly one row, first to last.
    for (int i = 0; i < cheats; i++) {
        (void)press_btn(&app, &in, GAME_PAD_DOWN);
        EXPECT(phone_app_selected_row(&app) == i + 1, "row %d selected", i + 1);
        out = press_btn(&app, &in, GAME_PAD_CROSS);
        const VanillaCheat *c = vanilla_cheat_in_cat(VCHEAT_CAT_PLAYER, i);
        EXPECT(c && out.actions == PHONE_ACT_RUN_CHEAT && out.requested_cheat_id == c->id,
               "row %d runs cheat %u, want %u", i + 1, out.requested_cheat_id, c ? c->id : 0u);
    }
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    EXPECT(phone_app_selected_row(&app) == 0, "wraps back to row 0");

    // Ignored while a cheat code is being typed, like every other row on the page.
    in.busy_cheat_id = 15;
    out = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(out.actions == 0u, "busy sequencer blocks the row, got 0x%x", out.actions);
}

enum { TEST_GROUPS = 14, TEST_MODELS = 251 };

static void test_vehicles_catalog_and_subcategories(void)
{
    EXPECT(vehicle_cat_count() == TEST_GROUPS, "expected %d categories", TEST_GROUPS);
    EXPECT(vehicle_count() == TEST_MODELS, "expected %d models", TEST_MODELS);
    bool seen[TEST_MODELS + 1];
    memset(seen, 0, sizeof(seen));
    int total = 0;

    for (int c = 0; c < TEST_GROUPS; c++) {
        const char *cname = vehicle_cat_name(c);
        int cnt = vehicle_cat_item_count(c);
        EXPECT(cname != NULL && cname[0] != '\0', "cat %d missing name", c);
        EXPECT(cnt > 0, "cat %d (%s) empty", c, cname ? cname : "?");
        for (int i = 0; i < cnt; i++) {
            const VehicleEntry *e = vehicle_cat_item(c, i);
            EXPECT(e != NULL, "cat %d item %d NULL", c, i);
            if (!e) continue;
            EXPECT(e->id >= 1u && e->id <= TEST_MODELS, "bad vehicle id %u", e->id);
            EXPECT(!seen[e->id], "duplicate vehicle id %u", e->id);
            seen[e->id] = true;
            EXPECT(e->cat == (uint8_t)c, "cat mismatch for id %u", e->id);
            EXPECT(e->hash != 0u, "zero hash for id %u (%s)", e->id, e->name);
            EXPECT(e->name[0] != '\0', "empty name for id %u", e->id);
            EXPECT(vehicle_by_id(e->id) == e, "vehicle_by_id mismatch for %u", e->id);
            EXPECT(vehicle_is_aircraft(e->id) == (c == 12 || c == 13),
                   "aircraft flag mismatch for id %u (%s)", e->id, e->name);
            total++;
        }
    }
    EXPECT(total == TEST_MODELS, "expected %d total vehicles, got %d", TEST_MODELS, total);

    EXPECT(!vehicle_by_id(0) && !vehicle_by_id(TEST_MODELS+1) && !vehicle_by_id(UINT16_MAX),
           "invalid IDs must not resolve");
    EXPECT(!vehicle_cat_item(-1, 0) && !vehicle_cat_item(TEST_GROUPS, 0) &&
           !vehicle_cat_item(0, -1) && !vehicle_cat_item(0, vehicle_cat_item_count(0)),
           "invalid model positions must not cross group boundaries");
    EXPECT(!vehicle_is_aircraft(0) && !vehicle_is_aircraft(TEST_MODELS+1), "invalid aircraft IDs");
    EXPECT(vehicle_by_id(1)->hash == UINT64_C(0x81c17fd1616d25f4) &&
           !strcmp(vehicle_by_id(1)->name, "Akane"), "first PS5 model");
    // Multi-level navigation: Root -> Vehicles -> Vehicle Actions / first group -> Spawn
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(2000000u);
    open_app_from_home(&app, &in);

    // Go to Vehicles (row 1)
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_VEHICLES_HUB, "in Vehicles hub");
    EXPECT(phone_app_page_row_count(PHONE_PAGE_VEHICLES_HUB, 0, &in) == TEST_GROUPS + 1,
           "Vehicles hub must have Vehicle Actions plus groups");

    // Row 0 = Vehicle Actions
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_CHEAT_CAT &&
           phone_app_current_param(&app) == (int)VCHEAT_CAT_VEH_ACTIONS,
           "row 0 of Vehicles should be Vehicle Actions");
    EXPECT(vanilla_cheat_cat_count(VCHEAT_CAT_VEH_ACTIONS) >= 3, "expected >=3 vehicle actions");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);

    // Row 1 = cat 0, scroll down 2, spawn
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_VEH_CAT && phone_app_current_param(&app) == 0,
           "row 1 of Vehicles should open category 0");
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    PhoneAppOutput sp = press_btn(&app, &in, GAME_PAD_CROSS);
    const VehicleEntry *want = vehicle_cat_item(0, 2);
    EXPECT((sp.actions & PHONE_ACT_SPAWN_VEHICLE) != 0u, "Cross in vehicle category must spawn");
    EXPECT(want != NULL && sp.requested_vehicle_id == want->id,
           "requested_vehicle_id mismatch: got %u want %u",
           sp.requested_vehicle_id, want ? want->id : 0u);

    // Pop back to Vehicles hub -> cursor must still be on row 1
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_VEHICLES_HUB &&
           phone_app_selected_row(&app) == 1,
           "popping from vehicle category must preserve hub row 1");
}

static void test_world_seasons_and_direct_color_filters(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(3000000u);
    open_app_from_home(&app, &in);

    // Navigate to World & Filters (row 4 in standalone)
    for (int i = 0; i < 4; i++)
        (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_WORLD_HUB, "expected World & Filters hub");
    EXPECT(phone_app_page_row_count(PHONE_PAGE_WORLD_HUB, 0, &in) == 4, "World hub must have 4 submenus");

    // Row 1 -> Seasons (4 direct seasons)
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_CHEAT_CAT &&
           phone_app_current_param(&app) == (int)VCHEAT_CAT_SEASONS,
           "row 1 should open Seasons");
    EXPECT(vanilla_cheat_cat_count(VCHEAT_CAT_SEASONS) == 4, "expected 4 seasons");
    PhoneAppOutput sea = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((sea.actions & PHONE_ACT_RUN_CHEAT) != 0u, "Cross on season should run direct action");
    const VanillaCheat *winter = vanilla_cheat_by_id(sea.requested_cheat_id);
    EXPECT(winter != NULL && winter->action_id == VACT_SEASON_WINTER, "row 0 should be Winter");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);

    // Row 2 -> Color Filters (Direct XO-safe built-in)
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_DIRECT_CF, "row 2 should open Direct Color Filters");
    EXPECT(phone_app_page_row_count(PHONE_PAGE_DIRECT_CF, 0, &in) == DIRECT_CF_COUNT + 1,
           "Direct CF page should have Strength + %d presets", DIRECT_CF_COUNT);

    // Row 0 is Strength (starts at 8): Right -> 9, Left -> 7
    PhoneAppOutput sr = press_btn(&app, &in, GAME_PAD_RIGHT);
    EXPECT((sr.actions & PHONE_ACT_DIRECT_CF_CHANGE) != 0u && sr.want_direct_cf_strength == 9,
           "Strength right should bump 8->9, got %d", sr.want_direct_cf_strength);
    in.direct_cf_strength = sr.want_direct_cf_strength;
    PhoneAppOutput sl = press_btn(&app, &in, GAME_PAD_LEFT);
    EXPECT((sl.actions & PHONE_ACT_DIRECT_CF_CHANGE) != 0u && sl.want_direct_cf_strength == 8,
           "Strength left should drop 9->8, got %d", sl.want_direct_cf_strength);

    // Row 2 is Preset 1 (Vice Neon)
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    PhoneAppOutput cf = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((cf.actions & PHONE_ACT_DIRECT_CF_CHANGE) != 0u && cf.want_direct_cf_preset == 1,
           "Row 2 should select preset 1, got %d", cf.want_direct_cf_preset);
    EXPECT(direct_cf_preset(1) != NULL && direct_cf_preset(1)->hash != 0u, "preset 1 must have non-zero hash");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);

    // Row 3 -> Vanilla Filters (16 codes)
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_CHEAT_CAT &&
           phone_app_current_param(&app) == (int)VCHEAT_CAT_VANILLA_FILTERS,
           "row 3 should open Vanilla Filters");
    EXPECT(vanilla_cheat_cat_count(VCHEAT_CAT_VANILLA_FILTERS) == 16, "expected 16 vanilla screen filters");
}

static void test_flying_cars_submenus_and_auto_unwind(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(4000000u);
    in.addons.fly.detected = true;
    in.addons.fly.attached = true;
    in.addons.fly.in_gameplay = true;
    in.addons.fly.in_vehicle = true;
    in.addons.fly.lift = 1.0f;
    in.addons.fly.thrust = 1.0f;
    in.addons.fly.drag = 1.0f;
    snprintf(in.addons.fly.phase, sizeof(in.addons.fly.phase), "flight");

    EXPECT(phone_app_page_row_count(PHONE_PAGE_ROOT, 0, &in) == 7,
           "Flying Cars adds only the Add-Ons row to Cheats");
    open_app_from_home(&app, &in);

    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    uint32_t ccnt = 0;
    for (int armed = 0; armed <= 1; armed++) {
        in.addons.fly.enabled = (armed != 0);
        uint32_t color = armed ? 0x28C76Fu : 0xF05255u;
        (void)phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
        expect_row(slots, 0, "Add-Ons", "1 >", false);
        expect_row(slots, 1, "Instant Cheats", " >", false);
        EXPECT(ccnt == 1 && (uint32_t)circles[0].fill[0] == color, "Add-Ons state %d", armed);
        for (int i = 0; i < PHONE_VISIBLE_ROWS; ++i)
            EXPECT(!strstr(slots[10+i].html, "Flying Cars"), "no flight shortcut on root row %d", i);

        (void)press_btn(&app, &in, GAME_PAD_CROSS);
        EXPECT(phone_app_current_page(&app) == PHONE_PAGE_ADDONS_HUB, "open Add-Ons");
        EXPECT(phone_app_page_row_count(PHONE_PAGE_ADDONS_HUB, 0, &in) == 1, "single companion");
        (void)phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
        expect_row(slots, 0, "Flying Cars", "3 >", false);
        EXPECT(ccnt == 1 && (uint32_t)circles[0].fill[0] == color, "Flying Cars state %d", armed);
        (void)press_btn(&app, &in, GAME_PAD_CROSS);
        EXPECT(phone_app_current_page(&app) == PHONE_PAGE_FLYING_HUB && app.depth == 3,
               "Cheats -> Add-Ons -> Flying Cars");
        if (!armed) {
            (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
            EXPECT(phone_app_current_page(&app) == PHONE_PAGE_ADDONS_HUB &&
                   phone_app_selected_row(&app) == 0, "Back returns to Flying Cars in Add-Ons");
            (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
            EXPECT(phone_app_current_page(&app) == PHONE_PAGE_ROOT &&
                   phone_app_selected_row(&app) == 0, "Back returns to Add-Ons in Cheats");
        }
    }
    in.addons.fly.enabled = false;
    EXPECT(phone_app_page_row_count(PHONE_PAGE_FLYING_HUB, 0, &in) == 3, "Flying hub has 3 submenus");

    // The count stays put. Only the small state light changes.
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
    expect_row(slots, 0, "Flight Controls", "4 >", false);
    expect_row(slots, 1, "Flight Tuning", "4 >", false);
    EXPECT(ccnt == 1 && (uint32_t)circles[0].fill[0] == 0xF05255u, "red control light");
    in.addons.fly.enabled = true;
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
    expect_row(slots, 0, "Flight Controls", "4 >", false);
    EXPECT(ccnt == 1 && (uint32_t)circles[0].fill[0] == 0x28C76Fu, "green control light");
    in.addons.fly.enabled = false;

    // Submenu 0 -> Flight Controls (4 toggles)
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_FLY_CONTROLS, "opens Flight Controls");
    PhoneAppOutput f0 = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((f0.actions & PHONE_ACT_FLY_TOGGLE) != 0u && f0.want_fly_enabled, "row 0 toggles Flying Mode");
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    EXPECT(!press_btn(&app, &in, GAME_PAD_CROSS).actions, "cruise needs flight");
    in.addons.fly.enabled = true;
    in.addons.fly.on_wheels = true;
    EXPECT(!press_btn(&app, &in, GAME_PAD_CROSS).actions, "cruise needs takeoff");
    in.addons.fly.on_wheels = false;
    PhoneAppOutput f1 = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((f1.actions & PHONE_ACT_FLY_CRUISE) != 0u && f1.want_fly_cruise, "row 1 toggles Auto-Cruise");
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    PhoneAppOutput f2 = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((f2.actions & PHONE_ACT_FLY_SOFT) != 0u && f2.want_fly_soft, "row 2 toggles Soft Landing");
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    PhoneAppOutput f3 = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((f3.actions & PHONE_ACT_FLY_NPC) != 0u && f3.want_fly_npc, "row 3 toggles NPC Float");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);

    // Submenu 1 -> Flight Tuning (Lift, Thrust, Drag, Reset Defaults)
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_FLY_TUNING, "opens Flight Tuning");
    PhoneAppOutput tr = press_btn(&app, &in, GAME_PAD_RIGHT);
    EXPECT((tr.actions & PHONE_ACT_FLY_TUNING) != 0u && fabsf(tr.want_fly_lift - 1.05f) < 0.01f,
           "Lift Right should bump 1.00->1.05, got %.2f", tr.want_fly_lift);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    PhoneAppOutput rst = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((rst.actions & PHONE_ACT_FLY_RESET) != 0u, "row 3 should reset flight tuning");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);

    // Submenu 2 -> Flight Presets (4 presets)
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_FLY_PRESETS, "opens Flight Presets");
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    PhoneAppOutput pr = press_btn(&app, &in, GAME_PAD_CROSS);
    const FlyingCarsPreset *want_p = addons_flying_preset(2);
    EXPECT((pr.actions & PHONE_ACT_FLY_TUNING) != 0u && want_p != NULL &&
           fabsf(pr.want_fly_lift - want_p->lift) < 0.01f &&
           fabsf(pr.want_fly_thrust - want_p->thrust) < 0.01f,
           "Preset 2 must apply exact lift/thrust/drag");

    // Auto-unwind: Flying Cars disconnects while user is deep inside Flight Presets (depth 4)
    in.addons.fly.detected = false;
    in.now_us += 100000u;
    in.buttons = 0u;
    (void)phone_app_step(&app, &in);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_ROOT && app.depth == 1,
           "disconnecting Flying Cars must unwind back to Root (got page %d depth %d)",
           (int)phone_app_current_page(&app), app.depth);
}

static void test_addons_visible_on_first_screen(void)
{
    // VI-Patch only (no Flying Cars): Add-Ons leads the root list.
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(4500000u);
    in.addons.vip.detected = true;
    in.addons.vip.installed_mask = VIPF_FIRST_PERSON | VIPF_FOV | VIPF_60FPS | VIPF_WEATHER_FIX;
    in.addons.vip.active_mask = VIPF_FIRST_PERSON | VIPF_WEATHER_FIX;

    EXPECT(phone_app_page_row_count(PHONE_PAGE_ROOT, 0, &in) == 7,
           "root with one add-on suite must have 7 rows (Add-Ons + 5 core + Settings), got %d",
           phone_app_page_row_count(PHONE_PAGE_ROOT, 0, &in));
    open_app_from_home(&app, &in);
    EXPECT(phone_app_scroll_top(&app) == 0 && phone_app_selected_row(&app) == 0, "root opens at the top");

    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    uint32_t ccnt = 0;
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
    expect_row(slots, 0, "Add-Ons", "1 >", false);
    expect_row(slots, 1, "Instant Cheats", " >", false);
    expect_row(slots, 2, "Vehicles", "251 >", false);

    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_ADDONS_HUB, "row 0 opens Add-Ons hub");
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
    expect_row(slots, 0, "VI-Patch", "3 >", false);
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);

    // More companions change the Add-Ons count, never the root layout.
    in.addons.fly.detected = true;
    in.addons.ps5p.detected = true;
    in.addons.ps5p.installed_mask = PS5PF_FPS_COUNTER;
    EXPECT(phone_app_page_row_count(PHONE_PAGE_ROOT, 0, &in) == 7, "3 suites: 7 root rows");
    (void)phone_app_step(&app, &in);
    EXPECT(phone_app_selected_row(&app) == 0, "discovery preserves selected Add-Ons section");
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
    expect_row(slots, 0, "Add-Ons", "3 >", false);
    expect_row(slots, 1, "Instant Cheats", " >", false);
    expect_row(slots, 2, "Vehicles", "251 >", false);
    expect_row(slots, 3, "Player", " >", false);
    expect_row(slots, 4, "Weapons", " >", false);

    static const PhonePageId want_page[] = {
        PHONE_PAGE_ADDONS_HUB, PHONE_PAGE_CHEAT_CAT, PHONE_PAGE_VEHICLES_HUB,
        PHONE_PAGE_CHEAT_CAT, PHONE_PAGE_CHEAT_CAT, PHONE_PAGE_WORLD_HUB, PHONE_PAGE_SETTINGS
    };
    static const int want_param[] = {
        0, (int)VCHEAT_CAT_INSTANT, 0, (int)VCHEAT_CAT_PLAYER, (int)VCHEAT_CAT_WEAPONS, 0, 0
    };
    for (int r = 0; r < 7; r++) {
        EXPECT(phone_app_selected_row(&app) == r, "root cursor should be on row %d", r);
        (void)press_btn(&app, &in, GAME_PAD_CROSS);
        EXPECT(phone_app_current_page(&app) == want_page[r] && phone_app_current_param(&app) == want_param[r],
               "root row %d opened page %d param %d", r, (int)phone_app_current_page(&app),
               phone_app_current_param(&app));
        (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
        (void)press_btn(&app, &in, GAME_PAD_DOWN);
    }
}

static void test_flight_with_physique(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(4700000u);
    in.addons.phys.detected = true;
    open_app_from_home(&app, &in);

    // Flight discovery changes the count, so the same press must still open Add-Ons.
    in.addons.fly.detected = true;
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_ADDONS_HUB, "unchanged root accepts Cross");
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 0, "Flying Cars", "3 >", false);
    expect_row(slots, 1, "Physique", "5 >", false);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_FLY_CONTROLS, "reach controls from Add-Ons");
    in.addons.fly.detected = false;
    PhoneAppOutput out = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(!out.actions && phone_app_current_page(&app) == PHONE_PAGE_ADDONS_HUB &&
           phone_app_selected_row(&app) == 0, "lost flight returns to the surviving companion list");
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 0, "Physique", "5 >", false);
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_ROOT &&
           phone_app_selected_row(&app) == 0, "return to Add-Ons without moving down");
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 0, "Add-Ons", "1 >", false);
}

static void test_vipatch_v16_status_rows(void)
{
    // Boot-time rows of a v1.6 install render as green status pills and never emit a command;
    // chord rows (First Person R3+Right, No Clothing R3+Down) and the FOV slider still do.
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(4800000u);
    ViPatchAddon *vp = &in.addons.vip;
    vp->detected = true;
    vp->installed_mask = VIPF_FIRST_PERSON | VIPF_NO_CLOTHING | VIPF_FOV | VIPF_MANDY |
                         VIPF_NO_DOF | VIPF_ULTRAWIDE | VIPF_60FPS | VIPF_1080P | VIPF_PRO_PSSR |
                         VIPF_UNCENSORED | VIPF_WEATHER_FIX | VIPF_SKIP_INTRO | VIPF_CLOSE_FIX |
                         VIPF_HIDDEN_SETTINGS;
    vp->active_mask = VIPF_NO_DOF | VIPF_UNCENSORED;
    vp->ultrawide = 1u;
    vp->fov_tp_pct = 150u;

    app.phone_open = true;
    app.app_open = true;
    app.depth = 3;
    app.stack[0].page = PHONE_PAGE_ROOT;
    app.stack[1].page = PHONE_PAGE_VIPATCH_HUB;
    app.stack[2].page = PHONE_PAGE_VIPATCH_SUB;

    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    uint32_t ccnt = 0;

    app.stack[2].param = (int)VIP_SUB_VISUALS;
    app.stack[2].selected_row = 0;
    app.stack[2].scroll_top = 0;
    EXPECT(phone_app_page_row_count(PHONE_PAGE_VIPATCH_SUB, (int)VIP_SUB_VISUALS, &in) == 5, "5 Visuals rows");
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
    expect_row(slots, 0, "No Depth of Field", "On", true);
    expect_row(slots, 1, "Ultrawide", "21:9", true);
    expect_row(slots, 2, "Frame Rate", "60 FPS", true);
    expect_row(slots, 3, "Resolution", "1080p", true);
    expect_row(slots, 4, "PS5 Pro Preset", "PSSR", true);
    for (int r = 1; r < 5; r++) {
        app.stack[2].selected_row = r;
        PhoneAppOutput o = press_btn(&app, &in, GAME_PAD_CROSS);
        EXPECT((o.actions & PHONE_ACT_VIPATCH_CMD) == 0u, "Visuals status row %d must not send a command", r);
        o = press_btn(&app, &in, GAME_PAD_RIGHT);
        EXPECT((o.actions & PHONE_ACT_VIPATCH_CMD) == 0u, "Visuals status row %d must ignore Right", r);
    }

    app.stack[2].param = (int)VIP_SUB_GORE_WORLD;
    app.stack[2].selected_row = 0;
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
    expect_row(slots, 0, "Uncensored", "On", true);
    expect_row(slots, 1, "Weather Fix", "On", true);
    expect_row(slots, 2, "Skip Intro Logos", "On", true);
    expect_row(slots, 3, "Close Game Fix", "On", true);
    expect_row(slots, 4, "Hidden Settings", "On", true);
    for (int r = 1; r < 5; r++) {
        app.stack[2].selected_row = r;
        PhoneAppOutput o = press_btn(&app, &in, GAME_PAD_CROSS);
        EXPECT((o.actions & PHONE_ACT_VIPATCH_CMD) == 0u, "World status row %d must not send a command", r);
    }

    app.stack[2].param = (int)VIP_SUB_CAMERA;
    app.stack[2].selected_row = 0;
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
    expect_row(slots, 0, "First Person", "Toggle", true);
    expect_row(slots, 1, "No Clothing", "Toggle", true);
    expect_row(slots, 2, "3rd Person FOV", "150%", false);
    expect_row(slots, 3, "Mandy for Lucia", "On", true);
    PhoneAppOutput fp = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((fp.actions & PHONE_ACT_VIPATCH_CMD) != 0u && fp.vipatch_item == VIP_ITEM_FIRST_PERSON,
           "First Person row must trigger the R3+Right chord command");
    app.stack[2].selected_row = 1;
    PhoneAppOutput nc = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((nc.actions & PHONE_ACT_VIPATCH_CMD) != 0u && nc.vipatch_item == VIP_ITEM_NO_CLOTHING,
           "No Clothing row must trigger the R3+Down chord command");
    app.stack[2].selected_row = 2;
    PhoneAppOutput fov = press_btn(&app, &in, GAME_PAD_RIGHT);
    EXPECT((fov.actions & PHONE_ACT_VIPATCH_CMD) != 0u && fov.vipatch_item == VIP_ITEM_FOV_TP &&
           fov.vipatch_delta == 1, "FOV slider must step on Right");
    app.stack[2].selected_row = 3;
    PhoneAppOutput mandy = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((mandy.actions & PHONE_ACT_VIPATCH_CMD) == 0u, "Mandy status row must not send a command");
}

static PhoneHomeSample grid_sample(int count, int selected)
{
    PhoneHomeSample sample = {.child_count = PHONE_FIRST_ICON + count, .home_index = 1};
    for (int i = 0; i < count; ++i) {
        sample.measured[i] = true;
        float extra = i == selected ? 2.0f : 0.0f;
        float side = (144.0f + 2 * extra) * 20.0f;
        float *b = sample.bounds[i];
        b[0] = (96.0f + (i % 4) * 176.0f - extra) * 20.0f;
        b[1] = (488.4f + (i / 4) * 176.0f - extra) * 20.0f;
        b[2] = b[0] + side;
        b[3] = b[1] + side;
    }
    return sample;
}

static PhoneAppOutput step_home(PhoneApp *app, PhoneAppInput *in, PhoneHome *home,
                                const PhoneHomeSample *sample, uint32_t buttons, uint64_t delta_us)
{
    in->now_us += delta_us;
    in->on_home_screen = phone_home_update(home, sample, in->now_us);
    in->stock_app_count = home->app_count;
    in->native_selected_app = home->selected;
    memcpy(in->hijack_box, home->box, sizeof(in->hijack_box));
    in->buttons = buttons;
    return phone_app_step(app, in);
}

static void test_changing_home_grid(void)
{
    PhoneHome home;
    PhoneApp app;
    PhoneAppInput in = make_base_input(1000000u);
    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    uint32_t discs;

    phone_home_reset(&home);
    phone_app_init(&app);
    PhoneAppOutput out = step_home(&app, &in, &home, NULL, 0, 16667);
    EXPECT(!app.on_home_screen && !out.pad_block_mask, "never infer home from a missing first sample");

    // Native app count changes without a new phone movie. Exercise both directions.
    const int sizes[] = {14, 13, 14, 15, 16, 13};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        PhoneHomeSample grid = grid_sample(sizes[i], PHONE_HIJACK_APP_IDX);
        out = step_home(&app, &in, &home, &grid, 0, 33333);
        uint32_t n = phone_app_build_ui(&app, &in, circles, &discs, NULL, NULL, slots);
        EXPECT(app.on_home_screen && home.app_count == sizes[i] && app.icon_focused &&
               out.hide_native_label && (out.pad_block_mask & GAME_PAD_CROSS) &&
               discs == 3 && n == 1 && strstr(slots[0].html, "Cheats"),
               "a %d-icon home grid must keep the focused wand and own Cross", sizes[i]);
    }
    PhoneHomeSample grid = grid_sample(13, PHONE_HIJACK_APP_IDX);
    out = step_home(&app, &in, &home, &grid, GAME_PAD_CROSS, 16667);
    EXPECT(app.app_open && out.actions == PHONE_ACT_OPENED, "Cross still opens Cheats after resize");
    (void)step_home(&app, &in, &home, &grid, 0, 16667);
    out = step_home(&app, &in, &home, &grid, GAME_PAD_CIRCLE, 16667);
    EXPECT(out.actions == PHONE_ACT_CLOSED, "back to resized grid");

    // A full-screen stock app appended after 13 icons also produces 37 children.
    // An exact match with the original child count is insufficient evidence.
    grid.child_count++;
    grid.measured[13] = true;
    grid.bounds[13][2] = 864.0f * 20.0f;
    grid.bounds[13][3] = 1536.0f * 20.0f;
    out = step_home(&app, &in, &home, &grid, 0, 16667);
    EXPECT(!app.on_home_screen && !out.pad_block_mask && !out.hide_native_label,
           "a real stock app takes over immediately");
    (void)phone_app_build_ui(&app, &in, circles, &discs, NULL, NULL, slots);
    EXPECT(!discs, "never draw the wand over a stock app");
    out = step_home(&app, &in, &home, NULL, GAME_PAD_CROSS, 16667);
    EXPECT(!app.app_open && !out.pad_block_mask, "no stale focus after another app took over");

    grid = grid_sample(14, 4);
    out = step_home(&app, &in, &home, &grid, 0, 16667);
    EXPECT(app.on_home_screen && !app.icon_focused && !out.hide_native_label, "return to stock tile");
    out = step_home(&app, &in, &home, &grid, GAME_PAD_CROSS, 16667);
    EXPECT(!out.actions && !out.pad_block_mask, "other apps keep Cross");
}

static void test_home_after_pause_map(void)
{
    PhoneHome home;
    PhoneApp app;
    PhoneAppInput in = make_base_input(8000000u);
    phone_home_reset(&home);
    phone_app_init(&app);

    // Observed after leaving the pause map on PS5. The same phone now
    // has 38 children, 14 square icons and an empty display object at 37.
    PhoneHomeSample grid = grid_sample(14, PHONE_HIJACK_APP_IDX);
    (void)step_home(&app, &in, &home, &grid, 0, 16667);
    in.pause_map = true;
    PhoneAppOutput out = step_home(&app, &in, &home, &grid, GAME_PAD_CROSS, 16667);
    EXPECT(app.on_home_screen && !out.actions && !out.pad_block_mask && out.hide_native_label,
           "a still-selected wand under the pause map must yield Cross");
    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiPoly polygons[CAVE_UI_MAX_POLYS];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    uint32_t nc, np;
    PhoneHomeSample covered = grid_sample(14, -1);
    covered.child_count = 38;
    covered.measured[14] = true;
    out = step_home(&app, &in, &home, &covered, GAME_PAD_CIRCLE | GAME_PAD_LEFT, 5000000);
    uint32_t ns = phone_app_build_ui(&app, &in, circles, &nc, polygons, &np, slots);
    EXPECT(!out.actions && !out.pad_block_mask && out.hide_native_label && app.icon_focused &&
           nc == 3 && np > 0 && ns == 1 && strstr(slots[0].html, "Cheats"),
           "the wand must stay drawn during the map fade without taking any input");
    in.pause_map = false;
    grid.child_count = 38;
    grid.measured[14] = true;
    out = step_home(&app, &in, &home, &grid, 0, 16667);
    EXPECT(home.app_count == 14 && home.selected == 9 && app.icon_focused &&
           out.hide_native_label && (out.pad_block_mask & GAME_PAD_CROSS),
           "the zero-size child left by the pause map must not disable the wand");
    ns = phone_app_build_ui(&app, &in, circles, &nc, polygons, &np, slots);
    EXPECT(nc == 3 && np > 0 && ns == 1 && strstr(slots[0].html, "Cheats"),
           "returning from the map must draw the wand and Cheats label");
    out = step_home(&app, &in, &home, &grid, GAME_PAD_CROSS, 1000000);
    EXPECT(out.actions == PHONE_ACT_OPENED && app.app_open, "Cross after visiting the map opens Cheats");

    (void)step_home(&app, &in, &home, &grid, GAME_PAD_DOWN, 16667);
    int row = phone_app_selected_row(&app);
    in.pause_map = true;
    out = step_home(&app, &in, &home, &covered, GAME_PAD_CIRCLE | GAME_PAD_UP, 500000);
    ns = phone_app_build_ui(&app, &in, circles, &nc, polygons, &np, slots);
    EXPECT(!out.pad_block_mask && !out.actions && app.app_open && ns > 1 && strstr(slots[3].html, "Cheats"),
           "Cheats must stay painted behind the map without consuming its buttons");
    in.pause_map = false;
    out = step_home(&app, &in, &home, &grid, GAME_PAD_CIRCLE, 16667);
    EXPECT(app.app_open && !out.actions && phone_app_selected_row(&app) == row,
           "Circle held from the map must not back out of Cheats");

    // A read failure also leaves zeroes in the buffer. Never guess the
    // contents of an unknown child or skip past an actual stock panel.
    phone_home_reset(&home);
    grid.measured[14] = false;
    EXPECT(!phone_home_update(&home, &grid, in.now_us), "an unread child is not an empty map item");
    grid.measured[14] = true;
    grid.child_count++;
    grid.measured[15] = true;
    EXPECT(phone_home_update(&home, &grid, in.now_us) && home.app_count == 14,
           "repeated empty map children must not become app slots");
    grid.bounds[14][2] = 864 * 20;
    grid.bounds[14][3] = 1536 * 20;
    EXPECT(!phone_home_update(&home, &grid, in.now_us), "empty child must not hide a real panel");
    grid = grid_sample(CAVE_UI_MAX_STOCK_APPS, 5);
    grid.child_count++;
    grid.measured[CAVE_UI_MAX_STOCK_APPS] = true;
    EXPECT(phone_home_update(&home, &grid, in.now_us) && home.app_count == CAVE_UI_MAX_STOCK_APPS &&
           home.selected == 5, "map return preserves all 16 stock slots and the native selection");
}

static void test_idle_home_wand(void)
{
    PhoneApp app;
    PhoneHome home;
    phone_app_init(&app);
    phone_home_reset(&home);
    PhoneAppInput in = make_base_input(1000000u);
    PhoneHomeSample grid = grid_sample(14, PHONE_HIJACK_APP_IDX);
    grid.child_count++;
    grid.measured[14] = true;
    (void)step_home(&app, &in, &home, &grid, 0, 16667);

    // Model a lost vector layer with a surviving label. With no input or
    // change to the grid there must still be a bounded chance to repaint.
    for (int focused = 1; focused >= 0; --focused) {
        if (!focused) {
            grid = grid_sample(14, 8);
            (void)step_home(&app, &in, &home, &grid, 0, 16667);
        }
        int draws = 0, gap = 0, longest_gap = 0;
        for (int frame = 0; frame < 600; ++frame) {
            PhoneAppOutput out = step_home(&app, &in, &home, &grid, 0, 16667);
            EXPECT(!out.actions && out.hide_native_label == focused &&
                   out.pad_block_mask == (focused ? GAME_PAD_CROSS : 0),
                   "idle repaint must leave input with the selected tile");
            if (!out.ui_dirty) {
                if (++gap > longest_gap) longest_gap = gap;
                continue;
            }
            ++draws;
            gap = 0;
            CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
            CaveUiPoly polys[CAVE_UI_MAX_POLYS];
            CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
            uint32_t nc, np;
            uint32_t ns = phone_app_build_ui(&app, &in, circles, &nc, polys, &np, slots);
            EXPECT(nc == (focused ? 3u : 2u) && np == 8 && ns == (uint32_t)focused &&
                   (!focused || strstr(slots[0].html, "Cheats")), "idle redraw must restore the complete wand");
        }
        EXPECT(longest_gap < 15 && draws <= 40, "idle wand had a %d-frame gap and %d redraws in 10s",
               longest_gap, draws);
    }

    in.pause_map = true;
    PhoneAppOutput out = step_home(&app, &in, &home, &grid, 0, 1000000);
    EXPECT(!out.ui_dirty && !out.pad_block_mask, "no idle redraw or input while covered by the map");
    in.pause_map = false;
    (void)step_home(&app, &in, &home, NULL, 0, 1000000);
    out = step_home(&app, &in, &home, NULL, 0, 1000000);
    EXPECT(!out.ui_dirty && !out.pad_block_mask, "no idle redraw outside the home grid");
    grid = grid_sample(14, PHONE_HIJACK_APP_IDX);
    (void)step_home(&app, &in, &home, &grid, 0, 16667);
    out = step_home(&app, &in, &home, &grid, GAME_PAD_CROSS, 250000);
    EXPECT(out.actions == PHONE_ACT_OPENED && app.app_open, "Cross wins on the redraw deadline");
    out = step_home(&app, &in, &home, &grid, 0, 1000000);
    EXPECT(!out.ui_dirty && app.app_open, "no idle home refresh inside Cheats");
}

static void test_home_focus_gaps(void)
{
    PhoneHome home;
    PhoneApp app;
    PhoneAppInput in = make_base_input(3000000u);
    PhoneHomeSample wand = grid_sample(14, PHONE_HIJACK_APP_IDX);
    PhoneHomeSample tie = wand;
    tie.bounds[8][2] += 4 * 20;
    tie.bounds[8][3] += 4 * 20;
    phone_home_reset(&home);
    phone_app_init(&app);
    (void)step_home(&app, &in, &home, &wand, 0, 16667);
    PhoneAppOutput out = step_home(&app, &in, &home, &tie, 0, 33333);
    EXPECT(home.selected == -1 && app.icon_focused && out.hide_native_label &&
           (out.pad_block_mask & GAME_PAD_CROSS), "one ambiguous selection must not release Cross");
    out = step_home(&app, &in, &home, &wand, GAME_PAD_CROSS, 33333);
    EXPECT(out.actions == PHONE_ACT_OPENED && app.app_open, "no dead interval after focus returns");
    (void)step_home(&app, &in, &home, &wand, 0, 16667);
    (void)step_home(&app, &in, &home, &wand, GAME_PAD_CIRCLE, 16667);
    out = step_home(&app, &in, &home, NULL, 0, 33333);
    EXPECT(app.on_home_screen && app.icon_focused && out.hide_native_label &&
           (out.pad_block_mask & GAME_PAD_CROSS), "missing frame immediately after Circle");
    PhoneHomeSample partial = wand;
    memset(partial.bounds[PHONE_HIJACK_APP_IDX], 0, sizeof(partial.bounds[0]));
    out = step_home(&app, &in, &home, &partial, 0, 33333);
    EXPECT(app.on_home_screen && app.icon_focused && out.hide_native_label, "short incomplete tile read");
    out = step_home(&app, &in, &home, NULL, GAME_PAD_CROSS, PHONE_HOME_GRACE_US - 66666);
    EXPECT(!app.on_home_screen && !app.icon_focused && !out.actions && !out.pad_block_mask,
           "a run of missing frames must expire without extending the deadline");
    (void)step_home(&app, &in, &home, &wand, 0, 16667);
    out = step_home(&app, &in, &home, &tie, GAME_PAD_LEFT, 16667);
    EXPECT(!app.icon_focused && out.hide_native_label && !out.pad_block_mask,
           "moving off a tied tile gives control to the native phone");
    PhoneHomeSample other = grid_sample(14, 8);
    out = step_home(&app, &in, &home, &other, GAME_PAD_CROSS, 16667);
    EXPECT(!out.actions && !out.pad_block_mask && !out.hide_native_label, "no interception on neighbor");
    (void)step_home(&app, &in, &home, &wand, 0, 16667);
    memset(other.bounds[PHONE_HIJACK_APP_IDX], 0, sizeof(other.bounds[0]));
    out = step_home(&app, &in, &home, &other, GAME_PAD_CROSS, 16667);
    EXPECT(!out.actions && !out.pad_block_mask && !out.hide_native_label,
           "a readable neighbor wins even when the News tile is missing");
    (void)step_home(&app, &in, &home, &wand, 0, 16667);
    in.phone_open = false;
    phone_home_reset(&home);
    out = step_home(&app, &in, &home, NULL, 0, 16667);
    EXPECT(!app.icon_focused && !out.pad_block_mask, "close cancels retained focus");
    in.phone_open = true;
    out = step_home(&app, &in, &home, &tie, GAME_PAD_CROSS, 16667);
    EXPECT(!app.icon_focused && !out.pad_block_mask && !out.actions,
           "reopening never reuses the previous phone's selected tile");
}

static void test_home_pill_font_and_no_news_flash(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(5000000u);

    // Hover News icon on home screen
    PhoneAppOutput out = phone_app_step(&app, &in);
    EXPECT(out.hide_native_label, "must hide native 'News' label while hovering News");

    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    uint32_t ccnt = 0;
    uint32_t scnt = phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
    EXPECT(ccnt >= 2u, "home screen icon needs concentric circles");
    EXPECT(scnt == 1u, "focused home screen needs exactly the bottom pill slot, got %u", scnt);

    bool found_pill = false;
    for (uint32_t i = 0; i < scnt; i++) {
        if (strstr(slots[i].html, "Cheats") != NULL) {
            found_pill = true;
            EXPECT(strstr(slots[i].html, "$font15") != NULL,
                   "home pill must use $font15 (robin_pro_regular): %s", slots[i].html);
            EXPECT(strstr(slots[i].html, "size=\"30\"") != NULL,
                   "home pill must use 30pt: %s", slots[i].html);
            EXPECT(strstr(slots[i].html, "<b>") == NULL,
                   "home pill must NOT be bolded: %s", slots[i].html);
            EXPECT(slots[i].has_bg == 0u, "home pill must sit over native H13 with has_bg=0");
            EXPECT(fabsf(slots[i].num[6] - 0.85f) < 0.005f,
                   "home pill scaleX must be 0.85, got %.3f", slots[i].num[6]);
        }
    }
    EXPECT(found_pill, "home pill slot with 'Cheats' not found");

    // Transition gap (native_selected_app == -1 for 100ms): MUST hold hide_native_label = true (zero News flash!)
    in.native_selected_app = -1;
    in.now_us += 100000u;
    out = phone_app_step(&app, &in);
    EXPECT(out.hide_native_label, "hide_native_label must stay true during sel==-1 transition gap");

    // Once user lands on another stock app (e.g. app 4), release native label immediately
    in.native_selected_app = 4;
    in.now_us += 20000u;
    out = phone_app_step(&app, &in);
    EXPECT(!out.hide_native_label, "hide_native_label must clear when another stock app is selected");
}

static uint32_t fill_rgb(const float fill[2])
{
    return (uint32_t)fill[0];
}

// Every wand vertex must land strictly inside the tile box so the glyph never spills past the disc.
static void expect_wand_polys(const CaveUiPoly *polys, uint32_t pcnt, const float box[4], const char *label)
{
    static const uint32_t kCols[8] = {
        0xFFFFFFu, 0xFFE8A3u, 0xFFFFFFu, 0xFFFFFFu, 0xFFFFFFu, 0xFFFFFFu, 0xFFE8A3u, 0xFFE8A3u
    };
    EXPECT(pcnt == 8u, "%s: wand glyph needs 8 polygons, got %u", label, pcnt);
    if (pcnt != 8u)
        return;
    for (uint32_t k = 0; k < pcnt; k++) {
        EXPECT(polys[k].pt_count == 4u, "%s: poly %u must be a quad, got %u pts", label, k, polys[k].pt_count);
        EXPECT(fill_rgb(polys[k].fill) == kCols[k], "%s: poly %u color 0x%06X", label, k, fill_rgb(polys[k].fill));
        EXPECT(polys[k].fill[1] == 1.0f, "%s: poly %u must be opaque", label, k);
        for (uint32_t i = 0; i < polys[k].pt_count && i < CAVE_UI_MAX_POLY_PTS; i++) {
            float x = polys[k].pts[i][0], y = polys[k].pts[i][1];
            EXPECT(x > box[0] && x < box[2] && y > box[1] && y < box[3],
                   "%s: poly %u pt %u (%.2f, %.2f) outside tile [%.1f..%.1f]x[%.1f..%.1f]",
                   label, k, i, x, y, box[0], box[2], box[1], box[3]);
        }
    }
}

static void test_home_icon_wand_vector_glyph(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(5500000u);
    const float *box = in.hijack_box;
    float iw = box[2] - box[0], ih = box[3] - box[1];

    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiPoly polys[CAVE_UI_MAX_POLYS];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    uint32_t ccnt = 0, pcnt = 0;

    // Unfocused (another stock app selected): coral discs + wand, and NO text slot at all.
    in.native_selected_app = 4;
    (void)phone_app_step(&app, &in);
    EXPECT(!app.icon_focused, "icon must be unfocused while app 4 is selected");
    uint32_t scnt = phone_app_build_ui(&app, &in, circles, &ccnt, polys, &pcnt, slots);
    EXPECT(scnt == 0u, "unfocused home icon must emit 0 text slots, got %u", scnt);
    EXPECT(slots[0].visible == 0u && slots[0].html[0] == '\0', "unfocused slot 0 must stay blank: %s", slots[0].html);
    EXPECT(ccnt == 2u, "unfocused home icon needs 2 discs, got %u", ccnt);
    EXPECT(fill_rgb(circles[0].fill) == 0xC2225Cu && fill_rgb(circles[1].fill) == 0xE83677u,
           "idle discs must be Vice coral, got 0x%06X / 0x%06X", fill_rgb(circles[0].fill), fill_rgb(circles[1].fill));
    expect_wand_polys(polys, pcnt, box, "unfocused");
    for (uint32_t k = pcnt; k < CAVE_UI_MAX_POLYS; k++)
        EXPECT(polys[k].pt_count == 0u, "unused poly %u must stay empty", k);
    // Shaft start (2.7, 18.5) mapped through the 21% inset / 58% span transform.
    EXPECT(fabsf(polys[0].pts[0][0] - (box[0] + iw * 0.21f + 2.7f * iw * 0.58f / 24.0f)) < 0.01f &&
           fabsf(polys[0].pts[0][1] - (box[1] + ih * 0.21f + 18.5f * ih * 0.58f / 24.0f)) < 0.01f,
           "wand shaft origin mismapped: (%.3f, %.3f)", polys[0].pts[0][0], polys[0].pts[0][1]);
    for (uint32_t i = 0; i < scnt; i++)
        EXPECT(strstr(slots[i].html, "CHT") == NULL, "placeholder CHT text must be gone");

    // Focused: white ring first, coral discs, wand, and only the bottom "Cheats" pill as slot 0.
    in.native_selected_app = PHONE_HIJACK_APP_IDX;
    in.now_us += 20000u;
    PhoneAppOutput out = phone_app_step(&app, &in);
    EXPECT(app.icon_focused && out.ui_dirty, "landing on the tile must focus it and mark the UI dirty");
    scnt = phone_app_build_ui(&app, &in, circles, &ccnt, polys, &pcnt, slots);
    EXPECT(scnt == 1u, "focused home icon must emit exactly 1 slot, got %u", scnt);
    EXPECT(strstr(slots[0].html, "Cheats") != NULL && strstr(slots[0].html, "CHT") == NULL,
           "focused slot 0 must be the Cheats pill: %s", slots[0].html);
    EXPECT(slots[0].visible == 1u && slots[0].num[0] == 178.0f && slots[0].num[1] == 864.0f &&
           slots[0].num[3] == 46.0f && fabsf(slots[0].num[6] - 0.85f) < 0.005f,
           "pill must sit at the bottom pill coords, got (%.1f, %.1f) h=%.1f sx=%.2f",
           slots[0].num[0], slots[0].num[1], slots[0].num[3], slots[0].num[6]);
    EXPECT(slots[1].visible == 0u, "focused home screen must not emit a second slot");
    EXPECT(ccnt == 3u, "focused home icon needs ring + 2 discs, got %u", ccnt);
    EXPECT(fill_rgb(circles[0].fill) == 0xF5F5F7u, "focus ring must be drawn first in 0xF5F5F7");
    EXPECT(fill_rgb(circles[1].fill) == 0xC2225Cu && fill_rgb(circles[2].fill) == 0xE83677u,
           "focused idle discs must stay Vice coral");
    expect_wand_polys(polys, pcnt, box, "focused");

    // Focus moves off the tile: slot count drops 1 -> 0, which must be pushed so the cave hides the pill.
    in.native_selected_app = 4;
    in.now_us += 20000u;
    out = phone_app_step(&app, &in);
    EXPECT(!app.icon_focused && out.ui_dirty, "leaving the tile must mark the UI dirty for a re-render");
    scnt = phone_app_build_ui(&app, &in, circles, &ccnt, polys, &pcnt, slots);
    EXPECT(scnt == 0u && slots[0].visible == 0u, "pill slot must clear after focus leaves (scnt=%u)", scnt);
    EXPECT(ccnt == 2u, "unfocused icon stays drawn after focus leaves, got %u discs", ccnt);
    expect_wand_polys(polys, pcnt, box, "after focus leaves");

    // Active state: emerald discs under the same wand, for direct toggles and for Flying Cars.
    in.direct_toggles_mask = 1u;
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, polys, &pcnt, slots);
    EXPECT(ccnt == 2u && fill_rgb(circles[0].fill) == 0x1F7A38u && fill_rgb(circles[1].fill) == 0x2FB350u,
           "direct toggle must turn the discs emerald, got 0x%06X / 0x%06X",
           fill_rgb(circles[0].fill), fill_rgb(circles[1].fill));
    expect_wand_polys(polys, pcnt, box, "active (direct toggle)");
    in.direct_toggles_mask = 0u;
    in.addons.fly.detected = true;
    in.addons.fly.enabled = true;
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, polys, &pcnt, slots);
    EXPECT(fill_rgb(circles[0].fill) == 0x1F7A38u && fill_rgb(circles[1].fill) == 0x2FB350u,
           "Flying Cars enabled must turn the discs emerald");
    expect_wand_polys(polys, pcnt, box, "active (Flying Cars)");
    in.native_selected_app = PHONE_HIJACK_APP_IDX;
    in.now_us += 20000u;
    (void)phone_app_step(&app, &in);
    (void)phone_app_build_ui(&app, &in, circles, &ccnt, polys, &pcnt, slots);
    EXPECT(ccnt == 3u && fill_rgb(circles[0].fill) == 0xF5F5F7u &&
           fill_rgb(circles[1].fill) == 0x1F7A38u && fill_rgb(circles[2].fill) == 0x2FB350u,
           "focused + active must be white ring over emerald discs");
    in.addons.fly.detected = false;
    in.addons.fly.enabled = false;

    // Without a measured tile box the glyph falls back to the default News box, still inside its disc.
    PhoneAppInput def = in;
    memset(def.hijack_box, 0, sizeof(def.hijack_box));
    (void)phone_app_build_ui(&app, &def, circles, &ccnt, polys, &pcnt, slots);
    float ring[4] = {circles[0].rect[0], circles[0].rect[1],
                     circles[0].rect[0] + circles[0].rect[2], circles[0].rect[1] + circles[0].rect[3]};
    expect_wand_polys(polys, pcnt, ring, "default News box");

    // App open (Mode B): no icon geometry at all.
    open_app_from_home(&app, &in);
    scnt = phone_app_build_ui(&app, &in, circles, &ccnt, polys, &pcnt, slots);
    EXPECT(scnt > 0u && ccnt == 0u && pcnt == 0u,
           "open app must emit slots only (scnt=%u ccnt=%u pcnt=%u)", scnt, ccnt, pcnt);
    EXPECT(polys[0].pt_count == 0u, "open app must zero the polygon table");
    (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
    EXPECT(!app.app_open, "Circle at root closes the app");

    // Off the home screen (stock app open): nothing drawn.
    in.on_home_screen = false;
    in.now_us += 20000u;
    out = phone_app_step(&app, &in);
    EXPECT(out.ui_dirty, "leaving the home screen must push a re-render");
    pcnt = 77u;
    scnt = phone_app_build_ui(&app, &in, circles, &ccnt, polys, &pcnt, slots);
    EXPECT(scnt == 0u && ccnt == 0u && pcnt == 0u,
           "off home screen must draw nothing (scnt=%u ccnt=%u pcnt=%u)", scnt, ccnt, pcnt);

    // Phone closed: nothing drawn, and a NULL polygon table stays safe on the home screen.
    in.on_home_screen = true;
    in.phone_open = false;
    in.now_us += 20000u;
    (void)phone_app_step(&app, &in);
    pcnt = 77u;
    scnt = phone_app_build_ui(&app, &in, circles, &ccnt, polys, &pcnt, slots);
    EXPECT(scnt == 0u && ccnt == 0u && pcnt == 0u,
           "closed phone must draw nothing (scnt=%u ccnt=%u pcnt=%u)", scnt, ccnt, pcnt);
    in.phone_open = true;
    in.now_us += 20000u;
    (void)phone_app_step(&app, &in);
    pcnt = 77u;
    scnt = phone_app_build_ui(&app, &in, circles, &ccnt, NULL, &pcnt, slots);
    EXPECT(pcnt == 0u && ccnt >= 2u, "NULL polygon table must report 0 polygons and keep the discs");
}

static void verify_page_ui(PhoneApp *app, const PhoneAppInput *in, const char *label)
{
    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    CaveUiPoly polys[CAVE_UI_MAX_POLYS];
    uint32_t ccnt = 0, pcnt = 77u;
    uint32_t scnt = phone_app_build_ui(app, in, circles, &ccnt, polys, &pcnt, slots);
    EXPECT(ccnt <= CAVE_UI_MAX_CIRCLES, "%s: circle_count %u overflow", label, ccnt);
    EXPECT(pcnt == 0u, "%s: open app page must emit no icon polygons, got %u", label, pcnt);
    EXPECT(scnt > 0u && scnt <= CAVE_UI_MAX_SLOTS, "%s: bad slot_count %u", label, scnt);

    for (uint32_t i = 0; i < scnt; i++) {
        if (slots[i].visible)
            EXPECT(slots[i].num[0] >= 0 && slots[i].num[1] >= 0 &&
                   slots[i].num[0] + slots[i].num[2] <= 512 && slots[i].num[1] + slots[i].num[3] <= 1024,
                   "%s slot %u exceeds the phone", label, i);
        size_t len = strlen(slots[i].html);
        EXPECT(len < CAVE_UI_HTML_CAP - 1u,
               "%s slot %u truncated (%zu bytes): %s", label, i, len, slots[i].html);
        if (strstr(slots[i].html, "<font") != NULL) {
            EXPECT(strstr(slots[i].html, "</font>") != NULL,
                   "%s slot %u missing </font> (truncated?): %s", label, i, slots[i].html);
        }
    }
}

static void test_all_pages_html_never_truncates(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(6000000u);

    // Turn on EVERY add-on & feature with worst-case long badges
    in.addons.fly.detected = true;
    in.addons.fly.attached = true;
    in.addons.fly.in_gameplay = true;
    in.addons.fly.in_vehicle = true;
    in.addons.fly.enabled = true;
    in.addons.fly.cruise_active = true;
    in.addons.fly.soft_landing = true;
    in.addons.fly.npc_float = true;
    in.addons.phys.detected = true;
    in.addons.phys.heap_scanned = true;
    in.addons.phys.float_slots = 42;
    for (int i = 0; i < PHYS_SLIDER_COUNT; i++) {
        in.addons.phys.body_set[i] = true;
        in.addons.phys.body_cur[i] = addons_phys_slider_by_idx(i)->is_signed ? -5.0f : 5.0f;
    }
    in.addons.fly.npc_floating_count = 12;
    in.addons.fly.speed_mps = 148.5f;
    in.addons.fly.altitude_m = 324.0f;
    in.addons.fly.lift = 1.85f;
    in.addons.fly.thrust = 1.95f;
    in.addons.fly.drag = 1.50f;
    snprintf(in.addons.fly.phase, sizeof(in.addons.fly.phase), "flight");

    in.addons.vip.detected = true;
    in.addons.vip.has_owntog = true;
    in.addons.vip.has_owntog_cf = true;
    in.addons.vip.has_owntog_dism = true;
    in.addons.vip.installed_mask = VIPF_ALL;
    in.addons.vip.active_mask = VIPF_ALL;
    in.addons.vip.fov_tp_pct = 135;
    in.addons.vip.fov_fp_row = 20;
    in.addons.vip.ultrawide = 2;
    in.addons.vip.dismember_pct = 100;
    in.addons.vip.cf_preset = 7;
    in.addons.vip.cf_strength = 10;
    in.addons.vip.freecam_on = true;
    in.addons.vip.freecam_speed = 64.0f;

    in.addons.ps5p.detected = true;
    in.addons.ps5p.installed_mask = PS5PF_ALL;
    in.addons.ps5p.fps_counter_visible = true;

    in.direct_cf_preset = 3;
    in.direct_cf_strength = 10;
    in.direct_toggles_mask = VTOG_GOD_MODE | VTOG_NO_FALL | VTOG_VEH_GOD | VTOG_FREEZE_TIME;
    in.save_guard_clears = 42;

    app.phone_open = true;
    app.app_open = true;
    app.depth = 2;
    app.stack[0].page = PHONE_PAGE_ROOT;

    static const PhonePageId simple_pages[] = {
        PHONE_PAGE_ROOT, PHONE_PAGE_FLYING_HUB, PHONE_PAGE_FLY_CONTROLS,
        PHONE_PAGE_FLY_TUNING, PHONE_PAGE_FLY_PRESETS, PHONE_PAGE_VEHICLES_HUB,
        PHONE_PAGE_WORLD_HUB, PHONE_PAGE_DIRECT_CF, PHONE_PAGE_ADDONS_HUB,
        PHONE_PAGE_VIPATCH_HUB, PHONE_PAGE_PS5PATCHES, PHONE_PAGE_SETTINGS,
        PHONE_PAGE_PHYSIQUE_HUB, PHONE_PAGE_PHYS_FAT, PHONE_PAGE_PHYS_MUSCLE, PHONE_PAGE_PHYS_SLIDERS_HUB
    };
    for (size_t p = 0; p < sizeof(simple_pages) / sizeof(simple_pages[0]); p++) {
        app.depth = (simple_pages[p] == PHONE_PAGE_ROOT) ? 1 : 2;
        int top = app.depth - 1;
        app.stack[top].page = simple_pages[p];
        app.stack[top].param = 0;
        int n = phone_app_page_row_count(simple_pages[p], 0, &in);
        for (int r = 0; r < n; r++) {
            app.stack[top].selected_row = r;
            app.stack[top].scroll_top = (r >= PHONE_VISIBLE_ROWS) ? (r - PHONE_VISIBLE_ROWS + 1) : 0;
            verify_page_ui(&app, &in, phone_app_page_title(simple_pages[p], 0));
        }
    }

    // Sweep every built-in vehicle.
    app.depth = 3;
    for (int c = 0; c < TEST_GROUPS; c++) {
        app.stack[2].page = PHONE_PAGE_VEH_CAT;
        app.stack[2].param = c;
        int n = vehicle_cat_item_count(c);
        for (int r = 0; r < n; r++) {
            app.stack[2].selected_row = r;
            app.stack[2].scroll_top = (r >= PHONE_VISIBLE_ROWS) ? (r - PHONE_VISIBLE_ROWS + 1) : 0;
            verify_page_ui(&app, &in, vehicle_cat_name(c));
        }
    }

    for (int z = 0; z < PHYS_ZONE_COUNT; ++z) {
        app.stack[2].page = PHONE_PAGE_PHYS_ZONE;
        app.stack[2].param = z;
        for (int r = 0; r < addons_phys_zone_count(z); ++r) {
            app.stack[2].selected_row = r;
            app.stack[2].scroll_top = r >= PHONE_VISIBLE_ROWS ? r - PHONE_VISIBLE_ROWS + 1 : 0;
            verify_page_ui(&app, &in, addons_phys_zone_label(z));
        }
    }

    // Sweep every cheat category & every VI-Patch submenu!
    for (int c = 0; c < (int)VCHEAT_CAT_COUNT; c++) {
        app.stack[2].page = PHONE_PAGE_CHEAT_CAT;
        app.stack[2].param = c;
        int n = phone_app_page_row_count(PHONE_PAGE_CHEAT_CAT, c, &in);
        for (int r = 0; r < n; r++) {
            app.stack[2].selected_row = r;
            app.stack[2].scroll_top = (r >= PHONE_VISIBLE_ROWS) ? (r - PHONE_VISIBLE_ROWS + 1) : 0;
            verify_page_ui(&app, &in, vanilla_cheat_cat_title((VanillaCheatCat)c));
        }
    }
    for (int s = (int)VIP_SUB_CAMERA; s <= (int)VIP_SUB_COLOR_FILTER; s++) {
        app.stack[2].page = PHONE_PAGE_VIPATCH_SUB;
        app.stack[2].param = s;
        int n = phone_app_page_row_count(PHONE_PAGE_VIPATCH_SUB, s, &in);
        for (int r = 0; r < n; r++) {
            app.stack[2].selected_row = r;
            app.stack[2].scroll_top = (r >= PHONE_VISIBLE_ROWS) ? (r - PHONE_VISIBLE_ROWS + 1) : 0;
            verify_page_ui(&app, &in, phone_app_page_title(PHONE_PAGE_VIPATCH_SUB, s));
        }
    }
}

static void test_section_counts_and_paging(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(7000000);
    in.addons.phys.detected = true;
    open_app_from_home(&app, &in);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    uint32_t cc;
    for (int active = 0; active <= 1; ++active) {
        in.addons.phys.modified_entries = active;
        in.addons.phys.body_set[24] = active;
        strcpy(in.addons.phys.fat_tier, active ? "custom" : "stock");
        strcpy(in.addons.phys.muscle_tier, active ? "bodybuilder" : "stock");
        uint32_t color = active ? 0x28C76Fu : 0xF05255u;
        phone_app_build_ui(&app, &in, circles, &cc, NULL, NULL, slots);
        expect_row(slots, 0, "Physique", "5 >", false);
        EXPECT(cc == 1 && (uint32_t)circles[0].fill[0] == color, "Physique status %d", active);
        (void)press_btn(&app, &in, GAME_PAD_CROSS);
        phone_app_build_ui(&app, &in, circles, &cc, NULL, NULL, slots);
        expect_row(slots, 0, "Fat Presets", "7 >", false);
        expect_row(slots, 1, "Muscle Presets", "5 >", false);
        expect_row(slots, 2, "Body Sliders", "36 >", false);
        EXPECT(cc == 3, "three state lights");
        for (int i = 0; i < 3; ++i) {
            EXPECT((uint32_t)circles[i].fill[0] == color &&
                   circles[i].rect[0] + circles[i].rect[2] < slots[10+i].num[0] &&
                   circles[i].rect[1] > slots[5+i].num[1] &&
                   circles[i].rect[1] + circles[i].rect[3] < slots[5+i].num[1] + slots[5+i].num[3],
                   "light beside section %d", i);
        }
        (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
    }
    // A new first row must not steal Physique's selection.
    in.addons.fly.detected = true;
    (void)phone_app_step(&app, &in);
    EXPECT(phone_app_selected_row(&app) == 1, "Physique retained after Flying Cars arrived");
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    in.addons.phys.detected = false;
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_ADDONS_HUB,
           "disconnect and confirm in one frame must not enter another mod");
    in.addons.fly.detected = false;
    (void)phone_app_step(&app, &in);
    (void)press_btn(&app, &in, GAME_PAD_UP);
    in.cheat_unlock_enabled = true;
    phone_app_build_ui(&app, &in, circles, &cc, NULL, NULL, slots);
    expect_row(slots, 4, "Settings", "3 >", false);
    in.powers.available = true;
    phone_app_build_ui(&app, &in, circles, &cc, NULL, NULL, slots);
    expect_row(slots, 4, "Settings", "4 >", false);
    in.powers.available = false;
    EXPECT(cc && (uint32_t)circles[cc - 1].fill[0] == 0x28C76Fu, "settings state follows scroll");
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    (void)press_btn(&app, &in, GAME_PAD_RIGHT);
    EXPECT(phone_app_selected_row(&app) == 5, "jump a page in Vehicles");
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_VEH_CAT, "enter group");
    for (int i = 0; i < 9; ++i)
        EXPECT(!press_btn(&app, &in, GAME_PAD_RIGHT).actions, "paging never spawns");
    EXPECT(phone_app_selected_row(&app) == 18 && phone_app_scroll_top(&app) == 14, "clamp at end");
    (void)press_btn(&app, &in, GAME_PAD_LEFT);
    EXPECT(phone_app_selected_row(&app) == 13, "page back");
}

static void test_held_navigation(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(1000000);
    open_app_from_home(&app, &in);
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_VEHICLES_HUB, "open vehicle categories");

    uint64_t start = in.now_us;
    in.buttons = GAME_PAD_DOWN;
    const uint32_t offsets[] = {0, 299999, 300000, 429999, 430000, 560000, 690000, 820000, 904999, 905000};
    const int rows[] =         {1, 1,      2,      2,      3,      4,      5,      6,      6,      7};
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        in.now_us = start + offsets[i];
        PhoneAppOutput out = phone_app_step(&app, &in);
        EXPECT(phone_app_selected_row(&app) == rows[i] && !out.actions,
               "held Down at %u us, wanted %d got %d", offsets[i], rows[i], phone_app_selected_row(&app));
    }
    in.buttons |= GAME_PAD_CROSS;
    in.now_us += 10000;
    (void)phone_app_step(&app, &in);
    in.buttons = GAME_PAD_DOWN;
    in.now_us += 500000;
    (void)phone_app_step(&app, &in);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_VEH_CAT && phone_app_selected_row(&app) == 0,
           "don't carry a held direction into the new list");
}

static void test_root_selection_after_discovery(void)
{
    // Exercise every before/after combination of the four optional companions.
    for (int before = 0; before < 16; ++before) {
        for (int after = 0; after < 16; ++after) {
            PhoneApp app;
            phone_app_init(&app);
            PhoneAppInput in = make_base_input(1000000);
            for (int pass = 0; pass < 2; ++pass) {
                int state = pass ? after : before;
                in.addons.fly.detected = (state & 1) != 0;
                in.addons.phys.detected = (state & 2) != 0;
                in.addons.vip.detected = (state & 4) != 0;
                in.addons.ps5p.detected = (state & 8) != 0;
                if (pass == 0) {
                    open_app_from_home(&app, &in);
                    (void)press_btn(&app, &in, GAME_PAD_UP); // wrap to Settings
                } else {
                    in.now_us += 100000;
                    (void)phone_app_step(&app, &in);
                }
                int count = phone_app_page_row_count(PHONE_PAGE_ROOT, 0, &in);
                EXPECT(count == (state ? 7 : 6), "only Add-Ons may extend the root (%d)", state);
                EXPECT(phone_app_selected_row(&app) == count - 1 &&
                       phone_app_scroll_top(&app) == count - PHONE_VISIBLE_ROWS,
                       "keep Settings selected through discovery %d -> %d", before, state);
            }
            PhoneAppOutput out = press_btn(&app, &in, GAME_PAD_CROSS);
            EXPECT(!out.actions && phone_app_current_page(&app) == PHONE_PAGE_SETTINGS,
                   "Settings stays actionable after discovery %d -> %d", before, after);
        }
    }
}

static void test_vanilla_sequencer_and_chords(void)
{
    VanillaCheatSeq seq;
    vanilla_seq_init(&seq);

    // Find a pad-sequence cheat
    const VanillaCheat *pad_cheat = NULL;
    for (int i = 0; i < vanilla_cheat_cat_count(VCHEAT_CAT_VANILLA_FILTERS); i++) {
        const VanillaCheat *c = vanilla_cheat_in_cat(VCHEAT_CAT_VANILLA_FILTERS, i);
        if (c && c->kind == VCHEAT_PAD_SEQUENCE && c->seq && c->seq[0]) {
            pad_cheat = c;
            break;
        }
    }
    EXPECT(pad_cheat != NULL, "expected at least one pad-sequence cheat");
    if (pad_cheat) {
        uint64_t t = 1000000u;
        EXPECT(vanilla_seq_start(&seq, pad_cheat->id, t), "failed to start pad sequence");
        uint16_t done_id = 0;
        bool saw_dpad = false;
        for (int step = 0; step < 300; step++) {
            t += 20000u;
            uint32_t mask = 0;
            uint16_t did = 0;
            bool active = vanilla_seq_step(&seq, t, &mask, &did);
            if (mask & (GAME_PAD_UP | GAME_PAD_DOWN | GAME_PAD_LEFT | GAME_PAD_RIGHT))
                saw_dpad = true;
            if (did) done_id = did;
            if (!active) break;
        }
        EXPECT(saw_dpad, "pad sequence should emit D-pad presses");
        EXPECT(done_id == pad_cheat->id, "pad sequence done_id mismatch");
    }

    // Chord injection (e.g. VI-Patch R3+Right for First Person)
    uint64_t t = 2000000u;
    uint32_t chord = GAME_PAD_R3 | GAME_PAD_RIGHT;
    EXPECT(vanilla_seq_start_chord(&seq, chord, 120000u, t), "failed to start chord");
    uint32_t mask = 0;
    uint16_t did = 0;
    EXPECT(vanilla_seq_step(&seq, t + 50000u, &mask, &did) && mask == chord,
           "chord should output exact mask while active");
    EXPECT(!vanilla_seq_step(&seq, t + 130000u, &mask, &did) && mask == 0u,
           "chord should complete after dur_us");
}

static void test_settings_opt_in_toggles_and_unlock_validator(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(7000000u);
    EXPECT(!in.save_guard_enabled && !in.cheat_unlock_enabled, "Settings toggles must default Off");

    open_app_from_home(&app, &in);
    for (int i = 0; i < 5; i++)
        (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_SETTINGS, "entered Settings page");
    EXPECT(phone_app_page_row_count(PHONE_PAGE_SETTINGS, 0, &in) == 3, "Settings has 2 toggles and Stream Effects");
    in.powers.available = true;
    EXPECT(phone_app_page_row_count(PHONE_PAGE_SETTINGS, 0, &in) == 4, "Settings shows Powers (Beta) when script hook is live");
    EXPECT(phone_app_page_row_count(PHONE_PAGE_POWERS_HUB, 0, &in) == PG_COUNT + 1, "Powers + Stop");
    PhoneApp save = app;
    for (int i = 0; i < 3; ++i) (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_POWERS_HUB, "Powers hub");
    const PhonePageId pages[] = {PHONE_PAGE_POWERS_SELF, PHONE_PAGE_POWERS_VEH, PHONE_PAGE_POWERS_COMBAT,
                                 PHONE_PAGE_POWERS_WORLD, PHONE_PAGE_POWERS_CHAOS, PHONE_PAGE_POWERS_MODELS,
                                 PHONE_PAGE_POWERS_GARAGE, PHONE_PAGE_POWERS_CAMERA, PHONE_PAGE_POWERS_GUNS,
                                 PHONE_PAGE_POWERS_SQUAD, PHONE_PAGE_PROPS, PHONE_PAGE_TELEPORTS, PHONE_PAGE_MODULES};
    const int base[] = {6, 5, 0, 3, 5, 0, 1, 0, 0, 0, 6, 4, 4};
    const PowerCmdKind legacy[PG_COUNT][6] = {
        [PG_SELF] = {POWER_CMD_SUPER_JUMP, POWER_CMD_NEVER_WANTED, POWER_CMD_WANTED_STARS,
                     POWER_CMD_WANTED_STARS, POWER_CMD_NO_RAGDOLL, POWER_CMD_HEAL},
        [PG_VEH] = {POWER_CMD_RANDOM_PAINT, POWER_CMD_RAINBOW_CAR, POWER_CMD_VEH_BOOST,
                    POWER_CMD_VEH_HOP, POWER_CMD_DESPAWN_VEH},
        [PG_WORLD] = {POWER_CMD_WEATHER, POWER_CMD_TIME, POWER_CMD_FREEZE_TIME},
        [PG_CHAOS] = {POWER_CMD_TP_WAYPOINT, POWER_CMD_SKYDIVE, POWER_CMD_LAUNCH_TRAFFIC,
                      POWER_CMD_SPAWN_GUARD, POWER_CMD_DESPAWN_GUARDS}
    };
    const CreatorAction commands[][6] = {
        {CREATOR_SPAWN, CREATOR_DELETE_LAST, CREATOR_CLEAR, CREATOR_SAVE_BUILD, CREATOR_LOAD, CREATOR_DELETE_BUILD},
        {CREATOR_PRESET, CREATOR_SAVE_POINT, CREATOR_SAVED, CREATOR_DELETE_POINT},
        {CREATOR_ALLOW_PROPS, CREATOR_ALLOW_TP, CREATOR_BANNER, CREATOR_CUE}
    };
    for (PowerGroup g = 0; g < PG_COUNT; ++g) {
        (void)press_btn(&app, &in, GAME_PAD_CROSS);
        EXPECT(phone_app_current_page(&app) == pages[g], "Powers page %d", g);
        if (g == PG_GARAGE) {
            verify_page_ui(&app, &in, "Save current car");
            (void)press_btn(&app, &in, GAME_PAD_LEFT);
            PhoneAppOutput save_car = press_btn(&app, &in, GAME_PAD_CROSS);
            EXPECT(save_car.power_cmd == POWER_CMD_SAVE_GARAGE && save_car.power_val == 10, "save slot wraps");
        }
        int row = base[g];
        for (int i = 0; i < row; ++i) {
            if (g >= PG_PROPS) {
                CreatorAction op = commands[g - PG_PROPS][i];
                if (op == CREATOR_SPAWN || op == CREATOR_PRESET || op == CREATOR_SAVE_BUILD ||
                    op == CREATOR_SAVE_POINT || op == CREATOR_BANNER || op == CREATOR_CUE)
                    (void)press_btn(&app, &in, GAME_PAD_LEFT);
                verify_page_ui(&app, &in, phone_app_page_title(pages[g], 0));
                PhoneAppOutput cmd = press_btn(&app, &in, GAME_PAD_CROSS);
                EXPECT(cmd.actions & PHONE_ACT_POWER_CMD && cmd.power_cmd == POWER_CMD_CREATOR &&
                       cmd.creator_cmd == op, "creator action %d", op);
                int expected = g == PG_PROPS ? (i == 0 ? PROP_COUNT-1 : i >= 3 ? PROP_SLOTS : 0) :
                               g == PG_TELEPORTS ? (i == 0 ? PLACE_SPACE_DROP : TELEPORT_SLOTS) :
                               i < 2 ? 1 : i == 2 ? BANNER_COUNT-1 : CUE_COUNT-1;
                EXPECT(cmd.power_val == expected, "creator action %d value %d", op, cmd.power_val);
            } else if (g != PG_GARAGE) {
                PhoneAppOutput cmd = press_btn(&app, &in, GAME_PAD_CROSS);
                EXPECT((cmd.actions & PHONE_ACT_POWER_CMD) && cmd.power_cmd == legacy[g][i],
                       "legacy command group %d row %d", g, i);
                if (cmd.power_cmd == POWER_CMD_WANTED_STARS)
                    EXPECT(cmd.power_val == (i == 2 ? 5 : 0), "set/clear wanted level");
            }
            (void)press_btn(&app, &in, GAME_PAD_DOWN);
        }
        if (g == PG_MODULES) {
            PhoneAppOutput toast = press_btn(&app, &in, GAME_PAD_CROSS);
            EXPECT(toast.power_cmd == POWER_CMD_TOAST, "Test toast uses native HUD");
            ++row;
        }
        for (StreamPower id = 0; id < SP_COUNT; ++id) {
            if (stream_power_specs[id].group != g) continue;
            verify_page_ui(&app, &in, stream_power_specs[id].label);
            if (id == SP_CAR_TRICK) (void)press_btn(&app, &in, GAME_PAD_LEFT);
            if (id == SP_VEHICLE_CATAPULT || id == SP_TRAFFIC_TURBO ||
                id == SP_SLOW_MOTION || id == SP_RAINING_ANIMALS || id == SP_SWAP_ANIMAL ||
                id == SP_VEHICLE_WRAP || id == SP_VEHICLE_STANCE || id == SP_TOP_SPEED_BOOST || id == SP_SCREEN_GRADING)
                (void)press_btn(&app, &in, GAME_PAD_RIGHT);
            PhoneAppOutput o = press_btn(&app, &in, GAME_PAD_CROSS);
            EXPECT((o.actions & PHONE_ACT_POWER_CMD) && o.power_cmd == POWER_CMD_STREAM &&
                   o.power_id == id, "action %s", stream_power_specs[id].id);
            if (id == SP_SWAP_ANIMAL) EXPECT(o.power_val == ANIMAL_CAT, "choose cat");
            if (id >= SP_SHOCKWAVE && id <= SP_VEHICLE_SPINOUT)
                EXPECT(valid_chaos_value(id, (uint32_t)o.power_val), "bounded phone impulse");
            if (id == SP_VEHICLE_STANCE) EXPECT(o.power_val == STANCE_HIGH, "choose high stance");
            if (id == SP_VEHICLE_WRAP) EXPECT(o.power_val == WRAP_GOLD, "choose gold");
            if (id == SP_TOP_SPEED_BOOST) EXPECT(o.power_val == 30, "choose speed");
            if (id == SP_VEHICLE_CATAPULT) EXPECT(o.power_val == 60, "choose catapult height");
            if (id == SP_TRAFFIC_TURBO) EXPECT(o.power_val == 45, "choose traffic speed");
            if (id == SP_SCREEN_GRADING) EXPECT(o.power_val == GRADE_FILM, "choose film");
            if (id == SP_SPAWN_GARAGE_CAR) EXPECT(o.power_val == 10, "shared slot");
            if (id == SP_CAR_TRICK) EXPECT(o.power_val == TRICK_WHEELIE, "choose trick");
            if (id == SP_SLOW_MOTION) EXPECT(o.power_val == 40, "choose time scale");
            if (id == SP_RAINING_ANIMALS) EXPECT(o.power_val == 4, "choose dog count");
            (void)press_btn(&app, &in, GAME_PAD_DOWN);
            ++row;
        }
        EXPECT(phone_app_page_row_count(pages[g], 0, &in) == row, "Powers page count %d", g);
        (void)press_btn(&app, &in, GAME_PAD_CIRCLE);
        (void)press_btn(&app, &in, GAME_PAD_DOWN);
    }
    PhoneAppOutput stop = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((stop.actions & PHONE_ACT_STREAM_RUN) && stop.stream_id == FX_CLEAR, "Stop without active scene");
    app = save;
    in.powers.available = false;

    // Row 0: AutoSave Guard toggle On via Cross, then Off via Left
    PhoneAppOutput s1 = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((s1.actions & PHONE_ACT_SAVE_GUARD_TOG) != 0u && s1.want_save_guard, "AutoSave Guard -> ON");
    in.save_guard_enabled = true;
    PhoneAppOutput s2 = press_btn(&app, &in, GAME_PAD_LEFT);
    EXPECT((s2.actions & PHONE_ACT_SAVE_GUARD_TOG) != 0u && !s2.want_save_guard, "AutoSave Guard -> OFF");
    in.save_guard_enabled = false;

    // Row 1: Unlock All Cheats toggle On via Right, then Off via Cross
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    PhoneAppOutput u1 = press_btn(&app, &in, GAME_PAD_RIGHT);
    EXPECT((u1.actions & PHONE_ACT_CHEAT_UNLOCK_TOG) != 0u && u1.want_cheat_unlock, "Unlock Cheats -> ON");
    in.cheat_unlock_enabled = true;
    in.cheat_unlock_count = 61;
    verify_page_ui(&app, &in, "Settings (Unlock ON)");
    in.save_guard_enabled = true;
    verify_page_ui(&app, &in, "Settings (Both ON)");

    PhoneAppOutput u2 = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((u2.actions & PHONE_ACT_CHEAT_UNLOCK_TOG) != 0u && !u2.want_cheat_unlock, "Unlock Cheats -> OFF");

    // Verify strict ps5_validate_unlock_states()
    size_t tcnt = 0;
    const uint32_t *targets = vanilla_unlock_hashes(&tcnt);
    EXPECT(tcnt == VANILLA_UNLOCK_COUNT, "expected 61 unlock hashes, got %zu", tcnt);

    uint32_t ids[256];
    uint8_t states[256];
    memset(ids, 0, sizeof(ids));
    memset(states, 0, sizeof(states));
    ids[10] = VANILLA_UNLOCK_STORY_HASH;
    states[10] = VANILLA_UNLOCK_BIT;
    for (size_t i = 0; i < tcnt; i++) {
        ids[20 + i * 3] = targets[i];
        states[20 + i * 3] = (i % 2 == 0) ? 0u : 1u;
    }

    uint32_t matched_idx[64];
    uint32_t entry_cnt = 0;
    EXPECT(ps5_validate_unlock_states(ids, states, 256, targets, tcnt,
                                      VANILLA_UNLOCK_STORY_HASH, matched_idx, &entry_cnt),
           "valid unlock table must pass validation");
    EXPECT(entry_cnt == VANILLA_UNLOCK_COUNT, "expected 61 matched entries, got %u", entry_cnt);

    // Reject garbage byte in states[]
    states[5] = 0x80u;
    EXPECT(!ps5_validate_unlock_states(ids, states, 256, targets, tcnt,
                                       VANILLA_UNLOCK_STORY_HASH, matched_idx, &entry_cnt),
           "high-bit garbage in states[] must be rejected");
    states[5] = 0u;

    // Reject missing STORY unlock bit
    states[10] = 0u;
    EXPECT(!ps5_validate_unlock_states(ids, states, 256, targets, tcnt,
                                       VANILLA_UNLOCK_STORY_HASH, matched_idx, &entry_cnt),
           "missing STORY unlock bit must be rejected");
}

typedef struct {
    uint32_t ids[3];
    uint8_t states[3];
    uint64_t fail;
    int writes;
} UnlockImage;

static bool unlock_read(void *ctx, uint64_t addr, void *dst, size_t len)
{
    UnlockImage *im = ctx;
    if (addr >= 100 && addr < 112 && len == 4)
        memcpy(dst, &im->ids[(addr - 100) / 4], len);
    else if (addr >= 200 && addr < 203 && len == 1)
        memcpy(dst, &im->states[addr - 200], len);
    else
        return false;
    return true;
}

static bool unlock_write(void *ctx, uint64_t addr, const void *src, size_t len)
{
    UnlockImage *im = ctx;
    if (addr < 200 || addr >= 203 || len != 1 || addr == im->fail)
        return false;
    im->writes++;
    memcpy(&im->states[addr - 200], src, len);
    return true;
}

static void test_unlock_restore(void)
{
    const CheatUnlockCache found = { .located = true, .ids_va = 100, .states_va = 200,
        .entry_count = 3, .table_count = 3, .indices = {0, 1, 2}, .hashes = {11, 22, 33} };
    UnlockImage im = { .ids = {11, 22, 33}, .states = {1, 2, 0} };
    PlayerStatsMem mem = {unlock_read, unlock_write, &im, 0};
    CheatUnlockCache cache = found;
    EXPECT(ps5_update_unlock_states(&mem, &cache, true) && cache.active && im.writes == 2,
           "only set missing unlock bits");
    EXPECT(ps5_update_unlock_states(&mem, &cache, true) && im.writes == 2, "enable is idempotent");
    im.states[0] |= 4;
    im.ids[2]++;
    EXPECT(!ps5_update_unlock_states(&mem, &cache, false) && im.writes == 2 && cache.active,
           "stale ID late in table blocks the entire restore");
    im.ids[2]--;
    im.fail = 202;
    EXPECT(!ps5_update_unlock_states(&mem, &cache, false) && cache.restore_pending &&
           im.states[0] == 5 && im.states[1] == 2, "preserve unrelated flags and pre-existing unlocks");
    im.fail = 0;
    EXPECT(ps5_update_unlock_states(&mem, &cache, false) && !cache.active &&
           im.states[2] == 0 && im.writes == 4, "retry only outstanding restore");
    cache = found;
    im.fail = 202;
    EXPECT(!ps5_update_unlock_states(&mem, &cache, true) && !cache.active &&
           im.states[0] == 5 && im.states[1] == 2 && im.states[2] == 0, "partial enable rolls back");
    uint8_t zeros[16] = {0};
    EXPECT(ps5_find_zero_gap(zeros, sizeof(zeros), SIZE_MAX, 8, 1) == SIZE_MAX, "oversize gap");
    EXPECT(ps5_find_zero_gap(zeros, sizeof(zeros), 1, 8, SIZE_MAX) == SIZE_MAX, "oversize margin");
}

static void test_ui_ownership(void)
{
    const uint64_t stock = 1, phone = 2, other = 3;
    EXPECT(phone_ui_owner(stock, stock, 0) == PHONE_UI_STOCK, "normal startup");
    EXPECT(phone_ui_owner(other, stock, 0) == PHONE_UI_OTHER, "another menu is present at launch");
    EXPECT(phone_ui_owner(0, stock, phone) == PHONE_UI_UNKNOWN, "failed read cannot prove ownership");
    EXPECT(phone_ui_owner(0, stock, 0) == PHONE_UI_UNKNOWN, "two missing values never match");
    EXPECT(phone_ui_owner(phone, stock, phone) == PHONE_UI_OURS, "normal shutdown");
    EXPECT(phone_ui_owner(stock, stock, phone) == PHONE_UI_STOCK, "already released");
    EXPECT(phone_ui_owner(other, stock, phone) == PHONE_UI_OTHER, "another menu took over");

    // A prior successful check is not permission to act after another owner arrives.
    uint64_t live = stock;
    EXPECT(phone_ui_owner(live, stock, 0) == PHONE_UI_STOCK, "initial check passes");
    live = other;
    EXPECT(phone_ui_owner(live, stock, phone) != PHONE_UI_STOCK, "lost launch race");
    EXPECT(!phone_ui_can_restore(live, stock, phone, stock), "keep the new owner's UI on reload");
    EXPECT(!phone_ui_can_restore(0, stock, phone, stock), "unknown owner blocks restore");
    EXPECT(!phone_ui_can_restore(phone, stock, phone, other), "never replay a saved foreign owner");
    EXPECT(!phone_ui_can_restore(stock, stock, phone, stock), "already restored is a no-op");
    EXPECT(phone_ui_can_restore(phone, stock, phone, stock), "restore only our own change");
}

static void test_stream_controls(void)
{
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in = make_base_input(7000000u);
    open_app_from_home(&app, &in);
    for (int i = 0; i < 5; i++) (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    for (int i = 0; i < 2; i++) (void)press_btn(&app, &in, GAME_PAD_DOWN);
    (void)press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(phone_app_current_page(&app) == PHONE_PAGE_STREAM, "Settings opens Stream Effects");
    EXPECT(!in.stream.remote, "stream defaults off");
    verify_page_ui(&app, &in, "Stream Effects (standalone)");
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 0, "Streamer Mode", "PIN: Off", false);
    // For all 32 combinations, every action row must fire precisely its visible ID.
    for (unsigned mask = 0; mask <= FX_TIMED_MASK; ++mask) {
        if (mask & ~FX_TIMED_MASK) continue;
        PhoneApp test = app;
        PhoneAppInput list = in;
        list.stream.supported = mask;
        (void)phone_app_step(&test, &list);
        int rows = phone_app_page_row_count(PHONE_PAGE_STREAM, 0, &list);
        int row = 2;
        (void)press_btn(&test, &list, GAME_PAD_DOWN);
        PhoneAppOutput tags = press_btn(&test, &list, GAME_PAD_CROSS);
        EXPECT(tags.actions == PHONE_ACT_NAMETAGS && tags.nametags_enabled, "donor switch mask %u", mask);
        (void)press_btn(&test, &list, GAME_PAD_DOWN);
        PhoneAppOutput overlay = press_btn(&test, &list, GAME_PAD_CROSS);
        EXPECT(overlay.actions == PHONE_ACT_OVERLAY && overlay.overlay_enabled, "overlay switch mask %u", mask);
        if (mask) {
            (void)press_btn(&test, &list, GAME_PAD_DOWN);
            EXPECT(!(press_btn(&test, &list, GAME_PAD_CROSS).actions & PHONE_ACT_STREAM_RUN),
                   "idle Clear for mask %u", mask);
            ++row;
        }
        for (int i = 1; i < FX_CLEAR; ++i) {
            if (i != FX_PLANE && !(mask & FX_BIT(i))) continue;
            (void)press_btn(&test, &list, GAME_PAD_DOWN);
            ++row;
            CaveUiSlot entries[CAVE_UI_MAX_SLOTS];
            phone_app_build_ui(&test, &list, NULL, NULL, NULL, NULL, entries);
            expect_row(entries, row - phone_app_scroll_top(&test), stream_labels[i].label, "Run", false);
            PhoneAppOutput click = press_btn(&test, &list, GAME_PAD_CROSS);
            EXPECT((click.actions & PHONE_ACT_STREAM_RUN) && click.stream_id == (StreamId)i,
                   "mask %u row %d sends ID %d", mask, row, i);
        }
        EXPECT(rows == row + 1, "mask %u row count", mask);
    }
    PhoneAppOutput o = press_btn(&app, &in, GAME_PAD_RIGHT);
    EXPECT(!(o.actions & PHONE_ACT_STREAM_SWITCH), "no accidental arm with directional keys");
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((o.actions & PHONE_ACT_STREAM_SWITCH) && o.allow_stream, "confirm enables access");
    EXPECT(stream_set_remote(&in.stream, o.allow_stream, in.now_us / 1000), "pair through phone switch");
    char shown[16];
    snprintf(shown, sizeof(shown), "PIN: %s", in.stream.pairing_pin);
    EXPECT(strlen(in.stream.pairing_pin) == 6, "six digits on the phone");
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 0, "Streamer Mode", shown, false);
    EXPECT(slots[10].num[0] + slots[10].num[2] <= slots[15].num[0], "room for PIN beside label");
    verify_page_ui(&app, &in, "Stream Effects (paired)");
    PhoneApp panic = app;
    PhoneAppInput paired = in;
    paired.stream.supported = FX_TIMED_MASK;
    paired.powers.available = true;
    paired.powers.active_count = 12;
    paired.busy_vehicle_id = 1;
    (void)phone_app_step(&panic, &paired);
    for (int i = 0; i < 3; ++i) (void)press_btn(&panic, &paired, GAME_PAD_DOWN);
    CaveUiSlot panic_slots[CAVE_UI_MAX_SLOTS];
    phone_app_build_ui(&panic, &paired, NULL, NULL, NULL, NULL, panic_slots);
    expect_row(panic_slots, 0, "Streamer Mode", shown, false);
    expect_row(panic_slots, 3, "All Clear", "12 active", false);
    PhoneAppOutput stop = press_btn(&panic, &paired, GAME_PAD_CROSS);
    EXPECT(stop.actions == PHONE_ACT_STREAM_RUN && stop.stream_id == FX_CLEAR,
           "panic remains available while a vehicle is queued");
    EXPECT(strstr(slots[29].html, "Plane only"), "stream switch does not promise timed effects");
    // Reproduce closing the phone with a direction still held and only the plane available.
    PhoneApp closing = app;
    PhoneAppInput live = in;
    live.buttons = GAME_PAD_UP;
    live.now_us += 60000u;
    (void)phone_app_step(&closing, &live);
    live.on_home_screen = live.phone_open = false;
    const uint32_t controls[] = {GAME_PAD_UP, 0, GAME_PAD_L3, GAME_PAD_R3, 0};
    for (size_t i = 0; i < sizeof(controls) / sizeof(*controls); ++i) {
        live.now_us += 200000u;
        live.buttons = controls[i];
        o = phone_app_step(&closing, &live);
        EXPECT(!o.actions && !o.pad_block_mask && !closing.hold_btn && !closing.app_open,
               "closed stream menu yields gameplay controls on step %zu", i);
    }
    // A running effect never owns buttons once the pause map covers the phone.
    PhoneApp paused = app;
    PhoneAppInput covered = in;
    covered.pause_map = true;
    covered.stream.active = FX_HURRICANE;
    covered.stream.phase = FX_RUNNING;
    covered.stream.seconds = 11;
    covered.stream.supported = FX_TIMED_MASK;
    const uint32_t pause_keys[] = {GAME_PAD_UP, GAME_PAD_CROSS, GAME_PAD_CIRCLE, GAME_PAD_L3, 0};
    for (size_t i = 0; i < sizeof(pause_keys)/sizeof(*pause_keys); ++i) {
        covered.buttons = pause_keys[i];
        covered.now_us += 50000;
        o = phone_app_step(&paused, &covered);
        EXPECT(!o.actions && !o.pad_block_mask && !paused.hold_btn,
               "pause map keeps input during stream action at step %zu", i);
    }
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((o.actions & PHONE_ACT_STREAM_SWITCH) && !o.allow_stream, "confirm disables access");
    EXPECT(stream_set_remote(&in.stream, o.allow_stream, in.now_us / 1000), "disarm through phone switch");
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 0, "Streamer Mode", "PIN: Off", false);
    EXPECT(!strstr(slots[15].html, shown), "discard old pairing display");
    EXPECT(phone_app_page_row_count(PHONE_PAGE_STREAM, 0, &in) == 4, "three switches and a plane");
    in.nametags_enabled = true;
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 1, "3D Donor Tags", "On", false);
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(o.actions == PHONE_ACT_NAMETAGS && !o.nametags_enabled, "tag switch independent of network");
    in.nametags_enabled = false;
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 1, "3D Donor Tags", "Off", false);
    o = press_btn(&app, &in, GAME_PAD_RIGHT);
    EXPECT(o.actions == PHONE_ACT_NAMETAGS && o.nametags_enabled, "right enables donor tags");
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 2, "In-Game Overlay", "Off", false);
    EXPECT(strstr(slots[29].html, "donor messages") && strstr(slots[30].html, "X Toggle"), "overlay hint");
    o = press_btn(&app, &in, GAME_PAD_RIGHT);
    EXPECT(o.actions == PHONE_ACT_OVERLAY && o.overlay_enabled, "right enables overlay with stream off");
    in.overlay_enabled = true;
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 2, "In-Game Overlay", "On", false);
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(o.actions == PHONE_ACT_OVERLAY && !o.overlay_enabled, "confirm disables overlay");
    o = press_btn(&app, &in, GAME_PAD_LEFT);
    EXPECT(o.actions == PHONE_ACT_OVERLAY && !o.overlay_enabled, "left disables overlay");
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    expect_row(slots, 3, "Spawn Dodo", "Run", false);
    EXPECT(strstr(slots[29].html, "Spawns one plane") && strstr(slots[30].html, "X Run"),
           "native action is visible without scrolling and has the correct hint");
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((o.actions & PHONE_ACT_STREAM_RUN) && o.stream_id == FX_PLANE, "only native action");
    in.plane_wait = 30;
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(!(o.actions & PHONE_ACT_STREAM_RUN), "plane cooldown");
    in.plane_wait = 0;
    in.stream.supported = FX_TIMED_MASK & ~FX_BIT(FX_WATER);
    EXPECT(phone_app_page_row_count(PHONE_PAGE_STREAM, 0, &in) == 9, "partial catalog hides water");
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(!(o.actions & (PHONE_ACT_STREAM_RUN | PHONE_ACT_STREAM_SWITCH)) &&
           phone_app_selected_row(&app) == 0, "no confirmation during a catalog change");
    for (int i = 0; i < 4; ++i) (void)press_btn(&app, &in, GAME_PAD_DOWN);
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((o.actions & PHONE_ACT_STREAM_RUN) && o.stream_id == FX_HURRICANE, "manual test while LAN off");
    in.stream.active = FX_HURRICANE;
    in.stream.phase = FX_STARTING;
    in.stream.seconds = 2;
    phone_app_build_ui(&app, &in, NULL, NULL, NULL, NULL, slots);
    EXPECT(strstr(slots[29].html, "Waiting for the game"), "pending does not imply applied");
    in.stream.phase = FX_RUNNING;
    in.stream.seconds = 10;
    verify_page_ui(&app, &in, "Stream Effects (active)");
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(!(o.actions & PHONE_ACT_STREAM_RUN), "busy rejects repeat");
    (void)press_btn(&app, &in, GAME_PAD_UP);
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((o.actions & PHONE_ACT_STREAM_RUN) && o.stream_id == FX_CLEAR, "stop active effect");
    in.stream.active = FX_NONE;
    in.stream.phase = FX_IDLE;
    in.stream.seconds = 0;
    for (int i = 0; i < 4; i++) (void)press_btn(&app, &in, GAME_PAD_DOWN);
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((o.actions & PHONE_ACT_STREAM_RUN) && o.stream_id == FX_PLANE, "manual plane");
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((o.actions & PHONE_ACT_STREAM_RUN) && o.stream_id == FX_DOG, "skip unavailable water");
    in.stream.supported = FX_TIMED_MASK;
    EXPECT(phone_app_page_row_count(PHONE_PAGE_STREAM, 0, &in) == 10, "all six, clear and three switches");
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(!o.actions, "changing the list cannot substitute Flood for Dog");
    for (int i = 0; i < 8; ++i) (void)press_btn(&app, &in, GAME_PAD_DOWN);
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((o.actions & PHONE_ACT_STREAM_RUN) && o.stream_id == FX_WATER, "manual flood");
    in.stream.active = FX_WATER;
    in.stream.phase = FX_RESTORING;
    verify_page_ui(&app, &in, "Stream Effects (restoring water)");
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT(!(o.actions & PHONE_ACT_STREAM_RUN), "no overlapping flood during recovery");
    in.stream.active = FX_NONE;
    in.stream.phase = FX_IDLE;
    in.stream.seconds = 0;
    (void)press_btn(&app, &in, GAME_PAD_DOWN);
    verify_page_ui(&app, &in, "Stream Effects (last row)");
    o = press_btn(&app, &in, GAME_PAD_CROSS);
    EXPECT((o.actions & PHONE_ACT_STREAM_RUN) && o.stream_id == FX_DOG, "last row dog");
}

int main(void)
{
    test_stream_controls();
    test_ui_ownership();
    test_standalone_root_without_addons();
    test_player_page_max_stats_row();
    test_vehicles_catalog_and_subcategories();
    test_world_seasons_and_direct_color_filters();
    test_flying_cars_submenus_and_auto_unwind();
    test_addons_visible_on_first_screen();
    test_flight_with_physique();
    test_vipatch_v16_status_rows();
    test_changing_home_grid();
    test_home_after_pause_map();
    test_idle_home_wand();
    test_home_focus_gaps();
    test_home_pill_font_and_no_news_flash();
    test_home_icon_wand_vector_glyph();
    test_all_pages_html_never_truncates();
    test_section_counts_and_paging();
    test_held_navigation();
    test_root_selection_after_discovery();
    test_vanilla_sequencer_and_chords();
    test_settings_opt_in_toggles_and_unlock_validator();
    test_unlock_restore();

    if (g_failures != 0) {
        fprintf(stderr, "test_phone_menu: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("test_phone_menu: ALL PASSED (%d built-in vehicles, %d cheats, %d color filters + Off)\n",
           TEST_MODELS, vanilla_cheat_total_count(), direct_cf_count() - 1);
    return 0;
}
