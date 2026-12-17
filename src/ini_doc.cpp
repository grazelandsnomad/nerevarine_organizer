#include "ini_doc.h"

#include <QByteArray>
#include <QFile>
#include <QIODevice>
#include <Qt>

bool IniDoc::load(const QString &path)
{
    QFile f(path);
    // Deliberately not QIODevice::Text: it folds CRLF to LF on the way in, and
    // the original ending is then unrecoverable at save() time.
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray raw = f.readAll();
    eol = raw.contains("\r\n") ? QStringLiteral("\r\n") : QStringLiteral("\n");
    QString text = QString::fromUtf8(raw);
    text.remove(QLatin1Char('\r'));
    lines = text.split(QLatin1Char('\n'));
    // A trailing terminator splits into a final empty element. Drop one, so a
    // load/save round-trip does not grow a blank line each time.
    if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    return true;
}

bool IniDoc::save(const QString &path) const
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    const QByteArray sep = eol.toUtf8();
    QByteArray out;
    for (const QString &l : lines) out += l.toUtf8() + sep;
    return f.write(out) == out.size();
}

int IniDoc::findKey(const QString &section, const QString &key) const
{
    QString sec = "[" + section + "]";
    bool in = false;
    for (int i = 0; i < lines.size(); ++i) {
        QString t = lines[i].trimmed();
        if (t.startsWith('[') && t.endsWith(']')) {
            in = (t.compare(sec, Qt::CaseInsensitive) == 0);
            continue;
        }
        if (!in) continue;
        int eq = t.indexOf('=');
        if (eq < 0) continue;
        if (t.left(eq).trimmed().compare(key, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

int IniDoc::findSection(const QString &section) const
{
    QString sec = "[" + section + "]";
    for (int i = 0; i < lines.size(); ++i)
        if (lines[i].trimmed().compare(sec, Qt::CaseInsensitive) == 0) return i;
    return -1;
}

QString IniDoc::get(const QString &section, const QString &key) const
{
    int i = findKey(section, key);
    if (i < 0) return {};
    int eq = lines[i].indexOf('=');
    return eq < 0 ? QString() : lines[i].mid(eq + 1).trimmed();
}

void IniDoc::set(const QString &section, const QString &key, const QString &value)
{
    int i = findKey(section, key);
    if (i >= 0) { lines[i] = key + "=" + value; return; }
    int s = findSection(section);
    if (s >= 0) { lines.insert(s + 1, key + "=" + value); return; }
    if (!lines.isEmpty() && !lines.last().isEmpty()) lines.append(QString());
    lines.append("[" + section + "]");
    lines.append(key + "=" + value);
}
