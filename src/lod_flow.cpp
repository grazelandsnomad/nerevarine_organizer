#include "lod_flow.h"

#include "deploy_flow.h"
#include "game_adapter.h"
#include "logging.h"
#include "modlist_model.h"
#include "prompts.h"
#include "settings.h"
#include "translator.h"
#include "window_shell.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace {

// xEdit's -B: and -C: parent: outside Data/, and ours to make.
QString scratchDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
           QStringLiteral("/xedit");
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
    case tool_presets::Kind::Custom:
        return {};
    }
    return {};
}

QString LodFlow::firstExistingExe(const QString &dir, const QStringList &candidates)
{
    if (dir.isEmpty()) return {};
    const QStringList names = QDir(dir).entryList(QDir::Files);
    for (const QString &want : candidates)
        for (const QString &have : names)
            if (have.compare(want, Qt::CaseInsensitive) == 0)
                return QDir(dir).filePath(have);
    return {};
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

ProcessLogDialog::Labels LodFlow::labelsFor(const QString &label) const
{
    ProcessLogDialog::Labels l;
    l.title       = T(Tk::tools_dialog_title) + QStringLiteral(" - ") + label;
    l.header      = T(Tk::tools_dialog_header).arg(label);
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
        m_run(labelsFor(run.label), cmd, preset, run.logPath, run.outputDir);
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
    if (!registerOutput(run.outputDir)) {
        m_shell.reportResult(T(Tk::tools_run_title),
                             T(Tk::tools_output_missing).arg(run.outputDir),
                             /*warning=*/true);
        return;
    }
    if (m_askDeploy(QFileInfo(run.outputDir).fileName()) == YesNo::Yes)
        m_deploy.onDeployBethesda();
}

bool LodFlow::registerOutput(const QString &folder)
{
    const QString clean = QDir::cleanPath(folder);
    if (clean.isEmpty() || !QDir(clean).exists()) return false;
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

    int row = rowFor();
    if (row < 0) {
        // Appends, ticks, stamps the date, marks the deploy stale and saves.
        m_shell.installFolderAsMod(clean);
        row = rowFor();
        if (row < 0) {
            qCWarning(logging::lcTools)
                << "tools: installFolderAsMod made no row for" << clean;
            return false;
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
    return true;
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
    for (const tool_presets::Preset &p : tool_presets::all()) {
        if (!tool_presets::supports(p, ctx->gameId)) continue;
        Choice c;
        c.preset = &p;
        c.label  = p.kind == tool_presets::Kind::XEditQuickAutoClean
                       ? QStringLiteral("xEdit QuickAutoClean")
                   : p.kind == tool_presets::Kind::XLodGen ? QStringLiteral("xLODGen")
                   : p.kind == tool_presets::Kind::TexGen  ? QStringLiteral("TexGen")
                                                           : QStringLiteral("DynDOLOD");
        c.exe    = firstExistingExe(Settings::toolDir(ctx->gameId, toolDirKey(p)),
                                    tool_presets::exeCandidatesFor(p, ctx->gameId));
        choices << c;
    }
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

// -- Tools > Tool folders -------------------------------------------------------

void LodFlow::onToolLocations()
{
    QWidget *parent = m_shell.dialogParent();
    if (!parent || !m_shell.hasProfile()) return;
    const QString gameId = m_shell.currentGameId();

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
                       {QStringLiteral("xlodgen"), Tk::tools_locations_xlodgen}};
    auto      *form = new QFormLayout;
    for (Row &r : rows) {
        auto *h = new QHBoxLayout;
        r.edit  = new QLineEdit(Settings::toolDir(gameId, r.key), &dlg);
        auto *b = new QPushButton(T(Tk::tools_locations_browse), &dlg);
        h->addWidget(r.edit, 1);
        h->addWidget(b);
        form->addRow(T(r.label), h);
        QLineEdit *edit = r.edit;
        connect(b, &QPushButton::clicked, &dlg, [&dlg, edit] {
            const QString start =
                edit->text().isEmpty() ? QDir::homePath() : edit->text();
            const QString dir = QFileDialog::getExistingDirectory(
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
