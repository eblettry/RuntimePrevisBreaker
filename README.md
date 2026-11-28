# Previs Probe 0.7.1

An F4SE plugin that fixes the flickering, disappearing buildings and holes you
get after scrapping settlement objects that previs/precombines depended on.
It does this by switching previs off for only the affected cells (see
"The fix" below). It also logs what it finds, which is how the fix was
worked out.

## Supported game versions

One DLL for all non-VR versions:

| Game | F4SE | Address Library file |
|---|---|---|
| Old-Gen 1.10.163 | 0.6.23 | `version-1-10-163-0.bin` |
| Next-Gen 1.10.984 | 0.7.x | `version-1-10-984-0.bin` |
| Anniversary 1.11.x | 0.7.x | `version-1-11-xxx-0.bin` |

The plugin reads the game version from `Fallout4.exe` and loads the matching
Address Library file, so you only need the right Address Library installed.

Tested on Anniversary 1.11.221. On Old-Gen the fix uses fallbacks: fixed cells
are re-applied from a 200 ms main-thread task (F4SE 0.6.x has no per-frame
task), and auto-detection of already-broken cells only checks the cell you are
standing in (the Old-Gen address of the loaded-cell list is not known).

## Requirements

- F4SE for your game version
- [Address Library for F4SE Plugins](https://www.nexusmods.com/fallout4/mods/47327) for your game version

## Install

Put `PrevisProbe.dll` in `Data/F4SE/Plugins/` (or install the zip with your mod manager).

## How to test

1. Start the game and load a save near a settlement with precombines, e.g. Sanctuary.
2. Check that `Documents/My Games/Fallout4/F4SE/PrevisProbe.log` contains
   `registered ...` lines and `ready.`
3. Go to the workbench and **enter workshop mode** (the plugin takes its
   "before" snapshot of the workshop's cell at this point).
4. Scrap a few things:
   - something vanilla-scrappable (a dead tree, a car, trash)
   - if you use Scrap Everything or similar, a **wall, fence or building piece**
     that causes previs problems when scrapped
5. Note which objects caused flicker or holes, if any.
6. Quit and send the log, along with your notes from step 5.

## The fix: per-cell previs off

Scrapping objects that were part of a precombine (or buildings that previs
counted as walls) leaves the cell's previs data out of date, so the game hides
things it should draw: flickering, disappearing buildings, holes. PrevisProbe
switches previs off for just the affected cell:

- when you scrap a building/static object in workshop mode (`iScrapMode`),
- for cells that were already broken before you installed it (`bAutoDetectBrokenCells`),
- again every time those cells reload, and the list of cells is stored in the
  F4SE co-save so it survives quitting the game.

Cost: those cells lose previs culling, so they render a little slower. Every
other cell keeps previs. Settings are in `Data/F4SE/Plugins/PrevisProbe.ini`.
The log shows a `FIX:` line each time a cell is changed.

## What to look for in the log

- `>>> LIKELY PRECOMBINED`: the object had no 3D of its own before scrapping,
  which means it was drawn as part of a combined mesh.
- `CellCombinedRefs: ref POINTER/FORMID found`: the cell's extra data lists
  this reference. That would be the hook for detecting breakage.
- `preCombined[...]` / `combinedObjects ... children=`: the cell's combined
  geometry. Compare these before (workshop entry) and after a scrap.

## Building

GitHub Actions builds the DLL on every push (see the Actions tab, artifact
`PrevisProbe`). Locally: Visual Studio 2022 with C++, then

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

## Credits

Structure layouts and Address Library IDs come from
[CommonLibF4](https://github.com/alandtse/CommonLibF4) (MIT) and
[libxse/commonlibf4](https://github.com/libxse/commonlibf4).
