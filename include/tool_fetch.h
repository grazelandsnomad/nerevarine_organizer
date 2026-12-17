#pragma once

// tool_fetch - one pinned download: xEdit 4.0.4, the build that cleans under
// Wine 11, fetched from its GitHub release and unpacked into the tools folder.
//
// Why 4.0.4 and why a download at all: QuickAutoClean is xEdit's, DynDOLOD
// will not run until the official masters have had it, and on 2026-12-16 two
// newer builds failed under Proton Experimental before this one worked - the
// 64-bit 4.1.5f at its module picker, the 32-bit 4.1.5f with an exception on
// start (tool_presets.h). Sending the user to a release page to find the one
// old asset that works is the step most likely to go wrong, so the asset is
// pinned here: tag, name, URL, size and SHA-256 (from one real download on
// 2026-12-17). Both are checked after the download; a changed asset fails
// closed and the user picks a folder instead.
//
// xEdit itself is never bundled, and DynDOLOD is never downloaded: its author
// asks that it be fetched from his site, so the organizer only points there.
//
// The download is the plain QNetworkAccessManager shape the Nexus client
// uses, written to a QSaveFile as it arrives; the unpack is 7z, the same
// extractor every archive install already needs.

#include <QString>

#include <functional>

class QNetworkAccessManager;
class QObject;

namespace tool_fetch {

struct Release {
    QString tag;
    QString assetName;
    QString url;
    qint64  size = 0;   // bytes, checked after the download
    QString sha256;     // lower-case hex, checked too; empty = size only
    QString folderName; // the folder under the tools root it unpacks into
};

const Release &xEdit404();

// Where downloaded tools live: "<user state>/tools" (user_state_paths.h).
QString defaultToolsRoot();

// Fetches `release.url` into `destFile`. `progress(received, total)` and
// `done(ok, error)` run on `context`'s thread; the file is committed only when
// the download completed with the pinned size, otherwise removed.
void download(QNetworkAccessManager &nam, const Release &release, const QString &destFile,
              QObject *context, std::function<void(qint64, qint64)> progress,
              std::function<void(bool, const QString &)> done);

// Unpacks `archive` into `destDir` with 7z. False with `error` filled when 7z
// is not installed or exits non-zero.
bool extract7z(const QString &archive, const QString &destDir, QString *error);

} // namespace tool_fetch
