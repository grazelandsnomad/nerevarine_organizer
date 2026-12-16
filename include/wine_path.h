#pragma once

// wine_path - a Linux path as a Windows program sees it under Wine or Proton.
//
// Every Proton prefix maps the whole Linux filesystem to the Z: drive, so the
// game's Data folder on /mnt/nvme_4TB is "Z:\mnt\nvme_4TB\..." to TexGen,
// DynDOLOD and xEdit, and that is the spelling their -d: and -o: switches want.
// Nothing inside drive_c would do: the tools have to read the real Data/ and
// write into the real mod library, both outside the prefix.
//
// Two things were learned the hard way on 2026-12-16 and are pinned here:
//
//   - A directory handed to an xEdit-family switch NEEDS its trailing
//     backslash. "-B:Z:\tmp\xedit_bak" made xEdit write
//     "Z:\tmp\xedit_bakccbgssse016-umbra.esm.backup..." and then fail with
//     "Could not rename": it concatenates, it does not join. So toWindows()
//     has an explicit trailingBackslash argument and dirSwitch() always sets
//     it.
//   - No quoting is done here, and none should be. Wine builds the Windows
//     command line from argv itself; an argument with a space gets quoted,
//     and because a backslash before the closing quote would escape it, Wine
//     doubles it. xEdit's ParamStr keeps both, so the tool logs
//     "Data Path: Z:\...\Skyrim Special Edition\Data\\" - and works. Any
//     quoting added here would be quoted again.
//
// Pure: strings in, strings out, no filesystem.

#include <QString>

namespace wine_path {

// "/mnt/x/Skyrim Special Edition/Data" -> "Z:\mnt\x\Skyrim Special Edition\Data\"
// when trailingBackslash, without the last backslash otherwise. "//" and "."
// segments are collapsed first. A relative or empty path gives an empty
// string: there is no Windows spelling for "somewhere under the current dir".
QString toWindows(const QString &linuxPath, bool trailingBackslash);

// "-o" + a directory -> "-o:Z:\...\", the shape every xEdit-family directory
// switch takes (-d:, -o:, -B:, -C:). Empty when the directory is.
QString dirSwitch(const QString &switchName, const QString &linuxDir);

// The way back, for paths read out of a tool's log:
// "Z:\mnt\x\DynDOLOD_Output\DynDOLOD.esm" -> "/mnt/x/DynDOLOD_Output/DynDOLOD.esm".
// Only Z: is the Linux root; any other drive letter or a relative path gives
// an empty string.
QString toLinux(const QString &windowsPath);

} // namespace wine_path
