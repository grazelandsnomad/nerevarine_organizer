#ifndef GAME_VISIBILITY_H
#define GAME_VISIBILITY_H

// game_visibility - which of the games you added belong in the dropdown.
//
// Before 0.78 the game menu was a catalogue and a click on any entry created
// that game's profile on the spot, so a config picked up games the user never
// meant to add - Arcania and Mortal Shell in the one this was written for,
// 29 entries of which 9 were installed. The menu is the user's own list now,
// which does not help a list that was filled by accident a year ago.
//
// So a game the machine has been looked at for and does not have is left out
// of the menu. Left out, not removed: the profile stays in the config and the
// entry comes back by itself if the game turns up again. That matters because
// re-adding is NOT the inverse of removing - createGameProfile builds a fresh
// profile with a fresh modlist filename, and several older profiles point at
// the legacy name, so a remove-and-re-add would orphan their mod list.
//
// Four things stop this hiding something it should not:
//
//   * Unknown is not Missing. Presence::Unknown is 0 and is what any absent
//     or older cache entry reads back as, so "nobody has looked" must never
//     read as "not installed" - the same default trap that once emptied a
//     load order (see game_detect.h). Result::detected() is the test, and it
//     is true for Unknown by design; it is also what tells an install apart
//     from THIS game's install, which "installed" alone cannot: Skyrim SE
//     and AE share one app, one folder and one exe, so an SE profile on a
//     1.7 install is present on disk and still not that game.
//   * A game with mods in its folder stays, whatever the sweep says. The
//     install may have moved or gone while the user's work has not, and
//     game_detect records exactly this as Result::hasMods.
//   * The current game stays, always. Hiding the one on screen would leave
//     the window showing a game its own menu denies.
//   * If the sweep found NOTHING installed, it is not evidence. An unplugged
//     drive, a Steam library mid-update or a first run on a new machine makes
//     every game read Missing at once, and the answer to that is to hide
//     nothing rather than empty the menu.
//
// Pure: lists in, ids out, no filesystem and no settings.

#include "game_detect.h"
#include "game_profiles.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

namespace game_visibility {

// The added games to leave out of the dropdown. `currentId` is never among
// them. Empty whenever the detection results are not worth acting on.
QSet<QString> hiddenIds(const QList<GameProfile> &added,
                        const QHash<QString, game_detect::Result> &detected,
                        const QString &currentId);

// Does this game survive what the user has typed into the add list's filter?
//
// Every whitespace-separated token of `query` has to be the start of some
// WORD of the display name, of one of `aliases`, or of `id`. Word-start
// rather than substring, because the point of a one-letter query is to cut
// sixty games down hard: "k" keeps Knights of the Old Republic and Kingdom
// Come and drops Skyrim, where a substring test would keep all three. Per
// token, so "old republic" and "kotor 2" are questions you can ask.
//
// Why it exists: the add list sorts by display name and QListWidget's own
// type-ahead jumps to the first row STARTING with what you type, so a game
// whose name begins with a word you were not thinking of is unreachable by
// keyboard. Pressing k in a list holding "Star Wars: Knights of the Old
// Republic" went to Kingdom Come, every time (2026-12-28).
//
// An empty or whitespace query matches everything: a filter nobody has typed
// into hides nothing. Pass the UNDECORATED name - the list's labels carry a
// "found on this machine" suffix, and searching that would match every
// installed game on the word "found".
bool matchesSearch(const QString &displayName, const QString &id,
                   const QStringList &aliases, const QString &query);

} // namespace game_visibility

#endif // GAME_VISIBILITY_H
