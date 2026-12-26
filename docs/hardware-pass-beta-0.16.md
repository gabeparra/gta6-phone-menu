# Hardware Pass: Beta 0.16 (Phone Menu)

Date: 2026-12-20
Branch: `beta/r7-hud-overlay-and-timing`
Tag: `beta-0.16-phone`
Stream IPC version: `8`
Target: `PPSA38500` `01.002.001` on PS5 (port `9137`), off-screen 25 fps Remote Play capture (`Xvfb :104`).

## Scope

Beta 0.16 delivers four upgrades on top of Beta 0.15 (`0035544`):

1. **Wall-clock `script_us` deadlines for the 4 legacy timed powers:** Replaced 60 Hz frame counters (`ttl_frames()`) on `super_jump`, `never_wanted`, `no_ragdoll`, and `rainbow_car` with `uint64_t` microsecond deadlines compared against `st->script_us` (since PS5 `ScriptTickHook` runs at ~333 Hz). `rainbow_car` paints immediately on activation and steps every `0.90 s` (`rainbow_next_us`).
2. **Customizable Scaleform HUD donor overlay (`STREAM_IPC_VERSION = 8`):** Added a reusable `hud_banner_val` TextField (`12864`) after `hud_last_frame` (`12860`), preserving `hud_vals` at offset `10504` and keeping both retired scratch buffers intact across reloads. Supports 7 placements (`Top`, `Center`, `Bottom`, `Top Left`, `Top Right`, `Bottom Left`, `Bottom Right`), numeric `fontSize` (`12..88` -> 4K `36..120`), `size` (`small`/`medium`/`large`), 2-line `\n` text, `1..30 s` auto-hide, and independent `Settings > Stream Effects > In-Game Overlay` toggle.
3. **New trigger actions and aliases:** Added `hud_overlay` (`in_game_overlay`), `shoutout` (`overlay_banner`), and `random_clothes` (alias for `SP_RANDOM_OUTFIT`). Discovery (`GET /trigger/actions`) exposes 87 actions.
4. **Live map waypoint and deadline telemetry (`GET /debug`):** Added `wp_map_active`, `wp_map_x`, and `wp_map_y` read separately from the teleport state machine (`wp_active`), plus `banner` state and `legacy` remaining milliseconds (`0` off, `-1` permanent).

## Build and Reload Checks

- **Live reload `0.15 -> 0.16-debug`:** Attached in 2 s (`CaveUiBlock` 13,304 B, `StreamIpcBlock` 10,336 B, `supported=110`, `script_hook=1`).
- **Live reload `0.16-debug -> 0.16-debug` after rendering a HUD banner:** Pre-reload banner rendered (`hud_obj=0x1017f8edf0`, `hud_root_ok=1`, `hud_gen=1`, `banner.visible=true`, `font_px=76`). Reload completed in 2 s with zero crashes, same `hud_obj=0x1017f8edf0`, `hud_root_ok=1`, and post-reload banner rendered cleanly (`banner.visible=true`, `rem_ms=3199`).
- **Memory layout:** `PhoneShared` 544 B, `CaveUiBlock` 13,304 B (`hud_vals` at 10504, `hud_last_frame` at 12860, `hud_banner_val` at 12864), `StreamIpcBlock` 10,336 B.

## Live Telemetry Summary

| Check | Result | Recorded Telemetry |
| --- | --- | --- |
| Top large 2-line HUD banner | PASS | HTTP 200, `pos=0`, `font_px=96`, `visible=true` (`@Gabe sent a Rose\nSuper Jump!`), then expired `visible=false`, `rem_ms=0` |
| Bottom Left small 2-line HUD banner | PASS | HTTP 200, `pos=5`, `font_px=44`, `visible=true` (`@Tiago followed!\nBottom Left Test`), then expired `visible=false`, `rem_ms=0` |
| `hud_overlay` toggle suppression | PASS | `off_http=200` (`overlay_enabled=false`), `shoutout` returned HTTP 409 (`visible=false`), `on_http=200` (`overlay_enabled=true`) |
| Phone menu `In-Game Overlay` row | PASS | `PHONE_PAGE_STREAM` row 2 toggled `On -> Off -> On` (`overlay_seq=[true, false, true]`) |
| Tag + banner coexistence | PASS | HTTP 200, `banner.visible=true` (`@Gabe spawned\nBanshee!`) alongside `Gabe` tag (`visible=true`, `dist=13.43 m`, `sx=0.5254`, `sy=0.6118`) |
| Wall-clock `rainbow_car` (9 s) | PASS | `rainbow_ms`: `8033 -> 6999 -> 6032 -> 4049 -> 3049 -> 659 -> 26 -> 0` over 9.01 s real wall-clock time; banner auto-hid at ~4 s while paint cycling continued |
| Wall-clock `super_jump` (6 s) | PASS | `sjump_ms`: `5098 -> 4132 -> 3097 -> 2096 -> 1129 -> 94 -> 0` over 6.0 s |
| Wall-clock `no_ragdoll` (6 s) | PASS | `no_ragdoll_ms`: `5033 -> 4066 -> 3032 -> 2030 -> 1063 -> 29 -> 0` over 6.0 s |
| Wall-clock `never_wanted` (6 s standalone) | PASS | `never_wanted_ms`: `5033 -> 4032 -> 3030 -> 2030 -> 1063 -> 61 -> 0` over 6.0 s |
| `vehicle_wrap` on Banshee (47) | PASS | `stock -> chrome -> gold -> stock`, all HTTP 200, `applied=1`, `why_paint=0x81000` |
| `random_clothes` alias + Top Right banner | PASS | HTTP 200, outfit changed `0 -> 3816391977` (`model=0xfbf1dae41545b75d`), `pos=4` banner visible (`@Luna liked!\nRandom Clothes`) |
| `wp_map_active` + `tp_waypoint` | PASS | Before jump: `wp_active=0`, `wp_map_active=1`, `(90.12, 1183.66)`. Jump: HTTP 200, `523.0 m`, landed `[90.12, 1183.66, 3.02]`, walked `1.10 m` |
| Live GiftBridge Beta integration | PASS | `discoverCapabilities` returned `87` actions and `status={version:"0.16-debug", attached:true, inGameplay:true, remote:true, nametagsEnabled:true, overlayEnabled:true}`; Follow `execute()` rendered Bottom Left banner (`font_px=56`, `visible=true`); Like `execute()` (`random_clothes`) returned HTTP 200 |

Note on the first combined `wall_clock_powers` run: `never_wanted` read `0` because `never_wanted`, `no_ragdoll`, and `super_jump` were sent back-to-back with no delay, overwriting the single `cmd_seq` mailbox slot before the first tick processed it. A standalone `never_wanted` (6 s) run confirmed the full `5033 -> 61 -> 0` countdown.

## Independent Visual QA

Full report: `review_r7_v1.md` (52 contact-sheet panels, 5 native 1080p captures, 2 native 1080p crops).

| Feature | Verdict | Notes |
| --- | --- | --- |
| 00 HUD positions and expiry | PARTIAL | Top rendered and expired cleanly. Bottom Left rendered cleanly; the `BL exp +10.0s` panel still showed the card (capture offset lagged ~0.5 s behind `grab_1080()`) and cleared by `+11.1s`. |
| 00 Top & Bottom Left native crops | PASS | Crisp centered condensed text, rounded charcoal backing, rounded yellow left bar, clear size difference (`font_px` 96 vs 44). |
| 01 Phone toggle | PASS | Native captures verify green `On` to red `Off` on `In-Game Overlay` (`3 / 10`). Return to `On` verified in telemetry (`overlay_seq=[true, false, true]`). |
| 02 Tag and banner | PARTIAL | Both cards render cleanly together with zero overlap or clipping. The spawned Banshee itself was hidden behind the doorway/wall. |
| 03 Rainbow Car (9 s) | PASS | Seven distinct paint transitions spanning the full ~9 s run (`yellow-orange -> deep blue -> graphite -> cyan -> burgundy -> royal blue -> charcoal -> mint turquoise`). |
| 04 Timed powers / Never Wanted | UNCLEAR | Countdowns match wall-clock seconds, but no visual jump, collision, or wanted-star challenge was captured. |
| 06 Banshee wrap sequence | PASS | Chrome mirror silver and warm gold finishes are unmistakable. `stock` restores plain turquoise without the original twin dark racing stripes (matches `stock` clearing the wrap slot). |
| 07 Likes and follows | PARTIAL | Outfit swap and Top Right banner are clear. No car was in view to isolate `random_color`, and no separate follow event appeared in that clip. |
| 08 Waypoint teleport | PARTIAL | Clear 523.0 m relocation to Catalan Island with upright exit; foliage obscured foot contact on landing. |

## Follow-Ups

- Simultaneous minimap clearance for `Bottom Left` was not visible during the calm capture frame (minimap hidden); check during active driving.
- Verify `vehicle_wrap` `stock` expectations if preserving the original factory racing livery rather than removing the wrap item is desired.
- Recapture visual gameplay challenges for `super_jump`, `no_ragdoll`, `never_wanted`, and `random_color` if showcase footage of those effects is needed.
- Notice in `00_hud_overlay_positions`: `grab_1080()` adds ~0.5 s inside a live timing loop, so future capture scripts should log per-read wall-clock timestamps.

## Release Artifacts

- Final clean `DEBUG_HTTP=0` release ELF deployed to PS5 (`version: "0.16"`, `attached: true`, `direct_toggles: 0`, `nametags_enabled: true`, `overlay_enabled: true`, `GET /debug` returns HTTP `404`).
- 25 fps showcase clips preserved in `videos_beta_0_16/` (`00_beta_0_16_full_showcase.mp4` plus per-test MP4s).
