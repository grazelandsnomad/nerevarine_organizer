#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QIcon>
#include <QLocale>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSettings>
#include <QTimer>
#include <QStringList>

#include <memory>
#include <QByteArray>

#include "nxmurl.h"
#include "logging.h"
#include "mainwindow.h"
#include "settings.h"
#include "settings_migrations.h"
#include "theme.h"
#include "translator.h"
#include "qt_strings.h"
#include "standard_buttons.h"

// The app version is injected by CMake from project(... VERSION) in
// CMakeLists.txt, so there's a single place to bump it for a release. This
// fallback only kicks in for a build that compiled main.cpp without that
// define; the obviously-fake value makes such a build easy to spot.
#ifndef NR_APP_VERSION
#define NR_APP_VERSION "0.0-dev"
#endif

// -- QSettings adapter for settings::Store ---
//
// Lives here (rather than in a dedicated .cpp) because it's a three-line
// forward to QSettings and pulling QSettings into the pure migrations
// library would break its "no Qt Widgets / no real I/O" testability.
namespace {

class QSettingsStore final : public settings::Store {
public:
    QVariant value(const QString &k, const QVariant &def = {}) const override
    { return m_s.value(k, def); }
    void setValue(const QString &k, const QVariant &v) override
    { m_s.setValue(k, v); }
    void remove(const QString &k) override { m_s.remove(k); }
    bool contains(const QString &k) const override { return m_s.contains(k); }
    QStringList allKeys() const override { return m_s.allKeys(); }
private:
    mutable QSettings m_s;
};

} // namespace

static const char *SERVER_NAME = "nerevarine_organizer_instance";

// Map ISO 639-1 two-letter codes to our language file names
static QString detectLanguage()
{
    static const QMap<QString, QString> codeToLang = {
        {"ar", "arabic"},
        {"ca", "catalan"},
        {"de", "german"},
        {"el", "greek"},
        {"en", "english"},
        {"es", "spanish"},
        {"fr", "french"},
        {"it", "italian"},
        {"ja", "japanese"},
        {"zh", "chinese_simplified"},
    };
    QString code = QLocale::system().name().left(2).toLower();
    return codeToLang.value(code, "english");
}

int main(int argc, char *argv[])
{
    // Apply saved UI scale factor before QApplication is constructed so that
    // Qt picks up QT_SCALE_FACTOR at startup (it cannot be changed at runtime).
    {
        QString home = QString::fromLocal8Bit(qgetenv("HOME"));
        QSettings preScale(home + "/.config/nerevarine/Nerevarine Organizer.conf",
                           QSettings::IniFormat);
        double scale = preScale.value("ui/scale_factor", 1.0).toDouble();
        if (scale > 0.0 && qAbs(scale - 1.0) > 0.01)
            qputenv("QT_SCALE_FACTOR", QByteArray::number(scale, 'f', 2));
    }

    QApplication app(argc, argv);
    app.setApplicationName("Nerevarine Organizer");
    app.setApplicationVersion(QStringLiteral(NR_APP_VERSION));
    app.setOrganizationName("nerevarine");

    // Install logging + crash handlers as early as possible after QApplication.
    logging::initialize(app.applicationVersion());

    // -- AppImage env-leak health probe ---
    //
    // Memory log notes recurring "QIBusPlatformInputContext: invalid
    // portal bus" failures when LOOT or openmw-launcher inherit our
    // bundled Qt env (LD_LIBRARY_PATH / QT_PLUGIN_PATH pointing into
    // our squashfs).  childProcessEnvironment() restores _ORIG values
    // before launching foreign Qt apps, but if linuxdeploy didn't
    // capture _ORIG (e.g. an env var that wasn't set on the host) the
    // squashfs path leaks.  Probe at startup and warn so a regression
    // here surfaces in log.txt of the very first session.
    if (!qEnvironmentVariableIsEmpty("APPIMAGE")) {
        const QString appDir = qEnvironmentVariable("APPDIR");
        if (!appDir.isEmpty()) {
            static const QStringList kProbeVars = {
                "LD_LIBRARY_PATH", "QT_PLUGIN_PATH",
                "QT_QPA_PLATFORM_PLUGIN_PATH",
                "QML2_IMPORT_PATH", "QML_IMPORT_PATH",
                "QTWEBENGINEPROCESS_PATH",
                "PYTHONHOME", "PYTHONPATH", "PERLLIB",
                "GTK_PATH", "GTK_DATA_PREFIX", "GTK_EXE_PREFIX",
                "GTK_IM_MODULE_FILE",
                "GDK_PIXBUF_MODULE_FILE", "GDK_PIXBUF_MODULEDIR",
                "GST_PLUGIN_SYSTEM_PATH", "GST_PLUGIN_SYSTEM_PATH_1_0",
                "FONTCONFIG_FILE", "FONTCONFIG_PATH",
                "XDG_DATA_DIRS",
            };
            int leaks = 0;
            for (const QString &v : kProbeVars) {
                const QString live = qEnvironmentVariable(v.toLatin1().constData());
                if (live.isEmpty()) continue;
                if (!live.contains(appDir)) continue;
                // Live value points into our squashfs and there's no
                // _ORIG fallback - childProcessEnvironment() will
                // remove this var entirely from any child env, but a
                // future pinned variable would silently leak.  Warn
                // once per offender.
                const bool hasOrig = !qEnvironmentVariable(
                    (v + "_ORIG").toLatin1().constData()).isEmpty();
                qCWarning(logging::lcApp).nospace()
                    << "AppImage env probe: " << v
                    << " contains APPDIR (" << appDir << ")"
                    << (hasOrig ? " - _ORIG fallback present"
                                : " - NO _ORIG fallback (child Qt apps may break)");
                ++leaks;
            }
            // LD_PRELOAD is special-cased below in childProcessEnvironment;
            // mirror the same APPDIR probe here so a future
            // build-appimage.sh that adds an unguarded preload entry
            // surfaces in the log.
            const QString preload = qEnvironmentVariable("LD_PRELOAD");
            if (!preload.isEmpty()) {
                for (const QString &p : preload.split(':', Qt::SkipEmptyParts)) {
                    if (p.startsWith(appDir + '/')) {
                        qCWarning(logging::lcApp).nospace()
                            << "AppImage env probe: LD_PRELOAD has APPDIR entry "
                            << p << " - children must scrub via childProcessEnvironment()";
                        ++leaks;
                        break;
                    }
                }
            }
            if (leaks == 0)
                qCInfo(logging::lcApp, "AppImage env probe: clean");
        }
    }

    app.setWindowIcon(QIcon(":/assets/icons/cystal_full_0.png"));
    app.setDesktopFileName("nerevarine_organizer");

    // Register a bundled emoji font when present so AppImage builds can
    // render colour glyphs on hosts without NotoColorEmoji. It only helps
    // where fontconfig lists few fonts: Qt before 6.9 has no emoji handling
    // and walks at most 255 fallback families (QFontEngineMulti::stringToCMap),
    // so on a host with hundreds of families the emoji font is never reached
    // and a non-BMP emoji draws as a box (the AppImage ships Qt 6.4). That is
    // why toolbar symbols (◆ ⊘ ☘ ☽ ☀ etc.) must stay BMP characters,
    // which DejaVu Sans / Noto Sans Symbols cover on the first fallback step.
    {
        const QString appDir = QCoreApplication::applicationDirPath();
        for (const QString &rel : {QStringLiteral("/../share/fonts/NotoColorEmoji.ttf"),
                                   QStringLiteral("/fonts/NotoColorEmoji.ttf")}) {
            const QString p = appDir + rel;
            if (QFile::exists(p)) {
                QFontDatabase::addApplicationFont(p);
                break;
            }
        }
    }

    // Run any pending settings migrations BEFORE the first read of any
    // app-owned QSettings key, so renames/removes applied by a migration
    // take effect on this very launch instead of one launch later.
    {
        QSettingsStore store;
        const auto migResult = settings::applyMigrations(
            store, settings::builtinMigrations(), settings::kCurrentVersion);
        if (migResult.storeVersionBefore != migResult.storeVersionAfter) {
            qCInfo(logging::lcApp,
                   "settings migration: v%d -> v%d (%lld step(s))",
                   migResult.storeVersionBefore,
                   migResult.storeVersionAfter,
                   static_cast<long long>(migResult.appliedDescriptions.size()));
            for (const QString &desc : migResult.appliedDescriptions)
                qCInfo(logging::lcApp) << "  applied:" << desc;
        }
    }

    // Load language - saved preference, or auto-detect from system locale
    QString lang = Settings::uiLanguage().trimmed().toLower();
    if (lang.isEmpty()) {
        lang = detectLanguage();
        // Don't save yet - let the user confirm/change it if they want
    }
    Translator::init(lang);
    // Qt's own dialog strings (a wizard's Next / Finish, a prompt's Yes / No)
    // in the language the translator settled on - the desktop installs them
    // for the system locale, which put Catalan buttons on the English wizard.
    qCInfo(logging::lcApp) << qt_strings::install(app, Translator::currentLanguage());
    // The prompts' OK / Yes / No too: Qt takes those from the platform theme,
    // and KDE's answers in the desktop's language whatever the translators say.
    standard_buttons::install(app);

    // Mirror the UI for right-to-left languages (e.g. Arabic)
    app.setLayoutDirection(Translator::isRtl() ? Qt::RightToLeft : Qt::LeftToRight);

    // Capture the native (light) style + palette, then apply the saved theme
    // before the main window is built so there's no light-to-dark flash.
    theme::captureDefault();
    theme::applyTheme(Settings::uiDarkMode());

    // Collect any nxm:// URL passed as argument (from protocol handler).
    //
    // Both schemes, because we register both: checkNxmHandlerRegistration
    // writes an nxms.protocol and puts x-scheme-handler/nxms in the desktop
    // file, and parseNxmUrl accepts it - but this matcher only ever tested
    // "nxm://", so a real nxms:// link was dropped here without a word and
    // the app just opened a window.
    QStringList rawArgs;
    rawArgs.reserve(argc);
    for (int i = 0; i < argc; ++i)
        rawArgs << QString::fromLocal8Bit(argv[i]);
    const QString nxmUrl = nxmUrlFromArgs(rawArgs);

    // Try to connect to an already-running instance
    {
        QLocalSocket socket;
        socket.connectToServer(SERVER_NAME);
        if (socket.waitForConnected(500)) {
            if (!nxmUrl.isEmpty()) {
                socket.write(nxmUrl.toUtf8());
                socket.waitForBytesWritten(2000);
            }
            socket.disconnectFromServer();
            return 0;
        }
    }

    // We are the first instance - become the server
    QLocalServer::removeServer(SERVER_NAME);
    QLocalServer server;
    server.listen(SERVER_NAME);

    MainWindow window;
    window.show();

    QObject::connect(&server, &QLocalServer::newConnection, [&server, &window]() {
        QLocalSocket *conn = server.nextPendingConnection();
        if (!conn) return;

        // Accumulate, and deliver only once the sender has finished talking.
        //
        // This used to treat the FIRST readyRead as the whole message. A URL
        // split across two reads lost its tail, and that failure is invisible:
        // the path (/mods/N/files/M) comes before the query, so a truncated
        // nxm:// URL still parses - just without `expires`. An unsigned
        // request is then sent to the Premium-only endpoint, which refuses it,
        // and the user is told they need Nexus Premium for a link they got by
        // clicking "Mod Manager Download". Nothing in between says otherwise.
        struct Pending { QByteArray buf; bool done = false; };
        auto state = std::make_shared<Pending>();

        QObject::connect(conn, &QLocalSocket::readyRead, conn, [conn, state]() {
            state->buf.append(conn->readAll());
        });

        auto deliver = [conn, state, &window]() {
            if (state->done) return;          // disconnect + timeout can race
            state->done = true;
            state->buf.append(conn->readAll());
            const QString url = QString::fromUtf8(state->buf).trimmed();
            if (!url.isEmpty())
                window.handleNxmUrl(url);
            conn->deleteLater();
        };
        QObject::connect(conn, &QLocalSocket::disconnected, conn, deliver);

        // A sender that dies without closing cleanly would otherwise hold the
        // connection, and the link, forever.
        QTimer::singleShot(5000, conn, [conn, state, deliver]() {
            if (state->done) return;
            deliver();
        });
    });

    if (!nxmUrl.isEmpty()) {
        const QString urlCopy = nxmUrl;
        QTimer::singleShot(0, &window, [&window, urlCopy]() {
            window.handleNxmUrl(urlCopy);
        });
    }

    return app.exec();
}
