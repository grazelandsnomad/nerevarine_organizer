#pragma once

// fomod_plan - what the FOMOD wizard decides before the user touches anything:
// which options start ticked, what each says beside its name, its tooltip, and
// the notes under it.
//
// All of it lived in FomodWizard::buildUi, a thousand lines of passes reading
// and writing the buttons as it built them, so the only way to test a decision
// was to build the dialog. The passes now work on a plan - one entry per option
// that answers the same calls the buttons did - and the wizard applies the
// finished plan to its buttons. The passes moved verbatim, and the result was
// checked against 925 recorded runs of 187 real installers
// (tests/test_fomod_corpus.cpp).
//
// The passes, in the order they run (their comments in fomod_plan.cpp say why):
//   the installer's defaults, its conditional types answered from the
//       profile's files, the game's version and the earlier pages' picks
//       (fomod_conditions.h) - "Recommended when 3DNPC_FO4.esp is active"
//   A   an engine question - OpenMW over MGE XE, radio or checkbox
//   A2  a language question - the modlist's own language, else English
//   A3  a game-runtime pair - the build matching the game, or none without
//       its script extender
//   B   a Yes/No about another mod - its presence in the modlist
//   C   checkbox options named after a mod, or a patch for one
//   D   patch hubs - every option on
//   E   options citing a Nexus mod page the modlist has, or lacks
//   G   alternative frameworks - the installed one, or none
//   M   a step given over to one other mod - "Wyrmstooth" offering
//       "Wyrmstooth Clean" and "Wyrmstooth Weathered": its variants when
//       that mod is in the list, "None" when it is not
//   H   one mod with and without a framework - the half that works
//   F   options whose description names a mod they require
//   J   options named after one of the game's own add-ons - whether the
//       game folder has it (game_dlc.h)
//   I   the installer's own conditions, said out loud: a tick on what they
//       recommend, the file it needs under what they hold back
//   then the picks stored from a previous install, where nothing above settled
//   the group or the option by what the modlist holds.
//
// Where the installer stated a condition and the profile answered it, that
// answer stands: B to H, which match mod NAMES, leave such options and groups
// alone, and a stored pick does not overrule them.
//
// Qt Core only.

#include "enb_detect.h"
#include "fomod_conditions.h"
#include "fomod_types.h"
#include "game_runtime.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace fomod {

// What the plan is made against.
struct PlanContext {
    QStringList         installedModNames;   // display names of what is installed
    QSet<QString>       installedNexusKeys;  // "game/modId" of what is installed
    QString             gameId;              // the profile's game
    game_runtime::Probe runtime;             // what the installed game says about itself
    // What the profile holds at a Data path (fomod_facts.h), for the
    // installer's own conditions; empty answers nothing.
    FileStateFn         fileState;
    QString             priorChoices;        // fomod_choices::encode, from a previous install
    // Mods whose script-extender DLL cannot load against the installed game
    // (ModRole::ScriptExtenderStale, lower-cased display names). A group
    // offering rebuilt DLLs for a mod already in the list is answered with
    // "None" - the one you run works - unless the mod is named here, and
    // then the rebuild is the point. Empty is "none of them are behind",
    // which is what the window passes when every DLL loads; a caller with no
    // answer to give leaves the rule to its one other guard, that the option
    // says in its own words it is a rebuild.
    QSet<QString>       modsWithOutdatedDll;
    // The display name of the mod this installer belongs to. An option that
    // names it is this installer's own content, not a dependency the list is
    // missing: Stamina Combat NG offers "Stamina Combat NG", "Tougher Bosses"
    // and both together, and Pass G warned that Stamina Combat NG was not
    // installed while the user was installing exactly that. Empty keeps the
    // old behaviour, which is to treat every named mod as someone else's.
    QString             installingModName;
    // The language this modlist's mods are meant to be in (a
    // target_language.h token, "spanish"). A language group then offers that
    // language rather than English: a list built out of Spanish translations
    // was shown "ES - Spanish" beside seven other languages and told nothing,
    // because the group holds no English option for the English rule to
    // prefer. Empty is "the profile has never been asked", and English stays
    // the answer - it must not be read as a vote for English.
    QString             targetLanguage;
    // Whether ENB is installed beside the game's exe. Not a Data path, so
    // fileState above cannot answer it - see enb_detect.h. Unknown by
    // default, which keeps the ENB pass silent rather than guessing.
    enb_detect::State   enb = enb_detect::State::Unknown;
};

struct OptionPlan {
    bool        checked = false;
    bool        enabled = true;   // Required and NotUsable options are settled by the installer
    QString     text;             // the label, the option's name plus any badge
    QString     toolTip;
    // Footnotes under the option, in the order they were made. The wizard
    // inserts each directly under its option, so the last made shows first.
    QStringList notes;
};

struct GroupPlan {
    bool exclusive = false;      // radios: SelectExactlyOne, SelectAtMostOne
    // SelectAtMostOne may pick nothing, which a radio cannot return to once
    // picked, so the wizard adds a "None" radio of its own.
    bool hasNone     = false;
    bool noneChecked = false;
    // Said beside and over that "None" radio, when the plan picks it for a
    // reason worth giving.
    QString noneBadge;
    QString noneToolTip;
    QList<OptionPlan> options;
};

using Plan = QList<QList<GroupPlan>>;   // [step][group]

Plan planSelections(const QList<FomodStep> &steps, const PlanContext &ctx);

} // namespace fomod
