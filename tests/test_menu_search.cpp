// test_menu_search - the type-to-filter row at the top of a popup menu.
//
// What has to be true is a keyboard contract, and nothing but a real QMenu
// with real key events can show it: the box takes what you type, and the menu
// keeps everything that drives a menu. A unit test can be exact about it
// because event filters run in reverse order of installation - a spy
// installed BEFORE menu_search's runs AFTER it, so the spy sees precisely the
// keys menu_search let through.
//
// QApplication, offscreen. No window is shown.

#include "menu_search.h"

#include <QAction>
#include <QApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QWidgetAction>

#include <iostream>

#include "test_harness.h"

namespace {

// Everything menu_search did not consume.
class Spy : public QObject {
public:
    QList<int> seen;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::KeyPress)
            seen << static_cast<QKeyEvent *>(event)->key();
        return false;
    }
};

struct Fixture {
    QMenu      menu;
    Spy       *spy  = nullptr;
    QLineEdit *edit = nullptr;

    Fixture()
    {
        menu.addAction(QStringLiteral("Skyrim"));
        menu.addAction(QStringLiteral("Morrowind"));
        // Installed first, so it runs LAST and only sees what got through.
        spy = new Spy;
        spy->setParent(&menu);
        menu.installEventFilter(spy);
        edit = menu_search::install(&menu, QStringLiteral("Type to find a game…"));
    }

    // Returns true when the key reached the menu, false when the row ate it.
    bool send(int key, const QString &text = {},
              Qt::KeyboardModifiers mods = Qt::NoModifier)
    {
        spy->seen.clear();
        QKeyEvent ev(QEvent::KeyPress, key, mods, text);
        QCoreApplication::sendEvent(&menu, &ev);
        return spy->seen.contains(key);
    }
};

void testTypingLandsInTheBox()
{
    std::cout << "\n[menu_search: what you type goes in the box]\n";
    Fixture f;
    check("the row is the menu's first entry, and it is a widget",
          !f.menu.actions().isEmpty()
              && qobject_cast<QWidgetAction *>(f.menu.actions().first()) != nullptr);
    check("and the box starts empty", f.edit->text().isEmpty());
    // Never focusable: a line edit that took focus inside a popup would eat
    // the arrow keys the menu needs.
    check("the box never takes focus", f.edit->focusPolicy() == Qt::NoFocus);

    f.send(Qt::Key_K, QStringLiteral("k"));
    check("a letter is typed", f.edit->text() == "k", f.edit->text());
    f.send(Qt::Key_O, QStringLiteral("o"));
    check("and the next one appends", f.edit->text() == "ko", f.edit->text());
    check("the menu never saw either of them",
          !f.send(Qt::Key_T, QStringLiteral("t")));

    f.send(Qt::Key_Space, QStringLiteral(" "));
    f.send(Qt::Key_2, QStringLiteral("2"));
    check("a space inside a query is kept, so two words work",
          f.edit->text() == "kot 2", f.edit->text());

    f.send(Qt::Key_Backspace);
    f.send(Qt::Key_Backspace);
    check("backspace takes them back off", f.edit->text() == "kot", f.edit->text());
    check("and the menu did not see the backspace either",
          !f.send(Qt::Key_Backspace));
    check("which left three characters, not four",
          f.edit->text() == "ko", f.edit->text());
}

void testTheMenuKeepsItsOwnKeys()
{
    std::cout << "\n[menu_search: the menu still answers its own keyboard]\n";
    Fixture f;
    f.send(Qt::Key_K, QStringLiteral("k"));
    const QString typed = f.edit->text();

    // Navigation and activation arrive with no text at all, or with a control
    // character, and must reach the menu untouched.
    for (const auto &[name, key, text] :
         {std::tuple{"Down", int(Qt::Key_Down), QString()},
          std::tuple{"Up", int(Qt::Key_Up), QString()},
          std::tuple{"Left", int(Qt::Key_Left), QString()},
          std::tuple{"Right", int(Qt::Key_Right), QString()},
          std::tuple{"Home", int(Qt::Key_Home), QString()},
          std::tuple{"Return", int(Qt::Key_Return), QStringLiteral("\r")},
          std::tuple{"Enter", int(Qt::Key_Enter), QStringLiteral("\r")},
          std::tuple{"Tab", int(Qt::Key_Tab), QStringLiteral("\t")}}) {
        check(qPrintable(QStringLiteral("%1 reaches the menu").arg(name)),
              f.send(key, text));
        check(qPrintable(QStringLiteral("%1 types nothing").arg(name)),
              f.edit->text() == typed, f.edit->text());
    }

    // A shortcut is not typing.
    check("Ctrl+A reaches the menu",
          f.send(Qt::Key_A, QStringLiteral("a"), Qt::ControlModifier));
    check("and types nothing", f.edit->text() == typed, f.edit->text());
}

void testEscapeClearsBeforeItCloses()
{
    std::cout << "\n[menu_search: escape clears first, closes second]\n";
    Fixture f;
    f.send(Qt::Key_K, QStringLiteral("k"));
    check("escape with a query is ours",
          !f.send(Qt::Key_Escape, QStringLiteral("\x1b")));
    check("and clears the box", f.edit->text().isEmpty(), f.edit->text());
    check("escape with an empty box belongs to the menu, which closes it",
          f.send(Qt::Key_Escape, QStringLiteral("\x1b")));

    // A leading space would be a query of nothing, and in a menu it is as
    // likely to be a misfired activation: swallowed, so it does neither.
    check("a leading space is swallowed",
          !f.send(Qt::Key_Space, QStringLiteral(" ")));
    check("and leaves the box empty", f.edit->text().isEmpty(), f.edit->text());
}

void testTheBoxIsTheOnlyCopyOfTheQuery()
{
    std::cout << "\n[menu_search: one query, and the box holds it]\n";
    Fixture f;
    int changes = 0;
    QObject::connect(f.edit, &QLineEdit::textChanged, f.edit,
                     [&changes](const QString &) { ++changes; });
    f.send(Qt::Key_K, QStringLiteral("k"));
    f.send(Qt::Key_O, QStringLiteral("o"));
    check("typing reports every change, which is what the filter hangs off",
          changes == 2, QString::number(changes));

    // The clear button writes the same text, so the caller needs no second
    // route for it.
    f.edit->clear();
    check("and clearing it reports one more", changes == 3, QString::number(changes));
    check("the box is the query", f.edit->text().isEmpty());
}

void testEveryOpeningStartsEmpty()
{
    std::cout << "\n[menu_search: a query does not outlive the popup]\n";
    Fixture f;
    f.send(Qt::Key_K, QStringLiteral("k"));
    check("something is typed", f.edit->text() == "k");
    // The menu object outlives its own popup, so without this the next
    // opening would still be filtered and the rows it hid would look gone.
    f.menu.popup(QPoint(0, 0));
    check("opening it again starts from nothing", f.edit->text().isEmpty(),
          f.edit->text());
    f.menu.hide();
}

} // namespace

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
    QApplication app(argc, argv);

    testTypingLandsInTheBox();
    testTheMenuKeepsItsOwnKeys();
    testEscapeClearsBeforeItCloses();
    testTheBoxIsTheOnlyCopyOfTheQuery();
    testEveryOpeningStartsEmpty();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
