// Pairing a translation with the mod it translates, from the names alone.
//
// Every name in here is real, off the 114-mod Skyrim list this was written
// for. That matters more than usual: the rule is a heuristic over strings
// authors typed by hand, so the only honest evidence that it works is the
// strings they actually typed. The whole measured set is pinned below -
// 24 pairs, and nothing else on the list marked - so a later loosening that
// gains one pair and invents another is visible immediately.

#include "translation_names.h"

#include <QCoreApplication>

#include <iostream>

#include "test_harness.h"

namespace {

using translation_names::Pair;
using translation_names::Row;

QList<Row> mods(const QStringList &names)
{
    QList<Row> out;
    for (const QString &n : names) out << Row{n, true};
    return out;
}

// The source row `name` was paired with, or "" when it was not paired at all.
QString sourceOf(const QList<Row> &rows, const QString &name,
                 const QString &target = QStringLiteral("spanish"))
{
    const QList<Pair> ps = translation_names::pairs(rows, target);
    for (const Pair &p : ps)
        if (rows[p.translation].name == name) return rows[p.source].name;
    return {};
}

// ---------------------------------------------------------------------
// The two the user reported, and the four that already worked.

void testTheReportedPairs()
{
    std::cout << "\n[the pairs this was reported for]\n";
    const QList<Row> rows = mods({
        QStringLiteral("Olenveld"),
        QStringLiteral("Olenveld Spanish"),
        QStringLiteral("Siege at Icemoth"),
        QStringLiteral("Siege at Icemoth (ES)"),
        QStringLiteral("SkyTEST - Realistic Animals and Predators SE"),
        QStringLiteral("SkyTEST - Realistic Animals and Predators SE - traduccion espanol"),
        QStringLiteral("Lawless - A Bandit Overhaul"),
        QStringLiteral("Lawless - A Bandit Overhaul Spanish"),
        QStringLiteral("True Storms Special Edition - Thunder Rain and Weather Redone"),
        QStringLiteral("True Storms Special Edition - Thunder Rain and Weather Redone"
                       " - Spanish Translation"),
    });

    check("the English exonym pairs, as it always did",
          sourceOf(rows, QStringLiteral("Olenveld Spanish"))
              == QStringLiteral("Olenveld"));
    check("a bracketed ISO code pairs",
          sourceOf(rows, QStringLiteral("Siege at Icemoth (ES)"))
              == QStringLiteral("Siege at Icemoth"));
    check("the language written in its own language pairs",
          sourceOf(rows, QStringLiteral("SkyTEST - Realistic Animals and Predators SE"
                                        " - traduccion espanol"))
              == QStringLiteral("SkyTEST - Realistic Animals and Predators SE"));
    check("a suffix with no separator pairs",
          sourceOf(rows, QStringLiteral("Lawless - A Bandit Overhaul Spanish"))
              == QStringLiteral("Lawless - A Bandit Overhaul"));
    check("and so does one spelled out in full",
          sourceOf(rows, QStringLiteral("True Storms Special Edition - Thunder Rain"
                                        " and Weather Redone - Spanish Translation"))
              == QStringLiteral("True Storms Special Edition - Thunder Rain and"
                                " Weather Redone"));

    // Direction is the whole point: the base must never be reported as the
    // translation of its own translation.
    const QList<Pair> ps = translation_names::pairs(rows, QStringLiteral("spanish"));
    check("five pairs, no more", ps.size() == 5, QString::number(ps.size()));
    bool directed = true;
    for (const Pair &p : ps)
        if (!rows[p.translation].name.contains(QStringLiteral("Spanish"), Qt::CaseInsensitive)
            && !rows[p.translation].name.contains(QStringLiteral("espanol"))
            && !rows[p.translation].name.contains(QStringLiteral("(ES)")))
            directed = false;
    check("every pair points from the translation at its source", directed);
}

// The names that only pair because of one folding rule each. Each of these
// was a miss before that rule existed.
void testTheDecoratedNames()
{
    std::cout << "\n[names the base kept decorations on]\n";

    const QList<Row> dash = mods({QStringLiteral("Land of Vominheim SE"),
                                  QStringLiteral("Land of Vominheim - SE - Spanish Translation")});
    check("one extra dash does not break it",
          sourceOf(dash, QStringLiteral("Land of Vominheim - SE - Spanish Translation"))
              == QStringLiteral("Land of Vominheim SE"));

    const QList<Row> ver = mods({QStringLiteral("Civil War Aftermath SE"),
                                 QStringLiteral("Civil War Aftermath Ver. Spanish")});
    check("a 'Ver.' between the name and the language is peeled",
          sourceOf(ver, QStringLiteral("Civil War Aftermath Ver. Spanish"))
              == QStringLiteral("Civil War Aftermath SE"));

    const QList<Row> mid = mods({
        QStringLiteral("Traverse the Ulvenwald - 3.3 - Trees and Forests of Skyrim"),
        QStringLiteral("Traverse the Ulvenwald - Trees and Forests of Skyrim"
                       " - Castellano - Spanish")});
    check("a version number inside the base's name is ignored",
          sourceOf(mid, QStringLiteral("Traverse the Ulvenwald - Trees and Forests"
                                       " of Skyrim - Castellano - Spanish"))
              == QStringLiteral("Traverse the Ulvenwald - 3.3 - Trees and Forests of Skyrim"));

    const QList<Row> dl = mods({
        QStringLiteral("Animated Carriage 112397 1.2.1 2026-07-25T02-59Z Yj6wQRvIp"),
        QStringLiteral("Animated Carriage - Spanish")});
    check("a Nexus download's tail is ignored",
          sourceOf(dl, QStringLiteral("Animated Carriage - Spanish"))
              == QStringLiteral("Animated Carriage 112397 1.2.1 2026-07-25T02-59Z Yj6wQRvIp"));

    const QList<Row> deco = mods({
        QStringLiteral("Forfeoranna Heim SSE"),
        QStringLiteral("Forfeoranna Heim SSE - Spanish (Nerevarine)")});
    check("a bracket sitting on top of the claim is stepped over",
          sourceOf(deco, QStringLiteral("Forfeoranna Heim SSE - Spanish (Nerevarine)"))
              == QStringLiteral("Forfeoranna Heim SSE"));

    const QList<Row> longer = mods({
        QStringLiteral("Grand Solitude - The Walls of High King Erling"),
        QStringLiteral("Grand Solitude Spanish")});
    check("the base may be the longer name",
          sourceOf(longer, QStringLiteral("Grand Solitude Spanish"))
              == QStringLiteral("Grand Solitude - The Walls of High King Erling"));

    const QList<Row> suffix = mods({QStringLiteral("Use or Take SKSE_2"),
                                    QStringLiteral("Use or Take SKSE - Spanish translation")});
    check("and it may carry a folder suffix",
          sourceOf(suffix, QStringLiteral("Use or Take SKSE - Spanish translation"))
              == QStringLiteral("Use or Take SKSE_2"));
}

// The limit, pinned on purpose. Bridging this needs acronym tolerance or
// subsequence matching, and both of those start pairing unrelated mods on a
// list of this size. The content scan gets it right; this must not guess.
void testTheOneItMustNotGuess()
{
    std::cout << "\n[a base that was renamed, not decorated]\n";
    const QList<Row> rows = mods({
        QStringLiteral("RSSE Children Overhaul 1.1.3 with hotfix"
                       " 1-2650-1-1-3HF1-1583835543"),
        QStringLiteral("RS Children Overhaul - Spanish"),
    });
    check("RS does not reach RSSE",
          sourceOf(rows, QStringLiteral("RS Children Overhaul - Spanish")).isEmpty());
    check("and nothing at all is paired",
          translation_names::pairs(rows, QStringLiteral("spanish")).isEmpty());
}

// Each of these two letters is a real abbreviation for something that is not
// a language, and each appears in real mod names.
void testTheIsoCodeTrap()
{
    std::cout << "\n[two letters that are not a language]\n";

    const QList<Row> de = mods({QStringLiteral("Mafia II"),
                                QStringLiteral("Mafia II DE")});          // Definitive Edition
    check("a bare trailing code is never a claim",
          translation_names::pairs(de, QStringLiteral("german")).isEmpty());

    const QList<Row> tr = mods({QStringLiteral("Patch for Purists"),
                                QStringLiteral("Patch for Purists TR")}); // Tamriel Rebuilt
    check("not even for the user's own language",
          translation_names::pairs(tr, QStringLiteral("turkish")).isEmpty());

    const QList<Row> es = mods({QStringLiteral("Siege at Icemoth"),
                                QStringLiteral("Siege at Icemoth (ES)")});
    check("a bracketed code needs a target language to mean anything",
          translation_names::pairs(es, QString()).isEmpty());
    check("and only answers for that one language",
          translation_names::pairs(es, QStringLiteral("german")).isEmpty());
    check("while the right target language pairs it",
          translation_names::pairs(es, QStringLiteral("spanish")).size() == 1);

    const QList<Row> dashEs = mods({QStringLiteral("Civil War Battlefields"),
                                    QStringLiteral("Civil War Battlefields - ES")});
    check("a dash-delimited ISO code pairs for the target language",
          sourceOf(dashEs, QStringLiteral("Civil War Battlefields - ES"))
              == QStringLiteral("Civil War Battlefields"));
    check("a dash-delimited ISO code needs a target language",
          translation_names::pairs(dashEs, QString()).isEmpty());
    check("and only answers for that one language",
          translation_names::pairs(dashEs, QStringLiteral("german")).isEmpty());

    const QList<Row> gluedEs = mods({QStringLiteral("The Isle Of Valefrost SE"),
                                     QStringLiteral("The Isle Of Valefrost SE - ES (Spanish)"),
                                     QStringLiteral("Heart of Cydonia"),
                                     QStringLiteral("Heart of Cydonia-ES")});
    check("dash-ES before a bracketed language still peels cleanly",
          sourceOf(gluedEs, QStringLiteral("The Isle Of Valefrost SE - ES (Spanish)"))
              == QStringLiteral("The Isle Of Valefrost SE"));
    check("glued uppercase -ES pairs for the target language",
          sourceOf(gluedEs, QStringLiteral("Heart of Cydonia-ES"))
              == QStringLiteral("Heart of Cydonia"));

    const QList<Row> hyphenWord = mods({QStringLiteral("Check"),
                                        QStringLiteral("Check-it")});
    check("a lowercase hyphenated word is not mistaken for an ISO code",
          translation_names::pairs(hyphenWord, QStringLiteral("italian")).isEmpty());
}

void testWhatIsNotATranslation()
{
    std::cout << "\n[claims that are not claims]\n";

    const QList<Row> eng = mods({QStringLiteral("Bonemold Weapons"),
                                 QStringLiteral("Bonemold Weapons - English")});
    check("English names no language, so it pairs nothing",
          translation_names::pairs(eng, QStringLiteral("spanish")).isEmpty());

    const QList<Row> word = mods({QStringLiteral("Armor Pack"),
                                  QStringLiteral("Thai Armor Pack")});
    check("a marker that is not at the end is not a claim",
          translation_names::pairs(word, QStringLiteral("thai")).isEmpty());

    const QList<Row> inside = mods({QStringLiteral("Olenveld"),
                                    QStringLiteral("Olenveld Thalmor")});
    check("nor is one buried inside a longer word",
          translation_names::pairs(inside, QStringLiteral("thai")).isEmpty());

    const QList<Row> alone = mods({QStringLiteral("Better Crowd Citizens Spanish")});
    check("a translation whose source is not installed pairs nothing",
          translation_names::pairs(alone, QStringLiteral("spanish")).isEmpty());

    const QList<Row> plain = mods({QStringLiteral("Olenveld"),
                                   QStringLiteral("Siege at Icemoth")});
    check("two unrelated mods pair nothing",
          translation_names::pairs(plain, QStringLiteral("spanish")).isEmpty());

    // A separator's text must never be read as a mod name.
    QList<Row> withSep = mods({QStringLiteral("Olenveld"),
                               QStringLiteral("Olenveld Spanish")});
    withSep.insert(1, Row{QStringLiteral("Olenveld"), false});
    const QList<Pair> ps = translation_names::pairs(withSep, QStringLiteral("spanish"));
    check("a separator is never a source",
          ps.size() == 1 && ps.first().source == 0, QString::number(ps.size()));
}

void testSiblingTranslationsDoNotPairWithEachOther()
{
    std::cout << "\n[two translations of the same mod]\n";
    const QList<Row> rows = mods({
        QStringLiteral("Olenveld"),
        QStringLiteral("Olenveld Spanish"),
        QStringLiteral("Olenveld Traduccion"),
        QStringLiteral("Olenveld Italiano"),
    });
    const QList<Pair> ps = translation_names::pairs(rows, QStringLiteral("spanish"));
    check("all three point at the base", ps.size() == 3, QString::number(ps.size()));
    bool allAtBase = true;
    for (const Pair &p : ps) if (p.source != 0) allAtBase = false;
    check("and none at each other", allAtBase);
    check("the language is named where the name named one",
          sourceOf(rows, QStringLiteral("Olenveld Italiano")) == QStringLiteral("Olenveld"));
}

// Four more real shapes, each of which paired with nothing (or with the
// wrong mod) until the names were read a little more carefully.
void testTheShapesThatUsedToMiss()
{
    std::cout << "\n[an edition tag, a glued marker, an author credit]\n";

    const QList<Row> ed = mods({QStringLiteral("Darkend"),
                                QStringLiteral("Darkend SE Spanish")});
    check("the edition tag is not part of the name",
          sourceOf(ed, QStringLiteral("Darkend SE Spanish"))
              == QStringLiteral("Darkend"));

    // The risk the tag-dropping carries: two genuinely different rows that
    // differ only by the tag. The exact match has to win over the loose one.
    const QList<Row> both = mods({QStringLiteral("Falskaar"),
                                  QStringLiteral("Falskaar SE"),
                                  QStringLiteral("Falskaar SE - Spanish")});
    check("and where both editions are installed, the exact one wins",
          sourceOf(both, QStringLiteral("Falskaar SE - Spanish"))
              == QStringLiteral("Falskaar SE"),
          sourceOf(both, QStringLiteral("Falskaar SE - Spanish")));

    const QList<Row> glued = mods({
        QStringLiteral("Embershard Mine - Revisited"),
        QStringLiteral("Embershard Mine - Revisited-spanish by xlwarrior"),
        QStringLiteral("Ustengrav - Revisited"),
        QStringLiteral("Ustengrav - Revisited-Spanish by xlwarrior"),
    });
    check("a hyphen-glued marker behind an author credit still reads",
          sourceOf(glued, QStringLiteral("Embershard Mine - Revisited-spanish by xlwarrior"))
              == QStringLiteral("Embershard Mine - Revisited"));
    check("and the author's other mod is not confused with it",
          sourceOf(glued, QStringLiteral("Ustengrav - Revisited-Spanish by xlwarrior"))
              == QStringLiteral("Ustengrav - Revisited"));

    // The guard on the author rule: a credit alone claims no language, so a
    // mod simply named after its author pairs with nothing.
    const QList<Row> credit = mods({QStringLiteral("Some Mod"),
                                    QStringLiteral("Some Mod by Someone")});
    check("an author credit with no language word behind it pairs nothing",
          translation_names::pairs(credit, QStringLiteral("spanish")).isEmpty());
}

// A bare number is a version on one name and a sequel on the next, and the
// only way to have both is to read the list twice. A later simplification
// that keeps only one of the two passes breaks exactly one of these.
void testASequelNumberIsNotAVersion()
{
    std::cout << "\n[a number that means the mod, and one that means nothing]\n";

    const QList<Row> rows = mods({
        QStringLiteral("Pandorable's NPCs - males"),
        QStringLiteral("Pandorable's NPCs - males - Spanish Translation"),
        QStringLiteral("Pandorable's NPCs - males 2"),
        QStringLiteral("Pandorable's NPCs - males 2 - Spanish Translation"),
    });
    check("the sequel's translation takes the sequel",
          sourceOf(rows, QStringLiteral("Pandorable's NPCs - males 2 - Spanish Translation"))
              == QStringLiteral("Pandorable's NPCs - males 2"),
          sourceOf(rows, QStringLiteral("Pandorable's NPCs - males 2 - Spanish Translation")));
    check("and the first one still takes the first",
          sourceOf(rows, QStringLiteral("Pandorable's NPCs - males - Spanish Translation"))
              == QStringLiteral("Pandorable's NPCs - males"),
          sourceOf(rows, QStringLiteral("Pandorable's NPCs - males - Spanish Translation")));

    // The other half: a version sitting in the middle of the base's name,
    // which the translation never carried. Only the second pass reaches it.
    const QList<Row> ver = mods({
        QStringLiteral("Traverse the Ulvenwald - 3.3 - Trees and Forests of Skyrim"),
        QStringLiteral("Traverse the Ulvenwald - Trees and Forests of Skyrim"
                       " - Castellano - Spanish"),
    });
    check("a stray version in the base is still ignored",
          sourceOf(ver, QStringLiteral("Traverse the Ulvenwald - Trees and Forests of Skyrim"
                                       " - Castellano - Spanish"))
              == QStringLiteral("Traverse the Ulvenwald - 3.3 - Trees and Forests of Skyrim"));
}

void testAccentsFold()
{
    std::cout << "\n[the same word, spelled with and without accents]\n";
    for (const QString &n : {QStringLiteral("Olenveld Traducción"),
                             QStringLiteral("Olenveld Traduccion"),
                             QStringLiteral("Olenveld Español"),
                             QStringLiteral("Olenveld Espanol"),
                             QStringLiteral("Olenveld Castellano")}) {
        const QList<Row> rows = mods({QStringLiteral("Olenveld"), n});
        check(qPrintable(QStringLiteral("%1 pairs").arg(n)),
              sourceOf(rows, n) == QStringLiteral("Olenveld"));
    }
}

void testMatchKey()
{
    std::cout << "\n[the form two names are compared in]\n";
    check("punctuation and case go",
          translation_names::matchKey(QStringLiteral("JK's Whiterun Outskirts  - "))
              == QStringLiteral("jks whiterun outskirts"),
          translation_names::matchKey(QStringLiteral("JK's Whiterun Outskirts  - ")));
    check("and the two spellings of a name meet",
          translation_names::matchKey(QStringLiteral("JK's Whiterun Outskirts"))
              == translation_names::matchKey(QStringLiteral("JKs Whiterun Outskirts")));
    check("a version chain goes",
          translation_names::matchKey(
              QStringLiteral("Shishi - Redoran Outpost-57535-v1-1-1760726463"))
              == QStringLiteral("shishi redoran outpost"));
    // A download tail is not fully removable - "25t02" is neither a version
    // nor a hash by any rule that leaves real words alone - so the key keeps
    // a remnant and the prefix match is what carries this case. What must
    // hold is that the mod's own name survives at the front, intact.
    check("a download's id and version go, and the name leads",
          translation_names::matchKey(
              QStringLiteral("Animated Carriage 112397 1.2.1 2026-07-25T02-59Z Yj6wQRvIp"))
              .startsWith(QStringLiteral("animated carriage ")),
          translation_names::matchKey(
              QStringLiteral("Animated Carriage 112397 1.2.1 2026-07-25T02-59Z Yj6wQRvIp")));
    check("a real word of the same length stays",
          translation_names::matchKey(QStringLiteral("Realistic Animals and Predators"))
              == QStringLiteral("realistic animals and predators"));
    check("accents fold",
          translation_names::matchKey(QStringLiteral("Traducción"))
              == QStringLiteral("traduccion"));
    check("an edition tag goes either way",
          translation_names::matchKey(QStringLiteral("Darkend SE"))
              == QStringLiteral("darkend")
              && translation_names::matchKey(QStringLiteral("Darkend SE"), true)
                     == QStringLiteral("darkend"));
    check("a bare number stays only when numbers are kept",
          translation_names::matchKey(QStringLiteral("NPCs - males 2"))
                  == QStringLiteral("npcs males")
              && translation_names::matchKey(QStringLiteral("NPCs - males 2"), true)
                     == QStringLiteral("npcs males 2"));
    check("but a 'v2' is a version in both modes",
          translation_names::matchKey(QStringLiteral("Some Mod v2"), true)
              == QStringLiteral("some mod"));
}

void testStripLanguageTail()
{
    std::cout << "\n[peeling the claim off a name]\n";
    QString lang;
    check("the language is reported",
          translation_names::stripLanguageTail(
              QStringLiteral("Olenveld Spanish"), QStringLiteral("spanish"), &lang)
                  == QStringLiteral("Olenveld")
              && lang == QStringLiteral("spanish"), lang);
    check("a name with no claim peels to nothing",
          translation_names::stripLanguageTail(
              QStringLiteral("Olenveld"), QStringLiteral("spanish")).isEmpty());
    check("a name that is ONLY a claim peels to nothing",
          translation_names::stripLanguageTail(
              QStringLiteral("Spanish"), QStringLiteral("spanish")).isEmpty());
    check("both halves of 'traduccion espanol' come off",
          translation_names::stripLanguageTail(
              QStringLiteral("SkyTEST SE - traduccion espanol"), QStringLiteral("spanish"))
              == QStringLiteral("SkyTEST SE"));
}

} // namespace

// ---------------------------------------------------------------------
// A version number after the language claim.
//
// "Beyond Skyrim Bruma SPANISH 2.0.1" is what a translation packed by hand
// is called, and the same name downloaded carries the Nexus tail. The claim
// is not the last token, so nothing paired - with the base two rows above it.

void testAVersionAfterTheClaim()
{
    std::cout << "\n[a version after the claim]\n";
    const QList<Row> rows = mods({
        QStringLiteral("Beyond Skyrim - Assets SE"),
        QStringLiteral("Beyond Skyrim - Bruma SE"),
        QStringLiteral("Beyond Skyrim Bruma SPANISH 2.0.1"),
        QStringLiteral("Beyond Skyrim Bruma SPANISH 1.2-14508-1-2-1590504692"),
        QStringLiteral("Siege at Icemoth"),
        QStringLiteral("Siege at Icemoth (ES) 1.2"),
    });
    check("a version after the language is stepped over",
          sourceOf(rows, QStringLiteral("Beyond Skyrim Bruma SPANISH 2.0.1"))
              == QStringLiteral("Beyond Skyrim - Bruma SE"),
          sourceOf(rows, QStringLiteral("Beyond Skyrim Bruma SPANISH 2.0.1")));
    check("and so is a Nexus download tail",
          sourceOf(rows, QStringLiteral("Beyond Skyrim Bruma SPANISH 1.2-14508-1-2-1590504692"))
              == QStringLiteral("Beyond Skyrim - Bruma SE"));
    check("a bracketed code followed by a version still pairs",
          sourceOf(rows, QStringLiteral("Siege at Icemoth (ES) 1.2"))
              == QStringLiteral("Siege at Icemoth"));
    check("six rows, three pairs: the Assets are not mistaken for the base",
          translation_names::pairs(rows, QStringLiteral("spanish")).size() == 3);

    // The number the claim sits BEHIND is a sequel, as before.
    const QList<Row> sequel = mods({
        QStringLiteral("Pandorable's NPCs - males"),
        QStringLiteral("Pandorable's NPCs - males 2"),
        QStringLiteral("Pandorable's NPCs - males 2 - Spanish Translation"),
    });
    check("a number before the claim is still the sequel it looks like",
          sourceOf(sequel, QStringLiteral("Pandorable's NPCs - males 2 - Spanish Translation"))
              == QStringLiteral("Pandorable's NPCs - males 2"));

    // And a marker that is not at the end is still not a claim, version or no.
    const QList<Row> word = mods({QStringLiteral("Armor Pack"),
                                  QStringLiteral("Thai Armor Pack 2")});
    check("a version does not turn a leading word into a claim",
          translation_names::pairs(word, QStringLiteral("thai")).isEmpty());

    // Free-form notes after an explicit language name (e.g. local staging
    // labels like "pujar a nexus" or "con Voces") still pair with the base.
    const QList<Row> notes = mods({
        QStringLiteral("Beyond Skyrim - Bruma SE"),
        QStringLiteral("Beyond Skyrim Bruma SPANISH 2.0.1 pujar a nexus"),
        QStringLiteral("Faultier's PBR Skyrim"),
        QStringLiteral("Faultier's PBR Skyrim - SPANISH pujar a nexus"),
        QStringLiteral("Unofficial Skyrim Special Edition Patch"),
        QStringLiteral("Unofficial Skyrim Special Edition Patch - Spanish con Voces"),
    });
    check("trailing notes after version and language still pair",
          sourceOf(notes, QStringLiteral("Beyond Skyrim Bruma SPANISH 2.0.1 pujar a nexus"))
              == QStringLiteral("Beyond Skyrim - Bruma SE"));
    check("trailing notes after dash-language still pair",
          sourceOf(notes, QStringLiteral("Faultier's PBR Skyrim - SPANISH pujar a nexus"))
              == QStringLiteral("Faultier's PBR Skyrim"));
    check("trailing 'con Voces' after language still pairs",
          sourceOf(notes, QStringLiteral("Unofficial Skyrim Special Edition Patch - Spanish con Voces"))
              == QStringLiteral("Unofficial Skyrim Special Edition Patch"));

    // CamelCase translation title vs spaced base mod title.
    const QList<Row> camel = mods({
        QStringLiteral("Trade Routes - Regional Economy SE"),
        QStringLiteral("TradeRoutes - Spanish"),
    });
    check("CamelCase translation pairs with spaced base mod",
          sourceOf(camel, QStringLiteral("TradeRoutes - Spanish"))
              == QStringLiteral("Trade Routes - Regional Economy SE"));
}

// The claim at the FRONT of the name, which only the tail was ever read for.
void testTheClaimAtTheFront()
{
    std::cout << "\n[a name that opens with its language]\n";
    const QList<Row> rows = mods({
        QStringLiteral("Northbourne NPCs of the Rift"),
        QStringLiteral("Spanish - Northbourne NPCs of the Rift"),
        QStringLiteral("Bells of Skyrim"),
        QStringLiteral("Castellano - Bells of Skyrim"),
    });
    check("Spanish - X finds X",
          sourceOf(rows, QStringLiteral("Spanish - Northbourne NPCs of the Rift"))
              == QStringLiteral("Northbourne NPCs of the Rift"));
    check("and so does Castellano - X",
          sourceOf(rows, QStringLiteral("Castellano - Bells of Skyrim"))
              == QStringLiteral("Bells of Skyrim"));
    check("the base is not itself called a translation",
          sourceOf(rows, QStringLiteral("Northbourne NPCs of the Rift")).isEmpty());
}

// The front of a name is where the mod's own subject lives, so this rule is
// deliberately narrower than the tail's.
void testTheFrontRuleStaysNarrow()
{
    std::cout << "\n[what a leading word must NOT claim]\n";
    auto head = [](const QString &n) {
        return translation_names::stripLanguageHead(n, QStringLiteral("spanish"));
    };
    check("a space is not a delimiter: the mod is about a war",
          head(QStringLiteral("Spanish Civil War Overhaul")).isEmpty(),
          head(QStringLiteral("Spanish Civil War Overhaul")));
    check("a bare ISO code at the front is an abbreviation",
          head(QStringLiteral("ES - Some Mod")).isEmpty(),
          head(QStringLiteral("ES - Some Mod")));
    check("\"Translation\" names no language",
          head(QStringLiteral("Translation - Some Mod")).isEmpty(),
          head(QStringLiteral("Translation - Some Mod")));
    check("nothing after the delimiter is nothing",
          head(QStringLiteral("Spanish -")).isEmpty());
    check("an ordinary name is untouched",
          head(QStringLiteral("Bells of Skyrim")).isEmpty());
    check("but a real claim with a dash is read",
          head(QStringLiteral("Spanish - Bells of Skyrim"))
              == QStringLiteral("Bells of Skyrim"));
    check("a colon works too",
          head(QStringLiteral("Castellano: Bells of Skyrim"))
              == QStringLiteral("Bells of Skyrim"));
    check("and a claim at both ends still reaches the base",
          head(QStringLiteral("Spanish - Bells of Skyrim - Translation"))
              == QStringLiteral("Bells of Skyrim"),
          head(QStringLiteral("Spanish - Bells of Skyrim - Translation")));
    // The language it names is carried out, as the tail rule does.
    QString lang;
    translation_names::stripLanguageHead(QStringLiteral("Spanish - Bells of Skyrim"),
                                         QStringLiteral("spanish"), &lang);
    check("and it says which language", lang == QStringLiteral("spanish"), lang);
}

// A badge the translator put in FRONT of the name. Spanish releases are
// routinely published this way, and the prefix used to survive into the match
// key so the pair never met (2026-12-20).
static void testTheBadgeInFront()
{
    std::cout << "\n[a leading (Actualizado x.y.z) badge]\n";
    using translation_names::matchKey;
    using translation_names::Row;

    check("the badge is dropped from the key",
          matchKey(QStringLiteral("(Actualizado 5.0.4) Realistic Lighting Overhaul"))
              == matchKey(QStringLiteral("Realistic Lighting Overhaul")),
          matchKey(QStringLiteral("(Actualizado 5.0.4) Realistic Lighting Overhaul")));
    check("a bare version badge too",
          matchKey(QStringLiteral("(4.4.0) Unofficial SSE Patch"))
              == matchKey(QStringLiteral("Unofficial SSE Patch")));
    // Narrow on purpose: a leading parenthesis that is neither a bare version
    // nor an update word is part of the name and stays. ("(4K)" and "(SE)"
    // are poor examples - matchKey already drops those as a version token and
    // an edition tag, and has since long before this rule.)
    check("a descriptive prefix is NOT a badge",
          matchKey(QStringLiteral("(Dark) Rocks")) != matchKey(QStringLiteral("Rocks")),
          matchKey(QStringLiteral("(Dark) Rocks")));
    check("nor is a named variant",
          matchKey(QStringLiteral("(Winter) Rocks")) != matchKey(QStringLiteral("Rocks")));
    check("a name that is nothing but a badge survives",
          !matchKey(QStringLiteral("(Actualizado 1.0)")).isEmpty());

    // End to end, with the real names off the user's list.
    const QList<Row> rows{
        {QStringLiteral("Realistic Lighting Overhaul SSE"), true},
        {QStringLiteral("(Actualizado 5.0.4) Realistic Lighting Overhaul - Spanish "
                        "(Con Parches)"), true}};
    const auto ps = translation_names::pairs(rows, QStringLiteral("spanish"));
    check("and the pair is made", ps.size() == 1 && ps[0].translation == 1
                                   && ps[0].source == 0);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    testTheReportedPairs();
    testTheDecoratedNames();
    testTheOneItMustNotGuess();
    testTheIsoCodeTrap();
    testWhatIsNotATranslation();
    testAVersionAfterTheClaim();
    testSiblingTranslationsDoNotPairWithEachOther();
    testTheShapesThatUsedToMiss();
    testASequelNumberIsNotAVersion();
    testAccentsFold();
    testMatchKey();
    testStripLanguageTail();
    testTheClaimAtTheFront();
    testTheFrontRuleStaysNarrow();

    testTheBadgeInFront();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
