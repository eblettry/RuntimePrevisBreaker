# Changelog

## [1.1.0] - 2026-11-29

### Added
- Detects [Precombine and Previs Guardian](https://www.nexusmods.com/fallout4/mods/107272).
  While it is installed, automatic detection of already-broken cells pauses,
  since Guardian deliberately keeps previs on in cells that plugins broke.
  Cells you scrap in are still fixed. New INI setting `bRespectGuardian`
  (default 1) and a matching checkbox in the in-game menu to override it.

## [1.0.0] - 2026-11-29

First release. Tested on Fallout 4 Anniversary 1.11.221.

### Features
- Switches previs off for a cell when you scrap a building or static object in
  workshop mode (`iScrapMode`: off / precombined objects only / any building).
- Detects cells whose precombines were already broken (a precombined object is
  disabled or deleted) as they load, and switches previs off there too.
- Optional settlements-only mode: auto-detection only in cells with a workbench
  or within `iSettlementRadius` cells of one.
- Fixes persist: previs is switched off again whenever those cells reload, and
  the list of cells is stored in the F4SE co-save.
- Optional in-game settings page through F4SE Menu Framework, including a
  "Forget all fixed cells" button and a list of fixed cells. Without the
  framework, everything is configured in `RuntimePrevisBreaker.ini`.
- One DLL for Old-Gen 1.10.163, Next-Gen 1.10.984 and Anniversary 1.11.x
  (Old-Gen and Next-Gen untested).
- Debug symbols ship as a separate download.

### Development history (pre-release builds)
- 0.9.0: in-game settings page (F4SE Menu Framework).
- 0.8.0: renamed from Previs Probe; settlements-only mode; reset option; short
  log by default.
- 0.7.1: look cells up live in the game's form table every frame instead of
  caching pointers (0.7 could write into freed cell memory).
- 0.7: Old-Gen fallbacks (no per-frame task on F4SE 0.6.x, player-cell
  auto-detection).
- 0.6: the fix: per-cell previs off, re-applied on reload, co-save, auto-detection.
- 0.5: experiment confirming that clearing a cell's previs data removes the
  flicker.
- 0.1 to 0.4: read-only research builds that found how the engine records
  precombine membership (`CellCombinedRefs`) and previs data per cell.
