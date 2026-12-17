#include "launch_env.h"

#include "settings.h"
#include "subprocess.h"

#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

namespace {

bool isAsciiAlpha(QChar c)
{
    return (c >= QLatin1Char('A') && c <= QLatin1Char('Z'))
        || (c >= QLatin1Char('a') && c <= QLatin1Char('z'));
}

bool isAsciiDigit(QChar c)
{
    return c >= QLatin1Char('0') && c <= QLatin1Char('9');
}

// A shell-legal identifier. Anything else is dropped rather than forwarded: a
// typo like "BAD NAME=1" cannot be carried in an environment anyway, and
// silently passing it on would leave an entry the user cannot see misbehaving.
bool isEnvName(const QString &name)
{
    if (name.isEmpty()) return false;
    if (!isAsciiAlpha(name.at(0)) && name.at(0) != QLatin1Char('_')) return false;
    for (const QChar c : name)
        if (!isAsciiAlpha(c) && !isAsciiDigit(c) && c != QLatin1Char('_')) return false;
    return true;
}

} // namespace

namespace launch_env {

QStringList fsrModes()
{
    return {QStringLiteral("ultra"), QStringLiteral("quality"),
            QStringLiteral("balanced"), QStringLiteral("performance")};
}

bool isValidMode(const QString &mode)
{
    return fsrModes().contains(mode);
}

QSize renderSizeFor(const QString &mode, const QSize &output)
{
    // FSR 1.0's fixed per-axis divisors, in the same order as fsrModes().
    static const QHash<QString, double> kRatio{{QStringLiteral("ultra"), 1.3},
                                               {QStringLiteral("quality"), 1.5},
                                               {QStringLiteral("balanced"), 1.7},
                                               {QStringLiteral("performance"), 2.0}};
    const double r = kRatio.value(mode, 0.0);
    if (r <= 0.0 || output.isEmpty()) return {};
    return QSize(qRound(output.width() / r), qRound(output.height() / r));
}

bool isValidCustomMode(const QString &text)
{
    static const QRegularExpression re(QRegularExpression::anchoredPattern(
        QStringLiteral("[1-9][0-9]{0,4}x[1-9][0-9]{0,4}")));
    return re.match(text).hasMatch();
}

QList<QSize> parseModeList(const QString &text)
{
    // Matches the WIDTHxHEIGHT in "2560x1440@120.00" (kscreen-doctor) and
    // "2560x1440 px, 120.000 Hz" (wlr-randr) alike. Three digits minimum keeps
    // it off version numbers and colour depths.
    static const QRegularExpression re(QStringLiteral("([0-9]{3,5})x([0-9]{3,5})"));
    QList<QSize>                    out;
    QRegularExpressionMatchIterator it = re.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QSize s(m.captured(1).toInt(), m.captured(2).toInt());
        if (s.isValid() && !out.contains(s)) out.append(s);
    }
    std::sort(out.begin(), out.end(), [](const QSize &a, const QSize &b) {
        return static_cast<qint64>(a.width()) * a.height()
             > static_cast<qint64>(b.width()) * b.height();
    });
    return out;
}

QList<QSize> displayModes()
{
    struct Probe {
        const char *exe;
        QStringList args;
    };
    // xrandr is left out on purpose: its mode lines carry no size/refresh
    // separator this parse can anchor on without also eating its position and
    // dimension columns.
    const QList<Probe> probes = {{"kscreen-doctor", {QStringLiteral("-o")}},
                                 {"wlr-randr", {}}};
    for (const Probe &probe : probes) {
        const QString exe = QStandardPaths::findExecutable(QLatin1String(probe.exe));
        if (exe.isEmpty()) continue;
        QProcess p;
        subprocess::applyEnv(p);
        p.start(exe, probe.args);
        if (!p.waitForFinished(2000)) {
            p.kill();
            p.waitForFinished(500);
            continue;
        }
        const QList<QSize> modes = parseModeList(QString::fromUtf8(p.readAllStandardOutput()));
        if (!modes.isEmpty()) return modes;
    }
    return {};
}

QSize largestModeBelow(const QList<QSize> &modes, const QSize &output)
{
    if (output.isEmpty()) return {};
    QSize best;
    for (const QSize &m : modes) {
        if (m.width() >= output.width() || m.height() >= output.height()) continue;
        if (!best.isValid()
            || static_cast<qint64>(m.width()) * m.height()
                   > static_cast<qint64>(best.width()) * best.height())
            best = m;
    }
    return best;
}

QList<QPair<QString, QString>> compose(const Config &cfg)
{
    QList<QPair<QString, QString>> out;

    if (cfg.fsrEnabled.has_value()) {
        out.append({QStringLiteral("WINE_FULLSCREEN_FSR"),
                    *cfg.fsrEnabled ? QStringLiteral("1") : QStringLiteral("0")});
    }
    // The remaining three are inert when FSR is off, and sending them anyway
    // only makes the launch log harder to read.
    if (cfg.fsrEnabled.value_or(false)) {
        // A preset ratio and an explicit render size are two answers to the same
        // question, and which one Proton prefers was not determinable from the
        // binary. Only ever send one. Custom wins, being the more specific.
        if (isValidCustomMode(cfg.fsrCustomMode))
            out.append({QStringLiteral("WINE_FULLSCREEN_FSR_CUSTOM_MODE"), cfg.fsrCustomMode});
        else if (isValidMode(cfg.fsrMode))
            out.append({QStringLiteral("WINE_FULLSCREEN_FSR_MODE"), cfg.fsrMode});

        if (cfg.fsrStrength >= 0)
            out.append({QStringLiteral("WINE_FULLSCREEN_FSR_STRENGTH"),
                        QString::number(cfg.fsrStrength)});
    }

    for (const QString &entry : cfg.extraEnv) {
        const int eq = entry.indexOf(QLatin1Char('='));
        if (eq <= 0) continue; // no '=' at all, or an empty name
        const QString name = entry.left(eq).trimmed();
        if (!isEnvName(name)) continue;
        // Split at the FIRST '=' only, so "WINEDLLOVERRIDES=d3d11=n,b" survives.
        out.append({name, entry.mid(eq + 1)});
    }

    return out;
}

Config forGame(const QString &gameId)
{
    Config c;
    if (gameId.isEmpty()) return c;
    c.fsrEnabled    = Settings::fsrEnabled(gameId);
    c.fsrMode       = Settings::fsrMode(gameId);
    c.fsrStrength   = Settings::fsrStrength(gameId);
    c.fsrCustomMode = Settings::fsrCustomMode(gameId);
    c.extraEnv      = Settings::extraLaunchEnv(gameId);
    return c;
}

} // namespace launch_env
