# Hardware Pass: Beta 0.17 (Polish & Driving HUD Clearance)

Date: 2026-12-20
Branch: `beta/r8-polish`
Tag: `beta-0.17-phone`
Stream IPC version: `8`
Target: `PPSA38500` `01.002.001` on PS5 (port `9137`), off-screen 25 fps Remote Play capture (`Xvfb :106`).

## Scope

Beta 0.17 addresses the Beta 0.16 visual QA follow-ups:

1. **Factory vehicle wrap preservation (`src/cave_garage.h`, `src/cave_powers.h`):** Stopped `start_power()` from clearing `SP_VEHICLE_WRAP`'s saved wrap hash and updated `wrap_vehicle()` to record the vehicle's original non-chrome/non-gold wrap per vehicle GUID so `stock` restores valid original factory wraps without leaking saved state across different vehicles.
2. **Raised `Bottom Left` HUD overlay clearance (`src/ps5_stream_world.c`):** Moved `HUD_POS_BOTTOM_LEFT` to `y = 2160 - 620 - height` (clamped at `y >= 96`), giving ~310 px clearance at 1080p above the active driving minimap and district text.
3. **Action-clip verification:** Live-tested `Bottom Left` clearance while driving with minimap visible, 3 visible `random_color` swaps, `super_jump` launch, `wanted` -> `never_wanted` star clearing, and live GiftBridge Desktop Beta 0.17 integration (`POST /api/receiver/control`, `DM` webhook -> `shoutout`, `Test in-game overlay`).

## Build and Verification

- `make clean test` (GCC): PASS (14 C suites + 9 Python suites; `test_cave_sandbox`: 1,484 checks, `test_ps5_stream_world`: 1,636 checks).
- `make clean test CC=clang SANITIZE=1`: PASS.
- `tests/check_r3_reference.py`: PASS (773,351 text bytes matched).
- `make clean all inspect` (`DEBUG_HTTP=0`, `VERSION=0.17`): PASS (`boot_cave.bin` 144 B, `game_cave.bin` 51,922 B / `0xCAD2`, 9,518 B headroom below `0xF000`, 0 RIP reads, 0 relocations, `gta6-phone-menu.elf` 1,020,808 B).
- Clean `0.17` release ELF deployed on PS5: `GET /status` reports `"version":"0.17"`, `"attached":true`, `"direct_toggles":0`, `"nametags_enabled":true`, `"overlay_enabled":true`; `GET /debug` returns HTTP `404`.

## Independent Visual QA

Full report: `review_r8_v1.md` (5 contact sheets + 7 native 1080p captures; **4 PASS, 1 PARTIAL, 0 FAIL**).

| Check | Verdict | Visual and Telemetry Findings |
| --- | --- | --- |
| 00 Factory wrap restore | **PASS** | `chrome` -> `gold` -> `stock` all HTTP 200 (`applied=1`); `stock` matched the original teal finish cleanly (the vehicle already had `saved=0` with no stripes visible beforehand; unit tests in `test_cave_sandbox.c` verify non-zero factory wrap restoration and cross-vehicle isolation). |
| 01 Bottom Left minimap clearance | **PASS** | Active driving minimap visible with **114 px clearance** below the raised Bottom Left card (`@Gabe driving!\nMinimap Clearance`, `font_px=56`, `pos=5`), zero overlap, clean auto-expiry (`visible=false`, `rem_ms=0`). |
| 02 Random car color | **PASS** | Three distinct live paint swaps (`why_paint=0x10008`) with matching numbered Top Right cards (`#1`, `#2`, `#3`). |
| 03 Super Jump action | **PARTIAL** | Recorded `1.41 m` vertical rise (`z: 2.18 -> 3.59`), safe landing, zero Wasted screen, exact 6.0 s wall-clock countdown (`5734 -> 0`); full 12 m airborne arc remains unverified visually. |
| 04 Wanted -> Never Wanted | **PASS** | Two illuminated wanted stars (`native_wanted_2stars.png`) visibly cleared to zero (`native_never_wanted_cleared.png`) with 6.0 s wall-clock hold (`5600 -> 93`). |

## Live GiftBridge Desktop Beta 0.17 Integration

Verified live against `0.17-debug` via `server/app.ts` (`POST /api/receiver/control`, `POST /api/overlay/test-game`, and `POST /api/webhooks/tiktok`):

- Safe demo refused `POST /api/receiver/control` with HTTP `409`.
- Live `status` returned `version: "0.17-debug"`, `attached: true`, `inGameplay: true`, `remote: true`, `nametagsEnabled: true`, `overlayEnabled: true`.
- Live `nametags` (`false -> true`) and `overlay` (`false -> true`) toggles and `clear` returned HTTP `200` and updated PS5 state immediately.
- Live `Test in-game overlay` and live `DM` webhook (`@GabeDM sent a DM\nDM Shoutout`) both rendered live Bottom Left banners (`pos=5`, `font_px=56`, `visible=true`).

## Notes for Future Polish

- Reviewers noted up to five duplicate game "Heat cleared" notifications appearing while `never_wanted` periodically re-runs `clear_wanted_full` during its active window; throttling `clear_wanted_full` only when wanted level > 0 is a clean future polish item.
- 25 fps showcase clips preserved in `videos_beta_0_17/` (`00_beta_0_17_polish_showcase.mp4` plus per-test MP4s).
