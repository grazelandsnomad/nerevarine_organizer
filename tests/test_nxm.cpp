// NXM/NXMS URL handling + Nexus reachability. nxms:// is the SSL/CDN variant;
// dropping it causes "Unknown protocol: nxms" in KDE.

#include "nexusclient.h"
#include "nxmurl.h"
#include "game_match.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QHostInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPair>
#include <memory>
#include <QEventLoop>
#include <QUrl>
#include <QUrlQuery>
#include <iostream>

#include "test_harness.h"

static void testNxmUrlParsing()
{
    std::cout << "\n[nxm:// URL parsing]\n";

    auto r = parseNxmUrl("nxm://morrowind/mods/42/files/100?key=abc&expires=9999");
    check("scheme accepted",    r.has_value());
    check("game extracted",     r && r->game    == "morrowind");
    check("modId extracted",    r && r->modId   == 42);
    check("fileId extracted",   r && r->fileId  == 100);
    check("key extracted",      r && r->key     == "abc");
    check("expires extracted",  r && r->expires == "9999");
}

// Nexus file ids are nearing INT_MAX and will pass it. Read through toInt()
// a larger one comes back clamped or zero, and the download then asks the API
// for a file nobody has - so the id is a qint64 from the URL to the request.
static void testLargeFileIdSurvives()
{
    std::cout << "\n[a file id past INT_MAX is not clamped]\n";
    const qint64 big = 3'000'000'000LL;            // > INT_MAX (2,147,483,647)
    auto r = parseNxmUrl(QStringLiteral("nxm://skyrimspecialedition/mods/42/files/%1")
                             .arg(big));
    check("parsed", r.has_value());
    check("the id comes back whole", r && r->fileId == big,
          r ? QString::number(r->fileId) : QStringLiteral("no parse"));
    // The same number through the files.json parser, where it arrives as a
    // JSON double: toInt() on that clamps silently, toDouble() does not.
    const QByteArray json = QStringLiteral(R"({
        "files": [ { "file_id": %1, "name": "Big", "category_name": "MAIN" } ]
    })").arg(big).toUtf8();
    const auto files = NexusClient::parseFilesList(json);
    check("and whole again out of files.json",
          files && files->size() == 1 && files->first().fileId == big,
          files && !files->isEmpty() ? QString::number(files->first().fileId)
                                     : QStringLiteral("no parse"));
}

static void testNxmsUrlParsing()
{
    std::cout << "\n[nxms:// URL parsing]\n";

    auto r = parseNxmUrl("nxms://morrowind/mods/42/files/100?key=xyz&expires=8888");
    check("nxms:// scheme accepted",   r.has_value());
    check("nxms:// game extracted",    r && r->game    == "morrowind");
    check("nxms:// modId extracted",   r && r->modId   == 42);
    check("nxms:// fileId extracted",  r && r->fileId  == 100);
    check("nxms:// key extracted",     r && r->key     == "xyz");
    check("nxms:// expires extracted", r && r->expires == "8888");
}

// Which arguments count as a protocol URL. The registration writes an
// nxms.protocol and an x-scheme-handler/nxms association, and parseNxmUrl
// accepts nxms - but the scan in main() tested only "nxm://", so a real
// nxms:// link was dropped silently and the click just opened a window.
// Declared in mainwindow_internal.h, which is for the mainwindow_*.cpp TUs
// only - so it is spelled out here rather than including that header. Defined
// in mainwindow.cpp, which every test links through nerevarine_core.
QString desktopExecQuote(const QString &path);

// How the nxm handler's program path is written into the .desktop and
// .protocol files it generates.
//
// The Desktop Entry spec makes space the argument separator, so a path with
// one in it must be double-quoted. An AppImage has no fixed home - it lives
// wherever the user dropped it - and a browser that has downloaded the file
// before names the next copy "NerevarineOrganizer-0.77-x86_64 (1).AppImage".
// Unquoted, KIO and GIO split that line at the space, the launch fails, and
// the "Mod Manager Download" click appears to do nothing whatsoever.
static void testDesktopExecQuoting()
{
    std::cout << "\n[Exec= quoting for the nxm handler]\n";

    // The common case must not change: rewriting every existing handler file
    // would cost one extra sycoca rebuild on upgrade for no gain.
    check("an ordinary path is left exactly as it is",
          desktopExecQuote("/usr/bin/nerevarine_organizer")
              == "/usr/bin/nerevarine_organizer");
    check("so is one in the user's home",
          desktopExecQuote("/home/u/.local/bin/nerevarine_organizer")
              == "/home/u/.local/bin/nerevarine_organizer");

    // The AppImage case that breaks today.
    check("a path with a space is quoted",
          desktopExecQuote("/home/u/Apps/Nerevarine Organizer.AppImage")
              == "\"/home/u/Apps/Nerevarine Organizer.AppImage\"",
          desktopExecQuote("/home/u/Apps/Nerevarine Organizer.AppImage"));
    check("including the browser's duplicate-download spelling",
          desktopExecQuote("/home/u/Downloads/NerevarineOrganizer-0.77-x86_64 (1).AppImage")
              == "\"/home/u/Downloads/NerevarineOrganizer-0.77-x86_64 (1).AppImage\"");

    // Inside the quotes the spec reserves four characters.
    check("a double quote is escaped",
          desktopExecQuote("/home/u/we\"ird/app") == "\"/home/u/we\\\"ird/app\"");
    check("a backslash is escaped",
          desktopExecQuote("/home/u/back\\slash app")
              == "\"/home/u/back\\\\slash app\"");
    check("a dollar is escaped, so $HOME is not expanded by the launcher",
          desktopExecQuote("/home/u/$HOME app") == "\"/home/u/\\$HOME app\"");
    check("a backtick is escaped",
          desktopExecQuote("/home/u/`cmd` app") == "\"/home/u/\\`cmd\\` app\"");

    // Shell metacharacters without a space still have to be quoted: KIO
    // splits a .protocol exec= with KShell, which honours all of them.
    check("a metacharacter alone still forces quoting",
          desktopExecQuote("/home/u/app;rm") == "\"/home/u/app;rm\"");
    check("an empty path stays empty", desktopExecQuote("").isEmpty());
}

static void testNxmUrlFromArgs()
{
    std::cout << "\n[picking the protocol URL out of argv]\n";

    const QString nxm  = "nxm://morrowind/mods/42/files/100?key=abc&expires=9999";
    const QString nxms = "nxms://morrowind/mods/42/files/100?key=abc&expires=9999";

    check("an nxm:// argument is found",
          nxmUrlFromArgs({"nerevarine_organizer", nxm}) == nxm);
    check("an nxms:// argument is found too",
          nxmUrlFromArgs({"nerevarine_organizer", nxms}) == nxms);
    check("the scheme match is case-insensitive",
          nxmUrlFromArgs({"app", "NXM://morrowind/mods/1/files/2"})
              == "NXM://morrowind/mods/1/files/2");
    check("argv[0] is never taken, even when it looks like one",
          nxmUrlFromArgs({nxm}).isEmpty());
    check("no arguments at all is empty", nxmUrlFromArgs({"app"}).isEmpty());
    check("an unrelated argument is ignored",
          nxmUrlFromArgs({"app", "--debug", "/tmp/file.7z"}).isEmpty());
    check("the first of several wins",
          nxmUrlFromArgs({"app", nxms, nxm}) == nxms);
    // The whole query has to survive: it carries key and expires, and the
    // signature is what lets a free account download at all.
    const auto parsed = parseNxmUrl(nxmUrlFromArgs({"app", nxms}));
    check("and what comes out still carries its signature",
          parsed && parsed->key == "abc" && parsed->expires == "9999");
}

// The handover between a second launch and the running instance.
//
// The receiver used to treat the FIRST readyRead as the whole message. A URL
// split across two writes lost its tail, and that loss is silent: the path
// comes before the query, so a truncated nxm:// URL still parses - just
// without `expires`. The download is then sent unsigned to the Premium-only
// endpoint, refused, and the user is told they need Nexus Premium for a link
// they got by clicking "Mod Manager Download".
static void testNxmHandoverSurvivesChunks()
{
    std::cout << "\n[a URL delivered in two chunks arrives whole]\n";

    const QString url = "nxm://skyrimspecialedition/mods/266/files/1234"
                        "?key=0123456789abcdef&expires=1799999999&user_id=42";
    const QByteArray bytes = url.toUtf8();

    QLocalServer::removeServer("nerevarine_nxm_chunk_test");
    QLocalServer server;
    check("the test server listens", server.listen("nerevarine_nxm_chunk_test"));

    QString   received;
    QEventLoop loop;
    QObject::connect(&server, &QLocalServer::newConnection, [&]() {
        QLocalSocket *conn = server.nextPendingConnection();
        if (!conn) return;
        // The same shape main() uses: accumulate, deliver on disconnect.
        auto state = std::make_shared<QPair<QByteArray, bool>>(QByteArray(), false);
        QObject::connect(conn, &QLocalSocket::readyRead, conn, [conn, state]() {
            state->first.append(conn->readAll());
        });
        QObject::connect(conn, &QLocalSocket::disconnected, conn, [&, conn, state]() {
            if (state->second) return;
            state->second = true;
            state->first.append(conn->readAll());
            received = QString::fromUtf8(state->first).trimmed();
            conn->deleteLater();
            loop.quit();
        });
    });

    QLocalSocket client;
    client.connectToServer("nerevarine_nxm_chunk_test");
    check("the client connects", client.waitForConnected(2000));

    // Split mid-query, which is the damaging place: everything before it
    // still parses, so the loss would not raise an error anywhere.
    const int cut = bytes.indexOf("&expires");
    check("the split lands inside the query", cut > 0);

    // Why this is worth a socket test at all: the first chunk on its own is
    // a VALID nxm:// URL. It names the right game, mod and file, and parses
    // without complaint - it has simply lost `expires`, and with it the
    // signature that lets a free account download. Nothing downstream can
    // tell that apart from "this account needs Premium", which is exactly
    // what the user was shown.
    {
        const auto truncated = parseNxmUrl(QString::fromUtf8(bytes.left(cut)));
        check("the first chunk alone still parses, which is why the loss was silent",
              truncated.has_value());
        check("but it has lost expires",
              truncated && truncated->expires.isEmpty());
        check("while naming the same file, so nothing looks wrong",
              truncated && truncated->modId == 266 && truncated->fileId == 1234);
    }

    client.write(bytes.left(cut));
    client.flush();
    client.waitForBytesWritten(2000);
    client.write(bytes.mid(cut));
    client.flush();
    client.waitForBytesWritten(2000);
    client.disconnectFromServer();

    QTimer::singleShot(3000, &loop, &QEventLoop::quit);
    loop.exec();

    check("the whole URL arrived", received == url, received);
    const auto parsed = parseNxmUrl(received);
    check("it parses", parsed.has_value());
    check("and expires survived the split - the part that used to be lost",
          parsed && parsed->expires == "1799999999", parsed ? parsed->expires : QString());
    check("as did the key",
          parsed && parsed->key == "0123456789abcdef");

    server.close();
    QLocalServer::removeServer("nerevarine_nxm_chunk_test");
}

static void testInvalidUrls()
{
    std::cout << "\n[invalid URL rejection]\n";

    auto https   = parseNxmUrl("https://www.nexusmods.com/morrowind/mods/42");
    auto empty   = parseNxmUrl("");
    auto badPath = parseNxmUrl("nxm://morrowind/bad/path");
    auto badMod  = parseNxmUrl("nxm://morrowind/mods/abc/files/100");
    auto badFile = parseNxmUrl("nxm://morrowind/mods/42/files/xyz");

    check("https:// rejected",       !https.has_value());
    check("https:// reason is invalid-scheme", !https && https.error() == "invalid-scheme");
    check("empty string rejected",   !empty.has_value());
    check("bad path rejected",       !badPath.has_value());
    check("bad path reason is invalid-path",  !badPath && badPath.error() == "invalid-path");
    check("non-numeric modId",       !badMod.has_value());
    check("non-numeric modId reason is invalid-ids",
          !badMod && badMod.error() == "invalid-ids");
    check("non-numeric fileId",      !badFile.has_value());
}

static void testNexusModUrlParsing()
{
    std::cout << "\n[nexus web mod-page URL parsing]\n";

    auto canonical = parseNexusModUrl("https://www.nexusmods.com/morrowind/mods/49042");
    check("plain web URL accepted",   canonical.has_value());
    check("web URL game extracted",       canonical && canonical->game  == "morrowind");
    check("web URL modId extracted",      canonical && canonical->modId == 49042);

    // trailing path/query/fragment after the id is fine
    auto tabbed = parseNexusModUrl("https://www.nexusmods.com/skyrimspecialedition/mods/266?tab=files");
    check("trailing ?tab=files accepted",  tabbed && tabbed->modId == 266);
    check("game with query still parsed",  tabbed && tabbed->game == "skyrimspecialedition");

    auto filesTail = parseNexusModUrl("https://www.nexusmods.com/morrowind/mods/42/files");
    check("trailing /files segment accepted", filesTail && filesTail->modId == 42);

    // slugs are case-insensitive, stored lowercase
    auto mixedCase = parseNexusModUrl("https://www.nexusmods.com/Morrowind/mods/7");
    check("game slug lowercased", mixedCase && mixedCase->game == "morrowind");

    // rejections
    check("empty URL rejected",        !parseNexusModUrl("").has_value());
    check("non-mod path rejected",     !parseNexusModUrl("https://www.nexusmods.com/morrowind/users/1").has_value());
    check("missing id rejected",       !parseNexusModUrl("https://www.nexusmods.com/morrowind/mods").has_value());
    check("non-numeric id rejected",   !parseNexusModUrl("https://www.nexusmods.com/morrowind/mods/abc").has_value());
}

static void testNexusModUrlBuild()
{
    std::cout << "\n[nexus web mod-page URL building]\n";

    const QString built = nexusModUrl("morrowind", 49042);
    check("builds expected URL",
          built == "https://www.nexusmods.com/morrowind/mods/49042");

    // build then parse gives back the same thing
    auto rt = parseNexusModUrl(nexusModUrl("oblivion", 12345));
    check("build/parse game",  rt && rt->game  == "oblivion");
    check("build/parse modId", rt && rt->modId == 12345);
}

// A cheap "is there a network at all" probe: resolve the API host. DNS failing
// means offline (or a network where the test could only report the weather),
// and neither is what the reachability test is for.
static bool networkAvailable()
{
    const QHostInfo info =
        QHostInfo::fromName(QStringLiteral("api.nexusmods.com"));
    return info.error() == QHostInfo::NoError && !info.addresses().isEmpty();
}

static void testProtocolFilesExist()
{
    std::cout << "\n[KIO protocol registration]\n";

    QString dir = QDir::homePath() + "/.local/share/kservices5";
    check("nxm.protocol file exists",  QFile::exists(dir + "/nxm.protocol"));
    check("nxms.protocol file exists", QFile::exists(dir + "/nxms.protocol"));
}

static void testNexusApiReachable()
{
    std::cout << "\n[Nexus API reachability]\n";

    QNetworkAccessManager nam;
    QEventLoop loop;
    bool reachable = false;
    bool timedOut  = false;

    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, [&] {
        timedOut = true;
        loop.quit();
    });
    timer.start(8000);

    // any HTTP response (even 401) = host up, TLS works
    QNetworkRequest req(QUrl("https://api.nexusmods.com/v1/games.json"));
    req.setRawHeader("accept", "application/json");
    QNetworkReply *reply = nam.get(req);

    QObject::connect(reply, &QNetworkReply::finished, [&] {
        int status = reply->attribute(
            QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reachable = (status > 0);
        reply->deleteLater();
        loop.quit();
    });

    loop.exec();

    check("api.nexusmods.com reachable over HTTPS", reachable && !timedOut);
    if (timedOut)
        std::cout << "    (request timed out after 8 s)\n";
}

// The wrong-game guard. A Starfield nxm:// link clicked while a Skyrim profile
// is active used to install into Skyrim without a word; classify() is what now
// sees it coming. The interesting cases are the two that must NOT fire: the
// silent match, and Skyrim SE/AE, which are separate profiles here but one
// domain on Nexus.
static void testGameMatch()
{
    std::cout << "\n[wrong-game guard]\n";

    using namespace game_match;
    // Registry order: AE (domain skyrimspecialedition), Morrowind, Starfield.
    const QStringList domains{"skyrimspecialedition", "morrowind", "starfield"};

    // The reported bug: Starfield mod, Skyrim AE profile active.
    auto r = classify("starfield", domains, 0);
    check("foreign game routed elsewhere", r.verdict == Verdict::Elsewhere);
    check("names the Starfield profile",
          r.candidates == QList<int>{2});

    // The common case has to cost nothing and say nothing.
    check("matching profile is silent",
          classify("skyrimspecialedition", domains, 0).verdict == Verdict::Match);
    check("matching profile offers no switch",
          classify("morrowind", domains, 1).candidates.isEmpty());

    // Slugs are case-insensitive on Nexus.
    check("domain compare ignores case",
          classify("Starfield", domains, 0).verdict == Verdict::Elsewhere);

    // No profile serves it - there is nowhere to switch to.
    check("unconfigured game is Unknown",
          classify("fallout4", domains, 0).verdict == Verdict::Unknown);
    check("Unknown offers no candidates",
          classify("fallout4", domains, 0).candidates.isEmpty());

    // Skyrim SE and AE are separate profiles by runtime, but Nexus files both
    // under skyrimspecialedition. From an LE profile the link fits either, and
    // only the user knows which - both must be offered, not one picked.
    const QStringList both{"skyrim", "skyrimspecialedition", "skyrimspecialedition"};
    auto pair = classify("skyrimspecialedition", both, 0);
    check("SE/AE both offered", pair.candidates == (QList<int>{1, 2}));
    // ...and from inside either of them, nothing is asked at all.
    check("SE profile takes an SE link silently",
          classify("skyrimspecialedition", both, 1).verdict == Verdict::Match);
    check("AE profile takes an SE link silently",
          classify("skyrimspecialedition", both, 2).verdict == Verdict::Match);
    check("an LE link still flags from AE",
          classify("skyrim", both, 2).candidates == (QList<int>{0}));

    // Silence beats a guess when the inputs cannot support a verdict.
    check("empty URL domain says nothing",
          classify("", domains, 0).verdict == Verdict::Match);
    check("out-of-range current index says nothing",
          classify("starfield", domains, 9).verdict == Verdict::Match);
    check("empty profile list says nothing",
          classify("starfield", {}, 0).verdict == Verdict::Match);
    // A profile with no resolvable domain must not collide with an empty slug.
    const QStringList blank{"morrowind", ""};
    check("blank profile domain is not a candidate",
          classify("starfield", blank, 0).verdict == Verdict::Unknown);
}

// A hand-downloaded file for a game with two Nexus sections (Mafia III). The
// mod id in its name is a different mod in each section; the one whose page
// lists this exact file is where it came from, and anything less certain
// goes to the user instead of attaching another mod's page.
static void testPickSection()
{
    std::cout << "\n[which Nexus section a downloaded file came from]\n";

    using namespace game_match;
    const QString archive = QStringLiteral("Mafia III ScriptHook-22-1-2-1601234567.zip");
    const QStringList deFiles{archive,
                              QStringLiteral("Older ScriptHook-22-1-0-1590000000.zip")};
    const QStringList oldFiles{QStringLiteral("Car Pack-22-2-0-1480000000.7z")};

    check("the section that lists the file is the one",
          pickSection(archive,
                      {{"mafia3", oldFiles}, {"mafia3definitiveedition", deFiles}}) ==
              QStringLiteral("mafia3definitiveedition"));
    check("names compare without case",
          pickSection(archive.toLower(),
                      {{"mafia3", oldFiles}, {"mafia3definitiveedition", deFiles}}) ==
              QStringLiteral("mafia3definitiveedition"));
    // The other section not answering does not unsettle a listing.
    check("one listing is enough when the other section did not answer",
          pickSection(archive,
                      {{"mafia3", std::nullopt}, {"mafia3definitiveedition", deFiles}}) ==
              QStringLiteral("mafia3definitiveedition"));
    // A section with no mod of that number answers with an empty list.
    check("a section without that mod is ruled out",
          pickSection(archive, {{"mafia3", QStringList()},
                                {"mafia3definitiveedition", deFiles}}) ==
              QStringLiteral("mafia3definitiveedition"));

    check("no listing: ask", pickSection(archive, {{"mafia3", oldFiles},
                                                   {"mafia3definitiveedition", oldFiles}})
                                 .isEmpty());
    check(
        "both list it: ask rather than pick",
        pickSection(archive, {{"mafia3", deFiles}, {"mafia3definitiveedition", deFiles}})
            .isEmpty());
    check("nobody answered: ask",
          pickSection(archive, {{"mafia3", std::nullopt},
                                {"mafia3definitiveedition", std::nullopt}})
              .isEmpty());
    // A browser's second copy of a download is renamed, and is no longer the
    // name any page lists.
    check("a renamed copy is not claimed",
          pickSection(QStringLiteral("Mafia III ScriptHook-22-1-2-1601234567(1).zip"),
                      {{"mafia3", oldFiles}, {"mafia3definitiveedition", deFiles}})
              .isEmpty());
    check("an empty name is nobody's",
          pickSection(QString(), {{"mafia3", QStringList{""}}}).isEmpty());
}

static void testIsNexusModUrl()
{
    std::cout << "\n[isNexusModUrl]\n";
    check("a mod page", isNexusModUrl("https://www.nexusmods.com/morrowind/mods/12345"));
    check("a mod page with a tab", isNexusModUrl("https://www.nexusmods.com/fallout4/mods/108580?tab=files"));
    check("empty is not", !isNexusModUrl(QString()));
    check("a Bethesda.net Creation page is not",
          !isNexusModUrl("https://creations.bethesda.net/en/fallout4/details/dc957ebd-da4c-40ee-ac6e-9be933d553f5/FEVer_Dreams"));
    check("a GitHub release is not", !isNexusModUrl("https://github.com/user/repo/releases"));
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    std::cout << "=== Nerevarine Organizer - NXM tests ===\n";

    // unit tests always run
    testNxmUrlParsing();
    testNxmUrlFromArgs();
    testDesktopExecQuoting();
    testNxmHandoverSurvivesChunks();
    testNxmsUrlParsing();
    testLargeFileIdSurvives();
    testInvalidUrls();
    testNexusModUrlParsing();
    testNexusModUrlBuild();
    testIsNexusModUrl();
    testGameMatch();
    testPickSection();

    // integration tests need KIO protocol files + outbound HTTPS; skip in
    // CI/sandbox via the env var
    const bool skipIntegration = !qgetenv("NEREVARINE_SKIP_INTEGRATION").isEmpty();
    if (skipIntegration) {
        std::cout << "\n[integration tests skipped - "
                     "NEREVARINE_SKIP_INTEGRATION=1]\n";
    } else if (!networkAvailable()) {
        // Offline is a reason to SKIP an integration test, not to redden the
        // tree: these two exist to catch a broken protocol install and a
        // changed API host, and an unplugged cable proves neither. Exit 77 -
        // the automake convention - which tests/CMakeLists.txt registers as
        // SKIP_RETURN_CODE, so ctest reports "skipped" rather than "failed".
        std::cout << "\n[integration tests skipped - no network]\n";
        return 77;
    } else {
        testProtocolFilesExist();
        testNexusApiReachable();
    }

    std::cout << "\n";
    if (s_failed == 0) {
        std::cout << "\033[32m" << s_passed << " / " << s_passed
                  << " tests passed\033[0m\n";
    } else {
        std::cout << s_passed << " passed, "
                  << "\033[31m" << s_failed << " failed\033[0m\n";
    }

    return s_failed ? 1 : 0;
}
