// Configs a distributor stopped reading where the mod put them.
//
// The profile this exists for, read off the real install: Keyword Item
// Distributor 5.0.1 was in Data/SKSE/Plugins, and five "*_KID.ini" from one
// mod - B.O.O.B.I.E.S (aka Immersive Icons) - sat in Data/ itself, which is
// where that mod ships them and where every KID before 5 read them. The game
// said so at the main menu and named no mod.

#include "kid_check.h"

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>

#include <iostream>

#include "test_harness.h"

namespace {

pe_info::Version version(int major, int minor, int build)
{
    pe_info::Version v;
    v.major = major; v.minor = minor; v.build = build; v.valid = true;
    return v;
}

// A Data/ holding the named files at its top level.
QString dataWith(QTemporaryDir &dir, const QStringList &files)
{
    const QString data = dir.filePath(QStringLiteral("Data"));
    QDir().mkpath(data);
    for (const QString &f : files) {
        QFile out(QDir(data).filePath(f));
        if (!out.open(QIODevice::WriteOnly)) continue;
        out.write("[General]\n");
    }
    return data;
}

const QString kMod = QStringLiteral("B.O.O.B.I.E.S (aka Immersive Icons)");

QHash<QString, QString> ownersFor(const QStringList &files)
{
    QHash<QString, QString> owners;
    for (const QString &f : files) owners.insert(f.toLower(), kMod);
    return owners;
}

const QStringList kReported = {
    QStringLiteral("BOOBIES_CC_Content_KID.ini"),
    QStringLiteral("BOOBIES_GENERAL_ARMOR_KID.ini"),
    QStringLiteral("BOOBIES_GENERAL_KID.ini"),
    QStringLiteral("BOOBIES_ImmersiveIcons_KID.ini"),
    QStringLiteral("BOOBIES_Skyrim_KID.ini"),
};

void testTheProfileThatReportedThis()
{
    std::cout << "\n[kid_check: five configs Data/ no longer gets read from]\n";
    QTemporaryDir dir;
    const QString data = dataWith(dir, kReported);

    const auto f = kid_check::evaluate(
        kid_check::gather(data, ownersFor(kReported), version(5, 0, 1)));

    check("all five are reported", f.stray.size() == 5,
          QString::number(f.stray.size()));
    check("each carries the mod that deployed it",
          !f.stray.isEmpty() && f.stray.first().mod == kMod,
          f.stray.isEmpty() ? QString() : f.stray.first().mod);
    check("and the mod is listed once for the prose",
          f.mods() == QStringList{ kMod }, f.mods().join(", "));
    check("the distributor's own version is carried",
          f.plugin.shortString() == QLatin1String("5.0.1"),
          f.plugin.shortString());
}

void testWhatMustNotFire()
{
    std::cout << "\n[kid_check: when there is nothing to say]\n";

    {   // Version 4 read Data/ itself: these files are where they belong and
        // telling the user to move them would be the wrong advice.
        QTemporaryDir dir;
        const QString data = dataWith(dir, kReported);
        const auto f = kid_check::evaluate(
            kid_check::gather(data, ownersFor(kReported), version(4, 2, 1)));
        check("an older distributor reads Data itself, so nothing is said",
              f.empty());
    }
    {   // No distributor installed: the files do nothing, which is not this
        // check's business.
        QTemporaryDir dir;
        const QString data = dataWith(dir, kReported);
        const auto f = kid_check::evaluate(
            kid_check::gather(data, ownersFor(kReported), pe_info::Version{}));
        check("with no distributor at all there is nothing to report",
              f.empty());
    }
    {   // Already moved: the folder is where version 5 looks.
        QTemporaryDir dir;
        const QString data = dataWith(dir, {});
        const QString folder =
            QDir(data).filePath(QString::fromUtf16(kid_check::kConfigFolder));
        QDir().mkpath(folder);
        for (const QString &f : kReported) {
            QFile out(QDir(folder).filePath(f));
            if (!out.open(QIODevice::WriteOnly)) continue;
            out.write("[General]\n");
        }
        const auto f = kid_check::evaluate(
            kid_check::gather(data, ownersFor(kReported), version(5, 0, 1)));
        check("configs already in the folder are not strays", f.empty());
    }
    {   // An empty Data/.
        QTemporaryDir dir;
        const QString data = dataWith(dir, {});
        check("nothing in Data is nothing to say",
              kid_check::evaluate(
                  kid_check::gather(data, {}, version(5, 0, 1))).empty());
    }
    {   // Other .ini files are not KID's.
        QTemporaryDir dir;
        const QString data = dataWith(dir, { QStringLiteral("SomeMod.ini"),
                                             QStringLiteral("BOOBIES_GENERAL_WEAPONS.ini") });
        check("only *_KID.ini counts",
              kid_check::evaluate(
                  kid_check::gather(data, {}, version(5, 0, 1))).empty());
    }
}

// How a deploy actually puts a file in Data/: a link to the copy in the mod
// library. The listing has to follow one, or this check would see nothing on
// any real profile.
void testTheShapeADeployLeaves()
{
    std::cout << "\n[kid_check: configs as a deploy leaves them, linked]\n";
    QTemporaryDir dir;
    const QString data = dataWith(dir, {});
    const QString lib  = dir.filePath(QStringLiteral("library"));
    QDir().mkpath(lib);

    const QString real = QDir(lib).filePath(QStringLiteral("Linked_KID.ini"));
    { QFile f(real); if (f.open(QIODevice::WriteOnly)) f.write("[General]\n"); }
    QFile::link(real, QDir(data).filePath(QStringLiteral("Linked_KID.ini")));

    // And one whose target is gone - the state between moving a file in the
    // library and the deploy that catches up. The game cannot read it either,
    // so neither does this.
    const QString gone = QDir(lib).filePath(QStringLiteral("Gone_KID.ini"));
    { QFile f(gone); if (f.open(QIODevice::WriteOnly)) f.write("[General]\n"); }
    QFile::link(gone, QDir(data).filePath(QStringLiteral("Gone_KID.ini")));
    QFile::remove(gone);

    const auto f = kid_check::evaluate(
        kid_check::gather(data, {}, version(5, 0, 1)));
    check("a deployed link is read through",
          f.stray.size() == 1
              && f.stray.first().file == QLatin1String("Linked_KID.ini"),
          QString::number(f.stray.size()));
}

void testAFileNoModClaims()
{
    std::cout << "\n[kid_check: a config the manifest does not account for]\n";
    QTemporaryDir dir;
    const QString data = dataWith(dir, { QStringLiteral("Hand_Placed_KID.ini") });
    // No owners: dropped in by hand, or left over from a mod since removed.
    const auto f = kid_check::evaluate(
        kid_check::gather(data, {}, version(5, 0, 1)));
    check("it is still reported", f.stray.size() == 1);
    check("with no mod against it", f.stray.first().mod.isEmpty());
    check("and it does not invent one for the prose", f.mods().isEmpty());
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    testTheProfileThatReportedThis();
    testWhatMustNotFire();
    testTheShapeADeployLeaves();
    testAFileNoModClaims();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
