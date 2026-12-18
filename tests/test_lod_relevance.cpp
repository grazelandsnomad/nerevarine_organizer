// Whether a change to the list could change the LODs, over folders shaped
// like the ones that raised the question on 2026-12-18: Archery Locational
// Damage (an esp of gameplay records, an SKSE dll and an ini) and Floating
// Damage Numbers NG (a dll and an Interface swf), both of which used to turn
// the LODs button red the moment they were installed.

#include "lod_relevance.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

using namespace lod_relevance;

void put32(QByteArray &b, quint32 v)
{
    b.append(char(v & 0xff));
    b.append(char((v >> 8) & 0xff));
    b.append(char((v >> 16) & 0xff));
    b.append(char((v >> 24) & 0xff));
}

// A TES4-family plugin with one top-level group per name given: the header
// record, then a GRUP per type with a byte of filler inside it.
QByteArray plugin(const QList<QByteArray> &groups)
{
    QByteArray out;
    out.append("TES4");
    put32(out, 4);  // data size
    put32(out, 0);  // flags
    put32(out, 0);  // form id
    put32(out, 0);  // vcs
    put32(out, 44); // version
    out.append("HEDR");
    for (const QByteArray &g : groups) {
        out.append("GRUP");
        put32(out, 24 + 4); // the header counts itself in
        out.append(g);
        put32(out, 0); // top-level group
        put32(out, 0);
        put32(out, 0);
        out.append("xxxx");
    }
    return out;
}

void write(const QString &path, const QByteArray &bytes = "x")
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(bytes);
}

void testPlugins()
{
    std::cout << "\n[lod_relevance: what a plugin's top-level groups say]\n";
    QTemporaryDir tmp;
    const QString dir = tmp.path();
    write(dir + QStringLiteral("/gameplay.esp"),
          plugin({QByteArrayLiteral("GMST"), QByteArrayLiteral("PERK"),
                  QByteArrayLiteral("SPEL"), QByteArrayLiteral("KYWD")}));
    write(dir + QStringLiteral("/world.esp"),
          plugin({QByteArrayLiteral("GMST"), QByteArrayLiteral("WRLD")}));
    write(dir + QStringLiteral("/statics.esp"), plugin({QByteArrayLiteral("STAT")}));
    write(dir + QStringLiteral("/dialogue.esp"),
          plugin({QByteArrayLiteral("DIAL"), QByteArrayLiteral("INFO"),
                  QByteArrayLiteral("QUST")}));
    write(dir + QStringLiteral("/truncated.esp"), QByteArrayLiteral("TES4\x04"));
    write(dir + QStringLiteral("/morrowind.esp"), QByteArrayLiteral("TES3 and then some"));

    check("perks and spells place nothing and re-model nothing",
          !pluginMayChangeLod(dir + QStringLiteral("/gameplay.esp")));
    check("quests and dialogue neither",
          !pluginMayChangeLod(dir + QStringLiteral("/dialogue.esp")));
    check("a worldspace does", pluginMayChangeLod(dir + QStringLiteral("/world.esp")));
    check("and so does a static, whose model the object LOD is built from",
          pluginMayChangeLod(dir + QStringLiteral("/statics.esp")));
    check("anything unreadable is assumed to matter",
          pluginMayChangeLod(dir + QStringLiteral("/truncated.esp")) &&
              pluginMayChangeLod(dir + QStringLiteral("/morrowind.esp")) &&
              pluginMayChangeLod(dir + QStringLiteral("/nothing-here.esp")));
}

void testMods()
{
    std::cout << "\n[lod_relevance: what a mod folder says]\n";
    QTemporaryDir tmp;
    const QString mods = tmp.path();

    const QString dll = mods + QStringLiteral("/Floating Damage Numbers NG");
    write(dll + QStringLiteral("/SKSE/Plugins/FloatingDamageNumbersNG.dll"));
    write(dll + QStringLiteral("/SKSE/Plugins/FloatingDamageNumbersNG.ini"));
    write(dll + QStringLiteral("/Interface/numbers.swf"));

    const QString gameplay = mods + QStringLiteral("/Archery Locational Damage");
    write(gameplay + QStringLiteral("/ArcheryLocationalDamage.esp"),
          plugin({QByteArrayLiteral("GMST"), QByteArrayLiteral("PERK")}));
    write(gameplay + QStringLiteral("/SKSE/Plugins/ArcheryLocationalDamage.dll"));

    const QString textures = mods + QStringLiteral("/A Texture Replacer");
    write(textures + QStringLiteral("/textures/landscape/rock01.dds"));

    const QString archived = mods + QStringLiteral("/Something With A BSA");
    write(archived + QStringLiteral("/Something.bsa"));
    write(archived + QStringLiteral("/Something.esp"),
          plugin({QByteArrayLiteral("GMST")}));

    const QString rules = mods + QStringLiteral("/A Mod With DynDOLOD Rules");
    write(rules + QStringLiteral("/DynDOLOD/whatever.patch"));

    const QString worldy = mods + QStringLiteral("/A Village");
    write(worldy + QStringLiteral("/Village.esp"), plugin({QByteArrayLiteral("CELL")}));

    check("a dll, an ini and a swf cannot change a LOD", !modMayChangeLod(dll));
    check("nor can an esp of perks beside a dll", !modMayChangeLod(gameplay));
    check("a texture folder can", modMayChangeLod(textures));
    check("an archive is never read, so it always could", modMayChangeLod(archived));
    check("a mod's own DynDOLOD rules change the generation by definition",
          modMayChangeLod(rules));
    check("and a plugin that edits cells places things", modMayChangeLod(worldy));
    check("a folder that is not there is nothing to generate from",
          !modMayChangeLod(mods + QStringLiteral("/gone")));
    check("the plugins of a folder are listed for the order comparison",
          pluginsIn(gameplay) ==
              QStringList{QStringLiteral("ArcheryLocationalDamage.esp")},
          pluginsIn(gameplay).join(','));
}

void testSnapshot()
{
    std::cout << "\n[lod_relevance: the record and what it is compared with]\n";
    QTemporaryDir tmp;
    const QString mods = tmp.path();

    const QString dll = mods + QStringLiteral("/Floating Damage Numbers NG");
    write(dll + QStringLiteral("/SKSE/Plugins/FloatingDamageNumbersNG.dll"));
    const QString ald = mods + QStringLiteral("/Archery Locational Damage");
    write(ald + QStringLiteral("/ArcheryLocationalDamage.esp"),
          plugin({QByteArrayLiteral("GMST"), QByteArrayLiteral("PERK")}));
    const QString village = mods + QStringLiteral("/A Village");
    write(village + QStringLiteral("/Village.esp"), plugin({QByteArrayLiteral("WRLD")}));
    const QString base = mods + QStringLiteral("/Some Terrain Mod");
    write(base + QStringLiteral("/textures/terrain/x.dds"));

    Snapshot was;
    was.mods  = {{base, QStringLiteral("2026-12-01T10:00:00")}};
    was.order = {QStringLiteral("Skyrim.esm"), QStringLiteral("Some.esp")};

    check("the record reads back as it was written",
          Snapshot::parse(was.serialize()).has_value() &&
              Snapshot::parse(was.serialize())->mods == was.mods &&
              Snapshot::parse(was.serialize())->order == was.order);
    check("an older record is a bare digest, not an empty list",
          !Snapshot::parse(QStringLiteral("8a1f3c...")).has_value());

    check("nothing changed: nothing to regenerate", !lodChanged(was, was, mods));

    // The 2026-12-18 case: two mods installed, one of them with a plugin, and
    // neither able to change a single LOD mesh or texture.
    Snapshot now = was;
    now.mods.append({dll, QStringLiteral("2026-12-18T11:00:00")});
    now.mods.append({ald, QStringLiteral("2026-12-18T11:05:00")});
    now.order = {QStringLiteral("Skyrim.esm"),
                 QStringLiteral("ArcheryLocationalDamage.esp"),
                 QStringLiteral("Some.esp")};
    check("a dll mod and a gameplay esp come and the LODs are still the list's",
          !lodChanged(was, now, mods));

    Snapshot withVillage = was;
    withVillage.mods.append({village, QStringLiteral("2026-12-18T11:00:00")});
    withVillage.order = {QStringLiteral("Skyrim.esm"), QStringLiteral("Village.esp"),
                         QStringLiteral("Some.esp")};
    check("a mod that places things does make them stale",
          lodChanged(was, withVillage, mods));

    Snapshot reinstalled = was;
    reinstalled.mods[0].second = QStringLiteral("2026-12-18T09:00:00");
    check("the same mod reinstalled: its folder holds something else now",
          lodChanged(was, reinstalled, mods));

    Snapshot removed;
    removed.order = was.order;
    check("and a LOD-bearing mod removed", lodChanged(was, removed, mods));

    Snapshot reordered = was;
    reordered.order = {QStringLiteral("Some.esp"), QStringLiteral("Skyrim.esm")};
    check("the order itself moving is a change", lodChanged(was, reordered, mods));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testPlugins();
    testMods();
    testSnapshot();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
