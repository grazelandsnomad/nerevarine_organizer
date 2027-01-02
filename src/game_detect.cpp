#include "game_detect.h"

#include "game_adapter.h"
#include "game_profiles.h"
#include "game_runtime.h"
#include "pe_info.h"
#include "settings.h"
#include "store_scan.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <utility>

namespace game_detect {

namespace {

QString key(const QString &gameId, const char *suffix)
{
    return QStringLiteral("gamedetect/") + gameId + QLatin1Char('/')
           + QLatin1String(suffix);
}

// "1.7.104.0" back into a Version. The only writer is toString(), so this is
// deliberately strict: anything else is a cache entry we do not trust.
pe_info::Version versionFromString(const QString &s)
{
    pe_info::Version v;
    if (s.isEmpty()) return v;
    const QStringList parts = s.split(QLatin1Char('.'));
    if (parts.size() != 4) return v;
    bool ok = true;
    const int ma = parts[0].toInt(&ok); if (!ok) return v;
    const int mi = parts[1].toInt(&ok); if (!ok) return v;
    const int bu = parts[2].toInt(&ok); if (!ok) return v;
    const int su = parts[3].toInt(&ok); if (!ok) return v;
    v.major = ma; v.minor = mi; v.build = bu; v.sub = su;
    v.valid = true;
    return v;
}

// An exe found through the app's own records beats anything the stores say:
// it survives renames, hand-copied installs and layouts no name grid covers.
// The same discipline GameProfileRegistry::detectStore already follows - only
// what is on disk counts, so every candidate is existence-checked.
QString recordedExe(const GameAdapter *a)
{
    const QString id = a->id();

    const QString stored = Settings::gameExePath(id);
    if (!stored.isEmpty() && QFileInfo::exists(stored)) return stored;

    // A recorded Data dir names the install just as well; the exe sits beside
    // it, one level up for the usual "<root>/Data" shape.
    const QString data = Settings::dataDir(id);
    if (!data.isEmpty() && QFileInfo::exists(data)) {
        const auto    layout = a->steamLayout();
        const QString root   = QFileInfo(data).absolutePath();
        for (const QString &exe : QStringList{layout.exe} + layout.otherExes) {
            if (exe.isEmpty()) continue;
            const QString path = root + QLatin1Char('/') + exe;
            if (QFileInfo::exists(path)) return path;
        }
        // The Data dir itself is still proof the game is there, even when we
        // cannot name its exe (OpenMW and the Unreal titles have no SteamLayout).
        return data;
    }

    // OpenMW and OpenGothic are played through an engine binary the profile
    // records instead of a game exe.
    const QString engine = Settings::openmwPath(id);
    if (!engine.isEmpty() && QFileInfo::exists(engine)) return engine;

    return {};
}

// locateInSteam's logic with the library roots handed in, so the whole sweep
// reads libraryfolders.vdf once instead of twice per game.
QString steamExe(const GameAdapter *a, const Roots &roots)
{
    const auto layout = a->steamLayout();
    if (layout.exe.isEmpty()) return {};
    // The program as each depot spells it, the native one first
    // (SteamLayout::otherExes); the first on disk wins.
    QStringList exes{layout.exe};
    for (const QString &e : layout.otherExes)
        if (!e.isEmpty()) exes << e;

    // The app's own manifest first: Steam writes "installdir" there and uses
    // it itself, so it is right even when the folder was renamed.
    const QString appId = a->steamAppId();
    if (!appId.isEmpty()) {
        const QString dir = store_scan::steamAppInstallPath(roots.steamAppsDirs, appId);
        if (!dir.isEmpty())
            for (const QString &exe : std::as_const(exes)) {
                const QString path = dir + QLatin1Char('/') + exe;
                if (QFileInfo::exists(path)) return path;
            }
    }

    if (layout.folder.isEmpty()) return {};
    QStringList folders{layout.folder};
    // Some library snapshots drop the trailing " goty" from Bethesda's
    // "Fallout 3 goty" folder.
    if (layout.folder.endsWith(QLatin1String(" goty"), Qt::CaseInsensitive)) {
        QString alt = layout.folder;
        alt.chop(5);
        folders << alt;
    }
    for (const QString &root : roots.steamCommonDirs)
        for (const QString &folder : std::as_const(folders))
            for (const QString &exe : std::as_const(exes)) {
                const QString path = root + QLatin1Char('/') + folder + QLatin1Char('/') + exe;
                if (QFileInfo::exists(path)) return path;
            }
    return {};
}

// Heroic's own records first, then the folder grid - but only across roots
// that exist, which on the usual machine is none of them and skips the whole
// 8-roots-by-5-spellings brute force.
QString gogExe(const GameAdapter *a, const Roots &roots)
{
    const QList<GameAdapter::GogLayout> candidates = a->gogLayouts();
    if (candidates.isEmpty()) return {};

    for (const store_scan::HeroicInstall &h : roots.heroic) {
        QStringList names{QFileInfo(h.installPath).fileName()};
        if (const auto it = roots.heroicTitles.constFind(h.appName);
            it != roots.heroicTitles.constEnd()) {
            if (!it->title.isEmpty())      names << it->title;
            if (!it->folderName.isEmpty()) names << it->folderName;
        }
        for (const GameAdapter::GogLayout &gi : candidates) {
            bool hit = false;
            for (const QString &n : std::as_const(names))
                if (store_scan::titleMatches(gi.folder, n)) { hit = true; break; }
            if (!hit) continue;
            const QString path = h.installPath + QLatin1Char('/') + gi.exe;
            if (QFileInfo::exists(path)) return path;
        }
    }

    if (roots.gogRoots.isEmpty()) return {};
    for (const GameAdapter::GogLayout &gi : candidates) {
        if (gi.exe.isEmpty()) continue;
        const QStringList folderVariants = {
            gi.folder,
            gi.folder.toUpper(),
            gi.folder.toLower(),
            QString(gi.folder).replace(QLatin1Char(' '), QLatin1Char('_')),
            QString(gi.folder).replace(QLatin1Char(' '), QLatin1Char('_')).toLower(),
        };
        for (const QString &root : roots.gogRoots)
            for (const QString &folder : folderVariants) {
                const QString path = root + QLatin1Char('/') + folder
                                     + QLatin1Char('/') + gi.exe;
                if (QFileInfo::exists(path)) return path;
            }
    }
    return {};
}

// Does this profile already hold mods? One directory open, and only for a
// game the user has actually configured - an unconfigured game has no mods
// dir to open. Keeps a modded game in the detected section when its install
// has moved or gone.
bool profileHasMods(const QString &gameId)
{
    const QString dir = Settings::modsDirFor(gameId);
    if (dir.isEmpty()) return false;
    QDir d(dir);
    if (!d.exists()) return false;
    return !d.isEmpty(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
}

} // namespace

QStringList existingGogRoots()
{
    const QString home = QDir::homePath();
    const QStringList candidates = {
        home + QStringLiteral("/Games/Heroic"),
        home + QStringLiteral("/GOG Games"),
        home + QStringLiteral("/Games/GOG Games"),
        home + QStringLiteral("/games/Heroic"),
        home + QStringLiteral("/games/GOG Games"),
        QStringLiteral("/mnt/games/Heroic"),
        QStringLiteral("/mnt/games/GOG Games"),
        QStringLiteral("/mnt/games/GOG"),
    };
    QStringList out;
    for (const QString &c : candidates)
        if (QFileInfo(c).isDir()) out << c;
    return out;
}

Roots gatherRoots()
{
    Roots r;
    r.steamAppsDirs = store_scan::steamLibraryRoots();
    for (const QString &lib : std::as_const(r.steamAppsDirs)) {
        const QString common = lib + QStringLiteral("/common");
        if (QFileInfo(common).isDir() && !r.steamCommonDirs.contains(common))
            r.steamCommonDirs << common;
    }
    const QStringList heroicDirs = store_scan::heroicConfigDirs();
    r.heroic       = store_scan::heroicInstalls(heroicDirs);
    r.heroicTitles = store_scan::heroicTitles(heroicDirs);
    r.gogRoots     = existingGogRoots();
    return r;
}

Result probe(const GameAdapter *a, const Roots &roots)
{
    Result out;
    if (!a) return out;

    out.hasMods = profileHasMods(a->id());

    // An OpenGothic profile records TWO paths, and only one of them is the
    // game: the "exe" is the engine, which the user builds from source and
    // keeps wherever they built it, and the data dir is Gothic II itself.
    // The engine outlives the game and says nothing about it - a profile
    // here had a 277 MB Gothic2Notr sitting in an OpenGothic build folder
    // long after /mnt/.../Gothic 2 Gold was deleted, and the game read as
    // installed on the strength of it. So the recorded exe does not answer
    // for these, the recorded game root does, and when neither is there the
    // store search below still runs: Gothic II has a Steam app and three GOG
    // layouts, and a real copy is found exactly as before.
    //
    // The mirror of Result::runtimePresent, which tracks the same split for
    // nv-rs with the two the other way round.
    //
    // exePath then names the game root rather than a program, which is what
    // recordedExe already returns for OpenMW and the Unreal titles (there is
    // no exe to name), and nothing outside the Skyrim version read uses it.
    QString exe;
    if (a->isOpenGothic()) {
        const QString root = Settings::dataDir(a->id());
        if (!root.isEmpty() && QFileInfo::exists(root)) exe = root;
    } else {
        exe = recordedExe(a);
    }
    if (exe.isEmpty()) exe = steamExe(a, roots);
    if (exe.isEmpty()) exe = gogExe(a, roots);
    // Lutris keeps its own ymls and is cheap next to the GOG grid, but it is
    // still per-game file reading, so it only runs for a game nothing else
    // accounted for.
    if (exe.isEmpty()) {
        const QString lutris = GameProfileRegistry::findLutrisGameExe(a->id());
        if (!lutris.isEmpty() && QFileInfo::exists(lutris)) exe = lutris;
    }

    if (exe.isEmpty()) {
        out.presence = Presence::Missing;
        return out;
    }
    out.presence = Presence::Installed;
    out.exePath  = exe;
    return out;
}

QHash<QString, Result> sweep(const QList<const GameAdapter *> &games,
                             const Roots &roots)
{
    QHash<QString, Result> out;

    // One version read per executable, not per adapter: SE and AE name the
    // same 37 MB file and would otherwise read it twice.
    QHash<QString, pe_info::Version> versionByExe;

    for (const GameAdapter *a : games) {
        if (!a) continue;
        Result r = probe(a, roots);
        // A separate engine (nv-rs) there or not: cheap, a folder stat.
        r.runtimePresent = a->runtimePresent();

        if (a->editionNeedsRuntime() && r.presence == Presence::Installed
            && !r.exePath.isEmpty()) {
            const auto it = versionByExe.constFind(r.exePath);
            if (it != versionByExe.constEnd()) {
                r.runtime = *it;
            } else {
                const QFileInfo fi(r.exePath);
                r.runtime = game_runtime::probe(fi.absolutePath(), fi.fileName(),
                                                QString()).game;
                versionByExe.insert(r.exePath, r.runtime);
            }
            // An unreadable version leaves editionMatches true: never hide a
            // game because a file could not be read.
            r.editionMatches = a->editionMatchesRuntime(r.runtime);
        }

        out.insert(a->id(), r);
    }
    return out;
}

QHash<QString, Result> loadCache()
{
    QHash<QString, Result> out;
    QSettings s;
    s.beginGroup(QStringLiteral("gamedetect"));
    const QStringList ids = s.childGroups();
    s.endGroup();

    for (const QString &id : ids) {
        Result r;
        // Absent or unparseable presence reads as Unknown, which the menu
        // treats as "show it". See the Defaults note in game_detect.h.
        const int p = s.value(key(id, "presence"), int(Presence::Unknown)).toInt();
        r.presence = (p == int(Presence::Installed))  ? Presence::Installed
                   : (p == int(Presence::Missing))    ? Presence::Missing
                                                      : Presence::Unknown;
        r.exePath        = s.value(key(id, "exe_path")).toString();
        r.hasMods        = s.value(key(id, "has_mods"), false).toBool();
        r.editionMatches = s.value(key(id, "edition_matches"), true).toBool();
        r.runtimePresent = s.value(key(id, "runtime_present"), true).toBool();

        // The version is only trustworthy while the file it was read from is
        // the same one. A reinstall or a patch moves either, and then we drop
        // back to Unknown rather than report a stale build number.
        const QString ver = s.value(key(id, "runtime")).toString();
        if (!ver.isEmpty() && !r.exePath.isEmpty()) {
            const QFileInfo fi(r.exePath);
            const qint64 size  = s.value(key(id, "exe_size"), -1).toLongLong();
            const qint64 mtime = s.value(key(id, "exe_mtime"), -1).toLongLong();
            if (fi.exists() && fi.size() == size
                && fi.lastModified().toMSecsSinceEpoch() == mtime)
                r.runtime = versionFromString(ver);
            else
                r.presence = Presence::Unknown;   // ask again, do not guess
        }
        out.insert(id, r);
    }
    return out;
}

void saveCache(const QHash<QString, Result> &results)
{
    QSettings s;
    for (auto it = results.constBegin(); it != results.constEnd(); ++it) {
        const QString  &id = it.key();
        const Result   &r  = it.value();
        s.setValue(key(id, "presence"),        int(r.presence));
        s.setValue(key(id, "exe_path"),        r.exePath);
        s.setValue(key(id, "has_mods"),        r.hasMods);
        s.setValue(key(id, "edition_matches"), r.editionMatches);
        s.setValue(key(id, "runtime_present"), r.runtimePresent);
        if (r.runtime.valid && !r.exePath.isEmpty()) {
            const QFileInfo fi(r.exePath);
            s.setValue(key(id, "runtime"),   r.runtime.toString());
            s.setValue(key(id, "exe_size"),  fi.size());
            s.setValue(key(id, "exe_mtime"), fi.lastModified().toMSecsSinceEpoch());
        } else {
            s.remove(key(id, "runtime"));
            s.remove(key(id, "exe_size"));
            s.remove(key(id, "exe_mtime"));
        }
    }
}

} // namespace game_detect
