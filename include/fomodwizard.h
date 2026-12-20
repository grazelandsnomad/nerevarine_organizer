#pragma once

#include "enb_detect.h"
#include "fomod_conditions.h"
#include "fomod_install.h"
#include "fomod_types.h"
#include "game_runtime.h"

#include <QDialog>
#include <QList>
#include <QSet>
#include <QHash>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QStringList>

#include <expected>
#include <functional>

// FOMOD installer: ModuleConfig.xml reader + wizard UI.
// Required files plus optional step/group/plugin selection. The parsed
// installer's structs are in fomod_types.h.

class QAbstractButton;
class QLabel;
class QPushButton;
class QStackedWidget;

class FomodWizard : public QDialog {
    Q_OBJECT
public:
    // Success: installed mod dir path. Failure: a short reason ("cancelled",
    // "parse-error"). On XML parse failure, offers a fallback to archiveRoot;
    // declining returns "cancelled".
    //
    // priorChoices: serialized choices from a previous install ("si:gi:pi;...");
    //   when non-empty, pre-selects those plugins instead of the FOMOD defaults.
    // outChoices: if non-null, receives the user's choices in the same format
    //   for storage in the modlist.
    static std::expected<QString, QString>
    run(const QString &archiveRoot,
        const QString &priorChoices = {},
        QString *outChoices = nullptr,
        QWidget *parent = nullptr,
        const QStringList &installedModNames = {},
        const QString &gameId = {},
        const QStringList &installedNexusUrls = {},
        const game_runtime::Probe &runtime = {},
        const fomod::FileStateFn &fileState = {},
        enb_detect::State enb = enb_detect::State::Unknown,
        // Display names of the mods whose script-extender DLL cannot load
        // against the installed game (ModRole::ScriptExtenderStale). A group
        // offering rebuilt DLLs for a mod already in the list is answered
        // with "None" unless the mod is one of these - see fomod_plan.h.
        const QStringList &modsWithOutdatedDll = {},
        // The language this modlist's mods are meant to be in (a
        // target_language.h token, "spanish"). A group offering the mod in
        // several languages picks that one; empty leaves the old rule, which
        // prefers English. See fomod_plan.h.
        const QString &targetLanguage = {},
        // The display name of the mod being installed, so an option naming it
        // is read as this installer's own content rather than as a dependency
        // the list is missing. See fomod_plan.h.
        const QString &installingModName = {});

    // What the user decided. Nothing is copied yet: copying a big installer's
    // picks takes minutes, so the caller carries the plan out on a worker
    // (fomod_install::execute) with a progress bar, instead of the wizard
    // copying on the UI thread with the window frozen.
    struct Decision {
        enum class Kind {
            Cancelled,
            InstallRaw,    // install the archive as it is: its installer
                           // could not be read and the user said go ahead
            InstallPlan,   // carry out `plan`
        };
        Kind                kind = Kind::Cancelled;
        fomod_install::Plan plan;
        QString             choices;   // the picks, for the modlist; empty
                                       // when the installer asked nothing
    };

    // Non-modal: shows as an independent window, calls onDone once on
    // finish/cancel. An installer with no pages decides without showing
    // anything. Self-deletes on close.
    static void showAsync(
        const QString &archiveRoot,
        const QString &priorChoices,
        QWidget *parent,
        const QStringList &installedModNames,
        std::function<void(const Decision &)> onDone,
        const QString &gameId = {},
        const QStringList &installedNexusUrls = {},
        const game_runtime::Probe &runtime = {},
        // What the profile holds at a Data path, for the installer's own
        // conditions ("Recommended when 3DNPC_FO4.esp is active"); empty
        // answers nothing. See fomod_facts.h.
        const fomod::FileStateFn &fileState = {},
        enb_detect::State enb = enb_detect::State::Unknown,
        // See run() above.
        const QStringList &modsWithOutdatedDll = {},
        const QString &targetLanguage = {},
        const QString &installingModName = {});

    // True when archiveRoot has fomod/ModuleConfig.xml (case-insensitive).
    static bool hasFomod(const QString &archiveRoot);

    // A `fomod/` folder with no ModuleConfig.xml, holding a compiled C#
    // installer instead (`script.cs`, `script.vb`, a `.csproj`): Nexus Mod
    // Manager's old SCRIPTED installer. Nothing here can run one, and no mod
    // manager on Linux can. The mod then installs exactly as it came, with
    // its options still in their own folders - which looks like a working
    // install and loads almost nothing (Fallout Character Overhaul 3.0 is the
    // case this was written for: `Main/` holds the whole overhaul, so the game
    // reads `Data/Main/textures` and finds nothing).
    //
    // Returns the mod root that `fomod/` sits in, empty when there is none.
    // Never both with hasFomod(): a ModuleConfig.xml anywhere means the wizard
    // drives it and this answers empty.
    static QString findScriptedFomodRoot(const QString &archiveRoot);

    // What such an installer would have offered: the subfolders at `root` that
    // are not content folders (install_layout::isDataRootName) - the options
    // the user now has to lay out by hand. Names only, sorted.
    static QStringList scriptedFomodOptions(const QString &root);

    // How big to show an option's image in the full-size window: fit it into
    // `available`, but never enlarge it past `maxUpscale`.
    //
    // Both halves earn their place. A 400x300 screenshot on a 1080p desktop
    // would fit 3.6 times over, and blowing it up that far is a blurry mess -
    // hence the cap. A 4K screenshot fits nowhere, so it comes down to the
    // screen and arrives whole, the way a Nexus lightbox opens.
    //
    // Free of widgets and of any screen lookup on purpose: the arithmetic is
    // the part worth pinning, and it cannot be pinned against whatever
    // monitor the test machine happens to have.
    static QSize previewFitSize(QSize native, QSize available,
                                double maxUpscale = 2.0);

private:
    // Test hook: test_fomod_wizard_ui.cpp drives buildUi() with a hand-built
    // m_steps and inspects m_buttons plus the synthetic "None" radio that
    // SelectAtMostOne groups grow.
    friend struct FomodWizardTestHook;

    explicit FomodWizard(const QString &archiveRoot, QWidget *parent = nullptr);

    bool    parse();
    void    buildUi();
    void    updateButtons();
    // Groups on `page` declared SelectAtLeastOne with nothing ticked - the
    // one group type that leaves a step unfinished. Empty list = ready.
    QStringList unsatisfiedGroups(int page) const;
    // Which steps the installer shows right now, from the picks made so far
    // (fomod::visibleSteps). Recomputed rather than cached: a tick on one
    // page can hide or reveal a later one.
    QList<bool> stepVisibility() const;
    // The next/previous visible step from `from`, or -1 when there is none.
    int         nextVisible(int from, int direction) const;
    // Multi-option SelectAny groups left entirely empty. Legal - the author
    // allowed zero - but worth a word before installing, because an empty
    // selection makes the installer fall back to the raw archive.
    QStringList emptyOptionalGroups() const;
    // Asks about those once, before Install. True to go ahead.
    bool    confirmEmptyGroups();
    // What the buttons say to install, in order: required files, picked
    // options, satisfied conditional patterns. Reads widgets; UI thread.
    fomod_install::Plan plannedInstall() const;
    // plannedInstall() carried out right here, for the modal run().
    QString applySelections();
    // Serializes button state as "si:gi:pi;..." (step/group/plugin index per
    // checked plugin).
    QString collectChoices() const;

    // Returns path to ModuleConfig.xml, or empty string if not found.
    static QString findModuleConfig(const QString &archiveRoot);

    // NRV_FOMOD_CORPUS=<dir>: keep a copy of every installer the wizard opens,
    // for tests/test_fomod_corpus.cpp to replay. Every FOMOD bug this year was
    // reproduced from screenshots, the XML having gone with its staging
    // folder. Off unless the variable is set, so an end user never writes
    // anything. Named for the mod plus a hash of the file, so the same
    // installer opened again adds nothing.
    static void keepForCorpus(const QString &configPath, const QString &modName);

    // Shallowest dir at/under archiveRoot that directly holds
    // fomod/ModuleConfig.xml (handles Nexus wrapper folders the post-extraction
    // dive heuristic doesn't unwrap), or "" if no FOMOD anywhere in the tree.
    static QString findFomodRoot(const QString &archiveRoot);

    // The option-preview pane: FOMOD authors attach an <image> to their
    // options - for a retexture installer the picture IS the information -
    // and the wizard used to drop them on the floor. One pane beside the
    // steps, following whichever option is hovered or selected; built only
    // when the FOMOD declares at least one image, so a pictureless installer
    // keeps its old compact shape.
    bool eventFilter(QObject *obj, QEvent *ev) override;
    void showPreviewFor(QAbstractButton *btn);
    void defaultPreviewForStep(int si);
    // Clicking the pane opens the picture properly. Reloads the ORIGINAL file
    // rather than the pane's cached thumbnail - see m_previewCache, which
    // holds pixmaps already shrunk to the pane's width, and is therefore the
    // one thing that must not be the source here.
    void openFullImage();
    QWidget *m_previewPane    = nullptr;
    QLabel  *m_previewImage   = nullptr;
    QLabel  *m_previewCaption = nullptr;
    QHash<QString, QPixmap> m_previewCache;   // resolved path -> scaled pixmap
    // What the pane is showing right now, kept because the full-size window
    // needs the file itself and the cache above cannot supply it. Empty while
    // a placeholder ("no preview") is displayed, which is also what makes
    // clicking a no-op there.
    QString m_previewAbsPath;
    QString m_previewName;                    // option name, for the title

    QString              m_archiveRoot;
    QString              m_modName;
    QString              m_priorChoices;      // serialized prior choices, set before buildUi()
    QStringList          m_installedModNames; // display names of all mods in the modlist
    QStringList          m_modsWithOutdatedDll; // ...whose SKSE dll is behind the game
    QString              m_targetLanguage;      // the language its mods should be in
    QString              m_installingModName;   // the mod this installer is for
    // "game/modId" for every installed mod that has a Nexus URL. Lets the
    // compatibility-option warning match cited mod pages by id rather than by
    // name; see fomod::citedMods.
    QSet<QString>        m_installedNexusKeys;
    QString              m_gameId;            // active game profile id, for runtime-pair hints
    // What the installed game says about itself, for the runtime-pair pass.
    // Fallout 4 ships both runtimes under one id, so the profile cannot
    // answer and the executable has to.
    game_runtime::Probe  m_runtime;
    // What the profile holds at a Data path, asked by the installer's own
    // conditions: the plan's option types and the conditional installs.
    fomod::FileStateFn   m_fileState;
    enb_detect::State    m_enb = enb_detect::State::Unknown;
    QList<FomodFile>     m_requiredFiles;
    QList<FomodFile>     m_requiredFolders;
    QList<FomodStep>     m_steps;
    QList<FomodPattern>  m_conditionalInstalls;

    // UI
    QLabel            *m_titleLbl  = nullptr;
    QStackedWidget    *m_stack     = nullptr;
    QPushButton       *m_prevBtn   = nullptr;
    QPushButton       *m_nextBtn   = nullptr;
    QPushButton       *m_installBtn = nullptr;
    // Why Next is grey, beside the buttons. A disabled QPushButton takes no
    // mouse events, so the tooltip that used to carry this never appeared.
    QLabel            *m_whyLbl    = nullptr;
    int                m_curPage   = 0;

    // m_buttons[stepIdx][groupIdx][pluginIdx]
    QList<QList<QList<QAbstractButton *>>> m_buttons;
};
