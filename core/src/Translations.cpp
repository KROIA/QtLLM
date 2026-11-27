#include "Translations.h"
#include "TranslationsInternal.h"
#include <QCoreApplication>
#include <QPointer>
#include <QTranslator>

// Resources compiled into a STATIC library are not auto-registered, so they
// are initialised here (as the icons are in ChatDockWidget.cpp). Must live at
// global scope: the generated qInitResources_* symbol is not in namespace QtLLM.
static void qtllmInitTranslationResources()
{
#ifdef QTLLM_HAS_TRANSLATIONS
    static const bool done = []() {
        Q_INIT_RESOURCE(QtLLM_translations);
        return true;
    }();
    Q_UNUSED(done);
#endif
}

namespace QtLLM {

namespace {
    QPointer<QTranslator> s_translator;
    bool s_attempted = false;
}

bool loadTranslations(const QLocale& locale)
{
    QCoreApplication* app = QCoreApplication::instance();
    if (!app)
        return false;
    s_attempted = true;
    qtllmInitTranslationResources();

    if (s_translator) {
        app->removeTranslator(s_translator);
        delete s_translator;
    }

    auto* translator = new QTranslator(app);
    if (!translator->load(locale, QStringLiteral("QtLLM"), QStringLiteral("_"),
                          QStringLiteral(":/QtLLM/translations"))) {
        delete translator;
        return false;
    }
    app->installTranslator(translator);
    s_translator = translator;
    return true;
}

void ensureTranslations()
{
    if (!s_attempted)
        loadTranslations(QLocale());
}

} // namespace QtLLM

// Runs when the QCoreApplication is constructed (right away if it already
// exists), so the library's texts are translated before any of its widgets
// is built.
static void qtllmLoadTranslationsAtStartup()
{
    QtLLM::ensureTranslations();
}
Q_COREAPP_STARTUP_FUNCTION(qtllmLoadTranslationsAtStartup)
