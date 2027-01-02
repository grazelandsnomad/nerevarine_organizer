// mainwindow_install - the archive verify/extract/add install pipeline slots.
// Split out of mainwindow.cpp for parallel compilation; same class, own TU.

#include "fomod_conditions.h"
#include "mainwindow.h"
#include "deploy_flow.h"
#include "mainwindow_internal.h"
#include "modentry.h"
#include "modrow.h"
#include "separatordialog.h"
#include "mod_row.h"
#include "modroles.h"
#include "nvrs.h"
#include "prompts.h"
#include <QCheckBox>
#include <QMessageBox>
#include "translator.h"
#include "async_guarded.h"
#include "fs_progress.h"
#include "install_job.h"
#include "placeholder_state.h"
#include "enb_detect.h"
#include "fomodwizard.h"
#include "fomod_facts.h"
#include "fomod_fomm.h"
#include "fommwizard.h"
#include "install_layout.h"
#include "bain.h"
#include "bainwizard.h"
#include "extract_errors.h"
#include "archive_magic.h"
#include "archive_policy.h"
#include "installcontroller.h"
#include "bethesda_loadorder.h"
#include "post_install.h"
#include "modlist_model.h"
#include "mod_sharing.h"
#include "nexuscontroller.h"
#include "nxmurl.h"
#include "download_watch.h"
#include "game_adapter.h"
#include "game_match.h"
#include "notify_banner.h"
#include "settings.h"
#include "downloadqueue.h"
#include "undo_stack.h"
#include "window_shell.h"
#include "zoom_controller.h"
#include "filter_bar.h"
#include "column_header.h"
#include "game_profiles.h"
#include "nexus_name.h"
#include "scan_coordinator.h"
#include "bulk_install_queue.h"
#include "review_updates_dialog.h"
#include "launch_warnings.h"
#include "modlist_sort.h"
#include "send_to_dialog.h"
#include "logging.h"
#include "prompts.h"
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
#include "fs_utils.h"
#include "pluginparser.h"
#include "mod_naming.h"
#include "safe_fs.h"
#include <QFutureWatcher>
#include <QtConcurrentRun>

#include <memory>
#include <optional>
#include <utility>
using plugins::collectDataFolders;
using plugins::readTes3Masters;
#include <QDropEvent>
#include <QMimeData>
using fsutils::sanitizeFolderName;
#include "mainwindow_internal.h"

// Moved file-statics, forward-declared so intra-TU order is irrelevant.
static ModRow findPendingRowForModId(ModListView *list, int modId,
                                     const QString &nexusDomain);
static int modIdFromArchiveName(const QString &archiveFileName);

// The archive's fate when an install ends, by archive_policy. Kept, it is
// remembered on the row, so installing again reuses it (handleNxmUrl) instead
// of downloading it again; with no row, nothing would, so it goes.
static void settleArchive(const QString &archivePath,
                          archive_policy::Outcome outcome, ModRow row)
{
    if (row && archive_policy::onOutcome(outcome) == archive_policy::Action::Keep)
        row->setData(ModRole::PendingArchive, archivePath);
    else
        QFile::remove(archivePath);
}

void MainWindow::onArchiveVerificationFailed(const QString &archivePath,
                                             const QUuid &installToken,
                                             InstallController::VerifyFailKind kind,
                                             const QString &actual,
                                             const QString &expected)
{
    QString profileKey;
    ModRow placeholder = findPlaceholderByToken(installToken, &profileKey);
    // Not the file Nexus listed, whichever check caught it.
    settleArchive(archivePath, archive_policy::Outcome::VerifyFailed, placeholder);
    // Reset the row to "not installed" so the user can retry. Skip if it was
    // removed mid-verify.
    if (placeholder) {
        placeholder_state::clearExpectations(placeholder);
        // An update whose new archive failed verification: the installed
        // folder is untouched, so the mod stays installed there.
        if (!placeholder_state::restoreInstalled(placeholder)) {
            mod_row::setInstallStatus(placeholder, InstallStatus::NotInstalled);
            placeholder->setData(ModRole::DownloadProgress, QVariant());
            placeholder->setData(ModRole::InstallToken,     QVariant());
            placeholder_state::restoreInteractiveFlags(placeholder);
            // Restore the display name, stripping the "⠋ installing…" prefix.
            QString name = placeholder->data(ModRole::CustomName).toString();
            if (name.isEmpty()) {
                name = QFileInfo(placeholder->data(ModRole::ModPath).toString()).fileName();
                if (name.isEmpty()) name = QFileInfo(archivePath).completeBaseName();
            }
            if (!name.isEmpty()) placeholder->setText(name);
        }
        if (profileKey.isEmpty()) {
            saveModList();
        } else {
            // Stranded under another profile - persist the reset to that
            // profile's modlist file without disturbing the active one.
            saveModListFor(profileKey, placeholder);
        }
    }

    const QString fileName = QFileInfo(archivePath).fileName();
    const QString body = (kind == InstallController::VerifyFailKind::Size)
        ? T("verify_mismatch_size").arg(fileName).arg(actual.toLongLong()).arg(expected.toLongLong())
        : T("verify_mismatch_md5").arg(fileName, actual, expected);
    ui::warn(this, T("verify_error_title"), body);
    statusBar()->showMessage(T("verify_status_failed"), 6000);
}

void MainWindow::onExtractionFailed(const QString &archivePath,
                                    const QString &extractDir,
                                    const QUuid &installToken,
                                    InstallController::ExtractFailKind kind,
                                    const QString &detail)
{
    // Roll the row back like verification failure does; without this the
    // placeholder kept spinning until the next launch's stale-download sweep.
    QString profileKey;
    ModRow ph = findPlaceholderByToken(installToken, &profileKey);
    if (ph) {
        if (profileKey.isEmpty()) {
            resetPlaceholderAfterInstallCancel(ph, archivePath);
        } else {
            if (!placeholder_state::restoreInstalled(ph))
                placeholder_state::resetToNotInstalled(
                    ph, QFileInfo(archivePath).completeBaseName());
            saveModListFor(profileKey, ph);
        }
    }

    const QFileInfo fi(archivePath);
    const bool missing = (kind == InstallController::ExtractFailKind::ProgramMissing);

    // Route via the pure, unit-tested helper. Sniff the container from the bytes
    // (the archive still exists; it's removed below) rather than the extension -
    // downloads stage under a bare token UUID with none, so a failed RAR still
    // gets the unrar/p7zip message and a nonzero exit never blames a missing 7z.
    archive_magic::Format fmt = archive_magic::Format::Unknown;
    {
        QFile hf(archivePath);
        if (hf.open(QIODevice::ReadOnly)) fmt = archive_magic::sniff(hf.read(16));
    }
    const QString key = extract_errors::failureKey(missing, detail, fmt);
    QString body;
    if (key == QLatin1String("extraction_error_no_program"))
        body = T(key).arg(detail);                             // %1 = program name
    else if (key == QLatin1String("extraction_error_failed"))
        body = T(key).arg(fi.fileName()).arg(detail.toInt());  // %1 = file, %2 = code
    else
        body = T(key).arg(fi.fileName());                      // %1 = file
    ui::warn(this, T("extraction_error_title"), body);
    statusBar()->showMessage(T("status_extraction_failed"), 4000);
    QDir(extractDir).removeRecursively();
    // A missing extractor says nothing about the archive: kept for the retry.
    settleArchive(archivePath,
                  missing ? archive_policy::Outcome::ExtractorMissing
                          : archive_policy::Outcome::ExtractFailed, ph);
}

void MainWindow::onExtractionCancelled(const QString &archivePath,
                                       const QString &extractDir,
                                       const QUuid &installToken)
{
    // Same teardown as a FOMOD-cancel: wipe the partial output, roll the row
    // back (or restore a pending merge target), persist.
    // extractDir is empty when the cancel landed before extraction started -
    // QDir("").removeRecursively() would act on the CWD, so guard it.
    if (!extractDir.isEmpty())
        QDir(extractDir).removeRecursively();
    // The ARCHIVE stays. Cancelling is "not now", not "that was broken": the
    // download already succeeded and was verified, and throwing it away means
    // the next attempt pulls the whole file down again - half a gigabyte, on
    // an account with no premium, to reach the same wizard. Failure paths
    // still delete; success paths still clean up.

    QString profileKey;
    ModRow ph = findPlaceholderByToken(installToken, &profileKey);
    settleArchive(archivePath, archive_policy::Outcome::Cancelled, ph);
    if (ph) {
        if (profileKey.isEmpty()) {
            resetPlaceholderAfterInstallCancel(ph, archivePath);
        } else {
            if (!placeholder_state::restoreInstalled(ph))
                placeholder_state::resetToNotInstalled(
                    ph, QFileInfo(archivePath).completeBaseName());
            saveModListFor(profileKey, ph);
        }
    }
    statusBar()->showMessage(T("status_install_cancelled"), 3000);
}

// Where a FOMOD's own conditions look (fomod_facts.h): the ticked, installed
// mods - each at the folder a deploy merges into Data/ - and the game's Data/
// minus what this manager deployed there. Only paths and sets are gathered
// here; the folders are listed on the wizard's first question about a file.
fomod::FileStateFn MainWindow::fomodFileFacts()
{
    if (m_profiles->isEmpty()) return {};
    const QString id = currentProfile().id;
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter) return {};

    fomod_facts::Profile p;
    if (listsPluginsTxt(adapter->loadOrderStyle())) {
        p.layout = fomod_facts::Profile::Layout::DataFolder;
    } else if (adapter->loadOrderStyle() == LoadOrderStyle::OpenMW && m_scans) {
        p.layout = fomod_facts::Profile::Layout::OpenMW;
    } else {
        return {};
    }

    for (const ModEntry &row : m_model.all()) {
        if (!row.isMod() || !row.isInstalled() || !row.checked) continue;
        // A row that says installed but has no folder is a hole in the
        // picture, not a mod without files: nothing may be called missing.
        if (row.modPath.isEmpty() || !QFileInfo::exists(row.modPath)) {
            p.complete = false;
            continue;
        }
        if (p.layout == fomod_facts::Profile::Layout::DataFolder) {
            p.modRoots << install_layout::deployRoot(row.modPath, m_modsDir);
            continue;
        }
        for (const auto &dir : m_scans->cachedDataFolders(row.modPath,
                                                          plugins::contentExtensions()))
            for (const QString &f : dir.second) p.content.insert(f.toLower());
    }

    if (p.layout == fomod_facts::Profile::Layout::DataFolder) {
        const DeployFlow::GameData game = m_deployFlow->gameData();
        p.dataDir  = game.dataDir;
        p.deployed = game.deployed;
    } else {
        for (const QString &held : std::as_const(m_suppressedPlugins))
            p.heldBack.insert(held.toLower());
    }
    // The picture the installer's conditions are answered from. Once (2026-12-11)
    // a list that should have answered them answered nothing, and the cause
    // could not be read off a screenshot: the silence is correct when the
    // picture is incomplete, and this says whether it was and why.
    qCInfo(logging::lcFomod).noquote()
        << "fomod facts:"
        << (p.layout == fomod_facts::Profile::Layout::DataFolder ? "data-folder" : "openmw")
        << "dataDir=" << (p.dataDir.isEmpty() ? QStringLiteral("(none)") : p.dataDir)
        << "complete=" << p.complete << "modRoots=" << p.modRoots.size()
        << "deployed=" << p.deployed.size() << "content=" << p.content.size()
        << "heldBack=" << p.heldBack.size();
    return fomod_facts::fileState(p);
}

void MainWindow::onExtractionSucceeded(const QString &archivePath,
                                       const QString &extractDir,
                                       const QString &modPathIn,
                                       const QUuid &installToken)
{
    const QFileInfo fi(archivePath);
    QString modPath = modPathIn;

    QString profileKey;
    ModRow placeholder = findPlaceholderByToken(installToken, &profileKey);
    if (!placeholder) {
        // Row was removed mid-extract (or app was restarted and the
        // placeholder didn't restore for some reason).  The extracted
        // folder is now orphaned data -- nothing references it, so wipe
        // it instead of leaking unreferenced GBs onto the user's disk.
        // The archive goes too.
        QDir(extractDir).removeRecursively();
        settleArchive(archivePath, archive_policy::Outcome::RowGone, nullptr);
        return;
    }

    // FOMOD installer: if the archive ships a ModuleConfig.xml, open the
    // wizard as a non-modal window so the user can run multiple wizards in
    // parallel and click between them freely.  All post-wizard bookkeeping
    // runs inside the onDone callback; we return immediately after show().
    if (FomodWizard::hasFomod(modPath)) {
        const QString priorChoices = placeholder->data(ModRole::FomodChoices).toString();
        // What the user actually HAS, for the wizard's modlist verdicts. Every
        // pass that reads this asks "is this mod present?", and two of them
        // untick an option when the answer is no - so a row that is only
        // queued to download must not answer yes. It also puts the name passes
        // on the same footing as Pass E, which has always matched against
        // installedNexusUrls() below.
        const QStringList installedModNames =
            m_model.installedModDisplayNames();
        // Nexus URLs of what's installed, so the wizard can warn about
        // compatibility options whose target mod the user doesn't have
        // (Pass E). Matched by mod id, hence URLs rather than names.
        const QStringList installedNexusUrls =
            m_model.installedNexusUrls();
        const QString archiveFileName = fi.fileName();
        const QString title = placeholder->data(ModRole::NexusTitle).toString().trimmed();
        const QString sanitizedTitle  = sanitizeFolderName(title);

        // Capture the token, not the placeholder pointer -- the user may
        // switch profiles while the wizard is open, in which case the
        // placeholder lands in m_strandedInstalls and we need to re-look-up.
        FomodWizard::showAsync(modPath, priorChoices, this, installedModNames,
            [this, archivePath, extractDir, modPath,
             installToken, archiveFileName, sanitizedTitle]
            (const FomodWizard::Decision &d) {

            if (d.kind == FomodWizard::Decision::Kind::Cancelled) {
                removeModFoldersAsync({extractDir});
                QString fkey;
                ModRow fph = findPlaceholderByToken(installToken, &fkey);
                settleArchive(archivePath, archive_policy::Outcome::Cancelled, fph);
                if (fph) {
                    if (fkey.isEmpty()) {
                        resetPlaceholderAfterInstallCancel(fph, archivePath);
                    } else {
                        // Stranded: roll the placeholder back and persist into
                        // the owning profile's modlist file.
                        if (!placeholder_state::restoreInstalled(fph))
                            placeholder_state::resetToNotInstalled(
                                fph, QFileInfo(archivePath).completeBaseName());
                        saveModListFor(fkey, fph);
                    }
                }
                statusBar()->showMessage(T("fomod_cancelled"), 3000);
                return;
            }

            install_job::Work work;
            work.stage = d.kind == FomodWizard::Decision::Kind::InstallPlan
                ? install_job::Work::Stage::Fomod
                : install_job::Work::Stage::FomodRaw;
            work.fomodPlan  = d.plan;
            work.extractDir = extractDir;
            work.modPath    = modPath;
            work.modsDir    = m_modsDir;
            work.title      = sanitizedTitle;

            InstallFollowUp follow;
            follow.token           = installToken;
            follow.archivePath     = archivePath;
            follow.archiveFileName = archiveFileName;
            follow.choicesRole     = ModRole::FomodChoices;
            follow.choices         = d.choices;
            startInstallJob(std::move(work), std::move(follow));
        },
        // Game id, so runtime-pair DLL groups ("SSE v1.6.629+" vs "v1.5.97")
        // pre-select the side matching this profile.
        m_profiles->isEmpty() ? QString() : currentProfile().id,
        installedNexusUrls,
        // What the installed game says about itself, so a runtime-pair group
        // ("OG" / "AE") can be answered from the executable rather than left
        // on the installer's default.
        m_deployFlow->gameRuntimeProbe(),
        // And what the profile holds, for the installer's own conditions:
        // "Recommended when 3DNPC_FO4.esp is active", "install these files
        // when prp.esp is".
        fomodFileFacts(),
        // And whether ENB is installed beside the exe, which no Data-relative
        // lookup can see - enb_detect.h.
        enb_detect::inGameRoot(m_deployFlow->gameRoot()),
        // And which mods' script-extender DLLs cannot load against this
        // game, so an installer offering rebuilt DLLs for one that still
        // works is answered with None rather than swapping it.
        m_model.modsWithStaleScriptExtenderDll(),
        // And the language this list's mods are meant to be in, so an
        // installer offering eight of them recommends that one instead of
        // saying nothing (fomod_plan.h, Pass A2).
        translationLanguage(),
        // And the name of the mod being installed, so its own options are not
        // read as mods the list is missing. The Nexus title when there is one;
        // the archive's folder name otherwise, which is what the row will be
        // called anyway.
        title.isEmpty() ? sanitizedTitle : title);
        return; // wizard is now shown; callback drives the rest
    }

    // A scripted (C#) FOMOD: its installer is a program nothing here can run,
    // so it is READ and the copies it would perform are offered as a chooser
    // (fomod_fomm.h). Without this the mod installs with its options still in
    // their own folders - which looks finished and loads almost none of itself.
    // The picks become the same plan the XML wizard produces, so the worker and
    // the promote below are shared.
    if (const QString scriptedRoot = FomodWizard::findScriptedFomodRoot(modPath);
        !scriptedRoot.isEmpty()) {
        const QList<fomod_fomm::Option> options =
            fomod_fomm::parse(fomod_fomm::readScript(scriptedRoot));
        if (!options.isEmpty()) {
            const QString archiveFileName = fi.fileName();
            const QString title = placeholder->data(ModRole::NexusTitle).toString().trimmed();
            const QString sanitizedTitle = sanitizeFolderName(title);
            // Recorded under the same role as the XML wizard's picks: a mod is
            // one kind of installer or the other, never both, and the decoder
            // that could misread this never runs for a scripted one.
            const QString priorChoices =
                placeholder->data(ModRole::FomodChoices).toString();

            // The plugins the GAME itself provides, which no modlist lists, and
            // the ones the MODLIST does - so an option whose plugin names a
            // parent file nothing supplies is caught by the file rather than by
            // its name (fomod_fomm::foreignMasters).
            //
            // EMPTY or COMPLETE, never partial, exactly as the BAIN branch below
            // spells out: a half-filled set makes a satisfied master look
            // unsatisfiable, and that is the one direction that unticks
            // something the user needs. An empty set turns the pass off.
            QSet<QString> gamePlugins, availablePlugins;
            {
                const QString dataDir = Settings::dataDir(currentGameId());
                if (!dataDir.isEmpty() && QFileInfo::exists(dataDir))
                    for (const QString &f : QDir(dataDir).entryList(
                             {QStringLiteral("*.esm"), QStringLiteral("*.esp"),
                              QStringLiteral("*.esl")}, QDir::Files))
                        gamePlugins.insert(f.toLower());

                // Gated like BAIN's: only walk the modlist when an option really
                // does name a master nothing here supplies. The check is a
                // handful of small header reads in the archive just extracted,
                // against a walk that can hit the mods drive once per mod.
                bool anyForeign = false;
                for (const fomod_fomm::Option &o : options) {
                    if (anyForeign) break;
                    anyForeign = !fomod_fomm::foreignMasters(o, options, scriptedRoot,
                                                             gamePlugins).isEmpty();
                }
                if (anyForeign && !gamePlugins.isEmpty()) {
                    bool complete = true;
                    const QStringList exts = plugins::contentExtensions();
                    const QList<ModEntry> modRows = m_model.all();
                    for (const ModEntry &row : modRows) {
                        if (!row.isMod() || !row.isInstalled()) continue;
                        // A row that says installed but has no readable folder is
                        // a HOLE in the evidence, not an absence of plugins.
                        if (row.modPath.isEmpty() || !QFileInfo::exists(row.modPath)) {
                            complete = false;
                            break;
                        }
                        for (const auto &dir : plugins::collectDataFolders(row.modPath, exts))
                            for (const QString &f : dir.second)
                                availablePlugins.insert(f.toLower());
                    }
                    if (!complete) availablePlugins.clear();
                    else           availablePlugins.unite(gamePlugins);
                }
            }

            // What the user HAS, so an option named after a mod can say whether
            // they have it, and the mod being installed, so an option naming its
            // own mod is not read as naming another (fomod_fomm::judge).
            FommWizard::showAsync(scriptedRoot, options, priorChoices, this,
                m_model.installedModDisplayNames(), placeholder->text().trimmed(),
                availablePlugins, gamePlugins,
                [this, archivePath, extractDir, modPath, scriptedRoot, options,
                 installToken, archiveFileName, sanitizedTitle]
                (const FommWizard::Decision &d) {

                if (!d.install) {
                    removeModFoldersAsync({extractDir});
                    QString fkey;
                    ModRow fph = findPlaceholderByToken(installToken, &fkey);
                    settleArchive(archivePath, archive_policy::Outcome::Cancelled, fph);
                    if (fph) {
                        if (fkey.isEmpty()) {
                            resetPlaceholderAfterInstallCancel(fph, archivePath);
                        } else {
                            if (!placeholder_state::restoreInstalled(fph))
                                placeholder_state::resetToNotInstalled(
                                    fph, QFileInfo(archivePath).completeBaseName());
                            saveModListFor(fkey, fph);
                        }
                    }
                    statusBar()->showMessage(T("fomod_cancelled"), 3000);
                    return;
                }

                install_job::Work work;
                work.stage                 = install_job::Work::Stage::Fomod;
                work.fomodPlan.archiveRoot = scriptedRoot;
                work.fomodPlan.installDir  = scriptedRoot + QStringLiteral("/fomod_install");
                work.fomodPlan.copies =
                    fomod_fomm::copiesFor(options, d.picked, scriptedRoot);
                work.extractDir = extractDir;
                work.modPath    = modPath;
                work.modsDir    = m_modsDir;
                work.title      = sanitizedTitle;

                InstallFollowUp follow;
                follow.token           = installToken;
                follow.archivePath     = archivePath;
                follow.archiveFileName = archiveFileName;
                follow.choicesRole     = ModRole::FomodChoices;
                follow.choices         = d.choices;
                startInstallJob(std::move(work), std::move(follow));
            });
            return;   // the picker is up; its callback drives the rest
        }
        // Not one of the generated kind - no calls to read. Falls through to
        // the plain install, which warns and names the option folders.
    }

    // BAIN installer: reached only after FOMOD declined. A BAIN archive groups
    // its content under package folders ("00 Core", "01 Optional", ...) the
    // user picks among. Detection follows Wrye Bash - no data at top level,
    // two or more folders that are numbered or hold data, Docs/ ignored (see
    // bain::packages) - and the picker pre-checks everything, so a false
    // positive on an install-everything mod (Tamriel Rebuilt) is just one
    // extra click with the same result as a plain install.
    if (bain::looksLikeBain(modPath)) {
        const QString archiveFileName = fi.fileName();
        const QString title = placeholder->data(ModRole::NexusTitle).toString().trimmed();
        const QString sanitizedTitle = sanitizeFolderName(title);
        const QString priorChoices = placeholder->data(ModRole::BainChoices).toString();

        // What the user currently HAS, so a package patching a mod that is not
        // there can start unticked and say so.
        const QStringList installedModNames =
            m_model.installedModDisplayNames();

        // Every plugin filename the modlist provides, so a package whose plugin
        // demands a parent file nothing supplies is caught by the file rather
        // than by its folder name.
        //
        // Gated on at least one package actually declaring a foreign master:
        // that check is a handful of small header reads inside the archive we
        // just extracted, and most archives have none - whereas this walk can
        // hit the mods drive once per installed mod on a cold cache.
        //
        // EMPTY or COMPLETE, never partial. A half-filled set makes a satisfied
        // master look unsatisfiable, and that is the one direction that unticks
        // something the user needs. So nothing here may skip a row.
        QSet<QString> availablePlugins;
        {
            const QList<bain::Package> pkgs = bain::packages(modPath);
            bool anyForeign = false;
            for (int i = 0; i < pkgs.size() && !anyForeign; ++i)
                anyForeign = !bain::foreignMasters(pkgs, i).isEmpty();

            if (anyForeign && m_scans) {
                const QStringList exts = plugins::contentExtensions();
                bool complete = true;
                const QList<ModEntry> modRows = m_model.all();
                for (int i = 0; i < modRows.size(); ++i) {
                    const ModEntry &row = modRows.at(i);
                    if (!row.isMod()) continue;
                    if (!row.isInstalled()) continue;
                    const QString rowPath = row.modPath;
                    // A row that calls itself installed but has no readable
                    // folder is a HOLE in the evidence, not an absence of
                    // plugins - and reading on would let a master this row
                    // actually supplies look unsatisfiable. Skipping it is
                    // exactly the "partial" the comment above forbids.
                    //
                    // A folder that exists and simply ships no plugins (a
                    // texture replacer) is not a hole, which is why the test
                    // is existence and not emptiness.
                    if (rowPath.isEmpty() || !QFileInfo::exists(rowPath)) {
                        complete = false;
                        break;
                    }
                    for (const auto &dir : m_scans->cachedDataFolders(rowPath, exts))
                        for (const QString &f : dir.second)
                            availablePlugins.insert(f.toLower());
                }
                // Empty turns the master pass off entirely, which is the safe
                // reading of "we could not see the whole modlist".
                if (!complete) availablePlugins.clear();
            }
        }

        BainWizard::showAsync(modPath, priorChoices, this, installedModNames,
            [this, archivePath, extractDir, modPath,
             installToken, archiveFileName, sanitizedTitle]
            (const QStringList &chosen, const QString &bainChoices) {

            if (chosen.isEmpty()) {
                removeModFoldersAsync({extractDir});
                QString fkey;
                ModRow bph = findPlaceholderByToken(installToken, &fkey);
                settleArchive(archivePath, archive_policy::Outcome::Cancelled, bph);
                if (bph) {
                    if (fkey.isEmpty()) {
                        resetPlaceholderAfterInstallCancel(bph, archivePath);
                    } else {
                        if (!placeholder_state::restoreInstalled(bph))
                            placeholder_state::resetToNotInstalled(
                                bph, QFileInfo(archivePath).completeBaseName());
                        saveModListFor(fkey, bph);
                    }
                }
                statusBar()->showMessage(T("bain_cancelled"), 3000);
                return;
            }

            // Stage the picks (by moving them - the unpack is thrown away
            // after), then promote like a FOMOD result: out of extractDir,
            // dropping the unselected packages, renamed to the title.
            install_job::Work work;
            work.stage      = install_job::Work::Stage::Bain;
            work.bainChosen = chosen;
            work.extractDir = extractDir;
            work.modPath    = modPath;
            work.modsDir    = m_modsDir;
            work.title      = sanitizedTitle;

            InstallFollowUp follow;
            follow.token           = installToken;
            follow.archivePath     = archivePath;
            follow.archiveFileName = archiveFileName;
            // Remembered so a later reinstall/update pre-ticks the same
            // packages (like FOMOD).
            follow.choicesRole     = ModRole::BainChoices;
            follow.choices         = bainChoices;
            startInstallJob(std::move(work), std::move(follow));
        }, title, availablePlugins);
        return; // picker shown; callback drives the rest
    }

    // Merge follow-through: when the user picked "Merge into existing", the
    // freshly extracted files are overlaid onto the existing folder - a copy,
    // so on a worker - and the row is registered there. extractDir is the
    // throwaway wrapper dropped once the merge has consumed its contents.
    if (!placeholder->data(ModRole::MergeTargetPath).toString().isEmpty()) {
        install_job::Work work;
        work.extractDir = extractDir;
        work.modPath    = modPath;
        work.modsDir    = m_modsDir;
        InstallFollowUp follow;
        follow.token       = installToken;
        follow.archivePath = archivePath;
        startInstallJob(std::move(work), std::move(follow));
        return;
    }
    if (profileKey.isEmpty()) {
        addModFromPath(modPath, placeholder);
    } else {
        // Stranded: do the placeholder-only updates and persist to the
        // owning profile's modlist file.  m_modList iteration / load-order
        // / openmw.cfg sync are deferred until the user switches back.
        applyInstalledStateToStrandedPlaceholder(placeholder, modPath, profileKey);
        saveModListFor(profileKey, placeholder);
    }
    settleArchive(archivePath, archive_policy::Outcome::Installed, placeholder);
}

// Delete folders without freezing the GUI. Recursive removal on the (often
// NTFS/FUSE) mods drive takes seconds and stalled the UI after install/update.
//
// Can't defer the whole delete: the openmw.cfg sync that runs right after
// probes the disk (prepareForSync rescues an orphan-managed data= line whose
// folder still EXISTS with plugins), so a folder still present during that sync
// gets its data=/content= resurrected. So vacate the real path synchronously
// with a same-filesystem rename (metadata-only, fast even on NTFS, and the part
// that matters for cfg correctness), then defer only the slow byte-delete of
// the renamed folder. Callers must have dropped every modlist ref to these paths.
void removeModFoldersAsync(QStringList paths)
{
    paths.removeIf([](const QString &p) { return p.isEmpty(); });
    QStringList staged;
    for (const QString &p : paths) {
        if (!QFileInfo::exists(p)) continue;
        // Renamed to a sibling that no longer matches the real path (so exists()
        // is immediately false there) nor any mod-folder shape (so it's inert to
        // the sibling-dedup / cfg scans until the async delete removes it).
        const QString tomb = safefs::setAside(p);
        if (!tomb.isEmpty()) staged << tomb;
        else QDir(p).removeRecursively();  // rename failed - fall back to sync
    }
    deleteSetAsideAsync(staged);
}

void deleteSetAsideAsync(const QStringList &setAside)
{
    if (setAside.isEmpty()) return;
    (void)QtConcurrent::run([setAside]() {
        for (const QString &p : setAside) QDir(p).removeRecursively();
    });
}

void MainWindow::prepareMerge(ModRow placeholder, install_job::Work &work)
{
    if (!placeholder) return;
    const QString target = placeholder->data(ModRole::MergeTargetPath).toString();
    if (target.isEmpty()) return;
    placeholder->setData(ModRole::MergeTargetPath, QVariant());   // consume
    work.mergeTarget = target;

    // Copy-on-write: a merge overlays files IN PLACE, so if the target folder is
    // shared with another profile, overlay onto a private copy instead and leave
    // the other profile's mod untouched. The job makes the copy, and merges in
    // place if it cannot (a successful merge beats a lost optional).
    if (m_modsDir.isEmpty() || !QDir(target).exists()
        || !modPathReferencedByOtherProfile(QDir::cleanPath(target)))
        return;
    const QString folderName = QFileInfo(target).fileName();
    QString dest = QDir(m_modsDir).filePath(folderName);
    if (QFileInfo::exists(dest))
        dest += QStringLiteral("_") + QString::number(QDateTime::currentSecsSinceEpoch());
    work.forkTo = dest;
}

void MainWindow::startInstallJob(install_job::Work work, InstallFollowUp follow)
{
    ModRow ph = findPlaceholderByToken(follow.token);
    prepareMerge(ph, work);
    follow.mergeTarget = work.mergeTarget;

    // The name the status line uses: the mod page's, else the row's own, else
    // the archive's.
    QString name = ph ? ph->data(ModRole::NexusTitle).toString().trimmed() : QString();
    if (name.isEmpty() && ph) name = ph->data(ModRole::CustomName).toString();
    if (name.isEmpty()) name = QFileInfo(follow.archivePath).completeBaseName();

    auto progress = std::make_shared<FsProgress>();
    RunningInstall running{follow.token, name, progress, {}};
    running.started.start();
    m_runningInstalls.append(running);
    if (!m_installProgressTimer) {
        m_installProgressTimer = new QTimer(this);
        m_installProgressTimer->setInterval(150);
        connect(m_installProgressTimer, &QTimer::timeout,
                this, &MainWindow::updateInstallProgress);
    }
    m_installProgressTimer->start();
    updateInstallProgress();

    // The worker gets paths and the plan by value, never the row: it may be
    // gone, or parked in another profile, by the time the work is done - the
    // token finds it again. `progress` outlives whichever side finishes first.
    async::guarded(this,
        [work = std::move(work), progress](MainWindow *) {
            return install_job::run(work, progress.get());
        },
        [follow = std::move(follow), progress](MainWindow *self,
                                                install_job::Result result) {
            self->m_runningInstalls.removeIf(
                [&](const RunningInstall &j) { return j.progress == progress; });
            if (self->m_runningInstalls.isEmpty())
                self->m_installProgressTimer->stop();
            self->finishInstallJob(follow, result);
            if (self->m_closeWhenInstallsFinish && self->m_runningInstalls.isEmpty())
                QTimer::singleShot(0, self, &QWidget::close);
        });
}

void MainWindow::finishInstallJob(const InstallFollowUp &follow,
                                  const install_job::Result &r)
{
    using Outcome = install_job::Result::Outcome;
    QString key;
    ModRow ph = findPlaceholderByToken(follow.token, &key);

    // What the job set aside - the rest of the unpack, a copy already merged
    // - is deleted in the background: nothing waits on it.
    deleteSetAsideAsync(r.leftovers);

    // The row was removed while the files were being put in place - the
    // window stays usable now, so it can be. Nothing references the result:
    // wipe it rather than leak it, as onExtractionSucceeded does with an
    // unpack whose row is gone. Never a merge target, which is a mod the
    // user still has.
    if (!ph) {
        if (r.outcome != Outcome::NothingStaged && !r.merged)
            removeModFoldersAsync({r.finalPath});
        settleArchive(follow.archivePath, archive_policy::Outcome::RowGone, nullptr);
        return;
    }

    if (r.outcome == Outcome::NothingStaged) {
        // Every picked package was empty: nothing to install, as a cancel.
        // The job has already set the unpack aside.
        settleArchive(follow.archivePath, archive_policy::Outcome::NothingPicked, ph);
        if (key.isEmpty()) {
            resetPlaceholderAfterInstallCancel(ph, follow.archivePath);
        } else {
            if (!placeholder_state::restoreInstalled(ph))
                placeholder_state::resetToNotInstalled(
                    ph, QFileInfo(follow.archivePath).completeBaseName());
            saveModListFor(key, ph);
        }
        statusBar()->showMessage(T("bain_cancelled"), 3000);
        return;
    }

    if (r.outcome == Outcome::EmptyFallback) {
        ui::warn(this, T("fomod_empty_title"),
                 T("fomod_empty_body").arg(follow.archiveFileName));
    } else if (follow.choicesRole != 0 && !follow.choices.isEmpty()) {
        ph->setData(follow.choicesRole, follow.choices);
    }

    if (r.forkFailed)
        ui::warn(this, T("share_fork_failed_title"),
                 T("share_fork_failed_body").arg(QFileInfo(follow.mergeTarget).fileName()));
    if (r.merged) {
        invalidateModScan(r.finalPath);
        if (r.forked)
            statusBar()->showMessage(
                T("share_fork_on_merge").arg(QFileInfo(r.finalPath).fileName()), 6000);
        statusBar()->showMessage(
            T("merge_done_status").arg(QFileInfo(r.finalPath).fileName()), 5000);
    }

    if (key.isEmpty()) {
        addModFromPath(r.finalPath, ph);
    } else {
        applyInstalledStateToStrandedPlaceholder(ph, r.finalPath, key);
        saveModListFor(key, ph);
    }
    settleArchive(follow.archivePath, archive_policy::Outcome::Installed, ph);
}

void MainWindow::updateInstallProgress()
{
    if (m_runningInstalls.isEmpty()) return;

    // The row's bar: DownloadProgress 0-100, or -1 for the moving stripe the
    // delegate draws when a phase has no count.
    for (const RunningInstall &job : std::as_const(m_runningInstalls)) {
        ModRow ph = findPlaceholderByToken(job.token);
        if (!ph) continue;
        const int pct = job.progress->percent();
        const QVariant now = ph->data(ModRole::DownloadProgress);
        if (!now.isValid() || now.toInt() != pct)
            ph->setData(ModRole::DownloadProgress, pct);
    }

    const RunningInstall &job = m_runningInstalls.first();
    const int pct = job.progress->percent();
    QString text;
    switch (job.progress->currentPhase()) {
    case FsProgress::Phase::Staging:
        text = pct < 0 ? T("status_install_starting").arg(job.name)
                       : T("status_install_progress").arg(job.name).arg(pct);
        break;
    case FsProgress::Phase::Merging:
        text = pct < 0 ? T("status_install_merging_start").arg(job.name)
                       : T("status_install_merging").arg(job.name).arg(pct);
        break;
    case FsProgress::Phase::Finishing:
        text = T("status_install_finishing").arg(job.name);
        break;
    }
    // Something that MOVES, on every phase but especially Finishing, which
    // has no count of its own. A sentence that never changes for two and a
    // half minutes is indistinguishable from a hang, and the only honest
    // number here is how long it has been going - a made-up percentage would
    // be worse than none. Held back for the first few seconds so a quick
    // install does not flicker a clock.
    const qint64 ms = job.started.isValid() ? job.started.elapsed() : 0;
    if (ms >= 5000) {
        const qint64 secs = ms / 1000;
        text += QLatin1Char(' ')
                + (secs < 60
                       ? T("status_install_elapsed_s").arg(secs)
                       : T("status_install_elapsed_ms").arg(secs / 60).arg(secs % 60));
    }
    if (m_closeWhenInstallsFinish)
        text = T("status_close_after_install").arg(job.name) + QStringLiteral("  ") + text;
    statusBar()->showMessage(text, 2000);
}

void MainWindow::onInstallFromNexus(ModRow item)
{
    if (m_apiKey.isEmpty()) {
        ui::info(this, T("nxm_api_key_required_title"), T("nxm_api_key_required_body"));
        onSetApiKey();
        if (m_apiKey.isEmpty()) return;
    }

    const QString nexusUrl = item->data(ModRole::NexusUrl).toString();
    // path: /{game}/mods/{modId}
    const auto ref = parseNexusModUrl(nexusUrl);
    if (!ref) {
        ui::warn(this, T("nexus_api_error_title"), T("install_invalid_url"));
        return;
    }
    const QString game  = ref->game;
    const int     modId = ref->modId;

    // Forbidden mod check - hard block, no install-anyway escape.
    if (!confirmNotForbidden(game, modId)) return;

    // Already-installed guard - warn (and let user cancel) before re-installing.
    // The Search-on-Nexus flow installs into `item` itself rather than reusing
    // the existing match, so Replace and Separate are functionally identical
    // here - both proceed with `item` as the target.  Only Cancel aborts.
    // Merge is suppressed (allowMerge=false): there's no reused folder to
    // overlay onto in this flow, so offering it would mislead.
    const auto choice = confirmReinstallIfInstalled(game, modId, item,
                                                    /*allowMerge=*/false);
    if (choice == ReinstallChoice::Cancel) return;

    checkModDependencies(game, modId, item);
}

void MainWindow::addModFromPath(const QString &dirPath, ModRow placeholder,
                                bool adoptInPlace)
{
    QElapsedTimer addTimer;
    addTimer.start();

    // Finalization below is synchronous (modlist save + openmw.cfg sync); show a
    // busy cursor so the brief stall reads as work, not a hang.  Restored before
    // the modal post-install prompts.  Safe to leave un-RAII'd: this function has
    // no early returns between here and the restore.
    QApplication::setOverrideCursor(Qt::WaitCursor);

    QFileInfo fi(dirPath);

    ModRow item;
    if (placeholder) {
        // Re-use the in-list placeholder; restore full drag/select flags.
        // Preserve any custom name the user set on the placeholder (e.g. via
        // rename, MO2 import, or Nexus title resolution) - falling back to the
        // folder name only when CustomName is empty.  Without this guard,
        // re-installing a renamed mod silently reverts the display text to
        // the ugly Nexus archive folder name.
        item = placeholder;
        QString cn = item->data(ModRole::CustomName).toString();
        item->setText(cn.isEmpty() ? fi.fileName() : cn);
        placeholder_state::restoreInteractiveFlags(item);
    } else {
        item = m_modList->addItem(ModEntry::named(fi.fileName()));
        m_modList->setCurrentItem(item);
        m_modList->scrollToItem(item);
    }

    // Capture whether this is an update-completion (i.e. the row had a
    // pending green triangle going in) before we flip state, so we can
    // both clear the arrow and refresh DateAdded to prevent the next
    // onCheckUpdates pass from immediately re-flagging the mod.
    const bool wasUpdate = item->data(ModRole::UpdateAvailable).toBool();

    // Update path captured by handleNxmUrl when an installed row was reused
    // as the placeholder. Resolve once now, before we overwrite ModPath, so
    // the old folder can be deleted after the new one is established.
    QString prevModPath = item->data(ModRole::PrevModPath).toString();
    if (!prevModPath.isEmpty()
        && QDir::cleanPath(prevModPath) == QDir::cleanPath(dirPath))
        prevModPath.clear();  // same folder reinstall, nothing to remove
    item->setData(ModRole::PrevModPath, QVariant());

    // Fallback when handleNxmUrl set no PrevModPath (a fresh placeholder rather
    // than a reused installed row): the folder this row is moving OFF of is
    // stale too. This is the only rule that catches bare-UUID folders from
    // extensionless CDN downloads - they carry no mod id, so the sibling
    // matchers below structurally cannot see them. The removal site downstream
    // re-checks inside-modsDir and cross-profile sharing before deleting.
    if (prevModPath.isEmpty()) {
        const QString outgoing = item->data(ModRole::ModPath).toString();
        if (!outgoing.isEmpty()
            && QDir::cleanPath(outgoing) != QDir::cleanPath(dirPath)) {
            bool referenced = false;
            for (int r = 0; r < m_modList->count() && !referenced; ++r) {
                ModRow row = m_modList->item(r);
                if (row == item) continue;
                if (!mod_row::isMod(row))
                    continue;
                for (int role : { ModRole::ModPath, ModRole::IntendedModPath }) {
                    const QString rmp = row->data(role).toString();
                    if (!rmp.isEmpty()
                        && QDir::cleanPath(rmp) == QDir::cleanPath(outgoing))
                        referenced = true;
                }
            }
            if (!referenced) prevModPath = outgoing;
        }
    }

    item->setData(ModRole::ItemType,      ItemType::Mod);
    item->setData(ModRole::ModPath,       dirPath);
    mod_row::setInstallStatus(item, InstallStatus::Installed); // installed
    commitInstalledFileId(item);
    invalidateModScan(dirPath);      // force re-scan next time
    // Files were just (re)written. A reinstall into the same folder keeps the
    // path and the install date, so the deploy fingerprint cannot tell - say
    // it outright, or Data/ keeps the old files with nothing on screen.
    m_deployFlow->markDeployStale(modlistPath());
    item->setData(ModRole::UpdateAvailable, false);
    // A real install invalidates any silent-rebind patch repairEmptyModPaths
    // may have left on the row - the mod is now genuinely installed at
    // dirPath, so the "intended" path field has to be dropped or saveModList
    // would keep writing the now-stale previous path forever.
    item->setData(ModRole::IntendedModPath, QVariant());
    // Keep the existing date if the placeholder already had one (NXM flow sets it);
    // otherwise stamp now (manual add via addModFromPath with no placeholder).
    // For updates we explicitly refresh - the new install is what the next
    // update-check must compare the Nexus timestamp against.
    if (wasUpdate || !item->data(ModRole::DateAdded).toDateTime().isValid())
        item->setData(ModRole::DateAdded, QDateTime::currentDateTime());
    // A new mod goes in enabled. An update leaves it as the user had it: a
    // mod switched off and updated with the rest is still off.
    if (!wasUpdate) item->setCheckState(Qt::Checked);
    item->setToolTip(dirPath);

    // One folder per mod.  When a Nexus archive is re-downloaded, the default
    // path `<modsDir>/<baseName>` already exists and InstallController appends
    // "_<timestamp>" - left unchecked, reinstalls of the same mod pile up as
    // "<prefix>", "<prefix>_<ts1>", "<prefix>_<ts2>" …. mod_naming::findStaleSiblings
    // owns the "what counts as a sibling of THIS install" decision; this
    // block just runs the side effects (purge stale rows, recursive
    // remove, status bar).
    {
        const QFileInfo newInfo(dirPath);
        const QString parentDir = newInfo.absolutePath();
        const QString cleanMods = m_modsDir.isEmpty()
            ? QString() : QDir::cleanPath(m_modsDir);
        // Adoption never replaces anything: the folder was already there, so
        // a neighbour sharing its name is a separate mod, not the leftovers of
        // an earlier download of this one.
        if (!adoptInPlace && !cleanMods.isEmpty()
            && QDir::cleanPath(parentDir) == cleanMods)
        {
            QDir parent(parentDir);
            const QStringList subs = parent.entryList(
                QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
            const QStringList stale =
                mod_naming::findStaleSiblings(newInfo.fileName(), subs);
            QStringList toDelete;
            for (const QString &sub : stale) {
                const QString oldPath = parent.absoluteFilePath(sub);
                // Purge any modlist rows still pointing at the old path;
                // leaving them behind would show up as "missing mod"
                // rows on the next scan.
                for (int r = m_modList->count() - 1; r >= 0; --r) {
                    ModRow row = m_modList->item(r);
                    if (row == item) continue;
                    if (!mod_row::isMod(row))
                        continue;
                    const QString rmp = row->data(ModRole::ModPath).toString();
                    if (QDir::cleanPath(rmp) == QDir::cleanPath(oldPath))
                        m_modList->removeRow(r);
                }
                // Keep the files if another profile shares this folder.
                if (modPathReferencedByOtherProfile(mod_sharing::cleanModPath(oldPath)))
                    continue;
                toDelete << oldPath;
            }

            // Older BUILDS of the same mod. findStaleSiblings above only sees a
            // literal re-download of the same file; an upgrade lands under a
            // wholly different "<Name>-<id>-<newVersion>-<newTs>" and was
            // invisible to it, which is how mods dirs accumulated nine builds of
            // one mod. The id comes from the row's URL, never from the folder
            // name (titles contain dashes).
            const auto ref =
                parseNexusModUrl(item->data(ModRole::NexusUrl).toString());
            if (ref) {
                const QStringList older = mod_naming::findOlderVersionSiblings(
                    newInfo.fileName(), subs, ref->modId);
                for (const QString &sub : older) {
                    const QString oldPath = parent.absoluteFilePath(sub);
                    if (toDelete.contains(oldPath)) continue;
                    // One mod id can legitimately own several installed folders
                    // (separate files on one Nexus page - e.g. mod 53318 ships
                    // "Dwemer Towers" and "Daedric Beacons" as two mods). So
                    // unlike the same-file case above, a still-referenced folder
                    // is a DIFFERENT mod: skip it, never purge its row.
                    bool referenced = false;
                    for (int r = 0; r < m_modList->count() && !referenced; ++r) {
                        ModRow row = m_modList->item(r);
                        if (row == item) continue;
                        if (!mod_row::isMod(row))
                            continue;
                        for (int role : { ModRole::ModPath, ModRole::IntendedModPath }) {
                            const QString rmp = row->data(role).toString();
                            if (!rmp.isEmpty()
                                && QDir::cleanPath(rmp) == QDir::cleanPath(oldPath))
                                referenced = true;
                        }
                    }
                    if (referenced) continue;
                    if (modPathReferencedByOtherProfile(
                            mod_sharing::cleanModPath(oldPath)))
                        continue;
                    toDelete << oldPath;
                }
            }
            // The actual recursive deletes run off the GUI thread (NTFS mods
            // drive makes them slow); references are already dropped above.
            removeModFoldersAsync(toDelete);
            if (!toDelete.isEmpty())
                statusBar()->showMessage(
                    T("mod_cleaned_siblings").arg(toDelete.size()), 5000);
        }
    }

    // Update flow: if handleNxmUrl reused an installed row, its old folder
    // is captured in prevModPath. The sibling-prefix dedup above misses
    // updates whose archive folder name diverges (different version, hash,
    // etc.), so do an explicit remove here. Skip if the path no longer
    // exists, or if it's outside m_modsDir (paranoia: never recurse-delete
    // arbitrary user paths).
    if (!prevModPath.isEmpty()) {
        const QString cleanOld = QDir::cleanPath(prevModPath);
        const QString cleanRoot = m_modsDir.isEmpty()
            ? QString() : QDir::cleanPath(m_modsDir);
        // Strictly BELOW the root: a row whose path is the mods dir itself
        // would otherwise hand the whole library to a recursive delete.
        const bool insideMods = !cleanRoot.isEmpty()
            && cleanOld.startsWith(cleanRoot + QLatin1Char('/'));
        // Don't delete the old folder if another profile shares it.
        // (prevModPath is already guaranteed != dirPath above, so deferring the
        // delete can't race-wipe the freshly-installed folder.)
        if (insideMods && QDir(prevModPath).exists()
            && !modPathReferencedByOtherProfile(cleanOld)) {
            invalidateModScan(prevModPath);
            removeModFoldersAsync({prevModPath});   // off the GUI thread
            statusBar()->showMessage(T("mod_cleaned_siblings").arg(1), 5000);
        }
    }

    // If the installed folder has a generic name (e.g. "scripts"), try to replace
    // it with the actual Nexus mod title so the list entry is human-readable.
    // The "what counts as generic" decision lives in mod_naming::folderNameLooksGeneric
    // (curated list + Nexus-archive slug regexes + generic-prefix detection).
    const QString folderLc = fi.fileName().toLower();
    const bool genericName = mod_naming::folderNameLooksGeneric(fi.fileName());
    if (item->data(ModRole::CustomName).toString().isEmpty() && genericName)
    {
        QString cachedTitle = item->data(ModRole::NexusTitle).toString().trimmed();
        if (!cachedTitle.isEmpty()) {
            item->setData(ModRole::CustomName, cachedTitle);
            item->setText(cachedTitle);
        } else {
            // NexusTitle not cached yet - try to inherit from a sibling item
            // with the same NexusUrl that already has a proper CustomName.
            // This covers the case where a second version of the same mod is
            // being installed and the async title fetch hasn't completed yet.
            QString nexusUrl = item->data(ModRole::NexusUrl).toString();
            bool inherited = false;
            if (!nexusUrl.isEmpty()) {
                for (int i = 0; i < m_modList->count(); ++i) {
                    ModRow sib = m_modList->item(i);
                    if (sib == item) continue;
                    if (sib->data(ModRole::NexusUrl).toString() != nexusUrl) continue;
                    QString sibName = sib->data(ModRole::CustomName).toString().trimmed();
                    if (!sibName.isEmpty()) {
                        item->setData(ModRole::CustomName, sibName);
                        item->setText(sibName);
                        inherited = true;
                        break;
                    }
                    // Also try the sibling's NexusTitle.
                    QString sibTitle = sib->data(ModRole::NexusTitle).toString().trimmed();
                    if (!sibTitle.isEmpty()) {
                        item->setData(ModRole::CustomName, sibTitle);
                        item->setText(sibTitle);
                        inherited = true;
                        break;
                    }
                }
            }
            // Fall back to async fetch if no sibling had a usable name.
            if (!inherited && !nexusUrl.isEmpty()) {
                if (const auto ref = parseNexusModUrl(nexusUrl))
                    fetchNexusTitle(ref->game, ref->modId, item, /*setAsCustomName=*/true);
            }
        }
    }

    // Hard-coded renames for mods whose folder name is too terse or
    // misleading to be useful as a display name.  Table lives in
    // mod_naming::hardcodedRename.
    if (item->data(ModRole::CustomName).toString().isEmpty()) {
        const QString rename = mod_naming::hardcodedRename(fi.fileName());
        if (!rename.isEmpty()) {
            item->setData(ModRole::CustomName, rename);
            item->setText(rename);
        }
    }

    // If no custom name yet and the folder carries a Nexus version chain
    // (e.g. "Shishi - Redoran Outpost-57535-v1-1-1760726463"), strip the
    // trailing IDs/versions/timestamp and use the human-readable prefix.
    if (item->data(ModRole::CustomName).toString().isEmpty()) {
        const QString cleanName = mod_naming::stripTrailingVersionChain(fi.fileName());
        if (!cleanName.isEmpty()) {
            item->setData(ModRole::CustomName, cleanName);
            item->setText(cleanName);
        }
    }

    statusBar()->showMessage(T("status_mod_added").arg(fi.fileName()), 4000);

    // Remove any not-installed placeholder for the same mod that might have
    // been left behind - e.g. an MO2-imported name-only entry after the user
    // installed the mod via "Search on Nexus".  Match on NexusUrl (when set)
    // or CustomName/NexusTitle (case-insensitive) to catch the no-meta.ini case.
    // If the async title fetch hasn't arrived yet CustomName may still be empty;
    // a second pass runs in onTitleFetched to catch that race.
    purgeDuplicatePlaceholders(item);

    QElapsedTimer saveTimer;
    saveTimer.start();
    saveModList();         // reconciles loadOrderRef() (adds the new plugins)
    qCDebug(logging::lcInstall) << "post-install saveModList ms=" << saveTimer.elapsed();
    // LOOT sorting is on-demand now - toolbar button "Sort with LOOT".
    updateModCount();
    scheduleConflictScan();

    QApplication::restoreOverrideCursor();   // done with the synchronous work

    // Post-install prompts (groundcover / splash / bundled-patch re-enable).
    // Each is self-guarding (no-op when not applicable); the "what counts as X"
    // detection lives in post_install:: so it's unit-testable.
    runGroundcoverHelper(item, fi.absoluteFilePath());
    runSplashScreenHelper(fi.absoluteFilePath());
    offerBundledPatchReenable(item);

    // Under nv-rs a DLL has nothing to load it (nvrs.h). The mod stays - the
    // rest of it is data the engine reads as it always did - but the part of
    // it that was the DLL is not there, and that is worth one sentence now
    // rather than a hunt through the game later. The forbidden list is what
    // refuses the known ones outright; this names the rest.
    // A scripted (C#) FOMOD: installed as it came, because nothing can run the
    // installer - say so, and name the options it would have offered. Without
    // this the install looks finished and the game loads almost none of it
    // (fomodwizard.h). The reinstall path lands here too, so a re-download
    // cannot quietly undo a layout the user built by hand.
    if (const QString scripted = FomodWizard::findScriptedFomodRoot(fi.absoluteFilePath());
        !scripted.isEmpty()) {
        const QStringList options = FomodWizard::scriptedFomodOptions(scripted);
        ui::warn(this, T("fomod_scripted_title"),
                 T("fomod_scripted_body")
                     .arg(item->text(),
                          options.isEmpty() ? T("fomod_scripted_no_options")
                                            : options.join(QStringLiteral("\n  \u2022 "))
                                                  .prepend(QStringLiteral("  \u2022 "))));
    }

    if (const GameAdapter *a = GameAdapterRegistry::find(currentGameId()); a && a->isNvRs()) {
        const QString     gameId = currentGameId();
        const QString     modDir = fi.absoluteFilePath();
        const QStringList dlls   = nvrs::dllPayload(modDir);
        const QStringList known  = Settings::acknowledgedDlls(gameId);
        if (!dlls.isEmpty() && !nvrs::isAcknowledged(known, modDir, dlls)) {
            // A checkbox on the box, so this stays a raw QMessageBox rather
            // than a ui:: helper (see prompts.h scope): "I know" is per mod,
            // and holds until that mod's DLLs change.
            QMessageBox box(this);
            box.setIcon(QMessageBox::Warning);
            box.setWindowTitle(T("nvrs_dll_warn_title"));
            box.setText(T("nvrs_dll_warn_body").arg(item->text(), dlls.join(QLatin1Char('\n'))));
            auto *ack = new QCheckBox(T("nvrs_dll_ack_checkbox"), &box);
            box.setCheckBox(ack);
            box.exec();
            if (ack->isChecked())
                Settings::setAcknowledgedDlls(
                    gameId, nvrs::pruneAcknowledged(nvrs::acknowledge(known, modDir, dlls)));
        }
    }

    // A package for a third-party installer. Deploying it would place a file
    // the engine never reads and report success, so say what it is - and, the
    // half that matters, that the tool which CAN apply it and this app's
    // deploy will undo each other.
    if (const GameAdapter *a = GameAdapterRegistry::find(currentGameId()); a) {
        const GameAdapter::ExternalInstaller inst = a->externalInstaller();
        const QStringList                    pkgs = inst.isEmpty()
                                                        ? QStringList{}
                                                        : launch_warnings::externalInstallerPackages(
                                           fi.absoluteFilePath(), inst.exts);
        if (!pkgs.isEmpty())
            ui::warn(this, T("external_installer_title"),
                     T("external_installer_body")
                         .arg(item->text(),
                              pkgs.join(QStringLiteral("\n  \u2022 "))
                                  .prepend(QStringLiteral("  \u2022 ")),
                              inst.name, inst.url, a->displayName(),
                              a->looseArchiveSubdir(), inst.doc));
    }

    warnAboutUnmetMasters(fi.absoluteFilePath(), item->text());

    // User-perceived "grey freeze" on Add/Update lands here - the modal prompts
    // above (groundcover/splash/patches) are excluded only because
    // QMessageBox::exec() blocks; everything else is wall-clock UI-thread time.
    qCInfo(logging::lcModList).nospace()
        << "addModFromPath ms=" << addTimer.elapsed()
        << " name='" << QFileInfo(dirPath).fileName() << "'";
}

// A mod installed with a hole in it: one of its plugins needs a master file
// that nothing in the list provides.
//
// The deploy already refuses to activate such a plugin - the game would stop
// loading on it - and the deploy report says which file is missing. That is
// correct and too late: until the next deploy the row reads "installed", in
// green, and the mod does nothing. Lux 7.0 arrived without Lux - Resources.esp
// on 2026-12-20; twelve plugins (Lux, Lux Orbis, every patch and both Spanish
// translations) stayed out of the game, the cave looked exactly as it had, and
// the only account of it was a log line nobody reads.
//
// EMPTY OR COMPLETE, never partial - the same rule the FOMOD master pass above
// spells out. A half-gathered picture of what the list provides makes a
// satisfied master look missing, and a false "this mod is broken" right after
// an install is worse than the silence it replaces. Any row that says
// installed but has no readable folder is a hole in the evidence, and the
// check stands down.
void MainWindow::warnAboutUnmetMasters(const QString &modRoot, const QString &label)
{
    const GameAdapter *a = GameAdapterRegistry::find(currentGameId());
    if (!a || a->dataSubdir().isEmpty()) return; // not a Data/-deploying game

    const QStringList exts = plugins::contentExtensions();

    // This mod's own plugins, and the masters each declares. A sibling from
    // the same archive counts as present: a multi-plugin mod whose patch
    // needs its own main file is not broken.
    QList<QPair<QString, QStringList>> mastersOfPlugins;
    QSet<QString>                      present;
    for (const auto &dir : m_scans->cachedDataFolders(modRoot, exts))
        for (const QString &f : dir.second) {
            present.insert(f.toLower());
            const plugins::Masters m =
                plugins::readMasters(dir.first + QLatin1Char('/') + f);
            if (m.ok && !m.names.isEmpty()) mastersOfPlugins.append({f, m.names});
        }
    if (mastersOfPlugins.isEmpty()) return;

    // What the game folder holds: its own masters, the DLC, Creation Club,
    // and anything put there by hand or by an earlier deploy.
    const QString dataDir = Settings::dataDir(currentGameId());
    if (dataDir.isEmpty() || !QFileInfo::exists(dataDir)) return;
    for (const QString &f : QDir(dataDir).entryList(
             {QStringLiteral("*.esm"), QStringLiteral("*.esp"), QStringLiteral("*.esl")},
             QDir::Files))
        present.insert(f.toLower());

    // And what the rest of the list would deploy.
    for (const ModEntry &row : m_model.all()) {
        if (!row.isMod() || !row.isInstalled()) continue;
        if (row.modPath.isEmpty() || !QFileInfo::exists(row.modPath)) return; // a hole
        for (const auto &dir : m_scans->cachedDataFolders(row.modPath, exts))
            for (const QString &f : dir.second) present.insert(f.toLower());
    }

    const QList<bethesda_loadorder::Held> held =
        post_install::unmetMasters(mastersOfPlugins, present);
    if (held.isEmpty()) return;
    const QList<bethesda_loadorder::MissingMaster> groups =
        bethesda_loadorder::missingMasters(held);
    if (groups.isEmpty()) return;

    QStringList lines;
    for (const auto &g : groups)
        lines << T("install_missing_master_line")
                     .arg(g.master, g.neededBy.join(QStringLiteral(", ")));
    qCWarning(logging::lcModList).noquote()
        << "install:" << label << "needs" << groups.size()
        << "file(s) nothing in the list provides:" << lines.join(QStringLiteral(" | "));
    ui::warn(this, T("install_missing_master_title"),
             T("install_missing_master_body")
                 .arg(label, QString::number(held.size()),
                      lines.join(QStringLiteral("\n"))));
}

// Dispatcher for engine-specific config-file sync. Each supported game has its
// own conventions (openmw.cfg, Oblivion.ini plugin list, Skyrim's Plugins.txt…);
// this hook routes to the appropriate writer based on the active profile.
// Currently only Morrowind is wired - other games no-op so the user can still
// use the organizer for ordering/annotation without corrupting their config.
// Self-heal mods whose stored ModPath is an empty / wrong folder. The most
// common cause is an old FOMOD install where the wizard produced an empty
// "fomod_install" subdirectory but the real plugins live in sibling folders
// ("00 Core/OAAB_Data.esm" etc). Without this, the mod's scan returns no
// plugins and OpenMW fails with "Unable to find dependent file: …".
//
// If collectDataFolders() finds nothing at ModPath, try in order:
//   1. One level up - if the parent has plugins anywhere under it, rebind there.
//   2. A sibling in the mods dir sharing the same Nexus stem (e.g. empty
//      "OAAB_Data" -> "OAAB_Data-49042-2-5-…"). Happens when a reinstall
//      renames the sanitized folder but leaves the original extraction behind.
// Silent; the user just sees missing-master icons clear.
void MainWindow::repairEmptyModPaths()
{
    static const QStringList contentExts{".esp", ".esm", ".omwaddon", ".omwscripts"};

    const QString modsRootAbs = QFileInfo(m_modsDir).absoluteFilePath();

    // Sweep crash-leftover ".__deleting__" temp folders: removeFoldersAsync
    // renames a folder to "<name>.__deleting__" synchronously and byte-deletes
    // it on a worker; a hard kill mid-delete can leave the renamed husk behind.
    // Clean any such husks at startup (off-thread) so they don't accumulate.
    if (!modsRootAbs.isEmpty()) {
        const QStringList husks = QDir(modsRootAbs).entryList(
            {QStringLiteral("*.__deleting__*")}, QDir::Dirs | QDir::NoDotAndDotDot);
        if (!husks.isEmpty()) {
            QStringList abs;
            for (const QString &n : husks) abs << QDir(modsRootAbs).filePath(n);
            (void)QtConcurrent::run([abs]() {
                for (const QString &p : abs) QDir(p).removeRecursively();
            });
        }
    }

    // First, heal any damage a previous buggy run of this function did:
    // entries whose ModPath is the mods-root directory itself.  Rebinding
    // to the mods root made those items "own" the entire library - they'd
    // all report the same missing-master tooltips because they all scanned
    // every mod at once.  Treat them as broken placeholders: demote to
    // not-installed so the user can re-install them cleanly.
    int healed = 0;
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow item = m_modList->item(i);
        if (!mod_row::isMod(item)) continue;
        QString modPath = item->data(ModRole::ModPath).toString();
        if (modPath.isEmpty() || modsRootAbs.isEmpty()) continue;
        if (QFileInfo(modPath).absoluteFilePath() != modsRootAbs) continue;

        item->setData(ModRole::ModPath,       QString());
        mod_row::setInstallStatus(item, InstallStatus::NotInstalled);
        item->setData(ModRole::HasMissingMaster, false);
        item->setData(ModRole::MissingMasters,   QStringList());
        item->setData(ModRole::ModSize,          QVariant());
        // Restore a plain display name (strip any "⠋ installing…" prefix).
        QString name = item->data(ModRole::CustomName).toString();
        if (name.isEmpty()) name = item->text();
        if (name.startsWith(QStringLiteral("⠋ "))) name = name.mid(2);
        if (!name.isEmpty()) item->setText(name);
        item->setToolTip(QString());
        ++healed;
    }

    // Build the set of ModPaths that are ALREADY in use, so rebinding never
    // creates duplicates below.
    QSet<QString> pathsInUse;
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &item = modRows.at(i);
        if (!item.isMod()) continue;
        QString p = item.modPath;
        if (!p.isEmpty()) pathsInUse.insert(QFileInfo(p).absoluteFilePath());
    }

    bool changed = (healed > 0);
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow item = m_modList->item(i);
        if (!mod_row::isMod(item)) continue;
        // InstallStatus 2 = currently installing - leave those alone. We also
        // handle status 0: loadModList() demotes a mod to "not installed" when
        // its ModPath exists but is empty (OAAB_Data reinstall-leftover case).
        // Without this branch the sibling rescue below never runs.
        if (mod_row::isInstalling(item)) continue;

        QString modPath = item->data(ModRole::ModPath).toString();
        if (modPath.isEmpty()) continue;
        if (!collectDataFolders(modPath, contentExts).isEmpty()) continue;
        // Resource-only mods (shaders, textures, sounds) have no plugins but
        // are correctly installed - don't try to rebind or demote them.
        if (!plugins::collectResourceFolders(modPath).isEmpty()) continue;

        QString rebind;

        // Strategy 1: rebind to parent if it contains plugins anywhere under
        // it (common for FOMOD installs where the real content sits one
        // directory up from the empty "fomod_install").
        QString parent = QFileInfo(modPath).absoluteDir().absolutePath();
        bool parentQualifies =
            !parent.isEmpty() && parent != modPath &&
            // Must be strictly inside the mods dir. Binding AT the root makes
            // this item "own" every mod in the library - that broke before.
            !modsRootAbs.isEmpty() && parent.startsWith(modsRootAbs + "/") &&
            !pathsInUse.contains(parent) &&
            !collectDataFolders(parent, contentExts).isEmpty();
        if (parentQualifies) rebind = parent;

        // Strategy 2: rebind to a sibling whose folder name shares the same
        // Nexus stem.  This catches the "reinstall left the old extraction
        // behind" case: modPath points at a freshly-created empty sanitized
        // folder, but the real plugins still live in the archive-named
        // sibling (e.g. "OAAB_Data" vs "OAAB_Data-49042-2-5-1-…").
        if (rebind.isEmpty()) {
            QString stem = nexusNameStem(QFileInfo(modPath).fileName());
            // Require a meaningfully long stem so we don't match stray
            // folders that happen to share one-letter prefixes.
            if (stem.size() >= 3 && !modsRootAbs.isEmpty() &&
                QFileInfo(modPath).absolutePath() == modsRootAbs) {
                QDir root(modsRootAbs);
                const QStringList siblings =
                    root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
                QString best;
                int bestScore = 0;
                for (const QString &sib : siblings) {
                    if (sib == QFileInfo(modPath).fileName()) continue;
                    if (sib.contains(QStringLiteral(".__deleting__"))) continue;
                    if (nexusNameStem(sib) != stem)           continue;
                    QString abs = QDir(modsRootAbs).filePath(sib);
                    if (pathsInUse.contains(abs)) continue;
                    const auto folders = collectDataFolders(abs, contentExts);
                    if (folders.isEmpty()) continue;
                    int score = 0;
                    for (const auto &p : folders) score += p.second.size();
                    if (score > bestScore) {
                        bestScore = score;
                        best = abs;
                    }
                }
                if (!best.isEmpty()) rebind = best;
            }
        }

        // Strategy 3: sibling-by-modId rescue. modPath missing + parseable
        // NexusUrl -> scan modsRoot for a folder name containing "-<modId>-".
        // Catches cross-machine sync where each machine has a different version
        // of the same modId (Strategy 2 misses dive-into-single-subdir installs;
        // its absolutePath==modsRootAbs gate only fires at modsRoot). On hit:
        // rebind, flag UpdateAvailable, stash the original path in
        // IntendedModPath so saveModList keeps writing it (else machines ping-
        // pong on every sync).
        if (rebind.isEmpty()) {
            const QString nexusUrl = item->data(ModRole::NexusUrl).toString();
            static const QRegularExpression reModId(
                QStringLiteral(R"(/mods/(\d+)\b)"));
            const auto m = reModId.match(nexusUrl);
            if (m.hasMatch() && !modsRootAbs.isEmpty()) {
                const QString modIdTag =
                    QStringLiteral("-") + m.captured(1) + QStringLiteral("-");
                // Walk up to the child-of-modsRoot ancestor of modPath:
                // "/mods/X" -> "X", "/mods/X/Y/Z" -> "X". Keep the tail "Y/Z"
                // to re-apply under the chosen sibling, preserving a dive-into-
                // single-subdir install's deeper entry point.
                const QString absModPath =
                    QFileInfo(modPath).absoluteFilePath();
                QString topName;
                {
                    QString cur = absModPath;
                    while (!cur.isEmpty()) {
                        QString par = QFileInfo(cur).absolutePath();
                        if (par == modsRootAbs) {
                            topName = QFileInfo(cur).fileName();
                            break;
                        }
                        if (par == cur || par.isEmpty()) break;
                        cur = par;
                    }
                }
                if (!topName.isEmpty()) {
                    const QString wrapper =
                        QDir(modsRootAbs).filePath(topName);
                    const QString tail =
                        QDir(wrapper).relativeFilePath(absModPath);
                    QDir root(modsRootAbs);
                    const QStringList siblings =
                        root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
                    QString best;
                    int bestScore = 0;
                    for (const QString &sib : siblings) {
                        if (sib == topName)           continue;
                        if (sib.contains(QStringLiteral(".__deleting__"))) continue;
                        if (!sib.contains(modIdTag))  continue;
                        const QString sibAbs =
                            QDir(modsRootAbs).filePath(sib);
                        if (pathsInUse.contains(sibAbs)) continue;
                        // Try the tailed inner path first (matches the
                        // original dive-into-single-subdir install), fall
                        // back to the wrapper if the tail doesn't exist
                        // in the sibling.
                        QString candidate =
                            (tail.isEmpty() || tail == ".")
                                ? sibAbs
                                : QDir(sibAbs).filePath(tail);
                        auto folders =
                            collectDataFolders(candidate, contentExts);
                        if (folders.isEmpty() && candidate != sibAbs) {
                            candidate = sibAbs;
                            folders = collectDataFolders(candidate, contentExts);
                        }
                        if (folders.isEmpty()) continue;
                        int score = 0;
                        for (const auto &p : folders) score += p.second.size();
                        if (score > bestScore) {
                            bestScore = score;
                            best = candidate;
                        }
                    }
                    if (!best.isEmpty()) {
                        rebind = best;
                        item->setData(ModRole::IntendedModPath, modPath);
                        item->setData(ModRole::UpdateAvailable, true);
                    }
                }
            }
        }

        if (rebind.isEmpty()) continue;

        item->setData(ModRole::ModPath, rebind);
        item->setToolTip(rebind);
        // Also promote to "installed" so syncOpenMWConfig() actually writes
        // the data= and content= lines for this mod.  Without this flip an
        // item rebound from an empty folder stays at status=0 (set by
        // loadModList because the original folder was empty) and OpenMW
        // never sees the plugins even though ModPath is now correct.
        mod_row::setInstallStatus(item, InstallStatus::Installed);
        pathsInUse.insert(rebind);
        changed = true;
    }
    if (changed) saveModList();
    // Caller runs syncGameConfig() + scanMissingMasters() right after us, so
    // the rescued data= / content= lines land in openmw.cfg on this same
    // launch without needing an extra refresh here.
}

// Pull the Nexus mod ID out of a Nexus archive filename.  The format Nexus
// serves is consistently "<Title>-<modId>-<v>-<v>-<timestamp>.{zip,7z,rar}"
// (e.g. "Fonts-46854-1-0-1559397215.zip" → 46854).  Returns -1 if the name
// doesn't match the shape, so user-renamed archives fall through to the
// "new placeholder" path instead of accidentally hijacking a row.
static int modIdFromArchiveName(const QString &archiveFileName)
{
    // One implementation, in download_watch, because the watcher needs the
    // same answer. It also anchors on the trailing timestamp instead of
    // taking the second dash-separated field, which used to give up on any
    // mod whose own name contains a hyphen ("Ultimate-Texture-Pack-135-...").
    return download_watch::nexusModIdFromFileName(archiveFileName);
}

// Look up a "pending" row that's already waiting for this archive.  A row
// qualifies if it's not-yet-installed (status 0 or 2), has a Nexus URL with
// the same mod ID as the archive filename, and that URL is in the archive's
// Nexus section.  Used by installLocalArchive to route a manual drag-drop back
// to the row the user clicked Install on (or that came down from a synced
// modlist), instead of creating a duplicate entry.
//
// The section, not the profile id: they differ for Skyrim AE (its mods are
// skyrimspecialedition's) and for Mafia III, whose two sections each number
// their mods from 1.
static ModRow findPendingRowForModId(ModListView *list, int modId,
                                     const QString &nexusDomain)
{
    if (!list || modId <= 0) return nullptr;
    const QString gameLc = nexusDomain.toLower();
    for (int i = 0; i < list->count(); ++i) {
        ModRow it = list->item(i);
        if (!it) continue;
        if (!mod_row::isMod(it)) continue;
        if (mod_row::isInstalled(it)) continue;   // already installed - don't clobber
        const QString url = it->data(ModRole::NexusUrl).toString();
        if (url.isEmpty()) continue;
        const auto ref = parseNexusModUrl(url);
        if (!ref) continue;
        if (!gameLc.isEmpty() && ref->game.toLower() != gameLc) continue;
        if (ref->modId == modId) return it;
    }
    return nullptr;
}

void MainWindow::installLocalArchive(const QString &archivePath,
                                     const QString &nexusUrlHint)
{
    QFileInfo srcFi(archivePath);
    if (!srcFi.exists() || !srcFi.isFile()) return;

    // extractAndAdd deletes the archive after success.  To avoid nuking the
    // user's source file, copy it into m_modsDir under a non-colliding name
    // and hand that copy off.  If the source already IS inside m_modsDir
    // (e.g. user downloaded manually and dropped from there), we use it in
    // place - same net effect.
    // Where the archive will be worked on. The copy itself waits until the
    // row exists and then runs on a worker: a 2 GB archive dragged in from
    // the downloads folder used to be copied here, on the GUI thread, before
    // anything was on screen - the window simply stopped responding, with no
    // row, no progress and no cursor (GitHub issue #2).
    QString workingArchive;
    bool    mustCopy = false;
    QString modsRootAbs = QFileInfo(m_modsDir).absoluteFilePath();
    if (srcFi.absoluteFilePath().startsWith(modsRootAbs + "/")) {
        workingArchive = srcFi.absoluteFilePath();
    } else {
        QDir().mkpath(m_modsDir);
        QString candidate = QDir(m_modsDir).filePath(srcFi.fileName());
        int suffix = 1;
        while (QFileInfo::exists(candidate)) {
            // Keep the extension only when there is one - an extensionless
            // drop (a bare CDN token) would otherwise become "name_2." with a
            // dangling dot.
            const QString ext = srcFi.suffix();
            const QString rebuilt = ext.isEmpty()
                ? QString("%1_%2").arg(srcFi.completeBaseName()).arg(++suffix)
                : QString("%1_%2.%3").arg(srcFi.completeBaseName())
                                     .arg(++suffix).arg(ext);
            candidate = QDir(m_modsDir).filePath(rebuilt);
        }
        workingArchive = candidate;
        mustCopy       = true;
    }

    // Match against an existing row when the archive filename embeds a Nexus
    // mod ID.  This is how manual-download mods (e.g. True Type Fonts for
    // OpenMW) rejoin the row that was waiting for them - the user right-
    // clicks Install, sees the "manual download required" dialog, downloads
    // from Nexus, drags the archive onto Nerevarine, and the waiting row
    // gets adopted as the placeholder instead of a stranger duplicate
    // appearing at the bottom of the list.
    const QString gameId = m_profiles->isEmpty() ? QString() : currentProfile().id;
    const int archiveModId = modIdFromArchiveName(srcFi.fileName());
    // The Nexus section the archive is from: the one the caller worked out
    // (a caught download), else the game's own. A game with two (Mafia III)
    // numbers its mods in each from 1, so there a bare mod id names a
    // different mod in each and no row is adopted on a guess.
    QString archiveDomain;
    if (const auto hint = parseNexusModUrl(nexusUrlHint)) {
        archiveDomain = hint->game;
    } else if (!gameId.isEmpty()) {
        const QStringList domains = nexusDomainsFor(gameId);
        if (domains.size() == 1) archiveDomain = domains.first();
    }
    ModRow placeholder =
        archiveDomain.isEmpty()
            ? nullptr
            : findPendingRowForModId(m_modList, archiveModId, archiveDomain);

    // The archive can also be the newer version of a mod already installed -
    // since Update All, often the one a row is waiting for by hand: the file
    // has no Mod Manager Download button (the author switched it off, as
    // Tamriel Rebuilt's main file has) or the account is free and the manual
    // route was taken. findPendingRowForModId skips installed rows on
    // purpose, so route that case the way the nxm:// drop does: a row marked
    // AwaitingUpdateDownload is a Replace with no question asked, any other
    // installed match gets the Replace / Merge / Separate choice. Before this
    // the new version landed as a second row at the bottom, the old one still
    // in place and still flagged.
    if (!placeholder && archiveModId > 0 && !archiveDomain.isEmpty()) {
        const QString &nexusGame = archiveDomain;
        // A dropped archive carries no file id, so only a LONE waiting row of
        // the page is taken as the one it is for; with several waiting (a
        // main and an optional file both updated) the question names them.
        ModRow waiting      = nullptr;
        int    awaitingRows = 0;
        for (int i = 0; i < m_modList->count(); ++i) {
            ModRow it = m_modList->item(i);
            if (!mod_row::isMod(it) || !mod_row::isInstalled(it)) continue;
            if (!it->data(ModRole::AwaitingUpdateDownload).toBool()) continue;
            const auto ref = parseNexusModUrl(it->data(ModRole::NexusUrl).toString());
            if (ref && ref->modId == archiveModId &&
                ref->game.compare(nexusGame, Qt::CaseInsensitive) == 0) {
                ++awaitingRows;
                waiting = it;
            }
        }
        if (awaitingRows != 1) waiting = nullptr;
        ReinstallChoice choice = ReinstallChoice::NotInstalled;
        int             row    = -1;
        if (waiting) {
            waiting->setData(ModRole::AwaitingUpdateDownload, QVariant());
            waiting->setData(ModRole::AwaitingFileId, QVariant());
            choice = ReinstallChoice::Replace;
            row    = m_modList->row(waiting);
        } else {
            choice =
                confirmReinstallIfInstalled(nexusGame, archiveModId, nullptr, true, &row);
        }
        if (choice == ReinstallChoice::Cancel) return;
        if (choice == ReinstallChoice::Replace || choice == ReinstallChoice::Merge) {
            if (row >= 0) {
                placeholder = m_modList->item(row);
                const QString currentPath =
                    placeholder->data(ModRole::ModPath).toString();
                if (choice == ReinstallChoice::Merge) {
                    if (!currentPath.isEmpty())
                        placeholder->setData(ModRole::MergeTargetPath, currentPath);
                } else if (!currentPath.isEmpty() &&
                           placeholder->data(ModRole::PrevModPath).toString().isEmpty()) {
                    // Replace: the old folder goes once the install lands
                    // (addModFromPath consumes PrevModPath).
                    placeholder->setData(ModRole::PrevModPath, currentPath);
                }
            }
        }
        // Separate falls through to a fresh placeholder beside the existing row.
    }

    if (placeholder) {
        // Adopt the existing row.  Switch it into "installing" state so the
        // delegate paints it with the spinner, preserve CustomName and URL.
        QString existingName = placeholder->data(ModRole::CustomName).toString();
        if (existingName.isEmpty()) existingName = placeholder->text();
        placeholder->setText(QString("⠋ %1 (%2)").arg(
            T("status_installing_label"), existingName));
        mod_row::setInstallStatus(placeholder, InstallStatus::Installing);
        placeholder_state::setBusyFlags(placeholder);
        m_modList->scrollToItem(placeholder);
    } else {
        // No matching row - fresh local install, build a placeholder from
        // the archive's base name as we always did.
        ModEntry ph = ModEntry::named(
            QString("⠋ %1 (%2)").arg(T("status_installing_label"),
                                      srcFi.completeBaseName()));
        ph.installStatus = int(InstallStatus::Installing);
        ph.dateAdded     = QDateTime::currentDateTime();
        ph.checked       = true;
        placeholder_state::setBusyFlags(ph);
        placeholder = m_modList->addItem(ph);
        m_modList->scrollToItem(placeholder);
    }
    // A hand-downloaded mod keeps its mod page when the caller could work out
    // which one it came from, so it still gets update checks. Never overwrites
    // a URL an adopted row already has - that one came from Nexus itself.
    if (!nexusUrlHint.isEmpty()
        && placeholder->data(ModRole::NexusUrl).toString().isEmpty())
        placeholder->setData(ModRole::NexusUrl, nexusUrlHint);
    saveModList();

    if (!mustCopy) {
        statusBar()->showMessage(
            T("status_downloaded_extracting").arg(srcFi.fileName()), 4000);
        if (const auto r = extractAndAdd(workingArchive, placeholder); !r) {
            qCWarning(logging::lcInstall)
                << "extractAndAdd for dropped/reinstalled archive failed:" << r.error();
        }
        return;
    }

    // Taking a copy, because extractAndAdd deletes the archive it works on and
    // that one is the user's own file. Off the GUI thread; the row shows its
    // spinner meanwhile.
    statusBar()->showMessage(T("status_copying_archive").arg(srcFi.fileName()), 0);
    const QUuid rowId   = mod_row::rowId(placeholder);
    const QString src   = srcFi.absoluteFilePath();
    const QString dest  = workingArchive;
    const QString shown = srcFi.fileName();
    async::guarded(this,
        [src, dest](MainWindow *) { return QFile::copy(src, dest); },
        [rowId, dest, shown](MainWindow *self, bool ok) {
            ModRow row = self->rowById(rowId);
            if (!ok) {
                self->statusBar()->clearMessage();
                ui::warn(self, T("file_error_title"), T("file_error_write").arg(dest));
                // Leave no half-written copy behind for the next install to
                // trip over, and give the row back to the user.
                QFile::remove(dest);
                if (row) {
                    if (!placeholder_state::restoreInstalled(row))
                        placeholder_state::resetToNotInstalled(row, shown);
                    self->saveModList();
                }
                return;
            }
            if (!row) {            // the row went away while the copy ran
                QFile::remove(dest);
                return;
            }
            self->statusBar()->showMessage(
                T("status_downloaded_extracting").arg(shown), 4000);
            if (const auto r = self->extractAndAdd(dest, row); !r) {
                qCWarning(logging::lcInstall)
                    << "extractAndAdd for dropped/reinstalled archive failed:" << r.error();
            }
        });
}


// -- caught downloads ---------------------------------------------------
//
// For a game Nexus has no mod-manager download button for, every file is a
// manual download and no nxm:// link ever arrives. The next best thing is to
// notice the file landing in the browser's download folder. See
// download_watch.h for why this is scoped to those games only.

void MainWindow::updateDownloadWatch()
{
    const GameAdapter *adapter = m_profiles->isEmpty()
        ? nullptr : GameAdapterRegistry::find(currentProfile().id);
    const bool want = adapter && adapter->manualDownloadsOnly()
                   && Settings::watchDownloads();

    if (!want) {
        if (m_dlWatch) { m_dlWatch->stop(); m_dlWatch->deleteLater(); m_dlWatch = nullptr; }
        if (m_stickyKind == StickyKind::CaughtDownload) {
            m_stickyKind = StickyKind::ViewSort;
            m_caughtDownload.clear();
            if (m_notify) m_notify->hideSticky();
        }
        return;
    }
    if (m_dlWatch) return;   // already watching for this profile

    m_dlWatch = new download_watch::Watcher(this);
    connect(m_dlWatch, &download_watch::Watcher::archiveReady, this,
            [this](const QString &path) {
        // A banner rather than a dialog: a download finishing is not a reason
        // to interrupt whatever the user is doing, and the file will still be
        // there in a minute.
        m_caughtDownload = path;
        m_stickyKind     = StickyKind::CaughtDownload;
        if (m_notify)
            m_notify->showSticky(T("download_caught_banner")
                                     .arg(QFileInfo(path).fileName(),
                                          currentProfile().displayName),
                                 QStringLiteral("#1a6fa8"));
    });
    m_dlWatch->start({}, [](const QString &p) { return isInstallableArchiveSuffix(p); });
}

void MainWindow::onDownloadCaught(const QString &path)
{
    if (path.isEmpty() || !QFileInfo::exists(path)) return;

    const QString file = QFileInfo(path).fileName();
    const int modId = download_watch::nexusModIdFromFileName(file);
    const QStringList domains =
        m_profiles->isEmpty() ? QStringList() : nexusDomainsFor(currentProfile().id);
    // A game with two Nexus sections numbers its mods in each from 1, so the
    // id in the file name is a different mod in each (Mafia III: mafia3 and
    // mafia3definitiveedition). Attaching the first section's page would give
    // the row another mod's name, updates and duplicate check - so find out.
    if (modId > 0 && domains.size() > 1) {
        resolveCaughtSection(path, modId, domains);
        return;
    }
    const QString url = (modId > 0 && !domains.isEmpty())
                            ? nexusModUrl(domains.first(), modId)
                            : QString();
    confirmCaughtDownload(path, url);
}

void MainWindow::confirmCaughtDownload(const QString &path, const QString &url)
{
    const QString file = QFileInfo(path).fileName();
    const QString body = url.isEmpty()
        ? T("download_caught_confirm").arg(file, currentProfile().displayName)
        : T("download_caught_confirm_nexus").arg(file, currentProfile().displayName, url);
    if (!ui::confirm(this, T("download_caught_title"), body)) {
        if (m_dlWatch) m_dlWatch->ignore(path);
        return;
    }
    installLocalArchive(path, url);
}

// How long the section lookup may take before the user is asked instead. Two
// small requests; a section that has not answered by then is not going to
// matter more than the install it is holding up.
static constexpr int kSectionLookupMs = 10000;

void MainWindow::resolveCaughtSection(const QString &path, int modId,
                                      const QStringList &domains)
{
    if (!m_nexus || !m_nexus->hasApiKey()) {
        askCaughtSection(path, modId, domains);
        return;
    }
    // Each section is asked for that mod id's files; the one whose list
    // names this very archive is where it came from.
    struct Lookup {
        QList<game_match::SectionReply> replies;
        int                             waiting = 0;
        bool                            settled = false;
    };
    auto st = std::make_shared<Lookup>();
    for (const QString &d : domains) st->replies.append({d, std::nullopt});
    st->waiting = int(domains.size());

    const QString        file = QFileInfo(path).fileName();
    QPointer<MainWindow> self(this);
    const auto           settle = [self, st, path, modId, domains, file] {
        if (!self || st->settled) return;
        st->settled = true;
        self->statusBar()->clearMessage();
        const QString picked = game_match::pickSection(file, st->replies);
        qCInfo(logging::lcNexus).noquote()
            << "caught download:" << file << "-"
            << (picked.isEmpty() ? QStringLiteral("no section lists it, asking")
                                 : QStringLiteral("listed by %1").arg(picked));
        if (picked.isEmpty())
            self->askCaughtSection(path, modId, domains);
        else
            self->confirmCaughtDownload(path, nexusModUrl(picked, modId));
    };

    statusBar()->showMessage(T("download_caught_checking").arg(file));
    for (int i = 0; i < domains.size(); ++i) {
        QNetworkReply *reply = m_nexus->requestModFiles(domains[i], modId);
        connect(reply, &QNetworkReply::finished, this, [reply, st, i, settle] {
            reply->deleteLater();
            if (st->settled) return;
            const int status =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (reply->error() == QNetworkReply::NoError) {
                if (const auto files = NexusClient::parseFilesList(reply->readAll())) {
                    QStringList names;
                    for (const NexusClient::FileEntry &f : *files) names << f.fileName;
                    st->replies[i].fileNames = names;
                }
            } else if (status == 404) {
                // No mod of that number in this section, so not from here.
                st->replies[i].fileNames = QStringList();
            }
            if (--st->waiting == 0) settle();
        });
    }
    QTimer::singleShot(kSectionLookupMs, this, settle);
}

void MainWindow::askCaughtSection(const QString &path, int modId,
                                  const QStringList &domains)
{
    const QString file = QFileInfo(path).fileName();
    QStringList   pages;
    for (const QString &d : domains) pages << nexusModUrl(d, modId);

    // One button per section, so this question is also the install
    // confirmation - raw QMessageBox for the custom buttons (prompts.h scope).
    QMessageBox box(this);
    box.setWindowTitle(T("download_caught_title"));
    box.setIcon(QMessageBox::Question);
    box.setText(
        T("download_caught_which_section")
            .arg(file, currentProfile().displayName, pages.join(QLatin1Char('\n'))));
    QList<QPushButton *> pick;
    for (const QString &d : domains)
        pick << box.addButton(T("download_caught_section_button")
                                  .arg(QStringLiteral("%1/mods/%2").arg(d).arg(modId)),
                              QMessageBox::AcceptRole);
    QPushButton *none =
        box.addButton(T("download_caught_no_page"), QMessageBox::AcceptRole);
    QPushButton *cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(cancel);
    box.exec();

    QAbstractButton *clicked = box.clickedButton();
    if (clicked == none) {
        installLocalArchive(path, QString());
        return;
    }
    const int i = pick.indexOf(static_cast<QPushButton *>(clicked));
    if (i >= 0) {
        installLocalArchive(path, pages[i]);
        return;
    }
    if (m_dlWatch) m_dlWatch->ignore(path); // cancelled, like declining the install
}
