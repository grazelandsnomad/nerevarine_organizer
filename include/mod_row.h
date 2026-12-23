#pragma once

// mod_row - typed reads and writes of the two roles every row check starts
// with: what kind of row this is, and how far along its install is. The
// roles store a string ("mod"/"separator") and an int (0/1/2), which is also
// what the modlist file holds; the string and integer compares that used to
// spell these out at a hundred-odd sites are these calls now. They answer
// for a row handle (a gone or null row answers "no"), for an entry that is
// being built before insertion, and for a model index (the delegate).

#include "modentry.h"
#include "modroles.h"
#include "modrow.h"

#include <QFileInfo>
#include <QLatin1String>
#include <QModelIndex>
#include <QUuid>
#include <QVariant>

namespace mod_row {

inline bool isMod(const ModRow &row)       { return row.isMod(); }
inline bool isSeparator(const ModRow &row) { return row.isSeparator(); }

inline InstallStatus installStatusOf(const ModRow &row)
{
    return InstallStatus(row.entry().installStatus);
}

inline void setInstallStatus(ModRow row, InstallStatus status)
{
    row.setData(ModRole::InstallStatus, int(status));
}

inline bool isInstalled(const ModRow &row)  { return row.isInstalled(); }
inline bool isInstalling(const ModRow &row) { return row.isInstalling(); }

// The row's identity (ModEntry::rowId) for anything that answers later - a
// Nexus reply, a download, a queued install. The model mints it on
// insertion and keeps it for the session; it travels through undo snapshots
// but is never written to disk, so a row rebuilt from the modlist file is a
// new row. Controllers and queues hold this, never the row, and
// MainWindow::rowById turns it back into a row at the moment of use - or
// into nothing, when the row is gone. Null for a null or gone row.
inline QUuid rowId(const ModRow &row)      { return row.isValid() ? row.id() : QUuid(); }
inline QUuid rowIdIfAny(const ModRow &row) { return rowId(row); }

// How to address a row in a map when it may not have a folder yet: its mod
// path, or its row id when there is none.
//
// A row whose install never produced a folder has an empty modPath - the
// modlist line for a failed or queued install carries `name` and no `path` -
// so a path-keyed map cannot hold it, and anything it was part of is dropped
// in silence. That is how "Lux Orbis - Castellano - Spanish" went unmarked
// beside a "Lux Orbis" row with an empty folder, while the identical
// "Lux - Castellano - Spanish" above it was marked (2026-12-20): the names
// had paired, and only the carrying map could not keep the pair.
//
// A row id is a UUID, so a key made this way can never collide with a real
// path, and a map that only ever sees real folders (the translation content
// scan, which reads files) is unaffected by rows that use the fallback.
inline QString stableKey(const ModEntry &e)
{
    return e.modPath.isEmpty() ? e.rowId.toString() : e.modPath;
}

// The same questions asked of an entry that is still being built.
inline bool isMod(const ModEntry &e)       { return e.isMod(); }
inline bool isSeparator(const ModEntry &e) { return e.isSeparator(); }
inline InstallStatus installStatusOf(const ModEntry &e) { return InstallStatus(e.installStatus); }
inline void setInstallStatus(ModEntry &e, InstallStatus status) { e.installStatus = int(status); }
inline bool isInstalled(const ModEntry &e)  { return e.isInstalled(); }
inline bool isInstalling(const ModEntry &e) { return e.isInstalling(); }

// What a typed name means for a row - the one definition, shared by the
// edit dialog, the separator dialog and F2 in the list.
//
// A mod shows its folder name until it is given a custom one, so a name
// equal to the folder (or an empty one) is not a rename but a reset: it
// clears CustomName and the row goes back to showing the folder. A
// separator has no folder to fall back to, so an empty title is refused
// and the row is left as it was.
struct Rename {
    QString  display;      // what the row should show
    QVariant customName;   // CustomName to store; invalid clears it
    bool     apply;        // false: the typed name means "leave it alone"
};

inline Rename renameFor(const ModEntry &e, const QString &typed)
{
    const QString name = typed.trimmed();
    if (isSeparator(e))
        return {name.isEmpty() ? e.displayName : name, QVariant(),
                !name.isEmpty()};
    const QString folder = QFileInfo(e.modPath).fileName();
    if (name.isEmpty() || name == folder)
        return {folder, QVariant(), true};
    return {name, name, true};
}

// And of a model index, for the delegate, which paints from the index.
inline bool isMod(const QModelIndex &index)
{
    return index.data(ModRole::ItemType).toString() == QLatin1String(ItemType::Mod);
}

inline bool isSeparator(const QModelIndex &index)
{
    return index.data(ModRole::ItemType).toString() == QLatin1String(ItemType::Separator);
}

inline InstallStatus installStatusOf(const QModelIndex &index)
{
    return InstallStatus(index.data(ModRole::InstallStatus).toInt());
}

inline bool isInstalled(const QModelIndex &index)
{
    return installStatusOf(index) == InstallStatus::Installed;
}

inline bool isInstalling(const QModelIndex &index)
{
    return installStatusOf(index) == InstallStatus::Installing;
}

} // namespace mod_row
