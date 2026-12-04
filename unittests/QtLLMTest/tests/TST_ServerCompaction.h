#pragma once

#include "UnitTest.h"
#include "QtLLM.h"
#include "FakeApi.h"
#include "FakeOllama.h"
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <functional>

// Server-side compaction on the Claude API / Foundry (QL-22): one request with
// "compaction", the history becomes the returned block; where the API writes
// none, the client-side summary takes over in the same compaction.
class TST_ServerCompaction : public UnitTest::Test
{
    TEST_CLASS(TST_ServerCompaction)
public:
    TST_ServerCompaction()
        : Test("TST_ServerCompaction")
    {
        ADD_TEST(TST_ServerCompaction::testRequestShape);
        ADD_TEST(TST_ServerCompaction::testHistoryBecomesTheBlock);
        ADD_TEST(TST_ServerCompaction::testFallbackOnError);
        ADD_TEST(TST_ServerCompaction::testFallbackWithoutSummary);
        ADD_TEST(TST_ServerCompaction::testCostFromIterations);
        ADD_TEST(TST_ServerCompaction::testStreamedBlock);
        ADD_TEST(TST_ServerCompaction::testStreamedDelta);
        ADD_TEST(TST_ServerCompaction::testStreamErrorAfterThinkingFallsBack);
        ADD_TEST(TST_ServerCompaction::testBlockBecomesTextWhereUnsupported);
        ADD_TEST(TST_ServerCompaction::testSecondCompactionReplacesBlock);
        ADD_TEST(TST_ServerCompaction::testOllamaStaysClientSide);
    }

private:

    static QJsonObject json(const QByteArray& bytes)
    {
        return QJsonDocument::fromJson(bytes).object();
    }

    static QByteArray compact(const QJsonValue& value)
    {
        return value.isArray() ? QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact)
                               : QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact);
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

    // Compacts and waits; the failure message, empty on success.
    static QString compactNow(QtLLM::Client& client)
    {
        QString failure;
        bool    done = false;
        auto c1 = QObject::connect(&client, &QtLLM::Client::compactionFinished, [&](int, int) { done = true; });
        auto c2 = QObject::connect(&client, &QtLLM::Client::compactionFailed, [&](const QString& message) {
            failure = message.isEmpty() ? QStringLiteral("failed") : message;
            done = true;
        });
        if (!client.compactConversation())
            failure = QStringLiteral("not started");
        else if (!spinUntil([&]() { return done; }))
            failure = QStringLiteral("timeout");
        QObject::disconnect(c1);
        QObject::disconnect(c2);
        return failure;
    }

    static QJsonArray exported(const QtLLM::Client& client)
    {
        return client.exportConversation()["messages"].toArray();
    }

    static QJsonObject blockMessage(const QString& summary, const QString& signature)
    {
        return QJsonObject{{"role", "assistant"},
                           {"content", QJsonArray{FakeApi::compactionBlock(summary, signature)}}};
    }

    static bool lastMessageAsksForSummary(const QJsonObject& body)
    {
        return compact(body["messages"].toArray().last()).contains("about to be compacted");
    }

    TEST_FUNCTION(testRequestShape)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("answer one"));
        api.replies.enqueue(FakeApi::textReply("answer two"));
        api.replies.enqueue(FakeApi::compactionReply("SERVER-SUMMARY"));

        QtLLM::Client client("key", api.url());
        QtLLM::Tool tool;
        tool.setName("lookup").setDescription("Looks something up");
        client.registerTool(tool, [](const QJsonObject&) { return QtLLM::toolOk(); });
        client.setSystemPrompt("PROMPT-A");
        runTurn(client, "q1");
        client.setSystemPrompt("PROMPT-B");
        runTurn(client, "q2");
        client.setSystemPrompt("PROMPT-C");                  // due, not yet sent
        TEST_COMPARE(compactNow(client), QString());
        TEST_COMPARE(api.messageBodies.size(), 3);

        const QJsonObject before  = json(api.messageBodies[1]);
        const QJsonObject request = json(api.messageBodies[2]);
        const QJsonObject compaction = request["compaction"].toObject();
        TEST_COMPARE(compaction["type"].toString(), QString("summarize"));
        TEST_ASSERT(compaction["instructions"].toString().contains("about to be compacted"));
        TEST_ASSERT(compaction["instructions"].toString().size() <= 16384);
        TEST_ASSERT(!request.contains("stop_sequences"));
        TEST_ASSERT(!request.contains("tool_choice"));
        TEST_ASSERT(!request.contains("context_management"));
        TEST_ASSERT(!request["output_config"].toObject().contains("format"));
        TEST_ASSERT(request["max_tokens"].toInt() >= 8192);
        TEST_COMPARE(request["model"].toString(), before["model"].toString());
        TEST_COMPARE(compact(request["system"]), compact(before["system"]));   // the wire prompt, A
        TEST_COMPARE(compact(request["tools"]), compact(before["tools"]));

        // The conversation as it stands: no instruction message, no update consumed.
        const QJsonArray messages = request["messages"].toArray();
        TEST_COMPARE(messages.size(), 4);
        TEST_COMPARE(messages.last().toObject()["role"].toString(), QString("assistant"));
        TEST_ASSERT(!compact(messages).contains("PROMPT-C"));

        TEST_ASSERT(api.messageHeads[2].contains("anthropic-beta: compact-2026-09-04"));
        TEST_ASSERT(!api.messageHeads[1].contains("anthropic-beta"));

        // The pending update goes out with the next prompt.
        api.replies.enqueue(FakeApi::textReply("answer three"));
        runTurn(client, "q3");
        TEST_ASSERT(api.messageBodies.last().contains("PROMPT-C"));
    }

    // Success: the history is the block alone, plus what was asked meanwhile;
    // later requests carry it verbatim, with the beta header.
    TEST_FUNCTION(testHistoryBecomesTheBlock)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("answer one"));
        api.replies.enqueue(FakeApi::compactionReply("SERVER-SUMMARY", "sig-xyz"));
        api.replies.enqueue(FakeApi::textReply("answer two"));

        QtLLM::Client client("key", api.url());
        runTurn(client, "q1");

        int finished = 0, responses = 0;
        QStringList failures;
        QObject::connect(&client, &QtLLM::Client::compactionFinished, [&](int, int) { ++finished; });
        QObject::connect(&client, &QtLLM::Client::compactionFailed,
                         [&](const QString& m) { failures.append(m); });
        QObject::connect(&client, &QtLLM::Client::responseReady, [&](const QString&) { ++responses; });
        TEST_ASSERT(client.compactConversation());
        client.sendPrompt("asked meanwhile");
        TEST_ASSERT(spinUntil([&]() { return finished == 1 && responses == 1; }));
        TEST_ASSERT(failures.isEmpty());
        TEST_ASSERT(!api.messageBodies.value(1).contains("asked meanwhile"));

        const QJsonArray messages = exported(client);
        TEST_COMPARE(messages.size(), 3);
        TEST_ASSERT(messages[0].toObject() == blockMessage("SERVER-SUMMARY", "sig-xyz"));
        TEST_ASSERT(compact(messages[1]).contains("asked meanwhile"));
        TEST_COMPARE(messages[2].toObject()["role"].toString(), QString("assistant"));

        const QJsonArray sent = json(api.messageBodies.value(2))["messages"].toArray();
        TEST_COMPARE(sent.size(), 2);
        TEST_ASSERT(sent[0].toObject() == blockMessage("SERVER-SUMMARY", "sig-xyz"));
        TEST_ASSERT(api.messageHeads.value(2).contains("anthropic-beta: compact-2026-09-04"));
        TEST_ASSERT(!json(api.messageBodies.value(2)).contains("compaction"));

        // Shown like a client-side summary.
        const QJsonArray history = client.conversationHistory();
        TEST_COMPARE(history.size(), 3);
        const QString summary = history[0].toObject()["content"].toString();
        TEST_ASSERT(summary.contains("<conversation-summary>"));
        TEST_ASSERT(summary.contains("SERVER-SUMMARY"));
        TEST_COMPARE(history[1].toObject()["content"].toString(), QString("asked meanwhile"));

        // Save / load keeps the block, signature included.
        QtLLM::Client loaded("key", api.url());
        TEST_ASSERT(loaded.importConversation(client.exportConversation()));
        TEST_ASSERT(exported(loaded)[0].toObject() == blockMessage("SERVER-SUMMARY", "sig-xyz"));
        TEST_COMPARE(loaded.conversationHistory().size(), 3);
    }

    // An error about compaction (400) or compaction_unavailable (529): the
    // client-side summary instead; a model refused for it is not asked again.
    TEST_FUNCTION(testFallbackOnError)
    {
        TEST_START;

        const QList<QByteArray> errors{
            "{\"type\":\"error\",\"error\":{\"type\":\"invalid_request_error\","
            "\"message\":\"compaction is not supported for this model\"}}",
            "{\"type\":\"error\",\"error\":{\"type\":\"compaction_unavailable\","
            "\"message\":\"Compaction is temporarily unavailable\"}}"};
        for (int i = 0; i < errors.size(); ++i) {
            FakeApi api;
            api.replies.enqueue(FakeApi::textReply("answer one"));
            api.replies.enqueue(errors[i]);
            api.replies.enqueue(FakeApi::textReply("CLIENT-SUMMARY"));

            QtLLM::Client client("key", api.url());
            QStringList chatErrors;
            QObject::connect(&client, &QtLLM::Client::errorOccurred,
                             [&](const QString& m) { chatErrors.append(m); });
            runTurn(client, "q1");
            TEST_COMPARE(compactNow(client), QString());
            TEST_ASSERT(chatErrors.isEmpty());

            TEST_COMPARE(api.messageBodies.size(), 3);
            TEST_ASSERT(json(api.messageBodies[1]).contains("compaction"));
            const QJsonObject fallback = json(api.messageBodies[2]);
            TEST_ASSERT(!fallback.contains("compaction"));
            TEST_ASSERT(lastMessageAsksForSummary(fallback));
            TEST_ASSERT(!api.messageHeads[2].contains("anthropic-beta"));

            const QJsonArray messages = exported(client);
            TEST_COMPARE(messages.size(), 1);
            TEST_ASSERT(messages[0].toObject()["content"].toString().contains("CLIENT-SUMMARY"));

            // Refused for the model: straight to the client-side summary. A
            // temporary outage is tried again.
            api.replies.enqueue(FakeApi::textReply("answer two"));
            runTurn(client, "q2");
            api.replies.enqueue(i == 0 ? FakeApi::textReply("CLIENT-SUMMARY-2")
                                       : FakeApi::compactionReply("SERVER-SUMMARY"));
            TEST_COMPARE(compactNow(client), QString());
            TEST_COMPARE(json(api.messageBodies.last()).contains("compaction"), i != 0);
        }
    }

    // HTTP 200 without a summary (cut off, refused, an answer instead).
    TEST_FUNCTION(testFallbackWithoutSummary)
    {
        TEST_START;

        const QList<QByteArray> replies{
            FakeApi::reply("max_tokens", QJsonArray()),
            FakeApi::reply("refusal", QJsonArray()),
            FakeApi::textReply("chatty instead of a summary")};
        for (const QByteArray& noSummary : replies) {
            FakeApi api;
            api.replies.enqueue(FakeApi::textReply("answer one"));
            api.replies.enqueue(noSummary);
            api.replies.enqueue(FakeApi::textReply("CLIENT-SUMMARY"));

            QtLLM::Client client("key", api.url());
            runTurn(client, "q1");
            TEST_COMPARE(compactNow(client), QString());
            TEST_COMPARE(api.messageBodies.size(), 3);
            TEST_ASSERT(lastMessageAsksForSummary(json(api.messageBodies[2])));

            const QJsonArray messages = exported(client);
            TEST_COMPARE(messages.size(), 1);
            TEST_ASSERT(messages[0].toObject()["content"].toString().contains("CLIENT-SUMMARY"));
            TEST_ASSERT(!compact(messages).contains("chatty"));
        }
    }

    TEST_FUNCTION(testCostFromIterations)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("answer one"));
        api.replies.enqueue(FakeApi::compactionReply("SERVER-SUMMARY"));

        QtLLM::Client client("key", api.url());
        runTurn(client, "q1");
        QtLLM::UsageStats stats;
        QObject::connect(&client, &QtLLM::Client::statsUpdated,
                         [&](const QtLLM::UsageStats& s) { stats = s; });
        TEST_COMPARE(compactNow(client), QString());
        TEST_COMPARE(stats.inputTokens, 100);
        TEST_COMPARE(stats.outputTokens, 20);
    }

    static QByteArray event(const QString& name, const QJsonObject& data)
    {
        QJsonObject payload = data;
        payload["type"] = name;
        return QByteArray("event: ") + name.toUtf8() + "\ndata: "
             + QJsonDocument(payload).toJson(QJsonDocument::Compact) + "\n\n";
    }

    // A streamed compaction: `start` in content_block_start, then `deltas`.
    static QByteArray compactionStream(const QJsonObject& start, const QList<QJsonObject>& deltas)
    {
        QByteArray out = event("message_start", {{"message", QJsonObject{
                                   {"usage", QJsonObject{{"input_tokens", 0}, {"output_tokens", 0}}}}}})
                       + event("content_block_start", {{"index", 0}, {"content_block", start}});
        for (const QJsonObject& delta : deltas)
            out += event("content_block_delta", {{"index", 0}, {"delta", delta}});
        return out
            + event("content_block_stop", {{"index", 0}})
            + event("message_delta", {{"delta", QJsonObject{{"stop_reason", "compaction"}}},
                                      {"usage", QJsonObject{{"output_tokens", 0},
                                          {"iterations", QJsonArray{QJsonObject{{"type", "compaction"},
                                              {"input_tokens", 100}, {"output_tokens", 20}}}}}}})
            + event("message_stop", {});
    }

    // Streamed on demand, the block arrives complete in content_block_start.
    TEST_FUNCTION(testStreamedBlock)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::sse("end_turn", QJsonArray{
            QJsonObject{{"type", "text"}, {"text", "answer one"}}}));
        api.replies.enqueue(compactionStream(FakeApi::compactionBlock("STREAMED-SUMMARY", "sig-stream"), {}));

        QtLLM::Client client("key", api.url());
        runTurn(client, "q1");
        QtLLM::UsageStats stats;
        QObject::connect(&client, &QtLLM::Client::statsUpdated,
                         [&](const QtLLM::UsageStats& s) { stats = s; });
        TEST_COMPARE(compactNow(client), QString());
        TEST_ASSERT(json(api.messageBodies.value(1))["stream"].toBool());

        const QJsonArray messages = exported(client);
        TEST_COMPARE(messages.size(), 1);
        TEST_ASSERT(messages[0].toObject() == blockMessage("STREAMED-SUMMARY", "sig-stream"));
        TEST_COMPARE(stats.inputTokens, 100);
        TEST_COMPARE(stats.outputTokens, 20);
    }

    // The threshold form: the summary in compaction_delta pieces.
    TEST_FUNCTION(testStreamedDelta)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("answer one"));
        api.replies.enqueue(compactionStream(
            QJsonObject{{"type", "compaction"}, {"content", ""}},
            {QJsonObject{{"type", "compaction_delta"}, {"content", "STREAMED-"}},
             QJsonObject{{"type", "compaction_delta"}, {"content", "SUMMARY"}, {"signature", "sig-delta"}}}));

        QtLLM::Client client("key", api.url());
        runTurn(client, "q1");
        TEST_COMPARE(compactNow(client), QString());

        const QJsonArray messages = exported(client);
        TEST_COMPARE(messages.size(), 1);
        TEST_ASSERT(messages[0].toObject() == blockMessage("STREAMED-SUMMARY", "sig-delta"));
    }

    // A stream error after reasoning was streamed still ends in the
    // client-side summary, not in a failed compaction.
    TEST_FUNCTION(testStreamErrorAfterThinkingFallsBack)
    {
        TEST_START;

        for (const char* type : {"overloaded_error", "compaction_unavailable"}) {
            const QByteArray stream =
                  event("message_start", {{"message", QJsonObject{
                      {"usage", QJsonObject{{"input_tokens", 0}, {"output_tokens", 0}}}}}})
                + event("content_block_start", {{"index", 0}, {"content_block", QJsonObject{
                      {"type", "thinking"}, {"thinking", ""}, {"signature", ""}}}})
                + event("content_block_delta", {{"index", 0}, {"delta", QJsonObject{
                      {"type", "thinking_delta"}, {"thinking", "pondering"}}}})
                + event("error", {{"error", QJsonObject{{"type", type}, {"message", "interrupted"}}}});

            FakeApi api;
            api.replies.enqueue(FakeApi::textReply("answer one"));
            api.replies.enqueue(stream);
            api.replies.enqueue(FakeApi::textReply("CLIENT-SUMMARY"));

            QtLLM::Client client("key", api.url());
            runTurn(client, "q1");
            TEST_COMPARE(compactNow(client), QString());
            TEST_COMPARE(api.messageBodies.size(), 3);
            TEST_ASSERT(lastMessageAsksForSummary(json(api.messageBodies[2])));
            TEST_ASSERT(exported(client)[0].toObject()["content"].toString().contains("CLIENT-SUMMARY"));
        }
    }

    // After a switch to a model without server-side compaction, or a request
    // that refuses the block, the conversation goes on from the summary as text.
    TEST_FUNCTION(testBlockBecomesTextWhereUnsupported)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("answer one"));
        api.replies.enqueue(FakeApi::compactionReply("SERVER-SUMMARY"));
        api.replies.enqueue(FakeApi::textReply("answer two"));

        QtLLM::Client client("key", api.url());
        runTurn(client, "q1");
        TEST_COMPARE(compactNow(client), QString());
        client.setModel("claude-haiku-4-5");
        TEST_COMPARE(runTurn(client, "q2"), QString("answer two"));

        const QJsonArray sent = json(api.messageBodies.value(2))["messages"].toArray();
        TEST_ASSERT(!compact(sent).contains("\"type\":\"compaction\""));
        TEST_ASSERT(!api.messageHeads.value(2).contains("anthropic-beta"));
        TEST_COMPARE(sent[0].toObject()["role"].toString(), QString("user"));
        const QString text = sent[0].toObject()["content"].toString();
        TEST_ASSERT(text.contains("<conversation-summary>"));
        TEST_ASSERT(text.contains("SERVER-SUMMARY"));

        // Same model, but the endpoint refuses the block: resent as text.
        FakeApi api2;
        api2.replies.enqueue(FakeApi::textReply("answer one"));
        api2.replies.enqueue(FakeApi::compactionReply("SERVER-SUMMARY"));
        api2.replies.enqueue(QByteArray("{\"type\":\"error\",\"error\":{\"type\":\"invalid_request_error\","
                                        "\"message\":\"compaction blocks require the beta\"}}"));
        api2.replies.enqueue(FakeApi::textReply("answer two"));

        QtLLM::Client refused("key", api2.url());
        runTurn(refused, "q1");
        TEST_COMPARE(compactNow(refused), QString());
        TEST_COMPARE(runTurn(refused, "q2"), QString("answer two"));
        TEST_COMPARE(api2.messageBodies.size(), 4);
        TEST_ASSERT(api2.messageHeads[2].contains("anthropic-beta"));
        TEST_ASSERT(!api2.messageHeads[3].contains("anthropic-beta"));
        TEST_ASSERT(!compact(json(api2.messageBodies[3])["messages"]).contains("\"type\":\"compaction\""));
        TEST_ASSERT(api2.messageBodies[3].contains("SERVER-SUMMARY"));
    }

    // Compacting again sends the block with "compaction"; the new block
    // replaces everything.
    TEST_FUNCTION(testSecondCompactionReplacesBlock)
    {
        TEST_START;

        FakeApi api;
        api.replies.enqueue(FakeApi::textReply("answer one"));
        api.replies.enqueue(FakeApi::compactionReply("FIRST", "sig-1"));
        api.replies.enqueue(FakeApi::textReply("answer two"));
        api.replies.enqueue(FakeApi::compactionReply("SECOND", "sig-2"));
        api.replies.enqueue(FakeApi::compactionReply("THIRD", "sig-3"));

        QtLLM::Client client("key", api.url());
        runTurn(client, "q1");
        TEST_COMPARE(compactNow(client), QString());
        runTurn(client, "q2");
        TEST_COMPARE(compactNow(client), QString());

        const QJsonObject request = json(api.messageBodies.value(3));
        TEST_ASSERT(request.contains("compaction"));
        TEST_COMPARE(request["messages"].toArray().size(), 3);
        TEST_ASSERT(request["messages"].toArray()[0].toObject() == blockMessage("FIRST", "sig-1"));
        TEST_ASSERT(api.messageHeads.value(3).contains("anthropic-beta: compact-2026-09-04"));

        QJsonArray messages = exported(client);
        TEST_COMPARE(messages.size(), 1);
        TEST_ASSERT(messages[0].toObject() == blockMessage("SECOND", "sig-2"));
        TEST_COMPARE(client.conversationHistory().size(), 1);
        TEST_ASSERT(!compact(client.conversationHistory()).contains("FIRST"));

        // Right again: the block is the whole history and goes out exactly as
        // it came, without a cache_control added.
        TEST_COMPARE(compactNow(client), QString());
        const QJsonArray sent = json(api.messageBodies.value(4))["messages"].toArray();
        TEST_COMPARE(sent.size(), 1);
        TEST_ASSERT(sent[0].toObject() == blockMessage("SECOND", "sig-2"));
        messages = exported(client);
        TEST_COMPARE(messages.size(), 1);
        TEST_ASSERT(messages[0].toObject() == blockMessage("THIRD", "sig-3"));
    }

    // Providers other than the Claude API keep the client-side summary.
    TEST_FUNCTION(testOllamaStaysClientSide)
    {
        TEST_START;

        FakeOllama api;
        api.replies << FakeOllama::chat("one") << FakeOllama::chat("OLLAMA-SUMMARY");
        QtLLM::Client client(QtLLM::Provider::Ollama, api.url());
        client.setStreamingEnabled(false);
        TEST_COMPARE(runTurn(client, "q1"), QString("one"));
        TEST_COMPARE(compactNow(client), QString());

        const QJsonObject request = api.body(api.bodies.size() - 1);
        TEST_ASSERT(!request.contains("compaction"));
        TEST_ASSERT(lastMessageAsksForSummary(request));
        const QJsonArray messages = exported(client);
        TEST_COMPARE(messages.size(), 1);
        TEST_ASSERT(compact(messages).contains("OLLAMA-SUMMARY"));
    }
};

TEST_INSTANTIATE(TST_ServerCompaction);
