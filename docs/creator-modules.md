# Beta 0.12 creator modules

Open **Cheats > Settings > Powers (Beta)** in offline story mode. The three new pages require the script hook. Use Left or Right to choose a prop, place, slot, style or cue, then press X. All three pages work with **Allow stream** off. Hardware testing is pending.

## Remote control

**Modules & Alerts** has two independent switches. Both start off. To use GiftBridge, turn on **Allow stream** under **Stream Effects**, then enable the modules you want and refresh the action catalog. Turning off **Allow stream** resets both permissions and requests cleanup. The menu never saves permissions to disk.

| Action | Required fields in `params` | Extra permission |
| --- | --- | --- |
| `spawn_prop` | `prop` from the list below | Allow Remote Props |
| `delete_last_prop` | None | Allow Remote Props |
| `clear_props` | None | Allow Remote Props |
| `load_prop_build` | `slot` from 1 to 5 | Allow Remote Props |
| `tp_preset` | `place` from the list below | Allow Remote Teleports |
| `tp_saved_slot` | `slot` from 1 to 10 | Allow Remote Teleports |
| `banner_alert` | `text`, `style` | None |
| `play_cue` | `cue` | None |

The teleport switch also covers `skydive`, `tp_waypoint` (including `waypoint`) and `teleport_gun`. A running timed power can still receive its end event. Locking a module blocks new requests and requests cancellation of an unfinished remote build, prop or destination job in that module. It leaves local requests and previously completed operations alone. **Emergency Stop** or `clear` cancels both modules and clears tracked props. It does not rewind a completed move or erase saved slots.

`GET /actions` keeps the original seven core actions. With full support, `GET /trigger/actions` advertises 75 actions with both modules locked and 84 when both are enabled. The response sizes are 6,557 and 7,387 bytes respectively. Each action above accepts one start event. An end event never repeats it. A successful `POST /trigger` means the request was accepted. Model loading, collision checks and game execution can still fail.

```json
{"action":"spawn_prop","params":{"prop":"ramp"}}
```

```json
{"action":"banner_alert","params":{"text":"Thanks, Mia!","style":"ticker"}}
```

## Props & Ramps

Stand on dry, open ground as a story protagonist. The prop starts four metres ahead, aligned with the character. Ground placement and freezing follow creation. Leave clearance for the entire model. The ground check samples the placement point and cannot certify the full footprint.

Choose `ramp`, `bowling_ramp`, `cone`, `ball`, `dumpster`, `sofa`, `toilet`, `hay` or `flamingo`. The selection excludes explosive and oversized props whose clearance or effects cannot be controlled safely.

* Up to 12 props can be active. **Delete last prop** and **Clear props** only target this session's tracked objects. The game must still report a matching pool generation, GUID, handle, type and model. The menu never searches for a similar nearby object to delete.
* **Save build** captures the tracked items' world positions and directions in one of five numbered slots. **Load build** adds the saved items at their original positions. Stand at least 3 m away horizontally and within 100 m of every item. Clear an existing copy before rebuilding at the same site. A failed batch removes only the items it added.
* Streaming can take up to five seconds per model. If the game already accepted a creation request, cleanup waits for its result and discards a late object. The menu keeps the request storage reserved if completion never arrives. A stale or mismatched result is left untouched.
* **Delete build** removes the chosen saved slot. It leaves active objects alone. Saving to an occupied slot replaces it.

## Teleports & Maps

Choose `mansion`, `center`, `courthouse`, `opera`, `police`, `limit_tower`, `kensinger` or `prison`. These are verified entry coordinates. The menu requests collision and waits up to five seconds for a floor at the correct height and a clear vertical trace against static ground. A point inside an unavailable interior may fail this check. The player stays in place on failure.

Use **Save location**, **Go to location** and **Delete location** for ten numbered slots. Saving requires a stationary surface under a dry, on-foot protagonist. A return visit repeats the landing checks. You can only save and delete slots on the phone. Remote requests cannot supply coordinates, raw hashes, filenames or changes to permissions.

`space_drop` adds 4,000 m to the current height. It shares the project's existing temporary No Fall switch with Super Jump. It does not start a jump. Protection expires after an airborne-to-ground transition or 120 seconds, whichever happens first. Ordinary moves use a five-second limit. The separate manual switch and an active Super Jump retain their own protection. Stop ends temporary protection, so avoid using Stop midair. The drop height and move are verified in the reference. The existing No Fall setter is outside the supplied reference and its in-game behavior remains untested.

## Alerts and storage

**Test alert** previews `help` (10 seconds), `ticker` (game feed) or `update` (6 seconds). **Play cue** previews `positive`, `neutral`, `negative` or `objective`. The last one only plays a sound. Keep messages short. The text buffer holds up to 127 bytes and the menu removes HUD formatting delimiters. The original `toast` action still uses timed help.

Builds live in `/data/gta6-phone-menu/props.json` and locations in `/data/gta6-phone-menu/teleports.json`. The host writes a sibling `.tmp` file, flushes and closes it, then renames it into place. A failed replacement preserves the previous in-memory book. At startup, a malformed file moves to `.bad` and the book starts empty. A read error, failed rename or existing backup alongside another damaged file disables that book to preserve both originals.

**Hidden maps and Mission Replay are deferred.** The reference uses external IPL data and story-specific selectors. It doesn't establish an owned load and unload pair, a complete list of names and dependencies, or restoration of the original map state. No IPL action is offered on the phone or over HTTP. The reference also provides no verified way to replay a mission without risking save changes. There is no replay route. The persistent objective HUD was excluded because a global clear could overwrite a real mission prompt.

## Offline verification

Run `make test` for the host fixtures and loopback receiver. Run `make check-reference REF=/path/to/reference` with the supplied reference pair for the two offline audits. The R3 audit pins the ELF digest, checks the version, compares every disassembled instruction byte, and checks the address operands, hashes, labels and single-precision coordinates against the sources. It also verifies the factory transform, completion fields, ground and freeze arguments, HUD layouts, cue names and drop constant. The checkout supplies the title ID. The reference pair is not distributed.

The stream IPC layout is version 4. Shut down an earlier beta cleanly before changing versions. Build inspection checks both blobs for RIP-relative reads and relocations. None of these offline checks confirm live streaming, collision, cleanup or HUD timing on a console.
