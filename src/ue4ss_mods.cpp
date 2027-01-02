#include "ue4ss_mods.h"

#include "bethesda_deploy.h"
#include "caseless_fs.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>

#include <utility>

namespace ue4ss {

const char *const kModsTxtName = "mods.txt";

QList<Entry> parseModsTxt(const QString &text)
{
    QList<Entry> out;
    // Keep every line, understood or not: a comment UE4SS's own file ships
    // with, a blank one between groups, something a future version adds.
    // Rewriting the file must not be a way to lose what was in it.
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        Entry e;
        // The file UE4SS writes is CRLF, and splitting on '\n' leaves the CR
        // on the end of every line. It comes off here rather than at the
        // other end: a kept line is written back verbatim and then joined
        // with "\r\n", so a CR left on would be doubled.
        e.raw = line.endsWith(QLatin1Char('\r')) ? line.chopped(1) : line;
        const QString &raw = e.raw;
        const QString trimmed = raw.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char(';'))
            || trimmed.startsWith(QLatin1String("--"))) {
            out << e;
            continue;
        }
        const int colon = trimmed.lastIndexOf(QLatin1Char(':'));
        if (colon <= 0) {
            out << e;
            continue;
        }
        const QString name = trimmed.left(colon).trimmed();
        const QString flag = trimmed.mid(colon + 1).trimmed();
        if (name.isEmpty() || (flag != QLatin1String("0") && flag != QLatin1String("1"))) {
            out << e;
            continue;
        }
        e.name    = name;
        e.enabled = flag == QLatin1String("1");
        out << e;
    }
    // A file ending in a newline splits to a trailing empty string; it is kept
    // in `out` so the rewrite ends the same way, which is why this does not
    // drop it.
    return out;
}

QStringList modsTxt(const QList<Entry> &existing, const QStringList &ours)
{
    QSet<QString> oursFolded;
    for (const QString &n : ours) oursFolded.insert(n.toCaseFolded());

    // A file ending in a newline parses to a trailing empty line. Our entries
    // go after the last real one, not after that, so the blanks at the end
    // come off here and the writer puts the final newline back.
    QList<Entry> head = existing;
    while (!head.isEmpty() && head.last().name.isEmpty()
           && head.last().raw.trimmed().isEmpty())
        head.removeLast();

    QStringList   out;
    QSet<QString> written;
    for (const Entry &e : head) {
        if (e.name.isEmpty()) {           // a comment, a blank, something odd
            out << e.raw;
            continue;
        }
        const QString folded = e.name.toCaseFolded();
        if (oursFolded.contains(folded)) {
            // Ours, and already named: switched on where it stands. UE4SS
            // reads the file top to bottom, so a position the player chose is
            // worth more than tidiness.
            out << e.name + QStringLiteral(" : 1");
            written.insert(folded);
            continue;
        }
        // Somebody else's: its name, its flag and its place, untouched.
        out << e.raw;
    }

    for (const QString &n : ours) {
        const QString folded = n.toCaseFolded();
        if (written.contains(folded)) continue;
        written.insert(folded);
        out << n + QStringLiteral(" : 1");
    }

    return out;
}

Generated withGenerated(const QList<bethesda_deploy::DeploySource> &sources,
                        const QString &modsSubdir, const QString &gameRoot,
                        const QString &stagingDir, const QString &label)
{
    Generated gen;
    gen.sources = sources;
    if (modsSubdir.isEmpty()) return gen;
    QDir(stagingDir).removeRecursively();

    // Which script mods these sources place, in list order: every
    // <modsSubdir>/<Name> one of them is aimed at or below.
    const QStringList modsParts =
        modsSubdir.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QStringList ours;
    for (const bethesda_deploy::DeploySource &src : sources) {
        const QStringList parts =
            src.destSubdir.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (parts.size() <= modsParts.size()) continue;
        bool under = true;
        for (int i = 0; i < modsParts.size(); ++i)
            if (parts[i].compare(modsParts[i], Qt::CaseInsensitive) != 0) {
                under = false;
                break;
            }
        if (!under) continue;
        const QString &name = parts[modsParts.size()];
        if (!ours.contains(name, Qt::CaseInsensitive)) ours << name;
    }
    if (ours.isEmpty()) return gen;
    gen.modsFor = ours;

    // What the install has by itself. With the earlier deployment taken out,
    // the mods.txt there is UE4SS's own plus whatever the player wrote.
    QList<Entry>  existing;
    const QString txt = caseless::resolve(
        gameRoot, modsSubdir + QLatin1Char('/') + QString::fromLatin1(kModsTxtName));
    if (!txt.isEmpty()) {
        QFile f(txt);
        if (f.open(QIODevice::ReadOnly))
            existing = parseModsTxt(QString::fromUtf8(f.readAll()));
    }
    for (const Entry &e : std::as_const(existing))
        if (!e.name.isEmpty() && !ours.contains(e.name, Qt::CaseInsensitive)) ++gen.kept;

    const QStringList lines = modsTxt(existing, ours);
    // CRLF: UE4SS is a Windows program and its own file is written that way.
    const QByteArray bytes =
        (lines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n")).toUtf8();

    const QString path = QDir(stagingDir).filePath(QString::fromLatin1(kModsTxtName));
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
        return gen;

    gen.sources.append({label,
                        stagingDir,
                        {QString::fromLatin1(kModsTxtName)},
                        {},
                        modsSubdir});
    gen.named = ours.size();
    return gen;
}

} // namespace ue4ss
