#ifndef ROOT_ROUTES_H
#define ROOT_ROUTES_H

// root_routes - the parts of a mod that belong outside Data/.
//
// Deploy overlays a mod's data root onto Data/, and that is the whole story
// for a Bethesda game whose engine reads nothing else. Oblivion Remastered is
// an Unreal 5 game with Bethesda data inside it, and two kinds of mod for it
// load from elsewhere:
//
//   - Unreal .pak mods (.pak + .ucas + .utoc) load only from
//     Content/Paks/~mods. Mods ship them loose, in ~mods/, or in the full
//     OblivionRemastered/Content/Paks/~mods/ path; all three land the same.
//     Blueprint mods for UE4SS go in Paks/LogicMods instead, and say so by
//     shipping that folder.
//   - OBSE64 plugins load from Binaries/Win64/OBSE/Plugins, not
//     Data/OBSE/Plugins as SKSE's and F4SE's do.
//
// Cyberpunk 2077 has the same problem one level simpler: it is an overlay
// game, so a mod that ships the full archive/pc/mod/ path lands right by
// itself, but the bare .archive most single-file mods ship would land at the
// install root, which is not a load path. Those get routed too.
// Only those: a file already under one of the game's folders stays at its own
// path. Gathering every .reds into r6/scripts by name alone put two mods'
// Main.reds on top of each other and emptied plugins' own script folders.
//
// Each becomes a DeploySource for the game-root pass (its own manifest, so
// undeploy takes it back out). Qt Core only; tested off a QTemporaryDir.

#include "bethesda_deploy.h"

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>

class GameAdapter;

namespace root_routes {

struct Routes {
    QString pakModsSubdir;          // "" = no pak mods for this game
    QString extenderPluginsSubdir;  // "" = the extender folder stays in Data/
    // Cyberpunk: a .archive/.xl that has no place in the game's tree belongs
    // in archive/pc/mod, and such a .reds in r6/scripts. "" = no such rule.
    QString looseArchiveSubdir;
    QString looseScriptSubdir;
    // The game's own top-level folders. A file a mod keeps under one of them
    // is where its author meant it: a RED4ext plugin's bundled scripts, a
    // REDmod's archives, a script in its mod's folder under r6/scripts. Those
    // are never routed.
    QStringList gameFolders = {};
    // The suffixes looseArchiveSubdir collects (GameAdapter::looseArchiveExts).
    QStringList looseArchiveExts = {QStringLiteral(".archive"), QStringLiteral(".xl")};
    // Half-Life, Half-Life 2: the engine reads mods from a folder of their own
    // (valve_addon/, hl2/custom/*), so the whole mod goes under this folder at
    // its own path - except a top-level folder that is one of gameFolders or
    // holds one of rootMarkerFiles (liblist.gam, gameinfo.txt: a game of its
    // own), which overlays the root as it stands. "" = no such rule.
    QString     looseContentSubdir = {};
    QStringList rootMarkerFiles    = {};
    // The Witcher 3: a top-level folder of the mod whose name starts with
    // "mod" belongs under mods/ keeping its own name, one starting with
    // "dlc" under dlc/ (GameAdapter::folderPrefixRoutes). "" = no such rule.
    QList<QPair<QString, QString>> folderPrefixRoutes = {};
    // Neverwinter Nights: a file goes to the folder its SUFFIX names - a .hak
    // to hak/, a .mod to modules/, everything else to override/ - whatever
    // the mod wrapped it in (GameAdapter::extensionRoutes). First match wins;
    // a suffix in no pair is left alone. Empty = no such rule.
    QList<QPair<QString, QString>> extensionRoutes = {};
    // UE4SS: a top-level folder of the mod that HOLDS one of these files is a
    // script mod and goes under `ue4ssModsSubdir` keeping its own name, which
    // is the name mods.txt has to use. Known by what is inside it rather than
    // by what it is called, because the name is the mod's and nothing else.
    // Empty = this game's script mods are not managed.
    QString     ue4ssModsSubdir = {};
    QStringList ue4ssMarkers = {QStringLiteral("Scripts/main.lua"),
                                QStringLiteral("dlls/main.dll")};
};

// The routes a game's adapter asks for. One place, so the deploy and the
// conflict scan cannot disagree about where a mod's files land.
Routes forAdapter(const ::GameAdapter *adapter);

// Where each of `modPath`'s ROUTED files lands, relative to the game root:
// mod-relative path -> destination-relative path, both lowercased. A file with
// no route is absent, and a caller keys it on its own path.
//
// The conflict scan needs this because a mod that ships a bare patch.fat and
// one that ships data_win32/patch.fat replace the same file, and keyed on the
// path inside the mod folder they look like two unrelated files. Pure apart
// from reading the mod folder, so it runs on the scan thread.
QHash<QString, QString> destinations(const QString &modPath, const Routes &routes);

// What of `modPath` goes where, relative to the game root.
//
// `claimedRels`, when given, collects the paths (relative to modPath) that the
// returned sources place, so an overlay caller can hand them to
// DeploySource::skipRels and not deploy the same file twice.
QList<bethesda_deploy::DeploySource> sourcesFor(const QString &label,
                                                const QString &modPath,
                                                const Routes &routes,
                                                QStringList *claimedRels = nullptr);

// True when the mod holds nothing BUT routed content (no plugin, no archive,
// no loose asset outside a routed folder) - so the Data/ pass must not fall
// back to deploying the whole folder into Data/.
bool onlyRoutedContent(const QString &modPath, const Routes &routes);

// Where the game keeps each of its own files of one kind, by name: the
// folders of `deployRoot`/`underDir` holding a file ending in `suffix`, keyed
// by that file's lowercased name, as paths relative to `deployRoot`. A name
// the game keeps in two folders is left out, since a loose file of that name
// could belong in either. Walks the game's tree, so it runs on the deploy
// worker, once the previous deployment is out and the tree is the game's own.
QHash<QString, QString> homesByName(const QString &deployRoot, const QString &underDir,
                                    const QString &suffix);

// `sources` with the loose `suffix` files of every whole-folder source - one
// that overlays a mod as it stands - aimed at the folder `homes` names for
// them. "Loose" is anywhere outside `underDir`/; each such file whose name
// `homes` knows becomes a source of its own, placed right after its mod's so
// the load order still decides, and the whole-folder source skips it. A file
// whose name `homes` does not know stays where the mod has it and is listed
// in `unrouted` as "<label>: <path in the mod>".
QList<bethesda_deploy::DeploySource>
routeByHome(const QList<bethesda_deploy::DeploySource> &sources,
            const QHash<QString, QString> &homes, const QString &suffix,
            const QString &underDir, QStringList *unrouted = nullptr);

// A framework SKSE plugin that moved its config files out of Data/ root into a
// dedicated subfolder at a specific major version (e.g. Base Object Swapper 4+
// reads *_SWAP.ini from Data/BaseObjectSwapper/, Keyword Item Distributor 5+
// reads *_KID.ini from Data/KeywordItemDistributor/).
struct PluginConfigRule {
    QString pluginDllRel;   // e.g. "SKSE/Plugins/po3_BaseObjectSwapper.dll"
    int     minMajor = 0;   // minimum DLL major version requiring targetSubdir
    QString suffix;         // e.g. "_SWAP.ini", "_KID.ini"
    QString targetSubdir;   // e.g. "BaseObjectSwapper", "KeywordItemDistributor"
};

// Standard Skyrim-engine (SE/AE/Enderal SE/Skyblivion/Skywind) config rules:
//   - Base Object Swapper v4+:      *_SWAP.ini -> BaseObjectSwapper/
//   - Keyword Item Distributor v5+: *_KID.ini  -> KeywordItemDistributor/
QList<PluginConfigRule> defaultPluginConfigRules();

// `sources` with top-level legacy config files (matching each active rule's
// `suffix`) routed into `rule.targetSubdir` whenever the installed framework
// DLL reports major version >= `rule.minMajor`.
//
// Each rule reads the DLL from `sources` first (last matching source in load
// order wins), falling back to `dataDir` for manually installed plugins. When
// a mod already ships a file of the same name (ignoring case) inside
// `<targetSubdir>/`, the root copy is skipped without overriding the author's
// subfolder copy.
//
// `routedLog`, when given, receives "<label>: <file> -> <targetSubdir>/<file>".
QList<bethesda_deploy::DeploySource>
routePluginConfigs(const QList<bethesda_deploy::DeploySource> &sources,
                   const QString &dataDir,
                   const QList<PluginConfigRule> &rules,
                   QStringList *routedLog = nullptr);

} // namespace root_routes

#endif // ROOT_ROUTES_H
