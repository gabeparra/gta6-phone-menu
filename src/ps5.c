#include "addons.h"
#include "cave_ipc.h"
#include "gta6_offsets.h"
#include "garage.h"
#include "creator_host.h"
#include "http_server.h"
#include "phone_app.h"
#include "player_stats.h"
#include "ps5_injector.h"
#include "ps5_addons.h"
#include "ps5_stream_world.h"
#include "stream_trigger.h"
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
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define DATA_DIR  "/data/gta6-phone-menu"
#define GARAGE_PATH DATA_DIR "/garage.json"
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
    GarageCar finish_car;
    unsigned finish_op;
    uint32_t launch_seq;
    bool cancelled;
    uint16_t vehicle_id;
    uint64_t hash;
    const char *name;
    bool is_aircraft;
    uint64_t start_us;
    uint32_t rpc_seq;
    // Post-spawn ground settle (drops newly spawned vehicles cleanly onto wheels):
    bool settle_active, settle_position;
    char tag_label[48];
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

    StreamEffects stream;
    Ps5StreamWorld ps5_world;
    bool stream_world_bound;
    bool stream_world_has_script;
    uint64_t plane_hint_second;
    uint64_t last_fly_poll_us;
    uint64_t last_phys_poll_us;
    uint64_t last_patch_poll_us;
    NativeAddons native;
    uint64_t last_phys_scan_us;

    uint64_t ui_block_addr;
    uint64_t phone_obj;
    uint64_t phone_movie;
    uint32_t phone_gen;
    HudCandidates hud;
    uint32_t hud_seq;
    bool nametags_enabled, overlay_enabled;
    uint64_t last_legacy_poll_us;
    uint32_t render_seq;
    uint32_t last_root_ok;
    uint32_t last_created;
    uint32_t last_render_count;
    int32_t last_child0_children;
    PhoneHome home;
    bool pause_map;
    uint32_t map_returns;
    uint32_t home_changes;
    uint32_t home_gaps;
    uint32_t movie_recoveries;
    uint16_t pending_http_cheat_id;
    uint16_t pending_http_vehicle_id;
    char pending_vehicle_tag[48];
    Garage garage;
    CreatorHost creators;
    bool garage_ok, monitor_sandbox, finish_pending;
    uint32_t garage_seq, garage_slot, launch_seen, pending_launch;
    uint64_t launch_after_us;
    unsigned pending_finish;
    GarageCar pending_car;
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
    bool ui_conflict;
    bool in_gameplay;
    bool ui_force_push;
    uint32_t last_ped_handle;
    PhonePowerState powers;
    bool local_powers;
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

#ifndef PHONE_MENU_VERSION
#define PHONE_MENU_VERSION "0.5"
#endif

static void announce(const char *fmt, ...)
{
    Notice notice;
    memset(&notice, 0, sizeof(notice));
    char body[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    snprintf(notice.message, sizeof(notice.message), "GTA VI Phone Menu v" PHONE_MENU_VERSION " | %s", body);
    // The on-screen pairing code must stay out of the log ring, file and console.
    char *pin = strstr(body, " | PIN: ");
    if (pin) *pin = '\0';
    plog("NOTIFY [v" PHONE_MENU_VERSION "]: %s", body);
    sceKernelSendNotificationRequest(0, &notice, sizeof(notice), 0);
}

static bool set_stream_mode(PhoneRuntime *rt, bool enabled, uint64_t now)
{
    bool was_enabled = rt->stream.remote;
    if (!stream_set_remote(&rt->stream, enabled, now)) return false;
    if (enabled && !was_enabled)
        announce("Streamer Mode ON | PIN: %s", rt->stream.pairing_pin);
    rt->ui_force_push = true;
    phone_app_mark_dirty(&rt->app);
    return true;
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
    PhoneRuntime *rt = ctx;
    if (!rt) {
        int n = snprintf(out, cap, "{\"attached\":false,\"pin_required\":false,\"active_effects\":[]}\n");
        return n > 0 && (size_t)n < cap ? (size_t)n : 0;
    }
    char stream[224], addons[1024];
    if (!addons_status_json(&rt->addons, addons, sizeof(addons))) return 0;
    if (!stream_status_json(&rt->stream, stream, sizeof(stream))) return 0;
    int prefix = snprintf(out, cap,
        "{\"mod\":\"gta6-phone-menu\",\"version\":\"" PHONE_MENU_VERSION "\",\"attached\":%s,\"in_gameplay\":%s,"
        "\"pin_required\":%s,\"ui_conflict\":%s,\"phone_open\":%s,\"app_open\":%s,\"page\":%d,\"page_title\":\"%s\","
        "\"vehicle_count\":%d,\"vehicle_categories\":%d,"
        "\"direct_toggles\":%" PRIu32 ",\"direct_cf\":%d,"
        "\"save_guard_enabled\":%s,\"save_guard_clears\":%" PRIu32 ","
        "\"cheat_unlock_enabled\":%s,\"cheat_unlock_count\":%" PRIu32 ","
        "\"nametags_enabled\":%s,\"overlay_enabled\":%s,\"stream\":%s,"
        "\"addons\":%s,"
        "\"hook_calls\":%" PRIu64,
        rt->attached ? "true" : "false",
        rt->in_gameplay ? "true" : "false",
        rt->stream.pairing_pin[0] ? "true" : "false",
        rt->ui_conflict ? "true" : "false",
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
        rt->nametags_enabled ? "true" : "false", rt->overlay_enabled ? "true" : "false", stream,
        addons,
        rt->hook_calls);
    // A failed refresh can leave a partial copy in the working buffer.
    // Pass NULL to label the result stale, retaining any host scene timer.
    const StreamIpcBlock *snapshot = NULL;
    if (rt->attached && rt->stream_world_has_script && ps5_stream_refresh(&rt->ps5_world))
        snapshot = &rt->ps5_world.snap;
    return stream_finish_status(&rt->stream, snapshot, monotonic_us() / 1000, out, cap, prefix);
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
        "\"child0_children\":%" PRId32 ",\"acq_calls\":%" PRIu64 ","
        "\"pause_map\":%s,\"map_returns\":%" PRIu32 ","
        "\"home_apps\":%d,\"home_changes\":%" PRIu32 ",\"home_gaps\":%" PRIu32 ","
        "\"movie_recoveries\":%" PRIu32 "}\n",
        rt->app.phone_open ? "true" : "false",
        rt->app.on_home_screen ? "true" : "false",
        rt->app.app_open ? "true" : "false",
        rt->app.icon_focused ? "true" : "false",
        rt->app.depth,
        (int)phone_app_current_page(&rt->app),
        phone_app_current_param(&rt->app),
        phone_app_selected_row(&rt->app),
        phone_app_scroll_top(&rt->app),
        rt->home.selected,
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
        rt->last_acq_calls,
        rt->pause_map ? "true" : "false",
        rt->map_returns,
        rt->home.app_count,
        rt->home_changes,
        rt->home_gaps,
        rt->movie_recoveries);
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
        if (val && (!rt->attached || !rt->app.phone_open || !rt->app.on_home_screen || rt->pause_map))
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
            (rt->spawn.settle_active && rt->spawn.finish_op) || rt->finish_pending ||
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
            rt->pending_vehicle_tag[0] = 0;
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

static bool stream_plane(void *ctx)
{
    return http_cmd(ctx, "vehicle", FX_PLANE_ID);
}

static bool stream_op_read_mem(void *ctx, uint64_t va, void *dst, size_t len)
{
    const PhoneRuntime *rt = (const PhoneRuntime *)ctx;
    return rt && rt->sess && ps5_injector_read_mem(rt->sess, va, dst, len);
}

static bool stream_op_write_mem(void *ctx, uint64_t va, const void *src, size_t len)
{
    const PhoneRuntime *rt = (const PhoneRuntime *)ctx;
    return rt && rt->sess && ps5_injector_write_mem(rt->sess, va, src, len);
}

static bool stream_op_read_snap_seq(void *ctx, uint32_t *seq)
{
    const PhoneRuntime *rt = ctx;
    return rt && rt->sess && rt->sess->stream_block_addr &&
           ps5_injector_read_mem(rt->sess, rt->sess->stream_block_addr + offsetof(StreamIpcBlock, snap_seq),
                                 seq, sizeof(*seq));
}

static bool stream_op_read_ipc(void *ctx, StreamIpcBlock *out)
{
    const PhoneRuntime *rt = (const PhoneRuntime *)ctx;
    return rt && rt->sess && ps5_injector_read_stream_ipc(rt->sess, out);
}

static bool stream_op_write_ipc_range(void *ctx, size_t offset, const void *src, size_t len)
{
    const PhoneRuntime *rt = (const PhoneRuntime *)ctx;
    return rt && rt->sess && ps5_injector_write_stream_ipc_range(rt->sess, offset, src, len);
}

static bool stream_op_lookup_model(void *ctx, uint64_t model_hash, uint32_t *out_idx)
{
    const PhoneRuntime *rt = (const PhoneRuntime *)ctx;
    return rt && rt->sess && ps5_injector_lookup_model(rt->sess, model_hash, out_idx);
}

static void stream_op_retry_pause(void *ctx)
{
    (void)ctx;
    usleep(750u);
}

static bool stream_want_scan(const PhoneRuntime *rt)
{
    if (!rt || !rt->attached || !rt->in_gameplay || rt->pause_map)
        return false;
    if (rt->addons.fly.builtin && rt->addons.fly.npc_float && rt->addons.fly.in_vehicle) return true;
    if (rt->stream.remote || rt->stream.active == FX_METEORS || rt->stream.active == FX_VORTEX)
        return true;
    return rt->app.app_open && phone_app_current_page(&rt->app) == PHONE_PAGE_STREAM;
}

static void stream_bind_live_world(PhoneRuntime *rt, bool has_script_hook)
{
    if (!rt || !rt->sess || rt->stream.active || rt->stream.remote)
        return;
    if (rt->stream_world_bound && rt->stream_world_has_script == has_script_hook)
        return;
    Ps5StreamOps ops = {
        .ctx = rt,
        .eboot_base = rt->sess->eboot_base,
        .read_mem = stream_op_read_mem,
        .write_mem = stream_op_write_mem,
        .read_snap_seq = stream_op_read_snap_seq,
        .read_ipc = stream_op_read_ipc,
        .write_ipc_range = stream_op_write_ipc_range,
        .lookup_model = stream_op_lookup_model,
        .retry_pause = stream_op_retry_pause
    };
    ps5_stream_world_init(&rt->ps5_world, &ops, has_script_hook);
    if (stream_bind(&rt->stream, &rt->ps5_world.host)) {
        rt->stream_world_bound = true;
        rt->stream_world_has_script = has_script_hook;
        if (has_script_hook && !ps5_stream_world_overlay_enabled(&rt->ps5_world, rt->overlay_enabled))
            plog("Could not sync HUD overlay setting");
        rt->ui_force_push = true;
        phone_app_mark_dirty(&rt->app);
        plog("Stream Effects bound: supported=%" PRIu32 " script_hook=%d",
             rt->stream.supported, has_script_hook ? 1 : 0);
    }
}

static void load_creator_files(PhoneRuntime *rt)
{
    creator_init(&rt->creators, DATA_DIR "/props.json", DATA_DIR "/teleports.json");
    if (!rt->creators.builds_ok) plog("Builds unavailable. Check props.json and its .bad backup");
    if (!rt->creators.locations_ok) plog("Locations unavailable. Check teleports.json and its .bad backup");
    rt->garage_ok = garage_load(&rt->garage, GARAGE_PATH);
    if (!rt->garage_ok) plog("Garage file invalid or unreadable, refusing to overwrite it");
}

static void cancel_sandbox_spawn(PhoneRuntime *rt)
{
    if (rt->pending_finish) rt->pending_http_vehicle_id = VEHICLE_ID_NONE;
    if (rt->spawn.finish_op && rt->spawn.phase != SPAWN_IDLE &&
        rt->spawn.phase < SPAWN_WAIT_EXEC) rt->spawn.cancelled = true;
    rt->pending_finish = rt->spawn.finish_op = 0;
}

static void reset_power_ui(PhoneRuntime *rt)
{
    memset(&rt->powers, 0, sizeof(rt->powers));
    rt->local_powers = false;
    rt->pending_vehicle_tag[0] = rt->spawn.tag_label[0] = 0;
    rt->creators.pending = false;
    cancel_sandbox_spawn(rt);
    rt->garage_slot = 0;
    rt->finish_pending = false;
    rt->monitor_sandbox = false;
}

static size_t http_stream(void *ctx, const char *id, char *out, size_t cap)
{
    PhoneRuntime *rt = ctx;
    if (*id && strcmp(id, "clear") && (rt->seq.phase != VSEQ_IDLE || rt->spawn.phase != SPAWN_IDLE ||
        rt->max_stats.active || rt->pending_http_cheat_id || rt->pending_http_vehicle_id)) return 0;
    if (!rt->stream.remote || !rt->attached || !rt->in_gameplay ||
        rt->ui_conflict || rt->pause_map) return 0;
    if (rt->stream_world_bound)
        ps5_stream_world_sync(&rt->ps5_world, stream_want_scan(rt), true);
    uint32_t stop = rt->ps5_world.clear_seq;
    size_t n = stream_request(&rt->stream, id, monotonic_us() / 1000, stream_plane, rt, out, cap);
    if (rt->stream_world_bound)
        ps5_stream_world_flush_frame(&rt->ps5_world);
    if (stop != rt->ps5_world.clear_seq) reset_power_ui(rt);
    if (n && *id) {
        rt->ui_force_push = true;
        phone_app_mark_dirty(&rt->app);
    }
    return n;
}

static bool trigger_spawn_vehicle(void *ctx, int id, const char *tag)
{
    PhoneRuntime *rt = ctx;
    if (!http_cmd(ctx, "vehicle", id)) return false;
    if (tag && rt->nametags_enabled)
        snprintf(rt->pending_vehicle_tag, sizeof(rt->pending_vehicle_tag), "%s",
                 *tag ? tag : vehicle_by_id((uint16_t)id)->name);
    return true;
}

static bool trigger_nametags(void *ctx, bool enabled)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->stream_world_has_script ||
        !ps5_stream_world_nametags(&rt->ps5_world, enabled)) return false;
    rt->nametags_enabled = enabled;
    if (!enabled) rt->pending_vehicle_tag[0] = rt->spawn.tag_label[0] = 0;
    return true;
}

static bool trigger_paint_vehicle(void *ctx, uint32_t paint_hash)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound && ps5_stream_world_paint_vehicle(&rt->ps5_world, paint_hash);
}

static bool trigger_set_weather(void *ctx, uint32_t weather_hash, uint32_t duration_ms)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound &&
           ps5_stream_world_set_weather_hash(&rt->ps5_world, weather_hash, duration_ms);
}

static bool trigger_despawn_vehicle(void *ctx)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->stream_world_bound || rt->pending_http_vehicle_id ||
        rt->spawn.phase != SPAWN_IDLE || rt->spawn.finish_op || rt->finish_pending ||
        !ps5_stream_world_despawn_vehicle(&rt->ps5_world, 0u)) return false;
    // A queued settle would move the same car after the delete.
    rt->spawn.settle_active = false;
    rt->spawn.settle_handle = 0;
    rt->spawn.tag_label[0] = 0;
    return true;
}

static bool trigger_hud_toast(void *ctx, const char *text, float duration_sec)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound && ps5_stream_world_hud_toast(&rt->ps5_world, text, duration_sec);
}

static bool trigger_hud_overlay_toggle(void *ctx, bool enabled)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->stream_world_has_script ||
        !ps5_stream_world_overlay_enabled(&rt->ps5_world, enabled)) return false;
    rt->overlay_enabled = enabled;
    return true;
}

static bool trigger_hud_overlay_show(void *ctx, const StreamOverlayBanner *banner)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->overlay_enabled && rt->stream_world_has_script &&
           ps5_stream_world_hud_overlay(&rt->ps5_world, banner->text, banner->font_size,
                                        banner->pos, banner->duration_sec);
}

static bool trigger_super_jump(void *ctx, float height_m, uint32_t duration_ms, bool instant)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound &&
           ps5_stream_world_super_jump(&rt->ps5_world, height_m, duration_ms, instant);
}

static bool trigger_spawn_bodyguard(void *ctx, const char *donor_name)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound && ps5_stream_world_spawn_bodyguard(&rt->ps5_world, donor_name);
}

static bool trigger_despawn_bodyguards(void *ctx)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound && ps5_stream_world_despawn_bodyguards(&rt->ps5_world);
}

static bool trigger_set_wanted(void *ctx, int stars)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->stream_world_bound) return false;
    rt->powers.never_wanted = false;
    return ps5_stream_world_set_wanted(&rt->ps5_world, stars);
}

static bool trigger_never_wanted(void *ctx, uint32_t duration_ms, bool permanent)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->stream_world_bound) return false;
    rt->powers.never_wanted = permanent || duration_ms > 0u;
    return ps5_stream_world_never_wanted(&rt->ps5_world, duration_ms, permanent);
}

static bool trigger_set_time(void *ctx, int hour, int minute, int freeze_mode)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->stream_world_bound) return false;
    rt->powers.time_freeze = (freeze_mode == 1);
    return ps5_stream_world_set_time(&rt->ps5_world, hour, minute, freeze_mode);
}

static bool trigger_no_ragdoll(void *ctx, uint32_t duration_ms, bool permanent)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->stream_world_bound) return false;
    rt->powers.no_ragdoll = permanent || duration_ms > 0u;
    return ps5_stream_world_no_ragdoll(&rt->ps5_world, duration_ms, permanent);
}

static bool trigger_rainbow_car(void *ctx, uint32_t duration_ms, bool permanent)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->stream_world_bound) return false;
    rt->powers.rainbow_car = permanent || duration_ms > 0u;
    return ps5_stream_world_rainbow_car(&rt->ps5_world, duration_ms, permanent);
}

static bool trigger_veh_impulse(void *ctx, bool upward, float value)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound && ps5_stream_world_vehicle_impulse(&rt->ps5_world, upward, value);
}

static bool trigger_launch_traffic(void *ctx, float vz)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound && ps5_stream_world_launch_traffic(&rt->ps5_world, vz);
}

static bool trigger_skydive(void *ctx, float height_m)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound && ps5_stream_world_skydive(&rt->ps5_world, height_m);
}

static bool trigger_tp_waypoint(void *ctx)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound && ps5_stream_world_tp_waypoint(&rt->ps5_world);
}

static bool trigger_heal_player(void *ctx)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->in_gameplay || !rt->last_ped_handle) return false;
    return rpc_push(&rt->rpc_q, GTA6_RVA_HEALTH_RESTORE, rt->last_ped_handle, 0, 0, 0, 0, 0, 0, 0);
}

static bool trigger_creator(void *ctx, CreatorAction op, unsigned value, const char *text)
{
    PhoneRuntime *rt = ctx;
    return rt && rt->stream_world_bound && rt->stream_world_has_script &&
           creator_submit(&rt->creators, &rt->ps5_world, op, value, text, true);
}

static void phone_creator(PhoneRuntime *rt, CreatorAction op, unsigned value)
{
    if (op == CREATOR_ALLOW_PROPS || op == CREATOR_ALLOW_TP) {
        if (!creator_gate(&rt->creators, &rt->ps5_world, &rt->stream, op, value != 0))
            announce("Locked. Use Emergency Stop to cancel the pending request");
    } else if (!creator_submit(&rt->creators, &rt->ps5_world, op, value, "Thanks for watching!", false))
        announce("Busy, empty slot or unavailable");
    else if (op == CREATOR_DELETE_BUILD || op == CREATOR_DELETE_POINT) announce("Slot deleted");
    else if (op == CREATOR_CLEAR) announce("Clearing tracked props");
}

static bool trigger_power(void *ctx, StreamPower id, uint32_t ms, uint32_t value)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->stream_world_bound || !rt->stream_world_has_script) return false;
    Ps5StreamWorld *w = &rt->ps5_world;
    if (id == SP_SWAP_ANIMAL || id == SP_POSSESS_NEAREST || id == SP_RESTORE_PROTAGONIST)
        return ps5_stream_avatar(w, &rt->stream, id, ms, value, monotonic_us() / 1000);
    if (id == SP_SPAWN_GARAGE_CAR) {
        const VehicleEntry *v = garage_vehicle(&rt->garage, value);
        if (!rt->garage_ok || !v || rt->garage_slot || rt->spawn.settle_active ||
            !http_cmd(rt, "vehicle", v->id)) return false;
        rt->pending_car = rt->garage.cars[value - 1];
        rt->pending_finish = GARAGE_APPLY;
        return true;
    }
    if (id == SP_SYNC_CLOCK) {
        time_t now = time(NULL);
        struct tm local;
        if (now == (time_t)-1 || !localtime_r(&now, &local)) return false;
        value = (uint32_t)(local.tm_hour * 60 + local.tm_min);
    }
    if ((id == SP_NIGHT_VISION || id == SP_SCREEN_GRADING) && ms &&
        (rt->direct_cf_applying || rt->direct_cf_preset ||
         (rt->addons.vip.has_owntog_cf && rt->addons.vip.cf_preset))) return false;
    if (!ps5_stream_world_power(w, id, ms, value)) return false;
    if (id == SP_SYNC_CLOCK) {
        rt->powers.time_freeze = false;
        rt->direct_toggles_mask &= ~VTOG_FREEZE_TIME;
    }
    if (id == SP_FREE_CAM || id == SP_VEHICLE_GUN) {
        rt->monitor_sandbox = true;
        if (id == SP_VEHICLE_GUN) rt->launch_seen = w->snap.aim.launch_seq;
    }
    return true;
}

// Reconcile the switches after a timed effect ends without an explicit stop.
static void poll_legacy_switches(PhoneRuntime *rt, PhonePageId page, uint64_t now)
{
    if (!rt->app.app_open || (page != PHONE_PAGE_POWERS_SELF && page != PHONE_PAGE_POWERS_VEH &&
                              page != PHONE_PAGE_STREAM) ||
        now - rt->last_legacy_poll_us < 250000) return;
    rt->last_legacy_poll_us = now;
    const StreamIpcBlock *b = &rt->ps5_world.snap;
    PhonePowerState *p = &rt->powers;
    if (page == PHONE_PAGE_STREAM) {
        if (rt->stream_world_has_script && !ps5_stream_refresh(&rt->ps5_world)) return;
        unsigned count = stream_active_count(&rt->stream, rt->stream_world_has_script ? b : NULL, now / 1000);
        if (count != p->active_count) {
            p->active_count = count;
            phone_app_mark_dirty(&rt->app);
        }
        return;
    }
    if (!ps5_stream_refresh(&rt->ps5_world) || b->cmd_seq != b->cmd_ack) return;
    bool wanted = b->never_wanted_deadline_us > b->script_us;
    bool ragdoll = b->no_ragdoll_deadline_us > b->script_us;
    bool rainbow = b->rainbow_deadline_us > b->script_us;
    int tier = b->sjump_deadline_us > b->script_us ? p->super_jump_tier : 0;
    if (p->never_wanted == wanted && p->no_ragdoll == ragdoll &&
        p->rainbow_car == rainbow && p->super_jump_tier == tier) return;
    p->never_wanted = wanted;
    p->no_ragdoll = ragdoll;
    p->rainbow_car = rainbow;
    p->super_jump_tier = tier;
    phone_app_mark_dirty(&rt->app);
}

// File access and vehicle streaming stay on the daemon thread. The script
// thread only handles a specific vehicle and publishes a completed snapshot.
static void poll_sandbox(PhoneRuntime *rt, uint64_t now)
{
    Ps5StreamWorld *w = &rt->ps5_world;
    if ((!rt->monitor_sandbox && !rt->garage_slot && !rt->finish_pending) || !ps5_stream_refresh(w)) return;
    const StreamIpcBlock *b = &w->snap;
    if (rt->finish_pending && b->garage.ack == rt->garage_seq) {
        if (!b->garage.ok) announce("Vehicle ready, customization unavailable");
        rt->finish_pending = false;
    }
    if (rt->garage_slot && b->garage.ack == rt->garage_seq) {
        unsigned slot = rt->garage_slot;
        rt->garage_slot = 0;
        Garage next = rt->garage;
        if (b->garage.ok && garage_set(&next, slot, b->garage.car) && garage_save(&next, GARAGE_PATH)) {
            rt->garage = next;
            announce("Saved %s in slot %u", garage_vehicle(&next, slot)->name, slot);
            phone_app_mark_dirty(&rt->app);
        } else announce("Could not save slot %u", slot);
    }
    bool free_cam = b->powers[SP_FREE_CAM].deadline_us != 0;
    if (free_cam != rt->powers.free_cam) {
        rt->powers.free_cam = free_cam;
        phone_app_mark_dirty(&rt->app);
    }
    bool firing = b->powers[SP_VEHICLE_GUN].deadline_us != 0;
    if ((!firing || !b->aim.shots) &&
        (rt->pending_finish == GARAGE_LAUNCH || rt->spawn.finish_op == GARAGE_LAUNCH))
        cancel_sandbox_spawn(rt);
    rt->monitor_sandbox = free_cam || firing ||
        b->powers[SP_FREE_CAM].ack != b->requests[SP_FREE_CAM].seq ||
        b->powers[SP_VEHICLE_GUN].ack != b->requests[SP_VEHICLE_GUN].seq;
    if (rt->launch_seen != b->aim.launch_seq) {
        rt->launch_seen = b->aim.launch_seq;
        // Use the existing catalog and stream queue. Drop busy shots, never
        // accumulate a backlog or launch the player's own vehicle.
        const VehicleEntry *v = vehicle_by_id(5);
        if (firing && b->aim.shots && !rt->garage_slot && !rt->spawn.settle_active && now >= rt->launch_after_us &&
            v && v->hash == UINT64_C(0x2c2aed8cdc208c27) && http_cmd(rt, "vehicle", v->id)) {
            rt->pending_finish = GARAGE_LAUNCH;
            rt->pending_launch = rt->launch_seen;
            rt->pending_car = (GarageCar){v->hash, 0, 0};
            rt->launch_after_us = now + 4000000;
        }
    }
}

static void poll_flying_cars_addon(PhoneRuntime *rt)
{
    FlyingCarsAddon before = rt->addons.fly;
    native_flight_poll(&rt->native, ps5_flight_owned_elsewhere(rt->sess));
    if (before.builtin && rt->native.external_flight) ps5_flight_release(rt->sess);
    if (memcmp(&before, &rt->addons.fly, sizeof(before))) rt->ui_force_push = true;
}

static void poll_physique_addon(PhoneRuntime *rt)
{
    PhysiqueAddon before = rt->addons.phys;
    NativeAddons *n = &rt->native;
    native_physique_poll(n);
    if (!n->external_phys && n->phys && !n->phys->attached) {
        ps5_physique_attach(rt->sess, n->phys);
        rt->last_phys_scan_us = 0;
        native_physique_sync(n);
    }
    if (memcmp(&before, &rt->addons.phys, sizeof(before))) rt->ui_force_push = true;
}

static void scan_physique(PhoneRuntime *rt, uint64_t now)
{
    PhysApp *app = rt->native.phys;
    if (!app || !app->attached || rt->native.external_phys || !rt->in_gameplay ||
        rt->pause_map || app->heap.slot_count || rt->addons.phys.modified_entries ||
        rt->addons.fly.enabled || rt->stream.active ||
        (rt->last_phys_scan_us && now - rt->last_phys_scan_us < 30000000u)) return;
    if (rt->stream_world_has_script &&
        (!ps5_stream_refresh(&rt->ps5_world) || !native_physique_ready(&rt->ps5_world.snap))) return;
    rt->last_phys_scan_us = now;
    const PhysAutoScan *a = phys_app_autoscan(app);
    plog("Physique: %u verified clusters, %u slots in %u ms %s",
         a->verified_clusters, a->float_slots, a->elapsed_ms, a->error);
    native_physique_sync(&rt->native);
    rt->ui_force_push = true;
}

static int http_addon(void *ctx, const char *method, const char *path, char *out, size_t cap)
{
    PhoneRuntime *rt = ctx;
    bool write = strcmp(method, "GET") != 0;
    if (write && (!rt->attached || !rt->in_gameplay || rt->pause_map || rt->ui_conflict) &&
        strcmp(path, "/flight/toggle/flight/0") && strcmp(path, "/physique/reset")) return 409;
    int code = native_addon_request(&rt->native, method, path, out, cap);
    if (write) {
        if (rt->addons.fly.builtin && !rt->addons.fly.enabled) ps5_flight_release(rt->sess);
        rt->ui_force_push = true;
        phone_app_mark_dirty(&rt->app);
    }
    return code;
}

static bool addon_command(void *ctx, bool flight, const char *path)
{
    PhoneRuntime *rt = ctx;
    char target[192], body[4096];
    int len = snprintf(target, sizeof(target), "%s%s", flight ? "/flight" : "/physique", path);
    return len > 0 && (size_t)len < sizeof(target) &&
           http_addon(rt, flight ? "PUT" : "POST", target, body, sizeof(body)) == 200;
}

static bool send_flying_cars_put(PhoneRuntime *rt, const char *path)
{
    bool ok = addon_command(rt, true, path);
    if (!ok) announce("Flying Cars: Couldn't confirm the change");
    return ok;
}

static bool send_physique_post(PhoneRuntime *rt, const char *path)
{
    bool ok = addon_command(rt, false, path);
    if (!ok) announce("Physique: Couldn't confirm the change");
    return ok;
}

static size_t http_trigger_catalog(void *ctx, char *out, size_t cap)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->stream.remote || !rt->attached || !rt->in_gameplay ||
        rt->ui_conflict || rt->pause_map) return 0;
    return stream_trigger_catalog_json(&rt->stream, rt->stream_world_has_script, out, cap);
}

static size_t http_trigger(void *ctx, const char *json_body, char *out, size_t cap)
{
    PhoneRuntime *rt = ctx;
    if (!rt->stream.remote || !rt->attached || !rt->in_gameplay ||
        rt->ui_conflict || rt->pause_map) return 0;
    if (rt->stream_world_bound)
        ps5_stream_world_sync(&rt->ps5_world, stream_want_scan(rt), true);
    StreamTriggerOps ops = {
        .ctx = rt,
        .spawn_vehicle = trigger_spawn_vehicle,
        .nametags = trigger_nametags,
        .paint_vehicle = trigger_paint_vehicle,
        .set_weather = trigger_set_weather,
        .despawn_vehicle = trigger_despawn_vehicle,
        .hud_toast = trigger_hud_toast,
        .hud_overlay_show = trigger_hud_overlay_show,
        .hud_overlay_toggle = trigger_hud_overlay_toggle,
        .super_jump = trigger_super_jump,
        .spawn_bodyguard = trigger_spawn_bodyguard,
        .despawn_bodyguards = trigger_despawn_bodyguards,
        .set_wanted = trigger_set_wanted,
        .never_wanted = trigger_never_wanted,
        .set_time = trigger_set_time,
        .no_ragdoll = trigger_no_ragdoll,
        .rainbow_car = trigger_rainbow_car,
        .vehicle_impulse = trigger_veh_impulse,
        .launch_traffic = trigger_launch_traffic,
        .skydive = trigger_skydive,
        .tp_waypoint = trigger_tp_waypoint,
        .heal_player = trigger_heal_player,
        .addon = addon_command,
        .creator = trigger_creator,
        .power = trigger_power
    };
    uint32_t stop = rt->ps5_world.clear_seq;
    size_t n = stream_trigger_dispatch(&rt->stream, &ops, monotonic_us() / 1000,
                                       stream_plane, rt, json_body, out, cap);
    if (stop != rt->ps5_world.clear_seq) reset_power_ui(rt);
    if (rt->stream_world_bound)
        ps5_stream_world_flush_frame(&rt->ps5_world);
    if (n) {
        rt->ui_force_push = true;
        phone_app_mark_dirty(&rt->app);
    }
    return n;
}

#ifdef PHONE_DEBUG_HTTP
// Use -1 for a permanent switch, zero for off and positive milliseconds while active.
static int64_t remaining_ms(uint64_t end, uint64_t now)
{
    if (end == UINT64_MAX) return -1;
    return end > now ? (int64_t)((end - now - 1) / 1000 + 1) : 0;
}

// Hardware bring-up diagnostics. "" dumps what the script hook last reported; "peek/<hex rva>/<len>" hex-dumps
// up to 256 bytes of the game image at eboot_base + rva; "allow" turns on Allow stream and both module
// switches. Compiled out of release builds.
static size_t http_debug(void *ctx, const char *query, char *out, size_t cap)
{
    PhoneRuntime *rt = ctx;
    if (!rt || !rt->sess || !rt->attached) return 0;
    size_t n = 0;
#define DBG(...) do { int w_ = snprintf(out + n, cap - n, __VA_ARGS__); \
                      if (w_ < 0 || (size_t)w_ >= cap - n) return 0; n += (size_t)w_; } while (0)
    if (!strcmp(query, "allow")) {
        // Bring-up shortcut for the three in-game consent switches, so a reload does not need the phone.
        bool ok = set_stream_mode(rt, true, monotonic_us() / 1000);
        if (ok) rt->stream.allow_remote_props = rt->stream.allow_remote_teleports = true;
        DBG("{\"allow\":%s}\n", ok ? "true" : "false");
        return n;
    }
    if (!strncmp(query, "peekva/", 7)) {
        char *end = NULL;
        unsigned long long va = strtoull(query + 7, &end, 16);
        unsigned long len = (end && *end == '/') ? strtoul(end + 1, NULL, 10) : 64;
        uint8_t buf[512];
        if (!len || len > sizeof(buf)) len = sizeof(buf);
        bool ok = va >= 0x10000 && ps5_injector_read_mem(rt->sess, va, buf, len);
        DBG("{\"va\":\"0x%llx\",\"len\":%lu,\"ok\":%s,\"hex\":\"", va, len, ok ? "true" : "false");
        for (unsigned long i = 0; ok && i < len; ++i) DBG("%02x", buf[i]);
        DBG("\"}\n");
        return n;
    }
    if (!strncmp(query, "peek/", 5)) {
        char *end = NULL;
        unsigned long long rva = strtoull(query + 5, &end, 16);
        unsigned long len = (end && *end == '/') ? strtoul(end + 1, NULL, 10) : 64;
        uint8_t buf[256];
        if (!len || len > sizeof(buf)) len = sizeof(buf);
        bool ok = ps5_injector_read_mem(rt->sess, rt->sess->eboot_base + rva, buf, len);
        DBG("{\"rva\":\"0x%llx\",\"len\":%lu,\"ok\":%s,\"hex\":\"", rva, len, ok ? "true" : "false");
        for (unsigned long i = 0; ok && i < len; ++i) DBG("%02x", buf[i]);
        DBG("\"}\n");
        return n;
    }
    if (!strcmp(query, "physique")) {
        // Report only a comparison count, with no addresses or raw game bytes.
        PhysApp *app = rt->native.phys;
        if (!app || !app->attached) return 0;
        unsigned compared = 0, matched = 0;
        for (uint32_t i = 0; i < app->journal.count && compared < 32u; ++i) {
            const PhysJournalEntry *e = &app->journal.e[i];
            uint32_t current;
            if (!e->active) continue;
            ++compared;
            if (app->mem.read(app->mem.ctx, e->addr, &current, sizeof(current)) && current == e->written)
                ++matched;
        }
        DBG("{\"compared\":%u,\"matched\":%u}\n", compared, matched);
        return n;
    }
    static StreamIpcBlock b;
    if (!ps5_stream_read_snapshot(&rt->ps5_world, &b) || (b.banner.seq & 1u)) return 0;
    uint32_t wcount = 0, wcur_hash = 0, wnext_hash = 0;
    int32_t wcur = -1, wnext = -1;
    uint64_t wtable = 0, base = rt->sess->eboot_base;
    bool w1 = ps5_injector_read_mem(rt->sess, base + GTA6_RVA_WEATHER_TABLE_COUNT, &wcount, sizeof(wcount));
    bool w2 = ps5_injector_read_mem(rt->sess, base + GTA6_RVA_WEATHER_TABLE_PTR, &wtable, sizeof(wtable));
    bool w3 = ps5_injector_read_mem(rt->sess, base + GTA6_RVA_WEATHER_CUR_IDX, &wcur, sizeof(wcur));
    bool w4 = ps5_injector_read_mem(rt->sess, base + GTA6_RVA_WEATHER_NEXT_IDX, &wnext, sizeof(wnext));
    bool w5 = w2 && wtable >= 0x100000 && wcur >= 0 && wcur < 256 &&
              ps5_injector_read_mem(rt->sess, wtable + (uint64_t)wcur * GTA6_WEATHER_ENTRY_STRIDE, &wcur_hash, 4);
    bool w6 = w2 && wtable >= 0x100000 && wnext >= 0 && wnext < 256 &&
              ps5_injector_read_mem(rt->sess, wtable + (uint64_t)wnext * GTA6_WEATHER_ENTRY_STRIDE, &wnext_hash, 4);
    DBG("{\"debug_pin\":\"%s\",", rt->stream.pairing_pin);
    PhoneShared phone;
    if (ps5_injector_read_shared(rt->sess, &phone)) {
        DBG("\"cleanup\":{\"shake_stops\":%u,\"rumble_calls\":%u,\"rumble_result\":%d,\"remaining\":%u},"
            "\"wave_far_hits\":%u,\"flight\":{\"mask\":%u,\"seq\":%u,\"ack\":%u,\"moves\":%u},",
            b.shake_stop_calls, phone.rumble_stop_calls, phone.last_rumble_result, phone.rumble_stop_ticks,
            b.wave_far_hits, phone.flight.pad_block_mask, phone.flight.cmd_seq, phone.flight.applied_seq,
            phone.flight.applied_moves);
    }
    DBG("\"ipc\":{\"magic\":\"0x%08x\",\"version\":%u,\"ready\":%u,\"ticks\":%u,\"script_us\":%llu},",
        b.magic, b.version, b.ready, b.script_ticks, (unsigned long long)b.script_us);
    static CaveUiBlock ui;
    bool have_ui = ps5_injector_read_ui_telemetry(rt->sess, &ui);
    DBG("\"hud_obj\":\"0x%llx\",\"hud_root_ok\":%u,\"hud_renders\":%u,\"hud_gen\":%u,\"hud_candidates\":%u,",
        have_ui ? (unsigned long long)ui.hud_target_obj : 0ULL, have_ui ? ui.hud_root_ok : 0,
        have_ui ? ui.hud_renders : 0, have_ui ? ui.hud_gen : 0, rt->hud.count);
    DBG("\"nametags_enabled\":%s,\"overlay_enabled\":%s,\"banner\":{\"visible\":%s,"
        "\"gen\":%u,\"pos\":%u,\"font_px\":%u,\"rem_ms\":%" PRId64 ",\"text\":\"",
        b.nametags_enabled ? "true" : "false", b.overlay_enabled ? "true" : "false",
        b.banner.visible && b.overlay_enabled && have_ui && ui.hud_root_ok && !rt->pause_map &&
        b.in_gameplay && b.banner.deadline_us > b.script_us ? "true" : "false",
        b.banner.gen, b.banner.pos, b.banner.font_px, remaining_ms(b.banner.deadline_us, b.script_us));
    for (size_t i = 0; i < sizeof(b.banner.text) && b.banner.text[i]; ++i) {
        unsigned char ch = (unsigned char)b.banner.text[i];
        if (ch == '"' || ch == '\\') DBG("\\%c", ch);
        else if (ch == '\n') DBG("\\n");
        else if (ch < 0x20) DBG("\\u%04x", (unsigned)ch);
        else DBG("%c", ch);
    }
    DBG("\"},\"legacy\":{\"sjump_ms\":%" PRId64 ",\"never_wanted_ms\":%" PRId64
        ",\"no_ragdoll_ms\":%" PRId64 ",\"rainbow_ms\":%" PRId64 "},",
        remaining_ms(b.sjump_deadline_us, b.script_us), remaining_ms(b.never_wanted_deadline_us, b.script_us),
        remaining_ms(b.no_ragdoll_deadline_us, b.script_us), remaining_ms(b.rainbow_deadline_us, b.script_us));
    DBG("\"weather_pinned\":%u,\"weather_deadline_us\":%llu,\"wp_active\":%u,\"wp_x\":%.2f,\"wp_y\":%.2f,"
        "\"wp_map_active\":%u,\"wp_map_x\":%.2f,\"wp_map_y\":%.2f,\"nametags\":[",
        b.weather_pinned, (unsigned long long)b.weather_deadline_us, b.wp_active, b.wp_x, b.wp_y,
        b.wp_map_active, isfinite(b.wp_map_x) ? b.wp_map_x : 0, isfinite(b.wp_map_y) ? b.wp_map_y : 0);
    bool tag_comma = false;
    for (unsigned i = 0; i < STREAM_IPC_MAX_TAGS; ++i) {
        const StreamNametagSlot *t = &b.tags[i];
        if (!t->entity_type || (t->seq & 1)) continue;
        DBG("%s{\"label\":\"%.*s\",\"visible\":%s,\"sx\":%.4f,\"sy\":%.4f,\"dist\":%.2f,\"type\":%u}",
            tag_comma ? "," : "", TAG_LABEL_CAP - 1, t->label,
            t->visible && have_ui && ui.hud_root_ok && b.nametags_enabled && !rt->pause_map ? "true" : "false",
            isfinite(t->sx) ? t->sx : 0, isfinite(t->sy) ? t->sy : 0,
            isfinite(t->dist) ? t->dist : 0, t->entity_type);
        tag_comma = true;
    }
    DBG("],");
    DBG("\"cmd\":{\"seq\":%u,\"ack\":%u,\"op\":%u,\"ok\":%u,\"arg0\":\"0x%llx\",\"arg1\":\"0x%llx\"},",
        b.cmd_seq, b.cmd_ack, b.cmd_op, b.cmd_ok, (unsigned long long)b.cmd_arg0, (unsigned long long)b.cmd_arg1);
    const DespawnCheck *check = &DESPAWN_CHECK(&b);
    DBG("\"despawn_check\":{\"phase\":%u,\"handle\":\"0x%x\",\"ptr\":\"0x%llx\"},",
        check->phase, check->handle, (unsigned long long)check->ptr);
    DBG("\"player\":{\"in_gameplay\":%u,\"ped\":\"0x%llx\",\"model\":\"0x%llx\",\"on_foot\":%u,\"dry\":%u,"
        "\"pos\":[%.2f,%.2f,%.2f],\"fwd\":[%.2f,%.2f,%.2f],\"last_veh\":\"0x%llx\"},",
        b.in_gameplay, (unsigned long long)b.player_ped_ptr, (unsigned long long)b.player_model,
        b.player_on_foot, b.player_dry, (double)b.player_pos[0], (double)b.player_pos[1], (double)b.player_pos[2],
        (double)b.player_fwd[0], (double)b.player_fwd[1], (double)b.player_fwd[2],
        (unsigned long long)b.last_veh_ptr);
    DBG("\"weather\":{\"reads\":\"%d%d%d%d%d%d\",\"count\":%u,\"table\":\"0x%llx\",\"cur\":%d,\"next\":%d,"
        "\"cur_hash\":\"0x%08x\",\"next_hash\":\"0x%08x\",\"pinned\":%u},",
        w1, w2, w3, w4, w5, w6, wcount, (unsigned long long)wtable, wcur, wnext, wcur_hash, wnext_hash,
        b.weather_pinned);
    DBG("\"dog\":{\"state\":%u,\"loaded\":%u,\"swapped\":%u,\"orig_alive\":%u,\"model\":\"0x%llx\",\"idx\":%u,"
        "\"orig_model\":\"0x%llx\"},",
        b.dog_state, b.dog_loaded, b.dog_swapped, b.orig_alive, (unsigned long long)b.dog_model_hash,
        b.dog_model_idx, (unsigned long long)b.orig_model_hash);
    DBG("\"animal\":{\"idx\":%u,\"count\":%u,\"requested\":%u},\"outfit\":{\"model\":\"0x%llx\",\"last\":%u},",
        b.animal_model_idx, b.animal_count, b.animal_requested, (unsigned long long)b.outfit_model, b.last_outfit);
    DBG("\"guards\":%u,\"motion\":{\"seq\":%u,\"ttl\":%u,\"count\":%u},\"light\":{\"seq\":%u,\"ttl\":%u,\"count\":%u},",
        b.guard_count, b.motion_seq, b.motion_ttl, b.motion_count, b.light_seq, b.light_ttl, b.light_count);
    DBG("\"vehs\":{\"want_scan\":%u,\"count\":%u,\"list\":[", b.want_scan, b.veh_count);
    for (uint32_t i = 0; i < b.veh_count && i < STREAM_IPC_MAX_VEHS; ++i) {
        const StreamVehSnap *v = &b.vehs[i];
        DBG("%s{\"handle\":\"0x%x\",\"pos\":[%.1f,%.1f,%.1f],\"speed\":%.1f,\"grounded\":%u,\"player\":%u,\"last\":%u,\"prot\":%u,\"pass\":%u}",
            i ? "," : "", (uint32_t)(v->id >> 32), (double)v->pos[0], (double)v->pos[1], (double)v->pos[2], (double)v->speed,
            v->grounded, v->occupied_by_player, v->last_vehicle, v->protected_vehicle, v->passengers);
    }
    DBG("]},\"powers\":[");
    bool comma = false;
    for (int i = 0; i < SP_MAILBOX_COUNT; ++i) {
        const PowerRequest *q = &b.requests[i];
        const PowerState *p = &b.powers[i];
        if (!q->seq && !p->ack) continue;
        bool instant = (i >= SP_SUICIDE && i <= SP_FLIP_VEHICLE) ||
                       i == SP_BURST_TYRES || i == SP_EXPLODE_VEHICLE || i == SP_SYNC_CLOCK;
        DBG("%s{\"id\":\"%s\",\"seq\":%u,\"ack\":%u,\"value\":%u,\"applied\":%u,\"saved\":%u,\"active\":%s}",
            comma ? "," : "", stream_power_specs[i].id, q->seq, p->ack, p->value,
            instant ? 0u : p->applied, instant ? 0u : p->saved, p->deadline_us ? "true" : "false");
        comma = true;
    }
    for (StreamPower id = SP_VEHICLE_CATAPULT; id < SP_COUNT; ++id) {
        const ChaosSlot *q = &CHAOS_SLOT(&b, id);
        if (!q->seq && !q->ack) continue;
        DBG("%s{\"id\":\"%s\",\"seq\":%u,\"ack\":%u,\"value\":%u,\"active\":%s}",
            comma ? "," : "", stream_power_specs[id].id, q->seq, q->ack, (unsigned)q->value,
            q->deadline_us ? "true" : "false");
        comma = true;
    }
    DBG("],\"props\":{\"op\":%u,\"value\":%u,\"seq\":%u,\"ack\":%u,\"ok\":%u,\"count\":%u,\"phase\":%u,"
        "\"result\":{\"handle\":%u,\"id\":%u,\"ready\":%u}},",
        b.props.op, b.props.value, b.props.seq, b.props.ack, b.props.ok, b.props.count, b.props.phase,
        b.props.result.handle, b.props.result.id, b.props.result.ready);
    DBG("\"visit\":{\"op\":%u,\"value\":%u,\"seq\":%u,\"ack\":%u,\"ok\":%u},", b.visit.op, b.visit.value,
        b.visit.seq, b.visit.ack, b.visit.ok);
    DBG("\"alert\":{\"op\":%u,\"value\":%u,\"seq\":%u,\"ack\":%u,\"ok\":%u},", b.alert.op, b.alert.value,
        b.alert.seq, b.alert.ack, b.alert.ok);
    DBG("\"garage\":{\"op\":%u,\"seq\":%u,\"ack\":%u,\"ok\":%u},\"clear\":{\"seq\":%u,\"ack\":%u},",
        b.garage.op, b.garage.seq, b.garage.ack, b.garage.ok, b.clear_seq, b.clear_ack);
    DBG("\"why\":{\"tick\":\"0x%x\",\"props\":\"0x%x\",\"visit\":\"0x%x\",\"model\":\"0x%x\",\"outfit\":\"0x%x\","
        "\"paint\":\"0x%x\",\"despawn\":\"0x%x\",\"aux0\":\"0x%x\",\"aux1\":\"0x%x\",\"guid\":[\"0x%llx\",\"0x%llx\"]}}\n",
        b.dbg[DBG_TICK], b.dbg[DBG_PROPS], b.dbg[DBG_VISIT], b.dbg[DBG_MODEL], b.dbg[DBG_OUTFIT],
        b.dbg[DBG_PAINT], b.dbg[DBG_DESPAWN], b.dbg[DBG_AUX0], b.dbg[DBG_AUX1],
        (unsigned long long)b.player_guid[0], (unsigned long long)b.player_guid[1]);
#undef DBG
    return n;
}
#endif

static void stream_disable(PhoneRuntime *rt)
{
    if (rt->stream.remote || rt->local_powers || (rt->stream.active && rt->stream.phase != FX_RESTORING)) {
        uint64_t now = monotonic_us() / 1000;
        set_stream_mode(rt, false, now);
        if (!stream_available(&rt->stream, FX_CLEAR) ||
            stream_run(&rt->stream, FX_CLEAR, now, stream_plane, rt) || !rt->stream_world_has_script)
            reset_power_ui(rt);
        else rt->local_powers = true; // retry a failed Stop write
        if (rt->stream_world_bound) ps5_stream_world_flush_frame(&rt->ps5_world);
    }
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
    pin.pause_map = rt->pause_map;
    pin.stock_app_count = rt->home.app_count;
    pin.native_selected_app = rt->home.selected;
    memcpy(pin.hijack_box, rt->home.box, sizeof(pin.hijack_box));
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
    pin.stream = rt->stream;
    pin.nametags_enabled = rt->nametags_enabled;
    pin.overlay_enabled = rt->overlay_enabled;
    pin.powers = rt->powers;
    for (unsigned i = 0; i < PROP_SLOTS; ++i)
        pin.powers.build_counts[i] = (uint8_t)rt->creators.builds.slots[i].count;
    memcpy(pin.powers.location_used, rt->creators.locations.used, sizeof(pin.powers.location_used));
    if (phone_app_current_page(&rt->app) == PHONE_PAGE_POWERS_GARAGE) {
        for (unsigned i = 0; i < GARAGE_SLOTS; ++i) {
            const VehicleEntry *v = garage_vehicle(&rt->garage, i + 1);
            pin.powers.garage_ids[i] = v ? v->id : 0;
        }
    }
    pin.powers.available = rt->stream_world_bound && rt->stream_world_has_script;
    uint64_t ms = monotonic_us() / 1000;
    if (rt->stream.next_plane_ms > ms)
        pin.plane_wait = (unsigned)((rt->stream.next_plane_ms - ms + 999) / 1000);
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

    PhysApp *phys = calloc(1, sizeof(*phys));
    if (phys && !phys_app_init(phys)) {
        free(phys);
        phys = NULL;
    }
    if (!phys) plog("Physique unavailable: out of memory");
    PhoneRuntime rt;
    memset(&rt, 0, sizeof(rt));
    rt.overlay_enabled = rt.nametags_enabled = true;
    phone_app_init(&rt.app);
    load_creator_files(&rt);
    vanilla_seq_init(&rt.seq);
    addons_init(&rt.addons);
    native_addons_init(&rt.native, &rt.addons, phys, phone_http_loopback_result);
    rt.direct_cf_strength = 10;
    for (int i = 0; i < DIRECT_CF_COUNT; ++i)
        rt.direct_cf_idx[i] = -1;
    rt.last_child0_children = -1;
    phone_home_reset(&rt.home);

    PhoneHttp http = PHONE_HTTP_CLOSED;
    http.log_ring = g_log_buf;
    http.required_pin = rt.stream.pairing_pin;
    http.status_cb = http_status;
    http.phone_cb = http_phone;
    http.ui_dump_cb = http_ui_dump;
    http.stats_cb = http_stats;
    http.max_stats_cb = http_max_stats;
    http.addon_cb = http_addon;
    http.cmd_cb = http_cmd;
    http.stream_cb = http_stream;
    http.trigger_cb = http_trigger;
    http.trigger_catalog_cb = http_trigger_catalog;
#ifdef PHONE_DEBUG_HTTP
    http.debug_cb = http_debug;
#endif
    http.ctx = &rt;
    if (phone_http_open(&http, 0, PHONE_HTTP_PORT))
        plog("HTTP server listening on port %d", PHONE_HTTP_PORT);
    else
        plog("HTTP port %d unavailable (errno=%d)", PHONE_HTTP_PORT, errno);

    bool notified_waiting = false;
    pid_t failed_pid = -1;
    Ps5GameSession sess = {0};
    while (!g_stop && !http.shutdown_requested) {
        // Never try to take a competing UI back during this game session,
        // including the interval when the other menu is shutting down.
        bool on_standby = rt.ui_conflict && ps5_injector_process_alive(&sess);
        if (on_standby || !ps5_injector_find_and_attach(&sess)) {
            bool conflict = sess.ui_owner == PHONE_UI_OTHER;
            if (sess.pid > 0 && (sess.pid != failed_pid || conflict != rt.ui_conflict)) {
                failed_pid = sess.pid;
                plog("Attach deferred for pid=%d: %s", sess.pid, sess.last_error);
            }
            if (!notified_waiting || conflict != rt.ui_conflict) {
                announce(conflict ? "Another menu owns the game UI. Phone Menu is on standby."
                                  : "Ready. Launch GTA VI story mode.");
                notified_waiting = true;
            }
            rt.ui_conflict = conflict;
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
        rt.ui_conflict = false;
        rt.ui_block_addr = 0u;
        rt.phone_obj = 0u;
        rt.phone_movie = 0u;
        rt.phone_gen = 0u;
        memset(&rt.hud, 0, sizeof(rt.hud));
        rt.hud_seq = 0;
        rt.overlay_enabled = rt.nametags_enabled = true;
        rt.render_seq = 0u;
        rt.ui_force_push = false;
        rt.last_child0_children = -1;
        phone_home_reset(&rt.home);
        rt.cheat_unlock_enabled = false;
        memset(&rt.unlock_cache, 0, sizeof(rt.unlock_cache));
        rt.pending_http_cheat_id = VCHEAT_ID_NONE;
        rt.pending_http_vehicle_id = VEHICLE_ID_NONE;
        reset_power_ui(&rt);
        rt.launch_seen = 0;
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
        rt.stream_world_bound = false;
        rt.stream_world_has_script = false;
        stream_bind(&rt.stream, NULL);
        // Bind RW-only Flood immediately; upgrades to full 5-effect suite once StreamIpcBlock is ready.
        stream_bind_live_world(&rt, false);

        // Prefer standalone owners before enabling any built-in gameplay writes.
        rt.native.flight_ready = ps5_flight_attach(&sess, &rt.native);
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
        bool lost_ui = false;
        bool retry_phone = false;
        bool retry_hud = false;
        PhoneShared shared;
        memset(&shared, 0, sizeof(shared));
        CaveUiBlock ui_tel;
        memset(&ui_tel, 0, sizeof(ui_tel));
        CaveUiEllipse ui_circles[CAVE_UI_MAX_CIRCLES];
        CaveUiPoly ui_polys[CAVE_UI_MAX_POLYS];
        CaveUiSlot ui_slots[CAVE_UI_MAX_SLOTS];

        while (!g_stop && !http.shutdown_requested && ps5_injector_process_alive(&sess)) {
            // A transient read failure is not evidence that another menu
            // took over. Pause processing until ownership can be confirmed.
            sess.ui_owner = ps5_injector_ui_owner(&sess);
            if (sess.ui_owner == PHONE_UI_OTHER || sess.ui_owner == PHONE_UI_STOCK) {
                lost_ui = true;
                snprintf(sess.last_error, sizeof(sess.last_error), "Phone Menu lost the game UI.");
                break;
            }
            if (sess.ui_owner == PHONE_UI_UNKNOWN || !ps5_injector_read_shared(&sess, &shared)) {
                rt.in_gameplay = false;
                ps5_flight_release(&sess);
                stream_disable(&rt);
                max_stats_poll(&rt);
                http.log_ring_len = g_log_len;
                phone_http_tick(&http);
                sleep_ms(16u);
                continue;
            }
            rt.hook_calls = shared.hook_calls;
            rt.in_gameplay = shared.in_gameplay && shared.ped_ptr;

            if (!sess.ui_block_addr && shared.ui_block_addr >= UINT64_C(0x100000)) {
                if (ps5_injector_init_ui_block(&sess, shared.ui_block_addr)) {
                    rt.ui_block_addr = sess.ui_block_addr;
                    if (rt.phone_obj != 0u)
                        rt.ui_force_push = true;
                }
            }
            if (!sess.stream_block_addr && shared.stream_block_addr >= UINT64_C(0x100000)) {
                if (ps5_injector_init_stream_block(&sess, shared.stream_block_addr) &&
                    sess.script_hook_installed) {
                    stream_bind_live_world(&rt, true);
                }
            } else if (sess.stream_block_addr && sess.script_hook_installed &&
                       !rt.stream_world_has_script && !rt.stream.active && !rt.stream.remote) {
                stream_bind_live_world(&rt, true);
            }

            // Confirm a missing movie once before tearing down the phone. Skip
            // the stale UI entirely between probes, even when Cheats was open.
            if (sess.ui_block_addr && (retry_phone || (phone_poll_div++ % 12u) == 0u)) {
                uint64_t pobj = 0u, pmov = 0u;
                HudCandidates hud;
                bool complete = ps5_injector_find_movies(&sess, &pobj, &pmov, &hud);
                bool found = pobj != 0;
                bool pause_map = hud.hud_pause_hide != 0;
                // The initial block is empty. Do not start its sequence during
                // boot. Once published, keep pause and unload updates flowing.
                if (complete && (shared.in_gameplay || rt.hud.count || rt.hud_seq) &&
                    (retry_hud || !rt.hud_seq || memcmp(&hud, &rt.hud, sizeof(hud)))) {
                    retry_hud = !ps5_injector_publish_hud(&sess, &hud, rt.hud_seq + 2);
                    if (!retry_hud) {
                        rt.hud = hud;
                        rt.hud_seq += 2;
                    }
                }
                if (rt.phone_obj && !found && !retry_phone) {
                    retry_phone = true;
                    sleep_ms(4u);
                    continue;
                }
                if (retry_phone && found && pobj == rt.phone_obj && pmov == rt.phone_movie) {
                    ++rt.movie_recoveries;
                    rt.ui_force_push = true;
                }
                retry_phone = false;
                if (rt.pause_map != pause_map) {
                    if (!pause_map && pobj == rt.phone_obj && pmov == rt.phone_movie)
                        ++rt.map_returns;
                    rt.pause_map = pause_map;
                    rt.ui_force_push = true;
                }
                if (pobj != rt.phone_obj || pmov != rt.phone_movie) {
                    if (rt.phone_obj) {
                        plog("In-game phone CLOSED (apps=%d, selected=%d, children=%d, vehicle=%u)",
                             rt.home.app_count, rt.home.selected, rt.last_child0_children,
                             (unsigned)shared.veh_valid);
                        vanilla_seq_cancel(&rt.seq);
                        // A replacement movie can arrive without a closed frame.
                        PhoneAppInput closed = {.buttons = shared.pad.buttons, .now_us = shared.now_us};
                        (void)phone_app_step(&rt.app, &closed);
                    }
                    phone_home_reset(&rt.home);
                    rt.last_child0_children = -1;
                    rt.phone_obj = pobj;
                    rt.phone_movie = pmov;
                    if (pobj) {
                        ++rt.phone_gen;
                        rt.ui_force_push = true;
                        plog("In-game phone OPENED (obj=0x%llx gen=%u vehicle=%u)",
                             (unsigned long long)pobj, rt.phone_gen, (unsigned)shared.veh_valid);
                    } else {
                        ps5_injector_write_phone_ui(&sess, 0u, rt.phone_gen, -1, false,
                                                    NULL, 0u, NULL, 0u, NULL, 0u, ++rt.render_seq);
                    }
                }
            }

            // Periodic optional add-on refresh (every ~1.5s idle, ~250ms on Flying Cars pages).
            uint64_t mono_us = monotonic_us();
            PhonePageId cur_p = phone_app_current_page(&rt.app);
            if (rt.stream_world_bound)
                ps5_stream_world_sync(&rt.ps5_world, stream_want_scan(&rt), rt.in_gameplay && !rt.pause_map);
            poll_legacy_switches(&rt, cur_p, mono_us);
            if (rt.stream_world_has_script) {
                poll_sandbox(&rt, mono_us);
                const char *result = creator_poll(&rt.creators, &rt.ps5_world);
                if (result) {
                    announce("%s", result);
                    phone_app_mark_dirty(&rt.app);
                    rt.ui_force_push = true;
                }
                uint32_t mask = rt.direct_toggles_mask;
                ps5_stream_world_keep_flags(&rt.ps5_world,
                    ((mask & VTOG_VEH_GOD) ? KEEP_VEH_GOD : 0) |
                    ((mask & VTOG_GOD_MODE) ? KEEP_PED_GOD : 0) |
                    ((mask & (VTOG_NO_FALL | VTOG_GOD_MODE)) ? KEEP_NO_FALL : 0));
            }
            if (!rt.in_gameplay || (rt.pause_map && rt.stream.active)) {
                stream_disable(&rt);
            } else if (rt.stream.active ||
                       (rt.app.app_open && cur_p == PHONE_PAGE_STREAM)) {
                if (cur_p == PHONE_PAGE_STREAM && rt.stream.next_plane_ms &&
                    rt.plane_hint_second != mono_us / 1000000) {
                    rt.plane_hint_second = mono_us / 1000000;
                    phone_app_mark_dirty(&rt.app);
                    if (mono_us / 1000 >= rt.stream.next_plane_ms) rt.stream.next_plane_ms = 0;
                }
                StreamPhase phase = rt.stream.phase;
                unsigned seconds = rt.stream.seconds;
                stream_tick(&rt.stream, mono_us / 1000);
                if (rt.stream_world_bound)
                    ps5_stream_world_flush_frame(&rt.ps5_world);
                if (phase != rt.stream.phase || seconds != rt.stream.seconds)
                    phone_app_mark_dirty(&rt.app);
            }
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
            scan_physique(&rt, mono_us);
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
                const StreamIpcBlock *traffic = rt.addons.fly.builtin && rt.addons.fly.npc_float &&
                    rt.stream_world_has_script && ps5_stream_refresh(&rt.ps5_world) ? &rt.ps5_world.snap : NULL;
                FlyingCarsAddon old_flight = rt.addons.fly;
                ps5_flight_frame(&sess, &rt.native, &shared, traffic,
                                 rt.in_gameplay && !rt.pause_map && rt.stream_world_has_script,
                                 rt.app.app_open);
                if (old_flight.enabled != rt.addons.fly.enabled)
                    announce("Flying Cars %s", rt.addons.fly.enabled ? "ON" : "OFF");
                if (old_flight.cruise_active != rt.addons.fly.cruise_active)
                    announce("Cruise Control %s", rt.addons.fly.cruise_active ? "ON" : "OFF");
                if (rt.app.app_open && cur_p >= PHONE_PAGE_FLYING_HUB && cur_p <= PHONE_PAGE_FLY_PRESETS &&
                    memcmp(&old_flight, &rt.addons.fly, sizeof(old_flight)))
                    phone_app_mark_dirty(&rt.app);

                bool have_ui_tel = sess.ui_block_addr && ps5_injector_read_ui_telemetry(&sess, &ui_tel);
                if (have_ui_tel) {
                    rt.last_root_ok = ui_tel.root_ok;
                    rt.last_created = ui_tel.created_count;
                    rt.last_render_count = ui_tel.render_count;
                    rt.last_acq_calls = ui_tel.acq_calls;
                }
                bool bound_now = have_ui_tel && rt.phone_obj && ui_tel.root_ok &&
                                 ui_tel.bound_obj == rt.phone_obj && ui_tel.bound_gen == rt.phone_gen;
                PhoneHomeSample sample;
                bool have_grid = bound_now && ps5_injector_read_phone_home_state(&sess, &sample);
                rt.last_child0_children = have_grid ? sample.child_count : -1;
                PhoneHome previous = rt.home;
                bool on_home = phone_home_update(&rt.home, have_grid ? &sample : NULL, shared.now_us);
                if (on_home && rt.home.valid_until_us == previous.valid_until_us)
                    ++rt.home_gaps;
                if (on_home && previous.app_count && previous.app_count != rt.home.app_count)
                    ++rt.home_changes;
                if (previous.app_count != rt.home.app_count || previous.home_index != rt.home.home_index)
                    rt.ui_force_push = true;
                for (int k = 0; k < 4; ++k)
                    if (fabsf(rt.home.box[k] - previous.box[k]) > 0.5f)
                        rt.ui_force_push = true;

                uint16_t done_cheat = rt.completed_cheat_id;
                uint16_t done_veh = rt.completed_vehicle_id;
                rt.completed_cheat_id = VCHEAT_ID_NONE;
                rt.completed_vehicle_id = VEHICLE_ID_NONE;

                PhoneAppInput pin = build_phone_input(&rt, on_home, shared.pad.buttons,
                                                      shared.now_us, done_cheat, done_veh);
                PhoneAppOutput pout = phone_app_step(&rt.app, &pin);
                if ((pout.actions & PHONE_ACT_STREAM_SWITCH) && rt.in_gameplay) {
                    if (!set_stream_mode(&rt, pout.allow_stream, mono_us / 1000))
                        announce("Wait for effect recovery.");
                    else if (!pout.allow_stream)
                        announce("Streamer Mode OFF");
                }
                if ((pout.actions & PHONE_ACT_NAMETAGS) && rt.in_gameplay) {
                    if (!trigger_nametags(&rt, pout.nametags_enabled)) announce("Tags unavailable");
                    rt.ui_force_push = true;
                    phone_app_mark_dirty(&rt.app);
                }
                if ((pout.actions & PHONE_ACT_OVERLAY) && rt.in_gameplay) {
                    if (!trigger_hud_overlay_toggle(&rt, pout.overlay_enabled)) announce("Overlay unavailable");
                    rt.ui_force_push = true;
                    phone_app_mark_dirty(&rt.app);
                }
                rt.last_ped_handle = shared.ped_handle;
                if ((pout.actions & PHONE_ACT_POWER_CMD) && rt.in_gameplay &&
                    rt.stream_world_bound && rt.stream_world_has_script) {
                    static const float sj_heights[4] = { 0.0f, 6.0f, 12.0f, 20.0f };
                    static const uint32_t w_hashes[6] = {
                        GTA6_WEATHER_SUNNY_HASH, GTA6_WEATHER_CLEAR_HASH,
                        GTA6_WEATHER_RAIN_HASH, GTA6_WEATHER_THUNDER_HASH,
                        GTA6_WEATHER_HURRICANE_HASH, GTA6_WEATHER_FOG_HASH
                    };
                    static const int t_hours[4] = { 6, 12, 19, 0 };
                    ps5_stream_world_sync(&rt.ps5_world, false, !rt.pause_map);
                    rt.local_powers = true;
                    switch (pout.power_cmd) {
                    case POWER_CMD_TOAST:
                        (void)trigger_hud_toast(&rt, "Thanks for watching!", 4.0f);
                        break;
                    case POWER_CMD_CREATOR:
                        phone_creator(&rt, pout.creator_cmd, (unsigned)pout.power_val);
                        break;
                    case POWER_CMD_SAVE_GARAGE:
                        if (!rt.garage_ok || rt.garage_slot || rt.finish_pending || rt.spawn.finish_op ||
                            rt.pending_finish || !shared.veh_valid ||
                            pout.power_val < 1 || pout.power_val > GARAGE_SLOTS ||
                            !ps5_stream_garage(&rt.ps5_world, GARAGE_CAPTURE, shared.veh_ptr,
                                               shared.veh_handle, (GarageCar){0}, 0)) {
                            announce("Garage unavailable or no current car");
                        } else {
                            rt.garage_slot = (unsigned)pout.power_val;
                            rt.garage_seq = rt.ps5_world.snap.garage.seq;
                        }
                        break;
                    case POWER_CMD_STREAM: {
                        if ((unsigned)pout.power_id >= SP_COUNT) break;
                        const StreamPowerSpec *spec = &stream_power_specs[pout.power_id];
                        if ((pout.power_id == SP_VEHICLE_SPINOUT || pout.power_id == SP_VEHICLE_CATAPULT) &&
                            !shared.veh_valid) {
                            announce("%s: Get in a vehicle", spec->label);
                            break;
                        }
                        uint32_t value = (uint32_t)pout.power_val;
                        if (pout.power_id == SP_SLOW_MOTION) {
                            float scale = (float)pout.power_val / 100.0f;
                            memcpy(&value, &scale, sizeof(value));
                        }
                        uint32_t ms = pout.power_id == SP_FREE_CAM && rt.powers.free_cam ? 0 : spec->duration_ms;
                        bool ok = trigger_power(&rt, pout.power_id, ms, value);
                        announce("%s: %s", spec->label, ok ? "Queued" : "Busy or unavailable");
                        break;
                    }
                    case POWER_CMD_SUPER_JUMP: {
                        int tier = pout.power_val & 3;
                        if (trigger_super_jump(&rt, sj_heights[tier], tier ? 60000u : 0u, false))
                            rt.powers.super_jump_tier = tier;
                        break;
                    }
                    case POWER_CMD_NEVER_WANTED:
                        (void)trigger_never_wanted(&rt, 0u, pout.power_val != 0);
                        break;
                    case POWER_CMD_WANTED_STARS:
                        (void)trigger_set_wanted(&rt, pout.power_val);
                        break;
                    case POWER_CMD_NO_RAGDOLL:
                        (void)trigger_no_ragdoll(&rt, 0u, pout.power_val != 0);
                        break;
                    case POWER_CMD_HEAL:
                        (void)trigger_heal_player(&rt);
                        break;
                    case POWER_CMD_RANDOM_PAINT:
                        (void)trigger_paint_vehicle(&rt, 0u);
                        break;
                    case POWER_CMD_RAINBOW_CAR:
                        (void)trigger_rainbow_car(&rt, 0u, pout.power_val != 0);
                        break;
                    case POWER_CMD_VEH_BOOST:
                        (void)trigger_veh_impulse(&rt, false, 45.0f);
                        break;
                    case POWER_CMD_VEH_HOP:
                        (void)trigger_veh_impulse(&rt, true, 10.0f);
                        break;
                    case POWER_CMD_DESPAWN_VEH:
                        (void)trigger_despawn_vehicle(&rt);
                        break;
                    case POWER_CMD_WEATHER:
                        rt.powers.weather_idx = pout.power_val % 6;
                        (void)trigger_set_weather(&rt, w_hashes[rt.powers.weather_idx], 0);
                        break;
                    case POWER_CMD_TIME:
                        rt.powers.time_idx = pout.power_val & 3;
                        (void)trigger_set_time(&rt, t_hours[rt.powers.time_idx], 0, rt.powers.time_freeze ? 1 : 0);
                        break;
                    case POWER_CMD_FREEZE_TIME:
                        (void)trigger_set_time(&rt, t_hours[rt.powers.time_idx & 3], 0, pout.power_val ? 1 : 2);
                        break;
                    case POWER_CMD_TP_WAYPOINT:
                        (void)trigger_tp_waypoint(&rt);
                        break;
                    case POWER_CMD_SKYDIVE:
                        (void)trigger_skydive(&rt, 200.0f);
                        break;
                    case POWER_CMD_LAUNCH_TRAFFIC:
                        (void)trigger_launch_traffic(&rt, 22.0f);
                        break;
                    case POWER_CMD_SPAWN_GUARD:
                        (void)trigger_spawn_bodyguard(&rt, "");
                        break;
                    case POWER_CMD_DESPAWN_GUARDS:
                        (void)trigger_despawn_bodyguards(&rt);
                        break;
                    default:
                        break;
                    }
                    rt.ui_force_push = true;
                    phone_app_mark_dirty(&rt.app);
                }

                if ((pout.actions & PHONE_ACT_STREAM_RUN) && rt.in_gameplay) {
                    if (rt.stream_world_bound)
                        ps5_stream_world_sync(&rt.ps5_world, stream_want_scan(&rt), !rt.pause_map);
                    bool ok = stream_run_timed(&rt.stream, pout.stream_id, mono_us / 1000, 0, stream_plane, &rt);
                    if (rt.stream_world_bound)
                        ps5_stream_world_flush_frame(&rt.ps5_world);
                    if (ok && pout.stream_id == FX_CLEAR) reset_power_ui(&rt);
                    announce("%s: %s", pout.stream_id == FX_CLEAR ? "All Clear" : stream_labels[pout.stream_id].label,
                             ok ? "Accepted" : "Busy or unavailable");
                    rt.ui_force_push = true;
                    phone_app_mark_dirty(&rt.app);
                }

                if (bound_now)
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

                // --- Handle Flying Cars commands ---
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

                // --- Handle Physique commands ---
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
                unsigned finish_op = 0;
                bool remote_vehicle = rt.pending_http_vehicle_id != VEHICLE_ID_NONE;
                if (rt.pending_http_vehicle_id != VEHICLE_ID_NONE) {
                    finish_op = rt.pending_finish;
                    rt.pending_finish = 0;
                    req_veh_id = rt.pending_http_vehicle_id;
                    rt.pending_http_vehicle_id = VEHICLE_ID_NONE;
                } else if ((pout.actions & PHONE_ACT_SPAWN_VEHICLE) && !rt.finish_pending &&
                           !(rt.spawn.settle_active && rt.spawn.finish_op))
                    req_veh_id = pout.requested_vehicle_id;

                if (req_veh_id != VEHICLE_ID_NONE && shared.in_gameplay && rt.spawn.phase == SPAWN_IDLE) {
                    const VehicleEntry *ve = vehicle_by_id(req_veh_id);
                    if (ve) {
                        uint32_t model = 0u;
                        if (!ps5_injector_lookup_model(&sess, ve->hash, &model)) {
                            announce("Spawn Failed: %s (model unavailable)", ve->name);
                        } else if (ps5_injector_prep_stream(&sess, model)) {
                            rt.spawn.finish_op = finish_op;
                            rt.spawn.cancelled = false;
                            rt.spawn.launch_seq = rt.pending_launch;
                            rt.spawn.finish_car = rt.pending_car;
                            rt.spawn.phase = SPAWN_WAIT_REQ;
                            rt.spawn.vehicle_id = ve->id;
                            rt.spawn.hash = ve->hash;
                            rt.spawn.name = ve->name;
                            rt.spawn.tag_label[0] = 0;
                            if (rt.nametags_enabled && rt.stream_world_has_script)
                                snprintf(rt.spawn.tag_label, sizeof(rt.spawn.tag_label), "%s",
                                         remote_vehicle ? rt.pending_vehicle_tag : ve->name);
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
                    if (rt.ps5_world.spawn_ptr) ps5_stream_track_spawn(&rt.ps5_world, 0, 0);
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
                        // A temporary jump or drop may still own the same bit.
                        if (!rt.stream_world_has_script || ps5_stream_refresh(&rt.ps5_world)) {
                            if (!rt.stream_world_has_script || !rt.ps5_world.snap.sjump_nofall_on)
                                rpc_push(&rt.rpc_q, GTA6_RVA_SET_ENTITY_FLAG, shared.ped_ptr, GTA6_ENT_FLAG_PED_NO_FALL, 0, 0, 0, 0, 0, 0);
                            rt.nofall_applied = false;
                        }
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
                if (rt.pause_map || (rt.phone_obj == 0u && rt.seq.phase != VSEQ_CHORD)) {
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
                if (rt.powers.free_cam && !rt.app.phone_open && !rt.pause_map && rt.in_gameplay)
                    pad_block_mask |= GAME_PAD_L1 | GAME_PAD_R1 | GAME_PAD_UP | GAME_PAD_DOWN |
                                      GAME_PAD_LEFT | GAME_PAD_RIGHT | GAME_PAD_CIRCLE;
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
                        // A cancelled stream still owns its request until the
                        // outstanding RPC acknowledges and the release runs.
                        if (sp->cancelled && sp->phase < SPAWN_WAIT_EXEC &&
                            (!sp->rpc_seq || shared.applied_seq == sp->rpc_seq))
                            sp->phase = SPAWN_CHECK_A;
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
                            if (timed_out || sp->cancelled) {
                                sp->finish_op = 0;
                                if (!sp->cancelled) announce("Spawn Timed Out: %s", sp->name);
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
                                // Track the new handle even if no ground reference is available.
                                sp->settle_position = ps5_injector_read_entity_pos(&sess, shared.ped_ptr, ppos);
                                bool can_settle = ps5_injector_write_last_cheat_veh(&sess, 0x1FFFFu);
                                rpc_out.rva = GTA6_RVA_SPAWN_VEHICLE;
                                rpc_out.args[0] = sp->hash;
                                has_rpc = true;
                                sp->phase = SPAWN_WAIT_EXEC;
                                sp->rpc_seq = cmd_seq + 1u;
                                ps5_stream_track_spawn(&rt.ps5_world, 0, 0);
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
                            if (sp->finish_op && !sp->settle_active) {
                                announce("Vehicle ready, customization unavailable");
                                sp->finish_op = 0;
                            } else announce("Spawned: %s", sp->name);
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

                // The spawn RPC resets LAST_CHEAT_VEH first. Use one resolved
                // identity for tracking, the optional name and ground settle.
                if (rt.spawn.settle_active && shared.in_gameplay && rt.spawn.phase == SPAWN_IDLE) {
                    DirectSpawnState *sp = &rt.spawn;
                    if (shared.now_us >= sp->settle_start_us &&
                        (shared.now_us - sp->settle_start_us) > UINT64_C(3000000)) {
                        sp->settle_active = false;
                        if (sp->finish_op) announce("Vehicle ready, customization timed out");
                        sp->finish_op = 0;
                    } else {
                        uint32_t lh = 0u;
                        uint64_t lptr = 0u;
                        float lxf[12], lpos[3];
                        if (ps5_injector_read_last_cheat_veh(&sess, &lh) &&
                            lh != 0u && (lh & 0x1FFFFu) != 0x1FFFFu &&
                            ps5_injector_resolve_veh_handle(&sess, lh, &lptr, lxf, lpos)) {
                            if (!sp->settle_handle) {
                                ps5_stream_track_spawn(&rt.ps5_world, lptr, lh);
                                sp->settle_handle = lh;
                                sp->settle_seen_us = shared.now_us;
                            }
                            bool same = lh == sp->settle_handle && lptr == rt.ps5_world.spawn_ptr;
                            if (same && sp->tag_label[0] &&
                                ps5_stream_world_tag_vehicle(&rt.ps5_world, lptr, lh, sp->hash, sp->tag_label))
                                sp->tag_label[0] = 0;
                            if (same && rpc_ready && !cmd.flags &&
                                shared.now_us >= sp->settle_seen_us + UINT64_C(100000)) {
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
                                if (sp->settle_position && (!shared.veh_valid || shared.veh_ptr != lptr) &&
                                    sp->finish_op != GARAGE_LAUNCH) {
                                    cmd.flags |= CAVE_APPLY_XFORM | CAVE_APPLY_VEL;
                                    plog("Spawn settle %s: h=0x%x z=%.2f -> %.2f (dz=%.2f)",
                                         sp->settle_name ? sp->settle_name : "veh",
                                         lh, lpos[2], target_z, cmd.z_nudge);
                                }
                                if (sp->finish_op) {
                                    if (ps5_stream_garage(&rt.ps5_world, sp->finish_op, lptr, lh,
                                                          sp->finish_car, sp->launch_seq)) {
                                        rt.garage_seq = rt.ps5_world.snap.garage.seq;
                                        rt.finish_pending = true;
                                    } else announce("Vehicle ready, customization unavailable");
                                    sp->finish_op = 0;
                                }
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
                        &sess, rt.phone_obj, rt.phone_gen, rt.home.home_index, pout.hide_native_label,
                        ui_circles, ccnt, ui_polys, pcnt, ui_slots, scnt, ++rt.render_seq);
                }
            }

            max_stats_poll(&rt);
            http.log_ring = g_log_buf;
            http.log_ring_len = g_log_len;
            phone_http_tick(&http);
            sleep_ms(4u);
        }

        bool alive = ps5_injector_process_alive(&sess);
        if (alive) ps5_flight_release(&sess);
        if (phys && phys->attached) {
            PhysApplyStats restored;
            phys_app_detach(phys, alive, &restored);
            plog("Physique detached: restored=%u stale=%u failed=%u",
                 restored.written, restored.stale, restored.failed);
        }
        if (ps5_injector_process_alive(&sess) && (rt.stream.remote || rt.stream.active || rt.stream_world_has_script)) {
            rt.local_powers = rt.stream_world_has_script;
            stream_disable(&rt);
            uint64_t end_us = monotonic_us() + UINT64_C(2000000);
            while (ps5_injector_process_alive(&sess) && monotonic_us() < end_us &&
                   (rt.stream.active || rt.local_powers || ps5_stream_world_clear_pending(&rt.ps5_world))) {
                if (rt.local_powers) stream_disable(&rt);
                if (rt.stream_world_bound)
                    ps5_stream_world_sync(&rt.ps5_world, false, rt.in_gameplay);
                stream_tick(&rt.stream, monotonic_us() / 1000);
                if (rt.stream_world_bound)
                    ps5_stream_world_flush_frame(&rt.ps5_world);
                sleep_ms(25u);
            }
            if (rt.local_powers || ps5_stream_world_clear_pending(&rt.ps5_world))
                plog("Power cleanup not acknowledged before shutdown");
        } else {
            reset_power_ui(&rt);
        }
        if (rt.stream_world_bound && ps5_injector_process_alive(&sess))
            ps5_stream_world_restore_water(&rt.ps5_world);
        rt.sess = NULL;
        rt.stream_world_bound = false;
        rt.stream_world_has_script = false;
        rt.attached = false;
        if (rt.max_stats.active)
            max_stats_finish(&rt, lost_ui ? "Phone Menu lost the game UI" : "GTA VI closed before it finished");
        if (g_stop || http.shutdown_requested || lost_ui) {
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
        }
        if (!g_stop && !http.shutdown_requested) {
            plog("%s Returning to standby.", lost_ui ? "Phone Menu no longer owns the UI." : "GTA VI exited.");
            // Never carry requests, flags, pointers or pad state into the next game.
            // Keep a finished job long enough to deliver a pending HTTP response.
            PlayerMaxStatsResult result = rt.max_stats.res;
            memset(&rt, 0, sizeof(rt));
            rt.overlay_enabled = rt.nametags_enabled = true;
            rt.max_stats.res = result;
            rt.ui_conflict = lost_ui && sess.ui_owner == PHONE_UI_OTHER;
            phone_app_init(&rt.app);
            load_creator_files(&rt);
            vanilla_seq_init(&rt.seq);
            addons_init(&rt.addons);
            native_addons_init(&rt.native, &rt.addons, phys, phone_http_loopback_result);
            rt.direct_cf_strength = 10;
            rt.last_child0_children = -1;
            phone_home_reset(&rt.home);
        }
    }

    phys_app_free(phys);
    free(phys);
    phone_http_close(&http);
    if (g_log_fp)
        fclose(g_log_fp);
    close(lock_fd);
    return 0;
}
