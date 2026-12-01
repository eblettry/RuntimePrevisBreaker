# Runtime Previs Breaker

An F4SE plugin for Fallout 4 that fixes the **flickering, disappearing buildings
and see-through holes** you get after scrapping settlement objects.

## The problem

Fallout 4 speeds up rendering with two kinds of precomputed data:

- **Precombines**: many static objects merged into one mesh.
- **Previs**: per-cell data saying what can be seen from where, so hidden
  things are not drawn.

Both are built by Bethesda's tools and never updated while you play. When you
scrap an object that was part of a precombine (with Scrap Everything, for
example), or a building previs counted on, that data goes stale. The game keeps
hiding things that should now be visible: flickering, vanishing buildings, holes.

The usual fix is a "previs breaker" patch made in xEdit, or regenerating
previs with the Creation Kit. Both are done offline, per load order.

## What this plugin does

It switches previs off **only in the cells that need it, while you play**:

- **When you scrap** a building/static object in workshop mode, that cell's
  previs is switched off.
- **Cells that were already broken** (a precombined object in them was
  deleted, i.e. scrapped or removed by a mod) are detected automatically as they
  load. Quest/script-controlled objects (enable parents) are ignored, and
  objects that are only disabled count only in settlements. Optionally only in
  settlements entirely.
- **It stays fixed**: previs is switched off again every time those cells
  reload, and the list of cells is stored in the F4SE co-save, so it survives
  quitting the game.
- **It notices when a cell gets fixed properly**: each session, listed cells
  are re-checked as they load. If one isn't broken anymore (for example, you
  installed a previs patch for it), it's taken off the list and gets its previs
  back. Cells where you scrapped a building that isn't part of a precombine are
  kept, because nothing in the game data shows that damage.

Every other cell keeps previs. Removing the plugin is safe: the game simply
uses its normal previs again.

## Cost

Cells with previs off lose that culling, so they render somewhat slower.
Settlements are usually fairly open, so the difference there tends to be small.
If you want to limit it, turn on `bSettlementsOnly`.

## Requirements

- [F4SE](https://f4se.silverlock.org/) for your game version
- [Address Library for F4SE Plugins](https://www.nexusmods.com/fallout4/mods/47327) for your game version
- Optional: [F4SE Menu Framework](https://www.nexusmods.com/fallout4/mods/105090) for an in-game settings page

## Supported game versions

One DLL for all non-VR versions:

| Game | Status |
|---|---|
| Anniversary 1.11.x | Tested on 1.11.221 |
| Next-Gen 1.10.984 | Should work, untested |
| Old-Gen 1.10.163 | Should work, untested. Auto-detection only checks the cell you are standing in, and fixes are re-applied from a 200 ms task instead of every frame |

If you play on Old-Gen or Next-Gen, reports are very welcome: open an issue
with your `RuntimePrevisBreaker.log`, whether or not everything worked.

## Download

Get the latest `RuntimePrevisBreaker-<version>.zip` from the
[Releases page](https://github.com/eblettry/RuntimePrevisBreaker/releases).

## Install

Install with your mod manager, or copy `F4SE/Plugins/RuntimePrevisBreaker.dll`
and `RuntimePrevisBreaker.ini` into `Data/F4SE/Plugins/`.

## Settings

With [F4SE Menu Framework](https://www.nexusmods.com/fallout4/mods/105090)
installed, open its menu and go to **Runtime Previs Breaker**. The **Settings**
page shows the cell you're in, with buttons to switch previs off for it
manually (kept until you remove it) or take it off the list, which also
excludes it from automatic detection (undo on the Fixed cells page), plus every option
below and a **Forget all fixed cells** button, and
**Fixed cells** lists the cells that currently have previs off. Changes apply
immediately and are written to the INI. Without the framework, edit the INI.


`Data/F4SE/Plugins/RuntimePrevisBreaker.ini`:

| Setting | Default | Meaning |
|---|---|---|
| `iScrapMode` | 2 | 0 = off, 1 = only precombined objects, 2 = any building/static object |
| `bAutoDetectBrokenCells` | 1 | Fix cells that were already broken as they load |
| `bSettlementsOnly` | 0 | Only auto-detect in cells with a workbench or near one |
| `iSettlementRadius` | 2 | How many cells around a workbench count as the settlement |
| `bIncludeInteriors` | 1 | 0 = leave all interior cells alone |
| `bRespectGuardian` | 1 | Pause auto-detection while Precombine and Previs Guardian is installed |
| `bResetFixedCells` | 0 | One time: forget the cells stored in your save |
| `bVerbose` | 0 | Detailed research log |

## Troubleshooting crashes

If you think this plugin caused a crash, send two files: the crash logger's log
(Buffout 4 / Addictol) and `RuntimePrevisBreaker.log`. Its `FIX:` lines show
which cells had previs switched off right before the crash.

The optional **DebugSymbols** download (`RuntimePrevisBreaker.pdb`, placed next
to the DLL) lets crash loggers name this plugin's functions in their reports.
It is not needed to play.

## Precombine and Previs Guardian

[Precombine and Previs Guardian](https://www.nexusmods.com/fallout4/mods/107272)
takes the opposite approach: it stops the game from switching precombines and
previs off when a plugin breaks them, keeping performance. If it is installed,
this plugin detects it and pauses automatic detection, so it won't switch previs
off in the cells Guardian is protecting. Cells you scrap in are still fixed.
Set `bRespectGuardian=0` (or untick it in the menu) to auto-detect anyway.
Cells fixed before Guardian was installed stay fixed until you use
"Forget all fixed cells".

## Log

`Documents/My Games/Fallout4/F4SE/RuntimePrevisBreaker.log`. Every cell that
gets its previs switched off has a `FIX:` line saying why.

## How it works

Each cell keeps a table of which objects belong to its precombines (the
`CellCombinedRefs` extra data) and a pointer to its loaded previs data. The
plugin listens for workshop scrap events, checks the table, and clears the
previs pointer for affected cells. The old data is not freed, since the
renderer may still be using it. All game memory is read through guarded reads,
and the only write is that one pointer, on cells looked up live in the game's
form table.

## Building

GitHub Actions builds the DLL on every push (Actions tab, artifact
`RuntimePrevisBreaker`). Pushing a tag like `v1.0.1` also publishes a GitHub
release with the zips and that version's CHANGELOG section. Locally, with Visual Studio 2022:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

## License

MIT, see [LICENSE](LICENSE). `third_party/` has its own terms.

## Credits

The optional in-game menu uses the consumer header of
[F4SE Menu Framework](https://github.com/DCCStudios/F4SEMenuFramework).
Structure layouts and Address Library IDs come from
[CommonLibF4 (alandtse)](https://github.com/alandtse/CommonLibF4) and
[CommonLibF4 (libxse)](https://github.com/libxse/commonlibf4).
F4SE interface definitions follow [F4SE](https://github.com/ianpatt/f4se).
