#ifndef PLAYER_STATS_H
#define PLAYER_STATS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Vanilla Max Muscle & Stamina for Jason and Lucia (PPSA38500 01.002.001).
//
// GTA VI keeps a protagonist's progression in four places. Writing only one of them gets reverted
// the next time the game's scripts sync, so all of them are updated together:
//   1. ScriptCharacterPhysique records (script heap, written into the save)
//   2. g_StatManager int stats         (written into the save)
//   3. g_PlayerCharacterManager        (37 saved attribute ranks per character)
//   4. the active CPed's attributes    (live effect; needs an engine call, see PlayerRankSeq)
//
// Everything here goes through read/write callbacks on absolute addresses in the game process, so
// host tests can run the whole thing against a synthetic image.

enum { PLAYER_JASON = 0, PLAYER_LUCIA, PLAYER_COUNT };

typedef enum {
    PSTAT_MUSCLE_LEVEL = 0,  // currentlevel.muscle
    PSTAT_MUSCLE_UPS,        // numlevelups.muscle
    PSTAT_MUSCLE_DOWNS,      // numleveldowns.muscle (read-only)
    PSTAT_WEIGHT_LEVEL,      // currentlevel.weight
    PSTAT_CARDIO_LEVEL,      // currentlevel.cardio
    PSTAT_CARDIO_UPS,        // numlevelups.cardio
    PSTAT_CARDIO_DOWNS,      // numleveldowns.cardio (read-only)
    PSTAT_STAMINA_POINTS,    // points.staminamax
    PSTAT_STAMINA_RANK,      // rank.staminamax
    PSTAT_MELEE_POINTS,      // points.meleestaminamax
    PSTAT_MELEE_RANK,        // rank.meleestaminamax
    PSTAT_COUNT
} PlayerStatId;

typedef enum {
    PSERR_OK = 0,
    PSERR_READ,          // memory unreadable
    PSERR_NOT_LOADED,    // manager pointer or table not set up yet
    PSERR_NOT_FOUND,     // character or stat missing from its table
    PSERR_BAD_POINTER,   // pointer chain left user memory
    PSERR_BAD_LAYOUT,    // table or pool header fails its sanity checks
    PSERR_GUID,          // physique record belongs to somebody else
    PSERR_VTABLE,        // stat object is not an int32 stat
    PSERR_RANGE          // current value outside what the game can produce
} PlayerStatsErr;

enum {
    PLAYER_ATTR_COUNT = 37,
    PLAYER_ATTR_HEALTH = 0,
    PLAYER_ATTR_STAMINA = 1,
    PLAYER_ATTR_MELEE_STAMINA = 2,
    PLAYER_ATTR_BODY_WEIGHT = 14,      // BodyWeight: 40/60/80/100 for weight 0..3
    PLAYER_ATTR_STRENGTH = 29,
    PLAYER_ATTR_STAMINA_B = 31,        // second saved copy of slot 1
    PLAYER_ATTR_MELEE_STAMINA_B = 32,  // second saved copy of slot 2
    PLAYER_MAX_ATTR_COUNT = 5
};

// Jason has 4 strength levels (0..3 -> body_value 0..12); Lucia has 5 (0..4 -> body_value 0..16).
// body_value = 4 * strength + weight, and top strength requires weight = 0 (out-of-range values
// such as 16 on Jason cause the game's Physique UI to fall back to Low).
#define PLAYER_MAX_MUSCLE_LEVEL_JASON    3
#define PLAYER_MAX_MUSCLE_PROGRESS_JASON 12
#define PLAYER_MAX_MUSCLE_LEVEL_LUCIA    4
#define PLAYER_MAX_MUSCLE_PROGRESS_LUCIA 16
#define PLAYER_MAX_CARDIO_LEVEL          3    // shown in game as 4/4
#define PLAYER_BODY_WEIGHT_LOW           40u
#define PLAYER_MAX_RANK                  100

typedef struct {
    bool (*read)(void *ctx, uint64_t addr, void *dst, size_t len);
    bool (*write)(void *ctx, uint64_t addr, const void *src, size_t len);
    void *ctx;
    uint64_t eboot_base;
} PlayerStatsMem;

typedef struct {
    PlayerStatsErr err;
    uint64_t cb_obj;
    uint64_t record;
    uint64_t controller;         // live CharacterPhysique controller (0 if not located)
    uint32_t char_guid;
    int32_t muscle_progress;
    int32_t weight_level;
    int32_t weight_points;
    int32_t muscle_level;
    int32_t muscle_points;
    int32_t cardio_level;
    int32_t cardio_points;
    int32_t focus_level;
    int32_t live_weight_level;   // controller +0x58
    int32_t live_muscle_level;   // controller +0x5C (drives in-game phone Physique display)
    int32_t live_body_value;     // controller +0x6C (4*strength + weight, drives live body/UI)
} PlayerPhysique;

typedef struct {
    PlayerStatsErr err;
    uint64_t obj;
    int32_t value;
} PlayerStatValue;

typedef struct {
    PlayerStatsErr err;
    uint64_t elem;
    uint32_t attrs[PLAYER_ATTR_COUNT];
} PlayerAttrs;

typedef struct {
    PlayerPhysique physique[PLAYER_COUNT];
    PlayerStatValue stats[PLAYER_COUNT][PSTAT_COUNT];
    PlayerAttrs attrs[PLAYER_COUNT];
} PlayerStatsSnapshot;

typedef struct {
    bool ok;
    uint32_t physique_written;  // characters, 2 when complete
    uint32_t stats_written;     // stat entries, 18 when complete
    uint32_t pchar_written;     // characters, 2 when complete
    uint32_t ped_rpc_ok;        // attribute calls the engine accepted, 5 when complete
    char error[192];
    PlayerStatsSnapshot before;
    PlayerStatsSnapshot after;
} PlayerMaxStatsResult;

const char *player_stats_err_name(PlayerStatsErr err);

// Three-part stat id hash used by the g_StatManager Swiss table.
uint32_t player_stats_hash_id(uint32_t h1, uint32_t h2, uint32_t h3);
// Int stats are stored XORed with the low half of their own address; the operation is its own inverse.
uint32_t player_stats_xor(uint32_t v, uint64_t val_addr);

// Read-only. Every entry carries its own error; returns true when all of them resolved cleanly.
bool player_stats_read(const PlayerStatsMem *mem, PlayerStatsSnapshot *out);

// Layers 1-3 for both characters. Validate every layer before the first write. If a write fails,
// stop and report partial progress in the counts and the after snapshot.
bool player_stats_apply_max_muscle_stamina(const PlayerStatsMem *mem, PlayerMaxStatsResult *out);

// True when every level and rank this feature sets is at its maximum in both characters.
bool player_stats_is_maxed(const PlayerStatsSnapshot *s);

// Both return the JSON length, or 0 if it does not fit in cap.
size_t player_stats_snapshot_json(const PlayerStatsSnapshot *s, char *out, size_t cap);
size_t player_stats_result_json(const PlayerMaxStatsResult *r, char *out, size_t cap);

// --- Layer 4: one engine call per attribute on the active ped ---
//
// The cave acknowledges a command even when it skipped the call (game left free roam, or a newer
// command replaced it), so an acknowledgement alone proves nothing. The caller pre-loads the RPC
// return slot with PLAYER_RANK_RET_PENDING; if that value is still there, the call never ran.
#define PLAYER_RANK_RET_PENDING UINT64_C(0x5EED5EED00000000)

typedef enum {
    RANK_SEQ_IDLE = 0,
    RANK_SEQ_RUNNING,
    RANK_SEQ_DONE,
    RANK_SEQ_REFUSED,   // the engine rejected the ped
    RANK_SEQ_TIMEOUT
} PlayerRankPhase;

typedef struct {
    PlayerRankPhase phase;
    bool in_flight;
    uint32_t idx;       // attributes accepted so far
    uint64_t ped;
    uint64_t deadline_us;
} PlayerRankSeq;

void player_rank_seq_start(PlayerRankSeq *q, uint64_t now_us, uint64_t timeout_us);
// Call once the cave has acknowledged the latest command; `ret` is the RPC return slot.
void player_rank_seq_ack(PlayerRankSeq *q, uint64_t ret);
// Yields the next call for `ped`, or false when there is nothing to send. Starts over if the player
// switched character part way through, so one ped always gets the full set.
bool player_rank_seq_next(PlayerRankSeq *q, uint64_t ped, int32_t *out_attr, int32_t *out_rank);
void player_rank_seq_tick(PlayerRankSeq *q, uint64_t now_us);

#endif
