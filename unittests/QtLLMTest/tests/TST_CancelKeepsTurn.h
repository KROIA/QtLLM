#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include "ClaudeCodeProtocol.h"
#include "FakeApi.h"
#include "FakeOpenAi.h"
#include "FakeOllama.h"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimer>
#include <functional>

// Client::cancelRequest() keeps the cancelled turn in the history (like an
// interrupt in Claude Code): the prompt, the text shown, completed tool calls
// with their results, "Cancelled by the user" for the running ones, and a
// user-side marker. The next prompt continues with that context.
class TST_CancelKeepsTurn : public UnitTest::Test
{
    TEST_CLASS(TST_CancelKeepsTurn)
public:
    TST_CancelKeepsTurn()
        : Test("TST_CancelKeepsTurn")
    {
        ADD_TEST(TST_CancelKeepsTurn::testClaudeStream);
        ADD_TEST(TST_CancelKeepsTurn::testClaudeSyncTool);
        ADD_TEST(TST_CancelKeepsTurn::testClaudeAsyncTool);
        ADD_TEST(TST_CancelKeepsTurn::testClaudeRollbackOptOut);
        ADD_TEST(TST_CancelKeepsTurn::testClaudeQueuedPromptIsDropped);
        ADD_TEST(TST_CancelKeepsTurn::testClaudeQueuedToolMessageKeepsPrompt);
        ADD_TEST(TST_CancelKeepsTurn::testOpenAiStream);
        ADD_TEST(TST_CancelKeepsTurn::testOpenAiSyncTool);
        ADD_TEST(TST_CancelKeepsTurn::testOpenAiAsyncTool);
        ADD_TEST(TST_CancelKeepsTurn::testOpenAiRollbackOptOut);
        ADD_TEST(TST_CancelKeepsTurn::testOllamaStream);
        ADD_TEST(TST_CancelKeepsTurn::testOllamaSyncTool);
        ADD_TEST(TST_CancelKeepsTurn::testOllamaAsyncTool);
        ADD_TEST(TST_CancelKeepsTurn::testClaudeCodeNextPromptCarriesMarker);
        ADD_TEST(TST_CancelKeepsTurn::testClaudeCodeFailedResumeStartsFresh);
    }

private:
    // What a provider needs for the shared scenarios.
    struct Rig
    {
        std::function<void()>       enqueueStream;      // answer "hello world" in two deltas
        std::function<void()>       enqueueTwoTools;    // calls tool "a", then tool "b"
        std::function<void()>       enqueueText;        // answers "ok"
        std::function<QByteArray()> lastBody;           // the newest request body
    };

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

    static QJsonArray messages(QtLLM::Client& client)
    {
        return client.exportConversation()["messages"].toArray();
    }

    static QString dump(const QJsonArray& array)
    {
        return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
    }

    static QStringList roles(const QJsonArray& array)
    {
        QStringList list;
        for (const QJsonValue& message : array)
            list.append(message.toObject()["role"].toString());
        return list;
    }

    static int count(const QString& text, const QString& what) { return text.count(what); }

    static QString marker() { return QtLLM::ProtocolBase::interruptedMarker(); }

    // A prompt after the cancel: the request carries everything that was kept.
    static bool continuesWithContext(QtLLM::Client& client, const Rig& rig, const QStringList& expected)
    {
        rig.enqueueText();
        int responses = 0;
        const auto c = QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString&) { ++responses; });
        client.sendPrompt("next");
        const bool answered = spinUntil([&]() { return responses == 1; });
        QObject::disconnect(c);
        const QString body = QString::fromUtf8(rig.lastBody());
        for (const QString& part : expected + QStringList{"next", marker()}) {
            if (!body.contains(part))
                return false;
        }
        return answered;
    }

    static void registerTools(QtLLM::Client& client, bool asyncB, QtLLM::ToolCompletion* kept,
                              bool* started, std::function<void()> onB = nullptr)
    {
        QtLLM::Tool a;
        a.setName("a").setDescription("a");
        client.registerTool(a, [](const QJsonObject&) { return QtLLM::toolOk({{"value", "a_result"}}); });
        QtLLM::Tool b;
        b.setName("b").setDescription("b");
        if (asyncB) {
            client.registerAsyncTool(b, [kept, started](const QJsonObject&, QtLLM::ToolCompletion done) {
                *kept = done;
                *started = true;
            });
        } else {
            client.registerTool(b, [onB](const QJsonObject&) {
                if (onB)
                    onB();
                return QtLLM::toolOk({{"value", "b_result"}});
            });
        }
    }

    // Cancelled from a responseDelta handler: the text shown stays.
    void streamScenario(TestResults& results, QtLLM::Client& client, const Rig& rig)
    {
        rig.enqueueStream();
        QStringList deltas;
        const auto c = QObject::connect(&client, &QtLLM::Client::responseDelta, [&](const QString& text) {
            deltas.append(text);
            client.cancelRequest();
        });
        client.sendPrompt("go");
        TEST_ASSERT(spinUntil([&]() { return !deltas.isEmpty(); }));
        spinUntil([]() { return false; }, 200);
        QObject::disconnect(c);
        TEST_COMPARE(deltas.size(), 1);

        const QString kept = dump(messages(client));
        TEST_ASSERT(kept.contains("go"));
        TEST_ASSERT(kept.contains(deltas[0]));
        TEST_ASSERT(!kept.contains("world"));
        TEST_COMPARE(count(kept, marker()), 1);
        TEST_COMPARE(client.conversationHistory().size(), 2);   // prompt + partial answer
        TEST_COMPARE(client.conversationHistory().last().toObject()["content"].toString(), deltas[0]);
        TEST_ASSERT(continuesWithContext(client, rig, {"go", deltas[0]}));
    }

    // Tool "a" has its result; "b" cancels the turn from inside its handler.
    void syncToolScenario(TestResults& results, QtLLM::Client& client, const Rig& rig)
    {
        registerTools(client, false, nullptr, nullptr, [&]() { client.cancelRequest(); });
        rig.enqueueTwoTools();
        client.sendPrompt("go");
        TEST_ASSERT(spinUntil([&]() { return !client.isBusy() && messages(client).size() >= 3; }));
        spinUntil([]() { return false; }, 150);

        const QString kept = dump(messages(client));
        TEST_ASSERT(kept.contains("a_result"));
        TEST_ASSERT(!kept.contains("b_result"));
        TEST_COMPARE(count(kept, "Cancelled by the user"), 1);
        TEST_COMPARE(count(kept, marker()), 1);
        TEST_ASSERT(continuesWithContext(client, rig, {"go", "a_result", "Cancelled by the user"}));
    }

    // Tool "b" is still running when the turn is cancelled; its late result is dropped.
    void asyncToolScenario(TestResults& results, QtLLM::Client& client, const Rig& rig)
    {
        QtLLM::ToolCompletion kept;
        bool started = false;
        registerTools(client, true, &kept, &started);
        rig.enqueueTwoTools();
        client.sendPrompt("go");
        TEST_ASSERT(spinUntil([&]() { return started; }));
        client.cancelRequest();

        kept.finish(QtLLM::toolOk({{"value", "late_result"}}));
        spinUntil([]() { return false; }, 150);

        const QString text = dump(messages(client));
        TEST_ASSERT(text.contains("a_result"));
        TEST_ASSERT(!text.contains("late_result"));
        TEST_COMPARE(count(text, "Cancelled by the user"), 1);
        TEST_COMPARE(count(text, marker()), 1);
        TEST_ASSERT(continuesWithContext(client, rig, {"go", "a_result", "Cancelled by the user"}));
    }

    static Rig claudeRig(FakeApi& api)
    {
        const QJsonArray two{
            QJsonObject{{"type", "tool_use"}, {"id", "t1"}, {"name", "a"}, {"input", QJsonObject()}},
            QJsonObject{{"type", "tool_use"}, {"id", "t2"}, {"name", "b"}, {"input", QJsonObject()}}};
        return Rig{
            [&api]() { api.replies.enqueue(FakeApi::sse("end_turn", QJsonArray{
                           QJsonObject{{"type", "text"}, {"text", "hello world"}}})); },
            [&api, two]() { api.replies.enqueue(FakeApi::reply("tool_use", two)); },
            [&api]() { api.replies.enqueue(FakeApi::textReply("ok")); },
            [&api]() { return api.messageBodies.last(); }};
    }

    static Rig openAiRig(FakeOpenAi& api)
    {
        const QJsonArray two{FakeOpenAi::toolCall("c1", "a", "{}"), FakeOpenAi::toolCall("c2", "b", "{}")};
        return Rig{
            [&api]() { api.enqueue(FakeOpenAi::sse({
                           FakeOpenAi::deltaChunk(QJsonObject{{"content", "hello "}}),
                           FakeOpenAi::deltaChunk(QJsonObject{{"content", "world"}}, "stop")})); },
            [&api, two]() { api.enqueue(FakeOpenAi::completion("", two, "tool_calls")); },
            [&api]() { api.enqueue(FakeOpenAi::completion("ok")); },
            [&api]() { return api.bodies.last(); }};
    }

    static Rig ollamaRig(FakeOllama& api)
    {
        const QJsonArray two{FakeOllama::toolCall("a"), FakeOllama::toolCall("b")};
        return Rig{
            [&api]() {
                auto line = [](const QString& text, bool done) {
                    QJsonObject obj{{"message", QJsonObject{{"role", "assistant"}, {"content", text}}}, {"done", done}};
                    if (done) {
                        obj["prompt_eval_count"] = 5;
                        obj["eval_count"] = 2;
                    }
                    return QJsonDocument(obj).toJson(QJsonDocument::Compact) + "\n";
                };
                api.replies << (line("hello ", false) + line("world", false) + line("", true));
            },
            [&api, two]() { api.replies << FakeOllama::chat("", two); },
            [&api]() { api.replies << FakeOllama::chat("ok"); },
            [&api]() { return api.bodies.last(); }};
    }

    // ------------------------------------------------------------- Claude

    TEST_FUNCTION(testClaudeStream)
    {
        TEST_START;
        FakeApi api;
        QtLLM::Client client("key", api.url());
        streamScenario(results, client, claudeRig(api));
        // prompt, the text shown, the marker (a user message), then the next prompt
        TEST_COMPARE(roles(messages(client)).mid(0, 3), (QStringList{"user", "assistant", "user"}));
    }

    TEST_FUNCTION(testClaudeSyncTool)
    {
        TEST_START;
        FakeApi api;
        QtLLM::Client client("key", api.url());
        syncToolScenario(results, client, claudeRig(api));
        // The result message carries the marker: no extra user message.
        const QJsonArray all = messages(client);
        TEST_COMPARE(roles(all).mid(0, 3), (QStringList{"user", "assistant", "user"}));
        const QJsonArray toolResults = all[2].toObject()["content"].toArray();
        TEST_COMPARE(toolResults.size(), 3);
        TEST_COMPARE(toolResults[1].toObject()["tool_use_id"].toString(), QString("t2"));
        TEST_ASSERT(toolResults[1].toObject()["is_error"].toBool());
    }

    TEST_FUNCTION(testClaudeAsyncTool)
    {
        TEST_START;
        FakeApi api;
        QtLLM::Client client("key", api.url());
        asyncToolScenario(results, client, claudeRig(api));
    }

    TEST_FUNCTION(testClaudeRollbackOptOut)
    {
        TEST_START;
        FakeApi api;
        QtLLM::Client client("key", api.url());
        TEST_ASSERT(!client.rollbackCancelledTurns());
        client.setRollbackCancelledTurns(true);
        TEST_ASSERT(client.rollbackCancelledTurns());

        claudeRig(api).enqueueStream();
        int deltas = 0;
        QObject::connect(&client, &QtLLM::Client::responseDelta, [&](const QString&) {
            ++deltas;
            client.cancelRequest();
        });
        client.sendPrompt("go");
        TEST_ASSERT(spinUntil([&]() { return deltas > 0; }));
        TEST_ASSERT(messages(client).isEmpty());
        TEST_ASSERT(client.conversationHistory().isEmpty());
    }

    // Prompts queued behind the cancelled one never reached the model.
    TEST_FUNCTION(testClaudeQueuedPromptIsDropped)
    {
        TEST_START;
        FakeApi api;
        api.silent = true;
        QtLLM::Client client("key", api.url());
        client.sendPrompt("first");
        client.sendPrompt("queued");
        TEST_ASSERT(spinUntil([&]() { return api.messageRequests == 1; }));
        client.cancelRequest();

        const QString kept = dump(messages(client));
        TEST_ASSERT(kept.contains("first"));
        TEST_ASSERT(!kept.contains("queued"));
        TEST_COMPARE(client.conversationHistory().size(), 1);
        TEST_COMPARE(client.conversationHistory()[0].toObject()["content"].toString(), QString("first"));
        // Tidying the conversation up does not mistake the marker for a prompt.
        TEST_COMPARE(client.removeLastExchange(), QString("first"));
        TEST_ASSERT(messages(client).isEmpty());
    }

    // QL-60: a queued tool-completion turn has no history entry, so it must
    // not cost the cancelled turn its prompt.
    TEST_FUNCTION(testClaudeQueuedToolMessageKeepsPrompt)
    {
        TEST_START;
        FakeApi api;
        api.silent = true;
        QtLLM::Client client("key", api.url());
        QtLLM::Tool tool;
        tool.setName("job").setDescription("job");
        client.registerTool(tool, [](const QJsonObject&) { return QtLLM::toolOk({}); });
        client.sendPrompt("A");
        client.sendToolMessage("job", QJsonObject{{"done", true}});
        TEST_ASSERT(spinUntil([&]() { return api.messageRequests == 1; }));
        client.cancelRequest();

        TEST_COMPARE(client.conversationHistory().size(), 1);
        TEST_COMPARE(client.conversationHistory()[0].toObject()["content"].toString(), QString("A"));
    }

    // ------------------------------------------------------------- OpenAI

    TEST_FUNCTION(testOpenAiStream)
    {
        TEST_START;
        FakeOpenAi api;
        QtLLM::Client client(QtLLM::Provider::OpenAI, api.baseUrl());
        client.setModel("m1");
        streamScenario(results, client, openAiRig(api));
        TEST_COMPARE(roles(messages(client)).mid(0, 3), (QStringList{"user", "assistant", "user"}));
    }

    TEST_FUNCTION(testOpenAiSyncTool)
    {
        TEST_START;
        FakeOpenAi api;
        QtLLM::Client client(QtLLM::Provider::OpenAI, api.baseUrl());
        client.setModel("m1");
        syncToolScenario(results, client, openAiRig(api));
        TEST_COMPARE(roles(messages(client)).mid(0, 5),
                     (QStringList{"user", "assistant", "tool", "tool", "user"}));
        TEST_COMPARE(messages(client)[3].toObject()["tool_call_id"].toString(), QString("c2"));
    }

    TEST_FUNCTION(testOpenAiAsyncTool)
    {
        TEST_START;
        FakeOpenAi api;
        QtLLM::Client client(QtLLM::Provider::OpenAI, api.baseUrl());
        client.setModel("m1");
        asyncToolScenario(results, client, openAiRig(api));
    }

    TEST_FUNCTION(testOpenAiRollbackOptOut)
    {
        TEST_START;
        FakeOpenAi api;
        QtLLM::Client client(QtLLM::Provider::OpenAI, api.baseUrl());
        client.setModel("m1");
        client.setRollbackCancelledTurns(true);
        openAiRig(api).enqueueStream();
        int deltas = 0;
        QObject::connect(&client, &QtLLM::Client::responseDelta, [&](const QString&) {
            ++deltas;
            client.cancelRequest();
        });
        client.sendPrompt("go");
        TEST_ASSERT(spinUntil([&]() { return deltas > 0; }));
        TEST_ASSERT(messages(client).isEmpty());
        TEST_ASSERT(client.conversationHistory().isEmpty());
    }

    // ------------------------------------------------------------- Ollama

    TEST_FUNCTION(testOllamaStream)
    {
        TEST_START;
        FakeOllama api;
        QtLLM::Client client(QtLLM::Provider::Ollama, api.url());
        client.setModel("m1");
        streamScenario(results, client, ollamaRig(api));
        TEST_COMPARE(roles(messages(client)).mid(0, 3), (QStringList{"user", "assistant", "user"}));
    }

    TEST_FUNCTION(testOllamaSyncTool)
    {
        TEST_START;
        FakeOllama api;
        QtLLM::Client client(QtLLM::Provider::Ollama, api.url());
        client.setModel("m1");
        syncToolScenario(results, client, ollamaRig(api));
        TEST_COMPARE(roles(messages(client)).mid(0, 5),
                     (QStringList{"user", "assistant", "tool", "tool", "user"}));
        TEST_COMPARE(messages(client)[3].toObject()["tool_name"].toString(), QString("b"));
    }

    TEST_FUNCTION(testOllamaAsyncTool)
    {
        TEST_START;
        FakeOllama api;
        QtLLM::Client client(QtLLM::Provider::Ollama, api.url());
        client.setModel("m1");
        asyncToolScenario(results, client, ollamaRig(api));
    }

    // --------------------------------------------------------- Claude Code

    // A stand-in `claude` that logs its arguments and the prompts it reads, and
    // hangs after the first text when the prompt contains SLOW (and not FRESH,
    // which a carried-over history needs), and fails a resumed call whose
    // prompt contains RESUMEFAIL.
    static QString writeSlowFakeCli(const QTemporaryDir& dir)
    {
        const QByteArray init   = R"({"type":"system","subtype":"init","session_id":"fake-session"})";
        const QByteArray delta  = R"({"type":"stream_event","parent_tool_use_id":null,"event":{"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"partial words"}}})";
        const QByteArray result = R"({"type":"result","subtype":"success","is_error":false,"result":"done","session_id":"fake-session","usage":{"input_tokens":3,"output_tokens":4}})";
        const QByteArray failed = R"({"type":"result","subtype":"error_during_execution","is_error":true,"result":"No conversation found"})";
#ifdef Q_OS_WIN
        const QString path = dir.filePath(QStringLiteral("claude.cmd"));
        const QByteArray script = "@echo off\r\n"
                                  "if \"%1\"==\"auth\" goto auth\r\n"
                                  "echo %*>>\"%~dp0args.txt\"\r\n"
                                  "findstr \"^\" > \"%~dp0in.txt\"\r\n"
                                  "type \"%~dp0in.txt\" >> \"%~dp0all.txt\"\r\n"
                                  "findstr /c:RESUMEFAIL \"%~dp0in.txt\" >nul\r\n"
                                  "if errorlevel 1 goto noresumefail\r\n"
                                  "echo %*| findstr /c:--resume >nul\r\n"
                                  "if errorlevel 1 goto noresumefail\r\n"
                                  "echo " + failed + "\r\n"
                                  "exit /b 1\r\n"
                                  ":noresumefail\r\n"
                                  "findstr /c:FRESH \"%~dp0in.txt\" >nul\r\n"
                                  "if not errorlevel 1 goto fast\r\n"
                                  "findstr /c:SLOW \"%~dp0in.txt\" >nul\r\n"
                                  "if not errorlevel 1 goto slow\r\n"
                                  ":fast\r\n"
                                  "echo " + init + "\r\n"
                                  "echo " + result + "\r\n"
                                  "exit /b 0\r\n"
                                  ":slow\r\n"
                                  "echo " + init + "\r\n"
                                  "echo " + delta + "\r\n"
                                  "ping -n 10 127.0.0.1 >nul\r\n"
                                  "exit /b 0\r\n"
                                  ":auth\r\n"
                                  "echo {\"loggedIn\":true}\r\n"
                                  "exit /b 0\r\n";
#else
        const QString path = dir.filePath(QStringLiteral("claude"));
        const QByteArray script = "#!/bin/sh\n"
                                  "if [ \"$1\" = \"auth\" ]; then echo '{\"loggedIn\":true}'; exit 0; fi\n"
                                  "echo \"$@\" >> \"$(dirname \"$0\")/args.txt\"\n"
                                  "cat > \"$(dirname \"$0\")/in.txt\"\n"
                                  "cat \"$(dirname \"$0\")/in.txt\" >> \"$(dirname \"$0\")/all.txt\"\n"
                                  "echo '" + init + "'\n"
                                  "if grep -q RESUMEFAIL \"$(dirname \"$0\")/in.txt\" && echo \"$@\" | grep -q -- --resume; then echo '" + failed + "'; exit 1; fi\n"
                                  "if ! grep -q FRESH \"$(dirname \"$0\")/in.txt\" && grep -q SLOW \"$(dirname \"$0\")/in.txt\"; then echo '" + delta + "'; sleep 10; exit 0; fi\n"
                                  "echo '" + result + "'\n";
#endif
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(script) != script.size())
            return QString();
        file.close();
        file.setPermissions(file.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
        return path;
    }

    TEST_FUNCTION(testClaudeCodeNextPromptCarriesMarker)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        QtLLM::setDataDirectory(tmp.filePath(QStringLiteral("data")));
        QtLLM::ClaudeCodeProtocol::setExecutablePath(writeSlowFakeCli(tmp));

        {
            QtLLM::Client client(QtLLM::Provider::ClaudeCode, QString());
            QString deltaText;
            QObject::connect(&client, &QtLLM::Client::responseDelta, [&](const QString& text) { deltaText += text; });
            client.sendPrompt("SLOW question");
            TEST_ASSERT(spinUntil([&]() { return !deltaText.isEmpty(); }, 15000));
            client.cancelRequest();

            // The prompt and the text shown stay, the marker is for the model.
            const QString kept = dump(messages(client));
            TEST_ASSERT(kept.contains("SLOW question"));
            TEST_ASSERT(kept.contains("partial words"));
            TEST_COMPARE(count(kept, marker()), 1);
            TEST_COMPARE(client.conversationHistory().size(), 2);

            QString response;
            QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& text) { response = text; });
            client.sendPrompt("second question");
            TEST_ASSERT(spinUntil([&]() { return !response.isEmpty(); }, 15000));
            TEST_COMPARE(response, QString("done"));
        }

        QFile all(tmp.filePath(QStringLiteral("all.txt")));
        TEST_ASSERT(all.open(QIODevice::ReadOnly));
        const QString prompts = QString::fromLocal8Bit(all.readAll());
        TEST_ASSERT(prompts.contains(marker() + "\n\nsecond question")
                    || prompts.contains(marker() + "\r\n\r\nsecond question"));
        // The session of the interrupted turn is resumed.
        QFile args(tmp.filePath(QStringLiteral("args.txt")));
        TEST_ASSERT(args.open(QIODevice::ReadOnly));
        TEST_ASSERT(QString::fromLocal8Bit(args.readAll()).contains("--resume fake-session"));

        QtLLM::ClaudeCodeProtocol::setExecutablePath(QString());
        QtLLM::setDataDirectory(QString());
    }

    // The CLI may not have saved the killed session: when resuming it fails,
    // the next turn starts a fresh session with the kept history as text.
    TEST_FUNCTION(testClaudeCodeFailedResumeStartsFresh)
    {
        TEST_START;

        QTemporaryDir tmp;
        TEST_ASSERT(tmp.isValid());
        QtLLM::setDataDirectory(tmp.filePath(QStringLiteral("data")));
        QtLLM::ClaudeCodeProtocol::setExecutablePath(writeSlowFakeCli(tmp));

        {
            QtLLM::Client client(QtLLM::Provider::ClaudeCode, QString());
            QString deltaText, error, response;
            QObject::connect(&client, &QtLLM::Client::responseDelta, [&](const QString& text) { deltaText += text; });
            QObject::connect(&client, &QtLLM::Client::errorOccurred, [&](const QString& text) { error = text; });
            QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString& text) { response = text; });
            client.sendPrompt("SLOW question");
            TEST_ASSERT(spinUntil([&]() { return !deltaText.isEmpty(); }, 15000));
            client.cancelRequest();

            client.sendPrompt("RESUMEFAIL question");
            TEST_ASSERT(spinUntil([&]() { return !error.isEmpty(); }, 15000));
            client.sendPrompt("FRESH third question");
            TEST_ASSERT(spinUntil([&]() { return !response.isEmpty(); }, 15000));
        }

        QFile args(tmp.filePath(QStringLiteral("args.txt")));
        TEST_ASSERT(args.open(QIODevice::ReadOnly));
        const QStringList calls = QString::fromLocal8Bit(args.readAll()).split('\n', Qt::SkipEmptyParts);
        TEST_COMPARE(calls.size(), 3);
        TEST_ASSERT(calls.value(1).contains("--resume fake-session"));
        TEST_ASSERT(!calls.value(2).contains("--resume"));
        // The fresh session gets the kept turn as carry-over.
        QFile in(tmp.filePath(QStringLiteral("in.txt")));
        TEST_ASSERT(in.open(QIODevice::ReadOnly));
        const QString last = QString::fromLocal8Bit(in.readAll());
        TEST_ASSERT(last.contains("SLOW question"));
        TEST_ASSERT(last.contains("partial words"));
        TEST_ASSERT(last.contains(marker()));
        TEST_ASSERT(last.contains("third question"));

        QtLLM::ClaudeCodeProtocol::setExecutablePath(QString());
        QtLLM::setDataDirectory(QString());
    }
};

TEST_INSTANTIATE(TST_CancelKeepsTurn);
