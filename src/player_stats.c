#include "player_stats.h"
#include "gta6_offsets.h"
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// --- ScriptCharacterPhysique: save callback bucket -> ref pool -> closure -> record ---
#define PHYS_BUCKET_STRIDE   0x28u
#define PHYS_BUCKET_MAX      256u
#define PHYS_BUCKET_REF_OFF  0x20u
#define POOL_HDR_OFF         0x15A0u
#define POOL_HDR_STRIDE      0x40u
#define POOL_ARR_OFF         0x08u
#define POOL_ELEM_SIZE_OFF   0x14u
#define REF_PTR_MASK         UINT64_C(0x00FFFFFFFFFFFFFF) // top byte is a refcount
#define CB_CLOSURE_OFF       0x28u
#define CLOSURE_INNER_OFF    0x08u
#define INNER_RECORD_OFF     0x28u

#define REC_GUID             0x08u
#define REC_MUSCLE_PROGRESS  0x0Cu
#define REC_WEIGHT_LEVEL     0x10u
#define REC_WEIGHT_POINTS    0x14u
#define REC_MUSCLE_LEVEL     0x1Cu
#define REC_MUSCLE_POINTS    0x20u
#define REC_CARDIO_LEVEL     0x28u
#define REC_CARDIO_POINTS    0x2Cu
#define REC_FOCUS_LEVEL      0x34u
#define REC_SIZE             0x38u

// Live CharacterPhysique controller (referenced in the map immediately preceding the save records
// in the script heap, e.g. rec_jason - 0x60). Triple-checked by char_guid, stat_hash, and record
// back-pointer before reading or writing.
#define CTRL_SCAN_BACK       0x180u
#define CTRL_GUID_OFF        0x0Cu
#define CTRL_STAT_HASH_OFF   0x14u
#define CTRL_RECORD_OFF      0x50u
#define CTRL_WEIGHT_OFF      0x58u
#define CTRL_MUSCLE_OFF      0x5Cu
#define CTRL_BODY_VALUE_OFF  0x6Cu
#define CTRL_SIZE            0x70u

// --- g_StatManager Swiss table ---
#define SWISS_WIDTH          16u
#define SWISS_EMPTY_BIT      0x80u
#define STAT_NGROUPS_OFF     0x18u
#define STAT_TABLE_OFF       0x20u
#define STAT_GROUP_SIZE      0x190u
#define STAT_ENTRY_SIZE      24u
#define STAT_MAX_GROUPS      65536u
// The live table sits at 73% load, where probes end within a group or two. The cap only stops a
// corrupt table from turning one lookup into 65536 remote reads.
#define STAT_MAX_PROBE       512u
#define STAT_VALUE_OFF       0x18u
#define STAT_MAX_LEVELDOWNS  1000000

// --- g_PlayerCharacterManager Swiss table ---
#define PCHAR_NGROUPS_OFF    0x148u
#define PCHAR_TABLE_OFF      0x150u
#define PCHAR_MAX_GROUPS     64u
#define PCHAR_GROUP_SIZE     0x1710u
#define PCHAR_ENTRY_SIZE     0x170u
#define PCHAR_ATTRS_OFF      0xB0u

#define JOAAT_CURRENTLEVEL    UINT32_C(0x29BF0DEE)
#define JOAAT_NUMLEVELUPS     UINT32_C(0x6A2101EE)
#define JOAAT_NUMLEVELDOWNS   UINT32_C(0xBC5BFE69)
#define JOAAT_POINTS          UINT32_C(0x87F41B44)
#define JOAAT_RANK            UINT32_C(0xE118B47E)
#define JOAAT_MUSCLE          UINT32_C(0xBA36579A)
#define JOAAT_WEIGHT          UINT32_C(0x9C0E774C)
#define JOAAT_CARDIO          UINT32_C(0x151FA137)
#define JOAAT_STAMINAMAX      UINT32_C(0xBCE54899)
#define JOAAT_MELEESTAMINAMAX UINT32_C(0x5370CE85)

typedef struct {
    const char *name;
    const char *json_key;
    uint64_t save_key;    // physique save callback bucket key
    uint32_t char_guid;   // physique record owner
    uint32_t stat_hash;   // joaat("charjason") / joaat("charlucia")
    uint32_t pchar_hash;  // g_PlayerCharacterManager key
    int32_t max_muscle_level;
    int32_t max_muscle_progress;
} PlayerIds;

static const PlayerIds kPlayers[PLAYER_COUNT] = {
    [PLAYER_JASON] = { "Jason", "jason", UINT64_C(0x9FC29911CF4F0083),
                       UINT32_C(0x072B3FF4), UINT32_C(0x25350E5C), UINT32_C(0x257E5BAC),
                       PLAYER_MAX_MUSCLE_LEVEL_JASON, PLAYER_MAX_MUSCLE_PROGRESS_JASON },
    [PLAYER_LUCIA] = { "Lucia", "lucia", UINT64_C(0xA941457304A59CCF),
                       UINT32_C(0xD058819F), UINT32_C(0xB3634B85), UINT32_C(0x2FE5AF54),
                       PLAYER_MAX_MUSCLE_LEVEL_LUCIA, PLAYER_MAX_MUSCLE_PROGRESS_LUCIA }
};

typedef struct {
    const char *name;
    uint32_t h1;
    uint32_t h2;
} StatDef;

static const StatDef kStats[PSTAT_COUNT] = {
    [PSTAT_MUSCLE_LEVEL]   = { "currentlevel_muscle",    JOAAT_CURRENTLEVEL,  JOAAT_MUSCLE },
    [PSTAT_MUSCLE_UPS]     = { "numlevelups_muscle",     JOAAT_NUMLEVELUPS,   JOAAT_MUSCLE },
    [PSTAT_MUSCLE_DOWNS]   = { "numleveldowns_muscle",   JOAAT_NUMLEVELDOWNS, JOAAT_MUSCLE },
    [PSTAT_WEIGHT_LEVEL]   = { "currentlevel_weight",    JOAAT_CURRENTLEVEL,  JOAAT_WEIGHT },
    [PSTAT_CARDIO_LEVEL]   = { "currentlevel_cardio",    JOAAT_CURRENTLEVEL,  JOAAT_CARDIO },
    [PSTAT_CARDIO_UPS]     = { "numlevelups_cardio",     JOAAT_NUMLEVELUPS,   JOAAT_CARDIO },
    [PSTAT_CARDIO_DOWNS]   = { "numleveldowns_cardio",   JOAAT_NUMLEVELDOWNS, JOAAT_CARDIO },
    [PSTAT_STAMINA_POINTS] = { "points_staminamax",      JOAAT_POINTS,        JOAAT_STAMINAMAX },
    [PSTAT_STAMINA_RANK]   = { "rank_staminamax",        JOAAT_RANK,          JOAAT_STAMINAMAX },
    [PSTAT_MELEE_POINTS]   = { "points_meleestaminamax", JOAAT_POINTS,        JOAAT_MELEESTAMINAMAX },
    [PSTAT_MELEE_RANK]     = { "rank_meleestaminamax",   JOAAT_RANK,          JOAAT_MELEESTAMINAMAX }
};

static const uint32_t kMaxAttrs[PLAYER_MAX_ATTR_COUNT] = {
    PLAYER_ATTR_STAMINA, PLAYER_ATTR_STAMINA_B,
    PLAYER_ATTR_MELEE_STAMINA, PLAYER_ATTR_MELEE_STAMINA_B,
    PLAYER_ATTR_STRENGTH
};

const char *player_stats_err_name(PlayerStatsErr err)
{
    switch (err) {
    case PSERR_OK:          return "ok";
    case PSERR_READ:        return "read failed";
    case PSERR_NOT_LOADED:  return "not loaded yet";
    case PSERR_NOT_FOUND:   return "not found";
    case PSERR_BAD_POINTER: return "bad pointer";
    case PSERR_BAD_LAYOUT:  return "unexpected layout";
    case PSERR_GUID:        return "character mismatch";
    case PSERR_VTABLE:      return "stat type mismatch";
    case PSERR_RANGE:       return "value out of range";
    }
    return "unknown";
}

// --- Memory helpers ---

static bool ptr_ok(uint64_t p)
{
    return p >= UINT64_C(0x10000) && p < UINT64_C(0x800000000000) && (p & 3u) == 0u;
}

static bool rd(const PlayerStatsMem *m, uint64_t addr, void *dst, size_t len)
{
    return m->read(m->ctx, addr, dst, len);
}

static bool wr_u32(const PlayerStatsMem *m, uint64_t addr, uint32_t v)
{
    return m->write && m->write(m->ctx, addr, &v, sizeof(v));
}

// Follows one pointer; a null pointer reports `null_err`.
static PlayerStatsErr rd_ptr(const PlayerStatsMem *m, uint64_t addr, uint64_t mask,
                             PlayerStatsErr null_err, uint64_t *out)
{
    uint64_t p = 0u;
    if (!rd(m, addr, &p, sizeof(p)))
        return PSERR_READ;
    p &= mask;
    if (p == 0u)
        return null_err;
    if (!ptr_ok(p))
        return PSERR_BAD_POINTER;
    *out = p;
    return PSERR_OK;
}

static uint32_t le32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static uint64_t le64(const uint8_t *p)
{
    uint64_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

// --- Layer 1: ScriptCharacterPhysique ---

static PlayerStatsErr find_physique_ref(const PlayerStatsMem *m, uint64_t key, uint32_t *out_ref)
{
    uint32_t cap = 0u;
    uint64_t arr = 0u;
    if (!rd(m, m->eboot_base + GTA6_RVA_PHYS_SAVE_MGR_CAP, &cap, sizeof(cap)))
        return PSERR_READ;
    if (cap == 0u)
        return PSERR_NOT_LOADED;
    PlayerStatsErr e = rd_ptr(m, m->eboot_base + GTA6_RVA_PHYS_SAVE_MGR_ARR, UINT64_MAX,
                              PSERR_NOT_LOADED, &arr);
    if (e != PSERR_OK)
        return e;
    if (cap > PHYS_BUCKET_MAX)
        cap = PHYS_BUCKET_MAX;
    for (uint32_t i = 0; i < cap; ++i) {
        uint8_t b[PHYS_BUCKET_STRIDE];
        if (!rd(m, arr + (uint64_t)i * PHYS_BUCKET_STRIDE, b, sizeof(b)))
            return PSERR_READ;
        if (le64(b) == key) {
            *out_ref = le32(b + PHYS_BUCKET_REF_OFF);
            return PSERR_OK;
        }
    }
    return PSERR_NOT_FOUND;
}

static PlayerStatsErr resolve_ref(const PlayerStatsMem *m, uint32_t ref, uint64_t *out_obj)
{
    uint32_t pool_idx = ref & 0xFu;
    uint32_t slot = (ref >> 4) & 0xFFFFu;
    uint64_t host = 0u, arr = 0u;
    PlayerStatsErr e = rd_ptr(m, m->eboot_base + GTA6_RVA_WORLD_POOL_HOST_PTR, UINT64_MAX,
                              PSERR_NOT_LOADED, &host);
    if (e != PSERR_OK)
        return e;
    uint64_t hdr = host + POOL_HDR_OFF + (uint64_t)pool_idx * POOL_HDR_STRIDE;
    e = rd_ptr(m, hdr + POOL_ARR_OFF, UINT64_MAX, PSERR_NOT_LOADED, &arr);
    if (e != PSERR_OK)
        return e;
    uint32_t elem_sz = 0u;
    if (!rd(m, hdr + POOL_ELEM_SIZE_OFF, &elem_sz, sizeof(elem_sz)))
        return PSERR_READ;
    if (elem_sz < 8u || elem_sz > 64u)
        return PSERR_BAD_LAYOUT;
    return rd_ptr(m, arr + (uint64_t)slot * elem_sz, REF_PTR_MASK, PSERR_BAD_POINTER, out_obj);
}

static void find_controller(const PlayerStatsMem *m, const PlayerIds *who, PlayerPhysique *p)
{
    p->controller = 0u;
    if (p->record <= CTRL_SCAN_BACK)
        return;
    uint64_t end = p->record & ~UINT64_C(7);
    uint64_t start = end - CTRL_SCAN_BACK;
    for (uint64_t a = start; a < end; a += 64u) {
        uint8_t chunk[64];
        size_t len = (end - a) < sizeof(chunk) ? (size_t)(end - a) : sizeof(chunk);
        if (!rd(m, a, chunk, len))
            continue;
        for (size_t off = 0; off + 8u <= len; off += 8u) {
            uint64_t cand = le64(chunk + off);
            if (!ptr_ok(cand) || (cand & 7u) != 0u)
                continue;
            uint8_t cbuf[CTRL_SIZE];
            if (!rd(m, cand, cbuf, sizeof(cbuf)))
                continue;
            if (le32(cbuf + CTRL_GUID_OFF) != who->char_guid ||
                le32(cbuf + CTRL_STAT_HASH_OFF) != who->stat_hash ||
                le64(cbuf + CTRL_RECORD_OFF) != p->record)
                continue;
            p->controller = cand;
            p->live_weight_level = (int32_t)le32(cbuf + CTRL_WEIGHT_OFF);
            p->live_muscle_level = (int32_t)le32(cbuf + CTRL_MUSCLE_OFF);
            p->live_body_value = (int32_t)le32(cbuf + CTRL_BODY_VALUE_OFF);
            return;
        }
    }
}

static void read_physique(const PlayerStatsMem *m, const PlayerIds *who, PlayerPhysique *p)
{
    uint32_t ref = 0u;
    uint64_t closure = 0u, inner = 0u;
    if ((p->err = find_physique_ref(m, who->save_key, &ref)) != PSERR_OK ||
        (p->err = resolve_ref(m, ref, &p->cb_obj)) != PSERR_OK ||
        (p->err = rd_ptr(m, p->cb_obj + CB_CLOSURE_OFF, UINT64_MAX, PSERR_BAD_POINTER, &closure)) != PSERR_OK ||
        (p->err = rd_ptr(m, closure + CLOSURE_INNER_OFF, UINT64_MAX, PSERR_BAD_POINTER, &inner)) != PSERR_OK ||
        (p->err = rd_ptr(m, inner + INNER_RECORD_OFF, UINT64_MAX, PSERR_BAD_POINTER, &p->record)) != PSERR_OK)
        return;

    uint8_t rec[REC_SIZE];
    if (!rd(m, p->record, rec, sizeof(rec))) {
        p->err = PSERR_READ;
        return;
    }
    p->char_guid = le32(rec + REC_GUID);
    p->muscle_progress = (int32_t)le32(rec + REC_MUSCLE_PROGRESS);
    p->weight_level = (int32_t)le32(rec + REC_WEIGHT_LEVEL);
    p->weight_points = (int32_t)le32(rec + REC_WEIGHT_POINTS);
    p->muscle_level = (int32_t)le32(rec + REC_MUSCLE_LEVEL);
    p->muscle_points = (int32_t)le32(rec + REC_MUSCLE_POINTS);
    p->cardio_level = (int32_t)le32(rec + REC_CARDIO_LEVEL);
    p->cardio_points = (int32_t)le32(rec + REC_CARDIO_POINTS);
    p->focus_level = (int32_t)le32(rec + REC_FOCUS_LEVEL);

    if (p->char_guid != who->char_guid)
        p->err = PSERR_GUID;
    else if (p->weight_level < 0 || p->weight_level > 3 ||
             p->muscle_level < 0 || p->muscle_level > 4 ||
             p->cardio_level < 0 || p->cardio_level > 4 ||
             p->focus_level < 0 || p->focus_level > 4)
        p->err = PSERR_RANGE;
    else
        find_controller(m, who, p);
}

// --- Layer 2: g_StatManager ---

static uint32_t hash_word(uint32_t h, uint32_t v)
{
    for (int shift = 0; shift < 32; shift += 8) {
        h += (uint32_t)(int32_t)(int8_t)(uint8_t)(v >> shift); // the engine sign-extends each byte
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

uint32_t player_stats_hash_id(uint32_t h1, uint32_t h2, uint32_t h3)
{
    return hash_word(hash_word(hash_word(0u, h1), h2), h3);
}

uint32_t player_stats_xor(uint32_t v, uint64_t val_addr)
{
    return v ^ (uint32_t)(val_addr & UINT64_C(0xFFFFFFFF));
}

typedef struct {
    PlayerStatsErr err;
    uint32_t ngroups;
    uint64_t tbl;
} StatTable;

static StatTable open_stat_table(const PlayerStatsMem *m)
{
    StatTable t = { PSERR_OK, 0u, 0u };
    uint64_t mgr = 0u;
    t.err = rd_ptr(m, m->eboot_base + GTA6_RVA_STAT_MANAGER_PTR, UINT64_MAX, PSERR_NOT_LOADED, &mgr);
    if (t.err != PSERR_OK)
        return t;
    if (!rd(m, mgr + STAT_NGROUPS_OFF, &t.ngroups, sizeof(t.ngroups))) {
        t.err = PSERR_READ;
        return t;
    }
    if (t.ngroups == 0u || t.ngroups > STAT_MAX_GROUPS || (t.ngroups & (t.ngroups - 1u)) != 0u) {
        t.err = PSERR_BAD_LAYOUT;
        return t;
    }
    t.err = rd_ptr(m, mgr + STAT_TABLE_OFF, UINT64_MAX, PSERR_NOT_LOADED, &t.tbl);
    return t;
}

static PlayerStatsErr find_stat(const PlayerStatsMem *m, const StatTable *t,
                                uint32_t h1, uint32_t h2, uint32_t h3, uint64_t *out_obj)
{
    uint32_t hv = player_stats_hash_id(h1, h2, h3);
    uint8_t tag = (uint8_t)(hv & 0x7Fu);
    uint32_t start = hv >> 7;
    uint32_t limit = t->ngroups < STAT_MAX_PROBE ? t->ngroups : STAT_MAX_PROBE;
    for (uint32_t step = 0; step < limit; ++step) {
        uint8_t grp[STAT_GROUP_SIZE];
        uint32_t g = (start + step) & (t->ngroups - 1u);
        if (!rd(m, t->tbl + (uint64_t)g * STAT_GROUP_SIZE, grp, sizeof(grp)))
            return PSERR_READ;
        bool has_empty = false;
        for (uint32_t i = 0; i < SWISS_WIDTH; ++i) {
            if (grp[i] & SWISS_EMPTY_BIT) {
                has_empty = true;
                continue;
            }
            const uint8_t *ent = grp + SWISS_WIDTH + i * STAT_ENTRY_SIZE;
            if (grp[i] == tag && le32(ent) == h1 && le32(ent + 4) == h2 && le32(ent + 8) == h3) {
                *out_obj = le64(ent + 16);
                return ptr_ok(*out_obj) ? PSERR_OK : PSERR_BAD_POINTER;
            }
        }
        if (has_empty)
            break;
    }
    return PSERR_NOT_FOUND;
}

static void read_stat(const PlayerStatsMem *m, const StatTable *t, const PlayerIds *who,
                      const StatDef *def, PlayerStatValue *out)
{
    out->err = t->err != PSERR_OK ? t->err
                                  : find_stat(m, t, def->h1, def->h2, who->stat_hash, &out->obj);
    if (out->err != PSERR_OK)
        return;
    uint64_t vtbl = 0u;
    uint32_t raw = 0u;
    uint64_t val_addr = out->obj + STAT_VALUE_OFF;
    if (!rd(m, out->obj, &vtbl, sizeof(vtbl)) || !rd(m, val_addr, &raw, sizeof(raw)))
        out->err = PSERR_READ;
    else if (vtbl != m->eboot_base + GTA6_RVA_STAT_INT_VTABLE)
        out->err = PSERR_VTABLE;
    else
        out->value = (int32_t)player_stats_xor(raw, val_addr);
}

// --- Layer 3: g_PlayerCharacterManager ---

static PlayerStatsErr read_attr_tables(const PlayerStatsMem *m, PlayerAttrs out[PLAYER_COUNT])
{
    uint64_t pcm = 0u, tbl = 0u;
    uint32_t ngroups = 0u;
    PlayerStatsErr e = rd_ptr(m, m->eboot_base + GTA6_RVA_PLAYER_CHAR_MGR_PTR, UINT64_MAX,
                              PSERR_NOT_LOADED, &pcm);
    if (e != PSERR_OK)
        return e;
    if (!rd(m, pcm + PCHAR_NGROUPS_OFF, &ngroups, sizeof(ngroups)))
        return PSERR_READ;
    if (ngroups == 0u || ngroups > PCHAR_MAX_GROUPS)
        return PSERR_BAD_LAYOUT;
    e = rd_ptr(m, pcm + PCHAR_TABLE_OFF, UINT64_MAX, PSERR_NOT_LOADED, &tbl);
    if (e != PSERR_OK)
        return e;

    for (uint32_t g = 0; g < ngroups; ++g) {
        uint64_t grp = tbl + (uint64_t)g * PCHAR_GROUP_SIZE;
        uint8_t ctrl[SWISS_WIDTH];
        if (!rd(m, grp, ctrl, sizeof(ctrl)))
            return PSERR_READ;
        for (uint32_t i = 0; i < SWISS_WIDTH; ++i) {
            if (ctrl[i] & SWISS_EMPTY_BIT)
                continue;
            uint64_t elem = grp + SWISS_WIDTH + (uint64_t)i * PCHAR_ENTRY_SIZE;
            uint32_t chash = 0u;
            if (!rd(m, elem, &chash, sizeof(chash)))
                return PSERR_READ;
            for (int c = 0; c < PLAYER_COUNT; ++c) {
                if (chash != kPlayers[c].pchar_hash || out[c].err != PSERR_NOT_FOUND)
                    continue;
                out[c].elem = elem;
                if (!rd(m, elem + PCHAR_ATTRS_OFF, out[c].attrs, sizeof(out[c].attrs)))
                    out[c].err = PSERR_READ;
                else if (out[c].attrs[PLAYER_ATTR_HEALTH] > 100u ||
                         out[c].attrs[PLAYER_ATTR_STAMINA] > 100u ||
                         out[c].attrs[PLAYER_ATTR_STRENGTH] > 100u)
                    out[c].err = PSERR_RANGE;
                else
                    out[c].err = PSERR_OK;
            }
        }
    }
    return PSERR_OK;
}

// --- Public snapshot & apply ---

bool player_stats_read(const PlayerStatsMem *mem, PlayerStatsSnapshot *out)
{
    memset(out, 0, sizeof(*out));
    StatTable t = open_stat_table(mem);
    for (int c = 0; c < PLAYER_COUNT; ++c) {
        read_physique(mem, &kPlayers[c], &out->physique[c]);
        for (int s = 0; s < PSTAT_COUNT; ++s)
            read_stat(mem, &t, &kPlayers[c], &kStats[s], &out->stats[c][s]);
        out->attrs[c].err = PSERR_NOT_FOUND;
    }
    PlayerStatsErr table_err = read_attr_tables(mem, out->attrs);

    bool ok = true;
    for (int c = 0; c < PLAYER_COUNT; ++c) {
        // Report why the walk stopped instead of "not found" for anyone it had not reached yet.
        if (table_err != PSERR_OK && out->attrs[c].err == PSERR_NOT_FOUND)
            out->attrs[c].err = table_err;
        ok = ok && out->physique[c].err == PSERR_OK && out->attrs[c].err == PSERR_OK;
        for (int s = 0; s < PSTAT_COUNT; ++s)
            ok = ok && out->stats[c][s].err == PSERR_OK;
    }
    return ok;
}

static bool levels_match(const PlayerStatValue *v, PlayerStatId ups, PlayerStatId downs, int max)
{
    if (v[ups].err != PSERR_OK)
        return false;
    if (v[downs].err == PSERR_NOT_FOUND)
        return v[ups].value == max;
    return v[downs].err == PSERR_OK && v[downs].value >= 0 && v[downs].value <= STAT_MAX_LEVELDOWNS &&
           v[ups].value == max + v[downs].value;
}

bool player_stats_is_maxed(const PlayerStatsSnapshot *s)
{
    for (int c = 0; c < PLAYER_COUNT; ++c) {
        const PlayerPhysique *p = &s->physique[c];
        const PlayerStatValue *v = s->stats[c];
        int32_t max_m = kPlayers[c].max_muscle_level;
        int32_t max_p = kPlayers[c].max_muscle_progress;
        if (p->err != PSERR_OK || p->muscle_level != max_m || p->muscle_progress != max_p ||
            p->weight_level != 0 || p->cardio_level != PLAYER_MAX_CARDIO_LEVEL)
            return false;
        if (p->controller != 0u &&
            (p->live_weight_level != 0 || p->live_muscle_level != max_m || p->live_body_value != max_p))
            return false;
        if (!levels_match(v, PSTAT_MUSCLE_UPS, PSTAT_MUSCLE_DOWNS, max_m) ||
            !levels_match(v, PSTAT_CARDIO_UPS, PSTAT_CARDIO_DOWNS, PLAYER_MAX_CARDIO_LEVEL) ||
            v[PSTAT_MUSCLE_LEVEL].err != PSERR_OK || v[PSTAT_MUSCLE_LEVEL].value != max_m ||
            v[PSTAT_WEIGHT_LEVEL].err != PSERR_OK || v[PSTAT_WEIGHT_LEVEL].value != 0 ||
            v[PSTAT_CARDIO_LEVEL].err != PSERR_OK || v[PSTAT_CARDIO_LEVEL].value != PLAYER_MAX_CARDIO_LEVEL)
            return false;
        for (int i = PSTAT_STAMINA_POINTS; i <= PSTAT_MELEE_RANK; ++i) {
            if (v[i].err != PSERR_OK || v[i].value != PLAYER_MAX_RANK)
                return false;
        }
        if (s->attrs[c].err != PSERR_OK || s->attrs[c].attrs[PLAYER_ATTR_BODY_WEIGHT] != PLAYER_BODY_WEIGHT_LOW)
            return false;
        for (int i = 0; i < PLAYER_MAX_ATTR_COUNT; ++i) {
            if (s->attrs[c].attrs[kMaxAttrs[i]] != PLAYER_MAX_RANK)
                return false;
        }
    }
    return true;
}

static void add_error(PlayerMaxStatsResult *r, const char *fmt, ...)
{
    size_t n = strlen(r->error);
    if (n > 0u && n + 3u < sizeof(r->error)) {
        memcpy(r->error + n, "; ", 3u);
        n += 2u;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->error + n, sizeof(r->error) - n, fmt, ap);
    va_end(ap);
}

static void apply_physique(const PlayerStatsMem *m, PlayerMaxStatsResult *r)
{
    for (int c = 0; c < PLAYER_COUNT; ++c) {
        uint64_t rec = r->before.physique[c].record;
        uint64_t ctrl = r->before.physique[c].controller;
        if (!wr_u32(m, rec + REC_MUSCLE_PROGRESS, (uint32_t)kPlayers[c].max_muscle_progress) ||
            !wr_u32(m, rec + REC_WEIGHT_LEVEL, 0u) ||
            !wr_u32(m, rec + REC_WEIGHT_POINTS, 0u) ||
            !wr_u32(m, rec + REC_MUSCLE_LEVEL, (uint32_t)kPlayers[c].max_muscle_level) ||
            !wr_u32(m, rec + REC_MUSCLE_POINTS, 0u) ||
            !wr_u32(m, rec + REC_CARDIO_LEVEL, PLAYER_MAX_CARDIO_LEVEL) ||
            !wr_u32(m, rec + REC_CARDIO_POINTS, 0u)) {
            add_error(r, "physique %s: write failed", kPlayers[c].name);
            return;
        }
        if (ctrl != 0u &&
            (!wr_u32(m, ctrl + CTRL_WEIGHT_OFF, 0u) ||
             !wr_u32(m, ctrl + CTRL_MUSCLE_OFF, (uint32_t)kPlayers[c].max_muscle_level) ||
             !wr_u32(m, ctrl + CTRL_BODY_VALUE_OFF, (uint32_t)kPlayers[c].max_muscle_progress))) {
            add_error(r, "physique %s controller: write failed", kPlayers[c].name);
            return;
        }
        r->physique_written++;
    }
}

static bool is_readonly_downs(int s)
{
    return s == PSTAT_MUSCLE_DOWNS || s == PSTAT_CARDIO_DOWNS;
}

static void prepare_stats(PlayerMaxStatsResult *r, int32_t target[PLAYER_COUNT][PSTAT_COUNT])
{
    for (int c = 0; c < PLAYER_COUNT; ++c) {
        const PlayerStatValue *v = r->before.stats[c];
        for (int s = 0; s < PSTAT_COUNT; ++s) {
            // A character that never lost a level may simply have no numleveldowns stat.
            if (v[s].err == PSERR_OK || (is_readonly_downs(s) && v[s].err == PSERR_NOT_FOUND))
                continue;
            add_error(r, "stats %s %s: %s", kPlayers[c].name, kStats[s].name,
                      player_stats_err_name(v[s].err));
            return;
        }
        int32_t m_downs = v[PSTAT_MUSCLE_DOWNS].err == PSERR_OK ? v[PSTAT_MUSCLE_DOWNS].value : 0;
        if (m_downs < 0 || m_downs > STAT_MAX_LEVELDOWNS) {
            add_error(r, "stats %s %s: %s", kPlayers[c].name, kStats[PSTAT_MUSCLE_DOWNS].name,
                      player_stats_err_name(PSERR_RANGE));
            return;
        }
        int32_t c_downs = v[PSTAT_CARDIO_DOWNS].err == PSERR_OK ? v[PSTAT_CARDIO_DOWNS].value : 0;
        if (c_downs < 0 || c_downs > STAT_MAX_LEVELDOWNS) {
            add_error(r, "stats %s %s: %s", kPlayers[c].name, kStats[PSTAT_CARDIO_DOWNS].name,
                      player_stats_err_name(PSERR_RANGE));
            return;
        }
        target[c][PSTAT_MUSCLE_LEVEL] = kPlayers[c].max_muscle_level;
        target[c][PSTAT_MUSCLE_UPS] = kPlayers[c].max_muscle_level + m_downs;
        target[c][PSTAT_WEIGHT_LEVEL] = 0;
        target[c][PSTAT_CARDIO_LEVEL] = PLAYER_MAX_CARDIO_LEVEL;
        // Keeps level == ups - downs, the way the game's own counters relate.
        target[c][PSTAT_CARDIO_UPS] = PLAYER_MAX_CARDIO_LEVEL + c_downs;
        target[c][PSTAT_STAMINA_POINTS] = PLAYER_MAX_RANK;
        target[c][PSTAT_STAMINA_RANK] = PLAYER_MAX_RANK;
        target[c][PSTAT_MELEE_POINTS] = PLAYER_MAX_RANK;
        target[c][PSTAT_MELEE_RANK] = PLAYER_MAX_RANK;
    }
}

static void apply_stats(const PlayerStatsMem *m, PlayerMaxStatsResult *r,
                        int32_t target[PLAYER_COUNT][PSTAT_COUNT])
{
    for (int c = 0; c < PLAYER_COUNT; ++c) {
        for (int s = 0; s < PSTAT_COUNT; ++s) {
            if (is_readonly_downs(s))
                continue;
            uint64_t val_addr = r->before.stats[c][s].obj + STAT_VALUE_OFF;
            if (!wr_u32(m, val_addr, player_stats_xor((uint32_t)target[c][s], val_addr))) {
                add_error(r, "stats %s %s: write failed", kPlayers[c].name, kStats[s].name);
                return;
            }
            r->stats_written++;
        }
    }
}

static void apply_attrs(const PlayerStatsMem *m, PlayerMaxStatsResult *r)
{
    for (int c = 0; c < PLAYER_COUNT; ++c) {
        uint64_t attrs = r->before.attrs[c].elem + PCHAR_ATTRS_OFF;
        if (!wr_u32(m, attrs + (uint64_t)PLAYER_ATTR_BODY_WEIGHT * 4u, PLAYER_BODY_WEIGHT_LOW)) {
            add_error(r, "attributes %s: write failed", kPlayers[c].name);
            return;
        }
        for (int i = 0; i < PLAYER_MAX_ATTR_COUNT; ++i) {
            if (!wr_u32(m, attrs + (uint64_t)kMaxAttrs[i] * 4u, PLAYER_MAX_RANK)) {
                add_error(r, "attributes %s: write failed", kPlayers[c].name);
                return;
            }
        }
        r->pchar_written++;
    }
}

bool player_stats_apply_max_muscle_stamina(const PlayerStatsMem *mem, PlayerMaxStatsResult *out)
{
    memset(out, 0, sizeof(*out));
    (void)player_stats_read(mem, &out->before);
    // The three saved copies must agree. An unreadable record in any layer means
    // the save may still be loading, so validate both characters before writing.
    int32_t target[PLAYER_COUNT][PSTAT_COUNT];
    for (int c = 0; c < PLAYER_COUNT; ++c) {
        if (out->before.physique[c].err != PSERR_OK)
            add_error(out, "physique %s: %s", kPlayers[c].name,
                      player_stats_err_name(out->before.physique[c].err));
        if (out->before.attrs[c].err != PSERR_OK)
            add_error(out, "attributes %s: %s", kPlayers[c].name,
                      player_stats_err_name(out->before.attrs[c].err));
    }
    prepare_stats(out, target);
    if (out->error[0]) {
        out->after = out->before;
        return false;
    }

    apply_physique(mem, out);
    if (!out->error[0]) apply_stats(mem, out, target);
    if (!out->error[0]) apply_attrs(mem, out);
    (void)player_stats_read(mem, &out->after);
    if (out->error[0] == '\0' && !player_stats_is_maxed(&out->after))
        add_error(out, "values did not stick");
    out->ok = out->error[0] == '\0';
    return out->ok;
}

// --- JSON ---

typedef struct {
    char *out;
    size_t cap;
    size_t len;
    bool overflow;
} JsonBuf;

static void jput(JsonBuf *j, const char *fmt, ...)
{
    if (j->overflow)
        return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(j->out + j->len, j->cap - j->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= j->cap - j->len)
        j->overflow = true;
    else
        j->len += (size_t)n;
}

static size_t jfinish(JsonBuf *j)
{
    if (j->overflow) {
        j->out[0] = '\0';
        return 0u;
    }
    return j->len;
}

static void json_snapshot(JsonBuf *j, const PlayerStatsSnapshot *s)
{
    static const uint32_t shown[] = { 0, 1, 2, 3, 14, 29, 30, 31, 32, 33 };
    jput(j, "{");
    for (int c = 0; c < PLAYER_COUNT; ++c) {
        const PlayerPhysique *p = &s->physique[c];
        jput(j, "%s\"%s\":{\"physique\":{\"status\":\"%s\",\"muscle_level\":%" PRId32
                ",\"muscle_progress\":%" PRId32 ",\"muscle_points\":%" PRId32
                ",\"cardio_level\":%" PRId32 ",\"cardio_points\":%" PRId32
                ",\"focus_level\":%" PRId32 ",\"weight_level\":%" PRId32 ",\"weight_points\":%" PRId32
                ",\"live_muscle\":%" PRId32 ",\"live_body\":%" PRId32
                ",\"callback\":\"0x%" PRIx64 "\",\"record\":\"0x%" PRIx64
                "\",\"controller\":\"0x%" PRIx64 "\"},\"stats\":{",
             c ? "," : "", kPlayers[c].json_key, player_stats_err_name(p->err),
             p->muscle_level, p->muscle_progress, p->muscle_points,
             p->cardio_level, p->cardio_points, p->focus_level, p->weight_level, p->weight_points,
             p->live_muscle_level, p->live_body_value,
             p->cb_obj, p->record, p->controller);
        for (int i = 0; i < PSTAT_COUNT; ++i) {
            const PlayerStatValue *v = &s->stats[c][i];
            if (v->err == PSERR_OK)
                jput(j, "%s\"%s\":%" PRId32, i ? "," : "", kStats[i].name, v->value);
            else
                jput(j, "%s\"%s\":\"%s\"", i ? "," : "", kStats[i].name, player_stats_err_name(v->err));
        }
        const PlayerAttrs *a = &s->attrs[c];
        jput(j, "},\"attrs\":{\"status\":\"%s\"", player_stats_err_name(a->err));
        for (size_t i = 0; i < sizeof(shown) / sizeof(shown[0]); ++i)
            jput(j, ",\"%" PRIu32 "\":%" PRIu32, shown[i], a->attrs[shown[i]]);
        jput(j, "}}");
    }
    jput(j, "}");
}

size_t player_stats_snapshot_json(const PlayerStatsSnapshot *s, char *out, size_t cap)
{
    if (cap == 0u)
        return 0u;
    JsonBuf j = { out, cap, 0u, false };
    json_snapshot(&j, s);
    return jfinish(&j);
}

size_t player_stats_result_json(const PlayerMaxStatsResult *r, char *out, size_t cap)
{
    if (cap == 0u)
        return 0u;
    JsonBuf j = { out, cap, 0u, false };
    jput(&j, "{\"ok\":%s,\"error\":\"%s\",\"counts\":{\"physique_written\":%" PRIu32
             ",\"stats_written\":%" PRIu32 ",\"pchar_written\":%" PRIu32 ",\"ped_rpc_ok\":%" PRIu32
             "},\"before\":",
         r->ok ? "true" : "false", r->error,
         r->physique_written, r->stats_written, r->pchar_written, r->ped_rpc_ok);
    json_snapshot(&j, &r->before);
    jput(&j, ",\"after\":");
    json_snapshot(&j, &r->after);
    jput(&j, "}\n");
    return jfinish(&j);
}

// --- Layer 4 sequencing ---

void player_rank_seq_start(PlayerRankSeq *q, uint64_t now_us, uint64_t timeout_us)
{
    memset(q, 0, sizeof(*q));
    q->phase = RANK_SEQ_RUNNING;
    q->deadline_us = now_us + timeout_us;
}

void player_rank_seq_ack(PlayerRankSeq *q, uint64_t ret)
{
    if (q->phase != RANK_SEQ_RUNNING || !q->in_flight)
        return;
    q->in_flight = false;
    if (ret == PLAYER_RANK_RET_PENDING)
        return; // acknowledged but skipped: next() sends the same attribute again
    if ((ret & 0xFFu) == 0u) {
        q->phase = RANK_SEQ_REFUSED;
        return;
    }
    if (++q->idx >= PLAYER_MAX_ATTR_COUNT)
        q->phase = RANK_SEQ_DONE;
}

bool player_rank_seq_next(PlayerRankSeq *q, uint64_t ped, int32_t *out_attr, int32_t *out_rank)
{
    if (q->phase != RANK_SEQ_RUNNING || q->in_flight || ped == 0u)
        return false;
    if (ped != q->ped) {
        q->ped = ped;
        q->idx = 0u;
    }
    q->in_flight = true;
    *out_attr = (int32_t)kMaxAttrs[q->idx];
    *out_rank = PLAYER_MAX_RANK;
    return true;
}

void player_rank_seq_tick(PlayerRankSeq *q, uint64_t now_us)
{
    if (q->phase == RANK_SEQ_RUNNING && now_us >= q->deadline_us)
        q->phase = RANK_SEQ_TIMEOUT;
}
