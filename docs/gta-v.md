# Grand Theft Auto V Enhanced

Read this before modding GTA V through this app. It is not like the other games here, and the
difference is not a detail: **the game has no mod load path of its own.** It opens its own `.rpf`
archives by name and reads nothing else. No loose-file override, no mods folder, no manifest.

Everything the profile can do rests on two third-party files sitting in the install folder:

| file | what it does |
|---|---|
| `xinput1_4.dll` | Alexander Blade's ASI loader. Loads every `*.asi` next to the game, including the next one. |
| `OpenRPF.asi` | Reads replacement content out of `mods/`. OpenIV.asi's replacement for the Enhanced edition. |

Without both, a deployment here is perfect and completely inert. The app says so after every deploy
and before every launch rather than letting you find out in game.

On Linux there is a third condition, and it is the one people lose a day to: **Proton ships its own
`xinput1_4` and prefers it.** The loader next to the game is ignored, silently, with no log. The
game's Steam launch options have to name it:

```
WINEDLLOVERRIDES="xinput1_4=n,b" %command%
```

## The loader files are not managed here, on purpose

Script Hook V carries a hard list of game builds compiled into it. On a build it does not know it
shows a message box and **quits the game**. At the time of writing the newest release lists Enhanced
`1.0.1158.13` while the game has been `1.0.1158.16` since September 2026, so there are long stretches
where the right thing to do is to have no Script Hook V installed at all.

That gate belongs to a small script that checks the game's own `FileVersion` at each launch, not to a
mod list. So:

- A mod that ships `xinput1_4.dll`, `dinput8.dll`, `dsound.dll` or `ScriptHookV.dll` is **reported and
  its loader left out**. Two ASI loaders at once crash the game.
- Those four are in the profile's forbidden list when it is first opened, with the pages they really
  come from. They are not Nexus mods, so the content rule above is what actually stops them.

Note that the Script Hook V download contains **both** loaders. `xinput1_4.dll` is the Enhanced one;
`dinput8.dll` is for Legacy, and its own readme still tells you to use it.

## Where a mod's files go

One rule, and it explains every case:

> **Content goes under `mods/`. Code goes at the install root.**

- **An add-on vehicle** ships a `dlc.rpf`. It goes to `mods/update/x64/dlcpacks/<pack>/dlc.rpf`,
  whether the mod shipped it bare, in a folder of its own, or wrapped in the full game path. The pack
  folder is named after the mod, reduced to plain ASCII, because the game reads that name back out of
  `dlclist.xml` and opens a folder by it.
- **A replacement archive** (`update.rpf`, `x64a.rpf`, `common.rpf`) goes to `mods/` under the name
  the game knows it by. Laid over the install as it stands it would *overwrite* the game's own
  archive instead of overriding it.
- **An `.asi` plugin, a `.NET` script under `scripts/`, a ReShade preset** stay exactly where the mod
  put them and overlay the install folder. The loader reads them from there.
- Anything the mod already aimed at a `mods/` path of its own is left untouched.

Turning a mod off puts the game's own files back, byte for byte, from the backup store, like every
other game here.

## Add-on packs need a line in `dlclist.xml`, and that file is inside an archive

The game loads a pack in `dlcpacks/` **only** if `dlclist.xml` names it. That file lives inside
`update.rpf`, which this app cannot open.

So there is one step you have to take by hand, once: extract `dlclist.xml` out of `update.rpf` with
CodeWalker and save it to

```
mods/update/update.rpf/common/data/dlclist.xml
```

From then on the deploy keeps it up to date, adding one `<Item>dlcpacks:/<pack>/</Item>` per pack you
have enabled. **It will never write that file from scratch.** The game's own copy names around 92
packs; a list that did not carry them would leave all of them unloaded, so with nothing to seed from
the app writes nothing and tells you why.

## Handling mods, and the one question still open

A handling mod is a single `handling.meta`, and that file belongs *inside* `update.rpf` too. Whether
OpenRPF reads such a file from a `mods/update/update.rpf/` **directory** is not documented: its own
page only ever promises "modified RPF archives", while several third-party managers write that loose
path and expect it to work.

Until a real install settles it, the app **reports** those files and does not place them. A guessed
override path is the worst outcome available: the mod looks installed, the deploy reports success,
and nothing happens in game. Put them in with CodeWalker for now.

## Gen8 files crash Gen9

Nexus files Enhanced mods under `gta5enhanced` and Legacy's under `gta5`. Both land in this one
profile, because the script mods everyone uses are filed under `gta5` and a section with no profile
would be classed as another game's.

But a **Legacy asset is Gen8 and crashes the Enhanced edition.** Nothing in a file name says which it
is, so nothing here can detect it. Convert it with CodeWalker's asset converter, or use a mod with an
Enhanced release.

## GTA Online

Don't. Rockstar has not enabled BattlEye's Linux support, so Proton players are kicked from Online
regardless of mods, and Script Hook V closes the game by itself when a player enters it — deliberately,
because the game reports its installed mod list to Rockstar there.

Turn the loader off before any attempt, and turn it back on after. Mods and the anti-cheat exclude
each other anyway.
