#ifndef ADDONS_H
#define ADDONS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Built-in gameplay features with optional standalone providers and patch detection.
//   1. gta6-flying-cars            -> optional loopback HTTP 127.0.0.1:9136
//   2. gta6-physique               -> optional loopback HTTP 127.0.0.1:9138
//   3. ZiZc3/VI-Patch              -> eboot.bin & RW BSS signature/row detection
//   4. Eizovoid/gta-vi-ps5-patches -> eboot.bin & RW state signature detection

#define FLYING_CARS_HTTP_PORT 9136
#define PHYSIQUE_HTTP_PORT    9138

// --- 1. Flying Cars ---
enum { FLY_PRESET_COUNT = 4 };

typedef struct {
    const char *name;
    const char *badge;
    float lift;
    float thrust;
    float drag;
} FlyingCarsPreset;

typedef struct {
    bool detected;
    bool builtin;
    bool attached;
    bool in_gameplay;
    bool in_vehicle;
    bool enabled;
    bool on_wheels;
    bool cruise_active;
    bool soft_landing;
    bool npc_float;
    uint32_t npc_floating_count;
    float speed_mps;
    float altitude_m;
    float lift;
    float thrust;
    float drag;
    char phase[16];
} FlyingCarsAddon;

// --- 2. VI-Patch Optional Add-On ---
#define VIPF_FIRST_PERSON    UINT32_C(1u << 0)
#define VIPF_FREECAM         UINT32_C(1u << 1)
#define VIPF_NO_CLOTHING     UINT32_C(1u << 2)
#define VIPF_FOV             UINT32_C(1u << 3)
#define VIPF_GYRO            UINT32_C(1u << 4)
#define VIPF_NO_VIGNETTE     UINT32_C(1u << 5)
#define VIPF_NO_DARK_EDGES   UINT32_C(1u << 6)
#define VIPF_NO_DOF          UINT32_C(1u << 7)
#define VIPF_NO_LENS_FLARE   UINT32_C(1u << 8)
#define VIPF_NO_MOTION_BLUR  UINT32_C(1u << 9)
#define VIPF_NO_BLOOM        UINT32_C(1u << 10)
#define VIPF_NO_CAM_SHAKE    UINT32_C(1u << 11)
#define VIPF_GORE_DEAD       UINT32_C(1u << 12)
#define VIPF_WEATHER_FIX     UINT32_C(1u << 13)
#define VIPF_120HZ           UINT32_C(1u << 14)
#define VIPF_60FPS           UINT32_C(1u << 15)
#define VIPF_40FPS           UINT32_C(1u << 16)
#define VIPF_1080P           UINT32_C(1u << 17)
#define VIPF_720P            UINT32_C(1u << 18)
#define VIPF_UNCENSORED      UINT32_C(1u << 19)
#define VIPF_SKIP_INTRO      UINT32_C(1u << 20)
#define VIPF_MANDY           UINT32_C(1u << 21)
#define VIPF_CLOSE_FIX       UINT32_C(1u << 22)
#define VIPF_PRO_PSSR        UINT32_C(1u << 23)
#define VIPF_PRO_TAA         UINT32_C(1u << 24)
#define VIPF_ULTRAWIDE       UINT32_C(1u << 25)
#define VIPF_WEATHER_CLASSIC UINT32_C(1u << 26)
#define VIPF_HIDDEN_SETTINGS UINT32_C(1u << 27)
#define VIPF_ALL             UINT32_C(0x0FFFFFFF)

// Byte signatures that EizoVoid/HSgod patch XMLs write identically (frame-rate setter and the
// Close game fix, which VI-Patch credits to EizoVoid). They never prove VI-Patch on their own.
#define VIPF_SHARED_SIG_MASK (VIPF_60FPS | VIPF_40FPS | VIPF_CLOSE_FIX)

enum { VIPATCH_CF_COUNT = 12 };

typedef struct {
    bool detected;
    bool has_owntog;       // VI-Patch v1.9+ live OWNTOG rows available in RW BSS
    bool has_owntog_cf;    // VI-Patch v1.9+ 12-preset Color Filter rows available
    bool has_owntog_dism;  // VI-Patch v1.9.4+ Dismemberment % slider available
    uint32_t installed_mask;
    uint32_t active_mask;  // current On/Off state for toggleable visual/misc patches
    uint32_t fov_tp_pct;   // 30..400 (default 100)
    uint32_t fov_fp_row;   // 0=Off, 1..74 -> 30+5*v %
    uint32_t ultrawide;    // 0=Off, 1=21:9, 2=32:9 (live OWNTOG row on v1.9+, decoded from the cave on v1.6)
    uint32_t dismember_pct;// 0..100
    uint32_t cf_preset;    // 0..11
    uint32_t cf_strength;  // 0..10 (0=Auto)
    bool freecam_on;
    float freecam_speed;   // 0.25..128.0 m/s
} ViPatchAddon;

// --- 3. EizoVoid GTA VI PS5 Patches Optional Add-On ---
#define PS5PF_FPS_COUNTER     UINT32_C(1u << 0)
#define PS5PF_ALL_WEAPONS     UINT32_C(1u << 1)
#define PS5PF_NEVER_DIE_TOG   UINT32_C(1u << 2)
#define PS5PF_NEVER_DIE_ARMOR UINT32_C(1u << 3)
#define PS5PF_STORY_CHEATS    UINT32_C(1u << 4)
#define PS5PF_CLOSE_FIX       UINT32_C(1u << 5)
#define PS5PF_FPS_60          UINT32_C(1u << 6)
#define PS5PF_FPS_40          UINT32_C(1u << 7)
#define PS5PF_FPS_30          UINT32_C(1u << 8)
#define PS5PF_ALL             UINT32_C(0x000001FF)

// Signatures VI-Patch writes with identical bytes (see VIPF_SHARED_SIG_MASK).
#define PS5PF_SHARED_SIG_MASK (PS5PF_CLOSE_FIX | PS5PF_FPS_60 | PS5PF_FPS_40)

typedef struct {
    bool detected;            // at least one row is left for the "GTA VI Patches" page
    uint32_t installed_mask;  // every matching byte signature, shared ones included
    uint32_t vipatch_owned;   // shared signatures already listed on the VI-Patch pages
    bool fps_counter_visible;
} Ps5PatchesAddon;

// --- 1b. Physique / Body Shape ---
enum {
    PHYS_FAT_TIER_COUNT    = 7, // Stock, Lean, Soft, Chubby, Heavy, Plus Max, Ultra
    PHYS_MUSCLE_TIER_COUNT = 5, // Stock, Athletic, Bodybuilder, Hulk, Max
    PHYS_ZONE_COUNT        = 6, // Chest, Belly, Hips & Butt, Legs, Arms, Back & Neck
    PHYS_SLIDER_COUNT      = 36
};

typedef struct {
    uint8_t idx;        // 0..35
    uint8_t zone;       // 0..5
    bool is_signed;     // true: [-5.0, +5.0], false: [0.0, 5.0]
    const char *key;    // "belly_fat", "hip_width", "chest_muscle", ...
    const char *label;  // "Belly Fat", "Hip Width", "Chest Muscle", ...
} PhysiqueSlider;

typedef struct {
    bool detected;
    bool builtin;
    bool attached;
    bool heap_scanned;
    uint32_t verified_clusters;
    uint32_t float_slots;
    uint32_t modified_entries;
    char preset_mode[16];  // "stock", "buff", "custom"
    char muscle_tier[20];  // "stock", "athletic", "bodybuilder", "hulk", "max", "custom"
    char fat_tier[20];     // "stock", "lean", "soft", "chubby", "heavy", "plus", "ultra", "custom"
    bool body_set[PHYS_SLIDER_COUNT];
    float body_cur[PHYS_SLIDER_COUNT];
} PhysiqueAddon;

// Combined optional add-on snapshot passed into PhoneApp.
typedef struct {
    FlyingCarsAddon fly;
    PhysiqueAddon phys;
    ViPatchAddon vip;
    Ps5PatchesAddon ps5p;
} AddonState;

// Dynamic menu row identifiers for optional add-on pages
typedef enum {
    ADDON_HUB_FLYING_CARS = 1,
    ADDON_HUB_PHYSIQUE,
    ADDON_HUB_VIPATCH,
    ADDON_HUB_PS5_PATCHES
} AddonHubItem;

typedef enum {
    VIP_SUB_CAMERA = 1,
    VIP_SUB_VISUALS,
    VIP_SUB_GORE_WORLD,
    VIP_SUB_COLOR_FILTER
} ViPatchSubmenu;

typedef enum {
    VIP_ITEM_NONE = 0,
    VIP_ITEM_FIRST_PERSON,
    VIP_ITEM_FREECAM_TOG,
    VIP_ITEM_FREECAM_SPEED,
    VIP_ITEM_NO_CLOTHING,
    VIP_ITEM_FOV_TP,
    VIP_ITEM_FOV_FP,
    VIP_ITEM_GYRO,
    VIP_ITEM_NO_VIGNETTE,
    VIP_ITEM_NO_DARK_EDGES,
    VIP_ITEM_NO_DOF,
    VIP_ITEM_NO_LENS_FLARE,
    VIP_ITEM_NO_MOTION_BLUR,
    VIP_ITEM_NO_BLOOM,
    VIP_ITEM_NO_CAM_SHAKE,
    VIP_ITEM_ULTRAWIDE,
    VIP_ITEM_FPS_INFO,
    VIP_ITEM_GORE_DEAD,
    VIP_ITEM_DISMEMBER,
    VIP_ITEM_UNCENSORED,
    VIP_ITEM_WEATHER_FIX,
    VIP_ITEM_CF_PRESET,
    VIP_ITEM_CF_STRENGTH,
    VIP_ITEM_RESOLUTION,
    VIP_ITEM_PRO_PRESET,
    VIP_ITEM_MANDY,
    VIP_ITEM_SKIP_INTRO,
    VIP_ITEM_CLOSE_FIX,
    VIP_ITEM_HIDDEN_SETTINGS
} ViPatchItemId;

typedef enum {
    PS5P_ITEM_NONE = 0,
    PS5P_ITEM_FPS_COUNTER,
    PS5P_ITEM_ALL_WEAPONS,
    PS5P_ITEM_NEVER_DIE,
    PS5P_ITEM_STORY_CHEATS,
    PS5P_ITEM_CLOSE_FIX,
    PS5P_ITEM_FPS_PRESET
} Ps5PatchItemId;

void addons_init(AddonState *a);
size_t addons_status_json(const AddonState *a, char *out, size_t cap);
bool addons_any_detected(const AddonState *a);
// Keep the last good menu through two missed status polls.
bool addons_poll_expired(unsigned *misses, bool success);

// Pure JSON parser for GET http://127.0.0.1:9136/status from gta6-flying-cars.elf
bool addons_parse_flying_cars_json(const char *json, FlyingCarsAddon *out);
const FlyingCarsPreset *addons_flying_preset(int idx);

// Pure JSON parser & tables for GET http://127.0.0.1:9138/status from gta6-physique.elf
bool addons_physique_write_ok(const char *json);
bool addons_parse_physique_json(const char *json, PhysiqueAddon *out);
const char *addons_phys_fat_tier_key(int idx);
const char *addons_phys_fat_tier_label(int idx);
const char *addons_phys_muscle_tier_key(int idx);
const char *addons_phys_muscle_tier_label(int idx);
const char *addons_phys_zone_label(int zone);
int addons_phys_zone_count(int zone);
const PhysiqueSlider *addons_phys_zone_slider(int zone, int row);
const PhysiqueSlider *addons_phys_slider_by_idx(int idx);

const char *addons_vipatch_cf_name(uint32_t preset);

// Dynamic row lists (only include installed / detected add-ons & features)
int addons_hub_list(const AddonState *a, AddonHubItem out[4]);
int addons_vipatch_submenus(const ViPatchAddon *v, ViPatchSubmenu out[4]);
int addons_vipatch_items(const ViPatchAddon *v, ViPatchSubmenu sub, ViPatchItemId out[16]);
int addons_ps5patches_items(const Ps5PatchesAddon *p, Ps5PatchItemId out[8]);

// True for rows that only report a boot-time patch (nothing to toggle live): Cross does nothing.
bool addons_vipatch_item_is_info(const ViPatchAddon *v, ViPatchItemId it);

// Byte-signature probes over the game image. `rd` reads `len` bytes at an eboot RVA and returns
// false when the range is unreadable; the probes are pure so host tests can feed them a fake image.
typedef bool (*AddonReadFn)(void *ctx, uint64_t rva, void *dst, size_t len);
void addons_probe_vipatch(AddonReadFn rd, void *ctx, uint64_t eboot_base, ViPatchAddon *out);
// Pass the VI-Patch probe result (or NULL) so shared signatures are listed under one suite only.
void addons_probe_ps5patches(AddonReadFn rd, void *ctx, const ViPatchAddon *vip, Ps5PatchesAddon *out);

#endif
