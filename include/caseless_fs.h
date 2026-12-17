#pragma once

// caseless_fs - a Windows program's view of a Linux folder: names compared
// without case, path by path.
//
// A mod ships "Meshes/DynDOLOD/lod", another "meshes/dyndolod/LOD", and the
// game reads both as one folder. A Linux filesystem keeps them apart, so a
// check that asks "does this mod have Meshes/DynDOLOD/lod" has to try each
// component against the directory listing. QDir's name filters already
// match without case; it is the directory COMPONENTS this adds.
//
// Pure functions over the disk, nothing else.

#include <QString>
#include <QStringList>

namespace caseless {

// The on-disk path of `rel` (slash-separated) under `root`, or empty when
// no spelling of it exists. The exact spelling wins when it exists.
QString resolve(const QString &root, const QString &rel);

bool exists(const QString &root, const QString &rel);

// The files in the directory `rel` names under `root`, matching the wildcard
// without case, as their names are spelled on disk. Empty when the directory
// is not there.
QStringList files(const QString &root, const QString &rel, const QString &wildcard);

} // namespace caseless
