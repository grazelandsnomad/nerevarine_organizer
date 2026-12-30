#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QPointer>
#include <QColor>
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QPersistentModelIndex>
#include <QMainWindow>
#include <QHash>
#include <QSet>
#include <QString>
#include <QUrl>
#include <QElapsedTimer>
#include <QUuid>

#include <expected>
#include <functional>
#include <memory>

#include "conflict_direction.h"  // Directions complete type: by-value slot arg below
#include "plugin_records.h"      // RecordClash likewise
#include "loadordercontroller.h" // TranslationCoverage likewise
#include "modlist_model.h"
#include "modlistview.h"
#include "data_folder_choice.h"
#include "modrow.h"
#include "window_shell.h"
#include "downloadqueue.h"
#include "installcontroller.h"   // for InstallController::VerifyFailKind in slot
#include "save_queue.h"          // serialized off-thread save writes (by-value member)
#include "nexusclient.h"
#include "game_detect.h"
#include "game_profiles.h"
#include "download_watch.h"   // Watcher* member, and StickyKind routing
#include "load_order_merge.h"
#include "modentry.h"
#include "deps_resolver.h"            // ModEntry complete type: QList<ModEntry> by value below
#include "game_runtime.h"             // game_runtime::Probe, cached per profile
#include "fomod_conditions.h"         // fomod::FileStateFn
#include "install_job.h"              // install_job::Work/Result by value below

struct FsProgress;
class QAction;
class QCloseEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;
class QTimer;
class QToolButton;
class QWidget;
class ModListDelegate;
class ScanOverlay;
class NexusClient;
class NexusController;
class UndoStack;
class ZoomController;
class FilterBar;
class NotifyBanner;
namespace ReviewUpdates { struct Candidate; }
class ColumnHeader;
class ForbiddenModsRegistry;
class ToolbarCustomization;
class ScanCoordinator;
class BackupManager;
class BulkInstallQueue;
class ImportFlow;
class DeployFlow;
class LibraryFlow;
class LodFlow;

class MainWindow : public QMainWindow, public WindowShell {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() = default;

    // --- WindowShell: what the flows may ask of the window ---------------
    // The one-liners live in mainwindow.cpp; the methods the window already
    // had are the overrides themselves (declared below with `override`).
    ModlistModel &model() override { return m_model; }
    GameProfileRegistry *profiles() override { return m_profiles; }
    bool    hasProfile() const override;
    QString currentGameId() const override;
    QString currentGameName() const override;
    QString modsDir() const override { return m_modsDir; }
    void    setModsDir(const QString &dir) override;
    // A Windows tool is running in the game's prefix: its window no longer
    // blocks this one, so the paths that write to Data/ ask this first.
    bool toolRunning() const override { return m_toolRunning; }
    bool installStatusSettled() const override
        { return m_installProbeSettled == m_installProbeGen; }
    QStringList loadOrder() const override { return loadOrderRef(); }
    void        setLoadOrder(const QStringList &order) override { loadOrderRef() = order; }
    UndoStack             *undo() override { return m_undoStack; }
    ForbiddenModsRegistry *forbidden() override { return m_forbidden; }
    QString openmwPath() const override { return m_openmwPath; }
    void    setOpenmwPath(const QString &path) override;
    QString openmwLauncherPath() const override { return m_openmwLauncherPath; }
    void    setOpenmwLauncherPath(const QString &path) override;
    void scheduleSizeScan() override;
    void repaintList() override;
    void installFolderAsMod(const QString &dirPath) override;
    void installArchiveAsMod(const QString &archivePath,
                             const QString &modPageUrl) override;
    void                   setRowChecked(const QUuid &row, bool on) override;
    void                   moveRowToEnd(const QUuid &row) override;
    void          moveRowBelow(const QUuid &row, const QString &targetPath) override;
    bool downloadsIdle() const override;
    QWidget *dialogParent() override { return this; }
    void showStatus(const QString &msg, int ms) override;
    NotifyBanner *notify() override { return m_notify; }
    StickyKind stickyKind() const override { return m_stickyKind; }
    void setStickyKind(StickyKind kind) override { m_stickyKind = kind; }
    ScanOverlay *deployOverlay() override { return m_deployOverlay; }
    void triageOpenMWLog() override;
    void reportResult(const QString &title, const QString &body, bool warning) override;

signals:
    // The installed-games sweep landed: m_gameDetect holds the new answer.
    void gameDetectUpdated();

public slots:
    void handleNxmUrl(const QString &url);
    // Drag-drop entry point for archives. Public so the nested QListWidget
    // subclass in the .cpp can reach it without a friend.
    // `nexusUrlHint` is stamped onto the new row when the caller could work
    // out which mod page the archive came from (a manual download's file name
    // carries its mod id), so a hand-installed mod still gets update checks.
    void installLocalArchive(const QString &archivePath,
                             const QString &nexusUrlHint = {});
    // Files dropped on the list from outside: archives install, lists import.
    void onLocalFilesDropped(const QStringList &paths);
    // Web links dropped on the list: a Bethesda.net Creation page becomes a row.
    void onWebLinksDropped(const QStringList &urls);
    // A Bethesda.net Creation page's address (pasted, dropped or typed) as a
    // waiting row: the game downloads it, the next Deploy or Start takes the
    // files over (creations.h). True when a row was added or selected.
    bool addCreationRow(const QString &url);

private slots:
    void onAddSeparator();
    void onAddMod();
    void onInstallArchive();   // file picker -> installLocalArchive, what a drop does
    void onAddFromBethesdaNet();   // a Creation page's address -> addCreationRow
    // Shared insert for onAddSeparator (append) and "Add separator above".
    // targetRow clamped to [0, count]. Never spawn collapsed - it'd land between
    // a collapsed neighbour and its hidden children and swallow that section.
    void addSeparatorAtRow(int targetRow);
    void onRemoveSelected();
    void onMoveUp();
    void onMoveDown();
    void onCheckUpdates();
    // The toolbar's Check Updates button: a check, or Update All while the
    // last check's finds wait (updateCheckUpdatesButton says which).
    void onCheckUpdatesButton();
    // Start every update a check found this session that nothing has
    // started since (ModlistModel::pendingUpdateRows), no questions asked.
    void onUpdateAll();
    // The same check narrowed to named mods, for the launch dialog's "check
    // these for updates". Labels are matched against each row's display name,
    // which is what the deploy manifest recorded them as. Returns how many
    // rows were actually checked, which is not always how many were asked
    // for: a label with no matching row is skipped rather than counted.
    int  checkUpdatesForMods(const QStringList &labels) override;
    void onCheckUpdatesFinished(int foundCount, int supersededCount);
    void onTitleFetched(const QUuid &row, const QString &name);
    // A download is under way for a file whose name says it is built for the
    // other Skyrim runtime. Warns and names the file that fits this profile.
    void onModFileSiblings(const QUuid &row, const QString &chosenName,
                           const QStringList &siblingNames);
    void onExpectedChecksumFetched(const QUuid &row, qint64 fileId,
                                   const QString &fileName, const QString &md5,
                                   qint64 sizeBytes);
    void onFileListFetched(const QUuid &row,
                           const QString &game, int modId,
                           const QList<NexusClient::FileEntry> &files);
    void onFileListFetchFailed(const QUuid &row, const QString &reason, int httpStatus);
    void onDependenciesScanned(const QUuid &row,
                               const QString &game, int modId,
                               const QString &title,
                               const QStringList &presentDeps,
                               const QList<int> &missing,
                               const QList<deps::ClassifiedDep> &classified,
                               int gameIdNumeric);
    void onDependencyScanFailed(const QUuid &row,
                                const QString &game, int modId);
    void onVerificationStarted(const QString &archivePath);
    void onArchiveVerified(const QString &archivePath, const QUuid &installToken);
    void onArchiveVerificationFailed(const QString &archivePath,
                                     const QUuid &installToken,
                                     InstallController::VerifyFailKind kind,
                                     const QString &actual,
                                     const QString &expected);
    void onExtractionSucceeded(const QString &archivePath,
                               const QString &extractDir,
                               const QString &modPathIn,
                               const QUuid &installToken);
    void onExtractionFailed(const QString &archivePath,
                            const QString &extractDir,
                            const QUuid &installToken,
                            InstallController::ExtractFailKind kind,
                            const QString &detail);
    void onExtractionCancelled(const QString &archivePath,
                               const QString &extractDir,
                               const QUuid &installToken);
    void onReviewUpdates();
    void onContextMenu(const QPoint &pos);
    void onItemDoubleClicked(ModRow item);
    void onSetApiKey();
    void onSetTranslateProvider();
    void onSetModsDir();
    void onSetLanguage(const QString &language);
    // Dependency canvas: draws the DependsOn web and applies edits back
    // through the same write path the "Required mods" dialog uses.
    void onDependencyGraph();
    void onAnimTick();
    void onSortByDate();
    void onSortBySize();
    void onSortSeparators();
    // Sort by Size / Date is a TEMPORARY view sort: it reorders only the
    // display, never the saved load order. enterViewSort() stamps each row's
    // current (saved) position into ModRole::SortAnchor once and flags the lens
    // active; every persistence walk then goes through rowOrderForPersist() so
    // what's written to disk stays in the saved order. The lens ends via
    // resetToSavedOrder() (restore the saved order to the display) or
    // dropViewSortKeepingOrder() (a deliberate reorder commits the current
    // display as the new saved order).
    void enterViewSort();
    void resetToSavedOrder();
    void dropViewSortKeepingOrder();
    void clearViewSortState();   // cosmetic reset on list rebuild (banner + flag)
    QList<int> rowOrderForPersist() const override;
    QList<ModEntry> snapshotEntriesForPersist() const override;
    // Rotation-proof good-state checkpoint of the current saved order, taken
    // right before any sort so a scrambling sort is always recoverable. Cheap
    // on purpose (no syncGameConfig/scans, unlike saveModList): call before the
    // view-only Size/Date sorts too, so it must stay light.
    void checkpointBeforeSort();
    void onInspectOpenMWSetup();
    void onInspectConflicts();
    void onTriageOpenMWLog();
    void onModlistSummary();
    void onToggleTheme();           // flip light <-> dark, persist, update button
    // Zip modlist + load-order files, openmw.cfg, the tail of OpenMW.log, and a
    // system summary into nerev_diagnostics_<timestamp>.zip for bug reports.
    // Asks where to save, reveals when done. No network, no PII beyond modlist.
    void onCreateDiagnosticBundle();

    // Cheap entry points: just (re)arm a debounce timer. Real work runs on a
    // QtConcurrent worker and posts results back to the UI.
    void scanMissingMasters() override;   // schedule a missing-master rescan
    void scanMissingDependencies() override; // in-memory DependsOn -> warning-icon sweep

    void switchToGame(int idx);
    // Switch modlist profile within the current game: save current modlist +
    // load order to the OLD profile, flip the active index, point m_modsDir at
    // the new modsDir, reload from the NEW profile, re-sync openmw.cfg.
    void switchToModlistProfile(int idx) override;
    // Create/clone/rename/delete dialog for the current game.
    void onManageModlistProfiles();
    // New empty profile (profile menu, Wabbajack-into-new-profile flow).
    // Returns the new index, or -1 if cancelled / bad name. Does NOT switch.
    int  createNewModlistProfile(const QString &suggestedName = QString()) override;
    QString      askText(const QString &title, const QString &label,
                         const QString &initial) override;
    ImportTarget askImportTarget(const QString &title, const QString &body) override;
    QList<int>   chooseFromList(const QString &title, const QString &header,
                                const QStringList &items, const QList<bool> &available,
                                const QStringList &notes, bool *cancelled) override;
    // Make sure the active profile has a modsDir before installing into it;
    // fires the "where to store this profile's mods?" prompt when empty. True if
    // a dir exists after, false on cancel. No-op when set.
    bool ensureModsDirForActiveProfile() override;
    // Profile/game switches used to destroy in-flight install placeholders
    // (status==2 items) with the rest of the rows, leaving InstallController's
    // handlers with a dangling pointer and an "aborted" mod. These park the
    // items per-profile before the clear and restore them after loadModList,
    // so an FNV->Morrowind->FNV trip mid-extract finds the install still
    // running. Token = "<gameId>__<profileName>".
    QString currentProfileKey() const;
    void    strandInflightInstalls();
    void    restoreStrandedInstalls();
    // Detect an external (non-OpenMW) game in Steam/Heroic/Lutris, prompt for
    // the exe if not found, create a profile and switch. From pinned-game menu.
    // True once a profile for gameId is the active one - whether it already
    // existed or was just made. False when the user backed out of locating
    // the game, so a caller that was going to install into it can abort
    // instead of falling back to whatever list was open.
    bool addAndDetectGame(const QString &gameId, const QString &displayName);
    // Offer a mod archive that just landed in the download folder. Only runs
    // for a profile whose game has no mod-manager download route at all.
    void onDownloadCaught(const QString &path);
    // The install question for a caught download, with the mod page it will
    // carry (empty: none).
    void confirmCaughtDownload(const QString &path, const QString &url);
    // For a game Nexus files in more than one section (Mafia III): ask each
    // which of its pages lists this archive, then confirm - or, when none or
    // both do, or Nexus cannot be asked, put the choice to the user.
    void resolveCaughtSection(const QString &path, int modId, const QStringList &domains);
    void askCaughtSection(const QString &path, int modId, const QStringList &domains);
    // Start or stop that watcher for the current profile.
    void updateDownloadWatch();
    // The tail of addAndDetectGame: mods dir + profile creation, once the game
    // has been located (by .exe, or by folder for OpenGothic).
    void createGameProfile(const QString &gameId, const QString &displayName);
    void onCurrentModChanged(ModRow current, ModRow previous);

    bool eventFilter(QObject *obj, QEvent *event) override;

    // Drop installable archives (.7z/.zip/.rar/.fomod) onto non-list areas;
    // ModListWidget::dropEvent forwards external file drops here.
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent  *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    // -- Breaking someone else's declared dependency ------------------
    //
    // What the user chose when told an action leaves declared dependencies
    // unmet. ProceedAndCascade means they asked for the dependents to be
    // dealt with too, and `cascadeRows` says which.
    enum class DepBreak { Cancel, Proceed, ProceedAndCascade };

    // Front an action that would newly break dependents. `after` is the
    // hypothetical modlist the action would produce. Returns Proceed
    // immediately when nothing breaks, so callers need no guard of their own.
    //
    // `disable` applies the same action to a row when computing the cascade
    // closure; pass {} for actions with no in-place equivalent.
    DepBreak confirmDependencyBreakage(
        const QList<deps::ModEntry> &before,
        const QList<deps::ModEntry> &after,
        const QString &body,
        const QString &cascadeLabel,
        const QString &leaveLabel,
        bool includeDisabled,
        const std::function<void(deps::ModEntry &)> &disable,
        QList<int> *cascadeRows);

    // Rows unticked since the last event-loop turn, checked in one batch.
    void checkPendingDisables();
    // Turn `rows` on or off as one gesture: one undo step, one save, one
    // dependency question, and the per-row count/recount burst suppressed.
    // Rows already in the wanted state, and separators, are dropped first
    // (bulk_check.h). Backs Enable/Disable All, Selected and per-section.
    void applyCheckState(const QList<int> &rows, bool enable);
    // Mods > Enable/Disable All. Acts on the rows a text filter leaves
    // showing when one is active, on every mod row otherwise.
    void setAllModsEnabled(bool enable);

    void setupMenuBar();
    void setupToolbar();
    void setupCentralWidget();

    void saveModList() override;
    void flushPendingSave() override;
    // The save a switch needs: persist the rows and the load order, and skip
    // the phases that only decorate rows about to be destroyed or rewrite the
    // config of the game being left. Those are re-run for the game being
    // switched to, by its own load. Measured together at 254 ms of a 620 ms
    // save on 438 rows, and 33 s of a cold one.
    void saveModListForSwitch();
    // Debounced save (150ms) for high-traffic mutation sites (drag reorder,
    // hold-to-repeat move, rapid favorite/collapse toggles); calls within the
    // window collapse to one saveModList(). Sync saveModList() stops this timer
    // at entry so a sync caller (closeEvent, profile switch, undo apply) can't
    // be raced by a stale schedule.
    void scheduleSaveModList();
    // Surface a worker-thread file-write failure on the UI. The async save chain
    // (saveModList + syncOpenMWConfig) hits disk on QtConcurrent to kill the grey
    // freeze, but a QFile::open failure there (read-only mount, AppImage wrong
    // dir, full disk) used to vanish into log.txt with no user signal. Workers
    // invokeMethod this via QPointer<MainWindow> so it runs on the UI thread,
    // then NotifyBanner flashes a 7s red banner naming the failed file.
    void onAsyncWriteFailed(const QString &filePath, const QString &reason);
    // Persist one placeholder row's state into a SPECIFIC profile's modlist file
    // - for when an InstallController signal lands while the user is on another
    // profile. Replaces or appends the entry matching `placeholder`'s
    // installToken. Touches nothing else (not m_modList, load order, openmw.cfg,
    // or saveModList's side effects). No-op when the token is null or the path
    // won't resolve.
    void saveModListFor(const QString &profileKey, ModRow placeholder);
    // Pull the other profiles' mod folders into the page cache on a worker,
    // so the install probe is the warm case when one of them is opened. See
    // install_layout::folderHasContent for what that probe costs cold.
    void warmOtherProfileFolders();
    // What the install-probe worker brings back: an install answer per mod
    // folder it opened, and the paths whose written-down scan it found out of
    // date. See loadModList for the two jobs it does in one pass.
    struct InstallProbe {
        QList<QPair<QString, bool>> answers;
        QStringList stale;
        // Which loadModList this pass belongs to. A switch can start a second
        // list while the first probe is still out; without this the older
        // pass marks the list settled and writes its answers onto rows it
        // never saw, which with path matching can be another profile's.
        quint64 gen = 0;
        // True when every cached mod under the root was checked in this pass,
        // which is what lets the root's time be recorded as current. The root
        // travels with it: a pass can land after the user has switched to
        // another profile, and recording that one as checked would be a lie.
        bool verified = false;
        QString root;
    };
    // Those answers, back on the UI thread: drop the stale scans, correct the
    // rows, then run what was waiting on them.
    void applyInstallProbe(const InstallProbe &r);
    // When the Nexus allowance frees up, in words. See rateLimitWhen.
    QString rateLimitWhen() const;
    // Say something about checking for updates, in the status bar and in the
    // banner at the top. statusMs 0 leaves the status message up until
    // something replaces it, which is what a check in progress wants.
    void sayAboutChecking(const QString &msg, int statusMs = 4000);
    // The blue the "all mods are up to date" banner has always used.
    static constexpr const char *kCheckBannerColour = "#1a6fa8";

    // A batch-update row the auto-pick could not answer for, with the file
    // list its reply already carried - so asking the user costs no second
    // request. Drained one dialog at a time by drainPickQueue.
    //
    // Queued rather than shown on the spot because the decision is made
    // inside a reply handler, and a modal dialog there runs a nested event
    // loop that delivers the rest of the batch's replies - each of which
    // would open another dialog on top. One at a time, from a clean stack.
    struct PendingPick {
        QUuid   row;
        QString game;
        int     modId = 0;
        QList<NexusClient::FileEntry> files;
    };
    QList<PendingPick> m_pickQueue;
    bool               m_pickDraining = false;
    // Set when the user says "skip the rest" in a picker; cleared per drain.
    bool               m_pickSkipRest = false;
    // How many pickers this drain has shown and how many it will, for the
    // "File 2 of 5" line. Read by the picker in onFileListFetched.
    int                m_pickServed = 0, m_pickTotal = 0;
    void drainPickQueue();
    // Put a batch row in that queue and arrange for the drain. Takes the file
    // list the reply already carried, so the picker costs no second request.
    void queuePickForBatch(ModRow item, const QString &game, int modId,
                           const QList<NexusClient::FileEntry> &files);
    // Anything that reads "installed" - the deploy fingerprint, the config
    // write, the load-order prune - has to wait between a list going up and
    // its probe landing, or it judges a list the app does not know yet.
    // Counted rather than flagged: a bool cannot tell the probe for the list
    // on screen from one still in flight for the list before it.
    quint64 m_installProbeGen     = 0;   // bumped by each list that probes
    quint64 m_installProbeSettled = 0;   // the last one whose answers landed
    // A config write was asked for while the list was unsettled, and withheld.
    // applyInstallProbe runs it once the answers are in.
    bool m_syncDeferred = false;
    // Both of the above, with the one difference between them.
    void doSaveModList(bool leavingProfile);
    // Absolute modlist path for a profile key (the <gameId>__<profileName> form
    // currentProfileKey emits). Empty when no profile matches.
    QString modlistPathFor(const QString &profileKey) const;
    // Share a mod into another profile WITHOUT copying files: append a row for
    // `source` (same ModPath) to `targetProfileKey`'s modlist, deduping if it
    // already references the mod. copyConfig carries enabled/FOMOD/annotation/
    // deps; else the row starts disabled at defaults. Writes the foreign file
    // synchronously; never targets the active profile. False on resolve/write
    // failure.
    bool shareModIntoProfile(const ModEntry &source,
                             const QString &targetProfileKey, bool copyConfig);
    // True when a non-active profile references this exact (cleaned) mod folder
    // - keeps a disk delete from wiping files a shared-into profile points at.
    bool modPathReferencedByOtherProfile(const QString &cleanPath) const;
    // Parse the on-disk modlist of every profile except the active one. The
    // active profile is excluded because callers hold it live in m_modList,
    // where it may already differ from the file.
    QList<QPair<QString, QList<ModEntry>>> otherProfileModlists() const override;
    int                                    unreadableProfileModlists() const override;
    // Set by the call above; see its declaration in window_shell.h.
    mutable int m_unreadableProfiles = 0;
    // Find an in-flight placeholder by InstallToken: m_modList first, then
    // m_strandedInstalls (parked across profile switches). When found in a
    // stranded bucket, `outProfileKey` (if non-null) gets the bucket key for
    // saveModListFor. nullptr on no match.
    ModRow findPlaceholderByToken(const QUuid &installToken,
                                            QString *outProfileKey = nullptr) const;
    // The row with this identity (mod_row::rowId) in the active list or the
    // stranded-install buckets, or nullptr when it is gone. Everything that
    // answers later - the Nexus controller, the download queue, the bulk
    // install queue - names rows this way and holds no item, so a removed
    // row, a cleared list or an undo that rebuilt every item turns into a
    // null here instead of a freed pointer. Resolve again after any modal
    // dialog inside a slot: rows can be removed while one is open.
    ModRow rowById(const QUuid &row) const override;
    // rowById for a controller reply: a miss is logged and the row is dropped
    // from the id-keyed side tables.
    ModRow replyRow(const QUuid &row, const char *what);
    void loadModList(const QString &path = QString(),
                     const QString &remapFrom = QString(),
                     const QString &remapTo   = QString()) override;
    void syncOpenMWConfig();
    bool confirmReplaceModList() override;
    void onViewChangelog(ModRow item);
    void onNewModList();
    // Make this app the handler for nxm:// links, rewriting the .protocol and
    // .desktop files when they are missing or name a binary that moved.
    // False means the handler is NOT in place and the user has been told why.
    bool checkNxmHandlerRegistration();
    // Settings -> Register nxm:// handler: the same thing on demand, with an
    // answer either way. The wizard's checkbox was the only way in before, so
    // clearing it (or a desktop that lost the association) left the website's
    // "Mod Manager Download" button doing nothing and no way to put it back.
    void onRegisterNxmHandler();
    void checkDesktopShortcut();
    void collapseSection(ModRow sep, bool collapse);
    // A row the user just moved stays in view: a collapsed section it landed
    // in opens. Hidden rows keep their flag when they move, so without this a
    // mod moved under a "+" header looks fine until the next load hides it.
    void revealMovedRows(const QList<ModRow> &rows);
    // Which folders of one mod the game is told to load, and the dialog that
    // lets the user switch them off one by one.
    [[nodiscard]] QList<data_folder_choice::Folder>
        dataFoldersOf(const QString &modPath) const;
    void chooseDataFolders(const QString &modPath);
    void onEditSeparator(ModRow item);
    // F2, and the context menu's Rename: open the in-place editor on a row.
    void beginInlineRename(ModRow item);
    // Commit one: what the typed name means comes from mod_row::renameFor,
    // so the inline editor and the two dialogs agree.
    void applyRowRename(ModRow item, const QString &typed);

    // (installLocalArchive is public: so the inline ModListWidget drop handler
    // can queue-dispatch to it without a friend.)
    void sendSelectedToSeparator(ModRow sep);
    void openSendToDialog();
    // Bulk-move selection to row 0 or past the last row, keeping relative order.
    // "Send to -> Top / Bottom".
    void sendSelectedToEdge(bool toBeginning);
    void updateModCount() override;
    // adoptInPlace: the folder is already on disk and replaces nothing (a
    // dropped folder, an imported openmw.cfg data path), so the same-name
    // sibling cleanup - which exists for a re-downloaded archive landing
    // beside its own older copy - must stay out of it.
    void addModFromPath(const QString &dirPath, ModRow placeholder = nullptr,
                        bool adoptInPlace = false);
    // A folder dropped on the window or the list becomes a row where it lies.
    void registerDroppedFolder(const QString &dirPath);
    void purgeDuplicatePlaceholders(ModRow installed);

    // Optional prompts addModFromPath fires once a mod is registered. Each is
    // self-guarding (no-op when N/A) so the call site stays three plain calls;
    // the "what counts as X" checks live in post_install:: to stay testable.
    // modRoot is the installed mod's folder.
    //   groundcover:   offer to manage a grass mod via groundcover= lines.
    //   splash:        offer to clear the base-game splash so the mod's shows.
    //   bundled-patch: re-enable "<N> ... for <ThisMod>" subfolders in other
    //                  mods that were auto-skipped while this mod was absent.
    //   unmet masters: say so when a plugin of the mod just installed needs a
    //                  file nothing in the list has. The deploy would hold it
    //                  out of the load order silently; this is the moment the
    //                  user can still act on it (post_install::unmetMasters).
    void runGroundcoverHelper(ModRow item, const QString &modRoot);
    void runSplashScreenHelper(const QString &modRoot);
    void offerBundledPatchReenable(ModRow item);
    void warnAboutUnmetMasters(const QString &modRoot, const QString &label);

    // Kick off extraction. Returns immediately - the extract runs in
    // InstallController::extractArchive (QProcess) and reports back via
    // extractionSucceeded/Failed. The return carries synchronous preconditions
    // only; on unexpected(reason) the controller is never called, so callers
    // must not resume the install. When preconditions pass, the outcome arrives
    // via the signal path regardless of the return.
    //   "null-placeholder" - placeholder was nullptr
    //   "archive-missing"  - archivePath missing or empty
    //   "mods-dir-unset"   - m_modsDir empty (first run misconfigured)
    [[nodiscard]] std::expected<void, QString>
    extractAndAdd(const QString &archivePath, ModRow placeholder);

    // Verify the finished archive's size & md5 against Nexus's declared values
    // before extracting. Size check is synchronous; md5 runs on a QtConcurrent
    // worker. On failure, delete the archive and reset the placeholder to
    // not-installed. No expected values recorded (local-archive drops, older
    // installs) -> skip verify, run extractAndAdd as-is.
    // Return carries synchronous preconditions only, same as extractAndAdd:
    //   "null-placeholder" - placeholder was nullptr
    //   "archive-missing"  - archivePath missing or empty
    [[nodiscard]] std::expected<void, QString>
    verifyAndExtract(const QString &archivePath, ModRow placeholder);

    // Thin wrapper; real logic in DownloadQueue.
    void setupDownloadQueue();
    void onInstallFromNexus(ModRow item);
    // Fetch the Nexus mod page `name` and cache it as ModRole::NexusTitle.
    // Silent - network/API errors leave the role unset. setAsCustomName also
    // writes it to CustomName + updates display text (for when the installed
    // folder has a generic name like "scripts").
    void fetchNexusTitle(const QString &game, int modId, ModRow item,
                         bool setAsCustomName = false);
    // Outcome of the "this mod page is already installed" prompt before a new
    // download. Distinct intents share one trigger (modId already installed):
    //   Replace    - update of the existing mod; old folder removed once the new
    //                one lands (Nexus "Update" flow).
    //   Separate   - a different file from the same page (e.g. Sage's Backgrounds
    //                vs The Wretched And The Weird, mod 58704); own folder,
    //                existing entry untouched.
    //   Merge      - an optional file overriding the main download (e.g. OAAB
    //                Data optionals); overlay onto the existing folder
    //                (last-writer-wins), one entry. MO2 "merge".
    //   Cancel     - abort.
    //   NotInstalled - no match; caller continues.
    enum class ReinstallChoice {
        NotInstalled,
        Replace,
        Separate,
        Merge,
        Cancel,
    };
    // Look up an installed mod with the same (game, modId); if found, prompt
    // Replace/Merge/Separate/Cancel. NotInstalled when there's nothing to
    // disambiguate. `except` is an item to skip (the placeholder being
    // installed). allowMerge=false hides Merge for callers that can't honour it
    // (Search-on-Nexus installs into `item` itself - no folder to overlay).
    // `targetRow`, when given, receives the row Replace / Merge act on: the
    // one installed row of the page, or the one the user picked from a list
    // when the page has several (a main file and an optional one).
    ReinstallChoice confirmReinstallIfInstalled(const QString &game, int modId,
                                                ModRow except     = nullptr,
                                                bool   allowMerge = true,
                                                int   *targetRow  = nullptr);
    // Hard block for forbidden mods. True when (game, modId) is clear; false
    // (after the "forbidden" dialog, with a shortcut to the manager) when
    // blocked. Call as `if (!confirmNotForbidden(...)) return;`. No
    // install-anyway escape.
    bool confirmNotForbidden(const QString &game, int modId);
    // Guards against a download landing in the wrong game's profile: an
    // nxm:// link names its game, so a Starfield mod clicked while a Skyrim
    // profile is active is a mistake the manager can see coming. Returns true
    // when the install should proceed - either because the active profile
    // already serves that game (the silent path), because the user let us
    // switchToGame() the right one first, or because they chose to install it
    // here anyway. False means cancel. See game_match.h for the lookup.
    //
    // Wired to handleNxmUrl only, and deliberately: it is the one entry point
    // that starts from a URL rather than from a row. Every other download
    // path (updates, dependency resolution, Search-on-Nexus) is handed a
    // QListWidgetItem that lives in m_modList, and switchToGame() clears
    // m_modList - so calling this there would hand the caller a dangling item.
    // Those paths take their game from a row that is already in this profile,
    // so there is nothing for them to mismatch against anyway.
    bool confirmGameForDownload(const QString &game);

    // "Translate mod...": collects every player-visible string the mod's
    // plugins carry, opens the editor, and turns what the user types into a
    // separate translation mod inserted directly below this one. The original
    // mod folder is never written to - see translation_mod.h for why that
    // shape was chosen over patching the plugin in place.
    void onTranslateMod(ModRow item);
    // "Package as archive...": zips the mod's folder contents ready for a mod
    // page. Offered ONLY on translations this app generated
    // (ModRole::IsGeneratedTranslation) - it exists to publish your own work,
    // not to repackage someone else's mod. Runs off the UI thread.
    void onPackageMod(ModRow item);
    // The language mods should be in for the ACTIVE modlist profile: its own
    // override when it has one, else the shared default. Empty means the user
    // has never been asked - callers must not read that as English, which is
    // the bug this replaced (see target_language.h).

    QString translationLanguage() const override;
    // Where this mod's half-finished translation lives, and whether any of it
    // exists yet.
    //
    // One helper because THREE places need the same answer - the context menu,
    // the Edit Mod button and the untranslated scan - and if they ever disagree
    // the marker says there is no work while the editor happily resumes it,
    // which is the hardest kind of wrong to notice.
    //
    // Keyed on the Nexus mod page, so a rename or a reinstall does not orphan
    // the file. A name-keyed file from before that change is still found.
    QString translationProgressPathFor(const ModRow item) const;
    // What a mod's saved translation work amounts to: how many answers are
    // stored, how many of those a human has actually vouched for, how big the
    // job is, and whether it has already been built into a translation mod.
    //
    // `saved` and `done` are different questions and the difference is the
    // point. A machine-translate run fills every row at once, so `saved` hits
    // its ceiling before the user has read a word and then never moves again -
    // it is fit to answer "is there work here at all" and unfit to be shown as
    // progress. `done` is what the user is actually doing.
    //
    // One helper for all three readers - the scan that paints the row, the
    // context menu and the Edit Mod button - because they used to stat the
    // same file separately and could disagree about it.
    struct TranslationProgressState {
        int  saved = 0;         // answers on file - the gate: is there work here
        int  done  = 0;         // of those, ones a human has vouched for
        int  total = 0;         // strings the mod offered at the last sitting
        bool built = false;
    };
    TranslationProgressState translationProgressStateFor(
        const ModRow item) const;
    // The row a translation mod translates, or nullptr when this row is not a
    // translation - or when its source is no longer in the list.
    //
    // Flag OR name. ModRole::IsGeneratedTranslation is right whenever it is
    // set, and translation_mod::sourceModOf covers every translation built
    // before that flag existed. One helper for all three readers - the context
    // menu, the Edit Mod button and onTranslateMod itself - so a gate that
    // lives only in the UI that draws it cannot be walked around.
    ModRow translationSourceRowFor(const ModRow item) const;
    // Builds the vanilla-text table on a worker so the translate editor's
    // first open is a cache hit instead of a 94 MB walk on the UI thread.
    // Defined in mainwindow_list.cpp, where the table's cache lives.
    void warmVanillaTextAsync();
    // The base game's Data Files, or empty. Handed to the coverage scan so it
    // can tell a mod's own text from the base game's it merely re-saved.
    QString vanillaDataFolderPath() const;
    // Same, but asks once and stores the answer as the shared default, so no
    // other game or profile is ever asked again. Empty return means the user
    // cancelled and the caller must abort.
    QString ensureTranslationLanguage();
    // Rebuilds Settings > Mod translation language for the active profile.
    // The Settings menu is built once and never rebuilt, so the checkmark has
    // to be re-pointed whenever the profile changes.
    void refreshTranslationLanguageMenu();
    // Sets (or clears, on empty) the ACTIVE profile's override, persists it,
    // and re-runs the scan when the notices are on.
    void setProfileTranslationLanguage(const QString &token);
    void checkModDependencies(const QString &game, int modId, ModRow item);
    // Fetch the Nexus file list for (game, modId). autoPickMain=true skips the
    // per-mod picker and takes the file that replaces the row's own
    // (updatePick), leaving the row as it was when the page cannot say which;
    // used by batch update, where 10+ stacked pickers are worse than a note
    // naming the few that need one.
    void fetchModFiles(const QString &game, int modId, ModRow item,
                       bool autoPickMain = false);
    void prepareItemForInstall(ModRow item);

    // -- Updates without a picker (Update All, Review Updates) ------------
    // How each row of such a batch ended, for the one note that sums it up.
    enum class UpdateOutcome { Started, AlreadyNewest, NeedsPick, Duplicate, Failed };
    // The file that replaces the one `item` was installed from
    // (file_status::updateTarget, guarded against a file another row of the
    // page has or is fetching), or nullptr after leaving the row as it was.
    // `fallbackDecided`: the page has one download, or a fact (OAAB, runtime
    // build) chose `fallback`.
    const NexusClient::FileEntry *updatePick(ModRow item, const QString &game, int modId,
                                             const QList<NexusClient::FileEntry> &allFiles,
                                             const NexusClient::FileEntry &fallback,
                                             bool fallbackDecided);
    // Back to installed, as before the update started, and noted. A file
    // found to be still the newest also loses its update mark, and the date
    // is kept so the next check does not raise it again for the same page.
    void abandonBatchedUpdate(ModRow item, UpdateOutcome why);
    // A row whose fetch ended before any download: back to installed when it
    // still has its folder. Rows that were never Installing are left alone.
    void restoreAbandonedRow(ModRow item);
    void noteUpdateOutcome(ModRow item, UpdateOutcome what);
    void flushUpdateNote();
    // Roll a placeholder back to not-installed after a mid-install cancel (FOMOD
    // cancel today). Tolerates a null/removed placeholder.
    void resetPlaceholderAfterInstallCancel(ModRow placeholder,
                                            const QString &archivePath);
    // Cross-profile counterpart of addModFromPath: applies the "install
    // completed" role updates to a stranded placeholder (parked in
    // m_strandedInstalls after a profile switch mid-extract) WITHOUT touching
    // m_modList, load order, or openmw.cfg - those belong to the active profile
    // and would corrupt the wrong list. Caller persists via saveModListFor.
    // Move ModRole::PendingFileId to NexusFileId once an install has landed.
    void commitInstalledFileId(ModRow item);
    void applyInstalledStateToStrandedPlaceholder(ModRow placeholder,
                                                  const QString &modPath,
                                                  const QString &profileKey);
    // The file work of an install - staging an installer's picks, moving the
    // result into place, a Merge's overlay - runs on a worker (install_job),
    // with a bar on the row and a line in the status bar; it froze the window
    // for minutes on a big archive. What the UI thread still does afterwards:
    struct InstallFollowUp {
        QUuid   token;
        QString archivePath;
        QString archiveFileName;   // for the "installer produced nothing" warning
        int     choicesRole = 0;   // ModRole::FomodChoices / BainChoices; 0: none
        QString choices;
        QString mergeTarget;       // filled by startInstallJob, for its messages
    };
    void startInstallJob(install_job::Work work, InstallFollowUp follow);
    // What this profile holds, for a FOMOD's own conditions ("Recommended
    // when 3DNPC_FO4.esp is active"): the folders a deploy puts into the game
    // and the game's own Data/. Empty for a game it cannot speak for.
    fomod::FileStateFn fomodFileFacts();
    void finishInstallJob(const InstallFollowUp &follow,
                          const install_job::Result &result);
    // "Merge into existing": when `placeholder` carries a pending
    // ModRole::MergeTargetPath (set in handleNxmUrl), hand it to the job,
    // consuming the role. A target shared with another profile gets a fork
    // destination under m_modsDir too: the job copies it and merges into the
    // copy, so the other profile's files stay put. Download-based mutations
    // (reinstall/update) extract fresh and just repoint the row - no fork.
    void prepareMerge(ModRow placeholder, install_job::Work &work);
    void updateInstallProgress();
    struct RunningInstall {
        QUuid                       token;
        QString                     name;
        std::shared_ptr<FsProgress> progress;
        // Since the worker was handed the job. The one thing the status line
        // can always say truthfully: the Finishing phase has no count to
        // report (it renames, moves and flushes, none of which divides into
        // steps), so without this it showed one unchanging sentence for as
        // long as it took - two and a half minutes on a 287 MB Lux, which
        // reads as a hang (2026-12-20).
        QElapsedTimer               started;
    };
    QList<RunningInstall> m_runningInstalls;
    QTimer *m_installProgressTimer = nullptr;
    // Asked to close mid-install: the window stays until the last install
    // lands, then closes itself - closing under a worker would leave half a
    // mod on disk and a row that never learns where it went.
    bool m_closeWhenInstallsFinish = false;
    // When a new install shares a Nexus mod page with an existing entry, point
    // their DependsOn lists at each other so missing-dep warnings fire when the
    // patch is enabled but the base isn't.
    void autoLinkSameModpage(ModRow item, const QString &categoryHint);

    // Conflict detection (run by LoadOrderController). schedule() arms the
    // debounce; the timer slot snapshots the modlist and hands it to the
    // controller; onConflictsScanned writes ModRole results back on finish.
    void scheduleConflictScan() override;
    void runConflictScan();
    void onConflictsScanned(
        const QHash<QString, conflict_direction::Directions> &byModPath,
        const QHash<QString, QList<plugin_records::RecordClash>> &recordClashes);
    // Stamps ModRole::ConflictHighlight on every row from `current`'s conflict
    // partners. Called on selection change and after each scan lands.
    void applyConflictHighlights(ModRow current);
    // Move `mod` to sit directly below (after=true) or above the row whose
    // ModPath is `targetPath`, which is how a conflict gets flipped: the lower
    // mod wins. No-op if either row is gone.
    void moveModAdjacentTo(ModRow mod, const QString &targetPath,
                           bool after);
    // Conflict entries for the row's context menu: jump to each counterpart,
    // or flip which one overwrites the other.
    void buildConflictMenu(QMenu *menu, ModRow item);

    // Translation coverage. Unlike the conflict scan this is opt-in: it reads
    // and decompresses record bodies, so it only runs while the toolbar toggle
    // is on. schedule() no-ops when the toggle is off.

    void scheduleTranslationScan();
    void runTranslationScan();
    // modsWithoutPlugins: enabled mods the scan never opened, because they
    // carry no plugin. Shown in the summary so it reports what it checked
    // rather than implying it checked everything.
    void onTranslationsScanned(const QHash<QString, TranslationCoverage> &byModPath,
                               int modsWithoutPlugins,
                               const QHash<QString, QString> &pairs);
    // Paint "translation of X" on the row that IS the translation, from the
    // three sources below in that order of authority:
    //   1. a hand-set ModRole::TranslationOf - a person's answer outranks
    //      anything inferred, and "-" in that field means "not a translation",
    //      which must survive a guess that disagrees;
    //   2. m_scanPairs, what the coverage scan read out of the plugins;
    //   3. m_namePairs, what the two mod names alone support.
    void applyTranslationPairs();
    // Rebuild m_namePairs and re-stamp. Free - it reads mod names and opens
    // nothing - so it runs on every list change rather than on request.
    void refreshNameTranslationPairs();
    // Wipe the roles when the toggle goes off, so a stale verdict can't be
    // left painted on a row. Leaves the pair alone: that one does not come
    // from the scan and does not go away with it.
    void clearTranslationMarks();

    // Plugin load-order, decoupled from the visual mod list. loadOrderRef() is
    // ordered plugin filenames written as `content=` lines to openmw.cfg,
    // independent of the on-screen mod order. Lifecycle:
    //   loadLoadOrder()      - force a re-read of the active game's file
    //   reconcileLoadOrder() - add new / drop removed plugins; from saveModList()
    //                          so it tracks installed mods (enabled or not)
    //   autoSortLoadOrder()  - topo sort masters above dependents, stable
    //                          tiebreaks; after every install
    //   saveLoadOrder()      - persist (snapshotted, skipped when unchanged)
    //   onEditLoadOrder()    - manual view / drag-reorder dialog
    // A plugin held back for a missing master keeps its place here but is not
    // written as content=; m_suppressedPlugins, from the last openmw.cfg sync,
    // says which ones those are.
    //
    // One list per load-order file rather than one for the window: the file
    // was always per game and only this copy was not, so a switch used to
    // leave the previous game's plugins in it and the deploy fingerprint
    // hashed them. Mutable because it is a cache that fills itself on first
    // touch - which is why no switch site has to remember to reload it.
    mutable loadorder::Store m_loadOrders;
    // Per load-order file, a fingerprint of what the order was last
    // reconciled FROM. Seeded from the file itself, so a session that changes
    // nothing never walks a mod folder to re-derive an order it already has.
    mutable QHash<QString, QString> m_reconciledInputs;
    QSet<QString> m_suppressedPlugins;
    // The active game's order, read from its own file on a cache miss. The
    // only way to the list, so the key is always resolved first.
    QStringList       &loadOrderRef();
    const QStringList &loadOrderRef() const;
    // Called after any profile rename, clone or delete.
    void               forgetCachedLoadOrders();
    // Everything reconcileLoadOrder reads, hashed, without touching a file.
    QString            loadOrderInputsFingerprint() const;
    // Forget what was in a mod folder: the scan cache and the reconcile
    // fingerprint together. Use this rather than either one alone.
    void               invalidateModScan(const QString &modPath);
    QString     loadOrderPath() const;
    void        loadLoadOrder();
    void        saveLoadOrder() override;
    void        reconcileLoadOrder() override;
    // Pull plugin order from openmw.cfg if it changed externally since our last
    // save (e.g. reordered in the OpenMW Launcher).
    void        absorbExternalLoadOrder();
    void        autoSortLoadOrder();
    // WindowShell's sorter: the LOOT sort plus the saving the
    // toolbar button does around it, so a flow can ask for it.
    void        sortLoadOrderWithLoot() override;
    void        onEditLoadOrder();

    // Per-game config sync, called on every modlist change. Dispatches to
    // engine-specific writers (only OpenMW/Morrowind today; rest stubbed).
    void syncGameConfig() override;

    // Self-heal crash-interrupted installs: wipe any placeholder stuck at
    // status=2 with no active network reply.
    void cleanStaleDownloads();

    // Self-heal ModPaths pointing at an empty fomod_install or wrong subdir:
    // rebind to the parent if the plugins live there. Runs once at startup.
    void repairEmptyModPaths();

    // Per-section active/total counts on separators.
    void updateSectionCounts() override;

    // Game profile management
    void updateGameButton();
    // The Manage games dialog: the dropdown's games (reorder, remove) and the
    // supported games still to add, marked with what the sweep found. The one
    // place a game profile is made or forgotten. mainwindow_games.cpp.
    void onManageGames();
    // The installed-games sweep, on a worker; the dialog runs it when it opens
    // (once a session) and on Rescan, and repaints from m_gameDetect when it
    // lands (gameDetectUpdated). `announce` adds the status messages.
    void runGameDetectSweep(bool announce);
    // Repaint m_profileBtn text + menu from the registry after a
    // switch/add/rename/delete.
    void updateProfileButton();
    // Flip the conflict arrows/captions/highlight on or off, persist it, and
    // repaint. m_conflictNoticesBtn names the state the click switches TO.
    void onToggleConflictNotices();
    void updateConflictNoticesButton();
    // Same for the untranslated-mods captions. Switching it ON kicks off the
    // scan; switching it OFF wipes the roles so nothing stale stays painted.
    void onToggleUntranslatedNotices();
    // Put the untranslated notices back to off (game/profile switch).
    void resetUntranslatedNotices();
    void updateUntranslatedButton();
    // View > Translation tools: show or hide every translation surface at
    // once. The Settings entries and the toolbar toggle are hidden here; the
    // row menu and the edit dialog read the setting when they are built. Off
    // also puts the untranslated notices back to off.
    void applyTranslationToolsVisibility();
    // Read the two View toggles' settings into their checkmarks (the Customize
    // Toolbar dialog writes one of them behind the menu's back).
    void refreshViewMenu();
    // Repaint m_themeBtn to name the theme it switches TO.
    void updateThemeButton();
    // Check Updates, green; or "Update All (N)", red, while N of the last
    // check's finds wait and no check is running. Cheap and read-only: run
    // through scheduleCheckButtonRefresh, at most once per event-loop turn.
    void updateCheckUpdatesButton();
    void scheduleCheckButtonRefresh();
    // The Start button while a game is up: grey, "Running", not clickable, so
    // a second click cannot launch again. The only writer of those buttons'
    // text, style and enabled state - the appearance itself is decided in
    // launch_ui.h, which is where it can be tested.
    void updateLaunchButtons();
    // Called from the launch signals: arm the state, upgrade it to "this one
    // reports its own end", or stand it back up.
    void setLaunchRunning(bool running, bool monitored);
    // Say so when this install has run before but its modlist file is not
    // where it looks - the signature of an app folder moved without its state
    // files, which until now produced an empty list and no explanation. The
    // test is in state_recovery.h; this is the half that reads the disk.
    void maybeWarnListMissing();
    // Every section at once, the same hidden flag a single section's
    // right-click writes. Clears the filter first: collapse and the filter
    // share setHidden, so expanding under a filter would put back rows the
    // filter had taken away.
    void collapseAllSections(bool collapse);
    // The Launcher button's twin of the above: "Launching…" from the click
    // until the launcher has come and gone. Its own flag and timer, so a
    // running game and a launcher coming up are two states, not one.
    void setLauncherRunning(bool running, bool monitored);
    void updateLauncherButtons();
    // Start ScriptHook: shown while the current game's script hook launcher
    // is in its folder (DeployFlow::scriptHookLauncherPath). Looked at on a
    // game switch, after a deploy, and when the window comes back to the
    // front - the user may have unpacked the hook into the folder by hand.
    void updateScriptHookAction();
    // The update paths' common start: each row still there and not already
    // updating gets prepareItemForInstall + a file list fetched without the
    // picker. Returns how many started.
    int  startUpdates(const QList<ReviewUpdates::Candidate> &picked);
    // Re-bake every toolbar text colour for the current window background:
    // the transparent buttons (Profile, the toggles) and every widget tinted
    // through tintText(). Called after a theme swap and on
    // ApplicationPaletteChange; a stylesheet colour is a literal Qt never
    // revisits on its own.
    void restyleToolbarTextButtons();
    // Style `w` with `qss` (%1 = the colour) in `hue` made readable on the
    // current window background - the authored colour on a light surface,
    // lightened with its hue kept on a dark one - and remember it for
    // restyleToolbarTextButtons().
    void    tintText(QWidget *w, const QColor &hue,
                     const QString &qss = QStringLiteral("color: %1; font-weight: bold;"));
    QString modlistPath() const override;
    QString forbiddenModsPath() const;
    // Rebind m_forbidden to the current game's forbidden-mods file.
    void    reloadForbiddenMods();
    GameProfile       &currentProfile();
    const GameProfile &currentProfile() const;
    // Pull the current profile's modsDir/openmwPath/openmwLauncherPath into the
    // mirror members and poke m_downloadQueue when ready.
    void applyCurrentProfileToMirrors();

    // The flows: one concern each, over the WindowShell the window is.
    ImportFlow                       *m_importFlow   = nullptr;
    DeployFlow                       *m_deployFlow   = nullptr;
    LibraryFlow                      *m_libraryFlow  = nullptr;
    LodFlow                          *m_lodFlow      = nullptr;

    ModListView                      *m_modList      = nullptr;
    ModListDelegate                  *m_delegate     = nullptr;
    QNetworkAccessManager            *m_net          = nullptr;
    NexusClient                      *m_nexus        = nullptr;
    NexusController                  *m_nexusCtl     = nullptr;
    InstallController                *m_installCtl   = nullptr;
    // Rows (by id) whose pending title fetch should also promote the name into
    // CustomName/display text on arrival. Set by fetchNexusTitle(...,
    // setAsCustomName=true), consumed by onTitleFetched. Keeps the controller
    // from needing to know about ModRole::CustomName.
    QSet<QUuid>                       m_titleSetsCustomName;
    // Rows (by id) whose fetchFileList asked to pick the file without the
    // picker (batch update, see updatePick). Consumed by onFileListFetched;
    // same idea as above.
    QSet<QUuid>                       m_autoPickMainItems;
    // What the current batch of updates without a picker did, row by row.
    // Flushed by m_updateNoteTimer a moment after the last outcome rather
    // than when m_autoPickMainItems empties: replyRow drops ids silently and
    // no request has a timeout, so "empty" might never come.
    struct UpdateNote {
        int         started = 0;
        QStringList newest, pick, duplicate, failed;
        [[nodiscard]] bool isEmpty() const
        { return started == 0 && newest.isEmpty() && pick.isEmpty()
                 && duplicate.isEmpty() && failed.isEmpty(); }
    };
    UpdateNote                        m_updateNote;
    QTimer                           *m_updateNoteTimer = nullptr;
    // The Check Updates button and its other face, Update All.
    QAction     *m_actCheckUpdates  = nullptr;  // text + tooltip; the button copies them
    QToolButton *m_checkUpdatesBtn  = nullptr;  // the stylesheet: green, or red
    QTimer      *m_checkButtonTimer = nullptr;  // 0 ms: one refresh per burst of row changes
    int          m_checksRunning    = 0;        // checks dispatched, not yet finished
    int          m_checkTotal       = 0;        // mods the running check is asking about
    int          m_checkDone        = 0;        // ...and how many have answered
    // The next check ignores the skip window: set by "Check for Updates (all)".
    bool         m_forceNextCheck   = false;
    // Warn about a thinning Nexus allowance once a session, not once a reply.
    bool         m_rateLimitWarned  = false;
    static constexpr int kRateLimitWarnAt = 200;
    bool         m_updateAllMode    = false;    // the button reads Update All
    // The Start buttons while a launch is under way. Two of them because the
    // toolbar carries a Morrowind twin, and only one is ever visible.
    QToolButton *m_launchBtn        = nullptr;
    QToolButton *m_launchOpenMWBtn  = nullptr;
    QTimer      *m_launchResetTimer = nullptr;  // the safety net, see launch_ui.h
    bool         m_launchRunning    = false;
    // The LODs button, kept so its words and colour can follow the state:
    // red "Update LODs" while they are missing or stale for this list, blue
    // "LODs updated" when they are the list's (LodFlow::lodStateChanged).
    bool         m_toolRunning        = false;
    QToolButton *m_lodsBtn            = nullptr;
    QToolButton *m_launcherBtn        = nullptr;  // "▶ Launcher" for non-Morrowind
    QToolButton *m_launchLauncherBtn  = nullptr;  // its openmw-launcher twin
    QTimer      *m_launcherResetTimer = nullptr;
    bool         m_launcherRunning    = false;
    qint64       m_updateAllSinceMs = 0;        // when it last turned red (double-click guard)
    DownloadQueue                    *m_downloadQueue = nullptr;
    // Bulk-install throttle: drip-feeds onInstallFromNexus to avoid hammering
    // the Nexus rate-limiter and stacking modal pickers.
    BulkInstallQueue                 *m_bulkInstall = nullptr;
    QTimer                           *m_animTimer    = nullptr;
    int                    m_animFrame    = 0;
    QPushButton           *m_dateSortBtn  = nullptr;
    bool                   m_dateSortAsc  = true;
    QPushButton           *m_sizeSortBtn  = nullptr;
    bool                   m_sizeSortAsc  = false; // biggest-first finds "GB offenders"
    // True while a temporary Size/Date view sort is layered over the saved
    // order. Drives rowOrderForPersist() so saves never write the sorted order.
    bool                   m_viewSortActive = false;
    QString                m_apiKey;
    // API-key persistence - prefers QKeychain (libsecret/KWallet/DPAPI),
    // migrates from old QSettings storage on first run when keychain is
    // available. See impls for the fallback when keychain isn't linked.
    void loadApiKey();
    void saveApiKey(const QString &key);
    void deleteApiKey();            // scrub the key from keychain + QSettings
    void validateApiKeyAndReport(); // GET validate.json; report premium/free/rejected
    void checkExtractorsAvailable();// one-time startup nag if 7z/unzip/unrar absent
    // Convenience mirrors of the current game profile's fields.
    QString                m_modsDir;
    QString                m_openmwPath;
    QString                m_openmwLauncherPath;

    // Mod paths approved for automatic groundcover= handling. In QSettings so
    // it survives restarts.
    QSet<QString>          m_groundcoverApproved;
    // Plugin file names the user has said are NOT grass; beats every
    // groundcover rule. See Settings::contentPlugins.
    QSet<QString> m_contentPlugins;

    // Patch subfolders kept disabled even after the target mod is added.
    // Key = "<modPath>\t<subfolderName>", in QSettings. syncOpenMWConfig checks
    // this on top of the auto-skip heuristic so a "no" from the addModFromPath
    // prompt sticks across sessions.
    QSet<QString>          m_declinedPatches;

    // In-flight install placeholders parked across a profile switch.
    // Key = "<gameId>__<profileName>"; value = items removed from m_modList in
    // stable order (so restoreStrandedInstalls restores row positions). Owned
    // here once m_modList drops them, so clear()ing m_modList won't delete them.
    // Rows of other profiles whose install is still running, parked here
    // across a profile switch: the ids per profile key, the rows themselves in
    // m_parked, a second model nothing paints. rowById and
    // findPlaceholderByToken look there too, so a download or an extraction
    // that finishes after the switch still finds its row.
    QHash<QString, QList<QUuid>> m_strandedInstalls;
    ModlistModel                 m_parked;

    // QListWidget->model decoupling: a typed-ModEntry copy of m_modList that
    // the widget bridge (modlist::connectAutoSync) keeps current through every
    // change, blocked signals included. Read-only passes over the list read
    // m_model.all(); the next stage flips mutation direction so this becomes
    // the source of truth. A member, so it exists for the window's whole life.
    ModlistModel          m_model;

    // Game profiles - owned by GameProfileRegistry.
    GameProfileRegistry   *m_profiles = nullptr;
    QToolButton           *m_gameBtn                = nullptr;
    // A game-menu rebuild asked for while the popup was open, to run once it
    // closes (updateGameButton).
    bool                   m_gameMenuRebuildPending = false;
    // What the last sweep found, keyed by game id. Seeded from QSettings at
    // startup so the first menu is not empty, then replaced when the worker
    // finishes. A game with no entry reads as Presence::Unknown, which the
    // menu shows rather than hides.
    QHash<QString, game_detect::Result> m_gameDetect;
    bool                   m_gameDetectRunning      = false;
    bool                   m_gameDetectSwept        = false;   // once a session
    // Modlist profile picker, next to the game button; menu of "Switch to
    // <name>", "New profile...", "Manage profiles...".
    QToolButton           *m_profileBtn             = nullptr;
    QToolButton           *m_featuredModlistsBtn    = nullptr;
    QToolButton           *m_themeBtn                = nullptr;  // light/dark toggle
    QToolButton           *m_conflictNoticesBtn      = nullptr;  // show/hide overwrite notices
    QToolButton           *m_untranslatedBtn         = nullptr;  // show/hide untranslated notices
    // Whether those notices are showing. Deliberately not persisted: the
    // button starts off on every launch and resets on every game or profile
    // switch, because turning it on runs a scan that reads and decompresses
    // plugin record bodies, and inheriting that from a click made last week
    // is not something the user asked for.
    bool                   m_untranslatedNotices      = false;
    // Settings > Mod translation language. Held because the Settings menu is
    // built once in setupMenuBar() and never rebuilt, while the checkmark it
    // shows belongs to whichever modlist profile is active.
    QMenu                 *m_translationLangMenu     = nullptr;
    // View menu: its two toggles, and the separator the download-queue toggle
    // is inserted before (the queue is set up after the menus). The provider
    // entry and the toolbar action behind m_untranslatedBtn are kept so the
    // translation-tools switch can hide them.
    QMenu                 *m_viewMenu                = nullptr;
    QAction               *m_viewMenuTail            = nullptr;
    QAction               *m_actViewTranslationTools = nullptr;
    QAction               *m_actViewMoveModsBtn      = nullptr;
    QAction               *m_actTranslateProvider    = nullptr;
    QAction               *m_actUntranslatedToggle   = nullptr;
    QLabel                *m_profileLbl              = nullptr;  // "Profile:" prefix
    // Toolbar and header text drawn in a colour of its own (the green Start,
    // the red Separator, the grey count...). Each colour was authored for a
    // light surface; see tintText().
    struct TintedText {
        QPointer<QWidget> widget;
        QColor            hue; // as authored
        QString           qss; // %1 = the colour
    };
    QList<TintedText>      m_tintedText;
    QAction               *m_actLaunchOpenMW          = nullptr;
    QAction               *m_actLaunchLauncher        = nullptr;
    QAction               *m_actLaunchGame            = nullptr;  // "▶ Start" for non-Morrowind
    QAction               *m_actLaunchSteamLauncher   = nullptr;  // "▶ Launcher" for non-Morrowind
    QAction               *m_actStartScriptHook       = nullptr;  // "▶ ScriptHook" - Mafia III
    QAction               *m_actTuneSkyrimIni         = nullptr;  // "⚙ Tune INI" - Skyrim AE only
    QAction               *m_actDepGraph              = nullptr;  // dependency canvas
    QAction               *m_actSortLoot              = nullptr;  // "⇅ Sort with LOOT" - LOOT-supported profiles only
    QAction               *m_actMenuSortLoot          = nullptr;
    QAction               *m_actWatchDownloads        = nullptr;  // Settings menu; manual-download games only  // Mirror of m_actSortLoot under Mods menu (same profile gating)
    QAction               *m_actVramCheck             = nullptr;  // Settings menu; pre-launch VRAM holders (vram_check.h)
    QAction               *m_actDeployBethesda        = nullptr;  // "Deploy to game" - Bethesda titles only (Mods menu)
    QAction               *m_actRepairDeployment      = nullptr;  // "Repair deployment" - relinks every file (Mods menu)
    // File > Import from umo. umo is a Modding-OpenMW tool, so the entry is
    // there for OpenMW and nowhere else rather than offering every game an
    // import it cannot use (umo_cache.h).
    QAction               *m_actImportUmo             = nullptr;
    QAction               *m_actUndeployBethesda      = nullptr;  // "Remove deployed mods" - Bethesda titles only (Mods menu)
    QAction               *m_actInspectDeployment     = nullptr;  // "Inspect deployment" diagnostics - Bethesda titles only
    QAction               *m_actAddFromBethesdaNet    = nullptr;  // "Add from Bethesda.net" - games the Creations site serves
    QMenu *m_toolsMenu = nullptr; // Tools - games the Proton tools know (lod_flow.h)
    QAction *m_actGenerateLods = nullptr; // Tools > Generate LODs - games DynDOLOD knows
    QAction *m_actRunPGPatcher = nullptr; // Tools > Run PG Patcher - the Skyrim family
    // The toolbar twin, immediately right of "▲ LODs": the two run in that
    // order, PG Patcher first.
    QAction *m_actPGPatcherTb = nullptr;
    // Whether the list provides PGPatcher.exe at all (LodFlow::pgPatcherPresent,
    // delivered by pgPatcherStateChanged). Both PG Patcher actions are ANDed
    // against it, so the button is absent rather than offering to ask where
    // the program is.
    bool m_pgPatcherPresent = false;
    QAction *m_actGenerateLodsTb =
        nullptr; // the toolbar twin, right of "+ Separator"; grey when the LODs are current
    // "▼ Deploy mods" on the toolbar, for any game that deploys. Before this
    // the only thing on screen offering a deploy was the orange banner, which
    // shows only when the list is stale or has never been deployed - so
    // between changes there was no visible way to deploy again, and a Nexus
    // report said exactly that. Like the LODs button it carries its state in
    // its words and colour and stays clickable either way, because "nothing
    // has changed" is an answer the user is allowed to ask for.
    QAction     *m_actDeployTb = nullptr;
    QToolButton *m_deployBtn   = nullptr;
    // Last state the button was put into (-1 none yet, 0 current, 1 stale,
    // 2 never), so the log line fires on a change rather than on every save.
    int m_lastDeployBtnState = -1;

    // User-customizable toolbar actions - registry/visibility/customize-dialog
    // logic in ToolbarCustomization.
    ToolbarCustomization *m_tbCustom = nullptr;


    ForbiddenModsRegistry *m_forbidden = nullptr;
    BackupManager         *m_backups   = nullptr;

    // Zoom - owned by ZoomController.
    ZoomController *m_zoom = nullptr;

    // Column header bar (owns visibility flags, per-state widths, the
    // resize-drag state machine, and the six visibility QActions).
    ColumnHeader   *m_columnHeader   = nullptr;
    bool            m_windowMaximized = false;  // mirrored from QMainWindow::isMaximized() for change-detection

    // Undo / redo - full-list snapshots, max kUndoLimit deep, in UndoStack.
    UndoStack                 *m_undoStack = nullptr;
    // One shot: the next finished update check opens the review screen rather
    // than only writing to the status bar. Set when the user asked the
    // question from the launch dialog, where a list they can install from is
    // the answer they were after.
    bool                       m_reviewAfterCheck = false;

    // Conflict detection
    QTimer              *m_conflictTimer = nullptr;
    // Disable-warning batching. NEVER exec a dialog straight from
    // itemChanged: that signal is emitted from inside QListModel::setData,
    // and re-entering the event loop there lets a reorder move rows out from
    // under the item pointers. A zero-shot timer also coalesces "disable all
    // in section" into one dialog instead of one per row.
    QTimer                     *m_depWarnTimer = nullptr;
    QList<QPersistentModelIndex> m_pendingDisables;
    bool                        m_depWarnSuspended = false;
    LoadOrderController *m_loadCtl       = nullptr;
    // Last scan's directed conflicts, keyed by mod path. Counterparts carry
    // their own path, so the row lookup survives duplicate and edited display
    // names. Drives ModRole::ConflictHighlight and the context menu's
    // reorder entries.
    QHash<QString, conflict_direction::Directions> m_conflicts;
    // Record-level clashes from the same scan: mods sharing no file whose
    // plugins still rewrite the same records.
    QHash<QString, QList<plugin_records::RecordClash>> m_recordClashes;

    // Translation coverage. Longer debounce than the conflict scan (this one
    // reads record bodies), and only armed while the toggle is on.
    QTimer      *m_translationTimer   = nullptr;
    // The free name-based pass, which has no scan to wait for. Zero interval:
    // it is reached from inside itemChanged, where a save touches every row,
    // so it coalesces a whole batch into one pass at the end of the turn.
    QTimer      *m_namePairTimer      = nullptr;
    // Both directed, translation path -> source path, exactly as the scan's
    // own map is. Kept apart so the scan can override a guess where it has an
    // opinion without erasing the guesses it never looked at: it only reads
    // enabled, installed mods with plugins, and it drops its Ok verdicts, so
    // "examined and found nothing" and "never opened" look identical coming
    // out of it.
    QHash<QString, QString> m_namePairs;
    QHash<QString, QString> m_scanPairs;
    // Progress panel over the mod list while that scan runs. Reading every
    // plugin takes long enough that a still window reads as a hung one, and a
    // status-bar line in the far corner does not fix that.
    ScanOverlay *m_translationOverlay = nullptr;
    // Progress panel for the Bethesda deploy, which runs off-thread. Its own
    // overlay rather than sharing the translation one: a translation scan
    // finishing mid-deploy would otherwise call finish() and take the deploy's
    // panel down with it.
    ScanOverlay *m_deployOverlay       = nullptr;
    // Set when the user turns the toggle on, so that scan ends on a result
    // panel they have to acknowledge. The scan also re-runs after any list
    // edit, and a dialog on every checkbox click would be intolerable - those
    // runs just update the rows and close the panel.
    bool         m_translationResultWanted = false;

    // Which sticky banner is currently up, so stickyClicked routes to the
    // right action. Was a bool for the deploy hint; a third kind arrived and a
    // second bool would have made "which one is up" a question with two
    // answers.
    StickyKind     m_stickyKind = StickyKind::ViewSort;
    // The file the CaughtDownload banner is offering.
    QString        m_caughtDownload;

    // Notification banner (shown temporarily above the mod list)
    NotifyBanner  *m_notify         = nullptr;
    // Watches the browser's download folder, for games Nexus offers no
    // mod-manager download for (Gothic 2). Null until such a profile is active.
    download_watch::Watcher *m_dlWatch = nullptr;
    QLabel        *m_modCountLabel  = nullptr;

    // First-launch reminder when LOOT isn't installed. Clickable banner when the
    // current profile supports LOOT sorting and the binary isn't on PATH / in a
    // known install dir. Respects a "don't remind me" flag in QSettings.
    void maybeShowLootMissingBanner();
    void maybeShowBackupMirrorNotice();

    // One-time welcome wizard (game, mods dir, API key, integrations); gated by
    // a QSettings flag.
    void maybeShowFirstRunWizard();   // wizard, then the other first-launch prompts
    void showFirstRunWizardIfNeeded();

    // Filter bar - live text filter + ★ favourites toggle, owned by FilterBar.
    FilterBar     *m_filterBar = nullptr;

    // Async filesystem scan state. Size scan + data-folders cache live in
    // ScanCoordinator. The missing-masters debounce timer + scan body stay here
    // because the scan is tangled up with currentProfile() and
    // m_groundcoverApproved.
    ScanCoordinator *m_scans = nullptr;
    QTimer *m_mastersScanTimer = nullptr;
    QTimer *m_saveModListTimer = nullptr;  // debounce - see scheduleSaveModList()
    // True once loadModList has populated m_modList from disk. Until then,
    // saveModList must NOT overwrite the on-disk file with an empty in-memory
    // list, or a load in progress / load failure wipes state. Once true, an
    // empty m_modList is a real user delete and gets persisted.
    bool m_modListLoaded = false;

    // Serialized off-thread save writes (snapshot backup copies +
    // openmw.cfg/launcher.cfg/modlist writes offloaded off the UI thread to keep
    // Add/Edit-mod from greying out). Writes run one at a time in submission
    // order on a single background thread; the UI thread only ever enqueues.
    // closeEvent drains it so the work has landed on disk before exit.
    SaveQueue m_saveQueue;
    void runMissingMastersScan();  // slot wired to m_mastersScanTimer::timeout
    void runDataFolderMastersScan();   // its Bethesda half: Data/ and the deploy roots
    // The size scan's result, written into ModRole::ModSize by mod path; a
    // row that is not installed loses its size.
    void onModSizesScanned(const QHash<QString, qint64> &bytesByPath);
    // Missing-master cache + in-flight tracking + scan live in
    // LoadOrderController; this is the UI-side sink that writes the result map
    // into ModRole::HasMissingMaster / MissingMasters.
    void onMissingMastersScanned(
        const QHash<QString, QPair<bool, QStringList>> &byModPath);

};

#endif // MAINWINDOW_H
