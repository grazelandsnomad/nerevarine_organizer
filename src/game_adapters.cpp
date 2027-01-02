// One adapter class per game; interface in include/game_adapter.h.
// New game = add a class here + register it in kAdapters below.
// Defaults mean "missing field = not on this storefront / no LOOT / etc.",
// so each class only overrides what differs.

#include "game_adapter.h"
#include "nvrs.h"
#include "pe_info.h"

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
    // The OblivionRemastered.exe at the root is a launcher stub, as Avowed's
    // is; the program the loaders hook is three folders in. Declared so
    // gameProgramDir, which takes the longest declared exe that is on disk,
    // answers Binaries/Win64 rather than the install root - that is where
    // the UE4SS presence check looks for dwmapi.dll, and off the root it
    // would report UE4SS missing on every install that has it.
    SteamLayout steamLayout() const override {
        return {"Oblivion Remastered", "OblivionRemastered.exe", "",
                {"OblivionRemastered/Binaries/Win64/OblivionRemastered-Win64-Shipping.exe"}};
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
    // Where UE4SS reads its script mods from, the same shape as Avowed's and
    // the two Silent Hills'. Read off the loader's own INSTALLATION README
    // (Nexus oblivionremastered/mods/32, v3.0.1-428, the build the scene
    // uses): its zip is extracted into OblivionRemastered/Binaries/Win64 and
    // leaves `ue4ss/` and a dwmapi.dll proxy beside the shipping exe above.
    // The WinGDK path that readme also gives is the Game Pass build, which
    // steamAppId and steamLayout do not find anyway.
    //
    // This game routed paks, OBSE plugins and LogicMods from the day it was
    // added and never this, so a Lua mod for the most modded Unreal game in
    // the registry was deployed into Data/ as loose files and read by
    // nothing.
    QString ue4ssModsSubdir() const override {
        return QStringLiteral("OblivionRemastered/Binaries/Win64/ue4ss/Mods");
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
    // Read off the GOG install here (2026-12-30): archive, bin, engine, GOG,
    // mods, r6, tools. `red4ext` is in the list and NOT in a fresh install -
    // RED4ext's own installer makes it - and it is declared for the same
    // reason Sekiro's mods/ is: a mod that ships the whole red4ext/plugins
    // path has to keep it rather than have its files routed out of it.
    //
    // GOG/ and tools/ were missing, which the install probe caught. They
    // matter narrowly but really: gameFolders is what stops the .archive
    // route claiming a file, so an .archive a mod happened to ship inside
    // either folder was being swept into archive/pc/mod instead of left where
    // its author put it.
    QStringList      gameFolders() const override
    {
        return {"archive", "r6", "red4ext", "mods", "bin", "engine", "tools", "GOG"};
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

// -- CD Projekt RED, the three Witchers --------------------------------
// Three games, three engines, three places a mod goes - and all three were
// launch-only profiles here until now: an id, a name and a store layout, no
// dataSubdir, so the Deploy actions never appeared for any of them.
//
//   The Witcher    Aurora. The exe is in System/, the content in Data/, and
//                  the engine reads loose files out of Data/Override ahead
//                  of the .bif archives. Adventure modules keep modules/.
//   The Witcher 2  RED Engine 1. The exe is in bin/, and loose files under
//                  CookedPC/ override the .dzip packs beside them.
//   The Witcher 3  REDengine. The exe is two folders down in bin/x64/, as
//                  Cyberpunk's is, and the install root is the deploy root.
//                  A mod is a folder of its own under mods/, named mod<Name>
//                  - the loader ignores one that is not - and a DLC-shaped
//                  one lives under dlc/. Mods ship either the whole path or
//                  just their own folder; folderPrefixRoutes places both.
//
// What is read off records and what is not: the Steam app ids and install
// folders are Steam's own (appinfo, 2026-12-25), and 292030 is now
// "The Witcher 3: Wild Hunt - Remastered" with installdir "The Witcher 3"
// and redprelauncher.exe as what it launches - the adapter said "The Witcher
// 3 Wild Hunt" before, which no longer matches. The Witcher 2 is NOT in that
// cache at all, so its app id is the one thing here nobody has confirmed; a
// GOG install does not need it. The GOG side is matched against the titles
// Heroic's own library records, and store_scan drops "the", "enhanced",
// "edition" and "remastered" as noise - so the first game's name comes down
// to one token, "witcher", and it is the exe beside it that tells the three
// installs apart.
//
// All three were installed from GOG while this was written, read off those
// installs - folder lists included - and proven by a deploy against each:
// scratch/install-probe reports the layout and says where the adapter
// disagrees with it, then places two mods, unticks one, re-deploys,
// undeploys and checks the install is as it was found.
class WitcherAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("witcher"); }
    QString displayName() const override { return QStringLiteral("The Witcher"); }
    QString steamAppId()  const override { return QStringLiteral("20900"); }
    SteamLayout steamLayout() const override {
        return {"The Witcher Enhanced Edition", "System/witcher.exe", ""};
    }
    // Read off the GOG install here: the Windows build, with its own
    // launcher.exe at the root beside System/ and Data/.
    QList<GogLayout> gogLayouts() const override { return {
        {"The Witcher Enhanced Edition", "System/witcher.exe", "launcher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"witcher"}; }
    // The exe sits in System/, the content one folder over in Data/.
    QString     dataSubdir() const override { return QStringLiteral("../Data"); }
    bool        overlayDeploy() const override { return true; }
    QString     looseContentSubdir() const override { return QStringLiteral("Override"); }
    // Data/'s own fifteen folders, listed off the install (2026-12-25): a
    // mod that ships one of them means that one, and everything else it
    // ships is loose content for Override.
    QStringList gameFolders() const override
    {
        return {"Cutscenes", "Dialogues", "Djinni",    "FX",
                "Meshes",    "modules",   "Movies",    "Music",
                "Override",  "Quests",    "Scripts",   "Sounds",
                "Templates", "Textures",  "voices"};
    }
};

class Witcher2Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("witcher2"); }
    QString displayName() const override { return QStringLiteral("The Witcher 2"); }
    // Not in Steam's cache on this machine: unconfirmed, and unused by a GOG
    // install, which is the copy here.
    QString steamAppId()  const override { return QStringLiteral("20920"); }
    // "witcher2" with no folder in front is the Linux build's binary, which
    // sits at the root of the folder holding CookedPC rather than in bin/ -
    // named here so the exe check, which looks from the game root, finds it.
    SteamLayout steamLayout() const override {
        return {"The Witcher 2", "bin/witcher2.exe", "", {"witcher2"}};
    }
    // The GOG copy installed here is the NATIVE LINUX build: no .exe
    // anywhere, start.sh at the root, and game/ holding both the ELF binary
    // and CookedPC. The Windows build keeps bin/witcher2.exe beside
    // CookedPC at the root, so both spellings are tried.
    QList<GogLayout> gogLayouts() const override { return {
        {"The Witcher 2", "game/witcher2",    ""},
        {"The Witcher 2", "bin/witcher2.exe", ""},
    }; }
    QStringList lutrisTokens() const override { return {"witcher", "2"}; }
    QString     dataSubdir() const override { return QStringLiteral(".."); }
    bool        overlayDeploy() const override { return true; }
    QString     gameRootFromData() const override { return QStringLiteral("."); }
    QString     looseContentSubdir() const override { return QStringLiteral("CookedPC"); }
    // Which is why the deploy root is found by looking for CookedPC rather
    // than by counting folders up from the exe: ".." is right for the
    // Windows shape and "." for the Linux one.
    QString     dataMarkerFolder() const override { return QStringLiteral("CookedPC"); }
    // The Linux build's own top level, beside CookedPC (2026-12-25).
    QStringList gameFolders() const override
    {
        return {"bin", "CookedPC", "crash_reporting", "fontconfig", "linux"};
    }
};

class Witcher3Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("witcher3"); }
    QString displayName() const override { return QStringLiteral("The Witcher 3"); }
    QString steamAppId()  const override { return QStringLiteral("292030"); }
    // Steam's own installdir and launch entry for 292030. x64_dx12 is the
    // other folder the game has shipped its exe in; either resolves the same
    // deploy root, two folders up.
    SteamLayout steamLayout() const override {
        return {"The Witcher 3", "bin/x64/witcher3.exe", "REDprelauncher.exe",
                {"bin/x64_dx12/witcher3.exe"}};
    }
    // The GOG copy installed here ships ONLY bin/x64_dx12: the Remaster has
    // no bin/x64 at all, and a layout naming it finds nothing. Both are
    // listed, and either is two folders down, so dataSubdir is the same.
    QList<GogLayout> gogLayouts() const override { return {
        {"The Witcher 3", "bin/x64_dx12/witcher3.exe", "REDprelauncher.exe"},
        {"The Witcher 3", "bin/x64/witcher3.exe",      "REDprelauncher.exe"},
    }; }
    QStringList lutrisTokens() const override { return {"witcher", "3"}; }
    QString     dataSubdir() const override { return QStringLiteral("../.."); }
    bool        overlayDeploy() const override { return true; }
    QString     gameRootFromData() const override { return QStringLiteral("."); }
    QList<QPair<QString, QString>> folderPrefixRoutes() const override
    {
        return {{QStringLiteral("mod"), QStringLiteral("mods")},
                {QStringLiteral("dlc"), QStringLiteral("dlc")}};
    }
    // mods/ and dlc/ are not in a fresh install - the first mod makes them -
    // and they are named here all the same: a mod that ships either is
    // shipping the whole path, and must keep it.
    QStringList gameFolders() const override
    {
        return {"mods", "dlc", "bin", "content"};
    }
};

// -- BioWare's Odyssey engine, the two Knights of the Old Republic -----
//
// Aurora's descendant, and the simplest deploy shape in this file: the exe
// sits at the install root, the engine reads loose files out of Override/
// beside it ahead of everything in its .bif and .erf archives, and that is
// the whole of what most mods are. So the install root is both the deploy
// root and the game root, as it is for Mafia III, and a tree that is not one
// of the game's own folders goes to Override.
//
// What is read off records rather than guessed. The Steam side is Steam's
// own appinfo (store API + api.steamcmd.net, 2026-12-28): app 32370 installs
// to swkotor/ and launches swkotor.exe, app 208580 installs to "Knights of
// the Old Republic II" and launches swkotor2.exe, and the sequel also ships
// a NATIVE LINUX build whose launch entry is ./KOTOR2 - hence otherExes, the
// same two-spellings case as Half-Life and The Witcher 2. The Nexus sections
// are kotor and kotor2, which is what the ids are spelled as. The GOG titles
// are the ones in this machine's own Heroic library (1207666283 and
// 1421404581).
//
// The mod scene's other half does not ship files at all: TSLPatcher and its
// Python reimplementation HoloPatcher install a mod by merging rows into the
// game's 2DA tables and strings into dialog.tlk, and such a mod ships
// `tslpatchdata/changes.ini` plus the patcher executable rather than a tree
// to copy. Linking those into Override does nothing, and the deploy would
// later put the game's own 2DAs back over the patcher's work without
// noticing - so they are declared as an external installer and the app says
// so instead. The suffixes are file names because the matcher is a suffix
// test (launch_warnings::externalInstallerPackages).
//
// Both were installed from GOG while this was written and read off those
// copies, folder lists included, then proven by a deploy against each:
// scratch/install-probe places two mods - one in the bare shape that has to
// be routed into Override, one already in the game's own layout - unticks
// one, re-deploys, undeploys, and checks the install is as it was found.
class KotorAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("kotor"); }
    // Named for the shelf people look on, not the one the shops use. Called
    // "Star Wars: ..." it sorted between Skyrim and Stardew Valley in the
    // sixty-entry add list, where nobody goes looking for KOTOR, and typing
    // k took you to Kingdom Come instead (2026-12-28). "Star Wars" is not
    // lost - it is an alias, which is what the filter reads as well.
    QString displayName() const override
    {
        return QStringLiteral("Knights of the Old Republic (KOTOR)");
    }
    QStringList searchAliases() const override
    {
        return {QStringLiteral("Star Wars"), QStringLiteral("swkotor")};
    }
    QString     steamAppId() const override { return QStringLiteral("32370"); }
    SteamLayout steamLayout() const override
    {
        return {"swkotor", "swkotor.exe", ""};
    }
    // Heroic's library calls it "STAR WARS™: Knights of the Old Republic",
    // which no exact candidate can equal - the trademark glyph alone sees to
    // that. The name pass is a subset test, so what is declared is the title
    // with the punctuation dropped. Those words also match the
    // SEQUEL's title - "Knights of the Old Republic" is inside "... II: The
    // Sith Lords" - and what keeps that harmless is the exe: the fuzzy pass
    // only answers when the named file is there, and a KOTOR II folder holds
    // swkotor2.exe, never swkotor.exe.
    QList<GogLayout> gogLayouts() const override
    {
        return {{"Star Wars Knights of the Old Republic", "swkotor.exe", ""}};
    }
    // No lutrisTokens on purpose. Lutris's own slug for this game,
    // "star-wars-knights-of-the-old-republic", is a PREFIX of the sequel's
    // ("...-ii", "...-ii-the-sith-lords"), the token test is a substring
    // match with no way to exclude, and findLutrisGameExe answers with the
    // first config whose exe exists - so on a machine with a Lutris KOTOR II
    // and no KOTOR I, this would hand back the sequel's install and deploy
    // the first game's mods into it. Being sent to a folder picker is the
    // better of the two. The sequel's token cannot collide and is declared.
    QString dataSubdir()       const override { return QStringLiteral("."); }
    QString gameRootFromData() const override { return QStringLiteral("."); }
    // Loose files the engine reads ahead of its own archives. Both installs
    // here already have the folder and GOG's own patch sits in it - 77 files
    // in the first game, 108 in the second - so a deploy lands beside those
    // and the displaced-file backup is what covers a name collision.
    QString looseContentSubdir() const override { return QStringLiteral("Override"); }
    // The install's own top level, read off the GOG copy at
    // /mnt/nvme_4TB/Jocs/Star Wars - KotOR (2026-12-28). A mod that ships one
    // of these means that one; everything else it ships is loose content.
    // Compared without case, which matters here: the first game spells them
    // lower case and the second mostly capitalised.
    QStringList gameFolders() const override
    {
        return {"Override",    "TexturePacks", "data",        "lips",
                "miles",       "modules",      "movies",      "rims",
                "saves",       "streammusic",  "streamsounds", "streamwaves",
                "utils"};
    }
    ExternalInstaller externalInstaller() const override
    {
        return {{QStringLiteral("changes.ini"), QStringLiteral("namespaces.ini")},
                QStringLiteral("TSLPatcher / HoloPatcher"),
                QStringLiteral("https://deadlystream.com/files/file/163-tslpatcher/"),
                {}};
    }
};

// The sequel is the same engine and the same deploy shape; what differs is
// the storefront data, and that it is the one of the two with a native Linux
// build. Obsidian's extra content folders (the ones KOTOR I has no
// equivalent of) come off the install with the rest of gameFolders().
class Kotor2Adapter : public KotorAdapter {
public:
    QString id()          const override { return QStringLiteral("kotor2"); }
    QString displayName() const override
    {
        return QStringLiteral("Knights of the Old Republic II (KOTOR 2)");
    }
    // The subtitle is an alias rather than part of the label: "Sith Lords" is
    // what half the scene calls this game, and the label is long enough.
    QStringList searchAliases() const override
    {
        return {QStringLiteral("Star Wars"), QStringLiteral("swkotor2"),
                QStringLiteral("The Sith Lords")};
    }
    QString     steamAppId() const override { return QStringLiteral("208580"); }
    // Steam's own installdir and launch entries for 208580. "KOTOR2" with no
    // suffix is the native Linux binary at the root of the same folder, which
    // the exe check has to know about or a Linux depot install is invisible.
    SteamLayout steamLayout() const override
    {
        return {"Knights of the Old Republic II", "swkotor2.exe", "", {"KOTOR2"}};
    }
    QList<GogLayout> gogLayouts() const override
    {
        return {{"Knights of the Old Republic II", "swkotor2.exe", ""},
                {"Knights of the Old Republic II", "KOTOR2",       ""}};
    }
    // Unambiguous in the other direction: the sequel's slug carries the "ii"
    // the first game's does not, so this matches only its own configs.
    QStringList lutrisTokens() const override
    {
        return {QStringLiteral("knights-of-the-old-republic-ii")};
    }
    // Read off the GOG copy at /mnt/nvme_2TB/Jocs/Star Wars - KotOR2
    // (2026-12-28). Obsidian renamed streamwaves to StreamVoice and added
    // LocalVault; Docs and Links are GOG's own packaging. The first game's
    // list is not a subset of this one, which is why each declares its own.
    QStringList gameFolders() const override
    {
        return {"Docs",        "Links",         "LocalVault", "Miles",
                "Modules",     "Movies",        "Override",   "Saves",
                "StreamMusic", "StreamSounds",  "StreamVoice", "TexturePacks",
                "data",        "lips",          "rims",        "utils"};
    }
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

// -- Monolith Lithtech: the F.E.A.R. games -----------------------------
//
// Every id, folder and exe below is Steam's own record, read from this
// machine's appinfo cache, and every one of the five was then checked
// against the installed game. Nothing is from memory.
//
// Three Steam apps share one folder: F.E.A.R., Extraction Point and Perseus
// Mandate all install to "FEAR Ultimate Shooter Edition", the expansions as
// FEARXP\ and FEARXP2\ inside it, each with its own exe and its own
// Default.archcfg. dataSubdir is relative to the folder holding the exe, so
// "." gives each of the three its own deploy root, and gamesSharingDataDir
// compares resolved roots, so they do not warn about one another.
//
// The engine opens only the archives named in that list, one per line, later
// lines winning. A mod ships an .Arch00 (.Arch01 for F.E.A.R. 2) for the exe's
// folder, and the deploy lists it through ArchiveConfig::Style::PlainLineList
// (fear_archcfg.h), takes it off again once it is no longer deployed, and the
// undeploy restores the list. The file's case differs between the games and matters on this
// filesystem: Default.archcfg for F.E.A.R. 1 and both expansions,
// default.archcfg for F.E.A.R. 2 - both read off disk.
//
// gameFolders names "Game", the loose-files folder the list refers to, so a
// mod that ships Game/... is left where it is. Bare asset folders at a mod's
// top level are NOT routed under Game/: there is no default-loose hook, mods
// for these games ship .Arch0x almost without exception, and inventing a
// route is how files land where nothing reads them.
//
// Proven on all five installs here (scratch/fear-probe, 2026-12-24): deploy,
// a change of list, re-deploy and undeploy, every archcfg byte for byte after.
class FearLithtechAdapter : public GameAdapter {
public:
    QString     dataSubdir() const override { return QStringLiteral("."); }
    bool        overlayDeploy() const override { return true; }
    QStringList gameFolders() const override { return {QStringLiteral("Game")}; }
    QStringList lutrisTokens() const override { return {"fear"}; }
};

class FearAdapter : public FearLithtechAdapter {
public:
    QString id()          const override { return QStringLiteral("fear"); }
    // The program is at the install root here, unlike the two expansions,
    // which live a folder down inside it and keep the base class's "..".
    QString gameRootFromData() const override { return QStringLiteral("."); }
    QString displayName() const override { return QStringLiteral("F.E.A.R."); }
    QString steamAppId()  const override { return QStringLiteral("21090"); }
    SteamLayout steamLayout() const override {
        return {"FEAR Ultimate Shooter Edition", "FEAR.exe", ""};
    }
    ArchiveConfig archiveConfig() const override {
        return { ArchiveConfig::Style::PlainLineList,
                 QStringLiteral("Default.archcfg"), QStringLiteral(".Arch00"),
                 {}, /*createIfMissing=*/false, /*listInGameDir=*/true };
    }
};

class FearExtractionPointAdapter : public FearLithtechAdapter {
public:
    QString id()          const override { return QStringLiteral("fearextractionpoint"); }
    QString displayName() const override
    {
        return QStringLiteral("F.E.A.R.: Extraction Point");
    }
    QString steamAppId()  const override { return QStringLiteral("21110"); }
    SteamLayout steamLayout() const override {
        return {"FEAR Ultimate Shooter Edition", "FEARXP/FEARXP.exe", ""};
    }
    ArchiveConfig archiveConfig() const override {
        return { ArchiveConfig::Style::PlainLineList,
                 QStringLiteral("Default.archcfg"), QStringLiteral(".Arch00"),
                 {}, /*createIfMissing=*/false, /*listInGameDir=*/true };
    }
};

class FearPerseusMandateAdapter : public FearLithtechAdapter {
public:
    QString id()          const override { return QStringLiteral("fearperseusmandate"); }
    QString displayName() const override
    {
        return QStringLiteral("F.E.A.R.: Perseus Mandate");
    }
    QString steamAppId()  const override { return QStringLiteral("21120"); }
    SteamLayout steamLayout() const override {
        return {"FEAR Ultimate Shooter Edition", "FEARXP2/FEARXP2.exe", ""};
    }
    ArchiveConfig archiveConfig() const override {
        return { ArchiveConfig::Style::PlainLineList,
                 QStringLiteral("Default.archcfg"), QStringLiteral(".Arch00"),
                 {}, /*createIfMissing=*/false, /*listInGameDir=*/true };
    }
};

// F.E.A.R. 2: Reborn (Steam 16465) is a DLC, not a game. It has no install
// folder of its own and is already on disk as DLC01..DLC03_*.Arch01 inside
// FEAR2/, so this profile covers it and it gets no entry.
class Fear2Adapter : public FearLithtechAdapter {
public:
    QString id()          const override { return QStringLiteral("fear2"); }
    // The program is at the install root here, unlike the two expansions,
    // which live a folder down inside it and keep the base class's "..".
    QString gameRootFromData() const override { return QStringLiteral("."); }
    QString displayName() const override
    {
        return QStringLiteral("F.E.A.R. 2: Project Origin");
    }
    QString steamAppId()  const override { return QStringLiteral("16450"); }
    SteamLayout steamLayout() const override {
        return {"FEAR2", "FEAR2.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"fear", "2"}; }
    ArchiveConfig archiveConfig() const override {
        // lower-case on disk, unlike the first game's
        return { ArchiveConfig::Style::PlainLineList,
                 QStringLiteral("default.archcfg"), QStringLiteral(".Arch01"),
                 {}, /*createIfMissing=*/false, /*listInGameDir=*/true };
    }
};

// F.E.A.R. 3 is Day 1 Studios, not Monolith: .dsPack archives under
// resources/, no archcfg, and its few mods are loose drops into the root or
// resources/. Plain overlay, nothing to write - so the base class's archive
// config is put back to None here.
class Fear3Adapter : public FearLithtechAdapter {
public:
    QString id()          const override { return QStringLiteral("fear3"); }
    // The program is at the install root here, unlike the two expansions,
    // which live a folder down inside it and keep the base class's "..".
    QString gameRootFromData() const override { return QStringLiteral("."); }
    QString displayName() const override { return QStringLiteral("F.E.A.R. 3"); }
    QString steamAppId()  const override { return QStringLiteral("21100"); }
    SteamLayout steamLayout() const override {
        return {"F.E.A.R. 3", "F.E.A.R. 3.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"fear", "3"}; }
    QStringList gameFolders() const override { return {QStringLiteral("resources")}; }
    ArchiveConfig archiveConfig() const override { return {}; }
};

// -- Valve ----------------------------------------------------------------
// GoldSrc (Half-Life) and Source (Half-Life 2) both read mods from folders
// of their own beside the game's, never by overwriting it, and both folders
// are absent until something creates them:
//
//   GoldSrc  <game>_addon/ beside <game>/: valve_addon/ beside valve/. The
//            engine's search path is <game>_addon, <game>_hd, <game>_downloads,
//            <game>, and hw.so in the Half-Life install carries exactly those
//            format strings. A full mod is a folder with its own liblist.gam
//            at the install root, started with -game <folder>.
//   Source   <game>/custom/*: every subfolder is mounted as a tree and every
//            .vpk directly in custom/ as an archive, in alphabetical order,
//            ahead of the game's own paks - read off Half-Life 2's five
//            gameinfo.txt. A .vpk inside a subfolder is not opened. A full
//            mod is a folder with a gameinfo.txt, started with -game.
//
// So the deploy root is the install root (dataSubdir "."), as for every other
// overlay game, and the redirection is a route (root_routes.h): a mod's
// content goes under looseContentSubdir - valve_addon/, hl2/custom/nerevarine/
// - except what the author put under one of the game's own folders
// (gameFolders) and a folder that is a game of its own (rootMarkerFiles),
// which overlay the root as they stand. One folder of ours under custom/,
// not one per mod: the list order settles conflicts, as everywhere else in
// the app, where custom/'s own order is the alphabet. The bare .vpk most
// Source mods ship goes to custom/ itself (looseArchiveSubdir).
//
// The Half-Life games here are the NATIVE Linux depots - hl.sh and hl_linux,
// no hl.exe - and a Proton-forced install is the Windows depot, so the
// layouts name both spellings (SteamLayout::otherExes). Launching goes
// through Steam, which runs whichever depot it installed.
//
// Known gap: a mod packed from inside the mod dir, custom/Mine/..., lands
// under hl2/custom/nerevarine/custom/Mine/. Rare; the author's own hl2/...
// packaging and the bare tree are both handled.
//
// Proven on the three installs here (scratch/valve-probe, 2026-12-24):
// deploy, untick, re-deploy and undeploy of a bare tree and a bare .vpk,
// the install root and the engine's folder as found afterwards. Black Mesa
// is not installed and stays unproven.
class GoldSrcAdapter : public GameAdapter {
public:
    QString     dataSubdir() const override { return QStringLiteral("."); }
    bool        overlayDeploy() const override { return true; }
    QString     gameRootFromData() const override { return QStringLiteral("."); }
    QStringList rootMarkerFiles() const override { return {QStringLiteral("liblist.gam")}; }
};

// The Half-Life folder holds every GoldSrc game Steam installs into it -
// Opposing Force's gearbox/, Blue Shift's bshift/, Counter-Strike's cstrike/
// and the rest - so a mod shipping one of those keeps it. No Lutris tokens:
// any that match this game's config also match the sequel's.
class HalfLifeAdapter : public GoldSrcAdapter {
public:
    QString id()          const override { return QStringLiteral("halflife"); }
    QString displayName() const override { return QStringLiteral("Half-Life"); }
    QString steamAppId()  const override { return QStringLiteral("70"); }
    SteamLayout steamLayout() const override {
        return {"Half-Life", "hl.sh", "", {"hl.exe"}};
    }
    QString     looseContentSubdir() const override { return QStringLiteral("valve_addon"); }
    QStringList gameFolders() const override
    {
        return {"valve", "valve_hd", "valve_addon", "platform", "gearbox", "bshift",
                "cstrike", "czero", "tfc", "dmc", "ricochet", "dod"};
    }
};

// Half-Life: Restored is a GoldSrc game of its own on Steam: a Windows
// program (restored.exe, which Steam runs under Proton) with the engine in
// bin/ - its hw.dll carries the same _addon search path - and the mod dir
// vector/, read off the install.
class HalfLifeRestoredAdapter : public GoldSrcAdapter {
public:
    QString id()          const override { return QStringLiteral("halfliferestored"); }
    QString displayName() const override { return QStringLiteral("Half-Life: Restored"); }
    QString steamAppId()  const override { return QStringLiteral("1283930"); }
    SteamLayout steamLayout() const override {
        return {"Half-Life Restored", "restored.exe", ""};
    }
    QString     looseContentSubdir() const override { return QStringLiteral("vector_addon"); }
    QStringList gameFolders() const override
    {
        return {"vector", "vector_addon", "platform", "bin"};
    }
};

class SourceAdapter : public GameAdapter {
public:
    QString     dataSubdir() const override { return QStringLiteral("."); }
    bool        overlayDeploy() const override { return true; }
    QString     gameRootFromData() const override { return QStringLiteral("."); }
    QStringList rootMarkerFiles() const override { return {QStringLiteral("gameinfo.txt")}; }
    QStringList looseArchiveExts() const override { return {QStringLiteral(".vpk")}; }
};

// Half-Life 2 with Episode One, Episode Two and Lost Coast: one Steam folder
// since the 20th anniversary build, started as -game hl2_complete, and every
// one of its five gameinfo.txt mounts hl2/custom/*, so one profile serves
// all of them and hl2/custom/ is the one right place. gameFolders is the
// install's own top level.
class HalfLife2Adapter : public SourceAdapter {
public:
    QString id()          const override { return QStringLiteral("halflife2"); }
    QString displayName() const override { return QStringLiteral("Half-Life 2"); }
    QString steamAppId()  const override { return QStringLiteral("220"); }
    SteamLayout steamLayout() const override {
        return {"Half-Life 2", "hl2.sh", "", {"hl2.exe"}};
    }
    QStringList lutrisTokens() const override { return {"half-life-2"}; }
    QString     looseArchiveSubdir() const override { return QStringLiteral("hl2/custom"); }
    QString     looseContentSubdir() const override { return QStringLiteral("hl2/custom/nerevarine"); }
    QStringList gameFolders() const override
    {
        return {"hl2", "episodic", "ep2", "lostcoast", "hl2_complete", "hl2mp", "bin",
                "platform", "steam_input"};
    }
};

// Black Mesa: Source 2013, mod dir bms/. Not installed here when this was
// written: the folder and both programs are Steam's own records, bms/custom/*
// is the engine's rule, to be read off its gameinfo.txt once it is.
class BlackMesaAdapter : public SourceAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id()          const override { return QStringLiteral("blackmesa"); }
    QString displayName() const override { return QStringLiteral("Black Mesa"); }
    QString steamAppId()  const override { return QStringLiteral("362890"); }
    SteamLayout steamLayout() const override {
        return {"Black Mesa", "bms.sh", "", {"bms.exe"}};
    }
    QStringList lutrisTokens() const override { return {"black-mesa"}; }
    QString     looseArchiveSubdir() const override { return QStringLiteral("bms/custom"); }
    QString     looseContentSubdir() const override { return QStringLiteral("bms/custom/nerevarine"); }
    QStringList gameFolders() const override
    {
        return {"bms", "bin", "platform"};
    }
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

// -- Obsidian, Unreal Engine 5 -----------------------------------------
//
// Avowed is an Unreal game and mods it the Unreal way: a .pak, usually with
// a .ucas and a .utoc beside it, dropped into `Content/Paks/~mods`, where the
// tilde is what makes the engine load it ahead of its own. So the whole of
// the deploy is the pak route Oblivion Remastered already uses, and the one
// thing this adapter has to get right is WHERE that folder is.
//
// It is not under a folder called Avowed. The Unreal project is named for
// Obsidian's codename, **Alabama**, so the real executable is
// `Alabama/Binaries/Win64/Avowed-Win64-Shipping.exe` and the mods go to
// `Alabama/Content/Paks/~mods`, beside the game's own Alabama-Windows.pak.
// All of that is off the Steam install here, and both pak routes were proven
// against it with scratch/install-probe --deploy: a bare .pak buried a folder
// deep lands flattened in ~mods, one in a LogicMods folder lands in
// Paks/LogicMods, one was unticked and re-deployed, and the undeploy left the
// install as it was found.
//
// What is read off records: Steam's own appinfo (store API and
// api.steamcmd.net, 2026-12-29) gives app 2457220, installdir "Avowed",
// `Avowed.exe` as the thing it launches, and Windows as the only platform -
// there is no Linux depot, so this is a Proton profile. The Nexus section is
// avowed, which has an official Vortex extension, so its files come over
// nxm:// like anyone else's and no download watcher is wanted.
//
// `Avowed.exe` at the root is Unreal's launcher stub and the shipping exe is
// four folders down, which is why `Alabama` is named as the marker: the
// deploy root is then found by looking for that folder, and both spellings of
// the program resolve to the same install root (install_layout::dataDirForExe
// walks up to three levels, and the shipping exe is exactly three down).
//
// Script mods are covered too, which the comment here used to say they were
// not. UE4SS reads Lua and DLL mods from
// `Alabama/Binaries/Win64/ue4ss/Mods/<name>` and loads only what `mods.txt`
// names, so a folder placed and left out of that file does nothing at all;
// ue4ss_mods writes it, keeping UE4SS's own entries and the player's. UE4SS
// itself stays unmanaged - it is version-gated against the game build and two
// copies at once stop the game - and the launch check says when it is missing.
class AvowedAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("avowed"); }
    QString displayName() const override { return QStringLiteral("Avowed"); }
    QString steamAppId()  const override { return QStringLiteral("2457220"); }
    SteamLayout steamLayout() const override
    {
        return {"Avowed", "Avowed.exe", "",
                {"Alabama/Binaries/Win64/Avowed-Win64-Shipping.exe"}};
    }
    // No lutrisTokens, for the reason KOTOR I has none: "avowed" is inside
    // "unavowed" and "disavowed", both of them real games with real Lutris
    // slugs, and the token test is a substring match with no way to exclude.
    // This machine owns Unavowed. Answering an Avowed query with that
    // install would drop Unreal pak mods into an adventure game.
    QString dataSubdir()       const override { return QStringLiteral("."); }
    QString gameRootFromData() const override { return QStringLiteral("."); }
    // The install root is the folder that HOLDS Alabama, whichever of the two
    // executables was found.
    QString dataMarkerFolder() const override { return QStringLiteral("Alabama"); }
    // .pak, .ucas and .utoc, wherever the mod kept them, flattened into
    // ~mods; a LogicMods folder goes to Paks/LogicMods instead, which
    // root_routes works out from this path's own parent.
    QString pakModsSubdir() const override
    {
        return QStringLiteral("Alabama/Content/Paks/~mods");
    }
    // Where UE4SS reads script mods from: beside the game's real program,
    // which is where its installer puts it. Read off this install.
    QString ue4ssModsSubdir() const override
    {
        return QStringLiteral("Alabama/Binaries/Win64/ue4ss/Mods");
    }
    // Not every Avowed mod is a pak. A good part of the scene is ReShade
    // presets - the nude mods among them - and a preset's whole payload is a
    // `ShaderToggler.ini` that the ShaderToggler add-on reads from beside the
    // game's own program. The exe is four folders down, so overlaid where the
    // mod kept it that file lands at the install root and is read by nothing,
    // while the deploy reports success (2026-12-29).
    //
    // The route below is the loose-file one Cyberpunk uses for its bare
    // .archive, pointed at the exe's folder. The suffixes are whole file
    // names because the matcher is an endsWith - the same reading that lets
    // the TSLPatcher check match a file called changes.ini.
    QString looseArchiveSubdir() const override
    {
        return QStringLiteral("Alabama/Binaries/Win64");
    }
    QStringList looseArchiveExts() const override
    {
        return {QStringLiteral("ShaderToggler.ini"), QStringLiteral("ReShade.ini"),
                QStringLiteral(".addon64"), QStringLiteral(".addon")};
    }
    // The install's whole top level, read off the Steam copy at
    // /mnt/nvme_4TB/SteamLibrary/steamapps/common/Avowed (2026-12-29). Not
    // consulted by anything today - gameFolders is read on the loose-content
    // route, which a pak-only game has none of - but written down because it
    // is what the install holds, and because install-probe otherwise reports
    // four folders it cannot account for every time it is run.
    QStringList gameFolders() const override
    {
        return {"Alabama", "Engine", "GamingRepair", "GamingRepairScript"};
    }
};

// Bloober Team's Unreal 5 horror game, and the same deploy as Avowed: a
// `.pak` with its `.ucas` and `.utoc` into `Content/Paks/~mods`, a LogicMods
// folder to `Paks/LogicMods`, nothing else needed - its mod pages say to
// launch the game normally, with no loader and no launch options.
//
// Steam's own appinfo for 2101960 (2026-12-30), and the two things in it
// nobody would have guessed. The install folder is **"Cronos. The New Dawn"**,
// with a full stop after the first word, and the Unreal project inside it is
// plain `Cronos` - so the real program is `Cronos/Binaries/Win64/Cronos.exe`
// while `Cronos.exe` at the root is the launcher stub Steam starts. Both are
// called Cronos.exe, which is why the marker folder below does the finding
// rather than any count of folders.
//
// It also ships a NATIVE LINUX build, and that is what Steam installed here:
// `Cronos.sh` at the root and `Cronos/Binaries/Linux/Cronos-Linux-Shipping`
// under it, with no .exe anywhere in the tree. Declaring `Cronos.sh` is what
// makes that install findable at all. Steam's record also lists
// `Cronos/Binaries/Linux/Cronos` for its internal dev build, which no depot
// ships; the shipping binary's real name is the one below.
//
// The Nexus section is cronosthenewdawn, which is what the id is spelled as,
// and it has an official Vortex extension, so its files arrive over nxm like
// anyone else's.
//
// Read off the Steam install here and proven by a deploy into it with
// scratch/install-probe --deploy: a bare .pak buried a folder deep lands
// flattened in ~mods, one in a LogicMods folder lands in Paks/LogicMods, one
// was unticked and re-deployed, and the undeploy left the install as found.
class CronosAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("cronosthenewdawn"); }
    QString displayName() const override
    {
        return QStringLiteral("Cronos: The New Dawn");
    }
    QString     steamAppId() const override { return QStringLiteral("2101960"); }
    SteamLayout steamLayout() const override
    {
        return {"Cronos. The New Dawn", "Cronos.exe", "",
                {"Cronos/Binaries/Win64/Cronos.exe", "Cronos.sh",
                 "Cronos/Binaries/Linux/Cronos-Linux-Shipping"}};
    }
    // Lutris's own slug. It also matches that game's demo and deluxe entries,
    // which are the same game in a different package rather than a different
    // game, so unlike KOTOR I and Avowed there is nothing here to refuse.
    QStringList lutrisTokens() const override
    {
        return {QStringLiteral("cronos-the-new-dawn")};
    }
    QString dataSubdir()       const override { return QStringLiteral("."); }
    QString gameRootFromData() const override { return QStringLiteral("."); }
    QString dataMarkerFolder() const override { return QStringLiteral("Cronos"); }
    QString pakModsSubdir() const override
    {
        return QStringLiteral("Cronos/Content/Paks/~mods");
    }
    // The whole of the install's top level, and it is only these two.
    QStringList gameFolders() const override { return {"Cronos", "Engine"}; }
    // No ReShade route, unlike Avowed. The copy here is the native Linux
    // build: there is no Binaries/Win64 in it, and ReShade is a Windows dll
    // that does not run against a native binary at all, so pointing a route
    // at that folder would invent one the game has never had. A preset is
    // still not silent - reshade_check names the mod and the folder before
    // launch - and if a Proton install of this game turns up, the rule is
    // Avowed's, one line away.
};

// -- The two Silent Hills ----------------------------------------------
//
// Bloober's remake and Konami's new one, both Unreal 5, both the same deploy
// as Avowed and Cronos: a .pak with its .ucas and .utoc into
// `<project>/Content/Paks/~mods`, a LogicMods folder beside it, nothing else.
//
// And both hide behind a project folder that is not the game's name, which is
// the only part of an Unreal adapter that cannot be worked out from the title.
// Read off the installs here, and the same spelling the mod pages use:
//
//   SILENT HILL 2    SHProto   (the remake kept its prototype codename)
//   SILENT HILL f    SHf
//
// The root .exe is Unreal's launcher stub in both, which is what the store
// starts; the game itself is `<project>/Binaries/Win64/<project>-Win64-
// Shipping.exe`. Steam's record names a dev build at a third path that no
// depot ships, so what is declared below is the stub and the shipping binary
// that is actually on disk.
class SilentHill2Adapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("silenthill2"); }
    QString displayName() const override { return QStringLiteral("Silent Hill 2"); }
    QString steamAppId()  const override { return QStringLiteral("2124490"); }
    SteamLayout steamLayout() const override
    {
        return {"SILENT HILL 2", "SHProto.exe", "",
                {"SHProto/Binaries/Win64/SHProto-Win64-Shipping.exe"}};
    }
    // The copy here is GOG's, in a folder Heroic calls "Silent Hill 2" while
    // its library title is "SILENT HILL 2"; the name pass is a subset test,
    // so either spelling finds it.
    QList<GogLayout> gogLayouts() const override
    {
        return {{"Silent Hill 2", "SHProto.exe", ""}};
    }
    QString dataSubdir()       const override { return QStringLiteral("."); }
    QString gameRootFromData() const override { return QStringLiteral("."); }
    QString dataMarkerFolder() const override { return QStringLiteral("SHProto"); }
    QString pakModsSubdir() const override
    {
        return QStringLiteral("SHProto/Content/Paks/~mods");
    }
    // Script mods, where UE4SS reads them: beside the game's real program,
    // the same shape as Avowed's (ue4ss_mods.h).
    QString ue4ssModsSubdir() const override
    {
        return QStringLiteral("SHProto/Binaries/Win64/ue4ss/Mods");
    }
    QStringList gameFolders() const override { return {"SHProto", "Engine"}; }
};

class SilentHillFAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("silenthillf"); }
    QString displayName() const override { return QStringLiteral("Silent Hill f"); }
    QString steamAppId()  const override { return QStringLiteral("2947440"); }
    SteamLayout steamLayout() const override
    {
        return {"SILENT HILL f", "SHf.exe", "",
                {"SHf/Binaries/Win64/SHf-Win64-Shipping.exe"}};
    }
    QString dataSubdir()       const override { return QStringLiteral("."); }
    QString gameRootFromData() const override { return QStringLiteral("."); }
    QString dataMarkerFolder() const override { return QStringLiteral("SHf"); }
    QString pakModsSubdir() const override
    {
        return QStringLiteral("SHf/Content/Paks/~mods");
    }
    // Script mods, where UE4SS reads them: beside the game's real program,
    // the same shape as Avowed's (ue4ss_mods.h).
    QString ue4ssModsSubdir() const override
    {
        return QStringLiteral("SHf/Binaries/Win64/ue4ss/Mods");
    }
    QStringList gameFolders() const override { return {"SHf", "Engine"}; }
};

// -- Rebellion's Asura engine ------------------------------------------
//
// Atomfall looks like the awkward one and is the simplest in this file. It is
// not Unreal, it has no mod loader and no manager integration, and its mods
// are plain overlays of the install: a mod ships `gui/`, `misc/`, `envs/` or
// `bin/` and every page says the same thing - copy them in, replace when
// asked, and back up the originals first because a game patch will put its
// own back.
//
// Which is this app's ordinary overlay, the Mafia III shape, with the two
// warnings answered by machinery that is already here: the deploy backs up
// every file it displaces and undeploy puts them back, and Repair deployment
// re-places everything after a patch has rewritten a file behind the record's
// back. No routes at all.
//
// Steam's own record: app 801800, installdir Atomfall, and what it starts is
// `launcher\Atomfall.exe` - one folder down, which is why the install root is
// found by the folder it must hold rather than from the exe's own.
class AtomfallAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("atomfall"); }
    QString displayName() const override { return QStringLiteral("Atomfall"); }
    QString steamAppId()  const override { return QStringLiteral("801800"); }
    SteamLayout steamLayout() const override
    {
        return {"Atomfall", "launcher/Atomfall.exe", "", {"bin/Atomfall_dx12.exe"}};
    }
    QStringList lutrisTokens() const override { return {QStringLiteral("atomfall")}; }
    QString dataSubdir()       const override { return QStringLiteral("."); }
    QString gameRootFromData() const override { return QStringLiteral("."); }
    // Both executables are a folder down, so neither answers "where is the
    // root" on its own; bin/ is in it and in nothing else nearby.
    QString dataMarkerFolder() const override { return QStringLiteral("bin"); }
    // The whole top level, off the install (2026-12-30). Every one of them is
    // somewhere a mod legitimately ships files into, which is the point of
    // naming them: an overlay leaves a mod's own `gui/` or `envs/` alone.
    QStringList gameFolders() const override
    {
        return {"bin",        "chars",  "dlcsystem", "envs",   "fg3",
                "fmv",        "fonts",  "gui",       "launcher", "legal",
                "misc",       "parameters", "rewards", "sounds", "stat",
                "text",       "textures", "tutorials", "world"};
    }
};

// -- FromSoftware ------------------------------------------------------
//
// Sekiro is a flat folder: sekiro.exe, five Data<N>.bdt/bhd archives, movie/
// and sound/. Nothing in it reads a mod; what does is Mod Engine, an injected
// dinput8.dll that redirects the game's file reads into a **`mods/`** folder
// at the root holding the game's own structure - `parts/`, `obj/`, `sfx/`,
// `menu/`, `msg/`.
//
// So a mod ships that structure bare and it belongs under `mods/`, which is
// `looseContentSubdir`, the field The Witcher and Half-Life use. It answers
// the pitfall on every guide for this game, the doubled `mods\MODS\obj`: a
// mod that already ships `mods/...` is left exactly where it is, because the
// route skips a tree that is already at its destination.
//
// Mod Engine itself is NOT managed. It is version-gated against the game
// build - the usual build wants Sekiro 1.02 to 1.04 and 1.6 needs a patched
// one - and when two mods want the same dll name they have to be chainloaded
// by hand. A mod that ships it is overlaid like any other file; nothing here
// pretends to own it, for the same reason GTA V's ASI loader is left alone.
class SekiroAdapter : public GameAdapter {
public:
    QString id()          const override { return QStringLiteral("sekiro"); }
    QString displayName() const override
    {
        return QStringLiteral("Sekiro: Shadows Die Twice");
    }
    QString     steamAppId() const override { return QStringLiteral("814380"); }
    SteamLayout steamLayout() const override
    {
        return {"Sekiro", "sekiro.exe", ""};
    }
    QStringList lutrisTokens() const override { return {QStringLiteral("sekiro")}; }
    QString dataSubdir()        const override { return QStringLiteral("."); }
    QString gameRootFromData()  const override { return QStringLiteral("."); }
    QString looseContentSubdir() const override { return QStringLiteral("mods"); }
    // The install's own two, plus the folder Mod Engine reads. `mods` is not
    // in a fresh install - the first mod makes it - and it is named here all
    // the same, so a mod shipping the whole path keeps it.
    QStringList gameFolders() const override { return {"movie", "sound", "mods"}; }
};

// -- Troika ------------------------------------------------------------
//
// Bloodlines is a Source game from 2004 and it mods like one: a content
// folder at the install root, chosen at launch with `-game <folder>`. The
// install ships two of them - `Vampire`, the vanilla content, and
// `Unofficial_Patch`, which the current GOG build includes - and the big mods
// (Clan Quest, Camarilla Edition, The Final Nights) each add a third of their
// own. So a mod IS a root folder, the deploy overlays the root as it stands,
// and Launch Settings already knows how to pass `-game`.
//
// Read off the stores' own records rather than an install, since there is no
// copy on this machine (2026-12-30):
//
//   Steam app 2600   installdir "Vampire The Masquerade - Bloodlines",
//                    launch vampire.exe
//   GOG  1207659240  installDirectory "VtMB", and its build manifest lists
//                    Vampire.exe, Loader.exe, Bin/, Docs/, Vampire/ and
//                    Unofficial_Patch/ at the root - note the capital V,
//                    which Steam's copy does not have.
//
// No looseContentSubdir, and that is the open question for the day it is
// installed. A mod shipping a bare `materials/` or `models/` tree belongs in
// whichever content folder the user launches, and nothing here can know which
// - the folders carry no marker file to tell them apart, unlike GoldSrc's
// liblist.gam. Overlaying the root puts such a tree where it does nothing,
// which is at least visible; routing it into the wrong content folder would
// be silently shadowed by the other one.
class BloodlinesAdapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("vampirebloodlines"); }
    QString displayName() const override
    {
        return QStringLiteral("Vampire: The Masquerade - Bloodlines");
    }
    QString     steamAppId() const override { return QStringLiteral("2600"); }
    SteamLayout steamLayout() const override
    {
        return {"Vampire The Masquerade - Bloodlines", "vampire.exe", "",
                {"Vampire.exe"}};
    }
    QList<GogLayout> gogLayouts() const override
    {
        return {{"VtMB", "Vampire.exe", ""},
                {"VtMB", "vampire.exe", ""},
                {"Vampire The Masquerade - Bloodlines", "Vampire.exe", ""}};
    }
    QStringList lutrisTokens() const override { return {"vampire", "bloodlines"}; }
    QString dataSubdir()       const override { return QStringLiteral("."); }
    QString gameRootFromData() const override { return QStringLiteral("."); }
    QStringList gameFolders() const override
    {
        return {"Bin", "Docs", "Vampire", "Unofficial_Patch"};
    }
};

// -- Daggerfall Workshop -----------------------------------------------
//
// The GOG Cut is Daggerfall Unity with the original game data beside it, and
// its mods are single `.dfmod` files - a Unity asset bundle - dropped into
// `DaggerfallUnity_Data/StreamingAssets/Mods`. One fixed folder, whatever the
// download wrapped the file in: the Cyberpunk route with another suffix.
//
// Off GOG's own build manifest for 1782995089, installDirectory "Daggerfall
// Unity" (2026-12-30): DAGGER/, DaggerfallUnity_Data/, MonoBleedingEdge/,
// reshade-shaders/ and screenshots/ at the root, with DaggerfallUnity.exe,
// and StreamingAssets holding Mods/, Quests/, QuestPacks/, Textures/,
// SoundFonts/, Presets/, Fonts/, Tables/, Text/, WorldData/ and the rest.
//
// Which is why looseContentSubdir is StreamingAssets and not the root: the
// other mod shape here is a loose pack, a bare `Textures/` or `Quests/` tree
// the engine reads from there. A mod that already ships the full
// DaggerfallUnity_Data/... path keeps it, since that folder is declared.
//
// The GOG Cut ships ReShade itself - dxgi.dll, ReShade.ini and
// reshade-shaders/ are in the depot - so a preset-only mod works here out of
// the box, and reshade_check will say so.
//
// Not proven: nobody has it installed. GOG-only, no Steam app.
class DaggerfallUnityAdapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("daggerfallunity"); }
    QString displayName() const override { return QStringLiteral("Daggerfall Unity"); }
    QList<GogLayout> gogLayouts() const override
    {
        return {{"Daggerfall Unity", "DaggerfallUnity.exe", ""},
                {"Daggerfall Unity - GOG Cut", "DaggerfallUnity.exe", ""}};
    }
    QStringList lutrisTokens() const override { return {"daggerfall", "unity"}; }
    QString dataSubdir()       const override { return QStringLiteral("."); }
    QString gameRootFromData() const override { return QStringLiteral("."); }
    QString looseArchiveSubdir() const override
    {
        return QStringLiteral("DaggerfallUnity_Data/StreamingAssets/Mods");
    }
    QStringList looseArchiveExts() const override { return {QStringLiteral(".dfmod")}; }
    QString looseContentSubdir() const override
    {
        return QStringLiteral("DaggerfallUnity_Data/StreamingAssets");
    }
    QStringList gameFolders() const override
    {
        return {"DAGGER", "DaggerfallUnity_Data", "MonoBleedingEdge",
                "reshade-shaders", "screenshots"};
    }
};

// -- The games whose mods live in Documents, not in the install --------
//
// Three games, one shape, and it is the shape this app did not have: the
// engine reads its mods out of the user's Documents folder, so the install
// folder - where every other deploy here writes - is the one place a mod
// will certainly not be seen.
//
// Under Proton that means the prefix's emulated Documents, which is also
// where the game itself writes its saves and its settings, so the folder
// exists only once the game has been run. `documentsSubdir` names the path
// inside it and `bethesdaDeployRoot` finds it, trying Steam's compatdata and
// then the prefix Heroic keeps for a GOG copy.
//
// All three are owned here and none is installed, so all three are
// deployProven false. The paths below are Vortex's own game extensions
// (Nexus-Mods/vortex-games, read 2026-12-30) plus each store's record of the
// install folder; what an install has to settle is noted per game.

// Dragon Age: Origins. A mod is a plain drop into the override folder, and
// the game reads every file it finds there - no list, no manifest, nothing
// to generate.
//
// What this does NOT do is .dazip, and that is the whole of the caveat. A
// dazip is a package for BioWare's own installer, which also writes the mod
// into Settings/AddIns.xml; dropped into override it does nothing at all. So
// it is declared as an external installer, the way TSLPatcher is for KOTOR:
// named as what it is rather than placed where it will be ignored.
class DragonAgeOriginsAdapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("dragonage"); }
    QString displayName() const override
    {
        return QStringLiteral("Dragon Age: Origins");
    }
    // Steam sells the Ultimate Edition as 47810; 17450 is the original, which
    // the Ultimate Edition replaced for everyone who had it.
    QString     steamAppId() const override { return QStringLiteral("47810"); }
    SteamLayout steamLayout() const override
    {
        return {"Dragon Age Ultimate Edition", "bin_ship/DAOrigins.exe", "",
                {"bin_ship/daorigins.exe"}};
    }
    QList<GogLayout> gogLayouts() const override
    {
        return {{"Dragon Age Ultimate Edition", "bin_ship/DAOrigins.exe", ""},
                {"Dragon Age Origins", "bin_ship/DAOrigins.exe", ""}};
    }
    QStringList lutrisTokens() const override { return {"dragon", "age"}; }
    // The install is still found and still launched; only the deploy moves.
    QString dataSubdir()       const override { return QStringLiteral("."); }
    // bin_ship/DAOrigins.exe is a folder down, so the install is one back up. The mods go to Documents, but
    // the game root is still the install and everything that checks the
    // program - the exe check, the moved-game follower - reads it.
    QString gameRootFromData() const override { return QStringLiteral(".."); }
    QString documentsSubdir()  const override
    {
        return QStringLiteral("BioWare/Dragon Age/packages/core/override");
    }
    ExternalInstaller externalInstaller() const override
    {
        return {{QStringLiteral(".dazip")}, QStringLiteral("DAModder or DAO-Modmanager"),
                QStringLiteral("https://www.nexusmods.com/dragonage/mods/4890"), {}};
    }
};

// Divinity: Original Sin 2, Definitive Edition. A mod is a .pak dropped into
// a Mods folder in Documents, which is the Cyberpunk route with another
// suffix and another root - so it needs no new mechanism, only the field
// above to point the root somewhere else.
//
// What an install has to settle: the load order. The game keeps one in
// modsettings.lsx beside the Mods folder, and a .pak the file does not name
// is present but not loaded. Vortex's extension does not write it either -
// its users go through the in-game menu - so this does not pretend to.
class DivinityOriginalSin2Adapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("divinityoriginalsin2"); }
    QString displayName() const override
    {
        return QStringLiteral("Divinity: Original Sin 2");
    }
    QString     steamAppId() const override { return QStringLiteral("435150"); }
    SteamLayout steamLayout() const override
    {
        return {"Divinity Original Sin 2", "DefEd/bin/EoCApp.exe", "",
                {"bin/EoCApp.exe"}};
    }
    QList<GogLayout> gogLayouts() const override
    {
        return {{"Divinity Original Sin 2", "DefEd/bin/EoCApp.exe", ""}};
    }
    QStringList lutrisTokens() const override { return {"divinity", "original-sin-2"}; }
    QString dataSubdir()       const override { return QStringLiteral("."); }
    // DefEd/bin/EoCApp.exe is two folders down. The mods go to Documents, but
    // the game root is still the install and everything that checks the
    // program - the exe check, the moved-game follower - reads it.
    QString gameRootFromData() const override { return QStringLiteral("../.."); }
    QString documentsSubdir()  const override
    {
        return QStringLiteral(
            "Larian Studios/Divinity Original Sin 2 Definitive Edition/Mods");
    }
};

// Neverwinter Nights: Enhanced Edition. The one that needed new machinery:
// the game keeps a folder per KIND of file under Documents/Neverwinter
// Nights - hak/, modules/, tlk/, override/ and the rest - and a mod ships
// the files bare, so what decides where a file goes is its suffix.
//
// Hence extensionRoutes. The suffixes have to be disjoint and there can be
// no catch-all (root_routes.cpp says why), so the table below names the
// extensions that have a home of their own and the common override ones one
// by one. Anything not named is left where the mod has it, which overlays
// Documents/Neverwinter Nights at the mod's own path - so a mod that ships
// the full `override/...` tree is placed correctly whatever this table says.
//
// The Diamond edition is a different game that reads its mods from the
// INSTALL folder; this adapter is the Enhanced Edition only.
class NeverwinterNightsEEAdapter : public GameAdapter {
public:
    bool    deployProven() const override { return false; }
    QString id() const override { return QStringLiteral("neverwinter"); }
    QString displayName() const override
    {
        return QStringLiteral("Neverwinter Nights: Enhanced Edition");
    }
    QString     steamAppId() const override { return QStringLiteral("704450"); }
    SteamLayout steamLayout() const override
    {
        return {"Neverwinter Nights", "bin/win32/nwmain.exe", "",
                {"bin/linux-x86_64/nwmain-linux"}};
    }
    QList<GogLayout> gogLayouts() const override
    {
        return {{"Neverwinter Nights Enhanced Edition", "bin/win32/nwmain.exe", ""}};
    }
    QStringList lutrisTokens() const override { return {"neverwinter", "nights"}; }
    QString dataSubdir()       const override { return QStringLiteral("."); }
    // bin/win32/nwmain.exe is two folders down. The mods go to Documents, but
    // the game root is still the install and everything that checks the
    // program - the exe check, the moved-game follower - reads it.
    QString gameRootFromData() const override { return QStringLiteral("../.."); }
    QString documentsSubdir()  const override
    {
        return QStringLiteral("Neverwinter Nights");
    }
    // The engine ships a native Linux build, and that one keeps its documents
    // outside any prefix. Which of the two a copy runs is the user's choice,
    // so this is left empty: the prefix is probed, and a native player points
    // the deploy at the folder themselves. Settled off a real install.
    QStringList gameFolders() const override
    {
        return {"bin", "data", "lang", "ovr", "hak", "modules", "tlk", "override",
                "portraits", "music", "ambient", "database", "movies", "development"};
    }
    QList<QPair<QString, QString>> extensionRoutes() const override
    {
        return {
            // The three with a folder of their own, by what they are.
            {QStringLiteral(".hak"), QStringLiteral("hak")},
            {QStringLiteral(".mod"), QStringLiteral("modules")},
            {QStringLiteral(".tlk"), QStringLiteral("tlk")},
            {QStringLiteral(".bmu"), QStringLiteral("music")},
            // Everything the engine reads loose goes to override/. Named one
            // by one because a catch-all is not possible here, and because
            // naming them is what keeps a mod's readme and its .ini out of a
            // folder the engine would then try to read.
            {QStringLiteral(".2da"), QStringLiteral("override")},
            {QStringLiteral(".tga"), QStringLiteral("override")},
            {QStringLiteral(".dds"), QStringLiteral("override")},
            {QStringLiteral(".txi"), QStringLiteral("override")},
            {QStringLiteral(".mdl"), QStringLiteral("override")},
            {QStringLiteral(".plt"), QStringLiteral("override")},
            {QStringLiteral(".nss"), QStringLiteral("override")},
            {QStringLiteral(".ncs"), QStringLiteral("override")},
            {QStringLiteral(".dlg"), QStringLiteral("override")},
            {QStringLiteral(".set"), QStringLiteral("override")},
            {QStringLiteral(".itp"), QStringLiteral("override")},
            {QStringLiteral(".ssf"), QStringLiteral("override")},
            {QStringLiteral(".wav"), QStringLiteral("override")},
            {QStringLiteral(".utc"), QStringLiteral("override")},
            {QStringLiteral(".uti"), QStringLiteral("override")},
            {QStringLiteral(".utp"), QStringLiteral("override")},
            {QStringLiteral(".utd"), QStringLiteral("override")},
            {QStringLiteral(".ute"), QStringLiteral("override")},
            {QStringLiteral(".utm"), QStringLiteral("override")},
            {QStringLiteral(".uts"), QStringLiteral("override")},
            {QStringLiteral(".utt"), QStringLiteral("override")},
            {QStringLiteral(".utw"), QStringLiteral("override")},
        };
    }
};

// === Nineteen more games, merged from the `more-games` branch (2026-12-24) ===
//
// Its own Sekiro and its two Silent Hills were dropped in the merge: this
// branch already had them, read off the same installs and proven by a real
// deploy, while that branch's Sekiro had no mods/ route at all - Mod Engine
// would have read nothing it placed.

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
    // re2.exe and the rest sit at the install root, so the folder the deploy
    // writes into IS the game root. Left at the default ".." it named the
    // folder above the install - see BepInExUnityAdapter.
    QString gameRootFromData() const override { return QStringLiteral("."); }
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
    // The exe is at the install root for all four of these, so the folder the
    // deploy writes into IS the game root and this has to say so. Left at its
    // default ".." it named the folder ABOVE the install - on the GOG library
    // here, /mnt/nvme_4TB/Jocs itself, with every other game in it - so the
    // exe check looked for StarCrawlers Chimera.exe among the siblings and
    // reported the game missing. Caught by the install probe (2026-12-30).
    QString gameRootFromData() const override { return QStringLiteral("."); }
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
    // Two builds, two depths - GOG's Linux one keeps everything in game/
    // while Steam's sits at the install root - so the deploy root is found by
    // looking for the folder Unity always puts beside the program, exactly as
    // The Witcher 2 is (install_layout::dataDirForExe). Read off the GOG copy
    // here, which has game/starcrawlers_Data (2026-12-30).
    QString     dataMarkerFolder() const override
    {
        return QStringLiteral("starcrawlers_Data");
    }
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
    // The release audit caught this one claiming the opposite. "(experimental)"
    // is the weakest claim this app makes and it is the right one here: no
    // deploy has ever been run against this game, and for the .fbmod every mod
    // for it ships as, one cannot usefully be - see above. Grand Theft Auto V
    // Enhanced, whose engine reads no loose file for the same kind of reason,
    // says the same thing, and so should this.
    bool    deployProven() const override { return false; }
    // Lowercase, like every other id here: an id IS the Nexus section by
    // default and the profile key on disk, and Nexus's is masseffectandromeda.
    // Spelled with a capital E, an incoming nxm:// link for this game would
    // have matched no adapter at all - and an id cannot be changed after a
    // release, because the profile folder is named after it.
    QString id()          const override
    {
        return QStringLiteral("masseffectandromeda");
    }
    QString displayName() const override
    {
        return QStringLiteral("Mass Effect: Andromeda");
    }
    QString steamAppId()  const override { return QStringLiteral("1238000"); }
    QString dataSubdir()  const override { return QStringLiteral("."); }
    // MassEffectAndromeda.exe is at the install root, so the deploy root is
    // the game root; ".." would name the folder above the install.
    QString gameRootFromData() const override { return QStringLiteral("."); }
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
    // The program is two folders down (runtime/media), so the game root is
    // two back up from the folder the deploy writes into. One - the default -
    // would name <install>/runtime and the exe check would then look for
    // runtime/runtime/media/yakuzakiwami_r.exe.
    QString gameRootFromData() const override { return QStringLiteral("../.."); }
    SteamLayout steamLayout() const override {
        return {"Yakuza Kiwami R", "runtime/media/yakuzakiwami_r.exe", ""};
    }
    QStringList lutrisTokens() const override { return {"yakuza", "kiwami"}; }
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
        out->push_back(std::make_unique<KotorAdapter>());
        out->push_back(std::make_unique<Kotor2Adapter>());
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
        out->push_back(std::make_unique<FearAdapter>());
        out->push_back(std::make_unique<FearExtractionPointAdapter>());
        out->push_back(std::make_unique<FearPerseusMandateAdapter>());
        out->push_back(std::make_unique<Fear2Adapter>());
        out->push_back(std::make_unique<Fear3Adapter>());
        out->push_back(std::make_unique<HalfLifeAdapter>());
        out->push_back(std::make_unique<HalfLifeRestoredAdapter>());
        out->push_back(std::make_unique<HalfLife2Adapter>());
        out->push_back(std::make_unique<BlackMesaAdapter>());
        out->push_back(std::make_unique<MortalShellAdapter>());
        out->push_back(std::make_unique<AvowedAdapter>());
        out->push_back(std::make_unique<CronosAdapter>());
        out->push_back(std::make_unique<SilentHill2Adapter>());
        out->push_back(std::make_unique<SilentHillFAdapter>());
        out->push_back(std::make_unique<AtomfallAdapter>());
        out->push_back(std::make_unique<BloodlinesAdapter>());
        out->push_back(std::make_unique<DaggerfallUnityAdapter>());
        out->push_back(std::make_unique<DragonAgeOriginsAdapter>());
        out->push_back(std::make_unique<DivinityOriginalSin2Adapter>());
        out->push_back(std::make_unique<NeverwinterNightsEEAdapter>());
        out->push_back(std::make_unique<EldenRingAdapter>());
        out->push_back(std::make_unique<ResidentEvil2Adapter>());
        out->push_back(std::make_unique<ResidentEvil3Adapter>());
        out->push_back(std::make_unique<ResidentEvil4Adapter>());
        out->push_back(std::make_unique<DevilMayCry5Adapter>());
        out->push_back(std::make_unique<HorizonZeroDawnAdapter>());
        out->push_back(std::make_unique<SubnauticaAdapter>());
        out->push_back(std::make_unique<SubnauticaBelowZeroAdapter>());
        out->push_back(std::make_unique<StarCrawlersAdapter>());
        out->push_back(std::make_unique<StarCrawlersChimeraAdapter>());
        out->push_back(std::make_unique<MassEffectAndromedaAdapter>());
        out->push_back(std::make_unique<YakuzaKiwamiAdapter>());
        out->push_back(std::make_unique<WuchangAdapter>());
        out->push_back(std::make_unique<EnotriaAdapter>());
        out->push_back(std::make_unique<Ghostrunner2Adapter>());
        out->push_back(std::make_unique<HogwartsLegacyAdapter>());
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
