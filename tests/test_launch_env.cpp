// test_launch_env - the environment a game's launch settings become: the
// tri-state FSR switch (unset says nothing, false really sends "0"), which of
// mode and custom-mode is sent when both are set, that strength 0 survives, and
// that a hand-typed extra of the same name is the one that wins.
//
// All pure: compose() and the validators never touch QSettings, so nothing here
// reads or writes the user's config.

#include "launch_env.h"

#include <QCoreApplication>
#include <QString>
#include <QStringList>

#include <iostream>

#include "test_harness.h"

namespace {

using Pairs = QList<QPair<QString, QString>>;

bool has(const Pairs &p, const QString &name)
{
    for (const auto &kv : p)
        if (kv.first == name) return true;
    return false;
}

// Last wins, matching QProcessEnvironment::insert().
QString valueOf(const Pairs &p, const QString &name)
{
    QString v;
    for (const auto &kv : p)
        if (kv.first == name) v = kv.second;
    return v;
}

QString dump(const Pairs &p)
{
    QStringList out;
    for (const auto &kv : p) out << kv.first + QLatin1Char('=') + kv.second;
    return out.join(QStringLiteral("\n"));
}

void testTheSwitchIsTriState()
{
    std::cout << "the FSR switch is tri-state\n";

    launch_env::Config unset;
    const Pairs none = launch_env::compose(unset);
    // The one that matters: a game nobody has configured must not have FSR
    // turned off on its behalf, or enabling it elsewhere stops working.
    check("nothing stored sends nothing", none.isEmpty(), dump(none));

    launch_env::Config off;
    off.fsrEnabled = false;
    const Pairs offPairs = launch_env::compose(off);
    check("an explicit false sends exactly one pair", offPairs.size() == 1, dump(offPairs));
    check("and it is WINE_FULLSCREEN_FSR=0",
          valueOf(offPairs, QStringLiteral("WINE_FULLSCREEN_FSR")) == QLatin1String("0"),
          dump(offPairs));

    launch_env::Config on;
    on.fsrEnabled = true;
    const Pairs onPairs = launch_env::compose(on);
    check("enabled with no other setting sends only the switch",
          onPairs.size() == 1
              && valueOf(onPairs, QStringLiteral("WINE_FULLSCREEN_FSR")) == QLatin1String("1"),
          dump(onPairs));

    // Inert when off, and only noise in the launch log.
    launch_env::Config offWithExtras;
    offWithExtras.fsrEnabled    = false;
    offWithExtras.fsrMode       = QStringLiteral("quality");
    offWithExtras.fsrStrength   = 2;
    offWithExtras.fsrCustomMode = QStringLiteral("2560x1440");
    const Pairs quiet = launch_env::compose(offWithExtras);
    check("the other three are dropped when off", quiet.size() == 1, dump(quiet));
}

void testStrengthZeroSurvives()
{
    std::cout << "strength\n";

    launch_env::Config cfg;
    cfg.fsrEnabled  = true;
    cfg.fsrStrength = 0;
    const Pairs p = launch_env::compose(cfg);
    // 0 is the sharpest real value, so a truthiness test here would silently
    // drop the most aggressive setting the user can ask for.
    check("0 is sent, not treated as unset",
          valueOf(p, QStringLiteral("WINE_FULLSCREEN_FSR_STRENGTH")) == QLatin1String("0"),
          dump(p));

    launch_env::Config unset;
    unset.fsrEnabled  = true;
    unset.fsrStrength = -1;
    check("negative means unset",
          !has(launch_env::compose(unset), QStringLiteral("WINE_FULLSCREEN_FSR_STRENGTH")));

    launch_env::Config five;
    five.fsrEnabled  = true;
    five.fsrStrength = 5;
    check("5 is sent",
          valueOf(launch_env::compose(five),
                  QStringLiteral("WINE_FULLSCREEN_FSR_STRENGTH")) == QLatin1String("5"));
}

void testModeValidation()
{
    std::cout << "mode\n";

    const QStringList modes = launch_env::fsrModes();
    // The order is the ratio order (1.3x / 1.5x / 1.7x / 2.0x) the UI labels rely on.
    check("the four modes, sharpest first",
          modes
              == QStringList{QStringLiteral("ultra"), QStringLiteral("quality"),
                             QStringLiteral("balanced"), QStringLiteral("performance")},
          modes.join(QLatin1Char(',')));

    for (const QString &m : modes) check(qPrintable(m + " is valid"), launch_env::isValidMode(m));

    check("Quality is rejected", !launch_env::isValidMode(QStringLiteral("Quality")));
    check("a trailing space is rejected", !launch_env::isValidMode(QStringLiteral("ultra ")));
    check("turbo is rejected", !launch_env::isValidMode(QStringLiteral("turbo")));
    check("empty is rejected", !launch_env::isValidMode(QString()));

    launch_env::Config bad;
    bad.fsrEnabled = true;
    bad.fsrMode    = QStringLiteral("turbo");
    const Pairs p = launch_env::compose(bad);
    check("an invalid mode is dropped, not forwarded",
          !has(p, QStringLiteral("WINE_FULLSCREEN_FSR_MODE")), dump(p));
}

void testCustomModeValidation()
{
    std::cout << "custom mode\n";

    check("2560x1440", launch_env::isValidCustomMode(QStringLiteral("2560x1440")));
    check("800x600", launch_env::isValidCustomMode(QStringLiteral("800x600")));

    // Proton's parse is case-sensitive, so a capital X is garbage to it.
    check("a capital X is rejected", !launch_env::isValidCustomMode(QStringLiteral("2560X1440")));
    check("empty is rejected", !launch_env::isValidCustomMode(QString()));
    check("a missing height is rejected", !launch_env::isValidCustomMode(QStringLiteral("2560x")));
    check("a missing width is rejected", !launch_env::isValidCustomMode(QStringLiteral("x1440")));
    check("a trailing space is rejected",
          !launch_env::isValidCustomMode(QStringLiteral("2560x1440 ")));
    check("a zero axis is rejected", !launch_env::isValidCustomMode(QStringLiteral("0x1440")));
    check("a negative axis is rejected", !launch_env::isValidCustomMode(QStringLiteral("-1x10")));
    check("trailing junk is rejected",
          !launch_env::isValidCustomMode(QStringLiteral("2560x1440x1")));
}

void testModeAndCustomAreMutuallyExclusive()
{
    std::cout << "mode versus custom mode\n";

    launch_env::Config both;
    both.fsrEnabled    = true;
    both.fsrMode       = QStringLiteral("quality");
    both.fsrCustomMode = QStringLiteral("2954x1662");
    const Pairs p = launch_env::compose(both);
    // Which one Proton prefers could not be read out of the binary, so only ever
    // send one and let the more specific answer win.
    check("only the custom mode is sent",
          has(p, QStringLiteral("WINE_FULLSCREEN_FSR_CUSTOM_MODE"))
              && !has(p, QStringLiteral("WINE_FULLSCREEN_FSR_MODE")),
          dump(p));

    // An unusable custom value must not swallow a perfectly good preset.
    launch_env::Config fallback;
    fallback.fsrEnabled    = true;
    fallback.fsrMode       = QStringLiteral("quality");
    fallback.fsrCustomMode = QStringLiteral("nonsense");
    const Pairs f = launch_env::compose(fallback);
    check("an invalid custom mode falls back to the preset",
          valueOf(f, QStringLiteral("WINE_FULLSCREEN_FSR_MODE")) == QLatin1String("quality")
              && !has(f, QStringLiteral("WINE_FULLSCREEN_FSR_CUSTOM_MODE")),
          dump(f));
}

void testRenderSizeForAPreset()
{
    std::cout << "preset render sizes\n";

    const QSize uhd(3840, 2160);
    check("quality on 4K is 2560x1440",
          launch_env::renderSizeFor(QStringLiteral("quality"), uhd) == QSize(2560, 1440),
          QStringLiteral("%1x%2")
              .arg(launch_env::renderSizeFor(QStringLiteral("quality"), uhd).width())
              .arg(launch_env::renderSizeFor(QStringLiteral("quality"), uhd).height()));
    check("performance on 4K is 1920x1080",
          launch_env::renderSizeFor(QStringLiteral("performance"), uhd) == QSize(1920, 1080));
    check("ultra on 4K is 2954x1662",
          launch_env::renderSizeFor(QStringLiteral("ultra"), uhd) == QSize(2954, 1662));
    check("balanced on 4K is 2259x1271",
          launch_env::renderSizeFor(QStringLiteral("balanced"), uhd) == QSize(2259, 1271));

    // The regression that shipped once: a scaled display reports half its real
    // size, and dividing THAT by the ratio produced 1280x720 - lower than the
    // 1080p it was meant to improve on. The caller must pass real pixels; this
    // pins what each half of that mistake looks like.
    check("a logical 1920x1080 would give 1280x720",
          launch_env::renderSizeFor(QStringLiteral("quality"), QSize(1920, 1080))
              == QSize(1280, 720));

    check("an unknown mode has no size",
          !launch_env::renderSizeFor(QStringLiteral("turbo"), uhd).isValid());
    check("the default (empty) mode has no size",
          !launch_env::renderSizeFor(QString(), uhd).isValid());
    check("an unknown output has no size",
          !launch_env::renderSizeFor(QStringLiteral("quality"), QSize()).isValid());
}

void testModeListParsing()
{
    std::cout << "display mode list\n";

    // A trimmed kscreen-doctor -o listing, the shape this actually reads.
    const QString kscreen = QStringLiteral(
        "Output: 1 HDMI-A-1\n\tenabled\n\tconnected\n\tGeometry: 0,0 1920x1080\n\tScale: 2\n"
        "\tModes: 1:3840x2160@60.00! 2:4096x2160@119.88 10:3840x2160@119.88* "
        "17:2560x1440@120.00 18:1920x1080@119.88 28:1280x720@59.94\n");
    const QList<QSize> modes = launch_env::parseModeList(kscreen);
    check("the real modes are found", modes.contains(QSize(3840, 2160))
                                          && modes.contains(QSize(2560, 1440))
                                          && modes.contains(QSize(1920, 1080))
                                          && modes.contains(QSize(1280, 720)),
          QString::number(modes.size()));
    check("duplicates collapse (3840x2160 listed twice)",
          modes.count(QSize(3840, 2160)) == 1);
    check("largest area first", !modes.isEmpty() && modes.first() == QSize(4096, 2160),
          modes.isEmpty() ? QStringLiteral("empty")
                          : QStringLiteral("%1x%2").arg(modes.first().width()).arg(
                                modes.first().height()));
    // The exact size that broke upscaling is absent, which is the whole point.
    check("2954x1662 is not in the list", !modes.contains(QSize(2954, 1662)));

    // wlr-randr's shape has no '@'.
    const QList<QSize> wlr = launch_env::parseModeList(
        QStringLiteral("  2560x1440 px, 120.000000 Hz (preferred)\n"
                       "  1920x1080 px, 60.000000 Hz (current)\n"));
    check("wlr-randr output parses too",
          wlr.contains(QSize(2560, 1440)) && wlr.contains(QSize(1920, 1080)),
          QString::number(wlr.size()));

    check("nothing parseable gives an empty list",
          launch_env::parseModeList(QStringLiteral("no modes here")).isEmpty());
}

void testLargestModeBelow()
{
    std::cout << "largest usable mode\n";

    const QList<QSize> modes = {QSize(4096, 2160), QSize(3840, 2160), QSize(2560, 1440),
                                QSize(1920, 1080), QSize(1280, 720)};
    const QSize        uhd(3840, 2160);

    // On this panel 1440p really is the ceiling below native - there is nothing
    // between it and 4K, which is why Ultra Quality has nowhere to land.
    check("below 4K the best is 2560x1440",
          launch_env::largestModeBelow(modes, uhd) == QSize(2560, 1440));
    check("below 1440p the best is 1920x1080",
          launch_env::largestModeBelow(modes, QSize(2560, 1440)) == QSize(1920, 1080));
    check("nothing is below the smallest mode",
          !launch_env::largestModeBelow(modes, QSize(1280, 720)).isValid());
    check("an unknown output gives nothing",
          !launch_env::largestModeBelow(modes, QSize()).isValid());
    check("an empty mode list gives nothing",
          !launch_env::largestModeBelow({}, uhd).isValid());
    // 4096x2160 is wider but not shorter, so it is not "below" 4K.
    check("a mode must be smaller on BOTH axes",
          launch_env::largestModeBelow({QSize(4096, 2160)}, uhd).isValid() == false);
}

void testExtraVariables()
{
    std::cout << "extra variables\n";

    launch_env::Config cfg;
    cfg.fsrEnabled = true;
    cfg.extraEnv   = {QStringLiteral("DXVK_HUD=fps"), QStringLiteral("PROTON_LOG=1")};
    const Pairs p = launch_env::compose(cfg);
    check("they come after the FSR pairs",
          p.size() == 3 && p.at(0).first == QLatin1String("WINE_FULLSCREEN_FSR")
              && p.at(1).first == QLatin1String("DXVK_HUD")
              && p.at(2).first == QLatin1String("PROTON_LOG"),
          dump(p));

    launch_env::Config overrides;
    overrides.fsrEnabled = true;
    overrides.extraEnv   = {QStringLiteral("WINE_FULLSCREEN_FSR=0")};
    const Pairs o = launch_env::compose(overrides);
    // Applied in order, so the user's entry is the last word.
    check("an extra of the same name wins",
          o.size() == 2 && o.last().first == QLatin1String("WINE_FULLSCREEN_FSR")
              && o.last().second == QLatin1String("0"),
          dump(o));

    launch_env::Config split;
    split.extraEnv = {QStringLiteral("WINEDLLOVERRIDES=d3d11=n,b")};
    const Pairs s = launch_env::compose(split);
    check("the split is at the first = only",
          s.size() == 1 && s.at(0).first == QLatin1String("WINEDLLOVERRIDES")
              && s.at(0).second == QLatin1String("d3d11=n,b"),
          dump(s));

    launch_env::Config junk;
    junk.extraEnv = {QStringLiteral("JUSTANAME"), QStringLiteral("=VALUE"),
                     QStringLiteral("BAD NAME=1"), QStringLiteral("1BAD=1"),
                     QStringLiteral("GOOD_ONE=yes")};
    const Pairs j = launch_env::compose(junk);
    check("malformed entries are dropped",
          j.size() == 1 && j.at(0).first == QLatin1String("GOOD_ONE"), dump(j));

    launch_env::Config spaced;
    spaced.extraEnv = {QStringLiteral("  PADDED  =value")};
    const Pairs sp = launch_env::compose(spaced);
    check("a padded name is trimmed",
          sp.size() == 1 && sp.at(0).first == QLatin1String("PADDED"), dump(sp));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    testTheSwitchIsTriState();
    testStrengthZeroSurvives();
    testModeValidation();
    testCustomModeValidation();
    testModeAndCustomAreMutuallyExclusive();
    testRenderSizeForAPreset();
    testModeListParsing();
    testLargestModeBelow();
    testExtraVariables();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
