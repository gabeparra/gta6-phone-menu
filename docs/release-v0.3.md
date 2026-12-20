# GTA VI Phone Menu v0.3 (public test build)

This release adds the in-game **Powers (Beta)** hub (13 categories plus Emergency Stop), **Stream Effects** local HTTP triggers (`POST /trigger` and `GET /trigger/actions` with up to 87 bilingual EN/PT-BR actions), reload-safe 3D floating donor nametags, customizable in-game HUD overlays, creator modules (saved prop builds, saved teleports, and HUD alerts), and quiet Never Wanted clamping.

This free, unofficial mod is for **GTA VI offline story mode on PS5 and PS5 Pro**, title ID `PPSA38500`, game update `01.002.001`.

**Download** [gta6-phone-menu.elf](https://github.com/gabeparra/gta6-phone-menu/releases/download/v0.3/gta6-phone-menu.elf) to use the menu. The [matching source archive](https://github.com/gabeparra/gta6-phone-menu/releases/download/v0.3/gta6-phone-menu-source.tar.gz) includes the SDK source. [SHA-256 checksums](https://github.com/gabeparra/gta6-phone-menu/releases/download/v0.3/SHA256SUMS) are available for both files.

## Known issues and feedback

I'm still working through bugs, and some buttons may not respond as expected. If you run into one, [open an issue](https://github.com/gabeparra/gta6-phone-menu/issues/new?template=bug_report.md) with the menu path, which button you tapped or held, and what happened. If someone [already reported it](https://github.com/gabeparra/gta6-phone-menu/issues), add your details there.

For questions, ideas or help figuring out whether something's a bug, [join the discussion](https://github.com/gabeparra/gta6-phone-menu/discussions).

## What's new

- **Settings > Powers (Beta):** 13 in-game categories plus **Emergency Stop** covering Self Powers, Vehicle Powers, Combat & Physics, World & Time, Chaos & Teleport, Models & Peds (animal swaps and pedestrian possession), Garage & Tuning (10 saved vehicle slots, chrome/gold/stock wraps, ride height, top speed boost), Camera & Visuals (night vision, overhead, orbit, free cam, grading), Fun Guns (gravity, teleport, lightning, vehicle, paint), QoL & Squad, Props & Ramps (5 saved prop builds), Teleports & Maps (10 saved locations and space drop), and Modules & Alerts.
- **Settings > Stream Effects:** Built-in script-thread execution for timed effects (`hurricane`, `meteor-traffic`, `vortex`, `water`, `dog`), `plane`, `clear`, and the full powers catalog. Turning on **Allow stream** enables `GET /trigger/actions` (78 actions by default, 87 with remote props and teleports enabled) and `POST /trigger` on TCP port `9137`.
- **3D Floating Donor Nametags & In-Game HUD Overlay:** Toggleable independently under **Stream Effects** (`3D Donor Tags` and `In-Game Overlay`). Spawned vehicles and bodyguards display world-space sender tags even with the phone closed, and customizable 2-line donor banners render across seven screen placements with clearance above the driving minimap at 1080p.
- **Quiet Never Wanted & Wall-Clock Timers:** Super Jump, Never Wanted, No Ragdoll, and Rainbow Car track wall-clock script time (`script_us`). Never Wanted clamps max wanted quietly without stacking duplicate "Heat cleared" popups, and restores the prior wanted cap cleanly on expiry or disable.
- **UI-Conflict Standby & Reload Safety:** Detects when another menu already owns the UI callback and stays on standby instead of conflicting. Preserves live HUD handles across payload reloads and restores factory vehicle wraps cleanly when resetting to `stock`.

## Getting started

Use a copy of GTA VI you own and stay offline. Don't use the menu in multiplayer. Unauthorized software can violate [PlayStation's terms](https://www.playstation.com/en-us/legal/ps5-ssla/) and put your access to online services at risk. The menu comes without a warranty.

Make a separate manual save first. Send `gta6-phone-menu.elf` to your PS5 payload loader and open story mode. Once you see the notification, press **D-pad Up** and open **Cheats** in the News slot. If upgrading from an older running payload, send `PUT /shutdown` first so the updated IPC layout initializes cleanly.

[See the menu screenshots](https://github.com/gabeparra/gta6-phone-menu/blob/v0.3/docs/gallery.md) · [Stream Effects & Powers guide](https://github.com/gabeparra/gta6-phone-menu/blob/v0.3/docs/stream-effects.md) · [Creator modules guide](https://github.com/gabeparra/gta6-phone-menu/blob/v0.3/docs/creator-modules.md)

## Credits and notices

This project isn't affiliated with or endorsed by Rockstar Games, Take-Two Interactive, Sony Interactive Entertainment or Microsoft. Game artwork and trademarks belong to their respective owners.

Special thanks to **[sweetbellly](https://github.com/sweetbellly)**, KLVS, Z-ROX, Modmee, ACDevkit, the Kerosene contributors, holdmysocks, voidgrain, XeMo, ZiZc3, Eizovoid, OpenLeonidaLoader, ragetools, and the PS5 SDK contributors. The wand uses Lucide's ISC-licensed icon. [Full credits and notices](https://github.com/gabeparra/gta6-phone-menu/blob/main/NOTICES.md)

My original source files are [MIT licensed](https://github.com/gabeparra/gta6-phone-menu/blob/v0.3/LICENSE). The ELF statically links `crt1.o` from [ps5-payload-dev/sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50). The runtime uses GPL version 3 or later. The combined program is distributed under [GPLv3](https://github.com/gabeparra/gta6-phone-menu/blob/v0.3/COPYING.GPLv3) with matching Corresponding Source.

### Corresponding Source

Run `make test all inspect` from the matching menu source. I used the SDK's `llvm-objcopy --strip-debug` on a copy of the ELF to remove local build paths while keeping code, data, and embedded license notices intact. Run `make source` in the same checkout to create `build/gta6-phone-menu-source.tar.gz` alongside the ELF.
