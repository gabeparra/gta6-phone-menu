#define _POSIX_C_SOURCE 200809L
#include "creator_host.h"
#include "stream_trigger.h"
#include "gta6_offsets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static unsigned checks, waypoints, submissions;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", \
    __FILE__, __LINE__, #x); exit(1); } } while (0)
static CreatorHost host;
static StreamEffects effects;
static Ps5StreamWorld world;
static StreamIpcBlock b = {
    .magic = STREAM_IPC_MAGIC, .version = STREAM_IPC_VERSION, .ready = 1,
    .script_ticks = 1, .snap_seq = 2, .in_gameplay = 1, .player_ped_ptr = 1,
    .player_model = GTA6_STORY_MODEL_A, .player_guid = {123, 456},
    .player_on_foot = 1, .player_dry = 1
};
static bool unreadable;
static size_t reject = SIZE_MAX;
static char catalog[32256];

static bool read_snap_seq(void *ctx, uint32_t *seq)
{
    *seq = ((StreamIpcBlock *)ctx)->snap_seq;
    return !unreadable;
}

static bool read_ipc(void *ctx, StreamIpcBlock *out)
{
    CHECK(ctx == &b);
    if (unreadable) return false;
    *out = b;
    return true;
}

static bool write_ipc(void *ctx, size_t off, const void *src, size_t len)
{
    CHECK(ctx == &b && off < sizeof(b) && len && len <= sizeof(b)-off);
    if (off == reject) return false;
    memcpy((char *)ctx + off, src, len);
    return true;
}

static bool creator(void *ctx, CreatorAction op, unsigned value, const char *text)
{
    CHECK(ctx == &host && (unsigned)op < CREATOR_REMOTE_COUNT);
    ++submissions;
    return creator_submit(ctx, &world, op, value, text, true);
}

static bool waypoint(void *ctx)
{
    CHECK(ctx == &host);
    ++waypoints;
    return true;
}

static bool send_request(const char *json)
{
    StreamTriggerOps ops = {.ctx = &host, .creator = creator, .tp_waypoint = waypoint};
    char out[256];
    return stream_trigger_dispatch(&effects, &ops, 100, NULL, NULL, json, out, sizeof(out)) > 0;
}

#define SEND(action, params) send_request("{\"params\":{" params "},\"action\":\"" action "\"}")
#define SPAWN SEND("spawn_prop", "\"prop\":\"ramp\"")
#define VISIT SEND("tp_preset", "\"place\":\"prison\"")
#define LOAD SEND("load_prop_build", "\"slot\":5")
#define GO SEND("tp_saved_slot", "\"slot\":10")

static size_t discover(bool hook)
{
    size_t len = stream_trigger_catalog_json(&effects, hook, catalog, sizeof(catalog));
    CHECK(len && len == strlen(catalog) && len < sizeof(catalog));
    return len;
}

static void test_gates(void)
{
    CHECK(!SPAWN && !VISIT && !effects.allow_remote_props && !effects.allow_remote_teleports);
    CHECK(stream_set_remote(&effects, true, 1));
    size_t normal = discover(true);
    CHECK(!strstr(catalog, "spawn_prop") && !strstr(catalog, "tp_preset") && !strstr(catalog, "skydive"));
    CHECK(strstr(catalog, "banner_alert") && strstr(catalog, "play_cue"));
    CHECK(!SPAWN && !VISIT && !SEND("waypoint", "") && !SEND("TP_WAYPOINT", ""));
    effects.allow_remote_props = true;
    discover(true);
    CHECK(strstr(catalog, "spawn_prop") && !strstr(catalog, "tp_saved_slot") && !VISIT);
    effects.allow_remote_props = false;
    effects.allow_remote_teleports = true;
    discover(true);
    CHECK(!strstr(catalog, "clear_props") && strstr(catalog, "tp_saved_slot") && !SPAWN);
    CHECK(SEND("waypoint", "") && waypoints == 1 && !submissions);
    effects.allow_remote_props = true;
    discover(false);
    CHECK(!strstr(catalog, "spawn_prop") && !strstr(catalog, "tp_preset") && !strstr(catalog, "play_cue"));
    size_t all = discover(true);
    CHECK(all > normal && !strstr(catalog, "mission_replay") && !strstr(catalog, "request_ipl"));
    CHECK(!stream_trigger_catalog_json(&effects, true, catalog, all));
    CHECK(!SEND("mission_replay", "") && !SEND("request_ipl", "") && !SEND("remove_ipl", ""));
    CHECK(!SEND("save_prop_build", "") && !SEND("delete_prop_build", "\"slot\":1"));
    CHECK(!SEND("save_location", "") && !SEND("delete_location", "\"slot\":1"));
    CHECK(!SEND("allow_remote_props", "") && !SEND("allow_remote_teleports", ""));
    CHECK(!SEND("spawn_prop", "") && !SEND("spawn_prop", "\"prop\":\"unknown\""));
    CHECK(!SEND("tp_preset", "") && !SEND("tp_preset", "\"place\":\"123\""));
    CHECK(!SEND("load_prop_build", "") && !SEND("load_prop_build", "\"slot\":6"));
    CHECK(!SEND("tp_saved_slot", "\"slot\":0") && !SEND("tp_saved_slot", "\"slot\":11"));
    CHECK(!SEND("tp_saved_slot", "\"slot\":1.5") && !SEND("tp_saved_slot", "\"slot\":\"1\""));
    CHECK(!SEND("banner_alert", "\"text\":\"hello\"") && !SEND("play_cue", ""));
    CHECK(!SEND("banner_alert", "\"style\":\"chrome\",\"text\":\"hello\""));
    CHECK(!SEND("play_cue", "\"cue\":\"unknown\"") && !submissions);
    CHECK(send_request("{\"action\":\"spawn_prop\",\"phase\":\"end\"}") && !submissions);
    printf("creator catalog: %zu bytes with modules locked, %zu bytes with both enabled\n", normal, all);
}

static void test_jobs(void)
{
    CHECK(!LOAD && !GO && !SEND("delete_last_prop", ""));
    CHECK(!creator_submit(&host, &world, CREATOR_SAVE_POINT, 1, NULL, true));
    CHECK(VISIT && creator_gate(&host, &world, &effects, CREATOR_ALLOW_PROPS, false));
    CHECK(!b.visit.cancel && !effects.allow_remote_props && effects.allow_remote_teleports);
    CHECK(creator_gate(&host, &world, &effects, CREATOR_ALLOW_TP, false));
    CHECK(b.visit.cancel == b.visit.seq && !VISIT);
    b.visit.ack = b.visit.seq;
    CHECK(!strcmp(creator_poll(&host, &world), "Remote request stopped"));
    CHECK(creator_submit(&host, &world, CREATOR_PRESET, PLACE_OPERA, NULL, false));
    CHECK(creator_gate(&host, &world, &effects, CREATOR_ALLOW_TP, false) && !b.visit.cancel);
    b.visit.ack = b.visit.seq;
    CHECK(creator_poll(&host, &world));
    CHECK(creator_gate(&host, &world, &effects, CREATOR_ALLOW_TP, true));
    CHECK(creator_gate(&host, &world, &effects, CREATOR_ALLOW_PROPS, true));
    b.player_on_foot = 0;
    CHECK(!SPAWN && !VISIT);
    b.player_on_foot = 1;
    b.player_dry = 0;
    CHECK(!SPAWN && !VISIT);
    b.player_dry = 1;
    b.dog_swapped = 1;
    CHECK(!SPAWN && !VISIT);
    b.dog_swapped = 0;
    unreadable = true;
    CHECK(!SPAWN);
    unreadable = false;
    reject = offsetof(StreamIpcBlock, props.seq);
    CHECK(!SPAWN && !b.props.seq && !host.pending);
    reject = SIZE_MAX;
    CHECK(SPAWN && b.props.seq == 1 && b.props.value == PROP_RAMP && b.props.owner[1] == 456);
    CHECK(!SPAWN && !VISIT && !creator_poll(&host, &world));
    CHECK(creator_gate(&host, &world, &effects, CREATOR_ALLOW_PROPS, false));
    CHECK(b.props.cancel == b.props.seq && !SPAWN && effects.allow_remote_teleports);
    CHECK(creator_gate(&host, &world, &effects, CREATOR_ALLOW_PROPS, true));
    CHECK(SEND("clear_props", "") && b.props.clear_seq == 1 && !host.pending && !SPAWN && !VISIT);
    b.props.clear_ack = b.props.clear_seq;
    b.props.ack = b.props.seq;
    CHECK(SEND("spawn_prop", "\"prop\":\"bowling_ramp\"") && b.props.value == PROP_BOWLING_RAMP);
    b.props.ack = b.props.seq;
    b.props.ok = b.props.count = 1;
    unreadable = true;
    CHECK(!creator_poll(&host, &world) && host.pending);
    unreadable = false;
    CHECK(creator_poll(&host, &world) && !host.pending);
    CHECK(creator_submit(&host, &world, CREATOR_SAVE_BUILD, 5, NULL, false));
    CHECK(!creator_submit(&host, &world, CREATOR_DELETE_BUILD, 5, NULL, false));
    b.props.build = (PropBuild){.count = 1, .items = {{PROP_BOWLING_RAMP, {{1,2,3}}, {0,1}}}};
    b.props.ack = b.props.seq;
    CHECK(!strcmp(creator_poll(&host, &world), "Build saved"));
    CHECK(SEND("delete_last_prop", "") && b.props.op == CREATOR_DELETE_LAST);
    b.props.ack = b.props.seq;
    b.props.count = 0;
    CHECK(creator_poll(&host, &world) && LOAD && b.props.build.items[0].kind == PROP_BOWLING_RAMP);
    b.props.ack = b.props.seq;
    b.props.count = PROP_LIMIT;
    CHECK(creator_poll(&host, &world) && !LOAD && !SPAWN);
    CHECK(creator_submit(&host, &world, CREATOR_DELETE_BUILD, 5, NULL, false) && !LOAD);
    CHECK(VISIT && b.visit.value == PLACE_PRISON &&
          !memcmp(&b.visit.point, &landmarks[PLACE_PRISON], sizeof(Location)));
    b.visit.ack = b.visit.seq;
    b.visit.ok = 0;
    CHECK(creator_poll(&host, &world) && !host.pending);
    CHECK(SEND("tp_preset", "\"place\":\"space_drop\"") && b.visit.value == PLACE_SPACE_DROP);
    b.visit.ack = b.visit.seq;
    CHECK(creator_poll(&host, &world));
    CHECK(creator_submit(&host, &world, CREATOR_SAVE_POINT, 10, NULL, false));
    b.visit.ack = b.visit.seq;
    b.visit.point = landmarks[PLACE_CENTER];
    CHECK(creator_poll(&host, &world) && !GO); // failed capture stays empty
    CHECK(creator_submit(&host, &world, CREATOR_SAVE_POINT, 10, NULL, false));
    b.visit.point = landmarks[PLACE_CENTER];
    b.visit.ack = b.visit.seq;
    b.visit.ok = 1;
    CHECK(!strcmp(creator_poll(&host, &world), "Location saved"));
    CHECK(GO && !memcmp(&b.visit.point, &landmarks[PLACE_CENTER], sizeof(Location)));
    b.visit.ack = b.visit.seq;
    CHECK(creator_poll(&host, &world));
    CHECK(creator_submit(&host, &world, CREATOR_DELETE_POINT, 10, NULL, false) && !GO);
    CHECK(!SEND("banner_alert", "\"text\":\"~~  \",\"style\":\"update\""));
    CHECK(SEND("banner_alert", "\"text\":\" ~hi~  world \",\"style\":\"ticker\""));
    CHECK(b.alert.value == BANNER_TICKER && !strcmp(b.alert.text, "hi world"));
    CHECK(!SEND("play_cue", "\"cue\":\"positive\""));
    b.alert.ack = b.alert.seq;
    CHECK(SEND("play_cue", "\"cue\":\"objective\"") && b.alert.value == CUE_OBJECTIVE);
    CHECK(SEND("clear", "") && b.clear_seq == 1 && !VISIT && !SEND("clear_props", ""));
    b.clear_ack = b.clear_seq;
    CHECK(stream_set_remote(&effects, false, 1) && !effects.allow_remote_props &&
          !effects.allow_remote_teleports && !VISIT);
}

int main(void)
{
    const Ps5StreamOps ops = {.ctx = &b, .read_snap_seq = read_snap_seq, .read_ipc = read_ipc, .write_ipc_range = write_ipc};
    ps5_stream_world_init(&world, &ops, true);
    ps5_stream_world_sync(&world, false, true);
    CHECK(stream_bind(&effects, &world.host));
    char dir[] = "build/creator-XXXXXX", props[96], tp[96];
    CHECK(mkdtemp(dir));
    snprintf(props, sizeof(props), "%s/props.json", dir);
    snprintf(tp, sizeof(tp), "%s/teleports.json", dir);
    creator_init(&host, props, tp);
    CHECK(host.locations_ok && host.builds_ok);
    test_gates();
    test_jobs();
    CHECK(!remove(props) && !remove(tp) && !rmdir(dir));
    printf("test_creator: PASS (%u checks)\n", checks);
}
