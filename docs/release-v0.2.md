# GTA VI Phone Menu v0.2 (public test build)

You can now max Jason and Lucia's muscle and stamina from the phone, browse 36 body sliders with Physique installed and jump through long vehicle lists five rows at a time.

This free, unofficial mod is for **GTA VI offline story mode on PS5 and PS5 Pro**, title ID `PPSA38500`, game update `01.002.001`.

**Download** [gta6-phone-menu.elf](https://github.com/gabeparra/gta6-phone-menu/releases/download/v0.2/gta6-phone-menu.elf) to use the menu. The [matching source archive](https://github.com/gabeparra/gta6-phone-menu/releases/download/v0.2/gta6-phone-menu-source.tar.gz) includes the SDK source. [SHA-256 checksums](https://github.com/gabeparra/gta6-phone-menu/releases/download/v0.2/SHA256SUMS) are available for both files.

## Known issues and feedback

I'm still working through bugs, and some buttons may not respond as expected. If you run into one, [open an issue](https://github.com/gabeparra/gta6-phone-menu/issues/new?template=bug_report.md) with the menu path, which button you tapped or held, and what happened. If someone [already reported it](https://github.com/gabeparra/gta6-phone-menu/issues), add your details there.

For questions, ideas or help figuring out whether something's a bug, [join the discussion](https://github.com/gabeparra/gta6-phone-menu/discussions).

## What's new

- **The spawner comes with 251 vehicles in 14 categories.** I rebuilt it from my own PS5 game's model registry and checked each key against update `01.002.001`. I haven't tried spawning every model in gameplay. The list includes 29 watercraft, 10 helicopters and 11 planes. There are no extra files to install. Vehicle Actions stays at the top. If you use HTTP commands, [check the new IDs](https://github.com/gabeparra/gta6-phone-menu/blob/v0.2/docs/vehicles.md) before spawning. [How I verified the catalog](https://github.com/gabeparra/gta6-phone-menu/blob/v0.2/NOTICES.md#vehicle-data)
- **Max Muscle & Stamina** is at the top of Player & Wanted. Press Cross to review the change. Press Cross again within five seconds to apply it or Circle to cancel. It maxes muscle, strength, cardio, stamina and melee stamina for both characters and sets their weight to **Low**. Health and Focus stay as they are. You don't need Physique for this.
- **Add-Ons → Physique** appears when `gta6-physique` is running. Pick from seven fat presets and five muscle presets, fine-tune 36 sliders across six body areas, switch Jason's Buff Tag or reset the changes. Change outfits in the wardrobe to see the result.
- **Menu navigation** keeps the item count and arrow on each section. A green or red light beside the name shows its state where applicable. Hold Up or Down to scroll faster, or use Left and Right to skip five rows on long vehicle and cheat lists.
- **Flying Cars** now appears only under **Add-Ons**. It updates only the tuning values you change. A short gap in the connection to Flying Cars or Physique won't immediately close your page.
- **Diagnostics** now include `GET /stats` for a read-only view of both characters. `POST /stats/max` applies the same changes as the phone immediately, without a second confirmation. Check the response before saving.

## Fixes

- The menu checks both characters before writing stats, accounts for previous level losses and verifies the result. Jason and Lucia use different muscle scales.
- Unlock All Cheats tracks the unlock bits it changes and restores them when switched off or when the menu shuts down cleanly.
- Long vehicle names have more room. Settings fixed at game startup are marked as read-only where applicable.
- Invalid command values, incomplete responses and unavailable phone actions now report errors. Reconnecting an add-on keeps your place in the menu.

## Getting started

Use a copy of GTA VI you own and stay offline. Don't use the menu in multiplayer. Unauthorized software can violate [PlayStation's terms](https://www.playstation.com/en-us/legal/ps5-ssla/) and put your access to online services at risk. The menu comes without a warranty.

Make a separate manual save first. Send `gta6-phone-menu.elf` to your PS5 payload loader and open story mode. Once you see the notification, press **D-pad Up** and open **Cheats** in the News slot.

AutoSave Guard and Unlock All Cheats start off. AutoSave Guard can let cheat changes reach your save. Keep a clean save and only save the new stats if you want to keep them.

[See the menu screenshots](https://github.com/gabeparra/gta6-phone-menu/blob/v0.2/docs/gallery.md) · [Setup and controls](https://github.com/gabeparra/gta6-phone-menu/tree/v0.2#quick-start)

## Looking for Testers

I'm looking for **Xbox Series X|S** testers and people with **other PS5 title IDs, regions, game updates or firmware builds**. This build only targets the PS5 version listed above.

[Open a GitHub Issue](https://github.com/gabeparra/gta6-phone-menu/issues/new?template=compatibility.md) with your console, title ID and region, game update, firmware and payload loader if applicable. If you've already tried a matching build, include what happened and any relevant logs or screenshots. If you're volunteering, just send your setup.

## Credits and notices

This project isn't affiliated with or endorsed by Rockstar Games, Take-Two Interactive, Sony Interactive Entertainment or Microsoft. Game artwork and trademarks belong to their respective owners.

Special thanks to **[sweetbellly](https://github.com/sweetbellly)** for creating [Heavy Weight](https://github.com/sweetbellly/heavy-weight-kerosene) for Kerosene. Their work on Jason and Lucia's weight stages inspired **Add-Ons → Physique → Fat Presets** on PS5. Thanks to KLVS and Z-ROX, Modmee, ACDevkit and the Kerosene contributors, and holdmysocks for the body control research and tools.

Thanks to voidgrain, XeMo, ZiZc3, Eizovoid, OpenLeonidaLoader, ragetools and the PS5 SDK contributors for sharing their research and tools. The wand uses Lucide's ISC-licensed icon. [Full credits and notices](https://github.com/gabeparra/gta6-phone-menu/blob/main/NOTICES.md)

My original source files are [MIT licensed](https://github.com/gabeparra/gta6-phone-menu/blob/v0.2/LICENSE). The ELF statically links `crt1.o` from [ps5-payload-dev/sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50). The runtime uses GPL version 3 or later. The combined program is distributed under [GPLv3](https://github.com/gabeparra/gta6-phone-menu/blob/v0.2/COPYING.GPLv3) with matching Corresponding Source.

### Corresponding Source

Run `make test ps5 inspect` from the matching menu source. I used the SDK's `llvm-objcopy --strip-debug` on a copy of the ELF to remove local build paths. This leaves the code, data and license notices intact. Run `make source` in the same checkout to create `build/gta6-phone-menu-source.tar.gz` for distribution alongside the ELF. It includes the menu sources, tests, build scripts, license texts and [pinned SDK source](https://github.com/ps5-payload-dev/sdk/archive/4122b714c7e7a9449d403812b9d640bf7a55af3f.tar.gz). The [notices](https://github.com/gabeparra/gta6-phone-menu/blob/v0.2/NOTICES.md#corresponding-source) explain how to build the runtime from source.

- SDK ZIP SHA-256 `2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2`
- SDK source archive SHA-256 `8c89615413d5d39624d8474c3dc414c45158a95e32107599163a2c71c4e280b4`
