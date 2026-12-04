#pragma once

// API keys kept in a CredentialStore file instead of the application's
// settings, and the settings dialog filling and saving them through it.

#include "UnitTest.h"
#include "QtLLM.h"
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>

class TST_CredentialStore : public UnitTest::Test
{
    TEST_CLASS(TST_CredentialStore)
public:
    TST_CredentialStore()
        : Test("TST_CredentialStore")
    {
        ADD_TEST(TST_CredentialStore::testRoundtrip);
        ADD_TEST(TST_CredentialStore::testFileHoldsNoPlainKey);
        ADD_TEST(TST_CredentialStore::testEnvironmentWins);
        ADD_TEST(TST_CredentialStore::testDialogUsesStore);
        ADD_TEST(TST_CredentialStore::testDialogLocksEnvironmentKey);
    }

private:
    using Store = QtLLM::CredentialStore;

    // Test keys only; never a real one.
    static QString fakeKey(const char* tag) { return QStringLiteral("sk-test-%1-0123456789").arg(tag); }

    TEST_FUNCTION(testRoundtrip)
    {
        TEST_START;
        QTemporaryDir dir;
        Store store;
        store.setFilePath(dir.filePath("sub/credentials.json"));
        TEST_ASSERT_EQUAL(store.filePath(), dir.filePath("sub/credentials.json"));
        TEST_ASSERT(store.key(Store::Claude).isEmpty());

        TEST_ASSERT(store.setKey(Store::Claude, fakeKey("a")));
        TEST_ASSERT(store.setKey(Store::OpenAICompatible, fakeKey("b")));
        TEST_ASSERT_EQUAL(store.key(Store::Claude), fakeKey("a"));

        Store other;   // a second instance reads the same file
        other.setFilePath(store.filePath());
        TEST_ASSERT_EQUAL(other.key(Store::OpenAICompatible), fakeKey("b"));

        TEST_ASSERT(store.remove(Store::Claude));
        TEST_ASSERT(store.key(Store::Claude).isEmpty());
        TEST_ASSERT_EQUAL(store.key(Store::OpenAICompatible), fakeKey("b"));
        TEST_ASSERT(store.setKey(Store::OpenAICompatible, QString()));   // empty = remove
        TEST_ASSERT(store.key(Store::OpenAICompatible).isEmpty());
    }

    TEST_FUNCTION(testFileHoldsNoPlainKey)
    {
        TEST_START;
        QTemporaryDir dir;
        Store store;
        store.setFilePath(dir.filePath("credentials.json"));
        TEST_ASSERT(store.setKey(Store::Foundry, fakeKey("c")));
        QFile file(store.filePath());
        TEST_ASSERT(file.open(QIODevice::ReadOnly));
        const QByteArray content = file.readAll();
        TEST_ASSERT(content.contains("foundry"));
#ifdef Q_OS_WIN
        TEST_ASSERT_M(!content.contains(fakeKey("c").toUtf8()), "key must be encrypted");
        TEST_ASSERT_M(!content.contains(fakeKey("c").toUtf8().toBase64()), "key must be encrypted");
#else
        TEST_ASSERT(file.permissions() & QFileDevice::ReadOwner);
        TEST_ASSERT(!(file.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
#endif
    }

    TEST_FUNCTION(testEnvironmentWins)
    {
        TEST_START;
        const char* var = "OPENAI_API_KEY";
        TEST_ASSERT_EQUAL(Store::environmentVariable(Store::OpenAICompatible), QString(var));
        const bool hadVar = qEnvironmentVariableIsSet(var);
        const QByteArray previous = qgetenv(var);

        QTemporaryDir dir;
        Store store;
        store.setFilePath(dir.filePath("credentials.json"));
        store.setKey(Store::OpenAICompatible, fakeKey("file"));
        qputenv(var, fakeKey("env").toUtf8());

        TEST_ASSERT(!store.useEnvironment());
        TEST_ASSERT_EQUAL(store.key(Store::OpenAICompatible), fakeKey("file"));   // off by default
        store.setUseEnvironment(true);
        TEST_ASSERT_EQUAL(store.key(Store::OpenAICompatible), fakeKey("env"));
        TEST_ASSERT(store.fromEnvironment(Store::OpenAICompatible));
        TEST_ASSERT(!store.fromEnvironment("unknown-provider"));
        qunsetenv(var);
        TEST_ASSERT(!store.fromEnvironment(Store::OpenAICompatible));
        TEST_ASSERT_EQUAL(store.key(Store::OpenAICompatible), fakeKey("file"));   // falls back to the file

        if (hadVar)
            qputenv(var, previous);
    }

    TEST_FUNCTION(testDialogUsesStore)
    {
        TEST_START;
        using Dialog = QtLLM::SettingsDialog;
        QTemporaryDir dir;
        Store store;
        store.setFilePath(dir.filePath("credentials.json"));
        store.setKey(Store::Claude, fakeKey("stored"));

        Dialog dialog;
        dialog.setCredentialStore(&store);
        TEST_ASSERT_EQUAL(dialog.apiKey(), fakeKey("stored"));   // filled from the store

        dialog.setProvider(Dialog::Provider::OpenAICompatible);
        dialog.setModel("local-model");
        auto* edit = dialog.findChild<QLineEdit*>("qtllm_openAiKey");
        TEST_ASSERT(edit != nullptr);
        edit->setText(fakeKey("typed"));
        TEST_ASSERT(store.key(Store::OpenAICompatible).isEmpty());   // not before Apply

        dialog.findChild<QPushButton*>("qtllm_applyButton")->click();
        TEST_ASSERT_EQUAL(store.key(Store::OpenAICompatible), fakeKey("typed"));
        TEST_ASSERT_EQUAL(store.key(Store::Claude), fakeKey("stored"));
    }

    TEST_FUNCTION(testDialogLocksEnvironmentKey)
    {
        TEST_START;
        using Dialog = QtLLM::SettingsDialog;
        const char* var = "OPENAI_API_KEY";
        const bool hadVar = qEnvironmentVariableIsSet(var);
        const QByteArray previous = qgetenv(var);
        qputenv(var, fakeKey("env").toUtf8());

        QTemporaryDir dir;
        Store store;
        store.setFilePath(dir.filePath("credentials.json"));
        store.setUseEnvironment(true);

        Dialog dialog;
        dialog.setCredentialStore(&store);
        auto* edit = dialog.findChild<QLineEdit*>("qtllm_openAiKey");
        TEST_ASSERT(edit != nullptr);
        TEST_ASSERT(edit->isReadOnly());
        TEST_ASSERT(edit->toolTip().contains(var));
        TEST_ASSERT_EQUAL(dialog.openAiApiKey(), fakeKey("env"));   // still reaches applyTo()
        TEST_ASSERT(!dialog.findChild<QLineEdit*>("qtllm_apiKeyEdit")->isReadOnly());

        dialog.setProvider(Dialog::Provider::OpenAICompatible);
        dialog.setModel("local-model");
        dialog.findChild<QPushButton*>("qtllm_applyButton")->click();
        store.setUseEnvironment(false);
        TEST_ASSERT(store.key(Store::OpenAICompatible).isEmpty());   // not copied into the file

        dialog.setCredentialStore(nullptr);
        TEST_ASSERT(!edit->isReadOnly());

        if (hadVar)
            qputenv(var, previous);
        else
            qunsetenv(var);
    }
};

TEST_INSTANTIATE(TST_CredentialStore);
