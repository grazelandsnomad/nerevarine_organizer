#include "plugin_deleted.h"

#include "plugin_bytes.h"
#include "plugin_records.h"

#include <QByteArray>
#include <QFile>
#include <QList>

namespace plugin_deleted {

using namespace plugin_bytes;

namespace {

// GRUP types: 1 is a worldspace's children, so anything under one is exterior.
constexpr quint32 kGroupWorldChildren = 1;

} // namespace

Report scanBytes(const char *data, qint64 size, const QString &baseMaster)
{
    Report out;
    if (!data || size < kHeader) return out;
    if (qstrncmp(data, "TES4", 4) != 0) return out; // TES3 has no FormIDs, no flags here

    // The TES4 header record: its flags describe the file, its MAST fields
    // name the masters the FormIDs index.
    const quint32 headerDataSize = le32(data + 4);
    if (qint64(kHeader) + qint64(headerDataSize) <= size)
        out.masters = plugin_records::headerMasters(
            QByteArray::fromRawData(data + kHeader, int(headerDataSize)));
    const quint32 ownIndex = quint32(out.masters.size());
    // Which FormID indexes name the base master: all masters when none was given.
    QList<bool> isBase;
    for (const QString &master : out.masters)
        isBase << (baseMaster.isEmpty() ||
                   master.compare(baseMaster, Qt::CaseInsensitive) == 0);

    // Iterative walk with an explicit stack of group extents, as the other
    // readers do, so a deeply nested worldspace cannot recurse. Alongside the
    // extents, how many of the open groups are a worldspace's children: a
    // record is exterior while that is above zero.
    QList<qint64>  ends;
    QList<quint32> types;
    int            worldDepth = 0;
    qint64         off        = qint64(kHeader) + qint64(headerDataSize);
    qint64         stop       = size;

    while (off + kHeader <= stop) {
        const char   *hdr     = data + off;
        const quint32 recSize = le32(hdr + 4);

        if (qstrncmp(hdr, "GRUP", 4) == 0) {
            if (recSize < quint32(kHeader)) break; // malformed
            const quint32 type = le32(hdr + 12);
            ends.append(stop);
            types.append(type);
            if (type == kGroupWorldChildren) ++worldDepth;
            stop = qMin(off + qint64(recSize), stop);
            off += kHeader;
        } else {
            const quint32 flags = le32(hdr + 8);
            if (flags & kFlagDeleted) {
                if (qstrncmp(hdr, "REFR", 4) == 0) {
                    ++out.deletedRefs;
                    const quint32 id  = le32(hdr + 12);
                    const quint32 idx = id >> 24;
                    if (worldDepth > 0 && idx < ownIndex && isBase.at(int(idx))) {
                        ++out.halting;
                        if (out.sample.size() < kSampleMax) out.sample.append(id);
                    }
                } else {
                    ++out.deletedOther;
                }
            }
            off += qint64(kHeader) + qint64(recSize);
        }

        while (off >= stop && !ends.isEmpty()) {
            stop = ends.takeLast();
            if (types.takeLast() == kGroupWorldChildren) --worldDepth;
        }
    }

    out.valid = true;
    return out;
}

Report scan(const QString &path, const QString &baseMaster)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const qint64 fileEnd = f.size();
    if (fileEnd < kHeader) return {};

    // Mapped, so the kernel reads it sequentially; released by ~QFile.
    const uchar *mapped = f.map(0, fileEnd);
    if (mapped)
        return scanBytes(reinterpret_cast<const char *>(mapped), fileEnd, baseMaster);

    const QByteArray copy = f.readAll();
    if (copy.size() != fileEnd) return {};
    return scanBytes(copy.constData(), copy.size(), baseMaster);
}

} // namespace plugin_deleted
