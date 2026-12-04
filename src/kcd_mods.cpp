#include "kcd_mods.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <algorithm>

namespace kcd {
namespace {

// How far below a mod's top folder a mod.manifest is looked for. Deep enough
// for an archive that wraps the game's own path in a folder or two.
constexpr int kManifestDepth = 4;

bool isNamed(const QString &name, const char *as)
{
    return name.compare(QLatin1String(as), Qt::CaseInsensitive) == 0;
}

// One <tag>text</tag>, for a manifest the XML reader gave up on.
QString looseTag(const QString &xml, const char *tag)
{
    const QRegularExpression re(
        QStringLiteral("<%1\\s*>([^<]*)</%1\\s*>").arg(QLatin1String(tag)),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = re.match(xml);
    return m.hasMatch() ? m.captured(1).trimmed() : QString();
}

// Every file under `dir`, relative to `base`: what a whole-folder source of
// `dir` places, in the terms DeploySource::skipRels is written in.
QStringList filesUnder(const QString &dir, const QDir &base)
{
    QStringList rels;

    QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) rels << base.relativeFilePath(it.next());
    return rels;
}

// True when `id` can be a folder's name as it stands, on Linux and under
// Wine both: one path segment, nothing a Windows path refuses.
bool isSafeSegment(const QString &id)
{
    if (id.isEmpty() || id.endsWith(QLatin1Char('.'))) return false;
    for (const QChar c : id)
        if (!c.isLetterOrNumber() && c != QLatin1Char('_') && c != QLatin1Char('-') &&
            c != QLatin1Char('.'))
            return false;
    return true;
}

// Eight letters that stand for `text`, the same ones every time.
QString hashLetters(const QString &text)
{
    const QByteArray hex =
        QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex().left(8);
    QString out;
    for (const char h : hex)
        out += QLatin1Char(char('a' + (h >= 'a' ? h - 'a' + 10 : h - '0')));
    return out;
}

// The folders under `dir` that hold a mod.manifest, nearest first. One that
// does is a mod and is not looked into any further.
void findModFolders(const QDir &dir, int depth, QStringList &found)
{
    for (const QString &d :
         dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString abs = dir.filePath(d);
        if (readManifest(abs).found)
            found << abs;
        else if (depth > 1)
            findModFolders(QDir(abs), depth - 1, found);
    }
}

} // namespace

ManifestInfo readManifest(const QString &folder)
{
    ManifestInfo  info;
    const QString path =
        bethesda_deploy::existingSpelling(folder, QString::fromLatin1(kManifestName));
    if (path.isEmpty()) return info;
    info.found = true;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return info;
    const QByteArray bytes = f.readAll();

    // Only <info>'s own children: a manifest names other mods too, further
    // down, and their ids are not this mod's.
    QXmlStreamReader xml(bytes);
    QStringList      open; // the elements we are inside, outermost first
    bool             gotId = false, gotName = false;
    while (!xml.atEnd()) {
        const QXmlStreamReader::TokenType token = xml.readNext();
        if (token == QXmlStreamReader::EndElement) {
            if (!open.isEmpty()) open.removeLast();
            continue;
        }
        if (token != QXmlStreamReader::StartElement) continue;
        const QString element = xml.name().toString().toLower();
        const bool    inInfo  = !open.isEmpty() && open.last() == QLatin1String("info");
        // readElementText stops on the element's own end tag, so it is never
        // pushed.
        if (inInfo && !gotId && element == QLatin1String("modid")) {
            info.modid = xml.readElementText(QXmlStreamReader::IncludeChildElements);
            info.modid = info.modid.trimmed();
            gotId      = true;
        } else if (inInfo && !gotName && element == QLatin1String("name")) {
            info.name = xml.readElementText(QXmlStreamReader::IncludeChildElements);
            info.name = info.name.trimmed();
            gotName   = true;
        } else {
            open << element;
        }
    }
    if (xml.hasError()) {
        const QString text = QString::fromUtf8(bytes);
        if (info.modid.isEmpty()) info.modid = looseTag(text, "modid");
        if (info.name.isEmpty()) info.name = looseTag(text, "name");
    }
    return info;
}

QString slug(const QString &text)
{
    // A "_" only ever goes between two letters, so runs of them collapse and
    // none is left at either end.
    QString out;
    bool    gap = false;
    for (const QChar c : text.toLower()) {
        if (c >= QLatin1Char('a') && c <= QLatin1Char('z')) {
            if (gap && !out.isEmpty()) out += QLatin1Char('_');
            gap = false;
            out += c;
        } else if (c == QLatin1Char('_') || c.isSpace()) {
            gap = true;
        }
    }
    return out;
}

QString modFolderName(const ManifestInfo &manifest, const QString &fallbackName)
{
    const QString id = manifest.modid.trimmed();
    if (isSafeSegment(id)) return id;
    for (const QString &from : {id, manifest.name, fallbackName})
        if (const QString s = slug(from); !s.isEmpty()) return s;
    // Nothing a-z in any of them: a name in another script, or all digits.
    const QString seed = manifest.name.trimmed().isEmpty() ? fallbackName : manifest.name;
    return QStringLiteral("mod_") + hashLetters(seed);
}

QList<bethesda_deploy::DeploySource> sourcesFor(const QString &label,
                                                const QString &modPath)
{
    QList<bethesda_deploy::DeploySource> out;

    const QDir root(modPath);
    if (modPath.isEmpty() || !root.exists()) return out;
    const QString mods = QString::fromLatin1(kModsDir) + QLatin1Char('/');

    // 1. The folder is the mod.
    const ManifestInfo own = readManifest(modPath);
    if (own.found) {
        out.append({label, modPath, {}, {}, mods + modFolderName(own, root.dirName())});
        return out;
    }

    // What the overlay of the rest must leave alone: files a source of their
    // own places, relative to modPath.
    QStringList       claimed;
    const QStringList topDirs =
        root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);

    // 2. Mod folders below it.
    QStringList modDirs;
    findModFolders(root, kManifestDepth, modDirs);
    for (const QString &d : topDirs) {
        if (!isNamed(d, kModsDir)) continue;
        const QDir inner(root.filePath(d));
        // Everything in a Mods/ is a mod, manifest or not.
        for (const QString &c :
             inner.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            if (!modDirs.contains(inner.filePath(c))) modDirs << inner.filePath(c);
        const QString order = bethesda_deploy::existingSpelling(
            inner.path(), QString::fromLatin1(kOrderName));
        if (!order.isEmpty()) claimed << root.relativeFilePath(order);
    }
    for (const QString &dir : std::as_const(modDirs)) {
        const QString id = modFolderName(readManifest(dir), QFileInfo(dir).fileName());
        out.append({label, dir, {}, {}, mods + id});
        claimed += filesUnder(dir, root);
    }

    // 3. The makings of one mod at the top, with no manifest to say so.
    if (modDirs.isEmpty()) {
        const QString base = mods + modFolderName({}, root.dirName());
        for (const QString &d : topDirs) {
            const char *as = isNamed(d, "Data")           ? "Data"
                             : isNamed(d, "Localization") ? "Localization"
                                                          : nullptr;
            if (!as) continue;
            out.append({label,
                        root.filePath(d),
                        {},
                        {},
                        base + QLatin1Char('/') + QLatin1String(as)});
            claimed += filesUnder(root.filePath(d), root);
        }
        QStringList dataPaks, textPaks, config;
        for (const QString &f : root.entryList(QDir::Files | QDir::Hidden, QDir::Name)) {
            if (f.endsWith(QLatin1String("_xml.pak"), Qt::CaseInsensitive))
                textPaks << f;
            else if (f.endsWith(QLatin1String(".pak"), Qt::CaseInsensitive))
                dataPaks << f;
            else if (isNamed(f, "mod.cfg"))
                config << f;
        }
        if (!dataPaks.isEmpty())
            out.append({label, modPath, dataPaks, {}, base + QStringLiteral("/Data")});
        if (!textPaks.isEmpty())
            out.append(
                {label, modPath, textPaks, {}, base + QStringLiteral("/Localization")});
        if (!config.isEmpty()) out.append({label, modPath, config, {}, base});
        claimed += dataPaks + textPaks + config;
    }

    // 4. The rest - all of it, for a mod that is none of the above.
    if (out.isEmpty() || filesUnder(modPath, root).size() > claimed.size())
        out.append({label, modPath, {}, claimed, {}});
    return out;
}

QByteArray buildManifest(const QString &name, const QString &modid)
{
    QByteArray       out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("kcd_mod"));
    xml.writeStartElement(QStringLiteral("info"));
    xml.writeTextElement(QStringLiteral("name"), name);
    xml.writeTextElement(QStringLiteral("modid"), modid);
    xml.writeTextElement(QStringLiteral("description"),
                         QStringLiteral("Written by Nerevarine Organizer: this mod "
                                        "came without a mod.manifest."));
    xml.writeTextElement(QStringLiteral("author"), QString());
    xml.writeTextElement(QStringLiteral("version"), QStringLiteral("1.0"));
    xml.writeTextElement(QStringLiteral("created_on"), QString());
    xml.writeTextElement(QStringLiteral("modifies_level"), QStringLiteral("false"));
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeEndDocument();
    return out;
}

QStringList modOrder(const QStringList *existing, const QStringList &workshop,
                     const QStringList &byHand, const QStringList &ours)
{
    QStringList   out;
    QSet<QString> seen; // case-folded: the game's ids are a Windows program's
    for (const QString &id : ours) seen.insert(id.toCaseFolded());
    const QStringList before = existing ? *existing : workshop + byHand;
    for (const QString &line : before) {
        const QString id = line.trimmed();
        if (id.isEmpty() || seen.contains(id.toCaseFolded())) continue;
        seen.insert(id.toCaseFolded());
        out << id;
    }
    seen.clear();
    for (const QString &id : ours) {
        if (seen.contains(id.toCaseFolded())) continue;
        seen.insert(id.toCaseFolded());
        out << id;
    }
    return out;
}

Generated withGenerated(const QList<bethesda_deploy::DeploySource> &sources,
                        const QString &gameRoot, const QString &stagingDir,
                        const QString &workshopDir, const QString &orderLabel)
{
    Generated gen;
    gen.sources = sources;
    QDir(stagingDir).removeRecursively();

    // The mods these sources place, in list order: every Mods/<id> one of
    // them is aimed at or below.
    struct Placed {
        QString label;
        bool    hasManifest = false;
    };
    QStringList            ours;
    QHash<QString, Placed> placed;
    const QString          manifestName = QString::fromLatin1(kManifestName);
    for (const bethesda_deploy::DeploySource &src : sources) {
        const QStringList parts =
            src.destSubdir.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (parts.size() < 2 || !isNamed(parts[0], kModsDir)) continue;
        const QString &id = parts[1];
        if (!placed.contains(id)) {
            ours << id;
            placed.insert(id, {src.label, false});
        }
        if (parts.size() != 2) continue; // below the mod's folder, not at its top
        bool brings = false;
        if (src.onlyFiles.isEmpty()) {
            const QString own = bethesda_deploy::existingSpelling(src.dir, manifestName);
            brings = !own.isEmpty() &&
                     !src.skipRels.contains(QDir(src.dir).relativeFilePath(own));
        } else {
            brings = src.onlyFiles.contains(manifestName, Qt::CaseInsensitive);
        }
        if (brings) placed[id].hasManifest = true;
    }
    if (ours.isEmpty()) return gen;

    const QString mods = QString::fromLatin1(kModsDir);
    const QDir    staging(stagingDir);
    const auto    stage = [&staging](const QString &rel, const QByteArray &bytes) {
        const QString path = staging.filePath(rel);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile f(path);
        return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() &&
               f.commit();
    };

    for (const QString &id : std::as_const(ours)) {
        const Placed &p = placed[id];
        if (p.hasManifest) continue;
        if (!stage(id + QLatin1Char('/') + manifestName, buildManifest(p.label, id)))
            continue;
        gen.sources.append({p.label,
                            staging.filePath(id),
                            {manifestName},
                            {},
                            mods + QLatin1Char('/') + id});
        gen.manifestsFor << p.label;
    }

    // What the install has by itself: with the earlier deployment out, every
    // folder left in its Mods/ was put there by hand.
    const QDir root(gameRoot);
    QString    modsDir;
    for (const QString &d : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
        if (isNamed(d, kModsDir)) {
            modsDir = root.filePath(d);
            break;
        }
    // The id the game knows a mod by: its manifest's, else its folder's name.
    const auto idOf = [](const QString &dir, const QString &fallback) {
        const QString id = readManifest(dir).modid;
        return id.isEmpty() ? fallback : id;
    };
    const QString orderPath =
        modsDir.isEmpty()
            ? QString()
            : bethesda_deploy::existingSpelling(modsDir, QString::fromLatin1(kOrderName));
    QStringList existing, workshop, byHand;
    if (!orderPath.isEmpty()) {
        QFile f(orderPath);
        if (f.open(QIODevice::ReadOnly))
            existing = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    } else {
        // Steam names a Workshop mod's folder by its number.
        QStringList items =
            QDir(workshopDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        std::sort(items.begin(), items.end(), [](const QString &a, const QString &b) {
            return a.size() != b.size() ? a.size() < b.size() : a < b;
        });
        for (const QString &item : std::as_const(items)) {
            const QString id = idOf(QDir(workshopDir).filePath(item), QString());
            if (!id.isEmpty()) workshop << id;
        }
        if (!modsDir.isEmpty()) {
            QStringList dirs = QDir(modsDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            std::sort(dirs.begin(), dirs.end(), [](const QString &a, const QString &b) {
                return a.compare(b, Qt::CaseInsensitive) < 0;
            });
            for (const QString &d : std::as_const(dirs))
                byHand << idOf(QDir(modsDir).filePath(d), d);
        }
    }
    const QStringList lines =
        modOrder(orderPath.isEmpty() ? nullptr : &existing, workshop, byHand, ours);
    const QString orderName = QString::fromLatin1(kOrderName);
    if (!stage(orderName, lines.join(QLatin1Char('\n')).toUtf8() + '\n')) return gen;
    gen.sources.append({orderLabel, stagingDir, {orderName}, {}, mods});
    gen.ordered = int(ours.size());
    gen.kept    = int(lines.size() - ours.size());
    if (orderPath.isEmpty())
        for (const QString &id : std::as_const(workshop))
            if (lines.indexOf(id) >= 0 && lines.indexOf(id) < gen.kept) ++gen.workshop;
    return gen;
}

} // namespace kcd
