# GTA VI Phone Menu v0.4

This release adds **6-digit Streamer Mode Pairing PIN** authentication for local HTTP stream triggers, raises timed scene and weather duration caps to **300 seconds** (600 seconds boosted), fixes the **Black Hole (`vortex`) and Meteors (`meteor-traffic`)** fade deadline so longer runs stay active for their full timer, adds numeric `strength` and `radius` parameters to Black Hole, and prefixes PS5 notifications with the running mod version.

This free, unofficial mod is for **GTA VI offline story mode on PS5 and PS5 Pro**, title ID `PPSA38500`, game update `01.002.001`.

**Download** [gta6-phone-menu.elf](https://github.com/gabeparra/gta6-phone-menu/releases/download/v0.4/gta6-phone-menu.elf) to use the menu. The [matching source archive](https://github.com/gabeparra/gta6-phone-menu/releases/download/v0.4/gta6-phone-menu-source.tar.gz) includes the SDK source. [SHA-256 checksums](https://github.com/gabeparra/gta6-phone-menu/releases/download/v0.4/SHA256SUMS) are available for both files.

## Known issues and feedback

I'm still working through bugs, and some buttons may not respond as expected. If you run into one, [open an issue](https://github.com/gabeparra/gta6-phone-menu/issues/new?template=bug_report.md) with the menu path, which button you tapped or held, and what happened. If someone [already reported it](https://github.com/gabeparra/gta6-phone-menu/issues), add your details there.

For questions, ideas or help figuring out whether something's a bug, [join the discussion](https://github.com/gabeparra/gta6-phone-menu/discussions).

## What's new

- **6-Digit Streamer Mode Pairing PIN:** Turning on **Allow stream** under **Settings > Stream Effects** generates a fresh random 6-digit Pairing PIN displayed inside the in-game Phone Menu (`Streamer Mode | PIN: XXXXXX`) and in the PS5 notification. The PIN is stripped before logging and never returned by `GET /status` (which reports `"pin_required": true`). Remote catalog and trigger endpoints (`GET /trigger/actions`, `POST /trigger`, `GET /actions`, `POST /actions/<id>`) require `X-GiftBridge-Pin: <PIN>` and return HTTP `401 Unauthorized` when missing or wrong.
- **300s / 600s Timed Scene & Weather Caps:** Raised timed scene (`hurricane`, `meteor-traffic`, `vortex`, `water`, `dog`) and timed weather caps to 300 seconds for a single trigger and 600 seconds with duration boosts.
- **Black Hole `strength` & `radius` Parameters:** `vortex` now advertises `strength` (`0.25` to `3.0`) and `radius` (`10` to `80` m) in `GET /trigger/actions` and applies them live via `POST /trigger`.
- **Fixed Vortex & Meteors Fade Deadline:** Replaced the hardcoded 8-second fade window in `stream_traffic.c` with the actual remaining scene deadline so Black Hole and Meteors run cleanly across longer durations.
- **Versioned PS5 Notifications:** On-screen notifications and logs now include the running version (`GTA VI Phone Menu v0.4 | ...`) for quick confirmation after loading.

## SHA-256 Verification

Verify downloaded files against `SHA256SUMS`:

```sh
sha256sum -c SHA256SUMS
```

Or on Windows PowerShell:

```powershell
(Get-FileHash .\gta6-phone-menu.elf -Algorithm SHA256).Hash.ToLower()
# Expected: ce61d7caf9e50bd5a98d8280998900698a9fcd74e1fc62fd58668587c6180bc0

(Get-FileHash .\gta6-phone-menu-source.tar.gz -Algorithm SHA256).Hash.ToLower()
# Expected: c7df3983551a3b8b4e376c63380d7eaf57a44e433b4c5016d8dbf4f3eb95e41f
```

## Getting started

Use a copy of GTA VI you own and stay offline. Don't use the menu in multiplayer. Unauthorized software can violate [PlayStation's terms](https://www.playstation.com/en-us/legal/ps5-ssla/) and put your access to online services at risk. The menu comes without a warranty.

Make a separate manual save first. Send `gta6-phone-menu.elf` to your PS5 payload loader and open story mode. Once you see the notification, press **D-pad Up** and open **Cheats** in the News slot. If upgrading from an older running payload, send `PUT /shutdown` first so the updated payload initializes cleanly.

[See the menu screenshots](https://github.com/gabeparra/gta6-phone-menu/blob/v0.4/docs/gallery.md) · [Stream Effects & Powers guide](https://github.com/gabeparra/gta6-phone-menu/blob/v0.4/docs/stream-effects.md) · [Creator modules guide](https://github.com/gabeparra/gta6-phone-menu/blob/v0.4/docs/creator-modules.md)

## Credits and notices

This project isn't affiliated with or endorsed by Rockstar Games, Take-Two Interactive, Sony Interactive Entertainment or Microsoft. Game artwork and trademarks belong to their respective owners.

Special thanks to **[sweetbellly](https://github.com/sweetbellly)**, KLVS, Z-ROX, Modmee, ACDevkit, the Kerosene contributors, holdmysocks, voidgrain, XeMo, ZiZc3, Eizovoid, OpenLeonidaLoader, ragetools, and the PS5 SDK contributors. The wand uses Lucide's ISC-licensed icon. [Full credits and notices](https://github.com/gabeparra/gta6-phone-menu/blob/main/NOTICES.md)

My original source files are [MIT licensed](https://github.com/gabeparra/gta6-phone-menu/blob/v0.4/LICENSE). The ELF statically links `crt1.o` from [ps5-payload-dev/sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50). The runtime uses GPL version 3 or later. The combined program is distributed under [GPLv3](https://github.com/gabeparra/gta6-phone-menu/blob/v0.4/COPYING.GPLv3) with matching Corresponding Source.

### Corresponding Source

Run `make test all inspect` from the matching menu source. I used the SDK's `llvm-objcopy --strip-debug` on a copy of the ELF to remove local build paths while keeping code, data, and embedded license notices intact. Run `make source` in the same checkout to create `build/gta6-phone-menu-source.tar.gz` alongside the ELF.
