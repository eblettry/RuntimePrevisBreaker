# Changelog

## [1.4.5] - 2026-12-01

### Added
- In-game menu (F4SE Menu Framework): a "This cell" section showing the cell
  you're in and whether its previs is off, with buttons to switch previs off
  for it manually or remove it from the list. Manually added cells are never
  released by the automatic re-check and show as "manual" on the Fixed cells
  page. Useful for broken previs the automatic rules don't catch, such as
  objects removed by other mods.
- "Remove this cell from the list" also excludes the cell from automatic
  detection, so a broken cell isn't simply added back on its next load. The
  Fixed cells page lists excluded cells with an "Allow" button to undo it.
  Scrapping in an excluded cell, or marking it manually, lifts the exclusion.
  Exclusions are stored in the co-save (older versions ignore them).

### Fixed
- Anniversary (1.11.x) uses new Address Library IDs for the player and the
  game's form table. The player lookup (needed by "This cell") and the form
  table lookup (used to keep fixed cells off by form ID) now use the right ID
  on each version. Previously, fixed cells were still kept off through the
  loaded-cell list, so this was mostly invisible. The log now reports at
  startup whether these lookups were found.

## [1.4.0] - 2026-11-30

### Changed
- Stricter automatic detection, to avoid switching previs off where it isn't
  needed:
  - Objects controlled by an enable parent (quest- or script-controlled) are
    ignored.
  - Outside settlements, only precombined objects that are actually deleted
    count. Merely disabled objects (which may be disabled temporarily by a
    script) only count in settlement cells, where they are almost always
    fresh scraps.
  - Fixed cells are re-checked with the same rules, so cells that were only
    listed because of such objects are released from their next load on.
- The settlement radius slider in the menu applies when you let go of it,
  instead of on every step while dragging.

## [1.3.0] - 2026-11-30

### Added
- `bIncludeInteriors` (default 1) and an "Also fix interior cells" checkbox in
  the menu. Set to 0 to leave all interior cells alone, for example where
  another mod such as Scrap Everything handles previs (The Mechanist's Lair):
  no fixes when scrapping indoors, no auto-detection, and interior cells
  already on the list get their previs back from their next load. They stay
  on the list, so turning it back on restores the previous behaviour.

## [1.2.0] - 2026-11-30

### Added
- Fixed cells are re-checked once per session when they load. If a cell is no
  longer broken (for example because a previs patch now regenerates its data),
  it is taken off the list and the game's own previs is used again from its
  next load. Cells marked because you scrapped a building that isn't part of a
  precombine are kept ("kept" in the menu), since nothing in the game data
  shows that damage.

### Changed
- Co-save format version 2 (stores the "kept" flag). Saves from 1.0/1.1 load
  fine. Saves made with 1.2.0 lose their cell list if loaded with an older
  version; cells are then simply detected again.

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
