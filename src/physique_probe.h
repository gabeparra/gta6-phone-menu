#ifndef PHYSIQUE_PROBE_H
#define PHYSIQUE_PROBE_H

// Portable core of the GTA VI physique probe: hash tables, the read-only
// wardrobe catalog walker, the heap hit clusterer, the float-layout
// extractor, and the reversible patch journal. No PS5 headers: every memory
// access goes through PhysMem so the whole file is exercised by host tests.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---------------------------------------------------------------------------
// Target and verified layout facts (PPSA38500 01.002.001)
// ---------------------------------------------------------------------------
#define PHYS_TITLE_ID        "PPSA38500"
#define PHYS_VERSION_STR     "01.002.001"

// Version fingerprint: CheatTable function pointers (same check as the sibling
// gta6-phone-menu and gta6-flying-cars daemons).
#define PHYS_RVA_CHEAT_TABLE        UINT64_C(0x09ECE1D0)
#define PHYS_RVA_CHEAT_HEAL_REPAIR  UINT64_C(0x053775C0)
#define PHYS_RVA_CHEAT_WANTED_UP    UINT64_C(0x05377AC0)
#define PHYS_RVA_CHEAT_WANTED_DOWN  UINT64_C(0x05377D50)
#define PHYS_RVA_CHEAT_WEATHER      UINT64_C(0x053780C0)

// Wardrobe catalog manager globals and struct layouts. Offsets taken from the
// MIT-licensed bemfavivaEC807E52/gtavi-ps5-qol-payloads (mandy-face-only,
// mandy_patch_spec.h): rage_item_slot (0x30), rage_item (0x58),
// rage_tag_entry (0x18).
#define PHYS_RVA_SLOTS_CAP          UINT64_C(0x0E55FAF8) // u32 g_ItemSlotsCap
#define PHYS_RVA_SLOTS_COUNT        UINT64_C(0x0E55FAFC) // u32 g_ItemSlotsCount
#define PHYS_RVA_SLOTS_PTR          UINT64_C(0x0E55FB00) // ITEM_Slot *
#define PHYS_RVA_ITEM_SLOT_VTABLE   UINT64_C(0x0A2B38D0)

#define PHYS_SLOT_STRIDE            0x30u
#define PHYS_SLOT_OFF_VTABLE        0x00u // u64
#define PHYS_SLOT_OFF_ITEMS_COUNT   0x0Cu // u32
#define PHYS_SLOT_OFF_ITEMS_PTR     0x10u // u64 -> item[]
#define PHYS_SLOT_OFF_IS_LOADED     0x28u // u8

#define PHYS_ITEM_STRIDE            0x58u
#define PHYS_ITEM_OFF_ID            0x00u // u32
#define PHYS_ITEM_OFF_PARENT        0x04u // u32
#define PHYS_ITEM_OFF_CATEGORY      0x18u // u32
#define PHYS_ITEM_OFF_TAGS_PTR      0x30u // u64 -> tag_entry[]
#define PHYS_ITEM_OFF_TAGS_COUNT    0x38u // u16

#define PHYS_TAG_STRIDE             0x18u
#define PHYS_TAG_OFF_KEY            0x00u // u32
#define PHYS_TAG_OFF_VALUES_CNT     0x0Cu // u32
#define PHYS_TAG_OFF_VALUES_PTR     0x10u // u64 -> u32[]

// Hard bounds applied to everything read from the game.
#define PHYS_MAX_SLOTS              64u
#define PHYS_MAX_ITEMS_PER_SLOT     65536u
#define PHYS_MAX_TAGS_PER_ITEM      256u
#define PHYS_MAX_VALUES_PER_TAG     8u
#define PHYS_CATALOG_READ_BUDGET    600000u
#define PHYS_MAX_CATALOG_MATCHES    2048u

// Tag keys (joaat of the tag name where the name is known).
#define PHYS_TAG_BODYSHAPE_PRIMARY   UINT32_C(0x36313cc7) // joaat("bodyshapeprimary")
#define PHYS_TAG_BODYSHAPE_SECONDARY UINT32_C(0x02484ea6) // joaat("bodyshapesecondary")
#define PHYS_TAG_BODYSHAPE_TERTIARY  UINT32_C(0x6b3fb5a6) // joaat("bodyshapetertiary")
#define PHYS_TAG_HEADSCALE           UINT32_C(0x179c8d5c) // sets gcheadscale (name unknown)
#define PHYS_TAG_UNKNOWN_63D3733D    UINT32_C(0x63d3733d)

// Jason body-shape preset ids (documented by NotHGM/save-garage).
#define PHYS_PRESET_JASON_STEP1     UINT32_C(0x1482ab9d)
#define PHYS_PRESET_JASON_STEP2     UINT32_C(0x9e9bf050)
#define PHYS_PRESET_JASON_STEP3     UINT32_C(0x4ff4c8c7)
#define PHYS_PRESET_JASON_STOCK     UINT32_C(0xdbb85268)
#define PHYS_PRESET_JASON_BUFF      UINT32_C(0x6bd43b17) // unused by any outfit

// ---------------------------------------------------------------------------
// Memory access
// ---------------------------------------------------------------------------
typedef struct {
    void *ctx;
    bool (*read)(void *ctx, uint64_t addr, void *dst, size_t len);
    bool (*write)(void *ctx, uint64_t addr, const void *src, size_t len);
    // Optional: brackets a burst of small reads so the host can cache pages.
    void (*bulk)(void *ctx, bool begin);
} PhysMem;

bool phys_valid_ptr(uint64_t p);
bool phys_valid_range(uint64_t addr, uint64_t len);

// ---------------------------------------------------------------------------
// Hash table
// ---------------------------------------------------------------------------
uint32_t phys_joaat(const char *s);

typedef enum {
    PHYS_KIND_MUSCLE_INPUT = 0, // rig input driven by a body control (muscle, fat or shape)
    PHYS_KIND_MUSCLE_CTRL  = 1, // control id = joaat("gcmuscle*")
    PHYS_KIND_HEADSCALE    = 2,
    PHYS_KIND_PRESET       = 3
} PhysHashKind;

#define PHYS_KIND_BODY_INPUT PHYS_KIND_MUSCLE_INPUT

#define PHYS_MUSCLE_COUNT 14u
#define PHYS_NO_MUSCLE    0xFFu
#define PHYS_BODY_COUNT   36u
#define PHYS_NO_BODY      0xFFu

typedef enum {
    PHYS_BGROUP_CHEST = 0,
    PHYS_BGROUP_BELLY,
    PHYS_BGROUP_HIPS,
    PHYS_BGROUP_LEGS,
    PHYS_BGROUP_ARMS,
    PHYS_BGROUP_BACK,
    PHYS_BGROUP_COUNT
} PhysBodyGroup;

typedef enum {
    PHYS_BCAT_SHAPE  = 0,
    PHYS_BCAT_FAT    = 1,
    PHYS_BCAT_MUSCLE = 2
} PhysBodyCat;

typedef struct {
    const char *key;    // "belly_fat", "hip_width", "chest_muscle", ...
    const char *label;  // "Belly Fat", "Hip Width", "Chest Muscle", ...
    uint8_t group;      // PhysBodyGroup
    uint8_t cat;        // PhysBodyCat
    uint8_t muscle;     // 0..13 when cat == PHYS_BCAT_MUSCLE, PHYS_NO_MUSCLE otherwise
    uint32_t more_hash; // positive rig-input hash (always non-zero)
    uint32_t less_hash; // opposing ("less") rig-input hash, or 0 for single-input controls
} PhysBodyControl;

typedef struct {
    uint32_t hash;
    uint8_t kind;      // PhysHashKind
    uint8_t muscle;    // 0..13 for muscle kinds, PHYS_NO_MUSCLE otherwise
    uint8_t control;   // 0..35 for body controls (muscle/fat/shape), PHYS_NO_BODY otherwise
    uint8_t is_neg;    // 1 for an opposing ("less") rig input, 0 otherwise
    const char *name;  // "gcmuscleback", "belly_fat", "gcheadscale", "jason_stock", ...
    const char *role;  // "rig_input", "control_id", "rig_input_neg", "preset"
} PhysHashDef;

#define PHYS_HASH_DEF_MAX 96u

size_t phys_hash_defs(const PhysHashDef **out);
int phys_hash_lookup(uint32_t hash); // index into phys_hash_defs or -1
const char *phys_muscle_name(unsigned muscle);       // "gcmusclechest"
const char *phys_muscle_short_name(unsigned muscle); // "chest"
// Muscle index for a short ("chest") or full ("gcmusclechest") name, case
// insensitive. -1 when unknown.
int phys_muscle_find(const char *name);
size_t phys_body_controls(const PhysBodyControl **out);
const PhysBodyControl *phys_body_control(unsigned ctrl);
const char *phys_body_group_name(unsigned group);
const char *phys_body_group_label(unsigned group);
const char *phys_body_cat_name(unsigned cat);
// Body control index (0..35) for a canonical key ("belly_fat", "chest_muscle")
// or legacy muscle name ("chest", "gcmusclechest", "muffin", "upperarm"), case
// insensitive. -1 when unknown.
int phys_body_find(const char *name);
bool phys_is_jason_preset(uint32_t hash);
bool phys_is_bodyshape_tag(uint32_t key);

// ---------------------------------------------------------------------------
// Wardrobe catalog probe (read-only)
// ---------------------------------------------------------------------------
enum {
    PHYS_MATCH_TAG_KEY   = 1, // tag key is one of the body-shape keys
    PHYS_MATCH_TAG_VALUE = 2, // some other tag holds a Jason preset id
    PHYS_MATCH_ITEM_ID   = 3  // the item id or parent is a Jason preset id
};

typedef struct {
    uint64_t item_addr;
    uint64_t tag_addr;    // 0 for PHYS_MATCH_ITEM_ID
    uint64_t value_addr;  // 0 when the tag has no readable value
    uint32_t slot_idx;
    uint32_t item_idx;
    uint32_t item_id;
    uint32_t category;
    uint32_t tag_key;
    uint32_t orig_val;    // value seen by the probe
    uint32_t cur_val;     // refreshed on demand
    uint16_t value_idx;
    uint16_t values_cnt;
    uint8_t kind;
} PhysCatalogMatch;

typedef struct {
    bool scanned;
    bool truncated;        // more matches than PHYS_MAX_CATALOG_MATCHES
    bool budget_exhausted; // stopped at PHYS_CATALOG_READ_BUDGET reads
    uint64_t slots_ptr;
    uint32_t slots_count;  // raw count read from the game
    uint32_t slots_walked;
    uint32_t slots_loaded;
    uint32_t slots_skipped;
    uint32_t items_seen;
    uint32_t tags_seen;
    uint32_t reads;
    uint32_t read_failures;
    uint32_t match_total;
    uint32_t match_count;
    uint32_t primary_tags;  // values under bodyshapeprimary
    uint32_t primary_stock; // ... equal to PHYS_PRESET_JASON_STOCK
    uint32_t primary_buff;  // ... equal to PHYS_PRESET_JASON_BUFF (leftover)
    char error[96];
    PhysCatalogMatch matches[PHYS_MAX_CATALOG_MATCHES];
} PhysCatalog;

// Walks eboot + PHYS_RVA_SLOTS_PTR. Never writes. Returns false (with
// out->error set) when the catalog globals themselves cannot be read.
bool phys_catalog_probe(const PhysMem *mem, uint64_t eboot_base, PhysCatalog *out);
void phys_catalog_refresh(const PhysMem *mem, PhysCatalog *cat, uint32_t first, uint32_t count);

// ---------------------------------------------------------------------------
// Reversible patch journal
// ---------------------------------------------------------------------------
enum {
    PHYS_JK_CATALOG   = 1,
    PHYS_JK_FLOAT     = 2, // muscle float slots
    PHYS_JK_BODY      = 4, // fat & shape float slots
    PHYS_JK_ANY_FLOAT = (PHYS_JK_FLOAT | PHYS_JK_BODY),
    PHYS_JK_ALL       = (PHYS_JK_CATALOG | PHYS_JK_FLOAT | PHYS_JK_BODY)
};

typedef struct {
    uint64_t addr;
    uint64_t guard_addr; // optional u32 that must still hold guard_val
    uint32_t guard_val;
    uint32_t orig;
    uint32_t written;
    uint8_t kind;
    uint8_t active;
} PhysJournalEntry;

#define PHYS_MAX_JOURNAL 34816u

typedef struct {
    uint32_t count;
    uint32_t stale_total;
    PhysJournalEntry e[PHYS_MAX_JOURNAL];
} PhysJournal;

typedef enum {
    PHYS_W_OK = 0,     // memory now holds the requested value
    PHYS_W_UNCHANGED,  // it already did
    PHYS_W_STALE,      // the game changed the bytes (or the guard); not touched
    PHYS_W_IO,         // read, write or verify failed
    PHYS_W_FULL        // journal full; not touched
} PhysWriteResult;

typedef struct {
    uint32_t targeted;
    uint32_t written;
    uint32_t unchanged;
    uint32_t stale;
    uint32_t failed;
} PhysApplyStats;

void phys_journal_init(PhysJournal *j);
// Compare-and-swap a u32 through the journal. `orig` is the value the probe
// recorded; the original is journaled before the first write. Writing `orig`
// back retires the entry.
PhysWriteResult phys_journal_set(PhysJournal *j, const PhysMem *mem, uint8_t kind,
                                 uint64_t addr, uint32_t orig, uint32_t new_val,
                                 uint64_t guard_addr, uint32_t guard_val);
// Restores every active entry of the given kinds whose bytes still equal what
// this journal wrote. Entries the game has since changed are dropped untouched.
void phys_journal_restore(PhysJournal *j, const PhysMem *mem, unsigned kind_mask,
                          PhysApplyStats *st);
uint32_t phys_journal_active(const PhysJournal *j, unsigned kind_mask);

// Swaps bodyshapeprimary values: stock (0xdbb85268) -> buff (0x6bd43b17) when
// `buff`, otherwise back. With `fix_leftover` and !buff, values that were
// already 0x6bd43b17 when probed (a previous instance died without restoring)
// are also set to stock.
void phys_preset_apply(PhysCatalog *cat, PhysJournal *j, const PhysMem *mem,
                       bool buff, bool fix_leftover, PhysApplyStats *st);
uint32_t phys_preset_eligible(const PhysCatalog *cat);

// ---------------------------------------------------------------------------
// Heap scan
// ---------------------------------------------------------------------------
#define PHYS_SCAN_CHUNK            0x10000u
#define PHYS_MAX_HITS              131072u
#define PHYS_CLUSTER_WINDOW        768u
#define PHYS_CLUSTER_MAX_GAP       192u
#define PHYS_CLUSTER_MIN_DISTINCT  4u
#define PHYS_PRESET_NEAR           256u
#define PHYS_PRESET_MIN_FLOATS     4u
#define PHYS_MAX_CLUSTERS          512u
#define PHYS_MAX_CLUSTER_MEMBERS   192u // a 768-byte window holds at most 192 aligned u32
#define PHYS_MAX_PRESET_HITS       64u
#define PHYS_MAX_PRESET_EVALS      4096u
#define PHYS_MAX_FLOAT_SLOTS       32768u
#define PHYS_LAYOUT_MAX_DELTA      512
#define PHYS_DEFAULT_SCAN_BYTES    (UINT64_C(1024) * 1024u * 1024u)
#define PHYS_DEFAULT_SCAN_MS       30000u

typedef struct {
    uint64_t addr;
    uint16_t def; // index into phys_hash_defs
} PhysHit;

typedef struct {
    int16_t delta;       // float_addr = hash_addr + delta
    uint16_t total;      // members of this kind in the cluster
    uint16_t compatible; // value at delta is 0.0 or within [1e-4, 1.0]
    uint16_t nonzero;    // ... and not 0.0
    bool verified;       // compatible == total and nonzero >= 4
} PhysFloatLayout;

typedef struct {
    uint16_t off; // from the cluster address
    uint16_t def;
} PhysClusterMember;

typedef struct {
    uint64_t addr;  // first hit
    uint32_t span;  // first hit .. end of last hit
    uint16_t distinct_muscles;
    uint16_t member_count;
    bool near_preset;
    uint32_t preset_hash;
    uint64_t preset_addr;
    PhysFloatLayout layout[2]; // [PHYS_KIND_MUSCLE_INPUT], [PHYS_KIND_MUSCLE_CTRL]
    uint32_t slot_first;
    uint32_t slot_count;
    PhysClusterMember members[PHYS_MAX_CLUSTER_MEMBERS];
} PhysCluster;

typedef struct {
    uint64_t hash_addr;
    uint64_t float_addr;
    uint32_t hash;
    uint32_t orig_bits;
    uint16_t cluster;
    uint16_t def;
} PhysFloatSlot;

typedef struct {
    uint64_t addr;
    uint32_t hash;
    bool near_muscle;          // a gcmuscle* hash within PHYS_PRESET_NEAR bytes
    uint16_t plausible_floats; // floats in [0.5, 1.0] within PHYS_PRESET_NEAR bytes
} PhysPresetHit;

typedef struct {
    PhysHit *hits;
    uint32_t hit_cap;
    uint32_t hit_count;
    uint8_t filter[8192];

    bool scanned;
    bool complete;       // reached the end of the region list
    bool stopped_bytes;
    bool stopped_time;
    bool stopped_hits;   // hit list full
    bool aborted;
    uint32_t pass;
    uint64_t start_addr;
    uint64_t next_addr;  // where a continue pass resumes (0 when complete)
    uint64_t bytes_scanned;
    uint32_t regions_total;
    uint32_t regions_scanned;
    uint32_t elapsed_ms;
    uint32_t def_counts[PHYS_HASH_DEF_MAX];

    uint32_t cluster_total;
    uint32_t cluster_count;
    uint32_t verified_clusters;
    uint32_t preset_raw_total;   // every Jason preset id seen
    uint32_t preset_total;       // ... that qualified (near muscle hashes or floats)
    uint32_t preset_count;       // stored
    uint32_t slot_count;
    bool slots_truncated;

    PhysCluster clusters[PHYS_MAX_CLUSTERS];
    PhysPresetHit presets[PHYS_MAX_PRESET_HITS];
    PhysFloatSlot slots[PHYS_MAX_FLOAT_SLOTS];
} PhysHeap;

typedef struct {
    uint64_t start;
    uint64_t end;
} PhysRegion;

typedef struct {
    void *ctx;
    // Fills buf[0..len) with the bytes at addr (zeros for unreadable holes) and
    // returns how many bytes were really read. May set *next past addr + len to
    // skip a span it knows is unreadable.
    size_t (*read_chunk)(void *ctx, uint64_t addr, uint8_t *buf, size_t len, uint64_t *next);
    uint64_t (*now_ms)(void *ctx);
    bool (*should_stop)(void *ctx); // optional
} PhysScanIo;

bool phys_heap_init(PhysHeap *h);
void phys_heap_free(PhysHeap *h);
void phys_heap_begin(PhysHeap *h, uint64_t start_addr);
// Records aligned u32 hash hits. Returns false once the hit list is full.
bool phys_heap_feed(PhysHeap *h, uint64_t addr, const uint8_t *buf, size_t len);
// Clusters the hits, evaluates preset hits and extracts float slots. Re-reads
// small windows through `mem`; never writes.
void phys_heap_finalize(PhysHeap *h, const PhysMem *mem);
// One bounded pass over `regions` (sorted in place). `chunk` must hold
// PHYS_SCAN_CHUNK bytes. Ends with phys_heap_finalize.
void phys_heap_scan(PhysHeap *h, PhysRegion *regions, size_t region_count,
                    const PhysScanIo *io, const PhysMem *mem, uint8_t *chunk,
                    uint64_t start_addr, uint64_t max_bytes, uint32_t max_ms);

#define PHYS_MUSCLE_SCALE_MIN 0.0f
#define PHYS_MUSCLE_SCALE_MAX 5.0f
#define PHYS_MUSCLE_VALUE_MIN 0.0f
#define PHYS_MUSCLE_VALUE_MAX 5.0f // every written float is clamped to this
#define PHYS_BODY_VALUE_MIN   (-5.0f) // dual-input controls accept negative values (drives "less")
#define PHYS_BODY_VALUE_MAX   5.0f

// Muscle indices into kMuscles / PhysHashDef.muscle (alphabetical by name,
// except biceps and triceps, which the game lists last).
enum {
    PHYS_M_BACK = 0, PHYS_M_BELLY, PHYS_M_BUTT, PHYS_M_CALF, PHYS_M_CHEST, PHYS_M_FOREARM,
    PHYS_M_HIP, PHYS_M_MUFFIN, PHYS_M_NECK, PHYS_M_SHOULDER, PHYS_M_THIGH, PHYS_M_UPPERARM,
    PHYS_M_BICEPS, PHYS_M_TRICEPS
};

// Unified body-control indices into kBodyControls (grouped by body zone).
enum {
    PHYS_B_CHEST_FAT = 0, PHYS_B_CHEST_MUSCLE, PHYS_B_BREAST_SIZE, PHYS_B_BREAST_HEIGHT,
    PHYS_B_BREAST_SPACING, PHYS_B_BREAST_ROUND, PHYS_B_CLEAVAGE, PHYS_B_CHEST_HEIGHT,
    PHYS_B_BELLY_FAT, PHYS_B_BELLY_MUSCLE, PHYS_B_BELLY_ROUND, PHYS_B_LOVE_HANDLES,
    PHYS_B_LOVE_HANDLES_MUSCLE,
    PHYS_B_HIP_FAT, PHYS_B_HIP_MUSCLE, PHYS_B_HIP_WIDTH, PHYS_B_HIP_HEIGHT,
    PHYS_B_BUTT_FAT, PHYS_B_BUTT_MUSCLE, PHYS_B_BUTT_SIZE,
    PHYS_B_THIGH_FAT, PHYS_B_THIGH_MUSCLE, PHYS_B_CALF_FAT, PHYS_B_CALF_MUSCLE,
    PHYS_B_SHOULDER_FAT, PHYS_B_SHOULDER_MUSCLE, PHYS_B_UPPER_ARM_FAT, PHYS_B_UPPER_ARM_MUSCLE,
    PHYS_B_BICEPS, PHYS_B_TRICEPS, PHYS_B_FOREARM_FAT, PHYS_B_FOREARM_MUSCLE,
    PHYS_B_BACK_FAT, PHYS_B_BACK_MUSCLE, PHYS_B_NECK_FAT, PHYS_B_NECK_MUSCLE
};

typedef enum {
    PHYS_MUSCLE_OK = 0,
    PHYS_MUSCLE_BAD_SCALE,    // scale or a target value outside its range (or NaN)
    PHYS_MUSCLE_NO_SLOTS,     // heap probe has no verified float layout
    PHYS_MUSCLE_NEED_CLUSTER, // slot list was truncated; a cluster must be named
    PHYS_MUSCLE_BAD_CLUSTER
} PhysMuscleResult;

// Sets every verified muscle float slot (or those of one cluster; -1 = all) to
// clamp(orig * scale, 0, 5.0). Always scales from the probed original. Leaves
// fat and shape slots untouched.
PhysMuscleResult phys_muscle_apply(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                   float scale, int cluster, PhysApplyStats *st);

// Sets every verified muscle float slot to target[muscle of that slot], each
// value in [0, 5.0]. Absolute, not relative to the original.
PhysMuscleResult phys_muscle_set(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                 const float target[PHYS_MUSCLE_COUNT], int cluster,
                                 PhysApplyStats *st);

// Sets only the verified float slots of one muscle (0..13) to `value` in
// [0, 5.0]; the other controls are not touched.
PhysMuscleResult phys_muscle_set_one(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                     unsigned muscle, float value, int cluster,
                                     PhysApplyStats *st);

// Fills target[] for a flat value=: every muscle gets `value`, except belly
// and muffin, which stay at 0.0 (lean waist) unless `include_waist`.
void phys_muscle_value_targets(float value, bool include_waist, float target[PHYS_MUSCLE_COUNT]);

// Curated "shredded" presets: big upper body, flat belly and muffin.
typedef struct {
    const char *name;  // "athletic", "bodybuilder", "hulk", "max"
    const char *label; // "Athletic", ...
    float v[PHYS_MUSCLE_COUNT];
} PhysMuscleTier;

#define PHYS_MUSCLE_TIER_COUNT 4u

size_t phys_muscle_tiers(const PhysMuscleTier **out);
const PhysMuscleTier *phys_muscle_tier_find(const char *name); // NULL when unknown

// Sets every verified float slot for controls present in `mask` (bit i = control i).
// Dual-input controls accept [-5.0, 5.0]: positive writes `more` and zeroes `less`;
// negative zeroes `more` and writes `-value` to `less`. Single-input controls accept [0.0, 5.0].
PhysMuscleResult phys_body_set_mask(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                    const float target[PHYS_BODY_COUNT], uint64_t mask,
                                    int cluster, PhysApplyStats *st);

// Sets a single body control (0..35) to `value`.
PhysMuscleResult phys_body_set_one(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                   unsigned ctrl, float value, int cluster,
                                   PhysApplyStats *st);

// Restores every verified float slot whose control category bit (1u << cat) is in
// `cat_mask` back to its exact probed original bits.
PhysMuscleResult phys_body_restore_cat(PhysHeap *h, PhysJournal *j, const PhysMem *mem,
                                       unsigned cat_mask, int cluster,
                                       PhysApplyStats *st);

// Curated fat presets: clean-room progression from lean/slim through chubby,
// heavy, plus-max, and ultra. Touches the 12 fat controls plus belly_round,
// hip_width and butt_size (leaving breast shape and all 14 muscles intact so
// muscle and fat tiers combine cleanly on both Jason and Lucia).
typedef struct {
    const char *name;  // "lean", "soft", "chubby", "heavy", "plus", "ultra"
    const char *label; // "Lean", "Soft", "Chubby", "Heavy", "Plus Max", "Ultra"
    uint64_t mask;     // which controls in v[] this tier commands
    float v[PHYS_BODY_COUNT];
} PhysFatTier;

#define PHYS_FAT_TIER_COUNT 6u

size_t phys_fat_tiers(const PhysFatTier **out);
const PhysFatTier *phys_fat_tier_find(const char *name); // NULL when unknown
uint64_t phys_fat_control_mask(void); // bitmask of the 12 fat controls
void phys_fat_value_targets(float value, float target[PHYS_BODY_COUNT]);

float phys_bits_to_float(uint32_t bits);
uint32_t phys_float_to_bits(float f);
// Bit test instead of isfinite(): the SDK's math.h macro trips -Werror on clang.
bool phys_float_finite(float f);

#endif
