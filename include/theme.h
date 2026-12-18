#pragma once

// theme - global light/dark appearance for the whole application.
//
// The app historically had no global QStyle/QPalette; every widget relied on
// the platform default (a light theme) plus a handful of hardcoded per-widget
// stylesheets.  Dark mode is implemented as an application-wide palette swap
// rather than a giant stylesheet so it covers every standard widget (lists,
// menus, dialogs, inputs) without touching each call site:
//
//   · dark  -> Fusion style + a hand-built dark QPalette
//   · light -> the platform's original style + palette, captured once at
//              startup so "Light mode" restores the exact native look
//
// applyTheme() is idempotent and safe to call live (toolbar toggle) or once at
// startup.  Call captureDefault() exactly once, right after QApplication is
// constructed and before the first applyTheme(), so the light branch has the
// native baseline to restore.
//
// A few toolbar widgets still set explicit colors in their own stylesheets;
// those are made palette-driven (palette(text)/palette(window)) so they follow
// the active theme instead of fighting it.

#include <QColor>
#include <QFont>

namespace theme {

// The font for a log or report view: fixed-pitch, at the size the rest of the
// application is drawn in.
//
// QFont("monospace") alone takes a system default point size - generally 12 -
// and ignores the application font, so on a 4K desktop whose UI font is
// larger the one text that is all content came out visibly smaller than the
// prose around it (2026-12-18, the DynDOLOD run window). Ctrl+wheel still
// zooms a QPlainTextEdit from there.
QFont monospaceFont();

// Remember the platform's default style name + palette as the "light" baseline.
// Call once after QApplication construction, before applyTheme().
void captureDefault();

// Apply dark (Fusion + dark palette) or light (restore captured baseline) to
// the whole application.  Does not persist - the caller owns Settings.
void applyTheme(bool dark);

// Whether the EFFECTIVE window background for the given app theme is dark.
// Dark mode is always dark; "light mode" restores the captured platform
// default, which on a dark desktop theme (Breeze Dark, etc.) is ITSELF dark -
// so a light-mode app there still needs light text, not the near-black it would
// otherwise hard-code.  Reads the captured-once default palette, so it's stable
// across theme toggles (unlike qApp->palette(), which lags a setPalette()).
bool backgroundIsDark(bool darkMode);

// The window background behind backgroundIsDark(): our dark palette's in dark
// mode, the captured platform default's in light mode. For colouring text
// that has to read on it.
QColor windowBackground(bool darkMode);

} // namespace theme
