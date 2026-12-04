#pragma once
#include "QtLLM_base.h"
#include <QString>

namespace QtLLM
{
    // Keeps API keys out of the application's settings: one JSON file of
    // provider id -> key, each key sealed with DPAPI for the current Windows
    // user. On other systems the file is plain and readable by its owner only.
    // The file is read and written on every call; nothing is cached.
    // Not thread-safe: use one store from one thread.
    class QT_LLM_API CredentialStore
    {
    public:
        // Provider ids used by SettingsDialog. Any other id works too, it
        // just has no environment variable.
        static constexpr const char* Claude           = "claude";             // ANTHROPIC_API_KEY
        static constexpr const char* Foundry          = "foundry";            // ANTHROPIC_FOUNDRY_API_KEY
        static constexpr const char* OpenAICompatible = "openai-compatible";  // OPENAI_API_KEY

        // Default file: dataDirectory() + "/credentials.json", fixed when the
        // store is constructed: set the data directory first.
        CredentialStore();

        void setFilePath(const QString& path);
        QString filePath() const;

        // An empty key removes the entry. Returns false when the file could
        // not be written (or the key not sealed).
        bool setKey(const QString& provider, const QString& key);
        // Empty when there is none. With setUseEnvironment(true) a set
        // environment variable wins over the file.
        QString key(const QString& provider) const;
        bool remove(const QString& provider);

        // Off by default.
        void setUseEnvironment(bool use);
        bool useEnvironment() const;
        // Whether key() currently returns the environment variable's value
        // (environment on and the variable set and not empty).
        bool fromEnvironment(const QString& provider) const;

        // Name of the environment variable read for a provider, empty if none.
        static QString environmentVariable(const QString& provider);

    private:
        QString m_filePath;
        bool    m_useEnvironment = false;
    };
}
