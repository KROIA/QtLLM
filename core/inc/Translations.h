#pragma once
#include "QtLLM_base.h"
#include <QLocale>

namespace QtLLM {

// The library's own translations of its UI texts (settings window, agents
// tab, interview, speech bubbles, permission prompts). They are built into
// the library, and when the application starts the library installs the one
// for the system language by itself (QLocale() when the application set a
// default locale before), so an application gets them without doing anything.
// With the environment variable QTLLM_NO_AUTO_TRANSLATIONS set, nothing is
// loaded at start-up; the first settings window or chat dock loads it.
//
// Call this only to switch language later, e.g. after the application changed
// its own language at runtime. It replaces the translator the library
// installed before. A locale with no translation (English among them) leaves
// the library's texts in English. Returns whether a translation was found.
// Needs a QCoreApplication; call it from the GUI thread.
QT_LLM_API bool loadTranslations(const QLocale& locale = QLocale());

// The locale the automatic load uses: QLocale() when the application set a
// default locale of its own, otherwise the system's language, script and
// territory as a plain locale, so no system query for its list of UI
// languages is made (on Windows that loads the WinRT globalization DLLs).
QT_LLM_API QLocale startupLocale();

} // namespace QtLLM
