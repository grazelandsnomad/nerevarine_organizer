// mainwindow_list - list mutation + view: context menu, remove, separators,
// view-sorts, section counts. Split for parallel compilation; same class.

#include "conflict_direction.h"
#include "data_folder_choice.h"
#include "mainwindow.h"
#include "creations.h"
#include "deploy_flow.h"
#include "modrow.h"
#include "plugin_records.h"
#include "variant_picker.h"
#include "plugin_strings.h"
#include "vanilla_text.h"
#include "openmwconfigwriter.h"
#include "openmw_paths.h"
#include "translate_dialog.h"
#include "translation_mod.h"
#include "translation_progress.h"
#include "nxmurl.h"
#include "translation_store.h"
#include "target_language.h"
#include "mod_package.h"
#include "dep_graph.h"
#include "deps_resolver.h"
#include "deps_snapshot.h"
#include "async_guarded.h"
#include "mainwindow_internal.h"
#include "modlist_model.h"
#include "user_state_paths.h"
#include "scan_overlay.h"
#include "bulk_check.h"
#include "settings.h"
#include "theme.h"
#include "separatordialog.h"
#include "modlistdelegate.h"
#include "mod_row.h"
#include "modroles.h"
#include "translator.h"
#include "placeholder_state.h"
#include "fomodwizard.h"
#include "bainwizard.h"
#include "modlist_serializer.h"
#include "modlist_summary_dialog.h"
#include "mod_sharing.h"
#include "nexuscontroller.h"
#include "downloadqueue.h"
#include "undo_stack.h"
#include "zoom_controller.h"
#include "filter_bar.h"
#include "notify_banner.h"
#include "column_header.h"
#include "forbidden_mods.h"
#include "game_adapter.h"
#include "game_profiles.h"
#include "install_layout.h"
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
#include <QFutureWatcher>
#include <QProgressDialog>
#include <QtConcurrent/QtConcurrent>
#include <atomic>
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
#include <QtConcurrentRun>
#include <functional>
#include <memory>
#include <utility>
using plugins::collectDataFolders;
using plugins::readTes3Masters;
#include <QDropEvent>
#include <QMimeData>
using fsutils::sanitizeFolderName;

void MainWindow::updateConflictNoticesButton()
{
    if (!m_conflictNoticesBtn) return;
    const bool on = Settings::conflictNoticesVisible();
    // Label names what the click does, matching the theme button next to it.
    m_conflictNoticesBtn->setText(on ? T("toolbar_conflicts_hide")
                                     : T("toolbar_conflicts_show"));
    m_conflictNoticesBtn->setToolTip(T("toolbar_conflicts_tip"));
}

void MainWindow::onToggleConflictNotices()
{
    const bool on = !Settings::conflictNoticesVisible();
    Settings::setConflictNoticesVisible(on);
    if (m_delegate) m_delegate->setConflictNoticesVisible(on);
    updateConflictNoticesButton();
    if (m_modList && m_modList->viewport())
        m_modList->viewport()->update();
}

void MainWindow::updateUntranslatedButton()
{
    if (!m_untranslatedBtn) return;
    const bool on = m_untranslatedNotices;
    m_untranslatedBtn->setText(on ? T("toolbar_untranslated_hide")
                                  : T("toolbar_untranslated_show"));
    m_untranslatedBtn->setToolTip(T("toolbar_untranslated_tip"));
}

// Back to off, without running anything. Both switches land here: a different
// mod set means the captions on screen are about mods that are no longer in
// the list, and re-deciding them costs a pass over every plugin - so the
// button goes back to its resting state and waits to be asked again.
void MainWindow::resetUntranslatedNotices()
{
    if (!m_untranslatedNotices) return;
    m_untranslatedNotices = false;
    // A panel still up (a scan running, or its result waiting for OK) is
    // about the notices just switched off, so it goes with them.
    if (m_translationOverlay) m_translationOverlay->finish();
    if (m_delegate) m_delegate->setUntranslatedNoticesVisible(false);
    updateUntranslatedButton();
    clearTranslationMarks();
    if (m_modList && m_modList->viewport())
        m_modList->viewport()->update();
}

// View > Translation tools. Each surface is hidden where it lives: the
// Settings entries and the toolbar toggle here, the row menu and the edit
// dialog by reading the setting when they are built. Off also puts the
// notices back to off, so nothing the tools painted stays on screen.
void MainWindow::applyTranslationToolsVisibility()
{
    const bool on = Settings::translationToolsVisible();
    if (m_translationLangMenu) m_translationLangMenu->menuAction()->setVisible(on);
    if (m_actTranslateProvider) m_actTranslateProvider->setVisible(on);
    if (m_actUntranslatedToggle) m_actUntranslatedToggle->setVisible(on);
    if (!on) resetUntranslatedNotices();
    // This switch owns the "translation of X" caption too, which the toolbar
    // toggle no longer gates: refreshing either clears the pairs or puts
    // them back, depending on which way it just went.
    refreshNameTranslationPairs();
}

void MainWindow::onToggleUntranslatedNotices()
{
    const bool on = !m_untranslatedNotices;
    m_untranslatedNotices = on;
    if (m_delegate) m_delegate->setUntranslatedNoticesVisible(on);
    updateUntranslatedButton();

    // Unlike the overwrite notices, the data behind this one is not lying
    // around already: switching on has to go and read the plugins, and
    // switching off has to drop what the last scan decided so a later edit
    // can't repaint a stale verdict.
    if (on) {
        // No status-bar line: runTranslationScan puts the progress panel up
        // over the list, which is where the user is actually looking. This one
        // ends on a result the user has to dismiss - on a small list the scan
        // finishes in well under a second, and a panel that flashes past leaves
        // no way to tell "nothing needs translating" from "nothing happened".
        m_translationResultWanted = true;
        scheduleTranslationScan();
    } else {
        clearTranslationMarks();
    }
    if (m_modList && m_modList->viewport())
        m_modList->viewport()->update();
}

void MainWindow::onToggleTheme()
{
    const bool dark = !Settings::uiDarkMode();
    Settings::setUiDarkMode(dark);
    theme::applyTheme(dark);
    updateThemeButton();
    restyleToolbarTextButtons();   // re-bake button text colour for the new theme
    // Repaint the list so default-coloured separators pick up the theme-aware
    // default immediately (the delegate keys off the active palette).
    if (m_modList && m_modList->viewport())
        m_modList->viewport()->update();
}

void MainWindow::collapseSection(ModRow sep, bool collapse)
{
    sep->setData(ModRole::Collapsed, collapse);
    int row = m_modList->row(sep);
    for (int i = row + 1; i < m_modList->count(); ++i) {
        ModRow it = m_modList->item(i);
        if (mod_row::isSeparator(it)) break;
        it->setHidden(collapse);
    }
    m_modList->update(m_modList->indexFromItem(sep));
    updateModCount();
}

// Asked for on the Nexus page: a way to fold the whole list, not one section
// at a time. Nothing new underneath - the same collapseSection, the same
// persisted flag, one undo step and one save for the lot.
void MainWindow::collapseAllSections(bool collapse)
{
    // The filter hides rows with the same setHidden the collapse route uses,
    // so expanding everything while a filter is on would reveal the rows the
    // filter had taken away. Clear it first and say so, exactly as adding a
    // separator does, rather than trying to remember whose hidden flag is
    // whose.
    if (m_filterBar && m_filterBar->isFiltering()) {
        m_filterBar->clearFilter();
        statusBar()->showMessage(T("status_filter_cleared_collapse"), 5000);
    }

    QList<ModRow> todo;
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow it = m_modList->item(i);
        if (!mod_row::isSeparator(it)) continue;
        if (it->data(ModRole::Collapsed).toBool() == collapse) continue;
        todo.append(it);
    }
    if (todo.isEmpty()) {
        statusBar()->showMessage(T("status_collapse_all_none"), 4000);
        return;
    }

    // One undo step for the whole fold, as the per-section action takes one
    // for its own.
    m_undoStack->pushUndo();
    for (ModRow sep : std::as_const(todo)) collapseSection(sep, collapse);
    saveModList();
    statusBar()->showMessage(T(collapse ? "status_collapsed_all"
                                        : "status_expanded_all")
                                 .arg(todo.size()), 4000);
}

// The folders this mod offers the game, in the order the config writer emits
// them, each marked with whether it is still switched on.
QList<data_folder_choice::Folder> MainWindow::dataFoldersOf(const QString &modPath) const
{
    if (modPath.isEmpty() || !m_scans) return {};
    static const QStringList contentExts{".esp", ".esm", ".omwaddon", ".omwscripts"};
    const auto pluginDirs = m_scans->cachedDataFolders(modPath, contentExts);
    QStringList resourceRoots;
    if (pluginDirs.isEmpty()) {
        resourceRoots = plugins::collectResourceFolders(modPath);
        if (resourceRoots.isEmpty()) resourceRoots << modPath;
    }
    return data_folder_choice::folders(modPath, pluginDirs, resourceRoots,
                                       m_declinedPatches);
}

void MainWindow::chooseDataFolders(const QString &modPath)
{
    const auto folders = dataFoldersOf(modPath);
    if (folders.isEmpty()) return;

    QDialog dlg(this);
    dlg.setWindowTitle(T("data_folders_title"));
    auto *lay = new QVBoxLayout(&dlg);
    auto *intro = new QLabel(T("data_folders_body").arg(QFileInfo(modPath).fileName()), &dlg);
    intro->setWordWrap(true);
    lay->addWidget(intro);

    auto *list = new QListWidget(&dlg);
    for (const auto &f : folders) {
        QString text = f.label;
        if (!f.plugins.isEmpty())
            text += QStringLiteral("    ") + f.plugins.join(QStringLiteral(", "));
        auto *row = new QListWidgetItem(text, list);
        row->setFlags(row->flags() | Qt::ItemIsUserCheckable);
        row->setCheckState(f.registered ? Qt::Checked : Qt::Unchecked);
        row->setData(Qt::UserRole, f.path);
    }
    lay->addWidget(list);

    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(box);
    dlg.resize(620, 420);
    if (dlg.exec() != QDialog::Accepted) return;

    bool changed = false;
    int on = 0;
    for (int i = 0; i < list->count(); ++i) {
        const QListWidgetItem *row = list->item(i);
        const QString key = data_folder_choice::key(
            modPath, row->data(Qt::UserRole).toString());
        if (row->checkState() == Qt::Checked) {
            ++on;
            if (m_declinedPatches.remove(key)) changed = true;
        } else if (!m_declinedPatches.contains(key)) {
            m_declinedPatches.insert(key);
            changed = true;
        }
    }
    if (!changed) return;
    Settings::setDeclinedPatches(
        QStringList(m_declinedPatches.begin(), m_declinedPatches.end()));
    syncGameConfig();
    scheduleConflictScan();
    statusBar()->showMessage(
        T("data_folders_applied").arg(on).arg(list->count()), 5000);
}

void MainWindow::revealMovedRows(const QList<ModRow> &rows)
{
    for (const ModRow &r : rows) {
        if (!mod_row::isMod(r)) continue;
        for (int i = m_modList->row(r) - 1; i >= 0; --i) {
            ModRow it = m_modList->item(i);
            if (!mod_row::isSeparator(it)) continue;
            if (it->data(ModRole::Collapsed).toBool()) collapseSection(it, false);
            break;
        }
    }
}

void MainWindow::onEditSeparator(ModRow item)
{
    SeparatorDialog dlg(this, currentGameId());
    dlg.prefill(item->text(),
                item->data(ModRole::BgColor).value<QColor>(),
                item->data(ModRole::FgColor).value<QColor>());
    if (dlg.exec() != QDialog::Accepted) return;
    // The name follows the shared rule (an empty title is refused); the
    // colours are this dialog's own.
    const mod_row::Rename rn =
        mod_row::renameFor(item.entry(), dlg.separatorName());
    if (!rn.apply) return;
    m_undoStack->pushUndo();
    item->setText(rn.display);
    item->setData(ModRole::BgColor, dlg.backgroundColor());
    item->setData(ModRole::FgColor, dlg.fontColor());
    m_modList->update(m_modList->indexFromItem(item));
    saveModList();
}

void MainWindow::beginInlineRename(ModRow item)
{
    if (!item) return;
    m_modList->setCurrentItem(item);
    m_modList->edit(m_modList->indexFromItem(item));
}

void MainWindow::applyRowRename(ModRow item, const QString &typed)
{
    if (!item) return;
    const mod_row::Rename r = mod_row::renameFor(item.entry(), typed);
    if (!r.apply) return;
    // Nothing changed: no undo step for an F2 the user pressed Enter on
    // without typing.
    if (r.display == item->text()
        && r.customName == item->data(ModRole::CustomName))
        return;

    m_undoStack->pushUndo();
    item->setText(r.display);
    if (mod_row::isMod(item))
        item->setData(ModRole::CustomName, r.customName);
    m_modList->update(m_modList->indexFromItem(item));
    saveModList();
}

void MainWindow::onAddSeparator()
{
    // Always append at the end of the list.  That's a clean section boundary
    // (a fresh, empty section) and a predictable spot, unlike the old
    // "insert after the last-selected row" behaviour which - when the
    // selection was a collapsed separator - dropped the new separator between
    // it and its still-present hidden children, silently stealing that whole
    // section.  For precise placement, the row context menu offers "Add
    // separator above".
    addSeparatorAtRow(m_modList->count());
}

void MainWindow::addSeparatorAtRow(int targetRow)
{
    // A filter hides rows with the same setHidden the collapse route uses, so
    // a separator put above a visible match would quietly take the hidden
    // rows below it, up to the next separator, into its new section - the one
    // way "the separator absorbed my mods" was still reachable. Clear the
    // filter first, so the list the separator lands in is the one on screen
    // (and so a new, still-empty separator is not hidden by the filter the
    // moment it is added), and say so.
    if (m_filterBar && m_filterBar->isFiltering()) {
        m_filterBar->clearFilter();
        statusBar()->showMessage(T("status_filter_cleared_separator"), 5000);
    }

    SeparatorDialog dlg(this, currentGameId());
    if (dlg.exec() != QDialog::Accepted) return;

    QString name = dlg.separatorName().trimmed();
    if (name.isEmpty()) return;

    m_undoStack->pushUndo();
    ModEntry sep;
    sep.itemType    = ItemType::Separator;
    sep.displayName = name;
    sep.bgColor     = dlg.backgroundColor();
    sep.fgColor     = dlg.fontColor();
    sep.itemFlags   = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;

    const ModRow item = m_modList->insertItem(qBound(0, targetRow, m_modList->count()), sep);
    m_modList->setCurrentItem(item);
    m_modList->scrollToItem(item);
    statusBar()->showMessage(T("status_separator_added").arg(name), 2000);
    updateSectionCounts();   // new boundary - refresh the (active/total) tallies
    saveModList();
}

// -- Breaking someone else's declared dependency -----------------------

MainWindow::DepBreak MainWindow::confirmDependencyBreakage(
    const QList<deps::ModEntry> &before,
    const QList<deps::ModEntry> &after,
    const QString &body,
    const QString &cascadeLabel,
    const QString &leaveLabel,
    bool includeDisabled,
    const std::function<void(deps::ModEntry &)> &disable,
    QList<int> *cascadeRows)
{
    if (cascadeRows) cascadeRows->clear();

    // The closure, not just the first level: acting on the dependents can
    // break THEIR dependents, and offering to disable 26 while actually
    // disabling 31 would be worse than not offering it at all.
    const QList<deps::Breakage> broken =
        deps::expandBreakageClosure(before, after, includeDisabled, disable);
    if (broken.isEmpty()) return DepBreak::Proceed;

    QStringList names;
    for (const deps::Breakage &b : broken) names << b.displayName;

    QMessageBox box(this);
    box.setWindowTitle(T("dep_break_title"));
    box.setIcon(QMessageBox::Warning);
    // The second line is what makes this legible. Without it the manager
    // appears to be asserting something it scraped, and the first reaction is
    // "no they don't" - naming the user as the source turns it into a
    // reminder.
    box.setText(body.arg(broken.size()) + QStringLiteral("\n\n") + T("dep_break_why"));

    // A dozen inline, the rest in Qt's own scrollable details pane, so a
    // library with twenty-six dependents does not grow the dialog off-screen.
    constexpr int kInline = 12;
    QStringList shown;
    for (int i = 0; i < names.size() && i < kInline; ++i)
        shown << QStringLiteral("  • ") + names[i];
    if (names.size() > kInline)
        shown << QStringLiteral("  ")
                 + T("launch_warn_entry_more").arg(names.size() - kInline);
    box.setInformativeText(shown.join(QLatin1Char('\n')));
    if (names.size() > kInline) box.setDetailedText(names.join(QLatin1Char('\n')));

    auto *alsoBtn   = box.addButton(cascadeLabel, QMessageBox::DestructiveRole);
    auto *leaveBtn  = box.addButton(leaveLabel,   QMessageBox::AcceptRole);
    auto *cancelBtn = box.addButton(QMessageBox::Cancel);
    // Leaving them is the default: cascading on a stray Enter is the failure
    // mode worth designing against, and an orphaned dependent is already
    // surfaced by the yellow ! icon and the launch warning.
    box.setDefaultButton(leaveBtn);
    box.exec();

    if (box.clickedButton() == cancelBtn) return DepBreak::Cancel;
    if (box.clickedButton() == alsoBtn) {
        if (cascadeRows)
            for (const deps::Breakage &b : broken) cascadeRows->append(b.idx);
        return DepBreak::ProceedAndCascade;
    }
    return DepBreak::Proceed;
}

// Enable or disable the whole list.
//
// "Whole" means every mod row - EXCEPT while the filter box holds text, when
// it means the rows that text leaves showing. Someone looking at twelve
// filtered rows and reaching for "Disable all" does not mean the four hundred
// they cannot see. Rows folded away inside a collapsed section are included
// either way: they are part of the list, just not on screen.
void MainWindow::setAllModsEnabled(bool enable)
{
    const bool filtering = m_filterBar && m_filterBar->isFiltering();
    QList<int> rows;
    for (int i = 0; i < m_modList->count(); ++i) {
        if (!mod_row::isMod(m_modList->item(i))) continue;
        if (filtering && m_modList->item(i)->isHidden()) continue;
        rows.append(i);
    }
    applyCheckState(rows, enable);
}

// Turn a set of rows on or off in one go.
//
// The loop is wrapped in a QSignalBlocker and the three handlers are called
// once afterwards, the way enterViewSort and checkPendingDisables already do
// it. Without that, each row fires a mod-count refresh and a section recount
// - a full pass over the list plus a copy of it, plus a viewport repaint -
// so a few hundred rows is quadratic on the thread drawing the window. That
// burst is what the comment in getNexusUpdateTargets calls "the conditions
// for its worst crash".
//
// Blocking the VIEW still leaves the model's own dataChanged, which is what
// feeds the disable warning - deliberately: its zero-shot timer coalesces the
// whole batch into one "these mods depend on it" question instead of one per
// row. pushUndo() runs before the first write, so a single Ctrl+Z puts back
// everything, including whatever that dialog cascaded.
void MainWindow::applyCheckState(const QList<int> &rows, bool enable)
{
    const QList<int> todo = bulk_check::rowsToSet(m_model.all(), rows, enable);
    if (todo.isEmpty()) {
        statusBar()->showMessage(T("bulk_check_nothing"), 4000);
        return;
    }
    m_undoStack->pushUndo();
    {
        const QSignalBlocker blocker(m_modList);
        for (int r : todo)
            if (ModRow it = m_modList->item(r))
                it->setCheckState(enable ? Qt::Checked : Qt::Unchecked);
    }
    updateModCount();
    updateSectionCounts();
    scheduleConflictScan();
    saveModList();
    statusBar()->showMessage(
        (enable ? T("bulk_check_enabled") : T("bulk_check_disabled")).arg(todo.size()),
        6000);
}

void MainWindow::checkPendingDisables()
{
    if (m_depWarnSuspended) return;
    const QList<QPersistentModelIndex> pending = m_pendingDisables;
    m_pendingDisables.clear();
    if (pending.isEmpty() || !m_modList) return;

    // Re-validate. Between the signal and this turn of the event loop the rows
    // may have been reordered, removed, or ticked back on.
    QList<int> rows;
    for (const QPersistentModelIndex &pi : pending) {
        if (!pi.isValid()) continue;
        ModRow it = m_modList->item(pi.row());
        if (!it) continue;
        if (!mod_row::isMod(it)) continue;
        if (it->checkState() != Qt::Unchecked) continue;
        if (!rows.contains(pi.row())) rows.append(pi.row());
    }
    if (rows.isEmpty()) return;

    // `after` is the list as it stands; `before` is that with these rows still
    // ticked. The diff is what the user just did.
    const QList<deps::ModEntry> after = deps::snapshot(m_model.all());
    QList<deps::ModEntry> before = after;
    for (int r : rows)
        if (r >= 0 && r < before.size()) before[r].enabled = true;

    QList<int> cascade;
    const DepBreak choice = confirmDependencyBreakage(
        before, after, T("dep_break_disable_body"),
        T("dep_break_disable_also"), T("dep_break_disable_leave"),
        /*includeDisabled=*/false,
        [](deps::ModEntry &m) { m.enabled = false; },
        &cascade);

    if (choice == DepBreak::Proceed) return;   // "leave them", or nothing broke

    m_depWarnSuspended = true;
    {
        // Blocked so the revert/cascade does not come straight back through
        // itemChanged; its three jobs are done by hand below.
        const QSignalBlocker blocker(m_modList);
        if (choice == DepBreak::Cancel) {
            for (int r : rows)
                if (ModRow it = m_modList->item(r)) it->setCheckState(Qt::Checked);
        } else {
            for (int r : cascade)
                if (ModRow it = m_modList->item(r)) it->setCheckState(Qt::Unchecked);
        }
    }
    m_depWarnSuspended = false;

    updateModCount();
    updateSectionCounts();
    scheduleConflictScan();
    saveModList();
}

void MainWindow::onRemoveSelected()
{
    const auto selected = m_modList->selectedItems();
    if (selected.isEmpty()) return;

    QString msg = selected.size() == 1
        ? T("remove_one").arg(selected.first()->text())
        : T("remove_many").arg(selected.size());

    if (!ui::confirm(this, T("remove_title"), msg))
        return;

    // Scan for dependents: other mods whose DependsOn points at any of the
    // URLs we're about to remove.  Guards against the common patch/base
    // split - removing "Interface Reimagined" (base) while leaving its
    // OpenMW 0.50 patch in the list would quietly turn the patch's icon
    // yellow; surface that up front so the user makes the call explicitly.
    //
    // Asked as a before/after diff rather than "who names this URL". One Nexus
    // URL maps to several rows - the MAIN, UPDATE and PATCH files of one mod
    // page all carry it - so removing the PATCH row of a library breaks
    // nothing while its MAIN row stays. The URL scan this replaces named every
    // dependent anyway, which on a 26-dependent library was a false alarm.
    QSet<ModRow > selectedSet;
    for (ModRow item : selected) selectedSet.insert(item);

    const QList<deps::ModEntry> before = deps::snapshot(m_model.all());
    QList<deps::ModEntry> after = before;
    for (ModRow item : selected) {
        const int row = m_modList->row(item);
        if (row >= 0 && row < after.size()) after[row] = deps::ModEntry{};
    }

    QList<ModRow > dependents;
    // includeDisabled: a row leaving the list matters to whoever declared it
    // whether or not that dependent happens to be ticked right now.
    for (const deps::Breakage &b :
             deps::findNewlyBroken(before, after, /*includeDisabled=*/true)) {
        ModRow cand = m_modList->item(b.idx);
        if (cand && !selectedSet.contains(cand)) dependents.append(cand);
    }

    // URLs that really leave with this removal, for the stale-reference prune
    // further down. Same reasoning as above: a URL is only gone when no
    // surviving row still carries it, so removing the PATCH row of a mod page
    // does not delete a dependent's still-valid declaration of it.
    QSet<QString> goingAway;
    for (ModRow item : selected) {
        const QString u = item->data(ModRole::NexusUrl).toString();
        if (u.isEmpty()) continue;
        bool survives = false;
        for (int i = 0; i < m_modList->count() && !survives; ++i) {
            ModRow cand = m_modList->item(i);
            if (selectedSet.contains(cand)) continue;
            if (cand->data(ModRole::NexusUrl).toString() == u) survives = true;
        }
        if (!survives) goingAway.insert(u);
    }

    QList<ModRow > toRemove = selected;
    if (!dependents.isEmpty()) {
        QStringList names;
        for (ModRow d : dependents) {
            QString n = d->data(ModRole::CustomName).toString();
            if (n.isEmpty()) n = d->text();
            names << "  • " + n;
        }
        QMessageBox box(this);
        box.setWindowTitle(T("remove_deps_title"));
        box.setIcon(QMessageBox::Warning);
        box.setText(T("remove_deps_body").arg(dependents.size()));
        box.setInformativeText(names.join('\n'));
        auto *alsoBtn   = box.addButton(T("remove_deps_also"),
                                        QMessageBox::DestructiveRole);
        auto *leaveBtn  = box.addButton(T("remove_deps_leave"),
                                        QMessageBox::AcceptRole);
        auto *cancelBtn = box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(leaveBtn);
        box.exec();
        if (box.clickedButton() == cancelBtn)  return;
        if (box.clickedButton() == alsoBtn)    toRemove.append(dependents);
    }

    m_undoStack->pushUndo();

    // Clean up DependsOn references in remaining mods that pointed at any
    // of the URLs we're removing.  Without this, removing a dependency
    // leaves stale entries that later trigger the launch-time "missing
    // dependencies" warning even though the user explicitly removed the mod.
    if (!goingAway.isEmpty()) {
        for (int i = 0; i < m_modList->count(); ++i) {
            ModRow cand = m_modList->item(i);
            if (!mod_row::isMod(cand)) continue;
            if (selectedSet.contains(cand)) continue;
            QStringList deps = cand->data(ModRole::DependsOn).toStringList();
            const int depsBefore = deps.size();
            deps.erase(std::remove_if(deps.begin(), deps.end(),
                       [&](const QString &u) { return goingAway.contains(u); }),
                       deps.end());
            if (deps.size() != depsBefore)
                cand->setData(ModRole::DependsOn, deps);
        }
    }

    // Clean up groundcover approvals for removed mods.  Drop BOTH the
    // ModPath and the NexusUrl entries - the helper below (line ~3200)
    // stores both so approval survives across timestamp-suffixed reinstalls,
    // but on explicit removal the user's answer is stale and a later re-add
    // should ask again.  Leaving the NexusUrl behind was the reason the
    // grass-helper prompt silently skipped on Fantasia Grass Mod's reinstall
    // after a previous remove.
    {
        bool gcChanged = false;
        for (ModRow item : toRemove) {
            const QString mp = item->data(ModRole::ModPath).toString();
            if (!mp.isEmpty() && m_groundcoverApproved.remove(mp))
                gcChanged = true;
            const QString nu = item->data(ModRole::NexusUrl).toString();
            if (!nu.isEmpty() && m_groundcoverApproved.remove(nu))
                gcChanged = true;
            // A Creation row removed before the game's download reached it:
            // the download stays the game's, and no row comes back for it
            // until the link is pasted again.
            if (mod_row::installStatusOf(item) == InstallStatus::NotInstalled
                && !m_profiles->isEmpty()) {
                if (const auto ref = creations::parseCreationUrl(nu)) {
                    const QString gid = currentProfile().id;
                    QStringList ignored = Settings::ignoredCreationIds(gid);
                    if (!ignored.contains(ref->id)) {
                        ignored << ref->id;
                        Settings::setIgnoredCreationIds(gid, ignored);
                    }
                }
            }
        }
        if (gcChanged) {
            Settings::setGroundcoverApproved(
                QStringList(m_groundcoverApproved.begin(),
                            m_groundcoverApproved.end()));
        }
    }

    // Collect the plugin filenames provided by the mods we're about to
    // remove BEFORE the rows disappear from the list - we'll need them in
    // a moment to spot redistributions.  Rationale: sibling mods often
    // bundle copies of other mods' ESPs inside numbered "patch" subfolders
    // (e.g. South Wall_RP ships "01 AM Morrowind" with a copy of
    // Animated_Morrowind - merged.esp).  If the original "Animated
    // Morrowind" mod is uninstalled, those bundled copies keep the plugin
    // loading forever - exactly the "remnant" the user is now reporting.
    static const QStringList kContentExts{".esp", ".esm", ".omwaddon"};
    QSet<QString> removedPluginFilenames;
    QStringList installedPaths;
    for (ModRow it : toRemove) {
        if (!mod_row::isMod(it)) continue;
        const QString mp = it->data(ModRole::ModPath).toString();
        if (mp.isEmpty()) continue;
        // Use cache - avoids a cold filesystem scan before the "delete from disk?" dialog.
        for (const auto &p : m_scans->cachedDataFolders(mp, kContentExts))
            for (const QString &cf : p.second)
                removedPluginFilenames.insert(cf);
        if (mod_row::isInstalled(it) && QDir(mp).exists())
            installedPaths << mp;
    }

    // Ask once whether to also delete from disk (No is default).
    bool deleteDisk = false;
    if (!installedPaths.isEmpty()) {
        QMessageBox box(this);
        box.setWindowTitle(T("remove_title"));
        box.setIcon(QMessageBox::Question);
        box.setText(T("import_delete_from_disk_prompt").arg(installedPaths.size()));
        box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        box.setDefaultButton(QMessageBox::No);
        deleteDisk = (box.exec() == QMessageBox::Yes);
    }

    // Invalidate cache for paths we're about to remove so stale entries don't
    // linger (a future re-install of the same folder should re-scan).
    for (ModRow item : toRemove) {
        const QString mp = item->data(ModRole::ModPath).toString();
        if (!mp.isEmpty()) invalidateModScan(mp);
    }

    // A row still in the download queue leaves it first, or its reply would
    // land on freed memory. A queued entry is dropped on the spot; an active
    // transfer aborts and cleans up when its reply finishes.
    for (ModRow item : toRemove) {
        const QUuid rowKey = mod_row::rowIdIfAny(item);
        if (!rowKey.isNull() && m_downloadQueue->isQueued(rowKey))
            m_downloadQueue->cancelQueued(rowKey);
    }

    for (ModRow item : toRemove)
        m_modList->removeRow(m_modList->row(item));

    if (deleteDisk) {
        const QString modsRootAbs = m_modsDir.isEmpty()
            ? QString()
            : QDir::cleanPath(QDir(m_modsDir).absolutePath());
        int keptShared = 0;
        for (const QString &p : installedPaths) {
            // Shared with another profile? Keep the files on disk - the row has
            // already been removed from this profile (the correct "remove from
            // this profile only" outcome).  Removing the LAST reference falls
            // through naturally (the scan returns false) and deletes.
            if (modPathReferencedByOtherProfile(mod_sharing::cleanModPath(p))) {
                ++keptShared;
                continue;
            }
            QDir(p).removeRecursively();
            // Sweep up empty wrapper directories left between the mods
            // root and the freshly-removed modPath.  Single-subdir
            // archives extract to "<mods>/<basename>/<inner>/…" and
            // store ModPath as the inner; without this loop the outer
            // "<basename>/" dir was left behind as an orphan.  Stops at
            // (but never removes) the mods root, and never touches a
            // directory that still has files in it.
            if (modsRootAbs.isEmpty()) continue;
            QString cur = QDir::cleanPath(QFileInfo(p).absolutePath());
            while (cur != modsRootAbs &&
                   cur.startsWith(modsRootAbs + "/"))
            {
                QDir parent(cur);
                if (!parent.exists()) break;
                if (!parent.entryList(
                        QDir::AllEntries | QDir::Hidden | QDir::System
                        | QDir::NoDotAndDotDot).isEmpty()) break;
                if (!parent.rmdir(cur)) break;
                cur = QDir::cleanPath(QFileInfo(cur).absolutePath());
            }
        }
        if (keptShared > 0)
            ui::info(this, T("remove_title"),
                     T("share_remove_kept_shared").arg(keptShared));
    }

    // A folder still sitting in the mods directory would be adopted straight
    // back as a row (LibraryFlow::adoptNewFolders), so taking a row out while
    // keeping its files has to mean "stop listing this". Only direct children
    // of the mods directory get remembered: those are the only ones adoption
    // ever offers, so anything else has no key worth storing.
    if (!m_modsDir.isEmpty() && !installedPaths.isEmpty()) {
        const QString modsRootAbs = QDir::cleanPath(QDir(m_modsDir).absolutePath());
        const QString gameId      = currentGameId();
        QStringList   ignored     = Settings::ignoredModFolders(gameId);
        bool          changed     = false;
        for (const QString &p : std::as_const(installedPaths)) {
            const QString abs = QDir::cleanPath(QFileInfo(p).absoluteFilePath());
            if (!QFileInfo::exists(abs)) continue; // deleted; nothing to ignore
            if (QDir::cleanPath(QFileInfo(abs).absolutePath()) != modsRootAbs) continue;
            if (ignored.contains(abs)) continue;
            ignored << abs;
            changed = true;
        }
        if (changed) Settings::setIgnoredModFolders(gameId, ignored);
    }

    saveModList();
    updateModCount();
    scheduleConflictScan();

    // Auto-clear the text filter if the deletion left it pointing at nothing.
    // Without this, deleting the last (or only) match leaves the user staring
    // at an empty filtered list and forces them to manually clear the search
    // box before the rest of the modlist reappears.
    if (m_filterBar && m_filterBar->hasText()) {
        bool anyVisibleMod = false;
        for (int i = 0; i < m_modList->count(); ++i) {
            ModRow it = m_modList->item(i);
            if (!mod_row::isMod(it)) continue;
            if (!it->isHidden()) { anyVisibleMod = true; break; }
        }
        if (!anyVisibleMod)
            m_filterBar->clearText();
    }

    if (removedPluginFilenames.isEmpty()) return;

    // Scan remaining mods' subfolders for redistributions of the plugins we
    // just removed.  Runs on a worker thread so the UI stays responsive while
    // it walks potentially hundreds of mod folders.
    //
    // Snapshot what we need before handing off to the worker:
    //   · redistEntries  - remaining installed mods (name + path)
    //   · cacheSnap      - a value-copy of the data-folders cache so the
    //                      worker can serve warm entries without touching
    //                      the live cache (no locking required)
    struct RedistEntry { QString name; QString path; };
    QList<RedistEntry> redistEntries;
    redistEntries.reserve(m_modList->count());
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &other = modRows.at(i);
        if (!other.isMod()) continue;
        if (!other.isInstalled()) continue;
        const QString hp = other.modPath;
        if (hp.isEmpty()) continue;
        redistEntries.append({other.displayName, hp});
    }

    auto cacheSnap = m_scans->dataFoldersSnapshot();   // value copy - safe to read off-thread
    const QStringList scanExts = kContentExts;    // local copy so the lambda can capture it

    auto *watcher = new QFutureWatcher<QList<QStringList>>(this);
    connect(watcher, &QFutureWatcher<QList<QStringList>>::finished, this,
        [this, watcher]() {
            watcher->deleteLater();
            const QList<QStringList> redistHits = watcher->result();
            if (redistHits.isEmpty()) return;

            QStringList bullets;
            bullets.reserve(redistHits.size());
            for (const QStringList &h : redistHits)
                bullets << "  • " + h.value(0) + " → " + h.value(2)
                                  + "  (" + h.value(3) + ")";
            QMessageBox box(this);
            box.setWindowTitle(T("redist_prompt_title"));
            box.setIcon(QMessageBox::Question);
            box.setText(T("redist_prompt_body").arg(redistHits.size()));
            box.setInformativeText(bullets.join('\n'));
            box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
            box.setDefaultButton(QMessageBox::Yes);
            if (box.exec() == QMessageBox::Yes) {
                bool changed = false;
                for (const QStringList &h : redistHits) {
                    const QString key = h.value(1) + '\t' + h.value(2);
                    if (!m_declinedPatches.contains(key)) {
                        m_declinedPatches.insert(key);
                        changed = true;
                    }
                }
                if (changed) {
                    Settings::setDeclinedPatches(
                        QStringList(m_declinedPatches.begin(),
                                    m_declinedPatches.end()));
                    syncOpenMWConfig();
                }
            }
        });

    watcher->setFuture(QtConcurrent::run(
        [redistEntries = std::move(redistEntries),
         cacheSnap     = std::move(cacheSnap),
         removedPluginFilenames,
         scanExts]() -> QList<QStringList> {
            QList<QStringList> hits;
            for (const auto &entry : redistEntries) {
                const QString hostClean = QDir::cleanPath(entry.path);

                // Use the cache snapshot when available; fall back to disk scan.
                QList<QPair<QString, QStringList>> folders;
                auto it = cacheSnap.find(entry.path);
                if (it != cacheSnap.end()) {
                    const auto &all = it.value();
                    for (const auto &p : all) {
                        QStringList filtered;
                        for (const QString &f : p.second)
                            for (const QString &e : scanExts)
                                if (f.endsWith(e, Qt::CaseInsensitive)) { filtered << f; break; }
                        if (!filtered.isEmpty()) folders.append({p.first, filtered});
                    }
                } else {
                    folders = plugins::collectDataFolders(entry.path, scanExts);
                }

                for (const auto &p : folders) {
                    const QString dirClean = QDir::cleanPath(p.first);
                    if (dirClean == hostClean) continue;
                    const QString folderKey = QFileInfo(dirClean).fileName();
                    for (const QString &cf : p.second) {
                        if (removedPluginFilenames.contains(cf))
                            hits << QStringList{entry.name, entry.path, folderKey, cf};
                    }
                }
            }
            return hits;
        }));
}

void MainWindow::sendSelectedToSeparator(ModRow sep)
{
    if (!sep) return;
    const auto selected = m_modList->selectedItems();
    if (selected.isEmpty()) return;

    int sepRow = m_modList->row(sep);
    QList<int> rows;
    for (ModRow sel : selected) {
        if (!mod_row::isMod(sel)) continue;
        int r = m_modList->row(sel);
        if (r != sepRow) rows.append(r);
    }
    if (rows.isEmpty()) return;
    std::sort(rows.begin(), rows.end());

    m_undoStack->pushUndo();

    // The block lands at the *end* of the target section - just before the
    // next separator, or at the end of the list - counted in the list without
    // the rows that are moving.
    QList<int> remaining;
    for (int i = 0; i < m_modList->count(); ++i)
        if (!rows.contains(i)) remaining.append(i);
    int insertAt = remaining.indexOf(sepRow) + 1;
    while (insertAt < remaining.size()
           && !mod_row::isSeparator(m_modList->item(remaining.at(insertAt))))
        ++insertAt;
    const QList<ModRow> picked = m_modList->moveRowsTo(rows, insertAt);

    m_modList->clearSelection();
    for (const ModRow &it : picked) m_modList->setRowSelected(it, true);
    if (!picked.isEmpty())
        m_modList->setCurrentItem(picked.first(), QItemSelectionModel::NoUpdate);
    revealMovedRows(picked);

    saveModList();
    scheduleConflictScan();
}

void MainWindow::sendSelectedToEdge(bool toBeginning)
{
    const auto selected = m_modList->selectedItems();
    if (selected.isEmpty()) return;

    QList<int> rows;
    for (ModRow sel : selected) {
        if (!mod_row::isMod(sel)) continue;
        rows.append(m_modList->row(sel));
    }
    if (rows.isEmpty()) return;
    std::sort(rows.begin(), rows.end());

    m_undoStack->pushUndo();

    // "Beginning" = row 0 (ahead of every separator too).  "End" = past the
    // last row. The block keeps its own top-to-bottom order.
    const QList<ModRow> picked =
        m_modList->moveRowsTo(rows, toBeginning ? 0 : m_modList->count());

    m_modList->clearSelection();
    for (const ModRow &it : picked) m_modList->setRowSelected(it, true);
    if (!picked.isEmpty())
        m_modList->setCurrentItem(picked.first(), QItemSelectionModel::NoUpdate);

    saveModList();
    scheduleConflictScan();
}

// "Conflicts" submenu: one entry per mod this one shares files with, worded by
// what the click does rather than by the mechanism. The list shows who wins;
// this is how it gets changed without hunting for a row that may be hundreds
// of positions away.
void MainWindow::buildConflictMenu(QMenu *menu, ModRow item)
{
    if (!menu || !item) return;
    const QString path = item->data(ModRole::ModPath).toString();
    const conflict_direction::Directions d = m_conflicts.value(path);
    const QList<plugin_records::RecordClash> clashes = m_recordClashes.value(path);
    if (d.isEmpty() && clashes.isEmpty()) return;

    auto *sub = menu->addMenu(T("ctx_conflicts"));

    // Currently losing to these: moving below the counterpart flips it.
    for (const auto &c : d.overwrittenBy) {
        const QString target = c.path;
        sub->addAction(T("ctx_conflict_take_over").arg(c.name), this,
                       [this, item, target] {
            moveModAdjacentTo(item, target, /*after=*/true);
        });
    }
    // Currently winning against these: moving above hands the files back.
    for (const auto &c : d.overwrites) {
        const QString target = c.path;
        sub->addAction(T("ctx_conflict_give_way").arg(c.name), this,
                       [this, item, target] {
            moveModAdjacentTo(item, target, /*after=*/false);
        });
    }

    // Record clashes get no reorder entry: moving a row does not settle them,
    // the plugin load order does. Disabling one of the two is what the user
    // actually wants when a translation duplicates its original.
    QList<QPair<QString, QString>> reveal;   // (name, path)
    for (const auto &c : d.overwrittenBy + d.overwrites) reveal << qMakePair(c.name, c.path);
    for (const auto &c : clashes) {
        sub->addAction(T("ctx_conflict_disable_other").arg(c.modName), this,
                       [this, target = c.modPath] {
            m_undoStack->pushUndo();
            for (int i = 0; i < m_modList->count(); ++i) {
                ModRow row = m_modList->item(i);
                if (row->data(ModRole::ModPath).toString() != target) continue;
                row->setCheckState(Qt::Unchecked);
                break;
            }
            // itemChanged refreshes the counts and schedules the conflict
            // scan, but it has never saved. The toggle was being lost until
            // some later mutation happened to write the list out.
            saveModList();
        });
        reveal << qMakePair(c.modName, c.modPath);
    }

    sub->addSeparator();
    for (const auto &c : reveal) {
        const QString target = c.second;
        sub->addAction(T("ctx_conflict_reveal").arg(c.first), this,
                       [this, target] {
            for (int i = 0; i < m_modList->count(); ++i) {
                ModRow row = m_modList->item(i);
                if (row->data(ModRole::ModPath).toString() != target) continue;
                m_modList->clearSelection();
                m_modList->setRowSelected(row, true);
                m_modList->setCurrentItem(row);
                m_modList->scrollToItem(row, QAbstractItemView::PositionAtCenter);
                break;
            }
        });
    }
    menu->addSeparator();
}

void MainWindow::onContextMenu(const QPoint &pos)
{
    ModRow item = m_modList->itemAt(pos);
    QMenu menu(this);

    if (item) {
        bool isSep = mod_row::isSeparator(item);
        // Rename, on both kinds of row. The shortcut is shown, not bound:
        // this menu is built fresh on every right-click and thrown away
        // after, so its actions never reach the window and cannot race the
        // F2 in eventFilter.
        {
            auto *ren = menu.addAction(T("ctx_rename"), this,
                                       [this, item]{ beginInlineRename(item); });
            ren->setShortcut(QKeySequence(Qt::Key_F2));
            ren->setShortcutVisibleInContextMenu(true);
        }
        if (isSep) {
            menu.addAction(T("ctx_edit_separator"), this,
                [this, item]{ onEditSeparator(item); });

            bool collapsed = item->data(ModRole::Collapsed).toBool();
            menu.addAction(collapsed ? T("ctx_section_expand") : T("ctx_section_collapse"),
                this, [this, item, collapsed]{
                    m_undoStack->pushUndo();
                    collapseSection(item, !collapsed);
                    saveModList();
                });
            // And the whole list, where someone right-clicking a separator
            // will look for it.
            menu.addAction(T("menu_collapse_all"), this,
                           [this] { collapseAllSections(true); });
            menu.addAction(T("menu_expand_all"), this,
                           [this] { collapseAllSections(false); });

            auto toggleSection = [this, item](bool enable) {
                QList<int> rows;
                for (int i = m_modList->row(item) + 1; i < m_modList->count(); ++i) {
                    if (mod_row::isSeparator(m_modList->item(i))) break;
                    rows.append(i);
                }
                applyCheckState(rows, enable);
            };
            menu.addAction(T("ctx_section_enable_all"), this,
                           [toggleSection] { toggleSection(true); });
            menu.addAction(T("ctx_section_disable_all"), this,
                           [toggleSection] { toggleSection(false); });
        } else {
            // The rows every entry below acts on: the selection, with the
            // right-clicked row folded in. Worked out once, here, because
            // three entries further down answer the same question and one of
            // them used to answer it differently.
            QList<int> picked;
            {
                QList<int> selected;
                for (ModRow sel : m_modList->selectedItems())
                    selected.append(m_modList->row(sel));
                picked = bulk_check::contextTargets(m_model.all(), selected,
                                                    m_modList->row(item));
            }

            // Turn the selection on or off. Beside "all in section" above,
            // which is the same action with a different reach.
            if (!picked.isEmpty()) {
                menu.addAction(T("ctx_enable_selected").arg(picked.size()), this,
                               [this, picked] { applyCheckState(picked, true); });
                menu.addAction(T("ctx_disable_selected").arg(picked.size()), this,
                               [this, picked] { applyCheckState(picked, false); });
                menu.addSeparator();
            }

            // -- "Send to" submenu ---
            //   · Separator…   (searchable picker, only if any separator exists)
            //   · Top of modlist
            //   · Bottom of modlist
            // Top/Bottom are always available - they're useful regardless of
            // whether the user has set up separators yet.
            {
                bool hasAnySep = false;
                for (int i = 0; i < m_modList->count() && !hasAnySep; ++i)
                    hasAnySep = mod_row::isSeparator(m_modList->item(i));

                auto *sendMenu = menu.addMenu(T("ctx_send_to"));
                if (hasAnySep) {
                    sendMenu->addAction(T("ctx_send_to_separator"), this,
                                        &MainWindow::openSendToDialog);
                    sendMenu->addSeparator();
                }
                sendMenu->addAction(T("ctx_send_to_top"), this,
                                    [this]{ sendSelectedToEdge(true); });
                sendMenu->addAction(T("ctx_send_to_bottom"), this,
                                    [this]{ sendSelectedToEdge(false); });
                menu.addSeparator();
            }

            buildConflictMenu(&menu, item);

            const InstallStatus installStatus = mod_row::installStatusOf(item);
            if (installStatus == InstallStatus::Installed) {
                menu.addAction(T("ctx_open_folder"), this, [item]{
                    QString path = item->data(ModRole::ModPath).toString();
                    subprocess::startDetached("xdg-open", {path});
                });
                // View > Translation tools: with the tools hidden none of this
                // is offered. The data stays; the entries go.
                if (Settings::translationToolsVisible()) {
                    // Only on translations built here. Packaging is for
                    // publishing your own work; offering it on a mod someone else
                    // wrote is an invitation to re-upload it.
                    if (item->data(ModRole::IsGeneratedTranslation).toBool()) {
                        menu.addAction(T("ctx_package_mod"), this, [this, item]{
                            onPackageMod(item);
                        });
                    }

                    // A mod the scan flagged red carries text nothing translates -
                    // so the fix is offered on the spot, named for the language it
                    // would fix it in, bold so it reads as the answer to the red
                    // caption directly above the cursor. The generic entry stays
                    // for every other installed mod (state 1 = no translation).
                    // Work already started outranks the scan's verdict: "create"
                    // reads as "make a second one" to somebody four hundred strings
                    // in, and what they came for is the way back to it.
                    //
                    // Asked of the FILE, not ModRole::TranslationInProgress. That
                    // role is cleared whenever the untranslated-notices toggle goes
                    // off, and a menu entry disappearing because of a display
                    // setting - while the work and the editor are both fine - is a
                    // different bargain from a row losing its tint.
                    // A translation is not something to translate. Offering
                    // "Create translation" on "Glass Revamp - Spanish
                    // (Nerevarine)" is an offer to translate a Spanish mod into
                    // Spanish, and on Morrowind the scan reaches that state on its
                    // own - the near-verbatim guard refuses a lightly translated
                    // plugin as its own partner, so the row reads "no
                    // translation" and gets the bold create entry.
                    //
                    // The way back in is the SOURCE mod's editor: that is where
                    // the answers live, and building from there updates this very
                    // folder rather than making a second one.
                    if (ModRow src = translationSourceRowFor(item)) {
                        QAction *act = menu.addAction(
                            T("translate_review_source").arg(src->text().trimmed()),
                            this, [this, src]{ onTranslateMod(src); });
                        QFont f = act->font();
                        f.setBold(true);
                        act->setFont(f);
                    } else if (translation_mod::sourceModOf(item->text().trimmed()).isEmpty()
                               && !item->data(ModRole::IsGeneratedTranslation).toBool()) {

                    const auto tp = translationProgressStateFor(item);
                    // Gated on `saved`, shown as `done`. A mod whose rows the
                    // machine filled but nobody has read yet has plenty of work on
                    // file and zero of it vouched for; gating on `done` would make
                    // the way back into that work disappear.
                    if (tp.saved > 0) {
                        // Built already: the way back in is to REVIEW it, not to
                        // carry on with it, and "Create" would suggest a second
                        // one when Create updates the mod already built.
                        QAction *act = menu.addAction(
                            (tp.built ? T("translate_review")
                                      : T("translate_continue"))
                                .arg(tp.done).arg(tp.total),
                            this, [this, item]{ onTranslateMod(item); });
                        QFont f = act->font();
                        f.setBold(true);
                        act->setFont(f);
                    } else if (item->data(ModRole::TranslationState).toInt() == 1) {
                        // No language in the label. Naming one here meant naming
                        // the app's UI language, which is the language the mod is
                        // already in; the editor names the real target instead.
                        QAction *act = menu.addAction(
                            T("translate_create_here"),
                            this, [this, item]{ onTranslateMod(item); });
                        QFont f = act->font();
                        f.setBold(true);
                        act->setFont(f);
                    } else {
                        menu.addAction(T("translate_menu"), this, [this, item]{
                            onTranslateMod(item);
                        });
                    }
                    // else: a translation whose source is gone. Nothing
                    // translation-related is offered, because translating a
                    // translation is never the answer - the row is still
                    // openable and still packageable.
                    }

                    // Say by hand what the scan could not work out - a translation
                    // shipped under a name nothing matches, or a pairing it read
                    // backwards. Persisted, and it wins over the scan.
                    menu.addSeparator();
                    if (item->data(ModRole::TranslationAboveSource).toBool()) {
                        const QString partnerPath = item->data(ModRole::TranslationPartnerPath).toString();
                        const QString partnerName = item->data(ModRole::TranslationPartner).toString();
                        if (!partnerPath.isEmpty() && !partnerName.isEmpty()) {
                            menu.addAction(T("translate_move_below").arg(partnerName), this,
                                           [this, item, partnerPath] {
                                moveModAdjacentTo(item, partnerPath, /*after=*/true);
                            });
                        }
                    }
                    const QString declared = item->data(ModRole::TranslationOf).toString();
                    // Offered whenever the row is marked at all, however it got
                    // marked: the names now mark rows nobody asked about, and
                    // saying no to one of those has to be possible.
                    if (!declared.isEmpty() && declared != kNotATranslation) {
                        menu.addAction(T("translate_not_a_translation"), this,
                                       [this, item] {
                            // The sentinel, not an empty field: empty means
                            // "nobody has said", and the name pass would fill
                            // it straight back in. See modroles.h.
                            item->setData(ModRole::TranslationOf,          QString(kNotATranslation));
                            item->setData(ModRole::TranslationPartner,     QVariant());
                            item->setData(ModRole::TranslationPartnerPath, QVariant());
                            item->setData(ModRole::IsTranslationOfOther,   false);
                            item->setData(ModRole::TranslationAboveSource, false);
                            saveModList();
                            m_modList->viewport()->update();
                        });
                    } else if (item->data(ModRole::IsTranslationOfOther).toBool()) {
                        menu.addAction(T("translate_not_a_translation"), this,
                                       [this, item] {
                            item->setData(ModRole::TranslationOf,          QString(kNotATranslation));
                            item->setData(ModRole::TranslationPartner,     QVariant());
                            item->setData(ModRole::TranslationPartnerPath, QVariant());
                            item->setData(ModRole::IsTranslationOfOther,   false);
                            item->setData(ModRole::TranslationAboveSource, false);
                            saveModList();
                            m_modList->viewport()->update();
                        });
                    }
                    // And the submenu stays available even after a "no", so a
                    // wrong guess can be corrected rather than only silenced.
                    if (declared.isEmpty() || declared == kNotATranslation) {
                        QMenu *of = menu.addMenu(T("translate_is_translation_of"));
                        const QString selfPath = item->data(ModRole::ModPath).toString();
                        int offered = 0;
                        for (int r = 0; r < m_modList->count() && offered < 200; ++r) {
                            ModRow cand = m_modList->item(r);
                            if (cand == item) continue;
                            if (!mod_row::isMod(cand))
                                continue;
                            const QString path = cand->data(ModRole::ModPath).toString();
                            if (path.isEmpty() || path == selfPath) continue;
                            const QString custom = cand->data(ModRole::CustomName).toString();
                            const QString label  = custom.isEmpty() ? cand->text().trimmed()
                                                                    : custom;
                            of->addAction(label, this, [this, item, path] {
                                item->setData(ModRole::TranslationOf, path);
                                saveModList();
                                // The scan no-ops while the toggle is off, so
                                // without this a hand-set pairing stayed
                                // invisible until the user went and asked for
                                // a scan they had no reason to want.
                                applyTranslationPairs();
                                runTranslationScan();
                            });
                            ++offered;
                        }
                        of->setEnabled(offered > 0);
                    }
                }

                // Which of this mod's folders the game is told to load. A
                // compilation, an all-packages BAIN install or a texture pack
                // with 1024/ and 2048/ registers every one of them, and until
                // now that was invisible and unchangeable (GitHub issue #2).
                // Only worth offering when there is a choice to make.
                {
                    const QString modPath = item->data(ModRole::ModPath).toString();
                    const auto folders = dataFoldersOf(modPath);
                    if (folders.size() >= 2)
                        menu.addAction(T("ctx_choose_data_folders"), this,
                                       [this, modPath]{ chooseDataFolders(modPath); });

                    // A mod's grass is guessed from file and folder names, and
                    // a wrong guess is invisible: a plugin emitted as
                    // groundcover= is dropped from the load order, so it
                    // simply never runs. This is the way back, per mod, and it
                    // beats every rule. Offered on ANY mod with a plugin - it
                    // used to sit inside the folder-choice branch above, so a
                    // one-folder grass remover, the case it exists for, never
                    // got it - and only on OpenMW, where groundcover= is a
                    // thing; the other engines have no such line to be wrong in.
                    if (currentProfile().id == QStringLiteral("morrowind")) {
                        static const QStringList kGcExts{".esp", ".esm", ".omwaddon"};
                        QStringList              plugins;
                        for (const auto &p : m_scans->cachedDataFolders(modPath, kGcExts))
                            for (const QString &cf : p.second) plugins << cf;
                        if (!plugins.isEmpty()) {
                            bool allForced = true;
                            for (const QString &cf : plugins)
                                if (!m_contentPlugins.contains(cf)) allForced = false;
                            auto *act = menu.addAction(T("ctx_not_groundcover"));
                            act->setCheckable(true);
                            act->setChecked(allForced);
                            connect(act, &QAction::triggered, this,
                                    [this, plugins](bool on) {
                                        for (const QString &cf : plugins) {
                                            if (on)
                                                m_contentPlugins.insert(cf);
                                            else
                                                m_contentPlugins.remove(cf);
                                        }
                                        Settings::setContentPlugins(
                                            QStringList(m_contentPlugins.begin(),
                                                        m_contentPlugins.end()));
                                        saveModList(); // re-sync groundcover=/content=
                                    });
                        }
                    }
                }

                // Undeclared variant chooser (Main Menu Redone's
                // mainmenuwallpapers/ shape): the mod ships N alternatives and
                // its readme says "copy the one you want" - no FOMOD, no BAIN,
                // so no installer ever asked. Offer the choice here. The scan
                // is a handful of directory listings, cheap enough to run on
                // every menu open; the entry simply doesn't appear for the
                // overwhelming majority of mods that have no chooser.
                {
                    const auto chooser = variant_picker::find(
                        item->data(ModRole::ModPath).toString());
                    if (!chooser.dir.isEmpty()) {
                        menu.addAction(T("ctx_choose_variant"), this,
                                       [this, chooser]{
                            bool ok = false;
                            const QString chosen = QInputDialog::getItem(
                                this, T("variant_dialog_title"),
                                T("variant_dialog_label")
                                    .arg(QFileInfo(chooser.dir).fileName()),
                                chooser.options, 0, /*editable=*/false, &ok);
                            if (!ok || chosen.isEmpty()) return;
                            const auto res = variant_picker::apply(chooser, chosen);
                            if (!res.errors.isEmpty()) {
                                ui::warn(this, T("variant_dialog_title"),
                                         res.errors.join('\n'));
                                return;
                            }
                            statusBar()->showMessage(
                                T("variant_applied").arg(chosen).arg(res.copied), 5000);
                            // The mod's content changed on disk while its row
                            // did not, so a previous deployment is stale and
                            // nothing in the list can show it.
                            saveModList();
                            m_deployFlow->markDeployStale(modlistPath());
                        });
                    }
                }

                // Reinstall: only meaningful when we know the Nexus source.
                QString nexusUrl = item->data(ModRole::NexusUrl).toString();
                if (isNexusModUrl(nexusUrl)) {
                    auto *reinstallAct =
                    menu.addAction(T("ctx_reinstall"), this, [this, item]{
                        QString name = item->data(ModRole::CustomName).toString();
                        if (name.isEmpty()) name = item->text();

                        if (!ui::confirm(this, T("ctx_reinstall"),
                                T("reinstall_confirm").arg(name))) return;

                        // Still installed until the new copy lands: called
                        // "not installed" here, the save below took its
                        // plugins out of the load order, and a cancel in the
                        // file picker left it that way. The already-installed
                        // prompt skips this very row (confirmReinstallIfInstalled
                        // gets it as `except`), so nothing needs the pretence.
                        item->setData(ModRole::ModSize, QVariant());
                        item->setData(ModRole::HasMissingMaster, false);
                        item->setData(ModRole::MissingMasters, QStringList());
                        placeholder_state::restoreInteractiveFlags(item);
                        item->setText(name);
                        saveModList();

                        onInstallFromNexus(item);
                    });
#ifdef Q_OS_LINUX
                    // Freedesktop icon theme - falls back silently on DEs
                    // that lack both names.  Linux-only: Windows / macOS
                    // have no default theme so the lookup returns empty
                    // and the menu ends up with a gap instead of an icon.
                    reinstallAct->setIcon(
                        QIcon::fromTheme(QStringLiteral("view-refresh"),
                        QIcon::fromTheme(QStringLiteral("system-software-update"))));
#else
                    Q_UNUSED(reinstallAct);
#endif
                }

                menu.addAction(T("ctx_uninstall"), this, [this, item]{
                    QString path = item->data(ModRole::ModPath).toString();
                    QString name = item->data(ModRole::CustomName).toString();
                    if (name.isEmpty()) name = item->text();
                    if (!ui::confirm(this, T("ctx_uninstall"),
                        T("uninstall_confirm").arg(name))) return;

                    // Uninstall is remove plus rmdir, so it must not be less
                    // protective than remove. The row goes either way, so the
                    // hypothetical is the same shape: this row, gone.
                    {
                        const QList<deps::ModEntry> before =
                            deps::snapshot(m_model.all());
                        QList<deps::ModEntry> after = before;
                        const int row = m_modList->row(item);
                        if (row >= 0 && row < after.size())
                            after[row] = deps::ModEntry{};
                        QList<int> cascade;
                        const DepBreak choice = confirmDependencyBreakage(
                            before, after, T("dep_break_uninstall_body"),
                            T("dep_break_uninstall_also"), T("dep_break_leave"),
                            /*includeDisabled=*/true, {}, &cascade);
                        if (choice == DepBreak::Cancel) return;
                        // The cascade only turns the dependents off. Deleting
                        // somebody else's files off the back of one uninstall
                        // is a bigger promise than the button makes, and the
                        // rows stay in the list where the user can act on them.
                        if (choice == DepBreak::ProceedAndCascade) {
                            for (int r : cascade)
                                if (ModRow dep = m_modList->item(r))
                                    dep->setCheckState(Qt::Unchecked);
                        }
                    }

                    // Shared with another profile? Drop the row here but KEEP the
                    // files - another profile still points at this folder.
                    if (!path.isEmpty()
                        && modPathReferencedByOtherProfile(mod_sharing::cleanModPath(path))) {
                        // Undoable: the files are still there, so restoring the
                        // row restores the truth. The rmdir branch below is
                        // deliberately not - undo cannot un-delete a folder, and
                        // a restored row would claim "installed" while pointing
                        // at nothing.
                        m_undoStack->pushUndo();
                        m_modList->removeRow(m_modList->row(item));
                        saveModList();
                        ui::info(this, T("ctx_uninstall"), T("share_uninstall_kept_shared"));
                        return;
                    }
                    if (!path.isEmpty()) {
                        QDir dir(path);
                        if (dir.exists() && !dir.removeRecursively()) {
                            ui::warn(this, T("uninstall_error_title"), T("uninstall_error_body").arg(path));
                            return;
                        }
                    }
                    m_modList->removeRow(m_modList->row(item));
                    saveModList();
                });

                // Share this mod with another modlist profile (no file copy):
                // appends a row to that profile's modlist pointing at the same
                // folder, optionally carrying this profile's config.  Only when
                // the current game has more than one modlist profile.
                if (m_profiles && !m_profiles->isEmpty()
                    && m_profiles->current().modlistProfiles.size() > 1) {
                    auto *shareMenu = menu.addMenu(T("ctx_share_with_profile"));
                    const GameProfile &gp = m_profiles->current();
                    for (int pi = 0; pi < gp.modlistProfiles.size(); ++pi) {
                        if (pi == gp.activeModlistIdx) continue;   // skip the active one
                        const QString targetName = gp.modlistProfiles[pi].name;
                        const QString targetKey  = gp.id + QStringLiteral("__") + targetName;
                        shareMenu->addAction(targetName, this,
                            [this, item, targetKey, targetName]{
                            QString modName = item->data(ModRole::CustomName).toString();
                            if (modName.isEmpty()) modName = item->text();

                            QMessageBox box(this);
                            box.setWindowTitle(T("share_prompt_title"));
                            box.setIcon(QMessageBox::Question);
                            box.setText(T("share_prompt_body").arg(modName, targetName));
                            auto *copyBtn = box.addButton(T("share_prompt_copy"),
                                                          QMessageBox::AcceptRole);
                            auto *defBtn  = box.addButton(T("share_prompt_default"),
                                                          QMessageBox::ActionRole);
                            box.addButton(QMessageBox::Cancel);
                            box.setDefaultButton(copyBtn);
                            box.exec();
                            if (box.clickedButton() != copyBtn
                                && box.clickedButton() != defBtn) return;
                            shareModIntoProfile(item->entry(), targetKey,
                                                box.clickedButton() == copyBtn);
                        });
                    }
                }
            }
            if (installStatus == InstallStatus::NotInstalled) {
                QString nexusUrl = item->data(ModRole::NexusUrl).toString();
                const bool creation = creations::parseCreationUrl(nexusUrl).has_value();
                if (isNexusModUrl(nexusUrl)) {
                    // Bulk install: if multiple rows are selected, queue them
                    // all at once instead of forcing one-at-a-time clicks.
                    // The clicked row is always included even if it wasn't in
                    // the selection (matches Qt's usual right-click-on-unselected
                    // behaviour of treating the clicked row as the target).
                    QList<QUuid>            bulk;      // rows by id
                    QSet<ModRow >  bulkSet;
                    auto addIfEligible = [&](ModRow it) {
                        if (!it || bulkSet.contains(it)) return;
                        if (!mod_row::isMod(it)) return;
                        if (mod_row::installStatusOf(it) != InstallStatus::NotInstalled) return;
                        if (!isNexusModUrl(it->data(ModRole::NexusUrl).toString())) return;
                        bulk << mod_row::rowId(it);
                        bulkSet.insert(it);
                    };
                    addIfEligible(item);
                    for (ModRow sel : m_modList->selectedItems()) addIfEligible(sel);

                    if (bulk.size() > 1) {
                        menu.addAction(T("ctx_install_bulk").arg(bulk.size()), this,
                            [this, bulk]{
                                m_bulkInstall->enqueue(bulk);
                            });
                    } else {
                        menu.addAction(T("ctx_install"), this, [this, item]{
                            onInstallFromNexus(item);
                        });
                    }
                }

                // Non-Nexus placeholder: offer a Nexus search + local-file install.
                // A Bethesda.net Creation gets neither: the game downloads it
                // (its page action is added below, at every status).
                if (installStatus == InstallStatus::NotInstalled && !isNexusModUrl(nexusUrl)
                    && !creation) {
                    const QString srcUrl = item->data(ModRole::SourceUrl).toString();
                    if (!srcUrl.isEmpty()) {
                        // Known non-Nexus URL (GitHub release, etc.) stored on import.
                        menu.addAction(T("ctx_open_download_page"), this, [srcUrl] {
                            QDesktopServices::openUrl(QUrl(srcUrl));
                        });
                    } else {
                        // No stored URL - build a live Nexus search from the mod name.
                        QString displayName = item->data(ModRole::CustomName).toString();
                        if (displayName.isEmpty()) displayName = item->text();
                        const QString game = m_profiles->isEmpty()
                            ? QStringLiteral("morrowind") : currentProfile().id;
                        // Spaces encoded as '+' to match Nexus keyword search format.
                        const QString keyword = displayName.toLower().replace(' ', '+');
                        const QString searchUrl =
                            QString("https://www.nexusmods.com/games/%1/search?keyword=%2")
                                .arg(game, keyword);
                        menu.addAction(T("ctx_search_on_nexus"), this, [searchUrl] {
                            QDesktopServices::openUrl(QUrl(searchUrl));
                        });
                    }
                    menu.addAction(T("ctx_install_local"), this, [this, item] {
                        const QString path = QFileDialog::getOpenFileName(
                            this, T("ctx_install_local"),
                            QDir::homePath(),
                            T("install_archive_filter"));
                        if (path.isEmpty()) return;
                        if (const auto r = extractAndAdd(path, item); !r)
                            qCWarning(logging::lcInstall)
                                << "local install failed:" << r.error();
                    });
                }
            }
            QString nexusUrl = item->data(ModRole::NexusUrl).toString();
            if (!nexusUrl.isEmpty()) {
                const bool nexus = isNexusModUrl(nexusUrl);
                menu.addAction(nexus ? T("ctx_copy_nexus_url") : T("ctx_copy_url"), this,
                               [nexusUrl]{ QApplication::clipboard()->setText(nexusUrl); });
                if (creations::parseCreationUrl(nexusUrl)) {
                    menu.addAction(T("ctx_open_creation_page"), this, [nexusUrl]{
                        QDesktopServices::openUrl(QUrl(nexusUrl));
                    });
                }
                if (nexus) {
                    menu.addAction(T("ctx_view_changelog"), this, [this, item]{
                        onViewChangelog(item);
                    });
                }
            }
            if (installStatus == InstallStatus::Installing) {
                // Download phase (queued or transferring) is the queue's to
                // cancel; after the handoff the row belongs to the
                // InstallController (verify/extract), reached by its token.
                // Both cover the big-mod case where each phase runs minutes.
                const QUuid rowKey = mod_row::rowIdIfAny(item);
                if (!rowKey.isNull() && m_downloadQueue->isQueued(rowKey)) {
                    menu.addAction(T("ctx_cancel_download"), this, [this, rowKey]{
                        m_downloadQueue->cancelQueued(rowKey);
                    });
                } else if (!item->data(ModRole::InstallToken).toUuid().isNull()) {
                    menu.addAction(T("ctx_cancel_install"), this, [this, item]{
                        m_installCtl->cancelInstall(
                            item->data(ModRole::InstallToken).toUuid());
                    });
                }
            }
            if (installStatus != InstallStatus::Installing) { // don't allow toggling while installing
                // Reads as the plainest way to turn a mod off, and so it is
                // the one people reach for with a group selected - it took
                // only the row under the cursor and left the other four on.
                // Now it takes the same rows the counted pair above does,
                // which is what the two toggles below it already did.
                //
                // The direction still comes from the clicked row, since that
                // is what the label was read off: a mixed selection all ends
                // up the way that one is about to go.
                const bool turnOn = item->checkState() != Qt::Checked;
                menu.addAction(turnOn ? T("ctx_enable") : T("ctx_disable"),
                               this, [this, picked, turnOn]{
                    applyCheckState(picked, turnOn);
                });

                // Utility-mod toggle: mark frameworks/libraries (Skill
                // Framework, OAAB_Data) so they get a grey background, distinct
                // from content mods. First toggle shows an explainer, rest are
                // silent. With a multi-selection, all items follow the right-
                // clicked item's state.
                const bool isUtil = item->data(ModRole::IsUtility).toBool();
                const QList<ModRow > utilTargets = [&]{
                    QList<ModRow > sel;
                    for (ModRow it : m_modList->selectedItems())
                        if (mod_row::isMod(it))
                            sel << it;
                    if (!sel.contains(item)) sel.prepend(item);
                    return sel;
                }();
                menu.addAction(
                    isUtil ? T("ctx_unmark_utility") : T("ctx_mark_utility"),
                    this, [this, utilTargets, isUtil]{
                    if (!isUtil) {
                        if (!Settings::utilityExplainerSeen()) {
                            QMessageBox box(this);
                            box.setWindowTitle(T("utility_explainer_title"));
                            box.setIcon(QMessageBox::Information);
                            box.setText(T("utility_explainer_body"));
                            auto *okBtn = box.addButton(
                                T("utility_explainer_ok"),
                                QMessageBox::AcceptRole);
                            box.addButton(QMessageBox::Cancel);
                            box.setDefaultButton(okBtn);
                            box.exec();
                            if (box.clickedButton() != okBtn) return;
                            Settings::setUtilityExplainerSeen(true);
                        }
                    }
                    m_undoStack->pushUndo();
                    for (ModRow it : utilTargets) {
                        it->setData(ModRole::IsUtility, !isUtil);
                        m_modList->update(m_modList->indexFromItem(it));
                    }
                    saveModList();
                });

                // Favourite toggle: same as the hovering ★ icon, for users who
                // don't find the icon. No explainer - the gold star is obvious.
                const bool isFav = item->data(ModRole::IsFavorite).toBool();
                const QList<ModRow > favTargets = [&]{
                    QList<ModRow > sel;
                    for (ModRow it : m_modList->selectedItems())
                        if (mod_row::isMod(it))
                            sel << it;
                    if (!sel.contains(item)) sel.prepend(item);
                    return sel;
                }();
                menu.addAction(
                    isFav ? T("ctx_unmark_favorite") : T("ctx_mark_favorite"),
                    this, [this, favTargets, isFav]{
                    m_undoStack->pushUndo();
                    for (ModRow it : favTargets) {
                        it->setData(ModRole::IsFavorite, !isFav);
                        m_modList->update(m_modList->indexFromItem(it));
                    }
                    saveModList();
                });
            }
        }
        menu.addSeparator();
        // Precise placement: drop a new separator directly above the
        // right-clicked row.  Always a visible row, so it never lands inside a
        // collapsed neighbour's hidden children.  (The Mods menu / empty-space
        // "Add separator" appends at the end instead.)
        menu.addAction(T("ctx_add_separator_above"), this, [this, item]{
            addSeparatorAtRow(m_modList->row(item));
        });
        menu.addAction(T("ctx_remove"), this, &MainWindow::onRemoveSelected);
    } else {
        menu.addAction(T("ctx_add_separator"), this, &MainWindow::onAddSeparator);
        menu.addAction(T("ctx_add_mod"),       this, &MainWindow::onAddMod);
    }

    menu.exec(m_modList->viewport()->mapToGlobal(pos));
}

void MainWindow::onItemDoubleClicked(ModRow item)
{
    if (!item) return;

    if (mod_row::isSeparator(item)) {
        onEditSeparator(item);
    } else {
        // Mod: edit display name and personal annotation
        QDialog dlg(this);
        dlg.setWindowTitle(T("mod_edit_title"));
        dlg.setMinimumWidth(460);

        auto *layout    = new QVBoxLayout(&dlg);
        auto *form      = new QFormLayout;
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);

        QFileInfo fi(item->data(ModRole::ModPath).toString());
        QString storedName = item->data(ModRole::CustomName).toString();
        auto *nameEdit  = new QLineEdit(storedName.isEmpty() ? fi.fileName() : storedName);
        nameEdit->setPlaceholderText(fi.fileName());
        form->addRow(T("mod_edit_name"), nameEdit);

        auto *annotEdit = new QPlainTextEdit(item->data(ModRole::Annotation).toString());
        annotEdit->setPlaceholderText(T("mod_edit_annot_ph"));
        annotEdit->setMinimumHeight(96);
        annotEdit->setTabChangesFocus(true);
        form->addRow(T("mod_edit_annot"), annotEdit);

        auto *videoUrlEdit = new QLineEdit(item->data(ModRole::VideoUrl).toString());
        videoUrlEdit->setPlaceholderText("https://youtube.com/watch?v=...");
        form->addRow(T("mod_edit_video_url"), videoUrlEdit);

        // A mod installed by hand has no Nexus page, and until now nothing
        // could give it one: the page is written at install time or not at
        // all. Every update check skips such a row silently, so a mod can sit
        // in the list for a year, be "checked for updates" every week and
        // never once be looked at.
        auto *nexusUrlEdit = new QLineEdit(item->data(ModRole::NexusUrl).toString());
        nexusUrlEdit->setPlaceholderText(
            "https://www.nexusmods.com/skyrimspecialedition/mods/160748");
        form->addRow(T("mod_edit_nexus_url"), nexusUrlEdit);

        layout->addLayout(form);

        QString nexusUrl = item->data(ModRole::NexusUrl).toString();
        // Same question the context menu asks, same answer. On a translation
        // row the button reviews what it translates rather than offering to
        // translate a Spanish mod into Spanish.
        // With the translation tools hidden (View menu) neither button is
        // built, and the row below carries the page link alone.
        const bool translating = Settings::translationToolsVisible();
        ModRow const transSource = translating ? translationSourceRowFor(item) : ModRow();
        const auto tpHere =
            (translating && !transSource && mod_row::isInstalled(item))
                ? translationProgressStateFor(item)
                : TranslationProgressState{};
        const int startedHere = tpHere.saved;
        // Set by the continue button; acted on after the dialog's own accept
        // path has run - see below.
        bool continueTranslation = false;

        if (!nexusUrl.isEmpty() || startedHere > 0 || transSource) {
            auto *extraRow = new QHBoxLayout;
            if (!nexusUrl.isEmpty()) {
                const QString label = isNexusModUrl(nexusUrl) ? T("mod_edit_visit_page")
                    : creations::parseCreationUrl(nexusUrl) ? T("ctx_open_creation_page")
                                                           : T("ctx_open_url");
                auto *visitBtn = new QPushButton(label);
                connect(visitBtn, &QPushButton::clicked, &dlg, [nexusUrl]{
                    QDesktopServices::openUrl(QUrl(nexusUrl));
                });
                extraRow->addWidget(visitBtn);
            }
            if (transSource) {
                auto *revBtn = new QPushButton(
                    T("mod_edit_review_source").arg(transSource->text().trimmed()));
                revBtn->setToolTip(T("mod_edit_review_source_tip"));
                // Same deferral the continue button uses: the editor is a
                // large modal of its own, and a rename typed above is only
                // written when this dialog is accepted.
                connect(revBtn, &QPushButton::clicked, &dlg,
                        [&dlg, &continueTranslation]{
                    continueTranslation = true;
                    dlg.accept();
                });
                extraRow->addWidget(revBtn);
            } else if (startedHere > 0) {
                auto *contBtn = new QPushButton(
                    (tpHere.built ? T("mod_edit_review_translation")
                                  : T("mod_edit_continue_translation"))
                        .arg(tpHere.done).arg(tpHere.total));
                contBtn->setToolTip(tpHere.built
                    ? T("mod_edit_review_translation_tip")
                    : T("mod_edit_continue_translation_tip"));
                // Closes this dialog rather than opening the editor on top of
                // it. Two reasons: the editor is a large modal of its own, and
                // a rename typed above is only written when this one is
                // accepted - firing from inside would open the editor against
                // the name the user just changed.
                connect(contBtn, &QPushButton::clicked, &dlg,
                        [&dlg, &continueTranslation]{
                    continueTranslation = true;
                    dlg.accept();
                });
                extraRow->addWidget(contBtn);
            }
            extraRow->addStretch();
            layout->addLayout(extraRow);
        }

        // -- Dependency section ---
        // Build url→displayName map for all OTHER installed mods.
        QMap<QString, QString> urlToName;
        const int itemRow = m_modList->row(item);
        const QList<ModEntry> modRows = m_model.all();
        for (int i = 0; i < modRows.size(); ++i) {
            const ModEntry &it = modRows.at(i);
            if (i == itemRow) continue;
            if (!it.isMod()) continue;
            QString u = it.nexusUrl;
            if (!u.isEmpty()) urlToName[u] = it.displayName;
        }

        // "Depends on" - editable
        auto *depsGroup = new QGroupBox(T("mod_edit_deps_on"));
        auto *depsGroupLayout = new QVBoxLayout(depsGroup);
        auto *depsList = new QListWidget;
        depsList->setMaximumHeight(90);
        depsList->setSelectionMode(QAbstractItemView::SingleSelection);
        QStringList currentDeps = item->data(ModRole::DependsOn).toStringList();
        const QStringList currentOpt = item->data(ModRole::OptionalDeps).toStringList();
        // One row per requirement; the URL rides in UserRole as it always
        // has, and whether it is optional in the slot after it.
        auto paintDep = [](QListWidgetItem *di, bool optional) {
            const QString base = di->data(Qt::UserRole + 2).toString();
            di->setData(Qt::UserRole + 1, optional);
            di->setText(optional ? base + T("mod_edit_deps_optional_suffix") : base);
            QFont f = di->font();
            f.setItalic(optional);
            di->setFont(f);
        };
        for (const QString &url : currentDeps) {
            auto *di = new QListWidgetItem(depsList);
            di->setData(Qt::UserRole, url);
            di->setData(Qt::UserRole + 2, urlToName.value(url, url));
            paintDep(di, currentOpt.contains(url));
        }
        auto *depsButtons = new QHBoxLayout;
        auto *addDepBtn = new QPushButton(T("mod_edit_deps_add"));
        auto *remDepBtn = new QPushButton(T("mod_edit_deps_remove"));
        auto *optDepBtn = new QPushButton(T("mod_edit_deps_toggle_optional"));
        optDepBtn->setToolTip(T("mod_edit_deps_toggle_tip"));
        depsButtons->addWidget(addDepBtn);
        depsButtons->addWidget(remDepBtn);
        depsButtons->addWidget(optDepBtn);
        depsButtons->addStretch();
        depsGroupLayout->addWidget(depsList);
        depsGroupLayout->addLayout(depsButtons);
        layout->addWidget(depsGroup);

        connect(addDepBtn, &QPushButton::clicked, &dlg, [&]() {
            QStringList alreadyIn;
            for (int i = 0; i < depsList->count(); ++i)
                alreadyIn << depsList->item(i)->data(Qt::UserRole).toString();

            // Collect candidates sorted by display name (case-insensitive).
            // urlToName is keyed by URL (mod-ID order), which is unhelpful here.
            QList<QPair<QString,QString>> candidates; // {displayName, url}
            for (auto it2 = urlToName.begin(); it2 != urlToName.end(); ++it2) {
                if (alreadyIn.contains(it2.key())) continue;
                candidates.append({it2.value(), it2.key()});
            }
            std::sort(candidates.begin(), candidates.end(),
                      [](const QPair<QString,QString> &a, const QPair<QString,QString> &b) {
                          return a.first.compare(b.first, Qt::CaseInsensitive) < 0;
                      });

            QDialog picker(&dlg);
            picker.setWindowTitle(T("mod_edit_deps_pick"));
            picker.setMinimumWidth(380);
            picker.setMinimumHeight(420);
            auto *pl = new QVBoxLayout(&picker);
            auto *searchBox = new QLineEdit;
            searchBox->setPlaceholderText(T("mod_edit_deps_search"));
            searchBox->setClearButtonEnabled(true);
            pl->addWidget(searchBox);
            auto *pw = new QListWidget;
            auto populateList = [&](const QString &filter) {
                pw->clear();
                for (const auto &c : candidates) {
                    if (!filter.isEmpty()
                            && !c.first.contains(filter, Qt::CaseInsensitive))
                        continue;
                    auto *pi = new QListWidgetItem(c.first, pw);
                    pi->setData(Qt::UserRole, c.second);
                }
                if (pw->count() > 0) pw->setCurrentRow(0);
            };
            populateList(QString());
            connect(searchBox, &QLineEdit::textChanged, [&](const QString &t) {
                populateList(t);
            });
            pl->addWidget(pw);
            auto *pb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            pl->addWidget(pb);
            connect(pb, &QDialogButtonBox::accepted, &picker, &QDialog::accept);
            connect(pb, &QDialogButtonBox::rejected, &picker, &QDialog::reject);
            connect(pw, &QListWidget::itemDoubleClicked, &picker, &QDialog::accept);
            searchBox->setFocus();
            if (picker.exec() != QDialog::Accepted) return;
            auto *sel = pw->currentItem();
            if (!sel) return;
            auto *ni = new QListWidgetItem(depsList);
            ni->setData(Qt::UserRole, sel->data(Qt::UserRole));
            ni->setData(Qt::UserRole + 2, sel->text());
            // Hard until said otherwise - the same default a list written
            // before any of this existed carries.
            paintDep(ni, false);
        });

        connect(remDepBtn, &QPushButton::clicked, &dlg, [&]() {
            delete depsList->currentItem();
        });
        connect(optDepBtn, &QPushButton::clicked, &dlg, [&]() {
            if (QListWidgetItem *cur = depsList->currentItem())
                paintDep(cur, !cur->data(Qt::UserRole + 1).toBool());
        });

        // "Required by" - read-only reverse lookup combining declared
        // DependsOn links and plugin MAST headers, so resource packs and
        // frameworks show who uses them even when no DependsOn URL was saved.
        bool checkedPlugins = false;
        QHash<int, deps::ModPlugins> pluginsByIdx;
        if (!m_profiles->isEmpty()) {
            const GameAdapter *adapter = GameAdapterRegistry::find(currentProfile().id);
            const bool bethesdaPlugins = adapter && listsPluginsTxt(adapter->loadOrderStyle());
            const bool openmwPlugins   = adapter && adapter->loadOrderStyle() == LoadOrderStyle::OpenMW
                                         && m_scans != nullptr;

            auto readMastersFor = [this](const QString &pluginPath) -> QStringList {
                return m_loadCtl ? m_loadCtl->cachedMasters(pluginPath)
                                 : plugins::readMasters(pluginPath).names;
            };

            auto collectModPlugins = [&](const ModEntry &entry, bool readMasters) -> deps::ModPlugins {
                deps::ModPlugins mp;
                if (!entry.isMod() || !entry.isInstalled() || entry.modPath.isEmpty())
                    return mp;
                if (bethesdaPlugins) {
                    static const QStringList kFilters = {
                        QStringLiteral("*.esp"), QStringLiteral("*.esm"), QStringLiteral("*.esl")
                    };
                    const QDir root(install_layout::deployRoot(entry.modPath, m_modsDir));
                    QDir pluginDir = root;
                    QStringList files = pluginDir.entryList(kFilters, QDir::Files);
                    if (files.isEmpty()) {
                        for (const QString &sub : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                            if (sub.compare(QLatin1String("data"), Qt::CaseInsensitive) == 0) {
                                QDir subDir(root.filePath(sub));
                                QStringList subFiles = subDir.entryList(kFilters, QDir::Files);
                                if (!subFiles.isEmpty()) {
                                    pluginDir = subDir;
                                    files = std::move(subFiles);
                                    break;
                                }
                            }
                        }
                    }
                    mp.shipped = files;
                    if (readMasters) {
                        for (const QString &f : files)
                            mp.requiredMasters.append(readMastersFor(pluginDir.filePath(f)));
                    }
                } else if (openmwPlugins) {
                    static const QStringList kExts = {
                        QStringLiteral(".esp"), QStringLiteral(".esm"), QStringLiteral(".omwaddon")
                    };
                    for (const auto &dir : m_scans->cachedDataFolders(entry.modPath, kExts)) {
                        const QDir d(dir.first);
                        for (const QString &f : dir.second) {
                            mp.shipped.append(f);
                            if (readMasters)
                                mp.requiredMasters.append(readMastersFor(d.filePath(f)));
                        }
                    }
                }
                return mp;
            };

            if ((bethesdaPlugins || openmwPlugins)
                && itemRow >= 0 && itemRow < modRows.size()) {
                deps::ModPlugins targetPlugins = collectModPlugins(modRows.at(itemRow), false);
                if (!targetPlugins.shipped.isEmpty()) {
                    checkedPlugins = true;
                    pluginsByIdx.insert(itemRow, std::move(targetPlugins));
                    for (int i = 0; i < modRows.size(); ++i) {
                        if (i == itemRow) continue;
                        deps::ModPlugins other = collectModPlugins(modRows.at(i), true);
                        if (!other.shipped.isEmpty() || !other.requiredMasters.isEmpty())
                            pluginsByIdx.insert(i, std::move(other));
                    }
                }
            }
        }

        const QList<deps::ModEntry> snap = deps::snapshot(modRows);
        const QList<deps::Dependent> dependents =
            deps::findDependents(snap, itemRow, pluginsByIdx);

        auto *usedGroup  = new QGroupBox(T("mod_edit_required_by"));
        auto *usedLayout = new QVBoxLayout(usedGroup);
        if (dependents.isEmpty()) {
            auto *noneLabel = new QLabel(
                checkedPlugins ? T("mod_edit_required_by_none_plugins")
                               : T("mod_edit_required_by_none"));
            noneLabel->setWordWrap(true);
            QPalette pal = noneLabel->palette();
            pal.setColor(QPalette::WindowText,
                         pal.color(QPalette::Disabled, QPalette::WindowText));
            noneLabel->setPalette(pal);
            usedLayout->addWidget(noneLabel);
        } else {
            QList<deps::Dependent> activeDeps;
            QList<deps::Dependent> inactiveDeps;
            for (const deps::Dependent &d : dependents) {
                if (d.enabled && d.installed) activeDeps.append(d);
                else                          inactiveDeps.append(d);
            }

            auto populateDepBox = [&](const QString &title,
                                      const QList<deps::Dependent> &rows,
                                      const QString &emptyText,
                                      bool mutedRows) {
                auto *box = new QGroupBox(title);
                auto *bl  = new QVBoxLayout(box);
                bl->setContentsMargins(6, 4, 6, 6);
                if (rows.isEmpty()) {
                    auto *emptyLbl = new QLabel(emptyText);
                    QPalette pal = emptyLbl->palette();
                    pal.setColor(QPalette::WindowText,
                                 pal.color(QPalette::Disabled, QPalette::WindowText));
                    emptyLbl->setPalette(pal);
                    bl->addWidget(emptyLbl);
                } else {
                    auto *lw = new QListWidget;
                    lw->setMaximumHeight(85);
                    lw->setSelectionMode(QAbstractItemView::NoSelection);
                    lw->setEditTriggers(QAbstractItemView::NoEditTriggers);
                    lw->setFocusPolicy(Qt::NoFocus);
                    const QColor mutedText =
                        lw->palette().color(QPalette::Disabled, QPalette::Text);
                    for (const deps::Dependent &d : rows) {
                        QString label = d.displayName;
                        if (!d.neededMasters.isEmpty()) {
                            label += T("mod_edit_required_by_needs_master")
                                         .arg(d.neededMasters.join(QStringLiteral(", ")));
                        } else if (d.optionalOnly) {
                            label += T("mod_edit_deps_optional_suffix");
                        }
                        if (!d.installed)
                            label += T("mod_edit_required_by_not_installed");

                        auto *uiItem = new QListWidgetItem(label, lw);
                        if (mutedRows || d.optionalOnly) {
                            QFont f = uiItem->font();
                            f.setItalic(true);
                            uiItem->setFont(f);
                        }
                        if (mutedRows)
                            uiItem->setForeground(mutedText);
                    }
                    bl->addWidget(lw);
                }
                usedLayout->addWidget(box);
            };

            populateDepBox(T("mod_edit_required_by_active").arg(activeDeps.size()),
                           activeDeps, T("mod_edit_required_by_active_none"),
                           /*mutedRows=*/false);
            populateDepBox(T("mod_edit_required_by_inactive").arg(inactiveDeps.size()),
                           inactiveDeps, T("mod_edit_required_by_inactive_none"),
                           /*mutedRows=*/true);
        }
        layout->addWidget(usedGroup);
        // -- End dependency section ---

        auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        layout->addWidget(btns);
        connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

        if (dlg.exec() != QDialog::Accepted) return;
        m_undoStack->pushUndo();

        QString newName = nameEdit->text().trimmed();
        QString annot   = annotEdit->toPlainText().trimmed();
        QString videoUrl = videoUrlEdit->text().trimmed();
        if (!videoUrl.isEmpty() && !QUrl(videoUrl).isValid())
            videoUrl.clear();

        // Same rule F2 uses: empty, or the folder's own name, is a reset.
        // This dialog keeps its own undo step (it writes the annotation and
        // the URLs in the same breath) so it does not go through
        // applyRowRename - only the meaning is shared.
        const mod_row::Rename rn = mod_row::renameFor(item.entry(), newName);
        item->setText(rn.display);
        item->setData(ModRole::CustomName, rn.customName);
        item->setData(ModRole::Annotation, annot);
        if (!videoUrl.isEmpty())
            item->setData(ModRole::VideoUrl, videoUrl);
        else
            item->setData(ModRole::VideoUrl, QVariant());

        // Cleared on purpose, kept when it parses as a mod page, and refused
        // with a reason otherwise: a page the update check cannot read is
        // worse than none, because the row then looks checkable and is not.
        const QString typedNexusUrl = nexusUrlEdit->text().trimmed();
        if (typedNexusUrl.isEmpty()) {
            item->setData(ModRole::NexusUrl, QVariant());
        } else if (parseNexusModUrl(typedNexusUrl)) {
            item->setData(ModRole::NexusUrl, typedNexusUrl);
        } else if (typedNexusUrl != nexusUrl) {
            ui::info(this, T("mod_edit_title"), T("mod_edit_nexus_url_bad"));
        }

        // Save updated dependency list
        QStringList newDeps;
        for (int i = 0; i < depsList->count(); ++i)
            newDeps << depsList->item(i)->data(Qt::UserRole).toString();
        QStringList newOptional;
        for (int i = 0; i < depsList->count(); ++i)
            if (depsList->item(i)->data(Qt::UserRole + 1).toBool())
                newOptional << depsList->item(i)->data(Qt::UserRole).toString();
        item->setData(ModRole::DependsOn, newDeps);
        item->setData(ModRole::OptionalDeps, newOptional);

        QString modPath = item->data(ModRole::ModPath).toString();
        item->setToolTip(annot.isEmpty() ? modPath : modPath + "\n\n" + annot);
        m_modList->update(m_modList->indexFromItem(item));
        saveModList();

        // Last, so the rename above is already written: the editor opens on
        // the mod as it now is, and its progress file is found under the mod
        // page rather than under a name that just changed.
        if (continueTranslation) onTranslateMod(item);
    }
}

void MainWindow::onSortSeparators()
{
    auto newOrder = modlist_sort::showReorderSeparatorsDialog(this, m_modList);
    if (newOrder.isEmpty()) return;

    checkpointBeforeSort();   // recoverable pre-sort checkpoint

    // A deliberate structural reorder commits the current display as the new
    // saved order (clears any temporary view sort without restoring it).
    dropViewSortKeepingOrder();
    m_undoStack->pushUndo();

    // The dialog's order, as a permutation of the current rows.
    QList<int> order;
    order.reserve(newOrder.size());
    for (const ModRow &it : newOrder) order.append(m_modList->row(it));
    m_model.reorder(order);

    saveModList();
    updateSectionCounts();
    scheduleConflictScan();
}

void MainWindow::clearViewSortState()
{
    // Cosmetic reset for list rebuilds (load / profile switch / new): drop the
    // banner + flag. Correctness doesn't depend on this - the rebuilt rows carry
    // no SortAnchor stamps, so rowOrderForPersist already returns identity.
    m_viewSortActive = false;
    if (m_notify) m_notify->hideSticky();
}

void MainWindow::enterViewSort()
{
    // Re-stamp only if the rows aren't already stamped from an earlier sort this
    // session; otherwise the current (already-sorted) order would be recorded as
    // the saved baseline. Keying off the rows (not just m_viewSortActive) also
    // means a stale flag after a list rebuild can't corrupt the saved order.
    bool anyStamped = false;
    for (int i = 0; i < m_modList->count(); ++i)
        if (m_modList->item(i)->data(ModRole::SortAnchor).isValid()) { anyStamped = true; break; }

    if (!anyStamped) {
        // Stamp each row's current index as its saved position. Block signals so
        // the bulk setData doesn't fire the itemChanged handler once per row.
        const QSignalBlocker blocker(m_modList);
        for (int i = 0; i < m_modList->count(); ++i)
            m_modList->item(i)->setData(ModRole::SortAnchor, static_cast<qint64>(i));
    }
    m_viewSortActive = true;
}

void MainWindow::dropViewSortKeepingOrder()
{
    if (!m_viewSortActive) return;
    {
        const QSignalBlocker blocker(m_modList);
        for (int i = 0; i < m_modList->count(); ++i)
            m_modList->item(i)->setData(ModRole::SortAnchor, QVariant());
    }
    m_viewSortActive = false;
    if (m_notify) m_notify->hideSticky();
}

void MainWindow::resetToSavedOrder()
{
    if (!m_viewSortActive) return;

    // Reorder the rows back to the stamped saved order; unstamped rows (added
    // mid-sort) trail. The stamps go with it.
    const QList<int> order = rowOrderForPersist();
    {
        const QSignalBlocker blocker(m_modList);
        m_model.reorder(order);
        for (int i = 0; i < m_modList->count(); ++i)
            m_modList->item(i)->setData(ModRole::SortAnchor, QVariant());
    }
    m_viewSortActive = false;

    // Re-collapse the sections that were collapsed (mirrors loadModList's
    // post-build pass), in case a hidden row was left showing.
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow sep = m_modList->item(i);
        if (mod_row::isSeparator(sep)
                && sep->data(ModRole::Collapsed).toBool())
            collapseSection(sep, true);
    }

    if (m_notify) m_notify->hideSticky();
    if (m_sizeSortBtn) m_sizeSortBtn->setText(m_sizeSortAsc ? T("col_size_asc") : T("col_size_desc"));
    if (m_dateSortBtn) m_dateSortBtn->setText(m_dateSortAsc ? T("col_date_added_asc") : T("col_date_added_desc"));
    updateModCount();
    updateSectionCounts();
    statusBar()->showMessage(T("status_view_sort_reset"), 3000);
}

void MainWindow::onSortBySize()
{
    checkpointBeforeSort();   // recoverable pre-sort checkpoint
    if (sender() == m_sizeSortBtn)
        m_sizeSortAsc = !m_sizeSortAsc;
    m_sizeSortBtn->setText(m_sizeSortAsc ? T("col_size_asc") : T("col_size_desc"));

    // View-only: stamp the saved order once, then reorder just the display. The
    // saved load order is emitted by rowOrderForPersist() on the next save, so
    // there is deliberately no saveModList() here.
    enterViewSort();
    modlist_sort::bySize(&m_model, m_sizeSortAsc);
    updateSectionCounts();

    if (m_notify) m_notify->showSticky(T("viewsort_banner"), QStringLiteral("#7a5c17"));
    statusBar()->showMessage(
        m_sizeSortAsc ? T("status_sorted_size_asc") : T("status_sorted_size_desc"),
        3000);
}

void MainWindow::updateSectionCounts()
{
    // Pass 1: does ANY mod anywhere in the list have an update waiting or on
    // its way? When yes, every separator wears the grey "not done yet" wash
    // until the last one lands - a single update greys the whole
    // scaffolding on purpose, so one in a collapsed or far-away section is
    // not missed. Pass 2, per section: the on/total tallies, and whether
    // THIS section holds one of those updates, which the delegate draws as
    // an arrow beside the name - the grey says something is unfinished, the
    // arrow says where.
    bool anyUpdate = false;
    for (const ModEntry &it : m_model.all())
        if (it.isMod() && it.updateAvailable) {
            anyUpdate = true;
            break;
        }

    ModRow currentSep = nullptr;
    int active = 0, total = 0;
    bool   sectionUpdate = false;
    auto flush = [&]() {
        if (!currentSep) return;
        currentSep->setData(ModRole::ActiveCount,  active);
        currentSep->setData(ModRole::TotalCount,   total);
        currentSep->setData(ModRole::SepHasUpdate, sectionUpdate);
        currentSep->setData(ModRole::SepAnyUpdate, anyUpdate);
    };
    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow it = m_modList->item(i);
        if (mod_row::isSeparator(it)) {
            flush();
            currentSep = it;
            active = total = 0;
            sectionUpdate  = false;
        } else {
            ++total;
            if (it->checkState() == Qt::Checked) ++active;
            if (it->data(ModRole::UpdateAvailable).toBool()) sectionUpdate = true;
        }
    }
    flush();
    m_modList->viewport()->update();
}

void MainWindow::onSortByDate()
{
    checkpointBeforeSort();   // recoverable pre-sort checkpoint
    // Menu actions pre-set m_dateSortAsc; only the header button toggles.
    if (sender() == m_dateSortBtn)
        m_dateSortAsc = !m_dateSortAsc;
    m_dateSortBtn->setText(m_dateSortAsc
        ? T("col_date_added_asc")
        : T("col_date_added_desc"));

    // View-only sort (see onSortBySize): reorders the display, never the saved
    // order. No saveModList() - rowOrderForPersist() keeps disk canonical.
    enterViewSort();
    modlist_sort::byDate(&m_model, m_dateSortAsc);
    updateSectionCounts();

    if (m_notify) m_notify->showSticky(T("viewsort_banner"), QStringLiteral("#7a5c17"));
    statusBar()->showMessage(
        m_dateSortAsc ? T("status_sorted_asc") : T("status_sorted_desc"), 3000);
}

namespace {

QString vanillaDataFolder();

// The base game's own game settings, so a mod's re-saved copy of one can be
// told from a setting it meant to change.
//
// Built once and kept: it is a walk of Morrowind.esm and its expansions (about
// 94 MB), which is cheap enough to do but not per mod. Rebuilding it costs
// nothing in correctness - the answer only changes when the user reinstalls
// the game - so there is no invalidation here beyond the process lifetime.
//
// An empty table is a legitimate outcome: a Bethesda-engine profile has no
// openmw.cfg, and vanilla_text::isDirty still answers from the value alone.
const vanilla_text::Table &vanillaText()
{
    return vanilla_text::cached(vanillaDataFolder());
}

// Where the base game lives, or empty when there is none to find.
//
// Split from the table so the coverage scan can be handed the PATH and build
// the table on its own worker - the 94 MB walk must not come back to the UI
// thread. The caching itself moved into vanilla_text::cached, which guards it
// properly; what stood here was a plain `static bool loaded` flag that ordered
// nothing and would have let a worker read a half-built table.
QString vanillaDataFolder()
{
    QFile cfg(openmw_paths::configFile(QStringLiteral("openmw.cfg")));
    if (!cfg.open(QIODevice::ReadOnly | QIODevice::Text)) return {};

    const openmw::ImportEntries entries =
        openmw::parseConfigEntries(QString::fromUtf8(cfg.readAll()));
    cfg.close();

    for (const QString &p : entries.dataPaths)
        if (openmw::looksLikeVanillaDataFolder(p)) return p;
    return {};
}

// Everything onTranslateMod needs off the disk, gathered on a WORKER.
//
// Extracting every plugin of a mod is a full read of each one, and the first
// call also builds the vanilla table - a walk of Morrowind and its expansions,
// about 94 MB. Both used to run on the UI thread, so on a Project
// Cyrodiil-sized mod the app froze before the dialog even opened: the very
// first thing the translate workflow showed a user was a hang.
//
// Value types only, nothing Qt-widget shaped, so the whole struct crosses the
// thread boundary by copy. vanillaText() is safe to call here: it is a magic
// static, so a concurrent first call from anywhere serialises on construction
// and every later call reads an immutable table.
struct TranslateGather {
    QList<TranslatableString>         strings;
    translation_mod::EncodingByPlugin encodings;
    QSet<QString>                     vanillaAnswers;
    bool sawPlugin    = false;
    bool sawLocalized = false;
};

TranslateGather gatherTranslateStrings(const QString &modPath,
                                       std::shared_ptr<std::atomic<bool>> cancel)
{
    TranslateGather g;

    // Which source texts the base game already says, for the very records that
    // carry them. Kept per TEXT rather than per key because the dialog dedupes
    // rows by text - and false wins on merge: one record that wrote this text
    // itself disqualifies the text everywhere, which errs towards asking.
    QHash<QString, bool> vanillaSaysIt;
    const auto noteVanilla = [&](const QString &key, const QString &text) {
        if (!vanilla_text::isDisplayNameKey(key)) return;
        const bool mine = !vanillaText().saysExactly(key, text);
        auto it = vanillaSaysIt.find(text);
        if (it == vanillaSaysIt.end()) vanillaSaysIt.insert(text, !mine);
        else if (mine)                 *it = false;
    };

    QDirIterator dit(modPath, QDir::Files | QDir::NoDotAndDotDot,
                     QDirIterator::Subdirectories);
    while (dit.hasNext()) {
        // Between plugins, not mid-extract: one plugin is the unit of work,
        // and a cancelled gather is thrown away wholesale anyway.
        if (cancel && cancel->load()) return g;
        dit.next();
        const QString lower = dit.fileName().toLower();
        if (!lower.endsWith(QLatin1String(".esp"))
         && !lower.endsWith(QLatin1String(".esm"))
         && !lower.endsWith(QLatin1String(".esl"))) continue;
        g.sawPlugin = true;

        const auto set = plugin_strings::extract(dit.filePath());
        if (!set.valid) continue;
        // A localized plugin keeps its text in Strings/<plugin>_<lang>.* and
        // holds only string IDs, so there is nothing here to edit. That is a
        // different fact from "carries no text", and saying the latter next to
        // a red "no translation" caption made the manager contradict itself.
        if (set.localized) { g.sawLocalized = true; continue; }
        const QString rel = QDir(modPath).relativeFilePath(dit.filePath());
        g.encodings.insert(rel, set.encoding);
        for (auto it = set.byKey.cbegin(); it != set.byKey.cend(); ++it) {
            // A GMST the mod did not actually change is the base game
            // talking, and a translation mod loads AFTER the mod - so
            // translating one replaces that setting for the whole game.
            // Daedric Maul is one weapon and 72 re-saved settings; it
            // offered 27 rows and earned a rate-limit block reaching for
            // them. See vanilla_text.h.
            const QString setting = vanilla_text::settingOfKey(it.key());
            // Two different refusals. isDirty is "this is the base game
            // talking"; holdsObjectId is "this is not text at all" - a setting
            // whose value names a creature or a bound item, which a mod may
            // well have changed on purpose and which still must never be
            // translated, or the spell it drives quietly stops working.
            if (!setting.isEmpty()
                && (vanilla_text::isDirty(setting, it.value(), vanillaText())
                    || vanilla_text::holdsObjectId(setting))) {
                continue;
            }
            noteVanilla(it.key(), it.value());
            g.strings.append({rel, it.key(), it.value(), false});
        }
        for (auto it = set.auxByKey.cbegin(); it != set.auxByKey.cend(); ++it) {
            noteVanilla(it.key(), it.value());
            g.strings.append({rel, it.key(), it.value(), true});
        }
    }

    for (auto it = vanillaSaysIt.cbegin(); it != vanillaSaysIt.cend(); ++it)
        if (it.value()) g.vanillaAnswers.insert(it.key());
    return g;
}

} // namespace

QString translationRulesPathFor(const QString &language)
{
    return resolveUserStatePath(
        QStringLiteral("translation_rules_%1.txt").arg(
            language.isEmpty() ? QStringLiteral("default") : language));
}

// First use of the vanilla table pays for the 94 MB walk. Do it on a worker at
// startup, so by the time anybody opens the translate editor the table is a
// cache hit - and if they beat the worker to it, the magic static makes them
// wait for construction rather than redo it, which is never worse than today.
void MainWindow::warmVanillaTextAsync()
{
    (void)QtConcurrent::run([] { (void)vanillaText(); });
}

// The path, for the coverage scan to build its own table from on its worker.
// Cheap: one small config read, no plugin walking.
QString MainWindow::vanillaDataFolderPath() const
{
    return vanillaDataFolder();
}

void MainWindow::onTranslateMod(ModRow item)
{
    if (!item) return;
    // Handed a translation mod, work on what it translates. Checked here as
    // well as in the menus: a gate that lives only in the UI that draws it is
    // one keyboard shortcut away from not existing - the same reason
    // onPackageMod re-asks its own question.
    //
    // Diverting the ITEM rather than special-casing further down is what keeps
    // everything else right for free: the progress file, the dialog title,
    // build()'s output folder and the insert-below-the-source row all stay
    // keyed on the source mod.
    if (ModRow src = translationSourceRowFor(item)) item = src;

    const QString modPath = item->data(ModRole::ModPath).toString();
    const QString modName = item->text().trimmed();
    if (modPath.isEmpty() || !QDir(modPath).exists()) return;

    // Target the same language the untranslated scan judges against, so what
    // the toggle marks red is what this dialog offers to fix. This is the one
    // action that cannot proceed without an answer, so it is where the
    // one-time question gets asked.
    const QString language = ensureTranslationLanguage();
    if (language.isEmpty()) return;   // cancelled the language prompt

    // The disk work - every plugin extracted, the vanilla table consulted -
    // runs on a worker behind a cancellable progress dialog, following
    // conflict_inspector's shape. minimumDuration keeps the dialog invisible
    // for the small mods that dominate; a big one shows a spinner instead of
    // freezing the whole window before it even opens.
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    QProgressDialog progress(T("translate_scanning").arg(modName),
                             T("translate_scanning_cancel"), 0, 0, this);
    progress.setWindowTitle(T("translate_title").arg(modName));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(150);
    progress.setAutoClose(false);
    progress.setAutoReset(false);

    QFutureWatcher<TranslateGather> watcher;
    connect(&watcher, &QFutureWatcherBase::finished,
            &progress, &QProgressDialog::accept);
    connect(&progress, &QProgressDialog::canceled, &progress,
            [cancel] { cancel->store(true); });

    watcher.setFuture(QtConcurrent::run(gatherTranslateStrings, modPath, cancel));
    progress.exec();
    watcher.waitForFinished();   // the worker must be done before `g` is read
    if (cancel->load()) return;

    const TranslateGather g = watcher.result();
    const QList<TranslatableString>         &strings   = g.strings;
    const translation_mod::EncodingByPlugin &encodings = g.encodings;

    if (!g.sawPlugin) {
        ui::info(this, T("translate_title").arg(modName),
                 T("translate_no_plugin").arg(modName));
        return;
    }
    if (strings.isEmpty()) {
        ui::info(this, T("translate_title").arg(modName),
                 g.sawLocalized ? T("translate_localized").arg(modName)
                                : T("translate_no_strings").arg(modName));
        return;
    }

    // One memory per language, shared across every game and mod - the point is
    // that "Bandit Chief" is answered once, not once per modlist.
    const QString memPath = resolveUserStatePath(
        QStringLiteral("translation_memory_%1.json").arg(
            language.isEmpty() ? QStringLiteral("default") : language));
    translation_store::Memory memory;
    memory.load(memPath);

    // Rules live beside the memory and are per language, since a rule is a
    // decision about English -> that language, not about this mod.
    const QString rulesPath = translationRulesPathFor(language);

    // Half-finished work, per mod and per language, so a big mod can be done
    // fifteen strings at a time over a month. Shared helper: the context menu
    // and the untranslated scan must resolve the very same file.
    const QString progressPath = translationProgressPathFor(item);

    TranslateDialog dlg(modName, strings, language, &memory, rulesPath,
                        progressPath, g.vanillaAnswers, this);
    if (dlg.exec() != QDialog::Accepted) {
        // A cancel really is a cancel: nothing typed reaches the memory.
        return;
    }
    // A Scribe import is the user's own years of work; losing it because they
    // saved rather than built would be silly. Both exits keep it.
    //
    // And SAY SO if the write fails. This is the shared memory - the answers a
    // human vouched for, feeding every future mod - and a full disk is not a
    // hypothesis on this machine. Swallowing the false here loses them without
    // a sound.
    if (dlg.memoryChanged() && !memory.save(memPath))
        ui::warn(this, T("translate_title").arg(modName),
                 T("translate_memory_save_failed").arg(memPath));

    // Saved, not shipped. No mod is built, no row is added, openmw.cfg is not
    // touched - the point of the button is that a day's work costs none of
    // that.
    if (dlg.outcome() == TranslateDialog::Outcome::Saved) return;

    const QString modsDir = m_profiles->isEmpty()
        ? QString() : m_profiles->current().modsDir;
    const auto built = translation_mod::build(modPath, modName, modsDir,
                                              language, dlg.replacements(),
                                              encodings);
    if (!built.ok) {
        ui::warn(this, T("translate_title").arg(modName),
                 T("translate_failed").arg(built.error));
        return;
    }

    // Re-running the editor UPDATES the translation rather than adding another
    // one. build() reuses the folder of the same name, so a second list row
    // would be two rows pointing at one folder - and translating a big mod
    // over a month means running this thirty times. Match on the folder
    // first, which is the identity that matters, then on the name nameFor()
    // would have given it.
    const QString wanted = translation_mod::nameFor(modName, language);
    ModRow existing = nullptr;
    for (int i = 0; i < m_modList->count() && !existing; ++i) {
        ModRow cand = m_modList->item(i);
        if (!mod_row::isMod(cand)) continue;
        if (cand->data(ModRole::ModPath).toString() == built.modPath
            || cand->text().trimmed() == wanted)
            existing = cand;
    }

    if (existing) {
        // Nothing structural changed, so no undo entry: undo cannot restore
        // the plugin contents build() just rewrote, and pushing a snapshot
        // that claims otherwise is worse than not offering one.
        existing->setData(ModRole::ModPath,       built.modPath);
        mod_row::setInstallStatus(existing, InstallStatus::Installed);
        existing->setData(ModRole::IsGeneratedTranslation, true);
        existing->setToolTip(built.modPath);
        m_modList->setCurrentItem(existing);
    } else {
        // Insert directly BELOW the original: later wins the file conflict,
        // which is the whole mechanism by which the translation reaches the
        // game.
        m_undoStack->pushUndo();
        dropViewSortKeepingOrder();
        ModEntry tr = ModEntry::named(built.modName);
        tr.modPath       = built.modPath;
        tr.installStatus = int(InstallStatus::Installed);
        tr.dateAdded     = QDateTime::currentDateTime();
        // Marks this as ours, which is what makes "package as archive" appear
        // on it and nowhere else.
        tr.isGeneratedTranslation = true;
        tr.checked = true;
        tr.toolTip = built.modPath;
        const ModRow trRow = m_modList->insertItem(m_modList->row(item) + 1, tr);
        m_modList->setCurrentItem(trRow);
    }

    saveModList();
    syncOpenMWConfig();
    scheduleConflictScan();

    QString body = T("translate_done")
                       .arg(built.modName)
                       .arg(built.strings)
                       .arg(built.plugins);
    if (!built.warnings.isEmpty())
        body += QLatin1String("\n\n") + built.warnings.join(QLatin1Char('\n'));
    ui::info(this, T("translate_title").arg(modName), body);
}

QString MainWindow::translationProgressPathFor(const ModRow item) const
{
    if (!item) return {};
    const QString name = item->text().trimmed();
    const QString lang = translationLanguage();

    // The mod page, when the row came from one. Survives a rename and a
    // reinstall; the display name survives neither.
    QString stableId;
    const auto ref = parseNexusModUrl(item->data(ModRole::NexusUrl).toString());
    if (ref) stableId = ref->game + QLatin1Char('-') + QString::number(ref->modId);

    const QString stable = resolveUserStatePath(
        translation_progress::fileNameFor(name, lang, stableId));
    if (stableId.isEmpty() || QFileInfo::exists(stable)) return stable;

    // Written before the key moved to the mod page. Read it where it is; the
    // next save writes the stable name and this one goes quiet on its own.
    const QString legacy = resolveUserStatePath(
        translation_progress::fileNameFor(name, lang));
    if (QFileInfo::exists(legacy)) return legacy;
    return stable;
}

ModRow 
MainWindow::translationSourceRowFor(const ModRow item) const
{
    if (!item) return nullptr;
    if (!mod_row::isMod(item)) return nullptr;

    const QString name = item->text().trimmed();
    // The flag first: it is the only one of the two that a rename cannot
    // defeat. The name is the fallback for translations built before the flag
    // existed - ten of the eleven on the author's own list.
    const bool ours = item->data(ModRole::IsGeneratedTranslation).toBool();
    const QString source = translation_mod::sourceModOf(name);
    if (!ours && source.isEmpty()) return nullptr;
    if (source.isEmpty()) return nullptr;   // flagged, but unparseable: say nothing

    for (int i = 0; i < m_modList->count(); ++i) {
        ModRow cand = m_modList->item(i);
        if (cand == item) continue;
        if (!mod_row::isMod(cand)) continue;
        if (cand->text().trimmed() == source) return cand;
    }
    return nullptr;   // the source was uninstalled; there is nothing to review
}

MainWindow::TranslationProgressState
MainWindow::translationProgressStateFor(const ModRow item) const
{
    TranslationProgressState st;
    const QString path = translationProgressPathFor(item);
    if (path.isEmpty() || !QFileInfo::exists(path)) return st;
    translation_progress::Progress p;
    if (!p.load(path)) return st;
    st.saved = p.size();
    st.done  = p.doneCount();
    // A file written before the denominator was stored has no honest total.
    // Its answer count is the closest stand-in - never LARGER than the truth,
    // since a blank row is not in the file at all - and the next save replaces
    // it with the real one.
    st.total = p.total() > 0 ? p.total() : p.size();

    if (p.hasBuildState()) {
        st.built = p.builtAt().isValid();
        return st;
    }

    // Written before the file recorded this. Rather than call finished work
    // unfinished forever, ask the question the file cannot: is the translation
    // mod sitting in the list already? nameFor exists for exactly this - see
    // translation_mod.h - and the answer heals itself, because deleting the
    // translation puts the row back to in-progress, which is then true.
    const QString wanted = translation_mod::nameFor(
        item->text().trimmed(), translationLanguage());
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &cand = modRows.at(i);
        if (!cand.isMod()) continue;
        if (cand.displayName.trimmed() == wanted) { st.built = true; break; }
    }
    return st;
}

QString MainWindow::translationLanguage() const
{
    // The profile's own answer wins; otherwise the one the user gave once.
    // Deliberately NOT Settings::uiLanguage() at any point - the language the
    // app is drawn in says nothing about the language the mods should be in.
    const QString own = m_profiles && !m_profiles->isEmpty()
        ? m_profiles->current().activeModlist().translationLanguage
        : QString();
    return target_language::resolve(own, Settings::translationLanguage());
}

QString MainWindow::ensureTranslationLanguage()
{
    const QString have = translationLanguage();
    if (!have.isEmpty()) return have;

    // Never been asked. Ask once, and store the answer as the SHARED default
    // so switching game or profile never asks again; a profile that wants to
    // differ overrides it from Settings > Mod translation language.
    const QStringList tokens = target_language::tokens();
    QStringList names;
    names.reserve(tokens.size());
    for (const QString &t : tokens) names << target_language::displayName(t);

    // Pre-select what the system locale suggests. Only a starting point - the
    // user still has to accept it, and this machine's locale is frequently not
    // the language its owner plays in.
    int preset = 0;
    const QString guess = target_language::fromLocale(QLocale::system().name());
    if (!guess.isEmpty()) {
        const int idx = tokens.indexOf(guess);
        if (idx >= 0) preset = idx;
    }

    bool ok = false;
    const QString picked = QInputDialog::getItem(
        this, T("translation_lang_ask_title"), T("translation_lang_ask_body"),
        names, preset, /*editable=*/false, &ok);
    if (!ok || picked.isEmpty()) return {};

    const int idx = names.indexOf(picked);
    if (idx < 0 || idx >= tokens.size()) return {};

    Settings::setTranslationLanguage(tokens[idx]);
    refreshTranslationLanguageMenu();
    return tokens[idx];
}

void MainWindow::refreshTranslationLanguageMenu()
{
    if (!m_translationLangMenu) return;
    m_translationLangMenu->clear();

    const QString fallback = Settings::translationLanguage();
    const QString own = m_profiles && !m_profiles->isEmpty()
        ? m_profiles->current().activeModlist().translationLanguage
        : QString();

    auto *group = new QActionGroup(m_translationLangMenu);
    group->setExclusive(true);

    // First entry clears the override, so a profile can be put back on the
    // shared default without having to know which language that is.
    const QString fbName = fallback.isEmpty()
        ? T("translation_lang_none")
        : target_language::displayName(fallback);
    auto *inherit = m_translationLangMenu->addAction(
        T("translation_lang_default").arg(fbName));
    inherit->setCheckable(true);
    inherit->setChecked(own.isEmpty());
    group->addAction(inherit);
    connect(inherit, &QAction::triggered, this,
            [this]{ setProfileTranslationLanguage(QString()); });
    m_translationLangMenu->addSeparator();

    for (const QString &token : target_language::tokens()) {
        auto *act = m_translationLangMenu->addAction(
            target_language::displayName(token));
        act->setCheckable(true);
        act->setChecked(!own.isEmpty() && own == token);
        group->addAction(act);
        connect(act, &QAction::triggered, this,
                [this, token]{ setProfileTranslationLanguage(token); });
    }
}

void MainWindow::setProfileTranslationLanguage(const QString &token)
{
    if (!m_profiles || m_profiles->isEmpty()) return;
    ModlistProfile &mp = m_profiles->current().activeModlist();
    if (mp.translationLanguage == token) return;
    mp.translationLanguage = token;
    m_profiles->save();
    refreshTranslationLanguageMenu();

    // Every painted verdict was decided against the old language, and the
    // memory file the editor will open is named after the new one. Re-run the
    // scan the same way toggling the notices on does, but only when the user
    // is actually looking at them.
    if (m_untranslatedNotices) runTranslationScan();

    statusBar()->showMessage(
        T("translation_lang_set").arg(
            token.isEmpty() ? T("translation_lang_none")
                            : target_language::displayName(token)), 4000);
}

void MainWindow::onPackageMod(ModRow item)
{
    if (!item) return;
    // Checked here as well as in the menu: a gate that lives only in the UI
    // that draws it is one keyboard shortcut away from not existing.
    if (!item->data(ModRole::IsGeneratedTranslation).toBool()) return;
    const QString modPath = item->data(ModRole::ModPath).toString();
    const QString modName = item->text().trimmed();
    if (modPath.isEmpty() || !QDir(modPath).exists()) return;

    // Desktop by default: this exists to hand a file to a browser upload form,
    // and that is where people look for it. Falls back to home on a desktop-less
    // setup rather than to the mods dir, which would bury it among the mods.
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);

    const QString suggested =
        QDir(dir).filePath(mod_package::suggestedFileName(
            modName, mod_package::Format::Zip));

    const QString dst = QFileDialog::getSaveFileName(
        this, T("package_dialog_title").arg(modName), suggested,
        T("package_dialog_filter"));
    if (dst.isEmpty()) return;

    statusBar()->showMessage(T("package_working").arg(modName));
    QApplication::setOverrideCursor(Qt::BusyCursor);

    // Off the UI thread: a translation mod is one small plugin, but this entry
    // is offered on every installed mod and a texture pack is gigabytes.
    // work() touches only the two local strings it is given, per the
    // async::guarded contract - no widgets, no members.
    async::guarded(this,
        [modPath, dst](MainWindow *) {
            return mod_package::create(modPath, dst);
        },
        [modName](MainWindow *self, mod_package::Result r) {
            QApplication::restoreOverrideCursor();
            if (!r.ok) {
                self->statusBar()->clearMessage();
                ui::warn(self, T("package_dialog_title").arg(modName),
                         T("package_failed").arg(r.error));
                return;
            }
            const QString size = QLocale().formattedDataSize(r.bytes);
            self->statusBar()->showMessage(
                T("package_done_status").arg(QFileInfo(r.archivePath).fileName()),
                6000);

            QMessageBox box(self);
            box.setWindowTitle(T("package_dialog_title").arg(modName));
            box.setIcon(QMessageBox::Information);
            box.setText(T("package_done")
                            .arg(QDir::toNativeSeparators(r.archivePath), size));
            auto *reveal = box.addButton(T("package_reveal"),
                                         QMessageBox::ActionRole);
            box.addButton(QMessageBox::Ok);
            box.setDefaultButton(QMessageBox::Ok);
            box.exec();
            if (box.clickedButton() == reveal)
                subprocess::startDetached(
                    "xdg-open", {QFileInfo(r.archivePath).absolutePath()});
        });
}

void MainWindow::onDependencyGraph()
{
    if (!m_modList) return;

    // Snapshot on the UI thread, exactly as the highlight path does: a
    // QListWidgetItem is not safe to touch anywhere else, and dep_graph is a
    // pure view over PODs. Separators get a blank entry so the index space
    // still lines up with m_modList rows.
    QList<deps::ModEntry> snap;
    QHash<int, QString> rowUrl;
    snap.reserve(m_modList->count());
    // The section a mod belongs to is the nearest separator above it - the list
    // has no other notion of grouping - so it is tracked while walking down.
    QString section;
    const QList<ModEntry> modRows = m_model.all();
    for (int i = 0; i < modRows.size(); ++i) {
        const ModEntry &it = modRows.at(i);
        deps::ModEntry e;
        e.idx = i;
        if (it.isSeparator())
            section = it.displayName.trimmed();
        if (it.isMod()) {
            e.section     = section;
            e.nexusUrl    = it.nexusUrl;
            e.displayName = it.displayName.trimmed();
            e.dependsOn   = it.dependsOn;
            e.optionalDeps= it.optionalDeps;
            e.isUtility   = it.isUtility;
            e.enabled     = it.checked;
            e.installed   = it.isInstalled();
            if (!e.nexusUrl.isEmpty()) rowUrl.insert(i, e.nexusUrl);
        }
        snap.append(e);
    }

    // A separator has no name and no URL; it would draw as an empty box the
    // user can never link. Drop them, keeping row indices intact via idx.
    QList<deps::ModEntry> mods;
    for (const deps::ModEntry &e : snap)
        if (!e.displayName.isEmpty() || !e.dependsOn.isEmpty()) mods << e;

    deps::Graph g = deps::buildGraph(mods);
    // modPath is the layout identity - unique per row, unlike nexusUrl.
    for (deps::GraphNode &n : g.nodes)
        if (!n.ghost && n.idx >= 0 && n.idx < m_modList->count())
            n.modPath = m_modList->item(n.idx)->data(ModRole::ModPath).toString();

    // Layout is per modlist profile. Packed with a unit separator rather than
    // two parameters so the view stays ignorant of profiles.
    QString layoutKey;
    if (m_profiles && !m_profiles->isEmpty())
        layoutKey = m_profiles->current().id + QChar(0x1f)
                  + m_profiles->current().activeModlist().name;

    const auto res = dep_graph::show(this, g, rowUrl, layoutKey);
    if (!res.changed) return;

    // Applied here, through the same route the "Required mods" dialog uses, so
    // there is one place that writes DependsOn and one that pushes undo.
    m_undoStack->pushUndo();
    for (auto it = res.dependsOn.constBegin(); it != res.dependsOn.constEnd(); ++it) {
        if (it.key() < 0 || it.key() >= m_modList->count()) continue;
        ModRow row = m_modList->item(it.key());
        // The canvas rebuilds this row's list out of edges, and an edge
        // carries no optional/hard flag - so whatever it hands back has to
        // be intersected with what the row already knew, or a trip through
        // the graph would quietly promote every optional requirement to a
        // hard one.
        const QStringList wasOptional = row->data(ModRole::OptionalDeps).toStringList();
        QStringList stillOptional;
        for (const QString &u : wasOptional)
            if (it.value().contains(u)) stillOptional << u;
        row->setData(ModRole::DependsOn,    it.value());
        row->setData(ModRole::OptionalDeps, stillOptional);
    }
    saveModList();
    statusBar()->showMessage(
        T("depgraph_saved").arg(res.dependsOn.size()), 5000);
}
