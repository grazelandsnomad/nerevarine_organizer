// Deleted references in a plugin, read off the record headers.
//
// The run this exists for: DynDOLOD 3 on 2026-12-16 stopped with "Error:
// Deleted large references found. The following plugins need to be cleaned
// with xEdit QuickAutoClean: Update.esm, Dawnguard.esm, HearthFires.esm,
// ccvsvsse004-beafarmer.esl", eleven minutes in. Update.esm's offender was
// [REFR:000C8701]. The pre-flight has to find the same plugins first.

#include "plugin_deleted.h"
#include "plugin_bytes.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

using plugin_bytes::kFlagCompressed;
using plugin_bytes::kFlagDeleted;

QByteArray exterior(const QByteArray &records, quint32 cellGroupType = 9);

void put32(QByteArray &b, quint32 v)
{
    b.append(char(v & 0xff));
    b.append(char((v >> 8) & 0xff));
    b.append(char((v >> 16) & 0xff));
    b.append(char((v >> 24) & 0xff));
}

// One record: the 24-byte header and a body.
QByteArray rec(const char *type, quint32 flags, quint32 formId,
               const QByteArray &body = {})
{
    QByteArray r;
    r.append(type, 4);
    put32(r, quint32(body.size()));
    put32(r, flags);
    put32(r, formId);
    r.append(QByteArray(8, '\0'));
    r.append(body);
    return r;
}

// One group around its children; the size includes the header, as on disk.
QByteArray grup(const char *label, quint32 type, const QByteArray &children)
{
    QByteArray g;
    g.append("GRUP", 4);
    put32(g, quint32(24 + children.size()));
    g.append(label, 4);
    put32(g, type);
    g.append(QByteArray(8, '\0'));
    g.append(children);
    return g;
}

// A plugin: a TES4 header record naming `masters`, then the groups.
QByteArray plugin(const QByteArray &groups, const char *magic = "TES4",
                  const QStringList &masters = {})
{
    QByteArray fields;
    for (const QString &m : masters) {
        const QByteArray name = m.toLatin1() + '\0';
        fields.append("MAST", 4);
        fields.append(char(name.size() & 0xff));
        fields.append(char((name.size() >> 8) & 0xff));
        fields.append(name);
        fields.append("DATA", 4);
        fields.append(char(8));
        fields.append(char(0));
        fields.append(QByteArray(8, '\0'));
    }
    QByteArray out;
    out.append(magic, 4);
    put32(out, quint32(fields.size()));
    put32(out, 0); // flags
    put32(out, 0); // form id
    out.append(QByteArray(8, '\0'));
    out.append(fields);
    out.append(groups);
    return out;
}


// What a compressed record's body looks like: the uncompressed size, then a
// zlib stream (qCompress prepends a big-endian length that is not part of it).
QByteArray compressedBody(const QByteArray &raw)
{
    QByteArray z = qCompress(raw);
    z.remove(0, 4);
    QByteArray body;
    put32(body, quint32(raw.size()));
    body.append(z);
    return body;
}

QByteArray refr(quint32 formId, quint32 flags = 0,
                const QByteArray &body = QByteArray(12, 'x'))
{
    return rec("REFR", flags, formId, body);
}

QString hex(const QList<quint32> &ids)
{
    QStringList out;
    for (quint32 id : ids) out << QString::number(id, 16);
    return out.join(QLatin1Char(','));
}

void testFlatGroups()
{
    std::cout << "\n[plugin_deleted: deleted REFRs in a flat group]\n";

    const QByteArray       clean = plugin(grup("CELL", 0, refr(0x1001) + refr(0x1002)));
    plugin_deleted::Report r = plugin_deleted::scanBytes(clean.constData(), clean.size());
    check("a clean plugin is valid", r.valid);
    check("a clean plugin has no deleted references", r.deletedRefs == 0 && !r.dirty());
    check("a clean plugin has no deleted records of other kinds", r.deletedOther == 0);

    const QByteArray one = plugin(
        grup("CELL", 0, refr(0x1001) + refr(0x000C8701, kFlagDeleted) + refr(0x1003)));
    r = plugin_deleted::scanBytes(one.constData(), one.size());
    check("one deleted REFR is counted", r.deletedRefs == 1,
          QString::number(r.deletedRefs), "1");
    check("an interior deletion leaves no sample", r.sample.isEmpty(), hex(r.sample));
    check("an interior deletion alone is not DynDOLOD's concern", !r.dirty());

    const QByteArray npc = plugin(grup("NPC_", 0, rec("NPC_", kFlagDeleted, 0x2001)));
    r                    = plugin_deleted::scanBytes(npc.constData(), npc.size());
    check("a deleted NPC_ is not a deleted reference", r.deletedRefs == 0);
    check("but it is counted among the other kinds", r.deletedOther == 1);
    check("and leaves the verdict clean too", !r.dirty());

    const QByteArray achr = plugin(
        grup("CELL", 0, rec("ACHR", kFlagDeleted, 0x2002) + refr(0x2003, kFlagDeleted)));
    r = plugin_deleted::scanBytes(achr.constData(), achr.size());
    check("ACHR beside a REFR: one of each", r.deletedRefs == 1 && r.deletedOther == 1);
}

void testBodiesAreSkippedNotRead()
{
    std::cout << "\n[plugin_deleted: compressed bodies are stepped over by their on-disk "
                 "size]\n";

    const QByteArray raw(400, 'r');
    const QByteArray comp =
        refr(0x3001, kFlagDeleted | kFlagCompressed, compressedBody(raw));
    const QByteArray p =
        plugin(grup("CELL", 0, comp + refr(0x3002, kFlagDeleted) + refr(0x3003)));
    const plugin_deleted::Report r = plugin_deleted::scanBytes(p.constData(), p.size());
    check("the compressed deleted REFR is counted", r.deletedRefs == 2,
          QString::number(r.deletedRefs), "2");
    check("and the record after it was still visited", r.deletedRefs == 2);
}

void testNestedWorldspace()
{
    std::cout << "\n[plugin_deleted: a REFR six groups deep in a worldspace]\n";

    // WRLD top group > WRLD record + world children (1) > exterior block (4)
    // > sub-block (5) > CELL + cell children (6) > temporary (9) > REFR.
    const QByteArray temp =
        grup("\0\0\0\0", 9, refr(0x000C8701, kFlagDeleted) + refr(0x4002));
    const QByteArray children = grup("\0\0\0\0", 6, temp);
    const QByteArray cell     = rec("CELL", 0, 0x00008F29) + children;
    const QByteArray sub      = grup("\0\0\0\0", 5, cell);
    const QByteArray block    = grup("\0\0\0\0", 4, sub);
    const QByteArray world    = grup("\0\0\0\0", 1, block);
    const QByteArray top      = grup("WRLD", 0, rec("WRLD", 0, 0x0000003C) + world);
    // A second top group after it, to prove the walk pops back out.
    const QByteArray after = grup("CELL", 0, refr(0x4003, kFlagDeleted));
    const QByteArray p     = plugin(top + after);

    const plugin_deleted::Report r = plugin_deleted::scanBytes(p.constData(), p.size());
    check("the nested deleted REFR is found", r.deletedRefs == 2,
          QString::number(r.deletedRefs));
    check("the one after the worldspace is found too", r.deletedRefs == 2,
          QString::number(r.deletedRefs), "2");
    check("the CELL and WRLD records are not references", r.deletedOther == 0);
}

void testFormIdsAndSample()
{
    std::cout << "\n[plugin_deleted: FormIDs kept whole, the sample capped]\n";

    const QByteArray       esl = plugin(exterior(refr(0x00000801, kFlagDeleted)), "TES4",
                                        {QStringLiteral("Skyrim.esm")});
    plugin_deleted::Report r   = plugin_deleted::scanBytes(esl.constData(), esl.size());
    check("a FormID is kept whole", r.sample == QList<quint32>{0x00000801}, hex(r.sample),
          "801");

    QByteArray many;
    for (quint32 i = 0; i < 20; ++i) many += refr(0x5000 + i, kFlagDeleted);
    const QByteArray p = plugin(exterior(many), "TES4", {QStringLiteral("Skyrim.esm")});
    r                  = plugin_deleted::scanBytes(p.constData(), p.size());
    check("twenty deleted REFRs are all counted", r.deletedRefs == 20,
          QString::number(r.deletedRefs), "20");
    check("the sample holds the first eight",
          r.sample.size() == plugin_deleted::kSampleMax && r.sample.first() == 0x5000 &&
              r.sample.last() == 0x5007);
}

void testWhatIsNotAPlugin()
{
    std::cout << "\n[plugin_deleted: what is refused and what is tolerated]\n";

    const QByteArray tes3 = plugin(grup("CELL", 0, refr(0x1001, kFlagDeleted)), "TES3");
    plugin_deleted::Report r = plugin_deleted::scanBytes(tes3.constData(), tes3.size());
    check("a Morrowind plugin is invalid", !r.valid);
    check("and reports nothing", r.deletedRefs == 0);

    r = plugin_deleted::scanBytes("TES4", 4);
    check("fewer bytes than a header is invalid", !r.valid);

    r = plugin_deleted::scanBytes(nullptr, 100);
    check("a null image is invalid", !r.valid);

    // Cut inside the last record's body: the header was read, the body is not
    // there, and the walk ends without running off the end.
    const QByteArray whole =
        plugin(grup("CELL", 0, refr(0x1001, kFlagDeleted) + refr(0x1002, kFlagDeleted)));
    const QByteArray cut = whole.left(whole.size() - 5);
    r                    = plugin_deleted::scanBytes(cut.constData(), cut.size());
    check("a truncated plugin still reads as a plugin", r.valid);
    check("and counts what it saw", r.deletedRefs == 2, QString::number(r.deletedRefs),
          "2");

    // A group claiming to be smaller than its own header is malformed: stop.
    QByteArray bad = plugin(grup("CELL", 0, refr(0x1001, kFlagDeleted)));
    bad[24 + 4]    = 10;
    bad[24 + 5]    = 0;
    bad[24 + 6]    = 0;
    bad[24 + 7]    = 0;
    r              = plugin_deleted::scanBytes(bad.constData(), bad.size());
    check("a malformed group ends the walk", r.valid && r.deletedRefs == 0);
}

void testScanFromDisk()
{
    std::cout << "\n[plugin_deleted: the file on disk reads as its bytes do]\n";

    QTemporaryDir    dir;
    const QByteArray bytes =
        plugin(grup("CELL", 0, refr(0x000C8701, kFlagDeleted) + refr(0x1002)));
    const QString path = dir.filePath(QStringLiteral("Update.esm"));
    {
        QFile f(path);
        if (f.open(QIODevice::WriteOnly)) f.write(bytes);
    }
    const plugin_deleted::Report fromDisk = plugin_deleted::scan(path);
    const plugin_deleted::Report fromMem =
        plugin_deleted::scanBytes(bytes.constData(), bytes.size());
    check("scan(path) agrees with scanBytes",
          fromDisk.valid && fromDisk.deletedRefs == fromMem.deletedRefs &&
              fromDisk.sample == fromMem.sample);
    check("a missing file is invalid",
          !plugin_deleted::scan(dir.filePath(QStringLiteral("none.esm"))).valid);

    // The real thing, when the machine has it: an uncleaned Update.esm.
    const QString sample = qEnvironmentVariable("NRV_DELETED_REFS_SAMPLE");
    if (sample.isEmpty()) {
        std::cout
            << "  - NRV_DELETED_REFS_SAMPLE unset: the real-master case is skipped\n";
    } else {
        const plugin_deleted::Report real = plugin_deleted::scan(sample);
        check("the real master is a plugin", real.valid);
        check("and carries deleted references", real.dirty(),
              QString::number(real.deletedRefs));
        std::cout << "  - " << sample.toStdString() << ": " << real.deletedRefs
                  << " deleted REFR, " << real.deletedOther << " other, first "
                  << hex(real.sample).toStdString() << "\n";
    }
}


// The worldspace nesting on disk: WRLD top group > world children (1) >
// exterior block (4) > sub-block (5) > CELL + cell children (6) > temporary (9).
QByteArray exterior(const QByteArray &records, quint32 cellGroupType)
{
    const QByteArray temp     = grup("\0\0\0\0", cellGroupType, records);
    const QByteArray children = grup("\0\0\0\0", 6, temp);
    const QByteArray cell     = rec("CELL", 0, 0x00008F29) + children;
    const QByteArray sub      = grup("\0\0\0\0", 5, cell);
    const QByteArray block    = grup("\0\0\0\0", 4, sub);
    const QByteArray world    = grup("\0\0\0\0", 1, block);
    return grup("WRLD", 0, rec("WRLD", 0, 0x0000003C) + world);
}

void testWhatDynDOLODStopsOn()
{
    std::cout << "\n[plugin_deleted: deleted, exterior, overriding a master]\n";
    const QStringList skyrim{QStringLiteral("Skyrim.esm")};

    // Update.esm's shape: master Skyrim.esm, a deleted override (index 00) of
    // one of its trees in an exterior cell.
    const QByteArray update =
        plugin(exterior(refr(0x000C8701, kFlagDeleted)), "TES4", skyrim);
    plugin_deleted::Report r =
        plugin_deleted::scanBytes(update.constData(), update.size());
    check("the masters are read", r.masters == skyrim);
    check("a deleted exterior override is what stops DynDOLOD",
          r.halting == 1 && r.dirty() && r.sample == QList<quint32>{0x000C8701});
    check("and it is counted among the deletions too", r.deletedRefs == 1);

    // The same reference deleted in an interior cell: Dragonborn's eight.
    const QByteArray interior =
        plugin(grup("CELL", 0,
                    rec("CELL", 0, 0x1234) +
                        grup("\0\0\0\0", 6,
                             grup("\0\0\0\0", 9, refr(0x000C8701, kFlagDeleted)))),
               "TES4", skyrim);
    r = plugin_deleted::scanBytes(interior.constData(), interior.size());
    check("an interior deletion is counted but does not stop DynDOLOD",
          r.deletedRefs == 1 && r.halting == 0 && !r.dirty());

    // A plugin deleting its OWN new exterior reference (index 01, past its
    // one master): the Creation Club shape DynDOLOD only notes.
    const QByteArray own =
        plugin(exterior(refr(0x01002000, kFlagDeleted)), "TES4", skyrim);
    r = plugin_deleted::scanBytes(own.constData(), own.size());
    check("a plugin's own deleted exterior record does not stop DynDOLOD",
          r.deletedRefs == 1 && r.halting == 0);

    // The worldspace's persistent cell (group 8) is exterior too: beafarmer's marker.
    const QByteArray persistent =
        plugin(exterior(refr(0x000FA38B, kFlagDeleted), 8), "TES4", skyrim);
    r = plugin_deleted::scanBytes(persistent.constData(), persistent.size());
    check("a deletion in the worldspace's persistent cell counts",
          r.halting == 1 && r.sample == QList<quint32>{0x000FA38B});

    // No masters at all: nothing can be an override.
    const QByteArray orphan = plugin(exterior(refr(0x00000001, kFlagDeleted)));
    r = plugin_deleted::scanBytes(orphan.constData(), orphan.size());
    check("without masters nothing is an override", r.deletedRefs == 1 && r.halting == 0);

    // Leaving the worldspace: a deletion in a flat group after it is interior again.
    const QByteArray after = plugin(exterior(refr(0x000C8701, kFlagDeleted)) +
                                        grup("CELL", 0, refr(0x000C8702, kFlagDeleted)),
                                    "TES4", skyrim);
    r                      = plugin_deleted::scanBytes(after.constData(), after.size());
    check("the exterior extent ends with the worldspace group",
          r.deletedRefs == 2 && r.halting == 1);

    // Mixed, with a compressed deleted override in the middle.
    const QByteArray mixed =
        plugin(exterior(refr(0x000A0001, kFlagDeleted | kFlagCompressed,
                             compressedBody(QByteArray(300, 'r'))) +
                        refr(0x000A0002, kFlagDeleted) + refr(0x01000003, kFlagDeleted) +
                        refr(0x000A0004)),
               "TES4", skyrim);
    r = plugin_deleted::scanBytes(mixed.constData(), mixed.size());
    check("compressed or not, overrides count and own records do not",
          r.deletedRefs == 3 && r.halting == 2 &&
              r.sample == (QList<quint32>{0x000A0001, 0x000A0002}));

    // Named a base master, only its records count: umbra deletes Update.esm's
    // exterior references and DynDOLOD let it through; HearthFires deletes
    // Skyrim.esm's and it stopped.
    const QStringList two{QStringLiteral("Skyrim.esm"), QStringLiteral("Update.esm")};
    const QByteArray  umbra =
        plugin(exterior(refr(0x0100304A, kFlagDeleted) + refr(0x0100304C, kFlagDeleted)),
               "TES4", two);
    r = plugin_deleted::scanBytes(umbra.constData(), umbra.size(),
                                  QStringLiteral("Skyrim.esm"));
    check("deleting Update.esm's exterior references does not stop DynDOLOD",
          r.deletedRefs == 2 && r.halting == 0);
    r = plugin_deleted::scanBytes(umbra.constData(), umbra.size());
    check("without a base master named, any master's count", r.halting == 2);
    const QByteArray hearth =
        plugin(exterior(refr(0x000E8D9D, kFlagDeleted) + refr(0x0100304A, kFlagDeleted)),
               "TES4", two);
    r = plugin_deleted::scanBytes(hearth.constData(), hearth.size(),
                                  QStringLiteral("skyrim.esm"));
    check("the base master's own exterior reference does, whatever the case of its name",
          r.halting == 1 && r.sample == QList<quint32>{0x000E8D9D});
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testFlatGroups();
    testBodiesAreSkippedNotRead();
    testNestedWorldspace();
    testFormIdsAndSample();
    testWhatIsNotAPlugin();
    testScanFromDisk();
    testWhatDynDOLODStopsOn();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
