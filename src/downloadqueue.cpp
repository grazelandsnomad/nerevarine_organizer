// Download-queue dock panel, scheduling, crash recovery. API in the header.

#include "downloadqueue.h"
#include "async_guarded.h"
#include "download_integrity.h"
#include "mod_row.h"
#include "modlistview.h"
#include "modroles.h"
#include "modrow.h"
#include "placeholder_state.h"
#include "nexusclient.h"
#include "settings.h"
#include "logging.h"
#include "translator.h"
#include "prompts.h"
#include "safe_fs.h"

#include <QAbstractButton>
#include <QAction>
#include <QPushButton>
#include <QDateTime>
#include <QDockWidget>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMainWindow>
#include <QMenuBar>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressBar>
#include <QTextStream>
#include <QToolButton>
#include <QVBoxLayout>
#include <utility>

static QString dqFmtBytes(qint64 b)
{
    if (b < 0) return QStringLiteral("?");
    const double MB = 1024.0 * 1024.0;
    const double GB = MB * 1024.0;
    if (b >= GB) return QString::number(b / GB, 'f', 2) + " GB";
    if (b >= MB) return QString::number(b / MB, 'f', 1) + " MB";
    return QString::number(b / 1024.0, 'f', 0) + " KB";
}

DownloadQueue::DownloadQueue(ModListView *modList,
                             QNetworkAccessManager *net,
                             NexusClient           *nexus,
                             QWidget               *parentWidget,
                             QObject               *parent)
    : QObject(parent)
    , m_modList(modList)
    , m_net(net)
    , m_nexus(nexus)
    , m_parentWidget(parentWidget)
{}

// Builds the dock, returns its toggle action.
QAction *DownloadQueue::setup(QMainWindow *window)
{
    m_dock = new QDockWidget(T("queue_dock_title"), window);
    m_dock->setObjectName("DownloadQueueDock");
    m_dock->setAllowedAreas(Qt::RightDockWidgetArea | Qt::LeftDockWidgetArea
                            | Qt::BottomDockWidgetArea);

    auto *content = new QWidget(m_dock);
    auto *vbox    = new QVBoxLayout(content);
    vbox->setContentsMargins(6, 6, 6, 6);
    vbox->setSpacing(4);

    // pause toggle left, aggregate counter right
    auto *header = new QHBoxLayout;
    m_pauseBtn = new QToolButton(content);
    m_pauseBtn->setCheckable(true);
    m_pauseBtn->setText(T("queue_pause"));
    m_pauseBtn->setToolTip(T("queue_pause_tooltip"));
    connect(m_pauseBtn, &QToolButton::toggled,
            this, &DownloadQueue::onQueuePauseToggled);
    m_totalLabel = new QLabel(content);
    m_totalLabel->setStyleSheet("color: #666;");
    header->addWidget(m_pauseBtn);
    header->addStretch();
    header->addWidget(m_totalLabel);
    vbox->addLayout(header);

    // internal drag-reorder only, no external drops
    m_list = new QListWidget(content);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setDefaultDropAction(Qt::MoveAction);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setAlternatingRowColors(true);
    m_list->setSpacing(1);
    connect(m_list->model(), &QAbstractItemModel::rowsMoved,
            this, &DownloadQueue::onQueueRowsMoved);
    vbox->addWidget(m_list, 1);

    m_dock->setWidget(content);
    window->addDockWidget(Qt::RightDockWidgetArea, m_dock);

    // visible by default on first run; after that the saved choice wins
    bool wantVisible = Settings::queueVisible(/*defaultVisible=*/true);
    m_dock->setVisible(wantVisible);

    // connect after the initial setVisible or the restore clobbers the saved pref
    connect(m_dock, &QDockWidget::visibilityChanged, this, [](bool v) {
        Settings::setQueueVisible(v);
    });

    QAction *toggleAct = m_dock->toggleViewAction();
    toggleAct->setText(T("menu_toggle_queue"));

    updateQueueTotals();
    return toggleAct;
}

void DownloadQueue::setRowResolver(RowResolver resolve)
{
    m_resolve = std::move(resolve);
}

ModRow DownloadQueue::rowFor(const QUuid &row) const
{
    if (row.isNull()) return nullptr;
    if (m_resolve) return m_resolve(row);
    return m_modList ? m_modList->rowById(row) : ModRow();
}

// Resolve a Nexus CDN link, then enqueueDownload.
void DownloadQueue::fetchDownloadLink(const QString &game, int modId, qint64 fileId,
                                      const QString &key, const QString &expires,
                                      const QUuid &row)
{
    QNetworkReply *reply =
        m_nexus->requestDownloadLink(game, modId, fileId, key, expires);

    // key/expires travel into the handler: whether the request was SIGNED is
    // the difference between "this account cannot do one-click installs" and
    // "this one download failed", and the handler used to be unable to tell.
    const bool signedRequest = !key.isEmpty() && !expires.isEmpty();

    connect(reply, &QNetworkReply::finished, this,
            [this, reply, row, game, modId, fileId, signedRequest]() {
        reply->deleteLater();

        // Drop the row out of its "installing" spinner so retry-Install
        // or a manual drag-drop both work again. Shared by the premium-fallback
        // and the bad-key (401) paths below.
        auto resetPlaceholder = [&]() {
            ModRow item = rowFor(row);
            if (!item) return;
            // An update that could not fetch its link is still installed.
            if (placeholder_state::restoreInstalled(item)) {
                emit saveRequested();
                return;
            }
            mod_row::setInstallStatus(item, InstallStatus::NotInstalled);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                           Qt::ItemIsDragEnabled | Qt::ItemIsUserCheckable);
            QString name = item->data(ModRole::CustomName).toString();
            if (name.isEmpty()) name = item->text();
            if (name.startsWith(QStringLiteral("⠋ "))) name = name.mid(2);
            item->setText(name);
            emit saveRequested();
        };

        // /download_link.json is Premium-only. Free accounts must click
        // "Mod Manager Download" on the site, which fires an nxm:// URL with a
        // short-lived signed key+expires we resubmit here. So on API rejection
        // open the Files tab; one click there hands off to the nxm:// flow.
        // If they drag the archive in instead, installLocalArchive re-adopts
        // the row by modId match.
        auto offerManualFallback = [&](const QString &reason) {
            const QString modUrl =
                QString("https://www.nexusmods.com/%1/mods/%2?tab=files")
                    .arg(game)
                    .arg(modId);

            // Which story to tell. A request that carried a signature came
            // from the user clicking "Mod Manager Download" on the site, and
            // that is exactly what a free account is supposed to do - telling
            // them they need Premium is both wrong and a dead end. It was the
            // only message this code had, so a timeout, a 404 and a rate
            // limit all read as a paywall.
            const bool premiumWall = !signedRequest;

            // Non-modal so the nxm:// callback can close it once the download
            // starts. Plain QDialog, not QMessageBox, so the action button
            // doesn't auto-close.
            auto *dlg = new QDialog(m_parentWidget);
            dlg->setAttribute(Qt::WA_DeleteOnClose);
            dlg->setWindowTitle(premiumWall ? T("manual_dl_title")
                                            : T("download_failed_title"));
            auto *v = new QVBoxLayout(dlg);
            auto *body = new QLabel(premiumWall ? T("manual_dl_body")
                                                : T("download_failed_body").arg(reason),
                                    dlg);
            body->setTextFormat(Qt::RichText);
            body->setWordWrap(true);
            body->setMinimumWidth(420);
            body->setOpenExternalLinks(true);
            v->addWidget(body);
            auto *btns = new QDialogButtonBox(dlg);
            auto *openBtn = btns->addButton(T("manual_dl_open_nexus"),
                                            QDialogButtonBox::ActionRole);
            auto *closeBtn = btns->addButton(T("manual_dl_later"),
                                             QDialogButtonBox::RejectRole);
            v->addWidget(btns);
            QObject::connect(openBtn, &QAbstractButton::clicked, dlg,
                             [modUrl]() {
                QDesktopServices::openUrl(QUrl(modUrl));
            });
            QObject::connect(closeBtn, &QAbstractButton::clicked,
                             dlg, &QDialog::reject);
            if (!row.isNull()) m_manualDlBoxes.insert(row, dlg);
            dlg->show();

            resetPlaceholder();
            // An update stays installed while the user fetches it by hand
            // (restoreInstalled); remember the link coming back is its own.
            if (ModRow item = rowFor(row); item && mod_row::isInstalled(item)) {
                item->setData(ModRole::AwaitingUpdateDownload, true);
                // Which file: a page with a main and an optional file has two
                // rows waiting, and the link that comes back names its file.
                item->setData(ModRole::AwaitingFileId,
                              QVariant::fromValue(qint64(fileId)));
            }
            emit statusMessage(T("manual_dl_status"), 6000);
        };

        const QByteArray body = reply->readAll();
        const int httpStatus =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError) {
            // Every failure used to leave here without a word in the log, so a
            // user report ("it says I need Premium") could not be told apart
            // from a timeout, a rate limit or a pulled file afterwards.
            qCWarning(logging::lcNexus).noquote()
                << "download_link failed:" << game << "mod" << modId
                << "file" << fileId << "- http" << httpStatus
                << "- " << reply->errorString()
                << (signedRequest ? "(signed nxm request)" : "(unsigned)");
            if (httpStatus == 401) {
                // Bad or expired apikey. Even the free nxm:// flow sends the key
                // in the header, so this is NOT a premium wall - steer the user
                // to fix the key instead of looping on "need Premium".
                resetPlaceholder();
                emit apiKeyRejected();
                return;
            }
            // A status is the more useful half when there is one; a transport
            // failure has status 0 and only an error string.
            offerManualFallback(httpStatus > 0
                ? T("download_failed_reason_http").arg(httpStatus)
                : T("download_failed_reason_network").arg(reply->errorString()));
            return;
        }
        const auto uriResult = NexusClient::parseDownloadUri(body);
        if (!uriResult) {
            // 200 with an explanatory object instead of a CDN array: free
            // account on the Premium endpoint, or mod-manager DL disabled.
            qCWarning(logging::lcNexus).noquote()
                << "download_link gave no URI:" << game << "mod" << modId
                << "file" << fileId
                << (signedRequest ? "(signed nxm request)" : "(unsigned)");
            offerManualFallback(T("download_failed_reason_body"));
            return;
        }
        QByteArray data = body;
        QUrl dlUrl(uriResult.value());
        QString filename = QUrl::fromPercentEncoding(
            QFileInfo(dlUrl.path()).fileName().toUtf8());
        if (filename.isEmpty()) filename = "mod_download";
        enqueueDownload(row, dlUrl, filename);
    });
}

bool DownloadQueue::haveUsableArchive(const QString &path,
                                      const QUuid &row) const
{
    // The size Nexus promised for THIS file (files.json size_in_bytes, kept on
    // the row for post-download verification). An exact match is the
    // cheapest and strongest check available here: a partial download cannot
    // pass it, and neither can a different file from the same mod page.
    //
    // Nothing deeper is attempted on purpose. The obvious alternative -
    // archiveProblem() - shells out to `7z t`, synchronously, on the UI
    // thread: on a 450 MB archive that is a multi-second freeze, to answer a
    // question md5 verification downstream answers anyway.
    // Only the size stashed for THIS file counts (applicableExpectations):
    // one left over from another file on the page would call a complete
    // archive short, or vouch for a wrong one.
    const ModRow item = rowFor(row);
    const qint64 expected =
        item ? placeholder_state::applicableExpectations(item).size : 0;
    return safefs::isCompleteDownload(path, expected);
}

// Append to the queue and build its UI row.
void DownloadQueue::enqueueDownload(const QUuid &row,
                                    const QUrl      &url,
                                    const QString   &filename)
{
    // a new download means the manual-fallback dialog did its job; close it
    if (auto box = m_manualDlBoxes.take(row); box) box->close();

    // Already on disk? Hand it straight to the installer. Cancelling a wizard
    // now keeps the archive, so re-installing lands here with the whole file
    // already downloaded - and transferring it again is the one thing the
    // user cannot get back.
    //
    // Same path the download itself would pick, so what is checked is exactly
    // what would have been written.
    const QString existing = safefs::writableFilePath(m_modsDir, filename);
    if (haveUsableArchive(existing, row)) {
        writeDiag(QStringLiteral("reuse %1 path=%2").arg(filename, existing));
        emit statusMessage(T("status_reusing_archive").arg(filename), 4000);
        if (ModRow item = rowFor(row))
            item->setData(ModRole::DownloadProgress, -1);
        emit extractionRequested(existing, row);
        return;
    }

    QueuedDownload q;
    q.row = row;
    q.url         = url;
    q.filename    = filename;

    // row widget: name + progress bar + cancel
    auto *rowW = new QWidget(m_list);
    auto *hb   = new QHBoxLayout(rowW);
    hb->setContentsMargins(6, 2, 6, 2);
    hb->setSpacing(6);

    auto *nameLbl = new QLabel(filename, rowW);
    nameLbl->setMinimumWidth(120);
    nameLbl->setWordWrap(false);
    nameLbl->setToolTip(filename);

    auto *bar = new QProgressBar(rowW);
    bar->setRange(0, 100);
    bar->setValue(0);
    bar->setTextVisible(true);
    bar->setFormat(T("queue_status_waiting"));
    bar->setMaximumWidth(180);
    bar->setMinimumWidth(100);

    auto *status = new QLabel(dqFmtBytes(0), rowW);
    status->setStyleSheet("color: #888; font-size: 9pt;");
    status->setMinimumWidth(70);

    auto *cancelBtn = new QToolButton(rowW);
    cancelBtn->setText(QStringLiteral("\u2715")); // ✕
    cancelBtn->setToolTip(T("queue_cancel_tooltip"));
    cancelBtn->setAutoRaise(true);
    connect(cancelBtn, &QToolButton::clicked, this,
            [this, row]{ cancelQueued(row); });

    hb->addWidget(nameLbl, 1);
    hb->addWidget(status);
    hb->addWidget(bar);
    hb->addWidget(cancelBtn);

    auto *queueRow = new QListWidgetItem(m_list);
    queueRow->setSizeHint(rowW->sizeHint());
    m_list->setItemWidget(queueRow, rowW);

    q.queueRow    = queueRow;
    q.progressBar = bar;
    q.statusLabel = status;
    m_queue.append(q);

    // don't force the dock open; saved visibility wins (Settings > Show Download Queue)
    updateQueueTotals();
    processDownloadQueue();
}

// Start the next waiting item when a slot frees up.
void DownloadQueue::processDownloadQueue()
{
    if (m_paused) return;

    int activeCount = 0;
    for (const auto &q : m_queue) if (q.active) ++activeCount;
    if (activeCount >= kMaxConcurrent) return;

    for (int i = 0; i < m_queue.size(); ++i) {
        auto &q = m_queue[i];
        if (q.active) continue;
        q.active = true;
        if (q.progressBar) {
            q.progressBar->setFormat(T("queue_status_downloading"));
            q.progressBar->setValue(0);
        }
        downloadFile(q.url, q.filename, q.row);
        break;
    }
    updateQueueTotals();
}

// Abort the active reply, or drop a still-queued entry.
void DownloadQueue::cancelQueued(const QUuid &row)
{
    // Downloaded, and its archive being tested on a worker
    // (testArchiveThenContinue): forget it, so the result finds nothing to
    // land on. Removing the file under a running `7z t` is fine on POSIX.
    if (const auto t = m_testing.constFind(row); t != m_testing.constEnd()) {
        QFile::remove(t.value());
        m_testing.erase(t);
        m_dlAttempts.remove(row);
        resetPlaceholderToIdle(row);
        emit statusMessage(T("status_queue_item_cancelled"), 3000);
        return;
    }

    int idx = -1;
    for (int i = 0; i < m_queue.size(); ++i)
        if (m_queue[i].row == row) { idx = i; break; }
    if (idx < 0) return;

    const bool wasActive = m_queue[idx].active;

    if (wasActive) {
        // finished() handler does the cleanup once the abort lands
        if (QNetworkReply *reply = m_active.value(row))
            reply->abort();
        return;
    }

    // queued-only: drop row + entry, reset row to not-installed - or,
    // an update's, back to installed where it was.
    removeQueueRow(row);
    m_dlAttempts.remove(row);
    ModRow item = rowFor(row);
    if (item && placeholder_state::restoreInstalled(item)) {
        emit saveRequested();
    } else if (item) {
        mod_row::setInstallStatus(item, InstallStatus::NotInstalled);
        item->setData(ModRole::DownloadProgress, QVariant());
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                       Qt::ItemIsDragEnabled | Qt::ItemIsUserCheckable);
        QString name = item->data(ModRole::CustomName).toString();
        if (name.isEmpty())
            name = QFileInfo(item->data(ModRole::ModPath).toString()).fileName();
        if (!name.isEmpty()) item->setText(name);
        emit saveRequested();
    }
    emit statusMessage(T("status_queue_item_cancelled"), 3000);
}

bool DownloadQueue::isDownloadActive(const QUuid &row) const
{
    return m_active.contains(row);
}

bool DownloadQueue::isQueued(const QUuid &row) const
{
    if (m_testing.contains(row)) return true;
    for (const QueuedDownload &q : m_queue)
        if (q.row == row) return true;
    return false;
}

// Crash recovery on startup.
void DownloadQueue::cleanStaleDownloads()
{
    // InstallStatus=2 with no live reply == leftover from a crash/forced quit.
    // Reset to not-installed so it can be retried; the partial archive is
    // overwritten on the next download.
    int healed = 0;
    for (int i = 0; i < m_modList->count(); ++i) {
        const ModRow it = m_modList->item(i);
        if (!mod_row::isMod(it)) continue;
        if (!mod_row::isInstalling(it))           continue;
        if (m_active.contains(mod_row::rowIdIfAny(it)))               continue;

        mod_row::setInstallStatus(it, InstallStatus::NotInstalled);
        it->setData(ModRole::DownloadProgress, QVariant());
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                     Qt::ItemIsDragEnabled | Qt::ItemIsUserCheckable);

        // strip spinner/"installing" text back to the plain name
        QString name = it->data(ModRole::CustomName).toString();
        if (name.isEmpty())
            name = QFileInfo(it->data(ModRole::ModPath).toString()).fileName();
        if (!name.isEmpty()) it->setText(name);
        ++healed;
    }
    if (healed > 0) emit saveRequested();
}

void DownloadQueue::onQueuePauseToggled()
{
    m_paused = m_pauseBtn->isChecked();
    m_pauseBtn->setText(m_paused ? T("queue_resume") : T("queue_pause"));
    if (!m_paused) processDownloadQueue();
    updateQueueTotals();
}

void DownloadQueue::onQueueRowsMoved(const QModelIndex &, int srcStart, int,
                                     const QModelIndex &, int dstRow)
{
    // sync m_queue to the new UI row order. active + queued rows are both
    // draggable; the active one keeps running wherever it lands.
    if (srcStart < 0 || srcStart >= m_queue.size()) return;
    int dst = dstRow > srcStart ? dstRow - 1 : dstRow;
    dst = qBound(0, dst, m_queue.size() - 1);
    m_queue.move(srcStart, dst);
    processDownloadQueue();
}

void DownloadQueue::updateQueueRowProgress(const QUuid &row,
                                            qint64 received, qint64 total)
{
    for (auto &q : m_queue) {
        if (q.row != row) continue;
        q.receivedBytes = received;
        q.totalBytes    = total;
        if (q.progressBar) {
            int pct = (total > 0) ? int(received * 100 / total) : 0;
            q.progressBar->setValue(pct);
            q.progressBar->setFormat(total > 0
                ? QStringLiteral("%p%")
                : T("queue_status_downloading"));
        }
        if (q.statusLabel) {
            q.statusLabel->setText(total > 0
                ? QString("%1 / %2").arg(dqFmtBytes(received), dqFmtBytes(total))
                : dqFmtBytes(received));
        }
        break;
    }
    updateQueueTotals();
}

void DownloadQueue::resetPlaceholderToIdle(const QUuid &row)
{
    ModRow item = rowFor(row);
    if (!item) return;
    // An update whose download failed is still installed where it was.
    if (placeholder_state::restoreInstalled(item)) {
        emit saveRequested();
        return;
    }
    mod_row::setInstallStatus(item, InstallStatus::NotInstalled);
    item->setData(ModRole::DownloadProgress, QVariant());
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                   Qt::ItemIsDragEnabled | Qt::ItemIsUserCheckable);
    QString name = item->data(ModRole::CustomName).toString();
    if (name.isEmpty())
        name = QFileInfo(item->data(ModRole::ModPath).toString()).fileName();
    if (!name.isEmpty()) item->setText(name);
    emit saveRequested();
}

void DownloadQueue::removeQueueRow(const QUuid &row)
{
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].row != row) continue;
        QListWidgetItem *queueRow = m_queue[i].queueRow;
        m_queue.removeAt(i);
        if (queueRow && m_list) {
            int ri = m_list->row(queueRow);
            if (ri >= 0) delete m_list->takeItem(ri);
        }
        break;
    }
    updateQueueTotals();
}

// Refresh the header total.
void DownloadQueue::updateQueueTotals()
{
    if (!m_totalLabel) return;
    int    active = 0, waiting = 0;
    qint64 totalBytes = 0, receivedBytes = 0;
    for (const auto &q : m_queue) {
        if (q.active) ++active; else ++waiting;
        totalBytes    += q.totalBytes;
        receivedBytes += q.receivedBytes;
    }
    QString totals = (totalBytes > 0)
        ? QString("%1 / %2").arg(dqFmtBytes(receivedBytes), dqFmtBytes(totalBytes))
        : QString();
    m_totalLabel->setText(T("queue_totals")
        .arg(active).arg(waiting)
        .arg(totals.isEmpty() ? QStringLiteral("-") : totals));
}

// Append one integrity-diagnostic line to the log.
void DownloadQueue::writeDiag(const QString &line) const
{
    if (m_diagLogPath.isEmpty()) {
        qWarning().noquote() << "[download]" << line;
        return;
    }
    QFile f(m_diagLogPath);
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        QTextStream(&f) << QDateTime::currentDateTime().toString(Qt::ISODate)
                        << " [download] " << line << '\n';
    } else {
        qWarning().noquote() << "[download]" << line;
    }
}

// Issue the GET, wire up progress + completion.
void DownloadQueue::downloadFile(const QUrl    &downloadUrl,
                                  const QString &filename,
                                  const QUuid &row)
{
    // Never take QDir(m_modsDir).filePath(filename) at face value: an earlier
    // install of this very file may have left a DIRECTORY sitting on that name
    // (bare-UUID CDN downloads extract into a same-named folder), and opening a
    // directory for writing fails forever no matter how much space is freed.
    QString savePath = safefs::writableFilePath(m_modsDir, filename);

    QFile *file = new QFile(savePath, this);
    if (!file->open(QIODevice::WriteOnly)) {
        writeDiag(QStringLiteral("open-failed %1 path=%2 err=%3")
                      .arg(filename, savePath, file->errorString()));
        delete file;
        // Full failure cleanup, exactly as the other bail-outs below: free the
        // queue slot and let the next item start, or the queue stalls silently.
        removeQueueRow(row);
        m_dlAttempts.remove(row);
        resetPlaceholderToIdle(row);
        ui::warn(m_parentWidget, T("file_error_title"), T("file_error_write").arg(savePath));
        emit statusMessage(T("status_download_failed"), 4000);
        processDownloadQueue();
        return;
    }

    if (ModRow item = rowFor(row))
        item->setData(ModRole::DownloadProgress, 0);

    // notify: download started
    QProcess::startDetached("notify-send",
        {"-a", T("window_title"), "-i", "nerevarine_organizer",
         T("notif_download_title"), T("notif_download_body").arg(filename)});

    QNetworkRequest req(downloadUrl);
    // Ask the CDN not to gzip. Qt auto-decompresses but reports the
    // *compressed* size in ContentLengthHeader, so a truncated gzip slips past
    // the completeness guard below (decompressed file looks "larger" than the
    // declared compressed length) and lands as valid-magic-but-corrupt.
    // identity keeps bytes raw so declared == on-disk and the guard means something.
    req.setRawHeader("Accept-Encoding", "identity");
    QNetworkReply *reply = m_net->get(req);
    m_active[row] = reply;

    // elapsed timer for rate/ETA
    m_startTime[row].start();

    connect(reply, &QNetworkReply::downloadProgress, this,
            [this, row, filename](qint64 received, qint64 total) {
        ModRow item = rowFor(row);
        if (!item) return;
        int pct = (total > 0) ? static_cast<int>(received * 100 / total) : 0;
        item->setData(ModRole::DownloadProgress, pct);
        m_modList->update(m_modList->indexFromItem(item));
        updateQueueRowProgress(row, received, total);

        // status bar: "Downloading foo.zip: 12.4 MB / 45.1 MB (27%) - ETA 0:42"
        auto fmtBytes = [](qint64 b) {
            if (b < 0) return QString("?");
            const double MB = 1024.0 * 1024.0;
            const double GB = MB * 1024.0;
            if (b >= GB) return QString::number(b / GB, 'f', 2) + " GB";
            if (b >= MB) return QString::number(b / MB, 'f', 1) + " MB";
            return QString::number(b / 1024.0, 'f', 0) + " KB";
        };
        auto fmtEta = [](qint64 s) {
            if (s < 0) return QString("--:--");
            if (s >= 3600)
                return QString("%1:%2:%3")
                    .arg(s / 3600)
                    .arg((s / 60) % 60, 2, 10, QChar('0'))
                    .arg(s % 60,        2, 10, QChar('0'));
            return QString("%1:%2")
                .arg(s / 60)
                .arg(s % 60, 2, 10, QChar('0'));
        };

        qint64 elapsedMs = m_startTime.value(row).elapsed();
        qint64 etaSec = -1;
        if (total > 0 && received > 0 && elapsedMs > 500) {
            double rate = received * 1000.0 / elapsedMs;
            if (rate > 0) etaSec = static_cast<qint64>((total - received) / rate);
        }

        emit statusMessage(T("status_download_progress")
            .arg(filename,
                 fmtBytes(received),
                 total > 0 ? fmtBytes(total) : QString("?"))
            .arg(pct)
            .arg(fmtEta(etaSec)));
    });

    connect(reply, &QNetworkReply::readyRead, [reply, file]() {
        const QByteArray chunk = reply->readAll();
        // A short write is the disk filling up. QFile latches the error, which
        // the finished handler below reads - without that check ENOSPC is
        // silent and a truncated archive goes on to the extractor as "corrupt".
        if (file->write(chunk) != chunk.size())
            reply->abort();
    });

    connect(reply, &QNetworkReply::finished, this,
            [this, reply, file, savePath, filename, row, downloadUrl]() {
        file->close();
        const QFileDevice::FileError writeErr = file->error();
        const QString               writeErrStr = file->errorString();
        file->deleteLater();
        m_active.remove(row);
        m_startTime.remove(row);
        reply->deleteLater();
        removeQueueRow(row);

        // Disk-side failure first: the readyRead handler aborts the reply on a
        // short write, so this must be tested BEFORE the cancel branch or a
        // full disk is silently reported as "Download cancelled".
        if (writeErr != QFileDevice::NoError) {
            QFile::remove(savePath);
            m_dlAttempts.remove(row);
            resetPlaceholderToIdle(row);
            writeDiag(QStringLiteral("write-failed %1 path=%2 err=%3")
                          .arg(filename, savePath, writeErrStr));
            ui::warn(m_parentWidget, T("download_write_failed_title"),
                     T("download_write_failed_body").arg(filename, writeErrStr));
            emit statusMessage(T("status_download_failed"), 4000);
            processDownloadQueue();
            return;
        }

        if (reply->error() == QNetworkReply::OperationCanceledError) {
            QFile::remove(savePath);
            resetPlaceholderToIdle(row);
            m_dlAttempts.remove(row);
            emit statusMessage(T("status_download_cancelled"), 3000);
            processDownloadQueue();
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            QFile::remove(savePath);
            m_dlAttempts.remove(row);
            resetPlaceholderToIdle(row);
            emit statusMessage(T("status_download_failed"), 4000);
            processDownloadQueue();
            return;
        }

        // Diagnostics + completeness guard. No network error flagged, but the
        // CDN sometimes hands back partial content that "fatal"-errors in the
        // extractor. Log what landed, and reject a body the server declared
        // larger than what we got (silent truncation) instead of extracting it.
        const qint64  declared = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        const QString ctype    = reply->header(QNetworkRequest::ContentTypeHeader).toString();
        const qint64  onDisk   = QFileInfo(savePath).size();
        writeDiag(QStringLiteral("saved %1 bytes=%2 declared=%3 type=%4 from=%5")
                      .arg(filename).arg(onDisk).arg(declared)
                      .arg(ctype, reply->url().toString()));
        if (declared > 0 && onDisk < declared) {
            QFile::remove(savePath);
            m_dlAttempts.remove(row);
            resetPlaceholderToIdle(row);
            ui::warn(m_parentWidget, T("download_incomplete_title"),
                     T("download_incomplete_body").arg(filename)
                         .arg(onDisk).arg(declared));
            emit statusMessage(T("status_download_failed"), 4000);
            processDownloadQueue();
            return;
        }

        // Integrity gate (download_integrity): an error page served as a 200,
        // a body too small to be anything - and, when nothing downstream will
        // verify the archive, its structure.
        QByteArray header;
        qint64     size = -1;
        if (QFile f(savePath); f.open(QIODevice::ReadOnly)) {
            size   = f.size();
            header = f.read(16);
        }
        const QString quick = size < 0
            ? QStringLiteral("unreadable")
            : download_integrity::quickProblem(ctype, header, size);
        // Expectations for another file do not count as a check downstream:
        // verification will drop them, so the structural test must run.
        const ModRow item = rowFor(row);
        const auto expect = item ? placeholder_state::applicableExpectations(item)
                                 : placeholder_state::Expectations{};
        if (quick.isEmpty()
            && download_integrity::needsStructuralTest(expect.md5, expect.size,
                                                       header)) {
            testArchiveThenContinue(row, downloadUrl, filename, savePath);
            return;
        }
        afterIntegrityGate(row, downloadUrl, filename, savePath, quick);
    });
}

void DownloadQueue::testArchiveThenContinue(const QUuid &row,
                                            const QUrl &downloadUrl,
                                            const QString &filename,
                                            const QString &savePath)
{
    // `7z t` decompresses the whole archive to check it: seconds for a small
    // one, its full 30 s timeout for a big one - and it ran in the completion
    // handler, on the UI thread, with the window frozen just before the
    // install. A worker runs it now, the row showing the moving stripe.
    //
    // m_testing keeps the row known to the queue meanwhile (isQueued,
    // cancelQueued), so removing it mid-test cancels like any queued download
    // instead of leaving the result to land on a deleted row.
    m_testing.insert(row, savePath);
    if (ModRow item = rowFor(row))
        item->setData(ModRole::DownloadProgress, -1);
    emit statusMessage(T("status_download_testing").arg(filename));
    processDownloadQueue();   // the network slot is already free

    async::guarded(this,
        [savePath](DownloadQueue *) {
            return download_integrity::structuralProblem(savePath);
        },
        [row, downloadUrl, filename, savePath](DownloadQueue *self,
                                                       QString problem) {
            // Cancelled meanwhile: cancelQueued reset the row and removed the
            // file, and the row may be gone - the id is only a key until it
            // is found still being tested.
            if (self->m_testing.remove(row) == 0) return;
            self->afterIntegrityGate(row, downloadUrl, filename,
                                     savePath, problem);
        });
}

void DownloadQueue::afterIntegrityGate(const QUuid &row,
                                       const QUrl &downloadUrl,
                                       const QString &filename,
                                       const QString &savePath,
                                       const QString &problem)
{
    // Retry the same URL once for a transient bad transfer; if it persists,
    // keep the bad copy + log it instead of feeding the extractor a 7z-fatal.
    if (!problem.isEmpty()) {
        int &attempts = m_dlAttempts[row];
        if (attempts < 1) {
            ++attempts;
            writeDiag(QStringLiteral("retry %1 attempt=%2 reason=%3")
                          .arg(filename).arg(attempts).arg(problem));
            QFile::remove(savePath);
            emit statusMessage(T("status_download_retrying").arg(filename), 4000);
            // Re-queue, don't call downloadFile() directly: removeQueueRow()
            // already dropped this m_queue entry, so a bare downloadFile()
            // would run uncounted against kMaxConcurrent (a second download
            // could start alongside it) with no progress row and no cancel.
            // enqueueDownload() rebuilds entry+row and lets
            // processDownloadQueue() honour the slot.
            enqueueDownload(row, downloadUrl, filename);
            return;
        }
        m_dlAttempts.remove(row);

        // retries exhausted: keep the artifact + record magic so the cause
        // is inspectable, then point the user at the manual-drag workaround
        QByteArray magic;
        if (QFile f(savePath); f.open(QIODevice::ReadOnly)) magic = f.read(8);
        const QString keptPath = savePath + QStringLiteral(".corrupt");
        QFile::remove(keptPath);
        const bool kept = QFile::rename(savePath, keptPath);
        if (!kept) QFile::remove(savePath);
        writeDiag(QStringLiteral("CORRUPT %1 reason=%2 magic=%3 kept=%4")
                      .arg(filename, problem,
                           QString::fromLatin1(magic.toHex()),
                           kept ? keptPath : QStringLiteral("(rename failed)")));
        resetPlaceholderToIdle(row);
        ui::warn(m_parentWidget, T("download_corrupt_title"),
                 T("download_corrupt_body").arg(filename, problem,
                     kept ? keptPath : QStringLiteral("-")));
        emit statusMessage(T("status_download_failed"), 4000);
        processDownloadQueue();
        return;
    }
    m_dlAttempts.remove(row);  // clean transfer, reset counter

    // extracting phase - indeterminate progress
    if (ModRow item = rowFor(row))
        item->setData(ModRole::DownloadProgress, -1);

    emit statusMessage(T("status_downloaded_extracting").arg(filename));
    emit extractionRequested(savePath, row);
    processDownloadQueue();

    // notify: download complete
    QProcess::startDetached("notify-send",
        {"-a", T("window_title"), "-i", "nerevarine_organizer",
         T("notif_done_title"), T("notif_done_body").arg(filename)});
}
