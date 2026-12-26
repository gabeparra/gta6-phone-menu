# GTA VI Phone Menu notices

This is a free, unofficial fan project for offline story mode. It isn't affiliated with or endorsed by Rockstar Games, Take-Two Interactive, Sony Interactive Entertainment or Microsoft.

I recommend using your own copy of the game, staying out of online and multiplayer sessions and backing up your saves. Unauthorized software can violate your console's terms and put access to online services at risk. The menu comes without a warranty.

## Source and binary licenses

My original menu code, including the C sources and headers, is available under the [MIT license](LICENSE). The PS5 executable statically links `crt1.o` from [ps5-payload-dev/sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50). The [runtime](https://github.com/ps5-payload-dev/sdk/tree/4122b714c7e7a9449d403812b9d640bf7a55af3f/crt) is licensed under GPL version 3 or later. I found no linking exception.

Runtime copyright (C) 2023, 2024, 2025, 2026 John Törnblom. Parts copyright (C) 2026 John Törnblom, idlesauce and sleirsgoevy.

The combined `gta6-phone-menu.elf` is distributed under the [GNU General Public License version 3](COPYING.GPLv3). The built-in vehicle list is compiled from the model data described below.

## Corresponding Source

For a GPLv3 download, provide `gta6-phone-menu-source.tar.gz` alongside the matching ELF at no extra charge. Keep it available for as long as you offer that download. The archive contains the menu source, tests, build scripts, license files and the full SDK source under `.toolchain/`. Run `make source` in the same checkout used for the ELF to create it. The archive doesn't include the game or console software.

The reference build uses [SDK v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50) at commit [`4122b714c7e7a9449d403812b9d640bf7a55af3f`](https://github.com/ps5-payload-dev/sdk/commit/4122b714c7e7a9449d403812b9d640bf7a55af3f).

| SDK input | SHA-256 |
| --- | --- |
| [Prebuilt SDK ZIP](https://github.com/ps5-payload-dev/sdk/releases/download/v0.50/ps5-payload-sdk.zip) | `2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2` |
| [SDK source archive](https://github.com/ps5-payload-dev/sdk/archive/4122b714c7e7a9449d403812b9d640bf7a55af3f.tar.gz) | `8c89615413d5d39624d8474c3dc414c45158a95e32107599163a2c71c4e280b4` |

After unpacking the menu source, run `PS5_PAYLOAD_SDK="$PWD/.toolchain/ps5-payload-sdk" make test ps5 inspect` in `gta6-phone-menu/` to use the SDK ZIP. With the [SDK build prerequisites](https://github.com/ps5-payload-dev/sdk/tree/4122b714c7e7a9449d403812b9d640bf7a55af3f#prerequisites) installed, you can build the C runtime from the bundled source instead. Start in a fresh copy of the unpacked folder.

```sh
tar -xzf .toolchain/sdk-4122b714c7e7a9449d403812b9d640bf7a55af3f.tar.gz
make -C sdk-4122b714c7e7a9449d403812b9d640bf7a55af3f DESTDIR="$PWD/local-sdk" install
PS5_PAYLOAD_SDK="$PWD/local-sdk" make test ps5 inspect
```

Compiler versions and build paths can change the resulting bytes. The license texts and notices are readable with `readelf -p .license -p .kerosene -p .physique -p .gpl3 -p .notices build/gta6-phone-menu.elf`.

## Game and screenshots

The screenshots are cropped from my own PS5 gameplay. The game artwork, interface and trademarks belong to their respective owners. The menu's licenses don't grant rights to the game or its imagery.

## Cheats icon

The Cheats app uses Lucide's [wand-sparkles](https://lucide.dev/icons/wand-sparkles) icon. I redrew its strokes as filled polygons for the phone. The following [Lucide license](https://lucide.dev/license) applies to the icon.

```text
ISC License

Copyright (c) 2026 Lucide Icons and Contributors

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
```

## Flying Cars

The [Flying Cars](https://github.com/gabeparra/gta6-flying-cars) controller, physics, native effects, tests and related code use the same [MIT license](LICENSE) as the menu. The original flight model takes inspiration from the classic RIPAZHA cheat. It calculates lift, drag, thrust and steering from the car's movement and controller input. Thanks to [VI-Patch](https://github.com/ZiZc3/VI-Patch), [vice-suite](https://github.com/voidgrain/vice-suite), [basic-menu-src](https://github.com/insertwhatever/basic-menu-src) and [Kuroosh](https://github.com/Kuroosh/vice-mod-menu-ps5) for the game address references, and [ragetools](https://github.com/ragetools/vi-data) for the airport boundary data.

## Physique

Special thanks to **[sweetbellly](https://github.com/sweetbellly)** for creating [Heavy Weight](https://github.com/sweetbellly/heavy-weight-kerosene) for Kerosene. Their mod adds ten weight stages for Jason and Lucia and inspired **Fat Presets** on PS5.

The built-in Physique probe, controls and tests carry the [Physique MIT notice](LICENSE.Physique). The control definitions also carry the [Kerosene MIT notice](LICENSE.Kerosene). Physique defines six presets from Lean to Ultra. Stock restores the original values. The PS5 menu and add-on don't include Heavy Weight's code, preset files or face data.

Thanks to **KLVS and Z-ROX** for mapping the game's body controls and to **Modmee** for building the [Modmee Character Editor](https://github.com/Modmee/modmee-character-editor) on that research. [Heavy Weight's credits](https://github.com/sweetbellly/heavy-weight-kerosene/blob/main/CREDITS.txt) explain how their work reached the mod.

Physique and the phone use the 36 control IDs and six groups from [Kerosene's Body Shape menu](https://github.com/ACDevkit/Kerosene/blob/main/src/bodyshape.cpp) by ACDevkit and the Kerosene contributors. [SixNG by holdmysocks](https://github.com/holdmysocks/SixNG) helped identify the game's control names and inputs. [Save Garage by NotHGM](https://github.com/NotHGM/save-garage) documented Jason's presets, and [bemfavivaEC807E52's PS5 tools](https://github.com/bemfavivaEC807E52/gtavi-ps5-qol-payloads) documented the wardrobe catalog.

### Kerosene license

```text
MIT License

Copyright (c) 2026 ACDevkit and the Kerosene contributors (https://github.com/ACDevkit/Kerosene, https://kerosene.gg)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Research and thanks

The PS5 modding community made this project possible. I'm grateful to everyone who documented the game, shared tools and tested their work.

- [voidgrain/vice-suite](https://github.com/voidgrain/vice-suite) and [XeMo/basic-menu-src](https://github.com/insertwhatever/basic-menu-src) helped me understand the engine, vehicle spawning and the locations of game functions. Their work gave me a starting point for testing the phone's integration.
- [ZiZc3/VI-Patch](https://github.com/ZiZc3/VI-Patch) documented memory access, color filter settings and how to adjust patches while the game is running.
- [Eizovoid/gta-vi-ps5-patches](https://github.com/Eizovoid/gta-vi-ps5-patches) helped locate the cheat save lock and made it possible to recognize patches the player already has enabled.
- OpenLeonidaLoader's research into the Scaleform movie registry and `OnAcquire` helped me put Cheats on the game's own phone.
- [ScriptHook VI NativeDB](https://github.com/modpapi/scripthook-vi) ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)), via the [ViceHook 0.9.0 SDK](https://github.com/0x000NULL/vicehook/blob/v0.9.0/sdk/inc/natives.h), helped identify the pedestrian native IDs. The PS5 handler addresses and RELAX argument layout were checked in offline story mode. No SDK wrappers or game code are included.
- [ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk) provides the toolchain, C runtime and console APIs the menu relies on.
- [ragetools/vi-natives](https://github.com/ragetools/vi-natives) helped identify the game's model queries. [rage.tools](https://github.com/ragetools/rage.tools/tree/e3bc029af38ec8face86e20747595e8d213f22ec) provided filename spellings to check against the game's hashes.

## Vehicle data

I read the model registry in my own PS5 copy of GTA VI (`PPSA38500`, update `01.002.001`) in story mode. I recorded each vehicle's 64-bit model key, 32-bit name hash, type, class and seat count. All 327 keys resolved back to active vehicle records. The game stores hashed IDs here. I checked candidate model spellings from the rage.tools filename index against both hashes, then formatted the matching IDs for the phone.

The [build script](scripts/vehicle_catalog.py) checks every spelling in [the model data](data/vehicles.csv) with both Jenkins one-at-a-time and MurmurHash3. It groups the models by type and class and sorts the result by model ID. I left out nine rail entries, 65 other models reporting zero seats and two inflatables. A model lookup doesn't test whether the vehicle will spawn at a particular location.

The 251 entries, 14 menu groups and their ordering were built independently of the old catalog. No code, vehicle table or display text from Vice Suite or basic-menu-src was used to build this catalog. There are no game archives, memory dumps or third-party catalog files in the download.
