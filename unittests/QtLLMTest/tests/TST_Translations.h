#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include <QDialogButtonBox>
#include <QLayout>
#include <QPushButton>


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
    }

private:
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
};

TEST_INSTANTIATE(TST_Translations);
