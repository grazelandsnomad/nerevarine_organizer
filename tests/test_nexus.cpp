#include "nexusclient.h"
#include "update_budget.h"
#include "update_sweep.h"
#include "deps_resolver.h"
#include "file_pick.h"

#include <QCoreApplication>
#include <QByteArray>

#include <algorithm>
#include <iostream>

#include "test_harness.h"

static void testModInfo()
{
    using K = NexusClient::NexusError::Kind;
    std::cout << "\nparseModInfo:\n";

    // /v1/games/{game}/mods/{modId}.json shape
    {
        QByteArray json = R"({
            "name": "Tamriel Rebuilt",
            "description": "A huge landmass mod. See [url=https://www.nexusmods.com/morrowind/mods/42]Patch[/url].",
            "updated_timestamp": 1700000000
        })";
        auto info = NexusClient::parseModInfo(json);
        check("parsed OK",             info.has_value());
        check("name extracted",        info && info->name == "Tamriel Rebuilt",
              info ? info->name : info.error().toString());
        check("description extracted", info && info->description.contains("huge landmass"));
        check("timestamp extracted",   info && info->updatedTimestamp == 1700000000);
    }

    // Nexus sometimes pads the name with whitespace
    {
        QByteArray json = R"({"name": "  Morrowind Rebirth  "})";
        auto info = NexusClient::parseModInfo(json);
        check("name trimmed", info && info->name == "Morrowind Rebirth",
              info ? info->name : info.error().toString());
    }

    // Missing optional fields default, they don't error.
    {
        auto info = NexusClient::parseModInfo("{}");
        check("empty object → parse succeeds", info.has_value());
        check("missing name → empty",          info && info->name.isEmpty());
        check("missing desc → empty",          info && info->description.isEmpty());
        check("missing timestamp → 0",         info && info->updatedTimestamp == 0);
    }

    // Garbage gives a structured error, not silent defaults.
    {
        auto info = NexusClient::parseModInfo("not json");
        check("malformed → InvalidJson",
              !info && info.error().kind == K::InvalidJson,
              info ? info->name : info.error().toString());
    }

    // Array where we wanted an object.
    {
        auto info = NexusClient::parseModInfo("[1,2,3]");
        check("array top-level → WrongShape",
              !info && info.error().kind == K::WrongShape,
              info ? info->name : info.error().toString());
    }
}

static void testFilesList()
{
    using K = NexusClient::NexusError::Kind;
    std::cout << "\nparseFilesList:\n";

    QByteArray json = R"({
        "files": [
            {
                "file_id": 1001,
                "name": "Main File",
                "version": "2.3",
                "category_name": "MAIN",
                "md5": "ABCDEF0123456789",
                "size_in_bytes": 1048576,
                "size_kb": 1024,
                "is_primary": true,
                "description": "The whole mod.<br />Install this one."
            },
            {
                "file_id": 1002,
                "name": "Optional Patch",
                "version": "1.0",
                "category_name": "PATCH",
                "md5": "",
                "size_in_bytes": 2048,
                "size_kb": 2
            }
        ]
    })";

    auto files = NexusClient::parseFilesList(json);
    check("parsed OK",                  files.has_value(),
          files ? QString() : files.error().toString());
    if (files) {
        const auto &list = *files;
        check("two files parsed",           list.size() == 2);
        check("first fileId",               list[0].fileId == 1001);
        check("first category",             list[0].category == "MAIN");
        check("md5 lowercased",             list[0].md5 == "abcdef0123456789", list[0].md5);
        check("size_in_bytes as qint64",    list[0].sizeBytes == 1048576);
        check("size_kb as double",          list[0].sizeKb == 1024.0);
        check("second name",                list[1].name == "Optional Patch");
        check("empty md5 stays empty",      list[1].md5.isEmpty());
        // The two fields the picker explains files with. Both are optional on
        // a real page, so absence has to read as "nothing to say".
        check("is_primary read",            list[0].isPrimary);
        check("the author's file note read",
              list[0].description.contains("Install this one"), list[0].description);
        check("no is_primary means not primary", !list[1].isPrimary);
        check("no description means empty",  list[1].description.isEmpty());
    }

    // Drop superseded uploads via the "file_updates" chain. Mod 58624:
    // author re-uploaded v11 seconds apart -> two same-name "MAIN" v11
    // files plus archived history. Only the still-present head of each
    // lineage survives, in original order; files in no chain stay.
    QByteArray superseded = R"({
        "files": [
            { "file_id": 7001, "name": "Mine", "version": "9",  "category_name": "ARCHIVED", "size_kb": 116 },
            { "file_id": 7002, "name": "Mine", "version": "10", "category_name": "ARCHIVED", "size_kb": 116 },
            { "file_id": 8001, "name": "Mine", "version": "11", "category_name": "MAIN",     "size_kb": 116 },
            { "file_id": 8002, "name": "Mine", "version": "11", "category_name": "MAIN",     "size_kb": 116 },
            { "file_id": 9001, "name": "Optional Add-on", "version": "1", "category_name": "OPTIONAL", "size_kb": 2 }
        ],
        "file_updates": [
            { "old_file_id": 7001, "new_file_id": 7002 },
            { "old_file_id": 7002, "new_file_id": 8001 },
            { "old_file_id": 8001, "new_file_id": 8002 }
        ]
    })";
    auto cur = NexusClient::parseFilesList(superseded);
    check("superseded parse OK", cur.has_value(),
          cur ? QString() : cur.error().toString());
    if (cur) {
        const auto &l = *cur;
        check("superseded chain collapses to heads", l.size() == 2,
              QString("size=%1").arg(l.size()));
        check("current MAIN survives",        l.size() > 0 && l[0].fileId == 8002);
        check("survivor keeps MAIN category",  l.size() > 0 && l[0].category == "MAIN");
        check("independent optional survives", l.size() > 1 && l[1].fileId == 9001);
        check("superseded twin dropped",
              std::none_of(l.begin(), l.end(),
                           [](const auto &f) { return f.fileId == 8001; }));
        check("archived ancestors dropped",
              std::none_of(l.begin(), l.end(),
                           [](const auto &f) { return f.fileId == 7001 || f.fileId == 7002; }));
        check("the survivor knows every upload it replaces",
              l.size() > 0 && l[0].replaces == QList<qint64>({7001, 7002, 8001}));
        check("a file in no chain replaces nothing",
              l.size() > 1 && l[1].replaces.isEmpty());
    }

    // Empty "files" array -> empty list, not error (zero-file mod is real).
    auto empty = NexusClient::parseFilesList(R"({"files": []})");
    check("empty array → success",    empty.has_value());
    check("empty array → empty list", empty && empty->isEmpty());

    // Missing "files" key -> MissingField. Used to collapse to an empty
    // list and hide error envelopes.
    auto missing = NexusClient::parseFilesList("{}");
    check("missing key → MissingField(files)",
          !missing && missing.error().kind == K::MissingField
                   && missing.error().detail == QStringLiteral("files"),
          missing ? QString() : missing.error().toString());

    auto garbage = NexusClient::parseFilesList("not json");
    check("malformed → InvalidJson",
          !garbage && garbage.error().kind == K::InvalidJson,
          garbage ? QString() : garbage.error().toString());

    auto wrong = NexusClient::parseFilesList("[]");
    check("array top-level → WrongShape",
          !wrong && wrong.error().kind == K::WrongShape,
          wrong ? QString() : wrong.error().toString());
}

// What each kept file replaces, for an update that has to find the new copy
// of the file a row was installed from.
static void testFilesListSuccession()
{
    std::cout << "\nparseFilesList succession:\n";
    auto parse = [](const char *json) {
        return NexusClient::parseFilesList(QByteArray(json)).value_or(QList<NexusClient::FileEntry>{});
    };
    auto byId = [](const QList<NexusClient::FileEntry> &l, int id) -> const NexusClient::FileEntry * {
        for (const auto &f : l) if (f.fileId == id) return &f;
        return nullptr;
    };

    // The installed 50 and the intermediate 200 are gone from the page; 100
    // is still listed as an old version, 300 is the current file.
    const auto gaps = parse(R"({
        "files": [
            { "file_id": 100, "name": "Mod", "category_name": "OLD_VERSION" },
            { "file_id": 300, "name": "Mod", "category_name": "MAIN" }
        ],
        "file_updates": [
            { "old_file_id": 50,  "new_file_id": 100 },
            { "old_file_id": 100, "new_file_id": 200 },
            { "old_file_id": 200, "new_file_id": 300 }
        ]
    })");
    const auto *head = byId(gaps, 300);
    check("deleted and listed ancestors all lead to the current file",
          gaps.size() == 1 && head && head->replaces == QList<qint64>({50, 100, 200}),
          head ? QString::number(head->replaces.size()) : QStringLiteral("no 300"));

    // A chain that runs on into a file the page no longer lists ends at the
    // last one it does list.
    const auto tail = parse(R"({
        "files": [ { "file_id": 400, "name": "Mod", "category_name": "MAIN" } ],
        "file_updates": [
            { "old_file_id": 390, "new_file_id": 400 },
            { "old_file_id": 400, "new_file_id": 500 }
        ]
    })");
    const auto *f400 = byId(tail, 400);
    check("the head is the last listed file, not the end of the chain",
          f400 && f400->replaces == QList<qint64>({390}));

    const auto viaUnlisted = parse(R"({
        "files": [ { "file_id": 1, "name": "Mod", "category_name": "MAIN" } ],
        "file_updates": [
            { "old_file_id": 1, "new_file_id": 9 },
            { "old_file_id": 9, "new_file_id": 1 }
        ]
    })");
    const auto *f1 = byId(viaUnlisted, 1);
    check("a cycle through an unlisted file ends", f1 && f1->replaces == QList<qint64>({9}));

    const auto listedCycle = parse(R"({
        "files": [
            { "file_id": 1, "name": "A", "category_name": "MAIN" },
            { "file_id": 2, "name": "B", "category_name": "MAIN" }
        ],
        "file_updates": [
            { "old_file_id": 1, "new_file_id": 2 },
            { "old_file_id": 2, "new_file_id": 1 }
        ]
    })");
    check("a cycle of listed files ends (both dropped, as before)", listedCycle.isEmpty());

    const auto selfLoop = parse(R"({
        "files": [ { "file_id": 5, "name": "Mod", "category_name": "MAIN" } ],
        "file_updates": [ { "old_file_id": 5, "new_file_id": 5 } ]
    })");
    check("a file that names itself replaces nothing",
          selfLoop.size() == 1 && selfLoop[0].replaces.isEmpty());

    const auto noChain = parse(R"({
        "files": [ { "file_id": 5, "name": "Mod", "category_name": "MAIN" } ]
    })");
    check("no file_updates, nothing replaced",
          noChain.size() == 1 && noChain[0].replaces.isEmpty());
}

static void testUpdateTarget()
{
    std::cout << "\n[file_status::updateTarget]\n";
    using K = file_status::UpdateTarget::Kind;
    using file_status::PageFile;
    auto target = [](const QList<PageFile> &page, qint64 installed, qint64 fallback,
                     bool safe = false) {
        return file_status::updateTarget(page, installed, fallback, safe);
    };
    auto installs = [](const file_status::UpdateTarget &t, qint64 id) {
        return t.kind == K::Install && t.fileId == id;
    };

    // The page's record wins over the name and over the page's default.
    const QList<PageFile> chained = {
        {20, "Mod 2K", "2", "MAIN", {10}},
        {21, "Mod 4K", "2", "MAIN", {11}},
    };
    check("the 4K row gets the 4K file the page says replaced it",
          installs(target(chained, 11, 20), 21));
    check("the 2K row gets the 2K one", installs(target(chained, 10, 20), 20));

    const QList<PageFile> archivedHead = {
        {30, "Mod", "3", "ARCHIVED", {12}},
        {31, "Mod Other", "1", "MAIN", {}},
    };
    check("a replacement the page itself retired is not installed",
          target(archivedHead, 12, 31).kind == K::NeedsPick);

    // Same name, newer upload, the old one still up.
    const QList<PageFile> twoMains = {
        {40, "Mod", "1.0", "MAIN", {}},
        {41, "Mod", "1.1", "MAIN", {}},
    };
    check("a newer MAIN under the same name is the update",
          installs(target(twoMains, 40, 40), 41));
    check("the newest file is already the newest",
          target(twoMains, 41, 41).kind == K::AlreadyNewest);

    // Variants: different names are different files.
    const QList<PageFile> variants = {
        {50, "Mod", "2", "MAIN", {}},
        {51, "Mod - Lite", "2", "MAIN", {}},
        {52, "Mod 1K", "2", "MAIN", {}},
        {53, "Mod 2K", "3", "MAIN", {}},
    };
    check("a Lite row is not handed the page's main file",
          target(variants, 51, 50).kind == K::NeedsPick);
    check("1K and 2K are not the same file",
          target(variants, 52, 50).kind == K::NeedsPick);
    check("the page's default, when it is yours, is already the newest",
          target(variants, 50, 50).kind == K::AlreadyNewest);

    // An optional file nobody touched is current, even on a page whose main
    // file moved on.
    const QList<PageFile> withOptional = {
        {60, "Mod", "2", "MAIN", {59}},
        {61, "Mod - Patch for X", "1", "OPTIONAL", {}},
    };
    check("an optional row whose file is unchanged is already the newest",
          target(withOptional, 61, 60).kind == K::AlreadyNewest);
    check("the main row on that page follows its chain",
          installs(target(withOptional, 59, 60), 60));

    // Tamriel Data: SD superseded under its own name, HD moved off the page.
    const QList<PageFile> tamriel = {
        {1000052258, "Tamriel Data (HD)", "25.05", "ARCHIVED", {}},
        {1000052301, "Tamriel Data (SD)", "25.05", "OLD_VERSION", {}},
        {1000068848, "Tamriel_Data  (sd)", "26.08", "MAIN", {}},
    };
    check("SD 25.05 updates to SD 26.08, whatever the spelling",
          installs(target(tamriel, 1000052301, 1000068848), 1000068848));
    check("HD, archived with only SD left, is not swapped for SD",
          target(tamriel, 1000052258, 1000068848).kind == K::NeedsPick);
    check("nor is an HD file the page no longer lists",
          target(tamriel, 1000060000, 1000068848, true).kind == K::NeedsPick);

    const QList<PageFile> spaced = {
        {70, "Mod", "1", "OLD VERSION", {}},
        {71, "Mod", "2", "MAIN", {}},
    };
    check("\"OLD VERSION\" with a space counts as retired",
          installs(target(spaced, 70, 71), 71));

    // Nothing known about the installed file.
    const QList<PageFile> lone = {{80, "Mod", "2", "MAIN", {}}};
    check("unknown file, safe fallback: the fallback",
          installs(target(lone, 0, 80, true), 80));
    check("unknown file, unsafe fallback: left for the picker",
          target(lone, 0, 80, false).kind == K::NeedsPick);
    check("unknown file, no fallback: left for the picker",
          target(lone, 0, 0, true).kind == K::NeedsPick);
    check("an empty page answers nothing", target({}, 40, 0, true).kind == K::NeedsPick);

    // The shape that started all this: "(OpenMW) Illegal Necromancy" on a
    // 409-mod list. The mod list line carries no "file" key, so nothing is
    // known about which file is installed, and the page offers several MAIN
    // files with no recommendation to break the tie.
    //
    // There is no right answer here and this must not invent one. The bug was
    // never that it said NeedsPick - it was that the interface treated that as
    // "give up quietly", which let the toolbar fall back to "Check Updates"
    // and invited a rescan of all 409 mods. The interface asks now. This is
    // here so nobody later "fixes" the deadlock by guessing a file instead.
    const QList<PageFile> severalMains = {
        {90, "Illegal Necromancy", "1.0", "MAIN", {}},
        {91, "Illegal Necromancy - OpenMW", "1.0", "MAIN", {}},
        {92, "Illegal Necromancy - patch", "1.0", "MAIN", {}},
    };
    check("no recorded file, several MAIN files, nothing recommended: always ask",
          target(severalMains, 0, 91, false).kind == K::NeedsPick);
    check("and asking again gives the same answer, every time",
          target(severalMains, 0, 91, false).kind == K::NeedsPick
              && target(severalMains, 0, 0, false).kind == K::NeedsPick
              && target(severalMains, 0, 92, false).kind == K::NeedsPick);
}

static void testDownloadUri()
{
    using K = NexusClient::NexusError::Kind;
    std::cout << "\nparseDownloadUri:\n";

    // Array of CDN candidates; first is used.
    QByteArray json = R"([
        {"name": "Nexus CDN", "short_name": "Nexus CDN",
         "URI": "https://supporter-files.nexus-cdn.com/100/42/MyMod-42-2-3.zip"},
        {"name": "Paris", "short_name": "Paris",
         "URI": "https://fr.nexus-cdn.com/100/42/MyMod-42-2-3.zip"}
    ])";
    {
        const auto r = NexusClient::parseDownloadUri(json);
        check("first URI picked - has value", r.has_value(),
              r ? r.value() : r.error().toString());
        if (r)
            check("first URI picked - exact match",
                  r.value() == "https://supporter-files.nexus-cdn.com/100/42/MyMod-42-2-3.zip",
                  r.value());
    }

    // Each failure mode reports a distinct NexusError; an empty-string
    // sentinel would lose that.
    {
        const auto r = NexusClient::parseDownloadUri("[]");
        check("empty array → EmptyPayload",
              !r && r.error().kind == K::EmptyPayload,
              r ? r.value() : r.error().toString());
    }
    {
        const auto r = NexusClient::parseDownloadUri(R"({"URI":"x"})");
        check("object → WrongShape",
              !r && r.error().kind == K::WrongShape,
              r ? r.value() : r.error().toString());
    }
    {
        const auto r = NexusClient::parseDownloadUri("not json");
        check("garbage → InvalidJson",
              !r && r.error().kind == K::InvalidJson,
              r ? r.value() : r.error().toString());
    }
    {
        // Entry with no URI, or a blank URI.
        const auto r1 = NexusClient::parseDownloadUri(R"([{"name":"x"}])");
        check("no URI field → MissingField(URI)",
              !r1 && r1.error().kind == K::MissingField
                  && r1.error().detail == QStringLiteral("URI"),
              r1 ? r1.value() : r1.error().toString());
        const auto r2 = NexusClient::parseDownloadUri(R"([{"URI":""}])");
        check("blank URI → MissingField(URI)",
              !r2 && r2.error().kind == K::MissingField
                  && r2.error().detail == QStringLiteral("URI"),
              r2 ? r2.value() : r2.error().toString());
    }

    // toString() gives stable ASCII tokens for logs.
    {
        using NexusError = NexusClient::NexusError;
        check("toString InvalidJson",
              NexusError{K::InvalidJson, {}}.toString() == QStringLiteral("InvalidJson"));
        check("toString WrongShape",
              NexusError{K::WrongShape, {}}.toString() == QStringLiteral("WrongShape"));
        check("toString MissingField wraps detail",
              NexusError{K::MissingField, QStringLiteral("URI")}.toString()
                  == QStringLiteral("MissingField(URI)"));
        check("toString EmptyPayload",
              NexusError{K::EmptyPayload, {}}.toString() == QStringLiteral("EmptyPayload"));
    }
}

static void testValidateUser()
{
    using K = NexusClient::NexusError::Kind;
    std::cout << "\nparseValidateUser:\n";

    // /v1/users/validate.json shape - premium account.
    {
        QByteArray json = R"({
            "user_id": 1234,
            "key": "abc",
            "name": "  Nerevar  ",
            "email": "nerevar@example.com",
            "is_premium": true,
            "is_supporter": false
        })";
        const auto u = NexusClient::parseValidateUser(json);
        check("premium - parsed OK", u.has_value(),
              u ? QString() : u.error().toString());
        check("premium - user_id",        u && u->userId == 1234);
        check("premium - name trimmed",   u && u->name == "Nerevar",
              u ? u->name : u.error().toString());
        check("premium - email extracted", u && u->email == "nerevar@example.com");
        check("premium - isPremium true",  u && u->isPremium);
    }

    // Free account: is_premium false, fields still parse.
    {
        QByteArray json = R"({"user_id": 5, "name": "Free", "is_premium": false})";
        const auto u = NexusClient::parseValidateUser(json);
        check("free - parsed OK",       u.has_value(),
              u ? QString() : u.error().toString());
        check("free - isPremium false", u && !u->isPremium);
    }

    // A 200 error-envelope without user_id must NOT read as a valid account.
    {
        const auto u = NexusClient::parseValidateUser(
            R"({"message":"Please provide a valid API Key"})");
        check("no user_id → MissingField(user_id)",
              !u && u.error().kind == K::MissingField
                 && u.error().detail == QStringLiteral("user_id"),
              u ? QString() : u.error().toString());
    }
    {
        const auto u = NexusClient::parseValidateUser("{}");
        check("empty object → MissingField(user_id)",
              !u && u.error().kind == K::MissingField,
              u ? QString() : u.error().toString());
    }
    {
        const auto u = NexusClient::parseValidateUser("not json");
        check("garbage → InvalidJson",
              !u && u.error().kind == K::InvalidJson,
              u ? QString() : u.error().toString());
    }
    {
        const auto u = NexusClient::parseValidateUser("[]");
        check("array → WrongShape",
              !u && u.error().kind == K::WrongShape,
              u ? QString() : u.error().toString());
    }
}

// -- v2 modFiles and file_status: is the installed file still current? -------

// Tamriel_Data's page (mod 44537) as Nexus listed it on 2026-09-30, trimmed:
// the HD file installed in August is ARCHIVED, and the page's only MAIN file
// is now the SD one - HD moved to a page of its own.
static const char *kTamrielDataFiles = R"JSON({"data":{"modFiles":[
  {"fileId":1000007032,"name":"Tamriel_Data (vanilla)","version":"02","category":"OLD_VERSION"},
  {"fileId":1000052258,"name":"Tamriel Data (HD)","version":"25.05","category":"ARCHIVED"},
  {"fileId":1000052301,"name":"Tamriel Data (SD)","version":"25.05","category":"OLD_VERSION"},
  {"fileId":"1000068848","name":"Tamriel Data (SD)","version":"26.08","category":"MAIN"},
  {"fileId":1000008562,"name":"Tamriel_Data Filepatcher Sourcecode","version":"fp01","category":"OPTIONAL"},
  {"fileId":1000060000,"name":"Tamriel Data (HD)","version":"25.08","category":"REMOVED"}
]}})JSON";

static void testParseModFilesV2()
{
    std::cout << "\n[v2 modFiles parser]\n";
    const auto files = NexusClient::parseModFilesV2(kTamrielDataFiles);
    check("parses", files.has_value(), files ? QString() : files.error().toString());
    if (!files) return;
    check("every file, ids as numbers or strings", files->size() == 6,
          QString::number(files->size()));
    check("fields come through",
          files->at(1).fileId == 1000052258 && files->at(1).name == "Tamriel Data (HD)"
              && files->at(1).version == "25.05" && files->at(1).category == "ARCHIVED");
    check("a string id is read as a number", files->at(3).fileId == 1000068848);

    check("a GraphQL error is an error, not an empty page",
          !NexusClient::parseModFilesV2(R"({"errors":[{"message":"nope"}]})").has_value());
    check("so is a null list",
          !NexusClient::parseModFilesV2(R"({"data":{"modFiles":null}})").has_value());
    check("and garbage", !NexusClient::parseModFilesV2("<html>").has_value());
}

static void testFileStatusJudge()
{
    std::cout << "\n[file_status::judge]\n";
    using S = file_status::Verdict::State;
    const auto files = *NexusClient::parseModFilesV2(kTamrielDataFiles);

    const auto hd = file_status::judge(1000052258, files);
    check("the installed HD 25.05 is superseded", hd.state == S::Superseded);
    check("because the page archived it", hd.installedCategory == "ARCHIVED"
              && hd.installedName == "Tamriel Data (HD)" && hd.installedVersion == "25.05");
    check("the page now offers SD 26.08",
          hd.current.size() == 1 && hd.current[0].name == "Tamriel Data (SD)"
              && hd.current[0].version == "26.08");
    check("and no file of that name - HD left this page", hd.replacement.fileId == 0);

    const auto sd = file_status::judge(1000052301, files);
    check("SD 25.05 is superseded by SD 26.08, named as its replacement",
          sd.state == S::Superseded && sd.replacement.fileId == 1000068848);

    check("the current MAIN file is current",
          file_status::judge(1000068848, files).state == S::Current);
    check("an optional file nobody retired is current",
          file_status::judge(1000008562, files).state == S::Current);
    check("a removed file is superseded",
          file_status::judge(1000060000, files).state == S::Superseded);

    const auto gone = file_status::judge(999, files);
    check("a file the page no longer lists is superseded, as UNLISTED",
          gone.state == S::Superseded && gone.installedCategory == "UNLISTED");
    check("an empty reply says nothing", file_status::judge(1000052258, {}).state == S::Current);
    check("nor does an unknown installed file", file_status::judge(0, files).state == S::Current);

    // Names are retyped between uploads without meaning another file.
    QList<file_status::PageFile> moved = {
        {1, "Tamriel Data (HD)", "25.05", "ARCHIVED", {}},
        {2, "Tamriel_Data  (hd)", "26.08", "MAIN", {}},
    };
    check("underscores, spacing and case do not hide the replacement",
          file_status::judge(1, moved).replacement.fileId == 2);
}

static void run_nexus_client()
{
    std::cout << "=== nexus_client tests ===\n";

    testModInfo();
    testFilesList();
    testFilesListSuccession();
    testDownloadUri();
    testValidateUser();
    testParseModFilesV2();
    testFileStatusJudge();
    testUpdateTarget();
}

using deps::ModEntry;


static ModEntry mk(int idx, const QString &name, const QString &url,
                    bool enabled = true, bool installed = true,
                    QStringList deps = {})
{
    ModEntry m;
    m.idx         = idx;
    m.nexusUrl    = url;
    m.displayName = name;
    m.enabled     = enabled;
    m.installed   = installed;
    m.dependsOn   = deps;
    return m;
}

static const QString URL_BASE  =
    "https://www.nexusmods.com/morrowind/mods/54985";  // Interface Reimagined
static const QString URL_OTHER =
    "https://www.nexusmods.com/morrowind/mods/12345";

static void testResolveEmptyDepsIsSilent()
{
    std::cout << "testResolveEmptyDepsIsSilent\n";
    const QList<ModEntry> all = { mk(0, "Mod A", URL_BASE) };
    auto r = deps::resolveDependencies(all[0], all);
    check("no DependsOn → hasMissing=false",  !r.hasMissing);
    check("no DependsOn → hasInListDep=false", !r.hasInListDep);
    check("missingLabels empty",              r.missingLabels.isEmpty());
}

static void testResolveDisabledTargetNeverFlagged()
{
    std::cout << "testResolveDisabledTargetNeverFlagged\n";
    // Disabled target, DependsOn points at a URL not in the list.
    // Missing-dep icon stays off: disabled mods can't crash until enabled.
    const QList<ModEntry> all = {
        mk(0, "Patch", URL_BASE, /*enabled=*/false, /*installed=*/true,
           { URL_OTHER }),
    };
    auto r = deps::resolveDependencies(all[0], all);
    check("disabled target → hasMissing=false", !r.hasMissing);
    check("disabled target → missingLabels empty",
          r.missingLabels.isEmpty());
}

static void testResolveDepNotInList()
{
    std::cout << "testResolveDepNotInList\n";
    const QList<ModEntry> all = {
        mk(0, "Patch", URL_BASE, true, true, { URL_OTHER }),
    };
    auto r = deps::resolveDependencies(all[0], all);
    check("missing URL flagged", r.hasMissing);
    check("label says 'not in modlist'",
          r.missingLabels.size() == 1
          && r.missingLabels.first().endsWith(" - not in modlist"));
}

static void testResolveDepSatisfied()
{
    std::cout << "testResolveDepSatisfied\n";
    const QList<ModEntry> all = {
        mk(0, "Base",  URL_OTHER, true, true),
        mk(1, "Patch", URL_BASE,  true, true, { URL_OTHER }),
    };
    auto r = deps::resolveDependencies(all[1], all);
    check("installed+enabled sibling satisfies dep", !r.hasMissing);
    check("hasInListDep true (parent present)",       r.hasInListDep);
}

static void testResolveDepDisabled()
{
    std::cout << "testResolveDepDisabled\n";
    const QList<ModEntry> all = {
        mk(0, "Base",  URL_OTHER, /*enabled=*/false, true),
        mk(1, "Patch", URL_BASE,  true, true, { URL_OTHER }),
    };
    auto r = deps::resolveDependencies(all[1], all);
    check("disabled sibling → hasMissing", r.hasMissing);
    check("label mentions 'disabled'",
          r.missingLabels.size() == 1
          && r.missingLabels.first() == "Base - disabled");
    check("hasInListDep still true",       r.hasInListDep);
}

// An optional requirement is a note, not a fault. Base Object Swapper is
// optional for "Assorted mesh fixes", and recording it the only way the app
// had put a yellow ! on the row, a line in the pre-launch dialog, and a
// "these will break" prompt every time BOS was disabled.
//
// Set by assignment rather than through mk(), whose signature some forty
// call sites share.
static void testResolveOptionalDepIsNotAFault()
{
    std::cout << "testResolveOptionalDepIsNotAFault\n";
    QList<ModEntry> all = {
        mk(0, "Base",  URL_OTHER, /*enabled=*/false, true),
        mk(1, "Patch", URL_BASE,  true, true, { URL_OTHER }),
    };

    // As a hard requirement it is a fault, which is the behaviour every list
    // written before this existed relies on.
    auto hard = deps::resolveDependencies(all[1], all);
    check("hard and missing is still a fault", hard.hasMissing);

    all[1].optionalDeps = { URL_OTHER };
    auto soft = deps::resolveDependencies(all[1], all);
    check("optional and missing is not", !soft.hasMissing);
    check("and says nothing at all", soft.missingLabels.isEmpty(),
          soft.missingLabels.join("; "));
    check("but the relationship is kept, so the row still indents",
          soft.hasInListDep);
}

static void testResolveOptionalDoesNotHideAHardOne()
{
    std::cout << "testResolveOptionalDoesNotHideAHardOne\n";
    const QString URL_THIRD = QStringLiteral("https://www.nexusmods.com/skyrimspecialedition/mods/999");
    QList<ModEntry> all = {
        mk(0, "Soft", URL_OTHER, /*enabled=*/false, true),
        mk(1, "Hard", URL_THIRD, /*enabled=*/false, true),
        mk(2, "Patch", URL_BASE, true, true, { URL_OTHER, URL_THIRD }),
    };
    all[2].optionalDeps = { URL_OTHER };
    auto r = deps::resolveDependencies(all[2], all);
    check("the hard one is still reported", r.hasMissing);
    check("and only it", r.missingLabels.size() == 1
          && r.missingLabels.first() == "Hard - disabled",
          r.missingLabels.join("; "));
}

// A URL that is optional but NOT in dependsOn at all must not resurrect
// itself - the optional list only ever qualifies the real one.
static void testOptionalOnlyQualifiesWhatIsThere()
{
    std::cout << "testOptionalOnlyQualifiesWhatIsThere\n";
    QList<ModEntry> all = {
        mk(0, "Base",  URL_OTHER, /*enabled=*/false, true),
        mk(1, "Patch", URL_BASE,  true, true, {}),
    };
    all[1].optionalDeps = { URL_OTHER };
    auto r = deps::resolveDependencies(all[1], all);
    check("no requirement, no verdict", !r.hasMissing && !r.hasInListDep);
}

static void testResolveDepNotInstalled()
{
    std::cout << "testResolveDepNotInstalled\n";
    const QList<ModEntry> all = {
        mk(0, "Base",  URL_OTHER, true, /*installed=*/false),
        mk(1, "Patch", URL_BASE,  true, true, { URL_OTHER }),
    };
    auto r = deps::resolveDependencies(all[1], all);
    check("not-installed sibling → hasMissing", r.hasMissing);
    check("label mentions 'not installed'",
          r.missingLabels.size() == 1
          && r.missingLabels.first() == "Base - not installed");
}

static void testResolveMultipleCandidatesAnySatisfies()
{
    std::cout << "testResolveMultipleCandidatesAnySatisfies\n";
    // Two rows share URL_OTHER, one disabled, one enabled. The enabled
    // one satisfies the dep, so it must not show in missingLabels.
    const QList<ModEntry> all = {
        mk(0, "Base v1 (old)", URL_OTHER, /*enabled=*/false, true),
        mk(1, "Base v1 (new)", URL_OTHER, true, true),
        mk(2, "Patch",         URL_BASE,  true, true, { URL_OTHER }),
    };
    auto r = deps::resolveDependencies(all[2], all);
    check("one satisfied sibling is enough", !r.hasMissing);
}

static void testResolveSelfUrlSkipped()
{
    std::cout << "testResolveSelfUrlSkipped\n";
    // Auto-linked patch: the patch's own NexusUrl is the URL in its
    // DependsOn (shared modpage). Resolver must skip self, else it reports
    // the dep satisfied even when the base isn't in the list.
    const QList<ModEntry> soloPatch = {
        mk(0, "Patch", URL_BASE, true, true, { URL_BASE }),
    };
    auto r1 = deps::resolveDependencies(soloPatch[0], soloPatch);
    check("self-URL alone → missing (not self-satisfied)", r1.hasMissing);
    check("self-URL alone → hasInListDep=false",           !r1.hasInListDep);

    // A real sibling with the same URL resolves the dep.
    const QList<ModEntry> withBase = {
        mk(0, "Base",  URL_BASE, true, true),
        mk(1, "Patch", URL_BASE, true, true, { URL_BASE }),
    };
    auto r2 = deps::resolveDependencies(withBase[1], withBase);
    check("self-URL + real sibling → satisfied", !r2.hasMissing);
    check("self-URL + real sibling → hasInListDep=true", r2.hasInListDep);
}

static void testAutoLinkNoSiblings()
{
    std::cout << "testAutoLinkNoSiblings\n";
    const QList<ModEntry> all = { mk(0, "Solo", URL_BASE) };
    auto acts = deps::autoLinkSameModpage(all[0], all, "PATCH");
    check("no same-URL siblings → empty actions", acts.isEmpty());
}

static void testAutoLinkMainAdoptsSibling()
{
    std::cout << "testAutoLinkMainAdoptsSibling\n";
    // User installed the PATCH first (row 0), now installs MAIN (row 1).
    // The MAIN install mutates the existing sibling so row 0 (the patch)
    // gains URL_BASE in its DependsOn.
    const QList<ModEntry> all = {
        mk(0, "Patch",         URL_BASE),
        mk(1, "Base (new)",    URL_BASE),
    };
    auto acts = deps::autoLinkSameModpage(all[1], all, "MAIN");
    check("exactly one action", acts.size() == 1);
    check("action targets the pre-existing sibling", acts.first().targetIdx == 0);
    check("action appends the shared URL",
          acts.first().urlToAppend == URL_BASE);
}

static void testAutoLinkUpdateTreatedAsBase()
{
    std::cout << "testAutoLinkUpdateTreatedAsBase\n";
    const QList<ModEntry> all = {
        mk(0, "Patch",     URL_BASE),
        mk(1, "Base 1.1",  URL_BASE),
    };
    auto acts = deps::autoLinkSameModpage(all[1], all, "UPDATE");
    check("UPDATE behaves like MAIN", acts.size() == 1
                                     && acts.first().targetIdx == 0);
}

static void testAutoLinkPatchInstallDependsOnBase()
{
    std::cout << "testAutoLinkPatchInstallDependsOnBase\n";
    const QList<ModEntry> all = {
        mk(0, "Base",  URL_BASE),
        mk(1, "Patch", URL_BASE),  // just installed
    };
    auto acts = deps::autoLinkSameModpage(all[1], all, "PATCH");
    check("exactly one action", acts.size() == 1);
    check("action targets the new (dependent) entry",
          acts.first().targetIdx == 1);
    check("URL appended is the shared page URL",
          acts.first().urlToAppend == URL_BASE);
}

static void testAutoLinkUnknownCategoryIsDependent()
{
    std::cout << "testAutoLinkUnknownCategoryIsDependent\n";
    const QList<ModEntry> all = {
        mk(0, "Base",     URL_BASE),
        mk(1, "Whatever", URL_BASE),
    };
    // OPTIONAL, MISCELLANEOUS, OLD and anything unrecognised fall through
    // to the dependent branch.
    for (const QString &cat : QStringList{"OPTIONAL", "MISCELLANEOUS", "OLD", "", "xyzzy"}) {
        auto acts = deps::autoLinkSameModpage(all[1], all, cat);
        check(("category '" + cat.toStdString() + "' → dependent").c_str(),
              acts.size() == 1 && acts.first().targetIdx == 1);
    }
}

static void testAutoLinkMainWithManySiblings()
{
    std::cout << "testAutoLinkMainWithManySiblings\n";
    const QList<ModEntry> all = {
        mk(0, "Patch A",    URL_BASE),
        mk(1, "Optional B", URL_BASE),
        mk(2, "Patch C",    URL_BASE),
        mk(3, "Base (new)", URL_BASE),
    };
    auto acts = deps::autoLinkSameModpage(all[3], all, "MAIN");
    check("three actions (one per existing sibling)", acts.size() == 3);
    QList<int> targets;
    for (const auto &a : acts) targets << a.targetIdx;
    std::sort(targets.begin(), targets.end());
    check("actions target rows 0, 1, 2",
          targets == QList<int>({0, 1, 2}));
}

static void testAutoLinkIgnoresOtherUrls()
{
    std::cout << "testAutoLinkIgnoresOtherUrls\n";
    const QList<ModEntry> all = {
        mk(0, "Other mod", URL_OTHER),
        mk(1, "Base",      URL_BASE),
        mk(2, "Patch",     URL_BASE),  // just installed
    };
    auto acts = deps::autoLinkSameModpage(all[2], all, "PATCH");
    check("unrelated URL rows don't receive actions",
          acts.size() == 1 && acts.first().targetIdx == 2);
}

static void testAutoLinkEmptyUrlNoop()
{
    std::cout << "testAutoLinkEmptyUrlNoop\n";
    // Two URL-less local mods must not auto-link just because both URLs
    // are empty.
    const QList<ModEntry> all = {
        mk(0, "Local A", ""),
        mk(1, "Local B", ""),
    };
    auto acts = deps::autoLinkSameModpage(all[1], all, "PATCH");
    check("empty NexusUrl → no actions", acts.isEmpty());
}

// -- The description's own structure ---------------------------------------
//
// Vehicle Overhaul Continued links 38 mods and the dialog cried "may be
// required" about every one. The description is not flat: the author wrote a
// Requirements section, an optional/patches wall, and a "my other mods" tail,
// and the section a link sits under is the author saying how much you need it.
static void testParseReadsSections()
{
    std::cout << "testParseReadsSections\n";
    const auto u = [](int id) {
        return QString("https://www.nexusmods.com/fallout4/mods/%1").arg(id);
    };
    const QString desc =
        "[size=5]Requirements[/size]\n"
        "[url=" + u(1) + "]Vehicle Overhaul[/url] - the base mod\n"
        "[url=" + u(2) + "]PRP Stable Edition[/url]\n"
        "[b]Optional:[/b]\n"
        "[url=" + u(3) + "]A Forest[/url]\n"
        "Patches:\n"
        "[url=" + u(4) + "]Mutant Menagerie[/url]\n"
        "[size=4]My other mods[/size]\n"
        "[url=" + u(5) + "]Something Else Entirely[/url]\n";

    QMap<int, QString> idToUrl;
    idToUrl.insert(1, u(1));   // Vehicle Overhaul installed, PRP not

    const auto r = deps::parseDescriptionDeps(desc, "fallout4", 999, idToUrl);
    check("five links, five classifications", r.classified.size() == 5);
    const auto cls = [&r](int id) {
        for (const auto &d : r.classified)
            if (d.modId == id) return d.cls;
        return deps::DepClass::Unclassified;
    };
    check("a link under Requirements is hard",
          cls(1) == deps::DepClass::Hard && cls(2) == deps::DepClass::Hard);
    check("a link under Optional is optional",
          cls(3) == deps::DepClass::Optional);
    check("and so is one under Patches",
          cls(4) == deps::DepClass::Optional);
    // The reset rule: any unrecognised heading ends the section, so the
    // author's self-promotion tail never inherits "optional" - or worse,
    // "required" - from whatever came before it.
    check("a link under My Other Mods is neither",
          cls(5) == deps::DepClass::Unclassified);

    // Classification never touches the two lists the caller already relies
    // on: presence still comes from the modlist and nothing else.
    check("the installed one is present and knows its row",
          r.presentUrls == QStringList{u(1)});
    check("the rest are missing", r.missingModIds == QList<int>({2, 3, 4, 5}));
    for (const auto &d : r.classified)
        if (d.modId == 1)
            check("the classified entry carries the installed URL",
                  d.installed && d.installedUrl == u(1));
}

static void testParseInlineCuesOutrankTheSection()
{
    std::cout << "testParseInlineCuesOutrankTheSection\n";
    const auto u = [](int id) {
        return QString("https://www.nexusmods.com/fallout4/mods/%1").arg(id);
    };
    const QString desc =
        "[size=5]Requirements[/size]\n"
        "[url=" + u(1) + "]Core Framework[/url]\n"
        "[url=" + u(2) + "]Nice Extra[/url] (optional)\n"
        "Some story about the mod.\n"
        "Requires [url=" + u(3) + "]Script Extender[/url] to run at all.\n"
        "[url=" + u(4) + "]Patch Hub[/url] - required if you use Horizon.\n";

    const auto r = deps::parseDescriptionDeps(desc, "fallout4", 999, {});
    const auto cls = [&r](int id) {
        for (const auto &d : r.classified)
            if (d.modId == id) return d.cls;
        return deps::DepClass::Unclassified;
    };
    check("the section still speaks for a silent line",
          cls(1) == deps::DepClass::Hard);
    check("(optional) on the line outranks the Requirements heading",
          cls(2) == deps::DepClass::Optional);
    check("Requires in plain prose is hard without any heading",
          cls(3) == deps::DepClass::Hard);
    // "required if you use X" is a condition. Promoting it would flag a
    // Horizon patch as a hard requirement for everyone without Horizon.
    check("required-if is not a requirement",
          cls(4) != deps::DepClass::Hard);

    // A heading can also disarm itself.
    const auto r2 = deps::parseDescriptionDeps(
        "Optional requirements:\n[url=" + u(9) + "]Soft Dep[/url]\n",
        "fallout4", 999, {});
    check("an Optional Requirements section is optional",
          !r2.classified.isEmpty()
          && r2.classified.first().cls == deps::DepClass::Optional);

    // And prose is never a heading, however loudly it mentions requirements.
    const auto r3 = deps::parseDescriptionDeps(
        "This mod has no requirements at all, which is nice, and here is a "
        "very long sentence about that fact to prove the point conclusively.\n"
        "[url=" + u(8) + "]Linked For Flavour[/url]\n",
        "fallout4", 999, {});
    check("a long sentence sets no section",
          !r3.classified.isEmpty()
          && r3.classified.first().cls == deps::DepClass::Unclassified);
}

// -- The page's authored requirements table --------------------------------
//
// The JSON below is the real v2 GraphQL reply for Vehicle Overhaul Continued
// (fallout4/93291), trimmed to three of its rows. Baka Framework is the case
// that forced this: a hard requirement the description never links, so the
// description-only scan could not see it at all.
static void testParseModRequirements()
{
    std::cout << "testParseModRequirements\n";
    const QByteArray real = R"({"data":{"mod":{"modRequirements":{
      "nexusRequirements":{"nodes":[
        {"modId":"43627","modName":"Baka Framework",
         "notes":"Hard Requirement. Necessary for Base Object Swapper",
         "url":"","externalRequirement":false},
        {"modId":"67528","modName":"Base Object Swapper",
         "notes":"Hard Requirement. Used to add a chance for Vanilla Vehicles to be swapped with new alternatives. ",
         "url":"","externalRequirement":false},
        {"modId":"45330","modName":"A Forest",
         "notes":"Patch Available in FOMOD Installer.",
         "url":"","externalRequirement":false}
    ]}}}}})";

    const auto rows = NexusClient::parseModRequirements(real);
    check("the real payload parses", rows.has_value());
    check("all three rows arrive", rows->size() == 3);
    check("ids arrive as numbers despite the ID-string encoding",
          rows->at(0).modId == 43627);
    check("the author's name is kept",
          rows->at(0).name == QStringLiteral("Baka Framework"));
    check("and the note verbatim",
          rows->at(0).notes == QStringLiteral(
              "Hard Requirement. Necessary for Base Object Swapper"));

    // Every failure shape degrades, never crashes.
    check("garbage is an error",
          !NexusClient::parseModRequirements("not json").has_value());
    check("a GraphQL error reply is an error, not half a payload",
          !NexusClient::parseModRequirements(
              R"({"errors":[{"message":"boom"}],"data":{"mod":null}})")
               .has_value());
    check("a null mod (adult-gated, unknown) is an error",
          !NexusClient::parseModRequirements(R"({"data":{"mod":null}})")
               .has_value());
}

static void testRequirementNotesClassify()
{
    std::cout << "testRequirementNotesClassify\n";
    using deps::DepClass;
    const auto cls = deps::classifyRequirementNote;
    check("Hard Requirement promotes",
          cls("Hard Requirement. Necessary for Base Object Swapper")
              == DepClass::Hard);
    check("a patch note does not",
          cls("Patch Available in FOMOD Installer.") == DepClass::Optional);
    check("an empty note must not shout", cls("") == DepClass::Optional);
    check("required-if is a condition, not a requirement",
          cls("Required if you use Horizon") == DepClass::Optional);
    check("optional wins over required in one note",
          cls("Optional - only required with the HD pack")
              == DepClass::Optional);
}

static void testMergeTableIntoClassified()
{
    std::cout << "testMergeTableIntoClassified\n";
    using deps::DepClass;
    // The description saw Base Object Swapper (installed, mis-read as
    // Optional by its heading) and A Forest. It never linked Baka.
    QList<deps::ClassifiedDep> fromDesc;
    {
        deps::ClassifiedDep bos;
        bos.modId = 67528; bos.installed = true;
        bos.installedUrl = "https://www.nexusmods.com/fallout4/mods/67528";
        bos.cls = DepClass::Optional;
        deps::ClassifiedDep forest;
        forest.modId = 45330; forest.cls = DepClass::Optional;
        fromDesc << bos << forest;
    }
    const QList<deps::TableRequirement> table{
        {43627, "Baka Framework",
         "Hard Requirement. Necessary for Base Object Swapper"},
        {67528, "Base Object Swapper", "Hard Requirement."},
        {45330, "A Forest", "Patch Available in FOMOD Installer."},
    };
    QMap<int, QString> idToUrl;
    idToUrl.insert(67528, "https://www.nexusmods.com/fallout4/mods/67528");

    const auto merged = deps::mergeRequirements(fromDesc, table, idToUrl);
    check("no duplicates: two description rows plus table-only Baka",
          merged.size() == 3);
    const auto find = [&merged](int id) -> const deps::ClassifiedDep & {
        static deps::ClassifiedDep none;
        for (const auto &d : merged) if (d.modId == id) return d;
        return none;
    };
    check("Baka appears at all - the whole point",
          find(43627).modId == 43627);
    check("as a hard requirement", find(43627).cls == DepClass::Hard);
    check("named by the table, so the dialog needs no fetch",
          find(43627).name == QStringLiteral("Baka Framework"));
    check("and not installed on this list", !find(43627).installed);
    check("the table's class beats the description's heading",
          find(67528).cls == DepClass::Hard);
    check("without losing what the modlist knew",
          find(67528).installed);
    check("the note rides along for the tooltip",
          find(67528).note == QStringLiteral("Hard Requirement."));
    check("a soft table row stays soft",
          find(45330).cls == DepClass::Optional);
}

static void testParseModInfoKeepsGameId()
{
    std::cout << "testParseModInfoKeepsGameId\n";
    const auto info = NexusClient::parseModInfo(
        R"({"name":"X","description":"d","game_id":1151})");
    check("game_id survives the parse",
          info.has_value() && info->gameIdNumeric == 1151);
    check("and defaults to zero when absent",
          NexusClient::parseModInfo(R"({"name":"X"})")->gameIdNumeric == 0);
}

// -- Naming many rows in one request ---------------------------------------
//
// The missing-requirements dialog named each row with its own v1 call. On a
// mod whose description links 158 others that is 158 requests to open one
// dialog, against a non-premium allowance of roughly a hundred an hour.
static void testParseModNames()
{
    std::cout << "testParseModNames\n";
    // Shape captured from the live v2 endpoint. Note modId arrives as a
    // NUMBER here, where the requirements query returns ID strings.
    const QByteArray real = R"({"data":{"legacyMods":{"nodes":[
        {"modId":69798,"name":"RobCo Patcher"},
        {"modId":68166,"name":"Faction Reinforcements"},
        {"modId":63025,"name":"Lootable Cars - Exiguous"}
    ],"totalCount":3}}})";
    const auto names = NexusClient::parseModNames(real);
    check("every row is named", names.size() == 3);
    check("and by the right id",
          names.value(69798) == QStringLiteral("RobCo Patcher")
          && names.value(63025) == QStringLiteral("Lootable Cars - Exiguous"));

    // An id given as a string must still resolve - the two v2 queries this
    // app uses disagree about that, so neither shape may be assumed.
    check("a string id resolves too",
          NexusClient::parseModNames(
              R"({"data":{"legacyMods":{"nodes":[{"modId":"42147","name":"F4SE"}]}}})")
              .value(42147) == QStringLiteral("F4SE"));

    // Every failure is empty, never a crash: the caller then names rows the
    // old way, one at a time.
    check("garbage names nothing",
          NexusClient::parseModNames("not json").isEmpty());
    check("a GraphQL error names nothing",
          NexusClient::parseModNames(
              R"({"errors":[{"message":"boom"}],"data":null})").isEmpty());
    check("and a nameless node is skipped",
          NexusClient::parseModNames(
              R"({"data":{"legacyMods":{"nodes":[{"modId":1,"name":""}]}}})")
              .isEmpty());
}

// The gate in front of the sectioned dialog. Necessity - Nexus Essentials
// Merged is the case that broke it: seven entries, every note soft, so a
// "is anything mandatory" test threw away the only structure there was.
static void testSoftOnlyTableStillClassifies()
{
    std::cout << "testSoftOnlyTableStillClassifies\n";
    using deps::DepClass;
    // The real table, verbatim.
    const QList<deps::TableRequirement> table{
        {42147, "Fallout 4 Script Extender (F4SE)", "soft requirement"},
        {68166, "Faction Reinforcements",           "patch available"},
        {63025, "Lootable Cars - Exiguous",         "patch available"},
        {62110, "Looted World",                     "patch available"},
        {49741, "Recruit Jenny (K1-98) as a Settler",
                "patch available for ESL version"},
        {54704, "Recruit Virgil as Settler", "patch available for ESL version"},
        {69798, "RobCo Patcher",             "patch available"},
    };
    QMap<int, QString> installed;
    installed.insert(63025, "https://www.nexusmods.com/fallout4/mods/63025");

    // A description link the author never mentioned, standing for the ~151
    // others on that page.
    QList<deps::ClassifiedDep> fromDesc;
    { deps::ClassifiedDep d; d.modId = 111222; fromDesc << d; }

    const auto merged = deps::mergeRequirements(fromDesc, table, installed);
    int hard = 0, opt = 0, other = 0;
    for (const auto &d : merged) {
        if      (d.cls == DepClass::Hard)     ++hard;
        else if (d.cls == DepClass::Optional) ++opt;
        else                                  ++other;
    }
    check("nothing is mandatory here", hard == 0);
    check("but all seven are explicitly optional", opt == 7, QString::number(opt));
    check("and the unmentioned link stays unclassified", other == 1);
    // Which is the point: a gate asking "is anything mandatory" hides seven
    // answered questions, while "did the author say anything" shows them.
    check("so the dialog has something to say", (hard + opt) > 0);
    // Installed-ness must not move a row out of its class.
    for (const auto &d : merged)
        if (d.modId == 63025)
            check("an installed entry keeps its optional class",
                  d.installed && d.cls == DepClass::Optional);
}

// -- v2 paging --------------------------------------------------------------
//
// The v2 endpoint sends 20 of a list unless asked for more, and at most 80
// when asked. Both queries this app makes shipped without accounting for
// that, and nothing noticed: Vehicle Overhaul Continued's 23-row requirements
// table lost its last three rows, and a 158-link deps dialog named 20 rows in
// its "single" request.
static void testV2Chunking()
{
    std::cout << "testV2Chunking\n";
    QList<int> ids;
    for (int i = 1; i <= 158; ++i) ids << i;
    const auto chunks = NexusClient::chunkForV2(ids);
    check("158 ids take two requests, not one and not 158", chunks.size() == 2);
    check("each fits a page",
          chunks.value(0).size() == NexusClient::kV2PageCap
          && chunks.value(1).size() == 158 - NexusClient::kV2PageCap);
    check("and nothing is lost between them",
          chunks.value(0).size() + chunks.value(1).size() == 158);
    check("exactly one page is one request",
          NexusClient::chunkForV2(QList<int>(ids.mid(0, 80))).size() == 1);
    check("nothing to ask, nothing asked",
          NexusClient::chunkForV2({}).isEmpty());
    check("ids that point nowhere are not sent",
          NexusClient::chunkForV2({0, -5, 7}) == QList<QList<int>>{{7}});
}

static void testRequirementsPageInfo()
{
    std::cout << "testRequirementsPageInfo\n";
    // A page of 4 nodes out of 23, two of which the parser drops (modId 0
    // and not external - "Enclave Remnants" and "Captain Cosmos" really do
    // arrive that way).
    const QByteArray reply = R"({"data":{"mod":{"modRequirements":{
      "nexusRequirements":{"totalCount":23,"nodes":[
        {"modId":"45330","modName":"A Forest","notes":"Patch","externalRequirement":false},
        {"modId":"0","modName":"Enclave Remnants","notes":"Addon","externalRequirement":false},
        {"modId":"0","modName":"Captain Cosmos","notes":"Addon","externalRequirement":false},
        {"modId":"43627","modName":"Baka Framework","notes":"Hard Requirement.","externalRequirement":false}
    ]}}}}})";
    NexusClient::PageInfo page;
    const auto rows = NexusClient::parseModRequirements(reply, &page);
    check("the usable rows parse", rows && rows->size() == 2);
    check("the total says there is more to fetch", page.total == 23);
    // The rule the paging depends on: advance by what the server SENT. Two
    // rows were dropped here, and advancing by the two that were kept would
    // make the next page overlap this one.
    check("the page reports every node it carried, kept or not",
          page.received == 4);

    // A reply shape without totalCount must not make the caller page forever.
    NexusClient::PageInfo old;
    (void)NexusClient::parseModRequirements(
        R"({"data":{"mod":{"modRequirements":{"nexusRequirements":{"nodes":[
          {"modId":"1","modName":"X","notes":"","externalRequirement":false}]}}}}})",
        &old);
    check("no totalCount means this page is everything",
          old.total == old.received && old.received == 1);
}

static void testParseEmptyDescription()
{
    std::cout << "testParseEmptyDescription\n";
    auto r = deps::parseDescriptionDeps("", "morrowind", 42, {});
    check("empty desc → no hits",
          r.presentUrls.isEmpty() && r.missingModIds.isEmpty());
}

static void testParseClassifiesHits()
{
    std::cout << "testParseClassifiesHits\n";
    const QString desc =
        "Requires https://www.nexusmods.com/morrowind/mods/111 and "
        "https://www.nexusmods.com/morrowind/mods/222";
    QMap<int, QString> idToUrl;
    idToUrl.insert(111, "https://www.nexusmods.com/morrowind/mods/111");
    // 222 not installed.

    auto r = deps::parseDescriptionDeps(desc, "morrowind", /*self=*/999, idToUrl);
    check("111 bucketed as present",
          r.presentUrls.size() == 1
          && r.presentUrls.first().endsWith("/mods/111"));
    check("222 bucketed as missing",
          r.missingModIds.size() == 1 && r.missingModIds.first() == 222);
}

static void testParseSelfReferenceExcluded()
{
    std::cout << "testParseSelfReferenceExcluded\n";
    const QString desc =
        "See https://www.nexusmods.com/morrowind/mods/77 (the mod you're "
        "viewing) for background.";
    auto r = deps::parseDescriptionDeps(desc, "morrowind", /*self=*/77, {});
    check("self URL not reported",
          r.presentUrls.isEmpty() && r.missingModIds.isEmpty());
}

static void testParseDuplicatesDeduped()
{
    std::cout << "testParseDuplicatesDeduped\n";
    const QString desc =
        "a https://www.nexusmods.com/morrowind/mods/5 b "
        "https://www.nexusmods.com/morrowind/mods/5 c "
        "https://www.nexusmods.com/morrowind/mods/5";
    auto r = deps::parseDescriptionDeps(desc, "morrowind", 0, {});
    check("repeated URL collapsed to one",
          r.missingModIds.size() == 1 && r.missingModIds.first() == 5);
}

static void testParseDifferentGameIgnored()
{
    std::cout << "testParseDifferentGameIgnored\n";
    const QString desc =
        "Looks like https://www.nexusmods.com/skyrim/mods/333 but we're "
        "on Morrowind.";
    auto r = deps::parseDescriptionDeps(desc, "morrowind", 0, {});
    check("skyrim URL ignored",
          r.presentUrls.isEmpty() && r.missingModIds.isEmpty());
}

static void testParseOrderFirstSeen()
{
    std::cout << "testParseOrderFirstSeen\n";
    const QString desc =
        "Hard-requires https://www.nexusmods.com/morrowind/mods/333 "
        "and also https://www.nexusmods.com/morrowind/mods/111 "
        "and also https://www.nexusmods.com/morrowind/mods/222.";
    auto r = deps::parseDescriptionDeps(desc, "morrowind", 0, {});
    // All three missing; appearance order must be 333, 111, 222.
    check("first-seen order preserved",
          r.missingModIds == QList<int>({333, 111, 222}));
}

using deps::Highlight;

// Selecting a content mod whose DependsOn lists a library URL paints the
// library green. Original bug was data (Stargazer.DependsOn empty after a
// restore); this guards the wiring against silently dropping the Dep match.
static void testHighlightSelectedDepGetsGreen()
{
    std::cout << "testHighlightSelectedDepGetsGreen\n";
    const QString URL_STARGAZER = "https://www.nexusmods.com/morrowind/mods/58605";
    const QString URL_SKILL_FW  = "https://www.nexusmods.com/morrowind/mods/57765";
    const QList<ModEntry> all = {
        mk(0, "Skill Framework", URL_SKILL_FW),
        mk(1, "Stargazer",        URL_STARGAZER, true, true, {URL_SKILL_FW}),
        mk(2, "Unrelated Mod",    URL_OTHER),
    };
    const auto hl = deps::computeSelectionHighlights(all, /*selected=*/1);
    check("self row unhighlighted",   hl[1] == Highlight::None);
    check("skill framework = Dep",    hl[0] == Highlight::Dep);
    check("unrelated = None",         hl[2] == Highlight::None);
}

// Selecting a library tints its consumers. Skill Framework is a utility,
// so consumers go green (Dep) instead of the default blue (User).
static void testHighlightUtilityFlipsUserToDep()
{
    std::cout << "testHighlightUtilityFlipsUserToDep\n";
    const QString URL_SKILL_FW = "https://www.nexusmods.com/morrowind/mods/57765";
    const QString URL_USER1    = "https://www.nexusmods.com/morrowind/mods/58605";
    const QString URL_USER2    = "https://www.nexusmods.com/morrowind/mods/58606";

    ModEntry skill = mk(0, "Skill Framework", URL_SKILL_FW);
    skill.isUtility = true;

    const QList<ModEntry> all = {
        skill,
        mk(1, "Stargazer", URL_USER1, true, true, {URL_SKILL_FW}),
        mk(2, "Other Consumer", URL_USER2, true, true, {URL_SKILL_FW}),
        mk(3, "Unrelated Mod",  URL_OTHER),
    };
    const auto hl = deps::computeSelectionHighlights(all, /*selected=*/0);
    check("users of utility get Dep (green), not User (blue)",
          hl[1] == Highlight::Dep && hl[2] == Highlight::Dep);
    check("unrelated stays None", hl[3] == Highlight::None);
}

// Non-utility selection: consumers get blue (User), the default for
// content mods.
static void testHighlightNonUtilitySelectionUsesBlue()
{
    std::cout << "testHighlightNonUtilitySelectionUsesBlue\n";
    const QString kUrlBase  = "https://www.nexusmods.com/morrowind/mods/100";
    const QString kUrlPatch = "https://www.nexusmods.com/morrowind/mods/101";

    const QList<ModEntry> all = {
        mk(0, "Base Mod",  kUrlBase),
        mk(1, "Patch Mod", kUrlPatch, true, true, {kUrlBase}),
    };
    const auto hl = deps::computeSelectionHighlights(all, /*selected=*/0);
    check("patch shows up as User when base is selected",
          hl[1] == Highlight::User);
}

// Empty NexusUrl on the selected row: no Dep matches (nothing in an empty
// DependsOn) and no User matches (no URL to reference). All-None, no crash.
static void testHighlightEmptySelectedUrlAllNone()
{
    std::cout << "testHighlightEmptySelectedUrlAllNone\n";
    const QList<ModEntry> all = {
        mk(0, "Unlinked Local Mod", QString()),
        mk(1, "Some Mod", "https://www.nexusmods.com/morrowind/mods/42",
           true, true, {"https://www.nexusmods.com/morrowind/mods/999"}),
    };
    const auto hl = deps::computeSelectionHighlights(all, /*selected=*/0);
    check("all entries None for unlinked selection",
          hl[0] == Highlight::None && hl[1] == Highlight::None);
}

// Empty-URL candidate rows never satisfy a Dep match: DependsOn entries are
// URLs, so an empty URL matches nothing. Guards against someone changing the
// match to "contains name" or similar.
static void testHighlightEmptyCandidateUrlCantBeDep()
{
    std::cout << "testHighlightEmptyCandidateUrlCantBeDep\n";
    const QString URL_REAL = "https://www.nexusmods.com/morrowind/mods/10";
    const QList<ModEntry> all = {
        mk(0, "Unlinked",  QString()),
        mk(1, "Selected",  URL_REAL, true, true, {QString()}), // pathological empty dep
    };
    const auto hl = deps::computeSelectionHighlights(all, /*selected=*/1);
    check("empty-URL candidate not matched as Dep",
          hl[0] == Highlight::None);
}

// selectedIdx out of range (nothing selected, or stale after a row was
// removed): all-None, no crash.
static void testHighlightOutOfRangeSelectionIsSafe()
{
    std::cout << "testHighlightOutOfRangeSelectionIsSafe\n";
    const QList<ModEntry> all = {
        mk(0, "A", "https://www.nexusmods.com/morrowind/mods/1"),
        mk(1, "B", "https://www.nexusmods.com/morrowind/mods/2"),
    };
    const auto neg   = deps::computeSelectionHighlights(all, -1);
    const auto over  = deps::computeSelectionHighlights(all, 99);
    const auto empty = deps::computeSelectionHighlights({}, 0);
    check("negative idx → all None", neg.size()  == 2 && neg[0]  == Highlight::None && neg[1]  == Highlight::None);
    check("overflow idx → all None", over.size() == 2 && over[0] == Highlight::None && over[1] == Highlight::None);
    check("empty list → empty result", empty.isEmpty());
}

// Output length must equal input length: MainWindow indexes m_modList by
// row, so an off-by-one would mis-highlight or skip a row.
static void testHighlightOutputLengthMatches()
{
    std::cout << "testHighlightOutputLengthMatches\n";
    QList<ModEntry> all;
    for (int i = 0; i < 17; ++i)
        all.append(mk(i, QString("Mod %1").arg(i),
                      QString("https://www.nexusmods.com/morrowind/mods/%1").arg(i)));
    const auto hl = deps::computeSelectionHighlights(all, 5);
    check("output size == input size", hl.size() == all.size());
}


// -- buildGraph / wouldCycle / layerOf --------------------------------
//
// The reported shape: KID needs MergeMapper, which needs SKSE and Address
// Library, which itself needs SKSE. Three levels, and the chain the canvas has
// to draw top to bottom.
static const QString URL_SKSE   = QStringLiteral("https://www.nexusmods.com/skyrimspecialedition/mods/30379");
static const QString URL_ADDRLIB= QStringLiteral("https://www.nexusmods.com/skyrimspecialedition/mods/32444");
static const QString URL_MM     = QStringLiteral("https://www.nexusmods.com/skyrimspecialedition/mods/74689");
static const QString URL_KID    = QStringLiteral("https://www.nexusmods.com/skyrimspecialedition/mods/55728");

static int nodeNamed(const deps::Graph &g, const QString &label)
{
    for (int i = 0; i < g.nodes.size(); ++i)
        if (g.nodes[i].label == label) return i;
    return -1;
}
static bool hasEdge(const deps::Graph &g, const QString &from, const QString &to)
{
    const int a = nodeNamed(g, from), b = nodeNamed(g, to);
    if (a < 0 || b < 0) return false;
    for (const auto &e : g.edges) if (e.from == a && e.to == b) return true;
    return false;
}

static void testGraphBuildsTheReportedChain()
{
    std::cout << "\n[the dependency web as a graph]\n";
    const QList<ModEntry> mods = {
        mk(0, "skse64",       URL_SKSE),
        mk(1, "Address Library", URL_ADDRLIB, true, true, {URL_SKSE}),
        mk(2, "MergeMapper",  URL_MM,  true, true, {URL_SKSE, URL_ADDRLIB}),
        mk(3, "KID",          URL_KID, true, true, {URL_MM}),
    };
    const auto g = deps::buildGraph(mods);

    check("every row is a node so any can be an endpoint", g.nodes.size() == 4);
    check("KID needs MergeMapper",         hasEdge(g, "KID", "MergeMapper"));
    check("MergeMapper needs SKSE",        hasEdge(g, "MergeMapper", "skse64"));
    check("MergeMapper needs Address Library",
          hasEdge(g, "MergeMapper", "Address Library"));
    check("Address Library needs SKSE",    hasEdge(g, "Address Library", "skse64"));
    check("and nothing points the wrong way",
          !hasEdge(g, "skse64", "MergeMapper"));

    const auto d = deps::layerOf(g);
    check("SKSE is the deepest layer",  d[nodeNamed(g, "skse64")] == 0);
    check("Address Library sits above it", d[nodeNamed(g, "Address Library")] == 1);
    check("MergeMapper above that",     d[nodeNamed(g, "MergeMapper")] == 2);
    check("KID on top",                 d[nodeNamed(g, "KID")] == 3);
}

static void testOneUrlCanBeSeveralRows()
{
    std::cout << "\n[a dependency URL is not unique to one row]\n";
    // MAIN and PATCH from one mod page share a nexusUrl. Resolving with a
    // first-match lookup drops the second edge silently.
    const QList<ModEntry> mods = {
        mk(0, "OAAB Data",       URL_SKSE),
        mk(1, "OAAB Data patch", URL_SKSE),
        mk(2, "Some mod",        URL_MM, true, true, {URL_SKSE}),
    };
    const auto g = deps::buildGraph(mods);
    check("an edge to EACH row sharing the modpage",
          hasEdge(g, "Some mod", "OAAB Data")
              && hasEdge(g, "Some mod", "OAAB Data patch"),
          QString::number(g.edges.size()));

    // The same page written two ways is the same mod.
    const QList<ModEntry> variants = {
        mk(0, "Core Impact Framework", URL_SKSE),
        mk(1, "Sanguine Symphony", URL_MM, true, true,
           {URL_SKSE + QStringLiteral("?tab=files")}),
    };
    const auto g2 = deps::buildGraph(variants);
    check("a ?tab=files URL resolves to the same mod",
          hasEdge(g2, "Sanguine Symphony", "Core Impact Framework"));
    check("and no ghost was invented for it",
          g2.nodes.size() == 2, QString::number(g2.nodes.size()));
}

static void testGhostsAndImpossibleTargets()
{
    std::cout << "\n[dependencies on mods that are not there]\n";
    const QList<ModEntry> mods = {
        mk(0, "Needs something", URL_MM, true, true, {URL_SKSE}),
        mk(1, "Another",         URL_KID, true, true, {URL_SKSE}),
    };
    const auto g = deps::buildGraph(mods);
    int ghosts = 0;
    for (const auto &n : g.nodes) if (n.ghost) ++ghosts;
    check("the absent dependency becomes ONE shared ghost", ghosts == 1,
          QString::number(ghosts));
    check("and both edges survive rather than vanishing", g.edges.size() == 2);

    // A row with no Nexus URL can never be depended upon - the picker cannot
    // offer it - so the canvas must not let the user aim an arrow at it.
    const QList<ModEntry> handAdded = { mk(0, "Hand-added folder", QString()) };
    const auto g3 = deps::buildGraph(handAdded);
    check("a row with no URL cannot be a target", !g3.nodes[0].canBeTarget);
    check("but a row with one can", deps::buildGraph({mk(0, "X", URL_MM)})
                                       .nodes[0].canBeTarget);
}

static void testSectionTravelsToTheNodes()
{
    std::cout << "\n[a node remembers which separator it sits under]\n";
    // The canvas scopes what it draws by separator, and the only place that
    // grouping exists is the snapshot - the graph itself has no idea where the
    // separators are unless the node carries it.
    QList<ModEntry> mods = {
        mk(0, "skse64",      URL_SKSE),
        mk(1, "MergeMapper", URL_MM, true, true, {URL_SKSE}),
    };
    mods[0].section = QStringLiteral("Utility mods");
    mods[1].section = QStringLiteral("SKSE mods");
    const auto g = deps::buildGraph(mods);

    check("each node keeps its own section",
          g.nodes[nodeNamed(g, "skse64")].section == QLatin1String("Utility mods")
       && g.nodes[nodeNamed(g, "MergeMapper")].section == QLatin1String("SKSE mods"));
    // Two thirds of the arrows on the author's real lists cross a boundary
    // like this one, which is why the view cannot draw a section alone.
    check("an edge may cross a section boundary",
          hasEdge(g, "MergeMapper", "skse64"));
}

static void testNoSelfEdge()
{
    std::cout << "\n[a mod cannot depend on itself]\n";
    // A patch auto-linked to its own modpage ends up with DependsOn == its own
    // URL; resolveDependencies already skips that, and so must the graph.
    const auto g = deps::buildGraph({mk(0, "Patch", URL_MM, true, true, {URL_MM})});
    check("no self-edge is drawn", g.edges.isEmpty(),
          QString::number(g.edges.size()));
}

static void testCycleRefusalAndTolerance()
{
    std::cout << "\n[cycles are refused, and survived if already present]\n";
    const QList<ModEntry> mods = {
        mk(0, "A", URL_SKSE),
        mk(1, "B", URL_MM, true, true, {URL_SKSE}),   // B needs A
    };
    const auto g = deps::buildGraph(mods);
    const int A = nodeNamed(g, "A"), B = nodeNamed(g, "B");

    check("A needing B would close a loop", deps::wouldCycle(g, A, B));
    check("but B needing A again is merely redundant",
          !deps::wouldCycle(g, B, A));
    check("nothing may depend on itself", deps::wouldCycle(g, A, A));
    check("out-of-range endpoints are not a cycle",
          !deps::wouldCycle(g, 99, A) && !deps::wouldCycle(g, A, -1));

    // A cycle can still reach the layout - two edges added in separate
    // sessions, or a hand-edited modlist. layerOf must terminate.
    QList<ModEntry> looped = mods;
    looped[0].dependsOn = {URL_MM};        // now A needs B and B needs A
    const auto gl = deps::buildGraph(looped);
    const auto d  = deps::layerOf(gl);
    check("layerOf terminates on a cycle", d.size() == gl.nodes.size());
}


// -- who breaks if I do this -------------------------------------------

// Disable one row by idx and hand back the modified list.
static QList<ModEntry> withDisabled(QList<ModEntry> mods, int idx)
{
    for (ModEntry &m : mods) if (m.idx == idx) m.enabled = false;
    return mods;
}

static void testBreakNamesTheDependent()
{
    std::cout << "\n[disabling a mod names what declared it]\n";
    const QList<ModEntry> before = {
        mk(0, "Lua Physics Engine", URL_BASE),
        mk(1, "Oblivion Style Spellcasting", URL_OTHER, true, true, {URL_BASE}),
    };
    const auto broken = deps::findNewlyBroken(before, withDisabled(before, 0));
    check("one dependent reported", broken.size() == 1,
          QString::number(broken.size()));
    check("and it is named",
          broken.size() == 1
              && broken[0].displayName == "Oblivion Style Spellcasting",
          broken.isEmpty() ? QString() : broken[0].displayName);
    check("with a reason", broken.size() == 1 && !broken[0].nowMissing.isEmpty(),
          broken.isEmpty() ? QString() : broken[0].nowMissing.join(','));
}

static void testBreakSurvivingSiblingIsSilent()
{
    std::cout << "\n[a same-URL sibling still satisfying it says nothing]\n";
    // MAIN and PATCH of one mod page share a nexusUrl. Disabling the PATCH
    // breaks nothing while MAIN is still on - the old hand-rolled URL scan
    // named the dependent anyway, which on a 26-dependent library is the
    // difference between a warning and a nuisance.
    const QList<ModEntry> before = {
        mk(0, "OAAB Data (MAIN)",  URL_BASE),
        mk(1, "OAAB Data (PATCH)", URL_BASE),
        mk(2, "OAAB Grazelands",   URL_OTHER, true, true, {URL_BASE}),
    };
    check("disabling the patch row is silent",
          deps::findNewlyBroken(before, withDisabled(before, 1)).isEmpty());
    check("disabling the main row is silent too, the patch still answers",
          deps::findNewlyBroken(before, withDisabled(before, 0)).isEmpty());

    auto both = withDisabled(before, 0);
    both = withDisabled(both, 1);
    check("but disabling both does report it",
          deps::findNewlyBroken(before, both).size() == 1);
}

static void testBreakAlreadyBrokenNotReported()
{
    std::cout << "\n[a mod that was already broken is not re-reported]\n";
    const QList<ModEntry> before = {
        mk(0, "Base",  URL_BASE, false),                    // already off
        mk(1, "Other", URL_OTHER),
        mk(2, "Dependent", "", true, true, {URL_BASE, URL_OTHER}),
    };
    const auto broken = deps::findNewlyBroken(before, withDisabled(before, 1));
    check("only the newly unmet dependency is reported", broken.size() == 1);
    check("and the label names the one that just went",
          broken.size() == 1 && broken[0].nowMissing.size() == 1
              && broken[0].nowMissing.first().contains("Other"),
          broken.isEmpty() ? QString() : broken[0].nowMissing.join(','));
}

static void testBreakDisabledDependentFlag()
{
    std::cout << "\n[a dependent that is itself off]\n";
    const QList<ModEntry> before = {
        mk(0, "Base", URL_BASE),
        mk(1, "Dependent", URL_OTHER, false, true, {URL_BASE}),   // off
    };
    const auto after = withDisabled(before, 0);
    check("skipped by default - it is not going to load anyway",
          deps::findNewlyBroken(before, after, false).isEmpty());
    check("reported when the caller asks for it (remove does)",
          deps::findNewlyBroken(before, after, true).size() == 1);
}

static void testBreakSelfDependencyIgnored()
{
    std::cout << "\n[a mod declaring its own URL cannot break itself]\n";
    const QList<ModEntry> before = { mk(0, "Solo", URL_BASE, true, true, {URL_BASE}) };
    check("silent", deps::findNewlyBroken(before, withDisabled(before, 0)).isEmpty());
}

static void testBreakOneDependentTwoTargets()
{
    std::cout << "\n[one dependent losing two mods appears once]\n";
    const QList<ModEntry> before = {
        mk(0, "Lua Physics",      URL_BASE),
        mk(1, "Magicka Expanded", URL_OTHER),
        mk(2, "Quickcasting", "", true, true, {URL_BASE, URL_OTHER}),
    };
    auto after = withDisabled(before, 0);
    after = withDisabled(after, 1);
    const auto broken = deps::findNewlyBroken(before, after);
    check("listed once", broken.size() == 1, QString::number(broken.size()));
    check("with both reasons",
          broken.size() == 1 && broken[0].nowMissing.size() == 2,
          broken.isEmpty() ? QString() : broken[0].nowMissing.join(" | "));
}

static void testBreakDegenerateInputs()
{
    std::cout << "\n[degenerate input answers nothing]\n";
    const QList<ModEntry> before = {
        mk(0, "Base", URL_BASE),
        mk(1, "Dependent", URL_OTHER, true, true, {URL_BASE}),
    };
    check("no change means no breakage",
          deps::findNewlyBroken(before, before).isEmpty());
    check("mismatched sizes are refused, not guessed",
          deps::findNewlyBroken(before, {mk(0, "Base", URL_BASE)}).isEmpty());
    check("an empty list is fine", deps::findNewlyBroken({}, {}).isEmpty());
}

static void testBreakClosureReachesSecondLevel()
{
    std::cout << "\n[cascading onto the dependents can break THEIR dependents]\n";
    const QString URL_MID = "https://www.nexusmods.com/morrowind/mods/999";
    const QList<ModEntry> before = {
        mk(0, "A base",   URL_BASE),
        mk(1, "B needs A", URL_MID,  true, true, {URL_BASE}),
        mk(2, "C needs B", URL_OTHER, true, true, {URL_MID}),
    };
    auto disable = [](ModEntry &m) { m.enabled = false; };

    check("the first level alone stops at B",
          deps::findNewlyBroken(before, withDisabled(before, 0)).size() == 1);

    const auto closure = deps::expandBreakageClosure(
        before, withDisabled(before, 0), false, disable);
    check("the closure reaches C as well", closure.size() == 2,
          QString::number(closure.size()));
    check("and names both",
          closure.size() == 2 && closure[0].displayName == "B needs A"
              && closure[1].displayName == "C needs B");
}

static void testBreakClosureTerminatesOnACycle()
{
    std::cout << "\n[a cycle in hand-entered data still terminates]\n";
    const QList<ModEntry> before = {
        mk(0, "A", URL_BASE,  true, true, {URL_OTHER}),
        mk(1, "B", URL_OTHER, true, true, {URL_BASE}),
    };
    auto disable = [](ModEntry &m) { m.enabled = false; };
    const auto closure = deps::expandBreakageClosure(
        before, withDisabled(before, 0), false, disable);
    check("it settles rather than spinning", closure.size() <= 2,
          QString::number(closure.size()));
}

static void testDeclaredDependents()
{
    std::cout << "\n[who declared they need this, satisfied or not]\n";
    const QList<ModEntry> mods = {
        mk(0, "Base", URL_BASE),
        mk(1, "Needs it, on",  URL_OTHER, true,  true, {URL_BASE}),
        mk(2, "Needs it, off", "",        false, true, {URL_BASE}),
        mk(3, "Unrelated",     "",        true,  true, {}),
        // Same mod page as the base and declaring it - the shape
        // autoLinkSameModpage creates when a patch is installed beside its
        // MAIN file. A real dependent, not a self-reference.
        mk(4, "Patch sibling", URL_BASE,  true,  true, {URL_BASE}),
    };
    const auto found = deps::findDeclaredDependents(mods, {0});
    check("every declarer is listed, enabled or not", found.size() == 3,
          QString::number(found.size()));
    check("the unrelated row is not", !found.contains(3));
    check("and a row is never its own dependent", !found.contains(0));

    check("no targets means no answer",
          deps::findDeclaredDependents(mods, {}).isEmpty());
    check("a target with no URL can have no dependents",
          deps::findDeclaredDependents(mods, {3}).isEmpty());
}

static void testDeclaredDependentsNormalisesUrls()
{
    std::cout << "\n[a query-string variant is the same mod page]\n";
    const QList<ModEntry> mods = {
        mk(0, "Base", URL_BASE),
        mk(1, "Dependent", URL_OTHER, true, true, {URL_BASE + "?tab=files"}),
    };
    check("matched through urlKey", deps::findDeclaredDependents(mods, {0}).size() == 1);
    check("urlKey collapses the variants",
          deps::urlKey(URL_BASE) == deps::urlKey(URL_BASE + "?tab=files"),
          deps::urlKey(URL_BASE + "?tab=files"));
}

static void testFindDependentsCombinesDeclaredAndMasters()
{
    std::cout << "\n[findDependents merges declared deps and plugin masters]\n";
    ModEntry optOnly = mk(2, "Alpha Optional", "", true, true, {URL_BASE + "?tab=files"});
    optOnly.optionalDeps = {URL_BASE};
    ModEntry optPlusMaster = mk(4, "Beta Both", "", true, true, {URL_BASE});
    optPlusMaster.optionalDeps = {URL_BASE};

    const QList<ModEntry> mods = {
        mk(0, "Snozz's Resource Pack", URL_BASE),
        mk(1, "Charlie Declared", URL_OTHER, true,  true, {URL_BASE}),
        optOnly,
        mk(3, "Delta Master Only", "",       true,  true, {}),
        optPlusMaster,
        mk(5, "Echo Disabled Master", "",    false, true, {}),
        mk(6, "Unrelated", "",               true,  true, {}),
    };
    QHash<int, deps::ModPlugins> plugins;
    plugins.insert(0, {{"SnozzResources.esp"}, {}});
    plugins.insert(3, {{"Delta.esp"}, {"snozzresources.esp"}});
    plugins.insert(4, {{"Beta.esp"}, {"SnozzResources.esp"}});
    plugins.insert(5, {{"Echo.esp"}, {"SnozzResources.esp"}});
    plugins.insert(6, {{"Unrelated.esp"}, {"Skyrim.esm"}});

    const auto found = deps::findDependents(mods, 0, plugins);
    check("five dependents found, deduped and excluding self/unrelated",
          found.size() == 5, QString::number(found.size()));
    if (found.size() == 5) {
        // Order: enabled hard (Beta, Charlie, Delta) -> enabled optional (Alpha) -> disabled hard (Echo)
        check("1st: enabled hard Beta (deduped)", found[0].idx == 4 && found[0].declared
              && !found[0].optionalOnly
              && found[0].neededMasters == QStringList{"SnozzResources.esp"});
        check("2nd: enabled hard Charlie", found[1].idx == 1 && found[1].declared
              && !found[1].optionalOnly && found[1].neededMasters.isEmpty());
        check("3rd: enabled hard Delta (case-folded master)", found[2].idx == 3 && !found[2].declared
              && !found[2].optionalOnly
              && found[2].neededMasters == QStringList{"SnozzResources.esp"});
        check("4th: enabled optional-only Alpha", found[3].idx == 2 && found[3].declared
              && found[3].optionalOnly && found[3].neededMasters.isEmpty());
        check("5th: disabled hard Echo", found[4].idx == 5 && !found[4].enabled
              && found[4].neededMasters == QStringList{"SnozzResources.esp"});
    }
}

static void testFindDependentsNoUrlAndUnused()
{
    std::cout << "\n[findDependents works without a Nexus URL and reports empty when unused]\n";
    const QList<ModEntry> mods = {
        mk(0, "Manual Resource Pack", ""),
        mk(1, "Consumer", "", true, true, {}),
        mk(2, "Unused Pack", ""),
    };
    QHash<int, deps::ModPlugins> plugins;
    plugins.insert(0, {{"ManualRes.esm"}, {}});
    plugins.insert(1, {{"Consumer.esp"}, {"ManualRes.esm"}});
    plugins.insert(2, {{"UnusedRes.esp"}, {}});

    const auto hit = deps::findDependents(mods, 0, plugins);
    check("master match works even when target has no Nexus URL",
          hit.size() == 1 && hit[0].idx == 1
          && hit[0].neededMasters == QStringList{"ManualRes.esm"});
    check("unused pack returns empty",
          deps::findDependents(mods, 2, plugins).isEmpty());
    check("invalid target index returns empty",
          deps::findDependents(mods, 99, plugins).isEmpty());
}

static void testFindDependentsSkipsSelfProvidedMaster()
{
    std::cout << "\n[a base mod shipping its own plugin does not depend on its translation]\n";
    const QList<ModEntry> mods = {
        mk(0, "Dungeon - Spanish Translation", ""),
        mk(1, "Dungeon", "", true, true, {}),
        mk(2, "Dungeon - Lighting Patch", "", true, true, {}),
    };
    QHash<int, deps::ModPlugins> plugins;
    plugins.insert(0, {{"Dungeon.esp"}, {}});
    plugins.insert(1, {{"Dungeon.esp", "Dungeon - Extra.esp"}, {"Dungeon.esp"}});
    plugins.insert(2, {{"Dungeon - Lighting.esp"}, {"Dungeon.esp"}});

    const auto found = deps::findDependents(mods, 0, plugins);
    check("base mod excluded because it ships Dungeon.esp itself",
          found.size() == 1 && found[0].idx == 2, QString::number(found.size()));
}

static void run_deps_resolver()
{
    testResolveEmptyDepsIsSilent();
    testResolveDisabledTargetNeverFlagged();
    testResolveDepNotInList();
    testResolveDepSatisfied();
    testResolveDepDisabled();
    testResolveOptionalDepIsNotAFault();
    testResolveOptionalDoesNotHideAHardOne();
    testOptionalOnlyQualifiesWhatIsThere();
    testResolveDepNotInstalled();
    testResolveMultipleCandidatesAnySatisfies();
    testResolveSelfUrlSkipped();

    testAutoLinkNoSiblings();
    testAutoLinkMainAdoptsSibling();
    testAutoLinkUpdateTreatedAsBase();
    testAutoLinkPatchInstallDependsOnBase();
    testAutoLinkUnknownCategoryIsDependent();
    testAutoLinkMainWithManySiblings();
    testAutoLinkIgnoresOtherUrls();
    testAutoLinkEmptyUrlNoop();

    testParseModRequirements();
    testParseModNames();
    testV2Chunking();
    testRequirementsPageInfo();
    testSoftOnlyTableStillClassifies();
    testRequirementNotesClassify();
    testMergeTableIntoClassified();
    testParseModInfoKeepsGameId();
    testParseEmptyDescription();
    testParseReadsSections();
    testParseInlineCuesOutrankTheSection();
    testParseClassifiesHits();
    testParseSelfReferenceExcluded();
    testParseDuplicatesDeduped();
    testParseDifferentGameIgnored();
    testParseOrderFirstSeen();

    testHighlightSelectedDepGetsGreen();
    testHighlightUtilityFlipsUserToDep();
    testHighlightNonUtilitySelectionUsesBlue();
    testHighlightEmptySelectedUrlAllNone();
    testHighlightEmptyCandidateUrlCantBeDep();
    testHighlightOutOfRangeSelectionIsSafe();
    testHighlightOutputLengthMatches();
    testGraphBuildsTheReportedChain();
    testOneUrlCanBeSeveralRows();
    testGhostsAndImpossibleTargets();
    testSectionTravelsToTheNodes();
    testNoSelfEdge();
    testCycleRefusalAndTolerance();

    testBreakNamesTheDependent();
    testBreakSurvivingSiblingIsSilent();
    testBreakAlreadyBrokenNotReported();
    testBreakDisabledDependentFlag();
    testBreakSelfDependencyIgnored();
    testBreakOneDependentTwoTargets();
    testBreakDegenerateInputs();
    testBreakClosureReachesSecondLevel();
    testBreakClosureTerminatesOnACycle();
    testDeclaredDependents();
    testDeclaredDependentsNormalisesUrls();
    testFindDependentsCombinesDeclaredAndMasters();
    testFindDependentsNoUrlAndUnused();
    testFindDependentsSkipsSelfProvidedMaster();
}

// -- file_pick: what each file on a mod page is ------------------------
//
// The page that prompted it, verbatim from the picker: Rafael's Shader Pack
// (Morrowind mod 53667) offers a 22.4 MB main file, a 2.3 MB add-on with
// "OpenMW" in its name, and a patch for the add-on. Nothing on screen said
// which was which, and the engine scorer pre-selected the add-on because its
// name mentioned OpenMW and the base file's did not.

static QList<file_pick::FileInfo> rafaelsPage(bool markPrimary = true)
{
    file_pick::FileInfo base;
    base.name      = QStringLiteral("Rafael's Shader Pack 2.0e");
    base.version   = QStringLiteral("2.0e");
    base.category  = QStringLiteral("MAIN");
    base.sizeBytes = 23488102;
    base.isPrimary = markPrimary;

    file_pick::FileInfo pbr;
    pbr.name      = QStringLiteral("Enhanced PBR Lighting for OpenMW 0.49-0.52");
    pbr.version   = QStringLiteral("2.0e");
    pbr.category  = QStringLiteral("MAIN");
    pbr.sizeBytes = 2411724;

    file_pick::FileInfo patch;
    patch.name      = QStringLiteral("Patch For Enhanced PBR Lighting For OpenMW 0.52");
    patch.version   = QStringLiteral("2.0e");
    patch.category  = QStringLiteral("UPDATE");
    patch.sizeBytes = 4096;

    return { base, pbr, patch };
}

// The engine scorer's real verdict on those three names for an OpenMW
// profile: "OpenMW" in the name scores 2, engine-neutral scores 1.
static const QList<int> kRafaelScores = { 1, 2, 2 };

static void testDescribesTheReportedPage()
{
    std::cout << "\nfile_pick::describe:\n";
    const auto files = rafaelsPage();
    const auto notes = file_pick::describe(files);
    check("one note per file", notes.size() == 3);

    check("the page's own download is the mod",
          notes[0].kind == file_pick::Kind::Base);

    check("the second main file is an add-on beside it",
          notes[1].kind == file_pick::Kind::AddOn);
    check("named after the file it sits beside",
          notes[1].detailArg == QLatin1String("Rafael's Shader Pack 2.0e"),
          notes[1].detailArg);

    check("the UPDATE is a patch", notes[2].kind == file_pick::Kind::Patch);
    // The whole point of the pairing: the patch is for the ADD-ON, not for
    // the mod, and its name is the only thing that says so.
    check("the patch is matched to the add-on it patches",
          notes[2].goesOn == 1, QString::number(notes[2].goesOn));
    check("and the name the sentence shows is the add-on's",
          notes[2].detailArg
              == QLatin1String("Enhanced PBR Lighting for OpenMW 0.49-0.52"));
}

static void testNoPrimaryMeansNoRanking()
{
    std::cout << "\nfile_pick::describe with no primary marked:\n";
    const auto notes = file_pick::describe(rafaelsPage(false));
    // Nothing claims to be the page's download, so nothing is an "add-on" to
    // anything - two MAIN files are two MAIN files, said plainly.
    check("neither main file is called the mod",
          notes[0].kind == file_pick::Kind::Main
              && notes[1].kind == file_pick::Kind::Main);
    check("so neither names the other",
          notes[0].detailArg.isEmpty() && notes[1].detailArg.isEmpty());
    check("the patch is still a patch",
          notes[2].kind == file_pick::Kind::Patch && notes[2].goesOn == 1);

    // Two files both flagged primary is a page saying nothing, not a page
    // saying both.
    auto two = rafaelsPage();
    two[1].isPrimary = true;
    const auto n2 = file_pick::describe(two);
    check("two primaries cancel out",
          n2[0].kind == file_pick::Kind::Main
              && n2[1].kind == file_pick::Kind::Main);
}

static void testPatchPairingNeedsARealName()
{
    std::cout << "\nfile_pick::describe patch pairing:\n";
    file_pick::FileInfo core;
    core.name      = QStringLiteral("Core");
    core.category  = QStringLiteral("MAIN");
    core.isPrimary = true;
    file_pick::FileInfo patch;
    patch.name     = QStringLiteral("Hotfix for the core meshes");
    patch.category = QStringLiteral("UPDATE");
    const auto notes = file_pick::describe({ core, patch });
    // "Core" appears inside half the names on any page. A short one-word name
    // identifies nothing, so the patch says it is a patch and stops there.
    check("a one-word file name does not claim the patch",
          notes[1].goesOn == -1, QString::number(notes[1].goesOn));
    check("so the wording has no name to drop in",
          notes[1].detailArg.isEmpty());

    file_pick::FileInfo old;
    old.name     = QStringLiteral("Rafael's Shader Pack 1.9");
    old.category = QStringLiteral("OLD_VERSION");
    file_pick::FileInfo misc;
    misc.name     = QStringLiteral("Config tool");
    misc.category = QStringLiteral("MISCELLANEOUS");
    file_pick::FileInfo opt;
    opt.name      = QStringLiteral("Alternative colours");
    opt.category  = QStringLiteral("OPTIONAL");
    const auto rest = file_pick::describe({ old, misc, opt });
    check("an archived upload is called an older version",
          rest[0].kind == file_pick::Kind::Old);
    check("a miscellaneous file is neither main nor patch",
          rest[1].kind == file_pick::Kind::Other);
    check("an optional file says the mod works without it",
          rest[2].kind == file_pick::Kind::Optional);
}

static void testDefaultIndexPrefersTheModItself()
{
    std::cout << "\nfile_pick::defaultIndex:\n";
    const auto files = rafaelsPage();
    const auto notes = file_pick::describe(files);

    // The reported bug in one assertion: the add-on outscores the base file
    // 2-to-1 on the engine heuristic, and must still lose to the page's own
    // main download.
    check("the mod itself wins over a higher-scoring add-on",
          file_pick::defaultIndex(files, notes, kRafaelScores) == 0,
          QString::number(file_pick::defaultIndex(files, notes, kRafaelScores)));

    // With nothing marked primary there is no such answer, and the engine
    // score is all that is left - the old behaviour, kept.
    const auto loose = rafaelsPage(false);
    check("without a primary the engine score decides again",
          file_pick::defaultIndex(loose, file_pick::describe(loose), kRafaelScores) == 1);

    // A main download built for the wrong engine is still the wrong file.
    check("a negative engine score overrules the primary",
          file_pick::defaultIndex(files, notes, { -1, 2, 2 }) == 1);

    // Defaulting to a patch installs a fragment of a mod.
    {
        auto twoPatches = rafaelsPage(false);
        twoPatches[1].category = QStringLiteral("UPDATE");
        const auto n = file_pick::describe(twoPatches);
        check("a patch is never the opening selection",
              file_pick::defaultIndex(twoPatches, n, { 1, 9, 9 }) == 0);
    }

    // A page of nothing but patches still has to open on something.
    {
        QList<file_pick::FileInfo> only;
        for (auto f : rafaelsPage(false)) {
            f.category = QStringLiteral("UPDATE");
            only.append(f);
        }
        const auto n = file_pick::describe(only);
        const int idx = file_pick::defaultIndex(only, n, {});
        check("an all-patch page selects a real row", idx >= 0 && idx < only.size(),
              QString::number(idx));
    }

    check("an empty list is index 0, not a crash",
          file_pick::defaultIndex({}, {}, {}) == 0);
    check("missing scores are treated as no opinion",
          file_pick::defaultIndex(files, notes, {}) == 0);
}

static void testPlainDescription()
{
    std::cout << "\nfile_pick::plainDescription:\n";
    check("a line break becomes a space",
          file_pick::plainDescription("Main file.<br />Install first.")
              == QLatin1String("Main file. Install first."),
          file_pick::plainDescription("Main file.<br />Install first."));
    check("markup does not run words together",
          file_pick::plainDescription("<b>Requires</b><i>the main file</i>")
              == QLatin1String("Requires the main file"),
          file_pick::plainDescription("<b>Requires</b><i>the main file</i>"));
    check("entities are decoded",
          file_pick::plainDescription("Rafael&#39;s pack &amp; patch")
              == QLatin1String("Rafael's pack & patch"),
          file_pick::plainDescription("Rafael&#39;s pack &amp; patch"));
    // &amp;lt; must decode to "&lt;", not all the way to a "<" that then
    // looks like markup the stripper already ran past.
    check("a double-encoded entity only decodes once",
          file_pick::plainDescription("&amp;lt;b&amp;gt;")
              == QLatin1String("&lt;b&gt;"),
          file_pick::plainDescription("&amp;lt;b&amp;gt;"));
    check("whitespace collapses",
          file_pick::plainDescription("  a\n\n   b  ") == QLatin1String("a b"));
    check("empty stays empty", file_pick::plainDescription(QString()).isEmpty());

    const QString longText = QStringLiteral("word ").repeated(200);
    const QString cut = file_pick::plainDescription(longText, 40);
    check("a long description is cut", cut.size() <= 44, QString::number(cut.size()));
    check("and cut at a word, not mid-word", cut.endsWith(QLatin1String("word...")), cut);
    check("a short one is untouched",
          file_pick::plainDescription("Short.", 40) == QLatin1String("Short."));
}


// The second page that prompted this: Skyrim's SKSE64, which ships one build
// per store because the GOG release of the game is a different executable.
//
//   Skyrim Script Extender (SKSE64) GOG    [v2.2.6]  MAIN  0.9 MB
//   Skyrim Script Extender (SKSE64) Steam  [v2.3.0]  MAIN  0.9 MB   <- primary
//
// The picker labelled the GOG one "separate add-on" and offered no hint that
// the choice was about which shop the game came from.

static QList<file_pick::FileInfo> sksePage()
{
    file_pick::FileInfo gog;
    gog.name      = QStringLiteral("Skyrim Script Extender (SKSE64) GOG");
    gog.version   = QStringLiteral("2.2.6");
    gog.category  = QStringLiteral("MAIN");
    gog.sizeBytes = 944128;

    file_pick::FileInfo steam;
    steam.name        = QStringLiteral("Skyrim Script Extender (SKSE64) Steam");
    steam.version     = QStringLiteral("2.3.0");
    steam.category    = QStringLiteral("MAIN");
    steam.sizeBytes   = 944640;
    steam.isPrimary   = true;
    steam.description =
        QStringLiteral("Compatible with Skyrim Special Edition 1.7.99 from Steam");

    return { gog, steam };
}

static void testStoreBuildsAreNotAddOns()
{
    using game_store::Store;
    std::cout << "\nfile_pick::describe with a build per store:\n";
    const auto files = sksePage();
    const auto notes = file_pick::describe(files);

    check("each build is tied to its store",
          notes[0].store == Store::Gog && notes[1].store == Store::Steam);

    // The reported bug: the primary flag made the other store's build look
    // like an extra, when it is the same mod for a different game exe.
    check("the other store's build is not an add-on",
          notes[0].kind != file_pick::Kind::AddOn);
    check("it is a complete download in its own right",
          notes[0].kind == file_pick::Kind::Main);
    check("and nothing names it after the primary",
          notes[0].detailArg.isEmpty());
    check("the primary is still the page's own download",
          notes[1].kind == file_pick::Kind::Base);

    // A store word needs a counterpart to mean anything. On a page with one
    // file that happens to say "Steam", it is just a word.
    {
        auto lone = sksePage();
        lone.removeAt(0);
        file_pick::FileInfo preset;
        preset.name     = QStringLiteral("Steam Deck performance preset");
        preset.category = QStringLiteral("OPTIONAL");
        lone.append(preset);
        const auto n = file_pick::describe(lone);
        check("one store named on a page is no choice at all",
              n[0].store == Store::Unknown && n[1].store == Store::Unknown);
    }

    // Same store twice is not a choice either.
    {
        auto both = sksePage();
        both[0].name = QStringLiteral("Skyrim Script Extender (SKSE64) Steam AE");
        const auto n = file_pick::describe(both);
        check("two builds for the same shop are not store variants",
              n[0].store == Store::Unknown && n[1].store == Store::Unknown);
    }
}

static void testTheUsersOwnStoreDecides()
{
    using game_store::Store;
    std::cout << "\nfile_pick::defaultIndex with a build per store:\n";
    const auto files = sksePage();
    const auto notes = file_pick::describe(files);

    // The whole point. The author flagged the Steam build as the page's
    // download; for somebody who bought the game on GOG that flag is wrong,
    // and the file it points at loads nothing.
    check("a GOG copy opens on the GOG build, primary flag or not",
          file_pick::defaultIndex(files, notes, {}, Store::Gog) == 0,
          QString::number(file_pick::defaultIndex(files, notes, {}, Store::Gog)));
    check("a Steam copy opens on the Steam build",
          file_pick::defaultIndex(files, notes, {}, Store::Steam) == 1);
    check("knowing nothing falls back to the page's own answer",
          file_pick::defaultIndex(files, notes, {}, Store::Unknown) == 1);

    // Knowing the shop does not license installing a fragment: a patch is
    // still never the opening selection, even the right shop's patch.
    {
        auto page = sksePage();
        page[0].category = QStringLiteral("UPDATE");
        const auto n = file_pick::describe(page);
        check("the right store's patch is still a patch",
              file_pick::defaultIndex(page, n, {}, Store::Gog) == 1);
    }

    // Nor a build for the wrong engine, which is a harder no than a store.
    check("a negative engine score still overrules the store",
          file_pick::defaultIndex(files, notes, { -1, 1 }, Store::Gog) == 1);

    // A store we have no build for leaves the page's own answer standing.
    {
        auto page = sksePage();
        page.removeAt(0);
        const auto n = file_pick::describe(page);
        check("a store with no build here changes nothing",
              file_pick::defaultIndex(page, n, {}, Store::Gog) == 0);
    }
}

// --- the rate-limit reading -------------------------------------------------
//
// The headers are the only thing standing between the app and spending an
// allowance it cannot see. The discipline being pinned here is that not
// knowing reads as -1 and never as nothing-left: a renamed header must leave
// the app behaving as it did before it read any, not refusing to send
// requests the user is entitled to.

static QHash<QByteArray, QByteArray> rlHeaders(int hourly, int daily)
{
    QHash<QByteArray, QByteArray> h;
    h.insert("X-RL-Hourly-Limit", "500");
    h.insert("X-RL-Hourly-Remaining", QByteArray::number(hourly));
    h.insert("X-RL-Hourly-Reset", "2026-11-21T13:00:00Z");
    h.insert("X-RL-Daily-Limit", "20000");
    h.insert("X-RL-Daily-Remaining", QByteArray::number(daily));
    h.insert("X-RL-Daily-Reset", "2026-11-22T00:00:00Z");
    return h;
}

static void testRateLimitHeadersRead()
{
    std::cout << "\n[rate limit: a reply that carries the headers]\n";
    const QDateTime now = QDateTime::currentDateTime();
    const NexusRateLimit rl = NexusClient::parseRateLimit(rlHeaders(420, 19000), now);
    check("the reading counts as taken", rl.known());
    check("the hourly numbers come through",
          rl.hourlyRemaining == 420 && rl.hourlyLimit == 500);
    check("the daily numbers too",
          rl.dailyRemaining == 19000 && rl.dailyLimit == 20000);
    check("the binding allowance is the smaller one", rl.remaining() == 420);
    check("and it resets when that one does",
          rl.resetsAt() == QDateTime::fromString(QStringLiteral("2026-11-21T13:00:00Z"),
                                                 Qt::ISODate).toUTC());

    const NexusRateLimit dayBound = NexusClient::parseRateLimit(rlHeaders(400, 12), now);
    check("when the daily one is the smaller, it binds instead",
          dayBound.remaining() == 12);
    check("and that is the reset that matters",
          dayBound.resetsAt() == QDateTime::fromString(QStringLiteral("2026-11-22T00:00:00Z"),
                                                       Qt::ISODate).toUTC());
}

static void testRateLimitAbsentOrGarbledReadsAsUnknown()
{
    std::cout << "\n[rate limit: nothing to read, or nonsense]\n";
    const QDateTime now = QDateTime::currentDateTime();

    const NexusRateLimit none = NexusClient::parseRateLimit({}, now);
    check("a reply with no such headers is not a reading", !none.known());
    check("and reports an unknown allowance, not an empty one",
          none.remaining() == -1);
    check("with no reset to promise", !none.resetsAt().isValid());

    QHash<QByteArray, QByteArray> junk;
    junk.insert("X-RL-Hourly-Remaining", "not a number");
    junk.insert("X-RL-Hourly-Reset", "whenever");
    const NexusRateLimit bad = NexusClient::parseRateLimit(junk, now);
    check("an unparseable count is unknown rather than zero",
          bad.remaining() == -1);
    check("an unparseable reset is simply not known", !bad.resetsAt().isValid());

    // The whole point, stated as a test: if Nexus renames a header tomorrow,
    // the app must carry on as it did for years before it read any of them.
    check("an unknown allowance never stops a run",
          !update_budget::stopForQuota(none.remaining()));
}

// The case of the names, which is the whole reason the allowance reading did
// nothing in production for a release: HTTP/2 requires lowercase field names
// and Qt reports what the wire carried, so a byte-exact lookup against the
// documented capitalisation matched nothing. Measured with a probe against
// the real host - all 16 names of a real reply came back lowercase. Both
// shapes have to find the same numbers now.
static void testRateLimitHeaderNamesAreCaseInsensitive()
{
    std::cout << "\n[rate limit: the case of the header names]\n";
    const QDateTime now = QDateTime::currentDateTime();

    QHash<QByteArray, QByteArray> wire;   // as HTTP/2 delivers them
    wire.insert("x-rl-hourly-limit", "500");
    wire.insert("x-rl-hourly-remaining", "420");
    wire.insert("x-rl-hourly-reset", "2026-11-21T13:00:00Z");
    wire.insert("x-rl-daily-limit", "20000");
    wire.insert("x-rl-daily-remaining", "19000");
    wire.insert("x-rl-daily-reset", "2026-11-22T00:00:00Z");
    const NexusRateLimit lower = NexusClient::parseRateLimit(wire, now);
    check("lowercase names are read, which is what the server sends",
          lower.known() && lower.hourlyRemaining == 420 && lower.dailyLimit == 20000,
          QString::number(lower.hourlyRemaining));
    check("and give the same binding allowance as the documented spelling",
          lower.remaining() == NexusClient::parseRateLimit(rlHeaders(420, 19000), now)
                                   .remaining());
    check("the reset comes through too, not just the counts",
          lower.resetsAt() == QDateTime::fromString(QStringLiteral("2026-11-21T13:00:00Z"),
                                                    Qt::ISODate).toUTC());

    QHash<QByteArray, QByteArray> shouty;
    shouty.insert("X-RL-HOURLY-REMAINING", "7");
    check("any case at all, so no protocol version can break this again",
          NexusClient::parseRateLimit(shouty, now).remaining() == 7);

    QHash<QByteArray, QByteArray> ra;
    ra.insert("retry-after", "90");
    check("Retry-After is folded the same way",
          NexusClient::parseRateLimit(ra, now).retryAfterSecs == 90);
}

// The reset times, in the shape a real reply carries them. Copied verbatim
// from a 200 on users/validate.json: a space where ISO-8601 wants a T and a
// numeric offset where RFC 2822 wants a weekday, so neither format the first
// version tried could parse one, and resetsAt() was never valid in
// production. The 429 message's "try again at" was the visible half of that.
static void testResetTimesInTheShapeNexusSends()
{
    std::cout << "\n[rate limit: the reset times a real reply carries]\n";
    const QDateTime now = QDateTime::currentDateTime();
    QHash<QByteArray, QByteArray> h;
    h.insert("x-rl-hourly-limit", "2000");
    h.insert("x-rl-hourly-remaining", "1999");
    h.insert("x-rl-hourly-reset", "2026-11-22 21:00:00 +0000");
    h.insert("x-rl-daily-limit", "20000");
    h.insert("x-rl-daily-remaining", "20000");
    h.insert("x-rl-daily-reset", "2026-11-23 20:09:08 +0000");

    const NexusRateLimit rl = NexusClient::parseRateLimit(h, now);
    check("the hourly reset is understood at all", rl.hourlyReset.isValid());
    check("and it is the moment Nexus named, in UTC",
          rl.hourlyReset == QDateTime::fromString(QStringLiteral("2026-11-22T21:00:00Z"),
                                                  Qt::ISODate).toUTC(),
          rl.hourlyReset.toString(Qt::ISODate));
    // The offset is read, not dropped: dropping it would land an hour out
    // wherever the machine is not on UTC.
    check("the daily one too, to the second",
          rl.dailyReset == QDateTime::fromString(QStringLiteral("2026-11-23T20:09:08Z"),
                                                 Qt::ISODate).toUTC(),
          rl.dailyReset.toString(Qt::ISODate));
    check("so the binding allowance can say when it frees up",
          rl.resetsAt().isValid() && rl.resetsAt() == rl.hourlyReset);

    // The documented shapes still work, in case a proxy rewrites them.
    QHash<QByteArray, QByteArray> iso;
    iso.insert("x-rl-hourly-remaining", "5");
    iso.insert("x-rl-hourly-reset", "2026-11-22T21:00:00Z");
    check("an ISO-8601 reset is still accepted",
          NexusClient::parseRateLimit(iso, now).hourlyReset.isValid());
}

// The bulk endpoint that turns a 409-request check into one request plus a
// handful. Body copied from a real reply, 2026-11-22.
static void testUpdatedModsParse()
{
    std::cout << "\n[update sweep: the one-request-per-game reply]\n";
    const QByteArray real = R"([{"mod_id":42138,"latest_file_update":1795180708,"latest_mod_activity":1795180761},
         {"mod_id":43208,"latest_file_update":1428001680,"latest_mod_activity":1795010620}])";
    const auto m = NexusClient::parseUpdatedMods(real);
    check("a real reply parses", m.has_value());
    check("every mod it names is there", m && m->size() == 2);
    check("and carries the later of its two stamps",
          m && m->value(42138) == 1795180761 && m->value(43208) == 1795010620,
          QString::number(m ? m->value(42138) : -1));
    check("a mod it does not name is simply absent", m && !m->contains(99999));

    // An empty array is a real answer - nothing changed - and must not read
    // as a failure, or the sweep would fall back to asking about everything
    // on exactly the quiet week it helps most.
    const auto empty = NexusClient::parseUpdatedMods("[]");
    check("an empty list is an answer, not a failure",
          empty.has_value() && empty->isEmpty());

    // Anything else is "learned nothing", which the caller turns into
    // asking about every mod.
    check("an object instead of an array is no answer",
          !NexusClient::parseUpdatedMods(R"({"mod_id":1})").has_value());
    check("so is a 403 page or any other junk",
          !NexusClient::parseUpdatedMods("<html>nope</html>").has_value());
    check("and so is nothing at all", !NexusClient::parseUpdatedMods({}).has_value());
}

// Who still has to be asked one by one. Every uncertainty resolves to "ask":
// asking too much costs requests, asking too little hides an update.
static void testSweepDecidesWhoToAsk()
{
    std::cout << "\n[update sweep: who still needs a request]\n";
    using update_sweep::mustAsk;
    const QDateTime now  = QDateTime::currentDateTime();
    const QDateTime hour = now.addSecs(-3600);
    const QDateTime old  = now.addDays(-40);
    const qint64    recent = now.addSecs(-600).toSecsSinceEpoch();
    const qint64    older  = now.addDays(-10).toSecsSinceEpoch();

    check("a mod the list does not name is left alone",
          !mustAsk(hour, now, true, false, 0));
    check("one it names, that moved since we looked, is asked",
          mustAsk(hour, now, true, true, recent));
    check("one it names, that moved before we looked, is left alone",
          !mustAsk(hour, now, true, true, older));

    // Everything below is a reason the list cannot be trusted for this row.
    check("no usable list means ask, as every build before this one did",
          mustAsk(hour, now, false, false, 0));
    check("a row never checked is asked",
          mustAsk(QDateTime(), now, true, false, 0));
    check("a row last checked before the window the list covers is asked",
          mustAsk(old, now, true, false, 0));
    check("a stamp in the future is asked, not trusted",
          mustAsk(now.addDays(1), now, true, false, 0));
    // The boundary itself, which is what a month-long gap turns on.
    check("just inside the window is still filtered",
          !mustAsk(now.addSecs(-(update_sweep::kPeriodCoveredSecs - 60)), now,
                   true, false, 0));
    check("just outside it is asked",
          mustAsk(now.addSecs(-(update_sweep::kPeriodCoveredSecs + 60)), now,
                  true, false, 0));
}

static void testRetryAfterInBothShapes()
{
    std::cout << "\n[rate limit: Retry-After, seconds or a date]\n";
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-11-21T12:00:00Z"),
                                                Qt::ISODate).toUTC();
    QHash<QByteArray, QByteArray> secs;
    secs.insert("Retry-After", "90");
    check("seconds are taken as seconds",
          NexusClient::parseRateLimit(secs, now).retryAfterSecs == 90);
    check("and that alone counts as a reading",
          NexusClient::parseRateLimit(secs, now).known());

    QHash<QByteArray, QByteArray> date;
    date.insert("Retry-After", "2026-11-21T12:05:00Z");
    check("a date is turned into the seconds until it",
          NexusClient::parseRateLimit(date, now).retryAfterSecs == 300,
          QString::number(NexusClient::parseRateLimit(date, now).retryAfterSecs));

    QHash<QByteArray, QByteArray> past;
    past.insert("Retry-After", "2026-11-21T11:00:00Z");
    check("a date already gone asks for no wait",
          NexusClient::parseRateLimit(past, now).retryAfterSecs == 0);
}

static void run_rate_limit()
{
    testRateLimitHeadersRead();
    testRateLimitHeaderNamesAreCaseInsensitive();
    testResetTimesInTheShapeNexusSends();
    testUpdatedModsParse();
    testSweepDecidesWhoToAsk();
    testRateLimitAbsentOrGarbledReadsAsUnknown();
    testRetryAfterInBothShapes();
}

static void run_file_pick()
{
    testDescribesTheReportedPage();
    testNoPrimaryMeansNoRanking();
    testPatchPairingNeedsARealName();
    testDefaultIndexPrefersTheModItself();
    testStoreBuildsAreNotAddOns();
    testTheUsersOwnStoreDecides();
    testPlainDescription();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    run_nexus_client();
    run_deps_resolver();
    run_file_pick();
    run_rate_limit();

    std::cout << "\n"
              << s_passed << " passed, "
              << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
