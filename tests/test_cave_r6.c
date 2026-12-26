#include "cave_fixture.h"
#include "ps5_injector.h"
static uint8_t *map_marker;
#undef GTA6_RVA_WAYPOINT_MGR
#define GTA6_RVA_WAYPOINT_MGR ((uintptr_t)&map_marker)
#include "cave_teleports.h"

static void *deleted_vehicle;
static void *raw_deleted_last;
static unsigned raw_vehicles;
static _Alignas(8) uint8_t vehicle_pool[0x30];
static uintptr_t vehicle_pool_ptr = (uintptr_t)vehicle_pool;
static uint32_t vehicle_flags;
static void record_raw_vehicle(void *vehicle)
{
    CHECK(!in_vehicle);
    if (vehicle == car) CHECK(vehicle_flags == 0x1ffff);
    raw_deleted_last = vehicle;
    ++raw_vehicles;
}
static void record_delete(void *vehicle)
{
    CHECK(!deleted_vehicle);
    deleted_vehicle = vehicle;
}
#undef GTA6_RVA_DELETE_VEHICLE
#define GTA6_RVA_DELETE_VEHICLE ((uintptr_t)record_delete)
#undef GTA6_RVA_VEHICLE_POOL_PTR
#define GTA6_RVA_VEHICLE_POOL_PTR ((uintptr_t)&vehicle_pool_ptr)
#undef GTA6_RVA_ENTITY_DELETE_RAW
#define GTA6_RVA_ENTITY_DELETE_RAW ((uintptr_t)record_raw_vehicle)
#include "cave_tags.h"
#include "cave_weather.h"
#include <math.h>

static CaveUiBlock ui;
static uint32_t slot;
static float views[2 * (0x730 / 4)];
static unsigned shapes, fields, clears, fills, rectangles, html, shown, hidden, embedded;
static unsigned ui_calls, finds, remove_children, hidden_mask;
static bool root_unavailable, banner_fill;
static unsigned multiline, expected_accent;
static double field[4], pill[6], accent[6];
static unsigned weather_sets, releases_weather, probes, collisions;
static uint64_t moved_xy, moved_z, moved_guid;
static bool loaded;

static double number(const CaveUiVal *v)
{
    double d;
    CHECK(v->type == 5);
    memcpy(&d, &v->value, sizeof(d));
    return d;
}

static bool in_ui(const void *p)
{
    return (uintptr_t)p >= (uintptr_t)&ui && (uintptr_t)p < (uintptr_t)&ui + sizeof(ui);
}

static void primitive(const CaveUiVal *v)
{
    CHECK(!in_ui(v) && !(v->type & 0x40) && !v->reserved2);
    CHECK(v->reserved0 == UINT64_MAX && v->reserved1 == UINT64_MAX);
}

static bool find_root(void *movie, CaveUiVal *out, const char *name, CaveUiVal *args, int count, int zero)
{
    ++ui_calls;
    ++finds;
    CHECK(movie && !count && !args && !zero && name == ui.str[UI_STR_ROOT]);
    CHECK(out == &ui.hud_vals[HUD_ROOT]);
    if (root_unavailable) return false;
    fixture_link(movie, out, 1);
    return true;
}

static bool create(void *movie, CaveUiVal *out, const char *cls, CaveUiVal *args, int count, int zero)
{
    ++ui_calls;
    CHECK(movie && !count && !args && !zero);
    if (cls == ui.str[UI_STR_SHAPE]) {
        CHECK(out == &ui.hud_vals[HUD_SHAPE]);
        fixture_link(movie, out, 5);
        ++shapes;
    } else {
        CHECK(cls == ui.str[UI_STR_TEXTFIELD] && in_ui(out));
        fixture_link(movie, out, 10 + fields++);
    }
    return true;
}

static bool member(void *movie, uintptr_t obj, const char *key, CaveUiVal *v, int a, int b)
{
    ++ui_calls;
    CHECK(movie && obj == 5 && !a && !b && key == ui.str[UI_STR_GRAPHICS]);
    CHECK(v == &ui.hud_vals[HUD_GRAPHICS]);
    fixture_link(movie, v, 6);
    return true;
}

static bool set_member(void *movie, uintptr_t obj, const char *key, CaveUiVal *v, int a, int b)
{
    ++ui_calls;
    CHECK(movie && obj >= 10 && obj < 42 && !a && !b);
    primitive(v);
    if (key == ui.str[UI_STR_MULTILINE]) {
        CHECK(v->type == 2 && v->value == (obj == ui.hud_banner_val.value));
        if (v->value) ++multiline;
    } else if (key == ui.str[UI_STR_SELECTABLE] || key == ui.str[UI_STR_MOUSEENABLED] ||
               key == ui.str[UI_STR_TABENABLED]) {
        CHECK(v->type == 2 && !v->value);
    } else if (key == ui.str[UI_STR_HTMLTEXT]) {
        CHECK(in_ui((void *)(uintptr_t)v->value));
        if (obj == ui.hud_banner_val.value) CHECK(v->value == (uintptr_t)ui.banner_html);
        CHECK(v->type == 6 && strstr((const char *)(uintptr_t)v->value, "</font></p>"));
        ++html;
    } else if (key == ui.str[UI_STR_VISIBLE]) {
        if (v->value) {
            banner_fill = obj == ui.hud_banner_val.value;
            expected_accent = 0xffe866;
            if (!banner_fill) {
                unsigned i = 0;
                while (i < STREAM_IPC_MAX_TAGS && ui.hud_vals[HUD_FIELD0 + i].value != obj) ++i;
                CHECK(i < STREAM_IPC_MAX_TAGS);
                if (ipc.tags[i].entity_type == GTA6_HANDLE_TYPE_PED) expected_accent = 0x38bdf8;
            }
            ++shown;
        }
        else {
            ++hidden;
            hidden_mask |= 1u << (obj - 10);
        }
    } else if (key == ui.str[UI_STR_EMBEDFONTS]) {
        CHECK(v->type == 2 && v->value == 1);
        ++embedded;
    } else {
        for (unsigned i = UI_STR_X; i <= UI_STR_H; ++i)
            if (key == ui.str[i]) field[i] = number(v);
    }
    return true;
}

static bool invoke(void *movie, uintptr_t obj, CaveUiVal *out, const char *name, CaveUiVal *args, int count)
{
    ++ui_calls;
    CHECK(movie && obj && !out);
    if (name == ui.str[UI_STR_ADDCHILD] || name == ui.str[UI_STR_REMOVECHILD]) {
        CHECK(obj == 1 && count == 1 && in_ui(args) && (args->type & 0x40));
        if (name == ui.str[UI_STR_REMOVECHILD]) ++remove_children;
        return true;
    }
    CHECK(count ? args != NULL : args == NULL);
    for (int i = 0; i < count; ++i) primitive(&args[i]);
    if (name == ui.str[UI_STR_CLEAR]) { CHECK(obj == 6 && !count); ++clears; }
    else if (name == ui.str[UI_STR_BEGINFILL]) {
        CHECK(obj == 6 && count == 2);
        unsigned color = (unsigned)number(args);
        if (!(fills % 2)) CHECK(color == 0x0e0f13 && number(args+1) == (banner_fill ? .86f : .85f));
        else CHECK(color == expected_accent && number(args+1) == 1);
        ++fills;
    } else if (name == ui.str[UI_STR_ROUNDRECT]) {
        CHECK(obj == 6 && count == 6 && number(args+2) > 0);
        double *rect = rectangles++ % 2 ? accent : pill;
        for (unsigned i = 0; i < 6; ++i) rect[i] = number(args + i);
    } else CHECK(name == ui.str[UI_STR_ENDFILL] && !count);
    return true;
}

#undef GTA6_RVA_CAM_VIEW_BUF
#undef GTA6_RVA_CAM_RENDER_SLOT
#undef GTA6_RVA_UI_GET_MEMBER
#undef GTA6_RVA_UI_SET_MEMBER
#undef GTA6_RVA_UI_INVOKE_METHOD
#undef GTA6_RVA_UI_FIND_OBJECT
#undef GTA6_RVA_UI_CREATE_OBJECT
#define GTA6_RVA_CAM_VIEW_BUF ((uintptr_t)views)
#define GTA6_RVA_CAM_RENDER_SLOT ((uintptr_t)&slot)
#define GTA6_RVA_UI_GET_MEMBER ((uintptr_t)member)
#define GTA6_RVA_UI_SET_MEMBER ((uintptr_t)set_member)
#define GTA6_RVA_UI_INVOKE_METHOD ((uintptr_t)invoke)
#define GTA6_RVA_UI_FIND_OBJECT ((uintptr_t)find_root)
#define GTA6_RVA_UI_CREATE_OBJECT ((uintptr_t)create)
#include "cave_ui.h"
#include "cave_hud.h"

static void projection(void)
{
    TagCamera cam;
    float *v = views + 0x730 / 4;
    v[0xc0/4] = 3;
    v[0xd0/4 + 2] = 5;
    v[0xe0/4 + 1] = -2;
    v[0x80/4] = 1;
    v[0x94/4] = 2;
    CHECK(!tag_camera(&cam, views, 2) && !tag_camera(&cam, views, 1));
    CHECK(tag_camera(&cam, views, 0));
    float sx, sy, dist;
#define PROJECT(x,y,z) tag_project(&cam, (float[3]){x,y,z}, &sx, &sy, &dist)
    CHECK(PROJECT(0, 10, 0) && sx == .5f && sy == .5f && dist == 10);
    CHECK(PROJECT(2, 10, 1) && fabsf(sx - .6f) < .0001f && fabsf(sy - .4f) < .0001f);
    CHECK(!PROJECT(0, -3, 0) && !PROJECT(0, 0, 0));
    CHECK(!PROJECT(10, 10, 0) && !PROJECT(-10, 10, 0));
    CHECK(!PROJECT(0, 10, 4.7f) && !PROJECT(0, 10, -4.7f));
    CHECK(PROJECT(0, .5f, 0) && PROJECT(0, 120, 0));
    CHECK(!PROJECT(0, .49f, 0) && !PROJECT(0, 120.01f, 0) && !PROJECT(NAN, 15, 0));
    v[0xf0/4 + 1] = -10;
    CHECK(tag_camera(&cam, views, 0) && PROJECT(0, 0, 0) && dist == 10);
#undef PROJECT
}

static void nametags(void)
{
    uint64_t guard_id[2] = {3, 0};
    animals[0][GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_PED;
    ipc.nametags_enabled = 1;
    tag_register(&shared, &ipc, animals[0], guard_id, GTA6_HANDLE_TYPE_PED, "Jo");
    CHECK(ipc.tags[0].z_offset == 1.15f && !strcmp(ipc.tags[0].label, "Jo"));
    VehicleTagRequest *q = &ipc.vehicle_tag;
    q->ptr = (uintptr_t)car;
    q->handle = 2;
    q->model = 123;
    strcpy(q->label, "WiM l\xc3\xa9!");
    uintptr_t mi = (uintptr_t)model;
    memcpy(car + GTA6_ENT_MODEL_INFO_OFF, &mi, 8);
    memcpy(model + GTA6_MODEL_INFO_HASH_OFF, &q->model, 8);
    ++q->seq;
    tags_tick(&shared, &ipc);
    CHECK(q->seq == q->ack && !ipc.tags[1].entity_type);
    last_cheat = 2;
    ++q->seq;
    tags_tick(&shared, &ipc);
    CHECK(q->seq == q->ack && ipc.tags[1].ptr == (uintptr_t)car && ipc.tags[1].z_offset == 1.85f);
    CHECK(!strcmp(ipc.tags[1].label, q->label));
    ipc.magic = STREAM_IPC_MAGIC;
    ipc.version = STREAM_IPC_VERSION;
    ipc.ready = shared.in_gameplay = ipc.in_gameplay = 1;
    shared.stream_block_addr = (uintptr_t)&ipc;
    FixtureMovie other = {0}, hud = {0}, replacement = {0};
    HudCandidates live = {.count = 2, .movies = {{19, (uintptr_t)&other}, {20, (uintptr_t)&hud}}};
    CHECK(!ps5_prepare_ui_block(&ui, &live));
    ui.hud_candidates = live;
    ui.hud_candidates_seq = 2;
    UiCtx c = {&shared, &ui, &hud, 0};
    shared.in_gameplay = 0;
    hud_render(&c, 20);
    shared.in_gameplay = 1;
    ipc.in_gameplay = 0;
    hud_render(&c, 20);
    ipc.in_gameplay = 1;
    hud_render(&c, 19); // listed object, wrong movie
    hud_render(&c, 21);
    ui.hud_candidates.hud_pause_hide = 1;
    hud_render(&c, 20);
    ui.hud_candidates.hud_pause_hide = 0;
    CHECK(!ui_calls && !ui.hud_target_obj && !ui.hud_root_ok);

    root_unavailable = true;
    hud_render(&c, 20);
    CHECK(ui_calls == 1 && finds == 1 && !ui.hud_target_obj && !hud.count);
    root_unavailable = false;
    shared.frame_seq = 37;
    hud_render(&c, 20);
    CHECK(ui.hud_target_obj == 20 && ui.hud_gen == 1 && ui.hud_root_ok && ui.hud_renders == 1);
    CHECK(ui.hud_movie == (uintptr_t)&hud && finds == 2 && hud.count == 5);
    fixture_check_links(&hud);
    CHECK(shapes == 1 && fields == 2 && shown == 2 && html == 2 && fills == 4 && rectangles == 4);
    CHECK(embedded == fields);
    CHECK(!strcmp(ui.tag_html[0], "<p align=\"center\"><font face=\"$font30\" size=\"58\" color=\"#FFFFFF\">Jo</font></p>"));
    // The vehicle has three wide glyphs (including one two-byte glyph), three narrow and one regular.
    CHECK(pill[2] == 76 + 3*52 + 3*22 + 38 && pill[3] == 88 && pill[4] == 48 && pill[5] == 48);
    CHECK(pill[0] + pill[2]/2 == 1920 && fabs(pill[1] + 88 - ipc.tags[1].sy*2160) < .001);
    CHECK(field[0] == pill[0] + 10 && field[1] == pill[1] + 6 && field[2] == pill[2] - 10 && field[3] == 88);
    CHECK(accent[0] == pill[0] + 10 && accent[1] == pill[1] + 12 && accent[2] == 10 && accent[3] == 64);
    CHECK(accent[4] == 10 && accent[5] == 10);
    CHECK(ipc.tags[0].visible && ipc.tags[1].visible && ipc.tags[1].sy < ipc.tags[0].sy);
    ui.target_obj = 45;
    hud_render(&c, 20);
    CHECK(shapes == 1 && fields == 2 && shown == 4 && html == 2 && clears == 1);
    tag_register(&shared, &ipc, animals[0], guard_id, GTA6_HANDLE_TYPE_PED, "J");
    hud_render(&c, 20);
    CHECK(html == 3 && !strcmp(ui.tag_html[0], TAG_HTML_PREFIX "J" TAG_HTML_SUFFIX));
    ipc.nametags_enabled = 0;
    hud_render(&c, 20);
    CHECK(!ipc.tags[0].visible && !ipc.tags[1].visible && hidden == 2);
    ipc.nametags_enabled = 1;
    ui.hud_candidates.hud_pause_hide = 1;
    ui.hud_candidates_seq += 2;
    hud_render(&c, 20);
    CHECK(hidden == 4 && clears == 4 && finds == 2);
    fixture_check_links(&hud);

    // A partial publication or a long gap in acquires cannot transfer ownership.
    unsigned before = ui_calls;
    ++ui.hud_candidates_seq;
    ui.hud_candidates.count = 0;
    hud_render(&c, 20);
    ui.hud_candidates.movies[0] = live.movies[1];
    ui.hud_candidates.movies[1] = live.movies[0];
    ui.hud_candidates.count = 2;
    ui.hud_candidates.hud_pause_hide = 0;
    ++ui.hud_candidates_seq;
    shared.frame_seq += 600;
    c.movie = &other;
    hud_render(&c, 19);
    CHECK(ui.hud_target_obj == 20 && !other.count && ui_calls == before);
    c.movie = &hud;
    shared.in_gameplay = 0;
    hud_render(&c, 20);
    CHECK(!ipc.tags[0].visible && !ipc.tags[1].visible && ui_calls == before);
    fixture_check_links(&hud);
    shared.in_gameplay = 1;

    // Detach works even after stream shutdown, with a candidate write in flight.
    for (unsigned i = 2; i < STREAM_IPC_MAX_TAGS; ++i)
        CHECK(ui_create_add(&c, 1, UI_STR_TEXTFIELD, &ui.hud_vals[HUD_FIELD0 + i]));
    CHECK(hud.count == HUD_VALUES);
    shared.stream_block_addr = 0;
    ui.hide_all = 1;
    ++ui.hud_candidates_seq;
    hidden_mask = 0;
    before = ui_calls;
    c.movie = &other;
    hud_render(&c, 20);
    c.movie = &hud;
    hud_render(&c, 19);
    CHECK(ui_calls == before && !ui.hud_hidden);
    hud_render(&c, 20);
    hud_render(&c, 20);
    CHECK(hidden == 12 && hidden_mask == 0xff && ui.hud_hidden && clears == 5 && !remove_children);
    fixture_check_links(&hud);

    // Re-run the daemon's reload preparation at the same address. Redraw the
    // unchanged names without rediscovering the root or making new children.
    CHECK(ps5_prepare_ui_block(&ui, &live));
    CHECK(ui.hud_target_obj == 20 && ui.hud_movie == (uintptr_t)&hud && ui.hud_root_ok == 1);
    CHECK(ui.hud_gen == 1 && ui.hud_last_frame == shared.frame_seq && !ui.hud_renders);
    CHECK(!ui.hide_all && !ui.hud_hidden && !ui.probe_generation && !ui.hud_candidates_seq);
    CHECK(!ui.tag_text[0][0] && !ui.tag_text[1][0] && !ui.hud_candidates.count);
    fixture_check_links(&hud);
    shared.stream_block_addr = (uintptr_t)&ipc;
    hud_render(&c, 20);
    CHECK(finds == 2 && shapes == 1 && fields == 8 && html == 5 && shown == 8 && clears == 6);
    CHECK(ui.hud_gen == 1 && ui.hud_renders == 1 && !remove_children);
    ui.hud_candidates = live;
    ui.hud_candidates_seq = 2;
    hud_render(&c, 20);
    CHECK(ui.probe_generation == 2 && finds == 2 && html == 5 && shown == 10);
    fixture_check_links(&hud);

    // A real unload retires the old pair. Its replacement still needs both
    // gameplay snapshots before it can ask for a root.
    fixture_unload(&hud);
    ui.hud_candidates.movies[1].movie = (uintptr_t)&replacement;
    ui.hud_candidates_seq += 2;
    c.movie = &replacement;
    ipc.in_gameplay = 0;
    before = ui_calls;
    hud_render(&c, 20);
    CHECK(!ui.hud_target_obj && !ui.hud_movie && !ui.hud_root_ok && ui_calls == before);
    for (unsigned i = 0; i < HUD_VALUES; ++i)
        CHECK(!ui.hud_vals[i].value && ui.hud_vals[i].reserved0 == UINT64_MAX);
    ipc.in_gameplay = 1;
    hud_render(&c, 20);
    CHECK(ui.hud_gen == 2 && finds == 3 && shapes == 2 && fields == 10 && html == 7);
    fixture_unload(&replacement);
    ui.hud_candidates.count = 1; // the stale second entry is outside the published list
    ui.hud_candidates_seq += 2;
    c.movie = &other;
    hud_render(&c, 19);
    CHECK(ui.hud_target_obj == 19 && ui.hud_gen == 3 && finds == 4 && html == 9);
    fixture_unload(&other);
    tag_clear(&ipc, GTA6_HANDLE_TYPE_VEHICLE, (uintptr_t)car);
    CHECK(!ipc.tags[1].entity_type && ipc.tags[0].entity_type);
    animals[0][GTA6_ENT_TYPE_OFF] = 0;
    tags_tick(&shared, &ipc);
    CHECK(!ipc.tags[0].entity_type);
    ++q->seq;
    tags_tick(&shared, &ipc);
    CHECK(ipc.tags[0].ptr == (uintptr_t)car);
    ipc.tags[0].handle = 99;
    tags_tick(&shared, &ipc);
    CHECK(!ipc.tags[0].entity_type);
    ++q->seq;
    tag_clear(&ipc, 0, 0);
    tags_tick(&shared, &ipc);
    CHECK(!ipc.tags[0].entity_type && q->ack == q->seq);
}

static void donor_banner(void)
{
    FixtureMovie hud = {0};
    HudCandidates live = {.count = 1, .movies = {{33, (uintptr_t)&hud}}};
    UiCtx c = {&shared, &ui, &hud, 0};
    CHECK(!ps5_prepare_ui_block(&ui, &live));
    ui.hud_candidates = live;
    ui.hud_candidates_seq = 2;
    ipc.overlay_enabled = 1;
    ipc.nametags_enabled = 0;
    ipc.script_us = UINT64_C(5000001000);
    ipc.cmd_seq = 4;
    ipc.cmd_ack = 3;
    ipc.cmd_op = STREAM_CMD_SUPER_JUMP;
    StreamBannerReq *q = &ipc.banner_req;
    *q = (StreamBannerReq){
        .seq = 1, .duration_us = 3000000, .font_px = 72, .pos = HUD_POS_TOP_RIGHT,
        .box = {3100, 220, 600, 240}, .text = "Zoë\n<&>",
        .html = TAG_HTML_PREFIX "Zoë<br/>&lt;&amp;&gt;" TAG_HTML_SUFFIX
    };
    banner_tick(&ipc, false);
    CHECK(q->ack == 1 && ipc.banner.seq == 2 && ipc.banner.gen == 1 && !ipc.banner.visible);
    CHECK(ipc.banner.deadline_us == ipc.script_us + 3000000 && ipc.banner.font_px == 72);
    CHECK(ipc.banner.pos == q->pos && !strcmp(ipc.banner.text, q->text));
    CHECK(ipc.cmd_seq == 4 && ipc.cmd_ack == 3 && ipc.cmd_op == STREAM_CMD_SUPER_JUMP);
    unsigned old_shapes = shapes, old_fields = fields, old_html = html, old_clears = clears;
    unsigned old_embedded = embedded;
    ++ipc.banner.seq;
    hud_render(&c, 33);
    CHECK(!ipc.banner.visible && !ui.hud_banner_val.value && hud.count == 1);
    ++ipc.banner.seq;
    hud_render(&c, 33);
    CHECK(ipc.banner.visible && ui.hud_banner_val.value && hud.nodes[3] == &ui.hud_banner_val);
    CHECK(shapes == old_shapes + 1 && fields == old_fields + 1 && multiline == 1 && embedded == old_embedded + 1);
    CHECK(html == old_html + 1 && !strcmp(ui.banner_html, q->html) && ui.banner_applied_gen == 1);
    CHECK(field[0] == 3124 && field[1] == 236 && field[2] == 552 && field[3] == 224);
    CHECK(pill[0] == 3100 && pill[1] == 220 && pill[2] == 600 && pill[3] == 240 && pill[4] == 56 && pill[5] == 56);
    CHECK(accent[0] == 3112 && accent[1] == 236 && accent[2] == 12 && accent[3] == 208 && accent[4] == 12);
    hud_render(&c, 33);
    CHECK(clears == old_clears + 1 && html == old_html + 1 && fields == old_fields + 1);
    fixture_check_links(&hud);
    unsigned before = hidden;
    ipc.overlay_enabled = 0;
    hud_render(&c, 33);
    CHECK(!ipc.banner.visible && hidden == before + 1 && clears == old_clears + 2);
    ipc.overlay_enabled = 1;
    ui.hud_candidates.hud_pause_hide = 1;
    hud_render(&c, 33);
    CHECK(!ipc.banner.visible && hidden == before + 2);
    ui.hud_candidates.hud_pause_hide = 0;
    hud_render(&c, 33);
    CHECK(ipc.banner.visible && html == old_html + 1);
    shared.in_gameplay = 0;
    ipc.tags[0].visible = 1;
    hud_render(&c, 33);
    CHECK(!ipc.banner.visible && !ipc.tags[0].visible && hidden == before + 3);
    shared.in_gameplay = 1;
    ipc.script_us = ipc.banner.deadline_us;
    hud_render(&c, 33);
    CHECK(!ipc.banner.visible && hidden == before + 4);
    banner_tick(&ipc, false);
    CHECK(!ipc.banner.deadline_us && !(ipc.banner.seq & 1u) && ipc.banner.gen == 1);

    ++q->seq;
    q->box[0] = 140;
    q->box[1] = 1400;
    strcpy(q->html, TAG_HTML_PREFIX "Second" TAG_HTML_SUFFIX);
    banner_tick(&ipc, false);
    hud_render(&c, 33);
    CHECK(ipc.banner.visible && ipc.banner.gen == 2 && ui.banner_applied_gen == 2 && html == old_html + 2);
    CHECK(field[0] == 164 && field[1] == 1416 && !strcmp(ui.banner_html, q->html));
    ui._retired_before_hud[0] = 77;
    ui._retired_after_hud[0] = 88;
    ui.hide_all = 1;
    before = hidden;
    old_clears = clears;
    shared.stream_block_addr = 0;
    hud_render(&c, 33);
    hud_render(&c, 33);
    CHECK(ui.hud_hidden && hidden == before + 1 && clears == old_clears + 1 && !remove_children);
    CHECK(ps5_prepare_ui_block(&ui, &live));
    fixture_check_links(&hud);
    CHECK(ui._retired_before_hud[0] == 77 && ui._retired_after_hud[0] == 88);
    CHECK(!ui.banner_applied_gen && !ui.banner_html[0] && ui.hud_banner_val.value);
    shared.stream_block_addr = (uintptr_t)&ipc;
    hud_render(&c, 33);
    CHECK(ipc.banner.visible && html == old_html + 3 && multiline == 1 && !remove_children);
    CHECK(fields == old_fields + 1 && shapes == old_shapes + 1 && hud.count == 4);
    fixture_check_links(&hud);

    // All eight tags and the banner must share one graphics clear and retain
    // their own links even when the banner was created before any tags.
    ipc.nametags_enabled = 1;
    for (unsigned i = 0; i < STREAM_IPC_MAX_TAGS; ++i) {
        ipc.tags[i].entity_type = i % 2 ? GTA6_HANDLE_TYPE_PED : GTA6_HANDLE_TYPE_VEHICLE;
        strcpy(ipc.tags[i].label, "Live");
        ipc.tags[i].pos[0] = (float)i;
        ipc.tags[i].pos[1] = 10;
        ipc.tags[i].pos[2] = 0;
        ipc.tags[i].z_offset = 0;
    }
    old_clears = clears;
    unsigned old_shown = shown;
    hud_render(&c, 33);
    CHECK(hud.count == HUD_VALUES + 1 && shapes == old_shapes + 1 && clears == old_clears + 1);
    CHECK(ipc.banner.visible && shown == old_shown + STREAM_IPC_MAX_TAGS + 1);
    for (unsigned i = 0; i < STREAM_IPC_MAX_TAGS; ++i) CHECK(ipc.tags[i].visible);
    fixture_check_links(&hud);
    ui.hide_all = 1;
    before = hidden;
    hud_render(&c, 33);
    CHECK(hidden == before + STREAM_IPC_MAX_TAGS + 1 && !remove_children);
    CHECK(ps5_prepare_ui_block(&ui, &live));
    fixture_check_links(&hud);
    ui.hud_candidates = live;
    ui.hud_candidates_seq = 2;
    tag_clear(&ipc, 0, 0);
    ++q->seq;
    q->duration_us = 0;
    banner_tick(&ipc, false);
    hud_render(&c, 33);
    CHECK(!ipc.banner.deadline_us && !ipc.banner.visible && q->seq == q->ack);
    ++q->seq;
    q->duration_us = 1000000;
    q->html[0] = 0;
    banner_tick(&ipc, false);
    CHECK(!ipc.banner.deadline_us && q->seq == q->ack);
    ++q->seq;
    strcpy(q->html, TAG_HTML_PREFIX "Late" TAG_HTML_SUFFIX);
    clear_legacy(&shared, &ipc);
    CHECK(!ipc.banner.deadline_us && q->seq == q->ack);
    fixture_unload(&hud);
    ui.hud_candidates_seq += 2;
    ui.hud_candidates.count = 0;
    hud_render(&c, 33);
    CHECK(!ui.hud_banner_val.value && ui.hud_banner_val.reserved0 == UINT64_MAX && !ui.banner_applied_gen);
    ipc.nametags_enabled = 1;
}

static void vehicle_despawn(void)
{
    const uint64_t player[2] = {1, 0};
    uintptr_t data = (uintptr_t)car, flags = (uintptr_t)&vehicle_flags;
    uint32_t stride = sizeof(car), count = 1;
    memcpy(vehicle_pool + GTA6_POOL_BASE_OFF, &data, 8);
    memcpy(vehicle_pool + GTA6_POOL_FLAGS_OFF, &flags, 8);
    memcpy(vehicle_pool + GTA6_POOL_STRIDE_OFF, &stride, 4);
    memcpy(vehicle_pool + GTA6_POOL_CAP_OFF, &count, 4);
    car_handle = (13u << 22) | (GTA6_HANDLE_TYPE_VEHICLE << 17);
    vehicle_flags = 0x1ffff;
    DespawnCheck *job = &DESPAWN_CHECK(&ipc);
    CHECK(!despawn_vehicle(&shared, &ipc, ped, player, 0) && ipc.dbg[DBG_DESPAWN] == 0x10000);
    uint8_t *older = animals[0], *stale = animals[1];
    older[GTA6_ENT_TYPE_OFF] = stale[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_VEHICLE;
    ipc.script_us = 10;
    tag_register(&shared, &ipc, older, (uint64_t[2]){3}, GTA6_HANDLE_TYPE_VEHICLE, "Older");
    ipc.script_us = 20;
    tag_register(&shared, &ipc, car, (uint64_t[2]){2}, GTA6_HANDLE_TYPE_VEHICLE, "Newer");
    ipc.script_us = 30;
    tag_register(&shared, &ipc, stale, (uint64_t[2]){4}, GTA6_HANDLE_TYPE_VEHICLE, "Stale");
    ipc.tags[2].guid[0] = 3;
    tag_register(&shared, &ipc, ped, player, GTA6_HANDLE_TYPE_PED, "Guard");

    // Refuse the selected vehicle without clearing its tag or trying the older one.
    in_vehicle = 2;
    CHECK(!despawn_vehicle(&shared, &ipc, ped, player, 0) && ipc.dbg[DBG_DESPAWN] == 0x20007);
    in_vehicle = 0;
    memset(seats, 0xff, sizeof(seats));
    ipc.tags[2].guid[0] = 4;
    stale[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_PED;
    CHECK(!despawn_vehicle(&shared, &ipc, ped, player, 0) && ipc.dbg[DBG_DESPAWN] == 0x20002);
    stale[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_VEHICLE;
    ++ipc.tags[2].handle;
    float height = 3;
    memcpy(ped + 0x78, &height, sizeof(height));
    seats[GTA6_SEATS_HANDLES_OFF + 15*4] = 1;
    CHECK(!despawn_vehicle(&shared, &ipc, ped, player, 0) && ipc.dbg[DBG_DESPAWN] == 0x20004);
    seats[GTA6_SEATS_HANDLES_OFF + 15*4] = 0xff;
    CHECK(!deleted_vehicle && ipc.tags[1].ptr == (uintptr_t)car);

    // Explicit or last-vehicle targets take precedence, even when invalid.
    ipc.last_veh_ptr = (uintptr_t)ped;
    CHECK(!despawn_vehicle(&shared, &ipc, ped, player, 0));
    ipc.last_veh_ptr = (uintptr_t)car;
    CHECK(!despawn_vehicle(&shared, &ipc, ped, player, (uintptr_t)ped));
    ipc.last_veh_ptr = 0;
    // A valid older vehicle in a later slot must also lose to the newest timestamp.
    --ipc.tags[2].handle;
    ipc.tags[2].created_us = 15;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, 0) == DESPAWN_RETRY);
    CHECK(deleted_vehicle == car && ipc.dbg[DBG_DESPAWN] == 0x60000);
    CHECK(job->phase == DV_VERIFY && ipc.tags[1].ptr == (uintptr_t)car);
    vehicle_flags = 0; // retired, with stale vehicle bytes still at the same address
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, 0) == DESPAWN_DELETED);
    CHECK(job->phase == DV_IDLE && ipc.dbg[DBG_DESPAWN] == 0xe0000);
    CHECK(!ipc.tags[1].entity_type && !ipc.tags[1].ptr && !ipc.tags[1].label[0]);
    CHECK(ipc.tags[0].ptr == (uintptr_t)older && ipc.tags[2].ptr == (uintptr_t)stale);
    CHECK(ipc.tags[3].entity_type == GTA6_HANDLE_TYPE_PED);
    tag_clear(&ipc, 0, 0);
    memset(ped + 0x78, 0, sizeof(height));

    // No donor tag, right beside the door, with a different old vehicle.
    vehicle_flags = 0x1ffff;
    deleted_vehicle = NULL;
    ipc.last_veh_ptr = (uintptr_t)older;
    ipc.cmd_arg1 = car_handle;
    last_cheat = 3;
    CHECK(!despawn_vehicle(&shared, &ipc, ped, player, (uintptr_t)car)); // newer spawn
    last_cheat = car_handle;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_RETRY);
    CHECK(job->phase == DV_VERIFY && deleted_vehicle == car);
    vehicle_pool_ptr = 0; // a missing pool is not evidence of deletion
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_RETRY);
    CHECK(last_cheat == car_handle && job->phase == DV_VERIFY);
    vehicle_pool_ptr = (uintptr_t)vehicle_pool;
    vehicle_flags = 0;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_DELETED);
    CHECK(last_cheat == 0x1ffffu && ipc.last_veh_ptr == (uintptr_t)older);
    CHECK(job->phase == DV_IDLE && !raw_vehicles);
    vehicle_flags = 0x1ffff;
    last_cheat = car_handle += 1u << 22;
    ipc.cmd_arg1 = car_handle;
    deleted_vehicle = NULL;
    in_vehicle = 2;
    CHECK(!despawn_vehicle(&shared, &ipc, ped, player, (uintptr_t)car));
    in_vehicle = 0;
    shared.ped_handle = 1;
    memcpy(seats + GTA6_SEATS_HANDLES_OFF, &shared.ped_handle, sizeof(shared.ped_handle));
    ipc.cmd_arg1 = (ipc.script_us << 32) | car_handle;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, (uintptr_t)car) == DESPAWN_RETRY);
    ipc.script_us += 500000;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, (uintptr_t)car) == DESPAWN_DENIED);
    CHECK(last_cheat == car_handle && !deleted_vehicle);
    memset(seats, 0xff, sizeof(seats));
    ipc.powers[SP_VEHICLE_GOD].owner[0] = 2;
    ipc.powers[SP_VEHICLE_GOD].deadline_us = ipc.script_us + 1000;
    god = 1;
    ipc.last_veh_ptr = (uintptr_t)car;
    ipc.cmd_arg0 = data;
    ipc.cmd_ok = 1; // previous command
    CHECK(!despawn_command(&shared, &ipc, ped, player) && !ipc.cmd_ok);
    CHECK(deleted_vehicle == car && ipc.last_veh_ptr == data && last_cheat == car_handle);
    CHECK(job->phase == DV_EXIT && ipc.dbg[DBG_DESPAWN] == 0x60000);
    CHECK(!god && !ipc.powers[SP_VEHICLE_GOD].deadline_us);
    ipc.script_us += 499999;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_RETRY && !raw_vehicles);
    ++ipc.script_us;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_RETRY);
    CHECK(raw_vehicles == 1 && job->phase == DV_RAW && last_cheat == car_handle);
    CHECK(ipc.dbg[DBG_DESPAWN] == 0x160000 && ipc.last_veh_ptr == data);
    vehicle_flags = 0;
    CHECK(despawn_command(&shared, &ipc, ped, player) && ipc.cmd_ok);
    CHECK(ipc.dbg[DBG_DESPAWN] == 0x1e0000 && !ipc.last_veh_ptr && job->phase == DV_WATCH);
    CHECK(!despawn_vehicle(&shared, &ipc, ped, player, (uintptr_t)car)); // even before pool reuse
    CHECK(last_cheat == 0x1ffffu);

    // The same generation vanished for 12 s and returned before 30 s.
    ipc.script_ticks = 32;
    ipc.script_us += 12000000;
    despawn_watch(&shared, &ipc, player);
    CHECK(job->phase == DV_WATCH && raw_vehicles == 1);
    ipc.script_us += 17000000;
    vehicle_flags = 0x1ffff;
    ipc.last_veh_ptr = data;
    despawn_watch(&shared, &ipc, player);
    CHECK(raw_vehicles == 2 && job->phase == DV_LATE && ipc.dbg[DBG_DESPAWN] == 0x300000);
    despawn_watch(&shared, &ipc, player);
    CHECK(raw_vehicles == 2); // no repeated raw calls on a still-live car
    vehicle_flags = 0;
    despawn_watch(&shared, &ipc, player);
    CHECK(job->phase == DV_IDLE && !ipc.last_veh_ptr && ipc.dbg[DBG_DESPAWN] == 0x380000);

    // A void no-op must leave the current generation retriable. A new
    // occupant arriving during the grace period must prevent a raw delete.
    vehicle_flags = 0x1ffff;
    last_cheat = car_handle;
    deleted_vehicle = NULL;
    shared.veh_valid = 1;
    shared.veh_handle = car_handle;
    shared.veh_ptr = data;
    despawn_watch(&shared, &ipc, player);
    shared.veh_valid = 0;
    CHECK(DESPAWN_RIDE(&ipc).driven_handle == car_handle && !ipc.last_veh_ptr);
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_RETRY);
    CHECK(job->phase == DV_EXIT);
    ipc.script_us += 500000;
    in_vehicle = 2;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_DENIED);
    CHECK(last_cheat == car_handle && raw_vehicles == 2 && job->phase == DV_IDLE);
    in_vehicle = 0;
    deleted_vehicle = NULL;
    ipc.last_veh_ptr = data;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_RETRY);
    ipc.script_us += 500000;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_RETRY && raw_vehicles == 3);
    ipc.script_us += 500000;
    CHECK(despawn_command(&shared, &ipc, ped, player) && !ipc.cmd_ok);
    CHECK(last_cheat == car_handle && ipc.last_veh_ptr == data && ipc.dbg[DBG_DESPAWN] == 0x160008);
    deleted_vehicle = NULL;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_RETRY);
    // A recycled slot at identical coordinates belongs to the next spawn.
    last_cheat = car_handle += 1u << 22;
    CHECK(despawn_vehicle(&shared, &ipc, ped, player, data) == DESPAWN_DELETED);
    CHECK(job->phase == DV_IDLE && raw_vehicles == 3 && ipc.last_veh_ptr == data && last_cheat == car_handle);
    job->phase = DV_WATCH;
    last_cheat = 0x1ffff;
    despawn_watch(&shared, &ipc, player);
    CHECK(job->phase == DV_IDLE && raw_vehicles == 3);
    job->phase = DV_WATCH;
    job->handle = car_handle;
    job->until_us = ipc.script_us;
    despawn_watch(&shared, &ipc, player);
    CHECK(job->phase == DV_IDLE && raw_vehicles == 3); // expired
    job->until_us = ipc.script_us + DESPAWN_WATCH_US;
    job->phase = DV_WATCH;
    last_cheat = 99;
    despawn_watch(&shared, &ipc, player);
    CHECK(job->phase == DV_IDLE && raw_vehicles == 3 && last_cheat == 99);
    last_cheat = 0x1ffff;
    job->phase = DV_WATCH;
    DESPAWN_RIDE(&ipc).guid[0] = 1; // full handle still matches but GUID changed
    despawn_watch(&shared, &ipc, player);
    CHECK(job->phase == DV_IDLE && raw_vehicles == 3);
    DESPAWN_RIDE(&ipc).guid[0] = 2;
    job->phase = DV_WATCH;
    in_vehicle = 2;
    despawn_watch(&shared, &ipc, player);
    CHECK(job->phase == DV_RETURNED && raw_vehicles == 3);
    in_vehicle = 0;
    despawn_watch(&shared, &ipc, player);
    CHECK(job->phase == DV_RETURNED && raw_vehicles == 3); // only on explicit retry
    ipc.cmd_arg1 = (ipc.script_us << 32) | car_handle;
    CHECK(!despawn_command(&shared, &ipc, ped, player) && job->phase == DV_RAW && raw_vehicles == 4);
    vehicle_flags = 0;
    CHECK(despawn_command(&shared, &ipc, ped, player) && ipc.cmd_ok && job->phase == DV_WATCH);
    vehicle_flags = 0x1ffff;
    clear_legacy(&shared, &ipc);
    despawn_watch(&shared, &ipc, player);
    CHECK(job->phase == DV_IDLE && raw_vehicles == 4 && !DESPAWN_RIDE(&ipc).driven_handle);
    car_handle = 2;
    ipc.last_veh_ptr = 0;
    ipc.cmd_arg1 = 0;

    // 0.23.1 live bug: after deleting a driven spawn, the engine can recycle
    // the old pool slot within 1 s and materialize a new protected last-ride
    // instance (different pool slot, same model & parked coords) ~19 s later.
    {
        uint32_t two_flags[2] = {0x1ffffu, 0u};
        _Alignas(16) uint8_t furia_info[0x100] = {0}, other_info[0x100] = {0};
        uint64_t furia_hash = UINT64_C(0x3944D5A0), other_hash = UINT64_C(0x11223344);
        memcpy(furia_info + GTA6_MODEL_INFO_HASH_OFF, &furia_hash, 8);
        memcpy(other_info + GTA6_MODEL_INFO_HASH_OFF, &other_hash, 8);
        uintptr_t fi = (uintptr_t)furia_info, oi = (uintptr_t)other_info;
        memset(animals[0], 0, sizeof(animals[0]));
        memset(animals[1], 0, sizeof(animals[1]));
        uint32_t h0 = (0x98u << 22) | (GTA6_HANDLE_TYPE_VEHICLE << 17) | 0u;
        uint32_t h1 = (0x12fu << 22) | (GTA6_HANDLE_TYPE_VEHICLE << 17) | 1u;
        float spot[3] = {-5281.1f, 3544.3f, 64.3f};
        uint32_t prot_pop = 6u << 18;
        animals[0][GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_VEHICLE;
        memcpy(animals[0] + GTA6_ENT_HANDLE_OFF, &h0, 4);
        memcpy(animals[0] + GTA6_ENT_MODEL_INFO_OFF, &fi, 8);
        memcpy(animals[0] + GTA6_ENT_POP_FLAGS_OFF, &prot_pop, 4);
        memcpy(animals[0] + 0x70, spot, sizeof(spot));

        float facing[2] = {0, -1};
        memcpy(animals[0] + GTA6_ENT_XFORM_OFF + 16, facing, sizeof(facing));
        uintptr_t pbase = (uintptr_t)animals, pflags = (uintptr_t)two_flags;
        uint32_t pstride = sizeof(animals[0]), pcount = 2;
        memcpy(vehicle_pool + GTA6_POOL_BASE_OFF, &pbase, 8);
        memcpy(vehicle_pool + GTA6_POOL_FLAGS_OFF, &pflags, 8);
        memcpy(vehicle_pool + GTA6_POOL_STRIDE_OFF, &pstride, 4);
        memcpy(vehicle_pool + GTA6_POOL_CAP_OFF, &pcount, 4);

        last_cheat = h0;
        deleted_vehicle = NULL;
        raw_deleted_last = NULL;
        unsigned raw_before = raw_vehicles;
        ipc.last_veh_ptr = (uintptr_t)animals[0];
        ipc.cmd_arg0 = (uintptr_t)animals[0];
        ipc.cmd_arg1 = (ipc.script_us << 32) | h0;
        CHECK(!despawn_command(&shared, &ipc, ped, player));
        CHECK(deleted_vehicle == animals[0] && job->phase == DV_EXIT);
        two_flags[0] = 0u;
        CHECK(despawn_command(&shared, &ipc, ped, player) && ipc.cmd_ok);
        CHECK(job->phase == DV_WATCH && last_cheat == 0x1ffffu);

        // 0.8 s later: pool slot 0 is reused by an unrelated ambient car -> must keep watching!
        ipc.script_us += 830000;
        ipc.script_ticks = 48;
        uint32_t reused_h0 = h0 + (1u << 22);
        uint32_t ambient_pop = 2u << 18;
        memcpy(animals[0] + GTA6_ENT_HANDLE_OFF, &reused_h0, 4);
        memcpy(animals[0] + GTA6_ENT_POP_FLAGS_OFF, &ambient_pop, 4);
        two_flags[0] = 0x1ffffu;
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_WATCH && raw_vehicles == raw_before);

        // Safety checks on slot 1: ambient car (prot=0), wrong model, or >3 m away must NOT be deleted.
        animals[1][GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_VEHICLE;
        memcpy(animals[1] + GTA6_ENT_HANDLE_OFF, &h1, 4);
        memcpy(animals[1] + GTA6_ENT_MODEL_INFO_OFF, &fi, 8);
        memcpy(animals[1] + GTA6_ENT_POP_FLAGS_OFF, &ambient_pop, 4);
        memcpy(animals[1] + 0x70, spot, sizeof(spot));
        two_flags[1] = 0x1ffffu;
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_WATCH && raw_vehicles == raw_before);

        memcpy(animals[1] + GTA6_ENT_POP_FLAGS_OFF, &prot_pop, 4);
        memcpy(animals[1] + GTA6_ENT_MODEL_INFO_OFF, &oi, 8);
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_WATCH && raw_vehicles == raw_before);

        memcpy(animals[1] + GTA6_ENT_MODEL_INFO_OFF, &fi, 8);
        float far_spot[3] = {-5278.0f, 3544.3f, 64.3f};
        memcpy(animals[1] + 0x70, far_spot, sizeof(far_spot));
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_WATCH && raw_vehicles == raw_before);

        // 19.1 s later: reconstructed protected twin fades in at exact coords -> deleted cleanly!
        ipc.script_us += 18300000;
        memcpy(animals[1] + 0x70, spot, sizeof(spot));
        despawn_watch(&shared, &ipc, player);
        CHECK(raw_vehicles == raw_before + 1 && raw_deleted_last == animals[1]);
        CHECK(job->phase == DV_LATE && job->ptr == (uintptr_t)animals[1] && job->handle == h1);
        two_flags[1] = 0u;
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_WATCH && ipc.dbg[DBG_DESPAWN] == 0x380000u);

        // Hardware can rebuild the same parked car again around +39 s.
        // Only a new generation qualifies and the 45 s deadline never moves.
        uint64_t until = job->until_us;
        ipc.script_us = until - 6000000u;
        two_flags[1] = 0x1ffffu;
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_WATCH && raw_vehicles == raw_before + 1);
        uint32_t h2 = h1 + (1u << 22);
        memcpy(animals[1] + GTA6_ENT_HANDLE_OFF, &h2, 4);
        // A slope moved one reconstructed car 2.7 m along its own heading.
        // Reject a nearby parallel car and one pointing the opposite way.
        float beside[3] = {spot[0] + 2.7f, spot[1], spot[2]};
        float downhill[3] = {spot[0], spot[1] - 2.7f, spot[2] - .2f};
        float opposite[2] = {0, 1};
        memcpy(animals[1] + 0x70, beside, sizeof(beside));
        memcpy(animals[1] + GTA6_ENT_XFORM_OFF + 16, facing, sizeof(facing));
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_WATCH && raw_vehicles == raw_before + 1);
        memcpy(animals[1] + 0x70, downhill, sizeof(downhill));
        memcpy(animals[1] + GTA6_ENT_XFORM_OFF + 16, opposite, sizeof(opposite));
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_WATCH && raw_vehicles == raw_before + 1);
        memcpy(animals[1] + GTA6_ENT_XFORM_OFF + 16, facing, sizeof(facing));
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_LATE && job->handle == h2 && job->until_us == until);
        CHECK(raw_vehicles == raw_before + 2);
        two_flags[1] = 0u;
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_WATCH && job->until_us == until);
        two_flags[1] = 0x1ffffu;
        memcpy(animals[1] + GTA6_ENT_HANDLE_OFF, &h1, 4);
        ipc.script_us = until;
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_IDLE && raw_vehicles == raw_before + 2);
        raw_before = raw_vehicles;

        memcpy(animals[1] + 0x70, spot, sizeof(spot));
        // If the player got back into the reconstructed twin, do not delete; require explicit retry.
        memset(animals[0], 0, sizeof(animals[0]));
        animals[0][GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_VEHICLE;
        memcpy(animals[0] + GTA6_ENT_HANDLE_OFF, &h0, 4);
        memcpy(animals[0] + GTA6_ENT_MODEL_INFO_OFF, &fi, 8);
        memcpy(animals[0] + GTA6_ENT_POP_FLAGS_OFF, &prot_pop, 4);
        memcpy(animals[0] + 0x70, spot, sizeof(spot));
        two_flags[0] = 0x1ffffu;
        two_flags[1] = 0u;
        last_cheat = h0;
        deleted_vehicle = NULL;
        ipc.last_veh_ptr = (uintptr_t)animals[0];
        ipc.cmd_arg0 = (uintptr_t)animals[0];
        ipc.cmd_arg1 = (ipc.script_us << 32) | h0;
        CHECK(!despawn_command(&shared, &ipc, ped, player));
        two_flags[0] = 0u;
        CHECK(despawn_command(&shared, &ipc, ped, player) && ipc.cmd_ok && job->phase == DV_WATCH);
        two_flags[1] = 0x1ffffu;
        in_vehicle = 4; // resolves to animals[1]
        despawn_watch(&shared, &ipc, player);
        CHECK(job->phase == DV_RETURNED && raw_vehicles == raw_before);
        in_vehicle = 0;
        clear_legacy(&shared, &ipc);
        memset(animals[0], 0, sizeof(animals[0]));
        memset(animals[1], 0, sizeof(animals[1]));
        ipc.last_veh_ptr = 0;
        ipc.cmd_arg0 = 0;
        ipc.cmd_arg1 = 0;
    }
}

static bool record(uint64_t rva, uint64_t *args, uint32_t n, uint64_t *ret)
{
    switch (rva) {
    case GTA6_NAT_SET_WEATHER:
        CHECK(n == 7 && args[0] && args[1] && args[6]);
        ++weather_sets;
        return true;
    case GTA6_NAT_CLEAR_WEATHER:
        CHECK(!n);
        ++releases_weather;
        return true;
    case GTA6_NAT_REQUEST_COLLISION:
        CHECK(n == 4 && !args[2] && !args[3]);
        ++collisions;
        return true;
    case GTA6_NAT_PROBE_FLOOR:
        CHECK(n == 4 && args[2] == 1 && args[3]);
        *(float *)(uintptr_t)args[3] = 0;
        ret[0] = loaded ? 2 : 0;
        ++probes;
        return true;
    case GTA6_NAT_SET_ENT_COORDS:
        CHECK(n == 8 && no_fall && args[4] == GTA6_KEEP_HEADING_BITS);
        moved_guid = args[0];
        moved_xy = args[2];
        moved_z = args[3];
        ++coords;
        return true;
    default: return false;
    }
}

static void timed_weather(void)
{
    ipc.script_us = 509;
    weather_set(0, &ipc, 1, (UINT64_C(3500) << 32) | 1);
    CHECK(ipc.weather_pinned && ipc.weather_deadline_us == 3500509 && ipc.weather_total_ms == 3500);
    ipc.script_us = 3500508;
    weather_tick(0, &ipc);
    CHECK(!releases_weather);
    ++ipc.script_us;
    weather_tick(0, &ipc);
    weather_tick(0, &ipc);
    CHECK(releases_weather == 1 && !ipc.weather_pinned && !ipc.weather_deadline_us);
    weather_set(0, &ipc, 1, UINT64_C(125000) << 32);
    CHECK(ipc.weather_deadline_us == ipc.script_us + 125000000);
    weather_set(0, &ipc, 1, (UINT64_C(300001) << 32) | 1);
    CHECK(ipc.weather_deadline_us == ipc.script_us + 300000000 && ipc.weather_total_ms == 300000);
    ipc.script_us += 299999999;
    weather_tick(0, &ipc);
    CHECK(ipc.weather_pinned && releases_weather == 1);
    ++ipc.script_us;
    weather_tick(0, &ipc);
    CHECK(!ipc.weather_pinned && releases_weather == 2);
    weather_set(0, &ipc, 2, 1);
    CHECK(ipc.weather_pinned && !ipc.weather_deadline_us);
    weather_set(0, &ipc, 0, 0);
    CHECK(!ipc.weather_pinned && releases_weather == 3 && weather_sets == 4);
    weather_set(0, &ipc, 1, UINT64_C(5000) << 32);
    clear_legacy(&shared, &ipc);
    CHECK(!ipc.weather_pinned && !ipc.weather_deadline_us && releases_weather == 4);
}

static void waypoint(void)
{
    _Alignas(8) uint8_t marker[0x150] = {0};
    float xy[] = {-43.5f, 128.75f};
    memcpy(marker + 0xd0, xy, sizeof(xy));
    map_marker = marker;
    publish_map_waypoint(&shared, &ipc);
    CHECK(ipc.wp_map_active && ipc.wp_map_x == xy[0] && ipc.wp_map_y == xy[1] && !ipc.wp_active);
    marker[0x14a] = 1;
    publish_map_waypoint(&shared, &ipc);
    CHECK(!ipc.wp_map_active && !ipc.wp_map_x && !ipc.wp_map_y);
    map_marker = NULL;
    publish_map_waypoint(&shared, &ipc);
    CHECK(!ipc.wp_map_active && !ipc.wp_map_x && !ipc.wp_map_y);

    ipc.legacy_owner[0] = 1;
    in_vehicle = 0;
    CHECK(!waypoint_start(&shared, &ipc, NAN, 3));
    CHECK(waypoint_start(&shared, &ipc, 15, 24));
    CHECK(!waypoint_start(&shared, &ipc, 20, 30));
    teleport_tick(&shared, &ipc, ped, ipc.player_pos, true);
    CHECK(!coords && !no_fall && collisions == 1 && probes == 1 && ipc.wp_active == WP_LOADING);
    ipc.script_us = ipc.wp_deadline_us;
    waypoint_tick(&shared, &ipc, ped, false);
    CHECK(ipc.wp_active == WP_ABOVE && coords == 1 && moved_z == f32_bits(600) && no_fall);
    unsigned stopped = velocity;
    waypoint_tick(&shared, &ipc, ped, false);
    CHECK(velocity > stopped && probes == 3 && coords == 1);
    loaded = true;
    waypoint_tick(&shared, &ipc, ped, false);
    CHECK(!ipc.wp_active && coords == 2 && moved_z == f32_bits(1) && moved_xy == pack_f32_pair(15,24));
    CHECK(no_fall && !ipc.sjump_deadline_us && ipc.drop_until > ipc.script_us);
    ipc.script_us = ipc.drop_until;
    drop_tick(&shared, &ipc, ped);
    CHECK(!no_fall);
    in_vehicle = 2;
    CHECK(waypoint_start(&shared, &ipc, 5, 7));
    waypoint_tick(&shared, &ipc, ped, false);
    CHECK(!ipc.wp_active && coords == 3 && moved_guid == 2 && moved_z == f32_bits(2));
    in_vehicle = 0;
    loaded = false;
    CHECK(waypoint_start(&shared, &ipc, 15, 24));
    ipc.script_us = ipc.wp_deadline_us;
    waypoint_tick(&shared, &ipc, ped, false);
    ipc.script_us = ipc.wp_deadline_us;
    waypoint_tick(&shared, &ipc, ped, false);
    CHECK(!ipc.wp_active && moved_guid == 1 && !moved_xy && moved_z == f32_bits(1));
    CHECK(waypoint_start(&shared, &ipc, 10, 12));
    waypoint_tick(&shared, &ipc, ped, true);
    CHECK(!ipc.wp_active && probes == collisions);
}

int main(void)
{
    (void)traffic_power; (void)model_command; (void)observe_actor; (void)tick; (void)post;
    ped[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_PED;
    car[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_VEHICLE;
    extra_native = record;
    projection();
    nametags();
    donor_banner();
    vehicle_despawn();
    timed_weather();
    waypoint();
    printf("test_cave_r6: PASS (%u checks, IPC %zu / %zu / %zu bytes)\n", checks,
           sizeof(PhoneShared), sizeof(CaveUiBlock), sizeof(StreamIpcBlock));
    return 0;
}
