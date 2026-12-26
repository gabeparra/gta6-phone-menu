#include "physique_api.h"

#include <errno.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void phys_reply_printf(PhysHttpReply *reply, const char *fmt, ...)
{
    if (!reply || reply->overflow || reply->len >= reply->cap) {
        if (reply)
            reply->overflow = true;
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(reply->body + reply->len, reply->cap - reply->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= reply->cap - reply->len) {
        reply->overflow = true;
        reply->body[reply->len] = '\0';
        return;
    }
    reply->len += (size_t)n;
}

bool phys_query_get(const char *query, const char *key, char *out, size_t cap)
{
    size_t klen = key ? strlen(key) : 0;
    if (out && cap > 0)
        out[0] = '\0';
    if (!query || klen == 0 || !out || cap == 0)
        return false;
    for (const char *p = query; *p;) {
        const char *end = strchr(p, '&');
        size_t plen = end ? (size_t)(end - p) : strlen(p);
        if (plen > klen && p[klen] == '=' && !strncmp(p, key, klen)) {
            size_t vlen = plen - klen - 1u;
            if (vlen >= cap)
                return false;
            memcpy(out, p + klen + 1u, vlen);
            out[vlen] = '\0';
            return true;
        }
        if (!end)
            break;
        p = end + 1;
    }
    return false;
}

#define P(...) phys_reply_printf(reply, __VA_ARGS__)

#define TOAST_SUFFIX " (change outfit to apply)"

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
static void sync_muscle_to_body(PhysApp *app)
{
    for (unsigned c = 0; c < PHYS_BODY_COUNT; ++c) {
        const PhysBodyControl *bc = phys_body_control(c);
        if (bc && bc->cat == PHYS_BCAT_MUSCLE && bc->muscle < PHYS_MUSCLE_COUNT) {
            app->body_set[c] = app->muscle_set[bc->muscle];
            app->body_cur[c] = app->muscle_cur[bc->muscle];
        }
    }
}

static void muscle_state_stock(PhysApp *app)
{
    app->muscle_scale = 1.0f;
    app->muscle_value = 0.0f;
    app->muscle_mode = "stock";
    app->active_tier = "stock";
    memset(app->muscle_set, 0, sizeof(app->muscle_set));
    memset(app->muscle_cur, 0, sizeof(app->muscle_cur));
    sync_muscle_to_body(app);
}

static void body_state_stock(PhysApp *app)
{
    app->fat_tier = "stock";
    app->fat_mode = "stock";
    for (unsigned c = 0; c < PHYS_BODY_COUNT; ++c) {
        const PhysBodyControl *bc = phys_body_control(c);
        if (bc && bc->cat != PHYS_BCAT_MUSCLE) {
            app->body_set[c] = false;
            app->body_cur[c] = 0.0f;
        }
    }
}

static void muscle_state_targets(PhysApp *app, const float target[PHYS_MUSCLE_COUNT])
{
    for (unsigned m = 0; m < PHYS_MUSCLE_COUNT; ++m) {
        app->muscle_set[m] = true;
        app->muscle_cur[m] = target[m];
    }
    sync_muscle_to_body(app);
}

static void body_state_targets(PhysApp *app, const float target[PHYS_BODY_COUNT], uint64_t mask)
{
    for (unsigned c = 0; c < PHYS_BODY_COUNT; ++c) {
        if (!(mask & (UINT64_C(1) << c)))
            continue;
        app->body_set[c] = true;
        app->body_cur[c] = target[c];
        const PhysBodyControl *bc = phys_body_control(c);
        if (bc && bc->cat == PHYS_BCAT_MUSCLE && bc->muscle < PHYS_MUSCLE_COUNT) {
            app->muscle_set[bc->muscle] = true;
            app->muscle_cur[bc->muscle] = target[c];
        }
    }
}

bool phys_app_init(PhysApp *app)
{
    if (!app)
        return false;
    memset(app, 0, sizeof(*app));
    muscle_state_stock(app);
    body_state_stock(app);
    phys_journal_init(&app->journal);
    return phys_heap_init(&app->heap);
}

void phys_app_free(PhysApp *app)
{
    if (app)
        phys_heap_free(&app->heap);
}

static void clear_process_state(PhysApp *app)
{
    uint32_t pass = app->heap.pass;
    phys_journal_init(&app->journal);
    memset(&app->catalog, 0, sizeof(app->catalog));
    if (app->heap.hits)
        phys_heap_begin(&app->heap, 0);
    app->heap.pass = pass;
    muscle_state_stock(app);
    body_state_stock(app);
    memset(&app->autoscan, 0, sizeof(app->autoscan));
}

void phys_app_attach(PhysApp *app, int pid, uint64_t eboot_base)
{
    clear_process_state(app);
    app->attached = true;
    app->pid = pid;
    app->eboot_base = eboot_base;
}

void phys_app_detach(PhysApp *app, bool restore, PhysApplyStats *st)
{
    if (st)
        memset(st, 0, sizeof(*st));
    if (restore && app->attached)
        phys_journal_restore(&app->journal, &app->mem, PHYS_JK_ALL, st);
    clear_process_state(app);
    app->attached = false;
    app->pid = 0;
    app->eboot_base = 0;
}

const char *phys_app_preset_mode(const PhysApp *app)
{
    uint32_t active = phys_journal_active(&app->journal, PHYS_JK_CATALOG);
    if (active == 0)
        return app->catalog.scanned && app->catalog.primary_buff > 0 ? "custom" : "stock";
    return active == phys_preset_eligible(&app->catalog) ? "buff" : "custom";
}

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
static bool parse_u64(const char *s, uint64_t *out)
{
    char *end = NULL;
    if (!s || !*s || *s == '-' || *s == '+' || *s == ' ')
        return false;
    errno = 0;
    unsigned long long v = strtoull(s, &end, 0);
    if (errno != 0 || end == s || *end != '\0')
        return false;
    *out = (uint64_t)v;
    return true;
}

static bool parse_float(const char *s, float *out)
{
    char *end = NULL;
    if (!s || !*s || *s == ' ')
        return false;
    errno = 0;
    float v = strtof(s, &end);
    if (errno != 0 || end == s || *end != '\0' || !phys_float_finite(v))
        return false;
    *out = v;
    return true;
}

static bool query_u64(const char *query, const char *key, uint64_t *out)
{
    char buf[40];
    return phys_query_get(query, key, buf, sizeof(buf)) && parse_u64(buf, out);
}

static bool query_flag(const char *query, const char *key)
{
    uint64_t v = 0;
    return query_u64(query, key, &v) && v != 0;
}

// True when `key=` appears at all, even with an empty or over-long value, so
// a malformed optional parameter is rejected instead of silently ignored.
static bool query_has(const char *query, const char *key)
{
    size_t klen = strlen(key);
    for (const char *p = query; p && *p;) {
        if (!strncmp(p, key, klen) && p[klen] == '=')
            return true;
        p = strchr(p, '&');
        if (p)
            p++;
    }
    return false;
}

static void reply_error(PhysHttpReply *reply, int status, const char *msg);

// Optional quiet=0|1. Replies 400 and returns false when malformed.
static bool parse_quiet(const char *query, bool *quiet, PhysHttpReply *reply)
{
    uint64_t q = 0;
    *quiet = false;
    if (!query_has(query, "quiet"))
        return true;
    if (!query_u64(query, "quiet", &q) || q > 1) {
        reply_error(reply, 400, "quiet must be 0 or 1");
        return false;
    }
    *quiet = q == 1;
    return true;
}

static void json_str(PhysHttpReply *reply, const char *s)
{
    P("\"");
    for (; s && *s; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\')
            P("\\%c", c);
        else if (c < 0x20 || c >= 0x7f)
            P("\\u%04x", c);
        else
            P("%c", c);
    }
    P("\"");
}

#ifdef PHYS_TEST_DIAGNOSTICS
static void json_float(PhysHttpReply *reply, uint32_t bits)
{
    float f = phys_bits_to_float(bits);
    float a = fabsf(f);
    if (bits == 0)
        P("0");
    else if (phys_float_finite(f) && a >= 1e-6f && a <= 1e7f)
        P("%.6g", (double)f);
    else
        P("null");
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Emits "u32":[...],"f32":[...] for a live read of [addr, addr + len).
static void json_dump(PhysHttpReply *reply, const PhysMem *mem, uint64_t addr, size_t len)
{
    uint8_t buf[PHYS_PEEK_MAX];
    if (len > sizeof(buf))
        len = sizeof(buf);
    P("\"dump_addr\":\"0x%llx\",", (unsigned long long)addr);
    if (!phys_valid_range(addr, len) || !mem->read(mem->ctx, addr, buf, len)) {
        P("\"u32\":null,\"f32\":null");
        return;
    }
    P("\"u32\":[");
    for (size_t i = 0; i + 4u <= len; i += 4u)
        P("%s\"%08x\"", i ? "," : "", le32(buf + i));
    P("],\"f32\":[");
    for (size_t i = 0; i + 4u <= len; i += 4u) {
        if (i)
            P(",");
        json_float(reply, le32(buf + i));
    }
    P("]");
}

#endif
static void reply_error(PhysHttpReply *reply, int status, const char *msg)
{
    reply->status = status;
    reply->len = 0;
    reply->overflow = false;
    P("{\"error\":");
    json_str(reply, msg);
    P("}\n");
}

// Toast for a POST that changed game memory. Silent when nothing was written,
// so a repeated or refused request never spams the screen.
// quiet=1 suppresses it so a front end (gta6-phone-menu) can show its own.
static bool notify(PhysApp *app, bool quiet, const PhysApplyStats *st, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));
static bool notify(PhysApp *app, bool quiet, const PhysApplyStats *st, const char *fmt, ...)
{
    char msg[160];
    va_list ap;
    if (quiet || !app->notify || st->written == 0)
        return false;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    app->notify(app->host_ctx, msg);
    return true;
}

static void json_stats(PhysHttpReply *reply, const PhysApplyStats *st)
{
    P("\"targeted\":%u,\"written\":%u,\"unchanged\":%u,\"stale\":%u,\"failed\":%u",
      st->targeted, st->written, st->unchanged, st->stale, st->failed);
}

#ifdef PHYS_TEST_DIAGNOSTICS
static const char *tag_name(uint32_t key)
{
    switch (key) {
    case PHYS_TAG_BODYSHAPE_PRIMARY:   return "bodyshapeprimary";
    case PHYS_TAG_BODYSHAPE_SECONDARY: return "bodyshapesecondary";
    case PHYS_TAG_BODYSHAPE_TERTIARY:  return "bodyshapetertiary";
    case PHYS_TAG_HEADSCALE:           return "headscale_tag";
    default:                           return "";
    }
}

static const char *hash_name(uint32_t hash)
{
    const PhysHashDef *defs = NULL;
    int idx = phys_hash_lookup(hash);
    phys_hash_defs(&defs);
    return idx >= 0 ? defs[idx].name : "";
}

#endif
static bool ensure_catalog(PhysApp *app, bool rescan)
{
    if (app->catalog.scanned && app->catalog.slots_loaded > 0 && !rescan)
        return true;
    return phys_catalog_probe(&app->mem, app->eboot_base, &app->catalog);
}

// ---------------------------------------------------------------------------
// Read-only auto-scan on attach
// ---------------------------------------------------------------------------
static bool autoscan_pass(PhysApp *app, uint64_t start, uint32_t mb, uint32_t ms)
{
    PhysHeapScanOpts opts;
    memset(&opts, 0, sizeof(opts));
    opts.start_addr = start;
    opts.max_bytes = (uint64_t)mb * 1024u * 1024u;
    opts.max_ms = ms;
    app->autoscan.error[0] = '\0';
    if (!app->heap_scan(app->host_ctx, &app->heap, &opts, app->autoscan.error,
                        sizeof(app->autoscan.error)))
        return false;
    app->autoscan.elapsed_ms += app->heap.elapsed_ms;
    return true;
}

const PhysAutoScan *phys_app_autoscan(PhysApp *app)
{
    PhysAutoScan *a = &app->autoscan;
    memset(a, 0, sizeof(*a));
    if (!app->attached || !app->mem.read)
        return a;
    a->ran = true;
    // Never re-probe over live edits: that would record our own writes as originals.
    if (phys_journal_active(&app->journal, PHYS_JK_CATALOG) == 0)
        a->catalog_ok = ensure_catalog(app, false);
    else
        a->catalog_ok = app->catalog.scanned;
    a->catalog_eligible = phys_preset_eligible(&app->catalog);

    if (app->heap_scan && app->heap.hits && phys_journal_active(&app->journal, PHYS_JK_ANY_FLOAT) == 0) {
        a->heap_ran = true;
        bool ok = autoscan_pass(app, PHYS_AUTOSCAN_START, PHYS_AUTOSCAN_MB, PHYS_AUTOSCAN_MS);
        if (!ok || app->heap.verified_clusters == 0) {
            a->fallback_used = true;
            autoscan_pass(app, PHYS_AUTOSCAN_FALLBACK_START, PHYS_AUTOSCAN_FALLBACK_MB,
                          PHYS_AUTOSCAN_FALLBACK_MS);
        } else if (app->heap.slot_count < PHYS_BODY_COUNT) {
            // On some boots the 16 MiB window clips the preset pool. Keep
            // the known window inside one bounded, read-only wider pass.
            a->fallback_used = true;
            autoscan_pass(app, PHYS_AUTOSCAN_START - (32u << 20), 96u, PHYS_AUTOSCAN_MS);
        }
    }
    a->verified_clusters = app->heap.scanned ? app->heap.verified_clusters : 0;
    a->float_slots = app->heap.scanned ? app->heap.slot_count : 0;
    return a;
}

// ---------------------------------------------------------------------------
// GET /status
// ---------------------------------------------------------------------------
static void handle_status(PhysApp *app, PhysHttpReply *reply)
{
    const PhysHeap *h = &app->heap;
    const PhysAutoScan *a = &app->autoscan;
    P("{\"mod\":\"%s\",\"version\":\"%s\",\"title_id\":\"%s\",\"game_version\":\"%s\",",
      PHYS_MOD_NAME, PHYS_MOD_VERSION, PHYS_TITLE_ID, PHYS_VERSION_STR);
    P("\"attached\":%s,\"pid\":%d,\"eboot_base\":\"0x%llx\",",
      app->attached ? "true" : "false", app->pid, (unsigned long long)app->eboot_base);
    P("\"catalog_scanned\":%s,\"catalog_matches\":%u,\"catalog_eligible\":%u,",
      app->catalog.scanned ? "true" : "false", app->catalog.match_total,
      phys_preset_eligible(&app->catalog));
    P("\"heap_scanned\":%s,\"heap_complete\":%s,\"heap_next_addr\":\"0x%llx\",",
      h->scanned ? "true" : "false", h->complete ? "true" : "false",
      (unsigned long long)h->next_addr);
    P("\"heap_mb_scanned\":%.1f,\"heap_clusters\":%u,\"heap_verified_clusters\":%u,",
      (double)h->bytes_scanned / (1024.0 * 1024.0), h->cluster_total, h->verified_clusters);
    P("\"heap_preset_matches\":%u,\"muscle_float_count\":%u,\"body_float_count\":%u,",
      h->preset_total, h->slot_count, h->slot_count);
    P("\"preset_mode\":\"%s\",\"active_tier\":\"%s\",\"muscle_mode\":\"%s\","
      "\"fat_tier\":\"%s\",\"fat_mode\":\"%s\",",
      phys_app_preset_mode(app), app->active_tier, app->muscle_mode,
      app->fat_tier, app->fat_mode);
    P("\"muscle_scale\":%.4g,\"muscle_value\":", (double)app->muscle_scale);
    if (!strcmp(app->muscle_mode, "value"))
        P("%.4g", (double)app->muscle_value);
    else
        P("null");
    P(",\"muscles\":{");
    for (unsigned m = 0; m < PHYS_MUSCLE_COUNT; ++m) {
        P("%s\"%s\":", m ? "," : "", phys_muscle_short_name(m));
        if (app->muscle_set[m])
            P("%.4g", (double)app->muscle_cur[m]);
        else
            P("null");
    }
    P("},\"body\":{");
    for (unsigned c = 0; c < PHYS_BODY_COUNT; ++c) {
        const PhysBodyControl *bc = phys_body_control(c);
        P("%s\"%s\":", c ? "," : "", bc->key);
        if (app->body_set[c])
            P("%.4g", (double)app->body_cur[c]);
        else
            P("null");
    }
    P("},\"autoscan\":{\"ran\":%s,\"catalog_ok\":%s,\"heap_ran\":%s,\"fallback_used\":%s,"
      "\"verified_clusters\":%u,\"float_slots\":%u,\"elapsed_ms\":%u}",
      a->ran ? "true" : "false", a->catalog_ok ? "true" : "false",
      a->heap_ran ? "true" : "false", a->fallback_used ? "true" : "false",
      a->verified_clusters, a->float_slots, a->elapsed_ms);
    P(",\"muscle_float_modified\":%u,\"body_float_modified\":%u,\"modified_entries\":%u,\"stale_entries\":%u}\n",
      phys_journal_active(&app->journal, PHYS_JK_FLOAT),
      phys_journal_active(&app->journal, PHYS_JK_BODY),
      phys_journal_active(&app->journal, PHYS_JK_ALL), app->journal.stale_total);
}

// ---------------------------------------------------------------------------
// GET /probe
// ---------------------------------------------------------------------------
#ifdef PHYS_TEST_DIAGNOSTICS
static const char *match_kind_name(uint8_t kind)
{
    switch (kind) {
    case PHYS_MATCH_TAG_KEY:   return "tag_key";
    case PHYS_MATCH_TAG_VALUE: return "tag_value";
    case PHYS_MATCH_ITEM_ID:   return "item_id";
    default:                   return "";
    }
}

static void handle_probe(PhysApp *app, const char *query, PhysHttpReply *reply)
{
    bool rescan = query_flag(query, "rescan");
    if (rescan && phys_journal_active(&app->journal, PHYS_JK_CATALOG) > 0) {
        reply_error(reply, 409, "catalog tags are modified; POST /reset before rescanning");
        return;
    }
    if (!ensure_catalog(app, rescan)) {
        reply->status = 500;
        P("{\"scanned\":false,\"error\":");
        json_str(reply, app->catalog.error);
        P(",\"reads\":%u,\"read_failures\":%u}\n", app->catalog.reads, app->catalog.read_failures);
        return;
    }

    PhysCatalog *c = &app->catalog;
    uint64_t offset = 0, limit = 200, key = 0, val = 0;
    bool by_key = query_u64(query, "key", &key), by_val = query_u64(query, "val", &val);
    query_u64(query, "offset", &offset);
    query_u64(query, "limit", &limit);
    if (limit > 500)
        limit = 500;

    P("{\"scanned\":true,\"note\":");
    json_str(reply, c->error);
    P(",\"slots_ptr\":\"0x%llx\",\"slots_count\":%u,\"slots_walked\":%u,\"slots_loaded\":%u,"
      "\"slots_skipped\":%u,\"items_seen\":%u,\"tags_seen\":%u,\"reads\":%u,\"read_failures\":%u,"
      "\"budget_exhausted\":%s,",
      (unsigned long long)c->slots_ptr, c->slots_count, c->slots_walked, c->slots_loaded,
      c->slots_skipped, c->items_seen, c->tags_seen, c->reads, c->read_failures,
      c->budget_exhausted ? "true" : "false");
    P("\"match_total\":%u,\"match_stored\":%u,\"truncated\":%s,\"bodyshapeprimary_values\":%u,"
      "\"primary_stock\":%u,\"primary_buff_leftover\":%u,\"preset_eligible\":%u,"
      "\"preset_mode\":\"%s\",\"offset\":%llu,\"limit\":%llu,\"matches\":[",
      c->match_total, c->match_count, c->truncated ? "true" : "false", c->primary_tags,
      c->primary_stock, c->primary_buff, phys_preset_eligible(c), phys_app_preset_mode(app),
      (unsigned long long)offset, (unsigned long long)limit);

    uint64_t seen = 0, emitted = 0;
    for (uint32_t i = 0; i < c->match_count; ++i) {
        const PhysCatalogMatch *m = &c->matches[i];
        if ((by_key && m->tag_key != (uint32_t)key) || (by_val && m->orig_val != (uint32_t)val))
            continue;
        if (seen++ < offset || emitted >= limit)
            continue;
        phys_catalog_refresh(&app->mem, c, i, 1); // live cur_val for what is shown
        P("%s{\"idx\":%u,\"kind\":\"%s\",\"slot_idx\":%u,\"item_idx\":%u,\"item_id\":\"0x%08x\","
          "\"category\":\"0x%08x\",\"item_addr\":\"0x%llx\",\"tag_addr\":\"0x%llx\","
          "\"tag_key\":\"0x%08x\",\"tag_name\":\"%s\",\"value_idx\":%u,\"values_cnt\":%u,"
          "\"value_addr\":\"0x%llx\",\"orig_val\":\"0x%08x\",\"cur_val\":\"0x%08x\","
          "\"val_name\":\"%s\"}",
          emitted ? "," : "", i, match_kind_name(m->kind), m->slot_idx, m->item_idx, m->item_id,
          m->category, (unsigned long long)m->item_addr, (unsigned long long)m->tag_addr,
          m->tag_key, tag_name(m->tag_key), m->value_idx, m->values_cnt,
          (unsigned long long)m->value_addr, m->orig_val, m->cur_val, hash_name(m->orig_val));
        emitted++;
    }
    P("],\"filtered_total\":%llu}\n", (unsigned long long)seen);
}

// ---------------------------------------------------------------------------
// GET /probe/heap
// ---------------------------------------------------------------------------
static const char *stop_reason(const PhysHeap *h)
{
    if (h->complete)
        return "complete";
    if (h->stopped_hits)
        return "hit_list_full";
    if (h->stopped_bytes)
        return "byte_budget";
    if (h->stopped_time)
        return "time_budget";
    if (h->aborted)
        return "aborted";
    return "none";
}

static void json_layout(PhysHttpReply *reply, const char *name, const PhysFloatLayout *l)
{
    P("\"%s\":{\"delta\":%d,\"total\":%u,\"compatible\":%u,\"nonzero\":%u,\"verified\":%s}",
      name, l->delta, l->total, l->compatible, l->nonzero, l->verified ? "true" : "false");
}

static void json_cluster(PhysApp *app, PhysHttpReply *reply, uint32_t idx, bool dump)
{
    const PhysHashDef *defs = NULL;
    const PhysCluster *c = &app->heap.clusters[idx];
    phys_hash_defs(&defs);

    P("{\"idx\":%u,\"addr\":\"0x%llx\",\"span\":%u,\"distinct_muscles\":%u,\"near_preset\":%s,",
      idx, (unsigned long long)c->addr, c->span, c->distinct_muscles,
      c->near_preset ? "true" : "false");
    if (c->near_preset)
        P("\"preset_hash\":\"0x%08x\",\"preset_name\":\"%s\",\"preset_addr\":\"0x%llx\",",
          c->preset_hash, hash_name(c->preset_hash), (unsigned long long)c->preset_addr);
    P("\"layout\":{");
    json_layout(reply, "rig_input", &c->layout[PHYS_KIND_MUSCLE_INPUT]);
    P(",");
    json_layout(reply, "control_id", &c->layout[PHYS_KIND_MUSCLE_CTRL]);
    P("},\"float_slots\":%u,\"members\":[", c->slot_count);
    for (unsigned m = 0; m < c->member_count; ++m) {
        const PhysHashDef *d = &defs[c->members[m].def];
        P("%s{\"off\":%u,\"hash\":\"0x%08x\",\"name\":\"%s\",\"role\":\"%s\"}", m ? "," : "",
          c->members[m].off, d->hash, d->name, d->role);
    }
    P("],\"slots\":[");
    for (uint32_t s = 0; s < c->slot_count; ++s) {
        const PhysFloatSlot *slot = &app->heap.slots[c->slot_first + s];
        P("%s{\"name\":\"%s\",\"hash_addr\":\"0x%llx\",\"float_addr\":\"0x%llx\",\"orig_val\":",
          s ? "," : "", hash_name(slot->hash), (unsigned long long)slot->hash_addr,
          (unsigned long long)slot->float_addr);
        json_float(reply, slot->orig_bits);
        P("}");
    }
    P("]");
    if (dump) {
        // 32 bytes of lead-in, the cluster, then 96 bytes of trailing context.
        size_t len = 32u + c->span + 96u;
        P(",");
        json_dump(reply, &app->mem, (c->addr - 32u) & ~UINT64_C(3), len > 640u ? 640u : len);
    }
    P("}");
}

static void handle_heap(PhysApp *app, const char *query, PhysHttpReply *reply)
{
    PhysHeap *h = &app->heap;
    bool rescan = query_flag(query, "rescan"), cont = query_flag(query, "continue");

    if (!h->scanned || rescan || cont) {
        PhysHeapScanOpts opts;
        uint64_t v = 0;
        char err[160] = "";
        if (phys_journal_active(&app->journal, PHYS_JK_ANY_FLOAT) > 0) {
            reply_error(reply, 409, "body floats are modified; POST /reset before rescanning");
            return;
        }
        if (!app->heap_scan || !h->hits) {
            reply_error(reply, 503, "heap scan is not available on this host");
            return;
        }
        memset(&opts, 0, sizeof(opts));
        if (cont) {
            if (!h->scanned || h->complete) {
                reply_error(reply, 409, "no unfinished pass to continue; use rescan=1");
                return;
            }
            opts.start_addr = h->next_addr;
        } else if (query_has(query, "start")) {
            if (!query_u64(query, "start", &opts.start_addr)) {
                reply_error(reply, 400, "start must be an address such as 0x200000000");
                return;
            }
        }
        opts.max_bytes = PHYS_DEFAULT_SCAN_BYTES;
        if (query_u64(query, "max_mb", &v)) {
            if (v < 1)
                v = 1;
            if (v > 16384)
                v = 16384;
            opts.max_bytes = v * 1024u * 1024u;
        }
        opts.max_ms = PHYS_DEFAULT_SCAN_MS;
        if (query_u64(query, "max_ms", &v)) {
            if (v < 100)
                v = 100;
            if (v > 120000)
                v = 120000;
            opts.max_ms = (uint32_t)v;
        }
        opts.include_files = query_flag(query, "files");
        opts.allow_fault = query_flag(query, "fallback");
        if (!app->heap_scan(app->host_ctx, h, &opts, err, sizeof(err))) {
            reply_error(reply, 500, err[0] ? err : "heap scan failed");
            return;
        }
    }

    const PhysHashDef *defs = NULL;
    size_t def_count = phys_hash_defs(&defs);
    uint64_t offset = 0, limit = 8, plimit = 16, dump = 1;
    query_u64(query, "offset", &offset);
    query_u64(query, "limit", &limit);
    query_u64(query, "plimit", &plimit);
    query_u64(query, "dump", &dump);
    if (limit > 32)
        limit = 32;
    if (plimit > PHYS_MAX_PRESET_HITS)
        plimit = PHYS_MAX_PRESET_HITS;

    P("{\"scanned\":true,\"pass\":%u,\"complete\":%s,\"stopped\":\"%s\",\"start_addr\":\"0x%llx\","
      "\"next_addr\":\"0x%llx\",\"mb_scanned\":%.2f,\"elapsed_ms\":%u,\"regions_total\":%u,"
      "\"regions_scanned\":%u,\"hits\":%u,\"hash_counts\":{",
      h->pass, h->complete ? "true" : "false", stop_reason(h),
      (unsigned long long)h->start_addr, (unsigned long long)h->next_addr,
      (double)h->bytes_scanned / (1024.0 * 1024.0), h->elapsed_ms, h->regions_total,
      h->regions_scanned, h->hit_count);
    bool first = true;
    for (size_t i = 0; i < def_count; ++i) {
        if (h->def_counts[i] == 0)
            continue;
        P("%s\"%s:%s\":%u", first ? "" : ",", defs[i].name, defs[i].role, h->def_counts[i]);
        first = false;
    }
    P("},\"cluster_total\":%u,\"cluster_stored\":%u,\"verified_clusters\":%u,"
      "\"muscle_float_count\":%u,\"slots_truncated\":%s,\"preset_raw_total\":%u,"
      "\"preset_matches\":%u,\"presets\":[",
      h->cluster_total, h->cluster_count, h->verified_clusters, h->slot_count,
      h->slots_truncated ? "true" : "false", h->preset_raw_total, h->preset_total);
    for (uint32_t i = 0; i < h->preset_count && i < plimit; ++i) {
        const PhysPresetHit *ph = &h->presets[i];
        P("%s{\"addr\":\"0x%llx\",\"hash\":\"0x%08x\",\"name\":\"%s\",\"near_muscle\":%s,"
          "\"plausible_floats\":%u", i ? "," : "", (unsigned long long)ph->addr, ph->hash,
          hash_name(ph->hash), ph->near_muscle ? "true" : "false", ph->plausible_floats);
        if (dump) {
            P(",");
            json_dump(reply, &app->mem, ph->addr - 64u, 132u);
        }
        P("}");
    }
    P("],\"offset\":%llu,\"limit\":%llu,\"clusters\":[",
      (unsigned long long)offset, (unsigned long long)limit);
    for (uint64_t i = offset; i < h->cluster_count && i - offset < limit; ++i) {
        if (i > offset)
            P(",");
        json_cluster(app, reply, (uint32_t)i, dump != 0);
    }
    P("]}\n");
}

// ---------------------------------------------------------------------------
// GET /peek
// ---------------------------------------------------------------------------
static void handle_peek(PhysApp *app, const char *query, PhysHttpReply *reply)
{
    uint8_t buf[PHYS_PEEK_MAX];
    uint64_t addr = 0, len = 256;
    if (!query_u64(query, "addr", &addr)) {
        reply_error(reply, 400, "addr is required, for example /peek?addr=0x200000000&len=256");
        return;
    }
    if (query_has(query, "len") && !query_u64(query, "len", &len)) {
        reply_error(reply, 400, "len must be a number from 1 to 1024");
        return;
    }
    if (len == 0 || len > PHYS_PEEK_MAX || !phys_valid_range(addr, len)) {
        reply_error(reply, 400, "addr must be a user address and len must be 1 to 1024");
        return;
    }
    if (!app->mem.read(app->mem.ctx, addr, buf, (size_t)len)) {
        reply_error(reply, 409, "address is not readable in the game process");
        return;
    }
    P("{\"addr\":\"0x%llx\",\"len\":%llu,\"hex\":\"", (unsigned long long)addr,
      (unsigned long long)len);
    for (size_t i = 0; i < (size_t)len; ++i)
        P("%02x", buf[i]);
    P("\",\"u32\":[");
    for (size_t i = 0; i + 4u <= (size_t)len; i += 4u)
        P("%s\"%08x\"", i ? "," : "", le32(buf + i));
    P("],\"f32\":[");
    for (size_t i = 0; i + 4u <= (size_t)len; i += 4u) {
        if (i)
            P(",");
        json_float(reply, le32(buf + i));
    }
    P("]}\n");
}

// ---------------------------------------------------------------------------
// POST /preset, POST /muscle, POST /reset, PUT /shutdown
// ---------------------------------------------------------------------------
#endif
static void handle_preset(PhysApp *app, const char *query, PhysHttpReply *reply)
{
    char mode[16];
    PhysApplyStats st;
    bool buff, quiet, force = query_flag(query, "force");

    if (!parse_quiet(query, &quiet, reply))
        return;
    phys_query_get(query, "mode", mode, sizeof(mode));
    if (!strcmp(mode, "buff"))
        buff = true;
    else if (!strcmp(mode, "stock"))
        buff = false;
    else {
        reply_error(reply, 400, "mode must be buff or stock");
        return;
    }
    // Never re-probe over live edits: that would record our own writes as originals.
    if (phys_journal_active(&app->journal, PHYS_JK_CATALOG) == 0 && !ensure_catalog(app, false)) {
        reply_error(reply, 409, app->catalog.error[0] ? app->catalog.error
                                                      : "wardrobe catalog probe failed");
        return;
    }
    bool leftover = !buff && force && app->catalog.primary_buff > 0;
    if (phys_preset_eligible(&app->catalog) == 0 && !leftover) {
        reply_error(reply, 409,
                    "no bodyshapeprimary tag holding the stock Jason preset 0xdbb85268 was found; "
                    "check GET /probe (load a save with Jason first)");
        return;
    }
    phys_preset_apply(&app->catalog, &app->journal, &app->mem, buff, force, &st);
    bool toast = notify(app, quiet, &st, "Body Preset: %s" TOAST_SUFFIX, buff ? "Buff" : "Stock");
    P("{\"mode\":\"%s\",\"preset_mode\":\"%s\",\"eligible\":%u,", mode, phys_app_preset_mode(app),
      phys_preset_eligible(&app->catalog));
    json_stats(reply, &st);
    P(",\"modified_entries\":%u,\"quiet\":%s,\"notified\":%s}\n",
      phys_journal_active(&app->journal, PHYS_JK_ALL), quiet ? "true" : "false",
      toast ? "true" : "false");
}

static void json_targets(PhysHttpReply *reply, const float target[PHYS_MUSCLE_COUNT])
{
    P("{");
    for (unsigned m = 0; m < PHYS_MUSCLE_COUNT; ++m)
        P("%s\"%s\":%.4g", m ? "," : "", phys_muscle_name(m), (double)target[m]);
    P("}");
}

// Toast labels, indexed like PHYS_M_*.
static const char *const kMuscleLabels[PHYS_MUSCLE_COUNT] = {
    "Back", "Belly", "Butt", "Calf", "Chest", "Forearm", "Hip", "Muffin Top", "Neck",
    "Shoulder", "Thigh", "Upper Arm", "Biceps", "Triceps",
};

static void handle_muscle(PhysApp *app, const char *query, PhysHttpReply *reply)
{
    enum { M_SCALE, M_VALUE, M_TIER, M_MUSCLE } mode;
    char buf[40];
    float amount = 0.0f, target[PHYS_MUSCLE_COUNT];
    uint64_t cluster_u = 0;
    int cluster = -1, muscle = -1;
    bool waist = false, stock_tier = false, quiet = false;
    const PhysMuscleTier *tier = NULL;
    PhysApplyStats st;
    PhysMuscleResult r;

    bool has_scale = query_has(query, "scale"), has_value = query_has(query, "value"),
         has_tier = query_has(query, "tier"), has_muscle = query_has(query, "muscle");
    if (has_muscle) {
        if (has_scale || has_tier) {
            reply_error(reply, 400, "muscle= is mutually exclusive with scale= and tier=; "
                                    "pass muscle=<name>&value=<0.0 to 5.0>");
            return;
        }
        if (!has_value) {
            reply_error(reply, 400, "muscle= requires value=, for example "
                                    "/muscle?muscle=chest&value=2.0");
            return;
        }
        mode = M_MUSCLE;
    } else {
        int modes = (int)has_scale + (int)has_value + (int)has_tier;
        if (modes == 0) {
            reply_error(reply, 400,
                        "one of scale=, value=, tier= or muscle=&value= is required, for example "
                        "/muscle?tier=hulk, /muscle?value=2.5, /muscle?scale=1.25 or "
                        "/muscle?muscle=chest&value=2.0");
            return;
        }
        if (modes > 1) {
            reply_error(reply, 400, "scale=, value= and tier= are mutually exclusive; pass one");
            return;
        }
        mode = has_scale ? M_SCALE : (has_value ? M_VALUE : M_TIER);
    }

    if (mode == M_MUSCLE) {
        if (!phys_query_get(query, "muscle", buf, sizeof(buf)) || (muscle = phys_muscle_find(buf)) < 0) {
            reply_error(reply, 400,
                        "muscle must be one of back, belly, butt, calf, chest, forearm, hip, muffin, "
                        "neck, shoulder, thigh, upperarm, biceps, triceps (or its gcmuscle* name)");
            return;
        }
    }
    if (mode == M_TIER) {
        size_t n = 0;
        if (phys_query_get(query, "tier", buf, sizeof(buf)))
            for (; buf[n]; ++n)
                buf[n] = (char)tolower((unsigned char)buf[n]);
        if (n > 0 && !strcmp(buf, "stock"))
            stock_tier = true;
        else if (!(tier = phys_muscle_tier_find(buf))) {
            reply_error(reply, 400, "tier must be stock, athletic, bodybuilder, hulk or max");
            return;
        }
    } else {
        const char *key = mode == M_SCALE ? "scale" : "value";
        if (!phys_query_get(query, key, buf, sizeof(buf)) || !parse_float(buf, &amount) ||
            amount < 0.0f || amount > (mode == M_SCALE ? PHYS_MUSCLE_SCALE_MAX : PHYS_MUSCLE_VALUE_MAX)) {
            reply_error(reply, 400, mode == M_SCALE ? "scale must be a number from 0.0 to 5.0"
                                                    : "value must be a number from 0.0 to 5.0");
            return;
        }
    }
    if (query_has(query, "include_waist")) {
        uint64_t w = 0;
        if (mode != M_VALUE) {
            reply_error(reply, 400, "include_waist only applies to a bulk value=; tiers and "
                                    "muscle= set the waist themselves");
            return;
        }
        if (!query_u64(query, "include_waist", &w) || w > 1) {
            reply_error(reply, 400, "include_waist must be 0 or 1");
            return;
        }
        waist = w == 1;
    }
    if (query_has(query, "cluster")) {
        if (!query_u64(query, "cluster", &cluster_u) || cluster_u >= PHYS_MAX_CLUSTERS) {
            reply_error(reply, 400, "cluster must be a cluster idx from GET /probe/heap");
            return;
        }
        cluster = (int)cluster_u;
    }
    if (!parse_quiet(query, &quiet, reply))
        return;

    if (mode == M_SCALE || stock_tier) {
        // tier=stock is scale=1: every slot gets its exact original bits back.
        r = phys_muscle_apply(&app->heap, &app->journal, &app->mem, stock_tier ? 1.0f : amount,
                              cluster, &st);
    } else if (mode == M_MUSCLE) {
        r = phys_muscle_set_one(&app->heap, &app->journal, &app->mem, (unsigned)muscle, amount,
                                cluster, &st);
    } else {
        if (mode == M_VALUE)
            phys_muscle_value_targets(amount, waist, target);
        else
            memcpy(target, tier->v, sizeof(target));
        r = phys_muscle_set(&app->heap, &app->journal, &app->mem, target, cluster, &st);
    }

    switch (r) {
    case PHYS_MUSCLE_BAD_SCALE:
        reply_error(reply, 400, "muscle values must be between 0.0 and 5.0");
        return;
    case PHYS_MUSCLE_NO_SLOTS:
        reply_error(reply, 409,
                    "no verified muscle float layout yet; GET /probe/heap must first locate a "
                    "gcmuscle* cluster whose floats (0.0 to 1.0) sit at a constant offset");
        return;
    case PHYS_MUSCLE_NEED_CLUSTER:
        reply_error(reply, 409,
                    "the float slot list was truncated; name one cluster with cluster=<idx>");
        return;
    case PHYS_MUSCLE_BAD_CLUSTER:
        reply_error(reply, 400, "that cluster has no verified float slots");
        return;
    case PHYS_MUSCLE_OK:
        break;
    }

    bool toast = false;
    if (phys_journal_active(&app->journal, PHYS_JK_FLOAT) == 0) {
        muscle_state_stock(app);
    } else if (mode == M_SCALE) {
        muscle_state_stock(app); // relative to each slot's original: no single value per muscle
        app->muscle_scale = amount;
        app->muscle_mode = "scale";
        app->active_tier = "custom";
    } else if (mode == M_VALUE) {
        muscle_state_stock(app);
        muscle_state_targets(app, target);
        app->muscle_value = amount;
        app->muscle_mode = "value";
        app->active_tier = "custom";
    } else if (mode == M_MUSCLE) {
        // The other 13 muscles keep whatever they held (and their reported values).
        app->muscle_set[muscle] = true;
        app->muscle_cur[muscle] = amount;
        sync_muscle_to_body(app);
        app->muscle_mode = "muscle";
        app->active_tier = "custom";
    } else if (stock_tier) {
        // tier=stock&cluster=N left other clusters modified: keep their mode.
        app->active_tier = "custom";
    } else {
        muscle_state_stock(app);
        muscle_state_targets(app, target);
        app->muscle_mode = "tier";
        app->active_tier = tier->name;
    }
    if (mode == M_SCALE)
        toast = notify(app, quiet, &st, "Muscle Scale: %.3gx" TOAST_SUFFIX, (double)amount);
    else if (mode == M_VALUE)
        toast = notify(app, quiet, &st, "Muscle Value: %.3gx%s" TOAST_SUFFIX, (double)amount,
                       waist ? " incl. waist" : "");
    else if (mode == M_MUSCLE)
        toast = notify(app, quiet, &st, "%s: %.3g" TOAST_SUFFIX, kMuscleLabels[muscle],
                       (double)amount);
    else
        toast = notify(app, quiet, &st, "Tier: %s" TOAST_SUFFIX, tier ? tier->label : "Stock");

    static const char *const kModeNames[] = {"scale", "value", "tier", "muscle"};
    P("{\"mode\":\"%s\",", kModeNames[mode]);
    if (mode == M_SCALE)
        P("\"scale\":%.4g,", (double)amount);
    else if (mode == M_VALUE)
        P("\"value\":%.4g,\"include_waist\":%s,", (double)amount, waist ? "true" : "false");
    else if (mode == M_MUSCLE)
        P("\"muscle\":\"%s\",\"muscle_name\":\"%s\",\"value\":%.4g,", phys_muscle_short_name((unsigned)muscle),
          phys_muscle_name((unsigned)muscle), (double)amount);
    else
        P("\"tier\":\"%s\",", tier ? tier->name : "stock");
    if (mode == M_VALUE || (mode == M_TIER && !stock_tier)) {
        P("\"targets\":");
        json_targets(reply, target);
        P(",");
    }
    P("\"cluster\":%d,\"active_tier\":\"%s\",\"muscle_mode\":\"%s\",\"muscle_scale\":%.4g,",
      cluster, app->active_tier, app->muscle_mode, (double)app->muscle_scale);
    json_stats(reply, &st);
    P(",\"modified_entries\":%u,\"quiet\":%s,\"notified\":%s}\n",
      phys_journal_active(&app->journal, PHYS_JK_ALL), quiet ? "true" : "false",
      toast ? "true" : "false");
}

// ---------------------------------------------------------------------------
// GET /controls, POST /fat, POST /body
// ---------------------------------------------------------------------------
static void handle_controls(PhysHttpReply *reply)
{
    const PhysBodyControl *ctrls = NULL;
    size_t n = phys_body_controls(&ctrls);
    const PhysFatTier *ftiers = NULL;
    size_t nf = phys_fat_tiers(&ftiers);
    const PhysMuscleTier *mtiers = NULL;
    size_t nm = phys_muscle_tiers(&mtiers);

    P("{\"count\":%zu,\"controls\":[", n);
    for (size_t i = 0; i < n; ++i) {
        P("%s{\"idx\":%zu,\"key\":\"%s\",\"label\":\"%s\",\"group\":\"%s\","
          "\"group_label\":\"%s\",\"cat\":\"%s\",\"signed\":%s}",
          i ? "," : "", i, ctrls[i].key, ctrls[i].label,
          phys_body_group_name(ctrls[i].group), phys_body_group_label(ctrls[i].group),
          phys_body_cat_name(ctrls[i].cat), ctrls[i].less_hash ? "true" : "false");
    }
    P("],\"fat_tiers\":[\"stock\"");
    for (size_t i = 0; i < nf; ++i)
        P(",\"%s\"", ftiers[i].name);
    P("],\"muscle_tiers\":[\"stock\"");
    for (size_t i = 0; i < nm; ++i)
        P(",\"%s\"", mtiers[i].name);
    P("]}\n");
}

static bool reply_muscle_err(PhysHttpReply *reply, PhysMuscleResult r)
{
    switch (r) {
    case PHYS_MUSCLE_OK:
        return false;
    case PHYS_MUSCLE_BAD_SCALE:
        reply_error(reply, 400, "body control value is out of range");
        return true;
    case PHYS_MUSCLE_NO_SLOTS:
        reply_error(reply, 409,
                    "no verified body float layout yet; GET /probe/heap must first locate a "
                    "body-control cluster whose floats (0.0 to 1.0) sit at a constant offset");
        return true;
    case PHYS_MUSCLE_NEED_CLUSTER:
        reply_error(reply, 409,
                    "the float slot list was truncated; name one cluster with cluster=<idx>");
        return true;
    case PHYS_MUSCLE_BAD_CLUSTER:
        reply_error(reply, 400, "that cluster has no verified float slots");
        return true;
    }
    return true;
}

static void handle_fat(PhysApp *app, const char *query, PhysHttpReply *reply)
{
    enum { F_TIER, F_VALUE } mode;
    char buf[40];
    float amount = 0.0f, target[PHYS_BODY_COUNT];
    uint64_t cluster_u = 0;
    int cluster = -1;
    bool stock_tier = false, quiet = false;
    const PhysFatTier *tier = NULL;
    PhysApplyStats st;
    PhysMuscleResult r;

    bool has_tier = query_has(query, "tier"), has_value = query_has(query, "value");
    if ((int)has_tier + (int)has_value != 1) {
        reply_error(reply, 400,
                    "pass exactly one of tier= or value=, for example "
                    "/fat?tier=heavy, /fat?tier=stock or /fat?value=1.5");
        return;
    }
    mode = has_tier ? F_TIER : F_VALUE;

    if (mode == F_TIER) {
        size_t n = 0;
        if (phys_query_get(query, "tier", buf, sizeof(buf)))
            for (; buf[n]; ++n)
                buf[n] = (char)tolower((unsigned char)buf[n]);
        if (n > 0 && !strcmp(buf, "stock"))
            stock_tier = true;
        else if (!(tier = phys_fat_tier_find(buf))) {
            reply_error(reply, 400,
                        "tier must be stock, lean, soft, chubby, heavy, plus or ultra");
            return;
        }
    } else {
        if (!phys_query_get(query, "value", buf, sizeof(buf)) || !parse_float(buf, &amount) ||
            amount < PHYS_BODY_VALUE_MIN || amount > PHYS_BODY_VALUE_MAX) {
            reply_error(reply, 400, "value must be a number from -5.0 to 5.0");
            return;
        }
    }
    if (query_has(query, "cluster")) {
        if (!query_u64(query, "cluster", &cluster_u) || cluster_u >= PHYS_MAX_CLUSTERS) {
            reply_error(reply, 400, "cluster must be a cluster idx from GET /probe/heap");
            return;
        }
        cluster = (int)cluster_u;
    }
    if (!parse_quiet(query, &quiet, reply))
        return;

    uint64_t mask = 0;
    if (stock_tier) {
        r = phys_body_restore_cat(&app->heap, &app->journal, &app->mem,
                                  (1u << PHYS_BCAT_FAT) | (1u << PHYS_BCAT_SHAPE),
                                  cluster, &st);
    } else if (mode == F_TIER) {
        mask = tier->mask;
        memcpy(target, tier->v, sizeof(target));
        r = phys_body_set_mask(&app->heap, &app->journal, &app->mem, target, mask, cluster, &st);
    } else {
        mask = phys_fat_control_mask();
        phys_fat_value_targets(amount, target);
        r = phys_body_set_mask(&app->heap, &app->journal, &app->mem, target, mask, cluster, &st);
    }
    if (reply_muscle_err(reply, r))
        return;

    bool toast = false;
    if (phys_journal_active(&app->journal, PHYS_JK_BODY) == 0) {
        body_state_stock(app);
    } else if (stock_tier) {
        app->fat_tier = "custom";
    } else if (mode == F_TIER) {
        body_state_targets(app, target, mask);
        app->fat_mode = "tier";
        app->fat_tier = tier->name;
    } else {
        body_state_targets(app, target, mask);
        app->fat_mode = "value";
        app->fat_tier = "custom";
    }

    if (mode == F_VALUE)
        toast = notify(app, quiet, &st, "Fat Value: %.3g" TOAST_SUFFIX, (double)amount);
    else
        toast = notify(app, quiet, &st, "Fat Tier: %s" TOAST_SUFFIX, tier ? tier->label : "Stock");

    P("{\"mode\":\"%s\",", mode == F_TIER ? "tier" : "value");
    if (mode == F_TIER)
        P("\"tier\":\"%s\",", tier ? tier->name : "stock");
    else
        P("\"value\":%.4g,", (double)amount);
    P("\"cluster\":%d,\"fat_tier\":\"%s\",\"fat_mode\":\"%s\",",
      cluster, app->fat_tier, app->fat_mode);
    json_stats(reply, &st);
    P(",\"body_float_modified\":%u,\"modified_entries\":%u,\"quiet\":%s,\"notified\":%s}\n",
      phys_journal_active(&app->journal, PHYS_JK_BODY),
      phys_journal_active(&app->journal, PHYS_JK_ALL), quiet ? "true" : "false",
      toast ? "true" : "false");
}

static void handle_body(PhysApp *app, const char *query, PhysHttpReply *reply)
{
    char buf[48];
    float amount = 0.0f;
    uint64_t cluster_u = 0;
    int cluster = -1, ctrl = -1;
    bool quiet = false;
    PhysApplyStats st;
    PhysMuscleResult r;

    if (!phys_query_get(query, "control", buf, sizeof(buf)) || (ctrl = phys_body_find(buf)) < 0) {
        reply_error(reply, 400,
                    "control must be a valid body control key from GET /controls "
                    "(for example belly_fat, hip_width, breast_size, chest_muscle)");
        return;
    }
    const PhysBodyControl *bc = phys_body_control((unsigned)ctrl);
    float lo = bc->less_hash != 0u ? PHYS_BODY_VALUE_MIN : PHYS_MUSCLE_VALUE_MIN;
    if (!phys_query_get(query, "value", buf, sizeof(buf)) || !parse_float(buf, &amount) ||
        amount < lo || amount > PHYS_BODY_VALUE_MAX) {
        reply_error(reply, 400,
                    bc->less_hash != 0u ? "value must be a number from -5.0 to 5.0"
                                        : "value must be a number from 0.0 to 5.0 for this control");
        return;
    }
    if (query_has(query, "cluster")) {
        if (!query_u64(query, "cluster", &cluster_u) || cluster_u >= PHYS_MAX_CLUSTERS) {
            reply_error(reply, 400, "cluster must be a cluster idx from GET /probe/heap");
            return;
        }
        cluster = (int)cluster_u;
    }
    if (!parse_quiet(query, &quiet, reply))
        return;

    r = phys_body_set_one(&app->heap, &app->journal, &app->mem, (unsigned)ctrl, amount,
                          cluster, &st);
    if (reply_muscle_err(reply, r))
        return;

    if (!st.targeted) {
        reply_error(reply, 409, "no verified slots for this control");
        return;
    }
    if (bc->cat == PHYS_BCAT_MUSCLE) {
        if (phys_journal_active(&app->journal, PHYS_JK_FLOAT) == 0) {
            muscle_state_stock(app);
        } else {
            app->muscle_set[bc->muscle] = true;
            app->muscle_cur[bc->muscle] = amount;
            sync_muscle_to_body(app);
            app->muscle_mode = "muscle";
            app->active_tier = "custom";
        }
    } else {
        if (phys_journal_active(&app->journal, PHYS_JK_BODY) == 0) {
            body_state_stock(app);
        } else {
            app->body_set[ctrl] = true;
            app->body_cur[ctrl] = amount;
            app->fat_mode = "body";
            app->fat_tier = "custom";
        }
    }

    bool toast = notify(app, quiet, &st, "%s: %.3g" TOAST_SUFFIX, bc->label, (double)amount);
    P("{\"control\":\"%s\",\"label\":\"%s\",\"group\":\"%s\",\"cat\":\"%s\",\"value\":%.4g,"
      "\"cluster\":%d,\"active_tier\":\"%s\",\"fat_tier\":\"%s\",",
      bc->key, bc->label, phys_body_group_name(bc->group), phys_body_cat_name(bc->cat),
      (double)amount, cluster, app->active_tier, app->fat_tier);
    json_stats(reply, &st);
    P(",\"muscle_float_modified\":%u,\"body_float_modified\":%u,\"modified_entries\":%u,"
      "\"quiet\":%s,\"notified\":%s}\n",
      phys_journal_active(&app->journal, PHYS_JK_FLOAT),
      phys_journal_active(&app->journal, PHYS_JK_BODY),
      phys_journal_active(&app->journal, PHYS_JK_ALL),
      quiet ? "true" : "false", toast ? "true" : "false");
}

static void restore_all(PhysApp *app, PhysApplyStats *st)
{
    memset(st, 0, sizeof(*st));
    if (app->attached)
        phys_journal_restore(&app->journal, &app->mem, PHYS_JK_ALL, st);
    if (phys_journal_active(&app->journal, PHYS_JK_FLOAT) == 0)
        muscle_state_stock(app);
    if (phys_journal_active(&app->journal, PHYS_JK_BODY) == 0)
        body_state_stock(app);
    if (app->catalog.scanned)
        phys_catalog_refresh(&app->mem, &app->catalog, 0, app->catalog.match_count);
}

static void handle_reset(PhysApp *app, const char *query, PhysHttpReply *reply, bool shutdown)
{
    PhysApplyStats st;
    bool toast = false, quiet = false;
    if (!shutdown && !parse_quiet(query, &quiet, reply))
        return;
    restore_all(app, &st);
    if (shutdown)
        app->shutdown_requested = true; // the daemon announces its own exit
    else
        toast = notify(app, quiet, &st, "Reset to Stock" TOAST_SUFFIX);
    P("{\"%s\":true,\"restored\":%u,", shutdown ? "shutdown" : "reset", st.written);
    json_stats(reply, &st);
    P(",\"modified_entries\":%u,\"quiet\":%s,\"notified\":%s,\"preset_mode\":\"%s\","
      "\"active_tier\":\"%s\",\"fat_tier\":\"%s\",\"muscle_scale\":%.4g}\n",
      phys_journal_active(&app->journal, PHYS_JK_ALL), quiet ? "true" : "false", toast ? "true" : "false",
      phys_app_preset_mode(app), app->active_tier, app->fat_tier, (double)app->muscle_scale);
}

// ---------------------------------------------------------------------------
// Router
// ---------------------------------------------------------------------------
typedef enum {
    ROUTE_STATUS, ROUTE_CONTROLS, ROUTE_PRESET, ROUTE_MUSCLE, ROUTE_FAT, ROUTE_BODY, ROUTE_RESET,
#ifdef PHYS_TEST_DIAGNOSTICS
    ROUTE_PROBE, ROUTE_HEAP, ROUTE_PEEK, ROUTE_LOG, ROUTE_SHUTDOWN
#endif
} RouteId;

static const struct {
    const char *path;
    const char *method;
    RouteId id;
    bool needs_game;
} kRoutes[] = {
    {"/status",     "GET",  ROUTE_STATUS,   false},
    {"/controls",   "GET",  ROUTE_CONTROLS, false},
#ifdef PHYS_TEST_DIAGNOSTICS
    {"/probe",      "GET",  ROUTE_PROBE,    true},
    {"/probe/heap", "GET",  ROUTE_HEAP,     true},
    {"/peek",       "GET",  ROUTE_PEEK,     true},
    {"/log",        "GET",  ROUTE_LOG,      false},
#endif
    {"/preset",     "POST", ROUTE_PRESET,   true},
    {"/muscle",     "POST", ROUTE_MUSCLE,   true},
    {"/fat",        "POST", ROUTE_FAT,      true},
    {"/body",       "POST", ROUTE_BODY,     true},
    {"/reset",      "POST", ROUTE_RESET,    false},
#ifdef PHYS_TEST_DIAGNOSTICS
    {"/shutdown",   "PUT",  ROUTE_SHUTDOWN, false},
#endif
};

void phys_app_handle(void *ctx, const char *method, const char *path, const char *query,
                     PhysHttpReply *reply)
{
    PhysApp *app = (PhysApp *)ctx;
    if (!query)
        query = "";

    for (size_t i = 0; i < sizeof(kRoutes) / sizeof(kRoutes[0]); ++i) {
        if (strcmp(path, kRoutes[i].path))
            continue;
        if (strcmp(method, kRoutes[i].method)) {
            reply->status = 405;
            P("{\"error\":\"use %s %s\"}\n", kRoutes[i].method, kRoutes[i].path);
            return;
        }
        if (kRoutes[i].needs_game && (!app->attached || !app->mem.read || !app->mem.write)) {
            reply_error(reply, 503, "GTA VI (PPSA38500 01.002.001) is not running or not attached");
            return;
        }
        switch (kRoutes[i].id) {
        case ROUTE_STATUS:   handle_status(app, reply);           break;
        case ROUTE_CONTROLS: handle_controls(reply);              break;
#ifdef PHYS_TEST_DIAGNOSTICS
        case ROUTE_PROBE:    handle_probe(app, query, reply);     break;
        case ROUTE_HEAP:     handle_heap(app, query, reply);      break;
        case ROUTE_PEEK:     handle_peek(app, query, reply);      break;
#endif
        case ROUTE_PRESET:   handle_preset(app, query, reply);    break;
        case ROUTE_MUSCLE:   handle_muscle(app, query, reply);    break;
        case ROUTE_FAT:      handle_fat(app, query, reply);       break;
        case ROUTE_BODY:     handle_body(app, query, reply);      break;
        case ROUTE_RESET:    handle_reset(app, query, reply, false); break;
#ifdef PHYS_TEST_DIAGNOSTICS
        case ROUTE_SHUTDOWN: handle_reset(app, query, reply, true);  break;
        case ROUTE_LOG:
            reply->content_type = "text/plain";
            if (app->log_ring && app->log_len > 0) {
                size_t n = app->log_len < reply->cap - 1u ? app->log_len : reply->cap - 1u;
                memcpy(reply->body, app->log_ring, n);
                reply->body[n] = '\0';
                reply->len = n;
            } else {
                P("(empty)\n");
            }
            break;
#endif
        }
        return;
    }
    reply->status = 404;
#ifdef PHYS_TEST_DIAGNOSTICS
    P("{\"error\":\"not found\",\"routes\":[\"GET /status\",\"GET /controls\",\"GET /probe\","
      "\"GET /probe/heap\",\"GET /peek?addr=&len=\",\"GET /log\",\"POST /preset?mode=buff|stock\","
      "\"POST /muscle?scale=|value=|tier=|muscle=&value=\",\"POST /fat?tier=|value=\","
      "\"POST /body?control=&value=\",\"POST /reset\",\"PUT /shutdown\"]}\n");
#else
    P("{\"error\":\"not found\"}\n");
#endif
}
