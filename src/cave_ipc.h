#ifndef CAVE_IPC_H
#define CAVE_IPC_H

#include <stdint.h>

// Shared binary ABI between gta6-phone-menu.elf (external daemon)
// and the execute-only (XO-safe) position-independent cave inside GTA VI.
//
// Coexistence protocol with gta6-flying-cars.elf ("FLY6"):
// Both caves place a 16-byte CaveBlobHeader at cave_addr + 0x00 and start
// PadReadStateHook at cave_addr + 0x10. Both shared blocks begin with the
// identical 48-byte CaveCommonHdr, allowing either daemon to walk and unlink
// only its own GOT_scePadReadState hook cleanly in ANY launch order!

#define CAVE_HDR_VERSION         UINT32_C(1)
#define PHONE_CAVE_VERSION       UINT32_C(1)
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
    CAVE_UI_MAX_STOCK_APPS = 16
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
    uint32_t _tel_pad;
    float c0_scale[2];
    uint32_t poly_count;
    uint32_t _poly_pad;

    char str[UI_STR_COUNT][24];
    CaveUiVal vals[UI_VAL_TOTAL];
    CaveUiEllipse circles[CAVE_UI_MAX_CIRCLES];
    CaveUiPoly polys[CAVE_UI_MAX_POLYS];
    CaveUiSlot slots[CAVE_UI_MAX_SLOTS];
} CaveUiBlock;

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
    uint32_t _hdr_pad;

    // Float constants in RW memory (zero .rodata reads in XO cave)
    float c_32;
    float c_inv32;
    float c_zero;
    float _c_pad;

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
    uint32_t _snap_pad;
    uint64_t hook_calls;
    uint64_t now_us;
    CavePadSample pad;

    // --- Cave internal state (zero .bss in cave) ---
    volatile uint32_t in_tick;
    int32_t primary_pad_handle;
    uint64_t last_tick_us;
    PhoneVmaCache vma;
} PhoneShared;

_Static_assert(sizeof(PhoneShared) <= 0x400, "PhoneShared must fit in 1 KiB");
_Static_assert(__builtin_offsetof(PhoneShared, orig_pad_read_state) ==
               __builtin_offsetof(CaveCommonHdr, orig_pad_read_state),
               "PhoneShared must start with CaveCommonHdr");

#endif
