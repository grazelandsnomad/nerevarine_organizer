#pragma once

// fear_archcfg - register deployed archives in a F.E.A.R. Default.archcfg.
//
// Monolith's Lithtech Jupiter EX (F.E.A.R., its two expansions, F.E.A.R. 2)
// opens only the archives named in a plain text list beside the exe, one per
// line. A mod ships an .Arch00 (F.E.A.R. 1) or .Arch01 (F.E.A.R. 2); placed
// in the game folder and NOT listed, the engine never opens it, and the mod
// looks installed while doing nothing. So the deploy appends what it placed.
//
// -- The format, read off the installed games rather than described ----
//
// Four real files, four shapes. All CRLF; "later lines win" throughout,
// visible from where every patch sits relative to what it patches:
//
//   FEAR2/default.archcfg          Game first, then Layer17..Layer01, then
//                                  the v101/v102/v103 patches and the DLCs.
//                                  33 lines, trailing newline.
//   FEAR/Default.archcfg           36 archives, no Game line, no comments,
//                                  NO trailing newline.
//   FEARXP/Default.archcfg         "; ORIGINAL FEAR ARCHIVES", ../FEAR*.Arch00
//                                  reaching into the parent, a blank line,
//                                  "; FEAR XP ARCHIVES", its own archives,
//                                  then Game LAST.
//   FEARXP2/Default.archcfg        same shape, 7 lines.
//
// "Game" names the loose-files folder. F.E.A.R. 1 puts it last so loose
// files override every archive; F.E.A.R. 2 ships Game/ as ordinary vanilla
// content and puts it first. The modding guides say "add your line at the
// end", which for the expansions would demote the game's own override folder
// below a mod archive. This inserts new archives BEFORE a trailing Game line
// instead, and appends otherwise - a judgement, not a fact from disk, and
// the conservative one.
//
// Comments, blank lines and ../ entries are preserved byte for byte. The
// name match is case-insensitive because the game runs under Wine on a
// case-insensitive view: FEARXP2's config lists FEARM_XP.Arch00 and the file
// on disk is FEARM_XP.arch00.
//
// Pure text transform, like bethesda_archives::configureArchives, so it is
// tested against the real files without a game present.

#include <QString>
#include <QStringList>

namespace fear_archcfg {

// `text` with each of `archives` listed exactly once and none of `remove`.
// Entries already present (case-insensitively, by file name) are left where
// they are; new ones go before a trailing "Game" line, else at the end.
// `remove` is what an earlier deploy listed and this one no longer places:
// left in, the engine would try to open an archive that is gone. The caller
// names a line for removal only when nothing is on disk behind it, which is
// what keeps a vanilla archive a mod had replaced, and the backup put back,
// off the list of things to drop. Nothing to add or drop returns `text`
// byte for byte; otherwise the output is CRLF-terminated on every line,
// including a last line that had none.
//
// Empty or whitespace-only `text` is returned UNCHANGED: a game folder with
// no archcfg means the wrong folder was resolved, and writing a list holding
// only the mod's archive would unload every one of the game's own.
QString configure(const QString &text, const QStringList &archives,
                  const QStringList &remove = {});

// The archive names the list carries, in order, with comments, blank lines
// and the Game entry left out. "../FEAR.Arch00" is reported as written.
QStringList entries(const QString &text);

} // namespace fear_archcfg
