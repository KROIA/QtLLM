#include "CredentialStore.h"
#include "Dpapi.h"
#include "DataDirectory.h"
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace QtLLM
{
    namespace
    {
        const char kDpapiEntropy[] = "QtLLM.CredentialStore";

        // ponytail: off Windows the key is only base64 in an owner-only file;
        // the OS keychain (libsecret / Keychain) is the upgrade path.
        QString seal(const QString& key)
        {
            const QByteArray sealed = Dpapi::protect(key.toUtf8(), QByteArray(kDpapiEntropy),
                                                     L"QtLLM API key");
            return QString::fromLatin1(sealed.toBase64());
        }

        QString unseal(const QString& blob)
        {
            const QByteArray sealed = QByteArray::fromBase64(blob.toLatin1());
            return QString::fromUtf8(Dpapi::unprotect(sealed, QByteArray(kDpapiEntropy)));
        }

        // false: the file exists but cannot be read as a store. Writing then
        // would drop the keys it may still hold.
        bool readStore(const QString& path, QJsonObject* store)
        {
            QFile file(path);
            if (!file.exists())
                return true;
            if (!file.open(QIODevice::ReadOnly))
                return false;
            const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
            if (!doc.isObject())
                return false;
            *store = doc.object();
            return true;
        }

        bool writeStore(const QString& path, const QJsonObject& store)
        {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly))
                return false;
            file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            file.write(QJsonDocument(store).toJson(QJsonDocument::Indented));
            return file.commit();
        }
    }

    CredentialStore::CredentialStore()
        : m_filePath(dataDirectory() + QStringLiteral("/credentials.json"))
    {
    }

    void CredentialStore::setFilePath(const QString& path)
    {
        m_filePath = path;
    }

    QString CredentialStore::filePath() const
    {
        return m_filePath;
    }

    bool CredentialStore::setKey(const QString& provider, const QString& key)
    {
        if (key.isEmpty())
            return remove(provider);
        QJsonObject store;
        if (!readStore(m_filePath, &store)) {
            qWarning() << "CredentialStore: cannot read" << m_filePath << "- not overwritten";
            return false;
        }
        // DPAPI blobs differ on every call, so compare the plain keys.
        if (unseal(store.value(provider).toString()) == key)
            return true;
        const QString blob = seal(key);
        if (blob.isEmpty()) {
            qWarning() << "CredentialStore: could not encrypt the key; not saved";
            return false;
        }
        store[provider] = blob;
        if (!writeStore(m_filePath, store)) {
            qWarning() << "CredentialStore: cannot write" << m_filePath;
            return false;
        }
        return true;
    }

    QString CredentialStore::key(const QString& provider) const
    {
        if (fromEnvironment(provider))
            return qEnvironmentVariable(environmentVariable(provider).toLatin1().constData());
        QJsonObject store;
        readStore(m_filePath, &store);
        const QString blob = store.value(provider).toString();
        return blob.isEmpty() ? QString() : unseal(blob);
    }

    bool CredentialStore::remove(const QString& provider)
    {
        QJsonObject store;
        if (!readStore(m_filePath, &store))
            return false;
        if (!store.contains(provider))
            return true;
        store.remove(provider);
        return writeStore(m_filePath, store);
    }

    void CredentialStore::setUseEnvironment(bool use)
    {
        m_useEnvironment = use;
    }

    bool CredentialStore::useEnvironment() const
    {
        return m_useEnvironment;
    }

    bool CredentialStore::fromEnvironment(const QString& provider) const
    {
        const QString var = environmentVariable(provider);
        return m_useEnvironment && !var.isEmpty()
            && !qEnvironmentVariable(var.toLatin1().constData()).isEmpty();
    }

    QString CredentialStore::environmentVariable(const QString& provider)
    {
        if (provider == QLatin1String(Claude))
            return QStringLiteral("ANTHROPIC_API_KEY");
        if (provider == QLatin1String(Foundry))
            return QStringLiteral("ANTHROPIC_FOUNDRY_API_KEY");
        if (provider == QLatin1String(OpenAICompatible))
            return QStringLiteral("OPENAI_API_KEY");
        return {};
    }
}
