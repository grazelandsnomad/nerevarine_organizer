#include "reshade_check.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>

namespace reshade_check {
namespace {

// What a mod ships when it is a preset rather than content. Whole names, not
// extensions: a bare ".ini" would claim every config file in every mod.
const QStringList kConfigNames = {
    QStringLiteral("ShaderToggler.ini"),
    QStringLiteral("ReShade.ini"),
    QStringLiteral("ReShadePreset.ini"),
};
// Add-on binaries, which are a suffix rather than a name.
const QStringList kConfigExts = {
    QStringLiteral(".addon64"),
    QStringLiteral(".addon"),
};

// What the engine loads. A mod holding any of these is doing something
// whether or not ReShade exists.
const QStringList kContentExts = {
    QStringLiteral(".pak"),  QStringLiteral(".ucas"), QStringLiteral(".utoc"),
    QStringLiteral(".esp"),  QStringLiteral(".esm"),  QStringLiteral(".esl"),
    QStringLiteral(".bsa"),  QStringLiteral(".ba2"),  QStringLiteral(".archive"),
    QStringLiteral(".dll"),  QStringLiteral(".lua"),
};

bool matches(const QString &name, const QStringList &names, const QStringList &exts)
{
    for (const QString &n : names)
        if (name.compare(n, Qt::CaseInsensitive) == 0) return true;
    for (const QString &e : exts)
        if (name.endsWith(e, Qt::CaseInsensitive)) return true;
    return false;
}

} // namespace

QStringList configFilesIn(const QString &modPath)
{
    QStringList out;
    if (modPath.isEmpty() || !QFileInfo(modPath).isDir()) return out;
    QDirIterator it(modPath, QDir::Files | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString name = QFileInfo(it.next()).fileName();
        if (matches(name, kConfigNames, kConfigExts)) out << name;
    }
    out.sort();
    out.removeDuplicates();
    return out;
}

bool isOnlyConfig(const QString &modPath)
{
    if (configFilesIn(modPath).isEmpty()) return false;
    QDirIterator it(modPath, QDir::Files | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString name = QFileInfo(it.next()).fileName();
        if (matches(name, {}, kContentExts)) return false;
    }
    return true;
}

bool installedIn(const QString &exeDir)
{
    if (exeDir.isEmpty()) return false;
    const QDir dir(exeDir);
    if (!dir.exists()) return false;

    // ReShade's own, and the add-on folder it keeps beside them.
    for (const char *name : {"ReShade.ini", "ReShade64.dll", "ReShade32.dll",
                             "ReShade64.json", "ReShadePreset.ini"})
        if (dir.exists(QLatin1String(name))) return true;
    for (const char *folder : {"reshade-shaders", "reshade-addons",
                               "reshade-presets"})
        if (QFileInfo(dir.filePath(QLatin1String(folder))).isDir()) return true;

    // The names it installs itself under, when the user let the installer
    // pick the graphics API. Shared with other wrappers, which is why a hit
    // here only ever silences a warning - see the header.
    for (const char *name : {"dxgi.dll", "d3d12.dll", "d3d11.dll", "d3d9.dll",
                             "opengl32.dll", "winmm.dll", "dinput8.dll"})
        if (dir.exists(QLatin1String(name))) return true;

    // An add-on with no ReShade to load it cannot happen in practice, and if
    // it does the user plainly has one in hand.
    const QStringList addons = dir.entryList({"*.addon64", "*.addon"}, QDir::Files);
    return !addons.isEmpty();
}

} // namespace reshade_check
