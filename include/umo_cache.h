#pragma once

// umo_cache - reading what umo has already downloaded, so a Modding-OpenMW
// modlist does not have to be fetched twice.
//
// umo (gitlab.com/modding-openmw/umo) is the usual way to install a
// momw modlist. It downloads every mod into an archive-cache and tracks it in
// a cache.db. GitHub issue #4 asks that we use those archives rather than make
// the user download them all again.
//
// -- The layout, and why the names are the hard part -------------------
//
// From umo's own src/helper.py:
//
//     <cache dir>/archive-cache/<sanitize(mod.name)>/<sanitize(file_name)>.archive
//     ...                      /<sanitize(mod.name)>/<sanitize(file_name)>_<version>.archive
//
// with sanitize() deleting every one of:  space - _ ( ) ' . :
//
// Two things follow, and both shape this module:
//
//   * EVERY file is called ".archive", whatever it really is. That part is
//     already handled elsewhere: InstallController routes on the container
//     sniffed from the leading bytes (archive_magic), not on the extension,
//     because CDN downloads arrive extensionless anyway.
//
//   * The names are LOSSY and cannot be reversed. "Patch for Purists" is
//     PatchforPurists on disk. Worse, the folder and the file sanitize two
//     DIFFERENT strings: the folder is the mod's name, the file is the
//     download's file_name, and momw does not always spell them alike -
//     "Jammings Off" has file_name "Jammings_off", giving the real path
//     JammingsOff/Jammingsoff.archive. Deriving one from the other is wrong.
//
// So the names come from umo instead. `umo cache dump <modlist>` writes the
// mod records as JSON on stdout (umo's src/subcmds.py), each carrying the real
// name, the mod's page URL, its category and its plugins. That is the
// difference between a row called PatchforPurists with no mod page and one
// called "Patch for Purists" that still checks for updates.
//
// Driving umo's CLI rather than reading cache.db is deliberate: the database
// is sqlite holding JSON documents, which would mean a Qt6::Sql dependency in
// the AppImage and in every packaging target, to read a schema umo treats as
// internal. Anyone who has an archive-cache has umo.
//
// -- This module is pure ------------------------------------------------
//
// Text in, structs out. No QProcess, no filesystem, no dialogs, so all of it
// is testable with umo nowhere near the machine - which matters, because it
// is not installed on the one this was written on. ImportFlow runs umo and
// does the asking.

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace umo_cache {

// umo's own name mangling, from src/helper.py:sanitize. Deletes each of
// " -_()'.:" and keeps everything else, case included.
QString sanitize(const QString &name);

// Where a download lands under archive-cache, relative to it.
//   modName  - the mod's real name (the FOLDER is sanitized from this)
//   fileName - download_info.file_name (the FILE is sanitized from this)
//   version  - optional; umo appends "_<version>" before the extension
// Empty when either name sanitizes away to nothing, rather than returning a
// path that would point at the archive-cache root.
QString archiveRelPath(const QString &modName, const QString &fileName,
                       const QString &version = QString());

// What `umo info` tells us. Empty cacheDir means the output was not umo's.
struct Paths {
    QString cacheDir;   // "cache dir:"    e.g. ~/.cache/umomwd
    QString basePath;   // "basepath dir:" where umo installs, not used to read
    QString version;    // "version:"      e.g. umo-0.4.15
    bool    isValid() const { return !cacheDir.isEmpty(); }
    QString archiveCacheDir() const;   // cacheDir + "/archive-cache"
};

// Parse `umo info`. It prints tab-padded "label: value" lines and a few other
// things around them (Nexus account info, a warning), so unknown lines are
// ignored rather than being an error.
Paths parseInfo(const QString &out);

// Where umo keeps its cache when it cannot be asked: $UMO_CONF_DIR's
// neighbour, else platformdirs' user_cache_dir("umomwd") = ~/.cache/umomwd.
QString defaultCacheDir();

// One download of one mod.
struct Archive {
    QString fileName;   // as momw spells it, e.g. "Jammings_off"
    QString relPath;    // JammingsOff/Jammingsoff.archive
};

// One mod of a modlist, in the order the list gives.
struct Mod {
    QString     name;       // "Patch for Purists"
    QString     url;        // its page; may be a RELATIVE momw path, see below
    QString     category;   // "PatchesFixesandConsistency"
    QString     dir;        // momw's own folder name for it
    QString     slug;
    QString     nexusId;    // umo adds this; absent from momw's own data
    QStringList dataPaths;
    QStringList plugins;
    QList<Archive> archives;

    // A momw list is not only mods: four of the thirty-one entries in
    // i-heart-vanilla are instructions ("Buy and Install Morrowind", "Install
    // OpenMW") with a null file_name and a relative url. Those have no
    // archive and must not become rows.
    bool isDownloadable() const { return !archives.isEmpty(); }
};

// Parse `umo cache dump <modlist>`: a JSON array of mod records, in list
// order. Returns empty and sets `error` when the text is not that - an
// unknown modlist makes umo print nothing at all, which is the common case
// and must read as "no such list", not as a parse failure.
QList<Mod> parseDump(const QByteArray &json, QString *error = nullptr);

// Whether a Mod::url can be handed to the installer as a mod-page hint.
// momw uses relative paths for its own pages ("/getting-started/install/"),
// and a relative string would be parsed as nothing useful.
bool isUsableModPageUrl(const QString &url);

// One mod of the list as the import will offer it.
struct Pick {
    Mod         mod;
    QStringList paths;      // the archives found, in the mod's own order
    bool        complete = false;   // every archive this mod needs was found
};

// Match a parsed modlist against what is actually in the cache.
//
// `find` is given an archive's path relative to archive-cache and answers
// with the absolute path it is at, or empty. Taking it as a callback is what
// keeps this testable with no filesystem: the caller is the one that knows
// umo may have written `<base>_<version>.archive` instead of `<base>.archive`
// and has to look for both.
//
// Entries that are instructions rather than mods are dropped; everything else
// is kept IN LIST ORDER, incomplete ones included, so the caller can show
// them greyed rather than silently leaving them out of a curated list.
QList<Pick> resolve(const QList<Mod> &mods,
                    const std::function<QString(const QString &relPath)> &find);

} // namespace umo_cache
