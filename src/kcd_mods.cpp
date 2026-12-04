#include "kcd_mods.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QXmlStreamReader>

namespace kcd {
namespace {

constexpr char kOrderName[] = "mod_order.txt";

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

} // namespace kcd
