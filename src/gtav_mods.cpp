#include "gtav_mods.h"

#include "bethesda_deploy.h"
#include "forbidden_mods.h"
#include "settings.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>


namespace gtav {
namespace {

// How far below a mod's top folder a dlc.rpf is looked for. Deep enough for
// an archive that wraps the game's own path in a folder or two
// ("MyCar/mods/update/x64/dlcpacks/mycar/dlc.rpf" is five).
constexpr int kPackDepth = 7;

bool isNamed(const QString &name, const char *as)
{
    return name.compare(QLatin1String(as), Qt::CaseInsensitive) == 0;
}

// The game's own layout folders, which never name a pack: a dlc.rpf sitting
// directly in one of them belongs to the mod, not to a folder of its own.
bool isLayoutName(const QString &name)
{
    return isNamed(name, "dlcpacks") || isNamed(name, "x64") || isNamed(name, "update") ||
           isNamed(name, kModsDir) || isNamed(name, "common") || isNamed(name, "data");
}

// A replacement for one of the game's own archives, by the name the game
// knows it by: update.rpf, update2.rpf, common.rpf, x64a.rpf ... x64w.rpf.
// Those are what "put the modified archive in mods/" means.
bool isGameArchiveName(const QString &name)
{
    const QString n = name.toLower();
    if (!n.endsWith(QLatin1String(".rpf"))) return false;
    if (n == QLatin1String("common.rpf")) return true;
    if (n.startsWith(QLatin1String("update")) ) return true;
    if (n.startsWith(QLatin1String("x64"))) return true;
    return false;
}

// Loose RAGE assets: the files a handling or vehicle mod is made of, which
// the engine only ever reads from inside an archive.
const char *const kAssetSuffixes[] = {".meta", ".ymt", ".ytd", ".ydr",
                                      ".ydd",  ".yft", ".ybn", ".ymf"};

bool isAssetName(const QString &name)
{
    const QString n = name.toLower();
    for (const char *s : kAssetSuffixes)
        if (n.endsWith(QLatin1String(s))) return true;
    return false;
}

// Every file under `dir`, relative to `base` - what a whole-folder source of
// `dir` places, in the terms DeploySource::skipRels is written in.
QStringList filesUnder(const QString &dir, const QDir &base)
{
    QStringList rels;
    QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) rels << base.relativeFilePath(it.next());
    rels.sort();
    return rels;
}

// Paths of every file in `modPath`, relative to it, sorted. One walk, reused
// by the three scanners below.
QStringList relFiles(const QString &modPath)
{
    const QDir base(modPath);
    if (!base.exists()) return {};
    return filesUnder(modPath, base);
}

// Is `rel` already under a mods/ path of the mod's own?
bool underModsDir(const QString &rel)
{
    return rel.startsWith(QLatin1String("mods/"), Qt::CaseInsensitive) ||
           rel.contains(QLatin1String("/mods/"), Qt::CaseInsensitive);
}

// The first path segment of `rel`, "" when it has none.
QString firstSegment(const QString &rel)
{
    const int slash = rel.indexOf(QLatin1Char('/'));
    return slash < 0 ? QString() : rel.left(slash);
}

} // namespace

QString gameId()
{
    return QStringLiteral("gta5enhanced");
}

QStringList loaderFileNames()
{
    return {QStringLiteral("xinput1_4.dll"), QStringLiteral("dinput8.dll"),
            QStringLiteral("dsound.dll"),    QStringLiteral("ScriptHookV.dll"),
            QStringLiteral("OpenRPF.asi")};
}

QStringList missingStack(const QString &gameRoot)
{
    if (gameRoot.isEmpty()) return loaderFileNames();
    QStringList missing;
    // OpenRPF is what reads mods/ at all.
    if (bethesda_deploy::existingSpelling(gameRoot, QStringLiteral("OpenRPF.asi")).isEmpty())
        missing << QStringLiteral("OpenRPF.asi");
    // And one ASI loader has to load OpenRPF itself. xinput1_4.dll is the
    // Enhanced edition's; dsound.dll is the older shape some setups still use.
    const bool anyLoader =
        !bethesda_deploy::existingSpelling(gameRoot, QStringLiteral("xinput1_4.dll")).isEmpty() ||
        !bethesda_deploy::existingSpelling(gameRoot, QStringLiteral("dsound.dll")).isEmpty();
    if (!anyLoader) missing << QStringLiteral("xinput1_4.dll");
    return missing;
}

QStringList loaderPayload(const QString &modDir)
{
    const QStringList loaders = loaderFileNames();
    QStringList       found;
    for (const QString &rel : relFiles(modDir)) {
        const QString name = QFileInfo(rel).fileName();
        for (const QString &l : loaders)
            if (name.compare(l, Qt::CaseInsensitive) == 0) {
                found << rel;
                break;
            }
    }
    found.sort();
    return found;
}

QList<ForbiddenMod> forbiddenSeed()
{
    const QString why = QStringLiteral(
        "Managed outside the mod list, by gtav-mods.sh: Script Hook V quits the game on a build it "
        "does not list, and two ASI loaders at once crash it. Install or update it with "
        "`gtav-mods payload <zip>` then `gtav-mods install`.");
    return {
        {QStringLiteral("Script Hook V"), QStringLiteral("https://www.dev-c.com/gtav/scripthookv/"),
         why},
        {QStringLiteral("GTA V Enhanced ASI Loader (xinput1_4.dll)"),
         QStringLiteral("https://www.dev-c.com/gtav/scripthookv/"), why},
        {QStringLiteral("OpenRPF (OpenIV.asi for GTA V Enhanced)"),
         QStringLiteral("https://www.gta5-mods.com/tools/openrpf-openiv-asi-for-gta-v-enhanced"),
         why},
        {QStringLiteral("Script Hook V .NET Enhanced"),
         QStringLiteral("https://www.gta5-mods.com/tools/script-hook-v-net-enhanced"),
         QStringLiteral(
             "Needs a Script Hook V that lists the installed game build. While Script Hook V is "
             "parked, a .NET script mod loads nothing. Check with `gtav-mods status`.")},
    };
}

QStringList inArchiveAssets(const QString &modDir)
{
    QStringList found;
    for (const QString &rel : relFiles(modDir)) {
        if (underModsDir(rel)) continue;   // already aimed at an override path
        if (isAssetName(QFileInfo(rel).fileName())) found << rel;
    }
    found.sort();
    return found;
}

bool looseOverrideProven()
{
    return Settings::gtavLooseOverrideProven();
}

void setLooseOverrideProven(bool proven)
{
    Settings::setGtavLooseOverrideProven(proven);
}

QString packSlug(const QString &text)
{
    // ASCII only, deliberately. The game reads this name back out of
    // dlclist.xml and opens a folder by it, through Wine's path handling - an
    // accented letter that survives here would be a pack that silently does
    // not load, which is the whole failure class this module avoids. A
    // separator becomes "_" rather than vanishing, so "Charger 2.0" is
    // charger_2_0 and not charger_20.
    QString out;
    for (const QChar c : text) {
        const bool ascii = c.unicode() < 128;
        if (ascii && (c.isLetter() || c.isDigit()))
            out += c.toLower();
        else if (c == QLatin1Char('_') || c == QLatin1Char('-') || c == QLatin1Char('.') ||
                 c.isSpace())
            out += QLatin1Char('_');
    }
    while (out.contains(QLatin1String("__"))) out.replace(QLatin1String("__"), QLatin1String("_"));
    while (out.startsWith(QLatin1Char('_'))) out.remove(0, 1);
    while (out.endsWith(QLatin1Char('_'))) out.chop(1);
    return out;
}

QString packNameFor(const QString &relPath, const QString &fallbackName)
{
    const QString holder = QFileInfo(relPath).path();   // "." for a bare dlc.rpf
    const QString leaf   = holder == QLatin1String(".") ? QString() : QFileInfo(holder).fileName();
    if (!leaf.isEmpty() && !isLayoutName(leaf)) {
        const QString slug = packSlug(leaf);
        if (!slug.isEmpty()) return slug;
    }
    const QString slug = packSlug(fallbackName);
    return slug.isEmpty() ? QStringLiteral("pack") : slug;
}

QList<bethesda_deploy::DeploySource> sourcesFor(const QString &label, const QString &modPath,
                                                QStringList *claimedRels)
{
    QList<bethesda_deploy::DeploySource> out;
    const QDir base(modPath);
    if (!base.exists()) return out;

    const QString fallback = QFileInfo(modPath).fileName();
    const QStringList rels = relFiles(modPath);
    QStringList        claimed;

    // 1. Add-on packs. One source per dlc.rpf, naming only that file, so the
    //    rest of the pack folder (a readme, a screenshot) does not travel into
    //    the game's dlcpacks tree.
    QSet<QString> packsTaken;
    for (const QString &rel : rels) {
        if (!isNamed(QFileInfo(rel).fileName(), kPackFile)) continue;
        if (rel.count(QLatin1Char('/')) > kPackDepth) continue;
        QString pack = packNameFor(rel, fallback);
        // Two packs in one mod that would collide keep distinct folders.
        if (packsTaken.contains(pack)) {
            int n = 2;
            while (packsTaken.contains(pack + QStringLiteral("_") + QString::number(n))) ++n;
            pack = pack + QStringLiteral("_") + QString::number(n);
        }
        packsTaken.insert(pack);

        bethesda_deploy::DeploySource s;
        s.label       = label;
        s.dir         = QFileInfo(base.filePath(rel)).absolutePath();
        s.onlyFiles   = {QFileInfo(rel).fileName()};
        s.destSubdir  = QString::fromLatin1(kDlcPacksRel) + QLatin1Char('/') + pack;
        out.append(s);
        claimed << rel;
    }

    // 2. A replacement archive, or an update/ tree, shipped at the mod's top
    //    level: the same path under mods/. Deployed where the mod has it, it
    //    would overwrite the game's own archive instead of overriding it.
    for (const QString &rel : rels) {
        if (claimed.contains(rel)) continue;
        if (underModsDir(rel)) continue;              // the mod aims at mods/ itself: leave it
        const QString name = QFileInfo(rel).fileName();
        const QString top  = firstSegment(rel);
        const bool archiveAtTop = rel.indexOf(QLatin1Char('/')) < 0 && isGameArchiveName(name);
        const bool underUpdate  = isNamed(top, "update") || isNamed(top, "x64");
        if (!archiveAtTop && !underUpdate) continue;

        bethesda_deploy::DeploySource s;
        s.label      = label;
        s.dir        = QFileInfo(base.filePath(rel)).absolutePath();
        s.onlyFiles  = {name};
        // mods/ + the path the game knows it by.
        const QString holder = QFileInfo(rel).path();
        s.destSubdir = QString::fromLatin1(kModsDir) +
                       (holder == QLatin1String(".") ? QString()
                                                     : QLatin1Char('/') + holder);
        out.append(s);
        claimed << rel;
    }

    claimed.sort();
    if (claimedRels) *claimedRels = claimed;
    return out;
}

bool onlyPlacedContent(const QString &modPath)
{
    const QStringList rels = relFiles(modPath);
    if (rels.isEmpty()) return false;
    QStringList claimed;
    sourcesFor(QStringLiteral("probe"), modPath, &claimed);
    const QSet<QString> taken(claimed.begin(), claimed.end());
    for (const QString &rel : rels) {
        if (taken.contains(rel)) continue;
        // A readme or a screenshot left over is not content: it does not make
        // the whole folder worth overlaying onto the install root.
        const QString n = QFileInfo(rel).fileName().toLower();
        if (n.endsWith(QLatin1String(".txt")) || n.endsWith(QLatin1String(".md")) ||
            n.endsWith(QLatin1String(".jpg")) || n.endsWith(QLatin1String(".png")) ||
            n.endsWith(QLatin1String(".url")) || n.endsWith(QLatin1String(".pdf")))
            continue;
        return false;
    }
    return true;
}

QStringList deployedPacks(const QString &gameRoot)
{
    if (gameRoot.isEmpty()) return {};
    const QDir packs(QDir(gameRoot).filePath(QString::fromLatin1(kDlcPacksRel)));
    if (!packs.exists()) return {};
    QStringList out;
    for (const QString &d : packs.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
        if (!bethesda_deploy::existingSpelling(packs.filePath(d),
                                               QString::fromLatin1(kPackFile)).isEmpty())
            out << d;
    out.sort();
    return out;
}

QByteArray dlcListWith(const QByteArray &vanilla, const QStringList &packs)
{
    // Never invent a list: the game's own 92 packs are named in its own
    // dlclist.xml, and a file that does not carry them leaves them unloaded.
    const int close = vanilla.lastIndexOf("</Paths>");
    if (vanilla.isEmpty() || close < 0) return {};

    QByteArray items;
    for (const QString &pack : packs) {
        const QByteArray entry = "dlcpacks:/" + pack.toUtf8() + "/";
        // Already there, in any of the spellings the scene writes
        // ("dlcpacks:/x/" and "dlcpacks:\x\" both appear in the wild).
        QByteArray back = entry;
        back.replace('/', '\\');
        if (vanilla.contains(entry) || vanilla.contains(back)) continue;
        items += "    <Item>" + entry + "</Item>\n";
    }
    if (items.isEmpty()) return vanilla;

    QByteArray out = vanilla;
    out.insert(close, items);
    return out;
}

Generated withGenerated(const QList<bethesda_deploy::DeploySource> &sources,
                        const QString &gameRoot, const QString &stagingDir)
{
    Generated made;
    made.sources = sources;
    made.packs   = deployedPacks(gameRoot);

    QDir(stagingDir).removeRecursively();
    if (made.packs.isEmpty()) return made;      // nothing to name

    if (!looseOverrideProven()) {
        made.blocked = QStringLiteral(
            "dlclist.xml was not written: it lives inside update.rpf, and whether OpenRPF reads a "
            "loose copy of it has not been verified on this install. The add-on packs are in place "
            "but the game will not load them until the list names them.");
        return made;
    }

    const QString listPath = QDir(gameRoot).filePath(QString::fromLatin1(kDlcListRel));
    QFile         seedFile(listPath);
    if (!seedFile.exists() || !seedFile.open(QIODevice::ReadOnly)) {
        made.blocked = QStringLiteral(
            "dlclist.xml was not written: there is none to add to. Extract it once from "
            "update.rpf with CodeWalker to %1, and it will be kept up to date from then on.")
                           .arg(QString::fromLatin1(kDlcListRel));
        return made;
    }
    const QByteArray vanilla = seedFile.readAll();
    seedFile.close();

    const QByteArray updated = dlcListWith(vanilla, made.packs);
    if (updated.isEmpty()) {
        made.blocked = QStringLiteral(
            "dlclist.xml was not written: %1 has no </Paths> to add to, so it is not a list this "
            "can extend. A wrong list would leave the game's own packs unloaded.")
                           .arg(QString::fromLatin1(kDlcListRel));
        return made;
    }
    if (updated == vanilla) return made;        // every pack already named

    // Count what we added, for the report.
    made.added = static_cast<int>(updated.count("<Item>") - vanilla.count("<Item>"));

    // Written into the staging dir at the path it is deployed to, then
    // deployed like any mod's file - so undeploy takes it back out and the
    // player's own copy comes back.
    const QString rel = QString::fromLatin1(kDlcListRel);
    const QString dst = QDir(stagingDir).filePath(rel);
    QDir().mkpath(QFileInfo(dst).absolutePath());
    QSaveFile f(dst);
    if (!f.open(QIODevice::WriteOnly)) {
        made.added   = 0;
        made.blocked = QStringLiteral("dlclist.xml could not be written to %1.").arg(dst);
        return made;
    }
    f.write(updated);
    if (!f.commit()) {
        made.added   = 0;
        made.blocked = QStringLiteral("dlclist.xml could not be written to %1.").arg(dst);
        return made;
    }

    bethesda_deploy::DeploySource s;
    s.label      = QStringLiteral("dlclist.xml");
    s.dir        = QFileInfo(dst).absolutePath();
    s.onlyFiles  = {QStringLiteral("dlclist.xml")};
    s.destSubdir = QFileInfo(rel).path();
    made.sources.append(s);
    return made;
}

} // namespace gtav
