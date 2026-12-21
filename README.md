# GTA VI Phone Menu

Open the phone in **GTA VI** and pick **Cheats** where News used to be. Spawn a vehicle, change the season, tune the colors or adjust both characters' stats without leaving the game. The menu uses the phone's own Scaleform interface and works on its own.

**PS5 and PS5 Pro · Offline story mode only · `PPSA38500` · `01.002.001`**

This is a free, unofficial mod. You'll need a jailbroken console with a payload loader.

> **Known issues**
>
> I'm still working through bugs. Some buttons may not respond the way you'd expect. If that happens, [open a bug report](https://github.com/gabeparra/gta6-phone-menu/issues/new?template=bug_report.md) with the menu path, what you pressed and what happened. You can also [check existing issues](https://github.com/gabeparra/gta6-phone-menu/issues) or [join Discussions](https://github.com/gabeparra/gta6-phone-menu/discussions) for questions and ideas.

**The spawner includes [251 vehicles in 14 categories](#vehicle-spawner).** Send one ELF and open Vehicles. The menu picks up Flying Cars, Physique and compatible patch mods automatically.

<p align="center">
  <a href="docs/screenshots/home.png"><img src="docs/screenshots/home.png" width="31%" alt="The Cheats wand selected on the phone home screen"></a>
  <a href="docs/screenshots/cheats.png"><img src="docs/screenshots/cheats.png" width="31%" alt="Cheats with Add-Ons first and 251 vehicles"></a>
  <a href="docs/screenshots/player.png"><img src="docs/screenshots/player.png" width="31%" alt="Max Muscle &amp; Stamina in Player &amp; Wanted"></a>
</p>

<p align="center">
  <a href="https://github.com/gabeparra/gta6-phone-menu/releases/tag/v0.4"><b>Download v0.4</b></a> ·
  <a href="docs/gallery.md"><b>See all 50 screenshots</b></a> ·
  <a href="#quick-start"><b>Quick start</b></a> ·
  <a href="#build-from-source"><b>Build from source</b></a>
</p>

## Looking for Testers

I'm looking for people who can help test two things.

- **Xbox Series X|S** if you'd like to help with the Xbox version. The current build only runs on PS5.
- **Other PS5 builds** if you have a different title ID, region, game update or firmware and loader combination. My reference build is `PPSA38500` on `01.002.001`.

[Open a GitHub Issue](https://github.com/gabeparra/gta6-phone-menu/issues/new?template=compatibility.md) with your **console model, title ID and region, game update, firmware and payload loader** if applicable. If you've already tested a matching build, tell me what worked, where it stopped and which other mods were running. A screenshot or a few lines from `/data/gta6-phone-menu/payload.log` help too. Remove personal details before posting.

If you're volunteering, your setup is enough. Please wait for a build that matches it.

## Quick start

Use a copy of GTA VI you own and stay offline. Don't use the menu in multiplayer. Unauthorized software can violate [PlayStation's terms](https://www.playstation.com/en-us/legal/ps5-ssla/) and put your access to online services at risk. The menu comes without a warranty.

1. Check your title ID and game update against the build above. Make a separate manual save before trying cheats or changing stats.
2. Download `gta6-phone-menu.elf` from the [v0.4 release](https://github.com/gabeparra/gta6-phone-menu/releases/tag/v0.4) or [build it yourself](#build-from-source). Send the ELF to your PS5's payload loader before or after launching GTA VI. For a loader on port `9021`, set `PS5_IP` to your console's address and run the following from the folder where you saved the ELF.

   ```sh
   nc -w 3 "$PS5_IP" 9021 < gta6-phone-menu.elf
   ```

3. Load story mode and wait for the attachment notification. Press **D-pad Up**, select the **wand** in the News slot and press **Cross**. The rest of the phone works as usual.

### Using another menu

Phone Menu and Leonida Menu v0.6 need the same game UI callback. Choose which menu to use before starting a session. If Leonida already owns the UI, this build of Phone Menu stays on standby for the rest of that game session. It leaves the controller alone. Its HTTP service can still answer status checks, but the wand and vehicle commands are unavailable.

If Phone Menu starts first, Leonida v0.6 can report a UI conflict and exit. Closing GTA alone can leave Phone Menu running and ready to attach to the next session. Stop Phone Menu with its existing shutdown control before starting a Leonida session. Neither menu needs a change to your save.

### Controls

| Button | Inside Cheats |
| --- | --- |
| Up / Down | Move one row. Hold to scroll faster on long lists. |
| Left / Right | Jump five rows in long vehicle and cheat lists, or adjust the selected slider or switch. |
| Cross | Open a section, run an action or change a setting. |
| Circle | Cancel a pending stat change, go back one page or return to the phone. |

A number and **>** tell you how much is inside a section. A small green light by the name means it's active. Red means it's off or at stock settings. Switches show **On** or **Off**. The instructions at the bottom change with your selection.

## What's on the phone

| Menu | What you can do |
| --- | --- |
| **Instant Cheats** | Heal and repair, toggle God Mode, prevent fall damage, raise or lower your wanted level, change the weather or pause time. |
| **Vehicles** | Browse [all 14 categories](docs/gallery.md#vehicles) and spawn a model. Open Vehicle Actions for repairs, Vehicle God Mode and infinite nitrous. |
| **Player & Wanted** | Set Max Muscle & Stamina, adjust your wanted level, add cash, get armor or pick up a parachute. |
| **Weapons & Chaos** | Find the game's ammo, weapon and chaos cheats in one place. |
| **World & Filters** | Set the time, cycle weather, switch between four seasons or use one of 16 vanilla screen filters. Seven built-in color filters have adjustable strength from 10% to 100%. |
| **Settings** | Manage AutoSave Guard, Unlock All Cheats, [Stream Effects](docs/stream-effects.md) (opt-in local HTTP triggers, 3D floating donor nametags, customizable in-game HUD overlay) and **Powers (Beta)** (self/vehicle/combat/world powers, 10 garage save slots, animal swaps, cameras, fun guns, and [creator modules](docs/creator-modules.md) for props, saved teleports and HUD alerts). |

### Stats and saves

**Player & Wanted → Max Muscle & Stamina** works without any add-ons. Press Cross once to review it, then again within five seconds to apply it. Circle cancels. It maxes muscle, strength, cardio, stamina and melee stamina for **both Jason and Lucia**. It also **sets both characters' weight to Low**. Health and Focus stay as they are. Save afterward if you want to keep the changes.

**AutoSave Guard** clears the game's cheat-related save lock while it's enabled. That can let changes reach your save. Keep a separate save you can go back to.

**Unlock All Cheats** temporarily unlocks the game's cheat codes in memory. Turning it off or shutting the menu down cleanly restores the unlock bits the menu changed. Codes sent as button sequences still depend on your game's unlocks when this is off. Instant Cheats, vehicle spawning, seasons and built-in color filters work independently.

## Vehicle spawner

Open **Cheats → Vehicles**. Choose a category, then press **Cross** on a model to spawn it. **Left** and **Right** jump five rows at a time. Use an open area for aircraft and head to the water for boats. Vehicle Actions stays at the top.

<p align="center">
  <a href="docs/screenshots/vehicles.png"><img src="docs/screenshots/vehicles.png" width="31%" alt="Vehicle Actions and the first four categories"></a>
  <a href="docs/screenshots/watercraft.png"><img src="docs/screenshots/watercraft.png" width="31%" alt="Airgator selected in Watercraft"></a>
  <a href="docs/screenshots/planes.png"><img src="docs/screenshots/planes.png" width="31%" alt="216C Streamer selected in Planes"></a>
</p>

| Rows 1 to 5 | Rows 6 to 10 | Rows 11 to 15 |
| --- | --- | --- |
| Vehicle Actions · 3 | SUVs · 19 | Work & Freight · 25 |
| City Cars · 32 | Pickups · 23 | Emergency · 4 |
| Coupes · 14 | Off-Road & ATVs · 8 | Watercraft · 29 |
| Sports & Super · 18 | Two Wheels · 26 | Helicopters · 10 |
| Muscle & Retro · 15 | Vans & Buses · 17 | Planes · 11 |

I built this list from the vehicle records in my own copy of GTA VI on PS5. Every included model key resolves in update `01.002.001`. I haven't tried spawning all 251 in gameplay. [How I checked the vehicle data](NOTICES.md#vehicle-data)

The numeric IDs for HTTP commands changed in v0.2. [Find a model and its new ID](docs/vehicles.md) or [browse the categories in the gallery](docs/gallery.md#vehicles).

## Optional add-ons

When the menu detects a companion, **Add-Ons** appears at the top of Cheats. Open **Add-Ons → Flying Cars** for flight settings or pick another detected mod. Without add-ons, the list starts with Instant Cheats.

- **[Flying Cars](https://github.com/gabeparra/gta6-flying-cars)** adds Flight Controls, Flight Tuning, four presets and a live speed and altitude readout. Cruise control needs an airborne vehicle.
- **Physique** (`gta6-physique`) adds seven fat presets, five muscle presets, 36 body sliders in six groups, Jason's Buff Tag and a reset option. [Heavy Weight by sweetbellly](https://github.com/sweetbellly/heavy-weight-kerosene) inspired the **Fat Presets** page. Load a save first. Change outfits in the wardrobe to see body changes. This is separate from the built-in stat option.
- **[VI-Patch](https://github.com/ZiZc3/VI-Patch)** shows the camera, display, world and filter settings available in your build. Most v1.6 settings are fixed at startup. Change those in `/data/vi-patch/vipatch.txt`. Versions with live settings expose more controls on the phone.
- **[GTA VI PS5 Patches](https://github.com/Eizovoid/gta-vi-ps5-patches)** shows detected options such as the FPS counter, All Weapons, Never Die and story cheats. Frame rate and Close Game Fix appear only once when VI-Patch provides the same patches.

<p align="center">
  <a href="docs/screenshots/physique.png"><img src="docs/screenshots/physique.png" width="31%" alt="Physique with green status lights and counts of 7, 5 and 36"></a>
  <a href="docs/screenshots/arms.png"><img src="docs/screenshots/arms.png" width="31%" alt="The first five Arms sliders with Shoulder Fat selected"></a>
  <a href="docs/screenshots/flight-controls.png"><img src="docs/screenshots/flight-controls.png" width="31%" alt="Flight Controls with Flying Cars and Soft Landing enabled"></a>
</p>

[Browse the presets](docs/gallery.md#physique) · [See all 36 body sliders](docs/gallery.md#body-sliders) · [Explore Flying Cars](docs/gallery.md#flying-cars)

## Build from source

You'll need Make, a C11 compiler, Clang, LLVM tools, `readelf`, Python 3, curl, unzip and GNU tar. The reference build uses [ps5-payload-dev/sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50). Set `PS5_PAYLOAD_SDK` to use your own installation. Otherwise the build looks in a sibling Flying Cars checkout first, then downloads and verifies the SDK ZIP.

```sh
make test
make ps5
make inspect
make source
```

The output is `build/gta6-phone-menu.elf`. The host tests cover navigation and rendering, vehicle and cheat catalogs, companion detection, stat changes and HTTP. The build checks the two embedded code sections for relocations and RIP-relative data reads. `make inspect` verifies the embedded MIT and GPLv3 licenses and the notices against the files in this repository.

### Corresponding Source

`make source` creates `build/gta6-phone-menu-source.tar.gz` with the menu code, tests, build scripts, licenses and [SDK source at the v0.50 commit](https://github.com/ps5-payload-dev/sdk/archive/4122b714c7e7a9449d403812b9d640bf7a55af3f.tar.gz). Keep that archive alongside the matching ELF. You can [build the runtime from the included source](NOTICES.md#corresponding-source). If you change the SDK, include the exact sources you used.

- SDK ZIP SHA-256 `2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2`
- SDK source archive SHA-256 `8c89615413d5d39624d8474c3dc414c45158a95e32107599163a2c71c4e280b4`

To read the embedded terms, run `readelf -p .license -p .gpl3 -p .notices build/gta6-phone-menu.elf`.

<details>
<summary><strong>HTTP controls and diagnostics</strong></summary>

The menu listens on **TCP 9137** on your local network. Turning on **Allow stream** generates a fresh 6-digit **Pairing PIN** shown in the phone menu and PS5 notification (never logged or returned by `/status`), and enforces the `X-GiftBridge-Pin` header (`401 Unauthorized` when missing or wrong) on stream catalog and trigger routes. Keep port `9137` on a trusted private network. Logs also go to `/data/gta6-phone-menu/payload.log` and `klog`.

| Request | Result |
| --- | --- |
| `GET /status` | Version, attachment, gameplay, `pin_required`, toggles, save settings, add-ons, `vehicle_count` and `vehicle_categories`. When `ui_conflict` is true, Phone Menu is on standby because another menu owns the UI. |
| `GET /phone` | Page, selection, active jobs and Scaleform counters |
| `GET /actions` | Load the core English and Portuguese action list after you turn on **Allow stream**. |
| `POST /actions/<id>` | Request one core action with JSON. See [stream controls](docs/stream-effects.md) for cooldowns and recovery. |
| `GET /trigger/actions` | Load the full bilingual action catalog (up to 87 actions with parameter hints) while **Allow stream** is on. |
| `POST /trigger` | Send a structured JSON trigger (`action`, `params`, `durationMs`, `sender`, `overlay`) while **Allow stream** is on. |
| `GET /ui` | Active Scaleform movies |
| `GET /log` | Recent menu log |
| `GET /stats` | Read-only stats for Jason and Lucia |
| `POST /stats/max` | Applies the stat change immediately to both characters, including Low weight. Check `ok`, `error`, `counts`, `before` and `after` in the response. |
| `PUT /phone/open/{0,1}` | Close or open Cheats. Opening requires the phone home screen. |
| `PUT /phone/cheat/<id>` | Queue a [cheat](src/vanilla_cheats.c) from 1 to 61. Button sequences require the phone to be open. |
| `PUT /phone/vehicle/<id>` | Queue a [vehicle](docs/vehicles.md) by its new menu ID from 1 to 251. Out-of-range IDs return 400. |
| `PUT /phone/saveguard/{0,1}` | Turn AutoSave Guard off or on |
| `PUT /phone/cheatunlock/{0,1}` | Restore or unlock cheat codes |
| `PUT /phone/font/<id>` | Set the menu font from 0 to 40. The default is 14. |
| `PUT /shutdown` | Detach the phone menu and exit |

The braces mean choose one value, for example `/phone/open/1`. Invalid command values return 400. A busy or unavailable phone command returns 409. A queued command can still fail in the game. Check the log for the result.

If the wand disappears, check `GET /phone` while it's happening. Mention what replaced it, whether the label still said **Cheats**, and whether you were in a vehicle or had just closed the pause map.

- `icon_focused` tells you if Cheats is selected. On an idle home screen, `render_count` should keep increasing about four times a second.
- `pause_map` tells you if the pause map is covering the phone. `map_returns` counts trips back to the same phone from the map.
- `home_apps` counts icons on the home screen. `home_changes` counts changes to that number while the grid stays open.
- `home_gaps` counts frames that reused the last good layout. `movie_recoveries` counts times the phone reappeared on a second check.

Flying Cars and Physique use loopback ports `9136` and `9138`. Patch masks are defined in [addons.h](src/addons.h). Local Co-op runs separately and has no controls in the phone menu.

</details>

## Credits and license

This project isn't affiliated with or endorsed by Rockstar Games, Take-Two Interactive, Sony Interactive Entertainment or Microsoft. Game artwork and trademarks belong to their respective owners.

Thanks to the people who shared their research, tools and mods. Their work made this possible.

- **[sweetbellly](https://github.com/sweetbellly)** created [Heavy Weight](https://github.com/sweetbellly/heavy-weight-kerosene), which gives Jason and Lucia ten extra weight stages. That's what inspired the fat presets in Physique on PS5.
- **KLVS and Z-ROX** mapped the body controls. [Modmee](https://github.com/Modmee/modmee-character-editor), [ACDevkit and the Kerosene contributors](https://github.com/ACDevkit/Kerosene) and [holdmysocks](https://github.com/holdmysocks/SixNG) shared the tools and research behind the [36 body sliders](NOTICES.md#physique).
- [voidgrain/vice-suite](https://github.com/voidgrain/vice-suite) and [XeMo/basic-menu-src](https://github.com/insertwhatever/basic-menu-src) helped me understand the engine, game function offsets and vehicle spawning. The phone's [vehicle data and categories](NOTICES.md#vehicle-data) were built separately.
- [ZiZc3/VI-Patch](https://github.com/ZiZc3/VI-Patch) shared memory access patterns, color filter locations and research on live settings.
- [Eizovoid/gta-vi-ps5-patches](https://github.com/Eizovoid/gta-vi-ps5-patches) helped locate the save lock and made the patch integration possible.
- OpenLeonidaLoader documented the Scaleform movie registry and `OnAcquire` offsets behind the phone integration.
- [ps5-payload-dev/sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50) provides the PS5 toolchain, runtime and console APIs.
- [ragetools/vi-natives](https://github.com/ragetools/vi-natives) and [rage.tools](https://github.com/ragetools/rage.tools) helped identify game functions and check model spellings against the PS5 hashes.
- [Lucide](https://lucide.dev) made the [ISC-licensed](https://lucide.dev/license) `wand-sparkles` icon. I redrew it as filled polygons for the phone.

My original C sources and headers are available under the [MIT license](LICENSE). The ELF statically links the SDK v0.50 runtime (`crt1.o`), licensed under GPL version 3 or later. The combined program is distributed under [GPLv3](COPYING.GPLv3) with its Corresponding Source. The wand uses the ISC license. See [Notices](NOTICES.md) for details.
