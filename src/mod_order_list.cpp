#include "mod_order_list.h"

#include <QSet>

namespace mod_order {

QStringList merge(const QStringList *existing, const QStringList &workshop,
                  const QStringList &byHand, const QStringList &ours)
{
    QStringList   out;
    QSet<QString> seen; // case-folded: the games are Windows programs
    for (const QString &id : ours) seen.insert(id.toCaseFolded());
    const QStringList before = existing ? *existing : workshop + byHand;
    for (const QString &line : before) {
        const QString id = line.trimmed();
        if (id.isEmpty() || seen.contains(id.toCaseFolded())) continue;
        seen.insert(id.toCaseFolded());
        out << id;
    }
    seen.clear();
    for (const QString &id : ours) {
        if (seen.contains(id.toCaseFolded())) continue;
        seen.insert(id.toCaseFolded());
        out << id;
    }
    return out;
}

} // namespace mod_order
