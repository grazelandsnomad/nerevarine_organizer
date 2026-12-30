#ifndef BSA_READER_H
#define BSA_READER_H

// .bsa table-of-contents readers. Pure parsers, no Qt widgets.
//
// Lets the File Conflict Inspector see BSA-packed assets next to loose files;
// without it a BSA retexture silently overrides a loose-file mod and the
// inspector cannot explain why. The translation check needs the same thing
// for a different reason: a localized plugin keeps its text in
// Strings/<base>_<language>.STRINGS, and when that table ships inside the
// mod's own archive, a check that reads only loose files calls a fully
// translated mod untranslated.
//
// Names only. Nothing here decompresses anything, because no caller wants
// the bytes - the question is always "which files does this archive
// provide", and the answer is in the table.
//
// Malformed input and formats not covered return an empty list rather than
// throwing, so a caller may always just ask.

#include <QString>
#include <QStringList>

namespace bsa {

// List file paths packed in a .bsa, whatever generation it is.
//
// Returns relative, forward-slash, lowercased paths - matching how the
// conflict inspector normalises loose-file paths. Empty means the file is
// not a BSA this reads, is malformed, or could not be opened.
//
// Covered, dispatched on the header:
//   TES3    Morrowind, version 0x100
//   TES4+   "BSA\0" versions 103 (Oblivion), 104 (Fallout 3, New Vegas,
//           Skyrim) and 105 (Skyrim Special Edition)
//
// NOT covered: Fallout 4's "BTDX" .ba2, which is a different container
// entirely. A .ba2 answers empty, as it always has.
//
// An archive that was packed without its file-name table - the format allows
// it, and nothing in the wild does it - answers empty too: the names are the
// only thing this reads, and there are none to read.
QStringList listBsaFiles(const QString &bsaPath);

// The TES3 reader on its own. listBsaFiles dispatches to it; kept public
// because the Morrowind side of the app asks specifically for Morrowind
// archives and a Skyrim BSA turning up there would be a bug worth seeing
// rather than quietly listing.
QStringList listTes3BsaFiles(const QString &bsaPath);

} // namespace bsa

#endif // BSA_READER_H
