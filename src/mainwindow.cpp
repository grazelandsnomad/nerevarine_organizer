#include "mainwindow.h"
#include "conflict_direction.h"
#include "creations.h"
#include "deploy_flow.h"
#include "file_status.h"
#include "game_detect.h"
#include "library_flow.h"
#include "lod_flow.h"
#include "import_flow.h"
#include "mainwindow_internal.h"
#include "async_guarded.h"
#include "modentry.h"
#include "plugin_records.h"
#include "translation_keys.h"
#include "user_state_paths.h"
#include "settings.h"
#include "separatordialog.h"
#include "modlistdelegate.h"
#include "mod_row.h"
#include "modroles.h"
#include "root_routes.h"
#include "translation_mod.h"
#include "translation_names.h"
#include "translation_progress.h"
#include "target_language.h"
#include "translator.h"
#include "post_install.h"
#include "placeholder_state.h"
#include "update_budget.h"
#include "fomodwizard.h"
#include "bainwizard.h"
#include "archive_magic.h"
#include "installcontroller.h"
#include "modlist_model.h"
#include "modlist_serializer.h"
#include "openmw_paths.h"
#include "modlist_summary_dialog.h"
#include "mod_sharing.h"
#include "loadordercontroller.h"
#include "nexusclient.h"
#include "nexuscontroller.h"
#include "nxmurl.h"
#include "downloadqueue.h"
#include "undo_stack.h"
#include "window_shell.h"
#include "zoom_controller.h"
#include "filter_bar.h"
#include "notify_banner.h"
#include "scan_overlay.h"
#include "column_header.h"
#include "forbidden_mods.h"
#include "game_profiles.h"
#include "game_adapter.h"
#include "opengothic.h"
#include "game_match.h"
#include "conflict_inspector.h"
#include "report_dialog.h"
#include "conflict_scan.h"
#include "toolbar_customization.h"
#include "scan_coordinator.h"
#include "backup_manager.h"
#include "bulk_install_queue.h"
#include "review_updates_dialog.h"
#include "launch_warnings.h"
#include "modlist_sort.h"
#include "send_to_dialog.h"
#include "logging.h"
#include "prompts.h"
#include "subprocess.h"
#include <QPushButton>
#include <QTimer>

#include <QApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QListWidget>
#include <QListWidgetItem>
#include <QSet>
#include <QToolBar>
#include <QToolButton>
#include <QMenuBar>
#include <QStatusBar>
#include <QMenu>
#include <QAction>
#include <QActionGroup>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QDialog>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QFileDialog>
#include <QInputDialog>
#include <QIcon>
#include <QMessageBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QUrlQuery>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QProgressDialog>
#include <QStorageInfo>
#include <QProcess>
#include <QDateTime>
#include <QElapsedTimer>
#include <QTimer>
#include <QCheckBox>
#include <QComboBox>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QStandardPaths>
#include <QTextStream>
#include <QCoreApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QCloseEvent>
#include <QClipboard>
#include <QRegularExpression>
#include <QDesktopServices>
#include <QTableWidget>
#include <QTreeWidget>
#include <QHeaderView>
#include <QScrollBar>
#include <QShortcut>
#include <QThread>
#include <QDirIterator>
#include <QDockWidget>
#include <QCryptographicHash>
#include <QPainter>
#include <QPixmap>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QMutex>
#include <QMutexLocker>

#include "firstrunwizard.h"
#include "fs_utils.h"
#include "pluginparser.h"
#include "openmwconfigwriter.h"
#include "log_triage.h"
#include "log_triage_attrib.h"
#include "log_triage_dialog.h"
#include "safe_fs.h"
#include "deps_resolver.h"
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <expected>
// From src/pluginparser.cpp.
using plugins::collectDataFolders;
using plugins::readTes3Masters;

// By value so the wizard doesn't need BuiltinGameDef visible here.
static QList<firstrun::GameChoice> builtinGameChoices();
#include <QDropEvent>
#include <QMimeData>

#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <utility>

// Drop onto a separator lands just after it (mod becomes the section's first
// entry) instead of Qt's above/below-by-y default.

// .wabbajack and MO2 modlist.txt go to the list-import flow, not archive-install.


// ConflictScanner lives in loadordercontroller.{h,cpp}. MainWindow keeps the
// debounce timer, the snapshot slot feeding it, and onConflictsScanned (writes
// roles back).

static QString supersededText(const file_status::Verdict &v);   // below

// --- WindowShell: what the flows may ask of the window -------------------

bool MainWindow::hasProfile() const { return m_profiles && !m_profiles->isEmpty(); }

QString MainWindow::currentGameId() const
{
    return hasProfile() ? currentProfile().id : QString();
}

QString MainWindow::currentGameName() const
{
    return hasProfile() ? currentProfile().displayName : QString();
}

void MainWindow::setModsDir(const QString &dir)
{
    m_modsDir = dir;
    if (m_downloadQueue) m_downloadQueue->setModsDir(m_modsDir);
    if (m_profiles) m_profiles->setActiveModsDir(dir);
    // A library that moved is a deployment pointing at the old place: the
    // paths are in the fingerprint, so the hint reads stale from here on. The
    // move's done step lands here once the rows are repointed.
    if (m_deployFlow) m_deployFlow->updateDeployHint();
}

void MainWindow::setOpenmwPath(const QString &path)
{
    m_openmwPath = path;
    if (hasProfile()) currentProfile().openmwPath = path;
}

void MainWindow::setOpenmwLauncherPath(const QString &path)
{
    m_openmwLauncherPath = path;
    if (hasProfile()) currentProfile().openmwLauncherPath = path;
}

void MainWindow::scheduleSizeScan() { if (m_scans) m_scans->scheduleSizeScan(); }

void MainWindow::repaintList()
{
    if (m_modList && m_modList->viewport()) m_modList->viewport()->update();
}

// Adoption, not installation: the folder is already on disk and replaces
// nothing, so addModFromPath must not treat same-named neighbours as leftovers
// of an earlier download of it.
void MainWindow::installFolderAsMod(const QString &dirPath)
{
    addModFromPath(dirPath, nullptr, /*adoptInPlace=*/true);
}

void MainWindow::installArchiveAsMod(const QString &archivePath,
                                     const QString &modPageUrl)
{
    // Exactly what dropping the archive on the window does, including the
    // copy-into-the-mods-dir that leaves the caller's file where it was.
    installLocalArchive(archivePath, modPageUrl);
}

void MainWindow::setRowChecked(const QUuid &row, bool on)
{
    const int r = m_model.findByRowId(row);
    if (r >= 0) applyCheckState({r}, on);
}

void MainWindow::moveRowToEnd(const QUuid &row)
{
    const int fromRow = m_model.findByRowId(row);
    if (fromRow < 0 || fromRow == m_model.count() - 1) return;
    // The same path as a drag to the bottom (see moveModAdjacentTo): undo,
    // the displayed order committed, then the move, the save, the counts.
    m_undoStack->pushUndo();
    dropViewSortKeepingOrder();
    m_modList->moveRowsTo({fromRow}, m_modList->count());
    saveModList();
    updateSectionCounts();
    scheduleConflictScan();
}

void MainWindow::moveRowBelow(const QUuid &row, const QString &targetPath)
{
    moveModAdjacentTo(ModRow(&m_model, row), targetPath, /*after=*/true);
}

// A folder dropped on the window or the list. Registered where it lies, the
// way Mods > Add Mod Folder does it: a drop should never start copying
// gigabytes the user did not ask to move, and Mods > Consolidate exists for
// pulling strays into the library afterwards.
void MainWindow::registerDroppedFolder(const QString &dirPath)
{
    const QFileInfo fi(dirPath);
    if (!fi.isDir()) return;
    for (const ModEntry &e : m_model.all()) {
        if (!e.isMod() || e.modPath.isEmpty()) continue;
        if (QDir::cleanPath(e.modPath) == QDir::cleanPath(fi.absoluteFilePath())) {
            statusBar()->showMessage(T("status_folder_already_listed").arg(fi.fileName()), 4000);
            return;
        }
    }
    m_undoStack->pushUndo();
    // Putting a folder back by hand undoes having taken it out before, or the
    // automatic pass would decline to offer it ever again.
    const QString abs     = QDir::cleanPath(fi.absoluteFilePath());
    QStringList   ignored = Settings::ignoredModFolders(currentGameId());
    if (ignored.removeAll(abs) > 0)
        Settings::setIgnoredModFolders(currentGameId(), ignored);
    installFolderAsMod(fi.absoluteFilePath());
    statusBar()->showMessage(T("status_mod_added").arg(fi.fileName()), 4000);
}

bool MainWindow::downloadsIdle() const { return !m_downloadQueue || m_downloadQueue->isEmpty(); }

void MainWindow::showStatus(const QString &msg, int ms) { statusBar()->showMessage(msg, ms); }

void MainWindow::triageOpenMWLog() { onTriageOpenMWLog(); }

void MainWindow::reportResult(const QString &title, const QString &body, bool warning)
{
    QMessageBox summary(this);
    summary.setWindowTitle(title);
    summary.setIcon(warning ? QMessageBox::Warning : QMessageBox::Information);
    summary.setText(body);
    summary.exec();
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    // The version in the title so a bug report can say which build it is.
    setWindowTitle(T("window_title") + QLatin1Char(' ')
                   + QCoreApplication::applicationVersion());
    setMinimumSize(700, 500);
    setAcceptDrops(true); // for drag-and-drop mod archives

    // restoreGeometry() carries the maximized flag where the platform encodes it
    // (X11/Wayland/Windows); the "window/maximized" key is a first-run fallback.
    {
        QByteArray geo = Settings::windowGeometry();
        bool restored = !geo.isEmpty() && restoreGeometry(geo);
        if (!restored) {
            resize(950, 620);
            if (auto *screen = QGuiApplication::primaryScreen()) {
                QRect avail = screen->availableGeometry();
                move(avail.center().x() - width()  / 2,
                     avail.center().y() - height() / 2);
            }
        }
        if (Settings::windowMaximized())
            QTimer::singleShot(0, this,
                [this]{ setWindowState(windowState() | Qt::WindowMaximized); });
    }

    loadApiKey(); // populates m_apiKey (keychain where available, else settings)

    m_profiles = new GameProfileRegistry(this);
    m_profiles->load();
    // The last sweep's answer: the Manage games dialog opens with it and the
    // dropdown labels the Skyrim editions from it. Reading it is QSettings only;
    // the sweep that refreshes it runs on a worker when that dialog opens.
    m_gameDetect = game_detect::loadCache();
    applyCurrentProfileToMirrors();

    // Groundcover-approved mod paths (user confirmed at install time).
    {
        const QStringList gc = Settings::groundcoverApproved();
        m_groundcoverApproved = QSet<QString>(gc.begin(), gc.end());
        {
            const QStringList cp = Settings::contentPlugins();
            m_contentPlugins     = QSet<QString>(cp.begin(), cp.end());
        }
    }

    // Declined-patch keys: user said "no" to an auto-detected patch.
    {
        const QStringList dp = Settings::declinedPatches();
        m_declinedPatches = QSet<QString>(dp.begin(), dp.end());
    }

    m_net = new QNetworkAccessManager(this);
    m_net->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);

    m_nexus = new NexusClient(this);
    m_nexus->setApiKey(m_apiKey);

    m_nexusCtl = new NexusController(m_nexus, this);
    connect(m_nexusCtl, &NexusController::updateFoundForItem,
            this, [this](const QUuid &row) {
        ModRow item = replyRow(row, "update check");
        if (!item) return;
        // The arrow, and that this session's check found it - what the
        // toolbar's Update All counts - in one write, as one row change.
        ModEntry e = item.entry();
        e.updateAvailable        = true;
        e.updateFoundThisSession = true;
        item.model()->update(item.row(), std::move(e));
        m_modList->update(m_modList->indexFromItem(item));
        // Tint the parent separator grey to nudge update-or-delete; clears once
        // every mod in the section is resolved.
        updateSectionCounts();
    });
    connect(m_nexusCtl, &NexusController::modChecked,
            this, [this](const QUuid &row) {
        // The page was read. Written per reply rather than in one pass at the
        // end: the check is paced, so these arrive a few a second instead of
        // four hundred at once, and each one is an itemChanged.
        ModRow item = replyRow(row, "update check stamp");
        if (!item) return;
        item->setData(ModRole::LastCheckedAt, QDateTime::currentDateTime());
    });
    connect(m_nexusCtl, &NexusController::fileSupersededForItem,
            this, [this](const QUuid &row, const file_status::Verdict &v) {
        ModRow item = replyRow(row, "superseded check");
        if (!item) return;
        item->setData(ModRole::FileSuperseded, supersededText(v));
        m_modList->update(m_modList->indexFromItem(item));
    });
    connect(m_nexusCtl, &NexusController::checkUpdatesProgress,
            this, [this](int done, int total) {
        // The check is paced now and a long list takes a while, so the button
        // counts rather than just saying it is busy.
        m_checkDone  = done;
        m_checkTotal = total;
        scheduleCheckButtonRefresh();
        // Warn once per session, while there is still enough left to act on.
        if (m_nexus && !m_rateLimitWarned) {
            const NexusRateLimit rl = m_nexus->rateLimit();
            const int left = rl.remaining();
            if (left >= 0 && left < kRateLimitWarnAt) {
                m_rateLimitWarned = true;
                if (m_notify)
                    m_notify->show(T("nexus_rate_limit_low")
                                       .arg(left).arg(rateLimitWhen()),
                                   QStringLiteral("#8a4a1a"));
            }
        }
    });
    connect(m_nexusCtl, &NexusController::checkUpdatesStopped, this,
            [this](int done, int total, int remaining, bool rateLimited) {
        // Said out loud, not swallowed. A check that stopped early has not
        // cleared the mods it never reached, and must not look like one that
        // found nothing.
        const QString msg =
            rateLimited
                ? T("check_updates_rate_limited").arg(done).arg(total).arg(rateLimitWhen())
                : T("check_updates_stopped_quota").arg(done).arg(total).arg(remaining);
        statusBar()->showMessage(msg, 15000);
        if (m_notify) m_notify->show(msg, QStringLiteral("#8a4a1a"));
    });
    connect(m_nexusCtl, &NexusController::checkUpdatesFinished,
            this, &MainWindow::onCheckUpdatesFinished);
    // The file lists of a batch update come back one by one; the note waits
    // until they have stopped coming rather than speaking once per mod.
    m_updateNoteTimer = new QTimer(this);
    m_updateNoteTimer->setSingleShot(true);
    m_updateNoteTimer->setInterval(2000);
    connect(m_updateNoteTimer, &QTimer::timeout, this, &MainWindow::flushUpdateNote);
    connect(m_nexusCtl, &NexusController::titleFetched,
            this, &MainWindow::onTitleFetched);
    connect(m_nexusCtl, &NexusController::modFileSiblings,
            this, &MainWindow::onModFileSiblings);
    connect(m_nexusCtl, &NexusController::expectedChecksumFetched,
            this, &MainWindow::onExpectedChecksumFetched);
    connect(m_nexusCtl, &NexusController::fileListFetched,
            this, &MainWindow::onFileListFetched);
    connect(m_nexusCtl, &NexusController::fileListFetchFailed,
            this, &MainWindow::onFileListFetchFailed);
    connect(m_nexusCtl, &NexusController::dependenciesScanned,
            this, &MainWindow::onDependenciesScanned);
    connect(m_nexusCtl, &NexusController::dependencyScanFailed,
            this, &MainWindow::onDependencyScanFailed);

    m_installCtl = new InstallController(this);
    connect(m_installCtl, &InstallController::verificationStarted,
            this, &MainWindow::onVerificationStarted);
    connect(m_installCtl, &InstallController::verified,
            this, &MainWindow::onArchiveVerified);
    connect(m_installCtl, &InstallController::verificationFailed,
            this, &MainWindow::onArchiveVerificationFailed);
    connect(m_installCtl, &InstallController::extractionSucceeded,
            this, &MainWindow::onExtractionSucceeded);
    connect(m_installCtl, &InstallController::extractionFailed,
            this, &MainWindow::onExtractionFailed);
    connect(m_installCtl, &InstallController::extractionCancelled,
            this, &MainWindow::onExtractionCancelled);

    m_loadCtl = new LoadOrderController(this);
    connect(m_loadCtl, &LoadOrderController::conflictsScanned,
            this, &MainWindow::onConflictsScanned);
    connect(m_loadCtl, &LoadOrderController::missingMastersScanned,
            this, &MainWindow::onMissingMastersScanned);
    connect(m_loadCtl, &LoadOrderController::translationsScanned,
            this, &MainWindow::onTranslationsScanned);
    connect(m_loadCtl, &LoadOrderController::translationScanProgress,
            this, [this](int percent) {
        if (!m_translationOverlay) return;
        // Switched off while this scan ran (the toggle, or View > Translation
        // tools): its progress is nobody's business any more.
        if (!m_untranslatedNotices) return;
        // A scan buffered mid-flight re-fires from inside the controller, not
        // from runTranslationScan, so its panel would never be put up - the
        // second pass would run invisibly, which is the exact complaint the
        // panel exists to answer. Every scan opens with a 0, so treat that as
        // the start signal wherever it came from.
        if (!m_translationOverlay->isRunning())
            m_translationOverlay->begin(T("untranslated_scanning"));
        m_translationOverlay->setPercent(percent);
    });

    connect(qApp, &QApplication::aboutToQuit, this, &MainWindow::saveModList);

    m_forbidden = new ForbiddenModsRegistry(this);
    reloadForbiddenMods();

    m_backups = new BackupManager(
        [this]{ return modlistPath(); },
        [this]{ saveModList(); },
        this);
    connect(m_backups, &BackupManager::restoredFromDisk,
            this, [this](bool fullSync) {
        loadModList();
        reconcileLoadOrder();
        updateModCount();
        updateSectionCounts();
        scheduleConflictScan();
        if (fullSync) syncGameConfig();
    });
    connect(m_backups, &BackupManager::statusMessage,
            this, [this](const QString &msg, int ms) {
        statusBar()->showMessage(msg, ms);
    });

    // Before setupMenuBar() so the Columns submenu can wire its actions; the
    // widget is parented into the central layout in setupCentralWidget().
    m_columnHeader = new ColumnHeader(this);
    m_tbCustom     = new ToolbarCustomization(this);
    m_importFlow   = new ImportFlow(*this, this);
    m_deployFlow   = new DeployFlow(*this, this);
    // Start says "Running" while a launch is under way, so a second click
    // cannot start the game again. See launch_ui.h for what each signal buys.
    connect(m_deployFlow, &DeployFlow::launchStarted,   this,
            [this] { setLaunchRunning(true, false); });
    connect(m_deployFlow, &DeployFlow::launchMonitored, this,
            [this] {
                setLaunchRunning(true, true);
                // The game is up and the window is idle, which is the one
                // moment a sweep of every store costs the user nothing. It
                // is what keeps the dropdown honest about games uninstalled
                // since the last run (game_visibility.h); announce=false, so
                // it says nothing and only the menu changes.
                runGameDetectSweep(/*announce=*/false);
            });
    connect(m_deployFlow, &DeployFlow::launchFinished,  this,
            [this] { setLaunchRunning(false, false); });
    // The Launcher button's own hold: "Launching…" while the launcher is up.
    connect(m_deployFlow, &DeployFlow::launcherStarted,   this,
            [this] { setLauncherRunning(true, false); });
    connect(m_deployFlow, &DeployFlow::launcherMonitored, this,
            [this] { setLauncherRunning(true, true); });
    connect(m_deployFlow, &DeployFlow::launcherFinished,  this,
            [this] { setLauncherRunning(false, false); });
    connect(m_deployFlow, &DeployFlow::gameFolderChanged, this,
            &MainWindow::updateScriptHookAction);
    m_libraryFlow  = new LibraryFlow(*this, this);
    // The Windows tools (TexGen, DynDOLOD, xEdit) run in the game's prefix.
    // While one runs, folder adoption waits: the flow registers the tool's
    // output folder itself, as a ticked row at the bottom, and a pass landing
    // first would have made it an unticked row in the middle.
    m_lodFlow      = new LodFlow(*this, *m_deployFlow, this);
    connect(m_lodFlow, &LodFlow::toolStarted, this, [this](const QString &label) {
        m_toolRunning = true;
        m_libraryFlow->setAdoptionPaused(true);
        statusBar()->showMessage(T(Tk::tools_started_status).arg(label), 0);
    });
    connect(m_lodFlow, &LodFlow::toolFinished, this, [this] {
        m_toolRunning = false;
        m_libraryFlow->setAdoptionPaused(false);
        statusBar()->clearMessage();
        m_libraryFlow->adoptNewFolders();
    });
    // The LODs button follows the list: every re-evaluation of the deploy
    // state asks the flow again, and the flow says whether the LODs are the
    // list's. Both the toolbar button and the Tools menu entry follow.
    connect(m_deployFlow, &DeployFlow::deployStateChanged, m_lodFlow,
            &LodFlow::refreshLodState);
    connect(m_lodFlow, &LodFlow::lodStateChanged, this,
            [this](LodFlow::LodState state, const QString &tip) {
                const bool current = state == LodFlow::LodState::Current;
                for (QAction *a : {m_actGenerateLodsTb, m_actGenerateLods}) {
                    if (!a) continue;
                    a->setToolTip(tip);
                }
                // The toolbar button carries the state in its words and its
                // colour rather than by going grey. Work to do is a filled
                // red button in Check Updates' own shape - white text, so the
                // ▲ is white too - and nothing to do is quiet blue lettering.
                // Both can be pressed: the pre-flight report is the step that
                // asks whether you meant it.
                if (m_actGenerateLodsTb)
                    m_actGenerateLodsTb->setText(current ? T(Tk::toolbar_lods_current)
                                                         : T(Tk::toolbar_update_lods));
                if (m_lodsBtn) {
                    static const QString filled = QStringLiteral(
                        "QToolButton { background-color: %1; color: white;"
                        "  font-weight: bold; border-radius: 4px; padding: 3px 10px; }"
                        "QToolButton:hover   { background-color: #d9473a; }"
                        "QToolButton:pressed { background-color: #962d22; }");
                    if (current)
                        tintText(m_lodsBtn, QColor(QStringLiteral("#1a6fa8")));
                    else
                        tintText(m_lodsBtn, QColor(QStringLiteral("#c0392b")), filled);
                }
            });
    // The Deploy button follows the same signal, and says the same two things
    // the orange banner says - except that it is also there when there is
    // nothing to say, which is the whole reason it exists. A redeploy you can
    // only reach while something is already wrong is not a redeploy you can
    // reach. Clickable in both states: deploying an unchanged list moves no
    // files now, so the quiet case costs a confirmation and nothing else.
    connect(m_deployFlow, &DeployFlow::deployStateChanged, this, [this] {
        if (!m_actDeployTb) return;
        const bool behind = !m_deployFlow->everDeployed() || m_deployFlow->deployIsStale();
        // On change only: this fires on every save and every profile switch,
        // and the LODs button next to it logs its state the same way. It is
        // also the only way to see what the button says from a headless run,
        // since nothing builds a MainWindow in the tests.
        const int now = behind ? (m_deployFlow->everDeployed() ? 1 : 2) : 0;
        if (now != m_lastDeployBtnState)
            qCInfo(logging::lcTools).nospace()
                << "deploy: button=" << (now == 0 ? "current" : now == 1 ? "stale" : "never");
        m_lastDeployBtnState = now;
        if (behind) {
            const int n = deployableModCount(m_model.all());
            m_actDeployTb->setText(n > 0 ? T(Tk::toolbar_deploy_count).arg(n)
                                         : T(Tk::toolbar_deploy));
            m_actDeployTb->setToolTip(m_deployFlow->everDeployed()
                                          ? T(Tk::toolbar_deploy_tip_stale)
                                          : T(Tk::toolbar_deploy_tip_never));
        } else {
            m_actDeployTb->setText(T(Tk::toolbar_deploy_current));
            m_actDeployTb->setToolTip(T(Tk::toolbar_deploy_tip_current));
        }
        if (m_deployBtn) {
            static const QString filled = QStringLiteral(
                "QToolButton { background-color: %1; color: white;"
                "  font-weight: bold; border-radius: 4px; padding: 3px 10px; }"
                "QToolButton:hover   { background-color: #d9473a; }"
                "QToolButton:pressed { background-color: #962d22; }");
            if (behind)
                tintText(m_deployBtn, QColor(QStringLiteral("#c0392b")), filled);
            else
                tintText(m_deployBtn, QColor(QStringLiteral("#1a6fa8")));
        }
    });
    // PG Patcher follows the list too, but as presence rather than staleness:
    // the button is there when the list provides the tool and gone when it
    // does not, since a button whose only possible action is "ask me where
    // the program is" is not worth the width.
    connect(m_lodFlow, &LodFlow::pgPatcherStateChanged, this,
            [this](bool present) {
                m_pgPatcherPresent = present;
                for (QAction *a : {m_actPGPatcherTb, m_actRunPGPatcher}) {
                    if (!a) continue;
                    a->setProperty("nerev_profile_visible", present);
                }
                if (m_actPGPatcherTb && m_tbCustom)
                    m_tbCustom->applyVisibility(m_actPGPatcherTb);
                if (m_actRunPGPatcher) m_actRunPGPatcher->setVisible(present);
            });
    setupMenuBar();
    setupToolbar();
    setupCentralWidget();
    setupDownloadQueue();
    // ScanCoordinator must exist before loadModList(), which calls
    // warmDataFoldersCache() on the worker.
    m_scans = new ScanCoordinator([this] { return m_model.all(); },
                                  this);
    // The folder scan written down by the last run. One file read here saves
    // re-walking every mod folder: measured at 16.8 s of a profile switch on a
    // 409-mod library, against a stat per directory to check an entry is still
    // good. scan_cache.h has the numbers and the one case the app's own
    // invalidation cannot cover.
    m_scans->loadPersistedCache(resolveUserStatePath("scan_cache.json"));
    connect(m_scans, &ScanCoordinator::sizesScanned,
            this, &MainWindow::onModSizesScanned);
    // Qualified: these are WindowShell overrides, and a constructor calls its own
    // class's version anyway; saying so keeps the analyzer's virtual-call check quiet.
    MainWindow::loadModList();
    // The translate editor's first open builds the vanilla-text table - a walk
    // of Morrowind's masters, ~94 MB. Start it on a worker now, in the shadow
    // of the modlist load, so that first open finds it already built. Only
    // while the translation tools are shown: hidden, nothing opens the editor,
    // and switching them on (View menu) warms it then.
    if (Settings::translationToolsVisible()) warmVanillaTextAsync();
    loadLoadOrder();
    absorbExternalLoadOrder(); // respect reorders done in OpenMW Launcher
    m_downloadQueue->cleanStaleDownloads();
    repairEmptyModPaths();
    MainWindow::reconcileLoadOrder();  // bring loadOrderRef() up-to-date with installed mods
    MainWindow::syncGameConfig();
    MainWindow::scanMissingMasters();
    MainWindow::updateSectionCounts();
    m_mastersScanTimer = new QTimer(this);
    m_mastersScanTimer->setSingleShot(true);
    m_mastersScanTimer->setInterval(200);
    connect(m_mastersScanTimer, &QTimer::timeout,
            this, &MainWindow::runMissingMastersScan);

    // Translation-coverage debounce. Much longer than the conflict scan's
    // 400ms: this one reads record bodies, so it should not chase every
    // keystroke of a drag-reorder. Only armed while the toggle is on.
    m_translationTimer = new QTimer(this);
    m_translationTimer->setSingleShot(true);
    m_translationTimer->setInterval(1500);
    connect(m_translationTimer, &QTimer::timeout,
            this, &MainWindow::runTranslationScan);
    // First scan for a user who left the toggle on last session.
    scheduleTranslationScan();

    // The free pass has nothing to debounce against - it opens no file - so
    // its interval is zero and it exists only to coalesce: it is started from
    // inside itemChanged, and saving a list touches every row.
    m_namePairTimer = new QTimer(this);
    m_namePairTimer->setSingleShot(true);
    m_namePairTimer->setInterval(0);
    connect(m_namePairTimer, &QTimer::timeout,
            this, &MainWindow::refreshNameTranslationPairs);
    // No first pass needed here: loadModList ran above and marked the list
    // itself, and the one path where it returns early leaves the previous
    // list - already marked - standing.
    // And tell a Bethesda profile straight away if its list has never reached
    // the game - that is true from the moment the window opens, not only once
    // something is edited.
    m_deployFlow->updateDeployHint();
    // And after it, so it wins the banner: a list that is not merely stale
    // but absent, because the app's folder moved and left its state behind.
    maybeWarnListMissing();
    // Same reasoning for a mod whose DLL the installed game cannot load: it
    // is behind from the moment the window opens, and waiting for the user to
    // press Start to say so is how they find out from the game instead.
    m_deployFlow->refreshScriptExtenderFlags();
    // And rows for the Creations the game downloaded since last time: now,
    // and whenever the window comes back to the front, since the game's own
    // menu downloads them while the user is away from here.
    m_deployFlow->scheduleCreationsCheck();
    connect(qApp, &QGuiApplication::applicationStateChanged, this,
            [this](Qt::ApplicationState state) {
                if (state != Qt::ApplicationActive) return;
                m_deployFlow->scheduleCreationsCheck();
                // A script hook unpacked into the game folder by hand.
                updateScriptHookAction();
                // And folders the user made in the file manager while they were away.
                // This is the moment MO2's refresh covers; it costs one stat unless
                // the mods directory has actually changed (LibraryFlow keeps its
                // mtime), so it is cheap enough to do on every activation.
                if (m_libraryFlow) m_libraryFlow->adoptNewFolders();
            });

    // saveModList debounce (see scheduleSaveModList()). closeEvent stops it
    // before the synchronous flush.
    m_saveModListTimer = new QTimer(this);
    m_saveModListTimer->setSingleShot(true);
    m_saveModListTimer->setInterval(150);
    connect(m_saveModListTimer, &QTimer::timeout,
            this, [this]() { saveModList(); });

    QTimer::singleShot(0, m_scans, &ScanCoordinator::scheduleSizeScan);

    // Pre-warm QMessageBox: standardPixmap/QIcon::fromTheme/the box itself page
    // in cold off FUSE, adding 200-500 ms to the first dialog. Deferred 100 ms
    // past first paint.
    //
    // AppImage only, which the comment always claimed and the code never
    // checked. A normal install or dev build reads all of this off the local
    // filesystem with nothing to warm, so it was paying for the warmup and, on
    // Wayland, for a stray dialog with it.
    if (!qEnvironmentVariableIsEmpty("APPIMAGE")) {
        QTimer::singleShot(100, this, [this]() {
            for (auto sp : {QStyle::SP_MessageBoxQuestion, QStyle::SP_MessageBoxWarning,
                            QStyle::SP_MessageBoxInformation, QStyle::SP_MessageBoxCritical}) {
                (void)style()->standardPixmap(sp, nullptr, this);
            }
            for (const char *name : {"dialog-question", "dialog-warning",
                                      "dialog-information", "dialog-error"}) {
                (void)QIcon::fromTheme(QLatin1String(name));
            }

            // grab(), never show(). WA_DontShowOnScreen is an X11-era promise
            // Wayland does not keep: show() commits a surface and the
            // compositor maps it regardless, which is how a textless Yes/No
            // dialog appeared at every startup. grab() polishes, lays out and
            // renders the box into a pixmap without ever creating a platform
            // window, so there is nothing a compositor could show.
            QMessageBox box(this);
            box.setIcon(QMessageBox::Question);
            box.setText(QStringLiteral(" "));
            box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
            (void)box.grab();
        });
    }

    // Background AppImage warmup: page-cache the bundled Qt plugins, icon themes
    // and shared libs so first use doesn't stall on a cold FUSE read off the
    // squashfs mount. Runs on the pool while the user browses. Skipped on regular
    // installs. Small frequently-faulted dirs (plugin .so's) first, then assets.
    if (!qEnvironmentVariableIsEmpty("APPIMAGE")) {
        QTimer::singleShot(250, this, []() {
            (void)QtConcurrent::run([]() {
                QString appDir = qEnvironmentVariable("APPDIR");
                if (appDir.isEmpty()) {
                    // Derive from applicationDirPath ($APPDIR/usr/bin).
                    appDir = QDir(QCoreApplication::applicationDirPath())
                                 .filePath(QStringLiteral("../.."));
                    appDir = QDir(appDir).canonicalPath();
                }
                if (appDir.isEmpty() || !QDir(appDir).exists()) return;

                static const QStringList warmupSubdirs = {
                    QStringLiteral("usr/plugins/imageformats"),
                    QStringLiteral("usr/plugins/styles"),
                    QStringLiteral("usr/plugins/platformthemes"),
                    QStringLiteral("usr/plugins/iconengines"),
                    QStringLiteral("usr/plugins/tls"),
                    QStringLiteral("usr/plugins/platforminputcontexts"),
                    QStringLiteral("usr/plugins/xcbglintegrations"),
                    QStringLiteral("usr/lib"),
                    QStringLiteral("usr/share/icons"),
                };

                QByteArray scratch(64 * 1024, '\0');
                for (const QString &sub : warmupSubdirs) {
                    const QString root = QDir(appDir).filePath(sub);
                    if (!QDir(root).exists()) continue;
                    QDirIterator it(root, QDir::Files | QDir::NoSymLinks,
                                    QDirIterator::Subdirectories);
                    while (it.hasNext()) {
                        QFile f(it.next());
                        if (!f.open(QIODevice::ReadOnly)) continue;
                        while (!f.atEnd()
                               && f.read(scratch.data(), scratch.size()) > 0)
                        { /* drain into page cache */ }
                    }
                }
            });
        });
    }

    // One-time reminder if LOOT is missing, else "auto-sort skipped" is silent.
    QTimer::singleShot(800, this, &MainWindow::maybeShowLootMissingBanner);
    // Once per checkout: a build run from a git work tree keeps its state
    // there, where a deep clean deletes it - say where the backups went.
    QTimer::singleShot(1500, this, &MainWindow::maybeShowBackupMirrorNotice);
    // First-run welcome, then the desktop-shortcut and missing-tools prompts
    // in sequence. Deferred so the window paints before the modal grabs focus.
    QTimer::singleShot(300, this, &MainWindow::maybeShowFirstRunWizard);

    // Animation timer for "installing" spinner (120 ms ≈ 8 fps)
    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(120);
    connect(m_animTimer, &QTimer::timeout, this, &MainWindow::onAnimTick);
    m_animTimer->start();

    // Conflict scan - debounce timer (400 ms single-shot)
    m_conflictTimer = new QTimer(this);
    m_conflictTimer->setSingleShot(true);
    m_conflictTimer->setInterval(400);
    connect(m_conflictTimer, &QTimer::timeout, this, &MainWindow::runConflictScan);
    MainWindow::scheduleConflictScan();

    // Disable-warning batching. Zero-shot rather than immediate on purpose:
    // itemChanged is emitted from inside QListModel::setData, so a dialog
    // exec'd from that slot would re-enter the event loop mid-emission and a
    // reorder could move rows out from under the item pointers. Deferring by
    // one turn also coalesces "disable all in section" into a single dialog
    // instead of one per row.
    m_depWarnTimer = new QTimer(this);
    m_depWarnTimer->setSingleShot(true);
    m_depWarnTimer->setInterval(0);
    connect(m_depWarnTimer, &QTimer::timeout,
            this, &MainWindow::checkPendingDisables);

    // Drip-feed: one onInstallFromNexus at a time so the Nexus rate-limiter and
    // the modal file pickers don't pile up.
    m_bulkInstall = new BulkInstallQueue(
        [this](const QUuid &row) { return rowById(row); },
        [this](ModRow item) { onInstallFromNexus(item); }, this);
    connect(m_bulkInstall, &BulkInstallQueue::statusMessage,
            this, [this](const QString &msg, int ms) {
        statusBar()->showMessage(msg, ms);
    });

    statusBar()->showMessage(T("status_ready"));

    // Re-check the nxm:// handler every launch (the exec path can move), but
    // only when the user kept the wizard's "register" box ticked.
    QTimer::singleShot(200, this, [this]() {
        if (Settings::registerNxmHandler()) checkNxmHandlerRegistration();
    });

    // Undo / redo shortcuts
    auto *undoSc = new QShortcut(QKeySequence::Undo, this);
    connect(undoSc, &QShortcut::activated, m_undoStack, &UndoStack::performUndo);
    auto *redoSc = new QShortcut(QKeySequence::Redo, this);
    connect(redoSc, &QShortcut::activated, m_undoStack, &UndoStack::performRedo);

    // Alt+Up / Alt+Down move the current row one place (debounced save, so
    // holding the key rapid-fires moves without a write per step).
    auto *moveUpSc = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Up), this);
    connect(moveUpSc, &QShortcut::activated, this, &MainWindow::onMoveUp);
    auto *moveDownSc = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Down), this);
    connect(moveDownSc, &QShortcut::activated, this, &MainWindow::onMoveDown);

    // Ctrl+Home/End: jump to first/last row even with no selection. Qt's
    // built-in handlers need a current item and fail silently on a freshly
    // loaded list where nothing is highlighted, so do it by hand.
    // `step` walks on to the nearest VISIBLE row. Jumping straight at
    // count()-1 worked until the last rows were hidden, which they are
    // whenever the final separator is collapsed or a filter is on
    // (filter_bar.cpp hides both). Qt will not scroll to a hidden item and
    // does not complain, so Ctrl+End simply appeared to do nothing - and
    // only sometimes, which is what made it look random.
    auto jumpTo = [this](int row, int step) {
        if (!m_modList || m_modList->count() == 0) return;
        const int n = m_modList->count();
        for (row = qBound(0, row, n - 1); row >= 0 && row < n; row += step) {
            ModRow target = m_modList->item(row);
            if (!target || target.isHidden()) continue;
            m_modList->setCurrentItem(target);
            m_modList->scrollToItem(target, QAbstractItemView::PositionAtCenter);
            return;
        }
    };
    auto *homeSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Home), this);
    connect(homeSc, &QShortcut::activated, this, [jumpTo]{ jumpTo(0, 1); });
    auto *endSc  = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_End),  this);
    connect(endSc,  &QShortcut::activated, this,
        [this, jumpTo]{ jumpTo(m_modList ? m_modList->count() - 1 : 0, -1); });

    // Ctrl+F: focus the filter bar so the user can start typing immediately.
    auto *findSc = new QShortcut(QKeySequence::Find, this);
    connect(findSc, &QShortcut::activated, this, [this]{
        m_filterBar->focus();
    });

    // Ctrl+W: close() not qApp->quit(), so QCloseEvent + aboutToQuit fire and the
    // shutdown hooks (saveModList etc.) still run.
    auto *closeSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_W), this);
    connect(closeSc, &QShortcut::activated, this, &MainWindow::close);
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event)
{
    // While a name is being edited in place, every key belongs to the
    // editor. A QLineEdit does not accept Return, so it bubbles up to the
    // list and this filter read it as "open the mod's dialog": pressing
    // Enter to confirm a rename opened the dialog instead (2026-12-23).
    // Delete would have reached onRemoveSelected the same way.
    if ((obj == m_modList || obj == m_modList->viewport())
        && event->type() == QEvent::KeyPress && m_modList->isEditing())
        return QMainWindow::eventFilter(obj, event);

    if (obj == m_modList && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Delete && !m_modList->selectedItems().isEmpty()) {
            onRemoveSelected();
            return true;
        }
        if ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter)
                && !m_modList->selectedItems().isEmpty()) {
            onItemDoubleClicked(m_modList->selectedItems().first());
            return true;
        }
        // Rename in place. Handled here rather than through Qt's
        // EditKeyPressed trigger, which is Return on macOS - and Return is
        // the dialog, right above.
        if (ke->key() == Qt::Key_F2) {
            if (ModRow cur = m_modList->currentItem()) {
                beginInlineRename(cur);
                return true;
            }
        }
        // A Bethesda.net Creation page on the clipboard becomes a row; any
        // other paste is nobody's here and goes on untouched.
        if (ke->matches(QKeySequence::Paste)) {
            const QClipboard *cb = QApplication::clipboard();
            const QString text = cb ? cb->text().trimmed() : QString();
            if (creations::parseCreationUrl(text)) {
                addCreationRow(text);
                return true;
            }
        }
    }
    if (obj == m_modList->viewport() && event->type() == QEvent::Wheel) {
        auto *we = static_cast<QWheelEvent *>(event);
        if (we->modifiers() & Qt::ControlModifier) {
            if (we->angleDelta().y() > 0)
                m_zoom->zoomIn();
            else if (we->angleDelta().y() < 0)
                m_zoom->zoomOut();
            return true; // don't scroll
        }
    }
    // Push undo before a checkbox toggle: left-press in the checkbox area
    // (leftmost ~22 px of the item).
    if (!m_undoStack->isApplyingState() && obj == m_modList->viewport()
            && event->type() == QEvent::MouseButtonPress) {
        auto *me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton) {
            ModRow item = m_modList->itemAt(me->pos());
            if (item && mod_row::isMod(item)
                     && (item->flags() & Qt::ItemIsUserCheckable)) {
                QRect r = m_modList->visualItemRect(item);
                const int indentPx = item->data(ModRole::HasInListDependency).toBool()
                                         ? ModListDelegate::kDepIndentPx
                                         : 0;
                if (me->pos().x() >= r.left() + indentPx
                    && me->pos().x() <= r.left() + indentPx + 22)
                    m_undoStack->pushUndo();
            }
        }
    }
    return QMainWindow::eventFilter(obj, event);
}


void MainWindow::maybeShowFirstRunWizard()
{
    showFirstRunWizardIfNeeded();
    // The other first-launch prompts follow the wizard (or run at once when
    // there is none) instead of firing from their own timers, which stacked
    // "Add Desktop Shortcut?" and the missing-tools box on top of it.
    checkDesktopShortcut();
    checkExtractorsAvailable();
}

void MainWindow::showFirstRunWizardIfNeeded()
{
    if (Settings::wizardCompleted()) return;

    // Users from before the wizard existed already have profiles/modlists/API
    // keys. Don't show them "pick your game" - detect prior setup and mark
    // completed. The completion flag alone isn't enough; probe for state.
    bool hasExistingModlist = false;
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &it = modRows.at(i);
        if (it.isMod()) {
            hasExistingModlist = true;
            break;
        }
    }
    // Probe every game's on-disk modlist - the current profile might not be the
    // one with mods. Via resolveUserStatePath so AppImage hits AppDataLocation,
    // not the read-only squashfs mount.
    //
    // "With mods", not "exists": every run saves its list on close, header
    // line included, so a file alone is left behind by a first run whose
    // wizard was cancelled or never finished - and that user never saw the
    // wizard again. Only a mod row in the file is prior use.
    const auto holdsMods = [](const QString &path) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
        const QList<ModEntry> rows =
            modlist_serializer::parseModlist(QString::fromUtf8(f.readAll()));
        for (const ModEntry &e : rows)
            if (e.isMod()) return true;
        return false;
    };
    if (!hasExistingModlist) {
        for (const GameProfile &gp : m_profiles->games()) {
            const QString filename = "modlist_" + gp.id + ".txt";
            if (holdsMods(resolveUserStatePath(filename))) {
                hasExistingModlist = true;
                break;
            }
            // Legacy fallback: older builds wrote state alongside the binary,
            // before AppDataLocation became the primary path.
            for (const QString &dir : {QCoreApplication::applicationDirPath() + "/",
                                        QCoreApplication::applicationDirPath() + "/../"})
            {
                if (holdsMods(dir + filename)) {
                    hasExistingModlist = true;
                    break;
                }
            }
            if (hasExistingModlist) break;
        }
    }
    // Other signals of prior use: an API key (keychain or legacy QSettings), a
    // second game profile, or a mods dir / OpenMW path the user set.
    // GameProfileRegistry::load() creates and saves the default "morrowind"
    // profile on the very first launch, so a saved game list by itself is not
    // prior use - testing for a non-empty one skipped the wizard for every
    // new user.
    const QString defaultModsDir = QDir::homePath() + "/Games/nerevarine_mods";
    bool hasExistingSettings =
        !m_apiKey.isEmpty() || !Settings::nexusApiKey().isEmpty();
    for (const GameProfile &gp : m_profiles->games()) {
        if (gp.id != QStringLiteral("morrowind") || !gp.openmwPath.isEmpty()
            || (!gp.modsDir.isEmpty() && gp.modsDir != defaultModsDir)) {
            hasExistingSettings = true;
            break;
        }
    }

    if (hasExistingModlist || hasExistingSettings) {
        Settings::setWizardCompleted(true);
        return;
    }

    firstrun::Result r;
    if (!firstrun::runWizard(this, builtinGameChoices(), r)) {
        // Cancelled. Don't mark completed (they'll see it next launch); app still
        // works with defaults.
        return;
    }

    // Game profile: switchToGame by matching index in the registry.
    for (int i = 0; i < m_profiles->size(); ++i) {
        if (m_profiles->games()[i].id == r.gameId) { switchToGame(i); break; }
    }

    // Mods directory. Create it if missing.
    if (!r.modsDir.isEmpty()) {
        QDir().mkpath(r.modsDir);
        m_modsDir = r.modsDir;
        if (m_downloadQueue) m_downloadQueue->setModsDir(m_modsDir);
        // Go through the active profile so the per-profile modsDir stays in sync.
        m_profiles->setActiveModsDir(r.modsDir);
        saveModList();
    }

    // API key (optional - empty means user skipped)
    if (!r.apiKey.isEmpty()) {
        m_apiKey = r.apiKey;
        saveApiKey(r.apiKey);
        if (m_nexus) m_nexus->setApiKey(m_apiKey);
    }

    // nxm:// handler - force a re-check; the logic inside does the real work.
    Settings::setRegisterNxmHandler(r.registerNxm);
    if (r.registerNxm) checkNxmHandlerRegistration();

    Settings::setWizardCompleted(true);
    statusBar()->showMessage(T("wizard_done_status"), 5000);
}



void MainWindow::updateThemeButton()
{
    if (!m_themeBtn) return;
    // Label names the theme the click will switch TO.
    m_themeBtn->setText(Settings::uiDarkMode() ? T("toolbar_light_mode")
                                               : T("toolbar_dark_mode"));
}




void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    // The toolbar's text colours are stylesheet literals baked for one
    // background; Qt never revisits them. Re-bake on a palette change - our
    // own theme toggle sends one too, and so would a style plugin.
    if (event->type() == QEvent::ApplicationPaletteChange) {
        restyleToolbarTextButtons();
        if (m_modList && m_modList->viewport()) m_modList->viewport()->update();
        return;
    }
    if (event->type() != QEvent::WindowStateChange) return;
    bool nowMax = isMaximized();
    if (nowMax == m_windowMaximized) return;
    m_windowMaximized = nowMax;
    if (m_columnHeader) m_columnHeader->onWindowStateChanged(nowMax);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    // Any geometry change can shift the viewport's left/right edges (frame
    // thickness, scrollbar appearance, manual resize, snap-to-side gestures
    // on tiling WMs).
    if (m_columnHeader) m_columnHeader->updateScrollMargin();
}

// Mod count + collapsible separators

void MainWindow::updateModCount()
{
    const auto c = m_model.modCounts();
    m_modCountLabel->setText(T("status_mod_count").arg(c.active).arg(c.total));
}



// NXM handler registration. Nexus uses two schemes: nxm:// (standard) and
// nxms:// (premium/CDN). Both must be registered or KDE/KIO throws "Unknown
// protocol: nxms" and nothing downloads.

// Forbidden mods


void MainWindow::checkDesktopShortcut()
{
    if (Settings::skipDesktopCheck())
        return;

    QString desktopDir = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (desktopDir.isEmpty())
        return;

    QString shortcutPath = desktopDir + "/nerevarine_organizer.desktop";
    if (QFile::exists(shortcutPath))
        return;

    QMessageBox dlg(this);
    dlg.setWindowTitle(T("desktop_shortcut_title"));
    dlg.setIcon(QMessageBox::Question);
    dlg.setText(T("desktop_shortcut_question"));

    auto *dontAsk = new QCheckBox(T("desktop_shortcut_dont_ask"), &dlg);
    dlg.setCheckBox(dontAsk);
    dlg.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    dlg.setDefaultButton(QMessageBox::Yes);

    int result = dlg.exec();

    if (dontAsk->isChecked())
        Settings::setSkipDesktopCheck(true);

    if (result != QMessageBox::Yes)
        return;

    // Install icon to ~/.local/share/icons so the compositor can find it
    QString iconDir = QDir::homePath() + "/.local/share/icons/hicolor/256x256/apps";
    QDir().mkpath(iconDir);
    QString iconDest = iconDir + "/nerevarine_organizer.png";
    if (!QFile::exists(iconDest))
        QFile::copy(":/assets/icons/cystal_full_0.png", iconDest);
    subprocess::execute("gtk-update-icon-cache",
                      {"-f", "-t", QDir::homePath() + "/.local/share/icons/hicolor"});

    // Write .desktop file
    QFile f(shortcutPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        ui::warn(this, T("desktop_shortcut_title"), T("desktop_shortcut_failed").arg(shortcutPath));
        return;
    }
    QString shortcutExec = qEnvironmentVariable("APPIMAGE");
    if (shortcutExec.isEmpty())
        shortcutExec = QCoreApplication::applicationFilePath();
    QTextStream out(&f);
    out << "[Desktop Entry]\n"
        << "Name=Nerevarine Organizer\n"
        << "Comment=Mod manager for Morrowind / OpenMW\n"
        << "Exec=" << desktopExecQuote(shortcutExec) << "\n"
        << "Icon=nerevarine_organizer\n"
        << "Terminal=false\n"
        << "Type=Application\n"
        << "Categories=Game;Utility;\n"
        << "StartupWMClass=nerevarine_organizer\n";
    f.close();

    // Mark it as executable (required by some desktop environments)
    f.setPermissions(f.permissions()
                     | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);

    statusBar()->showMessage(T("desktop_shortcut_created"), 4000);
}

// NXM URL → download


// Download queue - implementation lives in src/downloadqueue.cpp

// sanitizeFolderName - moved to include/fs_utils.h (fsutils::sanitizeFolderName).
// The `using` declaration below keeps existing call sites short.
using fsutils::sanitizeFolderName;


std::expected<void, QString>
MainWindow::verifyAndExtract(const QString &archivePath, ModRow placeholder)
{
    // Pre-flight the two invariants the controller silently relied on.
    // Previously a null placeholder was a segfault and a missing archive
    // was a misleading "size mismatch (actual: 0)" downstream.
    if (!placeholder) {
        qCWarning(logging::lcInstall)
            << "verifyAndExtract: null placeholder for" << archivePath;
        return std::unexpected(QStringLiteral("null-placeholder"));
    }
    if (archivePath.isEmpty() || !QFileInfo::exists(archivePath)) {
        qCWarning(logging::lcInstall)
            << "verifyAndExtract: archive missing:" << archivePath;
        statusBar()->showMessage(
            T("status_extraction_failed"), 4000);
        return std::unexpected(QStringLiteral("archive-missing"));
    }

    // Expectations off the placeholder. Absent -> controller short-circuits and
    // signals verified() immediately (local-archive drops, NXM flows whose
    // metadata fetch failed). Ones stashed for another file - the app's own
    // pick, when a free account then fetched a different file from the
    // website - are dropped here rather than failing a good download; the
    // structural test in the download queue has already covered corruption.
    const auto expect = placeholder_state::applicableExpectations(placeholder);
    if (expect.md5.isEmpty() && expect.size <= 0
        && (placeholder->data(ModRole::ExpectedSize).toLongLong() > 0
            || !placeholder->data(ModRole::ExpectedMd5).toString().trimmed().isEmpty())) {
        qCInfo(logging::lcInstall)
            << "expectations stashed for file"
            << placeholder->data(ModRole::ExpectedFileId).toLongLong()
            << "do not describe file"
            << placeholder->data(ModRole::PendingFileId).toLongLong()
            << "being installed; verification skipped";
        placeholder_state::clearExpectations(placeholder);
    }
    const QString expectedMd5  = expect.md5;
    const qint64  expectedSize = expect.size;
    // Tokens minted in prepareItemForInstall(); a path without one is an older
    // placeholder - backfill so InstallController signals can match it.
    QUuid token = placeholder->data(ModRole::InstallToken).toUuid();
    if (token.isNull()) {
        token = QUuid::createUuid();
        placeholder->setData(ModRole::InstallToken, token);
    }
    m_installCtl->verifyArchive(archivePath, token, expectedMd5, expectedSize);
    return {};
}

void MainWindow::onVerificationStarted(const QString &archivePath)
{
    statusBar()->showMessage(
        T("status_verifying").arg(QFileInfo(archivePath).fileName()));
}

void MainWindow::onArchiveVerified(const QString &archivePath, const QUuid &installToken)
{
    // Look up by token. May be in m_modList (active profile), m_strandedInstalls
    // (parked across a profile switch), or gone (row removed mid-verify, restart).
    QString profileKey;
    ModRow placeholder = findPlaceholderByToken(installToken, &profileKey);
    if (!placeholder) {
        QFile::remove(archivePath);
        return;
    }
    // Nothing to verify, or verify succeeded. MD5 path shows a transient
    // "verified OK" so the user sees the hash ran; empty path says nothing.
    if (!placeholder->data(ModRole::ExpectedMd5).toString().trimmed().isEmpty())
        statusBar()->showMessage(T("verify_status_ok"), 3000);
    // Clear expectation roles now that they've served their purpose
    // (NexusFileName stays: extractAndAdd consumes it for the rename).
    placeholder->setData(ModRole::ExpectedMd5,    QVariant());
    placeholder->setData(ModRole::ExpectedSize,   QVariant());
    placeholder->setData(ModRole::ExpectedFileId, QVariant());
    if (const auto r = extractAndAdd(archivePath, placeholder); !r) {
        qCWarning(logging::lcInstall)
            << "extractAndAdd after verify failed precondition:" << r.error();
    }
}


std::expected<void, QString>
MainWindow::extractAndAdd(const QString &archivePath, ModRow placeholder)
{
    // Pre-flight what the controller used to assume. A stale/missing archive
    // reached QProcess and surfaced as "unzip exit code 9"; an unset mods dir
    // unpacked into the cwd.
    if (!placeholder) {
        qCWarning(logging::lcInstall)
            << "extractAndAdd: null placeholder for" << archivePath;
        return std::unexpected(QStringLiteral("null-placeholder"));
    }
    if (archivePath.isEmpty() || !QFileInfo::exists(archivePath)) {
        qCWarning(logging::lcInstall)
            << "extractAndAdd: archive missing:" << archivePath;
        statusBar()->showMessage(
            T("status_extraction_failed"), 4000);
        return std::unexpected(QStringLiteral("archive-missing"));
    }
    if (m_modsDir.isEmpty()) {
        // Active profile hasn't picked a mods dir yet (new profile from the
        // toolbar or WJ test flow). Prompt before bailing - the "clean modlist,
        // where do you want mods?" hand-off.
        if (!ensureModsDirForActiveProfile()) {
            qCWarning(logging::lcInstall)
                << "extractAndAdd: user cancelled the mods-dir prompt";
            statusBar()->showMessage(
                T("status_extraction_failed"), 4000);
            return std::unexpected(QStringLiteral("mods-dir-unset"));
        }
    }

    // QProcess + extension-dispatch live in InstallController; FOMOD wizard and
    // addModFromPath run from onExtractionSucceeded below.
    //
    // The placeholder's ModPath is passed as a "reuse hint" so the controller
    // extracts back into the existing wrapper dir on reinstall/cross-machine
    // sync. Without it each install coins a fresh "_<ts>" wrapper and the path
    // drifts.
    //
    // Exception: a merge-in-progress row still points ModPath at the folder
    // we're about to overlay. Reusing it would make resolveReuseWrapper wipe
    // those files first (if the optional's basename matches). Force a fresh
    // extract dir; the overlay onto MergeTargetPath happens in
    // onExtractionSucceeded.
    QString reuseHint;
    if (placeholder->data(ModRole::MergeTargetPath).toString().isEmpty()) {
        reuseHint = placeholder->data(ModRole::ModPath).toString();
        // Copy-on-write fork: if the folder is shared with another profile,
        // never reuse/overwrite it. Extract fresh so this reinstall/update lands
        // in THIS profile's copy while the other keeps the original (sibling-
        // dedup + prevModPath deletes are already shared-aware).
        if (!reuseHint.isEmpty()
            && modPathReferencedByOtherProfile(mod_sharing::cleanModPath(reuseHint))) {
            statusBar()->showMessage(T("share_fork_on_reinstall"), 6000);
            reuseHint.clear();
        }
    }
    QUuid token = placeholder->data(ModRole::InstallToken).toUuid();
    if (token.isNull()) {
        token = QUuid::createUuid();
        placeholder->setData(ModRole::InstallToken, token);
    }
    // Name hint used only when the download turns out to be a bare loose file
    // (not an archive) whose name carries no usable extension - so it lands as
    // "<mod title>.esp" rather than a bare download id.
    QString looseHint = placeholder->data(ModRole::NexusTitle).toString().trimmed();
    if (looseHint.isEmpty())
        looseHint = placeholder->data(ModRole::CustomName).toString().trimmed();

    // A CDN download can land under a bare, extensionless id. Give it its real
    // name before extracting so the mod FOLDER (named after the archive
    // basename) comes out proper and stable - routing itself is already
    // magic-based and correct either way. Only touch a file we staged inside
    // modsDir (never a user's dragged-in file elsewhere), prefer the
    // authoritative Nexus files.json name, and keep it best-effort: a rename
    // must never block an otherwise-good install.
    QString effectivePath = archivePath;
    if (QFileInfo(archivePath).absolutePath() == QDir(m_modsDir).absolutePath()) {
        QByteArray header;
        if (QFile hf(archivePath); hf.open(QIODevice::ReadOnly))
            header = hf.read(16);
        const QString currentName = QFileInfo(archivePath).fileName();
        const QString corrected = archive_magic::archiveFileName(
            currentName,
            placeholder->data(ModRole::NexusFileName).toString().trimmed(),
            archive_magic::sniff(header));
        if (corrected != currentName) {
            const QString target = QDir(m_modsDir).filePath(corrected);
            if (!QFileInfo::exists(target) && QFile::rename(archivePath, target))
                effectivePath = target;
        }
    }
    placeholder->setData(ModRole::NexusFileName, QVariant());  // consumed

    // The same title the loose-file branch uses names the mod's FOLDER, so a
    // plain archive lands in "<mod title>" exactly as a FOMOD/BAIN install
    // already did - the inconsistency a user reported was these two paths
    // disagreeing, not a bug in either.
    m_installCtl->extractArchive(effectivePath, m_modsDir, token, reuseHint, looseHint,
                                 looseHint);
    return {};
}



void MainWindow::resetPlaceholderAfterInstallCancel(ModRow placeholder,
                                                     const QString &archivePath)
{
    // Row may have been removed mid-install.  Bail silently if so.
    if (!placeholder || !m_modList->indexFromItem(placeholder).isValid())
        return;

    // An update, Replace or Merge that did not land: this row is an installed
    // mod whose folder was never touched. Back to installed there, rather
    // than "not installed", which orphaned the live folder (the Merge case
    // alone was handled; an update's or a Replace's cancel lost the mod).
    if (!placeholder_state::restoreInstalled(placeholder))
        placeholder_state::resetToNotInstalled(
            placeholder, QFileInfo(archivePath).completeBaseName());
    saveModList();
}

void MainWindow::commitInstalledFileId(ModRow item)
{
    if (!item) return;
    // The install landed: the file it fetched is now the row's file, and
    // whatever Check Updates said about the previous one no longer applies.
    if (const qint64 f = item->data(ModRole::PendingFileId).toLongLong(); f > 0)
        item->setData(ModRole::NexusFileId, QVariant::fromValue(f));
    item->setData(ModRole::PendingFileId,  QVariant());
    item->setData(ModRole::FileSuperseded, QVariant());
}

void MainWindow::prepareItemForInstall(ModRow item)
{
    QString name = item->data(ModRole::CustomName).toString();
    if (name.isEmpty()) name = item->text();
    item->setText(QString("⠋ %1 (%2)").arg(T("status_installing_label"), name));
    mod_row::setInstallStatus(item, InstallStatus::Installing);
    // The line that used to clear UpdateFoundThisSession here is gone. It was
    // redundant - pendingUpdateRows already skips a row that is not Installed,
    // which Installing above has just made true - and it was destructive,
    // because nothing could tell later whether the mark had been there. So a
    // cancelled update lost its place in the count, the button turned back
    // into "Check Updates", and the next click rescanned 409 mods instead of
    // retrying. What that comment actually wanted is ModRole::UpdateDeferred,
    // set when an update is turned down rather than when one is started.
    // Mint a stable per-install identity so InstallController signals can
    // route back to this row even after a profile switch parks it in
    // m_strandedInstalls.  Reuse an existing token if one is already
    // present (re-install of a row that still carries a pending token).
    if (item->data(ModRole::InstallToken).toUuid().isNull())
        item->setData(ModRole::InstallToken, QUuid::createUuid());
    placeholder_state::setBusyFlags(item);
}

void MainWindow::applyInstalledStateToStrandedPlaceholder(
    ModRow placeholder, const QString &modPath, const QString &profileKey)
{
    // The cross-profile completion case is exactly the "mark installed" role
    // transition - no m_modList iteration / load-order / openmw.cfg sync (those
    // belong to the active profile); the caller persists via saveModListFor.
    // Before markInstalled, whose clearInstallTransients drops the pending id.
    commitInstalledFileId(placeholder);
    placeholder_state::markInstalled(placeholder, modPath);
    // Files landed for a profile that is not on screen, so its deployment is
    // out of date the same way addModFromPath says for the active one.
    m_deployFlow->markDeployStale(modlistPathFor(profileKey));
}






void MainWindow::onExpectedChecksumFetched(const QUuid &row, qint64 fileId,
                                            const QString &fileName, const QString &md5,
                                            qint64 sizeBytes)
{
    ModRow item = replyRow(row, "expected checksum");
    if (!item) return;
    // Only for the file the row is fetching right now. The reply races the
    // download; one that lands after the install, or after the row moved on
    // to another file, would sit on the row and judge the next archive.
    if (!mod_row::isInstalling(item)
        || item->data(ModRole::PendingFileId).toLongLong() != qint64(fileId)) {
        qCInfo(logging::lcInstall)
            << "expected checksum for file" << fileId
            << "arrived for a row no longer installing it; ignored";
        return;
    }
    if (!fileName.isEmpty()) item->setData(ModRole::NexusFileName, fileName);
    if (!md5.isEmpty())      item->setData(ModRole::ExpectedMd5,  md5);
    if (sizeBytes > 0)       item->setData(ModRole::ExpectedSize, sizeBytes);
    item->setData(ModRole::ExpectedFileId, QVariant::fromValue(qint64(fileId)));
}

// Removes not-installed, path-less placeholders whose NexusUrl or CustomName
// matches the given installed item.  Called from addModFromPath and again from
// onTitleFetched to handle the async title-arrives-after-install race.
void MainWindow::purgeDuplicatePlaceholders(ModRow installed)
{
    if (!installed) return;
    const QString installedUrl  = installed->data(ModRole::NexusUrl).toString();
    QString installedName = installed->data(ModRole::CustomName).toString().trimmed().toLower();
    if (installedName.isEmpty())
        installedName = installed->data(ModRole::NexusTitle).toString().trimmed().toLower();
    if (installedUrl.isEmpty() && installedName.isEmpty()) return;

    bool removed = false;
    for (int r = m_modList->count() - 1; r >= 0; --r) {
        ModRow cand = m_modList->item(r);
        if (cand == installed) continue;
        if (!mod_row::isMod(cand)) continue;
        if (mod_row::installStatusOf(cand) != InstallStatus::NotInstalled) continue;
        if (!cand->data(ModRole::ModPath).toString().isEmpty()) continue;
        const bool sameUrl  = !installedUrl.isEmpty()
                              && cand->data(ModRole::NexusUrl).toString() == installedUrl;
        const bool sameName = !installedName.isEmpty()
                              && cand->data(ModRole::CustomName).toString().trimmed().toLower()
                                 == installedName;
        if (sameUrl || sameName) {
            m_modList->removeRow(r);
            removed = true;
        }
    }
    if (removed) saveModList();
}

void MainWindow::onTitleFetched(const QUuid &row, const QString &name)
{
    ModRow item = replyRow(row, "title");
    if (!item) return;
    item->setData(ModRole::NexusTitle, name);
    if (m_titleSetsCustomName.remove(row)
        && item->data(ModRole::CustomName).toString().isEmpty()) {
        item->setData(ModRole::CustomName, name);
        item->setText(name);
        saveModList();
    }
    // Second-pass dedup: if the title arrived after addModFromPath already ran
    // (CustomName was empty at install time), purge any matching placeholder now.
    if (mod_row::isInstalled(item))
        purgeDuplicatePlaceholders(item);
}

bool MainWindow::confirmNotForbidden(const QString &game, int modId)
{
    const ForbiddenMod *f = m_forbidden->find(game, modId);
    if (!f) return true;   // not forbidden - clear to proceed

    // Custom button set (Manage + OK) and clickedButton inspection, so this
    // stays a raw QMessageBox rather than a ui:: helper (see prompts.h scope).
    QMessageBox warn(this);
    warn.setWindowTitle(T("forbidden_warn_title"));
    warn.setIcon(QMessageBox::Critical);
    warn.setText(T("forbidden_warn_body").arg(f->name, f->annotation));
    auto *manageBtn = warn.addButton(T("forbidden_open_manager"), QMessageBox::ActionRole);
    warn.addButton(QMessageBox::Ok);
    warn.setDefaultButton(QMessageBox::Ok);
    warn.exec();
    if (warn.clickedButton() == manageBtn)
        m_forbidden->showManageDialog(this);
    return false;          // forbidden - hard block, no install-anyway escape
}

bool MainWindow::confirmGameForDownload(const QString &game)
{
    if (!m_profiles || m_profiles->isEmpty()) return true;

    // Resolve every configured profile to the Nexus domain it actually buys
    // from, so the comparison survives Skyrim AE (id skyrimanniversaryedition,
    // domain skyrimspecialedition) rather than reading it as a foreign game.
    QStringList domains;
    domains.reserve(m_profiles->size());
    for (const GameProfile &gp : m_profiles->games())
        domains << nexusDomainFor(gp.id);

    // A game with a second Nexus section is still one profile: a Mafia III
    // link from mafia3definitiveedition is compared as mafia3, or it would
    // read as a game nothing here serves.
    const auto verdict =
        game_match::classify(GameAdapterRegistry::primaryNexusDomain(game), domains,
                             m_profiles->currentIndex());
    if (verdict.verdict == game_match::Verdict::Match) return true;

    // Name the incoming game the way the user would recognise it. The domain
    // is a slug; an adapter registered under it knows the real title.
    const GameAdapter *incomingAdapter = GameAdapterRegistry::findByNexusDomain(game);
    QString incoming = game;
    if (incomingAdapter) incoming = incomingAdapter->displayName();
    const QString here = m_profiles->current().displayName;

    // Custom button set and clickedButton inspection - raw QMessageBox, same
    // reasoning as confirmNotForbidden (see prompts.h scope).
    QMessageBox box(this);
    box.setWindowTitle(T("wrong_game_title"));
    box.setIcon(QMessageBox::Warning);

    if (verdict.verdict == game_match::Verdict::Unknown) {
        // Nowhere to send it YET. When this is a game the app can manage,
        // offer to add it and carry the download into it: the dead end here
        // was the whole of what the user saw, and the way forward - the game
        // menu - is somewhere else entirely.
        //
        // Any game an adapter claims. The rule used to be "pinned only",
        // because an unpinned game was absent from the game menu unless
        // "Show all games" was on, and adding one would have left a profile
        // that could not be switched back to. The menu's "More games…"
        // submenu now lists every adapter and a configured profile always
        // shows, so that reason is gone - still one rule, in one place.
        const bool canAdd = incomingAdapter != nullptr;
        box.setText(T("wrong_game_body_unknown").arg(incoming, here));
        if (canAdd) box.setInformativeText(T("wrong_game_add_hint").arg(incoming, here));
        QPushButton *add = nullptr;
        if (canAdd)
            add = box.addButton(T("wrong_game_add").arg(incoming),
                                QMessageBox::AcceptRole);
        // Still reachable, and still not the default: installing a foreign
        // game's files into this list is almost never what was meant, and
        // undoing it means hunting the folder down.
        auto *anyway = box.addButton(T("wrong_game_install_anyway"),
                                     canAdd ? QMessageBox::DestructiveRole
                                            : QMessageBox::AcceptRole);
        auto *cancel = box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(add ? add : cancel);
        box.exec();

        QAbstractButton *clicked = box.clickedButton();
        if (clicked == anyway) return true;
        if (add && clicked == add) {
            // Detection, the profile and the switch all happen in there, and
            // the install continues into the new game. A backed-out detection
            // returns false, which aborts rather than quietly falling back to
            // the list the user was looking at.
            return addAndDetectGame(incomingAdapter->id(), incoming);
        }
        return false;
    }

    // One button per profile that serves this game. Usually exactly one; two
    // when the user keeps both a Skyrim SE and a Skyrim AE profile, which
    // Nexus files under a single domain - only they know which runtime the
    // download is built for, so ask rather than pick.
    box.setText(T("wrong_game_body").arg(incoming, here));
    QList<QPushButton *> switchBtns;
    for (int idx : verdict.candidates) {
        switchBtns << box.addButton(
            T("wrong_game_switch").arg(m_profiles->games()[idx].displayName),
            QMessageBox::AcceptRole);
    }
    auto *anyway = box.addButton(T("wrong_game_install_anyway"),
                                 QMessageBox::DestructiveRole);
    auto *cancel = box.addButton(QMessageBox::Cancel);
    // Elsewhere guarantees at least one candidate, so first() is safe.
    box.setDefaultButton(switchBtns.first());
    box.exec();

    QAbstractButton *clicked = box.clickedButton();
    if (clicked == cancel || clicked == nullptr) return false;
    if (clicked == anyway) return true;

    const int pick = switchBtns.indexOf(static_cast<QPushButton *>(clicked));
    if (pick < 0) return false;
    // switchToGame saves the current list, strands any in-flight installs and
    // rebinds the forbidden list, so everything downstream of here - the
    // forbidden check, the placeholder row, the mods dir - sees the new game.
    switchToGame(verdict.candidates[pick]);
    return true;
}

MainWindow::ReinstallChoice
MainWindow::confirmReinstallIfInstalled(const QString &game, int modId, ModRow except,
                                        bool allowMerge, int *targetRow)
{
    // Every installed row of this mod page, through the typed model. One is
    // the usual case; a page shipping a main file and an optional one (Tamriel
    // Rebuilt and its music) has two, and "the first" was the wrong answer
    // once: the music landed in the main row and the main's folder was purged
    // as the old version. With several, the user says which.
    const int exceptRow = except ? m_modList->row(except) : -1;
    QList<int> rows;
    {
        const QString         gameLc = game.toLower();
        const QList<ModEntry> all    = m_model.all();
        for (int i = 0; i < all.size(); ++i) {
            if (i == exceptRow) continue;
            const ModEntry &e = all.at(i);
            if (!e.isMod() || e.installStatus != 1) continue;
            const auto ref = parseNexusModUrl(e.nexusUrl);
            if (ref && ref->modId == modId && ref->game == gameLc) rows << i;
        }
    }
    if (targetRow) *targetRow = -1;
    if (rows.isEmpty()) return ReinstallChoice::NotInstalled;
    if (targetRow) *targetRow = rows.first();

    if (rows.size() > 1) {
        QDialog dlg(this);
        dlg.setWindowTitle(T("reinstall_warn_title"));
        auto *lay  = new QVBoxLayout(&dlg);
        auto *body = new QLabel(T("reinstall_warn_body_many").arg(rows.size()), &dlg);
        body->setWordWrap(true);
        lay->addWidget(body);
        auto *pick = new QComboBox(&dlg);
        for (int r : rows) pick->addItem(m_model.at(r).effectiveName(), r);
        lay->addWidget(pick);
        auto *btns = new QDialogButtonBox(&dlg);
        auto *replaceBtn =
            btns->addButton(T("reinstall_choice_replace"), QDialogButtonBox::ActionRole);
        auto *mergeBtn = allowMerge ? btns->addButton(T("reinstall_choice_merge"),
                                                      QDialogButtonBox::ActionRole)
                                    : nullptr;
        auto *separateBtn =
            btns->addButton(T("reinstall_choice_separate"), QDialogButtonBox::ActionRole);
        btns->addButton(QDialogButtonBox::Cancel);
        lay->addWidget(btns);
        ReinstallChoice choice = ReinstallChoice::Cancel;
        connect(replaceBtn, &QPushButton::clicked, &dlg, [&] {
            choice = ReinstallChoice::Replace;
            dlg.accept();
        });
        if (mergeBtn)
            connect(mergeBtn, &QPushButton::clicked, &dlg, [&] {
                choice = ReinstallChoice::Merge;
                dlg.accept();
            });
        connect(separateBtn, &QPushButton::clicked, &dlg, [&] {
            choice = ReinstallChoice::Separate;
            dlg.accept();
        });
        connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        separateBtn->setDefault(true);
        if (dlg.exec() != QDialog::Accepted) return ReinstallChoice::Cancel;
        if (targetRow) *targetRow = pick->currentData().toInt();
        return choice;
    }

    const int row = rows.first();
    {
        const QString existingName = m_model.at(row).effectiveName();

        // Four-way disambiguation: a single Nexus mod page can ship multiple
        // distinct optional files (Wretched + Sage's Backgrounds on mod
        // 58704), the same modId also identifies "the new version of <mod>"
        // in Nexus's update flow, and some pages ship optional downloads
        // meant to OVERRIDE the main download's files (OAAB Data optionals).
        //   · Replace  - treat as an update; old folder removed after install.
        //   · Separate - sibling file; install in its own folder.
        //   · Merge    - overlay the new files on top of the existing folder
        //                (last-writer-wins); MO2's "merge".
        // The old OK/Cancel prompt treated every match as Replace, silently
        // overwriting the prior install when the user wanted a sibling. Default
        // focus to Separate - non-destructive and the common case for pages
        // bundling complementary content.
        QMessageBox box(this);
        box.setWindowTitle(T("reinstall_warn_title"));
        box.setIcon(QMessageBox::Question);
        box.setText(T("reinstall_warn_body").arg(existingName));
        auto *replaceBtn  = box.addButton(T("reinstall_choice_replace"),
                                          QMessageBox::AcceptRole);
        QPushButton *mergeBtn = allowMerge
            ? box.addButton(T("reinstall_choice_merge"), QMessageBox::ActionRole)
            : nullptr;
        auto *separateBtn = box.addButton(T("reinstall_choice_separate"),
                                          QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(separateBtn);
        box.exec();
        if (box.clickedButton() == replaceBtn)        return ReinstallChoice::Replace;
        if (mergeBtn && box.clickedButton() == mergeBtn) return ReinstallChoice::Merge;
        if (box.clickedButton() == separateBtn)       return ReinstallChoice::Separate;
        return ReinstallChoice::Cancel;
    }
}

void MainWindow::checkModDependencies(const QString &game, int modId, ModRow item)
{
    // Heuristic: Nexus has no structured "requirements" endpoint in the public
    // v1 API, so we fetch the mod info and scan the description for Nexus mod
    // URLs matching the current game.  Any mod URL that isn't already in the
    // user's list is flagged as a *possible* requirement.  User can still
    // proceed if the hit is a false positive (optional patch, translation,
    // addon mentioned in the description, etc.).
    statusBar()->showMessage(T("status_checking_deps").arg(modId));

    // Build id→url map for installed mods of this game so the controller's
    // scan can bucket present vs. missing without ever touching the
    // QListWidget.
    QMap<int, QString> idToUrl;
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &it = modRows.at(i);
        if (!it.isMod()) continue;
        const QString u = it.nexusUrl;
        if (u.isEmpty()) continue;
        const auto ref = parseNexusModUrl(u);
        if (!ref || ref->game != game) continue;
        idToUrl[ref->modId] = u;
    }
    m_nexusCtl->scanDependencies(mod_row::rowId(item), game, modId, idToUrl);
}

void MainWindow::onDependencyScanFailed(const QUuid &row,
                                        const QString &game, int modId)
{
    ModRow item = replyRow(row, "dependency scan failure");
    if (!item) return;
    // Network or API error - don't block install, just continue.
    fetchModFiles(game, modId, item);
}


// Same-modpage auto-link. A Nexus modpage's MAIN, UPDATE, and PATCH/OPTIONAL
// files all share NexusUrl, so installing them produces multiple rows. Without
// linking them a patch can be enabled with its base disabled, a frequent
// crash. Rule: MAIN or UPDATE adopts siblings as dependents; anything else
// becomes a dependent of the shared URL. DependsOn dedups so reinstalls are
// idempotent.
void MainWindow::autoLinkSameModpage(ModRow item, const QString &categoryHint)
{
    // Snapshot the list, find the new entry's idx, hand off to
    // deps::autoLinkSameModpage for the decision, apply the returned
    // mutations here. Idempotency check stays at the widget boundary.
    QList<deps::ModEntry> snap;
    int newIdx = -1;
    const int itemRow = m_modList->row(item);
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &it = modRows.at(i);
        if (!it.isMod()) continue;

        deps::ModEntry e;
        e.idx       = i;
        e.nexusUrl  = it.nexusUrl;
        e.enabled   = it.checked;
        e.installed = it.isInstalled();
        e.dependsOn = it.dependsOn;
        e.optionalDeps = it.optionalDeps;
        snap.append(e);

        if (i == itemRow) newIdx = i;
    }
    if (newIdx < 0) return;

    deps::ModEntry newMod;
    for (const auto &e : snap) if (e.idx == newIdx) { newMod = e; break; }

    const auto actions = deps::autoLinkSameModpage(newMod, snap, categoryHint);

    for (const auto &a : actions) {
        ModRow target = m_modList->item(a.targetIdx);
        if (!target) continue;
        QStringList curr = target->data(ModRole::DependsOn).toStringList();
        if (curr.contains(a.urlToAppend)) continue; // idempotent
        curr << a.urlToAppend;
        target->setData(ModRole::DependsOn, curr);
    }
}

void MainWindow::fetchModFiles(const QString &game, int modId, ModRow item,
                                bool autoPickMain)
{
    statusBar()->showMessage(T("status_fetching_files").arg(modId));
    const QUuid row = mod_row::rowId(item);
    if (autoPickMain)
        m_autoPickMainItems.insert(row);
    m_nexusCtl->fetchFileList(row, game, modId);
}

// When the allowance frees up, in words, or a vague stand-in when Nexus did
// not say. Used by the messages that have to tell someone when to come back.
QString MainWindow::rateLimitWhen() const
{
    if (!m_nexus) return T("nexus_rate_limit_unknown");
    const NexusRateLimit rl = m_nexus->rateLimit();
    if (rl.retryAfterSecs > 0)
        return T("nexus_rate_limit_in_minutes")
                   .arg(qMax(1, (rl.retryAfterSecs + 59) / 60));
    const QDateTime at = rl.resetsAt();
    if (!at.isValid()) return T("nexus_rate_limit_unknown");
    return T("nexus_rate_limit_at").arg(at.toLocalTime().toString(QStringLiteral("HH:mm")));
}

void MainWindow::onFileListFetchFailed(const QUuid &row, const QString &reason, int httpStatus)
{
    ModRow item = replyRow(row, "file list failure");
    if (!item) return;
    const bool batched = m_autoPickMainItems.remove(row);
    const QString msg =
          (httpStatus == 401) ? T("nexus_api_error_link_401")
        : (httpStatus == 403) ? T("nexus_api_error_link_403")
        // 429 used to fall through to the generic message, which ends "Make
        // sure your API key is correct." The key is fine; too many requests
        // went out. Telling someone to re-paste a working key while the real
        // answer is "wait twenty minutes" is the worst kind of wrong.
        : (httpStatus == 429) ? T("nexus_api_error_link_429").arg(rateLimitWhen())
        :                        T("nexus_api_error_link").arg(reason);
    qCInfo(logging::lcNexus).noquote() << "file list failed for" << item->text()
                                       << "HTTP" << httpStatus << reason;
    // Nothing was downloaded: an update is still the mod it was, not
    // "Installing" for the rest of the session. In a batch only the first
    // failure explains itself in a box - the replies come back together, and
    // one box per mod stacked them - and the note names the rest.
    if (batched) {
        const bool first = m_updateNote.failed.isEmpty();
        abandonBatchedUpdate(item, UpdateOutcome::Failed);
        if (!first) return;
    } else {
        restoreAbandonedRow(item);
    }
    ui::warn(this, T("nexus_api_error_title"), msg);
    statusBar()->showMessage(T("status_download_failed"), 4000);
}



void MainWindow::runGroundcoverHelper(ModRow item, const QString &modRoot)
{
    // If the mod looks like a groundcover/grass mod, ask the user every install
    // whether Nerevarine should manage it as groundcover.  The answer sets OR
    // clears the approval for both the mod path and the Nexus URL, so changing
    // one's mind on a later reinstall downgrades it to regular content=.
    if (m_profiles->isEmpty() || currentProfile().id != "morrowind") return;

    QString displayName = item->data(ModRole::CustomName).toString();
    if (displayName.isEmpty()) displayName = item->text();
    if (!post_install::looksLikeGroundcover(modRoot, displayName)) return;

    const QString nexusUrl = item->data(ModRole::NexusUrl).toString();

    QMessageBox box(this);
    box.setWindowTitle(T("groundcover_assist_title"));
    box.setText(T("groundcover_assist_body").arg(displayName));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    box.setDefaultButton(QMessageBox::Yes);
    // Paint a grass emoji as the dialog icon.
    {
        const int sz = box.style()->pixelMetric(QStyle::PM_MessageBoxIconSize, nullptr, &box);
        QPixmap pm(sz, sz);
        pm.fill(Qt::transparent);
        QFont ef;
        ef.setPixelSize(sz * 3 / 4);
        QPainter p(&pm);
        p.setFont(ef);
        p.drawText(pm.rect(), Qt::AlignCenter, QStringLiteral("☘"));
        p.end();
        box.setIconPixmap(pm);
    }
    const bool userYes = (box.exec() == QMessageBox::Yes);

    // Re-apply the latest answer unconditionally.  The mod path changes on
    // every reinstall (timestamp suffix), so even a repeat "yes" may add a
    // fresh path entry; a persisted save + saveModList() keep openmw.cfg in
    // sync either way.
    if (userYes) {
        m_groundcoverApproved.insert(modRoot);
        if (!nexusUrl.isEmpty())
            m_groundcoverApproved.insert(nexusUrl);
    } else {
        m_groundcoverApproved.remove(modRoot);
        if (!nexusUrl.isEmpty())
            m_groundcoverApproved.remove(nexusUrl);
        // Removing an approval is not a "no" - it is the same state as never
        // having been asked, and the config writer guesses from the file name
        // again on the very next save. Record the plugins instead, so the
        // answer actually holds.
        static const QStringList kGcContentExts{".esp", ".esm", ".omwaddon"};
        for (const auto &p : m_scans->cachedDataFolders(modRoot, kGcContentExts))
            for (const QString &cf : p.second) m_contentPlugins.insert(cf);
        Settings::setContentPlugins(
            QStringList(m_contentPlugins.begin(), m_contentPlugins.end()));
    }
    Settings::setGroundcoverApproved(
        QStringList(m_groundcoverApproved.begin(), m_groundcoverApproved.end()));
    saveModList();   // re-sync cfg with updated groundcover= lines
}

void MainWindow::runSplashScreenHelper(const QString &modRoot)
{
    // If the newly added mod ships a Splash/ directory (splash replacer), offer
    // to delete the default Morrowind splash screens so only the mod's show.
    if (m_profiles->isEmpty() || currentProfile().id != "morrowind") return;

    const QString splashDir = post_install::findSplashDir(modRoot);
    if (splashDir.isEmpty()) return;

    // Find the base game's Splash/ directory from external data= in openmw.cfg.
    QString baseGameSplash;
    {
        QFile cfg(openmw_paths::configFile(QStringLiteral("openmw.cfg")));
        if (cfg.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QStringList externals =
                openmw::externalDataPaths(QString::fromUtf8(cfg.readAll()));
            static const QStringList globs = {"*.tga", "*.bmp", "*.png", "*.jpg"};
            for (const QString &ext : externals) {
                QDir d(ext);
                for (const QString &sub : d.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                    if (sub.compare("splash", Qt::CaseInsensitive) != 0) continue;
                    QDir sd(d.filePath(sub));
                    if (!sd.entryList(globs, QDir::Files).isEmpty()) {
                        baseGameSplash = sd.absolutePath();
                        break;
                    }
                }
                if (!baseGameSplash.isEmpty()) break;
            }
        }
    }
    if (baseGameSplash.isEmpty()) return;

    QDir sd(baseGameSplash);
    const QStringList defaultSplash =
        sd.entryList({"*.tga", "*.bmp", "*.png", "*.jpg"}, QDir::Files);
    if (defaultSplash.isEmpty()) return;

    const int ret = QMessageBox::question(this,
        T("splash_delete_title"),
        T("splash_delete_body").arg(defaultSplash.size()).arg(baseGameSplash),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::Yes);
    if (ret != QMessageBox::Yes) return;

    int removed = 0;
    for (const QString &f : defaultSplash)
        if (QFile::remove(sd.filePath(f))) ++removed;
    statusBar()->showMessage(T("splash_deleted_status").arg(removed), 5000);
}

void MainWindow::offerBundledPatchReenable(ModRow item)
{
    // Offer to re-enable patches for this mod that are bundled in OTHER mods as
    // "<N> ... for <ThisMod>" subfolders.  syncOpenMWConfig auto-skips those
    // while their target is absent; when the target finally installs the user
    // may want the patch back - but may also prefer it stay off.  Ask once; the
    // declined set persists the "no" answer across sessions.
    const QString newModName = item->text().trimmed();
    if (newModName.isEmpty()) return;
    const QString newNormalized = post_install::normalizeModName(newModName);
    if (newNormalized.length() < 4) return;

    // Each hit = "<hostModDisplayName>\t<hostModPath>\t<subfolderName>"
    QStringList hits;
    const int itemRow = m_modList->row(item);
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &other = modRows.at(i);
        if (i == itemRow) continue;
        if (!other.isMod()) continue;
        if (!other.isInstalled()) continue;
        const QString hostPath = other.modPath;
        if (hostPath.isEmpty()) continue;
        QDir host(hostPath);
        const QStringList subs = host.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &sub : subs) {
            if (post_install::bundledPatchMatchesMod(sub, newNormalized))
                hits << other.displayName + '\t' + hostPath + '\t' + sub;
        }
    }
    if (hits.isEmpty()) return;

    QStringList bulletList;
    bulletList.reserve(hits.size());
    for (const QString &h : hits) {
        const QStringList parts = h.split('\t');
        bulletList << "  • " + parts.value(0) + " → " + parts.value(2);
    }
    QMessageBox box(this);
    box.setWindowTitle(T("patch_prompt_title"));
    box.setIcon(QMessageBox::Question);
    box.setText(T("patch_prompt_body").arg(newModName).arg(hits.size()));
    box.setInformativeText(bulletList.join('\n'));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    box.setDefaultButton(QMessageBox::Yes);
    const int ret = box.exec();

    bool changed = false;
    for (const QString &h : hits) {
        const QStringList parts = h.split('\t');
        if (parts.size() != 3) continue;
        const QString key = parts.value(1) + '\t' + parts.value(2);
        if (ret == QMessageBox::Yes) {
            if (m_declinedPatches.remove(key)) changed = true;
        } else {
            if (!m_declinedPatches.contains(key)) {
                m_declinedPatches.insert(key);
                changed = true;
            }
        }
    }
    if (changed) {
        Settings::setDeclinedPatches(
            QStringList(m_declinedPatches.begin(), m_declinedPatches.end()));
        syncOpenMWConfig();
    }
}

// Existing slots



void MainWindow::onAddMod()
{
    QString path = QFileDialog::getExistingDirectory(
        this, T("add_mod_dialog_title"));
    if (path.isEmpty()) return;

    m_undoStack->pushUndo();
    QFileInfo fi(path);
    ModEntry e = ModEntry::named(fi.fileName());
    e.modPath       = path;
    e.installStatus = int(InstallStatus::Installed);   // user browsed to it - it exists
    e.dateAdded     = QDateTime::currentDateTime();
    e.checked       = true;
    e.toolTip       = path;

    int row = m_modList->currentRow();
    const ModRow item = m_modList->insertItem(row < 0 ? m_modList->count() : row + 1, e);
    m_modList->setCurrentItem(item);
    statusBar()->showMessage(T("status_mod_added").arg(fi.fileName()), 2000);
    saveModList();
}

bool MainWindow::addCreationRow(const QString &url)
{
    const auto ref = creations::parseCreationUrl(url);
    if (!ref) {
        statusBar()->showMessage(T("creations_not_a_url"), 5000);
        return false;
    }
    const QString here = m_profiles->isEmpty() ? QString() : currentProfile().id;
    const QStringList forSlug = creations::profileIdsForSlug(ref->gameSlug);
    if (!forSlug.contains(here)) {
        QString theirs = ref->gameSlug;
        if (!forSlug.isEmpty())
            if (const GameAdapter *a = GameAdapterRegistry::find(forSlug.first()))
                theirs = a->displayName();
        const QString ours = m_profiles->isEmpty() ? QString() : currentProfile().displayName;
        ui::warn(this, T("creations_add_title"), T("creations_wrong_game").arg(theirs, ours));
        return false;
    }
    // Already listed: the same id, whatever the slug or language segment.
    for (int i = 0; i < m_model.count(); ++i) {
        const ModEntry &e = m_model.at(i);
        if (!e.isMod()) continue;
        const auto have = creations::parseCreationUrl(e.nexusUrl);
        if (!have || have->id != ref->id) continue;
        const ModRow row = m_modList->item(i);
        m_modList->setCurrentItem(row);
        m_modList->scrollToItem(row);
        statusBar()->showMessage(T("creations_row_exists").arg(e.displayName), 4000);
        return true;
    }

    m_undoStack->pushUndo();
    const ModEntry e = creations::waitingRow(*ref, T("creations_row_tooltip"));
    const int cur = m_modList->currentRow();
    const ModRow item = m_modList->insertItem(cur < 0 ? m_modList->count() : cur + 1, e);
    m_modList->setCurrentItem(item);
    // Pasted again after its row was removed: wanted after all.
    QStringList ignored = Settings::ignoredCreationIds(here);
    if (ignored.removeAll(ref->id) > 0) Settings::setIgnoredCreationIds(here, ignored);
    saveModList();
    statusBar()->showMessage(T("creations_row_added").arg(e.displayName), 6000);
    // The game may have downloaded it already.
    m_deployFlow->scheduleCreationsCheck();
    return true;
}

void MainWindow::onAddFromBethesdaNet()
{
    QString seed;
    if (const QClipboard *cb = QApplication::clipboard())
        if (creations::parseCreationUrl(cb->text())) seed = cb->text().trimmed();
    bool ok = false;
    const QString url = QInputDialog::getText(this, T("creations_add_title"),
                                              T("creations_add_prompt"), QLineEdit::Normal,
                                              seed, &ok);
    if (!ok || url.trimmed().isEmpty()) return;
    if (!creations::parseCreationUrl(url)) {
        ui::warn(this, T("creations_add_title"), T("creations_not_a_url"));
        return;
    }
    addCreationRow(url);
}

void MainWindow::onInstallArchive()
{
    // The menu / toolbar way to what dropping an archive on the window does.
    // Start in Downloads, where a browser put the file; fall back to home.
    QString startDir =
        QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (startDir.isEmpty() || !QDir(startDir).exists())
        startDir = QDir::homePath();
    const QStringList paths = QFileDialog::getOpenFileNames(
        this, T("install_archive_dialog_title"), startDir,
        T("install_archive_filter"));
    for (const QString &p : paths) installLocalArchive(p);
}


void MainWindow::onMoveUp()
{
    int row = m_modList->currentRow();
    if (row <= 0) return;
    if (m_model.at(row).isSeparator() && m_model.at(row).collapsed) {
        int prevSep = -1;
        for (int i = row - 1; i >= 0; --i)
            if (m_model.at(i).isSeparator()) { prevSep = i; break; }
        if (prevSep < 0) return;
        const QList<ModRow> moved =
            m_modList->moveCollapsedSections({row}, prevSep, /*belowTarget=*/false);
        if (!moved.isEmpty()) m_modList->setCurrentItem(moved.first());
        return;
    }
    dropViewSortKeepingOrder();   // a manual move commits the current display as saved order
    m_undoStack->pushUndo();
    revealMovedRows(m_modList->moveRowsTo({row}, row - 1));
    m_modList->setCurrentRow(row - 1);
    scheduleSaveModList();   // debounced - hold Alt+↑ rapid-fires moves
}

void MainWindow::onMoveDown()
{
    int row = m_modList->currentRow();
    if (row < 0 || row >= m_modList->count() - 1) return;
    if (m_model.at(row).isSeparator() && m_model.at(row).collapsed) {
        int nextSep = row + 1;
        while (nextSep < m_model.count() && !m_model.at(nextSep).isSeparator()) ++nextSep;
        if (nextSep >= m_model.count()) return;
        const QList<ModRow> moved =
            m_modList->moveCollapsedSections({row}, nextSep, /*belowTarget=*/true);
        if (!moved.isEmpty()) m_modList->setCurrentItem(moved.first());
        return;
    }
    dropViewSortKeepingOrder();   // a manual move commits the current display as saved order
    m_undoStack->pushUndo();
    revealMovedRows(m_modList->moveRowsTo({row}, row + 1));
    m_modList->setCurrentRow(row + 1);
    scheduleSaveModList();   // debounced - hold Alt+↓ rapid-fires moves
}

// Collect installed rows that have a Nexus page. Widget-side work: pulling
// ModRole fields + parsing the stored Nexus page URL lives here so the
// controller never has to know about QListWidget or ModRole.
//
// `only` empty means every mod; otherwise just the rows whose display name is
// in it - the labels the deploy manifest records, which is how the launch
// dialog names the mods it lists.
// File-local rather than a member: NexusController is only forward-declared
// in mainwindow.h, and pulling its header into that one for a return type is
// a poor trade.
// The tooltip sentence for a superseded file. file_status decides; the words
// live in english.ini like every other message.
static QString supersededText(const file_status::Verdict &v)
{
    const auto stateWord = [](const QString &category) {
        if (category == QLatin1String("OLD_VERSION")) return T("file_state_old_version");
        if (category == QLatin1String("ARCHIVED"))    return T("file_state_archived");
        if (category == QLatin1String("REMOVED"))     return T("file_state_removed");
        return T("file_state_unlisted");
    };
    const auto label = [](const QString &name, const QString &version) {
        return (name + QLatin1Char(' ') + version).trimmed();
    };
    QStringList offered;
    for (const file_status::PageFile &f : v.current) offered << label(f.name, f.version);
    const QString now = offered.isEmpty() ? T("file_superseded_nothing")
                                          : offered.join(QStringLiteral(", "));
    if (v.installedCategory == QLatin1String("UNLISTED"))
        return T("file_superseded_unlisted").arg(now);
    const QString mine = label(v.installedName, v.installedVersion);
    if (v.replacement.fileId > 0)
        return T("file_superseded_replaced").arg(
            mine, stateWord(v.installedCategory),
            label(v.replacement.name, v.replacement.version));
    return T("file_superseded_moved").arg(mine, stateWord(v.installedCategory), now);
}

// `skipped` counts the rows whose last answer still stands, so the caller can
// say so rather than looking like it did nothing. `force` is the escape hatch
// for a user who has been told on Discord that a mod updated ten minutes ago.
static QList<NexusController::CheckTarget>
collectUpdateTargets(ModListView *modList, const QStringList &only,
                     bool force = false, int *skipped = nullptr)
{
    QList<NexusController::CheckTarget> toCheck;
    const QDateTime now = QDateTime::currentDateTime();
    for (int i = 0; i < modList->count(); ++i) {
        ModRow item = modList->item(i);
        if (!mod_row::isMod(item)) continue;
        if (!mod_row::isInstalled(item)) continue;
        if (!only.isEmpty()) {
            QString label = item->data(ModRole::CustomName).toString();
            if (label.isEmpty()) label = item->text();
            if (!only.contains(label)) continue;
        }
        const QString nexusUrl = item->data(ModRole::NexusUrl).toString();
        if (nexusUrl.isEmpty()) continue;

        // path: /{game}/mods/{modId}
        const auto ref = parseNexusModUrl(nexusUrl);
        if (!ref) continue;

        // Asked recently enough that asking again would buy nothing. The row
        // keeps every mark the last check gave it, including its arrow, so a
        // mod already known to have an update stays known - only "nothing
        // found" goes stale. This is what makes a second click cost nothing.
        if (!force
            && update_budget::stillFresh(item.entry().lastCheckedAt, now)) {
            if (skipped) ++*skipped;
            continue;
        }

        // Clear a stale flag from a previous check - only where there is one.
        // Writing false onto every row created the role on the ~400 that never
        // had it, and each write is an itemChanged: a count refresh, a section
        // recount and a rescheduled conflict scan per row, all at once on the
        // UI thread. That burst is what kept restarting the conflict scan
        // while the UI thread was busy, the conditions for its worst crash.
        // So, too, all of a row's marks go in one write.
        if (const ModEntry &cur = item.entry();
            cur.updateAvailable || cur.updateFoundThisSession
            || cur.updateDeferred || !cur.fileSuperseded.isEmpty()) {
            ModEntry e = cur;
            e.updateAvailable        = false;
            e.updateFoundThisSession = false;
            e.updateDeferred         = false;
            e.fileSuperseded.clear();
            item.model()->update(item.row(), std::move(e));
        }
        toCheck.append({mod_row::rowId(item), ref->game, ref->modId,
                        item->data(ModRole::NexusFileId).toLongLong(),
                        item.entry().lastCheckedAt});
    }
    return toCheck;
}

// What a mod page's last update is measured against: the install, or the
// later moment an update without a picker found the installed file still the
// newest on that page.
static QDateTime updateBaseline(const ModRow &item)
{
    if (!item) return {};
    const ModEntry &e = item.entry();
    if (e.confirmedCurrentAt.isValid()
        && (!e.dateAdded.isValid() || e.confirmedCurrentAt > e.dateAdded))
        return e.confirmedCurrentAt;
    return e.dateAdded;
}

// What a check has to say, said in both places. The status bar is where it
// used to go alone, and a line at the bottom of a 400-row window is easy to
// miss - which is exactly how a user came to click Update All three times.
// The blue banner at the top is the one they already read for "all mods are
// up to date", so everything else a check says belongs there too.
void MainWindow::sayAboutChecking(const QString &msg, int statusMs)
{
    statusBar()->showMessage(msg, statusMs);
    if (m_notify) m_notify->show(msg, kCheckBannerColour);
}

void MainWindow::onCheckUpdates()
{
    // One at a time. A check is one request per installed mod, and while it
    // was running this button still read "Check Updates", so a second click
    // started a second full scan over the same 409 mods. Three of those in
    // ninety seconds is what got a user rate-limited by Nexus.
    if (m_checksRunning > 0) {
        sayAboutChecking(T("check_updates_already_running").arg(m_checkTotal));
        return;
    }
    if (m_apiKey.isEmpty()) {
        ui::info(this, T("nxm_api_key_required_title"), T("nxm_api_key_required_body"));
        onSetApiKey();
        if (m_apiKey.isEmpty()) return;
    }

    int skipped = 0;
    const auto toCheck = collectUpdateTargets(m_modList, {}, m_forceNextCheck, &skipped);
    m_forceNextCheck = false;
    if (toCheck.isEmpty()) {
        sayAboutChecking(skipped > 0 ? T("check_updates_all_fresh").arg(skipped)
                                     : T("check_updates_no_mods"), 6000);
        return;
    }

    sayAboutChecking(
        skipped > 0 ? T("check_updates_checking_some").arg(toCheck.size()).arg(skipped)
                    : T("check_updates_checking").arg(toCheck.size()), 0);
    ++m_checksRunning;
    m_checkTotal = toCheck.size();
    m_checkDone  = 0;
    scheduleCheckButtonRefresh();
    m_nexusCtl->checkForUpdates(toCheck, [this](const QUuid &row) {
        return updateBaseline(rowById(row));
    });
}

int MainWindow::checkUpdatesForMods(const QStringList &labels)
{
    if (labels.isEmpty()) return 0;
    // Same reason as onCheckUpdates: never two scans at once.
    if (m_checksRunning > 0) {
        sayAboutChecking(T("check_updates_already_running").arg(m_checkTotal));
        return 0;
    }
    if (m_apiKey.isEmpty()) {
        ui::info(this, T("nxm_api_key_required_title"), T("nxm_api_key_required_body"));
        onSetApiKey();
        if (m_apiKey.isEmpty()) return 0;
    }

    // The caller named these mods and is waiting on an answer about them, so
    // a six-hour-old one will not do.
    const auto toCheck = collectUpdateTargets(m_modList, labels, /*force=*/true);
    if (toCheck.isEmpty()) {
        sayAboutChecking(T("check_updates_no_mods"), 6000);
        return 0;
    }

    // The count is what was checked, not what was asked for. A mod whose
    // label no longer matches a row, or that has no Nexus page, is not
    // something to claim was looked at.
    sayAboutChecking(T("check_updates_checking").arg(toCheck.size()), 0);
    m_reviewAfterCheck = true;
    ++m_checksRunning;
    m_checkTotal = toCheck.size();
    m_checkDone  = 0;
    scheduleCheckButtonRefresh();
    m_nexusCtl->checkForUpdates(toCheck, [this](const QUuid &row) {
        return updateBaseline(rowById(row));
    });
    return toCheck.size();
}

void MainWindow::onCheckUpdatesFinished(int foundCount, int supersededCount)
{
    // The marks are final now; the button may offer Update All.
    if (m_checksRunning > 0) --m_checksRunning;
    scheduleCheckButtonRefresh();

    // Final sweep once the batch of per-mod checks has drained: covers the
    // edge case where onCheckUpdates cleared every stale UpdateAvailable flag
    // and the new batch found nothing, so no updateFoundForItem fired to
    // retrigger the recompute.  Without this, a separator that was grey
    // before the check stays grey even after all pending updates are gone.
    updateSectionCounts();

    if (foundCount == 0 && supersededCount == 0) {
        sayAboutChecking(T("check_updates_none"), 4000);
        subprocess::startDetached("notify-send",
            {"-i", "dialog-information",
             "-t", "6000",
             T("window_title"),
             T("check_updates_none")});
    } else {
        QStringList parts;
        if (foundCount > 0)      parts << T("check_updates_found").arg(foundCount);
        if (supersededCount > 0) parts << T("check_updates_superseded").arg(supersededCount);
        const QString msg = parts.join(QLatin1Char(' '));
        // Up top as well: the result of a check is the thing the user asked
        // for, and it used to live only in the status bar.
        sayAboutChecking(msg, 5000);
        subprocess::startDetached("notify-send",
            {"-i", "software-update-available",
             "-t", "6000",
             T("window_title"),
             msg});
    }

    // Asked from the launch dialog: the user wanted to know whether there are
    // newer builds, and the useful answer is the list they can install from.
    const bool review = m_reviewAfterCheck;
    m_reviewAfterCheck = false;
    if (review && foundCount > 0) onReviewUpdates();
}

// A row as the update paths take it, or nothing for a URL that is no Nexus
// mod page.
static std::optional<ReviewUpdates::Candidate> updateCandidate(const ModRow &it)
{
    const QString url = it->data(ModRole::NexusUrl).toString();
    const auto ref = parseNexusModUrl(url);
    if (!ref) return std::nullopt;
    QString name = it->data(ModRole::CustomName).toString();
    if (name.isEmpty()) name = it->text();
    return ReviewUpdates::Candidate{mod_row::rowId(it), name, ref->game, ref->modId, url};
}

// Batch-update review screen
//
// Collects every mod the last onCheckUpdates pass flagged with
// UpdateAvailable=true, shows them in a checklist, updates a subset or "Update
// All". Selected rows take the same path as the green-triangle arrow:
// prepare-for-install + fetchModFiles, with autoPickMain so the per-mod file
// picker is skipped (15 back-to-back modal pickers is worse than one note
// naming the mods updatePick could not answer for).
//
// Single-slot queue (kMaxConcurrentDownloads=1) serialises the network I/O, so
// just loop and kick each off - they queue and drain one at a time.
void MainWindow::onReviewUpdates()
{
    if (m_apiKey.isEmpty()) {
        ui::info(this, T("nxm_api_key_required_title"), T("nxm_api_key_required_body"));
        onSetApiKey();
        if (m_apiKey.isEmpty()) return;
    }

    // Snapshot the current UpdateAvailable rows.
    QList<ReviewUpdates::Candidate> candidates;
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow it = m_modList->item(i);
        if (!mod_row::isMod(it)) continue;
        if (!it->data(ModRole::UpdateAvailable).toBool())            continue;
        // Already on its way: queueing it again corrupts the download queue,
        // which keeps one entry per row.
        if (mod_row::isInstalling(it))                               continue;
        if (auto c = updateCandidate(it)) candidates.append(*c);
    }

    if (candidates.isEmpty()) {
        ui::info(this, T("review_updates_title"), T("review_updates_nothing"));
        return;
    }

    const auto picked = ReviewUpdates::showDialog(this, candidates);
    if (picked.isEmpty()) return;
    startUpdates(picked);
}

void MainWindow::onCheckUpdatesButton()
{
    // Reading "Checking…": it is busy, and clicking it is not a request to
    // start another one. onCheckUpdates refuses as well, for the menu item.
    if (m_checksRunning > 0) {
        statusBar()->showMessage(T("check_updates_already_running")
                                     .arg(m_checkTotal), 4000);
        return;
    }
    if (!m_updateAllMode) {
        onCheckUpdates();
        return;
    }
    // A short list is checked in one round trip, so the second click of a
    // double-click on Check Updates can land on Update All. Not a request
    // to update anything.
    if (QDateTime::currentMSecsSinceEpoch() - m_updateAllSinceMs
            < QApplication::doubleClickInterval())
        return;
    onUpdateAll();
}

void MainWindow::onUpdateAll()
{
    if (m_apiKey.isEmpty()) {
        ui::info(this, T("nxm_api_key_required_title"), T("nxm_api_key_required_body"));
        onSetApiKey();
        if (m_apiKey.isEmpty()) return;
    }
    QList<ReviewUpdates::Candidate> candidates;
    for (int i : m_model.pendingUpdateRows())
        if (auto c = updateCandidate(m_modList->item(i))) candidates.append(*c);
    startUpdates(candidates);
    // Started rows no longer count; the button reads Check Updates again.
    scheduleCheckButtonRefresh();
}

int MainWindow::startUpdates(const QList<ReviewUpdates::Candidate> &picked)
{
    // Single-slot download queue (kMaxConcurrentDownloads=1) serialises the
    // actual network I/O, so we just loop and kick each one off.
    int started = 0;
    for (const auto &c : picked) {
        // Re-validate: the row may be gone, or already updating, since the
        // list was made (a dialog was open, or a reply landed in between).
        ModRow item = rowById(c.row);
        if (!item || mod_row::isInstalling(item)) continue;
        prepareItemForInstall(item);
        fetchModFiles(c.game, c.modId, item, /*autoPickMain=*/true);
        ++started;
    }
    // After the loop: each fetch writes its own "fetching files" line.
    if (started > 0)
        statusBar()->showMessage(T("review_updates_kicking_off").arg(started));
    return started;
}

const NexusClient::FileEntry *MainWindow::updatePick(
    ModRow item, const QString &game, int modId,
    const QList<NexusClient::FileEntry> &allFiles,
    const NexusClient::FileEntry &fallback, bool fallbackDecided)
{
    QList<file_status::PageFile> page;
    page.reserve(allFiles.size());
    for (const NexusClient::FileEntry &f : allFiles) {
        file_status::PageFile p{f.fileId, f.name, f.version, f.category, {}};
        for (int id : f.replaces) p.replaces.append(id);
        page.append(std::move(p));
    }

    // The rows this one shares a page with are in its own list: the live
    // one, or the parked rows of a profile switched away from mid-batch.
    ModlistModel *rows = item.model();
    const int self = item.row();
    const bool safe = fallbackDecided && !rows->hasOtherRowOfPage(game, modId, self);
    const auto target = file_status::updateTarget(
        page, item->data(ModRole::NexusFileId).toLongLong(), fallback.fileId, safe);

    using K = file_status::UpdateTarget::Kind;
    if (target.kind == K::AlreadyNewest) {
        abandonBatchedUpdate(item, UpdateOutcome::AlreadyNewest);
        return nullptr;
    }
    if (target.kind != K::Install) {
        // Nothing here can choose: the row has no recorded file and the page
        // offers several without recommending one. That used to end the
        // update silently, which left the toolbar inviting a rescan. Ask.
        queuePickForBatch(item, game, modId, allFiles);
        return nullptr;
    }
    const auto hit = std::find_if(allFiles.cbegin(), allFiles.cend(),
        [&](const NexusClient::FileEntry &f) { return f.fileId == target.fileId; });
    if (hit == allFiles.cend()) {
        abandonBatchedUpdate(item, UpdateOutcome::NeedsPick);
        return nullptr;
    }
    // One file in two rows of a page is the second install removing the
    // first as a stale copy of itself, folder and all.
    if (rows->findRowWithFile(game, modId, hit->fileId, self) >= 0) {
        abandonBatchedUpdate(item, UpdateOutcome::Duplicate);
        return nullptr;
    }
    noteUpdateOutcome(item, UpdateOutcome::Started);
    return &*hit;
}

void MainWindow::queuePickForBatch(ModRow item, const QString &game, int modId,
                                   const QList<NexusClient::FileEntry> &files)
{
    if (!item) return;
    const QUuid row = mod_row::rowId(item);
    // Out of Installing first: the row may sit here for as long as the user
    // takes over the pickers ahead of it, and an Installing row is dead to
    // the interface. prepareItemForInstall runs again if a file is chosen.
    restoreAbandonedRow(item);
    m_pickQueue.append({row, game, modId, files});
    // Not from in here. We are inside a reply handler, and the dialog would
    // run a nested event loop that delivers the rest of the batch.
    if (!m_pickDraining)
        QTimer::singleShot(0, this, &MainWindow::drainPickQueue);
}

void MainWindow::drainPickQueue()
{
    if (m_pickDraining) return;      // one nested event loop at a time
    m_pickDraining = true;
    m_pickSkipRest = false;
    m_pickServed   = 0;
    m_pickTotal    = int(m_pickQueue.size());
    while (!m_pickQueue.isEmpty() && !m_pickSkipRest) {
        const PendingPick p = m_pickQueue.takeFirst();
        ModRow item = replyRow(p.row, "deferred file picker");
        if (!item) continue;                       // row gone while queued
        if (!mod_row::isInstalled(item)) continue; // resolved some other way
        ++m_pickServed;
        // Rows queued while a picker was open belong to this drain too.
        m_pickTotal = qMax(m_pickTotal, m_pickServed + int(m_pickQueue.size()));
        // Straight back into the ordinary picker, with the files the reply
        // already brought. autoPickMain stays off, so this is the same path
        // the green arrow on a row takes.
        onFileListFetched(p.row, p.game, p.modId, p.files);
    }
    // Anything the user waved past keeps its arrow and stops being counted.
    for (const PendingPick &rest : std::as_const(m_pickQueue))
        if (ModRow item = replyRow(rest.row, "file picker skipped"))
            noteUpdateOutcome(item, UpdateOutcome::NeedsPick),
            item->setData(ModRole::UpdateDeferred, true);
    m_pickQueue.clear();
    m_pickDraining = false;
    m_pickTotal = m_pickServed = 0;
}

void MainWindow::abandonBatchedUpdate(ModRow item, UpdateOutcome why)
{
    restoreAbandonedRow(item);
    // Turned down, for whatever reason. Every outcome that reaches here is one
    // that repeating verbatim cannot change, so the row keeps its arrow and
    // stops being counted. AlreadyNewest drops the arrow below and does not
    // need it.
    if (item && why != UpdateOutcome::AlreadyNewest
        && !item->data(ModRole::UpdateDeferred).toBool())
        item->setData(ModRole::UpdateDeferred, true);
    if (why == UpdateOutcome::AlreadyNewest && item) {
        // The check flagged it only because the page changed. Drop the arrow,
        // and keep the moment, so the next check measures the page from here
        // rather than from the install and raises the same mark again.
        ModEntry e = item.entry();
        e.updateAvailable    = false;
        e.confirmedCurrentAt = QDateTime::currentDateTime();
        item.model()->update(item.row(), std::move(e));
        scheduleSaveModList();
    }
    noteUpdateOutcome(item, why);
}

void MainWindow::restoreAbandonedRow(ModRow item)
{
    if (!item || !mod_row::isInstalling(item)) return;
    if (placeholder_state::restoreInstalled(item)) scheduleSaveModList();
}

void MainWindow::noteUpdateOutcome(ModRow item, UpdateOutcome what)
{
    // A row a profile switch parked belongs to a list no longer on screen.
    if (!item || item.model() != &m_model) return;
    QString name = item->data(ModRole::CustomName).toString();
    if (name.isEmpty()) name = item->text();
    switch (what) {
    case UpdateOutcome::Started:       ++m_updateNote.started;          break;
    case UpdateOutcome::AlreadyNewest: m_updateNote.newest    << name;  break;
    case UpdateOutcome::NeedsPick:     m_updateNote.pick      << name;  break;
    case UpdateOutcome::Duplicate:     m_updateNote.duplicate << name;  break;
    case UpdateOutcome::Failed:        m_updateNote.failed    << name;  break;
    }
    m_updateNoteTimer->start();
}

void MainWindow::flushUpdateNote()
{
    // A picker the user has not answered yet is not an outcome. One note per
    // batch is the whole point of the delay, and a modal dialog keeps timers
    // running - so without this a picker left open for a few seconds flushes
    // half a tally, and the rest arrives as a second banner afterwards.
    if (m_pickDraining) {
        if (m_updateNoteTimer) m_updateNoteTimer->start();
        return;
    }
    const UpdateNote n = std::exchange(m_updateNote, UpdateNote{});
    if (n.isEmpty()) return;

    // A banner is one or two lines: name a few, count the rest.
    auto names = [](const QStringList &l) {
        constexpr int kShown = 3;
        QString s = l.mid(0, kShown).join(QStringLiteral(", "));
        if (l.size() > kShown)
            s += QLatin1Char(' ') + T("list_and_more").arg(l.size() - kShown);
        return s;
    };
    QStringList parts;
    if (n.started > 0)
        parts << T("update_all_started").arg(n.started);
    if (!n.newest.isEmpty())
        parts << T("update_all_newest").arg(QString::number(n.newest.size()), names(n.newest));
    if (!n.pick.isEmpty())
        parts << T("update_all_pick").arg(QString::number(n.pick.size()), names(n.pick));
    if (!n.duplicate.isEmpty())
        parts << T("update_all_duplicate").arg(QString::number(n.duplicate.size()),
                                                names(n.duplicate));
    if (!n.failed.isEmpty())
        parts << T("update_all_failed").arg(QString::number(n.failed.size()), names(n.failed));
    const QString msg = parts.join(QLatin1Char(' '));

    qCInfo(logging::lcNexus).noquote()
        << "update batch:" << n.started << "started; newest:" << n.newest.join(QStringLiteral(", "))
        << "| pick:" << n.pick.join(QStringLiteral(", "))
        << "| duplicate:" << n.duplicate.join(QStringLiteral(", "))
        << "| failed:" << n.failed.join(QStringLiteral(", "));
    statusBar()->showMessage(msg, 8000);
    // Everything started as asked needs no banner; the rows say it.
    if (n.newest.size() + n.pick.size() + n.duplicate.size() + n.failed.size() > 0)
        m_notify->show(msg, QStringLiteral("#8a4a1a"));
}



void MainWindow::openSendToDialog()
{
    if (const ModRow sep = send_to_dialog::pickSeparator(this, m_modList))
        sendSelectedToSeparator(sep);
}


void MainWindow::onCurrentModChanged(ModRow current, ModRow  /*previous*/)
{
    // Clear all highlights first.
    for (int i = 0; i < m_modList->count(); ++i)
        m_modList->item(i)->setData(ModRole::HighlightRole, 0);

    if (!current || !mod_row::isMod(current)) {
        applyConflictHighlights(nullptr);
        m_modList->viewport()->update();
        return;
    }

    // Build a ModEntry snapshot and delegate the Dep/User decision to the
    // pure helper in deps_resolver.  Non-mod rows (separators) are skipped
    // but still get an entry with empty URL + no deps so the output index
    // space lines up with m_modList row indices.
    QList<deps::ModEntry> snap;
    snap.reserve(m_modList->count());
    int selectedIdx = -1;
    const int currentRow = m_modList->row(current);
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &it = modRows.at(i);
        deps::ModEntry e;
        e.idx = i;
        if (it.isMod()) {
            e.nexusUrl  = it.nexusUrl;
            e.dependsOn = it.dependsOn;
            e.isUtility = it.isUtility;
        }
        snap.append(e);
        if (i == currentRow) selectedIdx = i;
    }

    const auto hl = deps::computeSelectionHighlights(snap, selectedIdx);
    for (int i = 0; i < hl.size(); ++i)
        m_modList->item(i)->setData(ModRole::HighlightRole, static_cast<int>(hl[i]));

    applyConflictHighlights(current);

    m_modList->viewport()->update();
}




// API-key storage - prefers QKeychain (libsecret / KWallet / DPAPI),
// transparently migrates away from the old plain-text QSettings value on
// the first launch after the library becomes available.
//
// When built without HAVE_QTKEYCHAIN (library missing at configure time),
// falls back to QSettings so the app still works - the key lives in
// ~/.config/<vendor>/<app>.conf then, same as before.






// One-time startup nag if the archive extractors are missing, so the user finds
// out before a download fails mid-install with a confusing "could not launch
// '7z'". Gated on the first-run wizard being done (don't stack on it) and a
// persisted "don't show again".
void MainWindow::checkExtractorsAvailable()
{
    if (!Settings::wizardCompleted() || Settings::skipExtractorCheck())
        return;

    // Resolve against the same PATH the real extraction uses: childEnvironment()
    // is the system env outside an AppImage and the restored pre-AppImage env
    // inside one, so a system-installed tool isn't missed under the bundle. An
    // empty list makes findExecutable fall back to $PATH, which is the no-op
    // (non-AppImage) case anyway.
    const QStringList paths =
        subprocess::childEnvironment().value(QStringLiteral("PATH"))
            .split(QDir::listSeparator(), Qt::SkipEmptyParts);

    // 7z opens every archive kind the installer handles - zip and rar fall
    // back to it when unzip/unrar are absent or fail - so with 7z present
    // only RAR can still be a gap: Debian's p7zip-full needs p7zip-rar for
    // it. Listing unzip and unrar regardless told most users to install
    // tools they did not need.
    const QString sevenZip =
        QStandardPaths::findExecutable(QStringLiteral("7z"), paths);
    QStringList missing;
    if (sevenZip.isEmpty()) {
        for (const QString &prog : {QStringLiteral("7z"), QStringLiteral("unzip"),
                                    QStringLiteral("unrar")}) {
            if (QStandardPaths::findExecutable(prog, paths).isEmpty())
                missing << prog;
        }
    } else if (QStandardPaths::findExecutable(QStringLiteral("unrar"), paths)
                   .isEmpty()) {
        QProcess probe;
        probe.start(sevenZip, {QStringLiteral("i")});
        const bool readsRar = probe.waitForFinished(5000)
            && probe.readAllStandardOutput().contains("Rar");
        if (!readsRar) missing << QStringLiteral("unrar");
    }
    if (missing.isEmpty()) return;

    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(T("extractor_missing_title"));
    box.setText(T("extractor_missing_body").arg(missing.join(QStringLiteral(", "))));
    box.addButton(QMessageBox::Ok);
    QPushButton *dontAsk = box.addButton(T("extractor_missing_dismiss"),
                                         QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == dontAsk)
        Settings::setSkipExtractorCheck(true);
}

void MainWindow::onSetModsDir()
{
    QString dir = QFileDialog::getExistingDirectory(
        this, T("mods_dir_dialog_title"), m_modsDir);
    if (!dir.isEmpty()) {
        m_modsDir = dir;
        if (m_downloadQueue) m_downloadQueue->setModsDir(m_modsDir);
        m_profiles->setActiveModsDir(dir);
        statusBar()->showMessage(T("status_mods_dir_set").arg(m_modsDir), 3000);
    }
}

void MainWindow::onSetLanguage(const QString &language)
{
    if (language == Translator::currentLanguage()) return;
    Settings::setUiLanguage(language);
    ui::info(this, T("language_change_title"), T("language_change_body"));
}

QString MainWindow::modlistPath() const
{
    // Per-modlist-profile filename so testing a Wabbajack in a separate
    // profile doesn't clobber the user's default modlist.  Falls back to
    // the legacy `modlist_<gameId>.txt` when no profile data is loaded
    // (first run before GameProfileRegistry::load() finishes its
    // migration, or the registry is somehow empty).
    if (m_profiles && !m_profiles->isEmpty()) {
        const QString fn = m_profiles->current().activeModlist().modlistFilename;
        if (!fn.isEmpty()) return resolveUserStatePath(fn);
    }
    return resolveUserStatePath("modlist_" +
        (m_profiles && !m_profiles->isEmpty() ? m_profiles->current().id
                                              : QString("morrowind")) + ".txt");
}

QString MainWindow::forbiddenModsPath() const
{
    // Per-game so the manager and install-time block only see the active game's
    // list (a Morrowind forbidden entry can't match an Oblivion install). Same
    // naming as modlist_<id>.txt; falls back to "morrowind" pre-registry.
    const QString id = (m_profiles && !m_profiles->isEmpty())
        ? m_profiles->current().id : QStringLiteral("morrowind");
    return resolveUserStatePath(QStringLiteral("forbidden_mods_") + id
                                + QStringLiteral(".txt"));
}

void MainWindow::reloadForbiddenMods()
{
    if (!m_forbidden) return;
    const QString id = (m_profiles && !m_profiles->isEmpty())
        ? m_profiles->current().id : QStringLiteral("morrowind");
    // Legacy single-file list folds into the morrowind game on first load.
    m_forbidden->reload(forbiddenModsPath(), id,
                        resolveUserStatePath(QStringLiteral("forbidden_mods.txt")));
}

QString MainWindow::loadOrderPath() const
{
    if (m_profiles && !m_profiles->isEmpty()) {
        const QString fn = m_profiles->current().activeModlist().loadOrderFilename;
        if (!fn.isEmpty()) return resolveUserStatePath(fn);
    }
    return resolveUserStatePath("loadorder_" +
        (m_profiles && !m_profiles->isEmpty() ? m_profiles->current().id
                                              : QString("morrowind")) + ".txt");
}






// Sort via LOOT (https://github.com/loot/loot)
//
// We delegate plugin sorting to LOOT because:
//   · community-curated masterlist covers cases pure MAST-based topo sort
//     can't (group ordering, late-loaders, known compat quirks);
//   · it already supports OpenMW (https://github.com/loot/loot - OpenMW
//     handler since 0.19.x).
//
// License posture: we never link libloot. LOOT is GPL-3.0; invoking its CLI
// as a subprocess does not make Nerevarine Organizer a derived work.
// Requirement: the user has LOOT installed separately (distro package,
// Flatpak, or built locally) and on PATH.




// The AppImage Qt-environment scrub (which keeps a foreign Qt child like
// LOOT or the OpenMW Launcher from loading our bundled Qt and dying with
// "QIBusPlatformInputContext: invalid portal bus") moved to
// subprocess::childEnvironment() (include/subprocess.h), so every external
// launch shares it and it can't be forgotten at a new call site.

// Maps our per-profile ID to the game-folder name LOOT uses on its CLI
// (`--game <name>`).  The slug now lives on each game's GameAdapter
// (src/game_adapters.cpp) so adding a new LOOT-supported game is a
// one-line override on the adapter, not an edit here too.  Empty
// string for profiles LOOT doesn't support keeps the politely-refuse
// behaviour intact.
QString lootGameFor(const QString &profileId)
{
    if (const GameAdapter *a = GameAdapterRegistry::find(profileId))
        return a->lootSlug();
    return {};
}

// Maps our per-profile ID to the Nexus game domain to build mod URLs with.
// Nearly always the same string - the ids are deliberately spelled as Nexus
// domains - but not always: a Skyrim AE profile has to ask Nexus for
// skyrimspecialedition, since AE has no section of its own.  Unknown profile
// ids fall back to the id, which is what the call sites used to do outright.
QString desktopExecQuote(const QString &path)
{
    // Only quote when we must: an unquoted path is what every existing
    // installation already has written, and rewriting them all would make
    // checkNxmHandlerRegistration rebuild the sycoca on one extra launch.
    static const QString kNeedsQuote = QStringLiteral(" \t\n\"'\\><~|&;$*?#()`");
    bool needs = false;
    for (const QChar c : path)
        if (kNeedsQuote.contains(c)) { needs = true; break; }
    if (!needs) return path;

    QString out;
    out.reserve(path.size() + 8);
    out += QLatin1Char('"');
    for (const QChar c : path) {
        if (c == QLatin1Char('"') || c == QLatin1Char('`')
            || c == QLatin1Char('$') || c == QLatin1Char('\\'))
            out += QLatin1Char('\\');
        out += c;
    }
    out += QLatin1Char('"');
    return out;
}

QString nexusDomainFor(const QString &profileId)
{
    if (const GameAdapter *a = GameAdapterRegistry::find(profileId))
        return a->nexusDomain();
    return profileId;
}

QStringList nexusDomainsFor(const QString &profileId)
{
    if (const GameAdapter *a = GameAdapterRegistry::find(profileId))
        return a->nexusDomains();
    return {profileId};
}


void MainWindow::scheduleSaveModList()
{
    // Restarts the 150ms single-shot.  Multiple rapid mutations within
    // the window collapse into one saveModList() call when the timer
    // fires.  Safe to call before m_saveModListTimer is constructed
    // (very early in MainWindow ctor) - just no-ops.
    if (m_saveModListTimer) m_saveModListTimer->start();
}

void MainWindow::flushPendingSave()
{
    if (m_saveModListTimer && m_saveModListTimer->isActive())
        saveModList();
}

void MainWindow::onAsyncWriteFailed(const QString &filePath, const QString &reason)
{
    // Always lands on the UI thread (workers route through
    // QMetaObject::invokeMethod with Qt::QueuedConnection).  Show a
    // 7-second red banner so a silent disk-full / read-only-mount
    // doesn't get lost in log.txt.  Status bar gets the same message
    // as a fallback for users who dismissed the banner.
    qCWarning(logging::lcModList).nospace()
        << "async write failed: " << filePath << " (" << reason << ")";
    const QString fileName = QFileInfo(filePath).fileName();
    const QString msg = T("notify_write_failed").arg(fileName).arg(reason);
    if (m_notify) m_notify->show(msg, QStringLiteral("#a13838"));
    if (statusBar()) statusBar()->showMessage(msg, 8000);
}




// Drag-and-drop local archives onto the main window → install
//
// No download step: copy the dragged file into m_modsDir, make a
// placeholder row, then hand off to the same extractAndAdd pipeline that
// NXM downloads use (so FOMOD wizards, conflict scans, nexus-title rename
// etc. all fire the same way).  Refuses archives whose suffix we don't
// know how to extract.

bool isInstallableArchiveSuffix(const QString &path)
{
    const QString s = QFileInfo(path).suffix().toLower();
    // A Source mod is often one bare .vpk; the installer does not open it
    // (archive_magic knows no VPK) and places it as a one-file mod, which the
    // deploy then routes into hl2/custom/.
    //
    // "archive" is umo's: every mod it downloads is saved as <name>.archive
    // whatever the container really is, so accepting the suffix is what lets
    // one be dragged in or picked from Install from Archive. Safe because
    // nothing downstream trusts the extension - InstallController sniffs the
    // leading bytes and routes on that. It is also Cyberpunk's own mod
    // format, and those are REDengine files rather than containers; the same
    // sniff sends them down the place-it-loose path, which is where a bare
    // .archive for that game belongs anyway.
    return s == "7z" || s == "zip" || s == "rar" || s == "fomod"
        || s == "tar" || s == "gz"  || s == "bz2" || s == "xz" || s == "vpk"
        || s == "archive";
}

bool isImportFileSuffix(const QString &path)
{
    const QFileInfo fi(path);
    // .wabbajack files are WJ modlists; modlist.txt is MO2's modlist file.
    const QString suf = fi.suffix().toLower();
    return suf == QLatin1String("wabbajack")
        || suf == QLatin1String("txt");
}

DroppedPaths routeDroppedPaths(const QStringList &paths)
{
    DroppedPaths out;
    for (const QString &p : paths) {
        const QFileInfo fi(p);
        // Asked before the suffixes: a folder named "Something.zip" is still a
        // folder, and the extractor refuses it.
        if (fi.isDir())                        out.folders  << p;
        else if (isInstallableArchiveSuffix(p)) out.archives << p;
        else if (isImportFileSuffix(p))         out.imports  << p;
        else                                    out.ignored  << p;
    }
    return out;
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (!event->mimeData()->hasUrls()) return;
    for (const QUrl &u : event->mimeData()->urls()) {
        if (!u.isLocalFile()) {
            // A Creation page dragged from the browser's address bar.
            if (creations::parseCreationUrl(u.toString())) {
                event->acceptProposedAction();
                return;
            }
            continue;
        }
        const QString local = u.toLocalFile();
        // A folder is a mod as it stands: registered where it lies, like
        // Mods > Add Mod Folder. Asked for in GitHub issue #2.
        if (QFileInfo(local).isDir() || isInstallableArchiveSuffix(local)
            || isImportFileSuffix(local)) {
            event->acceptProposedAction();
            return;
        }
    }
}

void MainWindow::dragMoveEvent(QDragMoveEvent *event)
{
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    if (!event->mimeData()->hasUrls()) return;

    // Collect the archive paths first; DO NOT call installLocalArchive
    // synchronously from the drop handler.  installLocalArchive mutates
    // m_modList (addItem + scrollToItem + saveModList → syncGameConfig,
    // scan scheduling, etc.) - and m_modList is the exact widget whose
    // dropEvent is still unwinding.  That re-entrancy has crashed the app
    // on drag-drop of e.g. the True Type Fonts archive.
    //
    // Defer via QueuedConnection so the drop fully completes, the list
    // widget restores its internal state, and THEN the install pipeline
    // runs on the next event-loop tick.
    QStringList locals;
    QStringList toLink;
    for (const QUrl &u : event->mimeData()->urls()) {
        if (u.isLocalFile()) { locals << u.toLocalFile(); continue; }
        if (creations::parseCreationUrl(u.toString())) toLink << u.toString();
    }
    const DroppedPaths routed = routeDroppedPaths(locals);
    const QStringList &toInstall  = routed.archives;
    const QStringList &toImport   = routed.imports;
    const QStringList &toRegister = routed.folders;
    event->acceptProposedAction();

    QPointer<MainWindow> self(this);
    if (!toInstall.isEmpty()) {
        QMetaObject::invokeMethod(this, [self, toInstall]{
            if (!self) return;
            for (const QString &p : toInstall) self->installLocalArchive(p);
        }, Qt::QueuedConnection);
    }
    for (const QString &p : toImport) {
        QMetaObject::invokeMethod(this, [self, p]{
            if (!self) return;
            self->m_importFlow->handleDroppedImportFile(p);
        }, Qt::QueuedConnection);
    }
    for (const QString &u : toLink) {
        QMetaObject::invokeMethod(this, [self, u]{
            if (self) self->addCreationRow(u);
        }, Qt::QueuedConnection);
    }
    if (!toRegister.isEmpty()) {
        QMetaObject::invokeMethod(this, [self, toRegister]{
            if (!self) return;
            for (const QString &p : toRegister) self->registerDroppedFolder(p);
        }, Qt::QueuedConnection);
    }
}




// Modlist Summary
//
// Shows total disk footprint of the current modlist and the OpenMW binary
// location. Linux-first (OpenMW is the main Morrowind engine on Linux), but
// also knows Windows install locations.



// Move the entire mod library to another location. Refuses if downloads
// are active, free space is under 1.10x the footprint, dest is inside src
// or vice versa, or a same-named subfolder exists at the destination.
// Same-FS uses QDir::rename; cross-FS streams per-file with size verify.
// Saves the modlist incrementally so a kill mid-move loses no state.
// Clears the undo stack afterward.
// -- Moving mod folders: Move Mod Library and Consolidate -------------------
//
// Two commands move mod folders - into a new library, or from another
// profile's library into this one - and share everything but the choice of
// folders and the destination: the free-space and collision checks, the move
// itself, repointing the rows, and the summary. The move used to run on the UI
// thread with processEvents() in the loop, so a multi-gigabyte move across
// drives left the window grey; it runs on a worker now.








// File Conflict Inspector - MO2-style overwrite view for OpenMW's VFS.
//
// Walks every enabled+installed mod in modlist order, resolving its data=
// roots the same way syncOpenMWConfig does (plugin subdirs if any, else
// resource roots as fallback).  For each root, enumerates files recursively
// AND reads the TOC of any .bsa it finds (BSA-packed assets participate in
// OpenMW's VFS precedence, so the inspector must see them too - otherwise
// a BSA retexture silently beats a loose-file mod and the user has no way
// to tell why).  Any relPath provided by more than one mod is a shadow:
// OpenMW's VFS is LATER-WINS, so the mod that appears LAST in the modlist
// is the file that actually loads; every earlier entry is overwritten.
//
// Scan runs on a worker thread (QtConcurrent::run): a heavily modded setup can
// have 100k+ loose files + a dozen multi-GB BSAs. A QProgressDialog keeps the
// UI responsive with a Cancel button; an atomic<bool> polled in the scan loop
// makes cancellation prompt.
void MainWindow::onInspectConflicts()
{
    // --- Phase 1: snapshot mod list on the UI thread ---
    //
    // The worker must not touch m_modList or QListWidgetItem - those aren't
    // thread-safe.  Build a POD vector here, hand it to QtConcurrent::run by
    // value.
    QList<ConflictScanInput> snapshot;
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &item = modRows.at(i);
        if (!item.isMod()) continue;
        if (!item.checked) continue;
        if (!item.isInstalled()) continue;

        ConflictScanInput e;
        e.modPath  = item.modPath;
        e.modLabel = item.customName;
        if (e.modLabel.isEmpty()) e.modLabel = item.displayName;
        snapshot.append(e);
    }

    // Phase 2+3 (scan off-thread behind a progress dialog, then render the
    // provider tree) live in conflict_inspector so this TU keeps only the
    // snapshot that has to happen on the UI thread.
    conflict_inspector::show(
        this, snapshot,
        root_routes::forAdapter(GameAdapterRegistry::find(currentGameId())));
}















// (defined later, near onLaunchGame)


// OpenMW Log Triage - parse openmw.log and surface known error shapes grouped
// by the mod owning the offending plugin. Does what you'd do by hand: read the
// log, spot "asks for parent file" / "Failed loading X.esp", chase X.esp back
// to the mod. The triage logic lives in log_triage.cpp; this slot stays thin:
// read file, build TriageMod list, render.
void MainWindow::onTriageOpenMWLog()
{
    const QString logPath = openmw_paths::configFile(QStringLiteral("openmw.log"));
    QFile lf(logPath);
    if (!lf.open(QIODevice::ReadOnly | QIODevice::Text)) {
        ui::info(this, T("log_triage_title"), T("log_triage_no_log").arg(logPath));
        return;
    }
    const QString logText = QString::fromUtf8(lf.readAll());
    lf.close();

    // Build the plugin-owner index from the current modlist - we only need
    // the display name and the filenames each mod ships, so the walk is
    // trivially cheap compared to onInspectOpenMWSetup's per-mod FS scan.
    static const QStringList contentExts{".esp", ".esm", ".omwaddon", ".omwscripts"};
    QList<openmw::TriageMod>    triageMods;
    QList<openmw::AttribSource> sources;   // the same mods, with full paths
    triageMods.reserve(m_modList->count());
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &item = modRows.at(i);
        if (!item.isMod()) continue;
        if (!item.isInstalled()) continue;

        openmw::TriageMod tm;
        tm.displayName = item.customName;
        if (tm.displayName.isEmpty()) tm.displayName = item.displayName;

        openmw::AttribSource src;
        src.modName = tm.displayName;

        const QString modPath = item.modPath;
        for (const auto &p : collectDataFolders(modPath, contentExts))
            for (const QString &f : p.second) {
                tm.plugins << f;
                src.pluginPaths << p.first + "/" + f;
            }

        if (!tm.plugins.isEmpty()) {
            triageMods << tm;
            sources    << src;
        }
    }

    openmw::LogTriageReport report = openmw::triageOpenMWLog(logText, triageMods);

    // A record id resolves to a mod only by looking inside the plugins, which
    // is disk work: off the UI thread, and only when the log held any.
    QStringList refIds;
    for (const openmw::LogIssue &i : report.issues)
        if (i.kind == openmw::LogIssueKind::MissingCellRef) refIds << i.target;

    if (refIds.isEmpty()) {
        // Grouping + rendering live in log_triage_dialog; this slot keeps only
        // the parts that need MainWindow state (reading the log, indexing the
        // mod list into TriageMod rows).
        openmw::showTriageDialog(this, report, logPath);
        return;
    }

    QApplication::setOverrideCursor(Qt::BusyCursor);
    async::guarded(this,
        [sources, refIds](MainWindow *) {
            return openmw::modsMentioningIds(sources, refIds);
        },
        [report, logPath](MainWindow *self, QHash<QString, QString> owners) mutable {
            QApplication::restoreOverrideCursor();
            for (openmw::LogIssue &i : report.issues)
                if (i.kind == openmw::LogIssueKind::MissingCellRef)
                    i.suspectMod = owners.value(i.target.toLower());
            openmw::showTriageDialog(self, report, logPath);
        });
}



// --- Temporary "view sort" (Sort by Size / Date) ------------------------------
// These sorts reorder only what's on screen; the saved load order is preserved.
// Each row's saved position is stamped into ModRole::SortAnchor when the lens
// opens, and every persistence walk (saveModList, syncOpenMWConfig,
// reconcileLoadOrder, exportModList) iterates rowOrderForPersist() so the disk
// state always reflects the saved order, not the sorted display.

QList<int> MainWindow::rowOrderForPersist() const
{
    // Source of truth is the per-row SortAnchor stamp, NOT m_viewSortActive, so
    // persistence stays correct even if the flag is briefly stale (e.g. a list
    // rebuild after a profile switch left it set). No stamps present -> identity,
    // the common case with no view sort active.
    const int n = m_modList->count();
    QList<qint64> anchors;
    anchors.reserve(n);
    bool anyStamped = false;
    for (int i = 0; i < n; ++i) {
        const QVariant v = m_modList->item(i)->data(ModRole::SortAnchor);
        if (v.isValid()) { anchors.append(v.toLongLong()); anyStamped = true; }
        else             { anchors.append(-1); }
    }
    if (!anyStamped) {
        QList<int> identity;
        identity.reserve(n);
        for (int i = 0; i < n; ++i) identity.append(i);
        return identity;
    }
    return canonicalOrderFromAnchors(anchors);
}


QList<ModEntry> MainWindow::snapshotEntriesForPersist() const
{
    const QList<int> order = rowOrderForPersist();
    QList<ModEntry> out;
    out.reserve(order.size());
    for (int idx : order)
        if (const ModRow it = m_modList->item(idx))
            out.append(it->entry());
    return out;
}




void MainWindow::checkpointBeforeSort()
{
    if (!m_backups) return;
    // Capture the current in-memory canonical order (snapshotEntriesForPersist
    // walks rows in saved order - identity when no view sort is active, and
    // un-sorted via rowOrderForPersist when a lens is). Serializing in memory
    // keeps this cheap and race-free; deliberately NOT saveModList(), which also
    // resyncs openmw.cfg/launcher.cfg and runs the master/dependency scans.
    const QByteArray content =
        modlist_serializer::serializeModlist(snapshotEntriesForPersist()).toUtf8();
    m_backups->writePreSortCheckpoint(content);
}



// readTes3Masters + collectDataFolders - moved to include/pluginparser.h
// (plugins::readTes3Masters, plugins::collectDataFolders). See the `using`
// declarations at the top of this file.




void MainWindow::onMissingMastersScanned(
    const QHash<QString, QPair<bool, QStringList>> &byModPath)
{
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow item = m_modList->item(i);
        if (!mod_row::isMod(item)) continue;
        const QString path = item->data(ModRole::ModPath).toString();
        auto it = byModPath.constFind(path);
        if (it == byModPath.constEnd()) {
            item->setData(ModRole::HasMissingMaster, false);
            item->setData(ModRole::MissingMasters, QStringList());
            continue;
        }
        item->setData(ModRole::HasMissingMaster, it.value().first);
        item->setData(ModRole::MissingMasters,   it.value().second);
    }
    m_modList->viewport()->update();
}



// Launch OpenMW






// Launch non-Morrowind games (via Steam URL or auto-detected executable)
















// Asks the user to confirm replacing the current mod list.
// If any mod folders exist on disk, also offers to delete them.
// Returns true if the import should proceed (caller should then
// populate the list fresh); false if the user cancelled.
bool MainWindow::confirmReplaceModList()
{
    if (m_modList->count() == 0) return true;

    if (!ui::confirm(this, T("import_title"), T("import_confirm")))
        return false;

    // Collect paths of installed mods that actually exist on disk.
    QStringList installedPaths;
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &item = modRows.at(i);
        if (!item.isMod()) continue;
        const QString p = item.modPath;
        if (!p.isEmpty() && QDir(p).exists()) installedPaths << p;
    }

    if (!installedPaths.isEmpty()) {
        auto *dlg = new QMessageBox(this);
        dlg->setWindowTitle(T("import_title"));
        dlg->setText(T("import_delete_from_disk_prompt").arg(installedPaths.size()));
        dlg->setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        dlg->setDefaultButton(QMessageBox::No);
        if (dlg->exec() == QMessageBox::Yes) {
            for (const QString &p : installedPaths)
                QDir(p).removeRecursively();
        }
    }

    return true;
}

// Returns the common parent directory stored in a Nerevarine modlist.txt, or an
// empty string if the paths already exist on this machine (no remap needed) or
// if they are inconsistent (can't determine a single base).





void MainWindow::onNewModList()
{
    const QString currentPath = modlistPath();
    const QString msg =
        T("menu_new_modlist_confirm_body").arg(QFileInfo(currentPath).fileName());

    if (!ui::confirm(this, T("menu_new_modlist_confirm_title"), msg))
        return;

    QFile::remove(currentPath);
    clearViewSortState();
    m_modList->clear();
    updateModCount();
    updateSectionCounts();
    statusBar()->showMessage(T("status_new_modlist"), 3000);
}

// Sort by date added


// Animation tick for the "installing" spinner

void MainWindow::onAnimTick()
{
    m_animFrame = (m_animFrame + 1) % 10;
    bool anyInstalling = false;
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        if (modRows.at(i).isInstalling()) {
            anyInstalling = true;
            break;
        }
    }
    if (anyInstalling) {
        m_delegate->setAnimFrame(m_animFrame);
        m_modList->viewport()->update();
    }
}

// Game profile management

// First-run wizard chooser data.  The set of "builtin" games -- those
// the wizard offers on first launch -- is now derived from the
// GameAdapter registry (each adapter sets builtin() = true for its
// class), so the kBuiltinGames table has no separate existence.
static QList<firstrun::GameChoice> builtinGameChoices()
{
    QList<firstrun::GameChoice> out;
    const auto adapters = GameAdapterRegistry::builtin();
    out.reserve(adapters.size());
    for (const GameAdapter *a : adapters)
        out.append({a->id(), a->displayName(), a->defaultModsDirName()});
    return out;
}

GameProfile&       MainWindow::currentProfile()       { return m_profiles->current(); }
const GameProfile& MainWindow::currentProfile() const { return m_profiles->current(); }



QString MainWindow::currentProfileKey() const
{
    if (!m_profiles || m_profiles->isEmpty()) return {};
    const GameProfile &gp = m_profiles->current();
    return gp.id + QStringLiteral("__") + gp.activeModlist().name;
}

QString MainWindow::modlistPathFor(const QString &profileKey) const
{
    if (profileKey.isEmpty() || !m_profiles || m_profiles->isEmpty()) return {};
    // Walk every game's modlist profiles looking for the matching key.
    // Profiles outside the active game still have well-defined modlist
    // filenames, so this works even when the user is on a different game.
    for (const GameProfile &gp : m_profiles->games()) {
        for (const ModlistProfile &mp : gp.modlistProfiles) {
            const QString k = gp.id + QStringLiteral("__") + mp.name;
            if (k != profileKey) continue;
            if (!mp.modlistFilename.isEmpty())
                return resolveUserStatePath(mp.modlistFilename);
            return resolveUserStatePath(QStringLiteral("modlist_") + gp.id +
                                        QStringLiteral(".txt"));
        }
    }
    return {};
}

ModRow MainWindow::findPlaceholderByToken(
    const QUuid &installToken, QString *outProfileKey) const
{
    if (outProfileKey) outProfileKey->clear();
    if (installToken.isNull()) return nullptr;
    // A handle writes through its model, as the item pointer did; a const
    // lookup still hands out a usable row.
    auto *model  = const_cast<ModlistModel *>(&m_model);
    auto *parked = const_cast<ModlistModel *>(&m_parked);
    // Active list first - covers the common "user stayed on this profile
    // through the install" case in O(N) over the visible rows.
    for (int i = 0; i < m_model.count(); ++i) {
        const ModEntry &e = m_model.at(i);
        if (e.isMod() && e.installToken == installToken) return ModRow(model, e.rowId);
    }
    // Then the parking lot - rows here belong to other profiles whose
    // modlist file is the persistence target for this completion.
    for (auto it = m_strandedInstalls.constBegin();
         it != m_strandedInstalls.constEnd(); ++it) {
        for (const QUuid &id : it.value()) {
            const int r = m_parked.findByRowId(id);
            if (r >= 0 && m_parked.at(r).installToken == installToken) {
                if (outProfileKey) *outProfileKey = it.key();
                return ModRow(parked, id);
            }
        }
    }
    return nullptr;
}


void MainWindow::onModSizesScanned(const QHash<QString, qint64> &bytesByPath)
{
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow item = m_modList->item(i);
        if (!mod_row::isMod(item)) continue;
        if (!mod_row::isInstalled(item)) {
            item->setData(ModRole::ModSize, QVariant());
            continue;
        }
        const auto it = bytesByPath.constFind(item->data(ModRole::ModPath).toString());
        if (it != bytesByPath.constEnd())
            item->setData(ModRole::ModSize, it.value());
    }
    m_modList->viewport()->update();
}

ModRow MainWindow::rowById(const QUuid &row) const
{
    if (row.isNull()) return nullptr;
    if (m_model.findByRowId(row) >= 0)
        return ModRow(const_cast<ModlistModel *>(&m_model), row);
    if (m_parked.findByRowId(row) >= 0)
        return ModRow(const_cast<ModlistModel *>(&m_parked), row);
    return nullptr;
}

ModRow MainWindow::replyRow(const QUuid &row, const char *what)
{
    if (ModRow it = rowById(row)) return it;
    m_titleSetsCustomName.remove(row);
    m_autoPickMainItems.remove(row);
    qCInfo(logging::lcNexus) << what << "reply for a row that is gone; dropped";
    return nullptr;
}

bool MainWindow::shareModIntoProfile(const ModEntry &source,
                                     const QString &targetProfileKey,
                                     bool copyConfig)
{
    const QString file = modlistPathFor(targetProfileKey);
    if (file.isEmpty()) return false;

    QList<ModEntry> entries;
    {
        QFile in(file);
        if (in.open(QIODevice::ReadOnly | QIODevice::Text))
            entries = modlist_serializer::parseModlist(
                          QString::fromUtf8(in.readAll()));
        // Missing file is fine - a fresh one is written with just this row.
    }

    const ModEntry shared = mod_sharing::makeSharedRow(source, copyConfig);
    auto result = mod_sharing::appendSharedRow(std::move(entries), shared);

    const QString targetName = targetProfileKey.section(QStringLiteral("__"), 1, -1);
    if (!result.added) {
        // Idempotent: the target already references this exact mod.
        statusBar()->showMessage(T("share_already_present").arg(targetName), 5000);
        return true;
    }

    // Synchronous write to a NON-active profile's file (same rationale as
    // saveModListFor); failures route through the shared async-write banner.
    QFile out(file);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        onAsyncWriteFailed(file, out.errorString());
        return false;
    }
    QTextStream ts(&out);
    ts << modlist_serializer::serializeModlist(result.entries);
    out.close();

    statusBar()->showMessage(T("share_done").arg(targetName), 5000);
    return true;
}

QList<QPair<QString, QList<ModEntry>>> MainWindow::otherProfileModlists() const
{
    QList<QPair<QString, QList<ModEntry>>> others;
    if (!m_profiles || m_profiles->isEmpty()) return others;
    const QString activeKey = currentProfileKey();

    // Called on the cleanup sweep and before auto-adopting a folder, so the
    // per-profile file reads are warm-ish but still small.
    m_unreadableProfiles = 0;
    for (const GameProfile &gp : m_profiles->games()) {
        for (const ModlistProfile &mp : gp.modlistProfiles) {
            const QString key = gp.id + QStringLiteral("__") + mp.name;
            if (key == activeKey) continue;
            const QString file = modlistPathFor(key);
            if (file.isEmpty()) continue;
            QFile in(file);
            if (!in.open(QIODevice::ReadOnly | QIODevice::Text)) {
                // A profile that was never saved has no file, which is not a
                // failure. One whose file is there and will not open is: its
                // mods would read as belonging to nobody.
                if (QFileInfo::exists(file)) ++m_unreadableProfiles;
                continue;
            }
            others.append({ key, modlist_serializer::parseModlist(
                                     QString::fromUtf8(in.readAll())) });
        }
    }
    return others;
}

int MainWindow::unreadableProfileModlists() const
{
    return m_unreadableProfiles;
}

bool MainWindow::modPathReferencedByOtherProfile(const QString &cleanPath) const
{
    if (cleanPath.isEmpty() || !m_profiles || m_profiles->isEmpty()) return false;
    return mod_sharing::pathReferencedIn(mod_sharing::cleanModPath(cleanPath),
                                         otherProfileModlists());
}

void MainWindow::strandInflightInstalls()
{
    const QString key = currentProfileKey();
    if (key.isEmpty()) return;

    // Walk back-to-front so a removal does not shift the rows still to be
    // checked. The ids are kept in visual order (prepend), so
    // restoreStrandedInstalls puts the rows back top to bottom without
    // sorting them later.
    QList<QUuid> stranded;
    for (int i = m_model.count() - 1; i >= 0; --i) {
        const ModEntry &e = m_model.at(i);
        if (!e.isMod() || !e.isInstalling()) continue;
        ModEntry taken = m_model.takeAt(i);
        taken.updateFoundThisSession = false;   // a find of the list switched away from
        stranded.prepend(taken.rowId);
        m_parked.append(std::move(taken));
    }
    if (!stranded.isEmpty())
        m_strandedInstalls[key] += stranded;
}

void MainWindow::restoreStrandedInstalls()
{
    const QString key = currentProfileKey();
    if (key.isEmpty()) return;
    const QList<QUuid> stranded = m_strandedInstalls.take(key);
    if (stranded.isEmpty()) return;

    // The newly-loaded modlist usually has a status=2 row mirroring the
    // stranded install (saveModList wrote it before the switch).  Match
    // by NexusUrl when present (the most stable identifier across saves)
    // and fall back to display text otherwise. On a match the loaded row is
    // dropped and the stranded one (still holding live in-flight extraction
    // state, and its id) takes its place. No match means the stranded
    // install pre-dated saveModList; append it so the install isn't lost.
    for (const QUuid &id : stranded) {
        const int parkedRow = m_parked.findByRowId(id);
        if (parkedRow < 0) continue;
        const ModEntry si = m_parked.takeAt(parkedRow);
        const QString sUrl  = si.nexusUrl;
        const QString sName = si.displayName;
        int matchRow = -1;
        for (int i = 0; i < m_model.count(); ++i) {
            const ModEntry &it = m_model.at(i);
            if (!it.isMod()) continue;
            const QString iUrl = it.nexusUrl;
            if (!sUrl.isEmpty() && !iUrl.isEmpty() && sUrl == iUrl) {
                matchRow = i; break;
            }
            if (sUrl.isEmpty() && it.displayName == sName) {
                matchRow = i; break;
            }
        }
        if (matchRow >= 0) {
            m_modList->removeRow(matchRow);
            m_modList->insertItem(matchRow, si);
        } else {
            m_modList->addItem(si);
        }
    }
}


void MainWindow::switchToModlistProfile(int idx)
{
    if (m_profiles->isEmpty()) return;
    GameProfile &gp = m_profiles->current();
    if (idx < 0 || idx >= gp.modlistProfiles.size() || idx == gp.activeModlistIdx) return;

    // Same reasoning as switchToGame: a profile is a different mod set, so any
    // banner about the current one stops being true the moment we switch.
    if (m_notify) m_notify->dismiss();
    m_viewSortActive = false;

    // Persist current modlist + load order to the OLD profile's files
    // BEFORE flipping the active index - paths are derived from the active
    // profile, so the writes have to happen first.
    saveModListForSwitch();
    saveLoadOrder();

    // Same stranding dance as switchToGame: keep in-flight placeholders
    // alive across the clear() so background extractions don't get
    // silently aborted by a profile switch.
    strandInflightInstalls();

    m_profiles->setActiveModlistIndex(idx);
    applyCurrentProfileToMirrors();

    // Reload from the new profile's state files.
    m_modList->clear();
    loadModList();
    restoreStrandedInstalls();
    // openmw.cfg now needs to reflect a different mod set on disk; sync. This
    // one is for the profile being switched TO, not the one being left, and it
    // has to stay: nothing on the launch path writes openmw.cfg, so without it
    // OpenMW would start on the previous profile's mods. (The save above
    // skips its own sync, which was for the profile being left and could not
    // have changed.)
    syncGameConfig();

    updateProfileButton();
    // Deploy state is per modlist profile (the manifest is keyed by the
    // modlist filename), so the answer changes with the profile. Dismissed
    // again rather than trusted to be down: saving the old profile above can
    // put its own banner back up, and resetting the flag under a banner that
    // is showing leaves nothing able to take it down.
    if (m_notify) m_notify->dismiss();
    m_stickyKind = StickyKind::ViewSort;
    m_deployFlow->updateDeployHint();
    m_deployFlow->refreshScriptExtenderFlags();
    m_deployFlow->scheduleCreationsCheck();
    resetUntranslatedNotices();

    statusBar()->showMessage(
        T("status_switched_profile").arg(gp.activeModlist().name), 3000);
}

bool MainWindow::ensureModsDirForActiveProfile()
{
    if (!m_modsDir.isEmpty()) return true;

    // Suggested default lives under XDG_DATA_HOME so a fresh-profile drop
    // doesn't write into the user's home root.  Each profile gets its own
    // subdir so two profiles' mods can never share disk.
    QString suggested;
    if (!m_profiles->isEmpty()) {
        const GameProfile &gp = m_profiles->current();
        const QString stateRoot = QStandardPaths::writableLocation(
                                      QStandardPaths::AppDataLocation);
        suggested = stateRoot + "/" + gp.id + "/" +
                    gp.activeModlist().name + "/mods";
    } else {
        suggested = QDir::homePath() + "/Games/nerevarine_mods";
    }

    const QString profileName = m_profiles->isEmpty()
        ? QString()
        : m_profiles->current().activeModlist().name;

    QMessageBox box(this);
    box.setWindowTitle(T("mods_dir_prompt_title"));
    box.setIcon(QMessageBox::Question);
    box.setText(T("mods_dir_prompt_body")
                  .arg(profileName)
                  .arg(QDir::toNativeSeparators(suggested)));
    auto *useBtn  = box.addButton(T("mods_dir_prompt_btn_use_suggested"),
                                  QMessageBox::AcceptRole);
    auto *pickBtn = box.addButton(T("mods_dir_prompt_btn_pick"),
                                  QMessageBox::ActionRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(useBtn);
    box.exec();

    QString picked;
    if (box.clickedButton() == useBtn) {
        picked = suggested;
    } else if (box.clickedButton() == pickBtn) {
        picked = QFileDialog::getExistingDirectory(
            this, T("mods_dir_dialog_title"), suggested);
    } else {
        return false;
    }
    if (picked.isEmpty()) return false;

    QDir().mkpath(picked);
    m_modsDir = picked;
    if (m_downloadQueue) m_downloadQueue->setModsDir(m_modsDir);
    m_profiles->setActiveModsDir(picked);
    statusBar()->showMessage(T("status_mods_dir_set").arg(m_modsDir), 3000);
    return true;
}

int MainWindow::createNewModlistProfile(const QString &suggestedName)
{
    if (m_profiles->isEmpty()) return -1;
    bool ok = false;
    const QString name = QInputDialog::getText(
        this,
        T("profile_new_title"),
        T("profile_new_prompt"),
        QLineEdit::Normal,
        suggestedName,
        &ok).trimmed();
    if (!ok || name.isEmpty()) return -1;

    const int idx = m_profiles->addModlistProfile(name);
    if (idx < 0) {
        ui::warn(this, T("profile_new_title"), T("profile_new_collision").arg(name));
        return -1;
    }
    return idx;
}

// The three questions a flow may put to the user (window_shell.h). Plain
// Qt dialogs; the flows decide what to do with the answers.

QString MainWindow::askText(const QString &title, const QString &label,
                            const QString &initial)
{
    bool ok = false;
    const QString text =
        QInputDialog::getText(this, title, label, QLineEdit::Normal, initial, &ok).trimmed();
    return ok ? text : QString();
}

ImportTarget MainWindow::askImportTarget(const QString &title, const QString &body)
{
    QMessageBox box(this);
    box.setWindowTitle(title);
    box.setIcon(QMessageBox::Question);
    box.setText(body);
    auto *newBtn     = box.addButton(T("import_wabbajack_btn_new_profile"),
                                     QMessageBox::ActionRole);
    auto *replaceBtn = box.addButton(T("import_wabbajack_btn_replace"),
                                     QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(newBtn);
    box.exec();
    if (box.clickedButton() == newBtn)     return ImportTarget::NewProfile;
    if (box.clickedButton() == replaceBtn) return ImportTarget::Replace;
    return ImportTarget::Cancel;
}

QList<int> MainWindow::chooseFromList(const QString &title, const QString &header,
                                      const QStringList &items, const QList<bool> &available,
                                      const QStringList &notes, bool *cancelled)
{
    QDialog dlg(this);
    dlg.setWindowTitle(title);
    auto *lay = new QVBoxLayout(&dlg);
    lay->addWidget(new QLabel(header, &dlg));
    auto *list = new QListWidget(&dlg);
    for (int i = 0; i < items.size(); ++i) {
        const bool have = i < available.size() ? available[i] : true;
        auto *it = new QListWidgetItem(items[i], list);
        it->setFlags(have ? (it->flags() | Qt::ItemIsUserCheckable)
                          : (it->flags() & ~Qt::ItemIsEnabled));
        it->setCheckState(have ? Qt::Checked : Qt::Unchecked);
    }
    lay->addWidget(list, 1);
    for (const QString &note : notes) lay->addWidget(new QLabel(note, &dlg));
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(bb);
    const bool ok = dlg.exec() == QDialog::Accepted;
    if (cancelled) *cancelled = !ok;
    QList<int> picked;
    if (!ok) return picked;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->checkState() == Qt::Checked) picked << i;
    return picked;
}


bool MainWindow::addAndDetectGame(const QString &gameId, const QString &displayName)
{
    // Already configured? Just switch.
    for (int i = 0; i < m_profiles->size(); ++i) {
        if (m_profiles->games()[i].id == gameId) {
            switchToGame(i);
            return true;
        }
    }

    // OpenGothic is set up by folder, not by .exe: what gets run is the engine
    // (which lives wherever the user built or installed it, never in the game
    // folder), and what it needs pointing at is the Gothic II root. Asking for
    // "the game's executable" here would collect system/Gothic2.exe, the 2002
    // Windows binary this profile does not run.
    const GameAdapter *newAdapter = GameAdapterRegistry::find(gameId);
    if (newAdapter && newAdapter->isOpenGothic()) {
        QString engine, root;
        if (!opengothicResolvePaths(this, gameId, engine, root)) return false;
        ui::info(this, displayName,
                 T("gothic_detected").arg(QDir::toNativeSeparators(root),
                                          QDir::toNativeSeparators(engine)));
        createGameProfile(gameId, displayName);
        return true;
    }

    // Detect: Heroic/GOG → Steam → Lutris.
    QString exe = GameProfileRegistry::findGogGameExe(gameId, /*wantLauncher=*/false);
    if (exe.isEmpty() || !QFile::exists(exe))
        exe = GameProfileRegistry::findSteamGameExe(gameId);
    if (exe.isEmpty() || !QFile::exists(exe))
        exe = GameProfileRegistry::findLutrisGameExe(gameId);

    if (exe.isEmpty() || !QFile::exists(exe)) {
        // Ask the user.
        ui::info(this, T("add_game_locate_title").arg(displayName),
                 T("add_game_not_found").arg(displayName));
        const QString picked = QFileDialog::getOpenFileName(this,
            T("add_game_pick_exe").arg(displayName),
            QDir::homePath(),
            T("add_game_exe_filter"));
        if (picked.isEmpty()) return false;
        exe = picked;
    }

    // Confirm to the user where it was found.
    ui::info(this, displayName,
             T("add_game_detected").arg(displayName, QDir::toNativeSeparators(exe)));

    // Remember where it was found. The locators above are the expensive ones
    // (a GOG folder grid, a vdf parse), and every later caller - the runtime
    // probe, the deploy resolver, the installed-games sweep - used to repeat
    // the whole search because this answer was thrown away.
    Settings::setGameExePath(gameId, exe);

    createGameProfile(gameId, displayName);
    return true;
}

// Ask for the mods directory and create the profile, once the game itself has
// been located. Shared by the two ways of getting here: an .exe from a
// storefront, or an OpenGothic folder pair.
void MainWindow::createGameProfile(const QString &gameId, const QString &displayName)
{
    // A game removed earlier leaves its lists behind - removeGame drops the
    // registry entry and nothing else - and this used to write a fresh, empty
    // Default beside them. The list was not deleted, it was orphaned, which is
    // why the dropdown hides games rather than pruning them. Offer it back
    // first; "No" starts afresh and moves the old files aside as .bak, the
    // way every other list rewrite here keeps what it replaces.
    const auto left  = GameProfileRegistry::leftBehind(gameId);
    const bool adopt = !left.isEmpty()
        && ui::confirm(this, T("add_game_adopt_title").arg(displayName),
                       T("add_game_adopt_body").arg(displayName).arg(left.mods));
    if (!left.isEmpty() && !adopt) {
        const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
        for (const ModlistProfile &mp : left.profiles)
            for (const QString &file : {mp.modlistFilename, mp.loadOrderFilename}) {
                const QString abs = resolveUserStatePath(file);
                if (QFileInfo::exists(abs))
                    QFile::rename(abs, abs + QStringLiteral(".bak.") + stamp);
            }
    }

    // Per-game mods directory: each profile gets its own root so users can
    // park heavy installs (FNV, Skyrim, etc) on a different mount than OpenMW.
    // Adopted profiles that all still know theirs are not asked again.
    QString modsDir;
    if (adopt) {
        modsDir = left.profiles.first().modsDir;
        for (const ModlistProfile &mp : left.profiles)
            if (mp.modsDir.isEmpty() || !QDir(mp.modsDir).exists()) { modsDir.clear(); break; }
    }
    if (modsDir.isEmpty()) {
        const QString defaultModsDir = QDir::homePath() + "/Games/" + gameId + "_mods";
        modsDir = QFileDialog::getExistingDirectory(this,
            T("add_game_pick_mods_dir").arg(displayName),
            defaultModsDir,
            QFileDialog::ShowDirsOnly | QFileDialog::DontConfirmOverwrite);
        if (modsDir.isEmpty()) modsDir = defaultModsDir;
    }
    QDir().mkpath(modsDir);

    // Create the profile and switch. A new game starts with a "Default"
    // modlist profile on the __<name> filename scheme; an adopted one keeps
    // the profiles and filenames it had.
    GameProfile gp;
    gp.id          = gameId;
    gp.displayName = displayName;
    gp.modsDir     = modsDir;
    if (adopt) {
        gp.modlistProfiles = left.profiles;
        for (ModlistProfile &mp : gp.modlistProfiles)
            if (mp.modsDir.isEmpty() || !QDir(mp.modsDir).exists()) mp.modsDir = modsDir;
        gp.modsDir = gp.modlistProfiles.first().modsDir;
    } else {
        ModlistProfile def;
        def.name              = QStringLiteral("Default");
        def.modsDir           = modsDir;
        def.modlistFilename   = QStringLiteral("modlist_")   + gameId + QStringLiteral("__Default.txt");
        def.loadOrderFilename = QStringLiteral("loadorder_") + gameId + QStringLiteral("__Default.txt");
        gp.modlistProfiles.append(def);
    }
    gp.activeModlistIdx = 0;
    m_profiles->games().append(gp);
    m_profiles->save();
    switchToGame(m_profiles->size() - 1);
}

// Conflict detection

void MainWindow::scheduleConflictScan()
{
    if (m_conflictTimer)
        m_conflictTimer->start(); // restarts the 400ms debounce window
    // Every "the list changed" edge already routes here, so chaining the
    // translation scan on rather than repeating it at a dozen call sites keeps
    // the two from drifting apart when a new mutation site is added. It
    // no-ops while the toggle is off, and runs on a longer debounce.
    scheduleTranslationScan();
    // The name-based pairing rides the same edge for the same reason, minus
    // the toggle: it costs nothing, so it is always wanted.
    if (m_namePairTimer) m_namePairTimer->start();
    // It has to track exactly the same edges - enabling a mod is what
    // creates something to deploy - but not at the same rate: a save calls
    // setData on every row, each of which lands here through itemChanged.
    // Once per turn of the event loop is enough, and it keeps a switch from
    // being judged halfway: the old game's list is saved (and its rows
    // touched) before the new one is loaded, and an immediate check there
    // put the OLD game's "changed since it was last deployed" over the new
    // game's empty list.
    m_deployFlow->scheduleDeployHint();
}

void MainWindow::runConflictScan()
{
    // Snapshot enabled + installed mods on the UI thread, then hand off to
    // the controller.  The controller drops the call if a previous scan is
    // still running -- the debounce timer will retrigger on the next edit.
    //
    // rowOrderForPersist(), not the raw rows: which mod wins a shared file is
    // decided by the LOAD order, and a temporary Size/Date view sort must not
    // flip the arrows for rows it only moved on screen.
    QList<conflict_direction::Mod> mods;
    for (int idx : rowOrderForPersist()) {
        ModRow it = m_modList->item(idx);
        if (!mod_row::isMod(it)) continue;
        if (it->checkState() != Qt::Checked) continue;
        if (!mod_row::isInstalled(it)) continue;
        const QString path = it->data(ModRole::ModPath).toString();
        if (path.isEmpty() || !QDir(path).exists()) continue;
        mods.append({path, it->text()});
    }
    // Keyed on where each file LANDS: an overlay game routes some of them
    // (a bare .archive to archive/pc/mod, a bare patch.fat to data_win32),
    // and two mods that ship the same file in different shapes replace each
    // other without looking alike inside their own folders.
    m_loadCtl->scanConflicts(
        mods, root_routes::forAdapter(GameAdapterRegistry::find(currentGameId())));
}

void MainWindow::onConflictsScanned(
    const QHash<QString, conflict_direction::Directions> &res,
    const QHash<QString, QList<plugin_records::RecordClash>> &recordClashes)
{
    // "Name\tfile1\tfile2..." per counterpart - the packing the delegate
    // tooltip unpacks.
    auto packEntries = [](const QList<conflict_direction::Counterpart> &cps) {
        QStringList out;
        out.reserve(cps.size());
        for (const auto &c : cps) {
            QString entry = c.name;
            for (const QString &f : c.files) entry += '\t' + f;
            out << entry;
        }
        return out;
    };
    // "Name\t<shared>\tplugin.esm..." - same tab convention, count first.
    auto packClashes = [](const QList<plugin_records::RecordClash> &cs) {
        QStringList out;
        out.reserve(cs.size());
        for (const auto &c : cs) {
            QString entry = c.modName + '\t' + QString::number(c.shared);
            for (const QString &p : c.pluginNames) entry += '\t' + p;
            out << entry;
        }
        return out;
    };

    m_conflicts     = res;
    m_recordClashes = recordClashes;

    int conflictCount = 0;
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow it = m_modList->item(i);
        if (!mod_row::isMod(it)) continue;
        const QString path = it->data(ModRole::ModPath).toString();
        const auto found   = res.constFind(path);
        const auto clashed = recordClashes.constFind(path);
        const bool anyFile   = (found   != res.constEnd());
        const bool anyRecord = (clashed != recordClashes.constEnd());

        it->setData(ModRole::HasConflict, anyFile || anyRecord);
        it->setData(ModRole::ConflictOverwrites,
                    anyFile ? packEntries(found->overwrites)    : QStringList());
        it->setData(ModRole::ConflictOverwrittenBy,
                    anyFile ? packEntries(found->overwrittenBy) : QStringList());
        it->setData(ModRole::ConflictSameRecords,
                    anyRecord ? packClashes(*clashed) : QStringList());
        if (anyFile || anyRecord) ++conflictCount;
    }

    // Selection highlights were computed against the previous scan.
    applyConflictHighlights(m_modList->currentItem());

    m_modList->viewport()->update();
    if (conflictCount > 0)
        statusBar()->showMessage(T("status_conflicts_count").arg(conflictCount), 4000);
}

// Translation coverage

void MainWindow::scheduleTranslationScan()
{
    // Opt-in: the scan reads and decompresses record bodies, so it must not run
    // for users who never asked the question.
    if (!m_untranslatedNotices) return;
    if (m_translationTimer) m_translationTimer->start();
}

void MainWindow::runTranslationScan()
{
    if (!m_untranslatedNotices) return;

    // Same snapshot rule as runConflictScan: rowOrderForPersist(), never the
    // raw rows, so a temporary Size/Date view sort can't change who covers
    // whom. Coverage doesn't actually depend on order today, but feeding the
    // two scans different worlds is how they drift apart.
    QList<conflict_direction::Mod> mods;
    for (int idx : rowOrderForPersist()) {
        ModRow it = m_modList->item(idx);
        if (!mod_row::isMod(it)) continue;
        if (it->checkState() != Qt::Checked) continue;
        if (!mod_row::isInstalled(it)) continue;
        const QString path = it->data(ModRole::ModPath).toString();
        if (path.isEmpty() || !QDir(path).exists()) continue;
        mods.append({path, it->text()});
    }
    // Panel up before the worker starts, not after the first progress tick:
    // opening a plugin is the slow part, so waiting for a tick would leave the
    // window looking frozen for exactly the moment the panel exists to cover.
    if (m_translationOverlay) m_translationOverlay->begin(T("untranslated_scanning"));

    // The modlist's target language, NOT the app's UI language: it decides
    // which Strings/<plugin>_<language>.* counts as a translation for a
    // localized plugin. The string comparison itself needs no language at all,
    // which is why an empty value (never asked) is fine here and this path
    // does not prompt - see target_language.h.
    // The folder, not the table: building it walks 94 MB and belongs on the
    // scan's worker, not here. Without it the scan counts the base game's own
    // re-saved text as this mod's, and a finished translation reads as none.
    m_loadCtl->scanTranslations(mods, translationLanguage(),
                                vanillaDataFolderPath(),
                                translationRulesPathFor(translationLanguage()));
}

void MainWindow::onTranslationsScanned(
    const QHash<QString, TranslationCoverage> &byModPath,
    int modsWithoutPlugins,
    const QHash<QString, QString> &pairs)
{
    // Switched off while the scan ran: the rows were wiped on the click, and
    // re-stamping them from a result nobody wants would undo that. Any panel
    // the progress put up comes down with it.
    if (!m_untranslatedNotices) {
        m_translationResultWanted = false;
        if (m_translationOverlay) m_translationOverlay->finish();
        return;
    }
    m_scanPairs = pairs;
    applyTranslationPairs();

    int flagged = 0, noTranslation = 0, inProgress = 0;
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow it = m_modList->item(i);
        if (!mod_row::isMod(it)) continue;

        // Work the user has already started on this mod, from its own progress
        // file. A stat per row and a read only for the handful that have one -
        // and it is what turns "nobody has translated this" into "you are
        // partway through translating it", which are different things to be
        // told and used to look identical.
        // Built work is finished work. Leaving it marked would keep the
        // orange caption on a translation the user has already shipped, and
        // that caption outranks the coverage verdict - so the row could never
        // say what the scan actually found.
        const auto tp = translationProgressStateFor(it);
        const int started = tp.built ? 0 : tp.saved;
        it->setData(ModRole::TranslationInProgress, started);
        if (started > 0) ++inProgress;

        // A translation we built is not a mod that is missing one. Saying "no
        // translation" about a Spanish mod is nonsense on its face, and on
        // Morrowind the scan gets there by itself: the near-verbatim guard
        // refuses a lightly translated plugin as its own partner, so the row
        // lands on NoTranslation and turns red.
        //
        // Flag OR name, the same test the actions are gated on. The flag alone
        // was the cheaper choice and its own comment shrugged that a missed
        // older row would only "wear a wrong caption" - which is precisely the
        // bug it caused. Unique Snowy Crown - Spanish (Nerevarine) predates the
        // flag, and once base-game filtering emptied its SOURCE out of the scan
        // the Spanish row lost its partner and turned red. A row whose name
        // says Nerevarine built it is not a row missing a translation.
        if (it->data(ModRole::IsGeneratedTranslation).toBool()
            || !translation_mod::sourceModOf(it->text().trimmed()).isEmpty()) {
            it->setData(ModRole::TranslationState,  0);
            it->setData(ModRole::TranslationDetail, QStringList());
            continue;
        }

        const auto found = byModPath.constFind(it->data(ModRole::ModPath).toString());
        if (found == byModPath.constEnd()) {
            it->setData(ModRole::TranslationState,  0);
            it->setData(ModRole::TranslationDetail, QStringList());
            continue;
        }
        const bool none = (found->state == TranslationCoverage::State::NoTranslation);
        it->setData(ModRole::TranslationState, none ? 1 : 2);
        if (none) ++noTranslation;
        // "partner\ttranslatable\tidentical\tcommon\tunpaired", the plugins, a
        // blank separator field, then the samples - unpacked by the delegate
        // tooltip.
        QStringList detail;
        detail << found->partnerName + '\t' + QString::number(found->translatable)
                      + '\t' + QString::number(found->identical)
                      + '\t' + QString::number(found->common)
                      + '\t' + QString::number(found->unpaired);
        detail += found->pluginNames;
        detail << QString();
        detail += found->samples;
        it->setData(ModRole::TranslationDetail, detail);
        ++flagged;
    }

    m_modList->viewport()->update();

    if (!m_translationOverlay) return;
    if (!m_translationResultWanted) {
        // Background re-run after a list edit: the rows are already updated,
        // which is the whole answer. Popping a panel per checkbox click would
        // make the toggle unusable.
        m_translationOverlay->finish();
        return;
    }
    m_translationResultWanted = false;

    QString msg;
    if (flagged == 0) {
        msg = T("untranslated_result_none");
    } else if (noTranslation == flagged) {
        msg = T("untranslated_result_none_found").arg(flagged);
    } else if (noTranslation == 0) {
        msg = T("untranslated_result_partial_only").arg(flagged);
    } else {
        msg = T("untranslated_result_mixed")
                  .arg(noTranslation).arg(flagged - noTranslation);
    }
    // Say what was NOT looked at. The scan reads plugins; a mod without one
    // was never opened, so "nothing left to translate" on its own claims more
    // than the scan can know - which is how Smart Talk, an SKSE DLL with no
    // plugin, read as cleared when it had simply never been examined.
    if (modsWithoutPlugins > 0)
        msg += T("untranslated_result_unchecked").arg(modsWithoutPlugins);
    // Said after the counts, because it changes what the colours mean: an
    // orange row is one the user is already partway through, not one the scan
    // is complaining about.
    if (inProgress > 0)
        msg += T("untranslated_result_in_progress").arg(inProgress);
    m_translationOverlay->showResult(msg);
}

void MainWindow::refreshNameTranslationPairs()
{
    // applyTranslationToolsVisibility() calls this, and it runs while the
    // menus are built - two hundred lines before the mod list widget exists.
    // Nothing is lost by returning: loadModList calls this again once there
    // is a list to mark.
    if (!m_modList) return;

    m_namePairs.clear();

    // View > Translation tools is the one switch that turns the whole family
    // off, this included - the toolbar toggle gates the scan, not this.
    if (Settings::translationToolsVisible()) {
        QList<translation_names::Row> rows;
        QStringList                   paths;
        const QList<ModEntry>         all = m_model.all();
        rows.reserve(all.size());
        paths.reserve(all.size());
        for (const ModEntry &e : all) {
            rows  << translation_names::Row{e.effectiveName(), e.isMod()};
            paths << mod_row::stableKey(e);
        }

        // The user's own target language, and failing that the system's. It
        // is read here for one purpose only - deciding whether a bracketed
        // two-letter code is a language - and is never written anywhere.
        QString lang = translationLanguage();
        if (lang.isEmpty())
            lang = target_language::fromLocale(QLocale::system().name());

        for (const translation_names::Pair &p : translation_names::pairs(rows, lang)) {
            const QString from = paths.value(p.translation);
            const QString to   = paths.value(p.source);
            if (from.isEmpty() || to.isEmpty()) continue;
            m_namePairs.insert(from, to);
        }
    }
    applyTranslationPairs();
}

void MainWindow::applyTranslationPairs()
{
    // Same reason as refreshNameTranslationPairs: reachable from the menu
    // setup, which runs before the list widget is built.
    if (!m_modList) return;

    // Path -> the name the user sees, and its canonical load-order position
    // (rowOrderForPersist, so a temporary Size/Date view sort never flags a
    // correctly ordered translation as sitting above its source).
    QHash<QString, QString> nameByPath;
    QHash<QString, int>     loadPosByPath;
    const QList<ModEntry> modRows = m_model.all();
    const QList<int>        loadOrder = rowOrderForPersist();
    for (int pos = 0; pos < loadOrder.size(); ++pos) {
        const int row = loadOrder.at(pos);
        if (row < 0 || row >= modRows.size()) continue;
        const ModEntry &it = modRows.at(row);
        if (!it.isMod()) continue;
        // Keyed as refreshNameTranslationPairs keyed them, so a source with
        // no folder of its own is still reachable here.
        const QString path = mod_row::stableKey(it);
        if (path.isEmpty()) continue;
        const QString custom = it.customName;
        nameByPath.insert(path, custom.isEmpty() ? it.displayName.trimmed() : custom);
        if (!loadPosByPath.contains(path)) loadPosByPath.insert(path, pos);
    }

    // A save sets a role on every row, and each one comes back here through
    // itemChanged; one blocked pass is cheaper than the round trip.
    const QSignalBlocker block(m_modList);

    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow it = m_modList->item(i);
        if (!mod_row::isMod(it)) continue;

        // The user's own answer first, and it is not a hint: a person saying
        // "this translates that" outranks anything inferred, and is how a
        // wrong guess gets corrected.
        QString partnerPath = it->data(ModRole::TranslationOf).toString();
        const bool refused  = partnerPath == kNotATranslation;
        if (refused) {
            // "Not a translation of another mod", said by hand. Before the
            // names were read this was simply an empty field, which the next
            // pass would have filled straight back in.
            it->setData(ModRole::TranslationPartner, QVariant());
            it->setData(ModRole::TranslationPartnerPath, QVariant());
            it->setData(ModRole::IsTranslationOfOther, false);
            it->setData(ModRole::TranslationAboveSource, false);
            continue;
        }
        QString ownPath = it->data(ModRole::ModPath).toString();
        // m_scanPairs only ever holds real folders, so it is asked with the
        // real path; the name map may hold a row id instead.
        if (partnerPath.isEmpty()) partnerPath = m_scanPairs.value(ownPath);
        if (ownPath.isEmpty()) ownPath = mod_row::rowId(it).toString();
        // Last, and only where neither of the two above said anything: the
        // scan overrides a guess where it spoke, not where it never looked.
        if (partnerPath.isEmpty()) partnerPath = m_namePairs.value(ownPath);

        // Both maps are DIRECTED - only the translation side is a key - so
        // being in one at all is the claim. A partner that is not in the
        // list any more names nothing worth painting.
        const QString partnerName = nameByPath.value(partnerPath);
        if (partnerPath.isEmpty() || partnerName.isEmpty()) {
            it->setData(ModRole::TranslationPartner, QVariant());
            it->setData(ModRole::TranslationPartnerPath, QVariant());
            it->setData(ModRole::IsTranslationOfOther, false);
            it->setData(ModRole::TranslationAboveSource, false);
            continue;
        }
        const int  ownPos      = loadPosByPath.value(ownPath, -1);
        const int  partnerPos  = loadPosByPath.value(partnerPath, -1);
        const bool aboveSource = (ownPos >= 0 && partnerPos >= 0 && ownPos < partnerPos);
        it->setData(ModRole::TranslationPartner, partnerName);
        it->setData(ModRole::TranslationPartnerPath, partnerPath);
        it->setData(ModRole::IsTranslationOfOther, true);
        it->setData(ModRole::TranslationAboveSource, aboveSource);
    }
    // Signals were blocked for the loop, so ask for the repaint directly.
    m_modList->viewport()->update();
}

void MainWindow::clearTranslationMarks()
{
    // Everything the scan produced goes, including the scan's own pairings -
    // the toggle going off means its verdicts are no longer on screen.
    m_scanPairs.clear();
    for (int i = 0; i < m_modList->count(); ++i) {
        m_modList->item(i)->setData(ModRole::TranslationState,  0);
        m_modList->item(i)->setData(ModRole::TranslationDetail, QStringList());
        m_modList->item(i)->setData(ModRole::TranslationInProgress, 0);
    }
    // But the pair itself is not the scan's to take away: it is read off two
    // mod names and is as true with the toggle off as with it on. Re-stamp
    // from the hand-set links and the names, which also puts back a pairing
    // the scan had been overriding.
    applyTranslationPairs();
}

// Paint the selected mod's conflict partners in place: the rows it overwrites
// and the rows that overwrite it, in the two directions' colours. Cleared for a
// separator or empty selection.
void MainWindow::applyConflictHighlights(ModRow current)
{
    const QString selPath =
        (current && mod_row::isMod(current))
            ? current->data(ModRole::ModPath).toString() : QString();
    const conflict_direction::Directions d = m_conflicts.value(selPath);

    QSet<QString> loses, wins;
    for (const auto &c : d.overwrites)    loses.insert(c.path);
    for (const auto &c : d.overwrittenBy) wins.insert(c.path);

    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow it = m_modList->item(i);
        const QString path = it->data(ModRole::ModPath).toString();
        int v = 0;
        if (!selPath.isEmpty() && !path.isEmpty() && path != selPath) {
            if (loses.contains(path))     v = 1;   // selected shadows this row
            else if (wins.contains(path)) v = 2;   // this row shadows selected
        }
        it->setData(ModRole::ConflictHighlight, v);
    }
}

// Flipping a conflict is just a move: the lower mod's copy of a shared file is
// the one that loads, so putting `mod` directly under its counterpart makes it
// win, and directly above makes it lose. Moving it adjacent (rather than
// swapping the two rows) leaves the rest of the order untouched, which matters
// when the counterpart is 200 rows away in a curated list.
void MainWindow::moveModAdjacentTo(ModRow mod, const QString &targetPath,
                                   bool after)
{
    if (!mod || targetPath.isEmpty()) return;

    int targetRow = -1;
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        // The same key the caption used: "move below X" is offered from a
        // translation's partner, and that partner may be a row with no
        // folder, addressed by its row id.
        if (mod_row::stableKey(modRows.at(i)) == targetPath) {
            targetRow = i;
            break;
        }
    }
    const int fromRow = m_modList->row(mod);
    if (targetRow < 0 || fromRow < 0 || targetRow == fromRow) return;

    m_undoStack->pushUndo();
    // Same as a drag-reorder: a deliberate move commits the displayed order as
    // the saved one, otherwise resetting a live Size/Date sort would throw the
    // move away with it. Clears the stamps only - rows do not move, so the
    // indices above stay valid.
    dropViewSortKeepingOrder();

    if (fromRow < targetRow) --targetRow;          // rows above shift up
    const ModRow taken =
        m_modList->moveRowsTo({fromRow}, after ? targetRow + 1 : targetRow).value(0);

    m_modList->clearSelection();
    m_modList->setRowSelected(taken, true);
    m_modList->setCurrentItem(taken, QItemSelectionModel::NoUpdate);
    m_modList->scrollToItem(taken);

    saveModList();
    updateSectionCounts();
    scheduleConflictScan();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // Whatever was scanned this run, written down for the next one. Cheap, and
    // it catches the plugin masters that were read outside a warm pass.
    if (m_scans) m_scans->savePersistedCache();

    // An install's file work is running on a worker (install_job). Closing
    // under it would leave half a mod on disk and a row that never learns
    // where it went, so the window stays until the last install lands and
    // then closes itself (startInstallJob). Quit reaches here too: Qt 6 turns
    // quit() into close events, and an ignored one cancels the quit.
    if (!m_runningInstalls.isEmpty()) {
        m_closeWhenInstallsFinish = true;
        const QString msg =
            T("status_close_after_install").arg(m_runningInstalls.first().name);
        if (m_notify) m_notify->show(msg, QStringLiteral("#1a6fa8"));
        statusBar()->showMessage(msg, 5000);
        event->ignore();
        return;
    }

    QElapsedTimer closeTimer;
    closeTimer.start();

    // Stop any in-flight debounce timers so they don't fire after we've
    // already started teardown (which would race the destructor and
    // post Qt warnings about "QObject::startTimer: Timers cannot be
    // started from another thread").  saveModList() below also stops
    // m_saveModListTimer at entry; this is the belt-and-braces version
    // for any extra timers added later.
    if (m_conflictTimer)     m_conflictTimer->stop();
    if (m_mastersScanTimer)  m_mastersScanTimer->stop();
    if (m_saveModListTimer)  m_saveModListTimer->stop();

    saveModList();
    const qint64 ms_saveSched = closeTimer.elapsed();

    // saveModList moved its file writes onto the serialized save queue. The
    // actual bytes have to land on disk before the process exits or Alt+F4
    // would silently lose the user's edits.  Drain here (runs every still-
    // queued write to completion, then returns).
    m_saveQueue.drain();
    const qint64 ms_flush = closeTimer.elapsed() - ms_saveSched;

    Settings::setWindowGeometry(saveGeometry());
    Settings::setWindowMaximized(isMaximized());

    qCInfo(logging::lcApp).nospace()
        << "closeEvent ms total=" << closeTimer.elapsed()
        << " save=" << ms_saveSched
        << " flush=" << ms_flush
        << " spontaneous=" << event->spontaneous();

    QMainWindow::closeEvent(event);
}
