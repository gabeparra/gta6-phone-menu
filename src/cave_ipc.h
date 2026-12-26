#ifndef CAVE_IPC_H
#define CAVE_IPC_H

#include <stdbool.h>
#include <stdint.h>
#include "creator_types.h"

// Shared binary ABI between gta6-phone-menu.elf (external daemon)
// and the execute-only (XO-safe) position-independent cave inside GTA VI.
//
// Coexistence protocol with gta6-flying-cars.elf ("FLY6"):
// Both caves place a 16-byte CaveBlobHeader at cave_addr + 0x00 and start
// PadReadStateHook at cave_addr + 0x10. Both shared blocks begin with the
// identical 48-byte CaveCommonHdr, allowing either daemon to walk and unlink
// only its own GOT_scePadReadState hook cleanly in ANY launch order!

#define CAVE_HDR_VERSION         UINT32_C(1)
#define PHONE_CAVE_VERSION       UINT32_C(3)

// Tier 2 is eight 16 KiB pages. Only the four code pages are executable.
// Version 1 placed PhoneShared at +0x3000 and cannot be reused as version 2.
enum {
    CAVE_PAGE_SIZE = 0x4000u,
    CAVE_MAX_SIZE = 0x10000u,
    CAVE_SHARED_OFFSET = 0x10000u,
    CAVE_UI_OFFSET = 0x14000u,
    CAVE_STREAM_OFFSET = 0x18000u,
    CAVE_STREAM_SIZE = 0x8000u,
    CAVE_PRIVATE_SIZE = 0x20000u,
    CAVE_TRAMP_SIZE = 16u
};
#define PHONE_SHARED_MAGIC       UINT32_C(0x50484F4E) // "PHON"
#define FLIGHT_SHARED_MAGIC      UINT32_C(0x464C5936) // "FLY6"
#define PHONE_SHARED_SENTINEL    UINT64_C(0x5249504150484F4E) // movabsq immediate in .cave
#define PHONE_SHARED_HDR_SENTINEL UINT64_C(0x4844525050484F4E) // .cave.hdr shared_addr slot
#define BOOT_MMAP_SENTINEL       UINT64_C(0x424F4F5450484F4E) // movabsq immediate in boot_cave

// Command flags executed on GTA VI's main thread inside PadReadStateHook.
#define CAVE_APPLY_XFORM         UINT32_C(1u << 0)
#define CAVE_APPLY_VEL           UINT32_C(1u << 1)
#define CAVE_APPLY_REPAIR        UINT32_C(1u << 2)
#define CAVE_APPLY_CALL          UINT32_C(1u << 4)

// DualSense / PS5 ScePad button masks (cross-ref PS5 SDK & game_flight_tick.h).
#define GAME_PAD_L3       UINT32_C(0x00000002)
#define GAME_PAD_R3       UINT32_C(0x00000004)
#define GAME_PAD_OPTIONS  UINT32_C(0x00000008)
#define GAME_PAD_UP       UINT32_C(0x00000010)
#define GAME_PAD_RIGHT    UINT32_C(0x00000020)
#define GAME_PAD_DOWN     UINT32_C(0x00000040)
#define GAME_PAD_LEFT     UINT32_C(0x00000080)
#define GAME_PAD_L2       UINT32_C(0x00000100)
#define GAME_PAD_R2       UINT32_C(0x00000200)
#define GAME_PAD_L1       UINT32_C(0x00000400)
#define GAME_PAD_R1       UINT32_C(0x00000800)
#define GAME_PAD_TRIANGLE UINT32_C(0x00001000)
#define GAME_PAD_CIRCLE   UINT32_C(0x00002000)
#define GAME_PAD_CROSS    UINT32_C(0x00004000)
#define GAME_PAD_SQUARE   UINT32_C(0x00008000)

enum {
    PHONE_VMA_CACHE_SIZE = 8,
    CAVE_UI_MAX_SLOTS = 32,
    CAVE_UI_MAX_CIRCLES = 6,
    CAVE_UI_MAX_POLYS = 16,
    CAVE_UI_MAX_POLY_PTS = 8,
    CAVE_UI_HTML_CAP = 152,
    CAVE_UI_MAX_STOCK_APPS = 16,
    STREAM_IPC_MAX_TAGS = 8,
    TAG_LABEL_CAP = 32,
    HUD_MAX_MOVIES = 16,
    HUD_BANNER_HTML_CAP = 384
};

// 16-byte external-only metadata header at cave_addr + 0x00 (never read by XO cave CPU).
typedef struct {
    uint32_t magic;
    uint32_t hdr_ver;
    uint64_t shared_addr;
} CaveBlobHeader;

_Static_assert(sizeof(CaveBlobHeader) == 16, "CaveBlobHeader size");

// Common 48-byte prefix shared by PhoneShared ("PHON") and FlightShared ("FLY6")
// for safe multi-mod GOT_scePadReadState chain walking.
typedef struct {
    uint32_t magic;
    uint32_t version;
    volatile uint32_t ready;
    uint32_t cave_size;
    uint64_t cave_addr;
    uint64_t eboot_base;
    uint64_t orig_pad_read_state;
    uint64_t orig_on_acquire;
} CaveCommonHdr;

_Static_assert(sizeof(CaveCommonHdr) == 48, "CaveCommonHdr size");

// Tiny state block for the one-shot mmap bootstrap stub (Tier-2 private RWX cave allocator).
typedef struct {
    uint64_t orig_pad_read_state;
    uint64_t fn_mmap;
    uint64_t alloc_size;
    volatile uint32_t state; // 0 = armed, 1 = running, 2 = done
    uint32_t _pad;
    volatile uint64_t result;
} BootMmapState;

_Static_assert(sizeof(BootMmapState) == 40, "BootMmapState size");

// 0x30-byte Scaleform GFx::Value layout (verified on PPSA38500 v01.002.001).
// With type & 0x40, reserved0/1 link this address into reserved2's movie list.
// Leave managed values in place until the movie releases them.
typedef struct {
    uint64_t reserved0, reserved1, reserved2;
    uint32_t type, padding;
    uint64_t value;
    uint64_t extra;
} CaveUiVal;

_Static_assert(sizeof(CaveUiVal) == 0x30, "CaveUiVal size");

// Single data-driven flash.text.TextField slot rendered on the in-game phone movie.
typedef struct {
    float num[7]; // [0]=x, [1]=y, [2]=width, [3]=height, [4]=alpha, [5]=bg_color, [6]=scaleX
    uint8_t visible;
    uint8_t has_bg;
    uint8_t embed_fonts;
    uint8_t _pad;
    char html[CAVE_UI_HTML_CAP];
} CaveUiSlot;

_Static_assert(__builtin_offsetof(CaveUiSlot, has_bg) == __builtin_offsetof(CaveUiSlot, visible) + 1 &&
               __builtin_offsetof(CaveUiSlot, embed_fonts) == __builtin_offsetof(CaveUiSlot, visible) + 2,
               "CaveUiSlot bool flags must stay contiguous in UI_STR_VISIBLE..UI_STR_EMBEDFONTS order");

// Filled ellipse drawn via Scaleform flash.display.Shape -> graphics.drawEllipse (for round app icons).
typedef struct {
    float fill[2]; // [0]=color (24-bit RGB exact in float), [1]=alpha
    float rect[4]; // [0]=x, [1]=y, [2]=w, [3]=h
} CaveUiEllipse;

// Filled closed polygon drawn on the same Shape via graphics.moveTo/lineTo (vector icon glyphs).
// Drawn after every ellipse, so polygons always sit on top of the icon discs.
typedef struct {
    float fill[2]; // [0]=24-bit RGB exact in float, [1]=alpha
    uint32_t pt_count;
    uint32_t _pad;
    float pts[CAVE_UI_MAX_POLY_PTS][2];
} CaveUiPoly;

_Static_assert(sizeof(CaveUiPoly) == 16 + CAVE_UI_MAX_POLY_PTS * 8, "CaveUiPoly size");

enum {
    UI_STR_X = 0,
    UI_STR_Y,
    UI_STR_W,
    UI_STR_H,
    UI_STR_ALPHA,
    UI_STR_BGCOLOR,
    UI_STR_SCALEX,
    UI_STR_ROOT,
    UI_STR_TEXTFIELD,
    UI_STR_ADDCHILD,
    UI_STR_REMOVECHILD,
    UI_STR_VISIBLE,
    UI_STR_BG,
    UI_STR_EMBEDFONTS,
    UI_STR_HTMLTEXT,
    UI_STR_MULTILINE,
    UI_STR_SELECTABLE,
    UI_STR_MOUSEENABLED,
    UI_STR_TABENABLED,
    UI_STR_SHAPE,
    UI_STR_GRAPHICS,
    UI_STR_CLEAR,
    UI_STR_BEGINFILL,
    UI_STR_DRAWELLIPSE,
    UI_STR_ENDFILL,
    UI_STR_MOVETO,
    UI_STR_LINETO,
    UI_STR_ROUNDRECT,
    UI_STR_COUNT
};

// Handle indices inside CaveUiBlock.vals[] (all live in private mmap page; NEVER on stack!)
enum {
    UI_VAL_ROOT = 0,
    UI_VAL_CHILD0 = 1,
    UI_VAL_SHAPE = 2,
    UI_VAL_GFX = 3,
    UI_VAL_NATIVE_LBL = 4,
    UI_VAL_FIELD0 = 5,
    UI_VAL_TOTAL = UI_VAL_FIELD0 + CAVE_UI_MAX_SLOTS
};

typedef struct {
    uint64_t object, movie;
} HudMovie;

typedef struct {
    HudMovie movies[HUD_MAX_MOVIES];
    uint32_t count, hud_pause_hide;
} HudCandidates;

static inline bool hud_has_movie(const HudCandidates *hud, uint64_t object, uint64_t movie)
{
    for (unsigned i = 0; i < hud->count && i < HUD_MAX_MOVIES; ++i)
        if (hud->movies[i].object == object && hud->movies[i].movie == movie)
            return true;
    return false;
}

enum { HUD_ROOT, HUD_SHAPE, HUD_GRAPHICS, HUD_FIELD0, HUD_VALUES = HUD_FIELD0 + STREAM_IPC_MAX_TAGS };

typedef struct {
    volatile uint32_t ready;
    uint32_t slot_count;
    uint32_t circle_count;
    volatile uint32_t hide_native_label;

    volatile uint64_t target_obj;
    volatile uint32_t phone_gen;
    volatile uint32_t render_seq;
    volatile uint32_t hide_all;
    float lbl_child_idx;

    volatile uint32_t applied_seq;
    volatile uint32_t bound_gen;
    volatile uint64_t bound_obj;
    volatile uint64_t acq_calls;
    volatile uint32_t render_count;
    volatile uint32_t root_ok;
    volatile uint32_t created_count;
    volatile int32_t child0_children;
    float home_child_idx;
    uint32_t phone_hidden;
    float c0_scale[2];
    uint32_t poly_count;
    uint32_t _poly_pad;

    volatile uint64_t hud_target_obj, hud_movie;
    volatile uint32_t hud_gen, hud_root_ok, hud_renders, hud_hidden;
    volatile uint32_t hud_candidates_seq, hud_busy;
    HudCandidates hud_candidates;

    char str[UI_STR_COUNT + 2][24]; // Keep the original 30 string slots across reloads.
    CaveUiVal vals[UI_VAL_TOTAL];
    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiPoly polys[CAVE_UI_MAX_POLYS];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];

    // Keep the Beta 0.15 offsets on reload. Older movies can still own
    // list nodes in the retired scratch space on either side of hud_vals.
    uint8_t _retired_before_hud[0x120];
    CaveUiVal hud_vals[HUD_VALUES];
    uint8_t _retired_after_hud[0xc0];
    char tag_prefix[72], tag_suffix[24];
    char tag_html[STREAM_IPC_MAX_TAGS][CAVE_UI_HTML_CAP];
    char tag_text[STREAM_IPC_MAX_TAGS][TAG_LABEL_CAP];
    uint8_t _reserved[0x40]; // Keep hud_last_frame at its original offset.
    uint32_t probe_generation, hud_last_frame;

    CaveUiVal hud_banner_val;
    uint32_t banner_applied_gen, _banner_pad;
    char banner_html[HUD_BANNER_HTML_CAP];
} CaveUiBlock;

_Static_assert(__builtin_offsetof(CaveUiBlock, hud_vals) == 10504, "HUD values must stay at their original addresses");
_Static_assert(__builtin_offsetof(CaveUiBlock, hud_last_frame) == 12860, "Keep the Beta 0.15 HUD frame offset");
_Static_assert(__builtin_offsetof(CaveUiBlock, hud_banner_val) == 12864, "Keep the aligned HUD banner value in place");
#define TAG_HTML_PREFIX "<p align=\"center\"><font face=\"$font30\" size=\"58\" color=\"#FFFFFF\">"
#define TAG_HTML_SUFFIX "</font></p>"
_Static_assert(sizeof(TAG_HTML_PREFIX) <= sizeof(((CaveUiBlock *)0)->tag_prefix) &&
               sizeof(TAG_HTML_SUFFIX) <= sizeof(((CaveUiBlock *)0)->tag_suffix), "Tag markup must fit");
_Static_assert(sizeof(((CaveUiBlock *)0)->tag_prefix) + TAG_LABEL_CAP +
               sizeof(((CaveUiBlock *)0)->tag_suffix) <= CAVE_UI_HTML_CAP, "Tag text and markup must fit");
_Static_assert(sizeof(CaveUiBlock) <= 0x4000, "CaveUiBlock must fit in 16 KiB page");

typedef struct {
    uint64_t start[PHONE_VMA_CACHE_SIZE];
    uint64_t end[PHONE_VMA_CACHE_SIZE];
    uint32_t count;
    uint32_t next;
} PhoneVmaCache;

typedef struct {
    uint32_t buttons;
    uint8_t lx, ly;
    uint8_t rx, ry;
    uint8_t l2, r2;
    uint8_t connected;
    uint8_t pad_align;
} CavePadSample;

typedef struct {
    uint64_t rva;
    uint64_t args[8];
    volatile uint64_t ret;
} CaveRpcBlock;

typedef struct {
    uint32_t flags;
    uint32_t veh_handle;
    uint64_t veh_ptr;
    float xform[12];
    float z_nudge;
    float vel[3];
} PhoneCmdBlock;

// Independent flight mailbox. Flight flags never share the RPC flag word.
#define CAVE_APPLY_NPCS     UINT32_C(1u << 3)
#define CAVE_AIRPORT_FLYOVER UINT32_C(0x10)
#define CAVE_QUIET_PASSENGERS UINT32_C(0x20)
#define CAVE_CHECK_LANDING    UINT32_C(0x40)
#define CAVE_TAKEOFF_REACTION UINT32_C(0x80) // modifier for CAVE_QUIET_PASSENGERS

// Reserved high bit in pad_block_mask: neutralize left stick (lx/ly -> 128) for GTA VI
// while actively flying so GTA's native mid-air car flip/roll torque does not fight steering.
#define FLIGHT_PAD_MASK_LSTICK UINT32_C(0x80000000)

enum {
    FLIGHT_MAX_NPC_CMDS = 8
};

typedef struct {
    uint64_t ptr;
    uint32_t handle;
    uint32_t _pad;
    float vx, vy, vz;
    float _pad2;
} CaveNpcVelCmd;

typedef struct {
    uint32_t flags;
    uint32_t veh_handle;
    uint64_t veh_ptr;
    float xform[12];                    // right(4), forward(4), up(4)
    float z_nudge;
    float vel[3];
    uint32_t npc_count;
    uint32_t _pad;
    CaveNpcVelCmd npcs[FLIGHT_MAX_NPC_CMDS];
} CaveCmdBlock;

typedef struct {
    volatile uint32_t pad_block_mask;
    volatile uint32_t cmd_seq, applied_seq;
    uint32_t verified_effects;
    uint64_t sampled_us;
    CaveCmdBlock cmd;
    // Script thread feedback. Pad samples supply the transform and position.
    uint32_t flyover_calls, last_passenger_context, wheel_contact;
    float clearance_m;
    float veh_xform[12], veh_pos[3];
    uint32_t applied_moves;
} FlightShared;

// Lives in RW memory (either verified EOF BSS slack or our private mmap allocation).
typedef struct {
    // Common 48-byte header matching CaveCommonHdr layout
    uint32_t magic;
    uint32_t version;
    volatile uint32_t ready;
    uint32_t cave_size;
    uint64_t cave_addr;
    uint64_t eboot_base;
    uint64_t orig_pad_read_state;
    uint64_t orig_on_acquire;

    // Phone menu private runtime fields
    uint64_t fn_get_process_time;
    uint64_t fn_mmap;
    volatile uint64_t ui_block_addr;
    volatile uint32_t ui_alloc_tried;
    uint32_t shared_size;
    uint32_t is_mmap_cave;
    volatile uint32_t stream_alloc_tried;
    volatile uint64_t stream_block_addr;
    volatile uint32_t script_hook_active;
    volatile uint32_t script_busy;

    // Float constants in RW memory (zero .rodata reads in XO cave)
    float c_32;
    float c_inv32;
    float c_zero;
    float c_9;

    // --- Daemon -> Cave controls ---
    volatile uint32_t pad_block_mask;
    volatile uint32_t cmd_seq;
    volatile uint32_t applied_seq;
    volatile uint32_t pad_inject_mask;
    PhoneCmdBlock cmd;
    CaveRpcBlock rpc;

    // Stable RW streaming scratch buffers inside GTA VI's address space
    uint16_t stream_req;
    uint16_t _stream_pad;
    uint32_t stream_model;
    uint8_t stream_aux[16];

    // --- Cave -> Daemon per-frame snapshot ---
    volatile uint32_t frame_seq;
    volatile uint32_t in_gameplay;
    volatile uint32_t veh_valid;
    volatile uint32_t veh_handle;
    uint64_t veh_ptr;
    uint64_t ped_ptr;
    uint32_t ped_handle;
    int32_t last_rumble_result;
    uint64_t hook_calls;
    uint64_t now_us;
    CavePadSample pad;

    // --- Cave internal state (zero .bss in cave) ---
    volatile uint32_t in_tick;
    int32_t primary_pad_handle;
    uint64_t last_tick_us;
    PhoneVmaCache vma;

    // Optional DualSense vibration stop path (resolved from libScePad.sprx).
    uint64_t fn_pad_set_vibration;
    volatile uint32_t rumble_stop_ticks;
    uint32_t rumble_stop_calls;
    FlightShared flight;
    float despawn_fwd[2];
} PhoneShared;

typedef struct {
    uint8_t large_motor;
    uint8_t small_motor;
} CavePadVibrationParam;

static inline void cave_arm_rumble_stop(PhoneShared *s, uint32_t ticks)
{
    if (!s || !ticks) return;
    uint32_t cur = __atomic_load_n(&s->rumble_stop_ticks, __ATOMIC_ACQUIRE);
    if (cur < ticks) __atomic_store_n(&s->rumble_stop_ticks, ticks, __ATOMIC_RELEASE);
}

static inline bool cave_service_rumble_stop(PhoneShared *s, int32_t handle)
{
    if (!s || handle < 0) return false;
    uint32_t ticks = __atomic_load_n(&s->rumble_stop_ticks, __ATOMIC_ACQUIRE);
    if (!ticks) return false;
    __atomic_store_n(&s->rumble_stop_ticks, ticks - 1u, __ATOMIC_RELEASE);
    if (!s->fn_pad_set_vibration) return false;
    typedef int32_t (*PadSetVibFn)(int32_t, const CavePadVibrationParam *);
    CavePadVibrationParam zero;
    zero.large_motor = 0u;
    zero.small_motor = 0u;
    s->last_rumble_result = ((PadSetVibFn)(uintptr_t)s->fn_pad_set_vibration)(handle, &zero);
    ++s->rumble_stop_calls;
    return true;
}

_Static_assert(sizeof(PhoneShared) <= 0x400, "PhoneShared must fit in 1 KiB");
_Static_assert(__builtin_offsetof(PhoneShared, orig_pad_read_state) ==
               __builtin_offsetof(CaveCommonHdr, orig_pad_read_state),
               "PhoneShared must start with CaveCommonHdr");

// Live Stream Effects IPC block (two 16 KiB RW pages).
// Shared between ScriptTickHook (runs on GTA VI's script thread) and ps5_stream_world.
#define STREAM_IPC_MAGIC        UINT32_C(0x5354524D) // "STRM"
#define STREAM_IPC_VERSION      UINT32_C(8)

enum {
    STREAM_IPC_MAX_VEHS = 16,
    STREAM_IPC_MAX_MOTIONS = 6,
    STREAM_IPC_MAX_LIGHTS = 16,
    STREAM_IPC_MAX_GUARDS = 4
};

enum {
    STREAM_CMD_NONE = 0,
    STREAM_CMD_SET_WEATHER = 1,
    STREAM_CMD_PREPARE_DOG = 2,
    STREAM_CMD_SWAP_TO_DOG = 3,
    STREAM_CMD_RESTORE_ORIG = 4,
    STREAM_CMD_RELEASE_DOG = 5,
    STREAM_CMD_PAINT_VEH = 6,
    STREAM_CMD_DESPAWN_VEH = 7,
    STREAM_CMD_SUPER_JUMP = 9,
    STREAM_CMD_SPAWN_GUARD = 10,
    STREAM_CMD_DESPAWN_GUARDS = 11,
    STREAM_CMD_SET_WANTED = 12,
    STREAM_CMD_SET_TIME = 13,
    STREAM_CMD_NO_RAGDOLL = 14,
    STREAM_CMD_RAINBOW_CAR = 15,
    STREAM_CMD_VEH_IMPULSE = 16,
    STREAM_CMD_LAUNCH_TRAFFIC = 17,
    STREAM_CMD_TELEPORT = 18
};

enum {
    STREAM_DOG_IDLE = 0,
    STREAM_DOG_WAIT_MODEL = 1,
    STREAM_DOG_WAIT_VAR = 2,
    STREAM_DOG_READY = 3
};

typedef struct {
    uint64_t id;          // ((uint64_t)handle << 32) | (ptr & 0xFFFFFFFFu)
    uint64_t ptr;
    uint64_t guid[2];
    float pos[3];
    float speed;
    uint8_t grounded;
    uint8_t occupied_by_player;
    uint8_t last_vehicle;
    uint8_t protected_vehicle;
    uint8_t passengers;
    uint8_t _pad[3];
} StreamVehSnap;

typedef struct {
    uint64_t id;
    uint64_t guid[2];
    float vx, vy, vz;
    uint32_t _pad;
} StreamMotionItem;

typedef struct {
    float x, y, z, radius;
    uint32_t rgb;
    uint32_t _pad;
} StreamLightItem;

// One mailbox per power. A toast, scene restore or another power must not
// overwrite an accepted request before the script thread consumes it.
typedef enum {
    SP_RANDOM_OUTFIT,
    SP_RAGDOLL_NOW,
    SP_DRUNK_MODE,
    SP_SLOW_MOTION,
    SP_SUPER_RUN,
    SP_FAST_SWIM,
    SP_INFINITE_STAMINA,
    SP_INVISIBLE_PLAYER,
    SP_SUICIDE,
    SP_REPAIR_VEHICLE,
    SP_CLEAN_VEHICLE,
    SP_FLIP_VEHICLE,
    SP_KILL_ENGINE,
    SP_BURST_TYRES,
    SP_EXPLODE_VEHICLE,
    SP_VEHICLE_GOD,
    SP_SEATBELT,
    SP_CAR_TRICK,
    SP_NEON_UNDERGLOW,
    SP_RAINBOW_NEON,
    SP_INFINITE_AMMO,
    SP_FORCEFIELD,
    SP_BLACK_HOLE,
    SP_NO_GRAVITY_NEARBY,
    SP_EVERYONE_FLEES,
    SP_GHOST_TOWN,
    SP_BLACKOUT,
    SP_FIREWORKS,
    SP_RAINING_ANIMALS,
    // These three slots and the slot after TOP_SPEED_BOOST were unused
    // by v8. Avatar changes and garage spawns only run on the daemon.
    SP_SHOCKWAVE,
    SP_NPC_RAGDOLL_WAVE,
    SP_VEHICLE_SPINOUT,
    SP_VEHICLE_WRAP,
    SP_VEHICLE_STANCE,
    SP_TOP_SPEED_BOOST,
    SP_MOON_GRAVITY,
    SP_NIGHT_VISION,
    SP_TOP_DOWN_CAM,
    SP_ORBIT_CAM,
    SP_FREE_CAM,
    SP_SCREEN_GRADING,
    SP_GRAVITY_GUN,
    SP_TELEPORT_GUN,
    SP_LIGHTNING_GUN,
    SP_VEHICLE_GUN,
    SP_PAINT_GUN,
    SP_POLICE_IGNORE,
    SP_PED_GOD_MODE,
    SP_SYNC_CLOCK,
    SP_MAILBOX_COUNT,
    SP_SWAP_ANIMAL = SP_MAILBOX_COUNT,
    SP_POSSESS_NEAREST,
    SP_RESTORE_PROTAGONIST,
    SP_SPAWN_GARAGE_CAR,
    SP_VEHICLE_CATAPULT,
    SP_TRAFFIC_TURBO,
    SP_CROWD_FRENZY,
    SP_STORM_BURST,
    SP_COUNT
} StreamPower;

static inline bool valid_chaos_value(StreamPower id, uint32_t value)
{
    uint32_t strength = value & 0xffffu, radius = value >> 16;
    return (id == SP_NPC_RAGDOLL_WAVE ? !strength : strength >= 25u && strength <= 300u) &&
           (id == SP_VEHICLE_SPINOUT ? !radius : radius >= 10u && radius <= 30u);
}

enum { STANCE_LOW, STANCE_HIGH, STANCE_STOCK, STANCE_COUNT };
enum { WRAP_CHROME, WRAP_GOLD, WRAP_STOCK, WRAP_COUNT };
enum { GRADE_NOIR, GRADE_FILM, GRADE_RESET, GRADE_COUNT };
enum { ANIMAL_DOG, ANIMAL_CAT, ANIMAL_PIG, ANIMAL_CHICKEN, ANIMAL_ALLIGATOR,
       ANIMAL_FLAMINGO, ANIMAL_PELICAN, ANIMAL_DEER, ANIMAL_COUNT };
enum { GARAGE_SLOTS = 10 };
// Internal scene marker. Never passed to model lookup or a game native.
#define BORROWED_PED UINT64_MAX

typedef struct {
    uint64_t model;
    uint32_t paint, wrap;
} GarageCar;

enum { GARAGE_CAPTURE, GARAGE_APPLY, GARAGE_LAUNCH };
typedef struct {
    GarageCar car;
    uint64_t ptr;
    uint32_t handle, op, launch_seq;
    volatile uint32_t seq, ack;
    uint32_t ok;
} GarageJob;

typedef struct {
    uint64_t last_us;
    float pos[3], velocity[3];
    uint32_t frames, exit_armed;
} SandboxCamera;

typedef struct {
    uint64_t next_us, held[2];
    uint32_t pressed, shots;
    volatile uint32_t launch_seq;
    float direction[3];
} SandboxAim;

enum { TRICK_360, TRICK_FRONTFLIP, TRICK_WHEELIE, TRICK_COUNT };
enum { KEEP_VEH_GOD = 1, KEEP_PED_GOD = 2, KEEP_NO_FALL = 4 };

typedef struct {
    uint32_t duration_ms;
    uint32_t value;
    uint32_t model_idx;
    volatile uint32_t seq;
} PowerRequest;

// Four instantaneous v8 actions never own an entity or have a restore
// phase. Their unused tails hold independent, sequence-last requests. A
// pending replacement cannot change the speed or total of a running timer.
typedef struct {
    uint16_t duration_ms, value;
    volatile uint32_t seq, ack;
    uint16_t total_ms, active_value;
    uint64_t deadline_us;
} ChaosSlot;

// Script-only state in the unused owner/restore words of the instantaneous
// clock action. Its request, value, deadline and acknowledgement stay separate.
typedef struct {
    uint64_t table;
    uint32_t count, current, next;
    float blend;
} StormWeather;

// A void delete is only a submission. Keep the exact vehicle generation
// while the script checks the pool and, for a last ride, for a late return.
enum { DV_IDLE, DV_VERIFY, DV_EXIT, DV_RAW, DV_WATCH, DV_LATE, DV_RETURNED };
typedef struct {
    uint64_t ptr, until_us;
    uint32_t handle, phase;
} DespawnCheck;

typedef struct {
    uint64_t guid[2];
    uint32_t driven_handle, late_us;
} DespawnIdentity;

// Parked model + world spot captured when deleting a driven spawn so
// despawn_watch can catch a game-reconstructed protected twin in a new slot.
typedef struct {
    uint64_t model;
    float pos[3];
    uint32_t flags; // bit 0: original pool slot retired, bit 1: spot armed
} DespawnSpot;

typedef struct {
    volatile uint32_t ack;
    uint32_t value;
    uint64_t deadline_us;
    union {
        struct {
            uint64_t owner[2];
            uint32_t saved;
            uint32_t applied;
        };
        ChaosSlot chaos;
        StormWeather storm;
        DespawnCheck despawn;
        DespawnIdentity ride;
        DespawnSpot spot;
    };
} PowerState;

#define CHAOS_SLOT(b, id) ((b)->powers[SP_SUICIDE + ((id) - SP_VEHICLE_CATAPULT)].chaos)
#define STORM_WEATHER(b) ((b)->powers[SP_SYNC_CLOCK].storm)
// One-shot vehicle actions never acquire an owner or restore phase.
#define DESPAWN_CHECK(b) ((b)->powers[SP_EXPLODE_VEHICLE].despawn)
#define DESPAWN_RIDE(b) ((b)->powers[SP_BURST_TYRES].ride)
#define DESPAWN_SPOT(b) ((b)->powers[SP_CAR_TRICK].spot)
_Static_assert(SP_REPAIR_VEHICLE == SP_SUICIDE + 1 && SP_CLEAN_VEHICLE == SP_SUICIDE + 2 &&
               SP_FLIP_VEHICLE == SP_SUICIDE + 3 && SP_COUNT - SP_VEHICLE_CATAPULT == 4 &&
               sizeof(ChaosSlot) == 24 && sizeof(DespawnSpot) == 24 && sizeof(PowerState) == 40 &&
               __builtin_offsetof(PowerState, owner) == 16, "v8 one-shot storage");
enum { CATAPULT_MIN = 10, CATAPULT_DEFAULT = 55, CATAPULT_MAX = 100,
       TURBO_MIN = 15, TURBO_DEFAULT = 40, TURBO_MAX = 60, CHAOS_MAX_MS = 60000 };

typedef struct {
    uint64_t request[2];
    uint8_t aux[64];
} PowerVariation;

// Each R3 mailbox publishes seq after its request. Only the script thread
// writes the response and ack. Stop and prop clear can preempt a busy slot.
typedef struct {
    uint64_t guid[2];
    uint32_t handle;
    PropPlacement placement;
} OwnedProp;

typedef struct {
    uint32_t handle, id;
    volatile uint8_t ready;
    uint8_t reserved[7];
} ObjectResult;

typedef struct {
    uint64_t owner[2];
    uint32_t op, value;
    PropBuild build;
    volatile uint32_t cancel, seq, ack;
    uint32_t ok;
    volatile uint32_t clear_seq, clear_ack;

    uint32_t count, phase, first, index;
    uint64_t deadline;
    OwnedProp pool[PROP_LIMIT];
    // Stable game-owned output until the asynchronous factory signals ready.
    _Alignas(16) ObjectResult result;
    _Alignas(16) uint8_t params[0xe0];
} PropJob;

typedef struct {
    uint64_t owner[2];
    uint32_t op, value;
    Location point;
    volatile uint32_t cancel, seq, ack;
    uint32_t ok;
    uint64_t deadline;
} TeleportJob;

typedef struct {
    uint32_t op, value;
    char text[128];
    volatile uint32_t seq, ack;
    uint32_t ok;
} AlertJob;

// The script thread publishes validated world positions. The HUD never dereferences
// an entity or calls a script native. Only the HUD writes the projection telemetry.
typedef struct {
    volatile uint32_t seq;
    uint32_t entity_type, handle;
    uint64_t ptr, guid[2], created_us;
    char label[TAG_LABEL_CAP];
    float z_offset, pos[3];
    volatile uint32_t visible;
    float sx, sy, dist;
} StreamNametagSlot;

typedef struct {
    uint64_t ptr, model;
    uint32_t handle;
    char label[TAG_LABEL_CAP];
    volatile uint32_t seq, ack;
} VehicleTagRequest;

typedef enum {
    HUD_POS_TOP = 0, HUD_POS_CENTER, HUD_POS_BOTTOM, HUD_POS_TOP_LEFT,
    HUD_POS_TOP_RIGHT, HUD_POS_BOTTOM_LEFT, HUD_POS_BOTTOM_RIGHT, HUD_POS_COUNT
} HudOverlayPos;

// Publish the request independently of cmd_seq. Only the script writes the
// live banner under its seqlock. The HUD owns the visible flag.
typedef struct {
    uint32_t pos, font_px;
    uint64_t duration_us;
    float box[4];
    char text[128], html[HUD_BANNER_HTML_CAP];
    volatile uint32_t seq, ack;
} StreamBannerReq;

typedef struct {
    volatile uint32_t seq, gen;
    uint64_t deadline_us;
    uint32_t pos, font_px;
    float box[4];
    char text[128], html[HUD_BANNER_HTML_CAP];
    volatile uint32_t visible;
} StreamBannerLive;

// Slots in StreamIpcBlock.dbg. Each holds a bit per failed check, so GET /debug can say why the
// script hook refused a request on hardware. Written by the cave, read by the daemon, never acted on.
enum { DBG_TICK, DBG_PROPS, DBG_VISIT, DBG_MODEL, DBG_OUTFIT, DBG_PAINT, DBG_AUX0, DBG_AUX1, DBG_DESPAWN, DBG_COUNT };

typedef struct {
    // Header & RW float constants (zero .rodata reads in XO ScriptTickHook)
    uint32_t magic;
    uint32_t version;
    volatile uint32_t ready;
    volatile uint32_t script_ticks;
    float c_32;
    float c_zero;
    float c_light_intensity;
    float c_spawn_offset;
    float c_scan_r2;
    // Script-owned timer totals occupy unused v8 alignment words. Keep
    // them outside daemon write ranges (frames, toast and command args).
    uint32_t weather_total_ms;

    // --- Daemon -> ScriptTickHook controls ---
    volatile uint32_t want_scan;
    volatile uint32_t cmd_seq;
    volatile uint32_t cmd_ack;
    uint32_t cmd_op;
    uint64_t cmd_arg0;
    uint64_t cmd_arg1;
    volatile uint32_t cmd_ok;
    uint32_t sjump_total_ms;

    volatile uint32_t motion_seq;
    volatile uint32_t motion_ttl;
    uint32_t motion_count;
    uint32_t _m_pad;
    StreamMotionItem motions[STREAM_IPC_MAX_MOTIONS];

    volatile uint32_t light_seq;
    volatile uint32_t light_ttl;
    uint32_t light_count;
    uint8_t scene_fx_kind; // 0 = none, 1 = meteors, 2 = vortex
    uint8_t _l_pad[3];
    StreamLightItem lights[STREAM_IPC_MAX_LIGHTS];

    // --- ScriptTickHook -> Daemon per-frame snapshot ---
    volatile uint32_t snap_seq; // even = stable, odd = writer active
    volatile uint32_t in_gameplay;
    uint64_t player_ped_ptr;
    uint64_t player_guid[2];
    uint64_t player_model;
    uint32_t player_on_foot;
    uint32_t player_dry;
    float player_pos[3];
    float player_fwd[3];
    uint64_t last_veh_ptr;

    // Dog model preparation & swap state (owned by ScriptTickHook)
    volatile uint32_t dog_state;
    volatile uint32_t dog_loaded;
    volatile uint32_t dog_swapped;
    volatile uint32_t orig_alive;
    uint64_t dog_model_hash;
    uint32_t dog_model_idx;
    union { uint32_t _dog_pad, weather_hash; }; // v8 alignment word, script-owned underlying pin
    uint64_t orig_model_hash;
    uint64_t orig_guid[2];
    uint64_t dog_guid[2];
    uint64_t dog_var_req[2];
    uint8_t dog_var_aux[32];

    uint32_t veh_count;
    uint32_t rainbow_total_ms;
    StreamVehSnap vehs[STREAM_IPC_MAX_VEHS];

    // Scratch buffer for CPedFactory::CreatePed (keeps script thread stack small)
    uint8_t ped_create_buf[0x400];

    // Independent HUD toast mailbox so a banner cannot replace a command.
    float toast_sec;
    uint32_t _toast_pad;
    char toast_text[128];
    volatile uint32_t toast_seq, toast_ack;

    // Beta creator state: auto-expiring powers + bounded bodyguards + donor tags
    volatile uint64_t sjump_deadline_us;
    uint32_t sjump_was_jumping;
    uint32_t sjump_nofall_on;
    uint32_t sjump_instant;
    float sjump_vz;
    uint32_t guard_count;
    uint32_t never_wanted_total_ms;
    uint64_t guard_guids[STREAM_IPC_MAX_GUARDS][2];
    uint32_t guard_blips[STREAM_IPC_MAX_GUARDS];
    char guard_donors[STREAM_IPC_MAX_GUARDS][TAG_LABEL_CAP];
    PowerVariation guard_var;
    uint64_t guard_pending_model;
    uint64_t guard_deadline_us;
    uint32_t guard_pending_midx;
    uint8_t guard_pending;
    uint8_t guard_suppress_tag;
    char pending_donor[TAG_LABEL_CAP];

    // Leonida-ported powers state (all auto-expiring or one-shot, zero .rodata in cave)
    // Deadlines use script_us. Zero is off and UINT64_MAX stays on until cleared.
    volatile uint64_t never_wanted_deadline_us;
    volatile uint64_t no_ragdoll_deadline_us;
    volatile uint64_t rainbow_deadline_us;
    uint64_t rainbow_next_us;
    uint32_t no_ragdoll_on;
    uint32_t rainbow_idx;
    volatile uint32_t time_freeze_on;
    uint32_t time_freeze_hour;
    uint32_t time_freeze_min;
    float power_f0;                      // impulse speed / skydive dz / launch vz (written by daemon)
    float power_f1;                      // reserved
    uint32_t paint_palette[16];          // RW copy of verified 01.002.001 paint hashes

    PowerRequest requests[SP_MAILBOX_COUNT];
    PowerState powers[SP_MAILBOX_COUNT];
    volatile uint32_t clear_seq, clear_ack;
    volatile uint32_t keep_flags;
    uint32_t weather_pinned;
    uint64_t weather_deadline_us;
    PowerVariation outfit, animal;
    uint64_t outfit_model;
    uint32_t last_outfit;
    uint32_t animal_model_idx;
    uint32_t animal_count, animal_requested;
    uint64_t animal_guids[4][2];
    uint64_t script_us;
    uint64_t legacy_owner[2];
    uint64_t speed_component;
    uint32_t return_pending, saw_target, guard_revision;
    // Script-only wanted state uses the two alignment gaps in IPC v8.
    uint32_t never_wanted_saved_max;
    GarageJob garage;
    SandboxCamera camera;
    SandboxAim aim;
    uint64_t never_wanted_next_clear_us;
    PropJob props;
    TeleportJob visit;
    AlertJob alert;
    uint64_t drop_until;
    uint32_t drop_airborne;
    float drop_home[3];                  // where a drop started: the soft landing puts the player back here
    float drop_top;                      // height the drop began falling from
    uint32_t shake_stop_calls;           // script-owned v8 alignment gap
    uint64_t drop_started;               // script time when it began
    uint32_t wp_active;
    float wp_x, wp_y;
    uint32_t wave_far_hits;              // cumulative NPC wave targets at least 4 m away
    uint64_t wp_target[2], wp_deadline_us;
    uint32_t wp_map_active;
    float wp_map_x, wp_map_y;
    volatile uint32_t nametags_enabled;
    volatile uint32_t overlay_enabled;
    StreamBannerReq banner_req;
    StreamBannerLive banner;
    VehicleTagRequest vehicle_tag;
    StreamNametagSlot tags[STREAM_IPC_MAX_TAGS];
    // Bring-up diagnostics: the last reason bits each guarded path recorded (see DBG_* below).
    uint32_t dbg[DBG_COUNT];
    uint32_t no_ragdoll_total_ms;
} StreamIpcBlock;

_Static_assert(SP_MAILBOX_COUNT == 49 && __builtin_offsetof(StreamIpcBlock, requests) == 3508 &&
               __builtin_offsetof(StreamIpcBlock, powers) == 4296 &&
               __builtin_offsetof(StreamIpcBlock, garage) == 6576 &&
               __builtin_offsetof(StreamIpcBlock, props) == 6720 && sizeof(StreamIpcBlock) == 10336,
               "Keep the stream IPC v8 mailbox layout");

_Static_assert(CAVE_MAX_SIZE <= CAVE_SHARED_OFFSET &&
               CAVE_SHARED_OFFSET + sizeof(PhoneShared) <= CAVE_UI_OFFSET &&
               CAVE_UI_OFFSET + sizeof(CaveUiBlock) <= CAVE_STREAM_OFFSET &&
               sizeof(StreamIpcBlock) <= CAVE_STREAM_SIZE &&
               CAVE_STREAM_OFFSET + CAVE_STREAM_SIZE == CAVE_PRIVATE_SIZE,
               "Tier-2 code and IPC regions must be disjoint");

#endif
