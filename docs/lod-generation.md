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
2. **The earlier generation goes first.** If `TexGen_Output` or
   `DynDOLOD_Output` already holds a generation, the organizer offers to empty
   it **and then deploys**, so those files leave the game's `Data/` before
   TexGen looks at it. The order is the whole point: the tools read `Data/`,
   and TexGen stops outright on *"Found stitched object LOD textures from
   earlier TexGen generation installed in game folder"*, while DynDOLOD will
   not generate over its own active plugins. From here until the wizard
   finishes the game has no distant LOD and no DynDOLOD plugins - a run you
   abort halfway leaves it that way until you run it again, and the **▲ LODs**
   button goes back to "never generated" so you can. A first run has nothing
   to empty and makes no extra deploy.
3. **TexGen** runs in its own window; let it finish and close it. Its output
   folder `TexGen_Output` in your mod library becomes a row at the bottom of
   the list, enabled, and is deployed at once: DynDOLOD reads it from `Data/`.
4. **DynDOLOD** runs the same way (around an hour on a large list). Finish
   with its **Save and Exit**. `DynDOLOD_Output` becomes the last row and is
   deployed; `DynDOLOD.esm`, `DynDOLOD.esp` and `Occlusion.esp` are activated
   in the game's plugin list.
5. Start the game, wait for DynDOLOD's message that it initialised, save.

### What cannot be taken out, and what to answer

Mods ship object LOD textures of their own - Beyond Skyrim: Bruma ships
`textures/dyndolod/lod/dyndolod_bsheartland_alpha00.dds`, Sleepwalking Into A
Nightmare ships four `DynDOLOD_*.dds` - and while an earlier generation was
deployed those lost the load-order fight and nobody ever saw them. With it gone
they are what TexGen finds. They belong to the list, so there is nothing to
uninstall: the organizer names the mods in the tool's window and the answer in
the tool is **Ignore**, not Exit.

Files of a generation the organizer never deployed - one you ran by hand - have
no row to take them out. It lists those and asks before deleting any of them,
and never removes anything from `Data/` that it did not put there without being
asked.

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

Where DynDOLOD, xEdit and xLODGen live, remembered per game. A blank folder is
looked for before anyone is asked, wherever a folder is needed: the wizard's
pre-flight, the QuickAutoClean step, this dialog (a find is filled in and kept
with OK) and the Run-tool dialog.

### Where the tools are found

The search is a bounded list of likely roots, one name-filtered listing each,
never a disk walk. The user's own folders - Downloads, home, Documents, Games,
the desktop, the organizer's `tools` folder (where the xEdit download lands),
and the folder beside a tool already known - are looked into one level deeper
under subfolders whose name suggests tools or mods, which is how
`Downloads/dyndolod_whatever/DynDOLOD` is found. The mod library and its
parent, the game folder and its `Tools`, every Steam library and its `Tools`,
and the parent of every `*_Output` row (the tools write there by default) are
listed one level only: their subfolders are mods and games by the hundred. A
folder that passes the name filter costs one stat per executable name, so on
the real machine the whole search is about fifteen listings and a few dozen
stats - a second or two cold on a spinning disk, nothing on an SSD.

A folder counts when every executable is there (TexGen and DynDOLOD together;
the 2.x names `TexGen.exe`/`DynDOLOD.exe` are accepted, and lose to a 3.x
folder, known by `DynDOLOD_QuickStart.html` or `Summary/`). Then its own log
decides: `Logs/DynDOLOD_SSE_log.txt` opens every session with `Using Skyrim
Special Edition Data Path: Z:\...\Data\` and `Using Output Path: ...`, so a
folder whose last session names this profile's Data folder is **confirmed**
for this game (tier 3), one that ran for the same game tag from elsewhere is
likely (tier 2), executables alone are a guess (tier 1). For xEdit the prefix's
`pfx/user.reg` names the xEdit that last ran there, as the script file
association, which outranks everything.

A firm find (tier 2 or better, or the only folder with the executables at all)
is stored and the pre-flight report says where it was found and why. A guess is
never stored: the report lists the candidates and the picker opens at the best
of them. A folder set or picked by hand is never replaced; Tools > Tool folders
changes it.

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
