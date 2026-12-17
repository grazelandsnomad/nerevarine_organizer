#include "caseless_fs.h"

#include <QDir>
#include <QFileInfo>

namespace caseless {

QString resolve(const QString &root, const QString &rel)
{
    if (root.isEmpty()) return {};
    QString cur = QDir::cleanPath(root);
    if (!QFileInfo::exists(cur)) return {};
    const QStringList parts = rel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString exact = cur + QLatin1Char('/') + part;
        if (QFileInfo::exists(exact)) {
            cur = exact;
            continue;
        }
        const QStringList names = QDir(cur).entryList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        QString found;
        for (const QString &n : names)
            if (n.compare(part, Qt::CaseInsensitive) == 0) {
                found = n;
                break;
            }
        if (found.isEmpty()) return {};
        cur += QLatin1Char('/') + found;
    }
    return cur;
}

bool exists(const QString &root, const QString &rel)
{
    return !resolve(root, rel).isEmpty();
}

QStringList files(const QString &root, const QString &rel, const QString &wildcard)
{
    const QString dir = rel.isEmpty() ? QDir::cleanPath(root) : resolve(root, rel);
    if (dir.isEmpty() || !QFileInfo(dir).isDir()) return {};
    // QDir name filters match without case unless QDir::CaseSensitive is set.
    return QDir(dir).entryList({wildcard}, QDir::Files, QDir::Name);
}

} // namespace caseless
