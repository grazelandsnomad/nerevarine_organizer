#pragma once

// FommWizard - the picker for a scripted (C#) FOMOD, whose installer cannot be
// run and is read instead (fomod_fomm.h).
//
// Thinner than FomodWizard, and for the same reason BainWizard is: there are no
// steps, groups, conditions or images to honour - only the options the script's
// comments name, each with the copies it performs. The block the script always
// performs is shown locked on, so what the mod insists upon is visible rather
// than implied.
//
// Each option also carries what is known about it before the user decides
// (fomod_fomm::judge): whether its name names a mod this modlist has, and
// whether the download holds its files at all. The findings are worded exactly
// as the BAIN picker words its own (bainwizard.cpp), so the two agree.
//
// Non-modal with a callback, like the other two, so several installs can be
// answered in any order.

#include "fomod_fomm.h"

#include <QDialog>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

class QAbstractButton;

class FommWizard : public QDialog {
    Q_OBJECT
public:
    struct Decision {
        bool          install = false;   // false = cancelled; caller resets the install
        QSet<QString> picked;            // fomod_fomm::Option::key() of each ticked option
        QString       choices;           // ';'-joined keys, for the caller to persist
    };

    // `options` is fomod_fomm::parse's answer and must not be empty - the
    // caller falls back to a plain install when it is. `priorChoices` is what a
    // previous install of this mod recorded, ';'-joined, and pre-ticks.
    //
    // `installedModNames` is what the user HAS, so an option named after a mod
    // can say whether they have it; `ownModName` is the mod being installed, so
    // an option naming its own mod is not read as naming another.
    static void showAsync(const QString &modRoot,
                          const QList<fomod_fomm::Option> &options,
                          const QString &priorChoices,
                          QWidget *parent,
                          const QStringList &installedModNames,
                          const QString &ownModName,
                          const QSet<QString> &availablePluginsLower,
                          const QSet<QString> &gamePluginsLower,
                          std::function<void(const Decision &)> onDone);

private:
    FommWizard(const QString &modRoot, const QList<fomod_fomm::Option> &options,
               const QString &priorChoices, QWidget *parent);
    void     buildUi();
    Decision decision() const;

    QString                                 m_modRoot;
    QList<fomod_fomm::Option>               m_options;
    QList<fomod_fomm::Verdict>              m_verdicts;   // one per option, same order
    QList<QSet<QString>>                    m_groups;     // keys the installer treats as alternatives
    QStringList                             m_prior;
    QList<QPair<QString, QAbstractButton *>> m_boxes;     // option key -> its button
};
