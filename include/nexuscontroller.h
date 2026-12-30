#pragma once

#include "deps_resolver.h" // for deps::ClassifiedDep in signal
#include "nexusclient.h"   // for NexusClient::FileEntry in signal

#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUuid>

#include <functional>
#include <memory>

// Orchestration layer between MainWindow and NexusClient.
//
// NexusClient is a thin per-request wrapper (QNetworkRequest in,
// QNetworkReply* out). NexusController drives multi-request flows like
// "check every installed mod for a newer version".
//
// Never touches widgets: it signals out (updateFoundForItem,
// checkUpdatesFinished) and MainWindow's slots do the QListWidget work. A row
// is named by its id (mod_row::rowId), echoed back unchanged; the window
// resolves it to a row when the reply lands, and a row that is gone by then
// resolves to nothing. The controller never holds an item.

class NexusController : public QObject
{
    Q_OBJECT
public:
    explicit NexusController(NexusClient *client, QObject *parent = nullptr);

    struct CheckTarget {
        QUuid            row;    // mod_row::rowId, echoed back in signals
        QString          game;
        int              modId;
        // The file the row was installed from (ModRole::NexusFileId), or 0.
        // Non-zero also asks the page's file list whether it is superseded.
        qint64           fileId = 0;
        // When this row's page was last read. Carried so the sweep below can
        // tell "nothing has happened to it" from "nothing has happened since
        // we looked"; see update_sweep.h.
        QDateTime        lastCheckedAt;
    };

    // One requestModInfo per target, paced. Fires updateFoundForItem when a
    // target's Nexus "updated" timestamp beats dateAddedFor(item), and
    // modChecked for every target whose reply parsed - including the ones with
    // no update, which is what lets the caller remember it asked.
    // checkUpdatesFinished(foundCount) fires once after the last reply. Safe
    // to call while a previous run is in flight; each run has its own queue.
    // dateAddedFor keeps ModRole lookups on the UI side, by row id.
    void checkForUpdates(const QList<CheckTarget> &targets,
                         std::function<QDateTime(const QUuid &)> dateAddedFor);

    // Milliseconds between kickoffs. These used to go out in one event-loop
    // turn - 409 installed mods, 409 requests, together. Qt 6 allows HTTP/2
    // and Nexus negotiates it, so there is not even a six-connection ceiling
    // to spread them out: they really do arrive at once, and that is what
    // earns an HTTP 429. Five a second drains a 409-mod list in about eighty
    // seconds, which is why the toolbar says a check is running.
    //
    // UNVERIFIED: nothing here proves five a second is under the threshold.
    // Nexus publishes 20,000 requests a day, dropping to 500 an hour once
    // that is gone, but says nothing about how hard a burst may be.
    static constexpr int kCheckSpacingMs   = 200;
    // Not the pace - the timer above is. This only keeps replies from piling
    // up when the endpoint is slow; the timer keeps ticking either way.
    static constexpr int kCheckMaxInFlight = 4;

    // Fire-and-forget title fetch. Success -> titleFetched(item, name);
    // parse/network errors swallowed (a missing title is non-fatal).
    // No-op without an API key.
    void fetchModTitle(const QUuid &row, const QString &game, int modId);

    // Pre-fetch the file's name + md5 + size_in_bytes so post-download verify
    // has something to compare and the staged file can be given its real name.
    // Runs alongside the download. Success ->
    // expectedChecksumFetched(item, fileId, fileName, md5, sizeBytes); errors/
    // missing fields silent (download still completes, verify just checks less).
    void fetchExpectedChecksum(const QUuid &row, const QString &game,
                               int modId, qint64 fileId);

    // List a mod's downloadable files. Success ->
    // fileListFetched(item, game, modId, files); failure ->
    // fileListFetchFailed(item, errorString). game/modId echo back so the
    // slot can hand them to the download queue without re-capturing.
    void fetchFileList(const QUuid &row, const QString &game, int modId);

    // Fetch mod-info and split deps into present/missing in one shot.
    // installedIdToUrl is a caller-built snapshot of same-game mods already in
    // the list. Success -> dependenciesScanned(item, game, modId, title,
    // presentDeps, missingIds); network error -> dependencyScanFailed (the slot
    // usually just proceeds with the install).
    void scanDependencies(const QUuid &row, const QString &game, int modId,
                          const QMap<int, QString> &installedIdToUrl);

    // Fetch a mod's version changelog. changelogFetched fires on completion
    // either way; empty list means no changelog or the request failed.
    // No-op without an API key.
    void fetchChangelog(const QUuid &row, const QString &game, int modId);

signals:
    void updateFoundForItem(const QUuid &row);
    // The row's installed file is archived, an old version or gone from its
    // page (file_status). Separate from updateFoundForItem: the newer file may
    // be on another page, so this is information, not a one-click update.
    void fileSupersededForItem(const QUuid &row,
                               const file_status::Verdict &verdict);
    // The reply for this row parsed, whether or not it held an update. The
    // caller writes down that it asked, so the next check inside its window
    // can reuse the answer instead of spending the allowance again.
    void modChecked(const QUuid &row);
    // How far a running check has got, for the toolbar.
    void checkUpdatesProgress(int done, int total);
    // The run gave up early: the allowance ran low (rateLimited false) or
    // Nexus refused outright with a 429 (true). checkUpdatesFinished still
    // follows once the replies already asked for have landed.
    void checkUpdatesStopped(int done, int total, int remaining, bool rateLimited);
    void checkUpdatesFinished(int foundCount, int supersededCount);
    void titleFetched(const QUuid &row, const QString &name);
    // Every file on the same mod page as the one being downloaded. Emitted
    // from the checksum fetch, which already parses the whole list, so the
    // window can notice a wrong-runtime download without a second API call.
    void modFileSiblings(const QUuid &row, const QString &chosenName,
                         const QStringList &siblingNames);
    // fileId echoes the request: the slot checks it against the file the row
    // is installing by then, so a reply that lands late stamps nothing.
    void expectedChecksumFetched(const QUuid &row, qint64 fileId,
                                 const QString &fileName, const QString &md5,
                                 qint64 sizeBytes);
    void fileListFetched(const QUuid &row, const QString &game, int modId,
                         const QList<NexusClient::FileEntry> &files);
    void fileListFetchFailed(const QUuid &row, const QString &reason, int httpStatus);
    // `gameIdNumeric` is Nexus's own numeric id for `game` (fallout4 = 1151),
    // read off the same reply this scan already parsed. The v2 endpoint is
    // addressed by number, and re-deriving it from the domain would mean
    // keeping a second table in step with theirs.
    void dependenciesScanned(const QUuid &row, const QString &game, int modId,
                             const QString &title,
                             const QStringList &presentDeps,
                             const QList<int> &missingModIds,
                             const QList<deps::ClassifiedDep> &classified,
                             int gameIdNumeric);
    void dependencyScanFailed(const QUuid &row, const QString &game, int modId);
    // From fetchChangelog; entries empty on failure or no changelog. game +
    // modId echo back so the receiver can filter without touching the
    // row by id.
    void changelogFetched(const QUuid &row,
                          const QString &game, int modId,
                          const QList<NexusClient::ChangelogEntry> &entries);

private:
    // One check in flight, queued and paced. Defined in the .cpp: nothing
    // outside needs its shape. pumpChecks sends the next request when the
    // timer ticks and there is room, and emits checkUpdatesFinished when the
    // queue and the replies have both run out.
    // One request per game, before any per-mod one: which of its mods moved
    // at all recently. Targets the answer rules out are dropped, and the
    // paced sweep below runs on what is left. A reply that fails or does not
    // parse drops nobody, so a check is never quieter than it used to be.
    struct Prefilter;
    void runCheck(const QList<CheckTarget> &targets,
                  std::function<QDateTime(const QUuid &)> dateAddedFor);

    struct CheckRun;
    void pumpChecks(const std::shared_ptr<CheckRun> &state,
                    std::function<QDateTime(const QUuid &)> dateAddedFor);

    // One page of a mod's authored requirements table, then the next until
    // totalCount is reached. A member rather than a self-referencing lambda,
    // which would keep its own closure alive through a shared_ptr cycle.
    void fetchRequirementsPage(
        int gameIdNumeric, int modId, int offset,
        std::shared_ptr<QList<deps::TableRequirement>> acc, int pagesSoFar,
        std::function<void(const QList<deps::TableRequirement> &)> done);

    NexusClient *m_client;
};
