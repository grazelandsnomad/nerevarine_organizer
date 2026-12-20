#pragma once

// post_install - decision helpers for the optional prompts MainWindow fires
// after a mod is registered (groundcover, splash replacement, bundled-patch
// re-enable). Pulled out of addModFromPath so the detection rules are
// testable without QtWidgets.

#include "bethesda_loadorder.h"

#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>

namespace post_install {

// True if the mod looks like grass/groundcover OpenMW should manage via
// groundcover= lines. Matches "grass"/"groundcover" plus a curated list of
// named grass mods containing neither word.
bool looksLikeGroundcover(const QString &modPath, const QString &displayName);

// True when a plugin's file name says it DELETES grass rather than being
// grass - "deleted_groundcover.omwaddon" and friends, which tools like
// Groundcoverify/Greenmote generate.
//
// It matters because the two are told apart by name and nothing else, and
// the cost of guessing wrong is total: a plugin emitted as groundcover= is
// dropped from the load order (openmwconfigwriter.cpp), so a remover
// classified as grass never runs and the grass it was meant to delete stays.
// A remover is named after what it removes, so the substring rule catches
// every one of them.
bool nameSaysDeletesGroundcover(const QString &pluginFileName);

// Find a Splash/ dir of splash images in a mod. The mod root may BE the
// Splash dir, or a Splash/ subdir may sit up to three levels down. Absolute
// path, or empty if none.
QString findSplashDir(const QString &modRoot);

// (External data= dirs are parsed by openmw::externalDataPaths in
// openmwconfigwriter, not here.)

// Comparison key for a display name: lowercased, letters and digits only.
// "01 Grass for Remiros' Groundcover" -> "01grassforremiros...".
QString normalizeModName(const QString &s);

// True if `subfolderName` is a bundled-patch subfolder shaped
// "<N>[letter] <something> for <target>" whose normalized <target> contains
// the given already-normalized mod name. Normalized forms shorter than 4
// chars never match (avoids false hits on tiny names).
bool bundledPatchMatchesMod(const QString &subfolderName,
                            const QString &normalizedModName);

// The masters of a freshly installed mod's plugins that nothing in the list
// provides.
//
// Why at install time, when the deploy already checks this: the deploy is
// right but late. bethesda_loadorder::settle refuses to activate a plugin
// whose master is absent, because the game would stop loading on it, and the
// deploy report says so - but by then the row has read "installed", in green,
// since whenever the install was. Lux 7.0 installed without
// Lux - Resources.esp on 2026-12-20 and twelve plugins (Lux, Lux Orbis, every
// patch, both Spanish translations) quietly stayed out of the game. The
// lighting was unchanged and nothing in the window accounted for it.
//
// `mastersOfPlugins` is this mod's plugins, each with the masters it
// declares. `presentLower` is every plugin file name the list can provide,
// lower-cased, the game's own and THIS MOD'S OWN included - a plugin whose
// master is its sibling in the same archive is satisfied, and leaving those
// out would report every multi-plugin mod as broken.
//
// Returns bethesda_loadorder::Held so the caller hands it straight to
// bethesda_loadorder::missingMasters, which groups "this one file is missing
// and here is everything needing it" the way the deploy summary already does.
// Only `missing` is filled: the transitive case (a master that is present but
// itself held back) needs the whole load order and belongs to the deploy.
QList<bethesda_loadorder::Held> unmetMasters(
    const QList<QPair<QString, QStringList>> &mastersOfPlugins,
    const QSet<QString>                      &presentLower);

} // namespace post_install
