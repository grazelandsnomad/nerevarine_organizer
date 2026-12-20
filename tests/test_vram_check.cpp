// What else is holding video memory, asked just before launch.
//
// The fixture is the shape of a real `nvidia-smi -q -x`, read off this
// machine on 2026-12-20: an RTX 5070 with 12,227 MiB, a game already at
// 9,066, and 1,589 MiB spread over the desktop, a browser, Steam's two
// helpers and a settings window somebody left open hours earlier.
//
// The case that drove the whole module is chrome. It had 38 processes and
// 17 renderers and the renderers held nothing at all - every byte sat in the
// one --type=gpu-process. So the check must name "chrome" once, with the
// real total, from a command line that is mostly switches.

#include "vram_check.h"

#include <QCoreApplication>

#include <iostream>

#include "test_harness.h"

namespace {

// A <process_info> as nvidia-smi writes one.
QByteArray proc(int pid, const char *name, int mib)
{
    return QByteArray("<process_info><pid>") + QByteArray::number(pid)
         + "</pid><type>C+G</type><process_name>" + name
         + "</process_name><used_memory>" + QByteArray::number(mib)
         + " MiB</used_memory></process_info>";
}

QByteArray xmlWith(const QByteArray &processes, int total = 12227, int used = 11427)
{
    return QByteArray("<?xml version=\"1.0\" ?><nvidia_smi_log><gpu id=\"0\">"
                      "<fb_memory_usage><total>")
         + QByteArray::number(total) + " MiB</total><used>"
         + QByteArray::number(used)
         + " MiB</used><free>800 MiB</free></fb_memory_usage>"
           "<bar1_memory_usage><total>256 MiB</total><used>13 MiB</used>"
           "</bar1_memory_usage><processes>"
         + processes + "</processes></gpu></nvidia_smi_log>";
}

// The real machine, trimmed to the processes that matter.
QByteArray realMachine()
{
    return xmlWith(
        proc(2810, "/usr/bin/kwin_wayland", 291)
        + proc(2821, "/usr/bin/plasmashell", 301)
        + proc(2976, "/usr/bin/Xwayland", 3)
        + proc(1195046, "./steamwebhelper", 125)
        + proc(1195120, "/home/j/.local/share/Steam/steamrt64/steamwebhelper", 154)
        + proc(1283893, "/usr/bin/python3", 52)
        + proc(1905159, "/usr/bin/systemsettings", 130)
        + proc(2101381,
               "/opt/google/chrome/chrome --type=gpu-process "
               "--gpu-recent-crash-count=0 --ozone-platform=wayland "
               "--render-node-override=/dev/dri/renderD128", 525)
        + proc(2313210,
               "Z:\\mnt\\nvme_4TB\\SteamLibrary\\steamapps\\common\\"
               "Skyrim Special Edition\\SkyrimSE.exe", 9066));
}

const vram_check::Holder *find(const vram_check::Findings &f, const char *name)
{
    for (const auto &h : f.closable)
        if (h.name == QLatin1String(name)) return &h;
    return nullptr;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // -- naming ------------------------------------------------------------
    check("argv[0] only, switches dropped",
            vram_check::friendlyName(
                QStringLiteral("/opt/google/chrome/chrome --type=gpu-process --x=1"))
                == QLatin1String("chrome"));
    check("a relative command still has a basename",
            vram_check::friendlyName(QStringLiteral("./steamwebhelper"))
                == QLatin1String("steamwebhelper"));
    check("a Windows path splits on backslashes",
            vram_check::friendlyName(QStringLiteral("Z:\\a\\b\\SkyrimSE.exe"))
                == QLatin1String("SkyrimSE.exe"));

    // -- what is never advice ----------------------------------------------
    check("the compositor is essential",
            vram_check::isEssential(QStringLiteral("kwin_wayland")));
    check("the shell is essential",
            vram_check::isEssential(QStringLiteral("plasmashell")));
    check("a browser is not essential",
            !vram_check::isEssential(QStringLiteral("chrome")));
    check("a Proton game is a game",
            vram_check::isGame(QStringLiteral("Z:\\a\\SkyrimSE.exe")));
    check("a native binary is not",
            !vram_check::isGame(QStringLiteral("/usr/bin/spectacle")));
    // The one that got away: almost every game folder has a space in it, and
    // cutting the command at the first blank throws the ".exe" away. Read as
    // an ordinary window, the running game is the biggest thing on the card
    // and this check would offer to close it to make room for itself.
    check("a game folder with spaces is still a game",
            vram_check::isGame(QStringLiteral(
                "Z:\\mnt\\SteamLibrary\\common\\Skyrim Special Edition\\SkyrimSE.exe")));
    check("and it keeps its real name",
            vram_check::friendlyName(QStringLiteral(
                "Z:\\mnt\\common\\Skyrim Special Edition\\SkyrimSE.exe"))
                == QLatin1String("SkyrimSE.exe"));

    // -- parsing -----------------------------------------------------------
    const auto facts = vram_check::parse(realMachine());
    check("the card is read", facts.available && facts.totalMiB == 12227);
    check("used is the GPU's fb, not BAR1", facts.usedMiB == 11427);
    check("every process is kept", facts.processes.size() == 9);

    // -- the verdict -------------------------------------------------------
    const auto f = vram_check::evaluate(facts);
    check("the compositor is never offered", find(f, "kwin_wayland") == nullptr);
    check("the shell is never offered", find(f, "plasmashell") == nullptr);
    check("a running game is never offered", find(f, "SkyrimSE.exe") == nullptr);
    check("3 MiB is not worth a row", find(f, "Xwayland") == nullptr);
    check("52 MiB is under the floor too", find(f, "python3") == nullptr);

    const auto *chrome = find(f, "chrome");
    check("chrome is named once, from a line of switches",
            chrome && chrome->mib == 525 && chrome->procs == 1);
    const auto *steam = find(f, "steamwebhelper");
    check("two helpers are one row, summed",
            steam && steam->mib == 279 && steam->procs == 2);
    check("biggest first",
            f.closable.size() == 3 && f.closable.first().name == QLatin1String("chrome"));
    check("reclaimable is the sum of the rows shown",
            f.reclaimableMiB == 525 + 279 + 130);
    check("the card's numbers survive into the verdict",
            f.totalMiB == 12227 && f.usedMiB == 11427);

    // This process is advice to nobody.
    const auto self = vram_check::evaluate(facts, 2101381);
    check("our own pid is skipped", find(self, "chrome") == nullptr);

    // -- the floor ---------------------------------------------------------
    const auto quiet = vram_check::parse(
        xmlWith(proc(10, "/usr/bin/chrome", 100) + proc(11, "/usr/bin/foo", 90)));
    check("under the total floor, nothing is reported",
            vram_check::evaluate(quiet).empty());
    check("but the card is still read",
            vram_check::evaluate(quiet).totalMiB == 12227);
    check("lower the floor and the same facts do report",
            vram_check::evaluate(quiet, 0, 64, 128).closable.size() == 2);

    // -- nothing to say ----------------------------------------------------
    check("no nvidia-smi means no opinion",
            vram_check::evaluate(vram_check::Facts{}).empty());
    check("garbage in is not facts", !vram_check::parse("<nvidia").available);
    check("an empty card parses and says nothing",
            vram_check::evaluate(vram_check::parse(xmlWith({}))).empty());

    // A size in units this was not written for is read as zero, never as a
    // number 1024 times too small.
    const auto odd = vram_check::parse(xmlWith(
        QByteArray("<process_info><pid>1</pid><process_name>/usr/bin/x</process_name>"
                   "<used_memory>4 GiB</used_memory></process_info>")));
    check("an unexpected unit is not guessed at",
            odd.processes.size() == 1 && odd.processes.first().mib == 0);

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
