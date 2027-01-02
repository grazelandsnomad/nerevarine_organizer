#include "master_satisfaction.h"

#include "pluginparser.h"

#include <QHash>
#include <QSet>
#include <functional>

namespace openmw {

QSet<QString> findUnsatisfiedMasters(
    const QList<PluginRef> &plugins,
    QSet<QString>           availableLower,
    const std::function<QStringList(const QString &)> &mastersOf)
{
    // Whatever the caller handed over, or the file itself. The per-call cache
    // below still earns its keep either way: the fixpoint loop asks about the
    // same plugin once per pass.
    const auto read = mastersOf
        ? mastersOf
        : std::function<QStringList(const QString &)>(&plugins::readTes3Masters);
    QHash<QString, QStringList> mastersCache;
    auto mastersFor = [&](const PluginRef &pr) -> const QStringList& {
        auto it = mastersCache.constFind(pr.fullPath);
        if (it != mastersCache.constEnd()) return it.value();
        return *mastersCache.insert(pr.fullPath, read(pr.fullPath));
    };

    QSet<QString> unsatisfied;

    // Fixpoint loop: each pass may add plugins to `unsatisfied`, which
    // removes them from availableLower so their dependents are caught next.
    bool changed = true;
    while (changed) {
        changed = false;
        for (const PluginRef &pr : plugins) {
            if (unsatisfied.contains(pr.filename)) continue;
            for (const QString &m : mastersFor(pr)) {
                if (!availableLower.contains(m.toLower())) {
                    unsatisfied.insert(pr.filename);
                    availableLower.remove(pr.filename.toLower());
                    changed = true;
                    break;
                }
            }
        }
    }
    return unsatisfied;
}

QList<PluginRef> carriedBy(const QList<PluginRef> &plugins,
                           const QStringList      &loadOrder,
                           const QSet<QString>    &suppressed)
{
    QSet<QString> held;
    held.reserve(suppressed.size());
    for (const QString &cf : suppressed) held.insert(cf.toLower());

    QSet<QString> carried;
    carried.reserve(loadOrder.size());
    for (const QString &cf : loadOrder)
        if (!held.contains(cf.toLower())) carried.insert(cf.toLower());

    QList<PluginRef> out;
    out.reserve(plugins.size());
    for (const PluginRef &pr : plugins)
        if (carried.contains(pr.filename.toLower())) out.append(pr);
    return out;
}

} // namespace openmw
