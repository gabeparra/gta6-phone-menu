# GTA VI In-Game Phone Mod Menu (PS5)

Standalone in-game smartphone mod menu payload for **Grand Theft Auto VI** (`PPSA38500`, `01.002.001`) on jailbroken PS5 and PS5 Pro consoles.

Replaces the stock **News** app tile (`A09`) on the in-game phone with a native-styled **Cheats** app rendered directly inside GTA VI's own Scaleform phone movie. All other stock apps stay untouched, save protection and cheat unlocks are opt-in toggles right inside the **Settings** menu, and optional companion mods are auto-detected when running alongside it.

<p align="center">
  <img src="docs/phone-home-preview.png" alt="GTA VI in-game phone home screen showing the Cheats wand app icon" width="320" />
</p>

## Controls (In-Game Phone)

| Control | Action |
|---|---|
| **D-Pad Up** | Pull out the in-game smartphone |
| **Navigate to `Cheats` + `Cross`** | Open the mod menu |
| **`D-Pad Up / Down`** | Scroll rows (hold to repeat) |
| **`Cross`** | Open submenu, trigger cheat, spawn vehicle, or toggle option |
| **`D-Pad Left / Right`** | Adjust sliders and presets (color filter strength, flight tuning, FOV, etc.) |
| **`Circle`** | Go back one submenu, or close the app back to the phone home screen |

## Features

- **Native In-Game Phone Integration**
  - Renders inside GTA VI's Scaleform phone movie (`robin_pro_regular` / `robin_pro_bold`), matching stock app styling, spacing, and bottom pill label.
  - Custom vector magic-wand tile icon on the phone home screen (Vice coral when idle, emerald green when a direct toggle or Flying Cars is active).
  - Native PS5 toast notifications when cheats, vehicles, seasons, filters, or add-on toggles fire.

- **Opt-In Settings (Both Default `Off`)**
  - **`AutoSave Guard`**: clears GTA VI's cheat-used save-disable flags only when toggled `On` in `Settings` (leaves stock save behavior completely untouched while `Off`).
  - **`Unlock All Cheats`**: reversible in-RAM unlock toggle for the 61 vanilla cheat codes when toggled `On` in `Settings` (restores original unlock bytes when toggled back `Off`).

- **254 Spawnable Vehicles Across 11 Sub-Categories**
  - `Vehicle Actions` (`Repair Vehicle`, `Vehicle God Mode`, `Inf. Nitrous`)
  - `Super & Hyper`, `Sports & Tuners`, `Muscle`, `Classics & Sedans`, `SUVs & Pickups`, `Off-Road & Buggies`, `Motorcycles & Bikes`, `Aircraft & Helis`, `Boats & Airboats`, `Emergency & Military`, `Vans & Utility`
  - Streams models on GTA VI's main thread and settles spawned vehicles cleanly onto their wheels.

- **Cheats, World, Seasons & Built-In Color Filters**
  - **Instant Cheats**: `Heal + Repair`, `God Mode`, `No Fall Damage`, `Clear Wanted`, `Raise Wanted`, `Max Cash`, `Max Ammo`, `Fast Run`, `Super Jump`
  - **Player & Wanted** and **Weapons & Chaos**: direct engine actions + native cheat codes
  - **World & Filters**:
    - `Time & Weather` (`Noon`, `Sunset`, `Midnight`, `+2 Hours`, `Freeze Time`, `Unlock Weather`, weather presets)
    - `Seasons` (`Winter`, `Spring`, `Summer`, `Autumn`): direct XO-safe engine switch, works on any save
    - `Color Filters`: 7 built-in GTA VI timecycle filters (`Vice Neon`, `Miami Pink`, `Golden Hour`, `Synthwave`, `Noir`, `Old Film`, `Night Vision`) with adjustable `10%` to `100%` strength
    - `Vanilla Filters`: all 16 vanilla cheat screen filters
  - *Note:* Direct engine cheats, all 254 vehicles, direct `Seasons`, `Time & Weather`, and built-in `Color Filters` work on any save without unlocking cheats. Stock pad-sequence vanilla codes (such as `Vanilla Filters`) still follow GTA VI's save cheat-unlock state unless cheats are unlocked.

- **Optional Auto-Detected Add-Ons (Zero Hard Dependencies)**
  None of the add-ons below are required; their submenus appear automatically only when detected. Detected mods lead the `Cheats` list (`Flying Cars`, then `Add-Ons` with the number of detected suites), so they are visible on the first screen without scrolling:
  - **[gta6-flying-cars](https://github.com/gabeparra/gta6-flying-cars)** (auto-detected over loopback `127.0.0.1:9136`): adds a top-level **Flying Cars** hub with `Flight Controls`, `Flight Tuning`, `Flight Presets`, and live flight telemetry.
  - **[VI-Patch](https://github.com/ZiZc3/VI-Patch)** (`v1.6` and `v1.9+` `OWNTOG` live rows): adds `Add-Ons -> VI-Patch` with submenus for `Camera & Controls` (First Person, Freecam + speed, No Clothing, Third/First-Person FOV, Gyro Aim), `Visuals & Display` (Vignette, Dark Edges, DoF, Motion Blur, Bloom, Lens Flare, Camera Shake, Ultrawide, Frame Rate, Resolution, PS5 Pro Preset), `Gore & World` (Gore Dead Bodies, Dismemberment %, Uncensored, Weather Fix, Skip Intro Logos, Close Game Fix, Hidden Settings), and `Color Filter` (12 presets + strength). Payload `v1.6` applies its patches when the game starts, so on `v1.6` most rows show the installed state (edit `/data/vi-patch/vipatch.txt` to change them); First Person (`R3 + Right`), No Clothing (`R3 + Down`) and the third-person FOV slider still work live.
  - **[gta-vi-ps5-patches](https://github.com/Eizovoid/gta-vi-ps5-patches)**: adds `Add-Ons -> GTA VI Patches` (`In-Game FPS Counter` live toggle, `All Weapons (Wheel+Trunk)`, `Never Die`, `Story Missions with Cheats`, `Close Game Fix`, `FPS Preset`) and automatically relabels `Hauner's Hat` in `Weapons & Chaos` when the All Weapons patch is active. The frame-rate setter and the Close Game fix are byte-identical in VI-Patch, so when VI-Patch is detected those two rows are listed once on the VI-Patch pages.

## Quick Start (Prebuilt Release)

1. Download `gta6-phone-menu.elf` from the [Releases](https://github.com/gabeparra/gta6-phone-menu/releases) page.
2. Send it to your PS5 payload loader (default port `9021`, before or after launching GTA VI):
   ```sh
   nc -w 3 <PS5_IP> 9021 < gta6-phone-menu.elf
   ```
3. Return to GTA VI (a PS5 notification confirms attach), press **D-Pad Up** to open the phone, and open the **Cheats** app (wand icon in the News slot).

## Architecture & Coexistence

- **XO-Safe Code Caves**: `build/game_cave.elf` (`4,259 B`) and `build/boot_cave.elf` (`142 B`) are verified at build time by `scripts/bin2header.py` to have **0 RIP-relative data reads** and **0 ELF relocations**.
- **Two-Tier Cave Allocator**: uses free `.text` slack when available, or automatically falls back to a one-shot 142-byte `mmap` bootstrap stub (`boot_cave`) to allocate a private 32 KiB RWX+RW block with zero permanent `.text`/`.bss` footprint, preventing collisions with `VI-Patch` or other eboot patches.
- **Order-Independent GOT Chaining**: shares a 16-byte `CaveBlobHeader` + 48-byte `CaveCommonHdr` protocol with [gta6-flying-cars](https://github.com/gabeparra/gta6-flying-cars) so both payloads can be launched, hot-reloaded, or shut down in any order.

## Build From Source

Requires `clang`, `python3`, and [ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50) (`v0.50` is downloaded automatically into `.toolchain/` with SHA-256 verification, or pass `PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk`).

```sh
make test          # Run host unit tests (254 vehicles, 61 cheats, UI layout, add-ons, loopback HTTP)
make ps5           # Build build/gta6-phone-menu.elf
make inspect       # Verify 0 relocations in game_cave.elf and boot_cave.elf
```

Diagnostic logs are written to `/data/gta6-phone-menu/payload.log` and `klog`.

## HTTP Control & Diagnostics (Port `9137`)

| Endpoint | Description |
|---|---|
| `GET /status` | Attachment, phone state, direct toggles, Save Guard count, detected add-ons with their feature bit masks (`vipatch_mask`, `vipatch_active_mask`, `ps5_patches_mask`; bits are `VIPF_*` / `PS5PF_*` in `src/addons.h`) |
| `GET /phone` | Current page, stack depth, selection, Scaleform telemetry |
| `GET /ui` | Live GTA VI Scaleform movie dump |
| `GET /log` | Recent daemon log ring buffer |
| `PUT /phone/open/{0\|1}` | Open or close the in-game Cheats phone app |
| `PUT /phone/cheat/<id>` | Trigger cheat ID |
| `PUT /phone/vehicle/<id>` | Spawn vehicle ID (`1..254`) |
| `PUT /phone/saveguard/{0\|1}` | Toggle opt-in AutoSave Guard |
| `PUT /phone/cheatunlock/{0\|1}` | Toggle opt-in reversible Cheat State Unlock |
| `PUT /shutdown` | Cleanly detach hooks, restore Scaleform UI, and exit |

## Credits & Attribution

- Toolchain: [ps5-payload-dev/sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50)
- Home-screen app icon: `wand-sparkles` from [Lucide Icons](https://lucide.dev) ([ISC License](https://lucide.dev/license)), redrawn as filled vector polygons
- `PPSA38500 01.002.001` offsets, vehicle model hashes, and patch integrations cross-referenced from open-source PS5 GTA VI research:
  - [ZiZc3/VI-Patch](https://github.com/ZiZc3/VI-Patch): `phys_rw` patterns, timecycle color filter globals, and VI-Patch live menu integration
  - [Eizovoid/gta-vi-ps5-patches](https://github.com/Eizovoid/gta-vi-ps5-patches): save-disable global and PS5 Patches integration
  - [voidgrain/vice-suite](https://github.com/voidgrain/vice-suite) (`CC BY-NC-SA 4.0`) & [XeMo/basic-menu-src](https://github.com/insertwhatever/basic-menu-src): 254 vehicle model hashes/categories and direct engine/world/season RVAs
  - `OpenLeonidaLoader`: Scaleform UI movie registry and `OnAcquire` hook offsets

## License

Source code in this repository is released under the [MIT License](LICENSE). Third-party game research and offset references retain their respective attributions above.
