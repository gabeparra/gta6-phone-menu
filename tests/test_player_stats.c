#define _POSIX_C_SOURCE 200809L
#include "gta6_offsets.h"
#include "http_server.h"
#include "player_stats.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;
static int g_checks = 0;

#define EXPECT(cond, ...)                                                       \
    do {                                                                        \
        g_checks++;                                                             \
        if (!(cond)) {                                                          \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                \
            fprintf(stderr, __VA_ARGS__);                                       \
            fprintf(stderr, "\n");                                              \
            g_failures++;                                                       \
        }                                                                       \
    } while (0)

// --- Synthetic game process ---
//
// Sparse regions at the addresses, handles and starting values observed on a PS5 Pro running
// 01.002.001. Anything outside a region is unmapped, so a stray access fails like it would live.

#define EBOOT           UINT64_C(0x400000)
#define BUCKETS         UINT64_C(0x1033C2D720) // observed
#define BUCKET_COUNT    32u
#define POOL_HOST       UINT64_C(0x1018000000)
#define POOL_ARR        UINT64_C(0x1018100000)
#define POOL_ELEM       0x10u
#define CHAIN           UINT64_C(0x1022A26000)
#define RECORDS         UINT64_C(0xF000336A00)
#define REC_JASON       UINT64_C(0xF000336AB0) // observed
#define REC_LUCIA       UINT64_C(0xF000336B30) // observed
#define CTRLS           UINT64_C(0xF0003A8D80)
#define CTRL_LUCIA      UINT64_C(0xF0003A8DB0) // observed
#define CTRL_JASON      UINT64_C(0xF0003A8E50) // observed
#define STAT_MGR        UINT64_C(0x1006F44580) // observed
#define STAT_TBL        UINT64_C(0x10320E1050) // observed
#define STAT_OBJS       UINT64_C(0x101854F000)
#define PCM             UINT64_C(0x1029F00000)
#define PCM_TBL         UINT64_C(0x1029F57340) // observed
#define LUCIA_ATTRS     UINT64_C(0x1029F57400) // observed, group 0 slot 0
#define JASON_ATTRS     UINT64_C(0x1029F58B10) // observed, group 1 slot 0
#define STAT_GROUPS     2048u                  // observed

#define KEY_JASON       UINT64_C(0x9FC29911CF4F0083)
#define KEY_LUCIA       UINT64_C(0xA941457304A59CCF)
#define GUID_JASON      UINT32_C(0x072B3FF4)
#define GUID_LUCIA      UINT32_C(0xD058819F)
#define WHO_JASON       UINT32_C(0x25350E5C)
#define WHO_LUCIA       UINT32_C(0xB3634B85)

#define H_CURRENTLEVEL  UINT32_C(0x29BF0DEE)
#define H_UPS           UINT32_C(0x6A2101EE)
#define H_DOWNS         UINT32_C(0xBC5BFE69)
#define H_POINTS        UINT32_C(0x87F41B44)
#define H_RANK          UINT32_C(0xE118B47E)
#define H_MUSCLE        UINT32_C(0xBA36579A)
#define H_WEIGHT        UINT32_C(0x9C0E774C)
#define H_CARDIO        UINT32_C(0x151FA137)
#define H_FOCUS         UINT32_C(0xE391E9E5)
#define H_STAMINAMAX    UINT32_C(0xBCE54899)
#define H_MELEEMAX      UINT32_C(0x5370CE85)

enum { MAX_REGIONS = 16 };

typedef struct {
    uint64_t base;
    size_t size;
    uint8_t *data;
} Region;

typedef struct {
    Region r[MAX_REGIONS];
    int count;
    uint32_t reads;
    uint32_t writes;
    uint64_t fail_write_at; // 0 = never
    uint32_t stat_groups;
} Image;

static uint8_t *at(Image *im, uint64_t addr, size_t len)
{
    for (int i = 0; i < im->count; ++i) {
        Region *r = &im->r[i];
        if (addr >= r->base && addr + len <= r->base + r->size)
            return r->data + (addr - r->base);
    }
    return NULL;
}

static void map(Image *im, uint64_t base, size_t size)
{
    if (im->count >= MAX_REGIONS)
        abort();
    im->r[im->count++] = (Region){ base, size, calloc(1, size) };
}

static void put(Image *im, uint64_t addr, const void *src, size_t len)
{
    uint8_t *p = at(im, addr, len);
    if (!p) {
        fprintf(stderr, "test image: 0x%llx is unmapped\n", (unsigned long long)addr);
        abort();
    }
    memcpy(p, src, len);
}

static void put8(Image *im, uint64_t a, uint8_t v) { put(im, a, &v, 1); }
static void put32(Image *im, uint64_t a, uint32_t v) { put(im, a, &v, 4); }
static void put64(Image *im, uint64_t a, uint64_t v) { put(im, a, &v, 8); }

static uint32_t get32(Image *im, uint64_t a)
{
    uint32_t v;
    memcpy(&v, at(im, a, 4), 4);
    return v;
}

static bool im_read(void *ctx, uint64_t addr, void *dst, size_t len)
{
    Image *im = (Image *)ctx;
    uint8_t *p = at(im, addr, len);
    im->reads++;
    if (!p)
        return false;
    memcpy(dst, p, len);
    return true;
}

static bool im_write(void *ctx, uint64_t addr, const void *src, size_t len)
{
    Image *im = (Image *)ctx;
    uint8_t *p = at(im, addr, len);
    im->writes++;
    if (!p || addr == im->fail_write_at)
        return false;
    memcpy(p, src, len);
    return true;
}

static PlayerStatsMem mem_of(Image *im)
{
    return (PlayerStatsMem){ im_read, im_write, im, EBOOT };
}

static uint64_t entry_addr(uint32_t group, uint32_t slot)
{
    return STAT_TBL + (uint64_t)group * 0x190u + 0x10u + (uint64_t)slot * 24u;
}

static void put_entry(Image *im, uint32_t group, uint32_t slot, uint8_t tag,
                      uint32_t h1, uint32_t h2, uint32_t h3, uint64_t obj)
{
    uint64_t e = entry_addr(group, slot);
    put8(im, STAT_TBL + (uint64_t)group * 0x190u + slot, tag);
    put32(im, e, h1);
    put32(im, e + 4, h2);
    put32(im, e + 8, h3);
    put64(im, e + 16, obj);
}

static void set_stat(Image *im, uint64_t obj, int32_t v)
{
    put32(im, obj + 0x18, (uint32_t)v ^ (uint32_t)(obj + 0x18));
}

static int32_t get_stat(Image *im, uint64_t obj)
{
    return (int32_t)(get32(im, obj + 0x18) ^ (uint32_t)(obj + 0x18));
}

// Inserts the way the engine does: first free slot on the probe sequence.
static void add_stat(Image *im, uint32_t h1, uint32_t h2, uint32_t h3, uint64_t obj, int32_t v)
{
    uint32_t hv = player_stats_hash_id(h1, h2, h3);
    put64(im, obj, EBOOT + GTA6_RVA_STAT_INT_VTABLE);
    put32(im, obj + 0x08, h1);
    put32(im, obj + 0x0C, h2);
    put32(im, obj + 0x10, h3);
    put32(im, obj + 0x14, 0x200000u);
    set_stat(im, obj, v);
    for (uint32_t step = 0; step < im->stat_groups; ++step) {
        uint32_t g = ((hv >> 7) + step) & (im->stat_groups - 1u);
        for (uint32_t i = 0; i < 16u; ++i) {
            if (*at(im, STAT_TBL + (uint64_t)g * 0x190u + i, 1) & 0x80u) {
                put_entry(im, g, i, (uint8_t)(hv & 0x7Fu), h1, h2, h3, obj);
                return;
            }
        }
    }
    abort();
}

// Fills a whole group with other ids that carry the same 7-bit tag.
static void fill_group(Image *im, uint32_t group, uint8_t tag)
{
    for (uint32_t i = 0; i < 16u; ++i)
        put_entry(im, group, i, tag, 0x11110000u + i, 0x2222u, 0x3333u, STAT_OBJS);
}

typedef struct {
    uint32_t h1, h2;
    uint64_t jason, lucia;
    int32_t jv, lv;
} StatSeed;

static const StatSeed kSeeds[] = {
    { H_CURRENTLEVEL, H_MUSCLE,     UINT64_C(0x1018550120), UINT64_C(0x1018550100),  0,  0 },
    { H_UPS,          H_MUSCLE,     UINT64_C(0x1018550240), UINT64_C(0x1018550220),  0,  0 },
    { H_DOWNS,        H_MUSCLE,     UINT64_C(0x1018550360), UINT64_C(0x1018550340),  0,  0 },
    { H_CURRENTLEVEL, H_WEIGHT,     UINT64_C(0x10185501E0), UINT64_C(0x10185501C0),  2,  2 },
    { H_CURRENTLEVEL, H_CARDIO,     UINT64_C(0x1018550160), UINT64_C(0x1018550140),  0,  0 },
    { H_UPS,          H_CARDIO,     UINT64_C(0x1018550280), UINT64_C(0x1018550260),  0,  0 },
    { H_DOWNS,        H_CARDIO,     UINT64_C(0x10185503A0), UINT64_C(0x1018550380),  0,  0 },
    { H_POINTS,       H_STAMINAMAX, UINT64_C(0x1018550040), UINT64_C(0x101854FFC0), 60, 65 },
    { H_RANK,         H_STAMINAMAX, UINT64_C(0x101854FEC0), UINT64_C(0x101854FEA0), 60, 65 },
    { H_POINTS,       H_MELEEMAX,   UINT64_C(0x1018550080), UINT64_C(0x1018550060), 75, 75 },
    { H_RANK,         H_MELEEMAX,   UINT64_C(0x101854FF00), UINT64_C(0x101854FEE0), 75, 75 },
    { H_CURRENTLEVEL, H_FOCUS,      UINT64_C(0x10185501A0), UINT64_C(0x1018550180),  1,  0 }, // untouched
};

static void put_bucket(Image *im, uint32_t idx, uint64_t key, uint32_t ref)
{
    put64(im, BUCKETS + idx * 0x28u, key);
    put32(im, BUCKETS + idx * 0x28u + 0x20u, ref);
}

static void put_record(Image *im, uint64_t rec, uint32_t guid, int32_t focus)
{
    for (uint32_t off = 0; off < 0x80u; off += 4u)
        put32(im, rec + off, 0xC0DE0000u + off); // anything we must not touch
    put32(im, rec + 0x08, guid);
    put32(im, rec + 0x0C, 2);  // muscle_progress
    put32(im, rec + 0x10, 2);  // weight_level
    put32(im, rec + 0x14, 37); // weight_points
    put32(im, rec + 0x1C, 0);  // muscle_level
    put32(im, rec + 0x20, 11); // muscle_points
    put32(im, rec + 0x28, 0);  // cardio_level
    put32(im, rec + 0x2C, 7);  // cardio_points
    put32(im, rec + 0x34, (uint32_t)focus);
}

// handle -> pool[2] slot -> callback -> closure -> inner callback -> record
static void put_chain(Image *im, uint32_t ref, uint64_t chain, uint64_t rec)
{
    uint32_t slot = (ref >> 4) & 0xFFFFu;
    put64(im, POOL_ARR + (uint64_t)slot * POOL_ELEM, UINT64_C(0x0300000000000000) | chain);
    put64(im, chain + 0x28, chain + 0x100);
    put64(im, chain + 0x108, chain + 0x200);
    put64(im, chain + 0x228, rec);
}

static void put_pchar(Image *im, uint64_t elem, uint32_t hash, const uint32_t attrs[37])
{
    put32(im, elem, hash);
    put(im, elem + 0xB0, attrs, 37u * 4u);
}

static void image_init_groups(Image *im, uint32_t stat_groups)
{
    memset(im, 0, sizeof(*im));
    im->stat_groups = stat_groups;

    // Layer 1
    map(im, EBOOT + GTA6_RVA_PHYS_SAVE_MGR_CAP, 16);
    put32(im, EBOOT + GTA6_RVA_PHYS_SAVE_MGR_CAP, BUCKET_COUNT);
    put64(im, EBOOT + GTA6_RVA_PHYS_SAVE_MGR_ARR, BUCKETS);
    map(im, BUCKETS, BUCKET_COUNT * 0x28u);
    put_bucket(im, 0, UINT64_C(0x4F4C679CCC1A5BA0), 0xB0001852u);
    put_bucket(im, 3, KEY_JASON, 0xB00018F2u);
    put_bucket(im, 11, UINT64_C(0xC138306A54A03F6B), 0xB0001912u);
    put_bucket(im, 15, KEY_LUCIA, 0xB0001832u);
    map(im, EBOOT + GTA6_RVA_WORLD_POOL_HOST_PTR, 8);
    put64(im, EBOOT + GTA6_RVA_WORLD_POOL_HOST_PTR, POOL_HOST);
    map(im, POOL_HOST, 0x15A0u + 16u * 0x40u);
    put64(im, POOL_HOST + 0x15A0u + 2u * 0x40u + 0x08u, POOL_ARR);
    put32(im, POOL_HOST + 0x15A0u + 2u * 0x40u + 0x14u, POOL_ELEM);
    map(im, POOL_ARR, 0x200u * POOL_ELEM);
    map(im, CHAIN, 0x1000);
    put_chain(im, 0xB00018F2u, CHAIN, REC_JASON);
    put_chain(im, 0xB0001832u, CHAIN + 0x800, REC_LUCIA);
    map(im, RECORDS, 0x200);
    put32(im, RECORDS + 0x60, GUID_LUCIA);
    put64(im, RECORDS + 0x68, CTRL_LUCIA);
    put32(im, RECORDS + 0x70, GUID_JASON);
    put64(im, RECORDS + 0x80, CTRL_JASON);
    put_record(im, REC_JASON, GUID_JASON, 1);
    put_record(im, REC_LUCIA, GUID_LUCIA, 0);
    map(im, CTRLS, 0x200);
    put32(im, CTRL_JASON + 0x0C, GUID_JASON);
    put32(im, CTRL_JASON + 0x14, WHO_JASON);
    put64(im, CTRL_JASON + 0x50, REC_JASON);
    put32(im, CTRL_JASON + 0x58, 2); // live weight_level
    put32(im, CTRL_JASON + 0x5C, 0); // live muscle_level (stuck at Low)
    put32(im, CTRL_JASON + 0x6C, 0); // live body_value (stuck at Low)
    put32(im, CTRL_LUCIA + 0x0C, GUID_LUCIA);
    put32(im, CTRL_LUCIA + 0x14, WHO_LUCIA);
    put64(im, CTRL_LUCIA + 0x50, REC_LUCIA);
    put32(im, CTRL_LUCIA + 0x58, 2);
    put32(im, CTRL_LUCIA + 0x5C, 0);
    put32(im, CTRL_LUCIA + 0x6C, 0);

    // Layer 2
    map(im, EBOOT + GTA6_RVA_STAT_MANAGER_PTR, 8);
    put64(im, EBOOT + GTA6_RVA_STAT_MANAGER_PTR, STAT_MGR);
    map(im, STAT_MGR, 0x100);
    put32(im, STAT_MGR + 0x18, stat_groups);
    put64(im, STAT_MGR + 0x20, STAT_TBL);
    map(im, STAT_TBL, (size_t)stat_groups * 0x190u);
    for (uint32_t g = 0; g < stat_groups; ++g)
        for (uint32_t i = 0; i < 16u; ++i)
            put8(im, STAT_TBL + (uint64_t)g * 0x190u + i, 0x80u);
    map(im, STAT_OBJS, 0x2000);

    // Layer 3: real 37-slot tables (health 65, weight 40, strength 40, ...)
    static const uint32_t lucia[37] = {
        65, 65, 75, 50, 0, 0, 0, 0, 0, 50, 50, 0, 0, 50, 40, 50, 0, 0, 0, 50,
        50, 0, 0, 0, 100, 100, 100, 100, 1, 40, 65, 65, 75, 50, 2, 50, 0
    };
    uint32_t jason[37];
    memcpy(jason, lucia, sizeof(jason));
    jason[1] = jason[31] = 60;
    jason[3] = jason[33] = 75;
    map(im, EBOOT + GTA6_RVA_PLAYER_CHAR_MGR_PTR, 8);
    put64(im, EBOOT + GTA6_RVA_PLAYER_CHAR_MGR_PTR, PCM);
    map(im, PCM, 0x160);
    put32(im, PCM + 0x148, 2);
    put64(im, PCM + 0x150, PCM_TBL);
    map(im, PCM_TBL, 2u * 0x1710u);
    for (uint32_t i = 0; i < 16u; ++i) {
        put8(im, PCM_TBL + i, 0x80u);
        put8(im, PCM_TBL + 0x1710u + i, 0x80u);
    }
    put8(im, PCM_TBL, 0x2Au);
    put8(im, PCM_TBL + 0x1710u, 0x11u);
    put_pchar(im, PCM_TBL + 0x10u, UINT32_C(0x2FE5AF54), lucia);
    put_pchar(im, PCM_TBL + 0x1710u + 0x10u, UINT32_C(0x257E5BAC), jason);
    // A deleted slot that still holds Jason's key must be ignored.
    uint32_t stale[37] = { 0 };
    put8(im, PCM_TBL + 5u, 0xFEu);
    put_pchar(im, PCM_TBL + 0x10u + 5u * 0x170u, UINT32_C(0x257E5BAC), stale);
}

static void seed_stats(Image *im)
{
    for (size_t i = 0; i < sizeof(kSeeds) / sizeof(kSeeds[0]); ++i) {
        add_stat(im, kSeeds[i].h1, kSeeds[i].h2, WHO_JASON, kSeeds[i].jason, kSeeds[i].jv);
        add_stat(im, kSeeds[i].h1, kSeeds[i].h2, WHO_LUCIA, kSeeds[i].lucia, kSeeds[i].lv);
    }
}

static void image_init(Image *im)
{
    image_init_groups(im, STAT_GROUPS);
    seed_stats(im);
}

static void image_copy(Image *dst, const Image *src)
{
    *dst = *src;
    for (int i = 0; i < src->count; ++i) {
        dst->r[i].data = malloc(src->r[i].size);
        memcpy(dst->r[i].data, src->r[i].data, src->r[i].size);
    }
}

static void image_free(Image *im)
{
    for (int i = 0; i < im->count; ++i)
        free(im->r[i].data);
    im->count = 0;
}

static bool image_equal(const Image *a, const Image *b, const char *label)
{
    for (int i = 0; i < a->count; ++i) {
        for (size_t o = 0; o < a->r[i].size; ++o) {
            if (a->r[i].data[o] != b->r[i].data[o]) {
                fprintf(stderr, "%s: first difference at 0x%llx: %02x, want %02x\n", label,
                        (unsigned long long)(a->r[i].base + o), a->r[i].data[o], b->r[i].data[o]);
                return false;
            }
        }
    }
    return true;
}

enum { L_PHYS = 1, L_STATS = 2, L_ATTRS = 4, L_ALL = 7 };

// Writes the required end state by hand, independently of the code under test.
static void write_expected(Image *im, int layers, int32_t j_mups, int32_t l_mups,
                           int32_t j_cups, int32_t l_cups)
{
    const uint64_t recs[2] = { REC_JASON, REC_LUCIA };
    const uint64_t ctrls[2] = { CTRL_JASON, CTRL_LUCIA };
    const uint64_t attrs[2] = { JASON_ATTRS, LUCIA_ATTRS };
    const int32_t max_m[2] = { 3, 4 };
    const int32_t max_p[2] = { 12, 16 };
    for (int c = 0; c < 2; ++c) {
        if (layers & L_PHYS) {
            put32(im, recs[c] + 0x0C, (uint32_t)max_p[c]);
            put32(im, recs[c] + 0x10, 0);
            put32(im, recs[c] + 0x14, 0);
            put32(im, recs[c] + 0x1C, (uint32_t)max_m[c]);
            put32(im, recs[c] + 0x20, 0);
            put32(im, recs[c] + 0x28, 3);
            put32(im, recs[c] + 0x2C, 0);
            put32(im, ctrls[c] + 0x58, 0);
            put32(im, ctrls[c] + 0x5C, (uint32_t)max_m[c]);
            put32(im, ctrls[c] + 0x6C, (uint32_t)max_p[c]);
        }
        if (layers & L_ATTRS) {
            put32(im, attrs[c] + 1 * 4, 100);
            put32(im, attrs[c] + 2 * 4, 100);
            put32(im, attrs[c] + 14 * 4, 40);
            put32(im, attrs[c] + 29 * 4, 100);
            put32(im, attrs[c] + 31 * 4, 100);
            put32(im, attrs[c] + 32 * 4, 100);
        }
        if (layers & L_STATS) {
            const int32_t want[11] = {
                max_m[c], c == 0 ? j_mups : l_mups, -1, 0,
                3, c == 0 ? j_cups : l_cups, -1,
                100, 100, 100, 100
            };
            for (int s = 0; s < 11; ++s) {
                if (s != 2 && s != 6)
                    set_stat(im, c == 0 ? kSeeds[s].jason : kSeeds[s].lucia, want[s]);
            }
        }
    }
}

// Applies to `im` and requires the whole process image to change in exactly `layers`.
static PlayerMaxStatsResult apply_expect_full(Image *im, int layers,
                                              int32_t j_mups, int32_t l_mups,
                                              int32_t j_cups, int32_t l_cups, const char *label)
{
    Image want;
    image_copy(&want, im);
    write_expected(&want, layers, j_mups, l_mups, j_cups, l_cups);
    PlayerStatsMem m = mem_of(im);
    PlayerMaxStatsResult r;
    bool ok = player_stats_apply_max_muscle_stamina(&m, &r);
    EXPECT(ok == r.ok && ok == (layers == L_ALL), "%s: ok=%d error='%s'", label, ok, r.error);
    EXPECT(ok == (r.error[0] == '\0'), "%s: error text must match ok, got '%s'", label, r.error);
    EXPECT(r.physique_written == ((layers & L_PHYS) ? 2u : 0u), "%s: physique_written=%u", label, r.physique_written);
    EXPECT(r.stats_written == ((layers & L_STATS) ? 18u : 0u), "%s: stats_written=%u", label, r.stats_written);
    EXPECT(r.pchar_written == ((layers & L_ATTRS) ? 2u : 0u), "%s: pchar_written=%u", label, r.pchar_written);
    EXPECT(image_equal(im, &want, label), "%s: wrote something it should not have (or missed a field)", label);
    image_free(&want);
    return r;
}

static PlayerMaxStatsResult apply_expect(Image *im, int layers, int32_t jups, int32_t lups, const char *label)
{
    return apply_expect_full(im, layers, 3, 4, jups, lups, label);
}

// --- Tests ---

static void test_hash_against_live_ids(void)
{
    // Golden values from the reference hash that resolved these exact stats on the console
    // (2048 groups), so they pin both the byte order and the sign extension.
    static const struct {
        uint32_t h1, h2, h3, hash, tag, group;
    } k[] = {
        { H_CURRENTLEVEL, H_MUSCLE,     WHO_JASON, 0xA444C5D2u, 0x52u,  395u },
        { H_CURRENTLEVEL, H_CARDIO,     WHO_JASON, 0x26C042E9u, 0x69u,  133u },
        { H_UPS,          H_CARDIO,     WHO_JASON, 0x533038FBu, 0x7Bu,  113u },
        { H_DOWNS,        H_CARDIO,     WHO_JASON, 0x346CA8B3u, 0x33u,  337u },
        { H_POINTS,       H_STAMINAMAX, WHO_JASON, 0x48408CDCu, 0x5Cu,  281u },
        { H_RANK,         H_STAMINAMAX, WHO_JASON, 0x0923540Fu, 0x0Fu, 1704u },
        { H_POINTS,       H_MELEEMAX,   WHO_JASON, 0xB1F238E8u, 0x68u, 1137u },
        { H_RANK,         H_MELEEMAX,   WHO_JASON, 0x621798FCu, 0x7Cu, 1841u },
        { H_CURRENTLEVEL, H_MUSCLE,     WHO_LUCIA, 0xA45ED6FCu, 0x7Cu, 1453u },
        { H_CURRENTLEVEL, H_CARDIO,     WHO_LUCIA, 0x371A8F79u, 0x79u, 1310u },
        { H_POINTS,       H_STAMINAMAX, WHO_LUCIA, 0x8C885CBAu, 0x3Au,  185u },
        { H_RANK,         H_MELEEMAX,   WHO_LUCIA, 0x1909CDD4u, 0x54u,  923u },
    };
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
        uint32_t h = player_stats_hash_id(k[i].h1, k[i].h2, k[i].h3);
        EXPECT(h == k[i].hash, "id %zu: hash 0x%08x, want 0x%08x", i, h, k[i].hash);
        EXPECT((h & 0x7Fu) == k[i].tag && ((h >> 7) & 2047u) == k[i].group,
               "id %zu: tag 0x%x group %u", i, h & 0x7Fu, (h >> 7) & 2047u);
    }
}

static void test_xor_against_live_words(void)
{
    // Raw words read from the console: Jason muscle = 0, Lucia cardio = 0, Jason focus = 1.
    EXPECT(player_stats_xor(408224056u, UINT64_C(0x1018550138)) == 0u, "0x1018550138 holds 0");
    EXPECT(player_stats_xor(408224088u, UINT64_C(0x1018550158)) == 0u, "0x1018550158 holds 0");
    EXPECT(player_stats_xor(408224185u, UINT64_C(0x10185501B8)) == 1u, "0x10185501B8 holds 1");

    static const uint64_t addrs[] = { UINT64_C(0x1018550138), UINT64_C(0x1018550058), UINT64_C(0x101854FED8) };
    static const int32_t vals[] = { 0, 1, 3, 4, 60, 100, -1, INT32_MAX, INT32_MIN };
    for (size_t a = 0; a < sizeof(addrs) / sizeof(addrs[0]); ++a) {
        for (size_t v = 0; v < sizeof(vals) / sizeof(vals[0]); ++v) {
            uint32_t raw = player_stats_xor((uint32_t)vals[v], addrs[a]);
            EXPECT(raw == ((uint32_t)vals[v] ^ (uint32_t)addrs[a]), "encode %d", vals[v]);
            EXPECT((int32_t)player_stats_xor(raw, addrs[a]) == vals[v], "round trip %d", vals[v]);
        }
    }
    EXPECT(player_stats_xor(100u, UINT64_C(0x1018550058)) == 0x1855003Cu, "stamina 100 at 0x1018550058");
}

static void test_read_is_exact_and_read_only(void)
{
    Image im, orig;
    image_init(&im);
    image_copy(&orig, &im);
    PlayerStatsMem m = mem_of(&im);
    PlayerStatsSnapshot s;
    EXPECT(player_stats_read(&m, &s), "clean image must resolve everything");
    EXPECT(im.writes == 0u, "read issued %u writes", im.writes);
    EXPECT(image_equal(&im, &orig, "read"), "read must not change a byte");

    const uint64_t recs[2] = { REC_JASON, REC_LUCIA };
    const uint64_t elems[2] = { JASON_ATTRS - 0xB0, LUCIA_ATTRS - 0xB0 };
    for (int c = 0; c < PLAYER_COUNT; ++c) {
        const PlayerPhysique *p = &s.physique[c];
        EXPECT(p->record == recs[c], "physique %d record 0x%llx", c, (unsigned long long)p->record);
        EXPECT(p->muscle_progress == 2 && p->weight_level == 2 && p->weight_points == 37 &&
               p->muscle_level == 0 && p->muscle_points == 11 && p->cardio_level == 0 &&
               p->cardio_points == 7 && p->focus_level == (c == PLAYER_JASON ? 1 : 0),
               "physique %d values", c);
        for (int i = 0; i < PSTAT_COUNT; ++i) {
            EXPECT(s.stats[c][i].obj == (c == PLAYER_JASON ? kSeeds[i].jason : kSeeds[i].lucia) &&
                   s.stats[c][i].value == (c == PLAYER_JASON ? kSeeds[i].jv : kSeeds[i].lv),
                   "stat %d/%d = %d @ 0x%llx", c, i, s.stats[c][i].value,
                   (unsigned long long)s.stats[c][i].obj);
        }
        EXPECT(s.attrs[c].elem == elems[c], "attrs %d elem 0x%llx", c, (unsigned long long)s.attrs[c].elem);
    }
    EXPECT(s.attrs[PLAYER_JASON].attrs[1] == 60u && s.attrs[PLAYER_JASON].attrs[3] == 75u &&
           s.attrs[PLAYER_LUCIA].attrs[1] == 65u && s.attrs[PLAYER_LUCIA].attrs[29] == 40u, "attr values");
    EXPECT(!player_stats_is_maxed(&s), "starting values are not maxed");

    m.write = NULL; // how GET /stats calls it
    EXPECT(player_stats_read(&m, &s), "read must work without a write callback");
    image_free(&orig);
    image_free(&im);
}

static void test_apply_exact_fields_and_idempotent(void)
{
    Image im;
    image_init(&im);
    PlayerMaxStatsResult r = apply_expect(&im, L_ALL, 3, 3, "apply");
    EXPECT(im.writes == 2u * 10u + 18u + 2u * 6u, "expected 50 writes, got %u", im.writes);
    EXPECT(!player_stats_is_maxed(&r.before) && player_stats_is_maxed(&r.after), "before/after snapshots");
    EXPECT(r.after.physique[PLAYER_JASON].controller == CTRL_JASON &&
           r.after.physique[PLAYER_JASON].live_muscle_level == 3 &&
           r.after.physique[PLAYER_JASON].live_body_value == 12, "Jason live controller updated");
    EXPECT(r.after.physique[PLAYER_LUCIA].controller == CTRL_LUCIA &&
           r.after.physique[PLAYER_LUCIA].live_muscle_level == 4 &&
           r.after.physique[PLAYER_LUCIA].live_body_value == 16, "Lucia live controller updated");
    EXPECT(r.before.stats[PLAYER_JASON][PSTAT_STAMINA_RANK].value == 60 &&
           r.after.stats[PLAYER_JASON][PSTAT_STAMINA_RANK].value == 100, "stat before/after");

    // Spelled out, although apply_expect already compared every byte.
    EXPECT(get32(&im, REC_JASON + 0x34) == 1u && get32(&im, REC_LUCIA + 0x34) == 0u, "focus_level kept");
    EXPECT(get32(&im, REC_JASON + 0x0C) == 12u && get32(&im, REC_JASON + 0x1C) == 3u, "Jason max is 3/12");
    EXPECT(get32(&im, REC_LUCIA + 0x0C) == 16u && get32(&im, REC_LUCIA + 0x1C) == 4u, "Lucia max is 4/16");
    EXPECT(get32(&im, REC_JASON + 0x10) == 0u && get32(&im, REC_JASON + 0x14) == 0u, "weight zeroed at top strength");
    EXPECT(get32(&im, JASON_ATTRS) == 65u && get32(&im, LUCIA_ATTRS + 30 * 4) == 65u, "health kept");
    EXPECT(get32(&im, JASON_ATTRS + 14 * 4) == 40u, "AS_BodyWeight set to 40 for weight 0");
    EXPECT(get32(&im, JASON_ATTRS + 3 * 4) == 75u && get32(&im, LUCIA_ATTRS + 33 * 4) == 50u, "focus ranks kept");
    EXPECT(get_stat(&im, UINT64_C(0x10185501A0)) == 1, "currentlevel.focus kept");

    r = apply_expect(&im, L_ALL, 3, 3, "second apply");
    EXPECT(player_stats_is_maxed(&r.before), "second run starts maxed");

    r.after.stats[PLAYER_JASON][PSTAT_MUSCLE_UPS].value--;
    EXPECT(!player_stats_is_maxed(&r.after), "a reverted level counter must fail verification");
    r.after = r.before;
    r.after.physique[PLAYER_LUCIA].cardio_points++;
    EXPECT(player_stats_is_maxed(&r.after), "normal XP gain does not undo a max level");

    // Repair Jason from an out-of-range 4/16 + muscle downs back to valid 3/12.
    put32(&im, REC_JASON + 0x0C, 16u);
    put32(&im, REC_JASON + 0x1C, 4u);
    put32(&im, JASON_ATTRS + 14 * 4, 80u);
    set_stat(&im, UINT64_C(0x1018550120), 4);
    set_stat(&im, UINT64_C(0x1018550360), 3); // Jason lost 3 muscle levels
    r = apply_expect_full(&im, L_ALL, 6, 4, 3, 3, "repair Jason 4/16 -> 3/12");
    EXPECT(!player_stats_is_maxed(&r.before) && player_stats_is_maxed(&r.after), "repaired Jason is maxed");
    image_free(&im);
}

static void test_numlevelups_tracks_leveldowns(void)
{
    Image im;
    image_init(&im);
    set_stat(&im, UINT64_C(0x10185503A0), 2); // Jason lost two cardio levels
    set_stat(&im, UINT64_C(0x1018550380), 5); // Lucia five
    (void)apply_expect(&im, L_ALL, 5, 8, "leveldowns");
    (void)apply_expect(&im, L_ALL, 5, 8, "leveldowns again");
    EXPECT(get_stat(&im, UINT64_C(0x10185503A0)) == 2 && get_stat(&im, UINT64_C(0x1018550380)) == 5,
           "numleveldowns is read-only");
    image_free(&im);

    // No numleveldowns entry at all counts as zero.
    image_init_groups(&im, STAT_GROUPS);
    for (size_t i = 0; i < sizeof(kSeeds) / sizeof(kSeeds[0]); ++i) {
        if (kSeeds[i].h1 == H_DOWNS)
            continue;
        add_stat(&im, kSeeds[i].h1, kSeeds[i].h2, WHO_JASON, kSeeds[i].jason, kSeeds[i].jv);
        add_stat(&im, kSeeds[i].h1, kSeeds[i].h2, WHO_LUCIA, kSeeds[i].lucia, kSeeds[i].lv);
    }
    PlayerMaxStatsResult r = apply_expect(&im, L_ALL, 3, 3, "leveldowns missing");
    EXPECT(r.before.stats[PLAYER_JASON][PSTAT_CARDIO_DOWNS].err == PSERR_NOT_FOUND, "missing stat reported");
    image_free(&im);

    // Present but nonsensical: refuse rather than derive a counter from it.
    image_init(&im);
    set_stat(&im, UINT64_C(0x1018550380), -1);
    (void)apply_expect(&im, 0, 0, 0, "negative leveldowns");
    set_stat(&im, UINT64_C(0x1018550380), INT32_MAX);
    (void)apply_expect(&im, 0, 0, 0, "huge leveldowns");
    image_free(&im);
}

static void test_swiss_probing(void)
{
    // Jason's muscle stat hashes to the last of 4 groups. With that group and group 0 full of
    // same-tag neighbours it lands in group 1, so the lookup has to compare ids, probe and wrap.
    Image im;
    image_init_groups(&im, 4u);
    fill_group(&im, 3u, 0x52u);
    fill_group(&im, 0u, 0x52u);
    seed_stats(&im);
    EXPECT(get32(&im, entry_addr(1u, 0u)) == H_CURRENTLEVEL && get32(&im, entry_addr(1u, 0u) + 8) == WHO_JASON,
           "muscle stat should have been pushed to group 1");
    PlayerStatsMem m = mem_of(&im);
    PlayerStatsSnapshot s;
    EXPECT(player_stats_read(&m, &s), "collided table resolves");
    EXPECT(s.stats[PLAYER_JASON][PSTAT_MUSCLE_LEVEL].obj == UINT64_C(0x1018550120), "found across groups");

    // Any high-bit control byte ends the probe, deleted (0xFE) as well as empty (0x80); this is the
    // engine's own rule, so a stat behind one is invisible to the game too.
    for (int pass = 0; pass < 2; ++pass) {
        put8(&im, STAT_TBL + 3u * 0x190u + 9u, pass ? 0xFEu : 0x80u);
        (void)player_stats_read(&m, &s);
        EXPECT(s.stats[PLAYER_JASON][PSTAT_MUSCLE_LEVEL].err == PSERR_NOT_FOUND, "probe must stop (pass %d)", pass);
    }
    (void)apply_expect(&im, 0, 0, 0, "unreachable stat");
    image_free(&im);

    // A matching entry wins even when its own group has free slots before it.
    image_init_groups(&im, 4u);
    seed_stats(&im);
    put8(&im, STAT_TBL + 3u * 0x190u + 0u, 0xFEu);
    put_entry(&im, 3u, 12u, 0x52u, H_CURRENTLEVEL, H_MUSCLE, WHO_JASON, UINT64_C(0x1018550120));
    m = mem_of(&im);
    (void)player_stats_read(&m, &s);
    EXPECT(s.stats[PLAYER_JASON][PSTAT_MUSCLE_LEVEL].err == PSERR_OK, "match after an empty slot in the group");
    image_free(&im);

    // A table with no empty slot must end the search instead of looping.
    image_init_groups(&im, 4u);
    for (uint32_t g = 0; g < 4u; ++g)
        fill_group(&im, g, 0x52u);
    m = mem_of(&im);
    (void)player_stats_read(&m, &s);
    EXPECT(s.stats[PLAYER_JASON][PSTAT_MUSCLE_LEVEL].err == PSERR_NOT_FOUND, "full table terminates");
    image_free(&im);
}

static void expect_refused(uint64_t addr, size_t len, uint64_t value,
                           const char *needle, const char *label)
{
    Image im;
    image_init(&im);
    put(&im, addr, &value, len);
    PlayerMaxStatsResult r = apply_expect(&im, 0, 3, 3, label);
    EXPECT(im.writes == 0u, "%s: failed validation must prevent all writes", label);
    EXPECT(strstr(r.error, needle) != NULL, "%s: error '%s' should mention '%s'", label, r.error, needle);
    image_free(&im);
}

static void test_validation_guards(void)
{
    const uint64_t pool2 = POOL_HOST + 0x15A0u + 2u * 0x40u;

    // Layer 1. One bad character blocks all three layers.
    expect_refused(REC_JASON + 0x08, 4, GUID_LUCIA, "Jason: character mismatch", "Jason guid");
    expect_refused(REC_LUCIA + 0x08, 4, 0x12345678u, "Lucia: character mismatch", "Lucia guid");
    expect_refused(REC_JASON + 0x10, 4, 4, "out of range", "weight_level 4");
    expect_refused(REC_JASON + 0x1C, 4, 5, "out of range", "muscle_level 5");
    expect_refused(REC_LUCIA + 0x1C, 4, 0xFFFFFFFFu, "out of range", "muscle_level -1");
    expect_refused(REC_LUCIA + 0x28, 4, 5, "out of range", "cardio_level 5");
    expect_refused(REC_JASON + 0x34, 4, 5, "out of range", "focus_level 5");
    expect_refused(BUCKETS + 3u * 0x28u, 8, 1, "Jason: not found", "missing bucket");
    expect_refused(EBOOT + GTA6_RVA_PHYS_SAVE_MGR_CAP, 4, 0, "not loaded", "no buckets");
    expect_refused(EBOOT + GTA6_RVA_PHYS_SAVE_MGR_ARR, 8, 0, "not loaded", "null bucket array");
    expect_refused(EBOOT + GTA6_RVA_WORLD_POOL_HOST_PTR, 8, 0, "not loaded", "null pool host");
    expect_refused(pool2 + 0x14, 4, 4, "unexpected layout", "pool element too small");
    expect_refused(pool2 + 0x14, 4, 65, "unexpected layout", "pool element too large");
    expect_refused(POOL_ARR + 0x18Fu * POOL_ELEM, 8, UINT64_C(0x0100000000000000), "bad pointer", "freed ref");
    expect_refused(CHAIN + 0x28, 8, UINT64_C(0xDEAD000000000000), "bad pointer", "wild closure");
    expect_refused(CHAIN + 0x108, 8, UINT64_C(0x5000000000), "read failed", "unmapped inner callback");
    expect_refused(CHAIN + 0x228, 8, 0, "bad pointer", "null record");

    // Layer 2
    expect_refused(UINT64_C(0x1018550120), 8, EBOOT + GTA6_RVA_STAT_INT_VTABLE + 8,
                   "Jason currentlevel_muscle: stat type mismatch", "Jason vtable");
    expect_refused(UINT64_C(0x101854FEE0), 8, 0, "stat type mismatch", "Lucia last stat vtable");
    expect_refused(UINT64_C(0x10185503A0), 8, 0, "numleveldowns", "leveldowns vtable");
    expect_refused(EBOOT + GTA6_RVA_STAT_MANAGER_PTR, 8, 0, "not loaded", "null stat manager");
    expect_refused(STAT_MGR + 0x18, 4, 0, "unexpected layout", "zero stat groups");
    expect_refused(STAT_MGR + 0x18, 4, 3, "unexpected layout", "stat groups not a power of two");
    expect_refused(STAT_MGR + 0x18, 4, 131072, "unexpected layout", "too many stat groups");
    expect_refused(entry_addr(395u, 0u) + 16u, 8, 0, "bad pointer", "null stat object");

    // Layer 3
    expect_refused(JASON_ATTRS, 4, 101, "attributes Jason: value out of range", "health 101");
    expect_refused(LUCIA_ATTRS + 29 * 4, 4, 5000, "attributes Lucia: value out of range", "strength 5000");
    expect_refused(PCM_TBL + 0x10, 4, 0, "Lucia: not found", "Lucia entry missing");
    expect_refused(PCM + 0x148, 4, 0, "unexpected layout", "zero character groups");
    expect_refused(PCM + 0x148, 4, 65, "unexpected layout", "too many character groups");
    expect_refused(EBOOT + GTA6_RVA_PLAYER_CHAR_MGR_PTR, 8, 0, "not loaded", "null character manager");

    // A bucket count beyond the sane limit is clamped, not trusted.
    Image im;
    image_init(&im);
    put32(&im, EBOOT + GTA6_RVA_PHYS_SAVE_MGR_CAP, UINT32_MAX);
    PlayerStatsMem m = mem_of(&im);
    PlayerStatsSnapshot s;
    EXPECT(player_stats_read(&m, &s), "both keys sit below the clamp");
    image_free(&im);
}

static void test_nothing_loaded_and_write_failure(void)
{
    // Process with nothing mapped at all: every layer reports, nothing is written.
    Image im;
    memset(&im, 0, sizeof(im));
    PlayerStatsMem m = mem_of(&im);
    PlayerMaxStatsResult r;
    EXPECT(!player_stats_apply_max_muscle_stamina(&m, &r), "unmapped process fails");
    EXPECT(im.writes == 0u, "no writes on an unmapped process");
    EXPECT(strstr(r.error, "physique Jason") && strstr(r.error, "stats Jason") && strstr(r.error, "attributes Jason"),
           "all three layers reported: '%s'", r.error);

    image_init(&im);
    im.fail_write_at = REC_LUCIA + 0x1C;
    m = mem_of(&im);
    EXPECT(!player_stats_apply_max_muscle_stamina(&m, &r), "failed write is an error");
    EXPECT(r.physique_written == 1u && strstr(r.error, "physique Lucia: write failed") != NULL,
           "only Jason's record is counted: %u '%s'", r.physique_written, r.error);
    EXPECT(r.stats_written == 0u && r.pchar_written == 0u, "stop on first write failure");
    image_free(&im);
}

static bool json_balanced(const char *s)
{
    int depth = 0;
    bool in_str = false;
    for (; *s; ++s) {
        if (*s == '"') in_str = !in_str;
        if (in_str) continue;
        if (*s == '{') depth++;
        if (*s == '}' && --depth < 0) return false;
    }
    return depth == 0 && !in_str;
}

static void test_json(void)
{
    Image im;
    image_init(&im);
    PlayerStatsMem m = mem_of(&im);
    PlayerMaxStatsResult r;
    EXPECT(player_stats_apply_max_muscle_stamina(&m, &r), "apply");
    r.ped_rpc_ok = 5u;
    char buf[HTTP_BODY_MAX];
    size_t n = player_stats_result_json(&r, buf, sizeof(buf));
    EXPECT(n > 0u && n == strlen(buf) && json_balanced(buf), "result JSON well formed: %s", buf);
    EXPECT(strstr(buf, "{\"ok\":true,\"error\":\"\",\"counts\":{\"physique_written\":2,\"stats_written\":18,"
                       "\"pchar_written\":2,\"ped_rpc_ok\":5},\"before\":{\"jason\":{") == buf, "header: %s", buf);
    EXPECT(strstr(buf, "\"points_staminamax\":60") && strstr(buf, "\"points_staminamax\":100"), "before and after");
    n = player_stats_snapshot_json(&r.after, buf, sizeof(buf));
    EXPECT(n > 0u && json_balanced(buf) && strstr(buf, "\"record\":\"0xf000336ab0\"") != NULL, "snapshot: %s", buf);
    EXPECT(strstr(buf, "\"attrs\":{\"status\":\"ok\",\"0\":65,\"1\":100,\"2\":100,\"3\":75,\"14\":40,\"29\":100,\"30\":65,"
                       "\"31\":100,\"32\":100,\"33\":75}") != NULL, "attrs: %s", buf);
    EXPECT(player_stats_snapshot_json(&r.after, buf, 200) == 0u && buf[0] == '\0', "short buffer yields nothing");
    image_free(&im);

    // The widest possible response still fits one HTTP body.
    memset(&r, 0, sizeof(r));
    memset(r.error, 'x', sizeof(r.error) - 1);
    r.physique_written = r.stats_written = r.pchar_written = r.ped_rpc_ok = UINT32_MAX;
    PlayerStatsSnapshot *snaps[2] = { &r.before, &r.after };
    for (int k = 0; k < 2; ++k) {
        for (int c = 0; c < PLAYER_COUNT; ++c) {
            memset(&snaps[k]->physique[c], 0xFF, sizeof(PlayerPhysique));
            PlayerPhysique *p = &snaps[k]->physique[c];
            p->err = PSERR_RANGE;
            p->muscle_progress = p->weight_level = p->weight_points = p->muscle_level = INT32_MIN;
            p->muscle_points = p->cardio_level = p->cardio_points = p->focus_level = INT32_MIN;
            for (int i = 0; i < PSTAT_COUNT; ++i)
                snaps[k]->stats[c][i].err = PSERR_VTABLE;
            memset(&snaps[k]->attrs[c], 0xFF, sizeof(PlayerAttrs));
            snaps[k]->attrs[c].err = PSERR_RANGE;
        }
    }
    n = player_stats_result_json(&r, buf, sizeof(buf));
    EXPECT(n > 0u && json_balanced(buf), "worst-case response must fit %d bytes", HTTP_BODY_MAX);
}

static void test_rank_sequence(void)
{
    static const int32_t order[5] = { 1, 31, 2, 32, 29 };
    const uint64_t ped = UINT64_C(0x1040000000), other = UINT64_C(0x1050000000);
    PlayerRankSeq q;
    int32_t attr = -1, rank = -1;

    memset(&q, 0, sizeof(q));
    EXPECT(!player_rank_seq_next(&q, ped, &attr, &rank), "idle sequence sends nothing");

    player_rank_seq_start(&q, 1000u, 500u);
    EXPECT(!player_rank_seq_next(&q, 0u, &attr, &rank), "waits for a ped");
    player_rank_seq_ack(&q, 1u);
    EXPECT(q.idx == 0u, "an acknowledgement for somebody else's command is ignored");
    for (int i = 0; i < 5; ++i) {
        EXPECT(player_rank_seq_next(&q, ped, &attr, &rank) && attr == order[i] && rank == 100,
               "call %d: attr %d rank %d", i, attr, rank);
        EXPECT(!player_rank_seq_next(&q, ped, &attr, &rank), "one call in flight at a time");
        player_rank_seq_ack(&q, 1u);
    }
    EXPECT(q.phase == RANK_SEQ_DONE && q.idx == 5u, "five accepted calls complete it");
    player_rank_seq_tick(&q, UINT64_MAX);
    EXPECT(q.phase == RANK_SEQ_DONE, "finished sequence cannot time out");

    // Acknowledged but never executed: the same attribute goes out again.
    player_rank_seq_start(&q, 0u, 500u);
    (void)player_rank_seq_next(&q, ped, &attr, &rank);
    player_rank_seq_ack(&q, PLAYER_RANK_RET_PENDING);
    EXPECT(q.phase == RANK_SEQ_RUNNING && q.idx == 0u, "skipped call is not counted");
    EXPECT(player_rank_seq_next(&q, ped, &attr, &rank) && attr == 1, "skipped call is resent");
    player_rank_seq_ack(&q, 1u);

    // Character switch part way through: the new ped gets all five.
    EXPECT(player_rank_seq_next(&q, other, &attr, &rank) && attr == 1 && q.idx == 0u, "restart on a new ped");
    player_rank_seq_ack(&q, UINT64_C(0xABCD00));
    EXPECT(q.phase == RANK_SEQ_REFUSED, "bool false in the low byte is a refusal");

    // Paused or suspended game
    player_rank_seq_start(&q, 1000u, 500u);
    (void)player_rank_seq_next(&q, ped, &attr, &rank);
    player_rank_seq_tick(&q, 1499u);
    EXPECT(q.phase == RANK_SEQ_RUNNING, "before the deadline");
    player_rank_seq_tick(&q, 1500u);
    EXPECT(q.phase == RANK_SEQ_TIMEOUT && !player_rank_seq_next(&q, ped, &attr, &rank), "deadline ends it");
}

int main(void)
{
    test_hash_against_live_ids();
    test_xor_against_live_words();
    test_read_is_exact_and_read_only();
    test_apply_exact_fields_and_idempotent();
    test_numlevelups_tracks_leveldowns();
    test_swiss_probing();
    test_validation_guards();
    test_nothing_loaded_and_write_failure();
    test_json();
    test_rank_sequence();

    if (g_failures != 0) {
        fprintf(stderr, "test_player_stats: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("test_player_stats: ALL PASSED (%d checks)\n", g_checks);
    return 0;
}
