#pragma once

// Per-game launch environment: the WINE_FULLSCREEN_FSR_* variables GE-Proton's
// fullscreen hack reads, plus any free-form variables the user has added.
//
// Verified by reading GE-Proton10-34's win32u.so:
//
//   - WINE_FULLSCREEN_FSR is an explicit off switch: the first byte is compared
//     against '0'. That matters here. subprocess::childEnvironment() hands the
//     child the organizer's OWN environment, so "off" cannot be expressed by
//     leaving the variable out - something in the ambient environment may
//     already have switched it on. Hence the tri-state in Config::fsrEnabled.
//   - The value is cached in a function-static, read once per process, so none
//     of this can change anything about an already-running game.
//   - WINE_FULLSCREEN_FSR_MODE takes one of four exact lowercase words.
//   - WINE_FULLSCREEN_FSR_STRENGTH is RCAS sharpness, 0 (sharpest) to 5.
//     0 is a real value, so never test a strength for truthiness.
//   - WINE_FULLSCREEN_FSR_CUSTOM_MODE parses "WIDTHxHEIGHT" with a lowercase,
//     case-sensitive 'x'.
//
// The big caveat to pass on to users: FSR only engages when the game asks for a
// FULLSCREEN mode BELOW the display resolution. Borderless, or fullscreen at
// native resolution, and it silently does nothing at all.

#include <QList>
#include <QPair>
#include <QSize>
#include <QString>
#include <QStringList>

#include <optional>

namespace launch_env {

// Exactly what the settings hold. Nothing here has been validated.
struct Config {
    // nullopt = say nothing to Proton; false = send an explicit "0".
    std::optional<bool> fsrEnabled;
    QString             fsrMode;         // "" = leave Proton's default
    int                 fsrStrength = -1; // < 0 = leave Proton's default
    QString             fsrCustomMode;   // "" = none
    QStringList         extraEnv;        // "NAME=VALUE", in the user's order
};

// The four modes win32u accepts, sharpest first: ultra 1.3x, quality 1.5x,
// balanced 1.7x, performance 2.0x. The ratio divides each axis of the output,
// so against 3840x2160 "quality" renders 2560x1440.
QStringList fsrModes();

// Exact and case-sensitive, matching how Proton compares them.
bool isValidMode(const QString &mode);

// What `mode` renders at for a given output size, or an invalid QSize when the
// mode is not one of the four or the output is not known.
//
// `output` must be in REAL pixels. QScreen::size() is in logical ones, so on a
// display with a scale factor it is already divided - passing it straight in
// halved the render resolution again on a 4K screen at scale 2 and produced
// 1280x720 where 2560x1440 was asked for.
QSize renderSizeFor(const QString &mode, const QSize &output);

// "2560x1440". Rejects a capital X, a zero or negative axis, and any trailing
// junk: an unvalidated value reaches a scanf inside the prefix, where a
// malformed render size produces garbage with no diagnostic on this side.
bool isValidCustomMode(const QString &text);

// Every resolution the display reports it can be set to, largest area first.
//
// EMPTY MEANS UNKNOWN, never "none": not every desktop reports modes and the
// probe may be missing, so callers must stay silent on an empty list rather
// than claiming nothing is supported.
//
// This exists because a preset ratio can land on a size the panel does not have.
// Ultra Quality asks for 2954x1662 on a 4K screen, which is not a real mode on
// a typical TV, and the game then falls back to native - leaving FSR nothing
// below the display resolution to upscale, so upscaling silently does nothing.
QList<QSize> displayModes();

// The sizes in a mode listing (kscreen-doctor, wlr-randr). Pure, so the parse is
// testable without a compositor. Deliberately permissive: over-collecting makes
// the caller warn LESS, which is the safe direction for a hint.
QList<QSize> parseModeList(const QString &text);

// The largest of `modes` that is strictly smaller than `output` in both axes, or
// an invalid QSize if there is none. The best a preset could honestly offer.
QSize largestModeBelow(const QList<QSize> &modes, const QSize &output);

// Pure. Ready for subprocess::startDetachedWithEnv, FSR variables first and the
// user's extras last, so an extra of the same name is the one that survives
// QProcessEnvironment::insert().
QList<QPair<QString, QString>> compose(const Config &cfg);

// The stored Config for `gameId`. The only part that touches QSettings.
Config forGame(const QString &gameId);

} // namespace launch_env
