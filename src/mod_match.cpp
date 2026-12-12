#include "mod_match.h"
#include "mod_aliases.h"

#include <QRegularExpression>
#include <QSet>

namespace mod_match {

QStringList needlesFor(const QString &modName)
{
    static const QStringList kSeps{
        QStringLiteral(" - "), QStringLiteral(" ("), QStringLiteral("_")};
    QStringList needles;
    const QString n = modName.trimmed();
    // Three, not four: the scene's shorthand is routinely three letters (BOS,
    // MOP), and dropping those meant a mod installed under its acronym alone
    // could not be found at all. The start-anchoring below eight characters is
    // what keeps a short needle honest. Two is still too little to anchor.
    if (n.length() < 3) return needles;
    needles << n;
    if (n.contains(u'_')) {             // "OAAB_Data" -> "OAAB Data"
        QString sp = n;
        sp.replace(u'_', u' ');
        needles << sp;
    }
    int firstSep = -1;                  // earliest separator position
    for (const QString &sep : kSeps) {
        const int idx = n.indexOf(sep);
        if (idx >= 4 && (firstSep < 0 || idx < firstSep)) firstSep = idx;
    }
    if (firstSep >= 4) {
        const QString prefix = n.left(firstSep).trimmed();
        if (prefix.length() >= 4) needles << prefix;
    }
    return needles;
}

namespace {

// "Somewhat Okay Snowdrifts - Blended Windhelm Bridge Snowdrifts - Base
// Object Swapper" is a mod built FOR Base Object Swapper, named the way a
// translation is named after its language. It is not Base Object Swapper,
// and answering for it tells a user a framework is installed when it is not
// - worse than the missing warning it replaces, because they act on it.
//
// Deliberately narrow: only a FRAMEWORK name, only as the trailing
// dash-separated segment of a longer name. The general shape is ambiguous -
// "Kryptopyr - Trade and Barter" is a folder whose trailing segment IS the
// mod - and mod_aliases::frameworkForToken knows exactly the three names
// authors hang variants off.
bool isTrailingVariantMarker(const QString &needle, const QString &modName)
{
    if (mod_aliases::frameworkForToken(needle).isEmpty()) return false;

    static const QRegularExpression kSplit(QStringLiteral("\\s+-\\s+"));
    const QStringList parts = modName.split(kSplit, Qt::SkipEmptyParts);
    if (parts.size() < 2) return false;                 // not a compound name
    if (parts.last().trimmed().compare(needle, Qt::CaseInsensitive) != 0)
        return false;                                   // not the trailing bit

    // Only when a real name stands in front of it, so "- BOS" alone could
    // not silence a mod genuinely called that.
    for (int i = 0; i < parts.size() - 1; ++i)
        if (parts[i].trimmed().size() >= 4) return true;
    return false;
}

} // namespace

bool needleMatchesName(const QString &needle, const QString &modName)
{
    if (needle.isEmpty() || modName.isEmpty()) return false;
    // Checked here rather than in installedUnderAnyName because the passes
    // that matter most - the ones reading a requirement out of an option's
    // description - call this directly.
    if (isTrailingVariantMarker(needle, modName)) return false;
    const QString esc = QRegularExpression::escape(needle);
    const QString pat = needle.length() < 8
        // Leading the name, or bracketed as the name's own acronym.
        ? (QLatin1String("(?:^") + esc + QLatin1String("\\b)")
           + QLatin1String("|(?:[(\\[]\\s*") + esc + QLatin1String("\\s*[)\\]])"))
        : (QLatin1String("\\b") + esc + QLatin1String("\\b"));
    const QRegularExpression re(pat, QRegularExpression::CaseInsensitiveOption);
    return re.match(modName).hasMatch();
}


QString installedUnderAnyName(const QString &name, const QStringList &installed)
{
    for (const QString &cand : mod_aliases::expand({name}))
        for (const QString &mod : installed)
            if (needleMatchesName(cand, mod)) return mod;
    return {};
}

bool isConnector(const QString &w)
{
    static const QSet<QString> kJoin = {"and", "of", "the", "for", "a", "an", "in"};
    return kJoin.contains(w.toLower());
}

QString titleRun(const QString &phrase)
{
    const QStringList words = phrase.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QStringList run;
    for (int i = 0; i < words.size(); ++i) {
        const QString &w = words[i];
        if (w.isEmpty()) break;
        if (!w.front().isUpper()) {
            // A connector only stays if a title-cased word follows it.
            if (!isConnector(w)) break;
            if (i + 1 >= words.size() || words[i + 1].isEmpty()
                || !words[i + 1].front().isUpper()) break;
            run << w;
            continue;
        }
        run << w;
    }
    while (!run.isEmpty() && isConnector(run.last())) run.removeLast();
    return run.join(QLatin1Char(' '));
}

bool looksLikeModName(const QString &phrase)
{
    const QStringList words = phrase.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.size() >= 2) return true;
    return words.size() == 1 && words[0].size() >= 3
        && words[0] == words[0].toUpper();
}

} // namespace mod_match
