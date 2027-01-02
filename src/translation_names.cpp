#include "translation_names.h"

#include "mod_naming.h"
#include "target_language.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <utility>

namespace translation_names {
namespace {

// Every language-naming word in the table, folded, pointing at its language.
// Built once: the alternative is rebuilding 21 QStringLists per row.
const QHash<QString, QString> &markerWords()
{
    static const QHash<QString, QString> kWords = [] {
        QHash<QString, QString> m;
        for (const QString &token : target_language::tokens()) {
            for (const QString &w : target_language::nameWords(token))
                m.insert(w, token);
            // A "translation" word is a claim too, but it names no language -
            // English's are the ones that matter here, since "- Spanish
            // Translation" needs both halves peeled. Language words win where
            // the two collide, so insert these only where nothing sits yet.
            for (const QString &w : target_language::translationWords(token))
                if (!m.contains(w)) m.insert(w, QString());
        }
        return m;
    }();
    return kWords;
}

bool isSeparator(QChar c)
{
    return c.isSpace() || c == QLatin1Char('-') || c == QLatin1Char('_')
        || c == QLatin1Char(',') || c == QLatin1Char(':') || c == QLatin1Char(';')
        || c == QLatin1Char('|') || c == QLatin1Char('.') || c == QLatin1Char('/')
        || c == QChar(0x2013) || c == QChar(0x2014);   // en and em dash
}

// Words that may sit between the mod's name and its language claim. Peeled
// only once a claim has been found, so none of them can start one: "Version"
// alone says nothing. "al" is the "Traduccion al Espanol" shape the
// language_guess header already names; "ver" is what rescues "Civil War
// Aftermath Ver. Spanish".
bool isNoiseTail(const QString &foldedToken)
{
    static const QSet<QString> kNoise = {
        QStringLiteral("al"),  QStringLiteral("a"),   QStringLiteral("en"),
        QStringLiteral("to"),  QStringLiteral("into"), QStringLiteral("ver"),
        QStringLiteral("version"), QStringLiteral("v"),
    };
    return kNoise.contains(foldedToken);
}

// True when `text` is a language claim; `language` then receives the token it
// named, or stays empty for a claim that names none (a bare "Translation").
// `allowIso` is false for a bare space-separated trailing token: a code only
// counts inside brackets or after an explicit dash/pipe delimiter, because
// "DE" is Definitive Edition far more often than it is German.
bool claimsLanguage(const QString &text, const QString &targetLanguage,
                    bool allowIso, QString *language)
{
    language->clear();
    const QString folded = target_language::foldForMatch(text).trimmed();
    if (folded.isEmpty()) return false;

    const auto it = markerWords().constFind(folded);
    if (it != markerWords().constEnd()) { *language = *it; return true; }

    if (allowIso && !targetLanguage.isEmpty()) {
        const QString iso = target_language::isoCode(targetLanguage);
        if (!iso.isEmpty() && folded == iso) { *language = targetLanguage; return true; }
    }
    return false;
}

// A bracketed group at the very end: returns its inner text and sets `start`
// to the index of the opening bracket. Empty when the name does not end in
// one.
// The edition a Skyrim mod was built for is not part of its name: "Darkend
// SE" and "Darkend" are one mod, and the translation of it is routinely named
// after only one of the two. matchKey therefore drops these.
const QSet<QString> &editionTags()
{
    static const QSet<QString> kEdition = {
        QStringLiteral("se"), QStringLiteral("sse"), QStringLiteral("ae"),
        QStringLiteral("le"), QStringLiteral("vr"),
    };
    return kEdition;
}

// The tags matchKey dropped, folded and sorted, as one comparable string.
// Not part of the name, but a tie-break: where "Falskaar" and "Falskaar SE"
// are both installed and both answer to the same key, "Falskaar SE - Spanish"
// means the second one.
QString editionTail(const QString &name)
{
    static const QRegularExpression kNotWord(QStringLiteral("[^\\p{L}\\p{N}]+"));
    QStringList tags;
    for (const QString &w :
         target_language::foldForMatch(name).split(kNotWord, Qt::SkipEmptyParts))
        if (editionTags().contains(w) && !tags.contains(w)) tags << w;
    tags.sort();
    return tags.join(QLatin1Char(' '));
}

QString trailingBracket(const QString &s, int *start)
{
    if (s.isEmpty()) return {};
    const QChar last  = s.back();
    QChar open;
    if (last == QLatin1Char(')'))      open = QLatin1Char('(');
    else if (last == QLatin1Char(']')) open = QLatin1Char('[');
    else return {};

    const int at = s.lastIndexOf(open);
    if (at < 0) return {};
    *start = at;
    return s.mid(at + 1, s.size() - at - 2);
}

} // namespace

static QList<Pair> pairsOnce(const QList<Row> &rows,
                             const QString &targetLanguage, bool keepNumbers);

QString matchKey(const QString &modName, bool keepNumbers)
{
    // A badge the translator put in FRONT of the name. Spanish releases are
    // routinely published as "(Actualizado 5.0.4) Realistic Lighting Overhaul
    // - Spanish (Con Parches)" and "(Actualizado 4.4.0) Unofficial SSE Patch
    // - Spanish (Voces y Textos)". The language claim at the end is read
    // correctly; what stopped the pair was this prefix surviving into the
    // key, so "actualizado realistic lighting overhaul" never met "realistic
    // lighting overhaul" (2026-12-20).
    //
    // Narrow on purpose. Only a leading parenthesis holding a bare version
    // ("(4.4.0)", "(v2)") or saying in so many words that it is an update.
    // "(4K)" and "(SE)" are part of the name and stay: dropping "(4K)" would
    // let a 4K translation pair with a 2K source.
    QString s = modName;
    {
        static const QRegularExpression kLead(QStringLiteral("^\\s*\\(([^)]{1,40})\\)\\s*"));
        static const QRegularExpression kBareVersion(QStringLiteral("^[v\\d.\\s]+$"),
                                                     QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression kUpdateWord(
            QStringLiteral("\\b(actualizad[oa]s?|actualizacion|updated?|"
                           "nuev[oa]|new|fixed|arreglad[oa])\\b"),
            QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch m = kLead.match(s);
        if (m.hasMatch()) {
            const QString inside = m.captured(1).trimmed();
            const bool badge = kBareVersion.match(inside).hasMatch()
                            || kUpdateWord.match(inside).hasMatch();
            // Never reduce a name to nothing.
            if (badge && m.capturedEnd() < s.size()) s = s.mid(m.capturedEnd());
        }
    }

    // A Nexus download keeps its id and version in the folder name, and the
    // same mod's translation rarely kept the same one.
    //
    // Falls back to the BADGE-STRIPPED name, not to modName: that fallback
    // used to restore the original, which quietly undid the work above
    // whenever stripTrailingVersionChain came back empty.
    {
        const QString withoutBadge = s;
        s = mod_naming::stripTrailingVersionChain(withoutBadge);
        if (s.isEmpty()) s = withoutBadge;
    }

    // An apostrophe is dropped rather than turned into a space, so "JK's
    // Whiterun Outskirts" and "JKs Whiterun Outskirts" are one key. Every
    // other punctuation mark separates, which is what makes "Land of
    // Vominheim - SE -" and "Land of Vominheim SE" meet.
    //
    // Split before folding so pure-letter CamelCase names ("TradeRoutes" vs
    // "Trade Routes - Regional Economy SE", "QuickLoot" vs "Quick Loot") can
    // split into words without breaking hash-tail stripping (which checks
    // mixed-digit tokens like "Yj6wQRvIp" before splitting).
    static const QRegularExpression kApostrophe(QStringLiteral("['’ʼ]"));
    s.remove(kApostrophe);

    static const QRegularExpression kNotWord(QStringLiteral("[^\\p{L}\\p{N}]+"));
    const QStringList rawOrig = s.split(kNotWord, Qt::SkipEmptyParts);

    // Bare version-ish tokens: "3.3" became "3" and "3" above, "v2", "1760726463"
    // and the hash tail a browser download leaves behind. None of them say
    // which mod this is, and only one side of a pair usually carries them.
    static const QRegularExpression kVersion(QStringLiteral("^v?\\d+[a-z]?$"));
    static const QRegularExpression kCamelSplit(QStringLiteral("(\\p{Ll})(\\p{Lu})"));

    QStringList out;
    out.reserve(rawOrig.size());
    for (const QString &orig : rawOrig) {
        // A download's hash tail: long, and mixed letters and digits. A real
        // word that length is all letters, so the digits are what tell them
        // apart ("Yj6wQRvIp" goes, "Predators" stays).
        int digits = 0;
        for (const QChar c : orig) if (c.isDigit()) ++digits;
        if (orig.size() >= 9 && digits >= 2) continue;

        QStringList pieces;
        if (digits == 0) {
            QString split = orig;
            split.replace(kCamelSplit, QStringLiteral("\\1 \\2"));
            pieces = target_language::foldForMatch(split).split(QLatin1Char(' '),
                                                                Qt::SkipEmptyParts);
        } else {
            pieces = {target_language::foldForMatch(orig)};
        }

        for (const QString &w : std::as_const(pieces)) {
            if (editionTags().contains(w)) continue;
            // A bare number can be a sequel - "Pandorable's NPCs - males 2" is
            // not "males" - so whether it survives is the caller's question, not
            // this one's. A "v2" is a version either way.
            if (kVersion.match(w).hasMatch()
                && (!keepNumbers || w.startsWith(QLatin1Char('v'))))
                continue;
            out << w;
        }
    }
    return out.join(QLatin1Char(' '));
}

QString stripLanguageTail(const QString &modName, const QString &targetLanguage,
                          QString *language)
{
    if (language) language->clear();

    QString s         = modName.trimmed();
    bool    found     = false;     // has a language claim turned up yet
    QString lang;                  // the one it named, if it named one
    bool    tentative = false;     // one unexplained bracket may be skipped

    // Bounded: a name with eight trailing groups is not one this should keep
    // chewing on.
    for (int guard = 0; guard < 8; ++guard) {
        while (!s.isEmpty() && isSeparator(s.back())) s.chop(1);
        if (s.isEmpty()) break;

        // A version sitting AFTER the claim: "Beyond Skyrim Bruma SPANISH
        // 2.0.1", the same with the Nexus tail "1.2-14508-1-2-1590504692",
        // "Siege at Icemoth (ES) 1.2". It is the whole reason the name does
        // not end in a language word, so it goes first, as one run. Only
        // BEFORE a claim is found: a number the claim sits behind - the "2"
        // of "males 2 - Spanish" - is the sequel it looks like, and stays.
        if (!found) {
            static const QRegularExpression kTrailingVersions(
                QStringLiteral("(?:[\\s\\-_.,]+v?\\d+[a-z]?)+$"),
                QRegularExpression::CaseInsensitiveOption);
            const auto m = kTrailingVersions.match(s);
            if (m.hasMatch() && m.capturedStart() > 0) {
                s.truncate(m.capturedStart());
                continue;
            }
        }

        int           openAt = -1;
        const QString inner  = trailingBracket(s, &openAt);
        if (openAt >= 0) {
            QString named;
            if (claimsLanguage(inner, targetLanguage, /*allowIso=*/true, &named)) {
                found = true;
                if (lang.isEmpty()) lang = named;
                s.truncate(openAt);
                continue;
            }
            // "(Nerevarine)", "(Voces y Textos)" - a decoration sitting on top
            // of the claim. Step over exactly one, and only because the result
            // is thrown away unless a real marker turns up behind it.
            if (!tentative) {
                tentative = true;
                s.truncate(openAt);
                continue;
            }
            break;
        }

        int cut = s.size();
        while (cut > 0 && !isSeparator(s.at(cut - 1))) --cut;
        const QString token = s.mid(cut);
        if (token.isEmpty()) break;

        // A bare space-separated ISO code ("Mafia II DE", "Patch for Purists
        // TR") is too often an edition or expansion tag, so it never counts.
        // A code set off by a dash or pipe ("Civil War Battlefields - ES",
        // "Heart of Cydonia - ES", or glued uppercase "Mod-ES") is the same
        // deliberate tag as "(ES)" - still scoped to the user's target
        // language. Lowercase hyphenated words ("Stand-in", "Check-it") are
        // excluded by requiring either a space before the dash or uppercase.
        bool allowIso = false;
        {
            int p = cut;
            while (p > 0 && s.at(p - 1).isSpace()) --p;
            if (p > 0) {
                const QChar sep = s.at(p - 1);
                const bool isDashOrPipe = (sep == QLatin1Char('-')
                                           || sep == QChar(0x2013)
                                           || sep == QChar(0x2014)
                                           || sep == QLatin1Char('|'));
                if (isDashOrPipe) {
                    const bool spacedBefore = (p >= 2 && s.at(p - 2).isSpace());
                    const bool allUpper = (token == token.toUpper() && token != token.toLower());
                    allowIso = spacedBefore || allUpper || sep == QLatin1Char('|');
                }
            }
        }

        QString named;
        if (claimsLanguage(token, targetLanguage, allowIso, &named)) {
            found = true;
            if (lang.isEmpty()) lang = named;
            s.truncate(cut);
            continue;
        }
        if (found && isNoiseTail(target_language::foldForMatch(token))) {
            s.truncate(cut);
            continue;
        }
        // An author credit, peeled BEFORE a marker is found - unlike the
        // noise above, which only runs after one. "Embershard Mine -
        // Revisited-spanish by xlwarrior" stops dead on "xlwarrior"
        // otherwise, and the marker one token further in is never reached.
        //
        // It still takes a marker behind it to make a pair, so a mod simply
        // called "Some Mod by Someone" is left alone.
        if (!found) {
            static const QRegularExpression kByAuthor(
                QStringLiteral("\\bby\\s+\\S+(?:\\s+\\S+)?\\s*$"),
                QRegularExpression::CaseInsensitiveOption);
            const auto m = kByAuthor.match(s);
            if (m.hasMatch() && m.capturedStart() > 0) {
                s.truncate(m.capturedStart());
                continue;
            }
        }
        break;
    }

    while (!s.isEmpty() && isSeparator(s.back())) s.chop(1);
    if (!found) {
        // Fallback for notes/tags appended AFTER an explicit language word
        // (e.g. "Beyond Skyrim Bruma SPANISH 2.0.1 pujar a nexus",
        // "Faultier's PBR Skyrim - SPANISH pujar a nexus",
        // "USSEP Spanish con Voces"). Only real language-name words count here
        // (not bare 2-letter ISO codes, not bare "Translation", and never at
        // the start of the name), and pairsOnce still requires an installed
        // base mod matching the stripped prefix.
        const QString full = modName.trimmed();
        auto isTokenBreak = [](QChar c) {
            return isSeparator(c) || c == QLatin1Char('(') || c == QLatin1Char(')')
                || c == QLatin1Char('[') || c == QLatin1Char(']');
        };
        int pos = full.size();
        while (pos > 0) {
            while (pos > 0 && isTokenBreak(full.at(pos - 1))) --pos;
            const int end = pos;
            while (pos > 0 && !isTokenBreak(full.at(pos - 1))) --pos;
            const int start = pos;
            if (start == 0 || end <= start) break;
            QString named;
            if (claimsLanguage(full.mid(start, end - start), targetLanguage,
                               /*allowIso=*/false, &named)
                && !named.isEmpty()) {
                return stripLanguageTail(full.left(end), targetLanguage, language);
            }
        }
        return {};
    }
    if (s.isEmpty()) return {};
    if (language) *language = lang;
    return s;
}

QString stripLanguageHead(const QString &modName, const QString &targetLanguage,
                          QString *language)
{
    if (language) language->clear();
    const QString s = modName.trimmed();
    if (s.isEmpty()) return {};

    // The first token, and where it ends.
    int end = 0;
    while (end < s.size() && !isSeparator(s.at(end))) ++end;
    if (end == 0 || end >= s.size()) return {};

    QString named;
    if (!claimsLanguage(s.left(end), targetLanguage, /*allowIso=*/false, &named))
        return {};
    // A claim that names no language ("Translation - Foo") says nothing about
    // which language, and at the front it is as likely to be the mod's own
    // subject. The tail rule can afford it; this cannot.
    if (named.isEmpty()) return {};

    // An explicit delimiter has to follow, spaces aside. "Spanish Civil War
    // Overhaul" is a mod about a war, not a translation of "Civil War
    // Overhaul".
    int at = end;
    while (at < s.size() && s.at(at).isSpace()) ++at;
    if (at >= s.size()) return {};
    const QChar sep = s.at(at);
    if (sep != QLatin1Char('-') && sep != QLatin1Char('|') && sep != QLatin1Char(':')
        && sep != QChar(0x2013) && sep != QChar(0x2014))
        return {};
    ++at;

    QString rest = s.mid(at).trimmed();
    while (!rest.isEmpty() && isSeparator(rest.front())) rest.remove(0, 1);
    if (rest.isEmpty()) return {};
    // What is left may still carry a tail claim of its own ("Spanish -
    // Foo - Translation"); let the tail rule have it, and keep its reading
    // of the base when it finds one.
    QString tailLang;
    const QString inner = stripLanguageTail(rest, targetLanguage, &tailLang);
    if (!inner.isEmpty()) rest = inner;
    if (language) *language = named;
    return rest;
}

QList<Pair> pairs(const QList<Row> &rows, const QString &targetLanguage)
{
    // Matched twice, numbers kept and then dropped, taking the numbered
    // answer wherever it found one.
    //
    // Neither pass alone is right. With numbers, "Pandorable's NPCs - males 2
    // - Spanish Translation" meets "males 2" and its sibling meets "males" -
    // where dropping the 2 collapsed both translations onto whichever row
    // came first, and the sequel's translation hung off the wrong mod.
    // Without numbers, "Traverse the Ulvenwald - Trees..." still meets a base
    // that carries a stray "3.3" the translation never had. So: the stricter
    // reading first, the looser one only for what it left over.
    QList<Pair> out = pairsOnce(rows, targetLanguage, /*keepNumbers=*/true);
    QSet<int> answered;
    for (const Pair &p : out) answered.insert(p.translation);
    for (const Pair &p : pairsOnce(rows, targetLanguage, /*keepNumbers=*/false))
        if (!answered.contains(p.translation)) out << p;

    std::sort(out.begin(), out.end(),
              [](const Pair &a, const Pair &b) { return a.translation < b.translation; });
    return out;
}

static QList<Pair> pairsOnce(const QList<Row> &rows, const QString &targetLanguage,
                             bool keepNumbers)
{
    struct Entry {
        QString key;        // matchKey of the whole name
        QString stripped;   // matchKey of the name minus its language tail
        QString edition;    // the edition tags matchKey dropped, for ties
        QString language;
        bool    claims = false;
    };

    QList<Entry> info;
    info.reserve(rows.size());
    for (const Row &r : rows) {
        Entry e;
        if (r.isMod) {
            e.key     = matchKey(r.name, keepNumbers);
            e.edition = editionTail(r.name);
            QString lang;
            QString base = stripLanguageTail(r.name, targetLanguage, &lang);
            // Authors put the claim at either end. "Spanish - Northbourne
            // NPCs of the Rift" sat next to its base on this list and was
            // never paired, because only the tail was ever read.
            if (base.isEmpty())
                base = stripLanguageHead(r.name, targetLanguage, &lang);
            if (!base.isEmpty()) {
                e.stripped = matchKey(base, keepNumbers);
                e.edition  = editionTail(base);
                e.language = lang;
                e.claims   = !e.stripped.isEmpty();
            }
        }
        info << e;
    }

    QList<Pair> out;
    for (int i = 0; i < info.size(); ++i) {
        if (!info[i].claims) continue;
        const QString &want = info[i].stripped;

        int  best = -1, bestDiff = 0;
        bool bestEdition = false;
        for (int j = 0; j < info.size(); ++j) {
            if (j == i || !rows[j].isMod || info[j].key.isEmpty()) continue;
            // A row that announces a language of its own is a sibling
            // translation, not the thing being translated: "Olenveld Spanish"
            // and "Olenveld Traduccion" both strip to "olenveld" and must not
            // pair with each other.
            if (info[j].claims) continue;

            const QString &have = info[j].key;
            int diff = 0;
            if (have == want) {
                diff = 0;
            } else {
                // Anchored at a token boundary in whichever direction, so "rs"
                // can never match inside "rsse". The shorter side carries the
                // weight, so it has to be substantial on its own.
                const QString &shortSide = have.size() < want.size() ? have : want;
                const QString &longSide  = have.size() < want.size() ? want : have;
                if (!longSide.startsWith(shortSide + QLatin1Char(' '))) continue;
                if (shortSide.size() < 6
                    || shortSide.count(QLatin1Char(' ')) < 1)
                    continue;
                diff = longSide.size() - shortSide.size();
            }
            // Closest wins; on a tie, the one carrying the same edition tags
            // the translation named; and the earlier row after that, so the
            // answer does not depend on list order beyond that.
            //
            // The tag is only ever a tie-break. "Darkend SE Spanish" still
            // reaches a base plainly called "Darkend", because that base is
            // the only candidate - but where both editions are installed as
            // separate mods, the tag is the one thing that tells them apart.
            const bool sameEdition = info[j].edition == info[i].edition;
            if (best < 0 || diff < bestDiff
                || (diff == bestDiff && sameEdition && !bestEdition)) {
                best        = j;
                bestDiff    = diff;
                bestEdition = sameEdition;
            }
        }
        if (best < 0) continue;

        Pair p;
        p.translation = i;
        p.source      = best;
        p.language    = info[i].language;
        out << p;
    }
    return out;
}

} // namespace translation_names
