# Creator Modules

Open **Cheats > Settings > Powers (Beta)** in offline story mode. The three creator pages (**Props & Ramps**, **Teleports & Maps**, and **Modules & Alerts**) require the script hook. Use Left or Right to choose a prop, place, slot, style, or cue, then press Cross. All three pages work locally on the phone with **Allow stream** off.

## Remote control

**Modules & Alerts** has two independent remote switches. Both start off. To allow remote props or teleports from a local HTTP client, turn on **Allow stream** under **Stream Effects**, enable the modules you want, and refresh `GET /trigger/actions`. Turning off **Allow stream** resets both permissions and requests cleanup. The menu never saves permissions to disk.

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

The teleport switch also gates `skydive`, `tp_waypoint` (including `waypoint`), and `teleport_gun`. Locking a module blocks new remote requests and cancels any unfinished remote build, prop, or destination job in that module while leaving local phone actions and already completed operations alone. **Emergency Stop** or `clear` cancels both modules and clears tracked props without erasing saved slots.

`GET /actions` keeps the original seven core actions. With the script hook active, `GET /trigger/actions` advertises 78 actions with both creator switches locked and 87 when both are enabled.

```json
{"action":"spawn_prop","params":{"prop":"ramp"}}
```

```json
{"action":"banner_alert","params":{"text":"Thanks, Mia!","style":"ticker"}}
```

## Props & Ramps

Stand on dry, open ground as a story protagonist. The prop spawns four metres ahead, aligned with the character, then settles on the ground and freezes. Leave clearance around the player for the full model footprint.

Choose `ramp`, `bowling_ramp`, `cone`, `ball`, `dumpster`, `sofa`, `toilet`, `hay`, or `flamingo`.

- Up to 12 props can be active at once. **Delete last prop** and **Clear props** only target objects spawned and tracked in the current session.
- **Save build** captures tracked items' world positions and directions into one of five numbered slots. **Load build** places saved items at their original positions when you are at least 3 m away horizontally and within 100 m of each item.
- **Delete build** removes the chosen saved slot while leaving active objects untouched. Saving to an occupied slot replaces it.

## Teleports & Maps

Choose `mansion`, `center`, `courthouse`, `opera`, `police`, `limit_tower`, `kensinger`, or `prison`. The menu streams collision and checks for a valid floor before moving the player; if ground probing fails, the player stays put.

Use **Save location**, **Go to location**, and **Delete location** for ten numbered slots. Saving requires a stationary surface under a dry, on-foot protagonist. Slots can only be saved or deleted from the phone, never over HTTP.

`space_drop` adds 4,000 m to the current height and shares temporary No Fall protection with Super Jump until landing or 120 seconds elapse.

## Alerts and storage

**Test alert** previews `help` (10 seconds), `ticker` (game feed), or `update` (6 seconds). **Play cue** previews `positive`, `neutral`, `negative`, or `objective`. Keep messages short (up to 127 bytes; HUD formatting delimiters are stripped).

Builds live in `/data/gta6-phone-menu/props.json` and locations in `/data/gta6-phone-menu/teleports.json`. Writes use atomic sibling `.tmp` files and renames. A malformed file at startup is moved aside to `.bad` so existing data is preserved.

## Offline tests

Run `make test` for the host C and Python test suites. Stream IPC uses version 8; shut down an older payload (`PUT /shutdown`) before hot-reloading a newer build.
