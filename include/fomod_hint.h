#ifndef FOMOD_HINT_H
#define FOMOD_HINT_H

// Is a FOMOD Yes/No question asking about a mod the user might already have?
//
// The wizard annotates Yes/No steps with a modlist verdict. The "present" half
// is safe: something in the modlist actually matched the step name, so the step
// demonstrably names a mod. The "absent" half is not - a step that matches
// nothing may simply not be about a mod at all. Dunmer Lanterns Replacer asks
// "Would you like the lanterns to use a glow effect?" and got back "No.
// Recommended. This mod is not currently present in the modlist", which reads
// as a missing dependency being reported and pre-picked the wrong answer.
//
// A failed lookup is not evidence of absence unless the thing looked up was a
// mod name, and the modlist cannot establish that for a mod it does not hold.
// The only evidence left is the wording: a question about what the user already
// has ("Do you use X?", "for users of X") is about another mod, a question
// about what the user would like is about this one. No phrasing match means no
// verdict - silence rather than a guess.

#include "nxmurl.h"
#include "pe_info.h"

#include <QList>
#include <QStringList>
#include <QString>
#include <QStringList>

namespace fomod {

// True when the step/group wording asks about the user's existing setup rather
// than about an option of the mod being installed. Case- and
// whitespace-insensitive; the two strings are matched as one question.
bool asksAboutAnotherMod(const QString &stepName, const QString &groupName);

// -- Compatibility options for mods the user does not have ------------
//
// Plenty of installers offer "compatibility" options whose whole purpose is
// another mod: An Addendum to Tamrielic Lore Data ships Ashfall-compatible
// meshes, and pre-ticks a Glass Glowset option too. Tick those without the
// target mod and you install meshes nothing will ever load, on top of files
// that other mods may want - a silent mess.
//
// The wording heuristic above cannot help here: the group is called "Ashfall"
// or "Compatibility Options", and a name that matches nothing in the modlist
// is no evidence at all - "Normal Maps" matches nothing either, and is not a
// mod. What IS evidence is a citation. These installers routinely link the
// mod they are for, right in the option description:
//
//   "Installs Ashfall (https://www.nexusmods.com/morrowind/mods/49057)
//    compatible meshes. Use the HD version for the HD meshes."
//
// A Nexus mod-page URL names one specific mod page and nothing else, so it
// can be matched against the modlist by id - no name matching, no variant
// expansion, no false hits. Options that cite nothing get no verdict, which
// is what keeps "Normal Maps" and every ordinary option quiet.

// Every Nexus mod page cited in a block of text (an option description), in
// order of appearance, deduplicated by (game, modId). Empty for the common
// case of a description that cites nothing - and an empty result must be read
// as "no evidence", never as "no dependency".
//
// A URL the author merely SUGGESTS does not count. Realistic Lighting
// Overhaul's "RLO Effects" module ends "...if you experience FPS drops then
// try out this great new mod called 'SSE Fixes' found here: <url>", and read
// as a requirement that unticked a core module of the mod being installed,
// on a list that simply did not have an unrelated performance mod
// (2026-12-20). Judged per sentence, and a sentence that states a
// requirement keeps its citation - "Requires X, you can also try Y" names a
// real one.
QList<NexusModRef> citedMods(const QString &text);

// The best name to call a cited mod, given the names of the options that
// cite it and the name of the group holding them. Used for both halves of
// the verdict, since a mod that IS installed still has to be named. Installers split the same
// mod across options in two shapes, and one rule covers both: the longest
// common prefix of the option names ("Ashfall" + "Ashfall (HD)" -> "Ashfall"),
// falling back to the group name when the options share nothing worth showing
// ("Core" + "HD" under a group called "Ashfall"). Empty when neither yields
// anything usable, and the caller should then word the warning without a name.
QString missingModLabel(const QStringList &optionNames, const QString &groupName);

// -- Options that require another mod ---------------------------------
//
// Grand Solitude offers an "SMIM Rotor" option whose description reads
// "SMIM Rotor for Solitude Windmill. Required Static Mesh Improvement Mod -
// SMIM by Brumbek." It ships ticked. With SMIM absent, that installs a mesh
// nothing will load correctly, and no URL is cited so citedMods cannot see it.
//
// The requirement is stated in prose, so the prose is read - but carefully.
// Every OTHER requirement sentence in the author's whole mod corpus is about
// the mod being installed, not another one:
//
//   "The core files for Voices of Vvardenfell. Required for the mod to
//    function."
//   "Core Files for AATL_Data. ... only required file in the installer."
//   "1K Normals ... (still requires Materials set for OpenMW)"
//
// A keyword rule fires on all three and extracts "for the mod to function",
// "file in the installer", "Materials set for OpenMW". So the keyword alone is
// not the evidence: what follows it has to LOOK like a mod name. Title-cased
// words run together, or an all-caps acronym - "Static Mesh Improvement Mod",
// "SMIM". The three sentences above continue in lower case ("for", "file") or
// with a single capitalised word, and yield nothing.
//
// Absence only becomes meaningful once a name-shaped candidate exists. That is
// the same rule asksAboutAnotherMod is built on, applied to a different kind
// of evidence: a failed lookup means nothing until you know you looked up a
// mod name.

// Mods an option's description says it requires, best candidate first (the
// full name, then any acronym). Empty when the description states no
// requirement, or states one that is not about another mod - which is the
// common case and the reason this is safe.
// `optionName` and `groupName` are what the option calls ITSELF. A FOMOD's
// own required entry reads "Required Main Files." under a group called
// "Required", and without them that parses as a missing mod named "Main
// Files" - a warning on the one option the user has no choice about. A
// requirement that names the option it is attached to is describing this
// mod's own files, not another mod.
//
// `selfNamed`, when given, receives the candidates rejected ONLY for naming
// the option they are attached to. "Required Main Files." yields "Main
// Files" there and nothing in the return value, as before; so does
// "Requires Immersive Equipment Displays." on an option of that name - but
// that one IS a real dependency. Which it is depends on whether such a mod is
// installed, and this function deliberately does not know. The caller
// decides, and may only ever use it to say "installed", never to warn.
QStringList requiredMods(const QString &description,
                         const QString &optionName = {},
                         const QString &groupName = {},
                         QStringList   *selfNamed = nullptr);

// True when an option's whole name is the vocabulary an installer uses for
// its own parts - "Core", "Main Files", "Optional" - rather than anything
// that could be a mod.
//
// Legionary's "Core" option was annotated "the mod is currently present in
// the modlist" because the needle for a four-letter name is anchored at the
// start and found "Core Impact Framework (CIF)". The installer's own core
// files are not somebody else's mod, and no modlist lookup on such a word
// can mean anything.
bool isGenericInstallerWord(const QString &optionName);

// True when an option's whole name says it is there to be read - FOMOD has
// no separator or heading, so authors make one out of an option and dress it
// up: "INSTRUCTIONS", "--- READ ME ---", "NOTICE!!".
//
// Such a row is the installer talking, so what its prose names is not what
// the option is for. The Optimization Patches Collection ends its
// INSTRUCTIONS text with the collection's own article and mod page, and
// reading those as the mod the option patches labelled it "⚠️ Warning:
// INSTRUCTIONS is not installed in this modlist" (2026-12-27). The whole
// label has to be one of these words, so a mod called "Important
// Information" or a "Readme and Patches" option is untouched - and a caller
// should still check the option installs nothing before trusting it.
bool isNoticeOption(const QString &optionName);

// -- Patches named after the mod they patch ---------------------------
//
// Vehicle Overhaul Continued has a step called "Patches" holding a group
// called "Mod Patches", eighteen options long, every one of them named
// "<Some Mod> Patch" and every one pre-ticked by the FOMOD:
//
//   A Forest Patch            Diamond City Exterior Town Patch
//   Boston Airport Redux Patch    Fallout Coniferous Revival (FCR) Patch
//   Mutant Menagerie Patch    Project Apocalyptic Commonwealth (PAC) Patch
//
// On a 31-mod Fallout 4 list holding none of them, that installs eighteen
// patches for mods that are not there - plugins in the load order doing
// nothing, and overwriting files other mods may want.
//
// Pass C already matched option names against the modlist, but only ever
// TICKED on a hit: "nothing when absent (unchecked is clear enough for
// optionals)". That reasoning holds only while the FOMOD ships its options
// off. Ticked by default, absence has to untick or it does nothing at all.
// It also could not match these even when the mod IS present, because the
// needle was the whole option name - "A Forest Patch" never matches a mod
// called "A Forest".
//
// -- Why absence is evidence here -------------------------------------
//
// Everywhere else in this file a failed lookup means nothing until the thing
// looked up is known to be a mod name. Here the installer says so itself: the
// group is called "Mod Patches" and the option is "<X> Patch". That is an
// author declaring, in two places, that X is a mod. So the same rule is
// satisfied - by a declaration rather than by a citation or a phrasing.
//
// Both halves are required. A group that never mentions patches gets nothing,
// and neither does an option whose remainder is not name-shaped: "Optional
// Patch" leaves "Optional", "Bug Fix Patch" leaves two ordinary words, and
// generic remainders are rejected rather than hunted for in the modlist.

// The mod or mods a patch option is for, best candidate first, or empty when
// the option is not a patch naming one - which is the common case and the
// reason this is safe to act on.
//
// Trailing notes are stripped before the suffix, since authors put them after
// it: "Boston Natural Surroundings Patch (Green Ver) [Select Manually]" is a
// patch for Boston Natural Surroundings. A parenthesised acronym becomes a
// candidate of its own, so "Fallout Coniferous Revival (FCR) Patch" answers to
// either spelling.
//
// A combined patch ("P.L.I. Dark Hollow Pond and Open Commonwealth Patch")
// returns the whole phrase AND each side of the "and", so a caller can treat
// any one of them matching as evidence and leave the option alone. Splitting
// on "and" is not safe as an ONLY answer - mod_match::isConnector exists
// because "Complete Alchemy and Cooking Overhaul" is one mod - which is why
// the whole phrase leads.
QStringList patchTargetsOf(const QString &optionName, const QString &groupName);

// The same reading of the option's own name, without the group having to
// declare that these are patches - for a POSITIVE answer only.
//
// The group's word is what makes a MISS safe to say: "Dark Mode Patch" among
// appearance options is not a mod called Dark Mode, and badging it "needs
// Dark Mode" would be an invention. A HIT needs no such licence (fomod_fomm.h
// says why): if the modlist really holds a mod of that name, the patch named
// after it is for it. Tactical Valtheim's group is called "Optional Files"
// and its "Wintersun Patch" sat there unmarked on a list with Wintersun in it
// (2026-12-18), while its two neighbours, whose DESCRIPTIONS name their mods,
// were both read.
//
// So: callers may act on what this returns when the mod is installed, and
// must stay silent when it is not.
QStringList patchTargetsInName(const QString &optionName);

// -- Options that replace what you already have ----------------------------

// "None", "Do not install", "Skip": the option that installs nothing, as
// authors write it when the group is not a SelectAtMostOne.
bool isNoneOption(const QString &optionName);

// Does this option say, in its own words, that it is a BUILD of a mod for a
// particular game runtime, or that it REPLACES a mod's files? The wording
// that makes a group a choice of rebuilds rather than a choice of variants:
// "Valhalla Combat (original) - 1.7 build", "the DLL of Reborn, made to run
// on Skyrim 1.7.104", "Replaces Valhalla Combat's plugin and DLL".
bool isRuntimeRebuild(const QString &optionName, const QString &description);

// The installed mod this option's name is about, or "": the longest of
// `installed` that appears in it on word boundaries. Long names first, so
// "Valhalla Combat Reborn - 1.7 build" answers with "Valhalla Combat Reborn"
// when that is installed and "Valhalla Combat" when it is not.
QString modNamedIn(const QString &optionName, const QStringList &installed);

// -- A whole step about one other mod --------------------------------------

// The mod an install STEP is about, when every option on it is a variant of
// that one mod, or "" when the step is not one of those.
//
// Retextured Road Signs opens on "Base Mod" (Clean / Weathered / None) and
// then gives one page to each other mod it covers: a step named "Wyrmstooth"
// offering "Wyrmstooth Clean", "Wyrmstooth Weathered" and "None", and a step
// named "Granite Hill" offering the same three. Every name pass was blind to
// those. "Wyrmstooth Clean" is one Title-Case phrase, so
// mod_match::needlesFor keeps it whole and the lookup never tries
// "Wyrmstooth" on its own, and the group went unjudged on a list that has
// Wyrmstooth in it.
//
// The evidence here is not a name read out of prose, it is the author's own
// layout: a page named X whose every option is "X something". That is the
// installer saying this page is about X - no texture-size group says it,
// because "2K" does not repeat the step's name.
//
// Guarded three ways, because the pay-off for a wrong answer is a wrong
// "not installed" on a page the user then skips:
//   * at least two options repeat the step name, and every non-None one does;
//   * each repeats it as leading WORDS, with something of its own after it,
//     so a step named "Clean" over an option "Clean" is not a subject;
//   * the step name is not one of the words installers name pages after -
//     textures, resolution, options, main, extras (stepSubjectStopWord).
//     Those can be mods too, and that is the cost: this stays silent on a
//     mod really called Textures rather than claim every such page.
//
// Case-insensitive. Returns the step's own spelling, trimmed.
QString stepSubjectMod(const QString &stepName, const QStringList &optionNames);

// The generic page names stepSubjectMod refuses to treat as a mod. Exposed
// for the test, which pins the list rather than re-deriving it.
bool stepSubjectStopWord(const QString &word);

// -- Exclusive groups offering alternative frameworks -----------------
//
// Producers of Skyrim asks how to inject its orc-stronghold blacksmith goods:
//
//   Orc Stronghold Blacksmiths
//     ( ) Don't Install
//     (o) Container Distribution Framework      <- the FOMOD's default
//     ( ) SkyPatcher
//
// The options are not content, they are FRAMEWORKS the user must already have.
// With neither installed the pre-selected one installs config files that
// silently do nothing: no crash, no error, the blacksmiths just have no goods.
// Nothing in the manager said so, though it knew the modlist.
//
// Unlike the checkbox passes, an exclusive group always has something
// selected, so this must choose rather than merely warn.

struct FrameworkChoice {
    // Index to select, or -1 to leave the FOMOD's own default alone.
    int  index = -1;
    // Per-option verdicts, index-parallel with the names passed in. A name
    // this cannot identify as a mod gets Unknown and is never judged.
    // Baseline: an option meaning "what the game already ships" - see
    // isVanillaBaseline. Distinct from OptOut because they are different
    // answers: OptOut installs nothing, Baseline installs the files built
    // against the base game's own data.
    enum class State { Unknown, Installed, Missing, OptOut, Baseline };
    QList<State> states;
    // Index-parallel with states: the resolved FULL name of the framework an
    // option stands for - "PRP v81 Previs" resolves through the alias table
    // to "Previs Repair Pack". Empty where nothing resolved. The UI wants the
    // long form: the whole reason a visible note exists is that the short
    // one is not obvious to everyone.
    QStringList fullNames;
    // Index-parallel again: the SHORT name that resolved - the "PRP" in "PRP
    // v81 Previs", the "USSEP" in "I have USSEP". Empty where nothing
    // resolved, or where the short and long names are the same thing.
    //
    // It exists because the note reads "<short> = <long>", and that left-hand
    // side used to be the label's first word. For an option written in the
    // first person - "I have USSEP" - the first word is "I", so the note read
    // "I = Unofficial Skyrim Special Edition Patch". The acronym the lookup
    // actually matched on is the only honest thing to print there.
    QStringList shortNames;
    // True when at least one named framework is installed, so the group can
    // actually do something.
    bool anyInstalled = false;
    // Set when more than one was installed and the preference order broke the
    // tie, so the UI can say that is what happened.
    bool brokeTie = false;
    // Set when `index` points at an option that NEGATES a mod - "I DON'T have
    // USSEP" - and was chosen because that mod really is absent. Carries the
    // mod's full name, so the note can say which one it is. Empty otherwise,
    // including when a negated option was simply left alone.
    QString absentName;
};

// Decide an exclusive group whose options name alternative frameworks.
//
// Only acts on options it can identify as mods, which is the positive evidence
// that makes a missing one meaningful - the same rule the requirement passes
// turn on. A group with no identifiable option is left entirely alone. Three
// things identify one:
//
//   * the alias table (mod_aliases) - the frameworks this was written for;
//   * the modlist itself - an option whose name finds a mod the user has IS
//     that mod, the rule Pass C already applies to checkbox groups. Why I
//     Came to Skyrim asks "Alternate Start / Realm of Lorkhan / Alternate
//     Perspective / Ninguno", and a list holding Alternate Start - Live
//     Another Life answers it;
//   * a combination option naming its own siblings - "Ambos (Ascend + Leaps
//     of Faith)" beside "Ascend - Hidden Peaks of Skyrim" and "Leaps of
//     Faith". The installer is saying those two are independent things you
//     can have together, which no texture-size group ever says. The parts
//     are identified by it, and it is installed only when every part is -
//     and then it is the pick, since it covers the lot.
//
// A sibling none of those three reaches stays unknown and unbadged, even in
// a group one of them has identified: "Realm of Lorkhan" beside an installed
// Alternate Start is almost certainly a mod, but "almost" is a guess, and a
// wrong "not installed" on a texture variant costs more than a missing one.
//
// Picks an installed framework when there is one, breaking a tie by
// mod_aliases::frameworkPreference(); otherwise the opt-out option
// ("Don't Install", "None") when the group offers one, and failing that the
// base-game baseline ("Bethesda Previs", "Vanilla").
//
// Opt-out keeps priority over baseline: a group offering both is offering
// "skip this entirely" as a distinct and stronger answer than "build against
// the stock game".

// True when an option label means "install nothing" - "None", "Don't
// Install", "Skip". Anchored: the WHOLE label has to say it, so an option
// merely mentioning none is untouched.
//
// Exposed because a caller sometimes holds a label with a trailing
// explanation ("None - install none of these") and can strip it itself; the
// anchoring must stay strict here, since chooseFrameworkOption leans on it.
bool isOptOutLabel(const QString &name);

// The sibling options a combination option names, by index into `siblings`,
// or empty when it is not one. "Ambos (Ascend + Leaps of Faith)" against
// {"Ambos (...)", "Ascend - Hidden Peaks of Skyrim", "Leaps of Faith",
// "Ninguno"} -> {1, 2}. A part names a sibling when it equals it or is the
// sibling's own leading name (mod_match::needlesFor), case-insensitive.
// Every part has to resolve, there have to be at least two, and the option
// never names itself - "Both Hands" names nothing.
QList<int> combinationOf(const QString &name, const QStringList &siblings, int self);

// True when an option means the BASE GAME's own version of something, which by
// definition needs no mod installed.
//
// Vehicle Overhaul Continued asks which previs data to build against:
//
//   Previs Plugins
//     ( ) Bethesda Previs
//     (o) PRP v81 Previs        <- the installer's default
//
// Neither of those is an opt-out. "Bethesda Previs" is not "install nothing",
// it is "use what Fallout 4 ships", and on a list without the Previs Repair
// Pack it is the only one of the two that works - so the default quietly
// installed previs plugins keyed to a framework that was not there.
//
// Word-boundary "bethesda" or "vanilla". Deliberately narrow: this only ever
// acts as a LAST resort, after every named framework has been found missing,
// so the cost of missing a synonym is the FOMOD's own default surviving - the
// behaviour that existed before this function.
bool isVanillaBaseline(const QString &optionName);

// Where an option's label places it among versions of the SAME mod: 0 it
// calls itself the current one, 1 it says nothing, 2 it calls itself the
// older one.
//
// Only ever a tie-break between options that resolved to one mod. Lux step 8
// offers "USSEP pre update version" and "USSEP latest version": both name
// USSEP, both read as installed on a list that has it, and the tie fell to
// whichever the installer listed first - the pre-update one - so a list with
// the current USSEP was handed the patch for the previous one (2026-12-20).
int versionRecencyRank(const QString &optionName);
FrameworkChoice chooseFrameworkOption(const QStringList &optionNames,
                                      const QStringList &installedModNames);

// -- Which language an option announces --------------------------------
//
// Animated Carriage opens on a language question whose default is not the
// language this user reads:
//
//   Please select a language.
//     (o) 日本語            <- the installer's default
//     ( ) English
//
// The wizard has preferred English since it could, but it recognised "another
// language" only by a list of Russian spellings, so the pair above fell
// through and Japanese was installed unless the user noticed.
//
// No list of ASCII tokens can answer this in general: an installer writes a
// language in that language's own script. So the script itself is the
// evidence - a name whose letters are Han, Kana, Hangul, Cyrillic, Greek,
// Arabic, Hebrew, Thai or Devanagari is announcing a language, whatever it
// says - and a list of Latin-script endonyms ("Deutsch", "Polski") covers the
// rest.
//
// `None` for everything else, which is most option names: this only decides
// anything when an English option sits in the SAME exclusive group, so a
// stray "French Doors" costs nothing on its own.
enum class LanguageTag { None, English, Other };
LanguageTag classifyLanguageOption(const QString &optionName);

// WHICH language an option names, as a target_language.h token ("spanish"),
// empty when it names none. classifyLanguageOption answers "is this about a
// language"; a modlist that knows what language its mods are in needs the
// other half of the question, so the wizard can offer that language instead
// of always offering English.
//
// Reads the three spellings an installer uses, in the order they appear in
// the wild: the English exonym ("Spanish"), the endonym ("Español",
// "Castellano") and the ISO code an installer writes in front of it
// ("ES - Spanish"). The code counts only leading or alone - accepted at the
// end as well, "Install it" would read as Italian and "Keep en" as English.
QString languageOptionToken(const QString &optionName);

// -- Variants of one mod, with and without a framework ----------------
//
// Vehicle Overhaul Continued opens on an exclusive pair:
//
//   Plugins
//     ( ) Vehicle Overhaul Continued                     <- uses Base Object Swapper
//     (o) Vehicle Overhaul Continued (No BOS) [v1.2.2]   <- the FOMOD's default
//
// With Base Object Swapper installed, the default is the wrong half: the mod
// runs, but every swap chance BOS would drive is quietly gone. Nothing chose
// here - chooseFrameworkOption identifies options that ARE frameworks, and
// these are the mod's own name plus a negation marker.
//
// The marker is the evidence. "(No BOS)" is the author saying, in the option
// name itself, that BOS is a mod this variant does without - which is what
// licenses resolving a token the global alias table rightly refuses
// (mod_aliases::frameworkForToken). A token that resolves to nothing ("No
// Clutter") means a CONTENT variant, and everything here stays silent.

// The framework an option name declares itself to be WITHOUT - "(No BOS)",
// "No-BOS", "Non-BOS", "without BOS" - resolved to its full name, or "".
QString negatedModIn(const QString &optionName);

// -- ENB, and the two different questions hiding behind the word -------
//
// An installer offering "(ENB Light)" against "(No ENB light)" looks like the
// framework variants above, and is not quite: the fact it turns on lives
// beside the game's exe rather than in the modlist, and the word ENB means
// two different things depending on what the pair is about.
//
//   * "ENB LIGHT", or particle lights. The ENB option ships meshes carrying
//     particle-light data. Light Limit Fix - folded into Community Shaders at
//     1.4 - reads that same format; it is the mod that makes particle lights
//     work WITHOUT ENB. So a Community Shaders user wants the ENB option,
//     and telling them otherwise throws away every candle and fireplace.
//   * Bare "ENB": water, glass, post-processing tuned for ENB's own shaders.
//     Community Shaders argues for the OTHER half there - it is not ENB and
//     will not run those.
//
// Getting those two backwards is the whole reason this is a separate
// function rather than a wider negation table.
struct EnbVariantChoice {
    int  positiveIdx    = -1;    // the ENB option
    int  negativeIdx    = -1;    // the "No ENB" option
    bool particleFlavour = false; // the pair is about ENB *light* meshes
    int  pick           = -1;    // -1: not this shape, or not knowable
};

// Decide an exclusive pair of ENB / no-ENB options.
//
// `enbKnown` false means the game folder could not be looked in, and then
// only the particle flavour can still be answered - Community Shaders in the
// modlist settles that one on its own. Everything else returns pick = -1,
// because a profile with no resolved game folder has not told us ENB is
// absent; it has told us nothing.
//
// Strict about the shape, like chooseFrameworkVariant: exactly one option
// denying ENB and exactly one other naming it. A three-way group, two
// denials or a lone mention is some other question.
EnbVariantChoice chooseEnbVariant(const QStringList &optionNames,
                                  bool enbPresent, bool enbKnown,
                                  bool particleLights);

// Does `label` say the user does NOT have the mod it mentions as `token`?
//
// negatedModIn answers a narrower question and must keep answering it: it
// resolves through mod_aliases::frameworkForToken, whose whole world is BOS,
// CDF and SkyPatcher, because Pass H's variant pairing depends on exactly
// that. So it cannot speak for a mod like USSEP, and its vocabulary is only
// no / non / without.
//
// This one takes the mod as given - the caller has already resolved it - and
// asks only whether the words in front of it deny it. That is what lets
// "I DON'T have USSEP" stop being read as "USSEP is installed, use it", which
// is what it was read as, in the same green tick its positive sibling wore.
//
// Only the three words before the mention are considered, and a mention at
// the very start of the label is never negated - otherwise a mod genuinely
// called "No Grass In Objects" would deny itself.
bool mentionIsNegated(const QString &label, const QString &token);

struct FrameworkVariantChoice {
    int     positiveIdx = -1;     // the variant that uses the framework
    int     negativeIdx = -1;     // the "(No X)" variant
    QString framework;            // full name, e.g. "Base Object Swapper"
    bool    installed = false;
    int     pick = -1;            // index to select; -1 = not our group
};

// Decide an exclusive group offering the same mod with and without a
// framework. Pairs a negated option with the sibling whose name matches once
// the marker and decoration brackets ("[v1.2.2]") are stripped; no pair, or
// two pairs for one framework, and the group is left alone. Installed
// framework -> the positive variant; missing -> the negative one, which
// exists for exactly that list.
FrameworkVariantChoice
chooseFrameworkVariant(const QStringList &optionNames,
                       const QStringList &installedModNames);

// -- Skyrim runtime pairs ---------------------------------------------
//
// SKSE-plugin mods routinely offer their DLL per game runtime: "SSE v1.6.629+
// ('Anniversary Edition')" vs "SSE v1.5.97 ('Special Edition')". The manager
// knows which of the two the active profile is - it is the reason Skyrim AE
// and SE are separate games here at all - so a wizard leaving the FOMOD's own
// default ticked on the wrong runtime is the manager withholding an answer it
// has. The classifier reads one option name; the wizard recommends only when
// a group contains BOTH kinds, so a lone "AE" in some unrelated name never
// draws a tick.

// Two sides of one game's runtime split. Named for the shape rather than for
// Skyrim's vocabulary, because the same pass now answers Fallout 4: there
// "Legacy" is the original game and "Current" the post-next-gen build, and a
// type called SkyrimRuntime deciding a Fallout 4 install is how the next
// reader is misled.
enum class Runtime { None, Legacy, Current };

// Which runtime an option name is built for. Version numbers are the strongest
// signal (1.6.x = AE, 1.5.x = SE), then the words ("anniversary" / the phrase
// "special edition"), then bare AE/SE word-tokens ("SSE" never matches SE).
// Conflicting signals return None rather than a guess.
//
// `gameId` selects the vocabulary. Empty keeps Skyrim's, which is what every
// caller wanted before Fallout 4 existed here. "fallout4" adds its own: OG /
// "old gen" / 1.10.163 for Legacy, NG / AE / "next gen" / 1.10.980+ / 1.11+
// for Current - the scene uses all of those spellings for the same split.
Runtime classifyRuntimeVariant(const QString &optionName,
                               const QString &gameId = {});

// The runtime the installed game actually runs.
//
// `gameVersion`, read off the executable, decides wherever it is readable.
// Fallout 4 always needed it - one id covers both builds - and Skyrim needs
// it too: SE and AE are one install patched to different versions, so a
// profile named for one edition is routinely sitting on the other's build,
// and answering from the name alone recommended files that cannot load.
//
// Skyrim falls back to the id when the exe cannot be read, because there the
// profile's own name is the best evidence left. Fallout 4 has no such
// fallback and answers None, which disables the pass exactly as before.
//
// None for every game with no runtime split.
Runtime runtimePreferenceForGame(const QString &gameId,
                                 const pe_info::Version &gameVersion = {});

// Which of `names` - a FOMOD group's options, a mod page's files - is built
// for the game that is installed. The wizard and the file picker both ask
// here, so an installer and a page cannot disagree about it.
//
// Two sides were the whole question for Fallout 4 until the Anniversary
// Edition (1.11.x) shipped, and installers began asking between the two
// post-update builds:
//
//   Game Version
//     (o) Next-Gen (1.10.984)       <- the installer's default
//     ( ) Anniversary (1.11.x)
//
// Both are Runtime::Current, so a rule wanting one option per side saw no
// pair, and the default stood on a 1.11.240 install. Fallout 4 is read in its
// three builds - old gen (1.10.163 and before), next gen (1.10.98x),
// anniversary (1.11 on) - wherever the names say which build they are for.
//
// The finest answer first:
//   builds  Fallout 4 with a readable version, and names covering two builds
//           or more: the first name of the game's own build.
//   sides   names holding both sides: the first one on the side
//           runtimePreferenceForGame gives. An "OG | NG" pair on an
//           Anniversary install still answers NG, the nearer of the two.
// No preference - another game, an unreadable version - picks nothing, and a
// lone "AE" among unrelated names is not a runtime choice at all.
struct RuntimeChoice {
    bool offersRuntimes = false;   // the names hold both sides, or two builds
    int  pick           = -1;      // the one built for the installed game
};
RuntimeChoice chooseRuntimeOption(const QStringList &names, const QString &gameId,
                                  const pe_info::Version &gameVersion);

// -- The builds an option name states outright --------------------------
//
// classifyRuntimeVariant splits the world two ways, 1.5 = SE against
// 1.6 = AE, which is all Skyrim had when it was written. Stamina Combat NG
// offers three:
//
//   ( ) Skyrim SE 1.5.97
//   (o) Skyrim AE 1.6.317 to 1.6.1179 (Steam or GOG)   <- the wizard's pick
//   ( ) Skyrim 1.7.99 / 1.7.104                        <- the right one
//
// On a 1.7.104 game the third is invisible to that split - it names neither
// 1.5 nor 1.6 nor AE nor SE - so the 1.6 range won as "the AE side" and was
// annotated as matching a version it does not contain. 1.6.1179 is not later
// than 1.7.104; only component-wise ordering sees that.
//
// So read the numbers instead, and believe them over the words. A name can
// state a point ("1.5.97"), several ("1.7.99 / 1.7.104"), a closed range
// ("1.6.317 to 1.6.1179") or an open one ("v1.6.629+", "1.5.97 and earlier").
struct VersionClaim {
    struct Span { pe_info::Version lo, hi; };   // inclusive
    QList<Span> spans;
    bool stated() const { return !spans.isEmpty(); }
    bool covers(const pe_info::Version &v) const;
};

// Every build `optionName` names. Empty spans when it names none, which is
// most option names - the caller must treat that as "says nothing", never as
// "matches nothing".
VersionClaim versionsIn(const QString &optionName);

// Also used by the DOWNLOAD path, not just the wizard: a mod page routinely
// carries one file per runtime, and the names say which is which -
//
//   Scrambled Bugs - Anniversary Edition (1.6.629.0 and later)
//   Scrambled Bugs - Anniversary Edition (1.6.318.0 to 1.6.353.0)
//   Scrambled Bugs - Special Edition (1.5.97.0 and earlier)
//
// Downloading the 1.5.97 build onto a 1.6.x game gives an SKSE plugin that
// simply refuses to load, with nothing in the manager saying why.
//
// Returns the candidate that suits `pref` when `chosen` does not, or an empty
// string when there is nothing to say: `chosen` already matches, either side
// is unclassifiable, or no candidate matches. Never guesses - a page whose
// files carry no version marking produces silence, exactly as the wizard pass
// does.
QString betterRuntimeFile(const QString &chosen, const QStringList &candidates,
                          Runtime pref);

// -- Which engine an option is for -------------------------------------------
//
// Morrowind installers ask which engine you run, and not always with radio
// buttons: OAAB_Data's "Game Engine" is a SelectAtLeastOne group of two
// checkboxes, "OpenMW" and "MGE XE", both off by default. Two things went
// wrong there. The OpenMW-over-MGE rule only knew radio groups, so nothing
// unticked MGE XE; and the modlist pass took the word "OpenMW" for a mod and
// found "OpenMW Quest Menu", announcing that "the mod is present".
//
// An engine is never a mod in the modlist (the BAIN picker has always held
// this - bain_hint.cpp's stop list). This says whether an option NAME is
// nothing but an engine: every word, filler and version numbers aside, must
// be an engine word, so "OpenMW Lua helper patch" - a real mod's patch - is
// None and keeps going through the modlist pass.
//
//   OpenMW    openmw                          "OpenMW", "OpenMW version"
//   Original  mge, xe, mgexe, mwse, mcp        "MGE XE", "MGE XE and MWSE"
//   Mixed     both families, or only "lua"     "OpenMW and MGE XE", "Lua"
//
// Original means the original Morrowind.exe, which those extend. "lua" names
// no side - OpenMW and MWSE both have one - so "OpenMW Lua" is OpenMW and
// "MWSE Lua" Original. TES3MP is left out: its options are multiplayer
// server files, not a stand-in for the engine question.
enum class EngineOption { None, OpenMW, Original, Mixed };
EngineOption engineOption(const QString &optionName);

} // namespace fomod

#endif // FOMOD_HINT_H
