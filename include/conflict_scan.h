#ifndef CONFLICT_SCAN_H
#define CONFLICT_SCAN_H

#include <QList>
#include <QMap>
#include <QString>

#include "root_routes.h"

#include <atomic>
#include <memory>

struct ConflictScanInput {
    QString modLabel;
    QString modPath;
};

struct ConflictProvider {
    QString mod;
    QString root;
    QString sourceBsa; // empty for loose files; filename (e.g. "Morrowind.bsa") otherwise
};

using ConflictMap = QMap<QString, QList<ConflictProvider>>;

// Worker-thread entry point. Touches only POD types + filesystem - no Qt
// widgets, no MainWindow state. Callers pass a shared cancel flag; the scan
// checks it between mods, between data roots, and inside the per-directory
// iterator so kill-latency stays low even on huge mods.
// `routes` is where the active game sends a mod's routed files, so two mods
// that ship the same file in different shapes are listed under the one path
// they both land on, as the mod list's arrows report them.
ConflictMap scanConflicts(QList<ConflictScanInput>           mods,
                          std::shared_ptr<std::atomic<bool>> cancel,
                          const root_routes::Routes         &routes = {});

#endif // CONFLICT_SCAN_H
