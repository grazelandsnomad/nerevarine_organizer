#include "game_visibility.h"

namespace game_visibility {

QSet<QString> hiddenIds(const QList<GameProfile> &added,
                        const QHash<QString, game_detect::Result> &detected,
                        const QString &currentId)
{
    QSet<QString> out;
    if (added.size() <= 1) return out;   // never hide the only one

    // Is this run's answer worth acting on at all? One installed game is
    // enough to show the stores were readable; none at all means the sweep
    // could not see this machine properly, and every game reading Missing
    // together is that, not sixteen uninstalls.
    bool anyInstalled = false;
    for (const GameProfile &gp : added)
        if (detected.value(gp.id).installed()) { anyInstalled = true; break; }
    if (!anyInstalled) return out;

    for (const GameProfile &gp : added) {
        if (gp.id == currentId) continue;
        const game_detect::Result det = detected.value(gp.id);
        // Only a game looked for and not found, and only one the user has no
        // mods for - their work outlives the install.
        if (det.presence != game_detect::Presence::Missing) continue;
        if (det.hasMods) continue;
        out.insert(gp.id);
    }

    // Leave at least one entry standing, whatever the sweep says.
    if (out.size() >= added.size()) out.clear();
    return out;
}

} // namespace game_visibility
