# Stream Effects

**Live status:** All five timed effects (`hurricane`, `meteor-traffic`, `vortex`, `water`, `dog`), `plane`, and `clear` are wired into the PS5 console build via the built-in XO-safe script-thread hook (`ScriptTickHook`) and [ps5_stream_world.c](../src/ps5_stream_world.c). Do not use the old ScriptHook plugin with this branch. Beta 0.14 verified all six Group 1 fixes (`despawn_vehicle`, `clear_wanted`, `spawn_bodyguard` + `despawn_bodyguards`, `vortex`, `meteor-traffic`, and `water`) live on PS5; see [hardware-pass-beta-0.14.md](hardware-pass-beta-0.14.md). Beta 0.15 adds true 3D floating donor nametags on the gameplay HUD movie (`,824569,`), reload-safe Scaleform `GFx::Value` handle lifecycle, timed weather auto-unpin, tagged-vehicle despawn fallback, non-lethal ragdoll stumble, and daylight fireworks framing; see [hardware-pass-beta-0.15.md](hardware-pass-beta-0.15.md). Beta 0.16 uses stream IPC version 8 and passed live PS5 hardware verification for the customizable Scaleform HUD donor overlay, reload preservation, wall-clock `script_us` deadlines, phone menu toggle, `random_clothes`, and `wp_map_active` telemetry; see [hardware-pass-beta-0.16.md](hardware-pass-beta-0.16.md).

If another patch already owns the script-thread call site (`0x06C7C1FB`), Phone Menu leaves it untouched and automatically falls back to RW-only Flood (`water`) plus `plane` and `clear`.

The menu owns timing, cancellation, and recovery. There is no separate script runtime, second listener, or network polling for effects. Free cam and gravity use the existing local controller snapshot. The desktop still talks to the phone over the same HTTP interface. This feature is private and experimental.

## Phone and desktop

1. Open **Cheats > Settings > Stream Effects**. The **Streamer Mode** row shows the pairing PIN or **Off**. **3D Donor Tags** and **In-Game Overlay** control names and messages independently. **All Clear** shows the live count of timed effects and works with Streamer Mode off. On a plane-only build the next row is **Spawn Dodo**.
2. For GiftBridge on a trusted LAN, enable **Streamer Mode** and pair using the six digits on the phone. Send the PIN in the `X-GiftBridge-Pin` header on port 9137. Missing or invalid credentials return HTTP 401 while paired. Switching off invalidates the PIN and ends a remotely started scene. Local effects can continue. Switching on again generates a new PIN.
3. A timed action can show **Wait** during preparation and **Undo** while the game restores the scene. Press **All Clear** to cancel all timed stream effects together. Disconnecting the desktop client alone leaves the timers running.

`GET /status` is public. Keep the listener on a trusted private network. Only use the debug ELF for controlled tests because the existing debug snapshot includes the pairing PIN.

## Flight and Physique

In v0.5, enable Streamer Mode on the phone. Pair your client, then send JSON to `POST /trigger` on the phone's port. `GET /trigger/actions` lists the available commands. These commands change settings immediately and have no countdown.

| Action | Example input |
| --- | --- |
| `flying_cars`, `flight_cruise`, `flight_soft_landing`, `flight_npc_float` | `{"action":"flying_cars","params":{"enabled":true}}` |
| `flight_preset` | `{"action":"flight_preset","value":"2"}` |
| `flight_tuning` | `{"action":"flight_tuning","value":"lift=1.25"}` |
| `physique_fat`, `physique_muscle` | `{"action":"physique_muscle","value":"athletic"}` |
| `physique_body` | `{"action":"physique_body","value":"belly_fat=1.25"}` |
| `physique_preset` | `{"action":"physique_preset","value":"buff"}` |
| `physique_reset` | `{"action":"physique_reset"}` |

Set `enabled` to false to turn off a switch. Pick preset 0 for default flight tuning. Use `physique_reset` to undo body changes, then change outfits to refresh the character. See the [phone controls](../README.md#built-in-features-and-optional-patches) for takeoff and landing.

## Beta 0.23 deck controls

`GET /status` keeps the legacy `stream` object and adds `active_effects` at the top level. Each entry uses catalog labels and whole milliseconds. For example, a moon gravity trigger with 12 seconds left produces this field.

```json
{"active_effects":[{"id":"moon_gravity","label":"Moon gravity","labelPt":"Gravidade lunar","remaining_ms":12000,"total_ms":15000}]}
```

An empty array means idle only when `active_effects_stale` is absent or false. When the game snapshot is unavailable, changes during all four read attempts or has a clear pending, the response includes `"active_effects_stale":true`. Keep the last known script timers until a fresh response arrives. A host scene may still appear in a stale list.

A preparing scene shows its full requested duration until it starts. An extension increases the total. Restoring scenes, one-shot impulses, loading timeouts and permanent switches have no countdown. The public list omits sender text and credentials.

Send `{"action":"clear_all"}` to `POST /trigger` to stop scenes, timed powers and pending chaos. **All Clear** on the phone, **Emergency Stop** in Powers and the legacy `clear` trigger share the same recovery path. A 200 response confirms acceptance. Recovery can take additional game ticks, especially for avatar changes and floods. The PIN stays valid.

- **All Clear turns off** Never Wanted, No Ragdoll, Rainbow Car and Freeze Time in **Powers**, even if you switched them on permanently. It cancels Super Jump, queued impulses and timers, releases weather overrides, and removes temporary guards, donor names and tracked props.
- **All Clear preserves** God Mode, No Fall Damage, Vehicle God Mode and Pause Time in Instant Cheats. It also keeps your donor tag and overlay preferences. Cars already spawned remain in the world. Completed impulses, paint changes and clock changes aren't rewound.

These actions are available under **Settings > Powers (Beta) > Chaos & Teleport**. Pass strength and radius inside `params`. Omitted or zero values select the defaults. Strength defaults to 1 and is limited to 0.25 through 3. Radius defaults to 26 metres and is limited to 10 through 30 whole metres.

| Action | Parameters | Behavior |
| --- | --- | --- |
| `shockwave` | `strength`, `radius` | Push up to six empty vehicles and six eligible pedestrians outward once. |
| `npc_ragdoll_wave` | `radius` | Ask up to six nearby pedestrians on foot to collapse in place. Skip anyone already ragdolled. |
| `vehicle_spinout` | `strength` | Add sideways motion and yaw to the current vehicle. On foot it leaves the last vehicle alone. |
| `moon_gravity` | No `params` keys | Lift the player on foot and nearby empty cars, then slow their descent. Top-level `durationMs` defaults to 15000 and caps at 60000. Expiry and panic stop the velocity updates. |
| `vehicle_catapult` | `height` | Launch the current vehicle once, preserving horizontal momentum. Height defaults to 55 m and is limited to 10 to 100 m. On foot the request is unavailable. |
| `traffic_turbo` | `speed` | Accelerate nearby traffic along each vehicle's forward axis for 12 seconds. Speed defaults to 40 m/s and is limited to 15 to 60 m/s. |
| `crowd_frenzy` | None | Make pedestrians flee and send nearby vehicles swerving outward for 12 seconds. There is no verified horn call. |
| `storm_burst` | None | Override weather with a thunderstorm for 15 seconds. Lightning bursts and lateral vehicle impulses simulate gusts. |

Use Left and Right to set height and speed on the phone. `traffic_turbo`, `crowd_frenzy`, `storm_burst` and `moon_gravity` accept up to 60,000 ms in the top-level `durationMs` field. Larger values clamp to the action's limit. Use `"phase":"end"` to end one timer early. One-shot end notifications never launch a second impulse. Timers use elapsed script time and appear separately in `active_effects`.

The waves skip the player, story characters, donor guards, protected entities and people in vehicles. Road effects select up to six grounded vehicles between 3 and 30 m away. They allow a lone ambient driver and skip passengers, protected vehicles and the player's current and last vehicles. Wave and gravity effects retain the empty-seat requirement and take priority over road effects. Stopping an effect stops further impulses.

A burst saves the original natural weather indices and blend once, even if the timer is extended. Expiry, an early end and All Clear release the override and restore that blend immediately if the table is still valid. With a previous script preset, expiry restores only the time it has left. All Clear releases both pins. A newer explicit weather request supersedes the burst.

`despawn_vehicle` targets the latest resolved menu spawn even without a donor tag. It rechecks the full handle, the player's vehicle and all seats. A player standing beside an empty tracked car can remove it. A lingering player seat record gets up to 500 ms to clear. If this session has no menu spawn, the last-vehicle and validated tag fallback still applies.

### v0.5.1 pedestrian falls

The wave sends each eligible pedestrian one NaturalMotion RELAX task with a 1.5 to 2.2 second duration window. It leaves coordinates, velocity, ragdoll permissions and player controls alone. There is no explosion or fallback if the game declines a task. The debug counter `wave_far_hits` counts attempts at least 4 m away, so a counter increase alone does not confirm a fall.

On PS5 `PPSA38500` update `01.002.001`, `SET_PED_TO_RAGDOLL` at `0x06C51B20` takes two GUID words and a pointer to a descriptor. The RELAX branch reads the 32-bit mode `0x4349E22B` and two 32-bit durations in milliseconds. It passes the minimum and maximum by value to the task factory at `0x027C2190`.

`SET_PED_CAN_RAGDOLL` at `0x06C3ED40` only changes permission when enabling ragdoll. It looks up the component from the ped handle at `+0x9C` and changes the low nibble at component offset `+0x4AC` from 0 to 2. The query at `0x06C374D0` checks that field for state 6. Older code calls the query `IS_ENT_IN_AIR`, which explains why it can return false during a skydive.

In the offline lobby test, two standing pedestrians 3.94 and 4.37 m away fell to the floor without rising first. All four tracked pedestrians entered state 6 and fell 0.79 to 0.87 m. Across 196 samples over 6.51 seconds, the player stayed upright with zero wanted stars and 0.00 m displacement. Some other attempts did not enter state 6.

### v0.5 hardware follow-up

The game can reconstruct a parked, previously driven spawn more than once. After each confirmed retirement, the watch keeps its original 45-second deadline. It checks for a new protected vehicle of the same model within 2 m of the parked spot. To account for rolling on slopes, it also checks up to 3 m away when the heading matches and the car is within 0.5 m of the original line of travel and 1 m of the original elevation. It checks all seats before each attempt. A new menu spawn, reoccupation, All Clear or expiry stops automatic removal.

### Beta 0.23.1 gameplay fixes

An HTTP 200 accepts the despawn command. The game-side vehicle delete returns no result, so the script now checks the pool before reporting success or forgetting the handle. A driven menu spawn that survives for 500 ms gets one generic entity cleanup attempt after another identity and occupancy check. An unconfirmed delete leaves the car available for retry. After a confirmed removal the script checks for a late return for 45 seconds without blocking other commands. Version 0.23.1 required the same pointer, full handle and GUID. Version 0.5 also handles new generations as described above. Reentry blocks automatic cleanup. All Clear cancels pending checks. No mission flags are changed.

The debug build reports `despawn_check` and a handle for each scanned vehicle. Compare them when retesting a parked car. Coordinates alone cannot distinguish a returning car from a replacement.

| `why.despawn` | Meaning |
| --- | --- |
| `0x60000` | Vehicle delete submitted. In 0.23 this was also reported as success. |
| `0xe0000` | The original generation left the pool. |
| `0x160000` / `0x1e0000` | Generic cleanup submitted / confirmed. |
| `0x200000` | The same car returned and occupancy checks blocked cleanup. |
| `0x300000` / `0x380000` | Late cleanup submitted / confirmed. |
| `0x60008` / `0x160008` / `0x300008` | Retirement could not be confirmed in time. |

The clean GCC and Clang ASan/UBSan runs each passed 14 C suites, four catalog tests and ten receiver tests. Both offline reference checks matched 773,351 bytes. All 139 stream fields kept their v8 offsets and widths in 10,336 bytes. Both ELFs embed the same 58,771-byte game code with 2,669 bytes free. The game and boot code have zero RIP-relative reads and zero relocations. The release ELF has no `debug_pin` field. These are host and build results. The 0.23.1 PS5 retest is still pending.

### Beta 0.23 verification

The host tests cover an unstable snapshot, oversized durations, two nearby pedestrians, a just-vacated seat, duplicate vehicle deletion, stacked road effects and weather restoration. The full discovery response contains 96 actions in 8,530 bytes. A test with 45 timers and a 2,060-byte prefix uses 7,066 of the 32,256 available bytes. With the same inputs as Beta 0.22, all 23 status fields other than the version match, including all 42 earlier timers.

The clean GCC and Clang ASan/UBSan runs each passed 14 C suites, four catalog tests and ten loopback tests. Both offline reference checks passed. All 139 original stream fields, including padding, retain their v8 offsets and widths in the 10,336-byte block. The release and debug builds produced the same 56,697-byte game code blob with 4,743 bytes free. Both code blobs had zero RIP-relative reads and zero relocations. The release ELF contained no debug PIN field.

### Beta 0.22 verification

The GCC and Clang ASan/UBSan runs passed 14 C suites, four Python catalog tests and nine loopback receiver tests. Both offline reference checks passed. Host tests exercise the phone list, paired discovery, dispatch, stacking, expiry, panic during a pending request, and cancellation of a drop. The full discovery response contained 92 actions in 8,157 bytes. A synthetic load with 42 timers and a 2,060-byte prefix used 6,722 of 32,256 bytes. A separate comparison with Beta 0.21 kept all 23 existing top-level status fields intact for identical inputs.

Both builds produced the same 54,977-byte game code blob with 6,463 bytes below the 61,440-byte limit. Both code blobs had zero RIP-relative data reads and zero relocations. The release ELF contained no debug PIN field. The host checks preserved all existing non-padding field offsets in the three shared structs.

### PS5 retest for Beta 0.23.1

Repeat the storefront and worker tests at close range. Check for visible falls and an unaffected player. Try an untouched Furia, a seated refusal and a Furia the player just exited. Compare the vehicle handles and watch the parking spot for at least 45 seconds. Check the sky before a burst and on expiry, early end and All Clear, both with natural weather and a timed preset.

## Action contract

| ID | English | Português | Local behavior |
| --- | --- | --- | --- |
| `hurricane` | Hurricane | Furacão | Wait for stable weather, remember it, verify a storm, then restore after 15 seconds. |
| `meteor-traffic` | Meteors + traffic | Meteoros e trânsito | Daylight mid-air bursts (`type=5`, `damage=1.0f`) every 12 ticks, falling light trails, and up to six bouncing cars for 8 seconds. |
| `vortex` | Black hole | Buraco negro | An illuminated center ahead of the player and up to six cars hovering in a 5 m orbit for 8 seconds. |
| `plane` | Spawn Dodo | Criar avião Dodo | Request a plane once. The queue owns placement. |
| `water` | Flood | Inundar | Dynamic coastal flood height (`p.z + 1.25 m` up to `base + 25 m`) with a reversible local `5x5` `water_mgr` quad patch, restored byte-for-byte after 10 seconds. |
| `dog` | Turn into a dog | Vira cachorro | Prepare both appearances, verify a swap, then restore after 12 seconds. |
| `clear` | Clear effect | Encerrar efeito | Stop active powers, clear tracked props and request early scene recovery. Spawned vehicles remain. |

- `GET /actions` lists supported IDs and their `label` and `labelPt` values. The list stays stable during the cooldown. The phone and desktop use the same capability checks.
- `POST /actions/<id>` accepts an empty JSON object. A successful reply confirms acceptance. The phone returns HTTP 409 if the action is unavailable, already active, still recovering or cooling down. One timed action can run at once. Starts are separated by at least one second. Planes have a separate 30 second cooldown. Clear can interrupt a pending start.
- `POST /trigger` speaks the GiftBridge Studio JSON envelope (`action`, `value`, `sender`, `giftName`, `durationMs`, `params`, `phase`, `overlay`) while **Streamer Mode** is on. In addition to the six timed/plane actions (supporting custom `durationMs` and live duration boost on duplicate starts), it handles `floating_nametags` (`params.enabled`), `vehicle` (`1..251`, tagging the spawned car when `overlay.floatingNames` is true), `random_color` (verified car paint rotation), `rainbow_car` (immediate paint, then one color every 0.9 seconds), `vehicle_boost`/`nitro`, `vehicle_jump`, `despawn_vehicle` (tracks the newest menu spawn independently of donor tags), `super_jump` (configurable `params.height` + `params.instant` with auto `NO_FALL`), `no_ragdoll`, `ragdoll_now` (non-lethal `0.02f` damage with forward stumble impulse), `heal`, `wanted` (`0..5` stars), `clear_wanted`, `never_wanted`, `weather` (10 verified presets including `sunny`, with timed `weather_deadline_us` auto-unpin via `durationMs`), `time` (`hour`/`minute`/`freeze`), `fireworks` (daylight bursts `14..24 m` ahead), `launch_traffic`, `skydive`, `tp_waypoint`, `spawn_bodyguard` (bounded up to 4 clones with group follow, ally blip, and 3D floating donor tag when `overlay.floatingNames` is on), `despawn_bodyguards`, and `toast` (native in-game timed HUD banner).
- `GET /trigger/actions` publishes up to 96 actions with English and Portuguese labels and parameter hints for GiftBridge Beta discovery and third-party mod tools. All built-in powers are also accessible directly in-game under **Settings > Powers (Beta)** when the script hook is active.
- `GET /status` contains `stream.enabled`, `active`, `seconds`, `phase`, `supported` and `backend`. Phases are `idle`, `starting`, `running` and `restoring`. Only `running` reports the effect duration. During startup the seconds field bounds the wait. During recovery, seconds is zero and `unconfirmed` is true. The legacy `companion` and `seen` flags remain false. A zero support mask with `last_check=plane_only` is the expected console state.

## Donor messages and timing

Use **In-Game Overlay** or send `{"action":"hud_overlay","params":{"enabled":false}}` to hide and clear the current message. Both the overlay and **3D Donor Tags** start on. **Streamer Mode** still starts off. While the overlay is off, a standalone `shoutout` is refused and other actions still run without their optional messages.

Send a standalone message with `{"action":"shoutout","overlay":{"text":"Thanks, Ana!\nWelcome","fontSize":32,"position":"Top Right","duration":4}}`. To attach a message to an action, set `overlay.enabled` to true. The HUD shows up to two lines for 1 to 30 seconds. Choose Top, Center, Bottom or any of the four corners. Numeric `fontSize` takes priority over `size` (small, medium or large).

In Beta 0.17, Bottom Left messages leave 310 pixels below the banner at 1080p for the driving minimap and street name.

Super jump, never wanted, no ragdoll and rainbow car use elapsed script time. Super jump adds 2 to 60 seconds per activation, up to 120 seconds remaining. The other three powers accept 2 to 300 seconds. The debug build reports remaining milliseconds in `legacy`, with zero for off and -1 for permanent. The `wp_map_active` and `wp_map_x` / `wp_map_y` fields track the map marker separately from teleport progress.

## Beta 0.12 creator modules

**Props & Ramps**, **Teleports & Maps** and **Modules & Alerts** bring the Powers hub to thirteen pages plus **Emergency Stop**. See the [creator guide](creator-modules.md) for the eight actions, accepted keys, persistence, cleanup and deferred features. Both remote switches start off. The teleport switch also gates the previous skydive, waypoint and teleport gun triggers. The seven core actions are unchanged.

## Beta 0.11 Sandbox, Modder & Visuals Pack

Release 2 adds five pages and 20 actions under **Settings > Powers (Beta)**. That release had ten pages plus **Emergency Stop** with the script hook active. Without it Settings still has three rows. Press Left or Right to select an option, then X to run it. The phone works with **Streamer Mode** off. Enable that switch for HTTP. The seven core actions and the `GET /actions` schema stay unchanged.

For example, send `{"action":"swap_animal","params":{"animal":"cat"}}`, `{"action":"vehicle_stance","params":{"mode":"low"},"durationMs":8000}` or `{"action":"spawn_garage_car","params":{"slot":3}}` to `POST /trigger`. The timed actions on these five pages accept `durationMs` up to 120000 and `"phase":"end"`. A successful reply acknowledges the request. Missing models, a busy spawner, occupied seats or a changed player can still prevent application.

### Models & Peds

| Action | Default | Behavior |
| --- | --- | --- |
| `swap_animal` | 12 s | `animal` accepts `dog` (default), `cat`, `pig`, `chicken`, `alligator`, `flamingo`, `pelican` or `deer`. `bird` selects the pelican. |
| `possess_nearest` | 15 s | Borrow the nearest eligible human on foot within 15 m. Exclude the player, protagonists, guards, protected populations, dead peds and invalid components. Recheck the target before changing control. |
| `restore_protagonist` | Once | Request the original Jason or Lucia immediately. If a swap is still loading, cancel it. If a change is in flight, keep observing the player until the result settles. |

Both actions that change control use Dog Mode's single scene slot. For compatibility `GET /status` reports `dog` during these scenes. A start requires a dry, on-foot protagonist, a known original GUID and no other active scene. Restoration checks both GUIDs and the original model. An animal is released only after the player is back. Possession never deletes, teleports or clears tasks on the borrowed ped. If the game is loading, recovery waits for safe gameplay. A different session cannot receive a stale daemon-issued player change. The script can retry on return only when both original identities still resolve.

### Garage & Tuning

| Action | Default | Behavior |
| --- | --- | --- |
| `vehicle_wrap` | Once | `style` accepts `chrome` (default), `gold` or `stock`. Stock restores the car's original wrap or stripes when available. Otherwise it removes the wrap. Only the last car targeted by `vehicle_wrap` keeps a saved original. |
| `vehicle_stance` | 20 s | `mode` accepts `low` (default), `high` or `stock`. Change the combined ride height item only. Restore the previous item if the replacement is still fitted. |
| `top_speed_boost` | 20 s | `percent` is an integer from 1 to 100, default 25. Raise the current car's speed cap. Restore it on exit, expiry or Stop if the vehicle, component and applied value still match. |
| `spawn_garage_car` | Once | `slot` is an integer from 1 to 10, default 1. Spawn the saved catalog model and apply the saved primary paint and wrap after the new handle settles. |

**Save current car** is phone-only. Left and Right select a shared save or spawn slot. The footer shows the saved model or Empty. Press X on Save to replace the selected slot. Only vehicles in the phone's own catalog are eligible. The script confirms the current vehicle by handle, pointer and player GUID before capture. The daemon writes `/data/gta6-phone-menu/garage.json.tmp`, closes it and renames it over `garage.json`. A missing file starts empty. Invalid files block overwrites. The parser requires the writer's version, key order, fixed-width hex strings, unique in-range slots and a complete file under 1536 bytes. Empty slots are omitted.

```json
{"version":1,"slots":[{"slot":1,"model":"2c2aed8cdc208c27","paint":"00000000","wrap":"c8ea6e76"}]}
```

A zero item means no item in that category. The script checks the latest spawn handle, pointer, model and resolved GUID again before modifying a car. Both saved items must match their in-game categories. A failed check leaves the new car unmodified. Temporary ride height and speed changes are excluded from saves.

### Camera & Visuals

| Action | Default | Behavior |
| --- | --- | --- |
| `night_vision` | 15 s | Apply the verified night vision grading preset at full strength. |
| `top_down_cam` | 15 s | Attach a camera 20 m above the player with a downward pitch. |
| `orbit_cam` | 12 s | Orbit the player at a 6 m radius, one turn in about 12 s. |
| `free_cam` | 60 s | Press X to toggle. Close the phone, use the D-pad to move, L1 to descend and R1 to rise. Gameplay camera rotation controls the view. Release Circle after closing the phone, then press Circle to exit. |
| `screen_grading` | 15 s | `preset` accepts `noir` (default), `film` or `reset`. Reset immediately ends either owned grading effect. |

Only one scripted camera and one grading effect can be active. Switching cameras destroys the old handle. The script yields if its camera disappears or another camera takes over. The daemon refuses grading starts when its direct color filter or an active VI-Patch filter owns the slot.

### Fun Guns

| Action | Default | Behavior |
| --- | --- | --- |
| `gravity_gun` | 20 s | Hold L2 on an eligible empty car to draw it ahead. Release L2 to let go or press R2 to throw. No props are targeted because their ownership could not be checked. |
| `teleport_gun` | 20 s | Move to a static hit more than 3 m and at most 100 m away. A second vertical ray must find a surface within 0.5 m of the hit. |
| `lightning_gun` | 20 s | Flash a blue-white light and a zero-damage burst at a hit in the same distance range. |
| `vehicle_gun` | 20 s | Request a Blista 2 through the existing spawner. Launch only the matching empty car along the recorded aim direction. At most two requests per activation, at least four seconds apart. Busy shots are dropped. |
| `paint_gun` | 20 s | Pick a color from the phone palette for an eligible vehicle on a shot. |

One mode runs at a time, on foot. Shot effects use the rising edge of the shooting flag. The hit point comes from a completed camera ray, so a moving projectile can land elsewhere. Gravity and paint reject vehicles outside 30 m, protected populations, occupied seats, the player's current or last vehicle and cars within 5 m of a personal vehicle marker. An unreadable blip pool blocks these actions.

### QoL & Squad

| Action | Default | Behavior |
| --- | --- | --- |
| `police_ignore` | 20 s | Toggle police ignore for the current player GUID. Turn it off for that same ped on cleanup. |
| `ped_god_mode` | 20 s | Protect only bodyguards created by this menu, including new guards while active. Remove protection on expiry or Stop. |
| `sync_clock` | Once | Read the console's local hour and minute, release the menu's time freeze and set game seconds to zero. |

### Stop and upgrade behavior

Emergency Stop and `clear` cancel queued powers, stop the gun modes, return camera control, clear owned grading, disable police ignore and guard invincibility, restore eligible vehicle changes and request protagonist recovery. Gameplay loss also ends timed powers. Stop cancels pending sandbox spawns before execution. A car already spawned stays in the world. Stop cannot reverse a completed teleport, paint or wrap change, saved slot, clock change or impulse. Scene restoration may remain pending until the game identifies the correct actor and it is safe to switch.

The larger request arrays and garage mailbox use stream IPC version 3. Stop an older payload with its own version first. The loader refuses to drain a live version 2 stream block. The boot blob and 64 KiB code allocation are unchanged. Live behavior on PS5 has not been tested.

### Deferred in Release 2

| Action | Evidence and missing operation |
| --- | --- |
| `fov_boost` | The reference replaces the camera director's virtual table at `0x2043a`. No isolated gameplay FOV setter and restorable baseline were verified. |
| `reveal_map` | The fog loop at `0x07845` writes cells. No matching readback and rollback of prior discovery state were verified. |
| `revive_nearest_ped` | The state check at `0x2d125` and calls from `0x2d15f` change health and tasks. No reliable mission exclusion and rollback were verified. |
| `guard_convoy` | The reference tracks cars at `0x6b826` and manages seats, driving tasks and position corrections at `0x1106b`, `0x11238` and `0x11642`. Safe task release, occupant handling and despawn could not all be verified. |
| `dance_emote` | Still missing a verified standalone clip request and matching task cleanup. |
| `drift_mode` | `0x41b56` changes two reference-local handling settings. No verified per-vehicle grip baseline and restore pair was found. |

### Release 2 reference verification

The supplied `menu.elf` and `menu.asm` target `PPSA38500` `01.002.001`. The ELF build ID is `e1c3fbe683beb7438510d89580ea78cd`. The version branch starts at `0x4790e`. The offline checker compares all 773351 text bytes and checks the operands below. Native handlers receive 64-bit argument slots through `0x5b9cf`, which adds `0x400000` at `0x5ba2d`. A GUID uses two slots. XY and pitch/roll each pack two float32 values into one slot. Z, yaw and scalar floats occupy the low 32 bits. All sites are virtual addresses in the reference ELF. RVAs are relative to the game image.

| New native | Game RVA | Reference site | Slots and result |
| --- | --- | --- | --- |
| `REMOVE_VEH_ITEM` | `0x06DA0790` | `0x63bb1`, `0x35f7c` | 3, vehicle GUID, item hash |
| `GUARD_INVINCIBLE` | `0x06B63A70` | `0x6a70c` via `0x69ff0` | 3, guard GUID, enabled |
| `POLICE_IGNORE` | `0x06BBA9D0` | `0x0e0c4`, `0x0e048`, `0x0e090` | 3, player GUID, enabled |
| `SET_GRADING` | `0x06B87970` | `0x0503c`, `0x961f7` | 1, preset hash |
| `GRADING_STRENGTH` | `0x06B88150` | `0x05052`, `0x9620e` | 1, strength 1.0f |
| `CLEAR_GRADING` | `0x06B84040` | `0x0501a`, `0x96224` | 0 |
| `CREATE_CAM` | `0x06B1BC70` | `0x9e083`, `0x9e0b1` | 2, `0x019286A9`, 0. Returns a signed camera handle. |
| `CAM_EXISTS` | `0x06B18AC0` | `0x9e0c1` via `0x5d01a` | 2, handle, 0. Returns a boolean. |
| `CAM_RENDERING` | `0x06B19270` | `0x9ae70` via `0x5d01a` | 2, handle, 0. Returns a boolean. |
| `CAM_ACTIVE` | `0x06B18C30` | `0x9e2f9` | 2, handle, 1 |
| `RENDER_CAMS` | `0x06B1A040` | `0x9e321`, `0x9ae89` | 6, enabled, 0, 0, 1, 0, 0 |
| `DESTROY_CAM` | `0x06B18540` | `0x9aeb0` | 2, handle, 1 |
| `CAM_ATTACH` | `0x06B1A190` | `0x9e21c` via `0x9ecd4` | 6, handle, player GUID, zero XY, height, 0 |
| `CAM_POINT` | `0x06B19E00` | `0x9e263` via `0x9ecd4` | 6, handle, player GUID, zero XY, 0.5f, 1 |
| `CAM_COORD` | `0x06B18860` | `0x9e4b1` via `0x9ec77` | 4, handle, XY, Z, 0 |
| `CAM_ROT` | `0x06B19430` | `0x9e23d`, `0x9e4fe` | 5, handle, pitch/roll, yaw, 2, 0. Overhead pitch is -1.55f at `0xd38a4`. |
| `GAME_CAM_COORD` | `0x06B1B410` | `0x9e19b` | 0. Returns XY, Z. |
| `GAME_CAM_ROT` | `0x06B1A4D0` | `0x9e4cb` | 1, order 2. Returns pitch/roll, yaw. |
| `IS_SHOOTING` | `0x06C392E0` | `0x19196` | 2, player GUID. Returns a boolean. |
| `START_RAY` | `0x06CD06F0` | `0x19289`, `0x5ec4d` | 8, start XY, start Z, end XY, end Z, 31, player GUID, 0. Returns a test handle. |
| `RAY_RESULT` | `0x06CCF0A0` | `0x5ecbb`, `0x5ecf1` | 6, handle, hit flag pointer, point pointer, scratch pointer, entity GUID pointer, 0. Require status 2 and nonzero hit. The flag is 32 bits and the other three output buffers are 32 bytes each. |

Direct references in the disassembly are absolute. Subtract `0x400000` once for these entries.

| New direct function or data | Game RVA | Reference site | Layout |
| --- | --- | --- | --- |
| `VEH_APPEARANCE` | `0x0069CB50` | `0x63a17`, `0x6d9f7` | Vehicle handle (u32) to component pointer. Count at +0x304, item pointer array at +0x308, at most 1023 entries. |
| `ITEM_INDEX_PTR` | `0x0CC65280` | `0x6444d` | Pointer to index. Count at +0x14 and sorted u32 offset array pointer at +0x18. |
| `ITEM_BASE_PTR` | `0x0E67DAC0` | `0x64457` | Item pool pointer. Add a nonzero indexed offset to reach an item. |
| `ITEM_VTABLE` | `0x0A115B30` | `0x644df` | Required value at item +0. Category pointer at +0x10, category key at category +0x0c, item hash at +0x1c. |
| `PED_POOL_PTR` | `0x0DCECE80` | `0x6a462`, `0x5b322` | Pool pointer. Base at +0, stride +8, count +0x0c capped at 4096, u32 flags pointer +0x20. Require low 17 bits set. |
| `PED_STATES_PTR` | `0x0B0F6398` | `0x6a389`, `0x6a517` | Byte array indexed by low 17 handle bits. Require state below 5. |
| `PED_COMPONENT` | `0x000226D0` | `0x5c065` | Ped handle (u32) to component pointer. Also require aligned entity data at +0x38 and a collider at `0x5c09c`. |
| `BLIP_POOL_PTR` | `0x0E769488` | `0x98604`, `0x98693` | Pointer to base, stride and count at +0, +8, +0x0c. Require +0x14a zero and +0x100 nonzero. Check +0x88 against `0x7AF2A916` and `0xD5287ECC`, then XY at +0xd0. |
| `CAM_FORWARD` | `0x0D826980` | `0x1909a` through `0x190e4` | Three adjacent float32 values, X, Y, Z. |

### Constants and reused paths

- The animal selector at `0x39fc6` indexes `0xfc3f0` at `0x3a0fe`. Labels start at `0xcff50`. Entries 3 through 9 are cat `E69175F200B551C1`, pig `1BBCE74E70DFE583`, chicken `502A0DAC6F986643`, alligator `D824844D21A18524`, flamingo `F54FE917BD4C3602`, pelican `D955E0D015E02B62` and deer `F66D786383A564C6`. Dog uses the existing shepherd `1CFE14F55D98CE23` at `0x3f0b2` and `0x102260`. Model validity, image and streaming requests use the existing hash and zero argument pair at `0x3a112` through `0x3a157`.
- Human selection checks type 3, model +0x264 equal to `F6A70676` and entity +0xe8 population flags at `0x6a4e7` through `0x6a534`. The implementation conservatively excludes population values 6 and above. GUID lookup `0x008962F0` takes an entity pointer, output GUID and 0 at `0x5ce39`. `CHANGE_PLAYER_PED` at `0x06C7C7A0` takes six slots (0, target GUID, 0, 0, 0) at `0x6a62d` and `0x5cebc`. A successful call still requires subsequent observation.
- Primary paint category `FDB508CB` is checked at `0x8e52d`. Wrap options 2 and 3 at `0xc2b60` select chrome `C8EA6E76` and gold `F81E05F2` at `0x63b46` and `0x63b4b`. The parallel arrays at `0x141218` and `0xfa250` map `0x141368` to category `805D8F10` at `0xfa4f0`. The existing `0x06D93A60` applies a vehicle GUID and item hash in three slots at `0x63bd2`.
- Ride height is selector zero at `0xcb9c8`, category `E6DE018F` at `0x1159a0`. The reference constructs names at `0xa7e48` and hashes them at `0xa7fd3`. `cmn_statmod_suspension_lower_08` yields `B6A20F91` and `cmn_statmod_suspension_raise_08` yields `5A7A3490`. Removal and application use the same three-slot handlers at `0x35f7c` and `0x35fa2`. The speed cap uses the embedded component check at `0xa7df8`. Read data from car +0x38, require the pointer at data +8 to equal data +0x1d0, then use float32 at component +0x64. The baseline range 100 to 300 m/s and restore appear at `0x35820` and `0x357b2`.
- Night vision `8655EAC1` appears at `0x997ef` and `0x961e4`. Noir `4D59E4EC` and Film `01057E68` appear at `0x102d34` and `0x1029f4`. `SET_CLOCK_TIME` at `0x06B144D0` takes hour, minute, second and 0 at `0x63910`.
- Teleport uses `0x06B753E0` with eight slots (ped GUID, XY, Z, heading, 0, 0, 0) at `0x5e849`. Gravity and launch use `0x06C8F5F0` (vehicle GUID) and `0x06B61490` (vehicle GUID, XY velocity, Z velocity). Vehicle gun uses the phone's own catalog entry 5, `2C2AED8CDC208C27`, confirmed at `0xf2400`. Lightning uses `0x06B80860` (XY, Z, red, green, blue, range, intensity) and the existing `EXPLOSION_FX` layout with damage set to zero.

## Beta 0.10 Viral Stream & Chaos Pack

The original pack supplies five of the thirteen categories in **Settings > Powers (Beta)**. Use Left and Right to change speed, trick or dog count, then press X. Other rows use X with the defaults below. You can leave **Streamer Mode** off for phone controls. Without the hook, Settings keeps its three original rows.

For a Likes or Follows trigger, start with `{"action":"random_outfit"}`. For a timed effect, try `{"action":"slow_motion","durationMs":6000,"params":{"scale":0.35}}`. Send these JSON bodies to `POST /trigger`. Each new action has its own request slot. A successful response confirms queuing. The game can still refuse a missing vehicle, unavailable outfit or changed player. A second request for the same slot must wait until the first has been consumed.

A new timed start replaces that power’s timer. The maximum is 120 seconds. Use `"phase":"end"` with the same action to end it early. End events for one-shot actions do nothing. The scene countdown in `GET /status` covers the original scenes and the model swaps that share Dog Mode. The powers below use separate timers on the game’s script thread.

### Self Powers

| Action | Default | Behavior |
| --- | --- | --- |
| `random_outfit` | Once | Choose a ready wardrobe entry for the current story protagonist. A model change, Stop or a five-second load timeout cancels the request. No inventory grant. |
| `ragdoll_now` | Once | Use the two hidden impact effects on foot. The second has a small damage coefficient. God mode, No Ragdoll and Forcefield suppress it. |
| `drunk_mode` | 15 s | Apply the drunk effect and start camera shake only if the camera is steady. Stop only the shake started here. |
| `slow_motion` | 10 s | Set `scale` from 0.10 to 1.00, default 0.35. Restore 1.00. |
| `super_run` | 20 s | Boost horizontal speed while running on dry ground. |
| `fast_swim` | 20 s | Boost horizontal speed while moving through water. |
| `infinite_stamina` | 20 s | Refill the current player’s stamina each script tick. |
| `invisible_player` | 15 s | Hide a visible player and restore that same player’s visibility. |
| `suicide` | Once | Set the current character’s health to zero. This can trigger a respawn. |

### Vehicle Powers

| Action | Default | Behavior |
| --- | --- | --- |
| `repair_vehicle` | Once | Repair body, engine and tyres on the current or last vehicle. |
| `clean_vehicle` | Once | Wash the current or last vehicle. |
| `flip_vehicle` | Once | Set the current or last vehicle upright. |
| `kill_engine` | 8 s | Save current engine health and set it to zero. Restore if it is still zero at expiry. |
| `burst_tyres` | Once | Apply the tyre damage event to the current vehicle. |
| `explode_vehicle` | Once | Explode the current or last vehicle. This can kill occupants. |
| `vehicle_god` | 20 s | Set the current vehicle’s protection flag and respect the manual God Mode setting on expiry. |
| `seatbelt` | 20 s | Enable seat protection and restore the original ped flag on expiry. |
| `car_trick` | Once | Use `trick` with `360` (default), `frontflip` or `wheelie` on the current vehicle. |
| `neon_underglow` | 15 s | Draw two temporary lights under the current vehicle. |
| `rainbow_neon` | 15 s | Cycle the same two lights through the color spectrum. |

### Combat & Physics

| Action | Default | Behavior |
| --- | --- | --- |
| `infinite_ammo` | 20 s | Enable unlimited ammunition and no reload for the current player. Disable both on expiry. No items are granted. |
| `forcefield` | 10 s | Push eligible empty vehicles outward. |
| `black_hole` | 10 s | Pull eligible empty vehicles toward a point 10 m in front of the player. The original `vortex` action keeps its orbit effect. |
| `no_gravity_nearby` | 10 s | Give eligible empty vehicles upward velocity while preserving horizontal movement. |

### World & Time

| Action | Default | Behavior |
| --- | --- | --- |
| `everyone_flees` | 12 s | Issue the player-centered flee request each tick. Existing reactions can finish naturally. |
| `ghost_town` | 15 s | Suppress ambient ped and vehicle density each tick. Existing actors stay in place. |
| `blackout` | 15 s | Switch off artificial lighting. Restore the previous lighting state. |

### Chaos & Teleport

| Action | Default | Behavior |
| --- | --- | --- |
| `fireworks` | 5 s | Fire zero-damage aerial effects ahead of the player. |
| `raining_animals` | 15 s | Spawn `count` temporary dogs above and ahead of the player, from 1 to 4, default 3. Remove tracked dogs and release model resources on expiry. Unavailable during a dog swap. |

### Stop and recovery

**All Clear**, **Emergency Stop**, `POST /actions/clear` and the `clear` trigger request the same cleanup. The script thread cancels pending powers, restores owned changes, releases temporary dogs and bodyguards, and acknowledges Stop separately from normal commands. Scene recovery still handles the original weather, water and player swap. Stop also works when the scene timer is idle. A hot reload checks for unfinished cleanup before retiring the previous hook.

The run and swim boosts use bounded velocity updates. They leave no multiplier to reset. Neon uses frame lights, so it leaves no changes to the vehicle’s saved configuration. The three physics powers affect up to six empty vehicles within 30 m. Each candidate must pass identity and seat checks. Protected, player and last-used vehicles are excluded. The original sustained physics powers still affect vehicles only. If multiple physics powers overlap, pull takes priority over push, then float.

Stop cannot undo a one-shot outfit change, vehicle damage, a death, or movement that already happened. Timed restores need a live script tick. Hardware behavior remains unverified.

### Deferred actions

| Action | Reason |
| --- | --- |
| `dance_emote` | Could not confirm a self-contained clip descriptor, style selection and matching task cleanup. |
| `drift_mode` | The reference adjusts its own handling values. The per-vehicle grip setter and original value could not be verified. |
| `drive_on_water` | Could not establish cleanup for the temporary support objects. |
| `give_all_weapons`, `disarm_player` | The verified paths change owned inventory. No reversible temporary loadout or force-unarmed call was confirmed. |
| `explosive_bullets`, `fire_ammo`, `super_punch` | Could not isolate verified player impact and melee targeting with safe teardown. |
| `spawn_attackers`, `clear_attackers` | Could not verify a self-contained armed loadout for temporary attackers. No attacker entities are created. |
| `zombie_mode`, `riot_mode` | The reference changes ambient tasks or groups without a verified way to restore each prior state. |
| `money_rain` | The pickup path can affect saved currency. No visual-only equivalent was confirmed. |

### Reference verification

The build targets `PPSA38500` `01.002.001`. The supplied reference ELF has build ID `e1c3fbe683beb7438510d89580ea78cd`. Its version check is at `0x4790e`. The reference dispatcher at `0x5b9cf` adds the image base at `0x5ba2d`. The table lists game RVAs and the corresponding instruction addresses in the byte-checked reference disassembly. A GUID occupies two argument slots. Packed coordinates use an XY pair and a separate Z value.

| Native | Game RVA | Reference site | Arguments |
| --- | --- | --- | --- |
| `GET_SCRIPT_PED` | `0x06C7C1D0` | `0x5c5b5` | 0 to ped GUID |
| `APPLY_PED_VARIATION` | `0x06BACBF0` | `0x2627d` | 5 slots, ped, var0, var1, 0 |
| `REFILL_STAMINA` | `0x06C41890` | `0x9b71` | 3 slots, ped, 1.0f |
| `SET_TIME_SCALE` | `0x06BC4840` | `0xaccd` | 1 slot, f32 scale |
| `IS_RUNNING` | `0x06D20250` | `0xa350` | 2 slots, ped to bool |
| `SET_DRUNK` | `0x06C36950` | `0x336e8` | 4 slots, ped, on, f32 strength |
| `CAM_SHAKING` | `0x06B1C0A0` | `0x335ee` | 0 to bool |
| `SHAKE_CAM` | `0x06B1A130` | `0x3363d` | 2 slots, hash, 1.0f |
| `STOP_CAM_SHAKE` | `0x06B1CD30` | `0x335b1` | 1 slot, 1 |
| `IS_VISIBLE` | `0x06B5E3A0` | `0x2c2d3` | 2 slots, entity to bool |
| `SET_VISIBLE` | `0x06B60110` | `0x2c2f2` | 3 slots, entity, visible |
| `SET_HEALTH_ZERO` | `0x06B5E690` | `0x2cd78` | 7 slots, ped, 0, 0, 0, 0, 0 |
| `GET_PED_FLAG` | `0x06C3D8F0` | `0x9c152` | 3 slots, ped, flag to bool |
| `SET_PED_FLAG` | `0x06C3EE80` | `0x9c1a5` | 4 slots, ped, flag, value |
| `SET_SEATBELT` | `0x06AF5060` | `0x9c182` | 3 slots, ped, on |
| `GET_ENGINE_HEALTH` | `0x06DA5580` | `0x99111` | 2 slots, vehicle to f32 |
| `SET_ENGINE_HEALTH` | `0x06DA6780` | `0x99144` | 3 slots, vehicle, f32 health |
| `REPAIR_BODY` | `0x06DA1450` | `0x18c1c` | 3 slots, vehicle, 1.0f |
| `REPAIR_PARTS` | `0x06DB2700` | `0x18c2e` | 3 slots, vehicle, 1.0f |
| `FIX_TYRE` | `0x06D9EA20` | `0x18c58` | 3 slots, vehicle, index 0..7 |
| `FIX_ENGINE` | `0x06DA3FA0` | `0x18c9d` | 3 slots, vehicle, 0 |
| `FIX_VEHICLE` | `0x06D95430` | `0x18cc0` | 2 slots, vehicle |
| `WASH_VEHICLE` | `0x06D91510` | `0x1844f` | 2 slots, vehicle |
| `UPRIGHT_VEHICLE` | `0x06DB2690` | `0x181ff` | 5 slots, vehicle, 1, 0, 0 |
| `EXPLODE_VEHICLE` | `0x06D92A70` | `0x181fa` | 6 slots, vehicle, 1, 0, 0, 0 |
| `DAMAGE_VEH_PART` | `0x04EF2620` | `0x6d982` | 9 slots, vehicle, part, 1.0f, 1, 0, 0, 0, 0 |
| `SET_ANGULAR_VELOCITY` | `0x06B64820` | `0x44bc8` | 4 slots, entity, xy, z |
| `INFINITE_AMMO` | `0x06D7CBC0` | `0x18fe9` | 3 slots, ped, on |
| `NO_RELOAD` | `0x06D83800` | `0x19053` | 3 slots, ped, on |
| `EVERYONE_FLEES` | `0x06BC04F0` | `0x3355c` | 2 slots, ped, each frame |
| `PED_DENSITY_A` | `0x06C65DA0` | `0x13410` | 1 slot, 0, each frame |
| `PED_DENSITY_B` | `0x06C6A230` | `0x13426` | 1 slot, 0, each frame |
| `PED_DENSITY_C` | `0x06C6ABE0` | `0x13439` | 1 slot, 0, each frame |
| `TRAFFIC_DENSITY` | `0x06DC3B10` | `0x1344c` | 1 slot, 0, each frame |
| `BLACKOUT` | `0x06B80110` | `0x310b8` | 1 slot, off/on |
| `EXPLOSION_FX` | `0x06B55D00` | `0x6c9a8` | 8 slots, xy, z, type, 0, damage, sound, hidden, shake |

The two Beta 0.10 data RVAs are the outfit map pointer at `0x0B10C730` (reference `0x6109d`) and the lighting baseline at `0x0A912C54` (reference `0x3107d`, restore at `0x30e23`). Outfit lookup uses the current model and its wardrobe key. No wardrobe table ships with this build. The seat check follows the sixteen handle slots at `0x5ea2c`. The existing variation request helper also supplies the 64 zero stack bytes observed at `0x26454` and `0x27caa`.

## Scene requirements

The controller uses the typed [StreamWorld interface](../src/stream_scene.h). It accepts no remote code, arbitrary paths, input events, or user-supplied game identifiers. A scene must provide the full set of operations for an effect, including reading the original state and returning control. A missing operation keeps that action out of the catalog. The console build binds [ps5_stream_world.c](../src/ps5_stream_world.c); host tests also exercise [the test world](../tests/stream_world.c) and [test_ps5_stream_world.c](../tests/test_ps5_stream_world.c).

| Control | What a real scene must supply |
| --- | --- |
| Player | Stable identity, gameplay readiness and scene conditions. Loading, death, cutscenes and transitions block starts. |
| Weather | Current and upcoming weather, a specific storm choice and a reversible change. Phone Menu's existing Cycle Weather command cannot recover the prior type. |
| Traffic and lighting | Nearby vehicles with lifetime-stable identities, current positions, eligibility, temporary movement, release and transient scene lights. |
| Water | Wave-free height measurements and a reversible level change at a fixed site. |
| Appearance | A snapshot that preserves clothing and inventory, availability checks, a reversible model change and release of any prepared resources. |

The support mask adds Hurricane 2, Meteors 4, Black hole 8, Flood 32 and Dog 64. The complete mask is 110. It excludes the plane and Clear.

Traffic selection checks at most 64 candidates or nine nearby samples. It excludes the player's last car, people under player control, passengers, protected vehicles, airborne vehicles and cars too close to the player. Selection is checked again during the effect. The menu stops issuing motion and releases its own control at the end. Cars stay where they have moved.

Water starts only on dry ground near an initial level within 5 cm of sea level. A failed reading cannot confirm a reset. A pending change can arrive after Clear, so the menu keeps checking the original site during the application window. The character must be on foot and dry for a model swap or restoration. The menu never writes the previous appearance onto a different player.

Stateful changes must settle within 1.5 seconds. Model preparation can take up to 5 seconds before that interval. The menu checks recovery every half second and limits repeated restore writes to three. If recovery remains uncertain, another action cannot start. Process termination and loss of the game itself are outside this guarantee.

## Offline verification

Run `make test-stream` with a C11 compiler, Python 3 and an x86-64 POSIX host. No console or scripting SDK is needed for the tests. They cover the phone UI, catalog, controls, effect timing, recovery, missed acknowledgments, loss of gameplay, the HTTP contract, cave layout, call encoding and native dispatch through a recording fixture.

The sandbox fixture checks actor ownership, delayed restoration, camera takeover and exit, item validation, timer cleanup and bounded shots. The garage tests exercise all ten slots, invalid input and atomic replacement. The HTTP tests compare the full 128-action sample body (18446 bytes) with a 32256-byte limit. The loopback receiver checks all 84 actions in the 7387-byte catalog and rejects remote save mutations.

Run `make check-reference REF=DIRECTORY` with the directory containing the supplied `menu.elf` and `menu.asm`. For the optional PS5 ragdoll checks, include both local handler windows from `01.002.001` in that directory. Use `set_ped_to_ragdoll.bin` for the `0xDB5` bytes at RVA `0x06C51B20` and `is_ped_ragdoll.bin` for the `0xD1` bytes at RVA `0x06C374D0`. The checker verifies both digests, native IDs, the RELAX mode and its task factory. No reference files ship with the project.

For a desktop rehearsal, run `./build/test-receiver --serve` and use the printed loopback address in **Action catalog**. The separate `--plane-only` option exercises the same catalog limit as the current console build. Both are simulations, bind only to loopback and stop on Enter or after 90 seconds. The fixture reports `simulated=true` and prints its final recovery result.

## Hardware history

An earlier build spawned one plane observed by the player. After the former script runtime started during a later test, the in-game phone and pause menu became unresponsive. The companion never answered in gameplay. No timed action was sent. The game was closed from PS5 Home before the test menu was stopped. The cause of the input loss remains unresolved. This replacement has only been tested on desktop hosts.
