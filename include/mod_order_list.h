#ifndef MOD_ORDER_LIST_H
#define MOD_ORDER_LIST_H

// mod_order_list - the lines of an engine's "load these, in this order" file.
//
// Two games here keep one: Kingdom Come's Mods/mod_order.txt (mod ids) and
// Conan Exiles' ConanSandbox/Mods/modlist.txt (pak paths). Each loads ONLY
// what its file names, top to bottom, the last entry winning - and each is
// also written by something other than this manager: the player, a Steam
// Workshop download, the game's own mod screen. So writing one must not
// switch off what was loading before it was written. The merge is the same
// for both, so it lives once, here; what an entry IS (an id, a path) and how
// it is spelled is each engine's business and stays with it.
//
// Pure: lists in, a list out.

#include <QString>
#include <QStringList>

namespace mod_order {

// The lines of the file, in order:
//
//   - `existing` given (the install already has the file): its entries stay,
//     in their order, and that is all that stays. What the player left out of
//     their own list stays out.
//   - `existing` null (no file, so everything was loading): `workshop` and
//     then `byHand` are named first, which is the order the game uses by
//     itself.
//
// `ours`, in list order, always comes last, and is named once. Comparison
// is case-folded throughout: both games are Windows programs, and their
// ids and paths are read as such.
QStringList merge(const QStringList *existing, const QStringList &workshop,
                  const QStringList &byHand, const QStringList &ours);

} // namespace mod_order

#endif // MOD_ORDER_LIST_H
