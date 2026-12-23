# Nerevarine Organizer

A native Linux mod manager for OpenMW and other games, like Fallout 4, Skyrim, Cyberpunk 2077, etc.

## 0.79 - in development

The next release, built from `main`. Its notes grow in
[`docs/release-notes/0.79.md`](docs/release-notes/0.79.md) as changes land.

### Latest release: 0.78

Download: [AppImage or plain Linux
binary](https://github.com/grazelandsnomad/nerevarine_organizer/releases/tag/v0.78).
The AppImage is portable and runs on most distros, Steam Deck included. It
needs FUSE 2 (`libfuse2t64` or `libfuse2` on Ubuntu and Debian, `fuse2` on
Arch); without it, start it with `--appimage-extract-and-run`. The plain
binary keeps its mod lists and settings next to itself, so unpack a new
version over the old folder to keep them. If you move that folder elsewhere,
take `modlist_*.txt`, `loadorder_*.txt`, `forbidden_mods_*.txt` and
`nerevarine_prefs.ini` with it, or the new copy starts with an empty list.

It brings, among the rest:

- **LODs for Skyrim SE/AE are generated from the organizer.** Tools runs
  TexGen and DynDOLOD in the game's own Proton prefix with the arguments
  filled in, makes each output a row and deploys it, and activates the three
  plugins at the end. A pre-flight checks what has to be true first, every
  finding offering its fix, and a **▲ LODs** toolbar button goes grey while
  the LODs still match the list they were built from.
- **A modlist health check** finds four things no file-conflict view shows: a
  standalone feature whose INI the framework now bundles, a voices-only
  translation, two variants of one mod both active, and configs left behind by
  a framework that is not installed.
- **Any Windows tool can be run in the game's Proton prefix** from the Tools
  menu, with a streaming log; the masters DynDOLOD stops on are cleaned with
  xEdit's QuickAutoClean, one at a time, originals kept.
- **FSR upscaling and per-game environment variables**, with a warning when a
  preset asks for a resolution your display does not have.
- **A long run of installer fixes**: the builds an installer names are read
  rather than guessed, an invisible step stays invisible, a language group is
  offered your modlist's language, and it no longer recommends "None" over the
  very mod you are installing.
- **F2 renames a mod or a separator in place**, instead of opening the whole
  mod screen to change one word.

Guides: [mod conflicts and how to fix each kind](docs/conflicts.md), [LOD generation](docs/lod-generation.md),
[the Far Cry games](docs/far-cry.md), [Grand Theft Auto V Enhanced](docs/gta-v.md).

Full notes: [`docs/release-notes/0.78.md`](docs/release-notes/0.78.md)
(prior: [0.77](docs/release-notes/0.77.md), [0.76](docs/release-notes/0.76.md),
[0.75](docs/release-notes/0.75.md))

# Tech Stack
C++23 and Qt6.

### Build from source

CachyOS / Arch / Manjaro:
```sh
sudo pacman -S --noconfirm qt6-base qt6-svg qtkeychain-qt6 cmake ninja p7zip
```

Ubuntu / Debian:
```sh
sudo apt install qt6-base-dev qtkeychain-qt6-dev cmake ninja-build p7zip-full
```

Fedora:
```sh
sudo dnf install qt6-qtbase-devel qtkeychain-qt6-devel cmake ninja-build 7zip
```

Then:
```sh
cmake -S . -B build -GNinja
cmake --build build
./build/nerevarine_organizer
```

### Portable release build (AppImage + plain binary)

Release artifacts are built **inside an old-glibc container** so they run on
normal distros regardless of how new your build host's glibc is - this is what
prevents the `version `GLIBC_2.xx' not found` failures on Fedora / Steam Deck.
Needs Docker or Podman:

```sh
./build-portable.sh            # AppImage + plain release, both portable
./build-portable.sh appimage   # AppImage only
```

See `packaging/Dockerfile.portable` for the base image (Ubuntu 24.04 = glibc
2.39) and the rationale. Don't ship an AppImage built directly on a
bleeding-edge host - `build-appimage.sh` now aborts if a bundled library still
requires a glibc newer than 2.41, but the container is the real fix.

### Optional runtime tools

- [LOOT](https://loot.github.io/) for plugin load-order sorting. Invoked
  on-demand from the toolbar; if missing, the sort step is skipped.
- [nv-rs](https://github.com/slaterain/nv-rs) to play Fallout: New Vegas
  natively. The **Fallout: New Vegas (nv-rs)** profile deploys like the
  vanilla one and starts `play.sh --mod-manager`; point Start at play.sh once.
- `unrar` for `.rar` extraction (preferred over 7z). `unzip` for `.zip`.
- A **LibreTranslate-compatible server** if you would rather not use Google's
  free endpoint for machine translation (Settings -> Machine translation
  provider). One way to get one:
  ```sh
  docker run -d -p 5000:5000 libretranslate/libretranslate --load-only en,es
  ```
  First start downloads the language models; after that it works offline.

## Contributing

Bug reports and pull requests are welcome.

### Codebase

| Area | File |
|---|---|
| Main window: toolbar, menus, game and profile switching, summary dialogs | `src/mainwindow.cpp`, `src/mainwindow_setup.cpp` |
| List editing: context menu, remove, separators, sorting | `src/mainwindow_list.cpp` |
| The mod list itself (one model, rows named by id) | `src/modlist_model.cpp` |
| What a flow may ask of the window (a fake one drives the flow tests) | `include/window_shell.h` |
| Deploy, undeploy and every game launch | `src/deploy_flow.cpp` |
| Modlist imports (MO2, Wabbajack, `openmw.cfg`) and the export | `src/import_flow.cpp` |
| Move, consolidate and clean up the mod library on disk | `src/library_flow.cpp` |
| One adapter per supported game: stores, folders, LOOT, Nexus section | `src/game_adapters.cpp` |
| Deploy into a game folder, with the replaced files kept aside | `src/bethesda_deploy.cpp` |
| Mod files that belong outside the data folder | `src/root_routes.cpp` |
| Kingdom Come: a folder per mod, its manifest and load order | `src/kcd_mods.cpp` |
| Did the game that Start launched actually run | `src/launch_watch.cpp` |
| Install pipeline: verify, extract, find the mod's real root | `src/mainwindow_install.cpp`, `src/installcontroller.cpp`, `src/install_layout.cpp` |
| Nexus: API key, `nxm://` links, download queue | `src/mainwindow_nexus.cpp`, `src/downloadqueue.cpp` |
| Nexus API client, and update checks across many mods | `src/nexusclient.cpp`, `src/nexuscontroller.cpp` |
| `openmw.cfg` sync, load order, modlist save/load, missing masters | `src/mainwindow_config.cpp` |
| Pure `openmw.cfg` renderer (testable, no Qt widgets) | `src/openmwconfigwriter.cpp` |
| OpenMW log triage: which mod an error comes from | `src/log_triage.cpp` |
| TES3 `.bsa` TOC reader (conflict inspector) | `src/bsareader.cpp` |
| Which mod wins a shared file (load-order aware) | `src/conflict_direction.cpp` |
| TES4-family record reader (plugin-level clashes) | `src/plugin_records.cpp` |
| Deleted references DynDOLOD stops on (exterior, Skyrim.esm's) | `src/plugin_deleted.cpp` |
| A Windows tool in the game's Proton prefix: prefix, runner, command | `src/proton_tools.cpp` |
| TexGen / DynDOLOD / xLODGen / xEdit presets and their verdicts | `src/tool_presets.cpp` |
| What must hold before TexGen and DynDOLOD run | `src/lod_preflight.cpp` |
| Tools menu: Generate LODs wizard, Run a tool, Tool folders | `src/lod_flow.cpp` |
| Backup / cross-FS copy + verify | `src/safe_fs.cpp` |
| Same-modpage auto-link, dep resolver | `src/deps_resolver.cpp` |
| TES3 plugin parsing + recursive data scan | `src/pluginparser.cpp` |
| Path / name sanitisation | `include/fs_utils.h` |
| Annotation codec (modlist storage) | `include/annotation_codec.h` |
| First-run wizard | `src/firstrunwizard.cpp` |
| Mod list delegate (custom painter) | `src/modlistdelegate.cpp` |
| Separator dialog + presets | `src/separatordialog.cpp` |
| FOMOD installer | `src/fomodwizard.cpp` |
| Translator (.ini-based) | `src/translator.cpp` |

### Tests

```sh
ctest --test-dir build -L unit       # offline tests
ctest --test-dir build               # also run integration (needs a Nexus API key)
```
Every suite is one file in `tests/`, linked against the `nerevarine_core`
library that holds everything but `main()`; a new suite is its file plus one
line in `tests/CMakeLists.txt`.
CI runs `ctest -L unit` on Ubuntu 24.04 with GCC 14 / Qt 6 from the
distro repos, with warnings as errors.

Formatting: `.clang-format` describes the house style. Run `git clang-format`
on your changes before committing - changed lines only, never a whole-file
reformat. The integration tests need KIO `.protocol` files
registered and a live Nexus API key, so they only run locally.

## License

GPL-3.0-or-later. See `LICENSE`. Derivative works must be released under
the same terms. If you ship a fork, the source has to ship with it.

## Disclaimer

Use at your own risk. The software is provided "AS IS" without warranty.
The author is not responsible for lost or corrupted modlists, broken
`openmw.cfg` / `SkyrimPrefs.ini` / other game configs, broken load
orders, NexusMods account issues, or any other consequence of running
the app. Back up your mods directory, modlist file and game configs
before major version bumps or running "Move mod library", INI-tuning,
or auto-sort.

## AI disclosure

This tool was programmed with assistance of Claude and other AI tools.

## Credits

- App icon: [Crystal](https://opengameart.org/content/crystal) by
  Aeynit, CC BY 3.0.
- Plugin load-order sorting via [LOOT](https://loot.github.io/)
  (GPL-3.0), invoked through its CLI. No LOOT code is linked into the
  binary.
- FOMOD installer format by Black Tree Gaming (NexusMods).
- Credential storage via
  [qtkeychain](https://github.com/frankosterfeld/qtkeychain) (BSD).
