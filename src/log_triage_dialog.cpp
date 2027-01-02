#include "log_triage_dialog.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFont>
#include <QLabel>
#include <QList>
#include <QMap>
#include <QPlainTextEdit>
#include <QVBoxLayout>
#include <QWidget>
#include <Qt>

#include <algorithm>

#include "log_triage.h"
#include "translator.h"

namespace openmw {

namespace {

// "Most actionable first": the master-order crashes, then plugins that don't
// exist, then missing assets, then anything we couldn't classify. Save-game
// dependencies sort LAST: they are benign and cannot be fixed by reinstalling,
// so they must never head a list the user reads as "what is broken".
int kindRank(LogIssueKind k)
{
    switch (k) {
        case LogIssueKind::MissingMaster:      return 0;
        case LogIssueKind::MissingPlugin:      return 1;
        case LogIssueKind::MissingAsset:       return 2;
        case LogIssueKind::MissingCellRef:     return 3;
        case LogIssueKind::OtherError:         return 4;
        case LogIssueKind::SaveGameDependency: return 5;
    }
    return 6;
}

QString kindLabel(LogIssueKind k)
{
    switch (k) {
        case LogIssueKind::MissingMaster:  return T("log_triage_kind_master");
        case LogIssueKind::MissingPlugin:  return T("log_triage_kind_plugin");
        case LogIssueKind::MissingAsset:   return T("log_triage_kind_asset");
        case LogIssueKind::MissingCellRef: return T("log_triage_kind_cellref");
        case LogIssueKind::OtherError:     return T("log_triage_kind_other");
        case LogIssueKind::SaveGameDependency: return T("log_triage_kind_savedep");
    }
    return QString();
}

} // namespace

void showTriageDialog(QWidget *parent, const LogTriageReport &report,
                      const QString &logPath)
{
    // -- Group issues by suspect mod for the display ---
    //
    // Mods that show up in the log get a named group; issues with no resolved
    // suspect land under a single "Unattributed" bucket so the user still sees
    // them.
    const QString unattributed = T("log_triage_unattributed");
    QMap<QString, QList<LogIssue>> grouped;
    for (const LogIssue &i : report.issues) {
        const QString key = i.suspectMod.isEmpty() ? unattributed : i.suspectMod;
        grouped[key].append(i);
    }
    for (auto it = grouped.begin(); it != grouped.end(); ++it) {
        std::sort(it.value().begin(), it.value().end(),
                  [](const LogIssue &a, const LogIssue &b) {
            const int ra = kindRank(a.kind);
            const int rb = kindRank(b.kind);
            if (ra != rb) return ra < rb;
            return a.target.compare(b.target, Qt::CaseInsensitive) < 0;
        });
    }

    // -- Render ---
    QString summary;
    summary += QString("%1: %2\n").arg(T("log_triage_log_path"), logPath);
    summary += T("log_triage_summary_counts")
               .arg(report.errorLines)
               .arg(report.issues.size())
               .arg(grouped.size()) + "\n";

    QString body;
    if (report.issues.isEmpty()) {
        body = T("log_triage_none");
    } else {
        for (auto it = grouped.constBegin(); it != grouped.constEnd(); ++it) {
            const QString &mod = it.key();
            body += QString("\n=== %1 ===\n").arg(mod);
            for (const LogIssue &i : it.value()) {
                body += "  [" + kindLabel(i.kind) + "] " + i.target;
                if (!i.parent.isEmpty())
                    body += " → " + T("log_triage_needs") + " " + i.parent;
                // How often, when it was more than once: the weight of an
                // error is part of reading it.
                if (i.count > 1)
                    body += QStringLiteral("  ×%1").arg(i.count);
                body += "\n";
                body += "      " + i.detail.trimmed() + "\n";
            }
        }
        // One explanation, appended once, when any save-game dependency was
        // reported. Without it the entries still read as "my mods are broken",
        // which is the confusion this classification exists to end.
        const bool anySaveDep = std::any_of(
            report.issues.constBegin(), report.issues.constEnd(),
            [](const LogIssue &i) {
                return i.kind == LogIssueKind::SaveGameDependency;
            });
        if (anySaveDep)
            body += "\n=== " + T("log_triage_kind_savedep") + " ===\n"
                  + T("log_triage_savedep_note") + "\n";

        // Same idea for cell references: on their own they read as noise, and
        // the one thing worth knowing - a mod the load order is missing - is
        // not in the message.
        const bool anyCellRef = std::any_of(
            report.issues.constBegin(), report.issues.constEnd(),
            [](const LogIssue &i) { return i.kind == LogIssueKind::MissingCellRef; });
        if (anyCellRef) {
            body += "\n=== " + T("log_triage_kind_cellref") + " ===\n"
                  + T("log_triage_cellref_note") + "\n";
            if (report.cellRefsOmitted > 0)
                body += T("log_triage_cellref_more").arg(report.cellRefsOmitted) + "\n";
        }
    }

    QDialog dlg(parent);
    dlg.setWindowTitle(T("log_triage_title"));
    dlg.setMinimumSize(820, 560);
    auto *v = new QVBoxLayout(&dlg);

    auto *sumLbl = new QLabel(summary, &dlg);
    sumLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    sumLbl->setStyleSheet(
        "background: #f4f1ee; padding: 8px; border-radius: 4px; "
        "font-family: monospace;");
    v->addWidget(sumLbl);

    auto *bodyEdit = new QPlainTextEdit(&dlg);
    bodyEdit->setReadOnly(true);
    bodyEdit->setLineWrapMode(QPlainTextEdit::NoWrap);
    bodyEdit->setFont(QFont("monospace"));
    bodyEdit->setPlainText(body);
    v->addWidget(bodyEdit, 1);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    v->addWidget(btns);
    QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    dlg.exec();
}

} // namespace openmw
