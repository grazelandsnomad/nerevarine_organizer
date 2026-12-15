#include "installcontroller.h"

#include "install_layout.h"
#include "archive_magic.h"
#include "async_guarded.h"
#include "download_integrity.h"
#include "logging.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QProcess>
#include <QStringList>
#include <QtConcurrent>

InstallController::InstallController(QObject *parent)
    : QObject(parent) {}

bool InstallController::takeCancelled(const QUuid &installToken)
{
    return m_cancelled.remove(installToken);
}

void InstallController::cancelInstall(const QUuid &installToken)
{
    if (installToken.isNull()) return;
    m_cancelled.insert(installToken);
    // Everything runs on the GUI thread, so this can't interleave with
    // extractArchive itself - only with the queued finished/continuation
    // handlers, all of which check the flag before anything else.
    if (QProcess *p = m_running.value(installToken))
        p->kill();
}

void InstallController::verifyArchive(const QString &archivePath,
                                      const QUuid &installToken,
                                      const QString &expectedMd5Lower,
                                      qint64 expectedSize)
{
    const QString md5 = expectedMd5Lower.trimmed();

    // Nothing to check against.
    if (md5.isEmpty() && expectedSize <= 0) {
        emit verified(archivePath, installToken);
        return;
    }

    // Size-only verification (modern Nexus uploads omit md5). An exact match
    // passes immediately. When the disk size disagrees with Nexus's
    // size_in_bytes, run a structural CRC test on a worker before condemning
    // the file: Nexus's metadata database occasionally disagrees with its own
    // CDN object (e.g. Cloud Shadows: 997 bytes from CDN vs 996 in files.json),
    // while genuinely truncated or corrupt archives fail the archive test.
    if (md5.isEmpty()) {
        const qint64 actualSize = QFileInfo(archivePath).size();
        if (actualSize == expectedSize) {
            emit verified(archivePath, installToken);
            return;
        }
        emit verificationStarted(archivePath);
        async::guarded(this,
            [archivePath](InstallController *) {
                return download_integrity::testArchiveStructure(archivePath);
            },
            [archivePath, installToken, actualSize, expectedSize](
                InstallController *self,
                download_integrity::StructuralResult res) {
                if (self->takeCancelled(installToken)) {
                    emit self->extractionCancelled(archivePath, QString(),
                                                   installToken);
                    return;
                }
                if (res == download_integrity::StructuralResult::Valid) {
                    qCWarning(logging::lcInstall).nospace()
                        << "verifyArchive: size mismatch for "
                        << QFileInfo(archivePath).fileName()
                        << " (disk=" << actualSize
                        << ", nexus=" << expectedSize
                        << ") but archive passed structural test; proceeding";
                    emit self->verified(archivePath, installToken);
                    return;
                }
                emit self->verificationFailed(archivePath, installToken,
                                              VerifyFailKind::Size,
                                              QString::number(actualSize),
                                              QString::number(expectedSize));
            });
        return;
    }

    // MD5 is authoritative when present: hash on a worker thread rather than
    // short-circuiting on size_in_bytes, so a matching cryptographic hash is
    // never rejected over stale Nexus size metadata.
    const qint64 actualSize = expectedSize > 0 ? QFileInfo(archivePath).size() : 0;
    emit verificationStarted(archivePath);
    async::guarded(this,
        [archivePath](InstallController *) -> QString {
            QString actualMd5;
            QFile f(archivePath);
            if (f.open(QIODevice::ReadOnly)) {
                QCryptographicHash h(QCryptographicHash::Md5);
                // Stream in ~1 MB chunks so we don't pull the whole archive
                // into RAM.
                constexpr qint64 kChunk = 1 << 20;
                QByteArray buf;
                while (!f.atEnd()) {
                    buf = f.read(kChunk);
                    if (buf.isEmpty()) break;
                    h.addData(buf);
                }
                actualMd5 = QString::fromLatin1(h.result().toHex());
            }
            return actualMd5;
        },
        [archivePath, installToken, md5, actualSize, expectedSize](
            InstallController *self, QString actualMd5) {
            // A cancel during the (minutes-long, for big archives) hash beats
            // both outcomes: don't proceed to extraction, don't show a
            // mismatch dialog for an install the user already gave up on.
            if (self->takeCancelled(installToken)) {
                emit self->extractionCancelled(archivePath, QString(),
                                               installToken);
                return;
            }
            if (actualMd5.compare(md5, Qt::CaseInsensitive) != 0) {
                emit self->verificationFailed(
                    archivePath, installToken,
                    VerifyFailKind::Md5,
                    actualMd5.isEmpty()
                        ? QStringLiteral("(read error)")
                        : actualMd5,
                    md5);
                return;
            }
            if (expectedSize > 0 && actualSize != expectedSize) {
                qCInfo(logging::lcInstall).nospace()
                    << "verifyArchive: size mismatch for "
                    << QFileInfo(archivePath).fileName()
                    << " (disk=" << actualSize
                    << ", nexus=" << expectedSize
                    << ") overridden by matching MD5";
            }
            emit self->verified(archivePath, installToken);
        });
}

namespace {
// Folder matches this archive if it's exactly the basename or
// "<baseName>_<digits>" (the legacy timestamp-fallback shape below). The
// digits-only test avoids coincidental prefixes: "foo-1-0_extra" is NOT a
// wrapper for "foo-1-0", only "foo-1-0" or "foo-1-0_1776436249" are.
bool wrapperMatchesBaseName(const QString &folderName, const QString &baseName)
{
    if (folderName == baseName) return true;
    if (!folderName.startsWith(baseName + "_")) return false;
    const QString suffix = folderName.mid(baseName.size() + 1);
    if (suffix.isEmpty()) return false;
    for (QChar c : suffix)
        if (!c.isDigit()) return false;
    return true;
}

// Absolute path of the in-place wrapper dir to reuse, or empty when the hint
// doesn't match this archive.
QString resolveReuseWrapper(const QString &hintPath,
                             const QString &modsDir,
                             const QString &baseName)
{
    if (hintPath.isEmpty()) return {};
    const QString absHint = QFileInfo(hintPath).absoluteFilePath();
    const QString absRoot = QFileInfo(modsDir).absoluteFilePath();
    if (absRoot.isEmpty() || !absHint.startsWith(absRoot + "/")) return {};
    const QDir rootDir(absRoot);
    const QString rel = rootDir.relativeFilePath(absHint);
    const QString top = rel.section('/', 0, 0);
    if (top.isEmpty()) return {};
    if (!wrapperMatchesBaseName(top, baseName)) return {};
    const QString wrapper = rootDir.filePath(top);
    // Reuse only a real directory. A stale hint could name a plain file (e.g.
    // an extensionless archive whose name == baseName); reusing it would
    // removeRecursively() + extract onto the archive file itself - the same
    // collision the extractDir guard prevents.
    if (!QFileInfo(wrapper).isDir()) return {};
    return wrapper;
}

// Log an extractor failure with the child's captured output. A bare "7z exit
// 2" is ambiguous (cannot create output dir, errno=N, real archive error,
// out-of-disk...); the captured stderr makes the next failure diagnosable.
void logExtractFailure(const char *prog, const QString &archivePath,
                       const QString &extractDir, int code, QProcess *p)
{
    qCWarning(logging::lcInstall).noquote()
        << "[extract]" << prog << "exit=" << code
        << "archiveExists=" << QFileInfo::exists(archivePath)
        << "archive=" << archivePath << "outDir=" << extractDir
        << "| stderr:" << QString::fromLocal8Bit(p->readAllStandardError()).trimmed()
        << "| stdout:" << QString::fromLocal8Bit(p->readAllStandardOutput()).trimmed();
}
} // namespace

void InstallController::extractArchive(const QString &archivePath, const QString &modsDir,
                                       const QUuid   &installToken,
                                       const QString &reuseHintPath,
                                       const QString &looseNameHint,
                                       const QString &folderNameHint)
{
    // Cancel landed between verified() and this queued call: bail before any
    // filesystem work (in particular before the reuse-wrapper wipe below).
    if (takeCancelled(installToken)) {
        emit extractionCancelled(archivePath, QString(), installToken);
        return;
    }

    const QFileInfo fi(archivePath);
    const QString baseName = fi.completeBaseName();
    // Named after the mod when we know what the mod is called. Without this
    // the folder is named after the downloaded FILE, and a Nexus CDN link
    // can hand back a bare id with no name - which is how one mod landed in
    // "OAAB Tel Mora" and the next in "1d17186d-e830-49dc-bae0-c51a74d8760f".
    const QString titled = folderNameHint.trimmed().isEmpty()
                               ? QString()
                               : install_layout::folderFor(modsDir, folderNameHint, {});
    QString extractDir   = titled.isEmpty() ? QDir(modsDir).filePath(baseName) : titled;

    // Stable-path reuse: if the caller has a prior wrapper for this
    // placeholder, extract back into it. Keeps cross-machine syncs on the same
    // folder and stops reinstalls piling up "<mod>_<ts1>", "<mod>_<ts2>".
    // Falls back to the timestamp suffix with no usable hint.
    const QString reuseWrapper = resolveReuseWrapper(reuseHintPath, modsDir, baseName);
    if (!reuseWrapper.isEmpty()) {
        QDir(reuseWrapper).removeRecursively();
        extractDir = reuseWrapper;
    } else if (QFileInfo::exists(extractDir)) {
        // Suffix when anything already sits at extractDir - wrapper dir OR
        // file. The file case bites: an extensionless CDN download (bare id)
        // has completeBaseName == the whole filename, so extractDir == the
        // archive file. The old QDir().exists() saw only dirs, skipped the
        // suffix, mkpath couldn't make a dir over the file, and 7z died with
        // "Cannot create output directory: errno=17" (exit 2), misread as a
        // corrupt archive.
        extractDir += "_" + QString::number(QDateTime::currentSecsSinceEpoch());
    }
    QDir().mkpath(extractDir);

    // Dive into a single-subdir archive so FOMOD detection and addModFromPath
    // see the real mod root. diveTarget owns the suppression rules.
    auto emitSuccess = [this, archivePath, extractDir, installToken]() {
        const QDir dir(extractDir);
        const QStringList subdirs = dir.entryList(QDir::Dirs  | QDir::NoDotAndDotDot);
        const QStringList files   = dir.entryList(QDir::Files | QDir::NoDotAndDotDot);
        const QString diveInto = install_layout::diveTarget(subdirs, files);
        QString modPath = diveInto.isEmpty() ? extractDir : dir.filePath(diveInto);

        // Lift that one folder out of our wrapper, so the mod is ONE folder
        // rather than "<mod>/<whatever the archive called itself>". Two
        // same-directory renames, and only when the wrapper holds nothing
        // else at all - hidden entries included, since the husk is removed
        // and anything left in it would go with it. Any failure leaves the
        // dived path, which is what this did before.
        //
        // A "Data"/"Data Files" folder is NOT lifted: that one is where the
        // deploy and the config writer expect a mod's payload to sit, so its
        // position carries meaning. Only a wrapper the packer added comes out.
        if (!diveInto.isEmpty() && !install_layout::isDataContainerName(diveInto) &&
            dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System |
                          QDir::NoDotAndDotDot)
                    .size() == 1) {
            const QString husk = extractDir + QStringLiteral(".__lift__");
            if (!QFileInfo::exists(husk) && QDir().rename(extractDir, husk)) {
                if (QDir().rename(QDir(husk).filePath(diveInto), extractDir)) {
                    QDir().rmdir(husk);
                    modPath = extractDir;
                } else {
                    QDir().rename(husk, extractDir); // put it back untouched
                }
            }
        }
        emit extractionSucceeded(archivePath, extractDir, modPath, installToken);
    };

    // A non-archive download is a bare loose file (an .omwaddon/.esp uploaded
    // unzipped, or an extensionless CDN id). unzip/7z would fatal on it, so
    // place it as a loose mod. An empty/unreadable file is a real failure.
    QByteArray header;
    qint64 fileSize = 0;
    {
        QFile hf(archivePath);
        if (hf.open(QIODevice::ReadOnly)) { fileSize = hf.size(); header = hf.read(16); }
    }
    if (fileSize <= 0) {
        emit extractionFailed(archivePath, extractDir, installToken,
                              ExtractFailKind::NonzeroExit, QStringLiteral("2"));
        return;
    }
    if (!archive_magic::looksLikeArchive(header)) {
        const QString destName =
            archive_magic::looseFileName(fi.fileName(), header, looseNameHint);
        if (QFile::copy(archivePath, QDir(extractDir).filePath(destName)))
            emitSuccess();
        else
            emit extractionFailed(archivePath, extractDir, installToken,
                                  ExtractFailKind::NonzeroExit, QStringLiteral("2"));
        return;
    }

    // Route by the container we SNIFFED, not the file extension: CDN downloads
    // frequently land under a bare, extensionless id, and a .rar sent to 7z-only
    // dies with exit 2 (p7zip can't extract RAR5 on many distros). For RAR we
    // try unrar first (RAR5/solid) then fall back to 7z's RAR codec.
    const archive_magic::Format fmt = archive_magic::sniff(header);

    // Launch a process; false if it couldn't start.
    auto launch = [](QProcess *p, const QString &prog,
                         const QStringList &a) -> bool {
        p->start(prog, a);
        return p->waitForStarted(3000);
    };

    // 7z as the fallback extractor, for when the format's own tool failed or
    // is not installed. `missingDetail` names both programs for the "neither
    // ran" message. The partial output of the first tool is cleared first.
    auto trySevenZ = [this, archivePath, extractDir, installToken,
                      emitSuccess](const QString &missingDetail) {
        QDir(extractDir).removeRecursively();
        QDir().mkpath(extractDir);
        auto *p2 = new QProcess(this);
        connect(p2, &QProcess::finished, this,
                [this, p2, archivePath, extractDir, installToken, emitSuccess]
                (int code2, QProcess::ExitStatus) {
            m_running.remove(installToken);
            p2->deleteLater();
            if (takeCancelled(installToken)) {
                emit extractionCancelled(archivePath, extractDir,
                                         installToken);
                return;
            }
            if (code2 != 0) {
                logExtractFailure("7z", archivePath, extractDir, code2, p2);
                emit extractionFailed(archivePath, extractDir, installToken,
                                      ExtractFailKind::NonzeroExit,
                                      QString::number(code2));
                return;
            }
            emitSuccess();
        });
        p2->start("7z", {"x", archivePath,
                          "-o" + extractDir, "-y"});
        if (!p2->waitForStarted(3000)) {
            p2->deleteLater();
            emit extractionFailed(archivePath, extractDir, installToken,
                                  ExtractFailKind::ProgramMissing,
                                  missingDetail);
        } else {
            m_running.insert(installToken, p2);
        }
    };

    if (fmt == archive_magic::Format::Zip) {
        // unzip first, 7z if it fails. Info-ZIP UnZip 6.00 misreads some
        // zip64 archives over 4 GB ("extra bytes at beginning... zipfile
        // corrupt", the byte count being the size minus 4 GiB): Sim
        // Settlements 2 Chapter 3, 5.6 GB, failed that way twice, and each
        // time the intact download was thrown away as broken.
        auto *proc = new QProcess(this);
        connect(proc, &QProcess::finished, this,
                [this, proc, archivePath, extractDir, installToken,
                 emitSuccess, trySevenZ]
                (int code, QProcess::ExitStatus) {
            m_running.remove(installToken);
            proc->deleteLater();
            // Cancelled while unzip ran: the kill's nonzero exit must not
            // start the 7z retry.
            if (takeCancelled(installToken)) {
                emit extractionCancelled(archivePath, extractDir, installToken);
                return;
            }
            if (code != 0) {
                logExtractFailure("unzip", archivePath, extractDir, code, proc);
                trySevenZ(QStringLiteral("unzip|7z"));
                return;
            }
            emitSuccess();
        });
        if (!launch(proc, "unzip",
                    {"-o", archivePath, "-d", extractDir})) {
            proc->deleteLater();
            trySevenZ(QStringLiteral("unzip|7z"));   // no unzip - 7z reads zips
        } else {
            m_running.insert(installToken, proc);
        }

    } else if (fmt == archive_magic::Format::Rar) {
        auto *proc = new QProcess(this);
        connect(proc, &QProcess::finished, this,
                [this, proc, archivePath, extractDir, installToken,
                 emitSuccess, trySevenZ]
                (int code, QProcess::ExitStatus) {
            m_running.remove(installToken);
            proc->deleteLater();
            // Cancelled while unrar ran: report it, and in particular do NOT
            // fall through to the 7z retry - the kill produces a nonzero exit
            // that would otherwise look like "unrar failed".
            if (takeCancelled(installToken)) {
                emit extractionCancelled(archivePath, extractDir, installToken);
                return;
            }
            if (code != 0) {
                trySevenZ(QStringLiteral("unrar|7z"));   // unrar failed - retry with 7z
                return;
            }
            emitSuccess();
        });
        if (!launch(proc, "unrar",
                    {"x", "-o+", archivePath, extractDir + "/"}))  {
            proc->deleteLater();
            trySevenZ(QStringLiteral("unrar|7z"));   // unrar not found - try 7z directly
        } else {
            m_running.insert(installToken, proc);
        }

    } else {
        // 7z handles everything else (7z, fomod, tar, gz, bz2, xz, iso, …)
        auto *proc = new QProcess(this);
        connect(proc, &QProcess::finished, this,
                [this, proc, archivePath, extractDir, installToken, emitSuccess]
                (int code, QProcess::ExitStatus) {
            m_running.remove(installToken);
            proc->deleteLater();
            if (takeCancelled(installToken)) {
                emit extractionCancelled(archivePath, extractDir, installToken);
                return;
            }
            if (code != 0) {
                logExtractFailure("7z", archivePath, extractDir, code, proc);
                emit extractionFailed(archivePath, extractDir, installToken,
                                      ExtractFailKind::NonzeroExit,
                                      QString::number(code));
                return;
            }
            emitSuccess();
        });
        if (!launch(proc, "7z",
                    {"x", archivePath, "-o" + extractDir, "-y"})) {
            proc->deleteLater();
            emit extractionFailed(archivePath, extractDir, installToken,
                                  ExtractFailKind::ProgramMissing, "7z");
        } else {
            m_running.insert(installToken, proc);
        }
    }
}
