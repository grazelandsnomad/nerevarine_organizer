#pragma once

// mainwindow_internal - shared internals for the mainwindow_*.cpp translation
// units. mainwindow.cpp is split across several TUs (so they compile in
// parallel) that all define MainWindow methods; this header carries the few
// file-scope helpers that more than one of those TUs needs. Not part of the
// public surface - only the mainwindow_*.cpp files include it.

#include <QString>
#include <QStringList>

// The per-language rules file (translation_rules.h). Shared because the editor
// and the untranslated scan must resolve the very same file: the scan reads
// [ordinary] to decide whether a bare display name counts as translatable, and
// a user who edits the rules from the dialog would otherwise be editing a file
// the scan never opens. Defined in mainwindow_list.cpp.
QString translationRulesPathFor(const QString &language);

// LOOT game-id for a profile (empty => LOOT not applicable). Defined in
// mainwindow.cpp; used by the toolbar/menu gating there and the config TU.
QString lootGameFor(const QString &profileId);

// A program path as an Exec= / exec= value may be spelled.
//
// The Desktop Entry spec reserves space as the argument separator, so a path
// containing one must be double-quoted, and inside those quotes a backslash,
// a double quote, a backtick and a dollar must each be escaped. KIO parses a
// .protocol exec= the same way. This matters most for an AppImage, which has
// no fixed home and is routinely saved as
// "NerevarineOrganizer-0.77-x86_64 (1).AppImage" by a browser that has seen
// the file before: unquoted, the handler launch silently splits at the space
// and the nxm:// click appears to do nothing at all.
//
// Defined in mainwindow.cpp; used there and by the nxm registration TU.
QString desktopExecQuote(const QString &path);

// Nexus game domain for a profile - the <game> in nexusmods.com/<game>/mods/N.
// Usually the profile id itself, but a Skyrim AE profile must ask for
// skyrimspecialedition. Defined in mainwindow.cpp; used by the import TU when
// it has only the profile to go on (no mod URL to parse).
QString nexusDomainFor(const QString &profileId);

// Every Nexus section a profile's downloads can come from: nexusDomainFor()
// first, then the adapter's aliases (Mafia III's mafia3definitiveedition).
// One entry for every game but those.
QStringList nexusDomainsFor(const QString &profileId);

// Recursive-delete a set of mod folders without blocking the GUI.
//
// Can't defer the whole delete: the openmw.cfg sync that runs right after
// probes the disk (prepareForSync rescues an orphan-managed data= line whose
// folder still EXISTS with plugins), so a folder still present during that sync
// gets its data=/content= resurrected. So it vacates the real path
// synchronously with a same-filesystem rename (metadata-only, fast even on
// NTFS, and the part that matters for cfg correctness), then defers only the
// slow byte-delete of the renamed folder.
//
// Callers MUST have dropped every modlist reference to these paths first.
// Defined in mainwindow_install.cpp; used there and by the cleanup sweep.
void removeModFoldersAsync(QStringList paths);
// Delete folders already renamed aside (safefs::setAside), off the GUI thread.
void deleteSetAsideAsync(const QStringList &setAside);

// Resolve the two paths an OpenGothic profile needs, asking only for what is
// missing: the Gothic II game folder (what -g points at, and what mods deploy
// into) and the engine binary (which lives wherever the user built or unpacked
// it). Remembers both in Settings. False if the user backed out.
//
// Defined in mainwindow_deploy.cpp; used there for launching and in
// mainwindow.cpp when the profile is first created.
class QWidget;
bool opengothicResolvePaths(QWidget *parent, const QString &gameId,
                            QString &engine, QString &root);

// Suffix predicates for drop handling - used by the ModListWidget drop target
// (setup TU) and MainWindow's drag/drop events (home).
bool isInstallableArchiveSuffix(const QString &path);
bool isImportFileSuffix(const QString &path);

// Where each dropped local path goes. A folder is a mod as it stands; an
// archive is installed; a .txt/.wabbajack is a modlist to import. Anything
// else lands in `ignored` and is reported, because the list accepts any local
// path on a drop and silently discarded whatever these rules missed - a
// dropped folder looked accepted and did nothing (GitHub issue #2).
struct DroppedPaths {
    QStringList folders;
    QStringList archives;
    QStringList imports;
    QStringList ignored;
};
DroppedPaths routeDroppedPaths(const QStringList &paths);

