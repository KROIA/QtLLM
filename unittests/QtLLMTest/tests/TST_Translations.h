#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include <QDialogButtonBox>
#include <QLayout>
#include <QPushButton>
#include <QComboBox>
#include <QLabel>
#include <QTabWidget>
#include <QTextEdit>


// The library's built-in translations: loadTranslations() switches every text
// of the library, and the settings window's buttons keep their order and one
// language. main() pins the run to English; each test puts English back.
class TST_Translations : public UnitTest::Test
{
    TEST_CLASS(TST_Translations)
public:
    TST_Translations()
        : Test("TST_Translations")
    {
        ADD_TEST(TST_Translations::testGermanIsBuiltIn);
        ADD_TEST(TST_Translations::testUnknownLocaleFallsBackToEnglish);
        ADD_TEST(TST_Translations::testSettingsButtonsOrderAndLanguage);
        ADD_TEST(TST_Translations::testSettingsTextsAreTranslated);
        ADD_TEST(TST_Translations::testChatDockTextsAreTranslated);
        ADD_TEST(TST_Translations::testStartupLocale);
        ADD_TEST(TST_Translations::testToolDisplayTitle);
    }

private:
    // GH #23: the start-up locale is the system's language as a plain
    // locale, or the application's default when it set one.
    TEST_FUNCTION(testStartupLocale)
    {
        TEST_START;
        const QLocale system = QLocale::system();
        const QLocale plain = QtLLM::startupLocale();
        TEST_COMPARE(plain.language(), system.language());
        TEST_COMPARE(plain.script(), system.script());
        TEST_COMPARE(plain.name(), system.name());

        const QLocale before;
        QLocale::setDefault(QLocale(QLocale::French, QLocale::France));
        TEST_COMPARE(QtLLM::startupLocale().language(), QLocale::French);
        QLocale::setDefault(before);
    }

    // GH #25: a tool's display title follows the language; titles of the
    // application (no translation) come back unchanged.
    TEST_FUNCTION(testToolDisplayTitle)
    {
        TEST_START;
        QtLLM::Tool run = QtLLM::Tool().setTitle(QT_TRANSLATE_NOOP("QtLLM::Tool", "Run script"));
        QtLLM::Tool own = QtLLM::Tool().setTitle("Create circle");
        TEST_COMPARE(run.displayTitle(), QString("Run script"));
        TEST_ASSERT(QtLLM::loadTranslations(QLocale(QLocale::German)));
        TEST_COMPARE(run.displayTitle(), QString("Skript ausführen"));
        TEST_COMPARE(run.title(), QString("Run script"));
        TEST_COMPARE(own.displayTitle(), QString("Create circle"));
        QtLLM::loadTranslations(QLocale(QLocale::English));
        TEST_COMPARE(run.displayTitle(), QString("Run script"));
    }

    // The visible texts of the settings window's buttons, left to right.
    static QStringList buttonTexts(QtLLM::SettingsDialog& dlg)
    {
        QStringList texts;
        auto* box = dlg.findChild<QDialogButtonBox*>();
        if (!box || !box->layout())
            return texts;
        for (int i = 0; i < box->layout()->count(); ++i)
            if (auto* button = qobject_cast<QPushButton*>(box->layout()->itemAt(i)->widget()))
                texts << button->text();
        return texts;
    }

    TEST_FUNCTION(testGermanIsBuiltIn)
    {
        TEST_START;
        TEST_ASSERT(QtLLM::loadTranslations(QLocale(QLocale::German, QLocale::Germany)));
        TEST_COMPARE(QtLLM::SettingsDialog::tr("Apply and close"), QString("Anwenden und schließen"));
        // de_CH has no file of its own and falls back to de.
        TEST_ASSERT(QtLLM::loadTranslations(QLocale(QLocale::German, QLocale::Switzerland)));
        TEST_COMPARE(QtLLM::SettingsDialog::tr("Cancel"), QString("Abbrechen"));
        QtLLM::loadTranslations(QLocale(QLocale::English));
    }

    TEST_FUNCTION(testUnknownLocaleFallsBackToEnglish)
    {
        TEST_START;
        TEST_ASSERT(QtLLM::loadTranslations(QLocale(QLocale::German)));
        // No translation for English: the German one is removed, not kept.
        TEST_ASSERT(!QtLLM::loadTranslations(QLocale(QLocale::English)));
        TEST_COMPARE(QtLLM::SettingsDialog::tr("Apply and close"), QString("Apply and close"));
    }

    TEST_FUNCTION(testSettingsButtonsOrderAndLanguage)
    {
        TEST_START;
        {
            QtLLM::SettingsDialog dlg;
            TEST_COMPARE(buttonTexts(dlg), (QStringList{"Apply", "Apply and close", "Cancel"}));
        }
        QtLLM::loadTranslations(QLocale(QLocale::German));
        {
            QtLLM::SettingsDialog dlg;
            TEST_COMPARE(buttonTexts(dlg), (QStringList{"Anwenden", "Anwenden und schließen", "Abbrechen"}));
        }
        QtLLM::loadTranslations(QLocale(QLocale::English));
    }

    static bool hasLabel(QWidget* parent, const QString& text)
    {
        for (QLabel* label : parent->findChildren<QLabel*>())
            if (label->text() == text)
                return true;
        return false;
    }

    // Field labels, provider names, tabs and the model button follow the language.
    TEST_FUNCTION(testSettingsTextsAreTranslated)
    {
        TEST_START;
        QtLLM::loadTranslations(QLocale(QLocale::German));
        {
            QtLLM::SettingsDialog dlg;
            TEST_COMPARE(dlg.windowTitle(), QString("LLM-Einstellungen"));
            TEST_COMPARE(dlg.findChild<QComboBox*>("qtllm_providerCombo")->itemText(0),
                         QString("Claude (Anthropic-API-Schlüssel)"));
            TEST_ASSERT(hasLabel(&dlg, "API-Schlüssel:"));
            TEST_ASSERT(hasLabel(&dlg, "Server-URL:"));
            TEST_ASSERT(hasLabel(&dlg, "Schriftgröße:"));
            TEST_COMPARE(dlg.findChild<QPushButton*>("qtllm_detectModelsButton")->text(), QString("Modelle laden"));
            TEST_COMPARE(dlg.findChild<QTabWidget*>("qtllm_settingsTabs")->tabText(0), QString("Einstellungen"));
        }
        QtLLM::loadTranslations(QLocale(QLocale::English));
        {
            // Provider names are translated when shown, so English comes back.
            QtLLM::SettingsDialog dlg;
            TEST_COMPARE(dlg.findChild<QComboBox*>("qtllm_providerCombo")->itemText(0),
                         QString("Claude (Anthropic API key)"));
            TEST_ASSERT(hasLabel(&dlg, "API Key:"));
        }
    }

    TEST_FUNCTION(testChatDockTextsAreTranslated)
    {
        TEST_START;
        QtLLM::loadTranslations(QLocale(QLocale::German));
        {
            QtLLM::ChatDockWidget dock;
            TEST_COMPARE(dock.findChild<QPushButton*>("qtllm_sendButton")->text(), QString("Senden"));
            TEST_ASSERT(dock.findChild<QTextEdit*>("qtllm_chatInput")->placeholderText().startsWith("Nachricht eingeben"));
            dock.findChild<QPushButton*>("qtllm_clearButton")->click();   // no client: only the marker
            TEST_ASSERT(hasLabel(&dock, "Kontext geleert"));
        }
        QtLLM::loadTranslations(QLocale(QLocale::English));
        {
            QtLLM::ChatDockWidget dock;
            dock.findChild<QPushButton*>("qtllm_clearButton")->click();
            TEST_ASSERT(hasLabel(&dock, "Context cleared"));
        }
    }
};

TEST_INSTANTIATE(TST_Translations);
