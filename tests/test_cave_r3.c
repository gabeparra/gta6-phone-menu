#include "cave_fixture.h"

static _Alignas(16) uint8_t queue[32], pool[0x30], infos[PROP_LIMIT][0x70], hud[32];
static uintptr_t queue_ptr = (uintptr_t)queue, pools[32], hud_mgr = (uintptr_t)hud, factory;
static uint32_t flags[PROP_LIMIT], last_deleted, last_sound;
static uint8_t hud_ready = 1;
static bool loaded = true, floor_ready = true, rejected;
static unsigned submissions, placed, frozen, collision, banners, sounds, requested;
static float pos[3] = {0, 0, 1};
static uint64_t move_xy, move_z;
typedef void (*HudToastFn)(void *, void *);

static void put32(void *p, uint32_t v) { memcpy(p, &v, 4); }
static void put64(void *p, uint64_t v) { memcpy(p, &v, 8); }
static void token(uint32_t *out) { *out = 42; }

static void delete_object(void *p)
{
    for (unsigned i = 0; i < PROP_LIMIT; ++i) {
        if (p != objects[i]) continue;
        CHECK(flags[i] && objects[i][GTA6_ENT_TYPE_OFF] == GTA6_HANDLE_TYPE_OBJECT);
        flags[i] = 0;
        objects[i][GTA6_ENT_TYPE_OFF] = 0;
        last_deleted = i;
        ++deleted;
        return;
    }
    CHECK(false);
}

static void banner(void *manager, void *data)
{
    CHECK(manager == hud);
    uint8_t *msg = data;
    if (ipc.alert.value == BANNER_TICKER) CHECK(data == ipc.alert.text);
    else {
        bool update = ipc.alert.value == BANNER_UPDATE;
        CHECK(*(uint32_t *)(msg+0x40) == (update ? 3u : 4u));
        CHECK(*(float *)(msg+0x44) == (update ? 6.0f : 10.0f));
        CHECK(*(char **)(msg+0x50) == ipc.alert.text);
        CHECK(update ? *(uint32_t *)(msg+0x58) == GTA6_HUD_UPDATE_STYLE :
                       *(uint32_t *)(msg+0x2c) == GTA6_HUD_TOAST_STYLE_HELP);
    }
    ++banners;
}

static void sound(void *manager, uint32_t id, uint32_t bank, int a, int b, float volume)
{
    CHECK(manager == hud && bank == GTA6_CUE_BANK && !a && !b && volume == -100);
    last_sound = id;
    ++sounds;
}

#undef GTA6_RVA_ENTITY_POOLS
#undef GTA6_RVA_OBJECT_QUEUE
#undef GTA6_RVA_OBJECT_TOKEN
#undef GTA6_RVA_ENTITY_DELETE_RAW
#undef GTA6_RVA_CREATE_OBJECT
#undef GTA6_RVA_HUD_TOAST_MGR
#undef GTA6_RVA_HUD_TOAST_READY
#undef GTA6_RVA_HUD_TOAST_FN
#undef GTA6_RVA_HUD_UPDATE
#undef GTA6_RVA_HUD_TICKER
#undef GTA6_RVA_PLAY_CUE
#undef GTA6_RVA_CUE_MANAGER
#define GTA6_RVA_ENTITY_POOLS ((uintptr_t)pools)
#define GTA6_RVA_OBJECT_QUEUE ((uintptr_t)&queue_ptr)
#define GTA6_RVA_OBJECT_TOKEN ((uintptr_t)token)
#define GTA6_RVA_ENTITY_DELETE_RAW ((uintptr_t)delete_object)
#define GTA6_RVA_CREATE_OBJECT factory
#define GTA6_RVA_HUD_TOAST_MGR ((uintptr_t)&hud_mgr)
#define GTA6_RVA_HUD_TOAST_READY ((uintptr_t)&hud_ready)
#define GTA6_RVA_HUD_TOAST_FN ((uintptr_t)banner)
#define GTA6_RVA_HUD_UPDATE ((uintptr_t)banner)
#define GTA6_RVA_HUD_TICKER ((uintptr_t)banner)
#define GTA6_RVA_PLAY_CUE ((uintptr_t)sound)
#define GTA6_RVA_CUE_MANAGER ((uintptr_t)hud)
#include "cave_alerts.h"
#include "cave_teleports.h"
#include "cave_props.h"

static int make_object(void *q, void *data, int zero, void *aux, ObjectResult *result, ObjectOptions opts)
{
    PropJob *job = &ipc.props;
    uint8_t *buf = data;
    CHECK(q == queue && buf == job->params && !zero && aux == buf + 0xc0);
    CHECK(result == &job->result && !result->ready && result->id == UINT32_MAX);
    CHECK(!opts.words[0] && !opts.words[15] && *(uint32_t *)(buf+0x7c) == 42);
    const PropPlacement *p = &job->build.items[job->index];
    CHECK(*(uint64_t *)(buf+0x60) == prop_model(p->kind));
    CHECK(!memcmp(buf+0x40, &p->point, sizeof(p->point)));
    CHECK(!memcmp(buf+0x20, p->forward, sizeof(p->forward)));
    CHECK(*(float *)(buf+0x10) == p->forward[1] && *(float *)(buf+0x14) == -p->forward[0]);
    ++submissions;
    return rejected ? -1 : 27;
}

static void complete(unsigned i)
{
    ObjectResult *r = &ipc.props.result;
    CHECK(!r->ready && r->id == 27 && i < PROP_LIMIT && !flags[i]);
    uint32_t h = (1u << 22) | (4u << 17) | i;
    flags[i] = (1u << 17) | 1;
    objects[i][GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_OBJECT;
    put32(objects[i]+GTA6_ENT_HANDLE_OFF, h);
    put64(objects[i]+GTA6_ENT_MODEL_INFO_OFF, (uintptr_t)infos[i]);
    memcpy(infos[i]+GTA6_MODEL_INFO_HASH_OFF, ipc.props.params+0x60, 8);
    r->handle = h;
    r->ready = 1;
}

static bool record(uint64_t rva, uint64_t *a, uint32_t n, uint64_t *ret)
{
    switch (rva) {
    case GTA6_NAT_REQUEST_MODEL: ++requested; break;
    case GTA6_NAT_RELEASE_MODEL: ++releases; break;
    case GTA6_NAT_HAS_MODEL_LOADED: ret[0] = loaded; break;
    case GTA6_NAT_IS_MODEL_VALID: case GTA6_NAT_IS_MODEL_CDIMAGE: ret[0] = 1; break;
    case GTA6_NAT_PLACE_OBJECT:
        CHECK(n == 4 && a[0] >= 100 && !a[1] && !a[2] && !a[3]);
        ++placed;
        return true;
    case GTA6_NAT_FREEZE_ENTITY:
        CHECK(n == 3 && a[0] >= 100 && !a[1] && a[2] == 1);
        ++frozen;
        return true;
    case GTA6_NAT_PROBE_FLOOR:
        CHECK(n == 4 && a[2] == 1 && a[3]);
        *(float *)a[3] = 0;
        ret[0] = floor_ready ? 2 : 0;
        return true;
    case GTA6_NAT_REQUEST_COLLISION:
        CHECK(n == 4 && !a[2] && !a[3]);
        ++collision;
        return true;
    case GTA6_NAT_SET_ENT_COORDS:
        CHECK(n == 8 && a[0] == 1 && !a[1] && a[4] == GTA6_KEEP_HEADING_BITS &&
              !a[5] && !a[6] && !a[7] && no_fall);
        move_xy = a[2];
        move_z = a[3];
        ++coords;
        return true;
    default: return false;
    }
    CHECK(n == 2 && a[0] == prop_model(ipc.props.build.items[ipc.props.index].kind));
    return true;
}

static bool step(bool stop) { return prop_tick(&shared, &ipc, ped, pos, true, stop); }

static void begin(CreatorAction op, unsigned value)
{
    PropJob *j = &ipc.props;
    CHECK(j->seq == j->ack && !j->phase);
    j->owner[0] = 1;
    j->op = op;
    j->value = value;
    ++j->seq;
    CHECK(step(false));
}

static void submit(unsigned kind)
{
    // Props fan out in front of the player: centre, right, left, further right, further left, next row.
    unsigned n = ipc.props.count, k = n % 5;
    float side = (float)((int)((k + 1) / 2) * ((k & 1) ? 5 : -5)) * 0.5f;
    begin(CREATOR_SPAWN, kind);
    CHECK(ipc.props.phase == PROP_STREAM && step(false) && ipc.props.phase == PROP_SUBMITTED);
    CHECK(ipc.props.build.items[0].point.xyz[0] == pos[0] + side);
    CHECK(ipc.props.build.items[0].point.xyz[1] == pos[1] + 4 + 3 * (float)(n / 5));
    CHECK(ipc.props.build.items[0].point.xyz[2] == 1.0f - 0.9f);
}

static void test_props(void)
{
    PropJob *j = &ipc.props;
    for (unsigned i = 0; i < PROP_LIMIT; ++i) {
        submit(i % PROP_COUNT);
        complete(i);
        CHECK(step(false) && j->ack == j->seq && j->ok && j->count == i+1);
    }
    CHECK(placed == PROP_LIMIT && frozen == placed && requested == releases);
    begin(CREATOR_SPAWN, PROP_RAMP);
    CHECK(!j->ok && j->count == PROP_LIMIT && submissions == PROP_LIMIT);
    begin(CREATOR_SAVE_BUILD, 1);
    CHECK(j->ok && j->build.count == PROP_LIMIT && j->build.items[1].kind == PROP_BOWLING_RAMP);
    begin(CREATOR_DELETE_LAST, 0);
    CHECK(j->ok && deleted == 1 && last_deleted == PROP_LIMIT-1);
    // Recycled handles, foreign models and stale GUIDs are never deleted.
    put32(objects[2]+GTA6_ENT_HANDLE_OFF, 7);
    put64(infos[3]+GTA6_MODEL_INFO_HASH_OFF, GTA6_PROP_RAMP);
    j->pool[4].guid[0] = 0;
    ++j->clear_seq;
    CHECK(step(false) && j->clear_ack == j->clear_seq && !j->count);
    CHECK(deleted == PROP_LIMIT-3 && last_deleted == 0 && flags[2] && flags[3] && flags[4]);
    begin(CREATOR_DELETE_LAST, 0);
    CHECK(!j->ok);
    // Batch rollback must leave an existing object in place.
    submit(PROP_RAMP);
    complete(0);
    CHECK(step(false) && j->count == 1);
    j->build.count = 2;
    j->build.items[1] = j->build.items[0];
    j->build.items[1].point.xyz[0] = 200;
    begin(CREATOR_LOAD, 1);
    CHECK(step(false));
    complete(1);
    CHECK(step(false) && j->count == 2 && j->phase == PROP_NEXT);
    CHECK(step(false) && step(false) && !j->ok && j->count == 1 && flags[0] && !flags[1]);
    // Closing the module discards only its unfinished request.
    submit(PROP_CONE);
    j->cancel = j->seq;
    CHECK(step(false) && j->phase == PROP_DRAIN);
    complete(1);
    CHECK(step(false) && !j->ok && j->count == 1 && flags[0] && !flags[1]);
    // A successful two-object load preserves the previous build.
    j->build.count = 2;
    j->build.items[1] = j->build.items[0];
    j->build.items[1].point.xyz[0] = 6;
    begin(CREATOR_LOAD, 1);
    CHECK(step(false));
    complete(1);
    CHECK(step(false) && step(false) && step(false));
    complete(5);
    CHECK(step(false) && j->ok && j->count == 3 && frozen == placed);
    // Stop after submission waits for completion and disposes of late output.
    submit(PROP_BALL);
    CHECK(!step(true) && !j->count && !flags[0] && j->seq != j->ack);
    complete(0);
    CHECK(step(true) && j->seq == j->ack && !j->ok && !j->count && !flags[0]);
    submit(PROP_CONE);
    ++j->clear_seq;
    CHECK(!step(false) && j->clear_seq != j->clear_ack);
    complete(0);
    CHECK(step(false) && !flags[0] && j->clear_seq == j->clear_ack);
    submit(PROP_SOFA);
    complete(0);
    pos[1] = 3; // the player moved into the requested site
    CHECK(step(false) && !j->ok && !flags[0]);
    pos[1] = 0;
    submit(PROP_HAY);
    ipc.script_us = j->deadline;
    CHECK(step(false) && j->phase == PROP_DRAIN && j->seq != j->ack);
    complete(0);
    CHECK(step(false) && !flags[0] && !j->ok);
    submit(PROP_TOILET);
    complete(0);
    flags[0] += 1u << 17; // pool generation changed before adoption
    CHECK(step(false) && !j->ok && !j->count && flags[0]);
    loaded = false;
    begin(CREATOR_SPAWN, PROP_DUMPSTER);
    CHECK(step(false) && j->seq != j->ack);
    ipc.script_us = j->deadline;
    CHECK(step(false) && !j->ok && j->seq == j->ack);
    loaded = true;
    ground = false;
    begin(CREATOR_SPAWN, PROP_RAMP);
    CHECK(step(false) && j->seq != j->ack); // the floor check keeps asking until the deadline
    ipc.script_us = j->deadline;
    CHECK(step(false) && !j->ok && j->seq == j->ack);
    ground = true;
    rejected = true;
    begin(CREATOR_SPAWN, PROP_RAMP);
    CHECK(step(false) && !j->ok && j->seq == j->ack);
    rejected = false;
    begin(CREATOR_SPAWN, PROP_RAMP);
    ++j->clear_seq;
    CHECK(step(false) && !j->ok && j->clear_ack == j->clear_seq);
    airborne = true;
    begin(CREATOR_SPAWN, PROP_RAMP);
    CHECK(!j->ok && j->seq == j->ack);
    airborne = false;
    begin(CREATOR_SPAWN, PROP_COUNT);
    CHECK(!j->ok && j->seq == j->ack && requested == releases);
}

static void travel(void) { teleport_tick(&shared, &ipc, ped, pos, true); }

static void visit(CreatorAction op, unsigned value)
{
    TeleportJob *j = &ipc.visit;
    CHECK(j->ack == j->seq);
    j->owner[0] = 1;
    j->op = op;
    j->value = value;
    ++j->seq;
    travel();
}

static void test_teleports(void)
{
    TeleportJob *j = &ipc.visit;
    visit(CREATOR_SAVE_POINT, 1);
    CHECK(j->ok && !memcmp(j->point.xyz, pos, sizeof(pos)) && !coords);
    airborne = true;
    visit(CREATOR_SAVE_POINT, 1);
    CHECK(!j->ok && !coords);
    airborne = false;
    j->point = (Location){{3, 5, 1}};
    floor_ready = false;
    visit(CREATOR_SAVED, 1);
    CHECK(j->seq != j->ack && !coords && collision == 1);
    floor_ready = true;
    j->cancel = j->seq;
    travel();
    CHECK(j->seq == j->ack && !j->ok && !coords);
    ray_target = 2;
    car[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_VEHICLE;
    visit(CREATOR_SAVED, 1);
    CHECK(j->seq != j->ack && !coords); // a vehicle can move away: never a landing surface
    ray_target = 0;
    travel();
    CHECK(j->ok && j->seq == j->ack && coords == 1 && move_xy == pack_f32_pair(3,5));
    CHECK(move_z == f32_bits(1) && no_fall);
    ipc.script_us = ipc.drop_until;
    travel();
    CHECK(!ipc.drop_until && !no_fall && !ipc.sjump_nofall_on);
    ground = false;
    visit(CREATOR_PRESET, PLACE_POLICE);
    ipc.script_us = j->deadline;
    travel();
    CHECK(!j->ok && j->seq == j->ack && coords == 1 && !no_fall);
    visit(CREATOR_SAVED, 1);
    j->owner[0] = 9;
    travel();
    CHECK(!j->ok && j->seq == j->ack && coords == 1);
    visit(CREATOR_PRESET, PLACE_MANSION);
    teleport_tick(&shared, &ipc, NULL, NULL, false);
    CHECK(!j->ok && j->seq == j->ack && coords == 1);
    ground = true;
    visit(CREATOR_PRESET, PLACE_SPACE_DROP);
    CHECK(j->ok && coords == 2 && move_z == f32_bits(4001) && move_xy == 0);
    CHECK(no_fall && ipc.drop_until == ipc.script_us + 120000000u && !ipc.sjump_deadline_us);
    // The drop is tracked by height, not by the in-air native (false during a free fall on hardware).
    float *height = (float *)(ped + 0x78), home = *height;
    unsigned moves_before = coords;
    airborne = false;
    travel();
    CHECK(no_fall && !ipc.drop_airborne); // still at the start height: nothing armed
    *height = home + 4000.0f;
    travel();
    CHECK(ipc.drop_airborne == 1 && coords == moves_before);
    *height = home + 900.0f;
    travel();
    CHECK(ipc.drop_airborne == 1 && coords == moves_before);
    // Soft landing 50 m up: stop the fall, move the player home once, keep protection three more seconds.
    *height = home + 40.0f;
    travel();
    CHECK(ipc.drop_airborne == 2 && coords == moves_before + 1 && no_fall);
    CHECK(ipc.drop_until == ipc.script_us + 3000000u);
    *height = home;
    travel();
    CHECK(coords == moves_before + 1 && no_fall); // only once
    ipc.script_us = ipc.drop_until;
    travel();
    CHECK(!no_fall && !ipc.drop_until && !ipc.drop_airborne);
    // Frozen at the top (seen after a landmark teleport): no fall after eight seconds brings him home too.
    visit(CREATOR_PRESET, PLACE_SPACE_DROP);
    moves_before = coords;
    *height = home + 4000.0f;
    travel();
    ipc.script_us += 7000000u;
    travel();
    CHECK(ipc.drop_airborne == 1 && coords == moves_before);
    ipc.script_us += 2000000u;
    travel();
    CHECK(ipc.drop_airborne == 2 && coords == moves_before + 1 && no_fall);
    *height = home;
    ipc.script_us = ipc.drop_until;
    travel();
    CHECK(!no_fall && !ipc.drop_until);
    // An ordinary landmark move never arms the soft landing and still uses the in-air native.
    visit(CREATOR_PRESET, PLACE_MANSION);
    CHECK(ipc.drop_home[2] < -30000.0f);
    moves_before = coords;
    airborne = true;
    travel();
    airborne = false;
    travel();
    CHECK(ipc.drop_airborne == 2 && coords == moves_before && no_fall);
    ipc.script_us = ipc.drop_until;
    travel();
    CHECK(!no_fall && !ipc.drop_until);
    ipc.keep_flags = KEEP_NO_FALL;
    visit(CREATOR_PRESET, PLACE_SPACE_DROP);
    ipc.script_us = ipc.drop_until;
    travel();
    CHECK(no_fall && !ipc.drop_until && !ipc.sjump_nofall_on);
    ipc.keep_flags = 0;
    ipc.sjump_deadline_us = ipc.script_us + UINT64_C(125000000);
    visit(CREATOR_PRESET, PLACE_SPACE_DROP);
    ipc.script_us = ipc.drop_until;
    travel();
    CHECK(no_fall && ipc.sjump_nofall_on);
    clear_legacy(&shared, &ipc);
    CHECK(!no_fall && !ipc.drop_until && !ipc.sjump_deadline_us);
    visit(CREATOR_PRESET, PLACE_SPACE_DROP);
    moves_before = coords;
    cancel_travel(&shared, &ipc, ped, false);
    CHECK(coords == moves_before);
    cancel_travel(&shared, &ipc, ped, true);
    CHECK(coords == moves_before + 1 && move_z == f32_bits(pos[2] + 1));
    clear_legacy(&shared, &ipc);
    CHECK(!ipc.drop_until && !no_fall);
}

static void test_alerts(void)
{
    AlertJob *j = &ipc.alert;
    j->op = CREATOR_BANNER;
    strcpy(j->text, "hello");
    for (unsigned i = 0; i < BANNER_COUNT; ++i) {
        j->value = i;
        ++j->seq;
        alert_tick(&shared, j, false);
        CHECK(j->seq == j->ack && j->ok && banners == i+1);
        alert_tick(&shared, j, false);
        CHECK(banners == i+1);
    }
    hud_ready = 0;
    ++j->seq;
    alert_tick(&shared, j, false);
    CHECK(!j->ok && banners == BANNER_COUNT);
    hud_ready = 1;
    j->op = CREATOR_CUE;
    uint32_t ids[] = {GTA6_CUE_POSITIVE, GTA6_CUE_NEUTRAL, GTA6_CUE_NEGATIVE, GTA6_CUE_OBJECTIVE};
    for (unsigned i = 0; i < CUE_COUNT; ++i) {
        j->value = i;
        ++j->seq;
        alert_tick(&shared, j, false);
        CHECK(j->ok && sounds == i+1 && last_sound == ids[i]);
    }
    ++j->seq;
    alert_tick(&shared, j, true);
    CHECK(!j->ok && sounds == CUE_COUNT);
    ++j->seq;
    j->value = CUE_COUNT;
    alert_tick(&shared, j, false);
    CHECK(!j->ok && sounds == CUE_COUNT);
}

int main(void)
{
    (void)model_command;
    (void)model;
    (void)traffic_power;
    (void)observe_actor;
    post(SP_SYNC_CLOCK, 0, 1);
    tick(true);
    ped[GTA6_ENT_TYPE_OFF] = GTA6_HANDLE_TYPE_PED;
    put32(ped + GTA6_ENT_XFORM_OFF + 0x14, f32_bits(1));
    ipc.legacy_owner[0] = ipc.player_guid[0] = 1;
    extra_native = record;
    factory = (uintptr_t)make_object;
    put32(queue+0x1c, 1);
    pools[4] = (uintptr_t)pool;
    put64(pool+GTA6_POOL_BASE_OFF, (uintptr_t)objects);
    put64(pool+GTA6_POOL_FLAGS_OFF, (uintptr_t)flags);
    put32(pool+GTA6_POOL_STRIDE_OFF, sizeof(objects[0]));
    put32(pool+GTA6_POOL_CAP_OFF, PROP_LIMIT);
    put32(pool+GTA6_POOL_ACTIVE_MASK_OFF, 1);
    test_props();
    test_teleports();
    test_alerts();
    printf("test_cave_r3: PASS (%u checks)\n", checks);
}
