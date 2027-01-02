#include "settings.h"

#include <QByteArray>
#include <QDateTime>
#include <QSettings>
#include <QStringLiteral>
#include <QVariant>
#include <optional>

// Every QSettings key string lives here. The rest of the codebase goes
// through these accessors, except migrations that read old key literals
// with no accessor left.

namespace {

// Top-level keys
constexpr auto kGamesList     = "games/list";
constexpr auto kGamesCurrent  = "games/current";

constexpr auto kWindowGeometry  = "window/geometry";
constexpr auto kWindowMaximized = "window/maximized";

constexpr auto kUiZoomPt              = "ui/zoom_pt";
constexpr auto kUiScaleFactor         = "ui/scale_factor";
constexpr auto kUiLanguage            = "ui/language";
// The language MODS should be in, which is not the language the app is drawn
// in (kUiLanguage). Shared default; a modlist profile may override it.
constexpr auto kTranslationLanguage   = "ui/translation_language";
// When Google last answered the machine translator with HTTP 429. Persisted
// rather than kept on the dialog because the block outlives the dialog, the
// mod and the app - closing the window and reopening it is the first thing
// anybody tries.
constexpr auto kTranslateBlockedAt    = "translate/blocked_at";
constexpr auto kTranslateBlockStrikes = "translate/block_strikes";
// The machine-translation provider and the local server's coordinates.
constexpr auto kTranslateProvider      = "translate/provider";
constexpr auto kTranslateLocalUrl      = "translate/local_endpoint";
constexpr auto kTranslateLocalApiKey   = "translate/local_api_key";
constexpr auto kUiUtilityExplainer    = "ui/utility_explainer_seen";
constexpr auto kUiDarkMode            = "ui/dark_mode";
constexpr auto kUiConflictNotices     = "ui/conflict_notices";
constexpr auto kUiTranslationTools    = "ui/translation_tools";
constexpr auto kDownloadsWatch       = "downloads/watch_folder";

constexpr auto kLootBannerDisabled  = "loot/banner_disabled";
constexpr auto kGroundcoverNeverAsk = "openmw/groundcover_never_ask";
constexpr auto kGtavLooseOverrideProven = "gta5enhanced/loose_override_proven";
constexpr auto kUmoLastModlist      = "umo/last_modlist";
constexpr auto kBackupMirrorNotice  = "backups/mirror_notice_shown_for";
constexpr auto kQueueVisible        = "queue/visible";
constexpr auto kSeparatorsHidden    = "separators/hidden_presets";
constexpr auto kLaunchSkipReboot    = "launch/skip_reboot_check";
constexpr auto kLaunchVramCheck     = "launch/vram_check";
constexpr auto kPatchesDeclined     = "patches/declined";
constexpr auto kGroundcoverApproved = "groundcover/approved";
constexpr auto kContentPlugins      = "groundcover/content_plugins";
constexpr auto kWizardCompleted     = "wizard/completed";
constexpr auto kSkipDesktopCheck    = "shortcuts/skipDesktopCheck";
constexpr auto kRegisterNxmHandler  = "nxm/register_handler";
constexpr auto kExtractorCheckSkip  = "tools/skip_extractor_check";
constexpr auto kNexusApiKey         = "nexus/apikey";

// Old keys, migrated out of QSettings on first launch.
constexpr auto kLegacyOpenmwPath         = "launch/openmw";
constexpr auto kLegacyOpenmwLauncherPath = "launch/openmw_launcher";
constexpr auto kLegacyModsDir            = "mods/dir";

// Forbidden mods: read-only, still waiting on migration to the portable file.
constexpr auto kForbiddenCount    = "forbidden/count";
constexpr auto kForbiddenSeededV1 = "forbidden/seeded_v1";

// `games/<id>/...` builder
QString gameKey(const QString &id, const char *suffix)
{
    return QStringLiteral("games/") + id + QLatin1Char('/')
        + QString::fromLatin1(suffix);
}

// `games/<id>/profile/<name>/...` builder
QString modlistKey(const QString &id, const QString &profile, const char *suffix)
{
    return QStringLiteral("games/") + id + QStringLiteral("/profile/") + profile
        + QLatin1Char('/') + QString::fromLatin1(suffix);
}

// `toolbar/<actionId>` builder
QString toolbarKey(const QString &actionId)
{
    return QStringLiteral("toolbar/") + actionId;
}

// `ui/col_<col>` and `ui/col_w_<col>[+suffix]` builders
QString colVisKey(const QString &col)
{
    return QStringLiteral("ui/col_") + col;
}

QString colWidthKey(const QString &col, const QString &stateSuffix)
{
    return QStringLiteral("ui/col_w_") + col + stateSuffix;
}

} // namespace

// -- Game registry ---

QStringList Settings::gameIds()
{
    return QSettings().value(kGamesList).toStringList();
}

void Settings::setGameIds(const QStringList &ids)
{
    QSettings().setValue(kGamesList, ids);
}

QString Settings::currentGameId()
{
    return QSettings().value(kGamesCurrent, QStringLiteral("morrowind")).toString();
}

void Settings::setCurrentGameId(const QString &id)
{
    QSettings().setValue(kGamesCurrent, id);
}

// -- Per-game profile fields ---

QString Settings::displayName(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "name"), gameId).toString();
}

void Settings::setDisplayName(const QString &gameId, const QString &name)
{
    QSettings().setValue(gameKey(gameId, "name"), name);
}

QString Settings::modsDirFor(const QString &gameId)
{
    // No default: the registry builds the per-game one (old `mods/dir` for
    // morrowind, `~/Games/<id>_mods` otherwise).
    return QSettings().value(gameKey(gameId, "mods_dir")).toString();
}

void Settings::setModsDirFor(const QString &gameId, const QString &dir)
{
    QSettings().setValue(gameKey(gameId, "mods_dir"), dir);
}

QString Settings::openmwPath(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "openmw_path")).toString();
}

void Settings::setOpenmwPath(const QString &gameId, const QString &path)
{
    QSettings().setValue(gameKey(gameId, "openmw_path"), path);
}

QString Settings::openmwLauncherPath(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "openmw_launcher_path")).toString();
}

void Settings::setOpenmwLauncherPath(const QString &gameId, const QString &path)
{
    QSettings().setValue(gameKey(gameId, "openmw_launcher_path"), path);
}

QString Settings::nvrsPath(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "nvrs_path")).toString();
}

void Settings::setNvrsPath(const QString &gameId, const QString &path)
{
    QSettings().setValue(gameKey(gameId, "nvrs_path"), path);
}

QStringList Settings::acknowledgedDlls(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "nvrs_dlls_acknowledged")).toStringList();
}

QStringList Settings::acknowledgedSksePlugins(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "skse_plugins_acknowledged")).toStringList();
}

void Settings::setAcknowledgedSksePlugins(const QString &gameId,
                                          const QStringList &entries)
{
    if (entries.isEmpty()) QSettings().remove(gameKey(gameId, "skse_plugins_acknowledged"));
    else QSettings().setValue(gameKey(gameId, "skse_plugins_acknowledged"), entries);
}

void Settings::setAcknowledgedDlls(const QString &gameId, const QStringList &entries)
{
    if (entries.isEmpty()) QSettings().remove(gameKey(gameId, "nvrs_dlls_acknowledged"));
    else QSettings().setValue(gameKey(gameId, "nvrs_dlls_acknowledged"), entries);
}

QString Settings::gameExePath(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "exe_path")).toString();
}

void Settings::setGameExePath(const QString &gameId, const QString &path)
{
    QSettings().setValue(gameKey(gameId, "exe_path"), path);
}

QString Settings::launcherExePath(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "launcher_exe_path")).toString();
}

void Settings::setLauncherExePath(const QString &gameId, const QString &path)
{
    QSettings().setValue(gameKey(gameId, "launcher_exe_path"), path);
}

QString Settings::iniDir(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "ini_dir")).toString();
}

void Settings::setIniDir(const QString &gameId, const QString &dir)
{
    QSettings().setValue(gameKey(gameId, "ini_dir"), dir);
}

QString Settings::dataDir(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "data_dir")).toString();
}

void Settings::setDataDir(const QString &gameId, const QString &dir)
{
    QSettings().setValue(gameKey(gameId, "data_dir"), dir);
}

QString Settings::movedFromDataDir(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "data_dir_moved_from")).toString();
}

void Settings::setMovedFromDataDir(const QString &gameId, const QString &dir)
{
    if (dir.isEmpty()) QSettings().remove(gameKey(gameId, "data_dir_moved_from"));
    else               QSettings().setValue(gameKey(gameId, "data_dir_moved_from"), dir);
}

QString Settings::pluginsTxtPath(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "plugins_txt_path")).toString();
}

void Settings::setPluginsTxtPath(const QString &gameId, const QString &path)
{
    QSettings().setValue(gameKey(gameId, "plugins_txt_path"), path);
}

QString Settings::toolDir(const QString &gameId, const QString &toolKey)
{
    return QSettings()
        .value(gameKey(gameId, "tools") + QLatin1Char('/') + toolKey +
               QStringLiteral("_dir"))
        .toString();
}

void Settings::setToolDir(const QString &gameId, const QString &toolKey,
                          const QString &dir)
{
    const QString key =
        gameKey(gameId, "tools") + QLatin1Char('/') + toolKey + QStringLiteral("_dir");
    if (dir.isEmpty())
        QSettings().remove(key);
    else
        QSettings().setValue(key, dir);
}

QStringList Settings::customTools(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "tools/custom")).toStringList();
}

void Settings::setCustomTools(const QString &gameId, const QStringList &entries)
{
    if (entries.isEmpty())
        QSettings().remove(gameKey(gameId, "tools/custom"));
    else
        QSettings().setValue(gameKey(gameId, "tools/custom"), entries);
}

// -- Per-game launch environment ---

std::optional<bool> Settings::fsrEnabled(const QString &gameId)
{
    const QString key = gameKey(gameId, "launch/fsr_enabled");
    QSettings s;
    if (!s.contains(key)) return std::nullopt;
    return s.value(key).toBool();
}

void Settings::setFsrEnabled(const QString &gameId, std::optional<bool> on)
{
    const QString key = gameKey(gameId, "launch/fsr_enabled");
    if (!on.has_value())
        QSettings().remove(key);
    else
        QSettings().setValue(key, *on);
}

QString Settings::fsrMode(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "launch/fsr_mode")).toString();
}

void Settings::setFsrMode(const QString &gameId, const QString &mode)
{
    if (mode.isEmpty())
        QSettings().remove(gameKey(gameId, "launch/fsr_mode"));
    else
        QSettings().setValue(gameKey(gameId, "launch/fsr_mode"), mode);
}

int Settings::fsrStrength(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "launch/fsr_strength"), -1).toInt();
}

void Settings::setFsrStrength(const QString &gameId, int strength)
{
    // Negative is the "unset" spelling, not a value to store: 0 is legal and is
    // the sharpest setting, so it must survive a round-trip.
    if (strength < 0)
        QSettings().remove(gameKey(gameId, "launch/fsr_strength"));
    else
        QSettings().setValue(gameKey(gameId, "launch/fsr_strength"), strength);
}

QString Settings::fsrCustomMode(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "launch/fsr_custom_mode")).toString();
}

void Settings::setFsrCustomMode(const QString &gameId, const QString &mode)
{
    if (mode.isEmpty())
        QSettings().remove(gameKey(gameId, "launch/fsr_custom_mode"));
    else
        QSettings().setValue(gameKey(gameId, "launch/fsr_custom_mode"), mode);
}

QStringList Settings::extraLaunchEnv(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "launch/extra_env")).toStringList();
}

void Settings::setExtraLaunchEnv(const QString &gameId, const QStringList &entries)
{
    if (entries.isEmpty())
        QSettings().remove(gameKey(gameId, "launch/extra_env"));
    else
        QSettings().setValue(gameKey(gameId, "launch/extra_env"), entries);
}

// -- Modlist profiles ---

bool Settings::autoAdoptFolders(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "auto_adopt_folders"), true).toBool();
}

void Settings::setAutoAdoptFolders(const QString &gameId, bool on)
{
    QSettings().setValue(gameKey(gameId, "auto_adopt_folders"), on);
}

QStringList Settings::ignoredModFolders(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "folders_ignored")).toStringList();
}

void Settings::setIgnoredModFolders(const QString &gameId, const QStringList &paths)
{
    if (paths.isEmpty())
        QSettings().remove(gameKey(gameId, "folders_ignored"));
    else
        QSettings().setValue(gameKey(gameId, "folders_ignored"), paths);
}

bool Settings::creationsAutoRows(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "creations_auto_rows"), true).toBool();
}

void Settings::setCreationsAutoRows(const QString &gameId, bool on)
{
    QSettings().setValue(gameKey(gameId, "creations_auto_rows"), on);
}

QStringList Settings::ignoredCreationIds(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "creations_ignored")).toStringList();
}

void Settings::setIgnoredCreationIds(const QString &gameId, const QStringList &ids)
{
    if (ids.isEmpty()) QSettings().remove(gameKey(gameId, "creations_ignored"));
    else               QSettings().setValue(gameKey(gameId, "creations_ignored"), ids);
}

QStringList Settings::modlistProfileNames(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "profiles")).toStringList();
}

void Settings::setModlistProfileNames(const QString &gameId, const QStringList &names)
{
    QSettings().setValue(gameKey(gameId, "profiles"), names);
}

QString Settings::activeModlistProfileName(const QString &gameId)
{
    return QSettings().value(gameKey(gameId, "active_profile")).toString();
}

void Settings::setActiveModlistProfileName(const QString &gameId, const QString &name)
{
    QSettings().setValue(gameKey(gameId, "active_profile"), name);
}

QString Settings::modlistProfileModsDir(const QString &gameId, const QString &profile)
{
    return QSettings().value(modlistKey(gameId, profile, "mods_dir")).toString();
}

void Settings::setModlistProfileModsDir(const QString &gameId, const QString &profile, const QString &dir)
{
    QSettings().setValue(modlistKey(gameId, profile, "mods_dir"), dir);
}

QString Settings::modlistFilename(const QString &gameId, const QString &profile)
{
    return QSettings().value(modlistKey(gameId, profile, "modlist_filename")).toString();
}

void Settings::setModlistFilename(const QString &gameId, const QString &profile, const QString &name)
{
    QSettings().setValue(modlistKey(gameId, profile, "modlist_filename"), name);
}

QString Settings::modlistTranslationLanguage(const QString &gameId, const QString &profile)
{
    return QSettings().value(modlistKey(gameId, profile, "translation_language")).toString();
}

void Settings::setModlistTranslationLanguage(const QString &gameId, const QString &profile,
                                             const QString &lang)
{
    QSettings().setValue(modlistKey(gameId, profile, "translation_language"), lang);
}

QString Settings::depGraphLayout(const QString &gameId, const QString &profile)
{
    return QSettings().value(modlistKey(gameId, profile, "dep_graph_layout")).toString();
}

void Settings::setDepGraphLayout(const QString &gameId, const QString &profile,
                                 const QString &json)
{
    QSettings().setValue(modlistKey(gameId, profile, "dep_graph_layout"), json);
}

QString Settings::loadOrderFilename(const QString &gameId, const QString &profile)
{
    return QSettings().value(modlistKey(gameId, profile, "loadorder_filename")).toString();
}

void Settings::setLoadOrderFilename(const QString &gameId, const QString &profile, const QString &name)
{
    QSettings().setValue(modlistKey(gameId, profile, "loadorder_filename"), name);
}

void Settings::removeModlistProfileGroup(const QString &gameId, const QString &profile)
{
    // remove(prefix) drops the prefix plus every nested key.
    QSettings().remove(QStringLiteral("games/") + gameId
                       + QStringLiteral("/profile/") + profile);
}

// -- Legacy keys ---

QString Settings::legacyOpenmwPath()
{
    return QSettings().value(kLegacyOpenmwPath).toString();
}

QString Settings::legacyOpenmwLauncherPath()
{
    return QSettings().value(kLegacyOpenmwLauncherPath).toString();
}

QString Settings::legacyModsDir()
{
    return QSettings().value(kLegacyModsDir).toString();
}

// -- Window state ---

QByteArray Settings::windowGeometry()
{
    return QSettings().value(kWindowGeometry).toByteArray();
}

void Settings::setWindowGeometry(const QByteArray &geom)
{
    QSettings().setValue(kWindowGeometry, geom);
}

bool Settings::windowMaximized()
{
    return QSettings().value(kWindowMaximized, false).toBool();
}

void Settings::setWindowMaximized(bool maximized)
{
    QSettings().setValue(kWindowMaximized, maximized);
}

// -- UI ---

int Settings::uiZoomPt(int defaultPt)
{
    return QSettings().value(kUiZoomPt, defaultPt).toInt();
}

void Settings::setUiZoomPt(int pt)
{
    QSettings().setValue(kUiZoomPt, pt);
}

double Settings::uiScaleFactor()
{
    return QSettings().value(kUiScaleFactor, 1.0).toDouble();
}

void Settings::setUiScaleFactor(double factor)
{
    QSettings().setValue(kUiScaleFactor, factor);
}

QString Settings::translationLanguage()
{
    // No default on purpose: empty means "never asked", which the caller has
    // to tell apart from a real choice. Defaulting to English here would
    // reintroduce exactly the bug this setting exists to fix.
    return QSettings().value(kTranslationLanguage).toString();
}

void Settings::setTranslationLanguage(const QString &lang)
{
    QSettings().setValue(kTranslationLanguage, lang);
}

QDateTime Settings::translateBlockedAt()
{
    return QDateTime::fromString(
        QSettings().value(kTranslateBlockedAt).toString(), Qt::ISODate);
}

void Settings::setTranslateBlockedAt(const QDateTime &whenUtc)
{
    // ISO-8601 in UTC, the same shape the modlist writes its dates in. Storing
    // a QDateTime QVariant would leave QSettings to quote it into the INI its
    // own way; storing local time would let a DST shift move the deadline.
    QSettings().setValue(kTranslateBlockedAt,
                         whenUtc.toUTC().toString(Qt::ISODate));
}

QString Settings::translateProvider()
{
    const QString p = QSettings().value(kTranslateProvider).toString();
    // Anything unrecognised is Google: the value a hand-edited config most
    // plausibly meant, and the one that needs no server to exist.
    return p == QLatin1String("local") ? p : QStringLiteral("google");
}

void Settings::setTranslateProvider(const QString &provider)
{
    QSettings().setValue(kTranslateProvider, provider);
}

QString Settings::translateLocalEndpoint()
{
    const QString u = QSettings().value(kTranslateLocalUrl).toString().trimmed();
    return u.isEmpty() ? QStringLiteral("http://localhost:5000") : u;
}

void Settings::setTranslateLocalEndpoint(const QString &url)
{
    QSettings().setValue(kTranslateLocalUrl, url.trimmed());
}

QString Settings::translateLocalApiKey()
{
    return QSettings().value(kTranslateLocalApiKey).toString();
}

void Settings::setTranslateLocalApiKey(const QString &key)
{
    QSettings().setValue(kTranslateLocalApiKey, key);
}

bool Settings::translateWasBlocked()
{
    // toInt() rather than toBool(): the key used to hold a count and older
    // configs still do. Any count above zero means the same thing this flag
    // means, so they read correctly without a migration.
    return QSettings().value(kTranslateBlockStrikes, 0).toInt() > 0;
}

void Settings::setTranslateWasBlocked(bool blocked)
{
    QSettings().setValue(kTranslateBlockStrikes, blocked ? 1 : 0);
}

QString Settings::uiLanguage()
{
    return QSettings().value(kUiLanguage).toString();
}

void Settings::setUiLanguage(const QString &lang)
{
    QSettings().setValue(kUiLanguage, lang);
}

bool Settings::utilityExplainerSeen()
{
    return QSettings().value(kUiUtilityExplainer).toBool();
}

void Settings::setUtilityExplainerSeen(bool seen)
{
    QSettings().setValue(kUiUtilityExplainer, seen);
}

bool Settings::uiDarkMode()
{
    return QSettings().value(kUiDarkMode, false).toBool();
}

void Settings::setUiDarkMode(bool dark)
{
    QSettings().setValue(kUiDarkMode, dark);
}

bool Settings::conflictNoticesVisible()
{
    return QSettings().value(kUiConflictNotices, true).toBool();
}

void Settings::setConflictNoticesVisible(bool visible)
{
    QSettings().setValue(kUiConflictNotices, visible);
}

bool Settings::translationToolsVisible()
{
    return QSettings().value(kUiTranslationTools, true).toBool();
}

void Settings::setTranslationToolsVisible(bool visible)
{
    QSettings().setValue(kUiTranslationTools, visible);
}

bool Settings::watchDownloads()
{
    return QSettings().value(kDownloadsWatch, true).toBool();
}

void Settings::setWatchDownloads(bool on)
{
    QSettings().setValue(kDownloadsWatch, on);
}

bool Settings::colVisible(const QString &col, bool defaultVisible)
{
    return QSettings().value(colVisKey(col), defaultVisible).toBool();
}

void Settings::setColVisible(const QString &col, bool visible)
{
    QSettings().setValue(colVisKey(col), visible);
}

int Settings::colWidth(const QString &col, const QString &stateSuffix, int defaultPx)
{
    return QSettings().value(colWidthKey(col, stateSuffix), defaultPx).toInt();
}

void Settings::setColWidth(const QString &col, const QString &stateSuffix, int px)
{
    QSettings().setValue(colWidthKey(col, stateSuffix), px);
}

// -- Misc single-purpose flags ---

bool Settings::lootBannerDisabled()
{
    return QSettings().value(kLootBannerDisabled, false).toBool();
}

void Settings::setLootBannerDisabled(bool disabled)
{
    QSettings().setValue(kLootBannerDisabled, disabled);
}

bool Settings::groundcoverNeverAsk()
{
    return QSettings().value(kGroundcoverNeverAsk, false).toBool();
}

void Settings::setGroundcoverNeverAsk(bool never)
{
    QSettings().setValue(kGroundcoverNeverAsk, never);
}

bool Settings::gtavLooseOverrideProven()
{
    return QSettings().value(kGtavLooseOverrideProven, false).toBool();
}

void Settings::setGtavLooseOverrideProven(bool proven)
{
    QSettings().setValue(kGtavLooseOverrideProven, proven);
}

QString Settings::umoLastModlist()
{
    return QSettings().value(kUmoLastModlist).toString();
}

void Settings::setUmoLastModlist(const QString &name)
{
    QSettings().setValue(kUmoLastModlist, name);
}

QString Settings::backupMirrorNoticeShownFor()
{
    return QSettings().value(kBackupMirrorNotice).toString();
}

void Settings::setBackupMirrorNoticeShownFor(const QString &mirrorDir)
{
    QSettings().setValue(kBackupMirrorNotice, mirrorDir);
}

bool Settings::queueVisible(bool defaultVisible)
{
    return QSettings().value(kQueueVisible, defaultVisible).toBool();
}

void Settings::setQueueVisible(bool visible)
{
    QSettings().setValue(kQueueVisible, visible);
}

bool Settings::toolbarActionVisible(const QString &actionId, bool defaultVisible)
{
    return QSettings().value(toolbarKey(actionId), defaultVisible).toBool();
}

void Settings::setToolbarActionVisible(const QString &actionId, bool visible)
{
    QSettings().setValue(toolbarKey(actionId), visible);
}

QStringList Settings::hiddenSeparatorPresets()
{
    return QSettings().value(kSeparatorsHidden).toStringList();
}

void Settings::setHiddenSeparatorPresets(const QStringList &keys)
{
    QSettings().setValue(kSeparatorsHidden, keys);
}

bool Settings::skipRebootCheck()
{
    return QSettings().value(kLaunchSkipReboot, false).toBool();
}

void Settings::setSkipRebootCheck(bool skip)
{
    QSettings().setValue(kLaunchSkipReboot, skip);
}

bool Settings::vramCheckEnabled()
{
    return QSettings().value(kLaunchVramCheck, true).toBool();
}

void Settings::setVramCheckEnabled(bool on)
{
    QSettings().setValue(kLaunchVramCheck, on);
}

QStringList Settings::declinedPatches()
{
    return QSettings().value(kPatchesDeclined).toStringList();
}

void Settings::setDeclinedPatches(const QStringList &keys)
{
    QSettings().setValue(kPatchesDeclined, keys);
}

QStringList Settings::contentPlugins()
{
    return QSettings().value(kContentPlugins).toStringList();
}

void Settings::setContentPlugins(const QStringList &names)
{
    if (names.isEmpty())
        QSettings().remove(kContentPlugins);
    else
        QSettings().setValue(kContentPlugins, names);
}

QStringList Settings::groundcoverApproved()
{
    return QSettings().value(kGroundcoverApproved).toStringList();
}

void Settings::setGroundcoverApproved(const QStringList &keys)
{
    QSettings().setValue(kGroundcoverApproved, keys);
}

bool Settings::wizardCompleted()
{
    return QSettings().value(kWizardCompleted, false).toBool();
}

void Settings::setWizardCompleted(bool completed)
{
    QSettings().setValue(kWizardCompleted, completed);
}

bool Settings::skipDesktopCheck()
{
    return QSettings().value(kSkipDesktopCheck, false).toBool();
}

bool Settings::registerNxmHandler()
{
    return QSettings().value(kRegisterNxmHandler, true).toBool();
}

void Settings::setRegisterNxmHandler(bool on)
{
    QSettings().setValue(kRegisterNxmHandler, on);
}

void Settings::setSkipDesktopCheck(bool skip)
{
    QSettings().setValue(kSkipDesktopCheck, skip);
}

bool Settings::skipExtractorCheck()
{
    return QSettings().value(kExtractorCheckSkip, false).toBool();
}

void Settings::setSkipExtractorCheck(bool skip)
{
    QSettings().setValue(kExtractorCheckSkip, skip);
}

QString Settings::nexusApiKey()
{
    return QSettings().value(kNexusApiKey).toString();
}

void Settings::setNexusApiKey(const QString &key)
{
    QSettings().setValue(kNexusApiKey, key);
}

void Settings::removeNexusApiKey()
{
    QSettings().remove(kNexusApiKey);
}

// -- Forbidden mods (legacy migration) ---

int Settings::forbiddenCount()
{
    return QSettings().value(kForbiddenCount, 0).toInt();
}

QString Settings::forbiddenName(int idx)
{
    return QSettings().value(QStringLiteral("forbidden/%1/name").arg(idx)).toString();
}

QString Settings::forbiddenUrl(int idx)
{
    return QSettings().value(QStringLiteral("forbidden/%1/url").arg(idx)).toString();
}

QString Settings::forbiddenAnnotation(int idx)
{
    return QSettings().value(QStringLiteral("forbidden/%1/annotation").arg(idx)).toString();
}

bool Settings::forbiddenSeededV1()
{
    return QSettings().value(kForbiddenSeededV1, false).toBool();
}

void Settings::setForbiddenSeededV1(bool seeded)
{
    QSettings().setValue(kForbiddenSeededV1, seeded);
}
