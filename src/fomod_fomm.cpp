#include "fomod_fomm.h"

#include "bain_hint.h"
#include "fomod_install.h"
#include "mod_match.h"
#include "pluginparser.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>

#include <algorithm>
#include <functional>
#include <utility>

namespace fomod_fomm {
namespace {

// The comment the generator writes above each block:
//   "//Must Be Installed"
//   "//Addons - Animated Sweat Effect - Page 2"
//   "//Teeth Textures - Clean - Page 2"
// The trailing "- Page N" is the generator's own bookkeeping, not part of the
// name. A body with no " - " named a block rather than an option in one.
bool headerOf(const QString &line, QString *page, QString *name, bool *mandatory)
{
    const QString trimmed = line.trimmed();
    if (!trimmed.startsWith(QLatin1String("//"))) return false;
    QString body = trimmed.mid(2).trimmed();
    static const QRegularExpression pageTail(QStringLiteral("\\s*-\\s*Page\\s*\\d+\\s*$"),
                                             QRegularExpression::CaseInsensitiveOption);
    body.remove(pageTail);
    body = body.trimmed();
    if (body.isEmpty()) return false;

    QString flat = body.toLower();
    flat.remove(QLatin1Char(' '));
    *mandatory = flat.contains(QLatin1String("mustbeinstalled"))
              || flat.contains(QLatin1String("alwaysinstall"))
              || flat.startsWith(QLatin1String("required"));

    const int sep = body.indexOf(QLatin1String(" - "));
    if (sep > 0) {
        *page = body.left(sep).trimmed();
        *name = body.mid(sep + 3).trimmed();
    } else {
        *page = body;
        name->clear();
    }
    return true;
}

QString normalisePath(QString p)
{
    // As the SOURCE spells it: C# writes a separator as an escaped backslash,
    // so the file holds two characters where the path has one. Collapsing each
    // on its own would make "Main\\textures" into "Main//textures".
    p.replace(QLatin1String("\\\\"), QLatin1String("/"));
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (p.contains(QLatin1String("//"))) p.replace(QLatin1String("//"), QLatin1String("/"));
    while (p.startsWith(QLatin1Char('/'))) p.remove(0, 1);
    while (p.endsWith(QLatin1Char('/'))) p.chop(1);
    return p;
}

} // namespace

QString Option::key() const { return page + QLatin1Char('|') + name; }

QString scriptPath(const QString &modRoot)
{
    QDir root(modRoot);
    for (const QString &d : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (d.compare(QLatin1String("fomod"), Qt::CaseInsensitive) != 0) continue;
        QDir fomodDir(root.filePath(d));
        for (const QString &f : fomodDir.entryList(QDir::Files)) {
            if (f.compare(QLatin1String("script.cs"), Qt::CaseInsensitive) == 0
                || f.compare(QLatin1String("script.vb"), Qt::CaseInsensitive) == 0)
                return fomodDir.filePath(f);
        }
    }
    return {};
}

QString readScript(const QString &modRoot)
{
    const QString path = scriptPath(modRoot);
    if (path.isEmpty()) return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return QString::fromUtf8(f.readAll());
}

QList<Option> parse(const QString &source)
{
    // The calls, and their arguments as written. A function's own DEFINITION
    // matches this too ("(string srcPath, string destPath)"), and the script's
    // internal use of CopyDataFile passes variables - both are left out by
    // having no quoted argument.
    //
    // CopyDataFile is how every addon PLUGIN is installed: one file, under the
    // name its second argument gives. Miss it and a whole option can install
    // nothing (FCO's "Glowing Ghouls" is a single CopyDataFile).
    static const QRegularExpression call(
        QStringLiteral("(InstallFolderFromFomod|InstallFileFromFomod|CopyDataFile)"
                       "\\s*\\(([^)]*)\\)"));
    static const QRegularExpression quoted(QStringLiteral("\"([^\"]*)\""));
    // The guard an optional block sits behind: "if (checkCT == true)".
    static const QRegularExpression guard(
        QStringLiteral("\\bif\\s*\\(\\s*(check[A-Za-z0-9_]+)"));

    QList<Option> out;
    QString       page, name, var;
    bool          mandatory = false;

    const QStringList lines = source.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        QString p, n;
        bool    m = false;
        if (headerOf(line, &p, &n, &m)) {
            page      = p;
            name      = n;
            mandatory = m;
            var.clear();   // the next guard, if any, belongs to this block
            continue;
        }
        if (const QRegularExpressionMatch g = guard.match(line); g.hasMatch() && var.isEmpty())
            var = g.captured(1);

        auto calls = call.globalMatch(line);
        while (calls.hasNext()) {
            const QRegularExpressionMatch cm = calls.next();
            QStringList args;
            auto        quotes = quoted.globalMatch(cm.captured(2));
            while (quotes.hasNext()) args << quotes.next().captured(1);
            if (args.isEmpty()) continue;   // the definition, not a call

            Step s;
            s.isFolder = cm.captured(1) == QLatin1String("InstallFolderFromFomod");
            s.src      = normalisePath(args.value(0));
            s.dst      = normalisePath(args.value(1));
            if (s.src.isEmpty()) continue;

            // A call before any comment belongs to the mandatory block: that
            // is what the generator's first page is, and a script that names
            // no pages at all is then one big "install this".
            Option proto;
            proto.page      = page;
            proto.name      = name;
            proto.mandatory = page.isEmpty() ? true : mandatory;
            proto.var       = var;

            auto it = std::find_if(out.begin(), out.end(),
                                   [&proto](const Option &o) { return o.key() == proto.key(); });
            if (it == out.end()) {
                proto.steps.append(s);
                out.append(proto);
            } else {
                it->steps.append(s);
                if (it->var.isEmpty()) it->var = var;
            }
        }
    }
    return out;
}

QList<QSet<QString>> exclusiveGroups(const QString &source, const QList<Option> &options)
{
    // Which option each variable belongs to.
    QHash<QString, QString> keyOfVar;
    for (const Option &o : options)
        if (!o.var.isEmpty() && !o.mandatory) keyOfVar.insert(o.var, o.key());
    if (keyOfVar.size() < 2) return {};

    static const QRegularExpression handler(
        QStringLiteral("checkbox([A-Za-z0-9_]+)\\s*\\.\\s*Click\\s*\\+="));
    static const QRegularExpression touched(
        QStringLiteral("buttonCheck\\s*\\(\\s*ref\\s+checkbox([A-Za-z0-9_]+)"));

    // The handler's own variable is "check<X>" where the control is
    // "checkbox<X>"; the script names them in that pair throughout.
    const auto varOfControl = [](const QString &control) {
        return QStringLiteral("check") + control;
    };

    // Pairs first, then union-find them into groups.
    QHash<QString, QString> parent;   // option key -> its group's representative
    const std::function<QString(const QString &)> find =
        [&parent, &find](const QString &k) -> QString {
        const QString up = parent.value(k, k);
        return up == k ? k : find(up);
    };
    const auto unite = [&parent, &find](const QString &a, const QString &b) {
        const QString ra = find(a), rb = find(b);
        if (ra != rb) parent.insert(ra, rb);
    };

    QString owner;   // the variable whose handler we are inside
    const QStringList lines = source.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (const QRegularExpressionMatch h = handler.match(line); h.hasMatch()) {
            owner = varOfControl(h.captured(1));
            continue;
        }
        if (owner.isEmpty()) continue;
        auto hits = touched.globalMatch(line);
        while (hits.hasNext()) {
            const QString other = varOfControl(hits.next().captured(1));
            if (other == owner) continue;   // its own tick, not an alternative
            if (!keyOfVar.contains(owner) || !keyOfVar.contains(other)) continue;
            unite(keyOfVar.value(owner), keyOfVar.value(other));
        }
    }

    QHash<QString, QSet<QString>> byRoot;
    for (auto it = parent.cbegin(); it != parent.cend(); ++it) {
        byRoot[find(it.key())].insert(it.key());
        byRoot[find(it.key())].insert(it.value());
    }
    QList<QSet<QString>> out;
    for (const QSet<QString> &g : std::as_const(byRoot))
        if (g.size() >= 2) out.append(g);
    return out;
}

namespace {

bool isPlugin(const QString &path)
{
    const QString s = QFileInfo(path).suffix().toLower();
    return s == QLatin1String("esp") || s == QLatin1String("esm") || s == QLatin1String("esl");
}

// Every plugin filename this archive offers, from ANY option: the core's .esm
// is what a patch is meant to load after, and a plugin is never a master of
// itself. Counting only the picked options would make a patch look foreign to
// the core it ships beside (bain::foreignMasters' reasoning, same words).
QSet<QString> pluginsOfArchive(const QList<Option> &all)
{
    QSet<QString> own;
    for (const Option &o : all)
        for (const Step &s : o.steps)
            if (isPlugin(s.src)) own.insert(QFileInfo(s.src).fileName().toLower());
    return own;
}

} // namespace

QStringList foreignMasters(const Option &o, const QList<Option> &all,
                           const QString &archiveRoot,
                           const QSet<QString> &gamePluginsLower)
{
    const QSet<QString> own = pluginsOfArchive(all);
    const QDir          root(archiveRoot);
    QStringList         out;
    for (const Step &s : o.steps) {
        if (!isPlugin(s.src)) continue;
        const plugins::Masters m = plugins::readMasters(root.filePath(s.src));
        if (!m.ok) continue;   // unreadable is not evidence of anything
        for (const QString &name : m.names) {
            const QString low = name.toLower();
            if (own.contains(low) || gamePluginsLower.contains(low)) continue;
            if (!out.contains(name, Qt::CaseInsensitive)) out << name;
        }
    }
    return out;
}

QList<Verdict> judge(const QList<Option> &options, const QString &archiveRoot,
                     const QStringList &installedModNames, const QString &ownModName,
                     const QSet<QString> &availablePluginsLower,
                     const QSet<QString> &gamePluginsLower)
{
    QList<Verdict> out;
    out.reserve(options.size());
    const QDir root(archiveRoot);
    for (const Option &o : options) {
        Verdict v;
        if (o.mandatory) { out.append(v); continue; }

        v.available = std::any_of(o.steps.cbegin(), o.steps.cend(), [&root](const Step &s) {
            return QFileInfo::exists(root.filePath(s.src));
        });
        // Hard evidence first, then the name: judgeOne prefers a master the
        // modlist cannot supply over anything a name suggests, and says which
        // file is missing. With an empty plugin set the master half is off and
        // this is the name pass alone - conservative, reading a name the way a
        // BAIN folder is named ("01 Patch - Uncharted Artifacts") and saying
        // MISSING only where a marker gave it a target it is sure of.
        v.mod = bain::judgeOne(o.name,
                               foreignMasters(o, options, archiveRoot, gamePluginsLower),
                               installedModNames, availablePluginsLower, ownModName);

        // The other half. A bare option name carries no marker, so the reader
        // above finds nothing in most of them - but an option name IS the name,
        // where a folder name only contains one. So ask the modlist directly.
        // Only ever for a POSITIVE: a hit means the modlist really does have a
        // mod by that name, which needs no licence, while reading a miss here
        // would badge "Hair Textures" and "No NPC Edits" as missing mods.
        if (v.mod.state != bain::PackageVerdict::State::Installed) {
            const QString hit = mod_match::installedUnderAnyName(o.name, installedModNames);
            if (!hit.isEmpty()) {
                v.mod.state   = bain::PackageVerdict::State::Installed;
                v.mod.source  = bain::PackageVerdict::Source::Name;
                v.mod.target  = o.name;
                v.mod.matched = hit;
            }
        }
        out.append(v);
    }
    return out;
}

QList<fomod_install::PlannedCopy> copiesFor(const QList<Option> &options,
                                            const QSet<QString> &pickedKeys,
                                            const QString &archiveRoot)
{
    QList<fomod_install::PlannedCopy> out;
    const QDir root(archiveRoot);
    for (const Option &o : options) {
        if (!o.mandatory && !pickedKeys.contains(o.key())) continue;
        for (const Step &s : o.steps) {
            const QFileInfo fi(root.filePath(s.src));
            // The script names what the archive does not always have (an
            // option cut from a later release). Nothing to copy, no error.
            if (!fi.exists()) continue;

            fomod_install::PlannedCopy c;
            c.source   = s.src;
            c.isFolder = fi.isDir();
            if (c.isFolder) {
                c.destination = s.dst;
            } else {
                // PlannedCopy spells "the file's own name" as an empty
                // destination; anything else is a rename the script asked for.
                //
                // The one place this knowingly does NOT reproduce the
                // installer: FCO asks for "FCO - Sweat.esp" to be copied as
                // "FCO - Sweat", a destination that lost its suffix. Carried
                // out literally that lands a plugin the game cannot see, so a
                // destination with no suffix keeps the source's name.
                const QString dst =
                    (!s.dst.isEmpty() && QFileInfo(s.dst).suffix().isEmpty()
                     && !fi.suffix().isEmpty())
                        ? fi.fileName()
                        : s.dst;
                c.destination = dst.compare(fi.fileName(), Qt::CaseInsensitive) == 0
                                    ? QString()
                                    : dst;
            }
            out.append(c);
        }
    }
    return out;
}

} // namespace fomod_fomm
