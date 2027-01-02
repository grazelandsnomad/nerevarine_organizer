#include "lod_flow.h"

#include "lod_preflight.h"
#include "lod_relevance.h"

#include "deploy_flow.h"
#include "modentry.h"
#include "modlist_doctor.h"
#include "process_log_dialog.h"
#include "proton_tools.h"
#include "scan_overlay.h"
#include "save_check.h"
#include "report_dialog.h"
#include "launch_warnings.h"
#include "launch_watch.h"
#include "async_guarded.h"
#include "bethesda_deploy.h"
#include "caseless_fs.h"
#include "game_adapter.h"
#include "logging.h"
#include "modlist_model.h"
#include "plugin_deleted.h"
#include "prompts.h"
#include "settings.h"
#include "tool_fetch.h"
#include "tool_locate.h"
#include "tool_presets.h"
#include "tool_runner.h"
#include "translation_keys.h"
#include "translator.h"
#include "user_state_paths.h"
#include "window_shell.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QEventLoop>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QProgressDialog>
#include <QSaveFile>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <utility>

namespace {

// xEdit's -B: and -C: parent: outside Data/, and ours to make.
QString scratchDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
           QStringLiteral("/xedit");
}

// What a look-up for a tool's folder gave (tool_locate.h), for the log.
void logFound(const QString &key, const tool_locate::Candidate &c)
{
    if (c.dir.isEmpty()) {
        qCInfo(logging::lcTools).noquote()
            << "tools: no" << key << "folder in the usual places";
        return;
    }
    qCInfo(logging::lcTools).noquote()
        << "tools:" << key << "folder found at" << c.dir << "-" << c.evidence
        << (c.firm() ? QString() : QStringLiteral("(not firm, suggested only)"));
}

// Where the LOD fingerprint lives: beside the deploy manifest, keyed the same
// way, so each modlist profile has its own.
QString lodStatePath(const QString &modlistPath)
{
    const QString key = QFileInfo(modlistPath).completeBaseName();
    return resolveUserStatePath(QStringLiteral("lod_generated_") + key +
                                QStringLiteral(".fingerprint"));
}

// The LOD record, which is a list of the enabled mods and the load order
// (lod_relevance.h). It replaced a digest that fitted in 256 bytes, so this
// reads the file whole.
QString readWhole(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.readAll());
}

void writeSmall(const QString &path, const QString &text)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(text.toUtf8());
    f.commit();
}

const char *lodStateName(LodFlow::LodState s)
{
    switch (s) {
    case LodFlow::LodState::Unsupported:
        return "unsupported";
    case LodFlow::LodState::Never:
        return "never";
    case LodFlow::LodState::Stale:
        return "stale";
    case LodFlow::LodState::Current:
        return "current";
    }
    return "?";
}

// A long comma-separated list as a block of lines. The report view does not
// wrap on purpose - paths and columns line up in it (report_dialog.cpp) - so
// eighty master names joined with ", " came out as one line with a scrollbar
// under it. `firstIndent` is what the heading already took on line one.
QString wrappedList(const QStringList &items, int firstIndent)
{
    constexpr int kColumns = 76;
    const QString indent   = QStringLiteral("    ");
    QString       out;
    int           used = firstIndent;
    for (int i = 0; i < items.size(); ++i) {
        QString piece = items.at(i);
        if (i + 1 < items.size()) piece += QLatin1Char(',');
        if (!out.isEmpty()) {
            if (used + 1 + piece.size() > kColumns) {
                out += QLatin1Char('\n') + indent;
                used = int(indent.size());
            } else {
                out += QLatin1Char(' ');
                ++used;
            }
        }
        out += piece;
        used += int(piece.size());
    }
    return out;
}

const tool_presets::Preset &customPreset()
{
    static const tool_presets::Preset p = [] {
        tool_presets::Preset c;
        c.kind = tool_presets::Kind::Custom;
        c.key  = QStringLiteral("custom");
        return c;
    }();
    return p;
}

} // namespace

LodFlow::LodFlow(WindowShell &shell, DeployFlow &deploy, QObject *parent)
    : QObject(parent), m_shell(shell), m_deploy(deploy)
{
    m_resolve = [](const QString &appId, const QString &anchor) {
        return proton_tools::resolvePrefix(appId, anchor);
    };
    m_run = [this](const ProcessLogDialog::Labels &labels,
                   const proton_tools::Command &cmd, const tool_presets::Preset &preset,
                   const QString &logPath, const QString &outputDir) {
        return tool_runner::run(m_shell.dialogParent(), labels, cmd, preset, logPath,
                                outputDir);
    };
    m_askUncertain = [this](const QString &label) {
        QWidget *w = m_shell.dialogParent();
        if (!w) return YesNo::No;
        return ui::confirm(w, T(Tk::tools_uncertain_title).arg(label),
                           T(Tk::tools_uncertain_body).arg(label))
                   ? YesNo::Yes
                   : YesNo::No;
    };
    m_askDeploy = [this](const QString &folder) {
        QWidget *w = m_shell.dialogParent();
        if (!w) return YesNo::No;
        return ui::confirm(w, T(Tk::tools_run_title),
                           T(Tk::tools_output_registered).arg(folder))
                   ? YesNo::Yes
                   : YesNo::No;
    };
    m_askClear = [this](const QString &folder) {
        QWidget *w = m_shell.dialogParent();
        if (!w) return YesNo::Yes;
        return ui::confirm(w, T(Tk::lod_clear_output_title),
                           T(Tk::lod_clear_output_body).arg(folder))
                   ? YesNo::Yes
                   : YesNo::No;
    };
    m_askStray = [this](const QStringList &rels) {
        QWidget *w = m_shell.dialogParent();
        if (!w) return YesNo::No;
        // The paths are the question: nothing leaves the game folder without
        // the user having read which files. No is the default button - this
        // one deletes, and Data/ is shared with the game.
        constexpr int kShow = 20;
        QStringList   shown = rels.mid(0, kShow);
        if (rels.size() > kShow)
            shown << T(Tk::lod_stray_more).arg(rels.size() - kShow);
        QMessageBox box(w);
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(T(Tk::lod_stray_title));
        box.setText(T(Tk::lod_stray_body).arg(shown.join(QLatin1Char('\n'))));
        box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        box.setDefaultButton(QMessageBox::No);
        return box.exec() == QMessageBox::Yes ? YesNo::Yes : YesNo::No;
    };
    m_askXEditSource = [this] {
        QWidget *w = m_shell.dialogParent();
        if (!w) return XEditSource::Cancel;
        QMessageBox box(w);
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(T(Tk::lod_qac_need_xedit_title));
        box.setText(T(Tk::lod_qac_need_xedit_body));
        QPushButton *dl = box.addButton(T(Tk::lod_qac_download), QMessageBox::AcceptRole);
        QPushButton *pick = box.addButton(T(Tk::lod_qac_pick), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(dl);
        box.exec();
        if (box.clickedButton() == dl) return XEditSource::Download;
        if (box.clickedButton() == pick) return XEditSource::Pick;
        return XEditSource::Cancel;
    };
    m_pickXEditFolder = [this](const QString &current) {
        QWidget *w = m_shell.dialogParent();
        if (!w) return QString();
        return QFileDialog::getExistingDirectory(
            w, T(Tk::lod_qac_pick), current.isEmpty() ? QDir::homePath() : current);
    };
    m_download = [this](const QString &toolsRoot, QString *error) -> QString {
        // The pinned xEdit 4.0.4: fetched behind a progress dialog, unpacked
        // with 7z into its own folder under the tools root.
        const tool_fetch::Release &rel = tool_fetch::xEdit404();
        if (!m_net) m_net = new QNetworkAccessManager(this);
        const QString archive = toolsRoot + QStringLiteral("/downloads/") + rel.assetName;
        QWidget      *w       = m_shell.dialogParent();
        QProgressDialog dlg(T(Tk::tools_download_title).arg(rel.assetName),
                            T(Tk::tools_dialog_cancel), 0, 100, w);
        dlg.setWindowModality(Qt::WindowModal);
        dlg.setMinimumDuration(0);
        dlg.setAutoClose(false);
        dlg.setAutoReset(false);
        QEventLoop loop;
        bool       ok = false;
        QString    why;
        tool_fetch::download(
            *m_net, rel, archive, this,
            [&dlg](qint64 received, qint64 total) {
                if (total > 0) dlg.setValue(int(100 * received / total));
            },
            [&](bool good, const QString &reason) {
                ok  = good;
                why = reason;
                loop.quit();
            });
        QObject::connect(&dlg, &QProgressDialog::canceled, &loop, [&] {
            ok  = false;
            why = T(Tk::tools_dialog_cancelled);
            loop.quit();
        });
        if (w) dlg.show();
        loop.exec();
        dlg.close();
        if (!ok) {
            if (error) *error = T(Tk::tools_download_failed).arg(rel.assetName, why);
            return {};
        }
        const QString folder = toolsRoot + QLatin1Char('/') + rel.folderName;
        QString       detail;
        if (!tool_fetch::extract7z(archive, folder, &detail)) {
            if (error) *error = T(Tk::tools_extract_failed).arg(rel.assetName, detail);
            return {};
        }
        return folder;
    };
    m_askPreflight = [this](const lod_preflight::Findings &f, const QString &text) {
        QWidget *w = m_shell.dialogParent();
        if (!w) return PreflightAnswer::Cancel;
        const lod_preflight::Finding *fix   = f.firstFixable();
        const auto                    count = [&f](lod_preflight::Severity sev) {
            return int(std::count_if(
                f.items.cbegin(), f.items.cend(),
                [sev](const lod_preflight::Finding &x) { return x.severity == sev; }));
        };
        const QString summary = f.empty()
                                    ? T(Tk::lod_preflight_clean)
                                    : T(Tk::lod_preflight_summary)
                                          .arg(count(lod_preflight::Severity::Blocker))
                                          .arg(count(lod_preflight::Severity::Warning));
        const QString safe    = f.blocked() ? QString() : T(Tk::lod_preflight_continue);
        QString       fixLabel;
        if (fix) {
            switch (fix->fix) {
            case lod_preflight::Fix::EnableRow:
                fixLabel = T(Tk::lod_fix_enable_row);
                break;
            case lod_preflight::Fix::MoveRowBelow:
                fixLabel = T(Tk::lod_fix_move_below);
                break;
            case lod_preflight::Fix::Deploy:
                fixLabel = T(Tk::lod_fix_deploy);
                break;
            case lod_preflight::Fix::QuickAutoClean:
                fixLabel = T(Tk::lod_fix_quick_auto_clean);
                break;
            case lod_preflight::Fix::PickToolFolder:
                fixLabel = T(Tk::lod_fix_pick_folder);
                break;
            case lod_preflight::Fix::None:
                break;
            }
        }
        switch (ui::chooseMonospaceReport(w, T(Tk::lod_preflight_title), text, 760, 480,
                                          summary, safe, fixLabel)) {
        case ui::ReportChoice::Safe:
            return PreflightAnswer::Continue;
        case ui::ReportChoice::Destructive:
            return PreflightAnswer::Fix;
        case ui::ReportChoice::Cancel:
            break;
        }
        return PreflightAnswer::Cancel;
    };
    m_gameRunning = [](const QString &exeName) {
        return !exeName.isEmpty() &&
               launch_watch::processRunning(launch_watch::runningCommandLines(), exeName);
    };
    m_pickToolFolder = [this](const QString &current, const QString &title) {
        QWidget *w = m_shell.dialogParent();
        if (!w) return QString();
        return QFileDialog::getExistingDirectory(
            w, title.isEmpty() ? T(Tk::lod_pick_tool_folder_title) : title,
            current.isEmpty() ? QDir::homePath() : current);
    };
    m_locate = [](const tool_locate::Request &req) { return tool_locate::find(req); };
}

QString LodFlow::toolDirKey(const tool_presets::Preset &preset)
{
    switch (preset.kind) {
    case tool_presets::Kind::TexGen:
    case tool_presets::Kind::DynDOLOD:
        return QStringLiteral("dyndolod");
    case tool_presets::Kind::XLodGen:
        return QStringLiteral("xlodgen");
    case tool_presets::Kind::XEditQuickAutoClean:
        return QStringLiteral("xedit");
    case tool_presets::Kind::PGPatcher:
        return QStringLiteral("pgpatcher");
    case tool_presets::Kind::Custom:
        return {};
    }
    return {};
}

QString LodFlow::firstExistingExe(const QString &dir, const QStringList &candidates)
{
    return tool_locate::exeIn(dir, candidates);
}

tool_locate::Request LodFlow::locateRequest(const Context &ctx, const QString &key) const
{
    using namespace tool_presets;
    tool_locate::Request r;
    r.key     = key;
    r.gameTag = gameTag(ctx.gameId);
    r.dataDir = ctx.dataDir;
    QStringList         rowPaths;
    const ModlistModel &model = m_shell.model();
    for (int i : m_shell.rowOrderForPersist()) {
        const ModEntry &e = model.at(i);
        if (e.isMod() && !e.modPath.isEmpty()) rowPaths << e.modPath;
    }
    const tool_locate::Roots roots =
        tool_locate::defaultRoots(ctx.modsDir, m_deploy.gameRoot(), rowPaths);
    r.roots        = roots.deep;
    r.shallowRoots = roots.shallow;
    // The other tools' folders, when set: they tend to sit side by side.
    for (const char *other : {"dyndolod", "xedit", "xlodgen", "pgpatcher"}) {
        const QString k = QLatin1String(other);
        if (k == key) continue;
        const QString dir = Settings::toolDir(ctx.gameId, k);
        if (!dir.isEmpty()) r.siblingsOf << dir;
    }
    if (key == QLatin1String("dyndolod")) {
        if (const Preset *dyn = find(Kind::DynDOLOD))
            r.exeCandidates = exeCandidatesFor(*dyn, ctx.gameId);
        if (const Preset *tex = find(Kind::TexGen))
            r.alsoRequired = exeCandidatesFor(*tex, ctx.gameId);
        if (!r.gameTag.isEmpty())
            r.logRelPath =
                QStringLiteral("Logs/DynDOLOD_") + r.gameTag + QStringLiteral("_log.txt");
    } else if (key == QLatin1String("xedit")) {
        if (const Preset *qac = find(Kind::XEditQuickAutoClean))
            r.exeCandidates = exeCandidatesFor(*qac, ctx.gameId);
        const QString name = xeditName(ctx.gameId);
        if (!name.isEmpty()) {
            r.logRelPath = name + QStringLiteral("_log.txt");
            r.folderHints << QLatin1Char('*') + name.toLower() + QLatin1Char('*');
        }
        if (!ctx.prefix.compatdata.isEmpty())
            r.registryFile = ctx.prefix.compatdata + QStringLiteral("/pfx/user.reg");
    } else if (key == QLatin1String("xlodgen")) {
        if (const Preset *x = find(Kind::XLodGen))
            r.exeCandidates = exeCandidatesFor(*x, ctx.gameId);
    } else if (key == QLatin1String("pgpatcher")) {
        if (const Preset *pg = find(Kind::PGPatcher))
            r.exeCandidates = exeCandidatesFor(*pg, ctx.gameId);
        // It is normally installed as a mod folder, which is how it reaches
        // the library at all, and its log sits beside the exe.
        r.logRelPath = QStringLiteral("PGPatcher.log");
        r.folderHints << QStringLiteral("*pgpatcher*") << QStringLiteral("*parallaxgen*");
    }
    return r;
}

QString LodFlow::locatedEvidence(const tool_locate::Candidate &c, const QString &gameTag)
{
    if (c.fromRegistry) return T(Tk::lod_pf_tool_folder_evidence_registry);
    if (c.tier == 3) {
        const QString output =
            c.log.outputDir.isEmpty()
                ? QString()
                : T(Tk::lod_pf_tool_folder_evidence_output).arg(c.log.outputDir);
        return T(Tk::lod_pf_tool_folder_evidence_log)
            .arg(c.log.written.toString(QStringLiteral("yyyy-MM-dd HH:mm")), output);
    }
    if (c.tier == 2)
        return T(Tk::lod_pf_tool_folder_evidence_tag)
            .arg(gameTag.isEmpty() ? QStringLiteral("?") : gameTag);
    return T(Tk::lod_pf_tool_folder_evidence_exes);
}

std::optional<LodFlow::Context> LodFlow::context(bool tell)
{
    QWidget *w = m_shell.dialogParent();
    Context  c;
    c.gameId  = m_shell.currentGameId();
    c.adapter = GameAdapterRegistry::find(c.gameId);
    if (!c.adapter || c.adapter->dataSubdir().isEmpty() ||
        tool_presets::gameSwitch(c.gameId).isEmpty()) {
        if (tell && w) ui::info(w, T(Tk::tools_run_title), T(Tk::tools_unsupported_game));
        return std::nullopt;
    }
    c.dataDir = m_deploy.gameData().dataDir;
    if (c.dataDir.isEmpty()) {
        if (tell && w) ui::warn(w, T(Tk::tools_run_title), T(Tk::tools_no_data_dir));
        return std::nullopt;
    }
    c.modsDir = m_shell.modsDir();
    c.prefix  = m_resolve(c.adapter->steamAppId(), c.dataDir);
    if (!c.prefix.valid()) {
        qCWarning(logging::lcTools)
            << "tools: no prefix for" << c.gameId << c.prefix.problem;
        if (tell && w)
            ui::warn(w, T(Tk::tools_run_title),
                     T(Tk::tools_no_prefix).arg(c.prefix.problem));
        return std::nullopt;
    }
    c.paths.dataDir    = c.dataDir;
    c.paths.modsDir    = c.modsDir;
    c.paths.scratchDir = scratchDir();
    return c;
}

ProcessLogDialog::Labels LodFlow::labelsFor(const QString &label,
                                            const QString &header) const
{
    ProcessLogDialog::Labels l;
    l.title       = T(Tk::tools_dialog_title) + QStringLiteral(" - ") + label;
    l.header      = header.isEmpty() ? T(Tk::tools_dialog_header).arg(label) : header;
    l.command     = T(Tk::tools_dialog_command);
    l.running     = T(Tk::tools_dialog_running);
    l.cancel      = T(Tk::tools_dialog_cancel);
    l.close       = T(Tk::tools_dialog_close);
    l.cancelled   = T(Tk::tools_dialog_cancelled);
    l.crashed     = T(Tk::tools_dialog_crashed);
    l.doneOk      = T(Tk::tools_dialog_done_ok);
    l.doneNonzero = T(Tk::tools_dialog_done_nonzero);
    return l;
}

tool_runner::Result LodFlow::runTool(const Context &ctx, const Run &run)
{
    const tool_presets::Preset &preset = run.preset ? *run.preset : customPreset();
    const proton_tools::Command cmd =
        proton_tools::forThisOs(ctx.prefix, run.exePath, run.args);
    if (preset.kind == tool_presets::Kind::XEditQuickAutoClean) {
        QDir().mkpath(ctx.paths.scratchDir + QStringLiteral("/backup"));
        QDir().mkpath(ctx.paths.scratchDir + QStringLiteral("/cache"));
    }
    emit                      toolStarted(run.label);
    const tool_runner::Result result =
        m_run(labelsFor(run.label, run.header), cmd, preset, run.logPath, run.outputDir);
    emit toolFinished();
    return result;
}

void LodFlow::runAndFollowUp(const Context &ctx, const Run &run)
{
    const tool_runner::Result r = runTool(ctx, run);
    using V                     = tool_presets::Verdict;
    V v                         = r.judgement.verdict;
    if (v == V::Cancelled) {
        m_shell.showStatus(T(Tk::tools_dialog_cancelled), 8000);
        return;
    }
    if (v == V::Uncertain)
        v = m_askUncertain(run.label) == YesNo::Yes ? V::Success : V::Failed;
    if (v != V::Success) {
        m_shell.reportResult(
            T(Tk::tools_failed_title).arg(run.label),
            T(Tk::tools_failed_body)
                .arg(r.judgement.reason, r.judgement.evidence.join(QLatin1Char('\n'))),
            /*warning=*/true);
        return;
    }
    if (run.outputDir.isEmpty() || !run.registerOutput) {
        m_shell.showStatus(T(Tk::tools_dialog_done_ok), 5000);
        return;
    }
    if (registerOutput(run.outputDir) == Registered::Missing) {
        m_shell.reportResult(T(Tk::tools_run_title),
                             T(Tk::tools_output_missing).arg(run.outputDir),
                             /*warning=*/true);
        return;
    }
    if (m_askDeploy(QFileInfo(run.outputDir).fileName()) == YesNo::Yes)
        m_deploy.onDeployBethesda();
}

LodFlow::Registered LodFlow::registerOutput(const QString &folder)
{
    const QString clean = QDir::cleanPath(folder);
    if (clean.isEmpty() || !QDir(clean).exists()) return Registered::Missing;
    const QString canon = QFileInfo(clean).canonicalFilePath();

    // The row for this folder, by its path however it is spelled: the
    // installer's, the user's, or one reached through a symlinked library.
    const auto rowFor = [&]() -> int {
        const QList<ModEntry> all = m_shell.model().all();
        for (int i = 0; i < all.size(); ++i) {
            const ModEntry &e = all.at(i);
            if (!e.isMod() || e.modPath.isEmpty()) continue;
            const QString p = QDir::cleanPath(e.modPath);
            if (p == clean) return i;
            if (!canon.isEmpty() && QFileInfo(p).canonicalFilePath() == canon) return i;
        }
        return -1;
    };

    int        row   = rowFor();
    const bool fresh = row < 0;
    if (row < 0) {
        // Appends, ticks, stamps the date, marks the deploy stale and saves.
        m_shell.installFolderAsMod(clean);
        row = rowFor();
        if (row < 0) {
            qCWarning(logging::lcTools)
                << "tools: installFolderAsMod made no row for" << clean;
            return Registered::Missing;
        }
        qCInfo(logging::lcTools) << "tools: new row for" << clean;
    } else {
        // The row was there (the user's, or adoption's). Its files changed
        // under it, which the deploy fingerprint cannot see: say so by hand.
        m_shell.setRowChecked(m_shell.model().rowId(row), true);
        m_deploy.markDeployStale(m_shell.modlistPath());
        m_shell.saveModList();
        qCInfo(logging::lcTools) << "tools: existing row re-enabled for" << clean;
    }
    m_shell.moveRowToEnd(m_shell.model().rowId(row));
    m_shell.updateSectionCounts();
    return fresh ? Registered::Added : Registered::Reused;
}

// -- Tools > Generate LODs: the pre-flight -------------------------------------

QUuid LodFlow::rowIdFor(const QString &modPath) const
{
    const ModlistModel &model = const_cast<WindowShell &>(m_shell).model();
    const int           r     = model.findByModPath(modPath);
    return r >= 0 ? model.rowId(r) : QUuid();
}

QString LodFlow::renderFindings(const lod_preflight::Findings &findings,
                                const lod_preflight::Facts    &facts)
{
    using namespace lod_preflight;
    QStringList out;
    if (facts.toolDirDetected)
        out << T(Tk::lod_pf_tool_folder_found).arg(facts.toolDir, facts.toolDirEvidence)
            << QString();
    for (const Finding &f : findings.items) {
        const QString mark =
            f.severity == Severity::Blocker ? QStringLiteral("✗ ") : QStringLiteral("! ");
        QString head;
        switch (f.kind) {
        case Kind::ToolFolderMissing:
            head = T(Tk::lod_pf_tool_folder_missing);
            break;
        case Kind::TexGenMissing:
            head = T(Tk::lod_pf_texgen_missing).arg(f.subject);
            break;
        case Kind::DynDOLODMissing:
            head = T(Tk::lod_pf_dyndolod_missing).arg(f.subject);
            break;
        case Kind::ResourcesMissing:
            head = T(Tk::lod_pf_resources_missing);
            break;
        case Kind::ResourcesDisabled:
            head = T(Tk::lod_pf_resources_disabled).arg(f.subject);
            break;
        case Kind::DllNgScriptsLose:
            head = T(Tk::lod_pf_dllng_scripts_lose).arg(f.subject, f.target);
            break;
        case Kind::TreeOverhaulsClash:
            head = T(Tk::lod_pf_tree_clash).arg(f.subject, f.target);
            break;
        case Kind::DeletedReferences:
            head = T(Tk::lod_pf_deleted_refs);
            break;
        case Kind::NeverDeployed:
            head = T(Tk::lod_pf_never_deployed);
            break;
        case Kind::DeployStale:
            head = T(Tk::lod_pf_deploy_stale);
            break;
        case Kind::GameRunning:
            head = T(Tk::lod_pf_game_running);
            break;
        }
        out << mark + head;
        if (f.kind == Kind::DeletedReferences) {
            for (const QString &line : f.detail) {
                const QStringList cols = line.split(QLatin1Char('\t'));
                out << QStringLiteral("    ") + T(Tk::lod_pf_deleted_refs_line)
                                                    .arg(cols.value(0), cols.value(1),
                                                         cols.value(2), cols.value(3));
            }
            out << QStringLiteral("    ") + T(Tk::lod_pf_deleted_refs_how);
        } else {
            if (f.kind == Kind::ToolFolderMissing && !f.detail.isEmpty())
                out << QStringLiteral("    ") + T(Tk::lod_pf_tool_folder_candidates);
            for (const QString &line : f.detail) out << QStringLiteral("    ") + line;
        }
        out << QString();
    }
    if (findings.empty()) out << T(Tk::lod_preflight_clean) << QString();
    // The headings' own width is where the first line starts, whatever the
    // translation makes of them.
    const auto listed = [](Tk key, const QStringList &items) {
        const QString heading = T(key);
        const int     at      = int(heading.indexOf(QStringLiteral("%1")));
        return heading.arg(wrappedList(items, at > 0 ? at : 0));
    };
    if (!facts.scannedMasters.isEmpty())
        out << listed(Tk::lod_pf_scanned, facts.scannedMasters);
    if (!facts.absentMasters.isEmpty())
        out << listed(Tk::lod_pf_absent, facts.absentMasters);
    return out.join(QLatin1Char('\n'));
}

void LodFlow::onGenerateLods()
{
    // A wizard is a chain of modal runs and asynchronous deploys; a second one
    // started over it would take the Wizard out from under the first.
    if (m_wizard) return;
    const std::optional<Context> ctx = context(/*tell=*/true);
    if (!ctx) return;
    runPreflight(*ctx);
}

void LodFlow::runPreflight(const Context &ctx)
{
    using namespace lod_preflight;
    // The folder as set. When none is, the worker looks for it (tool_locate.h)
    // and the continuation stores a firm find; settings stay on this thread.
    const QString setDir = Settings::toolDir(ctx.gameId, QStringLiteral("dyndolod"));
    std::optional<tool_locate::Request> locate;
    if (setDir.isEmpty()) locate = locateRequest(ctx, QStringLiteral("dyndolod"));

    // The list's inputs, gathered here; the folders are read on the worker.
    QList<RowInput>     rows;
    const ModlistModel &model = m_shell.model();
    for (int i : m_shell.rowOrderForPersist()) {
        const ModEntry &e = model.at(i);
        if (!e.isMod() || !e.isInstalled() || e.modPath.isEmpty()) continue;
        rows << RowInput{e.effectiveName(), e.modPath, e.checked};
    }
    QSet<QString> active;
    for (const QString &p :
         save_check::activePlugins(Settings::pluginsTxtPath(ctx.gameId)))
        active << p.toLower();
    for (const QString &p : m_shell.loadOrder()) active << p.toLower();
    const bool running =
        m_gameRunning(ctx.adapter ? ctx.adapter->steamLayout().exe : QString());
    const bool    everDeployed = m_deploy.everDeployed();
    const bool    deployStale  = m_deploy.deployIsStale();
    const QString modsDir      = ctx.modsDir;

    // The masters, on the same worker: 110 MB of plugin to map and walk.
    // Progress through a packed atomic a timer reads, the deploy's shape,
    // since the worker must not touch this object (async_guarded.h).
    const QStringList names = tool_presets::officialMastersToScan(ctx.gameId) +
                              creationClubMasters(m_deploy.gameRoot(), ctx.dataDir);
    auto cell = std::make_shared<std::atomic<qint64>>(0);
    if (ScanOverlay *overlay = m_shell.deployOverlay())
        overlay->begin(T(Tk::lod_preflight_scanning));
    if (!m_progressTimer) {
        m_progressTimer = new QTimer(this);
        m_progressTimer->setInterval(100);
    }
    QObject::disconnect(m_progressTimer, nullptr, nullptr, nullptr);
    connect(m_progressTimer, &QTimer::timeout, this, [this, cell] {
        const qint64 packed = cell->load(std::memory_order_relaxed);
        const int    done   = int(packed >> 32);
        const int    total  = int(packed & 0xffffffff);
        if (ScanOverlay *overlay = m_shell.deployOverlay(); total > 0 && overlay)
            overlay->setPercent(int(100LL * done / total));
    });
    m_progressTimer->start();

    const QString     baseMaster = tool_presets::baseMaster(ctx.gameId);
    const QString     dataDir    = ctx.dataDir;
    const ToolLocator locator    = m_locate;
    async::guarded(
        this,
        [setDir, locate, locator, modsDir, rows, active, everDeployed, deployStale,
         running, dataDir, names, baseMaster, cell](LodFlow *) {
            PreflightResult r;
            QString         toolDir = setDir;
            if (locate) {
                r.looked = true;
                r.found  = locator(*locate);
                if (r.found.firm()) toolDir = r.found.dir;
            }
            r.facts = gather(toolDir, modsDir, rows, active, everDeployed, deployStale,
                             running);
            r.scan = scanMasters(dataDir, names, baseMaster, [cell](int done, int total) {
                cell->store((qint64(done) << 32) | qint64(total),
                            std::memory_order_relaxed);
            });
            return r;
        },
        [ctx](LodFlow *self, PreflightResult r) {
            self->onPreflightScanned(ctx, std::move(r));
        });
}

void LodFlow::onPreflightScanned(const Context &ctx, PreflightResult r)
{
    if (m_progressTimer) m_progressTimer->stop();
    if (ScanOverlay *overlay = m_shell.deployOverlay()) overlay->finish();
    lod_preflight::Facts facts = std::move(r.facts);
    facts.deleted              = r.scan.dirty;
    facts.scannedMasters       = r.scan.scanned;
    facts.absentMasters        = r.scan.absent;
    if (r.looked) {
        // Firm: stored and reported as found. Loose: the candidates go on the
        // finding and the picker starts at the best of them.
        logFound(QStringLiteral("dyndolod"), r.found);
        if (r.found.firm()) {
            Settings::setToolDir(ctx.gameId, QStringLiteral("dyndolod"), r.found.dir);
            facts.toolDirDetected = true;
            facts.toolDirEvidence =
                locatedEvidence(r.found, tool_presets::gameTag(ctx.gameId));
        } else {
            if (!r.found.dir.isEmpty()) facts.toolDirCandidates << r.found.dir;
            facts.toolDirCandidates << r.found.alternatives;
        }
    }

    const lod_preflight::Findings findings = lod_preflight::evaluate(facts);
    const QString                 text     = renderFindings(findings, facts);
    qCInfo(logging::lcTools).noquote()
        << "lod: pre-flight" << findings.items.size() << "finding(s)"
        << (findings.blocked() ? "blocked" : "clear");
    switch (m_askPreflight(findings, text)) {
    case PreflightAnswer::Continue:
        if (!findings.blocked()) onPreflightPassed(ctx);
        return;
    case PreflightAnswer::Fix:
        if (const lod_preflight::Finding *fix = findings.firstFixable())
            applyFix(ctx, *fix);
        return;
    case PreflightAnswer::Cancel:
        return;
    }
}

void LodFlow::applyFix(const Context &ctx, const lod_preflight::Finding &finding)
{
    using lod_preflight::Fix;
    switch (finding.fix) {
    case Fix::EnableRow:
        m_shell.setRowChecked(rowIdFor(finding.subjectPath), true);
        runPreflight(ctx);
        return;
    case Fix::MoveRowBelow:
        m_shell.moveRowBelow(rowIdFor(finding.subjectPath), finding.targetPath);
        runPreflight(ctx);
        return;
    case Fix::Deploy:
        // The deploy runs on a worker and ends with gameFolderChanged; the
        // pre-flight runs again then. A cancelled deploy ends it here.
        connect(
            &m_deploy, &DeployFlow::gameFolderChanged, this,
            [this, ctx] { runPreflight(ctx); }, Qt::SingleShotConnection);
        m_deploy.onDeployBethesda();
        return;
    case Fix::QuickAutoClean: {
        QStringList plugins;
        for (const QString &line : finding.detail)
            plugins << line.section(QLatin1Char('	'), 0, 0);
        if (cleanMasters(ctx, plugins)) runPreflight(ctx);
        return;
    }
    case Fix::PickToolFolder: {
        const QString current = Settings::toolDir(ctx.gameId, QStringLiteral("dyndolod"));
        const QString dir = m_pickToolFolder(
            current.isEmpty() ? finding.subject : current,
            T(Tk::lod_pick_tool_folder_title));
        if (dir.isEmpty()) return;
        Settings::setToolDir(ctx.gameId, QStringLiteral("dyndolod"), dir);
        runPreflight(ctx);
        return;
    }
    case Fix::None:
        return;
    }
}

void LodFlow::onPreflightPassed(const Context &ctx)
{
    emit preflightPassed();
    m_wizard          = std::make_unique<Wizard>();
    m_wizard->ctx     = ctx;
    m_wizard->toolDir = Settings::toolDir(ctx.gameId, QStringLiteral("dyndolod"));
    m_shell.showStatus(T(Tk::lod_preflight_passed), 5000);
    clearPreviousOutputs();
}

void LodFlow::clearPreviousOutputs()
{
    if (!m_wizard) return;
    bool cleared = false;
    for (const tool_presets::Kind kind :
         {tool_presets::Kind::TexGen, tool_presets::Kind::DynDOLOD}) {
        const tool_presets::Preset *preset = tool_presets::find(kind);
        if (!preset) continue;
        const QString dir = tool_presets::outputDir(*preset, m_wizard->ctx.paths);
        if (dir.isEmpty() || !QDir(dir).exists() || QDir(dir).isEmpty()) continue;
        if (m_askClear(QFileInfo(dir).fileName()) != YesNo::Yes) {
            // Kept on purpose. The tool will see it and stop; say so in the
            // report rather than let the run look like it failed for nothing.
            m_wizard->notes << T(Tk::lod_output_kept).arg(QFileInfo(dir).fileName());
            continue;
        }
        // The contents, not the folder: a row whose folder is gone reads as
        // uninstalled, and this one stands empty for the hour DynDOLOD takes.
        QDir d(dir);
        for (const QFileInfo &e :
             d.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden |
                             QDir::System)) {
            if (e.isDir() && !e.isSymLink()) QDir(e.absoluteFilePath()).removeRecursively();
            else QFile::remove(e.absoluteFilePath());
        }
        qCInfo(logging::lcTools) << "lod: emptied" << dir;
        cleared = true;
    }
    if (!cleared) {
        // Nothing was in the library to take out of the game folder: the deploy
        // would have nothing to remove, and it costs minutes on a large list.
        afterOutputsCleared(QString(), true);
        return;
    }
    // From here the LODs are on their way out of the game folder, so the record
    // that called them this list's stops being true now, not at the end: a run
    // stopped in between must not leave the button grey over LODs that are not
    // in the game any more.
    QFile::remove(lodStatePath(m_shell.modlistPath()));
    m_wizard->clearedOutputs = true;
    // The emptied folders are still deployed. This deploy is what takes them
    // out of Data/ (the manifest diff removes what is gone), and it reconciles
    // the load order, so DynDOLOD's own plugins leave the game's plugin list.
    m_shell.reconcileLoadOrder();
    m_deploy.deployNow(/*quiet=*/true, [this](const DeployFlow::DeployReport &r) {
        afterOutputsCleared(r.summary, r.ok);
    });
}

void LodFlow::afterOutputsCleared(const QString &summary, bool ok)
{
    if (!m_wizard) return;
    if (!ok) {
        abortWizard(T(Tk::lod_wizard_title), T(Tk::lod_deploy_failed).arg(summary));
        return;
    }
    // What an earlier generation still leaves in the game folder, and whose it
    // is. Asked only now the deploy has had its say: while the old output was
    // deployed it won every one of these paths, and the mods that ship their
    // own object LOD textures were invisible underneath it.
    const QStringList found = lod_preflight::generatedLodFiles(
        m_wizard->ctx.dataDir, tool_presets::gameTag(m_wizard->ctx.gameId));
    if (!found.isEmpty()) {
        const QHash<QString, QString> owners = m_deploy.deployedOwners();
        QStringList                   mods, stray;
        for (const QString &rel : found) {
            const QString owner = owners.value(rel.toLower());
            if (owner.isEmpty()) stray << rel;
            else if (!mods.contains(owner)) mods << owner;
        }
        if (!mods.isEmpty()) {
            // A mod in the list ships them (Beyond Skyrim: Bruma ships one for
            // its worldspace). They stay; TexGen asks about them, and the
            // answer is Ignore - said in the run window, where it is needed.
            m_wizard->modTexturesNote =
                T(Tk::lod_mod_lod_textures).arg(mods.mid(0, 4).join(QStringLiteral(", ")));
            m_wizard->notes << m_wizard->modTexturesNote;
            qCInfo(logging::lcTools).noquote()
                << "lod: object LOD textures of the list's own:"
                << mods.join(QStringLiteral(", "));
        }
        if (!stray.isEmpty()) {
            qCInfo(logging::lcTools)
                << "lod:" << stray.size() << "file(s) of an earlier generation no row owns";
            if (m_askStray(stray) == YesNo::Yes) {
                const QString root = QDir::cleanPath(m_wizard->ctx.dataDir);
                QStringList   dirs;
                int           gone = 0;
                for (const QString &rel : stray) {
                    const QString path = caseless::resolve(m_wizard->ctx.dataDir, rel);
                    if (path.isEmpty()) continue;
                    if (QFile::remove(path)) {
                        ++gone;
                        dirs << QFileInfo(path).path();
                    }
                }
                // The folders they leave empty, never the game's Data/ itself.
                dirs.removeDuplicates();
                for (const QString &d : dirs) {
                    QString up = QDir::cleanPath(d);
                    while (up.startsWith(root + QLatin1Char('/')) && QDir().rmdir(up))
                        up = QFileInfo(up).path();
                }
                qCInfo(logging::lcTools) << "lod: removed" << gone << "stray file(s)";
            } else {
                m_wizard->notes << T(Tk::lod_stray_kept).arg(stray.size());
            }
        }
    }
    runTexGen();
}

bool LodFlow::wizardStep(const tool_presets::Preset &preset, const QString &label,
                         Registered &registered, QString &outputDir)
{
    Wizard             &w     = *m_wizard;
    tool_presets::Paths paths = w.ctx.paths;
    paths.toolDir             = w.toolDir;
    outputDir                 = tool_presets::outputDir(preset, paths);
    const QString exe =
        firstExistingExe(w.toolDir, tool_presets::exeCandidatesFor(preset, w.ctx.gameId));
    if (exe.isEmpty()) {
        abortWizard(T(Tk::tools_failed_title).arg(label),
                    (preset.kind == tool_presets::Kind::TexGen
                         ? T(Tk::lod_pf_texgen_missing)
                         : T(Tk::lod_pf_dyndolod_missing))
                        .arg(w.toolDir));
        return false;
    }
    // The output folders were emptied and deployed away before the first tool
    // started (clearPreviousOutputs): by here there is nothing of an earlier
    // generation left to clear, and TexGen's fresh output must not be touched.
    Run run;
    run.preset    = &preset;
    run.label     = label;
    run.exePath   = exe;
    run.args      = tool_presets::arguments(preset, w.ctx.gameId, paths);
    run.outputDir = outputDir;
    run.logPath   = tool_presets::logPath(preset, paths, w.ctx.gameId);
    // Object LOD textures a mod ships are in Data/ whatever the wizard does;
    // both tools ask about them, so the window says what to answer. labelsFor
    // replaces the generic header outright, so it is composed again here.
    if (!w.modTexturesNote.isEmpty())
        run.header = T(Tk::tools_dialog_header).arg(label) + QStringLiteral("\n\n") +
                     w.modTexturesNote;
    const tool_runner::Result r = runTool(w.ctx, run);

    using V = tool_presets::Verdict;
    V v     = r.judgement.verdict;
    if (v == V::Cancelled) {
        m_shell.showStatus(T(Tk::lod_tool_cancelled).arg(label), 8000);
        finishWizard(false);
        return false;
    }
    if (v == V::Uncertain)
        v = m_askUncertain(label) == YesNo::Yes ? V::Success : V::Failed;
    if (v != V::Success) {
        QString body =
            T(Tk::tools_failed_body)
                .arg(r.judgement.reason, r.judgement.evidence.join(QLatin1Char('\n')));
        // The one message the wizard has already done everything about: what
        // is left in the game folder belongs to the list, so the answer in the
        // tool is Ignore, not Exit.
        for (const QString &line : r.judgement.evidence)
            if (line.contains(QStringLiteral("installed in game folder"),
                              Qt::CaseInsensitive)) {
                body += QStringLiteral("\n\n") + T(Tk::lod_tool_old_output_hint);
                break;
            }
        // Where the words came from, when they did not come from the log the
        // tool writes on a clean exit.
        if (r.fromDebugLog) body += QStringLiteral("\n\n") + T(Tk::lod_tool_debug_log);
        // Nothing in the log means the reason is in what the prefix printed,
        // which otherwise only exists in the terminal the organizer was
        // started from. The last lines are where the failure is.
        if (r.logText.isEmpty() && !r.process.stdoutText.isEmpty()) {
            QStringList lines = r.process.stdoutText.split(QLatin1Char('\n'));
            while (!lines.isEmpty() && lines.constLast().trimmed().isEmpty())
                lines.removeLast();
            constexpr int kTail = 12;
            body += QStringLiteral("\n\n") +
                    T(Tk::lod_tool_no_log_output)
                        .arg(lines.mid(std::max(0, int(lines.size()) - kTail))
                                 .join(QLatin1Char('\n')));
        }
        abortWizard(T(Tk::tools_failed_title).arg(label), body);
        return false;
    }
    registered = registerOutput(outputDir);
    if (registered == Registered::Missing) {
        abortWizard(T(Tk::tools_failed_title).arg(label),
                    T(Tk::tools_output_missing).arg(outputDir));
        return false;
    }
    return true;
}

void LodFlow::runTexGen()
{
    const tool_presets::Preset *texgen = tool_presets::find(tool_presets::Kind::TexGen);
    if (!texgen || !m_wizard) return;
    if (!wizardStep(*texgen, QStringLiteral("TexGen"), m_wizard->texGen,
                    m_wizard->texGenOut))
        return;
    // TexGen's textures have to be in Data/ before DynDOLOD reads it.
    m_shell.reconcileLoadOrder();
    m_deploy.deployNow(/*quiet=*/true, [this](const DeployFlow::DeployReport &r) {
        afterTexGenDeployed(r.summary, r.ok);
    });
}

void LodFlow::afterTexGenDeployed(const QString &summary, bool ok)
{
    if (!m_wizard) return;
    if (!ok) {
        abortWizard(T(Tk::lod_wizard_title), T(Tk::lod_deploy_failed).arg(summary));
        return;
    }
    // Tree billboards are what DynDOLOD reads from here; a TexGen configured
    // without them is a choice, so their absence is a note, not a stop.
    if (!caseless::exists(m_wizard->ctx.dataDir,
                          QStringLiteral("textures/terrain/lodgen")))
        m_wizard->notes << T(Tk::lod_texgen_not_deployed);
    runDynDOLOD();
}

void LodFlow::runDynDOLOD()
{
    const tool_presets::Preset *dyn = tool_presets::find(tool_presets::Kind::DynDOLOD);
    if (!dyn || !m_wizard) return;
    if (!wizardStep(*dyn, QStringLiteral("DynDOLOD"), m_wizard->dyndolod,
                    m_wizard->dyndolodOut))
        return;
    m_shell.reconcileLoadOrder();
    m_deploy.deployNow(/*quiet=*/true, [this](const DeployFlow::DeployReport &r) {
        afterDynDOLODDeployed(r.summary, r.ok);
    });
}

void LodFlow::afterDynDOLODDeployed(const QString &summary, bool ok)
{
    if (!m_wizard) return;
    if (!ok) {
        abortWizard(T(Tk::lod_wizard_title), T(Tk::lod_deploy_failed).arg(summary));
        return;
    }
    m_wizard->deploySummary = summary;
    // The generation put three plugins at the end of the load order; LOOT's
    // masterlist knows where they belong, and sorting is the last thing
    // between a finished run and a list that can be played. It has to happen
    // BEFORE the fingerprint is written, or the record would describe an
    // order that no longer exists and the LODs would read as stale the
    // moment they were made.
    m_shell.sortLoadOrderWithLoot();
    m_shell.showStatus(T(Tk::lod_sorting), 8000);
    // And the sorted order has to reach the game, which is this deploy.
    m_deploy.deployNow(/*quiet=*/true, [this](const DeployFlow::DeployReport &r) {
        if (!m_wizard) return;
        if (!r.ok) {
            abortWizard(T(Tk::lod_wizard_title), T(Tk::lod_deploy_failed).arg(r.summary));
            return;
        }
        m_wizard->deploySummary = r.summary;
        finishWizard(true);
    });
}

void LodFlow::finishWizard(bool ok)
{
    if (!m_wizard) return;
    std::unique_ptr<Wizard> w = std::move(m_wizard);
    if (ok) {
        const auto rowLine = [](Registered reg, const QString &folder) {
            const QString name = QFileInfo(folder).fileName();
            return reg == Registered::Added ? T(Tk::lod_report_row_added).arg(name)
                                            : T(Tk::lod_report_row_reused).arg(name);
        };
        QStringList lines;
        lines << rowLine(w->texGen, w->texGenOut) << rowLine(w->dyndolod, w->dyndolodOut)
              << QString();
        // Which of DynDOLOD's plugins the game will load, as Plugins.txt says.
        QStringList       active, missing;
        const QStringList have =
            save_check::activePlugins(Settings::pluginsTxtPath(w->ctx.gameId));
        for (const QString &p :
             {QStringLiteral("DynDOLOD.esm"), QStringLiteral("DynDOLOD.esp"),
              QStringLiteral("Occlusion.esp")}) {
            bool found = false;
            for (const QString &h : have)
                if (h.compare(p, Qt::CaseInsensitive) == 0) {
                    found = true;
                    break;
                }
            (found ? active : missing) << p;
        }
        if (!active.isEmpty())
            lines << T(Tk::lod_report_plugins_active)
                         .arg(active.join(QStringLiteral(", ")));
        if (!missing.isEmpty()) {
            // Occlusion.esp is an option; the two DynDOLOD plugins are not.
            const QString line =
                T(Tk::lod_report_plugins_missing).arg(missing.join(QStringLiteral(", ")));
            if (missing == QStringList{QStringLiteral("Occlusion.esp")})
                lines << line;
            else
                w->notes << line;
        }
        if (!w->deploySummary.isEmpty()) lines << QString() << w->deploySummary;
        // The health check, run here rather than left for the user to go and
        // find: a generation is exactly when a list is about to be played,
        // and the four things the doctor looks at are four ways of wasting a
        // mod. Headlines only - the full report is a menu entry away.
        const modlist_doctor::Findings doc = m_deploy.doctorFindings();
        lines << QString();
        if (doc.empty()) {
            lines << T(Tk::lod_report_doctor_clean);
        } else {
            lines << T(Tk::lod_report_doctor).arg(doc.items.size());
            constexpr int kShow = 6;
            for (const modlist_doctor::Finding &f : doc.items.mid(0, kShow))
                lines << QStringLiteral("  • ") + launch_warnings::doctorRow(f);
            if (doc.items.size() > kShow)
                lines << T(Tk::lod_report_doctor_more).arg(doc.items.size() - kShow);
        }
        if (!w->notes.isEmpty()) lines << QString() << w->notes;
        lines << QString()
              << T(Tk::lod_report_summary_path)
                     .arg(QDir::toNativeSeparators(w->toolDir +
                                                   QStringLiteral("/Summary")))
              << T(Tk::lod_report_next);
        m_shell.reportResult(T(Tk::lod_report_title), lines.join(QLatin1Char('\n')),
                             !w->notes.isEmpty());
        // What the LODs were made from, so the button can tell when the list
        // has moved on - and, since it is a list and not a digest, tell a
        // change that matters from one that cannot. The output rows are
        // already registered and are left out.
        writeSmall(lodStatePath(m_shell.modlistPath()), lodSnapshot().serialize());
    }
    qCInfo(logging::lcTools) << "lod: wizard" << (ok ? "finished" : "stopped");
    emit wizardFinished(ok);
    refreshLodState();
}

void LodFlow::abortWizard(const QString &title, const QString &body)
{
    QString full = body;
    // Whatever stopped the run, the user has to know the game folder is
    // without the LODs it had: they were taken out for this run.
    if (m_wizard && m_wizard->clearedOutputs)
        full += QStringLiteral("\n\n") + T(Tk::lod_abort_no_lods);
    m_shell.reportResult(title, full, /*warning=*/true);
    finishWizard(false);
}

// -- Tools > Clean the game's masters with xEdit QuickAutoClean ----------------

QString LodFlow::ensureXEdit(const Context &ctx)
{
    const tool_presets::Preset *qac =
        tool_presets::find(tool_presets::Kind::XEditQuickAutoClean);
    if (!qac) return {};
    const auto hasExe = [&](const QString &dir) {
        return !dir.isEmpty() &&
               !firstExistingExe(dir, tool_presets::exeCandidatesFor(*qac, ctx.gameId))
                    .isEmpty();
    };
    QString dir = Settings::toolDir(ctx.gameId, QStringLiteral("xedit"));
    if (hasExe(dir)) return dir;
    // Looked for before anyone is asked: the prefix's registry names the xEdit
    // that last ran there, else a folder with its log. A loose find only
    // starts the picker.
    QString start = dir;
    if (dir.isEmpty()) {
        const tool_locate::Candidate found =
            m_locate(locateRequest(ctx, QStringLiteral("xedit")));
        logFound(QStringLiteral("xedit"), found);
        if (found.firm() && hasExe(found.dir)) {
            Settings::setToolDir(ctx.gameId, QStringLiteral("xedit"), found.dir);
            m_shell.showStatus(
                T(Tk::lod_qac_xedit_found)
                    .arg(found.dir,
                         locatedEvidence(found, tool_presets::gameTag(ctx.gameId))),
                8000);
            return found.dir;
        }
        start = found.dir;
    }
    switch (m_askXEditSource()) {
    case XEditSource::Cancel:
        return {};
    case XEditSource::Pick:
        dir = m_pickXEditFolder(start);
        break;
    case XEditSource::Download: {
        QString error;
        dir = m_download(tool_fetch::defaultToolsRoot(), &error);
        if (dir.isEmpty()) {
            m_shell.reportResult(T(Tk::lod_qac_title), error, /*warning=*/true);
            return {};
        }
        break;
    }
    }
    if (!hasExe(dir)) {
        if (!dir.isEmpty())
            m_shell.reportResult(T(Tk::lod_qac_title), T(Tk::lod_qac_no_exe).arg(dir),
                                 /*warning=*/true);
        return {};
    }
    Settings::setToolDir(ctx.gameId, QStringLiteral("xedit"), dir);
    return dir;
}

QString LodFlow::backupMasters(const Context &ctx, const QStringList &plugins)
{
    const QString dir = ctx.modsDir + QStringLiteral("/_Original_Master_Backups");
    QDir().mkpath(dir);
    for (const QString &plugin : plugins) {
        const QString src = caseless::resolve(ctx.dataDir, plugin);
        if (src.isEmpty()) continue;
        const QString dst = dir + QLatin1Char('/') + QFileInfo(src).fileName();
        // Never over an existing copy: that one IS the original.
        if (QFileInfo::exists(dst)) continue;
        if (!QFile::copy(src, dst) || QFileInfo(dst).size() != QFileInfo(src).size()) {
            QFile::remove(dst);
            qCWarning(logging::lcTools) << "qac: could not copy" << src << "to" << dst;
            return {};
        }
        qCInfo(logging::lcTools) << "qac: kept the original" << src << "as" << dst;
    }
    // A row, so the originals travel with the library and can be deployed
    // back; disabled, so they never are by accident.
    if (registerOutput(dir) == Registered::Missing) return {};
    m_shell.setRowChecked(rowIdFor(dir), false);
    return dir;
}

bool LodFlow::cleanMasters(const Context &ctx, const QStringList &plugins)
{
    const tool_presets::Preset *qac =
        tool_presets::find(tool_presets::Kind::XEditQuickAutoClean);
    if (!qac || plugins.isEmpty()) return false;
    const QString xeditDir = ensureXEdit(ctx);
    if (xeditDir.isEmpty()) return false;
    const QString backupDir = backupMasters(ctx, plugins);
    if (backupDir.isEmpty()) {
        m_shell.reportResult(T(Tk::lod_qac_title), T(Tk::lod_qac_backup_failed),
                             /*warning=*/true);
        return false;
    }
    const QString exe =
        firstExistingExe(xeditDir, tool_presets::exeCandidatesFor(*qac, ctx.gameId));
    tool_presets::Paths paths = ctx.paths;
    paths.toolDir             = xeditDir;
    const QString baseMaster  = tool_presets::baseMaster(ctx.gameId);

    QStringList cleaned;
    for (const QString &plugin : plugins) {
        Run run;
        run.preset         = qac;
        run.label          = QStringLiteral("xEdit QuickAutoClean: ") + plugin;
        run.header         = T(Tk::lod_qac_header).arg(plugin);
        run.exePath        = exe;
        run.args           = tool_presets::arguments(*qac, ctx.gameId, paths, plugin);
        run.registerOutput = false;
        run.logPath        = tool_presets::logPath(*qac, paths, ctx.gameId);
        const tool_runner::Result r = runTool(ctx, run);
        if (r.judgement.verdict == tool_presets::Verdict::Cancelled) {
            m_shell.showStatus(T(Tk::lod_tool_cancelled).arg(run.label), 8000);
            return false;
        }
        if (r.judgement.verdict == tool_presets::Verdict::Failed) {
            m_shell.reportResult(T(Tk::tools_failed_title).arg(run.label),
                                 T(Tk::tools_failed_body)
                                     .arg(r.judgement.reason,
                                          r.judgement.evidence.join(QLatin1Char('\n'))),
                                 /*warning=*/true);
            return false;
        }
        // Success or Uncertain alike: the plugin itself is the verdict.
        const plugin_deleted::Report after =
            plugin_deleted::scan(caseless::resolve(ctx.dataDir, plugin), baseMaster);
        if (!after.valid || after.dirty()) {
            m_shell.reportResult(T(Tk::lod_qac_title),
                                 T(Tk::lod_qac_still_dirty).arg(plugin, backupDir),
                                 /*warning=*/true);
            return false;
        }
        cleaned << plugin;
        qCInfo(logging::lcTools) << "qac: cleaned" << plugin;
    }
    m_shell.reportResult(T(Tk::lod_qac_title),
                         T(Tk::lod_qac_done).arg(cleaned.join(QStringLiteral(", "))) +
                             QStringLiteral("\n\n") +
                             T(Tk::lod_qac_backup_done).arg(backupDir),
                         /*warning=*/false);
    return true;
}

void LodFlow::onRunQuickAutoClean()
{
    const std::optional<Context> ctx = context(/*tell=*/true);
    if (!ctx) return;
    const QStringList names =
        tool_presets::officialMastersToScan(ctx->gameId) +
        lod_preflight::creationClubMasters(m_deploy.gameRoot(), ctx->dataDir);
    const lod_preflight::Scan scan = lod_preflight::scanMasters(
        ctx->dataDir, names, tool_presets::baseMaster(ctx->gameId));
    if (scan.dirty.isEmpty()) {
        m_shell.reportResult(T(Tk::lod_qac_title), T(Tk::lod_qac_nothing),
                             /*warning=*/false);
        return;
    }
    QStringList plugins;
    for (const lod_preflight::DeletedRefs &d : scan.dirty) plugins << d.plugin;
    cleanMasters(*ctx, plugins);
}

// -- The PG Patcher button ------------------------------------------------------

void LodFlow::onRunPGPatcher()
{
    const tool_presets::Preset *pg = tool_presets::find(tool_presets::Kind::PGPatcher);
    if (!pg) return;
    const std::optional<Context> ctx = context(/*tell=*/true);
    if (!ctx) return;
    if (!tool_presets::supports(*pg, ctx->gameId)) {
        m_shell.reportResult(T(Tk::pg_title), T(Tk::tools_unsupported_game),
                             /*warning=*/true);
        return;
    }

    // The order the tool insists on, checked before an hour is spent finding
    // out: with a LOD output enabled it patches meshes that were themselves
    // generated from unpatched ones, and the generation has to be redone.
    QStringList lodRows;
    for (const ModEntry &e : m_shell.model().all()) {
        if (!e.isMod() || !e.checked || e.installStatus != 1) continue;
        const QString name = QFileInfo(QDir::cleanPath(e.modPath)).fileName();
        if (name.contains(QStringLiteral("DynDOLOD_Output"), Qt::CaseInsensitive) ||
            name.contains(QStringLiteral("TexGen_Output"), Qt::CaseInsensitive))
            lodRows << e.effectiveName();
    }
    if (!lodRows.isEmpty()) {
        m_shell.reportResult(T(Tk::pg_title),
                             T(Tk::pg_lod_outputs_enabled)
                                 .arg(lodRows.join(QStringLiteral(", "))),
                             /*warning=*/true);
        return;
    }

    // The folder, as everywhere else: what is set, else what the look-up
    // finds firmly, else the picker. PG Patcher installs as a mod folder, so
    // the look-up usually has it.
    const QString          key = toolDirKey(*pg);
    const QStringList      exes = tool_presets::exeCandidatesFor(*pg, ctx->gameId);
    QString                dir  = Settings::toolDir(ctx->gameId, key);
    QString                start = dir;
    if (firstExistingExe(dir, exes).isEmpty()) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        const tool_locate::Candidate found = m_locate(locateRequest(*ctx, key));
        QGuiApplication::restoreOverrideCursor();
        logFound(key, found);
        if (found.firm() && !firstExistingExe(found.dir, exes).isEmpty()) {
            dir = found.dir;
            Settings::setToolDir(ctx->gameId, key, dir);
            m_shell.showStatus(
                T(Tk::pg_found).arg(dir, locatedEvidence(found, tool_presets::gameTag(ctx->gameId))),
                8000);
        } else {
            start = found.dir.isEmpty() ? ctx->modsDir : found.dir;
            dir   = m_pickToolFolder(start, T(Tk::lod_pick_pgpatcher_folder_title));
            if (dir.isEmpty()) return;
            if (firstExistingExe(dir, exes).isEmpty()) {
                m_shell.reportResult(T(Tk::pg_title),
                                     T(Tk::pg_no_exe).arg(dir, exes.join(QStringLiteral(", "))),
                                     /*warning=*/true);
                return;
            }
            Settings::setToolDir(ctx->gameId, key, dir);
        }
    }

    Context runCtx     = *ctx;
    runCtx.paths.toolDir = dir;

    Run run;
    run.preset    = pg;
    run.label     = QStringLiteral("PG Patcher");
    run.exePath   = firstExistingExe(dir, exes);
    run.args      = tool_presets::arguments(*pg, runCtx.gameId, runCtx.paths);
    // Where the output is expected. PG Patcher writes where its own launcher
    // says, which this cannot set, so the folder is only registered when the
    // user pointed it at the one the preset names - and the report says so
    // when it is not there.
    run.outputDir = tool_presets::outputDir(*pg, runCtx.paths);
    run.logPath   = tool_presets::logPath(*pg, runCtx.paths, runCtx.gameId);
    run.header    = T(Tk::pg_header).arg(QDir::toNativeSeparators(run.outputDir));
    runAndFollowUp(runCtx, run);
}

// -- The LODs button: are the LODs the list's? -----------------------------------

lod_relevance::Snapshot LodFlow::lodSnapshot() const
{
    // The same rows the fingerprint hashes, kept as a list instead: what
    // changed since the generation is a question a digest cannot answer, and
    // the answer is what keeps the button from asking for an hour of DynDOLOD
    // over an SKSE DLL (lod_relevance.h).
    tool_presets::Paths paths;
    paths.modsDir = m_shell.modsDir();
    QSet<QString> own;
    for (tool_presets::Kind kind :
         {tool_presets::Kind::TexGen, tool_presets::Kind::DynDOLOD})
        if (const tool_presets::Preset *p = tool_presets::find(kind))
            own.insert(QDir::cleanPath(tool_presets::outputDir(*p, paths)));
    own.insert(
        QDir::cleanPath(paths.modsDir + QStringLiteral("/_Original_Master_Backups")));

    lod_relevance::Snapshot s;
    const ModlistModel     &model = const_cast<WindowShell &>(m_shell).model();
    for (int i : m_shell.rowOrderForPersist()) {
        const ModEntry &it = model.at(i);
        if (!it.isMod() || !it.checked || !it.isInstalled() || it.modPath.isEmpty())
            continue;
        if (own.contains(QDir::cleanPath(it.modPath))) continue;
        s.mods.append({it.modPath, it.dateAdded.toString(Qt::ISODate)});
    }
    s.order = m_shell.loadOrder();
    return s;
}

QString LodFlow::lodFingerprint() const
{
    // The deploy's digest (DeployFlow::deployFingerprint) over the same rows,
    // minus the wizard's own: TexGen_Output, DynDOLOD_Output and the masters'
    // backup folder, which the wizard itself adds, re-dates and moves.
    tool_presets::Paths paths;
    paths.modsDir = m_shell.modsDir();
    QSet<QString> own;
    for (tool_presets::Kind kind :
         {tool_presets::Kind::TexGen, tool_presets::Kind::DynDOLOD})
        if (const tool_presets::Preset *p = tool_presets::find(kind))
            own.insert(QDir::cleanPath(tool_presets::outputDir(*p, paths)));
    own.insert(
        QDir::cleanPath(paths.modsDir + QStringLiteral("/_Original_Master_Backups")));

    QStringList         mods;
    const ModlistModel &model = const_cast<WindowShell &>(m_shell).model();
    for (int i : m_shell.rowOrderForPersist()) {
        const ModEntry &it = model.at(i);
        if (!it.isMod() || !it.checked || !it.isInstalled() || it.modPath.isEmpty())
            continue;
        if (own.contains(QDir::cleanPath(it.modPath))) continue;
        mods << it.modPath + QLatin1Char('\t') + it.dateAdded.toString(Qt::ISODate);
    }
    return bethesda_deploy::sourceFingerprint(mods, m_shell.loadOrder());
}

LodFlow::LodState LodFlow::lodState() const
{
    if (!m_shell.hasProfile()) return LodState::Unsupported;
    const QString               id      = m_shell.currentGameId();
    const GameAdapter          *adapter = GameAdapterRegistry::find(id);
    const tool_presets::Preset *dyn = tool_presets::find(tool_presets::Kind::DynDOLOD);
    if (!adapter || adapter->dataSubdir().isEmpty() || !dyn ||
        !tool_presets::supports(*dyn, id))
        return LodState::Unsupported;

    // The DynDOLOD output has to be a ticked, installed row, or the LODs are
    // not in the game whatever was generated.
    tool_presets::Paths paths;
    paths.modsDir              = m_shell.modsDir();
    const QString       dynOut = QDir::cleanPath(tool_presets::outputDir(*dyn, paths));
    bool                outputPresent = false;
    const ModlistModel &model         = const_cast<WindowShell &>(m_shell).model();
    for (const ModEntry &e : model.all())
        if (e.isMod() && e.checked && e.isInstalled() &&
            QDir::cleanPath(e.modPath) == dynOut) {
            outputPresent = true;
            break;
        }
    const QString recorded = readWhole(lodStatePath(m_shell.modlistPath()));
    if (recorded.trimmed().isEmpty() || !outputPresent) return LodState::Never;
    // A record from before this format is a bare digest: all it can answer is
    // "the same or not", which is what it always answered.
    const std::optional<lod_relevance::Snapshot> was =
        lod_relevance::Snapshot::parse(recorded);
    if (!was)
        return recorded.trimmed() == lodFingerprint() ? LodState::Current
                                                      : LodState::Stale;
    return lod_relevance::lodChanged(*was, lodSnapshot(), m_shell.modsDir())
               ? LodState::Stale
               : LodState::Current;
}

void LodFlow::refreshLodState()
{
    if (!m_shell.installStatusSettled()) return;
    const LodState state = lodState();
    QString        tip;
    switch (state) {
    case LodState::Unsupported:
        break;
    case LodState::Never:
        tip = T(Tk::toolbar_generate_lods_tip_never);
        break;
    case LodState::Stale:
        tip = T(Tk::toolbar_generate_lods_tip_stale);
        break;
    case LodState::Current:
        tip = T(Tk::toolbar_generate_lods_tip_current);
        break;
    }
    if (!m_lodStateKnown || state != m_lastLodState)
        qCInfo(logging::lcTools).nospace() << "lod: state=" << lodStateName(state);
    m_lastLodState  = state;
    m_lodStateKnown = true;
    emit lodStateChanged(state, tip);

    const bool pg = pgPatcherPresent();
    if (!m_pgStateKnown || pg != m_lastPgPresent)
        qCInfo(logging::lcTools) << "pgpatcher:" << (pg ? "in the list" : "not installed");
    m_lastPgPresent = pg;
    m_pgStateKnown  = true;
    emit pgPatcherStateChanged(pg);
}

bool LodFlow::pgPatcherPresent() const
{
    const tool_presets::Preset *pg = tool_presets::find(tool_presets::Kind::PGPatcher);
    if (!pg) return false;
    const QString gameId = m_shell.currentGameId();
    if (!tool_presets::supports(*pg, gameId)) return false;
    const QStringList exes = tool_presets::exeCandidatesFor(*pg, gameId);

    // Already pointed at it: free, and the user's answer outranks a search.
    const QString set = Settings::toolDir(gameId, toolDirKey(*pg));
    if (!set.isEmpty() && !firstExistingExe(set, exes).isEmpty()) return true;

    // Otherwise the list. Name first, disk second.
    static const QStringList hints{QStringLiteral("*pgpatcher*"),
                                   QStringLiteral("*parallaxgen*")};
    const ModlistModel &model = m_shell.model();
    for (int i : m_shell.rowOrderForPersist()) {
        const ModEntry &e = model.at(i);
        if (!e.isMod() || e.modPath.isEmpty()) continue;
        const QString dir = QDir::cleanPath(e.modPath);
        if (!QDir::match(hints, QFileInfo(dir).fileName())) continue;
        if (!firstExistingExe(dir, exes).isEmpty()) return true;
        // And the subfolder the archive carries of its own
        // ("PGPatcher_2/PGPatcher/PGPatcher.exe").
        const QStringList subs = QDir(dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &sub : subs)
            if (!firstExistingExe(dir + QLatin1Char('/') + sub, exes).isEmpty())
                return true;
    }
    return false;
}

// -- Tools > Run a tool in the game's Proton prefix ---------------------------

void LodFlow::onRunToolInProton()
{
    const std::optional<Context> ctx = context(/*tell=*/true);
    if (!ctx) return;
    QWidget *parent = m_shell.dialogParent();
    if (!parent) return;

    // One entry per preset the game supports, then the user's own tools,
    // then "Custom executable...".
    struct Choice {
        const tool_presets::Preset *preset = nullptr;
        QString                     label, exe, args;
    };
    QList<Choice> choices;
    // A preset whose folder is not set is looked for (tool_locate.h), once
    // per folder key, under a wait cursor; found, not stored - the run stores
    // the exe it ends up using.
    QHash<QString, QString> foundDirs;
    const auto              dirFor = [&](const tool_presets::Preset &p) {
        const QString key = toolDirKey(p);
        QString       dir = Settings::toolDir(ctx->gameId, key);
        if (!dir.isEmpty() || key.isEmpty()) return dir;
        if (!foundDirs.contains(key)) {
            const tool_locate::Candidate found = m_locate(locateRequest(*ctx, key));
            logFound(key, found);
            foundDirs.insert(key, found.firm() ? found.dir : QString());
        }
        return foundDirs.value(key);
    };
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    for (const tool_presets::Preset &p : tool_presets::all()) {
        if (!tool_presets::supports(p, ctx->gameId)) continue;
        Choice c;
        c.preset = &p;
        c.label  = p.kind == tool_presets::Kind::XEditQuickAutoClean
                       ? QStringLiteral("xEdit QuickAutoClean")
                   : p.kind == tool_presets::Kind::XLodGen   ? QStringLiteral("xLODGen")
                   : p.kind == tool_presets::Kind::TexGen    ? QStringLiteral("TexGen")
                   : p.kind == tool_presets::Kind::PGPatcher ? QStringLiteral("PG Patcher")
                                                             : QStringLiteral("DynDOLOD");
        c.exe =
            firstExistingExe(dirFor(p), tool_presets::exeCandidatesFor(p, ctx->gameId));
        choices << c;
    }
    QGuiApplication::restoreOverrideCursor();
    for (const QString &line : Settings::customTools(ctx->gameId)) {
        const QStringList parts = line.split(QLatin1Char('\t'));
        if (parts.size() < 2) continue;
        Choice c;
        c.label = parts.at(0);
        c.exe   = parts.at(1);
        c.args  = parts.value(2);
        choices << c;
    }
    Choice custom;
    custom.label = T(Tk::tools_run_custom);
    choices << custom;

    QDialog dlg(parent);
    dlg.setWindowTitle(T(Tk::tools_run_title));
    dlg.setMinimumWidth(640);
    auto *v     = new QVBoxLayout(&dlg);
    auto *intro = new QLabel(T(Tk::tools_run_intro), &dlg);
    intro->setWordWrap(true);
    v->addWidget(intro);

    auto *form  = new QFormLayout;
    auto *combo = new QComboBox(&dlg);
    for (const Choice &c : choices) combo->addItem(c.label);
    form->addRow(T(Tk::tools_run_preset_label), combo);

    auto *exeRow  = new QHBoxLayout;
    auto *exeEdit = new QLineEdit(&dlg);
    auto *browse  = new QPushButton(T(Tk::tools_run_browse), &dlg);
    exeRow->addWidget(exeEdit, 1);
    exeRow->addWidget(browse);
    form->addRow(T(Tk::tools_run_exe_label), exeRow);

    auto *argsEdit = new QLineEdit(&dlg);
    form->addRow(T(Tk::tools_run_args_label), argsEdit);
    v->addLayout(form);

    auto *registerBox = new QCheckBox(T(Tk::tools_run_register), &dlg);
    v->addWidget(registerBox);

    auto *btns   = new QDialogButtonBox(QDialogButtonBox::Cancel, &dlg);
    auto *runBtn = btns->addButton(T(Tk::tools_run_button), QDialogButtonBox::AcceptRole);
    runBtn->setDefault(true);
    v->addWidget(btns);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    // The arguments for a preset, for the current exe; a custom entry keeps
    // whatever it had.
    const auto refill = [&](int idx) {
        const Choice &c = choices.at(idx);
        exeEdit->setText(c.exe);
        if (c.preset) {
            argsEdit->setText(tool_presets::arguments(*c.preset, ctx->gameId, ctx->paths)
                                  .join(QLatin1Char(' ')));
            registerBox->setEnabled(!c.preset->outputFolder.isEmpty());
            registerBox->setChecked(!c.preset->outputFolder.isEmpty());
        } else {
            argsEdit->setText(c.args);
            registerBox->setEnabled(false);
            registerBox->setChecked(false);
        }
    };
    refill(0);
    connect(combo, &QComboBox::currentIndexChanged, &dlg, refill);

    connect(browse, &QPushButton::clicked, &dlg, [&] {
        const QString start  = exeEdit->text().isEmpty()
                                   ? QDir::homePath()
                                   : QFileInfo(exeEdit->text()).path();
        const QString picked = QFileDialog::getOpenFileName(
            &dlg, T(Tk::tools_pick_exe_title), start, QStringLiteral("*.exe *.EXE"));
        if (!picked.isEmpty()) exeEdit->setText(picked);
    });

    connect(runBtn, &QPushButton::clicked, &dlg, [&] {
        const QString exe = exeEdit->text().trimmed();
        if (exe.isEmpty()) {
            ui::warn(&dlg, T(Tk::tools_run_title), T(Tk::tools_run_no_exe));
            return;
        }
        if (!QFileInfo::exists(exe)) {
            ui::warn(&dlg, T(Tk::tools_run_title), T(Tk::tools_run_exe_missing).arg(exe));
            return;
        }
        dlg.accept();
    });

    if (dlg.exec() != QDialog::Accepted) return;

    const Choice &c   = choices.at(combo->currentIndex());
    const QString exe = exeEdit->text().trimmed();
    Run           run;
    run.preset  = c.preset;
    run.label   = c.preset ? c.label : QFileInfo(exe).completeBaseName();
    run.exePath = exe;
    run.args    = QProcess::splitCommand(argsEdit->text());
    if (c.preset) {
        // Remembered, so the next run and the LOD wizard find it.
        Settings::setToolDir(ctx->gameId, toolDirKey(*c.preset), QFileInfo(exe).path());
        tool_presets::Paths paths = ctx->paths;
        paths.toolDir             = QFileInfo(exe).path();
        run.logPath               = tool_presets::logPath(*c.preset, paths, ctx->gameId);
        run.outputDir             = tool_presets::outputDir(*c.preset, paths);
        run.registerOutput        = registerBox->isChecked();
    } else {
        // The user's own tool, kept for next time under its exe's name.
        const QString entry =
            run.label + QLatin1Char('\t') + exe + QLatin1Char('\t') + argsEdit->text();
        QStringList tools = Settings::customTools(ctx->gameId);
        bool        known = false;
        for (const QString &t : tools)
            if (t.section(QLatin1Char('\t'), 1, 1) == exe) known = true;
        if (!known) {
            tools << entry;
            Settings::setCustomTools(ctx->gameId, tools);
        }
    }
    runAndFollowUp(*ctx, run);
}

// -- Tools > Check modlist health -----------------------------------------------

void LodFlow::onCheckModlistHealth()
{
    if (!m_shell.hasProfile()) return;
    const modlist_doctor::Findings f    = m_deploy.doctorFindings();
    const QString                  text = launch_warnings::doctorReport(f);
    if (QWidget *w = m_shell.dialogParent())
        ui::showMonospaceReport(
            w, T(Tk::doctor_report_title), text, 760, 480,
            f.empty() ? QString() : T(Tk::doctor_report_summary).arg(f.items.size()));
    else
        m_shell.reportResult(T(Tk::doctor_report_title), text, !f.empty());
}

// -- Tools > Tool folders -------------------------------------------------------

void LodFlow::onToolLocations()
{
    QWidget *parent = m_shell.dialogParent();
    if (!parent || !m_shell.hasProfile()) return;
    const QString gameId = m_shell.currentGameId();

    // Blank folders are looked for first (tool_locate.h; bounded, so under a
    // wait cursor rather than a worker): a firm find is filled in and kept
    // with OK, a loose one shown greyed as the placeholder and stored only if
    // the user takes it through Browse.
    QHash<QString, tool_locate::Candidate> located;
    if (const std::optional<Context> ctx = context(/*tell=*/false)) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        for (const char *key : {"dyndolod", "xedit", "xlodgen", "pgpatcher"}) {
            const QString k = QLatin1String(key);
            if (!Settings::toolDir(gameId, k).isEmpty()) continue;
            const tool_locate::Candidate c = m_locate(locateRequest(*ctx, k));
            logFound(k, c);
            if (!c.dir.isEmpty()) located.insert(k, c);
        }
        QGuiApplication::restoreOverrideCursor();
    }

    QDialog dlg(parent);
    dlg.setWindowTitle(T(Tk::tools_locations_title));
    dlg.setMinimumWidth(640);
    auto *v = new QVBoxLayout(&dlg);
    auto *intro =
        new QLabel(T(Tk::tools_locations_intro).arg(m_shell.currentGameName()), &dlg);
    intro->setWordWrap(true);
    v->addWidget(intro);

    struct Row {
        QString    key;
        Tk         label;
        QLineEdit *edit = nullptr;
    };
    QList<Row> rows = {{QStringLiteral("dyndolod"), Tk::tools_locations_dyndolod},
                       {QStringLiteral("xedit"), Tk::tools_locations_xedit},
                       {QStringLiteral("xlodgen"), Tk::tools_locations_xlodgen},
                       {QStringLiteral("pgpatcher"), Tk::tools_locations_pgpatcher}};
    auto      *form = new QFormLayout;
    for (Row &r : rows) {
        auto *h = new QHBoxLayout;
        r.edit  = new QLineEdit(Settings::toolDir(gameId, r.key), &dlg);
        if (located.contains(r.key)) {
            const tool_locate::Candidate &c = located.value(r.key);
            if (c.firm())
                r.edit->setText(c.dir);
            else
                r.edit->setPlaceholderText(c.dir);
        }
        auto *b = new QPushButton(T(Tk::tools_locations_browse), &dlg);
        h->addWidget(r.edit, 1);
        h->addWidget(b);
        form->addRow(T(r.label), h);
        QLineEdit *edit = r.edit;
        connect(b, &QPushButton::clicked, &dlg, [&dlg, edit] {
            const QString start = !edit->text().isEmpty() ? edit->text()
                                  : !edit->placeholderText().isEmpty()
                                      ? edit->placeholderText()
                                      : QDir::homePath();
            const QString dir   = QFileDialog::getExistingDirectory(
                &dlg, T(Tk::tools_locations_title), start);
            if (!dir.isEmpty()) edit->setText(dir);
        });
    }
    v->addLayout(form);
    auto *btns =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    v->addWidget(btns);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    for (const Row &r : rows)
        Settings::setToolDir(gameId, r.key, r.edit->text().trimmed());
}
