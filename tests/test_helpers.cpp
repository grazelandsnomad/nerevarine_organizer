// The small pure helpers nothing else covered: a Windows program's view of a
// Linux folder, the stem of a Nexus download folder, the lines of an engine's
// load-order file, the AppImage environment scrub, and the reboot heuristic.
//
// Each is a handful of lines that several callers lean on, and each has a
// rule in its header that only reads as obvious once it is written down. The
// anchoring in caseless::resolve, the "what the player left out stays out" of
// mod_order::merge and the _ORIG restore in subprocess::childEnvironment are
// all load-bearing and all silent when wrong.

#include "caseless_fs.h"
#include "mod_order_list.h"
#include "nexus_name.h"
#include "reboot_check.h"
#include "subprocess.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

void touch(const QString &path)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write("x");
}

// ===== caseless_fs =====

void testCaselessResolvesComponentByComponent()
{
    std::cout << "\n[caseless: a path spelled any way resolves to the one on disk]\n";
    QTemporaryDir tmp;
    const QString root = tmp.path();
    touch(root + "/Meshes/DynDOLOD/lod/tree.nif");
    touch(root + "/textures/Terrain/map.dds");

    check("the exact spelling",
          caseless::resolve(root, QStringLiteral("Meshes/DynDOLOD/lod/tree.nif"))
              == root + "/Meshes/DynDOLOD/lod/tree.nif",
          caseless::resolve(root, QStringLiteral("Meshes/DynDOLOD/lod/tree.nif")));
    // The case the module exists for: two mods, two spellings, one folder as
    // far as the game is concerned.
    check("every component folded, and the answer is the disk's own spelling",
          caseless::resolve(root, QStringLiteral("meshes/dyndolod/LOD/TREE.NIF"))
              == root + "/Meshes/DynDOLOD/lod/tree.nif",
          caseless::resolve(root, QStringLiteral("meshes/dyndolod/LOD/TREE.NIF")));
    check("a folder resolves as well as a file",
          caseless::resolve(root, QStringLiteral("TEXTURES/terrain"))
              == root + "/textures/Terrain");
    check("a component that is nowhere gives nothing, not a half path",
          caseless::resolve(root, QStringLiteral("meshes/nothere/tree.nif")).isEmpty());
    check("and so does a root that does not exist",
          caseless::resolve(root + QStringLiteral("/gone"), QStringLiteral("a")).isEmpty());
    check("an empty root is not the filesystem root",
          caseless::resolve(QString(), QStringLiteral("etc")).isEmpty());

    check("exists() agrees with resolve()",
          caseless::exists(root, QStringLiteral("MESHES/dyndolod"))
              && !caseless::exists(root, QStringLiteral("meshes/dyndolod/none")));

    // An exact spelling must win even when a folded one is there too, or the
    // answer would depend on the order a directory happens to list in.
    touch(root + "/Both/a.txt");
    touch(root + "/both/b.txt");
    check("the exact spelling wins when both are on disk",
          caseless::resolve(root, QStringLiteral("both/b.txt")) == root + "/both/b.txt",
          caseless::resolve(root, QStringLiteral("both/b.txt")));
}

void testCaselessFilesMatchesWithoutCase()
{
    std::cout << "\n[caseless: listing a folder's files by a folded wildcard]\n";
    QTemporaryDir tmp;
    const QString root = tmp.path();
    touch(root + "/Data/SKSE/Plugins/Foo.DLL");
    touch(root + "/Data/SKSE/Plugins/bar.dll");
    touch(root + "/Data/SKSE/Plugins/notes.txt");

    QStringList got = caseless::files(root, QStringLiteral("data/skse/plugins"),
                                      QStringLiteral("*.dll"));
    got.sort();
    check("both spellings of the suffix come back, as the disk spells the names",
          got == QStringList({QStringLiteral("Foo.DLL"), QStringLiteral("bar.dll")}),
          got.join(QLatin1Char(',')));
    check("files only, not the folder's other contents",
          !got.contains(QStringLiteral("notes.txt")));
    check("an empty rel lists the root itself",
          caseless::files(root, QString(), QStringLiteral("*.dll")).isEmpty());
    check("a directory that is not there gives nothing",
          caseless::files(root, QStringLiteral("data/none"), QStringLiteral("*")).isEmpty());
    // A file where a directory was asked for is not a directory.
    check("a file is not a folder to list",
          caseless::files(root, QStringLiteral("data/skse/plugins/bar.dll"),
                          QStringLiteral("*")).isEmpty());
}

// ===== nexus_name =====

void testNexusNameStem()
{
    std::cout << "\n[nexus_name: the stem of a Nexus download folder]\n";
    // The header's own example: the same mod, added twice.
    check("the -<id>-<version>-<stamp> tail comes off",
          nexusNameStem(QStringLiteral("OAAB_Data-49042-2-5-1-1764958680"))
              == QStringLiteral("OAAB_Data"),
          nexusNameStem(QStringLiteral("OAAB_Data-49042-2-5-1-1764958680")));
    check("a folder with no tail is its own stem",
          nexusNameStem(QStringLiteral("OAAB_Data")) == QStringLiteral("OAAB_Data"));
    // The rule is "a hyphen followed by a digit", so a hyphen inside a name
    // survives as long as a letter follows it - which is what keeps the two
    // halves of a hyphenated mod name together.
    check("a hyphen inside a name is kept",
          nexusNameStem(QStringLiteral("Graphic Herbalism - MWSE"))
              == QStringLiteral("Graphic Herbalism - MWSE"),
          nexusNameStem(QStringLiteral("Graphic Herbalism - MWSE")));
    check("and the tail still comes off such a name",
          nexusNameStem(QStringLiteral("Graphic Herbalism - MWSE-46599-1-0"))
              == QStringLiteral("Graphic Herbalism - MWSE"),
          nexusNameStem(QStringLiteral("Graphic Herbalism - MWSE-46599-1-0")));
    // Known limit, pinned rather than fixed: a mod whose own name carries a
    // "-<digit>" loses the rest. Both copies reduce the same way, which is
    // all the matching needs.
    check("a name with a number after a hyphen is cut there, and consistently",
          nexusNameStem(QStringLiteral("Mod-2-Pack"))
                  == nexusNameStem(QStringLiteral("Mod-2-Pack-12345-1-0"))
              && nexusNameStem(QStringLiteral("Mod-2-Pack")) == QStringLiteral("Mod"),
          nexusNameStem(QStringLiteral("Mod-2-Pack")));
    check("an empty name is empty", nexusNameStem(QString()).isEmpty());
}

// ===== mod_order_list =====

void testModOrderMerge()
{
    std::cout << "\n[mod_order: ours last, and nothing the player left out comes back]\n";
    const QStringList ours{QStringLiteral("OurA"), QStringLiteral("OurB")};

    // No file yet: everything was loading, so the game's own order is named
    // first and ours goes after it.
    {
        const QStringList got =
            mod_order::merge(nullptr, {QStringLiteral("Workshop1")},
                             {QStringLiteral("ByHand1")}, ours);
        check("with no file, workshop then by-hand then ours",
              got == QStringList({QStringLiteral("Workshop1"), QStringLiteral("ByHand1"),
                                  QStringLiteral("OurA"), QStringLiteral("OurB")}),
              got.join(QLatin1Char(',')));
    }

    // A file exists: it is the player's own list, and what they left out of
    // it stays out. This is the half that must not be "helpfully" widened.
    {
        const QStringList existing{QStringLiteral("Kept2"), QStringLiteral("Kept1")};
        const QStringList got = mod_order::merge(&existing,
                                                 {QStringLiteral("WorkshopNotListed")},
                                                 {QStringLiteral("ByHandNotListed")}, ours);
        check("the file's entries stay, in the file's order",
              got.mid(0, 2) == existing, got.join(QLatin1Char(',')));
        check("what the player left out is not put back",
              !got.contains(QStringLiteral("WorkshopNotListed"))
                  && !got.contains(QStringLiteral("ByHandNotListed")),
              got.join(QLatin1Char(',')));
        check("and ours is last", got.mid(2) == ours, got.join(QLatin1Char(',')));
    }

    // Both games are Windows programs and their files are read as such.
    {
        const QStringList existing{QStringLiteral("oura"), QStringLiteral("Other")};
        const QStringList got = mod_order::merge(&existing, {}, {}, ours);
        check("one of ours already in the file is not named twice",
              got == QStringList({QStringLiteral("Other"), QStringLiteral("OurA"),
                                  QStringLiteral("OurB")}),
              got.join(QLatin1Char(',')));
    }
    {
        const QStringList existing{QStringLiteral("  Spaced  "), QString(),
                                   QStringLiteral("Dup"), QStringLiteral("dup")};
        const QStringList got = mod_order::merge(&existing, {}, {}, {});
        check("lines are trimmed, blanks dropped, duplicates folded",
              got == QStringList({QStringLiteral("Spaced"), QStringLiteral("Dup")}),
              got.join(QLatin1Char(',')));
    }
    {
        const QStringList empty;
        check("an empty file names only ours",
              mod_order::merge(&empty, {}, {}, ours) == ours);
        check("and nothing at all is nothing",
              mod_order::merge(nullptr, {}, {}, {}).isEmpty());
    }
}

// ===== subprocess =====

void testChildEnvironmentScrub()
{
    std::cout << "\n[subprocess: the AppImage Qt env is handed back to a child]\n";
    // Outside an AppImage the environment is passed through untouched: a dev
    // build and a distro package must see what they were started with.
    const QProcessEnvironment plain = subprocess::childEnvironment();
    check("outside an AppImage, PATH is the real one",
          plain.value(QStringLiteral("PATH"))
              == QProcessEnvironment::systemEnvironment().value(QStringLiteral("PATH")));

    // Inside one, linuxdeploy's AppRun points LD_LIBRARY_PATH and the plugin
    // paths at the squashfs and keeps the originals in _ORIG twins. A child
    // that inherits ours resolves libQt6Core from inside our bundle, which is
    // the ABI mismatch this exists to prevent - LOOT and the OpenMW launcher
    // have both regressed on it.
    const QByteArray noAppImage = qgetenv("APPIMAGE");
    const QByteArray noAppDir   = qgetenv("APPDIR");
    qputenv("APPIMAGE", "/tmp/fake.AppImage");
    qputenv("APPDIR",   "/tmp/fake.AppImage.mount");
    qputenv("LD_LIBRARY_PATH", "/tmp/fake.AppImage.mount/usr/lib");
    qputenv("LD_LIBRARY_PATH_ORIG", "/usr/lib/real");
    qputenv("QT_PLUGIN_PATH", "/tmp/fake.AppImage.mount/usr/plugins");
    qputenv("QT_PLUGIN_PATH_ORIG", "");
    // AppRun only PREPENDS its shim, so there is no _ORIG for this one: the
    // rule is "drop what is under APPDIR, keep what the user put there".
    qputenv("LD_PRELOAD",
            "/tmp/fake.AppImage.mount/usr/lib/shim.so:/home/u/mine.so");

    const QProcessEnvironment e = subprocess::childEnvironment();
    check("the _ORIG value is restored over ours",
          e.value(QStringLiteral("LD_LIBRARY_PATH")) == QStringLiteral("/usr/lib/real"),
          e.value(QStringLiteral("LD_LIBRARY_PATH")));
    // An empty _ORIG means the variable was not set before the AppImage did,
    // so the child must not see one either - an empty QT_PLUGIN_PATH is not
    // the same as none.
    check("an empty _ORIG unsets the variable rather than blanking it",
          !e.contains(QStringLiteral("QT_PLUGIN_PATH")),
          e.value(QStringLiteral("QT_PLUGIN_PATH")));
    check("the preload shim under APPDIR is dropped and the user's is kept",
          e.value(QStringLiteral("LD_PRELOAD")) == QStringLiteral("/home/u/mine.so"),
          e.value(QStringLiteral("LD_PRELOAD")));

    // Only ours is dropped: with nothing under APPDIR, LD_PRELOAD is left
    // exactly as it was rather than emptied.
    qputenv("LD_PRELOAD", "/home/u/mine.so");
    check("a preload that is all the user's own survives untouched",
          subprocess::childEnvironment().value(QStringLiteral("LD_PRELOAD"))
              == QStringLiteral("/home/u/mine.so"));
    qputenv("LD_PRELOAD", "/tmp/fake.AppImage.mount/usr/lib/shim.so");
    check("and one that is all ours is removed, not left blank",
          !subprocess::childEnvironment().contains(QStringLiteral("LD_PRELOAD")));

    for (const char *v : {"LD_LIBRARY_PATH", "LD_LIBRARY_PATH_ORIG", "QT_PLUGIN_PATH",
                          "QT_PLUGIN_PATH_ORIG", "LD_PRELOAD"})
        qunsetenv(v);
    if (noAppImage.isEmpty()) qunsetenv("APPIMAGE"); else qputenv("APPIMAGE", noAppImage);
    if (noAppDir.isEmpty())   qunsetenv("APPDIR");   else qputenv("APPDIR", noAppDir);
}

// ===== reboot_check =====

void testRebootPending()
{
    std::cout << "\n[reboot_check: the running kernel has no modules on disk]\n";
    QTemporaryDir tmp;
    const QString marker = tmp.filePath("reboot-required");
    const QString roots  = tmp.filePath("roots");
    QDir().mkpath(roots + "/usr-lib-modules/7.4.0-6-cachyos");

    const QStringList moduleRoots{roots + "/usr-lib-modules", roots + "/lib-modules"};

    check("modules for the running kernel: nothing is pending",
          !reboot_check::pending({marker}, QStringLiteral("7.4.0-6-cachyos"), moduleRoots));
    // The Arch case: pacman replaced the modules of the kernel still running.
    check("no folder for it anywhere: a reboot is due",
          reboot_check::pending({marker}, QStringLiteral("7.5.0-1-cachyos"), moduleRoots));
    // A second root answering is enough - this is what keeps NixOS quiet.
    QDir().mkpath(roots + "/lib-modules/7.5.0-1-cachyos");
    check("a second root answering is enough",
          !reboot_check::pending({marker}, QStringLiteral("7.5.0-1-cachyos"), moduleRoots));

    // Debian says so outright, and that beats the module check.
    touch(marker);
    check("the marker file alone means pending",
          reboot_check::pending({marker}, QStringLiteral("7.4.0-6-cachyos"), moduleRoots));
    QFile::remove(marker);

    check("not knowing what is running is not evidence that it is stale",
          !reboot_check::pending({marker}, QString(), moduleRoots));
    // No roots at all is the sandbox case the header warns about; it answers
    // "pending", which is why the setting to switch the gate off exists.
    check("with no roots to look in it says pending, as documented",
          reboot_check::pending({}, QStringLiteral("7.4.0-6-cachyos"), {}));

    check("the real markers are the Debian pair",
          reboot_check::defaultMarkers()
              == QStringList({QStringLiteral("/run/reboot-required"),
                              QStringLiteral("/var/run/reboot-required")}),
          reboot_check::defaultMarkers().join(QLatin1Char(',')));
    check("and the real roots carry the two NixOS ones",
          reboot_check::defaultModuleRoots().size() == 4
              && reboot_check::defaultModuleRoots().at(0)
                     == QStringLiteral("/usr/lib/modules")
              && reboot_check::defaultModuleRoots().join(QLatin1Char(','))
                     .contains(QStringLiteral("booted-system")),
          reboot_check::defaultModuleRoots().join(QLatin1Char(',')));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    std::cout << "=== helper module tests ===\n";
    testCaselessResolvesComponentByComponent();
    testCaselessFilesMatchesWithoutCase();
    testNexusNameStem();
    testModOrderMerge();
    testChildEnvironmentScrub();
    testRebootPending();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
