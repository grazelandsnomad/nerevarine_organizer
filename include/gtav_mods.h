#ifndef GTAV_MODS_H
#define GTAV_MODS_H

// gtav_mods - how a mod goes into Grand Theft Auto V Enhanced.
//
// THE ONE THING TO KNOW: the game itself has no mod load path. It reads its
// own .rpf archives and nothing else. Everything here works only because two
// third-party files sit in the install folder:
//
//     OpenRPF.asi      reads replacement content out of mods/ (OpenIV.asi's
//                      replacement for the Enhanced edition)
//     xinput1_4.dll    Alexander Blade's ASI loader, which is what loads
//                      OpenRPF.asi itself and every other .asi
//
// and, on Linux, only because Proton is told to prefer that loader over its
// own (WINEDLLOVERRIDES="xinput1_4=n,b"). Deploying to a vanilla install puts
// files where nothing will ever read them and reports success - the failure
// this project refused to ship for GTA IV. So stackPresent() gates the lot.
//
// Those loader files are NOT managed here. They are version-gated against the
// game build by an external script (gtav-mods.sh), because Script Hook V
// carries a hard list of game builds and quits the game on one it does not
// know - so a mod that ships one is refused (loaderPayload, and the seeded
// forbidden list in forbidden_mods.cpp).
//
// WHAT GOES WHERE. One rule, which is the whole module:
//
//     content goes under mods/ , code goes at the install root
//
//   - a replacement archive (update.rpf, x64*.rpf, common.rpf, or a whole
//     update/ tree) goes under mods/ at the path the game knows it by;
//     deployed where the mod ships it, it would overwrite the game's OWN
//     archive instead of overriding it.
//   - an add-on pack's dlc.rpf goes to mods/update/x64/dlcpacks/<pack>/, and
//     the game loads it ONLY once dlclist.xml names it (dlcListWith).
//   - an .asi plugin, a .NET script under scripts/, a ReShade preset: those
//     the loader reads from the install root, so they overlay as they are and
//     need nothing from this module.
//
// WHAT THIS CANNOT DO. A loose .meta/.ymt/.ytd/.ydr (a handling mod is one
// file, handling.meta) belongs INSIDE update.rpf. Whether OpenRPF reads such a
// file from a mods/update/update.rpf/ *directory* instead is not documented:
// its own page only ever promises "modified RPF archives", while third-party
// managers write that loose path and expect it to work. Until a real install
// answers it, inArchiveAssets() reports those files and looseOverrideProven()
// decides whether they are routed or refused. Guessing would mean placing a
// file nothing reads, which is the one failure mode this module exists to
// avoid.
//
// Gen8 vs Gen9: a Legacy (GTA V Legacy) asset crashes the Enhanced edition.
// Nothing in a file name says which it is, so it cannot be detected - it is
// said once, at install, for anything from the Legacy Nexus section.
//
// Qt Core only; tested off a QTemporaryDir. Pure where it can be: paths in,
// values out.

#include "bethesda_deploy.h"
#include "forbidden_mods.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace gtav {

// The game id the Enhanced profile is registered under (game_adapters.cpp).
QString gameId();

// The install folder's own names, as the game and its tools spell them.
inline constexpr char kModsDir[]     = "mods";
inline constexpr char kScriptsDir[]  = "scripts";
inline constexpr char kDlcPacksRel[] = "mods/update/x64/dlcpacks";
// dlclist.xml as a loose override: a path INSIDE what the game knows as an
// archive. See looseOverrideProven().
inline constexpr char kDlcListRel[]  = "mods/update/update.rpf/common/data/dlclist.xml";
inline constexpr char kPackFile[]    = "dlc.rpf";

// -- the loader stack, which belongs to gtav-mods.sh --------------------

// The ASI loader + OpenRPF files this module requires and never installs.
// Matched without case, since a mod author's zip spells them any way.
QStringList loaderFileNames();

// What of the loader stack is missing from `gameRoot`, as the names above.
// Empty = a modded install. Non-empty = deploying would do nothing visible,
// and the caller must say so instead of reporting success.
QStringList missingStack(const QString &gameRoot);
inline bool stackPresent(const QString &gameRoot) { return missingStack(gameRoot).isEmpty(); }

// The loader files a mod folder ships, relative to it, sorted, matched
// without case. Non-empty = refuse: two ASI loaders crash the game, and
// Script Hook V's build gate lives in gtav-mods.sh. Empty for a folder that
// is not there.
//
// THIS, not the forbidden list, is what actually stops them: the loaders are
// not Nexus mods (Script Hook V is on dev-c.com, OpenRPF on GTA5-Mods), and
// the forbidden registry matches a Nexus game+id pair. The list below is the
// written record of the arrangement, shown in the manage dialog; the content
// rule is the block.
QStringList loaderPayload(const QString &modDir);

// The profile's forbidden list as it starts (forbidden_mods.cpp loads it the
// first time; from then on the file is the user's). The loader files, named
// with the pages they really come from, so the reason is in front of the user
// rather than in a comment.
QList<ForbiddenMod> forbiddenSeed();

// -- content that needs an archive editor -------------------------------

// The loose RAGE assets in a mod folder that belong inside an archive -
// .meta, .ymt, .ytd, .ydr, .ydd, .yft, .ybn - and are not already under a
// mods/ path of their own. Relative to the folder, sorted. These are what a
// handling or vehicle-replacement mod is made of.
QStringList inArchiveAssets(const QString &modDir);

// Has a real install shown that OpenRPF reads loose files from a
// mods/update/update.rpf/ DIRECTORY? Until it has, in-archive assets are
// reported rather than routed, and no dlclist.xml is written. Settings-backed
// so one verified session answers it for good; false by default, because the
// wrong answer here is the silent one.
bool looseOverrideProven();
void setLooseOverrideProven(bool proven);

// -- placing a mod ------------------------------------------------------

// `text` as a dlcpacks folder name. The game reads this name back out of
// dlclist.xml and opens a folder by it, so it keeps to ASCII letters, digits
// and "_", lowercased; a space, "-" or "." becomes "_" ("Charger 2.0" ->
// charger_2_0, not charger_20) and an accented letter is dropped rather than
// left to fail silently under Wine. Empty when nothing of `text` survives.
QString packSlug(const QString &text);

// The pack folder a dlc.rpf found at `relPath` inside a mod belongs in: the
// folder that holds it when that folder is not a layout name of the game's
// own ("dlcpacks", "x64", "update", "mods"), else `fallbackName` - the mod's
// own folder, which is what a mod shipping a bare dlc.rpf gives us. Never
// empty: the same mod always gets the same pack name.
QString packNameFor(const QString &relPath, const QString &fallbackName);

// What of the mod in `modPath` goes where, relative to the install folder.
//
//   1. every dlc.rpf -> mods/update/x64/dlcpacks/<pack>/dlc.rpf
//   2. a replacement archive or an update/ tree the mod ships at its top ->
//      the same path under mods/
//   3. a mods/ tree of the mod's own -> kept exactly as it is
//   4. everything else (an .asi, scripts/, a ReShade preset, a readme) ->
//      overlays the install folder where the mod has it
//
// `claimedRels` collects what the returned sources place, so the caller's
// whole-folder overlay can skip it (DeploySource::skipRels) and the same file
// is not deployed twice - root_routes::sourcesFor does the same.
QList<bethesda_deploy::DeploySource> sourcesFor(const QString &label, const QString &modPath,
                                                QStringList *claimedRels = nullptr);

// True when the mod holds nothing but content this module places, so the
// caller must not also overlay the whole folder onto the install root.
bool onlyPlacedContent(const QString &modPath);

// -- dlclist.xml --------------------------------------------------------

// The pack folders under `gameRoot`/mods/update/x64/dlcpacks, sorted. What a
// deployment has placed, which is what the list has to name.
QStringList deployedPacks(const QString &gameRoot);

// `vanilla` (the game's own dlclist.xml, read from the loose override that a
// human extracted once) with an <Item>dlcpacks:/<pack>/</Item> for each of
// `packs` that it does not already name, added last so the game's own 92
// packs keep their order. Returns an empty array when `vanilla` has no
// <Paths>/<DLCPacks> element to add to: a list is NEVER invented, because a
// wrong one leaves the base game's own packs unloaded - the same rule as the
// Gamebryo archive seed.
QByteArray dlcListWith(const QByteArray &vanilla, const QStringList &packs);

struct Generated {
    // The sources handed in, then the generated dlclist.xml's.
    QList<bethesda_deploy::DeploySource> sources;
    QStringList packs;        // packs this deployment places
    int         added = 0;    // entries added to the list
    // Why nothing was written, for the caller to show. Empty = written, or
    // there was nothing to write.
    QString     blocked;
};

// `sources` plus a dlclist.xml naming every pack they place.
//
// Refuses, with a reason in `blocked`, when it cannot be done honestly:
// looseOverrideProven() is false (the file would not be read), or `gameRoot`
// has no dlclist.xml to seed from (it lives inside update.rpf, and extracting
// it once with CodeWalker is the one step no Linux tool here can take).
// `stagingDir` is emptied and rewritten.
Generated withGenerated(const QList<bethesda_deploy::DeploySource> &sources,
                        const QString &gameRoot, const QString &stagingDir);

} // namespace gtav

#endif // GTAV_MODS_H
