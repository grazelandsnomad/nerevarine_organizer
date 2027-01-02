#include "vram_check.h"

#include "logging.h"

#include <QHash>
#include <QProcess>
#include <QXmlStreamReader>

#include <algorithm>
#include <utility>

namespace vram_check {
namespace {

// The compositor and the shell. Closing one of these to win back a few
// hundred MiB ends the session, so they are classified and never offered.
const char *const kEssential[] = {
    "kwin_wayland", "kwin_x11", "kwin", "plasmashell", "ksmserver", "kded5",
    "kded6", "gnome-shell", "mutter", "cinnamon", "muffin", "xfwm4", "marco",
    "compiz", "picom", "Xorg", "X", "Xwayland", "sway", "Hyprland", "wayfire",
    "weston", "river", "labwc", "gamescope",
};

// nvidia-smi reports sizes as "525 MiB". Everything here is MiB; anything
// else is a unit this was not written for and is read as zero rather than
// silently off by a factor of 1024.
qint64 mibFrom(const QString &text)
{
    const QStringList parts = text.simplified().split(QLatin1Char(' '));
    if (parts.size() != 2 || parts.at(1) != QLatin1String("MiB")) return 0;
    bool ok = false;
    const qint64 v = parts.at(0).toLongLong(&ok);
    return ok ? v : 0;
}

} // namespace

QString friendlyName(const QString &command)
{
    QString head = command.trimmed();
    // Two shapes, and they need cutting in different places.
    //
    // A Proton game is a Windows path WITH SPACES IN IT - "Z:\...\Skyrim
    // Special Edition\SkyrimSE.exe" - so cutting at the first blank leaves
    // "...\common\Skyrim", which is neither a name nor recognisable as an
    // executable. Cut at the .exe instead.
    //
    // A native process is a command line whose tail is switches, and a
    // Chrome GPU process carries a whole screenful of them. There argv[0] is
    // all that is wanted, and the first blank is the only thing to cut on.
    const int exe = head.indexOf(QLatin1String(".exe"), 0, Qt::CaseInsensitive);
    head = exe >= 0 ? head.left(exe + 4)
                    : head.section(QLatin1Char(' '), 0, 0);
    const int slash = std::max(head.lastIndexOf(QLatin1Char('/')),
                               head.lastIndexOf(QLatin1Char('\\')));
    if (slash >= 0) head = head.mid(slash + 1);
    return head;
}

bool isEssential(const QString &name)
{
    for (const char *e : kEssential)
        if (name.compare(QLatin1String(e), Qt::CaseInsensitive) == 0) return true;
    return false;
}

bool isGame(const QString &command)
{
    // Proton reports the Windows-side path it was given, spaces and all:
    // "Z:\mnt\...\Skyrim Special Edition\SkyrimSE.exe". Asking whether the
    // FIRST TOKEN ends in .exe answers no for every game whose folder has a
    // space in it, which is most of them - and a game read as an ordinary
    // window is one this check offers to close to make room for itself.
    const QString c = command.trimmed();
    if (c.contains(QLatin1String(".exe"), Qt::CaseInsensitive)) return true;
    // A drive-lettered path with no .exe to go on is still not native.
    return c.size() > 2 && c.at(1) == QLatin1Char(':') && c.at(2) == QLatin1Char('\\');
}

Facts parse(const QByteArray &xml)
{
    Facts facts;
    QXmlStreamReader r(xml);
    // Depth matters: a GPU has an fb_memory_usage and so does each of its
    // retired pages and BAR1, and a process_info sits inside <processes>.
    bool inFb = false, inProcess = false;
    Process cur;
    while (!r.atEnd()) {
        const auto token = r.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const auto name = r.name();
            if (name == QLatin1String("fb_memory_usage")) {
                inFb = true;
            } else if (name == QLatin1String("process_info")) {
                inProcess = true;
                cur = Process{};
            } else if (inFb && !inProcess && name == QLatin1String("total")) {
                facts.totalMiB = mibFrom(r.readElementText());
                facts.available = facts.available || facts.totalMiB > 0;
            } else if (inFb && !inProcess && name == QLatin1String("used")) {
                facts.usedMiB = mibFrom(r.readElementText());
            } else if (inProcess && name == QLatin1String("pid")) {
                cur.pid = r.readElementText().toInt();
            } else if (inProcess && name == QLatin1String("process_name")) {
                cur.command = r.readElementText();
            } else if (inProcess && name == QLatin1String("used_memory")) {
                cur.mib = mibFrom(r.readElementText());
            }
        } else if (token == QXmlStreamReader::EndElement) {
            if (r.name() == QLatin1String("fb_memory_usage")) {
                inFb = false;
            } else if (r.name() == QLatin1String("process_info")) {
                inProcess = false;
                cur.name = friendlyName(cur.command);
                cur.role = isGame(cur.command)        ? Role::Game
                           : isEssential(cur.name)    ? Role::Essential
                                                      : Role::Closable;
                if (!cur.name.isEmpty()) facts.processes << cur;
            }
        }
    }
    if (r.hasError()) {
        qCDebug(logging::lcLaunch) << "vram_check: nvidia-smi XML:" << r.errorString();
        return Facts{};
    }
    return facts;
}

Facts gather(int timeoutMs)
{
    QProcess p;
    p.setProcessChannelMode(QProcess::SeparateChannels);
    p.start(QStringLiteral("nvidia-smi"),
            {QStringLiteral("-q"), QStringLiteral("-x")});
    // No nvidia-smi at all is the ordinary case on an AMD or Intel machine,
    // and it is not news: an unavailable check reports nothing and the
    // launch carries on.
    if (!p.waitForStarted(timeoutMs)) return Facts{};
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished(500);
        qCDebug(logging::lcLaunch) << "vram_check: nvidia-smi did not answer in"
                                   << timeoutMs << "ms, skipped";
        return Facts{};
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) return Facts{};
    return parse(p.readAllStandardOutput());
}

Findings evaluate(const Facts &facts, int selfPid, qint64 minHolderMiB,
                  qint64 minTotalMiB)
{
    Findings out;
    if (!facts.available) return out;
    out.totalMiB = facts.totalMiB;
    out.usedMiB  = facts.usedMiB;

    // Group by name and sum: Steam runs two steamwebhelpers and Chrome may
    // run more than one GPU process, and they are one thing to close.
    QHash<QString, Holder> byName;
    for (const Process &proc : facts.processes) {
        if (proc.role != Role::Closable) continue;
        if (proc.pid == selfPid && selfPid != 0) continue;
        Holder &h = byName[proc.name];
        if (h.name.isEmpty()) { h.name = proc.name; h.procs = 0; }
        h.mib += proc.mib;
        ++h.procs;
    }
    for (const Holder &h : std::as_const(byName))
        if (h.mib >= minHolderMiB) out.closable << h;

    std::sort(out.closable.begin(), out.closable.end(),
              [](const Holder &a, const Holder &b) {
                  if (a.mib != b.mib) return a.mib > b.mib;
                  return a.name < b.name;   // stable for the tests
              });
    for (const Holder &h : std::as_const(out.closable)) out.reclaimableMiB += h.mib;

    // Below the floor there is nothing worth a dialog, and a dialog shown
    // for nothing is one that gets dismissed unread when it matters. The
    // card's own numbers survive; only the advice is dropped.
    if (out.reclaimableMiB < minTotalMiB) {
        out.closable.clear();
        out.reclaimableMiB = 0;
    }
    return out;
}

} // namespace vram_check
