# Stream Effects & Powers

All timed effects (`hurricane`, `meteor-traffic`, `vortex`, `water`, `dog`), `plane`, `clear`, and the full **Powers (Beta)** suite run natively inside the PS5 payload via the built-in script-thread hook (`ScriptTickHook`) and [ps5_stream_world.c](../src/ps5_stream_world.c). No separate script runtime or second network listener is required.

If another mod already owns the script-thread call site (`0x06C7C1FB`), Phone Menu leaves it untouched and falls back automatically to RW-only Flood (`water`), `plane`, and `clear`.

## Phone and local HTTP control

1. Open **Cheats > Settings > Stream Effects**. Leave **Allow stream** off when using effects manually from the phone.
2. Row 2 is **3D Donor Tags**, toggling floating world-space sender labels rendered over spawned vehicles and bodyguards directly on the gameplay HUD (visible even with the phone closed).
3. Row 3 is **In-Game Overlay**, toggling customizable donor messages independently of 3D tags.
4. To connect a local stream tool or custom HTTP client on a trusted LAN, switch **Allow stream** on. The menu generates a fresh 6-digit **Pairing PIN**, displays it in the phone menu and PS5 notification (never in logs or `/status`), and requires the `X-GiftBridge-Pin: <PIN>` header on `GET /trigger/actions`, `POST /trigger`, `GET /actions`, and `POST /actions/<id>` (`401 Unauthorized` when missing or wrong). Point your client at `http://<ps5-ip>:9137/trigger` and enter the shown PIN. Turning **Allow stream** off clears the PIN, requests recovery, and disables remote triggers.

Never expose port `9137` outside a trusted private network.

## Core timed effects

| ID | English | Português | Behavior |
| --- | --- | --- | --- |
| `hurricane` | Hurricane | Furacão | Save current weather, force a storm, then restore automatically after 15 seconds (custom `durationMs` up to 300 s single / 600 s boosted). |
| `meteor-traffic` | Meteors + traffic | Meteoros e trânsito | Daylight mid-air bursts, light trails, and up to six bouncing vehicles for 8 seconds default (custom `durationMs` up to 300 s single / 600 s boosted, fading cleanly against the actual remaining deadline). |
| `vortex` | Black hole | Buraco negro | Illuminated center ahead of the player with up to six vehicles hovering in orbit for 8 seconds default (custom `durationMs` up to 300 s single / 600 s boosted, numeric `params` for `strength` `0.25..3.0` and `radius` `10..80` m, fading cleanly against the actual remaining deadline). |
| `plane` | Spawn Dodo | Criar avião Dodo | Spawns a Dodo aircraft through the vehicle queue. |
| `water` | Flood | Inundar | Reversible local coastal flood patch, restored cleanly after 10 seconds (custom `durationMs` up to 300 s single / 600 s boosted). |
| `dog` | Turn into a dog | Vira cachorro | Swaps to a dog briefly and restores the original protagonist after 12 seconds (custom `durationMs` up to 300 s single / 600 s boosted). |
| `clear` | Clear effect | Encerrar efeito | Stops active powers, clears tracked props, and triggers early scene recovery. Spawned vehicles remain. |

- `GET /actions` lists the core actions with `label` and `labelPt` (requires `X-GiftBridge-Pin` while **Allow stream** is on).
- `POST /actions/<id>` accepts an empty JSON object and returns HTTP `401` on missing/wrong PIN or HTTP `409` if unavailable, busy, recovering, or cooling down.
- `GET /trigger/actions` publishes up to 87 actions (78 with remote props and teleports locked; 87 with both enabled) with English and Portuguese labels and parameter hints (including `vortex` `strength` and `radius`).
- `POST /trigger` accepts a structured JSON envelope (`action`, `value`, `sender`, `giftName`, `durationMs`, `params`, `phase`, `overlay`) while **Allow stream** is on and the `X-GiftBridge-Pin` header matches. Timed scenes and weather accept up to 300 s single / 600 s boosted. In addition to the core effects, it supports `floating_nametags`, `hud_overlay`, `shoutout`, `vehicle` (`1..251`), `random_color`, `rainbow_car`, `random_clothes` / `random_outfit`, `vehicle_boost` / `nitro`, `vehicle_jump`, `despawn_vehicle`, `super_jump`, `no_ragdoll`, `ragdoll_now`, `heal`, `wanted` (`0..5` stars), `clear_wanted`, `never_wanted` (quiet max-wanted clamping without duplicate "Heat cleared" popups), `weather` (with timed auto-unpin up to 300 s), `time` (`hour`/`minute`/`freeze`), `fireworks`, `launch_traffic`, `skydive`, `tp_waypoint`, `spawn_bodyguard`, `despawn_bodyguards`, `toast`, and all **Powers (Beta)** actions below.
- `GET /status` reports `version`, `attached`, `in_gameplay`, `pin_required`, `nametags_enabled`, `overlay_enabled`, and `stream` (`enabled`, `active`, `seconds`, `phase`, `supported`, `backend`). It never exposes the active PIN.

## In-game donor overlay and timing

Use **In-Game Overlay** or send `{"action":"hud_overlay","params":{"enabled":false}}` to hide and clear the current banner. Both **3D Donor Tags** and **In-Game Overlay** start on; **Allow stream** starts off.

Send a standalone message with `{"action":"shoutout","overlay":{"text":"Thanks, Ana!\nWelcome","fontSize":56,"position":"Top Right","duration":5}}`, or attach `overlay` to any action with `overlay.enabled: true`. The HUD supports up to two lines for 1 to 30 seconds across seven placements (`Top`, `Top Left`, `Top Right`, `Center`, `Bottom`, `Bottom Left`, `Bottom Right`). `Bottom Left` leaves clearance above the driving minimap and street name at 1080p.

Super Jump, Never Wanted, No Ragdoll, and Rainbow Car all track elapsed wall-clock script time (`script_us`). Super Jump adds 2 to 60 seconds per activation (up to 120 seconds); the other three accept 2 to 300 seconds.

## Powers (Beta) categories

All built-in powers are accessible directly in-game under **Settings > Powers (Beta)** (thirteen pages plus **Emergency Stop**) even with **Allow stream** off.

### Self Powers

| Action | Default | Behavior |
| --- | --- | --- |
| `random_outfit` | Once | Choose a ready wardrobe entry for the current story protagonist. |
| `ragdoll_now` | Once | Non-lethal stumble impulse on foot (suppressed by God Mode, No Ragdoll, or Forcefield). |
| `drunk_mode` | 15 s | Applies drunk effect and temporary camera shake, restored on expiry. |
| `slow_motion` | 10 s | Sets `scale` from 0.10 to 1.00 (default 0.35), restores 1.00. |
| `super_run` | 20 s | Bounded horizontal speed boost while running on dry ground. |
| `fast_swim` | 20 s | Bounded horizontal speed boost while swimming. |
| `infinite_stamina` | 20 s | Refills player stamina continuously. |
| `invisible_player` | 15 s | Hides the player and restores visibility on expiry. |
| `suicide` | Once | Sets health to zero. |

### Vehicle Powers

| Action | Default | Behavior |
| --- | --- | --- |
| `repair_vehicle` | Once | Repairs body, engine, and tyres on the current or last vehicle. |
| `clean_vehicle` | Once | Washes the current or last vehicle. |
| `flip_vehicle` | Once | Sets the current or last vehicle upright. |
| `kill_engine` | 8 s | Drops engine health to zero and restores it on expiry. |
| `burst_tyres` | Once | Damages tyres on the current vehicle. |
| `explode_vehicle` | Once | Explodes the current or last vehicle. |
| `vehicle_god` | 20 s | Enables vehicle protection, respecting manual God Mode on expiry. |
| `seatbelt` | 20 s | Prevents windshield ejection and restores the prior ped flag on expiry. |
| `car_trick` | Once | Applies `360` (default), `frontflip`, or `wheelie` impulse. |
| `neon_underglow` | 15 s | Draws temporary underglow lights beneath the vehicle. |
| `rainbow_neon` | 15 s | Cycles temporary underglow lights through the spectrum. |

### Combat & Physics

| Action | Default | Behavior |
| --- | --- | --- |
| `infinite_ammo` | 20 s | Enables unlimited ammo and no reload, disabled on expiry. |
| `forcefield` | 10 s | Pushes up to six eligible empty nearby vehicles outward. |
| `black_hole` | 10 s | Pulls up to six eligible empty nearby vehicles toward a point ahead. |
| `no_gravity_nearby` | 10 s | Floats up to six eligible empty nearby vehicles upward. |

### World & Time

| Action | Default | Behavior |
| --- | --- | --- |
| `everyone_flees` | 12 s | Causes nearby peds to flee from the player. |
| `ghost_town` | 15 s | Suppresses ambient ped and traffic density while active. |
| `blackout` | 15 s | Switches off artificial world lighting and restores it on expiry. |

### Chaos & Teleport

| Action | Default | Behavior |
| --- | --- | --- |
| `fireworks` | 5 s | Fires daylight aerial bursts 14 to 24 m ahead of the player. |
| `raining_animals` | 15 s | Spawns `count` (1 to 4, default 3) temporary dogs ahead and releases them on expiry. |

### Models & Peds

| Action | Default | Behavior |
| --- | --- | --- |
| `swap_animal` | 12 s | `animal`: `dog` (default), `cat`, `pig`, `chicken`, `alligator`, `flamingo`, `pelican` (`bird`), or `deer`. |
| `possess_nearest` | 15 s | Temporarily controls the nearest eligible human on foot within 15 m, then restores the protagonist. |
| `restore_protagonist` | Once | Immediately returns control to Jason or Lucia. |

### Garage & Tuning

| Action | Default | Behavior |
| --- | --- | --- |
| `vehicle_wrap` | Once | `style`: `chrome` (default), `gold`, or `stock` (restores saved original wrap/stripes when present). |
| `vehicle_stance` | 20 s | `mode`: `low` (default), `high`, or `stock`, restored on expiry. |
| `top_speed_boost` | 20 s | `percent` from 1 to 100 (default 25), restored on exit, expiry, or Stop. |
| `spawn_garage_car` | Once | Spawns saved catalog car from `slot` (1 to 10) with saved paint and wrap. |

**Save current car** is phone-only and writes atomically to `/data/gta6-phone-menu/garage.json`.

### Camera & Visuals

| Action | Default | Behavior |
| --- | --- | --- |
| `night_vision` | 15 s | Applies night vision grading. |
| `top_down_cam` | 15 s | Overhead camera 20 m above the player. |
| `orbit_cam` | 12 s | Smooth 6 m orbit camera around the player. |
| `free_cam` | 60 s | D-pad moves, L1 descends, R1 rises, Circle exits after closing the phone. |
| `screen_grading` | 15 s | `preset`: `noir` (default), `film`, or `reset`. |

### Fun Guns

| Action | Default | Behavior |
| --- | --- | --- |
| `gravity_gun` | 20 s | Hold L2 on an eligible empty car to pull it ahead; release L2 to drop or press R2 to launch. |
| `teleport_gun` | 20 s | Teleports to a static surface hit between 3 m and 100 m away. |
| `lightning_gun` | 20 s | Flashes a bright lightning strike at the aimed point. |
| `vehicle_gun` | 20 s | Launches a spawned car along the aim direction (rate-limited). |
| `paint_gun` | 20 s | Applies a random palette color to an eligible shot vehicle. |

### QoL & Squad

| Action | Default | Behavior |
| --- | --- | --- |
| `police_ignore` | 20 s | Police ignore the player until expiry or Stop. |
| `ped_god_mode` | 20 s | Makes spawned bodyguards invincible while active. |
| `sync_clock` | Once | Syncs in-game time to the console's local clock and unfreezes time. |

### Creator Modules

See [creator-modules.md](creator-modules.md) for **Props & Ramps**, **Teleports & Maps**, and **Modules & Alerts**.

## Stop and recovery

**Emergency Stop**, `{"action":"clear"}`, `POST /actions/clear`, and turning off **Allow stream** cancel active powers, stop gun modes, return camera control, clear owned grading, release temporary dogs and bodyguards, clear tracked props, and request scene recovery. Stream IPC uses version 8; stop an older payload (`PUT /shutdown`) before hot-reloading a new build.

## Offline tests

Run `make test` with a C11 compiler and Python 3 on an x86-64 POSIX host (no PS5 SDK required). For a local HTTP rehearsal on loopback without a console, run `./build/test-receiver --serve`.
