#include "launch_warnings.h"

#include "gtav_mods.h"

#include "kid_check.h"
#include "modentry.h"
#include "modlist_doctor.h"
#include "reshade_check.h"
#include "save_check.h"
#include "settings.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFont>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSysInfo>
#include <QUrl>
#include <QVBoxLayout>
#include <Qt>

#include <algorithm>   // std::any_of over the ack entries
#include <utility>

#include "forbidden_mods.h"
#include "game_adapter.h"
#include "mod_row.h"
#include "modroles.h"
#include "nvrs.h"
#include "pluginparser.h"
#include "reboot_check.h"
#include "skse_check.h"
#include "translator.h"
#include "vram_check.h"

namespace launch_warnings {
namespace {

bool hasShaderFile(const QString &modPath)
{
    static const QStringList shaderExts{".frag", ".vert", ".oglsl", ".glsl"};
    if (!QFileInfo(modPath).isDir()) return false;
    QDir d(modPath);
    for (const QString &f : d.entryList(QDir::Files, QDir::Name))
        for (const QString &ext : shaderExts)
            if (f.endsWith(ext, Qt::CaseInsensitive)) return true;
    for (const QString &sub : d.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        QDir subD(modPath + "/" + sub);
        for (const QString &f : subD.entryList(QDir::Files, QDir::Name))
            for (const QString &ext : shaderExts)
                if (f.endsWith(ext, Qt::CaseInsensitive)) return true;
    }
    return false;
}

bool dirContainsAnyFile(const QString &path)
{
    if (!QFileInfo(path).isDir()) return false;
    QDirIterator it(path,
        QDir::Files | QDir::NoDotAndDotDot,
        QDirIterator::Subdirectories);
    return it.hasNext();
}

} // namespace

QStringList externalInstallerPackages(const QString &modPath, const QStringList &exts)
{
    QStringList out;
    if (modPath.isEmpty() || exts.isEmpty() || !QFileInfo(modPath).isDir()) return out;
    QDirIterator it(modPath, QDir::Files | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString name = QFileInfo(it.next()).fileName();
        for (const QString &ext : exts) {
            if (name.endsWith(ext, Qt::CaseInsensitive)) {
                out << name;
                break;
            }
        }
    }
    out.sort();
    return out;
}

Result scan(const QList<ModEntry> &rows,
            const ForbiddenModsRegistry *forbidden,
            const QString &gameId,
            const QStringList &acknowledgedDlls)
{
    static const QStringList contentExts{
        ".esp", ".esm", ".omwaddon", ".omwscripts"
    };

    Result r;

    // Packages for a third-party installer: input to that tool, not game
    // files, so deploying one does nothing at all.
    const GameAdapter::ExternalInstaller installer = [&] {
        const GameAdapter *a = GameAdapterRegistry::find(gameId);
        return a ? a->externalInstaller() : GameAdapter::ExternalInstaller{};
    }();

    // Archive halves, for a game whose archives come in pairs. Each file with
    // one of the suffixes needs its sibling - same name, other suffix, same
    // folder - and the mod shipping half of one is named here rather than left
    // to a black screen at boot.
    const QStringList pairExts = [&] {
        const GameAdapter *a = GameAdapterRegistry::find(gameId);
        return a ? a->archivePairExts() : QStringList{};
    }();

    // GTA V Enhanced reads no mods of its own (gtav_mods.h): the two things a
    // mod can ship that look installed and do nothing are a loader file, which
    // is managed and version-gated outside this app, and a loose in-archive
    // asset, which belongs inside update.rpf.
    const bool gtaV = [&] {
        const GameAdapter *a = GameAdapterRegistry::find(gameId);
        return a && a->isGtaV();
    }();

    // nv-rs (nvrs.h) never loads an x86 DLL: a plugin that is not built in
    // does nothing, and the mod that shipped it is in the game minus the part
    // that needed it. Said here, before the start, rather than left to the
    // engine's log.
    const GameAdapter *adapter = GameAdapterRegistry::find(gameId);
    const bool nativeEngine = adapter && adapter->isNvRs();

    for (const ModEntry &row : rows) {
        if (!row.isMod() || !row.checked) continue;

        const QString name = row.effectiveName();

        // Missing deps: labels are already human-readable.
        if (row.hasMissingDependency) {
            for (const QString &entry : row.missingDependencies)
                r.missingDeps << QString("%1: %2").arg(name, entry);
        }

        // Empty install: marked installed but no plugins on disk. Resource-only
        // mods are fine, so only flag when there are also no data= roots and no
        // shaders. If the folder has any files at all, accept it (unknown format).
        if (row.installStatus == int(InstallStatus::Installed)) {
            const QString modPath = row.modPath;
            if (!modPath.isEmpty()
             && plugins::collectDataFolders(modPath, contentExts).isEmpty()
             && plugins::collectResourceFolders(modPath).isEmpty()
             && !hasShaderFile(modPath)
             && !dirContainsAnyFile(modPath)) {
                r.emptyInstalls
                    << QString("%1: no plugin files found on disk").arg(name);
            }
        }

        // Forbidden mods currently enabled.
        const QString url = row.nexusUrl;
        if (forbidden && !url.isEmpty() && !gameId.isEmpty()) {
            const QStringList p = QUrl(url).path().split('/', Qt::SkipEmptyParts);
            if (p.size() >= 3 && p[1] == "mods") {
                bool ok; int modId = p[2].toInt(&ok);
                if (ok) {
                    if (const ForbiddenMod *f = forbidden->find(p[0], modId)) {
                        const QString reason = f->annotation.trimmed();
                        r.forbiddenEnabled << (reason.isEmpty()
                            ? QString("%1: on the forbidden list").arg(name)
                            : QString("%1: on the forbidden list (%2)")
                                  .arg(name, reason));
                    }
                }
            }
        }

        // A package for a third-party installer, which nothing here applies.
        if (!installer.isEmpty() && row.installStatus == int(InstallStatus::Installed) &&
            !row.modPath.isEmpty()) {
            const QStringList pkgs =
                externalInstallerPackages(row.modPath, installer.exts);
            if (!pkgs.isEmpty())
                r.externalInstaller << QStringLiteral("%1: %2").arg(
                    name, pkgs.join(QStringLiteral(", ")));
        }

        // Half an archive, for a game whose archives come in pairs.
        if (pairExts.size() == 2 && row.installStatus == int(InstallStatus::Installed) &&
            !row.modPath.isEmpty()) {
            QStringList  orphans;
            QDirIterator it(row.modPath, QDir::Files | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QFileInfo fi(it.next());
                const QString   lower = fi.fileName().toLower();
                for (int half = 0; half < 2; ++half) {
                    if (!lower.endsWith(pairExts[half], Qt::CaseInsensitive)) continue;
                    const QString other = fi.absolutePath() + QLatin1Char('/') +
                                          fi.completeBaseName() + pairExts[1 - half];
                    if (!QFileInfo::exists(other))
                        orphans << QStringLiteral("%1 without %2")
                                       .arg(fi.fileName(),
                                            fi.completeBaseName() + pairExts[1 - half]);
                }
            }
            orphans.sort();
            for (const QString &o : std::as_const(orphans))
                r.unpairedArchives << QStringLiteral("%1: %2").arg(name, o);
        }

        // GTA V: a loader the mod brought, and assets that need an archive.
        if (gtaV && row.installStatus == int(InstallStatus::Installed) &&
            !row.modPath.isEmpty()) {
            const QStringList loaders = gtav::loaderPayload(row.modPath);
            if (!loaders.isEmpty())
                r.gtavLoaders << QStringLiteral("%1: %2").arg(
                    name, loaders.join(QStringLiteral(", ")));
            const QStringList assets = gtav::inArchiveAssets(row.modPath);
            if (!assets.isEmpty())
                r.gtavInArchive << QStringLiteral("%1: %2").arg(
                    name, assets.mid(0, 6).join(QStringLiteral(", ")) +
                              (assets.size() > 6 ? QStringLiteral(", …") : QString()));
        }

        // DLLs under a native engine (see nativeEngine above).
        if (nativeEngine && row.installStatus == int(InstallStatus::Installed)
            && !row.modPath.isEmpty()) {
            const QStringList dlls = nvrs::dllPayload(row.modPath);
            if (!dlls.isEmpty() && !nvrs::isAcknowledged(acknowledgedDlls, row.modPath, dlls)) {
                r.nativeRuntimeDlls
                    << QString("%1: %2").arg(name, dlls.join(QStringLiteral(", ")));
                r.nativeRuntimeDllMods.append({row.modPath, dlls});
            }
        }
    }

    return r;
}

QString skseAckEntry(const QString &mod, const QString &file,
                     const QDateTime &built)
{
    return mod + QLatin1Char('\t') + file + QLatin1Char('@')
         + built.toString(QStringLiteral("yyyy-MM-dd"));
}

void addScriptExtender(Result &into, const skse_check::Findings &f,
                       const QList<ModEntry> &rows,
                       const QStringList &acknowledged)
{
    if (f.empty()) return;

    if (f.loaderMismatch) {
        into.scriptExtenderNotes
            << T("launch_warn_skse_loader").arg(f.loaderRuntime.shortString(),
                                                f.game.shortString());
    }
    if (f.missingLoader) {
        if (!f.loaderFile.isEmpty()) {
            into.scriptExtenderNotes
                << (f.pluginCount == 1
                        ? T("launch_warn_skse_missing_loader_exe_one")
                              .arg(f.loaderFile)
                        : T("launch_warn_skse_missing_loader_exe")
                              .arg(f.loaderFile, QString::number(f.pluginCount)));
        } else {
            into.scriptExtenderNotes
                << (f.pluginCount == 1
                        ? T("launch_warn_skse_missing_loader_one")
                              .arg(f.game.shortString())
                        : T("launch_warn_skse_missing_loader")
                              .arg(QString::number(f.pluginCount),
                                   f.game.shortString()));
        }
    }
    if (f.missingDatabase) {
        into.scriptExtenderNotes
            << T("launch_warn_skse_no_db").arg(f.game.shortString());
    }
    if (f.stale.isEmpty()) return;

    // Said once, above the list. Three sentences, in the order somebody acts
    // on them, because the first version of this said the right things in the
    // wrong order and got the script extender updated instead: the extender
    // was already correct, the check had established that, and the dialog
    // never mentioned it.
    // "updated to" would be a claim about history nobody checked: all that is
    // known is the version on disk now and that these mods are behind it.
    QStringList explain;
    explain << (f.stale.size() == 1
                    ? T("launch_warn_skse_lead_one").arg(f.game.shortString())
                    : T("launch_warn_skse_lead").arg(f.game.shortString())
                                                 .arg(f.stale.size()));

    // Only with the file name behind it, and only when the check actually
    // looked: "the extender is fine" is a claim, not a reassurance.
    if (!f.loaderMismatch && !f.missingLoader && !f.loaderFile.isEmpty())
        explain << T("launch_warn_skse_not_the_extender").arg(f.loaderFile);

    // When the game kept a format an earlier version introduced, "rebuilt for
    // your game version" is the wrong ask - a build for that earlier version
    // is enough, and another game or extender update changes nothing.
    const bool inherited = f.formatSince.valid && !f.formatSince.sameRuntime(f.game);
    explain << (inherited
                    ? T("launch_warn_skse_each_is_a_mod_since")
                          .arg(f.formatSince.shortString(),
                               QString::number(f.databaseFormat),
                               f.game.shortString())
                    : T("launch_warn_skse_each_is_a_mod").arg(f.game.shortString()));

    // Where the fix actually is. The button below asks each mod's OWN page,
    // which is the one place an abandoned mod will never answer - and three
    // of these in a row on one profile needed somebody else's rebuild,
    // published as a separate mod, or had none at all. Said here rather than
    // left for the button to imply.
    explain << T("launch_warn_skse_rebuilds_are_separate_mods");

    // Two different things happen to the rows below, and one sentence for both
    // was wrong for half of them: the script extender refuses the oldest ones
    // itself, and the game then runs without them rather than stopping.
    if (f.refused > 0) {
        explain << (f.stopping == 0
                        ? T("launch_warn_skse_outcomes_all_refused")
                        : T("launch_warn_skse_outcomes")
                              .arg(QString::number(f.stopping),
                                   QString::number(f.databaseFormat),
                                   QString::number(f.refused)));
    }

    for (const skse_check::Stale &s : f.stale) {
        const QString mod  = s.mod.isEmpty() ? T("launch_warn_skse_no_mod") : s.mod;
        const QString when = s.built.toString(QStringLiteral("yyyy-MM-dd"));
        const bool refused = s.outcome == skse_check::Stale::Outcome::RefusedBySkse;
        // Filed as known, and still the same build: say nothing. Only a
        // refused plugin can be dismissed - one that stops the game is not an
        // opinion, and a user who hid it would get a game that will not start
        // and no warning to explain it.
        const QString ack = refused ? skseAckEntry(s.mod, s.file, s.built)
                                    : QString();
        if (!ack.isEmpty() && acknowledged.contains(ack)) continue;
        if (refused) ++into.scriptExtenderRefused;
        else         ++into.scriptExtenderStopping;
        into.scriptExtenderAck << ack;
        if (s.declaredFor.valid) {
            const QString made = s.declaredFor.shortString();
            into.scriptExtenderStale
                << (refused ? T("launch_warn_skse_stale_for_refused")
                                  .arg(mod, s.file, when, made)
                            : T("launch_warn_skse_stale_for")
                                  .arg(mod, s.file, when, made));
        } else {
            into.scriptExtenderStale
                << (refused ? T("launch_warn_skse_stale_refused").arg(mod, s.file, when)
                            : T("launch_warn_skse_stale").arg(mod, s.file, when));
        }
        into.scriptExtenderMods << s.mod;
    }

    // A mod with no Nexus page is one the update check cannot look at, and the
    // button below is about to offer exactly that. Say which, and where the
    // page goes, rather than quietly checking fewer mods than were listed.
    for (const QString &label : std::as_const(into.scriptExtenderMods)) {
        if (label.isEmpty() || into.scriptExtenderUnlinked.contains(label)) continue;
        for (const ModEntry &row : rows) {
            if (row.effectiveName() != label) continue;
            if (row.nexusUrl.isEmpty()) into.scriptExtenderUnlinked << label;
            break;
        }
    }
    if (!into.scriptExtenderUnlinked.isEmpty()) {
        explain << T("launch_warn_skse_unlinked")
                       .arg(into.scriptExtenderUnlinked.join(QStringLiteral(", ")));
    }

    into.scriptExtenderExplain = explain.join(QStringLiteral("\n\n"));
}

void addSaveCheck(Result &into, const save_check::Findings &f)
{
    if (f.empty()) return;

    // Capped like every other list here; the dialog adds its own "(+N more)".
    for (const QString &p : f.missing) into.saveMissing << p;

    // Said once, above the list, and worded by how bad it is: a save survives
    // losing a plugin or two surprisingly often, and does not survive losing
    // a third of its list. Telling someone their save is doomed when it is
    // probably fine is as unhelpful as the reverse.
    const bool doomed = f.missing.size() > 8;
    into.saveExplain =
        T(doomed ? "launch_warn_save_lead_many" : "launch_warn_save_lead_few")
            .arg(f.save.character,
                 QString::number(f.save.level),
                 f.save.saved.toString(QStringLiteral("yyyy-MM-dd")),
                 QString::number(f.missing.size()),
                 QString::number(f.needed));
}

void addReShade(Result &into, const reshade_check::Findings &f)
{
    if (f.isEmpty()) return;   // ReShade is there, or no mod is a preset

    into.reshadeConfig = f.rows;
    // The folder is the actionable half: the installer asks for the program
    // to patch, and for a game whose exe is four folders down nobody finds
    // it by guessing.
    into.reshadeExplain = T("launch_warn_reshade_lead")
                              .arg(QDir::toNativeSeparators(f.exeDir));
}

// Script mods for a game with no UE4SS in it. The folders are deployed and
// mods.txt names them; what is missing is the loader that reads either.
void addUe4ss(Result &into, const QStringList &mods, const QString &dir)
{
    if (mods.isEmpty() || dir.isEmpty()) return;
    into.ue4ssMods    = mods;
    into.ue4ssExplain = T("launch_warn_ue4ss_lead").arg(QDir::toNativeSeparators(dir));
}

void addStrayConfigs(Result &into, const kid_check::Findings &f)
{
    if (f.empty()) return;

    for (const kid_check::Stray &s : f.stray) {
        const QString mod = s.mod.isEmpty() ? T("launch_warn_skse_no_mod") : s.mod;
        into.strayConfigs << T("launch_warn_stray_kid_row").arg(mod, s.file);
    }

    // The mods are what the user acts on, and the game's own message names
    // none of them - that is the whole reason this check exists.
    const QStringList mods = f.mods();
    into.strayConfigExplain =
        T("launch_warn_stray_kid_lead")
            .arg(f.plugin.shortString(),
                 QString::fromUtf16(kid_check::kConfigFolder),
                 mods.isEmpty() ? T("launch_warn_skse_no_mod")
                                : mods.join(QStringLiteral(", ")));
}

QString doctorRow(const modlist_doctor::Finding &x)
{
    using modlist_doctor::Kind;
    switch (x.kind) {
    case Kind::ObsoleteShaderAddon:
        return T("launch_warn_doctor_obsolete_row")
            .arg(x.mod, x.detail.join(QStringLiteral(", ")), x.other);
    case Kind::IncompleteTranslation:
        return T("launch_warn_doctor_translation_row").arg(x.mod, x.other);
    case Kind::SiblingVariants:
        return T("launch_warn_doctor_variants_row")
            .arg(x.mod, x.detail.value(0), x.detail.value(1), x.detail.value(2));
    case Kind::IdleConfigs:
        return T("launch_warn_doctor_idle_row")
            .arg(x.detail.value(0), x.other, x.mod, x.detail.value(1));
    }
    return {};
}

void addDoctor(Result &into, const modlist_doctor::Findings &f)
{
    using modlist_doctor::Kind;
    for (const modlist_doctor::Finding &x : f.items) {
        switch (x.kind) {
        case Kind::ObsoleteShaderAddon:
            into.doctorObsolete << doctorRow(x);
            break;
        case Kind::IncompleteTranslation:
            into.doctorTranslations << doctorRow(x);
            break;
        case Kind::SiblingVariants:
            into.doctorVariants << doctorRow(x);
            break;
        case Kind::IdleConfigs:
            into.doctorIdleConfigs << doctorRow(x);
            break;
        }
    }
}


QString doctorReport(const modlist_doctor::Findings &f)
{
    if (f.empty()) return T("doctor_report_clean");
    Result r;
    addDoctor(r, f);
    const auto section = [](const QString &heading, const QStringList &rows) {
        if (rows.isEmpty()) return QString();
        QString block = heading + QLatin1Char('\n');
        for (const QString &row : rows)
            block += QStringLiteral("  \u2022 ") + row + QLatin1Char('\n');
        return block + QLatin1Char('\n');
    };
    QString body;
    body += section(T("launch_warn_section_doctor_obsolete"), r.doctorObsolete);
    body += section(T("launch_warn_section_doctor_translation"), r.doctorTranslations);
    body += section(T("launch_warn_section_doctor_variants"), r.doctorVariants);
    body += section(T("launch_warn_section_doctor_idle"), r.doctorIdleConfigs);
    return body.trimmed();
}

void addVramHolders(Result &into, const vram_check::Findings &f)
{
    if (f.empty()) return;

    for (const vram_check::Holder &h : f.closable)
        into.vramHolders << (h.procs > 1
                                 ? T("launch_warn_vram_row_multi")
                                       .arg(h.name).arg(h.mib).arg(h.procs)
                                 : T("launch_warn_vram_row").arg(h.name).arg(h.mib));

    // The number that makes the case, said once: what the card has, what is
    // already spoken for, and what closing these would hand back.
    into.vramExplain = T("launch_warn_vram_lead")
                           .arg(f.reclaimableMiB)
                           .arg(f.usedMiB)
                           .arg(f.totalMiB);
}

QString headerFor(const Result &warnings)
{
    // Nothing wrong with the modlist, only windows on the card. "Warnings in
    // your enabled modlist" would be a false claim, and the one thing this
    // dialog must not do is send someone to look for a mod problem that is
    // not there.
    if (warnings.total() == 0 && !warnings.vramHolders.isEmpty())
        return T("launch_warn_header_vram");
    // A script-extender list is its own kind of trouble: the game opens, says
    // one message box and quits. When that is the whole of it, say so.
    const bool onlySkse =
        warnings.missingDeps.isEmpty() && warnings.emptyInstalls.isEmpty() &&
        warnings.forbiddenEnabled.isEmpty() && warnings.nativeRuntimeDlls.isEmpty() &&
        warnings.unpairedArchives.isEmpty() && warnings.externalInstaller.isEmpty() &&
        warnings.strayConfigs.isEmpty() && warnings.gtavLoaders.isEmpty() &&
        warnings.doctorObsolete.isEmpty() && warnings.doctorTranslations.isEmpty() &&
        warnings.doctorVariants.isEmpty() && warnings.doctorIdleConfigs.isEmpty() &&
        warnings.gtavInArchive.isEmpty() && warnings.vramHolders.isEmpty() &&
        !warnings.scriptExtenderStale.isEmpty();
    if (!onlySkse) return T("launch_warn_header").arg(warnings.total());
    // "Your game will not start" is only true when something gets as far as
    // the address library and dies there. A plugin the extender refuses is
    // skipped and the game starts fine, and telling that user their game is
    // broken sends them to fix the wrong thing - it cost a whole day once.
    return warnings.scriptExtenderStopping > 0
               ? T("launch_warn_header_skse")
               : T("launch_warn_header_skse_refused");
}

Choice showDialog(QWidget *parent, const Result &warnings)
{
    auto formatSection = [](const QString &heading, const QStringList &rows) {
        if (rows.isEmpty()) return QString();
        QString block = heading + "\n";
        const int cap = 15;
        for (int i = 0; i < rows.size() && i < cap; ++i)
            block += "  • " + rows.at(i) + "\n";
        if (rows.size() > cap)
            block += "  " + T("launch_warn_entry_more")
                               .arg(rows.size() - cap) + "\n";
        return block + "\n";
    };

    QString body;
    body += formatSection(T("launch_warn_section_deps"),      warnings.missingDeps);
    body += formatSection(T("launch_warn_section_empty"),     warnings.emptyInstalls);
    body += formatSection(T("launch_warn_section_forbidden"), warnings.forbiddenEnabled);
    body += formatSection(T("launch_warn_section_nvrs"),      warnings.nativeRuntimeDlls);
    body += formatSection(T("launch_warn_section_unpaired"), warnings.unpairedArchives);
    body += formatSection(T("launch_warn_section_external"), warnings.externalInstaller);
    body += formatSection(T("launch_warn_section_reshade"), warnings.reshadeConfig);
    body += formatSection(T("launch_warn_section_ue4ss"), warnings.ue4ssMods);
    body += formatSection(T("launch_warn_section_gtav_loader"), warnings.gtavLoaders);
    body += formatSection(T("launch_warn_section_gtav_archive"), warnings.gtavInArchive);
    body += formatSection(T("launch_warn_section_save"),      warnings.saveMissing);
    body += formatSection(T("launch_warn_section_stray_kid"), warnings.strayConfigs);
    body +=
        formatSection(T("launch_warn_section_doctor_obsolete"), warnings.doctorObsolete);
    body += formatSection(T("launch_warn_section_doctor_translation"),
                          warnings.doctorTranslations);
    body +=
        formatSection(T("launch_warn_section_doctor_variants"), warnings.doctorVariants);
    body +=
        formatSection(T("launch_warn_section_doctor_idle"), warnings.doctorIdleConfigs);
    body += formatSection(T("launch_warn_section_vram"), warnings.vramHolders);
    // Last, and closest to the buttons: it is the one that actually stops the
    // game rather than degrading it.
    body += formatSection(T("launch_warn_section_skse"),
                          warnings.scriptExtenderStale);

    const QString trimmedBody = body.trimmed();
    QDialog dlg(parent);
    dlg.setWindowTitle(T("launch_warn_title"));
    if (trimmedBody.isEmpty()) dlg.setMinimumWidth(680);
    else                       dlg.setMinimumSize(680, 440);
    auto *v = new QVBoxLayout(&dlg);

    // A stale script-extender plugin does not "may misbehave": the game shows
    auto *header = new QLabel(headerFor(warnings), &dlg);
    header->setWordWrap(true);
    header->setStyleSheet("font-weight: bold; padding: 4px 2px;");
    v->addWidget(header);

    // Sentences go here rather than into the list below. That list is
    // monospace and deliberately does not wrap, which suits a column of mod
    // names and cuts a paragraph off at the window edge.
    QStringList prose = warnings.scriptExtenderNotes;
    if (!warnings.scriptExtenderExplain.isEmpty())
        prose << warnings.scriptExtenderExplain;
    // First of the paragraphs: a save that will not load is the one thing here
    // that stops the player getting into the game at all.
    if (!warnings.saveExplain.isEmpty())
        prose.prepend(warnings.saveExplain);
    if (!warnings.strayConfigExplain.isEmpty())
        prose << warnings.strayConfigExplain;
    if (!warnings.reshadeExplain.isEmpty())
        prose << warnings.reshadeExplain;
    if (!warnings.ue4ssExplain.isEmpty())
        prose << warnings.ue4ssExplain;
    if (!warnings.vramExplain.isEmpty())
        prose << warnings.vramExplain;
    if (!prose.isEmpty()) {
        auto *note = new QLabel(prose.join(QStringLiteral("\n\n")), &dlg);
        note->setWordWrap(true);
        note->setTextInteractionFlags(Qt::TextSelectableByMouse);
        note->setStyleSheet("padding: 2px 2px 6px 2px;");
        v->addWidget(note);
    }

    if (!trimmedBody.isEmpty()) {
        auto *txt = new QPlainTextEdit(&dlg);
        txt->setReadOnly(true);
        txt->setLineWrapMode(QPlainTextEdit::NoWrap);
        txt->setFont(QFont("monospace"));
        txt->setPlainText(trimmedBody);
        v->addWidget(txt, 1);
    }

    auto *suppress = new QCheckBox(T("launch_warn_suppress"), &dlg);
    v->addWidget(suppress);

    // Its own box, and only when there is something for it to answer. The
    // one above is for this session; this one is permanent, because the
    // answer to "I know, I keep a browser open" does not change tomorrow.
    QCheckBox *muteVram = nullptr;
    if (!warnings.vramHolders.isEmpty()) {
        muteVram = new QCheckBox(T("launch_warn_vram_mute"), &dlg);
        muteVram->setToolTip(T("launch_warn_vram_mute_tip"));
        v->addWidget(muteVram);
    }

    auto *btns = new QDialogButtonBox(&dlg);
    // The step that was missing. Every row is a mod with a Nexus page, so
    // "has the author shipped a build for this game version" is a question
    // the manager can answer, and leaving the user to go and ask it by hand
    // is how the wrong thing got updated.
    // Every row the check CAN look at: a mod with no Nexus page is named in
    // the prose above instead, and offering to check it would be a promise
    // the update run does not keep.
    QPushButton *checkBtn = nullptr;
    int checkable = 0;
    for (const QString &mod : warnings.scriptExtenderMods)
        if (!mod.isEmpty() && !warnings.scriptExtenderUnlinked.contains(mod)) ++checkable;
    if (checkable > 0) {
        checkBtn = btns->addButton(
            T("launch_warn_skse_check_updates").arg(checkable),
            QDialogButtonBox::ActionRole);
    }
    // The nv-rs rows are facts about the engine, not faults to fix, so the
    // user can file them as known: this launches and records every DLL row
    // shown, and they stay quiet until that mod's DLLs change.
    QPushButton *ackBtn = nullptr;
    // Script-extender rows get the same door. Without it a stale plugin warns
    // on every single launch with no way to answer it, which is how a dialog
    // becomes something to dismiss unread.
    const bool anyAckable = !warnings.nativeRuntimeDlls.isEmpty()
                         || std::any_of(warnings.scriptExtenderAck.cbegin(),
                                        warnings.scriptExtenderAck.cend(),
                                        [](const QString &e) { return !e.isEmpty(); });
    if (anyAckable)
        ackBtn = btns->addButton(T("launch_warn_nvrs_ack"), QDialogButtonBox::ActionRole);
    auto *launchBtn = btns->addButton(T("launch_warn_launch_anyway"),
                                       QDialogButtonBox::DestructiveRole);
    btns->addButton(QDialogButtonBox::Cancel);
    bool wantsCheck = false, wantsAck = false;
    if (checkBtn)
        QObject::connect(checkBtn, &QPushButton::clicked, &dlg,
                         [&wantsCheck, &dlg]() { wantsCheck = true; dlg.reject(); });
    if (ackBtn)
        QObject::connect(ackBtn, &QPushButton::clicked, &dlg,
                         [&wantsAck, &dlg]() { wantsAck = true; dlg.accept(); });
    QObject::connect(launchBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(btns);

    const bool proceed = (dlg.exec() == QDialog::Accepted);
    // Suppressing only counts when the user chose to go ahead: ticking the box
    // and then cancelling is not a request to be told nothing next time.
    // Both boxes are read the same way, and on purpose: two checkboxes side
    // by side that treat Cancel differently is a surprise nobody needs.
    return Choice{proceed, proceed && suppress->isChecked(), wantsCheck,
                  proceed && wantsAck,
                  proceed && muteVram && muteVram->isChecked()};
}

bool refuseIfRebootPending(QWidget *parent)
{
    // Escape hatch: the heuristic false-fires on NixOS / sandboxes / odd module
    // layouts. "Run anyway (don't ask again)" disables the gate permanently.
    if (Settings::skipRebootCheck())
        return false;
    if (!isRebootPending()) return false;

    QMessageBox box(QMessageBox::Warning,
                    T("launch_reboot_pending_title"),
                    T("launch_reboot_pending_body")
                        .arg(QSysInfo::kernelVersion()),
                    QMessageBox::NoButton,
                    parent);
    auto *cancelBtn = box.addButton(QMessageBox::Cancel);
    auto *runOnceBtn = box.addButton(T("launch_reboot_pending_run_once"),
                                     QMessageBox::AcceptRole);
    auto *runAlwaysBtn = box.addButton(T("launch_reboot_pending_run_always"),
                                       QMessageBox::AcceptRole);
    box.setDefaultButton(cancelBtn);

    // Use a reboot/update glyph from the icon theme instead of the warning
    // triangle (this is advisory, not a crash). Falls back to Warning if the
    // theme has none of the four.
    const QIcon themed =
        QIcon::fromTheme(QStringLiteral("system-reboot"),
        QIcon::fromTheme(QStringLiteral("system-restart"),
        QIcon::fromTheme(QStringLiteral("system-software-update"),
        QIcon::fromTheme(QStringLiteral("software-update-available")))));
    const QPixmap pm = themed.pixmap(48, 48);
    if (!pm.isNull())
        box.setIconPixmap(pm);
    box.exec();

    QAbstractButton *clicked = box.clickedButton();
    if (clicked == runAlwaysBtn) {
        Settings::setSkipRebootCheck(true);
        return false;
    }
    if (clicked == runOnceBtn) return false;
    return true;
}

} // namespace launch_warnings
