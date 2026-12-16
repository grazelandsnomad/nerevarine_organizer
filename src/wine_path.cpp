#include "wine_path.h"

#include <QDir>

namespace wine_path {

QString toWindows(const QString &linuxPath, bool trailingBackslash)
{
    if (!linuxPath.startsWith(QLatin1Char('/'))) return {};
    // cleanPath collapses "//" and "/./", resolves "..", and drops a trailing
    // separator (except on "/" itself).
    QString out = QStringLiteral("Z:") + QDir::cleanPath(linuxPath);
    out.replace(QLatin1Char('/'), QLatin1Char('\\'));
    if (trailingBackslash && !out.endsWith(QLatin1Char('\\'))) out += QLatin1Char('\\');
    return out;
}

QString dirSwitch(const QString &switchName, const QString &linuxDir)
{
    const QString dir = toWindows(linuxDir, /*trailingBackslash=*/true);
    if (dir.isEmpty()) return {};
    return switchName + QLatin1Char(':') + dir;
}

QString toLinux(const QString &windowsPath)
{
    if (windowsPath.size() < 3) return {};
    if (windowsPath.at(0).toUpper() != QLatin1Char('Z') ||
        windowsPath.at(1) != QLatin1Char(':'))
        return {};
    const QChar sep = windowsPath.at(2);
    if (sep != QLatin1Char('\\') && sep != QLatin1Char('/')) return {};
    QString rest = windowsPath.mid(2);
    rest.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return QDir::cleanPath(rest);
}

} // namespace wine_path
