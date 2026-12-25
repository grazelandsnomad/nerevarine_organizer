// Four things a list has wrong that no file conflict shows, over folders
// shaped like the real ones of 2026-12-16: Community Shaders 2.x and its
// standalone features, a voices-only translation, SMIM's sibling variants,
// InventoryInjector configs without the DLL.

#include "modlist_doctor.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

using namespace modlist_doctor;

void writeFile(const QString &path, const QByteArray &bytes = "x")
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(bytes);
}

void put32(QByteArray &b, quint32 v)
{
    b.append(char(v & 0xff));
    b.append(char((v >> 8) & 0xff));
    b.append(char((v >> 16) & 0xff));
    b.append(char((v >> 24) & 0xff));
}

// A plugin with master Skyrim.esm overriding the given Skyrim records.
QByteArray plugin(const QList<quint32> &overrides,
                  const QStringList &masters = {QStringLiteral("Skyrim.esm")})
{
    QByteArray body;
    for (quint32 id : overrides) {
        body.append("STAT", 4);
        put32(body, 0);
        put32(body, 0);
        put32(body, id & 0x00ffffffu);
        body.append(QByteArray(8, '\0'));
    }
    QByteArray grup;
    grup.append("GRUP", 4);
    put32(grup, quint32(24 + body.size()));
    grup.append("STAT", 4);
    put32(grup, 0);
    grup.append(QByteArray(8, '\0'));
    grup.append(body);
    QByteArray fields;
    for (const QString &m : masters) {
        const QByteArray name = m.toUtf8() + '\0';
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
    out.append("TES4", 4);
    put32(out, quint32(fields.size()));
    put32(out, 0);
    put32(out, 0);
    out.append(QByteArray(8, '\0'));
    out.append(fields);
    out.append(grup);
    return out;
}

QList<quint32> range(quint32 from, int n)
{
    QList<quint32> out;
    for (int i = 0; i < n; ++i) out << from + quint32(i);
    return out;
}

ModInput mod(const QString &path, bool enabled = true)
{
    ModInput m;
    m.label      = QFileInfo(path).fileName();
    m.modPath    = path;
    m.deployRoot = path;
    m.enabled    = enabled;
    return m;
}

const Finding *find(const Findings &f, Kind k, const QString &mod = {})
{
    for (const Finding &fi : f.items)
        if (fi.kind == k && (mod.isEmpty() || fi.mod == mod)) return &fi;
    return nullptr;
}

int count(const Findings &f, Kind k)
{
    int n = 0;
    for (const Finding &fi : f.items)
        if (fi.kind == k) ++n;
    return n;
}

void testObsoleteShaderAddons()
{
    std::cout << "\n[modlist_doctor: a feature INI the framework already bundles]\n";
    QTemporaryDir tmp;
    const QString cs = tmp.filePath(QStringLiteral("Community Shaders"));
    writeFile(cs + QStringLiteral("/SKSE/Plugins/CommunityShaders.dll"));
    for (const char *ini : {"CloudShadows.ini", "GrassLighting.ini", "LightLimitFix.ini",
                            "WaterEffects.ini"})
        writeFile(cs + QStringLiteral("/Shaders/Features/") + QLatin1String(ini));
    const QString old =
        tmp.filePath(QStringLiteral("Grass Lighting - Community Shaders"));
    writeFile(
        old +
        QStringLiteral(
            "/shaders/features/grasslighting.ini")); // the old standalone, lower-case
    const QString ssgi = tmp.filePath(QStringLiteral("SSGI - Community Shaders"));
    writeFile(
        ssgi +
        QStringLiteral("/Shaders/Features/ScreenSpaceGI.ini")); // one the framework lacks
    const QString off = tmp.filePath(QStringLiteral("Light Limit Fix"));
    writeFile(off + QStringLiteral("/Shaders/Features/LightLimitFix.ini"));

    Facts f =
        gather({mod(cs), mod(old), mod(ssgi), mod(off, /*enabled=*/false)}, {}, {}, {});
    check("the framework is known by its DLL", f.communityShaders == 0);
    Findings       r = evaluate(f);
    const Finding *d = find(r, Kind::ObsoleteShaderAddon);
    check("the standalone shipping a bundled INI is named, with the INI",
          d && d->mod == QStringLiteral("Grass Lighting - Community Shaders") &&
              d->other == QStringLiteral("Community Shaders") &&
              d->detail == QStringList{QStringLiteral("grasslighting.ini")},
          d ? d->detail.join(',') : QString());
    check("one finding: the one the framework lacks and the disabled one are not",
          count(r, Kind::ObsoleteShaderAddon) == 1);

    Facts g = gather({mod(old), mod(ssgi)}, {}, {}, {});
    check("without the framework nothing is obsolete", evaluate(g).empty());
}

void testIncompleteTranslations()
{
    std::cout << "\n[modlist_doctor: a translation that is voices only]\n";
    QTemporaryDir tmp;
    const QString base =
        tmp.filePath(QStringLiteral("Alternate Start - Live Another Life"));
    const QString voices =
        tmp.filePath(QStringLiteral("Alternate Start - Castellano con voces - Spanish"));
    const QString full = tmp.filePath(QStringLiteral("Alternate Start - Spanish"));
    const QString strings =
        tmp.filePath(QStringLiteral("Alternate Start - Strings Spanish"));
    const QString wrapped =
        tmp.filePath(QStringLiteral("Alternate Start - Wrapped Spanish"));
    const QString mcm = tmp.filePath(QStringLiteral("Alternate Start - MCM Spanish"));
    const QString textures =
        tmp.filePath(QStringLiteral("Alternate Start - Textures Spanish"));
    writeFile(base + QStringLiteral("/Alternate Start - Live Another Life.esp"),
              plugin({}));
    writeFile(voices + QStringLiteral(
                           "/sound/voice/alternate start - live another life.esp/a.fuz"));
    writeFile(full + QStringLiteral("/Alternate Start - Live Another Life.esp"),
              plugin({}));
    writeFile(
        strings +
        QStringLiteral("/Strings/alternate start - live another life_spanish.strings"));
    writeFile(wrapped + QStringLiteral("/Data/Alternate Start - Live Another Life.esp"),
              plugin({}));
    writeFile(mcm +
              QStringLiteral("/Interface/Translations/alternate start_spanish.txt"));
    writeFile(textures + QStringLiteral("/textures/signs/a.dds"));

    const QList<ModInput> mods = {mod(base),    mod(voices), mod(full),    mod(strings),
                                  mod(wrapped), mod(mcm),    mod(textures)};
    const QList<TranslationPair> pairs = {{1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0}, {6, 0}};
    const Findings               r     = evaluate(gather(mods, pairs, {}, {}));
    check("the voices-only translation is named with its source",
          find(r, Kind::IncompleteTranslation) &&
              find(r, Kind::IncompleteTranslation)->mod == mods.at(1).label &&
              find(r, Kind::IncompleteTranslation)->other == mods.at(0).label);
    check("a plugin, strings, a Data/ wrapper, an Interface/Translations text, textures "
          "alone: not named",
          count(r, Kind::IncompleteTranslation) == 1);

    QList<ModInput> off = mods;
    off[1].enabled      = false;
    check("a disabled translation is nobody's concern",
          evaluate(gather(off, pairs, {}, {})).empty());
    QFile::remove(base + QStringLiteral("/Alternate Start - Live Another Life.esp"));
    check("a source without a plugin makes no demand",
          evaluate(gather(mods, pairs, {}, {})).empty());
}

void testSiblingVariants()
{
    std::cout << "\n[modlist_doctor: two variants of one mod both active]\n";
    QTemporaryDir tmp;
    const QString smim =
        tmp.filePath(QStringLiteral("Static Mesh Improvement Mod - SMIM"));
    writeFile(smim + QStringLiteral("/SMIM-SE-Merged-All.esp"),
              plugin(range(0x1000, 40)));
    writeFile(smim + QStringLiteral("/SMIM-SE-NoRiftenRopes.esp"),
              plugin(range(0x1000, 38))); // 38 of 38 shared
    writeFile(smim + QStringLiteral("/SMIM-SE-Patch.esp"),
              plugin(range(0x1000, 4) + range(0x9000, 20))); // 4 of 24 shared
    const QString single = tmp.filePath(QStringLiteral("Single"));
    writeFile(single + QStringLiteral("/Single.esp"), plugin(range(0x1000, 40)));

    const Findings r = evaluate(gather({mod(smim), mod(single)}, {}, {}, {}));
    const Finding *v = find(r, Kind::SiblingVariants);
    check("the two variants are named with their shared count",
          v && v->mod == QStringLiteral("Static Mesh Improvement Mod - SMIM") &&
              v->detail == QStringList{QStringLiteral("SMIM-SE-Merged-All.esp"),
                                       QStringLiteral("SMIM-SE-NoRiftenRopes.esp"),
                                       QStringLiteral("38")},
          v ? v->detail.join('|') : QString());
    check("the small patch and the single-plugin mod are not",
          count(r, Kind::SiblingVariants) == 1);

    const QList<PluginFacts> few = {
        {QStringLiteral("a.esp"), {QStringLiteral("s:1"), QStringLiteral("s:2")}, {}},
        {QStringLiteral("b.esp"), {QStringLiteral("s:1"), QStringLiteral("s:2")}, {}}};
    check("a couple of shared records is normal, not a variant",
          siblingVariants(0, few).isEmpty());

    // A plugin that declares the other as a MASTER builds on it and cannot be
    // an alternative to it: dropping either stops the other loading. Fallout 4
    // previs patches are the shape - a small plugin that masters a big one and
    // rewrites its cell records to restore the precombines - and none of them
    // has the word "patch" in the name, so the name test never saw them.
    QSet<QString> many;
    for (int i = 0; i < 40; ++i)
        many << QStringLiteral("fallout4.esm:%1").arg(i, 0, 16);
    const QList<PluginFacts> previs = {
        {QStringLiteral("VehicleOverhaulContinued.esp"), many,
         {QStringLiteral("Fallout4.esm")}},
        {QStringLiteral("VehicleOverhaulContinued_Previs.esp"), many,
         {QStringLiteral("Fallout4.esm"),
          QStringLiteral("VehicleOverhaulContinued.esp")}}};
    check("a previs patch that masters its base plugin is not a variant",
          siblingVariants(0, previs).isEmpty());

    // The master test is one-directional in the data and must be symmetric
    // here: order of discovery is alphabetical, so the patch can come first.
    const QList<PluginFacts> swapped = {previs[1], previs[0]};
    check("and the same pair found the other way round is still not",
          siblingVariants(0, swapped).isEmpty());

    // Two real alternatives cannot master each other, so they still pair.
    const QList<PluginFacts> rivals = {
        {QStringLiteral("Big - Full.esp"), many, {QStringLiteral("Fallout4.esm")}},
        {QStringLiteral("Big - Lite.esp"), many, {QStringLiteral("Fallout4.esm")}}};
    check("two plugins that do NOT master each other still pair as variants",
          siblingVariants(0, rivals).size() == 1);

    // A compatibility patch shipped alongside its base plugin rewrites a subset
    // of the same records by design (e.g. True Light - USSEP Patch.esp vs True
    // Light.esp) and must not be flagged as a competing variant; two competing
    // variants of a patch still are.
    const QString tl = tmp.filePath(QStringLiteral("True Light"));
    writeFile(tl + QStringLiteral("/True Light.esp"), plugin(range(0x2000, 120)));
    writeFile(tl + QStringLiteral("/True Light - USSEP Patch.esp"),
              plugin(range(0x2000, 40)));
    // End to end, with the masters read off real files: the Fallout 4 mod
    // whose previs patch was reported as a rival. Five plugins, four of them
    // mastering another, and the right answer is silence.
    const QString voc = tmp.filePath(QStringLiteral("Vehicle Overhaul Continued"));
    writeFile(voc + QStringLiteral("/VehicleOverhaulContinued.esp"),
              plugin(range(0x3000, 60), {QStringLiteral("Fallout4.esm")}));
    writeFile(voc + QStringLiteral("/VehicleOverhaulContinued_Previs.esp"),
              plugin(range(0x3000, 37), {QStringLiteral("Fallout4.esm"),
                                         QStringLiteral("VehicleOverhaulContinued.esp")}));
    const Findings vocRes = evaluate(gather({mod(voc)}, {}, {}, {}));
    check("a Fallout 4 previs patch is not reported against its own base",
          count(vocRes, Kind::SiblingVariants) == 0);

    const Findings tlRes = evaluate(gather({mod(tl)}, {}, {}, {}));
    check("a USSEP patch beside its base plugin is not a competing variant",
          count(tlRes, Kind::SiblingVariants) == 0);

    const QString twoPatches = tmp.filePath(QStringLiteral("PatchVariants"));
    writeFile(twoPatches + QStringLiteral("/Mod - USSEP Patch - Bright.esp"),
              plugin(range(0x2000, 40)));
    writeFile(twoPatches + QStringLiteral("/Mod - USSEP Patch - Dark.esp"),
              plugin(range(0x2000, 40)));
    const Findings tpRes = evaluate(gather({mod(twoPatches)}, {}, {}, {}));
    check("two competing patch variants are still flagged",
          count(tpRes, Kind::SiblingVariants) == 1);

    // Neither of two variants is in the game when the mod they patch is not
    // installed: the deploy holds back a plugin whose master is in no file in
    // Data/, so there is no pair and nothing to keep one of. The Spanish
    // translation of JK's Interiors Patch Collection ships all 556 patches of
    // the collection where its installer had chosen 51, and 62 of the 67 pairs
    // reported were two plugins the game never opens.
    const QString collection = tmp.filePath(QStringLiteral("Patch Collection"));
    writeFile(collection + QStringLiteral("/JKs Inn - ELFX Enhancer patch.esp"),
              plugin(range(0x4000, 40), {QStringLiteral("Skyrim.esm"),
                                         QStringLiteral("ELFX Enhancer.esp")}));
    writeFile(collection + QStringLiteral("/JKs Inn - ELFX Hardcore patch.esp"),
              plugin(range(0x4000, 40), {QStringLiteral("Skyrim.esm"),
                                         QStringLiteral("ELFX Hardcore.esp")}));
    // A third plugin that loads whatever happens, so the mod is never judged
    // only on the pair under test.
    writeFile(collection + QStringLiteral("/JKs Inn.esp"),
              plugin(range(0x8000, 40), {QStringLiteral("Skyrim.esm")}));
    const QString data = tmp.filePath(QStringLiteral("Data"));
    writeFile(data + QStringLiteral("/Skyrim.esm"));
    const Findings heldRes = evaluate(gather({mod(collection)}, {}, {}, data));
    check("two patches for mods that are not installed are not a pair",
          count(heldRes, Kind::SiblingVariants) == 0);

    writeFile(data + QStringLiteral("/ELFX Hardcore.esp"));
    const Findings oneRes = evaluate(gather({mod(collection)}, {}, {}, data));
    check("nor is one that loads against one that cannot",
          count(oneRes, Kind::SiblingVariants) == 0);

    writeFile(data + QStringLiteral("/ELFX Enhancer.esp"));
    const Findings bothRes = evaluate(gather({mod(collection)}, {}, {}, data));
    check("the two the game does load are reported",
          count(bothRes, Kind::SiblingVariants) == 1,
          QString::number(count(bothRes, Kind::SiblingVariants)));
}

void testIdleConfigs()
{
    std::cout << "\n[modlist_doctor: configs for a framework that is not there]\n";
    QTemporaryDir tmp;
    const QString data = tmp.filePath(QStringLiteral("Data"));
    QDir().mkpath(data);
    QHash<QString, QString> owners;
    owners.insert(QStringLiteral("skse/plugins/inventoryinjector/legionary.json"),
                  QStringLiteral("Legionary"));
    owners.insert(QStringLiteral("skse/plugins/inventoryinjector/ascend.json"),
                  QStringLiteral("Ascend"));
    owners.insert(QStringLiteral("skse/plugins/inventoryinjector/ascend2.json"),
                  QStringLiteral("Ascend"));
    owners.insert(QStringLiteral("skse/plugins/truehud/huds/default.json"),
                  QStringLiteral("TrueHUD"));
    owners.insert(QStringLiteral("skse/plugins/truehud.dll"), QStringLiteral("TrueHUD"));
    owners.insert(QStringLiteral("skse/plugins/dyndolod_data/dyndolod_ng_worlds.txt"),
                  QStringLiteral("DynDOLOD Output"));
    owners.insert(QStringLiteral("skse/plugins/fonts/x.swf"),
                  QStringLiteral("Fonts")); // not a framework folder
    owners.insert(QStringLiteral("skse/plugins/openanimationreplacer/a/config.json"),
                  QStringLiteral("OAR mod"));
    writeFile(data +
              QStringLiteral(
                  "/SKSE/Plugins/DynDOLOD.DLL")); // in the game folder, not the manifest

    const Findings r  = evaluate(gather({}, {}, owners, data));
    const Finding *ii = find(r, Kind::IdleConfigs, QStringLiteral("Ascend, Legionary"));
    if (!ii) ii = find(r, Kind::IdleConfigs, QStringLiteral("Legionary, Ascend"));
    check("InventoryInjector configs without the DLL are named with their owners",
          ii && ii->other == QStringLiteral("inventoryinjector.dll") &&
              ii->detail.at(0) == QStringLiteral("inventoryinjector") &&
              ii->detail.at(1) == QStringLiteral("3"),
          ii ? ii->mod : QString());
    check("OpenAnimationReplacer configs without the DLL too",
          find(r, Kind::IdleConfigs, QStringLiteral("OAR mod")) != nullptr);
    check("TrueHUD (DLL deployed), DynDOLOD (DLL in the game folder) and Fonts (no "
          "framework) are not",
          count(r, Kind::IdleConfigs) == 2);
    check("the table maps folders to differently named DLLs",
          frameworkDlls().value(QStringLiteral("ied")) ==
                  QStringLiteral("immersiveequipmentdisplays.dll") &&
              frameworkDlls().value(QStringLiteral("hdtskinnedmeshconfigs")) ==
                  QStringLiteral("hdtsmp64.dll") &&
              !frameworkDlls().contains(QStringLiteral("fonts")));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testObsoleteShaderAddons();
    testIncompleteTranslations();
    testSiblingVariants();
    testIdleConfigs();
    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
