#ifndef RESHADE_CHECK_H
#define RESHADE_CHECK_H

// reshade_check - a mod that is ReShade configuration, and whether ReShade is
// there to read it.
//
// Some mods are not files the engine loads. A ReShade preset is a few lines
// of ini that an add-on reads at startup, and the add-on only exists if the
// user installed ReShade themselves - it is a Windows installer that writes a
// proxy dll beside the game's program, and no mod manager can do it for them.
//
// Avowed's nude mods are the case this was written for (2026-12-29): the
// whole download is `AvowedNude.txt` and `ShaderToggler.ini`, the app placed
// both and said it was done, and nothing happened, because there was no
// ReShade in the game folder to read the second one. A row that reads
// "installed" over a mod that cannot possibly do anything is the kind of
// quiet wrong answer this app is supposed to not give.
//
// Two questions, both answered off the filesystem and nothing else:
// what ReShade files a mod ships, and whether that game has ReShade at all.
//
// Qt Core only.

#include <QString>
#include <QStringList>

namespace reshade_check {

// The ReShade files `modPath` holds, sorted, named without their folder.
// Empty for a mod that has none, which is nearly all of them.
QStringList configFilesIn(const QString &modPath);

// Does this mod consist of NOTHING but ReShade configuration? A mod that
// also ships a .pak is a pak mod that happens to include a preset, and it
// does its job whether ReShade is installed or not; only a mod with nothing
// else in it is inert without the tool.
bool isOnlyConfig(const QString &modPath);

// Is ReShade installed in the folder holding the game's program?
//
// Generous on purpose. It answers yes to ReShade's own files and also to the
// proxy dll names it installs itself as - dxgi, d3d11, d3d12 and the rest -
// which plenty of other wrappers use too. A false "ReShade is there" costs a
// warning nobody needed; a false "it is missing" is the app telling you
// something untrue about your own install, and that is the worse of the two.
bool installedIn(const QString &exeDir);

// What the launch check found. `exeDir` is named in the warning, so the user
// is told where to install the thing rather than left to guess.
struct Findings {
    QString     exeDir;
    bool        present = false;   // installedIn(exeDir)
    // One per config-only mod, "Mod: ShaderToggler.ini". Built here rather
    // than from a translated template, as the other row lists in
    // launch_warnings are: a row is a mod and its files, and the sentence
    // that explains what that means is the section header's job.
    QStringList rows;
    bool        isEmpty() const { return rows.isEmpty() || present; }
};

} // namespace reshade_check

#endif // RESHADE_CHECK_H
