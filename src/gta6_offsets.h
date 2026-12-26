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
// Flying Cars, PPSA38500 01.002.001. Checked individually on attachment.
#define GTA6_VTBL_VEH_AUTOMOBILE         UINT64_C(0x0A38D858)
#define GTA6_VTBL_VEH_BOAT               UINT64_C(0x0A38E198)
#define GTA6_VTBL_VEH_HELI               UINT64_C(0x0A38E638)
#define GTA6_VTBL_VEH_PLANE              UINT64_C(0x0A38EAF8)
#define GTA6_RVA_PED_IN_SEAT             UINT64_C(0x06D9CAF0)
#define GTA6_RVA_IN_AIR                  UINT64_C(0x06B5BD00)
#define GTA6_RVA_HEIGHT_ABOVE_GROUND     UINT64_C(0x06B6CD60)
#define GTA6_RVA_ON_ALL_WHEELS           UINT64_C(0x06D9FF40)
#define GTA6_RVA_SUPPRESS_CRIME_FRAME    UINT64_C(0x06BBE1F0)
#define GTA6_RVA_SPEECH_CONTEXT          UINT64_C(0x06AD5690)
#define GTA6_RVA_IS_AMBIENT_SPEECH       UINT64_C(0x06ACF5C0)
#define GTA6_RVA_IS_SCRIPTED_SPEECH      UINT64_C(0x06ACFEB0)
#define GTA6_RVA_STOP_AMBIENT_SPEECH     UINT64_C(0x06ADD730)

#define GTA6_RVA_VEHICLE_POOL_PTR        UINT64_C(0x0E799510) // EntityPools[2] (CVehicle pool)

// Scaleform UI / HUD movie registry & hooks (PPSA38500 v01.002.001)
// Beta 0.15. Previous completed render slot, 0x730 bytes per camera.
#define GTA6_RVA_CAM_RENDER_SLOT         UINT64_C(0x0E6B6FE8)
#define GTA6_RVA_CAM_VIEW_BUF            UINT64_C(0x0DCC8350)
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
#define GTA6_RVA_WEATHER_TABLE_COUNT     UINT64_C(0x0D796A00) // u32 weather type count (<= 256)
#define GTA6_RVA_WEATHER_TABLE_PTR       UINT64_C(0x0D796A38) // u64 -> weather table (stride 0x38, u32 hash @ +0)
#define GTA6_WEATHER_ENTRY_STRIDE        0x38u
#define GTA6_RVA_WEATHER_DAY_OFFSET      UINT64_C(0x0D796CC0) // u64 zeroed on season switch
#define GTA6_RVA_WEATHER_CUR_IDX         UINT64_C(0x0D796D10) // i32 current weather index
#define GTA6_RVA_WEATHER_NEXT_IDX        UINT64_C(0x0D796D14) // i32 next weather index
#define GTA6_RVA_WEATHER_BLEND           UINT64_C(0x0D796D18) // f32 weather transition blend
#define GTA6_RVA_WEATHER_TARGET          UINT64_C(0x0D796D30) // i32 scripted transition target (-1 = none)
#define GTA6_RVA_WEATHER_FORCED          UINT64_C(0x0D796D48) // i32 forced weather (0 = none)
#define GTA6_RVA_WEATHER_PINNED          UINT64_C(0x0D796D4C) // i32 script-pinned weather (-1 = none)
#define GTA6_RVA_WEATHER_PATTERN_COUNT   UINT64_C(0x0D7970B0) // u16
#define GTA6_RVA_WEATHER_SETS            UINT64_C(0x0D7970B8) // WeatherSetEntry* (4 entries, stride 0x18)
#define GTA6_RVA_WEATHER_SET_COUNT       UINT64_C(0x0D7970C0) // u16 (4)
#define GTA6_RVA_WEATHER_ACTIVE          UINT64_C(0x0D7970C8) // u32[2] = { setIndex, cycleIndex }

#define GTA6_WEATHER_SUNNY_HASH          UINT32_C(0x614A1F91)
#define GTA6_WEATHER_CLEAR_HASH          UINT32_C(0x36A83D84)
#define GTA6_WEATHER_CLOUDS_HASH         UINT32_C(0x30FDAF5C)
#define GTA6_WEATHER_OVERCAST_HASH       UINT32_C(0xBB898D2D)
#define GTA6_WEATHER_FOG_HASH            UINT32_C(0xD61BDE01)
#define GTA6_WEATHER_RAIN_HASH           UINT32_C(0x54A69840)
#define GTA6_WEATHER_THUNDER_HASH        UINT32_C(0xB677829F)
#define GTA6_WEATHER_THUNDERSTORM_HASH   UINT32_C(0x7C1C4A13)
#define GTA6_WEATHER_HURRICANE_HASH      UINT32_C(0x320D0951)
#define GTA6_WEATHER_SANDSTORM_HASH      UINT32_C(0xB17F6111)

// Native vehicle deletion and waypoint manager (PPSA38500 01.002.001, RVAs = reference VA - 0x400000)
#define GTA6_RVA_DELETE_VEHICLE          UINT64_C(0x028CA6B0) // void(CVehicle *veh) (VA 0x02CCA6B0)
#define GTA6_RVA_WAYPOINT_MGR            UINT64_C(0x0AF92958) // void* (+0x14A==0 active, f32 x@+0xD0, y@+0xD4) (VA 0x0B392958)

// Direct RW water level & water quads globals (PPSA38500 01.002.001)
#define GTA6_RVA_WATER_HEIGHT            UINT64_C(0x0DC8B864) // f32 global ocean water height (m)
#define GTA6_RVA_WATER_QUADS_PTR         UINT64_C(0x0C14EF98) // u64 -> water quads manager (u16 @ +8 == 0x1C30)
#define GTA6_WATER_QUADS_MAGIC           UINT16_C(0x1C30)

// Script-thread tick hook site & RAGE native/engine RVAs for live Stream Effects (PPSA38500 01.002.001)
#define GTA6_RVA_SCRIPT_TICK_CALL_SITE   UINT64_C(0x06C7C1FB) // orig: e8 50 4e 38 f9 -> call GTA6_RVA_PHYSICS_LOCK
#define GTA6_RVA_VEH_GET_SEATS           UINT64_C(0x000029D0) // void*(u32 vehHandle); u32 driver @ +0x84
#define GTA6_RVA_RESOLVE_ENTITY_GUID     UINT64_C(0x006CCC70) // void*(const u64 guid[2])
#define GTA6_RVA_GET_ENTITY_GUID         UINT64_C(0x008962F0) // void(void* ent, u64 out_guid[2], int flags)
#define GTA6_RVA_PED_CLEANUP_A           UINT64_C(0x01832910) // void(void* obj, void** slot)
#define GTA6_RVA_PED_VAR_REQUEST         UINT64_C(0x01907E80) // void(void* req, int zero, void* aux, 64 zero stack bytes)
#define GTA6_RVA_ENTITY_DELETE_RAW       UINT64_C(0x01C748C0) // void(void* ent)
#define GTA6_RVA_PED_POST_CREATE         UINT64_C(0x01FCD9A0) // void(void* ped, int, int)
#define GTA6_RVA_PED_VAR_LOOKUP          UINT64_C(0x02AC0430) // struct{u64,u32}(u64 modelHash, int flags)
#define GTA6_RVA_PED_VAR_RELEASE         UINT64_C(0x02AEE7D0) // void(void* var_req)
#define GTA6_RVA_PED_CREATE              UINT64_C(0x053A8970) // void*(void* create_params)

// RAGE native handler RVAs (called via scrNativeCallContext on script thread)
#define GTA6_NAT_GET_VEH_PED_IS_IN       UINT64_C(0x06AEEB50) // argc=3: {guid0, guid1, 0} -> veh_guid[2]
#define GTA6_NAT_SET_CLOCK_TIME          UINT64_C(0x06B144D0) // argc=4: {hour, minute, second, 0}
#define GTA6_NAT_SET_ENT_VELOCITY        UINT64_C(0x06B61490) // argc=4: {guid0, guid1, vx|vy, vz}
#define GTA6_NAT_GET_ENT_VELOCITY        UINT64_C(0x06B64340) // argc=3: {guid0, guid1, 0} -> float[3]
#define GTA6_NAT_SET_ENT_COORDS          UINT64_C(0x06B753E0) // argc=8: {guid0, guid1, x|y, z, h, 0, 0, 0}
#define GTA6_NAT_DRAW_LIGHT              UINT64_C(0x06B80860) // argc=7: {x|y, z, r, g, b, range, intensity}
#define GTA6_NAT_PED_VAR_READY           UINT64_C(0x06BADD30) // argc=2: {var0, var1} -> bool
#define GTA6_NAT_SET_WANTED_LEVEL        UINT64_C(0x06BB9F60) // argc=3: {ped0, ped1, stars}
#define GTA6_NAT_GET_MAX_WANTED          UINT64_C(0x06BBBB20) // argc=0 -> int
#define GTA6_NAT_SET_MAX_WANTED_AUX      UINT64_C(0x06BBBF00) // argc=1: {stars}
#define GTA6_NAT_CLEAR_WANTED_FAST       UINT64_C(0x06BBDF40) // argc=4: {ped0, ped1, 0, 1} -> int32 incident
#define GTA6_NAT_CLEAR_WANTED_EVENT      UINT64_C(0x06B940C0) // argc=5: {ped0, ped1, 0x11CA4541, 0, 0}
#define GTA6_NAT_CLEAR_WANTED_A          UINT64_C(0x06BC1E60) // argc=2: {ped0, ped1}
#define GTA6_NAT_CLEAR_WANTED_B          UINT64_C(0x06BBAD60) // argc=2: {ped0, ped1}
#define GTA6_NAT_INCIDENT_ACTIVE         UINT64_C(0x06BC5700) // argc=2: {incident, 0} -> bool
#define GTA6_NAT_CLEAR_INCIDENT          UINT64_C(0x06BC4C80) // argc=1: {incident}
#define GTA6_NAT_RESET_WANTED_STATE      UINT64_C(0x06BC01A0) // argc=3: {ped0, ped1, 0}
#define GTA6_RVA_INCIDENT_POOL_PTR       UINT64_C(0x0CD74880) // ptr -> incident pool (VA 0x0D174880)
#define GTA6_NAT_SET_MAX_WANTED          UINT64_C(0x06BBE9A0) // argc=1: {stars}
#define GTA6_NAT_SET_WEATHER             UINT64_C(0x06BC52E0) // argc=7: {hash, 1, persist, 0, 0, 0, 1}
#define GTA6_NAT_CLEAR_WEATHER           UINT64_C(0x06BCC050) // argc=0
#define GTA6_NAT_DELETE_PED              UINT64_C(0x06C33B20) // argc=1: {&guid}
#define GTA6_NAT_IS_PED_JUMPING          UINT64_C(0x06C373F0) // argc=2: {guid0, guid1} -> bool
#define GTA6_NAT_IS_PED_RAGDOLL          UINT64_C(0x06C374D0) // argc=2: {ped0, ped1} -> bool
// Legacy callers use this name. The handler checks ragdoll state, not height.
#define GTA6_NAT_IS_ENT_IN_AIR           GTA6_NAT_IS_PED_RAGDOLL
#define GTA6_NAT_IS_ENT_IN_WATER         UINT64_C(0x06C393B0) // argc=2: {guid0, guid1} -> bool
#define GTA6_NAT_GET_PED_GROUP           UINT64_C(0x06C3DC40) // argc=2: {guid0, guid1} -> grp_guid[2]
#define GTA6_NAT_SET_PED_CAN_RAGDOLL     UINT64_C(0x06C3ED40) // argc=3: {ped0, ped1, allow}
#define GTA6_NAT_SET_GROUP_MEMBER        UINT64_C(0x06C45990) // argc=4: {ped0, ped1, grp0, grp1}
#define GTA6_NAT_SET_PED_TO_RAGDOLL      UINT64_C(0x06C51B20) // argc=3: {ped0, ped1, &params} -> bool
#define GTA6_NM_RELAX                    UINT32_C(0x4349E22B) // joaat("relax")
#define GTA6_NAT_PLAYER_PED_ID           UINT64_C(0x06C7C390) // argc=0 -> ped_guid[2]
#define GTA6_NAT_CHANGE_PLAYER_PED       UINT64_C(0x06C7C7A0) // argc=6: {0, guid0, guid1, 0, 0, 0}
#define GTA6_NAT_ACTIVATE_PHYSICS        UINT64_C(0x06C8F5F0) // argc=2: {guid0, guid1}
#define GTA6_NAT_HAS_MODEL_LOADED        UINT64_C(0x06CD0CD0) // argc=2: {hash64, 0} -> bool
#define GTA6_NAT_IS_MODEL_CDIMAGE        UINT64_C(0x06CD1C90) // argc=2: {hash64, 0} -> bool
#define GTA6_NAT_REQUEST_MODEL           UINT64_C(0x06CD1E10) // argc=2: {hash64, 0}
#define GTA6_NAT_IS_MODEL_VALID          UINT64_C(0x06CD2250) // argc=2: {hash64, 0} -> bool
#define GTA6_NAT_RELEASE_MODEL           UINT64_C(0x06CD6590) // argc=2: {hash64, 0}
#define GTA6_NAT_ADD_ENTITY_BLIP         UINT64_C(0x06D13090) // argc=8: {style, guid0, guid1, style, 0..} -> blip
#define GTA6_BLIP_STYLE_ALLY             UINT32_C(0xFAAB68A9)
#define GTA6_NAT_CLEAR_PED_TASKS         UINT64_C(0x06D35E20) // argc=4: {guid0, guid1, 0, 0}
#define GTA6_NAT_SET_VEH_PAINT           UINT64_C(0x06D93A60) // argc=3: {guid0, guid1, paint_hash}
#define GTA6_NAT_GET_LAST_VEHICLE        UINT64_C(0x06D9F040) // argc=0 -> veh_guid[2]

// Beta 0.12. Direct engine addresses in the reference include the 0x400000
// image base. Native dispatcher operands are already relative. See the audit.
#define GTA6_RVA_OBJECT_QUEUE           UINT64_C(0x0D7000C0)
#define GTA6_RVA_OBJECT_TOKEN           UINT64_C(0x00161A70)
#define GTA6_RVA_CREATE_OBJECT          UINT64_C(0x01BD8210)
#define GTA6_NAT_PLACE_OBJECT           UINT64_C(0x06C1CDB0)
#define GTA6_NAT_FREEZE_ENTITY          UINT64_C(0x06B641E0)
#define GTA6_NAT_REQUEST_COLLISION      UINT64_C(0x06CD1AF0)
#define GTA6_NAT_PROBE_FLOOR            UINT64_C(0x06D739E0)
#define GTA6_RVA_HUD_TOAST_FN           UINT64_C(0x05312480)
#define GTA6_RVA_HUD_TOAST_MGR          UINT64_C(0x0AFB1B18)
#define GTA6_RVA_HUD_TOAST_READY        UINT64_C(0x0AFA9500)
#define GTA6_RVA_HUD_TICKER             UINT64_C(0x05312B80)
#define GTA6_RVA_HUD_UPDATE             UINT64_C(0x05311EB0)
#define GTA6_RVA_PLAY_CUE               UINT64_C(0x01F12970)
#define GTA6_RVA_CUE_MANAGER            UINT64_C(0x0CD2AD40)
#define GTA6_HUD_TOAST_STYLE_HELP       UINT32_C(0xEDE11BCF)
#define GTA6_HUD_UPDATE_STYLE           UINT32_C(0x6ED20DB5)
#define GTA6_CUE_BANK                   UINT32_C(0xC39B8368)
#define GTA6_CUE_POSITIVE               UINT32_C(0x2C84219D)
#define GTA6_CUE_NEUTRAL                UINT32_C(0x7B418F1B)
#define GTA6_CUE_NEGATIVE               UINT32_C(0xA4A0B4D3)
#define GTA6_CUE_OBJECTIVE              UINT32_C(0x06C0BA6F)
#define GTA6_PROP_RAMP                  UINT64_C(0x54FB846B4B7D7821)
#define GTA6_PROP_BOWLING_RAMP          UINT64_C(0x5BF44C7B7CC9FE4F)
#define GTA6_PROP_CONE                  UINT64_C(0x3505FBFE0F42198F)
#define GTA6_PROP_BALL                  UINT64_C(0xE5F2391D468C4722)
#define GTA6_PROP_DUMPSTER              UINT64_C(0x562D22A2B2A59D6A)
#define GTA6_PROP_SOFA                  UINT64_C(0x2C89E0D0DC2BE180)
#define GTA6_PROP_TOILET                UINT64_C(0x32486C93E6F55D94)
#define GTA6_PROP_HAY                   UINT64_C(0x94A3F84147AE8483)
#define GTA6_PROP_FLAMINGO              UINT64_C(0x0E1145537E1FB77C)
#define GTA6_HANDLE_TYPE_OBJECT         4u
#define GTA6_DROP_METERS                4000
#define GTA6_PROP_FORWARD_METERS        4
#define GTA6_PROP_Z_OFFSET_BITS         UINT32_C(0xBF666666)
#define GTA6_KEEP_HEADING_BITS          UINT32_C(0x4E6E6B28)
#define GTA6_CUE_VOLUME_BITS            UINT32_C(0xC2C80000)

// Beta 0.11. Reference sites and argument layouts in docs/stream-effects.md.
// Direct absolute references in the ELF use a 0x400000 image base.
#define GTA6_RVA_VEH_APPEARANCE         UINT64_C(0x0069CB50)
#define GTA6_RVA_ITEM_INDEX_PTR         UINT64_C(0x0CC65280)
#define GTA6_RVA_ITEM_BASE_PTR          UINT64_C(0x0E67DAC0)
#define GTA6_RVA_ITEM_VTABLE            UINT64_C(0x0A115B30)
#define GTA6_RVA_PED_POOL_PTR           UINT64_C(0x0DCECE80)
#define GTA6_RVA_PED_STATES_PTR         UINT64_C(0x0B0F6398)
#define GTA6_RVA_PED_COMPONENT          UINT64_C(0x000226D0)
#define GTA6_RVA_BLIP_POOL_PTR          UINT64_C(0x0E769488)
#define GTA6_RVA_CAM_FORWARD            UINT64_C(0x0D826980)
#define GTA6_NAT_REMOVE_VEH_ITEM        UINT64_C(0x06DA0790)
#define GTA6_NAT_GUARD_INVINCIBLE       UINT64_C(0x06B63A70)
#define GTA6_NAT_POLICE_IGNORE          UINT64_C(0x06BBA9D0)
#define GTA6_NAT_SET_GRADING            UINT64_C(0x06B87970)
#define GTA6_NAT_GRADING_STRENGTH       UINT64_C(0x06B88150)
#define GTA6_NAT_CLEAR_GRADING          UINT64_C(0x06B84040)
#define GTA6_NAT_CREATE_CAM             UINT64_C(0x06B1BC70)
#define GTA6_NAT_CAM_EXISTS             UINT64_C(0x06B18AC0)
#define GTA6_NAT_CAM_RENDERING          UINT64_C(0x06B19270)
#define GTA6_NAT_CAM_ACTIVE             UINT64_C(0x06B18C30)
#define GTA6_NAT_RENDER_CAMS            UINT64_C(0x06B1A040)
#define GTA6_NAT_DESTROY_CAM            UINT64_C(0x06B18540)
#define GTA6_NAT_CAM_ATTACH             UINT64_C(0x06B1A190)
#define GTA6_NAT_CAM_POINT              UINT64_C(0x06B19E00)
#define GTA6_NAT_CAM_COORD              UINT64_C(0x06B18860)
#define GTA6_NAT_CAM_ROT                UINT64_C(0x06B19430)
#define GTA6_NAT_GAME_CAM_COORD         UINT64_C(0x06B1B410)
#define GTA6_NAT_GAME_CAM_ROT           UINT64_C(0x06B1A4D0)
#define GTA6_NAT_IS_SHOOTING            UINT64_C(0x06C392E0)
#define GTA6_NAT_START_RAY              UINT64_C(0x06CD06F0)
#define GTA6_NAT_RAY_RESULT             UINT64_C(0x06CCF0A0)
#define GTA6_VEH_PAINT_CATEGORY         UINT32_C(0xFDB508CB)
#define GTA6_VEH_WRAP_CATEGORY          UINT32_C(0x805D8F10)
#define GTA6_VEH_STANCE_CATEGORY        UINT32_C(0xE6DE018F)
#define GTA6_STANCE_LOW                 UINT32_C(0xB6A20F91) // cmn_statmod_suspension_lower_08
#define GTA6_STANCE_HIGH                UINT32_C(0x5A7A3490) // cmn_statmod_suspension_raise_08
#define GTA6_WRAP_CHROME                UINT32_C(0xC8EA6E76)
#define GTA6_WRAP_GOLD                  UINT32_C(0xF81E05F2)
#define GTA6_GRADE_NIGHT                UINT32_C(0x8655EAC1)
#define GTA6_GRADE_NOIR                 UINT32_C(0x4D59E4EC)
#define GTA6_GRADE_FILM                 UINT32_C(0x01057E68)
#define GTA6_MODEL_CAT                  UINT64_C(0xE69175F200B551C1)
#define GTA6_MODEL_PIG                  UINT64_C(0x1BBCE74E70DFE583)
#define GTA6_MODEL_CHICKEN              UINT64_C(0x502A0DAC6F986643)
#define GTA6_MODEL_ALLIGATOR            UINT64_C(0xD824844D21A18524)
#define GTA6_MODEL_FLAMINGO             UINT64_C(0xF54FE917BD4C3602)
#define GTA6_MODEL_PELICAN              UINT64_C(0xD955E0D015E02B62)
#define GTA6_MODEL_DEER                 UINT64_C(0xF66D786383A564C6)

// Beta 0.10. Call-site addresses in menu.elf .text were checked against menu.asm.
// Handlers receive NativeCallCtx. Each entity GUID occupies two u64 slots.
#define GTA6_NAT_GET_SCRIPT_PED            UINT64_C(0x06C7C1D0) // 5c5b5 | 0 -> ped GUID
#define GTA6_NAT_APPLY_PED_VARIATION       UINT64_C(0x06BACBF0) // 2627d | 5: ped, var0, var1, 0
#define GTA6_NAT_REFILL_STAMINA            UINT64_C(0x06C41890) // 9b71 | 3: ped, 1.0f
#define GTA6_NAT_SET_TIME_SCALE            UINT64_C(0x06BC4840) // accd | 1: f32 scale
#define GTA6_NAT_IS_RUNNING                UINT64_C(0x06D20250) // a350 | 2: ped -> bool
#define GTA6_NAT_SET_DRUNK                 UINT64_C(0x06C36950) // 336e8 | 4: ped, on, f32 strength
#define GTA6_NAT_CAM_SHAKING               UINT64_C(0x06B1C0A0) // 335ee | 0 -> bool
#define GTA6_NAT_SHAKE_CAM                 UINT64_C(0x06B1A130) // 3363d | 2: hash, 1.0f
#define GTA6_NAT_STOP_CAM_SHAKE            UINT64_C(0x06B1CD30) // 335b1 | 1: 1
#define GTA6_NAT_IS_VISIBLE                UINT64_C(0x06B5E3A0) // 2c2d3 | 2: entity -> bool
#define GTA6_NAT_SET_VISIBLE               UINT64_C(0x06B60110) // 2c2f2 | 3: entity, visible
#define GTA6_NAT_SET_HEALTH_ZERO           UINT64_C(0x06B5E690) // 2cd78 | 7: ped, 0, 0, 0, 0, 0
#define GTA6_NAT_GET_PED_FLAG              UINT64_C(0x06C3D8F0) // 9c152 | 3: ped, flag -> bool
#define GTA6_NAT_SET_PED_FLAG              UINT64_C(0x06C3EE80) // 9c1a5 | 4: ped, flag, value
#define GTA6_NAT_SET_SEATBELT              UINT64_C(0x06AF5060) // 9c182 | 3: ped, on
#define GTA6_NAT_GET_ENGINE_HEALTH         UINT64_C(0x06DA5580) // 99111 | 2: vehicle -> f32
#define GTA6_NAT_SET_ENGINE_HEALTH         UINT64_C(0x06DA6780) // 99144 | 3: vehicle, f32 health
#define GTA6_NAT_REPAIR_BODY               UINT64_C(0x06DA1450) // 18c1c | 3: vehicle, 1.0f
#define GTA6_NAT_REPAIR_PARTS              UINT64_C(0x06DB2700) // 18c2e | 3: vehicle, 1.0f
#define GTA6_NAT_FIX_TYRE                  UINT64_C(0x06D9EA20) // 18c58 | 3: vehicle, index 0..7
#define GTA6_NAT_FIX_ENGINE                UINT64_C(0x06DA3FA0) // 18c9d | 3: vehicle, 0
#define GTA6_NAT_FIX_VEHICLE               UINT64_C(0x06D95430) // 18cc0 | 2: vehicle
#define GTA6_NAT_WASH_VEHICLE              UINT64_C(0x06D91510) // 1844f | 2: vehicle
#define GTA6_NAT_UPRIGHT_VEHICLE           UINT64_C(0x06DB2690) // 181ff | 5: vehicle, 1, 0, 0
#define GTA6_NAT_EXPLODE_VEHICLE           UINT64_C(0x06D92A70) // 181fa | 6: vehicle, 1, 0, 0, 0
#define GTA6_NAT_DAMAGE_VEH_PART           UINT64_C(0x04EF2620) // 6d982 | 9: vehicle, part, 1.0f, 1, 0, 0, 0, 0
#define GTA6_NAT_SET_ANGULAR_VELOCITY      UINT64_C(0x06B64820) // 44bc8 | 4: entity, xy, z
#define GTA6_NAT_INFINITE_AMMO             UINT64_C(0x06D7CBC0) // 18fe9 | 3: ped, on
#define GTA6_NAT_NO_RELOAD                 UINT64_C(0x06D83800) // 19053 | 3: ped, on
#define GTA6_NAT_EVERYONE_FLEES            UINT64_C(0x06BC04F0) // 3355c | 2: ped, each frame
#define GTA6_NAT_PED_DENSITY_A             UINT64_C(0x06C65DA0) // 13410 | 1: 0, each frame
#define GTA6_NAT_PED_DENSITY_B             UINT64_C(0x06C6A230) // 13426 | 1: 0, each frame
#define GTA6_NAT_PED_DENSITY_C             UINT64_C(0x06C6ABE0) // 13439 | 1: 0, each frame
#define GTA6_NAT_TRAFFIC_DENSITY           UINT64_C(0x06DC3B10) // 1344c | 1: 0, each frame
#define GTA6_NAT_BLACKOUT                  UINT64_C(0x06B80110) // 310b8 | 1: off/on
#define GTA6_NAT_EXPLOSION_FX              UINT64_C(0x06B55D00) // 6c9a8 | 8: xy, z, type, 0, damage, sound, hidden, shake

// Direct reads use the reference image base 0x400000 (4b35b, 6109d, 3107d).
#define GTA6_RVA_OUTFIT_TABLE_PTR         UINT64_C(0x0B10C730)
#define GTA6_RVA_LIGHTS_ENABLED           UINT64_C(0x0A912C54)
#define GTA6_MODEL_OUTFIT_KEY_OFF         0x68u // model info, 26174 / 4bba7
#define GTA6_STORY_MODEL_A                UINT64_C(0x6B13B6B43F959856)
#define GTA6_STORY_MODEL_B                UINT64_C(0xFBF1DAE41545B75D)
#define GTA6_SEATS_HANDLES_OFF            0x84u // 5ea4c..5ea5b, 16 u32 slots
#define GTA6_DRUNK_CAM_HASH               UINT32_C(0x38208C89)
#define GTA6_TYRE_DAMAGE_HASH             UINT32_C(0x85BE39BE)

// Verified PPSA38500 German Shepherd ped model hash
#define GTA6_DOG_MODEL_HASH              UINT64_C(0x1CFE14F55D98CE23)

// Entity model-info & population-flag offsets
#define GTA6_ENT_MODEL_INFO_OFF          0x20u
#define GTA6_MODEL_INFO_HASH_OFF         0x60u
#define GTA6_ENT_POP_FLAGS_OFF           0xE8u
#define GTA6_HANDLE_TYPE_PED             3u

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
