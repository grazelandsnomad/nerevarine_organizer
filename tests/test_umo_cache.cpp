// test_umo_cache - the parsing half of the umo import (GitHub issue #4).
//
// Every fixture below is REAL. The mod records are three entries taken
// verbatim from https://modding-openmw.com/api/lists/i-heart-vanilla, which
// is the data umo syncs and then dumps, and the `umo info` text is the shape
// umo's own src/subcmds.py prints. umo is not installed on the machine this
// was written on, so the fixtures are the only place the real thing appears;
// inventing them would have made the tests agree with the implementation
// rather than with umo.
//
// The three were picked because each proves a different thing:
//
//   Patch for Purists  the easy case, where the folder and the file sanitize
//                      to the same string
//   Jammings Off       the case that breaks the easy assumption: file_name is
//                      "Jammings_off", so the path is JammingsOff/Jammingsoff
//   Install OpenMW     not a mod at all - an instruction with a null
//                      file_name and a relative url

#include "test_harness.h"
#include "umo_cache.h"

#include <QCoreApplication>

#include <iostream>

namespace {

// Three records from i-heart-vanilla, fields trimmed to the ones read.
const QByteArray kDump = R"JSON([
  {
    "name": "Install OpenMW",
    "url": "/getting-started/install/",
    "category": "FirstSteps",
    "dir": "InstallOpenMW",
    "slug": "install-openmw",
    "data_paths": [],
    "plugins": [],
    "download_info": [ { "file_name": null, "extract_to": "InstallOpenMW" } ]
  },
  {
    "name": "Patch for Purists",
    "url": "https://www.nexusmods.com/morrowind/mods/45096",
    "category": "PatchesFixesandConsistency",
    "dir": "PatchforPurists",
    "slug": "patch-for-purists",
    "data_paths": ["PatchforPurists"],
    "plugins": ["Patch for Purists.esm"],
    "download_info": [ { "file_name": "Patch for Purists",
                         "extract_to": "PatchforPurists" } ]
  },
  {
    "name": "Jammings Off",
    "url": "https://www.nexusmods.com/morrowind/mods/44523",
    "category": "PatchesFixesandConsistency",
    "dir": "JammingsOff",
    "slug": "jammings-off",
    "data_paths": ["JammingsOff/Jammings off(v1.1)/ver1.0(only_Xnif_files)/Data Files"],
    "plugins": [],
    "download_info": [ { "file_name": "Jammings_off",
                         "extract_to": "JammingsOff" } ]
  }
])JSON";

void testSanitizeMatchesUmo()
{
    std::cout << "\n[umo: sanitize deletes exactly what umo's deletes]\n";
    using umo_cache::sanitize;
    check("spaces go", sanitize(QStringLiteral("Patch for Purists"))
                           == QStringLiteral("PatchforPurists"),
          sanitize(QStringLiteral("Patch for Purists")));
    check("underscores go, case stays",
          sanitize(QStringLiteral("Jammings_off")) == QStringLiteral("Jammingsoff"),
          sanitize(QStringLiteral("Jammings_off")));
    // All eight characters umo strips, and nothing else.
    check("the whole strip set",
          sanitize(QStringLiteral("a b-c_d(e)f'g.h:i")) == QStringLiteral("abcdefghi"),
          sanitize(QStringLiteral("a b-c_d(e)f'g.h:i")));
    check("other punctuation is kept",
          sanitize(QStringLiteral("Mod!+v2[x]")) == QStringLiteral("Mod!+v2[x]"),
          sanitize(QStringLiteral("Mod!+v2[x]")));
    check("non-ASCII survives",
          sanitize(QStringLiteral("Veloth's Ärmour")) == QStringLiteral("VelothsÄrmour"),
          sanitize(QStringLiteral("Veloth's Ärmour")));
    check("a name that is all punctuation sanitizes away",
          sanitize(QStringLiteral(" -_.:")).isEmpty());
}

void testArchivePathUsesBothNames()
{
    std::cout << "\n[umo: the folder and the file sanitize different strings]\n";
    using umo_cache::archiveRelPath;
    check("the easy case, where they agree",
          archiveRelPath(QStringLiteral("Patch for Purists"),
                         QStringLiteral("Patch for Purists"))
              == QStringLiteral("PatchforPurists/PatchforPurists.archive"),
          archiveRelPath(QStringLiteral("Patch for Purists"),
                         QStringLiteral("Patch for Purists")));
    // The one that catches deriving one name from the other.
    check("and the case that does not",
          archiveRelPath(QStringLiteral("Jammings Off"),
                         QStringLiteral("Jammings_off"))
              == QStringLiteral("JammingsOff/Jammingsoff.archive"),
          archiveRelPath(QStringLiteral("Jammings Off"),
                         QStringLiteral("Jammings_off")));
    // The version is appended as it came, dots included: helper.py writes
    // f"{a}_{version}.archive", and the file umo 0.11.5 really put down for
    // MOMW Lua Settings is MOMWLuaSettings_4.9.1.archive (2026-12-30).
    check("a version goes before the extension, unsanitized, as umo writes it",
          archiveRelPath(QStringLiteral("Patch for Purists"),
                         QStringLiteral("Patch for Purists"),
                         QStringLiteral("4.0.1"))
              == QStringLiteral("PatchforPurists/PatchforPurists_4.0.1.archive"),
          archiveRelPath(QStringLiteral("Patch for Purists"),
                         QStringLiteral("Patch for Purists"),
                         QStringLiteral("4.0.1")));
    check("the real one: MOMW Lua Settings at 4.9.1",
          archiveRelPath(QStringLiteral("MOMW Lua Settings"),
                         QStringLiteral("MOMW Lua Settings"),
                         QStringLiteral("4.9.1"))
              == QStringLiteral("MOMWLuaSettings/MOMWLuaSettings_4.9.1.archive"),
          archiveRelPath(QStringLiteral("MOMW Lua Settings"),
                         QStringLiteral("MOMW Lua Settings"),
                         QStringLiteral("4.9.1")));
    // Never a path that would point at the archive-cache root itself.
    check("an empty mod name gives nothing, not a bare file",
          archiveRelPath(QString(), QStringLiteral("x")).isEmpty());
    check("an empty file name gives nothing, not a bare folder",
          archiveRelPath(QStringLiteral("x"), QString()).isEmpty());
}

void testParseInfo()
{
    std::cout << "\n[umo: reading the paths out of `umo info`]\n";
    // The shape subcmds.py:info prints, Nexus lines and trailing warning
    // included, because those are really there and must be stepped over.
    const QString out = QStringLiteral(
        "Nexus account:\t\tsomeone\n"
        "premium:\t\tno\n"
        "version:\t\tumo-0.4.15\n"
        "cache dir:\t\t/home/u/.cache/umomwd\n"
        "config dir:\t\t/home/u/.config/umomwd\n"
        "basepath dir:\t\t/home/u/games/OpenMWMods\n"
        "tes3cmd executable:\ttes3cmd\n"
        "\nSupport for optional features:\n"
        "imagemagick support:\tyes\n"
        "Most of these paths can be updated by running 'umo reconfig'\n");
    const umo_cache::Paths p = umo_cache::parseInfo(out);
    check("it is valid", p.isValid());
    check("cache dir", p.cacheDir == QStringLiteral("/home/u/.cache/umomwd"), p.cacheDir);
    check("basepath dir",
          p.basePath == QStringLiteral("/home/u/games/OpenMWMods"), p.basePath);
    check("version", p.version == QStringLiteral("umo-0.4.15"), p.version);
    check("archive-cache hangs off the cache dir",
          p.archiveCacheDir() == QStringLiteral("/home/u/.cache/umomwd/archive-cache"),
          p.archiveCacheDir());

    // Output that is not umo's must not read as a usable answer.
    const umo_cache::Paths junk =
        umo_cache::parseInfo(QStringLiteral("bash: umo: command not found\n"));
    check("a shell error is not a cache dir", !junk.isValid(), junk.cacheDir);
    check("and neither is nothing at all", !umo_cache::parseInfo(QString()).isValid());
}

void testParseDump()
{
    std::cout << "\n[umo: reading a modlist dump]\n";
    QString err;
    const QList<umo_cache::Mod> mods = umo_cache::parseDump(kDump, &err);
    check("no error", err.isEmpty(), err);
    check("all three records are kept, in list order", mods.size() == 3,
          QString::number(mods.size()));
    if (mods.size() != 3) return;

    check("order is the list's", mods[0].name == QStringLiteral("Install OpenMW")
              && mods[1].name == QStringLiteral("Patch for Purists")
              && mods[2].name == QStringLiteral("Jammings Off"));

    // The instruction entry is kept but has nothing to install.
    check("an instruction has no archive", !mods[0].isDownloadable());
    check("and its relative url is not offered as a mod page",
          !umo_cache::isUsableModPageUrl(mods[0].url), mods[0].url);

    const umo_cache::Mod &pfp = mods[1];
    check("a real mod is downloadable", pfp.isDownloadable());
    check("its archive path", pfp.archives.size() == 1
              && pfp.archives[0].relPath
                     == QStringLiteral("PatchforPurists/PatchforPurists.archive"),
          pfp.archives.isEmpty() ? QString() : pfp.archives[0].relPath);
    check("its Nexus page is usable as a hint",
          umo_cache::isUsableModPageUrl(pfp.url), pfp.url);
    check("plugins come through",
          pfp.plugins == QStringList{QStringLiteral("Patch for Purists.esm")});
    check("category comes through",
          pfp.category == QStringLiteral("PatchesFixesandConsistency"));

    check("the mismatched-name mod resolves correctly",
          mods[2].archives.size() == 1
              && mods[2].archives[0].relPath
                     == QStringLiteral("JammingsOff/Jammingsoff.archive"),
          mods[2].archives.isEmpty() ? QString() : mods[2].archives[0].relPath);
}

void testParseDumpRefusesJunk()
{
    std::cout << "\n[umo: a dump that is not one]\n";
    QString err;
    // An unknown modlist makes umo print NOTHING. That is a wrong name, not
    // a broken install, so it is an empty answer rather than an error - the
    // caller tells the user there is no such list.
    check("nothing at all is an empty list, not an error",
          umo_cache::parseDump(QByteArray(), &err).isEmpty() && err.isEmpty(), err);
    check("whitespace likewise",
          umo_cache::parseDump("  \n ", &err).isEmpty() && err.isEmpty(), err);

    umo_cache::parseDump("not json at all", &err);
    check("broken json says so", !err.isEmpty(), err);
    umo_cache::parseDump("{\"mods\":[]}", &err);
    check("an object where an array belongs says so", !err.isEmpty(), err);
    // A record with no name cannot become a row.
    err.clear();
    check("a nameless record is dropped",
          umo_cache::parseDump("[{\"url\":\"https://x/1\"}]", &err).isEmpty()
              && err.isEmpty(), err);
}

void testResolveAgainstTheCache()
{
    std::cout << "\n[umo: matching a list against what was actually downloaded]\n";
    const QList<umo_cache::Mod> mods = umo_cache::parseDump(kDump);

    // Everything present. The instruction entry must not appear at all.
    {
        const auto picks = umo_cache::resolve(mods, [](const QString &rel) {
            return QStringLiteral("/cache/archive-cache/") + rel;
        });
        check("instructions are dropped, mods are kept", picks.size() == 2,
              QString::number(picks.size()));
        if (picks.size() == 2) {
            check("in the list's order",
                  picks[0].mod.name == QStringLiteral("Patch for Purists")
                      && picks[1].mod.name == QStringLiteral("Jammings Off"));
            check("both complete", picks[0].complete && picks[1].complete);
            check("with absolute paths",
                  picks[0].paths == QStringList{
                      QStringLiteral("/cache/archive-cache/PatchforPurists/"
                                     "PatchforPurists.archive")},
                  picks[0].paths.join(QLatin1Char(',')));
        }
    }

    // Nothing downloaded: still listed, so a curated list is shown whole,
    // but nothing claims to be installable.
    {
        const auto picks =
            umo_cache::resolve(mods, [](const QString &) { return QString(); });
        check("a cache with none of them still lists them", picks.size() == 2);
        check("and none is complete",
              !picks[0].complete && !picks[1].complete);
        check("with no paths to install", picks[0].paths.isEmpty());
    }

    // One downloaded, one not - the case the dialog greys out.
    {
        const auto picks = umo_cache::resolve(mods, [](const QString &rel) {
            return rel.startsWith(QStringLiteral("PatchforPurists/"))
                       ? QStringLiteral("/c/") + rel
                       : QString();
        });
        check("the fetched one is complete", picks[0].complete);
        check("the unfetched one is not", !picks[1].complete);
    }

    // A mod with two downloads and only one fetched is NOT installable as
    // the list intends, so it counts as incomplete rather than half-offered.
    {
        umo_cache::Mod two;
        two.name = QStringLiteral("Two Parter");
        two.archives = {{QStringLiteral("a"), QStringLiteral("TwoParter/a.archive")},
                        {QStringLiteral("b"), QStringLiteral("TwoParter/b.archive")}};
        const auto picks = umo_cache::resolve({two}, [](const QString &rel) {
            return rel.endsWith(QStringLiteral("a.archive")) ? QStringLiteral("/c/a")
                                                             : QString();
        });
        check("half a mod is incomplete",
              picks.size() == 1 && !picks[0].complete && picks[0].paths.size() == 1);
    }

    check("a null finder does not crash and finds nothing",
          umo_cache::resolve(mods, nullptr).size() == 2
              && !umo_cache::resolve(mods, nullptr)[0].complete);
}

void testDefaultCacheDir()
{
    std::cout << "\n[umo: where the cache is when umo cannot be asked]\n";
    const QString d = umo_cache::defaultCacheDir();
    check("it ends in umomwd", d.endsWith(QStringLiteral("/umomwd")), d);
    check("and is absolute", d.startsWith(QLatin1Char('/')), d);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    std::cout << "=== umo cache tests ===\n";
    testSanitizeMatchesUmo();
    testArchivePathUsesBothNames();
    testParseInfo();
    testParseDump();
    testParseDumpRefusesJunk();
    testResolveAgainstTheCache();
    testDefaultCacheDir();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
