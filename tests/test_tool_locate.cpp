// Where a Windows tool already is: a bounded search over given roots, a tool
// folder confirmed by its own log, xEdit read off the prefix's registry.

#include "tool_locate.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

void writeFile(const QString &path, const QString &text)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(text.toUtf8());
}

void touch(const QString &path, const QDateTime &when)
{
    QFile f(path);
    if (f.open(QIODevice::ReadWrite)) f.setFileTime(when, QFileDevice::FileModificationTime);
}

// A DynDOLOD folder: the two exes (3.x names unless `oldNames`), a log for
// `dataDir` when given, the 3.x marker when asked.
void makeDynDOLOD(const QString &dir, const QString &dataDir = {}, bool marker = true,
                  bool oldNames = false, const QDateTime &logTime = {})
{
    writeFile(dir + (oldNames ? QStringLiteral("/TexGen.exe") : QStringLiteral("/TexGenx64.exe")),
              QStringLiteral("MZ"));
    writeFile(dir + (oldNames ? QStringLiteral("/DynDOLOD.exe")
                              : QStringLiteral("/DynDOLODx64.exe")),
              QStringLiteral("MZ"));
    if (marker) writeFile(dir + QStringLiteral("/DynDOLOD_QuickStart.html"), QStringLiteral("x"));
    if (!dataDir.isEmpty()) {
        QString win = dataDir;
        win.replace(QLatin1Char('/'), QLatin1Char('\\'));
        const QString log = dir + QStringLiteral("/Logs/DynDOLOD_SSE_log.txt");
        writeFile(log, QStringLiteral("DynDOLOD starting session 2026-12-16\r\n"
                                      "Using Skyrim Special Edition Data Path: Z:%1\\\r\n"
                                      "Using Output Path: Z:\\mnt\\x\\mods\\DynDOLOD_Output\\\r\n"
                                      "[54:02] Saving Z:\\mnt\\x\\mods\\DynDOLOD_Output\\DynDOLOD.esm\r\n")
                           .arg(win));
        if (logTime.isValid()) touch(log, logTime);
    }
}

tool_locate::Request dyndolodRequest(const QStringList &roots, const QString &dataDir)
{
    tool_locate::Request r;
    r.key           = QStringLiteral("dyndolod");
    r.exeCandidates = {QStringLiteral("DynDOLODx64.exe"), QStringLiteral("DynDOLOD.exe")};
    r.alsoRequired  = {QStringLiteral("TexGenx64.exe"), QStringLiteral("TexGen.exe")};
    r.logRelPath    = QStringLiteral("Logs/DynDOLOD_SSE_log.txt");
    r.gameTag       = QStringLiteral("SSE");
    r.dataDir       = dataDir;
    r.roots         = roots;
    return r;
}

void testBoundedSearch()
{
    std::cout << "\n[tool_locate: the bounded search over the roots given]\n";
    QTemporaryDir tmp;
    const QString root = QFileInfo(tmp.path()).canonicalFilePath();
    const QString data = root + QStringLiteral("/game/Data");
    QDir().mkpath(data);

    // The real layout: Downloads/<something dyndolod>/DynDOLOD, two deep.
    const QString downloads = root + QStringLiteral("/Baixades");
    const QString tool      = downloads + QStringLiteral("/dyndolod_claude_nerevarine/DynDOLOD");
    makeDynDOLOD(tool);
    // Noise beside it: a mod folder with the same name and no exes, and the
    // Resources mod with its own DynDOLOD subfolder.
    writeFile(downloads + QStringLiteral("/DynDOLOD Resources SE 3/DynDOLOD/Tamriel.patch"),
              QStringLiteral("x"));
    {
        const tool_locate::Candidate c = tool_locate::find(dyndolodRequest({downloads}, data));
        check("found two levels under the download folder", c.dir == tool, c.dir, tool);
        check("exes only, nothing else looks like it: tier 1 and firm",
              c.tier == 1 && c.alternatives.isEmpty() && c.firm(),
              QString::number(c.tier) + QLatin1Char(' ') + c.alternatives.join(','));
        check("the evidence says what was seen", c.evidence.contains(QStringLiteral("executables")),
              c.evidence);
    }
    {
        // A folder whose name says nothing is not looked into, but a root is
        // always judged itself (the parent of an *_Output row is the tool).
        const QString plain = root + QStringLiteral("/stuff/Foo");
        makeDynDOLOD(plain);
        const tool_locate::Candidate miss =
            tool_locate::find(dyndolodRequest({root + QStringLiteral("/stuff")}, data));
        check("a folder named Foo under a root is not a candidate", miss.dir.isEmpty(), miss.dir);
        const tool_locate::Candidate hit = tool_locate::find(dyndolodRequest({plain}, data));
        check("the root itself is", hit.dir == plain, hit.dir, plain);
    }
    {
        const tool_locate::Candidate c =
            tool_locate::find(dyndolodRequest({root + QStringLiteral("/nowhere")}, data));
        check("a missing root finds nothing and breaks nothing", c.dir.isEmpty() && c.tier == 0);
    }
    {
        // Only DynDOLODx64.exe: TexGen is required too.
        const QString half = root + QStringLiteral("/half/DynDOLOD");
        writeFile(half + QStringLiteral("/DynDOLODx64.exe"), QStringLiteral("MZ"));
        const tool_locate::Candidate c =
            tool_locate::find(dyndolodRequest({root + QStringLiteral("/half")}, data));
        check("a folder without TexGen is not a DynDOLOD folder", c.dir.isEmpty(), c.dir);
    }
    {
        // The sibling rule: xEdit is known, DynDOLOD sits beside it.
        tool_locate::Request r = dyndolodRequest({}, data);
        r.siblingsOf << downloads + QStringLiteral("/dyndolod_claude_nerevarine/xEdit404");
        const tool_locate::Candidate c = tool_locate::find(r);
        check("the other tool's parent is searched", c.dir == tool, c.dir, tool);
    }
    {
        // A shallow root (the mod library) is listed one level only: a tool
        // inside a mod folder is not found there, one at its top level is.
        const QString mods = root + QStringLiteral("/mods");
        makeDynDOLOD(mods + QStringLiteral("/Some Modding Kit/DynDOLOD"));
        tool_locate::Request shallow = dyndolodRequest({}, data);
        shallow.shallowRoots << mods;
        check("nothing two levels under a shallow root",
              tool_locate::find(shallow).dir.isEmpty(), tool_locate::find(shallow).dir);
        const tool_locate::Candidate deep = tool_locate::find(dyndolodRequest({mods}, data));
        check("the same folder is found when the root is deep",
              deep.dir == mods + QStringLiteral("/Some Modding Kit/DynDOLOD"), deep.dir);
        makeDynDOLOD(mods + QStringLiteral("/DynDOLOD"));
        check("a tool at the top of a shallow root is found",
              tool_locate::find(shallow).dir == mods + QStringLiteral("/DynDOLOD"),
              tool_locate::find(shallow).dir);

        // ... and so is one a level inside a folder NAMED after the tool,
        // which is how a mod manager installs it: the archive carries its own
        // subfolder, so the row is "<Tool>_2/<Tool>/<Tool>.exe". PG Patcher
        // installs exactly that way and the mod library is a shallow root, so
        // before this the search stopped one directory above the exe
        // ("no pgpatcher folder in the usual places", 2026-12-20). The
        // "Some Modding Kit" case above still finds nothing: that folder is
        // not named after the tool, and descending into every mod is the walk
        // this module exists to avoid.
        const QString nested = mods + QStringLiteral("/DynDOLOD_2/DynDOLOD");
        makeDynDOLOD(nested);
        QDir().rmdir(mods + QStringLiteral("/DynDOLOD/Edit Scripts"));
        for (const QString &f : QDir(mods + QStringLiteral("/DynDOLOD"),
                                     {}, QDir::NoSort, QDir::Files).entryList())
            QFile::remove(mods + QStringLiteral("/DynDOLOD/") + f);
        QDir().rmdir(mods + QStringLiteral("/DynDOLOD"));
        check("a tool one level inside a folder named after it is found",
              tool_locate::find(shallow).dir == nested, tool_locate::find(shallow).dir);
    }
    {
        // A folder hint widens the names judged.
        const QString odd = root + QStringLiteral("/odd/LodMaker");
        makeDynDOLOD(odd);
        tool_locate::Request r = dyndolodRequest({root + QStringLiteral("/odd")}, data);
        check("an unusual name is skipped", tool_locate::find(r).dir.isEmpty());
        r.folderHints << QStringLiteral("*lodmaker*");
        check("and judged once hinted", tool_locate::find(r).dir == odd, tool_locate::find(r).dir);
    }
}

void testRanking()
{
    std::cout << "\n[tool_locate: the log decides between folders]\n";
    QTemporaryDir tmp;
    const QString root = QFileInfo(tmp.path()).canonicalFilePath();
    const QString data = root + QStringLiteral("/game/Data");
    QDir().mkpath(data);
    const QDateTime older = QDateTime::currentDateTime().addDays(-3);
    const QDateTime newer = QDateTime::currentDateTime().addDays(-1);

    const QString bare    = root + QStringLiteral("/a/DynDOLOD");
    const QString other   = root + QStringLiteral("/b/DynDOLOD"); // ran, other Data
    const QString thisOne = root + QStringLiteral("/c/DynDOLOD"); // ran for this Data, older
    makeDynDOLOD(bare);
    makeDynDOLOD(other, root + QStringLiteral("/elsewhere/Data"), true, false, newer);
    makeDynDOLOD(thisOne, data, true, false, older);
    {
        const tool_locate::Candidate c = tool_locate::find(dyndolodRequest(
            {root + QStringLiteral("/a"), root + QStringLiteral("/b"), root + QStringLiteral("/c")},
            data));
        check("the folder whose log names this Data wins, newer logs or not", c.dir == thisOne,
              c.dir, thisOne);
        check("tier 3, firm, and the others listed best first",
              c.tier == 3 && c.firm() && c.alternatives == QStringList{other, bare},
              c.alternatives.join(','));
        check("the log's Data and Output paths come back in Linux form",
              c.log.present && c.log.dataDir == data &&
                  c.log.outputDir == QStringLiteral("/mnt/x/mods/DynDOLOD_Output"),
              c.log.dataDir + QLatin1Char(' ') + c.log.outputDir);
        check("the evidence names the output",
              c.evidence.contains(QStringLiteral("DynDOLOD_Output")), c.evidence);
    }
    {
        const tool_locate::Candidate c = tool_locate::find(
            dyndolodRequest({root + QStringLiteral("/a"), root + QStringLiteral("/b")}, data));
        check("without a confirming log, the one that ran for the game: tier 2",
              c.dir == other && c.tier == 2 && c.firm(), c.dir);
    }
    {
        // Two bare folders: a suggestion, not a fact.
        const QString bare2 = root + QStringLiteral("/d/DynDOLOD");
        makeDynDOLOD(bare2);
        const tool_locate::Candidate c = tool_locate::find(
            dyndolodRequest({root + QStringLiteral("/a"), root + QStringLiteral("/d")}, data));
        check("two folders with exes and no log: tier 1, not firm",
              c.tier == 1 && !c.firm() && c.alternatives.size() == 1,
              c.dir + QLatin1Char(' ') + c.alternatives.join(','));
    }
    {
        // 2.x beside 3.x, neither has run: the 3.x marker decides.
        const QString old2 = root + QStringLiteral("/e/DynDOLOD");
        const QString new3 = root + QStringLiteral("/f/DynDOLOD");
        makeDynDOLOD(old2, {}, /*marker=*/false, /*oldNames=*/true);
        makeDynDOLOD(new3, {}, /*marker=*/true);
        const tool_locate::Candidate c = tool_locate::find(
            dyndolodRequest({root + QStringLiteral("/e"), root + QStringLiteral("/f")}, data));
        check("the 3.x folder outranks the 2.x one", c.dir == new3, c.dir, new3);
    }
    {
        // Sessions append: only the last one counts.
        const QString multi = root + QStringLiteral("/g/DynDOLOD");
        makeDynDOLOD(multi, data);
        {
            QFile f(multi + QStringLiteral("/Logs/DynDOLOD_SSE_log.txt"));
            if (f.open(QIODevice::Append))
                f.write("DynDOLOD starting session 2026-12-17\r\n"
                        "Using Skyrim Special Edition Data Path: Z:\\somewhere\\else\\Data\\\r\n");
        }
        const tool_locate::LogFacts facts =
            tool_locate::logFacts(multi, QStringLiteral("Logs/DynDOLOD_SSE_log.txt"));
        check("the last session's Data path is the one read",
              facts.present && facts.dataDir == QStringLiteral("/somewhere/else/Data"),
              facts.dataDir);
        check("no log: not present",
              !tool_locate::logFacts(bare, QStringLiteral("Logs/DynDOLOD_SSE_log.txt")).present);
    }
}

void testXEdit()
{
    std::cout << "\n[tool_locate: xEdit from the prefix's registry, else by its log]\n";
    QTemporaryDir tmp;
    const QString root  = QFileInfo(tmp.path()).canonicalFilePath();
    const QString plain = root + QStringLiteral("/tools/xEdit");
    const QString used  = root + QStringLiteral("/tools/xEdit404");
    writeFile(plain + QStringLiteral("/xTESEdit.exe"), QStringLiteral("MZ"));
    writeFile(used + QStringLiteral("/xTESEdit.exe"), QStringLiteral("MZ"));
    writeFile(used + QStringLiteral("/SSEEdit_log.txt"),
              QStringLiteral("SSEEdit 4.0.4 starting session\r\n"
                             "Using Skyrim Special Edition Data Path: Z:\\g\\Data\\\r\n"));
    const QStringList exes = {QStringLiteral("xTESEdit.exe"), QStringLiteral("SSEEdit.exe"),
                              QStringLiteral("xTESEdit64.exe")};

    // Wine's spelling: doubled backslashes, the command with its "%1".
    QString win = used;
    win.replace(QLatin1Char('/'), QStringLiteral("\\\\"));
    const QString reg = root + QStringLiteral("/pfx/user.reg");
    writeFile(reg, QStringLiteral("WINE REGISTRY Version 2\n\n"
                                  "[Software\\\\Classes\\\\SSEScript] 1766000000\n"
                                  "@=\"SSEEdit script\"\n\n"
                                  "[Software\\\\Classes\\\\SSEScript\\\\DefaultIcon] 1766000000\n"
                                  "@=\"Z:%1\\\\xTESEdit.exe\"\n\n"
                                  "[Software\\\\Classes\\\\SSEScript\\\\shell\\\\open\\\\command] 1766000000\n"
                                  "@=\"Z:%1\\\\xTESEdit.exe \\\"%2\\\"\"\n")
                       .arg(win, QStringLiteral("%1")));
    check("the registry names the folder", tool_locate::fromRegistry(reg, exes) == used,
          tool_locate::fromRegistry(reg, exes), used);
    check("an exe that is not asked for is ignored",
          tool_locate::fromRegistry(reg, {QStringLiteral("xFOEdit.exe")}).isEmpty());
    const QString gone = root + QStringLiteral("/pfx/gone.reg");
    writeFile(gone, QStringLiteral("@=\"Z:\\\\nowhere\\\\xTESEdit.exe\"\n"));
    check("a registry entry for an exe that is gone is ignored",
          tool_locate::fromRegistry(gone, exes).isEmpty());
    check("no registry file: nothing",
          tool_locate::fromRegistry(root + QStringLiteral("/none.reg"), exes).isEmpty());

    tool_locate::Request r;
    r.key           = QStringLiteral("xedit");
    r.exeCandidates = exes;
    r.logRelPath    = QStringLiteral("SSEEdit_log.txt");
    r.gameTag       = QStringLiteral("SSE");
    r.dataDir       = root + QStringLiteral("/other/Data");
    r.roots         = {root + QStringLiteral("/tools")};
    r.registryFile  = reg;
    {
        const tool_locate::Candidate c = tool_locate::find(r);
        check("the registry's folder wins at tier 3, the other listed",
              c.dir == used && c.tier == 3 && c.fromRegistry &&
                  c.alternatives == QStringList{plain},
              c.dir + QLatin1Char(' ') + QString::number(c.tier));
        check("and says so", c.evidence.contains(QStringLiteral("prefix")), c.evidence);
    }
    r.registryFile.clear();
    {
        const tool_locate::Candidate c = tool_locate::find(r);
        check("without the registry, the folder with a log for the game: tier 2",
              c.dir == used && c.tier == 2 && c.firm(), c.dir);
    }
    r.dataDir = QStringLiteral("/g/Data");
    {
        const tool_locate::Candidate c = tool_locate::find(r);
        check("a log naming this Data folder confirms it", c.dir == used && c.tier == 3,
              QString::number(c.tier));
    }
}

void testDefaultRoots()
{
    std::cout << "\n[tool_locate: the usual places]\n";
    QTemporaryDir tmp;
    const QString root = QFileInfo(tmp.path()).canonicalFilePath();
    const QString mods = root + QStringLiteral("/library/mods");
    const QString game = root + QStringLiteral("/SteamLibrary/steamapps/common/Skyrim");
    QDir().mkpath(mods);
    QDir().mkpath(game + QStringLiteral("/tools"));
    QDir().mkpath(root + QStringLiteral("/dl/DynDOLOD/DynDOLOD_Output"));
    const tool_locate::Roots roots = tool_locate::defaultRoots(
        mods, game,
        {root + QStringLiteral("/dl/DynDOLOD/DynDOLOD_Output"),
         root + QStringLiteral("/dl/DynDOLOD/missing_Output"), mods + QStringLiteral("/Some Mod")});
    check("the library and its parent are shallow roots",
          roots.shallow.contains(mods) && roots.shallow.contains(root + QStringLiteral("/library")));
    check("the game folder and its tools folder, however spelt, too",
          roots.shallow.contains(game) && roots.shallow.contains(game + QStringLiteral("/tools")));
    check("the parent of an existing *_Output row, not of a missing one",
          roots.shallow.contains(root + QStringLiteral("/dl/DynDOLOD")) &&
              !roots.shallow.contains(root + QStringLiteral("/dl/DynDOLOD/missing")),
          roots.shallow.join(','));
    const QStringList all = roots.deep + roots.shallow;
    check("home is a deep root, nothing twice",
          roots.deep.contains(QDir::cleanPath(QDir::homePath())) &&
              QSet<QString>(all.begin(), all.end()).size() == all.size());
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testBoundedSearch();
    testRanking();
    testXEdit();
    testDefaultRoots();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
