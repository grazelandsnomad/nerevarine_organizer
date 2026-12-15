#include "download_integrity.h"

#include "archive_magic.h"
#include "subprocess.h"

#include <QFile>
#include <QStringList>

namespace download_integrity {

QString quickProblem(const QString &contentType, const QByteArray &header,
                     qint64 size)
{
    const QString ct = contentType.toLower();
    const bool errorBody =
        ct.contains(QStringLiteral("text/html")) ||
        ct.contains(QStringLiteral("application/json")) ||
        ct.contains(QStringLiteral("application/xml")) ||
        ct.contains(QStringLiteral("text/xml")) ||
        header.startsWith("<!") || header.startsWith("<htm") ||
        header.startsWith("<HTM") || header.startsWith("<?xml") ||
        header.startsWith("{\"") || header.startsWith("[{");
    if (errorBody)
        return QStringLiteral("error-body type=%1").arg(contentType);
    if (size < 64)
        return QStringLiteral("too-small bytes=%1").arg(size);
    return {};
}

bool needsStructuralTest(const QString &expectedMd5, qint64 expectedSize,
                         const QByteArray &header)
{
    return expectedMd5.trimmed().isEmpty() && expectedSize <= 0
        && archive_magic::looksLikeArchive(header);
}

QString structuralProblem(const QString &path)
{
    const int code = subprocess::execute(QStringLiteral("7z"),
                                         {QStringLiteral("t"), path});
    // Only a positive exit means 7z opened it and it is broken. -1 is
    // "couldn't launch / timed out" (7z may not be installed; .zip uses
    // unzip). Don't condemn a download we just can't verify.
    if (code > 0)
        return QStringLiteral("7z-test-failed exit=%1").arg(code);
    return {};
}

StructuralResult testArchiveStructure(const QString &path)
{
    QByteArray header;
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return StructuralResult::Unavailable;
        header = f.read(16);
    }
    const archive_magic::Format fmt = archive_magic::sniff(header);
    if (fmt == archive_magic::Format::Unknown)
        return StructuralResult::Unavailable;

    constexpr int kTimeoutMs = 60000;
    int code = -1;
    if (fmt == archive_magic::Format::Rar) {
        code = subprocess::execute(QStringLiteral("unrar"),
                                   {QStringLiteral("t"), QStringLiteral("-idq"), path},
                                   kTimeoutMs);
        if (code < 0) {
            code = subprocess::execute(QStringLiteral("7z"),
                                       {QStringLiteral("t"), path},
                                       kTimeoutMs);
        }
    } else {
        code = subprocess::execute(QStringLiteral("7z"),
                                   {QStringLiteral("t"), path},
                                   kTimeoutMs);
        if (code < 0 && fmt == archive_magic::Format::Zip) {
            code = subprocess::execute(QStringLiteral("unzip"),
                                       {QStringLiteral("-tq"), path},
                                       kTimeoutMs);
        }
    }

    if (code == 0) return StructuralResult::Valid;
    if (code > 0)  return StructuralResult::Corrupt;
    return StructuralResult::Unavailable;
}

} // namespace download_integrity
