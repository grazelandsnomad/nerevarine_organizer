#pragma once

// Typed wrapper around the app's QSettings store. A stringly-typed key
// typo used to read the default and write to a dead key (user reported
// "settings vanished"); now it's a compile error.
//
// No state: every accessor builds a fresh QSettings() so test setup
// (setPath + setDefaultFormat) still works. Defaults live with the
// accessor. game-id/profile-keyed accessors take that as the first arg.
//
// settings_migrations.cpp uses raw key LITERALS (not these constants) so
// it can rewrite an old key even after its accessor is dropped here.

#include <QDateTime>
#include <QString>
#include <QStringList>

#include <optional>

struct Settings {
    // -- Game registry (`games/list`, `games/current`) ---
    static QStringList gameIds();
    static void        setGameIds(const QStringList &ids);
    static QString     currentGameId();          // default "morrowind"
    static void        setCurrentGameId(const QString &id);

    // -- Per-game profile fields (`games/<id>/...`) ---
    static QString displayName(const QString &gameId);
    static void    setDisplayName(const QString &gameId, const QString &name);
    static QString modsDirFor(const QString &gameId);
    static void    setModsDirFor(const QString &gameId, const QString &dir);
    static QString openmwPath(const QString &gameId);
    static void    setOpenmwPath(const QString &gameId, const QString &path);
    static QString openmwLauncherPath(const QString &gameId);
    static void    setOpenmwLauncherPath(const QString &gameId, const QString &path);
    // What Start runs for the nv-rs profile: play.sh, a script of the user's
    // or the nv-viewer binary (nvrs.h decides what to make of it).
    static QString nvrsPath(const QString &gameId);
    static void    setNvrsPath(const QString &gameId, const QString &path);
    // Mods whose DLLs the user has said they know do nothing under nv-rs, as
    // nvrs::ackEntry writes them (folder, tab, the DLLs). Empty list = none.
    static QStringList acknowledgedDlls(const QString &gameId);
    static void        setAcknowledgedDlls(const QString &gameId, const QStringList &entries);
    // Script-extender plugins the user has said they know about, as
    // launch_warnings::skseAckEntry writes them (mod, tab, file@build date).
    // Kept apart from acknowledgedDlls because that list is keyed by mod
    // FOLDER and nvrs::pruneAcknowledged drops entries whose folder is gone -
    // which would quietly eat these, whose key is a label.
    static QStringList acknowledgedSksePlugins(const QString &gameId);
    static void        setAcknowledgedSksePlugins(const QString &gameId,
                                                  const QStringList &entries);
    static QString gameExePath(const QString &gameId);
    static void    setGameExePath(const QString &gameId, const QString &path);
    static QString launcherExePath(const QString &gameId);
    static void    setLauncherExePath(const QString &gameId, const QString &path);
    // Skyrim SE INI dir, per-game so other profiles can't clobber it.
    // Only `skyrimspecialedition` touches it today.
    static QString iniDir(const QString &gameId);
    static void    setIniDir(const QString &gameId, const QString &dir);
    // Bethesda per-game manual overrides for Data/ and Plugins.txt, used
    // when Proton auto-detection fails. Empty until the user sets them.
    static QString dataDir(const QString &gameId);
    static void    setDataDir(const QString &gameId, const QString &dir);
    // The Data dir a game was found to have moved away from, until the next
    // deploy takes the mods out of it. Empty when no move is pending.
    static QString movedFromDataDir(const QString &gameId);
    static void    setMovedFromDataDir(const QString &gameId, const QString &dir);
    static QString pluginsTxtPath(const QString &gameId);
    static void    setPluginsTxtPath(const QString &gameId, const QString &path);
    // Where a Windows tool lives for this game, by tool_presets key:
    // "dyndolod" is the folder holding TexGenx64.exe and DynDOLODx64.exe,
    // "xedit" the xEdit folder, "xlodgen" xLODGen's. Empty until the user
    // picked (or downloaded) one, or tool_locate found one on firm evidence
    // (its own log naming this game's Data folder; the prefix's registry for
    // xEdit) - a guess is never stored. The user's own tools for the Run-tool
    // dialog are "label\texe\targs" lines.
    static QString     toolDir(const QString &gameId, const QString &toolKey);
    static void        setToolDir(const QString &gameId, const QString &toolKey,
                                  const QString &dir);
    static QStringList customTools(const QString &gameId);
    static void        setCustomTools(const QString &gameId, const QStringList &entries);
    // Bethesda.net Creations the game downloaded: whether a download with no
    // row becomes a row on its own (default yes; no UI, the key is the switch),
    // and the ids of waiting rows the user removed, which stay out until the
    // link is pasted again.
    static bool        creationsAutoRows(const QString &gameId);
    static void        setCreationsAutoRows(const QString &gameId, bool on);
    static QStringList ignoredCreationIds(const QString &gameId);
    static void        setIgnoredCreationIds(const QString &gameId, const QStringList &ids);

    // Folders the user made in the mods directory themselves become rows on
    // their own. `autoAdoptFolders` is the one-line way to switch that off;
    // deliberately no UI, exactly as with creationsAutoRows above.
    //
    // `ignoredModFolders` holds ABSOLUTE folder paths the user has removed
    // from the list while keeping the files, so they are never offered again.
    // Paths, not bare names: two profiles of one game can have different mods
    // directories, and a name like "Textures" would otherwise silence a
    // different folder of the same name forever. Entries whose folder is gone
    // are pruned on each pass.
    static bool        autoAdoptFolders(const QString &gameId);
    static void        setAutoAdoptFolders(const QString &gameId, bool on);
    static QStringList ignoredModFolders(const QString &gameId);
    static void setIgnoredModFolders(const QString &gameId, const QStringList &paths);

    // -- Modlist profiles within a game ---
    // List + active selector
    static QStringList modlistProfileNames(const QString &gameId);
    static void        setModlistProfileNames(const QString &gameId, const QStringList &names);
    static QString     activeModlistProfileName(const QString &gameId);
    static void        setActiveModlistProfileName(const QString &gameId, const QString &name);

    // Per-modlist-profile fields (`games/<id>/profile/<name>/...`)
    static QString modlistProfileModsDir(const QString &gameId, const QString &profile);
    static void    setModlistProfileModsDir(const QString &gameId, const QString &profile, const QString &dir);
    static QString modlistFilename(const QString &gameId, const QString &profile);
    static void    setModlistFilename(const QString &gameId, const QString &profile, const QString &name);
    static QString loadOrderFilename(const QString &gameId, const QString &profile);
    // Per-profile override of the mod-translation language; empty = inherit
    // translationLanguage(). See target_language.h.
    static QString modlistTranslationLanguage(const QString &gameId, const QString &profile);
    static void    setModlistTranslationLanguage(const QString &gameId, const QString &profile,
                                                 const QString &lang);
    // Node positions for the dependency canvas, as a JSON blob. Per profile
    // because the graph is the profile's modlist; stored here rather than in a
    // state file so removeModlistProfileGroup() drops it on rename/delete.
    static QString depGraphLayout(const QString &gameId, const QString &profile);
    static void    setDepGraphLayout(const QString &gameId, const QString &profile,
                                     const QString &json);
    static void    setLoadOrderFilename(const QString &gameId, const QString &profile, const QString &name);

    // Drop the whole `games/<id>/profile/<name>` group on profile
    // remove/rename so save() doesn't leave an orphan.
    static void    removeModlistProfileGroup(const QString &gameId, const QString &profile);

    // -- Legacy/migration keys ---
    // Read once on first launch by GameProfileRegistry::load(), promoted
    // onto the per-game OpenMW paths. Kept here so the literal survives
    // the live writers being gone.
    static QString legacyOpenmwPath();
    static QString legacyOpenmwLauncherPath();
    static QString legacyModsDir();             // pre-multi-game

    // -- Window state ---
    static QByteArray windowGeometry();
    static void       setWindowGeometry(const QByteArray &geom);
    static bool       windowMaximized();
    static void       setWindowMaximized(bool maximized);

    // -- UI ---
    static int     uiZoomPt(int defaultPt);
    static void    setUiZoomPt(int pt);
    static double  uiScaleFactor();             // default 1.0
    static void    setUiScaleFactor(double factor);
    static QString uiLanguage();
    static void    setUiLanguage(const QString &lang);
    // The language MODS should be in - NOT uiLanguage, which is the language
    // the app itself is drawn in. Shared default across every game and
    // profile; empty means the user has never been asked. See
    // target_language.h for why conflating the two was a bug.
    static QString translationLanguage();
    static void    setTranslationLanguage(const QString &lang);

    // -- Machine translation ---
    //
    // When Google last answered the machine translator with HTTP 429. An
    // invalid/absent value means it never has. Stored UTC ISO-8601 so a
    // timezone change cannot move the deadline; see
    // google_translate::cooloffSecondsLeft for what is done with it.
    static QDateTime translateBlockedAt();
    static void      setTranslateBlockedAt(const QDateTime &whenUtc);

    // Whether Google has refused since the last run that got answers.
    //
    // Not "how long to wait" - that is one constant now
    // (google_translate::kBlockCooloffMinutes). This decides only whether the
    // next run opens with a single PROBE request instead of committing the
    // whole queue, because a wait expiring says our timer ran out, not that
    // Google's did.
    //
    // Keeps the old "block_strikes" key on purpose: it used to hold a count,
    // and any count an existing config carries is non-zero, which means exactly
    // what true means here. Nothing to migrate.
    static bool translateWasBlocked();
    static void setTranslateWasBlocked(bool blocked);

    // Which machine-translation endpoint the editor talks to. "google" is the
    // free public endpoint with all its 429 baggage; "local" is a
    // LibreTranslate-compatible server the user runs themselves - no rate
    // limit, no block, no network needed. See libre_translate.h.
    static QString translateProvider();          // "google" | "local"
    static void    setTranslateProvider(const QString &provider);
    static QString translateLocalEndpoint();     // default http://localhost:5000
    static void    setTranslateLocalEndpoint(const QString &url);
    static QString translateLocalApiKey();       // empty: server needs none
    static void    setTranslateLocalApiKey(const QString &key);
    static bool    utilityExplainerSeen();
    static void    setUtilityExplainerSeen(bool seen);
    static bool    uiDarkMode();                 // default false (light)
    static void    setUiDarkMode(bool dark);
    // Conflict arrows / "overwritten by X" captions / partner row wash in the
    // mod list. Default true; off leaves the list plain for users who know
    // their load order and want the space back.
    static bool    conflictNoticesVisible();     // default true
    static void    setConflictNoticesVisible(bool visible);

    // The "no translation" / "N strings untranslated" captions are NOT here.
    // They start off on every launch and on every profile switch, so the state
    // lives on MainWindow and is not persisted: the scan reads and
    // decompresses plugin record bodies, and quietly doing that at startup
    // because of a click from last week is not what the button asked for.
    // Whether the translation tools are shown at all IS here (View >
    // Translation tools): the untranslated toggle on the toolbar, the
    // Translate entries in a row's menu, the translation settings. Default
    // true; off is for users who never translate a mod.
    static bool    translationToolsVisible();    // default true
    static void    setTranslationToolsVisible(bool visible);

    // Watch the browser's download folder and offer what lands there. Only
    // ever runs for a game with no mod-manager download route at all (see
    // GameAdapter::manualDownloadsOnly), so the default is on: for those games
    // there is no other way in but drag and drop.
    static bool    watchDownloads();             // default true
    static void    setWatchDownloads(bool on);

    // Mod-list column visibility (`ui/col_<col>`).
    static bool    colVisible(const QString &col, bool defaultVisible);
    static void    setColVisible(const QString &col, bool visible);

    // Mod-list column widths (`ui/col_w_<col>[+stateSuffix]`).
    // stateSuffix "" for windowed, "_max" for maximised: one width per
    // visual state.
    static int     colWidth(const QString &col, const QString &stateSuffix, int defaultPx);
    static void    setColWidth(const QString &col, const QString &stateSuffix, int px);

    // -- LOOT banner ---
    static bool    lootBannerDisabled();
    static void    setLootBannerDisabled(bool disabled);

    // -- OpenMW groundcover ---
    // "Don't Ask Again" on the question that offers to turn groundcover on
    // when it is off while groundcover plugins are registered.
    static bool groundcoverNeverAsk();
    static void setGroundcoverNeverAsk(bool never);

    // -- GTA V Enhanced ---
    // Whether a real session has shown that OpenRPF reads loose files from a
    // mods/update/update.rpf/ DIRECTORY, rather than only whole replacement
    // archives. Its own documentation does not say, and the wrong answer is
    // the silent one - a file placed where nothing reads it - so this starts
    // false and only a verified install turns it on (gtav_mods.h).
    static bool gtavLooseOverrideProven();
    static void setGtavLooseOverrideProven(bool proven);

    // -- umo import ---
    // The Modding-OpenMW modlist name last imported from umo's cache. umo
    // only exposes its local list names to shell completion, not as a
    // command, so the name has to be typed; remembering it means typing it
    // once (umo_cache.h).
    static QString umoLastModlist();
    static void    setUmoLastModlist(const QString &name);

    // -- Backup mirror notice ---
    // The mirror folder the one-time "your state is in a git checkout" banner
    // was last shown for. A checkout that moves gets a new mirror, and the
    // notice again.
    static QString backupMirrorNoticeShownFor();
    static void    setBackupMirrorNoticeShownFor(const QString &mirrorDir);

    // -- Download queue ---
    static bool    queueVisible(bool defaultVisible);
    static void    setQueueVisible(bool visible);

    // -- Toolbar customisation (`toolbar/<actionId>`) ---
    static bool    toolbarActionVisible(const QString &actionId, bool defaultVisible);
    static void    setToolbarActionVisible(const QString &actionId, bool visible);

    // -- Separator presets the user has hidden ---
    static QStringList hiddenSeparatorPresets();
    static void        setHiddenSeparatorPresets(const QStringList &keys);

    // -- Per-game launch environment (`games/<id>/launch/...`) ---
    // Composed into the child environment by launch_env::compose() when the
    // organizer starts a game through Proton. See include/launch_env.h for what
    // each value means to Proton and why "unset" is spelled the way it is.
    // Tri-state on purpose. Nothing stored means "say nothing to Proton", which
    // leaves any inherited WINE_FULLSCREEN_FSR alone; an explicit false means
    // "send WINE_FULLSCREEN_FSR=0" and really does turn it off. Collapsing the
    // two would silently disable FSR for every game nobody has configured yet.
    static std::optional<bool> fsrEnabled(const QString &gameId);
    static void                setFsrEnabled(const QString &gameId, std::optional<bool> on);
    // One of launch_env::fsrModes(); empty leaves Proton's own default.
    static QString fsrMode(const QString &gameId);
    static void    setFsrMode(const QString &gameId, const QString &mode);
    // 0 (sharpest) to 5; -1 means unset. 0 is a real value, so never test this
    // for truthiness.
    static int     fsrStrength(const QString &gameId);
    static void    setFsrStrength(const QString &gameId, int strength);
    // "WIDTHxHEIGHT", lowercase x; empty means none.
    static QString fsrCustomMode(const QString &gameId);
    static void    setFsrCustomMode(const QString &gameId, const QString &mode);
    // Free-form "NAME=VALUE" entries, applied after the FSR ones so a hand-typed
    // variable of the same name wins.
    static QStringList extraLaunchEnv(const QString &gameId);
    static void        setExtraLaunchEnv(const QString &gameId, const QStringList &entries);

    // -- Launch warnings ---
    // Escape hatch for NixOS / sandboxes / odd module layouts where the
    // kernel reboot heuristic false-fires.
    static bool    skipRebootCheck();
    static void    setSkipRebootCheck(bool skip);
    // Whether to look at what else holds video memory before launching
    // (vram_check.h). Default true. Both the Settings menu entry and the
    // dialog's own "don't check this again" box write this one value.
    static bool    vramCheckEnabled();
    static void    setVramCheckEnabled(bool on);

    // -- Patches the user has declined ---
    static QStringList declinedPatches();
    static void        setDeclinedPatches(const QStringList &keys);

    // -- Groundcover-approved set ---
    // Plugin file names the user has said are NOT grass, however they look.
    //
    // Groundcover is otherwise guessed from names, and a guess has no way to
    // be wrong: a plugin emitted as groundcover= is dropped from the load
    // order entirely, so a mod whose whole job is to DELETE grass
    // ("deleted_groundcover.omwaddon") was classified as grass by its own
    // name and never loaded. Declining the install-time prompt did not help -
    // "no" was stored as the absence of an approval, which is the same thing
    // as never having been asked.
    static QStringList contentPlugins();
    static void        setContentPlugins(const QStringList &names);

    static QStringList groundcoverApproved();
    static void        setGroundcoverApproved(const QStringList &keys);

    // -- First-run wizard one-shot flag ---
    static bool    wizardCompleted();
    static void    setWizardCompleted(bool completed);

    // -- Desktop-shortcut prompt suppression ---
    static bool    skipDesktopCheck();
    // The wizard's "Register nxm:// handler" choice; the startup re-check honours it.
    static bool    registerNxmHandler();
    static void    setRegisterNxmHandler(bool on);
    static void    setSkipDesktopCheck(bool skip);

    // -- Archive-tool startup check suppression ---
    // Set when the user dismisses the "missing 7z/unzip/unrar" notice with
    // "don't show again".
    static bool    skipExtractorCheck();
    static void    setSkipExtractorCheck(bool skip);

    // -- Experimental "show all games" toggle ---
    // By default the dropdown shows only the pinned() games (OpenMW, the
    // Bethesda deploy targets Oblivion / FNV / Fallout 4 / Starfield, and the
    // Enderal pair). This unhides the rest of the classified game list
    // (Skyrim, Fallout 3, the Witcher / Gothic / Dark Souls families, etc.).
    // Default false; a toolbar checkbox sets it.

    // -- Nexus API key (plain-text fallback only) ---
    // Keychain preferred when HAVE_QTKEYCHAIN; this is both the fallback
    // store and the legacy location the keychain code migrates off.
    static QString nexusApiKey();
    static void    setNexusApiKey(const QString &key);
    static void    removeNexusApiKey();

    // -- Forbidden-mods registry (legacy QSettings shape) ---
    // forbidden_mods.txt is the live store; these exist only for the
    // one-time migration in ForbiddenModsRegistry::load().
    static int     forbiddenCount();
    static QString forbiddenName(int idx);
    static QString forbiddenUrl(int idx);
    static QString forbiddenAnnotation(int idx);
    static bool    forbiddenSeededV1();
    static void    setForbiddenSeededV1(bool seeded);
};
