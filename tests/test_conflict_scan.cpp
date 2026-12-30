// conflict_scan - which mods provide the same file, as the inspector and the
// mod list's arrows report it.
//
// Three things decide the answer and none of them is obvious from the call:
// which folders of a mod count as its data roots, that a file is keyed by
// where it will LAND rather than by where the mod keeps it, and that a .bsa
// is opened and its members counted as provided files. The last two are the
// ones that have been wrong before: keyed on the path inside the mod folder,
// a bare patch.fat and a data_win32/patch.fat look like two unrelated files
// while the deploy puts one on top of the other.

#include "conflict_scan.h"
#include "game_adapter.h"
#include "root_routes.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <cstring>
#include <iostream>
#include <memory>

#include "test_harness.h"

namespace {

std::shared_ptr<std::atomic<bool>> notCancelled()
{
    return std::make_shared<std::atomic<bool>>(false);
}

void writeFile(const QString &path, const QByteArray &bytes = "x")
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(bytes);
}

QByteArray u32le(quint32 v)
{
    QByteArray b(4, '\0');
    std::memcpy(b.data(), &v, 4);
    return b;
}

// A TES3 .bsa whose table of contents is `names`; no file data, which the
// reader never touches. Same shape as the fixture in test_plugins.
QByteArray tes3Bsa(const QStringList &names)
{
    const int      N = names.size();
    QByteArray     nameBlock;
    QList<quint32> nameOffsets;
    for (const QString &n : names) {
        nameOffsets << quint32(nameBlock.size());
        nameBlock += n.toLatin1();
        nameBlock += '\0';
    }
    QByteArray out;
    out += u32le(0x100);
    out += u32le(quint32(8 * N + 4 * N + nameBlock.size()));   // hashOffset
    out += u32le(quint32(N));
    for (int i = 0; i < N; ++i) { out += u32le(0); out += u32le(0); }
    for (int i = 0; i < N; ++i) out += u32le(nameOffsets[i]);
    out += nameBlock;
    out.append(8 * N, '\0');
    return out;
}

// The providers reported for `rel`, as mod labels, sorted.
QStringList providersOf(const ConflictMap &m, const QString &rel)
{
    QStringList out;
    for (const ConflictProvider &p : m.value(rel)) out << p.mod;
    out.sort();
    return out;
}

void testTwoModsSharingAFile()
{
    std::cout << "\n[two mods shipping the same file are a conflict; one is not]\n";
    QTemporaryDir tmp;
    const QString a = tmp.filePath("ModA");
    const QString b = tmp.filePath("ModB");
    writeFile(a + "/meshes/shared.nif");
    writeFile(a + "/meshes/onlyA.nif");
    writeFile(b + "/meshes/shared.nif");
    writeFile(b + "/textures/onlyB.dds");

    const ConflictMap m = scanConflicts({{QStringLiteral("ModA"), a},
                                         {QStringLiteral("ModB"), b}},
                                        notCancelled());
    check("the shared file is reported, with both mods",
          providersOf(m, QStringLiteral("meshes/shared.nif"))
              == QStringList({QStringLiteral("ModA"), QStringLiteral("ModB")}),
          providersOf(m, QStringLiteral("meshes/shared.nif")).join(QLatin1Char(',')));
    check("a file only one mod has is not in the map at all",
          !m.contains(QStringLiteral("meshes/onlya.nif"))
              && !m.contains(QStringLiteral("textures/onlyb.dds")),
          m.keys().join(QLatin1Char(',')));
    check("exactly one conflict", m.size() == 1, m.keys().join(QLatin1Char(',')));

    // The key is folded: the engine reads Meshes/ and meshes/ as one folder,
    // and two mods spelling it differently still collide.
    const QString c = tmp.filePath("ModC");
    writeFile(c + "/Meshes/SHARED.NIF");
    const ConflictMap folded = scanConflicts({{QStringLiteral("ModA"), a},
                                              {QStringLiteral("ModC"), c}},
                                             notCancelled());
    check("spelled in another case, it is still the same file",
          providersOf(folded, QStringLiteral("meshes/shared.nif"))
              == QStringList({QStringLiteral("ModA"), QStringLiteral("ModC")}),
          folded.keys().join(QLatin1Char(',')));
}

void testFilesAreKeyedByWhereTheyLand()
{
    std::cout << "\n[a routed file is keyed by its destination, not by its path in the mod]\n";
    QTemporaryDir tmp;
    // Cyberpunk's rule: a bare .archive belongs in archive/pc/mod, and a mod
    // that ships the full path already has it there. Deployed, one replaces
    // the other; keyed on their own paths they would look unrelated.
    const GameAdapter *cp = GameAdapterRegistry::find(QStringLiteral("cyberpunk2077"));
    check("the adapter is there to take routes from", cp != nullptr);
    if (!cp) return;
    const root_routes::Routes routes = root_routes::forAdapter(cp);

    const QString bare = tmp.filePath("BareMod");
    const QString full = tmp.filePath("FullPathMod");
    writeFile(bare + "/mymod.archive");
    writeFile(full + "/archive/pc/mod/mymod.archive");

    const ConflictMap m = scanConflicts({{QStringLiteral("BareMod"), bare},
                                         {QStringLiteral("FullPathMod"), full}},
                                        notCancelled(), routes);
    check("both are reported under the path the deploy will use",
          providersOf(m, QStringLiteral("archive/pc/mod/mymod.archive"))
              == QStringList({QStringLiteral("BareMod"), QStringLiteral("FullPathMod")}),
          m.keys().join(QLatin1Char(',')));
    check("and not under the bare name the one mod ships",
          !m.contains(QStringLiteral("mymod.archive")), m.keys().join(QLatin1Char(',')));

    // Without the routes the same two mods look like two unrelated files,
    // which is exactly the bug the `routes` argument was added for.
    const ConflictMap blind = scanConflicts({{QStringLiteral("BareMod"), bare},
                                             {QStringLiteral("FullPathMod"), full}},
                                            notCancelled());
    check("with no routes given, nothing collides - the old wrong answer",
          blind.isEmpty(), blind.keys().join(QLatin1Char(',')));
}

void testPackedFilesCount()
{
    std::cout << "\n[a file inside a .bsa is provided just as a loose one is]\n";
    QTemporaryDir tmp;
    const QString packed = tmp.filePath("PackedMod");
    const QString loose  = tmp.filePath("LooseMod");
    writeFile(packed + "/Packed.bsa",
              tes3Bsa({QStringLiteral("meshes\\x\\thing.nif"),
                       QStringLiteral("textures\\x\\thing.dds")}));
    writeFile(loose + "/meshes/x/thing.nif");

    const ConflictMap m = scanConflicts({{QStringLiteral("PackedMod"), packed},
                                         {QStringLiteral("LooseMod"), loose}},
                                        notCancelled());
    check("the packed member and the loose file are one conflict",
          providersOf(m, QStringLiteral("meshes/x/thing.nif"))
              == QStringList({QStringLiteral("LooseMod"), QStringLiteral("PackedMod")}),
          m.keys().join(QLatin1Char(',')));
    check("the member not matched by anything is not reported",
          !m.contains(QStringLiteral("textures/x/thing.dds")));

    bool named = false;
    for (const ConflictProvider &p : m.value(QStringLiteral("meshes/x/thing.nif")))
        if (p.mod == QLatin1String("PackedMod"))
            named = p.sourceBsa == QLatin1String("Packed.bsa");
    check("and the archive it came out of is named, so the row can say so", named);

    // A non-TES3 archive reads as no members rather than as garbage: the
    // reader refuses the version and the scan carries on.
    const QString skyrimish = tmp.filePath("SkyrimishMod");
    QByteArray    other     = tes3Bsa({QStringLiteral("meshes\\x\\thing.nif")});
    other.replace(0, 4, u32le(0x68));   // "BSA\0" era, not 0x100
    writeFile(skyrimish + "/Other.bsa", other);
    const ConflictMap m2 = scanConflicts({{QStringLiteral("SkyrimishMod"), skyrimish},
                                          {QStringLiteral("LooseMod"), loose}},
                                         notCancelled());
    check("an archive this reader cannot open contributes nothing, quietly",
          m2.isEmpty(), m2.keys().join(QLatin1Char(',')));
}

void testDataRootsAndCancel()
{
    std::cout << "\n[the data root is where the plugin is, and a cancel stops it]\n";
    QTemporaryDir tmp;
    // A mod packaged with its content a folder down, as a download usually
    // has it: the plugin's folder is the data root, so the file is reported
    // at its Data-relative path and not at "00 Core/meshes/...".
    const QString wrapped = tmp.filePath("Wrapped");
    writeFile(wrapped + "/00 Core/thing.esp");
    writeFile(wrapped + "/00 Core/meshes/thing.nif");
    const QString plain = tmp.filePath("Plain");
    writeFile(plain + "/meshes/thing.nif");

    const ConflictMap m = scanConflicts({{QStringLiteral("Wrapped"), wrapped},
                                         {QStringLiteral("Plain"), plain}},
                                        notCancelled());
    check("the wrapper folder is not part of the path",
          providersOf(m, QStringLiteral("meshes/thing.nif"))
              == QStringList({QStringLiteral("Plain"), QStringLiteral("Wrapped")}),
          m.keys().join(QLatin1Char(',')));

    auto cancelled = std::make_shared<std::atomic<bool>>(true);
    check("a scan asked to stop before it starts returns nothing",
          scanConflicts({{QStringLiteral("Wrapped"), wrapped},
                         {QStringLiteral("Plain"), plain}}, cancelled).isEmpty());
    check("and no mods at all is empty, not a crash",
          scanConflicts({}, notCancelled()).isEmpty());
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    std::cout << "=== conflict scan tests ===\n";
    testTwoModsSharingAFile();
    testFilesAreKeyedByWhereTheyLand();
    testPackedFilesCount();
    testDataRootsAndCancel();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
