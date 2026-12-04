#pragma once
#include "QtLLM_base.h"
#include <QString>

namespace QtLLM {

// Folder everything QtLLM writes on its own goes into: the pricing cache
// (litellm_pricing.json), the default usage history (usage_history.jsonl) and
// the Claude Code working directory (claude-code/), plus the default file of a
// CredentialStore (credentials.json). Empty = the default,
// QStandardPaths::GenericDataLocation + "/QtLLM", shared by all QtLLM apps of
// the user. Paths are resolved when used, so set it before creating Clients:
// a UsageHistory keeps the file it opened at construction, a CredentialStore
// fixes its path when constructed. The folder is
// created when something is written. Call from the GUI thread.
QT_LLM_API void setDataDirectory(const QString& path);

// The folder in use: the one set, or the default.
QT_LLM_API QString dataDirectory();

} // namespace QtLLM
