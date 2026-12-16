#pragma once

// plugin_deleted - how many deleted references a TES4-family plugin carries.
//
// DynDOLOD 3 stops dead on this, in so many words (its log, 2026-12-16):
//
//   Error: Deleted large references found. The following plugins need to be
//   cleaned with xEdit QuickAutoClean: Update.esm, Dawnguard.esm,
//   HearthFires.esm, ccvsvsse004-beafarmer.esl
//
// The official masters ship with deleted references, every DynDOLOD guide
// says to clean them first, and the user found out 11 minutes into a run. A
// deleted reference is nothing more than a REFR record with bit 0x20 set in
// its header flags, so the pre-flight can know before DynDOLOD does, and can
// name the plugins and the records, which is what the guided QuickAutoClean
// step then cleans one plugin at a time.
//
// Only REFR counts towards the verdict: that is what DynDOLOD's large
// references are. Deleted records of other types (ACHR, NAVM, ...) are
// counted separately and reported as information, because QuickAutoClean
// fixes those too but DynDOLOD does not care.
//
// Walks record headers only, never a body: a compressed record is skipped by
// its on-disk size like any other. The file is mapped, not read with seek():
// plugin_strings.cpp measured a seek-per-record walk at 170 s cold on a 21 MB
// plugin, and the four Skyrim masters are 110 MB together.

#include <QList>
#include <QString>
#include <QtGlobal>

namespace plugin_deleted {

constexpr int kSampleMax = 8;

struct Report {
    bool           valid       = false; // a readable, walkable TES4-family plugin
    int            deletedRefs = 0;     // REFR records with the deleted flag
    QList<quint32> sample; // the first kSampleMax of them, raw FormIDs, file order
    int deletedOther = 0;  // any other record type with the flag - informational
    [[nodiscard]] bool dirty() const { return deletedRefs > 0; }
};

// The walk over an in-memory image; what the tests feed synthetic plugins to.
// A TES3 (Morrowind) image or anything shorter than one header is invalid. A
// truncated file terminates and reports what it saw.
Report scanBytes(const char *data, qint64 size);

// Maps `path` and walks it (readAll when mapping fails). Invalid when the file
// cannot be opened or is not a TES4-family plugin.
Report scan(const QString &path);

} // namespace plugin_deleted
