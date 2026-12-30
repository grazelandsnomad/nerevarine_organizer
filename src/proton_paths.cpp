#include "proton_paths.h"

#include <QDir>

namespace proton {

QString prefixUserDir(const QString &compatdataRoot, const QString &appId)
{
    if (compatdataRoot.isEmpty() || appId.isEmpty()) return {};
    return QDir::cleanPath(compatdataRoot + "/" + appId
                           + "/pfx/drive_c/users/steamuser");
}

QString userRegPath(const QString &compatdataRoot, const QString &appId)
{
    if (compatdataRoot.isEmpty() || appId.isEmpty()) return {};
    return QDir::cleanPath(compatdataRoot + "/" + appId + "/pfx/user.reg");
}

QString localAppData(const QString &prefixUserDir, const QString &folder)
{
    if (prefixUserDir.isEmpty()) return {};
    QString p = prefixUserDir + "/AppData/Local";
    if (!folder.isEmpty()) p += "/" + folder;
    return QDir::cleanPath(p);
}

QStringList myGamesDirs(const QString &prefixUserDir, const QString &folder)
{
    if (prefixUserDir.isEmpty()) return {};
    // Newer Proton uses "Documents/My Games"; older prefixes used the XP-era
    // "My Documents/My Games". Probe both.
    const QStringList bases = {
        prefixUserDir + "/Documents/My Games",
        prefixUserDir + "/My Documents/My Games",
    };
    QStringList out;
    for (const QString &b : bases) {
        const QString p = folder.isEmpty() ? b : b + "/" + folder;
        out << QDir::cleanPath(p);
    }
    return out;
}

QStringList documentsDirs(const QString &prefixUserDir, const QString &sub)
{
    if (prefixUserDir.isEmpty()) return {};
    // Same two spellings myGamesDirs probes, one level up: what differs
    // between Proton versions is the Documents folder itself, not what a
    // game puts inside it.
    const QStringList bases = {
        prefixUserDir + "/Documents",
        prefixUserDir + "/My Documents",
    };
    QStringList out;
    for (const QString &b : bases) {
        const QString p = sub.isEmpty() ? b : b + "/" + sub;
        out << QDir::cleanPath(p);
    }
    return out;
}

QStringList compatdataRootsFromCommon(const QStringList &commonRoots)
{
    static const QString kSuffix = QStringLiteral("/steamapps/common");
    QStringList out;
    for (const QString &c : commonRoots) {
        if (!c.endsWith(kSuffix)) continue;             // unexpected shape
        const QString lib = c.left(c.size() - kSuffix.size());
        const QString cd = QDir::cleanPath(lib + "/steamapps/compatdata");
        if (!out.contains(cd)) out << cd;
    }
    return out;
}

QString compatdataRootForInstall(const QString &installPath)
{
    static const QString kMarker = QStringLiteral("/steamapps/common/");
    const int idx = installPath.indexOf(kMarker);
    if (idx <= 0) return {};
    return QDir::cleanPath(installPath.left(idx)
                           + QStringLiteral("/steamapps/compatdata"));
}

bool prefixPathBelongsTo(const QString &path, const QStringList &compatdataRoots)
{
    static const QString kMarker = QStringLiteral("/steamapps/compatdata/");
    const int idx = path.indexOf(kMarker);
    if (idx < 0) return true;           // not a Steam prefix: not ours to judge
    const QString root = QDir::cleanPath(path.left(idx)
                                         + QStringLiteral("/steamapps/compatdata"));
    for (const QString &cand : compatdataRoots)
        if (QDir::cleanPath(cand) == root) return true;
    return false;
}

} // namespace proton
