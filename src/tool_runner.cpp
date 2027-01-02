#include "tool_runner.h"

#include "caseless_fs.h"
#include "logging.h"
#include "process_log_dialog.h"
#include "proton_tools.h"
#include "subprocess.h"
#include "tool_presets.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStringDecoder>
#include <QThread>

namespace tool_runner {

namespace {

QString decode(const QByteArray &bytes)
{
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString        text = utf8(bytes);
    if (utf8.hasError()) text = QString::fromLatin1(bytes);
    return text;
}

// The run without a window: the same process, nothing shown.
ProcessLogDialog::Outcome runHeadless(const proton_tools::Command &cmd)
{
    ProcessLogDialog::Outcome out;
    QProcess                  p;
    p.setProgram(cmd.program);
    p.setArguments(cmd.args);
    p.setProcessChannelMode(QProcess::MergedChannels);
    subprocess::applyEnv(p, cmd.env);
    if (!cmd.workingDir.isEmpty()) p.setWorkingDirectory(cmd.workingDir);
    p.start();
    if (!p.waitForStarted(5000)) {
        out.crashed = true;
        return out;
    }
    out.started = true;
    p.waitForFinished(-1);
    out.exitCode   = p.exitCode();
    out.crashed    = p.exitStatus() == QProcess::CrashExit;
    out.stdoutText = decode(p.readAllStandardOutput());
    return out;
}

} // namespace


QStringList outputsPresent(const tool_presets::Preset &preset, const QString &outputDir)
{
    QStringList out;
    if (outputDir.isEmpty()) return out;
    for (const QString &rel : preset.expectedOutputs + preset.optionalOutputs)
        if (caseless::exists(outputDir, rel)) out << rel;
    return out;
}

QString readLog(const QString &path)
{
    if (path.isEmpty()) return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return decode(f.readAll());
}

QString readLogTail(const QString &path, qint64 maxBytes)
{
    if (path.isEmpty() || maxBytes <= 0) return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const qint64 size = f.size();
    if (size <= maxBytes) return decode(f.readAll());
    if (!f.seek(size - maxBytes)) return {};
    QByteArray bytes = f.read(maxBytes);
    // Forward to the next line, so the first line is whole and the decoder
    // does not start in the middle of a multi-byte character.
    const int nl = bytes.indexOf('\n');
    if (nl >= 0) bytes = bytes.mid(nl + 1);
    return decode(bytes);
}

QString debugLogPathFor(const QString &logPath)
{
    static const QString kSuffix = QStringLiteral("_log.txt");
    if (!logPath.endsWith(kSuffix, Qt::CaseInsensitive)) return {};
    return logPath.chopped(kSuffix.size()) + QStringLiteral("_Debug_log.txt");
}

Result run(QWidget *parent, const ProcessLogDialog::Labels &labels,
           const proton_tools::Command &cmd, const tool_presets::Preset &preset,
           const QString &logPath, const QString &outputDir)
{
    Result r;
    if (!cmd.valid()) {
        r.judgement.verdict = tool_presets::Verdict::Failed;
        r.judgement.reason  = QStringLiteral("no command to run");
        return r;
    }

    if (!logPath.isEmpty() && QFileInfo::exists(logPath)) {
        const QString previous = logPath + QStringLiteral(".previous");
        QFile::remove(previous);
        if (QFile::rename(logPath, previous))
            r.previousLog = previous;
        else
            qCWarning(logging::lcTools)
                << "tools: could not move the old log aside:" << logPath;
    }

    qCInfo(logging::lcTools).noquote()
        << "tools: run" << cmd.program << cmd.args.join(QLatin1Char(' ')) << "(in"
        << cmd.workingDir << ")";

    if (parent) {
        ProcessLogDialog dlg(parent, labels, cmd.program, cmd.args, cmd.env,
                             cmd.workingDir, logPath);
        r.process = dlg.run();
    } else {
        r.process = runHeadless(cmd);
    }

    // The log may be flushed a moment after the exit.
    if (!logPath.isEmpty() && r.process.started) {
        for (int i = 0; i < 20 && !QFileInfo::exists(logPath); ++i) QThread::msleep(100);
    }
    r.logText = readLog(logPath);
    if (r.logText.isEmpty()) {
        // No log of its own: the tool did not exit the way it writes one. Its
        // debug log was written as it went, so the end of that is the account
        // of what happened - the tail only, since it reaches hundreds of
        // megabytes on a large list.
        constexpr qint64 kTail = 256 * 1024;
        r.logText = readLogTail(debugLogPathFor(logPath), kTail);
        if (!r.logText.isEmpty()) {
            r.fromDebugLog = true;
            qCInfo(logging::lcTools).noquote()
                << "tools: no" << QFileInfo(logPath).fileName()
                << "- judging by the tail of the debug log instead";
        }
    }
    r.outputsPresent = outputsPresent(preset, outputDir);
    r.judgement =
        tool_presets::judge(preset, r.logText, r.outputsPresent, r.process.exitCode,
                            r.process.crashed || !r.process.started, r.process.cancelled);
    qCInfo(logging::lcTools).noquote()
        << "tools:" << preset.key << "exit" << r.process.exitCode
        << (r.process.cancelled ? "cancelled"
            : r.process.crashed ? "crashed"
                                : "")
        << "->" << int(r.judgement.verdict) << r.judgement.reason;
    return r;
}

} // namespace tool_runner
