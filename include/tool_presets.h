#pragma once

// tool_presets - what the app knows about the Windows tools a Bethesda modlist
// is finished with: TexGen and DynDOLOD (distant object LOD), xLODGen (terrain
// LOD), xEdit's QuickAutoClean (the masters DynDOLOD refuses to run over) and
// PG Patcher (parallax, complex material and PBR written into the meshes).
//
// Each preset is the exe to look for, the switches it takes, where its output
// goes, where its log is and how to read success off that log - everything
// that was typed by hand on 2026-12-16 and had to be found out:
//
//   TexGenx64.exe   -sse -d:<Data>\ -o:<mods>\TexGen_Output\     (every dir ends in \)
//   DynDOLODx64.exe -sse -d:<Data>\ -o:<mods>\DynDOLOD_Output\   (the same two switches)
//   xTESEdit.exe    -sse -quickautoclean -IKnowWhatImDoing -d:<Data>\ -B:<scratch>\backup\ -C:<scratch>\cache\ <plugin>
//
// The game switch is the adapter's: -sse for Skyrim Special and Anniversary
// Edition, -tes5 for the 2011 game, -fo4, and so on. The tag that names the
// log ("TexGen_SSE_log.txt") and xEdit's own name for the mode ("SSEEdit",
// the prefix of its log) follow from it. Skyrim SE/AE is the verified path;
// the other games' values come from xEdit's and DynDOLOD's documentation.
//
// Verdicts. These are GUI programs: the user clicks Start, answers dialogs,
// and DynDOLOD ends with a choice ("Save and Exit"). Nothing reaches stdout
// and the exit code says little, so the log decides, and three things about
// that log were learned the same day:
//   - Sessions APPEND. The DynDOLOD log held five of them; only the last one
//     is this run's. judge() cuts at the last "starting session".
//   - A successful session still carries timestamped "Error:" lines
//     ("[08:59] Error: Can not resolve cell for ccbgssse005-goldbrand.esl
//     ..."). So completion evidence outranks error lines: the "Saving ...
//     DynDOLOD.esm" lines mean the run finished, whatever was logged before.
//   - Without completion evidence, an "Error:" line is the reason, and the
//     one that stops DynDOLOD cold reads "Error: Deleted large references
//     found. The following plugins need to be cleaned with xEdit
//     QuickAutoClean: Update.esm, ..." (plugin_deleted.h predicts it). The
//     "<Error: Deleted reference Update.esm [REFR:000C8701] ...>" lines
//     above it, one per record and wrapped in angle brackets, are notes,
//     not the failure, and are not quoted as it.
//
// xEdit under Wine 11 (Proton Experimental, 2026-12-16): the 64-bit 4.1.5f
// with -quickautoclean -autoload -autoexit died at the module picker four
// times (its log stops after "Loading active plugin list"); 32-bit 4.1.5f
// threw EOleException "Not implemented" in TfrmRichEdit.BuildTOC; 32-bit
// 4.0.4 xTESEdit.exe logged that same exception and then finished ("Quick
// Clean mode finished", udr: 10). Hence the 32-bit names come first among
// the xEdit candidates and the downloader pins 4.0.4 (tool_fetch.h).
//
// PG Patcher (hakasapl, formerly ParallaxGen), read off the shipped binary on
// 2026-12-20. It is the step a PBR or parallax setup does not work without,
// and the one nothing says out loud: a mod like "Vanaheimr - Mines and Caves"
// ships its textures under `textures/pbr/...` and a `PBRNifPatcher/*.json`
// per texture, and NOTHING references either until the patcher rewrites the
// meshes to point there. Installed and never run, the whole mod is inert and
// the cave renders vanilla.
//
// It is unlike the others in three ways, which is why it gets its own kind:
//   - No arguments at all. The game folder, the output folder and the mod
//     manager come from its own launcher settings, not the command line, so
//     the preset cannot name the output folder; it can only expect it where
//     the user pointed it. Its "--autostart" flag is NOT ours to pass: with
//     no saved configuration there is nothing to start, and it exits 0 in
//     twelve seconds having written nothing (2026-12-20).
//   - Its games are the Skyrim family and only that: it ships
//     Mutagen.Bethesda.Skyrim.dll alone, whose releases are SkyrimLE,
//     SkyrimSE, SkyrimSEGog, SkyrimVR, EnderalLE and EnderalSE. No Fallout,
//     no Starfield.
//   - Order against DynDOLOD, in the binary's own words: "DynDoLOD and TexGen
//     outputs must be disabled prior to running PGPatcher. It is recommended
//     to generate LODs after running PGPatcher with the PGPatcher output
//     enabled." LodFlow::onRunPGPatcher checks that before it runs.
// Its log is "PGPatcher.log"; the completion wording is not pinned down yet,
// so the verdict rests on the output folder and the exit code, and an
// uncertain run asks rather than claims.
//
// Pure: data and string logic, no filesystem.

#include <QList>
#include <QString>
#include <QStringList>

namespace tool_presets {

enum class Kind { TexGen, DynDOLOD, XLodGen, XEditQuickAutoClean, PGPatcher, Custom };

struct Preset {
    Kind    kind = Kind::Custom;
    QString key; // "texgen", "dyndolod", "xlodgen", "xedit": settings and tests
    QStringList
        exeCandidates; // preferred first, matched without case (xEdit: see exeCandidatesFor)
    QString outputFolder; // under the mod library; empty = the tool writes in place
    QStringList
        successMarkers; // each must match a line of the last session; '*' matches anything
    QStringList
        errorMarkers; // a line holding one is the failure's evidence when there is no success
    QStringList
        expectedOutputs; // relative to the output folder, every one required for Success
    QStringList optionalOutputs;     // worth listing in the report, not required
    bool        interactive = false; // a window the user drives (all four presets)
};

const QList<Preset> &all();
const Preset        *find(Kind kind);
const Preset        *findByKey(const QString &key);

// "-sse", "-tes5", "-fo4", ...; empty for a game none of the tools know.
QString gameSwitch(const QString &adapterId);
// "SSE", "TES5", "FO4", ...: the tag in TexGen's and DynDOLOD's log names.
QString gameTag(const QString &adapterId);
// "SSEEdit", "TES5Edit", "FO4Edit", ...: xEdit's name for the mode and the
// prefix of its log file.
QString xeditName(const QString &adapterId);
// Which games a preset can be run for: TexGen/DynDOLOD know the Skyrim,
// Enderal, Fallout 4 and Starfield family; xLODGen and xEdit also Oblivion,
// Fallout 3 and New Vegas; a custom exe anything with a prefix.
bool supports(const Preset &preset, const QString &adapterId);
// The exe names to look for in the tool folder, preferred first. For xEdit the
// family follows the game (xTESEdit for Elder Scrolls, xFOEdit for Fallout,
// xSFEdit for Starfield), 32-bit before 64-bit.
QStringList exeCandidatesFor(const Preset &preset, const QString &adapterId);

struct Paths {
    QString dataDir;    // the game's Data/
    QString modsDir;    // the mod library the output folder goes under
    QString toolDir;    // where the exe and its Logs/ live
    QString scratchDir; // xEdit's -B: and -C: parent, outside Data/
};

// "<modsDir>/<outputFolder>", or empty when the preset has no output folder.
QString outputDir(const Preset &preset, const Paths &paths);
// Where the tool writes its session log, or empty when unknown (xLODGen, custom).
QString logPath(const Preset &preset, const Paths &paths, const QString &adapterId);
// The switches for one run. Empty when the game is unsupported. `pluginArg`
// is appended as is (QuickAutoClean's plugin to clean).
QStringList arguments(const Preset &preset, const QString &adapterId, const Paths &paths,
                      const QString &pluginArg = {});

enum class Verdict { Success, Failed, Uncertain, Cancelled };
struct Judgement {
    Verdict     verdict = Verdict::Failed;
    QString     reason;   // one English sentence for the log; the UI has its own keys
    QStringList evidence; // log lines or missing outputs, at most ten
};

// The text from the last "starting session" line on; the whole text when
// there is none.
QString lastSession(const QString &logText);
// Does one log line satisfy a marker ('*' = anything, in order, case-insensitive)?
bool lineMatches(const QString &line, const QString &marker);

// The verdict for one run, in this order: cancelled; every success marker
// matched and every expected output present -> Success; markers matched but
// outputs missing -> Failed; an error marker line -> Failed with those lines;
// a crash -> Failed; outputs missing -> Failed; outputs present (or none
// expected) with exit 0 -> Uncertain, which the caller turns into a question;
// a non-zero exit -> Failed. A preset with neither markers nor expected
// outputs (a custom exe) is judged by its exit code alone.
Judgement judge(const Preset &preset, const QString &logText,
                const QStringList &outputsPresent, int exitCode, bool crashed,
                bool cancelled);

// The game's own plugins DynDOLOD stops on when they hold deleted references.
// Skyrim.esm is left out: 250 MB, never dirty, and xEdit will not clean it.
QStringList officialMastersToScan(const QString &adapterId);
// The game's own base master, whose exterior references are the large
// references DynDOLOD guards: "Skyrim.esm" for the Skyrims and Enderal,
// "Fallout4.esm" for Fallout 4. Empty for a game without one.
QString baseMaster(const QString &adapterId);

} // namespace tool_presets
