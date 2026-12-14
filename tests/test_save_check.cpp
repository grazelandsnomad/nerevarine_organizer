#include "save_check.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

using namespace save_check;

namespace {

void put16(QByteArray &b, quint16 v) { b.append(char(v & 0xff)); b.append(char(v >> 8)); }
void put32(QByteArray &b, quint32 v)
{
    for (int i = 0; i < 4; ++i) b.append(char((v >> (8 * i)) & 0xff));
}
void putStr(QByteArray &b, const QByteArray &s)
{
    put16(b, quint16(s.size()));
    b.append(s);
}

// A save as the engine writes one, minus the 24 MB of change forms nothing
// here reads. compressionType 0, which the reader has to support anyway and
// which keeps the fixture readable.
QByteArray makeSave(const QByteArray &who, int level, const QByteArray &where,
                    const QList<QByteArray> &full, const QList<QByteArray> &light,
                    Compression how = Compression::None)
{
    QByteArray header;
    put32(header, 12);              // version
    put32(header, 53);              // save number
    putStr(header, who);
    put32(header, quint32(level));
    putStr(header, where);
    putStr(header, "017.22.44");    // in-game date
    putStr(header, "NordRace");
    put16(header, 0);               // sex
    put32(header, 0); put32(header, 0);              // exp
    for (int i = 0; i < 8; ++i) header.append('\0'); // filetime
    put32(header, 4); put32(header, 2);              // a 4x2 screenshot
    put16(header, quint16(how));

    QByteArray body;
    body.append(char(78));          // form version
    put32(body, 0);                 // plugin info size, which the counts give
    body.append(char(full.size()));
    for (const QByteArray &p : full) putStr(body, p);
    put16(body, quint16(light.size()));
    for (const QByteArray &p : light) putStr(body, p);

    QByteArray out = QByteArrayLiteral("TESV_SAVEGAME");
    put32(out, quint32(header.size()));
    out.append(header);
    out.append(QByteArray(4 * 2 * 4, '\x7f'));       // the screenshot
    out.append(body);
    return out;
}

void testLz4Decoder()
{
    std::cout << "\n[save: the LZ4 block decoder]\n";

    // Literals only: one token with a length in the high nibble, then bytes.
    QByteArray lit;
    lit.append(char(5 << 4));
    lit.append("hello");
    check("a literal-only block comes back verbatim",
          lz4Decode(lit, 100) == QByteArray("hello"), lz4Decode(lit, 100));

    // A match that overlaps what it is copying from. Offset 1, length 4, after
    // one literal "a": the engine writes a run of five a's this way, and a
    // block copy would read uninitialised bytes instead of the ones this very
    // loop is appending.
    QByteArray run;
    run.append(char((1 << 4) | 0));  // 1 literal, match length 4 + 0
    run.append('a');
    put16(run, 1);                   // offset 1 - back one byte
    check("an overlapping match expands into a run",
          lz4Decode(run, 100) == QByteArray("aaaaa"), lz4Decode(run, 100));

    check("it stops once the caller has enough",
          lz4Decode(run, 3).size() <= 5 && lz4Decode(run, 3).startsWith("aaa"),
          lz4Decode(run, 3));
    check("a truncated block is an answer, not a crash",
          lz4Decode(QByteArray(1, char(9 << 4)), 100) == QByteArray());
    check("empty in, empty out", lz4Decode({}, 100).isEmpty());
}

void testReadsHeaderAndPlugins()
{
    std::cout << "\n[save: the header and the plugin table]\n";

    const QByteArray img = makeSave("Siegfried", 28, "Moorside Inn",
                                    { "Skyrim.esm", "Update.esm", "Mine.esp" },
                                    { "Light1.esl", "Light2.esl" });
    const Save s = read(img, QStringLiteral("Save53.ess"));

    check("it reads as a save", s.valid);
    check("character", s.character == QLatin1String("Siegfried"), s.character);
    check("level", s.level == 28, QString::number(s.level));
    check("location", s.location == QLatin1String("Moorside Inn"), s.location);
    check("file name is carried for the message",
          s.file == QLatin1String("Save53.ess"), s.file);
    check("full plugins then light ones, in order",
          s.plugins == QStringList({ "Skyrim.esm", "Update.esm", "Mine.esp",
                                     "Light1.esl", "Light2.esl" }),
          s.plugins.join(','));

    check("something that is not a save is not read",
          !read(QByteArrayLiteral("not a save at all"), {}).valid);
    check("a truncated save is not read",
          !read(img.left(40), {}).valid);
    // Skyrim SE writes 0 or 2. A zlib body would have to be inflated to be
    // read, and inventing a plugin list is worse than saying nothing: the
    // whole verdict rests on that list being real.
    check("a compression this cannot read is refused, not guessed at",
          !read(makeSave("Siegfried", 28, "Moorside Inn", { "Skyrim.esm" }, {},
                         Compression::Zlib), {}).valid);
    check("a save naming no plugins at all is not trusted either",
          !read(makeSave("X", 1, "Y", {}, {}), {}).valid);
}

void testDiffAgainstLoadOrder()
{
    std::cout << "\n[save: what it needs against what will load]\n";

    const Save s = read(makeSave("Siegfried", 28, "Moorside Inn",
                                 { "Skyrim.esm", "Dawnguard.esm", "Gone.esp",
                                   "Kept.esp" },
                                 { "AlsoGone.esl" }), {});
    check("the fixture reads", s.valid);

    const QStringList order{ "Kept.esp" };
    const Findings f = evaluate(s, order);
    check("counts everything the save names", f.needed == 5,
          QString::number(f.needed));
    check("reports only what will not load",
          f.missing == QStringList({ "Gone.esp", "AlsoGone.esl" }),
          f.missing.join(','));
    check("the implicit masters are never reported missing",
          !f.missing.contains(QStringLiteral("Skyrim.esm"))
              && !f.missing.contains(QStringLiteral("Dawnguard.esm")));
    check("and it is not empty when something is gone", !f.empty());

    const Findings whole = evaluate(s, { "Gone.esp", "Kept.esp", "AlsoGone.esl" });
    check("with everything present there is nothing to say", whole.empty());

    const Findings cased = evaluate(s, { "gone.ESP", "kept.esp", "alsogone.esl" });
    check("matched without case, as Windows would", cased.empty(),
          cased.missing.join(','));

    check("no save means nothing to report", evaluate({}, {}).empty());
}

void testNewestAndCreationClub()
{
    std::cout << "\n[save: picking the newest, and the game's own list]\n";

    QTemporaryDir tmp;
    const QString saves = tmp.filePath(QStringLiteral("Saves"));
    QDir().mkpath(saves);
    check("an empty folder is not a problem to report",
          !readNewest(saves).valid);

    const auto write = [&](const QString &name, const QByteArray &data) {
        QFile f(saves + QLatin1Char('/') + name);
        if (f.open(QIODevice::WriteOnly)) { f.write(data); f.close(); }
    };
    write(QStringLiteral("Save1.ess"), makeSave("Older", 5, "Riverwood",
                                                { "Skyrim.esm" }, {}));
    // Spelled out rather than relying on write order: the rule is the file's
    // own time, and the test should say so.
    QFile older(saves + QStringLiteral("/Save1.ess"));
    write(QStringLiteral("Save2.ess"), makeSave("Newer", 42, "Whiterun",
                                                { "Skyrim.esm" }, {}));
    QFile newer(saves + QStringLiteral("/Save2.ess"));
    check("the older save opens for a time change", older.open(QIODevice::ReadWrite));
    older.setFileTime(QDateTime::currentDateTime().addDays(-2),
                      QFileDevice::FileModificationTime);
    older.close();

    const Save n = readNewest(saves);
    check("the newest by time is the one read",
          n.valid && n.character == QLatin1String("Newer"), n.character);
    check("and its time comes from the file", n.saved.isValid());

    // The Creation Club list the game loads whatever the manager wrote, CRLF
    // as the game writes it.
    const QString root = tmp.filePath(QStringLiteral("game"));
    QDir().mkpath(root);
    QFile ccc(root + QStringLiteral("/Skyrim.ccc"));
    check("the .ccc fixture opens", ccc.open(QIODevice::WriteOnly));
    ccc.write("ccBGSSSE001-Fish.esm\r\nccBGSSSE002-ExoticArrows.esl\r\n");
    ccc.close();
    const QStringList cc = creationClubPlugins(root);
    check("the .ccc is read, carriage returns and all",
          cc == QStringList({ "ccBGSSSE001-Fish.esm", "ccBGSSSE002-ExoticArrows.esl" }),
          cc.join('|'));
    check("a game folder without one yields nothing",
          creationClubPlugins(tmp.filePath(QStringLiteral("nowhere"))).isEmpty());

    // The bug this exists to prevent: Creation Club content is in no load
    // order file, so without it every save looks like it is missing Fishing.
    const Save s = read(makeSave("Siegfried", 28, "Moorside Inn",
                                 { "Skyrim.esm", "ccBGSSSE001-Fish.esm" }, {}), {});
    check("without the .ccc the CC plugin reads as missing",
          evaluate(s, {}).missing == QStringList({ "ccBGSSSE001-Fish.esm" }));
    check("with it folded in, there is nothing to report",
          evaluate(s, cc).empty());
}

void testActivePlugins()
{
    std::cout << "\n[save: the game's own plugin list]\n";

    QTemporaryDir tmp;
    const QString path = tmp.filePath(QStringLiteral("Plugins.txt"));
    QFile f(path);
    check("the fixture opens", f.open(QIODevice::WriteOnly));
    f.write("# comment\n*Active.esp\nInactive.esp\n\n*Light.esl\n");
    f.close();

    const QStringList got = activePlugins(path);
    check("asterisks come off and comments are skipped",
          got == QStringList({ "Active.esp", "Inactive.esp", "Light.esl" }),
          got.join('|'));
    check("a path that is not there is empty, not a fault",
          activePlugins(tmp.filePath(QStringLiteral("nope.txt"))).isEmpty());
    check("an empty path is empty", activePlugins({}).isEmpty());

    // The defect this exists to stop. A real profile had seven .esl files
    // active in the game's own list and absent from the managed order; four
    // were named by the save, so the warning claimed four mods were gone
    // while they sat in Data/ loading perfectly well.
    const Save s = read(makeSave("Siegfried", 28, "Moorside Inn",
                                 { "Skyrim.esm", "Managed.esp" },
                                 { "Untracked.esl" }), {});
    check("the managed order alone reports the untracked one missing",
          evaluate(s, { "Managed.esp" }).missing
              == QStringList({ "Untracked.esl" }));
    QFile g(tmp.filePath(QStringLiteral("P2.txt")));
    check("second fixture opens", g.open(QIODevice::WriteOnly));
    g.write("*Untracked.esl\n");
    g.close();
    const QStringList both =
        QStringList{ "Managed.esp" } + activePlugins(tmp.filePath(QStringLiteral("P2.txt")));
    check("with the game's own list unioned in, there is nothing to report",
          evaluate(s, both).empty(), evaluate(s, both).missing.join('|'));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    std::cout << "=== save_check tests ===\n";
    testLz4Decoder();
    testReadsHeaderAndPlugins();
    testDiffAgainstLoadOrder();
    testNewestAndCreationClub();
    testActivePlugins();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
