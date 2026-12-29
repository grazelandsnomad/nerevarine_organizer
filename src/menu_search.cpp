#include "menu_search.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QWidget>
#include <QWidgetAction>

namespace {

// Turns the menu's own key presses into text in the box, so the box never
// has to hold focus and the menu keeps answering its navigation keys.
class Typing : public QObject {
public:
    Typing(QLineEdit *edit, QObject *parent) : QObject(parent), m_edit(edit) {}

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() != QEvent::KeyPress) return false;
        auto *key = static_cast<QKeyEvent *>(event);
        // A shortcut is not typing. Shift is, or there would be no capitals.
        if (key->modifiers() & (Qt::ControlModifier | Qt::AltModifier
                                | Qt::MetaModifier))
            return false;

        if (key->key() == Qt::Key_Backspace) {
            const QString text = m_edit->text();
            if (!text.isEmpty()) m_edit->setText(text.chopped(1));
            return true;
        }
        if (key->key() == Qt::Key_Escape) {
            // Empty box: not ours, let the menu close as it always has.
            if (m_edit->text().isEmpty()) return false;
            m_edit->clear();
            return true;
        }

        // Everything the menu drives itself arrives here with no text at all
        // (the arrows, the function keys) or with a control character
        // (Return is "\r", Tab is "\t"), and goes straight through.
        const QString typed = key->text();
        if (typed.isEmpty() || !typed.at(0).isPrint()) return false;
        // A space at the start would be a query of nothing, and in a menu it
        // is as likely to be a misfired "activate this row". Swallowed, so
        // it neither types nor picks.
        if (typed == QLatin1String(" ") && m_edit->text().isEmpty()) return true;

        m_edit->setText(m_edit->text() + typed);
        return true;
    }

private:
    QLineEdit *m_edit;
};

} // namespace

namespace menu_search {

QLineEdit *install(QMenu *menu, const QString &placeholder)
{
    // The edit sits in a holder so it can have margins: a QWidgetAction's
    // widget is placed hard against the menu's frame otherwise.
    auto *holder = new QWidget(menu);
    auto *layout = new QHBoxLayout(holder);
    layout->setContentsMargins(6, 4, 6, 4);

    auto *edit = new QLineEdit(holder);
    edit->setPlaceholderText(placeholder);
    edit->setClearButtonEnabled(true);
    // Never focused, on purpose: see menu_search.h. The keys arrive through
    // the event filter below instead.
    edit->setFocusPolicy(Qt::NoFocus);
    edit->setMinimumWidth(240);
    layout->addWidget(edit);

    auto *action = new QWidgetAction(menu);
    action->setDefaultWidget(holder);
    const QList<QAction *> existing = menu->actions();
    if (existing.isEmpty()) menu->addAction(action);
    else                    menu->insertAction(existing.first(), action);

    // Parented to the menu, so it dies with it - updateGameButton throws the
    // whole menu away and builds another on every change.
    menu->installEventFilter(new Typing(edit, menu));

    // Every opening starts empty. The menu outlives its own popup, so a query
    // left behind would still be filtering the next time it is opened, and
    // the rows it hid would look like rows that had gone.
    QObject::connect(menu, &QMenu::aboutToShow, edit, [edit]() { edit->clear(); });
    return edit;
}

} // namespace menu_search
