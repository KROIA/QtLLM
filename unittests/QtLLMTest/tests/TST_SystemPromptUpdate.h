#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include "ClaudeCodeProtocol.h"
#include "FakeApi.h"
#include "FakeOllama.h"
#include "FakeOpenAi.h"
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimer>
#include <functional>

// A system prompt changed mid-conversation (QL-18): `system` stays as the
// conversation opened, the next user message carries the new prompt, so the
// request prefix (tools, system, earlier messages) stays byte-identical.
class TST_SystemPromptUpdate : public UnitTest::Test
{
    TEST_CLASS(TST_SystemPromptUpdate)
public:
    TST_SystemPromptUpdate()
        : Test("TST_SystemPromptUpdate")
    {
        ADD_TEST(TST_SystemPromptUpdate::testClaudeUpdateKeepsPrefix);
        ADD_TEST(TST_SystemPromptUpdate::testNoDuplicateUpdate);
        ADD_TEST(TST_SystemPromptUpdate::testChangeBack);
        ADD_TEST(TST_SystemPromptUpdate::testCancelKeepsPendingUpdate);
        ADD_TEST(TST_SystemPromptUpdate::testCancelKeepsUpdateInKeptTurn);
        ADD_TEST(TST_SystemPromptUpdate::testCompactionResendsUpdate);
        ADD_TEST(TST_SystemPromptUpdate::testClearConversationFoldsBack);
        ADD_TEST(TST_SystemPromptUpdate::testNewClientAndGetter);
        ADD_TEST(TST_SystemPromptUpdate::testClearFoldsBackOllamaOpenAi);
        ADD_TEST(TST_SystemPromptUpdate::testHistoryViewHidesUpdate);
        ADD_TEST(TST_SystemPromptUpdate::testOllamaUpdatePrefixesContent);
        ADD_TEST(TST_SystemPromptUpdate::testOpenAiUpdatePrefixesContent);
        ADD_TEST(TST_SystemPromptUpdate::testClaudeCodeRewritesPromptFile);
        ADD_TEST(TST_SystemPromptUpdate::testContextCountsWirePrompt);
        ADD_TEST(TST_SystemPromptUpdate::testUserTextLikeAnUpdateIsEscaped);
    }

private:

    static QString update(const QString& prompt)
    {
        return QtLLM::ProtocolBase::systemPromptUpdateText(prompt);
    }

    static QJsonObject json(const QByteArray& bytes)
    {
        return QJsonDocument::fromJson(bytes).object();
    }

    static QByteArray compact(const QJsonValue& value)
    {
        return value.isArray() ? QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact)
                               : QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact);
    }

    static int countUpdates(const QByteArray& bytes)
    {
        return bytes.count("<system-prompt-update>");
    }

    static bool spinUntil(const std::function<bool()>& condition, int timeoutMs = 5000)
    {
        QEventLoop loop;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, [&]() {
            if (condition())
                loop.quit();
        });
        poll.start(10);
        QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
        if (!condition())
            loop.exec();
        return condition();
    }

    // Sends one prompt and spins until the answer (or 5 s pass).
    static QString runTurn(QtLLM::Client& client, const QString& prompt)
    {
        QString response;
        bool    done = false;
        auto c1 = QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& text) {
            response = text;
            done = true;
        });
        auto c2 = QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString&) {
            done = true;
        });
        client.sendPrompt(prompt);
        spinUntil([&]() { return done; });
        QObject::disconnect(c1);
        QObject::disconnect(c2);
        return response;
    }

    static QString ask(QtLLM::ProtocolBase& protocol, const QString& prompt)
    {
        QString response;
        bool    done = false;
        auto c1 = QObject::connect(&protocol, &QtLLM::ProtocolBase::responseReady, [&](const QString& text) {
            response = text;
            done = true;
        });
        auto c2 = QObject::connect(&protocol, &QtLLM::ProtocolBase::errorOccurred, [&](const QString&) {
            done = true;
        });
        protocol.beginTurn(prompt);
        spinUntil([&]() { return done; });
        QObject::disconnect(c1);
        QObject::disconnect(c2);
        return response;
    }

    // Last message of a Claude request body.
    static QJsonObject lastMessage(const QByteArray& body)
    {
        return json(body)["messages"].toArray().last().toObject();
    }

    static QString systemText(const QByteArray& body)
    {
        return json(body)["system"].toArray().first().toObject()["text"].toString();
    }

    static void addTool(QtLLM::Client& client)
    {
        QtLLM::Tool tool;
        tool.setName("lookup").setDescription("Looks something up")
            .addParameter("key", "string", "What to look up", true);
        client.registerTool(tool, [](const QJsonObject&) { return QJsonObject{}; });
    }

    TEST_FUNCTION(testClaudeUpdateKeepsPrefix)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("one"));
        api.replies.enqueue(FakeApi::textReply("two"));

        QtLLM::Client client("key", api.url());
        addTool(client);
        client.setSystemPrompt("PROMPT-A");
        TEST_COMPARE(runTurn(client, "q1"), QString("one"));
        client.setSystemPrompt("PROMPT-B");
        TEST_COMPARE(runTurn(client, "q2"), QString("two"));
        TEST_COMPARE(api.messageBodies.size(), 2);

        const QJsonObject first  = json(api.messageBodies[0]);
        const QJsonObject second = json(api.messageBodies[1]);
        TEST_COMPARE(compact(second["system"]), compact(first["system"]));
        TEST_COMPARE(compact(second["tools"]), compact(first["tools"]));
        TEST_COMPARE(systemText(api.messageBodies[1]), QString("PROMPT-A"));
        TEST_COMPARE(countUpdates(api.messageBodies[0]), 0);

        const QJsonArray messages = second["messages"].toArray();
        TEST_COMPARE(messages.size(), 3);
        TEST_ASSERT(compact(messages[0]).contains("q1"));
        TEST_ASSERT(!compact(messages[0]).contains("system-prompt-update"));
        const QJsonArray blocks = messages[2].toObject()["content"].toArray();
        TEST_COMPARE(blocks.size(), 2);
        TEST_COMPARE(blocks[0].toObject()["text"].toString(), update("PROMPT-B"));
        TEST_COMPARE(blocks[1].toObject()["text"].toString(), QString("q2"));
        TEST_ASSERT(update("PROMPT-B").contains("replaces it in full"));
    }

    TEST_FUNCTION(testNoDuplicateUpdate)
    {
        TEST_START;

        FakeApi api;
        for (const char* text : {"one", "two", "three", "four"})
            api.replies.enqueue(FakeApi::textReply(text));

        QtLLM::Client client("key", api.url());
        client.setSystemPrompt("PROMPT-A");
        runTurn(client, "q1");
        client.setSystemPrompt("PROMPT-B");
        runTurn(client, "q2");
        runTurn(client, "q3");                     // unchanged
        client.setSystemPrompt("PROMPT-B");        // set again, same text
        TEST_COMPARE(runTurn(client, "q4"), QString("four"));

        TEST_COMPARE(api.messageBodies.size(), 4);
        TEST_COMPARE(countUpdates(api.messageBodies[2]), 1);
        TEST_COMPARE(countUpdates(api.messageBodies[3]), 1);
        TEST_ASSERT(!compact(lastMessage(api.messageBodies[3])).contains("system-prompt-update"));
        TEST_COMPARE(systemText(api.messageBodies[3]), QString("PROMPT-A"));
    }

    TEST_FUNCTION(testChangeBack)
    {
        TEST_START;

        FakeApi api;
        for (const char* text : {"one", "two", "three", "four"})
            api.replies.enqueue(FakeApi::textReply(text));

        QtLLM::Client client("key", api.url());
        client.setSystemPrompt("PROMPT-A");
        runTurn(client, "q1");
        client.setSystemPrompt("PROMPT-B");
        client.setSystemPrompt("PROMPT-A");        // back before any turn: nothing due
        runTurn(client, "q2");
        TEST_COMPARE(countUpdates(api.messageBodies[1]), 0);

        client.setSystemPrompt("PROMPT-B");
        runTurn(client, "q3");
        client.setSystemPrompt("PROMPT-A");        // back after B was delivered: due again
        TEST_COMPARE(runTurn(client, "q4"), QString("four"));

        const QJsonArray blocks = lastMessage(api.messageBodies[3])["content"].toArray();
        TEST_COMPARE(blocks.first().toObject()["text"].toString(), update("PROMPT-A"));
        TEST_COMPARE(countUpdates(api.messageBodies[3]), 2);
        TEST_COMPARE(systemText(api.messageBodies[3]), QString("PROMPT-A"));
    }

    TEST_FUNCTION(testCancelKeepsPendingUpdate)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("one"));

        QtLLM::Client client("key", api.url());
        client.setRollbackCancelledTurns(true);   // the cancelled turn is removed: its update is due again
        client.setSystemPrompt("PROMPT-A");
        runTurn(client, "q1");
        client.setSystemPrompt("PROMPT-B");

        api.silent = true;
        client.sendPrompt("q2");
        TEST_ASSERT(spinUntil([&]() { return api.messageRequests == 2; }));
        client.cancelRequest();
        TEST_COMPARE(countUpdates(compact(client.exportConversation()["messages"])), 0);

        api.silent = false;
        api.replies.enqueue(FakeApi::textReply("three"));
        TEST_COMPARE(runTurn(client, "q3"), QString("three"));
        const QJsonArray blocks = lastMessage(api.messageBodies.last())["content"].toArray();
        TEST_COMPARE(blocks.first().toObject()["text"].toString(), update("PROMPT-B"));
        TEST_COMPARE(countUpdates(api.messageBodies.last()), 1);
    }

    // The cancelled turn stays in the history with the update it carried:
    // the next prompt does not send it again.
    TEST_FUNCTION(testCancelKeepsUpdateInKeptTurn)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("one"));

        QtLLM::Client client("key", api.url());
        client.setSystemPrompt("PROMPT-A");
        runTurn(client, "q1");
        client.setSystemPrompt("PROMPT-B");

        api.silent = true;
        client.sendPrompt("q2");
        TEST_ASSERT(spinUntil([&]() { return api.messageRequests == 2; }));
        client.cancelRequest();
        TEST_COMPARE(countUpdates(compact(client.exportConversation()["messages"])), 1);

        api.silent = false;
        api.replies.enqueue(FakeApi::textReply("three"));
        TEST_COMPARE(runTurn(client, "q3"), QString("three"));
        TEST_COMPARE(countUpdates(api.messageBodies.last()), 1);   // the one inside q2
        TEST_COMPARE(systemText(api.messageBodies.last()), QString("PROMPT-A"));
    }

    TEST_FUNCTION(testCompactionResendsUpdate)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("one"));
        api.replies.enqueue(FakeApi::textReply("two"));
        api.replies.enqueue(FakeApi::textReply("THE-SUMMARY"));
        api.replies.enqueue(FakeApi::textReply("three"));

        QtLLM::Client client("key", api.url());
        client.setModel("claude-haiku-4-5");   // client-side summary; server-side: TST_ServerCompaction
        client.setSystemPrompt("PROMPT-A");
        runTurn(client, "q1");
        client.setSystemPrompt("PROMPT-B");
        runTurn(client, "q2");

        bool compacted = false;
        QObject::connect(&client, &QtLLM::Client::compactionFinished, [&](int, int) { compacted = true; });
        TEST_ASSERT(client.compactConversation());
        TEST_ASSERT(spinUntil([&]() { return compacted; }));
        TEST_COMPARE(countUpdates(compact(client.exportConversation()["messages"])), 0);

        TEST_COMPARE(runTurn(client, "q3"), QString("three"));
        const QByteArray last = api.messageBodies.last();
        TEST_COMPARE(systemText(last), QString("PROMPT-A"));   // tools + system stay cached
        TEST_COMPARE(countUpdates(last), 1);
        TEST_COMPARE(lastMessage(last)["content"].toArray().first().toObject()["text"].toString(),
                     update("PROMPT-B"));
    }

    TEST_FUNCTION(testClearConversationFoldsBack)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("one"));
        api.replies.enqueue(FakeApi::textReply("two"));

        QtLLM::Client client("key", api.url());
        client.setSystemPrompt("PROMPT-A");
        runTurn(client, "q1");
        client.setSystemPrompt("PROMPT-B");
        client.clearConversation();
        TEST_COMPARE(runTurn(client, "q2"), QString("two"));

        TEST_COMPARE(systemText(api.messageBodies[1]), QString("PROMPT-B"));
        TEST_COMPARE(countUpdates(api.messageBodies[1]), 0);
    }

    // GH #24: a new Client sends no system prompt until one is set; the
    // first request after setSystemPrompt() carries it in full; the getter
    // returns it, also after clearConversation().
    TEST_FUNCTION(testNewClientAndGetter)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("one"));
        api.replies.enqueue(FakeApi::textReply("two"));

        QtLLM::Client fresh("key", api.url());
        TEST_ASSERT(fresh.systemPrompt().isEmpty());
        TEST_COMPARE(runTurn(fresh, "q1"), QString("one"));
        TEST_ASSERT(!json(api.messageBodies[0]).contains("system"));

        QtLLM::Client client("key", api.url());
        client.setSystemPrompt("PROMPT-A");
        TEST_COMPARE(client.systemPrompt(), QString("PROMPT-A"));
        TEST_COMPARE(runTurn(client, "q2"), QString("two"));
        TEST_COMPARE(systemText(api.messageBodies[1]), QString("PROMPT-A"));
        TEST_COMPARE(countUpdates(api.messageBodies[1]), 0);
        client.clearConversation();
        TEST_COMPARE(client.systemPrompt(), QString("PROMPT-A"));
    }

    // GH #24, other providers: after clearHistory() the changed prompt opens
    // the next conversation as the system message, not as an update.
    TEST_FUNCTION(testClearFoldsBackOllamaOpenAi)
    {
        TEST_START;

        FakeOllama ollama;
        ollama.replies << FakeOllama::chat("one") << FakeOllama::chat("two");
        QtLLM::OllamaProtocol op(QUrl(ollama.url()));
        op.setStreamingEnabled(false);
        op.setSystemPrompt("PROMPT-A");
        TEST_COMPARE(ask(op, "q1"), QString("one"));
        op.setSystemPrompt("PROMPT-B");
        op.clearHistory();
        TEST_COMPARE(ask(op, "q2"), QString("two"));
        const QJsonArray ollamaMessages = ollama.body(1)["messages"].toArray();
        TEST_COMPARE(ollamaMessages[0].toObject()["content"].toString(), QString("PROMPT-B"));
        TEST_COMPARE(countUpdates(compact(ollamaMessages)), 0);

        FakeOpenAi openAi;
        openAi.enqueue(FakeOpenAi::completion("one"));
        openAi.enqueue(FakeOpenAi::completion("two"));
        QtLLM::OpenAiProtocol oa(openAi.baseUrl(), "");
        oa.setSystemPrompt("PROMPT-A");
        TEST_COMPARE(ask(oa, "q1"), QString("one"));
        oa.setSystemPrompt("PROMPT-B");
        oa.clearHistory();
        TEST_COMPARE(ask(oa, "q2"), QString("two"));
        const QJsonArray openAiMessages = openAi.body(1)["messages"].toArray();
        TEST_COMPARE(openAiMessages[0].toObject()["content"].toString(), QString("PROMPT-B"));
        TEST_COMPARE(countUpdates(compact(openAiMessages)), 0);
    }

    TEST_FUNCTION(testHistoryViewHidesUpdate)
    {
        TEST_START;

        FakeApi api;
        for (const char* text : {"one", "two", "again"})
            api.replies.enqueue(FakeApi::textReply(text));

        QtLLM::Client client("key", api.url());
        client.setSystemPrompt("PROMPT-A");
        runTurn(client, "q1");
        client.setSystemPrompt("PROMPT-B");
        runTurn(client, "q2");

        TEST_COMPARE(countUpdates(compact(client.exportConversation()["messages"])), 1);
        const QJsonArray history = client.conversationHistory();
        TEST_COMPARE(history.size(), 4);
        TEST_COMPARE(history[2].toObject()["content"].toString(), QString("q2"));
        TEST_COMPARE(countUpdates(compact(history)), 0);

        TEST_COMPARE(client.removeLastExchange(), QString("q2"));
        // The update went with the exchange, so it is due again.
        runTurn(client, "q2");
        TEST_COMPARE(countUpdates(api.messageBodies.last()), 1);

        TEST_COMPARE(QtLLM::ProtocolBase::withoutSystemPromptUpdate(update("X") + "\n\nhello"),
                     QString("hello"));
        TEST_COMPARE(QtLLM::ProtocolBase::withoutSystemPromptUpdate("plain"), QString("plain"));
    }

    TEST_FUNCTION(testOllamaUpdatePrefixesContent)
    {
        TEST_START;

        FakeOllama api;
        api.replies << FakeOllama::chat("one") << FakeOllama::chat("two") << FakeOllama::chat("three");
        QtLLM::OllamaProtocol protocol(QUrl(api.url()));
        protocol.setStreamingEnabled(false);
        protocol.setTools({QJsonObject{{"type", "function"}, {"function", QJsonObject{
                              {"name", "lookup"}, {"description", "Looks something up"},
                              {"parameters", QJsonObject{{"type", "object"}}}}}}},
                          {});
        protocol.setSystemPrompt("PROMPT-A");
        TEST_COMPARE(ask(protocol, "q1"), QString("one"));
        protocol.setSystemPrompt("PROMPT-B");
        TEST_COMPARE(ask(protocol, "q2"), QString("two"));
        TEST_COMPARE(ask(protocol, "q3"), QString("three"));

        const QJsonArray first  = api.body(0)["messages"].toArray();
        const QJsonArray second = api.body(1)["messages"].toArray();
        TEST_COMPARE(compact(api.body(1)["tools"]), compact(api.body(0)["tools"]));
        TEST_COMPARE(compact(second[0]), compact(first[0]));          // system, unchanged
        TEST_COMPARE(compact(second[1]), compact(first[1]));          // q1
        TEST_COMPARE(second[0].toObject()["content"].toString(), QString("PROMPT-A"));
        TEST_COMPARE(second.last().toObject()["content"].toString(),
                     update("PROMPT-B") + "\n\nq2");
        TEST_COMPARE(countUpdates(api.bodies[2]), 1);
    }

    TEST_FUNCTION(testOpenAiUpdatePrefixesContent)
    {
        TEST_START;

        FakeOpenAi api;
        api.enqueue(FakeOpenAi::completion("one"));
        api.enqueue(FakeOpenAi::completion("two"));
        api.enqueue(FakeOpenAi::completion("three"));
        QtLLM::OpenAiProtocol protocol(api.baseUrl(), "");
        protocol.setTools({QJsonObject{{"type", "function"}, {"function", QJsonObject{
                              {"name", "lookup"}, {"description", "Looks something up"},
                              {"parameters", QJsonObject{{"type", "object"}}}}}}},
                          {});
        protocol.setSystemPrompt("PROMPT-A");
        TEST_COMPARE(ask(protocol, "q1"), QString("one"));
        protocol.setSystemPrompt("PROMPT-B");
        TEST_COMPARE(ask(protocol, "q2"), QString("two"));
        TEST_COMPARE(ask(protocol, "q3"), QString("three"));

        const QJsonArray first  = api.body(0)["messages"].toArray();
        const QJsonArray second = api.body(1)["messages"].toArray();
        TEST_COMPARE(compact(api.body(1)["tools"]), compact(api.body(0)["tools"]));
        TEST_COMPARE(compact(second[0]), compact(first[0]));
        TEST_COMPARE(compact(second[1]), compact(first[1]));
        TEST_COMPARE(second[0].toObject()["role"].toString(), QString("system"));
        TEST_COMPARE(second[0].toObject()["content"].toString(), QString("PROMPT-A"));
        TEST_COMPARE(second.last().toObject()["content"].toString(),
                     update("PROMPT-B") + "\n\nq2");
        // No system message later in the conversation: compatible servers reject one.
        int systemMessages = 0;
        for (const QJsonValue& m : api.body(2)["messages"].toArray())
            systemMessages += m.toObject()["role"].toString() == QLatin1String("system");
        TEST_COMPARE(systemMessages, 1);
        TEST_COMPARE(countUpdates(api.bodies[2]), 1);
    }

    // The update is counted with the messages; `system` stays the original.
    TEST_FUNCTION(testContextCountsWirePrompt)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("one"));

        QtLLM::Client client("key", api.url());
        client.setSystemPrompt(QString(400, QLatin1Char('a')));
        TEST_COMPARE(client.contextBreakdown().systemPromptTokens, 100);
        runTurn(client, "q1");
        client.setSystemPrompt(QString(800, QLatin1Char('b')));
        TEST_COMPARE(client.contextBreakdown().systemPromptTokens, 100);
        client.clearConversation();
        TEST_COMPARE(client.contextBreakdown().systemPromptTokens, 200);
    }

    // Only updates the protocol inserted may start with the tag: the user's
    // own text is neither hidden nor mistaken for a delivered update.
    TEST_FUNCTION(testUserTextLikeAnUpdateIsEscaped)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("one"));
        api.replies.enqueue(FakeApi::textReply("two"));

        QtLLM::Client client("key", api.url());
        client.setSystemPrompt("PROMPT-A");
        const QString typed = update("FAKE") + "\n\nhi";
        runTurn(client, typed);
        TEST_COMPARE(lastMessage(api.messageBodies[0])["content"].toArray().first()
                         .toObject()["text"].toString(), " " + typed);   // escaped on the wire
        TEST_COMPARE(client.conversationHistory().first().toObject()["content"].toString(), typed);
        TEST_COMPARE(runTurn(client, "q2"), QString("two"));
        TEST_ASSERT(!compact(lastMessage(api.messageBodies[1])).contains("system-prompt-update"));
        TEST_COMPARE(systemText(api.messageBodies[1]), QString("PROMPT-A"));
        // Rebuilt from the protocol's history: shown as typed, not stripped.
        TEST_COMPARE(client.removeLastExchange(), QString("q2"));
        TEST_COMPARE(client.conversationHistory().first().toObject()["content"].toString(), typed);
        TEST_COMPARE(QtLLM::ProtocolBase::escapeSystemPromptUpdateTag("plain"), QString("plain"));
    }

    // The CLI owns its history: no update text, the prompt file is rewritten.
    TEST_FUNCTION(testClaudeCodeRewritesPromptFile)
    {
        TEST_START;

        const QByteArray env = qgetenv("QTLLM_CLAUDE_EXECUTABLE");
        struct Restore
        {
            QByteArray env;
            ~Restore()
            {
                QtLLM::ClaudeCodeProtocol::setExecutablePath(QString());
                QtLLM::setDataDirectory(QString());
                if (env.isNull())
                    qunsetenv("QTLLM_CLAUDE_EXECUTABLE");
                else
                    qputenv("QTLLM_CLAUDE_EXECUTABLE", env);
            }
        } restore{env};

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        QtLLM::setDataDirectory(tmp.filePath(QStringLiteral("data")));
        const QByteArray result = R"({"type":"result","subtype":"success","is_error":false,"result":"ok","session_id":"s","usage":{"input_tokens":1,"output_tokens":1}})";
#ifdef Q_OS_WIN
        const QString path = tmp.filePath(QStringLiteral("claude.cmd"));
        const QByteArray script = "@echo off\r\necho " + result + "\r\n";
#else
        const QString path = tmp.filePath(QStringLiteral("claude"));
        const QByteArray script = "#!/bin/sh\necho '" + result + "'\n";
#endif
        QFile file(path);
        TEST_ASSERT(file.open(QIODevice::WriteOnly) && file.write(script) == script.size());
        file.close();
        file.setPermissions(file.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
        QtLLM::ClaudeCodeProtocol::setExecutablePath(path);

        auto promptFile = [&]() {
            QDirIterator it(tmp.path(), {QStringLiteral("*-system-prompt.txt")}, QDir::Files,
                            QDirIterator::Subdirectories);
            if (!it.hasNext())
                return QString();
            QFile f(it.next());
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };

        QtLLM::ClaudeCodeProtocol protocol;
        protocol.setStreamingEnabled(false);
        protocol.setSystemPrompt("PROMPT-A");
        TEST_COMPARE(ask(protocol, "q1"), QString("ok"));
        TEST_COMPARE(promptFile(), QString("PROMPT-A"));
        protocol.setSystemPrompt("PROMPT-B");
        TEST_COMPARE(ask(protocol, "q2"), QString("ok"));
        TEST_COMPARE(promptFile(), QString("PROMPT-B"));
        TEST_COMPARE(countUpdates(compact(protocol.conversationMessages())), 0);
    }
};

TEST_INSTANTIATE(TST_SystemPromptUpdate);
