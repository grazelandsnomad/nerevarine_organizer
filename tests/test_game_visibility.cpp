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

// What the add list keeps while you type. The reason this exists: that list
// is sorted by display name and QListWidget jumps to the first row STARTING
// with the typed letter, so KOTOR filed as "Star Wars: Knights of the Old
// Republic" could not be reached by keyboard at all - k went to Kingdom Come
// (2026-12-28).
void testTypingNarrowsTheAddList()
{
    std::cout << "\n[matchesSearch: typing narrows the games you can add]\n";
    const auto hit = [](const char *name, const char *id, const QStringList &aliases,
                        const char *query) {
        return game_visibility::matchesSearch(QString::fromUtf8(name),
                                              QString::fromLatin1(id), aliases,
                                              QString::fromUtf8(query));
    };
    const QStringList kotorAlias{"Star Wars", "swkotor"};
    const QStringList kotor2Alias{"Star Wars", "swkotor2", "The Sith Lords"};
    const char *k1 = "Knights of the Old Republic (KOTOR)";
    const char *k2 = "Knights of the Old Republic II (KOTOR 2)";

    check("nothing typed keeps everything",
          hit(k1, "kotor", kotorAlias, "")
              && hit("Skyrim Special Edition", "skyrimspecialedition", {}, "   "));

    // One letter: the honest answer is every K game, not just the two asked
    // for - Kingdom Come starts with K too, and no filter can pretend
    // otherwise. What matters is that it is four rows and not sixty.
    check("k keeps both KOTORs", hit(k1, "kotor", kotorAlias, "k")
                                     && hit(k2, "kotor2", kotor2Alias, "k"));
    check("and Kingdom Come, which also starts with k",
          hit("Kingdom Come: Deliverance", "kingdomcome", {}, "k"));
    check("but not Skyrim, which only contains one",
          !hit("Skyrim Special Edition", "skyrimspecialedition", {}, "k"));

    // Two letters is where it lands: "Kingdom" is k-i.
    check("ko keeps the KOTORs", hit(k1, "kotor", kotorAlias, "ko")
                                     && hit(k2, "kotor2", kotor2Alias, "ko"));
    check("and drops Kingdom Come",
          !hit("Kingdom Come: Deliverance", "kingdomcome", {}, "ko"));

    // The parenthesis has to come off the label or no query reaches KOTOR,
    // and the digit has to be its own word or "kotor 2" cannot work.
    check("kotor matches through the brackets", hit(k1, "kotor", kotorAlias, "kotor"));
    check("kotor 2 is the sequel and only the sequel",
          hit(k2, "kotor2", kotor2Alias, "kotor 2")
              && !hit(k1, "kotor", kotorAlias, "kotor 2"));
    check("and kotor2 as one word finds it through the id",
          hit(k2, "kotor2", kotor2Alias, "kotor2"));

    // Several tokens, each of which has to land somewhere.
    check("old republic matches both",
          hit(k1, "kotor", kotorAlias, "old republic")
              && hit(k2, "kotor2", kotor2Alias, "old republic"));
    check("republic old matches too - order is not a word's business",
          hit(k1, "kotor", kotorAlias, "republic old"));
    check("old wars matches nothing here, because no label has both",
          !hit("Kingdom Come: Deliverance", "kingdomcome", {}, "old wars"));

    // The aliases: the shops say STAR WARS and the label does not.
    check("star wars finds them through the alias",
          hit(k1, "kotor", kotorAlias, "star wars")
              && hit(k2, "kotor2", kotor2Alias, "star wars"));
    check("sith finds the sequel only",
          hit(k2, "kotor2", kotor2Alias, "sith")
              && !hit(k1, "kotor", kotorAlias, "sith"));
    check("and the exe name finds it, since that is the other name people see",
          hit(k1, "kotor", kotorAlias, "swkotor"));

    // Word-start, not substring: this is what makes one letter useful.
    check("the middle of a word is not a match",
          !hit(k1, "kotor", kotorAlias, "otor"));
    check("nor is a word nobody has", !hit(k1, "kotor", kotorAlias, "witcher"));

    // The list's labels carry a "found on this machine" suffix; the
    // undecorated name is what gets passed, so that word is not searchable.
    check("the found-here decoration is not part of the name",
          !hit(k1, "kotor", kotorAlias, "found"));

    // Case and punctuation are noise on both sides.
    check("case does not matter", hit(k1, "kotor", kotorAlias, "KNIGHTS"));
    check("nor does punctuation in the query",
          hit("Fallout: New Vegas", "falloutnewvegas", {}, "fallout:"));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    testTheProfileThatReportedThis();
    testAnInstallThatIsNotThisGame();
    testWhatMustNeverBeHidden();
    testTypingNarrowsTheAddList();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
