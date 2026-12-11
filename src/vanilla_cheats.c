#include "vanilla_cheats.h"
#include "cave_ipc.h"
#include <string.h>

#define VSEQ_HOLD_LR_US  UINT64_C(180000)
#define VSEQ_PRESS_US    UINT64_C(95000)
#define VSEQ_RELEASE_US  UINT64_C(95000)
#define VSEQ_FINISH_US   UINT64_C(120000)

// Direct built-in GTA VI timecycle color filters (cross-ref ZiZc3/VI-Patch colorfilter.h).
// Applied purely via RW globals (0xD79C5A4..0xD79C5AC) with zero patches or save unlocks.
static const DirectColorFilter kDirectColorFilters[DIRECT_CF_COUNT] = {
    { "Off",          0x00000000u,  0u },
    { "Vice Neon",    0x31FF0742u, 10u },
    { "Miami Pink",   0x1ED22753u,  8u },
    { "Golden Hour",  0xBE2A1262u, 10u },
    { "Synthwave",    0x4C573BF2u, 10u },
    { "Noir",         0x4D59E4ECu, 10u },
    { "Old Film",     0x01057E68u, 10u },
    { "Night Vision", 0xCBB5568Au, 10u }
};

int direct_cf_count(void)
{
    return DIRECT_CF_COUNT;
}

const DirectColorFilter *direct_cf_preset(int idx)
{
    if (idx < 0 || idx >= DIRECT_CF_COUNT)
        return NULL;
    return &kDirectColorFilters[idx];
}

// Categorized cheat catalog (vehicle spawners live in the 11-category 254-vehicle catalog in vehicles.c).
static const VanillaCheat kVanillaCheats[] = {
    // --- Instant Cheats (100% direct engine, work on EVERY save) ---
    {  1, VCHEAT_CAT_INSTANT,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_HEAL_FULL,      0, 0, "Heal & Repair",    NULL },
    {  2, VCHEAT_CAT_INSTANT,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_GOD_MODE,       1, 0, "God Mode",         NULL },
    {  3, VCHEAT_CAT_INSTANT,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_NO_FALL,        1, 0, "No Fall Damage",   NULL },
    {  4, VCHEAT_CAT_INSTANT,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_VEH_GOD,        1, 0, "Vehicle God Mode", NULL },
    {  5, VCHEAT_CAT_INSTANT,         VCHEAT_DIRECT_TABLE,  3,    VACT_NONE,           0, 0, "Raise Wanted",     NULL },
    {  6, VCHEAT_CAT_INSTANT,         VCHEAT_DIRECT_TABLE,  4,    VACT_NONE,           0, 0, "Lower Wanted",     NULL },
    {  7, VCHEAT_CAT_INSTANT,         VCHEAT_DIRECT_TABLE,  6,    VACT_NONE,           0, 0, "Cycle Weather",    NULL },
    {  8, VCHEAT_CAT_INSTANT,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_TIME_FWD,       0, 0, "Time +2 Hours",    NULL },
    {  9, VCHEAT_CAT_INSTANT,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_FREEZE_TIME,    1, 0, "Pause Time",       NULL },
    { 10, VCHEAT_CAT_INSTANT,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_UNLOCK_WEATHER, 0, 0, "Unlock Weather",   NULL },

    // --- Player & Wanted ---
    { 11, VCHEAT_CAT_PLAYER,          VCHEAT_DIRECT_ACTION, 0xFF, VACT_GOD_MODE,       1, 0, "God Mode",         NULL },
    { 12, VCHEAT_CAT_PLAYER,          VCHEAT_DIRECT_ACTION, 0xFF, VACT_NO_FALL,        1, 0, "No Fall Damage",   NULL },
    { 13, VCHEAT_CAT_PLAYER,          VCHEAT_DIRECT_TABLE,  3,    VACT_NONE,           0, 0, "Raise Wanted",     NULL },
    { 14, VCHEAT_CAT_PLAYER,          VCHEAT_DIRECT_TABLE,  4,    VACT_NONE,           0, 0, "Lower Wanted",     NULL },
    { 15, VCHEAT_CAT_PLAYER,          VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           0, 0, "$250,000 Cash",    "URDLULDR" },
    { 16, VCHEAT_CAT_PLAYER,          VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Unlimited Focus",  "DUUDUDUDUR" },
    { 17, VCHEAT_CAT_PLAYER,          VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           0, 0, "Parachute",        "RULURULUR" },
    { 18, VCHEAT_CAT_PLAYER,          VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           0, 0, "Body Armor",       "DULUUUUUDD" },
    { 19, VCHEAT_CAT_PLAYER,          VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           0, 0, "Raise Heat Level", "LDRDUDU" },
    { 20, VCHEAT_CAT_PLAYER,          VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Drunk Mode",       "ULRUULRULR" },

    // --- Weapons & Chaos ---
    { 21, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           0, 0, "Max Ammo",         "DURDLLUUDL" },
    { 22, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Infinite Ammo",    "DURDLLUDDD" },
    { 23, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "No Reload",        "DURDLLUDDU" },
    { 24, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           0, 0, "Explosive Wpns",   "RULURULUL" },
    { 25, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Incendiary Ammo",  "DURDLDURDD" },
    { 26, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           0, 0, "Explosive Shotgn", "DURDLDURDL" },
    { 27, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           0, 0, "Hauners H-AT",     "RULURULUU" },
    { 28, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Explode Bottles",  "DULLRDDUL" },
    { 29, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Attack Force",     "DULLRDDUD" },
    { 30, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Exploding Balls",  "DULLRDDUR" },
    { 31, VCHEAT_CAT_WEAPONS,         VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Vehicle Force",    "DULLRDLUD" },

    // --- Vehicle Actions ---
    { 32, VCHEAT_CAT_VEH_ACTIONS,     VCHEAT_DIRECT_ACTION, 0xFF, VACT_REPAIR_VEH,     0, 0, "Repair Vehicle",   NULL },
    { 33, VCHEAT_CAT_VEH_ACTIONS,     VCHEAT_DIRECT_ACTION, 0xFF, VACT_VEH_GOD,        1, 0, "Vehicle God Mode", NULL },
    { 34, VCHEAT_CAT_VEH_ACTIONS,     VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Inf. Nitrous",     "RDDRDRRL" },

    // --- World: Time & Weather ---
    { 35, VCHEAT_CAT_WORLD_TIME,      VCHEAT_DIRECT_ACTION, 0xFF, VACT_TIME_FWD,       0, 0, "Move Time +2h",    NULL },
    { 36, VCHEAT_CAT_WORLD_TIME,      VCHEAT_DIRECT_ACTION, 0xFF, VACT_FREEZE_TIME,    1, 0, "Pause Time",       NULL },
    { 37, VCHEAT_CAT_WORLD_TIME,      VCHEAT_DIRECT_TABLE,  6,    VACT_NONE,           0, 0, "Cycle Weather",    NULL },
    { 38, VCHEAT_CAT_WORLD_TIME,      VCHEAT_DIRECT_ACTION, 0xFF, VACT_UNLOCK_WEATHER, 0, 0, "Unlock Weather",   NULL },
    { 39, VCHEAT_CAT_WORLD_TIME,      VCHEAT_DIRECT_ACTION, 0xFF, VACT_TIME_NOON,      0, 0, "Set Noon 12:00",   NULL },
    { 40, VCHEAT_CAT_WORLD_TIME,      VCHEAT_DIRECT_ACTION, 0xFF, VACT_TIME_SUNSET,    0, 0, "Set Sunset 19:00", NULL },
    { 41, VCHEAT_CAT_WORLD_TIME,      VCHEAT_DIRECT_ACTION, 0xFF, VACT_TIME_MIDNIGHT,  0, 0, "Set Night 00:00",  NULL },

    // --- World: Direct XO-Safe Seasons ---
    { 42, VCHEAT_CAT_SEASONS,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_SEASON_WINTER,  0, 0, "Winter",           NULL },
    { 43, VCHEAT_CAT_SEASONS,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_SEASON_SPRING,  0, 0, "Spring",           NULL },
    { 44, VCHEAT_CAT_SEASONS,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_SEASON_SUMMER,  0, 0, "Summer",           NULL },
    { 45, VCHEAT_CAT_SEASONS,         VCHEAT_DIRECT_ACTION, 0xFF, VACT_SEASON_AUTUMN,  0, 0, "Autumn",           NULL },

    // --- World: Vanilla Cheat Screen Filters (16 codes) ---
    { 46, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Golden Hour",      "DDURRULLUU" },
    { 47, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Powdered Sugar",   "DDURRULLUR" },
    { 48, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Pinhole",          "DDURRULLUD" },
    { 49, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Neon Jungle",      "DDURRULLUL" },
    { 50, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Yesteryear",       "DDURRULLRU" },
    { 51, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Cataclysm",        "DDURRULLRR" },
    { 52, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Videotape",        "DDURRULLRD" },
    { 53, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Dark Mirror",      "DDURRULLRL" },
    { 54, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Migraine",         "DDURRULLDU" },
    { 55, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Dollhouse",        "DDURRULLDR" },
    { 56, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Bubblegum",        "DDURRULLDD" },
    { 57, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Fast Forward",     "DDURRULLDL" },
    { 58, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Fisheye",          "DDURRULLLU" },
    { 59, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Faded Glory",      "DDURRULLLR" },
    { 60, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Pixel Art",        "DDURRULLLD" },
    { 61, VCHEAT_CAT_VANILLA_FILTERS, VCHEAT_PAD_SEQUENCE,  0xFF, VACT_NONE,           1, 0, "Hellscape",        "DDURRULLLL" }
};

enum { kVanillaCheatCount = (int)(sizeof(kVanillaCheats) / sizeof(kVanillaCheats[0])) };

int vanilla_cheat_total_count(void)
{
    return kVanillaCheatCount;
}

const VanillaCheat *vanilla_cheat_by_id(uint16_t id)
{
    if (id == VCHEAT_ID_NONE || (int)id > kVanillaCheatCount)
        return NULL;
    const VanillaCheat *c = &kVanillaCheats[id - 1u];
    return (c->id == id) ? c : NULL;
}

int vanilla_cheat_cat_count(VanillaCheatCat cat)
{
    int count = 0;
    for (int i = 0; i < kVanillaCheatCount; ++i) {
        if (kVanillaCheats[i].cat == (uint8_t)cat)
            count++;
    }
    return count;
}

const VanillaCheat *vanilla_cheat_in_cat(VanillaCheatCat cat, int index)
{
    if (index < 0)
        return NULL;
    int seen = 0;
    for (int i = 0; i < kVanillaCheatCount; ++i) {
        if (kVanillaCheats[i].cat == (uint8_t)cat) {
            if (seen == index)
                return &kVanillaCheats[i];
            seen++;
        }
    }
    return NULL;
}

const char *vanilla_cheat_cat_title(VanillaCheatCat cat)
{
    switch (cat) {
    case VCHEAT_CAT_INSTANT:         return "Instant Cheats";
    case VCHEAT_CAT_PLAYER:          return "Player & Wanted";
    case VCHEAT_CAT_WEAPONS:         return "Weapons & Chaos";
    case VCHEAT_CAT_VEH_ACTIONS:     return "Vehicle Actions";
    case VCHEAT_CAT_WORLD_TIME:      return "Time & Weather";
    case VCHEAT_CAT_SEASONS:         return "Seasons";
    case VCHEAT_CAT_VANILLA_FILTERS: return "Vanilla Filters";
    default:                         return "Cheats";
    }
}

uint32_t vanilla_cheat_toggle_bit(uint8_t action_id)
{
    switch (action_id) {
    case VACT_GOD_MODE:    return VTOG_GOD_MODE;
    case VACT_NO_FALL:     return VTOG_NO_FALL;
    case VACT_VEH_GOD:     return VTOG_VEH_GOD;
    case VACT_FREEZE_TIME: return VTOG_FREEZE_TIME;
    default:               return 0u;
    }
}

// All 61 vanilla cheat unlock hashes (PPSA38500 01.002.001, cross-ref GTA-VI-61-CheatCodes-Unlocker).
static const uint32_t kVanillaUnlockHashes[VANILLA_UNLOCK_COUNT] = {
    0x7f287fc1u, 0x1dbf68a3u, 0x008ed056u, 0xb4d6e48eu, 0xc8ebd173u,
    0x19129ec4u, 0x469e81ecu, 0xaa4633e9u, 0xd0a22d4cu, 0xfde0f9eeu,
    0x9dee5781u, 0x3adb11e6u, 0x813bb5b8u, 0x6f326b08u, 0x65f55e03u,
    0x92817186u, 0x64957d65u, 0xf57f51bfu, 0x6c8e9cd4u, 0x56bb6e7cu,
    0x1e0527b4u, 0x8d026b8au, 0x139e9b12u, 0xb92c5887u, 0xf0623e2au,
    0x2891bfccu, 0xafbb1143u, 0x17f89863u, 0xd6b40416u, 0x298f1645u,
    0x04d370a8u, 0x2429a411u, 0x9cd9ebefu, 0x474db6d9u, 0x26404ec9u,
    0xe13de1d8u, 0x6a5de5c5u, 0xa7ad0fdau, 0xc6d9590bu, 0xbb1b89c4u,
    0x0e0ac767u, 0x2f1e4968u, 0xe117791cu, 0xd5998d92u, 0x9b194b6fu,
    0xd32171b5u, 0xa43f93f2u, 0xb5fe376fu, 0x7ec5c8ffu, 0x90676c42u,
    0x5b080184u, 0x6cd2a519u, 0x8053cbf3u, 0x91e96f1eu, 0x5b9e0288u,
    0xbb75eddfu, 0xa8d04890u, 0xbb7eededu, 0x853f816fu, 0x980126f2u,
    0xf1bbda66u
};

const uint32_t *vanilla_unlock_hashes(size_t *out_count)
{
    if (out_count)
        *out_count = VANILLA_UNLOCK_COUNT;
    return kVanillaUnlockHashes;
}

static uint32_t dir_button_of(char ch)
{
    switch (ch) {
    case 'U': return GAME_PAD_UP;
    case 'D': return GAME_PAD_DOWN;
    case 'L': return GAME_PAD_LEFT;
    case 'R': return GAME_PAD_RIGHT;
    default:  return 0u;
    }
}

void vanilla_seq_init(VanillaCheatSeq *s)
{
    if (s)
        memset(s, 0, sizeof(*s));
}

bool vanilla_seq_start_raw(VanillaCheatSeq *s, const char *raw_seq, uint16_t tag_id, uint64_t now_us)
{
    if (!s || s->phase != VSEQ_IDLE || !raw_seq || raw_seq[0] == '\0')
        return false;
    s->phase = VSEQ_HOLD_LR;
    s->active_id = tag_id;
    s->seq = raw_seq;
    s->idx = 0u;
    s->chord_mask = 0u;
    s->chord_dur_us = 0u;
    s->step_start_us = now_us;
    return true;
}

bool vanilla_seq_start(VanillaCheatSeq *s, uint16_t cheat_id, uint64_t now_us)
{
    const VanillaCheat *c = vanilla_cheat_by_id(cheat_id);
    if (!c || c->kind != VCHEAT_PAD_SEQUENCE || !c->seq || c->seq[0] == '\0')
        return false;
    return vanilla_seq_start_raw(s, c->seq, cheat_id, now_us);
}

bool vanilla_seq_start_chord(VanillaCheatSeq *s, uint32_t button_mask, uint64_t dur_us, uint64_t now_us)
{
    if (!s || s->phase != VSEQ_IDLE || button_mask == 0u || dur_us == 0u)
        return false;
    s->phase = VSEQ_CHORD;
    s->active_id = VCHEAT_ID_NONE;
    s->seq = NULL;
    s->idx = 0u;
    s->chord_mask = button_mask;
    s->chord_dur_us = dur_us;
    s->step_start_us = now_us;
    return true;
}

void vanilla_seq_cancel(VanillaCheatSeq *s)
{
    if (s)
        memset(s, 0, sizeof(*s));
}

bool vanilla_seq_step(VanillaCheatSeq *s, uint64_t now_us,
                      uint32_t *out_inject_mask, uint16_t *out_done_id)
{
    if (out_inject_mask) *out_inject_mask = 0u;
    if (out_done_id) *out_done_id = VCHEAT_ID_NONE;
    if (!s || s->phase == VSEQ_IDLE)
        return false;

    uint64_t elapsed = (now_us >= s->step_start_us) ? (now_us - s->step_start_us) : 0u;
    const uint32_t lr = GAME_PAD_L1 | GAME_PAD_R1;

    switch (s->phase) {
    case VSEQ_CHORD:
        if (elapsed >= s->chord_dur_us) {
            memset(s, 0, sizeof(*s));
            return false;
        }
        if (out_inject_mask) *out_inject_mask = s->chord_mask;
        return true;

    case VSEQ_HOLD_LR:
        if (elapsed >= VSEQ_HOLD_LR_US) {
            s->phase = VSEQ_PRESS;
            s->idx = 0u;
            s->step_start_us = now_us;
            if (out_inject_mask) *out_inject_mask = lr | dir_button_of(s->seq[0]);
        } else {
            if (out_inject_mask) *out_inject_mask = lr;
        }
        return true;

    case VSEQ_PRESS:
        if (elapsed >= VSEQ_PRESS_US) {
            s->phase = VSEQ_RELEASE;
            s->step_start_us = now_us;
            if (out_inject_mask) *out_inject_mask = lr;
        } else {
            if (out_inject_mask) *out_inject_mask = lr | dir_button_of(s->seq[s->idx]);
        }
        return true;

    case VSEQ_RELEASE:
        if (elapsed >= VSEQ_RELEASE_US) {
            s->idx++;
            if (s->seq[s->idx] != '\0') {
                s->phase = VSEQ_PRESS;
                s->step_start_us = now_us;
                if (out_inject_mask) *out_inject_mask = lr | dir_button_of(s->seq[s->idx]);
            } else {
                s->phase = VSEQ_FINISH;
                s->step_start_us = now_us;
                if (out_inject_mask) *out_inject_mask = 0u;
            }
        } else {
            if (out_inject_mask) *out_inject_mask = lr;
        }
        return true;

    case VSEQ_FINISH:
        if (elapsed >= VSEQ_FINISH_US) {
            uint16_t done_id = s->active_id;
            memset(s, 0, sizeof(*s));
            if (out_done_id) *out_done_id = done_id;
            return false;
        }
        if (out_inject_mask) *out_inject_mask = 0u;
        return true;

    default:
        memset(s, 0, sizeof(*s));
        return false;
    }
}
