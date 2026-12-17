#ifndef MODROLES_H
#define MODROLES_H

#include <Qt>
#include <QLatin1String>

// The value ModRole::TranslationOf carries to mean "not a translation of
// anything" - see that role for why it is a sentinel and not a new field.
inline constexpr QLatin1String kNotATranslation("-");

namespace ModRole {
    constexpr int ItemType      = Qt::UserRole + 1;  // "mod" or "separator"
    constexpr int BgColor       = Qt::UserRole + 2;
    constexpr int FgColor       = Qt::UserRole + 3;
    constexpr int NexusId       = Qt::UserRole + 4;
    constexpr int ModPath       = Qt::UserRole + 5;
    constexpr int CustomName    = Qt::UserRole + 6;  // user-defined display name
    constexpr int Annotation    = Qt::UserRole + 7;  // personal note
    constexpr int NexusUrl      = Qt::UserRole + 8;  // Nexus mod page URL
    constexpr int InstallStatus = Qt::UserRole + 9;  // 0=not installed, 1=installed, 2=installing
    constexpr int DateAdded        = Qt::UserRole + 10; // QDateTime when the mod was added
    constexpr int DownloadProgress  = Qt::UserRole + 11; // int 0-100 while downloading, -1 while extracting
    constexpr int UpdateAvailable   = Qt::UserRole + 12; // bool: true if a newer version exists on Nexus
    constexpr int Collapsed         = Qt::UserRole + 13; // bool: separator section is collapsed
    constexpr int HasConflict       = Qt::UserRole + 14; // bool: conflicts with ≥1 other enabled mod
    // UserRole + 15 was ConflictsWith - one undirected list, replaced by the
    // ConflictOverwrites / ConflictOverwrittenBy pair below.
    constexpr int HasMissingMaster  = Qt::UserRole + 16; // bool: ≥1 plugin in this mod has a missing master
    constexpr int MissingMasters    = Qt::UserRole + 17; // QStringList: "plugin.esp\tmaster1.esm\tmaster2.esm" per plugin
    // UserRole + 18 was Endorsement (endorse/abstain) - feature removed.
    constexpr int ActiveCount       = Qt::UserRole + 19; // separator only: active mods in this section
    constexpr int TotalCount        = Qt::UserRole + 20; // separator only: total mods in this section
    constexpr int ModSize           = Qt::UserRole + 21; // qint64: recursive size of the mod folder in bytes
    constexpr int NexusTitle        = Qt::UserRole + 22; // QString: human title from the Nexus mod page (name field)
    // Expected checksum/size of the in-flight download. Set when the file list
    // resolves, used by verification before extractAndAdd, cleared on success.
    constexpr int ExpectedMd5       = Qt::UserRole + 23; // QString lower-case hex
    constexpr int ExpectedSize      = Qt::UserRole + 24; // qint64 bytes (size_in_bytes from Nexus)
    // Archive kept on disk after the user CANCELLED an install, so installing
    // again reuses it instead of pulling the file down a second time. Set at
    // cancel, consulted before any download is started, cleared once the
    // archive is consumed or gone. Session-only on purpose: the filename
    // check in DownloadQueue::enqueueDownload catches the across-restart
    // case, so this need not be serialized.
    constexpr int PendingArchive    = Qt::UserRole + 54; // QString absolute path
    // The mod this row translates, as the user declared it (a mod path).
    // Persisted, and it OUTRANKS whatever the scan worked out - a person
    // saying so is better evidence than any heuristic, and it is how a wrong
    // guess gets corrected.
    //
    // One value in it is not a path: "-" means "this is NOT a translation of
    // anything", said by hand through the row menu. Before the names were
    // read, saying that only cleared the field, which was enough while
    // nothing but the scan ever filled it - the guess would now put the
    // caption straight back. A sentinel rather than a new persisted field
    // because this app has already destroyed a load order by adding one
    // whose default meant something, and a single character cannot collide
    // with a path.
    constexpr int TranslationOf     = Qt::UserRole + 55; // QString mod path, or "-"
    // Resolved for painting, not persisted: the partner's display name, and
    // whether THIS row is the translation (rather than the source).
    constexpr int TranslationPartner     = Qt::UserRole + 56; // QString
    constexpr int IsTranslationOfOther   = Qt::UserRole + 57; // bool
    // Resolved for painting, not persisted: true when this translation sits
    // ABOVE the mod it translates in canonical load order (so the source mod
    // overwrites it), plus the resolved partner path for the 1-click move fix.
    constexpr int TranslationAboveSource = Qt::UserRole + 72; // bool
    constexpr int TranslationPartnerPath = Qt::UserRole + 73; // QString
    // The Nexus FILE this row was installed from (not the mod: that is in
    // NexusUrl). Persisted. The page URL and a date cannot tell an archived
    // file from a current one - Tamriel Data (HD) 25.05 stayed "up to date"
    // for a month after its page archived it - so Check Updates asks Nexus
    // about this id. 0 = unknown: installed before it was recorded, from a
    // local archive, or merged from several files.
    constexpr int NexusFileId          = Qt::UserRole + 58; // qint64
    // Check Updates' verdict on that file, for painting; not persisted.
    // Non-empty = the file is superseded, and the text says by what.
    constexpr int FileSuperseded       = Qt::UserRole + 59; // QString
    // The file an install in flight is fetching. Moved to NexusFileId only
    // when the install lands, so a cancelled or failed one leaves the row's
    // record alone; cleared with the other install transients. A Merge never
    // sets it: the row still holds the file it was installed from.
    constexpr int PendingFileId        = Qt::UserRole + 60; // qint64
    // Which file ExpectedMd5 / ExpectedSize / NexusFileName describe. They are
    // stashed by whoever last looked at the mod's file list (the picker, an
    // import, the nxm-time lookup), and a row keeps them until a verification
    // runs, so an update fetched by hand from the website could be checked
    // against the size of the file the app had picked instead (Faster
    // Decompression: "680227 bytes, but Nexus says 346773", every time).
    // Honoured only when it equals PendingFileId; see
    // placeholder_state::applicableExpectations.
    constexpr int ExpectedFileId       = Qt::UserRole + 62; // qint64
    // The row's identity for everything that answers later - a Nexus reply,
    // a download, a queued install. QUuid, minted on first use (mod_row::rowId)
    // and kept for the session; carried through undo snapshots, never written
    // to disk. Controllers hold this, never the item.
    constexpr int RowId                = Qt::UserRole + 63; // QUuid
    // An update whose download a free account has to fetch by hand: the API
    // refused the link, the row went back to installed, and the Nexus page
    // was opened. The nxm:// link that comes back is that update, so it
    // replaces the mod without asking "Already Installed". Session-only;
    // cleared with the other install transients.
    constexpr int AwaitingUpdateDownload = Qt::UserRole + 61; // bool
    // UpdateAvailable as found by a check run this session, and not yet
    // acted on: what the toolbar's Update All counts. Set with
    // UpdateAvailable when a check finds the update; cleared when the next
    // check starts and when an install starts on the row, so an update that
    // fails or is cancelled keeps its arrow but is not counted again. An
    // UpdateAvailable saved by an earlier session never has it. Session-only.
    constexpr int UpdateFoundThisSession = Qt::UserRole + 64; // bool
    // A Bethesda.net Creation row whose download the game has made: its files
    // sit in Data/ and the next Deploy or Start takes them over, so the row
    // reads "pending deployment" rather than "not installed". Set by the
    // Creations check, cleared when the row is adopted. Session-only.
    constexpr int CreationDownloaded = Qt::UserRole + 66; // bool
    // When an update without a picker found the installed file still the
    // newest on its page (file_status::updateTarget, AlreadyNewest). Check
    // Updates compares the page's date with the later of this and DateAdded,
    // so a page that changed without changing this file stops reading as an
    // update. Saved; invalid when never confirmed.
    constexpr int ConfirmedCurrentAt     = Qt::UserRole + 65; // QDateTime
    constexpr int DependsOn         = Qt::UserRole + 25; // QStringList of Nexus URLs this mod depends on
    constexpr int HighlightRole     = Qt::UserRole + 26; // int: 0=none, 1=dependency of selected, 2=uses selected
    constexpr int HasMissingDependency  = Qt::UserRole + 27; // bool: ≥1 DependsOn URL is missing/disabled/uninstalled
    constexpr int MissingDependencies   = Qt::UserRole + 28; // QStringList of human-readable labels for the tooltip
    constexpr int HasInListDependency   = Qt::UserRole + 29; // bool: DependsOn resolves to ≥1 other mod present in the list (drives the ↳ indent)
    constexpr int IsUtility             = Qt::UserRole + 30; // bool: user flagged this as a framework / library consumed by other mods (grey bg + gear glyph)
    constexpr int IsFavorite            = Qt::UserRole + 31; // bool: user marked this mod as a personal favourite (gold star)
    constexpr int FomodChoices          = Qt::UserRole + 32; // QString: serialized FOMOD choices ("si:gi:pi;..."), empty for non-FOMOD
    // Set when repairEmptyModPaths() rebinds a mod whose ModPath (from
    // modlist.txt) is absent here - e.g. synced modlist where each machine has
    // a different version folder for the same modId. Holds the original missing
    // path so saveModList() keeps writing it instead of the rebound sibling,
    // avoiding a ping-pong rewrite between machines sharing the modlist.
    // Cleared on any real (re)install via addModFromPath.
    constexpr int IntendedModPath       = Qt::UserRole + 33; // QString
    // Separator-only: true iff a mod in this section (to the next separator or
    // list end) has UpdateAvailable. Recomputed by updateSectionCounts();
    // ModListDelegate draws it as a small green arrow beside the collapse
    // toggle, on the separator's own colours. Clears once every pending update
    // in the section is installed or removed.
    constexpr int SepHasUpdate          = Qt::UserRole + 34; // bool
    // Separator-only: true iff a mod ANYWHERE in the list has an update
    // waiting or on its way. Written to every separator by
    // updateSectionCounts(); the delegate greys every separator while it is
    // set, so an update in a collapsed or far-away section cannot be missed,
    // and the colours come back when the last update lands. SepHasUpdate is
    // the arrow that says which section; this is the grey that says "not
    // done yet". Session-only.
    constexpr int SepAnyUpdate          = Qt::UserRole + 67; // bool
    // The Nexus file id a row was waiting for when its download link was
    // refused and the "Premium required" box sent the user to the website
    // (beside AwaitingUpdateDownload). handleNxmUrl matches the link that
    // comes back by THIS, not by page: a page with a main and an optional
    // file has two waiting rows, and matching by page alone put Tamriel
    // Rebuilt's music file into the main row. Session-only.
    constexpr int AwaitingFileId        = Qt::UserRole + 68; // qint64
    // An update this session found that has already been turned down once: a
    // file picker closed without choosing, a batch row the auto-pick could not
    // answer for, a download that failed. The arrow stays (UpdateAvailable) so
    // the row can still be updated by hand, but the toolbar stops counting it.
    //
    // Without this the toolbar's count went to zero the moment an update was
    // attempted, so the button turned back into "Check Updates" - and the
    // obvious next click ran a fresh scan of every installed mod instead of
    // retrying. Repeat that and Nexus rate-limits you. An outcome that cannot
    // change on its own must not leave the button inviting a rescan.
    //
    // Cleared by the next check and by an install landing. Session-only.
    constexpr int UpdateDeferred        = Qt::UserRole + 69; // bool
    // When this row's Nexus page was last read for an update, successfully.
    // A check skips a row stamped inside update_budget::kRecheckWindowSecs and
    // reuses what it already knows, because a check is one request per mod and
    // clicking it twice used to mean asking Nexus about 409 mods twice.
    //
    // Written only on a reply that parsed: a network error or a refusal must
    // never read as "asked and answered", or it would hide a real update until
    // the window passed. Distinct from ConfirmedCurrentAt, which means the
    // installed FILE was checked and is newest; this means the PAGE was read.
    // Persisted as "checked_at", invalid == never asked.
    constexpr int LastCheckedAt         = Qt::UserRole + 70; // QDateTime
    // The subset of DependsOn that is optional - see ModEntry::optionalDeps.
    // Absent means every requirement is hard, which is what every file
    // written before this existed meant.
    constexpr int OptionalDeps          = Qt::UserRole + 71; // QStringList of Nexus URLs
    constexpr int VideoUrl              = Qt::UserRole + 35; // QString: YouTube video URL
    constexpr int SourceUrl             = Qt::UserRole + 36; // QString: non-Nexus download page (GitHub, etc.)
    // Set by handleNxmUrl when an installed row is reused as the placeholder
    // for a re-install/update. Holds the previous ModPath so addModFromPath can
    // remove the stale folder after the new install lands (sibling-prefix dedup
    // misses when version-archive folder names diverge). Cleared once consumed.
    constexpr int PrevModPath           = Qt::UserRole + 37; // QString
    // Stable per-install id from prepareItemForInstall(). Travels through
    // InstallController's verify/extract signals so the GUI looks the
    // placeholder up by token instead of dereferencing a QListWidgetItem*
    // across queued connections; lets a different-profile completion route
    // through saveModListFor. Persisted so an in-flight install survives a
    // restart and re-matches after relaunch.
    constexpr int InstallToken          = Qt::UserRole + 38; // QUuid
    // Set by handleNxmUrl when the user picks "Merge into existing". Holds the
    // existing mod folder the new files overlay onto (last-writer-wins) rather
    // than replacing it or landing separately - the MO2-style merge for
    // optionals that override a main download (e.g. OAAB Data). Consumed by
    // prepareMerge() after extract; transient, never persisted.
    constexpr int MergeTargetPath       = Qt::UserRole + 39; // QString
    // ";"-joined BAIN package names ticked at install (like FomodChoices).
    // Lets a re-install pre-tick the same packages instead of all, and copies
    // when a mod is shared into another profile. Empty for non-BAIN mods.
    constexpr int BainChoices           = Qt::UserRole + 40; // QString
    // Authoritative archive filename from the Nexus files.json "name" (e.g.
    // "Mod Name-1234-1-0-1700000000.7z"). Set when the file metadata resolves;
    // consumed at the verify->extract handoff to rename a bare, extensionless
    // CDN download so the mod folder gets a real, stable name. Transient - not
    // persisted; cleared once consumed or on verify failure.
    constexpr int NexusFileName         = Qt::UserRole + 41; // QString
    // Transient: the row's canonical (saved) position 0..n-1, stamped on every
    // row when a temporary view sort begins (Sort by Size / Date). Lets the
    // persistence walks emit the real saved order while the display is sorted.
    // Invalid/unset on rows that were never stamped (added mid-sort) and cleared
    // when the view sort is reset or a deliberate reorder commits. Never
    // serialized.
    constexpr int SortAnchor            = Qt::UserRole + 42; // qint64
    // Directed file conflicts, both "DisplayName\tfile1\tfile2\t..." per entry
    // (see conflict_direction). Overwrites = mods this one shadows because it
    // sits lower in the load order; OverwrittenBy = the mods below that shadow
    // it. A mod commonly has both. Recomputed by the debounced scan, never
    // serialized.
    constexpr int ConflictOverwrites    = Qt::UserRole + 43; // QStringList
    constexpr int ConflictOverwrittenBy = Qt::UserRole + 44; // QStringList
    // Transient, set on every row while another row is selected, so the list
    // shows that row's conflict partners in place:
    //   1 = the selected mod overwrites this row (this row loses)
    //   2 = this row overwrites the selected mod (this row wins)
    constexpr int ConflictHighlight     = Qt::UserRole + 45; // int
    // Mods whose PLUGINS rewrite the same records as this one's, as
    // "DisplayName\t<shared count>\tplugin.esm..." per entry. A different kind
    // of collision from the two above: the mods share no file (a translation
    // ships its own filename), so only the record contents give it away, and it
    // is the PLUGIN load order that settles it rather than this list's order.
    constexpr int ConflictSameRecords   = Qt::UserRole + 46; // QStringList
    // Translation coverage, from the on-demand scan behind the toolbar toggle
    // (see plugin_strings + LoadOrderController::scanTranslations).
    //   0 = nothing to translate, or a translation covers it
    //   1 = carries player-visible text and nothing in the list translates it
    //   2 = a translation exists but leaves a lot of the text unchanged
    constexpr int TranslationState      = Qt::UserRole + 47; // int
    // Tab-packed detail for the tooltip, same convention as the conflict
    // lists: "partnerName\t<translatable>\t<identical>\t<common>", then the
    // plugin names, then a blank field, then sample untranslated strings.
    constexpr int TranslationDetail     = Qt::UserRole + 48; // QStringList
    // bool: this mod was BUILT here, by the translate editor, rather than
    // downloaded. Gates the "package as archive" action, which exists to help
    // publish your own work and has no business appearing on someone else's
    // mod. Persisted, so it survives a restart.
    constexpr int IsGeneratedTranslation = Qt::UserRole + 49; // bool
    // bool: already told the user this download is for the other Skyrim
    // runtime. Session-only (not persisted): the warning is about one
    // download, not a property of the mod.
    constexpr int RuntimeMismatchWarned = Qt::UserRole + 50; // bool
    // Set by refreshScriptExtenderFlags(): this mod deploys a script-extender
    // DLL that was built before the game version now installed, so the game
    // stops at startup until it is rebuilt. Session only, never persisted -
    // it is a fact about the game on disk right now, not about the mod, and a
    // stale copy of it would outlive the game update that caused it.
    constexpr int ScriptExtenderStale   = Qt::UserRole + 51; // bool
    // The tooltip line behind that flag: which DLL, when it was built, and
    // the runtime it declares.
    constexpr int ScriptExtenderDetail  = Qt::UserRole + 52; // QString

    // How many strings of this mod already have an answer saved in its
    // translation-progress file, 0 for none. Orthogonal to TranslationState:
    // a mod can be untranslated AND half-done, and those are different things
    // to be told - "nobody has translated this" versus "I am partway through
    // translating it myself".
    constexpr int TranslationInProgress = Qt::UserRole + 53; // int: answers saved
}

namespace ItemType {
    constexpr auto Mod       = "mod";
    constexpr auto Separator = "separator";
}

// What ModRole::InstallStatus holds. The role stores the int (so does the
// modlist file); mod_row.h reads and writes it as this.
enum class InstallStatus {
    NotInstalled = 0,
    Installed    = 1,
    Installing   = 2,   // a download, verify or extract is under way
};

// Default column widths (used as initial values and minimums)
namespace ColWidth {
    constexpr int Status       = 110;
    constexpr int DateAdded    = 120;
    constexpr int RelativeTime = 115;
    constexpr int Annotation   = 250;
    constexpr int Size         = 90;
    constexpr int VideoReview  = 90;   // icon-only cells, but header reads "Video review"
    constexpr int Min          = 40;   // minimum allowed width when resizing
    constexpr int NameMin      = 120;  // minimum width reserved for the mod-name column
}

// Which right-side columns are currently visible + their runtime pixel widths
struct ColVisibility {
    bool status      = true;
    bool date        = true;
    bool relTime     = true;
    bool annot       = true;
    bool size        = true;
    bool videoReview = true;
    // Runtime widths - persisted in QSettings, resizable by the user
    int wStatus      = ColWidth::Status;
    int wDate        = ColWidth::DateAdded;
    int wRelTime     = ColWidth::RelativeTime;
    int wAnnot       = ColWidth::Annotation;
    int wSize        = ColWidth::Size;
    int wVideoReview = ColWidth::VideoReview;
};

#endif // MODROLES_H
