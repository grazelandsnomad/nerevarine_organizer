#include "fommwizard.h"

#include "bain_hint.h"
#include "fomod_fomm.h"
#include "translator.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFont>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QStringList>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>
#include <functional>
#include <utility>

FommWizard::FommWizard(const QString &modRoot, const QList<fomod_fomm::Option> &options,
                       const QString &priorChoices, QWidget *parent)
    : QDialog(parent), m_modRoot(modRoot), m_options(options),
      m_prior(priorChoices.split(QLatin1Char(';'), Qt::SkipEmptyParts))
{
    setMinimumSize(620, 540);
}

void FommWizard::buildUi()
{
    setWindowTitle(T("fomm_title"));
    auto *outer = new QVBoxLayout(this);

    auto *lead = new QLabel(T("fomm_lead"), this);
    lead->setWordWrap(true);
    outer->addWidget(lead);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    auto *inner = new QWidget(scroll);
    auto *lay   = new QVBoxLayout(inner);

    // A stored pick is a decision the user made against a modlist that may be
    // gone; see the per-state rules below for when it still stands.
    const bool havePrior = !m_prior.isEmpty();

    // The script's order, grouped under the page it named. A page header is
    // written once, when it changes, so the list reads the way the installer's
    // own pages did.
    QString lastPage;
    for (int i = 0; i < m_options.size(); ++i) {
        const fomod_fomm::Option  &o = m_options.at(i);
        const fomod_fomm::Verdict  v = m_verdicts.value(i);

        const QString page = o.mandatory && o.name.isEmpty() ? T("fomm_always") : o.page;
        if (page != lastPage) {
            auto *hdr = new QLabel(page, inner);
            QFont f = hdr->font();
            f.setBold(true);
            hdr->setFont(f);
            hdr->setStyleSheet(QStringLiteral("padding: 6px 0 2px 0;"));
            lay->addWidget(hdr);
            lastPage = page;
        }

        const QString label = o.name.isEmpty() ? o.page : o.name;
        const QString text   = o.mandatory && !o.name.isEmpty()
                                 ? label + QStringLiteral("  — ") + T("fomm_always_badge")
                                 : label;

        // An option the installer treats as one of several alternatives is
        // drawn as a radio, because that is what it is (fomod_fomm.h reads
        // this out of the script's click handlers, never guesses it).
        //
        // autoExclusive is OFF and the exclusivity is wired below instead: Qt's
        // own cannot be cleared, and the installer's can. Both Teeth options
        // start unticked, which is FCO's default, and its handler toggles - so
        // an auto-exclusive group would make "neither" unreachable after the
        // first click.
        const bool exclusive = !o.mandatory
            && std::any_of(m_groups.cbegin(), m_groups.cend(),
                           [&o](const QSet<QString> &g) { return g.contains(o.key()); });
        QAbstractButton *box = nullptr;
        if (exclusive) {
            auto *radio = new QRadioButton(text, inner);
            radio->setAutoExclusive(false);
            box = radio;
        } else {
            box = new QCheckBox(text, inner);
        }

        // What it would copy, so a bare option name is not the whole story.
        QStringList srcs;
        for (const fomod_fomm::Step &s : o.steps) srcs << s.src;
        QStringList tip{srcs.join(QLatin1Char('\n'))};
        if (exclusive)
            tip << QStringLiteral(
                "The installer offers these as alternatives: picking one clears the other. "
                "Click the one you picked again to take neither, as the installer allows.");

        if (o.mandatory) {
            box->setChecked(true);
            box->setEnabled(false);
            box->setToolTip(tip.join(QStringLiteral("\n\n")));
            lay->addWidget(box);
            continue;
        }

        using State  = bain::PackageVerdict::State;
        using Source = bain::PackageVerdict::Source;

        // Annotations are hardcoded English, like every annotation in
        // fomodwizard.cpp and bainwizard.cpp - only the dialog chrome goes
        // through T().
        if (!v.available) {
            // A fact about the download, not an inference about the user, so
            // this is the one state that disables: there is nothing to install.
            // FCO's installer asks for "BrrezePatch/textures" - its own typo.
            box->setChecked(false);
            box->setEnabled(false);
            box->setText(box->text() + QStringLiteral(" ⚠️ its files are not in this download"));
            tip << QStringLiteral(
                "The installer names a folder this download does not have - a mistake in the "
                "installer itself, not in your copy. Ticking it would copy nothing, so it is "
                "switched off.");
        } else if (v.mod.state == State::Missing && v.mod.source == Source::Master) {
            // The hard one: this option's plugin names a parent file nothing
            // here provides, so the game would refuse to load it whatever the
            // option is called. Still not disabled - see below.
            box->setChecked(false);
            box->setText(box->text()
                + QStringLiteral(" ⚠️ needs %1, which nothing here provides").arg(v.mod.master));
            tip << QStringLiteral(
                "This option's plugin asks for %1 as a parent file. Nothing in this modlist "
                "provides it, so the game would refuse to load it. Tick it back if you have "
                "that mod outside the manager, or are about to add it.").arg(v.mod.master);
        } else if (v.mod.state == State::Missing) {
            // Never setEnabled(false): a mod kept outside the manager is absent
            // from the modlist and only the user knows that.
            box->setChecked(false);
            box->setText(box->text()
                + QStringLiteral(" ⚠️ %1 is not installed in this modlist").arg(v.mod.target));
            // The same finding as the other two pickers', in the same words.
            tip << QStringLiteral(
                "Unticked because that mod is not in this modlist, so these files would be "
                "installed for nothing. Tick it back if you have the mod outside the manager, "
                "or are about to add it.");
        } else if (v.mod.state == State::Installed) {
            // BAIN leaves a stored untick alone here, because its boxes all
            // start ON and an untick is a prune. These start OFF, so a mod the
            // user HAS is the suggestion this picker exists to make - it ticks,
            // unless a stored pick from a previous install says otherwise.
            box->setChecked(havePrior ? m_prior.contains(o.key()) : true);
            box->setText(box->text() + QStringLiteral(" ✅ %1 ✓").arg(v.mod.target));
            tip << (v.mod.matched.compare(v.mod.target, Qt::CaseInsensitive) == 0
                        ? QStringLiteral("%1 is installed, so this option is for a mod you have.")
                              .arg(v.mod.target)
                        : QStringLiteral("This option is for %1, which this modlist has as "
                                         "\"%2\".").arg(v.mod.target, v.mod.matched));
        } else {
            box->setChecked(m_prior.contains(o.key()));
        }

        box->setToolTip(tip.join(QStringLiteral("\n\n")));
        m_boxes.append({o.key(), box});
        lay->addWidget(box);
    }

    // The exclusivity, once every button exists: ticking one clears the others
    // in its group. `clicked` rather than `toggled`, so clearing a sibling
    // cannot bounce back through here.
    for (const QSet<QString> &group : std::as_const(m_groups)) {
        for (const auto &[key, btn] : std::as_const(m_boxes)) {
            if (!group.contains(key)) continue;
            connect(btn, &QAbstractButton::clicked, this, [this, group, key](bool on) {
                if (!on) return;
                for (const auto &[otherKey, other] : std::as_const(m_boxes))
                    if (otherKey != key && group.contains(otherKey)) other->setChecked(false);
            });
        }
    }
    lay->addStretch();
    scroll->setWidget(inner);
    outer->addWidget(scroll, 1);

    auto *btns     = new QDialogButtonBox(this);
    auto *installB = btns->addButton(T("fomod_install"), QDialogButtonBox::AcceptRole);
    btns->addButton(QDialogButtonBox::Cancel);
    connect(installB, &QPushButton::clicked, this, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, this, &QDialog::reject);
    outer->addWidget(btns);
}

FommWizard::Decision FommWizard::decision() const
{
    Decision d;
    d.install = true;
    QStringList keys;
    for (const auto &[key, box] : std::as_const(m_boxes)) {
        if (!box->isChecked()) continue;
        d.picked.insert(key);
        keys << key;
    }
    d.choices = keys.join(QLatin1Char(';'));
    return d;
}

void FommWizard::showAsync(const QString &modRoot,
                           const QList<fomod_fomm::Option> &options,
                           const QString &priorChoices,
                           QWidget *parent,
                           const QStringList &installedModNames,
                           const QString &ownModName,
                           const QSet<QString> &availablePluginsLower,
                           const QSet<QString> &gamePluginsLower,
                           std::function<void(const Decision &)> onDone)
{
    if (options.isEmpty()) {   // caller should have checked; cancel, do nothing
        onDone({});
        return;
    }
    auto *dlg = new FommWizard(modRoot, options, priorChoices, parent);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    // What the modlist and the download say, read before the boxes are born:
    // the verdicts decide the ticks they start with.
    dlg->m_verdicts = fomod_fomm::judge(options, modRoot, installedModNames, ownModName,
                                        availablePluginsLower, gamePluginsLower);
    // Which options the script treats as alternatives. Re-reading its source is
    // a single small file and keeps the caller from having to carry it.
    dlg->m_groups = fomod_fomm::exclusiveGroups(fomod_fomm::readScript(modRoot), options);
    dlg->buildUi();
    dlg->setWindowModality(Qt::NonModal);
    dlg->setWindowFlag(Qt::Window, true);

    QObject::connect(dlg, &QDialog::accepted, dlg,
                     [dlg, onDone]() { onDone(dlg->decision()); });
    QObject::connect(dlg, &QDialog::rejected, dlg, [onDone]() { onDone({}); });

    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}
