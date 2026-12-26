#include "physique_probe.h"

#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Little-endian helpers and pointer checks
// ---------------------------------------------------------------------------
static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const uint8_t *p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

bool phys_valid_ptr(uint64_t p)
{
    return p >= UINT64_C(0x100000) && p < UINT64_C(0x0000800000000000) && (p & 3u) == 0;
}

bool phys_valid_range(uint64_t addr, uint64_t len)
{
    return len > 0 && addr >= UINT64_C(0x10000) && addr < UINT64_C(0x0000800000000000) &&
           len <= UINT64_C(0x0000800000000000) - addr;
}

float phys_bits_to_float(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

uint32_t phys_float_to_bits(float f)
{
    uint32_t bits;
    memcpy(&bits, &f, sizeof(bits));
    return bits;
}

bool phys_float_finite(float f)
{
    return (phys_float_to_bits(f) & UINT32_C(0x7f800000)) != UINT32_C(0x7f800000);
}

static bool mem_rd32(const PhysMem *mem, uint64_t addr, uint32_t *out)
{
    uint8_t b[4];
    if (!phys_valid_range(addr, 4) || !mem->read(mem->ctx, addr, b, sizeof(b)))
        return false;
    *out = rd32(b);
    return true;
}

// Returns false only when the write call itself failed (nothing written).
// *verified tells whether a read-back saw the new value.
static bool mem_wr32(const PhysMem *mem, uint64_t addr, uint32_t v, bool *verified)
{
    uint8_t b[4];
    uint32_t back = 0;
    wr32(b, v);
    *verified = false;
    if (!mem->write(mem->ctx, addr, b, sizeof(b)))
        return false;
    *verified = mem_rd32(mem, addr, &back) && back == v;
    return true;
}

// ---------------------------------------------------------------------------
// Hash table
// ---------------------------------------------------------------------------
uint32_t phys_joaat(const char *s)
{
    uint32_t h = 0;
    for (; s && *s; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c + ('a' - 'A'));
        h += c;
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

// The 14 muscle controls. `input` is the rig input each control drives
// (documented by holdmysocks/SixNG); `ctrl` is the control id, joaat(name).
static const struct {
    const char *name;
    uint32_t input;
    uint32_t ctrl;
    uint8_t body_idx;
} kMuscles[PHYS_MUSCLE_COUNT] = {
    {"gcmuscleback",     UINT32_C(0x083e8443), UINT32_C(0x9ce13ca4), PHYS_B_BACK_MUSCLE},
    {"gcmusclebelly",    UINT32_C(0x860a629a), UINT32_C(0x9e38a73e), PHYS_B_BELLY_MUSCLE},
    {"gcmusclebutt",     UINT32_C(0x2267feeb), UINT32_C(0x1342f586), PHYS_B_BUTT_MUSCLE},
    {"gcmusclecalf",     UINT32_C(0x798aa11f), UINT32_C(0x38e83680), PHYS_B_CALF_MUSCLE},
    {"gcmusclechest",    UINT32_C(0xf8ca1901), UINT32_C(0xacc9e540), PHYS_B_CHEST_MUSCLE},
    {"gcmuscleforearm",  UINT32_C(0x33c4e1ea), UINT32_C(0x10e5dba7), PHYS_B_FOREARM_MUSCLE},
    {"gcmusclehip",      UINT32_C(0xfc1aaed3), UINT32_C(0x2bae83f2), PHYS_B_HIP_MUSCLE},
    {"gcmusclemuffin",   UINT32_C(0x3f088cd7), UINT32_C(0x020fbae0), PHYS_B_LOVE_HANDLES_MUSCLE},
    {"gcmuscleneck",     UINT32_C(0x97d111cf), UINT32_C(0xaf123d68), PHYS_B_NECK_MUSCLE},
    {"gcmuscleshoulder", UINT32_C(0xab82da7b), UINT32_C(0xf4992b1f), PHYS_B_SHOULDER_MUSCLE},
    {"gcmusclethigh",    UINT32_C(0x9e37dc2e), UINT32_C(0x5e046bf7), PHYS_B_THIGH_MUSCLE},
    {"gcmuscleupperarm", UINT32_C(0x37657a6b), UINT32_C(0x7f76781d), PHYS_B_UPPER_ARM_MUSCLE},
    {"gcmusclebiceps",   UINT32_C(0xc0fd5915), UINT32_C(0xc88f0058), PHYS_B_BICEPS},
    {"gcmuscletriceps",  UINT32_C(0xa981e727), UINT32_C(0x0c638d39), PHYS_B_TRICEPS},
};

// All 36 RAGE 9 ped body controls (14 muscle, 12 fat, 10 shape), with their
// positive ("more") and opposing ("less") rig-input hashes (cross-referenced
// from MIT-licensed ACDevkit/Kerosene src/bodyshape.cpp and holdmysocks/SixNG).
static const PhysBodyControl kBodyControls[PHYS_BODY_COUNT] = {
    // Chest (8)
    {"chest_fat",           "Chest Fat",           PHYS_BGROUP_CHEST, PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0xFBC18785), UINT32_C(0x47164EB7)},
    {"chest_muscle",        "Chest Muscle",        PHYS_BGROUP_CHEST, PHYS_BCAT_MUSCLE, PHYS_M_CHEST,    UINT32_C(0xF8CA1901), 0u},
    {"breast_size",         "Breast Size",         PHYS_BGROUP_CHEST, PHYS_BCAT_SHAPE,  PHYS_NO_MUSCLE,  UINT32_C(0x377B0101), UINT32_C(0x48F90678)},
    {"breast_height",       "Breast Height",       PHYS_BGROUP_CHEST, PHYS_BCAT_SHAPE,  PHYS_NO_MUSCLE,  UINT32_C(0xF9BC636E), UINT32_C(0x12B6DD5F)},
    {"breast_spacing",      "Breast Spacing",      PHYS_BGROUP_CHEST, PHYS_BCAT_SHAPE,  PHYS_NO_MUSCLE,  UINT32_C(0xB3E7142F), UINT32_C(0x36C800C8)},
    {"breast_round",        "Breast Roundness",    PHYS_BGROUP_CHEST, PHYS_BCAT_SHAPE,  PHYS_NO_MUSCLE,  UINT32_C(0x8A7D0C78), UINT32_C(0xB2EFCB7F)},
    {"cleavage",            "Cleavage",            PHYS_BGROUP_CHEST, PHYS_BCAT_SHAPE,  PHYS_NO_MUSCLE,  UINT32_C(0xF9DC7B4C), UINT32_C(0xC7717EDF)},
    {"chest_height",        "Chest Height",        PHYS_BGROUP_CHEST, PHYS_BCAT_SHAPE,  PHYS_NO_MUSCLE,  UINT32_C(0xA064C82B), UINT32_C(0x9B89A2B0)},
    // Belly (5)
    {"belly_fat",           "Belly Fat",           PHYS_BGROUP_BELLY, PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0xEFC858C0), UINT32_C(0x74A5940E)},
    {"belly_muscle",        "Belly Muscle",        PHYS_BGROUP_BELLY, PHYS_BCAT_MUSCLE, PHYS_M_BELLY,    UINT32_C(0x860A629A), 0u},
    {"belly_round",         "Belly Roundness",     PHYS_BGROUP_BELLY, PHYS_BCAT_SHAPE,  PHYS_NO_MUSCLE,  UINT32_C(0xA1AEDE2A), 0u},
    {"love_handles",        "Love Handles",        PHYS_BGROUP_BELLY, PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0xB0C81E7F), UINT32_C(0x9FFEC641)},
    {"love_handles_muscle", "Love Handles Muscle", PHYS_BGROUP_BELLY, PHYS_BCAT_MUSCLE, PHYS_M_MUFFIN,   UINT32_C(0x3F088CD7), 0u},
    // Hips & Butt (7)
    {"hip_fat",             "Hip Fat",             PHYS_BGROUP_HIPS,  PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0x0978BF99), UINT32_C(0x596B89F1)},
    {"hip_muscle",          "Hip Muscle",          PHYS_BGROUP_HIPS,  PHYS_BCAT_MUSCLE, PHYS_M_HIP,      UINT32_C(0xFC1AAED3), 0u},
    {"hip_width",           "Hip Width",           PHYS_BGROUP_HIPS,  PHYS_BCAT_SHAPE,  PHYS_NO_MUSCLE,  UINT32_C(0x6C83D62B), 0u},
    {"hip_height",          "Hip Height",          PHYS_BGROUP_HIPS,  PHYS_BCAT_SHAPE,  PHYS_NO_MUSCLE,  UINT32_C(0xA64A2B22), UINT32_C(0xEE16A69C)},
    {"butt_fat",            "Butt Fat",            PHYS_BGROUP_HIPS,  PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0xB65F7951), UINT32_C(0x1D70BFC2)},
    {"butt_muscle",         "Butt Muscle",         PHYS_BGROUP_HIPS,  PHYS_BCAT_MUSCLE, PHYS_M_BUTT,     UINT32_C(0x2267FEEB), 0u},
    {"butt_size",           "Butt Size",           PHYS_BGROUP_HIPS,  PHYS_BCAT_SHAPE,  PHYS_NO_MUSCLE,  UINT32_C(0x5A502AE2), 0u},
    // Legs (4)
    {"thigh_fat",           "Thigh Fat",           PHYS_BGROUP_LEGS,  PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0x525A6395), UINT32_C(0x7636CA63)},
    {"thigh_muscle",        "Thigh Muscle",        PHYS_BGROUP_LEGS,  PHYS_BCAT_MUSCLE, PHYS_M_THIGH,    UINT32_C(0x9E37DC2E), 0u},
    {"calf_fat",            "Calf Fat",            PHYS_BGROUP_LEGS,  PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0x4C92B04A), UINT32_C(0xB3925C52)},
    {"calf_muscle",         "Calf Muscle",         PHYS_BGROUP_LEGS,  PHYS_BCAT_MUSCLE, PHYS_M_CALF,     UINT32_C(0x798AA11F), 0u},
    // Arms (8)
    {"shoulder_fat",        "Shoulder Fat",        PHYS_BGROUP_ARMS,  PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0x6D8264CA), UINT32_C(0xFB039566)},
    {"shoulder_muscle",     "Shoulder Muscle",     PHYS_BGROUP_ARMS,  PHYS_BCAT_MUSCLE, PHYS_M_SHOULDER, UINT32_C(0xAB82DA7B), 0u},
    {"upper_arm_fat",       "Upper Arm Fat",       PHYS_BGROUP_ARMS,  PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0xC8A41369), UINT32_C(0x5A7029E5)},
    {"upper_arm_muscle",    "Upper Arm Muscle",    PHYS_BGROUP_ARMS,  PHYS_BCAT_MUSCLE, PHYS_M_UPPERARM, UINT32_C(0x37657A6B), 0u},
    {"biceps",              "Biceps",              PHYS_BGROUP_ARMS,  PHYS_BCAT_MUSCLE, PHYS_M_BICEPS,   UINT32_C(0xC0FD5915), 0u},
    {"triceps",             "Triceps",             PHYS_BGROUP_ARMS,  PHYS_BCAT_MUSCLE, PHYS_M_TRICEPS,  UINT32_C(0xA981E727), 0u},
    {"forearm_fat",         "Forearm Fat",         PHYS_BGROUP_ARMS,  PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0x7E5F130B), UINT32_C(0x49C5AC98)},
    {"forearm_muscle",      "Forearm Muscle",      PHYS_BGROUP_ARMS,  PHYS_BCAT_MUSCLE, PHYS_M_FOREARM,  UINT32_C(0x33C4E1EA), 0u},
    // Back & Neck (4)
    {"back_fat",            "Back Fat",            PHYS_BGROUP_BACK,  PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0x722B3991), UINT32_C(0xE79422CF)},
    {"back_muscle",         "Back Muscle",         PHYS_BGROUP_BACK,  PHYS_BCAT_MUSCLE, PHYS_M_BACK,     UINT32_C(0x083E8443), 0u},
    {"neck_fat",            "Neck Fat",            PHYS_BGROUP_BACK,  PHYS_BCAT_FAT,    PHYS_NO_MUSCLE,  UINT32_C(0x334633C1), UINT32_C(0xEFC4DBFF)},
    {"neck_muscle",         "Neck Muscle",         PHYS_BGROUP_BACK,  PHYS_BCAT_MUSCLE, PHYS_M_NECK,     UINT32_C(0x97D111CF), 0u},
};

static const char *const kGroupNames[PHYS_BGROUP_COUNT] = {
    "chest", "belly", "hips", "legs", "arms", "back"
};
static const char *const kGroupLabels[PHYS_BGROUP_COUNT] = {
    "Chest", "Belly", "Hips & Butt", "Legs", "Arms", "Back & Neck"
};
static const char *const kCatNames[3] = {
    "shape", "fat", "muscle"
};

// 14 muscle inputs + 14 muscle control_ids + 22 fat/shape more inputs +
// 19 fat/shape less inputs + 3 gcheadscale + 5 Jason presets = 77.
#define DEF_COUNT (PHYS_MUSCLE_COUNT * 2u + (PHYS_BODY_COUNT - PHYS_MUSCLE_COUNT) + 19u + 3u + 5u)
_Static_assert(DEF_COUNT <= PHYS_HASH_DEF_MAX, "PHYS_HASH_DEF_MAX too small for DEF_COUNT");

static PhysHashDef g_defs[DEF_COUNT];
static bool g_defs_ready = false;

static void build_defs(void)
{
    size_t n = 0;
    for (unsigned i = 0; i < PHYS_MUSCLE_COUNT; ++i)
        g_defs[n++] = (PhysHashDef){kMuscles[i].input, PHYS_KIND_MUSCLE_INPUT, (uint8_t)i,
                                    kMuscles[i].body_idx, 0u, kMuscles[i].name, "rig_input"};
    for (unsigned i = 0; i < PHYS_MUSCLE_COUNT; ++i)
        g_defs[n++] = (PhysHashDef){kMuscles[i].ctrl, PHYS_KIND_MUSCLE_CTRL, (uint8_t)i,
                                    kMuscles[i].body_idx, 0u, kMuscles[i].name, "control_id"};
    for (unsigned c = 0; c < PHYS_BODY_COUNT; ++c) {
        if (kBodyControls[c].cat == PHYS_BCAT_MUSCLE)
            continue;
        g_defs[n++] = (PhysHashDef){kBodyControls[c].more_hash, PHYS_KIND_BODY_INPUT,
                                    PHYS_NO_MUSCLE, (uint8_t)c, 0u,
                                    kBodyControls[c].key, "rig_input"};
        if (kBodyControls[c].less_hash != 0u)
            g_defs[n++] = (PhysHashDef){kBodyControls[c].less_hash, PHYS_KIND_BODY_INPUT,
                                        PHYS_NO_MUSCLE, (uint8_t)c, 1u,
                                        kBodyControls[c].key, "rig_input_neg"};
    }
    g_defs[n++] = (PhysHashDef){UINT32_C(0xe7b0939b), PHYS_KIND_HEADSCALE, PHYS_NO_MUSCLE,
                                PHYS_NO_BODY, 0u, "gcheadscale", "control_id"};
    g_defs[n++] = (PhysHashDef){UINT32_C(0x9c978205), PHYS_KIND_HEADSCALE, PHYS_NO_MUSCLE,
                                PHYS_NO_BODY, 0u, "gcheadscale", "rig_input"};
    g_defs[n++] = (PhysHashDef){UINT32_C(0x5ebebbe7), PHYS_KIND_HEADSCALE, PHYS_NO_MUSCLE,
                                PHYS_NO_BODY, 1u, "gcheadscale", "rig_input_neg"};
    g_defs[n++] = (PhysHashDef){PHYS_PRESET_JASON_STOCK, PHYS_KIND_PRESET, PHYS_NO_MUSCLE,
                                PHYS_NO_BODY, 0u, "jason_stock", "preset"};
    g_defs[n++] = (PhysHashDef){PHYS_PRESET_JASON_BUFF, PHYS_KIND_PRESET, PHYS_NO_MUSCLE,
                                PHYS_NO_BODY, 0u, "jason_buff_unused", "preset"};
    g_defs[n++] = (PhysHashDef){PHYS_PRESET_JASON_STEP1, PHYS_KIND_PRESET, PHYS_NO_MUSCLE,
                                PHYS_NO_BODY, 0u, "jason_step1", "preset"};
    g_defs[n++] = (PhysHashDef){PHYS_PRESET_JASON_STEP2, PHYS_KIND_PRESET, PHYS_NO_MUSCLE,
                                PHYS_NO_BODY, 0u, "jason_step2", "preset"};
    g_defs[n++] = (PhysHashDef){PHYS_PRESET_JASON_STEP3, PHYS_KIND_PRESET, PHYS_NO_MUSCLE,
                                PHYS_NO_BODY, 0u, "jason_step3", "preset"};
    g_defs_ready = true;
}

size_t phys_hash_defs(const PhysHashDef **out)
{
    if (!g_defs_ready)
        build_defs();
    if (out)
        *out = g_defs;
    return DEF_COUNT;
}

int phys_hash_lookup(uint32_t hash)
{
    if (!g_defs_ready)
        build_defs();
    for (size_t i = 0; i < DEF_COUNT; ++i)
        if (g_defs[i].hash == hash)
            return (int)i;
    return -1;
}

const char *phys_muscle_name(unsigned muscle)
{
    return muscle < PHYS_MUSCLE_COUNT ? kMuscles[muscle].name : "";
}

#define MUSCLE_PREFIX     "gcmuscle"
#define MUSCLE_PREFIX_LEN 8u

const char *phys_muscle_short_name(unsigned muscle)
{
    return muscle < PHYS_MUSCLE_COUNT ? kMuscles[muscle].name + MUSCLE_PREFIX_LEN : "";
}

static bool ieq(const char *a, const char *b)
{
    for (; *a && *b; ++a, ++b) {
        char ca = *a >= 'A' && *a <= 'Z' ? (char)(*a - 'A' + 'a') : *a;
        if (ca != *b)
            return false;
    }
    return *a == '\0' && *b == '\0';
}

int phys_muscle_find(const char *name)
{
    if (!name || !*name)
        return -1;
    for (unsigned m = 0; m < PHYS_MUSCLE_COUNT; ++m)
        if (ieq(name, kMuscles[m].name) || ieq(name, kMuscles[m].name + MUSCLE_PREFIX_LEN))
            return (int)m;
    return -1;
}

size_t phys_body_controls(const PhysBodyControl **out)
{
    if (out)
        *out = kBodyControls;
    return PHYS_BODY_COUNT;
}

const PhysBodyControl *phys_body_control(unsigned ctrl)
{
    return ctrl < PHYS_BODY_COUNT ? &kBodyControls[ctrl] : NULL;
}

const char *phys_body_group_name(unsigned group)
{
    return group < PHYS_BGROUP_COUNT ? kGroupNames[group] : "";
}

const char *phys_body_group_label(unsigned group)
{
    return group < PHYS_BGROUP_COUNT ? kGroupLabels[group] : "";
}

const char *phys_body_cat_name(unsigned cat)
{
    return cat < 3u ? kCatNames[cat] : "";
}

int phys_body_find(const char *name)
{
    if (!name || !*name)
        return -1;
    for (unsigned c = 0; c < PHYS_BODY_COUNT; ++c)
        if (ieq(name, kBodyControls[c].key))
            return (int)c;
    int m = phys_muscle_find(name);
    if (m >= 0)
        return (int)kMuscles[m].body_idx;
    return -1;
}

bool phys_is_jason_preset(uint32_t hash)
{
    return hash == PHYS_PRESET_JASON_STOCK || hash == PHYS_PRESET_JASON_BUFF ||
           hash == PHYS_PRESET_JASON_STEP1 || hash == PHYS_PRESET_JASON_STEP2 ||
           hash == PHYS_PRESET_JASON_STEP3;
}

bool phys_is_bodyshape_tag(uint32_t key)
{
    return key == PHYS_TAG_BODYSHAPE_PRIMARY || key == PHYS_TAG_BODYSHAPE_SECONDARY ||
           key == PHYS_TAG_BODYSHAPE_TERTIARY || key == PHYS_TAG_HEADSCALE ||
           key == PHYS_TAG_UNKNOWN_63D3733D;
}

static bool def_is_muscle(uint16_t def)
{
    return g_defs[def].kind == PHYS_KIND_MUSCLE_INPUT || g_defs[def].kind == PHYS_KIND_MUSCLE_CTRL;
}

// ---------------------------------------------------------------------------
// Wardrobe catalog probe
// ---------------------------------------------------------------------------
#define CAT_ITEM_CHUNK 128u

static bool cat_read(const PhysMem *mem, PhysCatalog *out, uint64_t addr, void *dst, size_t len)
{
    if (out->reads >= PHYS_CATALOG_READ_BUDGET) {
        out->budget_exhausted = true;
        return false;
    }
    out->reads++;
    if (!phys_valid_range(addr, len) || !mem->read(mem->ctx, addr, dst, len)) {
        out->read_failures++;
        return false;
    }
    return true;
}

static void cat_add(PhysCatalog *out, const PhysCatalogMatch *m)
{
    out->match_total++;
    if (out->match_count < PHYS_MAX_CATALOG_MATCHES)
        out->matches[out->match_count++] = *m;
    else
        out->truncated = true;
}

static void cat_item(const PhysMem *mem, PhysCatalog *out, uint32_t slot_idx, uint32_t item_idx,
                     uint64_t item_addr, const uint8_t *item)
{
    static uint8_t tags[PHYS_MAX_TAGS_PER_ITEM * PHYS_TAG_STRIDE];
    PhysCatalogMatch m;
    memset(&m, 0, sizeof(m));
    m.slot_idx = slot_idx;
    m.item_idx = item_idx;
    m.item_addr = item_addr;
    m.item_id = rd32(item + PHYS_ITEM_OFF_ID);
    m.category = rd32(item + PHYS_ITEM_OFF_CATEGORY);
    out->items_seen++;

    uint32_t parent = rd32(item + PHYS_ITEM_OFF_PARENT);
    if (phys_is_jason_preset(m.item_id) || phys_is_jason_preset(parent)) {
        PhysCatalogMatch im = m;
        im.kind = PHYS_MATCH_ITEM_ID;
        im.orig_val = im.cur_val = phys_is_jason_preset(m.item_id) ? m.item_id : parent;
        cat_add(out, &im);
    }

    uint64_t tags_ptr = rd64(item + PHYS_ITEM_OFF_TAGS_PTR);
    uint32_t tags_count = rd16(item + PHYS_ITEM_OFF_TAGS_COUNT);
    if (tags_count == 0 || tags_count > PHYS_MAX_TAGS_PER_ITEM || !phys_valid_ptr(tags_ptr))
        return;
    if (!cat_read(mem, out, tags_ptr, tags, (size_t)tags_count * PHYS_TAG_STRIDE))
        return;

    for (uint32_t t = 0; t < tags_count && !out->budget_exhausted; ++t) {
        const uint8_t *tag = tags + (size_t)t * PHYS_TAG_STRIDE;
        uint32_t key = rd32(tag + PHYS_TAG_OFF_KEY);
        uint32_t values_cnt = rd32(tag + PHYS_TAG_OFF_VALUES_CNT);
        uint64_t values_ptr = rd64(tag + PHYS_TAG_OFF_VALUES_PTR);
        bool key_match = phys_is_bodyshape_tag(key);
        out->tags_seen++;

        m.tag_addr = tags_ptr + (uint64_t)t * PHYS_TAG_STRIDE;
        m.tag_key = key;
        m.values_cnt = (uint16_t)(values_cnt > 0xFFFFu ? 0xFFFFu : values_cnt);
        m.kind = PHYS_MATCH_TAG_KEY;
        m.value_idx = 0;
        m.value_addr = 0;
        m.orig_val = m.cur_val = 0;

        uint8_t vals[PHYS_MAX_VALUES_PER_TAG * 4u];
        uint32_t nv = values_cnt > PHYS_MAX_VALUES_PER_TAG ? PHYS_MAX_VALUES_PER_TAG : values_cnt;
        if (nv == 0 || !phys_valid_ptr(values_ptr) ||
            !cat_read(mem, out, values_ptr, vals, (size_t)nv * 4u)) {
            if (key_match)
                cat_add(out, &m); // key present but no readable value
            continue;
        }

        for (uint32_t v = 0; v < nv; ++v) {
            uint32_t val = rd32(vals + (size_t)v * 4u);
            if (key == PHYS_TAG_BODYSHAPE_PRIMARY) {
                out->primary_tags++;
                if (val == PHYS_PRESET_JASON_STOCK)
                    out->primary_stock++;
                else if (val == PHYS_PRESET_JASON_BUFF)
                    out->primary_buff++;
            }
            if (!key_match && !phys_is_jason_preset(val))
                continue;
            m.kind = key_match ? PHYS_MATCH_TAG_KEY : PHYS_MATCH_TAG_VALUE;
            m.value_idx = (uint16_t)v;
            m.value_addr = values_ptr + (uint64_t)v * 4u;
            m.orig_val = m.cur_val = val;
            cat_add(out, &m);
        }
    }
}

static bool cat_walk(const PhysMem *mem, uint64_t eboot_base, PhysCatalog *out)
{
    static uint8_t items[CAT_ITEM_CHUNK * PHYS_ITEM_STRIDE];
    uint8_t g[8];

    if (!cat_read(mem, out, eboot_base + PHYS_RVA_SLOTS_COUNT, g, 4)) {
        strcpy(out->error, "cannot read g_ItemSlotsCount");
        return false;
    }
    out->slots_count = rd32(g);
    if (!cat_read(mem, out, eboot_base + PHYS_RVA_SLOTS_PTR, g, 8)) {
        strcpy(out->error, "cannot read ITEM_Slot pointer");
        return false;
    }
    out->slots_ptr = rd64(g);
    if (out->slots_count == 0 || !phys_valid_ptr(out->slots_ptr)) {
        strcpy(out->error, "wardrobe catalog not loaded yet (no slots)");
        return true;
    }

    uint32_t slots = out->slots_count > PHYS_MAX_SLOTS ? PHYS_MAX_SLOTS : out->slots_count;
    uint64_t expected_vt = eboot_base + PHYS_RVA_ITEM_SLOT_VTABLE;

    for (uint32_t s = 0; s < slots && !out->budget_exhausted; ++s) {
        uint8_t slot[PHYS_SLOT_STRIDE];
        out->slots_walked++;
        if (!cat_read(mem, out, out->slots_ptr + (uint64_t)s * PHYS_SLOT_STRIDE, slot, sizeof(slot))) {
            out->slots_skipped++;
            continue;
        }
        uint32_t items_count = rd32(slot + PHYS_SLOT_OFF_ITEMS_COUNT);
        uint64_t items_ptr = rd64(slot + PHYS_SLOT_OFF_ITEMS_PTR);
        if (slot[PHYS_SLOT_OFF_IS_LOADED] == 0 || items_count == 0 ||
            items_count > PHYS_MAX_ITEMS_PER_SLOT ||
            rd64(slot + PHYS_SLOT_OFF_VTABLE) != expected_vt || !phys_valid_ptr(items_ptr)) {
            out->slots_skipped++;
            continue;
        }
        out->slots_loaded++;

        for (uint32_t idx = 0; idx < items_count && !out->budget_exhausted; idx += CAT_ITEM_CHUNK) {
            uint32_t n = items_count - idx;
            if (n > CAT_ITEM_CHUNK)
                n = CAT_ITEM_CHUNK;
            uint64_t chunk_va = items_ptr + (uint64_t)idx * PHYS_ITEM_STRIDE;
            if (!cat_read(mem, out, chunk_va, items, (size_t)n * PHYS_ITEM_STRIDE))
                break;
            for (uint32_t i = 0; i < n && !out->budget_exhausted; ++i)
                cat_item(mem, out, s, idx + i, chunk_va + (uint64_t)i * PHYS_ITEM_STRIDE,
                         items + (size_t)i * PHYS_ITEM_STRIDE);
        }
    }
    return true;
}

bool phys_catalog_probe(const PhysMem *mem, uint64_t eboot_base, PhysCatalog *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof(*out));
    if (!mem || !mem->read || !eboot_base) {
        strcpy(out->error, "not attached");
        return false;
    }
    if (mem->bulk)
        mem->bulk(mem->ctx, true);
    bool ok = cat_walk(mem, eboot_base, out);
    if (mem->bulk)
        mem->bulk(mem->ctx, false);
    out->scanned = ok;
    return ok;
}

void phys_catalog_refresh(const PhysMem *mem, PhysCatalog *cat, uint32_t first, uint32_t count)
{
    if (!mem || !mem->read || !cat)
        return;
    for (uint32_t i = first; i < cat->match_count && i - first < count; ++i) {
        PhysCatalogMatch *m = &cat->matches[i];
        uint32_t v;
        if (m->value_addr && mem_rd32(mem, m->value_addr, &v))
            m->cur_val = v;
    }
}

// ---------------------------------------------------------------------------
// Reversible patch journal
// ---------------------------------------------------------------------------
void phys_journal_init(PhysJournal *j)
{
    if (j)
        memset(j, 0, sizeof(*j));
}

static PhysJournalEntry *journal_find(PhysJournal *j, uint64_t addr)
{
    for (uint32_t i = 0; i < j->count; ++i)
        if (j->e[i].addr == addr)
            return &j->e[i];
    return NULL;
}

static PhysJournalEntry *journal_alloc(PhysJournal *j)
{
    if (j->count >= PHYS_MAX_JOURNAL) {
        uint32_t w = 0;
        for (uint32_t i = 0; i < j->count; ++i)
            if (j->e[i].active)
                j->e[w++] = j->e[i];
        j->count = w;
    }
    if (j->count >= PHYS_MAX_JOURNAL)
        return NULL;
    return &j->e[j->count++];
}

static void tally(PhysApplyStats *st, PhysWriteResult r)
{
    if (!st)
        return;
    switch (r) {
    case PHYS_W_OK:        st->written++;   break;
    case PHYS_W_UNCHANGED: st->unchanged++; break;
    case PHYS_W_STALE:     st->stale++;     break;
    default:               st->failed++;    break;
    }
}

PhysWriteResult phys_journal_set(PhysJournal *j, const PhysMem *mem, uint8_t kind,
                                 uint64_t addr, uint32_t orig, uint32_t new_val,
                                 uint64_t guard_addr, uint32_t guard_val)
{
    uint32_t cur = 0, guard = 0;
    bool verified = false;
    if (!j || !mem || !mem->read || !mem->write || !phys_valid_range(addr, 4))
        return PHYS_W_IO;
    if (!mem_rd32(mem, addr, &cur))
        return PHYS_W_IO;
    if (guard_addr) {
        if (!mem_rd32(mem, guard_addr, &guard))
            return PHYS_W_IO;
        if (guard != guard_val)
            return PHYS_W_STALE;
    }

    PhysJournalEntry *e = journal_find(j, addr);
    if (e && e->active) {
        if (cur != e->written)
            return PHYS_W_STALE;
        if (new_val == e->written)
            return PHYS_W_UNCHANGED;
        if (!mem_wr32(mem, addr, new_val, &verified))
            return PHYS_W_IO;
        if (new_val == e->orig) {
            if (verified)
                e->active = 0;
        } else {
            e->written = new_val;
        }
        return verified ? PHYS_W_OK : PHYS_W_IO;
    }

    if (cur != orig)
        return PHYS_W_STALE;
    if (new_val == orig)
        return PHYS_W_UNCHANGED;
    if (!e)
        e = journal_alloc(j);
    if (!e)
        return PHYS_W_FULL;

    // Journal the original before the first byte is written.
    e->addr = addr;
    e->guard_addr = guard_addr;
    e->guard_val = guard_val;
    e->orig = orig;
    e->written = new_val;
    e->kind = kind;
    e->active = 1;
    if (!mem_wr32(mem, addr, new_val, &verified)) {
        e->active = 0; // nothing was written
        return PHYS_W_IO;
    }
    return verified ? PHYS_W_OK : PHYS_W_IO;
}

void phys_journal_restore(PhysJournal *j, const PhysMem *mem, unsigned kind_mask,
                          PhysApplyStats *st)
{
    if (st)
        memset(st, 0, sizeof(*st));
    if (!j || !mem || !mem->read || !mem->write)
        return;
    for (uint32_t i = 0; i < j->count; ++i) {
        PhysJournalEntry *e = &j->e[i];
        uint32_t cur = 0, guard = 0;
        bool verified = false;
        if (!e->active || !(e->kind & kind_mask))
            continue;
        if (st)
            st->targeted++;

        bool readable = mem_rd32(mem, e->addr, &cur) &&
                        (!e->guard_addr || mem_rd32(mem, e->guard_addr, &guard));
        if (!readable || (e->guard_addr && guard != e->guard_val) ||
            (cur != e->written && cur != e->orig)) {
            // The game freed or rewrote this memory: it is no longer ours.
            e->active = 0;
            j->stale_total++;
            tally(st, PHYS_W_STALE);
            continue;
        }
        if (cur == e->orig) {
            e->active = 0;
            tally(st, PHYS_W_UNCHANGED);
            continue;
        }
        if (mem_wr32(mem, e->addr, e->orig, &verified) && verified) {
            e->active = 0;
            tally(st, PHYS_W_OK);
        } else {
            tally(st, PHYS_W_IO); // stays active so a later reset can retry
        }
    }
}

uint32_t phys_journal_active(const PhysJournal *j, unsigned kind_mask)
{
    uint32_t n = 0;
    if (!j)
        return 0;
    for (uint32_t i = 0; i < j->count; ++i)
        if (j->e[i].active && (j->e[i].kind & kind_mask))
            n++;
    return n;
}

static bool preset_target(const PhysCatalogMatch *m)
{
    return m->kind == PHYS_MATCH_TAG_KEY && m->tag_key == PHYS_TAG_BODYSHAPE_PRIMARY &&
           m->value_addr != 0;
}

uint32_t phys_preset_eligible(const PhysCatalog *cat)
{
    uint32_t n = 0;
    if (!cat || !cat->scanned)
        return 0;
    for (uint32_t i = 0; i < cat->match_count; ++i)
        if (preset_target(&cat->matches[i]) && cat->matches[i].orig_val == PHYS_PRESET_JASON_STOCK)
            n++;
    return n;
}

// Unjournaled compare-and-swap for values a dead earlier instance left behind.
static PhysWriteResult fix_leftover_value(const PhysMem *mem, PhysCatalogMatch *m)
{
    uint32_t cur = 0, key = 0;
    bool verified = false;
    if (!mem_rd32(mem, m->value_addr, &cur) || !mem_rd32(mem, m->tag_addr, &key))
        return PHYS_W_IO;
    if (key != m->tag_key)
        return PHYS_W_STALE;
    if (cur == PHYS_PRESET_JASON_STOCK) {
        m->orig_val = PHYS_PRESET_JASON_STOCK;
        return PHYS_W_UNCHANGED;
    }
    if (cur != PHYS_PRESET_JASON_BUFF)
        return PHYS_W_STALE;
    if (!mem_wr32(mem, m->value_addr, PHYS_PRESET_JASON_STOCK, &verified) || !verified)
        return PHYS_W_IO;
    m->orig_val = PHYS_PRESET_JASON_STOCK;
    return PHYS_W_OK;
}

void phys_preset_apply(PhysCatalog *cat, PhysJournal *j, const PhysMem *mem,
                       bool buff, bool fix_leftover, PhysApplyStats *st)
{
    if (st)
        memset(st, 0, sizeof(*st));
    if (!cat || !cat->scanned || !j || !mem || !mem->read || !mem->write)
        return;
    for (uint32_t i = 0; i < cat->match_count; ++i) {
        PhysCatalogMatch *m = &cat->matches[i];
        uint32_t v;
        if (!preset_target(m))
            continue;
        if (m->orig_val == PHYS_PRESET_JASON_STOCK) {
            if (st)
                st->targeted++;
            tally(st, phys_journal_set(j, mem, PHYS_JK_CATALOG, m->value_addr,
                                       PHYS_PRESET_JASON_STOCK,
                                       buff ? PHYS_PRESET_JASON_BUFF : PHYS_PRESET_JASON_STOCK,
                                       m->tag_addr, m->tag_key));
        } else if (!buff && fix_leftover && m->orig_val == PHYS_PRESET_JASON_BUFF) {
            if (st)
                st->targeted++;
            PhysWriteResult r = fix_leftover_value(mem, m);
            if (m->orig_val == PHYS_PRESET_JASON_STOCK && cat->primary_buff > 0) {
                cat->primary_buff--;
                cat->primary_stock++;
            }
            tally(st, r);
        } else {
            continue;
        }
        if (mem_rd32(mem, m->value_addr, &v))
            m->cur_val = v;
    }
}

// ---------------------------------------------------------------------------
// Heap scan: hit collection
// ---------------------------------------------------------------------------
bool phys_heap_init(PhysHeap *h)
{
    const PhysHashDef *defs = NULL;
    size_t n = phys_hash_defs(&defs);
    if (!h)
        return false;
    memset(h, 0, sizeof(*h));
    h->hits = (PhysHit *)malloc((size_t)PHYS_MAX_HITS * sizeof(PhysHit));
    if (!h->hits)
        return false;
    h->hit_cap = PHYS_MAX_HITS;
    for (size_t i = 0; i < n; ++i) {
        uint32_t k = defs[i].hash & 0xFFFFu;
        h->filter[k >> 3] |= (uint8_t)(1u << (k & 7u));
    }
    return true;
}

void phys_heap_free(PhysHeap *h)
{
    if (!h)
        return;
    free(h->hits);
    h->hits = NULL;
    h->hit_cap = h->hit_count = 0;
}

void phys_heap_begin(PhysHeap *h, uint64_t start_addr)
{
    h->hit_count = 0;
    h->scanned = h->complete = false;
    h->stopped_bytes = h->stopped_time = h->stopped_hits = h->aborted = false;
    h->pass++;
    h->start_addr = start_addr;
    h->next_addr = 0;
    h->bytes_scanned = 0;
    h->regions_total = h->regions_scanned = 0;
    h->elapsed_ms = 0;
    memset(h->def_counts, 0, sizeof(h->def_counts));
    h->cluster_total = h->cluster_count = h->verified_clusters = 0;
    h->preset_raw_total = h->preset_total = h->preset_count = 0;
    h->slot_count = 0;
    h->slots_truncated = false;
}

bool phys_heap_feed(PhysHeap *h, uint64_t addr, const uint8_t *buf, size_t len)
{
    size_t i = (size_t)((4u - (addr & 3u)) & 3u); // only aligned u32 are hashes
    for (; i + 4u <= len; i += 4u) {
        uint32_t w = rd32(buf + i);
        if (!(h->filter[(w & 0xFFFFu) >> 3] & (1u << (w & 7u))))
            continue;
        int def = phys_hash_lookup(w);
        if (def < 0)
            continue;
        if (h->hit_count >= h->hit_cap) {
            h->stopped_hits = true;
            return false;
        }
        h->def_counts[def]++;
        h->hits[h->hit_count].addr = addr + i;
        h->hits[h->hit_count].def = (uint16_t)def;
        h->hit_count++;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Heap scan: clustering, preset evaluation, float layout
// ---------------------------------------------------------------------------
#define WIN_BLOCK 256u
#define WIN_LEAD  512u
#define WIN_LEN   3072u // [aligned - 512, aligned + 2560)

static int hit_cmp(const void *a, const void *b)
{
    const PhysHit *x = (const PhysHit *)a, *y = (const PhysHit *)b;
    return x->addr < y->addr ? -1 : (x->addr > y->addr ? 1 : 0);
}

static unsigned popcount64(uint64_t v)
{
    unsigned n = 0;
    for (; v; v &= v - 1u)
        n++;
    return n;
}

// Reads a window whose base is a multiple of WIN_BLOCK. Falls back to
// per-block reads (blocks never straddle a page) and zero-fills failures.
static void read_window(const PhysMem *mem, uint64_t base, uint8_t *buf, size_t len, uint8_t *valid)
{
    size_t blocks = len / WIN_BLOCK;
    if (phys_valid_range(base, len) && mem->read(mem->ctx, base, buf, len)) {
        memset(valid, 1, blocks);
        return;
    }
    for (size_t b = 0; b < blocks; ++b) {
        uint64_t a = base + b * WIN_BLOCK;
        valid[b] = (uint8_t)(phys_valid_range(a, WIN_BLOCK) &&
                             mem->read(mem->ctx, a, buf + b * WIN_BLOCK, WIN_BLOCK));
        if (!valid[b])
            memset(buf + b * WIN_BLOCK, 0, WIN_BLOCK);
    }
}

enum { FCLASS_BAD = 0, FCLASS_ZERO = 1, FCLASS_FLOAT = 2 };

static int classify_muscle_float(uint32_t bits)
{
    if (bits == 0)
        return FCLASS_ZERO;
    float f = phys_bits_to_float(bits);
    if (phys_float_finite(f) && f >= 1e-4f && f <= 1.0f)
        return FCLASS_FLOAT;
    return FCLASS_BAD;
}

// Picks the constant hash->float offset that best explains the cluster's
// members of one kind. A constant offset covers array-of-struct records
// ({hash, value}) as well as parallel hash[] / value[] arrays.
static void compute_layout(const PhysCluster *c, uint8_t kind, const uint8_t *win,
                           const uint8_t *valid, size_t origin, PhysFloatLayout *out)
{
    uint8_t member_bits[WIN_LEN / 32u];
    int best_delta = 0, best_all = -1, best_nonzero = -1, best_compat = -1;
    uint16_t total = 0;

    memset(out, 0, sizeof(*out));
    memset(member_bits, 0, sizeof(member_bits));
    for (unsigned m = 0; m < c->member_count; ++m) {
        size_t w = (origin + c->members[m].off) / 4u;
        member_bits[w >> 3] |= (uint8_t)(1u << (w & 7u));
        if (g_defs[c->members[m].def].kind == kind)
            total++;
    }
    out->total = total;
    if (total == 0)
        return;

    for (int step = 4; step <= PHYS_LAYOUT_MAX_DELTA; step += 4) {
        for (int sign = 0; sign < 2; ++sign) {
            int delta = sign ? -step : step;
            int compat = 0, nonzero = 0;
            for (unsigned m = 0; m < c->member_count; ++m) {
                if (g_defs[c->members[m].def].kind != kind)
                    continue;
                long pos = (long)origin + (long)c->members[m].off + delta;
                if (pos < 0 || (size_t)pos + 4u > WIN_LEN || !valid[(size_t)pos / WIN_BLOCK])
                    continue;
                size_t w = (size_t)pos / 4u;
                if (member_bits[w >> 3] & (1u << (w & 7u)))
                    continue; // another hash lives there
                int cls = classify_muscle_float(rd32(win + pos));
                if (cls != FCLASS_BAD)
                    compat++;
                if (cls == FCLASS_FLOAT)
                    nonzero++;
            }
            int all = compat == (int)total;
            if (all > best_all || (all == best_all && nonzero > best_nonzero) ||
                (all == best_all && nonzero == best_nonzero && compat > best_compat)) {
                best_all = all;
                best_nonzero = nonzero;
                best_compat = compat;
                best_delta = delta;
            }
        }
    }
    out->delta = (int16_t)best_delta;
    out->compatible = (uint16_t)best_compat;
    out->nonzero = (uint16_t)best_nonzero;
    out->verified = best_all == 1 && best_nonzero >= (int)PHYS_CLUSTER_MIN_DISTINCT;
}

// Computes both float layouts of a stored cluster and, while there is room,
// records a float slot for every member of a verified layout.
static void extract_slots(PhysHeap *h, uint32_t ci, const PhysMem *mem)
{
    static uint8_t win[WIN_LEN];
    uint8_t valid[WIN_LEN / WIN_BLOCK];
    PhysCluster *c = &h->clusters[ci];
    uint64_t aligned = c->addr & ~(uint64_t)(WIN_BLOCK - 1u);
    c->slot_first = h->slot_count;
    c->slot_count = 0;
    if (aligned < UINT64_C(0x10000))
        return;
    uint64_t base = aligned - WIN_LEAD;
    size_t origin = (size_t)(c->addr - base);

    read_window(mem, base, win, WIN_LEN, valid);
    for (uint8_t kind = PHYS_KIND_MUSCLE_INPUT; kind <= PHYS_KIND_MUSCLE_CTRL; ++kind) {
        PhysFloatLayout *lay = &c->layout[kind];
        compute_layout(c, kind, win, valid, origin, lay);
        if (!lay->verified)
            continue;
        for (unsigned m = 0; m < c->member_count; ++m) {
            if (g_defs[c->members[m].def].kind != kind)
                continue;
            uint64_t hash_addr = c->addr + c->members[m].off;
            uint64_t float_addr = (uint64_t)((int64_t)hash_addr + lay->delta);
            bool dup = false;
            for (uint32_t s = c->slot_first; s < h->slot_count && !dup; ++s)
                dup = h->slots[s].float_addr == float_addr;
            if (dup)
                continue;
            if (h->slot_count >= PHYS_MAX_FLOAT_SLOTS) {
                h->slots_truncated = true;
                break;
            }
            PhysFloatSlot *slot = &h->slots[h->slot_count++];
            slot->hash_addr = hash_addr;
            slot->float_addr = float_addr;
            slot->hash = g_defs[c->members[m].def].hash;
            slot->orig_bits = rd32(win + (size_t)(float_addr - base));
            slot->cluster = (uint16_t)ci;
            slot->def = c->members[m].def;
            c->slot_count++;
        }
    }
    if (c->layout[0].verified || c->layout[1].verified)
        h->verified_clusters++;
}

// Finds a Jason preset id among the hits within PHYS_PRESET_NEAR bytes of
// [lo, hi). Prefers the stock and buff ids.
static bool preset_near_span(const PhysHeap *h, uint32_t from, uint64_t lo, uint64_t hi,
                             uint32_t *out_hash, uint64_t *out_addr)
{
    bool found = false;
    uint32_t i = from;
    while (i > 0 && lo - h->hits[i - 1].addr <= PHYS_PRESET_NEAR)
        i--;
    for (; i < h->hit_count && h->hits[i].addr < hi + PHYS_PRESET_NEAR; ++i) {
        uint32_t hash = g_defs[h->hits[i].def].hash;
        if (g_defs[h->hits[i].def].kind != PHYS_KIND_PRESET)
            continue;
        bool primary = hash == PHYS_PRESET_JASON_STOCK || hash == PHYS_PRESET_JASON_BUFF;
        if (!found || primary) {
            *out_hash = hash;
            *out_addr = h->hits[i].addr;
            found = true;
            if (primary)
                break;
        }
    }
    return found;
}

static void find_clusters(PhysHeap *h)
{
    uint32_t priority = 0, regular = 0;
    const uint32_t priority_cap = 64u, regular_cap = PHYS_MAX_CLUSTERS - priority_cap;

    for (uint32_t i = 0; i < h->hit_count;) {
        if (!def_is_muscle(h->hits[i].def)) {
            i++;
            continue;
        }
        uint64_t mask = 0;
        uint32_t j = i;
        for (; j < h->hit_count && h->hits[j].addr - h->hits[i].addr < PHYS_CLUSTER_WINDOW; ++j) {
            if (j > i && h->hits[j].addr - h->hits[j - 1].addr > PHYS_CLUSTER_MAX_GAP)
                break;
            if (def_is_muscle(h->hits[j].def) && g_defs[h->hits[j].def].control < PHYS_BODY_COUNT)
                mask |= UINT64_C(1) << g_defs[h->hits[j].def].control;
        }
        unsigned distinct = popcount64(mask);
        if (distinct < PHYS_CLUSTER_MIN_DISTINCT) {
            i++;
            continue;
        }

        PhysCluster c;
        memset(&c, 0, sizeof(c));
        c.addr = h->hits[i].addr;
        c.span = (uint32_t)(h->hits[j - 1].addr - c.addr) + 4u;
        c.distinct_muscles = (uint16_t)distinct;
        for (uint32_t k = i; k < j && c.member_count < PHYS_MAX_CLUSTER_MEMBERS; ++k) {
            c.members[c.member_count].off = (uint16_t)(h->hits[k].addr - c.addr);
            c.members[c.member_count].def = h->hits[k].def;
            c.member_count++;
        }
        c.near_preset = preset_near_span(h, i, c.addr, c.addr + c.span,
                                         &c.preset_hash, &c.preset_addr);

        h->cluster_total++;
        bool keep = c.near_preset ? priority < priority_cap : false;
        if (keep)
            priority++;
        else if (regular < regular_cap) {
            regular++;
            keep = true;
        }
        if (keep)
            h->clusters[h->cluster_count++] = c;
        i = j;
    }
}

static bool muscle_hit_near(const PhysHeap *h, uint32_t idx)
{
    uint64_t addr = h->hits[idx].addr;
    for (uint32_t i = idx; i > 0 && addr - h->hits[i - 1].addr <= PHYS_PRESET_NEAR; --i)
        if (def_is_muscle(h->hits[i - 1].def))
            return true;
    for (uint32_t i = idx + 1; i < h->hit_count && h->hits[i].addr - addr <= PHYS_PRESET_NEAR; ++i)
        if (def_is_muscle(h->hits[i].def))
            return true;
    return false;
}

static uint16_t count_muscle_floats(const PhysMem *mem, uint64_t addr)
{
    uint8_t buf[PHYS_PRESET_NEAR];
    uint64_t parts[2] = {addr - PHYS_PRESET_NEAR, addr + 4u};
    uint16_t n = 0;
    for (int p = 0; p < 2; ++p) {
        if (!phys_valid_range(parts[p], sizeof(buf)) ||
            !mem->read(mem->ctx, parts[p], buf, sizeof(buf)))
            continue;
        for (size_t i = 0; i + 4u <= sizeof(buf); i += 4u) {
            float f = phys_bits_to_float(rd32(buf + i));
            if (phys_float_finite(f) && f >= 0.5f && f <= 1.0f)
                n++;
        }
    }
    return n;
}

static void evaluate_presets(PhysHeap *h, const PhysMem *mem)
{
    uint32_t evals = 0;
    // Pass 0 covers the stock and buff ids so they are never crowded out.
    for (int pass = 0; pass < 2; ++pass) {
        for (uint32_t i = 0; i < h->hit_count; ++i) {
            uint32_t hash = g_defs[h->hits[i].def].hash;
            if (g_defs[h->hits[i].def].kind != PHYS_KIND_PRESET)
                continue;
            bool primary = hash == PHYS_PRESET_JASON_STOCK || hash == PHYS_PRESET_JASON_BUFF;
            if (primary != (pass == 0))
                continue;
            h->preset_raw_total++;
            if (evals >= PHYS_MAX_PRESET_EVALS)
                continue;
            evals++;

            PhysPresetHit ph;
            ph.addr = h->hits[i].addr;
            ph.hash = hash;
            ph.near_muscle = muscle_hit_near(h, i);
            ph.plausible_floats = count_muscle_floats(mem, ph.addr);
            if (!ph.near_muscle && ph.plausible_floats < PHYS_PRESET_MIN_FLOATS)
                continue;
            h->preset_total++;
            if (h->preset_count < PHYS_MAX_PRESET_HITS)
                h->presets[h->preset_count++] = ph;
        }
    }
}

void phys_heap_finalize(PhysHeap *h, const PhysMem *mem)
{
    if (!h || !h->hits || !mem || !mem->read)
        return;
    phys_hash_defs(NULL);
    qsort(h->hits, h->hit_count, sizeof(PhysHit), hit_cmp);
    find_clusters(h);
    evaluate_presets(h, mem);
    // Clusters next to a preset id get float slots first.
    for (int pass = 0; pass < 2; ++pass)
        for (uint32_t c = 0; c < h->cluster_count; ++c)
            if (h->clusters[c].near_preset == (pass == 0))
                extract_slots(h, c, mem);
    h->scanned = true;
}

static int region_cmp(const void *a, const void *b)
{
    const PhysRegion *x = (const PhysRegion *)a, *y = (const PhysRegion *)b;
    return x->start < y->start ? -1 : (x->start > y->start ? 1 : 0);
}

void phys_heap_scan(PhysHeap *h, PhysRegion *regions, size_t region_count,
                    const PhysScanIo *io, const PhysMem *mem, uint8_t *chunk,
                    uint64_t start_addr, uint64_t max_bytes, uint32_t max_ms)
{
    if (!h || !h->hits || !io || !io->read_chunk || !io->now_ms || !chunk)
        return;
    if (region_count > 1)
        qsort(regions, region_count, sizeof(PhysRegion), region_cmp);

    phys_heap_begin(h, start_addr);
    h->regions_total = (uint32_t)region_count;
    uint64_t t0 = io->now_ms(io->ctx);
    uint64_t resume = 0;
    bool stop = false;

    for (size_t r = 0; r < region_count && !stop; ++r) {
        if (regions[r].end <= regions[r].start || regions[r].end <= start_addr)
            continue;
        uint64_t a = regions[r].start;
        if (start_addr > a)
            a = start_addr & ~UINT64_C(0xFFF);
        if (a < regions[r].start)
            a = regions[r].start;
        h->regions_scanned++;

        while (a < regions[r].end) {
            if (h->bytes_scanned >= max_bytes)
                h->stopped_bytes = true;
            else if (io->should_stop && io->should_stop(io->ctx))
                h->aborted = true;
            else if (io->now_ms(io->ctx) - t0 >= max_ms)
                h->stopped_time = true;
            if (h->stopped_bytes || h->aborted || h->stopped_time) {
                resume = a;
                stop = true;
                break;
            }

            uint64_t left = regions[r].end - a;
            size_t len = left > PHYS_SCAN_CHUNK ? PHYS_SCAN_CHUNK : (size_t)left;
            uint64_t next = a + len;
            size_t got = io->read_chunk(io->ctx, a, chunk, len, &next);
            if (got > 0) {
                h->bytes_scanned += got;
                if (!phys_heap_feed(h, a, chunk, len)) {
                    resume = a; // the next pass rescans this chunk in full
                    stop = true;
                    break;
                }
            }
            a = next > a ? next : a + len;
        }
    }

    h->complete = !stop;
    h->next_addr = stop ? resume : 0;
    phys_heap_finalize(h, mem);
    h->elapsed_ms = (uint32_t)(io->now_ms(io->ctx) - t0);
    h->scanned = true;
}

// ---------------------------------------------------------------------------
// Muscle scaling and direct values
// ---------------------------------------------------------------------------
#define T(chest, back, shoulder, biceps, triceps, upperarm, forearm, neck, thigh, calf, butt, \
          hip, belly, muffin)                                                                 \
    {[PHYS_M_BACK] = back, [PHYS_M_BELLY] = belly, [PHYS_M_BUTT] = butt,                      \
     [PHYS_M_CALF] = calf, [PHYS_M_CHEST] = chest, [PHYS_M_FOREARM] = forearm,                \
     [PHYS_M_HIP] = hip, [PHYS_M_MUFFIN] = muffin, [PHYS_M_NECK] = neck,                      \
     [PHYS_M_SHOULDER] = shoulder, [PHYS_M_THIGH] = thigh, [PHYS_M_UPPERARM] = upperarm,      \
     [PHYS_M_BICEPS] = biceps, [PHYS_M_TRICEPS] = triceps}

static const PhysMuscleTier kTiers[PHYS_MUSCLE_TIER_COUNT] = {
    // T() order: chest back shoulder biceps triceps upperarm forearm neck thigh calf butt hip
    // belly muffin
    {"athletic",    "Athletic",    T(0.45f, 0.95f, 0.85f, 1.05f, 0.80f, 0.60f, 0.75f, 0.80f, 0.55f, 0.60f, 0.40f, 0.25f, 0.05f, 0.05f)},
    {"bodybuilder", "Bodybuilder", T(1.10f, 1.40f, 1.40f, 1.60f, 1.40f, 1.20f, 1.20f, 1.10f, 1.00f, 1.00f, 0.70f, 0.35f, 0.0f, 0.0f)},
    {"hulk",        "Hulk",        T(2.00f, 2.20f, 2.20f, 2.50f, 2.20f, 2.00f, 2.00f, 1.60f, 1.80f, 1.60f, 1.00f, 0.45f, 0.0f, 0.0f)},
    {"max",         "Max",         T(3.50f, 3.50f, 3.50f, 4.00f, 3.50f, 3.50f, 3.00f, 2.20f, 3.00f, 2.50f, 1.50f, 0.60f, 0.0f, 0.0f)},
};
#undef T

size_t phys_muscle_tiers(const PhysMuscleTier **out)
{
    if (out)
        *out = kTiers;
    return PHYS_MUSCLE_TIER_COUNT;
}

const PhysMuscleTier *phys_muscle_tier_find(const char *name)
{
    for (size_t i = 0; name && i < PHYS_MUSCLE_TIER_COUNT; ++i)
        if (!strcmp(kTiers[i].name, name))
            return &kTiers[i];
    return NULL;
}

void phys_muscle_value_targets(float value, bool include_waist, float target[PHYS_MUSCLE_COUNT])
{
    for (unsigned m = 0; m < PHYS_MUSCLE_COUNT; ++m)
        target[m] = value;
    if (!include_waist) {
        target[PHYS_M_BELLY] = 0.0f;
        target[PHYS_M_MUFFIN] = 0.0f;
    }
}

static bool muscle_value_ok(float v)
{
    return v >= PHYS_MUSCLE_VALUE_MIN && v <= PHYS_MUSCLE_VALUE_MAX; // false for NaN
}

static PhysMuscleResult muscle_range(const PhysHeap *h, int cluster, uint32_t *first,
                                     uint32_t *count)
{
    if (!h || !h->scanned || h->slot_count == 0)
        return PHYS_MUSCLE_NO_SLOTS;
    *first = 0;
    *count = h->slot_count;
    if (cluster < 0)
        return h->slots_truncated ? PHYS_MUSCLE_NEED_CLUSTER : PHYS_MUSCLE_OK;
    if ((uint32_t)cluster >= h->cluster_count || h->clusters[cluster].slot_count == 0)
        return PHYS_MUSCLE_BAD_CLUSTER;
    *first = h->clusters[cluster].slot_first;
    *count = h->clusters[cluster].slot_count;
    return PHYS_MUSCLE_OK;
}

// Compare-and-swaps one slot to `v` (clamped). Writing the original value
// back uses the original bits so the journal entry retires exactly.
static void slot_write(const PhysFloatSlot *slot, PhysJournal *j, const PhysMem *mem,
                       uint8_t jkind, float v, PhysApplyStats *st)
{
    float orig = phys_bits_to_float(slot->orig_bits);
    if (!(v >= 0.0f))
        v = 0.0f;
    if (v > PHYS_MUSCLE_VALUE_MAX)
        v = PHYS_MUSCLE_VALUE_MAX;
    uint32_t bits = v == orig ? slot->orig_bits : phys_float_to_bits(v);
    if (st)
        st->targeted++;
    tally(st, phys_journal_set(j, mem, jkind, slot->float_addr, slot->orig_bits, bits,
                               slot->hash_addr, slot->hash));
}

static void slot_restore_orig(const PhysFloatSlot *slot, PhysJournal *j, const PhysMem *mem,
                              uint8_t jkind, PhysApplyStats *st)
{
    if (st)
        st->targeted++;
    tally(st, phys_journal_set(j, mem, jkind, slot->float_addr, slot->orig_bits, slot->orig_bits,
                               slot->hash_addr, slot->hash));
}

PhysMuscleResult phys_muscle_apply(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                   float scale, int cluster, PhysApplyStats *st)
{
    uint32_t first = 0, count = 0;
    if (st)
        memset(st, 0, sizeof(*st));
    if (!(scale >= PHYS_MUSCLE_SCALE_MIN && scale <= PHYS_MUSCLE_SCALE_MAX))
        return PHYS_MUSCLE_BAD_SCALE; // also rejects NaN
    PhysMuscleResult r = muscle_range(h, cluster, &first, &count);
    if (r != PHYS_MUSCLE_OK)
        return r;
    phys_hash_defs(NULL);
    for (uint32_t s = first; s < first + count; ++s) {
        int d = h->slots[s].def < DEF_COUNT ? (int)h->slots[s].def
                                            : phys_hash_lookup(h->slots[s].hash);
        if (d < 0 || g_defs[d].muscle >= PHYS_MUSCLE_COUNT)
            continue; // leave fat & shape slots untouched
        slot_write(&h->slots[s], j, mem, PHYS_JK_FLOAT,
                   phys_bits_to_float(h->slots[s].orig_bits) * scale, st);
    }
    return PHYS_MUSCLE_OK;
}

// Writes target[muscle] to every slot in range whose muscle bit is in `mask`.
static PhysMuscleResult muscle_set_mask(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                        const float target[PHYS_MUSCLE_COUNT], uint32_t mask,
                                        int cluster, PhysApplyStats *st)
{
    uint32_t first = 0, count = 0;
    if (st)
        memset(st, 0, sizeof(*st));
    if (!target)
        return PHYS_MUSCLE_BAD_SCALE;
    for (unsigned m = 0; m < PHYS_MUSCLE_COUNT; ++m)
        if ((mask & (1u << m)) && !muscle_value_ok(target[m]))
            return PHYS_MUSCLE_BAD_SCALE;
    PhysMuscleResult r = muscle_range(h, cluster, &first, &count);
    if (r != PHYS_MUSCLE_OK)
        return r;
    phys_hash_defs(NULL);
    for (uint32_t s = first; s < first + count; ++s) {
        int d = h->slots[s].def < DEF_COUNT ? (int)h->slots[s].def
                                            : phys_hash_lookup(h->slots[s].hash);
        if (d < 0 || g_defs[d].muscle >= PHYS_MUSCLE_COUNT)
            continue;
        if (!(mask & (1u << g_defs[d].muscle)))
            continue;
        slot_write(&h->slots[s], j, mem, PHYS_JK_FLOAT, target[g_defs[d].muscle], st);
    }
    return PHYS_MUSCLE_OK;
}

PhysMuscleResult phys_muscle_set(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                 const float target[PHYS_MUSCLE_COUNT], int cluster,
                                 PhysApplyStats *st)
{
    return muscle_set_mask(h, j, mem, target, (1u << PHYS_MUSCLE_COUNT) - 1u, cluster, st);
}

PhysMuscleResult phys_muscle_set_one(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                     unsigned muscle, float value, int cluster,
                                     PhysApplyStats *st)
{
    float target[PHYS_MUSCLE_COUNT];
    if (st)
        memset(st, 0, sizeof(*st));
    if (muscle >= PHYS_MUSCLE_COUNT || !muscle_value_ok(value))
        return PHYS_MUSCLE_BAD_SCALE;
    for (unsigned m = 0; m < PHYS_MUSCLE_COUNT; ++m)
        target[m] = value;
    return muscle_set_mask(h, j, mem, target, 1u << muscle, cluster, st);
}

// ---------------------------------------------------------------------------
// Unified 36-control body & fat presets
// ---------------------------------------------------------------------------
static bool body_value_ok(unsigned ctrl, float v)
{
    if (ctrl >= PHYS_BODY_COUNT)
        return false;
    float lo = kBodyControls[ctrl].less_hash != 0u ? PHYS_BODY_VALUE_MIN : PHYS_MUSCLE_VALUE_MIN;
    return v >= lo && v <= PHYS_BODY_VALUE_MAX; // false for NaN
}

PhysMuscleResult phys_body_set_mask(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                    const float target[PHYS_BODY_COUNT], uint64_t mask,
                                    int cluster, PhysApplyStats *st)
{
    uint32_t first = 0, count = 0;
    if (st)
        memset(st, 0, sizeof(*st));
    if (!target)
        return PHYS_MUSCLE_BAD_SCALE;
    for (unsigned c = 0; c < PHYS_BODY_COUNT; ++c)
        if ((mask & (UINT64_C(1) << c)) && !body_value_ok(c, target[c]))
            return PHYS_MUSCLE_BAD_SCALE;
    PhysMuscleResult r = muscle_range(h, cluster, &first, &count);
    if (r != PHYS_MUSCLE_OK)
        return r;
    phys_hash_defs(NULL);
    for (uint32_t s = first; s < first + count; ++s) {
        int d = h->slots[s].def < DEF_COUNT ? (int)h->slots[s].def
                                            : phys_hash_lookup(h->slots[s].hash);
        if (d < 0 || g_defs[d].control >= PHYS_BODY_COUNT)
            continue;
        unsigned c = g_defs[d].control;
        if (!(mask & (UINT64_C(1) << c)))
            continue;
        uint8_t jkind = kBodyControls[c].cat == PHYS_BCAT_MUSCLE ? PHYS_JK_FLOAT : PHYS_JK_BODY;
        float tv = target[c];
        float wval = g_defs[d].is_neg ? (tv < 0.0f ? -tv : 0.0f) : (tv > 0.0f ? tv : 0.0f);
        slot_write(&h->slots[s], j, mem, jkind, wval, st);
    }
    return PHYS_MUSCLE_OK;
}

PhysMuscleResult phys_body_set_one(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                   unsigned ctrl, float value, int cluster,
                                   PhysApplyStats *st)
{
    float target[PHYS_BODY_COUNT];
    if (st)
        memset(st, 0, sizeof(*st));
    if (!body_value_ok(ctrl, value))
        return PHYS_MUSCLE_BAD_SCALE;
    memset(target, 0, sizeof(target));
    target[ctrl] = value;
    return phys_body_set_mask(h, j, mem, target, UINT64_C(1) << ctrl, cluster, st);
}

PhysMuscleResult phys_body_restore_cat(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                       unsigned cat_mask, int cluster,
                                       PhysApplyStats *st)
{
    uint32_t first = 0, count = 0;
    if (st)
        memset(st, 0, sizeof(*st));
    PhysMuscleResult r = muscle_range(h, cluster, &first, &count);
    if (r != PHYS_MUSCLE_OK)
        return r;
    phys_hash_defs(NULL);
    for (uint32_t s = first; s < first + count; ++s) {
        int d = h->slots[s].def < DEF_COUNT ? (int)h->slots[s].def
                                            : phys_hash_lookup(h->slots[s].hash);
        if (d < 0 || g_defs[d].control >= PHYS_BODY_COUNT)
            continue;
        unsigned c = g_defs[d].control;
        if (!(cat_mask & (1u << kBodyControls[c].cat)))
            continue;
        uint8_t jkind = kBodyControls[c].cat == PHYS_BCAT_MUSCLE ? PHYS_JK_FLOAT : PHYS_JK_BODY;
        slot_restore_orig(&h->slots[s], j, mem, jkind, st);
    }
    return PHYS_MUSCLE_OK;
}

#define FAT_BIT(c) (UINT64_C(1) << (c))
static const uint64_t kFatOnlyMask =
    FAT_BIT(PHYS_B_CHEST_FAT) | FAT_BIT(PHYS_B_BELLY_FAT) | FAT_BIT(PHYS_B_LOVE_HANDLES) |
    FAT_BIT(PHYS_B_HIP_FAT) | FAT_BIT(PHYS_B_BUTT_FAT) | FAT_BIT(PHYS_B_THIGH_FAT) |
    FAT_BIT(PHYS_B_CALF_FAT) | FAT_BIT(PHYS_B_SHOULDER_FAT) | FAT_BIT(PHYS_B_UPPER_ARM_FAT) |
    FAT_BIT(PHYS_B_FOREARM_FAT) | FAT_BIT(PHYS_B_BACK_FAT) | FAT_BIT(PHYS_B_NECK_FAT);
#define FAT_TIER_MASK \
    (FAT_BIT(PHYS_B_CHEST_FAT) | FAT_BIT(PHYS_B_BELLY_FAT) | FAT_BIT(PHYS_B_LOVE_HANDLES) | \
     FAT_BIT(PHYS_B_HIP_FAT) | FAT_BIT(PHYS_B_BUTT_FAT) | FAT_BIT(PHYS_B_THIGH_FAT) | \
     FAT_BIT(PHYS_B_CALF_FAT) | FAT_BIT(PHYS_B_SHOULDER_FAT) | FAT_BIT(PHYS_B_UPPER_ARM_FAT) | \
     FAT_BIT(PHYS_B_FOREARM_FAT) | FAT_BIT(PHYS_B_BACK_FAT) | FAT_BIT(PHYS_B_NECK_FAT) | \
     FAT_BIT(PHYS_B_BELLY_ROUND) | FAT_BIT(PHYS_B_HIP_WIDTH) | FAT_BIT(PHYS_B_BUTT_SIZE))

#define F(chest, belly, bround, love, hip, hwidth, butt, bsize, thigh, calf, shld, uarm, farm, back, neck) \
    {[PHYS_B_CHEST_FAT] = chest, [PHYS_B_BELLY_FAT] = belly, [PHYS_B_BELLY_ROUND] = bround, \
     [PHYS_B_LOVE_HANDLES] = love, [PHYS_B_HIP_FAT] = hip, [PHYS_B_HIP_WIDTH] = hwidth, \
     [PHYS_B_BUTT_FAT] = butt, [PHYS_B_BUTT_SIZE] = bsize, [PHYS_B_THIGH_FAT] = thigh, \
     [PHYS_B_CALF_FAT] = calf, [PHYS_B_SHOULDER_FAT] = shld, [PHYS_B_UPPER_ARM_FAT] = uarm, \
     [PHYS_B_FOREARM_FAT] = farm, [PHYS_B_BACK_FAT] = back, [PHYS_B_NECK_FAT] = neck}

// Clean-room fat progression (leaves breast shape & all 14 muscle controls untouched
// so fat tiers combine cleanly with muscle tiers on both Jason and Lucia).
static const PhysFatTier kFatTiers[PHYS_FAT_TIER_COUNT] = {
    // F() order: chest belly bround love hip hwidth butt bsize thigh calf shld uarm farm back neck
    {"lean",   "Lean",     FAT_TIER_MASK, F(-0.50f, -0.60f, 0.00f, -0.60f, -0.50f, 0.00f, -0.40f, 0.00f, -0.45f, -0.30f, -0.35f, -0.35f, -0.30f, -0.45f, -0.40f)},
    {"soft",   "Soft",     FAT_TIER_MASK, F( 0.35f,  0.55f, 0.05f,  0.45f,  0.50f, 0.15f,  0.55f, 0.05f,  0.50f,  0.25f,  0.25f,  0.25f,  0.20f,  0.35f,  0.30f)},
    {"chubby", "Chubby",   FAT_TIER_MASK, F( 0.65f,  1.05f, 0.15f,  0.80f,  0.90f, 0.40f,  1.00f, 0.15f,  0.95f,  0.45f,  0.45f,  0.45f,  0.40f,  0.65f,  0.60f)},
    {"heavy",  "Heavy",    FAT_TIER_MASK, F( 1.00f,  1.60f, 0.30f,  1.15f,  1.35f, 0.80f,  1.50f, 0.30f,  1.45f,  0.70f,  0.75f,  0.70f,  0.60f,  1.05f,  0.95f)},
    {"plus",   "Plus Max", FAT_TIER_MASK, F( 1.40f,  2.25f, 0.50f,  1.55f,  1.85f, 1.30f,  2.10f, 0.50f,  2.05f,  0.95f,  1.05f,  1.00f,  0.85f,  1.45f,  1.35f)},
    {"ultra",  "Ultra",    FAT_TIER_MASK, F( 2.10f,  3.20f, 0.85f,  2.30f,  2.70f, 2.00f,  3.00f, 0.85f,  2.90f,  1.40f,  1.55f,  1.50f,  1.25f,  2.10f,  1.95f)},
};
#undef F
#undef FAT_TIER_MASK
#undef FAT_BIT

size_t phys_fat_tiers(const PhysFatTier **out)
{
    if (out)
        *out = kFatTiers;
    return PHYS_FAT_TIER_COUNT;
}

const PhysFatTier *phys_fat_tier_find(const char *name)
{
    for (size_t i = 0; name && i < PHYS_FAT_TIER_COUNT; ++i)
        if (!strcmp(kFatTiers[i].name, name))
            return &kFatTiers[i];
    return NULL;
}

uint64_t phys_fat_control_mask(void)
{
    return kFatOnlyMask;
}

void phys_fat_value_targets(float value, float target[PHYS_BODY_COUNT])
{
    memset(target, 0, PHYS_BODY_COUNT * sizeof(float));
    for (unsigned c = 0; c < PHYS_BODY_COUNT; ++c)
        if (kBodyControls[c].cat == PHYS_BCAT_FAT)
            target[c] = value;
}
