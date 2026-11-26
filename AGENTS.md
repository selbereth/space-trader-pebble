# space-trader

Menu-driven Elite/Dope-Wars-style trading game for Pebble (watchapp, C). Targets emery + basalt.
Goal: reach the highest net worth in 100 days (8 systems, 8 goods, loan shark, shipyard, pirates).

## Repo
- Public: https://github.com/selbereth/space-trader-pebble (branch `main`, published 2026-11-26). Commits use the GitHub noreply
  email (set in the repo config). `.gitignore` keeps out `build/`, `.lock-waf*` (holds the full shell environment,
  including session tokens), `.login.log` and `shots/`; README images are in `screenshots/`.

## Key files
- `src/c/main.c`: whole game. Generic `Screen` struct (header/count/row/select) drives every MenuLayer screen
  (hub, market, travel, shipyard, bank, encounter, confirm). Custom windows: trade (UP buy, DOWN sell, SELECT cycles
  x1/x5/x10/MAX) and scrollable message window. Tables `GOOD_*`, `SYS[]`, `UPG[]` at the top hold the balance data.
- State is one `Game g` struct saved with `persist_write_data` (key 1) on every screen appear; best score key 2.
- Build/test: `. ~/.config/pebble/env.sh; pebble build; pebble install --emulator emery`; screenshots via
  `pebble screenshot --no-open --emulator emery x.png`; buttons via `pebble emu-button click select --emulator emery`.

## Gotchas
- Docking: `finish_trip` pushes the repair (`REP_SC`) then refuel (`FUEL_SC`) prompts under the docking report,
  each only when something can be bought; `fuel_select` drops the repair prompt if fuel used up the cash.
  Shipyard rows are 0 refuel, 1 repair, then the ships.
- A `\n` in a screen header makes it two lines; use `HDR_SEP` for headers too long for the 144 px screen.
- `sc_load` swallows Back on `ENC_SC`, so Back cannot skip a pirate encounter.
- Map (`push_map`, hub row 2) draws from the `SYS` x/y values; `map_point` hardcodes their span (x 2..19, y 3..19).
- Map touch (`PBL_TOUCH`, emery) subscribes on appear only. `pebble emu-button` cannot touch: run qemu through a
  `PEBBLE_QEMU_PATH` wrapper that adds `-qmp` and send `input-send-event` abs x/y (0..32767) plus a left button.
- `vsnprintf` is unsupported by the Pebble SDK (static assert): use the `LOGF`/`SHOW_MSGF` macros built on `snprintf`.
- Windows are destroyed via `app_timer_register(0, deferred_destroy, w)` in their unload handler.
- A select handler that pops its own window must return false (the menu is gone; reloading would crash).
- Verified 2026-11-22 in the emulator (basalt + emery): hub, market, trade, travel, news message, pirate encounter.
  Not verified: economy balance over a full 100 days, shipyard/bank screens visually, game-over flow, diorite/aplite.

## Economy v3 (2026-11-22)
- Ships replace upgrade tracks (`SHIPS[]` in main.c, mirrored in `tools/sim.py`): Skiff (start), Courier (fast, range 22,
  gun 12), Hauler (cargo 50), Corvette (gun 40, shield 60), Freighter (cargo 90). Trade-in pays 70%. Net worth counts ship resale.
  Stats: C cargo, R tank range, G weapon power, S shield, H hull. Shields soak damage first and refill at each departure.
- Range is binding: a jump needs fuel = dist * eff% + cargo/8 and must fit the tank (Skiff tank 15, so far systems need a
  hop or a better ship; the Travel menu marks them with *). Heavy holds burn more fuel.
- Pirates scale with wealth (+(cargo value + cash)/1500 power up to 40, extra encounter chance for rich cargo), steal 20%
  of cash on a lost fight, 10% on a failed flee. Bribe = cash/6. Cash in the Bank is safe.
- Loan interest 2%/day (`DEBT_RATE`), savings 0.3%/day; crew wage 2 + 4*ship index per day; dock fee 15 + cargo slots.
- Economy v2 rules still apply: home-system price gradient (`GRAD` 7), price impact 2%/unit, drifting persistent prices,
  Intel screen, contraband Arms. Save layout: SAVE_VER 3 (persist keys 1 game, 2 best, 3 markets, 4 seen).
- `tools/sim.py [personas]` (run with `python3 -I`): standard 20 games = 5 personas x 4 seeds. Env overrides:
  GRAD IMPACT INTR BD DMAX. Results (2026-11-22): Courier Runner ~$74k, Greedy Merchant ~$65k, Upgrade Junkie ~$51k,
  Random Drifter ~$36k, Penny Pincher (never leaves the Skiff) ~$5k. Ranks: 2k/8k/20k/50k.
  Keep sim.py in sync with main.c when changing rules.
- Verified in the emulator (emery): hub, shipyard list, travel list, pirate screen with shields. Not verified: buying a
  ship in the app, game-over flow, basalt after v3.
