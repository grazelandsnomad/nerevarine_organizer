// test_ini_doc - that the preserving INI editor really preserves. The case that
// matters is line endings: Bethesda writes CRLF, and a save() that emitted bare
// newlines rewrote all 190 lines of a SkyrimPrefs.ini to change one value, which
// reads as a whole-file edit and syncs as a spurious revision.
//
// Also covers the keys QSettings::IniFormat cannot handle, which is why this
// struct exists at all: "bFull Screen" has a space in it.

#include "ini_doc.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QString>
#include <QUuid>

#include <iostream>

#include "test_harness.h"

namespace {

QString tempPath()
{
    return QDir::temp().filePath(QStringLiteral("ini_doc_%1.ini")
                                     .arg(QUuid::createUuid().toString(QUuid::Id128).left(8)));
}

bool writeRaw(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    return f.write(bytes) == bytes.size();
}

QByteArray readRaw(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}

QByteArray crlfSample()
{
    return QByteArray("[Display]\r\n"
                      "bFull Screen=0\r\n"
                      "bBorderless=1\r\n"
                      "iSize H=1080\r\n"
                      "iSize W=1920\r\n");
}

void testCrlfRoundTrips()
{
    std::cout << "CRLF round-trip\n";

    const QString path = tempPath();
    check("sample written", writeRaw(path, crlfSample()));

    IniDoc doc;
    check("loads", doc.load(path));
    check("the ending was detected as CRLF", doc.eol == QLatin1String("\r\n"),
          doc.eol == QLatin1String("\n") ? QStringLiteral("LF") : QStringLiteral("other"));

    check("saves", doc.save(path));
    const QByteArray after = readRaw(path);
    // Byte-identical: an untouched save must be a no-op, not a reformat.
    check("an untouched save changes nothing", after == crlfSample(),
          QString::number(after.size()), QString::number(crlfSample().size()));
    check("still 5 CRLF and no bare LF",
          after.count("\r\n") == 5 && after.count('\n') == after.count("\r\n"),
          QStringLiteral("crlf=%1 lf=%2")
              .arg(after.count("\r\n"))
              .arg(after.count('\n') - after.count("\r\n")));

    QFile::remove(path);
}

void testEditingKeepsEveryOtherLineByte()
{
    std::cout << "editing one value\n";

    const QString path = tempPath();
    writeRaw(path, crlfSample());

    IniDoc doc;
    doc.load(path);
    doc.set(QStringLiteral("Display"), QStringLiteral("iSize W"), QStringLiteral("2560"));
    doc.set(QStringLiteral("Display"), QStringLiteral("iSize H"), QStringLiteral("1440"));
    doc.set(QStringLiteral("Display"), QStringLiteral("bFull Screen"), QStringLiteral("1"));
    doc.set(QStringLiteral("Display"), QStringLiteral("bBorderless"), QStringLiteral("0"));
    check("saves", doc.save(path));

    const QByteArray after = readRaw(path);
    const QByteArray want  = QByteArray("[Display]\r\n"
                                        "bFull Screen=1\r\n"
                                        "bBorderless=0\r\n"
                                        "iSize H=1440\r\n"
                                        "iSize W=2560\r\n");
    check("values changed, order and endings did not", after == want,
          QString::fromUtf8(after), QString::fromUtf8(want));

    QFile::remove(path);
}

void testLfStaysLf()
{
    std::cout << "LF files stay LF\n";

    const QString    path = tempPath();
    const QByteArray lf   = QByteArray("[General]\nsFoo=bar\n");
    writeRaw(path, lf);

    IniDoc doc;
    doc.load(path);
    check("the ending was detected as LF", doc.eol == QLatin1String("\n"), doc.eol);
    doc.save(path);
    check("no CR was introduced", readRaw(path) == lf, QString::fromUtf8(readRaw(path)));

    QFile::remove(path);
}

void testSpaceContainingKeysAreFound()
{
    std::cout << "keys with spaces\n";

    const QString path = tempPath();
    writeRaw(path, crlfSample());

    IniDoc doc;
    doc.load(path);
    // The whole reason this is not QSettings::IniFormat.
    check("bFull Screen reads back",
          doc.get(QStringLiteral("Display"), QStringLiteral("bFull Screen"))
              == QLatin1String("0"));
    check("section lookup is case-insensitive",
          doc.get(QStringLiteral("display"), QStringLiteral("iSize W"))
              == QLatin1String("1920"));
    check("a missing key is empty",
          doc.get(QStringLiteral("Display"), QStringLiteral("bNope")).isEmpty());

    QFile::remove(path);
}

void testRepeatedSavesDoNotGrowTheFile()
{
    std::cout << "repeated saves\n";

    const QString path = tempPath();
    writeRaw(path, crlfSample());

    for (int i = 0; i < 3; ++i) {
        IniDoc doc;
        doc.load(path);
        doc.save(path);
    }
    // A trailing terminator splitting into a phantom empty line would add one
    // blank line per round-trip.
    check("size is stable across three round-trips", readRaw(path) == crlfSample(),
          QString::number(readRaw(path).size()), QString::number(crlfSample().size()));

    QFile::remove(path);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    testCrlfRoundTrips();
    testEditingKeepsEveryOtherLineByte();
    testLfStaysLf();
    testSpaceContainingKeysAreFound();
    testRepeatedSavesDoNotGrowTheFile();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
