#include "tool_fetch.h"

#include "logging.h"
#include "subprocess.h"
#include "user_state_paths.h"

#include <QCryptographicHash>
#include <QDir>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QProcess>
#include <QSaveFile>
#include <QUrl>

#include <functional>
#include <memory>

namespace tool_fetch {

const Release &xEdit404()
{
    static const Release r{
        QStringLiteral("xedit-4.0.4"),
        QStringLiteral("xEdit.4.0.4.7z"),
        QStringLiteral("https://github.com/TES5Edit/TES5Edit/releases/download/"
                       "xedit-4.0.4/xEdit.4.0.4.7z"),
        14994346,
        QStringLiteral(
            "92481f53921ae58c9bea4eefa6e75869ce68215f3c78be22bd505db26f545ea0"),
        QStringLiteral("xEdit 4.0.4"),
    };
    return r;
}

QString defaultToolsRoot()
{
    return resolveUserStatePath(QStringLiteral("tools"));
}

void download(QNetworkAccessManager &nam, const Release &release, const QString &destFile,
              QObject *context, std::function<void(qint64, qint64)> progress,
              std::function<void(bool, const QString &)> done)
{
    QDir().mkpath(QFileInfo(destFile).path());
    auto file = std::make_shared<QSaveFile>(destFile);
    auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    if (!file->open(QIODevice::WriteOnly)) {
        if (done) done(false, QStringLiteral("cannot write %1").arg(destFile));
        return;
    }
    QNetworkRequest request{QUrl(release.url)};
    // GitHub answers a release asset with a redirect to its object store.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60000);
    QNetworkReply *reply = nam.get(request);
    qCInfo(logging::lcTools) << "tools: downloading" << release.assetName << "to"
                             << destFile;

    const auto take = [reply, file, hash] {
        const QByteArray chunk = reply->readAll();
        file->write(chunk);
        hash->addData(chunk);
    };
    QObject::connect(reply, &QNetworkReply::readyRead, context, take);
    if (progress)
        QObject::connect(
            reply, &QNetworkReply::downloadProgress, context,
            [progress](qint64 received, qint64 total) { progress(received, total); });
    QObject::connect(
        reply, &QNetworkReply::finished, context,
        [reply, file, hash, take, release, done, destFile] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                file->cancelWriting();
                qCWarning(logging::lcTools)
                    << "tools: download failed:" << reply->errorString();
                if (done) done(false, reply->errorString());
                return;
            }
            take();
            if (release.size > 0 && file->size() != release.size) {
                const QString why = QStringLiteral("%1 bytes, expected %2")
                                        .arg(file->size())
                                        .arg(release.size);
                file->cancelWriting();
                qCWarning(logging::lcTools) << "tools: download size mismatch:" << why;
                if (done) done(false, why);
                return;
            }
            if (!release.sha256.isEmpty()) {
                const QString got = QString::fromLatin1(hash->result().toHex());
                if (got.compare(release.sha256, Qt::CaseInsensitive) != 0) {
                    file->cancelWriting();
                    qCWarning(logging::lcTools)
                        << "tools: download hash mismatch:" << got;
                    if (done)
                        done(false, QStringLiteral("SHA-256 %1, expected %2")
                                        .arg(got, release.sha256));
                    return;
                }
            }
            if (!file->commit()) {
                if (done) done(false, QStringLiteral("cannot write %1").arg(destFile));
                return;
            }
            qCInfo(logging::lcTools) << "tools: downloaded" << destFile;
            if (done) done(true, QString());
        });
}

bool extract7z(const QString &archive, const QString &destDir, QString *error)
{
    QDir().mkpath(destDir);
    QProcess p;
    p.setProgram(QStringLiteral("7z"));
    p.setArguments({QStringLiteral("x"), archive, QStringLiteral("-o") + destDir,
                    QStringLiteral("-y")});
    p.setProcessChannelMode(QProcess::MergedChannels);
    subprocess::applyEnv(p);
    p.start();
    if (!p.waitForStarted(5000)) {
        if (error) *error = QStringLiteral("7z is not installed");
        return false;
    }
    if (!p.waitForFinished(600000)) {
        p.kill();
        if (error) *error = QStringLiteral("7z did not finish");
        return false;
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        if (error) {
            const QString tail =
                QString::fromUtf8(p.readAllStandardOutput()).trimmed().right(400);
            *error = QStringLiteral("7z exited with %1: %2").arg(p.exitCode()).arg(tail);
        }
        return false;
    }
    return true;
}

} // namespace tool_fetch
