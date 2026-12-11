// Which added games the dropdown leaves out.
//
// The profile this exists for, counted off the real config: 29 games added,
// 9 installed, 16 the sweep looked for and did not find, 4 never looked at.
// Two of the sixteen hold mods. So fourteen go and fifteen stay.

#include "game_visibility.h"

#include <QCoreApplication>

#include <iostream>

#include "test_harness.h"

namespace {

using game_detect::Presence;
using game_detect::Result;

GameProfile game(const char *id)
{
    GameProfile gp;
    gp.id          = QString::fromLatin1(id);
    gp.displayName = QString::fromLatin1(id);
    return gp;
}

Result seen(Presence p, bool hasMods = false)
{
    Result r;
    r.presence = p;
    r.hasMods  = hasMods;
    return r;
}

// The real spread, with the real ids.
const char *kInstalled[] = {
    "morrowind", "skyrimspecialedition", "skyrimanniversaryedition", "starfield",
    "fallout4", "gothic2", "falloutnewvegas", "falloutnewvegasnvrs", "cyberpunk2077",
};
const char *kMissingNoMods[] = {
    "fallout3", "falloutlondon", "arxfatalis", "gothic1", "gothic3", "gothic3fg",
    "gothic1remake", "arcania", "darksouls", "darksoulsremastered", "darksouls2",
    "darksouls3", "mortalshell", "oblivionremastered",
};
const char *kMissingWithMods[] = { "darksouls2sotfs", "oblivion" };
const char *kUnknown[] = {
    "masseffectandromeda", "masseffectlegendaryedition",
    "grandtheftautothetrilogy", "gta4",
};

struct Fixture {
    QList<GameProfile>            added;
    QHash<QString, Result>        detected;
};

Fixture realProfile()
{
    Fixture f;
    for (const char *id : kInstalled) {
        f.added << game(id);
        f.detected.insert(QString::fromLatin1(id), seen(Presence::Installed));
    }
    for (const char *id : kMissingNoMods) {
        f.added << game(id);
        f.detected.insert(QString::fromLatin1(id), seen(Presence::Missing));
    }
    for (const char *id : kMissingWithMods) {
        f.added << game(id);
        f.detected.insert(QString::fromLatin1(id), seen(Presence::Missing, /*hasMods=*/true));
    }
    // Never swept: no entry at all, which is how an older cache reads back.
    for (const char *id : kUnknown) f.added << game(id);
    return f;
}

const QString kCurrent = QStringLiteral("skyrimanniversaryedition");

void testTheProfileThatReportedThis()
{
    std::cout << "\n[game_visibility: 29 added, 9 of them installed]\n";
    const Fixture f = realProfile();
    const QSet<QString> hidden =
        game_visibility::hiddenIds(f.added, f.detected, kCurrent);

    check("fourteen are left out", hidden.size() == 14, QString::number(hidden.size()));
    check("the ones the machine does not have",
          hidden.contains(QStringLiteral("arcania"))
              && hidden.contains(QStringLiteral("mortalshell"))
              && hidden.contains(QStringLiteral("darksouls3")));
    check("every installed game stays",
          !hidden.contains(QStringLiteral("morrowind"))
              && !hidden.contains(QStringLiteral("cyberpunk2077"))
              && !hidden.contains(QStringLiteral("gothic2")));
    // The two guards that save real work and a real answer.
    check("a game with mods stays though its install is gone",
          !hidden.contains(QStringLiteral("oblivion"))
              && !hidden.contains(QStringLiteral("darksouls2sotfs")));
    check("a game nobody has looked at stays",
          !hidden.contains(QStringLiteral("gta4"))
              && !hidden.contains(QStringLiteral("masseffectandromeda")));
}

// An install that is there and is not this game. Skyrim SE and AE are one
// Steam app, one folder and one SkyrimSE.exe; at 1.7.104 that install is
// AE's, and detection says so with editionMatches=false while presence stays
// Installed. Asking "installed?" keeps SE in the menu; asking "is this game
// here?" does not.
void testAnInstallThatIsNotThisGame()
{
    std::cout << "\n[game_visibility: present on disk, still not this game]\n";
    Fixture f = realProfile();
    f.added << game("skyrimspecialedition");
    Result se;
    se.presence       = Presence::Installed;
    se.editionMatches = false;      // the install found is AE's
    se.hasMods        = false;
    f.detected.insert(QStringLiteral("skyrimspecialedition"), se);

    const QSet<QString> hidden =
        game_visibility::hiddenIds(f.added, f.detected, kCurrent);
    check("the sibling edition's install does not keep it",
          hidden.contains(QStringLiteral("skyrimspecialedition")));
    check("and the edition that IS installed stays", !hidden.contains(kCurrent));

    // Same shape, the other axis: a game played through a separate engine
    // the machine does not have.
    Fixture g = realProfile();
    g.added << game("falloutnewvegasnvrs");
    Result noEngine;
    noEngine.presence       = Presence::Installed;
    noEngine.runtimePresent = false;
    g.detected.insert(QStringLiteral("falloutnewvegasnvrs"), noEngine);
    check("a game whose engine is missing is not here either",
          game_visibility::hiddenIds(g.added, g.detected, kCurrent)
              .contains(QStringLiteral("falloutnewvegasnvrs")));

    // A wrong-edition hit is not proof the sweep worked, so it cannot be the
    // one "installed" game that licenses hiding everything else.
    QList<GameProfile>     only = { game("skyrimspecialedition"), game("arcania"),
                                    game("mortalshell") };
    QHash<QString, Result> det;
    det.insert(QStringLiteral("skyrimspecialedition"), se);
    det.insert(QStringLiteral("arcania"),     seen(Presence::Missing));
    det.insert(QStringLiteral("mortalshell"), seen(Presence::Missing));
    check("a sweep whose only hit is the wrong edition hides nothing",
          game_visibility::hiddenIds(only, det, QString()).isEmpty());
}

void testWhatMustNeverBeHidden()
{
    std::cout << "\n[game_visibility: what no answer may hide]\n";

    {   // The one on screen, whatever the sweep says about it.
        Fixture f = realProfile();
        f.detected.insert(kCurrent, seen(Presence::Missing));
        const QSet<QString> hidden =
            game_visibility::hiddenIds(f.added, f.detected, kCurrent);
        check("the current game stays even when reported missing",
              !hidden.contains(kCurrent));
    }
    {   // An unplugged drive, a Steam library mid-update, a new machine: every
        // game reads Missing at once, which is not sixteen uninstalls.
        Fixture f = realProfile();
        for (const GameProfile &gp : f.added)
            f.detected.insert(gp.id, seen(Presence::Missing));
        check("nothing found at all hides nothing",
              game_visibility::hiddenIds(f.added, f.detected, kCurrent).isEmpty());
    }
    {   // One game, and it is gone: an empty dropdown helps nobody.
        QList<GameProfile>     one   = { game("arcania") };
        QHash<QString, Result> det;
        det.insert(QStringLiteral("arcania"), seen(Presence::Missing));
        check("the only game is never hidden",
              game_visibility::hiddenIds(one, det, QString()).isEmpty());
    }
    {   // Nothing swept yet - the first run of a new build.
        Fixture f = realProfile();
        check("an empty sweep hides nothing",
              game_visibility::hiddenIds(f.added, {}, kCurrent).isEmpty());
    }
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    testTheProfileThatReportedThis();
    testAnInstallThatIsNotThisGame();
    testWhatMustNeverBeHidden();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
