// One adapter class per game; interface in include/game_adapter.h.
// New game = add a class here + register it in kAdapters below.
// Defaults mean "missing field = not on this storefront / no LOOT / etc.",
// so each class only overrides what differs.

#include "game_adapter.h"
#include "nvrs.h"

#include <algorithm>
#include <memory>
#include <vector>

namespace {

// Seeds for SArchiveList, used ONLY when the ini has none (the launcher
// normally writes one). Wrong entries here would leave the base game's own
// archives unloaded, so a game we cannot state confidently gets no seed and we
// simply never invent the key.
const QStringList kOblivionVanillaBsas = {
    QStringLiteral("Oblivion - Meshes.bsa"),
    QStringLiteral("Oblivion - Textures - Compressed.bsa"),
    QStringLiteral("Oblivion - Sounds.bsa"),
    QStringLiteral("Oblivion - Voices1.bsa"),
    QStringLiteral("Oblivion - Voices2.bsa"),
    QStringLiteral("Oblivion - Misc.bsa"),
};
const QStringList kFalloutNVVanillaBsas = {
    QStringLiteral("Fallout - Textures.bsa"),
    QStringLiteral("Fallout - Textures2.bsa"),
    QStringLiteral("Fallout - Meshes.bsa"),
    QStringLiteral("Fallout - Voices1.bsa"),
    QStringLiteral("Fallout - Sound.bsa"),
    QStringLiteral("Fallout - Misc.bsa"),
};

// -- OpenMW (Morrowind) ------------------------------------------------
// All the OpenMW-specific paths (openmw.cfg sync, plugin parser, BSA
// discovery) gate on isMorrowind(). GOG GOTY is the usual install.
class MorrowindAdapter : public GameAdapter {
public:
    QString     id()                 const override { return QStringLiteral("morrowind"); }
    QString     displayName()        const override { return QStringLiteral("OpenMW (Morrowind)"); }
    QString     defaultModsDirName() const override { return QStringLiteral("nerevarine_mods"); }
    QList<GogLayout> gogLayouts()    const override { return {
        {"The Elder Scrolls III Morrowind GOTY", "Morrowind.exe", ""},
        {"Morrowind",                            "Morrowind.exe", ""},
    }; }
    QStringList lutrisTokens()       const override { return {"morrowind"}; }
    QString     lootSlug()           const override { return QStringLiteral("OpenMW"); }
    bool        isMorrowind()        const override { return true; }
    LoadOrderStyle loadOrderStyle()  const override { return LoadOrderStyle::OpenMW; }
    bool        pinned()             const override { return true; }
    bool        builtin()            const override { return true; }
};

// -- Bethesda titles ---------------------------------------------------

// Skyrim ships as three things people mod separately, so there are three
// adapters. They are NOT interchangeable profiles of one game:
//
//   Special Edition   64-bit 2016 remaster, SkyrimSE.exe, runtime 1.5.97
//   Anniversary Ed.   the same install updated to 1.6.x + Creation Club
//   Legendary/Oldrim  32-bit 2011 original, TESV.exe, its own everything
//
// SE and AE share an engine, an exe, a Steam app and a Nexus section; LE
// shares none of them. What splits SE from AE is the runtime version, and
// that is exactly what mods are built against - a 1.5.97 SKSE plugin does
// not load on 1.6.x and vice versa - so they get separate profiles (mods
// dir, modlist, load order, forbidden list) rather than one shared one.
class SkyrimSpecialEditionAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("skyrimspecialedition"); }
    QString displayName() const override { return QStringLiteral("Skyrim Special Edition"); }
    QString steamAppId()  const override { return QStringLiteral("489830"); }
    SteamLayout steamLayout() const override {
        return {"Skyrim Special Edition", "SkyrimSE.exe", "SkyrimSELauncher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"The Elder Scrolls V Skyrim Special Edition", "SkyrimSE.exe", "SkyrimSELauncher.exe"},
        {"Skyrim Special Edition",                     "SkyrimSE.exe", "SkyrimSELauncher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"skyrim", "special"}; }
    QString lootSlug()         const override { return QStringLiteral("Skyrim Special Edition"); }
    LoadOrderStyle loadOrderStyle() const override { return LoadOrderStyle::AsteriskPluginsTxt; }
    QString dataSubdir()       const override { return QStringLiteral("Data"); }
    QString localAppDataName() const override { return QStringLiteral("Skyrim Special Edition"); }
    QString myGamesName()      const override { return QStringLiteral("Skyrim Special Edition"); }
    QString prefsIniName()     const override { return QStringLiteral("SkyrimPrefs.ini"); }
    QStringList scriptExtenderLoaders() const override { return {QStringLiteral("skse64_loader.exe")}; }
    // Fully classified for deploy, so hiding it behind "Show all games"
    // only made working support undiscoverable (same call as Fallout 4).
    bool    pinned()           const override { return true; }

    // SE and AE are one install, one folder and one SkyrimSE.exe. Only that
    // exe's own FileVersion separates them, so both adapters pay for the
    // read (once between them - the path is the same) rather than each
    // claiming to be installed whenever the other is.
    bool editionNeedsRuntime() const override { return true; }
    // SE is the 1.5.97 line: anything below 1.6 is this edition.
    bool editionMatchesRuntime(const pe_info::Version &v) const override {
        if (!v.valid) return true;      // unreadable: do not hide either one
        return v.major < 1 || (v.major == 1 && v.minor < 6);
    }
};

// Anniversary Edition is not a separate install: it is Special Edition
// patched to 1.6.x with the Creation Club content bought on top (the AE
// Upgrade is DLC against the same Steam app, in the same folder, run from
// the same SkyrimSE.exe). Everything that faces the outside world is
// therefore SE's and is inherited unchanged: the Steam/GOG layouts, the
// LOOT slug, the Proton prefix dirs, the '*'-prefixed Plugins.txt, SKSE64.
//
// Nexus has no AE section either - AE mods are filed under
// skyrimspecialedition - hence the nexusDomain() override, which is the
// one place a bare id() would have produced a dead URL.
//
// It earns its own profile anyway. Half the SE scene is pinned to 1.5.97
// and half to 1.6.x, each needs its own SKSE build and its own versions of
// most SKSE mods, and people who mod both keep two copies of the game.
// One shared profile would mean one mods dir and one load order for both.
class SkyrimAnniversaryEditionAdapter : public SkyrimSpecialEditionAdapter {
public:
    QString id()          const override { return QStringLiteral("skyrimanniversaryedition"); }
    QString displayName() const override { return QStringLiteral("Skyrim Anniversary Edition"); }
    // Deliberately NOT id(): there is no such Nexus domain.
    QString nexusDomain() const override { return QStringLiteral("skyrimspecialedition"); }
    // The other half of SE's rule: AE is the 1.6-and-up line. Together the
    // two cover every version, so exactly one of them claims a given install
    // - except an unreadable exe, which both accept rather than hide Skyrim
    // altogether.
    bool editionMatchesRuntime(const pe_info::Version &v) const override {
        if (!v.valid) return true;
        return v.major > 1 || (v.major == 1 && v.minor >= 6);
    }
};

// The 2011 original - Legendary Edition, "Oldrim" to the modding scene.
// A different engine from SE/AE (32-bit, TESV.exe), its own Steam app, its
// own Nexus section, its own LOOT game, its own config dirs, and 32-bit
// SKSE. Nothing is shared with SE/AE but the word "Skyrim".
//
// Deliberately left unclassified for deployment (no loadOrderStyle, no
// dataSubdir), so the Deploy actions stay hidden while profiles, modlists,
// downloads, LOOT and launching all work - the same posture as Enderal's
// LE-engine original. Oldrim encodes load order in a THIRD scheme this app
// has no writer for: plugins.txt holds the active set and loadorder.txt
// holds the order, both in AppData/Local/Skyrim, rather than the file
// mtimes of the Gamebryo titles or SE's '*'-prefixed lines. Classifying it
// as either existing style would deploy the mods and then load them in the
// wrong order, which is worse than not offering the button.
class SkyrimAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("skyrim"); }
    QString displayName() const override { return QStringLiteral("Skyrim Legendary Edition (Oldrim)"); }
    QString steamAppId()  const override { return QStringLiteral("72850"); }
    SteamLayout steamLayout() const override {
        return {"Skyrim", "TESV.exe", "SkyrimLauncher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"The Elder Scrolls V Skyrim Legendary Edition", "TESV.exe", "SkyrimLauncher.exe"},
        {"Skyrim Legendary Edition",                     "TESV.exe", "SkyrimLauncher.exe"},
        {"Skyrim",                                        "TESV.exe", "SkyrimLauncher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"skyrim"}; }
    QString lootSlug()         const override { return QStringLiteral("Skyrim"); }
    // Recorded for whoever classifies this engine later; inert until then,
    // since every consumer of these bails on an empty dataSubdir().
    QString localAppDataName() const override { return QStringLiteral("Skyrim"); }
    QString myGamesName()      const override { return QStringLiteral("Skyrim"); }
    // No prefsIniName: LE has a SkyrimPrefs.ini too, but the tuner's key set
    // is verified against SE's only, and it WRITES the file. Turning it on
    // here would be guessing into the user's config.

    // 32-bit SKSE, a different binary from SE/AE's skse64_loader.exe.
    QStringList scriptExtenderLoaders() const override { return {QStringLiteral("skse_loader.exe")}; }
    bool    pinned()           const override { return true; }
};

// Enderal ships as its own free Steam app bundling the Skyrim engine, with its
// own My Games / AppData dirs - a first-class game here, not a Skyrim profile.
// The ids deliberately equal the Nexus game domains (enderal /
// enderalspecialedition): that's what an nxm:// link carries as its host and
// what the Wabbajack import table in mainwindow_import.cpp emits, so downloads
// route with no extra mapping.
class EnderalSEAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("enderalspecialedition"); }
    QString displayName() const override { return QStringLiteral("Enderal Special Edition"); }
    QString steamAppId()  const override { return QStringLiteral("976620"); }
    SteamLayout steamLayout() const override {
        return {"Enderal Special Edition", "SkyrimSE.exe", "Enderal Launcher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Enderal Special Edition", "SkyrimSE.exe", "Enderal Launcher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"enderal", "special"}; }
    QString lootSlug()         const override { return QStringLiteral("Enderal Special Edition"); }
    bool    pinned()           const override { return true; }
    // SE engine, so it mirrors Skyrim Special Edition exactly: '*'-prefixed
    // Plugins.txt in its own AppData dir, loose files and name-matched BSAs
    // load natively (no archiveConfig), SKSE64 as the script extender.
    LoadOrderStyle loadOrderStyle() const override { return LoadOrderStyle::AsteriskPluginsTxt; }
    QString dataSubdir()       const override { return QStringLiteral("Data"); }
    QString localAppDataName() const override { return QStringLiteral("Enderal Special Edition"); }
    QString myGamesName()      const override { return QStringLiteral("Enderal Special Edition"); }
    QStringList scriptExtenderLoaders() const override { return {QStringLiteral("skse64_loader.exe")}; }
};

class EnderalAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("enderal"); }
    QString displayName() const override { return QStringLiteral("Enderal: Forgotten Stories"); }
    QString steamAppId()  const override { return QStringLiteral("933480"); }
    SteamLayout steamLayout() const override {
        return {"Enderal", "TESV.exe", "Enderal Launcher.exe"};
    }
    QStringList lutrisTokens() const override { return {"enderal"}; }
    QString lootSlug()         const override { return QStringLiteral("Enderal"); }
    bool    pinned()           const override { return true; }
    // LE engine: like classic Skyrim above, its plugins.txt scheme has no
    // deploy classification here yet, so profiles/modlists/downloads/LOOT work
    // but the Deploy actions stay hidden.
};

// Starfield shares Skyrim SE / FO4's load-order model: Plugins.txt order IS the
// load order, active entries '*'-prefixed. So classifying it is enough - the
// deploy path, the Plugins.txt writer and the Proton prefix resolvers are all
// generic over the fields below.
//
// Not done, and not a blocker: pluginparser only understands TES3 headers, so
// Starfield plugins carry no master metadata. Master satisfaction and
// missing-master suppression are gated on isMorrowind(), and mastersFirst()
// orders by file extension, so nothing downstream needs the parse.
class StarfieldAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("starfield"); }
    QString displayName() const override { return QStringLiteral("Starfield"); }
    QString steamAppId()  const override { return QStringLiteral("1716740"); }
    SteamLayout steamLayout() const override {
        return {"Starfield", "Starfield.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"starfield"}; }
    QString lootSlug()         const override { return QStringLiteral("Starfield"); }
    bool    pinned()           const override { return true; }
    LoadOrderStyle loadOrderStyle() const override { return LoadOrderStyle::AsteriskPluginsTxt; }
    QString dataSubdir()       const override { return QStringLiteral("Data"); }
    QString localAppDataName() const override { return QStringLiteral("Starfield"); }
    QString myGamesName()      const override { return QStringLiteral("Starfield"); }
    ArchiveConfig archiveConfig() const override {
        return { ArchiveConfig::Style::ModernCustomIni,
                 QStringLiteral("StarfieldCustom.ini"), QStringLiteral(".ba2"),
                 {}, /*createIfMissing=*/true };
    }
    QStringList scriptExtenderLoaders() const override { return {QStringLiteral("sfse_loader.exe")}; }
};

class OblivionAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("oblivion"); }
    QString displayName() const override { return QStringLiteral("Oblivion"); }
    QString steamAppId()  const override { return QStringLiteral("22330"); }
    SteamLayout steamLayout() const override {
        return {"Oblivion", "Oblivion.exe", "OblivionLauncher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"The Elder Scrolls IV Oblivion GOTY Deluxe", "Oblivion.exe", "OblivionLauncher.exe"},
        {"The Elder Scrolls IV Oblivion GOTY",        "Oblivion.exe", "OblivionLauncher.exe"},
        {"The Elder Scrolls IV Oblivion",             "Oblivion.exe", "OblivionLauncher.exe"},
        {"Oblivion",                                   "Oblivion.exe", "OblivionLauncher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"oblivion"}; }
    QString lootSlug()         const override { return QStringLiteral("Oblivion"); }
    // Pinned so an Oblivion profile can be made and deployment (experimental) tested.
    bool    pinned()           const override { return true; }
    // OG Oblivion: load order is file-mtime in Data/, active set in Plugins.txt.
    LoadOrderStyle loadOrderStyle() const override { return LoadOrderStyle::TimestampPluginsTxt; }
    QString dataSubdir()       const override { return QStringLiteral("Data"); }
    QString localAppDataName() const override { return QStringLiteral("Oblivion"); }
    QString myGamesName()      const override { return QStringLiteral("Oblivion"); }
    // OBSE (xOBSE preferred). Steam auto-loads it; these are for launching
    // the exe directly (GOG/manual).
    QStringList scriptExtenderLoaders() const override {
        return {QStringLiteral("xobse_loader.exe"), QStringLiteral("obse_loader.exe")};
    }
    ArchiveConfig archiveConfig() const override {
        return { ArchiveConfig::Style::GamebryoArchiveList,
                 QStringLiteral("Oblivion.ini"), QStringLiteral(".bsa"),
                 kOblivionVanillaBsas, /*createIfMissing=*/false };
    }
};

// Oblivion Remastered: the original engine running inside Unreal 5. Measured
// on a Steam install (app 2623190):
//
//   Oblivion Remastered/OblivionRemastered.exe              launcher stub
//   .../OblivionRemastered/Binaries/Win64/                   real exe, OBSE64
//   .../OblivionRemastered/Content/Dev/ObvData/Data/         .esm/.esp/.bsa
//   .../Data/Plugins.txt                                     the load order
//   .../OblivionRemastered/Content/Paks/~mods/               Unreal .pak mods
//
// Plugins.txt is the odd one out: it sits in Data/, it is a plain CRLF list in
// load order, and it already names Oblivion.esm, the DLCs and the remaster's
// own AltarESPMain.esp - written over with only the mods' plugins, the game
// would lose its own. See LoadOrderStyle::PlainListPluginsTxt.
class OblivionRemasteredAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("oblivionremastered"); }
    QString displayName() const override { return QStringLiteral("Oblivion Remastered"); }
    QString lootSlug()    const override { return QStringLiteral("Oblivion Remastered"); }
    QString steamAppId()  const override { return QStringLiteral("2623190"); }
    SteamLayout steamLayout() const override {
        return {"Oblivion Remastered", "OblivionRemastered.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"oblivion", "remastered"}; }
    bool    pinned()           const override { return true; }
    LoadOrderStyle loadOrderStyle() const override { return LoadOrderStyle::PlainListPluginsTxt; }
    QString dataSubdir() const override {
        return QStringLiteral("OblivionRemastered/Content/Dev/ObvData/Data");
    }
    QString gameRootFromData() const override { return QStringLiteral("../../../../.."); }
    QString pakModsSubdir() const override {
        return QStringLiteral("OblivionRemastered/Content/Paks/~mods");
    }
    QString extenderPluginsSubdir() const override {
        return QStringLiteral("OblivionRemastered/Binaries/Win64/OBSE");
    }
    bool    pluginsTxtInDataDir() const override { return true; }
    QString myGamesName() const override { return QStringLiteral("Oblivion Remastered"); }
    QStringList scriptExtenderLoaders() const override {
        return {QStringLiteral("OblivionRemastered/Binaries/Win64/obse64_loader.exe")};
    }
};

class Fallout3Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("fallout3"); }
    QString displayName() const override { return QStringLiteral("Fallout 3"); }
    QString steamAppId()  const override { return QStringLiteral("22370"); }
    SteamLayout steamLayout() const override {
        // Locator strips the trailing " goty" via a .chop(5) fallback.
        return {"Fallout 3 goty", "Fallout3.exe", "Fallout3Launcher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Fallout 3 GOTY",                       "Fallout3.exe", "Fallout3Launcher.exe"},
        {"Fallout 3 Game of the Year Edition",   "Fallout3.exe", "Fallout3Launcher.exe"},
        {"Fallout 3",                            "Fallout3.exe", "Fallout3Launcher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"fallout", "3"}; }
    QString lootSlug()         const override { return QStringLiteral("Fallout3"); }
    LoadOrderStyle loadOrderStyle() const override { return LoadOrderStyle::TimestampPluginsTxt; }
    QString dataSubdir()       const override { return QStringLiteral("Data"); }
    QString localAppDataName() const override { return QStringLiteral("Fallout3"); }
    QString myGamesName()      const override { return QStringLiteral("Fallout3"); }
    ArchiveConfig archiveConfig() const override {
        return { ArchiveConfig::Style::GamebryoArchiveList,
                 QStringLiteral("Fallout.ini"), QStringLiteral(".bsa"),
                 {}, /*createIfMissing=*/false };
    }
    QStringList scriptExtenderLoaders() const override { return {QStringLiteral("fose_loader.exe")}; }
};

class Fallout4Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("fallout4"); }
    QString displayName() const override { return QStringLiteral("Fallout 4"); }
    QString steamAppId()  const override { return QStringLiteral("377160"); }
    SteamLayout steamLayout() const override {
        return {"Fallout 4", "Fallout4.exe", "Fallout4Launcher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Fallout 4", "Fallout4.exe", "Fallout4Launcher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"fallout", "4"}; }
    QString lootSlug()         const override { return QStringLiteral("Fallout4"); }
    LoadOrderStyle loadOrderStyle() const override { return LoadOrderStyle::AsteriskPluginsTxt; }
    QString dataSubdir()       const override { return QStringLiteral("Data"); }
    QString localAppDataName() const override { return QStringLiteral("Fallout4"); }
    QString myGamesName()      const override { return QStringLiteral("Fallout4"); }
    ArchiveConfig archiveConfig() const override {
        return { ArchiveConfig::Style::ModernCustomIni,
                 QStringLiteral("Fallout4Custom.ini"), QStringLiteral(".ba2"),
                 {}, /*createIfMissing=*/true };
    }
    // Pinned: it is fully classified, so hiding it behind "Show all games"
    // only made working support undiscoverable.
    bool    pinned()           const override { return true; }
    QStringList scriptExtenderLoaders() const override { return {QStringLiteral("f4se_loader.exe")}; }
};

class FalloutNVAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("falloutnewvegas"); }
    QString displayName() const override { return QStringLiteral("Fallout: New Vegas"); }
    QString steamAppId()  const override { return QStringLiteral("22380"); }
    SteamLayout steamLayout() const override {
        return {"Fallout New Vegas", "FalloutNV.exe", "FalloutNVLauncher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Fallout New Vegas Ultimate Edition", "FalloutNV.exe", "FalloutNVLauncher.exe"},
        {"Fallout New Vegas",                   "FalloutNV.exe", "FalloutNVLauncher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"fallout", "new", "vegas"}; }
    QString lootSlug()         const override { return QStringLiteral("FalloutNV"); }
    // Nexus files the game under newvegas - every mod page and nxm:// link
    // says so - not under this id. The id stays as it is: settings, modlist
    // file names and MO2 imports are keyed by it, and findByNexusDomain still
    // answers to it first.
    QString nexusDomain()      const override { return QStringLiteral("newvegas"); }
    bool    pinned()           const override { return true; }
    LoadOrderStyle loadOrderStyle() const override { return LoadOrderStyle::TimestampPluginsTxt; }
    QString dataSubdir()       const override { return QStringLiteral("Data"); }
    QString localAppDataName() const override { return QStringLiteral("FalloutNV"); }
    QString myGamesName()      const override { return QStringLiteral("FalloutNV"); }
    ArchiveConfig archiveConfig() const override {
        return { ArchiveConfig::Style::GamebryoArchiveList,
                 QStringLiteral("Fallout.ini"), QStringLiteral(".bsa"),
                 kFalloutNVVanillaBsas, /*createIfMissing=*/false };
    }
    QStringList scriptExtenderLoaders() const override { return {QStringLiteral("nvse_loader.exe")}; }
};

// Fallout: New Vegas played through nv-rs (github.com/slaterain/nv-rs): the
// game's own program translated into Rust, a native Linux binary pointed at
// the same install. One adapter over the same Steam app, folder and
// FalloutNV.exe as FalloutNVAdapter, so everything about where the game is,
// and the whole deploy - links into Data/, Plugins.txt in the Proton prefix,
// the archive list - comes from the parent: nv-rs's --mod-manager reads a mod
// manager's game from exactly those places (nvrs.h). What differs is what runs
// the result: Start runs play.sh --mod-manager, there is no Windows launcher
// to offer, no nvse_loader.exe to prefer (the script extender is built in),
// and the engine's Fallout.ini is in nv-rs's own folder rather than the prefix.
class FalloutNVRsAdapter : public FalloutNVAdapter {
public:
    QString id()          const override { return nvrs::gameId(); }
    QString displayName() const override { return QStringLiteral("Fallout: New Vegas (nv-rs)"); }
    bool    isNvRs()      const override { return true; }
    bool    hasLauncher() const override { return false; }
    QStringList scriptExtenderLoaders() const override { return {}; }
    QString nativeIniDir() const override { return nvrs::managerIniDir(); }
    // "Found on this machine" only where the engine is: the game files alone
    // are vanilla Fallout: New Vegas's, which has an entry of its own.
    bool    runtimePresent() const override { return nvrs::installed(); }
};

// GOG-only Fallout 4 release with the London mod pre-applied. Empty
// steamAppId so we don't pop a "buy on Steam" prompt; hasLauncher() false
// hides the Steam launcher button.
class FalloutLondonAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("falloutlondon"); }
    QString displayName() const override { return QStringLiteral("Fallout: London"); }
    SteamLayout steamLayout() const override {
        // Wabbajack-style installs sometimes reuse Fallout 4's Steam dir;
        // let the locator find it even though we don't launch via Steam.
        return {"Fallout 4", "Fallout4.exe", "Fallout4Launcher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Fallout London", "Fallout4.exe", "Fallout4Launcher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"fallout", "london"}; }
    bool        hasLauncher()  const override { return false; }
};

// -- Skyrim total conversions (run on the SE engine) -------------------
// Both run on Skyrim Special Edition / Anniversary Edition and draw their
// engine, shader, UI and SKSE mods from Nexus's skyrimspecialedition domain.
// Classified for full SE deployment (AsteriskPluginsTxt, Data/, SKSE64); when
// pointed at the same Skyrim install as an SE/AE profile, gamesSharingDataDir()
// guards against overlapping deployments.
class SkywindAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("skywind"); }
    QString displayName() const override { return QStringLiteral("Skywind"); }
    QString nexusDomain() const override { return QStringLiteral("skyrimspecialedition"); }
    QString steamAppId()  const override { return QStringLiteral("489830"); } // SSE
    SteamLayout steamLayout() const override {
        return {"Skyrim Special Edition", "SkyrimSE.exe", "SkyrimSELauncher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"The Elder Scrolls V Skyrim Special Edition", "SkyrimSE.exe", "SkyrimSELauncher.exe"},
        {"Skyrim Special Edition",                     "SkyrimSE.exe", "SkyrimSELauncher.exe"},
    }; }
    QString lootSlug()         const override { return QStringLiteral("Skyrim Special Edition"); }
    LoadOrderStyle loadOrderStyle() const override { return LoadOrderStyle::AsteriskPluginsTxt; }
    QString dataSubdir()       const override { return QStringLiteral("Data"); }
    QString localAppDataName() const override { return QStringLiteral("Skyrim Special Edition"); }
    QString myGamesName()      const override { return QStringLiteral("Skyrim Special Edition"); }
    QString prefsIniName()     const override { return QStringLiteral("SkyrimPrefs.ini"); }
    QStringList scriptExtenderLoaders() const override { return {QStringLiteral("skse64_loader.exe")}; }
};

class SkyblivionAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("skyblivion"); }
    QString displayName() const override { return QStringLiteral("Skyblivion"); }
    QString nexusDomain() const override { return QStringLiteral("skyrimspecialedition"); }
    QString steamAppId()  const override { return QStringLiteral("489830"); } // SSE
    SteamLayout steamLayout() const override {
        return {"Skyrim Special Edition", "SkyrimSE.exe", "SkyrimSELauncher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"The Elder Scrolls V Skyrim Special Edition", "SkyrimSE.exe", "SkyrimSELauncher.exe"},
        {"Skyrim Special Edition",                     "SkyrimSE.exe", "SkyrimSELauncher.exe"},
    }; }
    QString lootSlug()         const override { return QStringLiteral("Skyrim Special Edition"); }
    LoadOrderStyle loadOrderStyle() const override { return LoadOrderStyle::AsteriskPluginsTxt; }
    QString dataSubdir()       const override { return QStringLiteral("Data"); }
    QString localAppDataName() const override { return QStringLiteral("Skyrim Special Edition"); }
    QString myGamesName()      const override { return QStringLiteral("Skyrim Special Edition"); }
    QString prefsIniName()     const override { return QStringLiteral("SkyrimPrefs.ini"); }
    QStringList scriptExtenderLoaders() const override { return {QStringLiteral("skse64_loader.exe")}; }
};

// -- CD Projekt RED ----------------------------------------------------
// Cyberpunk 2077 is not a Data/ game: its mods overlay the install folder
// itself - archive/pc/mod/ for the REDengine archives nearly every mod ships,
// r6/scripts/ (redscript), red4ext/plugins/ and bin/x64/plugins/ (Cyber
// Engine Tweaks), mods/ (REDmod). The exe sits two levels down in bin/x64/,
// so as with Gothic II the deploy target is ABOVE the exe's folder and is
// overlaid as-is; unlike Gothic II the game root IS that folder, so
// gameRootFromData is "." and the exe check and the Proton prefix hang off
// it. The wrapper DLLs the mod loaders ship (RED4ext's winmm.dll, CET's
// version.dll) sit beside the exe in bin/x64/, which is where the
// DLL-override pass is told to look (bethesdaRegisterDllOverrides).
//
// Pinned since 0.76: run against a real install at last, a GOG copy through
// Heroic. What that proved is the finding half - the store scan matches the
// install, the exe resolves, the deploy target lands on the install root, the
// override app dir comes out as bin/x64 - and it is what found the prefix
// lookup being Steam-only. Still unproven: the overlay on real mod archives
// and the override write itself, which needs a prefix that exists.
class Cyberpunk2077Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("cyberpunk2077"); }
    QString displayName() const override { return QStringLiteral("Cyberpunk 2077"); }
    QString steamAppId()  const override { return QStringLiteral("1091500"); }
    // REDprelauncher is the launcher, as SkyrimSELauncher is for Skyrim: it
    // shows a window, then starts the game. Naming it here is what makes
    // Start and Launcher mean different things for this game - and what makes
    // the Launcher button appear at all, since it is hidden for a profile
    // whose layouts name no launcher. Both stores ship it at the game root.
    SteamLayout steamLayout() const override {
        return {"Cyberpunk 2077", "bin/x64/Cyberpunk2077.exe", "REDprelauncher.exe"};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Cyberpunk 2077", "bin/x64/Cyberpunk2077.exe", "REDprelauncher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"cyberpunk"}; }
    QString          dataSubdir() const override { return QStringLiteral("../.."); }
    bool             overlayDeploy() const override { return true; }
    QString          gameRootFromData() const override { return QStringLiteral("."); }
    // A bare .archive is the commonest shape a mod for this game comes in, and
    // the engine only reads archive/pc/mod. Same for a loose .reds, which
    // redscript only reads from r6/scripts.
    QString          looseArchiveSubdir() const override { return QStringLiteral("archive/pc/mod"); }
    QString          looseScriptSubdir()  const override { return QStringLiteral("r6/scripts"); }
    QStringList      gameFolders() const override
    {
        return {"archive", "r6", "red4ext", "mods", "bin", "engine"};
    }
    bool             pinned() const override { return true; }
};

// -- Hangar 13 ----------------------------------------------------------
// Mafia III is played as its Definitive Edition everywhere: Steam app 360430
// became the DE in 2020 for everyone who owned the original, and GOG sells
// only the DE. The game reads its assets out of .sds archives under
// sds_retail/, and nearly every mod is a copy of that tree with some of them
// replaced - "copy sds_retail into your Mafia III folder, replace when asked" -
// so the install folder is overlaid as-is. The exe sits at its root
// (dataSubdir "."), which is also the game root: gameRootFromData is "." as
// for Cyberpunk, since the default ".." would name steamapps/common. Writing
// over the game's own files is what the deploy's displaced-file backup is
// for; undeploy puts the originals back.
//
// Nexus has no mod-manager integration for it, so there is no Mod Manager
// Download button and every file there is a manual download.
//
// Built against a fake install: nobody here owns the game yet, so it stays
// unpinned until one has been through it. The layouts are community reports
// (Steam's "Mafia III" folder with the exe at its root, GOG's "Mafia III
// Definitive Edition"), not something read off an install.
class Mafia3Adapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("mafia3"); }
    QString displayName() const override
    {
        return QStringLiteral("Mafia III: Definitive Edition");
    }
    QString     steamAppId() const override { return QStringLiteral("360430"); }
    SteamLayout steamLayout() const override
    {
        return {"Mafia III", "Mafia3DefinitiveEdition.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override
    {
        return {
            {"Mafia III Definitive Edition", "Mafia3DefinitiveEdition.exe", ""},
        };
    }
    // Lutris names a config after the game's slug ("mafia-iii-definitive-
    // edition-<n>.yml"); "mafia-iii" cannot match Mafia II's.
    QStringList lutrisTokens() const override { return {"mafia-iii"}; }
    bool        manualDownloadsOnly() const override { return true; }
    QString     dataSubdir() const override { return QStringLiteral("."); }
    QString     gameRootFromData() const override { return QStringLiteral("."); }
    // Nexus files the Definitive Edition's mods - its auto-loading ScriptHook
    // among them - in a section of their own, numbered from 1 like mafia3's.
    QStringList nexusDomainAliases() const override
    {
        return {QStringLiteral("mafia3definitiveedition")};
    }
    // A mod that replaces one archive often ships just that file, to be put
    // "in sds_retail/tables"; it goes where the game keeps its own.
    NameRoute vanillaNameRoute() const override
    {
        return {QStringLiteral(".sds"), QStringLiteral("sds_retail")};
    }
    // Greavesy's ScriptHook (mafia3 section): unpacked into the game folder,
    // and its launcher run once a save has loaded. The Definitive Edition's
    // auto-loading one needs nothing here - it loads as a DLL beside the exe.
    QString scriptHookLauncher() const override
    {
        return QStringLiteral("M3ScripthookLauncher.exe");
    }
};

// Mafia: Definitive Edition, the 2020 remake, runs on Mafia III's engine and
// keeps the same layout: .sds archives under sds_retail/, the exe at the
// install root, and mods that are a copy of that tree. So it deploys exactly
// as Mafia III does. Its Nomad Group ScriptHook loads by itself as a
// dinput8.dll beside the exe, which the Proton DLL overrides already cover, so
// there is no launcher to start.
//
// Each Mafia here is its own install with its own Nexus section, so none of
// them borrows another's. None has a Vortex extension, so every file is a
// manual download. No Lutris tokens: the title matcher ignores "definitive"
// and "edition", so any token for this game would also claim the other
// Mafias' configs.
//
// Built against a fake install, like Mafia III. The folder and exe names come
// from Steam's app config, not from a real install.
class MafiaDEAdapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("mafiadefinitiveedition"); }
    QString displayName() const override
    {
        return QStringLiteral("Mafia: Definitive Edition");
    }
    QString     steamAppId() const override { return QStringLiteral("1030840"); }
    SteamLayout steamLayout() const override
    {
        return {"Mafia Definitive Edition", "mafiadefinitiveedition.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override
    {
        return {
            {"Mafia Definitive Edition", "mafiadefinitiveedition.exe", ""},
        };
    }
    bool      manualDownloadsOnly() const override { return true; }
    QString   dataSubdir() const override { return QStringLiteral("."); }
    QString   gameRootFromData() const override { return QStringLiteral("."); }
    NameRoute vanillaNameRoute() const override
    {
        return {QStringLiteral(".sds"), QStringLiteral("sds_retail")};
    }
};

// Mafia II, the 2010 original and the 2020 Definitive Edition. Steam no longer
// sells the original on its own, but DE buyers get it too, and it is a
// separate install with a separate Nexus section. Both keep the exe in pc/
// and their archives as .sds files under pc/ (pc/sds/...). Mods are pc/
// and edit/ trees copied over the install folder, so the deploy goes to the
// install root, two levels up from the exe's folder: dataSubdir "..",
// overlaid as-is, and the game root is that same folder. A mod that ships a
// bare .sds goes where the game keeps its own file of that name under pc/.
//
// Neither has a GOG layout. GOG sells Mafia II's DE only as a pack whose
// folder name we don't know, so a GOG copy is located by hand. No Lutris
// tokens: "mafia-ii" is part of both Mafia III's and the DE's names, and the
// matcher ignores "definitive" and "edition".
//
// Built against fake installs. The layouts come from Steam's app config.
class Mafia2AdapterBase : public GameAdapter {
public:
    bool      deployProven() const override { return false; }
    bool      manualDownloadsOnly() const override { return true; }
    QString   dataSubdir() const override { return QStringLiteral(".."); }
    bool      overlayDeploy() const override { return true; }
    QString   gameRootFromData() const override { return QStringLiteral("."); }
    NameRoute vanillaNameRoute() const override
    {
        return {QStringLiteral(".sds"), QStringLiteral("pc")};
    }
};

class Mafia2Adapter : public Mafia2AdapterBase {
public:
    QString     id() const override { return QStringLiteral("mafia2"); }
    QString     displayName() const override { return QStringLiteral("Mafia II"); }
    QString     steamAppId() const override { return QStringLiteral("50130"); }
    SteamLayout steamLayout() const override { return {"Mafia II", "pc/mafia2.exe", ""}; }
};

class Mafia2DEAdapter : public Mafia2AdapterBase {
public:
    QString id() const override { return QStringLiteral("mafia2definitiveedition"); }
    QString displayName() const override
    {
        return QStringLiteral("Mafia II: Definitive Edition");
    }
    QString     steamAppId() const override { return QStringLiteral("1030830"); }
    SteamLayout steamLayout() const override
    {
        return {"Mafia II Definitive Edition", "pc/Mafia II Definitive Edition.exe", ""};
    }
};

// Mafia: The Old Country (2025) runs on Unreal Engine 5. Mods are .pak files
// (with their .utoc and .ucas, as UE5 ships them) dropped into
// Content/Paks/~mods, which the engine reads with no loader. This is
// Oblivion Remastered's arrangement: the pak routing gathers them into that
// folder from wherever the mod keeps them. Anything else (a UE4SS under
// Binaries/Win64, for example) is overlaid on the install root, which is
// three levels up from the exe. Steam only; GOG doesn't sell it.
//
// Built against a fake install. The paths come from Steam's app config and
// community guides.
class MafiaOldCountryAdapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("mafiatheoldcountry"); }
    QString displayName() const override
    {
        return QStringLiteral("Mafia: The Old Country");
    }
    QString     steamAppId() const override { return QStringLiteral("1941540"); }
    SteamLayout steamLayout() const override
    {
        return {"Mafia The Old Country",
                "MafiaTheOldCountry/Binaries/Win64/MafiaTheOldCountry.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"mafia", "old-country"}; }
    bool        manualDownloadsOnly() const override { return true; }
    QString     dataSubdir() const override { return QStringLiteral("../../.."); }
    bool        overlayDeploy() const override { return true; }
    QString     gameRootFromData() const override { return QStringLiteral("."); }
    QString     pakModsSubdir() const override
    {
        return QStringLiteral("MafiaTheOldCountry/Content/Paks/~mods");
    }
};

// Conan Exiles, in its Enhanced form - the free Unreal Engine 5 upgrade of
// May 2026, which Steam sells under the original app id and installs to the
// original folder. Read off a real install, 2026-12-10:
//
//   steamapps/common/Conan Exiles/
//     ConanSandbox.exe                            a 331 KB bootstrap, the UE
//                                                 convention - the game is
//     ConanSandbox/Binaries/Win64/ConanSandbox-Win64-Shipping.exe
//     Launcher/FuncomLauncher.exe                 Electron; what Steam starts
//     ConanSandbox/Content/Paks/*.pak + .ucas + .utoc   UE5 IoStore triplets
//     Engine/
//
// Mods are .pak files. The game loads only those named, one a line and top
// first, in ConanSandbox/Mods/modlist.txt - a file a fresh install does not
// have and the in-game Mods screen writes. Steam Workshop subscriptions land
// in steamapps/workshop/content/440900/<id>/ and are named in that same
// list. The game started as UE4 and most of its mods were built for that;
// an Enhanced game dies on a UE4 pak at start.
//
// The bootstrap at the install root is the exe recorded here, so the deploy
// root IS the install folder and paks gather into ConanSandbox/Mods/.
// Unpinned until a real install has been through a deploy.
class ConanExilesAdapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("conanexiles"); }
    QString displayName() const override { return QStringLiteral("Conan Exiles"); }
    QString     steamAppId() const override { return QStringLiteral("440900"); }
    SteamLayout steamLayout() const override
    {
        return {"Conan Exiles", "ConanSandbox.exe", "Launcher/FuncomLauncher.exe"};
    }
    QStringList lutrisTokens() const override { return {"conan-exiles"}; }
    QString     dataSubdir() const override { return QStringLiteral("."); }
    QString     gameRootFromData() const override { return QStringLiteral("."); }
    QString     pakModsSubdir() const override
    {
        return QStringLiteral("ConanSandbox/Mods");
    }
    QStringList gameFolders() const override
    {
        return {"ConanSandbox", "Engine", "Launcher"};
    }
    bool isConanExiles() const override { return true; }
};

// -- Rockstar (RAGE) ----------------------------------------------------
// Grand Theft Auto V Enhanced is the one game here whose engine reads NO mods
// whatsoever. It opens its own .rpf archives by name and nothing else: there
// is no loose-file override, no mods folder, no manifest. Everything this
// profile can do rests on two third-party files in the install folder -
// OpenRPF.asi, which reads replacement content out of mods/, and an ASI loader
// (xinput1_4.dll for this edition) which is what loads OpenRPF itself. On
// Linux it rests on one more thing: Proton has to be told to prefer that
// loader over its own built-in xinput1_4, or none of it loads and nothing says
// so. Deploying to an install without that stack places files nothing will
// ever read and reports success - which is exactly why this project refused a
// GTA IV profile, and why gtav::missingStack() is reported before a launch.
//
// The loader files are deliberately NOT ours. Script Hook V carries a hard
// list of game builds and quits the game on one it does not know (the install
// here is 1.0.1158.16 while the newest Script Hook V lists 1.0.1158.13), so
// they are version-gated outside this app and a mod that ships one is refused
// by the seeded forbidden list - the same arrangement as the nv-rs profile's,
// for the same reason: a file the runtime cannot use is worse than no file,
// because it looks installed.
//
// The exe is at the install root, so this is an overlay game like Cyberpunk,
// Mafia and Conan: dataSubdir "." and gameRootFromData "." (the default ".."
// would name steamapps/common). That is what makes an .asi plugin and a .NET
// script under scripts/ land correctly with no code at all - the loader reads
// both from the root. What needs code is content, and gtav_mods.h has it.
//
// Nexus files Enhanced mods under gta5enhanced and the Legacy edition's under
// gta5. Both are aliased onto this one profile because the script mods every
// list reaches for are filed under gta5 and a section with no profile is
// classed as another game's (the bug fixed for Fallout: New Vegas) - but a
// Legacy ASSET is Gen8 and crashes this edition, nothing in a file name says
// which it is, and so that is said once at install rather than guessed at.
//
// Read off the real install, not guessed: Steam folder "Grand Theft Auto V
// Enhanced", GTA5_Enhanced.exe and PlayGTAV.exe at its root, update/update.rpf
// 3.12 GB, 92 packs already in update/x64/dlcpacks. Unpinned until a real
// deploy has been through it, as every recent adapter is.
class Gta5EnhancedAdapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id()          const override { return QStringLiteral("gta5enhanced"); }
    QString displayName() const override
    {
        return QStringLiteral("Grand Theft Auto V Enhanced");
    }
    QString     steamAppId() const override { return QStringLiteral("3240220"); }
    SteamLayout steamLayout() const override
    {
        return {"Grand Theft Auto V Enhanced", "GTA5_Enhanced.exe", "PlayGTAV.exe"};
    }
    // Sold on Steam, Epic and the Rockstar launcher; no GOG edition exists.
    // "grand-theft-auto-v" would also claim a Legacy config, and the two are
    // separate installs, so Lutris is not probed.
    QString     dataSubdir()       const override { return QStringLiteral("."); }
    QString     gameRootFromData() const override { return QStringLiteral("."); }
    QStringList gameFolders()      const override
    {
        return {"mods", "scripts", "update", "x64", "BattlEye", "Redistributables",
                "D3D12-REDIST"};
    }
    QStringList nexusDomainAliases() const override { return {QStringLiteral("gta5")}; }
    bool        isGtaV()             const override { return true; }
};

// -- Ubisoft (Dunia) ----------------------------------------------------
// Far Cry runs on Dunia, which reads its content out of packed archive PAIRS
// - <name>.fat, the index, beside <name>.dat, the data - from ONE folder of
// the install. A mod is therefore one of two things: that folder's tree
// copied over the install, or the bare patch.fat + patch.dat pair the guides
// say to drop into it.
//
// So the install folder is overlaid as it stands, as Cyberpunk's and Mafia's
// are, with one rule of its own: a pair that arrives loose would be placed at
// the install root, which the engine never reads, and the deploy would report
// success. Hence looseArchiveSubdir, the rule Cyberpunk's bare .archive
// needs, with .fat/.dat as the suffixes it collects.
//
// WHICH folder is the one thing the family does not agree on, so it is a
// subclass answer and never a default here. Read off real installs:
//
//     Far Cry 4        298110   "Far Cry 4"         bin/FarCry4.exe
//     Far Cry Primal   371660   "Far Cry Primal"    bin/FCPrimal.exe
//         both of those: data_win32/
//     Far Cry New Dawn 939960   "Far Cry New Dawn"  bin/FarCryNewDawn.exe
//     Far Cry 5        552520   "FarCry5" (no space) bin/FarCry5.exe
//     Far Cry 6       2369390   "Far Cry 6"         bin/FarCry6.exe
//         those three: data_final/pc/, and no data_win32/ at all
//
// A sibling cloned from another game's adapter would route every archive into
// a folder that is not there, and the deploy would say it worked. Note too
// that the names resist guessing: Primal's program is FCPrimal.exe, and Far
// Cry 4's is FarCry4.exe beside an FC64.dll that is not it. Read them off a
// real install before adding a game, as each of these was.
//
// The exe is one folder down in bin/ in every one of them, so dataSubdir ".."
// names the install folder, and that folder is the game root too: the default
// ".." would name steamapps/common, where the exe check finds no game.
//
// Only ONE patch pair can exist, and the engine has no loose-file override,
// so two mods that both ship one replace each other outright - running both
// means unpacking and repacking a single archive, which is a job for Dunia
// tools, not for a file manager. Nothing special is needed for the replacing:
// the deploy is last-writer-wins down the list and the conflict arrows say
// which copy is live, which is the whole story for a file that is replaced
// rather than merged. Most of them ship their own patch pair, so the displaced
// originals go to the backup store and undeploy puts them back - the "back up
// your archives first" step every guide opens with. Far Cry 6 is the exception:
// Ubisoft changed its patching, and it ships no patch pair at all, so a mod's
// displaces nothing and undeploy simply removes it. Correct either way, and
// nothing here has to know which.
//
// None is sold on GOG (Steam, Ubisoft Connect and Epic), so no GOG layouts; a
// Ubisoft or Epic copy is located by hand. Nexus files each under its own
// section, spelled as the id, and has manager integration, so files arrive
// over nxm:// like any other game's. Unpinned until a real install has been
// through a deploy.
//
// Behaviour here, identity in the subclass, as Mafia II's and Kingdom Come's
// bases are. Declaring neither id() nor displayName() keeps this abstract.
class DuniaAdapterBase : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    // The install folder, one above the exe's, overlaid as it stands.
    QString dataSubdir() const override { return QStringLiteral(".."); }
    bool    overlayDeploy() const override { return true; }
    QString gameRootFromData() const override { return QStringLiteral("."); }

    // An archive is a pair: patch.fat indexes patch.dat. Half of one installs
    // cleanly and then black-screens at boot, the commonest complaint there is.
    QStringList archivePairExts() const override { return duniaArchiveExts(); }
    QStringList looseArchiveExts() const override { return duniaArchiveExts(); }

    // Off Nexus, most of this scene ships packages for the Far Cry Mod
    // Installer instead of game files. Nothing here can apply one, and that
    // tool rewrites the game's archives in place, which a deploy would revert.
    // The tool ships a build per game, each reading its own ModifiedFiles
    // folder, but the package suffixes are the tool's and shared by all.
    ExternalInstaller externalInstaller() const override
    {
        return {{".a2", ".a3", ".a4", ".a5", ".bin"},
                QStringLiteral("Far Cry Mod Installer"),
                QStringLiteral("https://downloads.fcmodding.com/faq/install/"),
                QStringLiteral("docs/far-cry.md")};
    }

private:
    static QStringList duniaArchiveExts()
    {
        return {QStringLiteral(".fat"), QStringLiteral(".dat")};
    }
};

class FarCry4Adapter : public DuniaAdapterBase {
public:
    QString     id() const override { return QStringLiteral("farcry4"); }
    QString     displayName() const override { return QStringLiteral("Far Cry 4"); }
    QString     steamAppId() const override { return QStringLiteral("298110"); }
    SteamLayout steamLayout() const override
    {
        return {"Far Cry 4", "bin/FarCry4.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"far-cry-4"}; }
    QString looseArchiveSubdir() const override { return QStringLiteral("data_win32"); }
    QStringList gameFolders() const override { return {"data_win32", "bin", "support"}; }
};

class FarCryPrimalAdapter : public DuniaAdapterBase {
public:
    QString id() const override { return QStringLiteral("farcryprimal"); }
    QString displayName() const override { return QStringLiteral("Far Cry Primal"); }
    QString steamAppId() const override { return QStringLiteral("371660"); }
    // FCPrimal.exe, not FarCryPrimal.exe. FCSplash.exe beside it is the splash
    // screen, not a launcher, so no Launcher button.
    SteamLayout steamLayout() const override
    {
        return {"Far Cry Primal", "bin/FCPrimal.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"far-cry-primal"}; }
    QString looseArchiveSubdir() const override { return QStringLiteral("data_win32"); }
    QStringList gameFolders() const override { return {"data_win32", "bin", "support"}; }
};

class FarCry5Adapter : public DuniaAdapterBase {
public:
    QString id() const override { return QStringLiteral("farcry5"); }
    QString displayName() const override { return QStringLiteral("Far Cry 5"); }
    QString steamAppId() const override { return QStringLiteral("552520"); }
    // Steam spells this folder without a space, unlike every other one here.
    // ArcadeEditor64.exe beside the game is the map editor, not a launcher.
    SteamLayout steamLayout() const override
    {
        return {"FarCry5", "bin/FarCry5.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"far-cry-5"}; }
    QString     looseArchiveSubdir() const override
    {
        return QStringLiteral("data_final/pc");
    }
    QStringList gameFolders() const override { return {"data_final", "bin", "support"}; }
};

class FarCry6Adapter : public DuniaAdapterBase {
public:
    QString     id() const override { return QStringLiteral("farcry6"); }
    QString     displayName() const override { return QStringLiteral("Far Cry 6"); }
    QString     steamAppId() const override { return QStringLiteral("2369390"); }
    SteamLayout steamLayout() const override
    {
        return {"Far Cry 6", "bin/FarCry6.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"far-cry-6"}; }
    QString     looseArchiveSubdir() const override
    {
        return QStringLiteral("data_final/pc");
    }
    // The only one with no Support folder, and the only one that keeps most of
    // its 155 archive pairs in subfolders of data_final/pc (worlds/, d3d12/,
    // stt_dict/) rather than beside common.fat. A mod that ships one of those
    // paths is already in the tree and is left where it is.
    QStringList gameFolders() const override { return {"data_final", "bin"}; }
};

class FarCryNewDawnAdapter : public DuniaAdapterBase {
public:
    QString id() const override { return QStringLiteral("farcrynewdawn"); }
    QString displayName() const override { return QStringLiteral("Far Cry New Dawn"); }
    QString steamAppId() const override { return QStringLiteral("939960"); }
    SteamLayout steamLayout() const override
    {
        return {"Far Cry New Dawn", "bin/FarCryNewDawn.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"far-cry-new-dawn"}; }
    // The newer games keep their archives a folder deeper, and have no
    // data_win32 at all. data_final is the top-level folder a mod may ship.
    QString looseArchiveSubdir() const override
    {
        return QStringLiteral("data_final/pc");
    }
    QStringList gameFolders() const override { return {"data_final", "bin", "support"}; }
};

// -- Warhorse -----------------------------------------------------------
// Kingdom Come: Deliverance (2018) and Kingdom Come: Deliverance II (2025).
// Both read mods from Mods/ in the install folder, one folder per mod, and
// that is the one thing no other game here does: see kcd_mods.h for how a mod
// is given its folder and what is written beside it. Everything a mod touches
// is under the install folder (Mods/, and for a few a user.cfg or a DLL beside
// the exe), so the deploy goes to the install root. The exe is two folders
// down in both games, hence dataSubdir "../..", and the game root is that
// same folder.
//
// Nexus has mod-manager integration for both, so files arrive over nxm://
// like any other game's.
//
// Built against fake installs: neither game has been through this on a real
// one, so both stay unpinned. The folder and exe names are read off Steam's
// and GOG's build records. GOG's first game spells its folder "bin" where
// Steam says "Bin"; its second keeps the exe in a folder named after the
// store. Epic copies are not detected, since nothing here reads Epic's
// library.
class KingdomComeAdapterBase : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    bool    isKingdomCome() const override { return true; }
    QString dataSubdir() const override { return QStringLiteral("../.."); }
    bool    overlayDeploy() const override { return true; }
    QString gameRootFromData() const override { return QStringLiteral("."); }
};

// No Lutris tokens: any that match this game's config also match the
// sequel's, whose name only adds to this one's.
class KingdomComeAdapter : public KingdomComeAdapterBase {
public:
    QString id() const override { return QStringLiteral("kingdomcomedeliverance"); }
    QString displayName() const override
    {
        return QStringLiteral("Kingdom Come: Deliverance");
    }
    QString     steamAppId() const override { return QStringLiteral("379430"); }
    SteamLayout steamLayout() const override
    {
        return {"KingdomComeDeliverance", "Bin/Win64/KingdomCome.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override
    {
        return {
            {"Kingdom Come Deliverance", "bin/Win64/KingdomCome.exe", ""},
        };
    }
};

class KingdomCome2Adapter : public KingdomComeAdapterBase {
public:
    QString id() const override { return QStringLiteral("kingdomcomedeliverance2"); }
    QString displayName() const override
    {
        return QStringLiteral("Kingdom Come: Deliverance II");
    }
    QString     steamAppId() const override { return QStringLiteral("1771300"); }
    SteamLayout steamLayout() const override
    {
        return {"KingdomComeDeliverance2",
                "Bin/Win64MasterMasterSteamPGO/KingdomCome.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override
    {
        return {
            {"Kingdom Come Deliverance II", "Bin/Win64MasterMasterGogPGO/KingdomCome.exe",
             ""},
        };
    }
    // "-ii" keeps the first game's config out: its name stops one word short.
    QStringList lutrisTokens() const override { return {"kingdom-come-deliverance-ii"}; }
};

class WitcherAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("witcher"); }
    QString displayName() const override { return QStringLiteral("The Witcher"); }
    QString steamAppId()  const override { return QStringLiteral("20900"); }
    SteamLayout steamLayout() const override {
        return {"The Witcher Enhanced Edition", "System/witcher.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"witcher"}; }
};

class Witcher2Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("witcher2"); }
    QString displayName() const override { return QStringLiteral("The Witcher 2"); }
    QString steamAppId()  const override { return QStringLiteral("20920"); }
    SteamLayout steamLayout() const override {
        return {"The Witcher 2", "bin/witcher2.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"witcher", "2"}; }
};

class Witcher3Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("witcher3"); }
    QString displayName() const override { return QStringLiteral("The Witcher 3"); }
    QString steamAppId()  const override { return QStringLiteral("292030"); }
    SteamLayout steamLayout() const override {
        return {"The Witcher 3 Wild Hunt", "bin/x64/witcher3.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"witcher", "3"}; }
};

// -- Hello Games / ConcernedApe ----------------------------------------
class NoMansSkyAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("nomanssky"); }
    QString displayName() const override { return QStringLiteral("No Man's Sky"); }
    QString steamAppId()  const override { return QStringLiteral("275850"); }
    SteamLayout steamLayout() const override {
        return {"No Man's Sky", "Binaries/NMS.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"No Man's Sky", "Binaries/NMS.exe", ""},
        {"No Mans Sky",  "Binaries/NMS.exe", ""},
    }; }
};

class StardewValleyAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("stardewvalley"); }
    QString displayName() const override { return QStringLiteral("Stardew Valley"); }
    QString steamAppId()  const override { return QStringLiteral("413150"); }
    SteamLayout steamLayout() const override {
        return {"Stardew Valley", "StardewValley.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override { return {
        // GOG's Linux build uses the same folder name with no .exe; locator
        // falls through to the second entry.
        {"Stardew Valley", "StardewValley.exe", ""},
        {"Stardew Valley", "StardewValley",     ""},
    }; }
};

// -- Open-source engines ------------------------------------------------
class ArxFatalisAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("arxfatalis"); }
    QString displayName() const override { return QStringLiteral("Arx Fatalis"); }
    QString steamAppId()  const override { return QStringLiteral("1700"); }
    SteamLayout steamLayout() const override {
        return {"Arx Fatalis", "ArxFatalis.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Arx Fatalis", "ArxFatalis.exe", ""},
    }; }
};

class OpenXcomAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("openxcom"); }
    QString displayName() const override { return QStringLiteral("OpenXcom"); }
    QString steamAppId()  const override { return QStringLiteral("7760"); }
    SteamLayout steamLayout() const override {
        return {"UFO Defense", "XCOM.EXE", ""};
    }
};

class OpenXcomExAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("openxcomex"); }
    QString displayName() const override { return QStringLiteral("OpenXcom Extended"); }
    QString steamAppId()  const override { return QStringLiteral("7760"); }
    SteamLayout steamLayout() const override {
        return {"UFO Defense", "XCOM.EXE", ""};
    }
};

// -- Gothic saga --------------------------------------------------------
class Gothic1Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("gothic1"); }
    QString displayName() const override { return QStringLiteral("Gothic"); }
    QString steamAppId()  const override { return QStringLiteral("65540"); }
    SteamLayout steamLayout() const override { return {"Gothic", "Gothic.exe", ""}; }
    QList<GogLayout> gogLayouts() const override { return {
        {"Gothic",                  "Gothic.exe", ""},
        {"Gothic Universe Edition", "Gothic.exe", ""},
    }; }
    // Nexus files the first game under "gothic", not "gothic1": the default
    // here is id(), which built 404s for every link and nxm:// match.
    QString nexusDomain() const override { return QStringLiteral("gothic"); }
};

// Gothic II is managed through OpenGothic, the open re-implementation of its
// engine, which is what makes it playable natively on Linux at all - the same
// relationship Morrowind has with OpenMW.
//
// Two fields here are not what they look like:
//
//   * The exe is system/Gothic2.exe, not Gothic2.exe. It really does live one
//     level down, next to GOTHIC.INI and the mod inis, and the storefront
//     locators check the path exists - a root-level spelling simply never
//     matched and the game was never detected.
//
//   * dataSubdir is "..", because the deploy target is the folder ABOVE the
//     exe. A Gothic mod is packaged as Data/ (its archives) plus system/ (its
//     ini), so it overlays the game root; deploying into system/ would bury
//     both. bethesdaResolveDataDir cleans the path, so this resolves to the
//     root itself.
//
// No LOOT (it does not know the game), no plugins.txt (the engine has no
// plugin list: what loads is decided by the generated -game: ini and the
// archive header stamps - see opengothic.h), and no script extender.
class Gothic2Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("gothic2"); }
    QString displayName() const override { return QStringLiteral("Gothic II (OpenGothic)"); }
    QString steamAppId()  const override { return QStringLiteral("39510"); }
    SteamLayout steamLayout() const override { return {"Gothic II", "system/Gothic2.exe", ""}; }
    QList<GogLayout> gogLayouts() const override { return {
        {"Gothic II Gold Edition", "system/Gothic2.exe", ""},
        {"Gothic 2 Gold Edition",  "system/Gothic2.exe", ""},
        {"Gothic II",              "system/Gothic2.exe", ""},
    }; }
    QStringList lutrisTokens() const override { return {"gothic", "2"}; }
    bool    isOpenGothic() const override { return true; }
    // Nexus has a Gothic 2 section (135 mods) but no mod-manager integration
    // for it, so every file there is a manual download.
    bool    manualDownloadsOnly() const override { return true; }
    QString dataSubdir()   const override { return QStringLiteral(".."); }
    bool    overlayDeploy() const override { return true; }
    // GothicStarter.exe is the original Windows launcher and picks the mod ini
    // itself; under OpenGothic that job is the generated ini's, so there is no
    // launcher button to offer.
    bool    hasLauncher()  const override { return false; }
    bool    pinned()       const override { return true; }
};

// Gothic 3 runs its own Genome engine - no OpenGothic, no script extender,
// no plugin list. Its exe sits at the TOP of the install, beside Data/, Ini/,
// scripts/ and some thirty DLLs, and that whole folder is what a mod overlays:
// a texture pack is Data/<Name>.pNN, an "Ultra ini" is Ini/ge3.INI, Union Plus
// is DLLs at the root plus its own volumes. So the deploy root is the exe's
// own folder, which is the one thing that differs from Gothic II - that one
// needs ".." because its exe lives down in system/.
//
// The engine layers Data/<Name>.pak with numbered <Name>.p00, .p01 ... volumes
// on top, highest number winning, and Ini/mountlist.INI names the mount
// points. Nothing here writes either: what loads is decided by the file names
// the mods themselves ship, and two mods shipping the same volume show up in
// the overwrite view like any other file conflict.
class Gothic3Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("gothic3"); }
    QString displayName() const override { return QStringLiteral("Gothic 3"); }
    // Steam renamed this one "Gothic 3 Classic". 39600, which stood here
    // until 2026-12-19, is Agatha Christie: And Then There Were None - so the
    // app manifest never matched and the install was found only by the
    // folder-name fallback, leaving the Proton prefix lookup without an id.
    QString steamAppId()  const override { return QStringLiteral("39500"); }
    SteamLayout steamLayout() const override { return {"Gothic 3", "Gothic3.exe", ""}; }
    QList<GogLayout> gogLayouts() const override { return {
        {"Gothic 3", "Gothic3.exe", ""},
    }; }
    QStringList lutrisTokens() const override { return {"gothic", "3"}; }
    // The exe's own folder, both of them: overlayDeploy() is true by default
    // exactly when dataSubdir() is ".".
    QString dataSubdir()       const override { return QStringLiteral("."); }
    QString gameRootFromData() const override { return QStringLiteral("."); }
    // Nexus has a Gothic 3 section (94 mods) with no mod-manager integration,
    // so no nxm:// link is ever generated for it and every file is a manual
    // download - the same as Gothic 2.
    bool    manualDownloadsOnly() const override { return true; }
};

// The standalone add-on, on the same engine and the same layout as Gothic 3,
// so it deploys the same way. Untested here - nobody has it installed on this
// machine - but the fields are inert until someone does.
class Gothic3FGAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("gothic3fg"); }
    QString displayName() const override { return QStringLiteral("Gothic 3: Forsaken Gods"); }
    // 39640, which stood here until 2026-12-19, is AquaNox 2: Revelation.
    QString steamAppId()  const override { return QStringLiteral("65600"); }
    SteamLayout steamLayout() const override {
        return {"Gothic 3 Forsaken Gods Enhanced Edition", "Gothic3FG.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Gothic 3 - Forsaken Gods Enhanced Edition", "Gothic3FG.exe", ""},
    }; }
    // Nexus has no Forsaken Gods section: its mods are filed under gothic3,
    // and the default here would be the id, which names nothing.
    QString nexusDomain() const override { return QStringLiteral("gothic3"); }
    QString dataSubdir()       const override { return QStringLiteral("."); }
    QString gameRootFromData() const override { return QStringLiteral("."); }
    bool    manualDownloadsOnly() const override { return true; }
};

class Gothic1RemakeAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("gothic1remake"); }
    QString displayName() const override { return QStringLiteral("Gothic 1 Remake"); }
    // 1291550, which stood here until 2026-12-19, is no Steam app at all.
    QString steamAppId()  const override { return QStringLiteral("1297900"); }
    SteamLayout steamLayout() const override {
        return {"Gothic 1 Remake", "Gothic_Remake.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Gothic 1 Remake", "Gothic_Remake.exe", ""},
        {"Gothic Remake",   "Gothic_Remake.exe", ""},
    }; }
};

class ArcaniaAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("arcania"); }
    QString displayName() const override { return QStringLiteral("ArcaniA"); }
    QString steamAppId()  const override { return QStringLiteral("40630"); }
    SteamLayout steamLayout() const override {
        return {"ArcaniA", "ArcaniA.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"ArcaniA - Gothic 4",     "ArcaniA.exe", ""},
        {"ArcaniA Complete Tale",  "ArcaniA.exe", ""},
        {"ArcaniA",                "ArcaniA.exe", ""},
    }; }
};

// -- Dark Souls saga ----------------------------------------------------
// Souls games have no plugin system and no Data/ folder: the engine reads its
// content out of the folder that holds the .exe, so deploying a mod means
// overlaying its files straight into that folder (dataSubdir "." - see
// GameAdapter). Everything else follows from the defaults, which is the point:
//   - loadOrderStyle stays Unknown. There is no Plugins.txt; conflicts resolve
//     purely last-writer-wins down the list, which is what the deploy pass
//     already does.
//   - archiveConfig stays None. No ini tells the engine what to load.
//   - lootSlug stays empty. LOOT does not know these games.
class DarkSoulsAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("darksouls"); }
    QString displayName() const override { return QStringLiteral("Dark Souls"); }
    QString steamAppId()  const override { return QStringLiteral("211420"); }
    SteamLayout steamLayout() const override {
        return {"Dark Souls Prepare to Die Edition", "DARKSOULS.exe", ""};
    }
};

class DarkSoulsRemasteredAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("darksoulsremastered"); }
    QString displayName() const override { return QStringLiteral("Dark Souls: Remastered"); }
    QString steamAppId()  const override { return QStringLiteral("570940"); }
    SteamLayout steamLayout() const override {
        return {"DARK SOULS REMASTERED", "DarkSoulsRemastered.exe", ""};
    }
};

// The two DS2 editions share a layout (Game/DarkSoulsII.exe) but are separate
// Steam apps with separate Proton prefixes and separate saves, so each gets its
// own profile rather than one "Dark Souls II" with a variant switch. The
// original is the DX9 build; Scholar is the DX11 remaster and the one nearly
// every current mod - DS2LightingEngine included - targets.
class DarkSouls2Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("darksouls2"); }
    QString displayName() const override { return QStringLiteral("Dark Souls II"); }
    QString steamAppId()  const override { return QStringLiteral("236430"); }
    SteamLayout steamLayout() const override {
        return {"Dark Souls II", "Game/DarkSoulsII.exe", ""};
    }
    QString dataSubdir()  const override { return QStringLiteral("."); }
};

class DarkSouls2SOTFSAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("darksouls2sotfs"); }
    QString displayName() const override { return QStringLiteral("Dark Souls II: Scholar of the First Sin"); }
    QString steamAppId()  const override { return QStringLiteral("335300"); }
    SteamLayout steamLayout() const override {
        return {"Dark Souls II Scholar of the First Sin", "Game/DarkSoulsII.exe", ""};
    }
    QString dataSubdir()  const override { return QStringLiteral("."); }
    // Pinned: it is the edition mods are written for, and hiding a working
    // setup behind "Show all games" only makes it undiscoverable. The original
    // stays unpinned - same support, one menu entry instead of two.
    bool    pinned()      const override { return true; }
};

class DarkSouls3Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("darksouls3"); }
    QString displayName() const override { return QStringLiteral("Dark Souls III"); }
    QString steamAppId()  const override { return QStringLiteral("374320"); }
    SteamLayout steamLayout() const override {
        return {"DARK SOULS III", "Game/DarkSoulsIII.exe", ""};
    }
};

// Sekiro is the same engine bargain as the Souls games above: no plugin
// system, no Data/ folder, content in Data*.bhd/bdt beside the .exe, so a mod
// is its files overlaid into the folder that holds the program. Everything
// else is the family's defaults, for the reasons in the comment above it.
//
// Read off this machine's own install on 2026-12-23, not guessed: app 814380,
// Steam folder "Sekiro", and the program is "sekiro.exe" at the root in
// lower case, which no guess from the display name would have produced. The
// only other top-level folders are movie/ and sound/.
class SekiroAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("sekiro"); }
    QString displayName() const override
    {
        return QStringLiteral("Sekiro: Shadows Die Twice");
    }
    QString steamAppId()  const override { return QStringLiteral("814380"); }
    // Spelled out, not inherited: the base default is empty, and an empty
    // dataSubdir means "this game does not deploy" - which is why Dark Souls,
    // Remastered and III are in the menu but deploy nothing, while only the
    // two DS2 entries set it. A mod for Sekiro is files in the game folder,
    // so it says so.
    QString dataSubdir()  const override { return QStringLiteral("."); }
    SteamLayout steamLayout() const override {
        return {"Sekiro", "sekiro.exe", ""};
    }
};

// Elden Ring, read off this machine's install on 2026-12-23. Same bargain as
// the Souls games: no plugin system, content in Data0-3.bhd/bdt beside the
// program, so a mod is its files overlaid into that folder. dataSubdir is
// relative to the folder holding the exe, and everything here lives one level
// down in Game/, so "." lands in Game/ exactly as it should.
//
// The exe is the decision worth explaining. Steam's own records launch
// Game/start_protected_game.exe, which starts EasyAntiCheat and then the
// game, and both files are really there. A modded Elden Ring must not go
// through EAC: it refuses modified game files, and playing online with mods
// risks the account. Every mod setup for this game, Mod Engine 2 included,
// runs the game binary directly, so Start does too.
class EldenRingAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("eldenring"); }
    QString displayName() const override { return QStringLiteral("Elden Ring"); }
    QString steamAppId()  const override { return QStringLiteral("1245620"); }
    QString dataSubdir()  const override { return QStringLiteral("."); }
    SteamLayout steamLayout() const override {
        return {"ELDEN RING", "Game/eldenring.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"elden", "ring"}; }
};

// -- Capcom RE Engine ---------------------------------------------------
//
// One shape for all four: the engine reads its content from .pak files beside
// the program, and a mod is another .pak named so it sorts after the game's
// own (re_chunk_000.pak.patch_001.pak and up). REFramework, which most script
// mods want, is a dinput8.dll and a reframework/ folder in the same place. So
// the mod's top level IS the game folder's top level and the deploy overlays
// it, the same as the Souls games above.
//
// Ids, folders and exes are Steam's own records, read from this machine's
// appinfo cache on 2026-12-23 (scratch/steam-appinfo/appinfo.py). Two of the
// folders are worth seeing before believing:
//
//   RESIDENT EVIL 4  BIOHAZARD RE4     <- two spaces, not one
//   RE3                                <- not "Resident Evil 3"
//
// None is installed here, so all four stay unpinned.
class ReEngineAdapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString dataSubdir() const override { return QStringLiteral("."); }
};

class ResidentEvil2Adapter : public ReEngineAdapter {
public:
    QString id()          const override { return QStringLiteral("residentevil2"); }
    QString displayName() const override { return QStringLiteral("Resident Evil 2 (2019)"); }
    QString steamAppId()  const override { return QStringLiteral("883710"); }
    SteamLayout steamLayout() const override {
        return {"RESIDENT EVIL 2  BIOHAZARD RE2", "re2.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"resident", "evil", "2"}; }
};

class ResidentEvil3Adapter : public ReEngineAdapter {
public:
    QString id()          const override { return QStringLiteral("residentevil3"); }
    QString displayName() const override { return QStringLiteral("Resident Evil 3 (2020)"); }
    QString steamAppId()  const override { return QStringLiteral("952060"); }
    SteamLayout steamLayout() const override {
        return {"RE3", "re3.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"resident", "evil", "3"}; }
};

class ResidentEvil4Adapter : public ReEngineAdapter {
public:
    QString id()          const override { return QStringLiteral("residentevil4"); }
    QString displayName() const override { return QStringLiteral("Resident Evil 4 (2023)"); }
    QString steamAppId()  const override { return QStringLiteral("2050650"); }
    SteamLayout steamLayout() const override {
        return {"RESIDENT EVIL 4  BIOHAZARD RE4", "re4.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"resident", "evil", "4"}; }
};

class DevilMayCry5Adapter : public ReEngineAdapter {
public:
    QString id()          const override { return QStringLiteral("devilmaycry5"); }
    QString displayName() const override { return QStringLiteral("Devil May Cry 5"); }
    QString steamAppId()  const override { return QStringLiteral("601150"); }
    SteamLayout steamLayout() const override {
        return {"Devil May Cry 5", "DevilMayCry5.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"devil", "may", "cry"}; }
};

// -- Guerrilla Decima ---------------------------------------------------
// Horizon Zero Dawn, read off the GOG copy installed here. Its mods are .bin
// patch archives and the engine reads them from Packed_DX12/, which is a
// real folder in the install - so unlike the overlay games above, the deploy
// root is that subfolder and not the exe's own. Steam's records give the
// same folder name for its build, so both stores are listed.
class HorizonZeroDawnAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("horizonzerodawn"); }
    QString displayName() const override
    {
        return QStringLiteral("Horizon Zero Dawn");
    }
    QString steamAppId()  const override { return QStringLiteral("1151640"); }
    QString dataSubdir()  const override { return QStringLiteral("Packed_DX12"); }
    bool    overlayDeploy() const override { return true; }
    SteamLayout steamLayout() const override {
        return {"Horizon Zero Dawn", "HorizonZeroDawn.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Horizon Zero Dawn", "HorizonZeroDawn.exe", ""},
    }; }
    QStringList lutrisTokens() const override { return {"horizon", "zero", "dawn"}; }
};

// -- Unity games modded through BepInEx ---------------------------------
// Subnautica, Below Zero and the StarCrawlers pair. BepInEx is a loader, not
// part of the game: it drops a winhttp.dll beside the program and reads mods
// from BepInEx/plugins/. Because a mod's archive already carries that path,
// the deploy overlays the folder holding the exe and the files land where the
// loader looks.
//
// What this cannot do is install BepInEx itself, and without it none of these
// mods load. That is the same bargain as Grand Theft Auto V's loader stack,
// which the app also declines to install.
class BepInExUnityAdapter : public GameAdapter {
public:
    QString dataSubdir() const override { return QStringLiteral("."); }
};

class SubnauticaAdapter : public BepInExUnityAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id()          const override { return QStringLiteral("subnautica"); }
    QString displayName() const override { return QStringLiteral("Subnautica"); }
    QString steamAppId()  const override { return QStringLiteral("264710"); }
    SteamLayout steamLayout() const override {
        return {"Subnautica", "Subnautica.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"subnautica"}; }
};

class SubnauticaBelowZeroAdapter : public BepInExUnityAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id()          const override { return QStringLiteral("subnauticabelowzero"); }
    QString displayName() const override
    {
        return QStringLiteral("Subnautica: Below Zero");
    }
    QString steamAppId()  const override { return QStringLiteral("848450"); }
    SteamLayout steamLayout() const override {
        return {"SubnauticaZero", "SubnauticaZero.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"subnautica", "below"}; }
};

// The GOG build installed here is the NATIVE LINUX one: no .exe anywhere,
// the game is game/starcrawlers.x86_64 with its Data folder beside it. The
// Steam build is the Windows one at the install root. Both are named, and
// "." resolves against whichever folder actually holds the program.
class StarCrawlersAdapter : public BepInExUnityAdapter {
public:
    QString id()          const override { return QStringLiteral("starcrawlers"); }
    QString displayName() const override { return QStringLiteral("StarCrawlers"); }
    QString steamAppId()  const override { return QStringLiteral("318970"); }
    SteamLayout steamLayout() const override {
        return {"StarCrawlers", "StarCrawlers_x86_64.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"StarCrawlers", "game/starcrawlers.x86_64", ""},
    }; }
    QStringList lutrisTokens() const override { return {"starcrawlers"}; }
};

class StarCrawlersChimeraAdapter : public BepInExUnityAdapter {
public:
    QString id()          const override { return QStringLiteral("starcrawlerschimera"); }
    QString displayName() const override
    {
        return QStringLiteral("StarCrawlers Chimera");
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"StarCrawlers Chimera", "StarCrawlers Chimera.exe", ""},
    }; }
    QStringList lutrisTokens() const override { return {"starcrawlers", "chimera"}; }
};

// -- Frostbite ----------------------------------------------------------
// Mass Effect: Andromeda, read off the install here. Listed because it was
// asked for, and Start and the prefix work, but what a deploy can do for it
// is narrow and saying so is the point.
//
// The install is Frostbite: Data/layout.toc, Data/Win32, initfs_Win32, with
// Patch/ and Update/ beside them. The engine loads its content from those
// archives and reads no loose file, so a .fbmod - which is what every mod for
// this game ships as - does nothing whatsoever when deployed. Frosty Mod
// Manager applies them by building a ModData/ tree and launching the game
// against it, and this app cannot run Frosty.
//
// So the honest scope: deploy is useful here for the loose things that DO
// get read, a DLL beside the exe and config, and useless for .fbmod. The
// same caution the Far Cry installer warning spells out applies - a tool that
// rewrites the game's own archives and a deploy that restores what it backed
// up will undo each other.
class MassEffectAndromedaAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("massEffectandromeda"); }
    QString displayName() const override
    {
        return QStringLiteral("Mass Effect: Andromeda");
    }
    QString steamAppId()  const override { return QStringLiteral("1238000"); }
    QString dataSubdir()  const override { return QStringLiteral("."); }
    SteamLayout steamLayout() const override {
        return {"Mass Effect Andromeda", "MassEffectAndromeda.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"mass", "effect", "andromeda"}; }
};

// -- Ryu Ga Gotoku ------------------------------------------------------
// Read off this machine's install on 2026-12-23, and the layout is the whole
// reason this needed reading: the game is not at the top of its own folder.
// Steam's installdir is "Yakuza Kiwami R", and inside it everything lives
// under runtime/media/ - yakuzakiwami_r.exe, startup.exe and the data beside
// them. dataSubdir is relative to the folder holding the exe, so "." puts a
// mod in runtime/media/, which is where the engine and Ryu Mod Manager both
// look. Guessing "Yakuza Kiwami" for the folder, or an exe at the root,
// would have missed on both counts.
class YakuzaKiwamiAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("yakuzakiwami"); }
    QString displayName() const override { return QStringLiteral("Yakuza Kiwami"); }
    QString steamAppId()  const override { return QStringLiteral("3717330"); }
    QString dataSubdir()  const override { return QStringLiteral("."); }
    SteamLayout steamLayout() const override {
        return {"Yakuza Kiwami R", "runtime/media/yakuzakiwami_r.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"yakuza", "kiwami"}; }
};

// -- Cold Symmetry ------------------------------------------------------
class MortalShellAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("mortalshell"); }
    QString displayName() const override { return QStringLiteral("Mortal Shell"); }
    QString steamAppId()  const override { return QStringLiteral("1110790"); }
    SteamLayout steamLayout() const override {
        return {"Mortal Shell",
                "MortalShell/Binaries/Win64/MortalShell-Win64-Shipping.exe", ""};
    }
    QList<GogLayout> gogLayouts() const override { return {
        {"Mortal Shell",
         "MortalShell/Binaries/Win64/MortalShell-Win64-Shipping.exe", ""},
    }; }
};

// -- Unreal games whose mods are .pak files -----------------------------
//
// One rule, three games: Unreal reads loose .pak/.ucas/.utoc out of
// <Project>/Content/Paks/~mods with no loader at all, so a mod is its files
// dropped there and the deploy is the overlay the engine already expects.
// Oblivion Remastered and Mafia: The Old Country above do the same thing;
// what differs per game is only the project folder's name.
//
// That name is the one value worth being careful about, because it is NOT
// the game's name and no guess produces it. Each is taken from the launch
// entry Steam's own records carry (scratch/steam-appinfo/appinfo.py), read
// out of this machine's appinfo cache on 2026-12-23:
//
//   WUCHANG         app 2277560  dir "Wuchang Fallen Feathers"  Project_Plague.exe
//   Enotria         app 2102450  dir "Enotria"                  Enotria.exe
//   Hogwarts Legacy app  990080  dir "Hogwarts Legacy"          HogwartsLegacy.exe
//                                        and Phoenix-Win64-Test.exe
//
// Wuchang ships as Project_Plague and Hogwarts Legacy as Phoenix: the
// internal codenames, which is what the Paks path is keyed on. A reader who
// assumed "Wuchang/Content/Paks/~mods" would deploy into a folder the engine
// never opens, and the deploy would report success.
//
// None of the three is installed here. The ids, folders and exes are Steam's
// own records rather than a guess, but nobody has run a deploy against a real
// copy, so each sets deployProven false and stays unpinned. Silent Hill f,
// Silent Hill 2 and Ghostrunner 2, further down, are installed here and had
// their Paks folder read off disk, so they do not.
class UnrealPakModsAdapter : public GameAdapter {
public:
    // The exe sits at the install root, so its own folder IS the game root.
    QString dataSubdir() const override { return QStringLiteral("."); }
    bool    overlayDeploy() const override { return true; }
    QString gameRootFromData() const override { return QStringLiteral("."); }
};

class WuchangAdapter : public UnrealPakModsAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("wuchangfallenfeathers"); }
    QString displayName() const override
    {
        return QStringLiteral("WUCHANG: Fallen Feathers");
    }
    QString     steamAppId() const override { return QStringLiteral("2277560"); }
    SteamLayout steamLayout() const override
    {
        return {"Wuchang Fallen Feathers", "Project_Plague.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"wuchang"}; }
    QString     pakModsSubdir() const override
    {
        return QStringLiteral("Project_Plague/Content/Paks/~mods");
    }
};

class EnotriaAdapter : public UnrealPakModsAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("enotria"); }
    QString displayName() const override
    {
        return QStringLiteral("Enotria: The Last Song");
    }
    QString     steamAppId() const override { return QStringLiteral("2102450"); }
    SteamLayout steamLayout() const override
    {
        return {"Enotria", "Enotria.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"enotria"}; }
    QString     pakModsSubdir() const override
    {
        return QStringLiteral("Enotria/Content/Paks/~mods");
    }
};

// The one in this family that did not need Steam's records taken on faith:
// it is installed here, and SHf/Content/Paks is really on disk, so the
// codename is observed rather than inferred from the exe's name.
class SilentHillFAdapter : public UnrealPakModsAdapter {
public:
    QString id()          const override { return QStringLiteral("silenthillf"); }
    QString displayName() const override { return QStringLiteral("Silent Hill f"); }
    QString steamAppId()  const override { return QStringLiteral("2947440"); }
    SteamLayout steamLayout() const override {
        return {"SILENT HILL f", "SHf.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"silent", "hill"}; }
    QString     pakModsSubdir() const override {
        return QStringLiteral("SHf/Content/Paks/~mods");
    }
};

// Silent Hill 2 (2024) and Ghostrunner 2, both read off the GOG copies
// installed here rather than from Steam. Two more codenames seen on disk:
// Silent Hill 2 ships as SHProto and Ghostrunner 2 as Ghostrunner2, and the
// Paks folder is really there under each.
class SilentHill2RemakeAdapter : public UnrealPakModsAdapter {
public:
    QString id()          const override { return QStringLiteral("silenthill2"); }
    QString displayName() const override
    {
        return QStringLiteral("Silent Hill 2 (2024)");
    }
    // GOG only, deliberately. The copy here is GOG and its folder and exe
    // were read off it; this game is not in Steam's cache on this machine, so
    // there is no source for its app id or Steam folder and neither is
    // invented. Browse it once in the client and the appinfo reader will have
    // both.
    QList<GogLayout> gogLayouts() const override { return {
        {"Silent Hill 2", "SHProto.exe", ""},
    }; }
    QStringList lutrisTokens() const override { return {"silent", "hill", "2"}; }
    QString     pakModsSubdir() const override {
        return QStringLiteral("SHProto/Content/Paks/~mods");
    }
};

class Ghostrunner2Adapter : public UnrealPakModsAdapter {
public:
    QString id()          const override { return QStringLiteral("ghostrunner2"); }
    QString displayName() const override { return QStringLiteral("Ghostrunner 2"); }
    // GOG only, for the same reason as Silent Hill 2 above: the copy here is
    // GOG, and Steam's cache on this machine has never heard of this game,
    // so its app id would be a recollection rather than a record.
    QList<GogLayout> gogLayouts() const override { return {
        {"Ghostrunner 2", "Ghostrunner2.exe", ""},
    }; }
    QStringList lutrisTokens() const override { return {"ghostrunner"}; }
    QString     pakModsSubdir() const override {
        return QStringLiteral("Ghostrunner2/Content/Paks/~mods");
    }
};

class HogwartsLegacyAdapter : public UnrealPakModsAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("hogwartslegacy"); }
    QString displayName() const override { return QStringLiteral("Hogwarts Legacy"); }
    QString steamAppId()  const override { return QStringLiteral("990080"); }
    SteamLayout steamLayout() const override
    {
        return {"Hogwarts Legacy", "HogwartsLegacy.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"hogwarts"}; }
    QString     pakModsSubdir() const override
    {
        return QStringLiteral("Phoenix/Content/Paks/~mods");
    }
};

// -- Registry: every game we support ----------------------------------
// Lazily built to dodge static-init-order issues; callers use the accessors.

// std::vector, not QList: QList::reserve copy-constructs existing elements
// when growing, which won't compile for move-only unique_ptr.
const std::vector<std::unique_ptr<GameAdapter>> &kAdapters()
{
    static const auto *const list = []() {
        auto *out = new std::vector<std::unique_ptr<GameAdapter>>;
        out->reserve(32);
        // Order matters: pinned() entries show in the toolbar's "switch game"
        // menu in this order.
        out->push_back(std::make_unique<MorrowindAdapter>());
        out->push_back(std::make_unique<FalloutNVAdapter>());
        out->push_back(std::make_unique<FalloutNVRsAdapter>());
        out->push_back(std::make_unique<SkyrimSpecialEditionAdapter>());
        out->push_back(std::make_unique<SkyrimAnniversaryEditionAdapter>());
        out->push_back(std::make_unique<SkyrimAdapter>());
        out->push_back(std::make_unique<EnderalSEAdapter>());
        out->push_back(std::make_unique<EnderalAdapter>());
        out->push_back(std::make_unique<StarfieldAdapter>());
        out->push_back(std::make_unique<OblivionAdapter>());
        out->push_back(std::make_unique<OblivionRemasteredAdapter>());
        out->push_back(std::make_unique<Fallout3Adapter>());
        out->push_back(std::make_unique<Fallout4Adapter>());
        out->push_back(std::make_unique<FalloutLondonAdapter>());
        out->push_back(std::make_unique<SkywindAdapter>());
        out->push_back(std::make_unique<SkyblivionAdapter>());
        out->push_back(std::make_unique<Cyberpunk2077Adapter>());
        out->push_back(std::make_unique<Mafia3Adapter>());
        out->push_back(std::make_unique<MafiaDEAdapter>());
        out->push_back(std::make_unique<Mafia2Adapter>());
        out->push_back(std::make_unique<Mafia2DEAdapter>());
        out->push_back(std::make_unique<MafiaOldCountryAdapter>());
        out->push_back(std::make_unique<FarCry4Adapter>());
        out->push_back(std::make_unique<FarCryPrimalAdapter>());
        out->push_back(std::make_unique<FarCryNewDawnAdapter>());
        out->push_back(std::make_unique<FarCry5Adapter>());
        out->push_back(std::make_unique<FarCry6Adapter>());
        out->push_back(std::make_unique<KingdomComeAdapter>());
        out->push_back(std::make_unique<KingdomCome2Adapter>());
        out->push_back(std::make_unique<WitcherAdapter>());
        out->push_back(std::make_unique<Witcher2Adapter>());
        out->push_back(std::make_unique<Witcher3Adapter>());
        out->push_back(std::make_unique<NoMansSkyAdapter>());
        out->push_back(std::make_unique<StardewValleyAdapter>());
        out->push_back(std::make_unique<ArxFatalisAdapter>());
        out->push_back(std::make_unique<OpenXcomAdapter>());
        out->push_back(std::make_unique<OpenXcomExAdapter>());
        out->push_back(std::make_unique<Gothic1Adapter>());
        out->push_back(std::make_unique<Gothic2Adapter>());
        out->push_back(std::make_unique<Gothic3Adapter>());
        out->push_back(std::make_unique<Gothic3FGAdapter>());
        out->push_back(std::make_unique<Gothic1RemakeAdapter>());
        out->push_back(std::make_unique<ArcaniaAdapter>());
        out->push_back(std::make_unique<DarkSoulsAdapter>());
        out->push_back(std::make_unique<DarkSoulsRemasteredAdapter>());
        out->push_back(std::make_unique<DarkSouls2Adapter>());
        out->push_back(std::make_unique<DarkSouls2SOTFSAdapter>());
        out->push_back(std::make_unique<DarkSouls3Adapter>());
        out->push_back(std::make_unique<SekiroAdapter>());
        out->push_back(std::make_unique<EldenRingAdapter>());
        out->push_back(std::make_unique<ResidentEvil2Adapter>());
        out->push_back(std::make_unique<ResidentEvil3Adapter>());
        out->push_back(std::make_unique<ResidentEvil4Adapter>());
        out->push_back(std::make_unique<DevilMayCry5Adapter>());
        out->push_back(std::make_unique<YakuzaKiwamiAdapter>());
        out->push_back(std::make_unique<HorizonZeroDawnAdapter>());
        out->push_back(std::make_unique<SubnauticaAdapter>());
        out->push_back(std::make_unique<SubnauticaBelowZeroAdapter>());
        out->push_back(std::make_unique<StarCrawlersAdapter>());
        out->push_back(std::make_unique<StarCrawlersChimeraAdapter>());
        out->push_back(std::make_unique<MassEffectAndromedaAdapter>());
        out->push_back(std::make_unique<WuchangAdapter>());
        out->push_back(std::make_unique<EnotriaAdapter>());
        out->push_back(std::make_unique<SilentHillFAdapter>());
        out->push_back(std::make_unique<SilentHill2RemakeAdapter>());
        out->push_back(std::make_unique<Ghostrunner2Adapter>());
        out->push_back(std::make_unique<HogwartsLegacyAdapter>());
        out->push_back(std::make_unique<MortalShellAdapter>());
        out->push_back(std::make_unique<ConanExilesAdapter>());
        out->push_back(std::make_unique<Gta5EnhancedAdapter>());
        return out;
    }();
    return *list;
}

} // namespace

bool GameAdapter::hasLauncher() const
{
    if (!steamLayout().launcher.isEmpty()) return true;
    const auto layouts = gogLayouts();
    return std::any_of(layouts.begin(), layouts.end(),
                       [](const GogLayout &g) { return !g.launcher.isEmpty(); });
}

namespace GameAdapterRegistry {

const GameAdapter *find(const QString &id)
{
    for (const auto &a : kAdapters())
        if (a->id() == id) return a.get();
    return nullptr;
}

const GameAdapter *findByNexusDomain(const QString &domain)
{
    if (domain.isEmpty()) return nullptr;
    // The ids are deliberately spelled as Nexus domains, so this answers
    // everything on the first pass.
    if (const GameAdapter *a = find(domain)) return a;
    // Except where a game has no section of its own on Nexus: Skyrim AE asks
    // for skyrimspecialedition. Registration order decides, which puts SE
    // ahead of AE - the right way round, since a download from that domain is
    // an SE file.
    for (const auto &a : kAdapters())
        if (a->nexusDomain().compare(domain, Qt::CaseInsensitive) == 0)
            return a.get();
    // Or where a game has a second section: Mafia III's DE mods are filed
    // apart from the original's, and both are for the one install.
    for (const auto &a : kAdapters())
        if (a->nexusDomainAliases().contains(domain, Qt::CaseInsensitive)) return a.get();
    return nullptr;
}

QString primaryNexusDomain(const QString &domain)
{
    for (const auto &a : kAdapters())
        if (a->nexusDomainAliases().contains(domain, Qt::CaseInsensitive))
            return a->nexusDomain();
    return domain;
}

QList<const GameAdapter *> all()
{
    QList<const GameAdapter *> out;
    out.reserve(static_cast<qsizetype>(kAdapters().size()));
    for (const auto &a : kAdapters()) out.append(a.get());
    return out;
}

QList<const GameAdapter *> builtin()
{
    QList<const GameAdapter *> out;
    for (const auto &a : kAdapters())
        if (a->builtin()) out.append(a.get());
    return out;
}

QList<const GameAdapter *> pinned()
{
    QList<const GameAdapter *> out;
    for (const auto &a : kAdapters())
        if (a->pinned()) out.append(a.get());
    return out;
}

} // namespace GameAdapterRegistry
