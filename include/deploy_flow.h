#pragma once

// DeployFlow - the Bethesda deploy and undeploy, the "never deployed" hint,
// the script-extender check, the Skyrim ini tuner and every game launch,
// over the WindowShell. The Bethesda path resolution and the deploy and
// undeploy workers are file-statics in deploy_flow.cpp, where they always
// were; the window reaches the flow through the few entry points below.

#include "creations.h"
#include "game_runtime.h"
#include "modlist_doctor.h"

#include <QDialog>
#include <QObject>
#include <QPointer>
#include <QHash>
#include <QSet>
#include <QString>

#include <functional>

class GameAdapter;
class QTimer;
class WindowShell;

class DeployFlow : public QObject {
    Q_OBJECT
public:
    explicit DeployFlow(WindowShell &shell, QObject *parent = nullptr);

public slots:
    void
    onDeployBethesda(); // link enabled mods into a Bethesda game's Data/
    // The same deploy, but nothing is taken on trust. A normal deploy moves
    // only the difference, and reads "unchanged" off the manifest plus the
    // file still being there - which cannot see a file something ELSE
    // replaced, a game update being the usual way. This relinks every file.
    void onRepairDeployment();
    void
    onUndeployBethesda(); // revert a Bethesda deployment, restoring the original game files
    void onInspectDeployment(); // read-only diagnostics: resolved paths + manifest state
    void onTuneSkyrimIni();     // BethINI-style INI tweaks for Skyrim SE
    void onLaunchOpenMW();
    void onLaunchOpenMWLauncher();
    void onLaunchGame();          // generic launch for non-Morrowind games
    void onLaunchSteamLauncher(); // launches the game's official launcher
    void onStartScriptHook();     // runs a script hook's launcher into the running game
    void onLaunchSettings();      // per-game FSR upscaling + extra environment variables

public:
    // Bethesda profiles only load what is physically in the game's Data
    // folder, so a modlist that was never deployed does nothing at all - and
    // nothing said so. Shows a clickable sticky banner while the active
    // profile is deploy-capable, has enabled installed mods, and has never
    // been deployed, or was deployed from a list that has changed since.
    void updateDeployHint();
    // The same, once per turn of the event loop: a save fires one per row,
    // and a switch must finish before its list is judged.
    void scheduleDeployHint();
    // What the active profile would deploy right now, as the digest the last
    // deploy recorded beside its manifest (bethesda_deploy::sourceFingerprint):
    // enabled installed mods in load order, each as path + install date, and
    // the plugin load order. Different from the recorded one = stale.
    QString deployFingerprint() const;
    // Whether this list was ever deployed (its manifest exists), and whether
    // Data/ still matches it: the recorded fingerprint against the current
    // one, or, for a deployment made before the record existed, the modlist
    // file newer than the manifest. The one rule the hint banner, the
    // pre-launch re-sync and the LOD wizard all read. Never stale when never
    // deployed.
    bool everDeployed() const;
    bool deployIsStale() const;
    // Which mod the last deploy of this list says put each file in the game's
    // Data/ there: lower-cased, '/'-separated Data-relative path -> the mod's
    // label, out of this profile's manifest. Empty when the list was never
    // deployed, which means nothing in the game folder came from here.
    //
    // gameData() answers the same question with a set of paths; this one keeps
    // the owner, which is what the LOD wizard's leftover sweep needs - it has
    // to tell a file a mod in the list ships (nothing to do but let the tool
    // ignore it) from one a generation outside this manager left behind, and
    // then name the mod. Never prompts, nothing cached.
    QHash<QString, QString> deployedOwners() const;
    // A mod's files changed on disk without the list changing - a reinstall
    // into the same folder, a variant swapped in. The fingerprint cannot see
    // that, so the deploy recorded for `modlistFile` is marked stale by hand.
    void markDeployStale(const QString &modlistFile);
    // Says no, out loud, while a Windows tool is reading Data/. The deploy
    // paths call it first; the pre-launch re-sync skips itself instead, so
    // Start still works during an hour of DynDOLOD.
    bool refuseWhileToolRuns();
    // Re-sync Data/ before launching, if deployed before. When the list has
    // changed since the last deploy, asks the user whether to deploy first,
    // launch without deploying, or cancel (see StaleDeployAnswer). `then` runs
    // once Data/ is ready; `onCancel` runs if the user cancels the prompt.
    enum class StaleDeployAnswer { DeployAndLaunch, LaunchWithoutDeploy, Cancel };
    void maybeDeployBeforeLaunch(const QString &id, std::function<void()> then = {},
                                 std::function<void()> onCancel = {});
    // The question maybeDeployBeforeLaunch asks when an existing deployment is
    // stale. A message box by default (when a dialogParent exists); a test
    // answers it instead.
    void
    setStaleDeployQuestion(std::function<StaleDeployAnswer(const QString &dataDir)> ask);
    // The current game's script hook launcher (GameAdapter::scriptHookLauncher)
    // in the folder the last deploy went to, or empty: the game names none,
    // nothing was deployed, or the file is not there. One listing of the game
    // folder - no store scan, no prompt, nothing saved - since the toolbar
    // asks whenever the window comes back to the front.
    QString scriptHookLauncherPath() const;
    // Sums the warning signals (missing deps, empty installs, forbidden
    // enabled, stale script extenders); summary dialog if any fire. False on
    // Cancel. Missing masters are left out of the game instead (see the .cpp).
    bool confirmLaunchIfWarnings();
    // The modlist doctor's findings for the current list (modlist_doctor.h):
    // the rows, their translation pairing, what the last deploy placed and the
    // game's Data/. Read by the launch warnings and by Tools > Check modlist
    // health. Empty for a game without a Data/ folder.
    modlist_doctor::Findings doctorFindings();
    // -- OpenMW's groundcover (openmwconfigwriter.h) --------------------------
    enum class GroundcoverAnswer { TurnOn, NotNow, Never };
    // Before Start or Launcher. When the openmw.cfg in `configDir` lists
    // groundcover plugins and its settings.cfg leaves groundcover off, asks
    // whether to turn it on: at most once a session, and never again after
    // Don't Ask Again. Turning it on backs settings.cfg up first. Never stops
    // the launch.
    void offerGroundcover(const QString &configDir);
    // The question offerGroundcover asks, given how many plugins are waiting.
    // A message box by default; a test answers it instead.
    void setGroundcoverQuestion(std::function<GroundcoverAnswer(int count)> ask);
    // Mark the rows whose script-extender DLL predates the installed game.
    // Called when Data/ changes (deploy, and the pre-launch re-sync), never
    // from a paint path: it reads every plugin DLL in the game folder.
    void refreshScriptExtenderFlags();
    // What the installed game says about itself, cached per profile: the
    // executable's version and whether a script extender sits beside it.
    const game_runtime::Probe &gameRuntimeProbe();
    // The game's Data/ and what this manager deployed into it, for telling
    // the game's own files (masters, DLC, Creation Club) from deployed ones -
    // the FOMOD wizard's file conditions ask (fomod_facts.h). `deployed` is
    // relative to Data/, lower-cased, '/'-separated. Empty when the game has
    // no Data/ or it cannot be found; never prompts.
    struct GameData {
        QString       dataDir;
        QSet<QString> deployed;
    };
    GameData gameData();

    // The folder the game's executable sits in - Data/'s parent for most
    // games, whatever the adapter says otherwise. "" when the Data folder
    // cannot be resolved; never prompts.
    //
    // Exposed because everything a mod puts BESIDE the game rather than in
    // Data/ is invisible to the rest of the app: fomod_facts answers for
    // Data-relative paths only, and asked about one above it will answer
    // Missing with confidence. ENB is the case that needed this - it is
    // d3d11.dll and enbseries.ini in this folder and nothing in Data at all.
    QString gameRoot();

    // -- Bethesda.net Creations the game downloaded (creations.h) ----------
    // A row for each download that has none, and a word when a waiting row's
    // files have arrived. Coalesced; runs after a profile load and when the
    // window comes back to the front. Never moves a file.
    void scheduleCreationsCheck();
    void checkCreations();
    struct AdoptionReport {
        QStringList added;  // titles now in the library
        QStringList files;  // "title: file" lines, for Show Details
        QStringList failed; // one finished sentence each
    };
    // Move the planned downloads into the mod library and turn their rows
    // installed, off the UI thread: behind the deploy overlay, or a
    // window-modal progress dialog when `modal`. `then` runs on the UI thread
    // afterwards, also when the plan was empty. Only the deploy paths call
    // this, so the files are linked straight back and the game never misses
    // them.
    void adoptCreations(const creations::Paths &paths, const creations::Plan &plan,
                        bool modal, std::function<void(const AdoptionReport &)> then);

    // The deploy without its questions, for a flow that has already asked
    // its own (the LOD wizard, which must have Data/ hold the list before and
    // after each tool run): Data/ resolved without a prompt, the load order
    // reconciled and saved, the game's downloads taken over, then the worker
    // behind the overlay. With `quiet` the summary box is not shown; `then`
    // runs on the UI thread with the outcome either way, also when nothing
    // could be deployed (ok = false, summary says why).
    struct DeployReport {
        bool    ok = false;
        QString summary;
        QString details;
        int     heldBack = 0;
    };
    void deployNow(bool quiet, std::function<void(const DeployReport &)> then);

signals:
    // The Start button's state, so the window can stand it down and stop a
    // second click launching the game again. launchStarted fires on the click,
    // before the deploy-on-launch and the Steam wait that can follow it;
    // launchMonitored says this launch will report its own end, so the
    // window's short safety timeout can give way to the signal; launchFinished
    // fires when the launch is over, failed, or was never going to happen.
    void launchStarted();
    void launchMonitored();
    void launchFinished();
    // The Launcher button's own set. launcherStarted fires on the click;
    // launcherMonitored when a watch on the launcher's process is armed
    // (watchLauncher), so the hold lasts while the launcher is up instead of
    // a fixed half minute; launcherFinished when it has come and gone, never
    // came, or nothing was started. The word is "Launching", not "Running":
    // the launcher is still coming up, and nothing is running yet.
    void launcherStarted();
    void launcherMonitored();
    void launcherFinished();
    // A deploy, an undeploy or the pre-launch re-sync changed what is in the
    // game folder, so what the toolbar offers from it (Start ScriptHook) is
    // looked at again.
    void gameFolderChanged();
    // updateDeployHint ran: the list's derived state was just re-evaluated
    // (every save, a profile switch, the install probe landing, a deploy).
    // Emitted before its own early returns, so it fires even without a banner;
    // what listens (the LODs button) applies its own guards.
    void deployStateChanged();

private:
    // onDeployBethesda and onRepairDeployment are the same run: one asks for
    // the difference, the other for all of it.
    void startDeploy(bool repair);
    // The deploy proper, once the game's downloads have moved: gathers the
    // sources again (rows changed hands) and runs the worker.
    void deployAfterAdoption(const QString &id, const GameAdapter *adapter,
                             const QString &dataDir, const AdoptionReport &adopted,
                             bool                                      quiet = false,
                             std::function<void(const DeployReport &)> then  = {},
                             bool                                      repair = false);
    // onLaunchGame after the pre-launch re-sync.
    void launchGameNow(const QString &id);
    // onLaunchSteamLauncher after the same pre-launch re-sync: a launcher is
    // a way into the game, so it plays the current list too.
    void launchLauncherNow(const QString &id);
    // Block launch on a pending kernel reboot (true = abort). Arch pacman wipes
    // /usr/lib/modules/<running-kernel> on kernel upgrade, so DRM/input module
    // loads fail and OpenMW dies with no clear error.
    bool refuseLaunchIfRebootPending();
    // savePath fires when the resolved path changes (auto-detected via PATH or
    // picked in the dialog); the call site owns the persisted-key choice via its
    // typed Settings:: accessor.
    // Returns whether something was started; the caller owns the button
    // signals for the failure paths. A monitored launch still emits
    // launchMonitored itself and launchFinished when the process quits.
    bool launchProgram(QString &storedPath, std::function<void(const QString &)> savePath,
                       const QString &execName, const QString &locateTitle,
                       bool monitored = false);
    // Start for the nv-rs profile (nvrs.h): the program remembered, found or
    // asked for, then `play.sh --mod-manager` run watched - it stays in the
    // foreground until the game quits, which no storefront launch does. True
    // when it started; launchMonitored then, launchFinished when it ends.
    bool launchNvRs(const QString &id);
    // Run a script-extender loader through Proton once Steam is up - starting
    // Steam and waiting for it, behind a small dialog, when it is not
    // (steam_client.h says why it has to be).
    void              launchWhenSteamReady(const QString &gameId, const QString &appId,
                                           const QString &loader, const QString &gameExe);
    QPointer<QDialog> m_steamWait; // the wait in progress, if any

    // Watch what Start just started: poll /proc for `gameExe` and, when the
    // game never appears or is gone again within seconds, say so with what the
    // script extender's log and any crash log hold (launch_watch.h). Silent
    // when the game ran. One watch at a time; a second launch replaces it.
    void    watchLaunch(const QString &gameExe);
    QTimer *m_launchWatchTimer = nullptr;
    // The Launcher button's watch: the launcher's process in /proc, polled
    // until it has come and gone, so the button reads "Launching…" for as long
    // as the launcher is up and comes back when it closes.
    void    watchLauncher(const QString &launcherExe);
    QTimer *m_launcherWatchTimer = nullptr;

    WindowShell  &m_shell;
    QTimer       *m_deployProgressTimer = nullptr;
    QTimer       *m_deployHintTimer     = nullptr;
    QTimer       *m_creationsTimer      = nullptr;
    QSet<QString> m_creationsTold; // downloads already announced this session
    // Pre-launch sanity check "don't warn again this session" - cleared on
    // restart so a new install pass re-validates.
    bool m_suppressLaunchSanityCheck = false;
    // offerGroundcover's question; a test answers it instead.
    std::function<GroundcoverAnswer(int)> m_askGroundcover;
    // maybeDeployBeforeLaunch's stale-deploy question; a test answers it instead.
    std::function<StaleDeployAnswer(const QString &)> m_askStaleDeploy;
    // Whether offerGroundcover asked this session, whatever the answer.
    bool m_groundcoverAsked = false;

    game_runtime::Probe m_gameRuntime;    // cached; see gameRuntimeProbe()
    QString             m_gameRuntimeFor; // profile id the cache is for
};
