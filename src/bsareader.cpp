#include "bsareader.h"

#include <QByteArray>
#include <QDataStream>
#include <QFile>
#include <QList>

#include <utility>   // std::as_const

namespace bsa {

// TES3 BSA layout, all little-endian. We only want filenames, so everything
// past the name block is skipped.
//   [ 0 ..  4)  version = 0x00000100
//   [ 4 ..  8)  hashOffset, relative to end of the 12-byte header (hash table
//               starts at absolute 12+hashOffset)
//   [ 8 .. 12)  fileCount (N)
//   [12 .. 12+8N)   file size/offset records (unused)
//   [12+8N .. 12+12N)   name offsets (uint32 into the name block)
//   [12+12N .. 12+hashOffset)   packed null-terminated filenames
//   [12+hashOffset .. +8N)   8-byte hashes (ignored)
//   [ file data ... ]

QStringList listTes3BsaFiles(const QString &bsaPath)
{
    QFile f(bsaPath);
    if (!f.open(QIODevice::ReadOnly)) return {};
    if (f.size() < 12) return {};

    QDataStream ds(&f);
    ds.setByteOrder(QDataStream::LittleEndian);

    quint32 version = 0, hashOffset = 0, fileCount = 0;
    ds >> version >> hashOffset >> fileCount;
    if (ds.status() != QDataStream::Ok) return {};

    if (version != 0x100) return {};           // not a TES3 BSA
    if (fileCount == 0)   return {};
    if (fileCount > 1'000'000) return {};      // reject absurd counts

    // Name block runs from end of the name-offset array to the hash table.
    const quint64 nameBlockStart = 12ULL + quint64(fileCount) * 12ULL;
    const quint64 nameBlockEnd   = 12ULL + quint64(hashOffset);
    if (nameBlockEnd <= nameBlockStart) return {};
    const quint64 nameBlockSize = nameBlockEnd - nameBlockStart;
    if (nameBlockSize > (50ULL << 20)) return {}; // 50 MB sanity cap

    // Skip the 8N-byte file-record array, read name offsets.
    if (!f.seek(12ULL + quint64(fileCount) * 8ULL)) return {};

    QList<quint32> nameOffsets;
    nameOffsets.resize(int(fileCount));
    for (quint32 i = 0; i < fileCount; ++i) {
        ds >> nameOffsets[int(i)];
        if (ds.status() != QDataStream::Ok) return {};
    }

    if (!f.seek(nameBlockStart)) return {};
    const QByteArray names = f.read(qint64(nameBlockSize));
    if (quint64(names.size()) != nameBlockSize) return {};

    QStringList out;
    out.reserve(int(fileCount));
    const char *base   = names.constData();
    const char *maxEnd = base + names.size();
    for (quint32 i = 0; i < fileCount; ++i) {
        const quint32 off = nameOffsets[int(i)];
        if (off >= quint64(names.size())) return {};

        // Null-terminated; find the terminator without running past the block.
        const char *p = base + off;
        const char *e = p;
        while (e < maxEnd && *e) ++e;
        if (e == maxEnd) return {};           // unterminated -> malformed

        // Forward-slash + lowercase to match conflict-map keys.
        QString name = QString::fromLatin1(p, int(e - p));
        name.replace('\\', '/');
        out << name.toLower();
    }
    return out;
}

// -- TES4 and later -----------------------------------------------------
//
// "BSA\0" archives: Oblivion (103), Fallout 3 / New Vegas / Skyrim (104) and
// Skyrim Special Edition (105). All little-endian. The names live in three
// places and the shape of two of them changes with the version, which is the
// whole of the difficulty.
//
//   header, 36 bytes
//     [ 0 ..  4)  "BSA\0"
//     [ 4 ..  8)  version
//     [ 8 .. 12)  offset of the folder records (36 in every file written)
//     [12 .. 16)  archive flags
//     [16 .. 20)  folderCount
//     [20 .. 24)  fileCount
//     [24 .. 28)  totalFolderNameLength
//     [28 .. 32)  totalFileNameLength
//     [32 .. 36)  file flags
//
//   folder records, folderCount of them
//     103/104: u64 hash, u32 count, u32 offset            (16 bytes)
//     105:     u64 hash, u32 count, u32 padding, u64 offset (24 bytes)
//
//   folder blocks, one per folder, in order
//     a bzstring folder name when flag 0x1 is set: one length byte, then
//     that many bytes INCLUDING the terminating null
//     then `count` file records of u64 hash, u32 size, u32 offset
//
//   the file-name block, totalFileNameLength bytes of null-terminated names
//   in the same order as the file records, when flag 0x2 is set
//
// The folder record's `offset` counts from the start of the file but has
// totalFileNameLength added to it, which is a quirk of the format and not a
// mistake here. It is not needed: the blocks follow one another in order, so
// reading them in sequence is enough, and doing it that way means a file
// with a wrong offset still lists.
namespace {

constexpr quint32 kHasFolderNames = 0x1;
constexpr quint32 kHasFileNames   = 0x2;

QStringList listTes4BsaFiles(QFile &f)
{
    QDataStream ds(&f);
    ds.setByteOrder(QDataStream::LittleEndian);
    if (!f.seek(4)) return {};

    quint32 version = 0, folderOffset = 0, flags = 0, folderCount = 0, fileCount = 0,
            totalFolderNameLength = 0, totalFileNameLength = 0, fileFlags = 0;
    ds >> version >> folderOffset >> flags >> folderCount >> fileCount
        >> totalFolderNameLength >> totalFileNameLength >> fileFlags;
    if (ds.status() != QDataStream::Ok) return {};

    if (version != 103 && version != 104 && version != 105) return {};
    if (folderCount == 0 || fileCount == 0) return {};
    if (folderCount > 1'000'000 || fileCount > 5'000'000) return {};
    // Names are all this reads. An archive that carries none is not
    // something to guess at.
    if (!(flags & kHasFileNames)) return {};
    if (totalFileNameLength == 0 || totalFileNameLength > (50U << 20)) return {};
    if (folderOffset < 36 || folderOffset > quint32(f.size())) return {};

    // How many files each folder holds, and what the folder is called. The
    // counts are in the folder records; the names are in the blocks after
    // them, so both passes are needed before a single name can be formed.
    QList<quint32> counts;
    counts.reserve(int(folderCount));
    if (!f.seek(folderOffset)) return {};
    const int recordSize = (version == 105) ? 24 : 16;
    for (quint32 i = 0; i < folderCount; ++i) {
        quint64 hash = 0;
        quint32 count = 0;
        ds >> hash >> count;
        if (ds.status() != QDataStream::Ok) return {};
        if (count > fileCount) return {};
        counts << count;
        if (!f.seek(f.pos() + (recordSize - 12))) return {};   // skip the offset
    }

    quint64 seen = 0;
    for (quint32 c : std::as_const(counts)) seen += c;
    if (seen != fileCount) return {};   // the two halves disagree: malformed

    QStringList folders;
    folders.reserve(int(folderCount));
    for (quint32 i = 0; i < folderCount; ++i) {
        QString folder;
        if (flags & kHasFolderNames) {
            quint8 len = 0;
            ds >> len;
            if (ds.status() != QDataStream::Ok || len == 0) return {};
            const QByteArray raw = f.read(len);     // includes the null
            if (raw.size() != int(len)) return {};
            folder = QString::fromLatin1(raw.constData(),
                                         int(qstrnlen(raw.constData(), raw.size())));
        }
        folders << folder;
        // The file records themselves carry only hashes, sizes and offsets.
        if (!f.seek(f.pos() + qint64(counts[int(i)]) * 16)) return {};
    }

    const QByteArray names = f.read(qint64(totalFileNameLength));
    if (names.size() != int(totalFileNameLength)) return {};

    QStringList out;
    out.reserve(int(fileCount));
    int at = 0;
    for (quint32 i = 0; i < folderCount; ++i) {
        for (quint32 n = 0; n < counts[int(i)]; ++n) {
            if (at >= names.size()) return {};
            const int end = names.indexOf('\0', at);
            if (end < 0) return {};                 // unterminated: malformed
            QString name = QString::fromLatin1(names.constData() + at, end - at);
            at = end + 1;
            if (name.isEmpty()) continue;
            QString full = folders[int(i)];
            if (!full.isEmpty()) full += QLatin1Char('\\');
            full += name;
            full.replace('\\', '/');
            out << full.toLower();
        }
    }
    return out;
}

} // namespace

QStringList listBsaFiles(const QString &bsaPath)
{
    QFile f(bsaPath);
    if (!f.open(QIODevice::ReadOnly)) return {};
    if (f.size() < 36) return {};

    const QByteArray magic = f.read(4);
    if (magic.size() != 4) return {};
    if (magic == QByteArrayLiteral("BSA\0")) return listTes4BsaFiles(f);
    // TES3 opens with its version rather than a tag: 0x00000100, little-endian.
    if (magic == QByteArray("\x00\x01\x00\x00", 4)) {
        f.close();
        return listTes3BsaFiles(bsaPath);
    }
    return {};   // "BTDX" (a Fallout 4 .ba2) and anything else
}

} // namespace bsa
