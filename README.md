# Previs Probe (research build 0.5)

An F4SE plugin that **watches** what happens to precombines and previs when you
scrap settlement objects, and writes it all to a log. It changes nothing in the
game. Its job is to answer the questions a real fix depends on:

1. Can a scrapped object be identified as part of a precombine at runtime?
2. Where does the engine keep track of that (cell extra data? node tree?)
3. What does the cell's previs/precombine state look like before and after?

The logs it produces are the input for the next step: a plugin that turns
previs/precombines off for just the affected cell.

## Supported game versions

One DLL for all non-VR versions:

| Game | F4SE | Address Library file |
|---|---|---|
| Old-Gen 1.10.163 | 0.6.23 | `version-1-10-163-0.bin` |
| Next-Gen 1.10.984 | 0.7.x | `version-1-10-984-0.bin` |
| Anniversary 1.11.x | 0.7.x | `version-1-11-xxx-0.bin` |

The plugin reads the game version from `Fallout4.exe` and loads the matching
Address Library file, so you only need the right Address Library installed.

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

## Experiment: per-cell previs off (opt-in)

`Data/F4SE/Plugins/PrevisProbe.ini` has `bDisablePrevisOnScrap=0`. Set it to `1`
and the plugin will, when you scrap an object that belongs to a precombine,
clear that cell's visibility (previs) data so the renderer stops hiding objects
based on stale data. This is the first feature that changes game memory:
back up your save before trying it. The log says `EXPERIMENT: ...` each time
it acts.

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
