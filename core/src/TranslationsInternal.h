#pragma once

namespace QtLLM {

// Loads the translation for startupLocale() unless that was already tried. The
// startup hook in Translations.cpp does this for the shared library. In a
// static library the linker drops an object file nothing refers to, startup
// hook included, so the library's central classes call this: that keeps
// Translations.cpp linked, and loads the translation if the hook did not.
void ensureTranslations();

} // namespace QtLLM
