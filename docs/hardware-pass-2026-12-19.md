# First PS5 hardware pass (2026-12-19)

Beta 0.10 to 0.12 were built and audited offline. This is the first run on a console: PPSA38500 01.002.001, firmware 12.00, offline story mode. It started on the `beta-0.12-phone` build and continued on `beta/r4-hardware-fixes` (0.13) as fixes landed.

## How the pass was run

* The ELF went to the payload loader on port 9021. A clean `PUT /shutdown` followed by a new ELF re-attaches to the running game in about ten seconds, so builds were swapped without restarting the game.
* Every action was sent through `POST /trigger` from a desktop on the same LAN.
* The screen came from PS5 Remote Play (chiaki-ng, off screen), saved at three frames a second. Each action got a six-frame contact sheet (before, during, after) that a second model reviewed.
* A debug build (`make DEBUG_HTTP=1`) adds `GET /debug`. It reports what the script hook last saw and a reason code for each guarded path that refused a request. It is compiled out of release builds.

HTTP acceptance proved very little. On 0.12 the receiver accepted 77 of 84 requests and the game never crashed, yet most of the newer effects did nothing on screen.

## Root causes found and fixed in 0.13

### The mod was addressing the wrong character

`PLAYER_PED_ID` (`0x06C7C390`) does not always return the character on screen. The game keeps both story protagonists alive and parks the inactive one out of sight. With this save the native returned the pool neighbour of the real player: story model A, 200 m overhead, while `LOCAL_PLAYER_PED` pointed at the model B character the user was controlling. Their GUIDs share the first word and differ in the second.

Everything that compared an owner GUID with the player pointer then failed: prop spawning, landmark teleports and saved slots, dog and animal swaps, possess, restore, and random outfit. The on-foot, in-water and current-vehicle probes also described the hidden character.

The GUID now comes from `LOCAL_PLAYER_PED` through `GET_ENTITY_GUID`, and is discarded unless it resolves back to the same pointer. `GET /debug` reports `why.tick` bit `0x200` whenever the native and the pointer disagree.

Confirmed on the console after the fix: dog swap ran and restored, a landmark teleport moved the player, random outfit changed clothes.

### Props asked a ped and vehicle question

The prop path called `0x06CD2250` to validate the model. The reference only calls it on its ped and vehicle paths (for example `0x3A127`). Its object path at `0x650A6` checks the image with `0x06CD1C90` and then requests the model. On hardware `0x06CD2250` is false for every prop, so all nine failed with "Prop unavailable". The prop path now follows the reference object path. A cone spawned on the next try.

### Hurricane could never start

The scene only starts when the game's current and next weather are equal, and it recognises the storm by comparing table hashes with the hurricane hash. The table at `0x0D796A38` has 168 entries on this build. Their keys are not weather types, `cur` and `next` differ in settled weather, and they ignore `SET_WEATHER` unless the weather is pinned. Pinned, both settle on one entry (index 45 for the hurricane request).

The PS5 world adapter now reports weather from the pin the script hook holds, and restoring releases the pin (`STREAM_CMD_SET_WEATHER` with no hash calls `CLEAR_WEATHER`). On the console the scene went `starting`, `running` for the requested 12 s, `restoring`, `idle`, and the pin was released.

### Paint, neon and stance

The 16-entry paint palette held eight category keys (the first was the paint category itself) and eight items from three other categories, so the paint native refused every one. It now holds 16 items read from the live item index in the paint category `0xFDB508CB`. At night `random_color` turned the car from blue to dark green to gunmetal grey on three requests.

`neon_underglow` and `rainbow_neon` were never broken. They are invisible in daylight and clear at night (cyan, then magenta, violet and cyan). `vehicle_stance` tucks the wheels into the arches and restores.

### The space drop killed the player

`space_drop` free-falls correctly from 4 km. The landing showed "wasted" three times, because:

* the No Fall flag does not survive a terminal-velocity impact,
* the landing logic was armed by `IS_ENT_IN_AIR`, which stays false through a skydive free fall, so it never armed, and
* setting the ped god flag from the script thread during the drop crashed the game (CE-108255-1), so that route was removed again.

The drop is now tracked by height. 50 m above the start height the script hook zeroes the player's velocity and puts him back where the drop started, then keeps No Fall for three more seconds. On the console he landed on his feet at the start point with no death screen.

The same rescue covers two more cases found afterwards. `skydive` died on landing in the same way and now arms the same soft landing. Straight after a landmark teleport the game can leave the player frozen at the top of either drop. A drop that has not fallen 100 m after eight seconds brings him home, and the hook wakes his physics so he settles onto the ground. Without that he stayed frozen a metre above the plaza, unable to walk.

### Props and landmarks refused real floors

After the GUID fix one prop in nine spawned and three landmarks in eight were refused.

* The ground trace names an entity for building floors and for the mod's own props. Every entity was treated as a moving surface. Now only vehicles and peds are.
* Every prop targeted the same point 4 m ahead, so the second stood on the first. Props now fan out: centre, right, left, further right, further left, then the next row back.
* The floor check asked once. It now asks until the streaming deadline, as the landmark path already did.
* The courthouse, Limit Tower and prison entry points sit on an upper floor or a metre or two off the collision the game has loaded (101.9 m over a 10.1 m street, 113.8 m over 91.8 m, 30.1 m under 32.1 m). A landmark may now land on the solid floor the probe finds under the point, or up to 3 m above it. Saved slots keep the strict check.

On the console all nine props were created in one plaza and all eight landmarks were reached. A long jump (4.5 km to the prison) sometimes ran out of time waiting for the game to stream collision, so the wait is 20 s where it was 5. While a landing is pending the teleport slot answers 409.

## Three crashes

All three closed the game with CE-108255-1. The mod's daemon survives a crash, goes back to standby and attaches again when the game is reopened.

1. **`despawn_vehicle`**, on a seaplane the character had climbed out of five seconds earlier and was still standing on.
2. **A ped god flag experiment.** Setting flag `0x21C` from the script thread during the space drop. It was written during this pass and taken back out.
3. **`despawn_vehicle` again**, on a car the character had left and walked 16.6 m away from. A distance guard added after the first crash did not help, so proximity is not the cause.

The delete call (`0x02CCA6B0` on the player's last vehicle, skipped when it is the current vehicle) matches the reference. Before the GUID fix the last-vehicle lookup described the hidden character, so the action had never deleted anything on hardware.

**`despawn_vehicle` is switched off in 0.13.** The receiver answers 409 and the script hook no longer calls the delete. It stays in the action catalog so the action count and GiftBridge discovery do not change. The phone's own despawn row goes through the same function and is off too. `why.despawn` in `GET /debug` still reports when it would have run.

## Behaviour that is correct but surprising

* `forcefield`, `black_hole`, `no_gravity_nearby`, `launch_traffic` and `vortex` skip protected vehicles. The pickup beside the player in the first test spot was flagged protected, so nothing moved. On an eligible car the debug scan showed forcefield pushing it at 14 m/s.
* `water` changes the global sea level by a few metres. At the first test spot, 66 m up, nothing can flood.
* `wanted` works. The stars were hidden with the rest of the HUD while the game's idle camera was active.
* `spawn_garage_car`, `load_prop_build` and `tp_saved_slot` refuse an empty slot.
* `despawn_vehicle` targets the last vehicle the player used, not the last one spawned.
* `kill_engine` sets engine health to zero. The game shows flames, smoke and "Engine destroyed" for the duration, and the hood damage stays until a repair.

## Confirmed on screen after the fixes

Reviewed from contact sheets on 0.13:

* **HUD and screen:** toast and all three alert styles, night vision, orbit camera, top-down camera, both colour grades.
* **Player:** invisibility, random outfit, two wanted stars, suicide, control passing to a spawned cat and back.
* **Vehicle:** spawn, boost, hop, car trick, repaint, neon underglow and rainbow neon at night, lowered stance, kill engine, burst tyres, repair.
* **World:** hurricane (dark sky, rain, wet ground), two dogs raining down, a mail van pulled in by `black_hole` and lifted by `no_gravity_nearby`.
* **Creator modules:** nine props in one plaza, clear props, all eight landmark teleports, skydive and the 4 km drop with a safe landing.

`vehicle_boost` and `vehicle_jump` did nothing on 0.12 because the vehicle lookup described the hidden character. On 0.13 the parked car surged to the kerb and cleared the motel roofline.

## GiftBridge Studio 0.12 against the console

Studio ran on the desktop with a live webhook target at `http://<console>:9137/trigger`.

* Discovery returned all 84 actions. The health check reported 9137 online and the two optional add-on ports unavailable, which is correct.
* All 24 starter pack rules were saved and fired through the real engine. 23 were delivered in 4 to 20 ms. `!slot1` got HTTP 409 because teleport slot 1 is empty, and Studio reported it as failed.
* The receiver ends timed powers on its own deadline, so a Studio that closes mid-effect does not leave them running. Weather is the exception (see below).

## Still open

* **Paint cycling.** `rainbow_car` changed the colour once and then sat there. The cycle now waits 45 ticks between colours where it used to wait 12. Not retested yet.
* **Wraps.** The chrome and gold hashes are valid wrap items, but `vehicle_wrap` reported `applied=0` and nothing showed on the Akane at night.
* **`clear_wanted`** removes the "Crime reported" text, but the two stars turn red and stay. Seen in both passes.
* **`spawn_bodyguard`** reports one guard in the script hook's state, but nobody appeared beside the player in either pass.
* **`meteor-traffic`, `vortex` and `water`** all reported running and restoring, and nothing showed on a street with moving traffic, 3 m above sea level.
* **`dog` and `swap_animal`** complete: the camera moves to a spawned animal while the human body stays standing in the scene, then control returns. Whether that is the intended look needs a decision. The first cat spawned behind a door.
* **`raining_animals`** leaves its two dogs in the scene after the timer.
* **`black_hole` and `no_gravity_nearby`** left the van airborne and then overturned when they ended. That may be leftover momentum.
* **`ragdoll_now`** bends the character's knees without a fall.
* **`water`** was only tried well above sea level.
* **Hurricane** leaves rain and wet ground for at least 12 s after the pin is released, because the game blends back on its own schedule.
* **Weather pins.** A `weather` request with `durationMs` pins the weather and nothing unpins it unless the sender follows up with `"phase":"end"` or `clear`. GiftBridge Studio sends the end event. A direct caller that does not is left with permanent weather.
* **`despawn_vehicle`** is off until the crash is understood.
* **`tp_waypoint`** drops the player from a fixed height onto the waypoint and has no soft landing. It was not tested (no waypoint was set).
* **Landmark timing.** A far landmark can still miss the 20 s window. The request is refused cleanly and works on a second try.
* `forcefield`, `launch_traffic`, `everyone_flees`, `ghost_town`, `fireworks` and `possess_nearest` could not be judged from stills on the street either. Forcefield did push a car at 14 m/s in the debug scan.
* The spawner places a vehicle 10 m from the player. The game's enter prompt reaches about 7 to 9 m, so a spawned car usually needs a few steps first.

## Test rig notes

* The game's idle cinematic camera takes over after a few seconds without input and hides the HUD. The runner taps the right stick before each test.
* A walk toward a spawned car by position feedback alone works on open ground (it seated the character in 14 steps) and gets stuck against walls and railings. Indoors or on a walkway it still needs a model looking at the screen.
* Relaunch after a crash without vision: Cross on the error dialog, Cross on the already selected game tile, wait about 45 s for the save, Options, Circle, D-pad Down.
