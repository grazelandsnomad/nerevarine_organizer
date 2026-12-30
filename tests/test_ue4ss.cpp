// UE4SS script mods: the folder they go in, and the file that makes them load.
//
// An Unreal game has two kinds of mod. A .pak needs no loader and the engine
// reads it; a SCRIPT mod is read by UE4SS, which loads only what mods.txt
// names. So a script mod placed perfectly and left out of that file does
// nothing at all - and "nothing at all, in silence" is the failure this whole
// module exists to prevent.
//
// Two halves are tested here: the parse-and-merge of mods.txt, which is pure,
// and withGenerated over a QTemporaryDir laid out like a real install.

#include "bethesda_deploy.h"
#include "ue4ss_mods.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

void writeFile(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(bytes);
}

QString readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

// What UE4SS's own installer leaves behind, near enough: its shipped mods,
// some switched off, with a comment and a blank line in it.
const char *const kShipped =
    "; UE4SS mods\r\n"
    "CheatManagerEnablerMod : 1\r\n"
    "ConsoleCommandsMod : 1\r\n"
    "ConsoleEnablerMod : 0\r\n"
    "BPModLoaderMod : 1\r\n"
    "\r\n";

void testParse()
{
    std::cout << "\n[mods.txt: a name and a flag, and everything else kept]\n";
    const QList<ue4ss::Entry> e = ue4ss::parseModsTxt(QString::fromLatin1(kShipped));
    // Six lines plus the empty one after the final newline, which is kept so
    // a rewrite ends the file the same way.
    check("every line comes back, comment and blank included", e.size() == 7,
          QString::number(e.size()));
    check("the comment is not read as a mod", e.value(0).name.isEmpty());
    check("a name and its flag are read", e.value(1).name == "CheatManagerEnablerMod"
              && e.value(1).enabled, e.value(1).name);
    check("and a 0 reads as switched off",
          e.value(3).name == "ConsoleEnablerMod" && !e.value(3).enabled);

    // Whitespace the file may or may not have. UE4SS writes " : ", but a
    // hand-edited file is a hand-edited file.
    const QList<ue4ss::Entry> loose =
        ue4ss::parseModsTxt(QStringLiteral("Tight:1\n  Spaced   :   0  \n"));
    check("no spaces around the colon still parses",
          loose.value(0).name == "Tight" && loose.value(0).enabled);
    check("and extra space is trimmed off both sides",
          loose.value(1).name == "Spaced" && !loose.value(1).enabled,
          loose.value(1).name);

    // Anything this does not understand is kept verbatim rather than guessed
    // at: rewriting the file must not be a way to lose what was in it.
    const QList<ue4ss::Entry> odd =
        ue4ss::parseModsTxt(QStringLiteral("Mod : 2\nNoColon\n: 1\n"));
    check("a flag that is neither 0 nor 1 is not a mod",
          odd.value(0).name.isEmpty() && odd.value(0).raw == "Mod : 2");
    check("a line with no colon is not a mod", odd.value(1).name.isEmpty());
    check("and a colon with no name is not either", odd.value(2).name.isEmpty());
}

void testMerge()
{
    std::cout << "\n[mods.txt: ours on, everybody else's left exactly alone]\n";
    const QList<ue4ss::Entry> shipped =
        ue4ss::parseModsTxt(QString::fromLatin1(kShipped));

    {
        const QStringList out = ue4ss::modsTxt(shipped, {"MyLuaMod", "Another"});
        check("UE4SS's own entries keep their names, flags and order",
              out.mid(0, 5)
                  == QStringList({"; UE4SS mods", "CheatManagerEnablerMod : 1",
                                  "ConsoleCommandsMod : 1", "ConsoleEnablerMod : 0",
                                  "BPModLoaderMod : 1"}),
              out.join(QLatin1Char('|')));
        check("and ours are appended, enabled, in list order",
              out.mid(5) == QStringList({"MyLuaMod : 1", "Another : 1"}),
              out.mid(5).join(QLatin1Char('|')));
        check("the file's trailing blank does not end up in the middle",
              !out.contains(QString()), out.join(QLatin1Char('|')));
    }
    {
        // One of ours the player had already switched OFF: we are deploying
        // it, so it goes on - but where it stands, because UE4SS reads the
        // file top to bottom and that position may have been chosen.
        QList<ue4ss::Entry> had = ue4ss::parseModsTxt(
            QStringLiteral("MyLuaMod : 0\nSomebodyElse : 1\n"));
        const QStringList out = ue4ss::modsTxt(had, {"MyLuaMod"});
        check("ours is switched on in place, not moved to the end",
              out == QStringList({"MyLuaMod : 1", "SomebodyElse : 1"}),
              out.join(QLatin1Char('|')));
    }
    {
        // The names are a Windows program's, and read as such.
        QList<ue4ss::Entry> had = ue4ss::parseModsTxt(QStringLiteral("myluamod : 0\n"));
        const QStringList out = ue4ss::modsTxt(had, {"MyLuaMod"});
        check("a differently-cased name is the same mod, named once",
              out == QStringList({"myluamod : 1"}), out.join(QLatin1Char('|')));
    }
    {
        check("no file yet: just ours",
              ue4ss::modsTxt({}, {"A", "B"}) == QStringList({"A : 1", "B : 1"}));
        check("and nothing at all is nothing", ue4ss::modsTxt({}, {}).isEmpty());
    }
}

// A deploy's worth: sources aimed where the routes aim them, an install with
// UE4SS's own file in it, and the generated mods.txt that comes out.
void testWithGenerated()
{
    std::cout << "\n[withGenerated: the file is written from where the mods landed]\n";
    const QString mods = QStringLiteral("Alabama/Binaries/Win64/ue4ss/Mods");
    QTemporaryDir tmp;
    const QString root    = tmp.filePath("game");
    const QString staging = tmp.filePath("staging");
    writeFile(root + "/" + mods + "/mods.txt", kShipped);

    QList<bethesda_deploy::DeploySource> sources{
        // Two script mods, and one of them with a source below its own folder
        // - which is how a mod shipping several files arrives.
        {"Nude Mod", "/x/NudeMod", {}, {}, mods + "/NudeMod"},
        {"Nude Mod", "/x/NudeMod/Scripts", {}, {}, mods + "/NudeMod/Scripts"},
        {"Camera", "/x/Camera", {}, {}, mods + "/FreeCam"},
        // And a pak mod of the same list, which is none of this module's
        // business and must not reach the file.
        {"Textures", "/x/Tex", {}, {}, "Alabama/Content/Paks/~mods"},
    };

    const ue4ss::Generated gen =
        ue4ss::withGenerated(sources, mods, root, staging, QStringLiteral("Generated"));
    check("the two script mods were recognised, the pak mod was not",
          gen.named == 2 && gen.modsFor == QStringList({"NudeMod", "FreeCam"}),
          gen.modsFor.join(QLatin1Char(',')));
    check("the four entries already in the file are counted as kept",
          gen.kept == 4, QString::number(gen.kept));
    check("a source for the generated file was added, aimed at the Mods folder",
          gen.sources.size() == sources.size() + 1
              && gen.sources.last().destSubdir == mods
              && gen.sources.last().onlyFiles == QStringList({"mods.txt"}),
          gen.sources.last().destSubdir);

    const QString written = readFile(staging + "/mods.txt");
    check("it is CRLF, as the file UE4SS writes is, and not doubled",
          written.contains(QStringLiteral("\r\n")) && !written.contains("\n\r")
              && !written.contains(QStringLiteral("\r\r")),
          QString::number(written.size()));
    const QStringList lines =
        written.split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
    check("UE4SS's own mods are all still there, one of them still off",
          lines.contains(QStringLiteral("ConsoleEnablerMod : 0"))
              && lines.contains(QStringLiteral("BPModLoaderMod : 1")),
          lines.join(QLatin1Char('|')));
    check("and ours are named and enabled",
          lines.contains(QStringLiteral("NudeMod : 1"))
              && lines.contains(QStringLiteral("FreeCam : 1")),
          lines.join(QLatin1Char('|')));
    check("the pak mod is not in the file",
          !written.contains(QStringLiteral("Textures")));

    // A list of pak mods only: nothing to say, and the player's file is not
    // rewritten for the sake of it.
    {
        QTemporaryDir t2;
        const QList<bethesda_deploy::DeploySource> paks{
            {"Textures", "/x/Tex", {}, {}, "Alabama/Content/Paks/~mods"}};
        const ue4ss::Generated none = ue4ss::withGenerated(
            paks, mods, t2.filePath("game"), t2.filePath("staging"), "Generated");
        check("no script mod means no file and no extra source",
              none.named == 0 && none.sources.size() == paks.size()
                  && !QFileInfo::exists(t2.filePath("staging/mods.txt")));
    }
    // A game with no mods.txt yet - UE4SS freshly installed, or not at all.
    {
        QTemporaryDir t3;
        const QList<bethesda_deploy::DeploySource> one{
            {"Mod", "/x/M", {}, {}, mods + "/MyMod"}};
        const ue4ss::Generated fresh = ue4ss::withGenerated(
            one, mods, t3.filePath("game"), t3.filePath("staging"), "Generated");
        check("with no file there, ours is the whole of it",
              fresh.named == 1 && fresh.kept == 0
                  && readFile(t3.filePath("staging/mods.txt"))
                         == QStringLiteral("MyMod : 1\r\n"),
              readFile(t3.filePath("staging/mods.txt")));
    }
    // A game whose adapter names no folder: this must not fire at all.
    {
        QTemporaryDir t4;
        const QList<bethesda_deploy::DeploySource> one{
            {"Mod", "/x/M", {}, {}, "Data"}};
        const ue4ss::Generated off = ue4ss::withGenerated(
            one, QString(), t4.filePath("game"), t4.filePath("staging"), "Generated");
        check("no Mods folder declared, nothing generated",
              off.named == 0 && off.sources.size() == 1);
    }
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    std::cout << "=== UE4SS script mods ===\n";
    testParse();
    testMerge();
    testWithGenerated();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
