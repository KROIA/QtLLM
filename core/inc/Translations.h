#pragma once
#include "QtLLM_base.h"
#include <QLocale>

namespace QtLLM {

// The library's own translations of its UI texts (settings window, agents
// tab, interview, speech bubbles, permission prompts). They are built into
// the library, and when the application starts the library installs the one
// for QLocale() by itself, so an application gets them without doing anything.
//
// Call this only to switch language later, e.g. after the application changed
// its own language at runtime. It replaces the translator the library
// installed before. A locale with no translation (English among them) leaves
// the library's texts in English. Returns whether a translation was found.
// Needs a QCoreApplication; call it from the GUI thread.
QT_LLM_API bool loadTranslations(const QLocale& locale = QLocale());

} // namespace QtLLM
