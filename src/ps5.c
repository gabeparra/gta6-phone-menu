#include "addons.h"
#include "cave_ipc.h"
#include "gta6_offsets.h"
#include "http_server.h"
#include "phone_app.h"
#include "player_stats.h"
#include "ps5_injector.h"
#include "vanilla_cheats.h"
#include "vehicles.h"

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <netinet/in.h>
#include <ps5/kernel.h>
#include <ps5/klog.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define DATA_DIR  "/data/gta6-phone-menu"
#define LOG_PATH  DATA_DIR "/payload.log"
#define LOCK_PORT 47997
#define PROC_NAME "gta6-phone.elf"

typedef struct {
    char reserved[45];
    char message[3075];
} Notice;

int sceKernelSendNotificationRequest(int, Notice *, size_t, int);

typedef enum {
    SPAWN_IDLE = 0,
    SPAWN_WAIT_REQ,
    SPAWN_CHECK_A,
    SPAWN_WAIT_A,
    SPAWN_WAIT_B,
    SPAWN_WAIT_EXEC,
    SPAWN_WAIT_RELEASE
} SpawnPhase;

typedef struct {
    SpawnPhase phase;
    uint16_t vehicle_id;
    uint64_t hash;
    const char *name;
    bool is_aircraft;
    uint64_t start_us;
    uint32_t rpc_seq;
    // Post-spawn ground settle (drops newly spawned vehicles cleanly onto wheels):
    bool settle_active;
    bool settle_in_veh;
    bool settle_is_aircraft;
    uint32_t settle_handle;
    uint64_t settle_start_us;
    uint64_t settle_seen_us;
    float settle_ped_z;
    const char *settle_name;
} DirectSpawnState;

// One Max Muscle & Stamina request, from the phone row or POST /stats/max. The memory layers are
// written at once; the active ped's attributes then need one engine call per frame.
#define MAX_STATS_RPC_TIMEOUT_US UINT64_C(8000000) // outlasts a vehicle spawn holding the RPC slot

typedef struct {
    bool active;
    PlayerRankSeq rank;
    PlayerMaxStatsResult res;
} MaxStatsJob;

enum { RPC_QUEUE_CAP = 12 };

typedef struct {
    CaveRpcBlock items[RPC_QUEUE_CAP];
    uint32_t head;
    uint32_t tail;
} RpcQueue;

static uint32_t rpc_free(const RpcQueue *q)
{
    return (q->head + RPC_QUEUE_CAP - q->tail - 1u) % RPC_QUEUE_CAP;
}

static bool rpc_push(RpcQueue *q, uint64_t rva,
                     uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3,
                     uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7)
{
    uint32_t next = (q->tail + 1u) % RPC_QUEUE_CAP;
    if (next == q->head || rva == 0u || rva >= GTA6_IMAGE_SIZE)
        return false;
    CaveRpcBlock *b = &q->items[q->tail];
    memset(b, 0, sizeof(*b));
    b->rva = rva;
    b->args[0] = a0; b->args[1] = a1; b->args[2] = a2; b->args[3] = a3;
    b->args[4] = a4; b->args[5] = a5; b->args[6] = a6; b->args[7] = a7;
    q->tail = next;
    return true;
}

static bool rpc_pop(RpcQueue *q, const PhoneShared *shared, CaveRpcBlock *out)
{
    while (q->head != q->tail) {
        const CaveRpcBlock *item = &q->items[q->head];
        q->head = (q->head + 1u) % RPC_QUEUE_CAP;
        // A spawn can hold the queue for seconds. Discard work for a character
        // or vehicle the player has left in the meantime.
        if (item->rva == GTA6_RVA_SET_ENTITY_FLAG) {
            bool vehicle = item->args[1] == GTA6_ENT_FLAG_VEH_GOD;
            if (vehicle ? !shared->veh_valid || item->args[0] != shared->veh_ptr
                        : item->args[0] != shared->ped_ptr)
                continue;
        }
        if (item->rva == GTA6_RVA_HEALTH_RESTORE && item->args[0] != shared->ped_handle)
            continue;
        *out = *item;
        return true;
    }
    return false;
}

typedef struct {
    PhoneApp app;
    VanillaCheatSeq seq;
    DirectSpawnState spawn;
    RpcQueue rpc_q;
    MaxStatsJob max_stats;
    AddonState addons;

    uint32_t direct_toggles_mask;
    uint64_t god_ped_ptr;
    bool god_applied;
    uint64_t last_god_heal_us;
    uint64_t nofall_ped_ptr;
    bool nofall_applied;
    uint64_t last_nofall_us;
    uint64_t vgod_veh_ptr;
    bool vgod_applied;
    uint64_t last_vgod_us;
    uint64_t last_vgod_repair_us;
    int frozen_hour;
    int frozen_min;
    uint64_t last_freeze_us;
    uint64_t repair_vehicle;

    // Built-in direct XO-safe timecycle color filter (yields if VI-Patch or game holds slot)
    int direct_cf_preset;
    int direct_cf_strength;
    int32_t direct_cf_idx[DIRECT_CF_COUNT];
    bool direct_cf_applying;
    int32_t direct_cf_applied_idx;
    uint64_t last_cf_tick_us;

    uint64_t last_fly_poll_us;
    uint64_t last_phys_poll_us;
    uint64_t last_patch_poll_us;
    unsigned fly_misses;
    unsigned phys_misses;

    uint64_t ui_block_addr;
    uint64_t phone_obj;
    uint64_t phone_movie;
    uint32_t phone_gen;
    uint32_t render_seq;
    uint32_t last_root_ok;
    uint32_t last_created;
    uint32_t last_render_count;
    int32_t last_child0_children;
    int32_t home_child0_count;
    int last_native_selected;
    int home_child_idx;
    float hijack_box[4];
    uint16_t pending_http_cheat_id;
    uint16_t pending_http_vehicle_id;
    uint16_t completed_cheat_id;
    uint16_t completed_vehicle_id;
    bool save_guard_enabled;
    bool cheat_unlock_enabled;
    CheatUnlockCache unlock_cache;
    uint32_t save_guard_clears;
    uint32_t save_guard_div;
    uint64_t save_guard_burst_until_us;
    uint64_t last_acq_calls;
    uint64_t hook_calls;
    bool attached;
    bool in_gameplay;
    bool ui_force_push;
    Ps5GameSession *sess;
} PhoneRuntime;

static FILE *g_log_fp = NULL;
static volatile sig_atomic_t g_stop = 0;
static char g_log_buf[3584];
static size_t g_log_len = 0;

static void handle_stop(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void plog(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    size_t len = (size_t)n < sizeof(buf) - 1 ? (size_t)n : sizeof(buf) - 1;

    if (g_log_len + len + 1 >= sizeof(g_log_buf)) {
        size_t keep = sizeof(g_log_buf) / 2;
        if (keep < g_log_len) {
            memmove(g_log_buf, g_log_buf + (g_log_len - keep), keep);
            g_log_len = keep;
        } else {
            g_log_len = 0;
        }
    }
    memcpy(g_log_buf + g_log_len, buf, len);
    g_log_len += len;
    g_log_buf[g_log_len++] = '\n';
    g_log_buf[g_log_len] = '\0';

    if (g_log_fp) {
        fprintf(g_log_fp, "%s\n", buf);
        fflush(g_log_fp);
    }
    klog_printf("[gta6-phone-menu] %s\n", buf);
    printf("[gta6-phone-menu] %s\n", buf);
    fflush(stdout);
}

static void announce(const char *fmt, ...)
{
    Notice notice;
    memset(&notice, 0, sizeof(notice));
    char body[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    snprintf(notice.message, sizeof(notice.message), "GTA VI Phone Menu | %s", body);
    plog("NOTIFY: %s", body);
    sceKernelSendNotificationRequest(0, &notice, sizeof(notice), 0);
}

static int acquire_instance_lock(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(LOCK_PORT);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void sleep_ms(unsigned ms)
{
    struct timespec ts = { (time_t)(ms / 1000u), (long)((ms % 1000u) * 1000000u) };
    while (nanosleep(&ts, &ts) < 0 && errno == EINTR && !g_stop)
        ;
}

static uint64_t monotonic_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000) + (uint64_t)ts.tv_nsec / UINT64_C(1000);
}

static size_t http_status(void *ctx, char *out, size_t cap)
{
    const PhoneRuntime *rt = (const PhoneRuntime *)ctx;
    if (!rt)
        return (size_t)snprintf(out, cap, "{\"attached\":false}\n");
    return (size_t)snprintf(out, cap,
        "{\"mod\":\"gta6-phone-menu\",\"version\":\"0.2\",\"attached\":%s,\"in_gameplay\":%s,"
        "\"phone_open\":%s,\"app_open\":%s,\"page\":%d,\"page_title\":\"%s\","
        "\"vehicle_count\":%d,\"vehicle_categories\":%d,"
        "\"direct_toggles\":%" PRIu32 ",\"direct_cf\":%d,"
        "\"save_guard_enabled\":%s,\"save_guard_clears\":%" PRIu32 ","
        "\"cheat_unlock_enabled\":%s,\"cheat_unlock_count\":%" PRIu32 ","
        "\"addons\":{\"flying_cars\":%s,\"flying_enabled\":%s,"
        "\"physique\":%s,\"physique_fat_tier\":\"%s\",\"physique_muscle_tier\":\"%s\","
        "\"physique_modified\":%" PRIu32 ",\"vipatch\":%s,\"vipatch_owntog\":%s,"
        "\"vipatch_mask\":\"0x%08" PRIx32 "\",\"vipatch_active_mask\":\"0x%08" PRIx32 "\","
        "\"ps5_patches\":%s,\"ps5_patches_mask\":\"0x%03" PRIx32 "\","
        "\"ps5_patches_vipatch_owned\":\"0x%03" PRIx32 "\",\"fps_counter\":%s},"
        "\"hook_calls\":%" PRIu64 "}\n",
        rt->attached ? "true" : "false",
        rt->in_gameplay ? "true" : "false",
        rt->app.phone_open ? "true" : "false",
        rt->app.app_open ? "true" : "false",
        (int)phone_app_current_page(&rt->app),
        phone_app_page_title(phone_app_current_page(&rt->app), phone_app_current_param(&rt->app)),
        vehicle_count(), vehicle_cat_count(),
        rt->direct_toggles_mask,
        rt->direct_cf_preset,
        rt->save_guard_enabled ? "true" : "false",
        rt->save_guard_clears,
        rt->cheat_unlock_enabled ? "true" : "false",
        rt->cheat_unlock_enabled ? rt->unlock_cache.entry_count : 0u,
        rt->addons.fly.detected ? "true" : "false",
        rt->addons.fly.enabled ? "true" : "false",
        rt->addons.phys.detected ? "true" : "false",
        rt->addons.phys.fat_tier,
        rt->addons.phys.muscle_tier,
        rt->addons.phys.modified_entries,
        rt->addons.vip.detected ? "true" : "false",
        rt->addons.vip.has_owntog ? "true" : "false",
        rt->addons.vip.installed_mask,
        rt->addons.vip.active_mask,
        rt->addons.ps5p.detected ? "true" : "false",
        rt->addons.ps5p.installed_mask,
        rt->addons.ps5p.vipatch_owned,
        rt->addons.ps5p.fps_counter_visible ? "true" : "false",
        rt->hook_calls);
}

static size_t http_phone(void *ctx, char *out, size_t cap)
{
    const PhoneRuntime *rt = (const PhoneRuntime *)ctx;
    if (!rt)
        return (size_t)snprintf(out, cap, "{\"phone_open\":false}\n");
    return (size_t)snprintf(out, cap,
        "{\"phone_open\":%s,\"on_home_screen\":%s,\"app_open\":%s,\"icon_focused\":%s,"
        "\"depth\":%d,\"page\":%d,\"param\":%d,\"selected_row\":%d,\"scroll_top\":%d,"
        "\"native_selected_app\":%d,\"font_id\":%d,"
        "\"busy_cheat_id\":%u,\"busy_vehicle_id\":%u,\"stats_busy\":%s,"
        "\"ui_block\":\"0x%" PRIx64 "\",\"phone_obj\":\"0x%" PRIx64 "\","
        "\"root_ok\":%" PRIu32 ",\"created_count\":%" PRIu32 ",\"render_count\":%" PRIu32 ","
        "\"child0_children\":%" PRId32 ",\"acq_calls\":%" PRIu64 "}\n",
        rt->app.phone_open ? "true" : "false",
        rt->app.on_home_screen ? "true" : "false",
        rt->app.app_open ? "true" : "false",
        rt->app.icon_focused ? "true" : "false",
        rt->app.depth,
        (int)phone_app_current_page(&rt->app),
        phone_app_current_param(&rt->app),
        phone_app_selected_row(&rt->app),
        phone_app_scroll_top(&rt->app),
        rt->last_native_selected,
        rt->app.font_id,
        (unsigned)rt->seq.active_id,
        (unsigned)(rt->spawn.phase != SPAWN_IDLE ? rt->spawn.vehicle_id : 0u),
        rt->max_stats.active ? "true" : "false",
        rt->ui_block_addr,
        rt->phone_obj,
        rt->last_root_ok,
        rt->last_created,
        rt->last_render_count,
        rt->last_child0_children,
        rt->last_acq_calls);
}

static size_t http_ui_dump(void *ctx, char *out, size_t cap)
{
    const PhoneRuntime *rt = (const PhoneRuntime *)ctx;
    if (!rt || !rt->sess)
        return (size_t)snprintf(out, cap, "(not attached)\n");
    return ps5_injector_dump_ui_movies(rt->sess, out, cap);
}

static void max_stats_finish(PhoneRuntime *rt, const char *rpc_error)
{
    PlayerMaxStatsResult *res = &rt->max_stats.res;
    bool saved_layers_ok = res->ok;
    rt->max_stats.active = false;
    rt->ui_force_push = true;
    res->ped_rpc_ok = rt->max_stats.rank.idx;
    if (rpc_error) {
        res->ok = false;
        if (!res->error[0])
            snprintf(res->error, sizeof(res->error), "%s", rpc_error);
    } else if (res->ok && rt->sess) {
        // The calls took a few frames: look again, in case a game script put old values back.
        ps5_injector_read_player_stats(rt->sess, &res->after);
        if (!player_stats_is_maxed(&res->after)) {
            res->ok = false;
            snprintf(res->error, sizeof(res->error), "the game changed the values back");
        }
    }
    plog("Max stats: ok=%d physique=%" PRIu32 "/2 stats=%" PRIu32 "/18 pchar=%" PRIu32 "/2 ped=%" PRIu32 "/%d %s",
         res->ok ? 1 : 0, res->physique_written, res->stats_written, res->pchar_written,
         res->ped_rpc_ok, PLAYER_MAX_ATTR_COUNT, res->error);
    if (res->ok) {
        rt->completed_cheat_id = PHONE_FEEDBACK_ID_MAX_STATS;
        rt->ui_force_push = true;
        announce("Max Muscle & Stamina applied (Jason & Lucia) - save to keep");
    } else if (saved_layers_ok && rpc_error) {
        announce("Max Muscle & Stamina set, but not refreshed live: %s", res->error);
    } else {
        bool partial = res->physique_written || res->stats_written || res->pchar_written;
        announce("Max Muscle & Stamina %s: %s", partial ? "incomplete" : "failed", res->error);
    }
}

static void max_stats_start(PhoneRuntime *rt)
{
    MaxStatsJob *job = &rt->max_stats;
    if (job->active)
        return;
    memset(job, 0, sizeof(*job));
    if (!rt->sess || !rt->attached) {
        max_stats_finish(rt, "not attached to GTA VI");
    } else if (!rt->in_gameplay) {
        max_stats_finish(rt, "not in gameplay");
    } else if (!ps5_injector_apply_max_stats(rt->sess, &job->res)) {
        // Never call into the engine when its memory did not look the way we expect.
        max_stats_finish(rt, "apply failed");
    } else {
        player_rank_seq_start(&job->rank, monotonic_us(), MAX_STATS_RPC_TIMEOUT_US);
        job->active = true;
    }
}

// Runs every loop, not just on new game frames, so a suspended game cannot leave the job open.
static void max_stats_poll(PhoneRuntime *rt)
{
    MaxStatsJob *job = &rt->max_stats;
    if (!job->active)
        return;
    player_rank_seq_tick(&job->rank, monotonic_us());
    if (job->rank.phase == RANK_SEQ_DONE)
        max_stats_finish(rt, NULL);
    else if (job->rank.phase == RANK_SEQ_REFUSED)
        max_stats_finish(rt, "active character has no attributes");
    else if (job->rank.phase == RANK_SEQ_TIMEOUT)
        max_stats_finish(rt, "timed out waiting for gameplay");
}

static size_t http_stats(void *ctx, char *out, size_t cap)
{
    const PhoneRuntime *rt = (const PhoneRuntime *)ctx;
    PlayerStatsSnapshot snap;
    if (!rt || !rt->attached || !ps5_injector_read_player_stats(rt->sess, &snap))
        return (size_t)snprintf(out, cap, "{\"error\":\"not attached to GTA VI\"}\n");
    size_t n = player_stats_snapshot_json(&snap, out, cap);
    return n ? n : (size_t)snprintf(out, cap, "{\"error\":\"response too large\"}\n");
}

static size_t http_max_stats(void *ctx, bool start, char *out, size_t cap)
{
    PhoneRuntime *rt = (PhoneRuntime *)ctx;
    if (start && (rt->spawn.phase != SPAWN_IDLE || rt->seq.phase != VSEQ_IDLE ||
                  rt->pending_http_cheat_id || rt->pending_http_vehicle_id))
        return (size_t)snprintf(out, cap, "{\"ok\":false,\"error\":\"phone busy\"}\n");
    if (start)
        max_stats_start(rt); // joins a run the phone already started
    if (rt->max_stats.active)
        return 0u;
    size_t n = player_stats_result_json(&rt->max_stats.res, out, cap);
    return n ? n : (size_t)snprintf(out, cap, "{\"ok\":%s,\"error\":\"response too large\"}\n",
                                    rt->max_stats.res.ok ? "true" : "false");
}

static bool http_cmd(void *ctx, const char *cmd, int val)
{
    PhoneRuntime *rt = (PhoneRuntime *)ctx;
    if (!rt || !cmd)
        return false;
    if (!strcmp(cmd, "open")) {
        if (val && (!rt->attached || !rt->app.phone_open || !rt->app.on_home_screen))
            return false;
        phone_app_set_open(&rt->app, val != 0);
        rt->ui_force_push = true;
        return true;
    }
    if (!strcmp(cmd, "font")) {
        phone_app_set_font(&rt->app, val);
        rt->ui_force_push = true;
        return true;
    }
    if (!rt->attached || !rt->in_gameplay)
        return false;
    if (!strcmp(cmd, "cheat") || !strcmp(cmd, "vehicle")) {
        if (rt->seq.phase != VSEQ_IDLE || rt->spawn.phase != SPAWN_IDLE || rt->max_stats.active ||
            rt->pending_http_cheat_id || rt->pending_http_vehicle_id)
            return false;
        if (!strcmp(cmd, "cheat")) {
            const VanillaCheat *c = vanilla_cheat_by_id((uint16_t)val);
            if (!c || (c->kind == VCHEAT_PAD_SEQUENCE && !rt->phone_obj))
                return false;
            rt->pending_http_cheat_id = c->id;
        } else {
            if (val < 1 || val > vehicle_count()) return false;
            rt->pending_http_vehicle_id = (uint16_t)val;
        }
        return true;
    }
    if (!strcmp(cmd, "saveguard")) {
        rt->save_guard_enabled = (val != 0);
        rt->save_guard_burst_until_us = 0;
        rt->ui_force_push = true;
        return true;
    }
    if (!strcmp(cmd, "cheatunlock")) {
        char msg[128];
        bool ok = ps5_injector_set_cheat_unlock(rt->sess, &rt->unlock_cache, val != 0, msg, sizeof(msg));
        rt->cheat_unlock_enabled = rt->unlock_cache.active;
        rt->ui_force_push = true;
        plog("%s", msg);
        return ok;
    }
    return false;
}

static bool poll_flying_cars_addon(PhoneRuntime *rt)
{
    char body[1024];
    bool was = rt->addons.fly.detected;
    if (phone_http_loopback_req(FLYING_CARS_HTTP_PORT, "GET", "/status", 35, body, sizeof(body))) {
        FlyingCarsAddon next;
        if (addons_parse_flying_cars_json(body, &next)) {
            addons_poll_expired(&rt->fly_misses, true);
            if (memcmp(&next, &rt->addons.fly, sizeof(next)) != 0 && rt->app.app_open)
                rt->ui_force_push = true;
            if (next.enabled != rt->addons.fly.enabled)
                rt->ui_force_push = true;
            rt->addons.fly = next;
            if (!was) {
                plog("Optional Add-On DETECTED: Flying Cars (127.0.0.1:%d, enabled=%s)",
                     FLYING_CARS_HTTP_PORT, next.enabled ? "true" : "false");
                rt->ui_force_push = true;
            }
            return true;
        }
    }
    if (was && addons_poll_expired(&rt->fly_misses, false)) {
        plog("Optional Add-On OFFLINE: Flying Cars (127.0.0.1:%d)", FLYING_CARS_HTTP_PORT);
        memset(&rt->addons.fly, 0, sizeof(rt->addons.fly));
        rt->addons.fly.lift = 1.0f;
        rt->addons.fly.thrust = 1.0f;
        rt->addons.fly.drag = 1.0f;
        rt->ui_force_push = true;
    }
    return false;
}

static bool send_flying_cars_put(PhoneRuntime *rt, const char *path)
{
    char body[1024];
    FlyingCarsAddon next;
    rt->ui_force_push = true;
    if (!phone_http_loopback_req(FLYING_CARS_HTTP_PORT, "PUT", path, 50, body, sizeof(body)) ||
        !addons_parse_flying_cars_json(body, &next)) {
        rt->last_fly_poll_us = 0;
        announce("Flying Cars: Couldn't confirm the change");
        return false;
    }
    rt->addons.fly = next;
    addons_poll_expired(&rt->fly_misses, true);
    return true;
}

static bool tune_flight(PhoneRuntime *rt, const PhoneAppOutput *out)
{
    const char *keys[] = { "lift", "thrust", "drag" };
    const float current[] = { rt->addons.fly.lift, rt->addons.fly.thrust, rt->addons.fly.drag };
    const float wanted[] = { out->want_fly_lift, out->want_fly_thrust, out->want_fly_drag };
    for (unsigned i = 0; i < 3; ++i) {
        if (fabsf(current[i] - wanted[i]) < 0.001f) continue;
        char path[64];
        snprintf(path, sizeof(path), "/tuning/%s/%.2f", keys[i], wanted[i]);
        if (!send_flying_cars_put(rt, path)) return false;
    }
    return true;
}

static bool poll_physique_addon(PhoneRuntime *rt)
{
    char body[4096];
    bool was = rt->addons.phys.detected;
    if (phone_http_loopback_req(PHYSIQUE_HTTP_PORT, "GET", "/status", 45, body, sizeof(body))) {
        PhysiqueAddon next;
        if (addons_parse_physique_json(body, &next)) {
            addons_poll_expired(&rt->phys_misses, true);
            bool changed = memcmp(&next, &rt->addons.phys, sizeof(next)) != 0;
            rt->addons.phys = next;
            if (!was) {
                plog("Optional Add-On DETECTED: Physique (127.0.0.1:%d, slots=%u, fat=%s, muscle=%s)",
                     PHYSIQUE_HTTP_PORT, next.float_slots, next.fat_tier, next.muscle_tier);
            }
            if (changed)
                rt->ui_force_push = true;
            return true;
        }
    }
    if (was && addons_poll_expired(&rt->phys_misses, false)) {
        plog("Optional Add-On OFFLINE: Physique (127.0.0.1:%d)", PHYSIQUE_HTTP_PORT);
        memset(&rt->addons.phys, 0, sizeof(rt->addons.phys));
        snprintf(rt->addons.phys.preset_mode, sizeof(rt->addons.phys.preset_mode), "stock");
        snprintf(rt->addons.phys.muscle_tier, sizeof(rt->addons.phys.muscle_tier), "stock");
        snprintf(rt->addons.phys.fat_tier, sizeof(rt->addons.phys.fat_tier), "stock");
        rt->ui_force_push = true;
    }
    return false;
}

static bool send_physique_post(PhoneRuntime *rt, const char *path)
{
    char body[1024];
    bool ok = phone_http_loopback_req(PHYSIQUE_HTTP_PORT, "POST", path, 250, body, sizeof(body)) &&
              addons_physique_write_ok(body);
    if (!ok) announce("Physique: Couldn't confirm the change");
    poll_physique_addon(rt);
    rt->ui_force_push = true;
    return ok;
}

static void step_direct_color_filter(PhoneRuntime *rt, const Ps5GameSession *sess)
{
    // If VI-Patch owns the Color Filter slot (preset > 0), yield cleanly so we never fight it!
    if (rt->addons.vip.has_owntog_cf && rt->addons.vip.cf_preset > 0u) {
        rt->direct_cf_applying = false;
        return;
    }
    if (rt->direct_cf_preset <= 0) {
        if (rt->direct_cf_applying) {
            uint8_t on = 0u; int32_t idx = -1; float str = 0.0f;
            if (!ps5_injector_read_tc_slot(sess, &on, &idx, &str)) return;
            if (on == 1u && idx == rt->direct_cf_applied_idx &&
                !ps5_injector_write_tc_slot(sess, 0u, -1, 0.0f))
                return;
            rt->direct_cf_applying = false;
            rt->direct_cf_applied_idx = -1;
        }
        return;
    }

    int p = rt->direct_cf_preset;
    if (p >= DIRECT_CF_COUNT) return;
    if (rt->direct_cf_idx[p] < 0) {
        const DirectColorFilter *cf = direct_cf_preset(p);
        if (cf && cf->hash)
            ps5_injector_find_tc_modifier(sess, cf->hash, &rt->direct_cf_idx[p]);
    }
    int32_t want_idx = rt->direct_cf_idx[p];
    if (want_idx < 0)
        return;
    float want_str = (float)rt->direct_cf_strength * 0.1f;

    uint8_t on = 0u; int32_t cur_idx = -1; float cur_str = 0.0f;
    if (!ps5_injector_read_tc_slot(sess, &on, &cur_idx, &cur_str))
        return;
    bool ours = rt->direct_cf_applying && on == 1u && (cur_idx == rt->direct_cf_applied_idx || cur_idx == want_idx);
    bool busy = (on == 1u && cur_idx >= 0);
    if (busy && !ours)
        return; // yield to game cutscene / scripted filter
    if (ours && cur_idx == want_idx && fabsf(cur_str - want_str) < 0.01f)
        return;
    if (ps5_injector_write_tc_slot(sess, 1u, want_idx, want_str)) {
        rt->direct_cf_applying = true;
        rt->direct_cf_applied_idx = want_idx;
    }
}

static PhoneAppInput build_phone_input(const PhoneRuntime *rt,
                                       bool on_home,
                                       uint32_t buttons,
                                       uint64_t now_us,
                                       uint16_t done_cheat_id,
                                       uint16_t done_veh_id)
{
    PhoneAppInput pin;
    memset(&pin, 0, sizeof(pin));
    pin.phone_open = (rt->phone_obj != 0u);
    pin.on_home_screen = on_home;
    int32_t base_c0 = (rt->home_child0_count > 23) ? rt->home_child0_count : rt->last_child0_children;
    pin.stock_app_count = (base_c0 > 23 && base_c0 <= 39) ? (base_c0 - 23) : 13;
    pin.native_selected_app = rt->last_native_selected;
    memcpy(pin.hijack_box, rt->hijack_box, sizeof(pin.hijack_box));
    pin.buttons = buttons;
    pin.now_us = now_us;
    pin.busy_cheat_id = rt->max_stats.active ? PHONE_FEEDBACK_ID_MAX_STATS : rt->seq.active_id;
    pin.completed_cheat_id = done_cheat_id;
    pin.busy_vehicle_id = (rt->spawn.phase != SPAWN_IDLE) ? rt->spawn.vehicle_id : VEHICLE_ID_NONE;
    pin.completed_vehicle_id = done_veh_id;
    pin.direct_toggles_mask = rt->direct_toggles_mask;
    pin.save_guard_clears = rt->save_guard_clears;
    pin.save_guard_enabled = rt->save_guard_enabled;
    pin.cheat_unlock_enabled = rt->cheat_unlock_enabled;
    pin.cheat_unlock_count = (uint8_t)(rt->unlock_cache.entry_count <= 255u ? rt->unlock_cache.entry_count : 255u);
    pin.direct_cf_preset = rt->direct_cf_preset;
    pin.direct_cf_strength = rt->direct_cf_strength;
    pin.addons = rt->addons;
    return pin;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, handle_stop);
    signal(SIGINT, handle_stop);

    syscall(SYS_thr_set_name, -1, PROC_NAME);
    ps5_injector_set_log(plog);

    ps5_injector_terminate_previous(PROC_NAME);

    int lock_fd = acquire_instance_lock();
    for (int retry = 0; lock_fd < 0 && retry < 10; ++retry) {
        sleep_ms(100u);
        lock_fd = acquire_instance_lock();
    }
    if (lock_fd < 0) {
        announce("Already running (port busy).");
        return 0;
    }

    mkdir(DATA_DIR, 0777);
    g_log_fp = fopen(LOG_PATH, "w");
    plog("GTA VI Standalone Phone Mod Menu starting (fw=0x%08x)", kernel_get_fw_version());
    plog("Built-in catalog: %d vehicles in %d categories", vehicle_count(), vehicle_cat_count());

    PhoneRuntime rt;
    memset(&rt, 0, sizeof(rt));
    phone_app_init(&rt.app);
    vanilla_seq_init(&rt.seq);
    addons_init(&rt.addons);
    rt.direct_cf_strength = 10;
    for (int i = 0; i < DIRECT_CF_COUNT; ++i)
        rt.direct_cf_idx[i] = -1;
    rt.last_child0_children = -1;
    rt.last_native_selected = -1;
    rt.home_child_idx = -1;

    PhoneHttp http = PHONE_HTTP_CLOSED;
    http.log_ring = g_log_buf;
    http.status_cb = http_status;
    http.phone_cb = http_phone;
    http.ui_dump_cb = http_ui_dump;
    http.stats_cb = http_stats;
    http.max_stats_cb = http_max_stats;
    http.cmd_cb = http_cmd;
    http.ctx = &rt;
    if (phone_http_open(&http, 0, PHONE_HTTP_PORT))
        plog("HTTP server listening on port %d", PHONE_HTTP_PORT);
    else
        plog("HTTP port %d unavailable (errno=%d)", PHONE_HTTP_PORT, errno);

    bool notified_waiting = false;
    pid_t failed_pid = -1;
    while (!g_stop && !http.shutdown_requested) {
        Ps5GameSession sess;
        if (!ps5_injector_find_and_attach(&sess)) {
            if (sess.pid > 0 && sess.pid != failed_pid) {
                failed_pid = sess.pid;
                plog("Attach deferred for pid=%d: %s", sess.pid, sess.last_error);
            }
            if (!notified_waiting) {
                announce("Ready. Launch GTA VI story mode.");
                notified_waiting = true;
            }
            for (int i = 0; i < 40 && !g_stop && !http.shutdown_requested; ++i) {
                http.log_ring = g_log_buf;
                http.log_ring_len = g_log_len;
                phone_http_tick(&http);
                sleep_ms(25u);
            }
            continue;
        }

        failed_pid = -1;
        notified_waiting = false;
        rt.sess = &sess;
        rt.attached = true;
        rt.ui_block_addr = 0u;
        rt.phone_obj = 0u;
        rt.phone_movie = 0u;
        rt.phone_gen = 0u;
        rt.render_seq = 0u;
        rt.ui_force_push = false;
        rt.last_child0_children = -1;
        rt.home_child0_count = -1;
        rt.last_native_selected = -1;
        rt.home_child_idx = -1;
        rt.cheat_unlock_enabled = false;
        memset(&rt.unlock_cache, 0, sizeof(rt.unlock_cache));
        memset(rt.hijack_box, 0, sizeof(rt.hijack_box));
        rt.pending_http_cheat_id = VCHEAT_ID_NONE;
        rt.pending_http_vehicle_id = VEHICLE_ID_NONE;
        rt.completed_cheat_id = VCHEAT_ID_NONE;
        rt.completed_vehicle_id = VEHICLE_ID_NONE;
        rt.save_guard_burst_until_us = 0u;
        memset(&rt.spawn, 0, sizeof(rt.spawn));
        memset(&rt.rpc_q, 0, sizeof(rt.rpc_q));
        rt.god_ped_ptr = 0u; rt.god_applied = false;
        rt.nofall_ped_ptr = 0u; rt.nofall_applied = false;
        rt.vgod_veh_ptr = 0u; rt.vgod_applied = false;
        rt.repair_vehicle = 0u;
        rt.direct_cf_applying = false;
        rt.direct_cf_applied_idx = -1;
        for (int i = 0; i < DIRECT_CF_COUNT; ++i)
            rt.direct_cf_idx[i] = -1;
        vanilla_seq_cancel(&rt.seq);
        phone_app_set_open(&rt.app, false);

        // Initial optional add-on discovery (non-blocking, zero requirement).
        poll_flying_cars_addon(&rt);
        poll_physique_addon(&rt);
        ps5_injector_probe_vipatch(&sess, &rt.addons.vip);
        ps5_injector_probe_ps5patches(&sess, &rt.addons.vip, &rt.addons.ps5p);
        plog("Add-Ons detected: flying_cars=%d physique=%d(slots=%u) "
             "vipatch=%d(owntog=%d mask=0x%08" PRIx32 " active=0x%08" PRIx32 ") "
             "ps5_patches=%d(mask=0x%03" PRIx32 " vipatch_owned=0x%03" PRIx32 ")",
             rt.addons.fly.detected ? 1 : 0,
             rt.addons.phys.detected ? 1 : 0,
             rt.addons.phys.float_slots,
             rt.addons.vip.detected ? 1 : 0,
             rt.addons.vip.has_owntog ? 1 : 0,
             rt.addons.vip.installed_mask,
             rt.addons.vip.active_mask,
             rt.addons.ps5p.detected ? 1 : 0,
             rt.addons.ps5p.installed_mask,
             rt.addons.ps5p.vipatch_owned);

        announce("Attached! Phone -> Cheats (replaces News) | %d Vehicles", vehicle_count());

        uint32_t last_frame_seq = 0;
        uint32_t cmd_seq = 0;
        uint32_t phone_poll_div = 0u;
        PhoneShared shared;
        memset(&shared, 0, sizeof(shared));
        CaveUiBlock ui_tel;
        memset(&ui_tel, 0, sizeof(ui_tel));
        CaveUiEllipse ui_circles[CAVE_UI_MAX_CIRCLES];
        CaveUiPoly ui_polys[CAVE_UI_MAX_POLYS];
        CaveUiSlot ui_slots[CAVE_UI_MAX_SLOTS];

        while (!g_stop && !http.shutdown_requested && ps5_injector_process_alive(&sess)) {
            if (!ps5_injector_read_shared(&sess, &shared)) {
                rt.in_gameplay = false;
                max_stats_poll(&rt);
                http.log_ring_len = g_log_len;
                phone_http_tick(&http);
                sleep_ms(16u);
                continue;
            }
            rt.hook_calls = shared.hook_calls;
            rt.in_gameplay = (shared.in_gameplay != 0u);

            if (!sess.ui_block_addr && shared.ui_block_addr >= UINT64_C(0x100000)) {
                if (ps5_injector_init_ui_block(&sess, shared.ui_block_addr)) {
                    rt.ui_block_addr = sess.ui_block_addr;
                    if (rt.phone_obj != 0u)
                        rt.ui_force_push = true;
                }
            }

            // Poll active Scaleform movies (~20 Hz) to detect smartphone (,1379793,).
            if (sess.ui_block_addr && (phone_poll_div++ % 12u) == 0u) {
                uint64_t pobj = 0u, pmov = 0u;
                ps5_injector_find_phone_movie(&sess, &pobj, &pmov);
                if (pobj != rt.phone_obj || pmov != rt.phone_movie) {
                    if (pobj != 0u) {
                        rt.phone_obj = pobj;
                        rt.phone_movie = pmov;
                        rt.phone_gen++;
                        rt.home_child0_count = -1;
                        rt.last_native_selected = -1;
                        rt.ui_force_push = true;
                        plog("In-game phone OPENED (obj=0x%llx gen=%u)",
                             (unsigned long long)pobj, rt.phone_gen);
                    } else if (rt.phone_obj != 0u) {
                        plog("In-game phone CLOSED");
                        rt.phone_obj = 0u;
                        rt.phone_movie = 0u;
                        rt.last_child0_children = -1;
                        rt.home_child0_count = -1;
                        rt.last_native_selected = -1;
                        rt.home_child_idx = -1;
                        memset(rt.hijack_box, 0, sizeof(rt.hijack_box));
                        vanilla_seq_cancel(&rt.seq);
                        ps5_injector_write_phone_ui(&sess, 0u, rt.phone_gen, -1, false,
                                                    NULL, 0u, NULL, 0u, NULL, 0u, ++rt.render_seq);
                    }
                }
            }

            // Periodic optional add-on refresh (every ~1.5s idle, ~250ms on Flying Cars pages).
            uint64_t mono_us = monotonic_us();
            PhonePageId cur_p = phone_app_current_page(&rt.app);
            uint64_t fly_iv = (rt.app.app_open &&
                               (cur_p == PHONE_PAGE_FLYING_HUB || cur_p == PHONE_PAGE_FLY_CONTROLS ||
                                cur_p == PHONE_PAGE_FLY_TUNING || cur_p == PHONE_PAGE_FLY_PRESETS))
                                  ? UINT64_C(250000)
                                  : UINT64_C(1500000);
            if (mono_us >= rt.last_fly_poll_us + fly_iv) {
                rt.last_fly_poll_us = mono_us;
                poll_flying_cars_addon(&rt);
            }
            uint64_t phys_iv = (rt.app.app_open &&
                                (cur_p == PHONE_PAGE_PHYSIQUE_HUB || cur_p == PHONE_PAGE_PHYS_FAT ||
                                 cur_p == PHONE_PAGE_PHYS_MUSCLE || cur_p == PHONE_PAGE_PHYS_SLIDERS_HUB ||
                                 cur_p == PHONE_PAGE_PHYS_ZONE))
                                   ? UINT64_C(350000)
                                   : UINT64_C(1500000);
            if (mono_us >= rt.last_phys_poll_us + phys_iv) {
                rt.last_phys_poll_us = mono_us;
                poll_physique_addon(&rt);
            }
            if (mono_us >= rt.last_patch_poll_us + UINT64_C(2000000)) {
                rt.last_patch_poll_us = mono_us;
                ViPatchAddon old_vip = rt.addons.vip;
                Ps5PatchesAddon old_p5 = rt.addons.ps5p;
                ps5_injector_probe_vipatch(&sess, &rt.addons.vip);
                ps5_injector_probe_ps5patches(&sess, &rt.addons.vip, &rt.addons.ps5p);
                if (memcmp(&old_vip, &rt.addons.vip, sizeof(old_vip)) ||
                    memcmp(&old_p5, &rt.addons.ps5p, sizeof(old_p5)))
                    rt.ui_force_push = true;
            }

            if (shared.frame_seq != last_frame_seq) {
                last_frame_seq = shared.frame_seq;

                bool have_ui_tel = sess.ui_block_addr && ps5_injector_read_ui_telemetry(&sess, &ui_tel);
                if (have_ui_tel) {
                    int32_t prev_c0 = rt.last_child0_children;
                    rt.last_root_ok = ui_tel.root_ok;
                    rt.last_created = ui_tel.created_count;
                    rt.last_render_count = ui_tel.render_count;
                    rt.last_acq_calls = ui_tel.acq_calls;
                    bool bound_now = (rt.phone_obj != 0u &&
                                      ui_tel.bound_obj == rt.phone_obj &&
                                      ui_tel.bound_gen == rt.phone_gen &&
                                      ui_tel.root_ok != 0u);
                    if (bound_now) {
                        int32_t c0_cnt = -1;
                        int sel_app = -1;
                        int h_idx = -1;
                        float hbox[4] = {0};
                        if (ps5_injector_read_phone_home_state(&sess, &c0_cnt, &sel_app, &h_idx,
                                                               PHONE_HIJACK_APP_IDX, hbox)) {
                            rt.last_child0_children = c0_cnt;
                            rt.last_native_selected = sel_app;
                            if (h_idx >= 0) rt.home_child_idx = h_idx;
                            if (hbox[2] > hbox[0] + 20.0f) {
                                if (fabsf(hbox[0] - rt.hijack_box[0]) > 0.5f ||
                                    fabsf(hbox[2] - rt.hijack_box[2]) > 0.5f) {
                                    memcpy(rt.hijack_box, hbox, sizeof(hbox));
                                    rt.ui_force_push = true;
                                }
                            }
                        } else {
                            rt.last_child0_children = -1;
                            rt.last_native_selected = -1;
                        }
                    } else {
                        rt.last_child0_children = -1;
                        rt.last_native_selected = -1;
                    }
                    if (rt.phone_obj != 0u && rt.last_child0_children != prev_c0)
                        rt.ui_force_push = true;
                }

                bool on_home = false;
                if (rt.phone_obj != 0u) {
                    int32_t cur_c0 = rt.last_child0_children;
                    if (cur_c0 >= 24 && cur_c0 <= 39) {
                        if (rt.home_child0_count < 0 && rt.last_native_selected >= 0)
                            rt.home_child0_count = cur_c0;
                        if (rt.home_child0_count > 0)
                            on_home = (cur_c0 == rt.home_child0_count);
                    }
                }

                uint16_t done_cheat = rt.completed_cheat_id;
                uint16_t done_veh = rt.completed_vehicle_id;
                rt.completed_cheat_id = VCHEAT_ID_NONE;
                rt.completed_vehicle_id = VEHICLE_ID_NONE;

                PhoneAppInput pin = build_phone_input(&rt, on_home, shared.pad.buttons,
                                                      shared.now_us, done_cheat, done_veh);
                PhoneAppOutput pout = phone_app_step(&rt.app, &pin);

                if (rt.phone_obj != 0u && rt.last_root_ok != 0u)
                    ps5_injector_set_native_label_visible(&sess, !pout.hide_native_label);

                // --- Handle Opt-In Settings Toggles (AutoSave Guard & Unlock All Cheats) ---
                if (pout.actions & PHONE_ACT_SAVE_GUARD_TOG) {
                    rt.save_guard_enabled = pout.want_save_guard;
                    if (rt.save_guard_enabled) {
                        rt.save_guard_burst_until_us = shared.now_us + UINT64_C(5000000);
                        announce("AutoSave Guard: ON (Saves Protected)");
                    } else {
                        rt.save_guard_burst_until_us = 0u;
                        announce("AutoSave Guard: OFF");
                    }
                    rt.ui_force_push = true;
                }
                if ((pout.actions & PHONE_ACT_CHEAT_UNLOCK_TOG) && shared.in_gameplay) {
                    char umsg[128] = {0};
                    ps5_injector_set_cheat_unlock(&sess, &rt.unlock_cache, pout.want_cheat_unlock, umsg, sizeof(umsg));
                    rt.cheat_unlock_enabled = rt.unlock_cache.active;
                    if (umsg[0])
                        announce("%s", umsg);
                    rt.ui_force_push = true;
                }

                // --- Handle Max Muscle & Stamina (Jason & Lucia) ---
                if (pout.actions & PHONE_ACT_MAX_STATS)
                    max_stats_start(&rt);

                // --- Handle Optional Flying Cars Add-On Commands (loopback HTTP :9136) ---
                if (pout.actions & PHONE_ACT_FLY_TOGGLE)
                    send_flying_cars_put(&rt, pout.want_fly_enabled ? "/toggle/flight/1" : "/toggle/flight/0");
                if (pout.actions & PHONE_ACT_FLY_CRUISE)
                    send_flying_cars_put(&rt, pout.want_fly_cruise ? "/toggle/cruise/1" : "/toggle/cruise/0");
                if (pout.actions & PHONE_ACT_FLY_SOFT)
                    send_flying_cars_put(&rt, pout.want_fly_soft ? "/toggle/soft_landing/1" : "/toggle/soft_landing/0");
                if (pout.actions & PHONE_ACT_FLY_NPC)
                    send_flying_cars_put(&rt, pout.want_fly_npc ? "/toggle/npc_float/1" : "/toggle/npc_float/0");
                if ((pout.actions & (PHONE_ACT_FLY_TUNING | PHONE_ACT_FLY_RESET)) &&
                    tune_flight(&rt, &pout) && (pout.actions & PHONE_ACT_FLY_RESET))
                    announce("Flying Cars: Tuning reset to 1.00x");

                // --- Handle Optional Physique Add-On Commands (loopback HTTP :9138) ---
                if (pout.actions & PHONE_ACT_PHYSIQUE_CMD) {
                    char path[128];
                    if (pout.phys_cmd == PHYS_CMD_FAT_TIER) {
                        const char *k = addons_phys_fat_tier_key(pout.phys_idx);
                        const char *lbl = addons_phys_fat_tier_label(pout.phys_idx);
                        snprintf(path, sizeof(path), "/fat?tier=%s&quiet=1", k);
                        if (send_physique_post(&rt, path))
                            announce("Physique Fat: %s (change outfit to apply)", lbl);
                    } else if (pout.phys_cmd == PHYS_CMD_MUSCLE_TIER) {
                        const char *k = addons_phys_muscle_tier_key(pout.phys_idx);
                        const char *lbl = addons_phys_muscle_tier_label(pout.phys_idx);
                        snprintf(path, sizeof(path), "/muscle?tier=%s&quiet=1", k);
                        if (send_physique_post(&rt, path))
                            announce("Physique Muscle: %s (change outfit to apply)", lbl);
                    } else if (pout.phys_cmd == PHYS_CMD_BODY_SLIDER) {
                        const PhysiqueSlider *sl = addons_phys_slider_by_idx(pout.phys_idx);
                        if (sl) {
                            snprintf(path, sizeof(path), "/body?control=%s&value=%.2f&quiet=1",
                                     sl->key, (double)pout.phys_val);
                            // The slider itself shows the new value. Avoid a toast per tap.
                            send_physique_post(&rt, path);
                        }
                    } else if (pout.phys_cmd == PHYS_CMD_PRESET_TOG) {
                        snprintf(path, sizeof(path), "/preset?mode=%s&quiet=1",
                                 pout.want_phys_buff ? "buff" : "stock");
                        if (send_physique_post(&rt, path))
                            announce("Jason Buff Tag: %s (change outfit to apply)",
                                     pout.want_phys_buff ? "Buff" : "Stock");
                    } else if (pout.phys_cmd == PHYS_CMD_RESET) {
                        if (send_physique_post(&rt, "/reset?quiet=1"))
                            announce("Physique: Reset to Stock (change outfit to apply)");
                    }
                }

                // --- Handle Direct Built-in Timecycle Color Filter ---
                if (pout.actions & PHONE_ACT_DIRECT_CF_CHANGE) {
                    rt.direct_cf_preset = pout.want_direct_cf_preset;
                    rt.direct_cf_strength = pout.want_direct_cf_strength;
                    const DirectColorFilter *cf = direct_cf_preset(rt.direct_cf_preset);
                    if (cf) {
                        if (rt.direct_cf_preset == 0) announce("Color Filter: OFF");
                        else announce("Color Filter: %s (%d%%)", cf->name, rt.direct_cf_strength * 10);
                    }
                    rt.last_cf_tick_us = 0u;
                    rt.ui_force_push = true;
                }
                if (shared.in_gameplay && shared.now_us >= rt.last_cf_tick_us + UINT64_C(120000)) {
                    rt.last_cf_tick_us = shared.now_us;
                    step_direct_color_filter(&rt, &sess);
                }

                // --- Handle Optional VI-Patch Add-On Commands ---
                if ((pout.actions & PHONE_ACT_VIPATCH_CMD) && shared.in_gameplay) {
                    uint32_t chord = 0u;
                    char msg[128] = {0};
                    if (ps5_injector_apply_vipatch_cmd(&sess, &rt.addons.vip,
                                                       pout.vipatch_item, pout.vipatch_delta,
                                                       &chord, msg, sizeof(msg))) {
                        if (chord != 0u)
                            vanilla_seq_start_chord(&rt.seq, chord, UINT64_C(150000), shared.now_us);
                        if (msg[0])
                            announce("%s", msg);
                        rt.ui_force_push = true;
                    } else if (msg[0]) {
                        announce("%s", msg);
                    }
                }

                // --- Handle Optional EizoVoid GTA VI Patches Commands ---
                if ((pout.actions & PHONE_ACT_PS5PATCH_CMD) && shared.in_gameplay) {
                    if (pout.ps5patch_item == PS5P_ITEM_FPS_COUNTER) {
                        bool vis = false;
                        if (ps5_injector_toggle_fps_counter(&sess, &vis)) {
                            rt.addons.ps5p.fps_counter_visible = vis;
                            announce("FPS Counter: %s", vis ? "ON" : "OFF");
                            rt.ui_force_push = true;
                        }
                    } else if (pout.ps5patch_item == PS5P_ITEM_ALL_WEAPONS && rt.phone_obj != 0u) {
                        if (vanilla_seq_start(&rt.seq, VCHEAT_ID_HAUNERS_HAT, shared.now_us)) {
                            rt.save_guard_burst_until_us = shared.now_us + UINT64_C(10000000);
                            announce("Sending: All Weapons (Wheel + Trunk)");
                            rt.ui_force_push = true;
                        }
                    } else if (pout.ps5patch_item == PS5P_ITEM_NEVER_DIE && rt.phone_obj != 0u) {
                        const char *code = (rt.addons.ps5p.installed_mask & PS5PF_NEVER_DIE_ARMOR)
                                               ? "DULUUUUUDD"
                                               : "DUUUUUUUD";
                        if (vanilla_seq_start_raw(&rt.seq, code, VCHEAT_ID_BODY_ARMOR, shared.now_us)) {
                            rt.save_guard_burst_until_us = shared.now_us + UINT64_C(10000000);
                            announce("Sending: Never Die");
                            rt.ui_force_push = true;
                        }
                    }
                }

                // --- Handle Direct / Vanilla Cheats ---
                uint16_t req_cheat_id = VCHEAT_ID_NONE;
                if (pout.actions & PHONE_ACT_RUN_CHEAT)
                    req_cheat_id = pout.requested_cheat_id;
                else if (rt.pending_http_cheat_id != VCHEAT_ID_NONE) {
                    req_cheat_id = rt.pending_http_cheat_id;
                    rt.pending_http_cheat_id = VCHEAT_ID_NONE;
                }

                if (req_cheat_id != VCHEAT_ID_NONE && shared.in_gameplay && rpc_free(&rt.rpc_q) < 2) {
                    announce("Game busy. Try again in a moment.");
                } else if (req_cheat_id != VCHEAT_ID_NONE && shared.in_gameplay) {
                    const VanillaCheat *vc = vanilla_cheat_by_id(req_cheat_id);
                    if (vc) {
                        if (vc->kind == VCHEAT_DIRECT_TABLE && vc->table_idx < 16u) {
                            uint64_t rva = 0u;
                            if (ps5_injector_read_cheat_rva(&sess, vc->table_idx, &rva)) {
                                rpc_push(&rt.rpc_q, rva, 0, 0, 0, 0, 0, 0, 0, 0);
                                rt.completed_cheat_id = vc->id;
                                rt.save_guard_burst_until_us = shared.now_us + UINT64_C(5000000);
                                rt.ui_force_push = true;
                                announce("Cheat Activated: %s", vc->name);
                            } else {
                                announce("Cheat unavailable: %s", vc->name);
                            }
                        } else if (vc->kind == VCHEAT_DIRECT_ACTION) {
                            uint32_t tbit = vanilla_cheat_toggle_bit(vc->action_id);
                            if (tbit != 0u) {
                                bool is_on = !(rt.direct_toggles_mask & tbit);
                                if (vc->action_id == VACT_FREEZE_TIME && is_on &&
                                    !ps5_injector_read_game_clock(&sess, &rt.frozen_hour, &rt.frozen_min, NULL)) {
                                    announce("Game clock unavailable");
                                } else {
                                    rt.direct_toggles_mask ^= tbit;
                                    if (vc->action_id == VACT_FREEZE_TIME)
                                        rt.last_freeze_us = 0u;
                                    rt.ui_force_push = true;
                                    announce("%s: %s", vc->name, is_on ? "ON" : "OFF");
                                }
                            } else if (vc->action_id == VACT_HEAL_FULL) {
                                rpc_push(&rt.rpc_q, GTA6_RVA_CHEAT_HEAL_REPAIR, 0, 0, 0, 0, 0, 0, 0, 0);
                                if (shared.ped_handle)
                                    rpc_push(&rt.rpc_q, GTA6_RVA_HEALTH_RESTORE, shared.ped_handle, 0, 0, 0, 0, 0, 0, 0);
                                rt.repair_vehicle = shared.veh_valid ? shared.veh_ptr : 0u;
                                rt.completed_cheat_id = vc->id;
                                rt.ui_force_push = true;
                                announce("Cheat Activated: Heal & Repair");
                            } else if (vc->action_id == VACT_REPAIR_VEH) {
                                rpc_push(&rt.rpc_q, GTA6_RVA_CHEAT_HEAL_REPAIR, 0, 0, 0, 0, 0, 0, 0, 0);
                                rt.repair_vehicle = shared.veh_valid ? shared.veh_ptr : 0u;
                                rt.completed_cheat_id = vc->id;
                                rt.ui_force_push = true;
                                announce("Cheat Activated: Vehicle Repaired");
                            } else if (vc->action_id == VACT_TIME_FWD ||
                                       vc->action_id == VACT_TIME_NOON ||
                                       vc->action_id == VACT_TIME_SUNSET ||
                                       vc->action_id == VACT_TIME_MIDNIGHT) {
                                int nh = 12, cm = 0;
                                bool clock_ok = true;
                                if (vc->action_id == VACT_TIME_FWD) {
                                    clock_ok = ps5_injector_read_game_clock(&sess, &nh, &cm, NULL);
                                    nh = (nh + 2) % 24;
                                } else if (vc->action_id == VACT_TIME_SUNSET) {
                                    nh = 19;
                                } else if (vc->action_id == VACT_TIME_MIDNIGHT) {
                                    nh = 0;
                                }
                                if (clock_ok && rpc_push(&rt.rpc_q, GTA6_RVA_CLOCK_SET_TIME,
                                                         (uint64_t)nh, (uint64_t)cm, 0, 0, 0, 0, 0, 0)) {
                                    rt.frozen_hour = nh;
                                    rt.frozen_min = cm;
                                    rt.completed_cheat_id = vc->id;
                                    rt.ui_force_push = true;
                                    announce("Time Set: %02d:%02d", nh, cm);
                                } else {
                                    announce("Game clock unavailable");
                                }
                            } else if (vc->action_id == VACT_UNLOCK_WEATHER) {
                                if (ps5_injector_unlock_weather(&sess)) {
                                    rt.completed_cheat_id = vc->id;
                                    rt.ui_force_push = true;
                                    announce("Weather Pin Unlocked");
                                } else {
                                    announce("Couldn't unlock weather");
                                }
                            } else if (vc->action_id >= VACT_SEASON_WINTER &&
                                       vc->action_id <= VACT_SEASON_AUTUMN) {
                                uint32_t shash = (vc->action_id == VACT_SEASON_WINTER) ? GTA6_SEASON_WINTER_HASH :
                                                 (vc->action_id == VACT_SEASON_SPRING) ? GTA6_SEASON_SPRING_HASH :
                                                 (vc->action_id == VACT_SEASON_SUMMER) ? GTA6_SEASON_SUMMER_HASH :
                                                                                         GTA6_SEASON_AUTUMN_HASH;
                                if (ps5_injector_set_season(&sess, shash)) {
                                    rpc_push(&rt.rpc_q, GTA6_RVA_CHEAT_WEATHER, 0, 0, 0, 0, 0, 0, 0, 0);
                                    rt.completed_cheat_id = vc->id;
                                    rt.ui_force_push = true;
                                    announce("Season Switched: %s", vc->name);
                                } else {
                                    announce("Season data not ready yet");
                                }
                            }
                        } else if (vc->kind == VCHEAT_PAD_SEQUENCE && rt.phone_obj != 0u) {
                            if (vanilla_seq_start(&rt.seq, vc->id, shared.now_us)) {
                                rt.save_guard_burst_until_us = shared.now_us + UINT64_C(10000000);
                                rt.ui_force_push = true;
                                plog("Vanilla Cheat: %s (%s)", vc->name, vc->seq);
                            }
                        }
                    }
                }

                // Vehicle spawner.
                uint16_t req_veh_id = VEHICLE_ID_NONE;
                if (pout.actions & PHONE_ACT_SPAWN_VEHICLE)
                    req_veh_id = pout.requested_vehicle_id;
                else if (rt.pending_http_vehicle_id != VEHICLE_ID_NONE) {
                    req_veh_id = rt.pending_http_vehicle_id;
                    rt.pending_http_vehicle_id = VEHICLE_ID_NONE;
                }

                if (req_veh_id != VEHICLE_ID_NONE && shared.in_gameplay && rt.spawn.phase == SPAWN_IDLE) {
                    const VehicleEntry *ve = vehicle_by_id(req_veh_id);
                    if (ve) {
                        uint32_t model = 0u;
                        if (!ps5_injector_lookup_model(&sess, ve->hash, &model)) {
                            announce("Spawn Failed: %s (model unavailable)", ve->name);
                        } else if (ps5_injector_prep_stream(&sess, model)) {
                            rt.spawn.phase = SPAWN_WAIT_REQ;
                            rt.spawn.vehicle_id = ve->id;
                            rt.spawn.hash = ve->hash;
                            rt.spawn.name = ve->name;
                            rt.spawn.is_aircraft = (ve->is_aircraft != 0u);
                            rt.spawn.start_us = shared.now_us;
                            rt.spawn.rpc_seq = 0u;
                            rt.ui_force_push = true;
                            plog("Spawning %s (id=%u hash=0x%llx model=0x%x)...",
                                 ve->name, (unsigned)ve->id, (unsigned long long)ve->hash, model);
                        } else {
                            announce("Spawn failed: %s (stream unavailable)", ve->name);
                        }
                    }
                }

                if (!shared.in_gameplay) {
                    rt.rpc_q.head = rt.rpc_q.tail = 0;
                    rt.repair_vehicle = 0u;
                    rt.spawn.settle_active = false;
                    vanilla_seq_cancel(&rt.seq);
                }
                if (!shared.veh_valid) {
                    rt.vgod_veh_ptr = 0;
                    rt.vgod_applied = false;
                }

                // --- Direct Engine Toggles Maintenance (God Mode, No Fall, Veh God, Freeze Time) ---
                if (shared.in_gameplay && shared.ped_ptr != 0u) {
                    if (shared.ped_ptr != rt.god_ped_ptr) {
                        rt.god_ped_ptr = shared.ped_ptr;
                        rt.god_applied = false;
                    }
                    bool want_god = (rt.direct_toggles_mask & VTOG_GOD_MODE) != 0u;
                    if (want_god && !rt.god_applied && rpc_free(&rt.rpc_q) >= 2) {
                        rpc_push(&rt.rpc_q, GTA6_RVA_SET_ENTITY_FLAG, shared.ped_ptr, GTA6_ENT_FLAG_PED_GOD, 1, 0, 0, 0, 0, 0);
                        if (shared.ped_handle)
                            rpc_push(&rt.rpc_q, GTA6_RVA_HEALTH_RESTORE, shared.ped_handle, 0, 0, 0, 0, 0, 0, 0);
                        rt.god_applied = true;
                        rt.last_god_heal_us = shared.now_us;
                    } else if (!want_god && rt.god_applied && rpc_free(&rt.rpc_q)) {
                        rpc_push(&rt.rpc_q, GTA6_RVA_SET_ENTITY_FLAG, shared.ped_ptr, GTA6_ENT_FLAG_PED_GOD, 0, 0, 0, 0, 0, 0);
                        rt.god_applied = false;
                    } else if (want_god && shared.ped_handle && rt.rpc_q.head == rt.rpc_q.tail &&
                               shared.now_us >= rt.last_god_heal_us + UINT64_C(250000)) {
                        rpc_push(&rt.rpc_q, GTA6_RVA_HEALTH_RESTORE, shared.ped_handle, 0, 0, 0, 0, 0, 0, 0);
                        rt.last_god_heal_us = shared.now_us;
                    }

                    if (shared.ped_ptr != rt.nofall_ped_ptr) {
                        rt.nofall_ped_ptr = shared.ped_ptr;
                        rt.nofall_applied = false;
                    }
                    bool want_nf = ((rt.direct_toggles_mask & (VTOG_NO_FALL | VTOG_GOD_MODE)) != 0u);
                    if (want_nf && rpc_free(&rt.rpc_q) && (!rt.nofall_applied ||
                                    (rt.rpc_q.head == rt.rpc_q.tail && shared.now_us >= rt.last_nofall_us + UINT64_C(1000000)))) {
                        rpc_push(&rt.rpc_q, GTA6_RVA_SET_ENTITY_FLAG, shared.ped_ptr, GTA6_ENT_FLAG_PED_NO_FALL, 1, 0, 0, 0, 0, 0);
                        rt.nofall_applied = true;
                        rt.last_nofall_us = shared.now_us;
                    } else if (!want_nf && rt.nofall_applied && rpc_free(&rt.rpc_q)) {
                        rpc_push(&rt.rpc_q, GTA6_RVA_SET_ENTITY_FLAG, shared.ped_ptr, GTA6_ENT_FLAG_PED_NO_FALL, 0, 0, 0, 0, 0, 0);
                        rt.nofall_applied = false;
                    }

                    if (shared.veh_valid && shared.veh_ptr != 0u) {
                        if (shared.veh_ptr != rt.vgod_veh_ptr) {
                            rt.vgod_veh_ptr = shared.veh_ptr;
                            rt.vgod_applied = false;
                        }
                        bool want_vg = (rt.direct_toggles_mask & VTOG_VEH_GOD) != 0u;
                        if (want_vg && rpc_free(&rt.rpc_q) && (!rt.vgod_applied ||
                                        (rt.rpc_q.head == rt.rpc_q.tail && shared.now_us >= rt.last_vgod_us + UINT64_C(1000000)))) {
                            rpc_push(&rt.rpc_q, GTA6_RVA_SET_ENTITY_FLAG, shared.veh_ptr, GTA6_ENT_FLAG_VEH_GOD, 1, 0, 0, 0, 0, 0);
                            rt.vgod_applied = true;
                            rt.last_vgod_us = shared.now_us;
                        } else if (!want_vg && rt.vgod_applied && rpc_free(&rt.rpc_q)) {
                            rpc_push(&rt.rpc_q, GTA6_RVA_SET_ENTITY_FLAG, shared.veh_ptr, GTA6_ENT_FLAG_VEH_GOD, 0, 0, 0, 0, 0, 0);
                            rt.vgod_applied = false;
                        }
                        if (want_vg && shared.now_us >= rt.last_vgod_repair_us + UINT64_C(300000)) {
                            rt.repair_vehicle = shared.veh_valid ? shared.veh_ptr : 0u;
                            rt.last_vgod_repair_us = shared.now_us;
                        }
                    }

                    if ((rt.direct_toggles_mask & VTOG_FREEZE_TIME) != 0u &&
                        rt.rpc_q.head == rt.rpc_q.tail &&
                        shared.now_us >= rt.last_freeze_us + UINT64_C(500000)) {
                        rpc_push(&rt.rpc_q, GTA6_RVA_CLOCK_SET_TIME,
                                 (uint64_t)rt.frozen_hour, (uint64_t)rt.frozen_min, 0, 0, 0, 0, 0, 0);
                        rt.last_freeze_us = shared.now_us;
                    }
                }

                // --- Step Pad Sequencer / Chord Injector ---
                uint32_t pad_inject_mask = 0u;
                uint16_t seq_done_id = VCHEAT_ID_NONE;
                if (rt.phone_obj == 0u && rt.seq.phase != VSEQ_CHORD) {
                    vanilla_seq_cancel(&rt.seq);
                } else {
                    vanilla_seq_step(&rt.seq, shared.now_us, &pad_inject_mask, &seq_done_id);
                    if (seq_done_id != VCHEAT_ID_NONE) {
                        rt.completed_cheat_id = seq_done_id;
                        rt.save_guard_burst_until_us = shared.now_us + UINT64_C(8000000);
                        rt.ui_force_push = true;
                        const VanillaCheat *done_vc = vanilla_cheat_by_id(seq_done_id);
                        if (done_vc) {
                            if (rt.save_guard_enabled)
                                announce("Cheat Sent: %s (AutoSave Guard)", done_vc->name);
                            else
                                announce("Cheat Sent: %s", done_vc->name);
                        }
                    }
                }

                // --- Opt-In XO-safe AutoSave Guard (only touches save flags when enabled in Settings) ---
                if (rt.save_guard_enabled && shared.in_gameplay &&
                    (shared.now_us < rt.save_guard_burst_until_us || (rt.save_guard_div++ & 7u) == 0u)) {
                    uint32_t cleared_mask = 0u;
                    if (ps5_injector_clear_cheat_save_block(&sess, &cleared_mask) && cleared_mask != 0u) {
                        rt.save_guard_clears++;
                        rt.ui_force_push = true;
                        plog("AutoSave Guard cleared cheat save-lock (mask=0x%x total=%" PRIu32 ")",
                             cleared_mask, rt.save_guard_clears);
                    }
                }

                // --- Build PhoneCmdBlock + RPC Dispatch ---
                PhoneCmdBlock cmd;
                memset(&cmd, 0, sizeof(cmd));
                uint32_t pad_block_mask = pout.pad_block_mask;
                if (rt.seq.phase != VSEQ_IDLE && rt.seq.phase != VSEQ_CHORD) {
                    pad_block_mask |= GAME_PAD_L1 | GAME_PAD_R1 |
                                      GAME_PAD_UP | GAME_PAD_DOWN | GAME_PAD_LEFT | GAME_PAD_RIGHT |
                                      GAME_PAD_CROSS | GAME_PAD_CIRCLE | GAME_PAD_SQUARE;
                }

                bool rpc_ready = shared.applied_seq == cmd_seq;
                if (!shared.veh_valid || shared.veh_ptr != rt.repair_vehicle)
                    rt.repair_vehicle = 0u;
                if (rpc_ready && rt.repair_vehicle) {
                    cmd.veh_ptr = shared.veh_ptr;
                    cmd.veh_handle = shared.veh_handle;
                    cmd.flags |= CAVE_APPLY_REPAIR;
                    rt.repair_vehicle = 0u;
                }

                CaveRpcBlock rpc_out;
                memset(&rpc_out, 0, sizeof(rpc_out));
                bool has_rpc = false;
                if (rpc_ready && rt.max_stats.active)
                    player_rank_seq_ack(&rt.max_stats.rank, shared.rpc.ret);
                const uint64_t req_va = sess.shared_addr + offsetof(PhoneShared, stream_req);
                const uint64_t mdl_va = sess.shared_addr + offsetof(PhoneShared, stream_model);
                const uint64_t aux_va = sess.shared_addr + offsetof(PhoneShared, stream_aux);

                if (rpc_ready && shared.in_gameplay) {
                    DirectSpawnState *sp = &rt.spawn;
                    if (sp->phase != SPAWN_IDLE) {
                        if (sp->phase == SPAWN_WAIT_REQ && sp->rpc_seq == 0u) {
                            rpc_out.rva = GTA6_RVA_STREAM_REQUEST;
                            rpc_out.args[0] = req_va;
                            rpc_out.args[1] = mdl_va;
                            rpc_out.args[2] = sess.eboot_base + GTA6_RVA_STREAM_CTX;
                            rpc_out.args[4] = 9u;
                            rpc_out.args[5] = 1u;
                            rpc_out.args[7] = aux_va;
                            has_rpc = true;
                            sp->rpc_seq = cmd_seq + 1u;
                        } else if (sp->phase == SPAWN_WAIT_REQ && shared.applied_seq == sp->rpc_seq) {
                            sp->phase = SPAWN_CHECK_A;
                        }

                        if (!has_rpc && sp->phase == SPAWN_CHECK_A) {
                            bool timed_out = (shared.now_us >= sp->start_us &&
                                              (shared.now_us - sp->start_us) >= UINT64_C(6000000));
                            if (timed_out) {
                                announce("Spawn Timed Out: %s", sp->name);
                                rt.ui_force_push = true;
                                if ((shared.stream_req & 0x3FFFu) != 0u) {
                                    rpc_out.rva = GTA6_RVA_STREAM_RELEASE;
                                    rpc_out.args[0] = req_va;
                                    has_rpc = true;
                                    sp->phase = SPAWN_WAIT_RELEASE;
                                    sp->rpc_seq = cmd_seq + 1u;
                                } else {
                                    sp->phase = SPAWN_IDLE;
                                }
                            } else if ((shared.stream_req & 0x3FFFu) != 0u) {
                                rpc_out.rva = GTA6_RVA_STREAM_READY_A;
                                rpc_out.args[0] = req_va;
                                has_rpc = true;
                                sp->phase = SPAWN_WAIT_A;
                                sp->rpc_seq = cmd_seq + 1u;
                            }
                        } else if (!has_rpc && sp->phase == SPAWN_WAIT_A && shared.applied_seq == sp->rpc_seq) {
                            if ((shared.rpc.ret & 0xFFu) != 0u) {
                                rpc_out.rva = GTA6_RVA_STREAM_READY_B;
                                rpc_out.args[0] = req_va;
                                has_rpc = true;
                                sp->phase = SPAWN_WAIT_B;
                                sp->rpc_seq = cmd_seq + 1u;
                            } else {
                                sp->phase = SPAWN_CHECK_A;
                            }
                        } else if (!has_rpc && sp->phase == SPAWN_WAIT_B && shared.applied_seq == sp->rpc_seq) {
                            if ((shared.rpc.ret & 0xFFu) != 0u) {
                                float ppos[3] = {0.0f, 0.0f, 0.0f};
                                bool can_settle = ps5_injector_read_entity_pos(&sess, shared.ped_ptr, ppos) &&
                                                  ps5_injector_write_last_cheat_veh(&sess, 0x1FFFFu);
                                rpc_out.rva = GTA6_RVA_SPAWN_VEHICLE;
                                rpc_out.args[0] = sp->hash;
                                has_rpc = true;
                                sp->phase = SPAWN_WAIT_EXEC;
                                sp->rpc_seq = cmd_seq + 1u;
                                sp->settle_active = can_settle;
                                sp->settle_in_veh = (shared.veh_valid != 0u);
                                sp->settle_is_aircraft = sp->is_aircraft;
                                sp->settle_handle = 0u;
                                sp->settle_start_us = shared.now_us;
                                sp->settle_seen_us = 0u;
                                sp->settle_ped_z = ppos[2];
                                sp->settle_name = sp->name;
                            } else {
                                sp->phase = SPAWN_CHECK_A;
                            }
                        } else if (!has_rpc && sp->phase == SPAWN_WAIT_EXEC && shared.applied_seq == sp->rpc_seq) {
                            announce("Spawned: %s", sp->name);
                            rt.completed_vehicle_id = sp->vehicle_id;
                            rt.ui_force_push = true;
                            if ((shared.stream_req & 0x3FFFu) != 0u) {
                                rpc_out.rva = GTA6_RVA_STREAM_RELEASE;
                                rpc_out.args[0] = req_va;
                                has_rpc = true;
                                sp->phase = SPAWN_WAIT_RELEASE;
                                sp->rpc_seq = cmd_seq + 1u;
                            } else {
                                sp->phase = SPAWN_IDLE;
                            }
                        } else if (!has_rpc && sp->phase == SPAWN_WAIT_RELEASE && shared.applied_seq == sp->rpc_seq) {
                            sp->phase = SPAWN_IDLE;
                            rt.ui_force_push = true;
                        }
                    } else {
                        int32_t attr = 0, rank = 0;
                        if (rt.max_stats.active &&
                            player_rank_seq_next(&rt.max_stats.rank, shared.ped_ptr, &attr, &rank)) {
                            rpc_out.rva = GTA6_RVA_SET_PED_ATTR_BASE_RANK;
                            rpc_out.args[0] = shared.ped_ptr;
                            rpc_out.args[1] = (uint64_t)attr;
                            rpc_out.args[2] = (uint64_t)rank;
                            rpc_out.ret = PLAYER_RANK_RET_PENDING;
                            has_rpc = true;
                        } else if (rpc_pop(&rt.rpc_q, &shared, &rpc_out)) {
                            has_rpc = true;
                        }
                    }
                }

                // Post-spawn ground settle (drops newly spawned vehicles cleanly onto wheels!).
                if (rpc_ready && !cmd.flags && rt.spawn.settle_active && shared.in_gameplay && rt.spawn.phase == SPAWN_IDLE) {
                    DirectSpawnState *sp = &rt.spawn;
                    if (shared.now_us >= sp->settle_start_us &&
                        (shared.now_us - sp->settle_start_us) > UINT64_C(3000000)) {
                        sp->settle_active = false;
                    } else {
                        uint32_t lh = 0u;
                        uint64_t lptr = 0u;
                        float lxf[12], lpos[3];
                        if (ps5_injector_read_last_cheat_veh(&sess, &lh) &&
                            lh != 0u && (lh & 0x1FFFFu) != 0x1FFFFu &&
                            ps5_injector_resolve_veh_handle(&sess, lh, &lptr, lxf, lpos)) {
                            if (sp->settle_handle != lh) {
                                sp->settle_handle = lh;
                                sp->settle_seen_us = shared.now_us;
                            } else if (shared.now_us >= sp->settle_seen_us + UINT64_C(100000)) {
                                float target_z = lpos[2];
                                if (lpos[2] > sp->settle_ped_z + 0.8f) {
                                    float drop = (sp->settle_in_veh || sp->settle_is_aircraft) ? 1.95f : 2.20f;
                                    target_z = lpos[2] - drop;
                                    if (target_z < sp->settle_ped_z + 0.25f)
                                        target_z = sp->settle_ped_z + 0.25f;
                                }
                                cmd.veh_ptr = lptr;
                                cmd.veh_handle = lh;
                                memcpy(cmd.xform, lxf, sizeof(cmd.xform));
                                cmd.z_nudge = target_z - lpos[2];
                                cmd.vel[0] = 0.0f;
                                cmd.vel[1] = 0.0f;
                                cmd.vel[2] = sp->settle_is_aircraft ? -0.5f : -1.0f;
                                cmd.flags |= CAVE_APPLY_XFORM | CAVE_APPLY_VEL;
                                plog("Spawn settle %s: h=0x%x z=%.2f -> %.2f (dz=%.2f)",
                                     sp->settle_name ? sp->settle_name : "veh",
                                     lh, lpos[2], target_z, cmd.z_nudge);
                                sp->settle_active = false;
                            }
                        }
                    }
                }

                // cmd_seq is the last published command. A failed write has no
                // acknowledgement, so waiting for its sequence would stall all future work.
                bool sending = cmd.flags != 0u || has_rpc;
                uint32_t next_seq = cmd_seq + (sending ? 1u : 0u);
                if (ps5_injector_write_command(&sess, pad_block_mask, pad_inject_mask,
                                               &cmd, has_rpc ? &rpc_out : NULL, next_seq)) {
                    cmd_seq = next_seq;
                } else if (sending) {
                    if (rt.spawn.phase != SPAWN_IDLE)
                        memset(&rt.spawn, 0, sizeof(rt.spawn));
                    if (rt.max_stats.active)
                        max_stats_finish(&rt, "game command failed");
                    else
                        announce("Couldn't send the game command");
                    rt.ui_force_push = true;
                }

                if (rt.phone_obj != 0u && (pout.ui_dirty || rt.ui_force_push)) {
                    PhoneAppInput pin_now = build_phone_input(&rt, on_home, shared.pad.buttons,
                                                              shared.now_us, VCHEAT_ID_NONE, VEHICLE_ID_NONE);
                    uint32_t ccnt = 0u;
                    uint32_t pcnt = 0u;
                    uint32_t scnt = phone_app_build_ui(&rt.app, &pin_now, ui_circles, &ccnt,
                                                       ui_polys, &pcnt, ui_slots);
                    rt.ui_force_push = !ps5_injector_write_phone_ui(
                        &sess, rt.phone_obj, rt.phone_gen, rt.home_child_idx, pout.hide_native_label,
                        ui_circles, ccnt, ui_polys, pcnt, ui_slots, scnt, ++rt.render_seq);
                }
            }

            max_stats_poll(&rt);
            http.log_ring = g_log_buf;
            http.log_ring_len = g_log_len;
            phone_http_tick(&http);
            sleep_ms(4u);
        }

        rt.sess = NULL;
        rt.attached = false;
        if (rt.max_stats.active)
            max_stats_finish(&rt, "GTA VI closed before it finished");
        if (g_stop || http.shutdown_requested) {
            if (ps5_injector_process_alive(&sess)) {
                if (rt.unlock_cache.active &&
                    !ps5_injector_set_cheat_unlock(&sess, &rt.unlock_cache, false, NULL, 0))
                    plog("Unlock restore incomplete during shutdown");
                if (rt.direct_cf_applying) {
                    rt.direct_cf_preset = 0;
                    step_direct_color_filter(&rt, &sess);
                }
            }
            ps5_injector_detach(&sess);
        } else {
            plog("GTA VI exited. Returning to standby.");
            // Never carry requests, flags, pointers or pad state into the next game.
            // Keep a finished job long enough to deliver a pending HTTP response.
            PlayerMaxStatsResult result = rt.max_stats.res;
            memset(&rt, 0, sizeof(rt));
            rt.max_stats.res = result;
            phone_app_init(&rt.app);
            vanilla_seq_init(&rt.seq);
            addons_init(&rt.addons);
            rt.direct_cf_strength = 10;
            rt.last_native_selected = rt.home_child_idx = rt.last_child0_children = -1;
        }
    }

    phone_http_close(&http);
    if (g_log_fp)
        fclose(g_log_fp);
    close(lock_fd);
    return 0;
}
