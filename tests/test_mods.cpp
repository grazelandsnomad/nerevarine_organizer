#include "mod_naming.h"
#include "mod_cleanup.h"
#include "mod_sharing.h"
#include "modentry.h"
#include "modlist_serializer.h"
#include "modlist_summary.h"
#include "bulk_check.h"
#include "install_layout.h"
#include "post_install.h"
#include "variant_picker.h"
#include "mod_row.h"
#include "placeholder_state.h"
#include "translator.h"
#include "row_caption.h"
#include "modroles.h"

#include <QCoreApplication>
#include "modlist_model.h"
#include "modrow.h"
#include <QUuid>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <iostream>

#include "data_folder_choice.h"
#include "mainwindow_internal.h"

#include "test_harness.h"

// === mod_naming ===

static void testFindStaleSiblings_basicNexusReinstall()
{
    std::cout << "\n[findStaleSiblings: nexus reinstall picks up old timestamp folder]\n";
    QStringList siblings = {
        "Foo-12345",              // older same-mod install
        "Foo-12345_1776202250",   // just installed, don't return
        "UnrelatedMod-67890",     // different mod
    };
    auto stale = mod_naming::findStaleSiblings("Foo-12345_1776202250", siblings);
    check("returns the older same-mod install", stale.contains("Foo-12345"));
    check("does NOT return self",           !stale.contains("Foo-12345_1776202250"));
    check("does NOT return unrelated mod",  !stale.contains("UnrelatedMod-67890"));
}

static void testFindStaleSiblings_userNamedFolderProtected()
{
    std::cout << "\n[findStaleSiblings: user-named folder ending in _<digits> NOT cleaned]\n";
    // "Save" isn't the Nexus name-<id> shape, so a user folder ending in
    // _<digits> must not get cleaned.
    QStringList siblings = { "Save", "Save_1234", "Save_5678" };
    auto stale = mod_naming::findStaleSiblings("Save_5678", siblings);
    check("user-named folder produces no stale entries",
          stale.isEmpty(),
          "would have been " + QString::number(stale.size()));
}

static void testFindStaleSiblings_strippedSuffixHonored()
{
    std::cout << "\n[findStaleSiblings: prefix without trailing _<ts> still matches]\n";
    // current has no _<ts> suffix, older ones do.
    QStringList siblings = { "Foo-12345_1234567", "Foo-12345_2345678", "Foo-12345" };
    auto stale = mod_naming::findStaleSiblings("Foo-12345", siblings);
    check("matches older _<ts>-suffixed siblings",
          stale.contains("Foo-12345_1234567")
            && stale.contains("Foo-12345_2345678"));
}

static void testFindStaleSiblings_emptyInputs()
{
    std::cout << "\n[findStaleSiblings: empty inputs → empty output]\n";
    check("empty current name → empty",
          mod_naming::findStaleSiblings(QString(), {"a", "b"}).isEmpty());
    check("empty siblings → empty",
          mod_naming::findStaleSiblings("Foo-12345", {}).isEmpty());
}

// The gap that let mods dirs grow nine builds of one mod: findStaleSiblings
// keys on the whole folder name, so an upgrade (different version + upload
// timestamp) never matched. These names are verbatim from the library where
// 96 orphaned folders / 8.6 GiB accumulated.
static void testOlderVersionSiblings_realUpgradeChain()
{
    std::cout << "\n[findOlderVersionSiblings: upgrade chain the old matcher missed]\n";
    const QStringList siblings = {
        "OpenMW Dynamic Actors-54782-1-31c-1775071654",
        "OpenMW Dynamic Actors-54782-1-32-1779567443",
        "OpenMW Dynamic Actors-54782-1-32a-1779743004",
        "OpenMW Dynamic Actors-54782-1-32b-1779908648",
        "OpenMW Dynamic Animations-57633-1-12-1779830148",  // different mod
    };
    const QString cur = "OpenMW Dynamic Actors-54782-1-33-1784700000";

    check("the OLD matcher is blind to an upgrade (regression pin)",
          mod_naming::findStaleSiblings(cur, siblings).isEmpty());

    const auto older = mod_naming::findOlderVersionSiblings(cur, siblings, 54782);
    check("all four older builds are found",
          older.size() == 4, QString::number(older.size()));
    check("a different mod id is left alone",
          !older.contains("OpenMW Dynamic Animations-57633-1-12-1779830148"));
    check("does NOT return self", !older.contains(cur));
}

static void testOlderVersionSiblings_namesContainingDashes()
{
    std::cout << "\n[findOlderVersionSiblings: titles with dashes and renames]\n";
    // Splitting the folder name on '-' to find the id fails on both of these,
    // which is why the id must come from the row's NexusUrl.
    const QStringList siblings = {
        "OSSC - Oblivion-Style Spell Casting 2.0-58653-2-0-1778362351",
        "OSSC - Oblivion-Style Spell Casting 2.1-58653-2-1-1778929629",
    };
    const auto older = mod_naming::findOlderVersionSiblings(
        "OSSC - Oblivion-Style Spell Casting-58653-2-4-1779902217", siblings, 58653);
    check("dash-bearing titles still match on id", older.size() == 2,
          QString::number(older.size()));

    // Same mod id, but the author renamed the file between uploads.
    const QStringList renamed = {
        "Spell Framework Plus 1.81 (OpenMW)-58652-1-81-1778569344",
        "Spell Framework Plus 1.83 (OpenMW)-58652-1-83-1778929494",
    };
    const auto r = mod_naming::findOlderVersionSiblings(
        "Spell Framework Plus (OpenMW)-58652-1-87-1779902117", renamed, 58652);
    check("a renamed file still matches on id", r.size() == 2,
          QString::number(r.size()));
}

static void testOlderVersionSiblings_guards()
{
    std::cout << "\n[findOlderVersionSiblings: id guards]\n";
    const QStringList siblings = { "Foo-58652-1-87-1779902117",
                                   "Foo-586521-1-0-1779902117",
                                   "Bar-5865-1-0-1779902117" };
    check("no id (row without a Nexus URL) is a no-op",
          mod_naming::findOlderVersionSiblings("Foo-58652-1-88-1", siblings, 0).isEmpty());
    check("negative id is a no-op",
          mod_naming::findOlderVersionSiblings("Foo-58652-1-88-1", siblings, -1).isEmpty());

    const auto hits = mod_naming::findOlderVersionSiblings("Foo-58652-1-88-1",
                                                           siblings, 5865);
    check("id 5865 does not match the longer id 58652 or 586521",
          hits.size() == 1 && hits.first() == "Bar-5865-1-0-1779902117",
          hits.join(QStringLiteral(", ")));

    check("empty siblings -> empty",
          mod_naming::findOlderVersionSiblings("Foo-58652-1-88-1", {}, 58652).isEmpty());
}

static void testGeneric_exactMatchList()
{
    std::cout << "\n[folderNameLooksGeneric: curated names match (case-insensitive)]\n";
    check("'scripts' generic",          mod_naming::folderNameLooksGeneric("scripts"));
    check("'Scripts' generic",          mod_naming::folderNameLooksGeneric("Scripts"));
    check("'Data Files' generic",       mod_naming::folderNameLooksGeneric("Data Files"));
    check("'00 Core' generic",          mod_naming::folderNameLooksGeneric("00 Core"));
    check("'Complete pack' generic",    mod_naming::folderNameLooksGeneric("Complete pack"));
    check("'mygui' generic",            mod_naming::folderNameLooksGeneric("mygui"));
}

static void testGeneric_genericPrefixes()
{
    std::cout << "\n[folderNameLooksGeneric: 'sound*'/'audio*'/'mesh*'/'fix*' all match]\n";
    check("'sound' generic",       mod_naming::folderNameLooksGeneric("sound"));
    check("'soundFX' generic",     mod_naming::folderNameLooksGeneric("soundFX"));
    check("'meshes_replacer' generic",
          mod_naming::folderNameLooksGeneric("meshes_replacer"));
    check("'fixes_pack' generic",  mod_naming::folderNameLooksGeneric("fixes_pack"));
    check("'audio01' generic",     mod_naming::folderNameLooksGeneric("audio01"));
}

static void testGeneric_nexusArchiveShape()
{
    std::cout << "\n[folderNameLooksGeneric: Nexus-archive slug shapes match]\n";
    check("'main-12345-1' generic",
          mod_naming::folderNameLooksGeneric("main-12345-1"));
    check("'main-54985-0-6-6-1775044149' generic",
          mod_naming::folderNameLooksGeneric("main-54985-0-6-6-1775044149"));
    check("'main-54985-0-6-6-1775044149_1776202250' generic",
          mod_naming::folderNameLooksGeneric("main-54985-0-6-6-1775044149_1776202250"));
    check("'complete pack-99-1-2' generic",
          mod_naming::folderNameLooksGeneric("complete pack-99-1-2"));
}

static void testGeneric_versionedArchive()
{
    std::cout << "\n[folderNameLooksGeneric: 4+ trailing version segments match]\n";
    // Five numeric segments after the first hyphen.
    check("'OAAB_Data-49042-2-5-1-1764958680' generic",
          mod_naming::folderNameLooksGeneric("OAAB_Data-49042-2-5-1-1764958680"));
    // Three segments must not match, or it catches user-named mods.
    check("'Foo-1-2-3' NOT generic (only 3 segs)",
          !mod_naming::folderNameLooksGeneric("Foo-1-2-3"));
}

static void testGeneric_bareUuidToken()
{
    std::cout << "\n[folderNameLooksGeneric: bare CDN UUID tokens are generic]\n";
    // Extensionless Nexus CDN downloads land in a bare UUID folder; without
    // this the mod name shows up as "4c9017a6-...".
    check("bare UUID generic",
          mod_naming::folderNameLooksGeneric(
              "4c9017a6-9af8-40b9-acb9-d95d6cff091f"));
    check("UUID with extractor _<ts> suffix generic",
          mod_naming::folderNameLooksGeneric(
              "4c9017a6-9af8-40b9-acb9-d95d6cff091f_1781900000"));
    check("uppercase UUID generic",
          mod_naming::folderNameLooksGeneric(
              "C96CE3C0-9219-43B3-A5FC-BB23F0E1F8F4"));
    // A real mod whose name has hyphens/hex must not be caught.
    check("'Beautiful Cities-12-3' NOT a UUID",
          !mod_naming::folderNameLooksGeneric("Beautiful Cities-12-3"));
    check("'deadbeef' (too short) NOT a UUID",
          !mod_naming::folderNameLooksGeneric("deadbeef"));
}

static void testGeneric_realModsNotMisclassified()
{
    std::cout << "\n[folderNameLooksGeneric: user-named mods are NOT generic]\n";
    check("'Tamriel Rebuilt' NOT generic",
          !mod_naming::folderNameLooksGeneric("Tamriel Rebuilt"));
    check("'OAAB_Data' NOT generic",
          !mod_naming::folderNameLooksGeneric("OAAB_Data"));
    check("'Authentic Signs IT' NOT generic",
          !mod_naming::folderNameLooksGeneric("Authentic Signs IT"));
    // Trailing number alone isn't the Nexus shape (needs -<id>).
    check("'Mod 2' NOT generic",
          !mod_naming::folderNameLooksGeneric("Mod 2"));
}

static void testStripVersionChain_typical()
{
    std::cout << "\n[stripTrailingVersionChain: peel '<id>-v-v-ts' tail]\n";
    check("real-world example",
          mod_naming::stripTrailingVersionChain(
              "Shishi - Redoran Outpost-57535-v1-1-1760726463")
            == "Shishi - Redoran Outpost");
    check("underscore separators also accepted",
          mod_naming::stripTrailingVersionChain(
              "Foo Mod_57535_v1_1_1760726463")
            == "Foo Mod");
}

static void testStripVersionChain_insufficientChain()
{
    std::cout << "\n[stripTrailingVersionChain: short chains return empty]\n";
    check("single -<id> doesn't qualify",
          mod_naming::stripTrailingVersionChain("Foo Mod-12345").isEmpty());
    check("two trailing segs doesn't qualify",
          mod_naming::stripTrailingVersionChain("Foo Mod-12345-1").isEmpty());
    check("plain folder name returns empty",
          mod_naming::stripTrailingVersionChain("Tamriel Rebuilt").isEmpty());
}

static void testHardcodedRename()
{
    std::cout << "\n[hardcodedRename: known folder names get the override]\n";
    check("'restock' renamed",
          mod_naming::hardcodedRename("restock") == "(OpenMW 0.49) Restocking");
    check("'Restock' (case-insensitive)",
          mod_naming::hardcodedRename("Restock") == "(OpenMW 0.49) Restocking");
    check("unknown name returns empty",
          mod_naming::hardcodedRename("Tamriel Rebuilt").isEmpty());
}

static void run_mod_naming()
{
    std::cout << "=== mod_naming ===\n";

    testFindStaleSiblings_basicNexusReinstall();
    testFindStaleSiblings_userNamedFolderProtected();
    testFindStaleSiblings_strippedSuffixHonored();
    testFindStaleSiblings_emptyInputs();

    testOlderVersionSiblings_realUpgradeChain();
    testOlderVersionSiblings_namesContainingDashes();
    testOlderVersionSiblings_guards();

    testGeneric_exactMatchList();
    testGeneric_genericPrefixes();
    testGeneric_nexusArchiveShape();
    testGeneric_versionedArchive();
    testGeneric_bareUuidToken();
    testGeneric_realModsNotMisclassified();

    testStripVersionChain_typical();
    testStripVersionChain_insufficientChain();

    testHardcodedRename();
}

// === mod_sharing ===

static ModEntry sharing_mod(const QString &name, const QString &path,
                            const QString &url = {})
{
    ModEntry e;
    e.itemType     = QStringLiteral("mod");
    e.displayName  = name;
    e.customName   = name;
    e.modPath      = path;
    e.nexusUrl     = url;
    e.installStatus = 1;
    return e;
}

static ModEntry sharing_separator(const QString &name)
{
    ModEntry e;
    e.itemType    = QStringLiteral("separator");
    e.displayName = name;
    return e;
}

static void testMakeSharedRowCopyConfig()
{
    std::cout << "\n[makeSharedRow copyConfig=true keeps config, resets identity]\n";
    ModEntry src = sharing_mod("OAAB Data", "/mods/main/OAAB_Data",
                       "https://www.nexusmods.com/morrowind/mods/49042");
    src.checked      = true;
    src.fomodChoices = "0:1:2;";
    src.bainChoices  = "00 Core;01 Patch";
    src.annotation   = "great";
    src.dependsOn    = QStringList{"https://x/mods/1"};
    src.installToken = QUuid::createUuid();
    src.prevModPath  = "/old";
    src.mergeTargetPath = "/merge";
    src.hasConflict  = true;
    src.nexusFileId  = 1000068816;
    src.creationVersion = "1.1";

    const ModEntry e = mod_sharing::makeSharedRow(src, /*copyConfig=*/true);
    check("modPath kept (shared folder)", e.modPath == src.modPath);
    check("nexusUrl kept",      e.nexusUrl == src.nexusUrl);
    check("installed file id kept - the folder holds the same file",
          e.nexusFileId == src.nexusFileId);
    check("customName kept",    e.customName == "OAAB Data");
    check("enabled copied",     e.checked);
    check("fomod choices copied", e.fomodChoices == "0:1:2;");
    check("bain choices copied", e.bainChoices == "00 Core;01 Patch");
    check("annotation copied",  e.annotation == "great");
    check("deps copied",        e.dependsOn == QStringList{"https://x/mods/1"});
    check("status is installed", e.installStatus == 1);
    check("install token reset", e.installToken.isNull());
    check("prevModPath reset",  e.prevModPath.isEmpty());
    check("mergeTargetPath reset", e.mergeTargetPath.isEmpty());
    check("transient conflict reset", !e.hasConflict);
    check("creation version kept - the folder holds the same download",
          e.creationVersion == "1.1");
}

static void testMakeSharedRowDefault()
{
    std::cout << "\n[makeSharedRow copyConfig=false starts disabled/default]\n";
    ModEntry src = sharing_mod("Patch", "/mods/main/Patch",
                       "https://www.nexusmods.com/morrowind/mods/7");
    src.checked      = true;
    src.fomodChoices = "1:1:1;";
    src.bainChoices  = "00 Core";
    src.annotation   = "note";
    src.dependsOn    = QStringList{"https://y/mods/2"};

    const ModEntry e = mod_sharing::makeSharedRow(src, /*copyConfig=*/false);
    check("disabled",            !e.checked);
    check("no fomod choices",    e.fomodChoices.isEmpty());
    check("no bain choices",     e.bainChoices.isEmpty());
    check("no annotation",       e.annotation.isEmpty());
    check("no deps",             e.dependsOn.isEmpty());
    check("but customName kept", e.customName == "Patch");
    check("and nexusUrl kept",   e.nexusUrl == src.nexusUrl);
    check("and modPath kept",    e.modPath == src.modPath);
}

static void testAppendAndDedup()
{
    std::cout << "\n[appendSharedRow appends once, dedups by path then url]\n";
    QList<ModEntry> target;
    target << sharing_separator("Section")
           << sharing_mod("Existing", "/mods/star/Existing", "https://n/mods/100");

    const ModEntry shareA = mod_sharing::makeSharedRow(
        sharing_mod("OAAB", "/mods/main/OAAB", "https://n/mods/49042"), true);

    auto r1 = mod_sharing::appendSharedRow(target, shareA);
    check("fresh mod appended", r1.added && r1.entries.size() == 3);

    // Same path again, deduped.
    auto r2 = mod_sharing::appendSharedRow(r1.entries, shareA);
    check("same path deduped (no-op)", !r2.added && r2.entries.size() == 3);

    // Trailing-slash / dot variant of the same folder also dedups.
    ModEntry slashVariant = mod_sharing::makeSharedRow(
        sharing_mod("OAAB", "/mods/main/sub/../OAAB/", "https://n/mods/49042"), true);
    auto r3 = mod_sharing::appendSharedRow(r1.entries, slashVariant);
    check("path-normalised variant deduped", !r3.added,
          mod_sharing::cleanModPath(slashVariant.modPath));

    // Same nexusUrl, different path (private fork): still dedups.
    ModEntry sameUrlOtherPath = mod_sharing::makeSharedRow(
        sharing_mod("OAAB copy", "/mods/star/OAAB_local", "https://n/mods/49042"), true);
    QList<ModEntry> withFork = r1.entries;
    auto r4 = mod_sharing::appendSharedRow(withFork, sameUrlOtherPath);
    check("same nexusUrl other path deduped", !r4.added);

    // A genuinely different mod appends.
    ModEntry other = mod_sharing::makeSharedRow(
        sharing_mod("Other", "/mods/main/Other", "https://n/mods/200"), true);
    auto r5 = mod_sharing::appendSharedRow(r1.entries, other);
    check("different mod appended", r5.added && r5.entries.size() == 4);
}

static void testPathReferencedIn()
{
    std::cout << "\n[pathReferencedIn scans other profiles' parsed modlists]\n";
    QList<QPair<QString, QList<ModEntry>>> profiles;
    profiles << qMakePair(QStringLiteral("morrowind__main"),
                          QList<ModEntry>{ sharing_separator("S"),
                                           sharing_mod("OAAB", "/mods/main/OAAB", "https://n/mods/1") })
             << qMakePair(QStringLiteral("morrowind__other"),
                          QList<ModEntry>{ sharing_mod("Z", "/mods/other/Z") });

    check("referenced path found",
          mod_sharing::pathReferencedIn(mod_sharing::cleanModPath("/mods/main/OAAB"), profiles));
    check("normalised variant found",
          mod_sharing::pathReferencedIn(mod_sharing::cleanModPath("/mods/main/x/../OAAB/"), profiles));
    check("absent path not found",
          !mod_sharing::pathReferencedIn(mod_sharing::cleanModPath("/mods/main/Nope"), profiles));
    check("empty path not found",
          !mod_sharing::pathReferencedIn(QString(), profiles));
}

// A hand-set "this translates that" is worth nothing if it does not survive a
// restart - it is the user correcting the scan, and the scan will just
// disagree again next time it runs.
static void testTranslationOfRoundTrip()
{
    std::cout << "\n[translationOf survives a save/load cycle]\n";
    ModEntry e;
    e.itemType      = QStringLiteral("mod");
    e.displayName   = QStringLiteral("Padre Mateo Spanish Traduccion");
    e.modPath       = QStringLiteral("/mods/padre-es");
    e.checked       = true;
    e.translationOf = QStringLiteral("/mods/padre-en");

    const QList<ModEntry> back =
        modlist_serializer::parseModlist(modlist_serializer::serializeModlist({e}));
    check("the row comes back", back.size() == 1);
    if (!back.isEmpty())
        check("and still knows what it translates",
              back.first().translationOf == QStringLiteral("/mods/padre-en"),
              back.first().translationOf);

    // Absent is the normal case - every mod that is not a translation - and
    // must stay empty rather than becoming a stray key.
    ModEntry plain;
    plain.itemType    = QStringLiteral("mod");
    plain.displayName = QStringLiteral("Padre Mateo - A Quest Mod");
    plain.modPath     = QStringLiteral("/mods/padre-en");
    const QList<ModEntry> back2 =
        modlist_serializer::parseModlist(modlist_serializer::serializeModlist({plain}));
    check("a mod with no link keeps none",
          !back2.isEmpty() && back2.first().translationOf.isEmpty());
}

static void testRoundTripPreservesSharedRow()
{
    std::cout << "\n[shared row survives serialize -> parse]\n";
    const ModEntry shared = mod_sharing::makeSharedRow(
        [] { ModEntry s = sharing_mod("OAAB Data", "/mods/main/OAAB_Data",
                              "https://www.nexusmods.com/morrowind/mods/49042");
             s.checked = true; s.fomodChoices = "0:0:0;"; s.bainChoices = "00 Core;01 Patch";
             s.annotation = "n"; return s; }(),
        /*copyConfig=*/true);

    QList<ModEntry> list;
    list << sharing_separator("Shared in") << shared;
    const QString text = modlist_serializer::serializeModlist(list);
    const QList<ModEntry> back = modlist_serializer::parseModlist(text);

    int idx = mod_sharing::findExistingRow(back, shared);
    check("shared row found after round-trip", idx >= 0);
    if (idx >= 0) {
        const ModEntry &e = back[idx];
        check("path round-trips",     e.modPath == shared.modPath);
        check("enabled round-trips",  e.checked == shared.checked);
        check("fomod round-trips",    e.fomodChoices == shared.fomodChoices);
        check("bain round-trips",     e.bainChoices == shared.bainChoices);
        check("annotation round-trips", e.annotation == shared.annotation);
    }
}

static void run_mod_sharing()
{
    std::cout << "=== mod_sharing ===\n";
    testMakeSharedRowCopyConfig();
    testMakeSharedRowDefault();
    testAppendAndDedup();
    testPathReferencedIn();
    testRoundTripPreservesSharedRow();
    testTranslationOfRoundTrip();
}

// === install_layout ===

static void expectDive(const char *name,
                       const QStringList &subs,
                       const QStringList &files,
                       const QString &expected)
{
    const QString got = install_layout::diveTarget(subs, files);
    check(name, got == expected, got);
}

// Where the content is, from where the exe is: dataSubdir alone for every
// game but the one that ships two shapes.
static void testDataDirForExe()
{
    std::cout << "install_layout::dataDirForExe\n";
    QTemporaryDir t;
    const QString root = t.path();
    const auto touch = [](const QString &p) {
        QDir().mkpath(QFileInfo(p).absolutePath());
        QFile f(p);
        if (f.open(QIODevice::WriteOnly)) f.write("x");
    };

    // The Witcher 2, as GOG ships it for Windows: the exe in bin/, CookedPC
    // beside it at the root.
    touch(root + "/win/bin/witcher2.exe");
    touch(root + "/win/CookedPC/pack0.dzip");
    check("the Windows shape resolves up one, to the folder with CookedPC",
          install_layout::dataDirForExe(root + "/win/bin/witcher2.exe", "..", "CookedPC")
              == QDir::cleanPath(root + "/win"));

    // And as it ships for Linux: the binary and CookedPC together in game/,
    // where ".." would name the folder above the content.
    touch(root + "/lin/game/witcher2");
    touch(root + "/lin/game/CookedPC/pack0.dzip");
    check("the Linux shape stops at the exe's own folder instead",
          install_layout::dataDirForExe(root + "/lin/game/witcher2", "..", "CookedPC")
              == QDir::cleanPath(root + "/lin/game"));

    // Every other game: no marker, so dataSubdir is simply obeyed.
    check("no marker, no looking",
          install_layout::dataDirForExe(root + "/win/bin/witcher2.exe", "..", QString())
              == QDir::cleanPath(root + "/win"));
    check("and a Bethesda Data/ is still Data/",
          install_layout::dataDirForExe(root + "/win/bin/witcher2.exe", "../Data", QString())
              == QDir::cleanPath(root + "/win/Data"));
    check("an empty subdir means the exe's own folder",
          install_layout::dataDirForExe(root + "/win/bin/witcher2.exe", QString(), QString())
              == QDir::cleanPath(root + "/win/bin"));

    // A marker nothing has leaves the plain answer, so a half-installed
    // game resolves the way it always did rather than wandering off.
    check("a marker that is nowhere falls back to dataSubdir",
          install_layout::dataDirForExe(root + "/win/bin/witcher2.exe", "..", "NoSuchFolder")
              == QDir::cleanPath(root + "/win"));
    check("no exe, no answer",
          install_layout::dataDirForExe(QString(), "..", "CookedPC").isEmpty());
}

static const char *variantName(install_layout::OaabVariant v)
{
    switch (v) {
    case install_layout::OaabVariant::None:      return "None";
    case install_layout::OaabVariant::NeedsOaab: return "NeedsOaab";
    case install_layout::OaabVariant::NoOaab:    return "NoOaab";
    }
    return "?";
}

static void expectVariant(const char *name, const QString &fileName,
                          install_layout::OaabVariant expected)
{
    const auto got = install_layout::classifyOaabVariant(fileName);
    check(name, got == expected, QString::fromLatin1(variantName(got)));
}

// The mod's folder is named after the mod, collision-safe - the one place a
// readable folder name comes from, and why a plain archive used to land under
// its download's name (a bare CDN id in the worst case) while the same mod
// with a FOMOD installer landed under its title.
// Which rows a bulk enable/disable actually has to write to. Getting this
// wrong is not a wrong answer but a slow one - every needless write costs a
// full pass over the list and a copy of it.
static void run_bulk_check()
{
    std::cout << "bulk_check::rowsToSet\n";
    QList<ModEntry> entries;
    auto            mod = [&](const QString &name, bool on) {
        ModEntry e      = ModEntry::named(name);
        e.modPath       = "/mods/" + name;
        e.installStatus = 1;
        e.checked       = on;
        entries.append(e);
    };
    mod("On1", true);
    mod("Off1", false);
    ModEntry sep;
    sep.itemType    = ItemType::Separator;
    sep.displayName = QStringLiteral("Section");
    entries.append(sep); // row 2
    mod("On2", true);
    mod("Off2", false);

    const QList<int> all{0, 1, 2, 3, 4};
    check("turning on touches only the ones that are off",
          bulk_check::rowsToSet(entries, all, true) == QList<int>{1, 4},
          QString::number(bulk_check::rowsToSet(entries, all, true).size()));
    check("turning off touches only the ones that are on",
          bulk_check::rowsToSet(entries, all, false) == QList<int>{0, 3});
    check("a separator is never written to",
          !bulk_check::rowsToSet(entries, all, true).contains(2) &&
              !bulk_check::rowsToSet(entries, all, false).contains(2));
    check("a separator on its own is nothing to do",
          bulk_check::rowsToSet(entries, {2}, true).isEmpty());
    check("rows already in the wanted state are nothing to do",
          bulk_check::rowsToSet(entries, {0, 3}, true).isEmpty());
    check("no candidates is nothing to do",
          bulk_check::rowsToSet(entries, {}, true).isEmpty());
    check("indices off the end are ignored rather than crashing",
          bulk_check::rowsToSet(entries, {-1, 99, 1}, true) == QList<int>{1});
    check("the caller's order is kept, so the count it reports is the count it set",
          bulk_check::rowsToSet(entries, {4, 1}, true) == QList<int>{4, 1});

    // Which rows a context-menu entry reaches. The defect this exists to stop:
    // with five mods selected, "Disable" turned off the one under the cursor
    // and left the rest on, while "Mark as utility mod" two lines below it
    // took all five.
    std::cout << "bulk_check::contextTargets\n";
    check("a right-click inside the selection acts on the whole selection",
          bulk_check::contextTargets(entries, {0, 1, 3}, 1) == QList<int>({0, 1, 3}));
    check("the clicked row joins a selection it is not part of",
          bulk_check::contextTargets(entries, {0, 1}, 4) == QList<int>({0, 1, 4}));
    check("with nothing selected it is the clicked row alone",
          bulk_check::contextTargets(entries, {}, 3) == QList<int>({3}));
    check("a separator in the selection is not a target",
          bulk_check::contextTargets(entries, {1, 2, 3}, 1) == QList<int>({1, 3}));
    check("a right-click on a separator adds nothing",
          bulk_check::contextTargets(entries, {0}, 2) == QList<int>({0}));
    check("rows off the end are dropped, not carried into a write",
          bulk_check::contextTargets(entries, {-1, 99, 0}, 42) == QList<int>({0}));
    check("nothing selected and nothing clicked is nothing to do",
          bulk_check::contextTargets(entries, {}, -1).isEmpty());
    check("a row named twice is one target",
          bulk_check::contextTargets(entries, {3, 3, 0}, 3) == QList<int>({0, 3}));
    check("list order, whichever way the selection was built",
          bulk_check::contextTargets(entries, {4, 1, 0}, 3) == QList<int>({0, 1, 3, 4}));
}

static void run_folder_naming()
{
    std::cout << "install_layout::folderFor / isDataContainerName\n";
    QTemporaryDir tmp;
    const QString mods = tmp.path();

    check("a title becomes a folder beside the others",
          install_layout::folderFor(mods, "OAAB Tel Mora", {}) ==
              QDir(mods).filePath("OAAB Tel Mora"),
          install_layout::folderFor(mods, "OAAB Tel Mora", {}));
    check("characters a filesystem will not take are dropped",
          !install_layout::folderFor(mods, "Mod: a/b*c?", {})
               .section('/', -1)
               .contains(QLatin1Char('/')));

    QDir().mkpath(QDir(mods).filePath("Taken"));
    check("a name already on disk gets _2, then _3",
          install_layout::folderFor(mods, "Taken", {}) == QDir(mods).filePath("Taken_2"));
    QDir().mkpath(QDir(mods).filePath("Taken_2"));
    check("and keeps counting",
          install_layout::folderFor(mods, "Taken", {}) == QDir(mods).filePath("Taken_3"));

    check("a name that sanitises to nothing falls back",
          install_layout::folderFor(mods, "///***", "Creation") ==
              QDir(mods).filePath("Creation"));
    check("and with no fallback there is no name to give",
          install_layout::folderFor(mods, "///***", {}).isEmpty());

    // Lifting a wrapper out is safe; lifting a payload container is not.
    check("a wrapper named after the mod is not a container",
          !install_layout::isDataContainerName("Watercraft") &&
              !install_layout::isDataContainerName("My Cool Mod"));
    check("Data and Data Files are containers, in any case",
          install_layout::isDataContainerName("Data") &&
              install_layout::isDataContainerName("data") &&
              install_layout::isDataContainerName("Data Files") &&
              install_layout::isDataContainerName("  DATA FILES  "));
}

// The install-status probe. It replaced a stat plus a directory walk with just
// the walk, which is the same answer because a walk of a directory that is not
// there finds nothing either - worth pinning, since "installed" feeds the
// deploy fingerprint and the missing-master scan.
static void testFolderHasContent()
{
    std::cout << "install_layout::folderHasContent\n";
    QTemporaryDir tmp;
    const QString missing = tmp.filePath("nope");
    const QString empty   = tmp.filePath("empty");
    const QString withFile= tmp.filePath("file");
    const QString withDir = tmp.filePath("dir");
    const QString hidden  = tmp.filePath("hidden");
    const QString aFile   = tmp.filePath("plain.txt");
    QDir().mkpath(empty);
    QDir().mkpath(withDir + "/inner");
    QDir().mkpath(hidden);
    for (const QString &p : {withFile + "/a.esp", hidden + "/.stub", aFile}) {
        QDir().mkpath(QFileInfo(p).absolutePath());
        QFile f(p);
        check("fixture written", f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    check("a folder that is not there is not installed",
          !install_layout::folderHasContent(missing));
    check("an empty folder is not installed - a half-finished extraction",
          !install_layout::folderHasContent(empty));
    check("a folder with a file in it is installed",
          install_layout::folderHasContent(withFile));
    check("a folder with only a sub-folder is installed",
          install_layout::folderHasContent(withDir));
    check("an empty path is not installed", !install_layout::folderHasContent(QString()));
    // The filters match the probe this replaced, which did not count hidden
    // entries. Widening them would silently change which rows are installed.
    check("a folder holding only a dotfile reads as before, not installed",
          !install_layout::folderHasContent(hidden));
    check("a plain file is not an install", !install_layout::folderHasContent(aFile));
}

static void run_install_layout()
{
    testDataDirForExe();
    std::cout << "install_layout::diveTarget\n";

    // Standard <ModName>/<contents> wrapper: dive.
    expectDive("dives into normal mod-name wrapper",
               {"My Cool Mod"}, {},
               "My Cool Mod");

    // Single subdir that's itself an asset folder: don't dive. Diving meshes/
    // gives data="<...>/meshes", then OpenMW looks for meshes/foo.nif inside
    // meshes/ and never finds it.
    expectDive("does not dive into bare meshes/",   {"meshes"},   {}, QString());
    expectDive("does not dive into bare textures/", {"textures"}, {}, QString());
    expectDive("does not dive into bare sound/",    {"sound"},    {}, QString());
    expectDive("does not dive into bare music/",    {"music"},    {}, QString());
    expectDive("does not dive into bare fonts/",    {"fonts"},    {}, QString());
    expectDive("does not dive into bare bookart/",  {"bookart"},  {}, QString());
    expectDive("does not dive into bare splash/",   {"splash"},   {}, QString());
    expectDive("does not dive into bare icons/",    {"icons"},    {}, QString());
    expectDive("does not dive into bare scripts/",  {"scripts"},  {}, QString());

    // GoldSrc and Source (Half-Life, Half-Life 2, Black Mesa): a mod that is
    // one bare content folder, the engine's own mod dir, or the custom/ a
    // Source mod is packed as from inside hl2/.
    expectDive("does not dive into bare models/",   {"models"},   {}, QString());
    expectDive("does not dive into bare maps/",     {"maps"},     {}, QString());
    expectDive("does not dive into bare custom/",   {"custom"},   {}, QString());
    expectDive("does not dive into bare valve/",    {"valve"},    {}, QString());
    expectDive("does not dive into bare hl2/",      {"hl2"},      {}, QString());
    expectDive("does not dive into bare bms/",      {"bms"},      {}, QString());

    // Bethesda Data/ subfolders, same rule. The script-extender dirs are the
    // ones this bit in practice: Address Library ships as nothing but
    // SKSE/Plugins/versionlib-*.bin, so the entire archive is a single
    // top-level SKSE/. Diving in put the files in Data/Plugins/ rather than
    // Data/SKSE/Plugins/, and the game reported a missing address library.
    expectDive("does not dive into bare SKSE/",      {"SKSE"},      {}, QString());
    expectDive("does not dive into bare skse/",      {"skse"},      {}, QString());
    expectDive("does not dive into bare F4SE/",      {"F4SE"},      {}, QString());
    expectDive("does not dive into bare OBSE/",      {"OBSE"},      {}, QString());
    expectDive("does not dive into bare NVSE/",      {"NVSE"},      {}, QString());
    expectDive("does not dive into bare SFSE/",      {"SFSE"},      {}, QString());
    expectDive("does not dive into bare Interface/", {"Interface"}, {}, QString());
    expectDive("does not dive into bare Strings/",   {"Strings"},   {}, QString());
    expectDive("does not dive into bare Source/",    {"Source"},    {}, QString());

    // Cyberpunk 2077 roots: the game is overlaid whole, so a mod that is
    // nothing but archive/pc/mod/x.archive (nearly all of them) or a CET
    // mod's bin/x64/plugins/ has to keep its top folder.
    expectDive("does not dive into bare archive/", {"archive"}, {}, QString());
    expectDive("does not dive into bare r6/", {"r6"}, {}, QString());
    expectDive("does not dive into bare red4ext/", {"red4ext"}, {}, QString());
    expectDive("does not dive into bare bin/", {"bin"}, {}, QString());
    expectDive("does not dive into bare mods/", {"mods"}, {}, QString());
    expectDive("does not dive into bare engine/", {"engine"}, {}, QString());
    // Mafia III: nearly every mod is a copy of the game's sds_retail/ tree,
    // and the overlay needs it kept as the top folder.
    expectDive("does not dive into bare sds_retail/", {"sds_retail"}, {}, QString());
    expectDive("sds_retail check is case-insensitive", {"SDS_Retail"}, {}, QString());
    // Mafia II and its DE: mods are pc/ and edit/ trees over the install
    // folder. The Old Country: a mod that is only its MafiaTheOldCountry/ tree.
    expectDive("does not dive into bare pc/", {"pc"}, {}, QString());
    expectDive("does not dive into bare edit/", {"edit"}, {}, QString());
    expectDive("does not dive into bare MafiaTheOldCountry/", {"MafiaTheOldCountry"}, {},
               QString());
    // Far Cry 4: the Dunia engine reads its .fat/.dat pairs from data_win32/,
    // and a mod that is only that folder needs it kept as the top folder, or
    // the overlay lands patch.fat at the install root where nothing reads it.
    expectDive("does not dive into bare data_win32/", {"data_win32"}, {}, QString());
    expectDive("data_win32 check is case-insensitive", {"Data_Win32"}, {}, QString());
    // New Dawn and the newer Far Crys keep theirs under data_final/pc.
    expectDive("does not dive into bare data_final/", {"data_final"}, {}, QString());
    expectDive("still dives into a wrapper around pc/", {"Better Cars v2"}, {},
               "Better Cars v2");
    // A wrapper that merely CONTAINS one still dives - the rule is about the
    // wrapper's own name, not what is inside it.
    expectDive("still dives into a wrapper holding SKSE/",
               {"Address Library for SKSE Plugins"}, {},
               "Address Library for SKSE Plugins");

    // Windows-cased archives behave like lowercase ones.
    expectDive("asset-name check is case-insensitive (Meshes)",
               {"Meshes"}, {}, QString());
    expectDive("asset-name check is case-insensitive (TEXTURES)",
               {"TEXTURES"}, {}, QString());

    // FOMOD installer at root: don't dive. Diving pushes ModuleConfig.xml to
    // <modPath>/fomod/fomod/... so hasFomod() silently skips the wizard.
    expectDive("does not dive into bare fomod/",
               {"fomod"}, {}, QString());

    // Sibling files next to a subdir: don't dive. Dubdilla Location Fix had a
    // docs folder plus an .esp at root; diving orphaned the .esp.
    expectDive("does not dive when an .esp sits at the root",
               {"Documentation"}, {"Dubdilla Location Fix.esp"},
               QString());
    expectDive("does not dive when a .bsa sits at the root",
               {"Extras"}, {"MyMod.bsa"},
               QString());
    expectDive("does not dive when a readme sits at the root",
               {"Data"}, {"README.txt"},
               QString());

    // Multiple subdirs: no single root to pick.
    expectDive("does not dive when two subdirs are present",
               {"meshes", "textures"}, {},
               QString());
    expectDive("does not dive when many subdirs are present",
               {"00 Core", "01 Optional", "fomod"}, {},
               QString());

    // Empty / pathological inputs.
    expectDive("empty input → empty result", {}, {}, QString());
    expectDive("only files, no subdirs → empty result",
               {}, {"loose.esp"}, QString());

    // Only an exact bare-asset-name match blocks the dive; "MyMeshes" /
    // "ScriptPack" still dive.
    expectDive("dives when subdir merely contains 'meshes' as substring",
               {"MyMeshes"}, {},
               "MyMeshes");
    expectDive("dives when subdir merely contains 'scripts' as substring",
               {"ScriptPack"}, {},
               "ScriptPack");

    // The other end of the same rule: a mod stored one level too deep deploys
    // from its parent - and the FOMOD wizard looks there for its files too.
    std::cout << "\ninstall_layout::deployRoot\n";
    // Real folders: QFileInfo takes two paths that do not exist for the same.
    QTemporaryDir modsDir;
    const QString mods = modsDir.path();
    for (const char *sub : {"Necessity", "Address Library/SKSE", "X/f4se", "meshes",
                            "Better Boulder/Data"})
        QDir().mkpath(mods + QLatin1Char('/') + QLatin1String(sub));
    check("an ordinary mod deploys from its own folder",
          install_layout::deployRoot(mods + "/Necessity", mods) == mods + "/Necessity");
    check("one stored at its SKSE/ deploys from the folder above",
          install_layout::deployRoot(mods + "/Address Library/SKSE", mods)
              == mods + "/Address Library");
    check("in any case", install_layout::deployRoot(mods + "/X/f4se", mods) == mods + "/X");
    check("but never from the mods folder itself",
          install_layout::deployRoot(mods + "/meshes", mods) == mods + "/meshes");
    check("a folder merely called Data is a mod's own",
          install_layout::deployRoot(mods + "/Better Boulder/Data", mods)
              == mods + "/Better Boulder/Data");

    // Sixth House Minor Bases Refit ships "- OAAB" and "- No OAAB" mains; the
    // picker recommends whichever matches the modlist, so OAAB/No-OAAB
    // punctuation variants must each classify right.
    std::cout << "\ninstall_layout::classifyOaabVariant\n";
    using V = install_layout::OaabVariant;

    expectVariant("'- OAAB' build is NeedsOaab",
                  "Sixth House Minor Bases Refit - OAAB", V::NeedsOaab);
    expectVariant("'- No OAAB' build is NoOaab",
                  "Sixth House Minor Bases Refit - No OAAB", V::NoOaab);

    // Negation wins over the bare OAAB match.
    expectVariant("'No-OAAB' (hyphen)",      "Foo No-OAAB",      V::NoOaab);
    expectVariant("'No_OAAB' (underscore)",  "Foo No_OAAB",      V::NoOaab);
    expectVariant("'NoOAAB' (no separator)", "Foo NoOAAB",       V::NoOaab);
    expectVariant("'Non-OAAB'",              "Foo Non-OAAB",     V::NoOaab);
    expectVariant("'without OAAB'",          "Foo without OAAB", V::NoOaab);
    expectVariant("case-insensitive 'no oaab'", "foo no oaab",   V::NoOaab);

    // Plain OAAB builds, various punctuation.
    expectVariant("'OAAB' standalone token", "MyMod OAAB.7z",    V::NeedsOaab);
    expectVariant("'(OAAB)' parenthesised",  "MyMod (OAAB)",     V::NeedsOaab);
    expectVariant("lowercase 'oaab'",        "mymod-oaab.zip",   V::NeedsOaab);

    // Not a variant at all.
    expectVariant("no OAAB mention → None",  "Some Other Mod v2", V::None);
    // OAAB matches as a whole word, not a substring.
    expectVariant("'Oaaberration' substring → None", "Oaaberration", V::None);

    std::cout << "\n";
}

// === post_install ===

static void post_install_touch(const QString &path)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.close();
}

static void testLooksLikeGroundcover()
{
    std::cout << "\n[looksLikeGroundcover]\n";
    using post_install::looksLikeGroundcover;

    check("matches 'grass' in path",
          looksLikeGroundcover("/mods/Remiros Grass Vol1", "Remiros"));
    check("matches 'groundcover' in display name",
          looksLikeGroundcover("/mods/whatever", "Aesthesia Groundcover"));
    check("case-insensitive",
          looksLikeGroundcover("/mods/GRASS", "X"));
    check("named-hint mod (Lush Synthesis) matches with neither word",
          looksLikeGroundcover("/mods/lush_synthesis_v2", "Lush Synthesis"));
    check("unrelated mod does not match",
          !looksLikeGroundcover("/mods/Patch for Purists", "Patch for Purists"));
}

// A plugin whose name says it DELETES grass must never be classified as
// grass: groundcover= plugins are dropped from the load order, so a remover
// filed that way silently never runs - which is what Greenmote's
// deleted_groundcover.omwaddon did.
static void testNameSaysDeletesGroundcover()
{
    std::cout << "\n[nameSaysDeletesGroundcover]\n";
    using post_install::nameSaysDeletesGroundcover;

    check("the Greenmote/Groundcoverify output",
          nameSaysDeletesGroundcover("deleted_groundcover.omwaddon"));
    check("the other spellings a remover uses",
          nameSaysDeletesGroundcover("delete_grass.esp") &&
              nameSaysDeletesGroundcover("Removed Grass.esp") &&
              nameSaysDeletesGroundcover("remove_groundcover.omwaddon") &&
              nameSaysDeletesGroundcover("no_grass.esp"));
    check("case does not matter", nameSaysDeletesGroundcover("DELETED_Groundcover.ESP"));

    // The ones it must NOT swallow - these really are grass.
    check("a real groundcover mod is not a remover",
          !nameSaysDeletesGroundcover("Rem_AC.esp") &&
              !nameSaysDeletesGroundcover("Remiros' Groundcover.esp") &&
              !nameSaysDeletesGroundcover("Vurt's Groundcover - BC.esp") &&
              !nameSaysDeletesGroundcover("Aesthesia Groundcover.esp"));
    check("'Remiros' starts with 'rem' but is not 'remove'",
          !nameSaysDeletesGroundcover("Remiros_Groundcover_Fixed.esp"));
    check("a directory called deleted says nothing about the plugin",
          !nameSaysDeletesGroundcover("/mods/deleted/Grass.esp"));
    check("empty is not a remover", !nameSaysDeletesGroundcover(QString()));
}

static void testFindSplashDir()
{
    std::cout << "\n[findSplashDir]\n";
    QTemporaryDir dir;

    // Mod root is itself a Splash/ with images.
    const QString rootIsSplash = dir.filePath("ModA/Splash");
    post_install_touch(rootIsSplash + "/load1.tga");
    check("mod root that is Splash/ with images is found",
          QFileInfo(post_install::findSplashDir(rootIsSplash)).fileName()
              .compare("splash", Qt::CaseInsensitive) == 0);

    // Splash/ nested a couple levels down.
    const QString nested = dir.filePath("ModB");
    post_install_touch(nested + "/Data Files/Splash/intro.png");
    check("nested Splash/ with images is found",
          !post_install::findSplashDir(nested).isEmpty());

    // Splash/ with no images is not a splash replacer.
    const QString empty = dir.filePath("ModC");
    QDir().mkpath(empty + "/Splash");
    check("Splash/ with no images is not matched",
          post_install::findSplashDir(empty).isEmpty());

    // No splash anywhere.
    const QString none = dir.filePath("ModD");
    post_install_touch(none + "/meshes/x.nif");
    check("mod without any Splash/ returns empty",
          post_install::findSplashDir(none).isEmpty());
}

static void testNormalizeModName()
{
    std::cout << "\n[normalizeModName]\n";
    check("lowercases + drops non-alnum",
          post_install::normalizeModName("Remiros' Groundcover!") == "remirosgroundcover");
    check("keeps digits",
          post_install::normalizeModName("OAAB 2 Data") == "oaab2data");
}

static void testBundledPatchMatchesMod()
{
    std::cout << "\n[bundledPatchMatchesMod]\n";
    const QString target = post_install::normalizeModName("Remiros' Groundcover");

    check("'01 Grass for Remiros Groundcover' matches",
          post_install::bundledPatchMatchesMod("01 Grass for Remiros Groundcover", target));
    check("numbered+lettered prefix '10a Patch for Remiros Groundcover' matches",
          post_install::bundledPatchMatchesMod("10a Patch for Remiros Groundcover", target));
    check("non-numbered subfolder does not match",
          !post_install::bundledPatchMatchesMod("Grass for Remiros Groundcover", target));
    check("subfolder without 'for <target>' does not match",
          !post_install::bundledPatchMatchesMod("01 Some Textures", target));
    check("different target does not match",
          !post_install::bundledPatchMatchesMod("01 Grass for Vurt's Trees", target));
    check("short normalized name never matches",
          !post_install::bundledPatchMatchesMod("01 X for ab", post_install::normalizeModName("ab")));
}

// The Lux case, the one this exists for: Lux.esp declares Lux - Resources.esp,
// the install shipped Lux - Master plugin.esm instead, and twelve plugins
// quietly stayed out of the game.
static void testUnmetMasters()
{
    using post_install::unmetMasters;
    const QSet<QString> present{QStringLiteral("skyrim.esm"),
                                QStringLiteral("lux - master plugin.esm"),
                                QStringLiteral("lux.esp")};

    const QList<QPair<QString, QStringList>> lux{
        {QStringLiteral("Lux.esp"),
         {QStringLiteral("Skyrim.esm"), QStringLiteral("Lux - Resources.esp")}},
        {QStringLiteral("Lux - USSEP patch.esp"),
         {QStringLiteral("Lux - Resources.esp"), QStringLiteral("Lux.esp")}},
    };
    const QList<bethesda_loadorder::Held> held = unmetMasters(lux, present);
    check("both plugins are held", held.size() == 2, QString::number(held.size()));
    check("and only the master that is really absent is named",
          held.at(0).missing == QStringList{QStringLiteral("Lux - Resources.esp")} &&
              held.at(1).missing == QStringList{QStringLiteral("Lux - Resources.esp")});

    // Grouped the way the deploy summary groups it: one missing file, not two
    // separate complaints.
    const QList<bethesda_loadorder::MissingMaster> groups =
        bethesda_loadorder::missingMasters(held);
    check("grouped into one missing file", groups.size() == 1);
    check("named as the plugin spells it",
          !groups.isEmpty() && groups.at(0).master == QStringLiteral("Lux - Resources.esp"));
    check("with both plugins behind it",
          !groups.isEmpty() && groups.at(0).neededBy.size() == 2);

    // A sibling from the same archive is present, so a multi-plugin mod whose
    // patch needs its own main file is not reported.
    const QList<QPair<QString, QStringList>> sibling{
        {QStringLiteral("Lux - USSEP patch.esp"), {QStringLiteral("Lux.esp")}}};
    check("a master supplied by the mod itself is satisfied",
          unmetMasters(sibling, present).isEmpty());

    // Case is the plugin header's business, not ours.
    const QList<QPair<QString, QStringList>> cased{
        {QStringLiteral("x.esp"), {QStringLiteral("SKYRIM.ESM")}}};
    check("master names match without case", unmetMasters(cased, present).isEmpty());

    check("a plugin with no masters is never held",
          unmetMasters({{QStringLiteral("standalone.esp"), {}}}, present).isEmpty());
}

// A row with no folder has to stay addressable, or anything keyed by path
// drops it without a word - which is how a translation of a failed install
// went unmarked.
static void testStableKey()
{
    std::cout << "=== mod_row::stableKey ===\n";
    ModEntry installed;
    installed.itemType = QStringLiteral("mod");
    installed.modPath  = QStringLiteral("/mods/Lux Orbis");
    installed.rowId    = QUuid::createUuid();
    check("an installed row is addressed by its folder",
          mod_row::stableKey(installed) == installed.modPath);

    // The shape the modlist writes for an install that produced nothing:
    // a name, a url, and no path at all.
    ModEntry failed;
    failed.itemType    = QStringLiteral("mod");
    failed.customName  = QStringLiteral("Lux Orbis (main)-56095-4-5-1732873513");
    failed.rowId       = QUuid::createUuid();
    const QString key  = mod_row::stableKey(failed);
    check("a row with no folder still has a key", !key.isEmpty());
    check("and it is that row's id", key == failed.rowId.toString());

    ModEntry other = failed;
    other.rowId    = QUuid::createUuid();
    check("two folderless rows do not collide",
          mod_row::stableKey(other) != key);
    check("and a key can never be mistaken for a path",
          key.startsWith(QLatin1Char('{')) && !key.contains(QLatin1Char('/')));
}

static void run_post_install()
{
    std::cout << "=== post_install ===\n";
    testLooksLikeGroundcover();
    testNameSaysDeletesGroundcover();
    testFindSplashDir();
    testNormalizeModName();
    testBundledPatchMatchesMod();
    testUnmetMasters();
}

// -- modlist_summary ----------------------------------------------------------

static ModEntry mkSummaryMod(const QString &name, int status, bool checked,
                             qint64 size, const QString &path = {})
{
    ModEntry e;
    e.itemType      = QStringLiteral("mod");
    e.displayName   = name;
    e.installStatus = status;
    e.checked       = checked;
    e.modSize       = size;
    e.modPath       = path;
    return e;
}

static ModEntry mkSummarySep(const QString &name)
{
    ModEntry e;
    e.itemType    = QStringLiteral("separator");
    e.displayName = name;
    return e;
}

static void testFormatBytes()
{
    using modlist_summary::formatBytes;
    check("0 bytes renders as 0 B",  formatBytes(0) == "0 B",       formatBytes(0));
    check("negative renders as 0 B", formatBytes(-5) == "0 B",      formatBytes(-5));
    check("sub-KB keeps bytes",      formatBytes(512) == "512 B",   formatBytes(512));
    check("1023 B does not round up",formatBytes(1023) == "1023 B", formatBytes(1023));
    check("exactly 1 KB",            formatBytes(1024) == "1 KB",   formatBytes(1024));
    check("1.5 MB",  formatBytes(1024LL * 1024 * 3 / 2) == "1.5 MB",
          formatBytes(1024LL * 1024 * 3 / 2));
    check("2.00 GB", formatBytes(2LL * 1024 * 1024 * 1024) == "2.00 GB",
          formatBytes(2LL * 1024 * 1024 * 1024));
}

static void testComputeStats()
{
    const QList<ModEntry> rows{
        mkSummarySep("GUI"),
        mkSummaryMod("a", 1, true,  1000),
        mkSummaryMod("b", 1, false, 2000),
        mkSummarySep("World"),
        mkSummaryMod("c", 0, true,  9999),   // not installed -> ignored
        mkSummaryMod("d", 2, true,  9999),   // mid-install   -> ignored
    };
    const auto s = modlist_summary::computeStats(rows);
    check("separators counted",           s.sepCount == 2,      QString::number(s.sepCount));
    check("only installed mods counted",  s.modCount == 2,      QString::number(s.modCount));
    check("enabled mods counted",         s.enabledCount == 1,  QString::number(s.enabledCount));
    check("total bytes summed",           s.totalBytes == 3000, QString::number(s.totalBytes));
    check("enabled bytes exclude unticked",
          s.enabledBytes == 1000, QString::number(s.enabledBytes));
}

static void testComputeStatsSizeFallback()
{
    const QList<ModEntry> rows{
        mkSummaryMod("known",   1, true, 4096, "/x/known"),
        mkSummaryMod("unknown", 1, true, 0,    "/x/unknown"),
    };

    // No resolver: an unmeasured mod must still count, it just adds no bytes -
    // otherwise the counts under-report while the async size scan is in flight.
    const auto bare = modlist_summary::computeStats(rows);
    check("unmeasured mod still counts toward modCount",
          bare.modCount == 2, QString::number(bare.modCount));
    check("unmeasured mod still counts as enabled",
          bare.enabledCount == 2, QString::number(bare.enabledCount));
    check("unmeasured mod contributes no bytes",
          bare.totalBytes == 4096, QString::number(bare.totalBytes));

    // With a resolver, only the unmeasured row is looked up.
    QStringList asked;
    const auto filled = modlist_summary::computeStats(
        rows, [&](const QString &p) { asked << p; return 1024; });
    check("resolver consulted only for unknown sizes",
          asked == QStringList{"/x/unknown"}, asked.join(","));
    check("resolved size is summed",
          filled.totalBytes == 4096 + 1024, QString::number(filled.totalBytes));

    // A resolver that GIVES UP - which is what a cancelled measure does, and
    // measuring is a five-second walk of every mod folder on a real list -
    // must read as "unknown", never as a negative contribution.
    const auto cancelled = modlist_summary::computeStats(
        rows, [](const QString &) { return qint64(-1); });
    check("a refusing resolver does not subtract",
          cancelled.totalBytes == 4096, QString::number(cancelled.totalBytes));
    check("and the mod is still counted",
          cancelled.modCount == 2 && cancelled.enabledCount == 2);
}

static void testCountOutsideModsDir()
{
    QTemporaryDir tmp;
    const QString root = tmp.filePath("mods");
    QDir().mkpath(root + "/inside");
    QDir().mkpath(tmp.filePath("elsewhere/outside"));
    QDir().mkpath(tmp.filePath("mods_old/sibling"));   // prefix trap

    const QList<ModEntry> rows{
        mkSummaryMod("inside",  1, true, 0, root + "/inside"),
        mkSummaryMod("outside", 1, true, 0, tmp.filePath("elsewhere/outside")),
        mkSummaryMod("sibling", 1, true, 0, tmp.filePath("mods_old/sibling")),
        mkSummaryMod("gone",    1, true, 0, tmp.filePath("does/not/exist")),
        mkSummaryMod("uninst",  0, true, 0, tmp.filePath("elsewhere/outside")),
        mkSummarySep("sep"),
    };

    // outside + sibling. "mods_old" must not read as a child of "mods".
    check("counts installed mods outside modsDir (incl. the _old prefix trap)",
          modlist_summary::countOutsideModsDir(rows, root) == 2,
          QString::number(modlist_summary::countOutsideModsDir(rows, root)));
    check("missing folders are not counted",
          modlist_summary::countOutsideModsDir({rows[3]}, root) == 0);
    check("empty modsDir yields 0",
          modlist_summary::countOutsideModsDir(rows, QString()) == 0);
}

static void run_modlist_summary()
{
    std::cout << "=== modlist_summary ===\n";
    testFormatBytes();
    testComputeStats();
    testComputeStatsSizeFallback();
    testCountOutsideModsDir();
}

// === mod_cleanup ===

static void testUnreferenced_basic()
{
    std::cout << "\n[unreferencedFolders: unreferenced folder is returned]\n";
    const QString root = "/mods";
    const QStringList onDisk = { "Live-1-0-1", "Orphan-2-0-2" };
    const auto orphans = mod_cleanup::unreferencedFolders(
        root, onDisk, { "/mods/Live-1-0-1" });
    check("exactly the unreferenced folder comes back",
          orphans == QStringList{ "Orphan-2-0-2" },
          orphans.join(QStringLiteral(", ")));
}

static void testUnreferenced_nestedReferenceKeepsWrapper()
{
    std::cout << "\n[unreferencedFolders: dive-into-subdir install keeps its wrapper]\n";
    // install_layout::diveTarget registers the row DEEPER than the wrapper, so
    // a naive equality test would delete a live mod's folder out from under it.
    const auto orphans = mod_cleanup::unreferencedFolders(
        "/mods", { "Wrapper-1-0-1" }, { "/mods/Wrapper-1-0-1/00 Core/Data Files" });
    check("wrapper is live because a row points inside it", orphans.isEmpty(),
          orphans.join(QStringLiteral(", ")));
}

static void testUnreferenced_ignoresOutsideAndUncleanPaths()
{
    std::cout << "\n[unreferencedFolders: foreign paths ignored, trailing slash tolerated]\n";
    const auto orphans = mod_cleanup::unreferencedFolders(
        "/mods", { "A-1-0-1" }, { "/elsewhere/A-1-0-1" });
    check("a same-named folder under a DIFFERENT root does not protect it",
          orphans == QStringList{ "A-1-0-1" }, orphans.join(QStringLiteral(", ")));

    const auto kept = mod_cleanup::unreferencedFolders(
        "/mods/", { "A-1-0-1" }, { "/mods//A-1-0-1/" });
    check("unclean root and reference still match", kept.isEmpty(),
          kept.join(QStringLiteral(", ")));

    check("empty mods dir can never nominate anything for deletion",
          mod_cleanup::unreferencedFolders(QString(), { "A-1-0-1" }, {}).isEmpty());
}

static void testUnreferenced_oneModIdTwoLiveFolders()
{
    std::cout << "\n[unreferencedFolders: two live folders under one mod id survive]\n";
    // Mod 53318 ships "Dwemer Towers" and "Daedric Beacons" as separate files.
    // Both are installed and both are referenced, so neither may be swept.
    const QStringList onDisk = { "DwemerTowers-53318-1-2-1751731574",
                                 "DaedricBeacons1.1-53318-1-1-1719088915" };
    const auto orphans = mod_cleanup::unreferencedFolders(
        "/mods", onDisk,
        { "/mods/DwemerTowers-53318-1-2-1751731574",
          "/mods/DaedricBeacons1.1-53318-1-1-1719088915" });
    check("both folders sharing one mod id are kept", orphans.isEmpty(),
          orphans.join(QStringLiteral(", ")));
}

static void run_mod_cleanup()
{
    std::cout << "\n=== mod_cleanup ===\n";
    testUnreferenced_basic();
    testUnreferenced_nestedReferenceKeepsWrapper();
    testUnreferenced_ignoresOutsideAndUncleanPaths();
    testUnreferenced_oneModIdTwoLiveFolders();
}

// === variant_picker ===
//
// Modelled directly on Main Menu Redone: Data/mainmenuwallpapers/<Option>/DATA
// with the option trees spelling Data as upper-case "DATA" while the mod's own
// root spells it "Data" - the exact case hazard resolveDest exists for.

static void write(const QString &path, const QByteArray &content)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(content);
}

static void testVariantChooserDetected()
{
    std::cout << "\n[variant_picker: the Main Menu Redone shape is found]\n";
    QTemporaryDir d;
    const QString root = d.path();
    write(root + "/Data/textures/interface/objects/vim.dds", "logo");
    write(root + "/Data/mainmenuwallpapers/Blackreach/DATA/textures/interface/objects/wall.dds", "black");
    write(root + "/Data/mainmenuwallpapers/AuroraBorealis/DATA/textures/interface/objects/wall.dds", "aurora");
    write(root + "/Data/mainmenuwallpapers/AuroraBorealis/DATA/music/special/mus_maintheme.xwm", "tune");

    const auto ch = variant_picker::find(root);
    check("chooser found", !ch.dir.isEmpty(), ch.dir);
    check("chooser is the wallpapers folder",
          QFileInfo(ch.dir).fileName() == "mainmenuwallpapers", ch.dir);
    check("destination is the folder holding the chooser (the mod's Data/)",
          QFileInfo(ch.destDir).fileName() == "Data", ch.destDir);
    check("both options listed, sorted",
          ch.options == QStringList({"AuroraBorealis", "Blackreach"}),
          ch.options.join(", "));
}

static void testVariantApplyMergesCaseInsensitively()
{
    std::cout << "\n[variant_picker: applying merges DATA/ into Data/, no fork]\n";
    QTemporaryDir d;
    const QString root = d.path();
    write(root + "/Data/textures/interface/objects/vim.dds", "logo");
    write(root + "/Data/mainmenuwallpapers/Blackreach/DATA/textures/interface/objects/wall.dds", "black");
    write(root + "/Data/mainmenuwallpapers/AuroraBorealis/DATA/textures/interface/objects/wall.dds", "aurora");

    const auto ch  = variant_picker::find(root);
    const auto res = variant_picker::apply(ch, "AuroraBorealis");
    check("one file copied, no errors",
          res.copied == 1 && res.errors.isEmpty(),
          QString::number(res.copied) + " / " + res.errors.join("; "));
    QFile out(root + "/Data/textures/interface/objects/wall.dds");
    check("landed inside the EXISTING Data/textures tree",
          out.open(QIODevice::ReadOnly) && out.readAll() == "aurora");
    // The whole point of routing through resolveDest: the option spelling
    // "DATA" upper-case must not fork a second tree next to "Data".
    check("no case-forked DATA/ created beside Data/",
          !QDir(root + "/DATA").exists());
    check("existing unrelated file untouched",
          [&]{ QFile f(root + "/Data/textures/interface/objects/vim.dds");
               return f.open(QIODevice::ReadOnly) && f.readAll() == "logo"; }());

    // Re-picking replaces: last-writer-wins, the choice stays revisable.
    const auto res2 = variant_picker::apply(ch, "Blackreach");
    QFile out2(root + "/Data/textures/interface/objects/wall.dds");
    check("re-picking another option overwrites",
          res2.copied == 1 && out2.open(QIODevice::ReadOnly)
              && out2.readAll() == "black");
}

static void testVariantChooserStrictness()
{
    std::cout << "\n[variant_picker: strictness - normal mods never match]\n";
    // A texture pack whose subfolders merely organise content: no data/
    // children, so not a chooser.
    {
        QTemporaryDir d;
        write(d.path() + "/Data/textures/armor/iron/cuirass.dds", "x");
        write(d.path() + "/Data/textures/armor/steel/cuirass.dds", "y");
        check("plain texture pack has no chooser",
              variant_picker::find(d.path()).dir.isEmpty());
    }
    // One single option is not a choice.
    {
        QTemporaryDir d;
        write(d.path() + "/opts/OnlyOne/Data/textures/a.dds", "x");
        check("a single option is not a chooser",
              variant_picker::find(d.path()).dir.isEmpty());
    }
    // One subfolder without data/ disqualifies the whole candidate.
    {
        QTemporaryDir d;
        write(d.path() + "/opts/A/Data/textures/a.dds", "x");
        write(d.path() + "/opts/B/Data/textures/b.dds", "y");
        write(d.path() + "/opts/docs/readme.txt", "hi");
        check("a stray non-option subfolder disqualifies",
              variant_picker::find(d.path()).dir.isEmpty());
    }
}

static void run_variant_picker()
{
    std::cout << "\n=== variant_picker ===\n";
    testVariantChooserDetected();
    testVariantApplyMergesCaseInsensitively();
    testVariantChooserStrictness();
}

// === placeholder_state ===

// A row mid-reinstall still has its folder in the game. Counted as gone, every
// save during the install took its plugins - and every plugin needing them -
// out of the load order, and the install put them all back at the bottom.
static void testFolderInstalled()
{
    std::cout << "\n[folderInstalled: a reinstall keeps its folder, a fresh install has none]\n";
    QTemporaryDir tmp;
    const QString old = tmp.filePath("Tamriel_Data");
    QDir().mkpath(old);

    using placeholder_state::folderInstalled;
    check("an installed row", folderInstalled(1, old));
    check("an installed row, even with its folder gone (as it always was)",
          folderInstalled(1, tmp.filePath("gone")));
    check("a row being reinstalled, its folder still there", folderInstalled(2, old));
    check("not a fresh install: no folder yet", !folderInstalled(2, QString()));
    check("nor a reinstall whose folder has gone", !folderInstalled(2, tmp.filePath("gone")));
    check("nor a row waiting to download", !folderInstalled(0, old));

    ModEntry row;
    row.setData(ModRole::InstallStatus, 2);
    row.setData(ModRole::ModPath,       old);
    row.setData(ModRole::PrevModPath,   old);   // a Replace
    check("the entry form reads the same fields", folderInstalled(row));
    row.setData(ModRole::PrevModPath, QVariant());   // an update sets none
    check("an update, which stashes nothing, too", folderInstalled(row));
    row.setData(ModRole::ModPath, QVariant());
    check("the entry form of a fresh install", !folderInstalled(row));
    check("and no row at all", !folderInstalled(ModRow(nullptr)));
    ModlistModel model;
    ModEntry live;
    live.installStatus = 2;
    live.modPath = old;
    check("and a live row answers for its entry",
          folderInstalled(ModRow(&model, model.rowId(model.append(live)))));
}

// Cancelling the package picker of a Tamriel Data update called the mod "not
// installed" and cleared its path: its folder orphaned, its plugins out of the
// load order, the mod gone after a relaunch. Only a Merge was restored. An
// update or a Replace never touches the old folder before the new one lands.
static void testRestoreInstalled()
{
    std::cout << "\n[restoreInstalled: an update that did not land is still installed]\n";
    QTemporaryDir tmp;
    const QString folder = tmp.filePath("Tamriel_Data (HD)");
    QDir().mkpath(folder);
    QFile esm(folder + "/Tamriel_Data.esm");
    if (esm.open(QIODevice::WriteOnly)) esm.write("TES3");
    esm.close();
    const QDateTime installed = QDateTime::fromString("2026-08-27T10:31:02", Qt::ISODate);

    ModEntry row;
    row.setData(ModRole::InstallStatus,   2);
    row.setData(ModRole::ModPath,         folder);
    row.setData(ModRole::CustomName,      "Tamriel Data (HD)");
    row.setData(ModRole::UpdateAvailable, true);
    row.setData(ModRole::DateAdded,       installed);
    row.setData(ModRole::NexusFileId,     QVariant::fromValue(qint64(1000045000)));
    row.setData(ModRole::PendingFileId,   QVariant::fromValue(qint64(1000068816)));
    row.setData(ModRole::InstallToken,    QUuid::createUuid());
    row.setData(ModRole::DownloadProgress, 40);
    row.setCheckState(Qt::Checked);
    row.setText("⠋ Installing (mod 59927)");
    row.setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);   // busy

    check("restored", placeholder_state::restoreInstalled(row));
    check("installed again", row.installStatus == 1);
    check("at the folder it had", row.modPath == folder);
    check("still marked as having an update - none was installed", row.updateAvailable);
    check("installed when it was", row.dateAdded == installed);
    check("from the file it was", row.nexusFileId == 1000045000 && row.pendingFileId == 0);
    check("no install left in flight", row.installToken.isNull() && row.downloadProgress == 0);
    check("named as before", row.text() == "Tamriel Data (HD)", row.text());
    check("still enabled", row.checkState() == Qt::Checked);
    check("checkable and draggable again",
          (row.flags() & Qt::ItemIsUserCheckable) && (row.flags() & Qt::ItemIsDragEnabled));

    // The same transition on a live row of a model, as one update.
    ModlistModel model;
    ModEntry liveEntry;
    liveEntry.installStatus = 2;
    liveEntry.modPath = folder;
    liveEntry.customName = QStringLiteral("Live");
    const ModRow live(&model, model.rowId(model.append(liveEntry)));
    int changes = 0;
    QObject::connect(&model, &ModlistModel::dataChanged, &model,
                     [&](const QModelIndex &, const QModelIndex &, const QList<int> &) { ++changes; });
    check("a live row is restored too", placeholder_state::restoreInstalled(live)
                                        && live->isInstalled() && live->text() == QStringLiteral("Live"));
    check("in one change", changes == 1, QString::number(changes));

    // A Replace stashes the same folder in PrevModPath; a Merge names it.
    ModEntry replace;
    replace.setData(ModRole::InstallStatus, 2);
    replace.setData(ModRole::ModPath,       folder);
    replace.setData(ModRole::PrevModPath,   folder);
    check("a Replace too", placeholder_state::restoreInstalled(replace) && replace.prevModPath.isEmpty());
    ModEntry merge;
    merge.setData(ModRole::InstallStatus,   2);
    merge.setData(ModRole::MergeTargetPath, folder);
    check("a Merge, at its target", placeholder_state::restoreInstalled(merge) && merge.modPath == folder);

    // Nothing to go back to: the caller resets it as before.
    ModEntry fresh;
    fresh.setData(ModRole::InstallStatus, 2);
    check("a fresh install is not restored", !placeholder_state::restoreInstalled(fresh)
          && fresh.installStatus == 2);
    QDir().mkpath(tmp.filePath("empty"));
    ModEntry hollow;
    hollow.setData(ModRole::InstallStatus, 2);
    hollow.setData(ModRole::ModPath,       tmp.filePath("empty"));
    check("nor one whose folder is empty, as loadModList reads it",
          !placeholder_state::restoreInstalled(hollow));
    check("nor a null row", !placeholder_state::restoreInstalled(ModRow(nullptr)));
}

// A free account's update: the link is refused, the row goes back to
// installed and is marked as awaiting its own download, so the nxm:// link
// that comes back replaces without asking. The mark must survive the restore
// and go once an install lands.
static void testAwaitingUpdateDownloadLifetime()
{
    std::cout << "\n[AwaitingUpdateDownload: kept through the restore, cleared on landing]\n";
    QTemporaryDir tmp;
    const QString folder = tmp.filePath("Mod");
    QDir().mkpath(folder);
    QFile f(folder + "/Mod.esp");
    if (f.open(QIODevice::WriteOnly)) f.write("TES3");
    f.close();

    ModEntry row;
    row.setData(ModRole::InstallStatus, 2);
    row.setData(ModRole::ModPath,       folder);
    row.setData(ModRole::AwaitingUpdateDownload, true);
    check("restored", placeholder_state::restoreInstalled(row));
    check("still awaiting its update", row.awaitingUpdateDownload);
    placeholder_state::clearInstallTransients(row);
    check("cleared once an install lands", !row.awaitingUpdateDownload);
}

// === row_caption ===

// Which text takes a row's "lose" half, and the order was only ever the order
// ModListDelegate::paint's statements ran in.
static void testRowCaptionPrecedence()
{
    std::cout << "\n[row_caption: who takes the lose half]\n";
    using row_caption::LoseKind;
    row_caption::Inputs base;
    base.conflictNotices    = true;
    base.translationNotices = true;

    auto with = [&](auto edit) { row_caption::Inputs in = base; edit(in); return row_caption::choose(in); };

    const auto conflict = with([](auto &in) {
        in.overwrites    = {"Patch A\tmeshes/x.nif", "Patch B\tmeshes/y.nif", "Patch C\tz"};
        in.overwrittenBy = {"Big Overhaul\ttextures/a.dds"};
    });
    // The texts are the translation keys' values, so the checks say the same
    // through T(): the composition is what is under test, not the English.
    check("the win half names the first and counts the rest",
          conflict.win == T("caption_overwrites") + " Patch A +2", conflict.win);
    check("the lose half, the mod that overwrites this one",
          conflict.lose == T("caption_overwritten_by") + " Big Overhaul"
              && conflict.loseKind == LoseKind::OverwrittenBy, conflict.lose);

    const auto records = with([](auto &in) {
        in.sameRecords = {"Translation ES\tDIAL", "Other\tINFO"};
    });
    check("a record clash, with no file conflict to compete with",
          records.lose == T("caption_same_records").arg("DIAL", "Translation ES") + " +1"
              && records.loseKind == LoseKind::SameRecords, records.lose);
    const auto recordsUnderFiles = with([](auto &in) {
        in.overwrittenBy = {"Big Overhaul\tx"};
        in.sameRecords   = {"Translation ES\tDIAL"};
    });
    check("but never over a file conflict",
          recordsUnderFiles.loseKind == LoseKind::OverwrittenBy);

    // The bug the precedence exists for: good news over a warning.
    const auto ofUnderWarning = with([](auto &in) {
        in.overwrittenBy        = {"Big Overhaul\tx"};
        in.isTranslationOfOther = true;
        in.translationPartner   = "Tamriel Rebuilt";
    });
    check("\"translation of\" never takes the slot from a warning",
          ofUnderWarning.loseKind == LoseKind::OverwrittenBy, ofUnderWarning.lose);
    const auto ofAlone = with([](auto &in) {
        in.isTranslationOfOther = true;
        in.translationPartner   = "Tamriel Rebuilt";
    });
    check("it fills the slot nothing else wanted",
          ofAlone.lose == T("caption_translation_of").arg("Tamriel Rebuilt")
              && ofAlone.loseKind == LoseKind::TranslationOf, ofAlone.lose);

    const auto none = with([](auto &in) {
        in.overwrittenBy    = {"Big Overhaul\tx"};
        in.translationState = 1;
    });
    check("\"no translation\" takes the half over a file conflict",
          none.lose == T("caption_no_translation")
              && none.loseKind == LoseKind::NoTranslation);
    check("leaving the win half alone", with([](auto &in) {
        in.overwrites = {"A\tx"}; in.translationState = 1; }).win
          == T("caption_overwrites") + " A");
    const auto partial = with([](auto &in) {
        in.translationState  = 2;
        in.translationDetail = {"Mod.esp\tes\t40\t6000"};
    });
    check("a partial one counts against the whole",
          partial.lose == T("caption_partly_translated").arg("40", "6000")
              && partial.loseKind == LoseKind::PartlyTranslated, partial.lose);

    const auto started = with([](auto &in) {
        in.overwrittenBy         = {"Big Overhaul\tx"};
        in.translationState      = 1;
        in.translationInProgress = 1;
    });
    check("work in progress outranks every verdict",
          started.lose == T("caption_translation_in_progress")
              && started.loseKind == LoseKind::InProgress, started.lose);

    const auto quiet = with([](auto &in) {
        in.conflictNotices    = false;
        in.translationNotices = false;
        in.overwrittenBy      = {"Big Overhaul\tx"};
        in.translationState   = 1;
    });
    check("notices off say nothing",
          quiet.win.isEmpty() && quiet.lose.isEmpty() && quiet.loseKind == LoseKind::None);

    // ...with one exception, and it is the whole reason the pair caption was
    // moved out of that gate: it is read off two mod names, so it is known
    // without the scan, and hiding it behind the scan's toggle meant nobody
    // ever saw it.
    const auto pairOnly = with([](auto &in) {
        in.conflictNotices      = false;
        in.translationNotices   = false;
        in.isTranslationOfOther = true;
        in.translationPartner   = QStringLiteral("Olenveld");
    });
    check("a pair still says so with the notices off",
          pairOnly.lose == T("caption_translation_of").arg(QStringLiteral("Olenveld"))
              && pairOnly.loseKind == LoseKind::TranslationOf, pairOnly.lose);

    // The scan's own three verdicts must stay behind the toggle, because
    // only the scan can know them.
    const auto scanOnly = with([](auto &in) {
        in.translationNotices   = false;
        in.translationState     = 1;
        in.translationInProgress = 2;
        in.isTranslationOfOther = true;
        in.translationPartner   = QStringLiteral("Olenveld");
    });
    check("while red and in-progress still wait for it",
          scanOnly.loseKind == LoseKind::TranslationOf, scanOnly.lose);

    // And good news still never displaces a warning, toggle or no toggle.
    const auto pairLoses = with([](auto &in) {
        in.conflictNotices      = true;
        in.translationNotices   = false;
        in.overwrittenBy        = {"Big Overhaul\tx"};
        in.isTranslationOfOther = true;
        in.translationPartner   = QStringLiteral("Olenveld");
    });
    check("an overwrite still takes the slot from it",
          pairLoses.loseKind == LoseKind::OverwrittenBy, pairLoses.lose);

    // A translation sitting ABOVE its source mod is a red actionable error:
    // it outranks the generic "overwritten by" conflict line AND shows even
    // when both notice toggles are off.
    const auto aboveOverConflict = with([](auto &in) {
        in.conflictNotices        = true;
        in.translationNotices     = false;
        in.overwrittenBy          = {"SkyTEST\tx"};
        in.isTranslationOfOther   = true;
        in.translationAboveSource = true;
        in.translationPartner     = QStringLiteral("SkyTEST");
    });
    check("translation above source outranks overwritten-by",
          aboveOverConflict.lose == T("caption_translation_above").arg(QStringLiteral("SkyTEST"))
              && aboveOverConflict.loseKind == LoseKind::TranslationAboveSource,
          aboveOverConflict.lose);

    const auto aboveQuiet = with([](auto &in) {
        in.conflictNotices        = false;
        in.translationNotices     = false;
        in.isTranslationOfOther   = true;
        in.translationAboveSource = true;
        in.translationPartner     = QStringLiteral("SkyTEST");
    });
    check("translation above source still warns with all notices off",
          aboveQuiet.lose == T("caption_translation_above").arg(QStringLiteral("SkyTEST"))
              && aboveQuiet.loseKind == LoseKind::TranslationAboveSource,
          aboveQuiet.lose);
}

// -- mod_row: the typed view of ItemType and InstallStatus -----------------

static void testModRowAnswersFromTheTwoRoles()
{
    std::cout << "testModRowAnswersFromTheTwoRoles\n";
    ModlistModel model;
    ModEntry fresh;
    check("a blank entry is a mod, not a separator",
          mod_row::isMod(fresh) && !mod_row::isSeparator(fresh));
    check("a blank entry is not installed",
          mod_row::installStatusOf(fresh) == InstallStatus::NotInstalled
          && !mod_row::isInstalled(fresh) && !mod_row::isInstalling(fresh));

    const ModRow mod(&model, model.rowId(model.append(ModEntry::named(QStringLiteral("Mod")))));
    check("a mod row reads as one", mod_row::isMod(mod) && !mod_row::isSeparator(mod));
    ModEntry sepEntry = ModEntry::named(QStringLiteral("Sep"));
    sepEntry.itemType = ItemType::Separator;
    const ModRow sep(&model, model.rowId(model.append(sepEntry)));
    check("a separator row reads as one", mod_row::isSeparator(sep) && !mod_row::isMod(sep));

    mod_row::setInstallStatus(mod, InstallStatus::Installing);
    check("the status is stored as the int the modlist file holds",
          mod->data(ModRole::InstallStatus).toInt() == 2 && model.at(0).installStatus == 2);
    check("and read back typed", mod_row::isInstalling(mod) && !mod_row::isInstalled(mod));
    mod->setData(ModRole::InstallStatus, 1);
    check("an int written the old way reads back typed", mod_row::isInstalled(mod));

    check("a null row answers no to everything",
          !mod_row::isMod(nullptr) && !mod_row::isSeparator(nullptr)
          && !mod_row::isInstalled(nullptr) && !mod_row::isInstalling(nullptr)
          && mod_row::installStatusOf(ModRow(nullptr)) == InstallStatus::NotInstalled);
    model.removeAt(0);
    check("and so does a row that is gone", !mod_row::isMod(mod) && !mod_row::isInstalled(mod));
}

// An update lands in a parked row (another profile) through markInstalled:
// a mod the user had switched off stays off, a new mod goes in enabled.
static void testMarkInstalledKeepsAnUpdatesCheckbox()
{
    std::cout << "\n[markInstalled: an update keeps the mod enabled or disabled]\n";
    ModEntry off;
    off.installStatus   = 2;
    off.updateAvailable = true;
    off.updateFoundThisSession = true;
    off.updateDeferred  = true;      // it was turned down before it was taken
    off.checked         = false;
    placeholder_state::markInstalled(off, QStringLiteral("/mods/Updated"));
    check("an update of a disabled mod leaves it disabled", !off.checked);
    check("and clears the update marks",
          !off.updateAvailable && !off.updateFoundThisSession);
    // Including the decline: the install landed, so there is nothing left to
    // defer, and the next check starts from a clean row.
    check("and the decline with them", !off.updateDeferred);

    ModEntry fresh;
    fresh.installStatus = 2;
    fresh.checked       = false;
    placeholder_state::markInstalled(fresh, QStringLiteral("/mods/New"));
    check("a new mod goes in enabled", fresh.checked);
}

static void run_mod_row()
{
    std::cout << "\n=== mod_row ===\n";
    testModRowAnswersFromTheTwoRoles();
}

static void run_placeholder_state()
{
    std::cout << "\n=== placeholder_state ===\n";
    testFolderInstalled();
    testRestoreInstalled();
    testAwaitingUpdateDownloadLifetime();
    testMarkInstalledKeepsAnUpdatesCheckbox();
}

// Where a dropped path goes. A folder dropped on the mod list used to match
// neither predicate and vanish without a word (GitHub issue #2); the list
// accepts any local path, so the "matched nothing" case has to be visible.
static void run_drop_routing()
{
    std::cout << "\n=== drop routing ===\n";
    QTemporaryDir tmp;
    if (!tmp.isValid()) { check("temp dir", false); return; }
    const QDir root(tmp.path());
    const auto make = [&](const QString &name) {
        QFile f(root.filePath(name));
        if (f.open(QIODevice::WriteOnly)) { f.write("x"); f.close(); }
        return root.filePath(name);
    };
    const QString folder = root.filePath(QStringLiteral("A Mod Folder"));
    QDir().mkpath(folder);
    const QString zipDir = root.filePath(QStringLiteral("Trap.zip"));
    QDir().mkpath(zipDir);                       // a folder that looks like an archive
    const QString zip   = make(QStringLiteral("mod.zip"));
    const QString seven = make(QStringLiteral("mod.7z"));
    const QString wj    = make(QStringLiteral("list.wabbajack"));
    const QString txt   = make(QStringLiteral("modlist.txt"));
    const QString esp   = make(QStringLiteral("loose.esp"));
    const QString img   = make(QStringLiteral("screenshot.png"));

    const DroppedPaths r = routeDroppedPaths(
        {folder, zipDir, zip, seven, wj, txt, esp, img});

    check("a folder is registered as a mod",
          r.folders == QStringList({folder, zipDir}), r.folders.join(", "));
    check("archives are installed",
          r.archives == QStringList({zip, seven}), r.archives.join(", "));
    check("modlists are imported",
          r.imports == QStringList({wj, txt}), r.imports.join(", "));
    check("anything else is reported, never dropped on the floor",
          r.ignored == QStringList({esp, img}), r.ignored.join(", "));
    check("nothing is lost or counted twice",
          r.folders.size() + r.archives.size() + r.imports.size()
              + r.ignored.size() == 8);
    check("an empty drop routes nowhere", routeDroppedPaths({}).folders.isEmpty());
}

// Which folders of one mod the game is told about, and which the user has
// switched off. The key format has to keep matching what the patch prompt
// wrote before this existed (GitHub issue #2).
static void run_data_folder_choice()
{
    std::cout << "\n=== data folder choice ===\n";
    const QString mod = QStringLiteral("/mods/Compilation");

    check("a top-level folder keys on its name, as it always did",
          data_folder_choice::key(mod, mod + "/00 Core")
              == mod + QStringLiteral("\t00 Core"),
          data_folder_choice::key(mod, mod + "/00 Core"));
    check("a nested folder keys on its path, so two textures/ differ",
          data_folder_choice::key(mod, mod + "/01 Alt/textures")
              != data_folder_choice::key(mod, mod + "/02 Alt/textures"));
    check("a trailing slash or a dotted path does not make a new key",
          data_folder_choice::key(mod, mod + "/00 Core/")
              == data_folder_choice::key(mod, mod + "/./00 Core"));

    const QList<QPair<QString, QStringList>> dirs = {
        {mod + "/00 Core",   {"Core.esp"}},
        {mod + "/01 Hi-res", {}},
        {mod + "/02 Lo-res", {"Extra.esp", "More.esp"}},
    };
    const QSet<QString> declined = { data_folder_choice::key(mod, mod + "/02 Lo-res") };

    const auto f = data_folder_choice::folders(mod, dirs, {}, declined);
    check("every plugin folder is listed, in the order the writer emits them",
          f.size() == 3 && f.at(0).label == QStringLiteral("00 Core")
          && f.at(1).label == QStringLiteral("01 Hi-res")
          && f.at(2).label == QStringLiteral("02 Lo-res"));
    check("each carries the plugins found in it",
          f.at(0).plugins == QStringList{"Core.esp"} && f.at(1).plugins.isEmpty()
          && f.at(2).plugins.size() == 2);
    check("the switched-off one is marked, the others are not",
          f.at(0).registered && f.at(1).registered && !f.at(2).registered);

    // A mod with no plugins at all: the game hears about its resource roots
    // instead, and only then.
    const QStringList roots = { mod + "/1024", mod + "/2048" };
    const auto r = data_folder_choice::folders(mod, {}, roots,
                       { data_folder_choice::key(mod, mod + "/2048") });
    check("resource roots are offered when nothing holds a plugin",
          r.size() == 2 && r.at(0).label == QStringLiteral("1024")
          && !r.at(1).registered);
    check("and ignored when a plugin folder exists, as the writer ignores them",
          data_folder_choice::folders(mod, dirs, roots, {}).size() == 3);
    check("the same folder twice is listed once",
          data_folder_choice::folders(mod, {{mod + "/A", {}}, {mod + "/A/", {}}},
                                      {}, {}).size() == 1);
    check("a folder outside the mod still gets a label",
          data_folder_choice::folders(mod, {{"/elsewhere/Loose", {}}}, {}, {})
              .at(0).label == QStringLiteral("Loose"));
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    // English when the translations are where a build puts them (next to the
    // app, one directory up from the tests); the row-caption checks compare
    // through T() either way.
    Translator::init(QStringLiteral("english"));

    run_mod_naming();
    run_mod_cleanup();
    run_variant_picker();
    run_mod_sharing();
    run_bulk_check();
    run_folder_naming();
    run_install_layout();
    testFolderHasContent();
    run_post_install();
    testStableKey();
    run_modlist_summary();
    run_placeholder_state();
    run_mod_row();
    std::cout << "\n=== row_caption ===\n";
    testRowCaptionPrecedence();

    run_drop_routing();
    run_data_folder_choice();

    std::cout << "\n"
              << s_passed << " passed, "
              << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
