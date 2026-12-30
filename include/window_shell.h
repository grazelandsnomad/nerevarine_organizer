#pragma once

// WindowShell - what a flow may ask of the window.
//
// The flows (ImportFlow, DeployFlow, LibraryFlow, ...) are QObjects that own
// one concern each and talk to the window only through this interface: the
// rows (the model), the session (profile, paths, load order), persistence
// and the housekeeping the window does after a change, the install side it
// hands rows to, and the UI shell (a parent for dialogs, the status bar, the
// sticky banner, the deploy progress panel). MainWindow implements it; a
// test implements it over a ModlistModel and temp dirs with no widgets.
//
// Everything here is something several flows need. A thing only one flow
// needs stays in that flow.

#include "modentry.h"
#include "modlist_model.h"
#include "modrow.h"

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QUuid>

class ForbiddenModsRegistry;
class GameProfileRegistry;
class ModlistModel;
class NotifyBanner;
class QWidget;
class ScanOverlay;
class UndoStack;

// Which sticky banner is up, so a click on it routes to the right action.
enum class StickyKind { ViewSort, DeployHint, CaughtDownload, ListMissing };

// Where an imported list should go: the Wabbajack and umo imports both ask.
enum class ImportTarget { NewProfile, Replace, Cancel };

class WindowShell {
public:
    virtual ~WindowShell() = default;

    // --- The rows and the session ---------------------------------------
    virtual ModlistModel &model() = 0;
    // A row of the list or of the rows parked across a profile switch.
    virtual ModRow rowById(const QUuid &row) const = 0;
    virtual GameProfileRegistry *profiles() = 0;
    virtual bool    hasProfile() const = 0;
    virtual QString currentGameId() const = 0;     // empty without a profile
    virtual QString currentGameName() const = 0;
    // The language mods should be in (the modlist profile's, else the shared
    // setting); empty when nobody has been asked, and the caller falls back
    // to the system's. What pairs a translation with its mod by name.
    virtual QString translationLanguage() const { return {}; }
    virtual QString modsDir() const = 0;
    // The library moved: the mirror, the download queue and the profile follow.
    virtual void    setModsDir(const QString &dir) = 0;
    // False between a list going up and its install probe landing: the rows
    // are there but "installed" is still an assumption for some of them. The
    // deploy fingerprint is derived from exactly that, so judging a list in
    // this window produces a stale verdict for a list nobody touched.
    virtual bool installStatusSettled() const { return true; }
    // A Windows tool (TexGen, DynDOLOD, xEdit) is running in the game's
    // prefix right now. Its window is no longer modal, so the user can play
    // while an hour of DynDOLOD goes by - which means every path that writes
    // to the game folder has to ask first and stand down: the tool is reading
    // Data/ for the whole run, and a deploy under it would have it generate
    // from a mixture of two lists. False for a shell with no tools.
    virtual bool toolRunning() const { return false; }
    virtual QStringList loadOrder() const = 0;
    virtual void        setLoadOrder(const QStringList &order) = 0;
    virtual QString     modlistPath() const = 0;
    virtual QList<int>      rowOrderForPersist() const = 0;
    virtual QList<ModEntry> snapshotEntriesForPersist() const = 0;
    virtual QList<QPair<QString, QList<ModEntry>>> otherProfileModlists() const = 0;
    // How many of those modlists exist on disk and could NOT be read, as of
    // the last call above. A profile that has never been saved has no file
    // and does not count. Anything that decides a folder is unused needs
    // this: a sibling profile whose file failed to open makes every folder it
    // owns look like nobody's.
    virtual int                    unreadableProfileModlists() const          = 0;
    virtual UndoStack             *undo() = 0;
    virtual ForbiddenModsRegistry *forbidden() = 0;
    virtual QString openmwPath() const = 0;
    virtual void    setOpenmwPath(const QString &path) = 0;
    virtual QString openmwLauncherPath() const = 0;
    virtual void    setOpenmwLauncherPath(const QString &path) = 0;

    // --- Persistence, and the housekeeping after a change ----------------
    virtual void saveModList() = 0;
    virtual void flushPendingSave() {}
    virtual void loadModList(const QString &path, const QString &remapFrom,
                             const QString &remapTo) = 0;
    virtual void saveLoadOrder() = 0;
    virtual void reconcileLoadOrder() = 0;
    virtual void syncGameConfig() = 0;
    // Sort the plugins with LOOT and persist the result - the toolbar's "Sort
    // with LOOT" without its button. The LOD wizard ends with it, so freshly
    // generated DynDOLOD plugins land where LOOT's masterlist puts them
    // instead of merely at the end. Nothing happens without a LOOT binary or
    // on a game LOOT does not know; a shell with no sorter does nothing,
    // which is what a test wants.
    virtual void sortLoadOrderWithLoot() {}
    virtual void scanMissingMasters() = 0;
    virtual void scanMissingDependencies() = 0;
    virtual void scheduleSizeScan() = 0;
    virtual void updateModCount() = 0;
    virtual void updateSectionCounts() = 0;
    virtual void scheduleConflictScan() = 0;
    virtual void repaintList() = 0;

    // --- Rows moved or ticked by a flow ----------------------------------
    // What a tool's output folder needs once it is a row (lod_flow.h): ticked,
    // and at the bottom of the list, or right below the row it must override.
    // The defaults work on the model alone and are what a test's shell gets;
    // the window overrides them to go through its undo, view-sort and save
    // paths, exactly as a drag or a click on the checkbox would.
    virtual void setRowChecked(const QUuid &row, bool on)
    {
        if (ModRow r = rowById(row)) r->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    }
    virtual void moveRowToEnd(const QUuid &row)
    {
        const int r = model().findByRowId(row);
        if (r >= 0) model().move(r, model().count() - 1);
    }
    virtual void moveRowBelow(const QUuid &row, const QString &targetPath)
    {
        const int r = model().findByRowId(row);
        const int t = model().findByModPath(targetPath);
        if (r < 0 || t < 0 || r == t) return;
        // move() lands the row AT its destination in the post-move numbering:
        // from above, the target shifts up one, so `t` is right below it.
        model().move(r, r < t ? t : t + 1);
    }

    // --- The install side ------------------------------------------------
    // A folder on disk becomes a row (addModFromPath without a placeholder).
    virtual void installFolderAsMod(const QString &dirPath) = 0;
    // An archive on disk becomes a row, as dropping it on the window does.
    // The archive is COPIED, never consumed, so handing over a file from
    // another tool's cache (umo's archive-cache) leaves that cache intact.
    // `modPageUrl` is attached to the row when it is a real page, so the mod
    // keeps being update-checked; empty is fine.
    virtual void installArchiveAsMod(const QString &archivePath,
                                     const QString &modPageUrl) = 0;
    virtual bool downloadsIdle() const = 0;
    virtual int  checkUpdatesForMods(const QStringList &labels) = 0;

    // --- Profiles ---------------------------------------------------------
    virtual bool confirmReplaceModList() = 0;
    virtual bool ensureModsDirForActiveProfile() = 0;
    virtual int  createNewModlistProfile(const QString &suggestedName) = 0;
    virtual void switchToModlistProfile(int idx) = 0;

    // --- Questions a flow puts to the user --------------------------------
    // A flow that opens its own modal dialogs cannot be driven by a test, and
    // a flow nobody can drive is a flow nobody has run: the umo import was
    // written against a program that was not on the machine. So the asking
    // is the window's and the deciding stays in the flow.
    //
    // One line of text, trimmed; empty when cancelled or left blank.
    virtual QString askText(const QString &title, const QString &label,
                            const QString &initial) = 0;
    // New profile, replace the current list, or neither.
    virtual ImportTarget askImportTarget(const QString &title, const QString &body) = 0;
    // Tick some of `items`. An item whose `available` flag is false is shown
    // greyed and cannot be ticked, so what the user sees is the whole list and
    // not only the part that can be had. `notes` go under the list, one line
    // each. Returns the indexes ticked, in order; `cancelled` says whether
    // the dialog was dismissed, which an empty pick alone cannot.
    virtual QList<int> chooseFromList(const QString &title, const QString &header,
                                      const QStringList &items,
                                      const QList<bool> &available,
                                      const QStringList &notes, bool *cancelled) = 0;

    // --- The UI shell -----------------------------------------------------
    virtual QWidget *dialogParent() = 0;
    virtual void showStatus(const QString &msg, int ms) = 0;
    virtual NotifyBanner *notify() = 0;            // null without a window
    virtual StickyKind stickyKind() const = 0;
    virtual void setStickyKind(StickyKind kind) = 0;
    virtual ScanOverlay *deployOverlay() = 0;      // null without a window
    virtual void triageOpenMWLog() = 0;
    // The summary at the end of a long job: a message box in the window, a
    // record in a test. `warning` picks the icon.
    virtual void reportResult(const QString &title, const QString &body, bool warning) = 0;
};
