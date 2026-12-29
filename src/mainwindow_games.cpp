// mainwindow_games - the Manage games dialog: the games the dropdown shows, in
// the user's order, and the supported games that can still be added. Same
// class as mainwindow.cpp, own TU; the dropdown itself is updateGameButton in
// mainwindow_setup.cpp.
//
// The dropdown used to be a catalogue of every supported game, split by what a
// background sweep had found, and a click on a game not yet added created its
// profile on the spot - which is how a config ends up with Arcania and Mortal
// Shell in it. Now the dropdown is the user's list, and this dialog is the one
// place a game is added, removed or moved. Detection lives here too: the
// "found on this machine" marks come from the same sweep, run when the dialog
// opens (once a session) or on Rescan, never under an open menu.

#include "mainwindow.h"

#include "game_adapter.h"
#include "game_detect.h"
#include "game_profiles.h"
#include "game_visibility.h"
#include "prompts.h"
#include "translator.h"

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPushButton>
#include <QSet>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

void MainWindow::onManageGames()
{
    QDialog dlg(this);
    dlg.setWindowTitle(T("games_dialog_title"));
    dlg.setMinimumSize(560, 640);
    auto *vlay = new QVBoxLayout(&dlg);

    // -- Your games: the dropdown, editable ---------------------------------
    auto *yoursLbl = new QLabel(T("games_dialog_yours"), &dlg);
    yoursLbl->setWordWrap(true);
    vlay->addWidget(yoursLbl);

    auto *yours = new QListWidget(&dlg);
    yours->setDragDropMode(QAbstractItemView::InternalMove);
    yours->setSelectionMode(QAbstractItemView::SingleSelection);
    vlay->addWidget(yours, 2);

    auto *hiddenLbl = new QLabel(&dlg);
    hiddenLbl->setWordWrap(true);
    hiddenLbl->setForegroundRole(QPalette::PlaceholderText);
    hiddenLbl->setVisible(false);
    vlay->addWidget(hiddenLbl);

    auto *yoursBtns = new QHBoxLayout;
    auto *upBtn     = new QPushButton(T("games_dialog_up"), &dlg);
    auto *downBtn   = new QPushButton(T("games_dialog_down"), &dlg);
    auto *removeBtn = new QPushButton(T("games_dialog_remove"), &dlg);
    yoursBtns->addWidget(upBtn);
    yoursBtns->addWidget(downBtn);
    yoursBtns->addStretch();
    yoursBtns->addWidget(removeBtn);
    vlay->addLayout(yoursBtns);

    // -- Games you can add --------------------------------------------------
    auto *availLbl = new QLabel(T("games_dialog_available"), &dlg);
    vlay->addWidget(availLbl);

    // Sixty games sorted by display name, and QListWidget's own type-ahead
    // only jumps to a row STARTING with what you type - so a game whose name
    // begins with a word you were not thinking of cannot be reached from the
    // keyboard at all. This narrows instead of jumping
    // (game_visibility::matchesSearch). Only this list: Your games above is
    // short and is drag-to-reorder, and hiding rows under a drag is how an
    // order gets scrambled.
    auto *search = new QLineEdit(&dlg);
    search->setPlaceholderText(T("games_dialog_search"));
    search->setClearButtonEnabled(true);
    vlay->addWidget(search);

    auto *avail = new QListWidget(&dlg);
    avail->setSelectionMode(QAbstractItemView::SingleSelection);
    vlay->addWidget(avail, 3);

    auto *availBtns = new QHBoxLayout;
    auto *addBtn    = new QPushButton(T("games_dialog_add"), &dlg);
    auto *rescanBtn = new QPushButton(T("games_rescan"), &dlg);
    availBtns->addWidget(addBtn);
    availBtns->addStretch();
    availBtns->addWidget(rescanBtn);
    vlay->addLayout(availBtns);

    auto *closeBtns = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(closeBtns, &QDialogButtonBox::rejected, &dlg, &QDialog::accept);
    vlay->addWidget(closeBtns);

    // Both lists are rebuilt from the registry and the sweep's answer, never
    // edited in place, so every way the state changes - a move, a remove, an
    // add, a sweep landing - ends in the same two calls. `filling` keeps the
    // rebuild's own inserts from reading as a drop (below).
    bool filling = false;
    auto fillYours = [this, yours, hiddenLbl, &filling]() {
        filling = true;
        const QString keep = yours->currentItem()
            ? yours->currentItem()->data(Qt::UserRole).toString() : QString();
        yours->clear();
        const int curIdx = m_profiles->currentIndex();
        // The dropdown leaves these out; this list never does, or they would
        // be unreachable. Marked instead, with the reason.
        const QSet<QString> hidden = game_visibility::hiddenIds(
            m_profiles->games(), m_gameDetect,
            m_profiles->isEmpty() ? QString() : m_profiles->current().id);
        for (int i = 0; i < m_profiles->size(); ++i) {
            const GameProfile &gp = m_profiles->games()[i];
            QString label = gp.displayName;
            if (hidden.contains(gp.id))
                label += QStringLiteral("   - ") + T("games_dialog_not_here");
            else if (m_gameDetect.value(gp.id).installed())
                label += QStringLiteral("   - ") + T("games_dialog_found");
            auto *row = new QListWidgetItem(label, yours);
            row->setData(Qt::UserRole, gp.id);
            if (hidden.contains(gp.id)) row->setForeground(QPalette().placeholderText());
            if (i == curIdx) {
                QFont f = row->font();
                f.setBold(true);
                row->setFont(f);
            }
            if (gp.id == keep) yours->setCurrentItem(row);
        }
        // Said once, under the list: the dropdown being shorter than this is
        // a decision, not a fault, and this is where it is explained.
        hiddenLbl->setText(hidden.isEmpty()
                               ? QString()
                               : T("games_dialog_hidden_note").arg(hidden.size()));
        hiddenLbl->setVisible(!hidden.isEmpty());
        filling = false;
    };
    // Hide what the typed text does not reach, and when exactly one game is
    // left, select it - a query that has narrowed to one answer is then one
    // Add away without touching the mouse. Called on every keystroke and at
    // the end of every rebuild, or a filtered list would come back whole
    // under a search box that still has text in it.
    auto applyFilter = [avail, search]() {
        const QString q = search->text();
        QListWidgetItem *sole = nullptr;
        int shown = 0;
        for (int i = 0; i < avail->count(); ++i) {
            QListWidgetItem *item = avail->item(i);
            const bool keep = game_visibility::matchesSearch(
                item->data(Qt::UserRole + 1).toString(),
                item->data(Qt::UserRole).toString(),
                item->data(Qt::UserRole + 2).toStringList(), q);
            item->setHidden(!keep);
            if (keep) { sole = item; ++shown; }
        }
        if (shown == 1) avail->setCurrentItem(sole);
        else if (avail->currentItem() && avail->currentItem()->isHidden())
            avail->setCurrentItem(nullptr);
    };

    auto fillAvail = [this, avail, &applyFilter]() {
        const QString keep = avail->currentItem()
            ? avail->currentItem()->data(Qt::UserRole).toString() : QString();
        avail->clear();
        QSet<QString> added;
        for (const GameProfile &gp : m_profiles->games()) added.insert(gp.id);
        struct Row { const GameAdapter *a; bool found; };
        QList<Row> rows;
        for (const GameAdapter *a : GameAdapterRegistry::all()) {
            if (added.contains(a->id())) continue;
            // Found: the sweep saw an install, of this edition, with its
            // engine. Unknown (never swept) is not found - it is nothing yet.
            const game_detect::Result det = m_gameDetect.value(a->id());
            rows.append({a, det.installed() && det.detected()});
        }
        // Found here first, then the curated (pinned) games, then the rest;
        // by name within each group.
        std::stable_sort(rows.begin(), rows.end(), [](const Row &x, const Row &y) {
            if (x.found != y.found) return x.found;
            if (x.a->pinned() != y.a->pinned()) return x.a->pinned();
            return x.a->displayName().compare(y.a->displayName(), Qt::CaseInsensitive) < 0;
        });
        for (const Row &r : rows) {
            QString label = r.a->displayName();
            if (r.found) label += QStringLiteral("   - ") + T("games_dialog_found");
            auto *item = new QListWidgetItem(label, avail);
            item->setData(Qt::UserRole, r.a->id());
            item->setData(Qt::UserRole + 1, r.a->displayName());
            // The undecorated name, the id and the other names it answers to
            // are what the filter reads; the label is not, or "found on this
            // machine" would make every installed game match "found".
            item->setData(Qt::UserRole + 2, r.a->searchAliases());
            if (r.a->id() == keep) avail->setCurrentItem(item);
        }
        applyFilter();
    };

    // The list's order becomes the registry's. A drop is a remove and an
    // insert in some order, so this runs after the event, and the registry
    // rejects any half-way state (a game missing or doubled) on its own.
    auto applyOrder = [this, yours, &fillYours]() {
        QStringList ids;
        for (int i = 0; i < yours->count(); ++i)
            ids << yours->item(i)->data(Qt::UserRole).toString();
        if (m_profiles->reorder(ids)) updateGameButton();
        fillYours();
    };
    auto scheduleApply = [&dlg, &filling, &applyOrder]() {
        if (filling) return;
        QTimer::singleShot(0, &dlg, [&applyOrder]() { applyOrder(); });
    };
    connect(yours->model(), &QAbstractItemModel::rowsMoved,    &dlg, scheduleApply);
    connect(yours->model(), &QAbstractItemModel::rowsInserted, &dlg, scheduleApply);

    auto moveRow = [yours, &filling, &applyOrder](int delta) {
        const int row = yours->currentRow();
        if (row < 0) return;
        const int to = row + delta;
        if (to < 0 || to >= yours->count()) return;
        filling = true;
        QListWidgetItem *item = yours->takeItem(row);
        yours->insertItem(to, item);
        yours->setCurrentItem(item);
        filling = false;
        applyOrder();
    };
    connect(upBtn,   &QPushButton::clicked, &dlg, [moveRow]() { moveRow(-1); });
    connect(downBtn, &QPushButton::clicked, &dlg, [moveRow]() { moveRow(+1); });

    auto indexOf = [this](const QString &id) {
        for (int i = 0; i < m_profiles->size(); ++i)
            if (m_profiles->games()[i].id == id) return i;
        return -1;
    };

    connect(removeBtn, &QPushButton::clicked, &dlg, [&]() {
        QListWidgetItem *item = yours->currentItem();
        if (!item) return;
        const QString id = item->data(Qt::UserRole).toString();
        if (indexOf(id) < 0) return;
        if (m_profiles->size() <= 1) {
            ui::info(&dlg, T("games_dialog_title"), T("games_dialog_remove_last"));
            return;
        }
        if (!ui::confirm(&dlg, T("games_dialog_title"),
                         T("games_dialog_remove_confirm").arg(item->text())))
            return;
        // The list on screen is the current game's: leave it for a neighbour
        // first, which saves it and loads the other, then forget it.
        if (indexOf(id) == m_profiles->currentIndex())
            switchToGame(indexOf(id) == 0 ? 1 : indexOf(id) - 1);
        if (m_profiles->removeGame(indexOf(id))) updateGameButton();
        fillYours();
        fillAvail();
    });

    connect(addBtn, &QPushButton::clicked, &dlg, [&]() {
        QListWidgetItem *item = avail->currentItem();
        if (!item) return;
        // The existing flow: locate the game (or ask), pick a mods folder,
        // create the profile and switch to it, with its own dialogs.
        addAndDetectGame(item->data(Qt::UserRole).toString(),
                         item->data(Qt::UserRole + 1).toString());
        fillYours();
        fillAvail();
    });
    connect(avail, &QListWidget::itemDoubleClicked, &dlg,
            [addBtn](QListWidgetItem *) { addBtn->click(); });

    auto syncRescan = [this, rescanBtn]() { rescanBtn->setEnabled(!m_gameDetectRunning); };
    connect(rescanBtn, &QPushButton::clicked, &dlg, [this, &syncRescan]() {
        runGameDetectSweep(/*announce=*/true);
        syncRescan();
    });
    connect(this, &MainWindow::gameDetectUpdated, &dlg, [&fillAvail, &syncRescan]() {
        fillAvail();
        syncRescan();
    });

    connect(search, &QLineEdit::textChanged, &dlg,
            [&applyFilter](const QString &) { applyFilter(); });
    // Enter on the box adds whatever the query has settled on, which after a
    // narrowing to one row is the one thing you meant.
    connect(search, &QLineEdit::returnPressed, &dlg,
            [addBtn]() { addBtn->click(); });

    fillYours();
    fillAvail();
    // The marks are the last sweep's until one has run this session.
    if (!m_gameDetectSwept && !m_gameDetectRunning) runGameDetectSweep(/*announce=*/false);
    syncRescan();
    // Typing is how you find a game in a list this long, so the caret starts
    // there rather than on whichever row happens to be first.
    search->setFocus();
    dlg.exec();
}
