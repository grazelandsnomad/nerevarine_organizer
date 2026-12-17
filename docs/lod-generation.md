# Generating LODs for Skyrim SE/AE from the organizer

Distant object LOD for Skyrim Special/Anniversary Edition is made by
**DynDOLOD 3**: TexGen first (object LOD textures and tree billboards), then
DynDOLOD itself (the LOD meshes and the `DynDOLOD.esm` / `DynDOLOD.esp` /
`Occlusion.esp` plugins). Both are Windows programs that read the game's
`Data/` folder and write a mod folder. On Linux they run under Proton inside
the game's own Steam prefix. The organizer runs that sequence for you and does
the bookkeeping around it.

## What you need

- **DynDOLOD 3** unpacked somewhere (the folder holding `TexGenx64.exe` and
  `DynDOLODx64.exe`). Download it from its author's site; the organizer never
  bundles it.
- **DynDOLOD Resources SE 3** installed and enabled, and if you use **DynDOLOD
  DLL NG and Scripts 3**, that row below Resources so its scripts win.
- The game started through Steam at least once, so Proton has made its prefix.
- The list **deployed** (Tools runs the deploy for you when it is stale).

## Tools > Generate LODs

The same wizard sits on the toolbar as **▲ LODs**, right of the Separator button,
for the games DynDOLOD knows. The button is enabled while the LODs are missing or
stale for this list and grey, with the reason in its tooltip, while they are
current. "Current" means the enabled mods and the load order are what they were
when the wizard last finished; the wizard's own output rows do not count. Tick,
untick, reinstall or reorder anything and the button comes back; untick or lose
`DynDOLOD_Output` and it reads as never generated.

1. **Pre-flight.** The organizer checks the tool folder, the two DynDOLOD mods,
   two full tree overhauls both active, the game running, and whether the list
   is deployed. It also reads the game's own master files (`Update.esm`,
   `Dawnguard.esm`, `HearthFires.esm`, `Dragonborn.esm` and the Creation Club
   plugins listed in `Skyrim.ccc`) for the deletions DynDOLOD stops on. Each
   finding comes with its fix: enable the row, move it below, deploy, pick the
   folder. The report is re-run after every fix.
2. **TexGen** runs in its own window; let it finish and close it. Its output
   folder `TexGen_Output` in your mod library becomes a row at the bottom of
   the list, enabled, and is deployed at once: DynDOLOD reads it from `Data/`.
3. **DynDOLOD** runs the same way (around an hour on a large list). Finish
   with its **Save and Exit**. `DynDOLOD_Output` becomes the last row and is
   deployed; `DynDOLOD.esm`, `DynDOLOD.esp` and `Occlusion.esp` are activated
   in the game's plugin list.
4. Start the game, wait for DynDOLOD's message that it initialised, save.

Do not deploy or change the list while a tool runs: the tools read `Data/` for
the whole run. The organizer disables those actions until the tool exits.

## Deleted references: what DynDOLOD actually stops on

DynDOLOD refuses to run while any plugin **deletes a reference of Skyrim.esm
in an exterior cell** ("Deleted large references found"). The official
masters ship with such deletions. Interior deletions, and deletions of other
plugins' references, are only noted. The pre-flight applies exactly that rule,
checked against a real DynDOLOD run, so it blocks on what DynDOLOD blocks on
and nothing else.

The fix is xEdit's **QuickAutoClean**, one plugin at a time. Under Wine 11 the
64-bit xEdit 4.1.5f crashes at its module picker and the 32-bit one throws an
exception on start; **32-bit xEdit 4.0.4** (`xTESEdit.exe`) works. Keep a copy
of each original master first.

## Tools > Run a tool in the game's Proton prefix

For everything else: a preset (TexGen, DynDOLOD, xLODGen, xEdit QuickAutoClean)
or any Windows exe, with the arguments filled in for this game. Paths are
handed to the tools as `Z:\...\` with a trailing backslash on every folder;
xEdit's `-B:` and `-C:` switches concatenate without one.

## Tools > Tool folders

Where DynDOLOD, xEdit and xLODGen live, remembered per game.

## Tools > Check modlist health

Four things no file conflict shows, also listed with the launch warnings:

- a standalone Community Shaders feature whose INI the framework now bundles
  (known by the files, so SSGI, Skylighting or Wetness Effects, which the
  framework lacks, are left alone);
- a translation that ships voices only - no plugin and no `strings/` - so the
  texts stay in the original language;
- two variants of one mod both active, told apart by their plugins rewriting
  the same records;
- configs under `SKSE/Plugins/<framework>/` from mods whose framework DLL is
  not installed (an explicit list of frameworks, since folder names do not
  always match their DLL).

None of them stops the game; all of them waste a mod.
