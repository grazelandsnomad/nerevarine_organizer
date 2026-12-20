#include "tool_presets.h"

#include "wine_path.h"

#include <QDir>
#include <QHash>

namespace tool_presets {

namespace {

struct Game {
    const char *sw;  // the xEdit-family switch
    const char *tag; // the log tag / xEdit mode prefix
    bool        lod; // TexGen and DynDOLOD know it
    bool        pg;  // PG Patcher knows it (the Skyrim family, and only it)
};

// Adapter id -> the tool family's view of the game. Skyrim SE/AE is the path
// that has run; the rest is documentation.
//
// The `pg` column is not a guess: PG Patcher ships Mutagen.Bethesda.Skyrim.dll
// and no other game's assembly, and that library's releases are SkyrimLE,
// SkyrimSE, SkyrimSEGog, SkyrimVR, EnderalLE and EnderalSE.
const QHash<QString, Game> &games()
{
    static const QHash<QString, Game> g = {
        {QStringLiteral("skyrimspecialedition"), {"-sse", "SSE", true, true}},
        {QStringLiteral("skyrimanniversaryedition"), {"-sse", "SSE", true, true}},
        {QStringLiteral("skyrim"), {"-tes5", "TES5", true, true}},
        {QStringLiteral("skyrimvr"), {"-tes5vr", "TES5VR", true, true}},
        {QStringLiteral("enderal"), {"-enderal", "Enderal", true, true}},
        {QStringLiteral("enderalspecialedition"), {"-enderalse", "EnderalSE", true, true}},
        {QStringLiteral("fallout4"), {"-fo4", "FO4", true, false}},
        {QStringLiteral("fallout4vr"), {"-fo4vr", "FO4VR", true, false}},
        {QStringLiteral("starfield"), {"-sf1", "SF1", true, false}},
        {QStringLiteral("oblivion"), {"-tes4", "TES4", false, false}},
        {QStringLiteral("fallout3"), {"-fo3", "FO3", false, false}},
        {QStringLiteral("falloutnewvegas"), {"-fnv", "FNV", false, false}},
        {QStringLiteral("falloutnewvegasnvrs"), {"-fnv", "FNV", false, false}},
    };
    return g;
}

const Game *gameFor(const QString &adapterId)
{
    const auto it = games().constFind(adapterId);
    return it == games().constEnd() ? nullptr : &it.value();
}

bool isFallout(const QString &adapterId)
{
    return adapterId.startsWith(QLatin1String("fallout"));
}

bool isStarfield(const QString &adapterId)
{
    return adapterId == QLatin1String("starfield");
}

QStringList firstTen(const QStringList &lines)
{
    return lines.size() <= 10 ? lines : lines.mid(0, 10);
}

} // namespace

const QList<Preset> &all()
{
    static const QList<Preset> presets = {
        {Kind::TexGen,
         QStringLiteral("texgen"),
         {QStringLiteral("TexGenx64.exe"), QStringLiteral("TexGen.exe")},
         QStringLiteral("TexGen_Output"),
         {QStringLiteral("TexGen completed successfully")},
         {QStringLiteral("Error:"), QStringLiteral("Exception")},
         {QStringLiteral("textures")},
         {QStringLiteral("textures/terrain/lodgen"), QStringLiteral("textures/dyndolod")},
         true},
        {Kind::DynDOLOD,
         QStringLiteral("dyndolod"),
         {QStringLiteral("DynDOLODx64.exe"), QStringLiteral("DynDOLOD.exe")},
         QStringLiteral("DynDOLOD_Output"),
         // Written only after "Save and Exit"; Occlusion.esp depends on an
         // option and is optional below.
         {QStringLiteral("Saving *\\DynDOLOD.esm"),
          QStringLiteral("Saving *\\DynDOLOD.esp")},
         // "Error saving X: Operation aborted" is the window being closed
         // while the plugins are written (2026-12-18); it carries no colon
         // after "Error", so the generic marker does not see it.
         {QStringLiteral("Error:"), QStringLiteral("Exception"),
          QStringLiteral("Error saving"), QStringLiteral("Errors have occured")},
         {QStringLiteral("DynDOLOD.esm"), QStringLiteral("DynDOLOD.esp"),
          QStringLiteral("meshes")},
         {QStringLiteral("Occlusion.esp"), QStringLiteral("textures"),
          QStringLiteral("SKSE/Plugins/DynDOLOD_Data")},
         true},
        {Kind::XLodGen,
         QStringLiteral("xlodgen"),
         {QStringLiteral("xLODGenx64.exe"), QStringLiteral("xLODGen64.exe"),
          QStringLiteral("xLODGen.exe")},
         QStringLiteral("xLODGen_Output"),
         {}, // no log is read: its name is not pinned down
         {},
         {QStringLiteral("meshes")},
         {QStringLiteral("meshes/terrain"), QStringLiteral("textures/terrain")},
         true},
        {Kind::XEditQuickAutoClean,
         QStringLiteral("xedit"),
         {},        // exeCandidatesFor: the family follows the game
         QString(), // cleans the plugin where it is
         {QStringLiteral("Quick Clean mode finished")},
         {QStringLiteral("Fatal:"), QStringLiteral("Exception")},
         {},
         {},
         true},
        {Kind::PGPatcher,
         QStringLiteral("pgpatcher"),
         // ParallaxGen.exe is the pre-rename name, kept so an older install
         // in the library is still found.
         {QStringLiteral("PGPatcher.exe"), QStringLiteral("ParallaxGen.exe")},
         QStringLiteral("PGPatcher_Output"),
         // No success marker: the tool's completion line has not been read off
         // a real run yet, and inventing one would turn every run into a
         // failure. The output folder carries the verdict instead (judge()
         // then lands on Uncertain, which asks).
         {},
         {},
         {QStringLiteral("meshes")},
         // The plugin it writes when it changes records, and the textures a
         // run with the dynamic cubemap enabled leaves behind. Neither is
         // produced by every run, so both are optional.
         {QStringLiteral("PGPatcher.esp"), QStringLiteral("textures")},
         true},
    };
    return presets;
}

const Preset *find(Kind kind)
{
    for (const Preset &p : all())
        if (p.kind == kind) return &p;
    return nullptr;
}

const Preset *findByKey(const QString &key)
{
    for (const Preset &p : all())
        if (p.key == key) return &p;
    return nullptr;
}

QString gameSwitch(const QString &adapterId)
{
    const Game *g = gameFor(adapterId);
    return g ? QString::fromLatin1(g->sw) : QString();
}

QString gameTag(const QString &adapterId)
{
    const Game *g = gameFor(adapterId);
    return g ? QString::fromLatin1(g->tag) : QString();
}

QString xeditName(const QString &adapterId)
{
    const QString tag = gameTag(adapterId);
    return tag.isEmpty() ? QString() : tag + QStringLiteral("Edit");
}

bool supports(const Preset &preset, const QString &adapterId)
{
    const Game *g = gameFor(adapterId);
    if (!g) return preset.kind == Kind::Custom;
    switch (preset.kind) {
    case Kind::TexGen:
    case Kind::DynDOLOD:
        return g->lod;
    case Kind::PGPatcher:
        return g->pg;
    case Kind::XLodGen:
    case Kind::XEditQuickAutoClean:
    case Kind::Custom:
        return true;
    }
    return false;
}

QStringList exeCandidatesFor(const Preset &preset, const QString &adapterId)
{
    if (preset.kind != Kind::XEditQuickAutoClean) return preset.exeCandidates;
    const QString mode = xeditName(adapterId); // "SSEEdit"
    QStringList   out;
    const char   *family = isStarfield(adapterId) ? "xSFEdit"
                           : isFallout(adapterId) ? "xFOEdit"
                                                  : "xTESEdit";
    // 32-bit first (the one that worked under Wine 11), then the 64-bit twin.
    out << QString::fromLatin1(family) + QStringLiteral(".exe");
    if (!mode.isEmpty()) out << mode + QStringLiteral(".exe");
    out << QString::fromLatin1(family) + QStringLiteral("64.exe");
    if (!mode.isEmpty()) out << mode + QStringLiteral("64.exe");
    return out;
}

QString outputDir(const Preset &preset, const Paths &paths)
{
    if (preset.outputFolder.isEmpty() || paths.modsDir.isEmpty()) return {};
    return QDir::cleanPath(paths.modsDir + QLatin1Char('/') + preset.outputFolder);
}

QString logPath(const Preset &preset, const Paths &paths, const QString &adapterId)
{
    if (paths.toolDir.isEmpty()) return {};
    // One name whatever the game: PG Patcher keeps no per-game log, and this
    // is read before the tag check because it does not need one.
    if (preset.kind == Kind::PGPatcher)
        return QDir::cleanPath(paths.toolDir + QStringLiteral("/PGPatcher.log"));
    const QString tag = gameTag(adapterId);
    if (tag.isEmpty()) return {};
    switch (preset.kind) {
    case Kind::TexGen:
        return QDir::cleanPath(paths.toolDir + QStringLiteral("/Logs/TexGen_") + tag +
                               QStringLiteral("_log.txt"));
    case Kind::DynDOLOD:
        return QDir::cleanPath(paths.toolDir + QStringLiteral("/Logs/DynDOLOD_") + tag +
                               QStringLiteral("_log.txt"));
    case Kind::XEditQuickAutoClean:
        return QDir::cleanPath(paths.toolDir + QLatin1Char('/') + xeditName(adapterId) +
                               QStringLiteral("_log.txt"));
    case Kind::PGPatcher: // handled above, before the tag is needed
    case Kind::XLodGen:
    case Kind::Custom:
        return {};
    }
    return {};
}

QStringList arguments(const Preset &preset, const QString &adapterId, const Paths &paths,
                      const QString &pluginArg)
{
    const QString sw = gameSwitch(adapterId);
    if (sw.isEmpty() || !supports(preset, adapterId)) return {};
    // PG Patcher takes none of the xEdit family's switches, and it takes no
    // arguments from us at all.
    //
    // It was given "--autostart" first, on the reading that the flag means
    // "do not wait to be clicked". Measured on 2026-12-20: with no saved
    // configuration there is nothing for it to start, so it exits 0 after
    // twelve seconds having written no log, no settings and no output, and
    // the run is judged "no completion in the log and the output is
    // missing". Launched with no flag it stays up (killed at sixty seconds,
    // .NET loaded, no errors in the Proton log) and shows the launcher,
    // which is where its game folder and output folder are set.
    //
    // So it is driven like TexGen and DynDOLOD, which is what `interactive`
    // already says it is: the window opens, the user answers it, and the
    // modal log window watches until it exits.
    if (preset.kind == Kind::PGPatcher) return {};
    QStringList args{sw};
    switch (preset.kind) {
    case Kind::TexGen:
    case Kind::DynDOLOD:
        args << wine_path::dirSwitch(QStringLiteral("-d"), paths.dataDir)
             << wine_path::dirSwitch(QStringLiteral("-o"), outputDir(preset, paths));
        break;
    case Kind::XLodGen:
        args << wine_path::dirSwitch(QStringLiteral("-o"), outputDir(preset, paths));
        break;
    case Kind::XEditQuickAutoClean:
        args << QStringLiteral("-quickautoclean") << QStringLiteral("-IKnowWhatImDoing")
             << wine_path::dirSwitch(QStringLiteral("-d"), paths.dataDir);
        // Backups and the cache outside Data/, each WITH its trailing backslash
        // (wine_path.h says what happened without).
        if (!paths.scratchDir.isEmpty())
            args << wine_path::dirSwitch(QStringLiteral("-B"),
                                         paths.scratchDir + QStringLiteral("/backup"))
                 << wine_path::dirSwitch(QStringLiteral("-C"),
                                         paths.scratchDir + QStringLiteral("/cache"));
        break;
    case Kind::PGPatcher: // returned above: none of these switches apply
    case Kind::Custom:
        return {};
    }
    args.removeAll(QString());
    if (!pluginArg.isEmpty()) args << pluginArg;
    return args;
}

QString lastSession(const QString &logText)
{
    const int at = logText.lastIndexOf(QLatin1String("starting session"));
    if (at < 0) return logText;
    const int lineStart = logText.lastIndexOf(QLatin1Char('\n'), at);
    return logText.mid(lineStart < 0 ? 0 : lineStart + 1);
}

bool lineMatches(const QString &line, const QString &marker)
{
    const QStringList parts = marker.split(QLatin1Char('*'));
    int               from  = 0;
    for (const QString &part : parts) {
        if (part.isEmpty()) continue;
        const int at = line.indexOf(part, from, Qt::CaseInsensitive);
        if (at < 0) return false;
        from = at + part.size();
    }
    return true;
}

Judgement judge(const Preset &preset, const QString &logText,
                const QStringList &outputsPresent, int exitCode, bool crashed,
                bool cancelled)
{
    Judgement j;
    if (cancelled) {
        j.verdict = Verdict::Cancelled;
        j.reason  = QStringLiteral("cancelled by the user");
        return j;
    }

    const QStringList lines = lastSession(logText).split(QLatin1Char('\n'));

    bool markersMet = !preset.successMarkers.isEmpty();
    for (const QString &marker : preset.successMarkers) {
        bool found = false;
        for (const QString &line : lines)
            if (lineMatches(line, marker)) {
                found = true;
                break;
            }
        if (!found) {
            markersMet = false;
            break;
        }
    }

    QStringList missing;
    for (const QString &rel : preset.expectedOutputs) {
        bool present = false;
        for (const QString &have : outputsPresent)
            if (have.compare(rel, Qt::CaseInsensitive) == 0) {
                present = true;
                break;
            }
        if (!present) missing << rel;
    }

    if (markersMet) {
        if (missing.isEmpty()) {
            j.verdict = Verdict::Success;
            j.reason =
                QStringLiteral("the log reports completion and the output is there");
            return j;
        }
        j.verdict = Verdict::Failed;
        j.reason =
            QStringLiteral("the log reports completion but the output is incomplete");
        j.evidence = missing;
        return j;
    }

    // "<Error: Deleted reference ...>" is DynDOLOD's note on ONE record, of
    // which a run logs hundreds and then finishes; the line that stops it is
    // the one not wrapped in angle brackets. So a marker right after a '<' is
    // not the failure, and a report that quoted those would bury the reason.
    QStringList errors;
    for (const QString &line : lines) {
        for (const QString &marker : preset.errorMarkers) {
            const int at = line.indexOf(marker);
            if (at < 0) continue;
            if (at > 0 && line.at(at - 1) == QLatin1Char('<')) continue;
            errors << line.trimmed();
            break;
        }
    }
    if (!errors.isEmpty()) {
        j.verdict  = Verdict::Failed;
        j.reason   = QStringLiteral("the tool reported an error and did not finish");
        j.evidence = firstTen(errors);
        return j;
    }

    if (crashed) {
        j.verdict = Verdict::Failed;
        j.reason  = QStringLiteral("the tool crashed");
        return j;
    }

    // A bad exit without one line of the tool's own log: whatever went wrong
    // is in what the prefix printed, not in anything the tool had to say.
    // Worth its own words - on 2026-12-18 TexGen made its output folder,
    // logged nothing and exited 1 (Wine's Xalia layer aborting), and the
    // report read "exited with 1 without completing", which sounds like a
    // tool that ran and gave up.
    if (!preset.successMarkers.isEmpty() && logText.isEmpty() && exitCode != 0) {
        j.verdict = Verdict::Failed;
        j.reason  = QStringLiteral("exited with %1 and wrote no log of its own, so it "
                                   "failed in the Proton prefix rather than at its work")
                       .arg(exitCode);
        return j;
    }

    // A custom exe: nothing to read, the exit code is the verdict.
    if (preset.successMarkers.isEmpty() && preset.expectedOutputs.isEmpty()) {
        j.verdict = exitCode == 0 ? Verdict::Success : Verdict::Failed;
        j.reason  = exitCode == 0 ? QStringLiteral("exited with 0")
                                  : QStringLiteral("exited with %1").arg(exitCode);
        return j;
    }

    if (!missing.isEmpty()) {
        j.verdict  = Verdict::Failed;
        j.reason   = QStringLiteral("no completion in the log and the output is missing");
        j.evidence = missing;
        return j;
    }

    if (exitCode == 0) {
        j.verdict = Verdict::Uncertain;
        j.reason = QStringLiteral("no completion line in the log, but the output exists");
        return j;
    }

    j.verdict = Verdict::Failed;
    j.reason  = QStringLiteral("exited with %1 without completing").arg(exitCode);
    return j;
}

QString baseMaster(const QString &adapterId)
{
    const QString sw = gameSwitch(adapterId);
    if (sw == QLatin1String("-sse") || sw == QLatin1String("-tes5") ||
        sw == QLatin1String("-tes5vr") || sw == QLatin1String("-enderal") ||
        sw == QLatin1String("-enderalse"))
        return QStringLiteral("Skyrim.esm");
    if (sw == QLatin1String("-fo4") || sw == QLatin1String("-fo4vr"))
        return QStringLiteral("Fallout4.esm");
    if (sw == QLatin1String("-tes4")) return QStringLiteral("Oblivion.esm");
    if (sw == QLatin1String("-fo3")) return QStringLiteral("Fallout3.esm");
    if (sw == QLatin1String("-fnv")) return QStringLiteral("FalloutNV.esm");
    if (sw == QLatin1String("-sf1")) return QStringLiteral("Starfield.esm");
    return {};
}

QStringList officialMastersToScan(const QString &adapterId)
{
    const QString sw = gameSwitch(adapterId);
    if (sw == QLatin1String("-sse") || sw == QLatin1String("-tes5") ||
        sw == QLatin1String("-tes5vr"))
        return {QStringLiteral("Update.esm"), QStringLiteral("Dawnguard.esm"),
                QStringLiteral("HearthFires.esm"), QStringLiteral("Dragonborn.esm")};
    if (sw == QLatin1String("-fo4") || sw == QLatin1String("-fo4vr"))
        return {QStringLiteral("DLCRobot.esm"),      QStringLiteral("DLCworkshop01.esm"),
                QStringLiteral("DLCCoast.esm"),      QStringLiteral("DLCworkshop02.esm"),
                QStringLiteral("DLCworkshop03.esm"), QStringLiteral("DLCNukaWorld.esm")};
    return {};
}

} // namespace tool_presets
