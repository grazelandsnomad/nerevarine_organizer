#pragma once

// modlist_doctor - four things a Skyrim list can have wrong that no file
// conflict shows, found on the real list of 2026-12-16.
//
//   - An add-on made obsolete by its framework. Community Shaders 2.x bundles
//     the feature INIs that used to be separate mods (Cloud Shadows, Grass
//     Lighting, Light Limit Fix, ...). A standalone that still ships one of
//     them either overwrites the bundled file with an old one or is dead
//     weight. Known by content: any other mod shipping a Shaders/Features/*.ini
//     that the mod holding SKSE/Plugins/CommunityShaders.dll also ships. The
//     standalones that add INIs the framework lacks (SSGI, Skylighting,
//     Wetness Effects on that list) are not touched.
//   - A translation that is voices only. "Alternate Start - Castellano con
//     voces" once shipped sound/ and no plugin, so the English text slipped
//     through and nothing said so. The pairing comes from the names
//     (translation_names); the check is positive: the translation ships
//     sound/ and nothing that carries text - no plugin, no strings/, no
//     Interface/Translations - while its source has a plugin. The many
//     translations of SKSE mods that ship only an Interface/Translations
//     text file are complete and are not named (twelve of them on the real
//     list, which a "no plugin and no strings" rule flagged).
//   - Two variants of one mod both active. SMIM shipped SMIM-SE-Merged-All.esp
//     next to its NoRiftenRopes variants; all three ticked, three copies of
//     the same records fought. Known by their records: two plugins of one mod
//     overriding mostly the same records (plugin_records) are variants, a
//     main plugin and its small patch are not.
//   - Configs for a framework that is not there. SKSE/Plugins/InventoryInjector/
//     *.json from five mods read by nothing because InventoryInjector.dll was
//     missing. An explicit folder-to-DLL table: a generic "<Name>/ needs
//     <Name>.dll" rule fails on DynDOLOD_Data, IED, hdtSkinnedMeshConfigs and
//     Fonts, all on the same real Data/.
//
// kid_check's shape: gather() reads the mod folders and the deploy manifest's
// owners, path-explicit; evaluate() is pure. All four are warnings, surfaced
// with the launch warnings and from Tools > Check modlist health; the wording
// lives in launch_warnings.cpp.

#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>

namespace modlist_doctor {

struct ModInput {
    QString label;
    QString modPath;
    QString deployRoot; // install_layout::deployRoot; the folder deployed
    bool    enabled = false;
    bool    isMod   = true; // false for a separator, kept so indices match the pairing
};

struct TranslationPair {
    int translation = -1; // indices into the mods list
    int source      = -1;
};

struct SiblingVariants {
    int     mod = -1;
    QString pluginA, pluginB;
    int     shared = 0;
};

struct IdleConfigs {
    QString     folder; // under SKSE/Plugins, as deployed
    QString     dll;    // the one missing
    int         files = 0;
    QStringList mods; // who deployed the configs
};

struct Facts {
    QList<ModInput>        mods;
    QList<TranslationPair> pairs;
    int communityShaders = -1; // the last enabled mod shipping CommunityShaders.dll
    QHash<int, QStringList>
        featureInis; // mod -> lower-cased names under Shaders/Features
    QHash<int, QStringList> rootPlugins; // mod -> plugin file names at its deploy root
    QSet<int>               hasStrings;  // mods with a strings/ folder
    QSet<int>               hasSound;    // mods with a sound/ folder
    QSet<int>               hasInterfaceTexts; // mods with Interface/Translations
    QList<SiblingVariants>  variants;
    QList<IdleConfigs>      idle;
};

// Reads every ENABLED mod's deploy root (a Data/ wrapper looked through) and
// the deployed `owners` (lower-cased Data-relative path -> mod, from the
// deploy manifest); `dataDir` is where a framework DLL the manifest does not
// name may still be.
Facts gather(const QList<ModInput> &mods, const QList<TranslationPair> &pairs,
             const QHash<QString, QString> &owners, const QString &dataDir);

// Folder under SKSE/Plugins (lower-cased) -> the DLL that reads it (lower-cased).
const QHash<QString, QString> &frameworkDlls();

// One plugin as this check sees it: its file name, the records it overrides,
// the masters it declares, and whether the game will load it at all.
struct PluginFacts {
    QString       file;
    QSet<QString> overrides;
    QStringList   masters;      // as declared, in order
    bool          inGame = true; // false: the deploy holds it back (see below)
};

// Variants among one mod's plugins: pairs overriding at least `minShared`
// records and `minRatio` of the smaller set.
//
// A pair where one plugin declares the OTHER as a master is never a variant,
// whatever the overlap. That is not a heuristic: a plugin cannot load without
// its masters, so the two can never be alternatives to each other, and
// telling the user to "keep one" would stop the game loading.
//
// A plugin the game will not load (`inGame` false) is not paired either, for
// the same reason the missing-masters diamond asks the load order and not the
// mod folder (master_satisfaction::carriedBy): a plugin the deploy holds back
// is not in the game, so two of them cannot both be active and there is
// nothing to keep one of. The Spanish translation of JK's Interiors Patch
// Collection is the case that exposed it - it ships all 556 patches of the
// collection flat where the installer had chosen 51, so 508 landed in Data for
// mods that are not installed, and the check reported 67 pairs of them. One
// pair was real.
//
// The name test below catches the pairs that say "patch" out loud; this one
// catches the far larger set that does not. Fallout 4 previs patches are the
// case that exposed it - VehicleOverhaulContinued_Previs.esp is 93 KB against
// its base's 4.7 MB, masters it, rewrites 37 of its records to restore the
// precombines the base broke, and was reported as a competing variant.
QList<SiblingVariants>
siblingVariants(int mod, const QList<PluginFacts> &plugins,
                int minShared = 8, double minRatio = 0.8);

enum class Kind {
    ObsoleteShaderAddon,
    IncompleteTranslation,
    SiblingVariants,
    IdleConfigs
};

struct Finding {
    Kind        kind;
    QString     mod;    // the row to act on (IdleConfigs: the owners, joined)
    QString     other;  // the framework mod, the source mod, or the missing DLL
    QStringList detail; // the INIs, the two plugins and the count, the folder and count
};

struct Findings {
    QList<Finding>     items;
    [[nodiscard]] bool empty() const { return items.isEmpty(); }
};

Findings evaluate(const Facts &facts);

} // namespace modlist_doctor
