// nv-rs: Fallout: New Vegas played natively, through the game's own code
// translated into Rust. What the engine changes for a modlist is in nvrs.h,
// and every rule there is a table in, a list out - so this is the suite the
// rules live under, with the adapter's wiring checked alongside.

#include "nvrs.h"

#include "forbidden_mods.h"
#include "game_adapter.h"
#include "launch_warnings.h"
#include "modentry.h"
#include "modroles.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

// A file with something in it, its folders made on the way.
void touch(const QString &path)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write("x");
}

ModEntry installedMod(const QString &name, const QString &modPath, bool enabled = true)
{
    ModEntry e;
    e.displayName   = name;
    e.installStatus = int(InstallStatus::Installed);
    e.modPath       = modPath;
    e.checked       = enabled;
    return e;
}

void testTheAdapterSitsBesideFalloutNewVegas()
{
    std::cout << "\n[the nv-rs adapter is Fallout: New Vegas with another engine]\n";
    const GameAdapter *rs  = GameAdapterRegistry::find(nvrs::gameId());
    const GameAdapter *fnv = GameAdapterRegistry::find(QStringLiteral("falloutnewvegas"));
    check("registered", rs != nullptr);
    check("the vanilla adapter is still there", fnv != nullptr);
    if (!rs || !fnv) return;
    check("it is the nv-rs engine, and vanilla is not", rs->isNvRs() && !fnv->isNvRs());
    check("same Steam app, so the prefix and the exe are the same",
          rs->steamAppId() == fnv->steamAppId()
              && rs->steamAppId() == QStringLiteral("22380"));
    check("same deploy: Data/, Plugins.txt in the prefix, the archive list",
          rs->dataSubdir() == fnv->dataSubdir()
              && rs->localAppDataName() == fnv->localAppDataName()
              && rs->loadOrderStyle() == fnv->loadOrderStyle()
              && rs->archiveConfig().iniName == fnv->archiveConfig().iniName);
    check("no Windows launcher to offer", !rs->hasLauncher() && fnv->hasLauncher());
    check("no nvse_loader.exe to prefer: the extender is built in",
          rs->scriptExtenderLoaders().isEmpty() && !fnv->scriptExtenderLoaders().isEmpty());
    check("the engine's ini lives in nv-rs's manager profile",
          rs->nativeIniDir().endsWith(
              QStringLiteral("/nv-rs/manager/Documents/My Games/FalloutNV"))
              && fnv->nativeIniDir().isEmpty(),
          rs->nativeIniDir());
    check("named after the engine, as Gothic II (OpenGothic) is",
          rs->displayName().contains(QStringLiteral("nv-rs")), rs->displayName());
    check("found on a machine only where the engine is",
          rs->runtimePresent() == nvrs::installed() && fnv->runtimePresent());
    check("curated like its parent", rs->pinned());
    check("both answer to Nexus's newvegas section - the one the links name",
          rs->nexusDomain() == QStringLiteral("newvegas")
              && fnv->nexusDomain() == QStringLiteral("newvegas"));
    check("a download from newvegas is vanilla Fallout: New Vegas's first",
          GameAdapterRegistry::findByNexusDomain(QStringLiteral("newvegas")) == fnv);
    check("the id still resolves as a domain, for anything that spelled it so",
          GameAdapterRegistry::findByNexusDomain(QStringLiteral("falloutnewvegas")) == fnv);
}

void testTheSeedBelongsToTheNvRsProfileOnly()
{
    std::cout << "\n[the forbidden list starts seeded for nv-rs, empty for vanilla]\n";
    QTemporaryDir dir;
    const QString nexus = QStringLiteral("newvegas");

    const QString rsFile =
        dir.filePath(QStringLiteral("forbidden_mods_falloutnewvegasnvrs.txt"));
    ForbiddenModsRegistry rs;
    rs.reload(rsFile, nvrs::gameId(), QString());
    check("19 entries seeded", rs.size() == 19, QString::number(rs.size()));
    check("the four built-ins are on it",
          rs.find(nexus, 67883) && rs.find(nexus, 58277) && rs.find(nexus, 66927)
              && rs.find(nexus, 57174));
    check("so are the DLL plugins and the exe patcher",
          rs.find(nexus, 66537) && rs.find(nexus, 66347) && rs.find(nexus, 53635)
              && rs.find(nexus, 62552));
    check("a data mod is not: YUP", rs.find(nexus, 51664) == nullptr);
    const ForbiddenMod *xnvse = rs.find(nexus, 67883);
    const ForbiddenMod *nvac  = rs.find(nexus, 53635);
    check("each entry says why",
          xnvse && nvac && xnvse->annotation.contains(QStringLiteral("Built into nv-rs"))
              && nvac->annotation.contains(QStringLiteral("never loads an x86 DLL")),
          nvac ? nvac->annotation : QString());
    check("written to the per-game file, so edits stick", QFileInfo::exists(rsFile));

    // The file now exists: the seed is not applied again over the user's edits.
    { QFile f(rsFile);
      check("the fixture list opens", f.open(QIODevice::WriteOnly | QIODevice::Text));
      f.write("Only Mine\thttps://www.nexusmods.com/newvegas/mods/1\tkept\n"); }
    rs.reload(rsFile, nvrs::gameId(), QString());
    check("an existing file is the user's: seeded once", rs.size() == 1,
          QString::number(rs.size()));

    ForbiddenModsRegistry fnv;
    fnv.reload(dir.filePath(QStringLiteral("forbidden_mods_falloutnewvegas.txt")),
               QStringLiteral("falloutnewvegas"), QString());
    check("vanilla Fallout: New Vegas starts empty - there these mods are wanted",
          fnv.size() == 0, QString::number(fnv.size()));
}

void testDllPayloadNamesWhatCannotLoad()
{
    std::cout << "\n[the files nv-rs cannot load, by content]\n";
    QTemporaryDir dir;
    const QString dllMod = dir.filePath(QStringLiteral("NVAC"));
    touch(dllMod + QStringLiteral("/nvse/plugins/nvac.dll"));
    touch(dllMod + QStringLiteral("/NVSE/Plugins/nvac.ini"));
    touch(dllMod + QStringLiteral("/Data/d3d9.DLL"));
    touch(dllMod + QStringLiteral("/NVSE_Loader.exe"));
    touch(dllMod + QStringLiteral("/meshes/a.nif"));
    touch(dllMod + QStringLiteral("/readme.txt"));
    const QStringList got = nvrs::dllPayload(dllMod);
    check("every DLL and the loader, relative, sorted, any case",
          got == QStringList{QStringLiteral("Data/d3d9.DLL"),
                             QStringLiteral("nvse/plugins/nvac.dll"),
                             QStringLiteral("NVSE_Loader.exe")},
          got.join(QStringLiteral(" | ")));

    const QString dataMod = dir.filePath(QStringLiteral("YUP"));
    touch(dataMod + QStringLiteral("/YUP - Base Game.esm"));
    touch(dataMod + QStringLiteral("/textures/t.dds"));
    check("a data mod has nothing to report", nvrs::dllPayload(dataMod).isEmpty());
    check("a missing folder has nothing to report",
          nvrs::dllPayload(dir.filePath(QStringLiteral("nowhere"))).isEmpty());
    check("and so has no folder at all", nvrs::dllPayload(QString()).isEmpty());
}

void testTheLaunchCheckReportsDllsForNvRsOnly()
{
    std::cout << "\n[the pre-launch check names the DLLs, under nv-rs only]\n";
    QTemporaryDir dir;
    const QString dllMod = dir.filePath(QStringLiteral("Tweaks"));
    touch(dllMod + QStringLiteral("/nvse/plugins/nvse_stewie_tweaks.dll"));
    touch(dllMod + QStringLiteral("/nvse/plugins/nvse_stewie_tweaks.ini"));
    const QString dataMod = dir.filePath(QStringLiteral("Flora"));
    touch(dataMod + QStringLiteral("/Vurt's WFO.esp"));

    const QList<ModEntry> rows = {
        installedMod(QStringLiteral("Tweaks"), dllMod),
        installedMod(QStringLiteral("Flora"), dataMod),
        installedMod(QStringLiteral("Tweaks Off"), dllMod, false),
    };

    const auto rs = launch_warnings::scan(rows, nullptr, nvrs::gameId());
    check("one row, for the enabled mod with a DLL", rs.nativeRuntimeDlls.size() == 1,
          rs.nativeRuntimeDlls.join(QStringLiteral("; ")));
    check("the row names the mod and the file",
          !rs.nativeRuntimeDlls.isEmpty()
              && rs.nativeRuntimeDlls.first().startsWith(QStringLiteral("Tweaks: "))
              && rs.nativeRuntimeDlls.first().contains(
                  QStringLiteral("nvse_stewie_tweaks.dll")),
          rs.nativeRuntimeDlls.value(0));
    check("it counts as a warning", rs.total() == 1, QString::number(rs.total()));

    const auto fnv = launch_warnings::scan(rows, nullptr, QStringLiteral("falloutnewvegas"));
    check("under vanilla Fallout: New Vegas the same DLL is what the mod is for",
          fnv.nativeRuntimeDlls.isEmpty() && fnv.total() == 0,
          QString::number(fnv.total()));
}

void testPlayShIsFoundBesideTheProgram()
{
    std::cout << "\n[what Start runs, for each thing the user may point it at]\n";
    QTemporaryDir dir;

    // The release tarball: play.sh beside app/.
    const QString rel = dir.filePath(QStringLiteral("release"));
    touch(rel + QStringLiteral("/app/nv-viewer"));
    touch(rel + QStringLiteral("/play.sh"));
    check("a release nv-viewer maps to the play.sh beside app/",
          nvrs::playShFor(rel + QStringLiteral("/app/nv-viewer"))
              == rel + QStringLiteral("/play.sh"),
          nvrs::playShFor(rel + QStringLiteral("/app/nv-viewer")));

    // A source tree: target/release/nv-viewer, distribution/unix/play.sh.
    const QString src = dir.filePath(QStringLiteral("nv-rs"));
    touch(src + QStringLiteral("/target/release/nv-viewer"));
    touch(src + QStringLiteral("/distribution/unix/play.sh"));
    check("a built nv-viewer maps to distribution/unix/play.sh",
          nvrs::playShFor(src + QStringLiteral("/target/release/nv-viewer"))
              == src + QStringLiteral("/distribution/unix/play.sh"));

    const QString alone = dir.filePath(QStringLiteral("alone/nv-viewer"));
    touch(alone);
    check("a binary with no play.sh near it is not enough", nvrs::playShFor(alone).isEmpty());
    check("a script is run as it is",
          nvrs::playShFor(rel + QStringLiteral("/play.sh")) == rel + QStringLiteral("/play.sh"));
    check("nothing chosen, nothing to run",
          nvrs::playShFor(QString()).isEmpty() && !nvrs::commandFor(QString()).valid());

    qunsetenv("NV_D3D9");
    const nvrs::Command viaBinary =
        nvrs::commandFor(src + QStringLiteral("/target/release/nv-viewer"));
    check("the command is play.sh --mod-manager, in play.sh's folder",
          viaBinary.program == src + QStringLiteral("/distribution/unix/play.sh")
              && viaBinary.args == QStringList{QStringLiteral("--mod-manager")}
              && viaBinary.workingDir == src + QStringLiteral("/distribution/unix"),
          viaBinary.program + QStringLiteral(" ") + viaBinary.args.join(QLatin1Char(' ')));
    check("a chosen binary is handed to play.sh as NV_RS_PROGRAM, and the renderer is named",
          viaBinary.env.contains({QStringLiteral("NV_RS_PROGRAM"),
                                  src + QStringLiteral("/target/release/nv-viewer")})
              && viaBinary.env.contains({QStringLiteral("NV_D3D9"), QStringLiteral("wgpu")}));

    qputenv("NV_D3D9", "wgpu");
    const nvrs::Command viaScript = nvrs::commandFor(rel + QStringLiteral("/play.sh"));
    check("a renderer already in the environment is left alone, and a script names no binary",
          viaScript.env.isEmpty(), QString::number(viaScript.env.size()));
    qunsetenv("NV_D3D9");
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    testTheAdapterSitsBesideFalloutNewVegas();
    testTheSeedBelongsToTheNvRsProfileOnly();
    testDllPayloadNamesWhatCannotLoad();
    testTheLaunchCheckReportsDllsForNvRsOnly();
    testPlayShIsFoundBesideTheProgram();

    std::cout << "\n";
    if (s_failed == 0)
        std::cout << "\033[32m" << s_passed << " / " << s_passed
                  << " tests passed\033[0m\n";
    else
        std::cout << s_passed << " passed, \033[31m" << s_failed
                  << " failed\033[0m\n";
    return s_failed == 0 ? 0 : 1;
}
