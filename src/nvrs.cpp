#include "nvrs.h"
#include "forbidden_mods.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QStandardPaths>

#include <algorithm>

namespace nvrs {
namespace {

const QString kGameId = QStringLiteral("falloutnewvegasnvrs");

// The three reasons an entry can be on the seed, each said once.
const char *const kBuiltIn =
    "Built into nv-rs: xNVSE, JIP LN, JohnnyGuitar and UIO are part of the engine. "
    "The DLL this mod installs cannot load there and is not needed.";
const char *const kDllPlugin =
    "NVSE DLL plugin: nv-rs is a Rust program and never loads an x86 DLL, so this "
    "has nothing to run it. Its fixes and functions are simply absent under nv-rs.";
const char *const kExePatch =
    "Patches FalloutNV.exe, which nv-rs never runs (it reads only the exe's version). "
    "Nothing to patch, and a rewritten exe risks nv-rs's 1.4.0.525 check.";

ForbiddenMod entry(const char *name, int modId, const char *why)
{
    return {QString::fromUtf8(name),
            QStringLiteral("https://www.nexusmods.com/newvegas/mods/%1").arg(modId),
            QString::fromUtf8(why)};
}

bool isNvViewer(const QFileInfo &fi)
{
    return fi.fileName().compare(QStringLiteral("nv-viewer"), Qt::CaseInsensitive) == 0;
}

} // namespace

QString gameId() { return kGameId; }

QString ownDir()
{
    // QStandardPaths applies the XDG rule the program applies: a set, absolute
    // XDG_DATA_HOME, else ~/.local/share.
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
         + QStringLiteral("/nv-rs");
}

QString managerIniDir()
{
    return ownDir() + QStringLiteral("/manager/Documents/My Games/FalloutNV");
}

QString findProgram(const QString &stored)
{
    if (!stored.isEmpty() && QFileInfo::exists(stored)) return stored;
    const QString home = QDir::homePath();
    for (const QString &c : {home + QStringLiteral("/.local/bin/fnv-rs"),
                             home + QStringLiteral("/.local/bin/nv-rs")})
        if (QFileInfo::exists(c)) return c;
    for (const char *name : {"nv-rs", "fnv-rs"}) {
        const QString p = QStandardPaths::findExecutable(QString::fromLatin1(name));
        if (!p.isEmpty()) return p;
    }
    return {};
}

bool installed()
{
    return QDir(ownDir()).exists() || !findProgram(QString()).isEmpty();
}

QString playShFor(const QString &chosen)
{
    if (chosen.isEmpty()) return {};
    const QFileInfo fi(chosen);
    if (!isNvViewer(fi)) return fi.absoluteFilePath();
    const QDir bin = fi.absoluteDir();
    for (const char *rel : {"../play.sh", "../../distribution/unix/play.sh"}) {
        const QString p = QDir::cleanPath(bin.filePath(QString::fromLatin1(rel)));
        if (QFileInfo::exists(p)) return p;
    }
    return {};
}

Command commandFor(const QString &chosen)
{
    Command c;
    c.program = playShFor(chosen);
    if (c.program.isEmpty()) return c;
    c.args       = {QStringLiteral("--mod-manager")};
    c.workingDir = QFileInfo(c.program).absolutePath();
    if (isNvViewer(QFileInfo(chosen)))
        c.env.append({QStringLiteral("NV_RS_PROGRAM"), QFileInfo(chosen).absoluteFilePath()});
    if (!qEnvironmentVariableIsSet("NV_D3D9"))
        c.env.append({QStringLiteral("NV_D3D9"), QStringLiteral("wgpu")});
    return c;
}

QStringList dllPayload(const QString &modDir)
{
    QStringList out;
    if (modDir.isEmpty() || !QFileInfo(modDir).isDir()) return out;
    const QDir root(modDir);
    QDirIterator it(modDir, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        const bool dll =
            fi.suffix().compare(QStringLiteral("dll"), Qt::CaseInsensitive) == 0;
        const bool loader =
            fi.fileName().compare(QStringLiteral("nvse_loader.exe"), Qt::CaseInsensitive) == 0;
        if (dll || loader) out << root.relativeFilePath(fi.absoluteFilePath());
    }
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    return out;
}

QString ackEntry(const QString &modDir, const QStringList &dlls)
{
    return QDir::cleanPath(modDir) + QLatin1Char('\t') + dlls.join(QLatin1Char('|'));
}

bool isAcknowledged(const QStringList &entries, const QString &modDir, const QStringList &dlls)
{
    return entries.contains(ackEntry(modDir, dlls));
}

QStringList acknowledge(QStringList entries, const QString &modDir, const QStringList &dlls)
{
    const QString prefix = QDir::cleanPath(modDir) + QLatin1Char('\t');
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [&prefix](const QString &e) { return e.startsWith(prefix); }),
                  entries.end());
    entries.append(ackEntry(modDir, dlls));
    return entries;
}

QStringList pruneAcknowledged(QStringList entries)
{
    entries.erase(std::remove_if(entries.begin(), entries.end(), [](const QString &e) {
                      const QString dir = e.section(QLatin1Char('\t'), 0, 0);
                      return dir.isEmpty() || !QFileInfo(dir).isDir();
                  }),
                  entries.end());
    return entries;
}

QList<ForbiddenMod> forbiddenSeed()
{
    return {
        // Built in.
        entry("New Vegas Script Extender (xNVSE)",   67883, kBuiltIn),
        entry("JIP LN NVSE Plugin",                  58277, kBuiltIn),
        entry("JohnnyGuitar NVSE",                   66927, kBuiltIn),
        entry("UIO - User Interface Organizer",      57174, kBuiltIn),
        // NVSE DLL plugins.
        entry("NVTF - New Vegas Tick Fix",           66537, kDllPlugin),
        entry("New Vegas Heap Replacer",             69779, kDllPlugin),
        entry("lStewieAl's Tweaks and Engine Fixes", 66347, kDllPlugin),
        entry("NVAC - New Vegas Anti Crash",         53635, kDllPlugin),
        entry("kNVSE Animation Plugin",              71336, kDllPlugin),
        entry("ShowOff xNVSE Plugin",                72541, kDllPlugin),
        entry("Improved Console (NVSE)",             70801, kDllPlugin),
        entry("Console Paste Support",               65906, kDllPlugin),
        entry("Crash Logger",                        82540, kDllPlugin),
        entry("JIP PP LN",                           88687, kDllPlugin),
        entry("AnhNVSE",                             74012, kDllPlugin),
        entry("hNVSE",                               85748, kDllPlugin),
        entry("ITR NVSE",                            96922, kDllPlugin),
        entry("Unofficial Patch NVSE Plus",          71239, kDllPlugin),
        // The exe.
        entry("FNV 4GB Patcher",                     62552, kExePatch),
    };
}

} // namespace nvrs
