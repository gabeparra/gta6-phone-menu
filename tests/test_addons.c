#define _POSIX_C_SOURCE 200809L
#include "addons.h"
#include "cave_ipc.h"
#include "http_server.h"
#include "phone_app.h"
#include <arpa/inet.h>
#include <math.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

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

static void test_flying_cars_json_parser(void)
{
    const char *real_status =
        "{\"source\":\"gta6-ps5\",\"attached\":true,\"in_gameplay\":true,\"in_vehicle\":true,"
        "\"enabled\":true,\"phase\":\"flight\",\"on_wheels\":false,"
        "\"cruise\":true,\"cruise_speed_mps\":45.00,"
        "\"soft_landing\":true,\"npc_float\":true,\"npc_floating_count\":7,"
        "\"altitude_m\":145.200,\"forward_mps\":62.500,\"vertical_mps\":1.200,"
        "\"pitch_rad\":0.1000,\"bank_rad\":0.0500,\"heading_rad\":1.5700,"
        "\"lift\":1.3500,\"thrust\":1.4500,\"drag\":0.8500,"
        "\"hook_calls\":1000,\"flight_ticks\":250}\n";

    FlyingCarsAddon fly;
    EXPECT(addons_parse_flying_cars_json(real_status, &fly), "should parse real Flying Cars JSON");
    EXPECT(fly.detected && fly.attached && fly.in_gameplay && fly.in_vehicle, "core flags");
    EXPECT(fly.enabled && !fly.on_wheels && fly.cruise_active && fly.soft_landing && fly.npc_float,
           "flight mode flags");
    EXPECT(fly.npc_floating_count == 7u, "npc_floating_count");
    EXPECT(fabsf(fly.speed_mps - 62.5f) < 0.05f, "speed_mps");
    EXPECT(fabsf(fly.altitude_m - 145.2f) < 0.05f, "altitude_m");
    EXPECT(fabsf(fly.lift - 1.35f) < 0.01f, "lift");
    EXPECT(fabsf(fly.thrust - 1.45f) < 0.01f, "thrust");
    EXPECT(fabsf(fly.drag - 0.85f) < 0.01f, "drag");
    EXPECT(strcmp(fly.phase, "flight") == 0, "phase");

    // Non-flying JSON must be rejected
    FlyingCarsAddon bad;
    EXPECT(!addons_parse_flying_cars_json("{\"phone_open\":true,\"ok\":true}\n", &bad),
           "non-flying JSON must be rejected");
    EXPECT(!bad.detected, "rejected JSON must leave detected=false");
    EXPECT(!addons_parse_flying_cars_json("", &bad), "empty JSON rejected");
    EXPECT(!addons_parse_flying_cars_json(NULL, &bad), "NULL JSON rejected");
}

static void test_vipatch_dynamic_v16_vs_v19(void)
{
    // v1.6 install (no OWNTOG, no Freecam, no Color Filter, no Gore/Dismemberment)
    ViPatchAddon v16;
    memset(&v16, 0, sizeof(v16));
    v16.detected = true;
    v16.installed_mask = VIPF_FIRST_PERSON | VIPF_NO_CLOTHING | VIPF_FOV |
                         VIPF_NO_VIGNETTE | VIPF_NO_DOF | VIPF_NO_MOTION_BLUR |
                         VIPF_WEATHER_FIX | VIPF_60FPS | VIPF_1080P;
    v16.fov_tp_pct = 100;

    // 60 FPS and 1080p are separate rows, so a 60 FPS install no longer hides the 1080p patch.
    ViPatchItemId vis16[16];
    int nvis16 = addons_vipatch_items(&v16, VIP_SUB_VISUALS, vis16);
    EXPECT(nvis16 == 5 && vis16[3] == VIP_ITEM_FPS_INFO && vis16[4] == VIP_ITEM_RESOLUTION,
           "v1.6 Visuals should list Vignette, DoF, Motion Blur, Frame Rate, Resolution, got %d", nvis16);

    ViPatchSubmenu subs[4];
    int nsub = addons_vipatch_submenus(&v16, subs);
    EXPECT(nsub == 3, "v1.6 should have 3 submenus (Camera, Visuals, Gore & World), got %d", nsub);
    for (int i = 0; i < nsub; i++)
        EXPECT(subs[i] != VIP_SUB_COLOR_FILTER, "v1.6 must NOT show Color Filter submenu");

    ViPatchItemId cam[16];
    int ncam = addons_vipatch_items(&v16, VIP_SUB_CAMERA, cam);
    EXPECT(ncam == 3, "v1.6 Camera should have 3 items (FP, No Clothing, FOV), got %d", ncam);

    // v1.9+ install (full OWNTOG + Freecam + Color Filters + Dismemberment)
    ViPatchAddon v19;
    memset(&v19, 0, sizeof(v19));
    v19.detected = true;
    v19.has_owntog = true;
    v19.has_owntog_cf = true;
    v19.has_owntog_dism = true;
    v19.installed_mask = VIPF_FIRST_PERSON | VIPF_FREECAM | VIPF_NO_CLOTHING | VIPF_FOV |
                         VIPF_GYRO | VIPF_NO_VIGNETTE | VIPF_NO_BLOOM | VIPF_GORE_DEAD |
                         VIPF_WEATHER_FIX | VIPF_120HZ;
    v19.fov_tp_pct = 110;
    v19.dismember_pct = 50;

    nsub = addons_vipatch_submenus(&v19, subs);
    EXPECT(nsub == 4, "v1.9+ should have all 4 submenus, got %d", nsub);

    ViPatchItemId cf[16];
    int ncf = addons_vipatch_items(&v19, VIP_SUB_COLOR_FILTER, cf);
    EXPECT(ncf == 2 && cf[0] == VIP_ITEM_CF_PRESET && cf[1] == VIP_ITEM_CF_STRENGTH,
           "v1.9+ Color Filter submenu should expose Preset + Strength");
    for (uint32_t i = 0; i < VIPATCH_CF_COUNT; i++) {
        const char *name = addons_vipatch_cf_name(i);
        EXPECT(name != NULL && name[0] != '\0', "VI-Patch CF preset %u missing name", i);
    }

    // Step PhoneApp inside VI-Patch Color Filter submenu and verify commands
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in;
    memset(&in, 0, sizeof(in));
    in.phone_open = true;
    in.on_home_screen = true;
    in.native_selected_app = PHONE_HIJACK_APP_IDX;
    in.now_us = 1000000u;
    addons_init(&in.addons);
    in.addons.vip = v19;

    app.phone_open = true;
    app.app_open = true;
    app.depth = 3;
    app.stack[0].page = PHONE_PAGE_ROOT;
    app.stack[1].page = PHONE_PAGE_VIPATCH_HUB;
    app.stack[2].page = PHONE_PAGE_VIPATCH_SUB;
    app.stack[2].param = (int)VIP_SUB_COLOR_FILTER;
    app.stack[2].selected_row = 0;

    in.buttons = GAME_PAD_RIGHT;
    in.now_us += 100000u;
    PhoneAppOutput out = phone_app_step(&app, &in);
    EXPECT((out.actions & PHONE_ACT_VIPATCH_CMD) != 0u &&
           out.vipatch_item == VIP_ITEM_CF_PRESET && out.vipatch_delta == 1,
           "Right on VI-Patch CF Preset should emit delta +1");
}

// --- Byte-signature probes against a fake game image -------------------------------------------
// Every RVA and byte string below is copied from the GROUPS[] patch table of the shipped
// vi-patch-v1.6.elf ({rva, len, orig, new}) or from the EizoVoid patch XML (address - 0x400000),
// NOT from gta6_offsets.h, so a wrong RVA or a too-short signature in the header fails here.

typedef struct {
    uint64_t rva;
    uint8_t n;
    uint8_t b[24];
} FakeSeg;

typedef struct {
    FakeSeg seg[96];
    int count;
    uint32_t reads_at_stale_no_clothing_rva;
} FakeImage;

static void img_put(FakeImage *im, uint64_t rva, const char *hex)
{
    size_t n = strlen(hex) / 2u;
    if (im->count >= (int)(sizeof(im->seg) / sizeof(im->seg[0])) || n > sizeof(im->seg[0].b)) {
        EXPECT(false, "fake image overflow at rva 0x%llx", (unsigned long long)rva);
        return;
    }
    FakeSeg *s = &im->seg[im->count++];
    s->rva = rva;
    s->n = (uint8_t)n;
    for (size_t i = 0; i < n; i++) {
        unsigned v = 0;
        sscanf(hex + 2u * i, "%2x", &v);
        s->b[i] = (uint8_t)v;
    }
}

// Later img_put() calls win, like a patch written over the original bytes. Unlisted memory reads
// as cc padding (never zero, so one-byte "== 00" signatures cannot pass by accident).
static bool img_read(void *ctx, uint64_t rva, void *dst, size_t len)
{
    FakeImage *im = (FakeImage *)ctx;
    uint8_t *d = (uint8_t *)dst;
    if (rva == UINT64_C(0x06038F5F))
        im->reads_at_stale_no_clothing_rva++;
    for (size_t i = 0; i < len; i++) {
        uint64_t a = rva + i;
        d[i] = 0xCCu;
        for (int k = im->count - 1; k >= 0; k--) {
            const FakeSeg *s = &im->seg[k];
            if (a >= s->rva && a < s->rva + s->n) {
                d[i] = s->b[a - s->rva];
                break;
            }
        }
    }
    return true;
}

// Stock 01.002.001 bytes at every probed site ("orig" column of the VI-Patch table).
static void img_vanilla(FakeImage *im)
{
    memset(im, 0, sizeof(*im));
    img_put(im, 0x03F73E51, "8b831c0e0000");                               // frame-rate setter
    img_put(im, 0x062EADC0, "c4e2791805230c9903c5f8138790000000c3cccccc"); // resolution scale
    img_put(im, 0x04BBE045, "80bbd4000000018b83980000000f84f60c0000");     // first person
    img_put(im, 0x00A722AF, "0f85a3000000");                               // vignette
    img_put(im, 0x040252BB, "02");                                         // depth of field
    img_put(im, 0x00A72FF4, "2c5e924b");                                   // lens flare
    img_put(im, 0x038EC0EF, "e8fc180000");                                 // motion blur
    img_put(im, 0x04477F43, "cccccccccccccccccc");                         // skip intro
    img_put(im, 0x0151BF25, "833dd464ab0900");                             // weather fix 3.3
    img_put(im, 0x014E7421, "488b74d608488d3cbf");                         // weather fix classic
    img_put(im, 0x06C7C1FB, "e8504e38f9");                                 // no clothing
    img_put(im, 0x0113C28C, "e80f210000");                                 // mandy
    img_put(im, 0x065743B2, "20");                                         // close game fix
    img_put(im, 0x0847B8A4, "89f981c900100000");                           // uncensored
    img_put(im, 0x01071014, "3866070d");                                   // PS5 Pro preset
    img_put(im, 0x000F3447, "0442ff0d");                                   // PS5 Pro preset, TAA line
    img_put(im, 0x064B7466, "c5f81005fe2b2e07");                           // dark edges
    img_put(im, 0x064B7481, "c5fa1005ff2b2e07");                           // dark edges (half form)
    img_put(im, 0x01F6B340, "554889e541574156");                           // hidden settings
    img_put(im, 0x0196C03C, "c5fa118bdc060000");                           // projection (FOV + ultrawide)
    img_put(im, 0x00A7A30C, "c5fa100d0418d40d");                           // ultrawide
    img_put(im, 0x00A7A35B, "c5fa1085d0f1ffff");                           // FOV view
    img_put(im, 0x08F6A231, "00000000");                                   // ultrawide cave (empty)
    img_put(im, 0x0E7C7F80, "0000000000000000");                           // FOV percent (bss)
    img_put(im, 0x06DD3BD1, "01");                                         // story cheats flag
}

static void test_probe_vanilla_game_detects_nothing(void)
{
    FakeImage im;
    img_vanilla(&im);
    ViPatchAddon v;
    Ps5PatchesAddon p;
    addons_probe_vipatch(img_read, &im, UINT64_C(0x400000), &v);
    addons_probe_ps5patches(img_read, &im, &v, &p);

    // Regression: No Dark Edges compared only c5 f8 10 05, which the stock instruction shares,
    // so an unpatched game reported VI-Patch as installed.
    EXPECT(v.installed_mask == 0u, "stock game must have an empty VI-Patch mask, got 0x%08x",
           (unsigned)v.installed_mask);
    EXPECT(!v.detected && !v.has_owntog, "stock game must not detect VI-Patch");
    EXPECT(p.installed_mask == 0u && !p.detected, "stock game must not detect GTA VI Patches (0x%x)",
           (unsigned)p.installed_mask);

    AddonState a;
    addons_init(&a);
    a.vip = v;
    a.ps5p = p;
    EXPECT(!addons_any_detected(&a), "stock game must not show the Add-Ons row");
}

static void test_probe_vipatch_v16_defaults(void)
{
    // vipatch.txt defaults of payload 1.6: 60 FPS, Weather fix, Unlock hidden settings, FOV.
    FakeImage im;
    img_vanilla(&im);
    img_put(&im, 0x03F73E51, "b83c00000090");
    img_put(&im, 0x0151BF25, "e9d6e4a407cccc");
    img_put(&im, 0x01F6B340, "e93b050007909090");
    img_put(&im, 0x00A7A35B, "e910ff4e080f1f00");
    img_put(&im, 0x0196C03C, "e980e25f070f1f00");
    img_put(&im, 0x0E7C7F80, "96000000"); // fov.txt fov=150

    ViPatchAddon v;
    Ps5PatchesAddon p;
    addons_probe_vipatch(img_read, &im, UINT64_C(0x400000), &v);
    addons_probe_ps5patches(img_read, &im, &v, &p);

    EXPECT(v.detected && !v.has_owntog && !v.has_owntog_cf, "v1.6 detected without OWNTOG rows");
    EXPECT(v.installed_mask == (VIPF_60FPS | VIPF_WEATHER_FIX | VIPF_HIDDEN_SETTINGS | VIPF_FOV),
           "v1.6 default mask wrong: 0x%08x", (unsigned)v.installed_mask);
    EXPECT(v.fov_tp_pct == 150u, "FOV percent must come from the cave state, got %u", (unsigned)v.fov_tp_pct);

    // Regression: the shared frame-rate setter alone made "GTA VI Patches" appear (ps5_patches=1).
    EXPECT(p.installed_mask == PS5PF_FPS_60 && p.vipatch_owned == PS5PF_FPS_60 && !p.detected,
           "VI-Patch's own 60 FPS must not count as an EizoVoid install (mask 0x%x owned 0x%x det %d)",
           (unsigned)p.installed_mask, (unsigned)p.vipatch_owned, (int)p.detected);

    AddonState a;
    addons_init(&a);
    a.vip = v;
    a.ps5p = p;
    AddonHubItem hub[4];
    EXPECT(addons_hub_list(&a, hub) == 1 && hub[0] == ADDON_HUB_VIPATCH, "only VI-Patch in the hub");

    ViPatchSubmenu subs[4];
    EXPECT(addons_vipatch_submenus(&v, subs) == 3, "v1.6 defaults: Camera, Visuals, Gore & World");
    ViPatchItemId it[16];
    EXPECT(addons_vipatch_items(&v, VIP_SUB_CAMERA, it) == 1 && it[0] == VIP_ITEM_FOV_TP, "FOV slider row");
    EXPECT(addons_vipatch_items(&v, VIP_SUB_VISUALS, it) == 1 && it[0] == VIP_ITEM_FPS_INFO, "Frame Rate row");
    EXPECT(addons_vipatch_items(&v, VIP_SUB_GORE_WORLD, it) == 2 && it[0] == VIP_ITEM_WEATHER_FIX &&
           it[1] == VIP_ITEM_HIDDEN_SETTINGS, "Weather Fix + Hidden Settings rows");
}

static void test_probe_vipatch_v16_all_toggles(void)
{
    FakeImage im;
    img_vanilla(&im);
    img_put(&im, 0x03F73E51, "b82800000090");                               // 40 FPS
    img_put(&im, 0x062EADC0, "c787900000000000003fc787940000000000003fc3"); // 1080p
    img_put(&im, 0x04BBE045, "e996b23a049090909090909090909090909090");     // First person
    img_put(&im, 0x00A722AF, "e9a400000090");                               // No Vignette
    img_put(&im, 0x040252BB, "00");                                         // No depth of field
    img_put(&im, 0x00A72FF4, "94ade917");                                   // No lens flare
    img_put(&im, 0x04477F43, "c7470801000000eb0f");                         // Skip intro logos
    img_put(&im, 0x014E7421, "6bc043660f1f440000");                         // Weather fix Classic
    img_put(&im, 0x06C7C1FB, "e900d62e02");                                 // No clothing
    img_put(&im, 0x0113C28C, "e96fd4e207");                                 // Mandy replaces Lucia
    img_put(&im, 0x065743B2, "01");                                         // Close game fix
    img_put(&im, 0x0847B8A4, "400fb6cf80cd1090");                           // Uncensored
    img_put(&im, 0x01071014, "c05bc208");                                   // PS5 Pro preset (PSSR)
    img_put(&im, 0x064B7466, "c5f81005e2767c03");                           // No Dark Edges
    img_put(&im, 0x00A7A30C, "e935ff4e080f1f00");                           // Ultrawide hook
    img_put(&im, 0x0196C03C, "e9dfe15f070f1f00");                           // projection -> ultrawide cave
    img_put(&im, 0x08F6A231, "55551540");                                   // 21:9

    ViPatchAddon v;
    Ps5PatchesAddon p;
    addons_probe_vipatch(img_read, &im, UINT64_C(0x400000), &v);
    addons_probe_ps5patches(img_read, &im, &v, &p);

    const uint32_t want = VIPF_40FPS | VIPF_1080P | VIPF_FIRST_PERSON | VIPF_NO_VIGNETTE | VIPF_NO_DOF |
                          VIPF_NO_LENS_FLARE | VIPF_SKIP_INTRO | VIPF_WEATHER_FIX | VIPF_WEATHER_CLASSIC |
                          VIPF_NO_CLOTHING | VIPF_MANDY | VIPF_CLOSE_FIX | VIPF_UNCENSORED |
                          VIPF_PRO_PSSR | VIPF_NO_DARK_EDGES | VIPF_ULTRAWIDE;
    EXPECT(v.installed_mask == want, "v1.6 full mask: got 0x%08x want 0x%08x (diff 0x%08x)",
           (unsigned)v.installed_mask, (unsigned)want, (unsigned)(v.installed_mask ^ want));
    EXPECT(v.ultrawide == 1u, "ultrawide cave aspect 2.3333 must decode as 21:9");
    // Regression: the projection hook is shared with Ultrawide, so it alone is not the FOV patch.
    EXPECT((v.installed_mask & VIPF_FOV) == 0u, "Ultrawide without FOV must not show the FOV slider");
    // Regression: the header carried the XML address 0x06038F5F (not rebased) for No clothing.
    EXPECT(im.reads_at_stale_no_clothing_rva == 0u, "probe still reads the stale No clothing address");
    EXPECT((v.active_mask & (VIPF_NO_VIGNETTE | VIPF_NO_DOF | VIPF_UNCENSORED | VIPF_NO_DARK_EDGES)) ==
           (VIPF_NO_VIGNETTE | VIPF_NO_DOF | VIPF_UNCENSORED | VIPF_NO_DARK_EDGES),
           "installed boot-time toggles must read as On (active 0x%08x)", (unsigned)v.active_mask);

    ViPatchItemId cam[16], vis[16], gw[16];
    int ncam = addons_vipatch_items(&v, VIP_SUB_CAMERA, cam);
    EXPECT(ncam == 3 && cam[0] == VIP_ITEM_FIRST_PERSON && cam[1] == VIP_ITEM_NO_CLOTHING &&
           cam[2] == VIP_ITEM_MANDY, "Camera rows: First Person, No Clothing, Mandy (got %d)", ncam);
    int nvis = addons_vipatch_items(&v, VIP_SUB_VISUALS, vis);
    EXPECT(nvis == 8 && vis[0] == VIP_ITEM_NO_VIGNETTE && vis[1] == VIP_ITEM_NO_DARK_EDGES &&
           vis[2] == VIP_ITEM_NO_DOF && vis[3] == VIP_ITEM_NO_LENS_FLARE && vis[4] == VIP_ITEM_ULTRAWIDE &&
           vis[5] == VIP_ITEM_FPS_INFO && vis[6] == VIP_ITEM_RESOLUTION && vis[7] == VIP_ITEM_PRO_PRESET,
           "Visuals rows wrong (got %d)", nvis);
    int ngw = addons_vipatch_items(&v, VIP_SUB_GORE_WORLD, gw);
    EXPECT(ngw == 4 && gw[0] == VIP_ITEM_UNCENSORED && gw[1] == VIP_ITEM_WEATHER_FIX &&
           gw[2] == VIP_ITEM_SKIP_INTRO && gw[3] == VIP_ITEM_CLOSE_FIX, "Gore & World rows wrong (got %d)", ngw);

    // Chord rows stay actionable; boot-time rows are status only on v1.6.
    EXPECT(!addons_vipatch_item_is_info(&v, VIP_ITEM_FIRST_PERSON) &&
           !addons_vipatch_item_is_info(&v, VIP_ITEM_NO_CLOTHING) &&
           !addons_vipatch_item_is_info(&v, VIP_ITEM_NO_DOF), "chord/toggle rows must send commands");
    EXPECT(addons_vipatch_item_is_info(&v, VIP_ITEM_ULTRAWIDE) &&
           addons_vipatch_item_is_info(&v, VIP_ITEM_RESOLUTION) &&
           addons_vipatch_item_is_info(&v, VIP_ITEM_CLOSE_FIX), "boot-time rows must be status only");

    // Close game fix and 40 FPS are VI-Patch's here: nothing left for the EizoVoid page.
    EXPECT(p.installed_mask == (PS5PF_CLOSE_FIX | PS5PF_FPS_40) && !p.detected,
           "shared signatures belong to VI-Patch (mask 0x%x det %d)", (unsigned)p.installed_mask, (int)p.detected);

    // Variants: 720p, 60 FPS, TAA preset, 32:9, Weather fix 3.3 and the FOV pair.
    img_put(&im, 0x062EADC0, "c78790000000abaaaa3ec78794000000abaaaa3ec3");
    img_put(&im, 0x03F73E51, "b83c00000090");
    img_put(&im, 0x000F3447, "8c37ba09");
    img_put(&im, 0x08F6A231, "398e6340");
    img_put(&im, 0x014E7421, "488b74d608488d3cbf");
    img_put(&im, 0x0151BF25, "e9d6e4a407cccc");
    addons_probe_vipatch(img_read, &im, UINT64_C(0x400000), &v);
    EXPECT((v.installed_mask & (VIPF_720P | VIPF_1080P)) == VIPF_720P, "720p scale 0.3333");
    EXPECT((v.installed_mask & (VIPF_60FPS | VIPF_40FPS)) == VIPF_60FPS, "60 FPS setter");
    EXPECT((v.installed_mask & (VIPF_PRO_TAA | VIPF_PRO_PSSR)) == VIPF_PRO_TAA, "TAA preset line");
    EXPECT(v.ultrawide == 2u, "ultrawide cave aspect 3.5555 must decode as 32:9");
    EXPECT((v.installed_mask & (VIPF_WEATHER_FIX | VIPF_WEATHER_CLASSIC)) == VIPF_WEATHER_FIX, "Weather fix 3.3");
}

static void test_probe_eizovoid_attribution(void)
{
    // EizoVoid/HSgod 60 FPS preset + Close Game fix only, no VI-Patch feature anywhere.
    FakeImage im;
    img_vanilla(&im);
    img_put(&im, 0x03F73E51, "B83C00000090");
    img_put(&im, 0x065743B2, "01");
    ViPatchAddon v;
    Ps5PatchesAddon p;
    addons_probe_vipatch(img_read, &im, UINT64_C(0x400000), &v);
    addons_probe_ps5patches(img_read, &im, &v, &p);
    EXPECT(!v.detected, "shared signatures alone must not detect VI-Patch (mask 0x%08x)", (unsigned)v.installed_mask);
    EXPECT(p.detected && p.vipatch_owned == 0u, "shared signatures fall to GTA VI Patches without VI-Patch");
    Ps5PatchItemId items[8];
    int n = addons_ps5patches_items(&p, items);
    EXPECT(n == 2 && items[0] == PS5P_ITEM_CLOSE_FIX && items[1] == PS5P_ITEM_FPS_PRESET,
           "Close Game Fix + FPS Preset rows, got %d", n);

    // Add VI-Patch First person plus EizoVoid-only patches (XML address - 0x400000).
    img_put(&im, 0x04BBE045, "e996b23a049090909090909090909090909090");
    img_put(&im, 0x01751F82, "E94EFEFFFF");     // In-game FPS counter hook
    img_put(&im, 0x0AFAD140, "0101");           // counter flags, bit 0x02 of +1 clear = visible
    img_put(&im, 0x03E7B4BB, "E87C462601");     // All Weapons (Wheel + Trunk)
    img_put(&im, 0x02D321A6, "0F8439010000");   // Never Die (toggle)
    img_put(&im, 0x06B8E34F, "488B038B3831C0"); // Story Missions with Cheats
    addons_probe_vipatch(img_read, &im, UINT64_C(0x400000), &v);
    addons_probe_ps5patches(img_read, &im, &v, &p);
    EXPECT(v.detected && p.detected, "both suites detected");
    EXPECT(p.installed_mask == (PS5PF_FPS_COUNTER | PS5PF_ALL_WEAPONS | PS5PF_NEVER_DIE_TOG |
                                PS5PF_STORY_CHEATS | PS5PF_CLOSE_FIX | PS5PF_FPS_60),
           "EizoVoid mask wrong: 0x%x", (unsigned)p.installed_mask);
    EXPECT(p.vipatch_owned == (PS5PF_CLOSE_FIX | PS5PF_FPS_60), "shared rows move to the VI-Patch pages");
    EXPECT(p.fps_counter_visible, "FPS counter starts visible");
    n = addons_ps5patches_items(&p, items);
    EXPECT(n == 4 && items[0] == PS5P_ITEM_FPS_COUNTER && items[1] == PS5P_ITEM_ALL_WEAPONS &&
           items[2] == PS5P_ITEM_NEVER_DIE && items[3] == PS5P_ITEM_STORY_CHEATS,
           "EizoVoid-only rows, got %d", n);
    ViPatchItemId gw[16];
    int ngw = addons_vipatch_items(&v, VIP_SUB_GORE_WORLD, gw);
    EXPECT(ngw == 1 && gw[0] == VIP_ITEM_CLOSE_FIX, "Close Game Fix listed once, under VI-Patch");

    img_put(&im, 0x0AFAD140, "0103"); // R1 + R3 pressed: hidden
    addons_probe_ps5patches(img_read, &im, &v, &p);
    EXPECT(!p.fps_counter_visible, "FPS counter hidden flag");
}

static void test_ps5patches_dynamic_and_weapons_relabel(void)
{
    Ps5PatchesAddon empty;
    memset(&empty, 0, sizeof(empty));
    Ps5PatchItemId items[8];
    EXPECT(addons_ps5patches_items(&empty, items) == 0, "empty ps5p must list 0 items");

    Ps5PatchesAddon p;
    memset(&p, 0, sizeof(p));
    p.detected = true;
    p.installed_mask = PS5PF_FPS_COUNTER | PS5PF_ALL_WEAPONS | PS5PF_NEVER_DIE_TOG |
                       PS5PF_STORY_CHEATS | PS5PF_CLOSE_FIX | PS5PF_FPS_60;
    p.fps_counter_visible = true;

    int n = addons_ps5patches_items(&p, items);
    EXPECT(n == 6 && items[0] == PS5P_ITEM_FPS_COUNTER && items[1] == PS5P_ITEM_ALL_WEAPONS,
           "expected 6 ps5p items, got %d", n);

    // Check Weapons & Chaos dynamically relabels Hauner's Hat -> "All Weapons + Trunk"
    PhoneApp app;
    phone_app_init(&app);
    PhoneAppInput in;
    memset(&in, 0, sizeof(in));
    in.phone_open = true;
    in.now_us = 2000000u;
    addons_init(&in.addons);
    in.addons.ps5p = p;

    app.phone_open = true;
    app.app_open = true;
    app.depth = 2;
    app.stack[0].page = PHONE_PAGE_ROOT;
    app.stack[1].page = PHONE_PAGE_CHEAT_CAT;
    app.stack[1].param = (int)VCHEAT_CAT_WEAPONS;

    bool found_relabel = false;
    int wcnt = vanilla_cheat_cat_count(VCHEAT_CAT_WEAPONS);
    for (int r = 0; r < wcnt; r++) {
        app.stack[1].selected_row = r;
        app.stack[1].scroll_top = (r >= PHONE_VISIBLE_ROWS) ? (r - PHONE_VISIBLE_ROWS + 1) : 0;
        CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
        CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
        uint32_t ccnt = 0;
        uint32_t scnt = phone_app_build_ui(&app, &in, circles, &ccnt, NULL, NULL, slots);
        for (uint32_t i = 0; i < scnt; i++) {
            if (strstr(slots[i].html, "All Weapons+Trunk") != NULL)
                found_relabel = true;
        }
    }
    EXPECT(found_relabel, "Weapons & Chaos must show 'All Weapons+Trunk' when EizoVoid patch is active");

    // Toggle FPS Counter on PS5 Patches page
    app.stack[1].page = PHONE_PAGE_PS5PATCHES;
    app.stack[1].param = 0;
    app.stack[1].selected_row = 0;
    app.stack[1].scroll_top = 0;
    in.buttons = GAME_PAD_CROSS;
    in.now_us += 100000u;
    PhoneAppOutput out = phone_app_step(&app, &in);
    EXPECT((out.actions & PHONE_ACT_PS5PATCH_CMD) != 0u &&
           out.ps5patch_item == PS5P_ITEM_FPS_COUNTER,
           "Cross on FPS Counter must emit PS5P_ITEM_FPS_COUNTER");
}

static size_t stub_status_cb(void *ctx, char *out, size_t cap)
{
    (void)ctx;
    return (size_t)snprintf(out, cap,
        "{\"source\":\"gta6-ps5\",\"attached\":true,\"in_gameplay\":true,\"in_vehicle\":true,"
        "\"enabled\":true,\"phase\":\"flight\",\"on_wheels\":false,"
        "\"cruise\":false,\"soft_landing\":true,\"npc_float\":false,"
        "\"npc_floating_count\":0,\"forward_mps\":33.0,\"altitude_m\":12.5,"
        "\"lift\":1.20,\"thrust\":1.10,\"drag\":0.90}\n");
}

static bool stub_cmd_cb(void *ctx, const char *cmd, int val)
{
    int *seen_open = (int *)ctx;
    if (strcmp(cmd, "open") == 0) {
        *seen_open = val;
        return true;
    }
    return false;
}

static void test_loopback_http_roundtrip(void)
{
    PhoneHttp srv = PHONE_HTTP_CLOSED;
    int seen_open = -1;
    srv.status_cb = stub_status_cb;
    srv.cmd_cb = stub_cmd_cb;
    srv.ctx = &seen_open;

    // Bind ephemeral port (0) on 127.0.0.1
    EXPECT(phone_http_open(&srv, INADDR_LOOPBACK, 0), "phone_http_open ephemeral failed");
    if (srv.listener < 0) return;

    struct sockaddr_in sa;
    socklen_t slen = sizeof(sa);
    memset(&sa, 0, sizeof(sa));
    EXPECT(getsockname(srv.listener, (struct sockaddr *)&sa, &slen) == 0, "getsockname failed");
    uint16_t port = ntohs(sa.sin_port);
    EXPECT(port != 0, "ephemeral port is 0");

    // Fork a short-lived client so single-threaded server tick serves 3 requests cleanly
    pid_t pid = fork();
    EXPECT(pid >= 0, "fork failed");
    if (pid == 0) {
        phone_http_close(&srv);
        char body[1024];
        bool ok1 = phone_http_loopback_req(port, "GET", "/status", 500, body, sizeof(body));
        FlyingCarsAddon fly;
        bool ok2 = ok1 && addons_parse_flying_cars_json(body, &fly) && fly.enabled &&
                   fabsf(fly.lift - 1.20f) < 0.01f;
        bool ok3 = phone_http_loopback_req(port, "PUT", "/phone/open/1", 500, body, sizeof(body));
        bool ok4 = phone_http_loopback_req(port, "PUT", "/shutdown", 500, body, sizeof(body));
        _exit((ok1 && ok2 && ok3 && ok4) ? 0 : 1);
    }

    struct timespec ts = { 0, 2000000 }; // 2ms
    for (int i = 0; i < 400 && !srv.shutdown_requested; i++) {
        phone_http_tick(&srv);
        nanosleep(&ts, NULL);
    }
    // Drain final response bytes
    for (int i = 0; i < 20 && srv.client >= 0; i++) {
        phone_http_tick(&srv);
        nanosleep(&ts, NULL);
    }

    int st = 0;
    waitpid(pid, &st, 0);
    EXPECT(WIFEXITED(st) && WEXITSTATUS(st) == 0, "loopback HTTP client failed");
    EXPECT(seen_open == 1, "PUT /phone/open/1 was not dispatched (seen_open=%d)", seen_open);
    EXPECT(srv.shutdown_requested, "PUT /shutdown did not set shutdown_requested");
    phone_http_close(&srv);
}

int main(void)
{
    test_flying_cars_json_parser();
    test_vipatch_dynamic_v16_vs_v19();
    test_probe_vanilla_game_detects_nothing();
    test_probe_vipatch_v16_defaults();
    test_probe_vipatch_v16_all_toggles();
    test_probe_eizovoid_attribution();
    test_ps5patches_dynamic_and_weapons_relabel();
    test_loopback_http_roundtrip();

    if (g_failures != 0) {
        fprintf(stderr, "test_addons: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("test_addons: ALL PASSED\n");
    return 0;
}
