#pragma once

// lod_relevance - whether a change to the list could change the LODs.
//
// The ▲ LODs button reads a record written when the wizard last finished and
// compares it with the list as it is now. That record was a digest of every
// enabled row and the whole load order, so ANY change brought the button back
// red: on 2026-12-18 installing an SKSE DLL and a floating-damage UI mod -
// neither of which ships a mesh, a texture or a worldspace edit - asked for
// another hour of DynDOLOD for nothing.
//
// So the comparison is a diff, and each difference is judged. What distant
// LOD is made of: the models and textures of placed objects, the terrain and
// its textures, trees and grass, and the plugins that place, move or re-model
// any of that. A mod that ships none of those cannot change a LOD mesh or a
// LOD texture, whatever else it does to the game.
//
// Asymmetric on purpose, like the rest of this app's guesses: "this could
// matter" is cheap to say and only costs a button staying red, while "this
// cannot matter" hides work the user needs, so it is said only about a mod
// whose whole content has been looked at. A BSA is always "could", because
// what is inside it is not read.
//
// Qt Core only, no settings, path-explicit: the plugin walk reads record
// headers, never a body (plugin_deleted.h does the same for its own question).

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <optional>

namespace lod_relevance {

// The top-level record types whose presence means a generation could come out
// different: the worldspaces and cells where things are placed, and the base
// records whose models and textures the LOD is built from.
bool pluginMayChangeLod(const QString &pluginPath);

// The mod folder as it deploys: a BSA, a meshes or textures folder, DynDOLOD
// rules of its own, or a plugin that touches any of the above. `dataRoot` is
// the folder whose contents merge into Data/ (install_layout::deployRoot).
bool modMayChangeLod(const QString &dataRoot);

// The plugin file names directly in `dataRoot`, so a caller can take an added
// or removed mod's plugins out of a load-order comparison.
QStringList pluginsIn(const QString &dataRoot);

// What the LODs were generated from: the enabled mods with the dates that say
// whether one was reinstalled, and the load order.
struct Snapshot {
    QList<QPair<QString, QString>> mods;  // mod path, dateAdded
    QStringList                    order; // plugin file names, in load order

    [[nodiscard]] QString serialize() const;
    // Nothing for text that is not a record of this format - an older record
    // was a bare digest, and reading one as an empty snapshot would say the
    // LODs match a list of no mods at all.
    static std::optional<Snapshot> parse(const QString &text);
};

// Did anything the LODs depend on change between the two? `modsDir` resolves
// each mod's deploy root. A mod that came or went and cannot change LOD does
// not count, and neither do its plugins' places in the load order; anything
// else - a mod reinstalled, a LOD-bearing mod enabled or disabled, the rest
// of the order moving - does.
bool lodChanged(const Snapshot &recorded, const Snapshot &now, const QString &modsDir);

} // namespace lod_relevance
