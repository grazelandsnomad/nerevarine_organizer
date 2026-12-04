#ifndef KCD_MODS_H
#define KCD_MODS_H

// kcd_mods - how a mod goes into a Kingdom Come: Deliverance game.
//
// Both games read mods from Mods/ in the install folder, and unlike every
// other game here they want ONE FOLDER PER MOD:
//
//     Mods/<id>/mod.manifest
//     Mods/<id>/Data/*.pak
//     Mods/<id>/Localization/*.pak
//
// The first game knows a mod by that folder's name. The second knows it by
// the <modid> in its mod.manifest, and will not load a mod that has no
// manifest. So each mod is given the folder its id names, and the id is the
// manifest's <modid> when it has one: the folder and the id are then one
// string, which is right for both games.
//
// Mods come packaged every way there is - the mod folder itself, a Mods/
// folder holding one or several, or bare .pak files with nothing around them
// - so the shape is worked out per mod. The few things that belong beside the
// game instead (a user.cfg, a DLL next to the exe) are left where the mod has
// them and overlay the install folder.
//
// Qt Core only; tested off a QTemporaryDir. None of this has been through a
// real install: the rules are Warhorse's modding wiki and what the Vortex
// extensions for both games do.

#include "bethesda_deploy.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace kcd {

// As the games and their tools spell them. The deploy lands on whatever
// spelling the install folder already has ("mods" is as common as "Mods").
inline constexpr char kModsDir[]      = "Mods";
inline constexpr char kManifestName[] = "mod.manifest";
inline constexpr char kOrderName[]    = "mod_order.txt";

// What a mod.manifest says, as far as placing the mod goes.
struct ManifestInfo {
    bool    found = false; // a mod.manifest is in the folder, readable or not
    QString modid;         // <info><modid>, the second game's name for the mod
    QString name;          // <info><name>, what the author calls it
};

// The mod.manifest directly in `folder`, under any spelling of its name.
// Manifests are written by hand, so one that is not well-formed XML still
// gives up its <modid> and <name> when those can be found in it.
ManifestInfo readManifest(const QString &folder);

// `text` as an id the second game accepts: lowercase letters and "_" only,
// a space becoming "_". Empty when nothing of `text` survives that.
QString slug(const QString &text);

// The folder under Mods/ a mod goes in, which is also its id:
//
//   1. the manifest's <modid>, as written, when it can be a folder name;
//   2. else its <name>, as slug() spells it - what the second game is said
//      to fall back on, and what Vortex's extension uses;
//   3. else `fallbackName` (the folder the mod sits in), the same way.
//
// Never empty: a name with nothing slug() can keep still gets an id of its
// own, the same one every time.
QString modFolderName(const ManifestInfo &manifest, const QString &fallbackName);

// What of the mod in `modPath` goes where, relative to the install folder.
// The first shape that fits:
//
//   1. mod.manifest at the top: the whole folder is one mod, to Mods/<id>.
//   2. Mod folders below it - a top-level folder with a manifest, or any
//      folder inside a top-level Mods/ - each to Mods/<id>. Whatever else is
//      there overlays the install folder.
//   3. No manifest anywhere, but the makings of a mod at the top: Data/ and
//      Localization/, a mod.cfg, bare .pak files. Those go under Mods/<id>,
//      a bare .pak into its Data/ (its Localization/ for a *_xml.pak).
//      Whatever else is there overlays the install folder.
//   4. Anything else overlays the install folder as it stands.
//
// A mod_order.txt a mod ships in its Mods/ is never placed: the game loads
// only what that file names, and one written for a single mod would switch
// every other mod off.
QList<bethesda_deploy::DeploySource> sourcesFor(const QString &label,
                                                const QString &modPath);

// -- what the deploy writes beside the mods ------------------------------
//
// Two files are made up rather than taken from a mod, and both are deployed
// like any mod's file, from a staging folder: the deploy then backs up what
// they displace, lists them in its manifest and takes them back out on
// undeploy, with nothing here to undo.

// A mod.manifest for a mod that came without one. The second game does not
// load a mod that has none.
QByteArray buildManifest(const QString &name, const QString &modid);

// The lines of Mods/mod_order.txt: one id a line, loaded top to bottom, the
// last one winning. The game loads ONLY what the file names - the second game
// applies that to Steam Workshop mods as well - so writing one must not switch
// off what was loading before:
//
//   - `existing` given (the install already has the file): its entries stay,
//     in their order, and that is all that stays. What the player left out of
//     their own list stays out.
//   - `existing` null (no file, so everything was loading): `workshop` and
//     then `byHand` are named first, which is the order the game uses by
//     itself.
//
// `ours`, in list order, always comes last, and is named once.
QStringList modOrder(const QStringList *existing, const QStringList &workshop,
                     const QStringList &byHand, const QStringList &ours);

struct Generated {
    // The sources handed in, then the generated files'.
    QList<bethesda_deploy::DeploySource> sources;
    int         ordered  = 0; // this list's mods named in mod_order.txt; 0 = none written
    int         kept     = 0; // entries named before them
    int         workshop = 0; // how many of those are Steam Workshop mods
    QStringList manifestsFor; // labels of the mods given a mod.manifest
};

// `sources` (as sourcesFor made them, in list order) plus a mod.manifest for
// every Mods/<id> none of them brings one for, and a mod_order.txt when they
// place at least one mod. `gameRoot` is read for what is already there, so it
// has to be the install as the player has it, with any earlier deployment
// taken out. `stagingDir` is emptied and rewritten. `workshopDir` is Steam's
// folder of Workshop mods for the game, which need not exist. `orderLabel`
// is the name the order file is deployed under.
Generated withGenerated(const QList<bethesda_deploy::DeploySource> &sources,
                        const QString &gameRoot, const QString &stagingDir,
                        const QString &workshopDir, const QString &orderLabel);

} // namespace kcd

#endif // KCD_MODS_H
