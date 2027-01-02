#include "modlist_doctor.h"

#include "bethesda_loadorder.h"
#include "caseless_fs.h"
#include "plugin_records.h"

#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <algorithm>
#include <utility>

namespace modlist_doctor {

namespace {

// A plugin whose filename announces itself as a compatibility patch (e.g.
// "True Light - USSEP Patch.esp"). A patch shipped beside its base plugin is
// expected to rewrite a subset of the base plugin's records and is not a
// mutually-exclusive variant; two sibling patches still pair with each other.
bool isPatchPlugin(const QString &fileName)
{
    static const QRegularExpression kPatchWord(
        QStringLiteral("(^|[^a-z0-9])patch(es)?([^a-z0-9]|$)"),
        QRegularExpression::CaseInsensitiveOption);
    return kPatchWord.match(QFileInfo(fileName).completeBaseName()).hasMatch();
}

} // namespace

const QHash<QString, QString> &frameworkDlls()
{
    static const QHash<QString, QString> table = {
        {QStringLiteral("inventoryinjector"), QStringLiteral("inventoryinjector.dll")},
        {QStringLiteral("openanimationreplacer"),
         QStringLiteral("openanimationreplacer.dll")},
        {QStringLiteral("dynamicarmorvariants"),
         QStringLiteral("dynamicarmorvariants.dll")},
        {QStringLiteral("dynamicstringdistributor"),
         QStringLiteral("dynamicstringdistributor.dll")},
        {QStringLiteral("soundrecorddistributor"),
         QStringLiteral("soundrecorddistributor.dll")},
        {QStringLiteral("communityshaders"), QStringLiteral("communityshaders.dll")},
        {QStringLiteral("precision"), QStringLiteral("precision.dll")},
        {QStringLiteral("truehud"), QStringLiteral("truehud.dll")},
        {QStringLiteral("truedirectionalmovement"),
         QStringLiteral("truedirectionalmovement.dll")},
        {QStringLiteral("valhallacombat"), QStringLiteral("valhallacombat.dll")},
        {QStringLiteral("scrambledupdates"), QStringLiteral("scrambledupdates.dll")},
        {QStringLiteral("dyndolod_data"), QStringLiteral("dyndolod.dll")},
        {QStringLiteral("ied"), QStringLiteral("immersiveequipmentdisplays.dll")},
        {QStringLiteral("hdtskinnedmeshconfigs"), QStringLiteral("hdtsmp64.dll")},
        {QStringLiteral("ahzmorehudinventory"),
         QStringLiteral("ahzmorehudinventory.dll")},
        {QStringLiteral("maxsuaiprocessfix"), QStringLiteral("maxsuaiprocessfix.dll")},
        {QStringLiteral("maxsuaiprocessfixfiles"),
         QStringLiteral("maxsuaiprocessfix.dll")},
        {QStringLiteral("responsivefoliage"), QStringLiteral("responsivefoliage.dll")},
        {QStringLiteral("aurorafix"), QStringLiteral("aurorafix.dll")},
    };
    return table;
}

// Does either plugin declare the other as a master? Then one builds on the
// other and they cannot be alternatives - see the header.
static bool mastersEachOther(const PluginFacts &a, const PluginFacts &b)
{
    const auto names = [](const QStringList &masters, const QString &file) {
        for (const QString &m : masters)
            if (m.compare(file, Qt::CaseInsensitive) == 0) return true;
        return false;
    };
    return names(a.masters, b.file) || names(b.masters, a.file);
}

QList<SiblingVariants>
siblingVariants(int mod, const QList<PluginFacts> &plugins,
                int minShared, double minRatio)
{
    QList<SiblingVariants> out;
    for (int i = 0; i < plugins.size(); ++i) {
        if (plugins[i].overrides.isEmpty() || !plugins[i].inGame) continue;
        for (int j = i + 1; j < plugins.size(); ++j) {
            if (plugins[j].overrides.isEmpty() || !plugins[j].inGame) continue;
            if (mastersEachOther(plugins[i], plugins[j])) continue;
            if (isPatchPlugin(plugins[i].file) != isPatchPlugin(plugins[j].file))
                continue;
            const QSet<QString> &a      = plugins[i].overrides;
            const QSet<QString> &b      = plugins[j].overrides;
            const QSet<QString> &small  = a.size() <= b.size() ? a : b;
            const QSet<QString> &large  = a.size() <= b.size() ? b : a;
            int                  shared = 0;
            for (const QString &k : small)
                if (large.contains(k)) ++shared;
            if (shared < minShared) continue;
            if (double(shared) / double(small.size()) < minRatio) continue;
            out << SiblingVariants{mod, plugins[i].file, plugins[j].file, shared};
        }
    }
    return out;
}

namespace {

// The folder deployed and, when it keeps its files under a Data/ wrapper,
// that wrapper too.
QStringList rootsOf(const ModInput &m)
{
    QStringList   roots;
    const QString root = m.deployRoot.isEmpty() ? m.modPath : m.deployRoot;
    if (root.isEmpty() || !QFileInfo(root).isDir()) return roots;
    roots << root;
    for (const char *wrapper : {"Data", "Data Files"}) {
        const QString inner = caseless::resolve(root, QLatin1String(wrapper));
        if (!inner.isEmpty() && QFileInfo(inner).isDir()) roots << inner;
    }
    return roots;
}

} // namespace

Facts gather(const QList<ModInput> &mods, const QList<TranslationPair> &pairs,
             const QHash<QString, QString> &owners, const QString &dataDir)
{
    Facts f;
    f.mods  = mods;
    f.pairs = pairs;
    // The plugins read, per mod, and every plugin file name the next deploy
    // will have in Data/ - the mods' own and whatever is there already. Both
    // are wanted whole before any pair is judged, because whether the game
    // loads a plugin is a question about the list, not about its mod.
    QMap<int, QList<PluginFacts>> perMod; // by row, so the findings keep list order
    QSet<QString>                 presentLower;
    for (int i = 0; i < mods.size(); ++i) {
        const ModInput &m = mods.at(i);
        if (!m.isMod || !m.enabled) continue;
        QStringList inis, plugins;
        for (const QString &r : rootsOf(m)) {
            if (caseless::exists(r, QStringLiteral("SKSE/Plugins/CommunityShaders.dll")))
                f.communityShaders = i;
            for (const QString &ini : caseless::files(
                     r, QStringLiteral("Shaders/Features"), QStringLiteral("*.ini")))
                inis << ini.toLower();
            plugins << QDir(r).entryList({QStringLiteral("*.esp"),
                                          QStringLiteral("*.esm"),
                                          QStringLiteral("*.esl")},
                                         QDir::Files, QDir::Name);
            const QString strings = caseless::resolve(r, QStringLiteral("strings"));
            if (!strings.isEmpty() && QFileInfo(strings).isDir()) f.hasStrings.insert(i);
            const QString sound = caseless::resolve(r, QStringLiteral("sound"));
            if (!sound.isEmpty() && QFileInfo(sound).isDir()) f.hasSound.insert(i);
            const QString texts =
                caseless::resolve(r, QStringLiteral("Interface/Translations"));
            if (!texts.isEmpty() && QFileInfo(texts).isDir())
                f.hasInterfaceTexts.insert(i);
        }
        inis.removeDuplicates();
        inis.sort();
        if (!inis.isEmpty()) f.featureInis.insert(i, inis);
        if (!plugins.isEmpty()) f.rootPlugins.insert(i, plugins);
        for (const QString &p : std::as_const(plugins)) presentLower.insert(p.toLower());
        if (plugins.size() >= 2) {
            QList<PluginFacts> sets;
            for (const QString &r : rootsOf(m))
                for (const QString &p :
                     QDir(r).entryList({QStringLiteral("*.esp"), QStringLiteral("*.esm"),
                                        QStringLiteral("*.esl")},
                                       QDir::Files, QDir::Name)) {
                    const plugin_records::Plugin pl =
                        plugin_records::scan(r + QLatin1Char('/') + p);
                    // The masters come along: they are what says a plugin is
                    // a patch of its neighbour rather than a rival to it, and
                    // what says whether the game loads it at all.
                    if (pl.valid) sets << PluginFacts{p, pl.overrides, pl.masters, true};
                }
            perMod.insert(i, sets);
        }
    }

    // Which of those the deploy would hold back, by its own rule
    // (bethesda_loadorder::settle) and with the masters just read: a plugin
    // whose master is in no file in Data/, and anything needing one of those.
    // Only when Data/ is known - with nothing to compare against, every patch
    // in the list would look unloadable and the check would go quiet.
    QSet<QString> held;
    if (!dataDir.isEmpty()) {
        for (const QString &p :
             QDir(dataDir).entryList({QStringLiteral("*.esp"), QStringLiteral("*.esm"),
                                      QStringLiteral("*.esl")},
                                     QDir::Files))
            presentLower.insert(p.toLower());
        QStringList                 candidates;
        QHash<QString, QStringList> mastersOf;
        for (auto it = perMod.constBegin(); it != perMod.constEnd(); ++it)
            for (const PluginFacts &pf : it.value()) {
                const QString low = pf.file.toLower();
                if (mastersOf.contains(low)) continue;
                mastersOf.insert(low, pf.masters);
                candidates << pf.file;
            }
        for (const auto &h :
             bethesda_loadorder::settle(candidates, mastersOf, presentLower).held)
            held.insert(h.plugin.toLower());
    }

    for (auto it = perMod.begin(); it != perMod.end(); ++it) {
        for (PluginFacts &pf : it.value())
            pf.inGame = !held.contains(pf.file.toLower());
        f.variants += siblingVariants(it.key(), it.value());
    }

    // Configs under SKSE/Plugins/<folder>/ whose framework DLL is nowhere.
    QHash<QString, IdleConfigs> buckets;
    for (auto it = owners.constBegin(); it != owners.constEnd(); ++it) {
        const QString &rel = it.key();
        if (!rel.startsWith(QLatin1String("skse/plugins/"))) continue;
        const QStringList parts = rel.split(QLatin1Char('/'));
        if (parts.size() < 4) continue; // skse / plugins / <folder> / <file>
        const QString folder = parts.at(2);
        const auto    dll    = frameworkDlls().constFind(folder);
        if (dll == frameworkDlls().constEnd()) continue;
        IdleConfigs &b = buckets[folder];
        b.folder       = folder;
        b.dll          = dll.value();
        ++b.files;
        if (!b.mods.contains(it.value())) b.mods << it.value();
    }
    for (const IdleConfigs &b : std::as_const(buckets)) {
        const QString dllRel = QStringLiteral("skse/plugins/") + b.dll;
        if (owners.contains(dllRel)) continue;
        if (!dataDir.isEmpty() && caseless::exists(dataDir, dllRel)) continue;
        f.idle << b;
    }
    std::sort(
        f.idle.begin(), f.idle.end(),
        [](const IdleConfigs &a, const IdleConfigs &b) { return a.folder < b.folder; });
    return f;
}

Findings evaluate(const Facts &f)
{
    Findings   out;
    const auto label = [&f](int i) {
        return i >= 0 && i < f.mods.size() ? f.mods.at(i).label : QString();
    };

    if (f.communityShaders >= 0) {
        const QStringList cs = f.featureInis.value(f.communityShaders);
        for (auto it = f.featureInis.constBegin(); it != f.featureInis.constEnd(); ++it) {
            if (it.key() == f.communityShaders) continue;
            QStringList common;
            for (const QString &ini : it.value())
                if (cs.contains(ini)) common << ini;
            if (common.isEmpty()) continue;
            common.sort();
            out.items << Finding{Kind::ObsoleteShaderAddon, label(it.key()),
                                 label(f.communityShaders), common};
        }
        std::sort(out.items.begin(), out.items.end(),
                  [](const Finding &a, const Finding &b) { return a.mod < b.mod; });
    }

    for (const TranslationPair &p : f.pairs) {
        if (p.translation < 0 || p.source < 0 || p.translation >= f.mods.size() ||
            p.source >= f.mods.size())
            continue;
        const ModInput &t = f.mods.at(p.translation);
        const ModInput &s = f.mods.at(p.source);
        if (!t.enabled || !s.enabled) continue;
        if (f.rootPlugins.value(p.source).isEmpty()) continue;
        if (!f.rootPlugins.value(p.translation).isEmpty()) continue;
        if (f.hasStrings.contains(p.translation)) continue;
        if (f.hasInterfaceTexts.contains(p.translation)) continue;
        if (!f.hasSound.contains(p.translation))
            continue; // not voices at all: nothing to say
        out.items << Finding{Kind::IncompleteTranslation, t.label, s.label, {}};
    }

    for (const SiblingVariants &v : f.variants)
        out.items << Finding{Kind::SiblingVariants,
                             label(v.mod),
                             {},
                             {v.pluginA, v.pluginB, QString::number(v.shared)}};

    for (const IdleConfigs &b : f.idle)
        out.items << Finding{Kind::IdleConfigs,
                             b.mods.join(QStringLiteral(", ")),
                             b.dll,
                             {b.folder, QString::number(b.files)}};

    return out;
}

} // namespace modlist_doctor
