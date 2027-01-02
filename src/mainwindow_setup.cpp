// mainwindow_setup - toolbar/menu/central-widget construction, game + profile
// switching, and the read-only summary/diagnostic dialogs. The connect-dense
// part of MainWindow; split out so it compiles in parallel. The ModListWidget
// QListWidget subclass (used only when building the central widget) lives here.

#include "mainwindow.h"
#include "creations.h"
#include "deploy_flow.h"
#include "library_flow.h"
#include "lod_flow.h"
#include "modlist_summary.h"
#include "modrow.h"
#include "tool_presets.h"
#include "import_flow.h"
#include "mainwindow_internal.h"
#include "modlist_model.h"
#include "settings.h"
#include "theme.h"
#include "color_contrast.h"
#include "separatordialog.h"
#include "modlistdelegate.h"
#include "mod_row.h"
#include "modroles.h"
#include "translation_keys.h"
#include "translator.h"
#include "placeholder_state.h"
#include "fomodwizard.h"
#include "bainwizard.h"
#include "modlist_serializer.h"
#include "openmw_paths.h"
#include "modlist_summary_dialog.h"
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
#include "game_detect.h"
#include "game_visibility.h"
#include "menu_search.h"
#include "async_guarded.h"
#include "conflict_inspector.h"
#include "report_dialog.h"
#include "toolbar_customization.h"
#include "scan_coordinator.h"
#include "backup_manager.h"
#include "bulk_install_queue.h"
#include "review_updates_dialog.h"
#include "launch_ui.h"
#include "launch_warnings.h"
#include "modlist_sort.h"
#include "send_to_dialog.h"
#include "logging.h"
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
#include "mod_cleanup.h"
#include "log_triage_dialog.h"
#include "plugin_collisions.h"
#include "asset_collisions.h"
#include "modlist_sync_guard.h"
#include <QFutureWatcher>
#include <atomic>
#include <QtConcurrent/QtConcurrent>
#include <memory>
#include <utility>
using plugins::collectDataFolders;
using plugins::readTes3Masters;
#include <QDropEvent>
#include <QMimeData>
using fsutils::sanitizeFolderName;
#include "mainwindow_internal.h"

// Moved file-static, forward-declared.

void MainWindow::onLocalFilesDropped(const QStringList &paths)
{
    // Archives first, then lists, the way the old drop handler queued them,
    // then folders. The list accepts any local path (modlistview.cpp), so
    // anything these three miss used to vanish without a word - a folder
    // dropped on the list looked accepted and did nothing (GitHub issue #2).
    const DroppedPaths routed = routeDroppedPaths(paths);
    for (const QString &p : routed.archives) installLocalArchive(p);
    for (const QString &p : routed.imports)  m_importFlow->handleDroppedImportFile(p);
    for (const QString &p : routed.folders)  registerDroppedFolder(p);
    if (!routed.ignored.isEmpty()) {
        QStringList names;
        for (const QString &p : routed.ignored) names << QFileInfo(p).fileName();
        statusBar()->showMessage(T("status_drop_unsupported").arg(names.join(", ")), 6000);
    }
}

void MainWindow::onWebLinksDropped(const QStringList &urls)
{
    // Only a Bethesda.net Creation page means anything dropped here.
    for (const QString &u : urls)
        if (creations::parseCreationUrl(u)) addCreationRow(u);
}

// The Tools menu shows for a game with a Data/ folder that at least one of
// the Proton tools knows (tool_presets::gameSwitch): the Skyrims, Enderal,
// the Fallouts, Oblivion, Starfield. Not OpenMW, not the non-Bethesda games.
static bool toolsMenuVisibleFor(const QString &gameId)
{
    const GameAdapter *a = GameAdapterRegistry::find(gameId);
    return a && !a->dataSubdir().isEmpty() && !tool_presets::gameSwitch(gameId).isEmpty();
}

// Generate LODs needs TexGen and DynDOLOD to know the game: the Skyrims,
// Enderal, Fallout 4, Starfield - not Oblivion, which only xEdit knows.
static bool lodWizardVisibleFor(const QString &gameId)
{
    const tool_presets::Preset *dyn = tool_presets::find(tool_presets::Kind::DynDOLOD);
    return toolsMenuVisibleFor(gameId) && dyn && tool_presets::supports(*dyn, gameId);
}

// PG Patcher is narrower than the LOD tools: the Skyrim family only, because
// that is the only game's record library it ships (tool_presets.h).
static bool pgPatcherVisibleFor(const QString &gameId)
{
    const tool_presets::Preset *pg = tool_presets::find(tool_presets::Kind::PGPatcher);
    return toolsMenuVisibleFor(gameId) && pg && tool_presets::supports(*pg, gameId);
}

// Whether the Deploy entry wears "(experimental)". It used to say so for
// every game at once, which told nobody anything: the same word over Skyrim,
// which people play every day, and over a game whose adapter has never seen a
// real install. GameAdapter::deployProven draws that line.
static QString deployLabelFor(const GameAdapter *adapter)
{
    return (adapter && !adapter->deployProven())
               ? T(Tk::menu_deploy_bethesda_experimental)
               : T(Tk::menu_deploy_bethesda);
}

// Whether this game deploys at all - the same test the Mods entries use.
static bool deployVisibleFor(const QString &gameId)
{
    const GameAdapter *a = GameAdapterRegistry::find(gameId);
    return a && !a->dataSubdir().isEmpty();
}

void MainWindow::setupMenuBar()
{
    auto *fileMenu = menuBar()->addMenu(T("menu_file"));
    fileMenu->addAction(T("menu_new_modlist"), this, &MainWindow::onNewModList);
    fileMenu->addAction(T("menu_export"), m_importFlow, &ImportFlow::exportModList);
    fileMenu->addAction(T("menu_import"), m_importFlow, &ImportFlow::onImportModList);
    fileMenu->addAction(T("menu_import_openmw_cfg"), m_importFlow,
                        &ImportFlow::onImportFromOpenMWConfig);
    fileMenu->addAction(T("menu_import_mo2_profile"), m_importFlow, &ImportFlow::onImportMO2Profile);
    fileMenu->addAction(T("menu_import_mo2"), m_importFlow, &ImportFlow::onImportMO2ModList);
    fileMenu->addAction(T("menu_import_wabbajack"), m_importFlow, &ImportFlow::onImportWabbajack);
    // Beside the other imports because it is one: a momw modlist out of the
    // archives umo already downloaded (umo_cache.h).
    m_actImportUmo = fileMenu->addAction(T("menu_import_umo"), m_importFlow,
                                         &ImportFlow::onImportFromUmo);
    fileMenu->addSeparator();
    fileMenu->addAction(T("menu_quit"), QKeySequence::Quit, qApp, &QApplication::quit);

    auto *modsMenu = menuBar()->addMenu(T("menu_mods"));
    modsMenu->addAction(T("menu_add_separator"),  this, &MainWindow::onAddSeparator);
    modsMenu->addAction(T("menu_add_mod_folder"), this, &MainWindow::onAddMod);
    modsMenu->addAction(T("menu_install_archive"), this, &MainWindow::onInstallArchive);
    m_actAddFromBethesdaNet = modsMenu->addAction(T("menu_add_from_bethesda"), this,
                                                  &MainWindow::onAddFromBethesdaNet);
    modsMenu->addSeparator();
    modsMenu->addAction(T("menu_sort_date_asc"),  this, [this]{ m_dateSortAsc = true;  onSortByDate(); });
    modsMenu->addAction(T("menu_sort_date_desc"), this, [this]{ m_dateSortAsc = false; onSortByDate(); });
    modsMenu->addAction(T("menu_sort_size_desc"), this, [this]{ m_sizeSortAsc = false; onSortBySize(); });
    modsMenu->addAction(T("menu_sort_size_asc"),  this, [this]{ m_sizeSortAsc = true;  onSortBySize(); });
    // Undo a temporary Size/Date view sort (no-op when none is active).
    modsMenu->addAction(T("menu_reset_order"), this, [this]{ resetToSavedOrder(); });
    modsMenu->addSeparator();
    modsMenu->addAction(T("menu_collapse_all"), this,
                        [this] { collapseAllSections(true); });
    modsMenu->addAction(T("menu_expand_all"), this,
                        [this] { collapseAllSections(false); });
    modsMenu->addSeparator();
    modsMenu->addAction(T("menu_enable_all"), this, [this] { setAllModsEnabled(true); });
    modsMenu->addAction(T("menu_disable_all"), this,
                        [this] { setAllModsEnabled(false); });
    modsMenu->addSeparator();
    // Hidden for profiles LOOT doesn't support, matching the toolbar button's
    // per-profile visibility.
    m_actMenuSortLoot = modsMenu->addAction(T("menu_sort_loot"), this, [this]{
        autoSortLoadOrder();
        saveLoadOrder();
        syncGameConfig();
    });
    m_actMenuSortLoot->setVisible(!lootGameFor(currentProfile().id).isEmpty());
    modsMenu->addSeparator();
    modsMenu->addAction(T("menu_check_updates"),   this, &MainWindow::onCheckUpdates);
    // The escape hatch for the skip window: somebody told you a mod updated an
    // hour ago and the ordinary check would reuse this morning's answer.
    modsMenu->addAction(T("menu_check_updates_all"), this, [this] {
        m_forceNextCheck = true;
        onCheckUpdates();
    });
    modsMenu->addAction(T("menu_review_updates"),  this, &MainWindow::onReviewUpdates);
    modsMenu->addAction(T("menu_restore_backup"),  this,
                        [this]{ m_backups->showRestoreBackupDialog(this); });
    modsMenu->addAction(T("menu_inspect_openmw"),  this, &MainWindow::onInspectOpenMWSetup);
    // Tune INI lives here now that the dependency canvas has its toolbar slot.
    // Constructed here, not in setupToolbar(): setupMenuBar() runs first, so
    // adding it there would add a null action.
    m_actTuneSkyrimIni = new QAction(T("toolbar_tune_skyrim_ini"), this);
    connect(m_actTuneSkyrimIni, &QAction::triggered,
            m_deployFlow, &DeployFlow::onTuneSkyrimIni);
    modsMenu->addAction(m_actTuneSkyrimIni);
    modsMenu->addAction(T("menu_conflict_inspector"), this, &MainWindow::onInspectConflicts);
    m_actDeployBethesda = modsMenu->addAction(T("menu_deploy_bethesda"), m_deployFlow, &DeployFlow::onDeployBethesda);
    m_actRepairDeployment = modsMenu->addAction(T("menu_repair_deployment"), m_deployFlow, &DeployFlow::onRepairDeployment);
    m_actUndeployBethesda = modsMenu->addAction(T("menu_undeploy_bethesda"), m_deployFlow, &DeployFlow::onUndeployBethesda);
    m_actInspectDeployment = modsMenu->addAction(T("menu_inspect_deployment"), m_deployFlow, &DeployFlow::onInspectDeployment);
    {   // initial gate (the profile-UI refresh keeps these in sync afterwards)
        const GameAdapter *a = GameAdapterRegistry::find(currentProfile().id);
        const bool deployable = a && !a->dataSubdir().isEmpty();
        m_actDeployBethesda->setVisible(deployable);
        m_actDeployBethesda->setText(deployLabelFor(a));
        m_actRepairDeployment->setVisible(deployable);
        m_actUndeployBethesda->setVisible(deployable);
        m_actInspectDeployment->setVisible(deployable);
        m_actAddFromBethesdaNet->setVisible(
            deployable && !creations::slugForProfile(currentProfile().id).isEmpty());
    }
    // The library move used to live only behind the Modlist Summary dialog's
    // button. A menu entry makes it findable; the toolbar twin (opt-in:
    // View > Move Mod Library button) makes it one click.
    modsMenu->addAction(T("menu_move_mods"),       m_libraryFlow, &LibraryFlow::onMoveModsDir);
    modsMenu->addAction(T("menu_cleanup_folders"), m_libraryFlow, &LibraryFlow::onCleanUpModFolders);
    modsMenu->addAction(T("menu_tidy_folders"), m_libraryFlow,
                        &LibraryFlow::onTidyFolderNames);
    modsMenu->addAction(T("menu_log_triage"),      this, &MainWindow::onTriageOpenMWLog);
    modsMenu->addAction(T("menu_diag_bundle"),     this, &MainWindow::onCreateDiagnosticBundle);
    modsMenu->addAction(T("menu_edit_load_order"), this, &MainWindow::onEditLoadOrder);

    // Tools: the Windows tools a Bethesda list is finished with (TexGen,
    // DynDOLOD, xLODGen, xEdit), run in the game's own Proton prefix
    // (lod_flow.h). The whole menu goes for games none of them know;
    // updateGameButton() keeps it in step with the profile.
    m_toolsMenu = menuBar()->addMenu(T(Tk::menu_tools));
    m_toolsMenu->setToolTipsVisible(true);
    m_actGenerateLods = m_toolsMenu->addAction(T(Tk::tools_generate_lods), m_lodFlow,
                                               &LodFlow::onGenerateLods);
    m_actGenerateLods->setVisible(lodWizardVisibleFor(currentProfile().id));
    m_actRunPGPatcher = m_toolsMenu->addAction(T(Tk::tools_run_pgpatcher), m_lodFlow,
                                               &LodFlow::onRunPGPatcher);
    m_actRunPGPatcher->setToolTip(T(Tk::toolbar_pgpatcher_tip));
    // Hidden until LodFlow says the list provides the tool; the probe has
    // not settled yet at construction, and its refresh turns it on.
    m_actRunPGPatcher->setVisible(pgPatcherVisibleFor(currentProfile().id)
                                  && m_pgPatcherPresent);
    m_toolsMenu->addSeparator();
    m_toolsMenu->addAction(T(Tk::tools_quick_auto_clean), m_lodFlow,
                           &LodFlow::onRunQuickAutoClean);
    m_toolsMenu->addSeparator();
    m_toolsMenu->addAction(T(Tk::tools_run_in_proton), m_lodFlow,
                           &LodFlow::onRunToolInProton);
    m_toolsMenu->addAction(T(Tk::tools_tool_locations), m_lodFlow,
                           &LodFlow::onToolLocations);
    m_toolsMenu->addSeparator();
    m_toolsMenu->addAction(T(Tk::tools_check_health), m_lodFlow,
                           &LodFlow::onCheckModlistHealth);
    m_toolsMenu->menuAction()->setVisible(toolsMenuVisibleFor(currentProfile().id));
    qCInfo(logging::lcTools) << "tools: menu for" << currentProfile().id
                             << (toolsMenuVisibleFor(currentProfile().id) ? "shown" : "hidden");

    // View: what is shown, as opposed to how things work (Settings). Built
    // before the toolbar exists like the rest of this: the handlers run on
    // clicks only and applyTranslationToolsVisibility() null-checks.
    m_viewMenu = menuBar()->addMenu(T("menu_view"));
    m_viewMenu->setToolTipsVisible(true);
    m_actViewTranslationTools = m_viewMenu->addAction(T("view_translation_tools"));
    m_actViewTranslationTools->setCheckable(true);
    m_actViewTranslationTools->setChecked(Settings::translationToolsVisible());
    m_actViewTranslationTools->setToolTip(T("view_translation_tools_tip"));
    // triggered, not toggled: refreshViewMenu() sets the checkmarks from the
    // settings on every open, and that must not count as a click.
    connect(m_actViewTranslationTools, &QAction::triggered, this, [this](bool on) {
        Settings::setTranslationToolsVisible(on);
        applyTranslationToolsVisibility();
        // Startup only warms the editor's vanilla-text table while the tools
        // are shown, so a switch-on warms it now rather than at the first open.
        if (on) warmVanillaTextAsync();
    });
    m_actViewMoveModsBtn = m_viewMenu->addAction(T("view_move_mods_button"));
    m_actViewMoveModsBtn->setCheckable(true);
    m_actViewMoveModsBtn->setChecked(m_tbCustom->userVisible(QStringLiteral("move_mods")));
    m_actViewMoveModsBtn->setToolTip(T("view_move_mods_button_tip"));
    connect(m_actViewMoveModsBtn, &QAction::triggered, this, [this](bool on) {
        m_tbCustom->setUserVisible(QStringLiteral("move_mods"), on);
    });
    m_viewMenu->addSeparator();

    // Columns submenu - actions live on m_columnHeader; we just attach them.
    auto *colMenu = m_viewMenu->addMenu(T("menu_columns"));
    colMenu->addAction(m_columnHeader->colStatusAction());
    colMenu->addAction(m_columnHeader->colDateAction());
    colMenu->addAction(m_columnHeader->colRelTimeAction());
    colMenu->addAction(m_columnHeader->colAnnotAction());
    colMenu->addAction(m_columnHeader->colSizeAction());
    colMenu->addAction(m_columnHeader->colVideoReviewAction());
    // The download-queue toggle goes in before this separator once the queue
    // exists (setupDownloadQueue).
    m_viewMenuTail = m_viewMenu->addSeparator();
    m_viewMenu->addAction(T("menu_customize_toolbar"), this,
                          [this]{ m_tbCustom->showCustomizeDialog(this); });
    connect(m_viewMenu, &QMenu::aboutToShow, this, &MainWindow::refreshViewMenu);

    auto *settingsMenu = menuBar()->addMenu(T("menu_settings"));
    settingsMenu->addAction(T("menu_api_key"),  this, &MainWindow::onSetApiKey);
    settingsMenu->addAction(T("menu_register_nxm"), this,
                            &MainWindow::onRegisterNxmHandler);
    settingsMenu->addAction(T("menu_mods_dir"), this, &MainWindow::onSetModsDir);
    settingsMenu->addSeparator();
    settingsMenu->addAction(T("menu_set_openmw_path"), this, [this]{
        QString path = QFileDialog::getOpenFileName(
            this, T("launch_locate_openmw"), m_openmwPath.isEmpty() ? "/usr/bin" : m_openmwPath);
        if (!path.isEmpty()) {
            m_openmwPath = path;
            currentProfile().openmwPath = path;
            Settings::setOpenmwPath(currentProfile().id, path);
        }
    });
    settingsMenu->addAction(T("menu_set_openmw_launcher_path"), this, [this]{
        QString path = QFileDialog::getOpenFileName(
            this, T("launch_locate_launcher"), m_openmwLauncherPath.isEmpty() ? "/usr/bin" : m_openmwLauncherPath);
        if (!path.isEmpty()) {
            m_openmwLauncherPath = path;
            currentProfile().openmwLauncherPath = path;
            Settings::setOpenmwLauncherPath(currentProfile().id, path);
        }
    });
    // Per-game, like the two above: FSR upscaling and any extra environment
    // variables to hand the game when Start runs it through Proton.
    settingsMenu->addAction(T("menu_launch_settings"), m_deployFlow,
                            &DeployFlow::onLaunchSettings);
    settingsMenu->addSeparator();

    // The same dialog the game dropdown ends in: add, remove and reorder the
    // games the dropdown shows (mainwindow_games.cpp). Here as well so it is
    // findable from a menu, not only from the toolbar button.
    settingsMenu->addAction(T("menu_manage_games"), this, &MainWindow::onManageGames);
    settingsMenu->addSeparator();

    // UI Scale submenu
    auto *scaleMenu  = settingsMenu->addMenu(T("menu_ui_scale"));
    auto *scaleGroup = new QActionGroup(scaleMenu);
    scaleGroup->setExclusive(true);

    double currentScale = Settings::uiScaleFactor();
    const QList<QPair<QString, double>> scaleOptions = {
        {"1×",    1.0},
        {"1.25×", 1.25},
        {"1.5×",  1.5},
        {"1.75×", 1.75},
        {"2×",    2.0},
        {"2.5×",  2.5},
        {"3×",    3.0},
    };
    for (const auto &[label, factor] : scaleOptions) {
        auto *act = scaleMenu->addAction(label);
        act->setCheckable(true);
        act->setChecked(qAbs(currentScale - factor) < 0.01);
        scaleGroup->addAction(act);
        connect(act, &QAction::triggered, this, [this, factor]() {
            Settings::setUiScaleFactor(factor);
            ui::info(this, T("ui_scale_restart_title"), T("ui_scale_restart_body"));
        });
    }
    settingsMenu->addSeparator();

    // Language submenu - entries in their native names, radio-button style
    auto *langMenu  = settingsMenu->addMenu(T("menu_language"));
    auto *langGroup = new QActionGroup(langMenu);
    langGroup->setExclusive(true);

    for (const QString &lang : Translator::available()) {
        auto *act = langMenu->addAction(Translator::nativeName(lang));
        act->setCheckable(true);
        act->setChecked(lang == Translator::currentLanguage());
        langGroup->addAction(act);
        connect(act, &QAction::triggered, this, [this, lang]() {
            onSetLanguage(lang);
        });
    }

    // The language MODS should be in, which is a different question from the
    // one above (the language this window is drawn in). Per modlist profile,
    // defaulting to the answer given once; filled in by
    // refreshTranslationLanguageMenu() because the active profile can change
    // long after this menu is built, and this menu is never rebuilt.
    m_translationLangMenu = settingsMenu->addMenu(T("menu_translation_language"));
    refreshTranslationLanguageMenu();

    // Which machine does the machine translation. Google's free endpoint
    // blocks by IP and the block sticks for hours; a LibreTranslate-compatible
    // server on this very machine has no limit at all. The dialog carries the
    // one-liner to start one.
    m_actTranslateProvider = settingsMenu->addAction(T("menu_translate_provider"), this,
                                                     &MainWindow::onSetTranslateProvider);

    // Only meaningful for a game with no mod-manager download route, so it is
    // shown only while such a profile is active rather than sitting in the
    // menu doing nothing for every other game.
    m_actWatchDownloads = settingsMenu->addAction(T("menu_watch_downloads"));
    m_actWatchDownloads->setCheckable(true);
    m_actWatchDownloads->setChecked(Settings::watchDownloads());
    m_actWatchDownloads->setToolTip(T("menu_watch_downloads_tip"));
    connect(m_actWatchDownloads, &QAction::toggled, this, [this](bool on) {
        Settings::setWatchDownloads(on);
        updateDownloadWatch();
    });

    // Before launching, look at what else is holding video memory and name
    // the windows worth closing. The dialog's own "don't check this again"
    // box writes this same setting, so it is read fresh on every open rather
    // than only when this menu was built.
    m_actVramCheck = settingsMenu->addAction(T("menu_vram_check"));
    m_actVramCheck->setCheckable(true);
    m_actVramCheck->setChecked(Settings::vramCheckEnabled());
    m_actVramCheck->setToolTip(T("menu_vram_check_tip"));
    connect(m_actVramCheck, &QAction::toggled, this,
            [](bool on) { Settings::setVramCheckEnabled(on); });
    connect(settingsMenu, &QMenu::aboutToShow, this, [this] {
        if (m_actVramCheck) {
            QSignalBlocker block(m_actVramCheck);
            m_actVramCheck->setChecked(Settings::vramCheckEnabled());
        }
    });

    settingsMenu->addSeparator();
    // Diagnostics - opens the folder containing log.txt + rotated backups
    // so users handing us a bug report can grab the latest one quickly.
    settingsMenu->addAction(T("menu_open_log_folder"), this, [this]{
        const QString dir = logging::logDirectory();
        if (dir.isEmpty()) return;
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
        statusBar()->showMessage(T("status_log_folder_opened").arg(dir), 4000);
    });
    settingsMenu->addSeparator();
    settingsMenu->addAction(T("menu_forbidden_mods"), this,
                            [this]{ m_forbidden->showManageDialog(this); });
}

// The Customize Toolbar dialog writes the Move Mod Library button's gate
// behind this menu's back, so both checkmarks are read fresh on every open.
void MainWindow::refreshViewMenu()
{
    if (m_actViewTranslationTools)
        m_actViewTranslationTools->setChecked(Settings::translationToolsVisible());
    if (m_actViewMoveModsBtn && m_tbCustom)
        m_actViewMoveModsBtn->setChecked(m_tbCustom->userVisible(QStringLiteral("move_mods")));
}

namespace {

// Stretch for the main toolbar. Besides expanding, it reports a sizeHint wider
// than any window; that hint is what keeps Check Updates on screen, see the
// comment where it is added in MainWindow::setupToolbar().
class ToolbarStretch : public QWidget {
public:
    explicit ToolbarStretch(QWidget *parent = nullptr) : QWidget(parent)
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    }
    QSize sizeHint() const override { return {16384, 0}; }
};

} // namespace

static QString checkUpdatesButtonStyle(bool updateAll);   // below

void MainWindow::setupToolbar()
{
    auto *tb = addToolBar("Main");
    tb->setMovable(false);
    tb->setToolButtonStyle(Qt::ToolButtonTextOnly);

    // -- Game selector button (first in the bar) ---
    m_gameBtn = new QToolButton(tb);
    m_gameBtn->setPopupMode(QToolButton::InstantPopup);
    m_gameBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_gameBtn->setStyleSheet(
        "QToolButton {"
        "  font-weight: bold;"
        "  padding: 3px 10px 3px 8px;"
        "  border: 1px solid #555;"
        "  border-radius: 4px;"
        "  background: #2d3a4a;"
        "  color: #cde;"
        "}"
        "QToolButton:hover  { background: #3a4f65; }"
        "QToolButton:pressed{ background: #1e2c3a; }"
        "QToolButton::menu-indicator { image: none; }");
    tb->addWidget(m_gameBtn);

    // "Profile:" label between the game button and the profile dropdown, so
    // the picker reads as a sub-selector of the current game.
    m_profileLbl = new QLabel(T("toolbar_profile_label"), tb);
    // Colour baked in by restyleToolbarTextButtons() (QSS palette() stale-swap
    // reason, as for the buttons).
    tb->addWidget(m_profileLbl);

    // Modlist profile picker. Toned-down chrome (thin border, transparent fill)
    // so it reads as a sub-control of the game button. Same hover/pressed as it.
    m_profileBtn = new QToolButton(tb);
    m_profileBtn->setPopupMode(QToolButton::InstantPopup);
    m_profileBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    // Colour baked in by restyleToolbarTextButtons(), not a `palette(window-text)`
    // QSS expr: QSS resolves+caches that once, a QStyle swap doesn't re-resolve,
    // so the second light pass painted stale invisible text.
    tb->addWidget(m_profileBtn);
    tb->addSeparator();

    // Generic launch buttons for non-Morrowind Steam games
    m_actLaunchGame = tb->addAction(T("toolbar_launch_game"), m_deployFlow, &DeployFlow::onLaunchGame);
    tintText(tb->widgetForAction(m_actLaunchGame), QColor(QStringLiteral("#1a8a1a")));
    m_launchBtn = qobject_cast<QToolButton *>(tb->widgetForAction(m_actLaunchGame));
    m_actLaunchSteamLauncher = tb->addAction(T("toolbar_launch_launcher"), m_deployFlow, &DeployFlow::onLaunchSteamLauncher);
    m_launcherBtn = qobject_cast<QToolButton *>(tb->widgetForAction(m_actLaunchSteamLauncher));
    // A script hook started by hand into the running game (Mafia III). Hidden
    // until its launcher is in the game folder; see updateScriptHookAction().
    m_actStartScriptHook = tb->addAction(T("toolbar_start_script_hook"), m_deployFlow,
                                         &DeployFlow::onStartScriptHook);
    m_actStartScriptHook->setToolTip(T("toolbar_start_script_hook_tip"));
    // Hidden from the start: registering an action with no profile verdict
    // yet shows it, and only one game has a script hook to start.
    m_actStartScriptHook->setProperty("nerev_profile_visible", false);

    // Dependency canvas. Takes the slot "Tune INI" had, as asked - Tune INI
    // itself moves to the Mods menu below rather than being deleted, since it
    // was toolbar-only and losing a working feature is not what swapping a
    // button should cost.
    m_actDepGraph = tb->addAction(T("toolbar_dep_graph"),
                                  this, &MainWindow::onDependencyGraph);
    tintText(tb->widgetForAction(m_actDepGraph), QColor(QStringLiteral("#1a6fa8")));

    // Tune INI is no longer on the toolbar; it is created and added in
    // setupMenuBar(), which runs before this.

    // Launch buttons (OpenMW-specific - shown only for Morrowind)
    m_actLaunchOpenMW = tb->addAction(T("toolbar_launch_openmw"), m_deployFlow, &DeployFlow::onLaunchOpenMW);
    tintText(tb->widgetForAction(m_actLaunchOpenMW), QColor(QStringLiteral("#1a8a1a")));
    m_launchOpenMWBtn = qobject_cast<QToolButton *>(tb->widgetForAction(m_actLaunchOpenMW));
    m_actLaunchLauncher = tb->addAction(T("toolbar_launch_launcher"), m_deployFlow, &DeployFlow::onLaunchOpenMWLauncher);
    m_launchLauncherBtn = qobject_cast<QToolButton *>(tb->widgetForAction(m_actLaunchLauncher));

    // Sort with LOOT - on-demand; visibility toggled per-profile in
    // updateGameButton() (only shown when lootGameFor() returns non-empty).
    m_actSortLoot = tb->addAction(T("toolbar_sort_loot"), this, [this]{
        autoSortLoadOrder();
        saveLoadOrder();
        syncGameConfig();
    });
    tintText(tb->widgetForAction(m_actSortLoot), QColor(QStringLiteral("#8a4a1a")));

    tb->addSeparator();

    auto *actSep = tb->addAction(T("toolbar_add_separator"), this, &MainWindow::onAddSeparator);
    tintText(tb->widgetForAction(actSep), QColor(QStringLiteral("#c0392b")));

    // Generate LODs, for the games DynDOLOD knows (gated in updateGameButton).
    // Its words and colour say where the list stands - red "Update LODs"
    // while they are missing or stale, blue "LODs updated" when they are this
    // list's (LodFlow::lodStateChanged). It stays clickable either way: an
    // hour of generation is a reason to think twice, not a reason to leave no
    // way to regenerate, and the pre-flight report stands in between.
    m_actGenerateLodsTb =
        tb->addAction(T(Tk::toolbar_generate_lods), m_lodFlow, &LodFlow::onGenerateLods);
    m_lodsBtn = qobject_cast<QToolButton *>(tb->widgetForAction(m_actGenerateLodsTb));
    tintText(m_lodsBtn, QColor(QStringLiteral("#c0392b")));

    // PG Patcher, immediately right of the LODs button because that is the
    // order the two run in: PG Patcher rewrites the meshes, DynDOLOD then
    // builds LOD from the rewritten ones. Its own words, in the binary:
    // "It is recommended to generate LODs after running PGPatcher".
    // No staleness colour on this one - nothing records what the meshes were
    // patched from, so a green "done" would be a claim we cannot back.
    m_actPGPatcherTb =
        tb->addAction(T(Tk::toolbar_pgpatcher), m_lodFlow, &LodFlow::onRunPGPatcher);
    m_actPGPatcherTb->setToolTip(T(Tk::toolbar_pgpatcher_tip));
    tintText(tb->widgetForAction(m_actPGPatcherTb), QColor(QStringLiteral("#1a6fa8")));

    // Deploy, for any game that deploys at all (gated in updateGameButton).
    // Same bargain as the LODs button beside it: red "Deploy mods (N)" while
    // the game folder is behind the list, quiet blue "Mods deployed" when it
    // is not, clickable in both states. The quiet state is the point - it is
    // what gives a way to deploy when nothing has changed, which until now
    // only the stale banner offered, so there were stretches with no visible
    // way to do it at all.
    //
    // OFF by default (see registerAction below), so this costs no toolbar
    // width to anyone who does not ask for it. The toolbar is already wide and
    // a deploy is not a thing most lists need between changes. View >
    // Customize toolbar turns it on.
    m_actDeployTb = tb->addAction(T(Tk::toolbar_deploy), m_deployFlow,
                                  &DeployFlow::onDeployBethesda);
    m_deployBtn   = qobject_cast<QToolButton *>(tb->widgetForAction(m_actDeployTb));
    tintText(m_deployBtn, QColor(QStringLiteral("#c0392b")));

    auto *actSortSeps = tb->addAction(T("toolbar_sort_separators"),
                                       this, &MainWindow::onSortSeparators);
    tintText(tb->widgetForAction(actSortSeps), QColor(QStringLiteral("#6a1b9a")));
    tb->addSeparator();

    auto *actRemove = tb->addAction(T("toolbar_remove"),        this, &MainWindow::onRemoveSelected);
    auto *actReview = tb->addAction(T("toolbar_review_updates"), this, &MainWindow::onReviewUpdates);
    auto *actExport = tb->addAction(T("toolbar_export"), m_importFlow, &ImportFlow::exportModList);
    auto *actImport = tb->addAction(T("toolbar_import"), m_importFlow, &ImportFlow::onImportModList);

    // -- Featured Modlists button ---
    // On hold pending scope. For now opens a "Work in progress" dialog instead
    // of a live dropdown. To revive: restore setPopupMode(InstantPopup) and the
    // per-game menu population in updateGameButton().
    m_featuredModlistsBtn = new QToolButton(tb);
    m_featuredModlistsBtn->setText(QString("\u2605 ") + T("toolbar_featured_modlists"));
    m_featuredModlistsBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_featuredModlistsBtn->setStyleSheet(
        "QToolButton {"
        "  padding: 3px 8px;"
        "  border: 1px solid #555;"
        "  border-radius: 4px;"
        "}");
    connect(m_featuredModlistsBtn, &QToolButton::clicked, this, [this]{
        ui::info(this, T("featured_wip_title"), T("featured_wip_body"));
    });
    tb->addWidget(m_featuredModlistsBtn);

    auto *actAddMod = tb->addAction(T("toolbar_add_mod"), this, &MainWindow::onAddMod);
    // Install from Archive… is a Mods-menu entry only. Its toolbar button
    // (0.73 dev) pushed Check Updates into the overflow chevron at 1920 px.

    // Right-aligned section: the stretch pushes later actions to the far end.
    // Forbidden Mods / Modlist Summary are "status" actions grouped at the
    // right edge to keep the left region for editing.
    //
    // The stretch also reports a sizeHint wider than any window, and that is
    // what pins Check Updates, which lives on its own bar after this one.
    // QMainWindow sizes the bars sharing a row in order, each up to its
    // sizeHint, then stretches the last one to the row end
    // (QToolBarAreaLayoutLine::fitLayout). With this bar's hint always above
    // the row width it takes every spare pixel, so the one-button bar after
    // it gets exactly its minimum, which for a lone item is the whole button.
    // Inside this bar the fixed-size buttons get their hints first and the
    // stretch absorbs the rest (qGeomCalc), so it looks as it did with a
    // plain spacer. The huge hint never sizes the window: MainWindow always
    // restores or sets its geometry explicitly, so adjustSize() is not used.
    tb->addWidget(new ToolbarStretch(tb));

    // -- Light/Dark theme toggle ---
    // Flips the whole-app palette (see theme::) and persists it. Label names
    // the theme it switches TO. Chrome follows the active palette.
    m_themeBtn = new QToolButton(tb);
    m_themeBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    // Stylesheet (incl. text colour) is applied by restyleToolbarTextButtons().
    connect(m_themeBtn, &QToolButton::clicked, this, &MainWindow::onToggleTheme);
    tb->addWidget(m_themeBtn);
    updateThemeButton();

    // -- Conflict notices toggle ---
    // Next to the theme button, same shape: hides the overwrite arrows,
    // captions and partner highlight when the list is already understood and
    // the noise is not wanted. Label names the state the click will switch TO.
    m_conflictNoticesBtn = new QToolButton(tb);
    m_conflictNoticesBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    connect(m_conflictNoticesBtn, &QToolButton::clicked,
            this, &MainWindow::onToggleConflictNotices);
    tb->addWidget(m_conflictNoticesBtn);
    updateConflictNoticesButton();

    // -- Untranslated-mods toggle ---
    // Third of the row, same shape again. Unlike its neighbour this one drives
    // a scan rather than just hiding what a scan already produced, so the first
    // click takes a moment on a big list.
    m_untranslatedBtn = new QToolButton(tb);
    m_untranslatedBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    connect(m_untranslatedBtn, &QToolButton::clicked,
            this, &MainWindow::onToggleUntranslatedNotices);
    // The QAction, not the button: a toolbar widget is only ever hidden through
    // the action addWidget() returns (View > Translation tools).
    m_actUntranslatedToggle = tb->addWidget(m_untranslatedBtn);
    updateUntranslatedButton();

    restyleToolbarTextButtons();   // bake concrete colours from the live palette

    // -- Good States dropdown ---
    // Leftmost of the right-aligned group. Lists user-marked "good" modlist
    // checkpoints; menu rebuilt on each show so add/delete reflects right away.
    auto *goodStatesBtn = new QToolButton(tb);
    goodStatesBtn->setText(QString("◆ ") + T("toolbar_good_states"));
    goodStatesBtn->setPopupMode(QToolButton::InstantPopup);
    goodStatesBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    tintText(goodStatesBtn, QColor(QStringLiteral("#1a8a1a")),
             QStringLiteral(
                 "QToolButton { color: %1; font-weight: bold; padding: 3px 8px; }"));
    auto *goodStatesMenu = new QMenu(goodStatesBtn);
    connect(goodStatesMenu, &QMenu::aboutToShow, this, [this, goodStatesMenu]{
        m_backups->populateGoodStatesMenu(goodStatesMenu, this);
    });
    // Seed once so the button has a sensible initial menu (without a click).
    m_backups->populateGoodStatesMenu(goodStatesMenu, this);
    goodStatesBtn->setMenu(goodStatesMenu);
    auto *actGoodStates = tb->addWidget(goodStatesBtn);

    auto *actForbidden = tb->addAction(QString("⊘ ") + T("menu_forbidden_mods"),
                                       this, [this]{ m_forbidden->showManageDialog(this); });
    tintText(tb->widgetForAction(actForbidden), QColor(QStringLiteral("#c0392b")));

    auto *actRestore = tb->addAction(T("toolbar_restore_backup"),
                                      this, [this]{ m_backups->showRestoreBackupDialog(this); });

    // Opt-in (View > Move Mod Library button, or Customize Toolbar): the bar
    // is full at 1920 px as it is, and a whole library moves disk to disk
    // rarely enough that the Mods entry serves the rest of the time.
    auto *actMoveMods = tb->addAction(T("toolbar_move_mods"),
                                       m_libraryFlow, &LibraryFlow::onMoveModsDir);
    actMoveMods->setToolTip(T("toolbar_move_mods_tip"));
    tintText(tb->widgetForAction(actMoveMods), QColor(QStringLiteral("#8a4a1a")));

    auto *actSummary = tb->addAction(T("toolbar_modlist_summary"),
                                      this, &MainWindow::onModlistSummary);
    tintText(tb->widgetForAction(actSummary), QColor(QStringLiteral("#1a6fa8")));

    auto *actDiagBundle = tb->addAction(T("toolbar_diag_bundle"),
                                         this, &MainWindow::onCreateDiagnosticBundle);
    tintText(tb->widgetForAction(actDiagBundle), QColor(QStringLiteral("#6a1b9a")));

    // Utmost-right slot: Check Updates, on a bar of its own. A QToolBar hides
    // items from the END of its action list when the window is too narrow,
    // so the last button of the main bar is the first into the chevron, the
    // opposite of what this slot needs. A one-item bar cannot be squeezed
    // below its item (QToolBarLayout's minimum is its first item, with no
    // extension extent for a single one), and the main bar's oversized
    // stretch (ToolbarStretch above) guarantees this bar is never asked to
    // shrink. When room runs out, the main bar's chevron, now directly left
    // of this button, takes Modlist Summary, Restore Backup… instead.
    auto *checkBar = addToolBar(QStringLiteral("Check Updates"));
    checkBar->setMovable(false);
    checkBar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_actCheckUpdates = checkBar->addAction(T("toolbar_check_updates"),
                                            this, &MainWindow::onCheckUpdatesButton);
    m_checkUpdatesBtn = qobject_cast<QToolButton *>(checkBar->widgetForAction(m_actCheckUpdates));
    if (m_checkUpdatesBtn) m_checkUpdatesBtn->setStyleSheet(checkUpdatesButtonStyle(false));

    // While the last check's finds wait, the same button updates them all.
    // The rows say when that changes; the refresh waits for the end of the
    // burst (a check clears and sets its marks one row at a time), and the
    // handlers below only test a role and restart the timer.
    m_checkButtonTimer = new QTimer(this);
    m_checkButtonTimer->setSingleShot(true);
    m_checkButtonTimer->setInterval(0);
    connect(m_checkButtonTimer, &QTimer::timeout, this, &MainWindow::updateCheckUpdatesButton);
    connect(&m_model, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &, const QModelIndex &, const QList<int> &roles) {
        if (roles.isEmpty() || roles.contains(ModRole::UpdateAvailable)
            || roles.contains(ModRole::UpdateFoundThisSession)
            || roles.contains(ModRole::UpdateDeferred)
            || roles.contains(ModRole::InstallStatus) || roles.contains(ModRole::NexusUrl))
            scheduleCheckButtonRefresh();
    });
    connect(&m_model, &QAbstractItemModel::modelReset,   this, &MainWindow::scheduleCheckButtonRefresh);
    connect(&m_model, &QAbstractItemModel::rowsInserted, this, &MainWindow::scheduleCheckButtonRefresh);
    connect(&m_model, &QAbstractItemModel::rowsRemoved,  this, &MainWindow::scheduleCheckButtonRefresh);
    // The status bar's "N / M mods active" too: a removal changes M.
    connect(&m_model, &QAbstractItemModel::rowsRemoved,  this, [this] { updateModCount(); });

    // Register every customizable toolbar entry so the "Customize toolbar…"
    // dialog can show and persist a checkbox per item.  The game selector
    // (m_gameBtn) is NOT registered - it's load-bearing.
    // Profile-gated entries (launch buttons, Tune INI, Sort LOOT) stay gated
    // in updateGameButton(); the user preference is ANDed on top.
    QAction *actFeatured = nullptr;
    for (QAction *a : tb->actions()) {
        if (tb->widgetForAction(a) == m_featuredModlistsBtn) { actFeatured = a; break; }
    }
    m_tbCustom->registerAction("launch_game",           m_actLaunchGame,          T("toolbar_launch_game"));
    m_tbCustom->registerAction("launch_steam_launcher", m_actLaunchSteamLauncher, T("toolbar_launch_launcher"));
    m_tbCustom->registerAction("start_script_hook",     m_actStartScriptHook,     T("toolbar_start_script_hook"));
    m_tbCustom->registerAction("dep_graph",             m_actDepGraph,            T("toolbar_dep_graph"));
    m_tbCustom->registerAction("launch_openmw",         m_actLaunchOpenMW,        T("toolbar_launch_openmw"));
    m_tbCustom->registerAction("launch_openmw_launcher",m_actLaunchLauncher,      T("toolbar_launch_launcher"));
    m_tbCustom->registerAction("sort_loot",             m_actSortLoot,            T("toolbar_sort_loot"),            /*defaultVisible=*/false);
    m_tbCustom->registerAction("add_separator",         actSep,                   T("toolbar_add_separator"));
    m_tbCustom->registerAction("generate_lods", m_actGenerateLodsTb,
                               T(Tk::toolbar_generate_lods));
    m_tbCustom->registerAction("pgpatcher", m_actPGPatcherTb, T(Tk::toolbar_pgpatcher));
    m_tbCustom->registerAction("deploy", m_actDeployTb, T(Tk::toolbar_deploy),
                               /*defaultVisible=*/false);
    m_tbCustom->registerAction("sort_separators",       actSortSeps,              T("toolbar_sort_separators"),      /*defaultVisible=*/false);
    m_tbCustom->registerAction("forbidden_mods",        actForbidden,             T("menu_forbidden_mods"));
    m_tbCustom->registerAction("remove_mod",            actRemove,                T("toolbar_remove"),               /*defaultVisible=*/false);
    m_tbCustom->registerAction("check_updates",         m_actCheckUpdates,        T("toolbar_check_updates"));
    m_tbCustom->registerAction("review_updates",        actReview,                T("toolbar_review_updates"),       /*defaultVisible=*/false);
    m_tbCustom->registerAction("restore_backup",        actRestore,               T("toolbar_restore_backup"));
    m_tbCustom->registerAction("good_states",           actGoodStates,            T("toolbar_good_states"));
    m_tbCustom->registerAction("export",                actExport,                T("toolbar_export"),               /*defaultVisible=*/false);
    m_tbCustom->registerAction("import",                actImport,                T("toolbar_import"),               /*defaultVisible=*/false);
    if (actFeatured)
        m_tbCustom->registerAction("featured_modlists", actFeatured,              T("toolbar_featured_modlists"),    /*defaultVisible=*/false);
    m_tbCustom->registerAction("add_mod",               actAddMod,                T("toolbar_add_mod"),              /*defaultVisible=*/false);
    m_tbCustom->registerAction("move_mods",             actMoveMods,              T("toolbar_move_mods"),            /*defaultVisible=*/false);
    m_tbCustom->registerAction("modlist_summary",       actSummary,               T("toolbar_modlist_summary"));
    m_tbCustom->registerAction("diag_bundle",           actDiagBundle,            T("toolbar_diag_bundle"),          /*defaultVisible=*/false);

    // Must be called last so all toolbar members are initialised
    updateGameButton(); // sets game button text/menu + shows correct launch button(s)
    updateProfileButton();
    m_tbCustom->applyAll();
    applyTranslationToolsVisibility();   // View > Translation tools, as saved
}

// Filled, so it reads the same on either theme: green for Check Updates, red
// while it offers Update All.
static QString checkUpdatesButtonStyle(bool updateAll)
{
    const char *base    = updateAll ? "#c0392b" : "#1a8a1a";
    const char *hover   = updateAll ? "#d9473a" : "#22a822";
    const char *pressed = updateAll ? "#962d22" : "#156815";
    return QStringLiteral(
        "QToolButton {"
        "  background-color: %1;"
        "  color: white;"
        "  font-weight: bold;"
        "  border-radius: 4px;"
        "  padding: 3px 10px;"
        "}"
        "QToolButton:hover {"
        "  background-color: %2;"
        "}"
        "QToolButton:pressed {"
        "  background-color: %3;"
        "}").arg(QLatin1String(base), QLatin1String(hover), QLatin1String(pressed));
}

void MainWindow::setLaunchRunning(bool running, bool monitored)
{
    m_launchRunning = running;
    if (!m_launchResetTimer) {
        m_launchResetTimer = new QTimer(this);
        m_launchResetTimer->setSingleShot(true);
        connect(m_launchResetTimer, &QTimer::timeout, this,
                [this] { setLaunchRunning(false, false); });
    }
    // Re-armed on every signal, so a "monitored" arriving after "started"
    // lengthens the hold rather than adding a second timer.
    m_launchResetTimer->stop();
    if (running) m_launchResetTimer->start(launch_ui::resetTimeoutMs(monitored));
    updateLaunchButtons();
}

// One face onto one action. Each twin keeps its own label when idle; only
// the busy face is shared. `clearIdle` is for the Launcher buttons, which
// carry no green tint and so have nothing else to take the grey off them -
// the Start buttons get theirs back from restyleToolbarTextButtons.
static void applyLook(const launch_ui::Look &look, QAction *act, QToolButton *btn,
                      const QString &idleKey, bool clearIdle)
{
    if (!act) return;
    act->setEnabled(look.enabled);
    act->setText(T(look.enabled ? idleKey : look.textKey));
    act->setToolTip(look.enabled ? QString() : T(look.tipKey));
    if (!btn) return;
    if (!look.qss.isEmpty()) btn->setStyleSheet(look.qss);
    else if (clearIdle)      btn->setStyleSheet(QString());
}

void MainWindow::updateLaunchButtons()
{
    const launch_ui::Look look = launch_ui::look(launch_ui::Button::Start, m_launchRunning);
    applyLook(look, m_actLaunchGame,   m_launchBtn,       QStringLiteral("toolbar_launch_game"),   false);
    applyLook(look, m_actLaunchOpenMW, m_launchOpenMWBtn, QStringLiteral("toolbar_launch_openmw"), false);
    // Back to idle: the green tint is baked per widget and per theme, so hand
    // it back to the one function that knows how.
    if (look.enabled) restyleToolbarTextButtons();
}

void MainWindow::setLauncherRunning(bool running, bool monitored)
{
    m_launcherRunning = running;
    if (!m_launcherResetTimer) {
        m_launcherResetTimer = new QTimer(this);
        m_launcherResetTimer->setSingleShot(true);
        connect(m_launcherResetTimer, &QTimer::timeout, this,
                [this] { setLauncherRunning(false, false); });
    }
    // Re-armed on every signal, as the launch one is.
    m_launcherResetTimer->stop();
    if (running) m_launcherResetTimer->start(launch_ui::resetTimeoutMs(monitored));
    updateLauncherButtons();
}

void MainWindow::updateLauncherButtons()
{
    const launch_ui::Look look =
        launch_ui::look(launch_ui::Button::Launcher, m_launcherRunning);
    applyLook(look, m_actLaunchSteamLauncher, m_launcherBtn,
              QStringLiteral("toolbar_launch_launcher"), true);
    applyLook(look, m_actLaunchLauncher, m_launchLauncherBtn,
              QStringLiteral("toolbar_launch_launcher"), true);
}

void MainWindow::updateScriptHookAction()
{
    if (!m_actStartScriptHook || !m_deployFlow || !m_tbCustom) return;
    m_actStartScriptHook->setProperty("nerev_profile_visible",
                                      !m_deployFlow->scriptHookLauncherPath().isEmpty());
    m_tbCustom->applyVisibility(m_actStartScriptHook);
}

void MainWindow::scheduleCheckButtonRefresh()
{
    if (m_checkButtonTimer) m_checkButtonTimer->start();
}

void MainWindow::updateCheckUpdatesButton()
{
    if (!m_actCheckUpdates) return;
    // Three faces, not two. A running check has cleared the marks it is about
    // to set again, so its count means nothing until it is done - but saying
    // "Check Updates" while it runs invited a second click, and a second click
    // ran a second full scan. It says what it is doing instead.
    const bool checking  = m_checksRunning > 0;
    const int  n = checking ? 0 : int(m_model.pendingUpdateRows().size());
    const bool updateAll = n > 0;
    if (updateAll != m_updateAllMode) {
        m_updateAllMode = updateAll;
        if (updateAll) m_updateAllSinceMs = QDateTime::currentMSecsSinceEpoch();
        if (m_checkUpdatesBtn)
            m_checkUpdatesBtn->setStyleSheet(checkUpdatesButtonStyle(updateAll));
    }
    // QAction ignores a text or tooltip it already has.
    if (checking) {
        m_actCheckUpdates->setText(T("toolbar_check_updates_running")
                                       .arg(m_checkDone).arg(m_checkTotal));
        m_actCheckUpdates->setToolTip(T("toolbar_check_updates_running_tip")
                                          .arg(m_checkTotal));
    } else if (updateAll) {
        m_actCheckUpdates->setText(T("toolbar_update_all").arg(n));
        m_actCheckUpdates->setToolTip(T("toolbar_update_all_tip").arg(n));
    } else {
        m_actCheckUpdates->setText(T("toolbar_check_updates"));
        m_actCheckUpdates->setToolTip(QString());
    }
}

// The authored colour when it reads on `surface`, else lightened with its hue
// kept. The bar is WCAG's 4.5:1 for body text: this is 9-10 pt, and the 3:1
// the (bold, enlarged) separator labels use leaves a green on #353535 legible
// but muted. The greens, blues, browns and purples on the bar were all
// authored against a light surface and most are unreadable on the dark
// palette's #353535 as they are.
static QString readableTextColour(const QColor &hue, const QColor &surface)
{
    const QColor c =
        color_contrast::lightenedToRead(hue, surface, color_contrast::kBodyTextRatio);
    return (c.isValid() ? c : hue).name();
}

void MainWindow::tintText(QWidget *w, const QColor &hue, const QString &qss)
{
    if (!w) return;
    // A widget whose colour changes with its state (the LODs button) comes
    // back here; one entry per widget, or a theme swap would re-apply every
    // colour it ever had and the list would grow for as long as the window
    // is open.
    for (TintedText &t : m_tintedText)
        if (t.widget == w) {
            t.hue = hue;
            t.qss = qss;
            w->setStyleSheet(qss.arg(readableTextColour(
                hue, theme::windowBackground(Settings::uiDarkMode()))));
            return;
        }
    m_tintedText.append({w, hue, qss});
    w->setStyleSheet(qss.arg(
        readableTextColour(hue, theme::windowBackground(Settings::uiDarkMode()))));
}

void MainWindow::restyleToolbarTextButtons()
{
    // Transparent toolbar widgets (Profile label+picker, theme toggle) sit on
    // the window surface and need contrasting text. Two traps:
    //  1. A QSS `palette(window-text)` expr is cached once, not re-resolved on
    //     a global QStyle swap, so it goes stale.
    //  2. qApp/this->palette() right after theme::applyTheme() is still stale -
    //     setPalette() propagates via events, not synchronously, so during
    //     onToggleTheme() the live palette is the previous theme's. That left
    //     light-grey text on the light toolbar going dark->light.
    // Derive colour from background darkness via theme:: (reads the captured
    // default palette, not the live one). Keying off the real background, not
    // the dark-mode flag, also fixes dark-on-dark when "light mode" runs on a
    // dark desktop theme (Breeze Dark).
    const bool bgDark = theme::backgroundIsDark(Settings::uiDarkMode());
    const QString txt = bgDark ? QStringLiteral("#dcdcdc") : QStringLiteral("#1a1a1a");
    const QString mid = bgDark ? QStringLiteral("#5a5a5a") : QStringLiteral("#888888");

    if (m_profileLbl)
        m_profileLbl->setStyleSheet(QStringLiteral(
            "QLabel {"
            "  color: %1;"
            "  padding: 0 6px 0 8px;"
            "  font-size: 9pt;"
            "  font-weight: bold;"
            "}").arg(txt));

    if (m_profileBtn)
        m_profileBtn->setStyleSheet(QStringLiteral(
            "QToolButton {"
            "  font-weight: bold;"
            "  padding: 3px 10px 3px 8px;"
            "  border: 1px solid #555;"
            "  border-radius: 4px;"
            "  background: transparent;"
            "  color: %1;"
            "}"
            "QToolButton:hover  { background: rgba(127,127,127,0.18); }"
            "QToolButton:pressed{ background: rgba(0,0,0,0.22); }"
            "QToolButton::menu-indicator { image: none; }").arg(txt));

    // margin, on top of padding: QToolBar adds no gap of its own between items
    // (measured 0px under Breeze, 1px under Fusion), so the breathing room
    // between the borderless buttons - Good States, Forbidden Mods, Restore
    // Backup - is really their own 8px horizontal padding reading as
    // whitespace. These two are bordered, so the same non-gap reads as two
    // boxes welded together. A stylesheet margin is painted INSIDE the widget
    // rect, so 4px a side insets the borders and puts a matching gap back
    // without moving anything else on the toolbar.
    const QString toggleStyle = QStringLiteral(
        "QToolButton {"
        "  padding: 3px 8px;"
        "  margin: 0px 4px;"
        "  border: 1px solid %1;"
        "  border-radius: 4px;"
        "  color: %2;"
        "}"
        "QToolButton:hover { background: rgba(127,127,127,0.18); }").arg(mid, txt);
    if (m_themeBtn)            m_themeBtn->setStyleSheet(toggleStyle);
    if (m_conflictNoticesBtn)  m_conflictNoticesBtn->setStyleSheet(toggleStyle);
    if (m_untranslatedBtn)     m_untranslatedBtn->setStyleSheet(toggleStyle);

    // The coloured text: each was styled once when it was built, so a theme
    // switch left dark green, purple and red on a dark surface until restart.
    const QColor surface = theme::windowBackground(Settings::uiDarkMode());
    for (const TintedText &tt : std::as_const(m_tintedText))
        if (tt.widget)
            tt.widget->setStyleSheet(tt.qss.arg(readableTextColour(tt.hue, surface)));

    // The Start buttons are in that list, so a theme switch mid-launch would
    // have put the green back under the word "Running". Re-apply it here
    // rather than calling the refresher, which would recurse.
    if (m_launchRunning) {
        const launch_ui::Look look = launch_ui::look(true);
        if (m_launchBtn)       m_launchBtn->setStyleSheet(look.qss);
        if (m_launchOpenMWBtn) m_launchOpenMWBtn->setStyleSheet(look.qss);
    }
}

void MainWindow::setupCentralWidget()
{
    // The list on screen is a view of m_model: the rows live there, the view
    // paints them through the delegate and reports the user's edits back.
    m_modList = new ModListView(this);
    m_modList->setModel(&m_model);
    connect(m_modList, &ModListView::localFilesDropped,
            this, &MainWindow::onLocalFilesDropped);
    connect(m_modList, &ModListView::webLinksDropped,
            this, &MainWindow::onWebLinksDropped);

    m_zoom = new ZoomController(m_modList, this);
    m_zoom->loadPrefs();
    m_undoStack = new UndoStack(&m_model, this);
    connect(m_undoStack, &UndoStack::requestCollapse,
            this, [this](ModRow sep) { collapseSection(sep, true); });
    connect(m_undoStack, &UndoStack::stateApplied,
            this, [this]() {
        // The list was rebuilt from scratch; any queued row is a stale index
        // pointing at whatever now occupies that position.
        m_pendingDisables.clear();
        updateModCount();
        saveModList();
        scheduleConflictScan();
    });
    connect(m_undoStack, &UndoStack::statusMessage,
            this, [this](const QString &msg, int ms) {
        statusBar()->showMessage(msg, ms);
    });
    // Parented to the viewport, not the window: it centres on the list the
    // scan is about, and stays put while the list scrolls underneath.
    m_translationOverlay = new ScanOverlay(m_modList->viewport());
    m_deployOverlay      = new ScanOverlay(m_modList->viewport());

    m_delegate = new ModListDelegate(m_modList);
    m_delegate->setConflictNoticesVisible(Settings::conflictNoticesVisible());
    m_delegate->setUntranslatedNoticesVisible(m_untranslatedNotices);
    m_modList->setItemDelegate(m_delegate);
    m_modList->setDragDropMode(QAbstractItemView::InternalMove);
    m_modList->setDefaultDropAction(Qt::MoveAction);
    m_modList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    // Rows are editable (F2 renames in place), so the triggers have to say
    // None explicitly: Qt's default is DoubleClicked | EditKeyPressed, and a
    // double-click already belongs to the edit dialog. F2 and the context
    // menu call edit(index), which opens an editor whatever the triggers say.
    m_modList->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_modList->setContextMenuPolicy(Qt::CustomContextMenu);
    m_modList->setSpacing(1);
    m_modList->setAlternatingRowColors(true);
    m_modList->setUniformItemSizes(false);

    connect(m_modList, &ModListView::customContextMenuRequested,
            this, &MainWindow::onContextMenu);
    connect(m_modList, &ModListView::itemDoubleClicked,
            this, &MainWindow::onItemDoubleClicked);
    connect(m_modList, &ModListView::currentItemChanged,
            this, &MainWindow::onCurrentModChanged);

    connect(m_delegate, &ModListDelegate::renameCommitted, this,
            [this](const QModelIndex &idx, const QString &text) {
        applyRowRename(m_modList->itemFromIndex(idx), text);
    });

    connect(m_delegate, &ModListDelegate::separatorCollapseToggleClicked, this,
            [this](const QModelIndex &idx){
        ModRow sep = m_modList->item(idx.row());
        if (!sep) return;
        m_undoStack->pushUndo();
        collapseSection(sep, !sep->data(ModRole::Collapsed).toBool());
        scheduleSaveModList();   // debounced - rapid collapse/expand coalesces
    });

    // Green update-triangle: mod already installed once, so skip the first-
    // install dep check (it popped "Possible Missing Requirements" on every
    // update) and go straight to the Nexus file picker + download. Forbidden
    // check and reinstall confirm are also redundant here.
    connect(m_delegate, &ModListDelegate::updateArrowClicked, this,
            [this](const QModelIndex &idx){
        ModRow item = m_modList->item(idx.row());
        if (!item) return;
        // The arrow stays painted while the update it started is under way;
        // a second click would queue the row twice.
        if (mod_row::isInstalling(item)) return;

        if (m_apiKey.isEmpty()) {
            ui::info(this, T("nxm_api_key_required_title"), T("nxm_api_key_required_body"));
            onSetApiKey();
            if (m_apiKey.isEmpty()) return;
        }

        const QString nexusUrl = item->data(ModRole::NexusUrl).toString();
        const auto ref = parseNexusModUrl(nexusUrl);
        if (!ref) {
            ui::warn(this, T("nexus_api_error_title"), T("install_invalid_url"));
            return;
        }
        const QString game  = ref->game;
        const int     modId = ref->modId;

        QString name = item->data(ModRole::CustomName).toString();
        if (name.isEmpty()) name = item->text();
        if (!ui::confirm(this, T("update_mod_title"),
                T("update_mod_body").arg(name)))
            return;

        prepareItemForInstall(item);
        fetchModFiles(game, modId, item);
    });

    connect(m_delegate, &ModListDelegate::favoriteToggleClicked, this,
            [this](const QModelIndex &idx){
        ModRow item = m_modList->item(idx.row());
        if (!item) return;
        m_undoStack->pushUndo();
        bool isFav = item->data(ModRole::IsFavorite).toBool();
        item->setData(ModRole::IsFavorite, !isFav);
        m_modList->update(idx);
        scheduleSaveModList();   // debounced - rapid star toggles coalesce
    });

    connect(m_delegate, &ModListDelegate::videoReviewClicked, this,
            [](const QString &url){
        if (!url.isEmpty())
            QDesktopServices::openUrl(QUrl(url));
    });
    connect(m_delegate, &ModListDelegate::supersededMarkClicked, this,
            [](const QString &url){
        if (!url.isEmpty())
            QDesktopServices::openUrl(QUrl(url));
    });

    // Enable hover-state delivery so the star shows up on mouse-over
    m_modList->viewport()->setAttribute(Qt::WA_Hover, true);
    m_modList->setMouseTracking(true);
    m_modList->viewport()->setMouseTracking(true);

    // Push undo state before a reorder, then save afterwards. The view reports
    // every reorder as one pair, however many rows a drag moves.
    const auto beforeReorder = [this]() {
        if (!m_undoStack->isApplyingState()) m_undoStack->pushUndo();
    };
    const auto afterReorder = [this](const QList<ModRow> &moved) {
        // A drag-drop reorder commits the current display as the saved order,
        // ending any temporary view sort.
        dropViewSortKeepingOrder();
        revealMovedRows(moved);
        // Debounced - a multi-row drag fires N rowsMoved signals; coalescing
        // them into one saveModList avoids N redundant writes on the save queue.
        scheduleSaveModList();
        scheduleConflictScan();
    };
    connect(m_modList, &ModListView::aboutToReorderRows, this, beforeReorder);
    connect(m_modList, &ModListView::rowsReordered, this, afterReorder);

    m_modList->viewport()->installEventFilter(this);
    m_modList->installEventFilter(this);

    m_columnHeader->attachListWidget(m_modList);
    connect(m_columnHeader, &ColumnHeader::visibilityChanged,
            this, [this](const ColVisibility &cv) {
        m_delegate->setColVisibility(cv);
        m_modList->viewport()->update();
    });

    // The two sort buttons live here: their clicked signals route to MainWindow
    // sort slots, which also update the button text on direction toggle.
    // ColumnHeader splices them into the layout.
    m_dateSortBtn = new QPushButton(T("col_date_added_asc"), m_columnHeader->widget());
    m_dateSortBtn->setFlat(true);
    tintText(m_dateSortBtn, QColor(QStringLiteral("#888888")),
             QStringLiteral("font-weight: bold; color: %1; font-size: 9pt;"
                            "text-align: left; padding: 0; border: none;"));
    m_dateSortBtn->setCursor(Qt::PointingHandCursor);
    connect(m_dateSortBtn, &QPushButton::clicked, this, &MainWindow::onSortByDate);
    m_columnHeader->setDateSortButton(m_dateSortBtn);

    m_sizeSortBtn = new QPushButton(T("col_size_desc"), m_columnHeader->widget());
    m_sizeSortBtn->setFlat(true);
    tintText(m_sizeSortBtn, QColor(QStringLiteral("#888888")),
             QStringLiteral("font-weight: bold; color: %1; font-size: 9pt;"
                            "text-align: left; padding: 0; border: none;"));
    m_sizeSortBtn->setCursor(Qt::PointingHandCursor);
    connect(m_sizeSortBtn, &QPushButton::clicked, this, &MainWindow::onSortBySize);
    m_columnHeader->setSizeSortButton(m_sizeSortBtn);

    m_columnHeader->apply();

    m_notify = new NotifyBanner(this);
    connect(m_notify, &NotifyBanner::statusMessage,
            this, [this](const QString &msg, int ms) {
        statusBar()->showMessage(msg, ms);
    });
    // Two different sticky banners now, so the click has to know which one is
    // up: the deploy hint runs the deploy, everything else restores the saved
    // order (the "temporary view sort" banner).
    connect(m_notify, &NotifyBanner::stickyClicked, this, [this] {
        switch (m_stickyKind) {
        case StickyKind::DeployHint:
            m_stickyKind = StickyKind::ViewSort;
            m_deployFlow->onDeployBethesda();
            m_deployFlow->updateDeployHint();      // clears the banner once it has landed
            return;
        case StickyKind::CaughtDownload: {
            const QString path = m_caughtDownload;
            m_stickyKind = StickyKind::ViewSort;
            m_caughtDownload.clear();
            if (!path.isEmpty()) onDownloadCaught(path);
            return;
        }
        case StickyKind::ListMissing:
            // Import takes a Nerevarine modlist.txt and, when its mod paths
            // point somewhere that does not exist here, offers to repoint
            // them - which is the other half of recovering a moved install.
            m_stickyKind = StickyKind::ViewSort;
            m_importFlow->onImportModList();
            return;
        case StickyKind::ViewSort:
            break;
        }
        resetToSavedOrder();
    });

    m_filterBar = new FilterBar(m_modList, this);

    auto *container  = new QWidget(this);
    auto *vbox       = new QVBoxLayout(container);
    vbox->setContentsMargins(0, 0, 0, 0);
    vbox->setSpacing(0);
    vbox->addWidget(m_columnHeader->widget());
    vbox->addWidget(m_notify->widget());
    vbox->addWidget(m_modList);
    vbox->addWidget(m_filterBar->widget());
    setCentralWidget(container);

    // Mod count label - permanent widget on the right of the status bar
    m_modCountLabel = new QLabel(this);
    tintText(m_modCountLabel, QColor(QStringLiteral("#888888")),
             QStringLiteral("color: %1; padding: 0 10px;"));
    statusBar()->addPermanentWidget(m_modCountLabel);

    // Update count whenever a checkbox is toggled; also re-scan conflicts (enabled set changed)
    connect(m_modList, &ModListView::itemChanged, this, [this](ModRow item) {
        if (mod_row::isMod(item)) {
            updateModCount();
            updateSectionCounts();
            scheduleConflictScan();
        }
    });

    // Someone just turned a mod off. Queue it; the check runs on the next
    // turn of the event loop (see m_depWarnTimer) so no dialog is ever exec'd
    // from inside setData, and a bulk section toggle asks once instead of
    // once per row.
    //
    // A write of the check state itself, to Unchecked: that is what bounds
    // this to the three real disable paths - every other live-row
    // setCheckState in the app sets Checked, and every path that unchecks -
    // loading, importing, undo - does it before addItem, which emits nothing.
    // Hooked on any change to a row that was off, it asked "disable these
    // too?" about a mod switched off long ago, whenever an update check
    // marked it or an update of it landed.
    connect(&m_model, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &tl, const QModelIndex &br, const QList<int> &roles) {
        if (!roles.contains(Qt::CheckStateRole)
            || (m_undoStack && m_undoStack->isApplyingState()))
            return;
        bool anyMod = false;
        for (int r = tl.row(); r <= br.row(); ++r) {
            ModRow item = m_modList->item(r);
            if (!mod_row::isMod(item)) continue;
            anyMod = true;
            if (item->checkState() == Qt::Unchecked && !m_depWarnSuspended && m_depWarnTimer) {
                m_pendingDisables.append(QPersistentModelIndex(m_modList->indexFromItem(item)));
                m_depWarnTimer->start();
            }
        }
        // Direct checkbox toggles in the view don't go through applyCheckState(),
        // so nothing else saved the change or refreshed missing-dependency marks.
        // Bulk paths call saveModList() immediately after, which stops this
        // debounce timer so they never double-save.
        if (anyMod) scheduleSaveModList();
    });

    // Apply saved zoom once the widget exists
    QTimer::singleShot(0, this, [this]() { m_zoom->applyZoom(m_zoom->current()); });
}

void MainWindow::onModlistSummary()
{
    // Aggregate sizes (refresh first so newly-installed mods get measured).
    m_scans->scheduleSizeScan();

    const QList<ModEntry> entries = snapshotEntriesForPersist();

    // The counting/formatting lives in modlist_summary (Qt Core only, unit
    // tested) and the rendering in modlist_summary_dialog; this slot only
    // gathers.  ScanCoordinator::sizeOf checks its cache before falling back to
    // a synchronous walk - and that fallback stats every file in every mod
    // folder, which on a real list is 30 GiB and MEASURED AT 5.2 SECONDS with a
    // warm page cache. The async size scan usually gets there first, but it is
    // debounced and takes about as long, so clicking this button in the first
    // seconds after launch - or after installing something - froze the window
    // for the whole walk.
    //
    // So the gather runs on a worker behind the same cancellable progress
    // dialog onTranslateMod uses. sizeOf is safe to call off-thread: its cache
    // is mutex-guarded and computeDirSize touches nothing else. `entries` is a
    // value snapshot; m_scans outlives the wait because exec() below is modal
    // and waitForFinished follows it.
    modlist_summary::View view;
    {
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        QProgressDialog progress(T("summary_measuring"), T("summary_measuring_cancel"),
                                 0, 0, this);
        progress.setWindowTitle(T("summary_title"));
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(150);   // a warm cache never shows it
        progress.setAutoClose(false);
        progress.setAutoReset(false);

        ScanCoordinator *scans = m_scans;
        QFutureWatcher<modlist_summary::Stats> watcher;
        connect(&watcher, &QFutureWatcherBase::finished,
                &progress, &QProgressDialog::accept);
        connect(&progress, &QProgressDialog::canceled, &progress,
                [cancel] { cancel->store(true); });

        watcher.setFuture(QtConcurrent::run([entries, scans, cancel] {
            return modlist_summary::computeStats(
                entries, [scans, cancel](const QString &modPath) -> qint64 {
                    // A cancelled gather stops measuring and lets the rows it
                    // has not reached count as unknown - computeStats already
                    // keeps those out of the byte totals without losing them
                    // from the counts.
                    if (cancel->load()) return -1;
                    return scans->sizeOf(modPath);
                });
        }));
        progress.exec();
        watcher.waitForFinished();
        if (cancel->load()) return;
        view.stats = watcher.result();
    }
    view.outsideCount = modlist_summary::countOutsideModsDir(entries, m_modsDir);

    view.profileName = currentProfile().displayName;
    view.modsDir     = m_modsDir;
#ifdef Q_OS_WIN
    view.platform  = QStringLiteral("Windows");
#else
    view.platform  = QStringLiteral("Linux");
#endif
    view.openmwCfg = openmw_paths::configFile(QStringLiteral("openmw.cfg"));

    const QString openmwPath = openmw_paths::locateBinary(m_openmwPath);
    view.openmwBinary = openmwPath.isEmpty() ? T("summary_openmw_not_found")
                                             : openmwPath;

    modlist_summary::showDialog(this, view,
        [this] { m_libraryFlow->onMoveModsDir(); },
        [this] { m_libraryFlow->onConsolidateModsIntoActiveProfile(); });
}



// Diagnostic bundle. Zips the modlist + load-order files, openmw.cfg, the tail
// of OpenMW.log, and a system summary into one nerev_diagnostics_<timestamp>.zip
// to attach to a bug report. Saves the manual log-paste/cfg-share dance. Local
// only - no network, no upload.
void MainWindow::onCreateDiagnosticBundle()
{
    // Pick the output zip path.  Default to ~/Desktop/<file> when the
    // user has a Desktop dir, otherwise their home; QFileDialog falls
    // back to the OS default if neither exists.
    const QString stamp = QDateTime::currentDateTime().toString(
        QStringLiteral("yyyyMMdd_HHmmss"));
    const QString defaultName = QStringLiteral("nerev_diagnostics_") + stamp +
                                QStringLiteral(".zip");
    QString defaultDir = QStandardPaths::writableLocation(
                             QStandardPaths::DesktopLocation);
    if (defaultDir.isEmpty() || !QDir(defaultDir).exists())
        defaultDir = QDir::homePath();

    const QString outZip = QFileDialog::getSaveFileName(
        this, T(Tk::diag_bundle_save_title),
        defaultDir + QLatin1Char('/') + defaultName,
        T(Tk::diag_bundle_filter));
    if (outZip.isEmpty()) return;

    // Stage everything in a temp dir so the final 7z run takes a single
    // tree.  QTemporaryDir auto-cleans on scope exit, even on early return.
    QTemporaryDir staging;
    staging.setAutoRemove(true);
    if (!staging.isValid()) {
        ui::warn(this, T(Tk::diag_bundle_title), T(Tk::diag_bundle_err_tmp).arg(staging.errorString()));
        return;
    }
    const QDir stageDir(staging.path());
    const QString reportRoot = stageDir.filePath(QStringLiteral("nerev_diagnostics"));
    QDir().mkpath(reportRoot);

    // -- Copy modlist + load-order files ---
    auto copyIfExists = [&](const QString &src, const QString &destName) {
        if (src.isEmpty() || !QFileInfo::exists(src)) return false;
        return QFile::copy(src, QDir(reportRoot).filePath(destName));
    };
    const bool gotModlist  = copyIfExists(modlistPath(),
                                          QFileInfo(modlistPath()).fileName());
    const bool gotLoadOrd  = copyIfExists(loadOrderPath(),
                                          QFileInfo(loadOrderPath()).fileName());

    // -- Copy openmw.cfg ---
    const QString openmwCfg = openmw_paths::configFile(QStringLiteral("openmw.cfg"));
    const bool gotCfg = copyIfExists(openmwCfg, QStringLiteral("openmw.cfg"));

    // -- Tail OpenMW.log so the bundle stays manageable on multi-MB logs ---
    const QString openmwLog = openmw_paths::configFile(QStringLiteral("openmw.log"));
    bool gotLog = false;
    if (QFileInfo::exists(openmwLog)) {
        QFile in(openmwLog);
        if (in.open(QIODevice::ReadOnly)) {
            constexpr qint64 kTailBytes = 512 * 1024;  // last 512 KB
            const qint64 sz = in.size();
            const qint64 from = sz > kTailBytes ? sz - kTailBytes : 0;
            in.seek(from);
            const QByteArray tail = in.readAll();
            QFile out(QDir(reportRoot).filePath(QStringLiteral("openmw.log.tail")));
            if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                if (from > 0) {
                    out.write("[truncated to last 512 KB of " +
                              QByteArray::number(sz) + " bytes]\n");
                }
                out.write(tail);
                gotLog = true;
            }
        }
    }

    // -- System summary ---
    QString sysOut;
    QTextStream s(&sysOut);
    s << "Nerevarine Organizer - Diagnostic Bundle\n";
    s << "Generated: " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n\n";
    s << "App version       : " << QCoreApplication::applicationVersion() << "\n";
    s << "Qt build          : " << QT_VERSION_STR << " (runtime " << qVersion() << ")\n";
    s << "Compiler ABI      : " << QSysInfo::buildAbi() << "\n";
    s << "CPU arch          : " << QSysInfo::currentCpuArchitecture() << "\n";
    s << "Kernel            : " << QSysInfo::kernelType() << " "
                                << QSysInfo::kernelVersion() << "\n";
    s << "Product           : " << QSysInfo::prettyProductName() << "\n";
    s << "Product type      : " << QSysInfo::productType()
                                << " " << QSysInfo::productVersion() << "\n";
    s << "Hostname          : " << QSysInfo::machineHostName() << "\n";
#ifdef Q_OS_LINUX
    // Distro: read /etc/os-release verbatim - small, always present on
    // systemd distros, and includes PRETTY_NAME / VERSION_ID / ID etc.
    {
        QFile osrel(QStringLiteral("/etc/os-release"));
        if (osrel.open(QIODevice::ReadOnly | QIODevice::Text)) {
            s << "\n[/etc/os-release]\n"
              << QString::fromUtf8(osrel.readAll()).trimmed() << "\n";
        }
        // Live driver hints - lspci is usually present and surfaces both
        // the GPU vendor and the kernel module name (nvidia / nouveau /
        // amdgpu / i915).  Suppress stderr so a missing tool doesn't
        // contaminate the bundle.
        QProcess p;
        subprocess::applyEnv(p);
        p.start(QStringLiteral("lspci"), {QStringLiteral("-nnk")});
        if (p.waitForFinished(2000)) {
            const QString txt = QString::fromUtf8(p.readAllStandardOutput());
            QStringList vga;
            for (const QString &line : txt.split('\n')) {
                if (line.contains(QStringLiteral("VGA"), Qt::CaseInsensitive) ||
                    line.contains(QStringLiteral("3D"), Qt::CaseInsensitive)  ||
                    line.contains(QStringLiteral("Display"), Qt::CaseInsensitive))
                    vga << line;
            }
            if (!vga.isEmpty()) {
                s << "\n[GPU (lspci)]\n" << vga.join('\n') << "\n";
            }
        }
        // glxinfo if installed - "OpenGL renderer" / "OpenGL version" is
        // exactly what most OpenMW troubleshooting needs.
        QProcess g;
        subprocess::applyEnv(g);
        g.start(QStringLiteral("glxinfo"), {QStringLiteral("-B")});
        if (g.waitForFinished(2500)) {
            const QString txt = QString::fromUtf8(g.readAllStandardOutput());
            QStringList rel;
            for (const QString &line : txt.split('\n')) {
                if (line.startsWith(QStringLiteral("OpenGL"))     ||
                    line.startsWith(QStringLiteral("direct render"))||
                    line.startsWith(QStringLiteral("Vendor"))     ||
                    line.startsWith(QStringLiteral("Device")))
                    rel << line.trimmed();
            }
            if (!rel.isEmpty()) {
                s << "\n[glxinfo -B]\n" << rel.join('\n') << "\n";
            }
        }
        QFile nv(QStringLiteral("/sys/module/nvidia/version"));
        if (nv.exists() && nv.open(QIODevice::ReadOnly | QIODevice::Text)) {
            s << "\n[NVIDIA driver]\n"
              << QString::fromUtf8(nv.readAll()).trimmed() << "\n";
        }
    }
#endif
    // -- App state summary --
    s << "\n[Active profile]\n";
    if (m_profiles && !m_profiles->isEmpty()) {
        const GameProfile &gp = m_profiles->current();
        s << "Game id           : " << gp.id << "\n";
        s << "Display name      : " << gp.displayName << "\n";
        s << "Modlist profile   : " << gp.activeModlist().name << "\n";
        s << "Mods dir          : " << m_modsDir << "\n";
        s << "OpenMW path       : " << m_openmwPath << "\n";
        s << "Launcher path     : " << m_openmwLauncherPath << "\n";
    } else {
        s << "(no profile loaded)\n";
    }
    s << "\n[Modlist counters]\n";
    int modCount = 0, sepCount = 0, enabled = 0, installing = 0;
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &it = modRows.at(i);
        if (it.isSeparator()) {
            ++sepCount;
            continue;
        }
        ++modCount;
        if (it.checked) ++enabled;
        if (it.isInstalling()) ++installing;
    }
    s << "Mods              : " << modCount << "\n";
    s << "Enabled           : " << enabled << "\n";
    s << "Separators        : " << sepCount << "\n";
    s << "In-flight installs: " << installing << "\n";
    s << "Load-order length : " << loadOrderRef().size() << "\n";

    s << "\n[Files included]\n";
    s << "modlist           : " << (gotModlist ? "yes" : "no") << "\n";
    s << "load order        : " << (gotLoadOrd ? "yes" : "no") << "\n";
    s << "openmw.cfg        : " << (gotCfg ? "yes" : "no") << "\n";
    s << "openmw.log (tail) : " << (gotLog ? "yes" : "no") << "\n";

    {
        QFile sf(QDir(reportRoot).filePath(QStringLiteral("system_summary.txt")));
        if (sf.open(QIODevice::WriteOnly | QIODevice::Truncate))
            sf.write(sysOut.toUtf8());
    }

    // -- Bundle into a zip via 7z (already a runtime dep for extraction) --
    // Remove an existing target so 7z doesn't try to update-merge into it.
    if (QFileInfo::exists(outZip)) QFile::remove(outZip);
    QProcess zip;
    subprocess::applyEnv(zip);
    zip.setWorkingDirectory(stageDir.absolutePath());
    zip.start(QStringLiteral("7z"),
              {QStringLiteral("a"), QStringLiteral("-tzip"),
               outZip, QStringLiteral("nerev_diagnostics")});
    if (!zip.waitForStarted(3000)) {
        ui::warn(this, T(Tk::diag_bundle_title), T(Tk::diag_bundle_err_no_7z));
        return;
    }
    if (!zip.waitForFinished(60000) || zip.exitCode() != 0) {
        const QString stderr_ = QString::fromUtf8(zip.readAllStandardError());
        ui::warn(this, T(Tk::diag_bundle_title), T(Tk::diag_bundle_err_7z_failed).arg(zip.exitCode()).arg(stderr_));
        return;
    }

    statusBar()->showMessage(
        T(Tk::diag_bundle_status_done).arg(QFileInfo(outZip).fileName()), 6000);

    // Reveal in the file manager so the user can attach it without
    // leaving the app. openUrl on a directory pops the file manager;
    // openUrl on the file would open it in an archive viewer instead.
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(outZip).absolutePath()));
}

void MainWindow::onInspectOpenMWSetup()
{
    // Force a fresh rewrite of openmw.cfg before we report what we wrote, so
    // the user sees the actual current state rather than a stale one.
    syncGameConfig();

    if (m_profiles->isEmpty() || currentProfile().id != "morrowind") {
        ui::info(this, T("openmw_inspect_title"), T("openmw_inspect_not_morrowind"));
        return;
    }

    static const QStringList contentExts{".esp", ".esm", ".omwaddon", ".omwscripts"};

    QString report;
    int totalMods    = 0;
    int enabledMods  = 0;
    int dataFolders  = 0;
    int contentFiles = 0;
    QStringList mastersSeen;     // for quick grep in the dialog
    QStringList emptyInstalls;   // mods marked installed but with no plugins
    // Collisions are only meaningful between mods that actually get their
    // data= emitted - i.e. enabled+installed - because a disabled mod's
    // plugins never reach openmw.cfg.  Build the collision input in the
    // same walk so we don't double-scan the modlist.
    QList<openmw::CollisionInput> collisionInput;
    QList<openmw::AssetCaseInput> assetCaseInput;
    // modlist-sync-guard: every installed mod's modPath is a candidate
    // for a portability check against m_modsDir, not just enabled ones -
    // a disabled mod with a machine-specific path will still break when
    // the user re-enables it on another host.
    QList<openmw::SyncGuardInput> syncGuardInput;

    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &item = modRows.at(i);
        if (!item.isMod()) continue;
        if (!item.isInstalled()) continue;
        ++totalMods;
        const bool enabled = item.checked;
        if (enabled) ++enabledMods;

        QString name = item.customName;
        if (name.isEmpty()) name = item.displayName;
        QString modPath = item.modPath;

        // Record every installed mod (enabled or not) for the sync-guard -
        // a disabled row with a broken path still matters next time it's
        // toggled on.
        syncGuardInput << openmw::SyncGuardInput{name, modPath};

        const auto folders = collectDataFolders(modPath, contentExts);
        QString marker = enabled ? "[✓] " : "[ ] ";
        report += marker + name + "\n";
        report += "    path: " + modPath + "\n";

        if (folders.isEmpty()) {
            report += "    ⚠ NO .esp/.esm/.omwaddon found inside this folder.\n"
                      "       → The install may be incomplete. Re-install via FOMOD,\n"
                      "         or verify the folder has actual plugin files.\n";
            emptyInstalls << name;
        } else {
            for (const auto &p : folders) {
                ++dataFolders;
                report += "    data= " + p.first + "\n";
                for (const QString &f : p.second) {
                    ++contentFiles;
                    report += "        - " + f + "\n";
                    if (f.endsWith(".esm", Qt::CaseInsensitive))
                        mastersSeen << f;
                }
            }
            if (enabled) {
                openmw::CollisionInput ci;
                ci.modLabel   = name;
                ci.pluginDirs = folders;
                collisionInput << ci;

                // Asset case-collision: walk all files in each data root and
                // collect relative paths so the pure detector can find
                // case-variant duplicates (e.g. Player.lua + player.lua).
                for (const auto &p : folders) {
                    const QString &root = p.first;
                    const int rootLen = root.length() + 1;
                    QStringList relPaths;
                    QDirIterator dit(root, QDir::Files | QDir::NoDotAndDotDot,
                                     QDirIterator::Subdirectories);
                    while (dit.hasNext()) {
                        dit.next();
                        const QString rel = dit.filePath().mid(rootLen);
                        if (!rel.isEmpty()) relPaths << rel;
                    }
                    assetCaseInput << openmw::AssetCaseInput{name, root, relPaths};
                }
            }
        }
        report += "\n";
    }

    // Duplicate-plugin detection: VFS last-wins means if two mods both ship
    // Rocky_WG_Base_1.1.esp, only one loads and the user has no way to see
    // that the other two are shadowed.  Pinned by test_plugin_collisions.
    const openmw::PluginCollisionReport collisions =
        openmw::findPluginBasenameCollisions(collisionInput);
    if (!collisions.collisions.isEmpty()) {
        report += QString("\n%1\n").arg(T("openmw_inspect_collisions_header"));
        report += T("openmw_inspect_collisions_total")
                      .arg(collisions.collisions.size())
                      .arg(collisions.totalPluginsChecked) + "\n\n";
        for (const openmw::PluginCollision &c : collisions.collisions) {
            report += "  " + c.basename + "\n";
            for (const openmw::PluginCollisionProvider &p : c.providers) {
                report += QString("      ← %1  [%2]\n")
                              .arg(p.modLabel, p.dataRoot);
            }
        }
        report += "\n";
    }

    // Asset case-collision: on Linux, Player.lua and player.lua are two
    // distinct files; OpenMW loads both and one silently shadows the other.
    const openmw::AssetCollisionReport assetCaseReport =
        openmw::findAssetCaseCollisions(assetCaseInput);
    if (!assetCaseReport.mods.isEmpty()) {
        report += QString("\n%1\n").arg(T("openmw_inspect_asset_case_header"));
        report += T("openmw_inspect_asset_case_total")
                      .arg(assetCaseReport.mods.size())
                      .arg(assetCaseReport.totalFilesChecked) + "\n\n";
        for (const openmw::AssetCaseModReport &m : assetCaseReport.mods) {
            report += "  " + m.modLabel + "  [" + m.dataRoot + "]\n";
            for (const openmw::AssetCaseHit &h : m.hits) {
                for (const QString &s : h.spellings)
                    report += "      " + s + "\n";
                report += "      ^ same file, different casing\n";
            }
        }
        report += "\n";
    }

    // modlist-sync-guard: modlist_morrowind.txt is often committed to git and
    // synced between machines, so flag every modPath not under the mods dir.
    // Those resolve to nothing on the peer host and drop out of openmw.cfg.
    // m_modsDir is the sole root for now; could take a user list later.
    const openmw::ModlistSyncReport syncReport =
        openmw::findModlistPathDrift(syncGuardInput, { m_modsDir });
    if (!syncReport.driftEntries.isEmpty()) {
        report += QString("\n%1\n").arg(T("openmw_inspect_sync_guard_header"));
        report += T("openmw_inspect_sync_guard_canonical")
                      .arg(syncReport.canonicalRoots.join(", ")) + "\n";
        report += T("openmw_inspect_sync_guard_total")
                      .arg(syncReport.driftEntries.size())
                      .arg(syncReport.totalModsChecked) + "\n\n";
        for (const openmw::ModPathDrift &d : syncReport.driftEntries) {
            report += "  " + d.modLabel + "\n";
            report += QString("      path:   %1\n").arg(
                d.modPath.isEmpty() ? QStringLiteral("(empty)") : d.modPath);
            report += QString("      reason: %1\n").arg(d.reason);
        }
        report += "\n";
    }

    mastersSeen.removeDuplicates();
    mastersSeen.sort(Qt::CaseInsensitive);

    QString summary;
    summary += QString("Profile: %1\n").arg(currentProfile().displayName);
    summary += QString("openmw.cfg: %1\n")
                   .arg(openmw_paths::configFile(QStringLiteral("openmw.cfg")));
    summary += QString("Installed mods: %1 (%2 enabled)\n")
                   .arg(totalMods).arg(enabledMods);
    summary += QString("Data folders emitted: %1\n").arg(dataFolders);
    summary += QString("Content files total: %1\n").arg(contentFiles);
    summary += QString("Masters (.esm) found: %1\n")
                   .arg(mastersSeen.isEmpty() ? QStringLiteral("(none)")
                                               : mastersSeen.join(", "));
    if (!emptyInstalls.isEmpty()) {
        summary += "\n⚠ Mods marked INSTALLED but with NO plugins on disk:\n  "
                 + emptyInstalls.join("\n  ") + "\n";
    }

    ui::showMonospaceReport(this, T("openmw_inspect_title"), report, 720, 520, summary);
}

void MainWindow::onViewChangelog(ModRow item)
{
    if (!item) return;

    if (m_apiKey.isEmpty()) {
        ui::info(this, T("nxm_api_key_required_title"), T("nxm_api_key_required_body"));
        onSetApiKey();
        if (m_apiKey.isEmpty()) return;
    }

    const QString nexusUrl = item->data(ModRole::NexusUrl).toString();
    const auto ref = parseNexusModUrl(nexusUrl);
    if (!ref) return;
    const int     modId = ref->modId;
    const QString game  = ref->game;

    QString modName = item->data(ModRole::CustomName).toString();
    if (modName.isEmpty()) modName = item->text();

    // Show the dialog immediately with a loading placeholder; the network
    // reply populates it when it arrives.
    auto *dlg = new QDialog(this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowTitle(T("changelog_title").arg(modName));
    dlg->setMinimumSize(640, 500);
    dlg->resize(720, 580);

    auto *layout = new QVBoxLayout(dlg);
    auto *browser = new QTextBrowser(dlg);
    browser->setOpenExternalLinks(false);
    browser->setHtml(QStringLiteral("<p style='color:#999; padding:8px'>")
                     + T("changelog_loading") + "</p>");
    layout->addWidget(browser, 1);

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Close, dlg);
    connect(bb, &QDialogButtonBox::rejected, dlg, &QDialog::close);
    layout->addWidget(bb);

    // The connection is scoped to the dialog lifetime (dlg as context object),
    // so it is automatically disconnected when the user closes the dialog.
    // Filter by game+modId (not the row) so the check is safe even if the
    // row is deleted while the reply is in flight.
    connect(m_nexusCtl, &NexusController::changelogFetched, dlg,
            [browser, game, modId](const QUuid &,
                                   const QString &srcGame, int srcModId,
                                   const QList<NexusClient::ChangelogEntry> &entries) {
        if (srcGame != game || srcModId != modId) return;

        if (entries.isEmpty()) {
            browser->setHtml(QStringLiteral(
                "<p style='color:#999; padding:8px'>No changelog available.</p>"));
            return;
        }

        QString html = QStringLiteral(
            "<html><body style='font-family:sans-serif; margin:8px'>");
        for (const auto &e : entries) {
            html += QStringLiteral("<h3 style='color:#d4a017; margin-bottom:2px;"
                                   " margin-top:12px'>v")
                  + e.version.toHtmlEscaped() + "</h3><ul style='margin-top:2px'>";
            for (const QString &c : e.changes)
                html += "<li>" + c + "</li>";
            html += "</ul>";
        }
        html += "</body></html>";
        browser->setHtml(html);
    });

    dlg->show();
    m_nexusCtl->fetchChangelog(mod_row::rowId(item), game, modId);
}

void MainWindow::applyCurrentProfileToMirrors()
{
    const GameProfile &gp = m_profiles->current();
    m_modsDir            = gp.modsDir;
    if (m_downloadQueue) m_downloadQueue->setModsDir(m_modsDir);
    m_openmwPath         = gp.openmwPath;
    m_openmwLauncherPath = gp.openmwLauncherPath;
    QDir().mkpath(m_modsDir);
}

namespace {

// A row of the game dropdown and the names it answers to while you type.
// Carried so the filter can ask about the game rather than about the label,
// which has a build number or a "found on this machine" mark stuck on it.
struct GameMenuRow {
    QAction    *action = nullptr;
    QString     name;
    QString     id;
    QStringList aliases;
};

// How many games you have not added are offered at once before the rest are
// left to Manage games. A one-letter query must not push the bottom of the
// menu off the screen.
constexpr int kMaxAddRows = 10;

} // namespace

void MainWindow::updateGameButton()
{
    if (!m_gameBtn) return;

    // Never pull the menu out from under the user. The startup sweep lands a
    // second or two after the window, which is exactly when somebody opens
    // this to look for their game; the rebuild below deleted the open popup,
    // which closed in their face and left the button convinced a menu was
    // still showing, so every click after that did nothing (2026-12-05).
    // The rebuild waits until the popup has gone, then runs once.
    if (QMenu *open = m_gameBtn->menu(); open && open->isVisible()) {
        if (!m_gameMenuRebuildPending) {
            m_gameMenuRebuildPending = true;
            connect(open, &QMenu::aboutToHide, this, [this]() {
                QTimer::singleShot(0, this, [this]() {
                    m_gameMenuRebuildPending = false;
                    updateGameButton();
                });
            }, Qt::SingleShotConnection);
        }
        return;
    }

    // The user's games, in the user's order, and nothing else. This menu used
    // to be a catalogue of every supported game, sorted by what a background
    // sweep had found, and a click on one not yet added created its profile
    // on the spot - which is how a config ends up with Arcania and Mortal
    // Shell in it. Adding, removing and ordering now happen in one place, the
    // Manage games dialog (onManageGames), and the dropdown is what it says.
    const int     curIdx = m_profiles->currentIndex();
    const QString curId  = m_profiles->isEmpty() ? QString() : m_profiles->current().id;
    m_gameBtn->setText("  " + (m_profiles->isEmpty() ? T("games_none_added")
                                                      : m_profiles->current().displayName)
                       + "  ▾");

    // Games this machine has been looked at for and does not have are left
    // out - see game_visibility.h for the four things that stop that hiding
    // something it should not. They are still in the config, still in Manage
    // games, and come back by themselves if the game turns up again.
    const QSet<QString> hidden =
        game_visibility::hiddenIds(m_profiles->games(), m_gameDetect, curId);

    auto *menu = new QMenu(m_gameBtn);

    // Type to narrow, because a menu's own keyboard cannot: it jumps to an
    // entry STARTING with the letter, so k in a list with no K entry moved
    // nothing at all (2026-12-28). See menu_search.h for why the box never
    // takes focus.
    QLineEdit *search = menu_search::install(menu, T("games_menu_search"));

    QList<GameMenuRow> gameRows;
    for (int i = 0; i < m_profiles->size(); ++i) {
        const GameProfile &g = m_profiles->games()[i];
        if (hidden.contains(g.id)) continue;
        QString label = g.displayName;
        // The build number, for the editions only told apart by it (Skyrim SE
        // and AE): the last sweep's answer, when it has one.
        if (const GameAdapter *a = GameAdapterRegistry::find(g.id);
            a && a->editionNeedsRuntime()) {
            const game_detect::Result det = m_gameDetect.value(g.id);
            if (det.runtime.valid && det.editionMatches)
                label += QStringLiteral("   ") + det.runtime.shortString();
        }
        auto *act = menu->addAction(label);
        act->setCheckable(true);
        act->setChecked(i == curIdx);
        connect(act, &QAction::triggered, this, [this, i]() { switchToGame(i); });
        const GameAdapter *a = GameAdapterRegistry::find(g.id);
        gameRows.append({act, g.displayName, g.id,
                         a ? a->searchAliases() : QStringList{}});
    }
    QAction *noneRow = nullptr;
    if (m_profiles->isEmpty()) {
        noneRow = menu->addAction(T("games_none_added"));
        noneRow->setEnabled(false);
    }

    // The games you have NOT added, offered only to a query that names one.
    //
    // The dropdown stopped being a catalogue in 0.78 because a click on any
    // game in it created that game's profile, which is how a config fills up
    // with games nobody meant to add (game_visibility.h). That rule was about
    // accidents, and typing a game's name is not one: with the box empty not
    // one of these is visible and the menu is exactly what it was, and
    // picking one runs addAndDetectGame, the same flow Manage games and an
    // nxm:// link for an unconfigured game already use - find the install,
    // confirm it, pick a mods folder, then switch.
    //
    // Built here and hidden rather than created when the query arrives: this
    // function refuses to rebuild the menu while it is open, a few lines up,
    // and a filter that rebuilt it would be that same bug.
    QSet<QString> alreadyAdded;
    for (const GameProfile &g : m_profiles->games()) alreadyAdded.insert(g.id);
    QList<const GameAdapter *> addable;
    for (const GameAdapter *a : GameAdapterRegistry::all())
        if (!alreadyAdded.contains(a->id())) addable.append(a);
    // Found on this machine first, then by name: the order Manage games uses.
    std::stable_sort(addable.begin(), addable.end(),
                     [this](const GameAdapter *x, const GameAdapter *y) {
        const game_detect::Result dx = m_gameDetect.value(x->id());
        const game_detect::Result dy = m_gameDetect.value(y->id());
        const bool fx = dx.installed() && dx.detected();
        const bool fy = dy.installed() && dy.detected();
        if (fx != fy) return fx;
        return x->displayName().compare(y->displayName(), Qt::CaseInsensitive) < 0;
    });

    QAction *addSep = menu->addSeparator();
    addSep->setVisible(false);
    QList<GameMenuRow> addRows;
    for (const GameAdapter *a : std::as_const(addable)) {
        const game_detect::Result det = m_gameDetect.value(a->id());
        QString label = T("games_menu_add_one").arg(a->displayName());
        if (det.installed() && det.detected())
            label += QStringLiteral("   - ") + T("games_dialog_found");
        auto *act = menu->addAction(label);
        act->setVisible(false);
        const QString id = a->id(), name = a->displayName();
        connect(act, &QAction::triggered, this,
                [this, id, name]() { addAndDetectGame(id, name); });
        addRows.append({act, name, id, a->searchAliases()});
    }
    QAction *moreRow = menu->addAction(QString());
    moreRow->setEnabled(false);
    moreRow->setVisible(false);

    menu->addSeparator();
    menu->addAction(m_profiles->isEmpty() ? T("games_add") : T("games_manage"),
                    this, &MainWindow::onManageGames);

    // One place decides what every row does with what has been typed. The
    // games you have are matched on their own name and id; the ones you have
    // not also answer to their adapter's other names, which is what lets
    // "star wars" find a game labelled Knights of the Old Republic.
    connect(search, &QLineEdit::textChanged, menu,
            [menu, gameRows, addRows, addSep, moreRow, noneRow](const QString &q) {
        for (const GameMenuRow &r : gameRows)
            r.action->setVisible(
                game_visibility::matchesSearch(r.name, r.id, r.aliases, q));
        if (noneRow) noneRow->setVisible(q.trimmed().isEmpty());

        const bool asking = !q.trimmed().isEmpty();
        int shown = 0, matched = 0;
        for (const GameMenuRow &r : addRows) {
            const bool hit = asking &&
                game_visibility::matchesSearch(r.name, r.id, r.aliases, q);
            if (hit) ++matched;
            const bool show = hit && shown < kMaxAddRows;
            if (show) ++shown;
            r.action->setVisible(show);
        }
        addSep->setVisible(shown > 0);
        moreRow->setVisible(matched > shown);
        if (matched > shown)
            moreRow->setText(T("games_menu_add_more").arg(matched - shown));
        // Belt and braces: QMenu resizes itself when an action's visibility
        // changes, and a popup that did not would clip the rows it just
        // revealed.
        if (menu->isVisible()) menu->adjustSize();
    });

    // Replace the old menu (avoid memory leak)
    delete m_gameBtn->menu();
    m_gameBtn->setMenu(menu);

    // Show the right launch button(s) for the current game.  Per-game
    // flags (isMorrowind, hasLauncher) live on the game's GameAdapter
    // -- adding a new total conversion that hides the launcher button
    // is now an override on its adapter class, not a fresh string
    // compare here.  Falls back to "no adapter = treat as plain Steam
    // game" so unknown profile ids stay launchable.
    const GameAdapter *adapter = GameAdapterRegistry::find(curId);
    const bool isMorrowind = adapter && adapter->isMorrowind();
    const bool hasLauncher = !adapter || adapter->hasLauncher();
    auto setProfileVis = [this](QAction *a, bool v) {
        if (!a) return;
        a->setProperty("nerev_profile_visible", v);
        m_tbCustom->applyVisibility(a);
    };
    setProfileVis(m_actLaunchOpenMW,        isMorrowind);
    setProfileVis(m_actLaunchLauncher,      isMorrowind);
    setProfileVis(m_actLaunchGame,          !isMorrowind);
    setProfileVis(m_actLaunchSteamLauncher, !isMorrowind && hasLauncher);
    updateScriptHookAction();
    // Tune INI is a MENU action now, not a toolbar one, so it is not
    // registered with m_tbCustom and has no user-visibility property. Routing
    // it through setProfileVis would AND against an unset property and hide it
    // for good. Plain QAction API, like m_actMenuSortLoot above.
    //
    // Adapter data, not an id compare: Skyrim AE is the same engine and the
    // same SkyrimPrefs.ini, so a string match on SE's id hid it for that too.
    if (m_actTuneSkyrimIni)
        m_actTuneSkyrimIni->setVisible(adapter && !adapter->prefsIniName().isEmpty());
    setProfileVis(m_actSortLoot,            !lootGameFor(curId).isEmpty());
    setProfileVis(m_actGenerateLodsTb, lodWizardVisibleFor(curId));
    setProfileVis(m_actPGPatcherTb, pgPatcherVisibleFor(curId) && m_pgPatcherPresent);
    setProfileVis(m_actDeployTb, deployVisibleFor(curId));
    // Mods-menu twin of the toolbar LOOT action: not subject to the
    // user-visibility gate in m_tbCustom->applyVisibility(), so toggle it
    // with the plain QAction API.
    if (m_actMenuSortLoot)
        m_actMenuSortLoot->setVisible(!lootGameFor(curId).isEmpty());
    // The downloads watcher and its toggle: both are about games Nexus has no
    // mod-manager download for, so both follow the same adapter flag.
    if (m_actWatchDownloads)
        m_actWatchDownloads->setVisible(adapter && adapter->manualDownloadsOnly());
    // umo downloads Modding-OpenMW modlists and nothing else, so the import
    // is offered to OpenMW and to no other game.
    if (m_actImportUmo)
        m_actImportUmo->setVisible(adapter && adapter->isMorrowind());
    updateDownloadWatch();
    // Bethesda Data/ deployment: only for classified non-OpenMW titles
    // (those with a Data subdir).  Hidden for OpenMW/Morrowind.
    if (m_actDeployBethesda) {
        m_actDeployBethesda->setVisible(adapter && !adapter->dataSubdir().isEmpty());
        // Whether this one says "(experimental)" follows the game, not the
        // build: it is a claim about that adapter having met a real install.
        m_actDeployBethesda->setText(deployLabelFor(adapter));
    }
    if (m_actRepairDeployment)
        m_actRepairDeployment->setVisible(adapter && !adapter->dataSubdir().isEmpty());
    if (m_toolsMenu) m_toolsMenu->menuAction()->setVisible(toolsMenuVisibleFor(curId));
    if (m_actGenerateLods) m_actGenerateLods->setVisible(lodWizardVisibleFor(curId));
    if (m_actRunPGPatcher)
        m_actRunPGPatcher->setVisible(pgPatcherVisibleFor(curId) && m_pgPatcherPresent);
    if (m_actUndeployBethesda)
        m_actUndeployBethesda->setVisible(adapter && !adapter->dataSubdir().isEmpty());
    if (m_actInspectDeployment)
        m_actInspectDeployment->setVisible(adapter && !adapter->dataSubdir().isEmpty());
    // The Creations site serves Fallout 4, Skyrim and Starfield only.
    if (m_actAddFromBethesdaNet)
        m_actAddFromBethesdaNet->setVisible(adapter && !adapter->dataSubdir().isEmpty()
                                            && !creations::slugForProfile(curId).isEmpty());

    // Featured Modlists dropdown is parked behind a "Work in progress"
    // dialog (see setupToolbar). When the feature is revived, restore the
    // per-game menu build here - the old logic is intentionally preserved
    // in version control history.
}

// Ask the disk which games are here, on a worker, and repaint when it lands.
//
// Every locator this reaches is blocking and I/O heavy - libraryfolders.vdf,
// Heroic's library cache, a folder grid - against a library that can be a
// spinning disk where scan_cache.h measured a directory open at 103 ms. None
// of it may touch the UI thread, and none of it is allowed to delay the first
// paint either: the menu already has the last run's answer, read out of
// QSettings in the constructor.
//
// `announce` is the difference between the quiet startup refresh and the
// explicit "Rescan for installed games", which says what it found.
void MainWindow::runGameDetectSweep(bool announce)
{
    if (m_gameDetectRunning) return;
    m_gameDetectRunning = true;
    if (announce) statusBar()->showMessage(T("games_rescan_running"), 4000);

    async::guarded(this,
        [](MainWindow *) {
            // Worker thread. The adapters are immutable singletons and this
            // reads only the filesystem and QSettings, so nothing here
            // touches a widget or a plain member - async::guarded's contract.
            const game_detect::Roots roots = game_detect::gatherRoots();
            return game_detect::sweep(GameAdapterRegistry::all(), roots);
        },
        [announce](MainWindow *self, QHash<QString, game_detect::Result> results) {
            self->m_gameDetectRunning = false;
            self->m_gameDetectSwept   = true;
            self->m_gameDetect = results;
            game_detect::saveCache(results);
            self->updateGameButton();   // the edition suffix, if one changed
            emit self->gameDetectUpdated();
            if (!announce) return;
            int found = 0;
            for (auto it = results.constBegin(); it != results.constEnd(); ++it)
                if (it->installed()) ++found;
            self->statusBar()->showMessage(
                T("games_rescan_done").arg(found).arg(results.size()), 6000);
        });
}

void MainWindow::switchToGame(int idx)
{
    if (idx < 0 || idx >= m_profiles->size() || idx == m_profiles->currentIndex()) return;

    // Kill the banner first thing: it describes the game being left. "All mods
    // are up to date." lingering over another game's list is a claim about a
    // list that is no longer on screen, and it may well be false for the new
    // one. The view sort goes with it - the list below is rebuilt from disk in
    // saved order, so nothing is sorted any more (persistence keys off the
    // per-row stamps, not this flag, so clearing it cannot affect the save).
    if (m_notify) m_notify->dismiss();
    m_viewSortActive = false;

    saveModListForSwitch(); // persist this game's list; the rest is the new game's

    // Take in-flight install rows OUT of m_modList before the clear()
    // below destroys them - they live on in m_strandedInstalls so the
    // InstallController's pending signals still hit a valid pointer.
    strandInflightInstalls();

    m_profiles->setCurrentIndex(idx);
    applyCurrentProfileToMirrors();

    // Forbidden mods are per-game: rebind to the new game's list so the
    // manager and install-block stop showing the previous game's entries.
    reloadForbiddenMods();

    m_modList->clear();
    loadModList();
    // If the user has previously stranded items for THIS profile, splice
    // them back in over the freshly-loaded rows.
    restoreStrandedInstalls();
    updateGameButton();
    updateProfileButton();
    // Down again, and the flag with it, before asking the question for the
    // game we just switched TO. The dismiss() at the top is not enough on its
    // own: saving the game being left can put that game's banner back up in
    // between, and resetting the flag under a banner that is still showing
    // left nothing able to take it down - the old game's "changed since it
    // was last deployed" sat over the new game's empty list.
    if (m_notify) m_notify->dismiss();
    m_stickyKind = StickyKind::ViewSort;
    m_deployFlow->updateDeployHint();
    resetUntranslatedNotices();

    // A launch belonging to the game just left is not news about this one.
    if (m_launchRunning)   setLaunchRunning(false, false);
    if (m_launcherRunning) setLauncherRunning(false, false);
    statusBar()->showMessage(
        T("status_switched_game").arg(m_profiles->current().displayName), 3000);
}

void MainWindow::onManageModlistProfiles()
{
    if (m_profiles->isEmpty()) return;
    GameProfile &gp = m_profiles->current();

    QDialog dlg(this);
    dlg.setWindowTitle(T("profile_manage_title").arg(gp.displayName));
    dlg.resize(440, 320);
    auto *lay = new QVBoxLayout(&dlg);

    auto *list = new QListWidget(&dlg);
    auto refresh = [&]() {
        list->clear();
        for (int i = 0; i < gp.modlistProfiles.size(); ++i) {
            const ModlistProfile &mp = gp.modlistProfiles[i];
            QString label = mp.name;
            if (i == gp.activeModlistIdx) label += T("profile_active_suffix");
            if (mp.modsDir.isEmpty())     label += T("profile_no_mods_suffix");
            list->addItem(label);
        }
        if (gp.activeModlistIdx >= 0 && gp.activeModlistIdx < gp.modlistProfiles.size())
            list->setCurrentRow(gp.activeModlistIdx);
    };
    refresh();
    lay->addWidget(list, 1);

    auto *btnRow = new QHBoxLayout;
    auto *newBtn    = new QPushButton(T("profile_btn_new"),    &dlg);
    auto *cloneBtn  = new QPushButton(T("profile_btn_clone"),  &dlg);
    auto *renameBtn = new QPushButton(T("profile_btn_rename"), &dlg);
    auto *deleteBtn = new QPushButton(T("profile_btn_delete"), &dlg);
    auto *activeBtn = new QPushButton(T("profile_btn_set_active"), &dlg);
    btnRow->addWidget(newBtn);
    btnRow->addWidget(cloneBtn);
    btnRow->addWidget(renameBtn);
    btnRow->addWidget(deleteBtn);
    btnRow->addWidget(activeBtn);
    lay->addLayout(btnRow);

    auto *closeBtn = new QPushButton(T("close"), &dlg);
    lay->addWidget(closeBtn);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    connect(newBtn, &QPushButton::clicked, &dlg, [&]() {
        if (createNewModlistProfile() >= 0) refresh();
    });
    connect(cloneBtn, &QPushButton::clicked, &dlg, [&]() {
        const int srcIdx = list->currentRow();
        if (srcIdx < 0) return;
        bool ok = false;
        const QString suggest = gp.modlistProfiles[srcIdx].name +
                                T("profile_clone_suffix");
        const QString name = QInputDialog::getText(
            &dlg, T("profile_clone_title"),
            T("profile_clone_prompt").arg(gp.modlistProfiles[srcIdx].name),
            QLineEdit::Normal, suggest, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (m_profiles->cloneModlistProfile(srcIdx, name) < 0) {
            ui::warn(&dlg, T("profile_clone_title"), T("profile_new_collision").arg(name));
            return;
        }
        forgetCachedLoadOrders();
        refresh();
    });
    connect(renameBtn, &QPushButton::clicked, &dlg, [&]() {
        const int idx = list->currentRow();
        if (idx < 0) return;
        bool ok = false;
        const QString name = QInputDialog::getText(
            &dlg, T("profile_rename_title"), T("profile_rename_prompt"),
            QLineEdit::Normal, gp.modlistProfiles[idx].name, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (!m_profiles->renameModlistProfile(idx, name)) {
            ui::warn(&dlg, T("profile_rename_title"), T("profile_new_collision").arg(name));
            return;
        }
        forgetCachedLoadOrders();
        refresh();
        updateProfileButton();
    });
    connect(deleteBtn, &QPushButton::clicked, &dlg, [&]() {
        const int idx = list->currentRow();
        if (idx < 0) return;
        if (gp.modlistProfiles.size() <= 1) {
            ui::info(&dlg, T("profile_delete_title"), T("profile_delete_last"));
            return;
        }
        const QString name = gp.modlistProfiles[idx].name;
        QMessageBox box(&dlg);
        box.setWindowTitle(T("profile_delete_title"));
        box.setText(T("profile_delete_body").arg(name));
        auto *delFiles    = box.addButton(T("profile_delete_btn_state"),
                                          QMessageBox::DestructiveRole);
        auto *keepFiles   = box.addButton(T("profile_delete_btn_keep"),
                                          QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        const bool deleteFiles = (box.clickedButton() == delFiles);
        if (box.clickedButton() != delFiles && box.clickedButton() != keepFiles)
            return;
        // If the user removes the currently-active profile, save its state
        // first (the registry will fall back to another profile).
        const bool wasActive = (idx == gp.activeModlistIdx);
        if (wasActive) {
            saveModList();
            saveLoadOrder();
        }
        if (!m_profiles->removeModlistProfile(idx, deleteFiles)) {
            ui::warn(&dlg, T("profile_delete_title"), T("profile_delete_failed"));
            return;
        }
        forgetCachedLoadOrders();
        // Removing the active profile already promoted a sibling in the
        // registry; pull its state into this window.
        if (wasActive) {
            applyCurrentProfileToMirrors();
            m_modList->clear();
            loadModList();
            syncGameConfig();
        }
        refresh();
        updateProfileButton();
    });
    connect(activeBtn, &QPushButton::clicked, &dlg, [&]() {
        const int idx = list->currentRow();
        if (idx < 0 || idx == gp.activeModlistIdx) return;
        switchToModlistProfile(idx);
        refresh();
    });

    dlg.exec();
}

void MainWindow::updateProfileButton()
{
    // Before the early returns: the translation-language checkmark belongs to
    // the active profile, and this is the one hook both switch paths share.
    refreshTranslationLanguageMenu();

    if (!m_profileBtn) return;

    if (m_profiles->isEmpty()) {
        m_profileBtn->setVisible(false);
        return;
    }

    GameProfile &gp = m_profiles->current();
    m_profileBtn->setVisible(true);
    m_profileBtn->setText("  " + gp.activeModlist().name + "  ▾");
    m_profileBtn->setToolTip(T("profile_btn_tooltip"));

    auto *menu = new QMenu(m_profileBtn);
    for (int i = 0; i < gp.modlistProfiles.size(); ++i) {
        const ModlistProfile &mp = gp.modlistProfiles[i];
        QString label = mp.name;
        if (i == gp.activeModlistIdx) label += T("profile_active_suffix");
        QAction *act = menu->addAction(label);
        if (i == gp.activeModlistIdx) {
            act->setCheckable(true);
            act->setChecked(true);
        } else {
            connect(act, &QAction::triggered, this,
                    [this, i]() { switchToModlistProfile(i); });
        }
    }
    menu->addSeparator();
    // Inline rename - one-click access to the most common profile edit so
    // the user doesn't have to open the Manage dialog just to fix a typo.
    // The active profile is the implicit target; the menu entry shows its
    // name so there's no ambiguity about what's being renamed.
    QAction *renameAct = menu->addAction(
        T("profile_menu_rename").arg(gp.activeModlist().name));
    connect(renameAct, &QAction::triggered, this, [this]() {
        if (m_profiles->isEmpty()) return;
        GameProfile &g = m_profiles->current();
        const int idx = g.activeModlistIdx;
        if (idx < 0 || idx >= g.modlistProfiles.size()) return;
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, T("profile_rename_title"), T("profile_rename_prompt"),
            QLineEdit::Normal, g.modlistProfiles[idx].name, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (!m_profiles->renameModlistProfile(idx, name)) {
            ui::warn(this, T("profile_rename_title"), T("profile_new_collision").arg(name));
            return;
        }
        forgetCachedLoadOrders();
        updateProfileButton();
    });
    QAction *newAct = menu->addAction(T("profile_menu_new"));
    connect(newAct, &QAction::triggered, this, [this]() {
        const int idx = createNewModlistProfile();
        if (idx >= 0) {
            // Switch to the new (empty) profile so the user's next action
            // - install or drop a Wabbajack - lands there.
            switchToModlistProfile(idx);
        }
    });
    QAction *manageAct = menu->addAction(T("profile_menu_manage"));
    connect(manageAct, &QAction::triggered, this,
            &MainWindow::onManageModlistProfiles);

    delete m_profileBtn->menu();
    m_profileBtn->setMenu(menu);
}
