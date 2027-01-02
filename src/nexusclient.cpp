#include "nexusclient.h"
#include "file_status.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <expected>
#include <optional>
#include <utility>

namespace {
constexpr const char *kBaseUrl = "https://api.nexusmods.com";
}

NexusClient::NexusClient(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{
    m_nam->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
}

void NexusClient::setNetworkAccessManager(QNetworkAccessManager *nam)
{
    if (nam == m_nam) return;
    if (m_nam && m_nam->parent() == this)
        m_nam->deleteLater();
    m_nam = nam;
    if (m_nam) {
        m_nam->setParent(this);
        m_nam->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    }
}

int NexusRateLimit::remaining() const
{
    if (hourlyRemaining < 0) return dailyRemaining;
    if (dailyRemaining  < 0) return hourlyRemaining;
    return std::min(hourlyRemaining, dailyRemaining);
}

QDateTime NexusRateLimit::resetsAt() const
{
    // Whichever allowance is the binding one is the one that has to free up.
    if (hourlyRemaining >= 0 && (dailyRemaining < 0 || hourlyRemaining <= dailyRemaining))
        return hourlyReset;
    return dailyReset;
}

NexusRateLimit NexusClient::parseRateLimit(const QHash<QByteArray, QByteArray> &headers,
                                           const QDateTime &now)
{
    NexusRateLimit rl;
    // Case-folded once, then looked up in lowercase: the names arrive
    // lowercase over HTTP/2 and capitalised in this file's tests, and both
    // have to find the same numbers. See parseRateLimit in the header for
    // what the byte-exact version cost.
    QHash<QByteArray, QByteArray> folded;
    folded.reserve(headers.size());
    for (auto it = headers.constBegin(); it != headers.constEnd(); ++it)
        folded.insert(it.key().toLower(), it.value());

    // Absent or unparseable stays -1: see NexusRateLimit for why that matters
    // more than reading every header correctly.
    const auto num = [&](const char *name) {
        const auto it = folded.constFind(QByteArray(name).toLower());
        if (it == folded.constEnd()) return -1;
        bool ok = false;
        const int v = it->trimmed().toInt(&ok);
        return ok ? v : -1;
    };
    const auto when = [&](const char *name) {
        const auto it = folded.constFind(QByteArray(name).toLower());
        if (it == folded.constEnd()) return QDateTime();
        const QString raw = QString::fromLatin1(it->trimmed());
        // What Nexus actually sends, read off a real reply:
        //
        //     x-rl-hourly-reset: 2026-11-22 21:00:00 +0000
        //
        // A space where ISO-8601 wants a T, and an offset where RFC 2822
        // wants a weekday - so both of the formats this tried before it
        // failed, every time, and resetsAt() has never once been valid. The
        // offset is parsed rather than dropped: without it the same string
        // reads an hour out, as local time.
        static const QString kNexusReset = QStringLiteral("yyyy-MM-dd HH:mm:ss t");
        if (const QDateTime d = QDateTime::fromString(raw, kNexusReset); d.isValid())
            return d.toUTC();
        // The documented shapes stay, in case a proxy or a future version
        // sends one of them instead.
        for (auto fmt : {Qt::ISODate, Qt::RFC2822Date}) {
            const QDateTime d = QDateTime::fromString(raw, fmt);
            if (d.isValid()) return d.toUTC();
        }
        bool ok = false;
        const qint64 secs = raw.toLongLong(&ok);
        // Not fromSecsSinceEpoch(secs, Qt::UTC): that overload is deprecated
        // from Qt 6.5, and the QTimeZone one that replaces it does not exist
        // in the 6.4 the CI gate and the AppImage build against. Epoch
        // seconds are an instant, so building it in local time and asking
        // for UTC names the same moment, in every version.
        if (ok && secs > 0) return QDateTime::fromSecsSinceEpoch(secs).toUTC();
        return QDateTime();
    };
    rl.hourlyLimit     = num("X-RL-Hourly-Limit");
    rl.hourlyRemaining = num("X-RL-Hourly-Remaining");
    rl.dailyLimit      = num("X-RL-Daily-Limit");
    rl.dailyRemaining  = num("X-RL-Daily-Remaining");
    rl.hourlyReset     = when("X-RL-Hourly-Reset");
    rl.dailyReset      = when("X-RL-Daily-Reset");

    // Retry-After is seconds or an HTTP date; both appear in the wild.
    if (const auto it = folded.constFind(QByteArray("retry-after"));
        it != folded.constEnd()) {
        bool ok = false;
        const int secs = it->trimmed().toInt(&ok);
        if (ok && secs > 0) {
            rl.retryAfterSecs = secs;
        } else if (const QDateTime d = when("Retry-After");
                   d.isValid() && now.isValid() && d > now.toUTC()) {
            rl.retryAfterSecs = int(now.toUTC().secsTo(d));
        }
    }
    // Only a reply that actually carried something counts as a reading.
    if (rl.hourlyRemaining >= 0 || rl.dailyRemaining >= 0 || rl.retryAfterSecs > 0)
        rl.readAt = now;
    return rl;
}

void NexusClient::noteRateLimit(QNetworkReply *reply)
{
    if (!reply) return;
    QHash<QByteArray, QByteArray> headers;
    for (const auto &p : reply->rawHeaderPairs()) headers.insert(p.first, p.second);
    const NexusRateLimit rl = parseRateLimit(headers, QDateTime::currentDateTime());
    if (!rl.known()) return;            // nothing to learn from this one
    m_rl = rl;
}

QNetworkReply *NexusClient::sendV1(QNetworkRequest req)
{
    req.setRawHeader("apikey", m_apiKey.toUtf8());
    req.setRawHeader("Accept", "application/json");
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply] { noteRateLimit(reply); });
    return reply;
}

QNetworkReply *NexusClient::buildGet(const QString &path)
{
    return sendV1(QNetworkRequest{QUrl(QString::fromLatin1(kBaseUrl) + path)});
}

QNetworkReply *NexusClient::requestModInfo(const QString &game, int modId)
{
    return buildGet(QString("/v1/games/%1/mods/%2.json").arg(game).arg(modId));
}

QNetworkReply *NexusClient::requestUpdatedMods(const QString &game, const QString &period)
{
    return buildGet(QString("/v1/games/%1/mods/updated.json?period=%2")
                        .arg(game, period));
}

std::optional<QHash<int, qint64>> NexusClient::parseUpdatedMods(const QByteArray &json)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return std::nullopt;
    QHash<int, qint64> out;
    const QJsonArray arr = doc.array();
    for (const QJsonValue &v : arr) {
        if (!v.isObject()) continue;
        const QJsonObject o = v.toObject();
        const int id = o.value(QStringLiteral("mod_id")).toInt();
        if (id <= 0) continue;
        // The later of the two: a file replaced and a page edited both count
        // as "something happened here, go and look".
        const qint64 act =
            std::max(qint64(o.value(QStringLiteral("latest_mod_activity")).toDouble()),
                     qint64(o.value(QStringLiteral("latest_file_update")).toDouble()));
        out.insert(id, act);
    }
    return out;
}

QNetworkReply *NexusClient::requestChangelog(const QString &game, int modId)
{
    return buildGet(
        QString("/v1/games/%1/mods/%2/changelogs.json").arg(game).arg(modId));
}

QNetworkReply *NexusClient::requestModRequirements(int gameIdNumeric, int modId,
                                                   int offset)
{
    // v2 GraphQL, not the v1 REST base: the requirements table lives nowhere
    // else. Unauthenticated on purpose - the data is public and v2 does not
    // take the v1 apikey. dlcRequirements is not asked for: DLC cannot be
    // installed from here, so listing it would only be noise.
    QNetworkRequest req{QUrl(QStringLiteral("https://api.nexusmods.com/v2/graphql"))};
    req.setHeader(QNetworkRequest::ContentTypeHeader,
                  QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");

    QJsonObject vars;
    vars.insert(QStringLiteral("m"), QString::number(modId));
    vars.insert(QStringLiteral("g"), QString::number(gameIdNumeric));
    vars.insert(QStringLiteral("o"), qMax(0, offset));
    // Without `count` the server sends 20 rows and says nothing about the
    // rest; totalCount is what tells the caller there IS a rest.
    vars.insert(QStringLiteral("c"), kV2PageCap);
    QJsonObject body;
    body.insert(QStringLiteral("query"), QStringLiteral(
        "query($m: ID!, $g: ID!, $o: Int, $c: Int) { mod(modId: $m, gameId: $g) {"
        " modRequirements { nexusRequirements(offset: $o, count: $c) {"
        " totalCount nodes { modId modName notes url externalRequirement } } } } }"));
    body.insert(QStringLiteral("variables"), vars);
    return m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply *NexusClient::requestModNames(int gameIdNumeric,
                                            const QList<int> &modIds)
{
    QNetworkRequest req{QUrl(QStringLiteral("https://api.nexusmods.com/v2/graphql"))};
    req.setHeader(QNetworkRequest::ContentTypeHeader,
                  QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");

    // CompositeIdInput is {gameId: Int, modId: Int} - the NUMERIC game id,
    // which the v1 mod-info reply already carries as game_id.
    QJsonArray ids;
    for (int id : modIds) {
        if (id <= 0) continue;
        if (ids.size() >= kV2PageCap) break;   // one page; chunkForV2 splits
        QJsonObject one;
        one.insert(QStringLiteral("gameId"), gameIdNumeric);
        one.insert(QStringLiteral("modId"),  id);
        ids.append(one);
    }
    QJsonObject vars;
    vars.insert(QStringLiteral("ids"), ids);
    // The count is not optional in practice: left out, the server answers
    // 20 of however many ids were asked for.
    vars.insert(QStringLiteral("c"), qMax(1, int(ids.size())));
    QJsonObject body;
    body.insert(QStringLiteral("query"), QStringLiteral(
        "query($ids: [CompositeIdInput!]!, $c: Int) {"
        " legacyMods(ids: $ids, count: $c) { nodes { modId name } } }"));
    body.insert(QStringLiteral("variables"), vars);
    return m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply *NexusClient::requestModFilesV2(int gameIdNumeric, int modId)
{
    QNetworkRequest req{QUrl(QStringLiteral("https://api.nexusmods.com/v2/graphql"))};
    req.setHeader(QNetworkRequest::ContentTypeHeader,
                  QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");
    // Both arguments are ID!, so strings - as requestModRequirements sends.
    QJsonObject vars;
    vars.insert(QStringLiteral("m"), QString::number(modId));
    vars.insert(QStringLiteral("g"), QString::number(gameIdNumeric));
    QJsonObject body;
    body.insert(QStringLiteral("query"), QStringLiteral(
        "query($m: ID!, $g: ID!) {"
        " modFiles(modId: $m, gameId: $g) { fileId name version category } }"));
    body.insert(QStringLiteral("variables"), vars);
    return m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

std::expected<QList<file_status::PageFile>, NexusClient::NexusError>
NexusClient::parseModFilesV2(const QByteArray &json)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return std::unexpected(NexusError{NexusError::Kind::InvalidJson,
                                          err.errorString()});
    const QJsonObject root = doc.object();
    if (root.contains(QLatin1String("errors")))
        return std::unexpected(NexusError{NexusError::Kind::WrongShape,
                                          QStringLiteral("GraphQL errors")});
    const QJsonValue files = root[QLatin1String("data")][QLatin1String("modFiles")];
    if (!files.isArray())
        return std::unexpected(NexusError{NexusError::Kind::WrongShape,
                                          QStringLiteral("no modFiles list")});

    QList<file_status::PageFile> out;
    for (const QJsonValue &v : files.toArray()) {
        const QJsonObject o = v.toObject();
        file_status::PageFile f;
        // A number in practice; accept a string, as the other v2 ids vary.
        const QJsonValue id = o[QLatin1String("fileId")];
        f.fileId   = id.isString() ? id.toString().toLongLong() : qint64(id.toDouble());
        f.name     = o[QLatin1String("name")].toString().trimmed();
        f.version  = o[QLatin1String("version")].toString().trimmed();
        f.category = o[QLatin1String("category")].toString().trimmed().toUpper();
        if (f.fileId > 0) out << f;
    }
    return out;
}

QList<QList<int>> NexusClient::chunkForV2(const QList<int> &ids)
{
    QList<QList<int>> out;
    QList<int> cur;
    for (int id : ids) {
        if (id <= 0) continue;
        cur.append(id);
        if (cur.size() == kV2PageCap) { out.append(cur); cur.clear(); }
    }
    if (!cur.isEmpty()) out.append(cur);
    return out;
}

QHash<int, QString> NexusClient::parseModNames(const QByteArray &json)
{
    QHash<int, QString> out;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return out;
    const QJsonObject root = doc.object();
    if (root.contains(QLatin1String("errors"))) return out;

    const QJsonArray nodes = root[QLatin1String("data")]
                                 [QLatin1String("legacyMods")]
                                 [QLatin1String("nodes")].toArray();
    for (const QJsonValue &v : nodes) {
        const QJsonObject o = v.toObject();
        // modId comes back as a NUMBER here, unlike the ID strings the
        // requirements query returns - so accept either rather than assume.
        const int id = o[QLatin1String("modId")].isString()
            ? o[QLatin1String("modId")].toString().toInt()
            : o[QLatin1String("modId")].toInt();
        const QString name = o[QLatin1String("name")].toString().trimmed();
        if (id > 0 && !name.isEmpty()) out.insert(id, name);
    }
    return out;
}

std::expected<QList<NexusClient::Requirement>, NexusClient::NexusError>
NexusClient::parseModRequirements(const QByteArray &json, PageInfo *page)
{
    if (page) *page = PageInfo{};
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return std::unexpected(NexusError{NexusError::Kind::InvalidJson, {}});

    const QJsonObject root = doc.object();
    // A GraphQL error reply is a 200 with an "errors" array; treat it as the
    // wrong shape so the caller degrades rather than reads half a payload.
    if (root.contains(QLatin1String("errors")))
        return std::unexpected(NexusError{NexusError::Kind::WrongShape, {}});

    const QJsonValue mod = root[QLatin1String("data")][QLatin1String("mod")];
    if (!mod.isObject())    // unknown mod, adult-gated, or schema drift
        return std::unexpected(NexusError{NexusError::Kind::WrongShape, {}});

    const QJsonValue reqs = mod[QLatin1String("modRequirements")]
                               [QLatin1String("nexusRequirements")];
    const QJsonArray nodes = reqs[QLatin1String("nodes")].toArray();
    if (page) {
        page->received = int(nodes.size());
        // Absent on an old reply shape: treat what arrived as everything, so
        // a caller never pages forever on a field that is not there.
        page->total = reqs[QLatin1String("totalCount")].isDouble()
            ? reqs[QLatin1String("totalCount")].toInt()
            : int(nodes.size());
    }
    QList<Requirement> out;
    out.reserve(nodes.size());
    for (const QJsonValue &v : nodes) {
        const QJsonObject o = v.toObject();
        Requirement r;
        // IDs arrive as GraphQL ID strings ("43627"), not numbers.
        r.modId    = o[QLatin1String("modId")].toString().toInt();
        r.name     = o[QLatin1String("modName")].toString().trimmed();
        r.notes    = o[QLatin1String("notes")].toString().trimmed();
        r.external = o[QLatin1String("externalRequirement")].toBool();
        if (r.modId <= 0 && !r.external) continue;   // nothing to point at
        if (r.name.isEmpty()) continue;
        out << r;
    }
    return out;
}

QNetworkReply *NexusClient::requestModFiles(const QString &game, int modId)
{
    return buildGet(QString("/v1/games/%1/mods/%2/files.json").arg(game).arg(modId));
}

QNetworkReply *NexusClient::requestDownloadLink(const QString &game, int modId, qint64 fileId,
                                                 const QString &key, const QString &expires)
{
    QUrl url(QString::fromLatin1(kBaseUrl)
             + QString("/v1/games/%1/mods/%2/files/%3/download_link.json")
                   .arg(game).arg(modId).arg(fileId));
    if (!key.isEmpty() && !expires.isEmpty()) {
        QUrlQuery q;
        q.addQueryItem("key", key);
        q.addQueryItem("expires", expires);
        url.setQuery(q);
    }
    return sendV1(QNetworkRequest(url));
}

QNetworkReply *NexusClient::requestValidateUser()
{
    return buildGet(QStringLiteral("/v1/users/validate.json"));
}

QList<NexusClient::ChangelogEntry> NexusClient::parseChangelog(const QByteArray &json)
{
    const QJsonObject obj = QJsonDocument::fromJson(json).object();
    if (obj.isEmpty()) return {};

    QStringList versions = obj.keys();
    // Newest version first in the viewer.
    std::sort(versions.begin(), versions.end(), [](const QString &a, const QString &b) {
        const auto ap = a.split('.', Qt::SkipEmptyParts);
        const auto bp = b.split('.', Qt::SkipEmptyParts);
        for (int i = 0; i < qMax(ap.size(), bp.size()); ++i) {
            const int av = (i < ap.size()) ? ap[i].toInt() : 0;
            const int bv = (i < bp.size()) ? bp[i].toInt() : 0;
            if (av != bv) return av > bv;
        }
        return a > b;
    });

    QList<ChangelogEntry> result;
    result.reserve(versions.size());
    for (const QString &ver : versions) {
        ChangelogEntry entry;
        entry.version = ver;
        for (const QJsonValue &v : obj[ver].toArray())
            entry.changes << v.toString();
        result.append(std::move(entry));
    }
    return result;
}

QString NexusClient::NexusError::toString() const
{
    switch (kind) {
    case Kind::InvalidJson:  return QStringLiteral("InvalidJson");
    case Kind::WrongShape:   return QStringLiteral("WrongShape");
    case Kind::MissingField: return QStringLiteral("MissingField(%1)").arg(detail);
    case Kind::EmptyPayload: return QStringLiteral("EmptyPayload");
    }
    return QStringLiteral("Unknown");
}

std::expected<NexusClient::ModInfo, NexusClient::NexusError>
NexusClient::parseModInfo(const QByteArray &json)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || doc.isNull())
        return std::unexpected(NexusError{NexusError::Kind::InvalidJson, {}});
    if (!doc.isObject())
        return std::unexpected(NexusError{NexusError::Kind::WrongShape, {}});

    const QJsonObject obj = doc.object();
    ModInfo info;
    info.name             = obj["name"].toString().trimmed();
    info.description      = obj["description"].toString();
    info.updatedTimestamp = obj["updated_timestamp"].toInteger();
    info.gameIdNumeric    = obj["game_id"].toInt();
    return info;
}

std::expected<NexusClient::ValidatedUser, NexusClient::NexusError>
NexusClient::parseValidateUser(const QByteArray &json)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || doc.isNull())
        return std::unexpected(NexusError{NexusError::Kind::InvalidJson, {}});
    if (!doc.isObject())
        return std::unexpected(NexusError{NexusError::Kind::WrongShape, {}});

    const QJsonObject obj = doc.object();
    if (!obj.contains("user_id"))
        return std::unexpected(NexusError{NexusError::Kind::MissingField,
                                          QStringLiteral("user_id")});

    ValidatedUser u;
    u.userId      = obj["user_id"].toVariant().toLongLong();
    u.name        = obj["name"].toString().trimmed();
    u.email       = obj["email"].toString();
    u.isPremium   = obj["is_premium"].toBool();
    u.isSupporter = obj["is_supporter"].toBool();
    return u;
}

std::expected<QList<NexusClient::FileEntry>, NexusClient::NexusError>
NexusClient::parseFilesList(const QByteArray &json)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || doc.isNull())
        return std::unexpected(NexusError{NexusError::Kind::InvalidJson, {}});
    if (!doc.isObject())
        return std::unexpected(NexusError{NexusError::Kind::WrongShape, {}});

    const QJsonValue filesVal = doc.object().value("files");
    if (!filesVal.isArray())
        return std::unexpected(NexusError{NexusError::Kind::MissingField,
                                          QStringLiteral("files")});

    const QJsonArray arr = filesVal.toArray();
    QList<FileEntry> out;
    out.reserve(arr.size());
    for (const auto &v : arr) {
        const QJsonObject o = v.toObject();
        FileEntry f;
        // Nexus file ids are nearing INT_MAX, and QJsonValue holds a
        // double: taken through toInt() a large one silently clamps.
        f.fileId    = qint64(o["file_id"].toDouble());
        f.name      = o["name"].toString();
        f.fileName  = o["file_name"].toString();
        f.version   = o["version"].toString();
        f.category  = o["category_name"].toString();
        f.md5       = o["md5"].toString().trimmed().toLower();
        f.sizeBytes = o["size_in_bytes"].toVariant().toLongLong();
        f.sizeKb    = o["size_kb"].toDouble();
        // Both optional in practice - an author who never filled in a file
        // description, or a page with no primary marked - so absence is read
        // as "nothing to say", never as a value.
        f.description = o["description"].toString();
        f.isPrimary   = o["is_primary"].toBool();
        out.append(f);
    }

    // Nexus leaves superseded uploads in the "files" array: re-uploading
    // without archiving the old file gives two same-version entries in the
    // same category (mod 58624 had two "MAIN" v11 files from a 5s double
    // upload), which the picker can't tell apart (name/version/category/size
    // only). "file_updates" records each old->new step; drop any file whose
    // chain leads forward to a newer upload still present, leaving only the
    // current upload per lineage. Order preserved. Missing/non-array
    // file_updates leaves the list alone.
    const QJsonValue updatesVal = doc.object().value("file_updates");
    if (updatesVal.isArray() && !out.isEmpty()) {
        QSet<qint64> present;
        present.reserve(out.size());
        for (const auto &f : out) present.insert(f.fileId);

        QHash<qint64, qint64> nextOf;  // old_file_id -> new_file_id
        for (const auto &uv : updatesVal.toArray()) {
            const QJsonObject u = uv.toObject();
            const qint64 oldId = qint64(u["old_file_id"].toDouble());
            const qint64 newId = qint64(u["new_file_id"].toDouble());
            if (oldId != 0 && newId != 0) nextOf.insert(oldId, newId);
        }

        // Superseded = the forward chain reaches some other still-present
        // file. Walk transitively (not one hop) so a deleted intermediate
        // upload still works; the seen-set guards against cyclic chains.
        QSet<qint64> superseded;
        for (const auto &f : out) {
            qint64 cur = f.fileId;
            QSet<qint64> seen;
            while (nextOf.contains(cur) && !seen.contains(cur)) {
                seen.insert(cur);
                cur = nextOf.value(cur);
                if (cur != f.fileId && present.contains(cur)) {
                    superseded.insert(f.fileId);
                    break;
                }
            }
        }

        if (!superseded.isEmpty()) {
            QList<FileEntry> current;
            current.reserve(out.size());
            for (auto &f : out)
                if (!superseded.contains(f.fileId)) current.append(std::move(f));
            out = std::move(current);
        }

        // Keep what the chain says, not only what it drops: each old id goes
        // to the last still-listed file its chain reaches, so an update knows
        // which file is the new copy of the one installed even after the old
        // one left the page. The last listed node, not the first: a listed
        // intermediate is itself superseded and was dropped above.
        QHash<qint64, int> keptAt;
        for (int i = 0; i < out.size(); ++i) keptAt.insert(out[i].fileId, i);
        for (auto it = nextOf.cbegin(); it != nextOf.cend(); ++it) {
            qint64 cur = it.key();
            qint64 head = 0;
            QSet<qint64> seen{cur};
            while (nextOf.contains(cur)) {
                cur = nextOf.value(cur);
                if (seen.contains(cur)) break;          // a cycle
                seen.insert(cur);
                if (present.contains(cur)) head = cur;
            }
            if (head != 0 && keptAt.contains(head))
                out[keptAt.value(head)].replaces.append(it.key());
        }
        for (FileEntry &f : out) std::sort(f.replaces.begin(), f.replaces.end());
    }

    return out;
}

std::expected<QString, NexusClient::NexusError>
NexusClient::parseDownloadUri(const QByteArray &json)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || doc.isNull())
        return std::unexpected(NexusError{NexusError::Kind::InvalidJson, {}});
    if (!doc.isArray())
        return std::unexpected(NexusError{NexusError::Kind::WrongShape, {}});

    const QJsonArray arr = doc.array();
    if (arr.isEmpty())
        return std::unexpected(NexusError{NexusError::Kind::EmptyPayload, {}});

    const QString uri = arr.first().toObject()["URI"].toString();
    if (uri.isEmpty())
        return std::unexpected(NexusError{NexusError::Kind::MissingField,
                                          QStringLiteral("URI")});

    return uri;
}
