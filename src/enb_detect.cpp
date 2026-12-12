#include "enb_detect.h"

#include "game_runtime.h"

#include <QDir>
#include <QFileInfo>

namespace enb_detect {

State inGameRoot(const QString &gameRoot)
{
    if (gameRoot.isEmpty() || !QFileInfo::exists(gameRoot)) return State::Unknown;

    // game_runtime::fileInRoot rather than QFile::exists: a Linux disk keeps
    // whatever spelling the archive had and the game, a Windows program,
    // never minds - the same reason every other beside-the-exe lookup in this
    // app goes through it.
    const bool wrapper = !game_runtime::fileInRoot(gameRoot, QStringLiteral("d3d11.dll")).isEmpty()
                      || !game_runtime::fileInRoot(gameRoot, QStringLiteral("dxgi.dll")).isEmpty();
    if (!wrapper) return State::Absent;

    if (!game_runtime::fileInRoot(gameRoot, QStringLiteral("enbseries.ini")).isEmpty()
        || !game_runtime::fileInRoot(gameRoot, QStringLiteral("enblocal.ini")).isEmpty())
        return State::Present;

    // The presets folder, matched without case like the files above.
    const QDir root(gameRoot);
    for (const QString &d : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (d.compare(QLatin1String("enbseries"), Qt::CaseInsensitive) == 0)
            return State::Present;

    // A wrapper with none of ENB's own files: ReShade, or a hook this does
    // not know. Not ENB.
    return State::Absent;
}

} // namespace enb_detect
