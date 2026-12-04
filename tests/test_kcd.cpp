// Kingdom Come: Deliverance mods: which folder under Mods/ a mod is given, and
// what of it goes there.
//
// The game says nothing when this is wrong. A mod one folder too deep, or
// under a name that is not its id, is simply not loaded - so the shapes mods
// are packaged in are pinned here, against Warhorse's modding wiki and what
// the Vortex extensions for both games do. No real install has been through
// any of it.

#include "kcd_mods.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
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

// The second game's manifest, as its modding tools write one.
QByteArray manifest(const QByteArray &name, const QByteArray &modid = {})
{
    QByteArray xml = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<kcd_mod>\n  <info>\n";
    xml += "    <name>" + name + "</name>\n";
    if (!modid.isEmpty()) xml += "    <modid>" + modid + "</modid>\n";
    xml += "    <description>What it does.</description>\n    <author>someone</author>\n"
           "    <version>1.2</version>\n    <created_on>2025-03-01</created_on>\n"
           "  </info>\n</kcd_mod>\n";
    return xml;
}

QSet<QString> asSet(const QStringList &l)
{
    return QSet<QString>(l.begin(), l.end());
}

// "dir -> destSubdir [onlyFiles]" for each source, for a failure message.
QString describe(const QList<DeploySource> &sources, const QString &root)
{
    QStringList lines;
    for (const DeploySource &s : sources)
        lines << QDir(root).relativeFilePath(s.dir) + " -> " + s.destSubdir + " [" +
                     s.onlyFiles.join(',') + "]";
    return lines.join(" | ");
}

void testReadsAManifest()
{
    std::cout << "\n[mod.manifest: the id and the name, however it is written]\n";
    QTemporaryDir t;

    check("a folder without one has none",
          !kcd::readManifest(t.filePath("nothing")).found);

    writeFile(t.filePath("two/mod.manifest"),
              manifest("Better Trainers", "better_trainers"));
    const kcd::ManifestInfo two = kcd::readManifest(t.filePath("two"));
    check("the second game's: its modid and its name",
          two.found && two.modid == "better_trainers" && two.name == "Better Trainers",
          two.modid + " / " + two.name);

    writeFile(t.filePath("one/mod.manifest"), manifest("Unlimited Saving II"));
    const kcd::ManifestInfo one = kcd::readManifest(t.filePath("one"));
    check("the first game's has a name and no id",
          one.found && one.modid.isEmpty() && one.name == "Unlimited Saving II",
          one.modid + " / " + one.name);

    writeFile(t.filePath("cased/Mod.Manifest"), manifest("Cased", "cased"));
    check("found under another spelling of its name",
          kcd::readManifest(t.filePath("cased")).modid == "cased");

    // A manifest names the mods it needs as well. Their ids are not its own.
    writeFile(t.filePath("needs/mod.manifest"),
              "<kcd_mod><requires><mod><modid>other_mod</modid><name>Other</name></mod>"
              "</requires><info><name>  Needy  </name><modid> needy </modid></info>"
              "</kcd_mod>");
    const kcd::ManifestInfo needs = kcd::readManifest(t.filePath("needs"));
    check("only <info>'s own id and name count, trimmed",
          needs.modid == "needy" && needs.name == "Needy",
          needs.modid + " / " + needs.name);

    // Written by hand: an "&" nobody escaped stops an XML reader cold.
    writeFile(t.filePath("broken/mod.manifest"),
              "<kcd_mod><info><name>Cut & Thrust</name><modid>cut_thrust</modid></info>");
    const kcd::ManifestInfo broken = kcd::readManifest(t.filePath("broken"));
    check("one that is not well-formed still gives up both",
          broken.found && broken.modid == "cut_thrust" && broken.name == "Cut & Thrust",
          broken.modid + " / " + broken.name);

    writeFile(t.filePath("empty/mod.manifest"), "");
    const kcd::ManifestInfo empty = kcd::readManifest(t.filePath("empty"));
    check("an empty one is still a manifest, with nothing in it",
          empty.found && empty.modid.isEmpty() && empty.name.isEmpty());
}

void testSlug()
{
    std::cout << "\n[slug: a name as an id the second game accepts]\n";
    check("lowercase, a space becomes _",
          kcd::slug("Better Trainers") == "better_trainers",
          kcd::slug("Better Trainers"));
    check("runs collapse and the ends are trimmed", kcd::slug("  A - B__c  ") == "a_b_c",
          kcd::slug("  A - B__c  "));
    check("digits and punctuation are dropped, not turned into _",
          kcd::slug("Perk-Points x2 (v1.4)") == "perkpoints_x_v",
          kcd::slug("Perk-Points x2 (v1.4)"));
    check("nothing a-z, nothing left",
          kcd::slug(QString::fromUtf8("\xD0\xA0\xD1\x83\xD1\x81 2")).isEmpty());
}

void testModFolderName()
{
    std::cout << "\n[the folder under Mods/, which is the mod's id]\n";
    const auto name = [](const QString &modid, const QString &title,
                         const QString &folder) {
        return kcd::modFolderName({true, modid, title}, folder);
    };
    check("the manifest's modid, as written",
          name("better_trainers", "Better Trainers", "Folder") == "better_trainers");
    // The whitelist is compared with what the manifest says, so an id outside
    // the documented alphabet is still the mod's id.
    check("even one the wiki would not allow",
          name("MyMod2", "My Mod", "Folder") == "MyMod2",
          name("MyMod2", "My Mod", "Folder"));
    check("one that cannot be a folder name is cleaned up instead",
          name("my mod/../x", "Title", "Folder") == "my_modx",
          name("my mod/../x", "Title", "Folder"));
    check("a trailing dot cannot either", name("abc.", "Title", "Folder") == "abc");
    check("no modid: the manifest's name",
          name({}, "Unlimited Saving II", "Folder") == "unlimited_saving_ii",
          name({}, "Unlimited Saving II", "Folder"));
    check("no name either: the folder the mod sits in",
          name({}, {}, "Bushes - Collision Remover") == "bushes_collision_remover",
          name({}, {}, "Bushes - Collision Remover"));
    check("no manifest at all: the same",
          kcd::modFolderName({}, "Cheap Repairs") == "cheap_repairs");

    const QString cyr   = QString::fromUtf8("\xD0\x9C\xD0\xBE\xD0\xB4 1");
    const QString other = QString::fromUtf8("\xD0\x9C\xD0\xBE\xD0\xB4 2");
    const QString a     = kcd::modFolderName({}, cyr);
    check("a name with nothing to keep still gets an id of its own",
          a.startsWith("mod_") && a.size() == 12 && a == kcd::slug(a), a);
    check("the same one every time, another for another name",
          a == kcd::modFolderName({}, cyr) && a != kcd::modFolderName({}, other),
          a + " / " + kcd::modFolderName({}, other));
}

void testAModFolderGoesWhole()
{
    std::cout << "\n[shape 1: mod.manifest at the top, the folder is the mod]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("Better Trainers-123-1-2");
    writeFile(mod + "/mod.manifest", manifest("Better Trainers", "better_trainers"));
    writeFile(mod + "/Data/trainers.pak");
    writeFile(mod + "/Localization/english_xml.pak");
    writeFile(mod + "/readme.txt");
    const auto src = kcd::sourcesFor("Better Trainers", mod);
    check("one source", src.size() == 1, describe(src, t.path()));
    if (src.size() != 1) return;
    check("the whole folder, nothing named and nothing skipped",
          src[0].dir == mod && src[0].onlyFiles.isEmpty() && src[0].skipRels.isEmpty());
    check("to Mods/<modid>, not to the folder's own name",
          src[0].destSubdir == "Mods/better_trainers", src[0].destSubdir);
    check("under the row's label", src[0].label == "Better Trainers");

    // The first game: no id in the manifest, so the name stands in.
    const QString old = t.filePath("Unlimited Saving-1-1");
    writeFile(old + "/mod.manifest", manifest("Unlimited Saving II"));
    writeFile(old + "/Data/saving.pak");
    const auto oldSrc = kcd::sourcesFor("Saving", old);
    check("without a modid the folder is named after the mod's name",
          oldSrc.size() == 1 && oldSrc[0].destSubdir == "Mods/unlimited_saving_ii",
          describe(oldSrc, t.path()));

    check("a folder that is not there gives nothing",
          kcd::sourcesFor("Gone", t.filePath("gone")).isEmpty());
}

void testModFoldersBelowTheTop()
{
    std::cout << "\n[shape 2: mod folders below the top, each to its own]\n";
    QTemporaryDir t;
    // As packed for dropping into the game folder: Mods/ with two mods in it,
    // one of them from before manifests, a load order of the author's own and
    // a config that goes beside the game.
    const QString mod = t.filePath("pack");
    writeFile(mod + "/Mods/ModA/mod.manifest", manifest("Mod A", "mod_a"));
    writeFile(mod + "/Mods/ModA/Data/a.pak");
    writeFile(mod + "/Mods/zzz_Old Mod/Data/b.pak");
    writeFile(mod + "/Mods/mod_order.txt", "ModA\n");
    writeFile(mod + "/user.cfg", "r_motionblur = 0\n");
    const auto src = kcd::sourcesFor("Pack", mod);
    check("a source per mod, then the rest", src.size() == 3, describe(src, t.path()));
    if (src.size() != 3) return;
    check("the one with a manifest goes to its modid",
          src[0].dir == mod + "/Mods/ModA" && src[0].destSubdir == "Mods/mod_a",
          describe(src, t.path()));
    check("the one without is still a mod, named after its folder",
          src[1].dir == mod + "/Mods/zzz_Old Mod" &&
              src[1].destSubdir == "Mods/zzz_old_mod",
          describe(src, t.path()));
    check("the rest overlays the install folder",
          src[2].dir == mod && src[2].destSubdir.isEmpty() && src[2].onlyFiles.isEmpty());
    check("leaving the mods' files to their own sources, and the order file out",
          asSet(src[2].skipRels) ==
              QSet<QString>({"Mods/ModA/mod.manifest", "Mods/ModA/Data/a.pak",
                             "Mods/zzz_Old Mod/Data/b.pak", "Mods/mod_order.txt"}),
          src[2].skipRels.join(','));

    // An archive that wrapped the mod in folders of its own.
    const QString deep = t.filePath("deep");
    writeFile(deep + "/Wrapper/Inner/TheMod/mod.manifest",
              manifest("The Mod", "the_mod"));
    writeFile(deep + "/Wrapper/Inner/TheMod/Data/t.pak");
    const auto deepSrc = kcd::sourcesFor("Deep", deep);
    check("a manifest is found a few folders down, and nothing is left over",
          deepSrc.size() == 1 && deepSrc[0].dir == deep + "/Wrapper/Inner/TheMod" &&
              deepSrc[0].destSubdir == "Mods/the_mod",
          describe(deepSrc, t.path()));

    // Two mods side by side with a readme between them.
    const QString pair = t.filePath("pair");
    writeFile(pair + "/First/mod.manifest", manifest("First", "first"));
    writeFile(pair + "/First/Data/f.pak");
    writeFile(pair + "/Second/mod.manifest", manifest("Second", "second"));
    writeFile(pair + "/Second/Data/Nested/mod.manifest", "not a mod of its own");
    writeFile(pair + "/readme.txt");
    const auto pairSrc = kcd::sourcesFor("Pair", pair);
    check("each mod once - a mod is not searched for mods",
          pairSrc.size() == 3 && pairSrc[0].destSubdir == "Mods/first" &&
              pairSrc[1].destSubdir == "Mods/second" && pairSrc[2].destSubdir.isEmpty(),
          describe(pairSrc, t.path()));
}

void testTheMakingsOfAMod()
{
    std::cout << "\n[shape 3: no manifest, but paks and their folders at the top]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("Cheap Repairs 2");
    writeFile(mod + "/Data/repairs.pak");
    writeFile(mod + "/localization/english_xml.pak");
    writeFile(mod + "/loose.pak");
    writeFile(mod + "/German_xml.PAK");
    writeFile(mod + "/mod.cfg", "wh_x = 1\n");
    writeFile(mod + "/readme.txt");
    writeFile(mod + "/Bin/Win64/dinput8.dll");
    const auto src = kcd::sourcesFor("Cheap Repairs", mod);
    check("five pieces of the mod, then the rest", src.size() == 6,
          describe(src, t.path()));
    if (src.size() != 6) return;
    const QString base = "Mods/cheap_repairs";
    check("Data/ to the mod's Data/",
          src[0].dir == mod + "/Data" && src[0].destSubdir == base + "/Data");
    check("localization/ to its Localization/, as the game spells it",
          src[1].dir == mod + "/localization" &&
              src[1].destSubdir == base + "/Localization",
          describe(src, t.path()));
    check("a bare .pak into Data/", src[2].dir == mod &&
                                        src[2].onlyFiles == QStringList({"loose.pak"}) &&
                                        src[2].destSubdir == base + "/Data");
    check("a bare text pak into Localization/",
          src[3].onlyFiles == QStringList({"German_xml.PAK"}) &&
              src[3].destSubdir == base + "/Localization",
          describe(src, t.path()));
    check("mod.cfg beside them",
          src[4].onlyFiles == QStringList({"mod.cfg"}) && src[4].destSubdir == base);
    check("the DLL and the readme overlay the install folder, the mod's files do not",
          src[5].dir == mod && src[5].destSubdir.isEmpty() &&
              asSet(src[5].skipRels) ==
                  QSet<QString>({"Data/repairs.pak", "localization/english_xml.pak",
                                 "loose.pak", "German_xml.PAK", "mod.cfg"}),
          src[5].skipRels.join(','));

    QTemporaryDir t2;
    const QString bare = t2.filePath("Just A Pak");
    writeFile(bare + "/only.pak");
    const auto bareSrc = kcd::sourcesFor("Bare", bare);
    check("a single bare .pak is a whole mod, with nothing left to overlay",
          bareSrc.size() == 1 && bareSrc[0].destSubdir == "Mods/just_a_pak/Data",
          describe(bareSrc, t2.path()));
}

void testEverythingElseOverlays()
{
    std::cout << "\n[shape 4: nothing of a mod's, so it lies over the install folder]\n";
    QTemporaryDir t;
    const QString mod = t.filePath("Config");
    writeFile(mod + "/user.cfg", "r_vsync = 0\n");
    writeFile(mod + "/Bin/Win64/version.dll");
    const auto src = kcd::sourcesFor("Config", mod);
    check("one whole-folder source to the install root",
          src.size() == 1 && src[0].dir == mod && src[0].destSubdir.isEmpty() &&
              src[0].onlyFiles.isEmpty() && src[0].skipRels.isEmpty(),
          describe(src, t.path()));

    // A Mods/ with nothing but an order file in it: not a mod, and the file
    // is still not ours to place.
    const QString order = t.filePath("Order");
    writeFile(order + "/Mods/mod_order.txt", "something\n");
    const auto orderSrc = kcd::sourcesFor("Order", order);
    check("a mod's own mod_order.txt is never placed",
          orderSrc.size() == 1 &&
              orderSrc[0].skipRels == QStringList({"Mods/mod_order.txt"}),
          describe(orderSrc, t.path()));
}

QString readText(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

void testAStandInManifestReadsBack()
{
    std::cout << "\n[a written mod.manifest is one the reader takes]\n";
    QTemporaryDir t;
    writeFile(t.filePath("m/mod.manifest"),
              kcd::buildManifest("Cut & Thrust <2>", "cut_thrust"));
    const kcd::ManifestInfo m = kcd::readManifest(t.filePath("m"));
    check("the id and the name come back, markup in the name escaped",
          m.found && m.modid == "cut_thrust" && m.name == "Cut & Thrust <2>",
          m.modid + " / " + m.name);
    check("it is the game's own document",
          kcd::buildManifest("N", "n").contains("<kcd_mod>") &&
              kcd::buildManifest("N", "n").contains("<modid>n</modid>"));
}

void testModOrderKeepsWhatWasLoading()
{
    std::cout << "\n[mod_order.txt: ours last, and nothing switched off]\n";
    const QStringList ours{"first", "second"};
    const QStringList existing{"theirs", "", "  spaced  ", "SECOND", "#off", "theirs"};
    check("the player's own file: its entries in their order, then ours in list order",
          kcd::modOrder(&existing, {"ws"}, {"hand"}, ours) ==
              QStringList({"theirs", "spaced", "#off", "first", "second"}),
          kcd::modOrder(&existing, {"ws"}, {"hand"}, ours).join(','));
    const QStringList none;
    check("an empty file of theirs names nothing but ours",
          kcd::modOrder(&none, {"ws"}, {"hand"}, ours) == ours);
    check("no file: Workshop mods, then the hand-installed, then ours",
          kcd::modOrder(nullptr, {"ws_b", "ws_a"}, {"hand", "First"}, ours) ==
              QStringList({"ws_b", "ws_a", "hand", "first", "second"}),
          kcd::modOrder(nullptr, {"ws_b", "ws_a"}, {"hand", "First"}, ours).join(','));
    check("one of ours named twice is listed once",
          kcd::modOrder(nullptr, {}, {}, {"a", "b", "A"}) == QStringList({"a", "b"}));
}

// The whole of it against a folder: sources as sourcesFor makes them, the
// generated files, a real deploy and a real undeploy.
void testGeneratedFilesDeployAndComeBackOut()
{
    std::cout << "\n[generated files: deployed like a mod's, and undone like one]\n";
    QTemporaryDir t;
    const QString lib     = t.filePath("steamapps");
    const QString game    = lib + "/common/KingdomComeDeliverance2";
    const QString ws      = lib + "/workshop/content/1771300";
    const QString staging = t.filePath("staging");
    const QString backup  = t.filePath("backup");
    writeFile(game + "/Bin/Win64MasterMasterSteamPGO/KingdomCome.exe", "MZ");
    writeFile(game + "/mods/Hand Made/mod.manifest", manifest("Hand Made", "hand_made"));
    writeFile(game + "/mods/Hand Made/Data/h.pak");
    writeFile(game + "/mods/no_manifest/Data/n.pak");
    writeFile(ws + "/900/mod.manifest", manifest("Nine", "ws_nine"));
    writeFile(ws + "/1000/mod.manifest", manifest("Thousand", "ws_thousand"));
    writeFile(ws + "/55/readme.txt"); // not a mod

    writeFile(t.filePath("lib/With/mod.manifest"), manifest("With", "with_manifest"));
    writeFile(t.filePath("lib/With/Data/w.pak"));
    writeFile(t.filePath("lib/Bare Pak/bare.pak"));
    writeFile(t.filePath("lib/Config/user.cfg"));
    QList<DeploySource> sources;
    sources += kcd::sourcesFor("With", t.filePath("lib/With"));
    sources += kcd::sourcesFor("Bare Pak", t.filePath("lib/Bare Pak"));
    sources += kcd::sourcesFor("Config", t.filePath("lib/Config"));

    writeFile(staging + "/stale.txt");
    const kcd::Generated gen = kcd::withGenerated(sources, game, staging, ws, "Order");
    check("a manifest is written only for the mod that came without one",
          gen.manifestsFor == QStringList({"Bare Pak"}), gen.manifestsFor.join(','));
    check("two of ours ordered, after two from the Workshop and two put in by hand",
          gen.ordered == 2 && gen.kept == 4 && gen.workshop == 2,
          QString("%1/%2/%3").arg(gen.ordered).arg(gen.kept).arg(gen.workshop));
    check("the staging folder was emptied first",
          !QFileInfo::exists(staging + "/stale.txt"));

    const auto res = bethesda_deploy::deploy(game, backup, gen.sources);
    check("deployed without error", res.errors.isEmpty(), res.errors.join(','));
    check("Workshop mods by number, hand-installed A to Z by their ids, then ours",
          readText(game + "/mods/mod_order.txt") ==
              "ws_nine\nws_thousand\nhand_made\nno_manifest\nwith_manifest\nbare_pak\n",
          readText(game + "/mods/mod_order.txt"));
    const kcd::ManifestInfo made = kcd::readManifest(game + "/mods/bare_pak");
    check("the stand-in manifest names the mod by its folder and its row",
          made.modid == "bare_pak" && made.name == "Bare Pak",
          made.modid + " / " + made.name);
    check("the mod's own manifest is the one deployed for it",
          kcd::readManifest(game + "/mods/with_manifest").name == "With");
    check("all in the install's own mods/", !QFileInfo::exists(game + "/Mods"));

    bethesda_deploy::undeploy(game, backup, res.manifest);
    check("undeploy leaves no order file where there was none",
          !QFileInfo::exists(game + "/mods/mod_order.txt"));
    check("and only the player's own mods",
          QDir(game + "/mods").entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name) ==
              QStringList({"Hand Made", "no_manifest"}));

    // The player's own list: kept, displaced while deployed, and put back.
    writeFile(game + "/mods/mod_order.txt", "hand_made\r\nold_entry\r\n");
    const kcd::Generated second = kcd::withGenerated(sources, game, staging, ws, "Order");
    check("their file decides what is kept: no Workshop mod is added to it",
          second.kept == 2 && second.workshop == 0,
          QString("%1/%2").arg(second.kept).arg(second.workshop));
    const auto res2 = bethesda_deploy::deploy(game, backup, second.sources);
    check("their entries first, ours after",
          readText(game + "/mods/mod_order.txt") ==
              "hand_made\nold_entry\nwith_manifest\nbare_pak\n",
          readText(game + "/mods/mod_order.txt"));
    bethesda_deploy::undeploy(game, backup, res2.manifest);
    check("their file is back byte for byte",
          readText(game + "/mods/mod_order.txt") == "hand_made\r\nold_entry\r\n",
          readText(game + "/mods/mod_order.txt"));

    // Nothing of ours under Mods/: nothing is written and their file stands.
    const kcd::Generated nothing = kcd::withGenerated(
        kcd::sourcesFor("Config", t.filePath("lib/Config")), game, staging, ws, "Order");
    check("a list that places no mod writes no order file",
          nothing.ordered == 0 && nothing.sources.size() == 1 &&
              nothing.manifestsFor.isEmpty());
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    testReadsAManifest();
    testSlug();
    testModFolderName();
    testAModFolderGoesWhole();
    testModFoldersBelowTheTop();
    testTheMakingsOfAMod();
    testEverythingElseOverlays();
    testAStandInManifestReadsBack();
    testModOrderKeepsWhatWasLoading();
    testGeneratedFilesDeployAndComeBackOut();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
