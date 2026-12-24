#include "fear_archcfg.h"

#include <QFileInfo>
#include <QSet>

namespace fear_archcfg {

namespace {

const QString kGame = QStringLiteral("Game");

bool isComment(const QString &line) { return line.startsWith(QLatin1Char(';')); }
bool isGame(const QString &line)    { return line.compare(kGame, Qt::CaseInsensitive) == 0; }

// Split on LF and drop a trailing CR from each line, remembering whether the
// text ended with a newline at all: FEAR's root config does not, and the
// first appended entry has to supply the line break it is missing.
QStringList lines(const QString &text, bool *endedWithNewline)
{
    QStringList out = text.split(QLatin1Char('\n'));
    *endedWithNewline = !out.isEmpty() && out.last().isEmpty();
    if (*endedWithNewline) out.removeLast();
    for (QString &l : out)
        if (l.endsWith(QLatin1Char('\r'))) l.chop(1);
    return out;
}

QString key(const QString &entry)
{
    // "../FEAR.Arch00" and "FEAR.Arch00" are different files; a mod archive
    // is always a bare name in the exe's folder, so comparing file names is
    // enough and keeps a mod from colliding with a parent-folder entry.
    return QFileInfo(entry.trimmed()).fileName().toLower();
}

} // namespace

QStringList entries(const QString &text)
{
    bool ignored = false;
    QStringList out;
    for (const QString &raw : lines(text, &ignored)) {
        const QString l = raw.trimmed();
        if (l.isEmpty() || isComment(l) || isGame(l)) continue;
        out << l;
    }
    return out;
}

QString configure(const QString &text, const QStringList &archives, const QStringList &remove)
{
    if (text.trimmed().isEmpty()) return text;   // wrong folder: invent nothing

    bool endedWithNewline = false;
    QStringList ls = lines(text, &endedWithNewline);

    // Drop first, so an archive both dropped and placed again ends up listed
    // once, where a fresh one would go.
    QSet<QString> drop;
    for (const QString &r : remove)
        if (!key(r).isEmpty()) drop.insert(key(r));
    bool dropped = false;
    for (int i = ls.size() - 1; i >= 0 && !drop.isEmpty(); --i) {
        const QString l = ls[i].trimmed();
        if (l.isEmpty() || isComment(l) || isGame(l) || !drop.contains(key(l))) continue;
        ls.removeAt(i);
        dropped = true;
    }

    QSet<QString> have;
    for (const QString &e : entries(ls.join(QLatin1Char('\n')))) have.insert(key(e));

    QStringList add;
    for (const QString &a : archives) {
        const QString k = key(a);
        if (k.isEmpty() || have.contains(k)) continue;
        have.insert(k);
        add << a.trimmed();
    }
    if (add.isEmpty() && !dropped) return text;   // byte for byte, and no backup taken

    // Before a trailing Game line, so the loose-files folder keeps winning;
    // the expansions put it last for exactly that reason.
    int at = ls.size();
    while (at > 0 && ls[at - 1].trimmed().isEmpty()) --at;    // skip trailing blanks
    if (at > 0 && isGame(ls[at - 1].trimmed())) --at;

    for (int i = 0; i < add.size(); ++i) ls.insert(at + i, add[i]);

    QString out;
    for (const QString &l : ls) out += l + QStringLiteral("\r\n");
    return out;
}

} // namespace fear_archcfg
