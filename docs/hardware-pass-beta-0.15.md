# Beta 0.15 PS5 Hardware Pass (3D Donor Nametags, HUD Lifecycle Fix, and Polish)

Verified live on PS5 (`PPSA38500` `01.002.001`) on branch `beta/r6-polish-and-nametags` (tag `beta-0.15-phone`, Stream IPC version `7`) using off-screen Remote Play capture (`chiaki-ng`, 25 fps H.264 showcase clips + 5 fps contact sheets) and independent visual QA.

All 10 tested items completed with **9 PASS, 1 PARTIAL, 0 FAIL, 0 UNCLEAR**, and zero crashes across cold boot auto-attach, live payload reload, pause/map transitions, and gameplay triggers.

## Summary

| # | Feature | Pass | Visual verdict | Live evidence |
| --- | --- | --- | --- | --- |
| 01 | 3D floating donor nametags (car + guard) | R6 v2 (`review_r6_v2.md`) | PASS | Native 2x crop resolves embedded `$font30` size 58 text **Gabe** (gold accent bar) and **Tiago** (cyan accent bar) cleanly with zero tofu or clipping. Both tags stayed visible with the phone closed and tracked the SUV and guard (`Gabe` `sx 0.4892 -> 0.5917`, `Tiago` `sx 0.4763 -> 0.5441`, `dist 5.98 -> 4.84`). |
| 02 | Nametag cleanup on despawn | R6 v2 (`review_r6_v2.md`) | PASS | `despawn_vehicle` deleted the car using the newest validated vehicle-tag fallback (`why.despawn=0x60000`), clearing **Gabe** while leaving **Tiago** intact. `despawn_bodyguards` then cleared the guard and **Tiago** (`guards 1 -> 0`, `post_tags=[]`). |
| 03 | Phone menu parity + Streamer Mode | R6 v4 final (`review_r6_v4_final.md`) | PASS | Navigated Cheats (`0`) -> Settings (`19`) -> Stream Effects (`20`) -> toggled **3D Donor Tags** (`True -> False -> True`, green On / red Off / green On) -> Powers (`21`) -> Chaos & Teleport (`25`) -> **Spawn Bodyguard** (`nav_ok=true`, `phone_guard_ok=true`, `guards=1`, `direct_toggles=0`). Floating **Bodyguard** tag rendered cleanly on the narrowed `,824569,` HUD movie from `44.08s` to `48.72s`. |
| 04 | Raining dogs (`raining_animals`) | R6 v2 (`review_r6_v2.md`) | PASS | Dogs visibly dropped and stood on the plaza (`count=3`, `requested=1` at `1.5s`, `3.8s`, `6.5s`), then auto-cleared cleanly after the 9 s timer (`count=0`, `requested=0` at `10.2s`, `11.6s`). |
| 05 | Rainbow car (`rainbow_car`) | R6 v4 final (`review_r6_v4_final.md`) | PASS | Seated in **Banshee** (`47`, `on_foot=0`, `last_veh=0x1118a6f540`), body visibly cycled mint aqua (`136,193,171`) -> hot pink (`209,77,135`) -> lime green (`149,184,75`) -> hot pink (`201,74,128`) -> charcoal (`63,54,49`). |
| 06 | Vehicle wrap (`vehicle_wrap`) | R6 v4 final (`review_r6_v4_final.md`) | PARTIAL | Seated in fresh unpainted **Banshee** (`47`), all three commands returned HTTP 200, `why.paint=0x81000`, `applied=1`, and replaced saved hashes (`2019174730 -> 3370806902` / `0xC8EA6E76` chrome `-> 4162717170` / `0xF81E05F2` gold). Twin racing stripes turned gold/bronze then disappeared to plain white at `stock`. Opening frame already had cool silver-blue stripes, so initial transition into chrome remains unverified. Earlier Akane hatchback capture showed no visual wrap layer. |
| 07 | Daylight fireworks (`fireworks`) | R6 v2 (`review_r6_v2.md`) | PASS | Vivid overlapping aerial bursts, orange embers, radiating sparks, and dark smoke appeared above the treetops at midday (`12:00` sunny). Player remained upright (`in_gameplay=1`). |
| 08 | Weather auto-unpin (`weather`) | R6 v2 (`review_r6_v2.md`) | PASS | 6 s `thunderstorm` request shifted sunlit sky to overcast storm with lightning flash at `+6.1s`. Override automatically released after deadline (`pinned 1 -> 0`, `deadline 12388115047 -> 0` at `t=7.2s`). |
| 09 | Ragdoll / stumble (`ragdoll_now`) | R6 v4 final (`review_r6_v4_final.md`) | PASS | With `direct_toggles=0` and empty hands on clear pavement (`[-395.38, 985.77, 3.11]`), player pitched forward with arms out, recovered cleanly, and walked `1.27 m` (`[-394.78, 986.69, 3.11] -> [-393.54, 986.96, 3.11]`) with zero Wasted screens. |
| 10 | Waypoint teleport (`tp_waypoint`) | R6 v4 (`review_r6_v4.md`) | PASS | With pause closed (`pause_cleared=true`), player jumped `11.7 m` onto solid sunlit highway (`[-345.11, 584.47, 12.49]`), stayed upright at constant height through `5.5s`, and walked `1.39 m` (`[-344.20, 583.42, 12.49]`). |

## Key Fixes in Beta 0.15

1. **True 3D floating donor nametags (Scaleform HUD movie, IPC v7):**
   Projects world coordinates via the game camera's completed render slot (`GTA6_RVA_CAM_RENDER_SLOT`, `GTA6_RVA_CAM_VIEW_BUF`) directly onto the always-on gameplay HUD movie so donor tags stay visible even when the phone is closed. Run 1 caught missing glyph boxes (`Arial`, `embedFonts=0`); fixed in v2 by switching to embedded `$font30` size 58 (`embedFonts=1`, 109/152 html bytes) with dark translucent rounded pills (`h=88`, alpha `0.85`) and gold (`0xffe866`, vehicles) / cyan (`0x38bdf8`, bodyguards) accent bars. Added **Settings > Stream Effects > 3D Donor Tags** and the `floating_nametags` HTTP action.
2. **Scaleform `GFx::Value` lifecycle and reload safety (v3 crash fix):**
   Cold-boot testing with v2 in standby triggered `CE-108255-1` during loading screens. Root cause: `ps5_hud_candidate()` previously matched 13+ generic movies (including loading screens) and `hud_probe()` overwrote and bitwise-copied managed `CaveUiVal` nodes (`reserved0`/`reserved1` intrusive list links), corrupting the movie's object interface list on unload; `ps5_injector_init_ui_block()` also zeroed live `hud_vals[]` on payload reload.
   Fixed in v3:
   - Narrowed `ps5_hud_candidate()` strictly to `,824569,` and `hud_modular` (excluding `,1379793,`).
   - Deferred publishing non-empty `HudCandidates` and binding until `in_gameplay != 0`.
   - Removed `hud_probe()`, `hud_number()`, `probe[]`, `probe_after[]`, and managed-value copies; moved primitive UI args onto stack locals (`ui_set_val` 88 B, `ui_inv_nums` 360 B).
   - Changed `hide_all` to clear graphics and set `visible=0` on all eight tag fields without removing children or zeroing `hud_vals[]`.
   - Updated `ps5_injector_init_ui_block()` to preserve live `hud_vals[]`, `hud_target_obj`, `hud_movie`, `hud_root_ok`, `hud_gen`, and `hud_last_frame` across reloads when the exact HUD movie remains live.
   - **Live verification:** Cold-boot auto-attach with v3 in standby kept `hud_candidates=0` during polls 1-7 and bound cleanly on poll 8 (`hud_obj=0x10170acd80`, `hud_root_ok=1`, `hud_candidates=4`, `hud_gen=1`, zero crash). Live `reload.py` in free roam preserved the exact same `hud_obj=0x10170acd80` and `hud_gen=1` (`hud_renders 289 -> 1224`, `direct_toggles=0`, zero crash).
3. **Polish fixes:**
   - `despawn_vehicle` falls back to the newest validated `GTA6_HANDLE_TYPE_VEHICLE` slot in `st->tags[]` when `last_veh_ptr` is `0`, clearing the deleted vehicle's tag.
   - `ragdoll_now` restored non-lethal `0.02f` (`0x3ca3d70a`) damage paired with a `5 m/s` forward and `2 m/s` upward stumble (fixing Run 1's lethal `0.15f` death).
   - `fireworks` tuned placement bounds (`14..24 m` ahead, `-6..+6 m` lateral, `6..13 m` high, 8-tick cadence, `>= 12 m` exclusion) for clear daylight visibility.
   - `weather` adds `weather_deadline_us` automatic release via `weather_tick()`.
   - `vehicle_wrap` adds `DBG_PAINT` diagnostics (`0x81000` dispatched, `0x80800` already fitted, item validation error bits).

## Known Caveats and Unverified Items

- **`vehicle_wrap` visual coverage:** Confirmed visible gold stripe tint and stock stripe removal on Banshee (`47`), with hash replacement confirmed in `saved`. Initial chrome transition on the Banshee's silver-blue stock stripes remains unverified, and Akane (`1`) showed no visible wrap layer during Run 4.
- **`rainbow_car` tick-rate pacing:** `ttl_frames()` calculates TTL at 60 Hz, while `ScriptTick` ran at roughly 333 Hz during live PS5 capture (`1,666` ticks in 5.0 s). A `durationMs=25000` trigger ended after roughly 4.9 s of real wall-clock time. Wall-clock deadline timing can replace tick counting in a future beta.
- **`ragdoll_now` pose:** Produces a non-lethal forward stumble and crouched recovery rather than a full prone faceplant.
- **`tp_waypoint` marker telemetry:** The Run 4 test jumped cleanly to the stored destination (`11.7 m`, solid floor), while `wp_active` read `0` at trigger time; matching a freshly placed map pin to `wp_active == 1` in telemetry remains unverified.
- **Phone bodyguard visual alignment:** In `03_phone_menu_streamer_parity`, the floating **Bodyguard** tag rendered cleanly (`dist=17.66`), while the NPC model behind the divider/player silhouette was obscured. Full unoccluded tracking was separately verified in clip `01` (`Tiago`) and clip `02`.

## Build and Verification (`DEBUG_HTTP=0` Release)

- `make clean test` (GCC): **PASS** (`test_phone_menu` 251 vehicles / 61 cheats / 7 color filters + Off, `test_addons`, `test_player_stats` 480, `test_http` 235, `test_stream` 194, `test_ps5_stream_world` 1,335, `test_cave_powers` 1,059, `garage` 10 slots, `test_cave_sandbox` 1,428, `test_prop_builds`, `test_teleports`, `test_cave_r3` 793, `test_cave_r6` 1,931, `test_creator` 217, plus Python suites).
- `make clean test CC=clang SANITIZE=1` (ASan + UBSan): **PASS**.
- `python3 tests/check_r3_reference.py`: **PASS** (`773,351` text bytes matched; Beta 0.15 camera RVAs, HUD minimap path/stage, ragdoll impulses, and wrap category verified).
- `make clean all inspect` (`VERSION="0.15"`, `DEBUG_HTTP=0`): **PASS** (`boot_cave.bin` = `144` B, `game_cave.bin` = `50,290` B / `0xC472` with `11,150` B headroom below `0xF000`, `0 RIP reads`, `0 relocs`, `gta6-phone-menu.elf` = `1,005,664` B, `.license` / `.gpl3` / `.notices` verified).
