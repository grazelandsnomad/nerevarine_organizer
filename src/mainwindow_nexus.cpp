// mainwindow_nexus - Nexus API key, nxm:// handling, download-queue wiring.
// Split out of mainwindow.cpp for parallel compilation; same class, own TU.

#include "deps_resolver.h"
#include "mainwindow.h"
#include "deploy_flow.h"
#include "mainwindow_internal.h"
#include "modentry.h"
#include "modrow.h"
#include "user_state_paths.h"

#ifdef HAVE_QTKEYCHAIN
#  include <qt6keychain/keychain.h>
#endif

// API-key storage constants (used only by the keychain-backed API-key slots).
static constexpr const char *kKeychainService = "NerevarineOrganizer";
static constexpr const char *kKeychainKey     = "nexus_api_key";

// How long loadApiKey() waits for the keyring before giving up and using
// whatever QSettings holds. Generous on purpose: a cold wallet - the first
// unlock after login, or the first read after the app has been closed a while -
// can take seconds, and timing out early would prompt for a key that is stored
// and simply slow to arrive.
static constexpr int kKeychainReadTimeoutMs = 10000;

#include "settings.h"
#include "theme.h"
#include "separatordialog.h"
#include "mod_row.h"
#include "modroles.h"
#include "translator.h"
#include "placeholder_state.h"
#include "fomodwizard.h"
#include "fomod_hint.h"
#include "file_pick.h"
#include "game_store.h"
#include "bainwizard.h"
#include "install_layout.h"
#include "modlist_model.h"
#include "modlist_summary_dialog.h"
#include "nexusclient.h"
#include "nexuscontroller.h"
#include "nxmurl.h"
#include "downloadqueue.h"
#include "undo_stack.h"
#include "zoom_controller.h"
#include "filter_bar.h"
#include "notify_banner.h"
#include "column_header.h"
#include "forbidden_mods.h"
#include "game_profiles.h"
#include "conflict_inspector.h"
#include "report_dialog.h"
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
#include "log_triage_dialog.h"
#include <QFutureWatcher>
using plugins::collectDataFolders;
using plugins::readTes3Masters;
#include <QDropEvent>
#include <QMimeData>
using fsutils::sanitizeFolderName;

void MainWindow::onRegisterNxmHandler()
{
    // Registering again is idempotent, so the entry does not ask: it registers
    // and reports. Turning the setting on too, or the next launch's re-check
    // would skip the exec-path repair this just did.
    Settings::setRegisterNxmHandler(true);
    if (checkNxmHandlerRegistration())
        ui::info(this, T("nxm_register_title"), T("nxm_register_done"));
}

bool MainWindow::checkNxmHandlerRegistration()
{
    // KDE/KIO needs a per-scheme .protocol file whose `exec=` points at the
    // current binary. If the binary moves (rebuild path, packaging, Flatpak
    // update) a stale `exec=` makes KIO fail "Unknown protocol: nxms" though the
    // file is present. So every launch: rebuild expected content, compare byte-
    // for-byte, rewrite+rebuild-sycoca only on a diff. DO NOT re-add an early-
    // return that skips re-checking exec path - that broke this before.
    // Under AppImage, applicationFilePath() is the per-launch /tmp/.mount_*
    // path, gone by the next nxm:// click. The runtime exports APPIMAGE pointing
    // at the stable .AppImage file - use that so the handler survives launches.
    QString execPath = qEnvironmentVariable("APPIMAGE");
    if (execPath.isEmpty())
        execPath = QCoreApplication::applicationFilePath();

    // Write to both kservices5 and kservices6 - deployments pick one or the
    // other and writing both is harmless.
    const QStringList kserviceDirs = {
        QDir::homePath() + "/.local/share/kservices5",
        QDir::homePath() + "/.local/share/kservices6",
        QDir::homePath() + "/.local/share/kio/protocols",
    };
    // Quoted, because an AppImage lives wherever the user put it and a
    // browser re-download names it "... (1).AppImage". Unquoted, KIO and GIO
    // split the line at the space, the launch fails, and the nxm:// click
    // looks like it did nothing.
    const QString execQuoted = desktopExecQuote(execPath);

    auto protoContent = [&](const QString &scheme) {
        return QString(
            "[Protocol]\n"
            "exec=%1 %u\n"
            "protocol=%2\n"
            "input=none\n"
            "output=none\n"
            "helper=true\n"
            "listing=false\n"
            "reading=false\n"
            "writing=false\n"
            "makedir=false\n"
            "deleting=false\n").arg(execQuoted, scheme);
    };

    // Read a file into a QByteArray, returning an empty array on failure.
    auto readFile = [](const QString &path) -> QByteArray {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return {};
        return f.readAll();
    };
    auto writeFile = [](const QString &path, const QByteArray &bytes) -> bool {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
        return f.write(bytes) == bytes.size();
    };

    bool changed = false;
    for (const QString &scheme : {QStringLiteral("nxm"), QStringLiteral("nxms")}) {
        QByteArray wantBytes = protoContent(scheme).toUtf8();
        for (const QString &dir : kserviceDirs) {
            QString path = dir + "/" + scheme + ".protocol";
            if (readFile(path) != wantBytes) {
                if (writeFile(path, wantBytes)) changed = true;
            }
        }
    }

    // Refresh the .desktop file the same way (checks MimeType includes BOTH
    // nxm and nxms, and that Exec matches the current binary).
    QString appDir = QStandardPaths::writableLocation(
                         QStandardPaths::ApplicationsLocation);
    QString desktopPath = appDir + "/nerevarine_organizer.desktop";
    QByteArray wantDesktop = QString(
        "[Desktop Entry]\n"
        "Name=Nerevarine Organizer\n"
        "Comment=Mod manager for Morrowind / OpenMW\n"
        "Exec=%1 %u\n"
        "Icon=nerevarine_organizer\n"
        "Type=Application\n"
        "Categories=Game;Utility;\n"
        "MimeType=x-scheme-handler/nxm;x-scheme-handler/nxms;\n"
        "StartupWMClass=nerevarine_organizer\n").arg(execQuoted).toUtf8();

    if (readFile(desktopPath) != wantDesktop) {
        if (!writeFile(desktopPath, wantDesktop)) {
            ui::warn(this, T("registration_failed_title"), T("registration_failed_body").arg(desktopPath));
            return false;
        }
        changed = true;
    }

    if (!changed)
        return true; // everything already correct - skip the
                     // expensive xdg-mime / sycoca rebuild

    // -- Re-register the mime type association and refresh the caches ---
    QProcess reg;
    subprocess::applyEnv(reg);
    reg.start("xdg-mime",
        {"default", "nerevarine_organizer.desktop", "x-scheme-handler/nxm"});
    reg.waitForFinished(3000);
    reg.start("xdg-mime",
        {"default", "nerevarine_organizer.desktop", "x-scheme-handler/nxms"});
    reg.waitForFinished(3000);

    subprocess::execute("update-desktop-database", {appDir});

    // Rebuild both sycoca versions (KF5/KF6 coexist mid-transition). Silent
    // failure - missing tool means that KDE version isn't installed here.
    subprocess::execute("kbuildsycoca6", {"--noincremental"});
    subprocess::execute("kbuildsycoca5", {"--noincremental"});

    statusBar()->showMessage(T("status_registered_nxm"), 4000);
    return true;
}

void MainWindow::handleNxmUrl(const QString &url)
{
    auto parsed = parseNxmUrl(url);
    if (!parsed) {
        // Map machine-readable errors back onto the existing i18n bodies.
        // invalid-scheme and invalid-path share the "bad URL" message;
        // invalid-ids gets the dedicated "bad ID" message.
        const QString &reason = parsed.error();
        const QString body = (reason == QStringLiteral("invalid-ids"))
            ? T("nxm_invalid_ids_body").arg(url)
            : T("nxm_invalid_url_body").arg(url);
        ui::warn(this, T("nxm_invalid_url_title"), body);
        return;
    }
    const QString  game    = parsed->game;
    const int      modId   = parsed->modId;
    const qint64   fileId  = parsed->fileId;
    const QString &key     = parsed->key;
    const QString &expires = parsed->expires;

    // Wrong-game check FIRST: the URL names its game, and everything below
    // this line is scoped to the active profile - the forbidden list, the
    // duplicate-row scan, the mods dir. Switching afterwards would leave a
    // Starfield placeholder sitting in the Skyrim list.
    if (!confirmGameForDownload(game)) return;

    // Forbidden mod check - hard block, no install-anyway escape.
    if (!confirmNotForbidden(game, modId)) return;

    // Already-installed guard. Replace: reuse the row (deletes the prior folder
    // via PrevModPath after install). Separate: fresh placeholder, new download
    // lands beside the existing entry. Merge: reuse the row but overlay new
    // files onto the existing folder (MergeTargetPath) instead of deleting.
    //
    // An update the user is fetching by hand (a free account, the link
    // refused, Nexus opened: ModRole::AwaitingUpdateDownload) IS a Replace -
    // asking would only repeat the Update click. WHICH row, when the page has
    // several waiting (a main file and an optional one, both just updated):
    // the one that was waiting for THIS file (AwaitingFileId, recorded when
    // its link was refused). Matching by page alone put Tamriel Rebuilt's
    // music file into the main row and purged the main's folder as the old
    // version. A lone waiting row with nothing recorded still counts; more
    // than one with no file match goes through the question, which names them.
    ModRow awaited      = nullptr;
    ModRow soleAwaiting = nullptr;
    int    awaitingRows = 0;
    for (int i = 0; i < m_modList->count() && !awaited; ++i) {
        ModRow it = m_modList->item(i);
        if (!mod_row::isMod(it)) continue;
        if (!mod_row::isInstalled(it)) continue;
        if (!it->data(ModRole::AwaitingUpdateDownload).toBool()) continue;
        const auto ref = parseNexusModUrl(it->data(ModRole::NexusUrl).toString());
        if (!ref || ref->modId != modId
            || ref->game.compare(game, Qt::CaseInsensitive) != 0) continue;
        ++awaitingRows;
        soleAwaiting = it;
        if (it->data(ModRole::AwaitingFileId).toLongLong() == qint64(fileId))
            awaited = it;
    }
    if (!awaited && awaitingRows == 1) awaited = soleAwaiting;
    if (awaited) {
        awaited->setData(ModRole::AwaitingUpdateDownload, QVariant());
        awaited->setData(ModRole::AwaitingFileId, QVariant());
    }
    int        chosenRow = -1;
    const auto reinstallChoice =
        awaited ? ReinstallChoice::Replace
                : confirmReinstallIfInstalled(game, modId, nullptr, true, &chosenRow);
    if (reinstallChoice == ReinstallChoice::Cancel) return;
    const bool forceSeparate = (reinstallChoice == ReinstallChoice::Separate);
    const bool forceMerge    = (reinstallChoice == ReinstallChoice::Merge);

    if (m_apiKey.isEmpty()) {
        ui::info(this, T("nxm_api_key_required_title"), T("nxm_api_key_required_body"));
        onSetApiKey();
        if (m_apiKey.isEmpty()) return;
    }

    raise();
    activateWindow();
    statusBar()->showMessage(
        T("status_fetching_download").arg(modId).arg(fileId));

    // Reuse an existing row for this mod to avoid a duplicate. Match by
    // game + modId from the stored NexusUrl. Pending placeholders (status=0,
    // e.g. MO2 import or an unfinished download) always qualify - same in-flight
    // slot. Installed rows (status=1) qualify only on Replace; Separate forces a
    // fresh placeholder so the download lands beside the existing entry.
    QString nexusPageUrl = nexusModUrl(game, modId);
    ModRow placeholder = nullptr;
    ModRow installedMatch = nullptr;
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow it = m_modList->item(i);
        if (!mod_row::isMod(it)) continue;
        const InstallStatus status = mod_row::installStatusOf(it);
        if (status != InstallStatus::NotInstalled && status != InstallStatus::Installed) continue;
        const QString storedUrl = it->data(ModRole::NexusUrl).toString();
        if (storedUrl.isEmpty()) continue;
        const auto ref = parseNexusModUrl(storedUrl);
        if (!ref || ref->modId != modId) continue;
        if (ref->game.compare(game, Qt::CaseInsensitive) != 0) continue;
        if (status == InstallStatus::NotInstalled) { placeholder = it; break; }
        if (!installedMatch) installedMatch = it;
    }
    // The row the answer was about beats "the first installed one": the
    // waiting row matched by file, else the row picked in the question.
    if (awaited)
        installedMatch = awaited;
    else if (chosenRow >= 0)
        installedMatch = m_modList->item(chosenRow);
    if (!placeholder && !forceSeparate) placeholder = installedMatch;
    // An awaited update goes into its own row even when a pending placeholder
    // of the same page exists - that one is some other file's slot.
    if (awaited) placeholder = awaited;
    // Merge always targets the installed row; a pending download placeholder
    // for the same modId (if any) has nothing to merge into.
    if (forceMerge && installedMatch) placeholder = installedMatch;

    if (placeholder) {
        // For an installed match, decide what happens to the current folder.
        if (placeholder == installedMatch) {
            const QString currentPath = placeholder->data(ModRole::ModPath).toString();
            if (forceMerge) {
                // Merge: keep the folder, overlay new files (last-writer-wins).
                // prepareMerge hands this to the install job once the
                // archive extracts.
                if (!currentPath.isEmpty())
                    placeholder->setData(ModRole::MergeTargetPath, currentPath);
            } else if (!currentPath.isEmpty()
                       && placeholder->data(ModRole::PrevModPath).toString().isEmpty()) {
                // Replace: stash the folder so addModFromPath can purge it once
                // the install lands. Skip if a prev-path is already stashed
                // (rare double-fire) so we don't lose the original.
                placeholder->setData(ModRole::PrevModPath, currentPath);
            }
        }
        placeholder->setText(QString("⠋ %1 (mod %2)").arg(T("status_installing_label")).arg(modId));
        mod_row::setInstallStatus(placeholder, InstallStatus::Installing);
        placeholder_state::setBusyFlags(placeholder);
    } else {
        ModEntry ph = ModEntry::named(
            QString("⠋ %1 (mod %2)").arg(T("status_installing_label")).arg(modId));
        ph.installStatus = int(InstallStatus::Installing);
        ph.nexusUrl      = nexusPageUrl;
        ph.dateAdded     = QDateTime::currentDateTime();
        ph.checked       = true;
        placeholder_state::setBusyFlags(ph);
        placeholder = m_modList->addItem(ph);
    }
    // Which file this is, committed to the row once the install lands
    // (ModRole::PendingFileId). Not for a Merge: that row still holds the file
    // it was installed from, and an add-on overlaid on it does not replace it.
    placeholder->setData(ModRole::PendingFileId,
                         forceMerge ? QVariant() : QVariant::fromValue(qint64(fileId)));
    m_modList->scrollToItem(placeholder);
    saveModList(); // persist URL immediately so it survives a crash or cancel

    // Title fetch in parallel - arrives before the download finishes; the FOMOD
    // path uses it to name the installed folder.
    fetchNexusTitle(game, modId, placeholder);

    // Pull md5 + size_in_bytes from files.json for post-download verification.
    // Runs alongside fetchDownloadLink; only consulted at finish-time.
    m_nexusCtl->fetchExpectedChecksum(mod_row::rowId(placeholder), game, modId, fileId);

    // A cancelled install leaves its archive on disk (mainwindow_install.cpp).
    // Catching it HERE rather than in the download queue is what saves a free
    // account the whole nxm round trip through the browser - by the time the
    // queue sees a filename, that has already been paid.
    const QString kept = placeholder->data(ModRole::PendingArchive).toString();
    if (!kept.isEmpty() && QFileInfo(kept).isFile()) {
        placeholder->setData(ModRole::PendingArchive, QVariant());
        placeholder->setData(ModRole::DownloadProgress, -1);
        statusBar()->showMessage(
            T("status_reusing_archive").arg(QFileInfo(kept).fileName()), 4000);
        (void)verifyAndExtract(kept, placeholder);
        return;
    }

    m_downloadQueue->fetchDownloadLink(game, modId, fileId, key, expires,
                                       mod_row::rowId(placeholder));
}

void MainWindow::setupDownloadQueue()
{
    m_downloadQueue = new DownloadQueue(m_modList, m_net, m_nexus, this, this);
    // The queue names rows by id; a row parked across a profile switch is
    // still being installed, so the lookup covers those too.
    m_downloadQueue->setRowResolver([this](const QUuid &row) { return rowById(row); });

    // Adapter lambda: verifyAndExtract is [[nodiscard]], so the PMF connect form
    // would warn. It already logs + shows a status on failure, so discard here.
    connect(m_downloadQueue, &DownloadQueue::extractionRequested, this,
            [this](const QString &archivePath, const QUuid &row) {
                // The download outlived its row (removed, or the list cleared):
                // the archive stays on disk, there is nothing to attach it to.
                if (ModRow item = replyRow(row, "download finished"))
                    (void)verifyAndExtract(archivePath, item);
            });
    connect(m_downloadQueue, &DownloadQueue::saveRequested,
            this, &MainWindow::saveModList);
    connect(m_downloadQueue, &DownloadQueue::statusMessage,
            this, [this](const QString &msg, int t){
                statusBar()->showMessage(msg, t);
            });
    // 401 on a download-link request means the apikey is bad/expired (not a
    // premium wall). Offer to open the key dialog instead of the "need Premium"
    // loop the user would otherwise be stuck in.
    connect(m_downloadQueue, &DownloadQueue::apiKeyRejected, this, [this]{
        if (ui::confirm(this, T("api_key_invalid_title"), T("api_key_invalid_body")))
            onSetApiKey();
    });

    m_downloadQueue->setModsDir(m_modsDir);
    // Persist download-integrity diagnostics to a writable file so a corrupt-
    // download recurrence is inspectable (qWarning only hits stderr, which an
    // AppImage/desktop launch discards).
    m_downloadQueue->setDiagLogPath(
        resolveUserStatePath(QStringLiteral("download_diag.log")));

    QAction *toggleAct = m_downloadQueue->setup(this);

    // The visibility toggle joins the View menu, above its last separator. By
    // pointer: this used to find the Settings menu by matching its title text,
    // which no translation of that title is obliged to satisfy.
    if (m_viewMenu) m_viewMenu->insertAction(m_viewMenuTail, toggleAct);
}

void MainWindow::fetchNexusTitle(const QString &game, int modId, ModRow item,
                                  bool setAsCustomName)
{
    // The "also promote the name to CustomName / item text" flag is a
    // UI-policy decision at call time.  Record the intent for this row
    // and let the controller emit back with just (row, name); the
    // titleFetched slot consults the set.
    const QUuid row = mod_row::rowId(item);
    if (setAsCustomName)
        m_titleSetsCustomName.insert(row);
    m_nexusCtl->fetchModTitle(row, game, modId);
}

void MainWindow::onDependenciesScanned(const QUuid &rowKey,
                                       const QString &game, int modId,
                                       const QString &title,
                                       const QStringList &presentDeps,
                                       const QList<int> &missing,
                                       const QList<deps::ClassifiedDep> &classified,
                                       int gameIdNumeric)
{
    ModRow item = replyRow(rowKey, "dependency scan");
    if (!item) return;
    // Cache the Nexus mod-page title for later use (e.g. naming a FOMOD
    // install's output folder something meaningful instead of "fomod_install").
    if (!title.isEmpty())
        item->setData(ModRole::NexusTitle, title);

    // Record which installed mods this one depends on - and, now, which of
    // them the mod page only suggested.
    //
    // The classifier has always read the author's requirement note and
    // description headings well enough to tell "Hard Requirement. Necessary
    // for X" from an optional one; that answer was then thrown away here and
    // every hit written as an equal-weight requirement. So a mod listing
    // Base Object Swapper as optional raised a warning on the row and before
    // every launch.
    //
    // Unclassified stays HARD on purpose. "The page did not say" must not
    // quietly demote something the user actually needs; they can mark it
    // down themselves in Edit mod, which is the authority here.
    if (!presentDeps.isEmpty()) {
        QStringList optional;
        for (const deps::ClassifiedDep &d : classified) {
            if (d.cls != deps::DepClass::Optional) continue;
            if (d.installedUrl.isEmpty()) continue;
            if (!presentDeps.contains(d.installedUrl)) continue;
            if (!optional.contains(d.installedUrl)) optional << d.installedUrl;
        }
        item->setData(ModRole::DependsOn,    presentDeps);
        item->setData(ModRole::OptionalDeps, optional);
    }

    statusBar()->clearMessage();

    if (missing.isEmpty()) {
        fetchModFiles(game, modId, item);
        return;
    }

    // Custom dialog: one row per missing mod with a human-readable name + a
    // "Visit" button.  The previous QMessageBox::setDetailedText approach
    // dumped raw URLs, which forced the user to copy-paste each one into a
    // browser to find out what was being flagged.
    QDialog box(this);
    box.setWindowTitle(T("deps_warn_title"));
    box.setMinimumWidth(520);
    auto *v = new QVBoxLayout(&box);

    // The description's own structure, when it has one: the mod page writes
    // its links in sections, and a handful of hard requirements deserve to be
    // read differently from thirty patch targets. No hard link found means
    // the author kept no such section the API can see (the Nexus requirements
    // TABLE is not in the v1 API), and the dialog stays the flat list it was.
    // The gate is "did the author say ANYTHING", not "is something
    // mandatory". Necessity - Nexus Essentials Merged lists seven entries and
    // marks every one soft ("soft requirement", "patch available"); an
    // anyHard test threw all seven away and showed 158 undifferentiated
    // links - the case that most deserves the split, since 151 of them are
    // then nobody's problem.
    int hardCount = 0, optCount = 0, otherCount = 0;
    for (const auto &d : classified) {
        switch (d.cls) {
        case deps::DepClass::Hard:     ++hardCount;  break;
        case deps::DepClass::Optional: ++optCount;   break;
        default:                       ++otherCount; break;
        }
    }
    const bool anyClassified = (hardCount + optCount) > 0;

    auto *header = new QLabel(
        anyClassified ? T("deps_warn_body_classified")
                            .arg(hardCount).arg(optCount).arg(otherCount)
                      : T("deps_warn_body").arg(missing.size()),
        &box);
    header->setWordWrap(true);
    v->addWidget(header);

    // Rows go into a scroll area so long lists don't overflow the screen.
    auto *scrollContainer = new QWidget;
    auto *scrollLayout    = new QVBoxLayout(scrollContainer);
    scrollLayout->setContentsMargins(0, 0, 0, 0);
    scrollLayout->setSpacing(2);

    // Names and notes the authored requirements table already supplied, so a
    // row it covers needs no network fetch and can show the author's own
    // wording in its tooltip.
    QHash<int, QPair<QString, QString>> tableText;   // id -> (name, note)
    for (const auto &d : classified)
        if (!d.name.isEmpty()) tableText.insert(d.modId, {d.name, d.note});

    // Rows still needing a name, filled in by one batched request once the
    // list is built. QPointer because the dialog can be dismissed before the
    // reply lands, and a raw QLabel* would dangle.
    QHash<int, QPointer<QLabel>> pending;

    // A missing mod's row: named label + Visit. Shared by both the
    // sectioned and the flat layout, so the two cannot drift. The name comes
    // from the table when it has one; otherwise the async fetch fills it in.
    const auto addMissingRow = [&](int id) {
        const QString depUrl = nexusModUrl(game, id);
        const auto    known  = tableText.constFind(id);

        auto *row = new QWidget(scrollContainer);
        auto *h   = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);

        auto *nameLbl = new QLabel(known != tableText.constEnd()
                                       ? known->first
                                       : T("deps_warn_loading_name").arg(id),
                                   row);
        nameLbl->setToolTip(known != tableText.constEnd()
                                && !known->second.isEmpty()
                            ? depUrl + QStringLiteral("\n\n") + known->second
                            : depUrl);
        nameLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        h->addWidget(nameLbl, 1);

        auto *visitBtn = new QPushButton(T("deps_warn_visit"), row);
        connect(visitBtn, &QPushButton::clicked, this,
                [depUrl] { QDesktopServices::openUrl(QUrl(depUrl)); });
        h->addWidget(visitBtn);

        scrollLayout->addWidget(row);

        // The table already named it - nothing to fetch.
        if (known != tableText.constEnd()) return;
        // Otherwise it joins the batch below. One request names them all;
        // asking v1 per row cost 158 calls to open this dialog on a
        // link-heavy mod, against a non-premium allowance of about a hundred
        // an hour.
        pending.insert(id, nameLbl);
    };

    if (!anyClassified) {
        for (int id : missing) addMissingRow(id);
    } else {
        // An installed link's row: green tick and the modlist's own name for
        // it - no fetch, the answer is already in the list.
        const auto installedName = [this](const QString &url) {
            const QString key = deps::urlKey(url);
            const QList<ModEntry> modRows = m_model.all();
            for (int i = 0; i < modRows.size(); ++i) {
                const ModEntry &it = modRows.at(i);
                if (!it.isMod())
                    continue;
                if (deps::urlKey(it.nexusUrl) == key) {
                    return it.customName.isEmpty() ? it.displayName : it.customName;
                }
            }
            return url;
        };
        const auto addInstalledRow = [&](const deps::ClassifiedDep &d) {
            auto *lbl = new QLabel(
                QStringLiteral("\u2705 ") + installedName(d.installedUrl)
                    + QStringLiteral(" \u2014 ") + T("deps_warn_installed"),
                scrollContainer);
            lbl->setToolTip(d.note.isEmpty()
                                ? d.installedUrl
                                : d.installedUrl + QStringLiteral("\n\n") + d.note);
            lbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
            scrollLayout->addWidget(lbl);
        };
        const auto addSectionHeader = [&](const QString &text) {
            auto *lbl = new QLabel(text, scrollContainer);
            QFont f = lbl->font();
            f.setBold(true);
            lbl->setFont(f);
            lbl->setContentsMargins(0, 6, 0, 2);
            scrollLayout->addWidget(lbl);
        };
        // Missing first in each section - they are the action items - then
        // the installed ones, ticked, so "which of these do I already have"
        // is answered instead of left as homework.
        const auto addSection = [&](deps::DepClass wanted) {
            for (const auto &d : classified)
                if (d.cls == wanted && !d.installed) addMissingRow(d.modId);
            for (const auto &d : classified)
                if (d.cls == wanted && d.installed)  addInstalledRow(d);
        };
        // Three sections, because "the author called this optional" and "the
        // description merely links it" are different facts and lumping them
        // together wastes the only classification there is. Each appears only
        // if it has rows, so a page with nothing but hard requirements shows
        // one heading, not three.
        if (hardCount > 0) {
            addSectionHeader(T("deps_warn_hard_header"));
            addSection(deps::DepClass::Hard);
        }
        if (optCount > 0) {
            addSectionHeader(T("deps_warn_opt_header"));
            addSection(deps::DepClass::Optional);
        }
        if (otherCount > 0) {
            addSectionHeader(T("deps_warn_other_header"));
            addSection(deps::DepClass::Unclassified);
        }
    }
    scrollLayout->addStretch();

    // One request for every name the table did not supply. v2 answers them
    // together; anything it misses falls back to the old per-mod v1 call, so
    // a failure here costs nothing but the speed.
    if (!pending.isEmpty()) {
        const QList<int> want = pending.keys();
        const int numericGame = gameIdNumeric;
        QPointer<QDialog> safeBox(&box);
        const auto fallbackName = [this, game](int id, QPointer<QLabel> lbl) {
            if (!lbl) return;
            QNetworkReply *nrep = m_nexus->requestModInfo(game, id);
            connect(nrep, &QNetworkReply::finished, this, [nrep, lbl, id]() {
                nrep->deleteLater();
                if (!lbl) return;
                QString name;
                if (nrep->error() == QNetworkReply::NoError) {
                    const auto info = NexusClient::parseModInfo(nrep->readAll());
                    if (info) name = info->name;
                }
                lbl->setText(name.isEmpty() ? QString("Mod #%1").arg(id) : name);
            });
        };

        if (numericGame > 0) {
            // One request per page-sized chunk. The server answers at most 80
            // ids per page and only 20 unless asked, so a single request for
            // 158 named 20 rows and left 138 to the per-row fallback - which
            // was the very burst this exists to avoid. Each reply resolves
            // only its own chunk, so one failing chunk falls back alone.
            for (const QList<int> &chunk : NexusClient::chunkForV2(want)) {
                QNetworkReply *rep = m_nexus->requestModNames(numericGame, chunk);
                connect(rep, &QNetworkReply::finished, this,
                        [rep, chunk, pending, safeBox, fallbackName]() {
                    rep->deleteLater();
                    if (!safeBox) return;          // dialog already dismissed
                    const QHash<int, QString> names =
                        rep->error() == QNetworkReply::NoError
                            ? NexusClient::parseModNames(rep->readAll())
                            : QHash<int, QString>{};
                    for (int id : chunk) {
                        const QPointer<QLabel> lbl = pending.value(id);
                        if (!lbl) continue;
                        const auto hit = names.constFind(id);
                        if (hit != names.constEnd()) lbl->setText(*hit);
                        else                         fallbackName(id, lbl);
                    }
                });
            }
        } else {
            // No numeric game id on this row - nothing to batch with, so the
            // old path names every row individually.
            for (auto it = pending.cbegin(); it != pending.cend(); ++it)
                fallbackName(it.key(), it.value());
        }
    }

    auto *scrollArea = new QScrollArea(&box);
    scrollArea->setWidget(scrollContainer);
    scrollArea->setWidgetResizable(true);
    // Long mod names used to widen the rows until the Visit buttons sat off
    // the right edge, reachable only by scrolling sideways. The names elide
    // instead, as the file picker below already does.
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->setFrameShape(QFrame::StyledPanel);
    scrollArea->setMaximumHeight(320);
    v->addWidget(scrollArea, 1);

    auto *btns = new QDialogButtonBox(&box);
    btns->addButton(T("deps_install_anyway"), QDialogButtonBox::AcceptRole);
    btns->addButton(QDialogButtonBox::Cancel);
    connect(btns, &QDialogButtonBox::accepted, &box, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &box, &QDialog::reject);
    v->addWidget(btns);

    const bool install = (box.exec() == QDialog::Accepted);
    item = replyRow(rowKey, "dependency dialog");
    if (!item) return;
    if (install)
        fetchModFiles(game, modId, item);
}

// The wording for a file_pick verdict. Kept here, and kept literal: the
// parity check reads T("...") out of the source, so a key assembled at
// runtime would be reported as dead for as long as it exists.

// The mark for the row that matches this machine. Drawn, and drawn at the
// front: as a "✅" on the end of the label it sat past the right edge of a
// list too narrow to show it, so the one thing the row existed to say was the
// one thing not on screen. Every row in the list gets a pixmap of the same
// size, blank where there is nothing to mark, so the names stay lined up.
static QIcon storeMatchIcon(bool matches)
{
    const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
    QPixmap pm(qRound(16 * dpr), qRound(16 * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    if (!matches) return QIcon(pm);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    // The same green the mod list uses for "this one wins", light and dark.
    p.setPen(QPen(theme::backgroundIsDark(Settings::uiDarkMode())
                      ? QColor(120, 225, 145) : QColor(46, 160, 67),
                  2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(QPolygonF({ QPointF(2.5, 8.5), QPointF(6.5, 12.5),
                               QPointF(13.5, 3.5) }));
    return QIcon(pm);
}

static QString filePickBadge(const file_pick::Note &n)
{
    // Which shop a build is for comes before what kind of file it is. On a
    // page that ships one build per store that is the whole question, and
    // "main download" is precisely the label that walks people into the
    // wrong one. Which of them is YOURS is the green tick, not more words.
    if (n.store != game_store::Store::Unknown)
        return T("file_pick_badge_store").arg(game_store::name(n.store));
    switch (n.kind) {
    case file_pick::Kind::Base:  return T("file_pick_badge_base");
    case file_pick::Kind::AddOn: return T("file_pick_badge_addon");
    case file_pick::Kind::Patch: return T("file_pick_badge_patch");
    case file_pick::Kind::Old:   return T("file_pick_badge_old");
    default: return {};
    }
}

static QString filePickDetail(const file_pick::Note &n, game_store::Store installed)
{
    if (n.store != game_store::Store::Unknown) {
        const QString build = game_store::name(n.store);
        if (installed == game_store::Store::Unknown)
            return T("file_pick_detail_store_unknown").arg(build);
        if (n.store == installed)
            return T("file_pick_detail_store_match").arg(build);
        return T("file_pick_detail_store_other")
                   .arg(build, game_store::name(installed));
    }
    switch (n.kind) {
    case file_pick::Kind::Base:     return T("file_pick_detail_base");
    case file_pick::Kind::AddOn:    return T("file_pick_detail_addon").arg(n.detailArg);
    case file_pick::Kind::Main:     return T("file_pick_detail_main");
    case file_pick::Kind::Optional: return T("file_pick_detail_optional");
    case file_pick::Kind::Old:      return T("file_pick_detail_old");
    case file_pick::Kind::Other:    return T("file_pick_detail_other");
    case file_pick::Kind::Patch:
        // Naming the file it patches is the difference between "you need
        // something else too" and knowing which something.
        return n.goesOn >= 0 ? T("file_pick_detail_patch_for").arg(n.detailArg)
                             : T("file_pick_detail_patch");
    }
    return {};
}

void MainWindow::onFileListFetched(const QUuid &rowKey,
                                   const QString &game, int modId,
                                   const QList<NexusClient::FileEntry> &allFiles)
{
    ModRow item = replyRow(rowKey, "file list");
    if (!item) return;
    const bool autoPickMain = m_autoPickMainItems.remove(rowKey);

    // Prefer MAIN + UPDATE files; fall back to everything if none found.
    QList<NexusClient::FileEntry> files;
    for (const auto &f : allFiles)
        if (f.category == "MAIN" || f.category == "UPDATE") files.append(f);
    if (files.isEmpty()) files = allFiles;

    if (files.isEmpty()) {
        // Nothing to download, so nothing changed: an update is still the
        // installed mod it was. A batch says so in its note, not a box a mod.
        if (autoPickMain) {
            abandonBatchedUpdate(item, UpdateOutcome::Failed);
            return;
        }
        restoreAbandonedRow(item);
        ui::info(this, T("install_pick_file_title"), T("install_no_files"));
        statusBar()->clearMessage();
        return;
    }

    auto stashChecksum = [](ModRow ph, const NexusClient::FileEntry &f) {
        if (!f.fileName.isEmpty()) ph->setData(ModRole::NexusFileName, f.fileName);
        if (!f.md5.isEmpty())  ph->setData(ModRole::ExpectedMd5,  f.md5);
        if (f.sizeBytes > 0)   ph->setData(ModRole::ExpectedSize, f.sizeBytes);
        // Which file these describe: a free account that ends up fetching
        // another file from the website must not be judged by this one.
        ph->setData(ModRole::ExpectedFileId, QVariant::fromValue(qint64(f.fileId)));
    };

    // Engine-aware default: Nexus mods often ship parallel MWSE/MGE XE and
    // OpenMW variants of the same file.  When the active profile is OpenMW
    // (our "morrowind" profile id), prefer files whose name advertises
    // OpenMW compatibility and avoid ones that advertise MWSE/MGE XE, so
    // the picker and "Update All" don't quietly pick an MWSE build for an
    // OpenMW user.  Non-morrowind profiles score everything equally.
    auto scoreForProfile = [this](const NexusClient::FileEntry &f) -> int {
        if (m_profiles->isEmpty() || currentProfile().id != "morrowind") return 0;
        const QString n = f.name.toLower();
        const bool openmw = n.contains("openmw");
        const bool mwse   = n.contains("mwse");
        const bool mge    = n.contains("mge xe") || n.contains("mgexe");
        if (openmw && !mwse && !mge) return 2;   // clearly OpenMW
        if (mwse || mge)             return -1;  // clearly MWSE/MGE → deprioritize
        return 1;                                // engine-neutral
    };

    // What each file on the page actually is - the mod, a second download
    // alongside it, or a patch that is not a whole mod at all. Pure and
    // tested in file_pick; this end only renders it and asks it for the
    // opening selection.
    QList<file_pick::FileInfo> picks;
    QList<int>                 scores;
    picks.reserve(files.size());
    scores.reserve(files.size());
    for (const auto &f : files) {
        file_pick::FileInfo p;
        p.name        = f.name;
        p.version     = f.version;
        p.category    = f.category;
        p.description = f.description;
        p.sizeBytes   = f.sizeBytes;
        p.isPrimary   = f.isPrimary;
        picks.append(p);
        scores.append(scoreForProfile(f));
    }
    const QList<file_pick::Note> notes = file_pick::describe(picks);

    // Which shop this copy of the game came from, asked only when the page
    // actually offers a build per store. The answer costs a read of Heroic's
    // install list and a look at the game folder, and "Update All" comes
    // through here once per mod, so a page without the choice never pays it.
    game_store::Store installedStore = game_store::Store::Unknown;
    for (const auto &n : notes) {
        if (n.store == game_store::Store::Unknown) continue;
        if (!m_profiles->isEmpty())
            installedStore = GameProfileRegistry::detectStore(currentProfile().id);
        break;
    }

    int bestIdx = file_pick::defaultIndex(picks, notes, scores, installedStore);

    // Dependency-variant recommendation.  Some Morrowind mods ship parallel
    // MAIN files for "OAAB" (uses OAAB Data assets) vs "No OAAB" - e.g. Sixth
    // House Minor Bases Refit.  When the picker holds such a pair, recommend
    // and default-select the build matching the modlist: the OAAB build when
    // OAAB Data (Nexus mod 49042) is installed, else the No-OAAB build - while
    // leaving the other freely selectable.  Folded into bestIdx so the
    // no-picker / "Update All" path auto-picks the right variant too.
    int     recommendIdx = -1;
    QString recommendNote;
    {
        using install_layout::OaabVariant;
        QList<OaabVariant> variants;
        variants.reserve(files.size());
        bool hasOaab = false, hasNoOaab = false;
        for (const auto &f : files) {
            const OaabVariant v = install_layout::classifyOaabVariant(f.name);
            variants.append(v);
            if (v == OaabVariant::NoOaab)         hasNoOaab = true;
            else if (v == OaabVariant::NeedsOaab) hasOaab   = true;
        }
        if (hasOaab && hasNoOaab) {
            const bool oaabPresent =
                m_model.findInstalledByModId(game, 49042) >= 0;
            const OaabVariant want =
                oaabPresent ? OaabVariant::NeedsOaab : OaabVariant::NoOaab;
            // Among the wanted variant, keep the engine-best file (handles a
            // mod that also forks OpenMW/MWSE builds within each variant).
            for (int i = 0; i < files.size(); ++i) {
                if (variants[i] != want) continue;
                if (recommendIdx < 0
                    || scoreForProfile(files[i]) > scoreForProfile(files[recommendIdx]))
                    recommendIdx = i;
            }
            if (recommendIdx >= 0) {
                bestIdx = recommendIdx;
                recommendNote = QStringLiteral("  ")
                    + (oaabPresent ? T("install_pick_recommended_oaab")
                                   : T("install_pick_recommended_no_oaab"));
            }
        }
    }

    // Runtime-variant recommendation, same shape as the OAAB one above. A
    // Skyrim mod page routinely carries one file per game version - Scrambled
    // Bugs ships an Anniversary Edition build and a Special Edition one - and
    // the wrong build is an SKSE plugin that silently refuses to load; a
    // Fallout 4 page now carries one per build (OG, NG, AE). The FOMOD wizard
    // asks fomod::chooseRuntimeOption the same question, so the page and the
    // installer cannot disagree. Only a page that offers runtimes at all gets
    // an answer, so a single unmarked file never draws a recommendation.
    {
        const QString gid =
            m_profiles->isEmpty() ? QString() : currentProfile().id;
        QStringList names;
        names.reserve(files.size());
        for (const auto &f : files) names << f.name;
        const auto choice = fomod::chooseRuntimeOption(
            names, gid, m_deployFlow->gameRuntimeProbe().game);
        if (choice.pick >= 0) {
            bestIdx       = choice.pick;
            recommendIdx  = choice.pick;
            recommendNote = QStringLiteral("  ")
                          + T("install_pick_recommended_runtime");
        }
    }

    // Single main file - skip the picker.  Batch-update flow passes
    // autoPickMain=true to skip the picker even with multiple files, since
    // iterating 20 pickers for "Update All" is worse UX than one choice made
    // here.  A single file takes the engine-scored best match rather than
    // files.first(); a batch update takes the file that replaces the row's
    // own, which for a row on a 4K or Lite build, or the optional row of a
    // page, is not the page's default at all - and when the page cannot say
    // which that is, the row is left for the picker instead of guessed at.
    if (files.size() == 1 || autoPickMain) {
        const NexusClient::FileEntry *chosen = &files.at(bestIdx);
        if (autoPickMain) {
            chosen = updatePick(item, game, modId, allFiles, *chosen,
                                files.size() == 1 || recommendIdx >= 0);
            if (!chosen) return;
        }
        const auto &f = *chosen;
        prepareItemForInstall(item);
        item->setData(ModRole::PendingFileId, QVariant::fromValue(qint64(f.fileId)));
        stashChecksum(item, f);
        autoLinkSameModpage(item, f.category);
        m_downloadQueue->fetchDownloadLink(game, modId, f.fileId, "", "", rowKey);
        return;
    }

    // Multiple files - show picker dialog.
    QDialog dlg(this);
    dlg.setWindowTitle(T("install_pick_file_title"));
    // Wide enough for a file name plus what the row says about it; the rows
    // on the SKSE page ran past 540 and took the verdict off screen with them.
    dlg.setMinimumWidth(720);
    auto *layout = new QVBoxLayout(&dlg);
    // Draining a queue of these: say where you are in it, or several dialogs
    // in a row look like one that will not go away.
    if (m_pickTotal > 1)
        layout->addWidget(new QLabel(T("file_pick_queue_position")
                                         .arg(m_pickServed).arg(m_pickTotal)));
    layout->addWidget(new QLabel(T("install_pick_file_label")));

    auto *fileList = new QListWidget(&dlg);
    // Names on this page run long. Left to itself the list grows a horizontal
    // scrollbar and hides the end of every row off the right edge; eliding
    // keeps the row inside the dialog, and the whole of it stays readable in
    // the tooltip and in the panel below.
    fileList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    fileList->setTextElideMode(Qt::ElideRight);

    // Only mark rows when there is a match to mark: a blank icon column on a
    // page that has nothing to say about stores is just an indent.
    bool markStores = false;
    for (const auto &n : notes)
        markStores |= (n.store != game_store::Store::Unknown
                       && n.store == installedStore);

    for (int i = 0; i < files.size(); ++i) {
        const auto &f = files[i];
        const double mb = f.sizeKb / 1024.0;
        QString label = QString("%1  [v%2]  %3  -  %4 MB")
                            .arg(f.name, f.version, f.category)
                            .arg(mb, 0, 'f', 1);
        // A few words on the row saying which of these the file is; the full
        // sentence waits in the panel for whichever row is selected.
        const QString badge = filePickBadge(notes[i]);
        if (!badge.isEmpty()) label += QStringLiteral("  - ") + badge;
        if (i == recommendIdx) label += recommendNote;
        auto *li = new QListWidgetItem(label, fileList);
        if (markStores)
            li->setIcon(storeMatchIcon(notes[i].store == installedStore));
        // Whatever the width elides away is still one hover from view.
        li->setToolTip(label + QStringLiteral("\n\n")
                       + filePickDetail(notes[i], installedStore));
        li->setData(Qt::UserRole,       f.fileId);
        li->setData(Qt::UserRole + 1,   f.md5);
        li->setData(Qt::UserRole + 2,   f.sizeBytes);
        li->setData(Qt::UserRole + 3,   f.category);
    }

    // The explanation the picker never had. Rafael's Shader Pack offers a
    // 22 MB main file, a 2 MB add-on and a patch for the add-on, under three
    // bare filenames - there was no way to tell from this dialog which was
    // which, or that one of them installs a fragment of a mod on its own.
    auto *whatBox = new QGroupBox(T("file_pick_panel_title"), &dlg);
    auto *whatLay = new QVBoxLayout(whatBox);
    auto *whatLbl = new QLabel(whatBox);
    whatLbl->setWordWrap(true);
    whatLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    whatLbl->setMinimumHeight(72);
    whatLbl->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    whatLay->addWidget(whatLbl);

    connect(fileList, &QListWidget::currentRowChanged, whatLbl,
            [whatLbl, &notes, &files, installedStore](int row) {
        if (row < 0 || row >= notes.size()) { whatLbl->clear(); return; }
        QString text = filePickDetail(notes[row], installedStore);
        // The author's own words beat anything inferred from a category, so
        // they go last, where they read as the final say.
        const QString says = file_pick::plainDescription(files[row].description);
        if (!says.isEmpty())
            text += QStringLiteral("\n\n") + T("file_pick_author_note")
                  + QLatin1Char(' ') + says;
        whatLbl->setText(text);
    });
    fileList->setCurrentRow(bestIdx);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    // A way out of a long queue that is not "cancel this one" N times.
    if (m_pickTotal > 1 && !m_pickQueue.isEmpty()) {
        QPushButton *skipAll = buttons->addButton(T("file_pick_skip_rest"),
                                                  QDialogButtonBox::DestructiveRole);
        connect(skipAll, &QPushButton::clicked, &dlg, [this, &dlg] {
            m_pickSkipRest = true;
            dlg.reject();
        });
    }
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(fileList, &QListWidget::itemDoubleClicked, &dlg, &QDialog::accept);
    layout->addWidget(fileList);
    layout->addWidget(whatBox);
    layout->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted) {
        statusBar()->clearMessage();
        // Cancelled before any download: the update arrow's row is the mod
        // it was. The row may have gone while the picker was open.
        ModRow back = replyRow(rowKey, "file picker");
        restoreAbandonedRow(back);
        // Turned down. The arrow stays so it can still be updated by hand,
        // but the toolbar stops counting it - otherwise the count falls to
        // zero on its own, the button reads "Check Updates" again, and the
        // next click spends a request per installed mod instead of retrying.
        if (back && back->data(ModRole::UpdateAvailable).toBool()) {
            back->setData(ModRole::UpdateDeferred, true);
            noteUpdateOutcome(back, UpdateOutcome::NeedsPick);
        }
        return;
    }

    auto *sel = fileList->currentItem();
    if (!sel) return;
    item = replyRow(rowKey, "file picker");
    if (!item) return;
    const qint64  fileId = sel->data(Qt::UserRole).toLongLong();
    const QString md5    = sel->data(Qt::UserRole + 1).toString();
    const qint64  sz     = sel->data(Qt::UserRole + 2).toLongLong();
    const QString cat    = sel->data(Qt::UserRole + 3).toString();
    prepareItemForInstall(item);
    item->setData(ModRole::PendingFileId, QVariant::fromValue(qint64(fileId)));
    if (!md5.isEmpty()) item->setData(ModRole::ExpectedMd5,  md5);
    if (sz > 0)         item->setData(ModRole::ExpectedSize, sz);
    item->setData(ModRole::ExpectedFileId, QVariant::fromValue(qint64(fileId)));
    autoLinkSameModpage(item, cat);
    // Chosen from a drained batch, so the batch's tally should say so - this
    // is the one the auto-pick could not answer for, now answered.
    if (m_pickDraining) noteUpdateOutcome(item, UpdateOutcome::Started);
    m_downloadQueue->fetchDownloadLink(game, modId, fileId, "", "", rowKey);
}

void MainWindow::onSetApiKey()
{
    bool ok;
    const QString raw = QInputDialog::getText(
        this, T("api_key_dialog_title"), T("api_key_dialog_prompt"),
        QLineEdit::Password, m_apiKey, &ok);
    if (!ok) return;   // Cancel: leave the stored key untouched.

    const QString key = raw.trimmed();
    if (key.isEmpty()) {
        // Empty field + OK == delete. (This used to be silently ignored, so the
        // key could never be cleared - it resurrected on every reopen, forcing
        // users to overwrite it with gibberish.)
        if (m_apiKey.isEmpty()) return;   // nothing to remove
        if (!ui::confirm(this, T("api_key_delete_title"), T("api_key_delete_confirm")))
            return;
        m_apiKey.clear();
        deleteApiKey();
        if (m_nexus) m_nexus->setApiKey(QString());
        statusBar()->showMessage(T("status_api_key_removed"), 3000);
        return;
    }

    m_apiKey = key;
    saveApiKey(m_apiKey);
    if (m_nexus) m_nexus->setApiKey(m_apiKey);
    statusBar()->showMessage(T("status_api_key_saved"), 3000);
    validateApiKeyAndReport();   // confirm Nexus accepts it and report the tier
}

void MainWindow::loadApiKey()
{
#ifdef HAVE_QTKEYCHAIN
    auto *job = new QKeychain::ReadPasswordJob(kKeychainService, this);
    job->setKey(kKeychainKey);

    // We wait via a local event loop so m_apiKey is populated before the first
    // Nexus request could use it. Two things this loop must not do:
    //
    //  - Deliver user input. Every Nexus entry point guards on
    //    m_apiKey.isEmpty(), so anything dispatched before the assignment below
    //    would see a blank key and pop "paste your API key" over one that is
    //    stored and merely still loading. No window is visible this early today,
    //    so this is belt-and-braces - but the loop does run queued work, and the
    //    guard costs nothing. ExcludeUserInputEvents defers input rather than
    //    dropping it, so it simply arrives once the read is done.
    //  - Hang forever. Warm, the read is a couple of ms (keyring daemons are
    //    local IPC), but a cold wallet is seconds and a wedged one never
    //    answers - which would freeze startup with no window on screen yet.
    //
    // Copy the result out inside the handler: once the timeout fires the job is
    // still in flight, so nothing after the loop may touch it.
    bool             finished = false;
    QKeychain::Error err      = QKeychain::NoError;
    QString          errStr;
    QString          text;
    QEventLoop loop;
    connect(job, &QKeychain::Job::finished, &loop, [&]{
        finished = true;
        err      = job->error();
        errStr   = job->errorString();
        text     = job->textData();
        loop.quit();
    });
    connect(job, &QKeychain::Job::finished, job, &QObject::deleteLater);
    job->start();
    QTimer::singleShot(kKeychainReadTimeoutMs, &loop, &QEventLoop::quit);
    loop.exec(QEventLoop::ExcludeUserInputEvents);

    // A read that never finished leaves err at its NoError default, so it has to
    // be handled before the NoError branch below - otherwise a stored key looks
    // like a successfully-read empty one and gets silently dropped.
    if (!finished) {
        qCWarning(logging::lcApp,
                  "Keychain read still pending after %d ms; falling back to "
                  "settings for this session.", kKeychainReadTimeoutMs);
        m_apiKey = Settings::nexusApiKey();
        return;
    }

    // NoError with an empty string means the entry exists but holds nothing,
    // which is indistinguishable from having no key at all - treat it as
    // EntryNotFound instead of accepting the blank and skipping the migration.
    if (err == QKeychain::NoError && !text.isEmpty()) {
        m_apiKey = text;
        // Scrub any plain-text copy left over from before the migration. The
        // EntryNotFound branch only scrubs when the keychain had no entry, so a
        // key already in the keyring left its QSettings original sitting in
        // cleartext on disk indefinitely.
        if (!Settings::nexusApiKey().isEmpty())
            Settings::removeNexusApiKey();
    } else if (err == QKeychain::NoError || err == QKeychain::EntryNotFound) {
        // Migrate from old plain-text QSettings storage, if present.
        QString legacy = Settings::nexusApiKey();
        if (!legacy.isEmpty()) {
            m_apiKey = legacy;
            saveApiKey(legacy);   // writes to keychain, scrubs the plain text
        }
    } else {
        // Backend error (no available service, user denied access, …).
        // Fall back to QSettings so the app still works this session.
        qCWarning(logging::lcApp, "Keychain read failed: %s",
                  qUtf8Printable(errStr));
        m_apiKey = Settings::nexusApiKey();
    }
#else
    m_apiKey = Settings::nexusApiKey();
#endif
}

void MainWindow::saveApiKey(const QString &key)
{
#ifdef HAVE_QTKEYCHAIN
    auto *job = new QKeychain::WritePasswordJob(kKeychainService, this);
    job->setKey(kKeychainKey);
    job->setTextData(key);
    // Fire-and-forget; the write is asynchronous but idempotent.
    // If it fails we log and fall back to QSettings so the key isn't lost.
    connect(job, &QKeychain::Job::finished, this, [job, key]{
        if (job->error() != QKeychain::NoError) {
            qCWarning(logging::lcApp, "Keychain write failed: %s",
                      qUtf8Printable(job->errorString()));
            Settings::setNexusApiKey(key);
        }
        job->deleteLater();
    });
    job->start();
    // Scrub any stale plain-text copy from QSettings immediately.
    Settings::removeNexusApiKey();
#else
    Settings::setNexusApiKey(key);
#endif
}

void MainWindow::deleteApiKey()
{
#ifdef HAVE_QTKEYCHAIN
    auto *job = new QKeychain::DeletePasswordJob(kKeychainService, this);
    job->setKey(kKeychainKey);
    connect(job, &QKeychain::Job::finished, this, [job]{
        // EntryNotFound just means there was nothing stored - not a failure.
        if (job->error() != QKeychain::NoError
            && job->error() != QKeychain::EntryNotFound) {
            qCWarning(logging::lcApp, "Keychain delete failed: %s",
                      qUtf8Printable(job->errorString()));
        }
        job->deleteLater();
    });
    job->start();
#endif
    // Always scrub the plain-text / legacy copy too: loadApiKey() re-migrates a
    // leftover QSettings value into the keychain on the next launch, which would
    // resurrect the key we just deleted.
    Settings::removeNexusApiKey();
}

// Confirm the saved key is accepted and surface the account tier. Free accounts
// are fine - they just have to use the website "Mod Manager Download" button -
// so a free result is reported, not warned about. A direct NexusClient call
// (not via NexusController): validate-user is account-global, with no
// QListWidgetItem to key the controller's item-scoped signals on. Same
// precedent as the dependency title-fetch above.
void MainWindow::validateApiKeyAndReport()
{
    if (!m_nexus || m_apiKey.isEmpty()) return;
    QNetworkReply *reply = m_nexus->requestValidateUser();
    connect(reply, &QNetworkReply::finished, this, [this, reply]{
        reply->deleteLater();
        const int http =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError) {
            if (http == 401)
                ui::warn(this, T("api_key_invalid_title"), T("api_key_invalid_body"));
            else   // offline / transient: the key is saved, don't alarm
                statusBar()->showMessage(T("status_api_key_unverified"), 4000);
            return;
        }
        const auto u = NexusClient::parseValidateUser(reply->readAll());
        if (!u) {
            statusBar()->showMessage(T("status_api_key_unverified"), 4000);
            return;
        }
        statusBar()->showMessage(u->isPremium ? T("status_api_key_verified_premium")
                                              : T("status_api_key_verified_free"),
                                 6000);
    });
}

void MainWindow::onModFileSiblings(const QUuid &row,
                                   const QString &chosenName,
                                   const QStringList &siblingNames)
{
    ModRow item = replyRow(row, "file siblings");
    if (!item || m_profiles->isEmpty()) return;

    const auto pref = fomod::runtimePreferenceForGame(currentProfile().id,
                                                     m_deployFlow->gameRuntimeProbe().game);
    const QString better =
        fomod::betterRuntimeFile(chosenName, siblingNames, pref);
    if (better.isEmpty()) return;   // matches, or nothing to say

    // Only once per row. This fires from the checksum fetch, which can run
    // again on a retry, and a second identical warning about a download the
    // user already decided about is noise.
    if (item->data(ModRole::RuntimeMismatchWarned).toBool()) return;
    item->setData(ModRole::RuntimeMismatchWarned, true);

    // The download is already in flight by the time the file list lands, so
    // this reports rather than blocks - the point is that the user finds out
    // now, from the manager, instead of from a plugin that silently fails to
    // load in game.
    ui::warn(this, T("runtime_mismatch_title"),
             T("runtime_mismatch_body")
                 .arg(chosenName, currentProfile().displayName, better));
}
