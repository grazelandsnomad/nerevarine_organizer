// plugin parser, bsa reader, master satisfaction, plugin/asset collisions.
#include "pluginparser.h"
#include "bsareader.h"
#include "master_satisfaction.h"
#include "plugin_collisions.h"
#include "asset_collisions.h"
#include "log_triage.h"
#include "log_triage_attrib.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QPair>
#include <QTemporaryDir>

#include <algorithm>
#include <cstring>
#include <iostream>

#include "test_harness.h"

// ===== plugin_parser =====

// TES3 plugin on disk: "TES3"(4) + recSize(4 LE) + 8 pad, then subrecords
// tag(4)+size(4 LE)+data. Only MAST needed; readTes3Masters skips HEDR.

static QByteArray pp_uint32le(quint32 v) {
    QByteArray b(4, '\0');
    std::memcpy(b.data(), &v, 4);
    return b;
}

static QByteArray pp_masterSubrecord(const QByteArray &name)
{
    QByteArray payload = name;
    payload.append('\0');  // null-terminated
    QByteArray sub;
    sub.append("MAST", 4);
    sub.append(pp_uint32le(payload.size()));
    sub.append(payload);
    return sub;
}

static QByteArray pp_dataSubrecord(quint64 fileSize)
{
    QByteArray payload(8, '\0');
    std::memcpy(payload.data(), &fileSize, 8);
    QByteArray sub;
    sub.append("DATA", 4);
    sub.append(pp_uint32le(8));
    sub.append(payload);
    return sub;
}

static void pp_touchFile(const QString &path)
{
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.close();
}

static void pp_writeTes3(const QString &path, const QStringList &masters)
{
    QByteArray body;
    for (const QString &m : masters) {
        body.append(pp_masterSubrecord(m.toLatin1()));
        body.append(pp_dataSubrecord(0));  // DATA follows each MAST
    }

    QByteArray file;
    file.append("TES3", 4);
    file.append(pp_uint32le(body.size()));
    file.append(QByteArray(8, '\0'));  // padding
    file.append(body);

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(file);
    f.close();
}

static void run_plugin_parser()
{
    std::cout << "=== plugin parser tests ===\n";

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        std::cout << "Could not create temp dir\n";
        return;
    }
    QDir root(tmp.path());

    {
        QString f = root.filePath("one_master.esp");
        pp_writeTes3(f, {"Morrowind.esm"});
        auto m = plugins::readTes3Masters(f);
        check("single-master TES3 parses",
              m.size() == 1 && m[0] == "Morrowind.esm");
    }
    {
        QString f = root.filePath("multi_master.esp");
        pp_writeTes3(f, {"Morrowind.esm", "Tribunal.esm", "Bloodmoon.esm"});
        auto m = plugins::readTes3Masters(f);
        check("three-master TES3 parses in order",
              m == QStringList{"Morrowind.esm", "Tribunal.esm", "Bloodmoon.esm"});
    }
    {
        // Wrong magic: empty, no throw.
        QString f = root.filePath("garbage.bin");
        QFile g(f);
        if (g.open(QIODevice::WriteOnly)) {
            g.write(QByteArray(256, 'X'));
            g.close();
        }
        check("non-TES3 file returns empty masters",
              plugins::readTes3Masters(f).isEmpty());
    }
    {
        check("missing file returns empty masters",
              plugins::readTes3Masters(root.filePath("nope.esm")).isEmpty());
    }
    {
        // A subrecord size near 4 GiB: in 32 bits `pos + size` wrapped, the
        // bound check passed and the walk went back to the start - forever.
        QString f = root.filePath("wrapping_size.esp");
        QFile g(f);
        if (g.open(QIODevice::WriteOnly)) {
            QByteArray body;
            body += "HEDR";
            const quint32 huge = 0xFFFFFFF8u;
            body += QByteArray(reinterpret_cast<const char *>(&huge), 4);
            body += QByteArray(8, '\0');
            QByteArray head = "TES3";
            const quint32 size = quint32(body.size());
            head += QByteArray(reinterpret_cast<const char *>(&size), 4);
            head += QByteArray(8, '\0');
            g.write(head + body);
            g.close();
        }
        const auto m = plugins::readMasters(f);
        check("a subrecord size that overruns the header stops the walk",
              m.ok && m.names.isEmpty() && plugins::readTes3Masters(f).isEmpty());
    }

    // collectDataFolders: modB/fomod/ skipped, modC nesting found.
    {
        QDir(root.filePath("modA")).mkpath(".");
        pp_touchFile(root.filePath("modA/modA.esp"));

        QDir(root.filePath("modB/00 Core")).mkpath(".");
        pp_touchFile(root.filePath("modB/00 Core/OAAB_Data.esm"));
        QDir(root.filePath("modB/fomod")).mkpath(".");
        pp_touchFile(root.filePath("modB/fomod/ModuleConfig.xml"));
        // .esp inside fomod/ must not be picked up
        pp_touchFile(root.filePath("modB/fomod/plugin_inside_fomod.esp"));

        QDir(root.filePath("modC/Data Files/nested")).mkpath(".");
        pp_touchFile(root.filePath("modC/Data Files/nested/mod.esp"));

        auto exts = plugins::contentExtensions();

        auto fa = plugins::collectDataFolders(root.filePath("modA"), exts);
        check("modA: root-level .esp picked up",
              fa.size() == 1 && fa[0].second == QStringList{"modA.esp"});

        auto fb = plugins::collectDataFolders(root.filePath("modB"), exts);
        bool fbOk = (fb.size() == 1)
                 && fb[0].second == QStringList{"OAAB_Data.esm"}
                 && fb[0].first.endsWith("00 Core");
        check("modB: fomod/ is skipped, 00 Core/ picked up", fbOk);

        auto fc = plugins::collectDataFolders(root.filePath("modC"), exts);
        bool fcOk = (fc.size() == 1)
                 && fc[0].second == QStringList{"mod.esp"};
        check("modC: two-deep nesting is found", fcOk);
    }
    {
        // Files at depth N still get scanned when maxDepth=N (scan runs
        // before the descend check), so put the plugin one level beyond:
        // depth 7 against default maxDepth=6.
        QString deep = root.filePath("deep/a/b/c/d/e/f/g/"); // 7 subdirs below "deep"
        QDir().mkpath(deep);
        pp_touchFile(deep + "plugin.esp");

        auto exts = plugins::contentExtensions();
        auto miss = plugins::collectDataFolders(root.filePath("deep"), exts, 6);
        auto hit  = plugins::collectDataFolders(root.filePath("deep"), exts, 8);
        check("maxDepth=6 skips plugin at depth 7",
              miss.isEmpty() || (miss.size() == 1 && !miss[0].second.contains("plugin.esp")));
        check("maxDepth=8 finds deep plugin",
              hit.size() == 1 && hit[0].second == QStringList{"plugin.esp"});
    }
    {
        check("non-existent root returns empty list",
              plugins::collectDataFolders(
                  root.filePath("absolutely_not_there"),
                  plugins::contentExtensions()).isEmpty());
    }
}

// ===== bsa_reader =====

static QByteArray br_u32le(quint32 v)
{
    QByteArray b(4, '\0');
    std::memcpy(b.data(), &v, 4);
    return b;
}

// TES3 BSA with `names` as its file table. File data omitted; the reader
// never touches it. Layout: see src/bsareader.cpp.
static QByteArray br_buildTes3Bsa(const QStringList &names)
{
    const int N = names.size();

    // Pack null-terminated names; record each block-relative offset.
    QByteArray nameBlock;
    QList<quint32> nameOffsets;
    for (const QString &n : names) {
        nameOffsets << quint32(nameBlock.size());
        nameBlock += n.toLatin1();
        nameBlock += '\0';
    }

    // hashOffset = bytes from end of 12-byte header to the hash table:
    // 8*N file records + 4*N name offsets + nameBlock.
    const quint32 hashOffset = quint32(8 * N + 4 * N + nameBlock.size());

    QByteArray out;
    out += br_u32le(0x100);               // version
    out += br_u32le(hashOffset);
    out += br_u32le(quint32(N));          // fileCount

    for (int i = 0; i < N; ++i) {
        out += br_u32le(0);               // record size
        out += br_u32le(0);               // record offset
    }
    for (int i = 0; i < N; ++i)
        out += br_u32le(nameOffsets[i]);

    out += nameBlock;

    // Hash table: 8*N bytes, content ignored by the reader.
    out.append(8 * N, '\0');

    return out;
}

static QString br_writeBsa(const QTemporaryDir &dir, const QString &name,
                           const QByteArray &bytes)
{
    const QString path = dir.filePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(bytes);
    f.close();
    return path;
}

static void br_testHappyPath()
{
    std::cout << "testHappyPath\n";

    QTemporaryDir dir;
    const QStringList in{
        "meshes\\foo.nif",
        "textures\\BAR.DDS",
        "sound\\fx\\hit.wav"
    };
    const QString path = br_writeBsa(dir, "ok.bsa", br_buildTes3Bsa(in));
    const QStringList got = bsa::listTes3BsaFiles(path);

    check("three files returned", got.size() == 3);
    check("backslashes → forward slashes",
          got.contains("meshes/foo.nif"));
    check("case lowered",
          got.contains("textures/bar.dds"));
    check("nested separator kept",
          got.contains("sound/fx/hit.wav"));
}

static void br_testMissingFile()
{
    std::cout << "testMissingFile\n";

    const QStringList got = bsa::listTes3BsaFiles("/definitely/not/here.bsa");
    check("missing file returns empty, not error", got.isEmpty());
}

static void br_testWrongVersion()
{
    std::cout << "testWrongVersion\n";

    // Valid layout, version != 0x100: a Skyrim/Oblivion BSA in a mod
    // folder. Should silently skip.
    QTemporaryDir dir;
    QByteArray blob = br_buildTes3Bsa({"meshes\\foo.nif"});
    // version -> 0x67 (TES4-era)
    QByteArray v = br_u32le(0x67);
    std::memcpy(blob.data(), v.constData(), 4);

    const QString path = br_writeBsa(dir, "skyrim-ish.bsa", blob);
    const QStringList got = bsa::listTes3BsaFiles(path);
    check("non-TES3 BSA returns empty", got.isEmpty());
}

static void br_testTruncated()
{
    std::cout << "testTruncated\n";

    QTemporaryDir dir;
    QByteArray blob = br_buildTes3Bsa({"meshes\\foo.nif", "textures\\bar.dds"});
    blob.truncate(blob.size() / 2);

    const QString path = br_writeBsa(dir, "truncated.bsa", blob);
    const QStringList got = bsa::listTes3BsaFiles(path);
    check("truncated file returns empty, doesn't crash", got.isEmpty());
}

static void br_testTooShort()
{
    std::cout << "testTooShort\n";

    QTemporaryDir dir;
    const QString path = br_writeBsa(dir, "tiny.bsa", QByteArray("ab", 2));
    const QStringList got = bsa::listTes3BsaFiles(path);
    check("sub-header file returns empty", got.isEmpty());
}

static void br_testEmptyArchive()
{
    std::cout << "testEmptyArchive\n";

    QTemporaryDir dir;
    const QString path = br_writeBsa(dir, "empty.bsa", br_buildTes3Bsa({}));
    const QStringList got = bsa::listTes3BsaFiles(path);
    check("empty archive returns empty list", got.isEmpty());
}

// Conflict scanner must still see a one-file BSA (single retexture), not
// treat it as empty/broken.
static void br_testSingleFileArchive()
{
    std::cout << "testSingleFileArchive\n";

    QTemporaryDir dir;
    const QString path = br_writeBsa(dir, "one.bsa",
                                     br_buildTes3Bsa({"meshes\\lonely.nif"}));
    const QStringList got = bsa::listTes3BsaFiles(path);
    check("one entry returned", got.size() == 1);
    check("normalised separator and case",
          got.contains("meshes/lonely.nif"));
}

// Duplicate filename entries pass through, not deduped: conflict inspector
// wants one Provider per TOC row; dedup happens higher up.
static void br_testDuplicateEntries()
{
    std::cout << "testDuplicateEntries\n";

    QTemporaryDir dir;
    const QStringList in{
        "meshes\\dup.nif", "meshes\\dup.nif", "meshes\\dup.nif"
    };
    const QString path = br_writeBsa(dir, "dup.bsa", br_buildTes3Bsa(in));
    const QStringList got = bsa::listTes3BsaFiles(path);

    check("three entries returned (duplicates preserved)", got.size() == 3);
    int dupCount = 0;
    for (const QString &e : got) if (e == "meshes/dup.nif") ++dupCount;
    check("all three are the same normalised path", dupCount == 3);
}

// Name offset past the name block must fail safely: no crash, no OOB read,
// returns empty.
static void br_testNameOffsetOutOfRange()
{
    std::cout << "testNameOffsetOutOfRange\n";

    QTemporaryDir dir;
    QByteArray blob = br_buildTes3Bsa({"meshes\\foo.nif", "textures\\bar.dds"});

    // Second name offset (N=2) lives at byte 32. Set it past the name block.
    QByteArray huge = br_u32le(0xFFFFFFFF);
    std::memcpy(blob.data() + 32, huge.constData(), 4);

    const QString path = br_writeBsa(dir, "oor.bsa", blob);
    const QStringList got = bsa::listTes3BsaFiles(path);
    check("out-of-range offset → empty, no crash", got.isEmpty());
}

// hashOffset below the mandatory sections implies a negative-size name
// block; parser must return empty, not do a negative read.
static void br_testHashOffsetTooSmall()
{
    std::cout << "testHashOffsetTooSmall\n";

    QTemporaryDir dir;
    QByteArray blob = br_buildTes3Bsa({"a", "b", "c"});
    // hashOffset (byte 4) = 12, below the 12*N=36 needed for N=3.
    QByteArray tiny = br_u32le(12);
    std::memcpy(blob.data() + 4, tiny.constData(), 4);

    const QString path = br_writeBsa(dir, "tiny-hash.bsa", blob);
    const QStringList got = bsa::listTes3BsaFiles(path);
    check("hashOffset < space required → empty", got.isEmpty());
}

// Absurd fileCount must not allocate multi-GB vectors or spin; parser
// caps at 1e6.
static void br_testAbsurdFileCount()
{
    std::cout << "testAbsurdFileCount\n";

    QTemporaryDir dir;
    QByteArray blob;
    blob += br_u32le(0x100);           // version
    blob += br_u32le(0);               // hashOffset - moot under the cap
    blob += br_u32le(0xFFFFFFFFu);     // fileCount

    const QString path = br_writeBsa(dir, "evil.bsa", blob);
    const QStringList got = bsa::listTes3BsaFiles(path);
    check("huge fileCount → empty, no OOM", got.isEmpty());
}

// ===== TES4+ BSA (Oblivion, Fallout 3/NV, Skyrim, Skyrim SE) =====

static QByteArray br_u64le(quint64 v)
{
    QByteArray b(8, '\0');
    std::memcpy(b.data(), &v, 8);
    return b;
}

// A "BSA\0" archive of `version` holding `folders` (folder name -> file
// names). No file data: like the TES3 fixture, the reader never reads any.
// The folder-record offsets are computed the way the format really writes
// them - absolute, plus totalFileNameLength - so the fixture is a fair
// stand-in even though the reader walks the blocks in order instead.
static QByteArray br_buildTes4Bsa(quint32 version,
                                  const QList<QPair<QString, QStringList>> &folders,
                                  quint32 flags = 0x3)
{
    quint32 fileCount = 0, totalFolderNameLength = 0, totalFileNameLength = 0;
    for (const auto &fo : folders) {
        fileCount += quint32(fo.second.size());
        totalFolderNameLength += quint32(fo.first.toLatin1().size() + 1);
        for (const QString &n : fo.second)
            totalFileNameLength += quint32(n.toLatin1().size() + 1);
    }
    const int recordSize = (version == 105) ? 24 : 16;
    const quint32 blocksStart =
        36 + quint32(folders.size()) * quint32(recordSize);

    // Where each folder's FILE RECORDS begin, absolute.
    QList<quint32> fileRecordAt;
    quint32        at = blocksStart;
    for (const auto &fo : folders) {
        if (flags & 0x1) at += quint32(1 + fo.first.toLatin1().size() + 1);
        fileRecordAt << at;
        at += quint32(fo.second.size()) * 16;
    }

    QByteArray out;
    out += QByteArrayLiteral("BSA\0");
    out += br_u32le(version);
    out += br_u32le(36);                      // folder records start here
    out += br_u32le(flags);
    out += br_u32le(quint32(folders.size()));
    out += br_u32le(fileCount);
    out += br_u32le(totalFolderNameLength);
    out += br_u32le(totalFileNameLength);
    out += br_u32le(0);                       // file flags

    for (int i = 0; i < folders.size(); ++i) {
        out += br_u64le(0x1122334455667788ULL);                 // name hash
        out += br_u32le(quint32(folders[i].second.size()));     // count
        if (version == 105) {
            out += br_u32le(0);                                 // padding
            out += br_u64le(fileRecordAt[i] + totalFileNameLength);
        } else {
            out += br_u32le(fileRecordAt[i] + totalFileNameLength);
        }
    }

    for (const auto &fo : folders) {
        if (flags & 0x1) {
            const QByteArray name = fo.first.toLatin1();
            out += char(name.size() + 1);     // bzstring: length counts the null
            out += name;
            out += '\0';
        }
        for (int i = 0; i < fo.second.size(); ++i) {
            out += br_u64le(0x99AABBCCDDEEFF00ULL);  // name hash
            out += br_u32le(0);                      // size
            out += br_u32le(0);                      // offset
        }
    }

    if (flags & 0x2)
        for (const auto &fo : folders)
            for (const QString &n : fo.second) { out += n.toLatin1(); out += '\0'; }

    return out;
}

// Every generation lists, and the file paths come back in the same shape the
// loose-file side uses: folder joined to name, forward slashes, lowercased.
// The two record sizes are the whole reason this is version-aware - read a
// 105 archive with 104's 16-byte folder records and every count after the
// first is garbage.
static void br_testTes4EveryVersionLists()
{
    std::cout << "testTes4EveryVersionLists\n";
    QTemporaryDir dir;
    const QList<QPair<QString, QStringList>> folders{
        {QStringLiteral("meshes\\architecture"),
         {QStringLiteral("wall.nif"), QStringLiteral("Roof.NIF")}},
        {QStringLiteral("strings"), {QStringLiteral("skyrim_english.STRINGS")}},
    };
    const QStringList want{QStringLiteral("meshes/architecture/wall.nif"),
                           QStringLiteral("meshes/architecture/roof.nif"),
                           QStringLiteral("strings/skyrim_english.strings")};

    for (quint32 v : {103U, 104U, 105U}) {
        const QString path = br_writeBsa(dir, QStringLiteral("v%1.bsa").arg(v),
                                         br_buildTes4Bsa(v, folders));
        const QStringList got = bsa::listBsaFiles(path);
        check(qPrintable(QStringLiteral("version %1 lists every file, folder and all")
                             .arg(v)),
              got == want, got.join(QLatin1Char(',')));
    }

    // A TES3 archive through the same door: the dispatcher reads the magic,
    // not the caller's expectation.
    const QString tes3 = br_writeBsa(dir, "morrowind.bsa",
                                     br_buildTes3Bsa({"meshes\\x\\Thing.NIF"}));
    check("and a Morrowind archive still lists through the same call",
          bsa::listBsaFiles(tes3) == QStringList{QStringLiteral("meshes/x/thing.nif")},
          bsa::listBsaFiles(tes3).join(QLatin1Char(',')));
    // The Morrowind-only entry point keeps refusing a Skyrim archive, which
    // is what lets the OpenMW side notice one in a Morrowind mod folder.
    check("while the TES3-only reader refuses a TES4 one",
          bsa::listTes3BsaFiles(br_writeBsa(dir, "sse.bsa",
                                            br_buildTes4Bsa(105, folders)))
              .isEmpty());
}

static void br_testTes4Edges()
{
    std::cout << "testTes4Edges\n";
    QTemporaryDir dir;
    const QList<QPair<QString, QStringList>> one{
        {QStringLiteral("textures"), {QStringLiteral("a.dds")}}};

    // Flag 0x2 off: the archive carries no names, which is the one thing
    // this reader wants. Nothing is guessed from the hashes.
    check("an archive with no file-name table lists nothing",
          bsa::listBsaFiles(br_writeBsa(dir, "nonames.bsa",
                                        br_buildTes4Bsa(104, one, /*flags=*/0x1)))
              .isEmpty());
    // Flag 0x1 off: no folder names, so the files are at the root. Rare, but
    // the format allows it and the names are still there to read.
    check("with no folder names the files list bare",
          bsa::listBsaFiles(br_writeBsa(dir, "nofolders.bsa",
                                        br_buildTes4Bsa(104, one, /*flags=*/0x2)))
              == QStringList{QStringLiteral("a.dds")},
          bsa::listBsaFiles(br_writeBsa(dir, "nofolders.bsa",
                                        br_buildTes4Bsa(104, one, 0x2)))
              .join(QLatin1Char(',')));

    QByteArray blob = br_buildTes4Bsa(104, one);
    blob.truncate(blob.size() - 3);
    check("a truncated archive lists nothing and does not crash",
          bsa::listBsaFiles(br_writeBsa(dir, "cut.bsa", blob)).isEmpty());

    QByteArray badVer = br_buildTes4Bsa(104, one);
    std::memcpy(badVer.data() + 4, br_u32le(2).constData(), 4);
    check("an unknown version is refused rather than guessed at",
          bsa::listBsaFiles(br_writeBsa(dir, "v2.bsa", badVer)).isEmpty());

    // fileCount says more files than the folder records account for.
    QByteArray liar = br_buildTes4Bsa(104, one);
    std::memcpy(liar.data() + 20, br_u32le(9).constData(), 4);
    check("a header that disagrees with its folder records is refused",
          bsa::listBsaFiles(br_writeBsa(dir, "liar.bsa", liar)).isEmpty());

    // An absurd count must not make it allocate for it.
    QByteArray huge = br_buildTes4Bsa(104, one);
    std::memcpy(huge.data() + 16, br_u32le(0xFFFFFFFFU).constData(), 4);
    check("an absurd folder count is refused, no OOM",
          bsa::listBsaFiles(br_writeBsa(dir, "huge.bsa", huge)).isEmpty());

    check("a Fallout 4 .ba2 is not a BSA and says so by listing nothing",
          bsa::listBsaFiles(br_writeBsa(dir, "f4.ba2",
                                        QByteArrayLiteral("BTDX") + QByteArray(40, '\0')))
              .isEmpty());
    check("and a missing file is empty, not an error",
          bsa::listBsaFiles("/definitely/not/here.bsa").isEmpty());
}

// The real thing, when the real thing is here: Skyrim's own Interface
// archive is a version-105 BSA holding the English string tables, which is
// exactly the case the translation check needs this reader for.
static void br_testTes4AgainstTheInstalledSkyrim()
{
    std::cout << "testTes4AgainstTheInstalledSkyrim\n";
    const QString path = QStringLiteral(
        "/mnt/nvme_4TB/SteamLibrary/steamapps/common/"
        "Skyrim Special Edition/Data/Skyrim - Interface.bsa");
    if (!QFileInfo::exists(path)) {
        std::cout << "  (skipped: no Skyrim install here)\n";
        return;
    }
    const QStringList got = bsa::listBsaFiles(path);
    check("the real archive lists a plausible number of files", got.size() > 10,
          QString::number(got.size()));
    check("including the English string table the translation check looks for",
          got.contains(QStringLiteral("strings/skyrim_english.strings")),
          got.filter(QStringLiteral("strings/")).join(QLatin1Char(',')).left(200));
    check("every path is relative, forward-slashed and lowercased",
          std::none_of(got.begin(), got.end(), [](const QString &p) {
              return p.contains('\\') || p != p.toLower() || p.startsWith('/');
          }));
}

static void run_bsa_reader()
{
    br_testHappyPath();
    br_testMissingFile();
    br_testWrongVersion();
    br_testTruncated();
    br_testTooShort();
    br_testEmptyArchive();
    br_testSingleFileArchive();
    br_testDuplicateEntries();
    br_testNameOffsetOutOfRange();
    br_testHashOffsetTooSmall();
    br_testAbsurdFileCount();
    br_testTes4EveryVersionLists();
    br_testTes4Edges();
    br_testTes4AgainstTheInstalledSkyrim();
}

// ===== master_satisfaction =====

// TES3 fixture helpers, same as the plugin-parser section.

static QByteArray ms_uint32le(quint32 v) {
    QByteArray b(4, '\0');
    std::memcpy(b.data(), &v, 4);
    return b;
}

static QByteArray ms_masterSubrecord(const QByteArray &name)
{
    QByteArray payload = name;
    payload.append('\0');
    QByteArray sub;
    sub.append("MAST", 4);
    sub.append(ms_uint32le(payload.size()));
    sub.append(payload);
    return sub;
}

static QByteArray ms_dataSubrecord(quint64 fileSize)
{
    QByteArray payload(8, '\0');
    std::memcpy(payload.data(), &fileSize, 8);
    QByteArray sub;
    sub.append("DATA", 4);
    sub.append(ms_uint32le(8));
    sub.append(payload);
    return sub;
}

static void ms_writeTes3(const QString &path, const QStringList &masters)
{
    QByteArray body;
    for (const QString &m : masters) {
        body.append(ms_masterSubrecord(m.toLatin1()));
        body.append(ms_dataSubrecord(0));
    }

    QByteArray file;
    file.append("TES3", 4);
    file.append(ms_uint32le(body.size()));
    file.append(QByteArray(8, '\0'));
    file.append(body);

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(file);
    f.close();
}

using openmw::findUnsatisfiedMasters;

// Declared MAST is satisfied -> plugin stays put.
static void ms_testSatisfiedMasterNotSuppressed(QDir &root)
{
    std::cout << "testSatisfiedMasterNotSuppressed\n";

    const QString p = root.filePath("ok.esp");
    ms_writeTes3(p, {"Morrowind.esm"});

    QSet<QString> available{"morrowind.esm"};
    const auto bad = findUnsatisfiedMasters({{"ok.esp", p}}, available);

    check("satisfied plugin not reported", !bad.contains("ok.esp"));
    check("no other entries returned",      bad.isEmpty());
}

// The lookup is a parameter because the caller usually has the lists already:
// the window keeps them per file with an mtime gate, while the default here
// opens and re-reads every enabled plugin on every sync - 475 ms over 400
// plugins warm, 16 s cold.
static void ms_testMastersLookupCanBeHandedOver()
{
    std::cout << "\n[master satisfaction: the masters lookup is injectable]\n";
    QSet<QString> available{QStringLiteral("morrowind.esm")};
    int asked = 0;
    const auto lookup = [&asked](const QString &path) -> QStringList {
        ++asked;
        // A path that does not exist on disk, so a reader would find nothing:
        // whatever comes back can only have come from here.
        return path.endsWith(QStringLiteral("child.esp"))
                   ? QStringList{QStringLiteral("Missing.esm")}
                   : QStringList{};
    };
    const auto bad = findUnsatisfiedMasters(
        {{QStringLiteral("child.esp"), QStringLiteral("/nowhere/child.esp")},
         {QStringLiteral("lone.esp"),  QStringLiteral("/nowhere/lone.esp")}},
        available, lookup);

    check("the injected lookup was used", asked > 0, QString::number(asked));
    check("and its answer decided the verdict",
          bad.contains(QStringLiteral("child.esp"))
              && !bad.contains(QStringLiteral("lone.esp")),
          QStringList(bad.begin(), bad.end()).join(','));

    // Left unset it must behave exactly as before, which for paths that are
    // not there means no masters and so nothing unsatisfied.
    const auto noneGiven = findUnsatisfiedMasters(
        {{QStringLiteral("child.esp"), QStringLiteral("/nowhere/child.esp")}}, available);
    check("without one, it falls back to reading the file", noneGiven.isEmpty());
}

// A plugin the load order does not carry is not in the game, so it cannot fail
// to find a master.
//
// Odai - Lifeblood of Balmora bundles "OLOB - Patch for Purists.esp". On a list
// without Patch for Purists that plugin is dropped from content= and from the
// load order by findUnsatisfiedMasters above - and the mod row still wore a red
// "missing masters" diamond about it, permanently, with no way to say "I know".
static void ms_testCarriedByAsksTheLoadOrder()
{
    std::cout << "testCarriedByAsksTheLoadOrder\n";
    using openmw::carriedBy;
    const QList<openmw::PluginRef> shipped{
        {"Odai - Lifeblood of Balmora.esp", "/mods/odai/Odai - Lifeblood of Balmora.esp"},
        {"OLOB - Patch for Purists.esp",    "/mods/odai/OLOB - Patch for Purists.esp"},
    };

    const auto carried = carriedBy(shipped, {"Odai - Lifeblood of Balmora.esp"});
    check("a plugin the load order carries is kept",
          carried.size() == 1 && carried[0].filename
              == QStringLiteral("Odai - Lifeblood of Balmora.esp"),
          QString::number(carried.size()));

    // The whole point: the optional patch is not asked about at all.
    for (const auto &pr : carried)
        check("the optional patch is not among them",
              pr.filename != QStringLiteral("OLOB - Patch for Purists.esp"));

    // The path is carried through, since the caller needs it to read masters.
    check("the path survives the filter",
          carried[0].fullPath
              == QStringLiteral("/mods/odai/Odai - Lifeblood of Balmora.esp"));

    // What the folder spells "OLOB - Dialogue.ESP" an external launcher may
    // write back in any case it likes, and OpenMW does not care either.
    const auto shouty = carriedBy({{"OLOB - Dialogue.ESP", "/mods/odai/OLOB - Dialogue.ESP"}},
                                  {"olob - dialogue.esp"});
    check("matching is case-insensitive", shouty.size() == 1);

    // A plugin held back for a missing master keeps its place in the load
    // order (so it returns there with its master) - and is still not in the
    // game, so still not asked about. Case-insensitive like the rest.
    const auto held = carriedBy(shipped,
                                {"Odai - Lifeblood of Balmora.esp",
                                 "OLOB - Patch for Purists.esp"},
                                {"olob - patch for purists.esp"});
    check("a held-back plugin in the load order is not carried",
          held.size() == 1
              && held[0].filename == QStringLiteral("Odai - Lifeblood of Balmora.esp"),
          QString::number(held.size()));

    // Nothing loaded means nothing can fail - the honest answer for a profile
    // that has not synced yet, not a reason to flag everything.
    check("an empty load order carries nothing",
          carriedBy(shipped, {}).isEmpty());
    check("and an empty mod offers nothing",
          carriedBy({}, {"anything.esp"}).isEmpty());
}

// MAST not in the available set -> reported.
static void ms_testMissingMasterReported(QDir &root)
{
    std::cout << "testMissingMasterReported\n";

    const QString p = root.filePath("needs_missing.esp");
    ms_writeTes3(p, {"Morrowind.esm", "DoesNotExist.esm"});

    QSet<QString> available{"morrowind.esm"};
    const auto bad = findUnsatisfiedMasters({{"needs_missing.esp", p}}, available);

    check("plugin with missing master is reported",
          bad.contains("needs_missing.esp"));
}

// Case-insensitive: "AFFresh.esm" in MAST vs "affresh.esm" available still
// counts as available.
static void ms_testMasterCaseInsensitive(QDir &root)
{
    std::cout << "testMasterCaseInsensitive\n";

    const QString p = root.filePath("case_mix.esp");
    ms_writeTes3(p, {"AFFresh.esm"});   // modder's spelling

    QSet<QString> available{"affresh.esm"}; // availableLower is lowercased
    const auto bad = findUnsatisfiedMasters({{"case_mix.esp", p}}, available);

    check("case-differing master counts as available", bad.isEmpty());
}

// Transitive: A depends on B, B depends on a missing master. Both
// suppressed in one call.
static void ms_testTransitiveSuppression(QDir &root)
{
    std::cout << "testTransitiveSuppression\n";

    const QString b = root.filePath("b.esp");
    const QString a = root.filePath("a.esp");
    ms_writeTes3(b, {"Missing.esm"});        // B depends on something not on disk
    ms_writeTes3(a, {"b.esp"});              // A depends on B

    // Seed both peer plugins; the fixpoint drops B first, then catches A
    // on the next pass.
    QSet<QString> available{"morrowind.esm", "a.esp", "b.esp"};
    const auto bad = findUnsatisfiedMasters(
        {{"b.esp", b}, {"a.esp", a}},
        available);

    check("B suppressed (direct missing master)", bad.contains("b.esp"));
    check("A suppressed transitively",            bad.contains("a.esp"));
}

// Originating bug: Hlaalu Seyda Neen bundles a patch ESP needing AFFresh.esm
// which wasn't installed. Host loads fine, AFFresh patch is suppressed, the
// Nine-holes patch (companion IS installed) stays.
static void ms_testHlaaluSeydaNeenAFFreshScenario(QDir &root)
{
    std::cout << "testHlaaluSeydaNeenAFFreshScenario\n";

    const QString host        = root.filePath("Hlaalu Seyda Neen.esp");
    const QString ninePatch   = root.filePath("HlaaluSeydaNeen_NineHoles_Patch.ESP");
    const QString affreshPatch= root.filePath("HlaaluSeydaNeen_AFFresh_Patch.ESP");
    const QString nineHoles   = root.filePath("Nine-holes.esp");

    ms_writeTes3(host,         {"Morrowind.esm"});
    ms_writeTes3(nineHoles,    {"Morrowind.esm"});
    ms_writeTes3(ninePatch,    {"Morrowind.esm", "Hlaalu Seyda Neen.esp",
                             "Nine-holes.esp"});
    ms_writeTes3(affreshPatch, {"Morrowind.esm", "Hlaalu Seyda Neen.esp",
                             "AFFresh.esm"}); // AFFresh.esm NOT installed

    QSet<QString> available{
        "morrowind.esm", "tribunal.esm", "bloodmoon.esm",
        "hlaalu seyda neen.esp",
        "nine-holes.esp",
        "hlaaluseydaneen_nineholes_patch.esp",
        "hlaaluseydaneen_affresh_patch.esp",
    };

    const auto bad = findUnsatisfiedMasters(
        {
            {"Hlaalu Seyda Neen.esp",                 host},
            {"Nine-holes.esp",                        nineHoles},
            {"HlaaluSeydaNeen_NineHoles_Patch.ESP",   ninePatch},
            {"HlaaluSeydaNeen_AFFresh_Patch.ESP",     affreshPatch},
        },
        available);

    check("host plugin NOT suppressed",
          !bad.contains("Hlaalu Seyda Neen.esp"));
    check("Nine-holes.esp NOT suppressed",
          !bad.contains("Nine-holes.esp"));
    check("Nine-holes patch (companion installed) NOT suppressed",
          !bad.contains("HlaaluSeydaNeen_NineHoles_Patch.ESP"));
    check("AFFresh patch (companion MISSING) IS suppressed",
          bad.contains("HlaaluSeydaNeen_AFFresh_Patch.ESP"));
}

// Empty inputs: no crash, empty set.
static void ms_testEmptyInputsNoop()
{
    std::cout << "testEmptyInputsNoop\n";

    QSet<QString> available;
    const auto bad = findUnsatisfiedMasters({}, available);
    check("empty input returns empty set", bad.isEmpty());
}

// Plugin file absent on disk -> readTes3Masters empty -> no masters to fail
// -> not reported. Missing files are handled by the upstream scrub, not here.
static void ms_testMissingPluginFileNotReported(QDir &root)
{
    std::cout << "testMissingPluginFileNotReported\n";

    QSet<QString> available{"morrowind.esm"};
    const auto bad = findUnsatisfiedMasters(
        {{"never_written.esp", root.filePath("never_written.esp")}},
        available);
    check("absent plugin file treated as empty-masters",
          !bad.contains("never_written.esp"));
}

static void run_master_satisfaction()
{
    std::cout << "=== master_satisfaction tests ===\n";

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        std::cout << "Could not create temp dir\n";
        return;
    }
    QDir root(tmp.path());

    ms_testMastersLookupCanBeHandedOver();
    ms_testSatisfiedMasterNotSuppressed(root);
    ms_testMissingMasterReported(root);
    ms_testCarriedByAsksTheLoadOrder();
    ms_testMasterCaseInsensitive(root);
    ms_testTransitiveSuppression(root);
    ms_testHlaaluSeydaNeenAFFreshScenario(root);
    ms_testEmptyInputsNoop();
    ms_testMissingPluginFileNotReported(root);
}

// ===== plugin_collisions =====

using openmw::CollisionInput;
using openmw::findPluginBasenameCollisions;

static CollisionInput pc_mod(const QString &label,
                             const QString &dataRoot,
                             const QStringList &plugins)
{
    CollisionInput ci;
    ci.modLabel = label;
    ci.pluginDirs = {{dataRoot, plugins}};
    return ci;
}

// Empty input -> empty report.
static void pc_testEmpty()
{
    std::cout << "testEmpty\n";
    auto r = findPluginBasenameCollisions({});
    check("no collisions on empty input",
          r.collisions.isEmpty() && r.totalPluginsChecked == 0);
}

// Disjoint plugin sets -> no collisions.
static void pc_testDisjoint()
{
    std::cout << "testDisjoint\n";
    QList<CollisionInput> mods = {
        pc_mod("A", "/mods/A", {"A.esp"}),
        pc_mod("B", "/mods/B", {"B.esp"}),
    };
    auto r = findPluginBasenameCollisions(mods);
    check("two mods, two plugins, no overlap",
          r.collisions.isEmpty() && r.totalPluginsChecked == 2);
}

// Motivating case: Rocky_WG_Base_1.1.esp in three mods.
static void pc_testRockyWGCollision()
{
    std::cout << "testRockyWGCollision\n";
    QList<CollisionInput> mods = {
        pc_mod("Rocky West Gash",
            "/mods/Rocky_WG_Base",
            {"Rocky_WG_Base_1.1.esp"}),
        pc_mod("Caldera Priory",
            "/mods/CalderaPriory/01 Rocky West Gash Patch",
            {"Rocky_WG_Base_1.1.esp"}),
        pc_mod("Caldera Priory",
            "/mods/CalderaPriory/03 Rocky WG Aggressively Compatible",
            {"Rocky_WG_Base_1.1.esp"}),
    };
    auto r = findPluginBasenameCollisions(mods);
    check("one collision surfaced",
          r.collisions.size() == 1,
          QString::number(r.collisions.size()));
    if (r.collisions.isEmpty()) return;

    const auto &c = r.collisions.first();
    check("collision basename captured case-preserved",
          c.basename == "Rocky_WG_Base_1.1.esp");
    check("three providers recorded", c.providers.size() == 3,
          QString::number(c.providers.size()));

    // This triple is the exact shape the Caldera Priory FOMOD produced;
    // keep the assertion specific.
    bool baseSeen = false, p01Seen = false, p03Seen = false;
    for (const auto &p : c.providers) {
        if (p.dataRoot.endsWith("Rocky_WG_Base"))                               baseSeen = true;
        if (p.dataRoot.endsWith("01 Rocky West Gash Patch"))                    p01Seen = true;
        if (p.dataRoot.endsWith("03 Rocky WG Aggressively Compatible"))         p03Seen = true;
    }
    check("base mod provider present",     baseSeen);
    check("01 patch provider present",     p01Seen);
    check("03 patch provider present",     p03Seen);
}

// FOO.ESP and foo.esp are the same VFS entry everywhere that matters; the
// detector must collapse them.
static void pc_testCaseInsensitive()
{
    std::cout << "testCaseInsensitive\n";
    QList<CollisionInput> mods = {
        pc_mod("Upper", "/mods/U", {"FOO.ESP"}),
        pc_mod("Lower", "/mods/L", {"foo.esp"}),
    };
    auto r = findPluginBasenameCollisions(mods);
    check("case-different names reported as a single collision",
          r.collisions.size() == 1);
    if (r.collisions.isEmpty()) return;
    // First-seen spelling wins for display; here "FOO.ESP".
    check("display basename is first-seen spelling",
          r.collisions.first().basename == "FOO.ESP",
          r.collisions.first().basename);
}

// Same (mod, root) pair with the same basename twice must NOT self-collide;
// only >1 distinct provider counts. Guards the caller double-building
// pluginDirs.
static void pc_testSameModSameRootNoSelfCollision()
{
    std::cout << "testSameModSameRootNoSelfCollision\n";
    CollisionInput ci;
    ci.modLabel = "Dup";
    ci.pluginDirs = {
        {"/mods/D", {"Dup.esp"}},
        {"/mods/D", {"Dup.esp"}},  // identical
    };
    auto r = findPluginBasenameCollisions({ci});
    check("identical (modLabel, dataRoot) pairs don't self-collide",
          r.collisions.isEmpty());
}

// Same mod, two different data roots, same basename: a real within-mod
// FOMOD-extract bug, must be reported.
static void pc_testSameModDifferentRootsIsReported()
{
    std::cout << "testSameModDifferentRootsIsReported\n";
    CollisionInput ci;
    ci.modLabel = "FomodMess";
    ci.pluginDirs = {
        {"/mods/F/01 Core",   {"Plugin.esp"}},
        {"/mods/F/02 Altern", {"Plugin.esp"}},
    };
    auto r = findPluginBasenameCollisions({ci});
    check("same mod, two roots, same basename → reported",
          r.collisions.size() == 1);
    if (!r.collisions.isEmpty()) {
        check("both data roots listed",
              r.collisions.first().providers.size() == 2);
    }
}

// Output sorted by basename (case-insensitive) so the Inspector order
// doesn't depend on modlist order.
static void pc_testDeterministicOrdering()
{
    std::cout << "testDeterministicOrdering\n";
    QList<CollisionInput> mods = {
        pc_mod("M1", "/m1", {"Zebra.esp", "Alpha.esp"}),
        pc_mod("M2", "/m2", {"Zebra.esp", "Alpha.esp"}),
    };
    auto r = findPluginBasenameCollisions(mods);
    check("two collisions", r.collisions.size() == 2);
    if (r.collisions.size() >= 2) {
        check("Alpha sorted before Zebra",
              r.collisions[0].basename.toLower() <
              r.collisions[1].basename.toLower(),
              r.collisions[0].basename + " / " + r.collisions[1].basename);
    }
}

// totalPluginsChecked counts every basename seen, not just colliding ones,
// so the UI can say "checked N plugins, found M collisions".
static void pc_testTotalCountsNonCollidingToo()
{
    std::cout << "testTotalCountsNonCollidingToo\n";
    QList<CollisionInput> mods = {
        pc_mod("A", "/a", {"Shared.esp", "A_only.esp"}),
        pc_mod("B", "/b", {"Shared.esp", "B_only.esp"}),
    };
    auto r = findPluginBasenameCollisions(mods);
    check("total counts 4 plugin rows even though only 1 collides",
          r.totalPluginsChecked == 4,
          QString::number(r.totalPluginsChecked));
    check("exactly one collision", r.collisions.size() == 1);
}

static void run_plugin_collisions()
{
    pc_testEmpty();
    pc_testDisjoint();
    pc_testRockyWGCollision();
    pc_testCaseInsensitive();
    pc_testSameModSameRootNoSelfCollision();
    pc_testSameModDifferentRootsIsReported();
    pc_testDeterministicOrdering();
    pc_testTotalCountsNonCollidingToo();
}

// ===== asset_collisions =====

using openmw::AssetCaseInput;
using openmw::findAssetCaseCollisions;

// Empty input -> empty report.
static void ac_testEmpty()
{
    std::cout << "testEmpty\n";
    auto r = findAssetCaseCollisions({});
    check("no hits on empty input",
          r.mods.isEmpty() && r.totalFilesChecked == 0);
}

// All paths distinct even case-insensitively -> no hits.
static void ac_testNoCollision()
{
    std::cout << "testNoCollision\n";
    AssetCaseInput in;
    in.modLabel = "Clean";
    in.dataRoot = "/mods/Clean";
    in.relPaths = {"Scripts/Player.lua", "Meshes/Actor.nif", "Textures/Actor.dds"};
    auto r = findAssetCaseCollisions({in});
    check("disjoint paths produce no hits", r.mods.isEmpty());
    check("total files counted", r.totalFilesChecked == 3,
          QString::number(r.totalFilesChecked), "3");
}

// Motivating case: Player.lua + player.lua in the same data root.
static void ac_testLuaCaseCollision()
{
    std::cout << "testLuaCaseCollision\n";
    AssetCaseInput in;
    in.modLabel = "SomeMod";
    in.dataRoot = "/mods/SomeMod/Data Files";
    in.relPaths = {"Scripts/Player.lua", "Scripts/player.lua", "Meshes/actor.nif"};
    auto r = findAssetCaseCollisions({in});
    check("one mod affected", r.mods.size() == 1,
          QString::number(r.mods.size()), "1");
    check("total files counted", r.totalFilesChecked == 3,
          QString::number(r.totalFilesChecked), "3");
    if (r.mods.isEmpty()) return;
    const auto &m = r.mods.first();
    check("modLabel preserved", m.modLabel == "SomeMod");
    check("dataRoot preserved", m.dataRoot == "/mods/SomeMod/Data Files");
    check("one hit", m.hits.size() == 1,
          QString::number(m.hits.size()), "1");
    if (m.hits.isEmpty()) return;
    const auto &h = m.hits.first();
    check("lowercased key correct", h.lowercasedRel == "scripts/player.lua",
          h.lowercasedRel, "scripts/player.lua");
    check("both spellings present", h.spellings.size() == 2,
          QString::number(h.spellings.size()), "2");
    check("spellings contain Player.lua", h.spellings.contains("Scripts/Player.lua"));
    check("spellings contain player.lua", h.spellings.contains("Scripts/player.lua"));
}

// Exact duplicate paths (same spelling twice) must NOT self-collide.
static void ac_testExactDuplicateNoSelfCollision()
{
    std::cout << "testExactDuplicateNoSelfCollision\n";
    AssetCaseInput in;
    in.modLabel = "Dup";
    in.dataRoot = "/mods/Dup";
    in.relPaths = {"Scripts/Foo.lua", "Scripts/Foo.lua"}; // same exact path twice
    auto r = findAssetCaseCollisions({in});
    check("exact duplicate does not self-collide", r.mods.isEmpty());
}

// Two data roots for the same mod: each root scans independently;
// cross-root comparison is out of scope here.
static void ac_testTwoInputsIndependent()
{
    std::cout << "testTwoInputsIndependent\n";
    AssetCaseInput a;
    a.modLabel = "ModA";
    a.dataRoot = "/mods/A/root1";
    a.relPaths = {"Scripts/Player.lua"};

    AssetCaseInput b;
    b.modLabel = "ModA";
    b.dataRoot = "/mods/A/root2";
    b.relPaths = {"Scripts/player.lua"};  // different root, not a within-root collision

    auto r = findAssetCaseCollisions({a, b});
    check("cross-root is not flagged", r.mods.isEmpty());
    check("both files counted", r.totalFilesChecked == 2,
          QString::number(r.totalFilesChecked), "2");
}

// Multiple hits in the same data root.
static void ac_testMultipleHitsInOneRoot()
{
    std::cout << "testMultipleHitsInOneRoot\n";
    AssetCaseInput in;
    in.modLabel = "Multi";
    in.dataRoot = "/mods/Multi";
    in.relPaths = {
        "Scripts/Player.lua", "Scripts/player.lua",       // collision 1
        "Textures/Icon.dds",  "Textures/icon.dds",        // collision 2
        "Meshes/Actor.nif",                                // no collision
    };
    auto r = findAssetCaseCollisions({in});
    check("one mod in report", r.mods.size() == 1);
    check("total files counted", r.totalFilesChecked == 5,
          QString::number(r.totalFilesChecked), "5");
    if (r.mods.isEmpty()) return;
    check("two hits found", r.mods.first().hits.size() == 2,
          QString::number(r.mods.first().hits.size()), "2");
}

static void run_asset_collisions()
{
    ac_testEmpty();
    ac_testNoCollision();
    ac_testLuaCaseCollision();
    ac_testExactDuplicateNoSelfCollision();
    ac_testTwoInputsIndependent();
    ac_testMultipleHitsInOneRoot();
}

// -- log_triage ---------------------------------------------------------------
// The parser had no coverage at all. These pin the shape that mattered in
// practice: a save-game dependency warning must NOT read as a broken install.
namespace triage_section {
using namespace openmw;

static const LogIssue *find(const LogTriageReport &r, LogIssueKind k,
                            const QString &target)
{
    for (const LogIssue &i : r.issues)
        if (i.kind == k && i.target.compare(target, Qt::CaseInsensitive) == 0)
            return &i;
    return nullptr;
}

static void testSaveGameDependencyIsItsOwnKind()
{
    std::cout << "\n[log_triage: 'Saved game dependency' is benign, not an error]\n";
    // Verbatim from a real openmw.log where all three mods were installed and
    // loading fine; the save simply predated a plugin rename.
    const QString log =
        "[23:50:43.120 I] Loading content file OAAB - Tombs and Towers.esm\n"
        "[23:50:48.072 W] Warning: Saved game dependency OAAB - Tombs and Towers.ESP is missing.\n"
        "[23:50:48.072 W] Warning: Saved game dependency Trackless Grazeland OAAB Dwemer Pavements Patch.ESP is missing.\n";
    const LogTriageReport r = triageOpenMWLog(log, {});

    check("both save dependencies classified",
          find(r, LogIssueKind::SaveGameDependency, "OAAB - Tombs and Towers.ESP")
              && find(r, LogIssueKind::SaveGameDependency,
                      "Trackless Grazeland OAAB Dwemer Pavements Patch.ESP"));
    check("a name with spaces is captured whole",
          find(r, LogIssueKind::SaveGameDependency,
               "Trackless Grazeland OAAB Dwemer Pavements Patch.ESP") != nullptr,
          r.issues.isEmpty() ? "" : r.issues.first().target);

    // The regression: these used to fall through to OtherError and read as a
    // broken install, which sent the user reinstalling healthy mods.
    for (const LogIssue &i : r.issues)
        check("not misfiled as a generic error",
              i.kind != LogIssueKind::OtherError, i.target);
    check("not misfiled as a missing plugin",
          find(r, LogIssueKind::MissingPlugin, "OAAB - Tombs and Towers.ESP") == nullptr);
    // The owning mod is usually still installed under the NEW name, so naming
    // it would accuse a mod that works.
    for (const LogIssue &i : r.issues)
        check("no mod is blamed", i.suspectMod.isEmpty(), i.suspectMod);
}

static void testRealErrorsStillClassified()
{
    std::cout << "\n[log_triage: genuine failures keep their own kinds]\n";
    const QString log =
        "[10:00:00.000 E] File \"Patch.esp\" asks for parent file \"Base.esm\", "
        "but it is not available\n"
        "[10:00:01.000 E] Fatal error: Failed loading Ghost.esp: "
        "the content file does not exist\n"
        "[10:00:02.000 W] Warning: Saved game dependency Old.ESP is missing.\n";
    const LogTriageReport r = triageOpenMWLog(log, {});
    check("missing master still detected",
          find(r, LogIssueKind::MissingMaster, "Patch.esp") != nullptr);
    check("missing plugin still detected",
          find(r, LogIssueKind::MissingPlugin, "Ghost.esp") != nullptr);
    check("save dependency detected alongside them",
          find(r, LogIssueKind::SaveGameDependency, "Old.ESP") != nullptr);
    check("three distinct issues", r.issues.size() == 3,
          QString::number(r.issues.size()));
}

static void testRepeatsCollapse()
{
    std::cout << "\n[log_triage: the same save dependency repeated collapses to one]\n";
    QString log;
    for (int i = 0; i < 20; ++i)
        log += "[10:00:00.000 W] Warning: Saved game dependency Old.ESP is missing.\n";
    const LogTriageReport r = triageOpenMWLog(log, {});
    check("deduped to a single issue", r.issues.size() == 1,
          QString::number(r.issues.size()));
}

// The shape that sent the user here: a record id, not a filename, so none of
// the asset patterns can see it and the catch-all used to swallow it.
static void testCellReferencesAreTheirOwnKind()
{
    std::cout << "\n[log_triage: 'Cell reference is not found' is an object, not noise]\n";
    // Verbatim from the user's openmw.log (Daedric Shrine Overhaul placing
    // objects The Doors of Oblivion was meant to define).
    QString log =
        "[12:09:53.927 E] Cell reference \"bs_flora_brittleb2\" is not found!\n"
        "[12:09:55.086 E] Cell reference \"bs_ash_guardian1\" is not found!\n";
    // The same object again, seconds later: one error, not two.
    for (int i = 0; i < 18; ++i)
        log += QStringLiteral("[12:09:5%1.086 E] Cell reference \"bs_flora_brittleb2\" is not found!\n")
                   .arg(i % 10);
    const LogTriageReport r = triageOpenMWLog(log, {});

    const LogIssue *brittle = find(r, LogIssueKind::MissingCellRef, "bs_flora_brittleb2");
    check("the record id is the issue, captured whole", brittle != nullptr,
          r.issues.isEmpty() ? QStringLiteral("no issues") : r.issues.first().target);
    check("two distinct objects, however many lines", r.issues.size() == 2,
          QString::number(r.issues.size()));
    check("repeats at other timestamps are counted, not re-listed",
          brittle && brittle->count == 19,
          QString::number(brittle ? brittle->count : -1), QStringLiteral("19"));
    for (const LogIssue &i : r.issues)
        check("not left to the catch-all", i.kind != LogIssueKind::OtherError, i.target);
}

// The budget bug underneath it: an unclassified message repeated at a new
// timestamp each time counted as a new issue and spent the whole allowance.
static void testTimestampsDoNotMakeNewErrors()
{
    std::cout << "\n[log_triage: the same unknown error at two times is one error]\n";
    QString log;
    for (int i = 0; i < 12; ++i)
        log += QStringLiteral("[10:00:%1.000 E] Something unheard of went wrong\n")
                   .arg(i, 2, 10, QLatin1Char('0'));
    log += "[10:01:00.000 E] A different unheard-of thing went wrong\n";
    const LogTriageReport r = triageOpenMWLog(log, {});
    check("two issues, not thirteen", r.issues.size() == 2,
          QString::number(r.issues.size()));
    check("the repeat count carries the weight",
          !r.issues.isEmpty() && r.issues.first().count == 12,
          QString::number(r.issues.isEmpty() ? -1 : r.issues.first().count));
    check("and the timestamp is not part of what is shown",
          !r.issues.isEmpty()
              && !r.issues.first().target.startsWith(QLatin1Char('[')),
          r.issues.isEmpty() ? QString() : r.issues.first().target);
}

// Attribution: the plugin that PLACES the object contains the id as bytes.
static void testRecordIdsResolveToTheModThatPlacesThem()
{
    std::cout << "\n[log_triage: a record id names the mod whose plugin holds it]\n";
    QTemporaryDir tmp;
    const QString a = tmp.filePath("ShrineMod/Shrine.esp");
    const QString b = tmp.filePath("OtherMod/Other.esp");
    QDir().mkpath(QFileInfo(a).absolutePath());
    QDir().mkpath(QFileInfo(b).absolutePath());
    {
        QFile f(a);
        check("the placing plugin is written", f.open(QIODevice::WriteOnly));
        f.write(QByteArray("TES3\0\0junk", 11));
        f.write(QByteArray("bs_In_DAE_roomMB_L_cor_01"));
        f.write(QByteArray(8192, 'x'));
    }
    {
        QFile f(b);
        check("and an innocent one beside it", f.open(QIODevice::WriteOnly));
        f.write(QByteArray(4096, 'y'));
    }
    QList<AttribSource> sources{
        {QStringLiteral("Other Mod"), {b}},
        {QStringLiteral("Shrine Overhaul"), {a}},
    };
    const QHash<QString, QString> owners = modsMentioningIds(
        sources, {QStringLiteral("bs_In_DAE_roomMB_L_cor_01"),
                  QStringLiteral("bs_nobody_has_this")});
    check("the mod whose plugin holds the id is named",
          owners.value(QStringLiteral("bs_in_dae_roommb_l_cor_01"))
              == QStringLiteral("Shrine Overhaul"),
          owners.value(QStringLiteral("bs_in_dae_roommb_l_cor_01")));
    check("an id nobody holds stays unattributed",
          !owners.contains(QStringLiteral("bs_nobody_has_this")));
}
} // namespace triage_section

static void run_log_triage()
{
    std::cout << "\n=== log_triage ===\n";
    triage_section::testSaveGameDependencyIsItsOwnKind();
    triage_section::testRealErrorsStillClassified();
    triage_section::testRepeatsCollapse();
    triage_section::testCellReferencesAreTheirOwnKind();
    triage_section::testTimestampsDoNotMakeNewErrors();
    triage_section::testRecordIdsResolveToTheModThatPlacesThem();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    run_plugin_parser();
    run_bsa_reader();
    run_master_satisfaction();
    run_plugin_collisions();
    run_asset_collisions();
    run_log_triage();

    std::cout << "\n"
              << s_passed << " passed, "
              << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
