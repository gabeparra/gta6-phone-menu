#ifndef PHYSIQUE_API_H
#define PHYSIQUE_API_H

// Portable endpoint layer: owns the probe state and turns HTTP requests into
// JSON. The PS5 glue only supplies memory callbacks and the region scanner,
// so every endpoint runs unmodified in the host tests.

#include "physique_probe.h"

#define PHYS_MOD_NAME    "gta6-physique"
#define PHYS_MOD_VERSION "0.4.0"

typedef struct {
    int status;               // 200, 400, 404, 405, 409, 500, 503
    const char *content_type; // defaults to application/json
    char *body;               // write here
    size_t cap;
    size_t len;
    bool overflow;            // set by phys_reply_printf when the body did not fit
} PhysHttpReply;

// Appends formatted text to a reply body; sets reply->overflow when it would
// not fit (the body is then left truncated and NUL-terminated).
void phys_reply_printf(PhysHttpReply *reply, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

// Copies the value of `key` from a query string ("a=1&b=2") into out.
bool phys_query_get(const char *query, const char *key, char *out, size_t cap);

#define PHYS_PEEK_MAX 1024u

typedef struct {
    uint64_t start_addr;
    uint64_t max_bytes;
    uint32_t max_ms;
    bool include_files; // also scan file-backed RW mappings
    bool allow_fault;   // fall back to faulting reads when page tables are unavailable
} PhysHeapScanOpts;

// Read-only scan run once right after attaching (phys_app_autoscan). The
// first window holds the preset pool on the PS5 Pro boots measured so far
// (109 verified clusters in ~460 ms); the second pass covers other ASLR
// layouts when the first finds nothing. A partial pool widens the local window once.
#define PHYS_AUTOSCAN_START          UINT64_C(0x10275bf000)
#define PHYS_AUTOSCAN_MB             16u
#define PHYS_AUTOSCAN_MS             5000u
#define PHYS_AUTOSCAN_FALLBACK_START UINT64_C(0x1010000000)
#define PHYS_AUTOSCAN_FALLBACK_MB    512u
#define PHYS_AUTOSCAN_FALLBACK_MS    8000u

typedef struct {
    bool ran;
    bool catalog_ok;
    bool heap_ran;          // false without a host scanner or with live float edits
    bool fallback_used;
    uint32_t catalog_eligible;
    uint32_t verified_clusters;
    uint32_t float_slots;
    uint32_t elapsed_ms;    // both heap passes
    char error[160];        // last scanner error, if any
} PhysAutoScan;

typedef struct {
    bool attached;
    int pid;
    uint64_t eboot_base;
    PhysMem mem;
    float muscle_scale;      // last scale= (1.0 unless muscle_mode is "scale")
    float muscle_value;      // last value= (0.0 unless muscle_mode is "value")
    const char *muscle_mode; // "stock", "scale", "value", "tier" or "muscle"
    const char *active_tier; // "stock", "custom" (scale/value/muscle), or a tier name
    // Last value commanded per muscle (PHYS_M_*). Set by tier=, value= and
    // muscle=; cleared by scale= (relative, no single value), by tier=stock and
    // POST /reset once nothing is modified, and on attach/detach.
    bool muscle_set[PHYS_MUSCLE_COUNT];
    float muscle_cur[PHYS_MUSCLE_COUNT];
    const char *fat_tier;    // "stock", "custom", or a PhysFatTier name
    const char *fat_mode;    // "stock", "tier", "value" or "body"
    bool body_set[PHYS_BODY_COUNT];
    float body_cur[PHYS_BODY_COUNT];
    PhysAutoScan autoscan;
    bool shutdown_requested;
    const char *log_ring;
    size_t log_len;

    // Host hook: gathers the scannable regions and runs phys_heap_scan().
    bool (*heap_scan)(void *host_ctx, PhysHeap *heap, const PhysHeapScanOpts *opts,
                      char *err, size_t err_cap);
    void *host_ctx;
    // Optional host hook: shows `msg` as an on-screen toast (the PS5 glue
    // prefixes "GTA VI Physique | "). Called only after a POST that wrote,
    // and never when the POST passed quiet=1.
    void (*notify)(void *host_ctx, const char *msg);

    PhysJournal journal;
    PhysCatalog catalog;
    PhysHeap heap;
} PhysApp;

bool phys_app_init(PhysApp *app);
void phys_app_free(PhysApp *app);
void phys_app_attach(PhysApp *app, int pid, uint64_t eboot_base);
// Drops all per-process state. With `restore`, first puts every modified byte
// back (pass false when the game process is already gone).
void phys_app_detach(PhysApp *app, bool restore, PhysApplyStats *st);
const char *phys_app_preset_mode(const PhysApp *app);
// Strictly read-only: the wardrobe catalog probe, then a bounded heap scan at
// PHYS_AUTOSCAN_START and up to one bounded fallback for an empty or partial
// pool. Fills and returns app->autoscan.
const PhysAutoScan *phys_app_autoscan(PhysApp *app);

// PhysHttpHandler: ctx is the PhysApp.
void phys_app_handle(void *ctx, const char *method, const char *path, const char *query,
                     PhysHttpReply *reply);

#endif
