#include "translation_names.h"

#include "mod_naming.h"
#include "target_language.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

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
// `allowIso` is false for a bare trailing token: a code only ever counts
// inside brackets, because "DE" is Definitive Edition far more often than it
// is German.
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

QString matchKey(const QString &modName)
{
    // A Nexus download keeps its id and version in the folder name, and the
    // same mod's translation rarely kept the same one.
    QString s = mod_naming::stripTrailingVersionChain(modName);
    if (s.isEmpty()) s = modName;

    s = target_language::foldForMatch(s);

    // An apostrophe is dropped rather than turned into a space, so "JK's
    // Whiterun Outskirts" and "JKs Whiterun Outskirts" are one key. Every
    // other punctuation mark separates, which is what makes "Land of
    // Vominheim - SE -" and "Land of Vominheim SE" meet.
    static const QRegularExpression kApostrophe(QStringLiteral("['’ʼ]"));
    s.remove(kApostrophe);

    static const QRegularExpression kNotWord(QStringLiteral("[^\\p{L}\\p{N}]+"));
    const QStringList raw = s.split(kNotWord, Qt::SkipEmptyParts);

    // Bare version-ish tokens: "3.3" became "3" and "3" above, "v2", "1760726463"
    // and the hash tail a browser download leaves behind. None of them say
    // which mod this is, and only one side of a pair usually carries them.
    static const QRegularExpression kVersion(QStringLiteral("^v?\\d+[a-z]?$"));

    QStringList out;
    out.reserve(raw.size());
    for (const QString &w : raw) {
        if (kVersion.match(w).hasMatch()) continue;
        // A download's hash tail: long, and mixed letters and digits. A real
        // word that length is all letters, so the digits are what tell them
        // apart ("Yj6wQRvIp" goes, "Predators" stays).
        if (w.size() >= 9) {
            int digits = 0;
            for (const QChar c : w) if (c.isDigit()) ++digits;
            if (digits >= 2) continue;
        }
        out << w;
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

        QString named;
        if (claimsLanguage(token, targetLanguage, /*allowIso=*/false, &named)) {
            found = true;
            if (lang.isEmpty()) lang = named;
            s.truncate(cut);
            continue;
        }
        if (found && isNoiseTail(target_language::foldForMatch(token))) {
            s.truncate(cut);
            continue;
        }
        break;
    }

    while (!s.isEmpty() && isSeparator(s.back())) s.chop(1);
    if (!found || s.isEmpty()) return {};
    if (language) *language = lang;
    return s;
}

QList<Pair> pairs(const QList<Row> &rows, const QString &targetLanguage)
{
    struct Entry {
        QString key;        // matchKey of the whole name
        QString stripped;   // matchKey of the name minus its language tail
        QString language;
        bool    claims = false;
    };

    QList<Entry> info;
    info.reserve(rows.size());
    for (const Row &r : rows) {
        Entry e;
        if (r.isMod) {
            e.key = matchKey(r.name);
            QString lang;
            const QString base = stripLanguageTail(r.name, targetLanguage, &lang);
            if (!base.isEmpty()) {
                e.stripped = matchKey(base);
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

        int best = -1, bestDiff = 0;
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
            // Closest wins, and the earlier row on a tie, so the answer does
            // not depend on list order beyond that.
            if (best < 0 || diff < bestDiff) { best = j; bestDiff = diff; }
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
