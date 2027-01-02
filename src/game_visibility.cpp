#include "game_visibility.h"
#include "game_detect.h"
#include "game_profiles.h"

#include <QStringList>
#include <utility>

namespace game_visibility {
namespace {

// The words of a label, for word-start matching. Split on anything that is
// not a letter or a digit, so "Fallout: New Vegas (nv-rs)" yields six words
// and "Knights of the Old Republic (KOTOR)" yields six including KOTOR -
// the parenthesis has to come off or no query would ever reach it.
QStringList words(const QString &text)
{
    QStringList out;
    QString cur;
    for (const QChar c : text) {
        if (c.isLetterOrNumber()) {
            cur += c.toLower();
        } else if (!cur.isEmpty()) {
            out << cur;
            cur.clear();
        }
    }
    if (!cur.isEmpty()) out << cur;
    return out;
}

} // namespace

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

bool matchesSearch(const QString &displayName, const QString &id,
                   const QStringList &aliases, const QString &query)
{
    const QStringList wanted = words(query);
    if (wanted.isEmpty()) return true;        // nothing typed hides nothing

    // Everything this game answers to, as one bag of words. The id is in
    // there because it is the shortest true name a game has - "kotor2" is
    // one token, where the label spells it "KOTOR" and "2" separately.
    QStringList have = words(displayName);
    have += words(id);
    for (const QString &alias : aliases) have += words(alias);

    for (const QString &token : wanted) {
        bool found = false;
        for (const QString &word : std::as_const(have)) {
            if (word.startsWith(token)) { found = true; break; }
        }
        if (!found) return false;             // every token has to land
    }
    return true;
}

} // namespace game_visibility
