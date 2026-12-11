#include "game_visibility.h"

namespace game_visibility {

QSet<QString> hiddenIds(const QList<GameProfile> &added,
                        const QHash<QString, game_detect::Result> &detected,
                        const QString &currentId)
{
    QSet<QString> out;
    if (added.size() <= 1) return out;   // never hide the only one

    // Is this run's answer worth acting on at all? One game really here is
    // enough to show the stores were readable; none at all means the sweep
    // could not see this machine properly, and every game reading Missing
    // together is that, not sixteen uninstalls. It has to be a game actually
    // found - an install that turned out to be the sibling edition's proves
    // the opposite of what it looks like.
    bool anyHere = false;
    for (const GameProfile &gp : added) {
        const game_detect::Result det = detected.value(gp.id);
        if (det.installed() && det.detected()) { anyHere = true; break; }
    }
    if (!anyHere) return out;

    for (const GameProfile &gp : added) {
        if (gp.id == currentId) continue;
        const game_detect::Result det = detected.value(gp.id);
        // "Is this game here", which is more than "is something there".
        // Skyrim SE and AE share one app, one folder and one SkyrimSE.exe,
        // so an SE profile on a 1.7 install reads Installed and is still not
        // that game; detected() is the question that knows the difference,
        // and the one the Manage games dialog has always asked. Unknown
        // passes it, which is what keeps a game nobody has swept for in the
        // menu.
        if (det.detected()) continue;
        // Their work outlives the install.
        if (det.hasMods) continue;
        out.insert(gp.id);
    }

    // Leave at least one entry standing, whatever the sweep says.
    if (out.size() >= added.size()) out.clear();
    return out;
}

} // namespace game_visibility
