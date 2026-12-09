#ifndef KID_CHECK_H
#define KID_CHECK_H

// kid_check - config files a distributor stopped reading where they sit.
//
// Keyword Item Distributor used to load every "*_KID.ini" it found in Data/.
// Version 5 only loads them from Data/KeywordItemDistributor/, and says so at
// the main menu:
//
//   Found 5 _KID.ini config(s) in the Data folder.
//   Keyword Item Distributor 5.0.1.1 only loads configs from
//   Data\KeywordItemDistributor.
//
// Nothing is broken and nothing crashes - the mod simply distributes none of
// its keywords, and the only sign is a box the user clicks past. Mods still
// ship those files at their own top level, because that is where they went
// for years, so the manager deploys them to Data/ and is right to: a mod's
// files go where the mod puts them. What the manager can do is notice, and
// name the mods, because the game's message names none of them.
//
// Deliberately quiet unless all three hold:
//
//   * a Keyword Item Distributor plugin is actually installed - without one
//     these files are inert, which is not a problem to report;
//   * it is version 5 or newer - on 4.x the files are exactly where they
//     belong and a warning would be the wrong advice;
//   * at least one "*_KID.ini" sits directly in Data/.
//
// The fix is in the MOD, not in the game folder: moving the files into a
// KeywordItemDistributor/ subfolder of the mod makes every future deploy put
// them in the right place. Moving the deployed copies instead would last
// until the next deploy.

#include "pe_info.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace kid_check {

// The folder version 5 reads, under Data/.
inline constexpr char16_t kConfigFolder[] = u"KeywordItemDistributor";

// One config in the wrong place, with the mod that put it there.
struct Stray {
    QString file;   // "BOOBIES_GENERAL_KID.ini", as it sits in Data/
    QString mod;    // the mod that deployed it; empty when the manifest has none
};

struct Facts {
    // The installed distributor's own version, from its SKSE record. Invalid
    // when no such plugin is installed.
    pe_info::Version plugin;
    // "*_KID.ini" directly in Data/, file names only, sorted.
    QStringList      loose;
    // Lowercased Data-relative path -> the mod that deployed it, as the
    // deploy manifest records it.
    QHash<QString, QString> owners;
};

struct Findings {
    pe_info::Version plugin;
    QList<Stray>     stray;
    // The mods behind those rows, each once, in the order they first appear.
    QStringList mods() const;
    bool empty() const { return stray.isEmpty(); }
};

// List the loose configs. FS-touching but path-explicit, like skse_check:
// `dataDir` is the game's Data/, `kidVersion` is what the caller already read
// out of the plugin records so this does not open every DLL a second time.
Facts gather(const QString &dataDir, const QHash<QString, QString> &owners,
             const pe_info::Version &kidVersion);

// The verdict. Ordered by mod, then file, so the dialog is stable.
Findings evaluate(const Facts &facts);

} // namespace kid_check

#endif // KID_CHECK_H
