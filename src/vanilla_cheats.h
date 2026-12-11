#ifndef VANILLA_CHEATS_H
#define VANILLA_CHEATS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VCHEAT_ID_NONE UINT16_C(0)

typedef enum {
    VCHEAT_CAT_INSTANT = 0,     // Direct XO-safe engine cheats (work on every save, zero cheat flag)
    VCHEAT_CAT_PLAYER,          // Player & Wanted cheats (direct engine + vanilla codes)
    VCHEAT_CAT_WEAPONS,         // Weapons & Chaos vanilla codes (+ optional All Weapons+Trunk)
    VCHEAT_CAT_VEH_ACTIONS,     // Repair Vehicle, Vehicle God Mode, Inf. Nitrous
    VCHEAT_CAT_WORLD_TIME,      // Direct Time & Weather controls + Unlock Weather
    VCHEAT_CAT_SEASONS,         // Direct XO-safe Season switching (Winter/Spring/Summer/Autumn)
    VCHEAT_CAT_VANILLA_FILTERS, // All 16 vanilla cheat Screen Filters
    VCHEAT_CAT_COUNT
} VanillaCheatCat;

typedef enum {
    VCHEAT_DIRECT_TABLE  = 0, // Execute CheatTable[table_idx]() on main thread via CAVE_APPLY_CALL
    VCHEAT_DIRECT_ACTION = 1, // Direct XO-safe engine action / toggle (action_id)
    VCHEAT_PAD_SEQUENCE  = 2  // Inject native L1+R1+D-Pad sequence while phone is open
} VanillaCheatKind;

typedef enum {
    VACT_NONE           = 0,
    VACT_HEAL_FULL      = 1,  // CheatHealRepair + HealthRestore(ped) + vehicle parts repair
    VACT_GOD_MODE       = 2,  // Toggle: SetEntityFlag(ped, 0x21C, 1/0) + HealthRestore loop
    VACT_NO_FALL        = 3,  // Toggle: SetEntityFlag(ped, 0x419, 1/0)
    VACT_VEH_GOD        = 4,  // Toggle: SetEntityFlag(veh, 0x1E2, 1/0) + vehicle parts repair loop
    VACT_REPAIR_VEH     = 5,  // One-shot: CheatHealRepair + vehicle parts repair
    VACT_TIME_FWD       = 6,  // One-shot: ClockSetTime((hour + 2) % 24, min, 0)
    VACT_FREEZE_TIME    = 7,  // Toggle: hold GameClock (hour, min) via ClockSetTime
    VACT_UNLOCK_WEATHER = 8,  // One-shot: clear WeatherPinned/Target/Forced
    VACT_TIME_NOON      = 9,  // One-shot: ClockSetTime(12, 0, 0)
    VACT_TIME_SUNSET    = 10, // One-shot: ClockSetTime(19, 0, 0)
    VACT_TIME_MIDNIGHT  = 11, // One-shot: ClockSetTime(0, 0, 0)
    VACT_SEASON_WINTER  = 12, // One-shot: direct RW season switch -> Winter
    VACT_SEASON_SPRING  = 13, // One-shot: direct RW season switch -> Spring
    VACT_SEASON_SUMMER  = 14, // One-shot: direct RW season switch -> Summer
    VACT_SEASON_AUTUMN  = 15  // One-shot: direct RW season switch -> Autumn
} VanillaDirectAction;

// Bitmask positions in PhoneAppInput.direct_toggles_mask for live On/Off pill rendering.
#define VTOG_GOD_MODE    UINT32_C(1u << 0)
#define VTOG_NO_FALL     UINT32_C(1u << 1)
#define VTOG_VEH_GOD     UINT32_C(1u << 2)
#define VTOG_FREEZE_TIME UINT32_C(1u << 3)

// Special stable cheat IDs referenced by optional add-on integrations
#define VCHEAT_ID_HAUNERS_HAT  UINT16_C(27)
#define VCHEAT_ID_BODY_ARMOR   UINT16_C(18)

// GTA VI 61-vanilla-cheat unlock hashes + story unlock sentinel (cross-ref cheats.csv)
#define VANILLA_UNLOCK_COUNT       61u
#define VANILLA_UNLOCK_STORY_HASH  UINT32_C(0xca39875f)
#define VANILLA_UNLOCK_BIT         UINT8_C(0x02)

typedef struct {
    uint16_t id;
    uint8_t cat;
    uint8_t kind;
    uint8_t table_idx;   // CheatTable[0..15] index for VCHEAT_DIRECT_TABLE, else 0xFF
    uint8_t action_id;   // VanillaDirectAction for VCHEAT_DIRECT_ACTION, else VACT_NONE
    uint8_t is_toggle;
    uint8_t _pad;
    const char *name;
    const char *seq;     // Null-terminated "UDLR..." string for VCHEAT_PAD_SEQUENCE, else NULL
} VanillaCheat;

// Direct XO-safe timecycle color filters (built-in GTA VI modifiers, zero patches/unlocks needed!).
enum { DIRECT_CF_COUNT = 8 };

typedef struct {
    const char *name;
    uint32_t hash;        // joaat of GTA VI timecycle modifier (0 = Off)
    uint8_t def_strength; // 1..10 (10 = 100%)
} DirectColorFilter;

const DirectColorFilter *direct_cf_preset(int idx);
int direct_cf_count(void);

typedef enum {
    VSEQ_IDLE = 0,
    VSEQ_HOLD_LR,
    VSEQ_PRESS,
    VSEQ_RELEASE,
    VSEQ_FINISH,
    VSEQ_CHORD
} VanillaSeqPhase;

typedef struct {
    VanillaSeqPhase phase;
    uint16_t active_id;
    const char *seq;
    size_t idx;
    uint32_t chord_mask;
    uint64_t chord_dur_us;
    uint64_t step_start_us;
} VanillaCheatSeq;

// Catalog queries (pure portable C11).
const VanillaCheat *vanilla_cheat_by_id(uint16_t id);
int vanilla_cheat_cat_count(VanillaCheatCat cat);
const VanillaCheat *vanilla_cheat_in_cat(VanillaCheatCat cat, int index);
const char *vanilla_cheat_cat_title(VanillaCheatCat cat);
int vanilla_cheat_total_count(void);
uint32_t vanilla_cheat_toggle_bit(uint8_t action_id);
const uint32_t *vanilla_unlock_hashes(size_t *out_count);

// Pad sequencer for native L1+R1+D-Pad codes and arbitrary patch chords (e.g. R3+Right).
void vanilla_seq_init(VanillaCheatSeq *s);
bool vanilla_seq_start(VanillaCheatSeq *s, uint16_t cheat_id, uint64_t now_us);
bool vanilla_seq_start_raw(VanillaCheatSeq *s, const char *raw_seq, uint16_t tag_id, uint64_t now_us);
bool vanilla_seq_start_chord(VanillaCheatSeq *s, uint32_t button_mask, uint64_t dur_us, uint64_t now_us);
void vanilla_seq_cancel(VanillaCheatSeq *s);
bool vanilla_seq_step(VanillaCheatSeq *s, uint64_t now_us,
                      uint32_t *out_inject_mask, uint16_t *out_done_id);

#endif
