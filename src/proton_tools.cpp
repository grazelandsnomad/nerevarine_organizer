#include "proton_tools.h"

#include "logging.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace proton_tools {

QStringList defaultSteamLibraries()
{
    return {QDir::homePath() + QStringLiteral("/.local/share/Steam"),
            QDir::homePath() + QStringLiteral("/.steam/steam")};
}

Prefix resolvePrefix(const QString &appId, const QString &anchorPath,
                     const QStringList &fallbackLibraries)
{
    Prefix p;
    p.appId = appId;
    if (appId.isEmpty()) {
        p.problem = QStringLiteral("no-appid");
        return p;
    }

    // Cut the anchor at its "steamapps" component rather than walking up a
    // fixed number of levels: exes sit at different depths (Skyrim at the game
    // root, Cyberpunk under bin/x64) and Data/ one deeper still.
    const QString clean = QDir::cleanPath(anchorPath);
    const int     at    = clean.indexOf(QLatin1String("/steamapps/"));
    if (at > 0) {
        const QString c =
            clean.left(at) + QStringLiteral("/steamapps/compatdata/") + appId;
        if (QDir(c).exists()) p.compatdata = c;
    }
    if (p.compatdata.isEmpty()) {
        for (const QString &lib : fallbackLibraries) {
            const QString c =
                QDir::cleanPath(lib + QStringLiteral("/steamapps/compatdata/") + appId);
            if (QDir(c).exists()) {
                p.compatdata = c;
                break;
            }
        }
    }
    if (p.compatdata.isEmpty()) {
        qCWarning(logging::lcLaunch) << "proton: no compatdata for app" << appId;
        p.problem = QStringLiteral("no-compatdata");
        return p;
    }

    QFile info(p.compatdata + QStringLiteral("/config_info"));
    if (!info.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qCWarning(logging::lcLaunch) << "proton: unreadable" << info.fileName();
        p.problem = QStringLiteral("no-config-info");
        return p;
    }
    const QStringList lines = QString::fromUtf8(info.readAll()).split(QLatin1Char('\n'));
    info.close();
    if (lines.size() < 4) {
        qCWarning(logging::lcLaunch) << "proton: config_info too short";
        p.problem = QStringLiteral("config-info-short");
        return p;
    }
    const QString marker  = lines.value(1).trimmed();
    const int     filesAt = marker.indexOf(QLatin1String("/files/"));
    if (filesAt <= 0) {
        qCWarning(logging::lcLaunch) << "proton: cannot find the runner from" << marker;
        p.problem = QStringLiteral("no-proton-root");
        return p;
    }
    p.runner       = marker.left(filesAt) + QStringLiteral("/proton");
    p.steamClient  = lines.value(3).trimmed();
    p.runnerExists = QFileInfo::exists(p.runner);
    if (!p.runnerExists) {
        qCWarning(logging::lcLaunch) << "proton: no runner at" << p.runner;
        p.problem = QStringLiteral("no-runner");
    }
    return p;
}

Command build(const Prefix &prefix, const QString &exePath, const QStringList &exeArgs)
{
    if (!prefix.valid() || exePath.isEmpty()) return {};
    Command c;
    c.program    = prefix.runner;
    c.args       = QStringList{QStringLiteral("run"), exePath} + exeArgs;
    c.env        = {{QStringLiteral("STEAM_COMPAT_DATA_PATH"), prefix.compatdata},
                    {QStringLiteral("STEAM_COMPAT_CLIENT_INSTALL_PATH"), prefix.steamClient},
                    {QStringLiteral("SteamAppId"), prefix.appId},
                    {QStringLiteral("SteamGameId"), prefix.appId},
                    // Xalia is Proton's accessibility and gamepad layer for
                    // Steam Deck, on by default (proton: PROTON_USE_XALIA).
                    // Nothing here is played with a gamepad, and on
                    // 2026-12-18 it spent a TexGen run throwing
                    // TaskCanceledException at a window whose process had
                    // gone, ending in "double free or corruption" and exit 1
                    // with no log written at all.
                    {QStringLiteral("PROTON_USE_XALIA"), QStringLiteral("0")}};
    c.workingDir = QFileInfo(exePath).path();
    return c;
}

Command buildNative(const QString &exePath, const QStringList &exeArgs)
{
    if (exePath.isEmpty()) return {};
    Command c;
    c.program    = exePath;
    c.args       = exeArgs;
    c.workingDir = QFileInfo(exePath).path();
    return c;
}

Command forThisOs(const Prefix &prefix, const QString &exePath,
                  const QStringList &exeArgs)
{
#ifdef Q_OS_WIN
    Q_UNUSED(prefix);
    return buildNative(exePath, exeArgs);
#else
    return build(prefix, exePath, exeArgs);
#endif
}

} // namespace proton_tools
