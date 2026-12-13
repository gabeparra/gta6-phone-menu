#ifndef GTA6_OFFSETS_H
#define GTA6_OFFSETS_H

#include <stdint.h>

// Verified RVAs for Grand Theft Auto VI (PS5 Title ID: PPSA38500, Version: 01.002.001).
// All values are relative to the eboot.bin image base (typically 0x400000).
//
// Attribution: PPSA38500 01.002.001 engine/GOT/patch offsets cross-referenced from:
//   - ZiZc3/VI-Patch (https://github.com/ZiZc3/VI-Patch)
//   - Eizovoid/gta-vi-ps5-patches (https://github.com/Eizovoid/gta-vi-ps5-patches)
//   - voidgrain/vice-suite (https://github.com/voidgrain/vice-suite)
//   - OpenLeonidaLoader (Scaleform UI movie hooks)

#define GTA6_TITLE_ID                    "PPSA38500"
#define GTA6_VERSION_STR                 "01.002.001"
#define GTA6_IMAGE_SIZE                  UINT64_C(0x0E7C8000)

// GOT import slots inside eboot.bin (firmware-independent for 01.002.001)
#define GTA6_GOT_SCE_PAD_READ_STATE      UINT64_C(0x0A3EA780)
#define GTA6_GOT_SCE_KERNEL_VQUERY       UINT64_C(0x0A3EA9C0)

// Version fingerprint & direct XO-safe CheatTable function pointers (01.002.001)
#define GTA6_RVA_CHEAT_TABLE             UINT64_C(0x09ECE1D0)
#define GTA6_RVA_CHEAT_HEAL_REPAIR       UINT64_C(0x053775C0)
#define GTA6_RVA_CHEAT_WANTED_UP         UINT64_C(0x05377AC0)
#define GTA6_RVA_CHEAT_WANTED_DOWN       UINT64_C(0x05377D50)
#define GTA6_RVA_CHEAT_WEATHER           UINT64_C(0x053780C0)

// RW cheat-session & save-guard globals (01.002.001, cross-ref EizoVoid Story Missions with Cheats):
// Clearing these RW bits keeps manual saving and mission autosaves enabled after vanilla cheats.
#define GTA6_RVA_CHEAT_SESSION_BITS      UINT64_C(0x0C3401A0) // u32 bit array: bit 22 (1u<<22) = cheat used
#define GTA6_CHEAT_SESSION_BIT_USED      UINT32_C(1u << 22)
#define GTA6_RVA_CHEAT_SAVE_GUARD_PTR    UINT64_C(0x0DCECD08) // ptr -> +0x1D0 u32 flags: bit 3 (0x08) = save lock
#define GTA6_CHEAT_SAVE_GUARD_OFF        UINT64_C(0x1D0)
#define GTA6_CHEAT_SAVE_GUARD_BIT        UINT32_C(0x08)

// Core game state & entity globals
#define GTA6_RVA_GAME_STATE_FLAGS        UINT64_C(0x0AD94BA0) // u32 == 0x30003 in free roam
#define GTA6_GAME_STATE_FREE_ROAM        UINT32_C(0x00030003)
#define GTA6_RVA_LOCAL_PLAYER_PED        UINT64_C(0x0DCDBCB0) // CPed*
#define GTA6_RVA_LOCAL_PLAYER_VEH        UINT64_C(0x0DCEBCE0) // CVehicle*
#define GTA6_RVA_PHYSICS_LOCK_SINGLETON  UINT64_C(0x0E6B6F10)
#define GTA6_RVA_ENTITY_POOLS            UINT64_C(0x0E799500)
#define GTA6_RVA_VEHICLE_POOL_PTR        UINT64_C(0x0E799510) // EntityPools[2] (CVehicle pool)

// Scaleform UI / HUD movie registry & hooks (PPSA38500 v01.002.001)
#define GTA6_RVA_UI_MOVIE_LIST           UINT64_C(0x0E76F4D0)
#define GTA6_RVA_UI_ON_ACQUIRE_SLOT      UINT64_C(0x0A2CAFF0)
#define GTA6_RVA_UI_ON_ACQUIRE_ORIG      UINT64_C(0x01753B30)
#define GTA6_RVA_UI_GET_MEMBER           UINT64_C(0x01D49810)
#define GTA6_RVA_UI_SET_MEMBER           UINT64_C(0x01D4C170)
#define GTA6_RVA_UI_CREATE_OBJECT        UINT64_C(0x01D4F9B0)
#define GTA6_RVA_UI_INVOKE_METHOD        UINT64_C(0x01D516D0)
#define GTA6_RVA_UI_FIND_OBJECT          UINT64_C(0x08DDF110)

// Engine physics, vehicle, streaming, time & player functions (01.002.001, XO-safe)
#define GTA6_RVA_PHYSICS_UNLOCK          UINT64_C(0x00001000) // void(void* singleton)
#define GTA6_RVA_PHYSICS_LOCK            UINT64_C(0x00001050) // void(void* singleton)
#define GTA6_RVA_GET_VEH_PARTS_COMP      UINT64_C(0x0028BDB0) // uint8_t*(uint32_t vehHandle)
#define GTA6_RVA_GET_PHYSICS_COLLIDER    UINT64_C(0x00497140) // uint8_t*(uint32_t entityHandle)
#define GTA6_RVA_STREAM_READY_B          UINT64_C(0x00685DF0) // bool(uint16_t* req)
#define GTA6_RVA_STREAM_READY_A          UINT64_C(0x00693730) // bool(uint16_t* req)
#define GTA6_RVA_STREAM_RELEASE          UINT64_C(0x006B9DA0) // void(uint16_t* req)
#define GTA6_RVA_SYNC_ENT_LOOKUP         UINT64_C(0x00DFB600) // uint8_t*(uint32_t entityHandle)
#define GTA6_RVA_STREAM_REQUEST          UINT64_C(0x01908520) // void(u16* req, u32* model, void* ctx, 0, 9, 1, 0, u8* aux)
#define GTA6_RVA_SET_COLLIDER_VELOCITY   UINT64_C(0x01E7C8A0) // void(uint8_t* sub, __m128 vel)
#define GTA6_RVA_SET_ENTITY_FLAG         UINT64_C(0x01FD29E0) // void(uint8_t* ent, uint32_t flag, int value)
#define GTA6_RVA_SYNC_ENT_APPLY          UINT64_C(0x03761070) // void(uint8_t* syncObj)
#define GTA6_RVA_HEALTH_RESTORE          UINT64_C(0x04F0C3B0) // void(uint32_t pedHandle)
#define GTA6_RVA_SPAWN_VEHICLE           UINT64_C(0x05378380) // void(uint64_t modelHash)
#define GTA6_RVA_CLOCK_SET_TIME          UINT64_C(0x0537AFD0) // void(int hour, int minute, int second)

// Direct vehicle spawner, clock & weather/season globals (01.002.001)
#define GTA6_RVA_LAST_CHEAT_VEH          UINT64_C(0x0A753E4C) // u32 last spawned vehicle handle
#define GTA6_RVA_STREAM_CTX              UINT64_C(0x0CC64B30) // streaming context passed to StreamRequest
#define GTA6_RVA_GAME_CLOCK              UINT64_C(0x0DCEC6D0) // int32_t[8]: wday,day,month,year,hour,min,sec,ms
#define GTA6_RVA_ARCHETYPE_MAP           UINT64_C(0x0E561800) // model hash -> model index map

// Direct RW weather & season globals (cross-ref voidgrain/vice-suite EngineWorld.cpp)
#define GTA6_RVA_WEATHER_DAY_OFFSET      UINT64_C(0x0D796CC0) // u64 zeroed on season switch
#define GTA6_RVA_WEATHER_TARGET          UINT64_C(0x0D796D30) // i32 scripted transition target (-1 = none)
#define GTA6_RVA_WEATHER_FORCED          UINT64_C(0x0D796D48) // i32 forced weather (0 = none)
#define GTA6_RVA_WEATHER_PINNED          UINT64_C(0x0D796D4C) // i32 script-pinned weather (-1 = none)
#define GTA6_RVA_WEATHER_PATTERN_COUNT   UINT64_C(0x0D7970B0) // u16
#define GTA6_RVA_WEATHER_SETS            UINT64_C(0x0D7970B8) // WeatherSetEntry* (4 entries, stride 0x18)
#define GTA6_RVA_WEATHER_SET_COUNT       UINT64_C(0x0D7970C0) // u16 (4)
#define GTA6_RVA_WEATHER_ACTIVE          UINT64_C(0x0D7970C8) // u32[2] = { setIndex, cycleIndex }

#define GTA6_SEASON_WINTER_HASH          UINT32_C(0x3EAC282A)
#define GTA6_SEASON_SPRING_HASH          UINT32_C(0x6A4FDBC9)
#define GTA6_SEASON_SUMMER_HASH          UINT32_C(0x91F6D955)
#define GTA6_SEASON_AUTUMN_HASH          UINT32_C(0x6C51F409)

// Direct RW timecycle color filter globals (cross-ref ZiZc3/VI-Patch colorfilter.h)
#define GTA6_RVA_TC_MODS_PTR             UINT64_C(0x0D797170) // u64 -> array of modifier pointers
#define GTA6_RVA_TC_MODS_COUNT           UINT64_C(0x0D797178) // u16 count
#define GTA6_RVA_TC_DICT_PTR             UINT64_C(0x0D797188) // u64 -> sorted 16B {u32 hash, u32, u64 mod*}
#define GTA6_RVA_TC_DICT_COUNT           UINT64_C(0x0D797190) // u16 count
#define GTA6_RVA_TC_OV_IDX               UINT64_C(0x0D79C5A4) // i32 override modifier index (-1 = none)
#define GTA6_RVA_TC_OV_STR               UINT64_C(0x0D79C5A8) // f32 override strength (0.0..1.0)
#define GTA6_RVA_TC_OV_ON                UINT64_C(0x0D79C5AC) // u8 override enabled (0/1)

// Verified entity flags for SetEntityFlag(ent, flag, 1/0)
#define GTA6_ENT_FLAG_PED_GOD            UINT32_C(0x21C)
#define GTA6_ENT_FLAG_PED_NO_FALL        UINT32_C(0x419)
#define GTA6_ENT_FLAG_VEH_GOD            UINT32_C(0x1E2)

// Player progression: Max Muscle & Stamina (layouts documented in player_stats.c)
#define GTA6_RVA_PHYS_SAVE_MGR_CAP       UINT64_C(0x0C3420D0) // u32 bucket count (32 observed)
#define GTA6_RVA_PHYS_SAVE_MGR_ARR       UINT64_C(0x0C3420D8) // u64 -> save callback buckets, stride 0x28
#define GTA6_RVA_WORLD_POOL_HOST_PTR     UINT64_C(0x0ABC28C8) // u64 -> script ref pool host (0x0ABC2818 + 0xB0)
#define GTA6_RVA_STAT_MANAGER_PTR        UINT64_C(0x0DCECD10) // u64 -> g_StatManager
#define GTA6_RVA_STAT_INT_VTABLE         UINT64_C(0x0A1DBE68) // vtable of an int32 stat object
#define GTA6_RVA_PLAYER_CHAR_MGR_PTR     UINT64_C(0x0C31F340) // u64 -> g_PlayerCharacterManager
#define GTA6_RVA_SET_PED_ATTR_BASE_RANK  UINT64_C(0x01A4A8C0) // bool(CPed*, int32 attr 0..36, int32 rank)

// Entity & collider structure offsets
#define GTA6_ENT_TYPE_OFF                0x30u  // uint8_t: 2 == vehicle
#define GTA6_ENT_XFORM_OFF               0x40u  // 64 bytes: right(16), fwd(16), up(16), sectorPos(16)
#define GTA6_ENT_HANDLE_OFF              0x9Cu  // uint32_t handle
#define GTA6_ENT_VTBL_SET_XFORM          0x178u // void(ent*, const void* xform, int, int, int)
#define GTA6_COLLIDER_VTBL_SET_VEL       0x150u // void(phys*, __m128 vel)
#define GTA6_HANDLE_TYPE_VEHICLE         2u

// Entity pool structure offsets
#define GTA6_POOL_BASE_OFF               0x00u
#define GTA6_POOL_STRIDE_OFF             0x08u
#define GTA6_POOL_CAP_OFF                0x0Cu
#define GTA6_POOL_FLAGS_OFF              0x20u
#define GTA6_POOL_ACTIVE_MASK_OFF        0x28u

// --- Optional Add-On Detection & Control RVAs (PPSA38500 01.002.001) ---
// 1. ZiZc3/VI-Patch (v1.6+ payload & PS Patch XML)
// Every site below was cross-checked against the GROUPS[] patch table decoded from the shipped
// vi-patch-v1.6.elf (sha256 3f62f1cc...) and against upstream src/patches.h. Patch XML files
// list absolute addresses (image base 0x400000); the values here are RVAs (address - 0x400000).
#define VIPATCH_RVA_FPS_SETTER           UINT64_C(0x03F73E51) // b8 3c = 60fps, b8 28 = 40fps, b8 1e = 30fps
#define VIPATCH_RVA_RES_SCALE            UINT64_C(0x062EADC0) // c7 87 90 00 00 00 + f32: 00 00 00 3f = 1080p, ab aa aa 3e = 720p
#define VIPATCH_RVA_FIRST_PERSON_SITE    UINT64_C(0x04BBE045) // e9 = First person cave (R3 + Right)
#define VIPATCH_RVA_NO_VIGNETTE_1        UINT64_C(0x00A722AF) // 0f 81 (live) or e9 (xml)
#define VIPATCH_RVA_NO_DOF               UINT64_C(0x040252BB) // 00 = off (orig 02)
#define VIPATCH_RVA_NO_LENS_FLARE        UINT64_C(0x00A72FF4) // 94 ad e9 17
#define VIPATCH_RVA_NO_MOTION_BLUR       UINT64_C(0x038EC0EF) // c5 f8 57 c0 90
#define VIPATCH_RVA_MOTION_BLUR_STR      UINT64_C(0x0C62C408) // float[2] live motion blur strength
#define VIPATCH_RVA_MOTION_BLUR_LIVE_U8  UINT64_C(0x0C62C3EC) // u8 live motion blur toggle
#define VIPATCH_RVA_NO_BLOOM             UINT64_C(0x00A732BA) // e8 41 8c 4f 08
#define VIPATCH_RVA_NO_DARK_EDGES        UINT64_C(0x064B7466) // c5 f8 10 05 e2 76 7c 03 (orig c5 f8 10 05 fe 2b 2e 07: compare all 8!)
#define VIPATCH_RVA_NO_DARK_EDGES_HALF   UINT64_C(0x064B7481) // c5 f8 10 05 ff 2b 2e 07 = v1.9+ half-strength form (orig c5 fa ...)
#define VIPATCH_RVA_NO_CAM_SHAKE         UINT64_C(0x00EC6C40) // c3 90 90 90
#define VIPATCH_RVA_FREECAM_SITE         UINT64_C(0x0840F873) // e9 = Freecam cave (R3 + Left)
#define VIPATCH_RVA_FREECAM_STATE        UINT64_C(0x0E7C7E00) // struct fcst { u32 on; ... float speed @ +0x60 }
#define VIPATCH_RVA_FREECAM_SPEED        UINT64_C(0x0E7C7E60) // float speed m/s (0.25..128)
#define VIPATCH_RVA_GYRO_SITE            UINT64_C(0x08412402) // e9 = Gyro aim cave
#define VIPATCH_RVA_WEATHER_FIX_SITE     UINT64_C(0x0151BF25) // e9 = Weather fix 3.3
#define VIPATCH_RVA_WEATHER_CLASSIC_SITE UINT64_C(0x014E7421) // 6b c0 43 66 = Weather fix Classic (orig 48 8b 74 d6)
#define VIPATCH_RVA_NO_CLOTHING_SITE     UINT64_C(0x06C7C1FB) // e9 00 d6 2e 02 = No clothing cave (R3 + Down), v1.6 and later (orig e8)
#define VIPATCH_RVA_GORE_DEAD_BODIES     UINT64_C(0x0603702E) // ff ff ff 7f (orig 10 27 00 00)
#define VIPATCH_RVA_FOV_SITE             UINT64_C(0x0196C03C) // e9 = projection hook, SHARED by FOV and Ultrawide
#define VIPATCH_RVA_FOV_VIEW_SITE        UINT64_C(0x00A7A35B) // e9 10 ff 4e 08 = FOV-only view hook (orig c5 fa 10 85)
#define VIPATCH_RVA_ULTRAWIDE_SITE       UINT64_C(0x00A7A30C) // e9 35 ff 4e 08 = Ultrawide-only hook (orig c5 fa 10 0d)
#define VIPATCH_RVA_ULTRAWIDE_ASPECT     UINT64_C(0x08F6A231) // f32 imm in the ultrawide cave: 2.3333 = 21:9, 3.5555 = 32:9
#define VIPATCH_ULTRAWIDE_ASPECT_21      UINT32_C(0x40155555)
#define VIPATCH_ULTRAWIDE_ASPECT_32      UINT32_C(0x40638E39)
#define VIPATCH_RVA_FOV_TP               UINT64_C(0x0E7C7F80) // u32 3rd-person FOV % (30..400)
#define VIPATCH_RVA_FOV_FP               UINT64_C(0x0E7C7F88) // u32 1st-person FOV % (30..400)
#define VIPATCH_RVA_120HZ_GOT            UINT64_C(0x0A3EAA00) // sceVideoOutOpen GOT -> 0x8F6BE00
#define VIPATCH_RVA_120HZ_CAVE           UINT64_C(0x08F6BE00)
#define VIPATCH_RVA_UNCENSORED           UINT64_C(0x0847B8A4) // 40 0f b6 cf 80 cd 10 90 (orig 89 f9 81 c9 00 10 00 00)
#define VIPATCH_RVA_SKIP_INTRO           UINT64_C(0x04477F43) // c7 47 08 01 00 00 00 eb 0f (orig cc padding)
#define VIPATCH_RVA_MANDY_SITE           UINT64_C(0x0113C28C) // e9 6f d4 e2 07 = Mandy replaces Lucia (orig e8)
#define VIPATCH_RVA_CLOSE_FIX            UINT64_C(0x065743B2) // 01 = Close game fix (orig 20); same byte as the EizoVoid patch
#define VIPATCH_RVA_PRO_PRESET           UINT64_C(0x01071014) // c0 5b c2 08 = PS5 preset on PS5 Pro, PSSR or TAA (orig 38 66 07 0d)
#define VIPATCH_RVA_PRO_PRESET_TAA       UINT64_C(0x000F3447) // 8c 37 ba 09 = TAA-only line of that preset (orig 04 42 ff 0d)
#define VIPATCH_RVA_HIDDEN_SETTINGS      UINT64_C(0x01F6B340) // e9 3b 05 00 07 = Unlock hidden settings hook (orig 55 48 89 e5)

// VI-Patch v1.9+ live menu rows in RW BSS (owned by vi-patch.elf; writing toggles live!)
#define VIPATCH_RVA_OWNTOG_TITLE_0       UINT64_C(0x09ECA1C0) // joaat("vip_no_vignette") = 0x8b8b0024
#define VIPATCH_RVA_OWNTOG_TITLE_15      UINT64_C(0x09EC9960) // joaat("vip_color_filter") = 0x24619ea2
#define VIPATCH_RVA_OWNTOG_TITLE_22      UINT64_C(0x09EC9B90) // joaat("vip_dismember")
#define VIPATCH_RVA_OWNTOG_VAL_NO_VIG    UINT64_C(0x0E7C7D00) // u8/u32 0..1
#define VIPATCH_RVA_OWNTOG_VAL_NO_DARK   UINT64_C(0x0E7C7D04)
#define VIPATCH_RVA_OWNTOG_VAL_NO_DOF    UINT64_C(0x0E7C7D08)
#define VIPATCH_RVA_OWNTOG_VAL_NO_FLARE  UINT64_C(0x0E7C7D0C)
#define VIPATCH_RVA_OWNTOG_VAL_UNCENS    UINT64_C(0x0E7C7D10)
#define VIPATCH_RVA_OWNTOG_VAL_ULTRAWIDE UINT64_C(0x0E7C7D14) // u32 0=Off, 1=21:9, 2=32:9
#define VIPATCH_RVA_OWNTOG_VAL_NO_MB     UINT64_C(0x0E7C7D1C)
#define VIPATCH_RVA_OWNTOG_VAL_NO_BLOOM  UINT64_C(0x0E7C7D20)
#define VIPATCH_RVA_OWNTOG_VAL_FP_FOV    UINT64_C(0x0E7C7D24) // u32 0=Off, 1..74 -> 30+5*v %
#define VIPATCH_RVA_OWNTOG_VAL_GYRO      UINT64_C(0x0E7C7D2C)
#define VIPATCH_RVA_OWNTOG_VAL_CF_PRESET UINT64_C(0x0E7C7D3C) // u32 0..11
#define VIPATCH_RVA_OWNTOG_VAL_CF_STR    UINT64_C(0x0E7C7D40) // u32 0..10
#define VIPATCH_RVA_OWNTOG_VAL_NO_SHAKE  UINT64_C(0x0E7C7D44)
#define VIPATCH_RVA_OWNTOG_VAL_GORE_DEAD UINT64_C(0x0E7C7D54)
#define VIPATCH_RVA_OWNTOG_VAL_DISMEMBER UINT64_C(0x0E7C7D58) // u32 0..100 %

// 2. Eizovoid/gta-vi-ps5-patches (RVAs = XML address - 0x400000)
#define PS5PATCH_RVA_FPS_HOOK            UINT64_C(0x01751F82) // e9 4e fe ff ff = In-game FPS Counter
#define PS5PATCH_RVA_FPS_FLAGS           UINT64_C(0x0AFAD141) // bit 0x02: 0=visible, 1=hidden
#define PS5PATCH_FPS_FLAG_HIDDEN         UINT8_C(0x02)
#define PS5PATCH_RVA_STORY_CHEATS        UINT64_C(0x06DD3BD1) // 00 = Story Missions with Cheats active
#define PS5PATCH_RVA_STORY_CHEATS_SITE   UINT64_C(0x06B8E34F) // 48 8b 03 8b 38 31 c0
#define PS5PATCH_RVA_NEVER_DIE_SITE      UINT64_C(0x02D321A6) // 0f 84 39 01 00 00
#define PS5PATCH_RVA_NEVER_DIE_ARMOR     UINT64_C(0x01C644BD) // 4d 85 c9 74 36 (Body Armor + Never Die)
#define PS5PATCH_RVA_ALL_WEAPONS_SITE    UINT64_C(0x03E7B4BB) // e8 7c 46 26 01 (All Weapons Wheel+Trunk)
#define PS5PATCH_RVA_CLOSE_FIX           UINT64_C(0x065743B2) // 01 = Close Game error fix (== VIPATCH_RVA_CLOSE_FIX)

// Code cave scan range inside eboot.bin .text padding (used as fast-path; falls back to private
// mmap() RWX page when VI-Patch / Flying Cars / other tools fill .text padding).
#define GTA6_CAVE_SCAN_START             UINT64_C(0x08F69300)
#define GTA6_CAVE_SCAN_END               UINT64_C(0x08F6C000)
#define GTA6_CAVE_PREF_START             UINT64_C(0x08F6A600)
#define GTA6_CAVE_PREF_END               UINT64_C(0x08F6C000)

#endif
