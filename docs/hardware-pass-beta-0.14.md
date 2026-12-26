# Beta 0.14 PS5 Hardware Pass (Group 1 Fixes)

Verified live on PS5 (`PPSA38500` `01.002.001`) on branch `beta/r5-group1-fixes` (tag `beta-0.14-phone`) using off-screen Remote Play capture (`chiaki-ng`) and independent visual QA.

All six Group 1 bugs from the [Beta 0.13 hardware pass](hardware-pass-2026-12-19.md) are fixed and passed visual + telemetry verification with zero `CE-108255-1` crashes.

## Summary

| Fix | Pass | Visual verdict | Live verification |
| --- | --- | --- | --- |
| `despawn_vehicle` | R5 v2 | PASS | Seated refusal returned `why.despawn=0x20007`. On foot at 7.28 m facing the white car (within 9 deg), `POST /trigger` returned HTTP 200, `cmd.ok=1`, `why.despawn=0x60000`, `last_veh=0x0`, and `vehs` dropped from 2 to 1. The car disappeared between `+0.4s` and `+0.9s` with no crash or error dialog. |
| `clear_wanted` | R5 pass 1 | PASS | `wanted=2` lit two stars and two red icons in sheet 02. `clear_wanted` cleared both stars and red icons by `+1.6s` in sheet 03, and sheet 06 confirmed the minimap returned with zero red star residue. |
| `spawn_bodyguard` + `despawn_bodyguards` | R5 v4 | PASS | Level-camera daylight capture at Kensinger Tower showed a white-shirted NPC appear ahead of the player at `+1.5s` (`guards` `0 -> 1 -> 2`). On `despawn_bodyguards`, the NPC disappeared between `+0.5s` and `+1.1s` (`guards` `2 -> 0`). |
| `vortex` | R5 v2 | PASS | Ran the full 8.0 s at Kensinger Tower (`mot=2..3`, `lgt=8`). A silver car lifted off the street, orbited mid-air at `z=6.7..10.2 m` with visible violet glow, and landed cleanly (`z=3.4 m`) after the effect ended. |
| `meteor-traffic` | R5 v4 | PASS | Bright midday (`12:00` sunny) run at Kensinger Tower lasted the full 8.0 s (`mot=4`, `lgt=16`, `g=1`). Two cars bounced simultaneously at `z=10.6..11.2 m` amid visible daylight fireballs, black smoke, and debris; the player remained standing and both cars descended back to `z=2.5..2.7 m`. |
| `water` | R5 pass 1 | PASS | Dynamic flood height at Galina Opera House raised `water_height` from `0.000` to `4.043` (`cells_changed=2`, `center_quads_changed=1`), submerging the plaza up to the player's neck with swim prompts and reflections. Paving returned dry by `+11.7s` with byte-exact `peekva` restoration (`cells_diff=[]`, `quads_diff=[]`, `wh=0.000`). |

## Root Causes and Fixes

1. **`despawn_vehicle` and `GTA6_RVA_WAYPOINT_MGR` (`+0x400000` VA-as-RVA bug):**
   A full audit of `src/gta6_offsets.h` against the `01.002.001` reference found two entries stored as virtual addresses instead of RVAs: `GTA6_RVA_DELETE_VEHICLE` (`0x02CCA6B0` -> `0x028CA6B0`) and `GTA6_RVA_WAYPOINT_MGR` (`0x0B392958` -> `0x0AF92958`). Re-enabled guarded `STREAM_CMD_DESPAWN_VEH` refusing current vehicle (`bit 1`), `< 2.5 m` distance (`bit 2`), or unreadable/occupied seats (`bit 4`).
2. **`clear_wanted` (stuck red stars):**
   `GTA6_NAT_CLEAR_WANTED_FAST` (`0x06BBDF40`) only returns an incident ID and does not clear stars. Added `clear_wanted_full()` matching the reference sequence (`0x06B940C0`, `0x06BC1E60`, `0x06BBAD60`, `clear_incident_id`, safe incident-pool walk at `0x0CD74880`, `0x06BC01A0`, and `0x06BB9F60(0)`). Wired into `STREAM_CMD_SET_WANTED` (`stars=0` and `never_wanted` init) and the periodic `never_wanted` tick.
3. **`spawn_bodyguard` and `despawn_bodyguards`:**
   Spawns previously passed zero variation arguments. Switched `STREAM_CMD_SPAWN_GUARD` to async ped variation loading (`GTA6_RVA_PED_VAR_LOOKUP` + `GTA6_RVA_PED_VAR_REQUEST`, 5 s deadline) completed by `finish_pending_guard()`. For removal, `GTA6_NAT_DELETE_PED` zeroes the passed `local_guid` even when leaving the ped standing; `delete_temp_ped()` now re-checks the unmodified original `guid` and guards `GTA6_RVA_ENTITY_DELETE_RAW` with `GTA6_RVA_PED_COMPONENT` (`0x000226D0`).
4. **`vortex` and `meteor-traffic` (early drop, weak motion, daylight visibility):**
   `src/stream_traffic.c` widened captured tolerances (`max_r=45 m`, `max_dz=25 m`, `speed <= 55`) while keeping all safety exclusions (player/last/protected/occupied cars, `>= 6 m` player ring, initial grounded cap `speed <= 25 m/s`). Added a hovering 5 m orbit for `vortex` and bounce-in-range impulses for `meteor-traffic`. In `src/game_cave.c`, daylight meteor bursts now fire every 12 ticks using `type=5` and `damage=0x3f800000` (`1.0f`) mid-air `14..22 m` ahead of the player (`z + 3..7 m`) via `scene_fx_kind` (IPC version 6).
5. **`water` (dry streets above 2 m and missing inland water quads):**
   `src/stream_scene.c` dynamically targets `p.z + 1.25 m` when standing on low coastal ground up to `base + 25 m` while restoring to exact baseline. Added a local `5x5` reversible `water_mgr` quad patcher in `src/ps5_stream_world.c` (confirmed live on PS5: `water_mgr = *(u64*)(eboot + 0x0C14EF98)`, `60x68` grid at `+0x138`, X=row, Y=col, stride `0x0C`, quad stride `0x28`) that expands sea-level quads (skipping highland cells `z > 3.1 m`), borrows spare sea-level quads into empty cells, and restores every modified cell and quad in reverse order before clearing water height (and on shutdown/detach).

## Still Unverified

- Ally minimap blip appearance and removal during `spawn_bodyguard` / `despawn_bodyguards` (minimap stayed hidden during those captures).
- Exact visual touchdown frame of the two `meteor-traffic` cars (sheet 02 `after` captures descent; `/debug` confirmed both landed at `z=2.5..2.7 m`).
- `tp_waypoint` using the fixed `GTA6_RVA_WAYPOINT_MGR` offset (no waypoint set during this pass).
- Non-Group-1 follow-ups from Beta 0.13 (`rainbow_car` 45-tick pacing, `vehicle_wrap`, `raining_animals` retest with the fixed `delete_temp_ped`).

## Build and Verification

- `make -B CC=clang CFLAGS='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer' LDFLAGS='-fsanitize=address,undefined' test`: all 14 C suites and Python suites passed cleanly.
- `tests/check_r3_reference.py`: passed including 10 new Beta 0.14 `R5_SITES` (`GTA6_RVA_DELETE_VEHICLE`, `GTA6_RVA_WAYPOINT_MGR`, and 8 `clear_wanted`/incident sites).
- Clean release build (`make clean all inspect`, `VERSION=0.14`, `DEBUG_HTTP=0`): all GCC tests passed, `0 RIP reads, 0 relocs`, license/notices sections verified.
- Deployed clean `0.14` release ELF to PS5; `GET /status` reported `"version":"0.14"` and `GET /debug` returned HTTP 404.
