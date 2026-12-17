// The one pinned download and its unpack: xEdit 4.0.4 from GitHub, the build
// that cleans under Wine 11.

#include "tool_fetch.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QProcess>
#include <QTemporaryDir>
#include <QUrl>

#include <iostream>

#include "test_harness.h"

namespace {

void writeFile(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(bytes);
}

// Spin the event loop until `done` or the time is up.
bool waitFor(const std::function<bool()> &done, int ms = 8000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    return done();
}

void testPinnedRelease()
{
    std::cout << "\n[tool_fetch: the pinned xEdit release]\n";
    const tool_fetch::Release &r = tool_fetch::xEdit404();
    check("the 4.0.4 asset, by tag and name",
          r.tag == QStringLiteral("xedit-4.0.4") &&
              r.assetName == QStringLiteral("xEdit.4.0.4.7z"));
    check("its URL is the GitHub release download",
          r.url.startsWith(QStringLiteral(
              "https://github.com/TES5Edit/TES5Edit/releases/download/xedit-4.0.4/")));
    check("its size is pinned", r.size == 14994346);
    check("and its SHA-256",
          r.sha256 ==
              QStringLiteral(
                  "92481f53921ae58c9bea4eefa6e75869ce68215f3c78be22bd505db26f545ea0"));
    check("it unpacks into a folder of its own",
          r.folderName == QStringLiteral("xEdit 4.0.4"));
    check("the tools root is under the user state",
          tool_fetch::defaultToolsRoot().endsWith(QStringLiteral("/tools")));
}

void testDownload()
{
    std::cout << "\n[tool_fetch: a download, checked by size]\n";
    QTemporaryDir    tmp;
    const QByteArray payload(10000, 'x');
    writeFile(tmp.filePath(QStringLiteral("asset.7z")), payload);
    QNetworkAccessManager nam;
    QObject               context;

    tool_fetch::Release r;
    r.url  = QUrl::fromLocalFile(tmp.filePath(QStringLiteral("asset.7z"))).toString();
    r.size = payload.size();
    bool    finished = false, ok = false;
    QString error;
    qint64  lastReceived = 0;
    tool_fetch::download(
        nam, r, tmp.filePath(QStringLiteral("downloads/asset.7z")), &context,
        [&](qint64 received, qint64) { lastReceived = received; },
        [&](bool good, const QString &why) {
            finished = true;
            ok       = good;
            error    = why;
        });
    check("the download finished", waitFor([&] { return finished; }));
    check("and succeeded with the pinned size", ok, error);
    check("progress was reported", lastReceived == payload.size(),
          QString::number(lastReceived));
    QFile got(tmp.filePath(QStringLiteral("downloads/asset.7z")));
    check("the file is the payload",
          got.open(QIODevice::ReadOnly) && got.readAll() == payload);

    r.size = payload.size();

    r.sha256 = QStringLiteral("00");

    finished = false;

    tool_fetch::download(nam, r, tmp.filePath(QStringLiteral("downloads/badhash.7z")),
                         &context, {},

                         [&](bool good, const QString &why) {
                             finished = true;
                             ok       = good;
                             error    = why;
                         });

    check("a hash that does not match fails",
          waitFor([&] { return finished; }) && !ok &&
              error.contains(QStringLiteral("SHA-256")),
          error);

    r.sha256 = QString::fromLatin1(
        QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());

    finished = false;

    tool_fetch::download(nam, r, tmp.filePath(QStringLiteral("downloads/goodhash.7z")),
                         &context, {},

                         [&](bool good, const QString &why) {
                             finished = true;
                             ok       = good;
                             error    = why;
                         });

    check("the right hash passes", waitFor([&] { return finished; }) && ok, error);

    r.sha256.clear();

    r.size   = payload.size() + 1;
    finished = false;
    tool_fetch::download(nam, r, tmp.filePath(QStringLiteral("downloads/wrong.7z")),
                         &context, {}, [&](bool good, const QString &why) {
                             finished = true;
                             ok       = good;
                             error    = why;
                         });
    check("a size that does not match fails", waitFor([&] { return finished; }) && !ok,
          error);
    check("and leaves no file behind",
          !QFileInfo::exists(tmp.filePath(QStringLiteral("downloads/wrong.7z"))));

    r.url    = QUrl::fromLocalFile(tmp.filePath(QStringLiteral("missing.7z"))).toString();
    r.size   = 0;
    finished = false;
    tool_fetch::download(nam, r, tmp.filePath(QStringLiteral("downloads/missing.7z")),
                         &context, {}, [&](bool good, const QString &why) {
                             finished = true;
                             ok       = good;
                             error    = why;
                         });
    check("a missing source fails with a reason",
          waitFor([&] { return finished; }) && !ok && !error.isEmpty(), error);
}

void testExtract()
{
    std::cout << "\n[tool_fetch: unpacking with 7z]\n";
    if (QProcess::execute(QStringLiteral("7z"), {QStringLiteral("--help")}) < 0) {
        std::cout << "  - 7z is not installed here: the unpack case is skipped\n";
        return;
    }
    QTemporaryDir tmp;
    writeFile(tmp.filePath(QStringLiteral("src/xTESEdit.exe")), "MZ");
    writeFile(tmp.filePath(QStringLiteral("src/Edit Scripts/a.pas")), "x");
    QProcess::execute(QStringLiteral("7z"),
                      {QStringLiteral("a"), tmp.filePath(QStringLiteral("xEdit.7z")),
                       tmp.filePath(QStringLiteral("src/xTESEdit.exe")),
                       tmp.filePath(QStringLiteral("src/Edit Scripts"))});
    QString    error;
    const bool ok = tool_fetch::extract7z(tmp.filePath(QStringLiteral("xEdit.7z")),
                                          tmp.filePath(QStringLiteral("out")), &error);
    check("the archive unpacks", ok, error);
    check("into the folder asked for",
          QFileInfo::exists(tmp.filePath(QStringLiteral("out/xTESEdit.exe"))) &&
              QFileInfo::exists(tmp.filePath(QStringLiteral("out/Edit Scripts/a.pas"))));
    check("a missing archive fails with a reason",
          !tool_fetch::extract7z(tmp.filePath(QStringLiteral("none.7z")),
                                 tmp.filePath(QStringLiteral("out2")), &error) &&
              !error.isEmpty(),
          error);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testPinnedRelease();
    testDownload();
    testExtract();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
