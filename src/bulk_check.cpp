#include "bulk_check.h"
#include "modentry.h"

#include <QSet>

#include <algorithm>

namespace bulk_check {

QList<int> rowsToSet(const QList<ModEntry> &entries, const QList<int> &candidates,
                     bool enable)
{
    QList<int> out;
    out.reserve(candidates.size());
    for (int row : candidates) {
        if (row < 0 || row >= entries.size()) continue;
        const ModEntry &e = entries.at(row);
        if (!e.isMod()) continue;          // separators carry no check state
        if (e.checked == enable) continue; // already there; writing costs a pass
        out.append(row);
    }
    return out;
}

QList<int> contextTargets(const QList<ModEntry> &entries,
                          const QList<int> &selectedRows, int clickedRow)
{
    const auto usable = [&entries](int row) {
        return row >= 0 && row < entries.size() && entries.at(row).isMod();
    };

    QSet<int> seen;
    QList<int> out;
    out.reserve(selectedRows.size() + 1);
    for (int row : selectedRows)
        if (usable(row) && !seen.contains(row)) { seen.insert(row); out.append(row); }
    if (usable(clickedRow) && !seen.contains(clickedRow)) out.append(clickedRow);

    // List order, not selection order: QItemSelectionModel hands its indices
    // back range by range, so a selection built by Ctrl-clicking upwards comes
    // out backwards. Nothing downstream depends on the order, but a status
    // message that says "Disabled 5" after an undo should mean the same five
    // in the same order every time.
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace bulk_check
