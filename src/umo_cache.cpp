#include "umo_cache.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <functional>

namespace umo_cache {

namespace {

// umo's src/helper.py:
//     for i in [" ", "-", "_", "(", ")", "'", ".", ":"]:
//         s = s.replace(i, "")
// Listed here in the same order and nothing else, so a reader can check the
// two against each other.
constexpr char16_t kStripped[] = u" -_()':.";

QStringList stringArray(const QJsonObject &o, const char *key)
{
    QStringList out;
    for (const QJsonValue &v : o.value(QLatin1String(key)).toArray())
        if (v.isString() && !v.toString().isEmpty()) out << v.toString();
    return out;
}

} // namespace

QString sanitize(const QString &name)
{
    QString out;
    out.reserve(name.size());
    for (const QChar c : name) {
        bool drop = false;
        for (const char16_t *p = kStripped; *p; ++p)
            if (c == QChar(*p)) { drop = true; break; }
        if (!drop) out.append(c);
    }
    return out;
}

QString archiveRelPath(const QString &modName, const QString &fileName,
                       const QString &version)
{
    // The folder sanitizes the MOD's name and the file sanitizes the
    // DOWNLOAD's name, and momw does not always spell them the same way:
    // "Jammings Off" ships file_name "Jammings_off", so the real path is
    // JammingsOff/Jammingsoff.archive. Deriving either from the other would
    // be wrong for that mod and every mod like it.
    const QString dir  = sanitize(modName);
    const QString base = sanitize(fileName);
    if (dir.isEmpty() || base.isEmpty()) return {};
    // The version is NOT sanitized: helper.py's download_paths writes
    // f"{a}_{version}.archive" with the version as it came, and the real
    // thing on disk is MOMWLuaSettings/MOMWLuaSettings_4.9.1.archive, dots
    // and all (umo 0.11.5, 2026-12-30). Earlier this stripped them, which
    // would have named a file that never exists.
    const QString tail = version.isEmpty()
                             ? QString()
                             : QStringLiteral("_") + version;
    return dir + QLatin1Char('/') + base + tail + QStringLiteral(".archive");
}

QString Paths::archiveCacheDir() const
{
    if (cacheDir.isEmpty()) return {};
    return QDir(cacheDir).filePath(QStringLiteral("archive-cache"));
}

Paths parseInfo(const QString &out)
{
    // umo prints Nexus account lines and a trailing warning around these, so
    // only the labels we know are read and everything else is passed over.
    Paths p;
    const auto lines = out.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &raw : lines) {
        const int colon = raw.indexOf(QLatin1Char(':'));
        if (colon <= 0) continue;
        const QString label = raw.left(colon).trimmed().toLower();
        const QString value = raw.mid(colon + 1).trimmed();
        if (value.isEmpty()) continue;
        if (label == QLatin1String("cache dir"))         p.cacheDir = value;
        else if (label == QLatin1String("basepath dir")) p.basePath = value;
        else if (label == QLatin1String("version"))      p.version  = value;
    }
    return p;
}

QString defaultCacheDir()
{
    // platformdirs' user_cache_dir("umomwd"), which is what umo's config.py
    // falls back to: $XDG_CACHE_HOME/umomwd, else ~/.cache/umomwd.
    const QString xdg =
        QProcessEnvironment::systemEnvironment().value(QStringLiteral("XDG_CACHE_HOME"));
    const QString base =
        xdg.isEmpty()
            ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
            : xdg;
    if (base.isEmpty()) return {};
    return QDir(base).filePath(QStringLiteral("umomwd"));
}

QList<Mod> parseDump(const QByteArray &json, QString *error)
{
    const auto fail = [error](const QString &why) {
        if (error) *error = why;
        return QList<Mod>{};
    };
    if (error) error->clear();
    // An unknown modlist makes umo print nothing at all. That is the common
    // mistake, not a broken install, so it gets its own empty-not-error
    // answer and the caller says "no such list".
    if (json.trimmed().isEmpty()) return {};

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError)
        return fail(err.errorString());
    if (!doc.isArray())
        return fail(QStringLiteral("expected a JSON array of mods"));

    QList<Mod> out;
    for (const QJsonValue &v : doc.array()) {
        if (!v.isObject()) continue;
        const QJsonObject o = v.toObject();
        Mod m;
        m.name     = o.value(QLatin1String("name")).toString().trimmed();
        if (m.name.isEmpty()) continue;   // nothing to name a row after
        m.url      = o.value(QLatin1String("url")).toString().trimmed();
        m.category = o.value(QLatin1String("category")).toString().trimmed();
        m.dir      = o.value(QLatin1String("dir")).toString().trimmed();
        m.slug     = o.value(QLatin1String("slug")).toString().trimmed();
        // umo adds nexus_id to its own copy; momw's API does not carry it.
        const QJsonValue nid = o.value(QLatin1String("nexus_id"));
        if (nid.isString())      m.nexusId = nid.toString().trimmed();
        else if (nid.isDouble()) m.nexusId = QString::number(qint64(nid.toDouble()));
        m.dataPaths = stringArray(o, "data_paths");
        m.plugins   = stringArray(o, "plugins");

        for (const QJsonValue &dv : o.value(QLatin1String("download_info")).toArray()) {
            if (!dv.isObject()) continue;
            // file_name is null for the entries that are instructions rather
            // than mods - "Buy and Install Morrowind", "Install OpenMW" - and
            // those have nothing to download and must not become rows.
            const QString fileName =
                dv.toObject().value(QLatin1String("file_name")).toString().trimmed();
            if (fileName.isEmpty()) continue;
            const QString rel = archiveRelPath(m.name, fileName);
            if (rel.isEmpty()) continue;
            m.archives.append({fileName, rel});
        }
        out.append(m);
    }
    return out;
}

QList<Pick> resolve(const QList<Mod> &mods,
                    const std::function<QString(const QString &relPath)> &find)
{
    QList<Pick> out;
    for (const Mod &m : mods) {
        if (!m.isDownloadable()) continue;   // an instruction, not a mod
        Pick p;
        p.mod = m;
        for (const Archive &a : m.archives) {
            const QString at = find ? find(a.relPath) : QString();
            if (!at.isEmpty()) p.paths << at;
        }
        // A mod with two downloads and only one of them fetched is not
        // installable as the list intends it, so it counts as incomplete
        // rather than half-offered.
        p.complete = p.paths.size() == m.archives.size();
        out.append(p);
    }
    return out;
}

bool isUsableModPageUrl(const QString &url)
{
    // momw points at its own pages with relative paths ("/getting-started/
    // install/"). Handing one to the installer as a mod-page hint would
    // attach a URL that resolves to nothing.
    const QString u = url.trimmed();
    return u.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)
        || u.startsWith(QLatin1String("http://"), Qt::CaseInsensitive);
}

} // namespace umo_cache
