// The verdict behind every red "no translation" caption.
//
// It lived inside TranslationScanWorker::run() - a QThread - so five calibrated
// judgements had nothing pinning them: the pairing ratio, the TES3
// near-verbatim rejector, the localized-Strings rule, and the two Partial
// thresholds. It took a user's finished translation being disowned to get them
// out where a test could reach them.

#include "translation_coverage.h"
#include "vanilla_text.h"

#include <QCoreApplication>

#include <iostream>

#include "test_harness.h"

namespace {

using translation_coverage::Entry;
using translation_coverage::Verdict;
using State = TranslationCoverage::State;

// A TES3 plugin's strings, hand-built: judge() takes StringSets directly, so
// nothing here has to touch a disk.
plugin_strings::StringSet tes3Set(const QHash<QString, QString> &core)
{
    plugin_strings::StringSet s;
    s.valid = true;
    s.tes3  = true;
    s.byKey = core;
    return s;
}

Verdict verdictFor(const QList<Verdict> &all, int modIdx)
{
    for (const Verdict &v : all)
        if (v.modIdx == modIdx) return v;
    return {};
}

// -- The regression --------------------------------------------------------

// Daedric Maul is 7 KB of one weapon plus 72 game settings its author's editor
// re-saved without meaning to. The editor filtered those and offered 2 strings;
// the user translated both and built the translation mod. The scan compared all
// 27 keys, found 25 unchanged - Bethesda's words, correctly untouched - and the
// near-verbatim rejector threw the finished translation out. The source row
// read "no translation" with its own translation one row below it.
//
// Numbers verbatim from the live pair: common=27, identical=25, ratio=0.926.
void testTheDaedricMaulShape()
{
    std::cout << "\n[a finished translation is not a near-verbatim copy]\n";

    QHash<QString, QString> source, translated;
    // The 25 the editor refuses: base-game settings the mod merely re-saved.
    for (int i = 0; i < 25; ++i) {
        const QString key = QStringLiteral("GMST:sSetting%1:STRV:0").arg(i);
        const QString txt = QStringLiteral("Bethesda's own wording %1").arg(i);
        source.insert(key, txt);
        translated.insert(key, txt);            // untouched, correctly
    }
    // The 2 the mod actually owns, and did get translated.
    source.insert("WEAP:daedric_maul:FNAM:0",   "Daedric Maul");
    translated.insert("WEAP:daedric_maul:FNAM:0", QString::fromUtf8("Mazo Daédrico"));
    source.insert("GMST:sWerewolfPopup:STRV:0", "You have been detected changing.");
    translated.insert("GMST:sWerewolfPopup:STRV:0",
                      QString::fromUtf8("Se te ha detectado cambiando."));

    const QStringList names{QStringLiteral("Daedric Maul"),
                            QStringLiteral("Daedric Maul - Spanish (Nerevarine)")};

    // Unfiltered - what shipped, and what the user reported.
    {
        const QList<Entry> entries{
            {0, "daedric_maul.esp", tes3Set(source)},
            {1, "daedric_maul.esp", tes3Set(translated)},
        };
        const auto v = verdictFor(
            translation_coverage::judge(entries, {}, names, "spanish"), 0);
        check("unfiltered, the translation is thrown out as a near-copy",
              v.state == State::NoTranslation);
    }

    // Filtered, as the scan now does before judging. The base game's 25 go, and
    // what remains is the 2 strings the mod owns - neither of them identical.
    {
        vanilla_text::Table vanilla;
        for (int i = 0; i < 25; ++i)
            vanilla.insert(QStringLiteral("sSetting%1").arg(i),
                           QStringLiteral("Bethesda's own wording %1").arg(i));

        auto a = tes3Set(source), b = tes3Set(translated);
        vanilla_text::dropBaseGameText(a, vanilla);
        vanilla_text::dropBaseGameText(b, vanilla);
        check("the filter leaves the mod's own two strings", a.byKey.size() == 2,
              QString::number(a.byKey.size()));

        const QList<Entry> entries{{0, "daedric_maul.esp", a},
                                   {1, "daedric_maul.esp", b}};
        const auto v = verdictFor(
            translation_coverage::judge(entries, {}, names, "spanish"), 0);
        check("filtered, the translation is recognised", v.state == State::Ok);
        check("and it is named as the partner",
              v.partnerMod == names[1], v.partnerMod);
    }
}

// -- The mod whose only string is a name -----------------------------------

// True Vvardenfell - Dagoths Domain ships one unique flame atronach called
// "Veythrazel" and no other text. That is a name in every language, so there is
// no translation of that mod to be missing - yet the row read "no translation"
// and the editor offered the single row to prove it.
void testAModWhoseOnlyStringIsAName()
{
    std::cout << "\n[a mod whose only string is a name needs no translation]\n";

    // The real key and value, as measured out of the plugin:
    //   CREA  NAME: VV_atronach_flame_Uni   FNAM: Veythrazel
    plugin_strings::StringSet st;
    st.valid = true;
    st.tes3  = true;
    st.auxByKey.insert(QStringLiteral("CREA:VV_atronach_flame_Uni:FNAM:0"),
                       QStringLiteral("Veythrazel"));
    translation_coverage::dropBareNames(st, {});
    check("an invented creature name is not translatable text", st.empty());

    // A lone word is exactly what term_protect::looksLikeName refuses to call a
    // name, and the FNAM key is the evidence that lets this admit it. The same
    // word without that key must survive, or every one-word string in the game
    // would vanish.
    plugin_strings::StringSet book;
    book.valid = true;
    book.tes3  = true;
    book.byKey.insert(QStringLiteral("BOOK:some_note:TEXT:0"),
                      QStringLiteral("Veythrazel"));
    translation_coverage::dropBareNames(book, {});
    check("the same word outside a display name is left alone",
          book.byKey.size() == 1);

    // A display name made of ordinary English is a description of a thing, and
    // a translation absolutely has to change it.
    plugin_strings::StringSet real;
    real.valid = true;
    real.tes3  = true;
    real.byKey.insert(QStringLiteral("WEAP:iron_dagger_x:FNAM:0"),
                      QStringLiteral("Iron Dagger"));
    real.byKey.insert(QStringLiteral("MISC:key_x:FNAM:0"),
                      QStringLiteral("Rusty Key"));
    translation_coverage::dropBareNames(real, {});
    check("an ordinary English item name stays translatable",
          real.byKey.size() == 2);

    // Several words are a description of a thing, however invented they look,
    // and this is the check that keeps the ordinary-word list from having to be
    // perfect. SM Ceremonial Morag Tong Blade ships exactly one string, and
    // term_protect knows neither "Ceremonial" nor "Blade", so on the word test
    // alone the whole phrase read as a name and a mod that genuinely wants
    // translating quietly stopped being flagged.
    plugin_strings::StringSet phrase;
    phrase.valid = true;
    phrase.tes3  = true;
    phrase.byKey.insert(QStringLiteral("WEAP:sm_m_blade:FNAM:0"),
                        QStringLiteral("Ceremonial Morag Tong Blade"));
    phrase.auxByKey.insert(QStringLiteral("CREA:d_a:FNAM:0"),
                           QStringLiteral("Dagoth Andas"));
    translation_coverage::dropBareNames(phrase, {});
    check("a multi-word display name is never dropped",
          phrase.byKey.size() == 1 && phrase.auxByKey.size() == 1);

    // [ordinary] in the user's rules file is the way out when this is too
    // eager: the word becomes ordinary English, so the name stays countable.
    plugin_strings::StringSet override;
    override.valid = true;
    override.tes3  = true;
    override.auxByKey.insert(QStringLiteral("CREA:VV_atronach_flame_Uni:FNAM:0"),
                             QStringLiteral("Veythrazel"));
    translation_coverage::dropBareNames(
        override, {QStringLiteral("veythrazel")});
    check("[ordinary] forces a name back into the count",
          override.auxByKey.size() == 1);

    // And the whole point: with the name gone the plugin carries nothing, which
    // is what the worker checks before it judges anything at all.
    plugin_strings::StringSet only;
    only.valid = true;
    only.tes3  = true;
    only.auxByKey.insert(QStringLiteral("CREA:VV_atronach_flame_Uni:FNAM:0"),
                         QStringLiteral("Veythrazel"));
    translation_coverage::dropBareNames(only, {});
    check("so the plugin drops out of the scan entirely",
          only.empty() && !only.localized);
}

// -- Which of the pair is the translation ----------------------------------
//
// Padre Mateo - A Quest Mod and Padre Mateo - A Quest Mod Spanish Traduccion
// pair on shared keys, and nothing in that fact says which is which: the
// whole reason they pair is that they carry the SAME keys. The language of
// the text is what tells them apart.
void testThePairNamesItsTranslation()
{
    std::cout << "\n[a pairing says which side is the translation]\n";
    // Written the way a translator actually writes item names, because that
    // is what the language test reads: function words and accents. A set of
    // bare one-word nouns carries neither and stays undecided - silence over
    // a guess, which is this heuristic's whole contract.
    const QStringList en{
        QStringLiteral("Rusty can of beans"),
        QStringLiteral("Bottle of dirty water"),
        QStringLiteral("Box of tools"),
        QStringLiteral("Lost ammunition"),
        QStringLiteral("Roll of duct tape"),
        QStringLiteral("Handful of screws"),
        QStringLiteral("Piece of scrap metal"),
        QStringLiteral("Bag of cement"),
        QStringLiteral("Broken alarm clock"),
        QStringLiteral("Tin of coffee"),
        QStringLiteral("Jar of adhesive"),
        QStringLiteral("Set of wrenches")};
    const QStringList es{
        QString::fromUtf8("Lata oxidada de judías"),
        QString::fromUtf8("Botella de agua sucia"),
        QString::fromUtf8("Caja de herramientas"),
        QString::fromUtf8("Munición perdida"),
        QString::fromUtf8("Rollo de cinta adhesiva"),
        QString::fromUtf8("Puñado de tornillos"),
        QString::fromUtf8("Trozo de chatarra"),
        QString::fromUtf8("Saco de cemento"),
        QString::fromUtf8("Despertador roto"),
        QString::fromUtf8("Bote de café"),
        QString::fromUtf8("Tarro de pegamento"),
        QString::fromUtf8("Juego de llaves inglesas")};
    QHash<QString, QString> english, spanish;
    for (int i = 0; i < en.size(); ++i) {
        const QString k = QStringLiteral("MISC:junk%1:FULL:0").arg(i);
        english.insert(k, en[i]);
        spanish.insert(k, es[i]);
    }
    const QStringList names{QStringLiteral("Padre Mateo - A Quest Mod"),
                            QStringLiteral("Padre Mateo Spanish Traduccion")};
    plugin_strings::StringSet enSet, esSet;
    enSet.valid = esSet.valid = true;    // TES4-family: no tes3 flag
    enSet.byKey = english;
    esSet.byKey = spanish;
    const QList<Entry> entries{{0, "padre.esp", enSet}, {1, "padre.esp", esSet}};
    const auto all = translation_coverage::judge(entries, {}, names, "spanish");

    const auto src = verdictFor(all, 0), tr = verdictFor(all, 1);
    check("the two pair at all",
          src.partnerModIdx == 1 && tr.partnerModIdx == 0);
    check("the Spanish side reads as the target language", tr.readsAsTarget);
    check("and the English side does not", !src.readsAsTarget);

    // The guard that matters: two mods in the SAME language pair happily -
    // a compatibility patch and the mod it patches share keys too - and
    // neither is a translation of the other. No direction, no claim.
    QHash<QString, QString> other = english;
    other["MISC:junk0:FULL:0"] = QStringLiteral("Rusty tin of beans");
    plugin_strings::StringSet en2;
    en2.valid = true;
    en2.byKey = other;
    const QList<Entry> bothEnglish{{0, "a.esp", enSet}, {1, "a.esp", en2}};
    const auto pair2 = translation_coverage::judge(
        bothEnglish, {}, {QStringLiteral("Some Mod"), QStringLiteral("Some Patch")},
        "spanish");
    check("two English mods name no translation direction",
          !verdictFor(pair2, 0).readsAsTarget
          && !verdictFor(pair2, 1).readsAsTarget);

    // Nothing paired, nothing to ask.
    const QList<Entry> lonely{{0, "solo.esp", enSet}};
    check("an unpaired mod reports no partner index",
          verdictFor(translation_coverage::judge(
                         lonely, {}, {QStringLiteral("Solo")}, "spanish"), 0)
              .partnerModIdx == -1);

    // The name half of the direction test used to read the English word
    // "Spanish" and nothing else, so a mod labelled the way its own
    // translator labelled it went undirected. Both of these are real names
    // off the list that reported it.
    for (const QString &named : {QStringLiteral("Padre Mateo - traduccion espanol"),
                                 QStringLiteral("Padre Mateo (ES)")}) {
        const QStringList endonym{QStringLiteral("Padre Mateo - A Quest Mod"), named};
        const auto side = verdictFor(
            translation_coverage::judge(entries, {}, endonym, "spanish"), 1);
        check(qPrintable(QStringLiteral("'%1' reads as the translation").arg(named)),
              side.readsAsTarget);
    }
}

// -- The protections that must survive it ----------------------------------

void testTheNearVerbatimRejectorStillGuards()
{
    std::cout << "\n[a near-verbatim copy is still not a translation]\n";
    // A compatibility patch: the same English plugin with one line edited.
    QHash<QString, QString> a, b;
    for (int i = 0; i < 20; ++i) {
        const QString k = QStringLiteral("BOOK:b%1:FNAM:0").arg(i);
        a.insert(k, QStringLiteral("An English title %1").arg(i));
        b.insert(k, QStringLiteral("An English title %1").arg(i));
    }
    b["BOOK:b0:FNAM:0"] = QStringLiteral("An edited English title");

    const QStringList names{QStringLiteral("Some Mod"),
                            QStringLiteral("Some Mod Patch")};
    const QList<Entry> entries{{0, "a.esp", tes3Set(a)}, {1, "a.esp", tes3Set(b)}};
    const auto v = verdictFor(
        translation_coverage::judge(entries, {}, names, "spanish"), 0);
    check("19 of 20 identical is a copy, not a translation",
          v.state == State::NoTranslation);

    // Small pairs are judged by the same rule, with no floor under it. There
    // WAS a `common >= 10` floor, and dropping base-game text is what made it
    // both unnecessary and wrong: on the live list Nordic Dagon Fel and
    // Ashfront share 8 identical English strings, OAAB_Data and OAABandoned
    // Shack share 2, and the floor let each pair call the other a translation.
    // Filtered, a few shared keys are a few deliberate ones.
    QHash<QString, QString> small, smallCopy, smallTr;
    for (int i = 0; i < 4; ++i) {
        const QString k = QStringLiteral("BOOK:s%1:FNAM:0").arg(i);
        small.insert(k, QStringLiteral("Title %1").arg(i));
        smallCopy.insert(k, QStringLiteral("Title %1").arg(i));
        smallTr.insert(k, QStringLiteral("Titulo %1").arg(i));
    }
    const QList<Entry> fewCopied{{0, "s.esp", tes3Set(small)},
                                 {1, "s.esp", tes3Set(smallCopy)}};
    check("four shared keys, all identical, is still a copy",
          verdictFor(translation_coverage::judge(fewCopied, {}, names, "spanish"), 0)
              .state == State::NoTranslation);

    // And the reason the floor could go: losing it costs a genuinely small
    // translation nothing. This is Daedric Maul's measured shape - a handful of
    // shared keys, none of them left in English.
    const QList<Entry> fewTranslated{{0, "s.esp", tes3Set(small)},
                                     {1, "s.esp", tes3Set(smallTr)}};
    {
        const auto t = verdictFor(
            translation_coverage::judge(fewTranslated, {}, names, "spanish"), 0);
        check("four shared keys, none identical, is a translation",
              t.state == State::Ok);
        check("and it still names its partner", t.partnerMod == names[1],
              t.partnerMod);
    }
}

void testThePairingGate()
{
    std::cout << "\n[a partner has to share most of the smaller set]\n";
    QHash<QString, QString> a;
    for (int i = 0; i < 10; ++i)
        a.insert(QStringLiteral("BOOK:b%1:FNAM:0").arg(i),
                 QStringLiteral("Title %1").arg(i));

    // The gate is against the SMALLER of the two key counts, not the source's -
    // so a small partner that covers all of itself still pairs, and only a
    // candidate that leaves most of the smaller set untouched is rejected.
    // Both of these carry 10 keys; the first shares 4 of them, the second 6.
    QHash<QString, QString> few, many;
    for (int i = 0; i < 10; ++i) {
        few.insert(i < 4 ? QStringLiteral("BOOK:b%1:FNAM:0").arg(i)
                         : QStringLiteral("BOOK:other%1:FNAM:0").arg(i),
                   QStringLiteral("Titulo %1").arg(i));
        many.insert(i < 6 ? QStringLiteral("BOOK:b%1:FNAM:0").arg(i)
                          : QStringLiteral("BOOK:other%1:FNAM:0").arg(i),
                    QStringLiteral("Titulo %1").arg(i));
    }

    const QStringList names{QStringLiteral("Mod"), QStringLiteral("Partner")};
    check("sharing 4 of 10 does not pair",
          verdictFor(translation_coverage::judge(
                         {{0, "a.esp", tes3Set(a)}, {1, "b.esp", tes3Set(few)}},
                         {}, names, "spanish"), 0).state == State::NoTranslation);
    check("sharing 6 of 10 does",
          verdictFor(translation_coverage::judge(
                         {{0, "a.esp", tes3Set(a)}, {1, "b.esp", tes3Set(many)}},
                         {}, names, "spanish"), 0).state == State::Ok);

    // And the reading the first fixture accidentally pinned, which is worth
    // keeping: a partner smaller than the source that covers all of ITSELF
    // pairs, because the ratio is against the smaller set.
    QHash<QString, QString> small;
    for (int i = 0; i < 4; ++i)
        small.insert(QStringLiteral("BOOK:b%1:FNAM:0").arg(i),
                     QStringLiteral("Titulo %1").arg(i));
    check("a small partner covering all of itself pairs",
          verdictFor(translation_coverage::judge(
                         {{0, "a.esp", tes3Set(a)}, {1, "b.esp", tes3Set(small)}},
                         {}, names, "spanish"), 0).state == State::Ok);
}

void testAModDoesNotTranslateItself()
{
    std::cout << "\n[a mod's own second plugin is not its translator]\n";
    QHash<QString, QString> t;
    for (int i = 0; i < 10; ++i)
        t.insert(QStringLiteral("BOOK:b%1:FNAM:0").arg(i),
                 QStringLiteral("Titulo %1").arg(i));

    // Same modIdx on both entries: one mod shipping two plugins.
    const QList<Entry> entries{{0, "a.esp", tes3Set(t)}, {0, "b.esp", tes3Set(t)}};
    check("same-mod plugins never pair",
          verdictFor(translation_coverage::judge(
                         entries, {}, {QStringLiteral("Mod")}, "spanish"), 0)
              .state == State::NoTranslation);
}

void testTheLocalizedStringsRule()
{
    std::cout << "\n[a localized plugin is judged on its Strings files]\n";
    plugin_strings::StringSet loc;
    loc.valid = true;
    loc.localized = true;
    const QList<Entry> entries{{0, "sanguine.esp", loc}};
    const QStringList names{QStringLiteral("Sanguine Symphony")};

    // Its Strings are inside a BSA this walk cannot read, so NOTHING was seen -
    // not even the English set that is certainly in there. Absence is not
    // evidence when you could not look.
    check("no Strings seen at all means no opinion",
          verdictFor(translation_coverage::judge(entries, {}, names, "spanish"), 0)
              .state == State::Ok);

    // English seen, Spanish absent: now the absence means something.
    check("English seen but not Spanish is untranslated",
          verdictFor(translation_coverage::judge(
                         entries, {QStringLiteral("sanguine_english")},
                         names, "spanish"), 0).state == State::NoTranslation);
    check("Spanish seen is translated",
          verdictFor(translation_coverage::judge(
                         entries, {QStringLiteral("sanguine_english"),
                                   QStringLiteral("sanguine_spanish")},
                         names, "spanish"), 0).state == State::Ok);
    // No target language: nothing to be missing.
    check("with no target language there is no verdict",
          verdictFor(translation_coverage::judge(
                         entries, {QStringLiteral("sanguine_english")},
                         names, QString()), 0).state == State::Ok);

    // Bethesda writes those filenames two ways, and only one of them is a
    // word. Measured inside this machine's own Fallout 4 install:
    // STRINGS/Fallout4_en.STRINGS, STRINGS/Fallout4_es.STRINGS. Asking for
    // "<base>_spanish" there finds nothing and calls a fully translated
    // plugin untranslated.
    const QList<Entry> fo4{{0, "scrapheap.esp", loc}};
    const QStringList fo4Names{QStringLiteral("Scrap Heap")};
    check("the ISO spelling counts as translated too",
          verdictFor(translation_coverage::judge(
                         fo4, {QStringLiteral("scrapheap_en"),
                               QStringLiteral("scrapheap_es")},
                         fo4Names, "spanish"), 0).state == State::Ok);
    // The widening must not make everything pass: English-only is still
    // untranslated under either convention.
    check("but English-only stays untranslated",
          verdictFor(translation_coverage::judge(
                         fo4, {QStringLiteral("scrapheap_en")},
                         fo4Names, "spanish"), 0).state == State::NoTranslation);
    // A language the table has no code for falls back to the word alone,
    // rather than matching on an empty suffix - which would make "scrapheap_"
    // match and every plugin read as translated.
    check("a language with no ISO code does not match on an empty suffix",
          verdictFor(translation_coverage::judge(
                         fo4, {QStringLiteral("scrapheap_en")},
                         fo4Names, QStringLiteral("klingon")), 0).state
              == State::NoTranslation);
}

void testAModThatIsItselfTheTranslation()
{
    std::cout << "\n[a mod already in the target language needs no partner]\n";
    // Better Crowd Citizens Spanish ships only the Spanish version, so nothing
    // pairs with it - and it was flagged red while offering to translate
    // "Ciudadana" into Spanish.
    QHash<QString, QString> spanish;
    const char *words[] = {"Ciudadana", "Guardia de la ciudad", "Mercader",
                           "Ciudadano", "Herrero", "Cazador"};
    for (int i = 0; i < 6; ++i)
        spanish.insert(QStringLiteral("NPC_:n%1:FNAM:0").arg(i),
                       QString::fromUtf8(words[i]));
    plugin_strings::StringSet s = tes3Set({});
    s.auxByKey = spanish;                       // names only: secondary tier

    const auto v = verdictFor(
        translation_coverage::judge(
            {{0, "bcc.esp", s}}, {},
            {QStringLiteral("Better Crowd Citizens Spanish")}, "spanish"), 0);
    check("it reads as already translated, not as untranslated",
          v.state == State::Ok);
}

void testTes3AndSecondaryNeverGoPartial()
{
    std::cout << "\n[amber is a TES4 core-text verdict only]\n";
    // A pairing well over kPartialRatio/kPartialCount: 30 shared, 25 identical.
    QHash<QString, QString> a, b;
    for (int i = 0; i < 30; ++i) {
        const QString k = QStringLiteral("BOOK:b%1:FNAM:0").arg(i);
        a.insert(k, QStringLiteral("Title %1").arg(i));
        b.insert(k, i < 25 ? QStringLiteral("Title %1").arg(i)
                           : QStringLiteral("Titulo %1").arg(i));
    }
    const QStringList names{QStringLiteral("Mod"), QStringLiteral("Partner")};

    // TES3: red or Ok only - the thresholds were calibrated on a TES4 pair and
    // the live Morrowind list holds none to measure a TES3 floor against.
    // (This shape is caught by the near-verbatim rejector first: 25/30 is 83%,
    // under 90%, so it pairs - and then must NOT come back amber.)
    const auto t3 = verdictFor(translation_coverage::judge(
        {{0, "a.esp", tes3Set(a)}, {1, "b.esp", tes3Set(b)}}, {}, names,
        "spanish"), 0);
    check("a TES3 pairing never reports Partial", t3.state != State::Partial);

    // The same numbers on a TES4 plugin do earn amber.
    plugin_strings::StringSet a4 = tes3Set(a), b4 = tes3Set(b);
    a4.tes3 = b4.tes3 = false;
    const auto t4 = verdictFor(translation_coverage::judge(
        {{0, "a.esp", a4}, {1, "b.esp", b4}}, {}, names, "spanish"), 0);
    check("the same shape on TES4 does", t4.state == State::Partial);
    check("and it reports what it counted",
          t4.common == 30 && t4.identical == 25,
          QStringLiteral("%1/%2").arg(t4.identical).arg(t4.common));
}

} // namespace

// The directed pairing, out of TranslationScanWorker::run: which mod is the
// translation and which the source.
static void testDirectedPairs()
{
    std::cout << "\n[directedPairs: translation -> source]\n";
    using translation_coverage::Verdict;
    auto v = [](int mod, int partner, bool target) {
        Verdict x;
        x.modIdx = mod;
        x.partnerModIdx = partner;
        x.readsAsTarget = target;
        return x;
    };
    using translation_coverage::directedPairs;

    // 0 is the Spanish translation of 1, which is English.
    QHash<int, int> p = directedPairs({v(0, 1, true), v(1, 0, false)}, 2);
    check("the translation points at its source, not back",
          p.size() == 1 && p.value(0, -1) == 1);

    check("two English mods that share keys name no direction",
          directedPairs({v(0, 1, false), v(1, 0, false)}, 2).isEmpty());
    check("nor do two already in the target language",
          directedPairs({v(0, 1, true), v(1, 0, true)}, 2).isEmpty());
    check("an index outside the list is ignored",
          directedPairs({v(0, 7, true), v(-1, 0, true)}, 2).isEmpty());

    // A mod votes once per plugin: one Spanish plugin speaks for it, and its
    // other plugin's pairing is the one it records (the last verdict wins).
    p = directedPairs({v(0, 1, true), v(0, 2, false), v(1, 0, false), v(2, 0, false)}, 3);
    check("any plugin in the target language speaks for its mod",
          p.size() == 1 && p.value(0, -1) == 2);
}

// The per-mod merge, out of TranslationScanWorker::run: one verdict per
// plugin in, one per mod out.
static void testMergeByMod()
{
    std::cout << "\n[mergeByMod: a mod takes the worst of its plugins, unless part of it is done]\n";
    using translation_coverage::Verdict;
    using translation_coverage::mergeByMod;
    auto v = [](int mod, const char *plugin, State st, const char *partner = "",
                int translatable = 10, int common = 0, int identical = 0) {
        Verdict x;
        x.modIdx       = mod;
        x.pluginName   = QLatin1String(plugin);
        x.state        = st;
        x.partnerMod   = QLatin1String(partner);
        x.translatable = translatable;
        x.common       = common;
        x.identical    = identical;
        return x;
    };
    const QStringList paths{"/mods/Saturalia", "/mods/Plain"};

    // The Gift of Saturalia: the Spanish replaces the main plugin, the
    // Creation Club patch is left in English. Red said "nothing translates
    // this mod" about a mod that is 97% translated.
    auto out = mergeByMod({v(0, "thegiftofsaturalia.esp", State::Ok, "Saturalia - Spanish", 585, 585, 30),
                           v(0, "thegiftofsaturalia_cc_patch.esp", State::NoTranslation, "", 16),
                           v(0, "thegiftofsaturalia_rs_patch.esp", State::Ok, "", 1)},
                          paths);
    check("one entry, for the one mod", out.size() == 1);
    const TranslationCoverage cov = out.value("/mods/Saturalia");
    check("some of it translated and some not is amber, not red",
          cov.state == State::Partial);
    check("and the plugin nobody translated is counted", cov.unpaired == 1);
    check("named, so the caption can say which", cov.pluginNames == QStringList{"thegiftofsaturalia_cc_patch.esp"},
          cov.pluginNames.join(','));
    check("the partner is the mod that did translate it",
          cov.partnerName == QLatin1String("Saturalia - Spanish"), cov.partnerName);
    check("every plugin's strings are counted, covered or not",
          cov.translatable == 602, QString::number(cov.translatable));

    // A mod nothing pairs with is still red: that is the whole point of red.
    out = mergeByMod({v(0, "a.esp", State::NoTranslation, "", 20),
                      v(0, "b.esp", State::NoTranslation, "", 5)}, paths);
    check("a mod that paired nothing stays red",
          out.value("/mods/Saturalia").state == State::NoTranslation);
    check("with both plugins counted", out.value("/mods/Saturalia").unpaired == 2);

    // Partial in the other sense - a partner that left lines unchanged -
    // reports no unpaired plugin, so the caption counts lines instead.
    out = mergeByMod({v(0, "a.esp", State::Partial, "Half-Spanish", 20, 20, 18)}, paths);
    check("a lazy translation is amber with nothing unpaired",
          out.value("/mods/Saturalia").state == State::Partial
              && out.value("/mods/Saturalia").unpaired == 0);

    // Nothing to complain about is nothing to say.
    out = mergeByMod({v(0, "a.esp", State::Ok, "Spanish", 20, 20, 0),
                      v(1, "b.esp", State::NoTranslation, "", 3)}, paths);
    check("a fully covered mod is left out of the map", !out.contains("/mods/Saturalia"));
    check("and the one beside it is not", out.value("/mods/Plain").state == State::NoTranslation);

    check("a mod index outside the list is ignored",
          mergeByMod({v(9, "a.esp", State::NoTranslation)}, paths).isEmpty());
}

// vanilla_text::cached hands out a reference that callers keep using after
// its lock is released. Each table now lives in its own allocation, so
// caching more folders never moves one already handed out (a QHash moves its
// values when it grows - past ~48 entries here).
static void testCachedTablesStayPut()
{
    std::cout << "\n[cached vanilla tables do not move]\n";
    const QString firstFolder = QStringLiteral("/nonexistent/first");
    const vanilla_text::Table *first = &vanilla_text::cached(firstFolder);
    for (int i = 0; i < 200; ++i) {
        const QString folder = QStringLiteral("/nonexistent/%1").arg(i);
        (void)vanilla_text::cached(folder);
    }
    check("a table handed out earlier is still the same object",
          &vanilla_text::cached(firstFolder) == first);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    testTheDaedricMaulShape();
    testCachedTablesStayPut();
    testAModWhoseOnlyStringIsAName();
    testThePairNamesItsTranslation();
    testTheNearVerbatimRejectorStillGuards();
    testThePairingGate();
    testAModDoesNotTranslateItself();
    testTheLocalizedStringsRule();
    testAModThatIsItselfTheTranslation();
    testTes3AndSecondaryNeverGoPartial();
    testDirectedPairs();
    testMergeByMod();

    std::cout << "\n";
    if (s_failed == 0)
        std::cout << "\033[32m" << s_passed << " / " << s_passed
                  << " tests passed\033[0m\n";
    else
        std::cout << s_passed << " passed, \033[31m" << s_failed
                  << " failed\033[0m\n";
    return s_failed == 0 ? 0 : 1;
}
