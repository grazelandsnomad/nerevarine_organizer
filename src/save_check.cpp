#include "save_check.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

namespace save_check {

namespace {

// Every read goes through here. These are the player's own files but they are
// also 24 MB of someone else's format, and a truncated one has to be an answer
// rather than a fault.
struct Reader {
    const QByteArray &b;
    qsizetype at = 0;
    bool ok = true;

    bool have(qsizetype n) const { return ok && at >= 0 && at + n <= b.size(); }

    quint8 u8()
    {
        if (!have(1)) { ok = false; return 0; }
        return quint8(b.at(at++));
    }
    quint16 u16()
    {
        if (!have(2)) { ok = false; return 0; }
        const auto *p = reinterpret_cast<const quint8 *>(b.constData()) + at;
        at += 2;
        return quint16(p[0] | (p[1] << 8));
    }
    quint32 u32()
    {
        if (!have(4)) { ok = false; return 0; }
        const auto *p = reinterpret_cast<const quint8 *>(b.constData()) + at;
        at += 4;
        return quint32(p[0]) | (quint32(p[1]) << 8)
             | (quint32(p[2]) << 16) | (quint32(p[3]) << 24);
    }
    // A length-prefixed string, as the format writes every name.
    QString wstr()
    {
        const quint16 n = u16();
        if (!have(n)) { ok = false; return {}; }
        const QString s = QString::fromLatin1(b.constData() + at, n);
        at += n;
        return s;
    }
    void skip(qsizetype n)
    {
        if (!have(n)) { ok = false; return; }
        at += n;
    }
};

// A save is at most this many plugins: 255 full plus 4096 light is the
// engine's own ceiling. A header that claims more has been misread, and
// trusting it would allocate on a number out of a corrupt file.
constexpr int kMaxFull  = 255;
constexpr int kMaxLight = 4096;

// Enough of the body to hold the plugin table. 255 + 4096 names at the
// format's maximum length could not reach this, and the rest of a save - the
// change forms, the globals, the player - is never looked at.
constexpr int kBodyNeeded = 1 << 20;

} // namespace

QStringList implicitMasters()
{
    return { QStringLiteral("Skyrim.esm"),     QStringLiteral("Update.esm"),
             QStringLiteral("Dawnguard.esm"),  QStringLiteral("HearthFires.esm"),
             QStringLiteral("Dragonborn.esm") };
}

QByteArray lz4Decode(const QByteArray &src, int want)
{
    QByteArray out;
    out.reserve(qMin(want, 1 << 20));
    qsizetype i = 0;
    const auto *s = reinterpret_cast<const quint8 *>(src.constData());

    while (i < src.size() && out.size() < want) {
        const quint8 token = s[i++];

        // Literals: a run copied straight out of the stream. A length of 15
        // in the token means "and keep adding until a byte is not 255".
        qsizetype lit = token >> 4;
        if (lit == 15) {
            while (i < src.size()) {
                const quint8 x = s[i++];
                lit += x;
                if (x != 255) break;
            }
        }
        if (i + lit > src.size()) {       // truncated: take what there is
            out.append(src.mid(i));
            break;
        }
        out.append(src.mid(i, lit));
        i += lit;

        // The last sequence of a block is literals only, with no match after.
        if (i + 2 > src.size()) break;

        const qsizetype off = qsizetype(s[i]) | (qsizetype(s[i + 1]) << 8);
        i += 2;
        qsizetype match = (token & 0xf) + 4;
        if ((token & 0xf) == 15) {
            while (i < src.size()) {
                const quint8 x = s[i++];
                match += x;
                if (x != 255) break;
            }
        }
        if (off == 0 || off > out.size()) break;   // nothing to copy from

        // Byte at a time, deliberately. The match may start less than `match`
        // bytes from the end, so it reads bytes this very loop is writing -
        // that overlap is how LZ4 spells a run, and a block copy would get a
        // different answer.
        qsizetype from = out.size() - off;
        for (qsizetype k = 0; k < match; ++k)
            out.append(out.at(from + k));
    }
    return out;
}

Save read(const QByteArray &image, const QString &fileName)
{
    Save save;
    save.file = fileName;

    static const QByteArray kMagic = QByteArrayLiteral("TESV_SAVEGAME");
    if (!image.startsWith(kMagic)) return save;

    Reader r{ image, kMagic.size() };
    const quint32 headerSize = r.u32();
    const qsizetype headerAt = r.at;

    r.skip(4);                      // version
    r.skip(4);                      // saveNumber
    save.character = r.wstr();
    save.level     = int(r.u32());
    save.location  = r.wstr();
    r.wstr();                       // in-game date, "017.22.44" - not a date
    r.wstr();                       // player race editor id
    r.skip(2);                      // sex
    r.skip(4 + 4 + 8);              // curExp, lvlUpExp, filetime
    const quint32 shotW = r.u32();
    const quint32 shotH = r.u32();
    const quint16 comp  = r.u16();
    if (!r.ok) return save;

    // The screenshot's size is a product of two numbers out of the file, so it
    // is checked rather than trusted: 4 GB of "screenshot" is a misread header.
    const qsizetype shot = qsizetype(shotW) * qsizetype(shotH) * 4;
    if (shotW > 4096 || shotH > 4096 || shot < 0) return save;

    r.at = headerAt + qsizetype(headerSize) + shot;
    if (!r.have(0)) return save;

    QByteArray body;
    switch (Compression(comp)) {
    case Compression::None:
        body = image.mid(r.at, kBodyNeeded);
        break;
    case Compression::Lz4: {
        r.skip(4);                  // uncompressed length, not needed
        const quint32 packed = r.u32();
        if (!r.ok) return save;
        body = lz4Decode(image.mid(r.at, qsizetype(packed)), kBodyNeeded);
        break;
    }
    case Compression::Zlib:
    default:
        // Skyrim SE writes 2, and 0 for an uncompressed save. Rather than
        // half-support a form this has never been handed, say so by coming
        // back invalid - the caller then stays quiet instead of reporting a
        // plugin list that was never read.
        return save;
    }

    Reader rb{ body, 0 };
    rb.u8();                        // form version
    rb.u32();                       // plugin info size, which the counts give
    const int full = int(rb.u8());
    if (!rb.ok || full > kMaxFull) return save;
    for (int i = 0; i < full && rb.ok; ++i) save.plugins << rb.wstr();

    // Light plugins are a separate, later table; a save from before they
    // existed simply ends here, which the reader notices as running out.
    const qsizetype beforeLight = rb.at;
    const int light = int(rb.u16());
    if (rb.ok && light <= kMaxLight) {
        for (int i = 0; i < light && rb.ok; ++i) save.plugins << rb.wstr();
    } else {
        rb.at = beforeLight;        // no light table: the full list stands
        rb.ok = true;
    }
    if (save.plugins.isEmpty()) return save;

    save.valid = true;
    return save;
}

Save readNewest(const QString &savesDir)
{
    const QDir dir(savesDir);
    if (!dir.exists()) return {};

    // By the file's own time rather than by the save number in its name: a
    // restored backup, a copied profile and a save made after a rollback all
    // break the numbering, and "Continue" goes by time too.
    const QFileInfoList saves = dir.entryInfoList(
        { QStringLiteral("*.ess") }, QDir::Files, QDir::Time);
    if (saves.isEmpty()) return {};

    const QFileInfo &newest = saves.first();
    QFile f(newest.absoluteFilePath());
    if (!f.open(QIODevice::ReadOnly)) return {};

    // Only the front of the file: the header, the screenshot and the start of
    // the body. A full read would pull 7 MB off the disk on every launch to
    // look at the first few hundred bytes of it.
    const QByteArray front = f.read(8 * 1024 * 1024);
    Save save = read(front, newest.fileName());
    save.saved = newest.lastModified();
    return save;
}

QStringList creationClubPlugins(const QString &gameRoot)
{
    QStringList out;
    const QDir root(gameRoot);
    // By pattern rather than by name: Skyrim.ccc here, Fallout4.ccc there,
    // and a game that has none simply yields nothing.
    for (const QString &name : root.entryList({ QStringLiteral("*.ccc") },
                                              QDir::Files, QDir::Name)) {
        QFile f(root.filePath(name));
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
        while (!f.atEnd()) {
            // The file is CRLF, as the game writes it; trimmed() takes the
            // carriage return off with the rest of the whitespace.
            const QString line = QString::fromLatin1(f.readLine()).trimmed();
            if (!line.isEmpty() && !line.startsWith(QLatin1Char('#')))
                out << line;
        }
    }
    return out;
}

QStringList activePlugins(const QString &pluginsTxtPath)
{
    QStringList out;
    QFile f(pluginsTxtPath);
    if (pluginsTxtPath.isEmpty() || !f.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    while (!f.atEnd()) {
        QString line = QString::fromUtf8(f.readLine()).trimmed();
        // "*Mod.esp" is active, "Mod.esp" is listed but off. Both are taken:
        // this answers "could the save find it", and an inactive plugin is
        // the user's switch to flip, not a mod that has gone missing.
        if (line.startsWith(QLatin1Char('*'))) line = line.mid(1).trimmed();
        if (!line.isEmpty() && !line.startsWith(QLatin1Char('#'))) out << line;
    }
    return out;
}

Findings evaluate(const Save &save, const QStringList &loadOrder)
{
    Findings out;
    out.save   = save;
    out.needed = int(save.plugins.size());
    if (!save.valid) return out;

    QSet<QString> have;
    have.reserve(loadOrder.size() + 8);
    for (const QString &p : loadOrder) have.insert(p.toCaseFolded());
    for (const QString &m : implicitMasters()) have.insert(m.toCaseFolded());

    for (const QString &p : save.plugins)
        if (!have.contains(p.toCaseFolded())) out.missing << p;

    return out;
}

} // namespace save_check
