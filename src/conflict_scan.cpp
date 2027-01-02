#include "conflict_scan.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QStringList>
#include <atomic>
#include <memory>

#include "bsareader.h"
#include "pluginparser.h"
#include "root_routes.h"

ConflictMap scanConflicts(QList<ConflictScanInput>           mods,
                          std::shared_ptr<std::atomic<bool>> cancel,
                          const root_routes::Routes         &routes)
{
    static const QStringList contentExts{".esp", ".esm", ".omwaddon", ".omwscripts"};
    ConflictMap all;

    for (const auto &m : mods) {
        if (cancel->load()) return {};

        // Where this mod's routed files land, so a bare patch.fat and a
        // data_win32/patch.fat are listed under the one path they share,
        // matching the arrows the mod list paints.
        const QHash<QString, QString> dests =
            root_routes::destinations(m.modPath, routes);

        // Same data= roots as syncOpenMWConfig: plugin dirs, then resource
        // roots as fallback for pure-asset mods.
        QStringList roots;
        for (const auto &p : plugins::collectDataFolders(m.modPath, contentExts))
            roots << p.first;
        if (roots.isEmpty()) {
            roots = plugins::collectResourceFolders(m.modPath);
            if (roots.isEmpty()) roots << m.modPath;
        }

        for (const QString &root : roots) {
            if (cancel->load()) return {};
            const int rootLen = root.length() + 1;
            QDirIterator it(root, QDir::Files | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                if (cancel->load()) return {};
                it.next();
                const QString full = it.filePath();
                const QString rel  = full.mid(rootLen).toLower();
                if (rel.isEmpty()) continue;

                all[dests.value(rel, rel)].append({m.modLabel, root, QString()});

                // Peek inside .bsa so packed assets show up alongside loose
                // files - Morrowind's, and Oblivion's, Fallout's and
                // Skyrim's too. A Fallout 4 .ba2 is a different container
                // and still lists nothing.
                if (rel.endsWith(QStringLiteral(".bsa"))) {
                    const QString bsaName = QFileInfo(full).fileName();
                    for (const QString &inner : bsa::listBsaFiles(full)) {
                        if (cancel->load()) return {};
                        if (!inner.isEmpty())
                            all[inner].append({m.modLabel, root, bsaName});
                    }
                }
            }
        }
    }

    // Drop single-provider entries; keep only the conflicts.
    for (auto it = all.begin(); it != all.end(); ) {
        if (it.value().size() < 2) it = all.erase(it);
        else ++it;
    }
    return all;
}
