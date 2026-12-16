#include "plugin_deleted.h"

#include "plugin_bytes.h"

#include <QByteArray>
#include <QFile>
#include <QList>

namespace plugin_deleted {

using namespace plugin_bytes;

Report scanBytes(const char *data, qint64 size)
{
    Report out;
    if (!data || size < kHeader) return out;
    if (qstrncmp(data, "TES4", 4) != 0) return out; // TES3 has no FormIDs, no flags here

    // Skip the TES4 header record itself: its flags describe the file.
    const quint32 headerDataSize = le32(data + 4);

    // Iterative walk with an explicit stack of group extents, as the other
    // readers do, so a deeply nested worldspace cannot recurse.
    QList<qint64> ends;
    qint64        off  = qint64(kHeader) + qint64(headerDataSize);
    qint64        stop = size;

    while (off + kHeader <= stop) {
        const char   *hdr     = data + off;
        const quint32 recSize = le32(hdr + 4);

        if (qstrncmp(hdr, "GRUP", 4) == 0) {
            if (recSize < quint32(kHeader)) break; // malformed
            ends.append(stop);
            stop = qMin(off + qint64(recSize), stop);
            off += kHeader;
        } else {
            const quint32 flags = le32(hdr + 8);
            if (flags & kFlagDeleted) {
                if (qstrncmp(hdr, "REFR", 4) == 0) {
                    ++out.deletedRefs;
                    if (out.sample.size() < kSampleMax) out.sample.append(le32(hdr + 12));
                } else {
                    ++out.deletedOther;
                }
            }
            off += qint64(kHeader) + qint64(recSize);
        }

        while (off >= stop && !ends.isEmpty()) stop = ends.takeLast();
    }

    out.valid = true;
    return out;
}

Report scan(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const qint64 fileEnd = f.size();
    if (fileEnd < kHeader) return {};

    // Mapped, so the kernel reads it sequentially; released by ~QFile.
    const uchar *mapped = f.map(0, fileEnd);
    if (mapped) return scanBytes(reinterpret_cast<const char *>(mapped), fileEnd);

    const QByteArray copy = f.readAll();
    if (copy.size() != fileEnd) return {};
    return scanBytes(copy.constData(), copy.size());
}

} // namespace plugin_deleted
