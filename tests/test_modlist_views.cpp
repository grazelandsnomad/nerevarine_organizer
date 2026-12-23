// test_modlist_views - the typed views of the modlist, widget-free: the
// ModlistModel, the row handle and the view over it, the dependency snapshot
// built from rows, and the row orders behind Sort by Date / Size. The
// widget appears only where the bridge is the thing under test.

#include "deps_snapshot.h"
#include "mod_row.h"
#include "modentry.h"
#include "modlist_model.h"
#include "modlistdelegate.h"
#include "modlistview.h"
#include "modrow.h"
#include "modlist_sort.h"
#include "filter_bar.h"
#include "modroles.h"

#include <QAbstractItemModelTester>
#include <QApplication>
#include <QPersistentModelIndex>
#include <QSet>
#include <QColor>
#include <QMetaType>
#include <QUuid>
#include <QVariant>
#include <QDateTime>
#include <QStringList>
#include <QAction>
#include <QLineEdit>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QStyle>
#include <QStyleOptionViewItem>

#include <iostream>

#include "test_harness.h"

namespace {

ModEntry mod(const QString &name, bool enabled = true,
             InstallStatus status = InstallStatus::Installed)
{
    ModEntry e;
    e.displayName   = name;
    e.checked       = enabled;
    e.installStatus = int(status);
    return e;
}

ModEntry sep(const QString &name)
{
    ModEntry e;
    e.itemType    = QStringLiteral("separator");
    e.displayName = name;
    return e;
}


// -- the model bridge ------------------------------------------------------

// A value of the field's own type for a role, judged from what a blank entry
// reads back; the view sort's SortAnchor reads as nothing on a blank row.
QVariant sampleFor(int role, const QVariant &blankRead)
{
    if (role == Qt::CheckStateRole) return int(Qt::Checked);
    switch (blankRead.typeId()) {
    case QMetaType::QString:     return QStringLiteral("sample");
    case QMetaType::Int:         return 7;
    case QMetaType::Bool:        return true;
    case QMetaType::LongLong:    return QVariant::fromValue<qint64>(12345678901LL);
    case QMetaType::QStringList: return QStringList{QStringLiteral("a"), QStringLiteral("b")};
    case QMetaType::QDateTime:   return QDateTime(QDate(2024, 5, 6), QTime(7, 8, 9));
    case QMetaType::QUuid:       return QUuid::createUuid();
    case QMetaType::QColor:      return QColor(1, 2, 3);
    default:
        return role == ModRole::SortAnchor ? QVariant::fromValue<qint64>(5) : QVariant();
    }
}

void testRoleTableRoundTrips()
{
    std::cout << "testRoleTableRoundTrips\n";
    const ModEntry blank;
    check("the table knows the whole row", ModEntry::roles().size() >= 65,
          QString::number(ModEntry::roles().size()));

    int wrong = 0;
    QStringList wrongRoles;
    for (int role : ModEntry::roles()) {
        ModEntry e;
        const QVariant sample = sampleFor(role, blank.roleData(role));
        const bool took = e.setRoleData(role, sample);
        const bool back = took && e.roleData(role) == sample;
        e.setRoleData(role, QVariant());
        const bool reset = (e == blank);
        if (!back || !reset) { ++wrong; wrongRoles << QString::number(role - Qt::UserRole); }
    }
    check("every role takes its value, gives it back and clears to the default",
          wrong == 0, QStringLiteral("UserRole+") + wrongRoles.join(QStringLiteral(",")));

    ModEntry m;
    m.displayName = QStringLiteral("Mod");
    m.checked = true;
    check("the display text is the display role",
          m.roleData(Qt::DisplayRole).toString() == QStringLiteral("Mod")
          && m.roleData(Qt::EditRole).toString() == QStringLiteral("Mod"));
    check("a mod's check state is Checked", m.roleData(Qt::CheckStateRole).toInt() == Qt::Checked);
    m.setRoleData(Qt::CheckStateRole, Qt::Unchecked);
    check("and unchecking lands in the field", !m.checked);

    ModEntry sep;
    sep.itemType = QStringLiteral("separator");
    sep.checked  = true;
    check("a separator has no check state at all", !sep.roleData(Qt::CheckStateRole).isValid());

    ModEntry a;
    check("an unstamped row has no sort anchor", !a.roleData(ModRole::SortAnchor).isValid());
    a.setRoleData(ModRole::SortAnchor, QVariant::fromValue<qint64>(0));
    check("a stamp of zero is a stamp", a.roleData(ModRole::SortAnchor).isValid()
                                        && a.sortAnchor == 0);

    const int unknown = Qt::UserRole + 999;
    check("an unknown role is refused", !a.setRoleData(unknown, 1)
                                        && !a.roleData(unknown).isValid());
}

ModEntry mkMod(const QString &name)
{
    ModEntry e;
    e.displayName = name;
    e.checked = true;
    return e;
}

ModEntry mkSep(const QString &name)
{
    ModEntry e;
    e.itemType = QStringLiteral("separator");
    e.displayName = name;
    return e;
}

void testModelIsAWellBehavedItemModel()
{
    std::cout << "testModelIsAWellBehavedItemModel\n";
    ModlistModel m;
    // Qt's own conformance checker; a protocol slip (a begin without its end,
    // a bad index) aborts the test.
    QAbstractItemModelTester tester(&m, QAbstractItemModelTester::FailureReportingMode::Fatal);

    m.append(mkMod(QStringLiteral("A")));
    m.append(mkMod(QStringLiteral("B")));
    m.append(mkSep(QStringLiteral("S")));
    m.append(mkMod(QStringLiteral("C")));
    check("ids are minted on insertion", !m.rowId(0).isNull() && m.rowId(0) != m.rowId(1));
    const QUuid idA = m.rowId(0), idC = m.rowId(3);
    check("a row is found by its id", m.findByRowId(idC) == 3 && m.findByRowId(QUuid()) == -1
                                       && m.indexOfRowId(idC).row() == 3);

    // moveRows as the view's drag calls it: A (row 0) to past the end.
    check("moveRows past the end", m.moveRows(QModelIndex(), 0, 1, QModelIndex(), 4));
    check("A is last now", m.at(3).displayName == QStringLiteral("A") && m.findByRowId(idA) == 3);
    check("a move onto itself is refused",
          !m.moveRows(QModelIndex(), 1, 1, QModelIndex(), 1)
          && !m.moveRows(QModelIndex(), 1, 1, QModelIndex(), 2));
    m.move(3, 0);   // QList semantics: A back to row 0 -> A B S C
    check("move(from, to) lands the row at to",
          m.at(0).displayName == QStringLiteral("A") && m.at(3).displayName == QStringLiteral("C"));

    QPersistentModelIndex pc = m.index(3);   // C
    m.reorder({3, 2, 1, 0});                 // C S B A
    check("reorder applies the permutation",
          m.at(0).displayName == QStringLiteral("C") && m.at(3).displayName == QStringLiteral("A"));
    check("a persistent index follows its row", pc.row() == 0);
    m.reorder({0, 0, 1, 2});
    check("a non-permutation is ignored", m.at(0).displayName == QStringLiteral("C")
                                          && m.at(3).displayName == QStringLiteral("A"));

    const QUuid idS = m.rowId(1);
    const ModEntry s = m.takeAt(1);
    check("takeAt returns the entry with its id",
          s.rowId == idS && m.count() == 3 && m.findByRowId(idS) == -1);
    m.insertAt(1, s);
    check("and re-inserting keeps it", m.findByRowId(idS) == 1);

    const QModelIndex iA = m.index(3);
    check("data goes through the role table",
          m.data(iA, Qt::DisplayRole).toString() == QStringLiteral("A"));
    check("setData too", m.setData(iA, QStringLiteral("note"), ModRole::Annotation)
                         && m.at(3).annotation == QStringLiteral("note"));
    check("an unknown role is refused", !m.setData(iA, 1, Qt::UserRole + 999));

    check("a separator is not checkable", !(m.flags(m.index(1)) & Qt::ItemIsUserCheckable));
    check("a mod is", bool(m.flags(iA) & Qt::ItemIsUserCheckable));
    check("the root takes drops", bool(m.flags(QModelIndex()) & Qt::ItemIsDropEnabled));
    check("a row does not", !(m.flags(iA) & Qt::ItemIsDropEnabled));
    check("the mime fallback is refused",
          !m.dropMimeData(nullptr, Qt::MoveAction, 0, 0, QModelIndex()));

    ModEntry a2 = m.at(3);
    a2.rowId = QUuid();
    a2.displayName = QStringLiteral("A2");
    m.update(3, a2);
    check("update with a null id keeps the row's id",
          m.rowId(3) == idA && m.at(3).displayName == QStringLiteral("A2"));

    m.replace(m.all());
    check("replace keeps the ids it is given", m.findByRowId(idA) == 3 && m.count() == 4);

    int hiddenRow = -1;
    bool hiddenVal = false;
    QObject::connect(&m, &ModlistModel::rowHiddenChanged, &m,
                     [&](int r, bool h) { hiddenRow = r; hiddenVal = h; });
    m.setHidden(2, true);
    check("hidden has its own notice", hiddenRow == 2 && hiddenVal && m.at(2).hidden);
    m.clear();
    check("clear empties the model", m.count() == 0 && m.findByRowId(idA) == -1);
}

void testRowHandlesAndTheView()
{
    std::cout << "testRowHandlesAndTheView\n";
    ModlistModel m;
    ModListView view;
    view.setModel(&m);
    view.setSelectionMode(QAbstractItemView::ExtendedSelection);

    ModRow none;
    check("a default handle is null", !none && none == nullptr);
    ModRow a = view.addItem(mkMod(QStringLiteral("A")));
    ModRow b = view.addItem(mkMod(QStringLiteral("B")));
    ModRow s = view.insertItem(1, mkSep(QStringLiteral("S")));   // A S B
    check("the view counts the model's rows", view.count() == 3 && m.count() == 3);
    check("a handle knows its row", a.row() == 0 && s.row() == 1 && b.row() == 2
                                    && view.row(b) == 2 && view.item(2) == b);
    check("reads go through the role table",
          a->text() == QStringLiteral("A") && a->checkState() == Qt::Checked
          && s->checkState() == Qt::Unchecked && s->isSeparator() && a->isMod());

    int changed = 0;
    ModRow changedRow;
    QObject::connect(&view, &ModListView::itemChanged, &view,
                     [&](const ModRow &r) { ++changed; changedRow = r; });
    a->setData(ModRole::Annotation, QStringLiteral("note"));
    check("a write lands in the model and the view says which row",
          m.at(0).annotation == QStringLiteral("note") && changed == 1 && changedRow == a);
    a->setCheckState(Qt::Unchecked);
    check("so does a check state", !m.at(0).checked && a->checkState() == Qt::Unchecked);
    a->setToolTip(QStringLiteral("tip"));
    a->setFlags(Qt::ItemIsEnabled);
    // The model adds ItemIsEditable to every row (F2 renames in place), so
    // what comes back is what was set plus that. Deliberately not done by
    // changing the default flags: five places build entries with explicit
    // itemFlags - placeholders, imports and both separator builders - and
    // the separators are exactly the rows F2 has to reach.
    check("tool tip and flags too", a->toolTip() == QStringLiteral("tip")
                                    && a->flags() == (Qt::ItemIsEnabled | Qt::ItemIsEditable)
                                    && m.index(0).data(Qt::ToolTipRole).toString() == QStringLiteral("tip"));

    a->setHidden(true);
    check("hidden reaches the view", view.isRowHidden(0) && a->isHidden());
    m.replace(m.all());
    check("and survives a reset", view.isRowHidden(0));

    a->setFlags(ModEntry::kDefaultItemFlags);   // selectable again
    ModRow current, previous;
    QObject::connect(&view, &ModListView::currentItemChanged, &view,
                     [&](const ModRow &c, const ModRow &p) { current = c; previous = p; });
    view.setCurrentItem(b);
    check("the current row is a handle", view.currentItem() == b && view.currentRow() == 2
                                         && current == b && previous == nullptr);
    view.setCurrentItem(a);
    // QListWidget's SelectCurrent: the selection made by the previous
    // setCurrentItem is replaced, not added to.
    check("moving the current row moves its selection, like QListWidget",
          view.selectedItems().size() == 1 && view.selectedItems().first() == a
          && previous == b,
          QStringLiteral("n=%1 firstIsA=%2 prevIsB=%3")
              .arg(view.selectedItems().size())
              .arg(!view.selectedItems().isEmpty() && view.selectedItems().first() == a)
              .arg(previous == b));
    view.clearSelection();
    view.setRowSelected(s, true);
    check("selecting by handle", view.selectedItems().size() == 1 && view.selectedItems().first() == s);

    const ModEntry taken = view.takeItem(0);
    check("a taken row keeps its id and the handle goes blank",
          taken.rowId == a.id() && !a && a == nullptr && a->text().isEmpty()
          && m.count() == 2);
    a->setData(ModRole::Annotation, QStringLiteral("lost"));
    check("a write to a gone row is dropped", m.count() == 2 && taken.annotation == QStringLiteral("note"));
    ModRow back = view.insertItem(0, taken);
    check("re-inserting revives the same identity", back == a && a && a.row() == 0);

    QSet<ModRow> set{a, b, a};
    check("handles hash by id", set.size() == 2 && set.contains(view.item(0)));
    check("rowById resolves a live id and refuses a dead one",
          view.rowById(b.id()) == b && view.rowById(QUuid::createUuid()) == nullptr);

    // A block move: rows named in any order land together, in their own
    // order, at a position counted in the list without them.
    view.addItem(mkMod(QStringLiteral("C")));
    view.addItem(mkMod(QStringLiteral("D")));          // A S B C D
    const QList<ModRow> moved = view.moveRowsTo({3, 0}, 2);
    check("moveRowsTo lands the block, in order, where asked",
          moved.size() == 2 && moved.at(0) == a
          && m.at(0).displayName == QStringLiteral("S")
          && m.at(1).displayName == QStringLiteral("B")
          && m.at(2).displayName == QStringLiteral("A")
          && m.at(3).displayName == QStringLiteral("C")
          && m.at(4).displayName == QStringLiteral("D"));
    view.moveRowsTo({2, 3}, 0);                        // A C S B D
    check("and to the front", m.at(0).displayName == QStringLiteral("A")
                              && m.at(1).displayName == QStringLiteral("C")
                              && m.at(2).displayName == QStringLiteral("S"));
    view.moveRowsTo({0}, 99);                          // C S B D A
    check("past the end is the end", m.at(4).displayName == QStringLiteral("A"));
    int before = 0, after = 0;
    QObject::connect(&view, &ModListView::aboutToReorderRows, &view, [&] { ++before; });
    QObject::connect(&view, &ModListView::rowsReordered, &view, [&] { ++after; });
    m.moveRows(QModelIndex(), 0, 1, QModelIndex(), 3);
    check("a model move is reported as one reorder", before == 1 && after == 1,
          QStringLiteral("%1/%2").arg(before).arg(after));
    m.reorder({0, 1, 2, 3, 4});
    check("and a no-op reorder is not", before == 1 && after == 1);
    view.moveRowsTo({0}, 0);
    check("nor a block move that changes nothing", before == 1 && after == 1);
    m.moveRows(QModelIndex(), 2, 1, QModelIndex(), 0);  // back to C S B D A
    view.removeRow(4);                                 // A goes
    view.removeRow(3);                                 // D goes
    view.removeRow(1);                                 // S goes
    view.removeRow(0);                                 // C goes; B is left
    check("removeRow drops the row", m.count() == 1 && !a
                                     && m.at(0).displayName == QStringLiteral("B"));
    view.clear();
    check("clear empties everything", view.count() == 0 && !b);
}


// -- deps::snapshot from rows ---------------------------------------------

void testDependencySnapshotKeepsRowIndicesAndSections()
{
    std::cout << "testDependencySnapshotKeepsRowIndicesAndSections\n";
    ModEntry lib = mod(QStringLiteral("lib-folder"));
    lib.customName = QStringLiteral("  Big Library ");
    lib.nexusUrl   = QStringLiteral("https://www.nexusmods.com/morrowind/mods/1");
    lib.isUtility  = true;
    ModEntry patch = mod(QStringLiteral("Patch"), false, InstallStatus::NotInstalled);
    patch.dependsOn = {lib.nexusUrl};

    const auto snap = deps::snapshot({sep(QStringLiteral(" Core ")), lib,
                                      sep(QStringLiteral("Patches")), patch});
    check("one entry per row, separators as blanks", snap.size() == 4
          && snap[0].nexusUrl.isEmpty() && snap[0].dependsOn.isEmpty());
    check("idx is the row number", snap[1].idx == 1 && snap[3].idx == 3);
    check("the custom name wins, trimmed",
          snap[1].displayName == QStringLiteral("Big Library"), snap[1].displayName);
    check("the section is the separator above, trimmed",
          snap[1].section == QStringLiteral("Core")
          && snap[3].section == QStringLiteral("Patches"), snap[3].section);
    check("flags come through",
          snap[1].enabled && snap[1].installed && snap[1].isUtility
          && !snap[3].enabled && !snap[3].installed
          && snap[3].dependsOn == QStringList{lib.nexusUrl});
}

// -- sort orders -------------------------------------------------------------

void testDateOrderSendsSeparatorsAndDatelessToTheEnd()
{
    std::cout << "testDateOrderSendsSeparatorsAndDatelessToTheEnd\n";
    ModEntry old = mod(QStringLiteral("old"));
    old.dateAdded = QDateTime(QDate(2026, 1, 1), QTime(0, 0));
    ModEntry recent = mod(QStringLiteral("recent"));
    recent.dateAdded = QDateTime(QDate(2026, 6, 1), QTime(0, 0));
    ModEntry undated = mod(QStringLiteral("undated"));
    const QList<ModEntry> rows = {sep(QStringLiteral("S1")), recent, undated,
                                  sep(QStringLiteral("S2")), old};

    check("ascending: oldest first, dateless after the dated, separators last in order",
          modlist_sort::orderByDate(rows, true) == QList<int>{4, 1, 2, 0, 3});
    check("descending flips the dated ones only",
          modlist_sort::orderByDate(rows, false) == QList<int>{1, 4, 2, 0, 3});
}

void testSizeOrderKeepsSeparatorsAsDividers()
{
    std::cout << "testSizeOrderKeepsSeparatorsAsDividers\n";
    ModEntry small = mod(QStringLiteral("small"));  small.modSize = 10;
    ModEntry big   = mod(QStringLiteral("big"));    big.modSize   = 500;
    ModEntry mid   = mod(QStringLiteral("mid"));    mid.modSize   = 100;
    ModEntry none  = mod(QStringLiteral("none"));   // size unknown
    const QList<ModEntry> rows = {small, sep(QStringLiteral("S")), big, none, mid};

    check("largest first, unknown last, the separator where it was",
          modlist_sort::orderBySize(rows, false) == QList<int>{2, 1, 4, 0, 3});
    check("smallest first keeps the unknown last",
          modlist_sort::orderBySize(rows, true) == QList<int>{0, 1, 4, 2, 3});
    check("an empty list sorts to an empty order",
          modlist_sort::orderBySize({}, true).isEmpty()
          && modlist_sort::orderByDate({}, true).isEmpty());
}

// A selection dropped onto a separator (GitHub issue #3). The view's drop
// handler hands the accepted drop on to QListView so Qt knows the rows moved;
// without that, QAbstractItemView::startDrag removed the selection after the
// drag - the very mods just dropped. A synthesized QDropEvent cannot reach
// that branch (source() needs a live QDrag), so the move itself is tested
// here and the real drag is checked under Xvfb.
void testDropOnSeparatorMovesAndKeepsEveryRow()
{
    std::cout << "\n[a selection dropped onto a separator]\n";
    ModlistModel m;
    ModListView view;
    view.setModel(&m);
    view.setSelectionMode(QAbstractItemView::ExtendedSelection);
    const auto names = [&] {
        QStringList out;
        for (int i = 0; i < m.count(); ++i) out << m.at(i).displayName;
        return out.join(QLatin1Char(' '));
    };
    view.addItem(mkSep(QStringLiteral("S1")));
    const ModRow a = view.addItem(mkMod(QStringLiteral("A")));
    const ModRow h = view.addItem(mkMod(QStringLiteral("H")));
    view.addItem(mkMod(QStringLiteral("B")));
    view.addItem(mkSep(QStringLiteral("S2")));
    const ModRow c = view.addItem(mkMod(QStringLiteral("C")));   // S1 A H B S2 C
    m.setHidden(2, true);                                         // H folded away

    int before = 0, after = 0;
    QList<ModRow> reported;
    QObject::connect(&view, &ModListView::aboutToReorderRows, &view, [&] { ++before; });
    QObject::connect(&view, &ModListView::rowsReordered, &view,
                     [&](const QList<ModRow> &moved) { ++after; reported = moved; });

    view.setRowSelected(view.item(0), true);   // a separator
    view.setRowSelected(a, true);
    view.setRowSelected(h, true);              // hidden
    const QList<ModRow> moved = view.dropSelectionOnSeparator(4);
    check("only the visible selected mod moves, right under the header",
          names() == QStringLiteral("S1 H B S2 A C"), names());
    check("no row is lost", m.count() == 6);
    check("the hidden row stays hidden where it was", m.at(1).hidden && view.isRowHidden(1));
    check("one reorder is reported, naming the moved row",
          before == 1 && after == 1 && reported.size() == 1 && reported.first() == a
          && moved == reported,
          QStringLiteral("%1/%2/%3").arg(before).arg(after).arg(reported.size()));
    check("the moved row is still selected",
          view.selectionModel()->isSelected(view.indexFromItem(a)));

    view.clearSelection();
    view.setRowSelected(c, true);
    view.dropSelectionOnSeparator(0);
    check("a row from below lands under a header above it",
          names() == QStringLiteral("S1 C H B S2 A"), names());

    view.clearSelection();
    view.setRowSelected(view.item(4), true);   // only a separator
    view.setRowSelected(h, true);              // and a hidden mod
    before = after = 0;
    check("nothing movable selected: nothing moves, nothing is reported",
          view.dropSelectionOnSeparator(0).isEmpty() && before == 0 && after == 0
          && names() == QStringLiteral("S1 C H B S2 A"));
    check("and a target that is not a separator is refused",
          view.dropSelectionOnSeparator(1).isEmpty() && m.count() == 6);
}


// The filter bar hides rows the way a collapsed section does, so anything
// that inserts by row index has to know whether a filter is on - and "on"
// means the text OR the favourites-only star.
void testFilterBarCountsTheStarAsAFilterAndClearsBoth()
{
    std::cout << "testFilterBarCountsTheStarAsAFilterAndClearsBoth\n";
    ModlistModel m;
    ModListView  view;
    view.setModel(&m);
    FilterBar bar(&view);

    view.addItem(mkSep(QStringLiteral("S")));
    ModRow a = view.addItem(mkMod(QStringLiteral("Alpha")));
    view.addItem(mkMod(QStringLiteral("Beta")));
    a->setData(ModRole::IsFavorite, true);

    check("nothing is filtering at first", !bar.isFiltering());

    bar.widget()->setText(QStringLiteral("alp"));
    check("text in the box is a filter", bar.isFiltering() && bar.hasText());
    check("and it hides the row that does not match",
          !view.isRowHidden(1) && view.isRowHidden(2));

    bar.clearFilter();
    check("clearing it shows every row again",
          !bar.isFiltering() && !view.isRowHidden(1) && !view.isRowHidden(2));

    QAction *star = nullptr;
    for (QAction *act : bar.widget()->actions())
        if (act->isCheckable()) star = act;
    check("the favourites-only star is on the box", star != nullptr);
    if (star) {
        star->setChecked(true);
        check("the star alone is a filter, with no text typed",
              bar.isFiltering() && !bar.hasText());
        check("and it hides the row that is not a favourite",
              !view.isRowHidden(1) && view.isRowHidden(2));
        bar.clearFilter();
        check("clearing resets the star as well as the text",
              !star->isChecked() && !bar.isFiltering() && !view.isRowHidden(2));
    }
}

void testIndentedModCheckboxTogglesOnLeftClick()
{
    std::cout << "testIndentedModCheckboxTogglesOnLeftClick\n";
    ModlistModel model;
    ModEntry child = mod(QStringLiteral("Item Stacking Tweaks - SKSE"), false);
    child.hasInListDependency = true;
    model.append(child);

    ModListView view;
    view.setModel(&model);
    ModListDelegate delegate(&view);
    view.setItemDelegate(&delegate);

    const QModelIndex idx = model.index(0);
    QStyleOptionViewItem opt;
    opt.rect       = QRect(0, 0, 400, 26);
    opt.widget     = &view;
    opt.state      = QStyle::State_Enabled;
    opt.features   = QStyleOptionViewItem::HasCheckIndicator | QStyleOptionViewItem::HasDisplay;
    opt.checkState = Qt::Unchecked;

    // Where paint() actually draws the shifted checkbox.
    QStyleOptionViewItem shifted = opt;
    shifted.rect.setLeft(shifted.rect.left() + ModListDelegate::kDepIndentPx);
    const QRect checkRect =
        view.style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &shifted, &view);
    const QPointF checkCenter(checkRect.center());

    auto clickAt = [&](const QPointF &pt) {
        QMouseEvent release(QEvent::MouseButtonRelease, pt, pt,
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        return static_cast<QAbstractItemDelegate *>(&delegate)->editorEvent(
            &release, &model, opt, idx);
    };

    // Clicking the "↳" gutter (left of the shifted checkbox) must not toggle.
    const QPointF gutterPt(2, opt.rect.center().y());
    clickAt(gutterPt);
    check("clicking the gutter arrow does not toggle an indented mod",
          !model.at(0).checked);

    // Clicking the painted shifted checkbox ticks it on, and again ticks it off.
    check("clicking the shifted checkbox handles the event", clickAt(checkCenter));
    check("indented mod becomes checked on left-click", model.at(0).checked);

    opt.checkState = Qt::Checked;
    check("clicking the shifted checkbox again handles the event", clickAt(checkCenter));
    check("indented mod becomes unchecked on left-click", !model.at(0).checked);
}

void testMoveCollapsedSections()
{
    std::cout << "testMoveCollapsedSections\n";
    ModlistModel model;
    ModListView view;
    view.setModel(&model);

    auto mkCollapsedSep = [&](const QString &name) {
        ModEntry s = sep(name);
        s.collapsed = true;
        return view.addItem(s);
    };
    auto mkHiddenMod = [&](const QString &name) {
        ModEntry m = mod(name);
        m.hidden = true;
        return view.addItem(m);
    };

    // Layout:
    //  0: Orphan (visible, above first separator)
    //  1: SepA (collapsed) -> 2: A1 (hidden), 3: A2 (hidden)
    //  4: SepB (collapsed) -> 5: B1 (hidden)
    //  6: SepC (expanded)  -> 7: C1 (visible)
    //  8: SepD (collapsed) -> 9: D1 (hidden)
    view.addItem(mod(QStringLiteral("Orphan")));
    mkCollapsedSep(QStringLiteral("SepA"));
    mkHiddenMod(QStringLiteral("A1"));
    mkHiddenMod(QStringLiteral("A2"));
    mkCollapsedSep(QStringLiteral("SepB"));
    mkHiddenMod(QStringLiteral("B1"));
    view.addItem(sep(QStringLiteral("SepC")));
    view.addItem(mod(QStringLiteral("C1")));
    mkCollapsedSep(QStringLiteral("SepD"));
    mkHiddenMod(QStringLiteral("D1"));

    int aboutTo = 0, reordered = 0;
    QList<ModRow> lastMoved;
    QObject::connect(&view, &ModListView::aboutToReorderRows, [&] { ++aboutTo; });
    QObject::connect(&view, &ModListView::rowsReordered,
                     [&](const QList<ModRow> &m) { ++reordered; lastMoved = m; });

    auto names = [&] {
        QStringList out;
        for (int i = 0; i < model.count(); ++i) out << model.at(i).displayName;
        return out;
    };

    // 1. Move SepD up above SepA (onto top half of SepA, row 1).
    const QList<ModRow> m1 = view.moveCollapsedSections({8}, 1, false);
    check("moving SepD above SepA returns the moved separator handle only",
          m1.size() == 1 && m1.first()->text() == QStringLiteral("SepD"));
    check("SepD carries D1 with it above SepA while Orphan stays first",
          names() == QStringList({"Orphan", "SepD", "D1", "SepA", "A1", "A2",
                                  "SepB", "B1", "SepC", "C1"}),
          names().join(", "));
    check("view hidden flags follow the moved rows (D1 hidden, SepD/SepA/C1 visible)",
          !view.isRowHidden(0) && !view.isRowHidden(1) && view.isRowHidden(2)
          && !view.isRowHidden(3) && view.isRowHidden(4) && view.isRowHidden(5)
          && !view.isRowHidden(6) && view.isRowHidden(7)
          && !view.isRowHidden(8) && !view.isRowHidden(9));
    check("one undo/reorder pair emitted", aboutTo == 1 && reordered == 1);

    // 2. Move SepD down below SepB (row 6, belowTarget=true -> lands after B1, before SepC).
    const QList<ModRow> m2 = view.moveCollapsedSections({1}, 6, true);
    check("moving SepD below collapsed SepB lands past SepB's hidden mods",
          !m2.isEmpty()
          && names() == QStringList({"Orphan", "SepA", "A1", "A2", "SepB", "B1",
                                     "SepD", "D1", "SepC", "C1"}),
          names().join(", "));
    check("hidden flags stay synced after downward move",
          !view.isRowHidden(6) && view.isRowHidden(7) && !view.isRowHidden(8) && !view.isRowHidden(9));

    // 3. Dropping SepA (row 1) onto Orphan (row 0) is a no-op (snaps to firstSep = 1).
    const int beforeNoop = aboutTo;
    check("dropping first section onto orphan is a no-op",
          view.moveCollapsedSections({1}, 0, false).isEmpty());
    check("dropping a section onto itself (top or bottom half) is a no-op",
          view.moveCollapsedSections({4}, 4, false).isEmpty()
          && view.moveCollapsedSections({4}, 4, true).isEmpty());
    check("no-op moves emit no reorder signals", aboutTo == beforeNoop);

    // 4. Move SepA (row 1) to empty viewport below list (targetRow = -1).
    check("dropping on empty viewport moves section to the end",
          !view.moveCollapsedSections({1}, -1, false).isEmpty()
          && names() == QStringList({"Orphan", "SepB", "B1", "SepD", "D1",
                                     "SepC", "C1", "SepA", "A1", "A2"}),
          names().join(", "));
    check("hidden flags synced at end of list",
          !view.isRowHidden(7) && view.isRowHidden(8) && view.isRowHidden(9));

    // 5. Expanded separator (SepC at row 5) is refused by moveCollapsedSections.
    check("expanded separator is not moved as a collapsed block",
          view.moveCollapsedSections({5}, 1, false).isEmpty());
}

} // namespace

// What F2 does with the name you type, and the one rule the two dialogs
// share with it.
void testRenameRule()
{
    std::cout << "\ntestRenameRule\n";

    ModEntry m = mod(QStringLiteral("Immersive Armors"));
    m.modPath = QStringLiteral("/mnt/mods/Immersive Armors");

    auto r = mod_row::renameFor(m, QStringLiteral("Armaduras inmersivas"));
    check("a new name is stored as the custom name",
          r.apply && r.display == QStringLiteral("Armaduras inmersivas")
          && r.customName.toString() == QStringLiteral("Armaduras inmersivas"));

    r = mod_row::renameFor(m, QStringLiteral("  Armaduras  "));
    check("and it is trimmed",
          r.display == QStringLiteral("Armaduras"));

    r = mod_row::renameFor(m, QStringLiteral("Immersive Armors"));
    check("typing the folder's own name clears the custom name",
          r.apply && r.display == QStringLiteral("Immersive Armors")
          && !r.customName.isValid());

    r = mod_row::renameFor(m, QString());
    check("and so does clearing the field, which restores the folder",
          r.apply && r.display == QStringLiteral("Immersive Armors")
          && !r.customName.isValid());

    ModEntry s = sep(QStringLiteral("F4SE mods"));
    r = mod_row::renameFor(s, QStringLiteral("Mods de F4SE"));
    check("a separator takes the title as given",
          r.apply && r.display == QStringLiteral("Mods de F4SE"));
    check("and never carries a custom name", !r.customName.isValid());

    r = mod_row::renameFor(s, QStringLiteral("   "));
    check("an empty separator title is refused, not applied",
          !r.apply && r.display == QStringLiteral("F4SE mods"));

    // A separator has no folder to fall back to; a mod with no folder yet
    // (a failed or queued install) must not be handed an empty name either.
    ModEntry pending = mod(QStringLiteral("Downloading..."));
    r = mod_row::renameFor(pending, QString());
    check("a mod with no folder clears to an empty display, not a crash",
          r.apply && r.display.isEmpty() && !r.customName.isValid());
}

// The edit pipeline itself: F2 calls edit(index), and what comes back is a
// line edit over the name column that reports the typed text instead of
// writing it.
void testInlineRenameEditor()
{
    std::cout << "\ntestInlineRenameEditor\n";
    ModlistModel model;
    model.append(mod(QStringLiteral("Immersive Armors")));

    ModListView view;
    view.setModel(&model);
    ModListDelegate delegate(&view);
    view.setItemDelegate(&delegate);
    view.setEditTriggers(QAbstractItemView::NoEditTriggers);
    view.resize(600, 80);

    QString got;
    QObject::connect(&delegate, &ModListDelegate::renameCommitted,
                     [&](const QModelIndex &, const QString &t) { got = t; });

    const QModelIndex idx = model.index(0);
    check("a double-click trigger is off, so the dialog keeps it",
          !(view.editTriggers() & QAbstractItemView::DoubleClicked));

    view.edit(idx);
    auto *line = view.viewport()->findChild<QLineEdit *>();
    check("edit(index) opens a line edit", line != nullptr);
    if (!line) return;
    check("prefilled with the name on the row",
          line->text() == QStringLiteral("Immersive Armors"), line->text());

    // It must sit over the name, not over the columns on the right.
    QStyleOptionViewItem opt;
    opt.rect   = QRect(0, 0, 600, 26);
    opt.widget = &view;
    opt.features = QStyleOptionViewItem::HasCheckIndicator
                 | QStyleOptionViewItem::HasDisplay;
    delegate.updateEditorGeometry(line, opt, idx);
    const QRect box = line->geometry();
    const QRect check_ =
        view.style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator,
                                     &opt, &view);
    check("the editor clears the checkbox", box.left() >= check_.right(),
          QString::number(box.left()));
    check("and stops before the right-hand columns",
          box.right() < opt.rect.right(), QString::number(box.right()));

    // Enter commits - but Qt does it through a QUEUED call, and the
    // delegate's filter returns false, so the key carries on up to the
    // list. That is why the window must ask isEditing() before reading a
    // Return as "open the mod's dialog"; without it, confirming a rename
    // opened the dialog instead.
    check("the view reports itself as editing", view.isEditing());
    line->setText(QStringLiteral("Armaduras inmersivas"));
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(line, &enter);
    check("nothing has committed yet: Qt queues it", got.isEmpty(), got);
    QCoreApplication::processEvents();
    check("and once the queue runs, Return commits the typed name",
          got == QStringLiteral("Armaduras inmersivas"), got);
    check("the editor is closed afterwards", !view.isEditing());

    got.clear();
    view.edit(idx);
    line = view.viewport()->findChild<QLineEdit *>();
    if (!line) return;
    line->setText(QStringLiteral("Armaduras inmersivas"));
    delegate.setModelData(line, &model, idx);
    check("committing reports the typed name", got == QStringLiteral("Armaduras inmersivas"), got);
    check("and does NOT write it to the model itself - the window decides "
          "what a name means",
          model.at(0).displayName == QStringLiteral("Immersive Armors"));
    check("so the custom name is untouched here", model.at(0).customName.isEmpty());
}

// The rows have to be editable for any of the above to be reachable.
void testRowsAreEditable()
{
    std::cout << "\ntestRowsAreEditable\n";
    ModlistModel model;
    model.append(mod(QStringLiteral("A Mod")));
    model.append(sep(QStringLiteral("A Separator")));

    const Qt::ItemFlags fm = model.flags(model.index(0));
    const Qt::ItemFlags fs = model.flags(model.index(1));
    check("a mod is editable", fm & Qt::ItemIsEditable);
    check("a separator is editable too", fs & Qt::ItemIsEditable);
    check("a mod is still checkable", fm & Qt::ItemIsUserCheckable);
    check("a separator is still not", !(fs & Qt::ItemIsUserCheckable));
    check("and nothing outside the rows became editable",
          !(model.flags(QModelIndex()) & Qt::ItemIsEditable));
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
    QApplication app(argc, argv);

    testRoleTableRoundTrips();
    testModelIsAWellBehavedItemModel();
    testRowHandlesAndTheView();
    testDependencySnapshotKeepsRowIndicesAndSections();
    testDateOrderSendsSeparatorsAndDatelessToTheEnd();
    testSizeOrderKeepsSeparatorsAsDividers();
    testDropOnSeparatorMovesAndKeepsEveryRow();
    testFilterBarCountsTheStarAsAFilterAndClearsBoth();
    testIndentedModCheckboxTogglesOnLeftClick();
    testMoveCollapsedSections();
    testRenameRule();
    testRowsAreEditable();
    testInlineRenameEditor();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
