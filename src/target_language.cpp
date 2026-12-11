#include "target_language.h"

#include <QHash>
#include <QList>

namespace target_language {
namespace {

struct Entry {
    const char *token;    // Bethesda's Strings/ suffix, lowercased
    const char *name;     // shown in menus and dialogs
    const char *iso;      // ISO 639-1, for machine translation
    // How a mod NAME says it is in this language, already folded: the
    // endonym(s), then the word for "translation". Space separated, because a
    // table of QStringLists in a static initializer reads far worse than this.
    const char *endonyms;
    const char *translated;
};

// Display order, not alphabetical by token: the languages Bethesda actually
// ships games in come first, then the rest the app can still target.
const QList<Entry> &table()
{
    static const QList<Entry> kTable = {
        // endonyms is deliberately EMPTY for English - see nameWords().
        {"english",    "English",              "en", "",
                                                     "translation translated"},
        {"french",     "French",               "fr", "francais",
                                                     "traduction traduit"},
        {"german",     "German",               "de", "deutsch",
                                                     "ubersetzung ubersetzt"},
        {"italian",    "Italian",              "it", "italiano",
                                                     "traduzione tradotto"},
        {"spanish",    "Spanish",              "es", "espanol castellano",
                                                     "traduccion traducido"},
        {"polish",     "Polish",               "pl", "polski",
                                                     "tlumaczenie spolszczenie"},
        // "ptbr" is the tag Brazilian pages actually use; "pt" alone is left
        // to the ISO rule, which needs it bracketed or upper case.
        {"portuguese", "Portuguese",           "pt", "portugues brasileiro ptbr",
                                                     "traducao traduzido"},
        {"russian",    "Russian",              "ru", "russkiy русский",
                                                     "перевод русификатор"},
        {"czech",      "Czech",                "cs", "cestina",
                                                     "preklad"},
        {"japanese",   "Japanese",             "ja", "日本語",
                                                     "翻訳"},
        {"korean",     "Korean",               "ko", "한국어",
                                                     "번역"},
        {"chinese",    "Chinese",              "zh", "中文 简体中文",
                                                     "汉化 翻译"},
        // No Bethesda string table uses these, but a mod can still be
        // translated into them, and the app has interface translations for
        // several - so a user who reads the app in Catalan can target it too.
        {"catalan",    "Catalan",              "ca", "catala",
                                                     "traduccio"},
        {"dutch",      "Dutch",                "nl", "nederlands",
                                                     "vertaling"},
        {"greek",      "Greek",                "el", "ελληνικα",
                                                     "μεταφραση"},
        {"hungarian",  "Hungarian",            "hu", "magyar",
                                                     "forditas"},
        {"swedish",    "Swedish",              "sv", "svenska",
                                                     "oversattning"},
        // Never the bare code for this one: "TR" in a mod name is Tamriel
        // Rebuilt far more often than Turkish. The ISO rule below only lets
        // a code through for the user's own target language.
        {"turkish",    "Turkish",              "tr", "turkce",
                                                     "ceviri"},
        {"ukrainian",  "Ukrainian",            "uk", "ukrainska українська",
                                                     "переклад"},
        {"arabic",     "Arabic",               "ar", "العربية",
                                                     "ترجمة"},
        {"thai",       "Thai",                 "th", "ไทย",
                                                     "การแปล"},
    };
    return kTable;
}

QString norm(const QString &token) { return token.trimmed().toLower(); }

const Entry *find(const QString &token)
{
    const QString key = norm(token);
    if (key.isEmpty()) return nullptr;
    for (const Entry &e : table())
        if (key == QLatin1String(e.token)) return &e;
    return nullptr;
}

} // namespace

QStringList tokens()
{
    QStringList out;
    out.reserve(table().size());
    for (const Entry &e : table()) out << QString::fromLatin1(e.token);
    return out;
}

QString displayName(const QString &token)
{
    const Entry *e = find(token);
    return e ? QString::fromLatin1(e->name) : QString();
}

QString isoCode(const QString &token)
{
    const Entry *e = find(token);
    return e ? QString::fromLatin1(e->iso) : QString();
}

bool isKnown(const QString &token) { return find(token) != nullptr; }

QString foldForMatch(const QString &s)
{
    const QString d = s.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(d.size());
    for (const QChar c : d)
        if (c.category() != QChar::Mark_NonSpacing) out.append(c);
    return out.toLower();
}

// Fold every word on the way out rather than trusting the table to be written
// pre-folded. Hand-folding looks easy and is not: NFD decomposes Cyrillic "й"
// into "и" plus a combining breve, which this then strips, so a table written
// with the natural spelling would never match its own folded form. Letting the
// one function decide keeps the table readable and the two sides in step.
static QStringList foldedWords(const char *packed)
{
    QStringList out;
    const QStringList raw = QString::fromUtf8(packed)
                                .split(QLatin1Char(' '), Qt::SkipEmptyParts);
    out.reserve(raw.size());
    for (const QString &w : raw) out << foldForMatch(w);
    return out;
}

QStringList nameWords(const QString &token)
{
    const Entry *e = find(token);
    if (!e) return {};

    // English names no language: a mod called "... - English" is the original
    // saying so, not a translation of anything, and "EN" in a name is almost
    // never a language. language_guess has refused to call English a finding
    // since it was written; this keeps that true one layer down.
    QStringList out = foldedWords(e->endonyms);
    if (out.isEmpty()) return out;

    // The English exonym too: most translations on Nexus are labelled in
    // English ("Olenveld Spanish").
    out << foldForMatch(QString::fromLatin1(e->name));
    return out;
}

QStringList translationWords(const QString &token)
{
    const Entry *e = find(token);
    if (!e) return {};
    return foldedWords(e->translated);
}

QString resolve(const QString &profileOverride, const QString &fallback)
{
    const QString own = norm(profileOverride);
    if (!own.isEmpty()) return own;
    return norm(fallback);
}

QString fromLocale(const QString &localeName)
{
    // "es_ES.UTF-8" -> "es". Same shape as detectLanguage() in main.cpp, but
    // resolving against this table rather than the app's *.ini names, so it
    // can land on a language the interface is not translated into.
    const QString code = localeName.trimmed().left(2).toLower();
    if (code.isEmpty()) return {};
    for (const Entry &e : table())
        if (code == QLatin1String(e.iso)) return QString::fromLatin1(e.token);
    return {};
}

} // namespace target_language
