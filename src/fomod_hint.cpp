#include "fomod_hint.h"

#include "mod_aliases.h"
#include "mod_match.h"
#include "nxmurl.h"
#include "pe_info.h"
#include "target_language.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <bit>
#include <limits>
#include <tuple>
#include <utility>

namespace fomod {

bool asksAboutAnotherMod(const QString &stepName, const QString &groupName)
{
    // ModuleConfig.xml text carries the author's line breaks and indentation, so
    // fold whitespace first: "Do you\n    use X?" is the same question.
    const QString question =
        (stepName + u' ' + groupName).simplified().toLower();

    // Phrases that can only be asking after something the user already has.
    // Deliberately short of "patch", "addon" and "compatibility": plenty of
    // options patch the mod's own files, and a wrong "not in your modlist" is
    // worse than no hint at all.
    static const QStringList kSetupPhrases = {
        QStringLiteral("do you have"),
        QStringLiteral("do you use"),
        QStringLiteral("do you run"),
        QStringLiteral("do you own"),
        QStringLiteral("are you using"),
        QStringLiteral("are using"),        // "if you are using X"
        QStringLiteral("if you have"),
        QStringLiteral("if you use"),
        QStringLiteral("if using"),
        QStringLiteral("users of"),
        QStringLiteral("already have"),
        QStringLiteral("already installed"),
        QStringLiteral("in your load order"),
        QStringLiteral("in your modlist"),
        QStringLiteral("in your mod list"),
    };
    for (const QString &phrase : kSetupPhrases)
        if (question.contains(phrase)) return true;

    // "Is X installed?" - the mod name sits in the middle, where no fixed phrase
    // can reach it, so match the end of the clause instead. Guarded against
    // "files to be installed", which describes what this installer is about to
    // do rather than what the user already runs.
    static const QRegularExpression kAlreadyInstalled(
        QStringLiteral("\\binstalled\\b\\s*(?:[?.!,]|$)"));
    static const QRegularExpression kAboutToInstall(
        QStringLiteral("\\b(?:be|been|being|get|gets|getting)\\s+installed\\b"));
    return kAlreadyInstalled.match(question).hasMatch()
        && !kAboutToInstall.match(question).hasMatch();
}

QList<NexusModRef> citedMods(const QString &text)
{
    QList<NexusModRef> out;
    if (text.isEmpty()) return out;

    // Pull out candidate URLs and hand each to the shared parser rather than
    // re-deriving the game/modId split here (nxmurl.h is the one home for it).
    // Trailing ")" and "." are stripped by the character class: descriptions
    // wrap these in parentheses and end sentences on them.
    // Delimited raw string: the pattern contains )" , which would end a plain
    // R"(...)" early and silently truncate the character class.
    static const QRegularExpression kUrl(
        QStringLiteral(R"RX((?:https?://)?(?:www\.)?nexusmods\.com/[^\s)\]<>"']+)RX"),
        QRegularExpression::CaseInsensitiveOption);

    // A URL the author merely SUGGESTS is not a dependency. Realistic
    // Lighting Overhaul's "RLO Effects" module says:
    //
    //   "Note: Smoke particle effects may cause FPS drops on lower end CPUs.
    //    If you experience FPS drops then try out this great new mod called
    //    'SSE Fixes' found here: http://www.nexusmods.com/.../mods/10547"
    //
    // Read as a requirement, that unticked a CORE MODULE of the mod being
    // installed because an unrelated performance mod was not in the list -
    // and labelled it "RLO Effects is not installed in this modlist", which
    // is nonsense twice over (2026-12-20). Three modules ticked, one silently
    // dropped, over a passing recommendation.
    //
    // Judged on the sentence the URL sits in: suggestion wording disqualifies
    // it, unless the same sentence also states a requirement, since
    // "Requires X, you can also try Y" names a real one.
    static const QRegularExpression kSuggests(
        QStringLiteral("\\b(try|tries|trying|recommend\\w*|suggest\\w*|consider"
                       "|optional\\w*|check it out|check out|if you (?:want|like|"
                       "experience|prefer|have fps)|works? (?:well|great) with"
                       "|pairs? well|i use|my personal|also grab|great (?:new )?mod)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kRequires(
        QStringLiteral("\\b(require\\w*|need\\w*|must have|mandatory|depends? on"
                       "|dependency|prerequisite)\\b"),
        QRegularExpression::CaseInsensitiveOption);

    auto it = kUrl.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        // The sentence this URL is in, back to the previous full stop.
        int from = 0;
        for (int i = m.capturedStart() - 1; i >= 0; --i) {
            const QChar c = text.at(i);
            if (c == u'.' || c == u'!' || c == u'?' || c == u'\n') { from = i + 1; break; }
        }
        const QString sentence = text.mid(from, m.capturedStart() - from);
        if (kSuggests.match(sentence).hasMatch()
            && !kRequires.match(sentence).hasMatch())
            continue;

        QString url = m.captured();
        // Sentence punctuation that survived the character class.
        while (!url.isEmpty()
               && (url.endsWith(u'.') || url.endsWith(u',') || url.endsWith(u';')))
            url.chop(1);

        // Descriptions often drop the scheme ("see www.nexusmods.com/..."),
        // and without one QUrl reads the host as the first path segment. Add
        // it here rather than loosening the shared parser, which reads stored
        // modlist URLs that always carry one.
        if (!url.contains(QLatin1String("://")))
            url.prepend(QLatin1String("https://"));

        const auto ref = parseNexusModUrl(url);
        if (!ref) continue;
        bool dup = false;
        for (const NexusModRef &seen : std::as_const(out)) {
            if (seen.modId == ref->modId
                && seen.game.compare(ref->game, Qt::CaseInsensitive) == 0) {
                dup = true;
                break;
            }
        }
        if (!dup) out.append(*ref);
    }
    return out;
}

QString missingModLabel(const QStringList &optionNames, const QString &groupName)
{
    // Longest common prefix of the option names, cut back to a word boundary
    // so "Ashfall" + "Ashfall (HD)" gives "Ashfall" rather than "Ashfall (".
    QString prefix;
    bool first = true;
    for (const QString &name : optionNames) {
        const QString trimmed = name.trimmed();
        if (trimmed.isEmpty()) continue;
        if (first) { prefix = trimmed; first = false; continue; }
        int i = 0;
        const int lim = std::min(prefix.size(), trimmed.size());
        while (i < lim && prefix[i].toLower() == trimmed[i].toLower()) ++i;
        prefix.truncate(i);
        if (prefix.isEmpty()) break;
    }
    // Strip the separator debris a truncated prefix leaves behind, then
    // require something long enough to read as a name: "HD"/"1K"-length
    // fragments are variant labels, not mods.
    while (!prefix.isEmpty()
           && (prefix.back().isSpace() || prefix.back() == u'('
               || prefix.back() == u'-' || prefix.back() == u'_'))
        prefix.chop(1);
    if (prefix.size() >= 4) return prefix;

    // The options share nothing usable, so the group is carrying the name.
    return groupName.trimmed();
}

namespace {

// A run of consecutive Title-Case words, e.g. "Static Mesh Improvement Mod".
// Stops at the first lower-case word, which is what makes "Required for the
// mod to function" yield nothing at all.
// Connector words come from mod_match, so both readers agree on them.
using mod_match::isConnector;

// A run of Title-Case words, allowing the connectors above between them.
// `stopAtConnector` returns only the part before the first connector.
//
// Both are wanted, because a connector is genuinely ambiguous: in "Complete
// Alchemy and Cooking Overhaul" the "and" is inside ONE name, while in
// "Gourmet and Eating Animations and Sounds SE" it separates TWO. Taking the
// long form alone invents a mod nobody has; taking the short form alone loses
// the real name. So the caller gets both and matches on either.
// One word of a description with its punctuation stripped, plus whether that
// punctuation ENDED A SENTENCE. Stripping without recording it let a name run
// straight into the next sentence: "...Favor Jobs Overhaul. Use it only if..."
// yielded "Favor Jobs Overhaul Use".
struct Word {
    QString text;
    bool    endsSentence = false;
    // Was written in brackets: "Spell Perk Item Distributior (SPID)". That is
    // an aside about the name, never part of it, so a title run stops before
    // one - while the acronym harvester below still gets to see it.
    bool    bracketed    = false;
};

QString titleRun(const QList<Word> &words, int from, bool stopAtConnector)
{
    QStringList run;
    for (int i = from; i < words.size(); ++i) {
        const QString w = words[i].text;
        if (w.isEmpty()) break;
        if (words[i].bracketed) break;
        if (!w.front().isUpper()) {
            if (stopAtConnector || !isConnector(w)) break;
            // A connector only stays if a title-cased word follows it, and
            // never across a sentence end.
            if (words[i].endsSentence) break;
            if (i + 1 >= words.size() || words[i + 1].text.isEmpty()
                || !words[i + 1].text.front().isUpper()) break;
            run << w;
            continue;
        }
        run << w;
        if (words[i].endsSentence) break;   // the name cannot span a full stop
    }
    // Never end on a connector.
    while (!run.isEmpty() && isConnector(run.last())) run.removeLast();
    return run.join(QLatin1Char(' '));
}

using mod_match::looksLikeModName;

} // namespace

// Installer vocabulary: what a FOMOD calls its own pieces. A requirement
// naming one of these is about the package being installed.
bool isInstallerBoilerplate(const QString &phrase)
{
    static const QSet<QString> kSelf = {
        "main files", "main file", "main", "core files", "core file", "core",
        "base files", "base file", "required files", "required file",
        "optional files", "optional file", "this mod", "the mod",
        "main package", "base package", "core package",
    };
    return kSelf.contains(phrase.trimmed().toLower());
}

// Does `phrase` just name the option or group it is attached to? Exact match
// only: "SMIM" must survive on an option called "SMIM Rotor", so containment
// would be far too eager.
bool isSelfReference(const QString &phrase, const QString &optionName,
                     const QString &groupName)
{
    const QString p = phrase.simplified().toLower();
    if (p.isEmpty()) return false;
    return p == optionName.simplified().toLower()
        || p == groupName.simplified().toLower();
}

QStringList requiredMods(const QString &description,
                         const QString &optionName,
                         const QString &groupName,
                         QStringList   *selfNamed)
{
    if (description.isEmpty()) return {};

    // A line break ends a sentence as firmly as a full stop, and must be
    // turned into one BEFORE simplified() erases it.
    //
    // Whiterun Has Walls writes "REQUIRES BASE OBJECT SWAPPER\r\n This option
    // makes use of Base Object Swapper...". With the break flattened to a
    // space the run had nothing to stop at - "SWAPPER" carries no punctuation
    // and "This" is capitalised, so the name came out as "BASE OBJECT SWAPPER
    // This", which matches nothing and reported the mod missing on a list
    // that might have had it.
    QString flat = description;
    static const QRegularExpression kBreak(QStringLiteral("[\\r\\n]+"));
    flat.replace(kBreak, QStringLiteral(". "));

    // Split on whitespace but keep punctuation attached, so a sentence end can
    // be detected and a trailing "." trimmed off the name.
    const QStringList raw = flat.simplified()
                                .split(QLatin1Char(' '), Qt::SkipEmptyParts);
    static const QRegularExpression kKeyword(
        QStringLiteral("^\\(?(?:requires?|required|requiring|needs?)$"),
        QRegularExpression::CaseInsensitiveOption);
    // "a patch for X", "an integration patch for X", "compatibility with X".
    // An option that exists only to patch another mod is as dependent on it as
    // one that says so outright, and this phrasing is how a patch group
    // actually reads: every entry under Lively Farms' "Patches" heading is one
    // of these.
    static const QRegularExpression kPatchWord(
        QStringLiteral("^\\(?(?:patch|patches|compatibility|compatible)$"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kPatchJoin(
        QStringLiteral("^(?:for|with)$"), QRegularExpression::CaseInsensitiveOption);

    // "Not compatible with X" is the opposite of a requirement, and the patch
    // phrasing below cannot tell the two apart on its own: Legionary's
    // Standalone option says "Requires XPMSSE skeleton files. ... Not
    // compatible with Immersive Equipment Displays", and that last clause was
    // read as a second requirement - so the option reported a mod it is
    // incompatible with as one it needs.
    static const QRegularExpression kNegator(
        QStringLiteral("^\\(?(?:not|never|isn'?t|aren'?t|no|incompatible|without)$"),
        QRegularExpression::CaseInsensitiveOption);

    QStringList out;
    for (int i = 0; i < raw.size(); ++i) {
        const bool plainKeyword = kKeyword.match(raw[i]).hasMatch();
        const bool patchPhrase  = kPatchWord.match(raw[i]).hasMatch()
                               && i + 1 < raw.size()
                               && kPatchJoin.match(raw[i + 1]).hasMatch();
        if (!plainKeyword && !patchPhrase) continue;
        // Look back over the two words before the keyword: "not compatible
        // with", "is not compatible with", "incompatible with".
        bool negated = false;
        for (int b = i - 1; b >= 0 && b >= i - 2; --b)
            if (kNegator.match(raw[b]).hasMatch()) { negated = true; break; }
        if (negated) continue;
        if (patchPhrase) ++i;   // step over the "for" / "with"

        // Skip an article: "requires the Static Mesh Improvement Mod".
        int start = i + 1;
        if (start < raw.size()) {
            const QString a = raw[start].toLower();
            if (a == QLatin1String("the") || a == QLatin1String("a")
                || a == QLatin1String("an"))
                ++start;
        }

        // Strip punctuation from the tail of each word so "Mod -" and "Mod."
        // do not become part of a name, but REMEMBER a sentence end: without
        // that the name runs on into the next sentence.
        QList<Word> words;
        for (int j = start; j < raw.size(); ++j) {
            QString w = raw[j];
            bool ends = false;
            while (!w.isEmpty() && !w.back().isLetterOrNumber()) {
                const QChar c = w.back();
                if (c == u'.' || c == u'!' || c == u'?' || c == u';'
                    || c == u':' || c == u',')
                    ends = true;
                w.chop(1);
            }
            // And from the head, which this did not: an author writing
            // "Spell Perk Item Distributior (SPID)." yielded the acronym as
            // "(SPID", a needle that matches nothing.
            bool bracketed = false;
            while (!w.isEmpty() && !w.front().isLetterOrNumber()) {
                if (w.front() == u'(' || w.front() == u'[') bracketed = true;
                w.remove(0, 1);
            }
            words.append({w, ends, bracketed});
        }

        // The long form first - it is the one worth showing the user - then
        // the part before any connector, which is what actually matches when
        // the long form spanned two mods.
        const QString name  = titleRun(words, 0, /*stopAtConnector=*/false);
        const QString short_ = titleRun(words, 0, /*stopAtConnector=*/true);
        // A candidate rejected ONLY for naming the option it is attached to
        // is reported separately rather than thrown away: "Required Main
        // Files." under a group called "Required" is this installer talking
        // about itself, but "Requires Immersive Equipment Displays" on an
        // option called "Immersive Equipment Displays" is a real dependency
        // that happens to share the option's name. The two are told apart by
        // whether that mod is installed, which only the caller knows.
        const auto nameShaped = [&](const QString &n) {
            return !n.isEmpty() && looksLikeModName(n) && !isInstallerBoilerplate(n);
        };
        const auto acceptable = [&](const QString &n) {
            return nameShaped(n) && !isSelfReference(n, optionName, groupName);
        };
        if (selfNamed) {
            for (const QString &n : { name, short_ })
                if (nameShaped(n) && isSelfReference(n, optionName, groupName)
                    && !selfNamed->contains(n))
                    *selfNamed << n;
        }
        if (!acceptable(name)) continue;
        if (!out.contains(name)) out << name;
        if (!short_.isEmpty() && short_ != name && acceptable(short_)
            && !out.contains(short_))
            out << short_;

        // Authors routinely follow the full name with its acronym:
        // "Static Mesh Improvement Mod - SMIM by Brumbek". Take that too - it
        // is often what the mod is actually called in a modlist.
        const int after = name.split(QLatin1Char(' ')).size();
        for (int j = after; j < words.size() && j < after + 3; ++j) {
            const QString w = words[j].text;
            if (w.size() >= 3 && w == w.toUpper() && !out.contains(w)) {
                out << w;
                break;
            }
            if (words[j].endsSentence) break;
        }
    }
    return out;
}

Runtime classifyRuntimeVariant(const QString &optionName, const QString &gameId)
{
    const QString n = optionName.toLower();

    bool ae = false, se = false;

    // Fallout 4's own vocabulary for the same split. Its versions are 1.10.163
    // (original) and 1.10.980 / 1.11.240 and up (post-next-gen), and the scene
    // writes the two sides as OG / NG, "old gen" / "next gen", and - as the
    // installer that prompted this does - OG / AE.
    if (gameId.compare(QLatin1String("fallout4"), Qt::CaseInsensitive) == 0) {
        static const QRegularExpression kOgTok(QStringLiteral("\\bog\\b"));
        static const QRegularExpression kNgTok(QStringLiteral("\\bng\\b"));
        static const QRegularExpression kOld(QStringLiteral("\\b1[._]10[._]163\\b"));
        static const QRegularExpression kNew(
            QStringLiteral("\\b1[._]10[._]9\\d\\d\\b|\\b1[._]11[._]"));
        if (kOgTok.match(n).hasMatch() || kOld.match(n).hasMatch()
            || n.contains(QLatin1String("old gen"))
            || n.contains(QLatin1String("old-gen")))
            se = true;
        if (kNgTok.match(n).hasMatch() || kNew.match(n).hasMatch()
            || n.contains(QLatin1String("next gen"))
            || n.contains(QLatin1String("next-gen")))
            ae = true;
    }

    // Version numbers first: "v1.6.629+", "1.6.xxx", "1.6.1170" / "1.5.97",
    // "1.5.x". Word-bounded so "11.6" or a date can't match.
    static const QRegularExpression k16(QStringLiteral("\\b1[._]6\\b|\\b1[._]6[._]"));
    static const QRegularExpression k15(QStringLiteral("\\b1[._]5\\b|\\b1[._]5[._]"));
    if (k16.match(n).hasMatch()) ae = true;
    if (k15.match(n).hasMatch()) se = true;

    // Then the words. "special edition" as a phrase only: "SSE" alone names
    // the game, not a runtime, and appears on both sides of every pair.
    if (n.contains(QLatin1String("anniversary")))     ae = true;
    if (n.contains(QLatin1String("special edition"))) se = true;

    // Bare AE/SE word-tokens last. \b keeps "SSE", "USE", "BASE" out.
    static const QRegularExpression kAeTok(QStringLiteral("\\bae\\b"));
    static const QRegularExpression kSeTok(QStringLiteral("\\bse\\b"));
    if (!ae && !se) {
        if (kAeTok.match(n).hasMatch()) ae = true;
        if (kSeTok.match(n).hasMatch()) se = true;
    }

    // A name carrying both signals ("1.5.97 - 1.6.317 bridge build") is not a
    // side of a pair; say nothing rather than guess.
    if (ae == se) return Runtime::None;
    return ae ? Runtime::Current : Runtime::Legacy;
}

namespace {

// "Don't Install", "None", "Skip" - the escape hatch a framework group offers.
} // namespace

bool isGenericInstallerWord(const QString &optionName)
{
    // The whole label, so a mod genuinely called "Core Impact Framework" or
    // "Standalone Edition" is untouched - only an option that is nothing but
    // installer vocabulary.
    static const QRegularExpression re(
        QStringLiteral("^\\s*(?:core|main|base|basic|data|files?|meshes|textures|"
                       "optional|options|extras?|misc|default|required|standalone|"
                       "full|lite|minimal|patch|patches|addon|add-on|"
                       // The variant vocabulary: what an installer calls the
                       // two halves of a choice. "Simple" is not the mod
                       // "Simple Dual Sheath", which is what matching a bare
                       // one of these against the modlist made of it
                       // (2026-12-18, Archery Locational Damage's INI step).
                       "simple|complex|advanced|standard|normal|classic|"
                       "performance|quality|compatibility|clean|custom|"
                       "none|all|both|high|medium|low)"
                       "(?:\\s+(?:files?|module|modules|pack|install|version|edition))?"
                       "\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(optionName).hasMatch();
}

bool isNoticeOption(const QString &optionName)
{
    // The whole label again, and this time the decoration around it comes
    // off first: a heading made out of an option is usually shouted and
    // fenced - "--- INSTRUCTIONS ---", "** PLEASE READ **".
    static const QRegularExpression re(
        QStringLiteral("^[^0-9A-Za-z]*(?:please\\s+)?"
                       "(?:instructions?|read[\\s-]*(?:me|this)?|"
                       "notice|important|attention|warning|warnings|"
                       "info|information|disclaimer|notes?)"
                       "(?:\\s+(?:first|please|below|this|me))?"
                       "[^0-9A-Za-z]*$"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(optionName).hasMatch();
}

int versionRecencyRank(const QString &optionName)
{
    const QString n = optionName.trimmed();
    // Older first: "pre update" has "update" in it, and a label saying both
    // is saying it is the one from before the update.
    static const QRegularExpression older(
        QStringLiteral("\\b(pre[ -]?update|pre[ -]?patch|older?|previous|legacy"
                       "|outdated|deprecated|before)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    if (older.match(n).hasMatch()) return 2;
    static const QRegularExpression newer(
        QStringLiteral("\\b(latest|newest|current|updated|up[ -]to[ -]date)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    if (newer.match(n).hasMatch()) return 0;
    return 1;
}

bool isVanillaBaseline(const QString &optionName)
{
    // Word-boundary so "Bethesda" and "Vanilla" have to be words of the label,
    // not fragments of something else.
    static const QRegularExpression re(
        QStringLiteral("\\b(bethesda|vanilla)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(optionName.trimmed()).hasMatch();
}

namespace {

// A name is this language's own if its letters are written in that language's
// script. Punctuation, digits and spaces say nothing either way, so only
// letters are counted and the verdict is a majority of them.
bool mostlyNonLatinLetters(const QString &s)
{
    int letters = 0, foreign = 0;
    for (const QChar c : s) {
        if (!c.isLetter()) continue;
        ++letters;
        switch (c.script()) {
        case QChar::Script_Han:        case QChar::Script_Hiragana:
        case QChar::Script_Katakana:   case QChar::Script_Hangul:
        case QChar::Script_Cyrillic:   case QChar::Script_Greek:
        case QChar::Script_Arabic:     case QChar::Script_Hebrew:
        case QChar::Script_Thai:       case QChar::Script_Devanagari:
            ++foreign;
            break;
        default:
            break;
        }
    }
    return letters > 0 && foreign * 2 > letters;
}

// Whole name, or led or trailed by the token: "English", "ENG",
// "English patch", "Russian patch". The same shape the language pass has
// always used, kept so its existing behaviour is unchanged.
bool namedBy(const QString &lower, const QStringList &tokens)
{
    for (const QString &t : tokens)
        if (lower == t || lower.startsWith(t + QLatin1Char(' '))
                       || lower.endsWith(QLatin1Char(' ') + t))
            return true;
    return false;
}

} // namespace

LanguageTag classifyLanguageOption(const QString &optionName)
{
    const QString name = optionName.trimmed();
    if (name.isEmpty()) return LanguageTag::None;

    static const QStringList kEnglish = { "eng", "english", "en" };
    if (namedBy(name.toLower(), kEnglish)) return LanguageTag::English;

    // Its own script, which is how an installer writes 日本語 or Русский.
    if (mostlyNonLatinLetters(name)) return LanguageTag::Other;

    // Written in Latin letters: endonym or English exonym. "rus"/"russ" keep
    // the abbreviations the Russian-only version of this already accepted.
    static const QStringList kOther = {
        "rus", "russ", "russian", "ru",
        "deutsch", "german", "de",
        "french", "francais", "français", "fr",
        "spanish", "espanol", "español", "castellano", "es",
        "italian", "italiano", "it",
        "polish", "polski", "pl",
        "portuguese", "portugues", "português", "pt",
        "dutch", "nederlands", "nl",
        "swedish", "svenska", "finnish", "suomi",
        "danish", "dansk", "norwegian", "norsk",
        "czech", "cestina", "čeština", "hungarian", "magyar",
        "romanian", "romana", "română", "turkish", "turkce", "türkçe",
        "ukrainian", "ukrainska", "greek", "chinese", "japanese", "korean",
        "vietnamese", "indonesian", "thai", "arabic", "hebrew",
    };
    return namedBy(name.toLower(), kOther) ? LanguageTag::Other : LanguageTag::None;
}

QString languageOptionToken(const QString &optionName)
{
    // Folded once, and every candidate below comes back folded too, so
    // "Español" and "espanol" are one comparison rather than two spellings.
    const QString folded = target_language::foldForMatch(optionName.trimmed());
    if (folded.isEmpty()) return {};

    const QStringList tokens = target_language::tokens();
    for (const QString &token : tokens) {
        // nameWords is empty for English by design (target_language.h), so
        // the exonym has to come from displayName to cover it.
        QStringList words = target_language::nameWords(token);
        const QString display = target_language::displayName(token);
        if (!display.isEmpty()) words << target_language::foldForMatch(display);
        if (namedBy(folded, words)) return token;

        const QString code = target_language::foldForMatch(
            target_language::isoCode(token));
        if (!code.isEmpty()
            && (folded == code || folded.startsWith(code + QLatin1Char(' '))))
            return token;
    }
    return {};
}

namespace {

bool isOptOut(const QString &name)
{
    // English, then the languages translated installers are written in: a
    // Spanish translation's FOMOD says "Ninguno" where the original said
    // "None", and the option is the same option. Only spellings that are
    // certain; the anchoring stays strict either way.
    static const QRegularExpression re(
        QStringLiteral("^\\s*(?:don'?t\\s+install|do\\s+not\\s+install|none|no|skip|"
                       "not\\s+installed|disabled?|"
                       "ninguno|ninguna|nada|no\\s+instalar|"          // es
                       "aucun|aucune|"                                  // fr
                       "keine|keiner|keines|nichts|"                    // de
                       "nessuno|nessuna|"                               // it
                       "nenhum|nenhuma)\\s*$"),                         // pt
        QRegularExpression::CaseInsensitiveOption);
    return re.match(name).hasMatch();
}

// "Both (A + B)", "Ambos (Ascend + Leaps of Faith)", or a bare "A + B": an
// option that is the combination of two others in its group. The parts are
// resolved against the sibling names by the caller; this only splits.
QStringList combinationParts(const QString &name)
{
    static const QRegularExpression kBothWord(
        QStringLiteral("^\\s*(?:both|ambos|ambas|beide|les\\s+deux|entrambi|entrambe)\\b"
                       "\\s*[:\\-]?\\s*(?:\\((.*)\\)|(.*))\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kJoin(
        QStringLiteral("\\s*\\+\\s*|\\s*&\\s*|\\s+(?:and|y|e|und|et)\\s+"),
        QRegularExpression::CaseInsensitiveOption);

    QString body = name;
    if (const auto m = kBothWord.match(name); m.hasMatch())
        body = !m.captured(1).isEmpty() ? m.captured(1) : m.captured(2);
    else if (!name.contains(QLatin1Char('+')) && !name.contains(QLatin1Char('&'))
             && !kJoin.match(name).hasMatch())
        return {};

    QStringList parts;
    for (const QString &p : body.split(kJoin, Qt::SkipEmptyParts)) {
        const QString t = p.trimmed();
        if (!t.isEmpty()) parts << t;
    }
    return parts.size() >= 2 ? parts : QStringList();
}

} // namespace

bool isOptOutLabel(const QString &name) { return isOptOut(name.trimmed()); }

QList<int> combinationOf(const QString &name, const QStringList &siblings, int self)
{
    const QStringList parts = combinationParts(name.trimmed());
    if (parts.isEmpty()) return {};

    QList<int> out;
    for (const QString &part : parts) {
        int found = -1;
        for (int i = 0; i < siblings.size() && found < 0; ++i) {
            if (i == self) continue;
            const QString s = siblings[i].trimmed();
            if (s.compare(part, Qt::CaseInsensitive) == 0) { found = i; break; }
            // "Ascend" names "Ascend - Hidden Peaks of Skyrim": the sibling's
            // own leading name, by the same rule the modlist is searched with.
            for (const QString &needle : mod_match::needlesFor(s))
                if (needle.compare(part, Qt::CaseInsensitive) == 0) { found = i; break; }
        }
        // Every part has to be a sibling, and a different one each time:
        // "Spears and Shield on Back" splits, but names nothing in its group.
        if (found < 0 || out.contains(found)) return {};
        out << found;
    }
    return out;
}

FrameworkChoice chooseFrameworkOption(const QStringList &optionNames,
                                      const QStringList &installedModNames)
{
    using St = FrameworkChoice::State;
    FrameworkChoice out;
    const int count = optionNames.size();
    out.states.reserve(count);
    out.fullNames.reserve(count);

    int optOutIdx = -1, baselineIdx = -1;
    QList<int>  named;                 // options identified as mods
    QList<bool> negated(count, false); // never a part of a combination
    QList<bool> combination(count, false);
    // Indexed by option, not appended to, so it cannot fall out of step with
    // states/fullNames however many branches above it `continue`. Copied into
    // out.shortNames once, at the end.
    QStringList shorts(count);
    // The mod a negated option denies, by full name, for the have/don't-have
    // pair below.
    QStringList deniedFull(count);

    // Each option on its own.
    for (int i = 0; i < count; ++i) {
        const QString n = optionNames[i].trimmed();
        if (isOptOut(n)) {
            out.states << St::OptOut;
            out.fullNames << QString();
            if (optOutIdx < 0) optOutIdx = i;
            continue;
        }
        // The base game's own version needs no mod, so it is never looked up
        // and never counts towards `named` - the guard below still requires a
        // real framework to have been identified before this group is ours.
        if (isVanillaBaseline(n)) {
            out.states << St::Baseline;
            out.fullNames << QString();
            if (baselineIdx < 0) baselineIdx = i;
            continue;
        }
        // A name that NEGATES a framework must never be identified as that
        // framework. knownModIn reads mentioned words, so without this,
        // "Vehicle Overhaul Continued (No BOS)" identified as Base Object
        // Swapper, reported it Installed, wore the green tick and got
        // SELECTED - a regression the day the mentioned-word lookup went in.
        // Variant pairs belong to chooseFrameworkVariant; this group walks
        // away from them entirely.
        if (!negatedModIn(n).isEmpty()) {
            negated[i] = true;
            out.states << St::Unknown;
            out.fullNames << QString();
            continue;
        }
        // First the alias table: the frameworks this was written for.
        //
        // The name it goes by, which is not always the whole label: "PRP v81
        // Previs" carries a version and a category word around the acronym,
        // and mod_aliases::knownModIn is what reads the mod out of it. The
        // lookup below then uses that spelling, so every alias comes with it.
        QString lookup;
        if (!mod_aliases::aliasesFor(n).isEmpty()
            || mod_aliases::frameworkPreference().contains(n, Qt::CaseInsensitive))
            lookup = n;
        else
            lookup = mod_aliases::knownModIn(n);

        if (!lookup.isEmpty()) {
            // The LONG form of what the lookup resolved: "PRP" answers to
            // "Previs Repair Pack", and the visible note wants that spelling.
            QString full = lookup;
            for (const QString &a : mod_aliases::aliasesFor(lookup))
                if (a.size() > full.size()) full = a;

            // ...unless the label DENIES it. knownModIn reads mentioned
            // words, and "I DON'T have USSEP" mentions USSEP exactly as its
            // positive sibling does - so both wore the tick and both said
            // "installed in your mod list, so this option will use it". The
            // guard above this catches "(No BOS)", but only for a framework
            // and only for no/non/without; this catches the mod being denied
            // in words, whatever the mod.
            if (mentionIsNegated(n, lookup)) {
                negated[i]    = true;
                deniedFull[i] = full;
                out.states    << St::Unknown;
                out.fullNames << QString();
                continue;
            }

            named << i;
            shorts[i] = lookup;
            out.fullNames << full;
            const bool have =
                !mod_match::installedUnderAnyName(lookup, installedModNames).isEmpty();
            if (have) out.anyInstalled = true;
            out.states << (have ? St::Installed : St::Missing);
            continue;
        }

        // Then the modlist itself. An option whose name finds a mod the user
        // has IS that mod - the rule Pass C applies to checkbox groups, with
        // its guards: too short a name matches too much, and the installer's
        // own vocabulary ("Core") is nobody's mod. A miss here says nothing;
        // only a hit is evidence.
        QString inList;
        if (n.size() >= 4 && !isGenericInstallerWord(n)) {
            for (const QString &needle : mod_match::needlesFor(n)) {
                for (const QString &mod : installedModNames)
                    if (mod_match::needleMatchesName(needle, mod)) { inList = mod; break; }
                if (!inList.isEmpty()) break;
            }
        }
        if (!inList.isEmpty()) {
            named << i;
            out.fullNames << inList;   // the modlist's own spelling
            out.states << St::Installed;
            out.anyInstalled = true;
            continue;
        }

        out.states << St::Unknown;
        out.fullNames << QString();
    }

    // Then the combinations: "Ambos (Ascend + Leaps of Faith)" names two
    // siblings, which identifies all three. A part the loop above found in
    // the modlist stays installed; one it did not is missing, since a mod
    // that was there would have been found. The combination itself is
    // installed only when every part is.
    for (int i = 0; i < count; ++i) {
        if (out.states[i] != St::Unknown || negated[i]) continue;
        const QList<int> parts = combinationOf(optionNames[i], optionNames, i);
        if (parts.isEmpty()) continue;
        bool usable = true;
        for (int p : parts)
            if (negated[p] || out.states[p] == St::OptOut || out.states[p] == St::Baseline)
                usable = false;
        if (!usable) continue;

        bool all = true;
        QStringList partNames;
        for (int p : parts) {
            if (out.states[p] == St::Unknown) {
                out.states[p]    = St::Missing;
                out.fullNames[p] = optionNames[p].trimmed();
                named << p;
            }
            if (out.states[p] != St::Installed) all = false;
            partNames << optionNames[p].trimmed();
        }
        named << i;
        combination[i]   = true;
        out.fullNames[i] = partNames.join(QStringLiteral(" + "));
        out.states[i]    = all ? St::Installed : St::Missing;
        if (all) out.anyInstalled = true;
    }

    // No option we can identify: not our group.
    if (named.isEmpty()) { out.states.clear(); out.fullNames.clear(); return out; }
    out.shortNames = shorts;

    // A have / don't-have pair: one option naming a mod, one denying the same
    // mod, and nothing else to choose between. The installer is asking a
    // question the modlist can answer, exactly as a Yes/No group does - and
    // unlike a Yes/No group it says which mod in the option itself. Picking
    // the positive when the mod is there already falls out of the code below;
    // this is the other half, which nothing answered before.
    if (!out.anyInstalled && named.size() == 1) {
        const int pos = named.first();
        int deniedIdx = -1;
        int deniedCount = 0;
        for (int i = 0; i < count; ++i) {
            if (!negated[i] || deniedFull[i].isEmpty()) continue;
            ++deniedCount;
            if (deniedFull[i].compare(out.fullNames[pos], Qt::CaseInsensitive) == 0)
                deniedIdx = i;
        }
        if (deniedIdx >= 0 && deniedCount == 1 && out.states[pos] == St::Missing) {
            out.index      = deniedIdx;
            out.absentName = out.fullNames[pos];
            return out;
        }
    }

    if (out.anyInstalled) {
        // Prefer an installed one. With several, the documented order breaks
        // the tie - see mod_aliases::frameworkPreference.
        QList<int> installedIdx;
        for (int i : named)
            if (out.states[i] == St::Installed && !installedIdx.contains(i))
                installedIdx << i;

        // A combination with every part installed covers the lot: it is the
        // pick, and no tie was broken to get there.
        for (int i : installedIdx)
            if (combination[i]) { out.index = i; return out; }

        out.index = installedIdx.first();
        if (installedIdx.size() > 1) {
            out.brokeTie = true;

            // Options that resolved to the SAME mod are not a choice of
            // framework at all - they are a choice of which version of that
            // one mod to patch - and the label is what says which. Lux step 8
            // offers "USSEP pre update version" and "USSEP latest version";
            // both name USSEP, both read as installed, and the documented
            // framework order knows neither, so the tie fell to whichever came
            // first and handed a current USSEP the patch for the previous one.
            //
            // Only decided when the labels actually disagree: two options
            // marked the same way are a real tie and fall through to the
            // order below.
            bool sameMod = true;
            for (int i : installedIdx)
                if (out.fullNames[i].compare(out.fullNames[installedIdx.first()],
                                             Qt::CaseInsensitive) != 0)
                    sameMod = false;
            if (sameMod) {
                int best = -1, bestRecency = -1, bestCount = 0;
                for (int i : installedIdx) {
                    const int r = versionRecencyRank(optionNames[i].trimmed());
                    if (bestRecency < 0 || r < bestRecency) {
                        bestRecency = r;
                        best        = i;
                        bestCount   = 1;
                    } else if (r == bestRecency) {
                        ++bestCount;
                    }
                }
                if (best >= 0 && bestCount == 1) {
                    out.index = best;
                    return out;
                }
            }

            int bestRank = -1;
            for (int i : installedIdx) {
                const int rank = mod_aliases::frameworkPreference()
                                     .indexOf(optionNames[i].trimmed(), Qt::CaseInsensitive);
                const int r = (rank < 0) ? 999 : rank;
                if (bestRank < 0 || r < bestRank) { bestRank = r; out.index = i; }
            }
        }
        return out;
    }

    // Nothing installed. The opt-out is the only option that does what it
    // says; failing that, the base game's own version is the one that still
    // works. Opt-out first because "skip this" is the stronger answer when a
    // group troubles itself to offer both.
    out.index = (optOutIdx >= 0) ? optOutIdx : baselineIdx;
    return out;
}

QString betterRuntimeFile(const QString &chosen, const QStringList &candidates,
                          Runtime pref)
{
    if (pref == Runtime::None) return {};

    const Runtime got = classifyRuntimeVariant(chosen);
    // Unclassifiable, or already right: nothing to say. Silence when the file
    // name carries no runtime marking is the whole reason this is safe to run
    // on every download.
    if (got == Runtime::None || got == pref) return {};

    // Among the siblings, the first that suits the profile. First rather than
    // best: Nexus lists newest first, and for a runtime that is the build a
    // user wants.
    for (const QString &c : candidates) {
        if (c == chosen) continue;
        if (classifyRuntimeVariant(c) == pref) return c;
    }
    return {};
}

Runtime runtimePreferenceForGame(const QString &gameId,
                                 const pe_info::Version &gameVersion)
{
    // Skyrim's two editions are one install patched to different builds, so
    // the profile name is a statement of intent and the executable is the
    // fact. Measured wins when we have it: a profile called Special Edition
    // sitting on a 1.6+ install used to be answered Legacy, and every file
    // recommendation that followed named 1.5.97 builds that cannot load. The
    // id is the fallback for an exe we could not read, which is where the
    // profile's own name is the best evidence left.
    if (gameId == QLatin1String("skyrimanniversaryedition")
        || gameId == QLatin1String("skyrimspecialedition")
        || gameId == QLatin1String("enderalspecialedition")) {
        if (gameVersion.valid)
            return (gameVersion.major > 1
                    || (gameVersion.major == 1 && gameVersion.minor >= 6))
                       ? Runtime::Current : Runtime::Legacy;
        return gameId == QLatin1String("skyrimanniversaryedition")
                   ? Runtime::Current : Runtime::Legacy;
    }

    // Fallout 4 ships both runtimes under one id, so the executable decides.
    //
    // The boundary is 1.10.163 - the last build before the April 2024
    // next-gen update - and it is expressed as "newer than", not as a test
    // against 1.10.980, because Bethesda kept going: a real install measured
    // while writing this reports 1.11.240, which a 1.10-shaped rule reads as
    // the ORIGINAL game and answers backwards.
    if (gameId == QLatin1String("fallout4")) {
        if (!gameVersion.valid) return Runtime::None;   // no fact, no verdict
        const auto tuple = [](const pe_info::Version &v) {
            return std::tuple(v.major, v.minor, v.build);
        };
        pe_info::Version lastOld;
        lastOld.major = 1; lastOld.minor = 10; lastOld.build = 163;
        return tuple(gameVersion) > tuple(lastOld) ? Runtime::Current
                                                   : Runtime::Legacy;
    }
    return Runtime::None;
}

namespace {

// Fallout 4's three builds, one step finer than Runtime: see
// chooseRuntimeOption. Values are bit positions for the "which builds do the
// names cover" mask.
enum class Fo4Build { Unknown = -1, OldGen, NextGen, Anniversary };

// The build a name is for, by the scene's words and the version numbers. A
// name for two builds ("NG/AE", "Next-Gen and Anniversary") is for both, which
// is no answer to "which one" - Unknown, as classifyRuntimeVariant says None
// to a name carrying both sides. Version numbers are matched after a "v" too
// ("v1.11.240"), which \b would refuse.
Fo4Build fo4BuildOfName(const QString &name)
{
    static const QRegularExpression kOld(QStringLiteral(
        "\\bog\\b|\\bold[ -]?gen|(?<![\\d.])1[._]10[._]163(?!\\d)"));
    static const QRegularExpression kNext(QStringLiteral(
        "\\bng\\b|\\bnext[ -]?gen|(?<![\\d.])1[._]10[._]9\\d"));
    static const QRegularExpression kAnniversary(QStringLiteral(
        "\\bae\\b|anniversary|(?<![\\d.])1[._]11(?!\\d)"));
    const QString n = name.toLower();
    const bool old  = kOld.match(n).hasMatch();
    const bool next = kNext.match(n).hasMatch();
    const bool anni = kAnniversary.match(n).hasMatch();
    if (int(old) + int(next) + int(anni) != 1) return Fo4Build::Unknown;
    return old ? Fo4Build::OldGen : next ? Fo4Build::NextGen : Fo4Build::Anniversary;
}

// The build an executable version belongs to. The same 1.10.163 boundary as
// runtimePreferenceForGame, plus the Anniversary Edition's 1.11.
Fo4Build fo4BuildOfVersion(const pe_info::Version &v)
{
    if (!v.valid) return Fo4Build::Unknown;
    const auto t = std::tuple(v.major, v.minor, v.build);
    if (t <= std::tuple(1, 10, 163)) return Fo4Build::OldGen;
    if (t <  std::tuple(1, 11, 0))   return Fo4Build::NextGen;
    return Fo4Build::Anniversary;
}

} // namespace

bool VersionClaim::covers(const pe_info::Version &v) const
{
    if (!v.valid) return false;
    for (const Span &s : spans)
        if (!v.olderRuntime(s.lo) && !s.hi.olderRuntime(v)) return true;
    return false;
}

VersionClaim versionsIn(const QString &optionName)
{
    VersionClaim out;
    const QString n = optionName.toLower();

    // "1.5.97", "1.6.1179", "1.6" - two parts or three, dot or underscore.
    // The optional "v" has to be inside the match: installers write "v1.6.629"
    // and \b finds no boundary between a letter and a digit, so a bare \b
    // skipped the "1" and read the rest as version 6.629.
    static const QRegularExpression kVer(
        QStringLiteral("\\bv?(\\d+)[._](\\d+)(?:[._](\\d+))?\\b"));

    struct Tok { pe_info::Version lo, hi; int start, end; };
    QList<Tok> toks;
    auto it = kVer.globalMatch(n);
    while (it.hasNext()) {
        const auto m = it.next();
        Tok t;
        t.lo.valid = t.hi.valid = true;
        t.lo.major = t.hi.major = m.captured(1).toInt();
        t.lo.minor = t.hi.minor = m.captured(2).toInt();
        if (m.lastCapturedIndex() >= 3 && !m.captured(3).isEmpty()) {
            t.lo.build = t.hi.build = m.captured(3).toInt();
        } else {
            // "1.6" alone means the whole 1.6 line, not 1.6.0.
            t.lo.build = 0;
            t.hi.build = std::numeric_limits<int>::max();
        }
        t.start = m.capturedStart();
        t.end   = m.capturedEnd();
        toks.append(t);
    }
    if (toks.isEmpty()) return out;

    // What sits between two numbers decides whether they are a range or two
    // separate builds: "1.6.317 to 1.6.1179" is one span, "1.7.99 / 1.7.104"
    // is two. A slash or comma is a list; a dash or "to" is a range.
    static const QRegularExpression kRangeSep(
        QStringLiteral("^[\\s]*(?:to|-|–|—|through|\\.\\.\\.?|until)[\\s]*$"));
    QList<bool> joined;              // toks[i] joins toks[i+1] into one span
    for (int i = 0; i + 1 < toks.size(); ++i) {
        const QString between = n.mid(toks[i].end, toks[i + 1].start - toks[i].end);
        joined.append(kRangeSep.match(between).hasMatch());
    }

    for (int i = 0; i < toks.size(); ++i) {
        VersionClaim::Span s{toks[i].lo, toks[i].hi};
        if (i < joined.size() && joined[i]) {
            s.hi = toks[i + 1].hi;
            ++i;                      // the pair is one span
        } else {
            // An open end applies to a lone number: "v1.6.629+",
            // "1.6.629 and later", "1.5.97 and earlier".
            const QString after = n.mid(toks[i].end, 16);
            if (after.startsWith(QLatin1Char('+'))
                || after.contains(QLatin1String("and later"))
                || after.contains(QLatin1String("or later"))
                || after.contains(QLatin1String("and above"))
                || after.contains(QLatin1String("and newer"))
                || after.contains(QLatin1String("or newer")))
                s.hi = pe_info::Version{std::numeric_limits<int>::max(), 0, 0, 0, true};
            else if (after.contains(QLatin1String("and earlier"))
                     || after.contains(QLatin1String("or earlier"))
                     || after.contains(QLatin1String("and older"))
                     || after.contains(QLatin1String("or older")))
                s.lo = pe_info::Version{0, 0, 0, 0, true};
        }
        out.spans.append(s);
    }
    return out;
}

RuntimeChoice chooseRuntimeOption(const QStringList &names, const QString &gameId,
                                  const pe_info::Version &gameVersion)
{
    RuntimeChoice out;

    // Stated builds first, for every game. Where an installer writes the
    // version ranges out, it has already answered the question, and the
    // two-sided AE/SE split below cannot express a third tier like Skyrim
    // 1.7.x at all (fomod_hint.h, VersionClaim).
    //
    // Only a UNIQUE cover decides. Two options both covering the installed
    // build - an open "1.6.629+" beside an exact "1.7.104" - is the
    // installer being loose, not an answer, so that falls through to the
    // words rather than picking the first of the two.
    {
        int covering = -1, stated = 0;
        bool many = false;
        for (int i = 0; i < names.size(); ++i) {
            const VersionClaim c = versionsIn(names[i]);
            if (!c.stated()) continue;
            ++stated;
            if (c.covers(gameVersion)) {
                if (covering >= 0) many = true;
                else covering = i;
            }
        }
        if (stated >= 2 && covering >= 0 && !many) {
            out.offersRuntimes = true;
            out.pick = covering;
            return out;
        }
    }

    // Builds first, where the game has them and the names say which.
    if (gameId.compare(QLatin1String("fallout4"), Qt::CaseInsensitive) == 0) {
        const Fo4Build want = fo4BuildOfVersion(gameVersion);
        unsigned covered = 0;
        for (int i = 0; i < names.size(); ++i) {
            const Fo4Build b = fo4BuildOfName(names[i]);
            if (b == Fo4Build::Unknown) continue;
            covered |= 1u << int(b);
            if (b == want && out.pick < 0) out.pick = i;
        }
        if (std::popcount(covered) >= 2) {
            out.offersRuntimes = true;
            if (out.pick >= 0) return out;
        }
        out.pick = -1;   // one build named alone answers nothing
    }

    // Then the two sides. With no preference there is no verdict: the first
    // name of side None - "None - install none of these" - is not a match.
    const Runtime pref = runtimePreferenceForGame(gameId, gameVersion);
    bool haveCur = false, haveLeg = false;
    int  sideIdx = -1;
    for (int i = 0; i < names.size(); ++i) {
        const Runtime v = classifyRuntimeVariant(names[i], gameId);
        haveCur |= (v == Runtime::Current);
        haveLeg |= (v == Runtime::Legacy);
        if (pref != Runtime::None && v == pref && sideIdx < 0) sideIdx = i;
    }
    if (haveCur && haveLeg) {
        out.offersRuntimes = true;
        out.pick = sideIdx;
    }
    return out;
}


namespace {

// Words that make a patch name generic rather than a mod's. A remainder built
// ENTIRELY from these names an option of this mod, not another mod: "Bug Fix
// Patch" and "Optional Patch" are about what you are installing, not about
// what you already have. One non-generic word is enough to make it a name -
// "Open Commonwealth" keeps "Commonwealth".
bool genericPatchWord(const QString &w)
{
    static const QSet<QString> kWords = {
        QStringLiteral("bug"),      QStringLiteral("bugs"),
        QStringLiteral("fix"),      QStringLiteral("fixes"),
        QStringLiteral("compatibility"), QStringLiteral("compatible"),
        QStringLiteral("optional"), QStringLiteral("main"),
        QStringLiteral("core"),     QStringLiteral("extra"),
        QStringLiteral("extras"),   QStringLiteral("misc"),
        QStringLiteral("miscellaneous"), QStringLiteral("performance"),
        QStringLiteral("previs"),   QStringLiteral("precombine"),
        QStringLiteral("precombines"), QStringLiteral("lite"),
        QStringLiteral("light"),    QStringLiteral("full"),
        QStringLiteral("base"),     QStringLiteral("default"),
        QStringLiteral("alternate"), QStringLiteral("alternative"),
        QStringLiteral("general"),  QStringLiteral("universal"),
        QStringLiteral("standalone"), QStringLiteral("standard"),
        QStringLiteral("version"),  QStringLiteral("ver"),
        QStringLiteral("all"),      QStringLiteral("only"),
        QStringLiteral("required"), QStringLiteral("recommended"),
    };
    return kWords.contains(w.toLower());
}

} // namespace

// The reading itself, shared by the two entry points above it. With
// `requireModShape` the remainder has to look like a mod name on its own,
// which is what a caller that will say "needs X" out loud must have.
static QStringList patchTargets(const QString &optionName, bool requireModShape);

bool isNoneOption(const QString &optionName)
{
    static const QRegularExpression re(
        QStringLiteral("^\\s*(?:none|no(?:ne)?\\s+of\\s+these|do\\s+not\\s+install|"
                       "don'?t\\s+install|skip|nothing)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(optionName).hasMatch();
}

bool isRuntimeRebuild(const QString &optionName, const QString &description)
{
    // A game build number - "1.7", "1.7.104", "1.6.1170" - next to the word
    // that says what it is: a build, or a DLL. Either half alone is ordinary
    // installer prose ("version 2.1", "the DLL version").
    static const QRegularExpression version(
        QStringLiteral("\\b\\d+\\.\\d+(?:\\.\\d+)*\\b"));
    static const QRegularExpression says(
        QStringLiteral("\\b(?:build|dll)\\b"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression replaces(
        QStringLiteral("\\breplaces?\\b[^.]{0,80}\\b(?:dll|plugin|files?)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    for (const QString &text : {optionName, description}) {
        if (text.isEmpty()) continue;
        if (version.match(text).hasMatch() && says.match(text).hasMatch()) return true;
        if (replaces.match(text).hasMatch()) return true;
    }
    return false;
}

QString modNamedIn(const QString &optionName, const QStringList &installed)
{
    QString best;
    for (const QString &mod : installed) {
        const QString m = mod.trimmed();
        if (m.size() < 6 || m.size() <= best.size()) continue;
        const QRegularExpression re(
            QStringLiteral("(?<![\\w])") + QRegularExpression::escape(m) +
                QStringLiteral("(?![\\w])"),
            QRegularExpression::CaseInsensitiveOption);
        if (re.match(optionName).hasMatch()) best = m;
    }
    return best;
}

bool stepSubjectStopWord(const QString &word)
{
    // The words installers name a page after when the page is about a
    // property of the mod rather than about another mod. Each of these can
    // also be somebody's mod name, and that is the trade this makes: stay
    // silent on a page named "Textures" rather than tell a user that their
    // mod called Textures is missing.
    static const QSet<QString> kGeneric = {
        QStringLiteral("texture"),    QStringLiteral("textures"),
        QStringLiteral("mesh"),       QStringLiteral("meshes"),
        QStringLiteral("resolution"), QStringLiteral("size"),
        QStringLiteral("quality"),    QStringLiteral("option"),
        QStringLiteral("options"),    QStringLiteral("main"),
        QStringLiteral("base"),       QStringLiteral("core"),
        QStringLiteral("extra"),      QStringLiteral("extras"),
        QStringLiteral("addon"),      QStringLiteral("add-on"),
        QStringLiteral("addons"),     QStringLiteral("patch"),
        QStringLiteral("patches"),    QStringLiteral("colour"),
        QStringLiteral("color"),      QStringLiteral("colours"),
        QStringLiteral("colors"),     QStringLiteral("variant"),
        QStringLiteral("variants"),   QStringLiteral("version"),
        QStringLiteral("versions"),   QStringLiteral("style"),
        QStringLiteral("type"),       QStringLiteral("install"),
        QStringLiteral("module"),     QStringLiteral("plugin"),
        QStringLiteral("plugins"),    QStringLiteral("optional"),
        QStringLiteral("required"),   QStringLiteral("compatibility"),
    };
    return kGeneric.contains(word.trimmed().toLower());
}

QString stepSubjectMod(const QString &stepName, const QStringList &optionNames)
{
    const QString subject = stepName.trimmed();
    if (subject.size() < 4) return {};
    // Every word of the page's name has to carry weight. "Main Options" is
    // as generic as "Options", and a single generic word is the common case.
    const QStringList words = subject.split(QRegularExpression(QStringLiteral("\\s+")),
                                            Qt::SkipEmptyParts);
    if (words.isEmpty()) return {};
    bool anySubstantial = false;
    for (const QString &w : words)
        if (!stepSubjectStopWord(w)) anySubstantial = true;
    if (!anySubstantial) return {};

    int variants = 0;
    for (const QString &raw : optionNames) {
        const QString name = raw.trimmed();
        if (name.isEmpty()) continue;
        if (isNoneOption(name)) continue;          // the way out, not a variant
        if (!name.startsWith(subject, Qt::CaseInsensitive)) return {};
        // Leading WORDS, and something of its own after them: "Wyrmstooth
        // Clean" qualifies, "Wyrmstoothed" and a bare "Wyrmstooth" do not.
        const QString rest = name.mid(subject.size());
        if (rest.isEmpty() || !rest.at(0).isSpace()) return {};
        if (rest.trimmed().isEmpty()) return {};
        ++variants;
    }
    return variants >= 2 ? subject : QString();
}

QStringList patchTargetsOf(const QString &optionName, const QString &groupName)
{
    // The group has to declare that these are patches before a MISS may be
    // said. Without it "Dark Mode Patch" in a group of appearance options
    // would be read as a missing mod. patchTargetsInName is the same reading
    // for callers that only act on a hit.
    if (!groupName.contains(QLatin1String("patch"), Qt::CaseInsensitive))
        return {};
    return patchTargets(optionName, /*requireModShape=*/true);
}

QStringList patchTargetsInName(const QString &optionName)
{
    return patchTargets(optionName, /*requireModShape=*/false);
}

static QStringList patchTargets(const QString &optionName, bool requireModShape)
{
    QString name = optionName.trimmed();

    // Trailing notes come AFTER the suffix, so they go first: "... Patch
    // (Green Ver) [Select Manually]". Repeated, since authors stack them.
    static const QRegularExpression kTrailingNote(
        QStringLiteral("\\s*[\\[(][^\\][()]*[\\])]\\s*$"));
    QString acronym;
    for (;;) {
        const auto m = kTrailingNote.match(name);
        if (!m.hasMatch()) break;
        name = name.left(m.capturedStart()).trimmed();
    }

    // Now the suffix itself, which is what makes this a patch at all.
    static const QRegularExpression kSuffix(
        QStringLiteral("\\s*\\b(patch|patches)\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    const auto sm = kSuffix.match(name);
    if (!sm.hasMatch()) return {};
    name = name.left(sm.capturedStart()).trimmed();

    // A parenthesised acronym INSIDE the remainder is the mod's other name:
    // "Fallout Coniferous Revival (FCR)". Keep both spellings, drop the
    // brackets from the primary.
    static const QRegularExpression kInnerParen(
        QStringLiteral("\\s*\\(([^()]*)\\)"));
    for (;;) {
        const auto m = kInnerParen.match(name);
        if (!m.hasMatch()) break;
        const QString inner = m.captured(1).trimmed();
        if (acronym.isEmpty() && mod_match::looksLikeModName(inner))
            acronym = inner;
        name = (name.left(m.capturedStart()) + QLatin1Char(' ')
                + name.mid(m.capturedEnd())).simplified();
    }

    if (name.isEmpty()) return {};
    if (requireModShape) {
        // A miss is going to be said out loud, so the remainder has to read
        // as a mod name on its own: several title-cased words, or an acronym.
        if (!mod_match::looksLikeModName(name)) return {};
    } else if (mod_match::titleRun(name) != name) {
        // A hit-only caller may take a single word - "Wintersun" is a mod,
        // and whether it is installed is a question the modlist answers, not
        // a guess. It still has to be a name and not prose.
        return {};
    }

    // Entirely generic reads as an option of this mod rather than another one.
    bool anyReal = false;
    for (const QString &w : name.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (!genericPatchWord(w)) { anyReal = true; break; }
    if (!anyReal) return {};

    QStringList out{name};
    if (!acronym.isEmpty()) out << acronym;

    // A combined patch names two mods. The whole phrase leads, because "and"
    // sits inside plenty of single mod names (mod_match::isConnector), and the
    // halves follow so a caller can spot either one being installed.
    static const QRegularExpression kAnd(QStringLiteral("\\s+and\\s+"),
                                         QRegularExpression::CaseInsensitiveOption);
    if (name.contains(kAnd)) {
        for (const QString &part : name.split(kAnd, Qt::SkipEmptyParts)) {
            const QString p = part.trimmed();
            if (!p.isEmpty() && mod_match::looksLikeModName(p) && !out.contains(p))
                out << p;
        }
    }
    return out;
}


namespace {

// The negation marker, capturing the token: "(No BOS)", "No-BOS", "Non BOS",
// "without BOS". Word-bounded on both sides so "Nordic" never reads as a
// negation. The token itself is one word - a framework's short form - or a
// spelled-out name captured up to the closing bracket.
const QRegularExpression &negationRe()
{
    static const QRegularExpression re(
        QStringLiteral("\\b(?:no|non|without)[-\\s]+([A-Za-z][A-Za-z0-9 ]*?)"
                       "(?=\\s*[\\])\\.,]|\\s*$|\\s+[-\\x{2013}])"),
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

// Decoration a variant name carries that is not part of its identity:
// "[v1.2.2]"-style tags and whatever bracket pair the negation left empty.
QString stripDecoration(QString name)
{
    static const QRegularExpression kBracketTag(
        QStringLiteral("\\s*\\[[^\\]]*\\]"));
    static const QRegularExpression kEmptyParens(
        QStringLiteral("\\s*\\(\\s*\\)"));
    name.remove(kBracketTag);
    name.remove(kEmptyParens);
    return name.simplified();
}

} // namespace

QString negatedModIn(const QString &optionName)
{
    auto it = negationRe().globalMatch(optionName);
    while (it.hasNext()) {
        const auto m = it.next();
        // Longest resolvable tail first: "without Base Object Swapper"
        // captures the full phrase, but a capture like "BOS Patch" should
        // still find BOS - trim words off the right until something answers.
        QStringList words = m.captured(1).simplified()
                                .split(QLatin1Char(' '), Qt::SkipEmptyParts);
        while (!words.isEmpty()) {
            const QString full =
                mod_aliases::frameworkForToken(words.join(QLatin1Char(' ')));
            if (!full.isEmpty()) return full;
            words.removeLast();
        }
    }
    return {};
}

bool mentionIsNegated(const QString &label, const QString &token)
{
    if (label.isEmpty() || token.isEmpty()) return false;

    // Where the mod is mentioned. Whole word, so "BOS" does not fire inside
    // "BOSS", and the FIRST mention decides: a label that denies a mod and
    // then names it again is still denying it.
    const QRegularExpression at(
        QStringLiteral("\\b") + QRegularExpression::escape(token) + QStringLiteral("\\b"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = at.match(label);
    if (!m.hasMatch() || m.capturedStart() == 0) return false;

    // The three words in front of it, lower-cased, with the punctuation an
    // author puts between them dropped - "(No BOS)" and "No-BOS" both leave
    // "no" sitting right before the mention. The apostrophe stays, so
    // "don't" survives as one word.
    static const QRegularExpression kSplit(QStringLiteral("[^\\p{L}\\p{N}']+"));
    QStringList before = label.left(m.capturedStart())
                             .toLower()
                             .split(kSplit, Qt::SkipEmptyParts);
    while (before.size() > 3) before.removeFirst();
    if (before.isEmpty()) return false;

    static const QSet<QString> kDeny = {
        QStringLiteral("no"),      QStringLiteral("non"),
        QStringLiteral("without"), QStringLiteral("don't"),
        QStringLiteral("dont"),    QStringLiteral("doesn't"),
        QStringLiteral("doesnt"),  QStringLiteral("haven't"),
        QStringLiteral("havent"),  QStringLiteral("hasn't"),
        QStringLiteral("hasnt"),   QStringLiteral("not"),
        QStringLiteral("lack"),    QStringLiteral("lacks"),
        QStringLiteral("lacking"), QStringLiteral("missing"),
        QStringLiteral("sin"),     // es
        QStringLiteral("sans"),    // fr
        QStringLiteral("ohne"),    // de
        QStringLiteral("senza"),   // it
    };
    for (const QString &w : std::as_const(before))
        if (kDeny.contains(w)) return true;
    return false;
}

FrameworkVariantChoice
chooseFrameworkVariant(const QStringList &optionNames,
                       const QStringList &installedModNames)
{
    FrameworkVariantChoice out;

    // One negated option, one framework. A second pair for the same
    // framework means a shape this does not understand, and silence beats a
    // guess - the rule every pass in this file lives by.
    int     negIdx = -1;
    QString framework;
    for (int i = 0; i < optionNames.size(); ++i) {
        const QString f = negatedModIn(optionNames[i]);
        if (f.isEmpty()) continue;
        if (negIdx >= 0) return {};          // two negated options
        negIdx    = i;
        framework = f;
    }
    if (negIdx < 0) return {};

    // The positive sibling: same name once the marker and decoration are
    // gone. The marker is removed by matching it and cutting the capture.
    QString negBase = optionNames[negIdx];
    {
        const auto m = negationRe().match(negBase);
        if (m.hasMatch())
            negBase = negBase.left(m.capturedStart())
                    + negBase.mid(m.capturedEnd());
    }
    negBase = stripDecoration(negBase);
    if (negBase.isEmpty()) return {};

    for (int i = 0; i < optionNames.size(); ++i) {
        if (i == negIdx) continue;
        if (stripDecoration(optionNames[i])
                .compare(negBase, Qt::CaseInsensitive) == 0) {
            if (out.positiveIdx >= 0) return {};   // two positive siblings
            out.positiveIdx = i;
        }
    }
    if (out.positiveIdx < 0) return {};

    out.negativeIdx = negIdx;
    out.framework   = framework;
    out.installed   = !mod_match::installedUnderAnyName(
                           framework, installedModNames).isEmpty();
    out.pick        = out.installed ? out.positiveIdx : out.negativeIdx;
    return out;
}

EnbVariantChoice chooseEnbVariant(const QStringList &optionNames,
                                  bool enbPresent, bool enbKnown,
                                  bool particleLights)
{
    static const QString kEnb = QStringLiteral("ENB");
    static const QRegularExpression kMentions(
        QStringLiteral("\\bENB\\b"), QRegularExpression::CaseInsensitiveOption);

    EnbVariantChoice out;

    // Exactly one denial and exactly one plain mention. mentionIsNegated is
    // the same test the USSEP pair uses, so "No ENB light", "non-ENB" and
    // "without ENB" all land on the same side.
    for (int i = 0; i < optionNames.size(); ++i) {
        const QString &n = optionNames[i];
        if (!kMentions.match(n).hasMatch()) {
            // A third answer that is not about ENB at all - "Both", a
            // texture size, a performance variant - means this group asks
            // something wider than the two-way question, and picking one of
            // two halves of it would be a guess. An opt-out is not a third
            // answer, so it does not disqualify the pair.
            if (isOptOut(n)) continue;
            return {};
        }
        if (mentionIsNegated(n, kEnb)) {
            if (out.negativeIdx >= 0) return {};
            out.negativeIdx = i;
        } else {
            if (out.positiveIdx >= 0) return {};
            out.positiveIdx = i;
        }
    }
    if (out.positiveIdx < 0 || out.negativeIdx < 0) return {};

    // Which of the two questions this is. "Light" or "particle" anywhere in
    // either label makes it the mesh question; Lux writes it "ENB Light",
    // others "ENB particle lights".
    static const QRegularExpression kLight(
        QStringLiteral("\\b(?:light|lights|particle|particles)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    out.particleFlavour = kLight.match(optionNames[out.positiveIdx]).hasMatch()
                       || kLight.match(optionNames[out.negativeIdx]).hasMatch();

    if (out.particleFlavour) {
        // Community Shaders renders these without ENB, so it answers the
        // question on its own even when the game folder could not be read.
        if (enbPresent || particleLights) { out.pick = out.positiveIdx; return out; }
        if (enbKnown)                     { out.pick = out.negativeIdx; return out; }
        return out;                        // nothing installed that renders them,
                                           // and no idea about ENB: say nothing
    }

    // The plain question. Community Shaders is not ENB and deliberately does
    // not vote here.
    if (!enbKnown) return out;
    out.pick = enbPresent ? out.positiveIdx : out.negativeIdx;
    return out;
}

EngineOption engineOption(const QString &optionName)
{
    // Words that dress an engine name up without naming anything else:
    // "OpenMW version", "For MGE XE users", "OpenMW (Recommended)".
    static const QSet<QString> kFiller = {
        QStringLiteral("for"),       QStringLiteral("version"),
        QStringLiteral("versions"),  QStringLiteral("users"),
        QStringLiteral("user"),      QStringLiteral("only"),
        QStringLiteral("support"),   QStringLiteral("supported"),
        QStringLiteral("edition"),   QStringLiteral("and"),
        QStringLiteral("with"),      QStringLiteral("the"),
        QStringLiteral("recommended"), QStringLiteral("default"),
        QStringLiteral("compatible"),  QStringLiteral("compatibility"),
        QStringLiteral("use"),       QStringLiteral("using"),
    };
    static const QSet<QString> kOpenMw   = { QStringLiteral("openmw") };
    static const QSet<QString> kOriginal = { QStringLiteral("mge"),
                                             QStringLiteral("xe"),
                                             QStringLiteral("mgexe"),
                                             QStringLiteral("mwse"),
                                             QStringLiteral("mcp") };
    static const QRegularExpression kSplit(QStringLiteral("[^a-z0-9]+"));

    bool openMw = false, original = false, engine = false;
    for (const QString &w : optionName.toLower().split(kSplit, Qt::SkipEmptyParts)) {
        if (kFiller.contains(w)) continue;
        bool numeric = false;
        (void)w.toInt(&numeric);
        if (numeric) continue;                        // "OpenMW 0.49"
        if (kOpenMw.contains(w))   { openMw = true;   engine = true; continue; }
        if (kOriginal.contains(w)) { original = true; engine = true; continue; }
        if (w == QLatin1String("lua")) { engine = true; continue; }
        return EngineOption::None;                    // names something else
    }
    if (!engine) return EngineOption::None;
    if (openMw && !original) return EngineOption::OpenMW;
    if (original && !openMw) return EngineOption::Original;
    return EngineOption::Mixed;
}

} // namespace fomod
