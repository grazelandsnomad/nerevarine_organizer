#ifndef GAME_ADAPTER_H
#define GAME_ADAPTER_H

// GameAdapter - one impl per supported game. Gathers the per-game facts
// that used to be spread across ~6 QHash tables in game_profiles.cpp and
// mainwindow.cpp: Steam app ID + layout, GOG layouts, Lutris match
// tokens, LOOT slug, engine-is-OpenMW, separate launcher.exe, and the
// builtin/pinned menu data.
//
// New game = subclass GameAdapter + register it in game_adapters.cpp,
// instead of editing 7 hashes and missing one.
//
// The path-detection generics (findSteamExe/Gog/Lutris) in
// game_adapters.cpp consume the adapter data and know nothing per-game.

#include "pe_info.h"

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

// How a game writes plugin load order on disk; picks the writer for the
// future Bethesda sync path. Unknown until explicitly classified, so an
// unclassified game is never treated as managed.
enum class LoadOrderStyle {
    Unknown,             // not classified / not yet supported here
    OpenMW,              // openmw.cfg data=/content= lines (Morrowind)
    TimestampPluginsTxt, // Plugins.txt active set + file-mtime order (Oblivion, FO3, FNV)
    AsteriskPluginsTxt,  // Plugins.txt with '*'-prefixed active entries, in order (Skyrim SE, FO4)
    PlainListPluginsTxt, // Plugins.txt in Data/ itself, a plain list whose order IS
                         // the load order and which already names the base game's
                         // own plugins, so mods are added to it, never written
                         // over it (Oblivion Remastered)
};

// The Bethesda styles: plugins at the root of Data/, named in a Plugins.txt
// the deploy writes.
inline bool listsPluginsTxt(LoadOrderStyle style)
{
    return style == LoadOrderStyle::TimestampPluginsTxt
        || style == LoadOrderStyle::AsteriskPluginsTxt
        || style == LoadOrderStyle::PlainListPluginsTxt;
}

class GameAdapter {
public:
    virtual ~GameAdapter() = default;

    // Stable lowercase id, the profile key on disk and in QSettings.
    // Never change it after a release or users lose their profile.
    virtual QString id() const = 0;

    // Label shown in menus / wizards. English-only for now.
    virtual QString displayName() const = 0;

    // Other names this game answers to when you type in the game list's
    // filter: what the storefronts call it, its scene abbreviation, the exe
    // people know it by. Shown nowhere - game_visibility::matchesSearch reads
    // them beside the display name, so a game whose shop title and whose
    // common name share no word is still found by either. Both KOTORs are
    // that case: the stores say STAR WARS and everyone else says KOTOR.
    virtual QStringList searchAliases() const { return {}; }

    // Default mods-dir name the wizard suggests. Relative; the wizard
    // prepends a writable parent.
    virtual QString defaultModsDirName() const { return id() + "_mods"; }

    // -- Steam ----------------------------------------------------------
    // Empty if not on Steam (Fallout: London is GOG-only).
    virtual QString steamAppId() const { return {}; }

    struct SteamLayout {
        // Subdir under steamapps/common/. Locator also tries a .chop(5)
        // fallback for a trailing " goty".
        QString folder;
        QString exe;       // relative to folder
        QString launcher;  // relative to folder; empty = no launcher.exe
        // The same program as another depot ships it, tried after `exe` by
        // the locators: Half-Life's native Linux depot has hl.sh and no
        // hl.exe, and a Proton-forced install has the reverse. Only finding
        // the install depends on it; launching goes through Steam, which
        // runs whichever depot it installed. Defaulted so the three-value
        // layouts every other adapter writes stay as they are.
        QStringList otherExes = {};
    };
    virtual SteamLayout steamLayout() const { return {}; }

    // -- GOG / Heroic ---------------------------------------------------
    // Multiple candidates: GOG folder names vary by edition / vintage /
    // lgogdownloader naming. Preference order, first match wins.
    struct GogLayout {
        QString folder;
        QString exe;
        QString launcher;  // empty = no launcher.exe
    };
    virtual QList<GogLayout> gogLayouts() const { return {}; }

    // -- Lutris ---------------------------------------------------------
    // Tokens that must ALL appear in a Lutris config yml filename to
    // match. Empty = don't probe Lutris.
    virtual QStringList lutrisTokens() const { return {}; }

    // -- LOOT -----------------------------------------------------------
    // LOOT --game <slug>. Empty = unsupported; the toolbar's "Sort with
    // LOOT" hides accordingly.
    virtual QString lootSlug() const { return {}; }

    // -- Nexus Mods -----------------------------------------------------
    // The <game> in https://www.nexusmods.com/<game>/mods/<id> and in
    // nxm://<game>/..., which is why nearly every id above is spelled as
    // its Nexus domain - the default here is id().
    //
    // Override only where a profile is not its own Nexus game. Skyrim AE
    // is the case: Nexus files AE mods under skyrimspecialedition, so an
    // AE profile must still build SE URLs or the MO2 import writes 404s.
    virtual QString nexusDomain() const { return id(); }

    // Other Nexus sections whose files are for this same install. Mafia III
    // is the case: Nexus keeps mods for the 2016 game under mafia3 and the
    // Definitive Edition's under mafia3definitiveedition, while everybody
    // plays the one DE install, so a download from either belongs in the one
    // profile. Each section numbers its mods on its own, which is why a bare
    // mod id from such a game names nothing until its section is known.
    // URLs the app builds for the game itself keep using nexusDomain().
    virtual QStringList nexusDomainAliases() const { return {}; }

    // nexusDomain() first, then the aliases.
    QStringList nexusDomains() const
    {
        return QStringList{nexusDomain()} + nexusDomainAliases();
    }

    // -- Launch / engine flags -----------------------------------------
    // True iff this game launches via OpenMW (Morrowind today). Gates the
    // OpenMW toolbar buttons and the "is this Morrowind" checks around
    // openmw.cfg sync, plugin parsing, and BSA discovery.
    virtual bool isMorrowind() const { return false; }

    // True iff this game is played through OpenGothic (Gothic II today), the
    // same way isMorrowind() means "played through OpenMW". Gates the engine
    // launch, the generated -game: ini and the archive stamping in
    // opengothic.h - none of which any other engine has an equivalent of.
    virtual bool isOpenGothic() const { return false; }

    // True iff this game is played through nv-rs (Fallout: New Vegas today):
    // the game's own program translated into Rust and run natively. Same
    // sense as isOpenGothic(). The deploy is the vanilla game's; the engine
    // launch, the seeded forbidden list and the DLL warnings in nvrs.h are
    // not - nv-rs never loads an x86 DLL, so the script extender and its
    // plugins are either built in or cannot run.
    virtual bool isNvRs() const { return false; }

    // True iff this is one of Warhorse's Kingdom Come: Deliverance games.
    // Their engine reads mods from Mods/ in the install folder, one folder
    // per mod (Mods/<id>/mod.manifest, Mods/<id>/Data/*.pak), and loads them
    // in the order Mods/mod_order.txt gives. Gates the per-mod folder mapping
    // and the generated files in kcd_mods.h, which no other game here has an
    // equivalent of.
    virtual bool isKingdomCome() const { return false; }

    // True for Conan Exiles: Unreal .pak mods that the game loads only when
    // ConanSandbox/Mods/modlist.txt names them, one a line, top first - and
    // Steam Workshop subscriptions that it reads from the Workshop folder by
    // the same list. Gates the generated list in conan_mods.h.
    virtual bool isConanExiles() const { return false; }

    // True for Grand Theft Auto V Enhanced, whose engine reads NO mods at all:
    // the mods/ folder works only because a third-party OpenRPF.asi is in the
    // install folder, and .asi plugins load only because an ASI loader is
    // (gtav_mods.h). So content goes under mods/ at the path the game knows
    // the archive by, an add-on pack's dlc.rpf goes to
    // mods/update/x64/dlcpacks/<pack>/ and is loaded only once dlclist.xml
    // names it, and the loader files themselves are refused - they are
    // version-gated against the game build outside this app. Gates all of it;
    // no other game here has an equivalent.
    virtual bool isGtaV() const { return false; }

    // True when this game's mods can only be fetched by hand, so a downloads
    // watcher is worth running for it (see download_watch.h).
    //
    // Nexus shows "Mod Manager Download" only for games it has manager
    // integration for; Gothic 2 has none, so no nxm:// link is ever generated
    // for that section and every file there is a manual download. Everywhere
    // else the protocol handler already does this properly and a banner per
    // download would just be noise.
    virtual bool manualDownloadsOnly() const { return false; }

    // -- Mod deployment / load order (Bethesda titles) -----------------
    // Unconsumed yet: where load order and per-user config live, for a
    // later non-OpenMW deploy/sync path. Defaults = "not a managed
    // Bethesda title".

    // How load order is written. Default Unknown: acted on only once
    // explicitly classified. See LoadOrderStyle.
    virtual LoadOrderStyle loadOrderStyle() const { return LoadOrderStyle::Unknown; }

    // The single folder the engine loads content from, relative to the folder
    // holding the game .exe: "Data" for Bethesda, "." for engines that read
    // straight out of the exe's own folder (the Souls games). Non-empty is
    // also what makes the Deploy actions appear for a game.
    //
    // Empty for engines with no single root (OpenMW reads many data= paths).
    virtual QString dataSubdir() const { return {}; }

    // True when a mod's own top level IS the game folder's top level, so the
    // deploy overlays it as-is instead of hunting for a data root inside it.
    // That is how Souls mods are packaged ("copy these into your Game folder")
    // and how Gothic mods are ("Data/ goes in Data/, system/ in system/").
    //
    // Defaults to the "." case rather than being a second thing to remember;
    // Gothic overrides it because its deploy root is the folder ABOVE the one
    // holding the exe, so its dataSubdir cannot be ".".
    virtual bool overlayDeploy() const { return dataSubdir() == QStringLiteral("."); }

    // Where the files that do not belong in Data/ go - script-extender loaders
    // and the routes below - as a path from the data folder. ".." for every
    // game whose exe sits right above Data/. Oblivion Remastered keeps its
    // Bethesda data five folders deep inside an Unreal install, so its root
    // is the install folder and each route names its own subfolder of it.
    virtual QString gameRootFromData() const { return QStringLiteral(".."); }

    // Unreal .pak mods (.pak/.ucas/.utoc), relative to the game root. Empty =
    // the engine has no pak mods. They load only from Content/Paks/~mods,
    // never from Data/, whatever folders the mod happened to ship them in.
    virtual QString pakModsSubdir() const { return {}; }

    // Where a mod's OBSE/ folder (script-extender plugins) goes, relative to
    // the game root, for extenders that do not read Data/<extender>/Plugins
    // as SKSE and F4SE do. Empty = leave it in Data/ like everything else.
    virtual QString extenderPluginsSubdir() const { return {}; }

    // Loose content that belongs in ONE fixed folder of the game root rather
    // than wherever the mod happened to leave it. Cyberpunk mods ship a bare
    // .archive as often as the full archive/pc/mod/ path, and the engine reads
    // only the latter: deployed where it sits, the file lands at the install
    // root and nothing ever looks at it. Empty = this game has no such rule.
    virtual QString looseArchiveSubdir() const { return {}; }   // .archive, .xl
    virtual QString looseScriptSubdir()  const { return {}; }   // .reds
    // Suffixes that must travel together: an archive split across an index
    // and a data file, where half of it is worse than none. Far Cry 4's Dunia
    // reads <name>.fat beside <name>.dat, and a mod shipping one without the
    // other installs cleanly and then black-screens at boot. Empty = this
    // game has no such pair (launch_warnings reports the halves).
    virtual QStringList archivePairExts() const { return {}; }

    // What looseArchiveSubdir collects. Cyberpunk's REDengine archives by
    // default; Far Cry 4's Dunia reads .fat/.dat archive pairs instead.
    virtual QStringList looseArchiveExts() const
    {
        return {QStringLiteral(".archive"), QStringLiteral(".xl")};
    }
    // The game's own top-level folders, for a game with the two rules above:
    // a file a mod keeps under one of them is already where it belongs and is
    // never moved (see root_routes.h).
    virtual QStringList gameFolders() const { return {}; }

    // Where a mod's content goes when the engine reads mods from a folder of
    // their own rather than from the game's: GoldSrc's valve_addon/, Source's
    // hl2/custom/nerevarine/. Everything the mod ships lands under it at its
    // own path, except what the author put under one of gameFolders() and a
    // top-level folder holding one of rootMarkerFiles() - a game of its own,
    // a GoldSrc mod with its liblist.gam - which overlay the root as they
    // stand. Empty = the overlay as it stands, every other overlay game.
    virtual QString     looseContentSubdir() const { return {}; }
    virtual QStringList rootMarkerFiles() const { return {}; }

    // Top-level folders of a mod that belong somewhere of their own, named by
    // what they start with: {prefix, folder of the game root}. The Witcher 3
    // loads a mod from mods/mod<Name>/ and a DLC-shaped one from
    // dlc/dlc<Name>/, and a mod ships either the whole path - which an
    // overlay places by itself - or just its own modFoo/, which an overlay
    // would leave at the install root where nothing reads it. The folder
    // keeps its own name, which is load order for that engine. A folder
    // already named like the destination ("mods") is the author having
    // shipped the whole path, and is left alone. Empty = no such rule, and
    // the prefix is only ever read for the games that ask: Witcher 1's
    // modules/ starts with "mod" too.
    virtual QList<QPair<QString, QString>> folderPrefixRoutes() const { return {}; }

    // A folder that is always inside the deploy root, for a game that ships
    // in two shapes. GOG's Linux build of The Witcher 2 keeps the binary and
    // CookedPC together in game/, where the Windows build has the exe in
    // bin/ with CookedPC beside it - one dataSubdir cannot answer both, and
    // getting it wrong writes a mod folder next to the content instead of
    // into it. Named here, the resolver looks for it from the exe's own
    // folder outwards and dataSubdir is only the first guess
    // (install_layout::dataDirForExe). Empty: dataSubdir is the answer.
    virtual QString dataMarkerFolder() const { return {}; }

    // Loose files that belong wherever the game keeps its own file of the
    // same name, which no fixed folder can say. Mafia III reads its .sds
    // archives from the many folders of sds_retail/, and a mod that replaces
    // one often ships just the file ("put tables.sds in sds_retail/tables").
    // Overlaid where it sits, that file would land at the install root, where
    // nothing reads it, and the deploy would report success. So a loose file
    // with `suffix` outside `underDir` goes to the folder under `underDir`
    // that holds the game's own file of that name (root_routes::routeByHome).
    // Empty suffix = no such rule.
    struct NameRoute {
        QString suffix;   // ".sds"
        QString underDir; // "sds_retail", relative to the deploy folder
    };
    virtual NameRoute vanillaNameRoute() const { return {}; }

    // A program that hooks the game once it is running, started by hand
    // rather than in place of the game: Mafia III's original ScriptHook, whose
    // author says to load a save, then run its launcher from the game folder.
    // A file name in the game root, matched without case; "" = none. The
    // toolbar offers to run it while it is there (DeployFlow::onStartScriptHook).
    virtual QString scriptHookLauncher() const { return {}; }

    // Plugins.txt lives in the data folder itself rather than in the prefix's
    // AppData/Local (Oblivion Remastered).
    virtual bool pluginsTxtInDataDir() const { return false; }

    // Per-user config folders inside the Proton prefix:
    // AppData/Local/<localAppDataName> holds Plugins.txt;
    // Documents/My Games/<myGamesName> holds the engine .ini. Empty if N/A.
    virtual QString localAppDataName() const { return {}; }
    virtual QString myGamesName()      const { return {}; }

    // A native engine's own Documents/My Games folder, when the engine that
    // plays this profile keeps one outside any prefix (nv-rs's --mod-manager
    // profile). Non-empty replaces the prefix probe for the engine ini: the
    // archive list has to be written where the engine reads it, and the
    // prefix-ownership check that guards a remembered ini dir would only
    // ever throw such a path away. Empty: the ini is in the prefix, as usual.
    virtual QString nativeIniDir() const { return {}; }

    // -- Games whose mods do NOT live in the game folder ------------------
    //
    // Every deploy above writes into the install: Data/ for a Bethesda game,
    // the install root for an overlay one. A family of games reads its mods
    // out of the user's Documents instead, and for those the install folder
    // is the wrong place entirely - a mod put there is simply never seen.
    //
    //   Dragon Age: Origins   Documents/BioWare/Dragon Age/packages/core/override
    //   Divinity: OS 2 DE     Documents/Larian Studios/<edition>/Mods
    //   Neverwinter Nights EE Documents/Neverwinter Nights/<kind per extension>
    //
    // Non-empty means: the deploy target is this path under the user's
    // Documents, not under the install. Under Proton that is the prefix's
    // emulated Documents, which is also where the game itself writes, so the
    // prefix has to exist - the game must have been run once. The install
    // folder is still found and still used for everything else: launching,
    // the exe checks, the store lookup.
    //
    // Relative, '/'-separated, no leading slash.
    virtual QString documentsSubdir() const { return {}; }

    // A game that files a mod's content by EXTENSION rather than by path.
    // Neverwinter Nights keeps one folder per kind of thing - hak/, modules/,
    // tlk/, override/ - and a mod ships the files bare, so what decides where
    // a file goes is its suffix and nothing else. Pairs of (suffix with the
    // dot, destination folder relative to the deploy root); the first match
    // wins, and a file matching none is left where the mod has it.
    //
    // Empty = this game has no such rule, which is every other game here.
    virtual QList<QPair<QString, QString>> extensionRoutes() const { return {}; }

    // -- UE4SS script mods -------------------------------------------------
    //
    // Where UE4SS reads its Lua and DLL mods from, relative to the deploy
    // root: `<project>/Binaries/Win64/ue4ss/Mods`. A mod there is a folder
    // with Scripts/main.lua or dlls/main.dll inside, and UE4SS loads ONLY
    // what mods.txt names - one `<FolderName> : 1` a line - so the folder
    // alone does nothing and the file has to be written (ue4ss_mods.h).
    //
    // This is NOT the pak route. An Unreal game usually has both: a .pak mod
    // needs no loader at all, a script mod needs UE4SS installed, and the
    // same download sometimes carries one of each.
    //
    // Empty = this game's script mods are not managed, which is every Unreal
    // game whose install nobody here has read.
    virtual QString ue4ssModsSubdir() const { return {}; }

    // The same folder for an engine that is NATIVE on Linux and so keeps its
    // documents outside any prefix (as nativeIniDir does for the engine ini).
    // Absolute, $HOME expanded by the caller via QDir::homePath(). Non-empty
    // replaces the prefix probe entirely.
    virtual QString nativeDocumentsDir() const { return {}; }

    // How this engine has to be told to load the content we deployed, and in
    // which ini. Getting this wrong is invisible: the mods land in Data/, the
    // plugin list is right, and nothing happens in game.
    struct ArchiveConfig {
        enum class Style {
            None,                 // nothing to do (Skyrim SE loads loose files
                                  // and name-matched BSAs by itself)
            GamebryoArchiveList,  // Oblivion/FO3/FNV: SArchiveList +
                                  // bInvalidateOlderFiles + empty SInvalidationFile
            ModernCustomIni,      // FO4/Starfield: bInvalidateOlderFiles +
                                  // empty sResourceDataDirsFinal
            PlainLineList,        // F.E.A.R. 1/2: Default.archcfg, one archive
                                  // per line, later lines win (fear_archcfg.h)
        };
        Style   style = Style::None;
        QString iniName;         // "Oblivion.ini", "Fallout4Custom.ini", ...
        QString archiveSuffix;   // ".bsa", ".ba2", ".Arch00", ".Arch01"
        // Gamebryo only, and only used when the ini has no SArchiveList at all
        // (a launcher normally writes one). Empty means "we do not know this
        // game's vanilla archives" - then we never invent a list, because a
        // wrong one would leave the base game's own archives unloaded.
        QStringList vanillaSeed;
        // The *Custom.ini files are user overrides the game does not ship, so
        // they have to be created. A missing Oblivion.ini/Fallout.ini instead
        // means we resolved the wrong directory and must not invent one.
        bool createIfMissing = false;
        // The list sits in the game folder, beside the exe, rather than in a
        // prefix's My Games: F.E.A.R.'s Default.archcfg. resolveBethesdaIniDir
        // then answers with the deploy root itself and skips the prefix probe.
        bool listInGameDir = false;
    };
    virtual ArchiveConfig archiveConfig() const { return {}; }

    // Some games are modded by a third-party installer rather than by placing
    // files: its packages are input to that tool, not game files, so deploying
    // one does nothing and the row looks installed anyway. Far Cry 4's scene
    // works this way off Nexus - .a2/.a3/.a4/.a5/.bin packages fed to the Far
    // Cry Mod Installer, which rewrites the game's archives in place.
    //
    // Naming the suffixes lets the app say so at install and before launch,
    // and - the part that matters - warn that the two cannot both be used: a
    // deploy restores what it backed up without looking at what is there now,
    // so it reverts the tool's work silently. Empty = no such tool.
    struct ExternalInstaller {
        QStringList exts; // package suffixes, with the dot
        QString     name; // the tool, for the message
        QString     url;  // where it comes from
        QString     doc;  // this repo's guide for the game, "" for none
        bool        isEmpty() const { return exts.isEmpty(); }
    };
    virtual ExternalInstaller externalInstaller() const { return {}; }

    // Name of the *Prefs.ini the "Tune INI" dialog edits (resolution,
    // display mode, VSync, shadow preset). It sits in the same
    // Documents/My Games/<myGamesName> dir as the engine ini. Empty = no
    // tuner, and the toolbar action hides.
    //
    // Was an `id == "skyrimspecialedition"` compare in the toolbar, so a
    // second profile on the same engine silently lost the button.
    virtual QString prefsIniName() const { return {}; }

    // Script-extender loaders (OBSE/SKSE/F4SE/...), most-preferred first,
    // relative to the game root (gameRootFromData) - usually a bare file name.
    // When launching an exe directly (not via Steam, where the extender's
    // own loader auto-loads), we run one of these instead of the game exe
    // so extender mods work. Empty = no known extender.
    virtual QStringList scriptExtenderLoaders() const { return {}; }

    // Game ships a separate launcher .exe and the "Launch launcher"
    // button shows. Default: yes if any layout declares a launcher.
    // Override for total conversions (Fallout: London) where it's moot.
    virtual bool hasLauncher() const;

    // Show in the toolbar "switch game" pinned section: fixed order at
    // the top, greyed out if no profile exists yet.
    virtual bool pinned() const { return false; }

    // Has a deploy for this game ever been run against a REAL install?
    //
    // Only the label the Deploy entry wears depends on this: the deploy
    // itself is the same code either way. One blanket "(experimental)" on
    // every game said nothing useful - it cried wolf on Skyrim and Cyberpunk,
    // which people play daily, while being no louder about the games built
    // against a folder of empty files.
    //
    // Default is "proven" because most of the list is: the games added with
    // nobody's copy of them to try are the exception, and they already say so
    // in the comment above each adapter ("built against fake installs and sit
    // under More games... until a real one has been through them"). A new
    // adapter written that way overrides this to false in the same breath.
    //
    // NOT pinned(): that is the game menu's fixed section, which only
    // Cyberpunk asks for, so reusing it would call Skyrim experimental.
    virtual bool deployProven() const { return true; }

    // -- Editions that share one install --------------------------------
    //
    // Skyrim Special Edition and Anniversary Edition are two adapters over
    // one Steam app, one folder and one SkyrimSE.exe. Nothing on disk tells
    // them apart except that exe's own FileVersion, so a path check alone
    // reports both installed for everybody and the game menu offers a
    // Skyrim the user does not have.
    //
    // editionNeedsRuntime() opts an adapter into the version read, which is
    // not free - game_runtime::probe reads the whole executable - so only
    // the adapters that cannot be identified without it say yes.
    virtual bool editionNeedsRuntime() const { return false; }

    // Is an install reporting version `v` THIS edition's?
    //
    // Return false only when `v` is definitely the sibling edition's. An
    // invalid version means the exe could not be read, and that must answer
    // true: a game is never hidden because a file would not open.
    virtual bool editionMatchesRuntime(const pe_info::Version &) const { return true; }

    // Is the program this profile plays through installed? True for a game
    // that is its own program. False only for a separate engine (nv-rs) on a
    // machine without it - then the install the sweep found is the vanilla
    // game's, which has an entry of its own, and this one is not "found here".
    // Never hides a game the user has added.
    virtual bool runtimePresent() const { return true; }

    // Eligible for the first-run chooser. True for OpenMW + a small
    // curated list; grows as install/launch paths get tested.
    virtual bool builtin() const { return isMorrowind(); }
};

namespace GameAdapterRegistry {

// Lookup by id; nullptr if unknown.
const GameAdapter *find(const QString &id);

// Lookup by Nexus game domain - what an nxm:// URL names - which is the id
// for every game but the ones with no Nexus section of their own (Skyrim AE
// asks for skyrimspecialedition). nullptr if unknown or empty.
const GameAdapter *findByNexusDomain(const QString &domain);

// The section a download from `domain` counts as when profiles are compared:
// the adapter's own nexusDomain() when `domain` is one of its aliases (a
// Mafia III file from mafia3definitiveedition is a mafia3 profile's), and
// `domain` itself otherwise.
QString primaryNexusDomain(const QString &domain);

// All registered adapters in registration order.
QList<const GameAdapter *> all();

// Subset for the first-run wizard's chooser.
QList<const GameAdapter *> builtin();

// Subset for the toolbar's pinned menu, in registration (display) order.
QList<const GameAdapter *> pinned();

} // namespace GameAdapterRegistry

#endif // GAME_ADAPTER_H
