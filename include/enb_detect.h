#ifndef ENB_DETECT_H
#define ENB_DETECT_H

// Is ENB installed for this game?
//
// ENB is not a mod in the manager's sense. It is a wrapper DLL and a pile of
// .ini files dropped BESIDE the executable, never in Data/, never through a
// mod manager - so every channel this app already has is blind to it. The
// modlist does not list it. fomod_facts answers for Data-relative paths and,
// asked about one above Data, answers Missing with confidence
// (fomod_facts.cpp's miss branch searches only the mod roots and Data). So
// this asks the one question those cannot, by looking where ENB actually is.
//
// -- Why the two-part test ---------------------------------------------
//
// A wrapper DLL alone proves nothing. ENB, ReShade and several other graphics
// hooks all install as d3d11.dll or dxgi.dll beside the exe - dll_overrides.h
// lists exactly those two as generic wrappers for that reason. What separates
// ENB is its own configuration: enbseries.ini, enblocal.ini, or the
// enbseries/ folder of presets. Both halves are required, so a ReShade user
// is not told they run ENB.
//
// -- Why Unknown is a real answer --------------------------------------
//
// A profile whose Data folder never resolved has no game root to look in, and
// "no root" must not read as "no ENB" - the same rule fomod_facts keeps about
// an incomplete picture. Unknown is what keeps the wizard silent instead of
// recommending the wrong half of an ENB question.

#include <QString>

namespace enb_detect {

enum class State {
    Unknown,   // no game root to look in - decide nothing
    Absent,    // looked, and ENB is not there
    Present,   // a wrapper DLL and ENB's own configuration beside it
};

// `gameRoot` is the folder holding the game's executable - DeployFlow::
// gameRoot(). Empty or missing answers Unknown.
State inGameRoot(const QString &gameRoot);

} // namespace enb_detect

#endif // ENB_DETECT_H
