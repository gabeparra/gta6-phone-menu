#if !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#define PHYS_HTTP_BODY_CAP (256u * 1024u)
#include "physique_api.h"
#include "physique_probe.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <netinet/in.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static int g_checks = 0;

#define CHECK(expr) do { \
    g_checks++; \
    if (!(expr)) { \
        fprintf(stderr, "FAIL %s:%d (%s): %s\n", __FILE__, __LINE__, __func__, #expr); \
        exit(1); \
    } \
} while (0)

// Fixture invariant: aborts like CHECK but is not counted as a test check.
#define REQUIRE(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FIXTURE %s:%d (%s): %s\n", __FILE__, __LINE__, __func__, #expr); \
        exit(1); \
    } \
} while (0)

// ---------------------------------------------------------------------------
// Synthetic process memory
// ---------------------------------------------------------------------------
typedef struct {
    uint64_t base;
    size_t size;
    uint8_t *data;
    bool heap; // offered to the heap scan
} Region;

typedef struct {
    Region r[24];
    int n;
    unsigned reads, writes, bulk_begin, bulk_end;
    bool fail_writes;
} FakeMem;

static Region *fm_find(FakeMem *fm, uint64_t addr, size_t len)
{
    for (int i = 0; i < fm->n; ++i)
        if (addr >= fm->r[i].base && addr - fm->r[i].base <= fm->r[i].size &&
            len <= fm->r[i].size - (size_t)(addr - fm->r[i].base))
            return &fm->r[i];
    return NULL;
}

static bool fm_read(void *ctx, uint64_t addr, void *dst, size_t len)
{
    FakeMem *fm = (FakeMem *)ctx;
    Region *r = fm_find(fm, addr, len);
    fm->reads++;
    if (!r)
        return false;
    memcpy(dst, r->data + (addr - r->base), len);
    return true;
}

static bool fm_write(void *ctx, uint64_t addr, const void *src, size_t len)
{
    FakeMem *fm = (FakeMem *)ctx;
    Region *r = fm_find(fm, addr, len);
    if (!r || fm->fail_writes)
        return false;
    fm->writes++;
    memcpy(r->data + (addr - r->base), src, len);
    return true;
}

static void fm_bulk(void *ctx, bool begin)
{
    FakeMem *fm = (FakeMem *)ctx;
    if (begin)
        fm->bulk_begin++;
    else
        fm->bulk_end++;
}

static PhysMem fm_mem(FakeMem *fm)
{
    PhysMem m = {fm, fm_read, fm_write, fm_bulk};
    return m;
}

static Region *fm_add(FakeMem *fm, uint64_t base, size_t size, uint8_t fill, bool heap)
{
    REQUIRE(fm->n < (int)(sizeof(fm->r) / sizeof(fm->r[0])));
    Region *r = &fm->r[fm->n++];
    r->base = base;
    r->size = size;
    r->heap = heap;
    r->data = (uint8_t *)malloc(size);
    REQUIRE(r->data != NULL);
    memset(r->data, fill, size);
    return r;
}

static void fm_free(FakeMem *fm)
{
    for (int i = 0; i < fm->n; ++i)
        free(fm->r[i].data);
    memset(fm, 0, sizeof(*fm));
}

static uint8_t *fm_ptr(FakeMem *fm, uint64_t addr, size_t len)
{
    Region *r = fm_find(fm, addr, len);
    REQUIRE(r != NULL);
    return r->data + (addr - r->base);
}

static void put32(FakeMem *fm, uint64_t addr, uint32_t v)
{
    uint8_t *p = fm_ptr(fm, addr, 4);
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void put16(FakeMem *fm, uint64_t addr, uint16_t v)
{
    uint8_t *p = fm_ptr(fm, addr, 2);
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}

static void put64(FakeMem *fm, uint64_t addr, uint64_t v)
{
    put32(fm, addr, (uint32_t)v);
    put32(fm, addr + 4, (uint32_t)(v >> 32));
}

static void putf(FakeMem *fm, uint64_t addr, float f)
{
    put32(fm, addr, phys_float_to_bits(f));
}

static uint32_t get32(FakeMem *fm, uint64_t addr)
{
    const uint8_t *p = fm_ptr(fm, addr, 4);
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float getf(FakeMem *fm, uint64_t addr)
{
    return phys_bits_to_float(get32(fm, addr));
}

typedef struct {
    uint8_t *data[24];
    int n;
} Snapshot;

static Snapshot fm_snapshot(const FakeMem *fm)
{
    Snapshot s;
    memset(&s, 0, sizeof(s));
    s.n = fm->n;
    for (int i = 0; i < fm->n; ++i) {
        s.data[i] = (uint8_t *)malloc(fm->r[i].size);
        REQUIRE(s.data[i] != NULL);
        memcpy(s.data[i], fm->r[i].data, fm->r[i].size);
    }
    return s;
}

// Byte-for-byte comparison of every region against the snapshot.
static bool fm_same(const FakeMem *fm, const Snapshot *s)
{
    for (int i = 0; i < fm->n; ++i)
        if (memcmp(s->data[i], fm->r[i].data, fm->r[i].size) != 0)
            return false;
    return true;
}

static void snapshot_free(Snapshot *s)
{
    for (int i = 0; i < s->n; ++i)
        free(s->data[i]);
}

// ---------------------------------------------------------------------------
// Synthetic wardrobe catalog
// ---------------------------------------------------------------------------
#define EBOOT      UINT64_C(0x0000000400000000)
#define SLOTS_VA   UINT64_C(0x0000000500000000)
#define ITEMS0_VA  UINT64_C(0x0000000510000000)
#define ITEMS5_VA  UINT64_C(0x0000000511000000)
#define TAGS_VA    UINT64_C(0x0000000520000000)
#define VALUES_VA  UINT64_C(0x0000000530000000)
#define UNMAPPED   UINT64_C(0x0000000999990000)
#define LUCIA_PRESET UINT32_C(0x63c708e9)

typedef struct {
    FakeMem *fm;
    uint64_t next_tag;
    uint64_t next_val;
} CatBuilder;

static void set_slot(FakeMem *fm, unsigned idx, uint64_t vtable, uint32_t items_count,
                     uint64_t items_ptr, uint8_t loaded)
{
    uint64_t a = SLOTS_VA + (uint64_t)idx * PHYS_SLOT_STRIDE;
    put64(fm, a + PHYS_SLOT_OFF_VTABLE, vtable);
    put32(fm, a + PHYS_SLOT_OFF_ITEMS_COUNT, items_count);
    put64(fm, a + PHYS_SLOT_OFF_ITEMS_PTR, items_ptr);
    *fm_ptr(fm, a + PHYS_SLOT_OFF_IS_LOADED, 1) = loaded;
}

// Adds `count` tags to an item; each tag is {key, value count, values...}.
static void set_tags(CatBuilder *b, uint64_t item_addr, unsigned count, const uint32_t *spec)
{
    put64(b->fm, item_addr + PHYS_ITEM_OFF_TAGS_PTR, b->next_tag);
    put16(b->fm, item_addr + PHYS_ITEM_OFF_TAGS_COUNT, (uint16_t)count);
    for (unsigned t = 0; t < count; ++t) {
        uint32_t key = *spec++, nvals = *spec++;
        put32(b->fm, b->next_tag + PHYS_TAG_OFF_KEY, key);
        put32(b->fm, b->next_tag + PHYS_TAG_OFF_VALUES_CNT, nvals);
        put64(b->fm, b->next_tag + PHYS_TAG_OFF_VALUES_PTR, nvals ? b->next_val : 0);
        for (uint32_t v = 0; v < nvals; ++v) {
            put32(b->fm, b->next_val, *spec++);
            b->next_val += 4;
        }
        b->next_val += 12; // gap between value arrays
        b->next_tag += PHYS_TAG_STRIDE;
    }
}

static uint64_t item0(unsigned idx)
{
    return ITEMS0_VA + (uint64_t)idx * PHYS_ITEM_STRIDE;
}

// Known addresses filled in by build_catalog for the assertions below.
static uint64_t g_val_item5, g_val_item130, g_val_slot5, g_val_lucia, g_tag_item130;

static void build_catalog(FakeMem *fm)
{
    const uint64_t vt = EBOOT + PHYS_RVA_ITEM_SLOT_VTABLE;
    CatBuilder b = {fm, TAGS_VA, VALUES_VA};

    fm_add(fm, EBOOT + UINT64_C(0x0E55F000), 0x1000, 0, false);
    fm_add(fm, SLOTS_VA, PHYS_MAX_SLOTS * PHYS_SLOT_STRIDE, 0, false);
    fm_add(fm, ITEMS0_VA, 300 * PHYS_ITEM_STRIDE, 0, false);
    fm_add(fm, ITEMS5_VA, 2 * PHYS_ITEM_STRIDE, 0, false);
    fm_add(fm, TAGS_VA, 0x4000, 0, false);
    fm_add(fm, VALUES_VA, 0x4000, 0, false);

    put32(fm, EBOOT + PHYS_RVA_SLOTS_CAP, 8);
    put32(fm, EBOOT + PHYS_RVA_SLOTS_COUNT, 6);
    put64(fm, EBOOT + PHYS_RVA_SLOTS_PTR, SLOTS_VA);

    for (unsigned i = 0; i < 300; ++i) {
        put32(fm, item0(i) + PHYS_ITEM_OFF_ID, 0x1000u + i);
        put32(fm, item0(i) + PHYS_ITEM_OFF_CATEGORY, 0xCA7E0000u + (i & 7u));
    }

    // Item 5: a Jason outfit kit.
    {
        const uint32_t spec[] = {0x11111111u, 1, 0xAAAAu,
                                 PHYS_TAG_BODYSHAPE_PRIMARY, 1, PHYS_PRESET_JASON_STOCK};
        set_tags(&b, item0(5), 2, spec);
        g_val_item5 = b.next_val - 16;
    }
    // Item 130 (second read chunk): primary + secondary.
    {
        const uint32_t spec[] = {PHYS_TAG_BODYSHAPE_PRIMARY, 1, PHYS_PRESET_JASON_STOCK,
                                 PHYS_TAG_BODYSHAPE_SECONDARY, 1, 0x12345678u};
        g_tag_item130 = b.next_tag;
        g_val_item130 = b.next_val;
        set_tags(&b, item0(130), 2, spec);
    }
    // Item 200: Lucia's preset must never be touched.
    {
        const uint32_t spec[] = {PHYS_TAG_BODYSHAPE_PRIMARY, 1, LUCIA_PRESET};
        g_val_lucia = b.next_val;
        set_tags(&b, item0(200), 1, spec);
    }
    // Item 250: a Jason preset id under an unrelated key, second value.
    {
        const uint32_t spec[] = {0x22222222u, 2, 0x1u, PHYS_PRESET_JASON_STEP3};
        set_tags(&b, item0(250), 1, spec);
    }
    // Item 260: the item id itself is a preset id.
    put32(fm, item0(260) + PHYS_ITEM_OFF_ID, PHYS_PRESET_JASON_BUFF);
    // Items 270..272: hostile tag headers that must be skipped, not followed.
    put64(fm, item0(270) + PHYS_ITEM_OFF_TAGS_PTR, TAGS_VA);
    put16(fm, item0(270) + PHYS_ITEM_OFF_TAGS_COUNT, 300);
    put64(fm, item0(271) + PHYS_ITEM_OFF_TAGS_PTR, UNMAPPED);
    put16(fm, item0(271) + PHYS_ITEM_OFF_TAGS_COUNT, 4);
    put64(fm, item0(272) + PHYS_ITEM_OFF_TAGS_PTR, 3);
    put16(fm, item0(272) + PHYS_ITEM_OFF_TAGS_COUNT, 4);
    // Item 273: primary key with no values.
    {
        const uint32_t spec[] = {PHYS_TAG_BODYSHAPE_PRIMARY, 0};
        set_tags(&b, item0(273), 1, spec);
    }
    // Item 274: primary key whose value array is unmapped.
    {
        const uint32_t spec[] = {PHYS_TAG_BODYSHAPE_PRIMARY, 1, PHYS_PRESET_JASON_STOCK};
        uint64_t tag = b.next_tag;
        set_tags(&b, item0(274), 1, spec);
        put64(fm, tag + PHYS_TAG_OFF_VALUES_PTR, UNMAPPED);
    }
    // Item 275: the head-scale tag.
    {
        const uint32_t spec[] = {PHYS_TAG_HEADSCALE, 1, 0x3dcccccdu};
        set_tags(&b, item0(275), 1, spec);
    }

    set_slot(fm, 0, vt, 300, ITEMS0_VA, 1);
    set_slot(fm, 1, vt, 300, ITEMS0_VA, 0);                  // not loaded
    set_slot(fm, 2, vt + 8, 300, ITEMS0_VA, 1);              // wrong vtable
    set_slot(fm, 3, vt, 0xFFFFFFFFu, ITEMS0_VA, 1);          // absurd count
    set_slot(fm, 4, vt, 16, UNMAPPED, 1);                    // items unreadable
    set_slot(fm, 5, vt, 2, ITEMS5_VA, 1);

    // Slot 5 item 1: two values under the primary key.
    put32(fm, ITEMS5_VA + PHYS_ITEM_STRIDE + PHYS_ITEM_OFF_ID, 0x5001u);
    {
        const uint32_t spec[] = {PHYS_TAG_BODYSHAPE_PRIMARY, 2, PHYS_PRESET_JASON_STOCK, 0x77777777u};
        g_val_slot5 = b.next_val;
        set_tags(&b, ITEMS5_VA + PHYS_ITEM_STRIDE, 1, spec);
    }
}

// ---------------------------------------------------------------------------
// Synthetic heap slab
// ---------------------------------------------------------------------------
#define SLAB       UINT64_C(0x0000000600000000)
#define SLAB_SIZE  0x30000u
#define SLAB_A     (SLAB + 0x1000u)
#define SLAB_B     (SLAB + 0x4000u)
#define SLAB_C     (SLAB + 0x6000u)
#define SLAB_D     (SLAB + 0x8000u)
#define SLAB_E     (SLAB + 0xA000u)
#define SLAB_F     (SLAB + 0xC000u)
#define SLAB_G     (SLAB + 0xFFE0u)
#define FILL_BYTE  0xCDu

// The 14 rig-input hashes exactly as handed over for this task.
static const uint32_t kGivenInputs[14] = {
    0x083e8443u, 0x860a629au, 0x2267feebu, 0x798aa11fu, 0xf8ca1901u, 0x33c4e1eau, 0xfc1aaed3u,
    0x3f088cd7u, 0x97d111cfu, 0xab82da7bu, 0x9e37dc2eu, 0x37657a6bu, 0xc0fd5915u, 0xa981e727u,
};
static const char *kMuscleNames[14] = {
    "gcmuscleback", "gcmusclebelly", "gcmusclebutt", "gcmusclecalf", "gcmusclechest",
    "gcmuscleforearm", "gcmusclehip", "gcmusclemuffin", "gcmuscleneck", "gcmuscleshoulder",
    "gcmusclethigh", "gcmuscleupperarm", "gcmusclebiceps", "gcmuscletriceps",
};
// Jason's stock preset values where documented, zeros to cover "no muscle".
static const float kStockVals[14] = {
    0.90f, 0.0f, 0.10f, 0.30f, 0.80f, 0.55f, 0.0f, 0.0f, 0.70f, 0.75f, 0.40f, 0.35f, 1.00f, 0.55f,
};

static uint32_t ctrl_id(unsigned i)
{
    return phys_joaat(kMuscleNames[i]);
}

static void build_slab(FakeMem *fm)
{
    fm_add(fm, SLAB, SLAB_SIZE, FILL_BYTE, true);

    // A: array of {rig input hash, float} right after the stock preset id.
    put32(fm, SLAB_A + 0x00, PHYS_PRESET_JASON_STOCK);
    put32(fm, SLAB_A + 0x04, 14);
    for (unsigned i = 0; i < 14; ++i) {
        put32(fm, SLAB_A + 0x08 + 8u * i, kGivenInputs[i]);
        putf(fm, SLAB_A + 0x0C + 8u * i, kStockVals[i]);
    }
    put32(fm, SLAB_A + 0x78, 0x9c978205u); // gcheadscale rig input
    putf(fm, SLAB_A + 0x7C, 0.05f);

    // B: parallel arrays, control ids then (after zero padding) their floats.
    for (unsigned i = 0; i < 14; ++i) {
        put32(fm, SLAB_B + 4u * i, ctrl_id(i));
        putf(fm, SLAB_B + 0x40 + 4u * i, 0.05f * (float)(i + 1u));
    }
    put64(fm, SLAB_B + 0x38, 0);

    // C: only three distinct muscles; not a cluster.
    for (unsigned i = 0; i < 3; ++i) {
        put32(fm, SLAB_C + 8u * i, kGivenInputs[i]);
        putf(fm, SLAB_C + 4 + 8u * i, 0.5f);
    }

    // D: six hashes with no floats next to them; a cluster, but unverified.
    for (unsigned i = 0; i < 6; ++i)
        put32(fm, SLAB_D + 8u * i, kGivenInputs[i]);

    // E: the buff preset id followed by muscle-looking floats, no hashes.
    put32(fm, SLAB_E, PHYS_PRESET_JASON_BUFF);
    for (unsigned i = 0; i < 6; ++i)
        putf(fm, SLAB_E + 4 + 4u * i, 0.5f + 0.1f * (float)i);

    // F: a bare stock preset id, as a wardrobe tag value looks in the heap.
    put32(fm, SLAB_F, PHYS_PRESET_JASON_STOCK);

    // G: {control id, float} records straddling a 64 KiB chunk boundary.
    for (unsigned i = 0; i < 8; ++i) {
        put32(fm, SLAB_G + 8u * i, ctrl_id(i));
        putf(fm, SLAB_G + 4 + 8u * i, 0.6f);
    }
    put32(fm, SLAB + 0x10040u, PHYS_PRESET_JASON_STEP3);
}

typedef struct {
    FakeMem *fm;
    uint64_t clock_ms;
    uint64_t tick_ms;      // added on every now_ms call
    unsigned chunks;
    unsigned stop_after;   // should_stop turns true after this many chunks (0 = never)
} ScanCtx;

static size_t scan_read(void *ctx, uint64_t addr, uint8_t *buf, size_t len, uint64_t *next)
{
    ScanCtx *sc = (ScanCtx *)ctx;
    Region *r = fm_find(sc->fm, addr, len);
    sc->chunks++;
    if (!r) {
        memset(buf, 0, len);
        *next = addr + UINT64_C(0x40000); // pretend a large unmapped span
        return 0;
    }
    memcpy(buf, r->data + (addr - r->base), len);
    return len;
}

static uint64_t scan_now(void *ctx)
{
    ScanCtx *sc = (ScanCtx *)ctx;
    sc->clock_ms += sc->tick_ms;
    return sc->clock_ms;
}

static bool scan_stop(void *ctx)
{
    ScanCtx *sc = (ScanCtx *)ctx;
    return sc->stop_after != 0 && sc->chunks >= sc->stop_after;
}

static void run_scan(PhysHeap *h, FakeMem *fm, ScanCtx *sc, uint64_t start, uint64_t max_bytes,
                     uint32_t max_ms)
{
    PhysRegion regions[24];
    size_t n = 0;
    // Deliberately handed over in reverse order: the driver must sort.
    for (int i = fm->n - 1; i >= 0; --i)
        if (fm->r[i].heap) {
            regions[n].start = fm->r[i].base;
            regions[n].end = fm->r[i].base + fm->r[i].size;
            n++;
        }
    static uint8_t chunk[PHYS_SCAN_CHUNK];
    PhysScanIo io = {sc, scan_read, scan_now, scan_stop};
    PhysMem mem = fm_mem(fm);
    sc->fm = fm;
    phys_heap_scan(h, regions, n, &io, &mem, chunk, start, max_bytes, max_ms);
}

// ---------------------------------------------------------------------------
// Minimal JSON syntax checker
// ---------------------------------------------------------------------------
static const char *json_ws(const char *p)
{
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')
        p++;
    return p;
}

static const char *json_value(const char *p, int depth);

static const char *json_string(const char *p)
{
    if (*p != '"')
        return NULL;
    for (p++; *p && *p != '"'; ++p) {
        if ((unsigned char)*p < 0x20)
            return NULL;
        if (*p == '\\' && !*++p)
            return NULL;
    }
    return *p == '"' ? p + 1 : NULL;
}

static const char *json_value(const char *p, int depth)
{
    if (!p || depth > 16)
        return NULL;
    p = json_ws(p);
    if (*p == '{' || *p == '[') {
        char open = *p, close = open == '{' ? '}' : ']';
        p = json_ws(p + 1);
        if (*p == close)
            return p + 1;
        for (;;) {
            if (open == '{') {
                p = json_string(json_ws(p));
                if (!p)
                    return NULL;
                p = json_ws(p);
                if (*p++ != ':')
                    return NULL;
            }
            p = json_value(p, depth + 1);
            if (!p)
                return NULL;
            p = json_ws(p);
            if (*p == close)
                return p + 1;
            if (*p++ != ',')
                return NULL;
        }
    }
    if (*p == '"')
        return json_string(p);
    if (!strncmp(p, "true", 4))
        return p + 4;
    if (!strncmp(p, "false", 5))
        return p + 5;
    if (!strncmp(p, "null", 4))
        return p + 4;
    const char *start = p;
    if (*p == '-')
        p++;
    while ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'e' || *p == 'E' || *p == '+' || *p == '-')
        p++;
    return p > start && p[-1] >= '0' && p[-1] <= '9' ? p : NULL;
}

static bool json_valid(const char *s)
{
    const char *end = json_value(s, 0);
    return end && *json_ws(end) == '\0';
}

// ---------------------------------------------------------------------------
// Hash table and layout facts
// ---------------------------------------------------------------------------
static void test_hashes(void)
{
    // Tag names that are known must hash to the keys used by the probe.
    CHECK(phys_joaat("bodyshapeprimary") == PHYS_TAG_BODYSHAPE_PRIMARY);
    CHECK(phys_joaat("bodyshapesecondary") == PHYS_TAG_BODYSHAPE_SECONDARY);
    CHECK(phys_joaat("bodyshapetertiary") == PHYS_TAG_BODYSHAPE_TERTIARY);
    CHECK(phys_joaat("BodyShapePrimary") == PHYS_TAG_BODYSHAPE_PRIMARY); // case-insensitive
    CHECK(phys_joaat("") == 0);
    CHECK(PHYS_TAG_BODYSHAPE_PRIMARY == 0x36313cc7u);

    const PhysHashDef *defs = NULL;
    size_t n = phys_hash_defs(&defs);
    CHECK(n == 14 + 14 + 22 + 19 + 3 + 5 && n <= PHYS_HASH_DEF_MAX);

    const PhysBodyControl *ctrls = NULL;
    size_t nc = phys_body_controls(&ctrls);
    CHECK(nc == PHYS_BODY_COUNT && nc == 36u);
    unsigned n_muscle = 0, n_fat = 0, n_shape = 0, n_dual = 0;
    for (unsigned c = 0; c < nc; ++c) {
        CHECK(ctrls[c].key && ctrls[c].key[0] && ctrls[c].label && ctrls[c].label[0]);
        CHECK(ctrls[c].group < PHYS_BGROUP_COUNT);
        CHECK(ctrls[c].more_hash != 0u);
        int mi = phys_hash_lookup(ctrls[c].more_hash);
        CHECK(mi >= 0 && defs[mi].kind == PHYS_KIND_BODY_INPUT && defs[mi].control == c && defs[mi].is_neg == 0u);
        if (ctrls[c].less_hash != 0u) {
            int li = phys_hash_lookup(ctrls[c].less_hash);
            CHECK(li >= 0 && li != mi && defs[li].kind == PHYS_KIND_BODY_INPUT &&
                  defs[li].control == c && defs[li].is_neg == 1u &&
                  !strcmp(defs[li].role, "rig_input_neg"));
            n_dual++;
        }
        CHECK(phys_body_find(ctrls[c].key) == (int)c);
        if (ctrls[c].cat == PHYS_BCAT_MUSCLE)      n_muscle++;
        else if (ctrls[c].cat == PHYS_BCAT_FAT)    n_fat++;
        else if (ctrls[c].cat == PHYS_BCAT_SHAPE)  n_shape++;
    }
    CHECK(n_muscle == 14u && n_fat == 12u && n_shape == 10u && n_dual == 19u);
    CHECK(phys_body_find("BELLY_FAT") == PHYS_B_BELLY_FAT);
    CHECK(phys_body_find("chest") == PHYS_B_CHEST_MUSCLE);
    CHECK(phys_body_find("gcmusclemuffin") == PHYS_B_LOVE_HANDLES_MUSCLE);
    CHECK(phys_body_find("unknown_slider") < 0);
    CHECK(phys_fat_tiers(NULL) == PHYS_FAT_TIER_COUNT && PHYS_FAT_TIER_COUNT == 6u);
    CHECK(phys_fat_tier_find("heavy") != NULL && phys_fat_tier_find("bogus") == NULL);

    // All 14 handed-over hashes are present as rig inputs, each paired with the
    // control id joaat("gcmuscle*") of the same muscle.
    for (unsigned i = 0; i < 14; ++i) {
        int in = phys_hash_lookup(kGivenInputs[i]);
        int ct = phys_hash_lookup(phys_joaat(kMuscleNames[i]));
        CHECK(in >= 0 && ct >= 0 && in != ct);
        CHECK(defs[in].kind == PHYS_KIND_MUSCLE_INPUT && defs[in].muscle == i);
        CHECK(defs[ct].kind == PHYS_KIND_MUSCLE_CTRL && defs[ct].muscle == i);
        CHECK(!strcmp(defs[in].name, kMuscleNames[i]) && !strcmp(defs[ct].name, kMuscleNames[i]));
        CHECK(!strcmp(phys_muscle_name(i), kMuscleNames[i]));
        // The handed-over values are rig inputs, not joaat of the control name.
        CHECK(kGivenInputs[i] != phys_joaat(kMuscleNames[i]));
    }
    CHECK(!strcmp(phys_muscle_name(14), ""));

    // gcheadscale: control id is joaat of the name; the two rig inputs differ.
    CHECK(phys_joaat("gcheadscale") == 0xe7b0939bu);
    int hs = phys_hash_lookup(phys_joaat("gcheadscale"));
    CHECK(hs >= 0 && defs[hs].kind == PHYS_KIND_HEADSCALE && !strcmp(defs[hs].role, "control_id"));
    CHECK(phys_hash_lookup(0x9c978205u) >= 0 && phys_hash_lookup(0x5ebebbe7u) >= 0);

    const uint32_t presets[5] = {0x1482ab9du, 0x9e9bf050u, 0x4ff4c8c7u, 0xdbb85268u, 0x6bd43b17u};
    for (unsigned i = 0; i < 5; ++i) {
        int idx = phys_hash_lookup(presets[i]);
        CHECK(idx >= 0 && defs[idx].kind == PHYS_KIND_PRESET && phys_is_jason_preset(presets[i]));
    }
    CHECK(PHYS_PRESET_JASON_STOCK == 0xdbb85268u && PHYS_PRESET_JASON_BUFF == 0x6bd43b17u);
    CHECK(!phys_is_jason_preset(LUCIA_PRESET) && phys_hash_lookup(LUCIA_PRESET) < 0);

    // No duplicate hashes, or lookups would be ambiguous.
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j)
            CHECK(defs[i].hash != defs[j].hash);

    const uint32_t keys[5] = {0x36313cc7u, 0x02484ea6u, 0x6b3fb5a6u, 0x179c8d5cu, 0x63d3733du};
    for (unsigned i = 0; i < 5; ++i)
        CHECK(phys_is_bodyshape_tag(keys[i]));
    CHECK(!phys_is_bodyshape_tag(0x11111111u));
}

// Mirrors of the runtime structs documented in the MIT-licensed
// gtavi-ps5-qol-payloads mandy_patch_spec.h; the probe's offsets must agree.
struct ref_item_slot {
    uint64_t vtable; uint32_t items_cap; uint32_t items_count; uint64_t items_ptr;
    uint32_t hash_group_count; uint32_t hash_elem_count; uint64_t hash_groups;
    uint8_t is_loaded; uint8_t pad_29[7];
};
struct ref_tag_entry {
    uint32_t key; uint32_t pad_04; uint32_t values_cap; uint32_t values_cnt; uint64_t values_ptr;
};
struct ref_item {
    uint32_t id; uint32_t parent; uint32_t states_cap; int32_t states_count; uint64_t states_ptr;
    uint32_t category; uint8_t rsvd_1c[0x0C]; uint8_t tags_is_sorted; uint8_t pad_29[7];
    uint64_t tags_ptr; uint16_t tags_count; uint16_t tags_cap; uint32_t pad_3c; uint8_t rsvd_40[0x18];
};

static void test_layout_facts(void)
{
    CHECK(sizeof(struct ref_item_slot) == PHYS_SLOT_STRIDE && PHYS_SLOT_STRIDE == 48);
    CHECK(offsetof(struct ref_item_slot, vtable) == PHYS_SLOT_OFF_VTABLE);
    CHECK(offsetof(struct ref_item_slot, items_count) == PHYS_SLOT_OFF_ITEMS_COUNT);
    CHECK(offsetof(struct ref_item_slot, items_ptr) == PHYS_SLOT_OFF_ITEMS_PTR);
    CHECK(offsetof(struct ref_item_slot, is_loaded) == PHYS_SLOT_OFF_IS_LOADED);

    CHECK(sizeof(struct ref_item) == PHYS_ITEM_STRIDE && PHYS_ITEM_STRIDE == 0x58);
    CHECK(offsetof(struct ref_item, id) == PHYS_ITEM_OFF_ID);
    CHECK(offsetof(struct ref_item, parent) == PHYS_ITEM_OFF_PARENT);
    CHECK(offsetof(struct ref_item, category) == PHYS_ITEM_OFF_CATEGORY);
    CHECK(offsetof(struct ref_item, tags_ptr) == PHYS_ITEM_OFF_TAGS_PTR);
    CHECK(offsetof(struct ref_item, tags_count) == PHYS_ITEM_OFF_TAGS_COUNT);

    CHECK(sizeof(struct ref_tag_entry) == PHYS_TAG_STRIDE);
    CHECK(offsetof(struct ref_tag_entry, key) == PHYS_TAG_OFF_KEY);
    CHECK(offsetof(struct ref_tag_entry, values_cnt) == PHYS_TAG_OFF_VALUES_CNT);
    CHECK(offsetof(struct ref_tag_entry, values_ptr) == PHYS_TAG_OFF_VALUES_PTR);

    CHECK(PHYS_RVA_SLOTS_PTR == 0xE55FB00u && PHYS_RVA_SLOTS_COUNT == 0xE55FAFCu);
    CHECK(PHYS_RVA_SLOTS_CAP == 0xE55FAF8u && PHYS_RVA_ITEM_SLOT_VTABLE == 0xA2B38D0u);

    CHECK(phys_valid_ptr(0x200000000) && !phys_valid_ptr(0) && !phys_valid_ptr(0x200000001));
    CHECK(!phys_valid_ptr(UINT64_C(0x0000800000000000)) && !phys_valid_ptr(0xFFFF));
    CHECK(phys_valid_range(0x200000000, 16) && !phys_valid_range(0x200000000, 0));
    CHECK(!phys_valid_range(UINT64_C(0x00007FFFFFFFFFF0), 0x20) && !phys_valid_range(0x100, 4));
    CHECK(!phys_valid_range(UINT64_C(0xFFFFFFFFFFFFFFF0), 0x20));
    CHECK(phys_float_finite(1.0f) && !phys_float_finite(phys_bits_to_float(0x7f800000u)));
    CHECK(!phys_float_finite(phys_bits_to_float(0x7fc00000u)));
}

// ---------------------------------------------------------------------------
// Catalog probe
// ---------------------------------------------------------------------------
static const PhysCatalogMatch *find_match(const PhysCatalog *c, uint32_t slot, uint32_t item,
                                          uint32_t key, uint16_t value_idx)
{
    for (uint32_t i = 0; i < c->match_count; ++i)
        if (c->matches[i].slot_idx == slot && c->matches[i].item_idx == item &&
            c->matches[i].tag_key == key && c->matches[i].value_idx == value_idx)
            return &c->matches[i];
    return NULL;
}

static void test_catalog_probe(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_catalog(&fm);
    Snapshot snap = fm_snapshot(&fm);
    PhysMem mem = fm_mem(&fm);
    PhysCatalog *c = (PhysCatalog *)malloc(sizeof(*c));
    CHECK(c != NULL);

    CHECK(phys_catalog_probe(&mem, EBOOT, c));
    CHECK(c->scanned && !c->truncated && !c->budget_exhausted && c->error[0] == '\0');
    CHECK(c->slots_ptr == SLOTS_VA && c->slots_count == 6 && c->slots_walked == 6);
    CHECK(c->slots_loaded == 3 && c->slots_skipped == 3); // 0, 4, 5 loaded; 1, 2, 3 skipped
    CHECK(c->items_seen == 302);
    CHECK(c->match_total == 11 && c->match_count == 11);
    CHECK(c->primary_tags == 5 && c->primary_stock == 3 && c->primary_buff == 0);
    CHECK(c->read_failures == 3); // slot 4 items, item 271 tags, item 274 values
    CHECK(fm.writes == 0);        // the probe never writes
    CHECK(fm.bulk_begin == 1 && fm.bulk_end == 1);
    CHECK(fm_same(&fm, &snap));

    const PhysCatalogMatch *m = find_match(c, 0, 5, PHYS_TAG_BODYSHAPE_PRIMARY, 0);
    CHECK(m && m->kind == PHYS_MATCH_TAG_KEY && m->orig_val == PHYS_PRESET_JASON_STOCK);
    CHECK(m->cur_val == PHYS_PRESET_JASON_STOCK && m->value_addr == g_val_item5);
    CHECK(m->item_addr == item0(5) && m->item_id == 0x1005u && m->values_cnt == 1);
    CHECK(m->tag_addr == TAGS_VA + PHYS_TAG_STRIDE && m->category == 0xCA7E0005u);

    m = find_match(c, 0, 130, PHYS_TAG_BODYSHAPE_PRIMARY, 0);
    CHECK(m && m->value_addr == g_val_item130 && m->tag_addr == g_tag_item130);
    m = find_match(c, 0, 130, PHYS_TAG_BODYSHAPE_SECONDARY, 0);
    CHECK(m && m->kind == PHYS_MATCH_TAG_KEY && m->orig_val == 0x12345678u);
    m = find_match(c, 0, 200, PHYS_TAG_BODYSHAPE_PRIMARY, 0);
    CHECK(m && m->orig_val == LUCIA_PRESET && m->value_addr == g_val_lucia);
    m = find_match(c, 0, 250, 0x22222222u, 1);
    CHECK(m && m->kind == PHYS_MATCH_TAG_VALUE && m->orig_val == PHYS_PRESET_JASON_STEP3);
    CHECK(find_match(c, 0, 250, 0x22222222u, 0) == NULL); // the non-preset value is not reported
    m = find_match(c, 0, 260, 0, 0);
    CHECK(m && m->kind == PHYS_MATCH_ITEM_ID && m->orig_val == PHYS_PRESET_JASON_BUFF &&
          m->value_addr == 0 && m->tag_addr == 0);
    m = find_match(c, 0, 273, PHYS_TAG_BODYSHAPE_PRIMARY, 0);
    CHECK(m && m->value_addr == 0 && m->values_cnt == 0);
    m = find_match(c, 0, 274, PHYS_TAG_BODYSHAPE_PRIMARY, 0);
    CHECK(m && m->value_addr == 0 && m->values_cnt == 1);
    m = find_match(c, 0, 275, PHYS_TAG_HEADSCALE, 0);
    CHECK(m && m->orig_val == 0x3dcccccdu);
    m = find_match(c, 5, 1, PHYS_TAG_BODYSHAPE_PRIMARY, 0);
    CHECK(m && m->value_addr == g_val_slot5 && m->values_cnt == 2);
    m = find_match(c, 5, 1, PHYS_TAG_BODYSHAPE_PRIMARY, 1);
    CHECK(m && m->orig_val == 0x77777777u && m->value_addr == g_val_slot5 + 4);
    // Nothing from the unloaded or wrong-vtable slots, nor the hostile items.
    for (uint32_t i = 0; i < c->match_count; ++i) {
        CHECK(c->matches[i].slot_idx == 0 || c->matches[i].slot_idx == 5);
        CHECK(c->matches[i].item_idx < 270 || c->matches[i].item_idx > 272);
    }
    CHECK(phys_preset_eligible(c) == 3);

    // cur_val follows the game; orig_val does not.
    put32(&fm, g_val_lucia, 0xABCDEF01u);
    phys_catalog_refresh(&mem, c, 0, c->match_count);
    m = find_match(c, 0, 200, PHYS_TAG_BODYSHAPE_PRIMARY, 0);
    CHECK(m->orig_val == LUCIA_PRESET && m->cur_val == 0xABCDEF01u);

    free(c);
    snapshot_free(&snap);
    fm_free(&fm);
}

static void test_catalog_bounds(void)
{
    PhysCatalog *c = (PhysCatalog *)malloc(sizeof(*c));
    CHECK(c != NULL);

    // Unreadable globals: a clean failure, never a dereference.
    FakeMem empty;
    memset(&empty, 0, sizeof(empty));
    PhysMem emem = fm_mem(&empty);
    CHECK(!phys_catalog_probe(&emem, EBOOT, c) && !c->scanned && c->error[0] != '\0');
    CHECK(!phys_catalog_probe(NULL, EBOOT, c) && !phys_catalog_probe(&emem, 0, c));
    CHECK(phys_preset_eligible(c) == 0);

    // Catalog not loaded yet: zero slots or a null pointer.
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    fm_add(&fm, EBOOT + UINT64_C(0x0E55F000), 0x1000, 0, false);
    PhysMem mem = fm_mem(&fm);
    CHECK(phys_catalog_probe(&mem, EBOOT, c) && c->match_total == 0 && c->slots_loaded == 0);
    CHECK(strstr(c->error, "not loaded") != NULL);
    put32(&fm, EBOOT + PHYS_RVA_SLOTS_COUNT, 5);
    put64(&fm, EBOOT + PHYS_RVA_SLOTS_PTR, 0x1234); // below the valid range
    CHECK(phys_catalog_probe(&mem, EBOOT, c) && c->slots_walked == 0);
    put64(&fm, EBOOT + PHYS_RVA_SLOTS_PTR, UNMAPPED); // plausible but unmapped
    CHECK(phys_catalog_probe(&mem, EBOOT, c) && c->slots_walked == 5 && c->slots_skipped == 5);
    CHECK(c->read_failures == 5 && c->match_total == 0);

    // A slot count far past the cap is clamped to PHYS_MAX_SLOTS, and a
    // catalog that would take millions of reads stops at the read budget.
    // Every slot aliases one 65536-item array whose items share one tag.
    fm_add(&fm, SLOTS_VA, PHYS_MAX_SLOTS * PHYS_SLOT_STRIDE, 0, false);
    fm_add(&fm, ITEMS0_VA, (size_t)PHYS_MAX_ITEMS_PER_SLOT * PHYS_ITEM_STRIDE, 0, false);
    fm_add(&fm, TAGS_VA, 0x100, 0, false);
    fm_add(&fm, VALUES_VA, 0x100, 0, false);
    put32(&fm, EBOOT + PHYS_RVA_SLOTS_COUNT, 100000);
    put64(&fm, EBOOT + PHYS_RVA_SLOTS_PTR, SLOTS_VA);
    put32(&fm, TAGS_VA + PHYS_TAG_OFF_KEY, PHYS_TAG_BODYSHAPE_PRIMARY);
    put32(&fm, TAGS_VA + PHYS_TAG_OFF_VALUES_CNT, 0xFFFFFFFFu); // clamped to 8 values
    put64(&fm, TAGS_VA + PHYS_TAG_OFF_VALUES_PTR, VALUES_VA);
    put32(&fm, VALUES_VA, PHYS_PRESET_JASON_STOCK);
    for (unsigned s = 0; s < PHYS_MAX_SLOTS; ++s)
        set_slot(&fm, s, EBOOT + PHYS_RVA_ITEM_SLOT_VTABLE, PHYS_MAX_ITEMS_PER_SLOT, ITEMS0_VA, 1);
    for (unsigned i = 0; i < PHYS_MAX_ITEMS_PER_SLOT; ++i) {
        put64(&fm, item0(i) + PHYS_ITEM_OFF_TAGS_PTR, TAGS_VA);
        put16(&fm, item0(i) + PHYS_ITEM_OFF_TAGS_COUNT, 1);
    }
    CHECK(phys_catalog_probe(&mem, EBOOT, c));
    CHECK(c->slots_count == 100000 && c->slots_walked <= PHYS_MAX_SLOTS);
    CHECK(c->budget_exhausted && c->reads == PHYS_CATALOG_READ_BUDGET);
    CHECK(c->truncated && c->match_count == PHYS_MAX_CATALOG_MATCHES);
    CHECK(c->match_total > PHYS_MAX_CATALOG_MATCHES);
    CHECK(c->matches[0].values_cnt == 0xFFFF && c->matches[7].value_idx == 7);
    CHECK(fm.writes == 0);

    free(c);
    fm_free(&fm);
}

// ---------------------------------------------------------------------------
// Journal
// ---------------------------------------------------------------------------
static void test_journal(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    const uint64_t base = UINT64_C(0x0000000700000000);
    fm_add(&fm, base, (PHYS_MAX_JOURNAL + 16u) * 4u, 0, false);
    PhysMem mem = fm_mem(&fm);
    PhysJournal *j = (PhysJournal *)malloc(sizeof(*j));
    CHECK(j != NULL);
    phys_journal_init(j);
    PhysApplyStats st;

    put32(&fm, base, 100);
    put32(&fm, base + 4, 0xFEEDu); // guard word
    Snapshot snap = fm_snapshot(&fm);

    // Wrong expected original: untouched.
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 999, 200, 0, 0) == PHYS_W_STALE);
    CHECK(get32(&fm, base) == 100 && phys_journal_active(j, PHYS_JK_ALL) == 0);
    // Writing the original over the original is a no-op with no entry.
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 100, 0, 0) == PHYS_W_UNCHANGED);
    CHECK(j->count == 0 && fm.writes == 0);
    // Guard mismatch: untouched.
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 200, base + 4, 0xBEEF) == PHYS_W_STALE);
    CHECK(get32(&fm, base) == 100);

    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 200, base + 4, 0xFEED) == PHYS_W_OK);
    CHECK(get32(&fm, base) == 200 && phys_journal_active(j, PHYS_JK_CATALOG) == 1);
    CHECK(phys_journal_active(j, PHYS_JK_FLOAT) == 0);
    CHECK(j->e[0].orig == 100 && j->e[0].written == 200);
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 200, base + 4, 0xFEED) == PHYS_W_UNCHANGED);
    // A second value keeps the first original.
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 300, base + 4, 0xFEED) == PHYS_W_OK);
    CHECK(get32(&fm, base) == 300 && j->e[0].orig == 100 && j->count == 1);
    // Setting the original retires the entry and restores the bytes exactly.
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 100, base + 4, 0xFEED) == PHYS_W_OK);
    CHECK(phys_journal_active(j, PHYS_JK_ALL) == 0 && fm_same(&fm, &snap));

    // Restore honours the kind mask.
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 200, 0, 0) == PHYS_W_OK);
    put32(&fm, base + 8, 7);
    CHECK(phys_journal_set(j, &mem, PHYS_JK_FLOAT, base + 8, 7, 8, 0, 0) == PHYS_W_OK);
    phys_journal_restore(j, &mem, PHYS_JK_FLOAT, &st);
    CHECK(st.targeted == 1 && st.written == 1 && get32(&fm, base + 8) == 7);
    CHECK(get32(&fm, base) == 200 && phys_journal_active(j, PHYS_JK_ALL) == 1);

    // The game rewrote the value: the journal must leave it alone and let go.
    put32(&fm, base, 555);
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 300, 0, 0) == PHYS_W_STALE);
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.targeted == 1 && st.stale == 1 && st.written == 0);
    CHECK(get32(&fm, base) == 555 && phys_journal_active(j, PHYS_JK_ALL) == 0);
    CHECK(j->stale_total == 1);

    // The game itself put the original back: retired without a write.
    put32(&fm, base, 100);
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 200, 0, 0) == PHYS_W_OK);
    put32(&fm, base, 100);
    unsigned writes = fm.writes;
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.unchanged == 1 && fm.writes == writes && phys_journal_active(j, PHYS_JK_ALL) == 0);

    // Failed writes leave no active entry and no change.
    fm.fail_writes = true;
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 200, 0, 0) == PHYS_W_IO);
    CHECK(get32(&fm, base) == 100 && phys_journal_active(j, PHYS_JK_ALL) == 0);
    fm.fail_writes = false;
    // A failed restore keeps the entry so a later reset can retry.
    CHECK(phys_journal_set(j, &mem, PHYS_JK_CATALOG, base, 100, 200, 0, 0) == PHYS_W_OK);
    fm.fail_writes = true;
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.failed == 1 && phys_journal_active(j, PHYS_JK_ALL) == 1 && get32(&fm, base) == 200);
    fm.fail_writes = false;
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.written == 1 && get32(&fm, base) == 100);

    // Unmapped and invalid addresses.
    CHECK(phys_journal_set(j, &mem, PHYS_JK_FLOAT, UNMAPPED, 0, 1, 0, 0) == PHYS_W_IO);
    CHECK(phys_journal_set(j, &mem, PHYS_JK_FLOAT, 8, 0, 1, 0, 0) == PHYS_W_IO);
    CHECK(phys_journal_set(NULL, &mem, PHYS_JK_FLOAT, base, 0, 1, 0, 0) == PHYS_W_IO);

    // Capacity: the journal fills, refuses further edits without touching
    // memory, then reuses retired entries.
    phys_journal_init(j);
    for (uint32_t i = 0; i < PHYS_MAX_JOURNAL + 16u; ++i)
        put32(&fm, base + 4u * i, i);
    for (uint32_t i = 0; i < PHYS_MAX_JOURNAL; ++i)
        CHECK(phys_journal_set(j, &mem, PHYS_JK_FLOAT, base + 4u * i, i, i + 1000000u, 0, 0) == PHYS_W_OK);
    uint64_t extra = base + 4u * PHYS_MAX_JOURNAL;
    CHECK(phys_journal_set(j, &mem, PHYS_JK_FLOAT, extra, PHYS_MAX_JOURNAL, 5, 0, 0) == PHYS_W_FULL);
    CHECK(get32(&fm, extra) == PHYS_MAX_JOURNAL);
    CHECK(phys_journal_active(j, PHYS_JK_ALL) == PHYS_MAX_JOURNAL);
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.written == PHYS_MAX_JOURNAL && phys_journal_active(j, PHYS_JK_ALL) == 0);
    for (uint32_t i = 0; i < PHYS_MAX_JOURNAL + 16u; ++i)
        CHECK(get32(&fm, base + 4u * i) == i);
    CHECK(phys_journal_set(j, &mem, PHYS_JK_FLOAT, extra, PHYS_MAX_JOURNAL, 5, 0, 0) == PHYS_W_OK);
    CHECK(j->count == 1 && get32(&fm, extra) == 5);

    free(j);
    snapshot_free(&snap);
    fm_free(&fm);
}

// ---------------------------------------------------------------------------
// Preset swap
// ---------------------------------------------------------------------------
static void test_preset_swap(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_catalog(&fm);
    Snapshot snap = fm_snapshot(&fm);
    PhysMem mem = fm_mem(&fm);
    PhysCatalog *c = (PhysCatalog *)malloc(sizeof(*c));
    PhysJournal *j = (PhysJournal *)malloc(sizeof(*j));
    CHECK(c != NULL && j != NULL);
    phys_journal_init(j);
    PhysApplyStats st;
    CHECK(phys_catalog_probe(&mem, EBOOT, c));

    // stock on a pristine catalog writes nothing.
    phys_preset_apply(c, j, &mem, false, false, &st);
    CHECK(st.targeted == 3 && st.unchanged == 3 && st.written == 0 && fm.writes == 0);

    phys_preset_apply(c, j, &mem, true, false, &st);
    CHECK(st.targeted == 3 && st.written == 3 && st.stale == 0 && st.failed == 0);
    CHECK(get32(&fm, g_val_item5) == PHYS_PRESET_JASON_BUFF);
    CHECK(get32(&fm, g_val_item130) == PHYS_PRESET_JASON_BUFF);
    CHECK(get32(&fm, g_val_slot5) == PHYS_PRESET_JASON_BUFF);
    CHECK(get32(&fm, g_val_slot5 + 4) == 0x77777777u);          // sibling value untouched
    CHECK(get32(&fm, g_val_lucia) == LUCIA_PRESET);             // Lucia untouched
    CHECK(get32(&fm, g_val_item130 + 16) == 0x12345678u);       // secondary tag untouched
    CHECK(fm.writes == 3 && phys_journal_active(j, PHYS_JK_CATALOG) == 3);
    CHECK(find_match(c, 0, 5, PHYS_TAG_BODYSHAPE_PRIMARY, 0)->cur_val == PHYS_PRESET_JASON_BUFF);
    CHECK(find_match(c, 0, 5, PHYS_TAG_BODYSHAPE_PRIMARY, 0)->orig_val == PHYS_PRESET_JASON_STOCK);
    // Original bytes were journaled.
    for (uint32_t i = 0; i < j->count; ++i)
        CHECK(j->e[i].orig == PHYS_PRESET_JASON_STOCK && j->e[i].written == PHYS_PRESET_JASON_BUFF);

    // Idempotent.
    phys_preset_apply(c, j, &mem, true, false, &st);
    CHECK(st.unchanged == 3 && st.written == 0 && fm.writes == 3);

    // Back to stock: byte-for-byte identical to the pristine memory.
    phys_preset_apply(c, j, &mem, false, false, &st);
    CHECK(st.written == 3 && phys_journal_active(j, PHYS_JK_ALL) == 0);
    CHECK(fm_same(&fm, &snap));

    // Game activity between buff and restore.
    phys_preset_apply(c, j, &mem, true, false, &st);
    put32(&fm, g_val_item5, 0x0BADF00Du);                     // the game rewrote one value
    put32(&fm, g_tag_item130 + PHYS_TAG_OFF_KEY, 0x5555u);    // another tag array was recycled
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.targeted == 3 && st.written == 1 && st.stale == 2);
    CHECK(get32(&fm, g_val_item5) == 0x0BADF00Du);            // not clobbered
    CHECK(get32(&fm, g_val_item130) == PHYS_PRESET_JASON_BUFF); // no longer ours to touch
    CHECK(get32(&fm, g_val_slot5) == PHYS_PRESET_JASON_STOCK);
    CHECK(phys_journal_active(j, PHYS_JK_ALL) == 0);

    // Write failures: nothing changes and nothing stays journaled.
    fm_free(&fm);
    snapshot_free(&snap);
    memset(&fm, 0, sizeof(fm));
    build_catalog(&fm);
    snap = fm_snapshot(&fm);
    mem = fm_mem(&fm);
    phys_journal_init(j);
    CHECK(phys_catalog_probe(&mem, EBOOT, c));
    fm.fail_writes = true;
    phys_preset_apply(c, j, &mem, true, false, &st);
    CHECK(st.failed == 3 && st.written == 0 && phys_journal_active(j, PHYS_JK_ALL) == 0);
    CHECK(fm_same(&fm, &snap));
    fm.fail_writes = false;

    // Leftover buff values from an instance that died without restoring.
    put32(&fm, g_val_item5, PHYS_PRESET_JASON_BUFF);
    CHECK(phys_catalog_probe(&mem, EBOOT, c));
    CHECK(c->primary_stock == 2 && c->primary_buff == 1 && phys_preset_eligible(c) == 2);
    phys_preset_apply(c, j, &mem, false, false, &st); // without force: left alone
    CHECK(get32(&fm, g_val_item5) == PHYS_PRESET_JASON_BUFF && st.written == 0);
    phys_preset_apply(c, j, &mem, true, true, &st);   // force only applies to stock
    CHECK(st.targeted == 2 && get32(&fm, g_val_item5) == PHYS_PRESET_JASON_BUFF);
    phys_preset_apply(c, j, &mem, false, true, &st);
    CHECK(st.targeted == 3 && st.written == 3);
    CHECK(c->primary_buff == 0 && c->primary_stock == 3 && phys_preset_eligible(c) == 3);
    CHECK(fm_same(&fm, &snap) && phys_journal_active(j, PHYS_JK_ALL) == 0);

    free(c);
    free(j);
    snapshot_free(&snap);
    fm_free(&fm);
}

// ---------------------------------------------------------------------------
// Heap scan
// ---------------------------------------------------------------------------
static const PhysCluster *cluster_at(const PhysHeap *h, uint64_t addr)
{
    for (uint32_t i = 0; i < h->cluster_count; ++i)
        if (h->clusters[i].addr == addr)
            return &h->clusters[i];
    return NULL;
}

static const PhysPresetHit *preset_at(const PhysHeap *h, uint64_t addr)
{
    for (uint32_t i = 0; i < h->preset_count; ++i)
        if (h->presets[i].addr == addr)
            return &h->presets[i];
    return NULL;
}

static void test_heap_clusters(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_slab(&fm);
    Snapshot snap = fm_snapshot(&fm);
    PhysHeap *h = (PhysHeap *)malloc(sizeof(*h));
    CHECK(h != NULL && phys_heap_init(h));
    ScanCtx sc;
    memset(&sc, 0, sizeof(sc));

    run_scan(h, &fm, &sc, 0, PHYS_DEFAULT_SCAN_BYTES, PHYS_DEFAULT_SCAN_MS);
    CHECK(h->scanned && h->complete && h->next_addr == 0 && h->pass == 1);
    CHECK(!h->stopped_bytes && !h->stopped_time && !h->stopped_hits && !h->aborted);
    CHECK(h->bytes_scanned == SLAB_SIZE && h->regions_total == 1 && h->regions_scanned == 1);
    CHECK(sc.chunks == 3);
    CHECK(h->hit_count == 50); // A 16, B 14, C 3, D 6, E 1, F 1, G 9
    CHECK(fm.writes == 0 && fm_same(&fm, &snap)); // read-only

    CHECK(h->cluster_total == 4 && h->cluster_count == 4 && h->verified_clusters == 3);

    // A: array of {rig input, float}, with the stock preset id just before it.
    const PhysCluster *a = cluster_at(h, SLAB_A + 8);
    CHECK(a && a->distinct_muscles == 14 && a->member_count == 15 && a->span == 0x74);
    CHECK(a->near_preset && a->preset_hash == PHYS_PRESET_JASON_STOCK && a->preset_addr == SLAB_A);
    CHECK(a->layout[PHYS_KIND_MUSCLE_INPUT].verified && a->layout[PHYS_KIND_MUSCLE_INPUT].delta == 4);
    CHECK(a->layout[PHYS_KIND_MUSCLE_INPUT].total == 14 && a->layout[PHYS_KIND_MUSCLE_INPUT].compatible == 14);
    CHECK(a->layout[PHYS_KIND_MUSCLE_INPUT].nonzero == 11);
    CHECK(a->layout[PHYS_KIND_MUSCLE_CTRL].total == 0 && !a->layout[PHYS_KIND_MUSCLE_CTRL].verified);
    CHECK(a->slot_count == 14);
    for (uint32_t s = 0; s < a->slot_count; ++s) {
        const PhysFloatSlot *slot = &h->slots[a->slot_first + s];
        CHECK(slot->hash == kGivenInputs[s]);
        CHECK(slot->hash_addr == SLAB_A + 8 + 8u * s && slot->float_addr == slot->hash_addr + 4);
        CHECK(slot->orig_bits == phys_float_to_bits(kStockVals[s]));
    }
    // The head-scale input is listed as a member but never becomes a slot.
    CHECK(a->members[14].off == 0x70 && a->members[14].def == (uint16_t)phys_hash_lookup(0x9c978205u));

    // B: parallel arrays 0x40 apart; the zero padding must not win.
    const PhysCluster *b = cluster_at(h, SLAB_B);
    CHECK(b && b->distinct_muscles == 14 && b->member_count == 14 && !b->near_preset);
    CHECK(b->layout[PHYS_KIND_MUSCLE_CTRL].verified && b->layout[PHYS_KIND_MUSCLE_CTRL].delta == 0x40);
    CHECK(b->layout[PHYS_KIND_MUSCLE_CTRL].nonzero == 14 && b->slot_count == 14);
    CHECK(h->slots[b->slot_first + 13].float_addr == SLAB_B + 0x40 + 4 * 13);
    CHECK(h->slots[b->slot_first + 13].hash == ctrl_id(13));

    // C: three distinct muscles are not a cluster.
    CHECK(cluster_at(h, SLAB_C) == NULL);

    // D: a cluster with no float layout stays unverified and yields no slots.
    const PhysCluster *d = cluster_at(h, SLAB_D);
    CHECK(d && d->distinct_muscles == 6 && !d->layout[PHYS_KIND_MUSCLE_INPUT].verified);
    CHECK(d->layout[PHYS_KIND_MUSCLE_INPUT].compatible == 0 && d->slot_count == 0);

    // G: found although it straddles the 64 KiB chunk boundary.
    const PhysCluster *g = cluster_at(h, SLAB_G);
    // The preset id 0x60 past its first hash sits inside the window, so it is a member.
    CHECK(g && g->distinct_muscles == 8 && g->member_count == 9 && g->span == 0x64);
    CHECK(g->layout[PHYS_KIND_MUSCLE_CTRL].verified && g->layout[PHYS_KIND_MUSCLE_CTRL].delta == 4);
    CHECK(g->near_preset && g->preset_hash == PHYS_PRESET_JASON_STEP3 && g->slot_count == 8);

    CHECK(h->slot_count == 36 && !h->slots_truncated);
    // Clusters next to a preset id receive their slots first.
    CHECK(a->slot_first == 0 && g->slot_first == 14 && b->slot_first == 22);

    // Preset ids: near muscle hashes (A, G) or near muscle-like floats (E);
    // a bare id (F) is counted but not reported.
    CHECK(h->preset_raw_total == 4 && h->preset_total == 3 && h->preset_count == 3);
    const PhysPresetHit *pa = preset_at(h, SLAB_A);
    // Seven real values in [0.5, 1.0], plus the gcmusclemuffin rig input itself:
    // 0x3f088cd7 reads as 0.53 when taken for a float.
    CHECK(pa && pa->hash == PHYS_PRESET_JASON_STOCK && pa->near_muscle && pa->plausible_floats == 8);
    const PhysPresetHit *pe = preset_at(h, SLAB_E);
    CHECK(pe && pe->hash == PHYS_PRESET_JASON_BUFF && !pe->near_muscle && pe->plausible_floats == 6);
    CHECK(preset_at(h, SLAB + 0x10040u) && preset_at(h, SLAB_F) == NULL);
    CHECK(h->presets[0].hash != PHYS_PRESET_JASON_STEP3 && h->presets[1].hash != PHYS_PRESET_JASON_STEP3);

    const PhysHashDef *defs = NULL;
    phys_hash_defs(&defs);
    CHECK(h->def_counts[phys_hash_lookup(PHYS_PRESET_JASON_STOCK)] == 2);
    CHECK(h->def_counts[phys_hash_lookup(kGivenInputs[0])] == 3); // A, C, D
    CHECK(h->def_counts[phys_hash_lookup(ctrl_id(0))] == 2);      // B, G

    // Unaligned hashes are not hashes; random noise produces no hits.
    FakeMem noise;
    memset(&noise, 0, sizeof(noise));
    Region *nr = fm_add(&noise, SLAB, 0x20000, 0, true);
    uint32_t lcg = 12345;
    for (size_t i = 0; i + 4 <= nr->size; i += 4) {
        lcg = lcg * 1664525u + 1013904223u;
        uint32_t w = lcg;
        while (phys_hash_lookup(w) >= 0)
            w++;
        put32(&noise, SLAB + i, w);
    }
    for (unsigned i = 0; i < 14; ++i) { // real hashes at odd offsets
        uint8_t *p = fm_ptr(&noise, SLAB + 0x100 + 12u * i + 1, 4);
        p[0] = (uint8_t)kGivenInputs[i]; p[1] = (uint8_t)(kGivenInputs[i] >> 8);
        p[2] = (uint8_t)(kGivenInputs[i] >> 16); p[3] = (uint8_t)(kGivenInputs[i] >> 24);
    }
    // The unaligned plants may only register if they happen to form an aligned hash.
    uint32_t aligned_hits = 0;
    for (size_t i = 0; i + 4 <= nr->size; i += 4)
        if (phys_hash_lookup(get32(&noise, SLAB + i)) >= 0)
            aligned_hits++;
    run_scan(h, &noise, &sc, 0, PHYS_DEFAULT_SCAN_BYTES, PHYS_DEFAULT_SCAN_MS);
    CHECK(h->pass == 2 && h->hit_count == aligned_hits && aligned_hits == 0);
    CHECK(h->cluster_total == 0 && h->slot_count == 0 && h->preset_total == 0);
    fm_free(&noise);

    phys_heap_free(h);
    CHECK(h->hits == NULL);
    free(h);
    snapshot_free(&snap);
    fm_free(&fm);
}

static void test_heap_scan_driver(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_slab(&fm);
    // A second, later region and a hole the scanner must skip cleanly.
    const uint64_t second = UINT64_C(0x0000000680000000);
    fm_add(&fm, second, 0x10000, FILL_BYTE, true);
    for (unsigned i = 0; i < 5; ++i) {
        put32(&fm, second + 0x200 + 8u * i, kGivenInputs[i]);
        putf(&fm, second + 0x204 + 8u * i, 0.25f);
    }
    PhysHeap *h = (PhysHeap *)malloc(sizeof(*h));
    CHECK(h != NULL && phys_heap_init(h));
    ScanCtx sc;
    static uint8_t chunk[PHYS_SCAN_CHUNK];
    PhysMem mem = fm_mem(&fm);

    // Regions: the slab, an unbacked hole (reads return 0 bytes), the second region.
    PhysRegion regions[3] = {
        {second, second + 0x10000},
        {UINT64_C(0x0000000640000000), UINT64_C(0x0000000640040000)},
        {SLAB, SLAB + SLAB_SIZE},
    };
    memset(&sc, 0, sizeof(sc));
    sc.fm = &fm;
    PhysScanIo io = {&sc, scan_read, scan_now, scan_stop};
    phys_heap_scan(h, regions, 3, &io, &mem, chunk, 0, PHYS_DEFAULT_SCAN_BYTES, 1000);
    CHECK(regions[0].start == SLAB && regions[2].start == second); // sorted in place
    CHECK(h->complete && h->regions_scanned == 3);
    CHECK(h->bytes_scanned == SLAB_SIZE + 0x10000u); // the hole is not counted
    CHECK(sc.chunks == 3 + 1 + 1);                    // the hole costs a single probe
    CHECK(h->cluster_total == 5 && cluster_at(h, second + 0x200) != NULL);

    // Byte budget: stop after the first chunk, then continue from next_addr.
    memset(&sc, 0, sizeof(sc));
    sc.fm = &fm;
    phys_heap_scan(h, regions, 3, &io, &mem, chunk, 0, PHYS_SCAN_CHUNK, 1000);
    CHECK(!h->complete && h->stopped_bytes && h->next_addr == SLAB + PHYS_SCAN_CHUNK);
    CHECK(h->bytes_scanned == PHYS_SCAN_CHUNK && sc.chunks == 1);
    CHECK(cluster_at(h, SLAB_A + 8) != NULL && cluster_at(h, second + 0x200) == NULL);
    uint64_t resume = h->next_addr;
    phys_heap_scan(h, regions, 3, &io, &mem, chunk, resume, PHYS_DEFAULT_SCAN_BYTES, 1000);
    CHECK(h->complete && h->start_addr == resume && h->next_addr == 0);
    CHECK(h->bytes_scanned == SLAB_SIZE - PHYS_SCAN_CHUNK + 0x10000u);
    CHECK(cluster_at(h, SLAB_A + 8) == NULL && cluster_at(h, second + 0x200) != NULL);
    // A resume address inside a region is rounded down to a page.
    phys_heap_scan(h, regions, 3, &io, &mem, chunk, SLAB + 0x10123u, PHYS_DEFAULT_SCAN_BYTES, 1000);
    CHECK(h->complete && h->bytes_scanned == SLAB_SIZE - 0x10000u + 0x10000u);
    // Starting past everything scans nothing.
    phys_heap_scan(h, regions, 3, &io, &mem, chunk, second + 0x10000, PHYS_DEFAULT_SCAN_BYTES, 1000);
    CHECK(h->complete && h->bytes_scanned == 0 && h->regions_scanned == 0 && h->hit_count == 0);

    // Time budget: the fake clock advances 400 ms per reading.
    memset(&sc, 0, sizeof(sc));
    sc.fm = &fm;
    sc.tick_ms = 400;
    phys_heap_scan(h, regions, 3, &io, &mem, chunk, 0, PHYS_DEFAULT_SCAN_BYTES, 1000);
    CHECK(!h->complete && h->stopped_time && h->next_addr != 0 && h->bytes_scanned < SLAB_SIZE);
    CHECK(h->elapsed_ms >= 1000);

    // Abort request (daemon shutting down).
    memset(&sc, 0, sizeof(sc));
    sc.fm = &fm;
    sc.stop_after = 2;
    phys_heap_scan(h, regions, 3, &io, &mem, chunk, 0, PHYS_DEFAULT_SCAN_BYTES, 1000);
    CHECK(h->aborted && !h->complete && sc.chunks == 2 && h->next_addr == SLAB + 2u * PHYS_SCAN_CHUNK);

    // Hit list overflow: a region made only of one hash stops cleanly and
    // resumes at the chunk that did not fit.
    FakeMem dense;
    memset(&dense, 0, sizeof(dense));
    size_t full_chunks = PHYS_MAX_HITS / (PHYS_SCAN_CHUNK / 4u);
    size_t dense_size = (full_chunks + 1u) * PHYS_SCAN_CHUNK;
    fm_add(&dense, SLAB, dense_size, 0, true);
    for (size_t i = 0; i < dense_size; i += 4)
        put32(&dense, SLAB + i, kGivenInputs[0]);
    PhysRegion dr[1] = {{SLAB, SLAB + dense_size}};
    PhysMem dmem = fm_mem(&dense);
    memset(&sc, 0, sizeof(sc));
    sc.fm = &dense;
    phys_heap_scan(h, dr, 1, &io, &dmem, chunk, 0, PHYS_DEFAULT_SCAN_BYTES, 1000);
    CHECK(h->stopped_hits && !h->complete && h->hit_count == PHYS_MAX_HITS);
    CHECK(h->next_addr == SLAB + full_chunks * PHYS_SCAN_CHUNK && h->cluster_total == 0);
    phys_heap_scan(h, dr, 1, &io, &dmem, chunk, h->next_addr, PHYS_DEFAULT_SCAN_BYTES, 1000);
    CHECK(h->complete && h->hit_count == PHYS_SCAN_CHUNK / 4u);
    fm_free(&dense);

    // Bad arguments are ignored rather than dereferenced.
    phys_heap_scan(NULL, regions, 3, &io, &mem, chunk, 0, 1, 1);
    phys_heap_scan(h, regions, 3, NULL, &mem, chunk, 0, 1, 1);
    phys_heap_scan(h, regions, 3, &io, &mem, NULL, 0, 1, 1);

    phys_heap_free(h);
    free(h);
    fm_free(&fm);
}

// ---------------------------------------------------------------------------
// Muscle scaling
// ---------------------------------------------------------------------------
static bool close_to(float a, float b)
{
    return fabsf(a - b) < 1e-5f;
}

static void test_muscle_scale(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_slab(&fm);
    Snapshot snap = fm_snapshot(&fm);
    PhysMem mem = fm_mem(&fm);
    PhysHeap *h = (PhysHeap *)malloc(sizeof(*h));
    PhysJournal *j = (PhysJournal *)malloc(sizeof(*j));
    CHECK(h != NULL && j != NULL && phys_heap_init(h));
    phys_journal_init(j);
    PhysApplyStats st;
    ScanCtx sc;
    memset(&sc, 0, sizeof(sc));

    // No heap probe yet: refused, nothing written.
    CHECK(phys_muscle_apply(h, j, &mem, 1.25f, -1, &st) == PHYS_MUSCLE_NO_SLOTS);
    run_scan(h, &fm, &sc, 0, PHYS_DEFAULT_SCAN_BYTES, PHYS_DEFAULT_SCAN_MS);
    CHECK(h->slot_count == 36);

    // Bounds.
    CHECK(phys_muscle_apply(h, j, &mem, -0.01f, -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    CHECK(phys_muscle_apply(h, j, &mem, 5.01f, -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    CHECK(phys_muscle_apply(h, j, &mem, phys_bits_to_float(0x7fc00000u), -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    CHECK(phys_muscle_apply(h, j, &mem, phys_bits_to_float(0x7f800000u), -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    CHECK(phys_muscle_apply(h, j, &mem, 1.25f, 99, &st) == PHYS_MUSCLE_BAD_CLUSTER);
    CHECK(phys_muscle_apply(h, j, &mem, 1.25f, 2, &st) == PHYS_MUSCLE_BAD_CLUSTER); // D: unverified
    CHECK(fm.writes == 0 && fm_same(&fm, &snap));

    // Scale everything by 1.25.
    CHECK(phys_muscle_apply(h, j, &mem, 1.25f, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(st.targeted == 36 && st.written == 33 && st.unchanged == 3 && st.stale == 0 && st.failed == 0);
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C), 1.125f));            // back 0.90
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C + 8 * 12), 1.25f));    // biceps 1.00
    CHECK(get32(&fm, SLAB_A + 0x0C + 8 * 1) == 0);                // belly stays exactly 0
    CHECK(close_to(getf(&fm, SLAB_B + 0x40), 0.0625f));
    CHECK(close_to(getf(&fm, SLAB_G + 4), 0.75f));
    CHECK(close_to(getf(&fm, SLAB_A + 0x7C), 0.05f));             // head scale untouched
    CHECK(close_to(getf(&fm, SLAB_E + 4), 0.5f));                 // floats without a hash untouched
    CHECK(get32(&fm, SLAB_A + 8) == kGivenInputs[0]);             // hashes untouched
    CHECK(phys_journal_active(j, PHYS_JK_FLOAT) == 33);

    // A new scale starts from the probed original, it does not compound.
    CHECK(phys_muscle_apply(h, j, &mem, 0.5f, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C), 0.45f) && st.written == 33);
    // The upper bound is honoured and the product is clamped.
    CHECK(phys_muscle_apply(h, j, &mem, 2.5f, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C), 2.25f) && close_to(getf(&fm, SLAB_A + 0x0C + 8 * 12), 2.5f));
    // The raised 5.0 cap: biceps 1.00 reaches exactly 5.0.
    CHECK(phys_muscle_apply(h, j, &mem, 5.0f, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C), 4.5f) && getf(&fm, SLAB_A + 0x0C + 8 * 12) == 5.0f);
    CHECK(get32(&fm, SLAB_A + 0x0C + 8 * 1) == 0); // scaling 0 stays 0
    // Scale 0 flattens everything.
    CHECK(phys_muscle_apply(h, j, &mem, 0.0f, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(get32(&fm, SLAB_A + 0x0C) == 0 && get32(&fm, SLAB_G + 4) == 0);

    // Scale 1.0 is an exact restore.
    CHECK(phys_muscle_apply(h, j, &mem, 1.0f, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(st.written == 33 && phys_journal_active(j, PHYS_JK_ALL) == 0);
    CHECK(fm_same(&fm, &snap));

    // One cluster only.
    CHECK(phys_muscle_apply(h, j, &mem, 1.5f, 0, &st) == PHYS_MUSCLE_OK);
    CHECK(st.targeted == 14 && st.written == 11);
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C), 1.35f) && close_to(getf(&fm, SLAB_B + 0x40), 0.05f));
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.written == 11 && fm_same(&fm, &snap));

    // The game recycles a record after we scaled it: that float is left alone.
    CHECK(phys_muscle_apply(h, j, &mem, 1.25f, -1, &st) == PHYS_MUSCLE_OK);
    put32(&fm, SLAB_A + 8, 0x01020304u);        // hash of slot 0 replaced
    float recycled = getf(&fm, SLAB_A + 0x0C);
    putf(&fm, SLAB_G + 4, 0.123f);              // value of another slot rewritten
    CHECK(phys_muscle_apply(h, j, &mem, 1.5f, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(st.stale == 2 && st.written == 31);
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.stale == 2 && st.written == 31 && phys_journal_active(j, PHYS_JK_ALL) == 0);
    CHECK(getf(&fm, SLAB_A + 0x0C) == recycled && close_to(getf(&fm, SLAB_G + 4), 0.123f));
    // Everything else is back to the original bytes.
    put32(&fm, SLAB_A + 8, kGivenInputs[0]);
    putf(&fm, SLAB_A + 0x0C, kStockVals[0]);
    putf(&fm, SLAB_G + 4, 0.6f);
    CHECK(fm_same(&fm, &snap));

    // A truncated slot list requires naming a cluster.
    h->slots_truncated = true;
    CHECK(phys_muscle_apply(h, j, &mem, 1.25f, -1, &st) == PHYS_MUSCLE_NEED_CLUSTER);
    CHECK(phys_muscle_apply(h, j, &mem, 1.25f, 0, &st) == PHYS_MUSCLE_OK);
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(fm_same(&fm, &snap));

    phys_heap_free(h);
    free(h);
    free(j);
    snapshot_free(&snap);
    fm_free(&fm);
}

// ---------------------------------------------------------------------------
// Direct values and shredded tiers
// ---------------------------------------------------------------------------
// The tier table exactly as specified, in the spec's column order. Written out
// independently of physique_probe.c so a mis-ordered initializer is caught.
static const char *kSpecCols[14] = {
    "chest", "back", "shoulder", "biceps", "triceps", "upperarm", "forearm",
    "neck", "thigh", "calf", "butt", "hip", "belly", "muffin",
};
static const struct {
    const char *name;
    const char *label;
    float v[14];
} kSpecTiers[4] = {
    {"athletic", "Athletic",
     {0.45f, 0.95f, 0.85f, 1.05f, 0.80f, 0.60f, 0.75f, 0.80f, 0.55f, 0.60f, 0.40f, 0.25f, 0.05f, 0.05f}},
    {"bodybuilder", "Bodybuilder",
     {1.10f, 1.40f, 1.40f, 1.60f, 1.40f, 1.20f, 1.20f, 1.10f, 1.00f, 1.00f, 0.70f, 0.35f, 0.0f, 0.0f}},
    {"hulk", "Hulk",
     {2.00f, 2.20f, 2.20f, 2.50f, 2.20f, 2.00f, 2.00f, 1.60f, 1.80f, 1.60f, 1.00f, 0.45f, 0.0f, 0.0f}},
    {"max", "Max",
     {3.50f, 3.50f, 3.50f, 4.00f, 3.50f, 3.50f, 3.00f, 2.20f, 3.00f, 2.50f, 1.50f, 0.60f, 0.0f, 0.0f}},
};

// Spec value of muscle index `m` (kMuscleNames order) in tier `t`.
static float spec_value(unsigned t, unsigned m)
{
    for (unsigned c = 0; c < 14; ++c) {
        char full[32];
        snprintf(full, sizeof(full), "gcmuscle%s", kSpecCols[c]);
        if (!strcmp(full, kMuscleNames[m]))
            return kSpecTiers[t].v[c];
    }
    CHECK(!"muscle missing from spec");
    return -1.0f;
}

// Every slot of the three verified slab clusters holds `want(m)` exactly.
// A: {rig input, float} x14; B: control ids, floats at +0x40; G: 8 records.
static void check_slab_targets(FakeMem *fm, const float want[14])
{
    for (unsigned m = 0; m < 14; ++m) {
        CHECK(getf(fm, SLAB_A + 0x0C + 8u * m) == want[m]);
        CHECK(getf(fm, SLAB_B + 0x40 + 4u * m) == want[m]);
        if (want[m] == 0.0f) {
            CHECK(get32(fm, SLAB_A + 0x0C + 8u * m) == 0); // +0.0 exactly, never -0.0
            CHECK(get32(fm, SLAB_B + 0x40 + 4u * m) == 0);
        }
    }
    for (unsigned m = 0; m < 8; ++m)
        CHECK(getf(fm, SLAB_G + 4 + 8u * m) == want[m]);
    CHECK(close_to(getf(fm, SLAB_A + 0x7C), 0.05f)); // head scale never touched
    CHECK(close_to(getf(fm, SLAB_E + 4), 0.5f));     // floats without a hash untouched
}

static void test_muscle_values(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_slab(&fm);
    Snapshot snap = fm_snapshot(&fm);
    PhysMem mem = fm_mem(&fm);
    PhysHeap *h = (PhysHeap *)malloc(sizeof(*h));
    PhysJournal *j = (PhysJournal *)malloc(sizeof(*j));
    CHECK(h != NULL && j != NULL && phys_heap_init(h));
    phys_journal_init(j);
    PhysApplyStats st;
    ScanCtx sc;
    memset(&sc, 0, sizeof(sc));
    float want[14], target[14];

    // The tier table.
    const PhysMuscleTier *tiers = NULL;
    CHECK(phys_muscle_tiers(&tiers) == 4 && tiers != NULL);
    for (unsigned t = 0; t < 4; ++t) {
        CHECK(!strcmp(tiers[t].name, kSpecTiers[t].name) && !strcmp(tiers[t].label, kSpecTiers[t].label));
        CHECK(phys_muscle_tier_find(kSpecTiers[t].name) == &tiers[t]);
        for (unsigned m = 0; m < 14; ++m)
            CHECK(tiers[t].v[m] == spec_value(t, m));
        // Shredded: the waist never outgrows 0.05 and is flat from bodybuilder up.
        CHECK(tiers[t].v[PHYS_M_BELLY] <= 0.05f && tiers[t].v[PHYS_M_MUFFIN] <= 0.05f);
        if (t > 0)
            CHECK(tiers[t].v[PHYS_M_BELLY] == 0.0f && tiers[t].v[PHYS_M_MUFFIN] == 0.0f);
        for (unsigned m = 0; m < 14; ++m)
            CHECK(tiers[t].v[m] >= 0.0f && tiers[t].v[m] <= PHYS_MUSCLE_VALUE_MAX);
    }
    CHECK(phys_muscle_tier_find("stock") == NULL && phys_muscle_tier_find("Hulk") == NULL);
    CHECK(phys_muscle_tier_find("") == NULL && phys_muscle_tier_find(NULL) == NULL);
    CHECK(PHYS_M_CHEST == 4 && PHYS_M_BELLY == 1 && PHYS_M_MUFFIN == 7 && PHYS_M_TRICEPS == 13);

    // value= targets keep the waist lean unless asked.
    phys_muscle_value_targets(3.5f, false, target);
    for (unsigned m = 0; m < 14; ++m)
        CHECK(target[m] == ((m == PHYS_M_BELLY || m == PHYS_M_MUFFIN) ? 0.0f : 3.5f));
    phys_muscle_value_targets(3.5f, true, target);
    for (unsigned m = 0; m < 14; ++m)
        CHECK(target[m] == 3.5f);

    // No heap probe yet.
    CHECK(phys_muscle_set(h, j, &mem, target, -1, &st) == PHYS_MUSCLE_NO_SLOTS);
    run_scan(h, &fm, &sc, 0, PHYS_DEFAULT_SCAN_BYTES, PHYS_DEFAULT_SCAN_MS);
    CHECK(h->slot_count == 36);

    // Out-of-range or NaN targets are refused before anything is written.
    phys_muscle_value_targets(1.0f, true, target);
    target[PHYS_M_NECK] = 5.01f;
    CHECK(phys_muscle_set(h, j, &mem, target, -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    target[PHYS_M_NECK] = -0.01f;
    CHECK(phys_muscle_set(h, j, &mem, target, -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    target[PHYS_M_NECK] = phys_bits_to_float(0x7fc00000u);
    CHECK(phys_muscle_set(h, j, &mem, target, -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    CHECK(phys_muscle_set(h, j, &mem, NULL, -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    phys_muscle_value_targets(1.0f, true, target);
    CHECK(phys_muscle_set(h, j, &mem, target, 99, &st) == PHYS_MUSCLE_BAD_CLUSTER);
    CHECK(phys_muscle_set(h, j, &mem, target, 2, &st) == PHYS_MUSCLE_BAD_CLUSTER);
    CHECK(fm.writes == 0 && fm_same(&fm, &snap));

    // value=3.5: absolute, so low-baseline muscles (cluster B chest is 0.25,
    // Jason's live chest is 0.09) reach it too; belly and muffin go to 0.0
    // even where their original was non-zero (B: 0.10 and 0.40, G: 0.6).
    phys_muscle_value_targets(3.5f, false, want);
    CHECK(phys_muscle_set(h, j, &mem, want, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(st.targeted == 36 && st.written == 34 && st.unchanged == 2 && st.stale == 0 && st.failed == 0);
    check_slab_targets(&fm, want);
    CHECK(get32(&fm, SLAB_A + 8) == kGivenInputs[0]); // hashes untouched
    CHECK(phys_journal_active(j, PHYS_JK_FLOAT) == 34);

    // include_waist: belly and muffin follow the value.
    phys_muscle_value_targets(3.5f, true, want);
    CHECK(phys_muscle_set(h, j, &mem, want, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(st.written == 6 && st.unchanged == 30); // A, B and G belly + muffin
    check_slab_targets(&fm, want);
    CHECK(phys_journal_active(j, PHYS_JK_FLOAT) == 36);

    // The 5.0 cap is reachable.
    phys_muscle_value_targets(5.0f, true, want);
    CHECK(phys_muscle_set(h, j, &mem, want, -1, &st) == PHYS_MUSCLE_OK && st.written == 36);
    check_slab_targets(&fm, want);

    // Every tier lands exactly, switching tiers never compounds, and each
    // one is restored byte for byte.
    for (unsigned t = 0; t < 4; ++t) {
        const PhysMuscleTier *tier = phys_muscle_tier_find(kSpecTiers[t].name);
        for (unsigned m = 0; m < 14; ++m)
            want[m] = spec_value(t, m);
        CHECK(phys_muscle_set(h, j, &mem, tier->v, -1, &st) == PHYS_MUSCLE_OK);
        CHECK(st.targeted == 36 && st.stale == 0 && st.failed == 0);
        check_slab_targets(&fm, want);
        CHECK(phys_muscle_set(h, j, &mem, tier->v, -1, &st) == PHYS_MUSCLE_OK);
        CHECK(st.written == 0 && st.unchanged == 36); // idempotent
    }
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.stale == 0 && st.failed == 0 && phys_journal_active(j, PHYS_JK_ALL) == 0);
    CHECK(fm_same(&fm, &snap));

    // Writing each slot's original value back retires its entry exactly.
    // (max leaves A's belly and muffin at 0.0 and G's hip at 0.6: 3 unchanged.)
    CHECK(phys_muscle_set(h, j, &mem, phys_muscle_tier_find("max")->v, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(st.written == 33 && st.unchanged == 3);
    CHECK(phys_muscle_apply(h, j, &mem, 1.0f, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(st.written == 33 && phys_journal_active(j, PHYS_JK_ALL) == 0 && fm_same(&fm, &snap));
    // A target equal to the original is "unchanged", not a write: A's belly,
    // hip and muffin are 0.0, so value=0 with no waist leaves them alone.
    phys_muscle_value_targets(0.0f, false, want);
    CHECK(phys_muscle_set(h, j, &mem, want, 0, &st) == PHYS_MUSCLE_OK);
    CHECK(st.targeted == 14 && st.unchanged == 3 && st.written == 11);
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.written == 11 && fm_same(&fm, &snap));

    // One cluster only.
    CHECK(phys_muscle_set(h, j, &mem, phys_muscle_tier_find("hulk")->v, 1, &st) == PHYS_MUSCLE_OK);
    CHECK(st.targeted == 14 && st.written == 14);
    CHECK(getf(&fm, SLAB_B + 0x40 + 4u * PHYS_M_BICEPS) == 2.5f);
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C + 8u * PHYS_M_BICEPS), 1.0f));
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(fm_same(&fm, &snap));

    // The game recycles records after a tier: those floats are left alone,
    // on the next tier and on restore.
    CHECK(phys_muscle_set(h, j, &mem, phys_muscle_tier_find("bodybuilder")->v, -1, &st) == PHYS_MUSCLE_OK);
    put32(&fm, SLAB_A + 8, 0x01020304u); // hash of slot 0 replaced
    float recycled = getf(&fm, SLAB_A + 0x0C);
    putf(&fm, SLAB_G + 4, 0.123f);       // value of another slot rewritten
    CHECK(phys_muscle_set(h, j, &mem, phys_muscle_tier_find("max")->v, -1, &st) == PHYS_MUSCLE_OK);
    // 2 stale; B and G belly + muffin already 0, A's never journaled: 6 unchanged.
    CHECK(st.stale == 2 && st.unchanged == 6 && st.written == 28);
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    // bodybuilder journaled 34; max retired G's hip (back to its 0.6): 33 live, 2 stale.
    CHECK(st.stale == 2 && st.written == 31 && phys_journal_active(j, PHYS_JK_ALL) == 0);
    CHECK(getf(&fm, SLAB_A + 0x0C) == recycled && close_to(getf(&fm, SLAB_G + 4), 0.123f));
    put32(&fm, SLAB_A + 8, kGivenInputs[0]);
    putf(&fm, SLAB_A + 0x0C, kStockVals[0]);
    putf(&fm, SLAB_G + 4, 0.6f);
    CHECK(fm_same(&fm, &snap));

    // A truncated slot list requires naming a cluster here too.
    h->slots_truncated = true;
    CHECK(phys_muscle_set(h, j, &mem, phys_muscle_tier_find("max")->v, -1, &st) == PHYS_MUSCLE_NEED_CLUSTER);
    CHECK(fm_same(&fm, &snap));

    phys_heap_free(h);
    free(h);
    free(j);
    snapshot_free(&snap);
    fm_free(&fm);
}

// ---------------------------------------------------------------------------
// Endpoint layer
// ---------------------------------------------------------------------------
typedef struct {
    FakeMem *fm;
    unsigned calls;
    PhysHeapScanOpts last;
    bool fail;
} HostCtx;

static bool host_scan(void *ctx, PhysHeap *heap, const PhysHeapScanOpts *opts, char *err, size_t cap)
{
    HostCtx *hc = (HostCtx *)ctx;
    ScanCtx sc;
    hc->calls++;
    hc->last = *opts;
    if (hc->fail) {
        snprintf(err, cap, "sysctl \"failed\"");
        return false;
    }
    memset(&sc, 0, sizeof(sc));
    run_scan(heap, hc->fm, &sc, opts->start_addr, opts->max_bytes, opts->max_ms);
    return true;
}

static char g_body[PHYS_HTTP_BODY_CAP];

static int call(PhysApp *app, const char *method, const char *target)
{
    char path[256];
    PhysHttpReply reply;
    memset(&reply, 0, sizeof(reply));
    reply.status = 200;
    reply.content_type = "application/json";
    reply.body = g_body;
    reply.cap = sizeof(g_body);
    g_body[0] = '\0';
    snprintf(path, sizeof(path), "%s", target);
    char *query = strchr(path, '?');
    if (query)
        *query++ = '\0';
    phys_app_handle(app, method, path, query ? query : "", &reply);
    CHECK(!reply.overflow && reply.len == strlen(g_body));
    if (!strcmp(reply.content_type, "application/json"))
        CHECK(json_valid(g_body));
    return reply.status;
}

static bool has(const char *needle)
{
    return strstr(g_body, needle) != NULL;
}

static void test_api(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_catalog(&fm);
    build_slab(&fm);
    Snapshot snap = fm_snapshot(&fm);
    HostCtx hc = {&fm, 0, {0, 0, 0, false, false}, false};
    PhysApp *app = (PhysApp *)malloc(sizeof(*app));
    CHECK(app != NULL && phys_app_init(app));
    app->mem = fm_mem(&fm);
    app->heap_scan = host_scan;
    app->host_ctx = &hc;

    // Not attached: status works, game endpoints answer 503, nothing is read.
    CHECK(call(app, "GET", "/status") == 200);
    CHECK(has("\"mod\":\"gta6-physique\"") && has("\"attached\":false") && has("\"pid\":0"));
    CHECK(has("\"preset_mode\":\"stock\"") && has("\"muscle_scale\":1,") && has("\"modified_entries\":0"));
    CHECK(call(app, "GET", "/probe") == 503 && call(app, "GET", "/probe/heap") == 503);
    CHECK(call(app, "GET", "/peek?addr=0x600000000") == 503);
    CHECK(call(app, "POST", "/preset?mode=buff") == 503 && call(app, "POST", "/muscle?scale=1.2") == 503);
    CHECK(call(app, "POST", "/reset") == 200 && has("\"restored\":0"));
    CHECK(fm.reads == 0 && fm.writes == 0);

    phys_app_attach(app, 4242, EBOOT);
    // Attaching alone touches nothing: zero reads, zero writes.
    CHECK(fm.reads == 0 && fm.writes == 0);
    CHECK(call(app, "GET", "/status") == 200);
    CHECK(has("\"attached\":true") && has("\"pid\":4242") && has("\"eboot_base\":\"0x400000000\""));
    CHECK(has("\"catalog_scanned\":false") && has("\"catalog_matches\":0") && has("\"heap_scanned\":false"));
    CHECK(has("\"heap_preset_matches\":0") && has("\"muscle_float_count\":0"));
    CHECK(fm.reads == 0);

    // Routing.
    CHECK(call(app, "GET", "/nope") == 404 && has("GET /probe/heap"));
    CHECK(call(app, "GET", "/preset?mode=buff") == 405 && has("use POST /preset"));
    CHECK(call(app, "POST", "/probe") == 405 && call(app, "GET", "/shutdown") == 405);
    CHECK(fm.writes == 0);

    // Muscle before any heap probe: 409 with an explanation.
    CHECK(call(app, "POST", "/muscle?scale=1.25") == 409 && has("/probe/heap"));
    CHECK(hc.calls == 0 && fm.writes == 0);

    // GET /probe.
    CHECK(call(app, "GET", "/probe") == 200);
    CHECK(has("\"scanned\":true") && has("\"match_total\":11") && has("\"slots_loaded\":3"));
    CHECK(has("\"primary_stock\":3") && has("\"preset_eligible\":3") && has("\"filtered_total\":11"));
    CHECK(has("\"tag_key\":\"0x36313cc7\"") && has("\"tag_name\":\"bodyshapeprimary\""));
    CHECK(has("\"orig_val\":\"0xdbb85268\"") && has("\"cur_val\":\"0xdbb85268\"") && has("\"val_name\":\"jason_stock\""));
    CHECK(has("\"kind\":\"tag_value\"") && has("\"kind\":\"item_id\"") && has("\"slot_idx\":5"));
    char expect[96];
    snprintf(expect, sizeof(expect), "\"value_addr\":\"0x%llx\"", (unsigned long long)g_val_item5);
    CHECK(has(expect));
    snprintf(expect, sizeof(expect), "\"item_addr\":\"0x%llx\"", (unsigned long long)item0(5));
    CHECK(has(expect));
    unsigned reads_after_probe = fm.reads;
    CHECK(call(app, "GET", "/probe?val=0xdbb85268") == 200 && has("\"filtered_total\":3"));
    CHECK(!has("0x63c708e9") && fm.bulk_begin == 1); // served from cache, no second walk
    CHECK(fm.reads > reads_after_probe);              // but cur_val was refreshed
    CHECK(call(app, "GET", "/probe?key=0x02484ea6") == 200 && has("\"filtered_total\":1"));
    CHECK(call(app, "GET", "/probe?offset=10&limit=5") == 200 && has("\"idx\":10") && !has("\"idx\":9,"));
    CHECK(call(app, "GET", "/probe?limit=0") == 200 && has("\"matches\":[]"));
    CHECK(call(app, "GET", "/probe?rescan=1") == 200 && fm.bulk_begin == 2);
    CHECK(call(app, "GET", "/status") == 200 && has("\"catalog_scanned\":true") && has("\"catalog_matches\":11"));
    CHECK(fm.writes == 0);

    // GET /peek.
    CHECK(call(app, "GET", "/peek?addr=0x600001000&len=16") == 200);
    CHECK(has("\"hex\":\"6852b8db0e00000043843e086666663f\""));
    CHECK(has("\"u32\":[\"dbb85268\",\"0000000e\",\"083e8443\",\"3f666666\"]"));
    CHECK(has("\"f32\":[null,null,null,0.9]"));
    CHECK(call(app, "GET", "/peek?addr=0x600001000") == 200 && has("\"len\":256"));
    CHECK(call(app, "GET", "/peek?addr=0x600001000&len=1024") == 200);
    CHECK(call(app, "GET", "/peek?addr=0x600001000&len=1025") == 400);
    CHECK(call(app, "GET", "/peek?addr=0x600001000&len=0") == 400);
    CHECK(call(app, "GET", "/peek?addr=0x600001000&len=abc") == 400);
    CHECK(call(app, "GET", "/peek") == 400 && call(app, "GET", "/peek?addr=zzz") == 400);
    CHECK(call(app, "GET", "/peek?addr=0x10&len=4") == 400);
    CHECK(call(app, "GET", "/peek?addr=0xffffffffffffff00&len=512") == 400);
    CHECK(call(app, "GET", "/peek?addr=0x999990000&len=16") == 409 && has("not readable"));
    CHECK(fm.writes == 0);

    // GET /probe/heap.
    CHECK(call(app, "GET", "/probe/heap?max_mb=64&max_ms=5000&files=1") == 200);
    CHECK(hc.calls == 1 && hc.last.max_bytes == UINT64_C(64) * 1024 * 1024 && hc.last.max_ms == 5000);
    CHECK(hc.last.include_files && !hc.last.allow_fault && hc.last.start_addr == 0);
    CHECK(has("\"complete\":true") && has("\"stopped\":\"complete\"") && has("\"mb_scanned\":0.19"));
    CHECK(has("\"hits\":50") && has("\"cluster_total\":4") && has("\"verified_clusters\":3"));
    CHECK(has("\"muscle_float_count\":36") && has("\"preset_matches\":3") && has("\"preset_raw_total\":4"));
    CHECK(has("\"gcmuscleback:rig_input\":3") && has("\"gcmuscleback:control_id\":2"));
    CHECK(has("\"jason_stock:preset\":2") && has("\"gcheadscale:rig_input\":1"));
    CHECK(has("\"addr\":\"0x600001008\"") && has("\"distinct_muscles\":14"));
    CHECK(has("\"preset_hash\":\"0xdbb85268\"") && has("\"preset_name\":\"jason_stock\""));
    CHECK(has("\"rig_input\":{\"delta\":4,\"total\":14,\"compatible\":14,\"nonzero\":11,\"verified\":true}"));
    CHECK(has("\"control_id\":{\"delta\":64,\"total\":14,\"compatible\":14,\"nonzero\":14,\"verified\":true}"));
    CHECK(has("{\"off\":0,\"hash\":\"0x083e8443\",\"name\":\"gcmuscleback\",\"role\":\"rig_input\"}"));
    CHECK(has("\"name\":\"gcmuscleback\",\"hash_addr\":\"0x600001008\",\"float_addr\":\"0x60000100c\",\"orig_val\":0.9}"));
    CHECK(has("\"dump_addr\":\"0x600000fe8\"") && has("\"083e8443\",\"3f666666\""));
    CHECK(has("\"name\":\"jason_buff_unused\",\"near_muscle\":false,\"plausible_floats\":6"));
    CHECK(call(app, "GET", "/probe/heap") == 200 && hc.calls == 1); // cached
    CHECK(call(app, "GET", "/probe/heap?offset=3&limit=1&dump=0&plimit=0") == 200);
    CHECK(has("\"idx\":3") && !has("\"idx\":0") && !has("dump_addr") && has("\"presets\":[]"));
    CHECK(call(app, "GET", "/probe/heap?continue=1") == 409 && hc.calls == 1);
    CHECK(call(app, "GET", "/probe/heap?rescan=1&start=nope") == 400 && hc.calls == 1);
    CHECK(call(app, "GET", "/probe/heap?rescan=1&max_mb=0&max_ms=1&fallback=1") == 200 && hc.calls == 2);
    CHECK(hc.last.max_bytes == 1024 * 1024 && hc.last.max_ms == 100 && hc.last.allow_fault);
    CHECK(call(app, "GET", "/probe/heap?rescan=1&max_mb=999999&max_ms=999999") == 200);
    CHECK(hc.last.max_bytes == UINT64_C(16384) * 1024 * 1024 && hc.last.max_ms == 120000);
    // A partial pass can be continued.
    CHECK(call(app, "GET", "/probe/heap?rescan=1&start=0x600020000") == 200);
    CHECK(hc.last.start_addr == UINT64_C(0x600020000) && has("\"cluster_total\":0"));
    app->heap.complete = false;
    app->heap.next_addr = SLAB;
    CHECK(call(app, "GET", "/probe/heap?continue=1") == 200 && hc.last.start_addr == SLAB);
    CHECK(has("\"cluster_total\":4"));
    hc.fail = true;
    CHECK(call(app, "GET", "/probe/heap?rescan=1") == 500 && has("sysctl \\\"failed\\\""));
    hc.fail = false;
    CHECK(call(app, "GET", "/probe/heap?rescan=1") == 200);
    CHECK(call(app, "GET", "/status") == 200);
    CHECK(has("\"heap_scanned\":true") && has("\"heap_preset_matches\":3") && has("\"muscle_float_count\":36"));
    CHECK(has("\"heap_clusters\":4") && has("\"heap_verified_clusters\":3"));

    // Everything so far was read-only.
    CHECK(fm.writes == 0 && fm_same(&fm, &snap));
    CHECK(has("\"modified_entries\":0") && has("\"preset_mode\":\"stock\""));

    // POST /preset.
    CHECK(call(app, "POST", "/preset") == 400 && call(app, "POST", "/preset?mode=huge") == 400);
    CHECK(fm.writes == 0);
    CHECK(call(app, "POST", "/preset?mode=buff") == 200);
    CHECK(has("\"mode\":\"buff\"") && has("\"preset_mode\":\"buff\"") && has("\"written\":3"));
    CHECK(has("\"eligible\":3") && has("\"modified_entries\":3"));
    CHECK(get32(&fm, g_val_item5) == PHYS_PRESET_JASON_BUFF && get32(&fm, g_val_lucia) == LUCIA_PRESET);
    CHECK(call(app, "GET", "/status") == 200 && has("\"preset_mode\":\"buff\"") && has("\"modified_entries\":3"));
    CHECK(call(app, "GET", "/probe?val=0xdbb85268") == 200);
    CHECK(has("\"orig_val\":\"0xdbb85268\",\"cur_val\":\"0x6bd43b17\""));
    CHECK(call(app, "GET", "/probe?rescan=1") == 409 && has("POST /reset")); // would poison orig_val

    // POST /muscle.
    CHECK(call(app, "POST", "/muscle") == 400 && call(app, "POST", "/muscle?scale=abc") == 400);
    CHECK(call(app, "POST", "/muscle?scale=5.1") == 400 && call(app, "POST", "/muscle?scale=-1") == 400);
    CHECK(call(app, "POST", "/muscle?scale=nan") == 400 && call(app, "POST", "/muscle?scale=1.2x") == 400);
    CHECK(call(app, "POST", "/muscle?scale=1.25&cluster=zz") == 400);
    CHECK(call(app, "POST", "/muscle?scale=1.25&cluster=2") == 400); // unverified cluster
    CHECK(call(app, "POST", "/muscle?scale=1.25&cluster=") == 400);  // empty is not "all"
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C), 0.9f));
    CHECK(call(app, "POST", "/muscle?scale=1.25") == 200);
    CHECK(has("\"scale\":1.25") && has("\"targeted\":36") && has("\"written\":33") && has("\"modified_entries\":36"));
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C), 1.125f));
    CHECK(call(app, "GET", "/status") == 200 && has("\"muscle_scale\":1.25") && has("\"modified_entries\":36"));
    CHECK(call(app, "GET", "/probe/heap?rescan=1") == 409 && has("POST /reset"));
    CHECK(call(app, "GET", "/probe/heap?continue=1") == 409);
    CHECK(call(app, "GET", "/probe/heap") == 200); // cached results stay readable
    CHECK(call(app, "POST", "/muscle?scale=1") == 200 && has("\"muscle_scale\":1,"));
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C), 0.9f));
    CHECK(call(app, "POST", "/muscle?scale=2&cluster=0") == 200 && has("\"targeted\":14"));
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C), 1.8f) && close_to(getf(&fm, SLAB_B + 0x40), 0.05f));
    CHECK(call(app, "GET", "/status") == 200 && has("\"preset_mode\":\"buff\"") && has("\"muscle_scale\":2,"));

    // POST /reset restores every byte.
    CHECK(call(app, "POST", "/reset") == 200);
    CHECK(has("\"reset\":true") && has("\"restored\":14") && has("\"stale\":0") && has("\"failed\":0"));
    CHECK(has("\"modified_entries\":0") && has("\"preset_mode\":\"stock\"") && has("\"muscle_scale\":1}"));
    CHECK(fm_same(&fm, &snap));
    CHECK(call(app, "POST", "/reset") == 200 && has("\"restored\":0"));
    CHECK(call(app, "GET", "/probe?rescan=1") == 200 && call(app, "GET", "/probe/heap?rescan=1") == 200);

    // mode=stock on a pristine catalog is a no-op; buff then stock restores.
    CHECK(call(app, "POST", "/preset?mode=stock") == 200 && has("\"written\":0") && has("\"unchanged\":3"));
    CHECK(call(app, "POST", "/preset?mode=buff") == 200 && call(app, "POST", "/preset?mode=stock") == 200);
    CHECK(has("\"preset_mode\":\"stock\"") && has("\"modified_entries\":0") && fm_same(&fm, &snap));

    // A partially applied preset reads as "custom".
    CHECK(call(app, "POST", "/preset?mode=buff") == 200);
    put32(&fm, g_val_item5, PHYS_PRESET_JASON_STOCK); // the game put one back
    CHECK(call(app, "POST", "/reset") == 200 && has("\"restored\":2") && has("\"unchanged\":1"));
    CHECK(fm_same(&fm, &snap));
    CHECK(call(app, "POST", "/preset?mode=buff") == 200);
    app->journal.e[0].active = 0;
    CHECK(call(app, "GET", "/status") == 200 && has("\"preset_mode\":\"custom\""));
    app->journal.e[0].active = 1;
    CHECK(call(app, "POST", "/reset") == 200 && fm_same(&fm, &snap));

    // A leftover from a killed instance shows as "custom" until forced back.
    put32(&fm, g_val_item130, PHYS_PRESET_JASON_BUFF);
    CHECK(call(app, "GET", "/probe?rescan=1") == 200 && has("\"primary_buff_leftover\":1"));
    CHECK(has("\"preset_mode\":\"custom\""));
    CHECK(call(app, "POST", "/preset?mode=stock") == 200 && get32(&fm, g_val_item130) == PHYS_PRESET_JASON_BUFF);
    CHECK(call(app, "POST", "/preset?mode=stock&force=1") == 200 && has("\"written\":1"));
    CHECK(has("\"preset_mode\":\"stock\"") && fm_same(&fm, &snap));

    // No eligible tag: 409 instead of a silent success.
    put32(&fm, g_val_item5, LUCIA_PRESET);
    put32(&fm, g_val_item130, LUCIA_PRESET);
    put32(&fm, g_val_slot5, LUCIA_PRESET);
    CHECK(call(app, "GET", "/probe?rescan=1") == 200 && has("\"preset_eligible\":0"));
    unsigned writes = fm.writes;
    CHECK(call(app, "POST", "/preset?mode=buff") == 409 && has("0xdbb85268") && fm.writes == writes);
    put32(&fm, g_val_item5, PHYS_PRESET_JASON_STOCK);
    put32(&fm, g_val_item130, PHYS_PRESET_JASON_STOCK);
    put32(&fm, g_val_slot5, PHYS_PRESET_JASON_STOCK);
    CHECK(fm_same(&fm, &snap));

    // GET /log.
    CHECK(call(app, "GET", "/log") == 200 && !strcmp(g_body, "(empty)\n"));
    app->log_ring = "line one\nline two\n";
    app->log_len = strlen(app->log_ring);
    CHECK(call(app, "GET", "/log") == 200 && !strcmp(g_body, "line one\nline two\n"));

    // PUT /shutdown restores everything first, then asks the daemon to exit.
    CHECK(call(app, "GET", "/probe?rescan=1") == 200);
    CHECK(call(app, "POST", "/preset?mode=buff") == 200 && call(app, "POST", "/muscle?scale=1.4") == 200);
    CHECK(!fm_same(&fm, &snap) && !app->shutdown_requested);
    CHECK(call(app, "PUT", "/shutdown") == 200);
    CHECK(has("\"shutdown\":true") && has("\"restored\":36") && has("\"modified_entries\":0"));
    CHECK(app->shutdown_requested && fm_same(&fm, &snap));

    // Detach with restore (SIGTERM path) and without (game already gone).
    app->shutdown_requested = false;
    CHECK(call(app, "POST", "/preset?mode=buff") == 200 && call(app, "POST", "/muscle?scale=0.5") == 200);
    PhysApplyStats st;
    phys_app_detach(app, true, &st);
    CHECK(st.written == 36 && st.stale == 0 && fm_same(&fm, &snap));
    CHECK(!app->attached && app->pid == 0 && !app->catalog.scanned && !app->heap.scanned);
    CHECK(app->muscle_scale == 1.0f && phys_journal_active(&app->journal, PHYS_JK_ALL) == 0);
    CHECK(call(app, "GET", "/probe") == 503);

    phys_app_attach(app, 4343, EBOOT);
    CHECK(call(app, "GET", "/probe/heap") == 200 && call(app, "POST", "/muscle?scale=2") == 200);
    writes = fm.writes;
    phys_app_detach(app, false, &st); // the process died: its memory is not ours
    CHECK(fm.writes == writes && st.targeted == 0);
    CHECK(phys_journal_active(&app->journal, PHYS_JK_ALL) == 0);
    // A new process starts from a clean slate.
    phys_app_attach(app, 4444, EBOOT);
    CHECK(call(app, "GET", "/status") == 200 && has("\"pid\":4444") && has("\"heap_scanned\":false"));
    CHECK(has("\"modified_entries\":0") && has("\"muscle_scale\":1,"));
    CHECK(call(app, "POST", "/muscle?scale=1.25") == 409);

    // A host without a scanner reports it instead of crashing.
    app->heap_scan = NULL;
    CHECK(call(app, "GET", "/probe/heap") == 503);

    phys_app_free(app);
    free(app);
    snapshot_free(&snap);
    fm_free(&fm);
}

// ---------------------------------------------------------------------------
// POST /muscle value= and tier=, and PS5 toasts
// ---------------------------------------------------------------------------
typedef struct {
    unsigned count;
    char last[256];
} ToastLog;

static ToastLog g_toasts;

static void capture_toast(void *host_ctx, const char *msg)
{
    (void)host_ctx;
    g_toasts.count++;
    snprintf(g_toasts.last, sizeof(g_toasts.last), "%s", msg);
}

static bool toast_is(unsigned count, const char *msg)
{
    return g_toasts.count == count && !strcmp(g_toasts.last, msg);
}

// True when the reply reports exactly `n` restored entries.
static bool restored_is(uint32_t n)
{
    char want[48];
    snprintf(want, sizeof(want), "\"restored\":%u,", n);
    return has(want);
}

static void test_api_tiers(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_catalog(&fm);
    build_slab(&fm);
    Snapshot snap = fm_snapshot(&fm);
    HostCtx hc = {&fm, 0, {0, 0, 0, false, false}, false};
    PhysApp *app = (PhysApp *)malloc(sizeof(*app));
    CHECK(app != NULL && phys_app_init(app));
    app->mem = fm_mem(&fm);
    app->heap_scan = host_scan;
    app->host_ctx = &hc;
    app->notify = capture_toast;
    memset(&g_toasts, 0, sizeof(g_toasts));
    float want[14];

    // Not attached: refused, no toast.
    CHECK(call(app, "POST", "/muscle?tier=hulk") == 503 && call(app, "POST", "/muscle?value=2") == 503);
    CHECK(call(app, "POST", "/reset") == 200 && has("\"notified\":false"));
    CHECK(call(app, "GET", "/status") == 200 && has("\"active_tier\":\"stock\"") && has("\"muscle_mode\":\"stock\""));
    CHECK(has("\"muscle_value\":null") && has("\"muscle_float_modified\":0"));

    // Startup and every GET stay strictly read-only and silent.
    phys_app_attach(app, 4242, EBOOT);
    CHECK(fm.reads == 0 && fm.writes == 0);
    CHECK(call(app, "POST", "/muscle?tier=hulk") == 409 && has("/probe/heap")); // no heap probe yet
    CHECK(call(app, "GET", "/probe") == 200 && call(app, "GET", "/probe/heap") == 200);
    CHECK(call(app, "GET", "/status") == 200 && has("\"active_tier\":\"stock\""));
    CHECK(fm.writes == 0 && g_toasts.count == 0 && fm_same(&fm, &snap));

    // Malformed or conflicting requests: 400, nothing written, no toast.
    static const char *const kBad[] = {
        "/muscle", "/muscle?tier=", "/muscle?tier=huge", "/muscle?tier=hulk2",
        "/muscle?scale=1&tier=hulk", "/muscle?value=1&tier=max", "/muscle?scale=1&value=1",
        "/muscle?value=", "/muscle?value=abc", "/muscle?value=nan", "/muscle?value=-0.1",
        "/muscle?value=5.01", "/muscle?value=inf", "/muscle?scale=5.01",
        "/muscle?tier=hulk&include_waist=1", "/muscle?scale=2&include_waist=1",
        "/muscle?value=2&include_waist=2", "/muscle?value=2&include_waist=yes",
        "/muscle?value=2&include_waist=", "/muscle?tier=hulk&cluster=zz",
        "/muscle?value=2&cluster=2",
    };
    for (size_t i = 0; i < sizeof(kBad) / sizeof(kBad[0]); ++i)
        CHECK(call(app, "POST", kBad[i]) == 400);
    CHECK(call(app, "POST", "/muscle?tier=huge") == 400 && has("athletic, bodybuilder, hulk or max"));
    CHECK(call(app, "POST", "/muscle?value=1&tier=max") == 400 && has("mutually exclusive"));
    CHECK(call(app, "POST", "/muscle") == 400 && has("tier=hulk"));
    CHECK(fm.writes == 0 && g_toasts.count == 0 && fm_same(&fm, &snap));

    // tier=hulk.
    CHECK(call(app, "POST", "/muscle?tier=hulk") == 200);
    CHECK(has("\"mode\":\"tier\"") && has("\"tier\":\"hulk\"") && has("\"active_tier\":\"hulk\""));
    CHECK(has("\"gcmusclebiceps\":2.5") && has("\"gcmusclebelly\":0,") && has("\"gcmusclemuffin\":0,"));
    // A's belly and muffin are already 0.0: 34 of 36 written.
    CHECK(has("\"targeted\":36") && has("\"written\":34") && has("\"notified\":true"));
    CHECK(toast_is(1, "Tier: Hulk (change outfit to apply)"));
    for (unsigned m = 0; m < 14; ++m)
        want[m] = spec_value(2, m);
    check_slab_targets(&fm, want);
    CHECK(call(app, "GET", "/status") == 200 && has("\"active_tier\":\"hulk\"") && has("\"muscle_mode\":\"tier\""));
    CHECK(has("\"muscle_value\":null") && has("\"muscle_float_modified\":34") && has("\"muscle_scale\":1,"));
    // Repeating it writes nothing and stays quiet; the name is case-insensitive.
    CHECK(call(app, "POST", "/muscle?tier=HULK") == 200 && has("\"written\":0") && has("\"unchanged\":36"));
    CHECK(has("\"notified\":false") && g_toasts.count == 1);

    // Every shredded tier, then a byte-exact POST /reset after each one.
    for (unsigned t = 0; t < 4; ++t) {
        char target[64], toast[96];
        snprintf(target, sizeof(target), "/muscle?tier=%s", kSpecTiers[t].name);
        snprintf(toast, sizeof(toast), "Tier: %s (change outfit to apply)", kSpecTiers[t].label);
        unsigned before = g_toasts.count;
        CHECK(call(app, "POST", target) == 200);
        CHECK(toast_is(before + (t == 2 ? 0 : 1), t == 2 ? "Tier: Hulk (change outfit to apply)" : toast));
        for (unsigned m = 0; m < 14; ++m)
            want[m] = spec_value(t, m);
        check_slab_targets(&fm, want);
        snprintf(target, sizeof(target), "\"active_tier\":\"%s\"", kSpecTiers[t].name);
        CHECK(call(app, "GET", "/status") == 200 && has(target));
        before = g_toasts.count;
        uint32_t live = phys_journal_active(&app->journal, PHYS_JK_ALL);
        CHECK(live >= 30);
        CHECK(call(app, "POST", "/reset") == 200 && restored_is(live) && has("\"stale\":0"));
        CHECK(has("\"notified\":true") && has("\"active_tier\":\"stock\"") && has("\"modified_entries\":0"));
        CHECK(toast_is(before + 1, "Reset to Stock (change outfit to apply)"));
        CHECK(fm_same(&fm, &snap));
        CHECK(call(app, "POST", "/muscle?tier=hulk") == 200); // so the next pass starts from hulk
    }
    CHECK(call(app, "POST", "/reset") == 200 && fm_same(&fm, &snap));
    unsigned toasts = g_toasts.count;
    CHECK(call(app, "POST", "/reset") == 200 && has("\"restored\":0") && has("\"notified\":false"));
    CHECK(g_toasts.count == toasts);

    // value=3.5 keeps the waist flat; include_waist=1 lets it follow.
    CHECK(call(app, "POST", "/muscle?value=3.5") == 200);
    CHECK(has("\"mode\":\"value\"") && has("\"value\":3.5") && has("\"include_waist\":false"));
    CHECK(has("\"gcmusclechest\":3.5") && has("\"gcmusclebelly\":0,") && has("\"active_tier\":\"custom\""));
    CHECK(toast_is(toasts + 1, "Muscle Value: 3.5x (change outfit to apply)"));
    phys_muscle_value_targets(3.5f, false, want);
    check_slab_targets(&fm, want);
    CHECK(call(app, "GET", "/status") == 200 && has("\"muscle_mode\":\"value\"") && has("\"muscle_value\":3.5,"));
    CHECK(has("\"active_tier\":\"custom\""));
    CHECK(call(app, "POST", "/muscle?value=3.5&include_waist=0") == 200 && has("\"written\":0"));
    CHECK(call(app, "POST", "/muscle?value=3.5&include_waist=1") == 200 && has("\"include_waist\":true"));
    CHECK(has("\"written\":6") && toast_is(toasts + 2, "Muscle Value: 3.5x incl. waist (change outfit to apply)"));
    phys_muscle_value_targets(3.5f, true, want);
    check_slab_targets(&fm, want);
    CHECK(call(app, "POST", "/muscle?value=5") == 200); // the raised cap
    phys_muscle_value_targets(5.0f, false, want);
    check_slab_targets(&fm, want);

    // scale= still works, now up to 5.0, and reads as "custom".
    CHECK(call(app, "POST", "/muscle?scale=5") == 200 && has("\"mode\":\"scale\"") && has("\"muscle_scale\":5,"));
    CHECK(getf(&fm, SLAB_A + 0x0C + 8u * PHYS_M_BICEPS) == 5.0f && get32(&fm, SLAB_A + 0x0C + 8u * PHYS_M_BELLY) == 0);
    CHECK(toast_is(toasts + 4, "Muscle Scale: 5x (change outfit to apply)"));
    CHECK(call(app, "GET", "/status") == 200 && has("\"muscle_mode\":\"scale\"") && has("\"active_tier\":\"custom\""));
    CHECK(has("\"muscle_value\":null"));

    // tier=stock puts the exact original floats back (catalog untouched).
    CHECK(call(app, "POST", "/preset?mode=buff") == 200 && has("\"notified\":true"));
    CHECK(toast_is(toasts + 5, "Body Preset: Buff (change outfit to apply)"));
    CHECK(call(app, "POST", "/preset?mode=buff") == 200 && has("\"notified\":false") && g_toasts.count == toasts + 5);
    CHECK(call(app, "POST", "/muscle?tier=stock") == 200 && has("\"tier\":\"stock\"") && !has("\"targets\""));
    CHECK(has("\"written\":33") && has("\"active_tier\":\"stock\"") && has("\"modified_entries\":3"));
    CHECK(toast_is(toasts + 6, "Tier: Stock (change outfit to apply)"));
    CHECK(close_to(getf(&fm, SLAB_A + 0x0C), 0.9f) && get32(&fm, g_val_item5) == PHYS_PRESET_JASON_BUFF);
    CHECK(call(app, "POST", "/preset?mode=stock") == 200);
    CHECK(toast_is(toasts + 7, "Body Preset: Stock (change outfit to apply)"));
    CHECK(fm_same(&fm, &snap));

    // tier=stock on one cluster leaves the others modified: "custom".
    CHECK(call(app, "POST", "/muscle?tier=max") == 200);
    CHECK(call(app, "POST", "/muscle?tier=stock&cluster=0") == 200 && has("\"targeted\":14"));
    // max journals 33 (A belly/muffin and G hip already match); A held 12 of them.
    CHECK(has("\"active_tier\":\"custom\"") && has("\"modified_entries\":21"));
    CHECK(call(app, "POST", "/muscle?tier=stock") == 200 && has("\"active_tier\":\"stock\"") && fm_same(&fm, &snap));

    // A tier on one cluster only.
    CHECK(call(app, "POST", "/muscle?tier=bodybuilder&cluster=1") == 200 && has("\"targeted\":14"));
    CHECK(has("\"cluster\":1") && has("\"active_tier\":\"bodybuilder\""));
    CHECK(getf(&fm, SLAB_B + 0x40 + 4u * PHYS_M_BICEPS) == 1.6f && close_to(getf(&fm, SLAB_A + 0x0C), 0.9f));

    // Full stack (catalog + tier max) comes back byte for byte on POST /reset.
    CHECK(call(app, "POST", "/preset?mode=buff") == 200 && call(app, "POST", "/muscle?tier=max") == 200);
    CHECK(phys_journal_active(&app->journal, PHYS_JK_ALL) == 36); // 3 catalog + 33 floats
    CHECK(call(app, "POST", "/reset") == 200 && restored_is(36) && has("\"stale\":0") && has("\"failed\":0"));
    CHECK(has("\"preset_mode\":\"stock\"") && has("\"active_tier\":\"stock\"") && fm_same(&fm, &snap));
    CHECK(call(app, "GET", "/status") == 200 && has("\"muscle_mode\":\"stock\"") && has("\"modified_entries\":0"));

    // PUT /shutdown restores everything but leaves the exit toast to the daemon.
    CHECK(call(app, "POST", "/muscle?tier=max") == 200);
    toasts = g_toasts.count;
    CHECK(call(app, "PUT", "/shutdown") == 200 && restored_is(33) && has("\"notified\":false"));
    CHECK(g_toasts.count == toasts && app->shutdown_requested && fm_same(&fm, &snap));
    app->shutdown_requested = false;

    // Without a notify hook nothing breaks and nothing claims a toast.
    app->notify = NULL;
    CHECK(call(app, "POST", "/muscle?tier=athletic") == 200 && has("\"notified\":false"));
    CHECK(call(app, "POST", "/reset") == 200 && has("\"notified\":false") && fm_same(&fm, &snap));
    CHECK(g_toasts.count == toasts);

    // Detach resets the tier state.
    app->notify = capture_toast;
    CHECK(call(app, "POST", "/muscle?value=2") == 200);
    PhysApplyStats st;
    phys_app_detach(app, true, &st);
    CHECK(st.written == 34 && fm_same(&fm, &snap));
    CHECK(!strcmp(app->active_tier, "stock") && !strcmp(app->muscle_mode, "stock") && app->muscle_value == 0.0f);

    phys_app_free(app);
    free(app);
    snapshot_free(&snap);
    fm_free(&fm);
}

// ---------------------------------------------------------------------------
// Per-muscle edits (POST /muscle?muscle=&value=), quiet=1, GET /status
// "muscles", and the read-only auto-scan on attach
// ---------------------------------------------------------------------------
// Float address of muscle `m` in each verified slab cluster; G only holds 0..7.
static unsigned slab_slots(unsigned m, uint64_t out[3])
{
    unsigned n = 0;
    out[n++] = SLAB_A + 0x0C + 8u * m;
    out[n++] = SLAB_B + 0x40 + 4u * m;
    if (m < 8)
        out[n++] = SLAB_G + 4 + 8u * m;
    return n;
}

// True when every byte that differs from the snapshot lies inside one of the
// 4-byte floats at `addrs`.
static bool fm_diff_only(const FakeMem *fm, const Snapshot *s, const uint64_t *addrs, unsigned n)
{
    for (int r = 0; r < fm->n; ++r)
        for (size_t i = 0; i < fm->r[r].size; ++i) {
            if (s->data[r][i] == fm->r[r].data[i])
                continue;
            uint64_t a = fm->r[r].base + i;
            bool ok = false;
            for (unsigned k = 0; k < n && !ok; ++k)
                ok = a >= addrs[k] && a < addrs[k] + 4u;
            if (!ok)
                return false;
        }
    return true;
}

static void test_muscle_one(void)
{
    // Name lookup: short and full names, any case.
    for (unsigned m = 0; m < 14; ++m) {
        char upper[32];
        const char *shortname = kMuscleNames[m] + 8;
        CHECK(!strcmp(phys_muscle_short_name(m), shortname));
        CHECK(phys_muscle_find(shortname) == (int)m && phys_muscle_find(kMuscleNames[m]) == (int)m);
        size_t i = 0;
        for (; kMuscleNames[m][i] && i + 1 < sizeof(upper); ++i)
            upper[i] = (char)toupper((unsigned char)kMuscleNames[m][i]);
        upper[i] = '\0';
        CHECK(phys_muscle_find(upper) == (int)m && phys_muscle_find(upper + 8) == (int)m);
    }
    CHECK(phys_muscle_find("GcMuscleChest") == PHYS_M_CHEST && phys_muscle_find("ChEsT") == PHYS_M_CHEST);
    CHECK(phys_muscle_find("upperarm") == PHYS_M_UPPERARM && phys_muscle_find("muffin") == PHYS_M_MUFFIN);
    static const char *const kNope[] = {"", "pecs", "gcmuscle", "chest ", " chest", "chests",
                                        "gcmusclechestx", "gcheadscale", "upper_arm", "che"};
    for (size_t i = 0; i < sizeof(kNope) / sizeof(kNope[0]); ++i)
        CHECK(phys_muscle_find(kNope[i]) == -1);
    CHECK(phys_muscle_find(NULL) == -1 && phys_muscle_short_name(14)[0] == '\0');

    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_slab(&fm);
    Snapshot snap = fm_snapshot(&fm);
    PhysMem mem = fm_mem(&fm);
    PhysHeap *h = (PhysHeap *)malloc(sizeof(*h));
    PhysJournal *j = (PhysJournal *)malloc(sizeof(*j));
    CHECK(h != NULL && j != NULL && phys_heap_init(h));
    phys_journal_init(j);
    PhysApplyStats st;
    ScanCtx sc;
    memset(&sc, 0, sizeof(sc));
    uint64_t chest[3], butt[3], both[6];

    CHECK(phys_muscle_set_one(h, j, &mem, PHYS_M_CHEST, 2.0f, -1, &st) == PHYS_MUSCLE_NO_SLOTS);
    run_scan(h, &fm, &sc, 0, PHYS_DEFAULT_SCAN_BYTES, PHYS_DEFAULT_SCAN_MS);
    CHECK(phys_muscle_set_one(h, j, &mem, 14, 2.0f, -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    CHECK(phys_muscle_set_one(h, j, &mem, PHYS_M_CHEST, 5.01f, -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    CHECK(phys_muscle_set_one(h, j, &mem, PHYS_M_CHEST, -0.5f, -1, &st) == PHYS_MUSCLE_BAD_SCALE);
    CHECK(phys_muscle_set_one(h, j, &mem, PHYS_M_CHEST, phys_bits_to_float(0x7fc00000u), -1, &st) ==
          PHYS_MUSCLE_BAD_SCALE);
    CHECK(phys_muscle_set_one(h, j, &mem, PHYS_M_CHEST, 2.0f, 2, &st) == PHYS_MUSCLE_BAD_CLUSTER);
    CHECK(fm.writes == 0 && fm_same(&fm, &snap));

    // Chest lives in A, B and G: exactly those three floats change.
    unsigned nc = slab_slots(PHYS_M_CHEST, chest);
    CHECK(nc == 3);
    CHECK(phys_muscle_set_one(h, j, &mem, PHYS_M_CHEST, 2.0f, -1, &st) == PHYS_MUSCLE_OK);
    CHECK(st.targeted == 3 && st.written == 3 && st.stale == 0 && st.failed == 0);
    for (unsigned k = 0; k < nc; ++k)
        CHECK(getf(&fm, chest[k]) == 2.0f);
    CHECK(fm_diff_only(&fm, &snap, chest, nc) && phys_journal_active(j, PHYS_JK_FLOAT) == 3);

    // Butt next: chest keeps 2.0, and still nothing else moves.
    unsigned nb = slab_slots(PHYS_M_BUTT, butt);
    CHECK(phys_muscle_set_one(h, j, &mem, PHYS_M_BUTT, 1.5f, -1, &st) == PHYS_MUSCLE_OK && st.written == 3);
    memcpy(both, chest, sizeof(chest));
    memcpy(both + 3, butt, sizeof(butt));
    for (unsigned k = 0; k < nc; ++k)
        CHECK(getf(&fm, chest[k]) == 2.0f && getf(&fm, butt[k]) == 1.5f);
    CHECK(fm_diff_only(&fm, &snap, both, nc + nb));

    // One cluster only, then the original value retires the entries exactly.
    CHECK(phys_muscle_set_one(h, j, &mem, PHYS_M_CHEST, 4.0f, 1, &st) == PHYS_MUSCLE_OK);
    CHECK(st.targeted == 1 && st.written == 1 && getf(&fm, chest[1]) == 4.0f && getf(&fm, chest[0]) == 2.0f);
    CHECK(phys_muscle_set_one(h, j, &mem, PHYS_M_CHEST, kStockVals[PHYS_M_CHEST], 0, &st) == PHYS_MUSCLE_OK);
    CHECK(st.written == 1 && get32(&fm, chest[0]) == phys_float_to_bits(kStockVals[PHYS_M_CHEST]));
    phys_journal_restore(j, &mem, PHYS_JK_ALL, &st);
    CHECK(st.written == 5 && st.stale == 0 && phys_journal_active(j, PHYS_JK_ALL) == 0);
    CHECK(fm_same(&fm, &snap));

    phys_heap_free(h);
    free(h);
    free(j);
    snapshot_free(&snap);
    fm_free(&fm);
}

// "muscles":{...} as GET /status prints it. NULL entries print as null.
static bool muscles_are(const float *v[14])
{
    char want[512];
    size_t n = (size_t)snprintf(want, sizeof(want), "\"muscles\":{");
    for (unsigned m = 0; m < 14; ++m) {
        n += (size_t)snprintf(want + n, sizeof(want) - n, "%s\"%s\":", m ? "," : "", kMuscleNames[m] + 8);
        if (v[m])
            n += (size_t)snprintf(want + n, sizeof(want) - n, "%.4g", (double)*v[m]);
        else
            n += (size_t)snprintf(want + n, sizeof(want) - n, "null");
    }
    snprintf(want + n, sizeof(want) - n, "}");
    return has(want);
}

static bool muscles_all_null(void)
{
    const float *v[14] = {NULL};
    return muscles_are(v);
}

static PhysHeapScanOpts g_scan_log[8];
static unsigned g_scan_logged;
static bool g_scan_ignore_start; // scan the whole fake heap whatever start is asked

static bool host_scan_logged(void *ctx, PhysHeap *heap, const PhysHeapScanOpts *opts, char *err,
                             size_t cap)
{
    if (g_scan_logged < 8)
        g_scan_log[g_scan_logged] = *opts;
    g_scan_logged++;
    if (!g_scan_ignore_start)
        return host_scan(ctx, heap, opts, err, cap);
    PhysHeapScanOpts o = *opts;
    o.start_addr = 0;
    return host_scan(ctx, heap, &o, err, cap);
}

static void test_api_muscles(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_catalog(&fm);
    build_slab(&fm);
    Snapshot snap = fm_snapshot(&fm);
    HostCtx hc = {&fm, 0, {0, 0, 0, false, false}, false};
    PhysApp *app = (PhysApp *)malloc(sizeof(*app));
    CHECK(app != NULL && phys_app_init(app));
    app->mem = fm_mem(&fm);
    app->heap_scan = host_scan;
    app->host_ctx = &hc;
    app->notify = capture_toast;
    memset(&g_toasts, 0, sizeof(g_toasts));
    uint64_t chest[3], butt[3], both[6];
    unsigned nc = slab_slots(PHYS_M_CHEST, chest), nb = slab_slots(PHYS_M_BUTT, butt);
    memcpy(both, chest, sizeof(chest));
    memcpy(both + 3, butt, sizeof(butt));

    CHECK(call(app, "GET", "/status") == 200 && has("\"version\":\"" PHYS_MOD_VERSION "\"") && muscles_all_null());
    CHECK(has("\"autoscan\":{\"ran\":false"));
    CHECK(call(app, "POST", "/muscle?muscle=chest&value=2.0") == 503);
    phys_app_attach(app, 4242, EBOOT);
    CHECK(call(app, "POST", "/muscle?muscle=chest&value=2.0") == 409 && has("/probe/heap"));
    CHECK(call(app, "GET", "/probe/heap") == 200);
    CHECK(fm.writes == 0);

    // Malformed, unknown or conflicting: 400, nothing written, no toast.
    static const char *const kBad[] = {
        "/muscle?muscle=pecs&value=2", "/muscle?muscle=&value=2", "/muscle?muscle=chest",
        "/muscle?muscle=chest&value=", "/muscle?muscle=chest&value=abc", "/muscle?muscle=chest&value=5.01",
        "/muscle?muscle=chest&value=-1", "/muscle?muscle=chest&value=nan", "/muscle?muscle=chest&value=inf",
        "/muscle?muscle=chest&value=2&tier=hulk", "/muscle?muscle=chest&value=2&scale=1",
        "/muscle?muscle=chest&scale=1", "/muscle?muscle=chest&tier=max",
        "/muscle?muscle=chest&value=2&include_waist=1", "/muscle?muscle=chest&value=2&cluster=zz",
        "/muscle?muscle=chest&value=2&cluster=2", "/muscle?muscle=chest&value=2&quiet=2",
        "/muscle?muscle=chest&value=2&quiet=", "/muscle?muscle=chest&value=2&quiet=yes",
        "/muscle?muscle=gcmusclechestx&value=2", "/muscle?muscle=gcheadscale&value=2",
        "/muscle?tier=hulk&quiet=5", "/preset?mode=buff&quiet=2", "/reset?quiet=x",
    };
    for (size_t i = 0; i < sizeof(kBad) / sizeof(kBad[0]); ++i)
        CHECK(call(app, "POST", kBad[i]) == 400);
    CHECK(call(app, "POST", "/muscle?muscle=pecs&value=2") == 400 && has("upperarm") && has("gcmuscle"));
    CHECK(call(app, "POST", "/muscle?muscle=chest") == 400 && has("requires value="));
    CHECK(call(app, "POST", "/muscle?muscle=chest&value=2&tier=hulk") == 400 && has("mutually exclusive"));
    CHECK(call(app, "POST", "/muscle?quiet=1") == 400 && has("muscle=chest&value=2.0"));
    CHECK(fm.writes == 0 && g_toasts.count == 0 && fm_same(&fm, &snap));

    // muscle=chest: only the three chest floats change; the toast names it.
    CHECK(call(app, "POST", "/muscle?muscle=chest&value=2.0") == 200);
    CHECK(has("\"mode\":\"muscle\"") && has("\"muscle\":\"chest\"") && has("\"muscle_name\":\"gcmusclechest\""));
    CHECK(has("\"value\":2,") && has("\"targeted\":3") && has("\"written\":3") && has("\"modified_entries\":3"));
    CHECK(has("\"quiet\":false") && has("\"notified\":true") && !has("\"targets\""));
    CHECK(has("\"active_tier\":\"custom\"") && has("\"muscle_mode\":\"muscle\""));
    CHECK(toast_is(1, "Chest: 2 (change outfit to apply)"));
    for (unsigned k = 0; k < nc; ++k)
        CHECK(getf(&fm, chest[k]) == 2.0f);
    CHECK(fm_diff_only(&fm, &snap, chest, nc));
    {
        float two = 2.0f;
        const float *v[14] = {NULL};
        v[PHYS_M_CHEST] = &two;
        CHECK(call(app, "GET", "/status") == 200 && muscles_are(v));
        CHECK(has("\"muscle_mode\":\"muscle\"") && has("\"active_tier\":\"custom\"") && has("\"muscle_float_modified\":3"));
    }
    // The full gcmuscle* name, any case, hits the same slots.
    CHECK(call(app, "POST", "/muscle?muscle=GCMuscleChest&value=2.0") == 200);
    CHECK(has("\"muscle\":\"chest\"") && has("\"written\":0") && has("\"unchanged\":3") && has("\"notified\":false"));
    CHECK(call(app, "POST", "/muscle?muscle=gcmusclechest&value=2.5") == 200 && has("\"written\":3"));
    CHECK(toast_is(2, "Chest: 2.5 (change outfit to apply)"));
    CHECK(call(app, "POST", "/muscle?muscle=CHEST&value=2") == 200 && has("\"written\":3"));
    for (unsigned k = 0; k < nc; ++k)
        CHECK(getf(&fm, chest[k]) == 2.0f);
    CHECK(fm_diff_only(&fm, &snap, chest, nc) && g_toasts.count == 3);
    CHECK(call(app, "POST", "/reset") == 200 && restored_is(3) && fm_same(&fm, &snap));
    CHECK(call(app, "GET", "/status") == 200 && muscles_all_null() && has("\"muscle_mode\":\"stock\""));

    // Sequential edits: chest=1.5, then butt=2.0; the readout tracks both and
    // a quiet POST /reset restores every byte without a toast.
    unsigned toasts = g_toasts.count;
    CHECK(call(app, "POST", "/muscle?muscle=chest&value=1.5") == 200 && has("\"written\":3"));
    CHECK(call(app, "POST", "/muscle?muscle=butt&value=2.0") == 200 && has("\"written\":3"));
    CHECK(toast_is(toasts + 2, "Butt: 2 (change outfit to apply)"));
    for (unsigned k = 0; k < nc; ++k)
        CHECK(getf(&fm, chest[k]) == 1.5f && getf(&fm, butt[k]) == 2.0f);
    CHECK(fm_diff_only(&fm, &snap, both, nc + nb));
    {
        float c = 1.5f, b = 2.0f;
        const float *v[14] = {NULL};
        v[PHYS_M_CHEST] = &c;
        v[PHYS_M_BUTT] = &b;
        CHECK(call(app, "GET", "/status") == 200 && muscles_are(v));
        CHECK(has("\"modified_entries\":6"));
    }
    toasts = g_toasts.count;
    CHECK(call(app, "POST", "/reset?quiet=1") == 200 && restored_is(6) && has("\"stale\":0"));
    CHECK(has("\"quiet\":true") && has("\"notified\":false") && g_toasts.count == toasts);
    CHECK(fm_same(&fm, &snap) && phys_journal_active(&app->journal, PHYS_JK_ALL) == 0);
    CHECK(call(app, "GET", "/status") == 200 && muscles_all_null() && has("\"active_tier\":\"stock\""));

    // quiet=1 writes but never toasts, on /muscle and /preset alike.
    CHECK(call(app, "POST", "/muscle?muscle=neck&value=3&quiet=1") == 200 && has("\"written\":2"));
    CHECK(has("\"quiet\":true") && has("\"notified\":false") && g_toasts.count == toasts);
    CHECK(call(app, "POST", "/muscle?tier=hulk&quiet=1") == 200 && has("\"notified\":false"));
    CHECK(call(app, "POST", "/muscle?value=2&quiet=1") == 200 && has("\"notified\":false"));
    CHECK(call(app, "POST", "/muscle?scale=1.5&quiet=1") == 200 && has("\"notified\":false"));
    CHECK(call(app, "POST", "/preset?mode=buff&quiet=1") == 200 && has("\"written\":3"));
    CHECK(has("\"quiet\":true") && has("\"notified\":false") && g_toasts.count == toasts);
    CHECK(call(app, "POST", "/muscle?muscle=neck&value=1&quiet=0") == 200 && has("\"notified\":true"));
    CHECK(toast_is(toasts + 1, "Neck: 1 (change outfit to apply)"));
    CHECK(call(app, "POST", "/reset?quiet=0") == 200 && has("\"notified\":true") && fm_same(&fm, &snap));

    // Tier, then one muscle on top: only that muscle moves off the tier.
    CHECK(call(app, "POST", "/muscle?tier=hulk") == 200);
    float want[14];
    const float *v[14];
    for (unsigned m = 0; m < 14; ++m) {
        want[m] = spec_value(2, m);
        v[m] = &want[m];
    }
    CHECK(call(app, "GET", "/status") == 200 && muscles_are(v));
    Snapshot hulk = fm_snapshot(&fm);
    CHECK(call(app, "POST", "/muscle?muscle=chest&value=3") == 200 && has("\"written\":3"));
    CHECK(has("\"active_tier\":\"custom\"") && has("\"muscle_mode\":\"muscle\""));
    CHECK(fm_diff_only(&fm, &hulk, chest, nc));
    CHECK(getf(&fm, SLAB_A + 0x0C + 8u * PHYS_M_BICEPS) == 2.5f && getf(&fm, chest[0]) == 3.0f);
    want[PHYS_M_CHEST] = 3.0f;
    CHECK(call(app, "GET", "/status") == 200 && muscles_are(v));
    snapshot_free(&hulk);

    // A bulk value= sets every muscle (waist flat); scale= has no single
    // value per muscle, so the readout goes back to null.
    CHECK(call(app, "POST", "/muscle?value=2") == 200);
    phys_muscle_value_targets(2.0f, false, want);
    CHECK(call(app, "GET", "/status") == 200 && muscles_are(v));
    CHECK(call(app, "POST", "/muscle?muscle=belly&value=0.5") == 200);
    want[PHYS_M_BELLY] = 0.5f;
    CHECK(call(app, "GET", "/status") == 200 && muscles_are(v));
    CHECK(call(app, "POST", "/muscle?scale=1.5") == 200);
    CHECK(call(app, "GET", "/status") == 200 && muscles_all_null() && has("\"muscle_mode\":\"scale\""));
    CHECK(call(app, "POST", "/muscle?muscle=chest&value=1") == 200);
    CHECK(call(app, "GET", "/status") == 200 && has("\"muscle_scale\":1.5,") && has("\"chest\":1,"));
    // tier=stock clears it once nothing is modified.
    CHECK(call(app, "POST", "/muscle?tier=stock") == 200 && fm_same(&fm, &snap));
    CHECK(call(app, "GET", "/status") == 200 && muscles_all_null());

    // One cluster only.
    CHECK(call(app, "POST", "/muscle?muscle=chest&value=4&cluster=1") == 200 && has("\"targeted\":1"));
    CHECK(has("\"cluster\":1") && getf(&fm, chest[1]) == 4.0f && fm_diff_only(&fm, &snap, chest + 1, 1));

    // Detach drops the readout with everything else.
    PhysApplyStats st;
    phys_app_detach(app, true, &st);
    CHECK(st.written == 1 && fm_same(&fm, &snap));
    CHECK(call(app, "GET", "/status") == 200 && muscles_all_null());

    phys_app_free(app);
    free(app);
    snapshot_free(&snap);
    fm_free(&fm);
}

static void test_autoscan(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_catalog(&fm);
    build_slab(&fm);
    Snapshot snap = fm_snapshot(&fm);
    HostCtx hc = {&fm, 0, {0, 0, 0, false, false}, false};
    PhysApp *app = (PhysApp *)malloc(sizeof(*app));
    CHECK(app != NULL && phys_app_init(app));
    app->mem = fm_mem(&fm);
    app->heap_scan = host_scan_logged;
    app->host_ctx = &hc;
    app->notify = capture_toast;
    memset(&g_toasts, 0, sizeof(g_toasts));
    g_scan_logged = 0;
    g_scan_ignore_start = false;

    // Not attached: nothing happens.
    const PhysAutoScan *a = phys_app_autoscan(app);
    CHECK(!a->ran && g_scan_logged == 0 && fm.reads == 0);

    // The fake heap sits below both windows: the 16 MiB pass finds nothing,
    // so exactly one bounded fallback pass follows.
    phys_app_attach(app, 4242, EBOOT);
    a = phys_app_autoscan(app);
    CHECK(a == &app->autoscan && a->ran && a->catalog_ok && a->catalog_eligible == 3 && a->heap_ran);
    CHECK(a->fallback_used && a->verified_clusters == 0 && a->float_slots == 0 && a->error[0] == '\0');
    CHECK(g_scan_logged == 2);
    CHECK(g_scan_log[0].start_addr == UINT64_C(0x10275bf000));
    CHECK(g_scan_log[0].max_bytes == UINT64_C(16) * 1024 * 1024 && g_scan_log[0].max_ms == 5000);
    CHECK(g_scan_log[1].start_addr == UINT64_C(0x1010000000));
    CHECK(g_scan_log[1].max_bytes == UINT64_C(512) * 1024 * 1024 && g_scan_log[1].max_ms == 8000);
    CHECK(!g_scan_log[0].include_files && !g_scan_log[0].allow_fault && !g_scan_log[1].allow_fault);
    CHECK(fm.writes == 0 && fm_same(&fm, &snap) && g_toasts.count == 0);
    CHECK(call(app, "GET", "/status") == 200 && has("\"catalog_scanned\":true") && has("\"catalog_matches\":11"));
    CHECK(has("\"autoscan\":{\"ran\":true,\"catalog_ok\":true,\"heap_ran\":true,\"fallback_used\":true,"
              "\"verified_clusters\":0,\"float_slots\":0"));
    CHECK(call(app, "POST", "/muscle?muscle=chest&value=2") == 409);

    // When the first window holds the preset pool, no fallback pass runs and
    // POST /muscle works straight away with no manual GET /probe/heap.
    phys_app_attach(app, 4343, EBOOT);
    g_scan_logged = 0;
    g_scan_ignore_start = true;
    unsigned bulk = fm.bulk_begin;
    a = phys_app_autoscan(app);
    CHECK(a->catalog_ok && !a->fallback_used && a->verified_clusters == 3 && a->float_slots == 36);
    CHECK(g_scan_logged == 1 && fm.bulk_begin == bulk + 1);
    CHECK(fm.writes == 0 && fm_same(&fm, &snap) && g_toasts.count == 0);
    CHECK(call(app, "GET", "/status") == 200 && has("\"heap_scanned\":true") && has("\"heap_verified_clusters\":3"));
    CHECK(has("\"fallback_used\":false,\"verified_clusters\":3,\"float_slots\":36"));
    CHECK(call(app, "POST", "/muscle?muscle=chest&value=2&quiet=1") == 200 && has("\"written\":3"));
    CHECK(call(app, "POST", "/preset?mode=buff&quiet=1") == 200 && has("\"written\":3"));

    // With live edits it never rescans over them (that would poison the originals).
    g_scan_logged = 0;
    a = phys_app_autoscan(app);
    CHECK(a->ran && !a->heap_ran && g_scan_logged == 0 && a->catalog_ok);
    CHECK(a->verified_clusters == 3 && phys_journal_active(&app->journal, PHYS_JK_ALL) == 6);
    CHECK(call(app, "POST", "/reset?quiet=1") == 200 && fm_same(&fm, &snap));

    // A failing scanner is reported, falls back once, and still writes nothing.
    phys_app_attach(app, 4444, EBOOT);
    unsigned writes = fm.writes;
    g_scan_logged = 0;
    hc.fail = true;
    a = phys_app_autoscan(app);
    CHECK(a->heap_ran && a->fallback_used && g_scan_logged == 2 && a->verified_clusters == 0);
    CHECK(strstr(a->error, "failed") != NULL && fm.writes == writes && fm_same(&fm, &snap));
    hc.fail = false;

    // No host scanner: the catalog probe still runs.
    phys_app_attach(app, 4545, EBOOT);
    app->heap_scan = NULL;
    a = phys_app_autoscan(app);
    CHECK(a->ran && a->catalog_ok && !a->heap_ran && a->catalog_eligible == 3);

    // Detach clears the report.
    phys_app_detach(app, false, NULL);
    CHECK(!app->autoscan.ran && app->autoscan.verified_clusters == 0);

    g_scan_ignore_start = false;
    phys_app_free(app);
    free(app);
    snapshot_free(&snap);
    fm_free(&fm);
}

static void test_reply_and_query(void)
{
    char small[16];
    PhysHttpReply r;
    memset(&r, 0, sizeof(r));
    r.body = small;
    r.cap = sizeof(small);
    phys_reply_printf(&r, "%s", "hello");
    CHECK(r.len == 5 && !r.overflow && !strcmp(small, "hello"));
    phys_reply_printf(&r, "%s", "0123456789a"); // one byte more than fits with the NUL
    CHECK(r.overflow && r.len == 5 && !strcmp(small, "hello"));
    phys_reply_printf(&r, "x"); // stays failed once it has overflowed
    CHECK(r.overflow && r.len == 5);
    r.overflow = false;
    phys_reply_printf(&r, "%s", "0123456789"); // exactly fills the buffer
    CHECK(!r.overflow && r.len == 15 && !strcmp(small, "hello0123456789"));
    phys_reply_printf(&r, "x");
    CHECK(r.overflow && r.len == 15);
    phys_reply_printf(NULL, "x");

    char out[8];
    CHECK(phys_query_get("a=1&bb=22&c=", "bb", out, sizeof(out)) && !strcmp(out, "22"));
    CHECK(phys_query_get("a=1&bb=22&c=", "a", out, sizeof(out)) && !strcmp(out, "1"));
    CHECK(phys_query_get("a=1&bb=22&c=", "c", out, sizeof(out)) && !strcmp(out, ""));
    CHECK(!phys_query_get("a=1&bb=22", "b", out, sizeof(out)) && out[0] == '\0');
    CHECK(!phys_query_get("aa=1", "a", out, sizeof(out)));
    CHECK(!phys_query_get("a=12345678", "a", out, sizeof(out))); // would not fit
    CHECK(phys_query_get("a=1234567", "a", out, sizeof(out)) && !strcmp(out, "1234567"));
    CHECK(!phys_query_get("", "a", out, sizeof(out)) && !phys_query_get(NULL, "a", out, sizeof(out)));
    CHECK(!phys_query_get("a=1", "", out, sizeof(out)) && !phys_query_get("a=1", "a", NULL, 0));
    CHECK(!phys_query_get("a", "a", out, sizeof(out)));
}

// ---------------------------------------------------------------------------
// HTTP server over a real loopback socket
// ---------------------------------------------------------------------------
static void test_body_fat_and_lucia(void)
{
    FakeMem fm;
    memset(&fm, 0, sizeof(fm));
    build_catalog(&fm);

    // Build a realistic two-character heap slab:
    //   Cluster 0 (Jason): 14 muscles (mostly nonzero) + 12 fat (more+less) + 5 shape
    //   Cluster 1 (Lucia): 14 muscles (only butt_muscle=0.03 nonzero!) + 12 fat (more+less,
    //                      12 nonzero!) + 5 shape (breast/hip/belly) -> proves Lucia's clusters
    //                      now verify cleanly even though her stock muscle floats are near-zero.
    const uint64_t slab = UINT64_C(0x0000000700000000);
    const uint64_t jason_base = slab + 0x1000u;
    const uint64_t lucia_base = slab + 0x3000u;
    fm_add(&fm, slab, 0x10000u, FILL_BYTE, true);

    const PhysBodyControl *ctrls = NULL;
    size_t nc = phys_body_controls(&ctrls);
    REQUIRE(nc == PHYS_BODY_COUNT);

    // Track key float addresses for direct memory assertions.
    uint64_t j_chest_m = 0, j_belly_more = 0, j_belly_less = 0, j_hip_w = 0, j_breast_more = 0, j_breast_less = 0;
    uint64_t l_belly_more = 0, l_belly_less = 0, l_butt_more = 0, l_butt_less = 0, l_butt_m = 0, l_breast_more = 0, l_breast_less = 0;

    uint64_t jp = jason_base;
    uint64_t lp = lucia_base;
    for (unsigned c = 0; c < nc; ++c) {
        float jv = 0.0f, lv = 0.0f, jneg = 0.0f, lneg = 0.0f;
        if (ctrls[c].cat == PHYS_BCAT_MUSCLE) {
            jv = kStockVals[ctrls[c].muscle];
            lv = (ctrls[c].muscle == PHYS_M_BUTT) ? 0.03f : 0.0f;
        } else if (ctrls[c].cat == PHYS_BCAT_FAT) {
            jv = (c == PHYS_B_BELLY_FAT) ? 0.08f : 0.0f;
            jneg = (c == PHYS_B_BELLY_FAT) ? 0.12f : 0.0f;
            lv = (c == PHYS_B_BUTT_FAT) ? 0.60f : 0.35f;
            lneg = 0.0f;
        } else {
            jv = (c == PHYS_B_BREAST_SIZE) ? 0.70f : 0.0f;
            lv = (c == PHYS_B_BREAST_SIZE) ? 0.25f : 0.0f;
            lneg = (c == PHYS_B_BREAST_SIZE) ? 0.15f : 0.0f;
        }

        put32(&fm, jp, ctrls[c].more_hash);
        putf(&fm, jp + 4u, jv);
        if (c == PHYS_B_CHEST_MUSCLE) j_chest_m = jp + 4u;
        if (c == PHYS_B_BELLY_FAT)    j_belly_more = jp + 4u;
        if (c == PHYS_B_HIP_WIDTH)    j_hip_w = jp + 4u;
        if (c == PHYS_B_BREAST_SIZE)  j_breast_more = jp + 4u;
        jp += 8u;

        put32(&fm, lp, ctrls[c].more_hash);
        putf(&fm, lp + 4u, lv);
        if (c == PHYS_B_BELLY_FAT)   l_belly_more = lp + 4u;
        if (c == PHYS_B_BUTT_FAT)    l_butt_more = lp + 4u;
        if (c == PHYS_B_BUTT_MUSCLE) l_butt_m = lp + 4u;
        if (c == PHYS_B_BREAST_SIZE) l_breast_more = lp + 4u;
        lp += 8u;

        if (ctrls[c].less_hash != 0u) {
            put32(&fm, jp, ctrls[c].less_hash);
            putf(&fm, jp + 4u, jneg);
            if (c == PHYS_B_BELLY_FAT)   j_belly_less = jp + 4u;
            if (c == PHYS_B_BREAST_SIZE) j_breast_less = jp + 4u;
            jp += 8u;

            put32(&fm, lp, ctrls[c].less_hash);
            putf(&fm, lp + 4u, lneg);
            if (c == PHYS_B_BELLY_FAT)   l_belly_less = lp + 4u;
            if (c == PHYS_B_BUTT_FAT)    l_butt_less = lp + 4u;
            if (c == PHYS_B_BREAST_SIZE) l_breast_less = lp + 4u;
            lp += 8u;
        }
    }
    REQUIRE(j_chest_m && j_belly_more && j_belly_less && j_hip_w && j_breast_more && j_breast_less);
    REQUIRE(l_belly_more && l_belly_less && l_butt_more && l_butt_less && l_butt_m && l_breast_more && l_breast_less);

    Snapshot snap = fm_snapshot(&fm);
    HostCtx hc = {&fm, 0, {0, 0, 0, false, false}, false};
    PhysApp *app = (PhysApp *)malloc(sizeof(*app));
    CHECK(app != NULL && phys_app_init(app));
    app->mem = fm_mem(&fm);
    app->heap_scan = host_scan;
    app->host_ctx = &hc;
    phys_app_attach(app, 901, EBOOT);

    // GET /controls works even before scanning.
    CHECK(call(app, "GET", "/controls") == 200 && json_valid(g_body));
    CHECK(has("\"count\":36") && has("\"key\":\"belly_fat\"") && has("\"signed\":true"));
    CHECK(has("\"key\":\"hip_width\"") && has("\"signed\":false"));
    CHECK(has("\"fat_tiers\":[\"stock\",\"lean\",\"soft\",\"chubby\",\"heavy\",\"plus\",\"ultra\"]"));

    // Heap scan verifies BOTH Jason (0) and Lucia (1), 55 rig-input slots each = 110 total.
    CHECK(call(app, "GET", "/probe/heap") == 200 && json_valid(g_body));
    CHECK(app->heap.verified_clusters == 2u && app->heap.slot_count == 110u);
    CHECK(app->heap.clusters[0].distinct_muscles == 36u && app->heap.clusters[1].distinct_muscles == 36u);

    // Apply fat tier "heavy": writes positive fat values and zeroes opposing `less` slots
    // while leaving breast_size and muscle floats completely untouched.
    CHECK(call(app, "POST", "/fat?tier=heavy&quiet=1") == 200 && json_valid(g_body));
    CHECK(has("\"fat_tier\":\"heavy\"") && has("\"fat_mode\":\"tier\"") && has("\"notified\":false"));
    CHECK(fabsf(getf(&fm, j_belly_more) - 1.60f) < 1e-5f);
    CHECK(getf(&fm, j_belly_less) == 0.0f); // opposing stock 0.12 was zeroed!
    CHECK(fabsf(getf(&fm, l_belly_more) - 1.60f) < 1e-5f);
    CHECK(fabsf(getf(&fm, l_butt_more) - 1.50f) < 1e-5f);
    CHECK(fabsf(getf(&fm, j_hip_w) - 0.80f) < 1e-5f);
    CHECK(fabsf(getf(&fm, j_breast_more) - 0.70f) < 1e-5f); // breast untouched
    CHECK(fabsf(getf(&fm, l_breast_less) - 0.15f) < 1e-5f); // Lucia breast untouched
    CHECK(fabsf(getf(&fm, j_chest_m) - kStockVals[PHYS_M_CHEST]) < 1e-5f); // muscle untouched
    CHECK(phys_journal_active(&app->journal, PHYS_JK_FLOAT) == 0u);
    CHECK(phys_journal_active(&app->journal, PHYS_JK_BODY) > 0u);

    // Combine muscle tier "hulk" ON TOP of fat tier "heavy": both coexist!
    CHECK(call(app, "POST", "/muscle?tier=hulk&quiet=1") == 200 && json_valid(g_body));
    CHECK(fabsf(getf(&fm, j_chest_m) - 2.00f) < 1e-5f);
    CHECK(fabsf(getf(&fm, l_butt_m) - 1.00f) < 1e-5f);
    CHECK(fabsf(getf(&fm, j_belly_more) - 1.60f) < 1e-5f); // fat still heavy!
    CHECK(call(app, "GET", "/status") == 200 && json_valid(g_body));
    CHECK(has("\"active_tier\":\"hulk\"") && has("\"fat_tier\":\"heavy\""));
    CHECK(has("\"belly_fat\":1.6") && has("\"chest_muscle\":2"));

    // Rescan is refused while body floats are modified.
    CHECK(call(app, "GET", "/probe/heap?rescan=1") == 409);

    // Apply negative fat tier "lean": zeroes `more`, writes positive magnitudes into `less`!
    CHECK(call(app, "POST", "/fat?tier=lean&quiet=1") == 200 && json_valid(g_body));
    CHECK(has("\"fat_tier\":\"lean\""));
    CHECK(getf(&fm, j_belly_more) == 0.0f && fabsf(getf(&fm, j_belly_less) - 0.60f) < 1e-5f);
    CHECK(getf(&fm, l_butt_more) == 0.0f && fabsf(getf(&fm, l_butt_less) - 0.40f) < 1e-5f);
    CHECK(fabsf(getf(&fm, j_chest_m) - 2.00f) < 1e-5f); // hulk muscle STILL active!

    // Reset muscles only -> muscles go back to stock, fat stays "lean".
    CHECK(call(app, "POST", "/muscle?tier=stock&quiet=1") == 200 && json_valid(g_body));
    CHECK(fabsf(getf(&fm, j_chest_m) - kStockVals[PHYS_M_CHEST]) < 1e-5f);
    CHECK(fabsf(getf(&fm, l_butt_m) - 0.03f) < 1e-5f);
    CHECK(phys_journal_active(&app->journal, PHYS_JK_FLOAT) == 0u);
    CHECK(phys_journal_active(&app->journal, PHYS_JK_BODY) > 0u);
    CHECK(fabsf(getf(&fm, j_belly_less) - 0.60f) < 1e-5f);

    // Individual body control edits via POST /body: signed dual-input + single-input guard.
    CHECK(call(app, "POST", "/body?control=hip_width&value=-0.5") == 400);
    CHECK(call(app, "POST", "/body?control=bogus&value=1.0") == 400);
    CHECK(call(app, "POST", "/body?control=breast_size&value=-0.75&quiet=1") == 200 && json_valid(g_body));
    CHECK(getf(&fm, l_breast_more) == 0.0f && fabsf(getf(&fm, l_breast_less) - 0.75f) < 1e-5f);
    CHECK(call(app, "POST", "/body?control=breast_size&value=1.5&quiet=1") == 200 && json_valid(g_body));
    CHECK(fabsf(getf(&fm, l_breast_more) - 1.5f) < 1e-5f && getf(&fm, l_breast_less) == 0.0f);
    // POST /body on a muscle updates muscle_set + body_set under PHYS_JK_FLOAT.
    CHECK(call(app, "POST", "/body?control=chest_muscle&value=2.25&quiet=1") == 200 && json_valid(g_body));
    CHECK(fabsf(getf(&fm, j_chest_m) - 2.25f) < 1e-5f);
    CHECK(phys_journal_active(&app->journal, PHYS_JK_FLOAT) == 2u); // Jason + Lucia chest_muscle
    CHECK(call(app, "GET", "/status") == 200 && has("\"chest\":2.25") && has("\"chest_muscle\":2.25"));

    // POST /fat?value=1.25 sets all 12 fat controls uniformly, preserving breast_size=1.5!
    CHECK(call(app, "POST", "/fat?value=1.25&quiet=1") == 200 && json_valid(g_body));
    CHECK(fabsf(getf(&fm, j_belly_more) - 1.25f) < 1e-5f && getf(&fm, j_belly_less) == 0.0f);
    CHECK(fabsf(getf(&fm, l_breast_more) - 1.5f) < 1e-5f);
    CHECK(call(app, "GET", "/status") == 200 && has("\"breast_size\":1.5") && has("\"belly_fat\":1.25"));

    // POST /fat?tier=stock restores ALL fat & shape slots to original bits while chest_muscle stays 2.25!
    CHECK(call(app, "POST", "/fat?tier=stock&quiet=1") == 200 && json_valid(g_body));
    CHECK(phys_journal_active(&app->journal, PHYS_JK_BODY) == 0u);
    CHECK(fabsf(getf(&fm, j_belly_more) - 0.08f) < 1e-5f && fabsf(getf(&fm, j_belly_less) - 0.12f) < 1e-5f);
    CHECK(fabsf(getf(&fm, l_breast_more) - 0.25f) < 1e-5f && fabsf(getf(&fm, l_breast_less) - 0.15f) < 1e-5f);
    CHECK(fabsf(getf(&fm, j_chest_m) - 2.25f) < 1e-5f);

    // POST /reset restores the entire slab byte-for-byte!
    CHECK(call(app, "POST", "/reset&quiet=1") == 404); // sanity: '?' required
    CHECK(call(app, "POST", "/reset?quiet=1") == 200 && json_valid(g_body));
    CHECK(phys_journal_active(&app->journal, PHYS_JK_ALL) == 0u);
    CHECK(fm_same(&fm, &snap));

    // Invalid /fat queries return 400.
    CHECK(call(app, "POST", "/fat") == 400);
    CHECK(call(app, "POST", "/fat?tier=heavy&value=1.0") == 400);
    CHECK(call(app, "POST", "/fat?tier=gigantic") == 400);
    CHECK(call(app, "POST", "/fat?value=6.0") == 400);
    CHECK(call(app, "POST", "/fat?value=-6.0") == 400);

    phys_app_free(app);
    free(app);
    snapshot_free(&snap);
    fm_free(&fm);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    struct { const char *name; void (*fn)(void); } tests[] = {
        {"hashes", test_hashes},
        {"layout_facts", test_layout_facts},
        {"catalog_probe", test_catalog_probe},
        {"catalog_bounds", test_catalog_bounds},
        {"journal", test_journal},
        {"preset_swap", test_preset_swap},
        {"heap_clusters", test_heap_clusters},
        {"heap_scan_driver", test_heap_scan_driver},
        {"muscle_scale", test_muscle_scale},
        {"muscle_values", test_muscle_values},
        {"reply_and_query", test_reply_and_query},
        {"api", test_api},
        {"api_tiers", test_api_tiers},
        {"muscle_one", test_muscle_one},
        {"api_muscles", test_api_muscles},
        {"autoscan", test_autoscan},
        {"body_fat_lucia", test_body_fat_and_lucia},
    };
    for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); ++i) {
        int before = g_checks;
        tests[i].fn();
        printf("ok %-18s %d checks\n", tests[i].name, g_checks - before);
    }
    printf("all %zu tests passed (%d checks)\n", sizeof(tests) / sizeof(tests[0]), g_checks);
    return 0;
}
