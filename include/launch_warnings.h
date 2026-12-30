#ifndef LAUNCH_WARNINGS_H
#define LAUNCH_WARNINGS_H

#include "kid_check.h"
#include "modlist_doctor.h"
#include "reshade_check.h"
#include "save_check.h"
#include "modentry.h"
#include "skse_check.h"
#include "vram_check.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

class ForbiddenModsRegistry;
class QWidget;

namespace launch_warnings {

struct Result {
    QStringList missingDeps;        // "Mod: Interface Reimagined - disabled"
    QStringList emptyInstalls;      // "Mod: no plugin files found on disk"
    QStringList forbiddenEnabled;   // "Mod: on the forbidden list (reason)"
    // Files the engine cannot load, per mod: nv-rs runs the game natively and
    // never loads an x86 DLL, so an NVSE plugin that is not built in does
    // nothing (nvrs.h). "Mod: nvse/plugins/x.dll, nvse_loader.exe".
    QStringList nativeRuntimeDlls;
    // The mod folder and the DLLs behind each of those rows, in the same
    // order, so "don't warn about these again" can record exactly what it saw.
    QList<QPair<QString, QStringList>> nativeRuntimeDllMods;
    // Half an archive, for a game whose archives come in pairs
    // (GameAdapter::archivePairExts). Far Cry 4's patch.fat indexes
    // patch.dat; one without the other installs cleanly and then stops the
    // game at boot. "Mod: patch.fat without patch.dat".
    QStringList unpairedArchives;
    // Loader files a GTA V mod ships (gtav::loaderPayload). Two ASI loaders
    // at once crash the game, and the managed copy is version-gated against
    // the game build outside this app, so a mod's own is never what runs.
    // "Mod: dinput8.dll, ScriptHookV.dll".
    QStringList gtavLoaders;
    // Loose RAGE assets that belong inside an archive (gtav::inArchiveAssets):
    // a handling mod is one handling.meta, and placed as a loose file it is
    // read by nothing. "Mod: handling.meta".
    QStringList gtavInArchive;
    // Packages for a third-party installer rather than game files
    // (GameAdapter::ExternalInstaller). Deploying one does nothing, and the
    // tool that can apply it rewrites the game's archives in place, which a
    // deploy here would revert without saying so. "Mod: _X.bin".
    QStringList externalInstaller;
    // Mods that are nothing but ReShade configuration, on a game with no
    // ReShade beside its program (reshade_check.h). The files deploy and the
    // row reads installed, and the mod cannot do anything at all until the
    // user installs the tool themselves. "Mod: ShaderToggler.ini".
    QStringList reshadeConfig;
    QString     reshadeExplain;
    // UE4SS script mods deployed into a game where UE4SS is not installed.
    // The folders are placed and mods.txt names them, and the loader that
    // would read either is not there - so they do nothing, in silence.
    QStringList ue4ssMods;
    QString     ue4ssExplain;
    // Script extender, filled in by addScriptExtender(). Notes are whole
    // sentences about the setup (the extender is for another game version, no
    // address library at all); stale rows are one per plugin that predates
    // the installed game, named by the mod that deployed it.
    QStringList scriptExtenderNotes;
    QStringList scriptExtenderStale;
    // How those rows end, counted over the rows actually shown. A plugin the
    // extender refuses is skipped and the game starts without it; one that
    // loads and then cannot read the address library takes the game down. The
    // two need different words, and saying the hard one for the soft case
    // sends people to fix something that is not broken - which is exactly
    // what this dialog did until it carried these.
    int         scriptExtenderRefused  = 0;
    int         scriptExtenderStopping = 0;
    // The acknowledgement entry for each refused row, ready for
    // Settings::setAcknowledgedSksePlugins. Only refused rows get one: a
    // plugin that stops the game is not an opinion to be dismissed.
    QStringList scriptExtenderAck;
    // The mod labels behind those rows, in the same order, so the caller can
    // find them in the list without picking a name back out of the text.
    QStringList scriptExtenderMods;
    // Those of them with no Nexus page on the row. "Check for updates" cannot
    // look at a mod it has no page for and never could, so the one thing the
    // dialog must not do is offer to check and then quietly leave it out.
    QStringList scriptExtenderUnlinked;
    // Why those rows are there, said once. Not counted and not a row: it is a
    // paragraph, and it goes in a label that wraps rather than in the
    // monospace list, which does not.
    QString     scriptExtenderExplain;
    // Plugins the newest save needs that will not load (save_check). Pressing
    // Continue with any of these gone is a crash on the loading screen, and
    // the game says nothing at all about why.
    QStringList saveMissing;
    QString     saveExplain;
    // Configs a distributor no longer reads where the mod put them
    // (kid_check). "Mod: BOOBIES_GENERAL_KID.ini".
    QStringList strayConfigs;
    // Said once above that list, same reasoning as scriptExtenderExplain.
    QString     strayConfigExplain;
    // The modlist doctor's four warnings (modlist_doctor.h), one row each: an
    // add-on whose feature INI the shader framework bundles, a voices-only
    // translation, two variants of one mod both active, configs for a
    // framework that is not installed. Warnings, never blockers.
    QStringList doctorObsolete;
    QStringList doctorTranslations;
    QStringList doctorVariants;
    QStringList doctorIdleConfigs;
    // Other windows holding video memory the game is about to ask for
    // (vram_check). "chrome: 525 MiB". Deliberately NOT part of total():
    // that count is read out as "warnings in your enabled modlist", and a
    // browser is not in the modlist. anything() is what gates the dialog.
    QStringList vramHolders;
    QString     vramExplain;

    int total() const {
        return missingDeps.size() + emptyInstalls.size() + forbiddenEnabled.size() +
               nativeRuntimeDlls.size() + unpairedArchives.size() +
               externalInstaller.size() + reshadeConfig.size() +
               ue4ssMods.size() +
               scriptExtenderNotes.size() +
               scriptExtenderStale.size() + strayConfigs.size() + gtavLoaders.size() +
               gtavInArchive.size() + saveMissing.size() + doctorObsolete.size() +
               doctorTranslations.size() + doctorVariants.size() +
               doctorIdleConfigs.size();
    }

    // Whether the dialog has anything to say at all. total() plus the rows
    // that are about the machine rather than the modlist.
    bool anything() const { return total() > 0 || !vramHolders.isEmpty(); }
};

// Walk the modlist rows (modlist::snapshotEntries of the list, or any
// QList<ModEntry>), collect launch-blocking warnings. Missing-master plugins
// are NOT reported: syncOpenMWConfig already suppresses them in the cfg, so
// warning on launch would be a false alarm.
//
// The delegate used to paint a red diamond over that same false alarm. It no
// longer does: the scan behind it now asks what the load order carries rather
// than what a mod folder contains, so the two halves of the app finally agree
// about which plugins are in the game. See openmw::carriedBy.
// `acknowledgedDlls`: the nv-rs profile's "I know" list (Settings, as
// nvrs::ackEntry writes it); a mod whose DLLs are on it is not a row.
// The files in `modPath` that are packages for a third-party installer, by
// suffix (GameAdapter::ExternalInstaller::exts), sorted and named without
// their folder. Pure: a path in, a list out, so the install-time warning and
// the launch scan ask the same question of the same mod.
QStringList externalInstallerPackages(const QString &modPath, const QStringList &exts);

Result scan(const QList<ModEntry> &rows,
            const ForbiddenModsRegistry *forbidden,
            const QString &gameId,
            const QStringList &acknowledgedDlls = {});

// Turn a skse_check verdict into rows for the dialog. The wording lives here
// rather than in skse_check so the module stays pure and so every key stays a
// literal T("...") the parity check can find. A verdict with nothing in it
// adds nothing.
//
// `rows` is the mod list, used for one question only: which of the named mods
// have no Nexus page, and so cannot be checked for the update the dialog is
// about to recommend. Omit it and that question goes unasked.
// `acknowledged` is Settings::acknowledgedSksePlugins: a row the user has
// already filed as known stays out of the result entirely.
void addScriptExtender(Result &into, const skse_check::Findings &findings,
                       const QList<ModEntry> &rows = {},
                       const QStringList &acknowledged = {});

// "<mod>\t<file>@<build date>" - one acknowledged script-extender plugin, as
// Settings::acknowledgedSksePlugins keeps them. The build date is the payload
// rather than the file name alone, so a plugin rebuilt for the current game is
// news again instead of staying silently dismissed.
QString skseAckEntry(const QString &mod, const QString &file,
                     const QDateTime &built);

// The same, for the save behind "Continue" (save_check.h). A verdict with
// nothing in it adds nothing, which is also what an unplayed profile gives.
void addSaveCheck(Result &into, const save_check::Findings &findings);

// The same, for configs a distributor stopped reading where the mod put them
// (kid_check.h). A verdict with nothing in it adds nothing.
void addStrayConfigs(Result &into, const kid_check::Findings &findings);

// A mod whose whole payload is a ReShade preset, where ReShade is not
// installed. Says which mods, and names the folder the tool has to go in, so
// the answer is actionable rather than "something is wrong". Nothing is added
// when ReShade is there or no mod is one of these.
void addReShade(Result &into, const reshade_check::Findings &findings);

// UE4SS script mods on a game with no UE4SS. `mods` are their row names,
// `dir` the folder its installer has to be pointed at; either empty says
// nothing. The check itself lives in deploy_flow, which is where the deploy
// root and the manifest are.
void addUe4ss(Result &into, const QStringList &mods, const QString &dir);

// The same, for other windows sitting on video memory (vram_check.h). Not a
// fault in anything and never a reason to cancel: the game will start, with
// a smaller budget than the card can give it. A verdict with nothing in it
// adds nothing, which is also what a machine with no nvidia-smi gives.
void addVramHolders(Result &into, const vram_check::Findings &findings);
// One finding as its row of prose - the same sentence the launch warnings
// and Tools > Check modlist health show. Exposed so the LOD wizard's final
// report can carry the headlines without re-wording them.
QString doctorRow(const modlist_doctor::Finding &finding);
// The doctor's findings as rows, one per finding (modlist_doctor.h).
void addDoctor(Result &into, const modlist_doctor::Findings &findings);
// The same findings as a report on their own, for Tools > Check modlist
// health: the sections with their rows, or the all-clear.
QString doctorReport(const modlist_doctor::Findings &findings);

struct Choice {
    bool proceed;      // false → user picked Cancel
    bool suppress;     // true → "don't warn me this session" was checked
    // true → the user asked to check the listed mods for updates. Implies
    // proceed == false: the answer to "are there newer builds" is worth
    // having before starting the game, not after.
    bool checkUpdates = false;
    // true → launch, and remember every DLL row shown as known (nv-rs).
    bool ackDlls = false;
    // true → "don't check this again", the permanent answer to the VRAM
    // rows. Writes the same setting the Settings menu toggles, so the box
    // in the dialog and the menu entry are two doors onto one switch rather
    // than two switches that can disagree.
    bool muteVram = false;
};

// The dialog's headline sentence for this result. Pulled out of showDialog
// because it is the one line that was wrong - it told people whose game would
// have started perfectly well that it would not - and a sentence that costly
// deserves a test that does not need a window to run.
QString headerFor(const Result &warnings);

// Modal "Launch with warnings" dialog. Each list caps at 15 entries with a
// "(+N more)" tail so huge modlists don't blow up the dialog.
Choice showDialog(QWidget *parent, const Result &warnings);

// isRebootPending() (Debian marker / Arch missing-modules) plus a blocking
// dialog. True means refuse the launch.
bool refuseIfRebootPending(QWidget *parent);

} // namespace launch_warnings

#endif // LAUNCH_WARNINGS_H
