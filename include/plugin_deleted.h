#pragma once

// plugin_deleted - the deleted references a TES4-family plugin carries, and
// which of them DynDOLOD stops on.
//
// DynDOLOD 3 stops dead on this, in so many words (its log, 2026-12-16):
//
//   Error: Deleted large references found. The following plugins need to be
//   cleaned with xEdit QuickAutoClean: Update.esm, Dawnguard.esm,
//   HearthFires.esm, ccvsvsse004-beafarmer.esl
//
// The official masters ship with deleted references, every DynDOLOD guide
// says to clean them first, and the user found out eleven minutes into a run.
// A deleted reference is a REFR record with bit 0x20 set in its header flags,
// so the pre-flight can know before DynDOLOD does and name the plugins and the
// records.
//
// But not every deleted reference stops it, and the day's logs say which do.
// DynDOLOD named one reference per plugin it stopped on: all four were in an
// EXTERIOR cell (a worldspace's, including its persistent cell) and all four
// were SKYRIM.ESM's OWN records - trees, statics, markers with FormID index
// 00 - deleted by the plugin. What it let through, in the same hour: eight
// interior deletions in Dragonborn.esm, never cleaned; two Creation Club
// plugins deleting exterior references that belong to Update.esm and
// Dawnguard.esm (noted as "can not resolve cell", not stopped on); and,
// after cleaning, 8 + 8 interior deletions left in the masters. The large
// reference system is the base game's: its lists cover Skyrim.esm's
// references, so those are the ones whose deletion matters. The RNAM lists
// themselves were tried first and do not match (the named references are
// not in them, seven others are), so membership is not what it checks.
// So: deleted, exterior, a record of the game's base master. Nothing else
// is counted towards the verdict; the plain total is kept for the report.
//
// Walks record headers only, never a body: a compressed record is skipped by
// its on-disk size like any other. The file is mapped, not read with seek():
// plugin_strings.cpp measured a seek-per-record walk at 170 s cold on a 21 MB
// plugin, and the four Skyrim masters are 110 MB together.

#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace plugin_deleted {

constexpr int kSampleMax = 8;

struct Report {
    bool        valid = false;    // a readable, walkable TES4-family plugin
    QStringList masters;          // as the TES4 header declares them, in order
    int         deletedRefs  = 0; // REFR records with the deleted flag, of any kind
    int         deletedOther = 0; // any other record type with the flag - informational
    // What DynDOLOD stops on: deleted REFRs in an exterior cell that are the
    // base master's records (any master's, when none was named). The sample
    // is the first kSampleMax, raw FormIDs.
    int                halting = 0;
    QList<quint32>     sample;
    [[nodiscard]] bool dirty() const { return halting > 0; }
};

// The walk over an in-memory image; what the tests feed synthetic plugins to.
// `baseMaster` is the game's own master ("Skyrim.esm"); empty counts a deleted
// exterior reference of any master. A TES3 (Morrowind) image or anything
// shorter than one header is invalid. A truncated file terminates and reports
// what it saw.
Report scanBytes(const char *data, qint64 size, const QString &baseMaster = {});

// Maps `path` and walks it (readAll when mapping fails). Invalid when the file
// cannot be opened or is not a TES4-family plugin.
Report scan(const QString &path, const QString &baseMaster = {});

} // namespace plugin_deleted
