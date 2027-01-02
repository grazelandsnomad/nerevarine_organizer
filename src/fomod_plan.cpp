#include "fomod_plan.h"

#include "enb_detect.h"
#include "fomod_choices.h"
#include "fomod_conditions.h"
#include "fomod_hint.h"
#include "fomod_types.h"
#include "game_dlc.h"
#include "mod_aliases.h"
#include "mod_match.h"
#include "nxmurl.h"
#include "target_language.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace fomod {
namespace {

// Does this option name the mod currently being installed?
//
// fomod::modNamedIn needs the WHOLE installed name present verbatim, and the
// name the window passes is the Nexus title, which routinely carries a
// platform badge the option labels do not: "Man Those Borders! (SSE)" against
// an option called "Man Those Borders! [ESP]". The whole-name match never
// fires, the mod is reported absent from the list it is being installed into,
// and the group's own main file gets recommended away in favour of None -
// which installs nothing at all. So the badge-stripped forms are tried too;
// mod_match::needlesFor already splits a name at " (" for exactly this.
bool namesInstallingMod(const QString &optionName, const QString &installing)
{
    if (installing.isEmpty() || optionName.isEmpty()) return false;
    // Through modNamedIn, not needleMatchesName: the latter wraps the needle
    // in \b...\b, and a name ending in punctuation ("Man Those Borders!")
    // can have no word boundary after it, so it never matches. modNamedIn's
    // (?![\w]) is the lookahead that copes.
    return !fomod::modNamedIn(optionName,
                              mod_match::needlesFor(installing)).isEmpty();
}


// One option of the plan, answering the calls the passes used to make on its
// button - so the passes moved over unchanged. setChecked keeps a radio
// group's rule: checking one unchecks the rest, the "None" radio included, and
// a radio is never unchecked directly (Qt refuses that for an exclusive group;
// another one gets picked instead).
class Option {
public:
    Option(GroupPlan *group, int index) : m_group(group), m_index(index) {}

    bool    isEnabled() const { return plan().enabled; }
    bool    isChecked() const { return plan().checked; }
    QString text() const      { return plan().text; }
    QString toolTip() const   { return plan().toolTip; }
    void setText(const QString &t)    { plan().text = t; }
    void setToolTip(const QString &t) { plan().toolTip = t; }
    void addNote(const QString &n)    { plan().notes << n; }

    void setChecked(bool on)
    {
        if (!m_group->exclusive) {
            plan().checked = on;
            return;
        }
        if (!on) return;
        for (OptionPlan &o : m_group->options) o.checked = false;
        m_group->noneChecked = false;
        plan().checked = true;
    }

private:
    OptionPlan &plan() const { return m_group->options[m_index]; }

    GroupPlan *m_group;
    int        m_index;
};

// What an option's own words say about other mods, worked out once for every
// pass that asks. Three passes used to re-derive the "(No BOS)" reading each
// on its own - one from the trimmed name, two from the raw one - where nothing
// kept them from drifting apart.
struct OptionFacts {
    // The mod a "(No X)" / "without X" option is WITHOUT, or "". Such an
    // option is about a variant pair (Pass H), never an option FOR X.
    QString           negatedMod;
    // The mods a patch option patches (Pass C) - none for a negated name:
    // "Foo - No BOS Patch" is a patch for Foo, for people without BOS.
    QStringList       patchTargets;
    QList<NexusModRef> cited;      // mod pages its description links (Pass E)
    QStringList       required;    // mods its description says it requires (Pass F)
    // Requirements naming the option itself. Only evidence when such a mod
    // is actually installed - see fomod_hint.h - so Pass F may say "present"
    // from these and must never warn from them.
    QStringList       requiredSelfNamed;
};

// "a", "a and b", "a, b and c", "a, b, c and 3 more": the files a note names,
// by file name - "F4SE\Plugins\RobCo_Patcher.dll" reads as RobCo_Patcher.dll.
QString fileList(const QStringList &paths)
{
    QStringList names;
    for (QString p : paths) {
        p.replace(QLatin1Char('\\'), QLatin1Char('/'));
        names << p.section(QLatin1Char('/'), -1);
    }
    names.removeDuplicates();
    if (names.size() > 4) {
        const qsizetype more = names.size() - 3;
        return names.mid(0, 3).join(QStringLiteral(", "))
             + QStringLiteral(" and %1 more").arg(more);
    }
    if (names.size() <= 1) return names.value(0);
    const QString last = names.takeLast();
    return names.join(QStringLiteral(", ")) + QStringLiteral(" and ") + last;
}

} // namespace

Plan planSelections(const QList<FomodStep> &steps, const PlanContext &ctx)
{
    // The installer's own defaults, as the buttons were born with them. A radio
    // group keeps the last default-on option, as Qt does when several are set
    // in turn.
    //
    // An option's type may depend on the setup - "Recommended when
    // 3DNPC_FO4.esp is active" - and is answered here, page by page: the
    // profile's files and the game's version from ctx, and the flags the
    // earlier pages raise with the options they start on, as a page's
    // conditions can only ask about the pages before it (fomod_conditions.h).
    Plan plan;
    plan.resize(steps.size());
    QList<QList<QList<TypeVerdict>>> verdicts;   // [si][gi][pi]
    verdicts.resize(steps.size());
    Facts conditionFacts{ctx.fileState, ctx.runtime.game, {}};
    for (int si = 0; si < steps.size(); ++si) {
        plan[si].resize(steps[si].groups.size());
        verdicts[si].resize(steps[si].groups.size());
        for (int gi = 0; gi < steps[si].groups.size(); ++gi) {
            const FomodGroup &group = steps[si].groups[gi];
            GroupPlan &gp = plan[si][gi];
            const bool selectExactlyOne = (group.type == "SelectExactlyOne");
            const bool selectAtMostOne  = (group.type == "SelectAtMostOne");
            gp.exclusive = selectExactlyOne || selectAtMostOne;
            gp.hasNone   = selectAtMostOne;
            const bool selectAll = (group.type == "SelectAll");

            bool firstSelectable = true;
            bool anyChecked = false;
            for (int pi = 0; pi < group.plugins.size(); ++pi) {
                const FomodPlugin &plugin = group.plugins[pi];
                const TypeVerdict verdict = resolveType(plugin, conditionFacts);
                verdicts[si][gi].append(verdict);
                const bool required    = (verdict.type == "Required");
                const bool notUsable   = (verdict.type == "NotUsable");
                const bool recommended = (verdict.type == "Recommended");

                OptionPlan o;
                o.text    = plugin.name;
                o.toolTip = plugin.description;
                o.enabled = !(required || notUsable);
                gp.options.append(o);

                bool defaultOn = required || recommended || selectAll;
                if (!defaultOn && !gp.exclusive && group.plugins.size() == 1)
                    defaultOn = true;   // lone SelectAny plugin = core component, default ON
                // Only SelectExactlyOne forces a pick; SelectAtMostOne may stay
                // on "none".
                if (selectExactlyOne && firstSelectable && !notUsable) {
                    defaultOn = true;   // at least one radio on
                    firstSelectable = false;
                }
                if (defaultOn) anyChecked = true;
                Option(&gp, pi).setChecked(defaultOn);
            }
            gp.noneChecked = gp.hasNone && !anyChecked;
        }
        // What this page raises with the options it starts on, for the pages
        // after it. A later page's flag of the same name wins, as it would
        // at install.
        for (int gi = 0; gi < steps[si].groups.size(); ++gi) {
            const FomodGroup &group = steps[si].groups[gi];
            for (int pi = 0; pi < group.plugins.size(); ++pi)
                if (plan[si][gi].options[pi].checked)
                    for (const FomodFlagValue &fv : group.plugins[pi].conditionFlags)
                        conditionFacts.flags.insert(fv.name, fv.value);
        }
    }

    // Where the installer stated a condition and this profile answered it.
    // An option whose verdict came from a file or the game's version; an
    // exclusive group that starts on such an option recommended, or on
    // "None" with every option so decided. The installer knows its own
    // options better than a name match does, so the name passes (B to H)
    // leave these alone - an exclusive group once ANY option in it is
    // decided - and a stored pick does not overrule them.
    const auto decidedOption = [&](int si, int gi, int pi) {
        return verdicts[si][gi][pi].fromFacts;
    };

    // A heading made out of an option: FOMOD has no separator, so authors
    // write one as an option called "INSTRUCTIONS" or "--- READ ME ---" with
    // nothing attached to it. Its prose is addressed to the reader, not a
    // description of files, so every pass that reads an option's words for
    // the mod it is for has to walk past it - and nothing it installs can be
    // installed for nothing, so there is no tick here worth correcting
    // either. Both halves count: an option called "Notice" that ships files
    // is an ordinary option with an odd name.
    const auto isNoticeRow = [&](int si, int gi, int pi) {
        const FomodPlugin &p = steps[si].groups[gi].plugins[pi];
        return fomod::isNoticeOption(p.name)
            && p.files.isEmpty() && p.folders.isEmpty();
    };
    QSet<quint64> decidedGroups;   // (si<<16)|gi: the group's start is the installer's answer
    QSet<quint64> touchedGroups;   // (si<<16)|gi: an exclusive group with a decided option
    for (int si = 0; si < steps.size(); ++si) {
        for (int gi = 0; gi < steps[si].groups.size(); ++gi) {
            const GroupPlan &gp = plan[si][gi];
            if (!gp.exclusive || gp.options.isEmpty()) continue;
            const quint64 groupKey = (quint64(si) << 16) | quint64(gi);
            bool anyDecided = false, allDecided = true;
            int  pick = -1;
            for (int pi = 0; pi < gp.options.size(); ++pi) {
                if (decidedOption(si, gi, pi)) anyDecided = true;
                else                           allDecided = false;
                if (gp.options[pi].checked) pick = pi;
            }
            if (!anyDecided) continue;
            touchedGroups.insert(groupKey);
            bool decided = gp.noneChecked && allDecided;
            if (pick >= 0) {
                const QString &type = verdicts[si][gi][pick].type;
                decided = decidedOption(si, gi, pick)
                       && (type == QLatin1String("Recommended")
                           || type == QLatin1String("Required"));
            }
            if (decided) decidedGroups.insert(groupKey);
        }
    }

    // The passes ask for options as they asked for buttons: [si][gi][pi], and
    // value(pi) for "that one, if it exists".
    std::vector<std::unique_ptr<Option>> owned;
    QList<QList<QList<Option *>>> buttons;
    buttons.resize(steps.size());
    for (int si = 0; si < steps.size(); ++si) {
        buttons[si].resize(steps[si].groups.size());
        for (int gi = 0; gi < steps[si].groups.size(); ++gi)
            for (int pi = 0; pi < plan[si][gi].options.size(); ++pi) {
                owned.push_back(std::make_unique<Option>(&plan[si][gi], pi));
                buttons[si][gi].append(owned.back().get());
            }
    }

    QList<QList<QList<OptionFacts>>> facts;
    facts.resize(steps.size());
    for (int si = 0; si < steps.size(); ++si) {
        facts[si].resize(steps[si].groups.size());
        for (int gi = 0; gi < steps[si].groups.size(); ++gi) {
            const FomodGroup &group = steps[si].groups[gi];
            for (const FomodPlugin &plugin : group.plugins) {
                OptionFacts f;
                const QString name = plugin.name.trimmed();
                f.negatedMod   = fomod::negatedModIn(name);
                f.patchTargets = f.negatedMod.isEmpty()
                    ? fomod::patchTargetsOf(name, group.name) : QStringList();
                f.cited        = fomod::citedMods(plugin.description);
                f.required     = fomod::requiredMods(plugin.description, plugin.name,
                                                     group.name, &f.requiredSelfNamed);
                facts[si][gi].append(f);
            }
        }
    }

    // Smart defaults per exclusive group:
    //   Pass A - OpenMW vs MGE XE: always pick OpenMW; prior choices do NOT
    //            override. Recorded in settledGroups so the prior-choices
    //            block skips them.
    //   Pass B - Yes/No groups that are about ANOTHER mod -> pick Yes (it is in
    //            the modlist) / No (it is not). Names expand to variants
    //            ("OAAB_Data" / "OAAB Data" / "OAAB"). The two halves need
    //            different evidence: a modlist hit proves the step names a mod,
    //            a miss proves nothing, so "No" additionally needs wording that
    //            asks about the user's setup (fomod::asksAboutAnotherMod). A
    //            question about this mod's own options gets no verdict at all.
    //            Annotation always shown; selection only changes with no stored
    //            prior.

    // What was picked last time, found in THIS installer - by name, so an
    // update that moved its options still gets the same picks (see
    // fomod_choices.h). The passes' "has a prior" test and the replay at the
    // end both read this one set.
    const QSet<quint64> priorKeys = fomod_choices::decode(steps, ctx.priorChoices);

    // Exclusive groups whose pick is a fact, not a preference, so a choice
    // stored from an earlier install must not put the old pick back: the
    // engine this manager runs (Pass A), the language it reads (A2), the
    // game's own runtime (A3), what the modlist holds (G, H), and what the
    // installer's own conditions answered (decidedGroups). Key: (si<<16)|gi.
    // Named for the first of them, OpenMW, until there were six.
    QSet<quint64> settledGroups = decidedGroups;
    // Checkbox plugins Pass C auto-recommends because the named mod is present.
    // Key: (si<<32)|(gi<<16)|pi. Prior-choices block ORs this in so a Recommended
    // checkbox isn't unticked just because an earlier install left it off.
    QSet<quint64> recommendedInstalledPlugins;
    // What the modlist passes found about each option they could name a mod
    // for: true when that mod is in the list, false when it is not. Recorded
    // for EXCLUSIVE groups too, which those passes only annotate, so the pass
    // below can move a radio that is sitting on the wrong answer.
    QHash<quint64, bool> namedPresence;
    // Ticks settled by what is in the modlist right now (Pass E and Pass F),
    // and by the engine this manager runs (the checkbox shape of Pass A),
    // same key, value = the tick that was forced. Whether a mod is installed
    // is a fact about this profile, not a preference, so a choice stored from
    // an earlier install of this same FOMOD must not put the old tick back:
    // the modlist it was made against is gone. The installer's own
    // conditions settle a checkbox the same way.
    QHash<quint64, bool> modlistSettledPlugins;
    for (int si = 0; si < steps.size(); ++si)
        for (int gi = 0; gi < steps[si].groups.size(); ++gi) {
            if (plan[si][gi].exclusive) continue;
            for (int pi = 0; pi < plan[si][gi].options.size(); ++pi)
                if (decidedOption(si, gi, pi) && plan[si][gi].options[pi].enabled)
                    modlistSettledPlugins.insert(fomod_choices::key(si, gi, pi),
                                                 plan[si][gi].options[pi].checked);
        }

    {
        // (si,gi) pairs with a stored selection. Pass B annotates but doesn't
        // change these.
        QSet<quint64> priorGroups;
        for (quint64 k : priorKeys) priorGroups.insert(k >> 16);

        // Search needles for the spellings a modlist actually uses. Shared
        // with the BAIN picker, which asks the same question of a folder
        // name - see mod_match.h.
        const auto needlesFor = &mod_match::needlesFor;

        // One wording for both shapes of engine question, radio and checkbox.
        const QString kOpenMwRecommended = QStringLiteral(
            " \u2705 Recommended \u2014 Nerevarine runs Morrowind through OpenMW.");

        // A footnote under an option; the wizard turns each into a grey label
        // directly beneath its button (FomodWizard::applyPlan).
        const auto addNoteUnder = [](Option *btn, const QString &text) {
            if (btn) btn->addNote(text);
        };
        // What a framework IS, one line each, for the five this wizard can
        // recognise. Hardcoded English like every other annotation here.
        // Anything unknown gets the state sentence only - never invented
        // prose.
        const auto blurbFor = [](const QString &fullName) -> QString {
            const QString n = fullName.toLower();
            if (n == QLatin1String("previs repair pack"))
                return QStringLiteral("rebuilds the game's precombined meshes "
                                      "and visibility data (performance and "
                                      "occlusion)");
            if (n == QLatin1String("base object swapper"))
                return QStringLiteral("a framework that swaps placed objects "
                                      "in the world at runtime");
            if (n == QLatin1String("container distribution framework"))
                return QStringLiteral("a framework that distributes items "
                                      "into the game's containers");
            if (n == QLatin1String("skypatcher"))
                return QStringLiteral("a framework that patches game records "
                                      "at load time");
            if (n == QLatin1String("baka framework"))
                return QStringLiteral("a scripting framework extending F4SE");
            return {};
        };

        for (int si = 0; si < steps.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                const quint64 groupKey = (quint64(si) << 16) | quint64(gi);

                const bool exclusive  = (group.type == QLatin1String("SelectExactlyOne") ||
                                          group.type == QLatin1String("SelectAtMostOne"));
                const bool isSelectAll = (group.type == QLatin1String("SelectAll"));
                if (isSelectAll) continue;  // all forced on

                if (exclusive) {
                    // Pass A: OpenMW vs MGE XE - prefer OpenMW.
                    {
                        int openMwIdx = -1, mgeIdx = -1;
                        for (int pi = 0; pi < group.plugins.size(); ++pi) {
                            const QString pn = group.plugins[pi].name.trimmed().toLower();
                            if (openMwIdx == -1 && pn.contains(QLatin1String("openmw")))
                                openMwIdx = pi;
                            if (mgeIdx == -1 && (pn.contains(QLatin1String("mge xe")) ||
                                                 pn.contains(QLatin1String("mg xe"))  ||
                                                 pn.contains(QLatin1String("mgxe"))   ||
                                                 pn.contains(QLatin1String("mge"))    ||
                                                 pn.contains(QLatin1String("mwse"))))
                                mgeIdx = pi;
                        }
                        if (openMwIdx != -1 && mgeIdx != -1) {
                            Option *btn = buttons[si][gi].value(openMwIdx);
                            if (btn && btn->isEnabled()) {
                                btn->setChecked(true);
                                btn->setText(btn->text() + kOpenMwRecommended);
                            }
                            settledGroups.insert(groupKey);
                            continue;  // skip Pass B for this group
                        }
                    }

                    // Pass A2: language groups - the modlist's own language,
                    // else English.
                    //
                    // "Another language" used to mean a list of Russian
                    // spellings, so 日本語 against English was not a language
                    // question as far as this pass could tell and the
                    // installer's own default - Japanese - was installed.
                    // fomod_hint reads the name's script instead.
                    //
                    // English was then the only answer this could give, and
                    // for a list whose mods are all Spanish translations it is
                    // the wrong one - and often not even on offer: Oblivion
                    // Interaction Icons lists CN, DE, ES, FR, JP, PL, RU and
                    // BR with no English at all, so the rule below could not
                    // fire and the page said nothing about any of them. The
                    // profile knows what language it translates into, so ask
                    // it first and keep English as the fallback.
                    {
                        int engIdx = -1, otherIdx = -1, mineIdx = -1;
                        int languages = 0;
                        for (int pi = 0; pi < group.plugins.size(); ++pi) {
                            const QString &optName = group.plugins[pi].name;
                            switch (fomod::classifyLanguageOption(optName)) {
                            case fomod::LanguageTag::English:
                                if (engIdx == -1) engIdx = pi;
                                ++languages;
                                break;
                            case fomod::LanguageTag::Other:
                                if (otherIdx == -1) otherIdx = pi;
                                ++languages;
                                break;
                            case fomod::LanguageTag::None:
                                break;
                            }
                            if (mineIdx == -1 && !ctx.targetLanguage.isEmpty()
                                && fomod::languageOptionToken(optName)
                                       == ctx.targetLanguage)
                                mineIdx = pi;
                        }
                        // Two language options at least, for the same reason
                        // the English rule wants both halves: one option named
                        // for a language is not a language question, and
                        // whatever else the group holds should decide it.
                        if (mineIdx != -1 && languages >= 2) {
                            Option *btn = buttons[si][gi].value(mineIdx);
                            if (btn && btn->isEnabled()) {
                                const QString lang =
                                    target_language::displayName(ctx.targetLanguage);
                                btn->setChecked(true);
                                btn->setText(btn->text()
                                    + QStringLiteral(" ✅ Recommended - ") + lang);
                                btn->addNote(
                                    QStringLiteral("Recommended because this modlist's "
                                                   "mods are in ") + lang
                                    + QStringLiteral(" (Settings → Translation "
                                                     "language)."));
                            }
                            settledGroups.insert(groupKey);
                            continue;  // skip Pass B for this group
                        }
                        // Both halves: an option named for a language decides
                        // nothing on its own, and English is only a
                        // recommendation when there is something to prefer it
                        // over.
                        if (engIdx != -1 && otherIdx != -1) {
                            Option *btn = buttons[si][gi].value(engIdx);
                            if (btn && btn->isEnabled()) {
                                btn->setChecked(true);
                                btn->setText(btn->text() +
                                    QStringLiteral(" ✅ Recommended - English"));
                            }
                            settledGroups.insert(groupKey);
                            continue;  // skip Pass B for this group
                        }
                    }

                    // Pass A3: game-runtime choices - an SKSE-plugin FOMOD
                    // offering its DLL per runtime ("SSE v1.6.629+
                    // ('Anniversary Edition')" vs "SSE v1.5.97 ('Special
                    // Edition')"), or a Fallout 4 one asking which build
                    // ("Next-Gen (1.10.984)" vs "Anniversary (1.11.x)").
                    // Which one is right is not a preference, it is a fact
                    // the manager already holds: the Skyrim profile, or the
                    // Fallout 4 executable. fomod::chooseRuntimeOption
                    // answers, and only for a group that offers runtimes at
                    // all, so a stray "AE" in an unrelated option name never
                    // draws a tick.
                    {
                        QStringList names;
                        names.reserve(group.plugins.size());
                        for (const FomodPlugin &p : group.plugins) names << p.name;
                        const auto choice = fomod::chooseRuntimeOption(
                            names, ctx.gameId, ctx.runtime.game);
                        // "None - install none of these" is the answer when
                        // the extender is absent. isOptOut is anchored and
                        // will not see it, and loosening that would weaken
                        // Pass G, so only the leading token is tested here.
                        int optOutIdx = -1;
                        for (int pi = 0; pi < names.size() && optOutIdx == -1; ++pi)
                            if (fomod::classifyRuntimeVariant(names[pi], ctx.gameId)
                                    == fomod::Runtime::None
                                && fomod::isOptOutLabel(
                                       names[pi].section(QLatin1Char('-'), 0, 0)))
                                optOutIdx = pi;
                        if (choice.offersRuntimes) {
                            // An extender plugin is worth nothing without the
                            // extender. Ask first, because "which build" is
                            // the wrong question when the answer is "none".
                            const bool haveExt = ctx.runtime.extenderPresent;
                            const QString ver = ctx.runtime.game.valid
                                ? ctx.runtime.game.shortString() : QString();

                            if (!haveExt && optOutIdx != -1) {
                                if (auto *btn = buttons[si][gi].value(optOutIdx);
                                    btn && btn->isEnabled())
                                    btn->setChecked(true);
                                for (int pi = 0; pi < names.size(); ++pi) {
                                    if (fomod::classifyRuntimeVariant(names[pi], ctx.gameId)
                                        == fomod::Runtime::None) continue;
                                    if (auto *b = buttons[si][gi].value(pi))
                                        addNoteUnder(b, QStringLiteral(
                                            "No script extender found in your "
                                            "game folder, so a plugin built for "
                                            "it would never load."));
                                }
                                settledGroups.insert(groupKey);
                                continue;
                            }
                            if (choice.pick != -1 && haveExt) {
                                Option *btn =
                                    buttons[si][gi].value(choice.pick);
                                if (btn && btn->isEnabled()) {
                                    btn->setChecked(true);
                                    btn->setText(btn->text() + QStringLiteral(
                                        " ✅ Recommended - matches "
                                        "your game version."));
                                    addNoteUnder(btn, ver.isEmpty()
                                        ? QStringLiteral(
                                            "Matches the script extender "
                                            "installed in your game folder.")
                                        : QStringLiteral(
                                            "Your game reports version %1, and "
                                            "a matching script extender is "
                                            "installed beside it.").arg(ver));
                                }
                                settledGroups.insert(groupKey);
                                continue;  // settled; skip Pass B
                            }
                        }
                    }

                    // The installer asked its own question here and the
                    // profile answered it: a name match has nothing to add.
                    if (touchedGroups.contains(groupKey)) continue;

                    // Pass B: Yes/No groups - check modlist presence.
                    int yesIdx = -1, noIdx = -1;
                    for (int pi = 0; pi < group.plugins.size(); ++pi) {
                        const QString pname = group.plugins[pi].name.trimmed().toLower();
                        if (yesIdx == -1 && pname == QLatin1String("yes")) yesIdx = pi;
                        if (noIdx  == -1 && pname == QLatin1String("no"))  noIdx  = pi;
                    }
                    if (yesIdx == -1 || noIdx == -1) continue;

                    Option *yesBtn = buttons[si][gi].value(yesIdx);
                    Option *noBtn  = buttons[si][gi].value(noIdx);
                    if (!yesBtn || !noBtn) continue;

                    // Needles from the group name + step/group context, matched
                    // against installed mod names. Short needles (< 8 chars) must
                    // match start-of-name to avoid false hits.
                    const QString context = step.name + QLatin1Char(' ') + group.name;
                    QStringList contextNeedles = needlesFor(group.name);
                    for (const QString &cn : needlesFor(context))
                        if (!contextNeedles.contains(cn)) contextNeedles << cn;
                    // And the STEP NAME on its own, which is where an installer
                    // usually puts the mod it is asking about. Helios names its
                    // step "True Storms" and heads the group "Do you use True
                    // Storms?"; needlesFor keeps a title run only until the
                    // first lower-case word, so the group name yields the whole
                    // question and the concatenation yields "True Storms Do" -
                    // neither matches anything, and the wizard recommended No
                    // on a list that has True Storms, while the option itself
                    // was already ticked "True Storms ✓" by the description
                    // pass. Two answers to one question, and the wrong one was
                    // the one that moved the radio button.
                    //
                    // Guarded by the same rule that keeps "Core" from matching
                    // "Core Impact Framework": a step called Main or Patches is
                    // the installer naming its own parts, not a mod.
                    if (!fomod::isGenericInstallerWord(step.name))
                        for (const QString &sn : needlesFor(step.name))
                            if (!contextNeedles.contains(sn)) contextNeedles << sn;

                    bool modPresent = false;
                    for (const QString &needle : std::as_const(contextNeedles)) {
                        for (const QString &modName : std::as_const(ctx.installedModNames)) {
                            if (mod_match::needleMatchesName(needle, modName)) {
                                modPresent = true; break;
                            }
                        }
                        if (modPresent) break;
                    }

                    const bool hasPrior = priorGroups.contains(groupKey);

                    if (modPresent) {
                        if (!hasPrior) yesBtn->setChecked(true);
                        yesBtn->setText(yesBtn->text() +
                            QStringLiteral(" \u2705 Recommended. The mod is currently present in the modlist."));
                    } else if (fomod::asksAboutAnotherMod(step.name, group.name)) {
                        if (!hasPrior) noBtn->setChecked(true);
                        noBtn->setText(noBtn->text() +
                            QStringLiteral(" \u2705 Recommended. This mod is not currently present in the modlist."));
                    }
                    // Nothing matched and the question never mentions the user's
                    // setup: it is one of this mod's own options, so leave the
                    // FOMOD's default alone and say nothing.

                } else {
                    // Pass A, checkbox shape. OAAB_Data asks its engine
                    // question as a SelectAtLeastOne pair of checkboxes -
                    // "OpenMW" and "MGE XE", both off - which the radio rule
                    // above never saw. Ticking both installs both: the OpenMW
                    // scripts and MWSE's Lua, which OpenMW never runs.
                    //
                    // Same answer as the radio case, settled per OPTION
                    // (modlistSettledPlugins) rather than per group, so a pick
                    // stored for another engine cannot come back while the
                    // user's other picks in a mixed group still do. Only names
                    // that are NOTHING but an engine take part
                    // (fomod::engineOption): a patch group offering "OpenMW
                    // Lua Helper Patch" beside "MWSE Magic Patch" is not an
                    // engine question.
                    QSet<int> engineOpts;   // Pass C must not look these up
                    {
                        QList<int> openMwIdx, originalIdx;
                        for (int pi = 0; pi < group.plugins.size(); ++pi) {
                            const auto e = fomod::engineOption(group.plugins[pi].name);
                            if (e == fomod::EngineOption::None) continue;
                            engineOpts.insert(pi);
                            if (e == fomod::EngineOption::OpenMW)        openMwIdx << pi;
                            else if (e == fomod::EngineOption::Original) originalIdx << pi;
                        }
                        for (int pi : std::as_const(openMwIdx)) {
                            Option *b = buttons[si][gi].value(pi);
                            if (!b || !b->isEnabled()) continue;
                            b->setChecked(true);
                            b->setText(b->text() + kOpenMwRecommended);
                            modlistSettledPlugins.insert(fomod_choices::key(si, gi, pi), true);
                        }
                        // SelectAtLeastOne has to keep one ticked: an option
                        // is only unticked while something else stays on.
                        const bool keepOne = group.type == QLatin1String("SelectAtLeastOne");
                        for (int pi : std::as_const(originalIdx)) {
                            Option *b = buttons[si][gi].value(pi);
                            if (!b || !b->isEnabled()) continue;
                            bool otherOn = false;
                            for (int o = 0; o < buttons[si][gi].size(); ++o)
                                if (o != pi && buttons[si][gi][o]->isChecked()
                                    && !originalIdx.contains(o))
                                    otherOn = true;
                            if (keepOne && !otherOn) continue;
                            b->setChecked(false);
                            modlistSettledPlugins.insert(fomod_choices::key(si, gi, pi), false);
                            addNoteUnder(b, QStringLiteral(
                                "For the original Morrowind.exe (MGE XE, MWSE, "
                                "Morrowind Code Patch). OpenMW runs none of them, "
                                "so this is unticked \u2014 tick it back only if "
                                "you also play without OpenMW."));
                        }
                    }

                    // Pass C: checkbox groups - match each plugin name against
                    // the modlist; auto-check + annotate on a hit.
                    //
                    // Absence used to say nothing here, on the grounds that an
                    // unchecked optional is clear enough. That holds only while
                    // the FOMOD ships its options OFF. Vehicle Overhaul
                    // Continued pre-ticks eighteen patches named after the mods
                    // they patch, so on a list holding none of them the silence
                    // installed all eighteen. A patch is also the one case this
                    // could not match even when the mod IS present, because the
                    // needle was the whole option name and "A Forest Patch"
                    // never matches a mod called "A Forest".
                    const bool hasPrior = priorGroups.contains(groupKey);
                    // Only SelectAny may be emptied. SelectAtLeastOne has to
                    // keep one, and deciding WHICH is not this pass's business.
                    const bool mayUntick = (group.type == QLatin1String("SelectAny"));
                    // The page can say these are patches where the option
                    // names do not. Civil War Questline Fixed AF has a step
                    // called "Open Civil War patch" holding a group called
                    // "Open Civil War", whose first option is just "Open
                    // Civil War" and carries a bare <type name="Recommended"/>
                    // with no condition at all, while its two siblings test
                    // for their mods properly. On a list without Open Civil
                    // War the page therefore opened with its patch ticked and
                    // nothing said, one screen after the wizard had answered
                    // the installer's own "I use no civil war overhaul".
                    //
                    // So when the heading says patch, an option named after a
                    // mod is a patch for that mod, and a missing mod may be
                    // said out loud exactly as a "<mod> Patch" option would.
                    //
                    // Narrow on purpose: the heading has to name THIS option's
                    // mod, not merely mention patches. "Optional patches" over
                    // a "2K Textures" row says nothing about a mod, and a
                    // wrong "not installed" costs more than a missing one.
                    static const QRegularExpression kPatchWord(
                        QStringLiteral("\\s*\\bpatch(es)?\\b\\s*"),
                        QRegularExpression::CaseInsensitiveOption);
                    const bool pageSaysPatch =
                        group.name.contains(QLatin1String("patch"), Qt::CaseInsensitive)
                        || steps[si].name.contains(QLatin1String("patch"),
                                                   Qt::CaseInsensitive);
                    const QString stepSubject =
                        QString(steps[si].name).remove(kPatchWord).trimmed();
                    const QString groupSubject =
                        QString(group.name).remove(kPatchWord).trimmed();
                    for (int pi = 0; pi < group.plugins.size(); ++pi) {
                        Option *btn = buttons[si][gi].value(pi);
                        if (!btn || !btn->isEnabled()) continue;

                        // An engine is never a mod in the modlist: "OpenMW"
                        // as a needle finds "OpenMW Quest Menu" and would
                        // announce that the mod is present.
                        if (engineOpts.contains(pi)) continue;
                        // Nor is a name worth matching where the installer's
                        // own condition already answered (Pass I).
                        if (decidedOption(si, gi, pi)) continue;

                        const QString pluginName = group.plugins[pi].name.trimmed();
                        if (pluginName.length() < 4) continue;
                        // "Core" is this installer's own core files, and the
                        // needle for a short name is anchored at the start,
                        // so it found "Core Impact Framework (CIF)" and
                        // announced that as the mod this option means.
                        if (fomod::isGenericInstallerWord(pluginName)) continue;

                        // A patch option names the mod it PATCHES, so ask about
                        // that instead of about the option's own name. Empty
                        // for everything that is not one, which leaves every
                        // ordinary option on the path below.
                        // "Foo - No BOS Patch" is a patch for Foo, for
                        // people WITHOUT BOS - not a patch for a mod called
                        // "Foo - No BOS". A negated name is Pass H territory
                        // in exclusive groups and silence everywhere else.
                        const QStringList &patchTargets = facts[si][gi][pi].patchTargets;

                        bool    pluginInstalled = false;
                        QString matchedMod;
                        if (!patchTargets.isEmpty()) {
                            // Any one candidate answering is enough: a combined
                            // patch offers both halves, and a mod with an
                            // acronym answers to either spelling.
                            for (const QString &target : patchTargets) {
                                matchedMod = mod_match::installedUnderAnyName(
                                    target, ctx.installedModNames);
                                if (!matchedMod.isEmpty()) { pluginInstalled = true; break; }
                            }
                        } else {
                        // The aliases first, which this said it did and did
                        // not: an option called "USSEP" never found a modlist
                        // row called "Unofficial Skyrim Special Edition
                        // Patch", though mod_aliases has carried that pair
                        // from the start. needlesFor does not expand aliases
                        // - installedUnderAnyName is the half that does.
                        matchedMod =
                            mod_match::installedUnderAnyName(pluginName, ctx.installedModNames);
                        pluginInstalled = !matchedMod.isEmpty();
                        // Then the name's own leading part, which aliases do
                        // not cover: "Ashfall - Survival Sim" answers to
                        // "Ashfall".
                        for (const QString &needle : needlesFor(pluginName)) {
                            if (pluginInstalled) break;
                            for (const QString &modName : std::as_const(ctx.installedModNames)) {
                                if (mod_match::needleMatchesName(needle, modName)) {
                                    pluginInstalled = true;
                                    matchedMod      = modName;
                                    break;
                                }
                            }
                        }
                        // And "<mod> Patch" where the GROUP never said these
                        // were patches - Tactical Valtheim calls its group
                        // "Optional Files" and offers a "Wintersun Patch" to
                        // a list that has Wintersun. A hit is a fact, so the
                        // name may be read for one; a miss off it stays
                        // silent, which is what the group's word is for.
                        if (!pluginInstalled)
                            for (const QString &t : fomod::patchTargetsInName(pluginName)) {
                                matchedMod = mod_match::installedUnderAnyName(
                                    t, ctx.installedModNames);
                                if (!matchedMod.isEmpty()) {
                                    pluginInstalled = true;
                                    break;
                                }
                            }
                        }

                        // On a page that calls itself patches, the option's
                        // own name is the mod it patches. Only a name that
                        // reads as a mod: "Core" and "2K Textures" are not
                        // missing mods, and looksLikeModName is what tells
                        // them apart.
                        QStringList named = patchTargets;
                        const bool pageIsForThisMod =
                            pageSaysPatch
                            // A negated name is Pass H's, never a missing mod.
                            && facts[si][gi][pi].negatedMod.isEmpty()
                            && (stepSubject.compare(pluginName, Qt::CaseInsensitive) == 0
                                || groupSubject.compare(pluginName, Qt::CaseInsensitive) == 0);
                        if (named.isEmpty() && pageIsForThisMod
                            && mod_match::looksLikeModName(pluginName))
                            named = {pluginName};

                        if (pluginInstalled) {
                            if (!hasPrior) btn->setChecked(true);
                            btn->setText(btn->text() +
                                QStringLiteral(" \u2705 Recommended. The mod is currently present in the modlist."));
                            recommendedInstalledPlugins.insert(
                                (quint64(si) << 32) | (quint64(gi) << 16) | quint64(pi));
                        } else if (!named.isEmpty()) {
                            // Say so whether or not it was ticked - "which of
                            // these do I have?" is the question the list is
                            // silently asking - but only change a tick the
                            // FOMOD made, never one the user already chose.
                            btn->setText(btn->text() +
                                QStringLiteral(" \u26a0\ufe0f %1 is not installed in this modlist.")
                                    .arg(named.first()));
                            const QString tip = btn->toolTip();
                            btn->setToolTip((tip.isEmpty() ? QString()
                                                           : tip + QStringLiteral("\n\n"))
                                + QStringLiteral("This patch is for %1, which is not in this "
                                                 "modlist, so its files would be installed for "
                                                 "nothing. Tick it back if you have that mod "
                                                 "outside the manager, or are about to add it.")
                                      .arg(named.first()));
                            if (mayUntick && !hasPrior && btn->isChecked())
                                btn->setChecked(false);
                        }
                    }
                }
            }
        }

        // Pass D: patch-hub auto-tick. SelectAny groups where every plugin's
        // <files> include an .omwscripts entry -> tick all by default. These are
        // patch-hub mods (Completionist Patch Hub) named after landmass mods the
        // user is unlikely to have all of; Pass C would leave the group empty,
        // installing only the root .omwscripts + an empty scripts/, and OpenMW
        // then fails loading the orphan script declarations. The .omwscripts are
        // tiny and harmless when their target isn't loaded, so over-installing is
        // safer. Skipped when prior choices cover the group so an untick survives.
        for (int si = 0; si < steps.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                if (group.type != QLatin1String("SelectAny")) continue;
                if (group.plugins.size() < 2)                continue;
                const quint64 groupKey = (quint64(si) << 16) | quint64(gi);
                if (priorGroups.contains(groupKey))          continue;

                bool patchHub = true;
                for (const FomodPlugin &plugin : group.plugins) {
                    bool hasOmw = false;
                    for (const FomodFile &f : plugin.files) {
                        if (f.source.endsWith(QLatin1String(".omwscripts"),
                                              Qt::CaseInsensitive)) {
                            hasOmw = true;
                            break;
                        }
                    }
                    if (!hasOmw) { patchHub = false; break; }
                }
                if (!patchHub) continue;

                for (int pi = 0; pi < group.plugins.size() &&
                                 pi < buttons[si][gi].size(); ++pi) {
                    Option *btn = buttons[si][gi][pi];
                    if (!btn || !btn->isEnabled()) continue;
                    if (btn->isChecked()) continue;  // already on (Pass C)
                    if (decidedOption(si, gi, pi)) continue;   // the installer's call
                    btn->setChecked(true);
                    btn->setText(btn->text() +
                        QStringLiteral(" \u2705 Patch hub - default ON. "
                                       "Untick if you don't want this patch."));
                }
            }
        }

        // Pass E: compatibility options for mods the user does not have.
        // An Addendum to Tamrielic Lore Data offers Ashfall-compatible meshes
        // and pre-ticks a Glass Glowset option; with neither mod installed,
        // both quietly deliver meshes nothing will load. The option
        // descriptions link the mod they are for, and a Nexus mod-page URL
        // names exactly one page, so this matches by id - no name guessing,
        // and options that cite nothing stay silent. See fomod_hint.h.
        //
        // The verdict decides the tick, in both directions. Leaving the
        // author's default ticked underneath "Glass Glowset is not installed
        // in this modlist" states a fact and then acts against it, and the
        // warning is worth nothing if the box below it still installs meshes
        // for a mod that is not there. What IS in the modlist is a fact this
        // manager owns, so it answers with it - and the tick stays live, for
        // a copy installed outside the manager or one arriving later.
        //
        // Only where a tick is independently settable, as in Pass F: in an
        // exclusive group unticking means picking something else, which is
        // not ours to decide, so those are annotated only.
        for (int si = 0; si < steps.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                const bool tickable = group.type == QLatin1String("SelectAny")
                                   || group.type == QLatin1String("SelectAtLeastOne");

                // Collect, per cited mod page, the options citing it - the
                // option names are what name the mod when the group does not.
                QHash<QString, QStringList> citers;
                QList<QList<NexusModRef>>   perPlugin;
                perPlugin.reserve(group.plugins.size());
                for (int pi = 0; pi < group.plugins.size(); ++pi) {
                    const FomodPlugin &plugin = group.plugins[pi];
                    // The Optimization Patches Collection's INSTRUCTIONS row
                    // ends its prose on the collection's own article and mod
                    // page, and reading those as the mod the option is for
                    // labelled it "INSTRUCTIONS is not installed in this
                    // modlist" (2026-12-27).
                    if (isNoticeRow(si, gi, pi)) {
                        perPlugin.append(QList<NexusModRef>{});
                        continue;
                    }
                    const QList<NexusModRef> &cited = facts[si][gi][pi].cited;
                    perPlugin.append(cited);
                    for (const NexusModRef &ref : cited) {
                        const QString key = ref.game.toLower() + u'/'
                                          + QString::number(ref.modId);
                        citers[key] << plugin.name;
                    }
                }

                for (int pi = 0; pi < group.plugins.size() &&
                                 pi < buttons[si][gi].size(); ++pi) {
                    const QList<NexusModRef> &cited = perPlugin[pi];
                    if (cited.isEmpty()) continue;   // no citation, no verdict

                    // A "(No BOS)" option routinely cites BOS's page - to say
                    // what it does WITHOUT. Vouching for it because the cited
                    // mod is installed recommends the wrong half of a variant
                    // pair, and unticking it because the mod is missing kills
                    // the one option made for that list. Not this pass's
                    // group either way: Pass H owns variant pairs, and a
                    // negated name elsewhere is safest left alone.
                    if (!facts[si][gi][pi].negatedMod.isEmpty())
                        continue;
                    // The installer's own condition answered this one.
                    if (decidedOption(si, gi, pi)) continue;

                    Option *btn = buttons[si][gi][pi];
                    if (!btn) continue;

                    // An option citing several mods is only a problem when it
                    // has none of them; one present mod is reason enough for
                    // the option to exist.
                    QString     present;
                    QString     presentRow;   // the modlist's own spelling, when found by name
                    QStringList missing;
                    for (const NexusModRef &ref : cited) {
                        const QString key = ref.game.toLower() + u'/'
                                          + QString::number(ref.modId);
                        const QString label =
                            fomod::missingModLabel(citers.value(key), group.name);
                        if (ctx.installedNexusKeys.contains(key)) {
                            present = label;
                            missing.clear();
                            break;
                        }
                        // The key set is built from rows that recorded a
                        // Nexus URL, so a mod installed from a hand-dropped
                        // archive is in the list and not in the keys, and
                        // was reported "not installed" over the user's own
                        // row (2026-12-30). The label is the best name this
                        // pass has for the cited mod; it is tried against the
                        // modlist the way Pass C tries an option's name,
                        // under Pass C's guard - the installer's own
                        // vocabulary ("Core", "Main Files") names nobody's
                        // mod - and anchored the same way.
                        if (label.length() >= 4 && !fomod::isGenericInstallerWord(label)) {
                            QString row = mod_match::installedUnderAnyName(
                                label, ctx.installedModNames);
                            for (const QString &needle : needlesFor(label)) {
                                if (!row.isEmpty()) break;
                                for (const QString &modName : std::as_const(ctx.installedModNames))
                                    if (mod_match::needleMatchesName(needle, modName)) {
                                        row = modName;
                                        break;
                                    }
                            }
                            if (!row.isEmpty()) {
                                present    = label;
                                presentRow = row;
                                missing.clear();
                                break;
                            }
                        }
                        missing << label;
                    }

                    // A Required or NotUsable plugin is disabled: the FOMOD
                    // itself has already settled that tick, and there is no
                    // choice here to correct.
                    const quint64 key = (quint64(si) << 32) | (quint64(gi) << 16)
                                      | quint64(pi);
                    const bool settle = tickable && btn->isEnabled();

                    // Pass C found this option's mod in the list by its name
                    // and said so on the row. A citation whose page no row
                    // recorded is then no evidence against it - the row is one
                    // installed without a Nexus URL - and the warning below
                    // would contradict the badge above it. Recorded as a
                    // presence so the pass that can move a radio knows.
                    if (recommendedInstalledPlugins.contains(key)) {
                        namedPresence.insert(key, true);
                        continue;
                    }
                    const QString tip = btn->toolTip();
                    auto addTip = [&](const QString &detail) {
                        btn->setToolTip((tip.isEmpty() ? QString()
                                                       : tip + QStringLiteral("\n\n"))
                                        + detail);
                    };

                    if (missing.isEmpty()) {
                        // Recorded even when this group is exclusive and
                        // nothing here may move it, so the pass that CAN move
                        // a radio knows which option the modlist answers.
                        namedPresence.insert(key, true);
                        if (settle) {
                            btn->setChecked(true);
                            modlistSettledPlugins.insert(key, true);
                        }
                        // Neither the options nor the group yielded a name
                        // worth printing, so say it without one - as the
                        // warning below does.
                        // Found by name rather than by page: say which row
                        // answered, since the row's spelling may not be the
                        // installer's ("Ashfall - Survival Sim" for "Ashfall").
                        const QString how =
                            (presentRow.isEmpty()
                             || presentRow.compare(present, Qt::CaseInsensitive) == 0)
                                ? QString()
                                : QStringLiteral(" (as \"%1\" in this modlist)").arg(presentRow);
                        const QString what = (present.isEmpty()
                            ? QStringLiteral("The mod this option is for")
                            : present) + how;
                        btn->setText(btn->text() + (present.isEmpty()
                            ? QStringLiteral(" ✅ the mod this is for is installed")
                            : QStringLiteral(" ✅ %1 ✓").arg(present)));
                        addTip(settle
                            ? QStringLiteral("%1 is installed, so this option has "
                                             "been ticked.").arg(what)
                            : QStringLiteral("%1 is installed, so this option "
                                             "will work.").arg(what));
                        continue;
                    }

                    missing.removeDuplicates();
                    missing.removeAll(QString());
                    namedPresence.insert(key, false);

                    btn->setText(btn->text() + (missing.isEmpty()
                        ? QStringLiteral(" ⚠️ Warning: this option is "
                                         "for another mod that is not installed "
                                         "in this modlist.")
                        : QStringLiteral(" ⚠️ Warning: %1 is not "
                                         "installed in this modlist.")
                              .arg(missing.join(QStringLiteral(", ")))));
                    if (!settle) continue;
                    btn->setChecked(false);
                    modlistSettledPlugins.insert(key, false);
                    addTip(QStringLiteral("Unticked because that mod is not in this "
                                          "modlist, so these files would be installed "
                                          "for nothing. Tick it back if you have the "
                                          "mod outside the manager, or are about to "
                                          "add it."));
                }
            }
        }

        // A visible one-line explanation under an option, for choices the
        // wizard makes FOR the user. The reasoning used to live only in
        // tooltips, which nobody hovers - and "PRP v81 Previs" explains
        // nothing to someone who has never heard of PRP. Grey and indented,
        // so it reads as a footnote to the row above it, not another option.
        // Pass G: exclusive groups whose options name alternative FRAMEWORKS.
        //
        // Producers of Skyrim asks how to inject its orc-stronghold blacksmith
        // goods - Don't Install / Container Distribution Framework /
        // SkyPatcher - and ships with a framework pre-selected. With neither
        // installed that writes config files nothing reads: no crash, no
        // error, the blacksmiths simply have no goods.
        //
        // Runs BEFORE Pass F so a requirement stated in a description still
        // has the last word on the same option.
        for (int si = 0; si < steps.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                if (group.type != QLatin1String("SelectExactlyOne")
                    && group.type != QLatin1String("SelectAtMostOne")) continue;
                // The installer's own conditions cover this group (Pass I).
                if (touchedGroups.contains((quint64(si) << 16) | quint64(gi))) continue;

                QStringList names;
                names.reserve(group.plugins.size());
                for (const FomodPlugin &p : group.plugins) names << p.name;

                const auto choice =
                    fomod::chooseFrameworkOption(names, ctx.installedModNames);
                if (choice.states.isEmpty()) continue;   // not a framework group

                using St = fomod::FrameworkChoice::State;
                for (int pi = 0; pi < names.size()
                                 && pi < buttons[si][gi].size(); ++pi) {
                    Option *btn = buttons[si][gi][pi];
                    if (!btn) continue;
                    // This installer's own content is not a missing
                    // dependency. Without this the mod being installed is
                    // reported absent from the list it is being installed
                    // into, which reads as a warning against every option
                    // that offers it (fomod_plan.h, installingModName).
                    if (namesInstallingMod(names[pi], ctx.installingModName))
                        continue;
                    const QString tip = btn->toolTip();
                    auto note = [&](const QString &label, const QString &detail) {
                        btn->setText(btn->text() + label);
                        btn->setToolTip((tip.isEmpty() ? QString() : tip + QStringLiteral("\n\n"))
                                        + detail);
                    };
                    // The resolved framework, spelled out, and what it is -
                    // visible under the row, because a tooltip is where an
                    // explanation goes to be missed, and "PRP" explains
                    // nothing on its own.
                    const QString full  = choice.fullNames.value(pi);
                    const QString blurb = blurbFor(full);
                    // Spelled out on its own when the option already says it,
                    // or when it is the modlist's longer spelling of the same
                    // name ("Alternate Start" found as "Alternate Start - Live
                    // Another Life"); "PRP = Previs Repair Pack" otherwise.
                    //
                    // The short side is the name the lookup actually matched
                    // on, NOT the label's first word. It was the first word
                    // until "I have USSEP" made the note read "I = Unofficial
                    // Skyrim Special Edition Patch": that slice was written
                    // for "PRP v81 Previs", where the acronym happens to lead
                    // the label, and nothing said it had to.
                    const QString shortName = choice.shortNames.value(pi);
                    const QString what =
                        full.isEmpty() ? QString()
                        : (names[pi].contains(full, Qt::CaseInsensitive)
                           || full.startsWith(names[pi].trimmed(), Qt::CaseInsensitive)
                           || shortName.isEmpty()
                           || shortName.compare(full, Qt::CaseInsensitive) == 0
                               ? full
                               : QStringLiteral("%1 = %2").arg(shortName, full))
                          + (blurb.isEmpty() ? QString()
                                             : QStringLiteral(" \u2014 %1").arg(blurb));

                    // Hardcoded English, like every other annotation in this
                    // file - only the dialog chrome goes through T().
                    if (choice.states[pi] == St::Installed) {
                        note(QStringLiteral(" \u2705"),
                             QStringLiteral("%1 is installed, so this option "
                                            "will work.").arg(names[pi]));
                        addNoteUnder(btn,
                            (what.isEmpty() ? QString() : what + QStringLiteral(". "))
                            + QStringLiteral("Installed in your mod list, so "
                                             "this option will use it."));
                    } else if (choice.states[pi] == St::Missing) {
                        note(QStringLiteral(" \u26A0\uFE0F not installed"),
                             QStringLiteral("%1 is not installed in this "
                                            "modlist. Choosing this writes "
                                            "configuration files nothing will "
                                            "read - no error, the feature "
                                            "simply does nothing.").arg(names[pi]));
                        addNoteUnder(btn,
                            (what.isEmpty() ? QString() : what + QStringLiteral(". "))
                            + QStringLiteral("Not in your mod list \u2014 pick "
                                             "this only if you plan to install "
                                             "it."));
                    } else if (choice.states[pi] == St::OptOut
                               && !choice.anyInstalled) {
                        note(QStringLiteral(" \u2705"),
                             QStringLiteral("None of the frameworks this offers "
                                            "is installed, so this is the only "
                                            "option that does what it says."));
                    } else if (choice.states[pi] == St::Baseline
                               && !choice.anyInstalled) {
                        // Not a resignation, unlike the opt-out above: the
                        // game's own data is a working choice, and the one the
                        // other options are alternatives TO.
                        note(QStringLiteral(" \u2705"),
                             QStringLiteral("This builds against the game's own "
                                            "files, which are always there. The "
                                            "mod the other option needs is not "
                                            "in this modlist, so this is the "
                                            "one that will work."));
                        addNoteUnder(btn,
                            QStringLiteral("The game's own built-in data \u2014 "
                                           "always present, needs no extra mod. "
                                           "The safe choice unless you install "
                                           "the framework the other option "
                                           "needs."));
                    }
                }

                if (choice.index >= 0 && choice.index < buttons[si][gi].size()) {
                    Option *pick = buttons[si][gi][choice.index];
                    if (pick && pick->isEnabled()) {
                        pick->setChecked(true);
                        // The "I DON'T have X" half of a have/don't-have
                        // pair, picked because X really is absent. It carries
                        // no state of its own - a negated option is never
                        // judged - so the badge is said here, where the pair
                        // is known.
                        if (!choice.absentName.isEmpty()) {
                            pick->setText(pick->text() + QStringLiteral(" ✅"));
                            addNoteUnder(pick,
                                QStringLiteral("%1 is not in your mod list, so this "
                                               "is the option that fits.")
                                    .arg(choice.absentName));
                        }
                        if (choice.brokeTie)
                            pick->setToolTip(pick->toolTip()
                                + QStringLiteral("\n\nMore than one of these "
                                    "frameworks is installed, so either would "
                                    "work. This one is picked because more mods "
                                    "depend on it, making it the more "
                                    "field-tested - not because the other is "
                                    "known to be less stable."));
                    }
                    // Settled by what is installed, not by preference, so the
                    // prior-choices block must not undo it.
                    settledGroups.insert((quint64(si) << 16) | quint64(gi));
                }

                // Nothing named here is installed, the group offers no way
                // out of its own, and the installer's pick is one of the
                // missing - a patch for 3DNPC on a list without 3DNPC. A
                // SelectAtMostOne group still has a way out: the wizard's own
                // "None" radio, which used to go unconsidered while the
                // missing pick stood under its own warning.
                GroupPlan &gp = plan[si][gi];
                if (choice.index < 0 && !choice.anyInstalled && gp.hasNone
                    && !gp.noneChecked) {
                    int cur = -1;
                    for (int pi = 0; pi < gp.options.size(); ++pi)
                        if (gp.options[pi].checked) cur = pi;
                    // ...unless the "missing" mod is the one being installed.
                    // A main-file group offers this very mod, which is of
                    // course not in the list yet; recommending None there
                    // means recommending an empty install.
                    if (cur >= 0 && choice.states.value(cur) == St::Missing
                        && !namesInstallingMod(names[cur], ctx.installingModName)) {
                        for (OptionPlan &o : gp.options) o.checked = false;
                        gp.noneChecked = true;
                        gp.noneBadge   = QStringLiteral(" \u2705 Recommended");
                        gp.noneToolTip = QStringLiteral(
                            "The installer's pick, %1, is for a mod that is not "
                            "in your mod list. Pick an option here only if you "
                            "are about to install its mod.").arg(names[cur]);
                        settledGroups.insert((quint64(si) << 16) | quint64(gi));
                    }
                }
            }
        }


        // Pass V: the vanilla variant, and the ones for mods you have.
        //
        // Two shapes of the same question, both of which the installer leaves
        // on nothing when it recommends nothing.
        //
        //   SelectAtMostOne  radios with no opt-out of their own, so the
        //                    wizard draws a "None" and the page opens on it.
        //   SelectAny        checkboxes, all clear.
        //
        // Either way a group shaped "which of these do you use?" ships its own
        // answer - the vanilla variant, built for a game with none of the
        // named mods - and leaving the page as the author left it installs
        // none of them. Lux step 1 (2026-12-20):
        //
        //   Lux optimized Pelts       Vanilla pelts / Vanilla pelts (parallax)
        //                             / PELTAPALOOZA Pelts / ... [AtMostOne]
        //   Lux optimized chandeliers Vanilla / SMIM / RCI / SD's  [SelectAny]
        //
        // Every option Optional, so both pages installed no optimized meshes
        // at all - dropping, quietly, the lighting work the mod is for. Pass G
        // cannot help: it needs an option it can identify as a mod, and
        // PELTAPALOOZA, RCI and SD's are in no alias table and no mod list.
        //
        // The checkbox shape takes more than the baseline, because it can:
        // Lux's own words on that page are "Pick one or all options based on
        // mods you're using", so every variant whose mod IS in the list is
        // ticked alongside it. SMIM is installed here, and the SMIM
        // chandeliers are as much the answer as the vanilla ones. A radio
        // group cannot hold both, so there this stands aside and lets the
        // rival's own pass decide.
        //
        // What makes this safe to act on is the word "Vanilla" itself. An
        // author ships a vanilla variant only when the group is asking which
        // version of someone else's asset you have; an optional extra is
        // named after itself, not after the base game.
        for (int si = 0; si < steps.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                const bool atMostOne = group.type == QLatin1String("SelectAtMostOne");
                const bool selectAny = group.type == QLatin1String("SelectAny");
                if (!atMostOne && !selectAny) continue;
                const quint64 groupKey = (quint64(si) << 16) | quint64(gi);
                if (touchedGroups.contains(groupKey)) continue;
                if (settledGroups.contains(groupKey)) continue;

                GroupPlan &gp = plan[si][gi];
                // Only a page the author left on nothing. A recommended or
                // required option is the author's answer and outranks this,
                // and a lone SelectAny plugin is already on as a core part.
                bool anyChecked = false;
                for (const OptionPlan &o : gp.options)
                    if (o.checked) anyChecked = true;
                if (anyChecked) continue;
                if (group.plugins.size() < 2) continue;

                // Asked from the MOD's side, not the option's. An option's own
                // needles are no use here: "PELTAPALOOZA Pelts" is one
                // Title-Case phrase, so its only needle is the whole phrase
                // and the lookup never tries "PELTAPALOOZA" by itself
                // (mod_match::needlesFor, the same limitation Pass M was
                // written around). Going the other way - does a mod in the
                // list name this option - gets it.
                const auto modBehind = [&](const QString &n) -> QString {
                    if (n.size() < 4 || fomod::isGenericInstallerWord(n)) return {};
                    const QString direct =
                        mod_match::installedUnderAnyName(n, ctx.installedModNames);
                    if (!direct.isEmpty()) return direct;
                    // The alias table reads the mod out of the label, which
                    // is the only thing that gets "SMIM chandeliers" to the
                    // row called "Static Mesh Improvement Mod - SMIM": the
                    // needles for either name never meet in the middle.
                    const QString alias = mod_aliases::knownModIn(n);
                    if (!alias.isEmpty()) {
                        const QString have =
                            mod_match::installedUnderAnyName(alias, ctx.installedModNames);
                        if (!have.isEmpty()) return have;
                    }
                    for (const QString &mod : std::as_const(ctx.installedModNames))
                        for (const QString &needle : mod_match::needlesFor(mod))
                            if (mod_match::needleMatchesName(needle, n)) return mod;
                    return {};
                };

                int        baselineIdx = -1;
                QList<int> haveRival;      // variants whose mod IS in the list
                QStringList haveRivalMod;  // the modlist's spelling, for the note
                for (int pi = 0; pi < group.plugins.size()
                                 && pi < gp.options.size(); ++pi) {
                    const QString n = group.plugins[pi].name.trimmed();
                    if (fomod::isVanillaBaseline(n)) {
                        if (baselineIdx < 0) baselineIdx = pi;
                        continue;
                    }
                    const QString mod = modBehind(n);
                    if (!mod.isEmpty()) { haveRival << pi; haveRivalMod << mod; }
                }
                // A group of nothing but vanilla variants is not a question
                // about other mods, so there is no reason to answer it.
                if (baselineIdx < 0) continue;
                // A radio can hold one answer, and with a rival installed that
                // answer is not ours to give.
                if (atMostOne && !haveRival.isEmpty()) continue;

                const QString why =
                    haveRival.isEmpty()
                        ? QStringLiteral(
                              "None of the other versions on this page is in your "
                              "mod list, so this is the one that fits your game. "
                              "Leaving the page untouched installs none of them.")
                        : QStringLiteral(
                              "The base game's own version, which this page needs "
                              "whatever else you use.");

                const auto take = [&](int pi, const QString &note) {
                    Option *btn = buttons[si][gi].value(pi);
                    if (btn && btn->isEnabled()) {
                        btn->setChecked(true);
                        btn->setText(btn->text() + QStringLiteral(" ✅ Recommended"));
                        addNoteUnder(btn, note);
                        return true;
                    }
                    if (!gp.options[pi].enabled) return false;
                    // Headless (the tests): the badge lives in the label and
                    // the note is the plan's own.
                    gp.options[pi].checked = true;
                    gp.options[pi].text += QStringLiteral(" ✅ Recommended");
                    gp.options[pi].notes << note;
                    return true;
                };

                if (atMostOne)
                    for (OptionPlan &o : gp.options) o.checked = false;
                bool took = take(baselineIdx, why);
                // Checkboxes only: every variant whose mod is in the list
                // belongs on too, which is what the page asks for.
                if (selectAny)
                    for (int k = 0; k < haveRival.size(); ++k)
                        took |= take(haveRival[k],
                                     QStringLiteral("%1 is in your mod list, so this "
                                                    "version applies as well.")
                                         .arg(haveRivalMod[k]));
                if (took) {
                    gp.noneChecked = false;
                    settledGroups.insert(groupKey);
                }
            }
        }

        // Pass M: a whole step about one other mod.
        //
        // Retextured Road Signs gives a page to each mod it also covers: a
        // step named "Wyrmstooth" offering "Wyrmstooth Clean", "Wyrmstooth
        // Weathered" and "None", then the same three for Granite Hill. Every
        // earlier pass was blind to it - "Wyrmstooth Clean" is a single
        // Title-Case phrase, so the needle for it is the whole phrase and the
        // lookup never tries "Wyrmstooth" by itself (mod_match::needlesFor).
        // The page sat unjudged on a list that has Wyrmstooth in it, and
        // would sit just as unjudged on one that does not, where picking a
        // variant installs road signs for a worldspace the user cannot reach.
        //
        // The subject comes from the author's layout, not from prose - see
        // fomod_hint::stepSubjectMod for what has to hold before a step name
        // counts as a mod.
        //
        // Runs after Pass G so a framework reading of the same group wins,
        // and before Pass F so a requirement stated in a description still
        // has the last word.
        for (int si = 0; si < steps.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                if (group.type != QLatin1String("SelectExactlyOne")
                    && group.type != QLatin1String("SelectAtMostOne")) continue;
                const quint64 groupKey = (quint64(si) << 16) | quint64(gi);
                // The installer's own conditions (Pass I), or a verdict an
                // earlier pass reached on better evidence.
                if (touchedGroups.contains(groupKey)) continue;
                if (settledGroups.contains(groupKey)) continue;

                QStringList names;
                names.reserve(group.plugins.size());
                for (const FomodPlugin &p : group.plugins) names << p.name;

                const QString subject = fomod::stepSubjectMod(step.name, names);
                if (subject.isEmpty()) continue;
                // This installer's own content is not another mod. Installing
                // "Foo" through a step named "Foo" must not report Foo absent
                // from the list it is going into (fomod_plan.h).
                if (namesInstallingMod(subject, ctx.installingModName))
                    continue;

                const QString have =
                    mod_match::installedUnderAnyName(subject, ctx.installedModNames);

                GroupPlan &gp = plan[si][gi];
                int noneIdx = -1, firstVariant = -1;
                for (int pi = 0; pi < names.size() && pi < gp.options.size(); ++pi) {
                    if (fomod::isNoneOption(names[pi].trimmed())) {
                        if (noneIdx < 0) noneIdx = pi;
                    } else if (firstVariant < 0) {
                        firstVariant = pi;
                    }
                }

                for (int pi = 0; pi < names.size()
                                 && pi < buttons[si][gi].size(); ++pi) {
                    Option *btn = buttons[si][gi][pi];
                    if (!btn || pi == noneIdx) continue;
                    const QString tip = btn->toolTip();
                    const QString detail =
                        have.isEmpty()
                            ? QStringLiteral("%1 is not in your mod list. This "
                                             "page only retextures that mod's "
                                             "own content, so picking it here "
                                             "installs files nothing will "
                                             "show.").arg(subject)
                            : QStringLiteral("%1 is installed, so this applies.")
                                  .arg(have);
                    btn->setText(btn->text()
                                 + (have.isEmpty()
                                        ? QStringLiteral(" ⚠️ not installed")
                                        : QStringLiteral(" ✅")));
                    btn->setToolTip((tip.isEmpty() ? QString()
                                                   : tip + QStringLiteral("\n\n"))
                                    + detail);
                    addNoteUnder(btn, have.isEmpty()
                        ? QStringLiteral("%1 is not in your mod list — pick "
                                         "this only if you plan to install it.")
                              .arg(subject)
                        : QStringLiteral("For %1, which is in your mod list.")
                              .arg(have));
                }

                if (have.isEmpty()) {
                    // Nothing to retexture: the way out is the answer.
                    if (noneIdx >= 0 && buttons[si][gi].value(noneIdx)
                        && buttons[si][gi][noneIdx]->isEnabled()) {
                        Option *none = buttons[si][gi][noneIdx];
                        none->setChecked(true);
                        none->setText(none->text()
                                      + QStringLiteral(" ✅ Recommended"));
                        addNoteUnder(none,
                            QStringLiteral("%1 is not in your mod list, so there "
                                           "is nothing on this page to install "
                                           "for.").arg(subject));
                        settledGroups.insert(groupKey);
                    } else if (gp.hasNone && !gp.noneChecked) {
                        for (OptionPlan &o : gp.options) o.checked = false;
                        gp.noneChecked = true;
                        gp.noneBadge   = QStringLiteral(" ✅ Recommended");
                        gp.noneToolTip = QStringLiteral(
                            "%1 is not in your mod list, so there is nothing on "
                            "this page to install for.").arg(subject);
                        settledGroups.insert(groupKey);
                    }
                } else {
                    // The mod IS there, so "None" is the wrong answer even
                    // when the installer left the page on it. Which variant
                    // is a matter of taste, so the installer's own default
                    // stands and only an empty or opted-out page is moved.
                    bool variantOn = false;
                    for (int pi = 0; pi < gp.options.size(); ++pi)
                        if (pi != noneIdx && gp.options[pi].checked) variantOn = true;
                    if (!variantOn && firstVariant >= 0
                        && buttons[si][gi].value(firstVariant)
                        && buttons[si][gi][firstVariant]->isEnabled()) {
                        buttons[si][gi][firstVariant]->setChecked(true);
                        gp.noneChecked = false;
                    }
                    settledGroups.insert(groupKey);
                }
            }
        }


        // Pass H: one mod, offered with and without a framework.
        //
        // Vehicle Overhaul Continued opens on "Vehicle Overhaul Continued"
        // vs "Vehicle Overhaul Continued (No BOS) [v1.2.2]", defaulting to
        // the No-BOS half - which on a list that HAS Base Object Swapper
        // silently gives up every swap the framework would drive. Worse,
        // Pass G briefly made it so: its mentioned-word lookup identified
        // the "(No BOS)" option AS Base Object Swapper and green-ticked the
        // wrong half, which is why chooseFrameworkOption now refuses negated
        // names outright. The marker is the evidence (fomod_hint.h), and the
        // modlist answers which half works.
        for (int si = 0; si < steps.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                if (group.type != QLatin1String("SelectExactlyOne")
                    && group.type != QLatin1String("SelectAtMostOne")) continue;
                // The installer's own conditions cover this group (Pass I).
                if (touchedGroups.contains((quint64(si) << 16) | quint64(gi))) continue;

                QStringList names;
                names.reserve(group.plugins.size());
                for (const FomodPlugin &p : group.plugins) names << p.name;

                const auto v =
                    fomod::chooseFrameworkVariant(names, ctx.installedModNames);
                if (v.pick < 0 || v.pick >= buttons[si][gi].size()) continue;

                const auto annotate = [&](int pi, const QString &label,
                                          const QString &detail) {
                    Option *btn = buttons[si][gi].value(pi);
                    if (!btn) return;
                    if (!label.isEmpty()) btn->setText(btn->text() + label);
                    const QString tip = btn->toolTip();
                    btn->setToolTip((tip.isEmpty() ? QString()
                                                   : tip + QStringLiteral("\n\n"))
                                    + detail);
                };
                const QString hBlurb = blurbFor(v.framework);
                const QString hWhat = v.framework
                    + (hBlurb.isEmpty() ? QString()
                                        : QStringLiteral(" \u2014 %1").arg(hBlurb));
                if (v.installed) {
                    annotate(v.positiveIdx,
                             QStringLiteral(" \u2705 uses %1, which is installed")
                                 .arg(v.framework),
                             QStringLiteral("%1 is in this modlist, so the "
                                            "variant built on it is the one "
                                            "that does everything the mod "
                                            "promises.").arg(v.framework));
                    addNoteUnder(buttons[si][gi].value(v.positiveIdx),
                        QStringLiteral("Uses %1. Installed in your mod list, "
                                       "so this variant does everything the "
                                       "mod promises.").arg(hWhat));
                    annotate(v.negativeIdx, QString(),
                             QStringLiteral("This variant is for lists WITHOUT "
                                            "%1 - which you have installed. "
                                            "The recommended option above "
                                            "actually uses it.").arg(v.framework));
                    addNoteUnder(buttons[si][gi].value(v.negativeIdx),
                        QStringLiteral("For lists without %1 \u2014 which you "
                                       "have, so the other variant is the "
                                       "better fit.").arg(v.framework));
                } else {
                    annotate(v.negativeIdx,
                             QStringLiteral(" \u2705 works without %1")
                                 .arg(v.framework),
                             QStringLiteral("%1 is not in this modlist, and "
                                            "this variant exists for exactly "
                                            "that. The other option would "
                                            "install swaps nothing ever "
                                            "triggers.").arg(v.framework));
                    addNoteUnder(buttons[si][gi].value(v.negativeIdx),
                        QStringLiteral("Works without %1, which is not in "
                                       "your mod list \u2014 the right pick "
                                       "for this list.").arg(v.framework));
                    annotate(v.positiveIdx,
                             QStringLiteral(" \u26a0\ufe0f needs %1")
                                 .arg(v.framework),
                             QStringLiteral("%1 is not installed in this "
                                            "modlist, so this variant's extra "
                                            "content would silently never "
                                            "fire.").arg(v.framework));
                    addNoteUnder(buttons[si][gi].value(v.positiveIdx),
                        QStringLiteral("Needs %1. Not in your mod list \u2014 "
                                       "its extra content would silently "
                                       "never fire.").arg(hWhat));
                }

                Option *pick = buttons[si][gi].value(v.pick);
                if (pick && pick->isEnabled()) pick->setChecked(true);
                // Settled by what is installed, not by preference - the same
                // doctrine as Pass F - so the prior-choices block must not
                // undo it.
                settledGroups.insert((quint64(si) << 16) | quint64(gi));
            }
        }

        // Pass J: "(ENB Light)" against "(No ENB light)".
        //
        // Shaped like Pass H and separate from it for two reasons. The fact
        // lives BESIDE the game's exe, where nothing else in this file can
        // look - a modlist does not list ENB and fomod_facts answers for Data
        // paths only. And the word means two different things: see
        // chooseEnbVariant, which is where that is decided.
        //
        // Runs after G and H and honours what they settled, so a group one of
        // them already owns is left alone.
        {
            const bool csInstalled =
                !mod_match::installedUnderAnyName(QStringLiteral("Community Shaders"),
                                                  ctx.installedModNames).isEmpty()
                || !mod_match::installedUnderAnyName(QStringLiteral("Light Limit Fix"),
                                                     ctx.installedModNames).isEmpty();

            for (int si = 0; si < steps.size() && si < buttons.size(); ++si) {
                const FomodStep &step = steps[si];
                for (int gi = 0; gi < step.groups.size() && gi < buttons[si].size(); ++gi) {
                    const FomodGroup &group = step.groups[gi];
                    if (group.type != QLatin1String("SelectExactlyOne")
                        && group.type != QLatin1String("SelectAtMostOne")) continue;
                    const quint64 gkey = (quint64(si) << 16) | quint64(gi);
                    if (settledGroups.contains(gkey) || touchedGroups.contains(gkey))
                        continue;

                    QStringList names;
                    for (const FomodPlugin &p : group.plugins) names << p.name.trimmed();
                    const auto v = fomod::chooseEnbVariant(
                        names,
                        ctx.enb == enb_detect::State::Present,
                        ctx.enb != enb_detect::State::Unknown,
                        csInstalled);
                    if (v.pick < 0) continue;

                    Option *enbBtn = buttons[si][gi].value(v.positiveIdx);
                    Option *noBtn  = buttons[si][gi].value(v.negativeIdx);
                    if (!enbBtn || !noBtn) continue;

                    // Say WHY, every time. The particle-light answer looks
                    // wrong at a glance - it recommends the ENB option to
                    // somebody who has no ENB - so the reason has to be on
                    // screen or it reads as a bug.
                    if (v.pick == v.positiveIdx) {
                        const QString why =
                            ctx.enb == enb_detect::State::Present
                                ? QStringLiteral("ENB is installed beside your game.")
                                : QStringLiteral("Community Shaders renders these "
                                                 "particle lights, so this is the one "
                                                 "that fits even without ENB.");
                        enbBtn->setText(enbBtn->text() + QStringLiteral(" ✅"));
                        addNoteUnder(enbBtn, why);
                        addNoteUnder(noBtn,
                            QStringLiteral("For setups that cannot render them "
                                           "— yours can, so the other option "
                                           "keeps the lighting."));
                    } else {
                        noBtn->setText(noBtn->text() + QStringLiteral(" ✅"));
                        addNoteUnder(noBtn,
                            v.particleFlavour
                                ? QStringLiteral("No ENB here, and nothing else that "
                                                 "renders particle lights, so the ENB "
                                                 "build's lights would never show.")
                                : QStringLiteral("No ENB beside your game, so the ENB "
                                                 "build is tuned for something you do "
                                                 "not run."));
                        addNoteUnder(enbBtn,
                            QStringLiteral("Needs ENB, which is not installed beside "
                                           "your game."));
                    }

                    Option *pick = buttons[si][gi].value(v.pick);
                    if (pick && pick->isEnabled()) pick->setChecked(true);
                    settledGroups.insert(gkey);
                }
            }
        }

        // Pass F: options whose description names a mod they REQUIRE.
        //
        // Grand Solitude's "SMIM Rotor" ships ticked and reads "Required
        // Static Mesh Improvement Mod - SMIM by Brumbek". With SMIM absent
        // that installs a mesh nothing loads correctly, and no URL is cited
        // so Pass E cannot see it. fomod::requiredMods reads the prose, and
        // only when what follows the keyword is shaped like a mod name - see
        // fomod_hint.h for the three corpus sentences that must stay quiet.
        //
        // This decides the tick in BOTH directions and overrides a stored
        // prior choice, unlike the passes above. Whether the required mod is
        // in the list right now is a fact about the modlist, not a
        // preference, and the same argument settles the Skyrim runtime pass.
        for (int si = 0; si < steps.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                // Only where a tick is independently settable. In an
                // exclusive group unticking means picking something else,
                // which is not ours to decide, so those are annotated only.
                const bool tickable = group.type == QLatin1String("SelectAny")
                                   || group.type == QLatin1String("SelectAtLeastOne");

                for (int pi = 0; pi < group.plugins.size() &&
                                 pi < buttons[si][gi].size(); ++pi) {
                    // Same negation guard as Pass E: a "(No X)" option that
                    // mentions X in its prose is not an option FOR X.
                    if (!facts[si][gi][pi].negatedMod.isEmpty())
                        continue;
                    // The installer's own condition answered this one: its
                    // file says more than a name read out of the prose.
                    if (decidedOption(si, gi, pi)) continue;
                    // A heading is addressed to the reader: the Optimization
                    // Patches Collection's "YOU NEED TO HAVE THE ORIGINAL
                    // MOD(S) ACTIVATED" is a sentence about the page, and
                    // reading a requirement out of it asks the modlist for a
                    // mod called "TO HAVE THE ORIGINAL MOD(S".
                    if (isNoticeRow(si, gi, pi)) continue;

                    // A requirement that names the option itself is only
                    // evidence when that mod is on the list, so it is tried
                    // second and, below, may only ever say "present".
                    const QStringList &stated = facts[si][gi][pi].required;
                    const QStringList &selfNamed =
                        facts[si][gi][pi].requiredSelfNamed;
                    const bool selfOnly = stated.isEmpty();
                    const QStringList &allNeeded = selfOnly ? selfNamed : stated;
                    if (allNeeded.isEmpty()) continue;

                    // One of the game's own add-ons is never a row in the
                    // modlist, so "not installed in this modlist" is wrong
                    // about it whatever the sentence says - and here the
                    // sentence is read badly: Old World Radio's "THIS OPTION
                    // REQUIRES THE CONTRAPTIONS WORKSHOP DLC INSTALLED" came
                    // out as a mod called "CONTRAPTIONS WORKSHOP DLC
                    // INSTALLED", warned about underneath the add-on pass's
                    // own "✅ Contraptions Workshop ✓" on a machine that has
                    // it (2026-12-27). The Data folder answers this, so Pass
                    // J is left to it - in both directions, since a missing
                    // add-on is exactly what Pass J warns about.
                    QStringList needed;
                    for (const QString &cand : allNeeded)
                        if (game_dlc::namedIn(cand, group.plugins[pi].description,
                                              ctx.gameId).isEmpty())
                            needed << cand;
                    if (needed.isEmpty()) continue;

                    // Widen by the scene's acronyms, so "SMIM" finds a mod
                    // installed as "Static Mesh Improvement Mod" and back.
                    bool present = false;
                    QString firstName;
                    // The name that actually matched, which is not
                    // necessarily the first candidate: Legionary's Standalone
                    // option requires XPMSSE and named a second mod, and the
                    // label said "XPMSSE ✓" on the strength of the other
                    // one's match.
                    QString matchedName;
                    for (const QString &cand : mod_aliases::expand(needed)) {
                        if (firstName.isEmpty()) firstName = cand;
                        for (const QString &needle : needlesFor(cand)) {
                            for (const QString &modName : std::as_const(ctx.installedModNames))
                                if (mod_match::needleMatchesName(needle, modName)) {
                                    present = true;
                                    matchedName = cand;
                                    break;
                                }
                            if (present) break;
                        }
                        if (present) break;
                    }
                    // Silence, not a warning, when the only candidate named
                    // the option itself and is not installed: that is the
                    // installer describing its own files.
                    if (selfOnly && !present) continue;
                    if (present) firstName = matchedName;

                    Option *btn = buttons[si][gi][pi];
                    if (!btn || !btn->isEnabled()) continue;

                    // Pass G may already have said this: an option the
                    // modlist identified wears its ✅ or ⚠️ from there, and the
                    // same verdict a second time adds a second badge and
                    // nothing else. A DIFFERENT verdict still goes on - an
                    // installed mod's option can need some other mod.
                    {
                        const QString already = btn->text();
                        if (present && already.contains(QStringLiteral("✅"))) continue;
                        if (!present && already.contains(QStringLiteral("⚠"))) continue;
                    }

                    const quint64 key = (quint64(si) << 32) | (quint64(gi) << 16)
                                      | quint64(pi);
                    if (tickable) modlistSettledPlugins.insert(key, present);

                    // Short on the label, full sentence in the tooltip. The
                    // long form ran off the end of the dialog and buried the
                    // option's own name, which is what the user is reading.
                    const QString tip = btn->toolTip();
                    if (present) {
                        if (tickable) btn->setChecked(true);
                        btn->setText(btn->text()
                            + QStringLiteral(" \u2705 %1 \u2713").arg(firstName));
                        btn->setToolTip(
                            (tip.isEmpty() ? QString() : tip + QStringLiteral("\n\n"))
                            + QStringLiteral("%1 is installed, so this option works.")
                                  .arg(firstName));
                    } else {
                        // Warn, but do NOT untick an option an earlier pass
                        // recommended on modlist evidence. A requirement read
                        // out of prose is the weaker of the two, and it is
                        // read badly: requiredMods takes the FIRST name in
                        // the sentence and drops the rest, so the Lux
                        // Patchhub's "Requires ENB or Parallax shaderfix and
                        // Better Dynamic Snow V2 or Simplicity of snow"
                        // reduces to ["ENB"] alone (measured 2026-12-20).
                        // Absent ENB, that unticked the Lux Orbis option on a
                        // list that HAS Lux Orbis, leaving a box labelled
                        // "✅ Recommended. The mod is currently present in the
                        // modlist. ⚠️ needs ENB" and cleared - a label that
                        // contradicts itself, and nothing for a user clicking
                        // Next to act on. The alternatives the sentence
                        // offered were never even looked for.
                        const bool wasRecommended =
                            recommendedInstalledPlugins.contains(key);
                        if (tickable && !wasRecommended) btn->setChecked(false);
                        btn->setText(btn->text()
                            + QStringLiteral(" \u26A0\uFE0F needs %1").arg(firstName));
                        btn->setToolTip(
                            (tip.isEmpty() ? QString() : tip + QStringLiteral("\n\n"))
                            + (wasRecommended
                                   ? QStringLiteral("This option names %1, which is not "
                                                    "in this modlist. It is left ticked "
                                                    "because the mod it is for IS "
                                                    "installed, and the requirement may "
                                                    "list alternatives this cannot read.")
                                         .arg(firstName)
                                   : QStringLiteral("This option requires %1, which is "
                                                    "not installed in this modlist, so "
                                                    "it has been unticked.")
                                         .arg(firstName)));
                    }
                }
            }
        }

        // Pass X: in an exclusive group, take the one the modlist answers.
        //
        // The modlist passes annotate exclusive groups and never move them,
        // on the reasoning that unticking one radio means picking another and
        // that is not ours to decide. Right about unticking, wrong about the
        // case where the group has already told us the answer.
        //
        // High Quality Ivy, step 1, group "Stonewalls" (2026-12-20): twelve
        // radios - Vanilla, Vanilla parallax, six Nordic Stonewalls variants,
        // High Poly Project Stonewalls, Renthal 3D, two Wizkid. Exactly one
        // was marked "High Poly Project Stonewalls ✓" and every other named
        // one "Warning: ... is not installed in this modlist" - and the dot
        // stayed on Vanilla, so the installer was about to lay vanilla
        // stonewalls over a High Poly Project install.
        //
        // Moved only when the answer is unambiguous AND what is selected is
        // not one: exactly one option names a mod that is installed, and the
        // current pick is either the base game's own version or an option
        // whose mod was found missing. A choice between two installed mods
        // stays the user's, and so does any option we could not name.
        for (int si = 0; si < steps.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                if (group.type != QLatin1String("SelectExactlyOne")
                    && group.type != QLatin1String("SelectAtMostOne")) continue;
                const quint64 groupKey = (quint64(si) << 16) | quint64(gi);
                if (touchedGroups.contains(groupKey)) continue;
                if (settledGroups.contains(groupKey)) continue;

                GroupPlan  &gp = plan[si][gi];
                const auto  at = [&](int pi) {
                    return (quint64(si) << 32) | (quint64(gi) << 16) | quint64(pi);
                };
                int present = -1, presentCount = 0, current = -1;
                for (int pi = 0; pi < gp.options.size(); ++pi) {
                    if (gp.options[pi].checked) current = pi;
                    const auto it = namedPresence.constFind(at(pi));
                    if (it != namedPresence.constEnd() && it.value()) {
                        if (presentCount == 0) present = pi;
                        ++presentCount;
                    }
                }
                if (presentCount != 1 || present < 0 || present == current) continue;
                if (!gp.options[present].enabled) continue;

                bool currentIsWrong = current < 0;
                if (current >= 0) {
                    if (fomod::isVanillaBaseline(group.plugins.value(current).name))
                        currentIsWrong = true;
                    const auto it = namedPresence.constFind(at(current));
                    if (it != namedPresence.constEnd() && !it.value())
                        currentIsWrong = true;
                }
                if (!currentIsWrong) continue;

                const QString note =
                    current >= 0
                        ? QStringLiteral("The only version on this page for a mod you "
                                         "have. The installer was on %1, which does "
                                         "not match your setup.")
                              .arg(group.plugins.value(current).name.trimmed())
                        : QStringLiteral("The only version on this page for a mod you "
                                         "have.");
                Option *btn = buttons[si][gi].value(present);
                if (btn && btn->isEnabled()) {
                    btn->setChecked(true);
                    addNoteUnder(btn, note);
                } else {
                    for (OptionPlan &o : gp.options) o.checked = false;
                    gp.options[present].checked = true;
                    gp.options[present].notes << note;
                }
                gp.noneChecked = false;
                settledGroups.insert(groupKey);
            }
        }

        // Pass I: the installer's own conditions, said out loud.
        //
        // Necessity NG-AE's Bunker Hill fix comes in three versions, each
        // recommended when its mod's plugin is active. On a list with none of
        // them the defaults above start the group on "None" - right, and
        // silent: the options look as available as ever, and nothing says
        // why the wizard set the installer's usual pick aside. So:
        //   - an option they recommend, and that is picked, wears the tick,
        //     with what it was recommended for under it;
        //   - one they hold back for a file this profile lacks names the
        //     file - under it in a radio group, where it is one of a few, in
        //     its tooltip in a checkbox list, where a line under every patch
        //     would bury the page;
        //   - a group they leave on "None" says that is the recommendation.
        // An option a fact pass already ticked (A3's runtime) keeps its words.
        for (int si = 0; si < steps.size(); ++si) {
            for (int gi = 0; gi < steps[si].groups.size(); ++gi) {
                GroupPlan &gp = plan[si][gi];
                for (int pi = 0; pi < gp.options.size(); ++pi) {
                    const TypeVerdict &v = verdicts[si][gi][pi];
                    if (!v.fromFacts) continue;
                    OptionPlan &o = gp.options[pi];
                    if (v.type == QLatin1String("Recommended")) {
                        if (!o.checked || o.text.contains(QStringLiteral("\u2705")))
                            continue;
                        o.text += QStringLiteral(" \u2705 Recommended");
                        QString why = QStringLiteral("it matches your setup.");
                        if (v.pattern >= 0 && !v.found.isEmpty())
                            why = QStringLiteral("you have %1.").arg(fileList(v.found));
                        else if (v.pattern >= 0 && v.byGame && ctx.runtime.game.valid)
                            why = QStringLiteral("your game is version %1.")
                                      .arg(ctx.runtime.game.shortString());
                        else if (v.pattern < 0 && !v.lacked.isEmpty())
                            why = QStringLiteral("%1 %2 not installed.")
                                      .arg(fileList(v.lacked),
                                           v.lacked.size() == 1 ? QStringLiteral("is")
                                                                : QStringLiteral("are"));
                        o.notes << QStringLiteral("Recommended by the installer: ") + why;
                    } else if (!v.lackedToRecommend.isEmpty()
                               && v.type != QLatin1String("Required")) {
                        const QString files = fileList(v.lackedToRecommend);
                        if (gp.exclusive) {
                            o.notes << QStringLiteral("Needs %1 - not installed.").arg(files);
                        } else {
                            // On the label, not only in the tooltip. SWIFT's
                            // "Parches de Mods" offers six patches, each
                            // declaring the master it is for, and none of the
                            // six masters was installed - yet only the one
                            // option whose description happened to carry a
                            // Nexus link said so, because that is all Pass E
                            // can see. Five identical cases in the same group
                            // read as "these are fine". The installer stated
                            // the dependency for every one of them; this is
                            // the pass that already knows it, so it says it.
                            //
                            // Same wording as passes F and H, which have said
                            // "needs X" on a label for a while.
                            if (!o.text.contains(QStringLiteral("⚠")))
                                o.text += QStringLiteral(" ⚠️ needs %1").arg(files);
                            o.toolTip = (o.toolTip.isEmpty()
                                             ? QString()
                                             : o.toolTip + QStringLiteral("\n\n"))
                                + QStringLiteral("The installer recommends this only "
                                                 "with %1, which %2 not installed.")
                                      .arg(files, v.lackedToRecommend.size() == 1
                                                      ? QStringLiteral("is")
                                                      : QStringLiteral("are"));
                        }
                    }
                }
                if (gp.hasNone && gp.noneChecked && gp.noneBadge.isEmpty()
                    && decidedGroups.contains((quint64(si) << 16) | quint64(gi))) {
                    gp.noneBadge   = QStringLiteral(" \u2705 Recommended");
                    gp.noneToolTip = QStringLiteral(
                        "None of these options is for your setup: the files "
                        "they are for are not installed.");
                }
            }
        }
    }

    // Pass I2: the installer says Recommended, with nothing to check it
    // against.
    //
    // Pass I only badges a verdict that came from facts, because its note
    // names the evidence ("you have X", "your game is version Y"). A plain
    // <type name="Recommended"/> has no evidence - but it is still the
    // author telling you which option to take, and the wizard has already
    // acted on it by ticking that option. Extra Icons for FIS offers "ESP
    // Plugin (Recommended)" and the wizard ticked it, yet the option sat
    // there with no tick while other installers' picks wore one: the user
    // read that as the badge going missing (2026-12-22, reported with a
    // screenshot).
    //
    // Only the ticked option, only an untouched label, and the note says who
    // is recommending it - the installer, not us. When the author already
    // wrote the word into the option's own name, the tick goes on alone
    // rather than making it "(Recommended) \u2705 Recommended".
    for (int si = 0; si < steps.size(); ++si) {
        for (int gi = 0; gi < steps[si].groups.size(); ++gi) {
            GroupPlan &gp = plan[si][gi];
            for (int pi = 0; pi < gp.options.size(); ++pi) {
                const TypeVerdict &v = verdicts[si][gi][pi];
                OptionPlan        &o = gp.options[pi];
                if (v.fromFacts || v.type != QLatin1String("Recommended"))
                    continue;
                if (!o.checked || o.text.contains(QChar(0x2705)))
                    continue;
                o.text += o.text.contains(QStringLiteral("recommend"),
                                          Qt::CaseInsensitive)
                              ? QStringLiteral(" \u2705")
                              : QStringLiteral(" \u2705 Recommended");
                o.notes << QStringLiteral("The installer recommends this "
                                          "option.");
            }
        }
    }

    // Pass K: a group of rebuilt DLLs for a mod you already run.
    //
    // Valhalla A Combat Survival Accord asks "Valhalla Combat - pick the one
    // you run" and offers 1.7 builds of the original and of Reborn beside
    // "None - install none of these". The modlist has Valhalla Combat, so the
    // passes above tick a build of it - and swap a DLL that works for another
    // author's. When the mod's own script-extender DLL already runs on this
    // game, the answer is None (2026-12-18, asked for by the user it happened
    // to).
    //
    // Narrow on purpose, and it only ever moves a pick to None: the group
    // must offer a none, the ticked option must say in its own words that it
    // is a BUILD for a runtime or REPLACES the mod's files, and the mod it
    // names must be installed and not among the ones whose DLL is behind.
    // "Which body do you use - CBBE, UNP, None" has to keep picking the body
    // that is installed, and does: nothing there is a rebuild of anything.
    for (int si = 0; si < steps.size() && si < buttons.size(); ++si) {
        for (int gi = 0; gi < steps[si].groups.size() && gi < buttons[si].size(); ++gi) {
            const FomodGroup &group = steps[si].groups[gi];
            GroupPlan        &gp    = plan[si][gi];
            if (!gp.exclusive) continue;
            // Only the installer's own conditions are left alone here. The
            // pick this overrides is the one a name match made - "you have
            // Valhalla Combat, so have this build of it" - and knowing the
            // installed copy still loads is the better half of that same
            // judgement.
            if (decidedGroups.contains((quint64(si) << 16) | quint64(gi))) continue;

            int noneIdx = -1, picked = -1;
            for (int pi = 0; pi < group.plugins.size() && pi < gp.options.size(); ++pi) {
                if (noneIdx < 0 && fomod::isNoneOption(group.plugins[pi].name))
                    noneIdx = pi;
                if (picked < 0 && gp.options[pi].checked) picked = pi;
            }
            if (noneIdx < 0 || picked < 0 || picked == noneIdx) continue;

            const FomodPlugin &po = group.plugins[picked];
            if (!fomod::isRuntimeRebuild(po.name, po.description)) continue;
            const QString mod = fomod::modNamedIn(po.name, ctx.installedModNames);
            if (mod.isEmpty()) continue;
            if (ctx.modsWithOutdatedDll.contains(mod.toLower())) continue;

            Option *none = buttons[si][gi].value(noneIdx);
            if (!none || !none->isEnabled()) continue;
            none->setChecked(true);
            gp.options[picked].notes
                << QStringLiteral("%1 is installed and its script-extender plugin "
                                  "already runs on this game, so this build would "
                                  "replace a working one.").arg(mod);
            // The none here is an option the author wrote, not the radio the
            // wizard adds for a SelectAtMostOne group, so it wears the badge
            // itself.
            OptionPlan &on = gp.options[noneIdx];
            if (!on.text.contains(QStringLiteral("\u2705")))
                on.text += QStringLiteral(" \u2705 Recommended");
            on.notes << QStringLiteral(
                            "You already run %1, and its script-extender plugin "
                            "loads on this game. Pick one of the builds above "
                            "only if that stops being true.")
                            .arg(mod);
        }
    }

    // Pass L: every option in the group needs a mod the list does not have.
    //
    // XPMSSE's "Rigs" page offers three FNIS rig maps, and its "Ingame
    // Customizing" page five RaceMenu/SKEE variants. This list runs Open
    // Animation Replacer and has none of those, so every option already said
    // "needs FNIS" or "not installed" on its own label - and the installer's
    // default stayed ticked anyway, recommending files nothing would ever
    // read (2026-12-19, asked for by the user it happened to).
    //
    // The evidence is what the passes above already wrote. A warning badge
    // means one of them found a mod the option names missing; a tick means
    // one found a reason to want it. When every option that installs
    // something wears a warning and not one wears a tick, the group holds no
    // good answer and the way out is the answer - the author's own "None or
    // other mods", or the None radio the wizard adds to a SelectAtMostOne.
    //
    // A combination option - "RaceMenu + XPMS(S)E MCM + Weapon Styles" -
    // carries no badge, because the name passes read it as the sum of its
    // siblings rather than as a mod. It counts as unavailable when any part
    // of it names a sibling that is: a combination is no more installable
    // than the least installable thing in it.
    //
    // Only ever moves a pick TO the way out, never away from one, and never
    // in a group a fact pass or the installer's own conditions answered.
    for (int si = 0; si < steps.size() && si < buttons.size(); ++si) {
        for (int gi = 0; gi < steps[si].groups.size() && gi < buttons[si].size(); ++gi) {
            const FomodGroup &group = steps[si].groups[gi];
            GroupPlan        &gp    = plan[si][gi];
            if (!gp.exclusive) continue;
            const quint64 gkey = (quint64(si) << 16) | quint64(gi);
            if (decidedGroups.contains(gkey) || settledGroups.contains(gkey)) continue;
            if (gp.options.size() < 2) continue;   // one option is not a choice

            int noneIdx = -1;
            for (int pi = 0; pi < group.plugins.size() && pi < gp.options.size(); ++pi)
                if (fomod::isNoneOption(group.plugins[pi].name)) { noneIdx = pi; break; }
            if (noneIdx < 0 && !gp.hasNone) continue;

            auto warned = [&](int pi) {
                return gp.options[pi].text.contains(QChar(0x26A0));
            };
            auto ticked = [&](int pi) {
                return gp.options[pi].text.contains(QChar(0x2705));
            };
            // An unbadged combination inherits the verdict on its parts.
            auto unavailable = [&](int pi) {
                if (warned(pi)) return true;
                const QString name = group.plugins[pi].name;
                if (!name.contains(QLatin1Char('+'))) return false;
                const QStringList parts = name.split(QLatin1Char('+'), Qt::SkipEmptyParts);
                for (const QString &part : parts)
                    for (int qi = 0; qi < gp.options.size(); ++qi)
                        if (qi != pi && qi != noneIdx && warned(qi)
                            && group.plugins[qi].name.trimmed()
                                   .compare(part.trimmed(), Qt::CaseInsensitive) == 0)
                            return true;
                return false;
            };

            bool allOut = true, anyTick = false, real = false;
            for (int pi = 0; pi < gp.options.size(); ++pi) {
                if (pi == noneIdx) continue;
                real = true;
                if (ticked(pi)) anyTick = true;
                if (!unavailable(pi)) allOut = false;
            }
            if (!real || !allOut || anyTick) continue;

            const QString why = QStringLiteral(
                "Every option here needs a mod this list does not have, so each "
                "would install files nothing ever reads. Pick one only if you "
                "mean to add its mod too.");
            if (noneIdx >= 0) {
                Option *none = buttons[si][gi].value(noneIdx);
                if (!none || !none->isEnabled()) continue;
                // Exclusive group: the way out is the pick, so nothing else is.
                for (int pi = 0; pi < gp.options.size(); ++pi)
                    if (pi != noneIdx) gp.options[pi].checked = false;
                none->setChecked(true);
                OptionPlan &on = gp.options[noneIdx];
                if (!on.text.contains(QChar(0x2705)))
                    on.text += QStringLiteral(" ✅ Recommended");
                on.notes << why;
            } else {
                for (int pi = 0; pi < gp.options.size(); ++pi)
                    gp.options[pi].checked = false;
                gp.noneChecked = true;
                if (!gp.noneBadge.contains(QChar(0x2705)))
                    gp.noneBadge += QStringLiteral(" ✅ Recommended");
                gp.noneToolTip = why;
            }
            settledGroups.insert(gkey);
        }
    }

    // Pass J: options named after one of the game's own add-ons.
    //
    // True Storms: Wasteland Edition opens on "Far Harbor DLC (optional)" and
    // "Nuka-World DLC (optional)", both ticked, the second described "NUKA-
    // WORLD DLC REQUIRED" - and the manager already knows the answer, because
    // the add-on's plugin is in the game's Data folder or it is not. Ticked
    // without it, that option installs a plugin whose master is missing and
    // the game stops at launch; with it, the option is simply right and
    // saying so saves the user checking their library (asked for 2026-12-25).
    //
    // Last of the passes, so the installer's own <fileDependency> (Pass I)
    // and every name-matched verdict above have already spoken - and
    // registered as settled, so a pick stored from an install made on a
    // different set of add-ons does not come back. What the game has is a
    // fact about this machine, not a preference.
    //
    // Only where fileState can answer: an empty one means the manager cannot
    // see the game's Data folder, and nothing is said rather than guessed.
    if (ctx.fileState) {
        for (int si = 0; si < steps.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size() && gi < buttons[si].size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                // As Pass F: in an exclusive group unticking means picking
                // something else, which is not ours to decide, so those are
                // annotated only.
                const bool tickable = group.type == QLatin1String("SelectAny")
                                   || group.type == QLatin1String("SelectAtLeastOne");
                const QString context = step.name + QLatin1Char(' ') + group.name;

                for (int pi = 0; pi < group.plugins.size()
                                 && pi < buttons[si][gi].size(); ++pi) {
                    if (decidedOption(si, gi, pi)) continue;   // the installer said it
                    const FomodPlugin &plugin = group.plugins[pi];
                    const QList<game_dlc::Dlc> named = game_dlc::namedIn(
                        plugin.name + QLatin1Char(' ') + plugin.description,
                        context, ctx.gameId);
                    if (named.isEmpty()) continue;

                    // Missing beats installed: an option naming two add-ons
                    // needs both, and the one you lack is what decides it.
                    QStringList have, lack;
                    bool unknown = false;
                    for (const game_dlc::Dlc &dlc : named) {
                        const std::optional<FileState> st = ctx.fileState(dlc.plugin);
                        if (!st)                          unknown = true;
                        else if (*st == FileState::Missing) lack << dlc.name;
                        else                                have << dlc.name;
                    }
                    if (lack.isEmpty() && (unknown || have.isEmpty())) continue;

                    Option *btn = buttons[si][gi][pi];
                    if (!btn || !btn->isEnabled()) continue;
                    // An earlier pass reaching the same verdict said it once
                    // already; a second badge adds nothing (Pass F's rule).
                    const QString already = btn->text();
                    if (lack.isEmpty() && already.contains(QStringLiteral("✅"))) continue;
                    if (!lack.isEmpty() && already.contains(QStringLiteral("⚠"))) continue;

                    const quint64 key = fomod_choices::key(si, gi, pi);
                    const QString tip = btn->toolTip();
                    if (lack.isEmpty()) {
                        if (tickable) {
                            btn->setChecked(true);
                            modlistSettledPlugins.insert(key, true);
                        }
                        btn->setText(btn->text()
                            + QStringLiteral(" ✅ %1 ✓").arg(have.join(", ")));
                        btn->setToolTip(
                            (tip.isEmpty() ? QString() : tip + QStringLiteral("\n\n"))
                            + QStringLiteral("You have %1, so this option works.")
                                  .arg(have.join(QStringLiteral(" and "))));
                    } else {
                        // Unticked, not just warned about: this is the one
                        // missing-dependency case the manager can be sure of,
                        // and the plugin it would install has that add-on as
                        // a master - the game will not load without it.
                        if (tickable) {
                            btn->setChecked(false);
                            modlistSettledPlugins.insert(key, false);
                        }
                        btn->setText(btn->text()
                            + QStringLiteral(" ⚠️ needs %1").arg(lack.join(", ")));
                        btn->setToolTip(
                            (tip.isEmpty() ? QString() : tip + QStringLiteral("\n\n"))
                            + QStringLiteral("%1 %2 not installed, and this option's "
                                             "files need it.")
                                  .arg(lack.join(QStringLiteral(" and ")),
                                       lack.size() == 1 ? QStringLiteral("is")
                                                        : QStringLiteral("are")));
                    }
                }
            }
        }
    }

    // Apply prior choices over the defaults above: the picks fomod_choices
    // found in this installer. Radio: check the stored plugin, QButtonGroup
    // clears the rest. Checkbox with any prior entry: uncheck all enabled, check
    // the stored ones. Groups with no prior entry keep the FOMOD defaults.
    if (!priorKeys.isEmpty()) {
        const QSet<quint64> &priorSet = priorKeys;
        const auto encode = &fomod_choices::key;
        for (int si = 0; si < steps.size() && si < buttons.size(); ++si) {
            const FomodStep &step = steps[si];
            for (int gi = 0; gi < step.groups.size() && gi < buttons[si].size(); ++gi) {
                const FomodGroup &group = step.groups[gi];
                if (group.type == "SelectAll") continue; // all forced on

                bool hasPrior = false;
                for (int pi = 0; pi < group.plugins.size(); ++pi) {
                    if (priorSet.contains(encode(si, gi, pi))) { hasPrior = true; break; }
                }
                if (!hasPrior) continue;
                // A group settled by a fact keeps its pick over a stored one.
                if (settledGroups.contains((quint64(si) << 16) | quint64(gi))) continue;

                bool exclusive = (group.type == "SelectExactlyOne" ||
                                  group.type == "SelectAtMostOne");
                if (exclusive) {
                    for (int pi = 0; pi < group.plugins.size() && pi < buttons[si][gi].size(); ++pi) {
                        Option *btn = buttons[si][gi][pi];
                        // Never back onto an option the installer recommends
                        // only with files this profile lacks: the pick was
                        // made against a list that had them.
                        const TypeVerdict &v = verdicts[si][gi][pi];
                        if (v.fromFacts && !v.lackedToRecommend.isEmpty()
                            && v.type != QLatin1String("Recommended")
                            && v.type != QLatin1String("Required"))
                            continue;
                        if (btn->isEnabled() && priorSet.contains(encode(si, gi, pi))) {
                            btn->setChecked(true);
                            break;
                        }
                    }
                } else {
                    // Uncheck all enabled, then check stored ones. Keep Pass C's
                    // Recommended (mod-installed) picks ticked even if the prior
                    // omitted them, else label and state disagree.
                    for (int pi = 0; pi < group.plugins.size() && pi < buttons[si][gi].size(); ++pi) {
                        Option *btn = buttons[si][gi][pi];
                        if (!btn->isEnabled()) continue;
                        const quint64 key = encode(si, gi, pi);
                        // A verdict from Pass E or F outranks the stored
                        // choice: the label says the cited mod is missing (or
                        // present), and a tick restored from a different
                        // modlist would contradict it on screen.
                        const auto settled = modlistSettledPlugins.constFind(key);
                        if (settled != modlistSettledPlugins.constEnd()) {
                            btn->setChecked(*settled);
                            continue;
                        }
                        btn->setChecked(priorSet.contains(key) ||
                                        recommendedInstalledPlugins.contains(key));
                    }
                }
            }
        }
    }

    return plan;
}

} // namespace fomod
