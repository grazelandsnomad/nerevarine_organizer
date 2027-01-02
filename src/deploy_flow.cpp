// deploy_flow - Bethesda deploy/undeploy, the deploy hint, the script-
// extender check and the game launches, over the WindowShell. The Bethesda
// path-resolution file-statics live here with the flow that uses them.

#include "deploy_flow.h"
#include "creations.h"
#include "game_runtime.h"
#include "modentry.h"
#include "modlist_doctor.h"
#include "translation_keys.h"
#include "window_shell.h"
#include "modlist_model.h"
#include "modrow.h"
#include "settings.h"
#include "launch_env.h"
#include "openmw_paths.h"
#include "openmwconfigwriter.h"
#include "safe_fs.h"
#include "separatordialog.h"
#include "mod_row.h"
#include "modroles.h"
#include "translator.h"
#include "placeholder_state.h"
#include "fomodwizard.h"
#include "bainwizard.h"
#include "bethesda_deploy.h"
#include "caseless_fs.h"
#include "pe_info.h"
#include "skse_check.h"
#include "kid_check.h"
#include "bethesda_loadorder.h"
#include "bethesda_archives.h"
#include "bethesda_custom_ini.h"
#include "fear_archcfg.h"
#include "gtav_mods.h"
#include "kcd_mods.h"
#include "ue4ss_mods.h"
#include "opengothic.h"
#include "nvrs.h"
#include "heroic_launch.h"
#include "store_scan.h"
#include <functional>
#include "proton_paths.h"
#include "proton_tools.h"
#include "translation_names.h"
#include "target_language.h"
#include "dll_overrides.h"
#include "modlist_summary_dialog.h"
#include "nexuscontroller.h"
#include "downloadqueue.h"
#include "undo_stack.h"
#include "zoom_controller.h"
#include "filter_bar.h"
#include "notify_banner.h"
#include "column_header.h"
#include "forbidden_mods.h"
#include "game_profiles.h"
#include "game_adapter.h"
#include "ini_doc.h"
#include "conflict_inspector.h"
#include "deployment_report.h"
#include "report_dialog.h"
#include "toolbar_customization.h"
#include "scan_coordinator.h"
#include "backup_manager.h"
#include "bulk_install_queue.h"
#include "review_updates_dialog.h"
#include "launch_warnings.h"
#include "reshade_check.h"
#include "vram_check.h"
#include "save_check.h"
#include "launch_watch.h"
#include "modlist_sort.h"
#include "send_to_dialog.h"
#include "prompts.h"
#include "subprocess.h"
#include <QPushButton>
#include <QTimer>
#include <algorithm>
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
#include <QLocale>
#include <QProgressBar>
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
#include <QRadioButton>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QTableWidgetItem>
#include <QScrollArea>
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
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
#include <QScopeGuard>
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
#include "async_guarded.h"
#include "firstrunwizard.h"
#include "fs_utils.h"
#include "install_layout.h"
#include "scan_overlay.h"

#include <atomic>
#include <memory>
#include "logging.h"
#include "pluginparser.h"
#include "log_triage_dialog.h"
#include <QFutureWatcher>
#include <utility>
using plugins::collectDataFolders;
using plugins::readTes3Masters;
#include <QDropEvent>
#include <QMimeData>
using fsutils::sanitizeFolderName;
#include "mainwindow_internal.h"
#include "modlist_model.h"
#include "user_state_paths.h"
#include "root_routes.h"
#include "steam_client.h"

// What writing the load order did: how many plugins it activated, and which it
// left out because a master is not installed - each with the mod it came from.
struct HeldPlugin {
    QString     plugin;
    QStringList missing;     // in no file in Data/
    QStringList heldMasters; // in Data/, but left out themselves
    QString     mod;
};
struct ActivateResult {
    int               activated = 0;
    QList<HeldPlugin> held;
    // The same, by the file actually missing (bethesda_loadorder::missingMasters).
    QList<bethesda_loadorder::MissingMaster> missingFiles;
};
// What a deploy reports: the summary the Deploy dialog shows, the long lists
// it keeps behind Show Details, and how many plugins it had to leave out, for
// the pre-launch re-sync's one status line.
struct DeployOutcome {
    QString summary;
    QString details;
    int     heldBack = 0;
};

// Forward-declare the moved file-statics so intra-TU call order is irrelevant.
static ActivateResult bethesdaActivate(const QString &id, const GameAdapter *adapter,
                                       const QString                   &dataDir,
                                       const bethesda_deploy::Manifest &manifest,
                                       const QStringList               &loadOrder);
static DeployOutcome  bethesdaApplyDeploy(
     const QString &id, const GameAdapter *adapter, const QString &dataDir,
     const QList<bethesda_deploy::DeploySource> &sources,
     const QList<bethesda_deploy::DeploySource> &rootSources, const QString &modlistFile,
     const QStringList &loadOrder, const QString &fingerprint,
     const bethesda_deploy::ProgressFn &progress, const QString &movedFrom,
     bool repair = false);
static QString     bethesdaApplyUndeploy(const QString &id, const GameAdapter *adapter,
                                         const QString &dataDir, const QString &modlistFile,
                                         int *removedOut = nullptr);
static int         bethesdaLeaveOldFolder(const QString &id, const GameAdapter *adapter,
                                          const QString &oldDataDir, const QString &modlistFile);
static QStringList gameExeNames(const GameAdapter *adapter);
static QString     bethesdaGameRoot(const GameAdapter *adapter, const QString &dataDir);
static QStringList bethesdaConfigureArchives(const QString                   &id,
                                             const GameAdapter               *adapter,
                                             const QString                   &dataDir,
                                             const bethesda_deploy::Manifest &manifest,
                                             const bethesda_deploy::Manifest &previous);
static QStringList bethesdaPrefixUserDirs(const GameAdapter *adapter,
                                          const QString     &dataDir);
static QString     bethesdaResolveDataDir(QWidget *parent, const QString &id,
                                          const GameAdapter *adapter, bool allowPrompt);
static QString     resolveBethesdaIniDir(const QString &id, const GameAdapter *adapter,
                                         const QString &dataDir);
static void        bethesdaStatePaths(const QString &modlistFile, QString &manifestPath,
                                      QString &backupDir);
static QString     findScriptExtenderLoader(const GameAdapter *adapter,
                                            const QString     &installDir);
// What launchViaProton managed: NoCommand when no Proton command could be put
// together (the log says which part was missing), StartFailed when the runner
// would not start (and the user was told).
enum class ProtonLaunch { Started, NoCommand, StartFailed };
// gameId sits before appId deliberately, with no default: it keys the per-game
// launch environment, and a silently-defaulted empty one would lose those
// settings without a word. Putting it mid-list makes every call site a compile
// error until it has been threaded through.
static ProtonLaunch launchViaProton(QWidget *parent, const QString &gameId,
                                    const QString &appId, const QString &exePath,
                                    const QString &gameRunner = {});
static QList<bethesda_deploy::DeploySource>
               gatherBethesdaSources(const ModlistModel &model, const QList<int> &order,
                                     const GameAdapter *adapter, const QString &modsDir);
static bool    launchViaGog(const QString &gogExe);
static QString resolveBethesdaIniDir(const QString &id, const GameAdapter *adapter,
                                     const QString &dataDir);
static QString resolveBethesdaPluginsTxt(const QString &id, const GameAdapter *adapter,
                                         const QString &dataDir);
static void    restoreNerevarineBak(const QString &path);


void DeployFlow::onTuneSkyrimIni()
{
    // Which game's prefs ini, and where it lives, are adapter data - this used
    // to hardcode Skyrim SE's id, app id and My-Games folder, so a second
    // profile on the same engine (Skyrim AE) had no way to reach the dialog and
    // would have written into SE's ini dir if it had.
    if (!m_shell.hasProfile()) return;
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    // Same shape as the deploy guards below: bail on no adapter OR no tuner,
    // rather than deriving one from the other (the action is hidden for both).
    if (!adapter || adapter->prefsIniName().isEmpty()) return;
    const QString prefsName = adapter->prefsIniName();

    QString iniDir = Settings::iniDir(id);

    auto hasIni = [&prefsName](const QString &dir) {
        return !dir.isEmpty() && QFileInfo::exists(QDir(dir).filePath(prefsName));
    };

    if (!hasIni(iniDir)) {
        // The same resolver the deploy and launch paths use. This used to probe
        // one hardcoded compatdata root under $HOME, so a game in any other
        // Steam library - a second drive, the common case once a library fills
        // up - was never found and the user got the folder picker for an ini
        // the app could have named.
        const QString dataDir = bethesdaResolveDataDir(m_shell.dialogParent(), id,
                                                       adapter, /*allowPrompt=*/false);
        if (!dataDir.isEmpty()) {
            const QString resolved = resolveBethesdaIniDir(id, adapter, dataDir);
            if (hasIni(resolved)) iniDir = resolved;
        }
        // The plain $HOME layout, for a copy that never ran under Proton.
        if (!hasIni(iniDir) && !adapter->myGamesName().isEmpty()) {
            const QString plain =
                QDir::homePath() + "/Documents/My Games/" + adapter->myGamesName();
            if (hasIni(plain)) iniDir = plain;
        }
    }

    if (!hasIni(iniDir)) {
        ui::info(m_shell.dialogParent(), T("skyini_locate_title"),
                 T("skyini_locate_body"));
        QString picked = QFileDialog::getExistingDirectory(
            m_shell.dialogParent(), T("skyini_locate_dialog"), QDir::homePath());
        if (picked.isEmpty()) return;
        if (!hasIni(picked)) {
            ui::warn(m_shell.dialogParent(), T("skyini_locate_title"),
                     T("skyini_locate_missing"));
            return;
        }
        iniDir = picked;
    }
    Settings::setIniDir(id, iniDir);

    QString prefsPath = QDir(iniDir).filePath(prefsName);

    IniDoc prefs;
    if (!prefs.load(prefsPath)) {
        ui::warn(m_shell.dialogParent(), T("skyini_error_title"),
                 T("skyini_read_error").arg(prefsPath));
        return;
    }

    // -- Build dialog ---
    QDialog dlg(m_shell.dialogParent());
    dlg.setWindowTitle(T("skyini_dialog_title"));
    dlg.setMinimumWidth(460);
    auto *layout = new QVBoxLayout(&dlg);

    auto *pathLbl = new QLabel(T("skyini_editing").arg(prefsPath), &dlg);
    pathLbl->setStyleSheet("color: #666; font-size: 9pt;");
    pathLbl->setWordWrap(true);
    layout->addWidget(pathLbl);

    auto *form = new QFormLayout;

    // Resolution - populate from the primary screen's supported modes, plus
    // common fallbacks, and always include whatever the INI currently holds.
    auto       *resBox   = new QComboBox(&dlg);
    QStringList knownRes = {
        "1280x720",  "1600x900",  "1920x1080", "2560x1080",
        "2560x1440", "3440x1440", "3840x2160",
    };
    if (auto *sc = QGuiApplication::primaryScreen()) {
        QSize   s  = sc->size();
        QString me = QString::number(s.width()) + "x" + QString::number(s.height());
        if (!knownRes.contains(me)) knownRes.prepend(me);
    }
    QString curW   = prefs.get("Display", "iSize W");
    QString curH   = prefs.get("Display", "iSize H");
    QString curRes = (!curW.isEmpty() && !curH.isEmpty()) ? curW + "x" + curH : QString();
    if (!curRes.isEmpty() && !knownRes.contains(curRes)) knownRes.prepend(curRes);
    knownRes.removeDuplicates();
    resBox->addItems(knownRes);
    if (!curRes.isEmpty()) resBox->setCurrentText(curRes);
    resBox->setEditable(true);
    form->addRow(T("skyini_resolution"), resBox);

    // Display mode - three common presets; maps to the bFull Screen / bBorderless pair
    auto *modeBox = new QComboBox(&dlg);
    modeBox->addItem(T("skyini_mode_fullscreen")); // index 0
    modeBox->addItem(T("skyini_mode_borderless")); // index 1
    modeBox->addItem(T("skyini_mode_windowed"));   // index 2
    bool fullScreen = prefs.get("Display", "bFull Screen").toInt() == 1;
    bool borderless = prefs.get("Display", "bBorderless").toInt() == 1;
    modeBox->setCurrentIndex(fullScreen ? 0 : (borderless ? 1 : 2));
    form->addRow(T("skyini_mode"), modeBox);

    // VSync - toggles iVSyncPresentInterval in the same file
    auto *vsyncBox = new QCheckBox(&dlg);
    vsyncBox->setChecked(prefs.get("Display", "iVSyncPresentInterval").toInt() != 0);
    form->addRow(T("skyini_vsync"), vsyncBox);

    // Shadow quality preset - drives fShadowDistance + iShadowMapResolution
    auto *shadowBox = new QComboBox(&dlg);
    shadowBox->addItem(T("skyini_shadow_low"));    // dist 2500, res 1024
    shadowBox->addItem(T("skyini_shadow_medium")); // dist 4000, res 2048
    shadowBox->addItem(T("skyini_shadow_high"));   // dist 6000, res 4096
    shadowBox->addItem(T("skyini_shadow_ultra"));  // dist 8000, res 4096
    // Guess current preset from fShadowDistance
    double shadowDist = prefs.get("Display", "fShadowDistance").toDouble();
    int    shadowIdx  = (shadowDist >= 7000)   ? 3
                        : (shadowDist >= 5000) ? 2
                        : (shadowDist >= 3000) ? 1
                                               : 0;
    shadowBox->setCurrentIndex(shadowIdx);
    form->addRow(T("skyini_shadow"), shadowBox);

    layout->addLayout(form);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
    layout->addWidget(btns);
    connect(btns->button(QDialogButtonBox::Apply), &QPushButton::clicked, &dlg,
            &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted) return;

    // -- Apply: write back into the prefs ini ---
    QStringList parts = resBox->currentText().toLower().split('x', Qt::SkipEmptyParts);
    if (parts.size() == 2) {
        bool okW, okH;
        int  w = parts[0].toInt(&okW), h = parts[1].toInt(&okH);
        if (okW && okH && w >= 640 && h >= 480) {
            prefs.set("Display", "iSize W", QString::number(w));
            prefs.set("Display", "iSize H", QString::number(h));
        }
    }

    switch (modeBox->currentIndex()) {
    case 0: // Fullscreen
        prefs.set("Display", "bFull Screen", "1");
        prefs.set("Display", "bBorderless", "0");
        break;
    case 1: // Borderless
        prefs.set("Display", "bFull Screen", "0");
        prefs.set("Display", "bBorderless", "1");
        break;
    case 2: // Windowed
        prefs.set("Display", "bFull Screen", "0");
        prefs.set("Display", "bBorderless", "0");
        break;
    }

    prefs.set("Display", "iVSyncPresentInterval", vsyncBox->isChecked() ? "1" : "0");

    switch (shadowBox->currentIndex()) {
    case 0:
        prefs.set("Display", "fShadowDistance", "2500.0000");
        prefs.set("Display", "iShadowMapResolution", "1024");
        break;
    case 1:
        prefs.set("Display", "fShadowDistance", "4000.0000");
        prefs.set("Display", "iShadowMapResolution", "2048");
        break;
    case 2:
        prefs.set("Display", "fShadowDistance", "6000.0000");
        prefs.set("Display", "iShadowMapResolution", "4096");
        break;
    case 3:
        prefs.set("Display", "fShadowDistance", "8000.0000");
        prefs.set("Display", "iShadowMapResolution", "4096");
        break;
    }

    // Backup + write
    QFile::remove(prefsPath + ".nerevarine.bak");
    QFile::copy(prefsPath, prefsPath + ".nerevarine.bak");
    if (!prefs.save(prefsPath)) {
        ui::warn(m_shell.dialogParent(), T("skyini_error_title"),
                 T("skyini_write_error").arg(prefsPath));
        return;
    }

    m_shell.showStatus(T("skyini_status_saved"), 4000);
}

// Candidate compatdata roots holding this game's Proton prefix, best guess
// first: derived from the actual install location (which handles a game on a
// second Steam library), then the standard Steam locations.
static QStringList bethesdaCompatdataRoots(const QString &dataDir)
{
    QStringList out;
    // Derived from the install first: a game on a second library has its
    // prefix there too, and the default locations below name only the first.
    const QString own = proton::compatdataRootForInstall(dataDir);
    if (!own.isEmpty()) out << own;
    const QString home = QDir::homePath();
    out << home + "/.local/share/Steam/steamapps/compatdata"
        << home + "/.steam/steam/steamapps/compatdata";
    out.removeDuplicates();
    return out;
}

// Candidate Proton-prefix "users/steamuser" dirs for a Bethesda profile, best
// guess first.  Empty entries are dropped.
static QStringList bethesdaPrefixUserDirs(const GameAdapter *adapter,
                                          const QString     &dataDir)
{
    const QString appId = adapter ? adapter->steamAppId() : QString();
    if (appId.isEmpty()) return {};
    QStringList out;
    for (const QString &root : bethesdaCompatdataRoots(dataDir))
        out << proton::prefixUserDir(root, appId);
    out.removeAll(QString());
    return out;
}

// Does a remembered prefix path still belong to where the game is installed?
// The rule itself is pure and lives in proton_paths (and is unit-tested
// there); here it is simply paired with this install's candidate roots.
static bool prefixPathStillBelongs(const QString &path, const QString &dataDir)
{
    return proton::prefixPathBelongsTo(path, bethesdaCompatdataRoots(dataDir));
}

// The prefix registry to record DLL overrides in: the first user.reg that
// actually exists.  Empty when the game has never been run (no prefix yet) or
// runs natively - in both cases there is nothing to write to, and deploy
// carries on without it.
//
// Steam's compatdata is tried first, then the prefix Heroic keeps for a GOG
// copy. Without the Heroic leg a GOG install deployed its files happily and
// then registered nothing, so RED4ext and Cyber Engine Tweaks sat inert with
// their DLLs in place - measured on a real Cyberpunk 2077 install, where the
// only prefix on the machine was ~/Games/Heroic/Prefixes/default/Cyberpunk
// 2077 and the Steam appid had no compatdata at all.
static QString resolveUserRegPath(const GameAdapter *adapter, const QString &dataDir)
{
    const QString appId = adapter ? adapter->steamAppId() : QString();
    if (!appId.isEmpty()) {
        for (const QString &root : bethesdaCompatdataRoots(dataDir)) {
            const QString reg = proton::userRegPath(root, appId);
            if (QFileInfo::exists(reg)) return reg;
        }
    }
    // Heroic: <winePrefix>/pfx/user.reg under Proton, <winePrefix>/user.reg
    // under plain Wine. Proton first - it is what Heroic picks for a Windows
    // game - and an existence test rather than reading the runner back, so a
    // prefix that only has one of the two still resolves.
    const QString heroic = store_scan::heroicPrefixForInstall(dataDir);
    if (!heroic.isEmpty()) {
        for (const QString &reg : {heroic + QStringLiteral("/pfx/user.reg"),
                                   heroic + QStringLiteral("/user.reg")})
            if (QFileInfo::exists(reg)) return reg;
    }
    return {};
}

// Where this game's mods GO, which is not always where the game is.
//
// For every game in the list until now it is the install: Data/ for a Bethesda
// one, the install root for an overlay one, and that is what
// bethesdaResolveDataDir answers. A family of games reads its mods out of the
// user's Documents instead (GameAdapter::documentsSubdir), and for those the
// install folder is simply the wrong place - a mod put there is never seen.
//
// This is deliberately a SECOND function rather than a change to the first.
// bethesdaResolveDataDir's answer is also what the prefix lookup, the store
// lookup, the moved-game follower and the exe checks are derived from: the
// Steam library is read off the path, and Heroic's installed.json is matched
// against it. A Documents path answers none of those questions, so the call
// sites that ask them keep asking the old one, and only the handful that mean
// "where the mods go" ask this. For an adapter with no documentsSubdir the
// two are the same string, which is every game that exists today.
static QString bethesdaDeployRoot(QWidget *parent, const QString &id,
                                  const GameAdapter *adapter, bool allowPrompt)
{
    const QString install = bethesdaResolveDataDir(parent, id, adapter, allowPrompt);
    if (!adapter || adapter->documentsSubdir().isEmpty()) return install;

    // A native engine keeps its documents outside any prefix, as nativeIniDir
    // does for the ini.
    if (!adapter->nativeDocumentsDir().isEmpty())
        return adapter->nativeDocumentsDir();
    if (install.isEmpty()) return {};

    // Under Proton the game writes into the prefix's emulated Documents, and
    // that is the only folder it ever reads mods from - so the prefix has to
    // be there, which means the game has had to run once. Both stores:
    // Steam's compatdata keyed on the app id, then the prefix Heroic keeps
    // for a GOG copy, which is the only one a GOG-only game has at all.
    const QString sub = adapter->documentsSubdir();
    QStringList   candidates;
    for (const QString &pu : bethesdaPrefixUserDirs(adapter, install))
        candidates += proton::documentsDirs(pu, sub);
    const QString heroic = store_scan::heroicPrefixForInstall(install);
    if (!heroic.isEmpty())
        candidates += proton::documentsDirs(
            heroic + QStringLiteral("/pfx/drive_c/users/steamuser"), sub);

    for (const QString &dir : std::as_const(candidates))
        if (QDir(dir).exists()) return dir;
    // The PARENT existing is enough: the mods folder itself is often the one
    // thing a fresh install does not have, and creating it is the deploy's
    // job. A prefix that is not there at all is a different answer.
    for (const QString &dir : std::as_const(candidates))
        if (QDir(QFileInfo(dir).path()).exists()) return dir;
    return {};
}

// Tell the game's Proton prefix to prefer the wrapper DLLs this deployment put
// beside the .exe (dxgi.dll and friends - see dll_overrides for why the files
// alone do nothing under Wine).  Returns the names actually added, which the
// caller records in the manifest so undeploy removes exactly those.
//
// Best-effort throughout: no prefix, an unreadable registry or a failed write
// leaves the deployment itself intact, just not hooked up.
static QStringList bethesdaRegisterDllOverrides(const GameAdapter               *adapter,
                                                const QString                   &dataDir,
                                                const bethesda_deploy::Manifest &manifest)
{
    QStringList rels;
    for (const auto &f : manifest.files) rels << f.rel;
    // Where the loader looks for a wrapper: beside the exe. For a Data/ game
    // and the Souls games that is the deploy root itself (or outside it);
    // Cyberpunk deploys into its install folder while the exe sits in bin/x64.
    QString appDir;
    if (adapter && !adapter->steamLayout().exe.isEmpty()) {
        const QString exeDir =
            QDir::cleanPath(bethesdaGameRoot(adapter, dataDir) + "/" +
                            QFileInfo(adapter->steamLayout().exe).path());
        appDir = QDir(dataDir).relativeFilePath(exeDir);
        if (appDir == QStringLiteral(".") || appDir.startsWith(QStringLiteral("..")))
            appDir.clear();
    }
    const QStringList dlls = dll_overrides::wrapperDllsIn(rels, appDir);
    if (dlls.isEmpty()) return {};

    const QString regPath = resolveUserRegPath(adapter, dataDir);
    if (regPath.isEmpty()) return {};

    QFile in(regPath);
    if (!in.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    const QString before = QString::fromUtf8(in.readAll());
    in.close();

    QStringList   added;
    const QString after = dll_overrides::addOverrides(before, dlls, &added);
    if (added.isEmpty()) return {}; // already set - nothing to undo

    // QSaveFile: user.reg holds the whole prefix's configuration, so a partial
    // write would be far worse than not writing at all.
    QSaveFile out(regPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) return {};
    out.write(after.toUtf8());
    if (!out.commit()) return {};
    return added;
}

// Take back exactly the overrides a deployment added.  Names the user had set
// themselves were never recorded, so they survive.
static QStringList bethesdaUnregisterDllOverrides(const GameAdapter *adapter,
                                                  const QString     &dataDir,
                                                  const QStringList &dlls)
{
    if (dlls.isEmpty()) return {};
    const QString regPath = resolveUserRegPath(adapter, dataDir);
    if (regPath.isEmpty()) return {};

    QFile in(regPath);
    if (!in.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    const QString before = QString::fromUtf8(in.readAll());
    in.close();

    QStringList   removed;
    const QString after = dll_overrides::removeOverrides(before, dlls, &removed);
    if (removed.isEmpty()) return {};

    QSaveFile out(regPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) return {};
    out.write(after.toUtf8());
    if (!out.commit()) return {};
    return removed;
}

// The folder the game-root pass deploys into: beside the game .exe for most
// games (Data/'s parent), Oblivion Remastered's install folder for that one.
static QString bethesdaGameRoot(const GameAdapter *adapter, const QString &dataDir)
{
    if (dataDir.isEmpty()) return {};
    const QString up = adapter ? adapter->gameRootFromData() : QStringLiteral("..");
    return QDir::cleanPath(dataDir + QLatin1Char('/') + up);
}

static root_routes::Routes bethesdaRoutes(const GameAdapter *adapter)
{
    // One place, so the deploy and the conflict scan cannot disagree about
    // where a mod's files land (root_routes::destinations asks the same).
    return root_routes::forAdapter(adapter);
}

// Resolve the prefix Plugins.txt path (active set / order).  Manual override
// wins; else AppData/Local/<localAppDataName>/Plugins.txt under the first prefix
// that exists; else the best-guess derived path (caller mkpaths the parent).
// A file beside `path` that differs from it in case only, else empty. Oblivion,
// Fallout 3 and New Vegas write their own `plugins.txt` and ask for it as
// Windows does, without case; a `Plugins.txt` written beside it on a disk
// that keeps case leaves Wine to pick one of the two.
static QString otherSpellingBeside(const QString &path)
{
    if (path.isEmpty()) return {};
    const QFileInfo fi(path);
    const QDir      dir = fi.dir();
    if (!dir.exists()) return {};
    for (const QString &n : dir.entryList(QDir::Files | QDir::Hidden))
        if (n != fi.fileName() && n.compare(fi.fileName(), Qt::CaseInsensitive) == 0)
            return dir.filePath(n);
    return {};
}

// Undo a twin an earlier deploy made: the remembered Plugins.txt is one we
// wrote (only a successful write records it), no backup beside it means the
// file was not there before us, and another spelling beside it is therefore
// the game's own list. Drop ours and forget it, so the next resolution lands
// on the game's file. Only the deploy and undeploy call this: resolution
// itself stays read-only for Inspect.
static void dropPluginsTxtTwin(const QString &id)
{
    const QString ours = Settings::pluginsTxtPath(id);
    if (ours.isEmpty() || !QFileInfo::exists(ours)) return;
    if (QFileInfo::exists(ours + QStringLiteral(".nerevarine-bak"))) return;
    const QString theirs = otherSpellingBeside(ours);
    if (theirs.isEmpty()) return;
    qCInfo(logging::lcLaunch).noquote()
        << "deploy: the game keeps its plugin list as" << QFileInfo(theirs).fileName()
        << "- dropping the" << QFileInfo(ours).fileName()
        << "an earlier deploy made beside it";
    QFile::remove(ours);
    Settings::setPluginsTxtPath(id, {});
}

static QString resolveBethesdaPluginsTxt(const QString &id, const GameAdapter *adapter,
                                         const QString &dataDir)
{
    // A remembered path is one a deploy wrote; it stays while the file does
    // AND while it still belongs to the library the game is installed in.
    const QString override = Settings::pluginsTxtPath(id);
    if (!override.isEmpty() && !prefixPathStillBelongs(override, dataDir)) {
        qCInfo(logging::lcLaunch).noquote()
            << "prefix moved: dropping remembered Plugins.txt" << override
            << "- it is not in the library holding" << dataDir;
        Settings::setPluginsTxtPath(id, QString());
    } else if (!override.isEmpty() && QFileInfo::exists(override)) {
        return override;
    }
    // The file as the game spelled it, where the game already made one.
    static const QString kName = QStringLiteral("Plugins.txt");
    if (adapter && adapter->pluginsTxtInDataDir()) {
        if (dataDir.isEmpty()) return {};
        const QString own = bethesda_deploy::existingSpelling(dataDir, kName);
        return own.isEmpty() ? QDir(dataDir).filePath(kName) : own;
    }
    const QString name = adapter ? adapter->localAppDataName() : QString();
    if (name.isEmpty()) return {};

    QString firstCandidate;
    for (const QString &pu : bethesdaPrefixUserDirs(adapter, dataDir)) {
        const QString dir     = proton::localAppData(pu, name);
        const QString plugins = dir + "/" + kName;
        if (firstCandidate.isEmpty()) firstCandidate = plugins;
        const QString own = bethesda_deploy::existingSpelling(dir, kName);
        if (!own.isEmpty()) return own;
        if (QDir(dir).exists())
            return plugins; // prefix exists: the game has run at least once
    }
    return firstCandidate; // best guess; caller mkpaths the parent
}

// Resolve the prefix "Documents/My Games/<myGamesName>" dir, where the engine
// .ini lives.  Manual override (Settings::iniDir, shared with the Skyrim INI
// tuner) wins; else the first existing My-Games dir across the layout variants;
// else the best guess.
static QString resolveBethesdaIniDir(const QString &id, const GameAdapter *adapter,
                                     const QString &dataDir)
{
    // The list lives beside the exe (F.E.A.R.'s Default.archcfg): the deploy
    // root IS the config's folder, and there is no prefix My Games to probe
    // and no remembered directory that could be more right than that.
    if (adapter && adapter->archiveConfig().listInGameDir) return dataDir;

    // A native engine with Documents of its own (nv-rs's manager profile): the
    // ini it reads is there, not in any prefix, and the prefix-ownership check
    // below would only ever throw a remembered path there away. A choice of
    // the user's own still wins while it exists.
    if (adapter && !adapter->nativeIniDir().isEmpty()) {
        const QString own = Settings::iniDir(id);
        return (!own.isEmpty() && QDir(own).exists()) ? own : adapter->nativeIniDir();
    }

    const QString override = Settings::iniDir(id);
    if (!override.isEmpty() && !prefixPathStillBelongs(override, dataDir)) {
        qCInfo(logging::lcLaunch).noquote()
            << "prefix moved: dropping remembered ini dir" << override
            << "- it is not in the library holding" << dataDir;
        Settings::setIniDir(id, QString());
    } else if (!override.isEmpty() && QDir(override).exists()) {
        return override;
    }
    const QString name = adapter ? adapter->myGamesName() : QString();
    if (name.isEmpty()) return {};

    QString firstCandidate;
    for (const QString &pu : bethesdaPrefixUserDirs(adapter, dataDir))
        for (const QString &dir : proton::myGamesDirs(pu, name)) {
            if (firstCandidate.isEmpty()) firstCandidate = dir;
            if (QDir(dir).exists()) return dir;
        }
    return firstCandidate;
}

// Restore a file we replaced from its one-time ".nerevarine-bak", consuming the
// backup so a later deploy re-backs-up the restored original afresh.
static void restoreNerevarineBak(const QString &path)
{
    const QString bak = path + QStringLiteral(".nerevarine-bak");
    if (!QFileInfo::exists(bak)) return;
    QFile::remove(path);
    if (!QFile::rename(bak, path) && QFile::copy(bak, path)) QFile::remove(bak);
}

// Bethesda engines keep their content in Data/ and their active plugins in
// Plugins.txt; the Souls games overlay the exe's own folder and have neither.
// The prompts have to know which, or they walk the user through steps that
// never happen ("locate the folder with the .esm files" for a game that has no
// .esm at all).  Picks the "_overlay" variant of a string for those.
static bool writesPluginList(const GameAdapter *adapter)
{
    return adapter && listsPluginsTxt(adapter->loadOrderStyle());
}

static QString deployText(const GameAdapter *adapter, const char *key)
{
    const QString k = QString::fromLatin1(key);
    return writesPluginList(adapter) ? T(k) : T(k + QStringLiteral("_overlay"));
}

// Resolve a deployable profile's data dir: Settings override, else the located
// install + the adapter's data subdir ("Data", or "." for the Souls games),
// else (allowPrompt) a folder picker.  Persists whatever it settles on; empty
// if unresolved.
static QString bethesdaResolveDataDir(QWidget *parent, const QString &id,
                                      const GameAdapter *adapter, bool allowPrompt)
{
    auto ok = [](const QString &d) { return !d.isEmpty() && QDir(d).exists(); };
    // Where the stores (GOG, then Steam) say the game is now.
    auto storeData = [&]() -> QString {
        QString exe = GameProfileRegistry::findGogGameExe(id, /*wantLauncher=*/false);
        if (exe.isEmpty()) exe = GameProfileRegistry::findSteamGameExe(id);
        if (exe.isEmpty() || !adapter) return {};
        // cleanPath so a "." subdir (Souls games load out of the exe's own
        // folder) resolves to that folder rather than a trailing "/.", and
        // the marker folder for the one game that ships two shapes - see
        // install_layout::dataDirForExe.
        return install_layout::dataDirForExe(exe, adapter->dataSubdir(),
                                             adapter->dataMarkerFolder());
    };
    QString dataDir = Settings::dataDir(id);
    if (!ok(dataDir)) {
        dataDir = storeData();
    } else if (adapter) {
        // A saved folder that still exists but no longer holds the game: the
        // game was reinstalled somewhere else, and an uninstall leaves its
        // old folder standing. Follow it; the next deploy takes the mods
        // back out of the old one (Settings::movedFromDataDir).
        const QStringList exes = gameExeNames(adapter);
        if (!bethesda_deploy::missingGameExe(bethesdaGameRoot(adapter, dataDir), exes)
                 .isEmpty()) {
            const auto loc = bethesda_deploy::followMovedGame(
                dataDir, storeData(), exes, adapter->gameRootFromData());
            if (!loc.movedFrom.isEmpty() && ok(loc.dataDir)) {
                qCInfo(logging::lcLaunch).noquote()
                    << "game" << id << "moved:" << loc.movedFrom << "->" << loc.dataDir;
                // The first old folder is the one holding the deployment.
                if (Settings::movedFromDataDir(id).isEmpty())
                    Settings::setMovedFromDataDir(id, loc.movedFrom);
                dataDir = loc.dataDir;
            }
        }
    }
    if (!ok(dataDir) && allowPrompt) {
        ui::info(parent, T("deploy_title"), deployText(adapter, "deploy_locate_data"));
        dataDir = QFileDialog::getExistingDirectory(
            parent, deployText(adapter, "deploy_locate_data_dialog"), QDir::homePath());
    }
    if (!ok(dataDir)) return {};
    Settings::setDataDir(id, dataDir);
    return dataDir;
}

// Per game+modlist-profile deploy state paths, keyed by the modlist filename so
// separate profiles don't share a manifest.
static void bethesdaStatePaths(const QString &modlistFile, QString &manifestPath,
                               QString &backupDir)
{
    const QString key = QFileInfo(modlistFile).completeBaseName();
    manifestPath      = resolveUserStatePath("deploy_manifest_" + key + ".json");
    backupDir         = resolveUserStatePath("deploy_backup_" + key);
}

// A SECOND manifest, for the handful of files that belong beside the game .exe
// rather than inside Data/.
//
// A manifest's paths are relative to the root it was deployed into, and
// deploy() refuses a rel starting with ".." so a mod can never escape Data/.
// Script-extender loaders have to land one level up, so they get their own
// root, their own backup store and their own manifest instead of weakening
// that rule. Undeploy walks both.
static void bethesdaRootStatePaths(const QString &modlistFile, QString &manifestPath,
                                   QString &backupDir)
{
    const QString key = QFileInfo(modlistFile).completeBaseName();
    manifestPath      = resolveUserStatePath("deploy_manifest_" + key + ".root.json");
    backupDir         = resolveUserStatePath("deploy_backup_" + key + "__root");
}

// Where the files a deploy makes up itself are written before being deployed
// like any mod's (Kingdom Come's mod_order.txt and stand-in manifests).
static QString bethesdaGeneratedDir(const QString &modlistFile)
{
    const QString key = QFileInfo(modlistFile).completeBaseName();
    return resolveUserStatePath("deploy_generated_" + key);
}

// What the deployment beside it was made from - bethesda_deploy::
// sourceFingerprint, or the word "changed" once markDeployStale has said a
// mod's files moved under it. Absent for deployments made before it existed.
static QString bethesdaFingerprintPath(const QString &modlistFile)
{
    const QString key = QFileInfo(modlistFile).completeBaseName();
    return resolveUserStatePath("deploy_manifest_" + key + ".fingerprint");
}

static QString readSmallFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.read(256)).trimmed();
}

static void writeSmallFile(const QString &path, const QString &text)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(text.toUtf8());
    f.commit();
}

// Mods that ship a script-extender loader, as sources for the game-root deploy.
//
// SKSE (and OBSE/F4SE/…) put skse64_loader.exe plus its runtime DLL beside the
// game .exe, and their Papyrus scripts in Data/. The normal gather only knows
// about Data/, so the loader was silently dropped: 7483 files deployed and not
// one .exe. Nothing reported it, and the game simply started without SKSE.
//
// Only root-level .exe and .dll are taken. The readme and the src/ tree that
// SKSE also ships are not the game's business, and a recursive sweep here
// would additionally re-deploy the mod's own Data/ into the game root.
static QList<bethesda_deploy::DeploySource>
gatherScriptExtenderSources(const ModlistModel &model, const QList<int> &order,
                            const GameAdapter *adapter, const QString &modsDir)
{
    QList<bethesda_deploy::DeploySource> out;
    if (!adapter) return out;
    const QStringList         loaders = adapter->scriptExtenderLoaders();
    const root_routes::Routes routes  = bethesdaRoutes(adapter);
    if (loaders.isEmpty() && routes.pakModsSubdir.isEmpty() &&
        routes.extenderPluginsSubdir.isEmpty())
        return out;

    for (int i : order) {
        const ModEntry &item = model.at(i);
        if (!item.isMod() || !item.checked || !item.isInstalled()) continue;
        if (item.modPath.isEmpty() || !QDir(item.modPath).exists()) continue;

        // Same data-root repair as the Data/ gather: a mod installed one level
        // too deep would otherwise hide its own root files.
        const QString modPath = install_layout::deployRoot(item.modPath, modsDir);

        QString label = item->data(ModRole::CustomName).toString();
        if (label.isEmpty()) label = item->text();

        // Pak mods and a relocated OBSE/ folder, wherever the mod keeps them.
        // An overlaid game (Mafia: The Old Country) routes them in its own
        // pass, which deploys into the game root already; doing it here too
        // would place every pak twice.
        if (!adapter->overlayDeploy())
            out += root_routes::sourcesFor(label, modPath, routes);

        const QDir        dir(modPath);
        const QStringList rootFiles =
            dir.entryList(QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
        // Matched by file name: a loader's own path is where it GOES
        // (Oblivion Remastered's sits in Binaries/Win64), while mods ship it
        // at their top level.
        QString loaderDir;
        bool    hasLoader = false;
        for (const QString &l : loaders)
            if (rootFiles.contains(QFileInfo(l).fileName(), Qt::CaseInsensitive)) {
                hasLoader = true;
                loaderDir = QFileInfo(l).path();
                break;
            }
        if (!hasLoader) continue;

        QStringList payload;
        for (const QString &f : rootFiles)
            if (f.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) ||
                f.endsWith(QLatin1String(".dll"), Qt::CaseInsensitive))
                payload << f;
        if (payload.isEmpty()) continue;

        out.append({label,
                    modPath,
                    payload,
                    {},
                    loaderDir == QLatin1String(".") ? QString() : loaderDir});
    }
    return out;
}

// Other game profiles whose persisted data dir is this same folder.
//
// Deploy state is per game+modlist-profile, so two games pointed at one install
// keep two manifests that know nothing of each other: the second deploy sees
// the first's linked files as vanilla and backs them up as such, and undeploying
// either then "restores" the other's mod files over the real originals.
//
// Nothing prevented this before, and pairs that share a folder (Skyrim SE/AE,
// Skywind, Skyblivion on one Skyrim Special Edition install) can point at the
// identical Data/ directory. Catching it here prevents overlapping manifests.
static QStringList gamesSharingDataDir(const QList<GameProfile> &games, const QString &id,
                                       const QString &dataDir)
{
    QStringList out;
    if (dataDir.isEmpty()) return out;
    const QString target = QDir::cleanPath(dataDir);
    for (const GameProfile &gp : games) {
        if (gp.id == id) continue;
        const QString other = Settings::dataDir(gp.id);
        if (other.isEmpty()) continue;
        if (QDir::cleanPath(other) == target) out << gp.displayName;
    }
    return out;
}

// Revert a deployment: undeploy the manifest (restoring displaced vanilla
// files), restore the Plugins.txt / Oblivion.ini we backed up on deploy, and
// clear the manifest so nothing is "deployed" any more.  Returns the summary.
static QString bethesdaApplyUndeploy(const QString &id, const GameAdapter *adapter,
                                     const QString &dataDir, const QString &modlistFile,
                                     int *removedOut)
{
    QString manifestPath, backupDir;
    bethesdaStatePaths(modlistFile, manifestPath, backupDir);
    QFile mf(manifestPath);
    if (!mf.open(QIODevice::ReadOnly | QIODevice::Text)) return T("undeploy_none");
    const auto man = bethesda_deploy::manifestFromJson(QString::fromUtf8(mf.readAll()));
    mf.close();

    auto u = bethesda_deploy::undeploy(dataDir, backupDir, man);

    // The game-root pass (script-extender loaders) has its own manifest and
    // has to come out too, or "Remove deployed mods" leaves skse64_loader.exe
    // sitting next to the game .exe forever. Folded into the same counts so
    // the summary still reports one number.
    {
        QString rootManifestPath, rootBackupDir;
        bethesdaRootStatePaths(modlistFile, rootManifestPath, rootBackupDir);
        QFile rf(rootManifestPath);
        if (rf.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const auto rootMan =
                bethesda_deploy::manifestFromJson(QString::fromUtf8(rf.readAll()));
            rf.close();
            const auto ru = bethesda_deploy::undeploy(bethesdaGameRoot(adapter, dataDir),
                                                      rootBackupDir, rootMan);
            u.removed += ru.removed;
            u.restored += ru.restored;
            u.errors += ru.errors;
            QFile::remove(rootManifestPath);
        }
    }

    const QStringList unset =
        bethesdaUnregisterDllOverrides(adapter, dataDir, man.dllOverrides);

    // The generated -game: ini is ours and is not in the manifest (nothing
    // deployed it), so it has to be taken back out by name. Leaving it would
    // point the engine at a VDF list of archives that are no longer there.
    if (adapter && adapter->isOpenGothic())
        QFile::remove(QDir(dataDir).filePath(QStringLiteral("system/") +
                                             opengothic::generatedIniName()));

    dropPluginsTxtTwin(id);
    const QString pluginsTxt = resolveBethesdaPluginsTxt(id, adapter, dataDir);
    if (!pluginsTxt.isEmpty()) restoreNerevarineBak(pluginsTxt);
    // Put back the archive list the deploy rewrote, from the .nerevarine-bak
    // the first rewrite took. Oblivion.ini always was; F.E.A.R.'s archcfg
    // joins it, or it keeps naming archives that were just taken out and the
    // engine fails to open them at boot. Not the other Gamebryo inis or the
    // *Custom.ini pair: the bak is the file as it stood before the first
    // deploy, and an ini the player or the game has edited since would lose
    // those edits to it. An archcfg nothing else writes has no such edits.
    if (adapter) {
        const GameAdapter::ArchiveConfig cfg = adapter->archiveConfig();
        const bool restores = cfg.style == GameAdapter::ArchiveConfig::Style::PlainLineList ||
                              id == QLatin1String("oblivion");
        if (restores && !cfg.iniName.isEmpty()) {
            const QString iniDir = resolveBethesdaIniDir(id, adapter, dataDir);
            if (!iniDir.isEmpty())
                restoreNerevarineBak(QDir(iniDir).filePath(cfg.iniName));
        }
    }
    QFile::remove(manifestPath);
    QFile::remove(bethesdaFingerprintPath(modlistFile));
    QDir(bethesdaGeneratedDir(modlistFile)).removeRecursively();
    if (removedOut) *removedOut = u.removed;
    QString summary =
        T("undeploy_done").arg(u.removed).arg(u.restored).arg(u.errors.size());
    if (!unset.isEmpty())
        summary += QStringLiteral("\n\n") +
                   T("undeploy_dll_overrides").arg(unset.join(QStringLiteral(", ")));
    return summary;
}

// The game moved (see bethesdaResolveDataDir): take this list's deployment
// back out of the folder it was made into, before anything goes into the new
// one. Against the OLD root - undeployed against the new one, the old
// install's backed-up originals would be "restored" over the fresh game's
// files. An old folder that is gone already has nothing to take out; its
// manifests go, the backup store (the user's own files) stays. Returns how
// many files came out.
static int bethesdaLeaveOldFolder(const QString &id, const GameAdapter *adapter,
                                  const QString &oldDataDir, const QString &modlistFile)
{
    int removed = 0;
    if (QDir(oldDataDir).exists()) {
        bethesdaApplyUndeploy(id, adapter, oldDataDir, modlistFile, &removed);
    } else {
        QString manifestPath, backupDir, rootManifestPath, rootBackupDir;
        bethesdaStatePaths(modlistFile, manifestPath, backupDir);
        bethesdaRootStatePaths(modlistFile, rootManifestPath, rootBackupDir);
        QFile::remove(manifestPath);
        QFile::remove(rootManifestPath);
        QFile::remove(bethesdaFingerprintPath(modlistFile));
    }
    qCInfo(logging::lcLaunch).noquote()
        << "deploy: took" << removed << "file(s) out of the old folder" << oldDataDir;
    return removed;
}

// Enabled, installed mods' data roots in load order (top to bottom; later
// overrides earlier).  collectDataFolders finds plugin-bearing roots;
// collectResourceFolders catches pure asset mods (retextures); de-nested so a
// root nested inside another isn't deployed at the wrong relative path.
//
// Overlay engines (dataSubdir ".", the Souls games) skip that detection
// entirely: there is no data root to find, because the mod's top level IS the
// game folder's top level - that is exactly how those mods are packaged
// ("copy these into your Game folder"). Running the detection there would be
// actively wrong. collectResourceFolders keys off OpenMW asset names, so a mod
// that happens to contain, say, shader/shaders/ would be deployed from the
// inner folder: everything at the wrong depth, and the wrapper .dll sitting
// beside it dropped on the floor.
// `order` is the persisted row order (DeployFlow::rowOrderForPersist): a
// temporary Size/Date view sort reorders the rows on screen, and deploying in
// that order would hand every conflict to whichever mod happens to sort last.
static QList<bethesda_deploy::DeploySource>
gatherBethesdaSources(const ModlistModel &model, const QList<int> &order,
                      const GameAdapter *adapter, const QString &modsDir)
{
    static const QStringList             kExts{".esp", ".esm", ".esl"};
    const bool                           overlay = adapter && adapter->overlayDeploy();
    QList<bethesda_deploy::DeploySource> sources;
    for (int i : order) {
        const ModEntry &item = model.at(i);
        if (!item.isMod() || !item.checked || !item.isInstalled()) continue;
        const QString modPath = item.modPath;
        if (modPath.isEmpty() || !QDir(modPath).exists()) continue;

        if (overlay) {
            const QString label = item.effectiveName();
            // Gothic mods come in two shapes: the game's own layout (Data/,
            // system/), which overlays unchanged, and a bare archive with
            // nothing around it, which has to be routed into Data/ or the
            // engine never scans past it. See opengothic::mapModFolder.
            if (adapter && adapter->isOpenGothic()) {
                const auto m = opengothic::mapModFolder(modPath);
                if (!m.overlay) {
                    if (!m.archives.isEmpty())
                        sources.append(
                            {label, modPath, m.archives, {}, QStringLiteral("Data")});
                    if (!m.inis.isEmpty())
                        sources.append(
                            {label, modPath, m.inis, {}, QStringLiteral("system")});
                    continue;
                }
            }
            // Kingdom Come reads one folder per mod under Mods/, so each mod
            // is given its own instead of being laid over the install folder.
            // See kcd::sourcesFor for the shapes a mod comes in.
            if (adapter && adapter->isKingdomCome()) {
                sources += kcd::sourcesFor(label, modPath);
                continue;
            }
            // GTA V Enhanced: content goes under mods/ at the path the game
            // knows the archive by - laid over the install as it stands, a
            // mod's update/ tree would overwrite the game's OWN archive
            // instead of overriding it, and an add-on pack would land where
            // nothing looks. Code (an .asi, scripts/) needs no routing: the
            // loader reads it from the install root. See gtav::sourcesFor.
            if (adapter && adapter->isGtaV()) {
                QStringList gtavClaimed;
                sources += gtav::sourcesFor(label, modPath, &gtavClaimed);
                // Nothing but placed content (a pack and its readme): there is
                // no reason to lay the folder over the install root as well.
                if (!gtav::onlyPlacedContent(modPath))
                    sources.append({label, modPath, {}, gtavClaimed});
                continue;
            }
            // Content the engine reads from one fixed folder only, wherever
            // the mod left it: a bare .archive at the mod's root would
            // otherwise be placed at the install root, which is not a load
            // path, and the deploy would report success.
            const root_routes::Routes routes = bethesdaRoutes(adapter);
            QStringList               claimed;
            const auto routed = root_routes::sourcesFor(label, modPath, routes, &claimed);
            sources += routed;
            // Under a content route (Half-Life's valve_addon/, Half-Life 2's
            // hl2/custom/nerevarine/) those sources place the whole mod - the
            // game's own folders at the root, the rest under the content
            // folder - and an overlay of it on top would put every file at
            // the root a second time.
            if (!routes.looseContentSubdir.isEmpty()) continue;
            sources.append({label, modPath, {}, claimed});
            continue;
        }

        // A mod whose own root IS a Data-level folder deploys from its parent,
        // or the folder name is lost.
        //
        // install_layout::diveTarget used to dive into a lone top-level SKSE/
        // (its no-dive list was OpenMW-only), so Address Library installed with
        // its root at <mod>/SKSE. Deploying THAT merges its contents into Data/
        // and the files land in Data/Plugins/ rather than Data/SKSE/Plugins/,
        // where no SKSE plugin looks. diveTarget knows better now, but existing
        // installs still carry the deep path and re-downloading does not move
        // it, so repair it here rather than making the user reinstall.
        //
        // Guarded on the parent not being the mods dir itself: climbing out of
        // a top-level mod folder that merely happened to be named "meshes"
        // would deploy every mod in the library at once.
        const QString effectiveRoot = install_layout::deployRoot(modPath, modsDir);

        QStringList roots;
        for (const auto &p : plugins::collectDataFolders(effectiveRoot, kExts))
            roots << p.first;
        roots += plugins::collectResourceFolders(effectiveRoot);
        if (roots.isEmpty()) {
            // A pak-only or OBSE-plugin-only mod goes entirely through the
            // game-root pass; dumping its folder into Data/ as well would only
            // litter the game's data with files nothing reads there.
            if (root_routes::onlyRoutedContent(effectiveRoot, bethesdaRoutes(adapter)))
                continue;
            roots << effectiveRoot; // fallback: the folder itself
        }
        roots.removeDuplicates();

        std::sort(roots.begin(), roots.end(),
                  [](const QString &a, const QString &b) { return a.size() < b.size(); });
        QStringList topMost;
        for (const QString &r : roots) {
            bool nested = false;
            for (const QString &k : topMost)
                if (r == k || r.startsWith(k + "/")) {
                    nested = true;
                    break;
                }
            if (!nested) topMost << r;
        }
        QString label = item->data(ModRole::CustomName).toString();
        if (label.isEmpty()) label = item->text();
        for (const QString &r : topMost) sources.append({label, r});
    }
    return sources;
}

// The game's own executables, as the adapter knows them: its Steam build and
// its GOG ones, relative to the game folder.
static QStringList gameExeNames(const GameAdapter *adapter)
{
    QStringList names;
    const auto  steam = adapter->steamLayout();
    for (const QString &exe : QStringList{steam.exe} + steam.otherExes)
        if (!exe.isEmpty() && !names.contains(exe, Qt::CaseInsensitive)) names << exe;
    for (const auto &g : adapter->gogLayouts())
        if (!g.exe.isEmpty() && !names.contains(g.exe, Qt::CaseInsensitive))
            names << g.exe;
    return names;
}

// "A, B, C and 4 more": a list that fits on a line of a message box.
static QString namesAndMore(const QStringList &names, int shown)
{
    QString s = names.mid(0, shown).join(QStringLiteral(", "));
    if (names.size() > shown)
        s += QLatin1Char(' ') + T("list_and_more").arg(names.size() - shown);
    return s;
}

// Write the load order for the plugins just linked into Data/: Plugins.txt, and
// for the timestamp engines (Oblivion/FO3/FNV) the files' mtimes. Masters first,
// each plugin after its own masters, and none whose master is not installed
// (bethesda_loadorder::settle). Returns what it activated and what it left out;
// a no-op for games without a plugin list.
static ActivateResult bethesdaActivate(const QString &id, const GameAdapter *adapter,
                                       const QString                   &dataDir,
                                       const bethesda_deploy::Manifest &manifest,
                                       const QStringList               &loadOrder)
{
    ActivateResult result;
    if (!adapter || !writesPluginList(adapter)) return result;
    const LoadOrderStyle style = adapter->loadOrderStyle();
    // By name in any case, as the game matches them: the list spells a
    // plugin as its mod does, Data/ as the deploy settled on (one spelling
    // per name), and a translation's respelt plugin is the same plugin.
    QHash<QString, QString> active; // lower-cased -> as placed in Data/
    for (const auto &f : manifest.files) {
        if (f.rel.contains('/')) continue; // plugins load from Data/ root only
        const QString low = f.rel.toLower();
        if (low.endsWith(".esp") || low.endsWith(".esm") || low.endsWith(".esl"))
            active.insert(low, f.rel);
    }
    QStringList   ordered;
    QSet<QString> placed; // lower-cased
    for (const QString &p : loadOrder) {
        const QString low = p.toLower();
        const auto    it  = active.constFind(low);
        if (it == active.cend() || placed.contains(low)) continue;
        ordered << it.value();
        placed.insert(low);
    }
    for (const auto &f : manifest.files) {
        const QString low = f.rel.toLower();
        if (!active.contains(low) || placed.contains(low)) continue;
        ordered << f.rel;
        placed.insert(low);
    }
    ordered = bethesda_loadorder::mastersFirst(ordered);

    // Masters, read from the files as they now sit in Data/. A plugin whose
    // master is in no file there would stop the game while it loads, so it is
    // left out; what Data/ holds of the game's own (masters, DLC, Creation
    // Club, files put there by hand) counts as present, and nothing else is
    // assumed about it.
    {
        static const QStringList kPlugins = {
            QStringLiteral("*.esp"), QStringLiteral("*.esm"), QStringLiteral("*.esl")};
        const QDir    data(dataDir);
        QSet<QString> present;
        for (const QString &f : data.entryList(kPlugins, QDir::Files))
            present.insert(f.toLower());
        QHash<QString, QStringList> mastersOf;
        for (const QString &p : std::as_const(ordered)) {
            const plugins::Masters m = plugins::readMasters(data.filePath(p));
            if (m.ok) mastersOf.insert(p.toLower(), m.names);
        }
        const bethesda_loadorder::Settled settled =
            bethesda_loadorder::settle(ordered, mastersOf, present);
        ordered = settled.order;

        QHash<QString, QString> modOf;
        for (const auto &f : manifest.files) modOf.insert(f.rel.toLower(), f.sourceMod);
        for (const auto &h : settled.held) {
            result.held.append(
                {h.plugin, h.missing, h.heldMasters, modOf.value(h.plugin.toLower())});
            QStringList why;
            if (!h.missing.isEmpty())
                why << h.missing.join(QStringLiteral(", ")) +
                           QStringLiteral(" (not installed)");
            if (!h.heldMasters.isEmpty())
                why << h.heldMasters.join(QStringLiteral(", ")) +
                           QStringLiteral(" (left out too)");
            qCWarning(logging::lcLaunch).noquote()
                << "deploy: left" << h.plugin << "out of the load order - it needs"
                << why.join(QStringLiteral("; "));
        }
        result.missingFiles = bethesda_loadorder::missingMasters(settled.held);
    }
    if (ordered.isEmpty()) return result;

    dropPluginsTxtTwin(id);
    const QString pluginsTxt = resolveBethesdaPluginsTxt(id, adapter, dataDir);
    int           activated  = 0;
    QString       body;
    if (style == LoadOrderStyle::PlainListPluginsTxt) {
        // Added to the game's own list, never written over it. The base is
        // the file as it was before our first deploy, so a mod removed since
        // drops out; with no backup yet, the file on disk is that original.
        QString       original;
        const QString pBak = pluginsTxt + QStringLiteral(".nerevarine-bak");
        QFile         of(QFileInfo::exists(pBak) ? pBak : pluginsTxt);
        if (!pluginsTxt.isEmpty() && of.open(QIODevice::ReadOnly)) {
            original = QString::fromUtf8(of.readAll());
            of.close();
        }
        // No list to add to means we are not looking at the game's Data/:
        // writing a fresh one would load the mods and none of the game.
        if (original.trimmed().isEmpty()) return result;
        activated = int(ordered.size());
        body      = bethesda_loadorder::mergedPluginsTxtContent(original, ordered);
    } else if (style == LoadOrderStyle::TimestampPluginsTxt) {
        // Oblivion/FO3/FNV: load order is file mtime in Data/; Plugins.txt is the
        // plain active list.
        const qint64 step = 2000;
        const qint64 base =
            QDateTime::currentMSecsSinceEpoch() - qint64(ordered.size()) * step;
        activated =
            bethesda_loadorder::applyTimestampOrder(dataDir, ordered, base, step).stamped;
        body = bethesda_loadorder::pluginsTxtContent(ordered);
    } else {
        // Skyrim SE/FO4: the Plugins.txt order *is* the load order; active
        // plugins are '*'-prefixed.  No mtime stamping needed.
        activated = int(ordered.size());
        body      = bethesda_loadorder::asteriskPluginsTxtContent(ordered);
    }

    if (!pluginsTxt.isEmpty()) {
        QDir().mkpath(QFileInfo(pluginsTxt).absolutePath());
        const QString pBak = pluginsTxt + ".nerevarine-bak";
        if (QFileInfo::exists(pluginsTxt) && !QFileInfo::exists(pBak))
            QFile::copy(pluginsTxt, pBak);
        QFile pf(pluginsTxt);
        if (pf.open(QIODevice::WriteOnly)) { // binary: keep CRLFs verbatim
            pf.write(body.toUtf8());
            pf.close();
            Settings::setPluginsTxtPath(id, pluginsTxt);
        }
    }
    result.activated = activated;
    return result;
}

// Rewrite one game ini through `transform`, backing the original up once.
//
// `createIfMissing` is the difference between the two games: Oblivion.ini ships
// with the game, so a missing one means we resolved the wrong directory and
// must not invent it. StarfieldCustom.ini is a user override file Starfield
// does NOT ship, so the common case is that we have to create it.
static bool rewriteGameIni(const QString &iniPath, bool createIfMissing,
                           const std::function<QString(const QString &)> &transform)
{
    if (iniPath.isEmpty()) return false;
    const bool exists = QFileInfo::exists(iniPath);
    if (!exists && !createIfMissing) return false;

    QString iniText;
    if (exists) {
        QFile inf(iniPath);
        if (inf.open(QIODevice::ReadOnly)) {
            iniText = QString::fromUtf8(inf.readAll());
            inf.close();
        }
        const QString iniBak = iniPath + ".nerevarine-bak";
        if (!QFileInfo::exists(iniBak)) QFile::copy(iniPath, iniBak);
    } else {
        QDir().mkpath(QFileInfo(iniPath).absolutePath());
    }

    QFile outf(iniPath);
    if (!outf.open(QIODevice::WriteOnly)) return false; // binary: keep CRLFs verbatim
    outf.write(transform(iniText).toUtf8());
    outf.close();
    return true;
}

// Make the deployed mods' assets actually load. Both supported engines need an
// ini nudge, for different reasons:
//   Oblivion  - a .bsa is invisible until it is listed in SArchiveList, and
//               loose replacers lose to the vanilla BSA without invalidation.
//   Starfield - loose files in Data/ are ignored outright until archive
//               invalidation is on; .ba2 matching a plugin name auto-loads.
// Returns the deployed archives the engine will NOT load by itself, for the
// caller to surface. Empty for engines with no archive config.
static QStringList bethesdaConfigureArchives(const QString                   &id,
                                             const GameAdapter               *adapter,
                                             const QString                   &dataDir,
                                             const bethesda_deploy::Manifest &manifest,
                                             const bethesda_deploy::Manifest &previous)
{
    if (!adapter) return {};
    // Driven entirely by adapter data. It used to be `if (id != "oblivion")
    // return;`, which silently skipped every other engine: Fallout 4 deployed
    // its mods and then loaded none of the loose ones because nothing ever
    // wrote Fallout4Custom.ini.
    using Style                          = GameAdapter::ArchiveConfig::Style;
    const GameAdapter::ArchiveConfig cfg = adapter->archiveConfig();
    if (cfg.style == Style::None || cfg.iniName.isEmpty()) return {};

    const QString iniDir = resolveBethesdaIniDir(id, adapter, dataDir);
    if (iniDir.isEmpty()) return {};

    // Plugins and archives load from Data/ root only.
    QStringList archives, plugins;
    for (const auto &f : manifest.files) {
        if (f.rel.contains('/')) continue;
        if (!cfg.archiveSuffix.isEmpty() &&
            f.rel.endsWith(cfg.archiveSuffix, Qt::CaseInsensitive)) {
            archives << f.rel;
        } else if (f.rel.endsWith(QLatin1String(".esp"), Qt::CaseInsensitive) ||
                   f.rel.endsWith(QLatin1String(".esm"), Qt::CaseInsensitive) ||
                   f.rel.endsWith(QLatin1String(".esl"), Qt::CaseInsensitive)) {
            plugins << f.rel;
        }
    }

    const QString iniPath = QDir(iniDir).filePath(cfg.iniName);
    bool          wrote   = false;
    QStringList   stray;
    if (cfg.style == Style::GamebryoArchiveList) {
        wrote = rewriteGameIni(
            iniPath, cfg.createIfMissing, [&archives, &cfg](const QString &t) {
                return bethesda_archives::configureArchives(t, archives, cfg.vanillaSeed);
            });
    } else if (cfg.style == Style::PlainLineList) {
        // F.E.A.R.: the engine opens only the archives named in
        // Default.archcfg, so every .Arch0x this deploy placed is listed
        // there, and one the previous deploy listed that is no longer placed
        // comes off it, or the engine fails on the missing file at boot. Only
        // with nothing on disk behind the name: a mod that replaced a vanilla
        // archive leaves the restored original behind, and that line stays.
        // Never created: a missing list means the wrong folder, and a list
        // holding only the mod's archive would unload the game's own.
        QStringList gone;
        for (const auto &f : previous.files) {
            if (f.rel.contains('/') || !f.rel.endsWith(cfg.archiveSuffix, Qt::CaseInsensitive))
                continue;
            if (!archives.contains(f.rel, Qt::CaseInsensitive) &&
                !QFileInfo::exists(QDir(dataDir).filePath(f.rel)))
                gone << f.rel;
        }
        wrote = rewriteGameIni(iniPath, /*createIfMissing=*/false,
                               [&archives, &gone](const QString &t) {
                                   return fear_archcfg::configure(t, archives, gone);
                               });
    } else {
        // Report archives the engine will not auto-load rather than registering
        // them: the archive-list keys replace the base value, so writing one
        // would unload every vanilla archive we failed to re-list.
        stray = bethesda_custom_ini::strayArchives(archives, plugins);
        wrote = rewriteGameIni(iniPath, cfg.createIfMissing,
                               &bethesda_custom_ini::configureCustomIni);
    }
    if (wrote) Settings::setIniDir(id, iniDir);
    return stray;
}

// -- OpenGothic (Gothic II) --------------------------------------------
//
// The step without which a Gothic deploy does nothing at all.
//
// Copying a mod's Data/ and system/ into the game folder is only half of it:
// the engine throws away every .mod archive that is not named in the [FILES]
// VDF list of the ini it was started with, and with no ini at all it throws
// away ALL of them (see opengothic.h). So the ini is generated here from what
// was actually deployed, and conflicts between archives are settled by stamping
// their headers in list order, because that is the only thing the engine looks
// at when two archives carry the same file.
//
// Returns a line for the deploy summary, empty for every other engine.
static QString opengothicActivate(const GameAdapter *adapter, const QString &gameRoot,
                                  const bethesda_deploy::Manifest &manifest)
{
    if (!adapter || !adapter->isOpenGothic()) return {};

    // Manifest order IS load order: deploy walks the sources top to bottom.
    QStringList rels;
    rels.reserve(manifest.files.size());
    for (const auto &f : manifest.files) rels << f.rel;

    const auto plan = opengothic::planActivation(gameRoot, rels);
    if (plan.isEmpty()) return {};

    const auto stamps = opengothic::applyOrder(plan.archivePaths);

    const opengothic::ModIni merged =
        opengothic::mergeModInis(plan.modInis, plan.archiveNames);
    const QString iniPath = QDir(gameRoot).filePath(QStringLiteral("system/") +
                                                    opengothic::generatedIniName());
    QDir().mkpath(QFileInfo(iniPath).absolutePath());
    bool  wrote = false;
    QFile out(iniPath);
    if (out.open(QIODevice::WriteOnly)) { // binary: the file is CRLF
        out.write(opengothic::buildModIni(merged).toUtf8());
        out.close();
        wrote = true;
    }

    QString note =
        T("deploy_gothic_ini")
            .arg(QString::number(merged.vdf.size()), opengothic::generatedIniName(),
                 QString::number(stamps.stamped));
    if (!wrote) note = T("deploy_gothic_ini_failed").arg(iniPath);
    if (!plan.unusable.isEmpty())
        note += QStringLiteral("\n") + T("deploy_gothic_space_in_name")
                                           .arg(plan.unusable.join(QStringLiteral(", ")));
    if (!stamps.errors.isEmpty())
        note += QStringLiteral("\n") + stamps.errors.join(QStringLiteral("\n"));
    return note;
}

// Undeploy the previous manifest, deploy `sources`, persist the new manifest,
// then activate (load order + Plugins.txt) and configure archives.  Returns the
// human summary and what was left out.  Shared by the Deploy action and
// deploy-on-launch.
static DeployOutcome
bethesdaApplyDeploy(const QString &id, const GameAdapter *adapter, const QString &dataDir,
                    const QList<bethesda_deploy::DeploySource> &sources,
                    const QList<bethesda_deploy::DeploySource> &rootSources,
                    const QString &modlistFile, const QStringList &loadOrder,
                    const QString                     &fingerprint,
                    const bethesda_deploy::ProgressFn &progress, const QString &movedFrom,
                    bool repair)
{
    QString manifestPath, backupDir;
    bethesdaStatePaths(modlistFile, manifestPath, backupDir);

    // The game moved: the previous deployment is in the old folder.
    QString movedNote;
    if (!movedFrom.isEmpty()) {
        const int out = bethesdaLeaveOldFolder(id, adapter, movedFrom, modlistFile);
        movedNote     = T("deploy_moved_from")
                        .arg(adapter->displayName(), QDir::toNativeSeparators(dataDir),
                             QDir::toNativeSeparators(movedFrom))
                        .arg(out);
    }

    // Game-root pass (script-extender loaders). Its own root, backup store and
    // manifest - see bethesdaRootStatePaths. Undeployed first for the same
    // reason as the Data/ one: take the old set out before placing the new.
    QString rootManifestPath, rootBackupDir;
    bethesdaRootStatePaths(modlistFile, rootManifestPath, rootBackupDir);
    const QString gameRoot   = bethesdaGameRoot(adapter, dataDir);
    int           rootPlaced = 0;
    // UE4SS mods.txt for a game that is NOT overlaid. Its routed sources -
    // the script mods among them - are gathered into rootSources and placed
    // against the game root, so the file has to be written here and resolved
    // against that root. An overlaid game reaches the same module from the
    // Data/ pass below, where its own routed sources are, and for those games
    // dataDir IS the game root (dataSubdir "."). That is why one call served:
    // Avowed and the two Silent Hills are all overlays, and Oblivion
    // Remastered is the first game with a ue4ssModsSubdir that is not, with a
    // Data/ five folders below the root. Through the Data/ pass its mods.txt
    // would have been looked for under ObvData/Data, never found, and written
    // without UE4SS's own BPModLoaderMod and shared entries.
    ue4ss::Generated                     ue4ssMade;
    QList<bethesda_deploy::DeploySource> rootToDeploy = rootSources;
    if (adapter && !adapter->overlayDeploy() && !adapter->ue4ssModsSubdir().isEmpty()
        && !gameRoot.isEmpty()) {
        ue4ssMade = ue4ss::withGenerated(
            rootToDeploy, adapter->ue4ssModsSubdir(), gameRoot,
            bethesdaGeneratedDir(modlistFile) + QStringLiteral("/ue4ss"),
            QStringLiteral("Nerevarine Organizer"));
        rootToDeploy = ue4ssMade.sources;
    }
    {
        QFile prevRoot(rootManifestPath);
        if (prevRoot.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const auto prev =
                bethesda_deploy::manifestFromJson(QString::fromUtf8(prevRoot.readAll()));
            prevRoot.close();
            bethesda_deploy::undeploy(gameRoot, rootBackupDir, prev);
        }
        if (!rootToDeploy.isEmpty() && !gameRoot.isEmpty()) {
            const auto rootRes =
                bethesda_deploy::deploy(gameRoot, rootBackupDir, rootToDeploy);
            rootPlaced = rootRes.filesDeployed;
            QFile outRoot(rootManifestPath);
            if (outRoot.open(QIODevice::WriteOnly | QIODevice::Text)) {
                outRoot.write(bethesda_deploy::manifestToJson(rootRes.manifest).toUtf8());
                outRoot.close();
            }
        } else {
            QFile::remove(rootManifestPath);
        }
    }

    // What the last deploy left in Data/. The new one is a diff against it, so
    // a list that barely changed barely moves any files.
    bethesda_deploy::Manifest prev;
    QFile                     prevFile(manifestPath);
    if (prevFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        prev = bethesda_deploy::manifestFromJson(QString::fromUtf8(prevFile.readAll()));
        prevFile.close();
    }
    // A repair asks for all of it. Rather than a second path through apply(),
    // this says what a repair actually means in apply()'s own terms: an entry
    // whose recorded source is empty is UNKNOWN, never "still right", so every
    // one of them is relinked (see DeployedFile::source). Blanking the source
    // and nothing else is what keeps the rest honest - displacedVanilla
    // survives, so the game's own file underneath is not backed up a second
    // time over our link, and a path the plan no longer has is still removed
    // and its original restored.
    if (repair)
        for (bethesda_deploy::DeployedFile &f : prev.files) f.source.clear();
    // Three of the generators below decide where files go by reading the
    // game's own tree - Mafia III's name route, Kingdom Come's manifests,
    // GTA V's pack list - and each has to see that tree WITHOUT our files in
    // it. Those profiles take the old deployment out first and then deploy
    // fresh, as they always did. Every Bethesda profile takes the other path,
    // where only the difference moves.
    const bool cleanVanillaRead =
        adapter && (!adapter->vanillaNameRoute().suffix.isEmpty() ||
                    adapter->isKingdomCome() || adapter->isGtaV());
    // Clear the previous run's overrides whichever path this is, so this one
    // re-adds them and records them afresh. Skipping it would leak:
    // addOverrides leaves an existing entry alone, so the new manifest would
    // list nothing and the eventual undeploy would leave the override behind
    // for good.
    const QStringList prevOverrides = prev.dllOverrides;
    if (cleanVanillaRead && !prev.isEmpty()) {
        // Taking the old deployment back out is half the work on a re-deploy,
        // so it reports too - otherwise the bar sits at zero through it.
        bethesda_deploy::undeploy(dataDir, backupDir, prev, progress);
        prev = {}; // nothing of ours is left in Data/ to diff against
    }
    if (!prevOverrides.isEmpty())
        bethesdaUnregisterDllOverrides(adapter, dataDir, prevOverrides);
    // Loose files that belong where the game keeps its own file of that name
    // (Mafia III's .sds). Read off the game's tree here, on the worker and
    // with the old deployment out, so what is read is the game's own.
    QList<bethesda_deploy::DeploySource> toDeploy = sources;
    if (adapter) {
        const GameAdapter::NameRoute route = adapter->vanillaNameRoute();
        if (!route.suffix.isEmpty()) {
            const auto homes =
                root_routes::homesByName(dataDir, route.underDir, route.suffix);
            QStringList unrouted;
            toDeploy = root_routes::routeByHome(sources, homes, route.suffix,
                                                route.underDir, &unrouted);
            qCInfo(logging::lcLaunch).noquote()
                << "deploy: the game keeps" << homes.size() << route.suffix
                << "file name(s) in one folder each under" << route.underDir;
            for (const QString &u : std::as_const(unrouted))
                qCWarning(logging::lcLaunch).noquote()
                    << "deploy: no single folder of the game's holds a file named like"
                    << u << "- placed where the mod has it";
        }
        // Framework SKSE plugins that moved their configs into subfolders
        // (BOS v4+ -> BaseObjectSwapper/, KID v5+ -> KeywordItemDistributor/).
        // Self-gating: only activates when the DLL is present at >= minMajor.
        if (!adapter->overlayDeploy()
            && adapter->dataSubdir().compare(QLatin1String("Data"), Qt::CaseInsensitive) == 0) {
            QStringList routedConfigs;
            toDeploy = root_routes::routePluginConfigs(
                toDeploy, dataDir, root_routes::defaultPluginConfigRules(), &routedConfigs);
            if (!routedConfigs.isEmpty()) {
                qCInfo(logging::lcLaunch).noquote()
                    << "deploy: auto-routed" << routedConfigs.size()
                    << "legacy plugin config(s) into framework subfolder(s)";
                for (const QString &r : std::as_const(routedConfigs))
                    qCInfo(logging::lcLaunch).noquote() << "  " << r;
            }
        }
    }
    // Kingdom Come: a manifest for each mod that came without one, and the
    // load order. Worked out here for the same reason: what the install's
    // Mods/ holds now is the player's own, and it has to stay loading.
    kcd::Generated kcdMade;
    if (adapter && adapter->isKingdomCome()) {
        const QString workshop = QDir::cleanPath(
            dataDir + QStringLiteral("/../../workshop/content/") + adapter->steamAppId());
        kcdMade = kcd::withGenerated(toDeploy, dataDir, bethesdaGeneratedDir(modlistFile),
                                     workshop, QStringLiteral("Nerevarine Organizer"));
        toDeploy = kcdMade.sources;
    }
    // GTA V: an add-on pack is loaded only when dlclist.xml names it, and that
    // file lives inside update.rpf - so this either extends the copy a human
    // extracted once or writes nothing and says why. Never invents one: a list
    // without the game's own 92 packs would leave them unloaded.
    gtav::Generated gtavMade;
    if (adapter && adapter->isGtaV()) {
        gtavMade =
            gtav::withGenerated(toDeploy, dataDir, bethesdaGeneratedDir(modlistFile));
        toDeploy = gtavMade.sources;
    }
    // UE4SS: a script mod in its folder and out of mods.txt does nothing at
    // all, so the file is written from where the routes aimed those mods.
    // Only when at least one of them is a script mod; a list of pak mods, in
    // the same game, leaves the file alone (ue4ss_mods.h).
    //
    // Overlaid games only: for them these sources are the routed ones and
    // dataDir is the game root. A game deployed into a Data/ of its own
    // routes in the game-root pass above, and is served there.
    if (adapter && adapter->overlayDeploy() && !adapter->ue4ssModsSubdir().isEmpty()) {
        ue4ssMade = ue4ss::withGenerated(
            toDeploy, adapter->ue4ssModsSubdir(), dataDir,
            bethesdaGeneratedDir(modlistFile) + QStringLiteral("/ue4ss"),
            QStringLiteral("Nerevarine Organizer"));
        toDeploy = ue4ssMade.sources;
    }
    const auto planned = bethesda_deploy::plan(dataDir, toDeploy);
    auto       res     = bethesda_deploy::apply(dataDir, backupDir, planned, prev,
                                                bethesda_deploy::LinkMethod::Hardlink, progress);
    // Logged because "the deploy took ten minutes" needs an answer, and the
    // answer is how much of it was work that had to happen: a list that only
    // gained one mod should be almost all kept.
    qCInfo(logging::lcLaunch).nospace()
        << "deploy: planned=" << planned.size() << " kept=" << res.kept
        << " added=" << res.added << " relinked=" << res.relinked
        << " removed=" << res.removed << " backedUp=" << res.vanillaBackedUp
        << " errors=" << res.errors.size();
    // Before the manifest is written: a wrapper DLL we placed is inert under
    // Proton until the prefix is told to prefer it, and the manifest is what
    // undeploy reads to take the override back out again.
    res.manifest.dllOverrides =
        bethesdaRegisterDllOverrides(adapter, dataDir, res.manifest);
    QFile outFile(manifestPath);
    if (outFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
        outFile.write(bethesda_deploy::manifestToJson(res.manifest).toUtf8());
        outFile.close();
    }
    writeSmallFile(bethesdaFingerprintPath(modlistFile), fingerprint);
    const ActivateResult act =
        bethesdaActivate(id, adapter, dataDir, res.manifest, loadOrder);
    const QStringList stray =
        bethesdaConfigureArchives(id, adapter, dataDir, res.manifest, prev);
    const QString gothicNote = opengothicActivate(adapter, dataDir, res.manifest);

    QString     summary = writesPluginList(adapter) ? T("deploy_done")
                                                      .arg(res.filesDeployed)
                                                      .arg(res.vanillaBackedUp)
                                                      .arg(act.activated)
                                                      .arg(res.errors.size())
                                                    : T("deploy_done_overlay")
                                                      .arg(res.filesDeployed)
                                                      .arg(res.vanillaBackedUp)
                                                      .arg(res.errors.size());
    QStringList details; // the long lists, behind Show Details
    if (!movedNote.isEmpty()) summary += QStringLiteral("\n\n") + movedNote;

    // Right after the counts: these are plugins the user enabled that the
    // game will not load, and the reason is something only they can fix.
    // Said once per missing file rather than once per plugin - 22 plugins
    // that all need Skyrim.esm are one fact - and first of all, whether the
    // game is there at all: an uninstall leaves the Data folder standing.
    const QString missingExe =
        writesPluginList(adapter)
            ? bethesda_deploy::missingGameExe(gameRoot, gameExeNames(adapter))
            : QString();
    // The `adapter &&` is redundant and stays: a non-empty missingExe already
    // means writesPluginList(adapter) returned true, which is itself
    // `adapter && ...`. clang-analyzer cannot see that, because it models
    // QString opaquely and so cannot tie "missingExe is non-empty" back to the
    // true branch of the ternary above; on the null path it then reaches
    // displayName() and reports core.CallAndMessage. Q_ASSERT is no use here,
    // being compiled out of the release build the gate analyses.
    if (adapter && !missingExe.isEmpty()) {
        summary += QStringLiteral("\n\n") + T("deploy_game_missing")
                                                .arg(adapter->displayName(), missingExe,
                                                     QDir::toNativeSeparators(gameRoot));
        if (!act.held.isEmpty())
            summary +=
                QLatin1Char(' ') + T("deploy_game_missing_held").arg(act.held.size());
    } else if (!act.held.isEmpty()) {
        summary += QStringLiteral("\n\n") + T("deploy_held_summary").arg(act.held.size());
        constexpr int kFilesShown = 5;
        const auto   &files       = act.missingFiles;
        for (int i = 0; i < std::min(int(files.size()), kFilesShown); ++i)
            summary += QLatin1Char('\n') +
                       T("deploy_held_group")
                           .arg(files[i].master, namesAndMore(files[i].neededBy, 3));
        if (files.size() > kFilesShown)
            summary += QLatin1Char('\n') +
                       T("deploy_held_more_groups").arg(int(files.size()) - kFilesShown);
    }
    if (!act.held.isEmpty()) {
        QStringList lines;
        for (const HeldPlugin &h : act.held) {
            QStringList needs = h.missing;
            for (const QString &m : h.heldMasters)
                needs << T("deploy_held_left_out_too").arg(m);
            lines << T("deploy_held_line")
                         .arg(h.plugin, h.mod.isEmpty() ? QStringLiteral("?") : h.mod,
                              needs.join(QStringLiteral(", ")));
        }
        details << T("deploy_held_back").arg(lines.join(QLatin1Char('\n')));
    }
    // Worth its own line: it is what makes Start able to run the extender at
    // all, and it is the one part of the deploy that touches the game folder
    // rather than Data/.
    if (rootPlaced > 0)
        summary += QStringLiteral("\n\n") + T("deploy_script_extender").arg(rootPlaced);
    // An archive named after no plugin never loads, and nothing else would say
    // so: registering it would mean rewriting the engine's whole archive list.
    if (!stray.isEmpty()) {
        constexpr int kStrayShown = 5;
        summary += QStringLiteral("\n\n") +
                   T("deploy_stray_archives").arg(namesAndMore(stray, kStrayShown));
        if (stray.size() > kStrayShown)
            details << T("deploy_stray_archives").arg(stray.join(QStringLiteral(", ")));
    }
    // Say so plainly: this is a change to the game's Proton prefix, not just to
    // its folder, and it is the step that makes a wrapper mod do anything.
    if (!res.manifest.dllOverrides.isEmpty())
        summary += QStringLiteral("\n\n") +
                   T("deploy_dll_overrides")
                       .arg(res.manifest.dllOverrides.join(QStringLiteral(", ")));
    // The Gothic line goes last because it is the one that decides what the
    // engine will actually load.
    if (!gothicNote.isEmpty()) summary += QStringLiteral("\n\n") + gothicNote;
    // Likewise for Kingdom Come: the order file decides what loads at all.
    if (kcdMade.ordered > 0)
        summary += QStringLiteral("\n\n") + T("deploy_kcd_mod_order")
                                                .arg(kcdMade.ordered)
                                                .arg(kcdMade.kept)
                                                .arg(kcdMade.workshop);
    if (!kcdMade.manifestsFor.isEmpty())
        summary += QStringLiteral("\n\n") +
                   T("deploy_kcd_manifests")
                       .arg(kcdMade.manifestsFor.join(QStringLiteral(", ")));
    // UE4SS, for the same reason: the file decides what loads at all, and a
    // script mod that is not in it is a folder nothing reads.
    if (ue4ssMade.named > 0)
        summary += QStringLiteral("\n\n") + T("deploy_ue4ss_mods_txt")
                                                 .arg(ue4ssMade.named)
                                                 .arg(ue4ssMade.kept)
                                                 .arg(ue4ssMade.modsFor.join(
                                                     QStringLiteral(", ")));
    // GTA V, in the order that matters: first whether anything will be read at
    // all - the game has no mod path of its own, so without the loader stack a
    // perfect deployment does nothing - then the pack list.
    if (adapter && adapter->isGtaV()) {
        const QStringList missing = gtav::missingStack(dataDir);
        if (!missing.isEmpty())
            summary +=
                QStringLiteral("\n\n") +
                T("deploy_gtav_stack_missing").arg(missing.join(QStringLiteral(", ")));
        if (gtavMade.added > 0)
            summary +=
                QStringLiteral("\n\n") + T("deploy_gtav_dlclist").arg(gtavMade.added);
        else if (!gtavMade.blocked.isEmpty())
            summary += QStringLiteral("\n\n") +
                       T("deploy_gtav_dlclist_blocked").arg(gtavMade.blocked);
    }
    return {summary, details.join(QStringLiteral("\n\n")), int(act.held.size())};
}

// -- Bethesda.net Creations ---------------------------------------------------
//
// The game's record of what its Creations menu downloaded: ContentCatalog.txt
// beside Plugins.txt for Fallout 4, under My Games for Starfield (creations.h).
// The first one that exists; empty while the game has downloaded nothing.
static QString resolveContentCatalog(const QString &id, const GameAdapter *adapter,
                                     const QString &dataDir)
{
    if (!adapter || !writesPluginList(adapter) || dataDir.isEmpty()) return {};
    QStringList   localDirs, myGames;
    const QString override = Settings::pluginsTxtPath(id);
    if (!override.isEmpty()) localDirs << QFileInfo(override).absolutePath();
    const QString local = adapter->localAppDataName();
    const QString games = adapter->myGamesName();
    for (const QString &pu : bethesdaPrefixUserDirs(adapter, dataDir)) {
        if (!local.isEmpty()) localDirs << proton::localAppData(pu, local);
        if (!games.isEmpty()) myGames << proton::myGamesDirs(pu, games);
    }
    for (const QString &c : creations::catalogCandidates(localDirs, myGames))
        if (QFileInfo::exists(c)) return c;
    return {};
}

static creations::Paths creationsPathsFor(const QString &id, const GameAdapter *adapter,
                                          const QString &dataDir,
                                          const QString &modlistFile)
{
    creations::Paths p;
    p.dataDir     = dataDir;
    p.catalogPath = resolveContentCatalog(id, adapter, dataDir);
    p.gameRoot    = bethesdaGameRoot(adapter, dataDir);
    QString backupDir;
    bethesdaStatePaths(modlistFile, p.manifestPath, backupDir);
    return p;
}

// What the catalog says against the rows and the manifest, as
// creations::planAdoption wants it. Empty without a catalog.
static creations::Plan planCreations(const ModlistModel &model, const QString &id,
                                     const creations::Paths &paths)
{
    if (paths.catalogPath.isEmpty() || paths.dataDir.isEmpty()) return {};
    QFile cf(paths.catalogPath);
    if (!cf.open(QIODevice::ReadOnly)) return {};
    const QList<creations::CatalogEntry> catalog =
        creations::parseContentCatalog(cf.readAll());
    if (catalog.isEmpty()) return {};

    QHash<QString, creations::RowInfo> rows;
    for (const ModEntry &e : model.all()) {
        if (!e.isMod()) continue;
        const auto ref = creations::parseCreationUrl(e.nexusUrl);
        if (!ref) continue;
        creations::RowInfo info;
        info.rowId     = e.rowId;
        info.installed = e.installStatus == int(InstallStatus::Installed);
        info.version   = e.creationVersion;
        info.modPath   = e.modPath;
        // The label the deploy records as a file's mod (gatherBethesdaSources).
        info.label = e.customName.isEmpty() ? e.displayName : e.customName;
        rows.insert(ref->id, info);
    }
    QHash<QString, QString> deployed;
    QFile                   mf(paths.manifestPath);
    if (mf.open(QIODevice::ReadOnly)) {
        const auto man =
            bethesda_deploy::manifestFromJson(QString::fromUtf8(mf.readAll()));
        for (const auto &df : man.files) {
            if (df.rel.contains(QLatin1Char('/')))
                continue; // Creations land at Data/'s root
            deployed.insert(df.rel.toLower(), df.sourceMod);
        }
    }
    QSet<QString> ignored;
    for (const QString &s : Settings::ignoredCreationIds(id)) ignored.insert(s.toLower());
    return creations::planAdoption(catalog, rows, creations::dataRootFiles(paths.dataDir),
                                   creations::cccPlugins(paths.gameRoot), deployed,
                                   ignored);
}

DeployFlow::DeployFlow(WindowShell &shell, QObject *parent)
    : QObject(parent), m_shell(shell)
{
    m_askGroundcover = [this](int count) {
        QMessageBox box(m_shell.dialogParent());
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(T("groundcover_off_title"));
        box.setText(T("groundcover_off_body").arg(count));
        QPushButton *on =
            box.addButton(T("groundcover_off_turn_on"), QMessageBox::AcceptRole);
        QPushButton *never =
            box.addButton(T("groundcover_off_never"), QMessageBox::DestructiveRole);
        QPushButton *later =
            box.addButton(T("groundcover_off_not_now"), QMessageBox::RejectRole);
        box.setDefaultButton(on);
        box.setEscapeButton(later);
        box.exec();
        if (box.clickedButton() == on) return GroundcoverAnswer::TurnOn;
        if (box.clickedButton() == never) return GroundcoverAnswer::Never;
        return GroundcoverAnswer::NotNow;
    };
    m_askStaleDeploy = [this](const QString &dataDir) {
        if (!m_shell.dialogParent()) return StaleDeployAnswer::DeployAndLaunch;
        QMessageBox box(m_shell.dialogParent());
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(T("deploy_stale_launch_title"));
        box.setText(T("deploy_stale_launch_body").arg(QDir::toNativeSeparators(dataDir)));
        QPushButton *deploy =
            box.addButton(T("deploy_stale_launch_deploy"), QMessageBox::AcceptRole);
        QPushButton *skip =
            box.addButton(T("deploy_stale_launch_skip"), QMessageBox::DestructiveRole);
        QPushButton *cancel =
            box.addButton(T("deploy_stale_launch_cancel"), QMessageBox::RejectRole);
        box.setDefaultButton(deploy);
        box.setEscapeButton(cancel);
        box.exec();
        if (box.clickedButton() == deploy) return StaleDeployAnswer::DeployAndLaunch;
        if (box.clickedButton() == skip) return StaleDeployAnswer::LaunchWithoutDeploy;
        return StaleDeployAnswer::Cancel;
    };
}

void DeployFlow::setStaleDeployQuestion(
    std::function<StaleDeployAnswer(const QString &)> ask)
{
    m_askStaleDeploy = std::move(ask);
}

void DeployFlow::setGroundcoverQuestion(std::function<GroundcoverAnswer(int)> ask)
{
    m_askGroundcover = std::move(ask);
}

void DeployFlow::offerGroundcover(const QString &configDir)
{
    if (m_groundcoverAsked || Settings::groundcoverNeverAsk() || !m_askGroundcover)
        return;

    const QDir dir(configDir);
    QFile      cfg(dir.filePath(QStringLiteral("openmw.cfg")));
    if (!cfg.open(QIODevice::ReadOnly)) return;
    const auto count = openmw::parseConfigEntries(QString::fromUtf8(cfg.readAll()))
                           .groundcoverFiles.size();
    if (count == 0) return;

    // Read as it is, line endings included: the rewrite keeps them.
    const QString settingsPath = dir.filePath(QStringLiteral("settings.cfg"));
    QString       settings;
    {
        QFile f(settingsPath);
        if (f.open(QIODevice::ReadOnly))
            settings = QString::fromUtf8(f.readAll());
        else if (f.exists())
            return; // there but unreadable: no guessing what it says
    }
    if (openmw::groundcoverEnabled(settings)) return;

    m_groundcoverAsked = true;

    const GroundcoverAnswer answer = m_askGroundcover(int(count));
    qCInfo(logging::lcOpenMW) << "groundcover is off with" << count
                              << "groundcover plugins; answer" << int(answer);
    if (answer == GroundcoverAnswer::Never) Settings::setGroundcoverNeverAsk(true);
    if (answer != GroundcoverAnswer::TurnOn) return;

    if (QFileInfo::exists(settingsPath)) (void)safefs::snapshotBackup(settingsPath);
    QSaveFile        out(settingsPath);
    const QByteArray bytes = openmw::withGroundcoverEnabled(settings).toUtf8();
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() ||
        !out.commit()) {
        qCWarning(logging::lcOpenMW)
            << "groundcover: could not write" << settingsPath << out.errorString();
        m_shell.reportResult(
            T("groundcover_off_title"),
            T("groundcover_on_failed").arg(settingsPath, out.errorString()),
            /*warning=*/true);
        return;
    }
    qCInfo(logging::lcOpenMW) << "groundcover turned on in" << settingsPath;
    m_shell.showStatus(T("groundcover_on_done"), 6000);
}

void DeployFlow::scheduleDeployHint()
{
    // Coalesced: it rides every "list changed" edge, and a save fires one
    // per row through itemChanged; evaluated once per turn of the event loop
    // instead, and - which is what matters - after a game switch has
    // finished rather than halfway through it.
    if (!m_deployHintTimer) {
        m_deployHintTimer = new QTimer(this);
        m_deployHintTimer->setSingleShot(true);
        m_deployHintTimer->setInterval(0);
        connect(m_deployHintTimer, &QTimer::timeout, this, &DeployFlow::updateDeployHint);
    }
    m_deployHintTimer->start();
}

QString DeployFlow::deployFingerprint() const
{
    // Same rows, same filter and same order as gatherBethesdaSources - enabled,
    // installed mods, persisted order - so it describes what a deploy uses.
    // Path AND install date: an update refreshes the date even when it lands
    // in the same folder.
    QStringList         mods;
    const ModlistModel &model = const_cast<WindowShell &>(m_shell).model();
    for (int i : m_shell.rowOrderForPersist()) {
        const ModEntry &it = model.at(i);
        if (!it.isMod() || !it.checked || !it.isInstalled()) continue;
        if (it.modPath.isEmpty()) continue;
        mods << it.modPath + QLatin1Char('\t') + it.dateAdded.toString(Qt::ISODate);
    }
    return bethesda_deploy::sourceFingerprint(mods, m_shell.loadOrder());
}

bool DeployFlow::everDeployed() const
{
    QString manifestPath, backupDir;
    bethesdaStatePaths(m_shell.modlistPath(), manifestPath, backupDir);
    return QFileInfo::exists(manifestPath);
}

bool DeployFlow::deployIsStale() const
{
    QString manifestPath, backupDir;
    bethesdaStatePaths(m_shell.modlistPath(), manifestPath, backupDir);
    const QFileInfo manifest(manifestPath);
    if (!manifest.exists()) return false;
    const QString recorded =
        readSmallFile(bethesdaFingerprintPath(m_shell.modlistPath()));
    if (recorded.isEmpty()) {
        // Deployed before the record existed: the mtime rule, until the next
        // deploy writes a fingerprint.
        const QFileInfo modlist(m_shell.modlistPath());
        return modlist.exists() && modlist.lastModified() > manifest.lastModified();
    }
    return recorded != deployFingerprint();
}

void DeployFlow::markDeployStale(const QString &modlistFile)
{
    // Only a recorded fingerprint can be contradicted. With none, either
    // nothing was deployed or it predates the record, and the mtime rule the
    // save that follows every install already trips covers it.
    const QString path = bethesdaFingerprintPath(modlistFile);
    if (!QFileInfo::exists(path)) return;
    writeSmallFile(path, QStringLiteral("changed"));
    updateDeployHint();
}

// A Bethesda modlist that was never deployed does nothing whatsoever.
//
// This is the single most confusing thing about managing a non-OpenMW game
// here, and until now nothing said a word about it: OpenMW reads mods from
// wherever they sit via data= lines in openmw.cfg, so an installed mod is a
// working mod, while Skyrim and friends only load what is physically inside
// the game's own Data folder. Someone can therefore install thirty mods, tick
// them all, see them listed and enabled, launch the game, and get vanilla -
// with no error anywhere, because nothing is actually wrong. It just has not
// been copied in yet.
//
// So say so, in a banner that offers to fix it. Only while the profile is
// deploy-capable, has something to deploy, and has never been deployed at all;
// once a manifest exists the deploy-on-launch sync keeps it current and the
// banner would be noise.
void DeployFlow::updateDeployHint()
{
    emit          deployStateChanged();
    NotifyBanner *notify = m_shell.notify();
    if (!notify || !m_shell.hasProfile()) return;

    auto clear = [this, notify] {
        if (m_shell.stickyKind() == StickyKind::DeployHint) {
            m_shell.setStickyKind(StickyKind::ViewSort);
            notify->hideSticky();
        }
    };

    // Some rows are still assumed installed, and the fingerprint below is
    // derived from that, so this would compare a guess against the manifest
    // and announce that the list changed. The probe's epilogue calls back.
    if (!m_shell.installStatusSettled()) return;

    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->dataSubdir().isEmpty()) {
        clear();
        return;
    }

    const int pending = deployableModCount(m_shell.model().all());
    if (pending == 0) {
        clear();
        return;
    }

    // Two things to warn about, not one.
    //
    // Never deployed is the obvious case. The one that actually bit: a list
    // deployed once and then CHANGED. The manifest exists, so an
    // exists()-only check went quiet, while Data/ still held the old set - a
    // reinstalled mod stayed broken on disk with nothing on screen suggesting
    // a redeploy. Deploy-on-launch only re-syncs when the game is started from
    // here, which is not what happens if the user launches from Steam.
    //
    // Staleness used to be "modlist file newer than manifest", on the theory
    // that every edit rewrites the list. So does every save that edits
    // nothing - switching games, quitting, a background scan touching a row -
    // so a list deployed and then left alone read as changed after the next
    // restart. What the deploy was made FROM is recorded beside the manifest
    // now and compared, and the cases no list shows (a reinstall into the
    // same folder, a swapped variant) mark the record by hand. The mtime rule
    // stays only for deployments made before the record existed, until their
    // next deploy writes one. A false positive still costs one redeploy and a
    // false negative a broken game, so where this cannot tell, it says stale.
    const bool deployed = everDeployed();
    const bool stale    = deployIsStale();
    if (deployed && !stale) {
        clear();
        return;
    }

    m_shell.setStickyKind(StickyKind::DeployHint);
    notify->showSticky(stale ? T("deploy_hint_stale")
                             : T("deploy_hint_banner").arg(pending),
                       QStringLiteral("#8a4a12"));
}

// Deploy the enabled mods of a Bethesda profile into the game's Data/ folder.
// Bethesda engines only load content physically present there (unlike OpenMW's
// data= paths), so a Skyrim/Oblivion mod list does nothing until its files are
// linked in.  The heavy lifting - hardlink/symlink/copy, full vanilla backup,
// reversible manifest - lives in bethesda_deploy; this resolves the paths,
// gathers the load-ordered mod roots, and reports the outcome.  Activation
// (Plugins.txt + load order) is a later phase; this only places the files.
//
// Both entry points are the same run. Deploy asks apply() for the difference
// and a repair asks it for everything; the only thing that differs downstream
// is whether the previous manifest is handed over as it was recorded or with
// its sources blanked. See the `repair` block in bethesdaApplyDeploy.
void DeployFlow::onDeployBethesda() { startDeploy(/*repair=*/false); }
void DeployFlow::onRepairDeployment() { startDeploy(/*repair=*/true); }

void DeployFlow::startDeploy(bool repair)
{
    if (!m_shell.hasProfile()) return;
    if (refuseWhileToolRuns()) return;
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->dataSubdir().isEmpty()) {
        ui::info(m_shell.dialogParent(), T("deploy_title"), T("deploy_not_supported"));
        return;
    }

    const QString dataDir =
        bethesdaDeployRoot(m_shell.dialogParent(), id, adapter, /*allowPrompt=*/true);
    if (dataDir.isEmpty()) return;

    // Deploy the load order the list implies now, as a save would write it.
    // the load order is only brought up to date by saveModList, so straight after
    // a switch or a launch it can still lack plugins the list has - and the
    // deploy would write Plugins.txt from that, then be stale by its own
    // record the moment the next save caught up.
    m_shell.reconcileLoadOrder();
    m_shell.saveLoadOrder();
    const QList<int> order = m_shell.rowOrderForPersist();
    const auto       sources =
        gatherBethesdaSources(m_shell.model(), order, adapter, m_shell.modsDir());
    // Creations the game downloaded for a waiting row (or with no row yet):
    // they move into the library first and this very deploy links them back,
    // so a list whose only ticked row is such a download still has work.
    const creations::Paths paths =
        creationsPathsFor(id, adapter, dataDir, m_shell.modlistPath());
    const creations::Plan plan = planCreations(m_shell.model(), id, paths);
    if (sources.isEmpty() && plan.adopt.isEmpty()) {
        ui::info(m_shell.dialogParent(), T("deploy_title"), T("deploy_none"));
        return;
    }

    // Two profiles deploying into one folder corrupt each other's backups;
    // warn before the fact rather than leave the user to discover it at
    // undeploy time.  Typically Skyrim SE and AE both auto-detected to the
    // same install because the user only has one copy of the game.
    const QStringList shared =
        gamesSharingDataDir(m_shell.profiles()->games(), id, dataDir);
    if (!shared.isEmpty() &&
        !ui::confirm(
            m_shell.dialogParent(), T("deploy_title"),
            T("deploy_shared_data_dir").arg(shared.join(QStringLiteral(", ")), dataDir)))
        return;

    // The downloads taken over first count as folders too: they are ones
    // by the time the deploy proper gathers its sources.
    int         folders = int(sources.size());
    QStringList names;
    for (const creations::Adoption &a : plan.adopt) {
        names << a.entry.title;
        if (!a.reinstall) ++folders;
    }
    QString confirmText = deployText(adapter, "deploy_confirm").arg(folders).arg(dataDir);
    // A repair is the expensive one and the user has to know that before
    // starting it: a normal deploy on a long list moves a handful of files,
    // this one moves every one of them.
    if (repair)
        confirmText = T("repair_confirm").arg(dataDir);
    if (!plan.adopt.isEmpty()) {
        confirmText += QStringLiteral("\n\n") +
                       T("deploy_confirm_creations").arg(namesAndMore(names, 3));
    }
    if (!ui::confirm(m_shell.dialogParent(),
                     repair ? T("repair_title") : T("deploy_title"), confirmText))
        return;

    adoptCreations(paths, plan, /*modal=*/false,
                   [this, id, adapter, dataDir, repair](const AdoptionReport &adopted) {
                       deployAfterAdoption(id, adapter, dataDir, adopted,
                                           /*quiet=*/false, {}, repair);
                   });
}

void DeployFlow::deployNow(bool quiet, std::function<void(const DeployReport &)> then)
{
    const auto fail = [&then](const QString &why) {
        DeployReport r;
        r.summary = why;
        if (then) then(r);
    };
    if (!m_shell.hasProfile()) {
        fail(T("deploy_not_supported"));
        return;
    }
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->dataSubdir().isEmpty()) {
        fail(T("deploy_not_supported"));
        return;
    }
    const QString dataDir = bethesdaDeployRoot(m_shell.dialogParent(), id, adapter,
                                                   /*allowPrompt=*/!quiet);
    if (dataDir.isEmpty()) {
        fail(T("deploy_no_data_dir"));
        return;
    }
    // The load order as a save would write it - see onDeployBethesda.
    m_shell.reconcileLoadOrder();
    m_shell.saveLoadOrder();
    const creations::Paths paths =
        creationsPathsFor(id, adapter, dataDir, m_shell.modlistPath());
    const creations::Plan plan = planCreations(m_shell.model(), id, paths);
    adoptCreations(
        paths, plan, /*modal=*/quiet,
        [this, id, adapter, dataDir, quiet, then](const AdoptionReport &adopted) {
            deployAfterAdoption(id, adapter, dataDir, adopted, quiet, then);
        });
}

void DeployFlow::deployAfterAdoption(const QString &id, const GameAdapter *adapter,
                                     const QString        &dataDir,
                                     const AdoptionReport &adopted, bool quiet,
                                     std::function<void(const DeployReport &)> then,
                                     bool                                      repair)
{
    // Gathered again: the downloads taken over just now are installed rows.
    const QList<int> order = m_shell.rowOrderForPersist();
    const auto       sources =
        gatherBethesdaSources(m_shell.model(), order, adapter, m_shell.modsDir());
    if (sources.isEmpty()) {
        const QString why = adopted.failed.isEmpty()
                                ? T("deploy_none")
                                : adopted.failed.join(QStringLiteral("\n\n"));
        if (!quiet) ui::info(m_shell.dialogParent(), T("deploy_title"), why);
        if (then) {
            DeployReport r;
            r.summary = why;
            then(r);
        }
        return;
    }

    // Off the UI thread from here.
    //
    // A real list is thousands of hardlinks plus a full pre-existing-file
    // backup pass; doing that inline froze the window for the whole run, which
    // reads as a crash rather than as work in progress. Everything the worker
    // touches is captured by value (paths, the gathered sources, the load
    // order) - no widgets, no members - which is what async::guarded requires,
    // since it explicitly does NOT keep the object alive across work().
    //
    // Progress therefore goes through a shared counter the worker writes and a
    // UI-side timer reads, rather than the worker posting to `this`: the window
    // can be closed mid-deploy, and a captured MainWindow* would dangle. The
    // shared_ptr outlives whichever side goes first. Same shape as the
    // translation scan's atomic + poll.
    auto progressCell = std::make_shared<std::atomic<qint64>>(0);
    if (ScanOverlay *overlay = m_shell.deployOverlay())
        overlay->begin(T("deploy_progress"));
    if (!m_deployProgressTimer) {
        m_deployProgressTimer = new QTimer(this);
        m_deployProgressTimer->setInterval(100);
    }
    QObject::disconnect(m_deployProgressTimer, nullptr, nullptr, nullptr);
    connect(m_deployProgressTimer, &QTimer::timeout, this, [this, progressCell] {
        // done in the high 32 bits, total in the low - one atomic, so the pair
        // is always consistent (two atomics could be read mid-update and show
        // a done from after a total from before).
        const qint64 packed = progressCell->load(std::memory_order_relaxed);
        const int    done   = int(packed >> 32);
        const int    total  = int(packed & 0xffffffff);
        if (ScanOverlay *overlay = m_shell.deployOverlay(); total > 0 && overlay)
            overlay->setPercent(int(100LL * done / total));
    });
    m_deployProgressTimer->start();

    const QString     modlistFile = m_shell.modlistPath();
    const QStringList loadOrder   = m_shell.loadOrder();
    // Gathered on the UI thread with everything else - it reads the rows.
    const auto rootSources =
        gatherScriptExtenderSources(m_shell.model(), order, adapter, m_shell.modsDir());
    // Taken with the sources, on the same thread and from the same rows, so it
    // describes exactly what this deploy is about to place.
    const QString fingerprint = deployFingerprint();
    // A move the resolver noticed: this deploy takes the mods out of the old
    // folder first, so it is no longer pending.
    const QString movedFrom = Settings::movedFromDataDir(id);
    Settings::setMovedFromDataDir(id, {});
    async::guarded(
        this,
        [id, adapter, dataDir, sources, rootSources, modlistFile, loadOrder, fingerprint,
         progressCell, movedFrom, repair](DeployFlow *) -> DeployOutcome {
            return bethesdaApplyDeploy(
                id, adapter, dataDir, sources, rootSources, modlistFile, loadOrder,
                fingerprint,
                [progressCell](int done, int total) {
                    progressCell->store((qint64(done) << 32) | quint32(total),
                                        std::memory_order_relaxed);
                },
                movedFrom, repair);
        },
        [adopted, quiet, then](DeployFlow *self, const DeployOutcome &out) {
            if (self->m_deployProgressTimer) self->m_deployProgressTimer->stop();
            if (ScanOverlay *overlay = self->m_shell.deployOverlay()) overlay->finish();
            // The game's downloads taken over just before: first in the
            // summary, their files behind Show Details.
            QString summary = out.summary;
            QString details = out.details;
            if (!adopted.added.isEmpty()) {
                summary =
                    T("deploy_creations_added").arg(namesAndMore(adopted.added, 3)) +
                    QStringLiteral("\n\n") + summary;
                const QString files = T("deploy_creations_files")
                                          .arg(adopted.files.join(QLatin1Char('\n')));
                details =
                    details.isEmpty() ? files : files + QStringLiteral("\n\n") + details;
            }
            if (!adopted.failed.isEmpty())
                summary = adopted.failed.join(QStringLiteral("\n\n")) +
                          QStringLiteral("\n\n") + summary;
            if (!quiet)
                ui::info(self->m_shell.dialogParent(), T("deploy_title"), summary,
                         details);
            self->updateDeployHint(); // a manifest exists now; banner comes down
            // Data/ just changed, so which plugins can load may have too.
            self->refreshScriptExtenderFlags();
            self->m_shell.scanMissingMasters();
            emit self->gameFolderChanged();
            if (then) {
                DeployReport r;
                r.ok       = true;
                r.summary  = summary;
                r.details  = details;
                r.heldBack = out.heldBack;
                then(r);
            }
        });
}

void DeployFlow::adoptCreations(const creations::Paths &paths,
                                const creations::Plan &plan, bool modal,
                                std::function<void(const AdoptionReport &)> then)
{
    if (plan.adopt.isEmpty()) {
        if (then) then({});
        return;
    }

    // Where each one goes, decided here with the rows at hand: a re-download
    // replaces the row's own folder, a first adoption gets a folder named
    // after the Creation.
    struct Job {
        QUuid                   rowId;
        creations::CatalogEntry entry;
        QString                 destDir;
    };
    QList<Job>    jobs;
    QSet<QString> taken;
    const QString modsDir = m_shell.modsDir();
    for (const creations::Adoption &a : plan.adopt) {
        Job j{a.rowId, a.entry, {}};
        if (a.reinstall && !a.rowId.isNull()) {
            const int row = m_shell.model().findByRowId(a.rowId);
            if (row >= 0) j.destDir = m_shell.model().at(row).modPath;
        }
        if (j.destDir.isEmpty()) {
            j.destDir = creations::destFolderFor(modsDir, a.entry.title);
            while (taken.contains(j.destDir)) j.destDir += QLatin1Char('_');
        }
        taken.insert(j.destDir);
        jobs << j;
    }
    QStringList names;
    for (const Job &j : std::as_const(jobs)) names << j.entry.title;
    const QString caption = T("creations_moving").arg(namesAndMore(names, 3));

    // Progress as a percentage in one atomic the worker writes and a UI-side
    // timer reads; the worker captures values only (async_guarded.h says why).
    auto                   percent = std::make_shared<std::atomic<int>>(0);
    QPointer<QDialog>      dialog;
    QPointer<QProgressBar> bar;
    if (modal && m_shell.dialogParent()) {
        // Modal to the window, so the list cannot change under the move. A
        // plain dialog, as library_flow's: a QProgressDialog processes events
        // from inside setValue() and re-enters itself.
        auto *dlg = new QDialog(m_shell.dialogParent());
        dlg->setWindowTitle(T("deploy_title"));
        dlg->setWindowModality(Qt::WindowModal);
        dlg->setMinimumWidth(420);
        auto *layout = new QVBoxLayout(dlg);
        layout->addWidget(new QLabel(caption, dlg));
        auto *pb = new QProgressBar(dlg);
        pb->setRange(0, 100);
        layout->addWidget(pb);
        dlg->show();
        dialog = dlg;
        bar    = pb;
    } else if (ScanOverlay *overlay = m_shell.deployOverlay()) {
        overlay->begin(caption);
    }
    if (!m_deployProgressTimer) {
        m_deployProgressTimer = new QTimer(this);
        m_deployProgressTimer->setInterval(100);
    }
    QObject::disconnect(m_deployProgressTimer, nullptr, nullptr, nullptr);
    connect(m_deployProgressTimer, &QTimer::timeout, this, [this, percent, bar] {
        const int p = percent->load(std::memory_order_relaxed);
        if (bar)
            bar->setValue(p);
        else if (ScanOverlay *overlay = m_shell.deployOverlay())
            overlay->setPercent(p);
    });
    m_deployProgressTimer->start();
    qCInfo(logging::lcLaunch) << "creations: moving" << names << "into" << modsDir;

    struct Outcome {
        Job                   job;
        creations::MoveResult result;
    };
    const QString dataDir = paths.dataDir;
    async::guarded(
        this,
        [jobs, dataDir, percent](DeployFlow *) -> QList<Outcome> {
            QList<Outcome> out;
            const int      n = jobs.size();
            for (int i = 0; i < n; ++i) {
                const Job            &j = jobs.at(i);
                creations::MoveResult r = creations::moveCreationFiles(
                    dataDir, j.entry.files, j.destDir,
                    [percent, i, n](qint64 done, qint64 total) {
                        const int own = total > 0 ? int(100 * done / total) : 0;
                        percent->store((i * 100 + own) / n, std::memory_order_relaxed);
                    });
                out.append({j, r});
            }
            return out;
        },
        [then, dialog](DeployFlow *self, const QList<Outcome> &outcomes) {
            if (self->m_deployProgressTimer) self->m_deployProgressTimer->stop();
            if (dialog)
                dialog->deleteLater();
            else if (ScanOverlay *overlay = self->m_shell.deployOverlay())
                overlay->finish();

            AdoptionReport report;
            ModlistModel  &model = self->m_shell.model();
            const QString slug = creations::slugForProfile(self->m_shell.currentGameId());
            bool          changed = false;
            for (const Outcome &o : outcomes) {
                if (!o.result.failed.isEmpty()) {
                    qCWarning(logging::lcLaunch)
                        << "creations: could not move" << o.job.entry.title
                        << o.result.failed << o.result.error;
                    report.failed << T("deploy_creations_failed")
                                         .arg(o.job.entry.title,
                                              o.result.failed + QStringLiteral(": ") +
                                                  o.result.error);
                    continue;
                }
                const QString url = creations::canonicalUrl(
                    creations::CreationRef{slug, o.job.entry.id, {}});
                const int row =
                    o.job.rowId.isNull() ? -1 : model.findByRowId(o.job.rowId);
                ModEntry e =
                    row >= 0 ? model.at(row) : ModEntry::named(o.job.entry.title);
                creations::applyAdoption(e, o.job.entry, o.job.destDir, url);
                if (row >= 0)
                    model.update(row, e);
                else
                    model.append(e);
                changed = true;
                report.added << o.job.entry.title;
                for (const QString &f : o.result.moved)
                    report.files << o.job.entry.title + QStringLiteral(": ") + f;
            }
            if (changed) self->m_shell.saveModList();
            if (then) then(report);
        });
}

void DeployFlow::scheduleCreationsCheck()
{
    if (!m_creationsTimer) {
        m_creationsTimer = new QTimer(this);
        m_creationsTimer->setSingleShot(true);
        m_creationsTimer->setInterval(0);
        connect(m_creationsTimer, &QTimer::timeout, this, &DeployFlow::checkCreations);
    }
    m_creationsTimer->start();
}

void DeployFlow::checkCreations()
{
    if (!m_shell.hasProfile()) return;
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->dataSubdir().isEmpty() ||
        creations::slugForProfile(id).isEmpty())
        return;
    const QString dataDir = bethesdaResolveDataDir(m_shell.dialogParent(), id, adapter,
                                                   /*allowPrompt=*/false);
    if (dataDir.isEmpty()) return;
    const creations::Paths paths =
        creationsPathsFor(id, adapter, dataDir, m_shell.modlistPath());
    if (paths.catalogPath.isEmpty()) return;
    const creations::Plan plan = planCreations(m_shell.model(), id, paths);

    // Said once per download and session: the check rides every return to
    // the window, and the download sits there until the next deploy.
    QStringList told;
    qint64      bytes = 0;
    const auto  tell  = [&](const creations::CatalogEntry &entry) {
        if (m_creationsTold.contains(entry.id)) return;
        m_creationsTold.insert(entry.id);
        told << entry.title;
        bytes += entry.size;
    };
    if (!plan.unrequested.isEmpty() && Settings::creationsAutoRows(id)) {
        const QString slug = creations::slugForProfile(id);
        for (const creations::CatalogEntry &entry : plan.unrequested) {
            // Its files are already there, so the row says what happens next.
            ModEntry e = creations::waitingRow(creations::CreationRef{slug, entry.id, {}},
                                               T("creations_ready_tip"));
            e.creationDownloaded = true;
            e.customName         = entry.title;
            e.displayName        = entry.title;
            m_shell.model().append(e);
            qCInfo(logging::lcLaunch)
                << "creations: row for the game's download" << entry.title;
            tell(entry);
        }
        m_shell.saveModList();
    }
    for (const creations::Adoption &a : plan.adopt) {
        if (a.reinstall) continue;
        tell(a.entry);
        // The waiting row's download has arrived: "not installed" alone would
        // read as if nothing had happened, so its tooltip says what is next.
        const int row = m_shell.model().findByRowId(a.rowId);
        if (row < 0) continue;
        ModEntry e = m_shell.model().at(row);
        if (e.creationDownloaded && e.toolTip == T("creations_ready_tip")) continue;
        e.creationDownloaded = true;
        e.toolTip            = T("creations_ready_tip");
        m_shell.model().update(row, e);
    }
    if (told.isEmpty()) return;
    const QString msg =
        T("creations_downloaded_status")
            .arg(namesAndMore(told, 3), QLocale().formattedDataSize(bytes));
    m_shell.showStatus(msg, 10000);
    if (NotifyBanner *notify = m_shell.notify())
        notify->show(msg, QStringLiteral("#1a6fa8"));
}

// Experimental: undo a Bethesda deployment - take our files back out of Data/,
// restore the original game files (including Plugins.txt / Oblivion.ini), and
// forget the deployment.  bethesda_deploy's reversible manifest is what makes
// this safe: only files we actually placed are touched.
void DeployFlow::onUndeployBethesda()
{
    if (refuseWhileToolRuns()) return;
    if (!m_shell.hasProfile()) return;
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->dataSubdir().isEmpty()) {
        ui::info(m_shell.dialogParent(), T("undeploy_title"), T("deploy_not_supported"));
        return;
    }
    QString manifestPath, backupDir;
    bethesdaStatePaths(m_shell.modlistPath(), manifestPath, backupDir);
    if (!QFileInfo::exists(manifestPath)) {
        ui::info(m_shell.dialogParent(), T("undeploy_title"), T("undeploy_none"));
        return;
    }
    QString dataDir =
        bethesdaDeployRoot(m_shell.dialogParent(), id, adapter, /*allowPrompt=*/true);
    if (dataDir.isEmpty()) return;
    // The deployment is where it was made: in the old folder, if the game
    // has moved since.
    const QString movedFrom = Settings::movedFromDataDir(id);
    if (!movedFrom.isEmpty()) dataDir = movedFrom;
    if (!ui::confirm(m_shell.dialogParent(), T("undeploy_title"),
                     deployText(adapter, "undeploy_confirm").arg(dataDir)))
        return;
    if (!movedFrom.isEmpty()) Settings::setMovedFromDataDir(id, {});
    const QString summary =
        QDir(dataDir).exists()
            ? bethesdaApplyUndeploy(id, adapter, dataDir, m_shell.modlistPath())
            : T("undeploy_done")
                  .arg(
                      bethesdaLeaveOldFolder(id, adapter, dataDir, m_shell.modlistPath()))
                  .arg(0)
                  .arg(0);
    ui::info(m_shell.dialogParent(), T("undeploy_title"), summary);
    updateDeployHint(); // manifest is gone, so the banner comes back
    emit gameFolderChanged();
}

// Deploy-on-launch: re-sync Data/ to the current enabled-mods list right
// before the game starts. Best-effort - it must never block a launch.
//
// A profile already deployed once is re-synced silently: the user has opted
// into deployment and the status bar says what happened afterwards.
//
// A profile that has NEVER been deployed used to be left alone here, on the
// grounds that writing into the game folder uninvited would be a surprise.
// The surprise was the other one: enabled mods, Start pressed, and the
// vanilla game starts with nothing said but a banner the user had already
// read past. So it asks - once, because after a yes there is a manifest and
// every later launch takes the silent path above - and a no still launches.
// True when a Windows tool is reading the game folder right now, having said
// so. Everything that writes to Data/ asks first: the tool runs for up to an
// hour with the window usable behind it (process_log_dialog.h), and a deploy
// under it would have it generate from a mixture of two lists.
bool DeployFlow::refuseWhileToolRuns()
{
    if (!m_shell.toolRunning()) return false;
    ui::info(m_shell.dialogParent(), T("deploy_title"), T("deploy_blocked_tool_running"));
    return true;
}

void DeployFlow::maybeDeployBeforeLaunch(const QString &id, std::function<void()> then,
                                         std::function<void()> onCancel)
{
    const auto go = [&then] {
        if (then) then();
    };
    // Not while the list is still assumptions. Everything below reads
    // "installed": the load-order prune a line later, and the deploy itself,
    // which undeploys the whole previous manifest before putting back only
    // what it can see. A row wrongly reading uninstalled here strips that
    // mod's files out of Data/ and erases the record of them. The launch goes
    // ahead regardless - this is documented as best-effort and must never
    // block one - it just does not act on a list it does not know yet.
    if (!m_shell.installStatusSettled()) {
        qCInfo(logging::lcLaunch)
            << "maybeDeployBeforeLaunch skipped: install status not settled";
        // Said, not just logged: the game is about to start on whatever was
        // deployed last, which is not what the list on screen says.
        m_shell.showStatus(T("deploy_relaunch_not_settled"), 8000);
        go();
        return;
    }
    // Nor while a Windows tool is reading Data/. Its window no longer blocks
    // this one, so Start is reachable during an hour of DynDOLOD - which is
    // the point - but the re-sync it normally does first would change the
    // folder under the tool and have it generate from a mixture of two
    // lists. The game starts on what is deployed, which is what the user
    // asked for: play now, LODs later.
    if (m_shell.toolRunning()) {
        qCInfo(logging::lcLaunch) << "maybeDeployBeforeLaunch skipped: a tool is running";
        m_shell.showStatus(T("deploy_skipped_tool_running"), 10000);
        go();
        return;
    }
    m_shell.flushPendingSave();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->dataSubdir().isEmpty()) {
        go();
        return;
    }
    QString manifestPath, backupDir;
    bethesdaStatePaths(m_shell.modlistPath(), manifestPath, backupDir);
    const QString dataDir = bethesdaDeployRoot(m_shell.dialogParent(), id, adapter,
                                                   /*allowPrompt=*/false);
    if (dataDir.isEmpty()) {
        go();
        return;
    }
    if (!QFileInfo::exists(manifestPath)) {
        // Never deployed. Only worth asking about if there is something to
        // deploy: the same rows the banner counts.
        const int pending = deployableModCount(m_shell.model().all());
        if (pending == 0) {
            go();
            return;
        }
        if (!ui::confirm(m_shell.dialogParent(), T("deploy_first_launch_title"),
                         deployText(adapter, "deploy_first_launch_body")
                             .arg(pending)
                             .arg(QDir::toNativeSeparators(dataDir)))) {
            qCInfo(logging::lcLaunch)
                << "first-launch deploy declined; starting the game as it is";
            go();
            return;
        }
    } else {
        // Already deployed once: check the same staleness rule updateDeployHint
        // uses. When the list changed since the last deploy, ask the user
        // before modifying the game folder (or let them launch as-is / cancel).
        const bool stale = deployIsStale();
        if (stale && m_askStaleDeploy) {
            switch (m_askStaleDeploy(dataDir)) {
            case StaleDeployAnswer::DeployAndLaunch:
                break;
            case StaleDeployAnswer::LaunchWithoutDeploy:
                qCInfo(logging::lcLaunch)
                    << "stale-deploy prompt: starting game without deploying";
                go();
                return;
            case StaleDeployAnswer::Cancel:
                qCInfo(logging::lcLaunch) << "stale-deploy prompt: launch cancelled";
                if (onCancel) onCancel();
                return;
            }
        }
    }
    // Creations the game downloaded move into the library first, behind a
    // progress dialog (a copy across devices takes a while), and the re-sync
    // that follows links them back before the game starts.
    const creations::Paths paths =
        creationsPathsFor(id, adapter, dataDir, m_shell.modlistPath());
    const creations::Plan plan = planCreations(m_shell.model(), id, paths);
    adoptCreations(
        paths, plan, /*modal=*/true,
        [this, id, adapter, dataDir, then](const AdoptionReport &adopted) {
            m_shell.reconcileLoadOrder(); // see onDeployBethesda
            m_shell.saveLoadOrder();
            const QList<int> order = m_shell.rowOrderForPersist();
            const auto       sources =
                gatherBethesdaSources(m_shell.model(), order, adapter, m_shell.modsDir());
            if (sources.isEmpty()) {
                if (then) then();
                return;
            }
            // No progress panel here: this is the pre-launch re-sync, it only runs when
            // a deployment already exists, and the user is on their way into the game
            // rather than watching the window.
            const QString movedFrom = Settings::movedFromDataDir(id);
            Settings::setMovedFromDataDir(id, {});
            const DeployOutcome out = bethesdaApplyDeploy(
                id, adapter, dataDir, sources,
                gatherScriptExtenderSources(m_shell.model(), order, adapter,
                                            m_shell.modsDir()),
                m_shell.modlistPath(), m_shell.loadOrder(), deployFingerprint(), {},
                movedFrom);
            updateDeployHint();
            // The summary is not shown here - the user is on their way into the game -
            // but a plugin left out is worth a line: the game starts without it.
            if (out.heldBack > 0)
                m_shell.showStatus(T("deploy_relaunch_synced_held").arg(out.heldBack),
                                   10000);
            else
                m_shell.showStatus(T("deploy_relaunch_synced"), 3000);
            // Worth saying even on the way into the game: the mods changed folders.
            if (!movedFrom.isEmpty())
                m_shell.showStatus(
                    T("deploy_moved_status").arg(QDir::toNativeSeparators(dataDir)),
                    10000);
            if (!adopted.added.isEmpty())
                m_shell.showStatus(
                    T("deploy_creations_status").arg(namesAndMore(adopted.added, 3)),
                    10000);
            else if (!adopted.failed.isEmpty())
                m_shell.showStatus(adopted.failed.first(), 10000);
            refreshScriptExtenderFlags();
            m_shell.scanMissingMasters();
            emit gameFolderChanged();
            if (then) then();
        });
}

// Read-only diagnostic for the experimental Bethesda deployment: shows every
// resolved path (Data/, Plugins.txt, Oblivion.ini) and whether it exists, the
// manifest state, what would be deployed, and the Proton-prefix candidates
// probed - so a failed path resolution is obvious when testing.  Copyable.
void DeployFlow::onInspectDeployment()
{
    if (!m_shell.hasProfile()) return;
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->dataSubdir().isEmpty()) {
        ui::info(m_shell.dialogParent(), T("deploy_inspect_title"),
                 T("deploy_not_supported"));
        return;
    }

    // Resolve every path via the same bethesda* helpers the real deploy path
    // uses, gather into a plain Facts, then let deployment_report format it and
    // report_dialog show it - the two testable/reusable halves.
    deployment_report::Facts f;
    f.gameName   = m_shell.currentGameName();
    f.gameId     = id;
    f.steamAppId = adapter->steamAppId();
    switch (adapter->loadOrderStyle()) {
    case LoadOrderStyle::TimestampPluginsTxt:
        f.loadOrderStyle = "timestamp + Plugins.txt (Oblivion/FO3/FNV)";
        break;
    case LoadOrderStyle::AsteriskPluginsTxt:
        f.loadOrderStyle = "*-prefixed Plugins.txt (Skyrim SE/FO4)";
        break;
    case LoadOrderStyle::PlainListPluginsTxt:
        f.loadOrderStyle =
            "Plugins.txt in Data/, added to the game's list (Oblivion Remastered)";
        break;
    case LoadOrderStyle::OpenMW:
        f.loadOrderStyle = "OpenMW";
        break;
    default:
        f.loadOrderStyle = "unknown";
        break;
    }

    const QString dataDir = bethesdaDeployRoot(m_shell.dialogParent(), id, adapter,
                                                   /*allowPrompt=*/false);
    f.dataFolder          = {dataDir, !dataDir.isEmpty() && QDir(dataDir).exists()};

    const QString installDir = bethesdaGameRoot(adapter, dataDir);
    f.installDirKnown        = !installDir.isEmpty();
    if (f.installDirKnown) {
        const QString se = findScriptExtenderLoader(adapter, installDir);
        f.scriptExtender = se.isEmpty() ? QString() : QFileInfo(se).fileName();
    }

    const QString pluginsTxt =
        dataDir.isEmpty() ? QString() : resolveBethesdaPluginsTxt(id, adapter, dataDir);
    f.pluginsTxt = {pluginsTxt, !pluginsTxt.isEmpty() && QFileInfo::exists(pluginsTxt)};
    f.pluginsTxtTwin = otherSpellingBeside(pluginsTxt);
    if (!creations::slugForProfile(id).isEmpty()) {
        f.showContentCatalog  = true;
        const QString catalog = resolveContentCatalog(id, adapter, dataDir);
        f.contentCatalog = {catalog, !catalog.isEmpty() && QFileInfo::exists(catalog)};
    }

    if (id == QLatin1String("oblivion") && !dataDir.isEmpty()) {
        f.showOblivionIni    = true;
        const QString iniDir = resolveBethesdaIniDir(id, adapter, dataDir);
        const QString iniPath =
            iniDir.isEmpty() ? QString() : QDir(iniDir).filePath("Oblivion.ini");
        f.oblivionIni = {iniPath, !iniPath.isEmpty() && QFileInfo::exists(iniPath)};
    }

    QString manifestPath, backupDir;
    bethesdaStatePaths(m_shell.modlistPath(), manifestPath, backupDir);
    f.manifestPath = manifestPath;
    f.backupDir    = backupDir;
    f.haveManifest = QFileInfo::exists(manifestPath);
    if (f.haveManifest) {
        QFile mf(manifestPath);
        if (mf.open(QIODevice::ReadOnly | QIODevice::Text)) {
            f.deployedFileCount =
                int(bethesda_deploy::manifestFromJson(QString::fromUtf8(mf.readAll()))
                        .files.size());
            mf.close();
        }
    }

    const QList<ModEntry> modRows = m_shell.model().all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &it = modRows.at(i);
        if (it.isMod() && it.checked && it.isInstalled()) ++f.enabledInstalledMods;
    }
    f.dataRootCount =
        int(gatherBethesdaSources(m_shell.model(), m_shell.rowOrderForPersist(), adapter,
                                  m_shell.modsDir())
                .size());

    f.prefixCandidates = bethesdaPrefixUserDirs(adapter, dataDir);
    for (const QString &p : f.prefixCandidates)
        f.prefixExists << (QDir(p).exists() ? QStringLiteral("  [found]")
                                            : QStringLiteral("  [MISSING]"));

    ui::showMonospaceReport(m_shell.dialogParent(), T("deploy_inspect_title"),
                            deployment_report::format(f), 760, 520);
}

bool DeployFlow::launchProgram(QString                             &storedPath,
                               std::function<void(const QString &)> savePath,
                               const QString &execName, const QString &locateTitle,
                               bool monitored)
{
    // Auto-detect via PATH if not configured or binary moved, then the
    // Flathub OpenMW, which puts no openmw on PATH.
    if (storedPath.isEmpty() || !QFile::exists(storedPath)) {
        storedPath = QStandardPaths::findExecutable(execName);
        if (storedPath.isEmpty())
            storedPath = openmw_paths::flatpakWrapper(QDir::homePath());
        if (!storedPath.isEmpty() && savePath) savePath(storedPath);
    }

    // Still not found - ask user
    if (storedPath.isEmpty() || !QFile::exists(storedPath)) {
        storedPath =
            QFileDialog::getOpenFileName(m_shell.dialogParent(), locateTitle, "/usr/bin");
        if (storedPath.isEmpty()) return false;
        if (savePath) savePath(storedPath);
    }

    // The Flatpak's wrapper would open the launcher whichever button was
    // pressed, so the program is named through flatpak run.
    const openmw_paths::Command cmd = openmw_paths::commandFor(storedPath, execName);
    qCInfo(logging::lcLaunch) << "launch" << execName << "via" << cmd.program << cmd.args;

    if (monitored) {
        auto *proc = new QProcess(this);
        subprocess::applyEnv(*proc); // scrub AppImage Qt env for the launched program
        connect(proc, &QProcess::finished, this,
                [this, proc](int code, QProcess::ExitStatus) {
                    proc->deleteLater();
                    // The only launch in the app that really does see the game quit.
                    emit launchFinished();
                    if (code != 0)
                        QTimer::singleShot(0, this,
                                           [this] { m_shell.triageOpenMWLog(); });
                });
        proc->start(cmd.program, cmd.args);
        if (!proc->waitForStarted(3000)) {
            proc->deleteLater();
            ui::warn(m_shell.dialogParent(), T("launch_error_title"),
                     T("launch_error_body").arg(storedPath));
            return false;
        }
        emit launchMonitored();
        return true;
    }
    if (!subprocess::startDetached(cmd.program, cmd.args)) {
        ui::warn(m_shell.dialogParent(), T("launch_error_title"),
                 T("launch_error_body").arg(storedPath));
        return false;
    }
    return true;
}

// Start for the nv-rs profile (nvrs.h). The program is remembered, found in
// the usual places or asked for; what runs is `play.sh --mod-manager`, which
// plays the install this profile deployed into and reads the Plugins.txt it
// wrote into the prefix. Watched, not detached: play.sh stays in the
// foreground until the game quits, so this is the second launch in the app
// (after OpenMW's) that really sees the game end and can release the button
// itself.
bool DeployFlow::launchNvRs(const QString &id)
{
    QString chosen = nvrs::findProgram(Settings::nvrsPath(id));
    if (chosen.isEmpty()) {
        chosen = QFileDialog::getOpenFileName(m_shell.dialogParent(), T("nvrs_locate"),
                                              QDir::homePath());
        if (chosen.isEmpty()) return false;
    }
    const nvrs::Command cmd = nvrs::commandFor(chosen);
    if (!cmd.valid()) {
        ui::warn(m_shell.dialogParent(), T("launch_error_title"),
                 T("nvrs_not_runnable").arg(chosen));
        Settings::setNvrsPath(id, QString()); // ask again next time, not for this
        return false;
    }
    Settings::setNvrsPath(id, chosen);
    qCInfo(logging::lcLaunch).nospace()
        << "launch game: nv-rs " << cmd.program << " " << cmd.args.join(QLatin1Char(' '))
        << " in " << cmd.workingDir;

    auto *proc = new QProcess(this);
    // The same scrub applyEnv does, with the engine's variables on top.
    QProcessEnvironment env = subprocess::childEnvironment();
    for (const auto &kv : cmd.env) env.insert(kv.first, kv.second);
    proc->setProcessEnvironment(env);
    proc->setWorkingDirectory(cmd.workingDir);
    // play.sh talks on stdout: where it found the game, which plugin list it
    // read, each DLL it cannot load. Let it through rather than buffer it.
    proc->setProcessChannelMode(QProcess::ForwardedChannels);
    connect(proc, &QProcess::finished, this,
            [this, proc](int code, QProcess::ExitStatus) {
                proc->deleteLater();
                qCInfo(logging::lcLaunch) << "launch game: nv-rs quit with" << code;
                emit launchFinished();
                if (code != 0)
                    ui::warn(m_shell.dialogParent(), T("launch_error_title"),
                             T("nvrs_exit_error")
                                 .arg(code)
                                 .arg(nvrs::ownDir() + QStringLiteral("/logs")));
            });
    proc->start(cmd.program, cmd.args);
    if (!proc->waitForStarted(3000)) {
        proc->deleteLater();
        ui::warn(m_shell.dialogParent(), T("launch_error_title"),
                 T("launch_error_body").arg(cmd.program));
        return false;
    }
    emit launchMonitored();
    return true;
}

const game_runtime::Probe &DeployFlow::gameRuntimeProbe()
{
    const QString id = m_shell.currentGameId();
    if (id == m_gameRuntimeFor) return m_gameRuntime; // cached per profile

    m_gameRuntimeFor = id;
    m_gameRuntime    = {};
    if (id.isEmpty()) return m_gameRuntime;

    // Same exe resolution the script-extender check performs, for the same
    // reason: the path the profile launches is the one whose version counts.
    QString exe = Settings::gameExePath(id);
    if (!QFileInfo::exists(exe)) exe = GameProfileRegistry::findSteamGameExe(id);
    if (!QFileInfo::exists(exe)) exe = GameProfileRegistry::findGogGameExe(id);
    if (exe.isEmpty()) return m_gameRuntime;

    const QFileInfo fi(exe);
    // The loader's stem, from the adapter's own list: "f4se_loader.exe" ->
    // "f4se", which is what the runtime DLL beside it is named after.
    QString prefix;
    if (const GameAdapter *ad = GameAdapterRegistry::find(id)) {
        const QStringList loaders = ad->scriptExtenderLoaders();
        if (!loaders.isEmpty())
            prefix = QFileInfo(loaders.first())
                         .completeBaseName()
                         .section(QStringLiteral("_loader"), 0, 0);
    }
    m_gameRuntime = game_runtime::probe(fi.absolutePath(), fi.fileName(), prefix);
    return m_gameRuntime;
}

// Read where skseFindingsFor reads it: the resolved Data/ (no prompt) and the
// profile's deploy manifest. Not cached - a deploy changes the answer, and
// the reading is one small JSON file.
QString DeployFlow::gameRoot()
{
    if (!m_shell.hasProfile()) return {};
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->dataSubdir().isEmpty()) return {};
    return bethesdaGameRoot(adapter,
                            bethesdaResolveDataDir(m_shell.dialogParent(), id, adapter,
                                                   /*allowPrompt=*/false));
}

DeployFlow::GameData DeployFlow::gameData()
{
    GameData out;
    if (!m_shell.hasProfile()) return out;
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->dataSubdir().isEmpty()) return out;
    out.dataDir = bethesdaDeployRoot(m_shell.dialogParent(), id, adapter,
                                         /*allowPrompt=*/false);
    if (out.dataDir.isEmpty()) return out;

    QString manifestPath, backupDir;
    bethesdaStatePaths(m_shell.modlistPath(), manifestPath, backupDir);
    QFile mf(manifestPath);
    if (mf.open(QIODevice::ReadOnly)) {
        const auto man =
            bethesda_deploy::manifestFromJson(QString::fromUtf8(mf.readAll()));
        for (const auto &df : man.files) {
            QString rel = df.rel.toLower();
            rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
            out.deployed.insert(rel);
        }
    }
    return out;
}

// Which mod put each deployed file there, lowercased Data-relative path to
// mod name, straight out of the deploy manifest. Empty when there is no
// manifest, which means nothing in the game folder came from here.
static QHash<QString, QString> manifestOwners(const QString &manifestPath)
{
    QHash<QString, QString> owners;
    QFile                   mf(manifestPath);
    if (!mf.open(QIODevice::ReadOnly)) return owners;
    const auto man = bethesda_deploy::manifestFromJson(QString::fromUtf8(mf.readAll()));
    for (const auto &df : man.files) {
        // '/'-separated like every other Data-relative path in the app, so a
        // manifest written from a Windows spelling still answers (gameData()
        // normalises the same way).
        QString rel = df.rel.toLower();
        rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
        owners.insert(rel, df.sourceMod);
    }
    return owners;
}

QHash<QString, QString> DeployFlow::deployedOwners() const
{
    QString manifestPath, backupDir;
    bethesdaStatePaths(m_shell.modlistPath(), manifestPath, backupDir);
    return manifestOwners(manifestPath);
}

// The paths for skse_check::gather, which does the reading. Only the "where"
// lives here: which exe this profile launches, where its Data/ is, and which
// mod put each file there according to the deploy manifest.
static skse_check::Facts gatherSkseFacts(const QString &id, const QString &dataDir,
                                         const QString &manifestPath)
{
    QString exe = Settings::gameExePath(id);
    if (!QFileInfo::exists(exe)) exe = GameProfileRegistry::findSteamGameExe(id);
    if (!QFileInfo::exists(exe)) exe = GameProfileRegistry::findGogGameExe(id);

    // Data/ is one level under the game root for every game that has one, and
    // a game without one has no script extender plugins to check.
    const QString gameRoot = QFileInfo(dataDir).absolutePath();

    return skse_check::gather(exe, gameRoot, dataDir + QStringLiteral("/SKSE/Plugins"),
                              manifestOwners(manifestPath));
}

// The version a named plugin declares about itself, out of records the
// script-extender check has already read. Empty for a plugin that is not
// installed, so the caller can stay quiet about it.
static pe_info::Version declaredPluginVersion(const skse_check::Facts &facts,
                                              const QString           &pluginName)
{
    for (const skse_check::Plugin &p : facts.plugins)
        if (p.declared.valid &&
            p.declared.name.compare(pluginName, Qt::CaseInsensitive) == 0)
            return pe_info::decodeSkseVersion(p.declared.pluginVersion);
    return {};
}

// Both deployed-Data verdicts for one profile, or empty ones when the game
// does not deploy into a Data/ or has never been deployed - with no manifest
// nothing in the game folder came from here. One pass over the plugin
// records serves both: reading every DLL twice is the kind of per-file work
// this library cannot afford.
static void deployedDataFindings(QWidget *parent, const QString &gameId,
                                 const QString &modlistFile, skse_check::Findings *skse,
                                 kid_check::Findings *kid)
{
    const GameAdapter *adapter = GameAdapterRegistry::find(gameId);
    if (!adapter || adapter->dataSubdir().isEmpty()) return;
    QString manifestPath, backupDir;
    bethesdaStatePaths(modlistFile, manifestPath, backupDir);
    if (!QFileInfo::exists(manifestPath)) return;
    const QString dataDir =
        bethesdaResolveDataDir(parent, gameId, adapter, /*allowPrompt=*/false);
    if (dataDir.isEmpty()) return;

    const skse_check::Facts facts = gatherSkseFacts(gameId, dataDir, manifestPath);
    if (skse) *skse = skse_check::evaluate(facts);
    if (kid) {
        const pe_info::Version v =
            declaredPluginVersion(facts, QStringLiteral("Keyword Item Distributor"));
        *kid = kid_check::evaluate(
            kid_check::gather(dataDir, manifestOwners(manifestPath), v));
    }
}

// The folder holding the program the game really runs, which is where a
// ReShade installer is pointed and where its add-ons read their config.
//
// The longest exe path the adapter declares that is actually on disk. A game
// whose program is buried keeps a launcher stub at the root - Avowed.exe over
// Alabama/Binaries/Win64/Avowed-Win64-Shipping.exe - and the stub is not what
// ReShade hooks. For the usual game, whose only exe is at the root, the
// longest is that one and this is the root.
static QString gameProgramDir(const GameAdapter *adapter, const QString &gameRoot)
{
    if (!adapter || gameRoot.isEmpty()) return {};
    QStringList exes = gameExeNames(adapter);
    std::sort(exes.begin(), exes.end(),
              [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const QString &rel : std::as_const(exes)) {
        const QString full = QDir(gameRoot).filePath(rel);
        if (QFileInfo::exists(full)) return QFileInfo(full).absolutePath();
    }
    return {};
}

// Script mods deployed for a game with no UE4SS installed.
//
// UE4SS is a dll the player installs themselves, as ReShade is, and this app
// deliberately does not manage it: it is version-gated against the game build
// and two copies at once break the game. So the mods can be placed perfectly
// and still do nothing, and the only honest thing to do is say so.
//
// Recognised the same way the deploy recognises them - a mod with a top-level
// folder holding Scripts/main.lua or dlls/main.dll - rather than by reading
// the manifest, so it answers before the first deploy as well as after.
static QStringList ue4ssModsWithoutLoader(const QString &gameId,
                                          const QList<ModEntry> &rows,
                                          QString *dirOut);

// See the declaration above.
static QStringList ue4ssModsWithoutLoader(const QString &gameId,
                                          const QList<ModEntry> &rows,
                                          QString *dirOut)
{
    if (dirOut) dirOut->clear();
    const GameAdapter *adapter = GameAdapterRegistry::find(gameId);
    if (!adapter || adapter->ue4ssModsSubdir().isEmpty()) return {};

    // The cheap half first: no script mod in the list, nothing to look up.
    const root_routes::Routes routes = root_routes::forAdapter(adapter);
    QStringList               found;
    for (const ModEntry &row : rows) {
        if (!row.isMod() || !row.checked || row.modPath.isEmpty()) continue;
        if (row.installStatus != int(InstallStatus::Installed)) continue;
        const QDir base(row.modPath);
        for (const QFileInfo &top :
             base.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            bool isMod = false;
            for (const QString &marker : routes.ue4ssMarkers)
                if (!caseless::resolve(top.filePath(), marker).isEmpty()) {
                    isMod = true;
                    break;
                }
            if (!isMod) continue;
            found << QStringLiteral("%1: %2").arg(row.effectiveName(), top.fileName());
        }
    }
    if (found.isEmpty()) return {};

    // UE4SS lives beside the game's real program, which for an Unreal game is
    // several folders down - the same folder a ReShade installer is pointed
    // at. Its own dll is what says it is there; the Mods folder alone is not,
    // since this app creates that itself.
    const QString dataDir = Settings::dataDir(gameId);
    if (dataDir.isEmpty()) return {};
    const QString dir = gameProgramDir(adapter, bethesdaGameRoot(adapter, dataDir));
    if (dir.isEmpty()) return {};
    for (const QString &rel : {QStringLiteral("UE4SS.dll"),
                               QStringLiteral("ue4ss/UE4SS.dll"),
                               QStringLiteral("dwmapi.dll"),
                               QStringLiteral("ue4ss/dwmapi.dll")})
        if (!caseless::resolve(dir, rel).isEmpty()) return {};   // it is installed
    if (dirOut) *dirOut = dir;
    return found;
}

// Mods that are nothing but a ReShade preset, and whether ReShade is there to
// read them. Empty for every game nobody has done that to, which is nearly
// all of them: the loop stops at the first question for a mod with no
// ReShade file in it.
static reshade_check::Findings reshadeFindings(QWidget *parent, const QString &gameId,
                                               const QList<ModEntry> &rows)
{
    reshade_check::Findings out;
    const GameAdapter *adapter = GameAdapterRegistry::find(gameId);
    if (!adapter || adapter->dataSubdir().isEmpty()) return out;

    QStringList found;
    for (const ModEntry &row : rows) {
        if (!row.isMod() || !row.checked || row.modPath.isEmpty()) continue;
        if (row.installStatus != int(InstallStatus::Installed)) continue;
        if (!reshade_check::isOnlyConfig(row.modPath)) continue;
        found << QStringLiteral("%1: %2").arg(
            row.effectiveName(),
            reshade_check::configFilesIn(row.modPath).join(QStringLiteral(", ")));
    }
    if (found.isEmpty()) return out;   // nothing to say, nothing to look up

    const QString dataDir =
        bethesdaResolveDataDir(parent, gameId, adapter, /*allowPrompt=*/false);
    if (dataDir.isEmpty()) return out;
    out.exeDir = gameProgramDir(adapter, bethesdaGameRoot(adapter, dataDir));
    if (out.exeDir.isEmpty()) return out;
    out.present = reshade_check::installedIn(out.exeDir);
    out.rows    = found;
    return out;
}

static skse_check::Findings skseFindingsFor(QWidget *parent, const QString &gameId,
                                            const QString &modlistFile)
{
    skse_check::Findings out;
    deployedDataFindings(parent, gameId, modlistFile, &out, nullptr);
    return out;
}

// Stamp the rows whose script-extender DLL cannot load against the installed
// game, so the list says it without being asked. Runs when Data/ changes, not
// from a paint path: it reads every plugin DLL in the game folder.
void DeployFlow::refreshScriptExtenderFlags()
{
    if (!m_shell.hasProfile()) return;
    const auto findings = skseFindingsFor(m_shell.dialogParent(), m_shell.currentGameId(),
                                          m_shell.modlistPath());

    // Same split as the launch dialog: when the game kept a format an earlier
    // version introduced, the build the mod needs is for that version, and
    // the tooltip must not send anyone to update the game again.
    const bool inherited =
        findings.formatSince.valid && !findings.formatSince.sameRuntime(findings.game);
    const QString game  = findings.game.shortString();
    const QString since = findings.formatSince.shortString();

    QHash<QString, QString> stale; // mod label -> tooltip detail
    for (const skse_check::Stale &st : findings.stale) {
        if (st.mod.isEmpty()) continue;
        const QString when    = st.built.toString(QStringLiteral("yyyy-MM-dd"));
        const bool    refused = st.outcome == skse_check::Stale::Outcome::RefusedBySkse;
        QString       detail;
        if (st.declaredFor.valid) {
            const QString made = st.declaredFor.shortString();
            detail =
                refused ? T("skse_row_detail_for_refused")
                              .arg(st.file, when, made, game, since)
                : inherited
                    ? T("skse_row_detail_for_since").arg(st.file, when, made, since, game)
                    : T("skse_row_detail_for").arg(st.file, when, made, game);
        } else {
            detail = refused ? T("skse_row_detail_refused").arg(st.file, when, since)
                     : inherited
                         ? T("skse_row_detail_since").arg(st.file, when, since, game)
                         : T("skse_row_detail").arg(st.file, when, game);
        }
        stale.insert(st.mod, detail);
    }

    ModlistModel &model = m_shell.model();
    for (int i = 0; i < model.count(); ++i) {
        const ModRow item(&model, model.rowId(i));
        if (!mod_row::isMod(item)) continue;
        QString label = item->data(ModRole::CustomName).toString();
        if (label.isEmpty()) label = item->text();

        const auto hit     = stale.constFind(label);
        const bool isStale = hit != stale.constEnd();
        item->setData(ModRole::ScriptExtenderStale, isStale);
        item->setData(ModRole::ScriptExtenderDetail, isStale ? *hit : QString());

        // Composed the same way the mod-properties dialog composes it, plus
        // the detail. A later property edit rewrites it without this line;
        // the next deploy puts it back, and a missing tooltip is better than
        // a stale one that names the wrong game version.
        QStringList   tip;
        const QString modPath = item->data(ModRole::ModPath).toString();
        const QString annot   = item->data(ModRole::Annotation).toString();
        if (!modPath.isEmpty()) tip << modPath;
        if (!annot.isEmpty()) tip << annot;
        if (isStale) tip << *hit;
        item->setToolTip(tip.join(QStringLiteral("\n\n")));
    }

    m_shell.repaintList();

    // Logged because the report this feature exists for is "my mod is not
    // marked" or "why is this one on the list", and the answer is which game
    // version was read and how many rows matched a finding.
    if (findings.game.valid)
        qCInfo(logging::lcLaunch).nospace()
            << "skse check: game=" << findings.game.shortString() << " loader="
            << (findings.loaderFile.isEmpty() ? QStringLiteral("(none)")
                                              : findings.loaderFile)
            << (findings.missingLoader ? QStringLiteral(" (missing)") : QString())
            << " dbFormat=" << findings.databaseFormat
            << " since=" << findings.formatSince.shortString()
            << " anchor=" << findings.anchor.toString(Qt::ISODate)
            << " stale=" << findings.stale.size() << " refused=" << findings.refused
            << " marked=" << stale.size();
}

// Pre-launch sanity check: the warnings the rows already carry (missing
// dependencies, empty installs, forbidden mods enabled) and the script
// extender's verdict on what Data/ now holds, in a summary dialog with a
// Launch-anyway / Cancel choice when any fired. True when the caller should go
// on. Missing masters are not among them: the OpenMW sync and the Bethesda
// deploy both leave such a plugin out of the game, so it cannot stop the
// launch, and the row's red mark says so.
modlist_doctor::Findings DeployFlow::doctorFindings()
{
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->dataSubdir().isEmpty()) return {};
    const QString dataDir = bethesdaResolveDataDir(m_shell.dialogParent(), id, adapter,
                                                   /*allowPrompt=*/false);
    QString       manifestPath, backupDir;
    bethesdaStatePaths(m_shell.modlistPath(), manifestPath, backupDir);

    // Every row, separators included, so the pairing's indices line up.
    const QList<ModEntry>           all = m_shell.model().all();
    QList<modlist_doctor::ModInput> mods;
    QList<translation_names::Row>   rows;
    for (const ModEntry &e : all) {
        modlist_doctor::ModInput m;
        m.label   = e.effectiveName();
        m.isMod   = e.isMod();
        m.enabled = e.isMod() && e.checked && e.isInstalled();
        m.modPath = e.modPath;
        if (!e.modPath.isEmpty())
            m.deployRoot = install_layout::deployRoot(e.modPath, m_shell.modsDir());
        mods << m;
        rows << translation_names::Row{e.effectiveName(), e.isMod()};
    }
    QString lang = m_shell.translationLanguage();
    if (lang.isEmpty()) lang = target_language::fromLocale(QLocale::system().name());
    QList<modlist_doctor::TranslationPair> pairs;
    for (const translation_names::Pair &p : translation_names::pairs(rows, lang))
        pairs << modlist_doctor::TranslationPair{p.translation, p.source};
    return modlist_doctor::evaluate(
        modlist_doctor::gather(mods, pairs, manifestOwners(manifestPath), dataDir));
}

bool DeployFlow::confirmLaunchIfWarnings()
{
    if (m_suppressLaunchSanityCheck) return true;

    // Refresh cached missing-dependency flags against the live checkbox states
    // so a toggle made just before clicking Start never raises stale warnings.
    m_shell.flushPendingSave();
    m_shell.scanMissingDependencies();

    const QString     gameId       = m_shell.currentGameId();
    const QStringList acknowledged = Settings::acknowledgedDlls(gameId);
    auto warnings = launch_warnings::scan(m_shell.model().all(), m_shell.forbidden(),
                                          gameId, acknowledged);

    // What the deployed Data/ says: script-extender plugins against the
    // installed game, and configs a distributor no longer reads where they
    // sit. One pass for both. The rows go with the first so the dialog can
    // say which of the named mods have no Nexus page and so have never been
    // part of an update check.
    skse_check::Findings skse;
    kid_check::Findings  kid;
    deployedDataFindings(m_shell.dialogParent(), gameId, m_shell.modlistPath(), &skse,
                         &kid);
    launch_warnings::addScriptExtender(warnings, skse, m_shell.model().all(),
                                       Settings::acknowledgedSksePlugins(gameId));
    launch_warnings::addStrayConfigs(warnings, kid);
    // A mod that is only a ReShade preset, on a game with no ReShade beside
    // its program: the files deploy, the row reads installed, and nothing
    // happens until the user installs the tool themselves.
    launch_warnings::addReShade(warnings,
                                reshadeFindings(m_shell.dialogParent(), gameId,
                                                m_shell.model().all()));
    // Script mods for a game whose UE4SS the player has not installed: the
    // folders are placed and mods.txt names them, and the dll that reads
    // either is not there, so they do nothing in exactly the same silence a
    // ReShade preset does without ReShade.
    {
        QString       dir;
        const QStringList mods =
            ue4ssModsWithoutLoader(gameId, m_shell.model().all(), &dir);
        launch_warnings::addUe4ss(warnings, mods, dir);
    }
    launch_warnings::addDoctor(warnings, doctorFindings());

    // Whether the save behind "Continue" can still be loaded. The ini dir is
    // the game's own Documents/My Games folder, and the saves sit beside the
    // ini in it - resolveBethesdaIniDir already does the prefix hunting, and
    // returns empty for a game with no such folder, which keeps this quiet
    // everywhere it does not apply.
    const GameAdapter *adapter = GameAdapterRegistry::find(gameId);
    const QString      dataDir =
        adapter && !adapter->dataSubdir().isEmpty()
                 ? bethesdaResolveDataDir(m_shell.dialogParent(), gameId, adapter,
                                          /*allowPrompt=*/false)
                 : QString();
    const QString myGames =
        dataDir.isEmpty() ? QString() : resolveBethesdaIniDir(gameId, adapter, dataDir);
    if (!myGames.isEmpty()) {
        QStringList willLoad = m_shell.loadOrder();
        // The game reads its Creation Club list whatever the manager wrote,
        // and no load order names one; without these every save looks like it
        // is missing the Fishing plugin.
        willLoad += save_check::creationClubPlugins(bethesdaGameRoot(adapter, dataDir));
        // And the game's own list, which is not the same as the managed one:
        // .esl files can be active there and untracked here, and every one of
        // those would otherwise be reported as a mod the save has lost.
        willLoad += save_check::activePlugins(
            resolveBethesdaPluginsTxt(gameId, adapter, dataDir));
        launch_warnings::addSaveCheck(
            warnings,
            save_check::evaluate(
                save_check::readNewest(myGames + QStringLiteral("/Saves")), willLoad));
    }

    // What else is sitting on the card. Not about the modlist at all, which
    // is why it is the last thing added and why it stays out of total():
    // the game will start either way, with a smaller DXGI budget than the
    // card could give it. Off by default for nobody - on, and switchable
    // from Settings or from the dialog's own box.
    if (Settings::vramCheckEnabled()) {
        launch_warnings::addVramHolders(
            warnings, vram_check::evaluate(vram_check::gather(),
                                           static_cast<int>(QCoreApplication::applicationPid())));
    }

    if (!warnings.anything()) return true;

    const auto choice = launch_warnings::showDialog(m_shell.dialogParent(), warnings);
    if (choice.suppress) m_suppressLaunchSanityCheck = true;
    // "Don't check this again": the permanent one, same switch as the menu.
    if (choice.muteVram) Settings::setVramCheckEnabled(false);
    // "Don't warn about these DLLs again": each listed mod, with its DLLs as
    // they are now - a DLL added later is news again (nvrs.h).
    if (choice.ackDlls) {
        QStringList entries = acknowledged;
        for (const auto &[path, dlls] : std::as_const(warnings.nativeRuntimeDllMods))
            entries = nvrs::acknowledge(entries, path, dlls);
        Settings::setAcknowledgedDlls(gameId, nvrs::pruneAcknowledged(entries));
        // The script-extender rows keep their own list: these are keyed by mod
        // label and build date, and nvrs::pruneAcknowledged would drop them
        // all, since it drops entries whose folder is gone and a label is not
        // a folder.
        QStringList skseAcks = Settings::acknowledgedSksePlugins(gameId);
        for (const QString &e : std::as_const(warnings.scriptExtenderAck))
            if (!e.isEmpty() && !skseAcks.contains(e)) skseAcks << e;
        Settings::setAcknowledgedSksePlugins(gameId, skseAcks);
    }
    // Not a launch, and not a plain cancel either: the user asked whether the
    // mods holding the game back have newer builds. Answering that is the
    // point of the button, so it runs and the launch does not.
    if (choice.checkUpdates) m_shell.checkUpdatesForMods(warnings.scriptExtenderMods);
    // Said out loud, because the alternative is what happened on 2026-12-14:
    // ten launches in a row logged "launch game: ..." and then nothing at all,
    // and the silence read as a broken launcher rather than as a dialog the
    // user had answered with Cancel.
    qCInfo(logging::lcLaunch).nospace()
        << "launch warnings: " << warnings.total() << " shown, user chose "
        << (choice.proceed        ? "launch"
            : choice.checkUpdates ? "check for updates (launch abandoned)"
                                  : "cancel (launch abandoned)");
    return choice.proceed;
}

bool DeployFlow::refuseLaunchIfRebootPending()
{
    return launch_warnings::refuseIfRebootPending(m_shell.dialogParent());
}

void DeployFlow::onLaunchOpenMW()
{
    if (refuseLaunchIfRebootPending()) return;
    m_shell.flushPendingSave();
    if (!confirmLaunchIfWarnings()) return;
    offerGroundcover(openmw_paths::configDir());
    // After the guards, so a cancelled warning dialog never stands the button
    // down. Released again below when nothing starts.
    emit          launchStarted();
    const QString id   = m_shell.currentGameId();
    QString       path = m_shell.openmwPath();
    if (!launchProgram(
            path, [id](const QString &p) { Settings::setOpenmwPath(id, p); }, "openmw",
            T("launch_locate_openmw"),
            /*monitored=*/true))
        emit launchFinished();
    m_shell.setOpenmwPath(path);
}

void DeployFlow::onLaunchOpenMWLauncher()
{
    if (refuseLaunchIfRebootPending()) return;
    m_shell.flushPendingSave();
    if (!confirmLaunchIfWarnings()) return;
    offerGroundcover(openmw_paths::configDir());
    // The Launcher button's hold, as the other profiles' Launcher has it:
    // "Launching…" from the click, watched by process name so it lasts while
    // the launcher is up rather than a fixed half minute. After the guards, so
    // a cancelled warning dialog never stands the button down.
    emit          launcherStarted();
    const QString id   = m_shell.currentGameId();
    QString       path = m_shell.openmwLauncherPath();
    if (launchProgram(
            path, [id](const QString &p) { Settings::setOpenmwLauncherPath(id, p); },
            "openmw-launcher", T("launch_locate_launcher")))
        watchLauncher(
            openmw_paths::processNameFor(path, QStringLiteral("openmw-launcher")));
    else
        emit launcherFinished();
    m_shell.setOpenmwLauncherPath(path);
}

// Helper used by both launch functions: tries Heroic URL → Heroic binary →
// Heroic Flatpak → direct exe, in that order.  Returns true if anything started.
// Hand the game to Heroic, which runs whatever Heroic is configured to run -
// for Cyberpunk 2077 that is REDprelauncher. Right for the Launcher button,
// wrong for Start; launchGogExeDirectly is Start's route.
//
// Every path logs. This branch used to write nothing at all on any outcome,
// which is how "Cyberpunk does not start" arrived with a log identical to the
// launches that worked. Note what a true here does and does not mean: the
// desktop accepted the URL, not that Heroic did anything with it.
static bool launchViaGog(const QString &gogExe)
{
    if (gogExe.isEmpty() || !QFile::exists(gogExe)) {
        qCWarning(logging::lcLaunch)
            << "launch gog: no exe at"
            << (gogExe.isEmpty() ? QStringLiteral("(none)") : gogExe);
        return false;
    }

    // Pass the full exe path - the lookup matches entries whose install_path
    // is a prefix of it, so subdir exes (e.g. bin/x64/...) work too.
    const QString appId = GameProfileRegistry::findHeroicGogAppId(gogExe);
    qCInfo(logging::lcLaunch).nospace()
        << "launch gog: exe=" << gogExe << " heroicAppId="
        << (appId.isEmpty() ? QStringLiteral("(not in Heroic)") : appId);
    if (!appId.isEmpty()) {
        const QString url = "heroic://launch/gog/" + appId;
        if (subprocess::startDetached("xdg-open", {url})) {
            qCInfo(logging::lcLaunch) << "launch gog: handed" << url
                                      << "to the desktop (Heroic reports nothing back)";
            return true;
        }
        qCWarning(logging::lcLaunch) << "launch gog: xdg-open failed for" << url;
        if (subprocess::startDetached("heroic", {"launch", appId})) {
            qCInfo(logging::lcLaunch) << "launch gog: ran heroic launch" << appId;
            return true;
        }
        if (subprocess::startDetached(
                "flatpak", {"run", "com.heroicgameslauncher.hgl", "launch", appId})) {
            qCInfo(logging::lcLaunch)
                << "launch gog: ran the Heroic flatpak for" << appId;
            return true;
        }
        qCWarning(logging::lcLaunch) << "launch gog: nothing could reach Heroic";
    }
    // Native Linux builds only. Spawning a Windows .exe with no runner looked
    // like success - startDetached reports the fork, not what the child did -
    // so a GOG Windows game reported a launch and showed nothing.
    if (gogExe.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
        qCWarning(logging::lcLaunch)
            << "launch gog: no Heroic entry and" << gogExe
            << "is a Windows exe - not running it without a prefix";
        return false;
    }
    const bool ok = subprocess::startDetached(gogExe, {});
    qCInfo(logging::lcLaunch) << "launch gog: ran" << gogExe << "directly ->" << ok;
    return ok;
}

// Start's route for a Heroic game: the game's own exe, in the prefix Heroic
// made, with the runner Heroic recorded. False when any of those is unknown,
// and then the caller falls back to launchViaGog.
static bool launchGogExeDirectly(const QString &gogExe)
{
    if (gogExe.isEmpty() || !QFile::exists(gogExe)) return false;
    const QString installDir = QFileInfo(gogExe).path();
    const QString prefix     = store_scan::heroicPrefixForInstall(installDir);
    const store_scan::HeroicRunner runner =
        store_scan::heroicRunnerForInstall(installDir);
    const heroic_launch::Command cmd = heroic_launch::build(runner, prefix, gogExe);
    qCInfo(logging::lcLaunch).nospace()
        << "launch gog direct: prefix="
        << (prefix.isEmpty() ? QStringLiteral("(none)") : prefix)
        << " runner=" << (runner.bin.isEmpty() ? QStringLiteral("(none)") : runner.bin)
        << " type=" << (runner.type.isEmpty() ? QStringLiteral("(none)") : runner.type)
        << " app="
        << (runner.appName.isEmpty() ? QStringLiteral("(none)") : runner.appName);
    if (!cmd.valid()) {
        qCInfo(logging::lcLaunch)
            << "launch gog direct: not enough to build a command, asking Heroic instead";
        return false;
    }
    const bool ok =
        subprocess::startDetachedWithEnv(cmd.program, cmd.args, cmd.env, cmd.workingDir);
    qCInfo(logging::lcLaunch).nospace()
        << "launch gog direct: " << cmd.program << " " << cmd.args.join(QLatin1Char(' '))
        << " -> " << ok;
    return ok;
}

// Find this game's script-extender loader (OBSE/SKSE/...) in `installDir`, if
// installed - preferred over the raw game exe for a direct launch so
// script-extender mods load.  Empty if none is present.
static QString findScriptExtenderLoader(const GameAdapter *adapter,
                                        const QString     &installDir)
{
    if (!adapter || installDir.isEmpty()) return {};
    for (const QString &name : adapter->scriptExtenderLoaders()) {
        const QString p = QDir(installDir).filePath(name);
        if (QFileInfo::exists(p)) return p;
    }
    return {};
}

// Hand a steam:// URL to the desktop, and say so when that fails.
//
// Both callers used to fire xdg-open, fall back to `steam`, and then return
// regardless of whether either actually started. When both fail the handler
// does nothing at all - no window, no message, no log line - which is
// indistinguishable from a dead button, and leaves nothing to diagnose it
// with afterwards. Every branch of the launch flow now writes to lcLaunch so
// a "it doesn't work" report has something to read.
static bool dispatchSteamUrl(QWidget *parent, const QString &url)
{
    if (subprocess::startDetached("xdg-open", {url})) {
        qCInfo(logging::lcLaunch) << "launch: xdg-open" << url;
        return true;
    }
    qCWarning(logging::lcLaunch)
        << "launch: xdg-open failed for" << url << "- falling back to the steam binary";
    if (subprocess::startDetached("steam", {url})) {
        qCInfo(logging::lcLaunch) << "launch: steam" << url;
        return true;
    }
    qCWarning(logging::lcLaunch) << "launch: no handler could open" << url;
    ui::warn(parent, T("launch_error_title"), T("launch_error_body").arg(url));
    return false;
}

// Run a Windows .exe inside the game's own Proton prefix.
//
// Steam gives no way to say "launch this app, but run that exe" - the URL
// handlers only take an app id, and the app's configured launch option is what
// runs. For a script extender that is exactly the wrong thing: skse64_loader
// has to be the process that starts, because it launches the game itself with
// its hooks in place.
//
// Everything needed is recorded by Steam in compatdata/<appid>/config_info,
// written when the prefix was created:
//   line 1  Proton version
//   line 2  a path inside that Proton build (…/files/share/fonts/)
//   line 4  the Steam client install path
// From line 2 the Proton root is whatever precedes "/files/", and <root>/proton
// is the runner. Returns NoCommand if any of that fails to resolve, so the
// caller can fall back to the ordinary Steam launch rather than leaving the
// user with a button that does nothing.
//
// `gameRunner` is for a program that has to reach a game already running (a
// script hook's injector): the runner that game was started under, read off
// its command line (launch_watch::protonRunnerOf). Two Proton builds cannot
// share one wineserver, and config_info names the build that last set the
// prefix up - normally the same one, but not after a switch of Proton version
// that has not run the game yet.
static ProtonLaunch launchViaProton(QWidget *parent, const QString &gameId,
                                    const QString &appId, const QString &exePath,
                                    const QString &gameRunner)
{
    if (appId.isEmpty() || exePath.isEmpty()) return ProtonLaunch::NoCommand;

    // The prefix, the runner config_info records and the Steam client path:
    // proton_tools.h, shared with the Proton tool runs. Only the two paths are
    // needed here; whether the recorded runner still exists is checked below,
    // after the running game's runner has had its say.
    const proton_tools::Prefix pfx = proton_tools::resolvePrefix(appId, exePath);
    if (pfx.compatdata.isEmpty() || pfx.runner.isEmpty()) return ProtonLaunch::NoCommand;
    const QString compatdata  = pfx.compatdata;
    QString       runner      = pfx.runner;
    const QString steamClient = pfx.steamClient;
    if (!gameRunner.isEmpty()) {
        // Canonical on both sides: ~/.steam/steam and ~/.local/share/Steam
        // are one folder by two names.
        const QString its = QFileInfo(gameRunner).canonicalFilePath();
        if (its.isEmpty())
            qCWarning(logging::lcLaunch).noquote()
                << "proton: the game runs under" << gameRunner
                << "which is not on this side of its container - using" << runner;
        else if (its != QFileInfo(runner).canonicalFilePath()) {
            qCWarning(logging::lcLaunch).noquote()
                << "proton: the prefix records" << runner << "but the game runs under"
                << gameRunner << "- using the game's";
            runner = gameRunner;
        }
    }
    if (!QFileInfo::exists(runner)) {
        qCWarning(logging::lcLaunch) << "proton: no runner at" << runner;
        return ProtonLaunch::NoCommand;
    }

    // STEAM_COMPAT_* first so a deliberate override of either still wins.
    QList<QPair<QString, QString>> env = {
        {QStringLiteral("STEAM_COMPAT_DATA_PATH"), compatdata},
        {QStringLiteral("STEAM_COMPAT_CLIENT_INSTALL_PATH"), steamClient}};
    env += launch_env::compose(launch_env::forGame(gameId));

    qCInfo(logging::lcLaunch).nospace()
        << "proton: " << runner << " run " << exePath << " (prefix " << compatdata << ")";
    // Log the composed pairs: "upscaling did nothing" arrives with a launch log
    // otherwise identical to a working one, and this is the difference.
    for (const auto &kv : env)
        qCInfo(logging::lcLaunch).nospace() << "proton: env " << kv.first << "=" << kv.second;

    const bool ok = subprocess::startDetachedWithEnv(
        runner, {QStringLiteral("run"), exePath}, env,
        // Working dir beside the exe: the extender resolves the game binary
        // and its own DLLs relative to where it starts.
        QFileInfo(exePath).path());
    if (!ok) {
        qCWarning(logging::lcLaunch) << "proton: runner failed to start";
        ui::warn(parent, T("launch_error_title"), T("launch_error_body").arg(exePath));
    }
    return ok ? ProtonLaunch::Started : ProtonLaunch::StartFailed;
}

void DeployFlow::launchWhenSteamReady(const QString &gameId, const QString &appId,
                                      const QString &loader, const QString &gameExe)
{
    QWidget *parent = m_shell.dialogParent();
    // Falls back to the plain Steam launch when no Proton command can be built
    // - never worse than before, as onLaunchGame always did. The watch starts
    // once something has actually been launched, not before: a wait for Steam
    // can take a minute and would eat the window the game has to appear in.
    //
    // gameId is captured rather than re-read from the shell inside: that wait
    // for Steam can sit behind a dialog for a minute, and a game switch during
    // it would otherwise launch this game with the other one's settings.
    const auto run = [this, parent, gameId, appId, loader, gameExe] {
        if (launchViaProton(parent, gameId, appId, loader) == ProtonLaunch::Started) {
            watchLaunch(gameExe);
            return;
        }
        qCWarning(logging::lcLaunch)
            << "launch game: found" << loader
            << "but could not build a Proton command - falling back to Steam";
        if (dispatchSteamUrl(parent, "steam://rungameid/" + appId))
            watchLaunch(gameExe);
        else
            emit launchFinished(); // nothing started, so release the button
    };

    const steam_client::State now = steam_client::state();
    if (steam_client::next(now, 0) == steam_client::Next::Go) {
        run();
        return;
    }
    if (m_steamWait) { // already waiting: one Steam, one game
        m_steamWait->raise();
        m_steamWait->activateWindow();
        return;
    }
    if (!now.running) {
        qCInfo(logging::lcLaunch)
            << "launch game: Steam is not running - starting it first";
        if (!subprocess::startDetached(QStringLiteral("steam"),
                                       {QStringLiteral("-silent")}) &&
            !subprocess::startDetached(QStringLiteral("xdg-open"),
                                       {QStringLiteral("steam://open/main")})) {
            qCWarning(logging::lcLaunch) << "launch game: could not start Steam";
            ui::warn(parent, T("launch_error_title"), T("launch_steam_cannot_start"));
            return;
        }
    } else {
        qCInfo(logging::lcLaunch)
            << "launch game: Steam is up but not signed in - waiting";
    }

    // Non-modal, with the window usable behind it; polled, never blocking.
    auto *dlg = new QDialog(parent);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowTitle(T("launch_steam_wait_title"));
    auto *lay = new QVBoxLayout(dlg);
    auto *label =
        new QLabel(T("launch_steam_wait_body").arg(m_shell.currentGameName()), dlg);
    label->setWordWrap(true);
    lay->addWidget(label);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dlg);
    lay->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::reject);
    m_steamWait = dlg;

    auto *timer = new QTimer(dlg);
    timer->setInterval(500);
    auto waited = std::make_shared<QElapsedTimer>();
    waited->start();
    connect(dlg, &QDialog::rejected, timer, &QTimer::stop);
    connect(timer, &QTimer::timeout, dlg, [this, dlg, timer, run, waited, parent] {
        switch (steam_client::next(steam_client::state(), waited->elapsed())) {
        case steam_client::Next::Wait:
            return;
        case steam_client::Next::Go: {
            timer->stop();
            qCInfo(logging::lcLaunch)
                << "launch game: Steam ready after" << waited->elapsed() << "ms";
            const auto go = run; // the lambda owning `run` goes with the dialog
            dlg->accept();
            go();
            return;
        }
        case steam_client::Next::GiveUp:
            timer->stop();
            qCWarning(logging::lcLaunch) << "launch game: Steam not ready after"
                                         << waited->elapsed() << "ms - not launching";
            dlg->reject();
            ui::warn(parent, T("launch_error_title"), T("launch_steam_timeout"));
            emit launchFinished(); // launchGameNow handed the outcome over
            return;
        }
    });
    dlg->show();
    timer->start();
}

void DeployFlow::onLaunchSteamLauncher()
{
    const QString id = m_shell.currentGameId();

    // Stand the button down from the click: REDprelauncher takes a while to
    // show under Proton, and every click in that gap started another one.
    emit launcherStarted();

    // The same re-sync Start does. A launcher is a way into the game - the
    // Bethesda one has a Play button, Funcom's starts it outright - so
    // leaving this out meant Launcher played the set deployed last time
    // while Start played the current one, with nothing saying why they
    // differed.
    maybeDeployBeforeLaunch(
        id, [this, id] { launchLauncherNow(id); }, [this] { emit launcherFinished(); });
}

void DeployFlow::launchLauncherNow(const QString &id)
{
    const QString appId = GameProfileRegistry::steamAppId(id);
    qCInfo(logging::lcLaunch).nospace()
        << "launch launcher: game=" << id << " appId=" << appId;

    // Every path out of here that does not arm a watch on the launcher
    // releases the button again - the guard launchGameNow uses, so no return
    // forgets.
    bool       handedOff = false;
    const auto release   = qScopeGuard([this, &handedOff] {
        if (!handedOff) emit launcherFinished();
    });
    const auto watch     = [this, &handedOff](const QString &exe) {
        handedOff = true;
        watchLauncher(QFileInfo(exe).fileName());
    };

    // -- 1. GOG / Heroic - always wins when the game is present there ---
    //
    // The launcher's own exe, run the way Start runs the game's: in Heroic's
    // prefix with Heroic's runner. Asking Heroic is the fallback, not the
    // route - the heroic:// URL is handed to the desktop and nothing reports
    // whether Heroic did anything with it, which is how this button did
    // nothing without a word in the log.
    const QString gogExe = GameProfileRegistry::findGogGameExe(id, /*wantLauncher=*/true);
    if (!gogExe.isEmpty() && QFile::exists(gogExe)) {
        if (launchGogExeDirectly(gogExe) || launchViaGog(gogExe))
            watch(gogExe);
        else
            ui::warn(m_shell.dialogParent(), T("launch_error_title"),
                     T("launch_error_body").arg(gogExe));
        return;
    }

    // -- 2. Steam URL when we know the game is on Steam ---
    // Always prefer routing through `steam://launch/<appId>` over directly
    // exec'ing the launcher .exe.  Linux can't run a Windows binary
    // standalone (the user reported a Wine error doing exactly this with
    // FalloutNVLauncher.exe); Steam invokes Proton/Wine with the right
    // environment + prefix and then runs the game's configured default
    // launch option, which is the launcher for Bethesda titles.
    // findSteamLauncherExe / findSteamGameExe are still consulted as a
    // "is the game actually installed?" probe so we don't pop a Steam URL
    // for a game the user hasn't bought yet.
    const QString launcherPath = GameProfileRegistry::findSteamLauncherExe(id);
    const QString steamExe     = GameProfileRegistry::findSteamGameExe(id);
    const bool    launcherHere = !launcherPath.isEmpty() && QFile::exists(launcherPath);
    const bool    steamPresent =
        launcherHere || (!steamExe.isEmpty() && QFile::exists(steamExe));
    if (!appId.isEmpty() && steamPresent) {
        // Steam runs the game's default launch option, which for the Bethesda
        // titles is the launcher: watch for that one, or for the game itself
        // when no launcher exe is known.
        if (dispatchSteamUrl(m_shell.dialogParent(), "steam://launch/" + appId))
            watch(launcherHere ? launcherPath : steamExe);
        return;
    }

    // -- 3. Steam URL last resort - we have an AppID but couldn't confirm
    //       a local install; the URL will surface a "buy/install" prompt
    //       which is friendlier than silently failing. A store page, not a
    //       launch: nothing to hold the button for.
    if (!appId.isEmpty()) {
        qCInfo(logging::lcLaunch) << "launch launcher: no local install confirmed,"
                                  << "opening the Steam page for" << appId;
        dispatchSteamUrl(m_shell.dialogParent(), "steam://launch/" + appId);
        return;
    }

    // -- 4. Ask user ---
    qCInfo(logging::lcLaunch) << "launch launcher: nothing resolved for" << id
                              << "- asking the user for a path";
    QString path = QFileDialog::getOpenFileName(
        m_shell.dialogParent(), T("launch_locate_game").arg(m_shell.currentGameName()),
        QDir::homePath());
    if (path.isEmpty()) return;
    Settings::setLauncherExePath(id, path);
    if (subprocess::startDetached(path, {}))
        watch(path);
    else
        ui::warn(m_shell.dialogParent(), T("launch_error_title"),
                 T("launch_error_body").arg(path));
}

// Resolve the two paths an OpenGothic launch needs, asking only for what is
// missing, and remember both: the engine binary (it ships no assets and is not
// in the game folder) and the Gothic II root it has to be pointed at with -g.
//
// Kept together because neither is useful alone, and because both are stored
// under keys that already exist: the engine is this profile's "game exe" (it
// IS what gets run) and the root is its data dir (it IS what mods deploy into).
bool opengothicResolvePaths(QWidget *parent, const QString &id, QString &engine,
                            QString &root)
{
    root = Settings::dataDir(id);
    if (!opengothic::isGameRoot(root)) {
        // The storefront locators point at system/Gothic2.exe; the root is the
        // folder above it, and it is validated the way the engine validates it.
        QString exe = GameProfileRegistry::findGogGameExe(id, /*wantLauncher=*/false);
        if (exe.isEmpty()) exe = GameProfileRegistry::findSteamGameExe(id);
        if (exe.isEmpty()) exe = GameProfileRegistry::findLutrisGameExe(id);
        root = opengothic::gameRootFor(exe);
    }
    // Still nothing: sweep everywhere the stores say a game is installed and
    // ask the engine's own validator which of them is Gothic II.
    //
    // No names involved, so nothing here can be a false positive: a folder
    // either holds Data/, _work/Data/ and the compiled scripts, or it is not a
    // Gothic II install. This is the last thing tried before giving up and
    // asking, because a store install found this way is still better evidence
    // than a folder the user picks while half asleep.
    if (!opengothic::isGameRoot(root)) {
        QStringList found;
        for (const QString &p : store_scan::allInstallPaths()) {
            const QString r = opengothic::gameRootFor(p);
            if (!r.isEmpty() && !found.contains(r)) found << r;
        }
        if (found.size() == 1) {
            root = found.first();
        } else if (found.size() > 1) {
            bool          ok     = false;
            const QString picked = QInputDialog::getItem(
                parent, T("gothic_title"), T("gothic_pick_install"), found, 0,
                /*editable=*/false, &ok);
            if (ok && !picked.isEmpty()) root = picked;
        }
    }
    bool asked = false;
    while (!opengothic::isGameRoot(root)) {
        if (!asked) ui::info(parent, T("gothic_title"), T("gothic_locate_game"));
        asked                = true;
        const QString picked = QFileDialog::getExistingDirectory(
            parent, T("gothic_locate_game_dialog"), QDir::homePath());
        if (picked.isEmpty()) return false;
        if (opengothic::isGameRoot(picked)) {
            root = picked;
            break;
        }

        // The engine, offered as the game. This is the mistake to expect: it is
        // the folder they just downloaded, and the profile is named after it.
        // Keep it - it is the other half of what has to be found anyway - and
        // ask again for the half that is still missing.
        const QString enginePicked = opengothic::findEngine({picked});
        if (!enginePicked.isEmpty()) {
            Settings::setGameExePath(id, enginePicked);
            if (!ui::confirm(parent, T("gothic_title"),
                             T("gothic_that_is_the_engine")
                                 .arg(QDir::toNativeSeparators(enginePicked))))
                return false;
            continue;
        }

        // Look around where they were looking: the game is usually a folder or
        // two away from whatever was picked.
        QStringList near = opengothic::findGameRoots(picked);
        if (near.isEmpty())
            near = opengothic::findGameRoots(QFileInfo(picked).absolutePath());
        if (!near.isEmpty() &&
            ui::confirm(
                parent, T("gothic_title"),
                T("gothic_found_nearby").arg(QDir::toNativeSeparators(near.first())))) {
            root = near.first();
            break;
        }

        // Wrong folder for no reason we can name (people pick system/ or Data/),
        // so say what was looked for.
        if (!ui::confirm(
                parent, T("gothic_title"),
                T("gothic_not_a_game_root").arg(QDir::toNativeSeparators(picked))))
            return false;
    }
    Settings::setDataDir(id, root);

    // The engine second, because knowing where the game is makes finding it
    // likely enough to be worth trying before asking.
    engine = Settings::gameExePath(id);
    if (engine.isEmpty() || !QFileInfo(engine).isExecutable()) {
        engine = opengothic::findEngine(opengothic::engineSearchHints(root));
        if (engine.isEmpty()) {
            ui::info(parent, T("gothic_title"), T("gothic_locate_engine"));
            engine = QFileDialog::getOpenFileName(
                parent, T("gothic_locate_engine_dialog"), QDir::homePath());
            if (engine.isEmpty()) return false;
        }
        Settings::setGameExePath(id, engine);
    }
    return true;
}

QString DeployFlow::scriptHookLauncherPath() const
{
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->scriptHookLauncher().isEmpty()) return {};
    // The folder as the last deploy left it in Settings, not the full
    // resolution: that can scan the stores and saves what it finds.
    const QString dataDir = Settings::dataDir(id);
    if (dataDir.isEmpty()) return {};
    return game_runtime::fileInRoot(bethesdaGameRoot(adapter, dataDir),
                                    adapter->scriptHookLauncher());
}

// Mafia III's original ScriptHook is not loaded by the game: its launcher
// hooks a game that is already running, and its author says to run it once a
// save has loaded, which nothing outside the game can see. So it is a button
// the user presses, and all this does is check the game is up and run the
// launcher where it can reach the game: in the game's own Proton prefix,
// under the Proton build the game itself is running under.
void DeployFlow::onStartScriptHook()
{
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter || adapter->scriptHookLauncher().isEmpty()) return;
    const QString title = T("script_hook_title");
    const QString game  = m_shell.currentGameName();

    // The button only shows while it is there; something took it out since.
    const QString launcher = scriptHookLauncherPath();
    if (launcher.isEmpty()) {
        m_shell.reportResult(
            title, T("script_hook_missing").arg(adapter->scriptHookLauncher()), true);
        return;
    }
    // The Steam copy only. ScriptHook's author supports no other, and the
    // prefix launchViaProton finds is Steam's: for a GOG copy it would run the
    // launcher in a prefix where the game is not.
    const QString real = QFileInfo(launcher).canonicalFilePath();
    if (!real.contains(QLatin1String("/steamapps/"))) {
        qCInfo(logging::lcLaunch).noquote()
            << "script hook:" << real << "is not in a Steam library";
        m_shell.reportResult(title, T("script_hook_steam_only").arg(game), false);
        return;
    }
    const QString     exeName = QFileInfo(adapter->steamLayout().exe).fileName();
    const QStringList procs   = launch_watch::runningCommandLines();
    if (!launch_watch::processRunning(procs, exeName)) {
        qCInfo(logging::lcLaunch).noquote()
            << "script hook:" << exeName << "is not running";
        m_shell.reportResult(title, T("script_hook_not_running").arg(game), false);
        return;
    }
    const QString runner = launch_watch::protonRunnerOf(procs, exeName);
    qCInfo(logging::lcLaunch).noquote()
        << "script hook:" << real << "into the running" << exeName << "- its runner"
        << (runner.isEmpty() ? QStringLiteral("not seen") : runner);
    // FSR is read once per process, so it cannot change anything for an
    // injector going into an already-running game. The generic extras can
    // though, and PROTON_LOG or WINEDEBUG is exactly what someone debugging a
    // script hook wants, so pass the whole environment rather than a subset.
    switch (launchViaProton(m_shell.dialogParent(), id, GameProfileRegistry::steamAppId(id),
                            real, runner)) {
    case ProtonLaunch::Started:
        m_shell.showStatus(T("script_hook_started").arg(game), 10000);
        break;
    case ProtonLaunch::NoCommand:
        m_shell.reportResult(title, T("script_hook_no_prefix").arg(game), true);
        break;
    case ProtonLaunch::StartFailed:
        break; // launchViaProton has said so
    }
}

void DeployFlow::onLaunchSettings()
{
    QWidget *parent = m_shell.dialogParent();
    if (!parent || !m_shell.hasProfile()) return;
    const QString gameId = m_shell.currentGameId();

    QDialog dlg(parent);
    dlg.setWindowTitle(T(Tk::launch_settings_title).arg(m_shell.currentGameName()));
    dlg.setMinimumWidth(620);
    auto *v     = new QVBoxLayout(&dlg);
    auto *intro = new QLabel(T(Tk::launch_settings_intro), &dlg);
    intro->setWordWrap(true);
    v->addWidget(intro);

    // -- Upscaling ---
    auto *fsrBox  = new QGroupBox(T(Tk::launch_settings_fsr_group), &dlg);
    auto *fsrCol  = new QVBoxLayout(fsrBox);
    auto *enable  = new QCheckBox(T(Tk::launch_settings_fsr_enable), fsrBox);
    enable->setChecked(Settings::fsrEnabled(gameId).value_or(false));
    enable->setToolTip(T(Tk::launch_settings_fsr_enable_tip));
    auto *enableTip = new QLabel(T(Tk::launch_settings_fsr_enable_tip), fsrBox);
    enableTip->setWordWrap(true);
    enableTip->setEnabled(false); // reads as the fine print it is
    fsrCol->addWidget(enable);
    fsrCol->addWidget(enableTip);

    // A preset ratio and an explicit render size answer the same question, and
    // Proton's precedence between them is undocumented, so the UI makes them
    // exclusive rather than letting both reach it.
    auto *inner      = new QWidget(fsrBox);
    auto *form       = new QFormLayout(inner);
    auto *usePreset  = new QRadioButton(T(Tk::launch_settings_fsr_source_preset), inner);
    auto *useCustom  = new QRadioButton(T(Tk::launch_settings_fsr_source_custom), inner);
    auto *mode       = new QComboBox(inner);
    mode->addItem(T(Tk::launch_settings_fsr_mode_default), QString());
    mode->addItem(T(Tk::launch_settings_fsr_mode_ultra), QStringLiteral("ultra"));
    mode->addItem(T(Tk::launch_settings_fsr_mode_quality), QStringLiteral("quality"));
    mode->addItem(T(Tk::launch_settings_fsr_mode_balanced), QStringLiteral("balanced"));
    mode->addItem(T(Tk::launch_settings_fsr_mode_performance), QStringLiteral("performance"));
    const int modeAt = mode->findData(Settings::fsrMode(gameId));
    mode->setCurrentIndex(modeAt >= 0 ? modeAt : 0);

    auto *custom = new QLineEdit(Settings::fsrCustomMode(gameId), inner);
    custom->setPlaceholderText(QStringLiteral("2560x1440"));
    // Belt and braces: the validator stops a bad string being typed, and
    // launch_env::isValidCustomMode still guards compose() because the config
    // file can be edited by hand.
    custom->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("[1-9][0-9]{0,4}x[1-9][0-9]{0,4}")), &dlg));

    auto *renders = new QLabel(&dlg);
    renders->setWordWrap(true);
    renders->setEnabled(false);

    // A preset ratio can land on a size the panel simply does not have - Ultra
    // Quality wants 2954x1662 on a 4K screen - and the game then falls back to
    // native, where FSR has nothing below the display resolution to work on and
    // silently does nothing. Warn instead of letting that look like a bug.
    auto *unsupported = new QLabel(&dlg);
    unsupported->setWordWrap(true);
    unsupported->setStyleSheet(QStringLiteral("color: palette(link-visited);"));
    unsupported->hide();

    auto *strength = new QSpinBox(inner);
    strength->setRange(-1, 5);
    // -1 is the "unset" spelling. 0 has to stay reachable: it is the sharpest
    // real value, not an absence.
    strength->setSpecialValueText(T(Tk::launch_settings_fsr_strength_default));
    strength->setValue(Settings::fsrStrength(gameId));
    strength->setToolTip(T(Tk::launch_settings_fsr_strength_tip));

    form->addRow(usePreset, mode);
    form->addRow(useCustom, custom);
    form->addRow(QString(), renders);
    form->addRow(QString(), unsupported);
    form->addRow(T(Tk::launch_settings_fsr_strength), strength);
    fsrCol->addWidget(inner);
    v->addWidget(fsrBox);

    useCustom->setChecked(launch_env::isValidCustomMode(Settings::fsrCustomMode(gameId)));
    usePreset->setChecked(!useCustom->isChecked());

    // The ratio only means something against an output size, so show what the
    // chosen preset actually renders at on this display.
    // REAL pixels, not QScreen::size(): that is logical, so on this 4K panel at
    // scale 2 it reads 1920x1080, and dividing it again by the preset ratio gave
    // 1280x720 where 2560x1440 was meant - a render resolution LOWER than the
    // 1080p it replaced, which just looks blurry.
    QSize output;
    if (QScreen *s = parent->screen()) {
        const qreal dpr = s->devicePixelRatio();
        output = QSize(qRound(s->size().width() * dpr), qRound(s->size().height() * dpr));
    }
    const auto renderSize = [=]() -> QSize {
        if (useCustom->isChecked()) {
            const QStringList wh = custom->text().split(QLatin1Char('x'));
            if (wh.size() == 2) return QSize(wh.at(0).toInt(), wh.at(1).toInt());
            return {};
        }
        return launch_env::renderSizeFor(mode->currentData().toString(), output);
    };
    // Empty means unknown, not "nothing supported", so an unobtainable list
    // simply disables the check rather than warning about everything.
    const QList<QSize> modes = launch_env::displayModes();

    const auto refresh = [=] {
        mode->setEnabled(usePreset->isChecked());
        custom->setEnabled(useCustom->isChecked());
        const QSize render = renderSize();
        if (render.isValid() && output.isValid())
            renders->setText(T(Tk::launch_settings_fsr_renders_at)
                                 .arg(render.width())
                                 .arg(render.height())
                                 .arg(output.width())
                                 .arg(output.height()));
        else if (render.isValid())
            renders->setText(T(Tk::launch_settings_fsr_renders_unknown));
        else
            renders->clear();

        const QSize fallback = launch_env::largestModeBelow(modes, output);
        const bool  bad      = render.isValid() && !modes.isEmpty() && !modes.contains(render)
                      && fallback.isValid();
        unsupported->setVisible(bad);
        if (bad)
            unsupported->setText(T(Tk::launch_settings_fsr_mode_unsupported)
                                     .arg(render.width())
                                     .arg(render.height())
                                     .arg(output.width())
                                     .arg(output.height())
                                     .arg(fallback.width())
                                     .arg(fallback.height()));
    };
    connect(usePreset, &QRadioButton::toggled, &dlg, refresh);
    connect(mode, &QComboBox::currentIndexChanged, &dlg, refresh);
    connect(custom, &QLineEdit::textChanged, &dlg, refresh);
    connect(enable, &QCheckBox::toggled, inner, &QWidget::setEnabled);
    inner->setEnabled(enable->isChecked());
    refresh();

    // The render resolution is the game's own setting, not an environment
    // variable, so a preset only half-works unless the ini agrees. Same
    // discovery chain as the INI tuner, and never prompting: this dialog is not
    // the place to send someone hunting for a folder, so if the file cannot be
    // named the resolution is simply left to the user.
    const GameAdapter *adapter   = GameAdapterRegistry::find(gameId);
    const QString      prefsName = adapter ? adapter->prefsIniName() : QString();
    QString            prefsPath;
    if (!prefsName.isEmpty()) {
        const auto hasIni = [&prefsName](const QString &dir) {
            return !dir.isEmpty() && QFileInfo::exists(QDir(dir).filePath(prefsName));
        };
        QString iniDir = Settings::iniDir(gameId);
        if (!hasIni(iniDir)) {
            const QString dataDir =
                bethesdaResolveDataDir(parent, gameId, adapter, /*allowPrompt=*/false);
            if (!dataDir.isEmpty()) {
                const QString resolved = resolveBethesdaIniDir(gameId, adapter, dataDir);
                if (hasIni(resolved)) iniDir = resolved;
            }
        }
        if (!hasIni(iniDir) && !adapter->myGamesName().isEmpty()) {
            const QString plain =
                QDir::homePath() + "/Documents/My Games/" + adapter->myGamesName();
            if (hasIni(plain)) iniDir = plain;
        }
        if (hasIni(iniDir)) prefsPath = QDir(iniDir).filePath(prefsName);
    }
    if (!prefsPath.isEmpty()) {
        auto *iniNote = new QLabel(T(Tk::launch_settings_ini_note).arg(prefsName), fsrBox);
        iniNote->setWordWrap(true);
        iniNote->setEnabled(false);
        fsrCol->addWidget(iniNote);
    }

    // -- Extra environment variables ---
    auto *envBox   = new QGroupBox(T(Tk::launch_settings_env_group), &dlg);
    auto *envCol   = new QVBoxLayout(envBox);
    auto *envIntro = new QLabel(T(Tk::launch_settings_env_intro), envBox);
    envIntro->setWordWrap(true);
    envCol->addWidget(envIntro);
    auto *table = new QTableWidget(0, 2, envBox);
    table->setHorizontalHeaderLabels(
        {T(Tk::launch_settings_env_name), T(Tk::launch_settings_env_value)});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->setVisible(false);
    const auto addRow = [table](const QString &name, const QString &value) {
        const int r = table->rowCount();
        table->insertRow(r);
        table->setItem(r, 0, new QTableWidgetItem(name));
        table->setItem(r, 1, new QTableWidgetItem(value));
    };
    for (const QString &entry : Settings::extraLaunchEnv(gameId)) {
        const int eq = entry.indexOf(QLatin1Char('='));
        if (eq <= 0) continue;
        addRow(entry.left(eq), entry.mid(eq + 1));
    }
    envCol->addWidget(table);
    auto *envBtns = new QHBoxLayout;
    auto *add     = new QPushButton(T(Tk::launch_settings_env_add), envBox);
    auto *remove  = new QPushButton(T(Tk::launch_settings_env_remove), envBox);
    envBtns->addStretch(1);
    envBtns->addWidget(add);
    envBtns->addWidget(remove);
    envCol->addLayout(envBtns);
    v->addWidget(envBox);
    connect(add, &QPushButton::clicked, &dlg, [addRow] { addRow(QString(), QString()); });
    connect(remove, &QPushButton::clicked, &dlg, [table] {
        const int r = table->currentRow();
        if (r >= 0) table->removeRow(r);
    });

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    v->addWidget(btns);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;

    // Accepting is what makes the setting explicit: from here on this game's
    // answer is stored, including an explicit "off".
    Settings::setFsrEnabled(gameId, enable->isChecked());
    Settings::setFsrMode(gameId, usePreset->isChecked() ? mode->currentData().toString()
                                                        : QString());
    Settings::setFsrCustomMode(gameId,
                               useCustom->isChecked() ? custom->text().trimmed() : QString());
    Settings::setFsrStrength(gameId, strength->value());

    QStringList entries;
    for (int r = 0; r < table->rowCount(); ++r) {
        const QString name = table->item(r, 0) ? table->item(r, 0)->text().trimmed() : QString();
        if (name.isEmpty()) continue;
        const QString value = table->item(r, 1) ? table->item(r, 1)->text() : QString();
        entries << name + QLatin1Char('=') + value;
    }
    Settings::setExtraLaunchEnv(gameId, entries);

    const QSize render = renderSize();
    if (prefsPath.isEmpty() || !enable->isChecked() || !render.isValid()) return;

    IniDoc prefs;
    QString why;
    if (!prefs.load(prefsPath)) {
        why = T("skyini_read_error").arg(prefsPath);
    } else {
        // Keep a copy before the first write: this is a save-adjacent file the
        // user has probably tuned by hand.
        const QString backup = prefsPath + QStringLiteral(".nrv-bak");
        if (!QFile::exists(backup)) QFile::copy(prefsPath, backup);
        prefs.set(QStringLiteral("Display"), QStringLiteral("iSize W"),
                  QString::number(render.width()));
        prefs.set(QStringLiteral("Display"), QStringLiteral("iSize H"),
                  QString::number(render.height()));
        // Fullscreen is not a preference here: fshack only scales a real
        // fullscreen mode below the display resolution, and in borderless the
        // whole feature silently does nothing.
        prefs.set(QStringLiteral("Display"), QStringLiteral("bFull Screen"),
                  QStringLiteral("1"));
        prefs.set(QStringLiteral("Display"), QStringLiteral("bBorderless"),
                  QStringLiteral("0"));
        if (!prefs.save(prefsPath)) why = prefsPath;
    }
    if (!why.isEmpty()) {
        qCWarning(logging::lcLaunch) << "launch settings: could not update" << prefsPath;
        ui::warn(parent, T(Tk::launch_settings_ini_failed_title).arg(prefsName),
                 T(Tk::launch_settings_ini_failed_body).arg(prefsName, why));
        return;
    }
    qCInfo(logging::lcLaunch).nospace()
        << "launch settings: " << prefsPath << " set to " << render.width() << "x"
        << render.height() << " fullscreen";
}

void DeployFlow::onLaunchGame()
{
    const QString      id      = m_shell.currentGameId();
    const QString      appId   = GameProfileRegistry::steamAppId(id);
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    qCInfo(logging::lcLaunch).nospace()
        << "launch game: game=" << id << " appId=" << appId
        << " adapter=" << (adapter ? "yes" : "MISSING");

    // Stand the button down now, not after the launch: the re-sync below can
    // put a progress dialog up and the Steam path can wait behind another one,
    // and every click in between used to start the game again.
    emit launchStarted();

    // Deploy-on-launch: re-sync a previously-deployed Bethesda profile's Data/
    // to the current list before the game starts (best-effort; it only waits
    // when a Creation the game downloaded is being copied into the library,
    // behind a progress dialog). The launch itself follows in launchGameNow.
    maybeDeployBeforeLaunch(
        id, [this, id] { launchGameNow(id); }, [this] { emit launchFinished(); });
}

void DeployFlow::watchLaunch(const QString &gameExe)
{
    if (gameExe.isEmpty() || !m_shell.notify()) return; // no window to tell
    const QString      id      = m_shell.currentGameId();
    const GameAdapter *adapter = GameAdapterRegistry::find(id);
    if (!adapter) return;

    // Where the script extender and any crash logger write, inside the
    // prefix: the same "Documents/My Games/<game>" the ini tuner resolves.
    launch_watch::ExtenderLog logNames;
    for (const QString &loader : adapter->scriptExtenderLoaders()) {
        logNames = launch_watch::extenderLogFor(loader);
        if (!logNames.dirName.isEmpty()) break;
    }
    QString logDir, logPath;
    if (!logNames.dirName.isEmpty()) {
        const QString dataDir =
            bethesdaResolveDataDir(nullptr, id, adapter, /*allowPrompt=*/false);
        const QString iniDir =
            dataDir.isEmpty() ? QString() : resolveBethesdaIniDir(id, adapter, dataDir);
        if (!iniDir.isEmpty()) {
            logDir  = QDir(iniDir).filePath(logNames.dirName);
            logPath = QDir(logDir).filePath(logNames.fileName);
        }
    }

    struct Watch {
        QString                exe, gameName, logPath, logDir;
        qint64                 logSizeAtStart = -1;
        QStringList            crashBefore;
        QElapsedTimer          clock;
        launch_watch::Sighting sight;
    };
    auto w      = std::make_shared<Watch>();
    w->exe      = gameExe;
    w->gameName = m_shell.currentGameName();
    w->logPath  = logPath;
    w->logDir   = logDir;
    if (!logPath.isEmpty() && QFileInfo::exists(logPath))
        w->logSizeAtStart = QFileInfo(logPath).size();
    if (!logDir.isEmpty())
        w->crashBefore = QDir(logDir).entryList(
            QStringList{QStringLiteral("crash-*.log")}, QDir::Files);
    w->clock.start();

    if (m_launchWatchTimer)
        m_launchWatchTimer->stop();
    else {
        m_launchWatchTimer = new QTimer(this);
        m_launchWatchTimer->setInterval(3000);
    }
    // A cold Proton start compiles shaders before the game's window exists, so
    // "it never appeared" is only said after a generous wait.
    constexpr qint64 kGiveUpMs = 150000;

    disconnect(m_launchWatchTimer, &QTimer::timeout, nullptr, nullptr);
    connect(m_launchWatchTimer, &QTimer::timeout, this, [this, w] {
        const bool alive =
            launch_watch::processRunning(launch_watch::runningCommandLines(), w->exe);
        const qint64 now = w->clock.elapsed();
        // Done when the game has come and gone, or when it never came.
        if (!launch_watch::concluded(w->sight, alive, now, kGiveUpMs)) return;
        m_launchWatchTimer->stop();
        // The app's knowledge of this launch ends here, whatever the verdict,
        // so the button comes back. Not the same as the game closing: the poll
        // only ever concludes "it ran", "it never came" or "it died early".
        emit launchFinished();

        launch_watch::Observation o;
        o.gameName      = w->gameName;
        o.everSeen      = w->sight.seen;
        o.stillAlive    = alive;
        o.secondsWaited = int(now / 1000);
        if (w->sight.seen)
            o.secondsAlive = int((w->sight.lastSeenMs - w->sight.firstSeenMs) / 1000);

        if (!w->logPath.isEmpty() && QFileInfo::exists(w->logPath)) {
            o.extenderLogFound = true;
            o.extenderLogGrew  = QFileInfo(w->logPath).size() > w->logSizeAtStart;
            QFile f(w->logPath);
            if (f.open(QIODevice::ReadOnly))
                o.extenderTail =
                    launch_watch::tailLines(QString::fromUtf8(f.readAll()), 8);
        }
        if (!w->logDir.isEmpty()) {
            for (const QString &c : QDir(w->logDir).entryList(
                     QStringList{QStringLiteral("crash-*.log")}, QDir::Files))
                if (!w->crashBefore.contains(c))
                    o.newCrashLogs << QDir(w->logDir).filePath(c);
        }

        const launch_watch::Verdict v = launch_watch::judge(o);
        if (v == launch_watch::Verdict::Ran) return;

        qCInfo(logging::lcLaunch).noquote()
            << "launch watch:" << w->exe
            << (v == launch_watch::Verdict::NeverStarted ? "never appeared"
                                                         : "died early")
            << "- seen" << o.everSeen << "alive" << o.secondsAlive << "s";

        if (v == launch_watch::Verdict::NeverStarted) {
            // Soft on purpose: a very slow first start would otherwise be
            // called a failure. The banner goes away on its own.
            m_shell.notify()->show(T("launch_watch_never_started").arg(o.gameName),
                                   QStringLiteral("#8a4a12"));
            m_shell.showStatus(T("launch_watch_never_started").arg(o.gameName), 10000);
            return;
        }
        ui::info(m_shell.dialogParent(), T("launch_watch_title"),
                 T("launch_watch_died").arg(o.gameName).arg(o.secondsAlive),
                 launch_watch::details(o));
    });
    m_launchWatchTimer->start();
    // A game whose script hook is started by hand once a save has loaded:
    // said now, while the user is still looking here rather than at the game.
    if (!scriptHookLauncherPath().isEmpty())
        m_shell.notify()->show(T("script_hook_after_a_save").arg(w->gameName),
                               QStringLiteral("#1a6fa8"));
    emit launchMonitored();
}

// The Launcher button's watch. Lean on purpose: no extender log and no
// verdict dialog, since a launcher that comes and goes is the normal case -
// what matters is holding the button for exactly that long. Under Proton the
// runner's own command line names the exe ("proton run .../REDprelauncher.exe"),
// so the launcher reads as alive from the first poll, through its slow start,
// until its window is closed or it has started the game and quit.
void DeployFlow::watchLauncher(const QString &launcherExe)
{
    if (launcherExe.isEmpty()) return; // nothing to watch: the short hold applies
    struct Watch {
        QString                exe, gameName;
        QElapsedTimer          clock;
        launch_watch::Sighting sight;
    };
    auto w      = std::make_shared<Watch>();
    w->exe      = launcherExe;
    w->gameName = m_shell.currentGameName();
    w->clock.start();

    if (m_launcherWatchTimer)
        m_launcherWatchTimer->stop();
    else {
        m_launcherWatchTimer = new QTimer(this);
        m_launcherWatchTimer->setInterval(3000);
    }
    // The same patience as the game watch: a cold Proton start can take a
    // while before anything shows.
    constexpr qint64 kGiveUpMs = 150000;

    disconnect(m_launcherWatchTimer, &QTimer::timeout, nullptr, nullptr);
    connect(m_launcherWatchTimer, &QTimer::timeout, this, [this, w] {
        const bool alive =
            launch_watch::processRunning(launch_watch::runningCommandLines(), w->exe);
        const qint64 now = w->clock.elapsed();
        if (!launch_watch::concluded(w->sight, alive, now, kGiveUpMs)) return;
        m_launcherWatchTimer->stop();
        if (w->sight.seen) {
            qCInfo(logging::lcLaunch).nospace()
                << "launcher watch: " << w->exe << " seen after "
                << w->sight.firstSeenMs / 1000 << " s, "
                << (alive ? "still up after " : "gone after ")
                << w->sight.lastSeenMs / 1000 << " s";
        } else {
            qCWarning(logging::lcLaunch).nospace()
                << "launcher watch: " << w->exe << " never appeared in " << now / 1000
                << " s";
            m_shell.showStatus(T("launcher_watch_never_started").arg(w->gameName), 10000);
        }
        // The app's knowledge of this launcher ends here, so the button comes back.
        emit launcherFinished();
    });
    m_launcherWatchTimer->start();
    emit launcherMonitored();
}

void DeployFlow::launchGameNow(const QString &id)
{
    const QString      appId   = GameProfileRegistry::steamAppId(id);
    const GameAdapter *adapter = GameAdapterRegistry::find(id);

    // Every path out of here that does NOT start something has to release the
    // button, and there are several - a cancelled warning dialog, an
    // unresolved OpenGothic pair, a missing exe. One guard rather than an emit
    // per return: `handedOff` is set wherever something really was started, or
    // taken over by launchWhenSteamReady.
    bool       handedOff = false;
    const auto release   = qScopeGuard([this, &handedOff] {
        if (!handedOff) emit launchFinished();
    });

    // Look at what the re-sync put there. This button never asked before - the
    // launch warnings existed and only the two OpenMW launchers called them -
    // which is how a profile whose every script-extender plugin predates the
    // game got started with nothing said, and found out from the game.
    // Deliberately after the re-sync, so the check reads a Data/ in sync with
    // the list rather than the previous deployment.
    if (!confirmLaunchIfWarnings()) return;

    // -- 0. OpenGothic - not a storefront launch at all -----------------
    //
    // The thing being run is the engine, which lives wherever the user put it
    // and is handed the game folder with -g. Running Gothic2.exe instead would
    // start the 2002 Windows binary under Wine, which is not what this profile
    // manages and would ignore everything deployed.
    if (adapter && adapter->isOpenGothic()) {
        QString engine, root;
        if (!opengothicResolvePaths(m_shell.dialogParent(), id, engine, root)) return;
        // Only pass -game: when the ini is actually there. Passing a missing
        // one makes the engine log "no file in path" and fall back to vanilla,
        // which looks exactly like the mods not working.
        const QString iniName = opengothic::generatedIniName();
        const bool    haveIni =
            QFileInfo::exists(QDir(root).filePath(QStringLiteral("system/") + iniName));
        const QStringList args =
            opengothic::launchArgs(root, haveIni ? iniName : QString());
        qCInfo(logging::lcLaunch) << "launch game: opengothic" << engine << args;
        if (!subprocess::startDetached(engine, args))
            ui::warn(m_shell.dialogParent(), T("launch_error_title"),
                     T("launch_error_body").arg(engine));
        else
            handedOff = true;
        return;
    }

    // -- 0b. nv-rs - the engine again, not a storefront launch -----------
    //
    // play.sh --mod-manager plays the install this profile deployed into and
    // reads the Plugins.txt it wrote into the prefix. Steam would run the
    // 2010 Windows binary under Proton instead, which is the vanilla
    // profile's job, not this one's.
    if (adapter && adapter->isNvRs()) {
        if (launchNvRs(id)) handedOff = true;
        return;
    }

    // -- 1. GOG / Heroic - always wins when the game is present there ---
    //
    // The game itself, not the launcher beside it: the Launcher button runs
    // that, the same split the Steam branch below makes for a script
    // extender. Asking Heroic would run whatever Heroic is set to run, which
    // for Cyberpunk is REDprelauncher.
    const QString gogExe = GameProfileRegistry::findGogGameExe(id);
    if (!gogExe.isEmpty() && QFile::exists(gogExe)) {
        const bool ok = launchGogExeDirectly(gogExe) || launchViaGog(gogExe);
        if (!ok) {
            ui::warn(m_shell.dialogParent(), T("launch_error_title"),
                     T("launch_error_body").arg(gogExe));
            return;
        }
        handedOff = true;
        // Heroic never reports back, and neither does a detached Proton, so
        // the watchdog is the only thing that notices a game that never
        // appeared. It used not to be armed here at all.
        watchLaunch(QFileInfo(gogExe).fileName());
        return;
    }

    // -- 2. Steam - confirmed installed (exe found in Steam library) ---
    const QString steamExe = GameProfileRegistry::findSteamGameExe(id);
    qCInfo(logging::lcLaunch) << "launch game: steam exe ="
                              << (steamExe.isEmpty() ? QStringLiteral("(not found)")
                                                     : steamExe);
    if (!appId.isEmpty() && !steamExe.isEmpty() && QFile::exists(steamExe)) {
        // Script extender first, when one is actually sitting beside the exe.
        //
        // steam://rungameid runs the game's configured launch option, which for
        // the Bethesda titles is the LAUNCHER - so SKSE never loaded no matter
        // what was deployed. Running skse64_loader.exe instead is the whole
        // point of installing it, and it has to be this button: the Launcher
        // button stays on the launcher, which is what it is for.
        //
        // Falls straight through to the plain Steam launch if there is no
        // loader, or if the Proton command cannot be resolved - never worse
        // than before.
        const QString loader =
            findScriptExtenderLoader(adapter, QFileInfo(steamExe).path());
        const QString gameExe = QFileInfo(steamExe).fileName();
        if (!loader.isEmpty()) {
            // It may wait on Steam behind a dialog first, so it owns the
            // outcome from here, the watch included.
            handedOff = true;
            launchWhenSteamReady(id, appId, loader, gameExe);
            return;
        }
        // No loader: Steam forks the game itself, from a process that inherits
        // nothing from us, so the per-game launch environment cannot reach it.
        // Structural, not a bug - but say so, because the symptom is settings
        // that silently do nothing.
        if (!launch_env::compose(launch_env::forGame(id)).isEmpty())
            qCWarning(logging::lcLaunch)
                << "launch game:" << id
                << "has launch-environment settings, but with no script extender it is"
                << "started by Steam itself - they cannot be applied";
        if (dispatchSteamUrl(m_shell.dialogParent(), "steam://rungameid/" + appId)) {
            handedOff = true;
            watchLaunch(gameExe);
        }
        return;
    }

    // -- 3. Steam URL last resort (non-standard library path) ---
    if (!appId.isEmpty()) {
        qCInfo(logging::lcLaunch) << "launch game: exe not confirmed on disk,"
                                  << "asking Steam to run" << appId << "anyway";
        if (dispatchSteamUrl(m_shell.dialogParent(), "steam://rungameid/" + appId))
            handedOff = true; // no exe name to poll for, so nothing watches it
        return;
    }

    // -- 4. Ask user ---
    qCInfo(logging::lcLaunch) << "launch game: nothing resolved for" << id
                              << "- asking the user for an exe";
    QString exePath = QFileDialog::getOpenFileName(
        m_shell.dialogParent(), T("launch_locate_game").arg(m_shell.currentGameName()),
        QDir::homePath());
    if (exePath.isEmpty()) return;
    Settings::setGameExePath(id, exePath);
    // Prefer the script-extender loader (OBSE/SKSE) if it sits beside the exe:
    // launching it instead of the game exe is how those mods load for a direct
    // (non-Steam) launch.  On Steam the extender's own steam loader auto-loads
    // on the normal rungameid launch above, so paths 2/3 need no change.
    const QString seLoader = findScriptExtenderLoader(adapter, QFileInfo(exePath).path());
    const QString toRun    = seLoader.isEmpty() ? exePath : seLoader;
    if (!seLoader.isEmpty()) m_shell.showStatus(T("launch_with_script_extender"), 3000);
    if (!subprocess::startDetached(toRun, {}))
        ui::warn(m_shell.dialogParent(), T("launch_error_title"),
                 T("launch_error_body").arg(toRun));
    else
        handedOff = true;
}
