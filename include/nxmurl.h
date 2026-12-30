#pragma once

#include <QString>
#include <QStringList>

#include <expected>
#include <optional>

// Parser for Nexus' nxm:// and nxms:// protocol URLs. nxms:// is the SSL/CDN
// variant (premium + some standard downloads); drop it and KDE/KIO throws
// "Unknown protocol: nxms" on click.

struct NxmTarget {
    QString game;       // lowercased game slug ("morrowind", etc.)
    int     modId   = 0;
    qint64  fileId  = 0;   // Nexus file ids are nearing INT_MAX
    QString key;        // signed download key (empty for non-premium)
    QString expires;    // signed download expiry (empty for non-premium)
};

// On failure, returns a short reason: "invalid-scheme" (not nxm/nxms),
// "invalid-path" (not /mods/{id}/files/{id}), "invalid-ids" (non-numeric id).
std::expected<NxmTarget, QString> parseNxmUrl(const QString &rawUrl);

// The first protocol URL among a process's arguments, or empty.
//
// Lives here, beside the parser, because the two have to agree on which
// schemes count. They did not: the handler registers nxm AND nxms and the
// parser accepts both, while the argument scan in main() tested only
// "nxm://" - so a real nxms:// link was dropped without a word and the click
// merely opened a window.
QString nxmUrlFromArgs(const QStringList &args);

// -- Nexus *web* (mod-page) URLs -------------------------------------------
//
// Different shape from the nxm:// URL above: game is a path segment, not the
// host, and there's no /files/ tail. This is the form stored in
// ModRole::NexusUrl: https://www.nexusmods.com/{game}/mods/{modId}
// Parsing was duplicated in ~a dozen places; this is the one home for it.

struct NexusModRef {
    QString game;        // lowercased game slug ("morrowind", etc.)
    int     modId = 0;
};

// Parse a Nexus mod-page URL into {game, modId}. Accepts ".../{game}/mods/{id}"
// with any trailing segments, query or fragment (?tab=files, /files, #section).
// nullopt when not a mod-page shape or the id isn't numeric. game is lowercased.
std::optional<NexusModRef> parseNexusModUrl(const QString &rawUrl);

// True when the stored page URL is a Nexus mod page. A row's URL can also be
// a Bethesda.net Creation page (creations.h), which no Nexus action fits:
// every Nexus-only entry point asks this, not "is the URL non-empty".
bool isNexusModUrl(const QString &rawUrl);

// Inverse of parseNexusModUrl, and the one home for the
// "https://www.nexusmods.com/%1/mods/%2" template.
QString nexusModUrl(const QString &game, int modId);
