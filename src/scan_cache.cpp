#include "scan_cache.h"

#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <optional>

namespace scan_cache {

namespace {
// 2: hasContent became optional. Version 1 files are discarded rather than
// read, because in those files the field is either absent or present-and-false
// for every entry, and both mean "nobody measured" - see Entry::hasContent.
constexpr int kVersion = 2;
}

Cache parse(const QByteArray &json)
{
    Cache out;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return out;
    const QJsonObject root = doc.object();
    // A future format is not a format this build understands; an empty cache
    // just means the first scan of the session does the work.
    if (root.value(QStringLiteral("version")).toInt() != kVersion) return out;

    const QJsonObject mods = root.value(QStringLiteral("mods")).toObject();
    for (auto it = mods.constBegin(); it != mods.constEnd(); ++it) {
        const QJsonObject o = it.value().toObject();
        Entry e;
        for (const QJsonValue &dv : o.value(QStringLiteral("dataFolders")).toArray()) {
            const QJsonObject d = dv.toObject();
            QStringList files;
            for (const QJsonValue &f : d.value(QStringLiteral("files")).toArray())
                files << f.toString();
            const QString dir = d.value(QStringLiteral("dir")).toString();
            if (!dir.isEmpty()) e.dataFolders.append({dir, files});
        }
        for (const QJsonValue &dv : o.value(QStringLiteral("dirs")).toArray()) {
            const QJsonObject d = dv.toObject();
            const QString dir = d.value(QStringLiteral("dir")).toString();
            if (!dir.isEmpty())
                e.dirs.append({dir, qint64(d.value(QStringLiteral("mtime")).toDouble())});
        }
        // Only when it is actually there. An absent key through toBool() is
        // false, and a false here takes a mod out of the game.
        if (o.contains(QStringLiteral("hasContent")))
            e.hasContent = o.value(QStringLiteral("hasContent")).toBool();
        // An entry with nothing to check cannot be trusted later, so it is not
        // worth keeping.
        if (!e.dirs.isEmpty()) out.mods.insert(it.key(), e);
    }

    // The mods roots and the time each was last checked at. Absent in a file
    // written by an older build, which reads as "never checked" and costs one
    // verify pass.
    const QJsonObject roots = root.value(QStringLiteral("roots")).toObject();
    for (auto it = roots.constBegin(); it != roots.constEnd(); ++it)
        out.roots.insert(it.key(), qint64(it.value().toDouble()));

    for (const QJsonValue &mv : root.value(QStringLiteral("masters")).toArray()) {
        const QJsonObject m = mv.toObject();
        const QString file = m.value(QStringLiteral("file")).toString();
        if (file.isEmpty()) continue;
        QStringList parents;
        for (const QJsonValue &p : m.value(QStringLiteral("parents")).toArray())
            parents << p.toString();
        out.masters.insert(file,
            {qint64(m.value(QStringLiteral("mtime")).toDouble()), parents});
    }
    return out;
}

QByteArray serialize(const Cache &cache)
{
    QJsonObject mods;
    for (auto it = cache.mods.constBegin(); it != cache.mods.constEnd(); ++it) {
        const Entry &e = it.value();
        if (e.dirs.isEmpty()) continue;
        QJsonArray dataFolders;
        for (const auto &p : e.dataFolders) {
            QJsonArray files;
            for (const QString &f : p.second) files.append(f);
            dataFolders.append(QJsonObject{{QStringLiteral("dir"), p.first},
                                           {QStringLiteral("files"), files}});
        }
        QJsonArray dirs;
        for (const auto &p : e.dirs)
            dirs.append(QJsonObject{{QStringLiteral("dir"), p.first},
                                    {QStringLiteral("mtime"), double(p.second)}});
        QJsonObject entry{{QStringLiteral("dataFolders"), dataFolders},
                          {QStringLiteral("dirs"), dirs}};
        // Omitted when nothing was measured, so it reads back as unset rather
        // than as a measurement that was never taken.
        //
        // Bound once, and has_value() rather than `if (e.hasContent)`, for the
        // reason scan_coordinator.cpp states at the same field: two reads of
        // one optional through a reference look like two different optionals
        // to the analyzer, so the second is an unchecked access. The plain
        // test also reads as "and the measurement was true" on an
        // optional<bool>, which is the confusion Entry::hasContent warns about
        // and is not what it does.
        const std::optional<bool> &has = e.hasContent;
        if (has.has_value()) entry.insert(QStringLiteral("hasContent"), *has);
        mods.insert(it.key(), entry);
    }
    QJsonArray masters;
    for (auto it = cache.masters.constBegin(); it != cache.masters.constEnd(); ++it) {
        QJsonArray parents;
        for (const QString &m : it.value().second) parents.append(m);
        masters.append(QJsonObject{{QStringLiteral("file"), it.key()},
                                   {QStringLiteral("mtime"), double(it.value().first)},
                                   {QStringLiteral("parents"), parents}});
    }
    QJsonObject roots;
    for (auto it = cache.roots.constBegin(); it != cache.roots.constEnd(); ++it)
        roots.insert(it.key(), double(it.value()));
    const QJsonObject root{{QStringLiteral("version"), kVersion},
                           {QStringLiteral("mods"), mods},
                           {QStringLiteral("masters"), masters},
                           {QStringLiteral("roots"), roots}};
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool folderAsRecorded(const QString &dir, qint64 recordedMs)
{
    if (dir.isEmpty() || recordedMs < 0) return false;  // never recorded
    const QFileInfo fi(dir);
    if (!fi.isDir()) return false;                      // gone, or not a dir
    return fi.lastModified().toMSecsSinceEpoch() == recordedMs;
}

} // namespace scan_cache
