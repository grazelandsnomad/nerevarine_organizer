#ifndef MENU_SEARCH_H
#define MENU_SEARCH_H

// menu_search - a type-to-filter row at the top of a popup menu.
//
// A QMenu already answers the keyboard, badly: a letter jumps to the first
// entry whose text STARTS with it, so an entry filed under a word you were
// not thinking of cannot be reached by typing at all, and a letter no entry
// begins with does nothing whatsoever. The game dropdown is sixteen entries
// of somebody's own games; pressing k in it moved nothing, which is what
// this exists for (2026-12-28).
//
// The hard part is the keyboard, not the filtering. A QMenu is a popup that
// holds the keyboard for itself, and a QLineEdit inside it that took focus
// would swallow the arrow keys and Enter that make a menu a menu. So the
// edit never takes focus: an event filter on the menu turns printable keys
// and Backspace into edits of its text and consumes them, which also stops
// QMenu's own jump-to-letter from running, while arrows, Enter, Tab and the
// rest pass straight through untouched. Escape clears the box when there is
// something in it and closes the menu when there is not, as every search
// field behaves.
//
// The caller owns the filtering: connect to the returned edit's textChanged
// and show or hide actions. The edit's text is the only copy of the query -
// the event filter writes it, the clear button writes it, and both arrive at
// the caller the same way.
//
// Known wart, not worth the fix it would need: the row is an enabled action
// like any other, so the first Down after opening the menu may highlight it
// before the first real entry. Typing is the point of it; arrowing past it
// costs one keystroke.

#include <QString>

class QLineEdit;
class QMenu;

namespace menu_search {

// Puts the row at the top of `menu` and returns its line edit. The menu owns
// everything created here, so it all goes when the menu is replaced.
QLineEdit *install(QMenu *menu, const QString &placeholder);

} // namespace menu_search

#endif // MENU_SEARCH_H
