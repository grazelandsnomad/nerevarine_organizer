#include "kid_check.h"
#include "pe_info.h"

#include <QDir>

#include <algorithm>

namespace kid_check {
namespace {

// Version 5 is where the configs moved. 4.x reads Data/ and must not be
// warned about; the exact 5.x that changed it is not worth pinning down,
// since a 5.0.0 reading Data/ would still be happy with the files in the
// folder 5.0.1 wants.
constexpr int kConfigFolderSinceMajor = 5;

} // namespace

QStringList Findings::mods() const
{
    QStringList out;
    for (const Stray &s : stray)
        if (!s.mod.isEmpty() && !out.contains(s.mod)) out << s.mod;
    return out;
}

Facts gather(const QString &dataDir, const QHash<QString, QString> &owners,
             const pe_info::Version &kidVersion)
{
    Facts facts;
    facts.plugin = kidVersion;
    facts.owners = owners;

    // Only the top level: a config already inside KeywordItemDistributor/ is
    // where it belongs, and one in some other subfolder was never read.
    facts.loose = QDir(dataDir).entryList({ QStringLiteral("*_KID.ini") },
                                          QDir::Files, QDir::Name);
    return facts;
}

Findings evaluate(const Facts &facts)
{
    Findings out;
    out.plugin = facts.plugin;

    // No distributor, or one that still reads Data/: these files are either
    // inert or exactly where they should be.
    if (!facts.plugin.valid) return out;
    if (facts.plugin.major < kConfigFolderSinceMajor) return out;
    if (facts.loose.isEmpty()) return out;

    for (const QString &file : facts.loose) {
        Stray s;
        s.file = file;
        s.mod  = facts.owners.value(file.toLower());
        out.stray.append(s);
    }

    std::sort(out.stray.begin(), out.stray.end(),
              [](const Stray &a, const Stray &b) {
                  if (a.mod != b.mod) return a.mod.localeAwareCompare(b.mod) < 0;
                  return a.file < b.file;
              });
    return out;
}

} // namespace kid_check
