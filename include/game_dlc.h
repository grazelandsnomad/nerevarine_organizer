#ifndef GAME_DLC_H
#define GAME_DLC_H

// The official add-ons a game ships as separate plugins, and whether a piece
// of installer text is about one.
//
// FOMODs ask about them constantly - True Storms: Wasteland Edition opens on
// "Far Harbor DLC (optional)" and "Nuka-World DLC (optional)", both ticked,
// the second described as "NUKA-WORLD DLC REQUIRED" - and the manager knows
// the answer: the add-on's plugin is in the game's Data folder or it is not.
// Said out loud it is a tick on what works and a warning on what would
// install a plugin whose master is missing, which stops the game at launch.
//
// Proper installers state this as a <fileDependency> and fomod_conditions
// answers it already. This is for the many that only say it in words.
//
// -- Where the file names come from -------------------------------------
//
// Read off installs on this machine (2026-12-25), never from memory: the
// whole point is to say "you do not have this" about a file, and a name
// guessed wrong says it about every install. Skyrim's three, Fallout 4's
// six, Fallout 3's five and Fallout New Vegas's nine were listed from their
// own Data folders. Oblivion and Starfield are deliberately absent - no copy
// here to read - and a game with no table simply gets no verdict.
//
// -- Names that are also ordinary words ---------------------------------
//
// Skyrim's three are the hard ones: Dawnguard is a faction, Hearthfire a
// month of the in-game calendar, and Dragonborn is the player. An option
// called "Dragonborn Shouts" is not about the add-on. So those are marked
// ambiguous and count only where the surrounding text says DLC, add-on or
// expansion - which a group named "DLC patches" does, and a shout does not.
// Fallout's names are specific titles and need no such help.
//
// Qt Core only, no file access: the caller owns the question of what is
// installed (fomod_facts.h answers it).

#include <QList>
#include <QString>
#include <QStringList>

namespace game_dlc {

struct Dlc {
    QString     name;    // "Far Harbor", as a caption should say it
    QString     plugin;  // "DLCCoast.esm", the file the game installs
    QStringList also;    // other spellings installers use for it
    bool        ambiguous = false;   // see the header: needs the word DLC
};

// The add-ons of `gameId` (a GameAdapter id), empty for a game with no table.
QList<Dlc> forGame(const QString &gameId);

// Does this text claim to be about an add-on at all? "DLC", "add-on",
// "addon", "expansion", as whole words.
bool saysDlc(const QString &text);

// The add-ons `text` names, in table order. `context` is the wording around
// the option - its group and step names - and is read for nothing but the
// DLC claim an ambiguous name needs.
//
// A name that every occurrence negates ("No Far Harbor", "without
// Nuka-World") is NOT named: an option for players who lack the add-on is
// the opposite of an option that needs it, and ticking it on the strength of
// the name would install exactly the wrong half.
QList<Dlc> namedIn(const QString &text, const QString &context,
                   const QString &gameId);

} // namespace game_dlc

#endif // GAME_DLC_H
