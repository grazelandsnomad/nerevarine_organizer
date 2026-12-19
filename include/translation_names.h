#ifndef TRANSLATION_NAMES_H
#define TRANSLATION_NAMES_H

// Which rows in a mod list are translations of other rows, read from the
// NAMES alone.
//
// The untranslated scan (translation_coverage) answers the same question far
// better, by comparing the text inside the plugins - but it costs a read and
// a zlib inflate of every record body in every enabled mod, which is why it
// lives behind a toolbar button and does not run on its own. So a list sat
// there with "Olenveld" directly above "Olenveld Spanish" and said nothing
// about the pair until the user went looking for it.
//
// This is the cheap half. It opens no file, stats nothing, and runs on a list
// change, so the pair is marked the moment the translation is installed. The
// scan still overrides it wherever the scan has an opinion: names are a floor,
// not a verdict.
//
// -- What it will and will not match ----------------------------------
//
// Measured against the 114-mod Skyrim list this was written for, which holds
// 26 translated mods: it pairs 23 of them, every match unambiguous (exactly
// one candidate), and marks nothing else on the list. The shapes it handles
// are the ones real authors use:
//
//   Olenveld Spanish                              -> Olenveld
//   Siege at Icemoth (ES)                         -> Siege at Icemoth
//   SkyTEST ... SE - traduccion espanol           -> SkyTEST ... SE
//   Civil War Aftermath Ver. Spanish              -> Civil War Aftermath SE
//   JK's Whiterun Outskirts - Spanish Translation -> JK's Whiterun Outskirts
//   Grand Solitude Spanish  -> Grand Solitude - The Walls of High King Erling
//   Darkend SE Spanish                            -> Darkend
//   Embershard Mine - Revisited-spanish
//                           by xlwarrior          -> Embershard Mine - Revisited
//   Pandorable's NPCs - males 2 - Spanish
//                           Translation           -> Pandorable's NPCs - males 2
//   Beyond Skyrim Bruma SPANISH 2.0.1             -> Beyond Skyrim - Bruma SE
//
// The same list grown to 235 mods holds 64 of them, all read by eye.
//
// What it deliberately does NOT match is a base whose name has been rewritten
// rather than decorated. "RS Children Overhaul - Spanish" against "RSSE
// Children Overhaul 1.1.3 with hotfix 1-2650-1-1-3HF1-1583835543" needs either
// acronym tolerance or subsequence matching, and both of those start pairing
// unrelated mods on a list this size. That one is the content scan's job, and
// the content scan gets it right. A miss here costs a caption; a false pair
// would tell the user something untrue about their load order.
//
// Two independent things must hold before anything is marked: the name has to
// end in a language claim, AND another row has to answer to what is left when
// that claim is removed. Neither alone does anything.

#include <QList>
#include <QString>

namespace translation_names {

// One row as the list shows it, in list order. Separators are passed through
// as `isMod = false` rather than filtered out, so the indices a caller gets
// back line up with the rows it handed in.
struct Row {
    QString name;
    bool    isMod = true;
};

// Directed, like the scan's own map: `translation` is the row whose name
// announces a language, `source` the row it translates.
struct Pair {
    int     translation = -1;
    int     source      = -1;
    QString language;           // target_language token, empty if unnamed
};

// Every pair the names alone support, in translation-row order.
//
// `targetLanguage` is the user's own target language token and widens the
// rule by one thing: a bracketed or dash/pipe-delimited ISO code - "(ES)",
// "- ES" - counts for that language only. Empty means never read a code as a
// language, which is the right answer when nobody has been asked yet: two
// letters are an abbreviation far more often than a language.
QList<Pair> pairs(const QList<Row> &rows, const QString &targetLanguage);

// The name with its trailing language claim peeled off, or empty when it
// makes none - which is the usual answer. "Siege at Icemoth (ES)" -> "Siege
// at Icemoth". `language` receives the token the claim named, when it named
// one ("- Translation" is a claim that names no language).
QString stripLanguageTail(const QString &modName, const QString &targetLanguage,
                          QString *language = nullptr);

// The same for a name that OPENS with its language claim instead of ending in
// one: "Spanish - Northbourne NPCs of the Rift" -> "Northbourne NPCs of the
// Rift". Empty when it does not, which is the usual answer.
//
// Narrower than the tail rule on purpose, because the front of a name is
// where a mod's own subject lives. Two things have to hold:
//
//   * a real language NAME, not a bare ISO code and not a plain
//     "Translation" - "ES - Foo" and "Translation - Foo" are left alone,
//     since two letters at the front are an abbreviation far more often than
//     a language, and nothing names the language in the second;
//   * an explicit dash, pipe or colon after it, so a mod whose subject simply
//     starts with the word - "Spanish Civil War Overhaul" - is untouched.
//     A space alone is not enough.
//
// As with the tail, this on its own marks nothing: pairs() still requires
// another row to answer to what is left.
QString stripLanguageHead(const QString &modName, const QString &targetLanguage,
                          QString *language = nullptr);

// The form two names are compared in: version chains, Nexus download tails,
// punctuation and accents all removed, so "JK's Whiterun Outskirts  -" and
// "JKs Whiterun Outskirts" land on the same key.
// `keepNumbers` decides what a bare number means. Kept, "males 2" is its
// own mod and pairs with its own translation; dropped, a base carrying a
// stray version the translation lacks still meets it. pairs() needs both,
// in that order - see its note.
QString matchKey(const QString &modName, bool keepNumbers = false);

} // namespace translation_names

#endif // TRANSLATION_NAMES_H
