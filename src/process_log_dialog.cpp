#include "process_log_dialog.h"

#include "subprocess.h"
#include "theme.h"

#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QTextCursor>
#include <QTimer>
#include <QVBoxLayout>
#include <sys/types.h>

#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace {

// Tool logs are usually UTF-8 but xEdit's family writes the system codepage
// for some paths; a byte run that is not UTF-8 is read as Latin-1 rather than
// shown as replacement characters.
QString decodeLog(const QByteArray &bytes)
{
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString        text = utf8(bytes);
    if (utf8.hasError()) text = QString::fromLatin1(bytes);
    return text;
}

} // namespace

ProcessLogDialog::ProcessLogDialog(QWidget *parent, const Labels &labels,
                                   const QString &program, const QStringList &args,
                                   const QList<QPair<QString, QString>> &extraEnv,
                                   const QString &workingDir, const QString &tailFile)
    : QDialog(parent), m_labels(labels), m_tailFile(tailFile)
{
    setWindowTitle(labels.title);
    setMinimumSize(760, 480);
    auto *v = new QVBoxLayout(this);

    auto *header = new QLabel(labels.header, this);
    header->setWordWrap(true);
    header->setStyleSheet(QStringLiteral("padding: 4px 2px;"));
    v->addWidget(header);

    auto *cmdLbl = new QLabel(
        labels.command.arg(program + QLatin1Char(' ') + args.join(QLatin1Char(' '))),
        this);
    cmdLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    cmdLbl->setWordWrap(true);
    cmdLbl->setStyleSheet(QStringLiteral("color: #666; font-family: monospace;"));
    v->addWidget(cmdLbl);

    m_log = new QPlainTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_log->setFont(theme::monospaceFont());
    v->addWidget(m_log, 1);

    m_status = new QLabel(labels.running, this);
    m_status->setStyleSheet(QStringLiteral("font-weight: bold; padding: 2px;"));
    v->addWidget(m_status);

    auto *btns = new QDialogButtonBox(this);
    m_button   = btns->addButton(labels.cancel, QDialogButtonBox::RejectRole);
    v->addWidget(btns);
    connect(m_button, &QPushButton::clicked, this, &ProcessLogDialog::onButton);

    m_proc = new QProcess(this);
    m_proc->setProgram(program);
    m_proc->setArguments(args);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    subprocess::applyEnv(*m_proc, extraEnv);
    if (!workingDir.isEmpty()) m_proc->setWorkingDirectory(workingDir);
#ifdef Q_OS_UNIX
    // Its own session, so Cancel can signal the wrapper, wine and the exe at
    // once (killProcessGroup).
    m_proc->setChildProcessModifier([] { ::setsid(); });
#endif

    connect(m_proc, &QProcess::readyReadStandardOutput, this, [this] {
        const QString text = decodeLog(m_proc->readAllStandardOutput());
        m_outcome.stdoutText += text;
        appendText(text);
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        if (m_finished) return;
        m_outcome.crashed = true;
        m_status->setText(m_labels.crashed);
        m_button->setText(m_labels.close);
    });
    connect(m_proc, &QProcess::finished, this, &ProcessLogDialog::onFinished);

    if (!m_tailFile.isEmpty()) {
        // Only what the run adds: an existing log is read from its end.
        const QFileInfo fi(m_tailFile);
        m_tailOffset = fi.exists() ? fi.size() : 0;
        m_tailTimer  = new QTimer(this);
        m_tailTimer->setInterval(500);
        connect(m_tailTimer, &QTimer::timeout, this, &ProcessLogDialog::pollTail);
    }
}

void ProcessLogDialog::appendText(const QString &text)
{
    if (text.isEmpty()) return;
    m_log->moveCursor(QTextCursor::End);
    m_log->insertPlainText(text);
    m_log->moveCursor(QTextCursor::End);
}

void ProcessLogDialog::pollTail()
{
    QFile f(m_tailFile);
    if (!f.exists()) return;
    const qint64 size = f.size();
    if (size < m_tailOffset) m_tailOffset = 0; // replaced or truncated: start over
    if (size == m_tailOffset) return;
    if (!f.open(QIODevice::ReadOnly)) return;
    if (!f.seek(m_tailOffset)) return;
    const QByteArray bytes = f.read(size - m_tailOffset);
    m_tailOffset += bytes.size();
    const QString text = decodeLog(bytes);
    m_outcome.tailText += text;
    QString           shown;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        if (i == lines.size() - 1 && lines[i].isEmpty())
            break; // the split's trailing piece
        shown += QStringLiteral("[log] ") + lines[i] + QLatin1Char('\n');
    }
    appendText(shown);
}

void ProcessLogDialog::onFinished(int code, QProcess::ExitStatus status)
{
    m_finished         = true;
    m_outcome.exitCode = code;
    m_outcome.crashed  = status == QProcess::CrashExit;
    if (m_tailTimer) {
        m_tailTimer->stop();
        pollTail(); // the lines written just before the exit
    }
    if (m_outcome.cancelled)
        m_status->setText(m_labels.cancelled);
    else if (m_outcome.crashed)
        m_status->setText(m_labels.crashed);
    else if (code == 0)
        m_status->setText(m_labels.doneOk);
    else
        m_status->setText(m_labels.doneNonzero.arg(code));
    m_button->setText(m_labels.close);
}

void ProcessLogDialog::killProcessGroup()
{
#ifdef Q_OS_UNIX
    const qint64 pid = m_proc->processId();
    if (pid > 0) {
        ::kill(-static_cast<pid_t>(pid), SIGTERM);
        if (!m_proc->waitForFinished(2000)) ::kill(-static_cast<pid_t>(pid), SIGKILL);
    }
#endif
    if (m_proc->state() != QProcess::NotRunning) {
        m_proc->kill();
        m_proc->waitForFinished(2000);
    }
}

void ProcessLogDialog::onButton()
{
    if (m_proc->state() != QProcess::NotRunning) {
        m_outcome.cancelled = true;
        killProcessGroup();
        m_status->setText(m_labels.cancelled);
        reject();
        return;
    }
    if (m_outcome.cancelled)
        reject();
    else
        accept();
}

void ProcessLogDialog::startInhibitor(const QString &why)
{
    // Both, because they hold different things off and neither does the
    // other's job: logind's inhibitor stops the machine suspending, and KDE's
    // PowerDevil does not watch logind for its own screen-off timer, so on
    // Plasma kde-inhibit is what keeps the screen awake. Each runs the next,
    // down to a sleep that is killed when the tool is done. Missing on this
    // desktop: that half is skipped, and the run is what it always was.
    const QString systemd =
        QStandardPaths::findExecutable(QStringLiteral("systemd-inhibit"));
    const QString kde = QStandardPaths::findExecutable(QStringLiteral("kde-inhibit"));
    if (systemd.isEmpty() && kde.isEmpty()) return;

    QStringList argv;
    if (!systemd.isEmpty())
        argv << systemd << QStringLiteral("--what=idle:sleep")
             << QStringLiteral("--mode=block")
             << QStringLiteral("--who=Nerevarine Organizer")
             << QStringLiteral("--why=") + why;
    if (!kde.isEmpty())
        argv << kde << QStringLiteral("--power") << QStringLiteral("--screenSaver");
    argv << QStringLiteral("sleep") << QStringLiteral("infinity");

    m_inhibit = new QProcess(this);
    m_inhibit->setProgram(argv.takeFirst());
    m_inhibit->setArguments(argv);
    m_inhibit->setStandardOutputFile(QProcess::nullDevice());
    m_inhibit->setStandardErrorFile(QProcess::nullDevice());
#ifdef Q_OS_UNIX
    // Its own session, so the whole chain goes with one signal rather than
    // leaving a sleep behind holding nothing.
    m_inhibit->setChildProcessModifier([] { ::setsid(); });
#endif
    m_inhibit->start();
}

void ProcessLogDialog::stopInhibitor()
{
    if (!m_inhibit) return;
#ifdef Q_OS_UNIX
    const qint64 pid = m_inhibit->processId();
    if (pid > 0) ::kill(-static_cast<pid_t>(pid), SIGTERM);
#endif
    if (!m_inhibit->waitForFinished(2000)) m_inhibit->kill();
    delete m_inhibit;
    m_inhibit = nullptr;
}

ProcessLogDialog::Outcome ProcessLogDialog::run()
{
    m_proc->start();
    if (!m_proc->waitForStarted(5000)) {
        m_outcome.started = false;
        m_outcome.crashed = true;
        return m_outcome;
    }
    m_outcome.started = true;
    // The tools run unattended for up to an hour: the screen must not go out
    // under them, and the machine must not suspend.
    startInhibitor(m_labels.title);
    if (m_tailTimer) m_tailTimer->start();
    // Shown rather than exec()'d, with a loop of our own: an hour of DynDOLOD
    // used to lock the whole window, and the one thing a user wants in that
    // hour is to play the game they are generating LOD for. The window stays
    // usable; what must not happen while a tool reads Data/ - a deploy, an
    // undeploy, another tool - is refused there instead (WindowShell::
    // toolRunning), which is the part the modality was really buying.
    setModal(false);
    setWindowModality(Qt::NonModal);
    show();
    raise();
    QEventLoop loop;
    connect(this, &QDialog::finished, &loop, &QEventLoop::quit);
    loop.exec();
    stopInhibitor();
    return m_outcome;
}
