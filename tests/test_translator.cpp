// The shipped translations, read the way the running app reads them.
//
// scripts/check_translation_parity.py already compares every <lang>.ini
// against english.ini key for key and placeholder for placeholder, which is
// the gate that keeps a translation complete. What it cannot check is the
// other half: that Translator finds those files at all, loads the one it was
// asked for, and falls back per key rather than per file.
//
// The fallback is the part worth pinning. It is what makes a missing key show
// in English instead of showing its own name - and it is also why a
// half-translated file is worse than none, since the result is two languages
// in one menu. The parity gate exists because of this behaviour, so the
// behaviour belongs in a test beside it.

#include "translator.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStringList>

#include <iostream>

#include "test_harness.h"

namespace {

// Every <lang>.ini shipped beside english.ini, as Translator::available()
// reports them.
QStringList shipped()
{
    QStringList out = Translator::available();
    out.removeAll(QStringLiteral("english"));
    return out;
}

void testEnglishIsAlwaysThere()
{
    std::cout << "\n[english.ini is found and read]\n";
    Translator::init(QStringLiteral("english"));
    check("the language is english", Translator::currentLanguage() == "english",
          Translator::currentLanguage());
    // A key every build has, and whose value is not the key.
    const QString title = T("window_title");
    check("a key resolves to something other than its own name",
          title == QStringLiteral("Nerevarine Organizer"), title);
    check("available() lists english", Translator::available().contains("english"),
          Translator::available().join(QLatin1Char(',')));
    // The one thing T() must never do quietly: a key nobody declared comes
    // back AS the key, which is how a typo is spotted on screen.
    check("an unknown key comes back as itself, so a typo is visible",
          T("no_such_key_anywhere") == QStringLiteral("no_such_key_anywhere"));
}

void testEachShippedLanguageLoads()
{
    const QStringList langs = shipped();
    std::cout << "\n[each shipped translation loads: " << langs.size()
              << " beside english]\n";
    if (langs.isEmpty()) {
        std::cout << "  (none shipped yet - english only)\n";
        return;
    }
    for (const QString &lang : langs) {
        Translator::init(lang);
        check(qPrintable(QStringLiteral("%1 is the language in force").arg(lang)),
              Translator::currentLanguage() == lang, Translator::currentLanguage());
        // Not a key name, and not the English text either: this is the check
        // that the file was actually read rather than silently fallen back.
        const QString deploy = T("toolbar_deploy");
        check(qPrintable(QStringLiteral("%1 translates a toolbar label").arg(lang)),
              deploy != QStringLiteral("toolbar_deploy")
                  && deploy != QStringLiteral("▼ Deploy mods"),
              deploy);
        check(qPrintable(QStringLiteral("%1 has a native name to show in the menu")
                             .arg(lang)),
              Translator::nativeName(lang) != lang, Translator::nativeName(lang));
        // Placeholders survive the round trip through the parser, which is
        // what QString::arg() needs to put anything in at all.
        check(qPrintable(QStringLiteral("%1 keeps a placeholder").arg(lang)),
              T("status_mod_count").contains(QStringLiteral("%1")),
              T("status_mod_count"));
    }
}

void testFallbackIsPerKeyNotPerFile()
{
    std::cout << "\n[a language this app does not ship falls back to English]\n";
    Translator::init(QStringLiteral("klingon"));
    // Not "it threw" and not "it showed key names": an unknown language is
    // English, in full.
    check("an unknown language reads as english",
          Translator::currentLanguage() == QStringLiteral("english"),
          Translator::currentLanguage());
    check("and its text is the English text",
          T("window_title") == QStringLiteral("Nerevarine Organizer"));

    // The real fallback: a file that is there but incomplete. Written beside
    // the shipped ones, loaded, and taken away again - the parity gate
    // refuses to ship such a file, and this is what it is protecting against.
    const QString dir = QCoreApplication::applicationDirPath()
                        + QStringLiteral("/../translations");
    const QString probe = dir + QStringLiteral("/klingon.ini");
    if (!QFile::exists(dir + QStringLiteral("/english.ini"))) {
        std::cout << "  (no translations dir beside the test binary)\n";
        return;
    }
    QFile f(probe);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        std::cout << "  (could not write a probe translation)\n";
        return;
    }
    f.write("[General]\nwindow_title=tlhIngan\n");
    f.close();

    Translator::init(QStringLiteral("klingon"));
    check("the one key it has comes from it",
          T("window_title") == QStringLiteral("tlhIngan"), T("window_title"));
    check("and every key it lacks comes from English, not as a key name",
          T("toolbar_deploy") == QStringLiteral("▼ Deploy mods"), T("toolbar_deploy"));
    QFile::remove(probe);
    Translator::init(QStringLiteral("english"));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    std::cout << "=== translator tests ===\n";
    testEnglishIsAlwaysThere();
    testEachShippedLanguageLoads();
    testFallbackIsPerKeyNotPerFile();

    std::cout << "\n" << s_passed << " passed, " << s_failed << " failed\n";
    return s_failed == 0 ? 0 : 1;
}
