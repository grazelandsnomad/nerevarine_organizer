#include "lod_relevance.h"

#include "caseless_fs.h"
#include "install_layout.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <optional>

namespace lod_relevance {

namespace {

// A TES4-family record or group header is 24 bytes; a top-level group's label
// is the record type it holds, and its size counts the header in.
constexpr qint64 kHeader = 24;

quint32 le32(const char *p)
{
    return quint32(quint8(p[0])) | (quint32(quint8(p[1])) << 8) |
           (quint32(quint8(p[2])) << 16) | (quint32(quint8(p[3])) << 24);
}

// The groups that put something in the world, or change what something in the
// world looks like. WRLD and CELL carry the placements themselves (REFR lives
// inside them); the rest are the base records whose models and textures the
// object, tree and terrain LOD are generated from.
const QSet<QByteArray> &lodGroups()
{
    static const QSet<QByteArray> g = {
        QByteArrayLiteral("WRLD"), QByteArrayLiteral("CELL"),
        QByteArrayLiteral("LAND"), QByteArrayLiteral("LTEX"),
        QByteArrayLiteral("STAT"), QByteArrayLiteral("SCOL"),
        QByteArrayLiteral("TREE"), QByteArrayLiteral("FLOR"),
        QByteArrayLiteral("GRAS"), QByteArrayLiteral("MSTT"),
        QByteArrayLiteral("ACTI"), QByteArrayLiteral("FURN"),
        QByteArrayLiteral("DOOR"), QByteArrayLiteral("CONT"),
        QByteArrayLiteral("LIGH"), QByteArrayLiteral("WATR"),
        QByteArrayLiteral("TXST"), QByteArrayLiteral("MATO"),
    };
    return g;
}

bool isPluginName(const QString &name)
{
    return name.endsWith(QLatin1String(".esp"), Qt::CaseInsensitive) ||
           name.endsWith(QLatin1String(".esm"), Qt::CaseInsensitive) ||
           name.endsWith(QLatin1String(".esl"), Qt::CaseInsensitive);
}

} // namespace

bool pluginMayChangeLod(const QString &pluginPath)
{
    QFile f(pluginPath);
    if (!f.open(QIODevice::ReadOnly)) return true; // unreadable: assume it matters
    char head[kHeader];
    if (f.read(head, kHeader) != kHeader) return true;
    if (qstrncmp(head, "TES4", 4) != 0) return true; // TES3, or not a plugin at all
    qint64 pos = kHeader + qint64(le32(head + 4));   // past the header record's data
    for (;;) {
        if (!f.seek(pos)) break;
        char grp[kHeader];
        if (f.read(grp, kHeader) != kHeader) break;
        if (qstrncmp(grp, "GRUP", 4) != 0) break; // only top-level groups live here
        const quint32 size = le32(grp + 4);
        if (size < kHeader) break; // malformed: stop rather than loop
        if (le32(grp + 12) == 0 && lodGroups().contains(QByteArray(grp + 8, 4)))
            return true;
        pos += qint64(size);
    }
    return false;
}

QStringList pluginsIn(const QString &dataRoot)
{
    QStringList out;
    if (dataRoot.isEmpty()) return out;
    for (const QString &name :
         QDir(dataRoot).entryList(QDir::Files | QDir::NoDotAndDotDot, QDir::Name))
        if (isPluginName(name)) out << name;
    return out;
}

bool modMayChangeLod(const QString &dataRoot)
{
    if (dataRoot.isEmpty()) return true;
    const QDir dir(dataRoot);
    if (!dir.exists()) return false; // nothing there is nothing to generate from

    for (const QFileInfo &e :
         dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
        const QString name = e.fileName();
        if (e.isDir()) {
            // The folders a generation reads. "DynDOLOD" is a mod's own rules
            // and patches for it, which change the result by definition.
            if (name.compare(QLatin1String("meshes"), Qt::CaseInsensitive) == 0 ||
                name.compare(QLatin1String("textures"), Qt::CaseInsensitive) == 0 ||
                name.compare(QLatin1String("dyndolod"), Qt::CaseInsensitive) == 0)
                return true;
            continue;
        }
        // An archive's contents are not read, so it could hold anything.
        if (name.endsWith(QLatin1String(".bsa"), Qt::CaseInsensitive) ||
            name.endsWith(QLatin1String(".ba2"), Qt::CaseInsensitive))
            return true;
        if (isPluginName(name) && pluginMayChangeLod(e.absoluteFilePath())) return true;
    }
    return false;
}

QString Snapshot::serialize() const
{
    QStringList lines{QStringLiteral("nerevarine_lod_record 2")};
    for (const auto &m : mods)
        lines << QStringLiteral("M\t") + m.first + QLatin1Char('\t') + m.second;
    for (const QString &p : order) lines << QStringLiteral("O\t") + p;
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

std::optional<Snapshot> Snapshot::parse(const QString &text)
{
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.isEmpty() ||
        !lines.first().startsWith(QLatin1String("nerevarine_lod_record 2")))
        return std::nullopt;
    Snapshot s;
    for (const QString &line : lines.mid(1)) {
        const QStringList f = line.split(QLatin1Char('\t'));
        if (f.size() >= 3 && f.at(0) == QLatin1String("M"))
            s.mods.append({f.at(1), f.at(2)});
        else if (f.size() >= 2 && f.at(0) == QLatin1String("O"))
            s.order << f.at(1);
    }
    return s;
}

bool lodChanged(const Snapshot &recorded, const Snapshot &now, const QString &modsDir)
{
    const auto byPath = [](const Snapshot &s) {
        QHash<QString, QString> m;
        for (const auto &e : s.mods) m.insert(QDir::cleanPath(e.first), e.second);
        return m;
    };
    const QHash<QString, QString> was = byPath(recorded);
    const QHash<QString, QString> is  = byPath(now);

    // The mods that came, went, or were reinstalled under the same name. A
    // date that moved means the folder's contents did.
    QStringList moved;
    for (auto it = is.cbegin(); it != is.cend(); ++it) {
        const auto before = was.constFind(it.key());
        if (before == was.cend() || before.value() != it.value()) moved << it.key();
    }
    for (auto it = was.cbegin(); it != was.cend(); ++it)
        if (!is.contains(it.key())) moved << it.key();

    // Each one asked about its own folder. The first that could change a LOD
    // ends it; the rest only take their plugins out of the order below.
    QSet<QString> theirPlugins;
    for (const QString &path : moved) {
        const QString root = install_layout::deployRoot(path, modsDir);
        if (modMayChangeLod(root)) return true;
        for (const QString &p : pluginsIn(root)) theirPlugins.insert(p.toLower());
    }

    // What is left of the load order has to be the same order. A plugin of a
    // mod judged above is dropped from both sides: it is why the rest shifted.
    const auto without = [&theirPlugins](const QStringList &order) {
        QStringList out;
        for (const QString &p : order)
            if (!theirPlugins.contains(p.toLower())) out << p;
        return out;
    };
    return without(recorded.order) != without(now.order);
}

} // namespace lod_relevance
