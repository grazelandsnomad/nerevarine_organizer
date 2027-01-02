#include "skse_check.h"
#include "pe_info.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace skse_check {
namespace {

quint32 le32(const QByteArray &b, int at)
{
    const auto *p = reinterpret_cast<const quint8 *>(b.constData()) + at;
    return quint32(p[0]) | (quint32(p[1]) << 8)
         | (quint32(p[2]) << 16) | (quint32(p[3]) << 24);
}

// Formats 1 and 2 are what the address library shipped for every runtime up
// to 1.6.1179, and what every plugin released so far was compiled to read.
// Anything past that is a format the older builds refuse.
constexpr int kLastWidelyReadFormat = 2;

// A file stamp before this is not a date (a DOS-stamped zip says 1980, an
// empty one 1970) - the same gate pe_info puts on a linker stamp.
constexpr qint64 kYear2000 = 946684800;      // 2000-01-01T00:00:00Z

// SKSE's own cut-off, from skse64 PluginManager.cpp (2.3.1): an
// address-library plugin that does not set kVersionIndependentEx_AddressLibraryV5
// is refused outright when its linker stamp falls before this, and trusted
// to read the new encoding when it falls after. Reproduced rather than
// guessed at, so the report says what the script extender will do; a later
// SKSE moving it means moving this.
constexpr qint64 kSkseTrustsBuildsFrom = 1748217600;   // 2025-05-26T00:00:00Z

} // namespace

Database parseAddressLibraryHeader(const QByteArray &head, const QString &file)
{
    Database db;
    db.file = file;
    if (head.size() < 20) return db;

    // format, then the four parts of the runtime it describes:
    //   1 1 5 97 0   ->  format 1, Skyrim 1.5.97
    //   2 1 6 1170 0 ->  format 2, Skyrim 1.6.1170
    //   5 1 7 99 0   ->  format 5, Skyrim 1.7.99
    const quint32 format = le32(head, 0);
    if (format == 0 || format > 64) return db;   // not a database header

    db.format         = int(format);
    db.runtime.major  = int(le32(head, 4));
    db.runtime.minor  = int(le32(head, 8));
    db.runtime.build  = int(le32(head, 12));
    db.runtime.sub    = int(le32(head, 16));
    db.runtime.valid  = true;
    return db;
}

namespace {

pe_info::Info readPe(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return pe_info::read(f.readAll());
}

} // namespace

Facts gather(const QString &gameExePath, const QString &gameRoot,
             const QString &pluginsDir, const QHash<QString, QString> &owners)
{
    Facts facts;

    if (QFileInfo::exists(gameExePath)) {
        const pe_info::Info gi = readPe(gameExePath);
        facts.game      = gi.fileVersion;
        facts.gameBuilt = gi.built;
    }
    // Without a version for the game there is nothing to compare against, and
    // reading nine DLLs to reach that conclusion would be wasted work.
    if (!facts.game.valid) return facts;

    // The script extender names the runtime it hooks in its own file name,
    // which is the only place that number is written down.
    const QDir rootDir(gameRoot);
    for (const QString &dll : rootDir.entryList(
             { QStringLiteral("*se64_*_*_*.dll"), QStringLiteral("*se_*_*_*.dll") },
             QDir::Files, QDir::Name)) {
        const pe_info::Version v = pe_info::runtimeFromLoaderName(dll);
        if (!v.valid) continue;
        facts.loaderFile    = dll;
        facts.loaderRuntime = v;
        break;
    }
    facts.loaderExeMissing =
        rootDir.entryList({ QStringLiteral("*se64_loader.exe"),
                            QStringLiteral("*se_loader.exe") },
                          QDir::Files, QDir::Name)
            .isEmpty();

    const QDir plugins(pluginsDir);
    if (!plugins.exists()) return facts;

    for (const QString &bin : plugins.entryList({ QStringLiteral("version*.bin") },
                                                QDir::Files, QDir::Name)) {
        QFile f(plugins.filePath(bin));
        if (!f.open(QIODevice::ReadOnly)) continue;
        Database db = parseAddressLibraryHeader(f.read(20), bin);
        if (!db.valid()) continue;
        db.stamp = QFileInfo(f).lastModified();
        facts.databases.append(db);
        if (db.stamp.isValid()
            && (!facts.newestDatabase.isValid() || db.stamp > facts.newestDatabase))
            facts.newestDatabase = db.stamp;
    }

    for (const QString &dll : plugins.entryList({ QStringLiteral("*.dll") },
                                                QDir::Files, QDir::Name)) {
        const pe_info::Info pi = readPe(plugins.filePath(dll));
        Plugin p;
        p.file     = dll;
        p.built    = pi.built;
        p.declared = pi.skse;
        p.mod      = owners.value(QStringLiteral("skse/plugins/") + dll.toLower());
        facts.plugins.append(p);
    }

    return facts;
}

Findings evaluate(const Facts &facts)
{
    Findings out;
    out.game          = facts.game;
    out.loaderFile    = facts.loaderFile;
    out.loaderRuntime = facts.loaderRuntime;

    // No version for the game means nothing to compare anything against, and
    // a guess would put mods on a list for no reason.
    if (!facts.game.valid) return out;

    // The script extender itself names the runtime it hooks. When that is not
    // the runtime on disk, the game was updated and SKSE was not, and every
    // other finding below would be noise on top of it. When plugins are
    // deployed but no extender (or no loader executable) sits in the game
    // folder at all, Start silently degrades to the game's launcher and none
    // of those plugins load - flag that instead of letting it pass in silence.
    out.pluginCount = facts.plugins.size();
    if (facts.loaderRuntime.valid && !facts.loaderRuntime.sameRuntime(facts.game))
        out.loaderMismatch = true;
    else if (!facts.plugins.isEmpty()
             && (!facts.loaderRuntime.valid || facts.loaderExeMissing))
        out.missingLoader = true;

    // Only plugins that say they use the address library are part of this. A
    // plugin with no version record at all says nothing, and silence is not
    // evidence: it is left alone rather than assumed guilty.
    const bool anyAddressLibrary =
        std::any_of(facts.plugins.begin(), facts.plugins.end(),
                    [](const Plugin &p) { return p.declared.usesAddressLibrary(); });
    if (!anyAddressLibrary) return out;

    const Database *db = nullptr;
    for (const Database &d : facts.databases)
        if (d.valid() && d.runtime.sameRuntime(facts.game)) { db = &d; break; }
    if (!db) {
        out.missingDatabase = true;
        return out;
    }
    out.databaseFormat = db->format;

    // A format the released plugins all read. Their age is then their own
    // business and none of ours.
    if (db->format <= kLastWidelyReadFormat) return out;

    // The first runtime this format shipped for, as far as the disk knows.
    // Usually the game itself; after an update that kept the format, an older
    // one - and then "built before the game" is the wrong question.
    pe_info::Version since = facts.game;
    for (const Database &d : facts.databases)
        if (d.valid() && d.format == db->format && d.runtime.olderRuntime(since))
            since = d.runtime;
    out.formatSince = since;
    const bool inherited = !since.sameRuntime(facts.game);

    // The author saying the plugin reads this format: any declared runtime
    // from `since` on. build == 0 is a placeholder, not a runtime: no Skyrim
    // was ever 1.0.0, and several plugins park that value there once an
    // independence flag makes the list advisory.
    const auto readsThisFormat = [&since](const Plugin &p) {
        for (const pe_info::Version &v : p.declared.compatibleVersions)
            if (v.build > 0 && !v.olderRuntime(since)) return true;
        return false;
    };
    // Not the V5 flag, deliberately. A binary patch can set that flag on a
    // DLL without rebuilding it - the unofficial Immersive Equipment Displays
    // patch does exactly that and keeps its 2023 linker stamp - so taking it
    // as a date would put the format's arrival three years before it existed
    // and leave the rule below with nothing to catch. A declared runtime is
    // the honest witness: it names a version that had to exist at build time.
    const auto datesThisFormat = [&readsThisFormat](const Plugin &p) {
        return readsThisFormat(p);
    };

    // Anchored on the game's own build stamp: a plugin compiled before the
    // game version existed was not compiled for it. The database file's stamp
    // stands in when the executable carries no usable one, since that file is
    // the thing the plugin has to read.
    QDateTime anchor =
        facts.gameBuilt.isValid() ? facts.gameBuilt : facts.newestDatabase;
    if (inherited) {
        // The format predates this executable, and "built before the game"
        // would list every build from the gap. Pull the line back to the
        // earliest date the format is known to have existed by - the
        // same-format databases' own stamps, and the build of any plugin that
        // declares a runtime of this format - and only ever back: a stamp
        // from a copy says when it was copied, which is later.
        for (const Database &d : facts.databases) {
            if (d.format != db->format || !d.stamp.isValid()
                || d.stamp.toSecsSinceEpoch() < kYear2000) continue;
            if (!anchor.isValid() || d.stamp < anchor) anchor = d.stamp;
        }
        for (const Plugin &p : facts.plugins) {
            if (!p.declared.usesAddressLibrary() || !datesThisFormat(p)
                || !p.built.isValid()) continue;
            if (!anchor.isValid() || p.built < anchor) anchor = p.built;
        }
    }
    out.anchor = anchor;
    if (!anchor.isValid()) return out;

    const auto record = [&out](const Plugin &p, Stale::Outcome outcome) {
        Stale s;
        s.mod     = p.mod;
        s.file    = p.file;
        s.built   = p.built;
        s.outcome = outcome;
        // Every real runtime left in the record is older than `since`; the
        // first is the one quoted.
        for (const pe_info::Version &v : p.declared.compatibleVersions)
            if (v.build > 0) { s.declaredFor = v; break; }
        out.stale.append(s);
        if (outcome == Stale::Outcome::RefusedBySkse) ++out.refused;
        else                                          ++out.stopping;
    };

    for (const Plugin &p : facts.plugins) {
        if (!p.declared.usesAddressLibrary()) continue;
        // The script extender's own flag, and the author's own runtime list.
        if (p.declared.readsAddressLibraryV5()) continue;
        if (readsThisFormat(p)) continue;

        // Built before the script extender's cut-off and not claiming the new
        // encoding: it never gets as far as reading a database, whatever its
        // own code could do with one.
        if (p.built.isValid()
            && p.built.toSecsSinceEpoch() < kSkseTrustsBuildsFrom) {
            record(p, Stale::Outcome::RefusedBySkse);
            continue;
        }

        if (!p.built.isValid() || p.built >= anchor) continue;
        record(p, Stale::Outcome::StopsTheGame);
    }

    std::sort(out.stale.begin(), out.stale.end(),
              [](const Stale &a, const Stale &b) {
                  if (a.mod != b.mod) return a.mod.localeAwareCompare(b.mod) < 0;
                  return a.file < b.file;
              });
    return out;
}

} // namespace skse_check
