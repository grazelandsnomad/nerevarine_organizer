// FOMOD/BAIN path resolution, copy, script rescue, install promote, bain, wizard UI.
// Wizard tests need a QApplication (offscreen QPA, see main).

#include "fomod_path.h"
#include "fomod_copy.h"
#include "fomod_hint.h"
#include "fomod_choices.h"
#include "game_runtime.h"
#include "mod_match.h"
#include "mod_aliases.h"
#include "fomod_scripts.h"
#include "fomod_install.h"
#include "enb_detect.h"
#include "fomod_plan.h"
#include "fomod_facts.h"
#include "game_dlc.h"
#include "fs_progress.h"
#include "install_job.h"
#include "bain.h"
#include "bain_hint.h"
#include "bainwizard.h"

#include <QCheckBox>
#include <QScrollArea>
#include "fomodwizard.h"
#include "fomod_fomm.h"

#include <QApplication>
#include <QCoreApplication>
#include <QAbstractButton>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMouseEvent>
#include <QScrollBar>
#include <QLabel>
#include <QRadioButton>
#include <QSet>
#include <QString>
#include <QStringConverter>   // QStringEncoder: not pulled in transitively on GCC 14
#include <QPushButton>
#include <QTemporaryDir>
#include <QWidget>
#include <QXmlStreamReader>

#include <iostream>
#include <type_traits>

#include "test_harness.h"

static void writeFile(const QString &path, const QByteArray &bytes = {})
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(bytes);
    f.close();
}

static QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// OAAB-shaped archive tree.
static void fomodpath_seedArchive(const QString &root)
{
    QDir().mkpath(root + "/00 Core/bookart");
    QDir().mkpath(root + "/00 Core/meshes");
    QDir().mkpath(root + "/00 Core/Textures");
    QDir().mkpath(root + "/01 Epic Plants Patch/Meshes");
    QDir().mkpath(root + "/fomod");
    auto touch = [](const QString &p) {
        QFile f(p);
        (void)f.open(QIODevice::WriteOnly);
        f.close();
    };
    touch(root + "/00 Core/OAAB_Data.esm");
    touch(root + "/00 Core/bookart/tome.dds");
    touch(root + "/fomod/ModuleConfig.xml");
}

// The gate itself, checked at compile time: a raw QString cannot become a
// ResolvedPath (so only resolveDest can mint one), and a ResolvedPath cannot be
// copied (so it can't be stashed and reused stale). Loosen the ctor or the
// move-only-ness and the build breaks here.
static_assert(!std::is_constructible_v<fomod::ResolvedPath, QString>,
              "ResolvedPath must not be constructible from a raw QString");
static_assert(!std::is_copy_constructible_v<fomod::ResolvedPath>,
              "ResolvedPath must stay move-only");
static_assert(std::is_move_constructible_v<fomod::ResolvedPath>,
              "resolveDest returns ResolvedPath by value, so it must be movable");

static void run_fomod_path()
{
    std::cout << "=== fomod_path tests ===\n";

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        std::cout << "  \033[31m✗\033[0m could not create temp dir\n";
        ++s_failed;
        return;
    }
    const QString root = tmp.path();
    fomodpath_seedArchive(root);

    auto expectResolves = [&](const char *name, const QString &rel, const QString &expectedSuffix) {
        QString got = fomod::resolvePath(root, rel);
        bool ok = !got.isEmpty()
               && QFileInfo::exists(got)
               && got.endsWith(expectedSuffix);
        check(name, ok, got);
    };
    auto expectEmpty = [&](const char *name, const QString &rel) {
        QString got = fomod::resolvePath(root, rel);
        check(name, got.isEmpty(), got);
    };

    // exact matches
    expectResolves("exact file",
                   "00 Core/OAAB_Data.esm",
                   "00 Core/OAAB_Data.esm");
    expectResolves("exact folder",
                   "00 Core/bookart",
                   "00 Core/bookart");

    // Windows backslashes must normalize (OAAB bug)
    expectResolves("backslash path (OAAB bug)",
                   "00 Core\\OAAB_Data.esm",
                   "00 Core/OAAB_Data.esm");
    expectResolves("mixed separators",
                   "00 Core\\bookart/tome.dds",
                   "00 Core/bookart/tome.dds");

    // each segment matched case-insensitively
    expectResolves("case-insensitive folder (Meshes ↔ meshes)",
                   "00 Core\\Meshes",
                   "00 Core/meshes");
    expectResolves("case-insensitive leaf (textures ↔ Textures)",
                   "00 Core/textures",
                   "00 Core/Textures");
    expectResolves("case-insensitive every segment",
                   "00 CORE\\BOOKART\\TOME.DDS",
                   "00 Core/bookart/tome.dds");

    {
        QString got = fomod::resolvePath(root, "");
        check("empty relative path returns root", got == root, got);
    }

    // a missing segment returns empty, not the parent dir
    expectEmpty("missing leaf",
                "00 Core/NOT_THERE.esm");
    expectEmpty("missing intermediate folder",
                "99 Missing Folder/OAAB_Data.esm");
    expectEmpty("backslashed missing path",
                "99 Missing\\thing.esp");

    // FOMOD paths are untrusted; refuse ../ traversal
    expectEmpty("resolvePath rejects ../ escape",
                "00 Core/../../../etc/passwd");
    expectEmpty("resolvePath rejects backslash ../ escape",
                "..\\..\\outside.esp");
    {
        QString got = fomod::resolveDest(root, "meshes/../../escape.nif");
        check("resolveDest rejects ../ escape", got.isEmpty(), got);
    }
    {
        QString got = fomod::resolveDest(root, "00 Core/./meshes");
        check("resolveDest skips harmless ./ segment",
              got == root + "/00 Core/meshes", got);
    }

    // resolveDest is the writable-path side
    {
        QString got = fomod::resolveDest(root, "00 Core\\Meshes");
        check("resolveDest reuses existing folder casing",
              got == root + "/00 Core/meshes", got);
    }
    {
        QString got = fomod::resolveDest(root, "00 Core/NewArt/Thing.dds");
        check("resolveDest keeps authored casing for new components",
              got == root + "/00 Core/NewArt/Thing.dds", got);
    }
    {
        QString got = fomod::resolveDest(root, "");
        check("resolveDest empty path returns root", got == root, got);
    }

    std::cout << "\n";
}

static void fomodcopy_testEmptySourceProducesNoDest()
{
    std::cout << "\n[empty source dir → dest is NOT created]\n";
    QTemporaryDir dir;
    const QString src = dir.filePath("src/scripts");
    const QString dst = dir.filePath("install/scripts");
    QDir().mkpath(src);  // empty

    fomod_copy::copyContents(src, dst);

    check("empty-source copyContents leaves no dest dir",
          !QFileInfo::exists(dst));

    fomod_copy::copyDir(src, dst);
    check("empty-source copyDir leaves no dest dir",
          !QFileInfo::exists(dst));
}

static void fomodcopy_testNonexistentSourceIsNoop()
{
    std::cout << "\n[missing source dir → dest is NOT created]\n";
    QTemporaryDir dir;
    const QString src = dir.filePath("nope");
    const QString dst = dir.filePath("install/should_not_appear");

    fomod_copy::copyContents(src, dst);
    fomod_copy::copyDir(src, dst);

    check("missing-source produces no dest", !QFileInfo::exists(dst));
}

static void fomodcopy_testPopulatedSourceCopiesEverything()
{
    std::cout << "\n[populated source → recursive copy of all children]\n";
    QTemporaryDir dir;
    const QString src = dir.filePath("src/00 AJ");
    const QString dst = dir.filePath("install");
    writeFile(src + "/Completionist - AJ.omwscripts",
              "PLAYER: scripts/Completionist - AJ/quests_AJ.lua");
    writeFile(src + "/scripts/Completionist - AJ/quests_AJ.lua",
              "return {}");

    fomod_copy::copyContents(src, dst);

    check("file at root of source is copied",
          QFileInfo::exists(dst + "/Completionist - AJ.omwscripts"));
    check("nested lua is copied through the subdir",
          QFileInfo::exists(dst + "/scripts/Completionist - AJ/quests_AJ.lua"));
}

static void fomodcopy_testPatchHubMixedEmptyAndContent()
{
    std::cout << "\n[Patch-Hub-shaped install: empty placeholder + real content]\n";
    QTemporaryDir dir;
    const QString src = dir.filePath("src");
    const QString dst = dir.filePath("install");

    QDir().mkpath(src + "/scripts");
    writeFile(src + "/Completionist - AJ.omwscripts",
              "PLAYER: scripts/Completionist - AJ/quests_AJ.lua");

    fomod_copy::copyContents(src, dst);

    check("real .omwscripts file landed in install",
          QFileInfo::exists(dst + "/Completionist - AJ.omwscripts"));
    check("empty `scripts/` placeholder does NOT appear in install",
          !QFileInfo::exists(dst + "/scripts"));
}

static void fomodcopy_testCaseVariantFoldersMerge()
{
    std::cout << "\n[case-variant folders merge into one]\n";
    QTemporaryDir dir;
    const QString dst = dir.filePath("install");

    const QString opt1 = dir.filePath("opt1");
    writeFile(opt1 + "/Meshes/x.nif", "base");
    writeFile(opt1 + "/Meshes/keep.nif", "keep");
    fomod_copy::copyContents(opt1, dst);

    const QString opt2 = dir.filePath("opt2");
    writeFile(opt2 + "/meshes/x.nif", "patch");
    writeFile(opt2 + "/meshes/y.nif", "new");
    fomod_copy::copyContents(opt2, dst);

    int meshDirs = 0;
    for (const QString &e : QDir(dst).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (e.compare("meshes", Qt::CaseInsensitive) == 0) ++meshDirs;
    check("no duplicate case-variant folder (one meshes dir)", meshDirs == 1,
          QString("found %1").arg(meshDirs));

    check("merged folder keeps first-seen casing",
          QFileInfo::exists(dst + "/Meshes"));

    check("base-only file survives the merge",
          QFileInfo::exists(dst + "/Meshes/keep.nif"));
    check("patch's new file joins the merged folder",
          QFileInfo::exists(dst + "/Meshes/y.nif"));

    QByteArray got;
    QFile f(dst + "/Meshes/x.nif");
    if (f.open(QIODevice::ReadOnly)) { got = f.readAll(); f.close(); }
    check("later option overwrites earlier file (last writer wins)",
          got == "patch", QString::fromUtf8(got));
}

static void fomodcopy_testMergeOverlayOverridesMainDownload()
{
    std::cout << "\n[merge overlay: optional download overrides the main download]\n";
    QTemporaryDir dir;
    const QString existing = dir.filePath("mods/OAAB_Data");

    writeFile(existing + "/OAAB_Data.esm", "main-plugin");
    writeFile(existing + "/Textures/shared.dds", "main-texture");
    writeFile(existing + "/Meshes/keep.nif", "main-only-mesh");

    const QString optional = dir.filePath("extract/OAAB_optional");
    writeFile(optional + "/Textures/shared.dds", "optional-texture");  // collides
    writeFile(optional + "/Textures/extra.dds",  "optional-extra");    // new

    fomod_copy::copyContents(optional, existing);

    auto readAll = [](const QString &p) {
        QByteArray b; QFile f(p);
        if (f.open(QIODevice::ReadOnly)) { b = f.readAll(); f.close(); }
        return b;
    };

    check("main download's untouched plugin survives the merge",
          readAll(existing + "/OAAB_Data.esm") == "main-plugin");
    check("main-only mesh survives the merge",
          readAll(existing + "/Meshes/keep.nif") == "main-only-mesh");
    check("optional overrides the colliding main file (last writer wins)",
          readAll(existing + "/Textures/shared.dds") == "optional-texture",
          QString::fromUtf8(readAll(existing + "/Textures/shared.dds")));
    check("optional's new file joins the existing folder",
          readAll(existing + "/Textures/extra.dds") == "optional-extra");
}

static void fomodcopy_testCopyFileLastWriterWinsAndReports()
{
    std::cout << "\n[copyFile: mkpath + last-writer-wins + bool result]\n";
    QTemporaryDir dir;
    const QString root = dir.path();
    writeFile(root + "/src_a.txt", "AAA");
    writeFile(root + "/src_b.txt", "BBB");

    // First write into a not-yet-existing nested dest: the parent is created.
    const bool ok1 = fomod_copy::copyFile(
        root + "/src_a.txt", fomod::resolveDest(root + "/out", "sub/f.txt"));
    check("copyFile creates the parent and returns true", ok1);
    check("copyFile placed the first file",
          QFileInfo::exists(root + "/out/sub/f.txt"));

    // Second write to the same dest overwrites (plain QFile::copy would refuse).
    const bool ok2 = fomod_copy::copyFile(
        root + "/src_b.txt", fomod::resolveDest(root + "/out", "sub/f.txt"));
    QFile out(root + "/out/sub/f.txt");
    (void)out.open(QIODevice::ReadOnly);
    const QByteArray got = out.readAll();
    out.close();
    check("copyFile overwrote (last writer wins)", ok2 && got == "BBB",
          "got: " + QString::fromUtf8(got));

    // Missing source -> QFile::copy fails -> false.
    const bool ok3 = fomod_copy::copyFile(
        root + "/nope.txt", fomod::resolveDest(root + "/out", "g.txt"));
    check("copyFile returns false when the source is missing", !ok3);
}

// copyContents asked resolveDest about every entry, and resolveDest listed the
// destination folder each time: quadratic in a big texture folder. DestIndex
// lists it once; it must answer exactly as resolveDest does, case variants
// and all.
static void fomodcopy_testDestIndexAnswersAsResolveDest()
{
    std::cout << "\n[DestIndex answers as resolveDest does]\n";
    QTemporaryDir tmp;
    const QString dir = tmp.path();
    QDir().mkpath(dir + "/Meshes");
    QDir().mkpath(dir + "/textures");
    QDir().mkpath(dir + "/Textures");        // a case-variant pair, as Linux allows
    writeFile(dir + "/Plugin.ESP");

    const fomod::DestIndex index(dir);
    bool same = true;
    QString diff;
    for (const QString &name : {QStringLiteral("meshes"), QStringLiteral("MESHES"),
                                QStringLiteral("Meshes"), QStringLiteral("textures"),
                                QStringLiteral("Textures"), QStringLiteral("TEXTURES"),
                                QStringLiteral("plugin.esp"), QStringLiteral("new"),
                                QStringLiteral(".."), QStringLiteral(".")}) {
        const QString a = index.child(name).str();
        const QString b = fomod::resolveDest(dir, name).str();
        if (a != b) { same = false; diff += name + ": " + a + " vs " + b + "; "; }
    }
    check("every name lands where resolveDest puts it", same, diff);

    // An entry created after the listing: a later case variant joins it.
    fomod::DestIndex grown(dir);
    QDir().mkpath(dir + "/Sound");
    grown.add("Sound");
    check("a name added later is found by a case variant",
          grown.child("sound").str() == fomod::resolveDest(dir, "sound").str(),
          grown.child("sound").str());

    // An empty folder name is resolveDest's refusal, never "the working
    // directory", which is what QDir makes of it.
    check("an empty index resolves nothing",
          fomod::DestIndex(QString()).child("x").isEmpty());
}

static void fomodcopy_testProgressCountsBytes()
{
    std::cout << "\n[copyContents counts the bytes it copies]\n";
    QTemporaryDir tmp;
    writeFile(tmp.filePath("src/a.dds"), QByteArray(1000, 'a'));
    writeFile(tmp.filePath("src/sub/b.nif"), QByteArray(250, 'b'));
    writeFile(tmp.filePath("src/sub/deeper/c.esp"), QByteArray(4, 'c'));

    check("sizeOf adds up the tree", fomod_copy::sizeOf(tmp.filePath("src")) == 1254,
          QString::number(fomod_copy::sizeOf(tmp.filePath("src"))));
    check("sizeOf of a file is its size", fomod_copy::sizeOf(tmp.filePath("src/a.dds")) == 1000);
    check("sizeOf of nothing is 0", fomod_copy::sizeOf(tmp.filePath("missing")) == 0);

    FsProgress progress;
    progress.begin(FsProgress::Phase::Staging, fomod_copy::sizeOf(tmp.filePath("src")));
    fomod_copy::copyContents(tmp.filePath("src"), tmp.filePath("dst"), &progress);
    check("done reaches the total", progress.done == 1254, QString::number(progress.done));
    check("which reads as 100%", progress.percent() == 100, QString::number(progress.percent()));
    check("and everything is there", QFileInfo::exists(tmp.filePath("dst/sub/deeper/c.esp")));
}

// A FOMOD folder whose destination climbs out ("../x") resolves to "", and
// copyContents took "" for the working directory: the folder's files were
// written wherever the app was started from.
static void fomodcopy_testEmptyDestinationWritesNowhere()
{
    std::cout << "\n[an empty destination is refused, not the working directory]\n";
    QTemporaryDir tmp, cwd;
    writeFile(tmp.filePath("src/evil.esp"), "x");
    const QString before = QDir::currentPath();
    QDir::setCurrent(cwd.path());
    fomod_copy::copyContents(tmp.filePath("src"), QString());
    QDir::setCurrent(before);
    check("nothing lands in the working directory",
          QDir(cwd.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
}

static void run_fomod_copy()
{
    std::cout << "=== fomod_copy ===\n";
    fomodcopy_testDestIndexAnswersAsResolveDest();
    fomodcopy_testProgressCountsBytes();
    fomodcopy_testEmptyDestinationWritesNowhere();
    fomodcopy_testEmptySourceProducesNoDest();
    fomodcopy_testNonexistentSourceIsNoop();
    fomodcopy_testPopulatedSourceCopiesEverything();
    fomodcopy_testPatchHubMixedEmptyAndContent();
    fomodcopy_testCaseVariantFoldersMerge();
    fomodcopy_testMergeOverlayOverridesMainDownload();
    fomodcopy_testCopyFileLastWriterWinsAndReports();
    std::cout << "\n";
}

static void fomodscripts_testRescueFromManifestParent()
{
    std::cout << "\n[lua lives next to manifest in per-plugin folder → rescued]\n";
    QTemporaryDir dir;
    const QString archive    = dir.filePath("archive");
    const QString installDir = dir.filePath("install");
    QDir().mkpath(installDir);

    const QString manifestSrc = archive + "/00 AJ/Completionist - AJ.omwscripts";
    writeFile(manifestSrc,
              "# header line\n"
              "PLAYER: scripts/Completionist - AJ/quests_AJ.lua\n");
    writeFile(archive + "/00 AJ/scripts/Completionist - AJ/quests_AJ.lua",
              "return {}");

    fomod_scripts::installDeclaredScripts(manifestSrc, archive, installDir);

    check("declared lua copied to install at the declared path",
          QFileInfo::exists(installDir + "/scripts/Completionist - AJ/quests_AJ.lua"));
}

static void fomodscripts_testRescueFromArchiveRoot()
{
    std::cout << "\n[lua lives at archive root → also rescued]\n";
    QTemporaryDir dir;
    const QString archive    = dir.filePath("archive");
    const QString installDir = dir.filePath("install");
    QDir().mkpath(installDir);

    const QString manifestSrc = archive + "/Completionist - AJ.omwscripts";
    writeFile(manifestSrc,
              "PLAYER: scripts/Completionist - AJ/quests_AJ.lua\n");
    writeFile(archive + "/scripts/Completionist - AJ/quests_AJ.lua",
              "return {}");

    fomod_scripts::installDeclaredScripts(manifestSrc, archive, installDir);

    check("declared lua copied via archive-root resolution",
          QFileInfo::exists(installDir + "/scripts/Completionist - AJ/quests_AJ.lua"));
}

static void fomodscripts_testManyDeclarationsInOneManifest()
{
    std::cout << "\n[manifest with multiple declarations → all rescued]\n";
    QTemporaryDir dir;
    const QString archive    = dir.filePath("archive");
    const QString installDir = dir.filePath("install");
    QDir().mkpath(installDir);

    const QString manifestSrc = archive + "/00 BFM/Completionist - BFM.omwscripts";
    writeFile(manifestSrc,
              "PLAYER: scripts/Completionist - BFM/quests_BFM.lua\n"
              "GLOBAL: scripts/Completionist - BFM/global_BFM.lua\n");
    writeFile(archive + "/00 BFM/scripts/Completionist - BFM/quests_BFM.lua",
              "return {}");
    writeFile(archive + "/00 BFM/scripts/Completionist - BFM/global_BFM.lua",
              "return {}");

    fomod_scripts::installDeclaredScripts(manifestSrc, archive, installDir);

    check("first declaration installed",
          QFileInfo::exists(installDir + "/scripts/Completionist - BFM/quests_BFM.lua"));
    check("second declaration installed",
          QFileInfo::exists(installDir + "/scripts/Completionist - BFM/global_BFM.lua"));
}

static void fomodscripts_testCommentsAndBlanksIgnored()
{
    std::cout << "\n[comments and blank lines do not crash the parser]\n";
    QTemporaryDir dir;
    const QString archive    = dir.filePath("archive");
    const QString installDir = dir.filePath("install");
    QDir().mkpath(installDir);

    const QString manifestSrc = archive + "/00 X/X.omwscripts";
    writeFile(manifestSrc,
              "# this is a comment\n"
              "\n"
              "PLAYER: scripts/X/x.lua\n"
              "\n"
              "# another comment\n");
    writeFile(archive + "/00 X/scripts/X/x.lua", "return {}");

    fomod_scripts::installDeclaredScripts(manifestSrc, archive, installDir);

    check("script behind comment lines installed",
          QFileInfo::exists(installDir + "/scripts/X/x.lua"));
}

static void fomodscripts_testMissingDeclaredScriptIsSkipped()
{
    std::cout << "\n[manifest declares missing lua → skipped, no crash]\n";
    QTemporaryDir dir;
    const QString archive    = dir.filePath("archive");
    const QString installDir = dir.filePath("install");
    QDir().mkpath(installDir);

    const QString manifestSrc = archive + "/00 Z/Z.omwscripts";
    writeFile(manifestSrc, "PLAYER: scripts/Z/missing.lua\n");

    fomod_scripts::installDeclaredScripts(manifestSrc, archive, installDir);

    check("nothing materialized for missing lua",
          !QFileInfo::exists(installDir + "/scripts"));
}

static void fomodscripts_testAlreadyInstalledFileIsLeftAlone()
{
    std::cout << "\n[lua already at destination → kept as-is]\n";
    QTemporaryDir dir;
    const QString archive    = dir.filePath("archive");
    const QString installDir = dir.filePath("install");
    QDir().mkpath(installDir);

    const QString manifestSrc = archive + "/00 AJ/M.omwscripts";
    writeFile(manifestSrc, "PLAYER: scripts/M/m.lua\n");
    writeFile(archive + "/00 AJ/scripts/M/m.lua", "from-archive");
    writeFile(installDir + "/scripts/M/m.lua", "from-folder-entry");

    fomod_scripts::installDeclaredScripts(manifestSrc, archive, installDir);

    QFile f(installDir + "/scripts/M/m.lua");
    QByteArray after;
    if (f.open(QIODevice::ReadOnly)) after = f.readAll();
    check("rescue did NOT overwrite the existing destination",
          after == "from-folder-entry");
}

static void fomodscripts_testWindowsBackslashPathsResolve()
{
    std::cout << "\n[Windows-authored manifest with backslashes → resolves]\n";
    QTemporaryDir dir;
    const QString archive    = dir.filePath("archive");
    const QString installDir = dir.filePath("install");
    QDir().mkpath(installDir);

    const QString manifestSrc = archive + "/00 W/W.omwscripts";
    writeFile(manifestSrc, "PLAYER: scripts\\W\\w.lua\n");
    writeFile(archive + "/00 W/scripts/W/w.lua", "return {}");

    fomod_scripts::installDeclaredScripts(manifestSrc, archive, installDir);

    check("backslash path normalized and resolved",
          QFileInfo::exists(installDir + "/scripts/W/w.lua"));
}

static void fomodscripts_testDeclaredScriptMergesIntoStagedCase()
{
    std::cout << "\n[declared script routes through resolveDest, merges case]\n";
    // A folder= entry already staged a lowercase "scripts/"; the manifest then
    // declares the same dir miscased ("Scripts\foo.lua"). resolveDest must merge
    // into the existing casing - the old installDir + "/" + scriptPath concat
    // this replaced would fork a case-variant "Scripts/" on a case-sensitive FS.
    QTemporaryDir dir;
    const QString archive    = dir.filePath("archive");
    const QString installDir = dir.filePath("install");
    QDir().mkpath(installDir + "/scripts");        // already staged, lowercase

    const QString manifestSrc = archive + "/00 W/W.omwscripts";
    writeFile(manifestSrc, "PLAYER: Scripts\\foo.lua\n");
    writeFile(archive + "/00 W/Scripts/foo.lua", "return {}");

    fomod_scripts::installDeclaredScripts(manifestSrc, archive, installDir);

    check("declared script merges into the staged lowercase scripts/",
          QFileInfo::exists(installDir + "/scripts/foo.lua"));
    check("no forked case-variant Scripts/ dir",
          !QDir(installDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot)
               .contains(QStringLiteral("Scripts")));
}

static void run_fomod_scripts()
{
    std::cout << "=== fomod_scripts::installDeclaredScripts ===\n";
    fomodscripts_testRescueFromManifestParent();
    fomodscripts_testRescueFromArchiveRoot();
    fomodscripts_testManyDeclarationsInOneManifest();
    fomodscripts_testCommentsAndBlanksIgnored();
    fomodscripts_testMissingDeclaredScriptIsSkipped();
    fomodscripts_testAlreadyInstalledFileIsLeftAlone();
    fomodscripts_testWindowsBackslashPathsResolve();
    fomodscripts_testDeclaredScriptMergesIntoStagedCase();
    std::cout << "\n";
}

static void fomodinstall_testEmptyFomodOutputFallsBack()
{
    std::cout << "\n[empty FOMOD output → EmptyFallback]\n";
    QTemporaryDir dir;
    const QString modsDir    = dir.filePath("mods");
    const QString extractDir = dir.filePath("mods/archive-stuff");
    const QString fomodPath  = extractDir + "/fomod_install";
    const QString rawModPath = extractDir;
    QDir().mkpath(fomodPath);       // empty FOMOD output
    writeFile(extractDir + "/plugin.esp", "raw plugin data");

    const auto r = fomod_install::promote(extractDir, rawModPath, fomodPath,
                                          /*titleHint=*/QString(), modsDir);

    check("outcome is EmptyFallback",
          r.outcome == fomod_install::PromoteOutcome::EmptyFallback);
    check("finalModPath is the raw extract",
          r.finalModPath == rawModPath);
    check("empty fomod_install folder was removed",
          !QFileInfo::exists(fomodPath));
    check("raw extract survives",
          QFileInfo::exists(extractDir + "/plugin.esp"));
    check("extractDirRemoved is false", !r.extractDirRemoved);
}

static void fomodinstall_testPromoteWithoutTitleReusesExtractDirName()
{
    std::cout << "\n[non-empty FOMOD + no title → lands at extractDir basename, wrapper removed]\n";
    QTemporaryDir dir;
    const QString modsDir    = dir.filePath("mods");
    const QString extractDir = dir.filePath("mods/archive-stuff");
    const QString fomodPath  = extractDir + "/fomod_install";
    QDir().mkpath(modsDir);
    writeFile(fomodPath + "/picked.esp", "content");
    writeFile(extractDir + "/02 NotPicked Patch/skip.esp", "unpicked variant");

    const auto r = fomod_install::promote(extractDir, extractDir, fomodPath,
                                          /*titleHint=*/QString(), modsDir);

    check("outcome is Promoted",
          r.outcome == fomod_install::PromoteOutcome::Promoted);
    check("finalModPath inherits the extractDir basename",
          r.finalModPath == QDir(modsDir).filePath("archive-stuff"),
          "got: " + r.finalModPath);
    check("picked file is at the relocated install",
          QFileInfo::exists(r.finalModPath + "/picked.esp"));
    check("unpicked sibling variant is GONE",
          !QFileInfo::exists(r.finalModPath + "/02 NotPicked Patch/skip.esp"));
    check("extractDirRemoved is true",
          r.extractDirRemoved);
    check("raw extractDir path no longer a directory outside the relocated install",
          !QFileInfo::exists(extractDir + "/fomod_install"));
}

static void fomodinstall_testPromoteWithTitleRenamesAndCleansWrapper()
{
    std::cout << "\n[non-empty FOMOD + title → rename + wrapper tidied]\n";
    QTemporaryDir dir;
    const QString modsDir    = dir.filePath("mods");
    const QString extractDir = dir.filePath("mods/archive-stuff");
    const QString fomodPath  = extractDir + "/fomod_install";
    QDir().mkpath(modsDir);
    writeFile(fomodPath + "/picked.esp", "content");

    const auto r = fomod_install::promote(extractDir, extractDir, fomodPath,
                                          "Distant Ebon Tower", modsDir);

    check("outcome is Promoted",
          r.outcome == fomod_install::PromoteOutcome::Promoted);
    check("finalModPath lands under modsDir with the title",
          r.finalModPath == QDir(modsDir).filePath("Distant Ebon Tower"),
          "got: " + r.finalModPath);
    check("renamed directory has the FOMOD file",
          QFileInfo::exists(r.finalModPath + "/picked.esp"));
    check("wrapper extractDir was removed", r.extractDirRemoved);
    check("extractDir gone on disk", !QFileInfo::exists(extractDir));
}

static void fomodinstall_testPromoteWithTitleCollisionAddsSuffix()
{
    std::cout << "\n[title collision → numeric suffix]\n";
    QTemporaryDir dir;
    const QString modsDir    = dir.filePath("mods");
    const QString extractDir = dir.filePath("mods/archive-stuff");
    const QString fomodPath  = extractDir + "/fomod_install";
    QDir().mkpath(modsDir);
    writeFile(modsDir + "/DET/preexisting.esp", "already here");
    writeFile(fomodPath + "/new.esp", "new content");

    const auto r = fomod_install::promote(extractDir, extractDir, fomodPath,
                                          "DET", modsDir);

    check("outcome is Promoted",
          r.outcome == fomod_install::PromoteOutcome::Promoted);
    check("finalModPath got a _2 suffix",
          r.finalModPath == QDir(modsDir).filePath("DET_2"),
          "got: " + r.finalModPath);
    check("preexisting DET untouched",
          QFileInfo::exists(modsDir + "/DET/preexisting.esp"));
    check("new install at DET_2",
          QFileInfo::exists(r.finalModPath + "/new.esp"));
}

static void fomodinstall_testPromoteNonexistentFomodPathFallsBack()
{
    std::cout << "\n[missing fomod_install path → EmptyFallback]\n";
    QTemporaryDir dir;
    const QString modsDir    = dir.filePath("mods");
    const QString extractDir = dir.filePath("mods/archive-stuff");
    const QString rawModPath = extractDir;
    QDir().mkpath(extractDir);
    writeFile(extractDir + "/plugin.esp", "raw");

    const auto r = fomod_install::promote(
        extractDir, rawModPath,
        extractDir + "/fomod_install_never_created",
        /*titleHint=*/QString(), modsDir);

    check("nonexistent fomodPath → EmptyFallback",
          r.outcome == fomod_install::PromoteOutcome::EmptyFallback);
    check("finalModPath is the raw extract",
          r.finalModPath == rawModPath);
    check("raw extract survives", QFileInfo::exists(extractDir + "/plugin.esp"));
    check("extractDirRemoved is false", !r.extractDirRemoved);
}

static void fomodinstall_testPromoteScrubsSiblingVariants()
{
    std::cout << "\n[Caldera-style sibling variants scrubbed on promote]\n";
    QTemporaryDir dir;
    const QString modsDir    = dir.filePath("mods");
    const QString extractDir = dir.filePath("mods/Caldera Priory-52898-2-2");
    const QString fomodPath  = extractDir + "/fomod_install";
    QDir().mkpath(modsDir);

    writeFile(extractDir + "/00 Core/Caldera Priory.ESP",             "core");
    writeFile(extractDir + "/01 Rocky West Gash Patch/rocky.esp",     "rocky");
    writeFile(extractDir + "/02 BCOM Rocky West Gash Patch/bcom.esp", "bcom-not-picked");
    writeFile(extractDir + "/03 Rocky WG Aggressively Compatible/agg.esp", "agg-not-picked");
    writeFile(extractDir + "/04 Remiros' Groundcover Patch/rem.esp",  "rem");
    writeFile(extractDir + "/05 Aesthesia Groundcover Patch/aes.esp", "aes");

    writeFile(fomodPath + "/00 Core/Caldera Priory.ESP",             "core");
    writeFile(fomodPath + "/01 Rocky West Gash Patch/rocky.esp",     "rocky");
    writeFile(fomodPath + "/04 Remiros' Groundcover Patch/rem.esp",  "rem");
    writeFile(fomodPath + "/05 Aesthesia Groundcover Patch/aes.esp", "aes");

    const auto r = fomod_install::promote(
        extractDir, extractDir, fomodPath,
        "Caldera Priory and the Depths of Blood and Bone", modsDir);

    check("outcome is Promoted",
          r.outcome == fomod_install::PromoteOutcome::Promoted);
    check("extractDirRemoved is true", r.extractDirRemoved);
    check("raw extractDir path no longer on disk",
          !QFileInfo::exists(extractDir));
    check("picked Core survives in final dir",
          QFileInfo::exists(r.finalModPath + "/00 Core/Caldera Priory.ESP"));
    check("picked Rocky survives",
          QFileInfo::exists(r.finalModPath + "/01 Rocky West Gash Patch/rocky.esp"));
    check("picked Remiros survives",
          QFileInfo::exists(r.finalModPath + "/04 Remiros' Groundcover Patch/rem.esp"));
    check("picked Aesthesia survives",
          QFileInfo::exists(r.finalModPath + "/05 Aesthesia Groundcover Patch/aes.esp"));
    check("UNPICKED BCOM variant is gone (the point of the scrub)",
          !QFileInfo::exists(r.finalModPath + "/02 BCOM Rocky West Gash Patch/bcom.esp"));
    check("UNPICKED Aggressively-Compatible variant is gone",
          !QFileInfo::exists(r.finalModPath + "/03 Rocky WG Aggressively Compatible/agg.esp"));
}

// What the wizard decided, carried out: the plan's copies in order, last
// writer wins, folder names folding case, the unfindable reported - and a
// destination that climbs out of the install dir refused, with nothing
// written where the app happens to be running.
static void fomodinstall_testExecuteCarriesOutThePlan()
{
    std::cout << "\n[execute: the plan, in order]\n";
    QTemporaryDir tmp, cwd;
    const QString root = tmp.filePath("archive");
    writeFile(root + "/00 Core/Mod.esp", "core");
    writeFile(root + "/00 Core/Meshes/a.nif", "a");
    writeFile(root + "/01 HD/textures/t.dds", QByteArray(100, 'h'));
    writeFile(root + "/02 Patch/Mod.esp", "patched");
    writeFile(root + "/03 Evil/escape.esp", "x");

    fomod_install::Plan plan;
    plan.archiveRoot = root;
    plan.installDir  = root + "/fomod_install";
    plan.copies = {
        {"00 core\\Mod.esp", "", false},          // Windows spelling, wrong case
        {"00 Core/Meshes", "meshes", true},
        {"01 HD", "", true},
        {"02 Patch/Mod.esp", "Mod.esp", false},    // overwrites the core's
        {"99 Missing/x.esp", "", false},
        {"03 Evil", "../outside", true},
    };

    const QString before = QDir::currentPath();
    QDir::setCurrent(cwd.path());
    FsProgress progress;
    const QStringList failed = fomod_install::execute(plan, &progress);
    QDir::setCurrent(before);

    const QString out = plan.installDir;
    check("a file lands by its own name", QFileInfo::exists(out + "/Mod.esp"));
    check("the later copy wins", readFile(out + "/Mod.esp") == "patched",
          QString::fromUtf8(readFile(out + "/Mod.esp")));
    check("a folder lands at its destination", QFileInfo::exists(out + "/meshes/a.nif"));
    check("a folder with no destination fills the root",
          QFileInfo::exists(out + "/textures/t.dds"));
    check("the missing source and the escape are reported",
          failed == QStringList({"99 Missing/x.esp", "03 Evil"}), failed.join(", "));
    check("nothing escaped the install dir",
          !QFileInfo::exists(tmp.filePath("outside"))
              && !QFileInfo::exists(root + "/outside"));
    check("nor landed in the working directory",
          QDir(cwd.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
    check("progress counted every byte it copied, and only those",
          progress.done == progress.total && progress.total == 4 + 1 + 100 + 7,
          QString::number(progress.done) + "/" + QString::number(progress.total));

    // Started afresh: a second run leaves no trace of the first.
    writeFile(out + "/stale.txt", "old");
    plan.copies = { {"00 Core/Mod.esp", "", false} };
    fomod_install::execute(plan);
    check("a rerun starts from an empty install dir", !QFileInfo::exists(out + "/stale.txt"));
}

static void run_fomod_install()
{
    std::cout << "=== fomod_install::promote ===\n";
    fomodinstall_testExecuteCarriesOutThePlan();
    fomodinstall_testEmptyFomodOutputFallsBack();
    fomodinstall_testPromoteWithoutTitleReusesExtractDirName();
    fomodinstall_testPromoteWithTitleRenamesAndCleansWrapper();
    fomodinstall_testPromoteWithTitleCollisionAddsSuffix();
    fomodinstall_testPromoteNonexistentFomodPathFallsBack();
    fomodinstall_testPromoteScrubsSiblingVariants();
    std::cout << "\n";
}

static void bain_mkdirs(const QString &p) { QDir().mkpath(p); }
static void bain_touch(const QString &p, const QByteArray &b = "x")
{
    QDir().mkpath(QFileInfo(p).absolutePath());
    QFile f(p);
    if (f.open(QIODevice::WriteOnly)) { f.write(b); f.close(); }
}
static QByteArray bain_readAll(const QString &p)
{
    QFile f(p);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

static void bain_testDetection()
{
    std::cout << "\n[looksLikeBain detection boundary]\n";

    {   // two numbered packages, each with data
        QTemporaryDir d;
        bain_touch(d.filePath("00 Core/meshes/a.nif"));
        bain_touch(d.filePath("01 Optional Textures/textures/b.dds"));
        check("two numbered packages -> BAIN", bain::looksLikeBain(d.path()));
        check("packages() returns 2", bain::packages(d.path()).size() == 2);
    }
    {   // fomod/ wins even when the layout is numbered
        QTemporaryDir d;
        bain_touch(d.filePath("00 Core/meshes/a.nif"));
        bain_touch(d.filePath("01 Optional/textures/b.dds"));
        bain_touch(d.filePath("fomod/ModuleConfig.xml"));
        check("fomod/ present -> NOT BAIN", !bain::looksLikeBain(d.path()));
    }
    {   // a top-level asset root is plain mod data, not packages
        QTemporaryDir d;
        bain_touch(d.filePath("00 Core/x.esp"));
        bain_mkdirs(d.filePath("meshes"));
        check("an asset-root sibling -> NOT BAIN", !bain::looksLikeBain(d.path()));
    }
    {   // one package plus its documentation is nothing to choose from
        QTemporaryDir d;
        bain_touch(d.filePath("00 Core/x.esp"));
        bain_touch(d.filePath("Docs/readme.txt"));
        check("single package + Docs -> NOT BAIN",
              !bain::looksLikeBain(d.path()));
    }
    {   // issue #2: Docs/ and Screenshots/ beside the packages
        QTemporaryDir d;
        bain_touch(d.filePath("00 Core/meshes/a.nif"));
        bain_touch(d.filePath("01 Optional/textures/b.dds"));
        bain_touch(d.filePath("Docs/readme.txt"));
        bain_touch(d.filePath("Screenshots/1.jpg"));
        check("packages + Docs + Screenshots -> BAIN", bain::looksLikeBain(d.path()));
        check("Docs/Screenshots are not offered", bain::packages(d.path()).size() == 2);
    }
    {   // unnumbered package folders that each hold mod data
        QTemporaryDir d;
        bain_touch(d.filePath("Core/meshes/a.nif"));
        bain_touch(d.filePath("Optional Textures/textures/b.dds"));
        check("unnumbered data folders -> BAIN", bain::looksLikeBain(d.path()));
        const auto pkgs = bain::packages(d.path());
        check("both offered, by name", pkgs.size() == 2
              && pkgs[0].name == "Core" && pkgs[1].name == "Optional Textures");
    }
    {   // one numbered package, one unnumbered data folder, one non-data extra
        QTemporaryDir d;
        bain_touch(d.filePath("00 Core/x.esp"));
        bain_touch(d.filePath("Optional HD/Data Files/textures/b.dds"));
        bain_touch(d.filePath("Tools/fix.exe"));
        check("numbered + unnumbered data folder -> BAIN", bain::looksLikeBain(d.path()));
        const auto pkgs = bain::packages(d.path());
        check("numbered first, non-data extra left out", pkgs.size() == 2
              && pkgs[0].name == "00 Core" && pkgs[1].name == "Optional HD");
    }
    {   // unnumbered folders without mod data are not a package set
        QTemporaryDir d;
        bain_touch(d.filePath("Docs/readme.txt"));
        bain_touch(d.filePath("Extras/notes.txt"));
        bain_touch(d.filePath("Tools/fix.exe"));
        check("no data anywhere -> NOT BAIN", !bain::looksLikeBain(d.path()));
    }
    {   // a plugin at top level is a plain mod, whatever the folders are called
        QTemporaryDir d;
        bain_touch(d.filePath("mod.esp"));
        bain_touch(d.filePath("00 Core/meshes/a.nif"));
        bain_touch(d.filePath("01 Optional/textures/b.dds"));
        check("top-level plugin -> NOT BAIN", !bain::looksLikeBain(d.path()));
    }
    {   // Morrowind's Data Files/ at top level is one mod
        QTemporaryDir d;
        bain_touch(d.filePath("Data Files/meshes/a.nif"));
        bain_touch(d.filePath("Extras/textures/x.dds"));
        bain_touch(d.filePath("Docs/readme.txt"));
        check("Data Files at top -> NOT BAIN", !bain::looksLikeBain(d.path()));
    }
    {   // one numbered folder = nothing to choose
        QTemporaryDir d;
        bain_touch(d.filePath("00 Core/x.esp"));
        check("single package -> NOT BAIN", !bain::looksLikeBain(d.path()));
    }
    {
        QTemporaryDir d;
        bain_touch(d.filePath("meshes/a.nif"));
        bain_touch(d.filePath("textures/b.dds"));
        check("plain meshes+textures -> NOT BAIN", !bain::looksLikeBain(d.path()));
    }
    {   // accepted false positive: all-numbered install-all mod (harmless, pre-checked)
        QTemporaryDir d;
        bain_touch(d.filePath("00 Core/Core.esm"));
        bain_touch(d.filePath("01 Faction Integration/FI.esp"));
        check("all-numbered install-all mod matches (accepted, all pre-checked)",
              bain::looksLikeBain(d.path()));
    }
    {
        check("nonexistent path -> NOT BAIN",
              !bain::looksLikeBain("/nonexistent/path/nrv_bain_test"));
    }
}

static void bain_testOrdering()
{
    std::cout << "\n[packages() numeric order]\n";
    QTemporaryDir d;
    bain_touch(d.filePath("10 Late/textures/z.dds"));
    bain_touch(d.filePath("02 Mid/textures/y.dds"));
    bain_touch(d.filePath("00 Core/textures/x.dds"));
    const auto pkgs = bain::packages(d.path());
    bool order = pkgs.size() == 3
              && pkgs[0].name.startsWith("00")
              && pkgs[1].name.startsWith("02")
              && pkgs[2].name.startsWith("10");
    check("00 < 02 < 10 (numeric, not lexical)", order,
          pkgs.size() == 3 ? (pkgs[0].name + "," + pkgs[1].name + "," + pkgs[2].name)
                           : QString("size=%1").arg(pkgs.size()));
}

static void bain_testStageMerge()
{
    std::cout << "\n[stage() merges chosen packages, last writer wins]\n";
    QTemporaryDir d;
    bain_touch(d.filePath("00 Core/meshes/x.nif"), "base");
    bain_touch(d.filePath("00 Core/meshes/keep.nif"), "keep");
    bain_touch(d.filePath("01 Patch/meshes/x.nif"), "patch");
    bain_touch(d.filePath("01 Patch/meshes/y.nif"), "new");
    bain_touch(d.filePath("02 Unwanted/meshes/z.nif"), "nope");

    const QString modPath = d.filePath("mod");   // the unpack, inside a temp dir
    QDir().mkpath(modPath);
    QDir(d.path()).rename("00 Core", "mod/00 Core");
    QDir(d.path()).rename("01 Patch", "mod/01 Patch");
    QDir(d.path()).rename("02 Unwanted", "mod/02 Unwanted");

    const QString staged = bain::stage(modPath, {"00 Core", "01 Patch"});
    check("stage returns a non-empty path", !staged.isEmpty(), staged);
    check("base-only file kept",
          QFileInfo::exists(staged + "/meshes/keep.nif"));
    check("patch's new file present",
          QFileInfo::exists(staged + "/meshes/y.nif"));
    check("unselected package NOT staged",
          !QFileInfo::exists(staged + "/meshes/z.nif"));
    check("later package overwrote earlier (last writer wins)",
          bain_readAll(staged + "/meshes/x.nif") == "patch",
          QString::fromUtf8(bain_readAll(staged + "/meshes/x.nif")));

    check("empty selection -> empty staged path",
          bain::stage(modPath, {}).isEmpty());
}

// Staging used to copy every picked file, one at a time, on the UI thread:
// Tamriel Data (HD)'s ~54,000 files froze the window for minutes. It moves
// them now - a package landing in an empty staging folder is a few renames -
// with the copy's results: last writer wins, folder names fold case, empty
// folders stay out, unpicked packages stay put.
static void bain_testStageMoves()
{
    std::cout << "\n[stage() moves the picked packages, with the copy's results]\n";
    QTemporaryDir d;
    const QString modPath = d.filePath("extract");
    bain_touch(modPath + "/00 Data Files/Tamriel_Data.esm", "esm");
    bain_touch(modPath + "/00 Data Files/Textures/tr/a.dds", "diffuse");
    bain_touch(modPath + "/00 Data Files/meshes/m.nif", "mesh");
    bain_touch(modPath + "/01 Normal Maps/textures/TR/a_n.dds", "normal");
    bain_touch(modPath + "/01 Normal Maps/Textures/tr/a.dds", "better diffuse");
    bain_touch(modPath + "/01 Normal Maps/Meshes", "a file where a folder is");
    QDir().mkpath(modPath + "/01 Normal Maps/scripts");       // empty
    bain_touch(modPath + "/02 Unpicked/textures/u.dds", "u");

    FsProgress progress;
    const QString staged = bain::stage(modPath, {"00 Data Files", "01 Normal Maps"}, &progress);

    check("staged inside the unpack, where no other install can share it",
          staged == modPath + "/.bain_stage", staged);
    check("the plugin is there", readFile(staged + "/Tamriel_Data.esm") == "esm");
    const QStringList top = QDir(staged).entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
    check("Textures and textures became one folder",
          top.contains("Textures") && !top.contains("textures"), top.join(", "));
    check("nested case variants merged too (TR into tr)",
          QFileInfo::exists(staged + "/Textures/tr/a_n.dds"));
    check("the later package won", readFile(staged + "/Textures/tr/a.dds") == "better diffuse",
          QString::fromUtf8(readFile(staged + "/Textures/tr/a.dds")));
    check("a file did not replace a folder", QFileInfo(staged + "/meshes").isDir()
          && QFileInfo::exists(staged + "/meshes/m.nif"));
    check("the empty folder stayed out", !QFileInfo::exists(staged + "/scripts"));
    check("the picked files were moved, not copied",
          !QFileInfo::exists(modPath + "/00 Data Files/Tamriel_Data.esm")
              && !QFileInfo::exists(modPath + "/01 Normal Maps/textures/TR/a_n.dds"));
    check("the unpicked package is untouched",
          QFileInfo::exists(modPath + "/02 Unpicked/textures/u.dds"));
    check("progress counted both packages",
          progress.done == 2 && progress.total == 2 && progress.percent() == 100);
}

static void run_bain()
{
    std::cout << "=== bain tests ===\n";
    bain_testDetection();
    bain_testOrdering();
    bain_testStageMerge();
    bain_testStageMoves();
    std::cout << "\n";
}

// ===== install_job: the file work of an install, on a worker =====

// A mods dir holding one unpacked archive: <mods>/<token>/... as the
// extractor leaves it.
struct JobFixture {
    QTemporaryDir tmp;
    QString mods, extract;
    JobFixture()
    {
        mods = tmp.filePath("mods");
        extract = mods + "/8674709d_2";
        QDir().mkpath(extract);
    }
};

static void installjob_testBain()
{
    std::cout << "\n[install_job: BAIN staged, promoted under its title]\n";
    JobFixture f;
    bain_touch(f.extract + "/00 Core/Mod.esm", "core");
    bain_touch(f.extract + "/01 Extra/textures/x.dds", "x");
    bain_touch(f.extract + "/02 Skip/textures/y.dds", "y");

    install_job::Work w;
    w.stage = install_job::Work::Stage::Bain;
    w.bainChosen = {"00 Core", "01 Extra"};
    w.extractDir = f.extract;
    w.modPath    = f.extract;
    w.modsDir    = f.mods;
    w.title      = "Tamriel Data (HD)";
    FsProgress progress;
    const auto r = install_job::run(w, &progress);

    check("installed", r.outcome == install_job::Result::Outcome::Installed);
    check("under its title", r.finalPath == f.mods + "/Tamriel Data (HD)", r.finalPath);
    check("with the picks", QFileInfo::exists(r.finalPath + "/Mod.esm")
                            && QFileInfo::exists(r.finalPath + "/textures/x.dds"));
    check("and not the rest", !QFileInfo::exists(r.finalPath + "/textures/y.dds"));
    check("the unpack has left its place", !QFileInfo::exists(f.extract));
    // Set aside, not deleted: a big unpack takes half a minute to delete on
    // NTFS, and the mod does not wait for it. The caller deletes it.
    check("it is handed back to delete in the background",
          r.leftovers == QStringList{f.extract + ".__deleting__"}
              && QFileInfo::exists(f.extract + ".__deleting__"),
          r.leftovers.join(", "));
    for (const QString &l : r.leftovers) QDir(l).removeRecursively();
    check("nothing else is left behind - no staging folder",
          QDir(f.mods).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)
              == QStringList{"Tamriel Data (HD)"},
          QDir(f.mods).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).join(", "));
    check("progress ended on the finishing phase",
          progress.currentPhase() == FsProgress::Phase::Finishing);
}

static void installjob_testNothingStaged()
{
    std::cout << "\n[install_job: picks that hold nothing install nothing]\n";
    JobFixture f;
    QDir().mkpath(f.extract + "/00 Empty");
    QDir().mkpath(f.extract + "/01 Also Empty");
    install_job::Work w;
    w.stage = install_job::Work::Stage::Bain;
    w.bainChosen = {"00 Empty"};
    w.extractDir = f.extract;
    w.modPath    = f.extract;
    w.modsDir    = f.mods;
    const auto r = install_job::run(w);
    check("reported as nothing staged",
          r.outcome == install_job::Result::Outcome::NothingStaged);
    check("the unpack is set aside to delete",
          !QFileInfo::exists(f.extract) && r.leftovers.size() == 1,
          r.leftovers.join(", "));
}

static void installjob_testFomodPlan()
{
    std::cout << "\n[install_job: a FOMOD plan, carried out and promoted]\n";
    JobFixture f;
    bain_touch(f.extract + "/Main/Mod.esp", "main");
    bain_touch(f.extract + "/Options/HD/textures/t.dds", "hd");
    bain_touch(f.extract + "/Options/SD/textures/t.dds", "sd");

    install_job::Work w;
    w.stage = install_job::Work::Stage::Fomod;
    w.fomodPlan.archiveRoot = f.extract;
    w.fomodPlan.installDir  = f.extract + "/fomod_install";
    w.fomodPlan.copies = { {"Main/Mod.esp", "", false}, {"Options/HD", "", true} };
    w.extractDir = f.extract;
    w.modPath    = f.extract;
    w.modsDir    = f.mods;
    w.title      = "Some Mod";
    const auto r = install_job::run(w);
    check("promoted under its title", r.finalPath == f.mods + "/Some Mod", r.finalPath);
    check("with the picked option", readFile(r.finalPath + "/textures/t.dds") == "hd");
    check("the unpicked option did not leak", !QFileInfo::exists(f.extract));

    // An installer that produced nothing: the raw unpack is what gets installed.
    JobFixture g;
    bain_touch(g.extract + "/Main/Mod.esp", "main");
    install_job::Work e = w;
    e.fomodPlan.archiveRoot = g.extract;
    e.fomodPlan.installDir  = g.extract + "/fomod_install";
    e.fomodPlan.copies = { {"Missing/x.esp", "", false} };
    e.extractDir = g.extract;
    e.modPath    = g.extract;
    e.modsDir    = g.mods;
    const auto empty = install_job::run(e);
    check("an empty result falls back to the raw unpack",
          empty.outcome == install_job::Result::Outcome::EmptyFallback
              && empty.finalPath == g.extract
              && QFileInfo::exists(g.extract + "/Main/Mod.esp"),
          empty.finalPath);
}

static void installjob_testMerge()
{
    std::cout << "\n[install_job: a Merge overlays the result on the existing mod]\n";
    JobFixture f;
    const QString target = f.mods + "/Existing Mod";
    bain_touch(target + "/Mod.esp", "old");
    bain_touch(target + "/textures/keep.dds", "keep");
    bain_touch(f.extract + "/Mod.esp", "new");
    bain_touch(f.extract + "/Textures/add.dds", "add");

    install_job::Work w;   // Stage::None: a plain archive
    w.extractDir  = f.extract;
    w.modPath     = f.extract;
    w.modsDir     = f.mods;
    w.mergeTarget = target;
    const auto r = install_job::run(w);
    check("registered at the target", r.merged && r.finalPath == target, r.finalPath);
    check("the new files win", readFile(target + "/Mod.esp") == "new");
    check("into the existing folder, whatever its case",
          QFileInfo::exists(target + "/textures/add.dds")
              && QFileInfo::exists(target + "/textures/keep.dds"));
    check("the merged unpack is set aside to delete",
          !QFileInfo::exists(f.extract)
              && r.leftovers == QStringList{f.extract + ".__deleting__"},
          r.leftovers.join(", "));

    // Shared with another profile: merged into a private copy instead.
    JobFixture g;
    const QString shared = g.mods + "/Shared Mod";
    bain_touch(shared + "/Mod.esp", "theirs");
    bain_touch(g.extract + "/Mod.esp", "mine");
    install_job::Work s;
    s.extractDir  = g.extract;
    s.modPath     = g.extract;
    s.modsDir     = g.mods;
    s.mergeTarget = shared;
    s.forkTo      = g.mods + "/Shared Mod_1";
    const auto fr = install_job::run(s);
    check("merged into the fork", fr.forked && fr.finalPath == s.forkTo
                                  && readFile(s.forkTo + "/Mod.esp") == "mine", fr.finalPath);
    check("the other profile's folder untouched", readFile(shared + "/Mod.esp") == "theirs");

    // The target vanished before the download finished: install as it is.
    JobFixture h;
    bain_touch(h.extract + "/Mod.esp", "new");
    install_job::Work v;
    v.extractDir  = h.extract;
    v.modPath     = h.extract;
    v.modsDir     = h.mods;
    v.mergeTarget = h.mods + "/Deleted Meanwhile";
    const auto vr = install_job::run(v);
    check("a vanished target means no merge", !vr.merged && vr.finalPath == h.extract,
          vr.finalPath);
}

static void run_install_job()
{
    std::cout << "=== install_job ===\n";
    installjob_testBain();
    installjob_testNothingStaged();
    installjob_testFomodPlan();
    installjob_testMerge();
    std::cout << "\n";
}

// ===== bain_hint: what a package name says it is for =====
//
// Names below are verbatim from a real mods folder. The point of this suite is
// not that the patches are found - it is that the things which are NOT patches
// are left alone.

using BV = bain::PackageVerdict;

static bain::PackageVerdict bh_judge(const QString &pkg,
                                     const QStringList &installed,
                                     const QString &own = {})
{
    return bain::judgeOne(pkg, {}, installed, {}, own);
}

static const char *bh_stateName(BV::State s)
{
    switch (s) {
        case BV::State::Installed: return "Installed";
        case BV::State::Missing:   return "Missing";
        default:                   return "Unknown";
    }
}

static void bh_check(const char *what, const QString &pkg,
                     const QStringList &installed, BV::State want,
                     const QString &own = {})
{
    const auto v = bh_judge(pkg, installed, own);
    check(what, v.state == want,
          QString("%1 -> %2 (target '%3', matched '%4')")
              .arg(pkg, QString::fromLatin1(bh_stateName(v.state)),
                   v.target, v.matched),
          QString::fromLatin1(bh_stateName(want)));
}

static void bainhint_testInstalled()
{
    std::cout << "\n[the mod a package patches is installed]\n";

    const QStringList modlist = {
        QStringLiteral("Tamriel Rebuilt 25.08.12"),
        QStringLiteral("Uncharted Artifacts"),
        QStringLiteral("Project Atlas"),
        QStringLiteral("Glow in the Dahrk"),
        QStringLiteral("Patch for Purists"),
    };

    bh_check("a double marker still finds the mod", "02 Patch - TR Patch",
             modlist, BV::State::Installed);
    bh_check("and the acronym bridges to the full name",
             "02 Patch - TR Patch", modlist, BV::State::Installed);
    bh_check("a plainly named patch", "01 Patch - Uncharted Artifacts",
             modlist, BV::State::Installed);

    // Measured false negative: "Atlas" is one word, so it only clears the bar
    // because the alias table vouches for it - and the alias is what reaches
    // "Project Atlas", which does not start with "Atlas".
    bh_check("a one-word target the table knows", "01 Atlas Patch",
             modlist, BV::State::Installed);

    // Measured false negative: the acronym found nothing on its own.
    bh_check("an acronym target", "01 GITD Patch", modlist,
             BV::State::Installed);
    bh_check("an acronym behind a qualifier", "01 - Vanilla GITD Patch",
             modlist, BV::State::Installed);

    // The residue is "Purists"; only the whole name answers.
    bh_check("a mod whose name contains the marker",
             "01 - Patch for Purists", modlist, BV::State::Installed);

    const auto v = bh_judge("02 Patch - TR Patch", modlist);
    check("and it reports which mod answered",
          v.matched == QStringLiteral("Tamriel Rebuilt 25.08.12"), v.matched);
}

static void bainhint_testMissing()
{
    std::cout << "\n[the mod a package patches is not installed]\n";

    // Ground truth from the archive that prompted this: OAAB Shipwrecks.
    const QStringList modlist = {
        QStringLiteral("Tamriel Rebuilt 25.08.12"),
        QStringLiteral("Uncharted Artifacts"),
        QStringLiteral("OAAB_Data"),
    };

    bh_check("four title-cased words read as a name",
             "03 Patch - Of Pillows and Peril", modlist, BV::State::Missing);
    // The case a master check gets wrong: that patch's plugin declares only
    // base game, Tamriel_Data and OAAB_Data, all of them present.
    bh_check("two title-cased words are enough",
             "04 Patch - Lush Synthesis", modlist, BV::State::Missing);
    bh_check("a known one-word target that is absent", "01 Atlas Patch",
             modlist, BV::State::Missing);

    const auto v = bh_judge("04 Patch - Lush Synthesis", modlist);
    check("and names the mod it wanted",
          v.target == QStringLiteral("Lush Synthesis"), v.target);
    check("from the name, not a master",
          v.source == BV::Source::Name);
}

static void bainhint_testSilence()
{
    std::cout << "\n[everything that is not a patch is left alone]\n";

    // The false positive: "OpenMW" is the engine. It lives in the game folder,
    // not the modlist, so the modlist cannot answer for it either way - and
    // without the stop-list it matches the first mod whose name starts OpenMW.
    bh_check("an engine name is not a mod", "03 OpenMW Patch",
             {QStringLiteral("OpenMW Skyrim Style Quest Notifications")},
             BV::State::Unknown);
    bh_check("nor is a script extender", "02 MWSE Patch",
             {QStringLiteral("MWSE")}, BV::State::Unknown);

    const QStringList some = {QStringLiteral("Tamriel Rebuilt")};
    bh_check("'Fix' is not a marker", "03 Chuzei Fix", some, BV::State::Unknown);
    bh_check("a lower-case residue is not a name",
             "05 - Patch for water removal", some, BV::State::Unknown);
    bh_check("one Title word the table cannot vouch for",
             "01 White suran patch", some, BV::State::Unknown);
    bh_check("an acronym nobody can vouch for", "03 TPOTAI patch", some,
             BV::State::Unknown);
    bh_check("no marker at all", "00 Core", some, BV::State::Unknown);
    bh_check("nor here", "01 Stratified Rocks", some, BV::State::Unknown);
    bh_check("nor a bare mod name", "02 - Atlas", some, BV::State::Unknown);

    // Confident enough to find, not confident enough to miss.
    bh_check("a one-word target stays silent when absent",
             "01 - Patch for Purists", some, BV::State::Unknown);

    std::cout << "\n[a package naming its own mod is not naming another]\n";
    bh_check("self-reference", "01 OAAB Patch", {QStringLiteral("Tamriel Rebuilt")},
             BV::State::Unknown, QStringLiteral("OAAB Grazelands"));

    std::cout << "\n[an empty modlist is evidence of nothing]\n";
    bh_check("nothing to ask", "04 Patch - Lush Synthesis", {},
             BV::State::Unknown);
}

static void bainhint_testAnchoring()
{
    std::cout << "\n[a short needle has to start the mod name]\n";
    // "OAABandoned Shack" is a real folder in the mods directory this was
    // measured against. Loosening the start-anchor to a bare word boundary
    // would report OAAB_Data as installed on the strength of it.
    bh_check("OAAB does not fire inside OAABandoned", "01 OAAB Patch",
             {QStringLiteral("OAABandoned Shack 1.1")}, BV::State::Missing);
    bh_check("and does fire when it opens the name", "01 OAAB Patch",
             {QStringLiteral("OAAB_Data")}, BV::State::Installed);
}

static void bainhint_testMasters()
{
    std::cout << "\n[a master the modlist cannot supply outranks the name]\n";

    const QSet<QString> have = {QStringLiteral("oaab_data.esm")};

    {   // Name says nothing; the plugin says everything.
        const auto v = bain::judgeOne("01 Optional Extras",
                                      {QStringLiteral("TR_Mainland.esm")},
                                      {QStringLiteral("Tamriel Rebuilt")},
                                      have);
        check("an unsatisfiable master is a miss on its own",
              v.state == BV::State::Missing);
        check("and the reason is the file, not a guess",
              v.master == QStringLiteral("TR_Mainland.esm"), v.master);
        check("reported as master evidence", v.source == BV::Source::Master);
    }
    {   // Satisfied masters must not vouch for anything - the lush3 shape.
        const auto v = bain::judgeOne("04 Patch - Lush Synthesis",
                                      {QStringLiteral("OAAB_Data.esm")},
                                      {QStringLiteral("OAAB_Data")}, have);
        check("satisfied masters do not veto the name verdict",
              v.state == BV::State::Missing && v.source == BV::Source::Name,
              QString::fromLatin1(bh_stateName(v.state)));
    }
    {   // Empty inventory = the pass is off, not "everything is missing".
        const auto v = bain::judgeOne("01 Optional Extras",
                                      {QStringLiteral("TR_Mainland.esm")},
                                      {QStringLiteral("Tamriel Rebuilt")}, {});
        check("an empty plugin inventory turns the master pass off",
              v.state == BV::State::Unknown);
    }
    {   // Hard evidence beats a name that says the mod is there.
        const auto v = bain::judgeOne("01 Patch - Uncharted Artifacts",
                                      {QStringLiteral("Nowhere.esm")},
                                      {QStringLiteral("Uncharted Artifacts")},
                                      have);
        check("a missing master outranks an installed-looking name",
              v.state == BV::State::Missing && v.source == BV::Source::Master);
    }
}

static void bainhint_testArchiveGuard()
{
    std::cout << "\n[the pass never leaves the archive with nothing ticked]\n";
    // stage() returns "" for an empty selection and the caller reads "" as a
    // cancel, so a pass confident about every package would abort the install.
    QTemporaryDir d;
    bain_touch(d.filePath("mod/01 Patch - Of Pillows and Peril/x.esp"));
    bain_touch(d.filePath("mod/02 Patch - Lush Synthesis/y.esp"));
    const auto pkgs = bain::packages(d.filePath("mod"));
    check("two packages found", pkgs.size() == 2);

    const auto v = bain::judgePackages(pkgs, {QStringLiteral("Tamriel Rebuilt")},
                                       {}, {});
    const bool allQuiet = std::all_of(v.cbegin(), v.cend(),
        [](const BV &x) { return x.state == BV::State::Unknown; });
    check("all-missing is downgraded to silence", allQuiet);
}

// A package name with no marker, but a bare "for"/"with" pointing at a mod.
//
// Every name here is verbatim from the real mods folder. The archive that
// prompted it is Death and Taxes, whose "01 Icons for OpenMW SSQN" carried no
// badge at all - neither "you have that" nor "you do not" - because the parser
// needed a "Patch"/"Addon" word before it would look.
//
// The gate being tested is the alias table. It is the only evidence a folder
// name offers, so a tail it cannot vouch for stays silent however name-shaped
// it looks; and a tail it CAN vouch for still loses when the vouching word is
// an engine, which lives in the game folder and can never be in a modlist.
static void bainhint_testBareJoin()
{
    std::cout << "\n[a bare \"for\" naming a mod the table knows]\n";

    const QStringList withSsqn = {
        QStringLiteral("OpenMW Skyrim Style Quest Notifications (SSQN)"),
        QStringLiteral("OAAB_Data-49042-2-6-2-1780155954"),
    };
    const QStringList withoutSsqn = {
        QStringLiteral("Tamriel Rebuilt 25.08.12"),
        QStringLiteral("Uncharted Artifacts"),
    };

    bh_check("the icons package finds the mod it is for",
             "01 Icons for OpenMW SSQN", withSsqn, BV::State::Installed);
    bh_check("and says so when the mod is not there",
             "01 Icons for OpenMW SSQN", withoutSsqn, BV::State::Missing);

    // The badge has to name the package's own target rather than the row that
    // answered, which here reached it through the SSQN alias.
    const auto v = bh_judge("01 Icons for OpenMW SSQN", withSsqn);
    check("the badge names the target",
          v.target == QStringLiteral("OpenMW SSQN"), v.target);
    check("and the tooltip can name the row that answered",
          v.matched == withSsqn[0], v.matched);

    bh_check("a join anywhere in the name is enough",
             "04 Riders - to use with OAAB Grazelands", withSsqn,
             BV::State::Installed);

    // -- and the silences, which are the point of the gate ---------------

    // The case the old comment named as the reason not to split at all. It
    // still says nothing, because "OpenMW" is a stop-word and the table does
    // not know it - a different mechanism, same answer.
    bh_check("an engine after the join is not a mod", "01 Icons for OpenMW",
             withSsqn, BV::State::Unknown);

    // The one false untick this gate prevents: MGE XE is in the alias table
    // AND in the stop-word list, so it cannot vouch. Without that, this grass
    // would start unticked against a tool no modlist can contain.
    bh_check("an engine cannot vouch for the tail either",
             "01 Grass for MGEXE and OpenMW", withoutSsqn, BV::State::Unknown);

    bh_check("a tail the table does not know stays silent",
             "01 Grass for Remiros' Groundcover", withoutSsqn,
             BV::State::Unknown);
    bh_check("however name-shaped it is",
             "01 GITD Telvanni Dormers Patch - for users of Sadrith Mora - SOP",
             withoutSsqn, BV::State::Unknown);

    // Whitespace is required on both sides of the join, so a name that merely
    // opens with "For" is not making a claim about a mod.
    bh_check("a leading For is not a join",
             "02 For WIP Detailed Correct UV Rocks", withoutSsqn,
             BV::State::Unknown);
    bh_check("nor is it when the rest looks like a name",
             "01 For Vanilla Rocks", withoutSsqn, BV::State::Unknown);

    // The marker path is untouched: these two answered before this change and
    // must answer identically now.
    bh_check("a marker still wins on its own", "01 SSQN Addon", withSsqn,
             BV::State::Installed);
    bh_check("and a stop-word target is still silent", "03 OpenMW Patch",
             withSsqn, BV::State::Unknown);
}

static void run_bain_hint()
{
    std::cout << "=== bain_hint tests ===\n";
    bainhint_testInstalled();
    bainhint_testMissing();
    bainhint_testSilence();
    bainhint_testAnchoring();
    bainhint_testMasters();
    bainhint_testArchiveGuard();
    bainhint_testBareJoin();
    std::cout << "\n";
}

// A Yes/No step only earns a modlist verdict when it is about another mod.
// Absence of a match is not evidence of absence, so the wording has to carry it.
// -- Patches named after the mod they patch --------------------------------
//
// Every option name below is real, read out of Vehicle Overhaul Continued's
// ModuleConfig.xml, whose "Mod Patches" group is eighteen options long and
// ships every one of them ticked.
static void run_fomod_patch_targets()
{
    std::cout << "=== fomod_hint (patchTargetsOf) tests ===\n";
    const QString grp = QStringLiteral("Mod Patches");
    const auto target = [&grp](const char *opt) {
        const QStringList t = fomod::patchTargetsOf(QString::fromUtf8(opt), grp);
        return t.isEmpty() ? QString() : t.first();
    };

    check("a plain patch names its mod",
          target("A Forest Patch") == QStringLiteral("A Forest"));
    check("and a longer one",
          target("Boston Airport Redux Patch")
              == QStringLiteral("Boston Airport Redux"));
    check("an apostrophe is part of the name",
          target("Survivalist's Bus Patch") == QStringLiteral("Survivalist's Bus"));
    check("initials survive",
          target("P.L.I. Dark Hollow Pond Patch")
              == QStringLiteral("P.L.I. Dark Hollow Pond"));

    // Authors put their notes AFTER the suffix, so the notes come off first.
    check("a trailing note is stripped",
          target("Boston Natural Surroundings Patch [Select Manually]")
              == QStringLiteral("Boston Natural Surroundings"));
    check("and so are two of them",
          target("Boston Natural Surroundings Patch (Green Ver) [Select Manually]")
              == QStringLiteral("Boston Natural Surroundings"));
    check("a trailing framework marker goes too",
          target("Anom's Sanctuary Hills Overhaul Patch (PRP)")
              == QStringLiteral("Anom's Sanctuary Hills Overhaul"));

    // A parenthesised acronym is the mod's other name, so it is kept as a
    // second candidate rather than thrown away.
    {
        const QStringList t = fomod::patchTargetsOf(
            QStringLiteral("Fallout Coniferous Revival (FCR) Patch"), grp);
        check("the acronym becomes a candidate of its own",
              t == QStringList{QStringLiteral("Fallout Coniferous Revival"),
                               QStringLiteral("FCR")},
              t.join(QStringLiteral(" | ")));
    }

    // A combined patch needs both mods, and the whole phrase leads because
    // "and" sits inside plenty of single mod names.
    {
        const QStringList t = fomod::patchTargetsOf(
            QStringLiteral("P.L.I. Dark Hollow Pond and Open Commonwealth Patch"), grp);
        check("a combined patch offers the whole phrase first",
              t.value(0) == QStringLiteral("P.L.I. Dark Hollow Pond and Open Commonwealth"),
              t.value(0));
        check("and each half after it",
              t.contains(QStringLiteral("P.L.I. Dark Hollow Pond"))
              && t.contains(QStringLiteral("Open Commonwealth")));
    }

    // -- and everything that must stay silent ------------------------------

    check("an option that is not a patch says nothing",
          fomod::patchTargetsOf(QStringLiteral("High Resolution Textures"), grp)
              .isEmpty());
    // The remainder has to be name-shaped. These describe what you are
    // installing, not a mod you are supposed to already have.
    check("a one-word remainder is not a mod name",
          fomod::patchTargetsOf(QStringLiteral("Optional Patch"), grp).isEmpty());
    check("nor is a wholly generic one",
          fomod::patchTargetsOf(QStringLiteral("Bug Fix Patch"), grp).isEmpty());
    check("one real word is enough to make it one",
          fomod::patchTargetsOf(QStringLiteral("Open Commonwealth Patch"), grp)
              == QStringList{QStringLiteral("Open Commonwealth")});

    // Both halves of the evidence are required: the group has to declare that
    // these are patches, or "Dark Mode Patch" reads as a missing mod.
    check("a group that never mentions patches gets no verdict",
          fomod::patchTargetsOf(QStringLiteral("Dark Mode Patch"),
                                QStringLiteral("Appearance Options")).isEmpty());
    check("the same option in a patch group does",
          !fomod::patchTargetsOf(QStringLiteral("Boston Airport Redux Patch"),
                                 QStringLiteral("Patches")).isEmpty());

    // patchTargetsInName: the same reading for a caller that will only act on
    // a HIT, so it needs neither the group's word nor a multi-word remainder.
    // Tactical Valtheim calls its group "Optional Files" and offers a
    // "Wintersun Patch" - unmarked on a list with Wintersun in it until this.
    check("a hit-only reader takes the name without the group's word",
          fomod::patchTargetsInName(QStringLiteral("Wintersun Patch"))
              == QStringList{QStringLiteral("Wintersun")});
    check("and the group's word still governs what may be called missing",
          fomod::patchTargetsOf(QStringLiteral("Wintersun Patch"),
                                QStringLiteral("Optional Files")).isEmpty());
    check("a generic remainder is no one's name, either way",
          fomod::patchTargetsInName(QStringLiteral("Optional Patch")).isEmpty() &&
              fomod::patchTargetsInName(QStringLiteral("Bug Fix Patch")).isEmpty());
    check("prose is not a name",
          fomod::patchTargetsInName(QStringLiteral("install the patch")).isEmpty());
    check("an option that is not a patch still says nothing",
          fomod::patchTargetsInName(QStringLiteral("High Resolution Textures"))
              .isEmpty());

    // The whole point, end to end against a modlist: the mods this Fallout 4
    // list actually holds keep their patch, and the ones it does not lose it.
    const QStringList installed{
        QStringLiteral("Commonwealth Iguanas"),
        QStringLiteral("Base Object Swapper"),
        QStringLiteral("Misery Island - Isles Of New England"),
    };
    const auto answers = [&](const char *opt) {
        for (const QString &t : fomod::patchTargetsOf(QString::fromUtf8(opt), grp))
            if (!mod_match::installedUnderAnyName(t, installed).isEmpty()) return true;
        return false;
    };
    check("a patch for a mod that IS installed is kept",
          answers("Commonwealth Iguanas Patch"));
    check("and so is one whose mod is there under a longer name",
          answers("Misery Island Patch"));
    check("a patch for a mod that is not installed is not",
          !answers("Mutant Menagerie Patch"));
    check("nor is one for a mod nothing on the list resembles",
          !answers("Diamond City Exterior Town Patch"));
}

// -- The previs group ------------------------------------------------------
//
// Vehicle Overhaul Continued, step 2 of 6, exactly as it appears:
//
//   Previs Plugins
//     ( ) Bethesda Previs
//     (o) PRP v81 Previs          <- the installer's default
//
// On a Fallout 4 list with no Previs Repair Pack, that default writes previs
// plugins keyed to a framework that is not there, and the user had to notice
// and switch it back by hand.
static void run_fomod_previs_baseline()
{
    std::cout << "=== fomod_hint (vanilla baseline) tests ===\n";
    using St = fomod::FrameworkChoice::State;
    const QStringList previs{ QStringLiteral("Bethesda Previs"),
                              QStringLiteral("PRP v81 Previs") };

    // The reported bug.
    {
        const auto c = fomod::chooseFrameworkOption(
            previs, { QStringLiteral("Commonwealth Iguanas"),
                      QStringLiteral("Base Object Swapper") });
        check("the group is recognised at all", !c.states.isEmpty());
        check("PRP is seen as a mod, and a missing one",
              c.states.value(1) == St::Missing);
        check("Bethesda Previs is the base game, not a mod to look up",
              c.states.value(0) == St::Baseline);
        check("so the base game's own previs is chosen", c.index == 0);
        check("and nothing is claimed to be installed", !c.anyInstalled);
    }

    // With PRP present the mod wins, so installing it later needs no further
    // work. Both spellings, since the alias is the whole point of the entry.
    for (const QString &name : { QStringLiteral("Previs Repair Pack"),
                                 QStringLiteral("PRP v81") }) {
        const auto c = fomod::chooseFrameworkOption(previs, { name });
        check(("PRP installed as \"" + name + "\" is found").toUtf8().constData(),
              c.states.value(1) == St::Installed && c.anyInstalled);
        check("and it is chosen over the base game", c.index == 1);
    }

    // knownModIn is what reads the mod out of a label carrying a version and a
    // category word.
    check("the acronym is read out of the option label",
          mod_aliases::knownModIn(QStringLiteral("PRP v81 Previs"))
              == QStringLiteral("PRP"));
    check("the base-game option names no mod",
          mod_aliases::knownModIn(QStringLiteral("Bethesda Previs")).isEmpty());
    // Case is the whole safety argument for a three-letter needle.
    check("a lower-case look-alike is not the acronym",
          mod_aliases::knownModIn(QStringLiteral("prp textures")).isEmpty());
    check("nor is it found inside a word",
          mod_aliases::knownModIn(QStringLiteral("PRPX Overhaul")).isEmpty());
    check("a full name still resolves",
          mod_aliases::knownModIn(QStringLiteral("Previs Repair Pack v81"))
              == QStringLiteral("Previs Repair Pack"));

    check("Bethesda Previs reads as the base game",
          fomod::isVanillaBaseline(QStringLiteral("Bethesda Previs")));
    check("and so does a vanilla option",
          fomod::isVanillaBaseline(QStringLiteral("Vanilla Previs")));
    check("an ordinary option does not",
          !fomod::isVanillaBaseline(QStringLiteral("High Resolution Textures")));

    // The guard that must survive: identification stays the price of entry, so
    // every exclusive group that names nothing recognisable is left alone.
    {
        const auto c = fomod::chooseFrameworkOption(
            { QStringLiteral("High Resolution Textures"),
              QStringLiteral("Low Resolution Textures") },
            { QStringLiteral("Anything") });
        check("a group naming no mod is not ours", c.states.isEmpty());
        check("and nothing is chosen in it", c.index == -1);
    }
    // A baseline alone is not enough either - without a framework to be missing
    // there is no question to answer.
    {
        const auto c = fomod::chooseFrameworkOption(
            { QStringLiteral("Bethesda Previs"),
              QStringLiteral("Sharper Previs") }, {});
        check("a baseline with no identifiable rival decides nothing",
              c.states.isEmpty() && c.index == -1);
    }
    // An explicit opt-out still outranks the baseline.
    {
        const auto c = fomod::chooseFrameworkOption(
            { QStringLiteral("Don't Install"), QStringLiteral("Bethesda Previs"),
              QStringLiteral("PRP v81 Previs") }, {});
        check("skip-entirely wins over build-against-vanilla", c.index == 0);
    }
    // Two options naming the SAME mod are a choice of which VERSION of it to
    // patch, not of framework, and the label says which. Lux step 8 on a list
    // that has USSEP: the tie used to fall to whichever came first, which is
    // the pre-update one.
    {
        const auto c = fomod::chooseFrameworkOption(
            { QStringLiteral("USSEP pre update version"),
              QStringLiteral("USSEP latest version") },
            { QStringLiteral("Unofficial Skyrim Special Edition Patch") });
        check("the latest version wins, not whichever came first", c.index == 1,
              QString::number(c.index));
    }
    {   // Listed the other way round, so it is the label deciding, not order.
        const auto c = fomod::chooseFrameworkOption(
            { QStringLiteral("USSEP latest version"),
              QStringLiteral("USSEP pre update version") },
            { QStringLiteral("Unofficial Skyrim Special Edition Patch") });
        check("and still the latest when it is listed first", c.index == 0,
              QString::number(c.index));
    }
    {
        check("current ranks ahead of old",
              fomod::versionRecencyRank(QStringLiteral("USSEP latest version")) <
                  fomod::versionRecencyRank(QStringLiteral("USSEP pre update version")));
        check("an unmarked label sits between them",
              fomod::versionRecencyRank(QStringLiteral("USSEP")) == 1);
    }
}

// -- One mod, with and without a framework ---------------------------------
//
// The real step 1 of Vehicle Overhaul Continued: an exclusive pair where the
// FOMOD defaults to the No-BOS half, on a list that has Base Object Swapper.
static void run_fomod_framework_variant()
{
    std::cout << "=== fomod_hint (framework variants) tests ===\n";
    const QStringList pair{
        QStringLiteral("Vehicle Overhaul Continued"),
        QStringLiteral("Vehicle Overhaul Continued (No BOS) [v1.2.2]") };

    // The reported bug: BOS installed, so the variant that uses it wins.
    {
        const auto v = fomod::chooseFrameworkVariant(
            pair, { QStringLiteral("Base Object Swapper") });
        check("the pair is recognised", v.pick >= 0);
        check("BOS resolves to its full name",
              v.framework == QStringLiteral("Base Object Swapper"));
        check("and it is seen as installed", v.installed);
        check("so the framework variant is picked", v.pick == 0);
    }
    // And the previs-shaped mirror: without BOS the No-BOS half exists for
    // exactly that list.
    {
        const auto v = fomod::chooseFrameworkVariant(
            pair, { QStringLiteral("Commonwealth Iguanas") });
        check("without BOS the No-BOS variant is picked", v.pick == 1);
        check("and nothing pretends it is installed", !v.installed);
    }

    // In modding, "BOS" is Base Object Swapper - the Brotherhood reading
    // lives in lore and content names, which is why the token resolves here
    // (a variant marker) and not in the global alias table (matched against
    // mod names, where the faction sense occurs).
    check("the marker names the framework",
          fomod::negatedModIn(pair[1]) == QStringLiteral("Base Object Swapper"));
    check("a spelled-out marker works too",
          fomod::negatedModIn(QStringLiteral("Foo (without Base Object Swapper)"))
              == QStringLiteral("Base Object Swapper"));
    check("and a hyphenated one",
          fomod::negatedModIn(QStringLiteral("Foo Non-BOS Edition"))
              == QStringLiteral("Base Object Swapper"));

    // The guard most worth pinning: an unresolvable token is a CONTENT
    // variant, and everything stays silent.
    check("No Clutter is not a framework",
          fomod::negatedModIn(QStringLiteral("Some Mod (No Clutter)")).isEmpty());
    {
        const auto v = fomod::chooseFrameworkVariant(
            { QStringLiteral("Some Mod"), QStringLiteral("Some Mod (No Clutter)") },
            { QStringLiteral("Base Object Swapper") });
        check("a content pair decides nothing", v.pick == -1);
    }
    // A negated option with no positive sibling is not a pair.
    {
        const auto v = fomod::chooseFrameworkVariant(
            { QStringLiteral("Completely Different Mod"),
              QStringLiteral("Some Mod (No BOS)") },
            { QStringLiteral("Base Object Swapper") });
        check("no sibling, no verdict", v.pick == -1);
    }

    // The regression that produced the screenshot: Pass G's mentioned-word
    // lookup identified the "(No BOS)" option AS Base Object Swapper -
    // installed, green tick, selected. A negated name is never the framework
    // it negates, so the framework-group chooser walks away from the pair.
    {
        const auto g = fomod::chooseFrameworkOption(
            pair, { QStringLiteral("Base Object Swapper") });
        check("the framework-group pass leaves a variant pair alone",
              g.states.isEmpty() && g.index == -1);
    }

    check("the token map answers BOS",
          mod_aliases::frameworkForToken(QStringLiteral("BOS"))
              == QStringLiteral("Base Object Swapper"));
    check("and CDF",
          mod_aliases::frameworkForToken(QStringLiteral("CDF"))
              == QStringLiteral("Container Distribution Framework"));
    check("and a full name answers for itself",
          mod_aliases::frameworkForToken(QStringLiteral("SkyPatcher"))
              == QStringLiteral("SkyPatcher"));
    check("but not arbitrary words",
          mod_aliases::frameworkForToken(QStringLiteral("Clutter")).isEmpty());
}

// -- An option that denies the mod it names --------------------------------
//
// Pandorable's NPCs asks "I have USSEP" / "I DON'T have USSEP", and both wore
// the green tick reading "Installed in your mod list, so this option will use
// it". negatedModIn could not catch it twice over: "DON'T" is not in its
// vocabulary, and it resolves only frameworks, which USSEP is not.
static void run_fomod_denied_mention()
{
    std::cout << "=== fomod_hint (an option that denies its own mention) ===\n";
    const auto neg = &fomod::mentionIsNegated;

    std::cout << "\n[the words in front of the mention]\n";
    check("DON'T have", neg(QStringLiteral("I DON'T have USSEP"),
                           QStringLiteral("USSEP")));
    check("don't have, lower case", neg(QStringLiteral("i don't have ussep"),
                                        QStringLiteral("USSEP")));
    check("do not have", neg(QStringLiteral("I do not have USSEP"),
                             QStringLiteral("USSEP")));
    check("the positive sibling is not negated",
          !neg(QStringLiteral("I have USSEP"), QStringLiteral("USSEP")));
    check("bracketed No, the shape negatedModIn already knew",
          neg(QStringLiteral("Vehicle Overhaul Continued (No BOS) [v1.2.2]"),
              QStringLiteral("BOS")));
    check("hyphenated Non-", neg(QStringLiteral("Foo Non-BOS Edition"),
                                 QStringLiteral("BOS")));
    check("without", neg(QStringLiteral("Foo without SkyUI"), QStringLiteral("SkyUI")));
    check("and in the installer's own language",
          neg(QStringLiteral("Parche sin USSEP"), QStringLiteral("USSEP")));

    std::cout << "\n[what must NOT read as a denial]\n";
    // A mod whose own name opens with the negation word. Nothing precedes the
    // mention, so there is nothing to deny it.
    check("a mod called No Grass In Objects does not deny itself",
          !neg(QStringLiteral("No Grass In Objects"),
               QStringLiteral("No Grass In Objects")));
    check("nor when something is said about it",
          !neg(QStringLiteral("Patch for No Grass In Objects"),
               QStringLiteral("No Grass In Objects")));
    check("a denial far away from the mention does not reach it",
          !neg(QStringLiteral("No ENB - compatibility patch for USSEP"),
               QStringLiteral("USSEP")));
    check("a mention that is not there is not negated",
          !neg(QStringLiteral("I DON'T have anything"), QStringLiteral("USSEP")));
    check("whole words only",
          !neg(QStringLiteral("No BOSS sorting"), QStringLiteral("BOS")));

    std::cout << "\n[the group it was reported from]\n";
    const QStringList pair{ QStringLiteral("I have USSEP"),
                            QStringLiteral("I DON'T have USSEP") };
    const QStringList haveIt{ QStringLiteral("Unofficial Skyrim Special Edition Patch (USSEP)") };
    using St = fomod::FrameworkChoice::State;
    {
        const auto c = fomod::chooseFrameworkOption(pair, haveIt);
        check("only the positive option is judged",
              c.states.value(0) == St::Installed && c.states.value(1) == St::Unknown);
        check("and it is the pick", c.index == 0, QString::number(c.index));
        check("with no tie to break", !c.brokeTie);
        check("the short name is the acronym, not the first word",
              c.shortNames.value(0) == QStringLiteral("USSEP"), c.shortNames.value(0));
        check("and the long name is spelled out",
              c.fullNames.value(0)
                  == QStringLiteral("Unofficial Skyrim Special Edition Patch"),
              c.fullNames.value(0));
        check("the three parallel lists stay in step",
              c.states.size() == c.fullNames.size()
                  && c.states.size() == c.shortNames.size());
        check("nothing is called absent", c.absentName.isEmpty());
    }
    {   // The other half of the question, which nothing used to answer.
        const auto c = fomod::chooseFrameworkOption(pair, { QStringLiteral("Lawless") });
        check("without the mod, the denial is the pick",
              c.index == 1, QString::number(c.index));
        check("and it says which mod you lack",
              c.absentName == QStringLiteral("Unofficial Skyrim Special Edition Patch"),
              c.absentName);
    }
}

// -- A requirement that ran into the next sentence -------------------------
//
// Whiterun Has Walls writes "REQUIRES BASE OBJECT SWAPPER\r\n This option
// makes use of...". simplified() flattened the line break to a space before
// the words were read, so the name had nothing to stop at: "SWAPPER" carries
// no punctuation, "This" is capitalised and joined it, and the run ended
// only at lowercase "option". "BASE OBJECT SWAPPER This" matches nothing.
static void run_fomod_requirement_sentence_end()
{
    std::cout << "=== fomod_hint: a line break ends a name ===\n";

    std::cout << "\n[the reported description, verbatim]\n";
    const QString real = QStringLiteral(
        "Author's Choice. REQUIRES BASE OBJECT SWAPPER\r\n This option makes "
        "use of Base Object Swapper to change the walls to their new one. "
        "\r\n It will replace the meshes only in Whiterun, nowhere else.");
    QStringList selfNamed;
    const QStringList got = fomod::requiredMods(real, QStringLiteral("No, use BOS instead"),
                                                QStringLiteral("Mesh replacement"),
                                                &selfNamed);
    check("the requirement is found", !got.isEmpty(), got.join(" | "));
    check("and stops at the line break",
          got.contains(QStringLiteral("BASE OBJECT SWAPPER")), got.join(" | "));
    check("never running on into the next sentence",
          !got.join(QLatin1Char(' ')).contains(QStringLiteral("This")), got.join(" | "));

    std::cout << "\n[a full stop still ends one, as it always did]\n";
    const QStringList dot = fomod::requiredMods(
        QStringLiteral("Requires Base Object Swapper. This option swaps things."),
        QStringLiteral("Opt"), QStringLiteral("Group"), nullptr);
    check("unchanged by the line-break rule",
          dot.contains(QStringLiteral("Base Object Swapper")), dot.join(" | "));
}

// -- A framework named as a trailing variant marker ------------------------
//
// "Somewhat Okay Snowdrifts - ... - Base Object Swapper" is a mod built FOR
// BOS, named the way a translation is named after its language. A needle of
// eight characters or more matches anywhere, so it answered for BOS itself -
// which would have told a user a framework was installed when it was not.
static void run_fomod_trailing_framework()
{
    std::cout << "=== mod_match: a framework in someone else's name ===\n";
    const QString bos = QStringLiteral("Base Object Swapper");

    const QStringList variantOnly{
        QStringLiteral("Somewhat Okay Snowdrifts - Blended Windhelm Bridge "
                       "Snowdrifts - Base Object Swapper"),
        QStringLiteral("Lawless - A Bandit Overhaul") };
    check("a variant built for it does not answer for it",
          mod_match::installedUnderAnyName(bos, variantOnly).isEmpty(),
          mod_match::installedUnderAnyName(bos, variantOnly));

    QStringList withReal = variantOnly;
    withReal << bos;
    check("the framework itself still does",
          mod_match::installedUnderAnyName(bos, withReal) == bos);

    // The guard on the guard: the rule is framework names only, because
    // "Author - Mod Name" is a real and common folder shape where the mod IS
    // the trailing part.
    check("an ordinary trailing name is untouched",
          mod_match::installedUnderAnyName(
              QStringLiteral("Trade and Barter"),
              {QStringLiteral("Kryptopyr - Trade and Barter")})
              == QStringLiteral("Kryptopyr - Trade and Barter"));
    check("and so is a framework leading a name",
          mod_match::installedUnderAnyName(
              bos, {QStringLiteral("Base Object Swapper - updated")})
              == QStringLiteral("Base Object Swapper - updated"));
}

// -- ENB, which lives beside the exe and means two things ------------------
//
// Lux Via offers "(ENB Light)" against "(No ENB light)" and the wizard said
// nothing, so the installer's default stood. The naive rule - no ENB, so pick
// No ENB light - is WRONG on a Community Shaders list: the ENB option only
// ships meshes carrying particle-light data, and Light Limit Fix (folded into
// CS at 1.4) is what renders them without ENB. Picking the other half throws
// away every candle.
static void run_fomod_enb_variant()
{
    std::cout << "=== enb_detect + fomod_hint (the ENB question) ===\n";

    std::cout << "\n[what counts as ENB beside the exe]\n";
    {
        QTemporaryDir dir;
        auto touch = [&](const QString &rel) {
            QFile f(dir.path() + "/" + rel);
            (void)f.open(QIODevice::WriteOnly);
            f.close();
        };
        using St = enb_detect::State;
        check("a root we can look in, with nothing in it, is a real Absent",
              enb_detect::inGameRoot(dir.path()) == St::Absent);
        check("a missing root decides nothing",
              enb_detect::inGameRoot(dir.path() + "/nope") == St::Unknown);
        check("and so does no root at all",
              enb_detect::inGameRoot(QString()) == St::Unknown);

        // ReShade drops the same filename, which is why the DLL alone is not
        // allowed to answer.
        touch(QStringLiteral("d3d11.dll"));
        check("a wrapper DLL on its own is not ENB",
              enb_detect::inGameRoot(dir.path()) == St::Absent);

        touch(QStringLiteral("enbseries.ini"));
        check("the DLL plus ENB's own ini is",
              enb_detect::inGameRoot(dir.path()) == St::Present);
    }
    {   // The presets folder answers too, and case never matters on a Linux
        // disk holding a Windows game's files.
        QTemporaryDir dir;
        QFile f(dir.path() + "/D3D11.DLL");
        (void)f.open(QIODevice::WriteOnly);
        f.close();
        QDir().mkpath(dir.path() + "/ENBSeries");
        check("a wrapper plus the presets folder, whatever the case",
              enb_detect::inGameRoot(dir.path()) == enb_detect::State::Present);
    }

    std::cout << "\n[the particle-light pair: Community Shaders answers it]\n";
    const QStringList lux{ QStringLiteral("Lux Resource Pack (ENB Light)"),
                           QStringLiteral("Lux Resource Pack (No ENB light)") };
    {   // The reported case: no ENB, Community Shaders present.
        const auto v = fomod::chooseEnbVariant(lux, /*enbPresent=*/false,
                                               /*enbKnown=*/true, /*particle=*/true);
        check("the pair is recognised", v.positiveIdx == 0 && v.negativeIdx == 1);
        check("and read as the particle-light question", v.particleFlavour);
        check("the ENB option is picked even with no ENB", v.pick == 0,
              QString::number(v.pick));
    }
    {
        const auto v = fomod::chooseEnbVariant(lux, false, true, false);
        check("without ENB and without Community Shaders, the other half wins",
              v.pick == 1, QString::number(v.pick));
    }
    {
        const auto v = fomod::chooseEnbVariant(lux, true, true, false);
        check("ENB installed picks the ENB half", v.pick == 0);
    }
    {   // Community Shaders settles this flavour on its own, so an unreadable
        // game folder is no obstacle.
        const auto v = fomod::chooseEnbVariant(lux, false, /*enbKnown=*/false, true);
        check("Community Shaders answers even with the game folder unknown",
              v.pick == 0);
        const auto q = fomod::chooseEnbVariant(lux, false, /*enbKnown=*/false, false);
        check("but with neither, an unknown game folder decides nothing",
              q.pick == -1 && q.positiveIdx == 0, QString::number(q.pick));
    }

    std::cout << "\n[the plain pair: Community Shaders is not ENB]\n";
    const QStringList plain{ QStringLiteral("ENB version"),
                             QStringLiteral("Non-ENB version") };
    {
        // The row that makes the distinction worth having. Water and glass
        // tuned for ENB's shaders do nothing under Community Shaders.
        const auto v = fomod::chooseEnbVariant(plain, false, true, /*particle=*/true);
        check("not the particle question", !v.particleFlavour);
        check("so Community Shaders does NOT vote for the ENB half",
              v.pick == 1, QString::number(v.pick));
        check("ENB installed still picks it",
              fomod::chooseEnbVariant(plain, true, true, false).pick == 0);
        check("and an unknown game folder decides nothing",
              fomod::chooseEnbVariant(plain, false, false, true).pick == -1);
    }

    std::cout << "\n[shapes this is not]\n";
    check("a three-way group is some other question",
          fomod::chooseEnbVariant({QStringLiteral("ENB"), QStringLiteral("No ENB"),
                                   QStringLiteral("Both")}, true, true, true).pick == -1);
    check("two denials are not a pair",
          fomod::chooseEnbVariant({QStringLiteral("No ENB light"),
                                   QStringLiteral("Without ENB")}, true, true, true).pick == -1);
    check("a lone mention is not a pair",
          fomod::chooseEnbVariant({QStringLiteral("ENB Light"),
                                   QStringLiteral("Performance")}, true, true, true).pick == -1);
    check("a group that never mentions ENB is left alone",
          fomod::chooseEnbVariant({QStringLiteral("2K"), QStringLiteral("4K")},
                                  true, true, true).pick == -1);
    // An opt-out is not a third answer to the question, so it does not
    // disqualify the pair - the distinction "Both" above is on the other
    // side of.
    check("but an opt-out beside the pair still answers",
          fomod::chooseEnbVariant({QStringLiteral("ENB Light"),
                                   QStringLiteral("No ENB light"),
                                   QStringLiteral("None")}, true, true, true).pick == 0);
}

// -- Which game build is installed -----------------------------------------
//
// Skyrim answers from the profile, because AE and SE are separate game ids.
// Fallout 4 cannot: one id, two runtimes, so the executable decides.
static void run_fomod_fallout4_runtime()
{
    std::cout << "=== fomod_hint (Fallout 4 runtime) tests ===\n";
    using RT = fomod::Runtime;
    const auto ver = [](int a, int b, int c) {
        pe_info::Version v; v.major = a; v.minor = b; v.build = c; v.valid = true;
        return v;
    };

    // The reported install, measured: Fallout4.exe reports 1.11.240.0 and
    // f4se_1_11_240.dll sits beside it. A rule written around the April-2024
    // "1.10.980" split alone reads this as the ORIGINAL game and recommends
    // the wrong file, which is why the boundary is "newer than 1.10.163".
    check("1.11.240 is the current runtime",
          fomod::runtimePreferenceForGame("fallout4", ver(1, 11, 240))
              == RT::Current);
    check("so is the first next-gen build",
          fomod::runtimePreferenceForGame("fallout4", ver(1, 10, 980))
              == RT::Current);
    check("the last pre-update build is legacy",
          fomod::runtimePreferenceForGame("fallout4", ver(1, 10, 163))
              == RT::Legacy);
    check("and anything older still is",
          fomod::runtimePreferenceForGame("fallout4", ver(1, 10, 26))
              == RT::Legacy);
    // No fact, no verdict - the silence the pass relies on.
    check("an unreadable version decides nothing",
          fomod::runtimePreferenceForGame("fallout4", {}) == RT::None);

    // Skyrim answers from the id only when there is no version to read. It
    // used to answer from the id always, which meant an SE profile sitting on
    // a patched 1.6+ install - the normal state of affairs, since SE and AE
    // are one install - kept being told 1.5.97 files were the right ones.
    check("Skyrim AE answers from its profile when the exe is unreadable",
          fomod::runtimePreferenceForGame("skyrimanniversaryedition") == RT::Current);
    check("Skyrim SE too",
          fomod::runtimePreferenceForGame("skyrimspecialedition") == RT::Legacy);
    check("but a readable version outranks the profile name",
          fomod::runtimePreferenceForGame("skyrimspecialedition", ver(1, 6, 640))
              == RT::Current);

    // The Fallout 4 vocabulary for the same split. "AE" is what the installer
    // that prompted this uses; the scene also writes NG / next gen.
    check("OG is the legacy side",
          fomod::classifyRuntimeVariant("OG", "fallout4") == RT::Legacy);
    check("AE is the current one",
          fomod::classifyRuntimeVariant("AE", "fallout4") == RT::Current);
    check("and so is NG",
          fomod::classifyRuntimeVariant("NG", "fallout4") == RT::Current);
    check("version numbers work too",
          fomod::classifyRuntimeVariant("For 1.10.163", "fallout4") == RT::Legacy
          && fomod::classifyRuntimeVariant("For 1.11.240", "fallout4") == RT::Current);
    // Without the game id the Fallout vocabulary must stay dormant, or "OG"
    // in a Skyrim option would start meaning something.
    check("OG says nothing without the Fallout 4 vocabulary",
          fomod::classifyRuntimeVariant("OG") == RT::None);
    check("while Skyrim's own names still classify",
          fomod::classifyRuntimeVariant("SSE v1.5.97 ('Special Edition')")
              == RT::Legacy);

    // The opt-out this group offers carries an explanation after a dash, so
    // the anchored test has to be given the leading token.
    check("a bare None is an opt-out",
          fomod::isOptOutLabel(QStringLiteral("None")));
    check("with its explanation attached it is not, until trimmed",
          !fomod::isOptOutLabel(QStringLiteral("None - install none of these"))
          && fomod::isOptOutLabel(
                 QStringLiteral("None - install none of these")
                     .section(QLatin1Char('-'), 0, 0)));

    // Fallout 4 in three builds. Necessity's NG-AE installer asks between
    // the two post-update builds - both the Current side - so a rule wanting
    // one option per side never fired, and the installer's first radio,
    // Next-Gen, stood on the 1.11.240 install that reported it.
    std::cout << "\n[the Fallout 4 build the game runs]\n";
    const QString fo4 = QStringLiteral("fallout4");
    const QStringList ngAe = {QStringLiteral("Next-Gen (1.10.984)"),
                              QStringLiteral("Anniversary (1.11.x)")};
    check("an Anniversary install picks the Anniversary build",
          fomod::chooseRuntimeOption(ngAe, fo4, ver(1, 11, 240)).pick == 1);
    check("a next-gen install the Next-Gen one",
          fomod::chooseRuntimeOption(ngAe, fo4, ver(1, 10, 984)).pick == 0);
    check("the first next-gen build too",
          fomod::chooseRuntimeOption(ngAe, fo4, ver(1, 10, 980)).pick == 0);
    {
        const auto og = fomod::chooseRuntimeOption(ngAe, fo4, ver(1, 10, 163));
        check("the original game gets neither, in a group still about runtimes",
              og.offersRuntimes && og.pick == -1);
    }

    // A mod page with a file per build. The side rule answered the first
    // Current file - the NG one - on an Anniversary install.
    const QStringList page = {QStringLiteral("Foo - OG"), QStringLiteral("Foo - NG"),
                              QStringLiteral("Foo - AE")};
    check("three builds: the Anniversary file on an Anniversary install",
          fomod::chooseRuntimeOption(page, fo4, ver(1, 11, 240)).pick == 2);
    check("the next-gen file on a next-gen one",
          fomod::chooseRuntimeOption(page, fo4, ver(1, 10, 984)).pick == 1);
    check("and the original on the original",
          fomod::chooseRuntimeOption(page, fo4, ver(1, 10, 163)).pick == 0);
    check("a version after a v counts",
          fomod::chooseRuntimeOption({"Foo v1.10.984", "Foo v1.11.240"}, fo4,
                                     ver(1, 11, 240)).pick == 1);

    // What the side rule settled, it still settles.
    const QStringList oldNecessity = {"OG", "AE", "None - install none of these"};
    check("the earlier Necessity installer still answers AE",
          fomod::chooseRuntimeOption(oldNecessity, fo4, ver(1, 11, 240)).pick == 1);
    check("an OG/NG pair on an Anniversary install answers NG, the nearer",
          fomod::chooseRuntimeOption({"OG", "NG"}, fo4, ver(1, 11, 240)).pick == 1);
    check("a name for two builds is the post-update side",
          fomod::chooseRuntimeOption({"NG/AE", "OG"}, fo4, ver(1, 11, 240)).pick == 0);
    {
        const auto lone =
            fomod::chooseRuntimeOption({"Foo AE", "Foo Extras"}, fo4, ver(1, 11, 240));
        check("one build alone is no runtime choice",
              !lone.offersRuntimes && lone.pick == -1);
    }
    // No fact, no verdict - not even the "None" option, which the old loop
    // took for the match when the preference itself was None.
    {
        const auto blind = fomod::chooseRuntimeOption(oldNecessity, fo4, {});
        check("an unreadable version picks nothing",
              blind.offersRuntimes && blind.pick == -1);
    }

    // Skyrim keeps answering from its profile, and never in Fallout 4 builds.
    const QStringList spid = {"SSE v1.6.629+ ('Anniversary Edition')",
                              "SSE v1.5.97 ('Special Edition')"};
    check("Skyrim still picks by profile",
          fomod::chooseRuntimeOption(spid, "skyrimanniversaryedition", {}).pick == 0
          && fomod::chooseRuntimeOption(spid, "skyrimspecialedition", {}).pick == 1);
    check("the Fallout 4 builds stay dormant there",
          !fomod::chooseRuntimeOption(ngAe, "skyrimanniversaryedition", {})
               .offersRuntimes);
}

// The probe that reads those facts off a real install.
static void run_game_runtime_probe()
{
    std::cout << "=== game_runtime::probe ===\n";
    QTemporaryDir dir;
    // The loader names the runtime it hooks in its own filename - which is
    // how F4SE is found at all, since script extenders are installed into the
    // game folder rather than through a mod manager.
    QFile dll(dir.filePath("f4se_1_11_240.dll"));
    check("fixture loader writes", dll.open(QIODevice::WriteOnly));
    dll.write("MZ");
    dll.close();

    const auto p = game_runtime::probe(dir.path(), QStringLiteral("Fallout4.exe"),
                                       QStringLiteral("f4se"));
    check("the extender is found", p.extenderPresent);
    check("and names its runtime",
          p.extender.major == 1 && p.extender.minor == 11 && p.extender.build == 240);
    // No exe in the fixture, so the game half stays unanswered rather than
    // inventing a version.
    check("a missing executable yields no version", !p.game.valid);

    const auto empty = game_runtime::probe(dir.path(), QStringLiteral("Fallout4.exe"),
                                           QStringLiteral("skse64"));
    check("a different extender is not found", !empty.extenderPresent);
    check("and an empty root decides nothing",
          !game_runtime::probe({}, {}, {}).extenderPresent);
}

static void run_fomod_hint()
{
    std::cout << "=== fomod_hint (asksAboutAnotherMod) tests ===\n";

    struct Case { const char *step; const char *group; bool wanted; };
    static const Case kCases[] = {
        // Asking after the user's existing setup.
        {"Tamriel Rebuilt", "Do you have Tamriel Rebuilt installed?",   true},
        {"Patches",         "Do you use OAAB_Data?",                    true},
        {"Compatibility",   "For users of Glow in the Dahrk",           true},
        {"",                "Are you using Correct UV Rocks?",          true},
        // The mod name splits the phrase, so only the clause tail gives it away.
        {"Graphic Herbalism", "Is Graphic Herbalism installed?",        true},
        {"Expansion Delay", "Expansion Delay already installed, or not?", true},
        {"MWSE",            "Do you run MWSE?",                         true},
        {"Ashfall",         "Pick Yes if you have Ashfall",             true},
        // A generic page title must no longer suppress the group's question.
        {"Options",         "If you use Ashfall, pick Yes",             true},
        // ModuleConfig.xml text keeps the author's line breaks.
        {"Ashfall",         "Do you\n    use Ashfall?",                 true},

        // Options belonging to the mod being installed. The reported bug is the
        // first one: a glow effect is not a mod, so it gets no verdict.
        {"Glow Effect", "Would you like the lanterns to use a glow effect?", false},
        {"Lantern Size",       "Do you want bigger lanterns?",          false},
        {"Texture Resolution", "2K or 1K?",                             false},
        {"Options",            "Choose your preferred variant",         false},
        {"Install Options",    "Select the parts you want",             false},
        {"Dust",               "Enable dust particles?",                false},
        // "installed" about this install, not about the user's setup.
        {"Meshes",             "Which meshes should be installed?",     false},
        {"Files",              "Select the files to be installed",      false},
        {"Optional",           "Nothing else gets installed.",          false},
    };

    std::cout << "\n[wording decides whether a Yes/No step is about another mod]\n";
    for (const Case &c : kCases) {
        const bool got = fomod::asksAboutAnotherMod(
            QString::fromUtf8(c.step), QString::fromUtf8(c.group));
        const QString label = QString::fromUtf8(c.group);
        check(c.wanted ? "about another mod" : "about this mod's own options",
              got == c.wanted, label);
    }
    std::cout << "\n";

    // -- classifyRuntimeVariant: which Skyrim runtime an option is built for --
    std::cout << "[runtime-pair options classify by version, words, then tokens]\n";
    using RT = fomod::Runtime;
    struct RtCase { const char *name; RT wanted; };
    static const RtCase kRt[] = {
        // The Spell Perk Item Distributor pair this was built from.
        {"SSE v1.6.629+ (\"Anniversary Edition\")",  RT::Current},
        {"SSE v1.5.97 (\"Special Edition\")",        RT::Legacy},
        // Version number alone is enough, in either spelling.
        {"1.6.1170",                                 RT::Current},
        {"DLL for 1.6.xxx",                          RT::Current},
        {"1.5.97 build",                             RT::Legacy},
        {"1_6_640",                                  RT::Current},
        // Words without a version.
        {"Anniversary Edition DLL",                  RT::Current},
        {"Special Edition (pre-AE update)",          RT::Legacy},   // version words beat the AE aside
        // Bare tokens, word-bounded: SSE must never read as SE.
        {"AE",                                       RT::Current},
        {"SE",                                       RT::Legacy},
        {"SSE",                                      RT::None},
        {"Base install",                             RT::None},
        // Both signals at once is not a side of a pair.
        {"1.5.97 - 1.6.317 bridge",                  RT::None},
        // Ordinary option names stay silent.
        {"2K Textures",                              RT::None},
        {"Yes",                                      RT::None},
    };
    for (const RtCase &c : kRt) {
        const auto got = fomod::classifyRuntimeVariant(QString::fromUtf8(c.name));
        check(c.wanted == RT::Current ? "reads as AE"
            : c.wanted == RT::Legacy ? "reads as SE" : "stays unclassified",
              got == c.wanted, QString::fromUtf8(c.name));
    }


    std::cout << "\n[options that require another mod]\n";
    {
        // Grand Solitude's SMIM Rotor - ships ticked, and installs a mesh
        // nothing loads correctly when SMIM is absent.
        const auto smim = fomod::requiredMods(
            "SMIM Rotor for Solitude Windmill. "
            "Required Static Mesh Improvement Mod - SMIM by Brumbek.");
        check("the required mod is found",
              smim.contains(QStringLiteral("Static Mesh Improvement Mod")),
              smim.join(QLatin1Char('|')));
        check("and so is its acronym",
              smim.contains(QStringLiteral("SMIM")), smim.join(QLatin1Char('|')));

        // Every OTHER requirement sentence in the author's mod corpus is about
        // the mod being installed, not another one. A keyword rule fires on
        // all three; these are the regression guards.
        check("\"Required for the mod to function\" names no mod",
              fomod::requiredMods(
                  "The core files for Voices of Vvardenfell. "
                  "Required for the mod to function.").isEmpty());
        check("\"only required file in the installer\" names no mod",
              fomod::requiredMods(
                  "Core Files for AATL_Data. Full package included, "
                  "only required file in the installer.").isEmpty());
        check("\"requires Materials set for OpenMW\" names no mod",
              fomod::requiredMods(
                  "1K Normals for new textures. For OpenMW support "
                  "(still requires Materials set for OpenMW)").isEmpty());

        // Other real phrasings.
        check("an article is skipped",
              fomod::requiredMods("Requires the Unofficial Skyrim Special Edition Patch to work.")
                  .contains(QStringLiteral("Unofficial Skyrim Special Edition Patch")));
        check("\"needs\" counts too",
              fomod::requiredMods("Needs JK's Skyrim installed first.")
                  .contains(QStringLiteral("JK's Skyrim")));
        check("a description with no requirement says nothing",
              fomod::requiredMods("Installs Ashfall compatible meshes.").isEmpty());
        check("empty in, empty out", fomod::requiredMods(QString()).isEmpty());

        // Grand Solitude's own required entry: "Required Main Files." under a
        // group called "Required", on an option called "Main files". Without
        // the self-reference guard this parsed as a missing mod named "Main
        // Files" and warned on the one option the user cannot deselect.
        check("a requirement naming the option itself is not another mod",
              fomod::requiredMods("Required Main Files.",
                                  "Main files", "Required").isEmpty());
        check("nor is one naming its group",
              fomod::requiredMods("Requires the Core Files.",
                                  "Core Files", "Options").isEmpty());
        check("installer boilerplate is not a mod either",
              fomod::requiredMods("Required Main Package.",
                                  "Whatever", "Options").isEmpty());
        // The guard is an EXACT match on purpose: "SMIM" has to survive on an
        // option called "SMIM Rotor", so containment would be far too eager.
        check("an acronym inside the option name still counts",
              fomod::requiredMods(
                  "SMIM Rotor for Solitude Windmill. Required Static Mesh "
                  "Improvement Mod - SMIM by Brumbek.",
                  "SMIM Rotor", "SMIM Rotor")
                  .contains(QStringLiteral("SMIM")));

    }




    std::cout << "\n[an exclusive group offering alternative frameworks]\n";
    {
        // Producers of Skyrim, verbatim.
        const QStringList group{QStringLiteral("Don't Install"),
                                QStringLiteral("Container Distribution Framework"),
                                QStringLiteral("SkyPatcher")};
        using St = fomod::FrameworkChoice::State;

        // Neither installed: the pre-selected framework writes config nothing
        // reads, so the opt-out is the only honest answer.
        {
            const auto c = fomod::chooseFrameworkOption(
                group, {QStringLiteral("Base Object Swapper")});
            check("opt-out chosen when no framework is installed", c.index == 0);
            check("and neither framework is claimed present", !c.anyInstalled);
            check("each missing one is marked",
                  c.states[1] == St::Missing && c.states[2] == St::Missing);
        }
        // Exactly one installed: that fact decides, no preference involved.
        {
            const auto c = fomod::chooseFrameworkOption(
                group, {QStringLiteral("Container Distribution Framework")});
            check("the installed one is chosen", c.index == 1);
            check("without invoking the tiebreak", !c.brokeTie);
        }
        {
            const auto c = fomod::chooseFrameworkOption(
                group, {QStringLiteral("SkyPatcher")});
            check("and the other way round", c.index == 2 && !c.brokeTie);
        }
        // Both installed: either works, so a documented order breaks the tie
        // and the UI is told that is what happened.
        {
            const auto c = fomod::chooseFrameworkOption(
                group, {QStringLiteral("Container Distribution Framework"),
                        QStringLiteral("SkyPatcher")});
            check("a tie is broken toward the more depended-upon framework",
                  c.index == 2, QString::number(c.index));
            check("and reported as a tiebreak, not as a verdict", c.brokeTie);
        }
        // An acronym in the modlist still counts as the same framework.
        {
            const auto c = fomod::chooseFrameworkOption(
                group, {QStringLiteral("CDF")});
            check("installed under its acronym", c.index == 1);
        }

        // A group whose options name nothing identifiable is left entirely
        // alone - the rule that keeps ordinary option names quiet.
        {
            const auto c = fomod::chooseFrameworkOption(
                {QStringLiteral("Default LOD"),
                 QStringLiteral("Distant windows do not glow")},
                {QStringLiteral("SkyPatcher")});
            check("an ordinary exclusive group is not touched",
                  c.states.isEmpty() && c.index == -1);
        }
        // No opt-out offered and nothing installed: nothing safe to pick, so
        // the author's default is left alone rather than guessed at.
        {
            const auto c = fomod::chooseFrameworkOption(
                {QStringLiteral("Container Distribution Framework"),
                 QStringLiteral("SkyPatcher")}, {QStringLiteral("SkyUI")});
            check("no opt-out and nothing installed leaves the default alone",
                  c.index == -1);
            check("but both are still marked missing",
                  c.states[0] == St::Missing && c.states[1] == St::Missing);
        }
    }

    std::cout << "\n[downloading the build for the wrong game version]\n";
    {
        // The real Scrambled Bugs mod page.
        const QStringList page{
            QStringLiteral("Scrambled Bugs - Anniversary Edition (1.6.629.0 and later)"),
            QStringLiteral("Scrambled Bugs - Anniversary Edition (1.6.318.0 to 1.6.353.0)"),
            QStringLiteral("Scrambled Bugs - Special Edition (1.5.97.0 and earlier)"),
            QStringLiteral("Vendor Respawn Fix"),
            QStringLiteral("Script Effect Archetype Crash Fix")};

        // On an AE profile, grabbing the 1.5.97 build is the mistake to catch.
        check("the Special Edition build is flagged on an AE profile",
              fomod::betterRuntimeFile(page[2], page, RT::Current)
                  == page[0], fomod::betterRuntimeFile(page[2], page, RT::Current));
        check("and the newest AE build is the one offered",
              fomod::betterRuntimeFile(page[2], page, RT::Current)
                  .contains(QStringLiteral("1.6.629")));

        // The right build says nothing at all.
        check("the AE build on an AE profile is fine",
              fomod::betterRuntimeFile(page[0], page, RT::Current).isEmpty());
        check("the older AE build is also fine - still 1.6.x",
              fomod::betterRuntimeFile(page[1], page, RT::Current).isEmpty());

        // Mirrored for an SE profile.
        check("the AE build is flagged on an SE profile",
              fomod::betterRuntimeFile(page[0], page, RT::Legacy) == page[2]);

        // A file whose name carries no version marking is not a verdict.
        check("an unmarked optional file says nothing",
              fomod::betterRuntimeFile(page[3], page, RT::Current).isEmpty());
        // Neither is a page that offers only one kind.
        check("nothing to switch to means silence",
              fomod::betterRuntimeFile(
                  page[2], {page[2], page[3]}, RT::Current).isEmpty());
        // And a profile with no runtime (Morrowind, Oldrim) never fires.
        check("a game with no runtime split is unaffected",
              fomod::betterRuntimeFile(page[2], page, RT::None).isEmpty());
        check("empty inputs are safe",
              fomod::betterRuntimeFile(QString(), page, RT::Current).isEmpty()
                  && fomod::betterRuntimeFile(page[2], {}, RT::Current).isEmpty());
    }

    std::cout << "\n[an option that is a patch FOR another mod]\n";
    {
        // Verbatim from Lively Farms' "Patches" group, where every entry is
        // one of these and none uses the word "required".
        const auto caco = fomod::requiredMods(
            "A integration patch for Complete Alchemy and Cooking Overhaul.");
        check("the patched mod is found",
              caco.contains(QStringLiteral("Complete Alchemy and Cooking Overhaul")),
              caco.join(QLatin1Char('|')));

        check("a short name works",
              fomod::requiredMods("An integration patch for Last Seed.")
                  .contains(QStringLiteral("Last Seed")));
        check("an apostrophe survives",
              fomod::requiredMods("A patch for Ryn's Farms.")
                  .contains(QStringLiteral("Ryn's Farms")));
        check("\"compatibility with\" counts too",
              fomod::requiredMods("Adds compatibility with Patch for Purists.")
                  .contains(QStringLiteral("Patch for Purists")));

        // A name must not run past a full stop into the next sentence. This
        // is what produced "Favor Jobs Overhaul Use" and would have warned
        // about a mod of that name.
        const auto favor = fomod::requiredMods(
            "An integration patch for Favor Jobs Overhaul. Use it only if you "
            "have chosen the \"Standard version\" of Lively Farms.");
        check("the name stops at the full stop",
              favor.contains(QStringLiteral("Favor Jobs Overhaul")),
              favor.join(QLatin1Char('|')));
        check("and nothing from the next sentence leaks in",
              !favor.join(QLatin1Char('|')).contains(QStringLiteral("Use")),
              favor.join(QLatin1Char('|')));

        // Two mods joined by "and" are genuinely ambiguous, so both the long
        // reading and the part before the connector are offered and either may
        // match the modlist.
        const auto combo = fomod::requiredMods(
            "A integration patch for CACO and SunHelm Survival and Needs. "
            "Select only this patch if you have both CACO and SunHelm installed.");
        check("the connector form is kept whole",
              combo.contains(QStringLiteral("CACO and SunHelm Survival and Needs")),
              combo.join(QLatin1Char('|')));
        check("and the leading name alone is offered",
              combo.contains(QStringLiteral("CACO")), combo.join(QLatin1Char('|')));

        // Ordinary prose about this mod's own files must stay quiet, "for"
        // and all.
        check("a texture description is not a patch requirement",
              fomod::requiredMods(
                  "New textures for the corkbulb plant; replaces "
                  "tx_cork_bulb_01 and tx_cork_bulb_02").isEmpty());

        check("CACO resolves to its full name",
              mod_aliases::aliasesFor("CACO")
                  .contains(QStringLiteral("Complete Alchemy and Cooking Overhaul")));
    }

    std::cout << "\n[scene acronyms]\n";
    {
        check("an acronym finds the full name",
              mod_aliases::aliasesFor("SMIM")
                  .contains(QStringLiteral("Static Mesh Improvement Mod")));
        check("and the full name finds the acronym",
              mod_aliases::aliasesFor("Static Mesh Improvement Mod")
                  .contains(QStringLiteral("SMIM")));
        check("lookup ignores case", !mod_aliases::aliasesFor("smim").isEmpty());
        check("an unknown mod has no aliases",
              mod_aliases::aliasesFor("Forfeoranna Heim SSE").isEmpty());

        // Game acronyms are excluded on purpose: "SSE" is the game and appears
        // in half the mod names on that Nexus page.
        check("the game's own acronym is not a mod alias",
              mod_aliases::aliasesFor("SSE").isEmpty()
                  && mod_aliases::aliasesFor("AE").isEmpty());

        const auto ex = mod_aliases::expand({QStringLiteral("SMIM")});
        check("expand keeps the original first",
              !ex.isEmpty() && ex.first() == QStringLiteral("SMIM"));
        check("and adds the other spelling",
              ex.contains(QStringLiteral("Static Mesh Improvement Mod")));
        check("expand does not duplicate",
              mod_aliases::expand({QStringLiteral("SMIM"),
                                   QStringLiteral("Static Mesh Improvement Mod")})
                  .size() == 2);
    }

    std::cout << "\n[profile id decides the preferred runtime]\n";
    check("skyrimanniversaryedition prefers AE",
          fomod::runtimePreferenceForGame("skyrimanniversaryedition") == RT::Current);
    check("skyrimspecialedition prefers SE",
          fomod::runtimePreferenceForGame("skyrimspecialedition") == RT::Legacy);
    check("Enderal SE runs the 1.5.97 engine",
          fomod::runtimePreferenceForGame("enderalspecialedition") == RT::Legacy);
    check("other games disable the pass",
          fomod::runtimePreferenceForGame("morrowind") == RT::None
          && fomod::runtimePreferenceForGame("skyrim") == RT::None);

    // ...but the executable outranks the name when we can read it. SE and AE
    // are one install patched to different builds, so a profile called
    // Special Edition routinely sits on a 1.6+ game. It used to be answered
    // Legacy, and every file recommendation after that named 1.5.97 builds
    // that cannot load. Measured on the install that prompted this: 1.7.104.
    {
        const auto ver = [](int a, int b, int c) {
            pe_info::Version v; v.major = a; v.minor = b; v.build = c; v.valid = true;
            return v;
        };
        check("an SE profile on a 1.7.104 install is AE in fact",
              fomod::runtimePreferenceForGame("skyrimspecialedition", ver(1, 7, 104))
                  == RT::Current);
        check("and on a 1.6 install too",
              fomod::runtimePreferenceForGame("skyrimspecialedition", ver(1, 6, 640))
                  == RT::Current);
        check("an AE profile on a 1.5.97 install is SE in fact",
              fomod::runtimePreferenceForGame("skyrimanniversaryedition", ver(1, 5, 97))
                  == RT::Legacy);
        check("a matching pair still agrees",
              fomod::runtimePreferenceForGame("skyrimanniversaryedition", ver(1, 7, 104))
                  == RT::Current
              && fomod::runtimePreferenceForGame("skyrimspecialedition", ver(1, 5, 97))
                  == RT::Legacy);
        check("an unreadable exe falls back to the profile name",
              fomod::runtimePreferenceForGame("skyrimspecialedition", {}) == RT::Legacy
              && fomod::runtimePreferenceForGame("skyrimanniversaryedition", {})
                  == RT::Current);
        check("Enderal SE follows its own install",
              fomod::runtimePreferenceForGame("enderalspecialedition", ver(1, 5, 97))
                  == RT::Legacy);
        check("and a game with no split is unaffected by a version",
              fomod::runtimePreferenceForGame("skyrim", ver(1, 9, 32)) == RT::None);
    }

    std::cout << "\n[cited mods: the evidence for a missing-mod warning]\n";
    {
        // Verbatim from An Addendum to Tamrielic Lore Data's ModuleConfig.xml -
        // the install that prompted this, where neither cited mod was present.
        const auto ash = fomod::citedMods(
            "Installs Ashfall (https://www.nexusmods.com/morrowind/mods/49057) "
            "compatible meshes. Use the HD version for the HD meshes.");
        check("finds the cited mod page", ash.size() == 1);
        check("closing paren is not swallowed into the id",
              !ash.isEmpty() && ash[0].modId == 49057);
        check("carries the game slug",
              !ash.isEmpty() && ash[0].game == QLatin1String("morrowind"));

        // The option in the same group that cites a different mod.
        const auto glow = fomod::citedMods(
            "Installs Glass Glowset (https://www.nexusmods.com/morrowind/mods/42762) "
            "Compatible Meshes (courtesy of 3deadgods).");
        check("a second option cites its own mod",
              glow.size() == 1 && glow[0].modId == 42762);

        // The quiet case, and the whole reason this is safe: an ordinary
        // option cites nothing, so it can never draw a warning. "Normal Maps"
        // matches no mod in the modlist either, and must stay silent.
        // A URL the author merely SUGGESTS is not a dependency. Verbatim from
        // Realistic Lighting Overhaul's "RLO Effects" module, which this
        // unticked on a list without SSE Fixes - a core module of the mod
        // being installed, dropped over a passing recommendation.
        check("a suggested mod is not a citation",
              fomod::citedMods(
                  "Improved candles, torches, and embers. Note: Smoke particle "
                  "effects may cause FPS drops on lower end CPUs. If you experience "
                  "FPS drops then try out this great new mod called \"SSE Fixes\" "
                  "found here: http://www.nexusmods.com/skyrimspecialedition/mods/10547")
                  .isEmpty());
        check("nor one behind \"I recommend\"",
              fomod::citedMods("I recommend https://www.nexusmods.com/skyrim/mods/1")
                  .isEmpty());
        check("nor an optional extra",
              fomod::citedMods("Optional: https://www.nexusmods.com/skyrim/mods/1")
                  .isEmpty());
        // But a requirement in the same sentence still counts, and so does a
        // plain statement of what the option is for.
        check("a stated requirement still counts",
              fomod::citedMods("Requires Ashfall, you can also try "
                               "https://www.nexusmods.com/morrowind/mods/49057")
                  .size() == 1);
        check("and a plain 'installs X' citation is untouched",
              fomod::citedMods("Installs Ashfall "
                               "(https://www.nexusmods.com/morrowind/mods/49057) "
                               "compatible meshes.").size() == 1);
        // The suggestion only disqualifies its OWN sentence.
        check("a suggestion does not silence the next sentence",
              fomod::citedMods("You could try something else. Requires "
                               "https://www.nexusmods.com/morrowind/mods/49057")
                  .size() == 1);

        check("ordinary option cites nothing", fomod::citedMods(
            "1K Normals for new textures. For OpenMW support "
            "(still requires Materials set for OpenMW)").isEmpty());
        check("empty description cites nothing",
              fomod::citedMods(QString()).isEmpty());
        check("prose naming a mod without linking it cites nothing",
              fomod::citedMods("Patch for Ashfall users.").isEmpty());

        // URL shapes seen in the wild.
        check("bare host with no scheme still parses",
              fomod::citedMods("see www.nexusmods.com/morrowind/mods/49057")
                  .size() == 1);
        check("trailing sentence period is stripped",
              fomod::citedMods("https://www.nexusmods.com/morrowind/mods/123.")
                  .size() == 1);
        check("a file link is still the mod page",
              fomod::citedMods("https://www.nexusmods.com/skyrim/mods/3863?tab=files")
                  .size() == 1);
        // A page that is not a mod page carries no mod id.
        check("non-mod nexus link is not a citation",
              fomod::citedMods("https://www.nexusmods.com/about/terms").isEmpty());

        // Two mods cited by one option: both are reported, deduplicated.
        const auto two = fomod::citedMods(
            "Needs https://www.nexusmods.com/morrowind/mods/49057 and "
            "https://www.nexusmods.com/morrowind/mods/42762 "
            "(again https://www.nexusmods.com/morrowind/mods/49057).");
        check("multiple citations are all reported", two.size() == 2);
    }

    std::cout << "\n[naming the missing mod]\n";
    {
        // Shape one: the options are named after the mod, the group is not.
        check("common prefix of option names names the mod",
              fomod::missingModLabel({"Ashfall", "Ashfall (HD)"},
                                     "Compatibility Options")
              == QLatin1String("Ashfall"));
        check("a lone option name is used as-is",
              fomod::missingModLabel({"Glass Glowset"}, "Compatibility Options")
              == QLatin1String("Glass Glowset"));

        // Shape two: the options are bare variants, so the group carries the
        // name. This is the shape in the screenshot that prompted the change.
        check("variant options fall back to the group name",
              fomod::missingModLabel({"Core", "HD"}, "Ashfall")
              == QLatin1String("Ashfall"));
        check("a two-letter shared prefix is not a mod name",
              fomod::missingModLabel({"HD", "HQ"}, "Ashfall")
              == QLatin1String("Ashfall"));

        // Separator debris must not survive the truncation.
        check("trailing separators are trimmed off the prefix",
              fomod::missingModLabel({"OAAB_Data - Core", "OAAB_Data - Extra"},
                                     "Group")
              == QLatin1String("OAAB_Data"));
        check("no usable name anywhere yields empty",
              fomod::missingModLabel({"HD", "HQ"}, QString()).isEmpty());
    }

    std::cout << "\n";
}

// Friend hook into buildUi() and the private button tree.
struct FomodWizardTestHook {
    // Parse a real ModuleConfig.xml off disk, which is the only way to reach
    // the decoding step - build() below starts from steps already parsed.
    static bool parseFile(const QString &archiveRoot, QList<FomodStep> *steps,
                          QString *modName)
    {
        FomodWizard w(archiveRoot);
        const bool ok = w.parse();
        if (steps)   *steps   = w.m_steps;
        if (modName) *modName = w.m_modName;
        return ok;
    }

    static FomodWizard *build(const QList<FomodStep> &steps,
                              const QString &prior = {},
                              const QStringList &installed = {},
                              const QStringList &installedUrls = {},
                              const QString &root = QStringLiteral("/tmp/nrv_fomod_ui_test"),
                              const QString &gameId = {},
                              const game_runtime::Probe &runtime = {})
    {
        auto *w = new FomodWizard(root);
        w->m_gameId  = gameId;
        w->m_runtime = runtime;
        w->m_steps            = steps;
        w->m_priorChoices     = prior;
        w->m_installedModNames = installed;
        for (const QString &u : installedUrls) {
            const auto ref = parseNexusModUrl(u);
            if (ref) w->m_installedNexusKeys.insert(
                ref->game.toLower() + u'/' + QString::number(ref->modId));
        }
        w->buildUi();
        return w;
    }

    static QAbstractButton *btn(FomodWizard *w, int si, int gi, int pi)
    { return w->m_buttons[si][gi][pi]; }

    static int pluginCount(FomodWizard *w, int si, int gi)
    { return w->m_buttons[si][gi].size(); }

    static QString collect(FomodWizard *w) { return w->collectChoices(); }
    // The nav buttons. Nothing in the suite had ever looked at them, because
    // until SelectAtLeastOne was enforced nothing could disable them.
    static QPushButton *nextBtn(FomodWizard *w)    { return w->m_nextBtn; }
    static QPushButton *installBtn(FomodWizard *w) { return w->m_installBtn; }
    static QStringList unsatisfied(FomodWizard *w, int page)
    { return w->unsatisfiedGroups(page); }
    static QStringList emptyOptional(FomodWizard *w)
    { return w->emptyOptionalGroups(); }

    static QString fomodRoot(const QString &p) { return FomodWizard::findFomodRoot(p); }

    static bool parseInto(FomodWizard *w) { return w->parse(); }
    static FomodWizard *make(const QString &root) { return new FomodWizard(root); }
    static void preview(FomodWizard *w, QAbstractButton *b) { w->showPreviewFor(b); }
    static void openFull(FomodWizard *w) { w->openFullImage(); }
    static const QList<FomodStep> &steps(FomodWizard *w) { return w->m_steps; }
    static QLabel *previewImage(FomodWizard *w)   { return w->m_previewImage; }
    static QLabel *previewCaption(FomodWizard *w) { return w->m_previewCaption; }
    static QWidget *previewPane(FomodWizard *w)   { return w->m_previewPane; }
    static fomod_install::Plan plan(FomodWizard *w) { return w->plannedInstall(); }
    static void keep(const QString &path, const QString &name)
    { FomodWizard::keepForCorpus(path, name); }
    static void setRequired(FomodWizard *w, const QList<FomodFile> &files,
                            const QList<FomodFile> &folders)
    { w->m_requiredFiles = files; w->m_requiredFolders = folders; }
    static void setPatterns(FomodWizard *w, const QList<FomodPattern> &p)
    { w->m_conditionalInstalls = p; }
    // For a wizard made with make() and parseInto(): what showAsync would
    // have handed it, then the dialog.
    static void setFacts(FomodWizard *w, const QString &gameId,
                         const game_runtime::Probe &runtime,
                         const fomod::FileStateFn &fileState)
    { w->m_gameId = gameId; w->m_runtime = runtime; w->m_fileState = fileState; }
    static void buildParsed(FomodWizard *w) { w->buildUi(); }
};

static FomodPlugin wizardui_mkPlugin(const QString &name, const QString &type = "Optional")
{
    FomodPlugin p;
    p.name = name;
    p.type = type;
    return p;
}

static FomodGroup wizardui_mkGroup(const QString &type, const QList<FomodPlugin> &plugins)
{
    FomodGroup g;
    g.name    = QStringLiteral("Group");
    g.type    = type;
    g.plugins = plugins;
    return g;
}

static QList<FomodStep> wizardui_oneGroup(const FomodGroup &g)
{
    FomodStep s;
    s.name = QStringLiteral("Step");
    s.groups.append(g);
    return { s };
}

// A named single-group Yes/No step, the shape Pass B reasons about.
static QList<FomodStep> wizardui_yesNoStep(const QString &stepName,
                                           const QString &groupName)
{
    FomodGroup g;
    g.name    = groupName;
    g.type    = QStringLiteral("SelectExactlyOne");
    g.plugins = { wizardui_mkPlugin("Yes"), wizardui_mkPlugin("No") };
    FomodStep s;
    s.name = stepName;
    s.groups.append(g);
    return { s };
}

// The visible explanation notes of a group - the grey QLabels the modlist
// passes insert under the options they judged. Order follows the layout.
static QStringList wizardui_notesOf(FomodWizard *w, int si, int gi)
{
    QStringList out;
    const int n = FomodWizardTestHook::pluginCount(w, si, gi);
    if (n == 0) return out;
    QWidget *box = FomodWizardTestHook::btn(w, si, gi, 0)->parentWidget();
    for (QLabel *l : box->findChildren<QLabel *>())
        out << l->text();
    return out;
}

// The synthetic "None" radio is the group-box QRadioButton that isn't a plugin
// button; nullptr for groups without one (SelectExactlyOne, checkboxes).
static QRadioButton *wizardui_findNoneRadio(FomodWizard *w, int si, int gi)
{
    const int n = FomodWizardTestHook::pluginCount(w, si, gi);
    if (n == 0) return nullptr;
    QWidget *box = FomodWizardTestHook::btn(w, si, gi, 0)->parentWidget();
    if (!box) return nullptr;
    QSet<QAbstractButton *> plugins;
    for (int pi = 0; pi < n; ++pi)
        plugins.insert(FomodWizardTestHook::btn(w, si, gi, pi));
    const auto radios = box->findChildren<QRadioButton *>();
    for (QRadioButton *r : radios)
        if (!plugins.contains(r)) return r;
    return nullptr;
}

static void wizardui_testFindFomodRoot()
{
    std::cout << "\n[findFomodRoot locates fomod/ under a wrapper]\n";
    {   // fomod/ at the root
        QTemporaryDir d;
        writeFile(d.filePath("fomod/ModuleConfig.xml"));
        check("direct fomod/ at root is found",
              FomodWizardTestHook::fomodRoot(d.path()) == d.path(),
              FomodWizardTestHook::fomodRoot(d.path()));
    }
    {   // Nexus wrapper + sibling file that suppresses the dive
        QTemporaryDir d;
        writeFile(d.filePath("Completionist Patch Hub-58523/fomod/ModuleConfig.xml"));
        writeFile(d.filePath("readme.txt"), "x");
        const QString want = d.filePath("Completionist Patch Hub-58523");
        check("fomod/ under a wrapper (with sibling file) is found",
              FomodWizardTestHook::fomodRoot(d.path()) == want,
              FomodWizardTestHook::fomodRoot(d.path()));
    }
    {
        QTemporaryDir d;
        writeFile(d.filePath("00 Core/meshes/x.nif"));
        check("no fomod/ anywhere returns empty",
              FomodWizardTestHook::fomodRoot(d.path()).isEmpty());
    }
    {   // fomod/ at two depths -> shallowest wins
        QTemporaryDir d;
        writeFile(d.filePath("fomod/ModuleConfig.xml"));
        writeFile(d.filePath("sub/fomod/ModuleConfig.xml"));
        check("shallowest fomod/ wins",
              FomodWizardTestHook::fomodRoot(d.path()) == d.path(),
              FomodWizardTestHook::fomodRoot(d.path()));
    }
}

// Pass B: the modlist verdict on Yes/No steps, and its absence.
static void wizardui_testModlistVerdict()
{
    const QString kPresent = QStringLiteral("currently present");
    const QString kAbsent  = QStringLiteral("not currently present");

    {   // The reported bug: an option of the mod itself, not a dependency.
        std::cout << "\n[a Yes/No step about this mod's own options gets no verdict]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_yesNoStep("Glow Effect",
                               "Would you like the lanterns to use a glow effect?"),
            {}, { "Glow in the Dahrk", "Better Bodies" });
        QAbstractButton *yes = FomodWizardTestHook::btn(w, 0, 0, 0);
        QAbstractButton *no  = FomodWizardTestHook::btn(w, 0, 0, 1);
        check("Yes carries no modlist claim",
              !yes->text().contains(kPresent), yes->text());
        check("No carries no modlist claim",
              !no->text().contains(kAbsent), no->text());
        check("the FOMOD's own default (Yes) survives", yes->isChecked());
        check("No is not pre-picked", !no->isChecked());
        delete w;
    }

    {   // Positive half: the match itself proves the step names a mod, so no
        // wording is needed. Underscore variant: step "OAAB_Data" -> "OAAB Data".
        std::cout << "\n[a named mod that IS in the modlist recommends Yes]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_yesNoStep("OAAB_Data", "OAAB_Data"),
            {}, { "OAAB Data", "Better Bodies" });
        QAbstractButton *yes = FomodWizardTestHook::btn(w, 0, 0, 0);
        QAbstractButton *no  = FomodWizardTestHook::btn(w, 0, 0, 1);
        check("Yes is recommended and picked",
              yes->isChecked() && yes->text().contains(kPresent), yes->text());
        check("No is untouched",
              !no->isChecked() && !no->text().contains(kAbsent), no->text());
        delete w;
    }

    {   // Negative half: absent from the modlist, but the question says it is
        // asking about the user's setup. A generic step title must not block it.
        std::cout << "\n[a mod the question asks after, and the modlist lacks, recommends No]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_yesNoStep("Options", "Do you use OAAB_Data?"),
            {}, { "Better Bodies" });
        QAbstractButton *yes = FomodWizardTestHook::btn(w, 0, 0, 0);
        QAbstractButton *no  = FomodWizardTestHook::btn(w, 0, 0, 1);
        check("No is recommended and picked",
              no->isChecked() && no->text().contains(kAbsent), no->text());
        check("Yes is untouched",
              !yes->isChecked() && !yes->text().contains(kPresent), yes->text());
        delete w;
    }

    {   // Helios, reported as a contradiction on screen: the step is named
        // after the mod and the group is the question about it. The group
        // name yields one needle - the whole question - and step+group yields
        // "True Storms Do", so neither matched a list that holds True Storms,
        // and No was recommended while the description pass had already
        // ticked Yes with "True Storms ✓" beside it.
        std::cout << "\n[the step names the mod and the group asks the question]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_yesNoStep("True Storms", "Do you use True Storms?"),
            {}, { "True Storms Special Edition - Thunder Rain and Weather Redone",
                  "Better Bodies" });
        QAbstractButton *yes = FomodWizardTestHook::btn(w, 0, 0, 0);
        QAbstractButton *no  = FomodWizardTestHook::btn(w, 0, 0, 1);
        check("Yes is recommended and picked",
              yes->isChecked() && yes->text().contains(kPresent), yes->text());
        check("and No makes no claim at all",
              !no->isChecked() && !no->text().contains(kAbsent), no->text());
        delete w;
    }

    {   // Same shape, mod absent: the step name must not invent a presence.
        std::cout << "\n[the same question, on a list without the mod]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_yesNoStep("True Storms", "Do you use True Storms?"),
            {}, { "Better Bodies" });
        QAbstractButton *yes = FomodWizardTestHook::btn(w, 0, 0, 0);
        QAbstractButton *no  = FomodWizardTestHook::btn(w, 0, 0, 1);
        check("No is recommended and picked",
              no->isChecked() && no->text().contains(kAbsent), no->text());
        check("Yes claims nothing", !yes->text().contains(kPresent), yes->text());
        delete w;
    }

    {   // The guard that keeps the new needle honest: a step called after the
        // installer's own parts is not a mod, however well it anchors. "Core"
        // would otherwise find "Core Impact Framework" exactly as it once did
        // in Legionary.
        std::cout << "\n[a step named for the installer's own parts is not a mod]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_yesNoStep("Core", "Install the core files?"),
            {}, { "Core Impact Framework (CIF)" });
        QAbstractButton *yes = FomodWizardTestHook::btn(w, 0, 0, 0);
        check("no modlist claim from a generic step name",
              !yes->text().contains(kPresent), yes->text());
        delete w;
    }
}

// The install that prompted this: An Addendum to Tamrielic Lore Data offers
// Ashfall-compatible meshes and pre-ticks a Glass Glowset option, with neither
// mod in the 412-mod list. Descriptions and mod ids are verbatim from its
// ModuleConfig.xml.
//
// The screenshot that prompted the second round: the Glass Glowset box sat
// TICKED with "Glass Glowset is not installed in this modlist" written along
// its own label. Warning and then installing anyway is the manager arguing
// with itself, so the verdict now moves the tick - both ways.
static void wizardui_testMissingCitedMod()
{
    const QString kAshfall =
        "Installs Ashfall (https://www.nexusmods.com/morrowind/mods/49057) "
        "compatible meshes. Use the HD version for the HD meshes.";
    const QString kGlowset =
        "Installs Glass Glowset (https://www.nexusmods.com/morrowind/mods/42762) "
        "Compatible Meshes (courtesy of 3deadgods).";
    const QString kNormals =
        "1K Normals for new textures. For OpenMW support "
        "(still requires Materials set for OpenMW)";

    // `type` matters here in a way it did not before: the reported options
    // ship Recommended, which is what puts the tick on screen.
    auto withDesc = [](const QString &name, const QString &desc,
                       const QString &type = QStringLiteral("Optional")) {
        FomodPlugin p = wizardui_mkPlugin(name, type);
        p.description = desc;
        return p;
    };

    std::cout << "\n[compatibility option for a mod that is not installed]\n";
    {
        FomodGroup g = wizardui_mkGroup("SelectAny", {
            withDesc("Ashfall",       kAshfall, "Recommended"),
            withDesc("Ashfall (HD)",  kAshfall, "Recommended"),
            withDesc("Glass Glowset", kGlowset, "Recommended"),
        });
        g.name = QStringLiteral("Compatibility Options");
        FomodStep st;
        st.name   = QStringLiteral("Compatibility Options");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st });

        const QString ash = FomodWizardTestHook::btn(w, 0, 0, 0)->text();
        check("warns on the option", ash.contains(QString::fromUtf8("⚠")), ash);
        check("names the missing mod", ash.contains("Ashfall is not installed"), ash);
        check("the HD variant warns too",
              FomodWizardTestHook::btn(w, 0, 0, 1)->text().contains("Ashfall is not installed"));
        check("each option names its own mod",
              FomodWizardTestHook::btn(w, 0, 0, 2)->text()
                  .contains("Glass Glowset is not installed"));

        // The reported bug: all three shipped Recommended, so all three were
        // ticked underneath their own "not installed" warning.
        check("the Recommended tick is taken off Ashfall",
              !FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        check("and off the HD variant",
              !FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        check("and off Glass Glowset, the one in the screenshot",
              !FomodWizardTestHook::btn(w, 0, 0, 2)->isChecked());
        check("the tooltip says the tick was moved and how to put it back",
              FomodWizardTestHook::btn(w, 0, 0, 2)->toolTip()
                  .contains(QStringLiteral("Unticked because")),
              FomodWizardTestHook::btn(w, 0, 0, 2)->toolTip());
        // Unticked, not disabled: a mod installed outside the manager is not
        // in the modlist and the user is the only one who knows that.
        check("the option stays settable",
              FomodWizardTestHook::btn(w, 0, 0, 2)->isEnabled());
        delete w;
    }

    std::cout << "\n[the same options once the mod IS installed]\n";
    {
        // Both ship Optional, i.e. unticked, so a tick here can only have come
        // from the modlist verdict.
        FomodGroup g = wizardui_mkGroup("SelectAny", {
            withDesc("Ashfall",       kAshfall),
            withDesc("Glass Glowset", kGlowset),
        });
        g.name = QStringLiteral("Compatibility Options");
        FomodStep st;
        st.name   = QStringLiteral("Compatibility Options");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st }, {}, {},
            { "https://www.nexusmods.com/morrowind/mods/49057" });

        check("no warning once the cited mod is installed",
              !FomodWizardTestHook::btn(w, 0, 0, 0)->text()
                  .contains(QString::fromUtf8("⚠")));
        check("the option for the installed mod is ticked",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        check("and says which mod put it there",
              FomodWizardTestHook::btn(w, 0, 0, 0)->text().contains("Ashfall"),
              FomodWizardTestHook::btn(w, 0, 0, 0)->text());
        check("the option for the other absent mod still warns",
              FomodWizardTestHook::btn(w, 0, 0, 1)->text()
                  .contains("Glass Glowset is not installed"));
        check("and stays off",
              !FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        delete w;
    }

    std::cout << "\n[options that cite nothing stay silent]\n";
    {
        // "Normal Maps" matches no mod in the modlist either. Without a
        // citation there is no evidence, so it must draw nothing - this is
        // the guard against the warning becoming noise on ordinary options,
        // and now against the tick moving on ordinary options too.
        FomodGroup g = wizardui_mkGroup("SelectAny",
                                        { withDesc("1K", kNormals, "Recommended") });
        g.name = QStringLiteral("Normal Maps");
        FomodStep st;
        st.name   = QStringLiteral("Compatibility Options");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st });
        check("no warning without a citation",
              !FomodWizardTestHook::btn(w, 0, 0, 0)->text()
                  .contains(QString::fromUtf8("⚠")));
        check("and the author's own default is left alone",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        delete w;
    }

    std::cout << "\n[variant options take the group's name]\n";
    {
        // The shape in the screenshot: a group called "Ashfall" whose options
        // are bare variants, so the mod name comes from the group.
        FomodGroup g = wizardui_mkGroup("SelectExactlyOne", {
            withDesc("Core", kAshfall),
            withDesc("HD",   kAshfall),
        });
        g.name = QStringLiteral("Ashfall");
        FomodStep st;
        st.name   = QStringLiteral("Compatibility Options");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st });
        check("group name names the mod",
              FomodWizardTestHook::btn(w, 0, 0, 0)->text()
                  .contains("Ashfall is not installed"),
              FomodWizardTestHook::btn(w, 0, 0, 0)->text());
        // Exclusive: unticking one means picking another, which is the user's
        // call. SelectExactlyOne forces the first option on, and it stays on.
        check("the radio selection is not touched",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        delete w;
    }

    std::cout << "\n[a cited mod installed without a Nexus URL is still installed]\n";
    {
        // The modlist has the mod, installed from a hand-dropped archive, so
        // no row recorded its page and the key set is empty. The variant
        // shape from the screenshot again: the label comes from the group,
        // and the group's name is what finds the row (2026-12-30).
        FomodGroup g = wizardui_mkGroup("SelectAny", {
            withDesc("Core", kAshfall),
            withDesc("HD",   kAshfall),
        });
        g.name = QStringLiteral("Ashfall");
        FomodStep st;
        st.name   = QStringLiteral("Compatibility Options");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st }, {}, { "Ashfall - Survival Sim" });
        const QString core = FomodWizardTestHook::btn(w, 0, 0, 0)->text();
        check("no warning: the row is in the list under its own name",
              !core.contains(QString::fromUtf8("⚠")), core);
        check("the option is ticked for it",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        check("and badged with the installer's name for the mod",
              core.contains(QString::fromUtf8("✅ Ashfall ✓")), core);
        check("the tooltip names the row that answered",
              FomodWizardTestHook::btn(w, 0, 0, 0)->toolTip()
                  .contains(QStringLiteral("as \"Ashfall - Survival Sim\"")),
              FomodWizardTestHook::btn(w, 0, 0, 0)->toolTip());
        check("the HD variant gets the same answer",
              FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked()
                  && !FomodWizardTestHook::btn(w, 0, 0, 1)->text()
                          .contains(QString::fromUtf8("⚠")));
        delete w;
    }

    std::cout << "\n[Pass C's own answer is not contradicted]\n";
    {
        // An option named for the mod: Pass C finds the row by name and
        // badges it "currently present". The citation has no key, and before
        // the fix the same row then read "Ashfall is not installed" and was
        // unticked - two answers to one question, the wrong one moving the tick.
        FomodGroup g = wizardui_mkGroup("SelectAny", {
            withDesc("Ashfall", kAshfall, "Recommended"),
        });
        g.name = QStringLiteral("Compatibility Options");
        FomodStep st;
        st.name   = QStringLiteral("Compatibility Options");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st }, {}, { "Ashfall - Survival Sim" });
        const QString t = FomodWizardTestHook::btn(w, 0, 0, 0)->text();
        check("Pass C's badge is there", t.contains("currently present"), t);
        check("and no 'not installed' beside it",
              !t.contains(QStringLiteral("not installed")), t);
        check("ticked", FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        delete w;
    }

    std::cout << "\n[the installer's own vocabulary vouches for nothing]\n";
    {
        // A group called "Main Files" with variant options citing a page: the
        // label is "Main Files", the installer naming its own parts, and a
        // modlist row called "Main Files Framework" is not that mod.
        FomodGroup g = wizardui_mkGroup("SelectAny", {
            withDesc("Core", kGlowset),
            withDesc("HD",   kGlowset),
        });
        g.name = QStringLiteral("Main Files");
        FomodStep st;
        st.name   = QStringLiteral("Compatibility Options");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st }, {}, { "Main Files Framework" });
        check("still reported missing",
              FomodWizardTestHook::btn(w, 0, 0, 0)->text().contains("not installed"),
              FomodWizardTestHook::btn(w, 0, 0, 0)->text());
        check("and not ticked", !FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        delete w;
    }

    std::cout << "\n[a stored choice does not put back a tick for a missing mod]\n";
    {
        // Re-installing the same FOMOD replays the previous run's choices. That
        // run may have been made against a modlist that HAD Glass Glowset; this
        // one does not, and the label says so, so the tick cannot come back.
        FomodGroup g = wizardui_mkGroup("SelectAny", {
            withDesc("Glass Glowset", kGlowset, "Recommended"),
        });
        g.name = QStringLiteral("Glass Glowset");
        FomodStep st;
        st.name   = QStringLiteral("Compatibility Options");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st }, QStringLiteral("0:0:0"));
        check("the prior tick loses to the modlist",
              !FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        delete w;
    }
}


// The reported case, end to end through the wizard: Grand Solitude's SMIM
// Rotor ships TICKED and needs a mod the user may not have.
static void wizardui_testRequiredModTogglesTheOption()
{
    const QString kDesc =
        "SMIM Rotor for Solitude Windmill. "
        "Required Static Mesh Improvement Mod - SMIM by Brumbek.";

    auto build = [&](const QStringList &installed) {
        FomodPlugin p = wizardui_mkPlugin("SMIM Rotor");
        p.description = kDesc;
        FomodGroup g = wizardui_mkGroup("SelectAny", { p });
        g.name = QStringLiteral("SMIM Rotor");
        FomodStep st;
        st.name   = QStringLiteral("Step 1 of 1");
        st.groups = { g };
        return FomodWizardTestHook::build({ st }, {}, installed);
    };

    std::cout << "\n[an option whose required mod is missing is unticked]\n";
    {
        auto *w = build({QStringLiteral("Alternate Start - Live Another Life"),
                         QStringLiteral("JK's Whiterun Outskirts")});
        auto *btn = FomodWizardTestHook::btn(w, 0, 0, 0);
        check("unticked", !btn->isChecked());
        check("and says which mod is missing",
              btn->text().contains(QStringLiteral("Static Mesh Improvement Mod")),
              btn->text());
        check("with a warning, not a recommendation",
              btn->text().contains(QString::fromUtf8("⚠")), btn->text());
        // The label stays short enough to read; the full sentence is a
        // tooltip. The long form ran off the end of the dialog.
        check("the label is short", btn->text().size() < 70, btn->text());
        check("and the tooltip carries the explanation",
              btn->toolTip().contains(QStringLiteral("unticked")), btn->toolTip());
        delete w;
    }

    std::cout << "\n[and ticked when it is installed]\n";
    {
        auto *w = build({QStringLiteral("Static Mesh Improvement Mod SE")});
        auto *btn = FomodWizardTestHook::btn(w, 0, 0, 0);
        check("ticked", btn->isChecked());
        check("and names the mod on the label",
              btn->text().contains(QStringLiteral("Static Mesh Improvement Mod")),
              btn->text());
        check("with the detail in the tooltip",
              btn->toolTip().contains(QStringLiteral("is installed")), btn->toolTip());
        delete w;
    }

    std::cout << "\n[the scene's acronym counts as the same mod]\n";
    {
        // Installed under its acronym only - the lookup has to bridge the two
        // spellings or it reports a dependency the user actually has.
        auto *w = build({QStringLiteral("SMIM")});
        check("ticked from the acronym alone",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        delete w;
    }

    std::cout << "\n[a three-letter acronym is an acronym too]\n";
    {
        // SMIM passing proved nothing about the rule: it is four characters,
        // and the needle builder dropped anything shorter. Three-letter names
        // are ordinary here - BOS, MOP - and one installed under its acronym
        // alone came back missing, so the option was unticked and labelled as
        // needing a mod sitting right there in the modlist.
        FomodPlugin p = wizardui_mkPlugin("Swapper Config");
        p.description = QStringLiteral("Requires Base Object Swapper to work.");
        FomodGroup g = wizardui_mkGroup("SelectAny", { p });
        g.name = QStringLiteral("Swapper Config");
        FomodStep st;
        st.name   = QStringLiteral("Step 1 of 1");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st }, {},
                                             {QStringLiteral("BOS")});
        check("ticked from the three-letter acronym alone",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked(),
              FomodWizardTestHook::btn(w, 0, 0, 0)->text());
        delete w;
    }

    std::cout << "\n[but a short needle still has to start the name]\n";
    {
        // The anchoring is what makes a three-letter needle safe to allow:
        // "BOS" may open a mod name, never sit inside one.
        FomodPlugin p = wizardui_mkPlugin("Swapper Config");
        p.description = QStringLiteral("Requires Base Object Swapper to work.");
        FomodGroup g = wizardui_mkGroup("SelectAny", { p });
        g.name = QStringLiteral("Swapper Config");
        FomodStep st;
        st.name   = QStringLiteral("Step 1 of 1");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build(
            { st }, {}, {QStringLiteral("Skyrim BOS Patch Collection")});
        check("not ticked by an acronym buried mid-name",
              !FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked(),
              FomodWizardTestHook::btn(w, 0, 0, 0)->text());
        delete w;
    }


    std::cout << "\n[a FOMOD's own required entry is not a missing mod]\n";
    {
        // Grand Solitude's Required group holds one option, "Main files",
        // described as "Required Main Files." That parsed as a missing mod
        // called "Main Files" and warned on the one option with no choice.
        FomodPlugin p = wizardui_mkPlugin("Main files", "Required");
        p.description = QStringLiteral("Required Main Files.");
        FomodGroup g = wizardui_mkGroup("SelectAll", { p });
        g.name = QStringLiteral("Required");
        FomodStep st;
        st.name   = QStringLiteral("Step 1 of 1");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st });
        const QString text = FomodWizardTestHook::btn(w, 0, 0, 0)->text();
        check("no warning on the installer's own required files",
              !text.contains(QString::fromUtf8("⚠")), text);
        delete w;
    }

    std::cout << "\n[an option with no stated requirement is left alone]\n";
    {
        FomodPlugin p = wizardui_mkPlugin("Parallax meshes");
        p.description = QStringLiteral("Optional parallax meshes for the walls.");
        FomodGroup g = wizardui_mkGroup("SelectAny", { p });
        g.name = QStringLiteral("Optional");
        FomodStep st;
        st.name = QStringLiteral("Step 1 of 1");
        st.groups = { g };
        auto *w = FomodWizardTestHook::build({ st });
        const QString text = FomodWizardTestHook::btn(w, 0, 0, 0)->text();
        check("no verdict of any kind",
              !text.contains(QString::fromUtf8("⚠"))
                  && !text.contains(QStringLiteral("is installed")), text);
        delete w;
    }
}


// The reported case end to end: Producers of Skyrim ships a framework
// pre-selected, and with neither installed that writes config nothing reads.
static void wizardui_testFrameworkGroup()
{
    auto build = [](const QStringList &installed) {
        FomodGroup g = wizardui_mkGroup("SelectExactlyOne", {
            wizardui_mkPlugin("Don't Install"),
            wizardui_mkPlugin("Container Distribution Framework"),
            wizardui_mkPlugin("SkyPatcher"),
        });
        g.name = QStringLiteral("Orc Stronghold Blacksmiths");
        FomodStep st;
        st.name   = QStringLiteral("Step 1 of 1");
        st.groups = { g };
        return FomodWizardTestHook::build({ st }, {}, installed);
    };

    std::cout << "\n[no framework installed: the opt-out is selected]\n";
    {
        auto *w = build({QStringLiteral("Base Object Swapper")});
        check("Don't Install is picked",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        check("the framework the FOMOD defaulted to is not",
              !FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        check("and it is marked missing",
              FomodWizardTestHook::btn(w, 0, 0, 1)->text()
                  .contains(QStringLiteral("not installed")),
              FomodWizardTestHook::btn(w, 0, 0, 1)->text());
        delete w;
    }

    std::cout << "\n[both installed: the tiebreak is explained, not asserted]\n";
    {
        auto *w = build({QStringLiteral("SkyPatcher"),
                         QStringLiteral("Container Distribution Framework")});
        check("SkyPatcher is picked",
              FomodWizardTestHook::btn(w, 0, 0, 2)->isChecked());
        const QString tip = FomodWizardTestHook::btn(w, 0, 0, 2)->toolTip();
        check("the tooltip says either would work",
              tip.contains(QStringLiteral("either would work")), tip);
        check("and does not claim the other is unstable",
              tip.contains(QStringLiteral("not because")), tip);
        delete w;
    }

    std::cout << "\n[only the one you have is picked]\n";
    {
        auto *w = build({QStringLiteral("Container Distribution Framework")});
        check("CDF chosen when it is the only one present",
              FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        delete w;
    }
}

// The arithmetic behind the full-size window, pinned against fixed numbers -
// it cannot be pinned against whatever monitor runs the tests.
static void run_fomod_scripted_installer()
{
    std::cout << "\n[a scripted (C#) FOMOD: not drivable, and its options named]\n";
    QTemporaryDir dir;

    // Fallout Character Overhaul 3.0's shape: a fomod/ with a C# installer and
    // no ModuleConfig.xml, the whole overhaul in Main/, options beside it.
    const QString root = dir.filePath("Fallout Character Overhaul");
    writeFile(root + "/fomod/script.cs", "class Script {}");
    writeFile(root + "/fomod/Test.csproj", "<Project/>");
    writeFile(root + "/FCOMaster.esm", "x");
    writeFile(root + "/Main/textures/a.dds", "x");
    writeFile(root + "/Hair Textures/textures/b.dds", "x");
    writeFile(root + "/TeethClean/textures/c.dds", "x");
    writeFile(root + "/textures/d.dds", "x");           // a real content folder
    writeFile(root + "/images/background.jpg", "x");    // the installer's artwork

    check("the wizard cannot drive it", !FomodWizard::hasFomod(root));
    check("but it is recognised as a scripted installer",
          FomodWizard::findScriptedFomodRoot(root) == root,
          FomodWizard::findScriptedFomodRoot(root));
    const QStringList opts = FomodWizard::scriptedFomodOptions(root);
    check("its options are named; content folders and artwork are not",
          opts == QStringList({"Hair Textures", "Main", "TeethClean"}),
          opts.join(", "));

    // A ModuleConfig.xml means the wizard drives it, whatever else fomod/ holds:
    // the two answers are never both yes.
    const QString drivable = dir.filePath("Normal Mod");
    writeFile(drivable + "/fomod/ModuleConfig.xml", "<config/>");
    writeFile(drivable + "/fomod/script.cs", "class Script {}");
    check("a drivable FOMOD is not reported as scripted",
          FomodWizard::hasFomod(drivable)
              && FomodWizard::findScriptedFomodRoot(drivable).isEmpty());

    // And a plain mod is neither.
    const QString plain = dir.filePath("Plain Mod");
    writeFile(plain + "/textures/x.dds", "x");
    check("a mod with no fomod at all is neither",
          !FomodWizard::hasFomod(plain)
              && FomodWizard::findScriptedFomodRoot(plain).isEmpty());
    check("nor is a folder that does not exist",
          FomodWizard::findScriptedFomodRoot(dir.filePath("Nowhere")).isEmpty());
}

// The script is read, not run: its Install*FromFomod calls and the comments
// above them are the installer's whole behaviour (fomod_fomm.h). The source
// below is written here in the shape the generator emits - no mod's file is
// shipped in this repository.
static void run_fomod_fomm_parse()
{
    std::cout << "\n[reading a FOMM scripted installer instead of running it]\n";

    const QString script = QStringLiteral(
        "using System;\n"
        "using fomm.Scripting;\n"
        "class Script : FalloutNewVegasBaseScript {\n"
        "    public static bool OnActivate() {\n"
        "        //Must Be Installed\n"
        "        InstallFolderFromFomod(\"Main/meshes\",\"meshes\");\n"
        "\n"
        "        InstallFolderFromFomod(\"Main\\\\textures\",\"textures\");\n"
        "        InstallFileFromFomod(\"FCOMaster.esm\");\n"
        "        //Teeth Textures - Clean - Page 2\n"
        "        InstallFolderFromFomod(\"TeethClean/textures\",\"textures\");\n"
        "        //Teeth Textures - Dirty - Page 2\n"
        "        InstallFolderFromFomod(\"TeethDirty/textures\",\"textures\");\n"
        "        //Other Options - No NPC Edits - Page 2\n"
        "        InstallFolderFromFomod(\"NoNPCEdits/FCOMaster.esm\",\"FCOMaster.esm\");\n"
        "        //Addons - Cut Option - Page 3\n"
        "        InstallFolderFromFomod(\"NotShipped/textures\",\"textures\");\n"
        "        //Populate Strings\n"
        "        return true;\n"
        "    }\n"
        "    private static void InstallFolderFromFomod(string srcPath, string destPath) { }\n"
        "    private static void InstallFileFromFomod(string srcPath) { }\n"
        "}\n");

    const QList<fomod_fomm::Option> opts = fomod_fomm::parse(script);
    check("one option per comment block, and the function definitions are not calls",
          opts.size() == 5, QString::number(opts.size()));
    if (opts.size() != 5) return;

    check("the block the installer always performs is marked so, with its three copies",
          opts[0].mandatory && opts[0].name.isEmpty() && opts[0].steps.size() == 3,
          opts[0].page + " / " + QString::number(opts[0].steps.size()));
    check("a Windows path is read as a path",
          opts[0].steps[1].src == QStringLiteral("Main/textures"), opts[0].steps[1].src);
    check("the page and the option are told apart, and 'Page N' is not part of the name",
          opts[1].page == QStringLiteral("Teeth Textures")
              && opts[1].name == QStringLiteral("Clean"),
          opts[1].page + " / " + opts[1].name);
    check("an option is not mandatory just because it follows one that is",
          !opts[1].mandatory && !opts[4].mandatory);
    check("its key survives a reinstall",
          opts[1].key() == QStringLiteral("Teeth Textures|Clean"), opts[1].key());
    check("a script with no such calls is not one of these installers",
          fomod_fomm::parse(QStringLiteral("class Script { }")).isEmpty()
              && fomod_fomm::parse(QString()).isEmpty());

    // What the plan holds is decided against the archive, not the script: a
    // source the archive lacks is dropped, and a FILE handed to the folder call
    // is copied as a file.
    QTemporaryDir dir;
    const QString root = dir.path();
    writeFile(root + "/Main/meshes/a.nif", "x");
    writeFile(root + "/Main/textures/b.dds", "x");
    writeFile(root + "/FCOMaster.esm", "x");
    writeFile(root + "/TeethClean/textures/c.dds", "x");
    writeFile(root + "/TeethDirty/textures/d.dds", "x");
    writeFile(root + "/NoNPCEdits/FCOMaster.esm", "x");   // the cut option is absent

    const auto bare = fomod_fomm::copiesFor(opts, {}, root);
    check("with nothing picked only the mandatory copies are planned, and the cut one is dropped",
          bare.size() == 3, QString::number(bare.size()));
    check("a folder is planned as a folder, at the destination the script names",
          bare.size() == 3 && bare[0].isFolder
              && bare[0].source == QStringLiteral("Main/meshes")
              && bare[0].destination == QStringLiteral("meshes"));
    check("a file is planned as a file, keeping its own name",
          bare.size() == 3 && !bare[2].isFolder
              && bare[2].source == QStringLiteral("FCOMaster.esm")
              && bare[2].destination.isEmpty());

    const auto picked = fomod_fomm::copiesFor(
        opts, {QStringLiteral("Teeth Textures|Clean"),
               QStringLiteral("Other Options|No NPC Edits")}, root);
    check("a picked option is added after the mandatory ones, so it overwrites them",
          picked.size() == 5
              && picked[3].source == QStringLiteral("TeethClean/textures")
              && picked[4].source == QStringLiteral("NoNPCEdits/FCOMaster.esm"),
          QString::number(picked.size()));
    check("a file given to the folder call is still copied as a file",
          picked.size() == 5 && !picked[4].isFolder && picked[4].destination.isEmpty());
    check("an option the user did not pick is not planned",
          !std::any_of(picked.cbegin(), picked.cend(),
                       [](const fomod_install::PlannedCopy &c) {
                           return c.source.startsWith(QStringLiteral("TeethDirty"));
                       }));
}

// The rest of what the script says: the call that installs a plugin, the
// variable each option is guarded by, and which options it treats as
// alternatives. Written here in the shape the generator emits.
static void run_fomod_fomm_exclusive()
{
    std::cout << "\n[the plugin call, the guards, and the options that exclude each other]\n";

    const QString script = QStringLiteral(
        "    public static void Main() {\n"
        "        //Must Be Installed\n"
        "        InstallFolderFromFomod(\"Main/meshes\",\"meshes\");\n"
        "        InstallFileFromFomod(\"FCOMaster.esm\");\n"
        "        //Addons - Animated Sweat Effect - Page 2\n"
        "        if (checkASE == true)\n"
        "        {\n"
        "            CopyDataFile(\"AnimatedSweatEffect/FCO - Sweat.esp\",\"FCO - Sweat\");\n"
        "            InstallFolderFromFomod(\"AnimatedSweatEffect/meshes\",\"meshes\");\n"
        "        }\n"
        "        //Addons - Glowing Ghouls - Page 2\n"
        "        if (checkGG == true)\n"
        "            CopyDataFile(\"GlowingGhouls/FCO - GlowingOne.esp\",\"FCO - GlowingOne.esp\");\n"
        "        //Teeth Textures - Clean - Page 2\n"
        "        if (checkCT == true)\n"
        "            InstallFolderFromFomod(\"TeethClean/textures\",\"textures\");\n"
        "        //Teeth Textures - Dirty - Page 2\n"
        "        if (checkDT == true)\n"
        "            InstallFolderFromFomod(\"TeethDirty/textures\",\"textures\");\n"
        "    }\n"
        "    //Teeth Textures - Clean Textures - Page 2\n"
        "    checkboxCT.Click += delegate(object sender, EventArgs args)\n"
        "    {\n"
        "        checkCT = buttonCheck(ref checkboxCT, checkCT);\n"
        "        if (checkDT == true)\n"
        "            checkDT = buttonCheck(ref checkboxDT, checkDT);\n"
        "    };\n"
        "    //Teeth Textures - Dirty Textures - Page 2\n"
        "    checkboxDT.Click += delegate(object sender, EventArgs args)\n"
        "    {\n"
        "        checkDT = buttonCheck(ref checkboxDT, checkDT);\n"
        "        if (checkCT == true)\n"
        "            checkCT = buttonCheck(ref checkboxCT, checkCT);\n"
        "    };\n"
        "    //Addons - Glowing Ghouls - Page 2\n"
        "    checkboxGG.Click += delegate(object sender, EventArgs args)\n"
        "    {\n"
        "        checkGG = buttonCheck(ref checkboxGG, checkGG);\n"
        "    };\n");

    const QList<fomod_fomm::Option> opts = fomod_fomm::parse(script);
    check("the handler section adds no options of its own", opts.size() == 5,
          QString::number(opts.size()));
    if (opts.size() != 5) return;

    // CopyDataFile is how an addon's PLUGIN is installed. Missing it made a
    // whole option install nothing: Glowing Ghouls is one such call and no more.
    check("an option that is only a plugin copy still has its step",
          opts[2].name == QStringLiteral("Glowing Ghouls") && opts[2].steps.size() == 1
              && !opts[2].steps[0].isFolder
              && opts[2].steps[0].src.endsWith(QStringLiteral("FCO - GlowingOne.esp")),
          opts[2].name + " / " + QString::number(opts[2].steps.size()));
    check("a braced block keeps every call in it, plugin and folder alike",
          opts[1].steps.size() == 2 && !opts[1].steps[0].isFolder && opts[1].steps[1].isFolder);

    check("each option carries the variable its block is guarded by",
          opts[1].var == QStringLiteral("checkASE")
              && opts[3].var == QStringLiteral("checkCT")
              && opts[4].var == QStringLiteral("checkDT"),
          opts[1].var + ", " + opts[3].var + ", " + opts[4].var);
    check("the block with no guard - the mandatory one - carries none",
          opts[0].var.isEmpty() && opts[0].mandatory);

    const QList<QSet<QString>> groups = fomod_fomm::exclusiveGroups(script, opts);
    check("the two options whose handlers untick each other are one group",
          groups.size() == 1 && groups[0].size() == 2
              && groups[0].contains(QStringLiteral("Teeth Textures|Clean"))
              && groups[0].contains(QStringLiteral("Teeth Textures|Dirty")),
          QString::number(groups.size()));
    check("a handler that touches only its own variable is not a group",
          groups.size() == 1
              && !groups[0].contains(QStringLiteral("Addons|Glowing Ghouls")));
    check("a script with no handlers at all has no groups",
          fomod_fomm::exclusiveGroups(QStringLiteral("//x\nInstallFileFromFomod(\"a.esp\");"),
                                      opts).isEmpty());

    // The one place the installer is knowingly not reproduced: a destination
    // that lost its suffix would land a plugin the game cannot see.
    QTemporaryDir dir;
    const QString root = dir.path();
    writeFile(root + "/AnimatedSweatEffect/FCO - Sweat.esp", "x");
    writeFile(root + "/AnimatedSweatEffect/meshes/a.nif", "x");
    const auto copies = fomod_fomm::copiesFor(opts, {QStringLiteral("Addons|Animated Sweat Effect")}, root);
    check("a plugin whose destination lost its extension keeps its own name",
          copies.size() == 2 && !copies[0].isFolder
              && copies[0].source == QStringLiteral("AnimatedSweatEffect/FCO - Sweat.esp")
              && copies[0].destination.isEmpty(),
          QString::number(copies.size()) + " / " + copies.value(0).destination);
}

// The strongest evidence an option carries: the masters its plugin declares.
// A patch for a mod you do not have says so in the file, whatever it is called.
static void run_fomod_fomm_masters()
{
    std::cout << "\n[the masters an option's plugin declares]\n";
    using State  = bain::PackageVerdict::State;
    using Source = bain::PackageVerdict::Source;

    // A TES4 header as plugins::readMasters reads it: "TES4", the field block's
    // size, the rest of the 24-byte header, then MAST/DATA pairs.
    const auto writePlugin = [](const QString &path, const QStringList &masters) {
        QByteArray fields;
        for (const QString &m : masters) {
            const QByteArray name = m.toLatin1() + '\0';
            fields += "MAST";
            fields += char(name.size() & 0xff);
            fields += char((name.size() >> 8) & 0xff);
            fields += name;
            fields += "DATA";
            fields += char(8);
            fields += char(0);
            fields += QByteArray(8, '\0');
        }
        const quint32 n = quint32(fields.size());
        QByteArray out = "TES4";
        out += char(n & 0xff);
        out += char((n >> 8) & 0xff);
        out += char((n >> 16) & 0xff);
        out += char((n >> 24) & 0xff);
        out += QByteArray(16, '\0');
        out += fields;
        writeFile(path, out);
    };

    const QString script = QStringLiteral(
        "        //Must Be Installed\n"
        "        InstallFileFromFomod(\"FCOMaster.esm\");\n"
        "        //Patches - Project Brazil - Page 3\n"
        "        if (checkPB == true)\n"
        "            CopyDataFile(\"Project Brazil/FCO - Project Brazil.esp\",\"FCO - Project Brazil.esp\");\n"
        "        //Addons - Animated Sweat Effect - Page 2\n"
        "        if (checkASE == true)\n"
        "            CopyDataFile(\"AnimatedSweatEffect/FCO - Sweat.esp\",\"FCO - Sweat.esp\");\n");

    const QList<fomod_fomm::Option> opts = fomod_fomm::parse(script);
    check("three options", opts.size() == 3, QString::number(opts.size()));
    if (opts.size() != 3) return;

    QTemporaryDir dir;
    const QString root = dir.path();
    writePlugin(root + "/FCOMaster.esm", {"FalloutNV.esm"});
    // The patch names the game, the mod it belongs to, and the mod it patches.
    writePlugin(root + "/Project Brazil/FCO - Project Brazil.esp",
                {"FalloutNV.esm", "ProjectBrazil.esm", "FCOMaster.esm"});
    writePlugin(root + "/AnimatedSweatEffect/FCO - Sweat.esp", {"FalloutNV.esm"});

    const QSet<QString> game{QStringLiteral("falloutnv.esm")};
    const QStringList foreign = fomod_fomm::foreignMasters(opts[1], opts, root, game);
    check("only the third-party master is foreign: the game's and the mod's own are not",
          foreign == QStringList{QStringLiteral("ProjectBrazil.esm")},
          foreign.join(", "));
    check("an option whose plugin needs nothing outside has no foreign masters",
          fomod_fomm::foreignMasters(opts[2], opts, root, game).isEmpty());
    check("and neither has one with no plugin at all",
          fomod_fomm::foreignMasters(opts[0], opts, root, game).isEmpty());

    const auto at = [](const QList<fomod_fomm::Verdict> &v, int i) { return v.value(i).mod; };

    // The modlist has neither mod: the patch's parent file is unsatisfiable.
    const QSet<QString> without{QStringLiteral("falloutnv.esm"), QStringLiteral("fcomaster.esm")};
    const auto lacking = fomod_fomm::judge(opts, root, {QStringLiteral("Ojo Bueno")},
                                           QStringLiteral("Fallout Character Overhaul"),
                                           without, game);
    check("a patch whose master nothing provides is Missing, by the FILE not the name",
          at(lacking, 1).state == State::Missing && at(lacking, 1).source == Source::Master
              && at(lacking, 1).master == QStringLiteral("ProjectBrazil.esm"),
          at(lacking, 1).master);
    check("the self-contained addon beside it stays quiet",
          at(lacking, 2).state == State::Unknown);

    // With the mod present the master resolves. That is NOT approval - satisfied
    // masters are evidence of nothing (bain_hint.h) - so it is quiet, not ticked.
    QSet<QString> with = without;
    with.insert(QStringLiteral("projectbrazil.esm"));
    const auto have = fomod_fomm::judge(opts, root, {QStringLiteral("Ojo Bueno")},
                                        QStringLiteral("Fallout Character Overhaul"), with, game);
    check("once the modlist provides that master, the warning goes",
          at(have, 1).state == State::Unknown, QString::number(int(at(have, 1).state)));

    // No plugin set at all is no evidence: the master pass must not run on it.
    const auto blind = fomod_fomm::judge(opts, root, {QStringLiteral("Ojo Bueno")},
                                         QStringLiteral("Fallout Character Overhaul"), {}, game);
    check("with no plugin set the master pass is off entirely",
          at(blind, 1).state == State::Unknown);
}

// What the picker says about each option before the user decides: whether its
// name names a mod the modlist has, and whether the download holds its files.
static void run_fomod_fomm_judge()
{
    std::cout << "\n[what the modlist and the download say about each option]\n";
    using State = bain::PackageVerdict::State;

    const QString script = QStringLiteral(
        "        //Must Be Installed\n"
        "        InstallFolderFromFomod(\"Main/textures\",\"textures\");\n"
        "        //Teeth Textures - Clean - Page 2\n"
        "        InstallFolderFromFomod(\"TeethClean/textures\",\"textures\");\n"
        "        //NPC Addons - Delilah - Page 3\n"
        "        InstallFolderFromFomod(\"Delilah/textures\",\"textures\");\n"
        "        //NPC Addons - On Holy Service Bound - Page 3\n"
        "        InstallFolderFromFomod(\"OnHolyServiceBound/textures\",\"textures\");\n"
        "        //Other Options - Patch for Project Nevada - Page 2\n"
        "        InstallFolderFromFomod(\"PNPatch/textures\",\"textures\");\n"
        "        //Other Options - Breeze Patch - Page 2\n"
        "        InstallFolderFromFomod(\"BrrezePatch/textures\",\"textures\");\n");

    const QList<fomod_fomm::Option> opts = fomod_fomm::parse(script);
    check("six options to judge", opts.size() == 6, QString::number(opts.size()));
    if (opts.size() != 6) return;

    QTemporaryDir dir;
    const QString root = dir.path();
    writeFile(root + "/Main/textures/a.dds", "x");
    writeFile(root + "/TeethClean/textures/b.dds", "x");
    writeFile(root + "/Delilah/textures/c.dds", "x");
    writeFile(root + "/OnHolyServiceBound/textures/d.dds", "x");
    // "BrrezePatch" is the installer's own typo: the download has BreezePatch.
    writeFile(root + "/BreezePatch/textures/e.dds", "x");
    writeFile(root + "/PNPatch/textures/f.dds", "x");

    const QStringList installed{QStringLiteral("Delilah"),
                                QStringLiteral("Ojo Bueno Texture Pack")};
    const auto v = fomod_fomm::judge(opts, root, installed, QStringLiteral("Fallout Character Overhaul"));
    check("a verdict per option", v.size() == 6, QString::number(v.size()));
    if (v.size() != 6) return;

    check("the mandatory block is not judged - it is not the user's to choose",
          v[0].mod.state == State::Unknown && v[0].available);

    // The rule that matters most: a generic word must not be read as a mod the
    // user lacks, or the picker would untick a teeth texture.
    check("a one-word option that names no mod stays Unknown, not Missing",
          v[1].mod.state == State::Unknown, QString::number(int(v[1].mod.state)));

    check("an option named after a mod the modlist HAS is Installed, one word or not",
          v[2].mod.state == State::Installed
              && v[2].mod.matched == QStringLiteral("Delilah"),
          v[2].mod.matched);
    // The other direction is deliberately timid. Most option names are
    // variants, not mods - "Hair Textures", "No NPC Edits" - so a name that
    // merely IS a name says nothing when the modlist does not have it. Only a
    // marker ("Patch for X") earns a warning.
    check("a bare name the modlist lacks stays quiet rather than claiming it is missing",
          v[3].mod.state == State::Unknown, QString::number(int(v[3].mod.state)));
    check("but an option that says it is a patch FOR something names what it wanted",
          v[4].mod.state == State::Missing
              && v[4].mod.target == QStringLiteral("Project Nevada"),
          v[4].mod.target + " / " + QString::number(int(v[4].mod.state)));
    // "Breeze Patch" yields "Breeze", one word and so not a target the reader
    // is sure of: quiet, which is the right answer for an option named after
    // a body mod nobody can infer from two words.
    check("a marker whose target is a single word is still not enough to warn",
          v[5].mod.state == State::Unknown, v[5].mod.target);

    check("an option whose files are not in the download is marked unavailable",
          !v[5].available);
    check("while every option whose files ARE there stays available",
          v[0].available && v[1].available && v[2].available && v[3].available
              && v[4].available);

    // No modlist is no evidence: nothing may be unticked on the strength of it.
    const auto blind = fomod_fomm::judge(opts, root, {}, QString());
    check("with no modlist to ask, nothing is Missing",
          std::none_of(blind.cbegin(), blind.cend(), [](const fomod_fomm::Verdict &b) {
              return b.mod.state == State::Missing;
          }));
}

static void run_fomod_preview_fit()
{
    std::cout << "=== fomod preview sizing ===\n";
    const auto fit = &FomodWizard::previewFitSize;

    // A small screenshot must grow to be worth opening - but only so far.
    // 400x300 fits 3.6 times over in 1080p, and 3.6x of a small JPEG is mush.
    check("a small image is upscaled, capped at 2x",
          fit(QSize(400, 300), QSize(1920, 1080), 2.0) == QSize(800, 600));
    // A 4K shot fits nowhere near, so it comes down whole, Nexus-lightbox
    // style, and the 1:1 toggle is what recovers its real pixels.
    check("a huge image is shrunk to fit",
          fit(QSize(3840, 2160), QSize(1920, 1080), 2.0) == QSize(1920, 1080));
    check("an exact fit is left alone",
          fit(QSize(800, 600), QSize(800, 600), 2.0) == QSize(800, 600));
    // The tighter of the two axes decides, or a panorama would overflow.
    check("a wide image is limited by width",
          fit(QSize(1000, 100), QSize(800, 800), 2.0) == QSize(800, 80));
    check("a tall one by height",
          fit(QSize(100, 1000), QSize(800, 800), 2.0) == QSize(80, 800));
    check("nothing in, nothing out",
          fit(QSize(), QSize(1920, 1080), 2.0).isEmpty()
          && fit(QSize(800, 600), QSize(), 2.0).isEmpty());
}

// -- Option image previews -------------------------------------------------
//
// Thirsty AIO's first step reads "Option 1".."Option 4" - for a retexture
// installer the picture IS the option, and the wizard used to drop every
// <image> on the floor: never parsed, never shown, choices made blind.
static void run_fomod_image_preview()
{
    std::cout << "=== fomod wizard image previews ===\n";

    // The <image> element parses, backslashes and all.
    {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("fomod"));
        QFile cfg(dir.filePath("fomod/ModuleConfig.xml"));
        check("the fixture config opens", cfg.open(QIODevice::WriteOnly));
        cfg.write(
            "<config><moduleName>T</moduleName><installSteps>"
            "<installStep name=\"S\"><optionalFileGroups>"
            "<group name=\"G\" type=\"SelectExactlyOne\"><plugins>"
            "<plugin name=\"Option 1\"><description>d1</description>"
            "<image path=\"fomod\\Images\\Opt1.JPG\"/>"
            "<typeDescriptor><type name=\"Optional\"/></typeDescriptor></plugin>"
            "<plugin name=\"Option 2\"><description>d2</description>"
            "<typeDescriptor><type name=\"Optional\"/></typeDescriptor></plugin>"
            "</plugins></group></optionalFileGroups></installStep>"
            "</installSteps></config>");
        cfg.close();

        auto *w = FomodWizardTestHook::make(dir.path());
        check("the config parses", FomodWizardTestHook::parseInto(w));
        const auto &steps = FomodWizardTestHook::steps(w);
        check("the image path survives, exactly as the author typed it",
              steps[0].groups[0].plugins[0].imagePath
                  == QStringLiteral("fomod\\Images\\Opt1.JPG"));
        check("an option without one stays empty",
              steps[0].groups[0].plugins[1].imagePath.isEmpty());
        delete w;
    }

    // The pane shows the image - found case-insensitively, since the
    // declared path is whatever the author typed and the disk holds
    // whatever the archive held.
    {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("fomod/images"));
        // 800x600 on purpose: bigger than the pane's 376px column, so
        // "the window shows the original" is a claim with teeth.
        QImage img(800, 600, QImage::Format_RGB32);
        img.fill(Qt::red);
        check("the fixture image writes",
              img.save(dir.filePath("fomod/images/opt1.jpg")));

        FomodPlugin p1 = wizardui_mkPlugin("Option 1", "Optional");
        p1.imagePath   = QStringLiteral("fomod\\Images\\Opt1.JPG");
        p1.description = QStringLiteral("Red milk machine");
        FomodPlugin p2 = wizardui_mkPlugin("Option 2", "Optional");
        FomodGroup g;
        g.name = QStringLiteral("Select One");
        g.type = QStringLiteral("SelectExactlyOne");
        g.plugins = { p1, p2 };
        FomodStep st;
        st.name = QStringLiteral("Milk Vending Machines");
        st.groups.append(g);

        auto *w = FomodWizardTestHook::build({ st }, {}, {}, {}, dir.path());
        check("an image anywhere earns the pane",
              FomodWizardTestHook::previewPane(w) != nullptr);
        // buildUi ends on the step's default preview: the first option
        // carrying a picture.
        QLabel *imgLbl = FomodWizardTestHook::previewImage(w);
        check("and the picture is actually loaded",
              imgLbl && !imgLbl->pixmap().isNull());
        check("with the option named in the caption",
              FomodWizardTestHook::previewCaption(w)->text()
                  .contains(QStringLiteral("Option 1")));

        // The pane deliberately holds a SHRUNKEN copy, so the full-size
        // window must go back to the file. This is the whole point: if it
        // reused the cache it would be enlarging a 376px thumbnail.
        check("the pane's own copy is scaled down", imgLbl->pixmap().width() <= 376);
        check("and it invites a click",
              imgLbl->cursor().shape() == Qt::PointingHandCursor
              && !imgLbl->toolTip().isEmpty());

        FomodWizardTestHook::openFull(w);
        QDialog *popup = nullptr;
        for (QDialog *d : w->findChildren<QDialog *>())
            if (d != w) popup = d;
        check("clicking the preview opens a window", popup != nullptr);
        if (popup) {
            QLabel *big = popup->findChild<QLabel *>();
            // Bigger than the pane's 376px column is the invariant claim:
            // whatever this machine's screen is, the window cannot have been
            // built from the cached thumbnail.
            check("showing more than the thumbnail held",
                  big && !big->pixmap().isNull() && big->pixmap().width() > 376,
                  big ? QString::number(big->pixmap().width())
                      : QStringLiteral("none"));
            // The headless screen is 800x600, so a 800x600 fixture opens
            // shrunk to fit it - which is the case the 1:1 toggle exists for.
            // Click it and the file's own pixels must appear.
            if (big && big->pixmap().width() < 800) {
                QMouseEvent click(QEvent::MouseButtonRelease, QPointF(1, 1),
                                  QPointF(1, 1), Qt::LeftButton, Qt::LeftButton,
                                  Qt::NoModifier);
                QCoreApplication::sendEvent(big, &click);
                check("and clicking it reaches the file's own resolution",
                      big->pixmap().size() == QSize(800, 600),
                      QStringLiteral("%1x%2").arg(big->pixmap().width())
                                             .arg(big->pixmap().height()));
            }

            // -- the gesture: drag moves the image, a click changes the zoom --
            QScrollArea *area = popup->findChild<QScrollArea *>();
            if (big && area) {
                // Send a real press/move/release trio, the way a mouse does.
                const auto send = [big](QEvent::Type t, QPoint p,
                                        Qt::MouseButton b, Qt::MouseButtons held) {
                    QMouseEvent e(t, QPointF(p), QPointF(p), b, held,
                                  Qt::NoModifier);
                    QCoreApplication::sendEvent(big, &e);
                };
                // Zoomed to 1:1 above, so the image now overflows the window -
                // which is the only state in which panning means anything.
                check("zoomed in, there is something to pan",
                      area->horizontalScrollBar()->maximum() > 0
                      || area->verticalScrollBar()->maximum() > 0);

                const int h0 = area->horizontalScrollBar()->value();
                const int v0 = area->verticalScrollBar()->value();
                const QSize zoomed = big->pixmap().size();

                send(QEvent::MouseButtonPress, QPoint(400, 300),
                     Qt::LeftButton, Qt::LeftButton);
                send(QEvent::MouseMove, QPoint(340, 240),
                     Qt::NoButton, Qt::LeftButton);
                send(QEvent::MouseButtonRelease, QPoint(340, 240),
                     Qt::LeftButton, Qt::NoButton);

                check("dragging moves the image",
                      area->horizontalScrollBar()->value() != h0
                      || area->verticalScrollBar()->value() != v0);
                // The whole point: looking around must not also zoom out.
                check("and dragging does not change the zoom",
                      big->pixmap().size() == zoomed);

                // A hand never holds perfectly still, so a couple of pixels
                // is still a click.
                send(QEvent::MouseButtonPress, QPoint(400, 300),
                     Qt::LeftButton, Qt::LeftButton);
                send(QEvent::MouseMove, QPoint(402, 301),
                     Qt::NoButton, Qt::LeftButton);
                send(QEvent::MouseButtonRelease, QPoint(402, 301),
                     Qt::LeftButton, Qt::NoButton);
                check("a small twitch still counts as a click, and zooms out",
                      big->pixmap().size() != zoomed,
                      QStringLiteral("%1x%2").arg(big->pixmap().width())
                                             .arg(big->pixmap().height()));
            }
            popup->close();
        }

        // Hovering / selecting the pictureless option says so rather than
        // leaving the previous image to be read as this option's.
        FomodWizardTestHook::preview(w, FomodWizardTestHook::btn(w, 0, 0, 1));
        check("a pictureless option shows a placeholder, not a stale image",
              imgLbl->pixmap().isNull() && !imgLbl->text().isEmpty());
        check("with no click affordance left behind",
              imgLbl->cursor().shape() != Qt::PointingHandCursor
              && imgLbl->toolTip().isEmpty());
        // And a click there opens nothing, because there is nothing to open.
        const int before = int(w->findChildren<QDialog *>().size());
        FomodWizardTestHook::openFull(w);
        check("a placeholder click opens no window",
              int(w->findChildren<QDialog *>().size()) == before);
        delete w;
    }

    // No images anywhere: the dialog keeps its old compact shape.
    {
        FomodGroup g;
        g.name = QStringLiteral("G");
        g.type = QStringLiteral("SelectAny");
        g.plugins = { wizardui_mkPlugin("A", "Optional") };
        FomodStep st;
        st.name = QStringLiteral("S");
        st.groups.append(g);
        auto *w = FomodWizardTestHook::build({ st });
        check("a pictureless installer builds no pane",
              FomodWizardTestHook::previewPane(w) == nullptr);
        delete w;
    }
}

// -- engine options ---------------------------------------------------------

static void run_fomod_engine_option()
{
    std::cout << "=== fomod::engineOption ===\n";
    using E = fomod::EngineOption;
    struct Case { const char *name; E want; };
    static const Case kCases[] = {
        {"OpenMW",                          E::OpenMW},
        {"OpenMW version",                  E::OpenMW},
        {"For OpenMW users",                E::OpenMW},
        {"OpenMW 0.49",                     E::OpenMW},
        {"OpenMW Lua",                      E::OpenMW},
        {"MGE XE",                          E::Original},
        {"MGEXE",                           E::Original},
        {"MGE XE and MWSE",                 E::Original},
        {"MWSE Lua",                        E::Original},
        {"MCP",                             E::Original},
        {"OpenMW and MGE XE",               E::Mixed},
        {"Lua",                             E::Mixed},
        // Names of things, not engines: these keep going through the
        // modlist pass, which is how a real mod's patch still finds its mod.
        {"OpenMW Lua helper patch",         E::None},
        {"Graphic Herbalism MWSE - OpenMW", E::None},
        {"OpenMW Quest Menu",               E::None},
        {"Epic Plants",                     E::None},
        {"TES3MP",                          E::None},
        {"",                                E::None},
    };
    for (const Case &c : kCases)
        check(qPrintable(QStringLiteral("\"%1\"").arg(QLatin1String(c.name))),
              fomod::engineOption(QString::fromUtf8(c.name)) == c.want);
}

// -- stored choices, by name ------------------------------------------------

static FomodPlugin choices_plugin(const QString &name)
{
    FomodPlugin p;
    p.name = name;
    p.type = QStringLiteral("Optional");
    return p;
}

static FomodGroup choices_group(const QString &name, const QString &type,
                                const QStringList &options)
{
    FomodGroup g;
    g.name = name;
    g.type = type;
    for (const QString &o : options) g.plugins << choices_plugin(o);
    return g;
}

// OAAB_Data 2.7.1's installer, as measured: one step, engine group first.
static QList<FomodStep> choices_oaab271()
{
    FomodStep st;
    st.name = QStringLiteral("Install Options");
    st.groups << choices_group("Game Engine", "SelectAtLeastOne", {"OpenMW", "MGE XE"})
              << choices_group("Mod Compatibility Patches", "SelectAny",
                               {"Breton Knife-Ears", "Epic Plants", "Glass Glowset",
                                "SM_Bitter Coast Trees", "Animated Containers",
                                "Improved Kwama Eggs", "Glow in the Dahrk"})
              << choices_group("Telvanni Crystal Replacer", "SelectAtMostOne",
                               {"Better Telvanni Crystals", "RR - Better Crystals"});
    return {st};
}

// An older layout with the same options, the patches first - the shape of
// change that turned "OpenMW" into "Breton Knife-Ears" by position.
static QList<FomodStep> choices_oaabOlder(const QString &stepName = QStringLiteral("Install Options"))
{
    FomodStep st;
    st.name = stepName;
    st.groups << choices_group("Mod Compatibility Patches", "SelectAny",
                               {"Breton Knife-Ears", "Epic Plants", "Glass Glowset",
                                "SM_Bitter Coast Trees", "Animated Containers",
                                "Improved Kwama Eggs", "Glow in the Dahrk"})
              << choices_group("Game Engine", "SelectAtLeastOne", {"OpenMW", "MGE XE"});
    return {st};
}

static void run_fomod_choices()
{
    std::cout << "=== fomod_choices ===\n";
    using fomod_choices::key;
    const QList<FomodStep> now = choices_oaab271();

    const QSet<quint64> picks{key(0, 0, 0), key(0, 1, 1), key(0, 1, 6)};
    check("an unchanged installer gets back exactly what was picked",
          fomod_choices::decode(now, fomod_choices::encode(now, picks)) == picks);

    // Picked on the older layout: Epic Plants, Glow in the Dahrk, OpenMW.
    const QString older = fomod_choices::encode(
        choices_oaabOlder(), {key(0, 0, 1), key(0, 0, 6), key(0, 1, 0)});
    check("a reordered installer gets the same options, wherever they moved",
          fomod_choices::decode(now, older) == picks, older);

    const QString renamed = fomod_choices::encode(
        choices_oaabOlder(QStringLiteral("Options")), {key(0, 0, 1), key(0, 1, 0)});
    check("a renamed step still resolves through group and option",
          fomod_choices::decode(now, renamed) == QSet<quint64>{key(0, 1, 1), key(0, 0, 0)});

    QList<FomodStep> fewer = now;
    fewer[0].groups[1].plugins.removeAt(2);   // Glass Glowset is gone
    const QString withGlass = fomod_choices::encode(now, {key(0, 1, 1), key(0, 1, 2)});
    check("an option the update removed is dropped, the rest kept",
          fomod_choices::decode(fewer, withGlass) == QSet<quint64>{key(0, 1, 1)});

    QList<FomodStep> odd = now;
    odd[0].groups[1].plugins[0].name = QStringLiteral("A:B;C/D%E");
    odd[0].groups[1].plugins[1].name = QStringLiteral("Ünïcødé ✓");
    const QSet<quint64> oddPicks{key(0, 1, 0), key(0, 1, 1)};
    check("names with separators and non-ASCII survive",
          fomod_choices::decode(odd, fomod_choices::encode(odd, oddPicks)) == oddPicks);

    check("the stored 2.6.2 record replayed onto 2.7.1 picks nothing",
          fomod_choices::decode(now, QStringLiteral("0:0:1;0:0:6;0:1:0")).isEmpty());
    check("a position-only record that fits is used as before",
          fomod_choices::decode(now, QStringLiteral("0:0:1;0:1:6"))
              == QSet<quint64>{key(0, 0, 1), key(0, 1, 6)});

    // Never by option name alone.
    FomodStep a; a.name = "Compatibility";
    a.groups << choices_group("Use Ashfall?", "SelectExactlyOne", {"Yes", "No"});
    FomodStep b; b.name = "Compatibility";
    b.groups << choices_group("Use Frostfall?", "SelectExactlyOne", {"Yes", "No"});
    check("\"Yes\" in another group is not the same pick",
          fomod_choices::decode({b}, fomod_choices::encode({a}, {key(0, 0, 0)})).isEmpty());
}

// -- the engine question as checkboxes (OAAB_Data) ---------------------------

static bool wizardui_notesContain(FomodWizard *w, int si, int gi, const QString &needle)
{
    for (const QString &n : wizardui_notesOf(w, si, gi))
        if (n.contains(needle)) return true;
    return false;
}

// The five FOMOD group types, and what each one actually constrains.
//
// Only SelectExactlyOne and SelectAtMostOne were ever compared by name; the
// other three fell into one checkbox branch with nothing holding them. So a
// SelectAtLeastOne group could be emptied and walked past, and a SelectAll
// group - "these come as a set" - could be taken apart a box at a time.
static void run_fomod_group_types()
{
    std::cout << "=== wizard: the five group types ===\n";
    using H = FomodWizardTestHook;
    auto two = [](const char *type) {
        return wizardui_oneGroup(wizardui_mkGroup(
            type, {wizardui_mkPlugin("A"), wizardui_mkPlugin("B")}));
    };

    {
        std::cout << "\n[SelectAll: ticked AND locked]\n";
        auto *w = H::build(two("SelectAll"));
        check("both ticked",
              H::btn(w, 0, 0, 0)->isChecked() && H::btn(w, 0, 0, 1)->isChecked());
        check("and neither can be unticked",
              !H::btn(w, 0, 0, 0)->isEnabled() && !H::btn(w, 0, 0, 1)->isEnabled());
        delete w;
    }
    {
        std::cout << "\n[SelectAtLeastOne: the step is not finished while it is empty]\n";
        auto *w = H::build(two("SelectAtLeastOne"));
        check("nothing is ticked to begin with",
              !H::btn(w, 0, 0, 0)->isChecked() && !H::btn(w, 0, 0, 1)->isChecked());
        check("the group is reported as waiting",
              H::unsatisfied(w, 0).size() == 1, H::unsatisfied(w, 0).join(", "));
        check("so Install is refused", !H::installBtn(w)->isEnabled());
        check("and says which group it is waiting for",
              !H::installBtn(w)->toolTip().isEmpty(), H::installBtn(w)->toolTip());

        H::btn(w, 0, 0, 1)->setChecked(true);
        check("ticking one releases it", H::installBtn(w)->isEnabled());
        check("and nothing is waiting", H::unsatisfied(w, 0).isEmpty());

        H::btn(w, 0, 0, 1)->setChecked(false);
        check("unticking it blocks again", !H::installBtn(w)->isEnabled());
        delete w;
    }
    {
        std::cout << "\n[SelectAny: zero is legal, and only worth a word]\n";
        auto *w = H::build(two("SelectAny"));
        check("Install is not blocked", H::installBtn(w)->isEnabled());
        check("nothing is waiting", H::unsatisfied(w, 0).isEmpty());
        check("but the empty group is noticed",
              H::emptyOptional(w).size() == 1, H::emptyOptional(w).join(", "));
        H::btn(w, 0, 0, 0)->setChecked(true);
        check("and stops being noticed once something is picked",
              H::emptyOptional(w).isEmpty());
        delete w;
    }
    {
        // A lone SelectAny option is a yes/no, not a choice between
        // versions, and it already defaults on - no warning for it.
        std::cout << "\n[SelectAny with one option is not a version choice]\n";
        auto *w = H::build(wizardui_oneGroup(wizardui_mkGroup(
            "SelectAny", {wizardui_mkPlugin("Core files")})));
        H::btn(w, 0, 0, 0)->setChecked(false);
        check("left alone", H::emptyOptional(w).isEmpty());
        delete w;
    }
    {
        // An exclusive group always has something on, so it can never be the
        // empty group this warns about.
        std::cout << "\n[exclusive groups are never the empty one]\n";
        auto *w = H::build(two("SelectExactlyOne"));
        check("nothing waiting", H::unsatisfied(w, 0).isEmpty());
        check("and nothing empty", H::emptyOptional(w).isEmpty());
        delete w;
    }
}

static void run_fomod_wizard_engine()
{
    std::cout << "=== wizard: engine question as checkboxes ===\n";
    using H = FomodWizardTestHook;
    const QStringList quests{QStringLiteral("OpenMW Quest Menu")};

    // Both types render as checkboxes and the engine pass treats them alike;
    // where they DIFFER - whether the group may be left empty - is pinned by
    // run_fomod_group_types below, not here. This loop used to be the only
    // thing either type had, which is how the difference went unnoticed.
    for (const char *type : {"SelectAtLeastOne", "SelectAny"}) {
        std::cout << "\n[" << type << " {OpenMW, MGE XE}]\n";
        auto *w = H::build(wizardui_oneGroup(wizardui_mkGroup(
                      type, {wizardui_mkPlugin("OpenMW"), wizardui_mkPlugin("MGE XE")})),
                  {}, quests);
        check("OpenMW is ticked", H::btn(w, 0, 0, 0)->isChecked());
        check("and says why: the engine, not a mod in the list",
              H::btn(w, 0, 0, 0)->text().contains("runs Morrowind through OpenMW")
                  && !H::btn(w, 0, 0, 0)->text().contains("present in the modlist"),
              H::btn(w, 0, 0, 0)->text());
        check("MGE XE is unticked", !H::btn(w, 0, 0, 1)->isChecked());
        check("with a note saying what it is for",
              wizardui_notesContain(w, 0, 0, "original Morrowind.exe"));
        delete w;
    }

    {
        std::cout << "\n[a stored pick of MGE XE does not come back]\n";
        auto *w = H::build(wizardui_oneGroup(wizardui_mkGroup(
                      "SelectAtLeastOne", {wizardui_mkPlugin("OpenMW"), wizardui_mkPlugin("MGE XE")})),
                  QStringLiteral("0:0:1"), quests);
        check("MGE XE stays unticked", !H::btn(w, 0, 0, 1)->isChecked());
        check("OpenMW stays ticked", H::btn(w, 0, 0, 0)->isChecked());
        delete w;
    }

    {
        std::cout << "\n[SelectAtLeastOne keeps one]\n";
        auto *w = H::build(wizardui_oneGroup(wizardui_mkGroup(
                      "SelectAtLeastOne", {wizardui_mkPlugin("OpenMW", "NotUsable"),
                                           wizardui_mkPlugin("MGE XE", "Recommended")})));
        check("with OpenMW unusable, MGE XE is left ticked", H::btn(w, 0, 0, 1)->isChecked());
        delete w;
    }

    {
        std::cout << "\n[a lone OpenMW option among others]\n";
        auto *w = H::build(wizardui_oneGroup(wizardui_mkGroup(
                      "SelectAny", {wizardui_mkPlugin("OpenMW"), wizardui_mkPlugin("Better Bodies")})),
                  {}, quests);
        check("is ticked as the engine, not as a mod",
              H::btn(w, 0, 0, 0)->isChecked()
                  && H::btn(w, 0, 0, 0)->text().contains("runs Morrowind through OpenMW")
                  && !H::btn(w, 0, 0, 0)->text().contains("present in the modlist"),
              H::btn(w, 0, 0, 0)->text());
        delete w;
    }

    {
        std::cout << "\n[patches named after engines are not an engine question]\n";
        auto *w = H::build(wizardui_oneGroup(wizardui_mkGroup(
                      "SelectAny", {wizardui_mkPlugin("OpenMW Lua Helper Patch"),
                                    wizardui_mkPlugin("MWSE Magic Patch")})));
        check("no engine label",
              !H::btn(w, 0, 0, 0)->text().contains("runs Morrowind through OpenMW")
                  && !H::btn(w, 0, 0, 1)->text().contains("runs Morrowind through OpenMW"));
        check("no engine note", !wizardui_notesContain(w, 0, 0, "original Morrowind.exe"));
        delete w;
    }

    {
        std::cout << "\n[OAAB_Data 2.7.1 with its stale 2.6.2 record]\n";
        const QList<FomodStep> oaab = choices_oaab271();
        auto *w = H::build(oaab, QStringLiteral("0:0:1;0:0:6;0:1:0"),
                           {QStringLiteral("OpenMW Quest Menu"),
                            QStringLiteral("Epic Plants"),
                            QStringLiteral("Glow in the Dahrk")});
        check("OpenMW ✓",            H::btn(w, 0, 0, 0)->isChecked());
        check("MGE XE ✗",            !H::btn(w, 0, 0, 1)->isChecked());
        check("Breton Knife-Ears ✗", !H::btn(w, 0, 1, 0)->isChecked());
        check("Epic Plants ✓",       H::btn(w, 0, 1, 1)->isChecked());
        check("Glow in the Dahrk ✓", H::btn(w, 0, 1, 6)->isChecked());
        const QString stored = H::collect(w);
        using fomod_choices::key;
        check("what it stores names the picks and reads back the same",
              fomod_choices::decode(oaab, stored)
                  == QSet<quint64>{key(0, 0, 0), key(0, 1, 1), key(0, 1, 6)},
              stored);
        delete w;
    }
}

// The wizard decides on the UI thread and copies nothing: what it hands over
// is a plan, which a worker carries out. The plan must be what applySelections
// used to copy, in the same order - required files first, then the picked
// options, then the conditional patterns the picks' flags satisfy.
static void wizardui_testPlanFollowsTheButtons()
{
    std::cout << "\n[plannedInstall: required, picked, then flagged patterns]\n";
    FomodPlugin sd = wizardui_mkPlugin("SD textures");
    sd.folders = { {"Options/SD", "textures", 0} };
    FomodPlugin hd = wizardui_mkPlugin("HD textures");
    hd.folders = { {"Options/HD", "textures", 0} };
    hd.conditionFlags = { {"hd", "On"} };
    auto *w = FomodWizardTestHook::build(
        wizardui_oneGroup(wizardui_mkGroup("SelectExactlyOne", {sd, hd})),
        {}, {}, {}, QStringLiteral("/tmp/nrv_plan_test"));
    FomodWizardTestHook::setRequired(w, { {"Core/Mod.esp", "", 0} },
                                        { {"Core/meshes", "meshes", 0} });
    // <dependencies operator="And"><flagDependency flag= value=/></dependencies>
    const auto flagIs = [](const QString &flag, const QString &value) {
        FomodCondition leaf;
        leaf.kind    = FomodCondition::Kind::Flag;
        leaf.subject = flag;
        leaf.value   = value;
        FomodCondition all;
        all.children = {leaf};
        return all;
    };
    FomodPattern needsHd;
    needsHd.when  = flagIs("hd", "On");
    needsHd.files = { {"Extras/hd_normals.esp", "", 0} };
    FomodPattern needsSd;
    needsSd.when  = flagIs("sd", "On");
    needsSd.files = { {"Extras/sd_only.esp", "", 0} };
    FomodWizardTestHook::setPatterns(w, {needsHd, needsSd});

    FomodWizardTestHook::btn(w, 0, 0, 1)->setChecked(true);   // HD
    const fomod_install::Plan plan = FomodWizardTestHook::plan(w);

    QStringList got;
    for (const auto &c : plan.copies)
        got << (c.isFolder ? "dir:" : "file:") + c.source + "->" + c.destination;
    const QStringList want = {
        "file:Core/Mod.esp->",
        "dir:Core/meshes->meshes",
        "dir:Options/HD->textures",
        "file:Extras/hd_normals.esp->",
    };
    check("the copies, in order", got == want, got.join("\n"), want.join("\n"));
    check("rooted at the archive", plan.archiveRoot == "/tmp/nrv_plan_test");
    check("into its fomod_install", plan.installDir == "/tmp/nrv_plan_test/fomod_install");
    delete w;
}

// The decisions without the dialog: fomod::planSelections answers on data,
// and its model of the buttons has to behave as the buttons did.
static void plan_testRadioRulesWithoutWidgets()
{
    std::cout << "\n[planSelections: radio groups behave as Qt's do]\n";
    auto mk = [](const QString &name, const QString &type) {
        FomodPlugin p; p.name = name; p.type = type; return p;
    };
    FomodStep st;
    st.name = "Step";
    FomodGroup two;   // two Recommended radios: the last one set stays on, as in Qt
    two.name = "Pick"; two.type = "SelectExactlyOne";
    two.plugins = {mk("First", "Recommended"), mk("Second", "Recommended"), mk("Third", "Optional")};
    FomodGroup maybe; // nothing on by default: the "None" radio is
    maybe.name = "Maybe"; maybe.type = "SelectAtMostOne";
    maybe.plugins = {mk("A", "Optional"), mk("B", "Optional")};
    FomodGroup fixed; // Required: on, and not the user's to change
    fixed.name = "Core"; fixed.type = "SelectAny";
    fixed.plugins = {mk("Core files", "Required"), mk("Extra", "Optional")};
    st.groups = {two, maybe, fixed};

    const fomod::Plan plan = fomod::planSelections({st}, {});
    const auto &g0 = plan[0][0], &g1 = plan[0][1], &g2 = plan[0][2];
    check("one radio on, the last default set",
          !g0.options[0].checked && g0.options[1].checked && !g0.options[2].checked);
    check("an empty SelectAtMostOne rests on None",
          g1.hasNone && g1.noneChecked && !g1.options[0].checked && !g1.options[1].checked);
    check("a Required option is on and settled",
          g2.options[0].checked && !g2.options[0].enabled);
    check("labels start as the option names", g2.options[1].text == "Extra");
}

// A modlist fact decided on data: Pass F's "requires" reading unticks an option
// whose required mod is absent, says so, and a stored pick cannot undo it.
static void plan_testRequirementWithoutWidgets()
{
    std::cout << "\n[planSelections: a missing requirement, decided on data]\n";
    FomodPlugin rotor;
    rotor.name = "SMIM Rotor";
    rotor.type = "Recommended";
    rotor.description = "Required Static Mesh Improvement Mod - SMIM by Brumbek";
    FomodPlugin other;
    other.name = "Plain Rotor";
    other.type = "Optional";
    FomodGroup g;
    g.name = "Rotors"; g.type = "SelectAny"; g.plugins = {rotor, other};
    FomodStep st; st.name = "Options"; st.groups = {g};

    fomod::PlanContext without;
    without.priorChoices = fomod_choices::encode({st}, {fomod_choices::key(0, 0, 0)});
    const fomod::Plan p = fomod::planSelections({st}, without);
    check("unticked without SMIM, whatever was picked last time",
          !p[0][0].options[0].checked);
    check("and the label says what it needs",
          p[0][0].options[0].text.contains("needs"), p[0][0].options[0].text);

    fomod::PlanContext with;
    with.installedModNames = {"Static Mesh Improvement Mod - SMIM"};
    const fomod::Plan q = fomod::planSelections({st}, with);
    check("ticked with it", q[0][0].options[0].checked);
}

// The report: Necessity's NG-AE installer opens on "Game and DLC" and asks
// Next-Gen (1.10.984) or Anniversary (1.11.x), Next-Gen first, on an install
// whose Fallout4.exe says 1.11.240 with f4se_1_11_240.dll beside it. Both
// builds are the post-update side, so the runtime pass stayed out and the
// installer's first radio stood.
static void plan_testFallout4BuildWithoutWidgets()
{
    std::cout << "\n[planSelections: the Fallout 4 build the game runs]\n";
    auto mk = [](const QString &name) {
        FomodPlugin p; p.name = name; p.type = QStringLiteral("Optional"); return p;
    };
    FomodGroup version;
    version.name = "Game Version"; version.type = "SelectExactlyOne";
    version.plugins = {mk("Next-Gen (1.10.984)"), mk("Anniversary (1.11.x)")};
    FomodGroup dlc;
    dlc.name = "DLC"; dlc.type = "SelectExactlyOne";
    dlc.plugins = {mk("All DLC"), mk("No DLC")};
    FomodStep st;
    st.name = "Game and DLC"; st.groups = {version, dlc};

    fomod::PlanContext ctx;
    ctx.gameId = "fallout4";
    ctx.runtime.game.major = 1; ctx.runtime.game.minor = 11; ctx.runtime.game.build = 240;
    ctx.runtime.game.valid = true;
    ctx.runtime.extenderPresent = true;

    const fomod::Plan p = fomod::planSelections({st}, ctx);
    const fomod::OptionPlan &ng = p[0][0].options[0];
    const fomod::OptionPlan &ae = p[0][0].options[1];
    check("Anniversary is selected, Next-Gen is not", ae.checked && !ng.checked);
    check("and recommended",
          ae.text.contains(QStringLiteral("✅ Recommended")), ae.text);
    check("with the game's version under it",
          ae.notes.join(' ').contains("1.11.240"), ae.notes.join(" | "));
    check("Next-Gen keeps its plain name", ng.text == "Next-Gen (1.10.984)", ng.text);
    check("the DLC question is left to the installer",
          p[0][1].options[0].checked && !p[0][1].options[1].checked
          && p[0][1].options[1].text == "No DLC");

    // The build is a fact about the game, so a pick stored from an earlier
    // install on Next-Gen does not come back.
    fomod::PlanContext again = ctx;
    again.priorChoices = fomod_choices::encode({st}, {fomod_choices::key(0, 0, 0)});
    const fomod::Plan q = fomod::planSelections({st}, again);
    check("a stored Next-Gen pick does not override it",
          q[0][0].options[1].checked && !q[0][0].options[0].checked);
}

// Which add-on a piece of installer text is about, with no plan around it.
static void dlc_testNamedIn()
{
    std::cout << "\n[game_dlc: the add-on an option names]\n";
    const auto named = [](const QString &text, const QString &game,
                          const QString &context = {}) {
        QStringList out;
        for (const game_dlc::Dlc &d : game_dlc::namedIn(text, context, game))
            out << d.plugin;
        return out;
    };

    // The report: True Storms: Wasteland Edition, Fallout 4.
    check("Far Harbor is DLCCoast.esm",
          named("Far Harbor DLC (optional)", "fallout4") == QStringList{"DLCCoast.esm"});
    check("the hyphen in Nuka-World does not matter",
          named("Nuka World DLC (optional)", "fallout4") == QStringList{"DLCNukaWorld.esm"});
    check("nor does shouting it in a description",
          named("Brings True Storms to the deserts of Nuka-World. "
                "NUKA-WORLD DLC REQUIRED.", "fallout4")
              == QStringList{"DLCNukaWorld.esm"});
    check("an option for two needs both",
          named("Far Harbor and Nuka-World patch", "fallout4").size() == 2);
    check("an ordinary option names nothing",
          named("Main Files", "fallout4").isEmpty());

    // An option FOR players without the add-on is the opposite of one that
    // needs it, and ticking it on the strength of the name installs the
    // wrong half.
    check("a negated name is not a name",
          named("No Far Harbor version", "fallout4").isEmpty());
    check("and neither is \"without\"",
          named("Patch without Nuka-World", "fallout4").isEmpty());

    // Skyrim's three are a faction, a month and the player, so they count
    // only where the wording says add-on.
    check("a bare Dragonborn option is left alone",
          named("Dragonborn Shouts", "skyrimspecialedition").isEmpty());
    check("the word DLC in the option is enough",
          named("Dragonborn DLC patch", "skyrimspecialedition")
              == QStringList{"Dragonborn.esm"});
    check("so is the group it sits in",
          named("Dawnguard", "skyrimspecialedition", "DLC patches")
              == QStringList{"Dawnguard.esm"});
    check("Hearthfires, however the installer spells it",
          named("Hearthfires add-on patch", "skyrimanniversaryedition")
              == QStringList{"HearthFires.esm"});

    // Whole words only, and a game with no table says nothing.
    check("a name inside a longer word is not a match",
          named("Zetagear retexture", "fallout3").isEmpty());
    check("Mothership Zeta itself is",
          named("Mothership Zeta", "fallout3") == QStringList{"Zeta.esm"});
    check("Old World Blues", named("Old World Blues patch", "falloutnewvegas")
              == QStringList{"OldWorldBlues.esm"});
    check("a game with no table gets no verdict",
          named("Shivering Isles", "oblivion").isEmpty());
    check("nor does an empty game id", named("Far Harbor", "").isEmpty());
}

// The pass: an option named after an add-on, against a game folder that has
// it and one that does not.
static void plan_testDlcOptionsWithoutWidgets()
{
    std::cout << "\n[planSelections: the add-ons the game folder actually has]\n";
    auto mk = [](const QString &name, const QString &desc = {}) {
        FomodPlugin p;
        p.name = name;
        p.type = QStringLiteral("Optional");
        p.description = desc;
        return p;
    };
    FomodGroup main;
    main.name = "Main Files"; main.type = "SelectAny";
    main.plugins = {mk("True Storms (required)"),
                    mk("Far Harbor DLC (optional)",
                       "Brings True Storms to Far Harbor. FAR HARBOR DLC REQUIRED."),
                    mk("Nuka-World DLC (optional)",
                       "Brings the True Storms experience to the deserts of "
                       "Nuka-World. NUKA-WORLD DLC REQUIRED.")};
    FomodStep st;
    st.name = "Page 1 - Main and DLC"; st.groups = {main};

    fomod::PlanContext ctx;
    ctx.gameId = "fallout4";

    // Nothing known about the game folder: the installer's own defaults stand.
    const fomod::Plan blind = fomod::planSelections({st}, ctx);
    check("with no view of the game folder, nothing is said",
          blind[0][0].options[1].text == "Far Harbor DLC (optional)"
              && blind[0][0].options[2].text == "Nuka-World DLC (optional)");

    // Far Harbor installed, Nuka-World not.
    ctx.fileState = [](const QString &path) -> std::optional<fomod::FileState> {
        if (path.compare("DLCCoast.esm", Qt::CaseInsensitive) == 0)
            return fomod::FileState::Active;
        if (path.compare("DLCNukaWorld.esm", Qt::CaseInsensitive) == 0)
            return fomod::FileState::Missing;
        return std::nullopt;
    };
    const fomod::Plan p = fomod::planSelections({st}, ctx);
    const fomod::OptionPlan &fh = p[0][0].options[1];
    const fomod::OptionPlan &nw = p[0][0].options[2];
    check("the add-on you have is ticked and says so",
          fh.checked && fh.text.contains("✅") && fh.text.contains("Far Harbor"),
          fh.text);
    check("with the reason in its tooltip",
          fh.toolTip.contains("You have Far Harbor"), fh.toolTip);
    check("the one you lack is unticked",
          !nw.checked && nw.text.contains("⚠") && nw.text.contains("Nuka-World"),
          nw.text);
    check("and told the plugin would be missing its master",
          nw.toolTip.contains("not installed"), nw.toolTip);
    check("the option that is about no add-on is untouched",
          p[0][0].options[0].text == "True Storms (required)");

    // A pick stored from an install made when the add-on was there does not
    // bring it back: what the game folder holds is a fact, not a preference.
    fomod::PlanContext again = ctx;
    again.priorChoices = fomod_choices::encode({st}, {fomod_choices::key(0, 0, 2)});
    check("nor does a stored pick from a different set of add-ons",
          !fomod::planSelections({st}, again)[0][0].options[2].checked);
}

// An add-on named in an option's prose is answered by the game folder, not by
// the modlist - which never holds a DLC and so always says "missing".
static void plan_testProseRequirementNamingAnAddOn()
{
    std::cout << "\n[planSelections: a requirement that names a DLC]\n";
    auto mk = [](const QString &name, const QString &desc) {
        FomodPlugin p;
        p.name = name;
        p.type = QStringLiteral("Optional");
        p.description = desc;
        return p;
    };
    // OLD WORLD RADIO - BOSTON v6.02, step "Settlement Decorations".
    FomodGroup g;
    g.name = "Settlement Decorations"; g.type = "SelectExactlyOne";
    g.plugins = {mk("install (default)",
                    "This option contains 253 OWR related and/or lore friendly "
                    "wall decorations, billboards and animated flags."),
                 mk("install with DLC",
                    "This option contains 253 OWR related and/or lore friendly "
                    "wall decorations, billboards and animated flags. Plus it "
                    "also adds another 194 light-up posters. THIS OPTION "
                    "REQUIRES THE CONTRAPTIONS WORKSHOP DLC INSTALLED."),
                 mk("don't install", "No craftable settlement decorations.")};
    FomodStep st;
    st.name = "Settlement Decorations"; st.groups = {g};

    fomod::PlanContext ctx;
    ctx.gameId = "fallout4";
    ctx.fileState = [](const QString &path) -> std::optional<fomod::FileState> {
        if (path.compare("DLCworkshop02.esm", Qt::CaseInsensitive) == 0)
            return fomod::FileState::Active;
        return fomod::FileState::Missing;
    };

    const QString text = fomod::planSelections({st}, ctx)[0][0].options[1].text;
    check("the add-on you own is ticked off by name", text.contains("✅")
              && text.contains("Contraptions Workshop"), text);
    check("and nothing says it is missing", !text.contains("⚠"), text);

    // Without the add-on, one warning and no tick - and it names the add-on
    // as the game calls it, not as the sentence shouted it.
    ctx.fileState = [](const QString &) { return fomod::FileState::Missing; };
    const QString lack = fomod::planSelections({st}, ctx)[0][0].options[1].text;
    check("without it, the warning is the add-on pass's own",
          lack.contains("⚠") && lack.contains("needs Contraptions Workshop")
              && !lack.contains("✅"), lack);
    check("said once", lack.count(QStringLiteral("⚠")) == 1, lack);
}

// A row that is the installer talking - no files, a name that says so - is not
// an option for a mod, whatever its text links to.
static void plan_testAnInstructionsRowIsNotAMissingMod()
{
    std::cout << "\n[planSelections: an INSTRUCTIONS row cites a page]\n";
    // Optimization Patches Collection, step "Single Patches": a header row
    // whose prose ends in two links, one of them a mod page.
    FomodPlugin notice;
    notice.name = "INSTRUCTIONS";
    notice.type = "Optional";
    notice.description =
        "YOU NEED TO HAVE THE ORIGINAL MOD(S) ACTIVATED FOR THE OPTIONS TO "
        "WORK.\nThese patches are featured as direct plugin replacers.\n"
        "You can find all other important information and relevant "
        "instructions here:\nhttps://www.nexusmods.com/fallout4/articles/3115\n"
        "https://www.nexusmods.com/fallout4/mods/50005";
    notice.conditionFlags = {{"Separator", "Active"}};

    FomodPlugin patch;
    patch.name = "Patch: Deadly Commonwealth Expansion";
    patch.type = "Optional";
    patch.description = "For: The Deadly Commonwealth Expansion\nBy: "
                        "DarkClawRaven\nhttps://www.nexusmods.com/fallout4/mods/24980";
    patch.files = {{"OPatches Mods\\DCE\\DCE.esp", "DCE.esp", 0}};

    FomodGroup g;
    g.name = "Single Patches"; g.type = "SelectAny";
    g.plugins = {notice, patch};
    FomodStep st;
    st.name = "Single Patches"; st.groups = {g};

    fomod::PlanContext ctx;
    ctx.gameId = "fallout4";

    const fomod::Plan p = fomod::planSelections({st}, ctx);
    check("the header row is left as the installer wrote it",
          p[0][0].options[0].text == "INSTRUCTIONS", p[0][0].options[0].text);
    check("the patch beside it is still told its mod is missing",
          p[0][0].options[1].text.contains("⚠")
              && p[0][0].options[1].text.contains("Deadly Commonwealth"),
          p[0][0].options[1].text);
}

// What a name announces about its language, with no group around it.
static void plan_testLanguageNames()
{
    std::cout << "\n[classifyLanguageOption: a name in its own script]\n";
    using fomod::LanguageTag;
    const auto tag = &fomod::classifyLanguageOption;

    check("English", tag("English") == LanguageTag::English);
    check("ENG, and the case does not matter",
          tag("ENG") == LanguageTag::English);
    check("led by the token", tag("English patch") == LanguageTag::English);

    // The pair that started this: no ASCII token list would catch the first.
    check("Japanese in its own script", tag("日本語") == LanguageTag::Other);
    check("Russian in its own script", tag("Русский") == LanguageTag::Other);
    check("Chinese", tag("中文") == LanguageTag::Other);
    check("Korean", tag("한국어") == LanguageTag::Other);
    check("Greek", tag("Ελληνικά") == LanguageTag::Other);

    check("a Latin-script endonym", tag("Deutsch") == LanguageTag::Other);
    check("and an exonym", tag("Italian") == LanguageTag::Other);
    check("the Russian spellings the old pass knew still count",
          tag("Russian patch") == LanguageTag::Other);

    // Most option names are not about language at all.
    check("a content option is not a language", tag("Core Files") == LanguageTag::None);
    check("nor is a texture size", tag("2K Textures") == LanguageTag::None);
    check("nor a yes/no answer", tag("Yes") == LanguageTag::None);
    check("nor an empty name", tag("   ") == LanguageTag::None);

    std::cout << "\n[languageOptionToken: which language a name announces]\n";
    const auto tok = &fomod::languageOptionToken;
    check("the English exonym", tok("Spanish") == QStringLiteral("spanish"),
          tok("Spanish"));
    check("the endonym", tok("Español") == QStringLiteral("spanish"),
          tok("Español"));
    check("the other endonym", tok("Castellano") == QStringLiteral("spanish"),
          tok("Castellano"));
    check("the ISO code in front, as installers write it",
          tok("ES - Spanish") == QStringLiteral("spanish"), tok("ES - Spanish"));
    check("a different one", tok("BR - Portuguese") == QStringLiteral("portuguese"),
          tok("BR - Portuguese"));
    check("English, whose nameWords are empty by design",
          tok("English") == QStringLiteral("english"), tok("English"));
    // A trailing code would read these as languages; only a leading one counts.
    check("a trailing 'it' is not Italian", tok("Install it").isEmpty(),
          tok("Install it"));
    check("a trailing 'en' is not English", tok("Keep en").isEmpty(), tok("Keep en"));
    check("and a content option names nothing", tok("Core Files").isEmpty(),
          tok("Core Files"));
}

// An installer's own name, read back as a mod the list is missing.
// Stamina Combat NG reported this: three options, every one warned about.
static void plan_testInstallersOwnNameIsNotAMissingMod()
{
    std::cout << "\n[planSelections: the mod being installed is not a dependency]\n";
    auto mk = [](const QString &name) {
        FomodPlugin p; p.name = name; p.type = QStringLiteral("Optional"); return p;
    };
    FomodGroup g;
    g.name = "What do you want to install?"; g.type = "SelectExactlyOne";
    g.plugins = {mk("Stamina Combat NG + Tougher Bosses"),
                 mk("Stamina Combat NG"),
                 mk("Tougher Bosses")};
    FomodStep st; st.name = "Features and game version"; st.groups = {g};

    {   // What the user saw: nothing told the planner what it was installing.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("SkyUI")};
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const bool warnedBefore =
            p[0][0].options[0].text.contains(QStringLiteral("not installed"));
        check("without the name, its own option is warned about", warnedBefore,
              p[0][0].options[0].text);
    }
    {   // With it, the installer's own content stops being a missing mod.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("SkyUI")};
        ctx.installingModName = QStringLiteral("Stamina Combat NG");
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        check("the combined option is no longer warned about",
              !p[0][0].options[0].text.contains(QStringLiteral("not installed")),
              p[0][0].options[0].text);
        check("nor the plain one",
              !p[0][0].options[1].text.contains(QStringLiteral("not installed")),
              p[0][0].options[1].text);
    }
    {   // The guard is scoped to the installing mod and nothing else: a
        // group naming only OTHER mods is read exactly as before.
        FomodGroup g2;
        g2.name = "Patches"; g2.type = "SelectExactlyOne";
        g2.plugins = {mk("Ordinator"), mk("SkyUI")};
        FomodStep s2; s2.name = "Patches"; s2.groups = {g2};
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("SkyUI")};
        const fomod::Plan before = fomod::planSelections({s2}, ctx);
        ctx.installingModName = QStringLiteral("Stamina Combat NG");
        const fomod::Plan after = fomod::planSelections({s2}, ctx);
        bool same = before[0][0].options.size() == after[0][0].options.size();
        for (int i = 0; same && i < before[0][0].options.size(); ++i)
            same = before[0][0].options[i].text == after[0][0].options[i].text
                && before[0][0].options[i].checked == after[0][0].options[i].checked;
        check("a group about other mods is unaffected by the guard", same);
    }
}

// The Nexus title carries a platform badge the option labels do not, which
// defeated the whole-name guard above. Man Those Borders! (SSE), 2026-12-21:
// every main-file option was flagged "not installed" and the group answered
// with "None - Recommended", which installs nothing at all.
static void plan_testOwnMainFileWithEditionBadge()
{
    auto mk = [](const char *n) { FomodPlugin p; p.name = n; return p; };
    FomodGroup g;
    g.name = "Man Those Borders! [Mainfile Option]";
    g.type = "SelectAtMostOne";
    g.plugins = {mk("Man Those Borders! [ESP]"),
                 mk("Man Those Borders! [ESP-FE]")};
    FomodStep st; st.name = "MAN THOSE BORDERS!"; st.groups = {g};

    fomod::PlanContext ctx;
    ctx.installedModNames = {QStringLiteral("SkyUI")};
    // Exactly what the window passes: the Nexus title, badge and all.
    ctx.installingModName = QStringLiteral("Man Those Borders! (SSE)");
    const fomod::Plan p = fomod::planSelections({st}, ctx);

    check("the mod's own main file is not called missing",
          !p[0][0].options[0].text.contains(QStringLiteral("not installed")),
          p[0][0].options[0].text);
    check("nor the ESP-FE variant",
          !p[0][0].options[1].text.contains(QStringLiteral("not installed")),
          p[0][0].options[1].text);
    // noneChecked alone is not the bug: a SelectAtMostOne that pre-selects
    // nothing leaves None as the resting state, which is neutral. What was
    // wrong is that the planner BADGED it Recommended and explained why,
    // actively steering the user into installing nothing.
    check("None is not badged Recommended over the mod's own main file",
          !p[0][0].noneBadge.contains(QChar(0x2705)),
          QStringLiteral("badge=%1").arg(p[0][0].noneBadge));
    check("and no 'every option needs a mod you lack' note is attached",
          !p[0][0].noneToolTip.contains(QStringLiteral("does not have")),
          p[0][0].noneToolTip);

    {   // A patch group for a mod that genuinely is absent still warns -
        // the Oars Rest half of the same installer, which was correct.
        FomodGroup g2;
        g2.name = "Man Those Borders! [Patches - Oars Rest]";
        g2.type = "SelectAtMostOne";
        g2.plugins = {mk("Oars Rest [ESP]"), mk("Oars Rest [ESP-FE]")};
        FomodStep s2; s2.name = "MAN THOSE BORDERS!"; s2.groups = {g2};
        fomod::PlanContext c2;
        c2.installedModNames = {QStringLiteral("SkyUI")};
        c2.installingModName = QStringLiteral("Man Those Borders! (SSE)");
        const fomod::Plan p2 = fomod::planSelections({s2}, c2);
        // The correct half of the real dialog: Oars Rest really is absent,
        // so answering the group with None is right and must survive.
        check("a patch group for a genuinely absent mod still gets None",
              p2[0][0].noneChecked,
              QStringLiteral("noneChecked=%1").arg(p2[0][0].noneChecked));
    }
}

// Pass L, over the two XPMSSE pages that reported it.
static void plan_testPatchPageNamesItsOwnMods()
{
    std::cout << "\n[planSelections: the page says patch, the option is a mod name]\n";
    auto plain = [](const QString &name, const QString &type) {
        FomodPlugin p; p.name = name; p.type = type; return p;
    };
    auto whenFile = [](const QString &name, const QString &file,
                       const QString &state) {
        FomodPlugin p; p.name = name; p.type = QStringLiteral("Optional");
        FomodCondition c;
        c.kind = FomodCondition::Kind::File;
        c.subject = file; c.value = state;
        FomodTypePattern pat; pat.when = c; pat.type = QStringLiteral("Recommended");
        p.typePatterns << pat;
        return p;
    };
    // Civil War Questline Fixed AF, step 3. The author left the page with no
    // visibility gate and gave the first option a bare Recommended with no
    // condition, while its siblings test for their own mods. On a list with
    // no Open Civil War the page used to open with that patch ticked and
    // nothing said - one screen after the wizard had answered the
    // installer's own "which civil war overhaul do you use" with "none".
    FomodGroup g;
    g.name = QStringLiteral("Open Civil War");
    g.type = QStringLiteral("SelectAny");
    g.plugins = {plain(QStringLiteral("Open Civil War"), QStringLiteral("Recommended")),
                 whenFile(QStringLiteral("Open Civil War Tweaks"),
                          QStringLiteral("Open Civil War Tweaks.esp"),
                          QStringLiteral("Active"))};
    FomodStep st; st.name = QStringLiteral("Open Civil War patch"); st.groups = {g};

    {   // The mod is not in the list: untick the unconditional Recommended.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Civil War Battlefields")};
        ctx.fileState = [](const QString &) -> std::optional<fomod::FileState> {
            return fomod::FileState::Missing;
        };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("the installer's bare Recommended is unticked", !gp.options[0].checked);
        check("and says which mod is missing",
              gp.options[0].text.contains(QStringLiteral("Open Civil War is not installed")),
              gp.options[0].text);
    }
    {   // With the mod installed it is ticked and said so, as before.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Open Civil War")};
        ctx.fileState = [](const QString &) -> std::optional<fomod::FileState> {
            return fomod::FileState::Missing;
        };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        check("an installed mod keeps its patch ticked", p[0][0].options[0].checked);
        check("and is announced",
              p[0][0].options[0].text.contains(QStringLiteral("present in the modlist")),
              p[0][0].options[0].text);
    }
    {   // The guard: a patch page whose options are not mod names is left
        // alone, or every "Core" and "2K Textures" becomes a missing mod.
        FomodGroup tg;
        tg.name = QStringLiteral("Files");
        tg.type = QStringLiteral("SelectAny");
        tg.plugins = {plain(QStringLiteral("Core"), QStringLiteral("Recommended")),
                      plain(QStringLiteral("2K Textures"), QStringLiteral("Recommended"))};
        FomodStep ts; ts.name = QStringLiteral("Optional patches"); ts.groups = {tg};
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Civil War Battlefields")};
        const fomod::Plan p = fomod::planSelections({ts}, ctx);
        for (const fomod::OptionPlan &o : p[0][0].options)
            check("  a plain file option is untouched",
                  o.checked && !o.text.contains(QStringLiteral("not installed")), o.text);
    }
    {   // And a page that never says "patch" keeps the old silence.
        FomodStep qs = st;
        qs.name = QStringLiteral("Open Civil War");
        qs.groups[0].name = QStringLiteral("Open Civil War");
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Civil War Battlefields")};
        ctx.fileState = [](const QString &) -> std::optional<fomod::FileState> {
            return fomod::FileState::Missing;
        };
        const fomod::Plan p = fomod::planSelections({qs}, ctx);
        check("no heading saying patch, no verdict",
              p[0][0].options[0].checked
                  && !p[0][0].options[0].text.contains(QStringLiteral("not installed")),
              p[0][0].options[0].text);
    }
}

static void cond_testStepVisibility()
{
    std::cout << "\n[visibleSteps: a page the installer gates on an earlier answer]\n";
    // CBPC's shape: pick the game, then a version page per storefront, each
    // gated on that answer. Shown all of them, every one was answered and the
    // GOG build landed on top of the Skyrim one (2026-12-19).
    auto gated = [](const QString &name, const QString &flag, const QString &value) {
        FomodStep st; st.name = name;
        FomodCondition c;
        c.kind = FomodCondition::Kind::Flag;
        c.subject = flag; c.value = value;
        st.visible.kind = FomodCondition::Kind::All;
        st.visible.children << c;
        st.hasVisible = true;
        return st;
    };
    auto raises = [](const QString &name, const QString &flag, const QString &value) {
        FomodPlugin p; p.name = name; p.type = QStringLiteral("Optional");
        FomodFlagValue fv; fv.name = flag; fv.value = value;
        p.conditionFlags << fv;
        return p;
    };

    FomodGroup pick;
    pick.name = QStringLiteral("Select Game");
    pick.type = QStringLiteral("SelectExactlyOne");
    pick.plugins = {raises(QStringLiteral("Skyrim Special Edition"),
                           QStringLiteral("game"), QStringLiteral("sse")),
                    raises(QStringLiteral("Skyrim VR"),
                           QStringLiteral("game"), QStringLiteral("vr"))};
    FomodStep s0; s0.name = QStringLiteral("Select Game"); s0.groups = {pick};

    FomodStep s1 = gated(QStringLiteral("Select SSE Version"),
                         QStringLiteral("game"), QStringLiteral("sse"));
    FomodStep s2 = gated(QStringLiteral("Select VR Version"),
                         QStringLiteral("game"), QStringLiteral("vr"));
    const QList<FomodStep> steps = {s0, s1, s2};

    const fomod::Facts none{};
    {   // SSE picked: its version page shows, the VR one does not.
        auto checked = [](int si, int gi, int pi) {
            return si == 0 && gi == 0 && pi == 0;
        };
        const QList<bool> vis = fomod::visibleSteps(steps, checked, none);
        check("the ungated first page always shows", vis.value(0));
        check("the page its answer names shows",     vis.value(1));
        check("the other storefront's page does not", !vis.value(2), "VR shown");
    }
    {   // VR picked: the mirror image.
        auto checked = [](int si, int gi, int pi) {
            return si == 0 && gi == 0 && pi == 1;
        };
        const QList<bool> vis = fomod::visibleSteps(steps, checked, none);
        check("picking the other one swaps which page shows",
              !vis.value(1) && vis.value(2));
    }
    {   // Nothing picked: neither gated page is shown, since no flag is set.
        auto checked = [](int, int, int) { return false; };
        const QList<bool> vis = fomod::visibleSteps(steps, checked, none);
        check("with no answer yet, a gated page stays hidden",
              vis.value(0) && !vis.value(1) && !vis.value(2));
    }
    {   // A hidden page's own ticks must not raise flags for later pages.
        FomodStep s3 = gated(QStringLiteral("Only after VR"),
                             QStringLiteral("vrsub"), QStringLiteral("yes"));
        FomodStep vrPage = s2;
        FomodGroup g;
        g.name = QStringLiteral("VR sub"); g.type = QStringLiteral("SelectExactlyOne");
        g.plugins = {raises(QStringLiteral("yes"), QStringLiteral("vrsub"),
                            QStringLiteral("yes"))};
        vrPage.groups = {g};
        const QList<FomodStep> chain = {s0, vrPage, s3};
        auto checked = [](int si, int gi, int pi) {
            // SSE chosen, yet the hidden VR page has a tick on it.
            return (si == 0 && gi == 0 && pi == 0) || (si == 1 && gi == 0 && pi == 0);
        };
        const QList<bool> vis = fomod::visibleSteps(chain, checked, none);
        check("a hidden page is hidden", !vis.value(1));
        check("and raises no flag, so what it would unlock stays hidden too",
              !vis.value(2), "the hidden page's tick leaked");
        const auto flags = fomod::activeFlags(chain, vis, checked);
        check("its flag is not in the active set", !flags.contains(QStringLiteral("vrsub")),
              flags.value(QStringLiteral("vrsub")));
    }
    {   // No <visible> anywhere: every page shows, as before.
        FomodStep a; a.name = QStringLiteral("A");
        FomodStep b; b.name = QStringLiteral("B");
        const QList<bool> vis = fomod::visibleSteps({a, b}, {}, none);
        check("an installer that gates nothing shows everything",
              vis.size() == 2 && vis[0] && vis[1]);
    }
}

// Lux step 1: SelectAtMostOne groups, every option Optional, so the page
// opens on the wizard's own "None" and installs no optimized meshes at all.
// A prose requirement must not untick what the MODLIST recommended.
// Unofficial Lux Patchhub step 4, verbatim.
static void plan_testProseRequirementDoesNotUntickARecommendedOption()
{
    std::cout << "\n[planSelections: prose does not override the modlist]\n";
    // requiredMods reads only the FIRST name out of this and drops the rest,
    // so the alternatives ("or Parallax shaderfix") are never looked for.
    const QString req = QStringLiteral(
        "Select this if You're using Parallax textures. Requires ENB or Parallax "
        "shaderfix and Better Dynamic Snow V2 or Simplicity of snow (Parallax "
        "version) to work");
    check("the extractor really does drop the alternatives",
          fomod::requiredMods(req) == QStringList{QStringLiteral("ENB")},
          fomod::requiredMods(req).join(QLatin1Char('|')));

    auto mk = [&](const QString &name) {
        FomodPlugin p; p.name = name; p.description = req;
        p.type = QStringLiteral("Optional"); return p;
    };
    FomodGroup g;
    g.name    = QStringLiteral("Parallax Mesh Patch (No auto detection for these)");
    g.type    = QStringLiteral("SelectAny");
    g.plugins = {mk(QStringLiteral("Lux")), mk(QStringLiteral("Lux Orbis")),
                 mk(QStringLiteral("Lux VIA"))};
    FomodStep st;
    st.name = QStringLiteral("Unofficial Lux Parallax Patch");
    st.groups = {g};

    fomod::PlanContext ctx;
    ctx.installedModNames = {QStringLiteral("Lux"), QStringLiteral("Lux Orbis")};
    const fomod::Plan      p  = fomod::planSelections({st}, ctx);
    const fomod::GroupPlan &gp = p[0][0];

    check("the option whose mod IS installed stays ticked", gp.options[1].checked);
    check("and still says so", gp.options[1].text.contains(QStringLiteral("✅")));
    check("the warning is kept, since ENB really is absent",
          gp.options[1].text.contains(QStringLiteral("needs")));
    // Lux is in the list too, so it is recommended as well; Lux VIA is not.
    check("an option for a mod that is NOT installed is left clear",
          !gp.options[2].checked);
}

// An exclusive group whose options cite Nexus pages: the modlist already
// says which one is yours, so the radio should be on it and not on Vanilla.
// High Quality Ivy's "Stonewalls" page, 2026-12-20.
static void plan_testExclusiveGroupTakesTheInstalledVersion()
{
    std::cout << "\n[planSelections: an exclusive group takes the installed version]\n";
    auto cite = [](const QString &n, int modId) {
        FomodPlugin p; p.name = n; p.type = QStringLiteral("Optional");
        p.description = QStringLiteral(
            "Select this if you use %1: "
            "https://www.nexusmods.com/skyrimspecialedition/mods/%2").arg(n).arg(modId);
        return p;
    };
    FomodPlugin vanilla;
    vanilla.name = QStringLiteral("Vanilla");
    vanilla.type = QStringLiteral("Optional");
    vanilla.description =
        QStringLiteral("Select this option if you are not using stonewall replacers.");

    FomodGroup g;
    g.name    = QStringLiteral("Stonewalls");
    g.type    = QStringLiteral("SelectExactlyOne");
    g.plugins = {vanilla,
                 cite(QStringLiteral("Nordic Stonewalls Version 3.00"), 55555),
                 cite(QStringLiteral("High Poly Project Stonewalls"), 33280),
                 cite(QStringLiteral("Renthal 3D Stonewall"), 66666)};
    FomodStep st;
    st.name = QStringLiteral("Installation");
    st.groups = {g};

    {   // One cited mod installed: the radio moves off Vanilla onto it.
        fomod::PlanContext ctx;
        ctx.installedNexusKeys = {QStringLiteral("skyrimspecialedition/33280")};
        const fomod::Plan       p  = fomod::planSelections({st}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("the installed version is picked", gp.options[2].checked);
        check("and Vanilla is let go", !gp.options[0].checked);
        check("it says why", !gp.options[2].notes.isEmpty());
        check("the others stay clear",
              !gp.options[1].checked && !gp.options[3].checked);
    }
    {   // TWO installed: a choice between them is the user's, not ours.
        fomod::PlanContext ctx;
        ctx.installedNexusKeys = {QStringLiteral("skyrimspecialedition/33280"),
                                  QStringLiteral("skyrimspecialedition/66666")};
        const fomod::Plan       p  = fomod::planSelections({st}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("with two installed the installer's own pick stands",
              gp.options[0].checked);
    }
    {   // None installed: nothing to move to, Vanilla is right anyway.
        fomod::PlanContext      ctx;
        const fomod::Plan       p  = fomod::planSelections({st}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("with none installed Vanilla stays", gp.options[0].checked);
    }
}

static void plan_testVanillaVariantBeatsOurOwnNone()
{
    std::cout << "\n[planSelections: the vanilla variant beats our own None]\n";
    auto mk = [](const QString &name) {
        FomodPlugin p; p.name = name;
        p.type = QStringLiteral("Optional"); return p;
    };
    auto page = [&](const QStringList &optionNames) {
        FomodGroup g;
        g.name = QStringLiteral("Lux optimized Pelts");
        g.type = QStringLiteral("SelectAtMostOne");
        for (const QString &n : optionNames) g.plugins << mk(n);
        FomodStep st; st.name = QStringLiteral("Main files"); st.groups = {g};
        return st;
    };
    const QStringList pelts{QStringLiteral("Vanilla pelts"),
                            QStringLiteral("Vanilla pelts (parallax)"),
                            QStringLiteral("PELTAPALOOZA Pelts"),
                            QStringLiteral("PELTAPALOOZA Pelts (parallax)")};

    {   // No PELTAPALOOZA: the vanilla variant, not None.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Lux"), QStringLiteral("SMIM")};
        const fomod::Plan      p  = fomod::planSelections({page(pelts)}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("the first vanilla variant is picked", gp.options[0].checked);
        check("and our None is let go", !gp.noneChecked);
        check("the parallax twin is not picked too", !gp.options[1].checked);
        check("it says why", !gp.options[0].notes.isEmpty());
    }
    {   // PELTAPALOOZA IS there: not ours to answer, the page is left alone.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("PELTAPALOOZA")};
        const fomod::Plan      p  = fomod::planSelections({page(pelts)}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("the rival is in the list, so this pass stands aside",
              !gp.options[0].checked);
    }
    {   // Checkboxes, which can hold more than one: Lux's own page says
        // "Pick one or all options based on mods you're using", so the
        // vanilla variant AND every variant whose mod is in the list.
        FomodGroup g;
        g.name = QStringLiteral("Lux optimized chandeliers");
        g.type = QStringLiteral("SelectAny");
        for (const QString &n : {QStringLiteral("Vanilla chandeliers"),
                                 QStringLiteral("SMIM chandeliers"),
                                 QStringLiteral("RCI chandeliers"),
                                 QStringLiteral("SD's chandeliers")})
            g.plugins << mk(n);
        FomodStep st; st.name = QStringLiteral("Main files"); st.groups = {g};
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Static Mesh Improvement Mod - SMIM")};
        const fomod::Plan      p  = fomod::planSelections({st}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("the vanilla chandeliers are ticked", gp.options[0].checked);
        check("and SMIM's too, because SMIM is installed", gp.options[1].checked);
        check("RCI is not, nor SD's",
              !gp.options[2].checked && !gp.options[3].checked);
    }
    {   // No vanilla option: nothing to prefer, the page keeps its None.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Lux")};
        const fomod::Plan p = fomod::planSelections(
            {page({QStringLiteral("PELTAPALOOZA Pelts"),
                   QStringLiteral("RUSTIC Pelts")})}, ctx);
        check("without a vanilla option nothing is chosen", p[0][0].noneChecked);
    }
    {   // The author recommended one: that outranks this entirely.
        FomodGroup g;
        g.name = QStringLiteral("Lux optimized tables");
        g.type = QStringLiteral("SelectAtMostOne");
        g.plugins << mk(QStringLiteral("Vanilla"));
        FomodPlugin rec;
        rec.name = QStringLiteral("SD's Table replacer");
        rec.type = QStringLiteral("Recommended");
        g.plugins << rec;
        FomodStep st; st.name = QStringLiteral("Main files"); st.groups = {g};
        fomod::PlanContext ctx;
        const fomod::Plan      p  = fomod::planSelections({st}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("the author's own recommendation still stands",
              gp.options[1].checked && !gp.options[0].checked);
    }
}

static void plan_testStepGivenOverToAnotherMod()
{
    std::cout << "\n[planSelections: a whole step about one other mod]\n";
    auto mk = [](const QString &name) {
        FomodPlugin p; p.name = name;
        p.type = QStringLiteral("Optional"); return p;
    };
    // Retextured Road Signs: a page per worldspace mod it covers, each
    // offering that mod's signs in two weathering styles, or nothing.
    auto page = [&](const QString &subject) {
        FomodGroup g;
        g.name = QStringLiteral("Addon"); g.type = QStringLiteral("SelectExactlyOne");
        g.plugins = {mk(subject + QStringLiteral(" Clean")),
                     mk(subject + QStringLiteral(" Weathered")),
                     mk(QStringLiteral("None"))};
        FomodStep st; st.name = subject; st.groups = {g};
        return st;
    };

    {   // The mod is in the list, so the page applies and None is not it.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Wyrmstooth"),
                                 QStringLiteral("Folkvangr")};
        const fomod::Plan p =
            fomod::planSelections({page(QStringLiteral("Wyrmstooth"))}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("the variants are marked installed",
              gp.options[0].text.contains(QStringLiteral("✅"))
                  && gp.options[1].text.contains(QStringLiteral("✅")),
              gp.options[0].text + QStringLiteral(" | ") + gp.options[1].text);
        check("and say which mod they are for",
              gp.options[0].notes.join(QStringLiteral(" "))
                  .contains(QStringLiteral("Wyrmstooth")),
              gp.options[0].notes.join(QStringLiteral(" ")));
        check("a variant is ticked, not None",
              gp.options[0].checked && !gp.options[2].checked);
        check("and None carries no recommendation",
              !gp.options[2].text.contains(QStringLiteral("Recommended")),
              gp.options[2].text);
    }
    {   // The modlist's own spelling answers for it: the Spanish release of
        // Wyrmstooth is still Wyrmstooth.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Wyrmstooth ESPANOL")};
        const fomod::Plan p =
            fomod::planSelections({page(QStringLiteral("Wyrmstooth"))}, ctx);
        check("the longer modlist name is found",
              p[0][0].options[0].notes.join(QStringLiteral(" "))
                  .contains(QStringLiteral("Wyrmstooth ESPANOL")),
              p[0][0].options[0].notes.join(QStringLiteral(" ")));
    }
    {   // Not in the list: nothing on the page has anything to retexture.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Folkvangr")};
        const fomod::Plan p =
            fomod::planSelections({page(QStringLiteral("Falskaar"))}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("the author's None is the pick", gp.options[2].checked);
        check("and wears the tick",
              gp.options[2].text.contains(QStringLiteral("✅ Recommended")),
              gp.options[2].text);
        check("the variants are warned about",
              gp.options[0].text.contains(QStringLiteral("not installed")),
              gp.options[0].text);
        int on = 0;
        for (const fomod::OptionPlan &o : gp.options) if (o.checked) ++on;
        check("exactly one option is ticked", on == 1, QString::number(on));
    }
    {   // The guard that keeps this off ordinary pages: a step named after a
        // property, whose options repeat it, is not a step about a mod.
        FomodGroup g;
        g.name = QStringLiteral("Size"); g.type = QStringLiteral("SelectExactlyOne");
        g.plugins = {mk(QStringLiteral("Textures 2K")),
                     mk(QStringLiteral("Textures 4K")),
                     mk(QStringLiteral("None"))};
        FomodStep st; st.name = QStringLiteral("Textures"); st.groups = {g};
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Folkvangr")};
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        for (const fomod::OptionPlan &o : p[0][0].options)
            check("  a texture-size page is left alone",
                  !o.text.contains(QStringLiteral("not installed"))
                      && !o.text.contains(QStringLiteral("Recommended")),
                  o.text);
    }
    {   // And the installer's own name is not a mod it is missing.
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Folkvangr")};
        ctx.installingModName = QStringLiteral("Wyrmstooth");
        const fomod::Plan p =
            fomod::planSelections({page(QStringLiteral("Wyrmstooth"))}, ctx);
        for (const fomod::OptionPlan &o : p[0][0].options)
            check("  no warning against the mod being installed",
                  !o.text.contains(QStringLiteral("not installed")), o.text);
    }
}

static void hint_testStepSubjectMod()
{
    std::cout << "\n[stepSubjectMod]\n";
    const QStringList signs = {QStringLiteral("Wyrmstooth Clean"),
                               QStringLiteral("Wyrmstooth Weathered"),
                               QStringLiteral("None")};
    check("a page whose options all repeat its name",
          fomod::stepSubjectMod(QStringLiteral("Wyrmstooth"), signs)
              == QStringLiteral("Wyrmstooth"));
    check("two words work the same",
          fomod::stepSubjectMod(QStringLiteral("Granite Hill"),
                                {QStringLiteral("Granite Hill Clean"),
                                 QStringLiteral("Granite Hill Weathered"),
                                 QStringLiteral("None")})
              == QStringLiteral("Granite Hill"));
    check("case does not matter",
          fomod::stepSubjectMod(QStringLiteral("wyrmstooth"), signs)
              == QStringLiteral("wyrmstooth"));
    check("an option that does not repeat it disqualifies the page",
          fomod::stepSubjectMod(QStringLiteral("Wyrmstooth"),
                                {QStringLiteral("Wyrmstooth Clean"),
                                 QStringLiteral("Weathered"),
                                 QStringLiteral("None")}).isEmpty());
    check("one variant is not a pattern",
          fomod::stepSubjectMod(QStringLiteral("Wyrmstooth"),
                                {QStringLiteral("Wyrmstooth Clean"),
                                 QStringLiteral("None")}).isEmpty());
    check("the name has to lead WORDS, not letters",
          fomod::stepSubjectMod(QStringLiteral("Wyrms"),
                                {QStringLiteral("Wyrmstooth Clean"),
                                 QStringLiteral("Wyrmstooth Weathered")}).isEmpty());
    check("an option that is only the page name adds nothing",
          fomod::stepSubjectMod(QStringLiteral("Wyrmstooth"),
                                {QStringLiteral("Wyrmstooth"),
                                 QStringLiteral("Wyrmstooth Weathered")}).isEmpty());
    check("a generic page name is refused",
          fomod::stepSubjectMod(QStringLiteral("Textures"),
                                {QStringLiteral("Textures 2K"),
                                 QStringLiteral("Textures 4K")}).isEmpty());
    check("so is one made of generic words",
          fomod::stepSubjectMod(QStringLiteral("Main Options"),
                                {QStringLiteral("Main Options A"),
                                 QStringLiteral("Main Options B")}).isEmpty());
    check("but a real name beside a generic word is not",
          fomod::stepSubjectMod(QStringLiteral("Wyrmstooth Patches"),
                                {QStringLiteral("Wyrmstooth Patches Clean"),
                                 QStringLiteral("Wyrmstooth Patches Weathered")})
              == QStringLiteral("Wyrmstooth Patches"));
    check("a nameless page is nothing",
          fomod::stepSubjectMod(QString(), signs).isEmpty());
    check("and a very short one is not a mod",
          fomod::stepSubjectMod(QStringLiteral("AI"),
                                {QStringLiteral("AI Clean"),
                                 QStringLiteral("AI Weathered")}).isEmpty());
}

static void plan_testGroupWhereEveryOptionNeedsAMissingMod()
{
    std::cout << "\n[planSelections: no option is installable, so None is]\n";
    auto mk = [](const QString &name, const QString &desc = {}) {
        FomodPlugin p; p.name = name; p.description = desc;
        p.type = QStringLiteral("Optional"); return p;
    };
    const QString needsFnis = QStringLiteral("Requires FNIS to be installed.");

    {   // Step 2 "Rigs": three rig maps, all needing FNIS, and the None the
        // wizard adds to a SelectAtMostOne group.
        FomodGroup g;
        g.name = "Animation Rig Map"; g.type = "SelectAtMostOne";
        g.plugins = {mk("XPMS(S)E Latest", needsFnis),
                     mk("XPMS(S)E 4.51",   needsFnis),
                     mk("XPMS(S)E TBBP",   needsFnis)};
        FomodStep st; st.name = "Rigs"; st.groups = {g};

        fomod::PlanContext ctx;                 // a list with no FNIS
        ctx.installedModNames = {QStringLiteral("Open Animation Replacer")};
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("the wizard's None is picked", gp.hasNone && gp.noneChecked);
        check("and it carries the tick",
              gp.noneBadge.contains(QStringLiteral("✅ Recommended")), gp.noneBadge);
        check("with the reason on it", gp.noneToolTip.contains(QStringLiteral("nothing ever reads")),
              gp.noneToolTip);
        for (const fomod::OptionPlan &o : gp.options)
            check("  no rig map is ticked", !o.checked, o.text);
    }
    {   // Step 3 "Ingame Customizing": the author's own way out, and a
        // combination option that carries no badge of its own.
        FomodGroup g;
        g.name = "Character and Weapons"; g.type = "SelectExactlyOne";
        g.plugins = {mk("RaceMenu"),
                     mk("RaceMenu + XPMS(S)E MCM"),
                     mk("XPMS(S)E MCM"),
                     mk("None or other mods")};
        FomodStep st; st.name = "Ingame Customizing"; st.groups = {g};

        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("Open Animation Replacer")};
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        check("the author's None is the pick", gp.options[3].checked);
        check("and wears the tick",
              gp.options[3].text.contains(QStringLiteral("✅ Recommended")),
              gp.options[3].text);
        check("the combination option is not picked either", !gp.options[1].checked);
        int on = 0;
        for (const fomod::OptionPlan &o : gp.options) if (o.checked) ++on;
        check("exactly one option is ticked", on == 1, QString::number(on));
    }
    {   // The guard: one option IS installable, so the group keeps its pick.
        FomodGroup g;
        g.name = "Body"; g.type = "SelectExactlyOne";
        g.plugins = {mk("CBBE"), mk("UNP"), mk("None - install none of these")};
        FomodStep st; st.name = "Body"; st.groups = {g};
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("CBBE")};
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        check("an installed option keeps the group off None",
              !p[0][0].options[2].text.contains(QStringLiteral("✅ Recommended")),
              p[0][0].options[2].text);
    }
    {   // And a group nothing warned about is left entirely alone.
        FomodGroup g;
        g.name = "Texture Size"; g.type = "SelectExactlyOne";
        g.plugins = {mk("2K"), mk("1K"), mk("None - install none of these")};
        FomodStep st; st.name = "Textures"; st.groups = {g};
        const fomod::Plan p = fomod::planSelections({st}, fomod::PlanContext{});
        check("a group with no warnings is untouched",
              !p[0][0].options[2].text.contains(QStringLiteral("✅ Recommended")),
              p[0][0].options[2].text);
    }

    {   // Extra Icons for FIS: a plain <type name="Recommended"/>, nothing to
        // check it against, and the wizard ticks it anyway. It wears the tick
        // too - and because the author already wrote the word into the name,
        // only the tick is added.
        FomodGroup g;
        g.name = "Choose"; g.type = "SelectExactlyOne";
        g.plugins = {mk("ESP Plugin (Recommended)"), mk("Complex Item Sorter")};
        g.plugins[0].type = "Recommended";
        FomodStep st; st.name = "Choose"; st.groups = {g};
        const fomod::Plan p = fomod::planSelections({st}, fomod::PlanContext{});
        const fomod::GroupPlan &gp = p[0][0];
        check("the installer's pick is ticked", gp.options[0].checked);
        check("and it wears the badge",
              gp.options[0].text.contains(QChar(0x2705)), gp.options[0].text);
        check("without saying Recommended twice",
              !gp.options[0].text.contains(QStringLiteral("✅ Recommended")),
              gp.options[0].text);
        check("and the note names who recommends it",
              gp.options[0].notes.join(QChar('|'))
                  .contains(QStringLiteral("The installer recommends")),
              gp.options[0].notes.join(QChar('|')));
        check("the other option gets nothing",
              !gp.options[1].text.contains(QChar(0x2705)), gp.options[1].text);
    }
    {   // The same, with the word only in the type: the full badge then.
        FomodGroup g;
        g.name = "Choose"; g.type = "SelectExactlyOne";
        g.plugins = {mk("ESP Plugin"), mk("Complex Item Sorter")};
        g.plugins[0].type = "Recommended";
        FomodStep st; st.name = "Choose"; st.groups = {g};
        const fomod::Plan p = fomod::planSelections({st}, fomod::PlanContext{});
        check("the badge spells it out",
              p[0][0].options[0].text.contains(QStringLiteral("✅ Recommended")),
              p[0][0].options[0].text);
    }
    {   // The guard: a Recommended option the wizard did NOT pick stays bare,
        // or the page would show a tick next to an option it is not taking.
        FomodGroup g;
        g.name = "Body"; g.type = "SelectExactlyOne";
        g.plugins = {mk("CBBE"), mk("UNP")};
        g.plugins[1].type = "Recommended";
        FomodStep st; st.name = "Body"; st.groups = {g};
        fomod::PlanContext ctx;
        ctx.installedModNames = {QStringLiteral("CBBE")};
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const fomod::GroupPlan &gp = p[0][0];
        if (!gp.options[1].checked)
            check("an unpicked Recommended wears no tick",
                  !gp.options[1].text.contains(QChar(0x2705)),
                  gp.options[1].text);
    }
}

// The builds an option name states, and the pick that follows from them.
// Stamina Combat NG reported this: a 1.7.104 game was offered the
// 1.6.317-1.6.1179 range and told it matched.
static void plan_testRuntimeVersionsStatedInNames()
{
    std::cout << "\n[versionsIn: the builds a name states outright]\n";
    auto V = [](int ma, int mi, int b) {
        return pe_info::Version{ma, mi, b, 0, true};
    };
    const auto claim = &fomod::versionsIn;

    check("a lone build covers itself",
          claim("Skyrim SE 1.5.97").covers(V(1, 5, 97)));
    check("and nothing else",
          !claim("Skyrim SE 1.5.97").covers(V(1, 7, 104)));

    const auto range = claim("Skyrim AE 1.6.317 to 1.6.1179 (Steam or GOG)");
    check("a range covers its ends", range.covers(V(1, 6, 317))
                                     && range.covers(V(1, 6, 1179)));
    check("and the middle", range.covers(V(1, 6, 640)));
    // The whole bug in one assertion: 1.6.1179 is not later than 1.7.104.
    check("but NOT a build past its top, even with a bigger third part",
          !range.covers(V(1, 7, 104)));
    check("nor one below its bottom", !range.covers(V(1, 6, 97)));

    const auto list = claim("Skyrim 1.7.99 / 1.7.104");
    check("a slash is a list of builds, not a range",
          list.covers(V(1, 7, 99)) && list.covers(V(1, 7, 104)));
    check("so the gap between them is not covered", !list.covers(V(1, 7, 101)));

    check("an open top covers later builds",
          claim("SSE v1.6.629+").covers(V(1, 7, 104)));
    check("'and earlier' covers earlier ones",
          claim("1.5.97 and earlier").covers(V(1, 4, 15)));
    check("a bare line covers the whole line",
          claim("Skyrim AE 1.6").covers(V(1, 6, 1179)));
    check("a name with no version states nothing",
          !claim("Core Files").stated());

    std::cout << "\n[chooseRuntimeOption: three tiers, not two]\n";
    const QStringList three = {
        QStringLiteral("Skyrim SE 1.5.97"),
        QStringLiteral("Skyrim AE 1.6.317 to 1.6.1179 (Steam or GOG)"),
        QStringLiteral("Skyrim 1.7.99 / 1.7.104"),
    };
    auto pick = [&](const pe_info::Version &v) {
        return fomod::chooseRuntimeOption(three, QStringLiteral("skyrimanniversaryedition"), v);
    };
    const auto on17 = pick(V(1, 7, 104));
    check("1.7.104 picks the 1.7 option", on17.pick == 2, QString::number(on17.pick));
    check("and the group still reads as a runtime question", on17.offersRuntimes);
    check("1.6.640 still picks the AE range", pick(V(1, 6, 640)).pick == 1);
    check("1.5.97 still picks the SE build", pick(V(1, 5, 97)).pick == 0);

    // Two options covering the installed build is the installer being loose,
    // not an answer: fall through to the words rather than taking the first.
    const QStringList loose = {
        QStringLiteral("Skyrim SE 1.5.97"),
        QStringLiteral("Skyrim AE 1.6.629 and later"),
        QStringLiteral("Skyrim 1.7.104"),
    };
    const auto amb = fomod::chooseRuntimeOption(
        loose, QStringLiteral("skyrimanniversaryedition"), V(1, 7, 104));
    check("an ambiguous cover falls through to the AE/SE words",
          amb.pick == 1, QString::number(amb.pick));
}

// Pass A2 when the profile knows what language its mods are in. Oblivion
// Interaction Icons reported this: eight languages, none of them English, so
// the English rule could not fire and the page recommended nothing.
static void plan_testLanguageGroupPrefersTheModlistLanguage()
{
    std::cout << "\n[planSelections: the modlist's own language over English]\n";
    auto mk = [](const QString &name) {
        FomodPlugin p; p.name = name; p.type = QStringLiteral("Optional"); return p;
    };
    FomodGroup lang;
    lang.name = "Translations"; lang.type = "SelectAtMostOne";
    lang.plugins = {mk("CN - Chinese"), mk("DE - German"), mk("ES - Spanish"),
                    mk("FR - French"),  mk("JP - Japanese"), mk("PL - Polish"),
                    mk("RU - Russian"), mk("BR - Portuguese")};
    FomodStep st; st.name = "Main Files"; st.groups = {lang};

    {
        fomod::PlanContext ctx;
        ctx.targetLanguage = QStringLiteral("spanish");
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const fomod::OptionPlan &es = p[0][0].options[2];
        check("Spanish is the one selected", es.checked);
        check("and it says so", es.text.contains(QStringLiteral("✅ Recommended - Spanish")),
              es.text);
        check("with the reason under it",
              !es.notes.isEmpty() && es.notes.first().contains(QStringLiteral("Spanish")),
              es.notes.value(0));
        int others = 0;
        for (int i = 0; i < p[0][0].options.size(); ++i)
            if (i != 2 && p[0][0].options[i].checked) ++others;
        check("and nothing else is", others == 0);
    }
    {   // Same installer, a profile that translates into German.
        fomod::PlanContext ctx;
        ctx.targetLanguage = QStringLiteral("german");
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        check("a German profile gets German",
              p[0][0].options[1].checked && !p[0][0].options[2].checked);
    }
    {   // Never been asked: the old behaviour, which here is to say nothing.
        const fomod::Plan p = fomod::planSelections({st}, fomod::PlanContext{});
        for (const fomod::OptionPlan &o : p[0][0].options)
            check("an unset language leaves every option alone",
                  !o.text.contains(QStringLiteral("Recommended -")), o.text);
    }
    {   // The modlist's language wins over English when both are offered.
        FomodGroup g;
        g.name = "Language"; g.type = "SelectExactlyOne";
        g.plugins = {mk("English"), mk("ES - Spanish")};
        FomodStep s2; s2.name = "Language"; s2.groups = {g};
        fomod::PlanContext ctx;
        ctx.targetLanguage = QStringLiteral("spanish");
        const fomod::Plan p = fomod::planSelections({s2}, ctx);
        check("Spanish beats the English fallback",
              p[0][0].options[1].checked && !p[0][0].options[0].checked);
    }
    {   // One language option is not a language question - a mod whose only
        // "language" word is its own name must not be auto-ticked.
        FomodGroup g;
        g.name = "Optional"; g.type = "SelectAny";
        g.plugins = {mk("Spanish Fly Potion"), mk("Core Files")};
        FomodStep s3; s3.name = "Extras"; s3.groups = {g};
        fomod::PlanContext ctx;
        ctx.targetLanguage = QStringLiteral("spanish");
        const fomod::Plan p = fomod::planSelections({s3}, ctx);
        check("a lone language-named option is left alone",
              !p[0][0].options[0].text.contains(QStringLiteral("Recommended - Spanish")),
              p[0][0].options[0].text);
    }
}

// Pass A2 over the installer that reported this: Animated Carriage's step 2.
static void plan_testLanguageGroupPrefersEnglish()
{
    std::cout << "\n[planSelections: English over the installer's own language]\n";
    auto mk = [](const QString &name) {
        FomodPlugin p; p.name = name; p.type = QStringLiteral("Optional"); return p;
    };

    {   // 日本語 first, which is what the FOMOD pre-selected.
        FomodGroup lang;
        lang.name = "Please select a language."; lang.type = "SelectExactlyOne";
        lang.plugins = {mk("日本語"), mk("English")};
        FomodStep st; st.name = "Step 2 of 2"; st.groups = {lang};

        const fomod::Plan p = fomod::planSelections({st}, fomod::PlanContext{});
        const fomod::OptionPlan &jp  = p[0][0].options[0];
        const fomod::OptionPlan &eng = p[0][0].options[1];
        check("English is selected, Japanese is not", eng.checked && !jp.checked);
        check("and it carries the green tick",
              eng.text.contains(QStringLiteral("✅ Recommended - English")), eng.text);
        check("Japanese keeps its plain name", jp.text == QStringLiteral("日本語"), jp.text);

        // The language is a fact about this user, not a preference carried
        // over from whatever was picked last time.
        fomod::PlanContext again;
        again.priorChoices = fomod_choices::encode({st}, {fomod_choices::key(0, 0, 0)});
        const fomod::Plan q = fomod::planSelections({st}, again);
        check("a stored Japanese pick does not override it",
              q[0][0].options[1].checked && !q[0][0].options[0].checked);
    }
    {   // The pair the Russian-only version already handled.
        FomodGroup lang;
        lang.name = "Language"; lang.type = "SelectExactlyOne";
        lang.plugins = {mk("Русский"), mk("English")};
        FomodStep st; st.name = "Language"; st.groups = {lang};
        const fomod::Plan p = fomod::planSelections({st}, fomod::PlanContext{});
        check("Russian against English still picks English",
              p[0][0].options[1].checked && !p[0][0].options[0].checked);
    }
    {   // Nothing here is a language, so the installer's own default stands.
        FomodGroup g;
        g.name = "Texture Size"; g.type = "SelectExactlyOne";
        g.plugins = {mk("2K Textures"), mk("1K Textures")};
        FomodStep st; st.name = "Textures"; st.groups = {g};
        const fomod::Plan p = fomod::planSelections({st}, fomod::PlanContext{});
        check("a group with no language is left alone",
              !p[0][0].options[0].text.contains(QStringLiteral("Recommended - English"))
              && !p[0][0].options[1].text.contains(QStringLiteral("Recommended - English")));
    }
}

// The three verdicts Legionary - A Spear Integration got wrong, with the
// descriptions read out of its own fomod/ModuleConfig.xml.
static const char *kLegIed =
    "Requires Immersive Equipment Displays. The included preset will place "
    "one-handed spears on back when unequipped. Need to go through extra steps "
    "to enable it. Read more on Legionary's page.";
static const char *kLegStandalone =
    "Requires XPMSSE skeleton files. The included SKSE plugin places one-handed "
    "spears on back when unequipped. Not compatible with Immersive Equipment "
    "Displays.";

static void plan_testRequiredNamesTheOptionItself()
{
    std::cout << "\n[requiredMods: a requirement that names its own option]\n";

    QStringList self;
    const QStringList req = fomod::requiredMods(
        QString::fromLatin1(kLegIed), QStringLiteral("Immersive Equipment Displays"),
        QStringLiteral("Spears on Back - Placement"), &self);
    check("it is not returned as a plain requirement", req.isEmpty(), req.join(", "));
    check("but it is reported as naming the option",
          self == QStringList{ QStringLiteral("Immersive Equipment Displays") },
          self.join(", "));

    // The case the self-reference guard exists for: this installer's own
    // files, which no modlist will ever hold.
    QStringList own;
    const QStringList main = fomod::requiredMods(
        QStringLiteral("Required Main Files."), QStringLiteral("Main Files"),
        QStringLiteral("Required"), &own);
    check("the installer's own entry is still no requirement", main.isEmpty(),
          main.join(", "));

    // "Not compatible with X" was read as needing X, because "compatible"
    // is one of the patch phrasings.
    QStringList none;
    const QStringList standalone = fomod::requiredMods(
        QString::fromLatin1(kLegStandalone), QStringLiteral("Standalone"),
        QStringLiteral("Spears on Back - Placement"), &none);
    check("a requirement before a negated clause survives",
          standalone.contains(QStringLiteral("XPMSSE")), standalone.join(", "));
    check("and the mod it is NOT compatible with is not required too",
          !standalone.contains(QStringLiteral("Immersive Equipment Displays")),
          standalone.join(", "));
}

// Legionary step 6: "Requires Spell Perk Item Distributior (SPID)." - the
// author's own typo, against a modlist holding "Spell Perk Item Distributor
// (SPID)". The long name cannot match; the acronym has to.
static void plan_testAcronymInBracketsIsTheName()
{
    std::cout << "\n[needleMatchesName: a mod's own acronym, in brackets]\n";
    const auto m = &mod_match::needleMatchesName;

    check("the bracketed acronym is the name",
          m(QStringLiteral("SPID"),
            QStringLiteral("Spell Perk Item Distributor (SPID)")));
    check("and so is KID's",
          m(QStringLiteral("KID"), QStringLiteral("Keyword Item Distributor (KID)")));
    // The reason short needles are anchored at all: a mod that merely names
    // what it is for must not answer for it.
    check("a short needle loose in a name still does not match",
          !m(QStringLiteral("MWSE"),
             QStringLiteral("Graphic Herbalism MWSE - OpenMW")));
    check("leading the name still matches",
          m(QStringLiteral("Ashfall"), QStringLiteral("Ashfall - Survival Sim")));
    check("a long needle matches anywhere, as before",
          m(QStringLiteral("Static Mesh Improvement Mod"),
            QStringLiteral("SMIM - Static Mesh Improvement Mod")));

    // The whole sentence, through the parser: the acronym must survive its
    // brackets as a candidate of its own rather than being glued onto the
    // misspelled long name.
    QStringList self;
    const QStringList req = fomod::requiredMods(
        QStringLiteral("Requires Spell Perk Item Distributior (SPID). Distributes "
                       "Legionary's piercing damage perks to NPCs."),
        QStringLiteral("Perk Distribution for NPCs - Vanilla"),
        QStringLiteral("Addons"), &self);
    check("the acronym is a candidate in its own right",
          req.contains(QStringLiteral("SPID")), req.join(" | "));

    // End to end: the option must not claim a mod the user has is missing.
    FomodPlugin p;
    p.name = QStringLiteral("Perk Distribution for NPCs - Vanilla");
    p.type = QStringLiteral("Optional");
    p.description = QStringLiteral("Requires Spell Perk Item Distributior (SPID). "
                                   "Distributes Legionary's piercing damage perks to NPCs.");
    FomodGroup g;
    g.name = QStringLiteral("Addons");
    g.type = QStringLiteral("SelectAtMostOne");
    g.plugins = { p };
    FomodStep st;
    st.name = QStringLiteral("Perk Distribution");
    st.groups = { g };

    fomod::PlanContext ctx;
    ctx.installedModNames = { QStringLiteral("Spell Perk Item Distributor (SPID)") };
    const fomod::Plan plan = fomod::planSelections({st}, ctx);
    check("an installed SPID is found despite the author's spelling",
          plan[0][0].options[0].text.contains(QStringLiteral("✅ SPID ✓")),
          plan[0][0].options[0].text);

    fomod::PlanContext without;
    const fomod::Plan absent = fomod::planSelections({st}, without);
    check("and it is still reported missing when it really is",
          absent[0][0].options[0].text.contains(QStringLiteral("needs")),
          absent[0][0].options[0].text);
}

static void plan_testGenericInstallerWords()
{
    std::cout << "\n[isGenericInstallerWord: the installer's own vocabulary]\n";
    const auto generic = &fomod::isGenericInstallerWord;
    check("Core",        generic(QStringLiteral("Core")));
    check("Core Files",  generic(QStringLiteral("Core Files")));
    check("Main Module", generic(QStringLiteral("Main Module")));
    check("Optional",    generic(QStringLiteral("Optional")));
    // A mod really called this keeps its name.
    check("Core Impact Framework is a mod",
          !generic(QStringLiteral("Core Impact Framework")));
    check("and so is Immersive Equipment Displays",
          !generic(QStringLiteral("Immersive Equipment Displays")));
    check("a qualified name is a name",
          !generic(QStringLiteral("Standalone Spears")));
    // The variant vocabulary. A bare "Simple" in an INI-version group found
    // "Simple Dual Sheath" in the modlist and moved the radio off the
    // option the author had called Recommended (2026-12-18).
    check("Simple", generic(QStringLiteral("Simple")));
    check("Complex", generic(QStringLiteral("Complex")));
    check("None", generic(QStringLiteral("None")));
    check("Performance version", generic(QStringLiteral("Performance version")));
    check("but Simple Dual Sheath is a mod",
          !generic(QStringLiteral("Simple Dual Sheath")));
    check("and Classic Classes and Birthsigns is one too",
          !generic(QStringLiteral("Classic Classes and Birthsigns")));
}

static void plan_testNoticeOptionNames()
{
    std::cout << "\n[isNoticeOption: a heading written as an option]\n";
    const auto notice = &fomod::isNoticeOption;
    check("INSTRUCTIONS",      notice(QStringLiteral("INSTRUCTIONS")));
    check("Instruction",       notice(QStringLiteral("Instruction")));
    check("fenced and shouted",
          notice(QStringLiteral("--- READ ME ---")));
    check("PLEASE READ",       notice(QStringLiteral("** PLEASE READ **")));
    check("NOTICE!!",          notice(QStringLiteral("NOTICE!!")));
    check("Read this first",   notice(QStringLiteral("Read this first")));
    check("IMPORTANT",         notice(QStringLiteral("IMPORTANT")));
    // The whole label has to be one of these: a mod, or an option that says
    // what it installs, keeps its name whatever word it starts with.
    check("Important Information - Lore Notes is not one",
          !notice(QStringLiteral("Important Information - Lore Notes")));
    check("nor is Readme and Patches",
          !notice(QStringLiteral("Readme and Patches")));
    check("nor Notes of the Fallen",
          !notice(QStringLiteral("Notes of the Fallen")));
    check("nor Warning Signs Retexture",
          !notice(QStringLiteral("Warning Signs Retexture")));
}

// Valhalla A Combat Survival Accord, step 4: three 1.7 builds of a combat
// mod and a "None". The modlist has Valhalla Combat, whose own DLL already
// runs on this game - so the wizard used to tick a build and swap a working
// file, and picked Reborn's at that (2026-12-18).
static void plan_testRebuildGroupLeavesAWorkingModAlone()
{
    std::cout << "\n[planSelections: builds of a mod you already run]\n";
    auto mk = [](const char *name, const char *desc) {
        FomodPlugin p;
        p.name        = QString::fromLatin1(name);
        p.type        = QStringLiteral("Optional");
        p.description = QString::fromLatin1(desc);
        return p;
    };
    FomodGroup g;
    g.name    = QStringLiteral("Valhalla Combat - pick the one you run");
    g.type    = QStringLiteral("SelectExactlyOne");
    g.plugins = {
        mk("Valhalla Combat (original) - 1.7 build with Stop On Slash built in",
           "Replaces Valhalla Combat's plugin and DLL with a build that runs on "
           "Skyrim 1.7.104."),
        mk("Valhalla Combat Reborn - 1.7 build",
           "The DLL of Reborn, made to run on Skyrim 1.7.104."),
        mk("None - install none of these", "Installs nothing from this group."),
    };
    FomodStep st;
    st.name   = QStringLiteral("Combat");
    st.groups = { g };

    {   // The mod is installed and its DLL loads: nothing here is wanted.
        fomod::PlanContext ctx;
        ctx.installedModNames = { QStringLiteral("Valhalla Combat"),
                                  QStringLiteral("Precision - Accurate Melee Collisions") };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        check("None is the pick", p[0][0].options[2].checked,
              QStringLiteral("%1/%2/%3")
                  .arg(p[0][0].options[0].checked)
                  .arg(p[0][0].options[1].checked)
                  .arg(p[0][0].options[2].checked));
        check("and it says why", p[0][0].options[2].text.contains(QStringLiteral("✅")) &&
                                     !p[0][0].options[2].notes.isEmpty(),
              p[0][0].options[2].notes.join('|'));
    }
    {   // The same group when that mod's DLL is the one that cannot load.
        fomod::PlanContext ctx;
        ctx.installedModNames    = { QStringLiteral("Valhalla Combat") };
        ctx.modsWithOutdatedDll  = { QStringLiteral("valhalla combat") };
        const fomod::Plan p      = fomod::planSelections({st}, ctx);
        check("a rebuild is the point then, so None is not forced",
              !p[0][0].options[2].checked);
    }
    {   // A choice of variants, not of builds: the installed one still wins.
        FomodGroup body;
        body.name    = QStringLiteral("Body");
        body.type    = QStringLiteral("SelectExactlyOne");
        body.plugins = { mk("CBBE", "The CBBE meshes."), mk("UNP", "The UNP meshes."),
                         mk("None - install none of these", "Nothing.") };
        FomodStep bs;
        bs.name   = QStringLiteral("Body");
        bs.groups = { body };
        fomod::PlanContext ctx;
        ctx.installedModNames = { QStringLiteral("CBBE") };
        const fomod::Plan p   = fomod::planSelections({bs}, ctx);
        check("nothing there is a rebuild, so None is left alone",
              !p[0][0].options[2].checked);
    }
}

static void plan_testLegionaryPlacementGroup()
{
    std::cout << "\n[planSelections: the Legionary placement group]\n";
    auto mk = [](const QString &name, const char *desc) {
        FomodPlugin p;
        p.name = name;
        p.type = QStringLiteral("Optional");
        p.description = QString::fromLatin1(desc);
        return p;
    };
    FomodGroup placement;
    placement.name = QStringLiteral("Spears on Back - Placement");
    placement.type = QStringLiteral("SelectAtMostOne");
    placement.plugins = { mk(QStringLiteral("Standalone"), kLegStandalone),
                          mk(QStringLiteral("Immersive Equipment Displays"), kLegIed) };
    FomodStep st;
    st.name = QStringLiteral("Animation Setup");
    st.groups = { placement };

    {   // The report: IED installed, XPMSSE not.
        fomod::PlanContext ctx;
        ctx.installedModNames = { QStringLiteral("Immersive Equipment Displays"),
                                  QStringLiteral("Open Animation Replacer"),
                                  QStringLiteral("Core Impact Framework (CIF)") };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const fomod::OptionPlan &standalone = p[0][0].options[0];
        const fomod::OptionPlan &ied        = p[0][0].options[1];

        check("the option named after an installed mod says so",
              ied.text.contains(QStringLiteral("✅")), ied.text);
        // Identified from the modlist, it is the one placement the user can
        // actually use, so it is picked - and badged once, not by every pass
        // that noticed.
        check("and, being the installed one, it is picked", ied.checked, ied.text);
        check("with a single tick on it",
              ied.text.count(QStringLiteral("✅")) == 1, ied.text);
        check("the option needing a mod that is absent says THAT mod",
              standalone.text.contains(QStringLiteral("XPMSSE"))
                  && !standalone.text.contains(QStringLiteral("✅")),
              standalone.text);
        check("it does not claim the mod it is incompatible with",
              !standalone.text.contains(QStringLiteral("✅ Immersive")),
              standalone.text);
    }
    {   // IED not installed: the self-named requirement says nothing at all,
        // because the name alone is not evidence that such a mod exists.
        fomod::PlanContext ctx;
        ctx.installedModNames = { QStringLiteral("Open Animation Replacer") };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const fomod::OptionPlan &ied = p[0][0].options[1];
        check("an absent self-named requirement is silent, not a warning",
              ied.text == QStringLiteral("Immersive Equipment Displays"), ied.text);
    }
}

// RS Children Overhaul's "Main Patches": an option named by the acronym, on a
// list that spells the mod out. mod_aliases has carried USSEP ->  Unofficial
// Skyrim Special Edition Patch from the start; the checkbox pass just never
// asked it.
static void plan_testAcronymOptionFindsTheSpelledOutMod()
{
    std::cout << "\n[planSelections: an option called USSEP, a row that is not]\n";
    auto mk = [](const QString &name) {
        FomodPlugin p; p.name = name; p.type = QStringLiteral("Optional"); return p;
    };
    FomodGroup g;
    g.name = QStringLiteral("Main Patches");
    g.type = QStringLiteral("SelectAny");
    g.plugins = { mk(QStringLiteral("USSEP")), mk(QStringLiteral("Playable")) };
    FomodStep st;
    st.name = QStringLiteral("2. Patches");
    st.groups = { g };

    {   // The user's real rows, including the Spanish translation that must
        // not be what answers for it.
        fomod::PlanContext ctx;
        ctx.installedModNames = {
            QStringLiteral("Unofficial Skyrim Special Edition Patch"),
            QStringLiteral("(Actualizado 4.3.8a) Unofficial SSE Patch - Spanish (Voces y Textos)"),
            QStringLiteral("Open Animation Replacer"),
        };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const fomod::OptionPlan &ussep = p[0][0].options[0];
        check("the acronym finds the mod spelled out",
              ussep.text.contains(QStringLiteral("✅")), ussep.text);
        check("and it is ticked, being a patch for a mod that is there",
              ussep.checked, ussep.text);
        check("an ordinary option beside it is left alone",
              !p[0][0].options[1].text.contains(QStringLiteral("✅")),
              p[0][0].options[1].text);
    }
    {   // Without it, nothing is claimed.
        fomod::PlanContext ctx;
        ctx.installedModNames = { QStringLiteral("Open Animation Replacer") };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        check("with no such mod the option says nothing",
              !p[0][0].options[0].text.contains(QStringLiteral("✅")),
              p[0][0].options[0].text);
    }
}

// Pandorable's NPCs - Males, step 6 of 6: the same acronym in both options of
// an exclusive pair, one of them denying it. Both were ticked green and both
// said "Installed in your mod list, so this option will use it", under a note
// that began "I = " - the label's first word, which the acronym slice assumed
// would be the acronym.
static void plan_testHaveAndDontHavePair()
{
    auto mk = [](const QString &name) {
        FomodPlugin p; p.name = name; p.type = QStringLiteral("Optional"); return p;
    };
    FomodGroup g;
    g.name    = QStringLiteral("USSEP");
    g.type    = QStringLiteral("SelectExactlyOne");
    g.plugins = { mk(QStringLiteral("I have USSEP")),
                  mk(QStringLiteral("I DON'T have USSEP")) };
    FomodStep st;
    st.name   = QStringLiteral("USSEP");
    st.groups = { g };

    {
        std::cout << "\n[planSelections: I have / I DON'T have, on a list that has it]\n";
        fomod::PlanContext ctx;
        ctx.installedModNames = {
            QStringLiteral("Unofficial Skyrim Special Edition Patch (USSEP)"),
            QStringLiteral("Lawless - A Bandit Overhaul"),
        };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const fomod::OptionPlan &have   = p[0][0].options[0];
        const fomod::OptionPlan &havent = p[0][0].options[1];

        check("the positive option is ticked and marked",
              have.checked && have.text.contains(QStringLiteral("✅")), have.text);
        check("the note names the acronym, not the first word",
              have.notes.join(' ').contains(
                  QStringLiteral("USSEP = Unofficial Skyrim Special Edition Patch")),
              have.notes.join(" | "));
        check("and never \"I = \"",
              !have.notes.join(' ').contains(QStringLiteral("I = ")),
              have.notes.join(" | "));
        check("the denial is not ticked", !havent.checked, havent.text);
        check("carries no green tick",
              !havent.text.contains(QStringLiteral("✅")), havent.text);
        check("and does not claim the mod is installed",
              !havent.notes.join(' ').contains(QStringLiteral("Installed in your mod list")),
              havent.notes.join(" | "));
    }
    {
        std::cout << "\n[planSelections: the same pair, on a list without it]\n";
        fomod::PlanContext ctx;
        ctx.installedModNames = { QStringLiteral("Lawless - A Bandit Overhaul") };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        const fomod::OptionPlan &have   = p[0][0].options[0];
        const fomod::OptionPlan &havent = p[0][0].options[1];

        check("the denial is the one picked", havent.checked, havent.text);
        check("and says which mod you lack",
              havent.notes.join(' ').contains(
                  QStringLiteral("Unofficial Skyrim Special Edition Patch is not in "
                                 "your mod list")),
              havent.notes.join(" | "));
        check("the positive option warns instead",
              !have.checked && have.text.contains(QStringLiteral("⚠")), have.text);
    }
}

// Lux Via step 1, end to end, with the machine fact the pass turns on.
static void plan_testEnbPair()
{
    auto mk = [](const QString &name) {
        FomodPlugin p; p.name = name; p.type = QStringLiteral("Optional"); return p;
    };
    FomodGroup g;
    g.name    = QStringLiteral("Lux Resource Pack");
    g.type    = QStringLiteral("SelectExactlyOne");
    g.plugins = { mk(QStringLiteral("Lux Resource Pack (ENB Light)")),
                  mk(QStringLiteral("Lux Resource Pack (No ENB light)")) };
    FomodStep st;
    st.name   = QStringLiteral("Main plugin and resources");
    st.groups = { g };

    {
        std::cout << "\n[planSelections: no ENB, but Community Shaders renders them]\n";
        fomod::PlanContext ctx;
        ctx.gameId            = QStringLiteral("skyrimanniversaryedition");
        ctx.enb               = enb_detect::State::Absent;
        ctx.installedModNames = { QStringLiteral("Community Shaders"),
                                  QStringLiteral("Lawless - A Bandit Overhaul") };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        check("the ENB-light option is the pick", p[0][0].options[0].checked);
        check("and says why, since it looks wrong at a glance",
              p[0][0].options[0].notes.join(' ').contains(QStringLiteral("Community Shaders")),
              p[0][0].options[0].notes.join(" | "));
        check("the other half is not ticked", !p[0][0].options[1].checked);

        // A machine fact outranks a stored pick, the invariant every other
        // fact-driven pass closes on.
        fomod::PlanContext again = ctx;
        again.priorChoices = fomod_choices::encode({st}, {fomod_choices::key(0, 0, 1)});
        check("a stored No-ENB pick does not override it",
              fomod::planSelections({st}, again)[0][0].options[0].checked);
    }
    {
        std::cout << "\n[planSelections: nothing that can render them]\n";
        fomod::PlanContext ctx;
        ctx.gameId            = QStringLiteral("skyrimanniversaryedition");
        ctx.enb               = enb_detect::State::Absent;
        ctx.installedModNames = { QStringLiteral("Lawless - A Bandit Overhaul") };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        check("the No-ENB option is the pick", p[0][0].options[1].checked);
        check("and the ENB one says what it needs",
              p[0][0].options[0].notes.join(' ').contains(QStringLiteral("Needs ENB")),
              p[0][0].options[0].notes.join(" | "));
    }
    {
        std::cout << "\n[planSelections: the game folder could not be read]\n";
        fomod::PlanContext ctx;
        ctx.gameId            = QStringLiteral("skyrimanniversaryedition");
        ctx.enb               = enb_detect::State::Unknown;
        ctx.installedModNames = { QStringLiteral("Lawless - A Bandit Overhaul") };
        const fomod::Plan p = fomod::planSelections({st}, ctx);
        check("nothing is claimed",
              !p[0][0].options[0].text.contains(QStringLiteral("✅"))
                  && !p[0][0].options[1].text.contains(QStringLiteral("✅")));
        check("and the installer's own default is left standing",
              p[0][0].options[0].notes.isEmpty() && p[0][0].options[1].notes.isEmpty());
    }
}

static void plan_testInstallerOwnPartIsNotAMod()
{
    std::cout << "\n[planSelections: \"Core\" is not Core Impact Framework]\n";
    FomodPlugin core;
    core.name = QStringLiteral("Core");
    core.type = QStringLiteral("Recommended");
    core.description = QStringLiteral("The core files of the mod.");
    FomodGroup g;
    g.name = QStringLiteral("Animations");
    g.type = QStringLiteral("SelectAny");
    g.plugins = { core };
    FomodStep st;
    st.name = QStringLiteral("Animation Setup");
    st.groups = { g };

    fomod::PlanContext ctx;
    ctx.installedModNames = { QStringLiteral("Core Impact Framework (CIF)") };
    const fomod::Plan p = fomod::planSelections({st}, ctx);
    check("the installer's own core files are not somebody else's mod",
          !p[0][0].options[0].text.contains(QStringLiteral("present in the modlist")),
          p[0][0].options[0].text);
}

// Why I Came to Skyrim - Spanish Translation, read out of its own
// ModuleConfig.xml: two exclusive groups of the same shape with opposite
// answers on this user's list. Neither names a mod the alias table knows.
static void plan_testGroupsIdentifiedByTheModlistAndByCombination()
{
    using St = fomod::FrameworkChoice::State;
    // The user's rows that matter, with their real spellings.
    const QStringList installed = {
        QStringLiteral("Alternate Start - Live Another Life"),
        QStringLiteral("Alternate Start - Live Another Life - Castellano con voces - Spanish"),
        QStringLiteral("Open Animation Replacer"),
        QStringLiteral("Immersive Equipment Displays"),
    };

    std::cout << "\n[isOptOutLabel: the word for none in the installer's language]\n";
    for (const char *w : { "Ninguno", "ninguna", "Nada", "No instalar", "Aucun",
                           "Keine", "Nessuno", "Nenhum" })
        check(w, fomod::isOptOutLabel(QString::fromUtf8(w)));
    check("but not a label that merely starts with one",
          !fomod::isOptOutLabel(QStringLiteral("Ninguno de los anteriores (ver nota)")));

    std::cout << "\n[combinationOf: an option that is two of its siblings]\n";
    const QStringList complementos = {
        QStringLiteral("Ambos (Ascend + Leaps of Faith)"),
        QStringLiteral("Ascend - Hidden Peaks of Skyrim"),
        QStringLiteral("Leaps of Faith"),
        QStringLiteral("Ninguno"),
    };
    check("Ambos names its two siblings, one by its leading name",
          fomod::combinationOf(complementos[0], complementos, 0) == QList<int>{1, 2});
    check("an English both-word with a bare pair",
          fomod::combinationOf(QStringLiteral("Both"),
                               { QStringLiteral("Both"), QStringLiteral("A"), QStringLiteral("B") }, 0)
              .isEmpty()
          && fomod::combinationOf(QStringLiteral("Both (Alpha and Beta)"),
                                  { QStringLiteral("Both (Alpha and Beta)"),
                                    QStringLiteral("Alpha"), QStringLiteral("Beta") }, 0)
                 == QList<int>{1, 2});
    check("a bare 'A + B' counts too",
          fomod::combinationOf(QStringLiteral("Alpha + Beta"),
                               { QStringLiteral("Alpha"), QStringLiteral("Beta"),
                                 QStringLiteral("Alpha + Beta") }, 2)
              == QList<int>{0, 1});
    check("a name that only splits names nothing",
          fomod::combinationOf(QStringLiteral("Spears and Shield on Back"),
                               { QStringLiteral("Spears on Back"),
                                 QStringLiteral("Spears and Shield on Back") }, 1)
              .isEmpty());
    check("and 'Both Hands' is not a combination",
          fomod::combinationOf(QStringLiteral("Both Hands"),
                               { QStringLiteral("Both Hands"), QStringLiteral("Left"),
                                 QStringLiteral("Right") }, 0)
              .isEmpty());

    std::cout << "\n[chooseFrameworkOption: Complementos - nothing installed]\n";
    {
        const auto c = fomod::chooseFrameworkOption(complementos, installed);
        check("the group is ours, by the combination",
              !c.states.isEmpty(), QString::number(c.states.size()));
        check("Ninguno is the pick", c.index == 3, QString::number(c.index));
        check("the two mods are missing",
              c.states.value(1) == St::Missing && c.states.value(2) == St::Missing);
        check("and so is the combination of them", c.states.value(0) == St::Missing);
        check("nothing is claimed installed", !c.anyInstalled);
    }
    {   // One of the two installed: that one, not the combination.
        const auto c = fomod::chooseFrameworkOption(
            complementos, installed + QStringList{ QStringLiteral("Leaps of Faith") });
        check("the installed part is the pick", c.index == 2, QString::number(c.index));
        check("the combination is still missing", c.states.value(0) == St::Missing);
        check("and no tie was broken", !c.brokeTie);
    }
    {   // Both installed: the combination covers both, so it is the pick.
        const auto c = fomod::chooseFrameworkOption(
            complementos, installed + QStringList{ QStringLiteral("Leaps of Faith"),
                                                   QStringLiteral("Ascend - Hidden Peaks of Skyrim") });
        check("with every part installed the combination is the pick",
              c.index == 0 && c.states.value(0) == St::Installed, QString::number(c.index));
        check("without calling it a tiebreak", !c.brokeTie);
    }

    std::cout << "\n[chooseFrameworkOption: alt-start - one is installed]\n";
    const QStringList altStart = {
        QStringLiteral("Alternate Start"),
        QStringLiteral("Realm of Lorkhan"),
        QStringLiteral("Alternate Perspective"),
        QStringLiteral("Ninguno"),
    };
    {
        const auto c = fomod::chooseFrameworkOption(altStart, installed);
        check("the modlist identifies the group", !c.states.isEmpty());
        check("Alternate Start is the pick", c.index == 0, QString::number(c.index));
        check("under the modlist's own spelling",
              c.fullNames.value(0) == QStringLiteral("Alternate Start - Live Another Life"),
              c.fullNames.value(0));
        // Not proven to be mods, so not called missing: a guess either way.
        check("the siblings nothing identified are left unknown",
              c.states.value(1) == St::Unknown && c.states.value(2) == St::Unknown);
        check("and Ninguno is the opt-out, not the pick",
              c.states.value(3) == St::OptOut && c.index != 3);
    }

    std::cout << "\n[what must stay quiet]\n";
    {
        const auto c = fomod::chooseFrameworkOption(
            { QStringLiteral("2K Textures"), QStringLiteral("4K Textures"),
              QStringLiteral("None") },
            installed);
        check("a texture-size group with an opt-out is not ours",
              c.states.isEmpty() && c.index == -1);
    }
    {   // The installer's own vocabulary never matches a mod.
        const auto c = fomod::chooseFrameworkOption(
            { QStringLiteral("Core"), QStringLiteral("Optional"), QStringLiteral("None") },
            { QStringLiteral("Core Impact Framework (CIF)") });
        check("Core is not Core Impact Framework here either",
              c.states.isEmpty() && c.index == -1);
    }

    std::cout << "\n[planSelections: the two Spanish groups end to end]\n";
    auto mk = [](const QString &name, const char *type) {
        FomodPlugin p; p.name = name; p.type = QString::fromLatin1(type); return p;
    };
    FomodGroup g1;
    g1.name = QStringLiteral("Mods de inicio alternativo");
    g1.type = QStringLiteral("SelectExactlyOne");
    g1.plugins = { mk(altStart[0], "Recommended"), mk(altStart[1], "Recommended"),
                   mk(altStart[2], "Recommended"), mk(altStart[3], "Optional") };
    FomodGroup g2;
    g2.name = QStringLiteral("Complementos");
    g2.type = QStringLiteral("SelectExactlyOne");
    g2.plugins = { mk(complementos[0], "Recommended"), mk(complementos[1], "Recommended"),
                   mk(complementos[2], "Recommended"), mk(complementos[3], "Optional") };
    FomodStep s1; s1.name = QStringLiteral("Instalación");         s1.groups = { g1 };
    FomodStep s2; s2.name = QStringLiteral("Historias adicionales"); s2.groups = { g2 };

    fomod::PlanContext ctx;
    ctx.installedModNames = installed;
    const fomod::Plan p = fomod::planSelections({ s1, s2 }, ctx);
    check("step 1 picks Alternate Start",
          p[0][0].options[0].checked && !p[0][0].options[3].checked);
    check("and marks it installed",
          p[0][0].options[0].text.contains(QStringLiteral("✅")), p[0][0].options[0].text);
    check("step 2 picks Ninguno",
          p[1][0].options[3].checked && !p[1][0].options[0].checked);
    check("and marks the three mod options missing",
          p[1][0].options[0].text.contains(QStringLiteral("not installed"))
              && p[1][0].options[1].text.contains(QStringLiteral("not installed"))
              && p[1][0].options[2].text.contains(QStringLiteral("not installed")),
          p[1][0].options[0].text);
}

// NRV_FOMOD_CORPUS: the wizard keeps what it opens, once, and only when asked.
static void wizardui_testCorpusCapture()
{
    std::cout << "\n[keepForCorpus: kept once, and only when asked]\n";
    QTemporaryDir tmp;
    const QString xml = tmp.filePath("archive/fomod/ModuleConfig.xml");
    writeFile(xml, "<config><moduleName>Grand Solitude</moduleName></config>");
    const QString corpus = tmp.filePath("corpus");

    qunsetenv("NRV_FOMOD_CORPUS");
    FomodWizardTestHook::keep(xml, "Grand Solitude");
    check("nothing written without the variable", !QFileInfo::exists(corpus));

    qputenv("NRV_FOMOD_CORPUS", corpus.toUtf8());
    FomodWizardTestHook::keep(xml, "Grand Solitude");
    FomodWizardTestHook::keep(xml, "Grand Solitude");   // opened again
    const QStringList kept = QDir(corpus).entryList({"*.xml"}, QDir::Files);
    check("kept once, under the mod's name",
          kept.size() == 1 && kept.first().startsWith("Grand-Solitude__"), kept.join(", "));
    check("byte for byte",
          !kept.isEmpty() && readFile(QDir(corpus).filePath(kept.first())) == readFile(xml));
    qunsetenv("NRV_FOMOD_CORPUS");
}

static void run_fomod_wizard_ui()
{
    std::cout << "=== fomod_wizard_ui (buildUi) tests ===\n";
    wizardui_testPlanFollowsTheButtons();
    plan_testRadioRulesWithoutWidgets();
    plan_testRequirementWithoutWidgets();
    plan_testFallout4BuildWithoutWidgets();
    dlc_testNamedIn();
    plan_testDlcOptionsWithoutWidgets();
    plan_testProseRequirementNamingAnAddOn();
    plan_testAnInstructionsRowIsNotAMissingMod();
    plan_testLanguageNames();
    plan_testInstallersOwnNameIsNotAMissingMod();
    plan_testGroupWhereEveryOptionNeedsAMissingMod();
    cond_testStepVisibility();
    plan_testStepGivenOverToAnotherMod();
    plan_testVanillaVariantBeatsOurOwnNone();
    plan_testExclusiveGroupTakesTheInstalledVersion();
    plan_testProseRequirementDoesNotUntickARecommendedOption();
    plan_testOwnMainFileWithEditionBadge();
    plan_testPatchPageNamesItsOwnMods();
    hint_testStepSubjectMod();
    plan_testRuntimeVersionsStatedInNames();
    plan_testLanguageGroupPrefersEnglish();
    plan_testLanguageGroupPrefersTheModlistLanguage();
    plan_testRequiredNamesTheOptionItself();
    plan_testAcronymInBracketsIsTheName();
    plan_testGenericInstallerWords();
    plan_testNoticeOptionNames();
    plan_testRebuildGroupLeavesAWorkingModAlone();
    plan_testLegionaryPlacementGroup();
    plan_testInstallerOwnPartIsNotAMod();
    plan_testAcronymOptionFindsTheSpelledOutMod();
    plan_testHaveAndDontHavePair();
    plan_testEnbPair();
    plan_testGroupsIdentifiedByTheModlistAndByCombination();
    wizardui_testCorpusCapture();

    // The real F4SE group from Necessity - Nexus Essentials Merged, on the
    // install that reported it: Fallout4.exe 1.11.240 with f4se_1_11_240.dll
    // beside it. The installer defaults to "None"; the manager knows better.
    {
        FomodGroup g;
        g.name = QStringLiteral("F4SE");
        g.type = QStringLiteral("SelectExactlyOne");
        g.plugins = { wizardui_mkPlugin("OG", "Optional"),
                      wizardui_mkPlugin("AE", "Optional"),
                      wizardui_mkPlugin("None - install none of these",
                                        "Recommended") };
        FomodStep st;
        st.name = QStringLiteral("Necessity - Nexus Essentials Merges");
        st.groups.append(g);

        game_runtime::Probe rt;
        rt.game.major = 1; rt.game.minor = 11; rt.game.build = 240;
        rt.game.valid = true;
        rt.extenderPresent = true;

        auto *w = FomodWizardTestHook::build(
            { st }, {}, {}, {}, QStringLiteral("/tmp/nrv_f4se_test"),
            QStringLiteral("fallout4"), rt);
        check("the AE build is selected",
              FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        check("and the installer's None default is dropped",
              !FomodWizardTestHook::btn(w, 0, 0, 2)->isChecked());
        bool saysVersion = false;
        for (const QString &n : wizardui_notesOf(w, 0, 0))
            if (n.contains(QStringLiteral("1.11.240"))) saysVersion = true;
        check("with the version it matched shown on the row", saysVersion,
              wizardui_notesOf(w, 0, 0).join(QStringLiteral(" | ")));
        delete w;
    }

    // Same group, no script extender in the game folder: an F4SE plugin would
    // never load, so "which build" is the wrong question.
    {
        FomodGroup g;
        g.name = QStringLiteral("F4SE");
        g.type = QStringLiteral("SelectExactlyOne");
        g.plugins = { wizardui_mkPlugin("OG", "Optional"),
                      wizardui_mkPlugin("AE", "Recommended"),
                      wizardui_mkPlugin("None - install none of these",
                                        "Optional") };
        FomodStep st;
        st.name = QStringLiteral("Main");
        st.groups.append(g);

        game_runtime::Probe rt;
        rt.game.major = 1; rt.game.minor = 11; rt.game.build = 240;
        rt.game.valid = true;
        rt.extenderPresent = false;

        auto *w = FomodWizardTestHook::build(
            { st }, {}, {}, {}, QStringLiteral("/tmp/nrv_f4se_none"),
            QStringLiteral("fallout4"), rt);
        check("with no extender installed, None is chosen",
              FomodWizardTestHook::btn(w, 0, 0, 2)->isChecked());
        bool explained = false;
        for (const QString &n : wizardui_notesOf(w, 0, 0))
            if (n.contains(QStringLiteral("No script extender"))) explained = true;
        check("and the runtime options say why", explained);
        delete w;
    }



    // Pass H end to end: the real Vehicle Overhaul Continued pair, with the
    // FOMOD's own default on the No-BOS half and Base Object Swapper in the
    // list. Its description cites BOS's page, which used to earn it a green
    // "installed ✓" from Pass E - on exactly the wrong variant.
    {
        FomodGroup g;
        g.name = QStringLiteral("Plugins");
        g.type = QStringLiteral("SelectExactlyOne");
        FomodPlugin bosVariant  = wizardui_mkPlugin("Vehicle Overhaul Continued", "Optional");
        FomodPlugin noBos = wizardui_mkPlugin(
            "Vehicle Overhaul Continued (No BOS) [v1.2.2]", "Recommended");
        noBos.description = QStringLiteral(
            "Version without Base Object Swapper "
            "(https://www.nexusmods.com/fallout4/mods/61180).");
        g.plugins = { bosVariant, noBos };
        FomodStep st;
        st.name = QStringLiteral("Main Files");
        st.groups.append(g);

        auto *w = FomodWizardTestHook::build(
            { st }, {}, { QStringLiteral("Base Object Swapper") },
            { QStringLiteral("https://www.nexusmods.com/fallout4/mods/61180") });
        auto *pos = FomodWizardTestHook::btn(w, 0, 0, 0);
        auto *neg = FomodWizardTestHook::btn(w, 0, 0, 1);
        check("with BOS installed the framework variant is selected",
              pos->isChecked() && !neg->isChecked());
        check("and says why", pos->text().contains(QStringLiteral("which is installed")),
              pos->text());
        check("the No-BOS row carries no installed-checkmark badge",
              !neg->text().contains(QStringLiteral("✓"))
              && !neg->text().contains(QStringLiteral("✅")), neg->text());
        check("its tooltip explains instead",
              neg->toolTip().contains(QStringLiteral("WITHOUT")), neg->toolTip());
        // Visible notes on both rows too, the positive one saying what the
        // framework actually does.
        const QStringList vnotes = wizardui_notesOf(w, 0, 0);
        bool posNote = false, negNote = false;
        for (const QString &n : vnotes) {
            if (n.contains(QStringLiteral("swaps placed objects"))) posNote = true;
            if (n.contains(QStringLiteral("For lists without Base Object Swapper")))
                negNote = true;
        }
        check("the framework variant's note says what BOS does", posNote,
              vnotes.join(QStringLiteral(" | ")));
        check("the No-BOS row's note says who it is for", negNote);
        delete w;
    }
    // The mirror: no BOS in the list, the No-BOS half wins and the FOMOD's
    // wrong-for-this-list default would have been corrected the other way.
    {
        FomodGroup g;
        g.name = QStringLiteral("Plugins");
        g.type = QStringLiteral("SelectExactlyOne");
        g.plugins = { wizardui_mkPlugin("Vehicle Overhaul Continued", "Recommended"),
                      wizardui_mkPlugin("Vehicle Overhaul Continued (No BOS) [v1.2.2]",
                                        "Optional") };
        FomodStep st;
        st.name = QStringLiteral("Main Files");
        st.groups.append(g);
        auto *w = FomodWizardTestHook::build(
            { st }, {}, { QStringLiteral("Commonwealth Iguanas") });
        check("without BOS the No-BOS variant is selected",
              FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        check("and the framework variant is warned",
              FomodWizardTestHook::btn(w, 0, 0, 0)->text()
                  .contains(QStringLiteral("needs Base Object Swapper")));
        delete w;
    }
    // The Pass E guard on its own ground: a checkbox "No BOS" patch citing
    // BOS's page, with BOS missing, used to be unticked as "for a mod you
    // don't have". It exists for precisely that list - left alone now.
    {
        FomodGroup g;
        g.name = QStringLiteral("Patches");
        g.type = QStringLiteral("SelectAny");
        FomodPlugin p = wizardui_mkPlugin("Foo - No BOS Patch", "Recommended");
        p.description = QStringLiteral(
            "For people not using Base Object Swapper "
            "(https://www.nexusmods.com/fallout4/mods/61180).");
        g.plugins = { p };
        FomodStep st;
        st.name = QStringLiteral("Patches");
        st.groups.append(g);
        auto *w = FomodWizardTestHook::build({ st }, {}, { QStringLiteral("Whatever") });
        auto *btn = FomodWizardTestHook::btn(w, 0, 0, 0);
        check("a negated-name option is not unticked by the citation pass",
              btn->isChecked());
        check("and carries no warning badge",
              !btn->text().contains(QStringLiteral("⚠")), btn->text());
        delete w;
    }



    // The previs step, as Vehicle Overhaul Continued really ships it: an
    // exclusive "Previs Plugins" group whose PRP option is the default.
    {
        FomodGroup g;
        g.name = QStringLiteral("Previs Plugins");
        g.type = QStringLiteral("SelectExactlyOne");
        g.plugins = { wizardui_mkPlugin("Bethesda Previs", "Optional"),
                      wizardui_mkPlugin("PRP v81 Previs", "Recommended") };
        FomodStep st;
        st.name = QStringLiteral("Previs");
        st.groups.append(g);

        auto *w = FomodWizardTestHook::build(
            { st }, {}, { QStringLiteral("Commonwealth Iguanas") });
        auto *beth = FomodWizardTestHook::btn(w, 0, 0, 0);
        auto *prp  = FomodWizardTestHook::btn(w, 0, 0, 1);
        check("without PRP the game's own previs is selected",
              beth->isChecked() && !prp->isChecked());
        check("and PRP is marked missing",
              prp->text().contains(QStringLiteral("not installed")), prp->text());
        check("with the base game's option explained rather than just ticked",
              beth->toolTip().contains(QStringLiteral("game's own files")),
              beth->toolTip());
        // And VISIBLY, not only in tooltips: a note under each judged row,
        // with PRP spelled out - the acronym is not obvious to everyone.
        const QStringList notes = wizardui_notesOf(w, 0, 0);
        bool prpNote = false, bethNote = false;
        for (const QString &n : notes) {
            if (n.contains(QStringLiteral("Previs Repair Pack"))
                && n.contains(QStringLiteral("Not in your mod list")))
                prpNote = true;
            if (n.contains(QStringLiteral("game's own built-in data")))
                bethNote = true;
        }
        check("the PRP row explains what PRP is and that it is missing",
              prpNote, notes.join(QStringLiteral(" | ")));
        check("the Bethesda row says it needs no extra mod", bethNote);
        delete w;
    }

    // And the other way: with PRP installed the FOMOD's default is right and
    // survives, so nothing here fights the installer for no reason.
    {
        FomodGroup g;
        g.name = QStringLiteral("Previs Plugins");
        g.type = QStringLiteral("SelectExactlyOne");
        g.plugins = { wizardui_mkPlugin("Bethesda Previs", "Optional"),
                      wizardui_mkPlugin("PRP v81 Previs", "Recommended") };
        FomodStep st;
        st.name = QStringLiteral("Previs");
        st.groups.append(g);
        auto *w = FomodWizardTestHook::build(
            { st }, {}, { QStringLiteral("Previs Repair Pack") });
        check("PRP installed keeps PRP selected",
              FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        delete w;
    }



    // Pass C, the untick half: a pre-ticked "Mod Patches" group on a list that
    // holds one of the mods. This is Vehicle Overhaul Continued's real shape -
    // eighteen "<Mod> Patch" options, all Recommended, i.e. ticked.
    {
        FomodGroup g;
        g.name = QStringLiteral("Mod Patches");
        g.type = QStringLiteral("SelectAny");
        g.plugins = { wizardui_mkPlugin("A Forest Patch", "Recommended"),
                      wizardui_mkPlugin("Mutant Menagerie Patch", "Recommended"),
                      wizardui_mkPlugin("Commonwealth Iguanas Patch", "Recommended"),
                      wizardui_mkPlugin("Optional Patch", "Recommended") };
        FomodStep st;
        st.name = QStringLiteral("Patches");
        st.groups.append(g);

        auto *w = FomodWizardTestHook::build(
            { st }, {}, { QStringLiteral("Commonwealth Iguanas"),
                          QStringLiteral("Base Object Swapper") });
        auto *forest  = FomodWizardTestHook::btn(w, 0, 0, 0);
        auto *menag   = FomodWizardTestHook::btn(w, 0, 0, 1);
        auto *iguanas = FomodWizardTestHook::btn(w, 0, 0, 2);
        auto *optional = FomodWizardTestHook::btn(w, 0, 0, 3);

        check("a patch for a mod you do not have is unticked",
              !forest->isChecked() && !menag->isChecked());
        check("and says which mod is missing",
              forest->text().contains(QStringLiteral("A Forest is not installed")),
              forest->text());
        check("a patch for a mod you DO have stays ticked",
              iguanas->isChecked());
        check("and says so",
              iguanas->text().contains(QStringLiteral("present in the modlist")),
              iguanas->text());
        // The generic one is none of this pass's business, so the FOMOD's own
        // default survives untouched.
        check("an option that names no mod is left exactly as the FOMOD set it",
              optional->isChecked()
              && !optional->text().contains(QStringLiteral("not installed")),
              optional->text());
        delete w;
    }

    // A group the author never called a patch group is left alone entirely,
    // even when an option happens to end in "Patch".
    {
        FomodGroup g;
        g.name = QStringLiteral("Appearance Options");
        g.type = QStringLiteral("SelectAny");
        g.plugins = { wizardui_mkPlugin("Dark Mode Patch", "Recommended") };
        FomodStep st;
        st.name = QStringLiteral("Options");
        st.groups.append(g);
        auto *w = FomodWizardTestHook::build({ st }, {}, { QStringLiteral("Something Else") });
        check("no patch group, no verdict",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        delete w;
    }

    // SelectAtLeastOne has to keep one ticked, so this pass must not empty it.
    {
        FomodGroup g;
        g.name = QStringLiteral("Mod Patches");
        g.type = QStringLiteral("SelectAtLeastOne");
        g.plugins = { wizardui_mkPlugin("A Forest Patch", "Recommended"),
                      wizardui_mkPlugin("Frozen Valley Patch", "Recommended") };
        FomodStep st;
        st.name = QStringLiteral("Patches");
        st.groups.append(g);
        auto *w = FomodWizardTestHook::build({ st }, {}, { QStringLiteral("Nothing Relevant") });
        check("a group that must keep one is warned about but not emptied",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked()
              && FomodWizardTestHook::btn(w, 0, 0, 0)->text()
                     .contains(QStringLiteral("not installed")));
        delete w;
    }



    wizardui_testFindFomodRoot();
    wizardui_testModlistVerdict();
    wizardui_testMissingCitedMod();
    wizardui_testRequiredModTogglesTheOption();
    wizardui_testFrameworkGroup();

    // SelectAtMostOne, nothing required: starts on None
    {
        std::cout << "\n[SelectAtMostOne defaults to none]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_oneGroup(wizardui_mkGroup("SelectAtMostOne",
                             { wizardui_mkPlugin("Alpha"), wizardui_mkPlugin("Beta") })));
        check("no plugin auto-checked (A)",
              !FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        check("no plugin auto-checked (B)",
              !FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        QRadioButton *none = wizardui_findNoneRadio(w, 0, 0);
        check("a None radio exists", none != nullptr);
        check("None is selected by default", none && none->isChecked());
        check("nothing serialized while None is active",
              FomodWizardTestHook::collect(w).isEmpty(),
              FomodWizardTestHook::collect(w));
        delete w;
    }

    // SelectAtMostOne: None and plugin mutually exclusive
    {
        std::cout << "\n[SelectAtMostOne None <-> plugin are mutually exclusive]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_oneGroup(wizardui_mkGroup("SelectAtMostOne",
                             { wizardui_mkPlugin("Alpha"), wizardui_mkPlugin("Beta") })));
        QRadioButton *none = wizardui_findNoneRadio(w, 0, 0);
        check("precondition: None starts on", none && none->isChecked());
        FomodWizardTestHook::btn(w, 0, 0, 0)->setChecked(true); // pick Alpha
        check("picking a plugin clears None", none && !none->isChecked());
        check("the picked plugin becomes the serialized choice, by position and name",
              FomodWizardTestHook::collect(w) == QLatin1String("0:0:0:Step/Group/Alpha"),
              FomodWizardTestHook::collect(w));
        delete w;
    }

    // SelectAtMostOne with a Recommended plugin
    {
        std::cout << "\n[SelectAtMostOne honours a Recommended default]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_oneGroup(wizardui_mkGroup("SelectAtMostOne",
                             { wizardui_mkPlugin("Alpha"),
                               wizardui_mkPlugin("Beta", "Recommended") })));
        check("recommended plugin checked",
              FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        QRadioButton *none = wizardui_findNoneRadio(w, 0, 0);
        check("None radio still present", none != nullptr);
        check("None NOT selected when a plugin is recommended",
              none && !none->isChecked());
        delete w;
    }

    // SelectExactlyOne: first selectable forced on, no None radio
    {
        std::cout << "\n[SelectExactlyOne forces a pick and offers no None]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_oneGroup(wizardui_mkGroup("SelectExactlyOne",
                             { wizardui_mkPlugin("Alpha"), wizardui_mkPlugin("Beta") })));
        check("first option forced on",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        check("second option off",
              !FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        check("no None radio", wizardui_findNoneRadio(w, 0, 0) == nullptr);
        delete w;
    }

    // SelectExactlyOne, NotUsable first option
    {
        std::cout << "\n[SelectExactlyOne skips a NotUsable first option]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_oneGroup(wizardui_mkGroup("SelectExactlyOne",
                             { wizardui_mkPlugin("Alpha", "NotUsable"),
                               wizardui_mkPlugin("Beta") })));
        check("NotUsable option disabled",
              !FomodWizardTestHook::btn(w, 0, 0, 0)->isEnabled());
        check("NotUsable option not checked",
              !FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        check("forced selection lands on the next usable option",
              FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        delete w;
    }

    // SelectAll: every plugin checked, no None
    {
        std::cout << "\n[SelectAll checks everything]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_oneGroup(wizardui_mkGroup("SelectAll",
                             { wizardui_mkPlugin("Alpha"), wizardui_mkPlugin("Beta") })));
        check("all checked (A)", FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        check("all checked (B)", FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        check("no None radio", wizardui_findNoneRadio(w, 0, 0) == nullptr);
        delete w;
    }

    // SelectAny: lone plugin defaults on, multiple default off
    {
        std::cout << "\n[SelectAny default-on only for a lone plugin]\n";
        auto *w1 = FomodWizardTestHook::build(
            wizardui_oneGroup(wizardui_mkGroup("SelectAny", { wizardui_mkPlugin("Alpha") })));
        check("single SelectAny plugin defaults on",
              FomodWizardTestHook::btn(w1, 0, 0, 0)->isChecked());
        delete w1;

        auto *w2 = FomodWizardTestHook::build(
            wizardui_oneGroup(wizardui_mkGroup("SelectAny",
                             { wizardui_mkPlugin("Alpha"), wizardui_mkPlugin("Beta") })));
        check("multi SelectAny A defaults off",
              !FomodWizardTestHook::btn(w2, 0, 0, 0)->isChecked());
        check("multi SelectAny B defaults off",
              !FomodWizardTestHook::btn(w2, 0, 0, 1)->isChecked());
        delete w2;
    }

    // Required plugin: checked and disabled
    {
        std::cout << "\n[Required plugin is forced on and locked]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_oneGroup(wizardui_mkGroup("SelectAny", { wizardui_mkPlugin("Alpha", "Required") })));
        check("required plugin checked",
              FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        check("required plugin disabled",
              !FomodWizardTestHook::btn(w, 0, 0, 0)->isEnabled());
        delete w;
    }

    // smart default: OpenMW preferred over MGE XE
    {
        std::cout << "\n[smart default: OpenMW wins over MGE XE]\n";
        auto *w = FomodWizardTestHook::build(
            wizardui_oneGroup(wizardui_mkGroup("SelectExactlyOne",
                             { wizardui_mkPlugin("MGE XE version"),
                               wizardui_mkPlugin("OpenMW version") })));
        check("OpenMW option chosen",
              FomodWizardTestHook::btn(w, 0, 0, 1)->isChecked());
        check("MGE option not chosen",
              !FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked());
        check("still no None radio (SelectExactlyOne)",
              wizardui_findNoneRadio(w, 0, 0) == nullptr);
        delete w;
    }

    std::cout << "\n";
}


// ===== BainWizard: the picker applies the verdicts =====
//
// Fills the friend seam declared in bainwizard.h. Packages are stuffed in
// directly, so none of this touches a filesystem; master evidence is covered
// against real TES3 headers in the bain_hint suite above.
struct BainWizardTestHook {
    static BainWizard *build(const QList<bain::Package> &pkgs,
                             const QString &prior = {},
                             const QStringList &installed = {},
                             const QString &ownModName = {},
                             const QSet<QString> &availablePlugins = {})
    {
        auto *w = new BainWizard(QStringLiteral("/tmp/nrv_bain_ui_test"), prior);
        w->m_packages              = pkgs;
        w->m_installedModNames     = installed;
        w->m_ownModName            = ownModName;
        w->m_availablePluginsLower = availablePlugins;
        w->buildUi();
        return w;
    }
    static QCheckBox  *box(BainWizard *w, int i) { return w->m_boxes.value(i); }
    static int         boxCount(BainWizard *w)   { return w->m_boxes.size(); }
    static QStringList chosen(BainWizard *w)     { return w->chosenNames(); }
    // isHidden(), not isVisible(): the dialog is never show()n here, so every
    // child is invisible regardless and isVisible() would pass vacuously.
    static bool        pickerRevealed(BainWizard *w)
                          { return w->m_scroll && !w->m_scroll->isHidden(); }
    static QWidget    *chooser(BainWizard *w)    { return w->m_chooser; }
};

static QList<bain::Package> bw_pkgs(const QStringList &names)
{
    QList<bain::Package> out;
    for (const QString &n : names) out.append({n, QString()});
    return out;
}

// The archive that prompted all this.
static const QStringList kShipwrecks = {
    QStringLiteral("00 Core"),
    QStringLiteral("01 Patch - Uncharted Artifacts"),
    QStringLiteral("02 Patch - TR Patch"),
    QStringLiteral("03 Patch - Of Pillows and Peril"),
    QStringLiteral("04 Patch - Lush Synthesis"),
};
static const QStringList kShipwrecksModlist = {
    QStringLiteral("Uncharted Artifacts"),
    QStringLiteral("Tamriel Rebuilt 25.08.12"),
};

static void bainui_testOaabShipwrecks()
{
    std::cout << "\n[OAAB Shipwrecks, judged against the real modlist]\n";
    auto *w = BainWizardTestHook::build(bw_pkgs(kShipwrecks), {},
                                        kShipwrecksModlist);
    check("five packages", BainWizardTestHook::boxCount(w) == 5);

    check("Core is left alone",
          BainWizardTestHook::box(w, 0)->isChecked());
    check("and keeps its name unchanged",
          BainWizardTestHook::box(w, 0)->text() == kShipwrecks[0],
          BainWizardTestHook::box(w, 0)->text());

    check("the Uncharted Artifacts patch stays ticked",
          BainWizardTestHook::box(w, 1)->isChecked());
    check("and says which mod it found",
          BainWizardTestHook::box(w, 1)->text().contains(
              QStringLiteral("Uncharted Artifacts ✓")),
          BainWizardTestHook::box(w, 1)->text());

    check("the TR patch stays ticked",
          BainWizardTestHook::box(w, 2)->isChecked(),
          BainWizardTestHook::box(w, 2)->text());

    check("Of Pillows and Peril is unticked",
          !BainWizardTestHook::box(w, 3)->isChecked());
    check("and says why",
          BainWizardTestHook::box(w, 3)->text().contains(
              QStringLiteral("Of Pillows and Peril is not installed")),
          BainWizardTestHook::box(w, 3)->text());
    check("Lush Synthesis is unticked",
          !BainWizardTestHook::box(w, 4)->isChecked());

    // Unticked, never disabled: a mod kept outside the manager is absent from
    // the modlist and only the user knows that.
    check("an unticked package is still settable",
          BainWizardTestHook::box(w, 3)->isEnabled());
    check("with a tooltip saying how to put it back",
          BainWizardTestHook::box(w, 3)->toolTip().contains(
              QStringLiteral("Tick it back")),
          BainWizardTestHook::box(w, 3)->toolTip());

    const QStringList chosen = BainWizardTestHook::chosen(w);
    check("only the three wanted packages are staged",
          chosen.size() == 3 && !chosen.contains(kShipwrecks[3])
                             && !chosen.contains(kShipwrecks[4]),
          chosen.join(QStringLiteral(", ")));
    delete w;
}

static void bainui_testBadgeNamesTheTarget()
{
    std::cout << "\n[the badge names the mod the package is for]\n";
    // Found in the real corpus: "02 OAAB Shipwrecks Patch" is answered through
    // the OAAB alias by whichever OAAB mod the modlist happens to list first.
    // The tick is right; naming that row on the label is not.
    auto *w = BainWizardTestHook::build(
        bw_pkgs({QStringLiteral("02 OAAB Shipwrecks Patch")}), {},
        {QStringLiteral("OAAB Juniper's Twin Lamps (quests)")});
    const QString label = BainWizardTestHook::box(w, 0)->text();
    check("the label names the package's own target",
          label.contains(QStringLiteral("OAAB Shipwrecks ✓")), label);
    check("and not the row that happened to answer",
          !label.contains(QStringLiteral("Juniper")), label);
    check("which is explained in the tooltip instead",
          BainWizardTestHook::box(w, 0)->toolTip().contains(
              QStringLiteral("Juniper")),
          BainWizardTestHook::box(w, 0)->toolTip());
    delete w;
}

static void bainui_testChooser()
{
    std::cout << "\n[the one-click chooser gives way to a recommendation]\n";
    {
        // A recommendation you cannot see is not one, and "Install everything"
        // force-ticks every box - so the list has to be on screen.
        auto *w = BainWizardTestHook::build(bw_pkgs(kShipwrecks), {},
                                            kShipwrecksModlist);
        check("the picker is open", BainWizardTestHook::pickerRevealed(w));
        check("and the compact chooser was never built",
              BainWizardTestHook::chooser(w) == nullptr);
        delete w;
    }
    {
        // A tick is a recommendation too. "This is for a mod you have" is the
        // answer to the question the picker exists to ask, and behind "Choose
        // packages..." the one archive you wondered about is the one that
        // stays silent.
        auto *w = BainWizardTestHook::build(
            bw_pkgs({QStringLiteral("00 Core"),
                     QStringLiteral("01 Icons for OpenMW SSQN")}), {},
            {QStringLiteral("OpenMW Skyrim Style Quest Notifications (SSQN)")});
        check("a positive verdict opens the list too",
              BainWizardTestHook::pickerRevealed(w));
        check("with no compact chooser in the way",
              BainWizardTestHook::chooser(w) == nullptr);
        check("and it says which mod it found",
              BainWizardTestHook::box(w, 1)->text().contains(
                  QStringLiteral("OpenMW SSQN ✓")),
              BainWizardTestHook::box(w, 1)->text());
        check("nothing is unticked by a positive",
              BainWizardTestHook::chosen(w).size() == 2);
        delete w;
    }
    {
        // Nothing to say: the one-click path is exactly as it was.
        auto *w = BainWizardTestHook::build(
            bw_pkgs({QStringLiteral("00 Core"),
                     QStringLiteral("01 Stratified Rocks")}), {},
            kShipwrecksModlist);
        check("no recommendation leaves the chooser in place",
              BainWizardTestHook::chooser(w) != nullptr);
        check("with the list still hidden",
              !BainWizardTestHook::pickerRevealed(w));
        check("and every package ticked",
              BainWizardTestHook::chosen(w).size() == 2);
        delete w;
    }
}

static void bainui_testPriorChoices()
{
    std::cout << "\n[a remembered selection versus what the modlist says]\n";
    {
        // The stored tick was made against a modlist that had the mod. That
        // modlist is gone, and the label beside it now says so.
        auto *w = BainWizardTestHook::build(
            bw_pkgs(kShipwrecks),
            QStringLiteral("00 Core;03 Patch - Of Pillows and Peril"),
            kShipwrecksModlist);
        check("a prior tick loses to the modlist",
              !BainWizardTestHook::box(w, 3)->isChecked(),
              BainWizardTestHook::box(w, 3)->text());
        delete w;
    }
    {
        // The reverse is NOT forced. This verdict is an inference off a folder
        // name, and a prior untick is a deliberate prune by the user.
        auto *w = BainWizardTestHook::build(
            bw_pkgs(kShipwrecks), QStringLiteral("00 Core"),
            kShipwrecksModlist);
        check("a prior untick survives an Installed verdict",
              !BainWizardTestHook::box(w, 1)->isChecked(),
              BainWizardTestHook::box(w, 1)->text());
        check("though the label still says the mod is there",
              BainWizardTestHook::box(w, 1)->text().contains(
                  QStringLiteral("Uncharted Artifacts ✓")));
        delete w;
    }
}

static void bainui_testSilenceLeavesUiAlone()
{
    std::cout << "\n[a package with no verdict is not touched at all]\n";
    const QStringList names = {QStringLiteral("00 Core"),
                               QStringLiteral("01 Stratified Rocks"),
                               QStringLiteral("02 - Atlas")};
    auto *w = BainWizardTestHook::build(bw_pkgs(names), {},
                                        kShipwrecksModlist);
    for (int i = 0; i < names.size(); ++i) {
        check("label is byte-identical to the folder name",
              BainWizardTestHook::box(w, i)->text() == names[i],
              BainWizardTestHook::box(w, i)->text());
        check("and it is ticked", BainWizardTestHook::box(w, i)->isChecked());
    }
    delete w;
}

static void run_bain_wizard_ui()
{
    std::cout << "=== bain wizard UI tests ===\n";
    bainui_testOaabShipwrecks();
    bainui_testBadgeNamesTheTarget();
    bainui_testChooser();
    bainui_testPriorChoices();
    bainui_testSilenceLeavesUiAlone();
    std::cout << "\n";
}

// --- The installer's own conditions --------------------------------------
//
// Necessity NG-AE (Fallout 4) states most of its choices as conditions: each
// Bunker Hill fix version "Recommended when" its mod's plugin is active, each
// patch when its plugin is, the DLC choice by the six DLC masters, the build
// by the game version. The wizard read only the last <type> in each, so all
// three Bunker Hill versions came out "Recommended" and the last one stood
// on a list with neither mod.

static FomodCondition cond_leaf(FomodCondition::Kind kind, const QString &subject,
                                const QString &value)
{
    FomodCondition c;
    c.kind    = kind;
    c.subject = subject;
    c.value   = value;
    return c;
}

static FomodCondition cond_file(const QString &file, const QString &state = "Active")
{ return cond_leaf(FomodCondition::Kind::File, file, state); }

static FomodCondition cond_flag(const QString &flag, const QString &value)
{ return cond_leaf(FomodCondition::Kind::Flag, flag, value); }

static FomodCondition cond_game(const QString &version)
{ return cond_leaf(FomodCondition::Kind::Game, {}, version); }

static FomodCondition cond_all(const QList<FomodCondition> &children)
{
    FomodCondition c;
    c.kind     = FomodCondition::Kind::All;
    c.children = children;
    return c;
}

static FomodCondition cond_any(const QList<FomodCondition> &children)
{
    FomodCondition c = cond_all(children);
    c.kind = FomodCondition::Kind::Any;
    return c;
}

// An option of type `type` that takes each pattern's type while it holds.
static FomodPlugin cond_plugin(const QString &name, const QString &type,
                               const QList<FomodTypePattern> &patterns = {},
                               const QList<FomodFlagValue> &flags = {})
{
    FomodPlugin p;
    p.name           = name;
    p.type           = type;
    p.typePatterns   = patterns;
    p.conditionFlags = flags;
    return p;
}

// A profile holding exactly `active`, and everything else missing.
static fomod::FileStateFn cond_have(const QStringList &active)
{
    QSet<QString> set;
    for (QString a : active) set.insert(a.replace(QLatin1Char('\\'), QLatin1Char('/')).toLower());
    return [set](const QString &path) -> std::optional<fomod::FileState> {
        QString k = path;
        k.replace(QLatin1Char('\\'), QLatin1Char('/'));
        return set.contains(k.toLower()) ? fomod::FileState::Active
                                         : fomod::FileState::Missing;
    };
}

static game_runtime::Probe cond_fallout4(int major, int minor, int build)
{
    game_runtime::Probe rt;
    rt.game.major = major; rt.game.minor = minor; rt.game.build = build;
    rt.game.valid = true;
    rt.extenderPresent = true;
    return rt;
}

static FomodGroup cond_group(const QString &name, const QString &type,
                             const QList<FomodPlugin> &plugins)
{
    FomodGroup g;
    g.name    = name;
    g.type    = type;
    g.plugins = plugins;
    return g;
}

// Necessity NG-AE as it reads, cut to what each shape needs: its first page
// (build, DLC, previs), the plugin variant, the Bunker Hill fix and three
// patches. Steps 0 to 3.
static QList<FomodStep> cond_necessity()
{
    const QString rec = QStringLiteral("Recommended"), opt = QStringLiteral("Optional");
    const FomodCondition dlcs = cond_all({cond_file("DLCRobot.esm"), cond_file("DLCCoast.esm")});
    const FomodCondition prp  = cond_all({cond_file("prp.esp")});

    FomodStep game;
    game.name = "Game and DLC";
    game.groups = {
        cond_group("Game Version", "SelectExactlyOne", {
            cond_plugin("Next-Gen (1.10.984)", opt,
                        {{cond_all({cond_game("1.11.0.0")}), opt},
                         {cond_all({cond_game("1.10.980.0")}), rec}},
                        {{"build", "ae"}, {"game", "ng"}}),
            cond_plugin("Anniversary (1.11.x)", opt,
                        {{cond_all({cond_game("1.11.0.0")}), rec}},
                        {{"build", "ae"}, {"game", "ae"}})}),
        cond_group("DLC", "SelectExactlyOne", {
            cond_plugin("All DLC", opt, {{dlcs, rec}}, {{"dlc", "yes"}}),
            cond_plugin("No DLC", rec, {{dlcs, opt}}, {{"dlc", "no"}})}),
        cond_group("Previs and Precombines", "SelectExactlyOne", {
            cond_plugin("Standard", rec, {{prp, opt}}, {{"prp", "no"}}),
            cond_plugin("PRP", opt, {{prp, rec}}, {{"prp", "yes"}})}),
    };

    FomodStep plugin;
    plugin.name = "Plugin Version";
    plugin.groups = {cond_group("Plugin Version", "SelectExactlyOne", {
        cond_plugin("Standard", rec, {}, {{"runtime", "std"}}),
        cond_plugin("RobCo Patcher", opt,
                    {{cond_all({cond_file("F4SE\\Plugins\\RobCo_Patcher.dll")}), rec}},
                    {{"runtime", "robco"}}),
        cond_plugin("SPID", opt, {}, {{"runtime", "spid"}})})};

    FomodStep addons;
    addons.name = "Add-ons";
    addons.groups = {cond_group("Bunker Hill CTD Fix - Alternate Versions", "SelectAtMostOne", {
        cond_plugin("3DNPC", opt, {{cond_all({cond_file("3DNPC_FO4.esp")}), rec}}),
        cond_plugin("Scrap Everything", opt,
                    {{cond_all({cond_file("ScrapEverything.esp")}), rec}}),
        cond_plugin("3DNPC + Scrap Everything", opt,
                    {{cond_all({cond_file("3DNPC_FO4.esp"),
                                cond_file("ScrapEverything.esp")}), rec}})})};

    FomodStep patches;
    patches.name = "Patches";
    patches.groups = {cond_group("Patches", "SelectAny", {
        cond_plugin("FROST - Lootable and Locked Cars", opt,
                    {{cond_any({cond_all({cond_flag("build", "ae"), cond_flag("dlc", "no")})}),
                      "NotUsable"},
                     {cond_all({cond_file("FROST - LootableCars.esp")}), rec}}),
        cond_plugin("Unofficial Fallout 4 Patch", opt,
                    {{cond_all({cond_file("Unofficial Fallout 4 Patch.esp")}), rec}}),
        cond_plugin("Midnight Cult Fix - EXT", opt)})};

    return {game, plugin, addons, patches};
}

static void conditions_testReader()
{
    std::cout << "\n[fomod_conditions: reading <dependencies> and <typeDescriptor>]\n";
    using K = FomodCondition::Kind;
    const auto read = [](const QString &xml) {
        QXmlStreamReader r(xml);
        r.readNextStartElement();
        return fomod::readDependencies(r);
    };

    // Necessity's main files: the leaf after the inner block is the one a
    // flat read lost.
    const FomodCondition main = read(
        "<dependencies operator=\"And\">"
        "  <dependencies operator=\"And\">"
        "    <flagDependency flag=\"build\" value=\"ae\"/>"
        "    <flagDependency flag=\"dlc\" value=\"yes\"/>"
        "  </dependencies>"
        "  <flagDependency flag=\"prp\" value=\"no\"/>"
        "</dependencies>");
    check("a nested block reads as a child",
          main.kind == K::All && main.children.size() == 2
              && main.children[0].kind == K::All && main.children[0].children.size() == 2);
    check("and the leaf after it survives",
          main.children[1].kind == K::Flag && main.children[1].subject == "prp"
              && main.children[1].value == "no");

    const FomodCondition any = read(
        "<dependencies operator=\"Or\">"
        "<fileDependency file=\"3DNPC_FO4.esp\" state=\"Missing\"/>"
        "<fileDependency file=\"x.esp\"/>"
        "<gameDependency version=\"1.11.0.0\"/>"
        "<fommDependency version=\"0.13.21\"/>"
        "<foseDependency version=\"1.2\"/>"
        "</dependencies>");
    check("Or reads as Any, with every leaf",
          any.kind == K::Any && any.children.size() == 5, QString::number(any.children.size()));
    check("a file and the state it asks for",
          any.children[0].kind == K::File && any.children[0].subject == "3DNPC_FO4.esp"
              && any.children[0].value == "Missing");
    check("a file without a state asks for Active", any.children[1].value == "Active");
    check("the game version",
          any.children[2].kind == K::Game && any.children[2].value == "1.11.0.0");
    check("the manager version", any.children[3].kind == K::Manager);
    check("a leaf it does not know stays Other", any.children[4].kind == K::Other);

    // A type depending on the game version, as Necessity's Next-Gen option
    // has it; the patterns keep their order, which decides.
    QXmlStreamReader r(QStringLiteral(
        "<plugin><TypeDescriptor><dependencyType>"
        "<defaultType name=\"Optional\"/>"
        "<patterns>"
        "<pattern><dependencies operator=\"And\"><gameDependency version=\"1.11.0.0\"/>"
        "</dependencies><type name=\"Optional\"/></pattern>"
        "<pattern><dependencies operator=\"And\"><gameDependency version=\"1.10.980.0\"/>"
        "</dependencies><type name=\"Recommended\"/></pattern>"
        "</patterns></dependencyType></TypeDescriptor><after/></plugin>"));
    r.readNextStartElement();   // <plugin>
    r.readNextStartElement();   // <TypeDescriptor>
    FomodPlugin p;
    fomod::readTypeDescriptor(r, p);
    check("the default type is the type", p.type == "Optional", p.type);
    check("both patterns, in order",
          p.typePatterns.size() == 2 && p.typePatterns[0].type == "Optional"
              && p.typePatterns[1].type == "Recommended");
    check("each with its condition",
          p.typePatterns.size() == 2
              && p.typePatterns[1].when.children.value(0).value == "1.10.980.0");
    check("and the reader stops at its own end",
          r.readNextStartElement() && r.name() == QLatin1String("after"));

    QXmlStreamReader plain(QStringLiteral(
        "<typeDescriptor><type name=\"Recommended\"/></typeDescriptor>"));
    plain.readNextStartElement();
    FomodPlugin q;
    fomod::readTypeDescriptor(plain, q);
    check("a plain type has no patterns", q.type == "Recommended" && q.typePatterns.isEmpty());
}

static void conditions_testEvaluate()
{
    std::cout << "\n[fomod_conditions: three answers]\n";
    using fomod::Truth;
    fomod::Facts f;
    f.file = [](const QString &path) -> std::optional<fomod::FileState> {
        if (path == "here.esp")  return fomod::FileState::Active;
        if (path == "off.esp")   return fomod::FileState::Inactive;
        if (path == "gone.esp")  return fomod::FileState::Missing;
        return std::nullopt;   // cannot be known
    };
    f.game  = cond_fallout4(1, 11, 240).game;
    f.flags = {{"dlc", "yes"}};

    const auto ev = [&](const FomodCondition &c) { return fomod::evaluate(c, f); };
    check("an active file is active", ev(cond_file("here.esp")) == Truth::True);
    check("an inactive one is not active", ev(cond_file("off.esp")) == Truth::False);
    check("but is Inactive", ev(cond_file("off.esp", "Inactive")) == Truth::True);
    check("a missing one is Missing", ev(cond_file("gone.esp", "Missing")) == Truth::True);
    check("a file nobody can see is Unknown", ev(cond_file("who.esp")) == Truth::Unknown);
    check("so is every file without facts",
          fomod::evaluate(cond_file("here.esp"), fomod::Facts{}) == Truth::Unknown);

    check("a flag as set", ev(cond_flag("dlc", "yes")) == Truth::True);
    check("a flag set otherwise", ev(cond_flag("dlc", "no")) == Truth::False);
    check("a flag nobody raised reads as empty", ev(cond_flag("prp", "")) == Truth::True);

    check("1.11.240 is at least 1.11.0.0", ev(cond_game("1.11.0.0")) == Truth::True);
    check("and at least 1.10.980.0", ev(cond_game("1.10.980.0")) == Truth::True);
    check("but not 1.12", ev(cond_game("1.12.0.0")) == Truth::False);
    check("a version that is not one is Unknown", ev(cond_game("next")) == Truth::Unknown);
    fomod::Facts noGame = f;
    noGame.game = {};
    check("an unread game is Unknown",
          fomod::evaluate(cond_game("1.11.0.0"), noGame) == Truth::Unknown);
    check("a manager version always holds",
          ev(cond_leaf(FomodCondition::Kind::Manager, {}, "9.9")) == Truth::True);

    const FomodCondition yes = cond_file("here.esp"), no = cond_file("gone.esp"),
                         dunno = cond_file("who.esp");
    check("And: one false is false", ev(cond_all({no, dunno})) == Truth::False);
    check("And: unknown otherwise", ev(cond_all({yes, dunno})) == Truth::Unknown);
    check("Or: one true is true", ev(cond_any({yes, dunno})) == Truth::True);
    check("Or: unknown otherwise", ev(cond_any({no, dunno})) == Truth::Unknown);
    check("an empty And holds", ev(cond_all({})) == Truth::True);
    check("an empty Or does not", ev(cond_any({})) == Truth::False);
}

static void conditions_testResolveType()
{
    std::cout << "\n[fomod_conditions: the type an option takes here]\n";
    const QList<FomodStep> n = cond_necessity();
    const FomodPlugin &nextGen  = n[0].groups[0].plugins[0];
    const FomodPlugin &standard = n[0].groups[2].plugins[0];
    const FomodPlugin &both     = n[2].groups[0].plugins[2];

    fomod::Facts ae;
    ae.game = cond_fallout4(1, 11, 240).game;
    ae.file = cond_have({"3DNPC_FO4.esp"});

    // The first pattern that holds decides: on 1.11 Next-Gen is Optional,
    // though 1.11 is past 1.10.980 too.
    fomod::TypeVerdict v = fomod::resolveType(nextGen, ae);
    check("Next-Gen on 1.11.240 is Optional, by its first pattern",
          v.type == "Optional" && v.pattern == 0 && v.fromFacts && v.byGame);
    fomod::Facts ng = ae;
    ng.game = cond_fallout4(1, 10, 984).game;
    v = fomod::resolveType(nextGen, ng);
    check("on 1.10.984 its second pattern makes it Recommended",
          v.type == "Recommended" && v.pattern == 1);
    fomod::Facts unread = ae;
    unread.game = {};
    v = fomod::resolveType(nextGen, unread);
    check("an unread version skips both: the default, and no fact",
          v.type == "Optional" && v.pattern == -1 && !v.fromFacts);

    v = fomod::resolveType(both, ae);
    check("3DNPC + Scrap Everything with only 3DNPC: the default",
          v.type == "Optional" && v.pattern == -1 && v.fromFacts);
    check("lacking what the recommending pattern asked for",
          v.lackedToRecommend == QStringList{"ScrapEverything.esp"},
          v.lackedToRecommend.join(", "));

    v = fomod::resolveType(standard, ae);
    check("Standard without prp.esp: its default, Recommended",
          v.type == "Recommended" && v.pattern == -1 && v.fromFacts);
    check("for want of prp.esp", v.lacked == QStringList{"prp.esp"}, v.lacked.join(", "));
    check("which no recommending pattern asked for", v.lackedToRecommend.isEmpty());

    // An Unknown pattern never decides, and spoils the verdict as a fact.
    const FomodPlugin odd = cond_plugin("Odd", "Optional", {
        {cond_all({cond_leaf(FomodCondition::Kind::Other, "foseDependency", "1")}), "NotUsable"},
        {cond_all({cond_file("3DNPC_FO4.esp")}), "Recommended"}});
    v = fomod::resolveType(odd, ae);
    check("an Unknown pattern is skipped",
          v.type == "Recommended" && v.pattern == 1 && !v.fromFacts);
    check("a plain type is just that",
          !fomod::resolveType(cond_plugin("P", "Recommended"), ae).fromFacts
              && fomod::resolveType(cond_plugin("P", "Recommended"), ae).type == "Recommended");
}

static void conditions_testFacts()
{
    std::cout << "\n[fomod_facts: what the profile holds]\n";
    using fomod::FileState;
    QTemporaryDir tmp;
    const QString a = tmp.filePath("mods/A"), b = tmp.filePath("mods/B"),
                  data = tmp.filePath("game/Data");
    writeFile(a + "/Mod.ESP");
    writeFile(a + "/light.esl");
    writeFile(a + "/Optional/Deep.esp");         // deploys to Data/Optional/: never loads
    writeFile(b + "/F4SE/Plugins/RobCo_Patcher.dll");
    writeFile(data + "/DLCRobot.esm");
    writeFile(data + "/Stale.esp");              // deployed from a mod since unticked
    writeFile(data + "/F4SE/Plugins/Manual.dll");
    writeFile(data + "/F4SE/Plugins/Linked.dll");

    fomod_facts::Profile p;
    p.layout   = fomod_facts::Profile::Layout::DataFolder;
    p.modRoots = {a, b};
    p.dataDir  = data;
    p.deployed = {"stale.esp", "f4se/plugins/linked.dll"};
    const fomod::FileStateFn fs = fomod_facts::fileState(p);
    const auto is = [&](const QString &path, std::optional<FileState> want) {
        return fs(path) == want;
    };
    check("a plugin at a mod's root, any case", is("mod.esp", FileState::Active));
    check("an .esl too", is("LIGHT.ESL", FileState::Active));
    check("not one below the root", is("Deep.esp", FileState::Missing));
    check("the game's own master", is("DLCRobot.esm", FileState::Active));
    check("not a stale deployed link", is("Stale.esp", FileState::Missing));
    check("a DLL under a mod, by a Windows path in other case",
          is("f4se\\plugins\\robco_patcher.dll", FileState::Active));
    check("one put in Data/ by hand", is("F4SE/Plugins/Manual.dll", FileState::Active));
    check("not one this manager deployed", is("F4SE/Plugins/Linked.dll", FileState::Missing));
    check("and nothing else", is("3DNPC_FO4.esp", FileState::Missing));

    fomod_facts::Profile holed = p;
    holed.complete = false;
    const fomod::FileStateFn partial = fomod_facts::fileState(holed);
    check("a hole in the picture: found is still found",
          partial("Mod.esp") == std::optional(FileState::Active));
    check("but not found is not known", !partial("3DNPC_FO4.esp").has_value());
    fomod_facts::Profile noData = p;
    noData.dataDir.clear();
    check("nor without Data/", !fomod_facts::fileState(noData)("DLCCoast.esm").has_value());

    fomod_facts::Profile mw;
    mw.layout   = fomod_facts::Profile::Layout::OpenMW;
    mw.content  = {"tamriel_data.esm"};
    mw.heldBack = {"patch.esp"};
    const fomod::FileStateFn om = fomod_facts::fileState(mw);
    check("OpenMW: a ticked mod's content",
          om("Tamriel_Data.esm") == std::optional(FileState::Active));
    check("the base masters", om("Bloodmoon.esm") == std::optional(FileState::Active));
    check("one held back for its master",
          om("Patch.esp") == std::optional(FileState::Inactive));
    check("other content is missing", om("OAAB_Data.esm") == std::optional(FileState::Missing));
    check("other paths are not answered", !om("meshes/x.nif").has_value());

    check("a game it cannot speak for answers nothing",
          !fomod_facts::fileState(fomod_facts::Profile{}));
}

static void conditions_testPlan()
{
    std::cout << "\n[planSelections: the installer's own conditions]\n";
    const QList<FomodStep> n = cond_necessity();
    fomod::PlanContext ctx;
    ctx.gameId    = "fallout4";
    ctx.runtime   = cond_fallout4(1, 11, 240);
    ctx.fileState = cond_have({"DLCRobot.esm", "DLCCoast.esm",
                               "Unofficial Fallout 4 Patch.esp"});
    const fomod::Plan p = fomod::planSelections(n, ctx);

    // The report: none of the three Bunker Hill versions is for this list.
    const fomod::GroupPlan &bunker = p[2][0];
    check("Bunker Hill starts on None",
          bunker.noneChecked && !bunker.options[0].checked && !bunker.options[1].checked
              && !bunker.options[2].checked);
    check("and says so", bunker.noneBadge.contains(QStringLiteral("✅ Recommended")),
          bunker.noneBadge);
    check("each version names the plugin it needs",
          bunker.options[1].notes.contains("Needs ScrapEverything.esp - not installed.")
              && bunker.options[2].notes.contains(
                     "Needs 3DNPC_FO4.esp and ScrapEverything.esp - not installed."),
          bunker.options[2].notes.join(" | "));
    check("and no name heuristic adds its own warning",
          !bunker.options[0].text.contains(QStringLiteral("⚠")), bunker.options[0].text);

    fomod::PlanContext se = ctx;
    se.fileState = cond_have({"DLCRobot.esm", "DLCCoast.esm", "ScrapEverything.esp"});
    const fomod::Plan q = fomod::planSelections(n, se);
    check("with Scrap Everything installed, its version is picked",
          q[2][0].options[1].checked && !q[2][0].noneChecked
              && q[2][0].options[1].text.contains(QStringLiteral("✅ Recommended")));
    check("and why",
          q[2][0].options[1].notes.contains(
              "Recommended by the installer: you have ScrapEverything.esp."),
          q[2][0].options[1].notes.join(" | "));

    // The first page: build, DLC, previs.
    check("Anniversary, through the runtime pass",
          p[0][0].options[1].checked
              && p[0][0].options[1].text.contains("matches your game version"));
    check("All DLC, recommended for the DLC found",
          p[0][1].options[0].checked
              && p[0][1].options[0].notes.contains(
                     "Recommended by the installer: you have DLCRobot.esm and DLCCoast.esm."),
          p[0][1].options[0].notes.join(" | "));
    check("Standard previs, for want of prp.esp",
          p[0][2].options[0].checked
              && p[0][2].options[0].notes.contains(
                     "Recommended by the installer: prp.esp is not installed."));
    check("PRP says what it needs",
          p[0][2].options[1].notes.contains("Needs prp.esp - not installed."));
    check("RobCo Patcher names its DLL",
          p[1][0].options[0].checked
              && p[1][0].options[1].notes.contains("Needs RobCo_Patcher.dll - not installed."),
          p[1][0].options[1].notes.join(" | "));

    // Patches: only the one whose plugin is here.
    const fomod::GroupPlan &patches = p[3][0];
    check("the Unofficial Patch patch is ticked",
          patches.options[1].checked
              && patches.options[1].text.contains(QStringLiteral("✅ Recommended")));
    check("FROST's is not, and its tooltip says why",
          !patches.options[0].checked && patches.options[0].enabled
              && patches.options[0].toolTip.contains(
                     "recommends this only with FROST - LootableCars.esp, which is not "
                     "installed."),
          patches.options[0].toolTip);
    check("a plain option keeps the installer's word", !patches.options[2].checked);

    // Without the DLC: "No DLC" is the installer's default and stays, and the
    // flag it raises makes the DLC-only patch unusable two pages later.
    fomod::PlanContext bare = ctx;
    bare.fileState = cond_have({});
    const fomod::Plan r = fomod::planSelections(n, bare);
    check("no DLC found: No DLC",
          r[0][1].options[1].checked
              && r[0][1].options[1].notes.contains(
                     "Recommended by the installer: DLCRobot.esm and DLCCoast.esm are not "
                     "installed."),
          r[0][1].options[1].notes.join(" | "));
    check("and the patch that needs them is not usable",
          !r[3][0].options[0].enabled && !r[3][0].options[0].checked);

    // Picks stored from an earlier install.
    const QString stored = fomod_choices::encode(n, {
        fomod_choices::key(0, 1, 1),   // No DLC
        fomod_choices::key(0, 2, 1),   // PRP
        fomod_choices::key(1, 0, 2),   // SPID - a preference
        fomod_choices::key(2, 0, 2),   // 3DNPC + Scrap Everything
        fomod_choices::key(3, 0, 0)}); // FROST
    fomod::PlanContext again = ctx;
    again.priorChoices = stored;
    const fomod::Plan s = fomod::planSelections(n, again);
    check("a stored pick does not overrule the DLC found",
          s[0][1].options[0].checked && !s[0][1].options[1].checked);
    check("nor the missing prp.esp", s[0][2].options[0].checked);
    check("nor bring back a Bunker Hill version for absent mods",
          s[2][0].noneChecked && !s[2][0].options[2].checked);
    check("nor a patch for one", !s[3][0].options[0].checked);
    check("but SPID, a preference, comes back", s[1][0].options[2].checked);
    fomod::PlanContext robco = ctx;
    robco.priorChoices = fomod_choices::encode(n, {fomod_choices::key(1, 0, 1)});
    check("while RobCo Patcher, without its DLL, does not",
          fomod::planSelections(n, robco)[1][0].options[0].checked);

    // Nothing known: the installer's defaults, and the name passes as before.
    fomod::PlanContext unknown = ctx;
    unknown.fileState = {};
    const fomod::Plan u = fomod::planSelections(n, unknown);
    check("unknown files: Bunker Hill on None by its defaults, unmarked",
          u[2][0].noneChecked && u[2][0].noneBadge.isEmpty());
    check("No DLC, the installer's own default", u[0][1].options[1].checked);
    check("and no patch ticked", !u[3][0].options[0].checked && !u[3][0].options[1].checked);
    check("the name passes still speak",
          u[2][0].options[0].text.contains("not installed"), u[2][0].options[0].text);
}

// SWIFT SE's "Parches de Mods": six patches, each declaring the master it is
// for, and none of the six masters installed. Only one of them said so - the
// one whose description happened to carry a Nexus link, which is all Pass E
// can see - so five identical cases read as "these are fine". The installer
// had stated the dependency for every one of them and Pass I had already
// worked it out; it was writing it into a tooltip nobody opens.
//
// Shape and filenames verbatim from the real ModuleConfig.xml: a SelectAny
// group whose options each carry one Or pattern, "file Active or file
// Inactive -> Recommended", over a default of Optional.
static void conditions_testPatchesForMissingMasters()
{
    std::cout << "\n[planSelections: every patch says which master it lacks]\n";

    struct Patch { const char *name; const char *file; };
    static const QList<Patch> kPatches = {
        {"Beyond Reach",           "arnima.esm"},
        {"Bruma",                  "BSHeartland.esm"},
        {"Falskaar",               "Falskaar.esm"},
        {"Gray Cowl of Nocturnal", "Gray Fox Cowl.esm"},
        {"Moonpath to Elswyr",     "moonpath.esp"},
        {"Wyrmstooth",             "Wyrmstooth.esp"},
    };
    auto patchGroup = [] {
        QList<FomodPlugin> plugins;
        for (const Patch &p : kPatches) {
            const FomodCondition present =
                cond_any({cond_file(p.file, "Active"), cond_file(p.file, "Inactive")});
            plugins << cond_plugin(QString::fromUtf8(p.name), QStringLiteral("Optional"),
                                   {{present, QStringLiteral("Recommended")}});
        }
        FomodStep s;
        s.name   = QStringLiteral("AddOn");
        s.groups = { cond_group("Parches de Mods", "SelectAny", plugins) };
        return QList<FomodStep>{s};
    };

    {   // None of the masters installed: all six say which file they want.
        fomod::PlanContext ctx;
        ctx.gameId    = "skyrimanniversaryedition";
        ctx.fileState = cond_have({});
        const fomod::Plan p = fomod::planSelections(patchGroup(), ctx);

        int flagged = 0, named = 0;
        for (int i = 0; i < kPatches.size(); ++i) {
            const QString &t = p[0][0].options[i].text;
            if (t.contains(QStringLiteral("⚠"))) ++flagged;
            if (t.contains(QString::fromUtf8(kPatches[i].file))) ++named;
        }
        check("all six are flagged, not one of six",
              flagged == kPatches.size(), QString::number(flagged));
        check("and each names its own master",
              named == kPatches.size(), QString::number(named));
        check("the wording is the one the other passes use",
              p[0][0].options[0].text.endsWith(QStringLiteral("⚠️ needs arnima.esm")),
              p[0][0].options[0].text);
        check("the tooltip still says it in full",
              p[0][0].options[1].toolTip.contains("BSHeartland.esm"),
              p[0][0].options[1].toolTip);
        bool anyTicked = false;
        for (const fomod::OptionPlan &o : p[0][0].options) anyTicked = anyTicked || o.checked;
        check("and nothing is ticked, as the installer intended", !anyTicked);
    }

    {   // Two of the masters present: those two are recommended and silent,
        // the rest still say what they need. A warning that cannot go away
        // is not a warning.
        fomod::PlanContext ctx;
        ctx.gameId    = "skyrimanniversaryedition";
        ctx.fileState = cond_have({"Falskaar.esm", "Wyrmstooth.esp"});
        const fomod::Plan p = fomod::planSelections(patchGroup(), ctx);

        const fomod::OptionPlan &falskaar = p[0][0].options[2];
        const fomod::OptionPlan &bruma    = p[0][0].options[1];
        check("the one whose master is there is recommended",
              falskaar.checked && falskaar.text.contains(QStringLiteral("✅")),
              falskaar.text);
        check("and says nothing about missing files",
              !falskaar.text.contains(QStringLiteral("⚠")), falskaar.text);
        check("while the others still do",
              bruma.text.contains(QStringLiteral("needs BSHeartland.esm")), bruma.text);
    }

    {   // An exclusive group keeps the note it has always had, and gains no
        // label badge - that path is untouched.
        QList<FomodPlugin> plugins;
        for (int i = 0; i < 2; ++i) {
            const FomodCondition present = cond_any({cond_file(kPatches[i].file, "Active")});
            plugins << cond_plugin(QString::fromUtf8(kPatches[i].name),
                                   QStringLiteral("Optional"),
                                   {{present, QStringLiteral("Recommended")}});
        }
        FomodStep s;
        s.name   = QStringLiteral("AddOn");
        s.groups = { cond_group("Parches de Mods", "SelectAtMostOne", plugins) };
        fomod::PlanContext ctx;
        ctx.gameId    = "skyrimanniversaryedition";
        ctx.fileState = cond_have({});
        const fomod::Plan p = fomod::planSelections({s}, ctx);
        check("an exclusive group still answers in a note",
              p[0][0].options[0].notes.join(' ').contains("Needs arnima.esm"),
              p[0][0].options[0].notes.join(" | "));
        check("and puts no badge on the label",
              !p[0][0].options[0].text.contains(QStringLiteral("⚠")),
              p[0][0].options[0].text);
    }

    {   // Moonpath's real shape: a dependency AND a Nexus link in the prose,
        // so Pass E has already warned by the time this pass runs. One
        // warning, not two stacked on one label.
        const FomodCondition present =
            cond_any({cond_file("moonpath.esp", "Active"),
                      cond_file("moonpath.esp", "Inactive")});
        FomodPlugin moon = cond_plugin(QStringLiteral("Moonpath to Elswyr"),
                                       QStringLiteral("Optional"),
                                       {{present, QStringLiteral("Recommended")}});
        moon.description = QStringLiteral(
            "Este parche puede que no se selecione, necesita del moonpath.esp "
            "que es del mod \"https://www.nexusmods.com/skyrimspecialedition/"
            "mods/4341\" - \"Moonpath to Elsweyr SSE\".");
        FomodStep s;
        s.name   = QStringLiteral("AddOn");
        s.groups = { cond_group("Parches de Mods", "SelectAny", {moon}) };
        fomod::PlanContext ctx;
        ctx.gameId    = "skyrimanniversaryedition";
        ctx.fileState = cond_have({});
        const QString t = fomod::planSelections({s}, ctx)[0][0].options[0].text;
        check("a cited mod is warned about exactly once",
              t.count(QStringLiteral("⚠")) == 1, t);
    }

    {   // The silence contract: an option that declares no dependency is
        // still not judged. Nothing here may start guessing from a name.
        const QList<FomodStep> plain = wizardui_oneGroup(wizardui_mkGroup("SelectAny", {
            wizardui_mkPlugin("Normal Maps"), wizardui_mkPlugin("Parallax")}));
        fomod::PlanContext ctx;
        ctx.gameId    = "skyrimanniversaryedition";
        ctx.fileState = cond_have({});
        const fomod::Plan p = fomod::planSelections(plain, ctx);
        check("an option that declares nothing is left alone",
              !p[0][0].options[0].text.contains(QStringLiteral("⚠"))
                  && !p[0][0].options[1].text.contains(QStringLiteral("⚠")),
              p[0][0].options[0].text + " | " + p[0][0].options[1].text);
    }
}

// An installer with plain types picks a version for a mod that is not there,
// and offers no way out of its own: the wizard's "None" is one.
static void conditions_testNoneFallback()
{
    std::cout << "\n[planSelections: the wizard's None, for a missing pick]\n";
    const QList<FomodStep> steps = wizardui_oneGroup(wizardui_mkGroup("SelectAtMostOne", {
        wizardui_mkPlugin("3DNPC", "Recommended"), wizardui_mkPlugin("Scrap Everything")}));
    fomod::PlanContext ctx;
    ctx.gameId = "fallout4";
    const fomod::Plan p = fomod::planSelections(steps, ctx);
    check("None instead of the missing 3DNPC",
          p[0][0].noneChecked && !p[0][0].options[0].checked);
    check("recommended", p[0][0].noneBadge.contains(QStringLiteral("✅ Recommended")));
    check("naming the pick it set aside", p[0][0].noneToolTip.contains("3DNPC"),
          p[0][0].noneToolTip);
    fomod::PlanContext again = ctx;
    again.priorChoices = fomod_choices::encode(steps, {fomod_choices::key(0, 0, 0)});
    check("a stored 3DNPC pick does not come back",
          fomod::planSelections(steps, again)[0][0].noneChecked);
    fomod::PlanContext have = ctx;
    have.installedModNames = {"Interesting NPCs - 3DNPC"};
    check("with 3DNPC installed the installer's pick stands",
          fomod::planSelections(steps, have)[0][0].options[0].checked);
}

// The same, from XML through the wizard, down to what the install copies:
// nested conditions pick exactly one main folder and one plugin.
static void conditions_testInstall()
{
    std::cout << "\n[plannedInstall: nested conditions and files]\n";
    QTemporaryDir dir;
    QDir().mkpath(dir.filePath("fomod"));
    const auto plugin = [](const QString &name, const QString &flag, const QString &value,
                           const QString &type) {
        return QStringLiteral("<plugin name=\"%1\"><description>d</description>"
                              "<conditionFlags><flag name=\"%2\">%3</flag></conditionFlags>"
                              "%4</plugin>").arg(name, flag, value, type);
    };
    const QString plain = QStringLiteral("<typeDescriptor><type name=\"%1\"/></typeDescriptor>");
    const QString when = QStringLiteral(
        "<typeDescriptor><dependencyType><defaultType name=\"%1\"/><patterns><pattern>"
        "<dependencies operator=\"And\"><fileDependency file=\"%2\" state=\"Active\"/>"
        "</dependencies><type name=\"%3\"/></pattern></patterns></dependencyType>"
        "</typeDescriptor>");
    const auto main = [](const QString &inner, const QString &outer, const QString &files) {
        return QStringLiteral("<pattern><dependencies operator=\"And\">"
                              "<dependencies operator=\"And\">%1</dependencies>%2"
                              "</dependencies><files>%3</files></pattern>")
            .arg(inner, outer, files);
    };
    const QString dlcYes = QStringLiteral("<flagDependency flag=\"dlc\" value=\"yes\"/>");
    QString xml =
        "<config><moduleName>Necessity</moduleName>"
        "<requiredInstallFiles><folder source=\"00 Core\" destination=\"\"/></requiredInstallFiles>"
        "<installSteps order=\"Explicit\">"
        "<installStep name=\"Game and DLC\"><optionalFileGroups>"
        "<group name=\"DLC\" type=\"SelectExactlyOne\"><plugins>"
        + plugin("All DLC", "dlc", "yes", when.arg("Optional", "DLCRobot.esm", "Recommended"))
        + plugin("No DLC", "dlc", "no", when.arg("Recommended", "DLCRobot.esm", "Optional"))
        + "</plugins></group>"
          "<group name=\"Previs and Precombines\" type=\"SelectExactlyOne\"><plugins>"
        + plugin("Standard", "prp", "no", when.arg("Recommended", "prp.esp", "Optional"))
        + plugin("PRP", "prp", "yes", when.arg("Optional", "prp.esp", "Recommended"))
        + "</plugins></group></optionalFileGroups></installStep>"
          "<installStep name=\"Plugin Version\"><optionalFileGroups>"
          "<group name=\"Plugin Version\" type=\"SelectExactlyOne\"><plugins>"
        + plugin("Standard", "runtime", "std", plain.arg("Recommended"))
        + plugin("SPID", "runtime", "spid", plain.arg("Optional"))
        + "</plugins></group></optionalFileGroups></installStep>"
          "</installSteps><conditionalFileInstalls><patterns>"
        + main(dlcYes, "<flagDependency flag=\"prp\" value=\"no\"/>",
               "<folder source=\"01 Main\\ae_dlc\" destination=\"\"/>")
        + main(dlcYes, "<flagDependency flag=\"prp\" value=\"yes\"/>",
               "<folder source=\"01 Main PRP\\ae_dlc\" destination=\"\"/>")
        + main(dlcYes, "<flagDependency flag=\"runtime\" value=\"std\"/>",
               "<file source=\"10 Plugins\\standard\\necessity.esp\" destination=\"necessity.esp\"/>")
        + main(dlcYes, "<flagDependency flag=\"runtime\" value=\"spid\"/>",
               "<file source=\"10 Plugins\\spid\\necessity.esp\" destination=\"necessity.esp\"/>")
        + "<pattern><dependencies operator=\"And\">"
          "<fileDependency file=\"DLCRobot.esm\" state=\"Active\"/></dependencies>"
          "<files><file source=\"extra\\robot.esp\" destination=\"robot.esp\"/></files></pattern>"
          "</patterns></conditionalFileInstalls></config>";
    writeFile(dir.filePath("fomod/ModuleConfig.xml"), xml.toUtf8());

    auto *w = FomodWizardTestHook::make(dir.path());
    FomodWizardTestHook::setFacts(w, "fallout4", cond_fallout4(1, 11, 240),
                                  cond_have({"DLCRobot.esm"}));
    check("the installer parses", FomodWizardTestHook::parseInto(w));
    const auto &steps = FomodWizardTestHook::steps(w);
    check("a conditional type keeps its default and its pattern",
          steps.size() == 2 && steps[0].groups[0].plugins[0].type == "Optional"
              && steps[0].groups[0].plugins[0].typePatterns.size() == 1);
    FomodWizardTestHook::buildParsed(w);
    check("All DLC and Standard start picked",
          FomodWizardTestHook::btn(w, 0, 0, 0)->isChecked()
              && FomodWizardTestHook::btn(w, 0, 1, 0)->isChecked());

    const auto copies = [&] {
        QStringList got;
        for (const auto &c : FomodWizardTestHook::plan(w).copies)
            got << c.source + "->" + c.destination;
        return got;
    };
    const QStringList want = {"00 Core->", "01 Main\\ae_dlc->",
                              "10 Plugins\\standard\\necessity.esp->necessity.esp",
                              "extra\\robot.esp->robot.esp"};
    check("one main folder, one plugin, and the file the DLC asks for",
          copies() == want, copies().join("\n"), want.join("\n"));

    FomodWizardTestHook::btn(w, 0, 1, 1)->setChecked(true);   // PRP
    FomodWizardTestHook::btn(w, 1, 0, 1)->setChecked(true);   // SPID
    const QStringList picked = {"00 Core->", "01 Main PRP\\ae_dlc->",
                                "10 Plugins\\spid\\necessity.esp->necessity.esp",
                                "extra\\robot.esp->robot.esp"};
    check("other picks, the other halves", copies() == picked, copies().join("\n"),
          picked.join("\n"));
    delete w;
}

static void run_fomod_conditions()
{
    std::cout << "=== fomod: the installer's own conditions ===\n";
    conditions_testReader();
    conditions_testEvaluate();
    conditions_testResolveType();
    conditions_testFacts();
    conditions_testPlan();
    conditions_testPatchesForMissingMasters();
    conditions_testNoneFallback();
    conditions_testInstall();
}

// An installer whose XML declaration lies about its own encoding.
//
// Hidden Hideouts of Skyrim SE (Nexus 2625) declares UTF-16 over plain ASCII.
// QXmlStreamReader believes a declaration when it is handed raw bytes, so it
// decoded ASCII as UTF-16, stopped at "Start tag expected", and the user got
// "ModuleConfig.xml may be malformed" and an offer to unpack all three option
// folders at once - on an installer that is perfectly well formed.
static void run_fomod_lying_encoding()
{
    std::cout << "=== fomod: an encoding declaration that is wrong ===\n";

    // Verbatim shape of the real file: the false declaration, CRLF, tabs,
    // CDATA descriptions.
    const QByteArray body =
        "<config xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">\r\n"
        "\t<moduleName>Hidden Hideouts of Skyrim - Merged NavMeshed</moduleName>\r\n"
        "\t<installSteps order=\"Explicit\">\r\n"
        "\t\t<installStep name=\"Hidden Hideouts\">\r\n"
        "\t\t\t<optionalFileGroups order=\"Explicit\">\r\n"
        "\t\t\t\t<group name=\"Hidden Hideouts\" type=\"SelectExactlyOne\">\r\n"
        "\t\t\t\t\t<plugins order=\"Explicit\">\r\n"
        "\t\t\t\t\t\t<plugin name=\"Standard\">\r\n"
        "\t\t\t\t\t\t\t<description><![CDATA[All merged.]]></description>\r\n"
        "\t\t\t\t\t\t\t<files><folder source=\"Standard\" destination=\"\"/></files>\r\n"
        "\t\t\t\t\t\t\t<typeDescriptor><type name=\"Optional\"/></typeDescriptor>\r\n"
        "\t\t\t\t\t\t</plugin>\r\n"
        "\t\t\t\t\t\t<plugin name=\"No Map Markers\">\r\n"
        "\t\t\t\t\t\t\t<description><![CDATA[No markers.]]></description>\r\n"
        "\t\t\t\t\t\t\t<files><folder source=\"NoMarkers\" destination=\"\"/></files>\r\n"
        "\t\t\t\t\t\t\t<typeDescriptor><type name=\"Optional\"/></typeDescriptor>\r\n"
        "\t\t\t\t\t\t</plugin>\r\n"
        "\t\t\t\t\t\t<plugin name=\"Deep Immersion\">\r\n"
        "\t\t\t\t\t\t\t<description><![CDATA[Nothing marked.]]></description>\r\n"
        "\t\t\t\t\t\t\t<files><folder source=\"Deep\" destination=\"\"/></files>\r\n"
        "\t\t\t\t\t\t\t<typeDescriptor><type name=\"Optional\"/></typeDescriptor>\r\n"
        "\t\t\t\t\t\t</plugin>\r\n"
        "\t\t\t\t\t</plugins>\r\n"
        "\t\t\t\t</group>\r\n"
        "\t\t\t</optionalFileGroups>\r\n"
        "\t\t</installStep>\r\n"
        "\t</installSteps>\r\n"
        "</config>\r\n";

    auto parseWith = [&](const QByteArray &raw, QList<FomodStep> *steps,
                         QString *name) {
        QTemporaryDir dir;
        if (!dir.isValid()) return false;
        QDir().mkpath(dir.path() + "/fomod");
        QFile f(dir.path() + "/fomod/ModuleConfig.xml");
        if (!f.open(QIODevice::WriteOnly)) return false;
        f.write(raw);
        f.close();
        return FomodWizardTestHook::parseFile(dir.path(), steps, name);
    };

    {   // The reported file: says UTF-16, is ASCII.
        QList<FomodStep> steps;
        QString          name;
        const bool ok = parseWith("<?xml version=\"1.0\" encoding=\"UTF-16\" ?>\r\n" + body,
                                  &steps, &name);
        check("an ASCII file claiming UTF-16 still parses", ok);
        check("and all three options survive",
              steps.size() == 1 && steps[0].groups.size() == 1
                  && steps[0].groups[0].plugins.size() == 3,
              QString::number(steps.isEmpty() ? 0 : steps[0].groups.value(0).plugins.size()));
        check("with the mod's own name",
              name == QStringLiteral("Hidden Hideouts of Skyrim - Merged NavMeshed"), name);
    }
    {   // The ordinary case must not regress.
        QList<FomodStep> steps;
        const bool ok = parseWith("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\r\n" + body,
                                  &steps, nullptr);
        check("a plain UTF-8 installer is unaffected",
              ok && steps.size() == 1 && steps[0].groups.value(0).plugins.size() == 3);
    }
    {   // And a file that really IS UTF-16 must still be read: a blanket
        // fromUtf8 would have "fixed" the bug by breaking these.
        const QString   whole = QString::fromUtf8(
            "<?xml version=\"1.0\" encoding=\"UTF-16\" ?>\r\n" + body);
        QStringEncoder  enc(QStringConverter::Utf16LE);
        QByteArray      utf16 = QByteArray("\xFF\xFE", 2) + QByteArray(enc.encode(whole));
        QList<FomodStep> steps;
        QString          name;
        check("a genuine UTF-16 installer still parses",
              parseWith(utf16, &steps, &name)
                  && steps.size() == 1
                  && steps[0].groups.value(0).plugins.size() == 3, name);
    }
}

// A <folder> or <file> with no destination attribute at all.
//
// The FOMOD schema says an omitted destination is the same as the source;
// an attribute that is present but empty is the Data root. The parser read
// both as "", and execute() treats "" on a folder as "fill the root" - so
// <folder source="SKSE"/> installed a bare Plugins/ directory at the mod root
// and <folder source="Interface"/> put fontconfig.txt and every .swf beside
// the plugins. Beyond Skyrim: Bruma 2.0.1 writes every folder that way, and
// the game loaded none of its map, markers, crafting categories or fonts.
static void run_fomod_absent_destination()
{
    std::cout << "=== fomod: a folder with no destination attribute ===\n";
    QTemporaryDir dir;
    writeFile(dir.filePath("SKSE/Plugins/CraftingCategories/BS.json"), "{}");
    writeFile(dir.filePath("MapMarkers/BS.json"), "{}");
    writeFile(dir.filePath("Interface/fontconfig.txt"), "fontlib");
    writeFile(dir.filePath("00 Core/Core.esp"), "core");
    writeFile(dir.filePath("BS.esm"), "esm");
    writeFile(dir.filePath("Optional/Alt.esp"), "alt");
    writeFile(dir.filePath("fomod/ModuleConfig.xml"),
        "<config><moduleName>Bruma</moduleName><requiredInstallFiles>"
        "<folder source=\"SKSE\"/>"                          // absent: same as source
        "<folder source=\"MapMarkers\"/>"
        "<folder source=\"Interface\"/>"
        "<folder source=\"00 Core\" destination=\"\"/>"      // present, empty: the root
        "<file source=\"BS.esm\"/>"                           // absent: its own path
        "<file source=\"Optional/Alt.esp\" destination=\"Alt.esp\"/>"
        "</requiredInstallFiles></config>");

    auto *w = FomodWizardTestHook::make(dir.path());
    check("the installer parses", FomodWizardTestHook::parseInto(w));
    const fomod_install::Plan plan = FomodWizardTestHook::plan(w);
    QStringList got;
    for (const auto &c : plan.copies)
        got << (c.isFolder ? "dir:" : "file:") + c.source + "->" + c.destination;
    const QStringList want = {
        "file:BS.esm->BS.esm",
        "file:Optional/Alt.esp->Alt.esp",
        "dir:SKSE->SKSE",
        "dir:MapMarkers->MapMarkers",
        "dir:Interface->Interface",
        "dir:00 Core->",
    };
    check("an absent destination is the source; an empty one is the root",
          got == want, got.join("\n"), want.join("\n"));

    // And carried out: the folders keep their names, the root one does not.
    const QStringList failed = fomod_install::execute(plan);
    const QString out = plan.installDir;
    check("nothing failed", failed.isEmpty(), failed.join(", "));
    check("SKSE/Plugins/... under SKSE, not at the root",
          QFileInfo::exists(out + "/SKSE/Plugins/CraftingCategories/BS.json")
              && !QFileInfo::exists(out + "/Plugins"));
    check("MapMarkers/ kept, Interface/ kept",
          QFileInfo::exists(out + "/MapMarkers/BS.json")
              && QFileInfo::exists(out + "/Interface/fontconfig.txt")
              && !QFileInfo::exists(out + "/fontconfig.txt"));
    check("the explicitly-rooted folder still fills the root",
          QFileInfo::exists(out + "/Core.esp") && !QFileInfo::exists(out + "/00 Core"));
    check("files land where they always did",
          QFileInfo::exists(out + "/BS.esm") && QFileInfo::exists(out + "/Alt.esp"));
    delete w;
}

int main(int argc, char **argv)
{
    // Wizard section needs Widgets; run headless via offscreen QPA.
    qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
    QApplication app(argc, argv);

    run_fomod_path();
    run_fomod_copy();
    run_fomod_scripts();
    run_fomod_install();
    run_bain();
    run_install_job();
    run_bain_hint();
    run_fomod_hint();
    run_fomod_patch_targets();
    run_fomod_previs_baseline();
    run_fomod_framework_variant();
    run_fomod_denied_mention();
    run_fomod_enb_variant();
    run_fomod_requirement_sentence_end();
    run_fomod_trailing_framework();
    run_fomod_fallout4_runtime();
    run_game_runtime_probe();
    run_fomod_image_preview();
    run_fomod_preview_fit();
    run_fomod_scripted_installer();
    run_fomod_fomm_parse();
    run_fomod_fomm_exclusive();
    run_fomod_fomm_judge();
    run_fomod_fomm_masters();
    run_fomod_engine_option();
    run_fomod_choices();
    run_fomod_wizard_ui();
    run_fomod_group_types();
    run_fomod_wizard_engine();
    run_fomod_conditions();
    run_fomod_lying_encoding();
    run_fomod_absent_destination();
    run_bain_wizard_ui();

    std::cout << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
