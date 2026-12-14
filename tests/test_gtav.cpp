// Grand Theft Auto V Enhanced: where a mod's files go, and the two things the
// profile refuses to do.
//
// The game says nothing when any of this is wrong - it has no mod load path of
// its own, so a file in the wrong place is simply never read and the deploy
// reports success. That is the failure this suite exists to catch, and it is
// why two of these tests are about NOT writing something: a dlclist.xml with
// no seed would leave the game's own 92 packs unloaded, and an in-archive
// asset routed on a guess would look installed and do nothing.
//
// The layout facts come off the real install (Steam 3240220, exe at the root,
// update/update.rpf, 92 packs in update/x64/dlcpacks); the loader facts off
// the Script Hook V distribution, whose zip carries BOTH loaders - xinput1_4
// for Enhanced, dinput8 for Legacy.

#include "gtav_mods.h"

#include "game_adapter.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

using bethesda_deploy::DeploySource;

void writeFile(const QString &path, const QByteArray &bytes = "x")
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(bytes);
        f.close();
    }
}

// The game's own dlclist.xml, in the shape the real one has.
QByteArray vanillaList(const QStringList &packs)
{
    QByteArray xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<SMandatoryPacksData>\n  <Paths>\n";
    for (const QString &p : packs)
        xml += "    <Item>dlcpacks:/" + p.toUtf8() + "/</Item>\n";
    xml += "  </Paths>\n</SMandatoryPacksData>\n";
    return xml;
}

// "destSubdir [onlyFiles]" per source, for a failure message.
QString describe(const QList<DeploySource> &sources)
{
    QStringList lines;
    for (const DeploySource &s : sources)
        lines << s.destSubdir + " [" + s.onlyFiles.join(',') + "]";
    lines.sort();
    return lines.join(" | ");
}

// Is there a source placing `file` into `dest`?
bool places(const QList<DeploySource> &sources, const QString &dest, const QString &file)
{
    for (const DeploySource &s : sources)
        if (s.destSubdir == dest && s.onlyFiles.contains(file)) return true;
    return false;
}

void testTheLoaderStackIsRequiredAndNeverOurs()
{
    std::cout << "\n[the loader stack: required in the game, refused in a mod]\n";
    QTemporaryDir t;
    const QString root = t.filePath("game");
    QDir().mkpath(root);

    check("a vanilla install is reported as unmodded",
          gtav::missingStack(root).size() == 2 && !gtav::stackPresent(root),
          gtav::missingStack(root).join(','));

    writeFile(root + "/OpenRPF.asi");
    check("OpenRPF alone is not enough - nothing would load it",
          gtav::missingStack(root) == QStringList{QStringLiteral("xinput1_4.dll")},
          gtav::missingStack(root).join(','));

    writeFile(root + "/xinput1_4.dll");
    check("OpenRPF plus the Enhanced loader is a modded install", gtav::stackPresent(root));

    // The older shape some setups still run, which OpenRPF 0.1 shipped.
    const QString alt = t.filePath("game-dsound");
    QDir().mkpath(alt);
    writeFile(alt + "/OpenRPF.asi");
    writeFile(alt + "/dsound.dll");
    check("dsound.dll counts as the loader too", gtav::stackPresent(alt));

    check("an empty path is not an install", !gtav::stackPresent(QString()));

    // And the other direction: a mod that ships one.
    const QString mod = t.filePath("mod");
    writeFile(mod + "/TrainerV.asi");
    check("a mod with only an .asi plugin ships no loader",
          gtav::loaderPayload(mod).isEmpty(), gtav::loaderPayload(mod).join(','));

    writeFile(mod + "/bin/ScriptHookV.dll");
    writeFile(mod + "/DINPUT8.DLL");
    check("the loaders it ships are named, however spelled and however deep",
          gtav::loaderPayload(mod) ==
              QStringList{QStringLiteral("DINPUT8.DLL"), QStringLiteral("bin/ScriptHookV.dll")},
          gtav::loaderPayload(mod).join(','));

    check("a folder that is not there has no payload",
          gtav::loaderPayload(t.filePath("absent")).isEmpty());

    check("the seeded list names the loaders with the pages they come from",
          gtav::forbiddenSeed().size() == 4 &&
              gtav::forbiddenSeed().first().url.contains(QLatin1String("dev-c.com")));
}

void testPackNaming()
{
    std::cout << "\n[an add-on pack's folder name]\n";

    check("a bare dlc.rpf is named after the mod",
          gtav::packNameFor(QStringLiteral("dlc.rpf"), QStringLiteral("Dodge Charger")) ==
              QStringLiteral("dodge_charger"),
          gtav::packNameFor(QStringLiteral("dlc.rpf"), QStringLiteral("Dodge Charger")));

    check("a pack folder of its own wins over the mod's name",
          gtav::packNameFor(QStringLiteral("charger/dlc.rpf"), QStringLiteral("Some Download")) ==
              QStringLiteral("charger"));

    check("the game's own layout folders never name a pack",
          gtav::packNameFor(QStringLiteral("mods/update/x64/dlcpacks/dlc.rpf"),
                            QStringLiteral("My Car")) == QStringLiteral("my_car"));

    check("a pack under dlcpacks/ is named by its own folder",
          gtav::packNameFor(QStringLiteral("dlcpacks/mycar/dlc.rpf"), QStringLiteral("zip")) ==
              QStringLiteral("mycar"));

    check("a name with nothing usable in it still gets one",
          gtav::packNameFor(QStringLiteral("dlc.rpf"), QStringLiteral("!!!")) ==
              QStringLiteral("pack"));

    check("the slug keeps to what dlclist.xml can name",
          gtav::packSlug(QStringLiteral(" Añejo 2.0 (Fast!) ")) == QStringLiteral("aejo_2_0_fast"),
          gtav::packSlug(QStringLiteral(" Añejo 2.0 (Fast!) ")));
}

void testContentGoesUnderModsAndCodeAtTheRoot()
{
    std::cout << "\n[content under mods/, code at the install root]\n";
    QTemporaryDir t;

    // A mod shipping a bare pack plus a script plugin, the commonest shape.
    const QString car = t.filePath("Charger");
    writeFile(car + "/dlc.rpf");
    writeFile(car + "/readme.txt");
    QStringList claimed;
    QList<DeploySource> s = gtav::sourcesFor(QStringLiteral("Charger"), car, &claimed);
    check("a bare dlc.rpf goes to the dlcpacks path under mods/",
          s.size() == 1 && places(s, QStringLiteral("mods/update/x64/dlcpacks/charger"),
                                  QStringLiteral("dlc.rpf")),
          describe(s));
    check("only the pack file is claimed; the readme overlays as it is",
          claimed == QStringList{QStringLiteral("dlc.rpf")}, claimed.join(','));

    // An author who ships the full game path: overlaid as-is it would write
    // over the game's OWN update/x64/dlcpacks, not override it.
    const QString full = t.filePath("FullPath");
    writeFile(full + "/update/x64/dlcpacks/supercar/dlc.rpf");
    s = gtav::sourcesFor(QStringLiteral("FullPath"), full, &claimed);
    check("an update/ tree is redirected under mods/, never onto the game's own",
          s.size() == 1 && places(s, QStringLiteral("mods/update/x64/dlcpacks/supercar"),
                                  QStringLiteral("dlc.rpf")),
          describe(s));

    // A prebuilt replacement archive - OpenRPF's own documented contract.
    const QString archive = t.filePath("NVE");
    writeFile(archive + "/x64a.rpf");
    writeFile(archive + "/update.rpf");
    s = gtav::sourcesFor(QStringLiteral("NVE"), archive, &claimed);
    check("a replacement archive goes to mods/ by the name the game knows it by",
          s.size() == 2 && places(s, QStringLiteral("mods"), QStringLiteral("x64a.rpf")) &&
              places(s, QStringLiteral("mods"), QStringLiteral("update.rpf")),
          describe(s));

    // A mod that already aims at mods/ is left exactly where it is.
    const QString aimed = t.filePath("Aimed");
    writeFile(aimed + "/mods/update/update.rpf");
    s = gtav::sourcesFor(QStringLiteral("Aimed"), aimed, &claimed);
    check("a mods/ tree of the mod's own is not touched", s.isEmpty() && claimed.isEmpty(),
          describe(s));

    // Code: nothing to do, which is the point of the overlay install root.
    const QString code = t.filePath("Trainer");
    writeFile(code + "/TrainerV.asi");
    writeFile(code + "/scripts/Menyoo.dll");
    s = gtav::sourcesFor(QStringLiteral("Trainer"), code, &claimed);
    check("an .asi and a scripts/ payload need no routing at all",
          s.isEmpty() && claimed.isEmpty(), describe(s));

    check("a folder that is not there places nothing",
          gtav::sourcesFor(QStringLiteral("x"), t.filePath("absent")).isEmpty());

    // Two packs in one download keep distinct folders rather than one burying
    // the other.
    const QString two = t.filePath("TwoCars");
    writeFile(two + "/dlcpacks/car/dlc.rpf");
    writeFile(two + "/other/car/dlc.rpf");
    s = gtav::sourcesFor(QStringLiteral("TwoCars"), two, &claimed);
    QSet<QString> dests;
    for (const DeploySource &src : s) dests.insert(src.destSubdir);
    check("two packs that would collide get two folders", s.size() == 2 && dests.size() == 2,
          describe(s));
}

void testOnlyPlacedContent()
{
    std::cout << "\n[is there anything left to overlay?]\n";
    QTemporaryDir t;

    const QString pack = t.filePath("JustAPack");
    writeFile(pack + "/dlc.rpf");
    writeFile(pack + "/readme.txt");
    check("a pack with a readme beside it is all placed",
          gtav::onlyPlacedContent(pack));

    const QString mixed = t.filePath("Mixed");
    writeFile(mixed + "/dlc.rpf");
    writeFile(mixed + "/TrainerV.asi");
    check("a pack shipped with an .asi still has something to overlay",
          !gtav::onlyPlacedContent(mixed));

    check("an empty folder is not 'all placed'",
          !gtav::onlyPlacedContent(t.filePath("nothing")));
}

void testInArchiveAssetsAreReportedNotGuessed()
{
    std::cout << "\n[in-archive assets: reported, never routed on a guess]\n";
    QTemporaryDir t;

    const QString handling = t.filePath("HandlingV");
    writeFile(handling + "/handling.meta");
    writeFile(handling + "/vehicles.meta");
    writeFile(handling + "/readme.txt");
    check("a handling mod's files are named",
          gtav::inArchiveAssets(handling) ==
              QStringList{QStringLiteral("handling.meta"), QStringLiteral("vehicles.meta")},
          gtav::inArchiveAssets(handling).join(','));

    QStringList claimed;
    const QList<DeploySource> s = gtav::sourcesFor(QStringLiteral("HandlingV"), handling, &claimed);
    check("and NOT placed: a guessed override path would look installed and do nothing",
          s.isEmpty() && claimed.isEmpty(), describe(s));

    // A file the author already aimed at an override path is the author's
    // choice, not ours to report.
    const QString aimed = t.filePath("Aimed");
    writeFile(aimed + "/mods/update/update.rpf/common/data/handling.meta");
    check("one already under a mods/ path of its own is not reported",
          gtav::inArchiveAssets(aimed).isEmpty(), gtav::inArchiveAssets(aimed).join(','));
}

void testDlcListIsSeededNeverInvented()
{
    std::cout << "\n[dlclist.xml: extended from the game's own, or not written]\n";

    const QByteArray vanilla = vanillaList({QStringLiteral("mp2023_01"), QStringLiteral("patchday1ng")});

    const QByteArray with = gtav::dlcListWith(vanilla, {QStringLiteral("charger")});
    check("a new pack is added last, after the game's own",
          with.contains("<Item>dlcpacks:/charger/</Item>") &&
              with.indexOf("charger") > with.indexOf("patchday1ng") &&
              with.contains("</Paths>"),
          QString::fromUtf8(with));

    check("the game's own entries all survive",
          with.contains("dlcpacks:/mp2023_01/") && with.contains("dlcpacks:/patchday1ng/"));

    check("a pack already named is not added twice",
          gtav::dlcListWith(vanilla, {QStringLiteral("mp2023_01")}) == vanilla);

    check("a backslash spelling counts as already named",
          gtav::dlcListWith(QByteArray("<Paths>\n<Item>dlcpacks:\\mycar\\</Item>\n</Paths>"),
                            {QStringLiteral("mycar")})
              .contains("dlcpacks:\\mycar\\"));

    // The rule that matters: never invent one.
    check("nothing to seed from means nothing is written, not a fresh list",
          gtav::dlcListWith(QByteArray(), {QStringLiteral("charger")}).isEmpty());
    check("a file that is not a pack list is not extended",
          gtav::dlcListWith(QByteArray("<html>not a list</html>"), {QStringLiteral("charger")})
              .isEmpty());
}

void testGeneratedListRefusesHonestly()
{
    std::cout << "\n[the generated dlclist.xml, and the two refusals]\n";
    QTemporaryDir t;
    const QString root    = t.filePath("game");
    const QString staging = t.filePath("staging");
    QDir().mkpath(root);

    check("an install with no packs deployed needs no list",
          gtav::withGenerated({}, root, staging).packs.isEmpty());

    // A deployment has placed one pack.
    writeFile(root + "/mods/update/x64/dlcpacks/charger/dlc.rpf");
    check("the deployed pack is found", gtav::deployedPacks(root) ==
                                           QStringList{QStringLiteral("charger")},
          gtav::deployedPacks(root).join(','));

    gtav::setLooseOverrideProven(false);
    gtav::Generated made = gtav::withGenerated({}, root, staging);
    check("while the loose override is unproven, nothing is written and it says why",
          made.added == 0 && made.sources.isEmpty() &&
              made.blocked.contains(QLatin1String("has not been verified")),
          made.blocked);

    gtav::setLooseOverrideProven(true);
    made = gtav::withGenerated({}, root, staging);
    check("with no dlclist.xml to seed from, it names the one step it cannot take",
          made.added == 0 && made.sources.isEmpty() &&
              made.blocked.contains(QLatin1String("CodeWalker")),
          made.blocked);

    // The human has extracted it once.
    writeFile(root + "/" + QString::fromLatin1(gtav::kDlcListRel),
              vanillaList({QStringLiteral("mp2023_01")}));
    made = gtav::withGenerated({}, root, staging);
    check("now it is written, as one more source the deploy places",
          made.added == 1 && made.sources.size() == 1 && made.blocked.isEmpty(),
          made.blocked + " added=" + QString::number(made.added));
    check("and it goes to the override path, not over the game's own archive",
          made.sources.value(0).destSubdir ==
                  QStringLiteral("mods/update/update.rpf/common/data") &&
              made.sources.value(0).onlyFiles == QStringList{QStringLiteral("dlclist.xml")},
          made.sources.value(0).destSubdir);

    QFile written(QDir(staging).filePath(QString::fromLatin1(gtav::kDlcListRel)));
    check("the staged file carries both the game's pack and the new one",
          written.open(QIODevice::ReadOnly) && [&] {
              const QByteArray b = written.readAll();
              return b.contains("dlcpacks:/mp2023_01/") && b.contains("dlcpacks:/charger/");
          }());

    // A second run with the pack already named adds nothing and says nothing.
    writeFile(root + "/" + QString::fromLatin1(gtav::kDlcListRel),
              vanillaList({QStringLiteral("mp2023_01"), QStringLiteral("charger")}));
    made = gtav::withGenerated({}, root, staging);
    check("a list that already names every pack is left alone",
          made.added == 0 && made.sources.isEmpty() && made.blocked.isEmpty(), made.blocked);

    gtav::setLooseOverrideProven(false);   // leave the default as it was found
}

void testTheAdapter()
{
    std::cout << "\n[the profile: read off the real install, not guessed]\n";
    const GameAdapter *a = GameAdapterRegistry::find(gtav::gameId());
    check("the profile is registered under the id the module names", a != nullptr);
    if (!a) return;

    check("Steam app id", a->steamAppId() == QStringLiteral("3240220"));
    check("the folder, the exe and the launcher are the install's own",
          a->steamLayout().folder == QStringLiteral("Grand Theft Auto V Enhanced") &&
              a->steamLayout().exe == QStringLiteral("GTA5_Enhanced.exe") &&
              a->steamLayout().launcher == QStringLiteral("PlayGTAV.exe"),
          a->steamLayout().folder + "/" + a->steamLayout().exe);

    // The exe is at the install root, so the deploy root is that folder and
    // the game root is the same - the default ".." would name steamapps/common.
    check("it is an install-root overlay game",
          a->dataSubdir() == QStringLiteral(".") &&
              a->gameRootFromData() == QStringLiteral(".") && a->overlayDeploy());

    check("the module's routing is switched on for it", a->isGtaV());
    check("and for nothing else",
          !GameAdapterRegistry::find(QStringLiteral("morrowind"))->isGtaV());

    // A download from either Nexus section belongs to this one install.
    check("the Legacy section is aliased onto this profile",
          GameAdapterRegistry::findByNexusDomain(QStringLiteral("gta5")) == a &&
              GameAdapterRegistry::findByNexusDomain(QStringLiteral("gta5enhanced")) == a);
    check("a file from the Legacy section counts as this profile's",
          GameAdapterRegistry::primaryNexusDomain(QStringLiteral("gta5")) ==
              QStringLiteral("gta5enhanced"));

    // Writing a plugin list or sorting with LOOT would both be nonsense here.
    check("it is not a plugin-list game", a->loadOrderStyle() == LoadOrderStyle::Unknown &&
                                             a->lootSlug().isEmpty());
    check("unpinned until a real deploy has been through it", !a->pinned());
    check("the game folders it must not move things out of include mods/ and scripts/",
          a->gameFolders().contains(QStringLiteral("mods")) &&
              a->gameFolders().contains(QStringLiteral("scripts")));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("nerevarine-test");
    QCoreApplication::setApplicationName("gtav-test");
    QStandardPaths::setTestModeEnabled(true);   // isolate QSettings access

    testTheAdapter();
    testTheLoaderStackIsRequiredAndNeverOurs();
    testPackNaming();
    testContentGoesUnderModsAndCodeAtTheRoot();
    testOnlyPlacedContent();
    testInArchiveAssetsAreReportedNotGuessed();
    testDlcListIsSeededNeverInvented();
    testGeneratedListRefusesHonestly();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
