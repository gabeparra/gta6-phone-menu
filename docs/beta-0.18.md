# Phone Menu Beta 0.18

## Quiet Never Wanted Cleanup

- Extracted wanted command and Never Wanted logic into `src/cave_wanted.h` and stored `never_wanted_saved_max` and `never_wanted_next_clear_us` inside existing alignment gaps of `StreamIpcBlock` so IPC v8 offsets (`garage` at `6576`, `props` at `6720`, `hud_vals` at `10504`, `hud_last_frame` at `12860`, `hud_banner_val` at `12864`, total `10336` bytes) remain byte-identical.
- Enabling `never_wanted` saves the prior max wanted cap, clamps max wanted to `0`, and invokes `clear_wanted_full` once on activation (not on re-extensions).
- Periodic ticks while `never_wanted` is active keep max wanted clamped quietly and only invoke `clear_wanted_full` when an active wanted incident is detected via `GTA6_NAT_CLEAR_WANTED_FAST` or the incident pool, throttled by a 1.5 s wall-clock cooldown so repeated "Heat cleared" game notifications never stack.
- Expiry, explicit disable, `clear_legacy`, and setting a positive wanted star level restore the saved max wanted cap cleanly.
- Explicit one-shot `clear_wanted` continues to clear immediately.

## Build and Verification

- `make clean test` (GCC): PASS (14 C suites + 9 Python tests, including `test_cave_r6`: 3,800 checks, IPC `544 / 13304 / 10336` bytes, and new `never_wanted` quiet-suppression, incident-pool, cooldown, and cap-restore tests in `test_cave_powers.c`).
- `make clean test CC=clang SANITIZE=1`: PASS.
- `tests/check_sandbox_reference.py` and `tests/check_r3_reference.py`: PASS (`773,351` text bytes matched).
- `make clean all inspect` (`VERSION=0.18`, `DEBUG_HTTP=0`): PASS (`boot_cave.bin` 144 B, `game_cave.bin` 52,633 B / `0xCD99`, 8,807 B headroom below `0xF000`, 0 RIP reads, 0 relocations, `gta6-phone-menu.elf` 1,020,984 B).

## Live PS5 0.18 and GiftBridge Desktop Beta 0.18 Verification

- Deployed clean `0.18` release ELF to PS5 (port `9137`): `GET /status` reported `version: "0.18"`, `attached: true`, `in_gameplay: true`, `nametags_enabled: true`, `overlay_enabled: true`; `GET /debug` returned HTTP `404`.
- Enabled **Allow stream** live via the PS5 phone menu (`Cheats > Settings > Stream Effects`).
- Verified GiftBridge Desktop Beta 0.18 (`b3f6282`) live against PS5 `0.18`:
  - `POST /api/target/capabilities` discovered 78/78 actions with 100% `labelPt` coverage (`Nivel de procurado`, `Nunca procurado`, `Carro arco-iris`, `Mensagem na tela`) and live receiver status.
  - `missingReceiverActions` flagged a test stale action ID against the live PS5 catalog while passing real IDs.
  - `/ws/overlay` (`giftbridge.menu`) delivered `Comandos da live` in `pt-BR` with Portuguese receiver labels.
  - `POST /api/receiver/control` toggled `nametags` (`false -> true`) and `overlay` (`false -> true`) live on PS5 (`HTTP 200`).
  - Independent visual QA (`review_r9_v1.md`) confirmed legible Top Right `pt-BR` in-game overlays (`@DemoViewer começou a seguir` and `@TiagoBR enviou uma DM` above `Mensagem na tela`), **0 lit stars and 0 stacked "Heat cleared" notifications** across `+1.2s`, `+3.5s`, and `+6.0s` of `never_wanted`, clean max-wanted restoration (2 bright stars after the 8 s window), and clean explicit `clear_wanted` back to 0 stars.
  - 25 fps clip preserved at `beta_0_18_live_pass.mp4`.
