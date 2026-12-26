// Exercise the same script-thread state machine as the XO build, with local
// entity buffers and a recording dispatcher. Nothing here opens a game process.
#include "cave_ipc.h"
#include "gta6_offsets.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xmmintrin.h>

static unsigned checks, calls, releases, spawned, deleted, god, applied;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", \
    __FILE__, __LINE__, #x); exit(1); } } while (0)

static PhoneShared shared;
static StreamIpcBlock ipc;

// Record the actual output addresses retained by a movie. Even when the
// payload is detached these nodes must remain linked in both directions.
typedef struct {
    CaveUiVal *nodes[HUD_VALUES + 1];
    unsigned count;
} FixtureMovie;

static inline void fixture_link(FixtureMovie *movie, CaveUiVal *out, uint64_t value)
{
    CHECK(movie->count < HUD_VALUES + 1 && !out->type && !out->value);
    CHECK(out->reserved0 == UINT64_MAX && out->reserved1 == UINT64_MAX && !out->reserved2);
    CaveUiVal *prev = movie->count ? movie->nodes[movie->count - 1] : NULL;
    if (prev) prev->reserved1 = (uintptr_t)out;
    out->reserved0 = (uintptr_t)prev;
    out->reserved1 = 0;
    out->reserved2 = (uintptr_t)movie;
    out->type = 0x48;
    out->value = value;
    movie->nodes[movie->count++] = out;
}

static inline void fixture_check_links(const FixtureMovie *movie)
{
    for (unsigned i = 0; i < movie->count; ++i) {
        const CaveUiVal *v = movie->nodes[i];
        CHECK(v->type == 0x48 && v->value && v->reserved2 == (uintptr_t)movie);
        CHECK(v->reserved0 == (i ? (uintptr_t)movie->nodes[i - 1] : 0));
        CHECK(v->reserved1 == (i + 1 < movie->count ? (uintptr_t)movie->nodes[i + 1] : 0));
    }
}

static inline void fixture_unload(FixtureMovie *movie)
{
    fixture_check_links(movie);
    while (movie->count) movie->nodes[--movie->count]->type = 0;
}

static _Alignas(16) uint8_t ped[256], car[256], model[0x270], seats[256], animals[4][256];
static uint8_t lights = 1;
static _Alignas(16) uint8_t appearance[0x310];
static uintptr_t ped_pool, ped_states, blip_pool, incident_pool, index_ptr, item_ptr;
static uint32_t max_wanted = 5, max_wanted_aux = 5, wanted_stars;
static int32_t fast_incident = -1;
static bool incident_is_active;
static unsigned wanted_events, wanted_clears_a, wanted_clears_b, incident_clears, max_wanted_sets;
static uint32_t last_cheat, car_handle = 2;
static struct { uint32_t current, next; float blend; } sky_blend;
static uint32_t sky_count;
static uint64_t sky_table;
#undef GTA6_RVA_WEATHER_CUR_IDX
#undef GTA6_RVA_WEATHER_NEXT_IDX
#undef GTA6_RVA_WEATHER_BLEND
#undef GTA6_RVA_WEATHER_TABLE_COUNT
#undef GTA6_RVA_WEATHER_TABLE_PTR
#define GTA6_RVA_WEATHER_CUR_IDX ((uintptr_t)&sky_blend.current)
#define GTA6_RVA_WEATHER_NEXT_IDX (GTA6_RVA_WEATHER_CUR_IDX + 4)
#define GTA6_RVA_WEATHER_BLEND (GTA6_RVA_WEATHER_CUR_IDX + 8)
#define GTA6_RVA_WEATHER_TABLE_COUNT ((uintptr_t)&sky_count)
#define GTA6_RVA_WEATHER_TABLE_PTR ((uintptr_t)&sky_table)
static float forward[3] = {1,0,0};
static uint64_t in_vehicle = 2, ray_target, last_vehicle;
static bool shooting, rendering, created, failed_create;
static unsigned destroyed, changes, resets, police, grade, guard, minutes, coords;
static unsigned attachments, points, positions, rotations, ray_status = 2;
static uint32_t painted, removed;
static bool ground = true, downward;
static uint64_t mock_map;
static uint32_t health, visible, scale, blackout, drunk, cam, ammo, reload, belt, flag, velocity;
static unsigned light_calls, fx, trick_calls, fixes, refill, density, knockout, flee, wash, tyres, upright, explode;
static bool ready, live = true, swim;
static uint64_t actor = 1, ambient_guid_hi, ragdolled_ped;
static bool airborne;
static unsigned no_fall, tasks_cleared, ragdoll_enabled;
static bool (*extra_native)(uint64_t, uint64_t *, uint32_t, uint64_t *);
static _Alignas(16) uint8_t objects[PROP_LIMIT][256];
typedef struct { uint64_t a, b; } PedVarRet;
typedef struct { uint64_t words[8]; } PedVarOptions;
typedef PedVarRet (*PedVarLookupFn)(uint64_t, int);
typedef void (*PedVarReqFn)(void *, int, void *, PedVarOptions);
typedef void (*PedVarRelFn)(void *);
typedef void (*GetGuidFn)(void *, uint64_t *, int);
typedef void (*SetEntFlagFn)(void *, uint32_t, int);
typedef void (*EntityDeleteRawFn)(void *);
typedef uint8_t *(*GetCompFn)(uint32_t);

static void cave_zero_u64(uint64_t *p, uint32_t n) { memset(p, 0, n * sizeof(*p)); }
static void cave_zero_u8(uint8_t *p, uint32_t n) { memset(p, 0, n); }
static uint32_t f32_bits(float v) { uint32_t u; memcpy(&u, &v, 4); return u; }
static uint64_t pack_f32_pair(float a, float b) { return f32_bits(a) | (uint64_t)f32_bits(b) << 32; }
static bool vma_r(PhoneShared *s, uint64_t addr, uint64_t n) { (void)s; return addr && n <= 0x10000; }
#define SCE_KERNEL_PROT_CPU_READ 1u
#define SCE_KERNEL_PROT_CPU_WRITE 2u
static bool vma_ok(PhoneShared *s, uint64_t addr, uint64_t n, uint32_t prot)
{ return prot == 3u && vma_r(s, addr, n); }
static void read_pos(PhoneShared *s, const uint8_t *ent, float *p)
{
    (void)s;
    memset(p, 0, 3 * sizeof(float));
    // Local fixture positions for the ambient pedestrian and the drop.
    if (ent == animals[0] || ent == animals[1]) memcpy(p, ent + 0x70, 3 * sizeof(float));
    if (ent == ped) memcpy(&p[2], ent + 0x78, sizeof(float));
}
static uint32_t handle_of(const uint8_t *ent)
{
    if (ent[GTA6_ENT_TYPE_OFF] == GTA6_HANDLE_TYPE_OBJECT ||
        (ent[GTA6_ENT_TYPE_OFF] == GTA6_HANDLE_TYPE_VEHICLE && ent != car &&
         *(const uint32_t *)(ent + GTA6_ENT_HANDLE_OFF))) {
        uint32_t h;
        memcpy(&h, ent + GTA6_ENT_HANDLE_OFF, sizeof(h));
        return h;
    }
    return ent == car ? car_handle : ent == ped ? 1 : 3;
}
static void *resolve_guid(uint64_t base, const uint64_t *guid)
{
    (void)base;
    if (guid[0] == 1 || guid[0] == 9) return live ? ped : NULL;
    if (guid[0] == 2) return car;
    if (guid[0] >= 100 && guid[0] < 100 + PROP_LIMIT) return objects[guid[0] - 100];
    if (guid[0] >= 3 && guid[0] <= 6 && guid[1] == ambient_guid_hi) return animals[guid[0] - 3];
    return NULL;
}
static void get_guid(void *ent, uint64_t *guid, int flags)
{
    CHECK(flags == 0);
    if (ent == car) guid[0] = 2;
    for (int i = 0; i < PROP_LIMIT; ++i) if (ent == objects[i]) guid[0] = 100 + i;
    for (int i = 0; i < 4; ++i) if (ent == animals[i]) {
        guid[0] = i + 3;
        guid[1] = ambient_guid_hi;
    }
}
static void raw_delete(void *ent) { (void)ent; CHECK(false); }
static void delete_temp_ped(PhoneShared *s, uint64_t *guid)
{
    (void)s;
    CHECK(guid[0] >= 3 && guid[0] <= 6);
    ++deleted;
    guid[0] = guid[1] = 0;
}
static void *spawn_ped_model(PhoneShared *s, StreamIpcBlock *b, const uint8_t *player, uint32_t index,
                             uint64_t a, uint32_t c, float off, float height)
{
    CHECK(s == &shared && b == &ipc && player == ped && index == 73 && a == 33 && c == 17);
    CHECK(spawned < 4 && off > 0 && height >= 0);
    return animals[spawned++];
}
static PedVarRet lookup(uint64_t hash, int key)
{
    CHECK((hash == GTA6_DOG_MODEL_HASH && key == 0) ||
          (hash == GTA6_STORY_MODEL_A && (key == 51 || key == 52)));
    return (PedVarRet){33, 17};
}
static void request(void *var, int zero, void *aux, PedVarOptions opts)
{
    CHECK(var && !zero && aux && !opts.words[0] && !opts.words[7]);
}
static void release(void *var) { CHECK(*(uint64_t *)var == 33); ++releases; }
static void set_flag(void *ent, uint32_t id, int value)
{
    if (ent == ped && id == GTA6_ENT_FLAG_PED_NO_FALL) { no_fall = value; return; }
    CHECK(ent == car && id == GTA6_ENT_FLAG_VEH_GOD);
    god = value;
}
static uint8_t *get_seats(uint32_t handle)
{
    CHECK(handle == car_handle || ((handle >> 17) & 31u) == GTA6_HANDLE_TYPE_VEHICLE);
    return seats;
}

static uint8_t *get_appearance(uint32_t handle) { CHECK(handle == 2); return appearance; }
static uint8_t *get_ped_component(uint32_t handle) { CHECK(handle == 3); return animals[0]; }

#undef GTA6_RVA_CAM_FORWARD
#undef GTA6_RVA_VEH_APPEARANCE
#undef GTA6_RVA_ITEM_INDEX_PTR
#undef GTA6_RVA_ITEM_BASE_PTR
#undef GTA6_RVA_LAST_CHEAT_VEH
#undef GTA6_RVA_BLIP_POOL_PTR
#undef GTA6_RVA_INCIDENT_POOL_PTR
#undef GTA6_RVA_PED_POOL_PTR
#undef GTA6_RVA_PED_STATES_PTR
#undef GTA6_RVA_PED_COMPONENT
#undef GTA6_RVA_GET_PHYSICS_COLLIDER
#define GTA6_RVA_CAM_FORWARD ((uintptr_t)forward)
#define GTA6_RVA_VEH_APPEARANCE ((uintptr_t)get_appearance)
#define GTA6_RVA_ITEM_INDEX_PTR ((uintptr_t)&index_ptr)
#define GTA6_RVA_ITEM_BASE_PTR ((uintptr_t)&item_ptr)
#define GTA6_RVA_LAST_CHEAT_VEH ((uintptr_t)&last_cheat)
#define GTA6_RVA_BLIP_POOL_PTR ((uintptr_t)&blip_pool)
#define GTA6_RVA_INCIDENT_POOL_PTR ((uintptr_t)&incident_pool)
#define GTA6_RVA_PED_POOL_PTR ((uintptr_t)&ped_pool)
#define GTA6_RVA_PED_STATES_PTR ((uintptr_t)&ped_states)
#define GTA6_RVA_PED_COMPONENT ((uintptr_t)get_ped_component)
#define GTA6_RVA_GET_PHYSICS_COLLIDER ((uintptr_t)get_ped_component)
#undef GTA6_RVA_OUTFIT_TABLE_PTR
#undef GTA6_RVA_LIGHTS_ENABLED
#undef GTA6_RVA_PED_VAR_LOOKUP
#undef GTA6_RVA_PED_VAR_REQUEST
#undef GTA6_RVA_PED_VAR_RELEASE
#undef GTA6_RVA_GET_ENTITY_GUID
#undef GTA6_RVA_ENTITY_DELETE_RAW
#undef GTA6_RVA_SET_ENTITY_FLAG
#undef GTA6_RVA_VEH_GET_SEATS
#define GTA6_RVA_OUTFIT_TABLE_PTR ((uintptr_t)&mock_map)
#define GTA6_RVA_LIGHTS_ENABLED ((uintptr_t)&lights)
#define GTA6_RVA_PED_VAR_LOOKUP ((uintptr_t)lookup)
#define GTA6_RVA_PED_VAR_REQUEST ((uintptr_t)request)
#define GTA6_RVA_PED_VAR_RELEASE ((uintptr_t)release)
#define GTA6_RVA_GET_ENTITY_GUID ((uintptr_t)get_guid)
#define GTA6_RVA_ENTITY_DELETE_RAW ((uintptr_t)raw_delete)
#define GTA6_RVA_SET_ENTITY_FLAG ((uintptr_t)set_flag)
#define GTA6_RVA_VEH_GET_SEATS ((uintptr_t)get_seats)

static void native_call(uint64_t base, uint64_t rva, uint64_t *a, uint32_t n, uint64_t ret[4])
{
    (void)base;
    ++calls;
    cave_zero_u64(ret, 4);
    if (extra_native && extra_native(rva, a, n, ret)) return;
    switch (rva) {
    case GTA6_NAT_GET_SCRIPT_PED: CHECK(n == 0); ret[0] = actor; break;
    case GTA6_NAT_GET_VEH_PED_IS_IN: CHECK(n == 3 && !a[2]); ret[0] = in_vehicle; break;
    case GTA6_NAT_GET_LAST_VEHICLE: CHECK(!n); ret[0] = last_vehicle; break;
    case GTA6_NAT_CHANGE_PLAYER_PED:
        CHECK(n == 6 && !a[0] && (a[1] == 1 || a[1] == 3) && !a[2] && !a[3] && !a[4] && !a[5]);
        ret[0] = 1; ++changes; break;
    case GTA6_NAT_CLEAR_PED_TASKS: CHECK(n == 4 && !a[2] && !a[3]); ++tasks_cleared; break;
    case GTA6_NAT_SET_PED_CAN_RAGDOLL:
        CHECK(n == 3 && (a[0] == 3 || a[0] == 4) && a[2] == 1);
        CHECK(tasks_cleared > ragdoll_enabled);
        ++ragdoll_enabled;
        break;
    case GTA6_NAT_SET_ENT_COORDS:
        CHECK(n == 8 && a[0] == 1 && !a[4] && !a[5] && !a[6] && !a[7]); ++coords; break;
    case GTA6_NAT_REMOVE_VEH_ITEM: CHECK(n == 3 && a[0] == 2); removed = a[2]; break;
    case GTA6_NAT_SET_VEH_PAINT: CHECK(n == 3 && a[0] == 2); painted = a[2]; break;
    case GTA6_NAT_GUARD_INVINCIBLE: CHECK(n == 3 && a[0] == 3); guard = a[2]; break;
    case GTA6_NAT_POLICE_IGNORE: CHECK(n == 3 && a[0] == 1); police = a[2]; break;
    case GTA6_NAT_SET_CLOCK_TIME: CHECK(n == 4 && !a[2] && !a[3]); minutes = 60*a[0]+a[1]; break;
    case GTA6_NAT_CLEAR_GRADING: CHECK(n == 0); ++resets; grade = 0; break;
    case GTA6_NAT_SET_GRADING: CHECK(n == 1); grade = a[0]; break;
    case GTA6_NAT_GRADING_STRENGTH: CHECK(n == 1 && a[0] == f32_bits(1)); break;
    case GTA6_NAT_CREATE_CAM:
        CHECK(n == 2 && a[0] == 0x019286a9 && !a[1] && !created);
        created = !failed_create; ret[0] = 17; break;
    case GTA6_NAT_CAM_EXISTS: CHECK(n == 2 && a[0] == 17 && !a[1]); ret[0] = created; break;
    case GTA6_NAT_CAM_RENDERING: CHECK(n == 2 && a[0] == 17 && !a[1]); ret[0] = rendering; break;
    case GTA6_NAT_CAM_ACTIVE: CHECK(n == 2 && a[0] == 17 && a[1] && created); break;
    case GTA6_NAT_DESTROY_CAM: CHECK(n == 2 && a[0] == 17 && a[1] && created);
        ++destroyed; created = false; break;
    case GTA6_NAT_RENDER_CAMS:
        CHECK(n == 6 && !a[1] && !a[2] && a[3] && !a[4] && !a[5]); rendering = a[0]; break;
    case GTA6_NAT_CAM_ATTACH: case GTA6_NAT_CAM_POINT:
        CHECK(n == 6 && a[0] == 17 && a[1] == 1 && !a[2] && !a[3]);
        if (rva == GTA6_NAT_CAM_POINT) { CHECK(a[4] == f32_bits(0.5f) && a[5]); ++points; }
        else { CHECK(a[4] == f32_bits(20) && !a[5]); ++attachments; }
        break;
    case GTA6_NAT_CAM_COORD: CHECK(n == 4 && a[0] == 17 && !a[3]); ++positions; break;
    case GTA6_NAT_CAM_ROT: CHECK(n == 5 && a[0] == 17 && a[3] == 2 && !a[4]); ++rotations; break;
    case GTA6_NAT_GAME_CAM_COORD: CHECK(!n); break;
    case GTA6_NAT_GAME_CAM_ROT: CHECK(n == 1 && a[0] == 2); break;
    case GTA6_NAT_START_RAY:
        CHECK(n == 8 && a[4] == 31 && a[5] == 1 && !a[6] && !a[7]); downward = a[0] == a[2]; ret[0] = 39; break;
    case GTA6_NAT_RAY_RESULT:
        CHECK(n == 6 && a[0] == 39 && !a[5]);
        *(uint32_t *)a[1] = !downward || ground;
        *(uint64_t *)a[2] = pack_f32_pair(10, 1);
        CHECK(a[3] != 0);
        *(uint64_t *)a[4] = ray_target;
        ret[0] = ray_status; break;
    case GTA6_NAT_GET_ENGINE_HEALTH: CHECK(n == 2 && a[0] == 2); ret[0] = health; break;
    case GTA6_NAT_SET_ENGINE_HEALTH: CHECK(n == 3 && a[0] == 2); health = a[2]; break;
    case GTA6_NAT_SET_TIME_SCALE: CHECK(n == 1); scale = a[0]; break;
    case GTA6_NAT_BLACKOUT: CHECK(n == 1); blackout = a[0]; break;
    case GTA6_NAT_SET_DRUNK: CHECK(n == 4 && a[3] == (a[2] ? f32_bits(1) : 0)); drunk = a[2]; break;
    case GTA6_NAT_CAM_SHAKING: CHECK(!n); ret[0] = cam; break;
    case GTA6_NAT_SHAKE_CAM: CHECK(n == 2 && a[0] == GTA6_DRUNK_CAM_HASH); cam = 1; break;
    case GTA6_NAT_STOP_CAM_SHAKE: CHECK(n == 1 && a[0] == 1); cam = 0; break;
    case GTA6_NAT_SET_VISIBLE: CHECK(n == 3 && a[0] == 1); visible = a[2]; break;
    case GTA6_NAT_INFINITE_AMMO: CHECK(n == 3); ammo = a[2]; break;
    case GTA6_NAT_NO_RELOAD: CHECK(n == 3); reload = a[2]; break;
    case GTA6_NAT_GET_PED_FLAG: CHECK(n == 3 && a[2] == 3); ret[0] = flag; break;
    case GTA6_NAT_SET_PED_FLAG: CHECK(n == 4 && a[2] == 3); flag = a[3]; break;
    case GTA6_NAT_SET_SEATBELT: CHECK(n == 3); belt = a[2]; break;
    case GTA6_NAT_SET_ENT_VELOCITY: CHECK(n == 4); ++velocity; break;
    case GTA6_NAT_ACTIVATE_PHYSICS: CHECK(n == 2); break;
    case GTA6_NAT_GET_ENT_VELOCITY: CHECK(n == 3 && a[2] == 0); ret[0] = f32_bits(3); break;
    case GTA6_NAT_SET_ANGULAR_VELOCITY: CHECK(n == 4 && a[0] == 2); ++trick_calls; break;
    case GTA6_NAT_REFILL_STAMINA: CHECK(n == 3 && a[2] == f32_bits(1)); ++refill; break;
    case GTA6_NAT_DRAW_LIGHT: CHECK(n == 7 && (a[5] == f32_bits(3.5f) || a[5] == f32_bits(12))); ++light_calls; break;
    case GTA6_NAT_EXPLOSION_FX:
        CHECK(n == 8 && a[7] == 0 && ((a[2] == 21 && !a[4] && a[5] && !a[6]) ||
              (a[2] == 5 && a[4] == f32_bits(1) && a[5] && !a[6]) ||
              ((a[2] == 10 || a[2] == 12) && !a[5] && a[6])));
        if (a[2] == 10) CHECK(!a[4]);
        if (a[2] == 12) CHECK(a[4] == f32_bits(0.02f));
        ++fx; break;
    case GTA6_NAT_SET_HEALTH_ZERO: CHECK(n == 7 && !a[2] && !a[6]); ++knockout; break;
    case GTA6_NAT_EVERYONE_FLEES: CHECK(n == 2 && a[0] == actor); ++flee; break;
    case GTA6_NAT_PED_DENSITY_A: case GTA6_NAT_PED_DENSITY_B:
    case GTA6_NAT_PED_DENSITY_C: case GTA6_NAT_TRAFFIC_DENSITY:
        CHECK(n == 1 && !a[0]); ++density; break;
    case GTA6_NAT_FIX_TYRE: CHECK(n == 3 && a[0] == 2 && a[2] == fixes); ++fixes; break;
    case GTA6_NAT_REPAIR_BODY: case GTA6_NAT_REPAIR_PARTS:
        CHECK(n == 3 && a[0] == 2 && a[2] == f32_bits(1)); break;
    case GTA6_NAT_FIX_ENGINE: CHECK(n == 3 && !a[2]); break;
    case GTA6_NAT_FIX_VEHICLE: CHECK(n == 2); break;
    case GTA6_NAT_WASH_VEHICLE: CHECK(n == 2); ++wash; break;
    case GTA6_NAT_EXPLODE_VEHICLE: CHECK(n == 6 && a[2] == 1 && !a[5]); ++explode; break;
    case GTA6_NAT_UPRIGHT_VEHICLE: CHECK(n == 5 && a[2] == 1 && !a[4]); ++upright; break;
    case GTA6_NAT_DAMAGE_VEH_PART:
        CHECK(n == 9 && a[2] == GTA6_TYRE_DAMAGE_HASH && a[3] == f32_bits(1) && a[4] == 1 && !a[8]);
        ++tyres; break;
    case GTA6_NAT_PED_VAR_READY: CHECK(n == 2 && a[0] == 33 && a[1] == 17); ret[0] = ready; break;
    case GTA6_NAT_APPLY_PED_VARIATION:
        CHECK(n == 5 && a[0] == 1 && a[2] == 33 && a[3] == 17 && !a[4]);
        ret[0] = 1; ++applied; break;
    case GTA6_NAT_REQUEST_MODEL:
    case GTA6_NAT_RELEASE_MODEL: CHECK(n == 2 && a[0] == GTA6_DOG_MODEL_HASH); break;
    case GTA6_NAT_GET_MAX_WANTED: CHECK(n == 0); ret[0] = max_wanted_aux; break;
    case GTA6_NAT_SET_MAX_WANTED: CHECK(n == 1); max_wanted = (uint32_t)a[0]; ++max_wanted_sets; break;
    case GTA6_NAT_SET_MAX_WANTED_AUX: CHECK(n == 1); max_wanted_aux = (uint32_t)a[0]; break;
    case GTA6_NAT_CLEAR_WANTED_FAST: CHECK(n == 4 && a[2] == 0 && a[3] == 1); ret[0] = (uint64_t)(int64_t)fast_incident; break;
    case GTA6_NAT_CLEAR_WANTED_EVENT: CHECK(n == 5 && a[2] == UINT64_C(0x11CA4541) && !a[3] && !a[4]); ++wanted_events; break;
    case GTA6_NAT_CLEAR_WANTED_A: CHECK(n == 2); ++wanted_clears_a; break;
    case GTA6_NAT_CLEAR_WANTED_B: CHECK(n == 2); ++wanted_clears_b; break;
    case GTA6_NAT_INCIDENT_ACTIVE: CHECK(n == 2 && !a[1]); ret[0] = incident_is_active ? 1u : 0u; break;
    case GTA6_NAT_CLEAR_INCIDENT: CHECK(n == 1); ++incident_clears; incident_is_active = false; fast_incident = -1; break;
    case GTA6_NAT_RESET_WANTED_STATE: CHECK(n == 3 && !a[2]); break;
    case GTA6_NAT_SET_WANTED_LEVEL: CHECK(n == 3); wanted_stars = (uint32_t)a[2]; break;
    default: CHECK(false);
    }
}
static uint32_t native_bool_guid(uint64_t base, uint64_t rva, const uint64_t *g)
{
    (void)base;
    if (rva == GTA6_NAT_IS_PED_JUMPING) return 0;
    if (rva == GTA6_NAT_IS_SHOOTING) return shooting;
    if (rva == GTA6_NAT_IS_RUNNING) return 1;
    if (rva == GTA6_NAT_IS_PED_RAGDOLL && g[0] >= 3 && g[0] <= 6) {
        CHECK(g[1] == ambient_guid_hi);
        return g[0] == ragdolled_ped;
    }
    if (rva == GTA6_NAT_IS_ENT_IN_AIR) return airborne;
    CHECK(rva == GTA6_NAT_IS_VISIBLE && g[0] == 1);
    return visible;
}
static uint32_t native_bool_model(uint64_t base, uint64_t rva, uint64_t hash)
{
    if (extra_native) {
        uint64_t args[2] = {hash, 0}, ret[4];
        native_call(base, rva, args, 2, ret);
        return (uint32_t)ret[0];
    }
    CHECK((rva == GTA6_NAT_HAS_MODEL_LOADED || rva == GTA6_NAT_REQUEST_MODEL ||
       rva == GTA6_NAT_RELEASE_MODEL || rva == GTA6_NAT_IS_MODEL_VALID ||
       rva == GTA6_NAT_IS_MODEL_CDIMAGE) && hash == GTA6_DOG_MODEL_HASH); return 1; }
#include "cave_models.h"
#include "cave_fall.h"
#include "cave_powers.h"

static void post(StreamPower id, unsigned ms, uint32_t value)
{
    if (id >= SP_VEHICLE_CATAPULT) {
        ChaosSlot *q = &CHAOS_SLOT(&ipc, id);
        q->duration_ms = ms;
        q->value = value;
        ++q->seq;
        return;
    }
    PowerRequest *r = &ipc.requests[id];
    r->duration_ms = ms;
    r->value = value;
    ++r->seq;
}
static void tick(bool clear)
{
    (void)weather_set;
    float pos[3] = {0, 0, 0};
    ipc.script_us += 1000;
    ++ipc.script_ticks;
    power_tick(&shared, &ipc, ped, pos, true, swim, ipc.player_model, clear);
}
