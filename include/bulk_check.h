#pragma once

// bulk_check - which rows a "turn these on / turn these off" action actually
// has to touch.
//
// Pure, so the rule can be tested without a window: the cost of getting it
// wrong is not a wrong answer but a slow one. Every check-state write fires
// a mod-count refresh and a section recount, each a full pass over the list
// plus a copy of it, so writing to rows that already hold the wanted state
// turns a 400-mod toggle into 400 full passes for nothing. The model itself
// drops a no-op write, but only after the signal has been raised.
//
// Separators are excluded here rather than at the call site: a separator is
// not checkable (ModlistModel::flags strips the flag) and reads back as
// Unchecked, so a selection that happens to include one would otherwise look
// like a row that needs turning on, forever.

#include "modentry.h"

#include <QList>

namespace bulk_check {

// The subset of `candidates` (row indices into `entries`) that are mods and
// are not already `enable`. Out-of-range indices are ignored. Order and
// duplicates are preserved from `candidates`, so the caller can rely on it
// for a stable status message; an empty result means there is nothing to do
// and no undo step worth pushing.
QList<int> rowsToSet(const QList<ModEntry> &entries, const QList<int> &candidates,
                     bool enable);

// Which mod rows a context-menu entry acts on: every selected mod, plus the
// row that was right-clicked when it is not among them. In list order, each
// row once, separators and out-of-range indices dropped.
//
// Every entry in that menu has to answer this the same way, and one of them
// did not: with five mods selected, "Disable" read as the obvious thing to
// click and turned off only the row under the cursor, while "Mark as utility
// mod" two lines below it took all five. (Reported 2026-12-15.)
//
// The clicked row is folded in because a right-click does not always join the
// selection: Qt leaves it alone when Ctrl or Shift is held, so the cursor can
// sit on a row that no action would otherwise reach.
QList<int> contextTargets(const QList<ModEntry> &entries,
                          const QList<int> &selectedRows, int clickedRow);

} // namespace bulk_check
