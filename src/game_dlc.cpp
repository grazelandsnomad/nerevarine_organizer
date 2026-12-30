#include "game_dlc.h"

#include <QRegularExpression>

namespace game_dlc {
namespace {

// Lower case, every run of non-alphanumerics a single space, a space at each
// end. "Nuka-World" and "Nuka World" become the same, and a needle wrapped in
// spaces then matches whole words only - "Zeta" does not hit "Zetagear".
QString norm(const QString &text)
{
    QString out;
    out.reserve(text.size() + 2);
    out += QLatin1Char(' ');
    for (const QChar c : text) {
        if (c.isLetterOrNumber()) out += c.toLower();
        else if (!out.endsWith(QLatin1Char(' '))) out += QLatin1Char(' ');
    }
    if (!out.endsWith(QLatin1Char(' '))) out += QLatin1Char(' ');
    return out;
}

// The word ending at `at` in an already-normalised string, where `at` is the
// index of a space; empty when the space is the string's own leading one.
QString wordBefore(const QString &hay, int at)
{
    if (at <= 0) return {};
    const int end = hay.lastIndexOf(QLatin1Char(' '), at - 1);
    if (end < 0) return {};
    return hay.mid(end + 1, at - end - 1);
}

bool negates(const QString &word)
{
    static const QStringList kNo{"no", "non", "not", "without", "sans", "excluding"};
    return kNo.contains(word);
}

// Is `needle` in `hay`, both normalised, at least once un-negated?
bool namesIt(const QString &hay, const QString &needle)
{
    const QString pad = norm(needle);
    if (pad.trimmed().isEmpty()) return false;
    int at = hay.indexOf(pad);
    while (at >= 0) {
        if (!negates(wordBefore(hay, at))) return true;
        at = hay.indexOf(pad, at + 1);
    }
    return false;
}

} // namespace

QList<Dlc> forGame(const QString &gameId)
{
    // Skyrim Special Edition and Anniversary Edition are one install with one
    // Data folder; the Legendary Edition sold the three separately, which is
    // exactly when the check earns its keep.
    if (gameId == QLatin1String("skyrimspecialedition")
        || gameId == QLatin1String("skyrimanniversaryedition")
        || gameId == QLatin1String("skyrim")) {
        return {
            {"Dawnguard",  "Dawnguard.esm",   {},                              true},
            {"Hearthfire", "HearthFires.esm", {"Hearthfires", "Hearth Fires"}, true},
            {"Dragonborn", "Dragonborn.esm",  {},                              true},
        };
    }
    if (gameId == QLatin1String("fallout4")) {
        return {
            {"Automatron",           "DLCRobot.esm",       {}},
            {"Wasteland Workshop",   "DLCworkshop01.esm",  {}},
            {"Far Harbor",           "DLCCoast.esm",       {"Far Harbour"}},
            {"Contraptions Workshop","DLCworkshop02.esm",  {"Contraptions"}},
            {"Vault-Tec Workshop",   "DLCworkshop03.esm",  {}},
            {"Nuka-World",           "DLCNukaWorld.esm",   {"Nuka World"}},
        };
    }
    if (gameId == QLatin1String("falloutnewvegas")) {
        return {
            {"Dead Money",           "DeadMoney.esm",         {}},
            {"Honest Hearts",        "HonestHearts.esm",      {}},
            {"Old World Blues",      "OldWorldBlues.esm",     {"OWB"}},
            {"Lonesome Road",        "LonesomeRoad.esm",      {}},
            {"Gun Runners' Arsenal", "GunRunnersArsenal.esm", {"Gun Runners Arsenal", "GRA"}},
            {"Caravan Pack",         "CaravanPack.esm",       {}},
            {"Classic Pack",         "ClassicPack.esm",       {}},
            {"Mercenary Pack",       "MercenaryPack.esm",     {}},
            {"Tribal Pack",          "TribalPack.esm",        {}},
        };
    }
    if (gameId == QLatin1String("fallout3")) {
        return {
            {"Operation: Anchorage", "Anchorage.esm",   {"Operation Anchorage", "Anchorage"}},
            {"The Pitt",             "ThePitt.esm",     {}},
            {"Broken Steel",         "BrokenSteel.esm", {}},
            {"Point Lookout",        "PointLookout.esm",{}},
            {"Mothership Zeta",      "Zeta.esm",        {}},
        };
    }
    return {};
}

bool saysDlc(const QString &text)
{
    const QString hay = norm(text);
    for (const char *claim : {" dlc ", " dlcs ", " add on ", " add ons ",
                              " addon ", " addons ", " expansion ", " expansions "})
        if (hay.contains(QLatin1String(claim))) return true;
    return false;
}

QList<Dlc> namedIn(const QString &text, const QString &context,
                   const QString &gameId)
{
    QList<Dlc> out;
    const QString hay = norm(text);
    if (hay.trimmed().isEmpty()) return out;
    // Only computed where an ambiguous name turns up, which on the Fallout
    // tables is never.
    bool claimKnown = false, claimed = false;

    for (const Dlc &dlc : forGame(gameId)) {
        bool named = namesIt(hay, dlc.name);
        for (const QString &alt : dlc.also)
            if (!named) named = namesIt(hay, alt);
        if (!named) continue;
        if (dlc.ambiguous) {
            if (!claimKnown) {
                claimed    = saysDlc(text) || saysDlc(context);
                claimKnown = true;
            }
            if (!claimed) continue;
        }
        out << dlc;
    }
    return out;
}

} // namespace game_dlc
