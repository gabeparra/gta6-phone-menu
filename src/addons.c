#include "addons.h"
#include "gta6_offsets.h"
#include <float.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const FlyingCarsPreset kFlyPresets[FLY_PRESET_COUNT] = {
    { "Balanced",      "1.00x", 1.00f, 1.00f, 1.00f },
    { "Jet Fighter",   "Fast",  1.35f, 1.55f, 0.75f },
    { "Floaty Arcade", "Glide", 1.50f, 1.10f, 0.60f },
    { "Heavy Cargo",   "Calm",  0.75f, 0.85f, 1.25f }
};

static const char *const kViPatchCfNames[VIPATCH_CF_COUNT] = {
    "Off",
    "Vice Neon",
    "Miami Pink",
    "Mexico Filter",
    "Golden Hour",
    "Synthwave",
    "Noir",
    "Old Film",
    "Night Vision",
    "Bleach",
    "Cold Blue",
    "Matrix"
};

static const char *const kPhysFatKeys[PHYS_FAT_TIER_COUNT] = {
    "stock", "lean", "soft", "chubby", "heavy", "plus", "ultra"
};
static const char *const kPhysFatLabels[PHYS_FAT_TIER_COUNT] = {
    "Stock", "Lean", "Soft", "Chubby", "Heavy", "Plus Max", "Ultra"
};
static const char *const kPhysMuscleKeys[PHYS_MUSCLE_TIER_COUNT] = {
    "stock", "athletic", "bodybuilder", "hulk", "max"
};
static const char *const kPhysMuscleLabels[PHYS_MUSCLE_TIER_COUNT] = {
    "Stock", "Athletic", "Bodybuilder", "Hulk", "Max"
};
static const char *const kPhysZoneLabels[PHYS_ZONE_COUNT] = {
    "Chest", "Belly", "Hips & Butt", "Legs", "Arms", "Back & Neck"
};

static const PhysiqueSlider kPhysSliders[PHYS_SLIDER_COUNT] = {
    // Zone 0: Chest (8)
    {  0, 0, true,  "chest_fat",           "Chest Fat"        },
    {  1, 0, false, "chest_muscle",        "Chest Muscle"     },
    {  2, 0, true,  "breast_size",         "Breast Size"      },
    {  3, 0, true,  "breast_height",       "Breast Height"    },
    {  4, 0, true,  "breast_spacing",      "Breast Spacing"   },
    {  5, 0, true,  "breast_round",        "Breast Round"     },
    {  6, 0, true,  "cleavage",            "Cleavage"         },
    {  7, 0, true,  "chest_height",        "Chest Height"     },
    // Zone 1: Belly (5)
    {  8, 1, true,  "belly_fat",           "Belly Fat"        },
    {  9, 1, false, "belly_muscle",        "Belly Muscle"     },
    { 10, 1, false, "belly_round",         "Belly Round"      },
    { 11, 1, true,  "love_handles",        "Love Handles"     },
    { 12, 1, false, "love_handles_muscle", "Waist Muscle"     },
    // Zone 2: Hips & Butt (7)
    { 13, 2, true,  "hip_fat",             "Hip Fat"          },
    { 14, 2, false, "hip_muscle",          "Hip Muscle"       },
    { 15, 2, false, "hip_width",           "Hip Width"        },
    { 16, 2, true,  "hip_height",          "Hip Height"       },
    { 17, 2, true,  "butt_fat",            "Butt Fat"         },
    { 18, 2, false, "butt_muscle",         "Butt Muscle"      },
    { 19, 2, false, "butt_size",           "Butt Size"        },
    // Zone 3: Legs (4)
    { 20, 3, true,  "thigh_fat",           "Thigh Fat"        },
    { 21, 3, false, "thigh_muscle",        "Thigh Muscle"     },
    { 22, 3, true,  "calf_fat",            "Calf Fat"         },
    { 23, 3, false, "calf_muscle",         "Calf Muscle"      },
    // Zone 4: Arms (8)
    { 24, 4, true,  "shoulder_fat",        "Shoulder Fat"     },
    { 25, 4, false, "shoulder_muscle",     "Shoulder Muscle"  },
    { 26, 4, true,  "upper_arm_fat",       "Upper Arm Fat"    },
    { 27, 4, false, "upper_arm_muscle",    "Upper Arm Muscle" },
    { 28, 4, false, "biceps",              "Biceps"           },
    { 29, 4, false, "triceps",             "Triceps"          },
    { 30, 4, true,  "forearm_fat",         "Forearm Fat"      },
    { 31, 4, false, "forearm_muscle",      "Forearm Muscle"   },
    // Zone 5: Back & Neck (4)
    { 32, 5, true,  "back_fat",            "Back Fat"         },
    { 33, 5, false, "back_muscle",         "Back Muscle"      },
    { 34, 5, true,  "neck_fat",            "Neck Fat"         },
    { 35, 5, false, "neck_muscle",         "Neck Muscle"      },
};

void addons_init(AddonState *a)
{
    if (!a)
        return;
    memset(a, 0, sizeof(*a));
    a->fly.lift = 1.0f;
    a->fly.thrust = 1.0f;
    a->fly.drag = 1.0f;
    snprintf(a->fly.phase, sizeof(a->fly.phase), "Off");
    snprintf(a->phys.preset_mode, sizeof(a->phys.preset_mode), "stock");
    snprintf(a->phys.muscle_tier, sizeof(a->phys.muscle_tier), "stock");
    snprintf(a->phys.fat_tier, sizeof(a->phys.fat_tier), "stock");
    a->vip.fov_tp_pct = 100u;
    a->vip.freecam_speed = 5.0f;
}

size_t addons_status_json(const AddonState *a, char *out, size_t cap)
{
    int len = snprintf(out, cap,
        "{\"flying_cars\":%s,\"flying_enabled\":%s,"
        "\"flying_builtin\":%s,\"flying_in_vehicle\":%s,\"flying_on_wheels\":%s,"
        "\"physique_builtin\":%s,\"physique_slots\":%" PRIu32 ","
        "\"physique\":%s,\"physique_fat_tier\":\"%s\",\"physique_muscle_tier\":\"%s\","
        "\"physique_modified\":%" PRIu32 ",\"vipatch\":%s,\"vipatch_owntog\":%s,"
        "\"vipatch_mask\":\"0x%08" PRIx32 "\",\"vipatch_active_mask\":\"0x%08" PRIx32 "\","
        "\"ps5_patches\":%s,\"ps5_patches_mask\":\"0x%03" PRIx32 "\","
        "\"ps5_patches_vipatch_owned\":\"0x%03" PRIx32 "\",\"fps_counter\":%s}",
        a->fly.detected ? "true" : "false",
        a->fly.enabled ? "true" : "false",
        a->fly.builtin ? "true" : "false",
        a->fly.in_vehicle ? "true" : "false",
        a->fly.on_wheels ? "true" : "false",
        a->phys.builtin ? "true" : "false", a->phys.float_slots,
        a->phys.detected ? "true" : "false",
        a->phys.fat_tier,
        a->phys.muscle_tier,
        a->phys.modified_entries,
        a->vip.detected ? "true" : "false",
        a->vip.has_owntog ? "true" : "false",
        a->vip.installed_mask,
        a->vip.active_mask,
        a->ps5p.detected ? "true" : "false",
        a->ps5p.installed_mask,
        a->ps5p.vipatch_owned,
        a->ps5p.fps_counter_visible ? "true" : "false");
    return len > 0 && (size_t)len < cap ? (size_t)len : 0;
}

bool addons_any_detected(const AddonState *a)
{
    return a && (a->fly.detected || a->phys.detected || a->vip.detected || a->ps5p.detected);
}

const FlyingCarsPreset *addons_flying_preset(int idx)
{
    if (idx < 0 || idx >= FLY_PRESET_COUNT)
        return NULL;
    return &kFlyPresets[idx];
}

const char *addons_vipatch_cf_name(uint32_t preset)
{
    if (preset >= VIPATCH_CF_COUNT)
        return "Off";
    return kViPatchCfNames[preset];
}

static const char *find_json_key(const char *json, const char *key)
{
    size_t klen = strlen(key);
    const char *p = json;
    while ((p = strstr(p, key)) != NULL) {
        if (p > json && p[-1] == '"' && p[klen] == '"') {
            const char *q = p + klen + 1;
            while (*q == ' ' || *q == '\t') q++;
            if (*q == ':') {
                q++;
                while (*q == ' ' || *q == '\t') q++;
                return q;
            }
        }
        p += klen;
    }
    return NULL;
}

static bool value_end(char c)
{
    return c == ',' || c == '}' || c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool json_object(const char *json)
{
    if (!json) return false;
    json += strspn(json, " \t\r\n");
    size_t n = strlen(json);
    while (n && strchr(" \t\r\n", json[n-1])) --n;
    return n >= 2 && *json == '{' && json[n-1] == '}';
}

static bool read_bool(const char *json, const char *key, bool *out)
{
    const char *v = find_json_key(json, key);
    if (!v) return false;
    if (!strncmp(v, "true", 4) && value_end(v[4])) *out = true;
    else if (!strncmp(v, "false", 5) && value_end(v[5])) *out = false;
    else return false;
    return true;
}

static bool json_bool(const char *json, const char *key, bool def)
{
    bool value;
    return read_bool(json, key, &value) ? value : def;
}

static float json_float(const char *json, const char *key, float def)
{
    const char *v = find_json_key(json, key);
    if (!v) return def;
    char *end = NULL;
    float r = strtof(v, &end);
    return end != v && value_end(*end) && r >= -FLT_MAX && r <= FLT_MAX ? r : def;
}

static uint32_t json_u32(const char *json, const char *key, uint32_t def)
{
    const char *v = find_json_key(json, key);
    if (!v || *v < '0' || *v > '9') return def;
    char *end = NULL;
    unsigned long long r = strtoull(v, &end, 10);
    return value_end(*end) && r <= UINT32_MAX ? (uint32_t)r : def;
}

static void json_str(const char *json, const char *key, char *dst, size_t cap, const char *def)
{
    // These tokens also appear in Scaleform markup and /status JSON.
    const char *v = find_json_key(json, key);
    if (v && *v++ == '"') {
        size_t n = strspn(v, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_. ");
        if (n && n < cap && v[n] == '"' && value_end(v[n+1])) {
            memcpy(dst, v, n);
            dst[n] = '\0';
            return;
        }
    }
    snprintf(dst, cap, "%s", def);
}

bool addons_parse_flying_cars_json(const char *json, FlyingCarsAddon *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!json_object(json)) return false;
    char source[24];
    json_str(json, "source", source, sizeof(source), "");
    if (strcmp(source, "gta6-ps5") || !read_bool(json, "enabled", &out->enabled))
        return false;
    out->lift = json_float(json, "lift", 0.0f);
    out->thrust = json_float(json, "thrust", 0.0f);
    out->drag = json_float(json, "drag", 0.0f);
    if (out->lift < 0.25f || out->lift > 2.0f || out->thrust < 0.25f ||
        out->thrust > 2.0f || out->drag < 0.25f || out->drag > 2.0f)
        return false;

    out->detected = true;
    out->attached = json_bool(json, "attached", true);
    out->in_gameplay = json_bool(json, "in_gameplay", false);
    out->in_vehicle = json_bool(json, "in_vehicle", false);
    out->on_wheels = json_bool(json, "on_wheels", true);
    out->cruise_active = json_bool(json, "cruise", false);
    out->soft_landing = json_bool(json, "soft_landing", false);
    out->npc_float = json_bool(json, "npc_float", false);
    out->npc_floating_count = json_u32(json, "npc_floating_count", 0u);
    out->speed_mps = json_float(json, "forward_mps", 0.0f);
    out->altitude_m = json_float(json, "altitude_m", 0.0f);
    json_str(json, "phase", out->phase, sizeof(out->phase), out->enabled ? "Armed" : "Off");
    return true;
}

bool addons_parse_physique_json(const char *json, PhysiqueAddon *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof(*out));
    snprintf(out->preset_mode, sizeof(out->preset_mode), "stock");
    snprintf(out->muscle_tier, sizeof(out->muscle_tier), "stock");
    snprintf(out->fat_tier, sizeof(out->fat_tier), "stock");
    if (!json_object(json))
        return false;

    char mod[32] = "";
    json_str(json, "mod", mod, sizeof(mod), "");
    if (strcmp(mod, "gta6-physique") != 0)
        return false;

    out->attached = json_bool(json, "attached", false);
    out->heap_scanned = json_bool(json, "heap_scanned", false);
    out->verified_clusters = json_u32(json, "heap_verified_clusters", 0u);
    out->float_slots = find_json_key(json, "body_float_count")
                           ? json_u32(json, "body_float_count", 0u)
                           : json_u32(json, "muscle_float_count", 0u);
    out->modified_entries = json_u32(json, "modified_entries", 0u);
    json_str(json, "preset_mode", out->preset_mode, sizeof(out->preset_mode), "stock");
    json_str(json, "active_tier", out->muscle_tier, sizeof(out->muscle_tier), "stock");
    json_str(json, "fat_tier", out->fat_tier, sizeof(out->fat_tier), "stock");

    const char *bobj = find_json_key(json, "body");
    if (bobj && *bobj == '{') {
        const char *bend = strchr(bobj, '}');
        if (!bend || !strchr(bend + 1, '}')) return false;
        for (int i = 0; i < PHYS_SLIDER_COUNT; ++i) {
            const char *v = find_json_key(bobj, kPhysSliders[i].key);
            if (!v || v > bend)
                continue;
            if (!strncmp(v, "null", 4) && value_end(v[4]))
                continue;
            char *end = NULL;
            float f = strtof(v, &end);
            float lo = kPhysSliders[i].is_signed ? -5.0f : 0.0f;
            if (end == v || !value_end(*end) || !(f >= lo && f <= 5.0f))
                return false;
            out->body_set[i] = true;
            out->body_cur[i] = f;
        }
    }
    out->detected = true;
    return true;
}

bool addons_physique_write_ok(const char *json)
{
    return json_object(json) && json_u32(json, "failed", UINT32_MAX) == 0;
}

bool addons_poll_expired(unsigned *misses, bool success)
{
    if (success) *misses = 0;
    else if (*misses < 3) ++*misses;
    return *misses >= 3;
}

const char *addons_phys_fat_tier_key(int idx)
{
    return (idx >= 0 && idx < PHYS_FAT_TIER_COUNT) ? kPhysFatKeys[idx] : "stock";
}

const char *addons_phys_fat_tier_label(int idx)
{
    return (idx >= 0 && idx < PHYS_FAT_TIER_COUNT) ? kPhysFatLabels[idx] : "Stock";
}

const char *addons_phys_muscle_tier_key(int idx)
{
    return (idx >= 0 && idx < PHYS_MUSCLE_TIER_COUNT) ? kPhysMuscleKeys[idx] : "stock";
}

const char *addons_phys_muscle_tier_label(int idx)
{
    return (idx >= 0 && idx < PHYS_MUSCLE_TIER_COUNT) ? kPhysMuscleLabels[idx] : "Stock";
}

const char *addons_phys_zone_label(int zone)
{
    return (zone >= 0 && zone < PHYS_ZONE_COUNT) ? kPhysZoneLabels[zone] : "Body";
}

int addons_phys_zone_count(int zone)
{
    int n = 0;
    for (int i = 0; i < PHYS_SLIDER_COUNT; ++i)
        if ((int)kPhysSliders[i].zone == zone)
            n++;
    return n;
}

const PhysiqueSlider *addons_phys_zone_slider(int zone, int row)
{
    if (row < 0)
        return NULL;
    int seen = 0;
    for (int i = 0; i < PHYS_SLIDER_COUNT; ++i) {
        if ((int)kPhysSliders[i].zone == zone) {
            if (seen == row)
                return &kPhysSliders[i];
            seen++;
        }
    }
    return NULL;
}

const PhysiqueSlider *addons_phys_slider_by_idx(int idx)
{
    return (idx >= 0 && idx < PHYS_SLIDER_COUNT) ? &kPhysSliders[idx] : NULL;
}

int addons_hub_list(const AddonState *a, AddonHubItem out[4])
{
    if (!a || !out)
        return 0;
    int n = 0;
    if (a->fly.detected)  out[n++] = ADDON_HUB_FLYING_CARS;
    if (a->phys.detected) out[n++] = ADDON_HUB_PHYSIQUE;
    if (a->vip.detected)  out[n++] = ADDON_HUB_VIPATCH;
    if (a->ps5p.detected) out[n++] = ADDON_HUB_PS5_PATCHES;
    return n;
}

int addons_vipatch_items(const ViPatchAddon *v, ViPatchSubmenu sub, ViPatchItemId out[16])
{
    if (!v || !v->detected || !out)
        return 0;
    int n = 0;
    switch (sub) {
    case VIP_SUB_CAMERA:
        if (v->installed_mask & VIPF_FIRST_PERSON) out[n++] = VIP_ITEM_FIRST_PERSON;
        if (v->installed_mask & VIPF_FREECAM) {
            out[n++] = VIP_ITEM_FREECAM_TOG;
            out[n++] = VIP_ITEM_FREECAM_SPEED;
        }
        if (v->installed_mask & VIPF_NO_CLOTHING) out[n++] = VIP_ITEM_NO_CLOTHING;
        if (v->installed_mask & VIPF_FOV) {
            out[n++] = VIP_ITEM_FOV_TP;
            if (v->has_owntog)
                out[n++] = VIP_ITEM_FOV_FP;
        }
        if (v->has_owntog || (v->installed_mask & VIPF_GYRO))
            out[n++] = VIP_ITEM_GYRO;
        if (v->installed_mask & VIPF_MANDY) out[n++] = VIP_ITEM_MANDY;
        break;

    case VIP_SUB_VISUALS:
        if (v->has_owntog || (v->installed_mask & VIPF_NO_VIGNETTE))   out[n++] = VIP_ITEM_NO_VIGNETTE;
        if (v->has_owntog || (v->installed_mask & VIPF_NO_DARK_EDGES)) out[n++] = VIP_ITEM_NO_DARK_EDGES;
        if (v->has_owntog || (v->installed_mask & VIPF_NO_DOF))        out[n++] = VIP_ITEM_NO_DOF;
        if (v->has_owntog || (v->installed_mask & VIPF_NO_LENS_FLARE)) out[n++] = VIP_ITEM_NO_LENS_FLARE;
        if (v->has_owntog || (v->installed_mask & VIPF_NO_MOTION_BLUR))out[n++] = VIP_ITEM_NO_MOTION_BLUR;
        if (v->has_owntog || (v->installed_mask & VIPF_NO_BLOOM))      out[n++] = VIP_ITEM_NO_BLOOM;
        if (v->has_owntog || (v->installed_mask & VIPF_NO_CAM_SHAKE))  out[n++] = VIP_ITEM_NO_CAM_SHAKE;
        if (v->has_owntog || (v->installed_mask & VIPF_ULTRAWIDE))     out[n++] = VIP_ITEM_ULTRAWIDE;
        if (v->installed_mask & (VIPF_60FPS | VIPF_40FPS | VIPF_120HZ)) out[n++] = VIP_ITEM_FPS_INFO;
        if (v->installed_mask & (VIPF_1080P | VIPF_720P))               out[n++] = VIP_ITEM_RESOLUTION;
        if (v->installed_mask & (VIPF_PRO_PSSR | VIPF_PRO_TAA))         out[n++] = VIP_ITEM_PRO_PRESET;
        break;

    case VIP_SUB_GORE_WORLD:
        if (v->has_owntog || (v->installed_mask & VIPF_GORE_DEAD))  out[n++] = VIP_ITEM_GORE_DEAD;
        if (v->has_owntog_dism)                                      out[n++] = VIP_ITEM_DISMEMBER;
        if (v->has_owntog || (v->installed_mask & VIPF_UNCENSORED)) out[n++] = VIP_ITEM_UNCENSORED;
        if (v->installed_mask & VIPF_WEATHER_FIX)                   out[n++] = VIP_ITEM_WEATHER_FIX;
        if (v->installed_mask & VIPF_SKIP_INTRO)                    out[n++] = VIP_ITEM_SKIP_INTRO;
        if (v->installed_mask & VIPF_CLOSE_FIX)                     out[n++] = VIP_ITEM_CLOSE_FIX;
        if (v->installed_mask & VIPF_HIDDEN_SETTINGS)               out[n++] = VIP_ITEM_HIDDEN_SETTINGS;
        break;

    case VIP_SUB_COLOR_FILTER:
        if (v->has_owntog_cf) {
            out[n++] = VIP_ITEM_CF_PRESET;
            out[n++] = VIP_ITEM_CF_STRENGTH;
        }
        break;
    }
    return n;
}

int addons_vipatch_submenus(const ViPatchAddon *v, ViPatchSubmenu out[4])
{
    if (!v || !v->detected || !out)
        return 0;
    ViPatchItemId tmp[16];
    int n = 0;
    if (addons_vipatch_items(v, VIP_SUB_CAMERA, tmp) > 0)       out[n++] = VIP_SUB_CAMERA;
    if (addons_vipatch_items(v, VIP_SUB_VISUALS, tmp) > 0)      out[n++] = VIP_SUB_VISUALS;
    if (addons_vipatch_items(v, VIP_SUB_COLOR_FILTER, tmp) > 0) out[n++] = VIP_SUB_COLOR_FILTER;
    if (addons_vipatch_items(v, VIP_SUB_GORE_WORLD, tmp) > 0)   out[n++] = VIP_SUB_GORE_WORLD;
    return n;
}

int addons_ps5patches_items(const Ps5PatchesAddon *p, Ps5PatchItemId out[8])
{
    if (!p || !p->detected || !out)
        return 0;
    // Shared signatures VI-Patch already lists stay off this page (no duplicate rows).
    uint32_t m = p->installed_mask & ~p->vipatch_owned;
    int n = 0;
    if (m & PS5PF_FPS_COUNTER)
        out[n++] = PS5P_ITEM_FPS_COUNTER;
    if (m & PS5PF_ALL_WEAPONS)
        out[n++] = PS5P_ITEM_ALL_WEAPONS;
    if (m & (PS5PF_NEVER_DIE_TOG | PS5PF_NEVER_DIE_ARMOR))
        out[n++] = PS5P_ITEM_NEVER_DIE;
    if (m & PS5PF_STORY_CHEATS)
        out[n++] = PS5P_ITEM_STORY_CHEATS;
    if (m & PS5PF_CLOSE_FIX)
        out[n++] = PS5P_ITEM_CLOSE_FIX;
    if (m & (PS5PF_FPS_60 | PS5PF_FPS_40 | PS5PF_FPS_30))
        out[n++] = PS5P_ITEM_FPS_PRESET;
    return n;
}

bool addons_vipatch_item_is_info(const ViPatchAddon *v, ViPatchItemId it)
{
    switch (it) {
    case VIP_ITEM_FPS_INFO:
    case VIP_ITEM_RESOLUTION:
    case VIP_ITEM_PRO_PRESET:
    case VIP_ITEM_WEATHER_FIX:
    case VIP_ITEM_MANDY:
    case VIP_ITEM_SKIP_INTRO:
    case VIP_ITEM_CLOSE_FIX:
    case VIP_ITEM_HIDDEN_SETTINGS:
        return true;
    case VIP_ITEM_ULTRAWIDE:
    case VIP_ITEM_GYRO:
    case VIP_ITEM_NO_VIGNETTE:
    case VIP_ITEM_NO_DARK_EDGES:
    case VIP_ITEM_NO_LENS_FLARE:
    case VIP_ITEM_NO_BLOOM:
    case VIP_ITEM_NO_CAM_SHAKE:
    case VIP_ITEM_GORE_DEAD:
    case VIP_ITEM_UNCENSORED:
        // These are boot settings until the patch supplies a live row.
        return !v || !v->has_owntog;
    default:
        return false;
    }
}

// --- Byte-signature probes (pure: all game memory access goes through `rd`) ---

static bool sig_match(AddonReadFn rd, void *ctx, uint64_t rva, const uint8_t *want, size_t n)
{
    uint8_t cur[16];
    if (n > sizeof(cur))
        return false;
    return rd(ctx, rva, cur, n) && memcmp(cur, want, n) == 0;
}

static bool sig_byte(AddonReadFn rd, void *ctx, uint64_t rva, uint8_t val)
{
    uint8_t b = 0u;
    return rd(ctx, rva, &b, 1) && b == val;
}

static uint32_t sig_u32(AddonReadFn rd, void *ctx, uint64_t rva, uint32_t def)
{
    uint32_t v = 0u;
    return rd(ctx, rva, &v, 4) ? v : def;
}

void addons_probe_vipatch(AddonReadFn rd, void *ctx, uint64_t eboot_base, ViPatchAddon *out)
{
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    out->fov_tp_pct = 100u;
    out->freecam_speed = 5.0f;
    if (!rd)
        return;

    uint32_t inst = 0u, act = 0u;

    // VI-Patch v1.9+ live OWNTOG menu rows in RW BSS
    if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_TITLE_0, 0u) == UINT32_C(0x8B8B0024))
        out->has_owntog = true;
    if (out->has_owntog && sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_TITLE_15, 0u) == UINT32_C(0x24619EA2))
        out->has_owntog_cf = true;
    if (out->has_owntog && sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_TITLE_22, 0u) != 0u)
        out->has_owntog_dism = true;

    // Camera caves (identical sites in the v1.6 payload, v1.9.x and the patch XML)
    if (sig_byte(rd, ctx, VIPATCH_RVA_FIRST_PERSON_SITE, 0xE9u)) { inst |= VIPF_FIRST_PERSON; act |= VIPF_FIRST_PERSON; }
    if (sig_byte(rd, ctx, VIPATCH_RVA_FREECAM_SITE, 0xE9u)) {
        inst |= VIPF_FREECAM;
        out->freecam_on = (sig_u32(rd, ctx, VIPATCH_RVA_FREECAM_STATE, 0u) != 0u);
        float spd = 5.0f;
        if (rd(ctx, VIPATCH_RVA_FREECAM_SPEED, &spd, 4) && spd >= 0.25f && spd <= 128.0f)
            out->freecam_speed = spd;
    }
    if (sig_byte(rd, ctx, VIPATCH_RVA_NO_CLOTHING_SITE, 0xE9u)) { inst |= VIPF_NO_CLOTHING; act |= VIPF_NO_CLOTHING; }
    // The projection hook is shared with Ultrawide, so FOV also needs its own view hook.
    if (sig_byte(rd, ctx, VIPATCH_RVA_FOV_SITE, 0xE9u) && sig_byte(rd, ctx, VIPATCH_RVA_FOV_VIEW_SITE, 0xE9u)) {
        inst |= VIPF_FOV;
        uint32_t tp = sig_u32(rd, ctx, VIPATCH_RVA_FOV_TP, 100u);
        if (tp >= 30u && tp <= 400u) out->fov_tp_pct = tp;
    }
    if (sig_byte(rd, ctx, VIPATCH_RVA_ULTRAWIDE_SITE, 0xE9u)) {
        uint32_t aspect = sig_u32(rd, ctx, VIPATCH_RVA_ULTRAWIDE_ASPECT, 0u);
        if (aspect == VIPATCH_ULTRAWIDE_ASPECT_21)      { inst |= VIPF_ULTRAWIDE; out->ultrawide = 1u; }
        else if (aspect == VIPATCH_ULTRAWIDE_ASPECT_32) { inst |= VIPF_ULTRAWIDE; out->ultrawide = 2u; }
    }
    if (sig_byte(rd, ctx, VIPATCH_RVA_GYRO_SITE, 0xE9u))        { inst |= VIPF_GYRO; act |= VIPF_GYRO; }
    if (sig_byte(rd, ctx, VIPATCH_RVA_MANDY_SITE, 0xE9u))       { inst |= VIPF_MANDY; act |= VIPF_MANDY; }

    // Weather fix 3.3 (cave) or Weather fix Classic (inline)
    if (sig_byte(rd, ctx, VIPATCH_RVA_WEATHER_FIX_SITE, 0xE9u)) { inst |= VIPF_WEATHER_FIX; act |= VIPF_WEATHER_FIX; }
    {
        static const uint8_t wc[4] = { 0x6B, 0xC0, 0x43, 0x66 };
        if (sig_match(rd, ctx, VIPATCH_RVA_WEATHER_CLASSIC_SITE, wc, 4)) {
            inst |= VIPF_WEATHER_FIX | VIPF_WEATHER_CLASSIC;
            act |= VIPF_WEATHER_FIX | VIPF_WEATHER_CLASSIC;
        }
    }

    // Visual patches
    {
        uint8_t vig[2] = {0};
        if (rd(ctx, VIPATCH_RVA_NO_VIGNETTE_1, vig, 2) &&
            (vig[0] == 0xE9u || (vig[0] == 0x0Fu && vig[1] == 0x81u))) {
            inst |= VIPF_NO_VIGNETTE; act |= VIPF_NO_VIGNETTE;
        }
    }
    if (sig_byte(rd, ctx, VIPATCH_RVA_NO_DOF, 0x00u)) { inst |= VIPF_NO_DOF; act |= VIPF_NO_DOF; }
    {
        static const uint8_t lf[4] = { 0x94, 0xAD, 0xE9, 0x17 };
        if (sig_match(rd, ctx, VIPATCH_RVA_NO_LENS_FLARE, lf, 4)) { inst |= VIPF_NO_LENS_FLARE; act |= VIPF_NO_LENS_FLARE; }
    }
    {
        static const uint8_t mb[5] = { 0xC5, 0xF8, 0x57, 0xC0, 0x90 };
        if (sig_match(rd, ctx, VIPATCH_RVA_NO_MOTION_BLUR, mb, 5)) { inst |= VIPF_NO_MOTION_BLUR; act |= VIPF_NO_MOTION_BLUR; }
    }
    {
        static const uint8_t nb[5] = { 0xE8, 0x41, 0x8C, 0x4F, 0x08 };
        if (sig_match(rd, ctx, VIPATCH_RVA_NO_BLOOM, nb, 5)) { inst |= VIPF_NO_BLOOM; act |= VIPF_NO_BLOOM; }
    }
    {
        // The unpatched instruction starts with the same c5 f8 10 05, so the rip displacement
        // (bytes 4..7) is the only part that tells a patched game from a stock one.
        static const uint8_t de[8] = { 0xC5, 0xF8, 0x10, 0x05, 0xE2, 0x76, 0x7C, 0x03 };
        static const uint8_t dh[8] = { 0xC5, 0xF8, 0x10, 0x05, 0xFF, 0x2B, 0x2E, 0x07 };
        if (sig_match(rd, ctx, VIPATCH_RVA_NO_DARK_EDGES, de, 8) ||
            sig_match(rd, ctx, VIPATCH_RVA_NO_DARK_EDGES_HALF, dh, 8)) {
            inst |= VIPF_NO_DARK_EDGES; act |= VIPF_NO_DARK_EDGES;
        }
    }
    {
        static const uint8_t cs[4] = { 0xC3, 0x90, 0x90, 0x90 };
        if (sig_match(rd, ctx, VIPATCH_RVA_NO_CAM_SHAKE, cs, 4)) { inst |= VIPF_NO_CAM_SHAKE; act |= VIPF_NO_CAM_SHAKE; }
    }
    {
        static const uint8_t gd[4] = { 0xFF, 0xFF, 0xFF, 0x7F };
        if (sig_match(rd, ctx, VIPATCH_RVA_GORE_DEAD_BODIES, gd, 4)) { inst |= VIPF_GORE_DEAD; act |= VIPF_GORE_DEAD; }
    }
    {
        static const uint8_t un[4] = { 0x40, 0x0F, 0xB6, 0xCF };
        if (sig_match(rd, ctx, VIPATCH_RVA_UNCENSORED, un, 4)) { inst |= VIPF_UNCENSORED; act |= VIPF_UNCENSORED; }
    }
    {
        static const uint8_t si[4] = { 0xC7, 0x47, 0x08, 0x01 };
        if (sig_match(rd, ctx, VIPATCH_RVA_SKIP_INTRO, si, 4)) { inst |= VIPF_SKIP_INTRO; act |= VIPF_SKIP_INTRO; }
    }
    if (sig_byte(rd, ctx, VIPATCH_RVA_CLOSE_FIX, 0x01u))         { inst |= VIPF_CLOSE_FIX; act |= VIPF_CLOSE_FIX; }
    if (sig_byte(rd, ctx, VIPATCH_RVA_HIDDEN_SETTINGS, 0xE9u))   { inst |= VIPF_HIDDEN_SETTINGS; act |= VIPF_HIDDEN_SETTINGS; }

    // Render presets (boot-time only)
    {
        uint8_t fps[2] = {0};
        if (rd(ctx, VIPATCH_RVA_FPS_SETTER, fps, 2) && fps[0] == 0xB8u) {
            if (fps[1] == 0x3Cu) inst |= VIPF_60FPS;
            else if (fps[1] == 0x28u) inst |= VIPF_40FPS;
        }
    }
    {
        static const uint8_t mov[6] = { 0xC7, 0x87, 0x90, 0x00, 0x00, 0x00 };
        static const uint8_t half[4] = { 0x00, 0x00, 0x00, 0x3F };  // 0.5f of 4K = 1080p
        static const uint8_t third[4] = { 0xAB, 0xAA, 0xAA, 0x3E }; // 0.3333f of 4K = 720p
        if (sig_match(rd, ctx, VIPATCH_RVA_RES_SCALE, mov, 6)) {
            if (sig_match(rd, ctx, VIPATCH_RVA_RES_SCALE + 6u, half, 4))       inst |= VIPF_1080P;
            else if (sig_match(rd, ctx, VIPATCH_RVA_RES_SCALE + 6u, third, 4)) inst |= VIPF_720P;
        }
    }
    {
        static const uint8_t pro[4] = { 0xC0, 0x5B, 0xC2, 0x08 };
        static const uint8_t taa[4] = { 0x8C, 0x37, 0xBA, 0x09 };
        if (sig_match(rd, ctx, VIPATCH_RVA_PRO_PRESET, pro, 4))
            inst |= sig_match(rd, ctx, VIPATCH_RVA_PRO_PRESET_TAA, taa, 4) ? VIPF_PRO_TAA : VIPF_PRO_PSSR;
    }
    {
        uint64_t hz = 0u;
        if (rd(ctx, VIPATCH_RVA_120HZ_GOT, &hz, 8) && hz == eboot_base + VIPATCH_RVA_120HZ_CAVE)
            inst |= VIPF_120HZ;
    }

    if (out->has_owntog) {
        inst |= VIPF_HIDDEN_SETTINGS; // the live rows only exist inside the unlocked settings page
        // Installed signatures can remain after the live setting is turned off.
        act &= ~(VIPF_NO_VIGNETTE | VIPF_NO_DARK_EDGES | VIPF_NO_DOF | VIPF_NO_LENS_FLARE |
                 VIPF_NO_MOTION_BLUR | VIPF_NO_BLOOM | VIPF_NO_CAM_SHAKE | VIPF_GYRO |
                 VIPF_GORE_DEAD | VIPF_UNCENSORED);
        act |= VIPF_HIDDEN_SETTINGS;
        if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_NO_VIG, 0u) & 0xFFu)    act |= VIPF_NO_VIGNETTE;
        if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_NO_DARK, 0u) & 0xFFu)   act |= VIPF_NO_DARK_EDGES;
        if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_NO_DOF, 0u) & 0xFFu)    act |= VIPF_NO_DOF;
        if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_NO_FLARE, 0u) & 0xFFu)  act |= VIPF_NO_LENS_FLARE;
        if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_NO_MB, 0u) & 0xFFu)     act |= VIPF_NO_MOTION_BLUR;
        if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_NO_BLOOM, 0u) & 0xFFu)  act |= VIPF_NO_BLOOM;
        if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_NO_SHAKE, 0u) & 0xFFu)  act |= VIPF_NO_CAM_SHAKE;
        if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_GYRO, 0u) & 0xFFu)      act |= VIPF_GYRO;
        if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_GORE_DEAD, 0u) & 0xFFu) act |= VIPF_GORE_DEAD;
        if (sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_UNCENS, 0u) & 0xFFu)    act |= VIPF_UNCENSORED;
        out->ultrawide = sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_ULTRAWIDE, 0u);
        if (out->ultrawide > 2u) out->ultrawide = 0u;
        out->fov_fp_row = sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_FP_FOV, 0u);
        if (out->fov_fp_row > 74u) out->fov_fp_row = 0u;
        if (out->has_owntog_dism) {
            out->dismember_pct = sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_DISMEMBER, 0u);
            if (out->dismember_pct > 100u) out->dismember_pct = 100u;
        }
        if (out->has_owntog_cf) {
            out->cf_preset = sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_CF_PRESET, 0u);
            if (out->cf_preset >= VIPATCH_CF_COUNT) out->cf_preset = 0u;
            out->cf_strength = sig_u32(rd, ctx, VIPATCH_RVA_OWNTOG_VAL_CF_STR, 0u);
            if (out->cf_strength > 10u) out->cf_strength = 10u;
        }
    }

    out->installed_mask = inst;
    out->active_mask = act;
    out->detected = (out->has_owntog || (inst & ~VIPF_SHARED_SIG_MASK) != 0u);
}

void addons_probe_ps5patches(AddonReadFn rd, void *ctx, const ViPatchAddon *vip, Ps5PatchesAddon *out)
{
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    if (!rd)
        return;
    uint32_t inst = 0u;

    {
        static const uint8_t fps_jmp[5] = { 0xE9, 0x4E, 0xFE, 0xFF, 0xFF };
        if (sig_match(rd, ctx, PS5PATCH_RVA_FPS_HOOK, fps_jmp, 5)) {
            inst |= PS5PF_FPS_COUNTER;
            uint8_t fl = 0u;
            if (rd(ctx, PS5PATCH_RVA_FPS_FLAGS, &fl, 1))
                out->fps_counter_visible = ((fl & PS5PATCH_FPS_FLAG_HIDDEN) == 0u);
        }
    }
    {
        static const uint8_t aw[5] = { 0xE8, 0x7C, 0x46, 0x26, 0x01 };
        if (sig_match(rd, ctx, PS5PATCH_RVA_ALL_WEAPONS_SITE, aw, 5))
            inst |= PS5PF_ALL_WEAPONS;
    }
    {
        static const uint8_t nd[6] = { 0x0F, 0x84, 0x39, 0x01, 0x00, 0x00 };
        if (sig_match(rd, ctx, PS5PATCH_RVA_NEVER_DIE_SITE, nd, 6)) {
            static const uint8_t nda[5] = { 0x4D, 0x85, 0xC9, 0x74, 0x36 };
            if (sig_match(rd, ctx, PS5PATCH_RVA_NEVER_DIE_ARMOR, nda, 5))
                inst |= PS5PF_NEVER_DIE_ARMOR;
            else
                inst |= PS5PF_NEVER_DIE_TOG;
        }
    }
    {
        static const uint8_t sc[7] = { 0x48, 0x8B, 0x03, 0x8B, 0x38, 0x31, 0xC0 };
        if (sig_match(rd, ctx, PS5PATCH_RVA_STORY_CHEATS_SITE, sc, 7) ||
            sig_byte(rd, ctx, PS5PATCH_RVA_STORY_CHEATS, 0x00u))
            inst |= PS5PF_STORY_CHEATS;
    }
    if (sig_byte(rd, ctx, PS5PATCH_RVA_CLOSE_FIX, 0x01u))
        inst |= PS5PF_CLOSE_FIX;
    {
        uint8_t fps[2] = {0};
        if (rd(ctx, VIPATCH_RVA_FPS_SETTER, fps, 2) && fps[0] == 0xB8u) {
            if (fps[1] == 0x3Cu) inst |= PS5PF_FPS_60;
            else if (fps[1] == 0x28u) inst |= PS5PF_FPS_40;
            else if (fps[1] == 0x1Eu) inst |= PS5PF_FPS_30;
        }
    }

    out->installed_mask = inst;
    // VI-Patch writes the frame-rate setter and the Close game fix with the same bytes. When
    // VI-Patch is present those rows live on its pages, so they must not conjure up this suite.
    if (vip && vip->detected)
        out->vipatch_owned = inst & PS5PF_SHARED_SIG_MASK;
    out->detected = ((inst & ~out->vipatch_owned) != 0u);
}
