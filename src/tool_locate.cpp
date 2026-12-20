#include "tool_locate.h"

#include "store_scan.h"
#include "tool_fetch.h"
#include "tool_presets.h"
#include "wine_path.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace tool_locate {

namespace {

// Folder names worth judging for each tool. "Edition" is why xEdit's list is
// spelt out rather than "*edit*": a Skyrim library is full of it.
QStringList nameFilters(const Request &req)
{
    QStringList filters;
    if (req.key == QLatin1String("xedit"))
        filters = {QStringLiteral("*xedit*"),   QStringLiteral("*sseedit*"),
                   QStringLiteral("*tes5edit*"), QStringLiteral("*tes4edit*"),
                   QStringLiteral("*fo4edit*"),  QStringLiteral("*fo3edit*"),
                   QStringLiteral("*fnvedit*"),  QStringLiteral("*sfedit*")};
    else if (req.key == QLatin1String("xlodgen"))
        filters = {QStringLiteral("*lodgen*")};
    else
        filters = {QStringLiteral("*dyndolod*")};
    filters << req.folderHints;
    return filters;
}

// Names of folders worth looking INTO one level: a download or tools folder,
// a modding folder. Not "*edit*" (Edition) and not under a shallow root.
const QStringList &parentFilters()
{
    static const QStringList filters = {QStringLiteral("*lod*"),   QStringLiteral("*tool*"),
                                        QStringLiteral("*mod*"),   QStringLiteral("*xedit*"),
                                        QStringLiteral("*skyrim*"), QStringLiteral("*bethesda*")};
    return filters;
}

QString clean(const QString &path)
{
    return path.isEmpty() ? QString() : QDir::cleanPath(path);
}

// Two spellings of one folder: equal once cleaned, or once symlinks resolve.
bool sameDir(const QString &a, const QString &b)
{
    if (a.isEmpty() || b.isEmpty()) return false;
    if (clean(a) == clean(b)) return true;
    const QString ca = QFileInfo(a).canonicalFilePath();
    const QString cb = QFileInfo(b).canonicalFilePath();
    return !ca.isEmpty() && ca == cb;
}

// The search's exe check: one stat per name, exact spelling - the names come
// from the tools' own archives. exeIn() (a listing, caseless) is for a folder
// already chosen, where one listing is nothing; here it would be one per
// folder whose name happened to match.
bool exeExact(const QString &dir, const QStringList &candidates)
{
    for (const QString &exe : candidates)
        if (QFileInfo(dir + QLatin1Char('/') + exe).isFile()) return true;
    return false;
}

bool has3xMarker(const QString &dir)
{
    return QFileInfo::exists(dir + QStringLiteral("/DynDOLOD_QuickStart.html")) ||
           QFileInfo(dir + QStringLiteral("/Summary")).isDir();
}

struct Ranked {
    Candidate c;
    bool      marker3x = false;
    int       depth    = 0;

    // Better first.
    bool operator<(const Ranked &o) const
    {
        if (c.tier != o.c.tier) return c.tier > o.c.tier;
        if (marker3x != o.marker3x) return marker3x;
        if (c.log.written != o.c.log.written) return c.log.written > o.c.log.written;
        if (depth != o.depth) return depth < o.depth;
        return c.dir < o.c.dir;
    }
};

// One folder judged: nothing when the exes are not all there.
bool judge(const QString &dir, const Request &req, Ranked &out)
{
    if (!exeExact(dir, req.exeCandidates)) return false;
    if (!req.alsoRequired.isEmpty() && !exeExact(dir, req.alsoRequired)) return false;
    out.c.dir  = clean(dir);
    out.c.tier = 1;
    out.c.log  = logFacts(dir, req.logRelPath);
    if (out.c.log.present) out.c.tier = sameDir(out.c.log.dataDir, req.dataDir) ? 3 : 2;
    out.marker3x = has3xMarker(dir);
    out.depth    = int(out.c.dir.count(QLatin1Char('/')));
    return true;
}

QString describe(const Candidate &c, const Request &req)
{
    if (c.fromRegistry)
        return QStringLiteral("the game's Wine prefix associates its scripts with that exe");
    if (c.tier == 3)
        return QStringLiteral("its log says it last ran for this Data folder on %1%2")
            .arg(c.log.written.toString(QStringLiteral("yyyy-MM-dd HH:mm")),
                 c.log.outputDir.isEmpty()
                     ? QString()
                     : QStringLiteral(", output %1").arg(c.log.outputDir));
    if (c.tier == 2)
        return QStringLiteral("its log shows runs for %1 from another Data folder")
            .arg(req.gameTag.isEmpty() ? QStringLiteral("this game") : req.gameTag);
    return QStringLiteral("the executables are there");
}

} // namespace

Roots defaultRoots(const QString &modsDir, const QString &gameRoot,
                   const QStringList &rowPaths)
{
    Roots         out;
    QSet<QString> seen;
    const auto    add = [&](QStringList &list, const QString &raw) {
        if (raw.isEmpty()) return;
        const QString p = clean(raw);
        if (seen.contains(p) || !QFileInfo(p).isDir()) return;
        seen.insert(p);
        list << p;
    };
    const auto addWithTools = [&](const QString &dir) {
        add(out.shallow, dir);
        if (dir.isEmpty()) return;
        // "Tools", "tools", however it is spelt: one listing, no guessing.
        const QStringList subs =
            QDir(dir).entryList({QStringLiteral("tools")}, QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &s : subs) add(out.shallow, dir + QLatin1Char('/') + s);
    };

    add(out.deep, QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    add(out.deep, QDir::homePath());
    add(out.deep, QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    add(out.deep, QDir::homePath() + QStringLiteral("/Games"));
    add(out.deep, QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
    add(out.deep, tool_fetch::defaultToolsRoot());
    if (!modsDir.isEmpty()) {
        add(out.shallow, modsDir);
        add(out.shallow, QFileInfo(clean(modsDir)).path());
    }
    addWithTools(gameRoot);
    for (const QString &steamapps : store_scan::steamLibraryRoots())
        addWithTools(QFileInfo(clean(steamapps)).path());
    for (const QString &row : rowPaths) {
        const QString name = QFileInfo(row).fileName();
        if (name.endsWith(QLatin1String("_output"), Qt::CaseInsensitive))
            add(out.shallow, QFileInfo(clean(row)).path());
    }
    return out;
}

QString exeIn(const QString &dir, const QStringList &candidates)
{
    if (dir.isEmpty() || candidates.isEmpty()) return {};
    const QStringList names = QDir(dir).entryList(QDir::Files);
    for (const QString &want : candidates)
        for (const QString &have : names)
            if (have.compare(want, Qt::CaseInsensitive) == 0)
                return dir + QLatin1Char('/') + have;
    return {};
}

LogFacts logFacts(const QString &toolDir, const QString &logRelPath)
{
    LogFacts facts;
    if (toolDir.isEmpty() || logRelPath.isEmpty()) return facts;
    const QFileInfo info(toolDir + QLatin1Char('/') + logRelPath);
    // The debug log beside it is 400 MB; this one grows a few MB per session.
    if (!info.isFile() || info.size() > 32 * 1024 * 1024) return facts;
    QFile f(info.filePath());
    if (!f.open(QIODevice::ReadOnly)) return facts;
    const QString session = tool_presets::lastSession(QString::fromUtf8(f.readAll()));
    facts.present         = true;
    facts.written         = info.lastModified();
    static const QRegularExpression dataLine(
        QStringLiteral("^Using .+ Data Path: (.+)$"), QRegularExpression::MultilineOption);
    static const QRegularExpression outputLine(
        QStringLiteral("^Using Output Path: (.+)$"), QRegularExpression::MultilineOption);
    QString text = session;
    text.remove(QLatin1Char('\r'));
    if (const QRegularExpressionMatch m = dataLine.match(text); m.hasMatch())
        facts.dataDir = wine_path::toLinux(m.captured(1).trimmed());
    if (const QRegularExpressionMatch m = outputLine.match(text); m.hasMatch())
        facts.outputDir = wine_path::toLinux(m.captured(1).trimmed());
    return facts;
}

QString fromRegistry(const QString &userReg, const QStringList &exeCandidates)
{
    if (userReg.isEmpty() || exeCandidates.isEmpty()) return {};
    QFile f(userReg);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    static const QRegularExpression value(QStringLiteral("^@=\"(.*)\"\\s*$"));
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        const QRegularExpressionMatch m = value.match(line);
        if (!m.hasMatch()) continue;
        QString v = m.captured(1);
        v.replace(QStringLiteral("\\\\"), QStringLiteral("\\"));
        v.replace(QStringLiteral("\\\""), QStringLiteral("\""));
        // `"Z:\...\x.exe" "%1"` or `Z:\...\x.exe "%1"`: the exe is the part
        // before the argument.
        if (v.startsWith(QLatin1Char('"'))) {
            const int close = v.indexOf(QLatin1Char('"'), 1);
            if (close > 0) v = v.mid(1, close - 1);
        } else {
            const int arg = v.indexOf(QStringLiteral(" \"%"));
            if (arg > 0) v = v.left(arg);
        }
        v = v.trimmed();
        if (!v.startsWith(QLatin1String("Z:"), Qt::CaseInsensitive)) continue;
        const QString base   = v.section(QLatin1Char('\\'), -1);
        bool          wanted = false;
        for (const QString &exe : exeCandidates)
            if (base.compare(exe, Qt::CaseInsensitive) == 0) wanted = true;
        if (!wanted) continue;
        const QString exePath = wine_path::toLinux(v);
        if (exePath.isEmpty() || !QFileInfo(exePath).isFile()) continue;
        return QFileInfo(exePath).path();
    }
    return {};
}

Candidate find(const Request &req)
{
    QList<Ranked> ranked;
    QSet<QString> judged;
    const auto    consider = [&](const QString &dir) {
        const QString key = clean(dir);
        if (key.isEmpty() || judged.contains(key)) return;
        judged.insert(key);
        Ranked r;
        if (judge(key, req, r)) ranked << r;
    };

    // The registry first: the exe the prefix last ran is the one that works.
    if (!req.registryFile.isEmpty()) {
        const QString dir = fromRegistry(req.registryFile, req.exeCandidates);
        if (!dir.isEmpty()) {
            Ranked r;
            if (judge(dir, req, r)) {
                r.c.tier         = 3;
                r.c.fromRegistry = true;
                ranked << r;
                judged.insert(clean(dir));
            }
        }
    }

    const QStringList filters = nameFilters(req);
    QSet<QString>     listed;
    // One listing per root; the root itself may be the folder (the parent of
    // an *_Output row). Deep roots are looked into under name matches.
    const auto search = [&](const QString &rootRaw, bool deep) {
        const QString root = clean(rootRaw);
        if (root.isEmpty() || listed.contains(root)) return;
        listed.insert(root);
        consider(root);
        const QStringList subs = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &sub : subs) {
            const QString path  = root + QLatin1Char('/') + sub;
            const bool    named = QDir::match(filters, sub);
            if (named) consider(path);
            // Look one level INTO a folder whose own name is the tool's, on
            // any root, because the archive usually carries a subfolder of
            // its own: PG Patcher installs as
            // "PGPatcher_2/PGPatcher/PGPatcher.exe". The mod library is a
            // shallow root - its subfolders are mods by the hundred - so it
            // found the named folder, saw no exe in it, and stopped one
            // directory above the answer ("tools: no pgpatcher folder in the
            // usual places", 2026-12-20).
            //
            // One opendir per NAME-MATCHED folder, which is the budget the
            // deep roots already spend, and bounded by how many folders are
            // called after the tool. The loose parentFilters ("*mod*",
            // "*skyrim*") stay deep-only: those match half a library.
            if (!named && !(deep && QDir::match(parentFilters(), sub))) continue;
            const QStringList inner =
                QDir(path).entryList(filters, QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QString &in : inner) consider(path + QLatin1Char('/') + in);
        }
    };
    for (const QString &root : req.roots) search(root, /*deep=*/true);
    for (const QString &s : req.siblingsOf)
        if (!s.isEmpty()) search(QFileInfo(clean(s)).path(), /*deep=*/true);
    for (const QString &root : req.shallowRoots) search(root, /*deep=*/false);

    Candidate best;
    if (ranked.isEmpty()) return best;
    std::sort(ranked.begin(), ranked.end());
    best = ranked.first().c;
    for (int i = 1; i < ranked.size(); ++i) best.alternatives << ranked.at(i).c.dir;
    best.evidence = describe(best, req);
    return best;
}

} // namespace tool_locate
