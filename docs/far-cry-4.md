# Far Cry 4

Far Cry 4 runs on Ubisoft's Dunia 2 engine, which reads its content out of packed archive
**pairs** — `<name>.fat` is the index, `<name>.dat` is the data — from the one `data_win32/`
folder of the install. The game ships sixteen such pairs, among them `patch` and `patch_hd`.

A mod is one of two things: a `data_win32/` tree copied over the install folder, or the bare
`patch.fat` + `patch.dat` pair the guides tell you to drop in. Both shapes install here, from
wherever the mod kept them, and because the game ships its own pair, the archives a mod replaces
go to the backup store. Turning the mod off puts the game's own back, byte for byte — the "back up
`data_win32` first" step every guide opens with, done for you.

## Two mods cannot run at once

This is the engine, not the manager. Dunia 2 has no loose-file override: an archive replaces,
it does not layer. Only one `patch` pair can exist, so two mods that both ship one replace each
other outright. The load order decides which is live, and the conflict arrows say so.

Running two means unpacking both, merging the file trees by hand, and repacking a single archive
with Gibbed's Dunia 2 tools or an equivalent. That is a packing job, not a file-placement job, and
this app does not do it.

## Mods that need a separate installer

Much of this game's scene lives off Nexus, on FCModding, and ships `.a2`, `.a3`, `.a4`, `.a5` or
`.bin` packages instead of game files. Those are input to the **Far Cry Mod Installer**, a separate
Windows program that rewrites the game's archives in place and keeps its own selection state.

Nerevarine cannot apply one. It will install the download and keep the files, but the package is
not something the engine reads, and it says so when you add it.

### The two tools will undo each other

Read this before running Far Cry Mod Installer on a game nerevarine has deployed to.

- A deploy here links a mod's file into the game folder, moving whatever it replaced into a backup
  store, and **undeploy restores that backup without looking at what is there now**. There is no
  hash, no timestamp, no size check. It restores by path.
- A re-deploy and the pre-launch re-sync both undeploy first. So running the installer and then
  pressing **Start** in nerevarine reverts the installer's work before the game launches, with no
  message.
- Deployed files are hardlinked where the filesystem allows it, so a tool that rewrites
  `patch.dat` in place changes the copy in your mod library too.
- Worst case: if nothing was deployed when you ran the installer, the next deploy moves its
  modified archive into the backup store **as if it were the untouched original**. Undeploy then
  "restores" a modded file, and only verifying the game's files through Steam gets vanilla back.
- Nothing notices any of this. The staleness check is computed from your mod list — paths, install
  dates, load order — and never reads the game folder.

### Using both, in order

If you want a Far Cry Mod Installer mod *and* nerevarine's backups and conflict arrows, bake the
mod into an archive pair first and hand that pair over:

1. Start from vanilla archives. If you are not sure, verify the game's files through Steam.
2. **Undeploy in nerevarine**, and leave it undeployed for the next three steps.
3. Run Far Cry Mod Installer against the game. It bakes the mod into `data_win32/patch.dat` and
   `patch.fat`.
4. Copy that resulting pair out into a folder of its own, somewhere outside the game.
5. Verify through Steam again, to put vanilla archives back.
6. Add the folder from step 4 to nerevarine as an ordinary mod.

From step 6 on, nerevarine owns the pair and everything works normally.

It is clunky, and it bakes one fixed combination: changing which packages are in the mix means
repeating the whole thing. The simpler answer, if you only ever want what the installer produces,
is to use that tool alone for this game and never deploy here.
